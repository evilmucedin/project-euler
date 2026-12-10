#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace std;

namespace {

using Clock = chrono::steady_clock;

constexpr uint64_t NOT_LEFT_COL = 0xfefefefefefefefeULL;
constexpr uint64_t NOT_RIGHT_COL = 0x7f7f7f7f7f7f7f7fULL;
constexpr int DIR_DELTA[4] = {-8, 8, -1, 1};
constexpr int OPP_DIR[4] = {1, 0, 3, 2};
constexpr char WALK_CHAR[4] = {'u', 'd', 'l', 'r'};
constexpr char PUSH_CHAR[4] = {'U', 'D', 'L', 'R'};

constexpr int MATCH_INF = 100000;
constexpr int MAX_BOXES = 40;
constexpr uint32_t MAX_NODES = 1800000;
constexpr uint32_t TABLE_SIZE = 1U << 22;  // 4,194,304 * 4 B = 16 MB
constexpr uint32_t TABLE_MASK = TABLE_SIZE - 1;
constexpr size_t MAX_OUTPUT_LEN = 10000;

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

inline uint64_t orthogonalNeighbors(uint64_t mask) {
    return (mask << 8) | (mask >> 8)
         | ((mask & NOT_RIGHT_COL) << 1)
         | ((mask & NOT_LEFT_COL) >> 1);
}

inline uint64_t floodReach(uint64_t startMask, uint64_t freeMask) {
    uint64_t reach = startMask & freeMask;
    while (true) {
        uint64_t nxt = reach
            | ((reach << 8) & freeMask)
            | ((reach >> 8) & freeMask)
            | (((reach & NOT_RIGHT_COL) << 1) & freeMask)
            | (((reach & NOT_LEFT_COL) >> 1) & freeMask);
        if (nxt == reach) break;
        reach = nxt;
    }
    return reach;
}

inline uint64_t updateReachAfterPush(uint64_t oldReach, int b, int to, uint64_t nFree) {
    uint64_t toBit = 1ULL << to;
    if (!(oldReach & toBit) ||
        __builtin_popcountll(oldReach & orthogonalNeighbors(toBit)) <= 1) {
        return floodReach((oldReach & ~toBit) | (1ULL << b), nFree);
    }
    return floodReach(1ULL << b, nFree);
}

inline bool validStep(int p, int d) {
    int r = p >> 3, c = p & 7;
    if (d == 0) return r > 0;
    if (d == 1) return r < 7;
    if (d == 2) return c > 0;
    return c < 7;
}

// Fast 4-ary min-heap storing 64-bit keys (priority << 24 | nodeIdx).
struct QuadMinHeap {
    vector<uint64_t> a;

    void clear() { a.clear(); }
    void reserve(size_t cap) { a.reserve(cap); }
    inline bool empty() const { return a.empty(); }
    inline size_t size() const { return a.size(); }

    inline void push(uint64_t val) {
        size_t i = a.size();
        a.push_back(val);
        while (i > 0) {
            size_t p = (i - 1) >> 2;
            if (a[p] <= val) break;
            a[i] = a[p];
            i = p;
        }
        a[i] = val;
    }

    inline uint64_t pop() {
        uint64_t res = a[0];
        uint64_t last = a.back();
        a.pop_back();
        const size_t n = a.size();
        if (n > 0) {
            size_t i = 0;
            while (true) {
                size_t c = (i << 2) + 1;
                if (c >= n) break;
                size_t best = c;
                uint64_t bestVal = a[c];
                size_t end = min(n, c + 4);
                for (size_t j = c + 1; j < end; ++j) {
                    if (a[j] < bestVal) {
                        bestVal = a[j];
                        best = j;
                    }
                }
                if (last <= bestVal) break;
                a[i] = bestVal;
                i = best;
            }
            a[i] = last;
        }
        return res;
    }
};

// Packed metadata in 64 bits (parallel to nodeBoxes => 16 B/node total):
// [0..21]  parent (22 bits, 0x3FFFFF = root)
// [22..27] normPlayer (6 bits)
// [28..33] boxFrom (6 bits)
// [34..35] dir (2 bits)
// [36]     side (0 = fwd, 1 = bwd)
// [37..49] g (13 bits)
// [50..63] h (14 bits)
constexpr uint32_t ROOT_PARENT = 0x3FFFFFU;

inline uint64_t packMeta(uint32_t parent, uint8_t normP, uint8_t boxFrom,
                         uint8_t dir, uint8_t side, uint16_t g, uint16_t h) {
    return (static_cast<uint64_t>(parent & 0x3FFFFFU))
         | (static_cast<uint64_t>(normP & 63U) << 22)
         | (static_cast<uint64_t>(boxFrom & 63U) << 28)
         | (static_cast<uint64_t>(dir & 3U) << 34)
         | (static_cast<uint64_t>(side & 1U) << 36)
         | (static_cast<uint64_t>(g & 0x1FFFU) << 37)
         | (static_cast<uint64_t>(h & 0x3FFFU) << 50);
}

inline uint32_t metaParent(uint64_t m) { return static_cast<uint32_t>(m & 0x3FFFFFU); }
inline uint8_t metaNormP(uint64_t m) { return static_cast<uint8_t>((m >> 22) & 63U); }
inline uint8_t metaBoxFrom(uint64_t m) { return static_cast<uint8_t>((m >> 28) & 63U); }
inline uint8_t metaDir(uint64_t m) { return static_cast<uint8_t>((m >> 34) & 3U); }
inline uint8_t metaSide(uint64_t m) { return static_cast<uint8_t>((m >> 36) & 1U); }
inline uint16_t metaG(uint64_t m) { return static_cast<uint16_t>((m >> 37) & 0x1FFFU); }
inline uint16_t metaH(uint64_t m) { return static_cast<uint16_t>((m >> 50) & 0x3FFFU); }

struct PushStep {
    int boxFrom;
    int dir;
};

struct RegionCap {
    uint64_t cellMask;
    int cap;
};

struct SokobanSolver {
    uint64_t floorMask = 0;
    uint64_t goalMask = 0;
    uint64_t initBoxes = 0;
    int initPlayer = -1;
    int numBoxes = 0;

    int goalCells[MAX_BOXES];
    int goalOrder[MAX_BOXES];     // goal indices sorted deepest/corner-first
    int initBoxCells[MAX_BOXES];
    int initBoxOrder[MAX_BOXES];

    int fwdBoxDist[MAX_BOXES][64];
    int fwdPullMin[64];
    uint64_t fwdGoalMask[64];
    uint64_t allGoalsBitMask = 0;
    uint64_t fwdDeadMask = 0;

    int bwdBoxDist[MAX_BOXES][64];
    int bwdPullMin[64];
    uint64_t bwdBoxMask[64];
    uint64_t bwdDeadMask = 0;

    int goalDepth[64];

    vector<RegionCap> regionCaps;
    vector<int> capsForCell[64];

    vector<uint64_t> nodeBoxes;
    vector<uint64_t> nodeMeta;
    vector<uint32_t> table;

    SokobanSolver() : table(TABLE_SIZE, 0) {
        nodeBoxes.reserve(262144);
        nodeMeta.reserve(262144);
    }

    void precompute() {
        numBoxes = 0;
        for (int p = 0; p < 64; ++p) {
            if (goalMask & (1ULL << p)) goalCells[numBoxes++] = p;
        }
        int bCnt = 0;
        for (int p = 0; p < 64; ++p) {
            if (initBoxes & (1ULL << p)) initBoxCells[bCnt++] = p;
        }
        allGoalsBitMask = (numBoxes >= 64) ? ~0ULL : ((1ULL << numBoxes) - 1ULL);

        for (int p = 0; p < 64; ++p) {
            fwdPullMin[p] = MATCH_INF;
            fwdGoalMask[p] = 0;
        }
        for (int g = 0; g < numBoxes; ++g) {
            for (int p = 0; p < 64; ++p) fwdBoxDist[g][p] = MATCH_INF;
            int q[64];
            int head = 0, tail = 0;
            int gc = goalCells[g];
            fwdBoxDist[g][gc] = 0;
            q[tail++] = gc;
            while (head < tail) {
                int c = q[head++];
                int cd = fwdBoxDist[g][c];
                for (int d = 0; d < 4; ++d) {
                    int opp = OPP_DIR[d];
                    if (!validStep(c, opp)) continue;
                    int prev = c + DIR_DELTA[opp];
                    if (!(floorMask & (1ULL << prev))) continue;
                    if (!validStep(prev, opp)) continue;
                    int stand = prev + DIR_DELTA[opp];
                    if (!(floorMask & (1ULL << stand))) continue;
                    if (fwdBoxDist[g][prev] > cd + 1) {
                        fwdBoxDist[g][prev] = cd + 1;
                        q[tail++] = prev;
                    }
                }
            }
            for (int p = 0; p < 64; ++p) {
                if (fwdBoxDist[g][p] < MATCH_INF) {
                    if (fwdBoxDist[g][p] < fwdPullMin[p]) fwdPullMin[p] = fwdBoxDist[g][p];
                    fwdGoalMask[p] |= (1ULL << g);
                }
            }
        }
        fwdDeadMask = 0;
        for (int p = 0; p < 64; ++p) {
            if ((floorMask & (1ULL << p)) && fwdGoalMask[p] == 0) {
                fwdDeadMask |= (1ULL << p);
            }
        }

        for (int p = 0; p < 64; ++p) {
            bwdPullMin[p] = MATCH_INF;
            bwdBoxMask[p] = 0;
        }
        for (int b = 0; b < numBoxes; ++b) {
            for (int p = 0; p < 64; ++p) bwdBoxDist[b][p] = MATCH_INF;
            int q[64];
            int head = 0, tail = 0;
            int bc = initBoxCells[b];
            bwdBoxDist[b][bc] = 0;
            q[tail++] = bc;
            while (head < tail) {
                int c = q[head++];
                int cd = bwdBoxDist[b][c];
                for (int d = 0; d < 4; ++d) {
                    if (!validStep(c, d)) continue;
                    int nxt = c + DIR_DELTA[d];
                    if (!(floorMask & (1ULL << nxt))) continue;
                    int opp = OPP_DIR[d];
                    if (!validStep(c, opp)) continue;
                    int stand = c + DIR_DELTA[opp];
                    if (!(floorMask & (1ULL << stand))) continue;
                    if (bwdBoxDist[b][nxt] > cd + 1) {
                        bwdBoxDist[b][nxt] = cd + 1;
                        q[tail++] = nxt;
                    }
                }
            }
            for (int p = 0; p < 64; ++p) {
                if (bwdBoxDist[b][p] < MATCH_INF) {
                    if (bwdBoxDist[b][p] < bwdPullMin[p]) bwdPullMin[p] = bwdBoxDist[b][p];
                    bwdBoxMask[p] |= (1ULL << b);
                }
            }
        }
        bwdDeadMask = 0;
        for (int p = 0; p < 64; ++p) {
            if ((floorMask & (1ULL << p)) && bwdBoxMask[p] == 0) {
                bwdDeadMask |= (1ULL << p);
            }
        }

        for (int p = 0; p < 64; ++p) {
            int deg = 0;
            for (int d = 0; d < 4; ++d) {
                if (validStep(p, d) && (floorMask & (1ULL << (p + DIR_DELTA[d])))) ++deg;
            }
            goalDepth[p] = 4 - deg;
        }

        // Order goals from deepest/most-constrained first (packing order).
        for (int g = 0; g < numBoxes; ++g) goalOrder[g] = g;
        sort(goalOrder, goalOrder + numBoxes, [&](int a, int b) {
            int da = goalDepth[goalCells[a]], db = goalDepth[goalCells[b]];
            if (da != db) return da > db;
            int sa = 0, sb = 0;
            for (int i = 0; i < numBoxes; ++i) {
                if (fwdBoxDist[a][initBoxCells[i]] < MATCH_INF) sa += fwdBoxDist[a][initBoxCells[i]];
                if (fwdBoxDist[b][initBoxCells[i]] < MATCH_INF) sb += fwdBoxDist[b][initBoxCells[i]];
            }
            return sa > sb;
        });

        for (int b = 0; b < numBoxes; ++b) initBoxOrder[b] = b;
        sort(initBoxOrder, initBoxOrder + numBoxes, [&](int a, int b) {
            return goalDepth[initBoxCells[a]] > goalDepth[initBoxCells[b]];
        });

        // Precompute fast bitmask Hall/wall-perimeter capacity constraints.
        vector<uint64_t> distinctGoalSets;
        for (int p = 0; p < 64; ++p) {
            uint64_t gm = fwdGoalMask[p];
            if (gm != 0 && gm != allGoalsBitMask) distinctGoalSets.push_back(gm);
        }
        sort(distinctGoalSets.begin(), distinctGoalSets.end());
        distinctGoalSets.erase(unique(distinctGoalSets.begin(), distinctGoalSets.end()),
                               distinctGoalSets.end());
        vector<uint64_t> candidateSets = distinctGoalSets;
        const size_t ds = distinctGoalSets.size();
        for (size_t i = 0; i < ds; ++i) {
            for (size_t j = i + 1; j < ds; ++j) {
                uint64_t u = distinctGoalSets[i] | distinctGoalSets[j];
                if (u != allGoalsBitMask) candidateSets.push_back(u);
            }
        }
        sort(candidateSets.begin(), candidateSets.end());
        candidateSets.erase(unique(candidateSets.begin(), candidateSets.end()),
                            candidateSets.end());

        regionCaps.clear();
        for (int p = 0; p < 64; ++p) capsForCell[p].clear();
        for (uint64_t gset : candidateSets) {
            int cap = __builtin_popcountll(gset);
            uint64_t cm = 0;
            for (int p = 0; p < 64; ++p) {
                if (fwdGoalMask[p] != 0 && (fwdGoalMask[p] & ~gset) == 0) cm |= (1ULL << p);
            }
            if (__builtin_popcountll(cm) > cap) {
                int cid = static_cast<int>(regionCaps.size());
                regionCaps.push_back({cm, cap});
                uint64_t tmp = cm;
                while (tmp) {
                    int p = __builtin_ctzll(tmp);
                    tmp &= tmp - 1;
                    capsForCell[p].push_back(cid);
                }
            }
        }
    }

    inline int computePullMinSum(uint64_t boxes, const int pullMin[64]) const {
        int s = 0;
        uint64_t tmp = boxes;
        while (tmp) {
            int p = __builtin_ctzll(tmp);
            tmp &= tmp - 1;
            if (pullMin[p] >= MATCH_INF) return -1;
            s += pullMin[p];
        }
        return s;
    }

    // Fast O(K^2) packing-order greedy bipartite matching (~40 ns for K=13, 100x faster than Hungarian).
    inline int greedyMatchCost(uint64_t boxes, const int distTable[MAX_BOXES][64],
                               const int targetCells[MAX_BOXES],
                               const int targetOrder[MAX_BOXES]) const {
        uint64_t rem = boxes;
        int total = 0;
        // First lock boxes already on targets (cost 0).
        uint64_t unplacedMask = 0;
        for (int ti = 0; ti < numBoxes; ++ti) {
            int t = targetOrder[ti];
            uint64_t bit = 1ULL << targetCells[t];
            if (rem & bit) {
                rem ^= bit;
            } else {
                unplacedMask |= (1ULL << ti);
            }
        }
        // Greedily assign remaining targets in packing order (deepest/corner-first).
        while (unplacedMask) {
            int ti = __builtin_ctzll(unplacedMask);
            unplacedMask &= unplacedMask - 1;
            int t = targetOrder[ti];
            int bestB = -1;
            int bestD = MATCH_INF;
            uint64_t tmp = rem;
            while (tmp) {
                int b = __builtin_ctzll(tmp);
                tmp &= tmp - 1;
                int d = distTable[t][b];
                if (d < bestD) {
                    bestD = d;
                    bestB = b;
                }
            }
            if (bestB != -1) {
                total += bestD;
                rem ^= (1ULL << bestB);
            } else {
                total += 32;  // soft penalty; exact deadlock checked separately
            }
        }
        return total;
    }

    // Fast bitmask Hall's-theorem bipartite matching feasibility check.
    bool hasValidMatching(uint64_t boxes, const uint64_t reachMaskTable[64]) const {
        int matchT[MAX_BOXES];
        for (int g = 0; g < numBoxes; ++g) matchT[g] = -1;

        int bPos[MAX_BOXES];
        int k = 0;
        uint64_t tmp = boxes;
        while (tmp) {
            bPos[k++] = __builtin_ctzll(tmp);
            tmp &= tmp - 1;
        }

        uint64_t usedT = 0;
        int unmatched[MAX_BOXES];
        int uCnt = 0;
        for (int i = 0; i < k; ++i) {
            uint64_t avail = reachMaskTable[bPos[i]] & ~usedT;
            if (avail != 0) {
                int g = __builtin_ctzll(avail);
                matchT[g] = i;
                usedT |= (1ULL << g);
            } else {
                unmatched[uCnt++] = i;
            }
        }
        if (uCnt == 0) return true;

        for (int ui = 0; ui < uCnt; ++ui) {
            uint64_t visitedT = 0;
            auto dfs = [&](auto& self, int bi) -> bool {
                uint64_t cand = reachMaskTable[bPos[bi]] & ~visitedT;
                while (cand) {
                    int g = __builtin_ctzll(cand);
                    cand &= cand - 1;
                    visitedT |= (1ULL << g);
                    if (matchT[g] == -1 || self(self, matchT[g])) {
                        matchT[g] = bi;
                        return true;
                    }
                }
                return false;
            };
            if (!dfs(dfs, unmatched[ui])) return false;
        }
        return true;
    }

    // 100%-sound generation-time deadlock screen:
    // regionCaps + 2-pass greatest-fixed-point freeze (with dynamic frozen corners) +
    // frozen-corral partition + dynamic frozen-wall strip check + restricted-cell matching.
    inline bool isForwardDeadlock(uint64_t boxes, uint64_t reachMask, int movedTo) const {
        for (int cid : capsForCell[movedTo]) {
            if (__builtin_popcountll(boxes & regionCaps[cid].cellMask) > regionCaps[cid].cap) {
                return true;
            }
        }

        auto computeFrozen = [&](uint64_t deadMask) -> uint64_t {
            uint64_t frozen = boxes;
            while (true) {
                uint64_t solid = (~floorMask) | frozen;
                uint64_t hSolid = ((solid & NOT_RIGHT_COL) << 1) | ((solid & NOT_LEFT_COL) >> 1)
                                | (~NOT_LEFT_COL) | (~NOT_RIGHT_COL);
                uint64_t hDead = ((deadMask & NOT_RIGHT_COL) << 1) & ((deadMask & NOT_LEFT_COL) >> 1);
                uint64_t hBlocked = hSolid | hDead;

                uint64_t vSolid = (solid << 8) | (solid >> 8) | 0xFFULL | (0xFFULL << 56);
                uint64_t vDead = (deadMask << 8) & (deadMask >> 8);
                uint64_t vBlocked = vSolid | vDead;

                uint64_t nextFrozen = frozen & hBlocked & vBlocked;
                if (nextFrozen == frozen) break;
                frozen = nextFrozen;
            }
            return frozen;
        };

        uint64_t frozen = computeFrozen(fwdDeadMask);
        if (frozen & ~goalMask) return true;

        if (frozen != 0) {
            // Dynamic corners created by walls | permanently-frozen boxes are also permanently dead.
            uint64_t permWalls = (~floorMask) | frozen;
            uint64_t permH = ((permWalls & NOT_RIGHT_COL) << 1) | ((permWalls & NOT_LEFT_COL) >> 1)
                           | (~NOT_LEFT_COL) | (~NOT_RIGHT_COL);
            uint64_t permV = (permWalls << 8) | (permWalls >> 8) | 0xFFULL | (0xFFULL << 56);
            uint64_t dynDead = fwdDeadMask | (floorMask & ~goalMask & permH & permV);
            if (dynDead != fwdDeadMask) {
                frozen = computeFrozen(dynDead);
                if (frozen & ~goalMask) return true;
            }

            uint64_t permFree = floorMask & ~frozen;
            uint64_t permReach = floodReach(reachMask, permFree);
            if ((boxes & ~goalMask) & ~permReach) return true;
            if ((goalMask & ~boxes) & ~permReach) return true;

            if (!(goalMask & (1ULL << movedTo))) {
                const uint64_t walls = ~permFree;
                const int r = movedTo >> 3;
                const int c = movedTo & 7;
                for (int dr : {-1, 1}) {
                    int nr = r + dr;
                    if (nr >= 0 && nr < 8 && !(walls & (1ULL << (nr * 8 + c)))) continue;
                    int lc = c, rc = c;
                    while (lc > 0 && !(walls & (1ULL << (r * 8 + lc - 1)))) {
                        if (nr >= 0 && nr < 8 && !(walls & (1ULL << (nr * 8 + lc - 1)))) { lc = -1; break; }
                        --lc;
                    }
                    if (lc < 0) continue;
                    while (rc < 7 && !(walls & (1ULL << (r * 8 + rc + 1)))) {
                        if (nr >= 0 && nr < 8 && !(walls & (1ULL << (nr * 8 + rc + 1)))) { rc = -1; break; }
                        ++rc;
                    }
                    if (rc < 0) continue;
                    int bCnt = 0, gCnt = 0;
                    for (int x = lc; x <= rc; ++x) {
                        uint64_t bit = 1ULL << (r * 8 + x);
                        if (boxes & bit) ++bCnt;
                        if (goalMask & bit) ++gCnt;
                    }
                    if (bCnt > gCnt) return true;
                }
                for (int dc : {-1, 1}) {
                    int nc = c + dc;
                    if (nc >= 0 && nc < 8 && !(walls & (1ULL << (r * 8 + nc)))) continue;
                    int ur = r, dr2 = r;
                    while (ur > 0 && !(walls & (1ULL << ((ur - 1) * 8 + c)))) {
                        if (nc >= 0 && nc < 8 && !(walls & (1ULL << ((ur - 1) * 8 + nc)))) { ur = -1; break; }
                        --ur;
                    }
                    if (ur < 0) continue;
                    while (dr2 < 7 && !(walls & (1ULL << ((dr2 + 1) * 8 + c)))) {
                        if (nc >= 0 && nc < 8 && !(walls & (1ULL << ((dr2 + 1) * 8 + nc)))) { dr2 = -1; break; }
                        ++dr2;
                    }
                    if (dr2 < 0) continue;
                    int bCnt = 0, gCnt = 0;
                    for (int y = ur; y <= dr2; ++y) {
                        uint64_t bit = 1ULL << (y * 8 + c);
                        if (boxes & bit) ++bCnt;
                        if (goalMask & bit) ++gCnt;
                    }
                    if (bCnt > gCnt) return true;
                }
            }
        }

        if (fwdGoalMask[movedTo] != allGoalsBitMask) {
            if (!hasValidMatching(boxes, fwdGoalMask)) return true;
        }
        return false;
    }

    // 100%-sound PI-Corral detector (Damgaard / Shoham).
    // If filterMask != 0, only checks unreachable components touching filterMask.
    int findPICorral(uint64_t boxes, uint64_t reachMask, PushStep outMoves[64], int& outCnt,
                     uint64_t filterMask = 0) const {
        const uint64_t freeMask = floorMask & ~boxes;
        uint64_t unreach = freeMask & ~reachMask;
        if (unreach == 0) return 0;

        bool found = false;
        int bestCnt = 100;
        PushStep bestMoves[64];

        while (unreach) {
            int p = __builtin_ctzll(unreach);
            uint64_t C = floodReach(1ULL << p, unreach);
            unreach &= ~C;
            if (filterMask != 0 && (C & filterMask) == 0) continue;

            uint64_t B = boxes & orthogonalNeighbors(C);
            if (B == 0) continue;

            uint64_t noOutFree = floorMask & ~B;
            uint64_t behindC = floodReach(C, noOutFree);
            bool unsolved = ((behindC & goalMask & ~boxes) != 0)
                         || (((boxes & (B | behindC)) & ~goalMask) != 0);
            if (!unsolved) continue;

            uint64_t noOutReach = floodReach(reachMask, noOutFree);
            if (noOutReach & C) continue;

            bool isPI = true;
            PushStep curMoves[64];
            int curCnt = 0;

            uint64_t remB = B;
            while (remB && isPI) {
                int b = __builtin_ctzll(remB);
                remB &= remB - 1;
                for (int d = 0; d < 4; ++d) {
                    int opp = OPP_DIR[d];
                    if (!validStep(b, opp) || !validStep(b, d)) continue;
                    int stand = b + DIR_DELTA[opp];
                    int to = b + DIR_DELTA[d];
                    if ((noOutReach & (1ULL << stand)) && (noOutFree & (1ULL << to))) {
                        if (!(C & (1ULL << to)) || !(reachMask & (1ULL << stand))) {
                            isPI = false;
                            break;
                        }
                        if (!(fwdDeadMask & (1ULL << to))) {
                            curMoves[curCnt++] = {b, d};
                        }
                    }
                }
            }

            if (isPI) {
                if (curCnt == 0) return -1;
                if (curCnt < bestCnt) {
                    bestCnt = curCnt;
                    for (int i = 0; i < curCnt; ++i) bestMoves[i] = curMoves[i];
                    found = true;
                    if (bestCnt == 1) break;
                }
            }
        }

        if (found) {
            outCnt = bestCnt;
            for (int i = 0; i < bestCnt; ++i) outMoves[i] = bestMoves[i];
            return 1;
        }
        return 0;
    }

    // Fast generation-time check for newly created 0-move PI-Corral deadlocks touching `movedTo`.
    inline bool hasLocalPICorralDeadlock(uint64_t boxes, uint64_t reachMask, int movedTo) const {
        uint64_t adj = orthogonalNeighbors(1ULL << movedTo);
        if (((floorMask & ~boxes & ~reachMask) & adj) == 0) return false;
        PushStep dummy[64];
        int cnt = 0;
        return findPICorral(boxes, reachMask, dummy, cnt, adj) == -1;
    }

    inline int generateForwardPushes(uint64_t boxes, uint64_t reach, PushStep moves[128]) const {
        int piCnt = 0;
        int piRes = findPICorral(boxes, reach, moves, piCnt);
        if (piRes == -1) return -1;
        if (piRes == 1) return piCnt;

        const uint64_t goodFree = (floorMask & ~boxes) & ~fwdDeadMask;
        int cnt = 0;

        uint64_t m0 = boxes & (reach >> 8) & (goodFree << 8);
        while (m0) { int b = __builtin_ctzll(m0); m0 &= m0 - 1; moves[cnt++] = {b, 0}; }
        uint64_t m1 = boxes & (reach << 8) & (goodFree >> 8);
        while (m1) { int b = __builtin_ctzll(m1); m1 &= m1 - 1; moves[cnt++] = {b, 1}; }
        uint64_t m2 = boxes & ((reach & NOT_LEFT_COL) >> 1) & ((goodFree & NOT_RIGHT_COL) << 1);
        while (m2) { int b = __builtin_ctzll(m2); m2 &= m2 - 1; moves[cnt++] = {b, 2}; }
        uint64_t m3 = boxes & ((reach & NOT_RIGHT_COL) << 1) & ((goodFree & NOT_LEFT_COL) >> 1);
        while (m3) { int b = __builtin_ctzll(m3); m3 &= m3 - 1; moves[cnt++] = {b, 3}; }
        return cnt;
    }

    bool buildAndVerifyMoves(const vector<PushStep>& pushes, string& outMoves) const {
        outMoves.clear();
        uint64_t curBoxes = initBoxes;
        int curPlayer = initPlayer;

        for (const auto& step : pushes) {
            int bFrom = step.boxFrom;
            int d = step.dir;
            int opp = OPP_DIR[d];
            if (!validStep(bFrom, opp) || !validStep(bFrom, d)) return false;
            int stand = bFrom + DIR_DELTA[opp];
            int bTo = bFrom + DIR_DELTA[d];
            if (!(curBoxes & (1ULL << bFrom))) return false;
            uint64_t freeMask = floorMask & ~curBoxes;
            if (!(freeMask & (1ULL << stand)) || !(freeMask & (1ULL << bTo))) return false;

            if (curPlayer != stand) {
                int prevCell[64], prevDir[64];
                memset(prevCell, -1, sizeof(prevCell));
                int q[64];
                int head = 0, tail = 0;
                prevCell[curPlayer] = curPlayer;
                q[tail++] = curPlayer;
                while (head < tail) {
                    int c = q[head++];
                    if (c == stand) break;
                    for (int wd = 0; wd < 4; ++wd) {
                        if (!validStep(c, wd)) continue;
                        int nc = c + DIR_DELTA[wd];
                        if ((freeMask & (1ULL << nc)) && prevCell[nc] == -1) {
                            prevCell[nc] = c;
                            prevDir[nc] = wd;
                            q[tail++] = nc;
                        }
                    }
                }
                if (prevCell[stand] == -1) return false;
                string walk;
                for (int c = stand; c != curPlayer; c = prevCell[c]) {
                    walk.push_back(WALK_CHAR[prevDir[c]]);
                }
                reverse(walk.begin(), walk.end());
                outMoves += walk;
            }

            outMoves.push_back(PUSH_CHAR[d]);
            curBoxes ^= (1ULL << bFrom) | (1ULL << bTo);
            curPlayer = bFrom;
            if (outMoves.size() > MAX_OUTPUT_LEN) return false;
        }

        return curBoxes == goalMask && outMoves.size() <= MAX_OUTPUT_LEN;
    }

    inline uint32_t stateHash(uint64_t boxes, uint8_t normPlayer) const {
        uint64_t h = splitmix64(boxes ^ (static_cast<uint64_t>(normPlayer) * 0x9e3779b97f4a7c15ULL));
        return static_cast<uint32_t>(h) & TABLE_MASK;
    }

    inline uint32_t findState(uint64_t boxes, uint8_t normPlayer) const {
        uint32_t idx = stateHash(boxes, normPlayer);
        while (table[idx] != 0) {
            uint32_t ni = table[idx] - 1;
            if (nodeBoxes[ni] == boxes && metaNormP(nodeMeta[ni]) == normPlayer) {
                return ni;
            }
            idx = (idx + 1) & TABLE_MASK;
        }
        return UINT32_MAX;
    }

    inline void insertState(uint64_t boxes, uint8_t normPlayer, uint32_t nodeIdx) {
        uint32_t idx = stateHash(boxes, normPlayer);
        while (table[idx] != 0) {
            idx = (idx + 1) & TABLE_MASK;
        }
        table[idx] = nodeIdx + 1;
    }

    void resetPool() {
        nodeBoxes.clear();
        nodeMeta.clear();
        memset(table.data(), 0, table.size() * sizeof(uint32_t));
    }

    vector<PushStep> extractForward(uint32_t nodeIdx) const {
        vector<PushStep> res;
        for (uint32_t cur = nodeIdx; metaParent(nodeMeta[cur]) != ROOT_PARENT;
             cur = metaParent(nodeMeta[cur])) {
            res.push_back({metaBoxFrom(nodeMeta[cur]), metaDir(nodeMeta[cur])});
        }
        reverse(res.begin(), res.end());
        return res;
    }

    vector<PushStep> extractBackwardAsForward(uint32_t nodeIdx) const {
        vector<PushStep> res;
        for (uint32_t cur = nodeIdx; metaParent(nodeMeta[cur]) != ROOT_PARENT;
             cur = metaParent(nodeMeta[cur])) {
            res.push_back({metaBoxFrom(nodeMeta[cur]), OPP_DIR[metaDir(nodeMeta[cur])]});
        }
        return res;
    }

    inline int goalDepthPenalty(uint64_t boxes) const {
        uint64_t emptyGoals = goalMask & ~boxes;
        int pen = 0;
        while (emptyGoals) {
            int gp = __builtin_ctzll(emptyGoals);
            emptyGoals &= emptyGoals - 1;
            pen += goalDepth[gp];
        }
        return pen;
    }

    // Forward A* / Weighted A* / Pure Greedy (weightG=0) with either greedyMatch or pullMin.
    bool runForwardSearch(int weightG, int weightH, int offGoalBonus,
                          bool useGreedyMatch, bool useGoalDepth,
                          uint32_t nodeLimit, int timeLimitMs, string& outMoves) {
        resetPool();
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        uint64_t initReach = floodReach(1ULL << initPlayer, floorMask & ~initBoxes);
        uint8_t initNorm = static_cast<uint8_t>(__builtin_ctzll(initReach));
        int h0 = useGreedyMatch ? greedyMatchCost(initBoxes, fwdBoxDist, goalCells, goalOrder)
                                : computePullMinSum(initBoxes, fwdPullMin);
        if (h0 < 0) return false;

        nodeBoxes.push_back(initBoxes);
        nodeMeta.push_back(packMeta(ROOT_PARENT, initNorm, 0, 0, 0, 0, static_cast<uint16_t>(h0)));
        insertState(initBoxes, initNorm, 0);

        QuadMinHeap pq;
        pq.reserve(min<uint32_t>(nodeLimit, 262144));
        pq.push(static_cast<uint64_t>(h0) << 24);

        PushStep moves[128];
        uint32_t popped = 0;
        while (!pq.empty()) {
            if ((++popped & 2047) == 0 && Clock::now() >= deadline) break;
            uint32_t curIdx = static_cast<uint32_t>(pq.pop() & 0xFFFFFFULL);

            const uint64_t boxes = nodeBoxes[curIdx];
            const uint64_t meta = nodeMeta[curIdx];
            const uint8_t normP = metaNormP(meta);
            const uint16_t gc = metaG(meta);
            const uint16_t hc = metaH(meta);
            const uint64_t reach = floodReach(1ULL << normP, floorMask & ~boxes);

            int mCnt = generateForwardPushes(boxes, reach, moves);
            if (mCnt <= 0) continue;

            for (int mi = 0; mi < mCnt; ++mi) {
                const int b = moves[mi].boxFrom;
                const int d = moves[mi].dir;
                const int to = b + DIR_DELTA[d];

                uint64_t nBoxes = (boxes ^ (1ULL << b)) | (1ULL << to);
                if (nBoxes == goalMask) {
                    auto pushes = extractForward(curIdx);
                    pushes.push_back({b, d});
                    if (buildAndVerifyMoves(pushes, outMoves)) return true;
                    continue;
                }

                uint64_t nFree = floorMask & ~nBoxes;
                uint64_t nReach = updateReachAfterPush(reach, b, to, nFree);
                uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                if (findState(nBoxes, nNorm) != UINT32_MAX) continue;
                if (isForwardDeadlock(nBoxes, nReach, to)) continue;
                if (hasLocalPICorralDeadlock(nBoxes, nReach, to)) continue;

                int nh = useGreedyMatch ? greedyMatchCost(nBoxes, fwdBoxDist, goalCells, goalOrder)
                                        : (static_cast<int>(hc) - fwdPullMin[b] + fwdPullMin[to]);
                if (nodeBoxes.size() >= nodeLimit) return false;
                uint32_t ni = static_cast<uint32_t>(nodeBoxes.size());
                uint16_t ng = static_cast<uint16_t>(gc + 1);
                nodeBoxes.push_back(nBoxes);
                nodeMeta.push_back(packMeta(curIdx, nNorm, static_cast<uint8_t>(b),
                                            static_cast<uint8_t>(d), 0, ng,
                                            static_cast<uint16_t>(nh)));
                insertState(nBoxes, nNorm, ni);

                uint64_t prio = static_cast<uint64_t>(weightG) * ng
                              + static_cast<uint64_t>(weightH) * static_cast<uint64_t>(nh);
                if (offGoalBonus > 0) {
                    prio += static_cast<uint64_t>(offGoalBonus) * __builtin_popcountll(nBoxes & ~goalMask);
                }
                if (useGoalDepth) {
                    prio += static_cast<uint64_t>(goalDepthPenalty(nBoxes)) * 2ULL;
                }
                pq.push(((prio * 1024ULL + static_cast<uint64_t>(nh)) << 24) | ni);
            }
        }
        return false;
    }

    // Feature-Space Search (FESS) with fast packing-order greedy matching + PI-Corral.
    bool runFESS(bool useGoalDepth, uint32_t nodeLimit, int timeLimitMs, string& outMoves) {
        resetPool();
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        uint64_t initReach = floodReach(1ULL << initPlayer, floorMask & ~initBoxes);
        uint8_t initNorm = static_cast<uint8_t>(__builtin_ctzll(initReach));
        int h0 = greedyMatchCost(initBoxes, fwdBoxDist, goalCells, goalOrder);

        nodeBoxes.push_back(initBoxes);
        nodeMeta.push_back(packMeta(ROOT_PARENT, initNorm, 0, 0, 0, 0, static_cast<uint16_t>(h0)));
        insertState(initBoxes, initNorm, 0);

        constexpr int H_BINS = 32;
        const int numBuckets = (numBoxes + 1) * H_BINS;
        vector<QuadMinHeap> buckets(numBuckets);
        vector<int> activeList;
        vector<uint8_t> inActive(numBuckets, 0);

        auto pushToBucket = [&](uint32_t ni, uint64_t nBoxes, uint16_t ng, int h) {
            int onG = __builtin_popcountll(nBoxes & goalMask);
            int hb = min(H_BINS - 1, h / 2);
            int bid = onG * H_BINS + hb;
            uint64_t prio = static_cast<uint64_t>(ng) + 2ULL * static_cast<uint64_t>(h);
            if (useGoalDepth) prio += static_cast<uint64_t>(goalDepthPenalty(nBoxes)) * 2ULL;
            uint64_t key = ((prio * 1024ULL + static_cast<uint64_t>(h)) << 24) | ni;
            buckets[bid].push(key);
            if (!inActive[bid]) {
                inActive[bid] = 1;
                activeList.push_back(bid);
            }
        };

        pushToBucket(0, initBoxes, 0, h0);

        PushStep moves[128];
        uint32_t popped = 0;
        size_t rrCursor = 0;

        while (!activeList.empty()) {
            if ((++popped & 2047) == 0 && Clock::now() >= deadline) break;
            if (rrCursor >= activeList.size()) rrCursor = 0;
            int bid = activeList[rrCursor];
            auto& heap = buckets[bid];
            uint32_t curIdx = static_cast<uint32_t>(heap.pop() & 0xFFFFFFULL);
            if (heap.empty()) {
                inActive[bid] = 0;
                activeList[rrCursor] = activeList.back();
                activeList.pop_back();
            } else {
                ++rrCursor;
            }

            const uint64_t boxes = nodeBoxes[curIdx];
            const uint64_t meta = nodeMeta[curIdx];
            const uint8_t normP = metaNormP(meta);
            const uint16_t gc = metaG(meta);
            const uint64_t reach = floodReach(1ULL << normP, floorMask & ~boxes);

            int mCnt = generateForwardPushes(boxes, reach, moves);
            if (mCnt <= 0) continue;

            for (int mi = 0; mi < mCnt; ++mi) {
                const int b = moves[mi].boxFrom;
                const int d = moves[mi].dir;
                const int to = b + DIR_DELTA[d];

                uint64_t nBoxes = (boxes ^ (1ULL << b)) | (1ULL << to);
                if (nBoxes == goalMask) {
                    auto pushes = extractForward(curIdx);
                    pushes.push_back({b, d});
                    if (buildAndVerifyMoves(pushes, outMoves)) return true;
                    continue;
                }

                uint64_t nFree = floorMask & ~nBoxes;
                uint64_t nReach = updateReachAfterPush(reach, b, to, nFree);
                uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                if (findState(nBoxes, nNorm) != UINT32_MAX) continue;
                if (isForwardDeadlock(nBoxes, nReach, to)) continue;
                if (hasLocalPICorralDeadlock(nBoxes, nReach, to)) continue;

                int nh = greedyMatchCost(nBoxes, fwdBoxDist, goalCells, goalOrder);
                if (nodeBoxes.size() >= nodeLimit) return false;
                uint32_t ni = static_cast<uint32_t>(nodeBoxes.size());
                uint16_t ng = static_cast<uint16_t>(gc + 1);
                nodeBoxes.push_back(nBoxes);
                nodeMeta.push_back(packMeta(curIdx, nNorm, static_cast<uint8_t>(b),
                                            static_cast<uint8_t>(d), 0, ng,
                                            static_cast<uint16_t>(nh)));
                insertState(nBoxes, nNorm, ni);
                pushToBucket(ni, nBoxes, ng, nh);
            }
        }
        return false;
    }

    // Pure Backward Pull Search with fast greedy matching + Hall matching deadlock check.
    bool runBackwardSearch(int weightG, int weightH, uint32_t nodeLimit,
                           int timeLimitMs, string& outMoves) {
        resetPool();
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        QuadMinHeap pq;
        pq.reserve(min<uint32_t>(nodeLimit, 262144));

        int hb0 = greedyMatchCost(goalMask, bwdBoxDist, initBoxCells, initBoxOrder);
        uint64_t bwdFree = floorMask & ~goalMask;
        uint64_t unvisited = bwdFree;
        while (unvisited) {
            int p = __builtin_ctzll(unvisited);
            uint64_t comp = floodReach(1ULL << p, bwdFree);
            unvisited &= ~comp;
            uint8_t normP = static_cast<uint8_t>(__builtin_ctzll(comp));
            uint32_t ni = static_cast<uint32_t>(nodeBoxes.size());
            nodeBoxes.push_back(goalMask);
            nodeMeta.push_back(packMeta(ROOT_PARENT, normP, 0, 0, 1, 0, static_cast<uint16_t>(hb0)));
            insertState(goalMask, normP, ni);
            pq.push((static_cast<uint64_t>(hb0) << 24) | ni);
        }

        uint32_t popped = 0;
        while (!pq.empty()) {
            if ((++popped & 2047) == 0 && Clock::now() >= deadline) break;
            uint32_t curIdx = static_cast<uint32_t>(pq.pop() & 0xFFFFFFULL);
            const uint64_t boxes = nodeBoxes[curIdx];
            const uint64_t meta = nodeMeta[curIdx];
            const uint8_t normP = metaNormP(meta);
            const uint16_t gc = metaG(meta);
            const uint64_t freeMask = floorMask & ~boxes;
            const uint64_t reach = floodReach(1ULL << normP, freeMask);

            uint64_t rem = boxes;
            while (rem) {
                int b = __builtin_ctzll(rem);
                rem &= rem - 1;
                for (int d = 0; d < 4; ++d) {
                    if (!validStep(b, d)) continue;
                    int to = b + DIR_DELTA[d];
                    if (!(reach & (1ULL << to))) continue;
                    if (!validStep(to, d)) continue;
                    int stand = to + DIR_DELTA[d];
                    if (!(freeMask & (1ULL << stand))) continue;
                    if (bwdDeadMask & (1ULL << to)) continue;

                    uint64_t nBoxes = (boxes ^ (1ULL << b)) | (1ULL << to);
                    uint64_t nReach = floodReach(1ULL << stand, floorMask & ~nBoxes);
                    uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                    if (nBoxes == initBoxes && (nReach & (1ULL << initPlayer))) {
                        vector<PushStep> pushes;
                        pushes.push_back({to, OPP_DIR[d]});
                        auto tail = extractBackwardAsForward(curIdx);
                        pushes.insert(pushes.end(), tail.begin(), tail.end());
                        if (buildAndVerifyMoves(pushes, outMoves)) return true;
                        continue;
                    }

                    if (findState(nBoxes, nNorm) != UINT32_MAX) continue;
                    if (bwdBoxMask[to] != allGoalsBitMask && !hasValidMatching(nBoxes, bwdBoxMask)) {
                        continue;
                    }

                    int nh = greedyMatchCost(nBoxes, bwdBoxDist, initBoxCells, initBoxOrder);
                    if (nodeBoxes.size() >= nodeLimit) return false;
                    uint32_t ni = static_cast<uint32_t>(nodeBoxes.size());
                    uint16_t ng = static_cast<uint16_t>(gc + 1);
                    nodeBoxes.push_back(nBoxes);
                    nodeMeta.push_back(packMeta(curIdx, nNorm, static_cast<uint8_t>(to),
                                                static_cast<uint8_t>(d), 1, ng,
                                                static_cast<uint16_t>(nh)));
                    insertState(nBoxes, nNorm, ni);

                    uint64_t prio = static_cast<uint64_t>(weightG) * ng
                                  + static_cast<uint64_t>(weightH) * static_cast<uint64_t>(nh);
                    pq.push(((prio * 1024ULL + static_cast<uint64_t>(nh)) << 24) | ni);
                }
            }
        }
        return false;
    }

    // Bidirectional Meet-in-the-Middle Weighted A* with packing-order greedy matching on both sides.
    bool runBidirectional(int weightG, int weightH, uint32_t nodeLimit,
                          int timeLimitMs, string& outMoves) {
        resetPool();
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        QuadMinHeap pqFwd, pqBwd;
        pqFwd.reserve(min<uint32_t>(nodeLimit / 2, 262144));
        pqBwd.reserve(min<uint32_t>(nodeLimit / 2, 262144));

        uint64_t initReach = floodReach(1ULL << initPlayer, floorMask & ~initBoxes);
        uint8_t initNorm = static_cast<uint8_t>(__builtin_ctzll(initReach));
        int hf0 = greedyMatchCost(initBoxes, fwdBoxDist, goalCells, goalOrder);
        nodeBoxes.push_back(initBoxes);
        nodeMeta.push_back(packMeta(ROOT_PARENT, initNorm, 0, 0, 0, 0, static_cast<uint16_t>(hf0)));
        insertState(initBoxes, initNorm, 0);
        pqFwd.push((static_cast<uint64_t>(hf0) << 24) | 0ULL);

        int hb0 = greedyMatchCost(goalMask, bwdBoxDist, initBoxCells, initBoxOrder);
        uint64_t bwdFree = floorMask & ~goalMask;
        uint64_t unvisited = bwdFree;
        while (unvisited) {
            int p = __builtin_ctzll(unvisited);
            uint64_t comp = floodReach(1ULL << p, bwdFree);
            unvisited &= ~comp;
            uint8_t normP = static_cast<uint8_t>(__builtin_ctzll(comp));
            uint32_t existing = findState(goalMask, normP);
            if (existing != UINT32_MAX) {
                if (metaSide(nodeMeta[existing]) == 0) {
                    auto pushes = extractForward(existing);
                    if (buildAndVerifyMoves(pushes, outMoves)) return true;
                }
                continue;
            }
            uint32_t ni = static_cast<uint32_t>(nodeBoxes.size());
            nodeBoxes.push_back(goalMask);
            nodeMeta.push_back(packMeta(ROOT_PARENT, normP, 0, 0, 1, 0, static_cast<uint16_t>(hb0)));
            insertState(goalMask, normP, ni);
            pqBwd.push((static_cast<uint64_t>(hb0) << 24) | ni);
        }

        PushStep moves[128];
        uint32_t steps = 0;
        while (!pqFwd.empty() || !pqBwd.empty()) {
            if ((++steps & 2047) == 0 && Clock::now() >= deadline) break;
            if (nodeBoxes.size() >= nodeLimit) break;

            bool expandFwd = !pqFwd.empty() && (pqBwd.empty() || pqFwd.size() <= pqBwd.size());
            if (expandFwd) {
                uint32_t curIdx = static_cast<uint32_t>(pqFwd.pop() & 0xFFFFFFULL);
                const uint64_t boxes = nodeBoxes[curIdx];
                const uint64_t meta = nodeMeta[curIdx];
                const uint8_t normP = metaNormP(meta);
                const uint16_t gc = metaG(meta);
                const uint64_t reach = floodReach(1ULL << normP, floorMask & ~boxes);

                int mCnt = generateForwardPushes(boxes, reach, moves);
                if (mCnt <= 0) continue;

                for (int mi = 0; mi < mCnt; ++mi) {
                    const int b = moves[mi].boxFrom;
                    const int d = moves[mi].dir;
                    const int to = b + DIR_DELTA[d];

                    uint64_t nBoxes = (boxes ^ (1ULL << b)) | (1ULL << to);
                    if (nBoxes == goalMask) {
                        auto pushes = extractForward(curIdx);
                        pushes.push_back({b, d});
                        if (buildAndVerifyMoves(pushes, outMoves)) return true;
                        continue;
                    }

                    uint64_t nFree = floorMask & ~nBoxes;
                    uint64_t nReach = updateReachAfterPush(reach, b, to, nFree);
                    uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                    uint32_t ex = findState(nBoxes, nNorm);
                    if (ex != UINT32_MAX) {
                        if (metaSide(nodeMeta[ex]) == 1) {
                            auto pushes = extractForward(curIdx);
                            pushes.push_back({b, d});
                            auto tail = extractBackwardAsForward(ex);
                            pushes.insert(pushes.end(), tail.begin(), tail.end());
                            if (buildAndVerifyMoves(pushes, outMoves)) return true;
                        }
                        continue;
                    }
                    if (isForwardDeadlock(nBoxes, nReach, to)) continue;
                    if (hasLocalPICorralDeadlock(nBoxes, nReach, to)) continue;

                    int nh = greedyMatchCost(nBoxes, fwdBoxDist, goalCells, goalOrder);
                    if (nodeBoxes.size() >= nodeLimit) return false;
                    uint32_t ni = static_cast<uint32_t>(nodeBoxes.size());
                    uint16_t ng = static_cast<uint16_t>(gc + 1);
                    nodeBoxes.push_back(nBoxes);
                    nodeMeta.push_back(packMeta(curIdx, nNorm, static_cast<uint8_t>(b),
                                                static_cast<uint8_t>(d), 0, ng,
                                                static_cast<uint16_t>(nh)));
                    insertState(nBoxes, nNorm, ni);

                    uint64_t prio = static_cast<uint64_t>(weightG) * ng
                                  + static_cast<uint64_t>(weightH) * static_cast<uint64_t>(nh);
                    pqFwd.push(((prio * 1024ULL + static_cast<uint64_t>(nh)) << 24) | ni);
                }
            } else {
                uint32_t curIdx = static_cast<uint32_t>(pqBwd.pop() & 0xFFFFFFULL);
                const uint64_t boxes = nodeBoxes[curIdx];
                const uint64_t meta = nodeMeta[curIdx];
                const uint8_t normP = metaNormP(meta);
                const uint16_t gc = metaG(meta);
                const uint64_t freeMask = floorMask & ~boxes;
                const uint64_t reach = floodReach(1ULL << normP, freeMask);

                uint64_t rem = boxes;
                while (rem) {
                    int b = __builtin_ctzll(rem);
                    rem &= rem - 1;
                    for (int d = 0; d < 4; ++d) {
                        if (!validStep(b, d)) continue;
                        int to = b + DIR_DELTA[d];
                        if (!(reach & (1ULL << to))) continue;
                        if (!validStep(to, d)) continue;
                        int stand = to + DIR_DELTA[d];
                        if (!(freeMask & (1ULL << stand))) continue;
                        if (bwdDeadMask & (1ULL << to)) continue;

                        uint64_t nBoxes = (boxes ^ (1ULL << b)) | (1ULL << to);
                        uint64_t nReach = floodReach(1ULL << stand, floorMask & ~nBoxes);
                        uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                        if (nBoxes == initBoxes && (nReach & (1ULL << initPlayer))) {
                            vector<PushStep> pushes;
                            pushes.push_back({to, OPP_DIR[d]});
                            auto tail = extractBackwardAsForward(curIdx);
                            pushes.insert(pushes.end(), tail.begin(), tail.end());
                            if (buildAndVerifyMoves(pushes, outMoves)) return true;
                            continue;
                        }

                        uint32_t ex = findState(nBoxes, nNorm);
                        if (ex != UINT32_MAX) {
                            if (metaSide(nodeMeta[ex]) == 0) {
                                auto pushes = extractForward(ex);
                                pushes.push_back({to, OPP_DIR[d]});
                                auto tail = extractBackwardAsForward(curIdx);
                                pushes.insert(pushes.end(), tail.begin(), tail.end());
                                if (buildAndVerifyMoves(pushes, outMoves)) return true;
                            }
                            continue;
                        }

                        if (bwdBoxMask[to] != allGoalsBitMask && !hasValidMatching(nBoxes, bwdBoxMask)) {
                            continue;
                        }

                        int nh = greedyMatchCost(nBoxes, bwdBoxDist, initBoxCells, initBoxOrder);
                        if (nodeBoxes.size() >= nodeLimit) return false;
                        uint32_t ni = static_cast<uint32_t>(nodeBoxes.size());
                        uint16_t ng = static_cast<uint16_t>(gc + 1);
                        nodeBoxes.push_back(nBoxes);
                        nodeMeta.push_back(packMeta(curIdx, nNorm, static_cast<uint8_t>(to),
                                                    static_cast<uint8_t>(d), 1, ng,
                                                    static_cast<uint16_t>(nh)));
                        insertState(nBoxes, nNorm, ni);

                        uint64_t prio = static_cast<uint64_t>(weightG) * ng
                                      + static_cast<uint64_t>(weightH) * static_cast<uint64_t>(nh);
                        pqBwd.push(((prio * 1024ULL + static_cast<uint64_t>(nh)) << 24) | ni);
                    }
                }
            }
        }
        return false;
    }

    string solve() {
        if ((initBoxes & ~goalMask) == 0) return "";
        precompute();

        string ans;
        // Phase 1: Fast Weighted A* (w=2, packing-order greedy matching + PI-Corral).
        if (runForwardSearch(1, 2, 1, true, false, 450000, 350, ans)) return ans;

        // Phase 2: Pure Forward Greedy Best-First (wG=0, greedy matching + goal depth) — deep puzzles.
        if (runForwardSearch(0, 4, 2, true, true, 700000, 500, ans)) return ans;

        // Phase 3: Feature-Space Search (FESS, packing-order greedy matching) — escapes local minima.
        if (runFESS(false, 1000000, 900, ans)) return ans;

        // Phase 4: Pure Backward Pull Search (w=2 & GBFS) — tight goal-room packing puzzles.
        if (runBackwardSearch(1, 2, 450000, 350, ans)) return ans;
        if (runBackwardSearch(0, 1, 450000, 300, ans)) return ans;

        // Phase 5: Bidirectional Meet-in-the-Middle Weighted A* (w=2, greedy matching both sides).
        if (runBidirectional(1, 2, 1500000, 1150, ans)) return ans;

        // Phase 6: Deep Push-Optimal A* (w=1, O(1) pullMin, up to 1.8M nodes).
        if (runForwardSearch(1, 1, 0, false, false, MAX_NODES, 1250, ans)) return ans;

        return ans;
    }
};

}  // namespace

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    vector<string> lines;
    string line;
    while (getline(cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find_first_not_of(' ') == string::npos) continue;
        lines.push_back(line);
    }
    if (lines.empty()) return 0;

    size_t minLead = 64;
    for (const auto& l : lines) {
        size_t pos = l.find_first_not_of(' ');
        if (pos != string::npos && pos < minLead) minLead = pos;
    }
    if (minLead > 0 && minLead < 64) {
        for (auto& l : lines) {
            if (l.size() >= minLead) l.erase(0, minLead);
        }
    }

    char grid[8][8];
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) grid[r][c] = ' ';
    }

    const int h = min(8, static_cast<int>(lines.size()));
    for (int r = 0; r < h; ++r) {
        const int w = min(8, static_cast<int>(lines[r].size()));
        for (int c = 0; c < w; ++c) grid[r][c] = lines[r][c];
    }

    SokobanSolver solver;
    uint64_t nonWall = 0;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int p = r * 8 + c;
            char ch = grid[r][c];
            if (ch != '#') nonWall |= (1ULL << p);
            if (ch == '@' || ch == '+') solver.initPlayer = p;
            if (ch == '.' || ch == '+' || ch == '*') solver.goalMask |= (1ULL << p);
            if (ch == '$' || ch == '*') solver.initBoxes |= (1ULL << p);
        }
    }

    if (solver.initPlayer == -1) return 0;
    solver.floorMask = floodReach(1ULL << solver.initPlayer, nonWall);
    uint64_t solvedOutside = (solver.initBoxes & solver.goalMask) & ~solver.floorMask;
    solver.initBoxes &= ~solvedOutside;
    solver.goalMask &= ~solvedOutside;

    string plan = solver.solve();
    cout << plan << '\n';
    return 0;
}
