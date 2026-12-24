#include "gtest/gtest.h"

#include "lib/sortingFun/intSorting.h"
#include "lib/sortingFun/intSortingRu.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kIntMin = std::numeric_limits<int>::min();
constexpr int kIntMax = std::numeric_limits<int>::max();

void checkBothSorts(const std::vector<int>& orig, const std::string& label = "") {
    std::vector<int> expected = orig;
    std::sort(expected.begin(), expected.end());

    std::vector<int> v1 = orig;
    sortInts(v1);
    ASSERT_EQ(v1, expected) << "sortInts mismatch on: " << label << " (n=" << orig.size() << ")";

    std::vector<int> v2 = orig;
    sortIntsRu(v2);
    ASSERT_EQ(v2, expected) << "sortIntsRu mismatch on: " << label << " (n=" << orig.size() << ")";
}

} // namespace

// 1. Exhaustive verification of ALL permutations for n = 0..7 (5,914 permutations).
TEST(IntSortingStress, ExhaustiveAllPermutationsUpTo7) {
    checkBothSorts({}, "empty");
    for (size_t n = 1; n <= 7; ++n) {
        std::vector<int> base(n);
        std::iota(base.begin(), base.end(), -static_cast<int>(n / 2));
        do {
            checkBothSorts(base, "perm_n=" + std::to_string(n));
        } while (std::next_permutation(base.begin(), base.end()));
    }
}

// 2. Exhaustive small sizes and every internal algorithm threshold boundary.
TEST(IntSortingStress, SmallSizesAndThresholds) {
    std::mt19937 rng(1001);
    std::uniform_int_distribution<int> full_dist(kIntMin, kIntMax);

    for (size_t n = 0; n <= 260; ++n) {
        std::vector<int> v(n);
        for (auto& x : v) x = full_dist(rng);
        checkBothSorts(v, "small_" + std::to_string(n));
    }

    const std::vector<size_t> boundaries = {
        55, 56, 57, 63, 64, 65, 127, 128, 129,
        255, 256, 257, 511, 512, 1023, 1024, 2047, 2048, 2049,
        4095, 4096, 4097, 8191, 8192, 8193, 16383, 16384,
        65535, 65536, 65537, 262143, 262144, 262145
    };
    for (size_t n : boundaries) {
        std::vector<int> v(n);
        for (auto& x : v) x = full_dist(rng);
        checkBothSorts(v, "boundary_" + std::to_string(n));
    }
}

// 3. Bit-level stress: single varying bit (0..31), adjacent bit pairs, sign-bit flips, extremes.
TEST(IntSortingStress, BitPatternsAndSignedExtremes) {
    std::mt19937 rng(2002);
    const size_t n = 20000;

    // Single bit varying for each of the 32 bits (including sign bit 31).
    for (int bit = 0; bit < 32; ++bit) {
        const uint32_t mask = 1u << bit;
        const uint32_t base = rng() & ~mask;
        std::vector<int> v(n);
        for (auto& x : v) {
            const uint32_t u = base | ((rng() & 1u) ? mask : 0u);
            x = static_cast<int>(u);
        }
        checkBothSorts(v, "single_bit_" + std::to_string(bit));
    }

    // Signed extreme pairs and clusters.
    const std::vector<std::vector<int>> alphabets = {
        {kIntMin},
        {kIntMax},
        {kIntMin, kIntMax},
        {kIntMin, kIntMin + 1},
        {kIntMax - 1, kIntMax},
        {-1, 0},
        {-1, 0, 1},
        {kIntMin, kIntMin + 1, -2049, -2048, -256, -1, 0, 1, 255, 256, 2047, 2048, kIntMax - 1, kIntMax},
        {static_cast<int>(0x55555555u), static_cast<int>(0xAAAAAAAAu), 0, -1}
    };
    for (size_t idx = 0; idx < alphabets.size(); ++idx) {
        const auto& alpha = alphabets[idx];
        std::vector<int> v(n);
        for (auto& x : v) x = alpha[rng() % alpha.size()];
        checkBothSorts(v, "alphabet_" + std::to_string(idx));
    }
}

// 4. Randomized fuzzing across 400 diverse shapes, bit widths, offsets, and hidden outliers.
TEST(IntSortingStress, RandomizedFuzzing) {
    std::mt19937 rng(3003);
    std::uniform_int_distribution<uint32_t> u32_dist(0u, 0xFFFFFFFFu);

    for (int trial = 0; trial < 400; ++trial) {
        const int mode = trial % 10;
        size_t n = 0;
        if (trial < 150) {
            n = rng() % 500;
        } else if (trial < 300) {
            n = 500 + (rng() % 12000);
        } else {
            n = 12000 + (rng() % 120000);
        }

        std::vector<int> v(n);
        if (n > 0) {
            switch (mode) {
                case 0: { // Full 32-bit uniform
                    for (auto& x : v) x = static_cast<int>(u32_dist(rng));
                    break;
                }
                case 1: { // Random bit-width range [base, base + (1 << w))
                    const int w = 1 + static_cast<int>(rng() % 31);
                    const uint32_t mask = (1u << w) - 1u;
                    const uint32_t base = u32_dist(rng);
                    for (auto& x : v) {
                        const uint32_t u = base + (u32_dist(rng) & mask);
                        x = static_cast<int>(u ^ 0x80000000u);
                    }
                    break;
                }
                case 2: { // Compact range + 1..3 hidden outliers at random indices
                    const uint32_t base = u32_dist(rng) & 0x7FFFFFFFu;
                    const uint32_t span = 1u + (rng() % 5000u);
                    for (auto& x : v) x = static_cast<int>((base + (rng() % span)) ^ 0x80000000u);
                    const size_t outliers = 1 + (rng() % 3);
                    for (size_t k = 0; k < outliers; ++k) {
                        v[rng() % n] = static_cast<int>(u32_dist(rng));
                    }
                    break;
                }
                case 3: { // Sorted + random unsorted tail (1..80 elements, crossing 64-element boundary)
                    int start = static_cast<int>(rng() % 100000) - 50000;
                    for (size_t i = 0; i < n; ++i) {
                        start += static_cast<int>(rng() % 3);
                        v[i] = start;
                    }
                    const size_t tail = std::min(n, static_cast<size_t>(1 + (rng() % 80)));
                    for (size_t k = 1; k <= tail; ++k) {
                        v[n - k] = static_cast<int>(u32_dist(rng));
                    }
                    break;
                }
                case 4: { // Reverse sorted with optional small perturbation
                    for (size_t i = 0; i < n; ++i) v[i] = static_cast<int>(n - i) * 3 - 100000;
                    if (rng() & 1u) {
                        const size_t swaps = 1 + (rng() % std::max<size_t>(1, n / 50));
                        for (size_t k = 0; k < swaps; ++k) std::swap(v[rng() % n], v[rng() % n]);
                    }
                    break;
                }
                case 5: { // All equal + optional 1 hidden outlier
                    const int val = static_cast<int>(u32_dist(rng));
                    std::fill(v.begin(), v.end(), val);
                    if (rng() & 1u) v[rng() % n] = static_cast<int>(u32_dist(rng));
                    break;
                }
                case 6: { // Heavy skew: 98% tiny cluster + 2% full range
                    const int cluster_base = static_cast<int>(u32_dist(rng));
                    for (size_t i = 0; i < n; ++i) {
                        if (rng() % 50 == 0) {
                            v[i] = static_cast<int>(u32_dist(rng));
                        } else {
                            v[i] = static_cast<int>(static_cast<uint32_t>(cluster_base) + (rng() % 4096u));
                        }
                    }
                    break;
                }
                case 7: { // Gaussian
                    const double sigma = std::pow(10.0, 2 + (rng() % 6));
                    std::normal_distribution<double> g(0.0, sigma);
                    for (auto& x : v) {
                        const double d = std::max<double>(kIntMin, std::min<double>(kIntMax, g(rng)));
                        x = static_cast<int>(d);
                    }
                    break;
                }
                case 8: { // Pipe organ / sawtooth
                    const size_t period = 16 + (rng() % 8192);
                    for (size_t i = 0; i < n; ++i) {
                        const size_t pos = i % period;
                        v[i] = static_cast<int>(pos < period / 2 ? pos : period - pos);
                    }
                    break;
                }
                case 9: { // Zipfian / power-law duplicates
                    const size_t k = 2 + (rng() % 200);
                    std::vector<int> pool(k);
                    for (auto& p : pool) p = static_cast<int>(u32_dist(rng));
                    for (auto& x : v) {
                        // Geometric-like heavy head
                        size_t idx = 0;
                        while (idx + 1 < k && (rng() & 1u)) ++idx;
                        x = pool[idx];
                    }
                    break;
                }
            }
        }
        checkBothSorts(v, "fuzz_trial_" + std::to_string(trial) + "_mode_" + std::to_string(mode));
    }
}

// 5. Large-scale adversarial load test exercising MSD (<10,11,11>), active-bit shifted MSD,
//    2-pass MSD+LSD, skewed bucket handler, counting sort, and outlier fallback at n = 3,000,000.
TEST(IntSortingStress, LargeScaleAdversarialLoad) {
    std::mt19937 rng(4004);
    std::uniform_int_distribution<int> full_dist(kIntMin, kIntMax);
    const size_t N = 3000000;

    // Full 32-bit uniform
    {
        std::vector<int> v(N);
        for (auto& x : v) x = full_dist(rng);
        checkBothSorts(v, "large_uniform_3M");
    }
    // 25-bit shifted Gaussian (heavy tails)
    {
        std::vector<int> v(N);
        std::normal_distribution<double> g(0.0, 1e6);
        for (auto& x : v) x = static_cast<int>(g(rng));
        checkBothSorts(v, "large_gaussian_3M");
    }
    // Heavy skew 99%/1% with wide local range (triggers bucket_skewed_to_dst MSD path)
    {
        std::vector<int> v(N);
        for (size_t i = 0; i < N; ++i) {
            v[i] = (i % 100 == 0) ? full_dist(rng) : static_cast<int>(rng() % 2000000);
        }
        checkBothSorts(v, "large_heavy_skew_wide_3M");
    }
    // Hidden single INT_MIN/INT_MAX outliers inside compact [0, 1000) array
    {
        std::vector<int> v(N);
        for (auto& x : v) x = static_cast<int>(rng() % 1000);
        v[N / 2 + 19] = kIntMin;
        v[N / 2 + 37] = kIntMax;
        checkBothSorts(v, "large_hidden_outliers_3M");
    }
    // Nearly sorted with 1% swaps
    {
        std::vector<int> v(N);
        std::iota(v.begin(), v.end(), -1500000);
        for (size_t k = 0; k < N / 100; ++k) {
            std::swap(v[rng() % N], v[rng() % N]);
        }
        checkBothSorts(v, "large_nearly_sorted_3M");
    }
    // Pipe organ
    {
        std::vector<int> v(N);
        for (size_t i = 0; i < N; ++i) v[i] = static_cast<int>(i < N / 2 ? i : N - i);
        checkBothSorts(v, "large_pipe_organ_3M");
    }
}

// 6. Very large array test (n = 20,000,001) exercising the <11,11,10> MSD top-level tier.
TEST(IntSortingStress, HugeArray20M) {
    std::mt19937 rng(5005);
    std::uniform_int_distribution<int> full_dist(kIntMin, kIntMax);
    const size_t N = 20000001;

    std::vector<int> orig(N);
    for (auto& x : orig) x = full_dist(rng);

    std::vector<int> v1 = orig;
    sortInts(v1);
    ASSERT_TRUE(std::is_sorted(v1.begin(), v1.end()));

    std::vector<int> v2 = orig;
    sortIntsRu(v2);
    ASSERT_TRUE(std::is_sorted(v2.begin(), v2.end()));
    ASSERT_EQ(v1, v2);

    // Verify multiset preservation via XOR + sum + quadratic sum checksums (O(n) without extra std::sort).
    uint64_t xor_orig = 0, sum_orig = 0, sq_orig = 0;
    uint64_t xor_got  = 0, sum_got  = 0, sq_got  = 0;
    for (size_t i = 0; i < N; ++i) {
        const uint64_t a = static_cast<uint32_t>(orig[i]);
        const uint64_t b = static_cast<uint32_t>(v2[i]);
        xor_orig ^= a; sum_orig += a; sq_orig += a * a;
        xor_got  ^= b; sum_got  += b; sq_got  += b * b;
    }
    EXPECT_EQ(xor_orig, xor_got);
    EXPECT_EQ(sum_orig, sum_got);
    EXPECT_EQ(sq_orig, sq_got);
}

// 7. Multi-threaded concurrent load test: verifies 100% thread safety under parallel load.
TEST(IntSortingStress, ConcurrentMultiThreadedLoad) {
    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned num_threads = std::max(2u, std::min(6u, hw ? hw : 4u));
    const size_t N = 500000;
    const int rounds = 4;

    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(num_threads);

    for (unsigned t = 0; t < num_threads; ++t) {
        threads.emplace_back([t, &failures]() {
            std::mt19937 rng(6006u + t * 97u);
            std::uniform_int_distribution<int> full_dist(kIntMin, kIntMax);

            for (int r = 0; r < rounds; ++r) {
                std::vector<int> orig(N);
                if (r % 4 == 0) {
                    for (auto& x : orig) x = full_dist(rng);
                } else if (r % 4 == 1) {
                    for (auto& x : orig) x = static_cast<int>(rng() % 50000);
                } else if (r % 4 == 2) {
                    for (size_t i = 0; i < N; ++i) {
                        orig[i] = (i % 100 == 0) ? full_dist(rng) : static_cast<int>(rng() % 1000000);
                    }
                } else {
                    std::iota(orig.begin(), orig.end(), -250000);
                    for (size_t k = 0; k < N / 100; ++k) std::swap(orig[rng() % N], orig[rng() % N]);
                }

                std::vector<int> expected = orig;
                std::sort(expected.begin(), expected.end());

                std::vector<int> v1 = orig;
                sortInts(v1);
                if (v1 != expected) failures.fetch_add(1, std::memory_order_relaxed);

                std::vector<int> v2 = orig;
                sortIntsRu(v2);
                if (v2 != expected) failures.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (auto& th : threads) th.join();
    EXPECT_EQ(failures.load(), 0);
}

// 8. Throughput / performance regression guard under load (when built with optimization).
#ifdef __OPTIMIZE__
TEST(IntSortingStress, PerformanceRegressionGuard) {
    std::mt19937 rng(7007);
    std::uniform_int_distribution<int> full_dist(kIntMin, kIntMax);
    const size_t N = 2000000;

    std::vector<int> orig(N);
    for (auto& x : orig) x = full_dist(rng);

    auto best_ms = [&](auto fn) {
        double best = 1e18;
        for (int it = 0; it < 3; ++it) {
            std::vector<int> v = orig;
            const auto t0 = std::chrono::steady_clock::now();
            fn(v);
            const auto t1 = std::chrono::steady_clock::now();
            EXPECT_TRUE(std::is_sorted(v.begin(), v.end()));
            const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            if (ms < best) best = ms;
        }
        return best;
    };

    const double t_std = best_ms([](auto& v) { std::sort(v.begin(), v.end()); });
    const double t_en  = best_ms(sortInts);
    const double t_ru  = best_ms(sortIntsRu);

    // Both implementations should comfortably beat std::sort by at least 2.5x on 2M uniform ints.
    EXPECT_LT(t_en * 2.5, t_std) << "sortInts=" << t_en << "ms vs std::sort=" << t_std << "ms";
    EXPECT_LT(t_ru * 2.5, t_std) << "sortIntsRu=" << t_ru << "ms vs std::sort=" << t_std << "ms";
}
#endif
