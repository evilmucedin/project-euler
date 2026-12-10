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
    uint8_t boxFrom;  // forward: box cell before push; backward: box cell after push (before pull)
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

    // Static goal depth bonus: higher penalty for filling shallow goals while deeper goals are empty.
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
                    // Box pushed from prev to c in direction d: player stands at prev - DIR_DELTA[d].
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

        // Forward push BFS from each initial box for backward pull search distances & dead squares.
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

        // Compute goal depth (fewer floor neighbors = deeper / more corner-like goal).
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
            // Frozen boxes on goals act as permanent walls: player must still be able to
            // reach every remaining non-goal box and every empty goal.
            uint64_t permFree = floorMask & ~frozen;
            uint64_t permReach = floodReach(reachMask, permFree);
            if ((boxes & ~goalMask) & ~permReach) return true;
            if ((goalMask & ~boxes) & ~permReach) return true;
        }
        return false;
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
                minv[j] = MATCH_INF * 10;
                used[j] = false;
            }
            do {
                used[j0] = true;
                int i0 = p[j0];
                int delta = MATCH_INF * 10;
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

    // Look up (boxes, normPlayer) in `table`. Returns node index or UINT32_MAX if absent.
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
            // Backward pull moved box from `origBox` to `pulledTo` (= nodes[cur].boxFrom) in dir `d`.
            // Forward push moves box from `pulledTo` back to `origBox` in direction OPP_DIR[d].
            res.push_back({nodes[cur].boxFrom, OPP_DIR[nodes[cur].dir]});
        }
        return res;
    }

    // Search modes:
    // weightG = 0 => Greedy Best-First; weightG = 1, weightH = w => Weighted A*.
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

        // Min-heap storing (priority << 24) | nodeIdx.
        priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>> pq;
        pq.push(static_cast<uint64_t>(h0) << 24);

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
                    int opp = OPP_DIR[d];
                    if (!validStep(b, opp) || !validStep(b, d)) continue;
                    int stand = b + DIR_DELTA[opp];
                    if (!(reach & (1ULL << stand))) continue;
                    int to = b + DIR_DELTA[d];
                    if (!(freeMask & (1ULL << to))) continue;
                    if (fwdDeadMask & (1ULL << to)) continue;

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
                        int off = __builtin_popcountll(nBoxes & ~goalMask);
                        prio += static_cast<uint64_t>(offGoalBonus) * off;
                    }
                    if (useGoalDepth) {
                        // Prefer filling deeper goals first (penalize empty deep goals).
                        uint64_t emptyGoals = goalMask & ~nBoxes;
                        int pen = 0;
                        while (emptyGoals) {
                            int gp = __builtin_ctzll(emptyGoals);
                            emptyGoals &= emptyGoals - 1;
                            pen += goalDepth[gp];
                        }
                        prio += static_cast<uint64_t>(pen) * 2;
                    }
                    // Secondary tie-breaker: prefer smaller h.
                    uint64_t key = ((prio * 1024ULL + static_cast<uint64_t>(h)) << 24) | ni;
                    pq.push(key);
                }
            }
        }
        return false;
    }

    // Bidirectional Weighted A* (forward push + backward pull meeting in the middle).
    bool runBidirectionalSearch(int weightG, int weightH, uint32_t nodeLimit,
                                int timeLimitMs, string& outMoves) {
        nodes.clear();
        memset(table.data(), 0, table.size() * sizeof(uint32_t));
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        vector<uint16_t> gCost;
        gCost.reserve(min<uint32_t>(nodeLimit, 262144));

        priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>> pqFwd;
        priority_queue<uint64_t, vector<uint64_t>, greater<uint64_t>> pqBwd;

        // Seed forward state.
        uint64_t initReach = floodReach(1ULL << initPlayer, floorMask & ~initBoxes);
        uint8_t initNorm = static_cast<uint8_t>(__builtin_ctzll(initReach));
        int hf0 = minMatchCost(initBoxes, fwdBoxDist);
        if (hf0 < 0) return false;
        nodes.push_back({initBoxes, UINT32_MAX, initNorm, 0, 0, 0});
        gCost.push_back(0);
        insertState(initBoxes, initNorm, 0);
        pqFwd.push((static_cast<uint64_t>(hf0) << 24) | 0ULL);

        // Seed one backward start state per connected component of floorMask & ~goalMask.
        uint64_t bwdFree = floorMask & ~goalMask;
        uint64_t unvisited = bwdFree;
        while (unvisited) {
            int p = __builtin_ctzll(unvisited);
            uint64_t comp = floodReach(1ULL << p, bwdFree);
            unvisited &= ~comp;
            uint8_t normP = static_cast<uint8_t>(__builtin_ctzll(comp));
            int hb0 = minMatchCost(goalMask, bwdBoxDist);
            if (hb0 < 0) continue;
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

        uint32_t steps = 0;
        while (!pqFwd.empty() || !pqBwd.empty()) {
            if ((++steps & 1023) == 0 && Clock::now() >= deadline) break;
            if (nodes.size() >= nodeLimit) break;

            // Alternate between forward and backward expansions.
            bool expandFwd = !pqFwd.empty() && (pqBwd.empty() || (steps & 1) == 0);
            if (expandFwd) {
                uint32_t curIdx = static_cast<uint32_t>(pqFwd.top() & 0xFFFFFFULL);
                pqFwd.pop();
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
                        int opp = OPP_DIR[d];
                        if (!validStep(b, opp) || !validStep(b, d)) continue;
                        int stand = b + DIR_DELTA[opp];
                        if (!(reach & (1ULL << stand))) continue;
                        int to = b + DIR_DELTA[d];
                        if (!(freeMask & (1ULL << to))) continue;
                        if (fwdDeadMask & (1ULL << to)) continue;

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
                        // Pull box from b to `to = b + dir[d]`: player must reach `to` AND `stand = to + dir[d]` must be free.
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
        // Phase 1: Fast Weighted A* (w=3) — solves most levels in < 20 ms with compact solutions.
        if (runForwardSearch(1, 3, 2, false, 150000, 250, ans)) return ans;

        // Phase 2: Greedy Best-First Search with goal-depth guidance — drills through deep levels.
        if (runForwardSearch(0, 4, 2, true, 250000, 400, ans)) return ans;

        // Phase 3: Bidirectional Weighted A* (w=2) — crushes tight goal-room packing puzzles.
        if (runBidirectionalSearch(1, 2, 500000, 900, ans)) return ans;

        // Phase 4: Weighted A* (w=2) with goal-depth heuristic, deeper budget.
        if (runForwardSearch(1, 2, 1, true, 700000, 1000, ans)) return ans;

        // Phase 5: Bidirectional Greedy Best-First Search.
        if (runBidirectionalSearch(0, 1, 700000, 900, ans)) return ans;

        // Phase 6: Push-optimal A* (w=1) fallback.
        if (runForwardSearch(1, 1, 0, false, MAX_NODES, 1400, ans)) return ans;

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

    string plan = solver.solve();
    cout << plan << '\n';
    return 0;
}
