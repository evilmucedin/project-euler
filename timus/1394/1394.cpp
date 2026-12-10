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
    static constexpr uint32_t MAX_LOAD = SIZE / 2;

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

// Engine 1: Bin-by-Bin backtracking with 128-bit Zobrist transposition table,
// DynBits all-bipartition reachability pruning, large-item pigeonhole bounds,
// and exact 2-bin DP base case.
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
    vector<vector<int>> reqSums;  // mirrored subset sums <= remBinSum[b]/2
    vector<vector<int>> takeVec;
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

    // Build suffix reachability for bin `b` up to `cap[b]` (tiny word count!).
    void buildSufReach(int b, int nWords) {
        auto& sr = sufReach[b];
        sr[d].resetOne(nWords);
        for (int i = d - 1; i >= 0; --i) {
            sr[i].copyFrom(sr[i + 1], nWords);
            int c = cnt[i];
            int w = vals[i];
            for (int p = 1; c > 0; p <<= 1) {
                int take = min(p, c);
                c -= take;
                sr[i].orShiftInPlace(take * w, nWords);
            }
        }
    }

    // Check reachability of all remaining individual bins (and mirrored bipartitions
    // when half is moderate).
    bool checkRemainingReachable(int b) const {
        const int half = remBinSum[b] / 2;
        const int maxIndiv = min(maxRemCap[b], half);
        // Check up to `half` when small (<= 1600 -> <= 26 words), else `maxIndiv`.
        const int checkLim = (half <= 1600) ? half : maxIndiv;
        const int nWords = wordsFor(checkLim);
        static DynBits reach;
        reach.resetOne(nWords);
        for (int i = 0; i < d; ++i) {
            int c = cnt[i];
            int w = vals[i];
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

    bool fillBin(int b, int idx, int rem) {
        if (checkFillTime()) return false;
        while (idx < d && (cnt[idx] == 0 || vals[idx] > rem)) {
            takeVec[b][idx] = 0;
            ++idx;
        }
        if (rem == 0) {
            for (int i = idx; i < d; ++i) takeVec[b][i] = 0;
            return solveBin(b + 1);
        }
        if (idx == d) return false;

        const auto& zk = zobrist();
        const int c = cnt[idx];
        const int w = vals[idx];
        const int maxTake = min(c, rem / w);
        const auto& nextReach = sufReach[b][idx + 1];

        auto tryTake = [&](int t) -> bool {
            const int nrem = rem - t * w;
            if (!nextReach.test(nrem)) return false;
            const int nc = c - t;
            curH1 ^= zk.zCnt1[idx][c] ^ zk.zCnt1[idx][nc];
            curH2 ^= zk.zCnt2[idx][c] ^ zk.zCnt2[idx][nc];
            cnt[idx] = nc;
            takeVec[b][idx] = t;
            bool ok = (nrem == 0) ? ([&]() {
                for (int i = idx + 1; i < d; ++i) takeVec[b][i] = 0;
                return solveBin(b + 1);
            })() : fillBin(b, idx + 1, nrem);
            if (ok) return true;
            cnt[idx] = c;
            curH1 ^= zk.zCnt1[idx][c] ^ zk.zCnt1[idx][nc];
            curH2 ^= zk.zCnt2[idx][c] ^ zk.zCnt2[idx][nc];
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
            for (int k = 0; k < vc; ++k) {
                if (tryTake(valid[k])) return true;
                if (aborted) return false;
            }
        }
        takeVec[b][idx] = 0;
        return false;
    }

    bool solveBin(int b) {
        if (aborted) return false;
        if (b == m - 2) {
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

        const auto& zk = zobrist();
        const uint64_t kh1 = curH1 ^ zk.zBin1[b];
        const uint64_t kh2 = curH2 ^ zk.zBin2[b];
        if (dead != nullptr && dead->contains(kh1, kh2)) return false;

        if (++states > stateBudget || ((states & 63) == 0 && Clock::now() >= deadline)) {
            aborted = true;
            return false;
        }

        if (!quickFeasible(b) || !checkRemainingReachable(b)) {
            if (dead != nullptr) dead->insert(kh1, kh2);
            return false;
        }

        buildSufReach(b, wordsFor(cap[b]));
        if (!sufReach[b][0].test(cap[b])) {
            if (dead != nullptr) dead->insert(kh1, kh2);
            return false;
        }

        if (fillBin(b, 0, cap[b])) return true;
        if (!aborted && dead != nullptr) {
            dead->insert(kh1, kh2);
        }
        return false;
    }

    bool run(const Instance& inst, BinOrder bOrd, ShipOrder sOrd,
             bool randTake, int64_t maxStates, int timeLimitMs,
             uint32_t seed, DeadTable* deadTable, vector<vector<int>>& outSol) {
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
        reqSums.assign(m, {});
        for (int b = m - 1; b >= 0; --b) {
            remBinSum[b] = cap[b] + (b + 1 < m ? remBinSum[b + 1] : 0);
            maxRemCap[b] = max(cap[b], b + 1 < m ? maxRemCap[b + 1] : 0);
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

// Engine 3A: Fast Randomized Subset-Sum Peeling.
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
                dp[0].resetOne(nWords);
                for (int i = 0; i < k; ++i) {
                    DynBits::orShiftCopy(dp[i], dp[i + 1], remItems[i], nWords);
                }
                if (!dp[k].test(target)) {
                    ok = false;
                    break;
                }
                int rem = target;
                nextItems.clear();
                for (int i = k - 1; i >= 0; --i) {
                    const int w = remItems[i];
                    const bool canTake = (rem >= w && dp[i].test(rem - w));
                    const bool canSkip = dp[i].test(rem);
                    bool take = (canTake && canSkip) ? ((rng() & 1) != 0) : canTake;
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

// Engine 3B: Simulated Annealing + 2-Bin/3-Bin Exact DP Large Neighborhood Search (LNS).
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
                    Instance sub;
                    sub.m = 3;
                    for (int b : bad) {
                        sub.rows.push_back(inst.rows[b]);
                        sub.ships.insert(sub.ships.end(), bins[b].begin(), bins[b].end());
                    }
                    sub.n = static_cast<int>(sub.ships.size());
                    vector<vector<int>> subSol;
                    if (b3.run(sub, BinByBinSolver::BinOrder::SmallestFirst,
                               BinByBinSolver::ShipOrder::Desc, false, 500, 3,
                               rng(), nullptr, subSol)) {
                        for (int k = 0; k < 3; ++k) {
                            bins[bad[k]] = std::move(subSol[k]);
                            bsum[bad[k]] = inst.rows[bad[k]];
                        }
                        err = 0;
                    }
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

vector<vector<int>> solve(const Instance& inst) {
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
    RandomizedPeelSolver peel;
    LocalSearchLNSSolver lns;

    // Phase 1: Fast time-sliced probes across all complementary paradigms.
    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::Desc, 40000, 8, 1, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (peel.run(inst, 6, 2, sol) && verifySolution(inst, sol)) {
        return sol;
    }
    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::RarestFirst, 40000, 8, 3, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (bbb.run(inst, BinByBinSolver::BinOrder::RootMRV,
                BinByBinSolver::ShipOrder::Desc, false, 80000, 60, 4, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (lns.run(inst, 20, 3000, 42, sol) && verifySolution(inst, sol)) {
        return sol;
    }
    if (bbb.run(inst, BinByBinSolver::BinOrder::LargestFirst,
                BinByBinSolver::ShipOrder::Desc, false, 50000, 25, 5, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (bbb.run(inst, BinByBinSolver::BinOrder::SmallestFirst,
                BinByBinSolver::ShipOrder::Asc, false, 50000, 25, 6, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (sbs.run(inst, ShipByShipSolver::FitMode::Loosest,
                ShipByShipSolver::ShipOrder::Desc, 60000, 12, 7, &dead, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }

    // Phase 2: Escalating time-sliced portfolio across exact memoized & randomized solvers.
    uint32_t seed = 100;
    int sliceMs = 50;
    int64_t stateBudget = 200000;
    for (int round = 0; round < 20; ++round) {
        if (bbb.run(inst,
                    (round % 2 == 0) ? BinByBinSolver::BinOrder::RootMRV
                                     : BinByBinSolver::BinOrder::Random,
                    (round % 3 == 0) ? BinByBinSolver::ShipOrder::Desc
                                     : BinByBinSolver::ShipOrder::Random,
                    round > 0, stateBudget, sliceMs, ++seed, &dead, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        if (sbs.run(inst, ShipByShipSolver::FitMode::Random,
                    (round % 2 == 0) ? ShipByShipSolver::ShipOrder::Desc
                                     : ShipByShipSolver::ShipOrder::RarestFirst,
                    stateBudget, sliceMs, ++seed, &dead, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        if (peel.run(inst, sliceMs / 2, ++seed, sol) && verifySolution(inst, sol)) {
            return sol;
        }
        if (lns.run(inst, sliceMs, 5000 + round * 2000, ++seed, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        sliceMs = min(sliceMs * 3 / 2, 250);
        stateBudget = min<int64_t>(stateBudget * 2, 5000000);
    }
    return sol;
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
