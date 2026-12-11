#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <numeric>
#include <random>
#include <vector>

using namespace std;

namespace {

using Clock = chrono::steady_clock;

constexpr int MAX_SUM = 10001;
constexpr int MAX_WORDS = (MAX_SUM + 63) / 64;  // 157

// Dynamic-width bitset operating only on the active prefix of 64-bit words.
struct DynBits {
    uint64_t w[MAX_WORDS];

    inline void resetOne(int nWords) {
        memset(w, 0, static_cast<size_t>(nWords) * sizeof(uint64_t));
        w[0] = 1ULL;
    }

    inline void copyFrom(const DynBits& o, int nWords) {
        memcpy(w, o.w, static_cast<size_t>(nWords) * sizeof(uint64_t));
    }

    inline bool test(int bit) const {
        return ((w[bit >> 6] >> (bit & 63)) & 1ULL) != 0ULL;
    }

    // In-place: this |= (this << shift), truncated to nWords words.
    inline void orShiftInPlace(int shift, int nWords) {
        const int wordShift = shift >> 6;
        if (wordShift >= nWords) return;
        const int bitShift = shift & 63;
        if (bitShift == 0) {
            for (int i = nWords - 1; i >= wordShift; --i) {
                w[i] |= w[i - wordShift];
            }
        } else {
            const int invShift = 64 - bitShift;
            for (int i = nWords - 1; i > wordShift; --i) {
                w[i] |= (w[i - wordShift] << bitShift) |
                        (w[i - wordShift - 1] >> invShift);
            }
            w[wordShift] |= (w[0] << bitShift);
        }
    }

    // dst = src | (src << shift), truncated to nWords words.
    static inline void orShiftCopy(const DynBits& src, DynBits& dst, int shift, int nWords) {
        const int wordShift = shift >> 6;
        if (wordShift >= nWords) {
            dst.copyFrom(src, nWords);
            return;
        }
        const int bitShift = shift & 63;
        for (int i = 0; i < wordShift; ++i) dst.w[i] = src.w[i];
        if (bitShift == 0) {
            for (int i = wordShift; i < nWords; ++i) {
                dst.w[i] = src.w[i] | src.w[i - wordShift];
            }
        } else {
            const int invShift = 64 - bitShift;
            dst.w[wordShift] = src.w[wordShift] | (src.w[0] << bitShift);
            for (int i = wordShift + 1; i < nWords; ++i) {
                dst.w[i] = src.w[i] | (src.w[i - wordShift] << bitShift) |
                           (src.w[i - wordShift - 1] >> invShift);
            }
        }
    }
};

inline int wordsFor(int maxBit) {
    return (maxBit >> 6) + 1;
}

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

// Fixed-size 128-bit open-addressing hash table (16 MB) with O(used) reset.
struct DeadTable {
    static constexpr uint32_t SIZE = 1U << 20;  // 1,048,576 * 16 B = 16 MB
    static constexpr uint32_t MASK = SIZE - 1;
    static constexpr uint32_t MAX_LOAD = (SIZE * 3) / 5;

    struct Slot {
        uint64_t h1 = 0;
        uint64_t h2 = 0;
    };

    vector<Slot> table;
    vector<uint32_t> touched;

    DeadTable() : table(SIZE) {
        touched.reserve(65536);
    }

    void clear() {
        for (uint32_t idx : touched) {
            table[idx].h1 = 0;
            table[idx].h2 = 0;
        }
        touched.clear();
    }

    inline bool contains(uint64_t h1, uint64_t h2) const {
        if (h1 == 0) h1 = 1;
        uint32_t idx = static_cast<uint32_t>(h1) & MASK;
        while (table[idx].h1 != 0) {
            if (table[idx].h1 == h1 && table[idx].h2 == h2) return true;
            idx = (idx + 1) & MASK;
        }
        return false;
    }

    inline void insert(uint64_t h1, uint64_t h2) {
        if (touched.size() >= MAX_LOAD) return;
        if (h1 == 0) h1 = 1;
        uint32_t idx = static_cast<uint32_t>(h1) & MASK;
        while (table[idx].h1 != 0) {
            if (table[idx].h1 == h1 && table[idx].h2 == h2) return;
            idx = (idx + 1) & MASK;
        }
        table[idx].h1 = h1;
        table[idx].h2 = h2;
        touched.push_back(idx);
    }
};

// Static 128-bit Zobrist keys initialized once per process.
struct ZobristKeys {
    array<uint64_t, 12> zBin1{}, zBin2{};
    array<array<uint64_t, 102>, 102> zCnt1{}, zCnt2{};

    ZobristKeys() {
        uint64_t s = 0x1394BEEFCAFE0001ULL;
        for (int b = 0; b < 12; ++b) {
            zBin1[b] = splitmix64(++s);
            zBin2[b] = splitmix64(++s);
        }
        for (int i = 0; i < 102; ++i) {
            for (int c = 0; c < 102; ++c) {
                zCnt1[i][c] = splitmix64(++s);
                zCnt2[i][c] = splitmix64(++s);
            }
        }
    }
};

const ZobristKeys& zobrist() {
    static const ZobristKeys keys;
    return keys;
}

struct Instance {
    int n = 0;
    int m = 0;
    vector<int> ships;
    vector<int> rows;
};

bool verifySolution(const Instance& inst, const vector<vector<int>>& ans) {
    if (static_cast<int>(ans.size()) != inst.m) return false;
    vector<int> used;
    used.reserve(inst.n);
    for (int b = 0; b < inst.m; ++b) {
        if (ans[b].empty()) return false;
        int sum = 0;
        for (int x : ans[b]) {
            sum += x;
            used.push_back(x);
        }
        if (sum != inst.rows[b]) return false;
    }
    if (static_cast<int>(used.size()) != inst.n) return false;
    vector<int> orig = inst.ships;
    sort(orig.begin(), orig.end());
    sort(used.begin(), used.end());
    return orig == used;
}

// Engine 0: Exact 2-bin subset-sum solver using DynBits.
bool solveTwoBins(const vector<int>& items, int c0, int c1,
                  vector<int>& out0, vector<int>& out1) {
    out0.clear();
    out1.clear();
    if (c0 == 0) {
        out1 = items;
        return true;
    }
    if (c1 == 0) {
        out0 = items;
        return true;
    }
    const bool swapped = (c0 > c1);
    const int target = swapped ? c1 : c0;
    const int nWords = wordsFor(target);
    const int k = static_cast<int>(items.size());
    static vector<DynBits> dp;
    if (static_cast<int>(dp.size()) <= k) dp.resize(k + 1);
    dp[0].resetOne(nWords);
    for (int i = 0; i < k; ++i) {
        DynBits::orShiftCopy(dp[i], dp[i + 1], items[i], nWords);
    }
    if (!dp[k].test(target)) return false;

    int rem = target;
    vector<int>& tOut = swapped ? out1 : out0;
    vector<int>& rOut = swapped ? out0 : out1;
    for (int i = k - 1; i >= 0; --i) {
        if (rem >= items[i] && dp[i].test(rem - items[i])) {
            tOut.push_back(items[i]);
            rem -= items[i];
        } else {
            rOut.push_back(items[i]);
        }
    }
    return true;
}

// Find a subset of `items` whose sum is as close to `target` as possible.
int subsetSumClosest(const vector<int>& items, int target,
                     vector<int>& chosen, vector<int>& rest) {
    chosen.clear();
    rest.clear();
    const int k = static_cast<int>(items.size());
    int total = 0;
    for (int x : items) total += x;
    const int nWords = wordsFor(total);
    static vector<DynBits> dp;
    if (static_cast<int>(dp.size()) <= k) dp.resize(k + 1);
    dp[0].resetOne(nWords);
    for (int i = 0; i < k; ++i) {
        DynBits::orShiftCopy(dp[i], dp[i + 1], items[i], nWords);
    }
    int best = 0;
    const int clamped = min(target, total);
    for (int d = 0; d <= total; ++d) {
        if (clamped - d >= 0 && dp[k].test(clamped - d)) {
            best = clamped - d;
            break;
        }
        if (clamped + d <= total && dp[k].test(clamped + d)) {
            best = clamped + d;
            break;
        }
    }
    int rem = best;
    for (int i = k - 1; i >= 0; --i) {
        if (rem >= items[i] && dp[i].test(rem - items[i])) {
            chosen.push_back(items[i]);
            rem -= items[i];
        } else {
            rest.push_back(items[i]);
        }
    }
    return best;
}

// Count distinct multisets summing to each capacity up to maxCap (capped at 1e18).
vector<uint64_t> countMultisetWays(const vector<int>& vals, const vector<int>& cnt, int maxCap) {
    constexpr uint64_t CAP = 1000000000000000000ULL;
    vector<uint64_t> dp(maxCap + 1, 0), ndp(maxCap + 1, 0);
    dp[0] = 1;
    const int d = static_cast<int>(vals.size());
    for (int i = 0; i < d; ++i) {
        int c = cnt[i];
        int w = vals[i];
        if (c == 0 || w > maxCap) continue;
        for (int r = 0; r < w; ++r) {
            uint64_t win = 0;
            for (int pos = r; pos <= maxCap; pos += w) {
                uint64_t cur = dp[pos];
                uint64_t sum = cur + win;
                ndp[pos] = (sum > CAP) ? CAP : sum;
                win += cur;
                if (win > CAP) win = CAP;
                int old = pos - c * w;
                if (old >= 0 && win < CAP) {
                    win = (win >= dp[old]) ? (win - dp[old]) : 0;
                }
            }
        }
        dp.swap(ndp);
    }
    return dp;
}

// Engine 1: Memoized Bin-by-Bin backtracking with 128-bit Zobrist DeadTable,
// active-item-compacted DynBits suffix reachability, forced large-item propagation,
// canonical item anchoring for equal-capacity suffixes, and feasibility-first 2-bin leaf.
struct BinByBinSolver {
    enum class BinOrder { RootMRV, SmallestFirst, LargestFirst, Random };
    enum class ShipOrder { Desc, Asc, Random };

    int m = 0;
    int d = 0;
    vector<int> vals;
    vector<int> cnt;
    vector<int> binIdxMap;
    vector<int> cap;
    vector<int> remBinSum;
    vector<int> maxRemCap;
    vector<bool> allRemEqual;
    vector<vector<int>> reqSums;
    vector<vector<int>> takeVec;
    vector<vector<int>> activeList;  // activeList[b] = indices with cnt > 0 && vals <= remTarget
    vector<vector<DynBits>> sufReach;
    vector<vector<int>> sol;
    ShipOrder shipOrder = ShipOrder::Desc;
    bool randomTakeOrder = false;
    mt19937 rng;

    uint64_t curH1 = 0, curH2 = 0;
    DeadTable* dead = nullptr;

    int64_t states = 0;
    int64_t stateBudget = 0;
    int64_t fillSteps = 0;
    Clock::time_point deadline;
    bool aborted = false;

    inline bool checkFillTime() {
        if (aborted) return true;
        if ((++fillSteps & 4095) == 0 && Clock::now() >= deadline) {
            aborted = true;
            return true;
        }
        return false;
    }

    inline void updateCnt(int idx, int newC) {
        const auto& zk = zobrist();
        const int oldC = cnt[idx];
        if (oldC == newC) return;
        curH1 ^= zk.zCnt1[idx][oldC] ^ zk.zCnt1[idx][newC];
        curH2 ^= zk.zCnt2[idx][oldC] ^ zk.zCnt2[idx][newC];
        cnt[idx] = newC;
    }

    bool quickFeasible(int b) const {
        int totalItems = 0;
        int minW = 101, maxW = 0;
        for (int i = 0; i < d; ++i) {
            if (cnt[i] > 0) {
                totalItems += cnt[i];
                if (vals[i] < minW) minW = vals[i];
                if (vals[i] > maxW) maxW = vals[i];
            }
        }
        if (maxW > maxRemCap[b]) return false;
        int minSlots = 0, maxSlots = 0;
        for (int j = b; j < m; ++j) {
            minSlots += (cap[j] + maxW - 1) / maxW;
            maxSlots += cap[j] / minW;
        }
        if (totalItems < minSlots || totalItems > maxSlots) return false;

        if (shipOrder == ShipOrder::Desc) {
            int acc = 0;
            for (int i = 0; i < d; ++i) {
                if (cnt[i] == 0) continue;
                acc += cnt[i];
                int w = vals[i];
                if (w * 2 <= maxRemCap[b]) break;
                int capSlots = 0;
                for (int j = b; j < m; ++j) capSlots += cap[j] / w;
                if (acc > capSlots) return false;
            }
        }
        return true;
    }

    // Build suffix reachability only over compacted active items for bin `b`.
    bool buildActiveSufReach(int b, int target) {
        auto& act = activeList[b];
        act.clear();
        for (int i = 0; i < d; ++i) {
            if (cnt[i] > 0 && vals[i] <= target) act.push_back(i);
        }
        const int k = static_cast<int>(act.size());
        const int nWords = wordsFor(target);
        auto& sr = sufReach[b];
        sr[k].resetOne(nWords);
        for (int pos = k - 1; pos >= 0; --pos) {
            const int idx = act[pos];
            sr[pos].copyFrom(sr[pos + 1], nWords);
            int c = cnt[idx];
            const int w = vals[idx];
            const int maxUseful = min(c, target / w);
            c = maxUseful;
            for (int p = 1; c > 0; p <<= 1) {
                int take = min(p, c);
                c -= take;
                sr[pos].orShiftInPlace(take * w, nWords);
            }
        }
        return sr[0].test(target);
    }

    // Check reachability of remaining bins (and mirrored bipartitions when half <= 1600).
    bool checkRemainingReachable(int b) const {
        const int half = remBinSum[b] / 2;
        const int maxIndiv = min(maxRemCap[b], half);
        const int checkLim = (half <= 1600) ? half : maxIndiv;
        const int nWords = wordsFor(checkLim);
        static DynBits reach;
        reach.resetOne(nWords);
        for (int i = 0; i < d; ++i) {
            int c = cnt[i];
            if (c == 0) continue;
            const int w = vals[i];
            if (w > checkLim) continue;
            c = min(c, checkLim / w);
            for (int p = 1; c > 0; p <<= 1) {
                int take = min(p, c);
                c -= take;
                reach.orShiftInPlace(take * w, nWords);
            }
        }
        if (checkLim == half) {
            for (int s : reqSums[b]) {
                if (!reach.test(s)) return false;
            }
        } else {
            const int tot = remBinSum[b];
            for (int j = b; j < m; ++j) {
                int s = cap[j];
                if (s > half) s = tot - s;
                if (s <= checkLim && !reach.test(s)) return false;
            }
        }
        return true;
    }

    // Fast feasibility-only check for 2-bin leaf using binary-split DynBits (zero alloc).
    bool feasibleTwoBins() const {
        const int target = min(cap[m - 2], cap[m - 1]);
        const int nWords = wordsFor(target);
        static DynBits bits;
        bits.resetOne(nWords);
        for (int i = 0; i < d; ++i) {
            int c = cnt[i];
            if (c == 0) continue;
            const int w = vals[i];
            if (w > target) continue;
            c = min(c, target / w);
            for (int p = 1; c > 0; p <<= 1) {
                int take = min(p, c);
                c -= take;
                bits.orShiftInPlace(take * w, nWords);
            }
            if (bits.test(target)) return true;
        }
        return bits.test(target);
    }

    bool fillBin(int b, int pos, int rem) {
        if (checkFillTime()) return false;
        const auto& act = activeList[b];
        const int k = static_cast<int>(act.size());
        while (pos < k && vals[act[pos]] > rem) ++pos;
        if (rem == 0) {
            return solveBin(b + 1);
        }
        if (pos == k) return false;

        const int idx = act[pos];
        const int c = cnt[idx];
        const int w = vals[idx];
        const int maxTake = min(c, rem / w);
        const auto& nextReach = sufReach[b][pos + 1];

        auto tryTake = [&](int t) -> bool {
            const int nrem = rem - t * w;
            if (!nextReach.test(nrem)) return false;
            updateCnt(idx, c - t);
            takeVec[b][idx] += t;
            bool ok = (nrem == 0) ? solveBin(b + 1) : fillBin(b, pos + 1, nrem);
            if (ok) return true;
            takeVec[b][idx] -= t;
            updateCnt(idx, c);
            return false;
        };

        if (!randomTakeOrder) {
            if (shipOrder == ShipOrder::Asc) {
                for (int t = 0; t <= maxTake; ++t) {
                    if (tryTake(t)) return true;
                    if (aborted) return false;
                }
            } else {
                for (int t = maxTake; t >= 0; --t) {
                    if (tryTake(t)) return true;
                    if (aborted) return false;
                }
            }
        } else {
            int valid[100];
            int vc = 0;
            for (int t = 0; t <= maxTake; ++t) {
                if (nextReach.test(rem - t * w)) valid[vc++] = t;
            }
            if (vc > 1) shuffle(valid, valid + vc, rng);
            for (int j = 0; j < vc; ++j) {
                if (tryTake(valid[j])) return true;
                if (aborted) return false;
            }
        }
        return false;
    }

    bool solveBin(int b) {
        if (aborted) return false;
        const auto& zk = zobrist();
        const uint64_t kh1 = curH1 ^ zk.zBin1[b];
        const uint64_t kh2 = curH2 ^ zk.zBin2[b];
        if (dead != nullptr && dead->contains(kh1, kh2)) return false;

        if (b == m - 2) {
            if (!feasibleTwoBins()) {
                if (dead != nullptr) dead->insert(kh1, kh2);
                return false;
            }
            vector<int> remItems;
            remItems.reserve(100);
            for (int i = 0; i < d; ++i) {
                for (int c = 0; c < cnt[i]; ++c) remItems.push_back(vals[i]);
            }
            vector<int> out0, out1;
            if (!solveTwoBins(remItems, cap[m - 2], cap[m - 1], out0, out1)) {
                return false;
            }
            sol.assign(m, {});
            for (int j = 0; j < m - 2; ++j) {
                auto& dst = sol[binIdxMap[j]];
                for (int i = 0; i < d; ++i) {
                    for (int c = 0; c < takeVec[j][i]; ++c) dst.push_back(vals[i]);
                }
            }
            sol[binIdxMap[m - 2]] = std::move(out0);
            sol[binIdxMap[m - 1]] = std::move(out1);
            return true;
        }

        if (++states > stateBudget || ((states & 63) == 0 && Clock::now() >= deadline)) {
            aborted = true;
            return false;
        }

        if (!quickFeasible(b) || !checkRemainingReachable(b)) {
            if (dead != nullptr) dead->insert(kh1, kh2);
            return false;
        }

        // Forced items: any remaining item larger than maxRemCap[b + 1] MUST go into bin `b`.
        int remTarget = cap[b];
        vector<pair<int, int>> forced;
        const int maxLater = maxRemCap[b + 1];
        for (int i = 0; i < d; ++i) {
            if (cnt[i] > 0 && vals[i] > maxLater) {
                int need = cnt[i] * vals[i];
                if (need > remTarget) {
                    for (const auto& kv : forced) {
                        takeVec[b][kv.first] -= kv.second;
                        updateCnt(kv.first, cnt[kv.first] + kv.second);
                    }
                    if (dead != nullptr) dead->insert(kh1, kh2);
                    return false;
                }
                forced.push_back({i, cnt[i]});
                remTarget -= need;
                takeVec[b][i] += cnt[i];
                updateCnt(i, 0);
            }
        }

        // Canonical item anchoring when all remaining bins b..m-1 have equal capacity.
        // Sound with DeadTable because anchorIdx depends only on (b, cnt[]).
        int anchorIdx = -1;
        if (allRemEqual[b] && remTarget > 0) {
            for (int i = 0; i < d; ++i) {
                if (cnt[i] == 0) continue;
                if (anchorIdx == -1 || cnt[i] < cnt[anchorIdx] ||
                    (cnt[i] == cnt[anchorIdx] && vals[i] > vals[anchorIdx])) {
                    anchorIdx = i;
                }
            }
            if (anchorIdx != -1) {
                if (vals[anchorIdx] > remTarget) {
                    for (const auto& kv : forced) {
                        takeVec[b][kv.first] -= kv.second;
                        updateCnt(kv.first, cnt[kv.first] + kv.second);
                    }
                    if (dead != nullptr) dead->insert(kh1, kh2);
                    return false;
                }
                remTarget -= vals[anchorIdx];
                takeVec[b][anchorIdx] += 1;
                updateCnt(anchorIdx, cnt[anchorIdx] - 1);
            }
        }

        auto undoForced = [&]() {
            if (anchorIdx != -1) {
                takeVec[b][anchorIdx] -= 1;
                updateCnt(anchorIdx, cnt[anchorIdx] + 1);
            }
            for (const auto& kv : forced) {
                takeVec[b][kv.first] -= kv.second;
                updateCnt(kv.first, cnt[kv.first] + kv.second);
            }
        };

        bool ok = false;
        if (remTarget == 0) {
            ok = solveBin(b + 1);
        } else if (buildActiveSufReach(b, remTarget)) {
            ok = fillBin(b, 0, remTarget);
        }

        if (ok) return true;
        undoForced();
        if (!aborted && dead != nullptr) {
            dead->insert(kh1, kh2);
        }
        return false;
    }

    bool run(const Instance& inst, BinOrder bOrd, ShipOrder sOrd,
             bool randTake, int64_t maxStates, int timeLimitMs,
             uint32_t seed, DeadTable* deadTable, vector<vector<int>>& outSol,
             vector<int>* outBinOrder = nullptr) {
        m = inst.m;
        shipOrder = sOrd;
        randomTakeOrder = randTake;
        rng.seed(seed);
        dead = deadTable;
        if (dead != nullptr) dead->clear();

        states = 0;
        stateBudget = maxStates;
        fillSteps = 0;
        deadline = Clock::now() + chrono::milliseconds(timeLimitMs);
        aborted = false;

        array<int, 101> freq{};
        for (int x : inst.ships) ++freq[x];
        vals.clear();
        cnt.clear();
        for (int v = 100; v >= 1; --v) {
            if (freq[v] > 0) {
                vals.push_back(v);
                cnt.push_back(freq[v]);
            }
        }
        d = static_cast<int>(vals.size());
        if (sOrd == ShipOrder::Asc) {
            reverse(vals.begin(), vals.end());
            reverse(cnt.begin(), cnt.end());
        } else if (sOrd == ShipOrder::Random) {
            vector<int> perm(d);
            iota(perm.begin(), perm.end(), 0);
            shuffle(perm.begin(), perm.end(), rng);
            vector<int> nv(d), nc(d);
            for (int i = 0; i < d; ++i) {
                nv[i] = vals[perm[i]];
                nc[i] = cnt[perm[i]];
            }
            vals.swap(nv);
            cnt.swap(nc);
        }

        binIdxMap.resize(m);
        iota(binIdxMap.begin(), binIdxMap.end(), 0);
        if (bOrd == BinOrder::RootMRV) {
            int maxC = *max_element(inst.rows.begin(), inst.rows.end());
            auto ways = countMultisetWays(vals, cnt, maxC);
            sort(binIdxMap.begin(), binIdxMap.end(), [&](int a, int b) {
                if (ways[inst.rows[a]] != ways[inst.rows[b]]) {
                    return ways[inst.rows[a]] < ways[inst.rows[b]];
                }
                return inst.rows[a] < inst.rows[b];
            });
        } else if (bOrd == BinOrder::SmallestFirst) {
            sort(binIdxMap.begin(), binIdxMap.end(),
                 [&](int a, int b) { return inst.rows[a] < inst.rows[b]; });
        } else if (bOrd == BinOrder::LargestFirst) {
            sort(binIdxMap.begin(), binIdxMap.end(),
                 [&](int a, int b) { return inst.rows[a] > inst.rows[b]; });
        } else {
            shuffle(binIdxMap.begin(), binIdxMap.end(), rng);
        }
        if (outBinOrder != nullptr) *outBinOrder = binIdxMap;

        cap.resize(m);
        for (int i = 0; i < m; ++i) cap[i] = inst.rows[binIdxMap[i]];

        if (m == 2) {
            vector<int> o0, o1;
            if (!solveTwoBins(inst.ships, cap[0], cap[1], o0, o1)) return false;
            outSol.assign(2, {});
            outSol[binIdxMap[0]] = std::move(o0);
            outSol[binIdxMap[1]] = std::move(o1);
            return true;
        }

        remBinSum.assign(m, 0);
        maxRemCap.assign(m, 0);
        allRemEqual.assign(m, true);
        reqSums.assign(m, {});
        for (int b = m - 1; b >= 0; --b) {
            remBinSum[b] = cap[b] + (b + 1 < m ? remBinSum[b + 1] : 0);
            maxRemCap[b] = max(cap[b], b + 1 < m ? maxRemCap[b + 1] : 0);
            allRemEqual[b] = (b == m - 1) ? true : (cap[b] == cap[b + 1] && allRemEqual[b + 1]);
        }
        for (int b = 0; b < m - 2; ++b) {
            const int cntRem = m - b;
            const int tot = remBinSum[b];
            const int half = tot / 2;
            vector<int> ss;
            ss.reserve(1 << cntRem);
            ss.push_back(0);
            for (int j = b; j < m; ++j) {
                const size_t sz = ss.size();
                for (size_t k = 0; k < sz; ++k) ss.push_back(ss[k] + cap[j]);
            }
            for (int x : ss) {
                if (x > 0 && x < tot) {
                    int mval = (x <= half) ? x : (tot - x);
                    reqSums[b].push_back(mval);
                }
            }
            sort(reqSums[b].begin(), reqSums[b].end());
            reqSums[b].erase(unique(reqSums[b].begin(), reqSums[b].end()), reqSums[b].end());
        }

        const auto& zk = zobrist();
        curH1 = 0;
        curH2 = 0;
        for (int i = 0; i < d; ++i) {
            curH1 ^= zk.zCnt1[i][cnt[i]];
            curH2 ^= zk.zCnt2[i][cnt[i]];
        }

        takeVec.assign(m, vector<int>(d, 0));
        activeList.assign(max(1, m - 2), {});
        sufReach.assign(max(1, m - 2), vector<DynBits>(d + 1));

        if (solveBin(0)) {
            outSol = std::move(sol);
            return true;
        }
        return false;
    }
};

// Engine 2: Ship-by-Ship backtracking with precomputed DynBits suffix reachability,
// O(M) unit propagation, boundary 128-bit transposition table, and uniform-suffix shortcut.
struct ShipByShipSolver {
    enum class FitMode { Tightest, Loosest, Random };
    enum class ShipOrder { Desc, Asc, RarestFirst };

    int n = 0;
    int m = 0;
    vector<int> ships;
    vector<int> minRemShip;
    vector<int> rem;
    vector<int> assign;
    vector<DynBits> sufReach;
    FitMode mode = FitMode::Tightest;
    mt19937 rng;
    DeadTable* dead = nullptr;

    int64_t nodes = 0;
    int64_t nodeBudget = 0;
    Clock::time_point deadline;
    bool aborted = false;
    vector<vector<int>> sol;

    inline pair<uint64_t, uint64_t> hashState(int i) const {
        int srem[10];
        for (int b = 0; b < m; ++b) srem[b] = rem[b];
        sort(srem, srem + m);
        uint64_t h1 = splitmix64(static_cast<uint64_t>(i) ^ 0xA5A5A5A512345678ULL);
        uint64_t h2 = splitmix64(static_cast<uint64_t>(i) ^ 0x5A5A5A5A87654321ULL);
        for (int b = 0; b < m; ++b) {
            h1 = splitmix64(h1 ^ (static_cast<uint64_t>(srem[b]) + 0x9e3779b9ULL * (b + 1)));
            h2 = splitmix64(h2 ^ (static_cast<uint64_t>(srem[b]) * 0xbf58476dULL + b * 1315423911ULL));
        }
        return {h1, h2};
    }

    bool dfs(int i, int prevBin) {
        if (aborted) return false;
        if (++nodes > nodeBudget) {
            aborted = true;
            return false;
        }
        if ((nodes & 255) == 0 && Clock::now() >= deadline) {
            aborted = true;
            return false;
        }

        int active[10];
        int activeCnt = 0;
        for (int b = 0; b < m; ++b) {
            if (rem[b] > 0) active[activeCnt++] = b;
        }

        if (activeCnt == 0) {
            sol.assign(m, {});
            for (int k = 0; k < i; ++k) sol[assign[k]].push_back(ships[k]);
            return true;
        }
        if (activeCnt == 1) {
            sol.assign(m, {});
            for (int k = 0; k < i; ++k) sol[assign[k]].push_back(ships[k]);
            for (int k = i; k < n; ++k) sol[active[0]].push_back(ships[k]);
            return true;
        }
        if (activeCnt == 2) {
            vector<int> remItems(ships.begin() + i, ships.end());
            vector<int> o0, o1;
            if (!solveTwoBins(remItems, rem[active[0]], rem[active[1]], o0, o1)) {
                return false;
            }
            sol.assign(m, {});
            for (int k = 0; k < i; ++k) sol[assign[k]].push_back(ships[k]);
            for (int x : o0) sol[active[0]].push_back(x);
            for (int x : o1) sol[active[1]].push_back(x);
            return true;
        }

        if (ships[i] == ships[n - 1]) {
            const int w = ships[i];
            for (int a = 0; a < activeCnt; ++a) {
                if (rem[active[a]] % w != 0) return false;
            }
            sol.assign(m, {});
            for (int k = 0; k < i; ++k) sol[assign[k]].push_back(ships[k]);
            for (int a = 0; a < activeCnt; ++a) {
                int b = active[a];
                int copies = rem[b] / w;
                for (int c = 0; c < copies; ++c) sol[b].push_back(w);
            }
            return true;
        }

        int maxFit = 0;
        int minW = minRemShip[i];
        for (int a = 0; a < activeCnt; ++a) maxFit += rem[active[a]] / minW;
        if (maxFit < n - i) return false;

        const bool isBoundary = (i == 0 || ships[i] != ships[i - 1]);
        uint64_t kh1 = 0, kh2 = 0;
        if (isBoundary && dead != nullptr) {
            auto h = hashState(i);
            kh1 = h.first;
            kh2 = h.second;
            if (dead->contains(kh1, kh2)) return false;
        }

        const int w = ships[i];
        const auto& nextReach = sufReach[i + 1];

        int forcedBin = -1;
        for (int a = 0; a < activeCnt; ++a) {
            int b = active[a];
            if (!nextReach.test(rem[b])) {
                if (forcedBin != -1) {
                    if (isBoundary && dead != nullptr) dead->insert(kh1, kh2);
                    return false;
                }
                forcedBin = b;
            }
        }

        const int startB = isBoundary ? 0 : prevBin;

        if (forcedBin != -1) {
            if (forcedBin < startB || rem[forcedBin] < w ||
                !nextReach.test(rem[forcedBin] - w)) {
                if (isBoundary && dead != nullptr) dead->insert(kh1, kh2);
                return false;
            }
            rem[forcedBin] -= w;
            assign[i] = forcedBin;
            if (dfs(i + 1, forcedBin)) return true;
            rem[forcedBin] += w;
            if (isBoundary && !aborted && dead != nullptr) dead->insert(kh1, kh2);
            return false;
        }

        int cands[10];
        int candCnt = 0;
        for (int b = startB; b < m; ++b) {
            int r = rem[b];
            if (r < w || !nextReach.test(r - w)) continue;
            bool dup = false;
            for (int j = 0; j < candCnt; ++j) {
                if (rem[cands[j]] == r) {
                    dup = true;
                    break;
                }
            }
            if (!dup) cands[candCnt++] = b;
        }
        if (candCnt == 0) {
            if (isBoundary && dead != nullptr) dead->insert(kh1, kh2);
            return false;
        }

        if (mode == FitMode::Tightest) {
            sort(cands, cands + candCnt, [&](int a, int b) { return rem[a] < rem[b]; });
        } else if (mode == FitMode::Loosest) {
            sort(cands, cands + candCnt, [&](int a, int b) {
                bool ea = (rem[a] == w), eb = (rem[b] == w);
                if (ea != eb) return ea;
                return rem[a] > rem[b];
            });
        } else {
            shuffle(cands, cands + candCnt, rng);
        }

        for (int k = 0; k < candCnt; ++k) {
            int b = cands[k];
            rem[b] -= w;
            assign[i] = b;
            if (dfs(i + 1, b)) return true;
            rem[b] += w;
            if (aborted) return false;
        }
        if (isBoundary && !aborted && dead != nullptr) dead->insert(kh1, kh2);
        return false;
    }

    bool run(const Instance& inst, FitMode fitMode, ShipOrder sOrd,
             int64_t budget, int timeLimitMs, uint32_t seed,
             DeadTable* deadTable, vector<vector<int>>& outSol) {
        n = inst.n;
        m = inst.m;
        mode = fitMode;
        rng.seed(seed);
        dead = deadTable;
        if (dead != nullptr) dead->clear();
        nodes = 0;
        nodeBudget = budget;
        deadline = Clock::now() + chrono::milliseconds(timeLimitMs);
        aborted = false;

        ships = inst.ships;
        if (sOrd == ShipOrder::Desc) {
            sort(ships.begin(), ships.end(), greater<int>());
        } else if (sOrd == ShipOrder::Asc) {
            sort(ships.begin(), ships.end());
        } else {
            array<int, 101> freq{};
            for (int x : ships) ++freq[x];
            sort(ships.begin(), ships.end(), [&](int a, int b) {
                if (freq[a] != freq[b]) return freq[a] < freq[b];
                return a > b;
            });
        }

        minRemShip.assign(n, 101);
        minRemShip[n - 1] = ships[n - 1];
        for (int i = n - 2; i >= 0; --i) {
            minRemShip[i] = min(ships[i], minRemShip[i + 1]);
        }

        const int maxCap = *max_element(inst.rows.begin(), inst.rows.end());
        const int nWords = wordsFor(maxCap);
        sufReach.assign(n + 1, DynBits());
        sufReach[n].resetOne(nWords);
        for (int i = n - 1; i >= 0; --i) {
            DynBits::orShiftCopy(sufReach[i + 1], sufReach[i], ships[i], nWords);
        }

        rem = inst.rows;
        for (int b = 0; b < m; ++b) {
            if (!sufReach[0].test(rem[b])) return false;
        }
        assign.assign(n, -1);

        if (dfs(0, 0)) {
            outSol = std::move(sol);
            return true;
        }
        return false;
    }
};

// Engine 3A: Ultra-fast Randomized Ship Placement with exact 2-bin DP finish (~2 us/trial).
struct FastRandomPlaceSolver {
    bool run(const Instance& inst, int timeLimitMs, uint32_t seed,
             vector<vector<int>>& outSol) {
        const int n = inst.n;
        const int m = inst.m;
        mt19937 rng(seed);
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        vector<int> descShips = inst.ships;
        sort(descShips.begin(), descShips.end(), greater<int>());
        vector<int> order = descShips;
        vector<int> rem(m);
        vector<int> assign(n);
        vector<int> remItems;
        remItems.reserve(n);

        for (int trial = 0; ; ++trial) {
            if ((trial & 63) == 0 && Clock::now() >= deadline) break;

            const int strat = trial % 4;
            if (strat == 0) {
                order = descShips;
                for (int i = 0; i + 1 < n; ++i) {
                    if (rng() % 3 == 0) swap(order[i], order[i + 1]);
                }
            } else if (strat == 1) {
                order = descShips;
                for (int k = 0; k < n; ++k) {
                    int a = rng() % n;
                    int b = min(n - 1, a + static_cast<int>(rng() % 8));
                    swap(order[a], order[b]);
                }
            } else {
                order = inst.ships;
                shuffle(order.begin(), order.end(), rng);
            }

            rem = inst.rows;
            int activeCnt = m;
            bool ok = true;
            int cutIdx = n;

            for (int i = 0; i < n; ++i) {
                if (activeCnt <= 2) {
                    cutIdx = i;
                    break;
                }
                const int w = order[i];
                int cands[10];
                int cc = 0;
                int exactBin = -1;
                for (int b = 0; b < m; ++b) {
                    if (rem[b] == w) {
                        exactBin = b;
                        break;
                    }
                    if (rem[b] > w) cands[cc++] = b;
                }
                int pick = -1;
                if (exactBin != -1 && (strat != 3 || (rng() & 1))) {
                    pick = exactBin;
                } else if (cc > 0) {
                    if (strat == 0) {
                        // Prefer tighter bins with randomness.
                        int b1 = cands[rng() % cc];
                        int b2 = cands[rng() % cc];
                        pick = (rem[b1] < rem[b2]) ? b1 : b2;
                    } else if (strat == 1) {
                        // Prefer looser bins with randomness.
                        int b1 = cands[rng() % cc];
                        int b2 = cands[rng() % cc];
                        pick = (rem[b1] > rem[b2]) ? b1 : b2;
                    } else {
                        pick = cands[rng() % cc];
                    }
                } else if (exactBin != -1) {
                    pick = exactBin;
                } else {
                    ok = false;
                    break;
                }
                assign[i] = pick;
                rem[pick] -= w;
                if (rem[pick] == 0) --activeCnt;
            }

            if (!ok) continue;

            if (activeCnt == 0) {
                outSol.assign(m, {});
                for (int i = 0; i < cutIdx; ++i) outSol[assign[i]].push_back(order[i]);
                return true;
            }
            if (activeCnt == 1) {
                int lastB = -1;
                for (int b = 0; b < m; ++b) {
                    if (rem[b] > 0) lastB = b;
                }
                outSol.assign(m, {});
                for (int i = 0; i < cutIdx; ++i) outSol[assign[i]].push_back(order[i]);
                for (int i = cutIdx; i < n; ++i) outSol[lastB].push_back(order[i]);
                return true;
            }
            if (activeCnt == 2) {
                int b0 = -1, b1 = -1;
                for (int b = 0; b < m; ++b) {
                    if (rem[b] > 0) {
                        if (b0 == -1) b0 = b;
                        else b1 = b;
                    }
                }
                remItems.assign(order.begin() + cutIdx, order.end());
                vector<int> o0, o1;
                if (solveTwoBins(remItems, rem[b0], rem[b1], o0, o1)) {
                    outSol.assign(m, {});
                    for (int i = 0; i < cutIdx; ++i) outSol[assign[i]].push_back(order[i]);
                    for (int x : o0) outSol[b0].push_back(x);
                    for (int x : o1) outSol[b1].push_back(x);
                    return true;
                }
            }
        }
        return false;
    }
};

// Engine 3B: Randomized Subset-Sum Peeling with unbiased proportional sampling.
struct RandomizedPeelSolver {
    bool run(const Instance& inst, int timeLimitMs, uint32_t seed,
             vector<vector<int>>& outSol) {
        const int m = inst.m;
        mt19937 rng(seed);
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        vector<int> binOrder(m);
        iota(binOrder.begin(), binOrder.end(), 0);
        vector<int> remItems, nextItems;
        remItems.reserve(inst.n);
        nextItems.reserve(inst.n);
        static vector<DynBits> dp;
        if (static_cast<int>(dp.size()) <= inst.n) dp.resize(inst.n + 1);

        for (int trial = 0; ; ++trial) {
            if ((trial & 15) == 0 && Clock::now() >= deadline) break;

            if (trial % 3 == 0) {
                sort(binOrder.begin(), binOrder.end(),
                     [&](int a, int b) { return inst.rows[a] < inst.rows[b]; });
            } else {
                shuffle(binOrder.begin(), binOrder.end(), rng);
            }

            remItems = inst.ships;
            vector<vector<int>> cur(m);
            bool ok = true;

            for (int step = 0; step < m - 2; ++step) {
                const int b = binOrder[step];
                const int target = inst.rows[b];
                shuffle(remItems.begin(), remItems.end(), rng);
                const int k = static_cast<int>(remItems.size());
                const int nWords = wordsFor(target);
                int totalRemSum = 0;
                dp[0].resetOne(nWords);
                for (int i = 0; i < k; ++i) {
                    totalRemSum += remItems[i];
                    DynBits::orShiftCopy(dp[i], dp[i + 1], remItems[i], nWords);
                }
                if (!dp[k].test(target)) {
                    ok = false;
                    break;
                }
                int rem = target;
                int availSum = totalRemSum;
                nextItems.clear();
                for (int i = k - 1; i >= 0; --i) {
                    const int w = remItems[i];
                    const bool canTake = (rem >= w && dp[i].test(rem - w));
                    const bool canSkip = dp[i].test(rem);
                    bool take = canTake;
                    if (canTake && canSkip) {
                        // Sample proportionally to rem / availSum to avoid tail-clustering bias.
                        take = (static_cast<int>(rng() % static_cast<uint32_t>(max(1, availSum))) < rem);
                    }
                    availSum -= w;
                    if (take) {
                        cur[b].push_back(w);
                        rem -= w;
                    } else {
                        nextItems.push_back(w);
                    }
                }
                remItems.swap(nextItems);
            }

            if (!ok) continue;
            const int b0 = binOrder[m - 2];
            const int b1 = binOrder[m - 1];
            if (solveTwoBins(remItems, inst.rows[b0], inst.rows[b1], cur[b0], cur[b1])) {
                outSol = std::move(cur);
                return true;
            }
        }
        return false;
    }
};

// Engine 3C: Simulated Annealing + 2-Bin/3-Bin Exact DP Large Neighborhood Search (LNS).
// Includes 3-bin exact repair pooling 2 imbalanced bins + 1 exact bin to escape local traps.
struct LocalSearchLNSSolver {
    bool run(const Instance& inst, int timeLimitMs, int saStepsPerRestart,
             uint32_t seed, vector<vector<int>>& outSol) {
        const int m = inst.m;
        mt19937 rng(seed);
        uniform_real_distribution<double> uni(0.0, 1.0);
        const auto deadline = Clock::now() + chrono::milliseconds(timeLimitMs);

        vector<vector<int>> bins(m);
        vector<int> bsum(m);
        vector<int> pool, chosen, rest;
        pool.reserve(inst.n);
        BinByBinSolver b3;

        auto totalErr = [&]() {
            int e = 0;
            for (int b = 0; b < m; ++b) e += abs(bsum[b] - inst.rows[b]);
            return e;
        };

        auto trySolveSubBins = [&](const vector<int>& idxs, int& err, int maxSt, int ms) -> bool {
            Instance sub;
            sub.m = static_cast<int>(idxs.size());
            for (int b : idxs) {
                sub.rows.push_back(inst.rows[b]);
                sub.ships.insert(sub.ships.end(), bins[b].begin(), bins[b].end());
            }
            sub.n = static_cast<int>(sub.ships.size());
            vector<vector<int>> subSol;
            if (b3.run(sub, BinByBinSolver::BinOrder::SmallestFirst,
                       BinByBinSolver::ShipOrder::Desc, false, maxSt, ms,
                       rng(), nullptr, subSol)) {
                int oldE = 0;
                for (int b : idxs) oldE += abs(bsum[b] - inst.rows[b]);
                for (int k = 0; k < sub.m; ++k) {
                    bins[idxs[k]] = std::move(subSol[k]);
                    bsum[idxs[k]] = inst.rows[idxs[k]];
                }
                err -= oldE;
                return true;
            }
            return false;
        };

        auto repair2Bin = [&](int& err, bool try3Bin) {
            bool improved = true;
            while (improved && err > 0 && Clock::now() < deadline) {
                improved = false;
                vector<int> bad;
                for (int b = 0; b < m; ++b) {
                    if (bsum[b] != inst.rows[b]) bad.push_back(b);
                }
                if (bad.size() <= 1) break;

                for (size_t i = 0; i < bad.size() && err > 0; ++i) {
                    for (size_t j = i + 1; j < bad.size() && err > 0; ++j) {
                        int a = bad[i], b = bad[j];
                        int da = bsum[a] - inst.rows[a];
                        int db = bsum[b] - inst.rows[b];
                        if (da == 0 || db == 0) continue;
                        if (da + db == 0) {
                            pool.clear();
                            pool.insert(pool.end(), bins[a].begin(), bins[a].end());
                            pool.insert(pool.end(), bins[b].begin(), bins[b].end());
                            shuffle(pool.begin(), pool.end(), rng);
                            if (solveTwoBins(pool, inst.rows[a], inst.rows[b], chosen, rest)) {
                                err -= abs(da) + abs(db);
                                bins[a] = chosen;
                                bins[b] = rest;
                                bsum[a] = inst.rows[a];
                                bsum[b] = inst.rows[b];
                                improved = true;
                            }
                        }
                    }
                }
                if (err == 0 || improved) continue;

                shuffle(bad.begin(), bad.end(), rng);
                for (size_t i = 0; i < bad.size() && !improved; ++i) {
                    for (size_t j = i + 1; j < bad.size() && !improved; ++j) {
                        int a = bad[i], b = bad[j];
                        int da = bsum[a] - inst.rows[a];
                        int db = bsum[b] - inst.rows[b];
                        if ((da > 0 && db < 0) || (da < 0 && db > 0)) {
                            int oldPairErr = abs(da) + abs(db);
                            pool.clear();
                            pool.insert(pool.end(), bins[a].begin(), bins[a].end());
                            pool.insert(pool.end(), bins[b].begin(), bins[b].end());
                            shuffle(pool.begin(), pool.end(), rng);
                            int gotA = subsetSumClosest(pool, inst.rows[a], chosen, rest);
                            int gotB = (bsum[a] + bsum[b]) - gotA;
                            int newPairErr = abs(gotA - inst.rows[a]) + abs(gotB - inst.rows[b]);
                            if (newPairErr < oldPairErr && !chosen.empty() && !rest.empty()) {
                                bins[a] = chosen;
                                bins[b] = rest;
                                bsum[a] = gotA;
                                bsum[b] = gotB;
                                err += newPairErr - oldPairErr;
                                improved = true;
                            }
                        }
                    }
                }
            }

            if (try3Bin && err > 0 && Clock::now() < deadline) {
                vector<int> bad;
                for (int b = 0; b < m; ++b) {
                    if (bsum[b] != inst.rows[b]) bad.push_back(b);
                }
                if (bad.size() == 3) {
                    trySolveSubBins(bad, err, 1000, 3);
                } else if (bad.size() == 2) {
                    // Pool the 2 imbalanced bins with each already-exact bin to escape local optima.
                    for (int c = 0; c < m && err > 0 && Clock::now() < deadline; ++c) {
                        if (c == bad[0] || c == bad[1]) continue;
                        if (trySolveSubBins({bad[0], bad[1], c}, err, 800, 2)) break;
                    }
                } else if (bad.size() == 4) {
                    trySolveSubBins(bad, err, 1200, 3);
                }
            }
        };

        for (int restart = 0; Clock::now() < deadline; ++restart) {
            for (int b = 0; b < m; ++b) {
                bins[b].clear();
                bsum[b] = 0;
            }
            vector<int> order = inst.ships;
            if (restart % 3 == 0) {
                sort(order.begin(), order.end(), greater<int>());
            } else if (restart % 3 == 1) {
                shuffle(order.begin(), order.end(), rng);
            } else {
                sort(order.begin(), order.end(), greater<int>());
                for (int i = 0; i + 1 < inst.n; ++i) {
                    if (rng() % 3 == 0) swap(order[i], order[i + 1]);
                }
            }

            for (int w : order) {
                int bestB = 0;
                int bestDeficit = inst.rows[0] - bsum[0];
                for (int b = 1; b < m; ++b) {
                    int def = inst.rows[b] - bsum[b];
                    if (def > bestDeficit || (def == bestDeficit && (rng() & 1))) {
                        bestDeficit = def;
                        bestB = b;
                    }
                }
                bins[bestB].push_back(w);
                bsum[bestB] += w;
            }

            int err = totalErr();
            repair2Bin(err, true);
            if (err == 0) {
                outSol = std::move(bins);
                return true;
            }

            double temp = 25.0;
            const double endTemp = 0.25;
            const double cool = pow(endTemp / temp, 1.0 / max(1, saStepsPerRestart));

            for (int step = 0; step < saStepsPerRestart; ++step) {
                if ((step & 255) == 0 && Clock::now() >= deadline) break;
                temp *= cool;
                int bad[10];
                int badCnt = 0;
                for (int b = 0; b < m; ++b) {
                    if (bsum[b] != inst.rows[b]) bad[badCnt++] = b;
                }
                if (badCnt == 0) {
                    outSol = std::move(bins);
                    return true;
                }

                int a = (rng() % 5 != 0) ? bad[rng() % badCnt] : static_cast<int>(rng() % m);
                int b = static_cast<int>(rng() % (m - 1));
                if (b >= a) ++b;

                int moveType = rng() % 10;
                if (moveType < 4) {
                    if (bins[a].size() <= 1) continue;
                    int ia = rng() % bins[a].size();
                    int wa = bins[a][ia];
                    int oldE = abs(bsum[a] - inst.rows[a]) + abs(bsum[b] - inst.rows[b]);
                    int newE = abs(bsum[a] - wa - inst.rows[a]) + abs(bsum[b] + wa - inst.rows[b]);
                    int delta = newE - oldE;
                    if (delta <= 0 || uni(rng) < exp(-delta / temp)) {
                        bins[a][ia] = bins[a].back();
                        bins[a].pop_back();
                        bins[b].push_back(wa);
                        bsum[a] -= wa;
                        bsum[b] += wa;
                        err += delta;
                    }
                } else if (moveType < 9) {
                    if (bins[a].empty() || bins[b].empty()) continue;
                    int ia = rng() % bins[a].size();
                    int ib = rng() % bins[b].size();
                    int wa = bins[a][ia], wb = bins[b][ib];
                    if (wa == wb) continue;
                    int oldE = abs(bsum[a] - inst.rows[a]) + abs(bsum[b] - inst.rows[b]);
                    int newE = abs(bsum[a] - wa + wb - inst.rows[a]) +
                               abs(bsum[b] - wb + wa - inst.rows[b]);
                    int delta = newE - oldE;
                    if (delta <= 0 || uni(rng) < exp(-delta / temp)) {
                        bins[a][ia] = wb;
                        bins[b][ib] = wa;
                        bsum[a] += wb - wa;
                        bsum[b] += wa - wb;
                        err += delta;
                    }
                } else {
                    if (bins[a].size() < 2 || bins[b].empty()) continue;
                    int ia1 = rng() % bins[a].size();
                    int ia2 = rng() % (bins[a].size() - 1);
                    if (ia2 >= ia1) ++ia2;
                    int ib = rng() % bins[b].size();
                    int wa = bins[a][ia1] + bins[a][ia2];
                    int wb = bins[b][ib];
                    if (wa == wb) continue;
                    int oldE = abs(bsum[a] - inst.rows[a]) + abs(bsum[b] - inst.rows[b]);
                    int newE = abs(bsum[a] - wa + wb - inst.rows[a]) +
                               abs(bsum[b] - wb + wa - inst.rows[b]);
                    int delta = newE - oldE;
                    if (delta <= 0 || uni(rng) < exp(-delta / temp)) {
                        if (ia1 < ia2) swap(ia1, ia2);
                        int w1 = bins[a][ia1], w2 = bins[a][ia2];
                        bins[a][ia1] = bins[a].back();
                        bins[a].pop_back();
                        bins[a][ia2] = wb;
                        bins[b][ib] = w1;
                        bins[b].push_back(w2);
                        bsum[a] += wb - wa;
                        bsum[b] += wa - wb;
                        err += delta;
                    }
                }

                if (err == 0) {
                    outSol = std::move(bins);
                    return true;
                }
                if ((step & 511) == 511 && err <= 80) {
                    repair2Bin(err, false);
                    if (err == 0) {
                        outSol = std::move(bins);
                        return true;
                    }
                }
            }

            repair2Bin(err, true);
            if (err == 0) {
                outSol = std::move(bins);
                return true;
            }
        }
        return false;
    }
};

vector<vector<int>> solveScaled(const Instance& inst) {
    vector<vector<int>> sol;

    // Engine 0: Exact polynomial-time DP for M == 2.
    if (inst.m == 2) {
        sol.resize(2);
        solveTwoBins(inst.ships, inst.rows[0], inst.rows[1], sol[0], sol[1]);
        return sol;
    }

    DeadTable dead;
    BinByBinSolver bbb;
    ShipByShipSolver sbs;
    FastRandomPlaceSolver frp;
    RandomizedPeelSolver peel;
    LocalSearchLNSSolver lns;

    // Stage 1 (~36 ms): Quick probes across every paradigm to catch fast cases immediately.
    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::Desc, 40000, 8, 1, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (frp.run(inst, 6, 2, sol) && verifySolution(inst, sol)) {
        return sol;
    }
    if (peel.run(inst, 6, 3, sol) && verifySolution(inst, sol)) {
        return sol;
    }
    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::RarestFirst, 40000, 8, 4, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (lns.run(inst, 8, 2000, 42, sol) && verifySolution(inst, sol)) {
        return sol;
    }

    // Stage 2 (~480 ms): Deep continuous memoized exact runs without premature DeadTable resets.
    vector<int> mrvOrder;
    if (bbb.run(inst, BinByBinSolver::BinOrder::RootMRV,
                BinByBinSolver::ShipOrder::Desc, false, 5000000, 280, 5, &dead, sol, &mrvOrder) &&
        verifySolution(inst, sol)) {
        return sol;
    }

    vector<int> largestOrder(inst.m);
    iota(largestOrder.begin(), largestOrder.end(), 0);
    sort(largestOrder.begin(), largestOrder.end(),
         [&](int a, int b) { return inst.rows[a] > inst.rows[b]; });
    if (largestOrder != mrvOrder) {
        if (bbb.run(inst, BinByBinSolver::BinOrder::LargestFirst,
                    BinByBinSolver::ShipOrder::Desc, false, 2000000, 100, 6, &dead, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
    }

    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::Desc, 2000000, 100, 7, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }

    // Stage 3: Heavy randomized & alternative-order exact portfolio.
    if (lns.run(inst, 100, 6000, 101, sol) && verifySolution(inst, sol)) {
        return sol;
    }
    if (bbb.run(inst, BinByBinSolver::BinOrder::RootMRV,
                BinByBinSolver::ShipOrder::Asc, false, 2000000, 100, 8, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (frp.run(inst, 60, 102, sol) && verifySolution(inst, sol)) {
        return sol;
    }
    if (peel.run(inst, 60, 103, sol) && verifySolution(inst, sol)) {
        return sol;
    }
    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::RarestFirst, 2000000, 80, 9, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }

    uint32_t seed = 200;
    for (int round = 0; round < 16; ++round) {
        if (bbb.run(inst,
                    (round % 2 == 0) ? BinByBinSolver::BinOrder::RootMRV
                                     : BinByBinSolver::BinOrder::Random,
                    BinByBinSolver::ShipOrder::Random,
                    true, 2000000, 80, ++seed, &dead, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        if (sbs.run(inst, ShipByShipSolver::FitMode::Random,
                    (round % 2 == 0) ? ShipByShipSolver::ShipOrder::Desc
                                     : ShipByShipSolver::ShipOrder::RarestFirst,
                    2000000, 60, ++seed, &dead, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        if (frp.run(inst, 40, ++seed, sol) && verifySolution(inst, sol)) {
            return sol;
        }
        if (lns.run(inst, 80, 8000 + round * 2000, ++seed, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
    }
    return sol;
}

int gcdInt(int a, int b) {
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

vector<vector<int>> solve(const Instance& inst) {
    int g = 0;
    for (int x : inst.ships) g = gcdInt(g, x);
    for (int r : inst.rows) g = gcdInt(g, r);
    if (g <= 1) return solveScaled(inst);

    Instance scaled = inst;
    for (int& x : scaled.ships) x /= g;
    for (int& r : scaled.rows) r /= g;
    auto ans = solveScaled(scaled);
    for (auto& row : ans) {
        for (int& x : row) x *= g;
    }
    return ans;
}

}  // namespace

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    Instance inst;
    if (!(cin >> inst.n >> inst.m)) return 0;
    inst.ships.resize(inst.n);
    for (int i = 0; i < inst.n; ++i) cin >> inst.ships[i];
    inst.rows.resize(inst.m);
    for (int j = 0; j < inst.m; ++j) cin >> inst.rows[j];

    auto ans = solve(inst);
    for (int j = 0; j < inst.m; ++j) {
        cout << ans[j].size() << '\n';
        for (size_t i = 0; i < ans[j].size(); ++i) {
            if (i > 0) cout << ' ';
            cout << ans[j][i];
        }
        cout << '\n';
    }
    return 0;
}
