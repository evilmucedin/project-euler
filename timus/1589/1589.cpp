#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <queue>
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
constexpr int BIG_INF = 1000000000;
constexpr int MAX_BOXES = 40;
constexpr uint32_t MAX_NODES = 1400000;
constexpr uint32_t TABLE_SIZE = 1U << 22;  // 4,194,304 * 4 B = 16 MB
constexpr uint32_t TABLE_MASK = TABLE_SIZE - 1;
constexpr size_t MAX_OUTPUT_LEN = 10000;

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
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

inline uint64_t orthogonalNeighbors(uint64_t mask) {
    return (mask << 8) | (mask >> 8)
         | ((mask & NOT_RIGHT_COL) << 1)
         | ((mask & NOT_LEFT_COL) >> 1);
}

inline bool validStep(int p, int d) {
    int r = p >> 3, c = p & 7;
    if (d == 0) return r > 0;
    if (d == 1) return r < 7;
    if (d == 2) return c > 0;
    return c < 7;
}

struct Node {
    uint64_t boxes;
    uint32_t parent;
    uint8_t normPlayer;
    uint8_t boxFrom;  // forward: box cell before push; backward: box cell after pull
    uint8_t dir;      // forward: push dir; backward: pull dir (reverse push = OPP_DIR[dir])
    uint8_t side;     // 0 = forward, 1 = backward
};
static_assert(sizeof(Node) == 16, "Node must be 16 bytes");

struct PushStep {
    int boxFrom;
    int dir;
};

struct SokobanSolver {
    uint64_t floorMask = 0;
    uint64_t goalMask = 0;
    uint64_t initBoxes = 0;
    int initPlayer = -1;
    int numBoxes = 0;

    int goalCells[MAX_BOXES];
    int initBoxCells[MAX_BOXES];

    // fwdBoxDist[g][c]: min single-box pushes from c to goalCells[g].
    int fwdBoxDist[MAX_BOXES][64];
    uint64_t fwdDeadMask = 0;

    // bwdBoxDist[b][c]: min single-box pulls from c to initBoxCells[b] (= forward pushes from b to c).
    int bwdBoxDist[MAX_BOXES][64];
    uint64_t bwdDeadMask = 0;

    // Static goal depth bonus: higher penalty for leaving deeper/corner goals empty.
    int goalDepth[64];

    vector<Node> nodes;
    vector<uint32_t> table;

    SokobanSolver() : table(TABLE_SIZE, 0) {
        nodes.reserve(262144);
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

        // Reverse pull BFS from each goal for exact single-box push distances & simple dead squares.
        uint64_t fwdReachable = 0;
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
                if (fwdBoxDist[g][p] < MATCH_INF) fwdReachable |= (1ULL << p);
            }
        }
        fwdDeadMask = floorMask & ~fwdReachable;

        // Forward push BFS from each initial box for backward pull distances & dead squares.
        uint64_t bwdReachable = 0;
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
                if (bwdBoxDist[b][p] < MATCH_INF) bwdReachable |= (1ULL << p);
            }
        }
        bwdDeadMask = floorMask & ~bwdReachable;

        for (int p = 0; p < 64; ++p) {
            int deg = 0;
            for (int d = 0; d < 4; ++d) {
                if (validStep(p, d) && (floorMask & (1ULL << (p + DIR_DELTA[d])))) ++deg;
            }
            goalDepth[p] = 4 - deg;
        }
    }

    // Bit-parallel greatest fixed point of frozen boxes (100% sound).
    // Returns true if deadlock detected (frozen box off goal, or frozen-corral partition deadlock).
    inline bool isFreezeOrCorralDeadlock(uint64_t boxes, uint64_t reachMask) const {
        uint64_t frozen = boxes;
        while (true) {
            uint64_t solid = (~floorMask) | frozen;
            uint64_t hSolid = ((solid & NOT_RIGHT_COL) << 1) | ((solid & NOT_LEFT_COL) >> 1)
                            | (~NOT_LEFT_COL) | (~NOT_RIGHT_COL);
            uint64_t hDead = ((fwdDeadMask & NOT_RIGHT_COL) << 1) & ((fwdDeadMask & NOT_LEFT_COL) >> 1);
            uint64_t hBlocked = hSolid | hDead;

            uint64_t vSolid = (solid << 8) | (solid >> 8) | 0xFFULL | (0xFFULL << 56);
            uint64_t vDead = (fwdDeadMask << 8) & (fwdDeadMask >> 8);
            uint64_t vBlocked = vSolid | vDead;

            uint64_t nextFrozen = frozen & hBlocked & vBlocked;
            if (nextFrozen == frozen) break;
            frozen = nextFrozen;
        }
        if (frozen & ~goalMask) return true;
        if (frozen != 0) {
            uint64_t permFree = floorMask & ~frozen;
            uint64_t permReach = floodReach(reachMask, permFree);
            if ((boxes & ~goalMask) & ~permReach) return true;
            if ((goalMask & ~boxes) & ~permReach) return true;
        }
        return false;
    }

    // 100%-sound PI-Corral detector (Damgaard / Shoham).
    // Returns:
    //  -1 if an unsolved PI-Corral has 0 non-dead inward pushes (provable deadlock),
    //   1 if a PI-Corral is found and `outMoves` holds its restricted inward pushes,
    //   0 if no PI-Corral applies (caller should expand all legal pushes).
    int findPICorral(uint64_t boxes, uint64_t reachMask, PushStep outMoves[64], int& outCnt) const {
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

            uint64_t B = boxes & orthogonalNeighbors(C);
            if (B == 0) continue;

            // Check if corral C (and everything behind B) is unsolved.
            uint64_t noOutFree = floorMask & ~B;
            uint64_t behindC = floodReach(C, noOutFree);
            bool unsolved = ((behindC & goalMask & ~boxes) != 0)
                         || (((boxes & (B | behindC)) & ~goalMask) != 0);
            if (!unsolved) continue;

            // Pretend all boxes outside B vanished: check if every possible push of B
            // goes strictly INTO C and is already executable from current reachMask.
            uint64_t noOutReach = floodReach(reachMask, noOutFree);
            if (noOutReach & C) continue;  // another entrance opens if outside boxes move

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
                        if (!(C & (1ULL << to))) {
                            isPI = false;  // can push outside C
                            break;
                        }
                        if (!(reachMask & (1ULL << stand))) {
                            isPI = false;  // outside box currently blocks push into C
                            break;
                        }
                        if (!(fwdDeadMask & (1ULL << to))) {
                            curMoves[curCnt++] = {b, d};
                        }
                    }
                }
            }

            if (isPI) {
                if (curCnt == 0) return -1;  // provable deadlock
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

    // Generate forward candidate pushes (restricted to PI-Corral when one exists).
    // Returns -1 on PI-Corral deadlock, otherwise number of candidate pushes in `moves`.
    inline int generateForwardPushes(uint64_t boxes, uint64_t reachMask, PushStep moves[128]) const {
        int piCnt = 0;
        int piRes = findPICorral(boxes, reachMask, moves, piCnt);
        if (piRes == -1) return -1;
        if (piRes == 1) return piCnt;

        const uint64_t freeMask = floorMask & ~boxes;
        int cnt = 0;
        uint64_t rem = boxes;
        while (rem) {
            int b = __builtin_ctzll(rem);
            rem &= rem - 1;
            for (int d = 0; d < 4; ++d) {
                int opp = OPP_DIR[d];
                if (!validStep(b, opp) || !validStep(b, d)) continue;
                int stand = b + DIR_DELTA[opp];
                if (!(reachMask & (1ULL << stand))) continue;
                int to = b + DIR_DELTA[d];
                if (!(freeMask & (1ULL << to))) continue;
                if (fwdDeadMask & (1ULL << to)) continue;
                moves[cnt++] = {b, d};
            }
        }
        return cnt;
    }

    // Exact minimum-weight perfect matching via Hungarian algorithm O(K^3).
    // Returns -1 if no finite matching exists (Hall's theorem deadlock).
    int minMatchCost(uint64_t boxes, const int distTable[MAX_BOXES][64]) const {
        const int k = numBoxes;
        if (k == 0) return 0;
        int bPos[MAX_BOXES];
        int bi = 0;
        uint64_t tmp = boxes;
        while (tmp) {
            bPos[bi++] = __builtin_ctzll(tmp);
            tmp &= tmp - 1;
        }

        int u[MAX_BOXES + 1];
        int v[MAX_BOXES + 1];
        int p[MAX_BOXES + 1];
        int way[MAX_BOXES + 1];
        int minv[MAX_BOXES + 1];
        bool used[MAX_BOXES + 1];

        for (int i = 0; i <= k; ++i) {
            u[i] = 0;
            v[i] = 0;
            p[i] = 0;
            way[i] = 0;
        }

        for (int i = 1; i <= k; ++i) {
            p[0] = i;
            int j0 = 0;
            for (int j = 0; j <= k; ++j) {
                minv[j] = BIG_INF;
                used[j] = false;
            }
            do {
                used[j0] = true;
                int i0 = p[j0];
                int delta = BIG_INF;
                int j1 = 0;
                const int boxCell = bPos[i0 - 1];
                for (int j = 1; j <= k; ++j) {
                    if (!used[j]) {
                        int cur = distTable[j - 1][boxCell] - u[i0] - v[j];
                        if (cur < minv[j]) {
                            minv[j] = cur;
                            way[j] = j0;
                        }
                        if (minv[j] < delta) {
                            delta = minv[j];
                            j1 = j;
                        }
                    }
                }
                for (int j = 0; j <= k; ++j) {
                    if (used[j]) {
                        u[p[j]] += delta;
                        v[j] -= delta;
                    } else {
                        minv[j] -= delta;
                    }
                }
                j0 = j1;
            } while (p[j0] != 0);
            do {
                int j1 = way[j0];
                p[j0] = p[j1];
                j0 = j1;
            } while (j0 != 0);
        }

        int total = -v[0];
        return (total >= MATCH_INF) ? -1 : total;
    }

    // Reconstruct full move string (walks + pushes) from push sequence and verify legality.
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
                int prevCell[64];
                int prevDir[64];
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
            if (nodes[ni].boxes == boxes && nodes[ni].normPlayer == normPlayer) {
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

    vector<PushStep> extractForward(uint32_t nodeIdx) const {
        vector<PushStep> res;
        for (uint32_t cur = nodeIdx; nodes[cur].parent != UINT32_MAX; cur = nodes[cur].parent) {
            res.push_back({nodes[cur].boxFrom, nodes[cur].dir});
        }
        reverse(res.begin(), res.end());
        return res;
    }

    vector<PushStep> extractBackwardAsForward(uint32_t nodeIdx) const {
        vector<PushStep> res;
        for (uint32_t cur = nodeIdx; nodes[cur].parent != UINT32_MAX; cur = nodes[cur].parent) {
            res.push_back({nodes[cur].boxFrom, OPP_DIR[nodes[cur].dir]});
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

    // Forward Weighted A* / GBFS with PI-Corral pruning.
    bool runForwardSearch(int weightG, int weightH, int offGoalBonus, bool useGoalDepth,
                          uint32_t nodeLimit, int timeLimitMs, string& outMoves) {
        nodes.clear();
        memset(table.data(), 0, table.size() * sizeof(uint32_t));
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        uint64_t initReach = floodReach(1ULL << initPlayer, floorMask & ~initBoxes);
        uint8_t initNorm = static_cast<uint8_t>(__builtin_ctzll(initReach));
        int h0 = minMatchCost(initBoxes, fwdBoxDist);
        if (h0 < 0) return false;

        nodes.push_back({initBoxes, UINT32_MAX, initNorm, 0, 0, 0});
        insertState(initBoxes, initNorm, 0);

        vector<uint16_t> gCost;
        gCost.reserve(min<uint32_t>(nodeLimit, 262144));
        gCost.push_back(0);

        priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>> pq;
        pq.push(static_cast<uint64_t>(h0) << 24);

        PushStep moves[128];
        uint32_t popped = 0;
        while (!pq.empty()) {
            if ((++popped & 1023) == 0 && Clock::now() >= deadline) break;
            uint32_t curIdx = static_cast<uint32_t>(pq.top() & 0xFFFFFFULL);
            pq.pop();

            const uint64_t boxes = nodes[curIdx].boxes;
            const uint8_t normP = nodes[curIdx].normPlayer;
            const uint16_t gc = gCost[curIdx];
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

                uint64_t nReach = floodReach(1ULL << b, floorMask & ~nBoxes);
                uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                if (findState(nBoxes, nNorm) != UINT32_MAX) continue;
                if (isFreezeOrCorralDeadlock(nBoxes, nReach)) continue;

                int h = minMatchCost(nBoxes, fwdBoxDist);
                if (h < 0) continue;

                if (nodes.size() >= nodeLimit) return false;
                uint32_t ni = static_cast<uint32_t>(nodes.size());
                nodes.push_back({nBoxes, curIdx, nNorm, static_cast<uint8_t>(b),
                                 static_cast<uint8_t>(d), 0});
                gCost.push_back(static_cast<uint16_t>(gc + 1));
                insertState(nBoxes, nNorm, ni);

                uint64_t prio = static_cast<uint64_t>(weightG) * (gc + 1)
                              + static_cast<uint64_t>(weightH) * h;
                if (offGoalBonus > 0) {
                    prio += static_cast<uint64_t>(offGoalBonus) * __builtin_popcountll(nBoxes & ~goalMask);
                }
                if (useGoalDepth) {
                    prio += static_cast<uint64_t>(goalDepthPenalty(nBoxes)) * 2;
                }
                uint64_t key = ((prio * 1024ULL + static_cast<uint64_t>(h)) << 24) | ni;
                pq.push(key);
            }
        }
        return false;
    }

    // Festival-style Feature-Space Search (FESS) + PI-Corral pruning.
    // Round-robins across 2D feature buckets (boxesOnGoal, hBucket) so deep packing-order
    // local minima cannot trap the search.
    bool runFESS(bool useGoalDepth, uint32_t nodeLimit, int timeLimitMs, string& outMoves) {
        nodes.clear();
        memset(table.data(), 0, table.size() * sizeof(uint32_t));
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        uint64_t initReach = floodReach(1ULL << initPlayer, floorMask & ~initBoxes);
        uint8_t initNorm = static_cast<uint8_t>(__builtin_ctzll(initReach));
        int h0 = minMatchCost(initBoxes, fwdBoxDist);
        if (h0 < 0) return false;

        nodes.push_back({initBoxes, UINT32_MAX, initNorm, 0, 0, 0});
        insertState(initBoxes, initNorm, 0);

        vector<uint16_t> gCost;
        gCost.reserve(min<uint32_t>(nodeLimit, 262144));
        gCost.push_back(0);

        constexpr int H_BINS = 32;
        const int numBuckets = (numBoxes + 1) * H_BINS;
        using MinHeap = priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>>;
        vector<MinHeap> buckets(numBuckets);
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
            if ((++popped & 1023) == 0 && Clock::now() >= deadline) break;
            if (rrCursor >= activeList.size()) rrCursor = 0;
            int bid = activeList[rrCursor];
            auto& heap = buckets[bid];
            uint32_t curIdx = static_cast<uint32_t>(heap.top() & 0xFFFFFFULL);
            heap.pop();
            if (heap.empty()) {
                inActive[bid] = 0;
                activeList[rrCursor] = activeList.back();
                activeList.pop_back();
            } else {
                ++rrCursor;
            }

            const uint64_t boxes = nodes[curIdx].boxes;
            const uint8_t normP = nodes[curIdx].normPlayer;
            const uint16_t gc = gCost[curIdx];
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

                uint64_t nReach = floodReach(1ULL << b, floorMask & ~nBoxes);
                uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                if (findState(nBoxes, nNorm) != UINT32_MAX) continue;
                if (isFreezeOrCorralDeadlock(nBoxes, nReach)) continue;

                int h = minMatchCost(nBoxes, fwdBoxDist);
                if (h < 0) continue;

                if (nodes.size() >= nodeLimit) return false;
                uint32_t ni = static_cast<uint32_t>(nodes.size());
                nodes.push_back({nBoxes, curIdx, nNorm, static_cast<uint8_t>(b),
                                 static_cast<uint8_t>(d), 0});
                gCost.push_back(static_cast<uint16_t>(gc + 1));
                insertState(nBoxes, nNorm, ni);
                pushToBucket(ni, nBoxes, static_cast<uint16_t>(gc + 1), h);
            }
        }
        return false;
    }

    // Pure Backward Pull Search (pulls boxes out of goalMask back to initBoxes).
    bool runBackwardSearch(int weightG, int weightH, uint32_t nodeLimit,
                           int timeLimitMs, string& outMoves) {
        nodes.clear();
        memset(table.data(), 0, table.size() * sizeof(uint32_t));
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        vector<uint16_t> gCost;
        gCost.reserve(min<uint32_t>(nodeLimit, 262144));
        priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>> pq;

        int hb0 = minMatchCost(goalMask, bwdBoxDist);
        if (hb0 < 0) return false;

        uint64_t bwdFree = floorMask & ~goalMask;
        uint64_t unvisited = bwdFree;
        while (unvisited) {
            int p = __builtin_ctzll(unvisited);
            uint64_t comp = floodReach(1ULL << p, bwdFree);
            unvisited &= ~comp;
            uint8_t normP = static_cast<uint8_t>(__builtin_ctzll(comp));
            uint32_t ni = static_cast<uint32_t>(nodes.size());
            nodes.push_back({goalMask, UINT32_MAX, normP, 0, 0, 1});
            gCost.push_back(0);
            insertState(goalMask, normP, ni);
            pq.push((static_cast<uint64_t>(hb0) << 24) | ni);
        }

        uint32_t popped = 0;
        while (!pq.empty()) {
            if ((++popped & 1023) == 0 && Clock::now() >= deadline) break;
            uint32_t curIdx = static_cast<uint32_t>(pq.top() & 0xFFFFFFULL);
            pq.pop();

            const uint64_t boxes = nodes[curIdx].boxes;
            const uint8_t normP = nodes[curIdx].normPlayer;
            const uint16_t gc = gCost[curIdx];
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
                    int h = minMatchCost(nBoxes, bwdBoxDist);
                    if (h < 0) continue;

                    if (nodes.size() >= nodeLimit) return false;
                    uint32_t ni = static_cast<uint32_t>(nodes.size());
                    nodes.push_back({nBoxes, curIdx, nNorm, static_cast<uint8_t>(to),
                                     static_cast<uint8_t>(d), 1});
                    gCost.push_back(static_cast<uint16_t>(gc + 1));
                    insertState(nBoxes, nNorm, ni);

                    uint64_t prio = static_cast<uint64_t>(weightG) * (gc + 1)
                                  + static_cast<uint64_t>(weightH) * h;
                    pq.push(((prio * 1024ULL + static_cast<uint64_t>(h)) << 24) | ni);
                }
            }
        }
        return false;
    }

    // Bidirectional Weighted A* with PI-Corral pruning on forward side and smaller-frontier balance.
    bool runBidirectionalSearch(int weightG, int weightH, uint32_t nodeLimit,
                                int timeLimitMs, string& outMoves) {
        nodes.clear();
        memset(table.data(), 0, table.size() * sizeof(uint32_t));
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        vector<uint16_t> gCost;
        gCost.reserve(min<uint32_t>(nodeLimit, 262144));

        priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>> pqFwd;
        priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>> pqBwd;

        uint64_t initReach = floodReach(1ULL << initPlayer, floorMask & ~initBoxes);
        uint8_t initNorm = static_cast<uint8_t>(__builtin_ctzll(initReach));
        int hf0 = minMatchCost(initBoxes, fwdBoxDist);
        if (hf0 < 0) return false;
        nodes.push_back({initBoxes, UINT32_MAX, initNorm, 0, 0, 0});
        gCost.push_back(0);
        insertState(initBoxes, initNorm, 0);
        pqFwd.push((static_cast<uint64_t>(hf0) << 24) | 0ULL);

        int hb0 = minMatchCost(goalMask, bwdBoxDist);
        if (hb0 >= 0) {
            uint64_t bwdFree = floorMask & ~goalMask;
            uint64_t unvisited = bwdFree;
            while (unvisited) {
                int p = __builtin_ctzll(unvisited);
                uint64_t comp = floodReach(1ULL << p, bwdFree);
                unvisited &= ~comp;
                uint8_t normP = static_cast<uint8_t>(__builtin_ctzll(comp));
                uint32_t existing = findState(goalMask, normP);
                if (existing != UINT32_MAX) {
                    if (nodes[existing].side == 0) {
                        auto pushes = extractForward(existing);
                        if (buildAndVerifyMoves(pushes, outMoves)) return true;
                    }
                    continue;
                }
                uint32_t ni = static_cast<uint32_t>(nodes.size());
                nodes.push_back({goalMask, UINT32_MAX, normP, 0, 0, 1});
                gCost.push_back(0);
                insertState(goalMask, normP, ni);
                pqBwd.push((static_cast<uint64_t>(hb0) << 24) | ni);
            }
        }

        PushStep moves[128];
        uint32_t steps = 0;
        while (!pqFwd.empty() || !pqBwd.empty()) {
            if ((++steps & 1023) == 0 && Clock::now() >= deadline) break;
            if (nodes.size() >= nodeLimit) break;

            // Expand the smaller frontier to maximize meet-in-the-middle overlap.
            bool expandFwd = !pqFwd.empty() && (pqBwd.empty() || pqFwd.size() <= pqBwd.size());
            if (expandFwd) {
                uint32_t curIdx = static_cast<uint32_t>(pqFwd.top() & 0xFFFFFFULL);
                pqFwd.pop();
                const uint64_t boxes = nodes[curIdx].boxes;
                const uint8_t normP = nodes[curIdx].normPlayer;
                const uint16_t gc = gCost[curIdx];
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
                    uint64_t nReach = floodReach(1ULL << b, floorMask & ~nBoxes);
                    uint8_t nNorm = static_cast<uint8_t>(__builtin_ctzll(nReach));

                    uint32_t ex = findState(nBoxes, nNorm);
                    if (ex != UINT32_MAX) {
                        if (nodes[ex].side == 1) {
                            auto pushes = extractForward(curIdx);
                            pushes.push_back({b, d});
                            auto tail = extractBackwardAsForward(ex);
                            pushes.insert(pushes.end(), tail.begin(), tail.end());
                            if (buildAndVerifyMoves(pushes, outMoves)) return true;
                        }
                        continue;
                    }
                    if (isFreezeOrCorralDeadlock(nBoxes, nReach)) continue;
                    int h = minMatchCost(nBoxes, fwdBoxDist);
                    if (h < 0) continue;

                    if (nodes.size() >= nodeLimit) return false;
                    uint32_t ni = static_cast<uint32_t>(nodes.size());
                    nodes.push_back({nBoxes, curIdx, nNorm, static_cast<uint8_t>(b),
                                     static_cast<uint8_t>(d), 0});
                    gCost.push_back(static_cast<uint16_t>(gc + 1));
                    insertState(nBoxes, nNorm, ni);

                    uint64_t prio = static_cast<uint64_t>(weightG) * (gc + 1)
                                  + static_cast<uint64_t>(weightH) * h;
                    pqFwd.push(((prio * 1024ULL + static_cast<uint64_t>(h)) << 24) | ni);
                }
            } else {
                uint32_t curIdx = static_cast<uint32_t>(pqBwd.top() & 0xFFFFFFULL);
                pqBwd.pop();
                const uint64_t boxes = nodes[curIdx].boxes;
                const uint8_t normP = nodes[curIdx].normPlayer;
                const uint16_t gc = gCost[curIdx];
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
                            if (nodes[ex].side == 0) {
                                auto pushes = extractForward(ex);
                                pushes.push_back({to, OPP_DIR[d]});
                                auto tail = extractBackwardAsForward(curIdx);
                                pushes.insert(pushes.end(), tail.begin(), tail.end());
                                if (buildAndVerifyMoves(pushes, outMoves)) return true;
                            }
                            continue;
                        }

                        int h = minMatchCost(nBoxes, bwdBoxDist);
                        if (h < 0) continue;

                        if (nodes.size() >= nodeLimit) return false;
                        uint32_t ni = static_cast<uint32_t>(nodes.size());
                        nodes.push_back({nBoxes, curIdx, nNorm, static_cast<uint8_t>(to),
                                         static_cast<uint8_t>(d), 1});
                        gCost.push_back(static_cast<uint16_t>(gc + 1));
                        insertState(nBoxes, nNorm, ni);

                        uint64_t prio = static_cast<uint64_t>(weightG) * (gc + 1)
                                      + static_cast<uint64_t>(weightH) * h;
                        pqBwd.push(((prio * 1024ULL + static_cast<uint64_t>(h)) << 24) | ni);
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
        // Phase 1: Fast Weighted A* (w=3) + PI-Corral — solves most levels in < 10 ms.
        if (runForwardSearch(1, 3, 2, false, 150000, 250, ans)) return ans;

        // Phase 2: Feature-Space Search (FESS) + PI-Corral — escapes deep packing local minima.
        if (runFESS(false, 450000, 800, ans)) return ans;

        // Phase 3: Pure Backward Pull Search (w=2 & GBFS) — crushes tight goal-room puzzles.
        if (runBackwardSearch(1, 2, 300000, 400, ans)) return ans;
        if (runBackwardSearch(0, 1, 300000, 350, ans)) return ans;

        // Phase 4: Bidirectional Meet-in-the-Middle Weighted A* (w=2) + PI-Corral.
        if (runBidirectionalSearch(1, 2, 800000, 1000, ans)) return ans;

        // Phase 5: Deep FESS with goal-depth guidance + PI-Corral.
        if (runFESS(true, MAX_NODES, 1100, ans)) return ans;

        // Phase 6: Push-optimal A* (w=1) + PI-Corral fallback.
        if (runForwardSearch(1, 1, 0, false, MAX_NODES, 950, ans)) return ans;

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

    // Trim any common leading blank columns in case input is indented.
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
    // Only cells inside the closed room reachable from the player are valid floor cells.
    solver.floorMask = floodReach(1ULL << solver.initPlayer, nonWall);
    // Strip any already-solved boxes sitting in disconnected pockets outside the room.
    uint64_t solvedOutside = (solver.initBoxes & solver.goalMask) & ~solver.floorMask;
    solver.initBoxes &= ~solvedOutside;
    solver.goalMask &= ~solvedOutside;

    string plan = solver.solve();
    cout << plan << '\n';
    return 0;
}
