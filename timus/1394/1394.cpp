#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <numeric>
#include <random>
#include <vector>

using namespace std;

namespace {

constexpr int MAX_SUM = 10000;
constexpr int HALF_SUM = 5001;

using FullBits = bitset<MAX_SUM>;
using HalfBits = bitset<HALF_SUM>;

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

// Exact 2-bin subset-sum solver using bitset DP.
// Precondition: sum(items) == c0 + c1, c0 >= 0, c1 >= 0, min(c0, c1) < HALF_SUM.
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
    const int k = static_cast<int>(items.size());
    static vector<HalfBits> dp;
    if (static_cast<int>(dp.size()) <= k) dp.resize(k + 1);
    dp[0].reset();
    dp[0].set(0);
    for (int i = 0; i < k; ++i) {
        dp[i + 1] = dp[i] | (dp[i] << items[i]);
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
// Returns the achieved sum.
int subsetSumClosest(const vector<int>& items, int target,
                     vector<int>& chosen, vector<int>& rest) {
    chosen.clear();
    rest.clear();
    const int k = static_cast<int>(items.size());
    static vector<FullBits> dp;
    if (static_cast<int>(dp.size()) <= k) dp.resize(k + 1);
    dp[0].reset();
    dp[0].set(0);
    int total = 0;
    for (int i = 0; i < k; ++i) {
        total += items[i];
        dp[i + 1] = dp[i] | (dp[i] << items[i]);
    }
    int best = -1;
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

// Engine 1: Bin-by-Bin backtracking with exact suffix-reachability bitset pruning,
// equal-bin lexicographical symmetry breaking, and exact 2-bin DP base case.
struct BinByBinSolver {
    enum class BinOrder { SmallestFirst, LargestFirst, Random };
    enum class ShipOrder { Desc, Asc, Random };

    int m = 0;
    int d = 0;
    vector<int> vals;
    vector<int> cnt;
    vector<int> binIdxMap;  // sorted bin slot -> original bin index
    vector<int> cap;
    vector<vector<int>> takeVec;
    vector<vector<FullBits>> sufReach;
    vector<vector<int>> sol;
    ShipOrder shipOrder = ShipOrder::Desc;
    bool randomTakeOrder = false;
    mt19937 rng;
    int64_t nodes = 0;
    int64_t nodeBudget = 0;
    bool aborted = false;

    void buildSufReach(int b) {
        auto& sr = sufReach[b];
        sr[d].reset();
        sr[d].set(0);
        for (int i = d - 1; i >= 0; --i) {
            sr[i] = sr[i + 1];
            int c = cnt[i];
            int w = vals[i];
            // Binary splitting for bounded multiplicity c.
            for (int p = 1; c > 0; p <<= 1) {
                int take = min(p, c);
                c -= take;
                int shift = take * w;
                if (shift < MAX_SUM) {
                    sr[i] |= (sr[i] << shift);
                }
            }
        }
    }

    bool fillBin(int b, int idx, int rem, bool tight) {
        if (aborted) return false;
        if (++nodes > nodeBudget) {
            aborted = true;
            return false;
        }
        if (rem == 0) {
            for (int i = idx; i < d; ++i) takeVec[b][i] = 0;
            return solveBin(b + 1);
        }
        if (idx == d) return false;

        int maxTake = min(cnt[idx], rem / vals[idx]);
        if (tight) maxTake = min(maxTake, takeVec[b - 1][idx]);

        const auto& nextReach = sufReach[b][idx + 1];
        if (!randomTakeOrder) {
            if (shipOrder == ShipOrder::Asc) {
                for (int t = 0; t <= maxTake; ++t) {
                    int nrem = rem - t * vals[idx];
                    if (!nextReach.test(nrem)) continue;
                    cnt[idx] -= t;
                    takeVec[b][idx] = t;
                    bool ntight = tight && (t == takeVec[b - 1][idx]);
                    if (fillBin(b, idx + 1, nrem, ntight)) return true;
                    cnt[idx] += t;
                    if (aborted) return false;
                }
            } else {
                for (int t = maxTake; t >= 0; --t) {
                    int nrem = rem - t * vals[idx];
                    if (!nextReach.test(nrem)) continue;
                    cnt[idx] -= t;
                    takeVec[b][idx] = t;
                    bool ntight = tight && (t == takeVec[b - 1][idx]);
                    if (fillBin(b, idx + 1, nrem, ntight)) return true;
                    cnt[idx] += t;
                    if (aborted) return false;
                }
            }
        } else {
            // Collect only valid takes and shuffle them.
            int valid[100];
            int vc = 0;
            for (int t = 0; t <= maxTake; ++t) {
                if (nextReach.test(rem - t * vals[idx])) valid[vc++] = t;
            }
            if (vc > 1) shuffle(valid, valid + vc, rng);
            for (int k = 0; k < vc; ++k) {
                int t = valid[k];
                int nrem = rem - t * vals[idx];
                cnt[idx] -= t;
                takeVec[b][idx] = t;
                bool ntight = tight && (t == takeVec[b - 1][idx]);
                if (fillBin(b, idx + 1, nrem, ntight)) return true;
                cnt[idx] += t;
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

        buildSufReach(b);
        for (int j = b; j < m; ++j) {
            if (!sufReach[b][0].test(cap[j])) return false;
        }
        bool tight = (b > 0 && cap[b] == cap[b - 1]);
        return fillBin(b, 0, cap[b], tight);
    }

    bool run(const Instance& inst, BinOrder bOrd, ShipOrder sOrd,
             bool randTake, int64_t budget, uint32_t seed,
             vector<vector<int>>& outSol) {
        m = inst.m;
        shipOrder = sOrd;
        randomTakeOrder = randTake;
        rng.seed(seed);
        nodes = 0;
        nodeBudget = budget;
        aborted = false;

        // Build distinct ship lengths and counts.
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
        if (bOrd == BinOrder::SmallestFirst) {
            sort(binIdxMap.begin(), binIdxMap.end(),
                 [&](int a, int b) { return inst.rows[a] < inst.rows[b]; });
        } else if (bOrd == BinOrder::LargestFirst) {
            sort(binIdxMap.begin(), binIdxMap.end(),
                 [&](int a, int b) { return inst.rows[a] > inst.rows[b]; });
        } else {
            shuffle(binIdxMap.begin(), binIdxMap.end(), rng);
            // Group equal capacities adjacent so symmetry breaking still applies.
            vector<int> grouped;
            grouped.reserve(m);
            vector<bool> used(m, false);
            for (int i = 0; i < m; ++i) {
                if (used[i]) continue;
                for (int j = i; j < m; ++j) {
                    if (!used[j] && inst.rows[binIdxMap[j]] == inst.rows[binIdxMap[i]]) {
                        grouped.push_back(binIdxMap[j]);
                        used[j] = true;
                    }
                }
            }
            binIdxMap.swap(grouped);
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

        takeVec.assign(m, vector<int>(d, 0));
        sufReach.assign(max(1, m - 2), vector<FullBits>(d + 1));

        if (solveBin(0)) {
            outSol = std::move(sol);
            return true;
        }
        return false;
    }
};

// Engine 2: Ship-by-Ship backtracking with precomputed suffix-reachability bitsets,
// O(M) unit propagation (forced bin detection), symmetry breaking, and 2-bin DP cutoff.
struct ShipByShipSolver {
    enum class FitMode { Tightest, Loosest, Random };
    enum class ShipOrder { Desc, Asc, RarestFirst };

    int n = 0;
    int m = 0;
    vector<int> ships;
    vector<int> rem;
    vector<int> assign;
    vector<FullBits> sufReach;
    FitMode mode = FitMode::Tightest;
    mt19937 rng;
    int64_t nodes = 0;
    int64_t nodeBudget = 0;
    bool aborted = false;
    vector<vector<int>> sol;

    bool dfs(int i, int prevBin) {
        if (aborted) return false;
        if (++nodes > nodeBudget) {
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

        // Fast exact finish if all remaining ships have the same length.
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

        const int w = ships[i];
        const auto& nextReach = sufReach[i + 1];

        // Unit propagation: if any active bin cannot reach rem[b] without ships[i],
        // it is forced to receive ships[i]. If >= 2 bins need it, dead end.
        int forcedBin = -1;
        for (int a = 0; a < activeCnt; ++a) {
            int b = active[a];
            if (!nextReach.test(rem[b])) {
                if (forcedBin != -1) return false;
                forcedBin = b;
            }
        }

        const int startB = (i > 0 && ships[i] == ships[i - 1]) ? prevBin : 0;

        if (forcedBin != -1) {
            if (forcedBin < startB) return false;
            if (rem[forcedBin] < w || !nextReach.test(rem[forcedBin] - w)) return false;
            rem[forcedBin] -= w;
            assign[i] = forcedBin;
            if (dfs(i + 1, forcedBin)) return true;
            rem[forcedBin] += w;
            return false;
        }

        // Gather candidate bins in [startB, m) with equal-rem deduplication within [startB, m).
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
        if (candCnt == 0) return false;

        if (mode == FitMode::Tightest) {
            sort(cands, cands + candCnt, [&](int a, int b) { return rem[a] < rem[b]; });
        } else if (mode == FitMode::Loosest) {
            sort(cands, cands + candCnt, [&](int a, int b) {
                // Still try exact fit first, then loosest.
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
        return false;
    }

    bool run(const Instance& inst, FitMode fitMode, ShipOrder sOrd,
             int64_t budget, uint32_t seed, vector<vector<int>>& outSol) {
        n = inst.n;
        m = inst.m;
        mode = fitMode;
        rng.seed(seed);
        nodes = 0;
        nodeBudget = budget;
        aborted = false;

        ships = inst.ships;
        if (sOrd == ShipOrder::Desc) {
            sort(ships.begin(), ships.end(), greater<int>());
        } else if (sOrd == ShipOrder::Asc) {
            sort(ships.begin(), ships.end());
        } else {
            array<int, 101> freq{};
            for (int x : ships) ++freq[x];
            // Keep equal lengths contiguous (for equal-ship symmetry breaking),
            // placing rarer ship lengths first and high-multiplicity filler last.
            sort(ships.begin(), ships.end(), [&](int a, int b) {
                if (freq[a] != freq[b]) return freq[a] < freq[b];
                return a > b;
            });
        }

        sufReach.assign(n + 1, FullBits());
        sufReach[n].reset();
        sufReach[n].set(0);
        for (int i = n - 1; i >= 0; --i) {
            sufReach[i] = sufReach[i + 1] | (sufReach[i + 1] << ships[i]);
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

// Engine 3: Simulated Annealing + 2-Bin/3-Bin Exact DP Large Neighborhood Search (LNS).
struct LocalSearchLNSSolver {
    bool run(const Instance& inst, int maxRestarts, int saStepsPerRestart,
             uint32_t seed, vector<vector<int>>& outSol) {
        const int m = inst.m;
        mt19937 rng(seed);
        uniform_real_distribution<double> uni(0.0, 1.0);

        vector<vector<int>> bins(m);
        vector<int> bsum(m);
        vector<int> pool, chosen, rest;
        pool.reserve(inst.n);

        auto totalErr = [&]() {
            int e = 0;
            for (int b = 0; b < m; ++b) e += abs(bsum[b] - inst.rows[b]);
            return e;
        };

        // Repair sweep using exact 2-bin subset-sum DP on pairs of bins.
        auto repair2Bin = [&](int& err) {
            bool improved = true;
            while (improved && err > 0) {
                improved = false;
                vector<int> bad;
                for (int b = 0; b < m; ++b) {
                    if (bsum[b] != inst.rows[b]) bad.push_back(b);
                }
                if (bad.size() <= 1) break;

                // First try pairs whose combined sum matches combined capacity.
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

                // Next try overfull + underfull pairs to fix one bin via subset-sum DP.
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

            // If exactly 3 bins remain imbalanced, try solving them directly with BinByBin.
            if (err > 0) {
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
                    BinByBinSolver b3;
                    vector<vector<int>> subSol;
                    if (b3.run(sub, BinByBinSolver::BinOrder::SmallestFirst,
                               BinByBinSolver::ShipOrder::Desc, false, 10000, rng(), subSol)) {
                        for (int k = 0; k < 3; ++k) {
                            bins[bad[k]] = std::move(subSol[k]);
                            bsum[bad[k]] = inst.rows[bad[k]];
                        }
                        err = 0;
                    }
                }
            }
        };

        for (int restart = 0; restart < maxRestarts; ++restart) {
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
                // Slightly perturbed descending order.
                sort(order.begin(), order.end(), greater<int>());
                for (int i = 0; i + 1 < inst.n; ++i) {
                    if (rng() % 3 == 0) swap(order[i], order[i + 1]);
                }
            }

            // Greedy LPT initialization.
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
            repair2Bin(err);
            if (err == 0) {
                outSol = std::move(bins);
                return true;
            }

            double temp = 25.0;
            const double endTemp = 0.25;
            const double cool = pow(endTemp / temp, 1.0 / max(1, saStepsPerRestart));

            for (int step = 0; step < saStepsPerRestart; ++step) {
                temp *= cool;
                // Pick an imbalanced bin `a` most of the time.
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
                    // 1-move: move 1 ship from a to b.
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
                    // 1-1 swap between a and b.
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
                    // 2-1 swap: move 2 ships from a to b and 1 ship from b to a.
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
                if ((step & 255) == 255 && err <= 80) {
                    repair2Bin(err);
                    if (err == 0) {
                        outSol = std::move(bins);
                        return true;
                    }
                }
            }

            repair2Bin(err);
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

    ShipByShipSolver sbs;
    BinByBinSolver bbb;
    LocalSearchLNSSolver lns;

    // Fast passes (a few ms each) covering complementary hard classes.
    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::Desc, 20000, 1, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (sbs.run(inst, ShipByShipSolver::FitMode::Tightest,
                ShipByShipSolver::ShipOrder::RarestFirst, 20000, 2, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (bbb.run(inst, BinByBinSolver::BinOrder::SmallestFirst,
                BinByBinSolver::ShipOrder::Desc, false, 20000, 3, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (bbb.run(inst, BinByBinSolver::BinOrder::LargestFirst,
                BinByBinSolver::ShipOrder::Desc, false, 20000, 4, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }

    // Early Engine 3 burst: solves dense / narrow-band / high-N instances in ~1-3 ms.
    if (lns.run(inst, 8, 3000, 42, sol) && verifySolution(inst, sol)) {
        return sol;
    }

    if (sbs.run(inst, ShipByShipSolver::FitMode::Loosest,
                ShipByShipSolver::ShipOrder::Desc, 50000, 5, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }
    if (bbb.run(inst, BinByBinSolver::BinOrder::SmallestFirst,
                BinByBinSolver::ShipOrder::Asc, false, 50000, 6, sol) &&
        verifySolution(inst, sol)) {
        return sol;
    }

    // Escalating randomized portfolio loop until a valid solution is found.
    uint32_t seed = 100;
    int64_t budget = 100000;
    for (int round = 0; round < 30; ++round) {
        if (sbs.run(inst, ShipByShipSolver::FitMode::Random,
                    (round % 2 == 0) ? ShipByShipSolver::ShipOrder::Desc
                                     : ShipByShipSolver::ShipOrder::RarestFirst,
                    budget, ++seed, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        if (bbb.run(inst, BinByBinSolver::BinOrder::Random,
                    BinByBinSolver::ShipOrder::Random, true, budget, ++seed, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        if (lns.run(inst, 12, 6000 + round * 2000, ++seed, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        if (bbb.run(inst, BinByBinSolver::BinOrder::SmallestFirst,
                    BinByBinSolver::ShipOrder::Desc, true, budget, ++seed, sol) &&
            verifySolution(inst, sol)) {
            return sol;
        }
        budget = min<int64_t>(budget * 2, 2000000);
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
