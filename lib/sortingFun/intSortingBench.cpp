#include "lib/sortingFun/intSorting.h"
#include "lib/sortingFun/intSortingRu.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <string>
#include <vector>

namespace {

void verify_all(const std::vector<int>& orig, const std::string& name) {
    std::vector<int> expected = orig;
    std::sort(expected.begin(), expected.end());

    std::vector<int> v1 = orig;
    sortInts(v1);
    if (v1 != expected) {
        std::cerr << "FAILED sortInts correctness test: " << name << " (size=" << orig.size() << ")\n";
        std::exit(1);
    }

    std::vector<int> v2 = orig;
    sortIntsRu(v2);
    if (v2 != expected) {
        std::cerr << "FAILED sortIntsRu correctness test: " << name << " (size=" << orig.size() << ")\n";
        std::exit(1);
    }
}

void run_correctness_tests() {
    std::mt19937 rng(20261224);
    std::uniform_int_distribution<int> full_dist(
        std::numeric_limits<int>::min(),
        std::numeric_limits<int>::max()
    );

    // 1. Exhaustive small sizes 0..140 + boundary sizes around every internal threshold.
    std::vector<size_t> sizes;
    for (size_t n = 0; n <= 140; ++n) sizes.push_back(n);
    for (size_t n : {size_t(255), size_t(256), size_t(511), size_t(512),
                     size_t(1024), size_t(2047), size_t(2048), size_t(4096), size_t(8191), size_t(8192),
                     size_t(8193), size_t(16384), size_t(65536), size_t(100000)}) {
        sizes.push_back(n);
    }

    for (size_t n : sizes) {
        std::vector<int> v(n);
        for (auto& x : v) x = full_dist(rng);
        verify_all(v, "uniform_full_" + std::to_string(n));
    }

    // 2. Signed edge cases & extreme values.
    {
        const std::vector<int> extremes = {
            std::numeric_limits<int>::min(),
            std::numeric_limits<int>::min() + 1,
            -1000000, -2049, -2048, -256, -1, 0, 1, 255, 256, 2047, 2048, 1000000,
            std::numeric_limits<int>::max() - 1,
            std::numeric_limits<int>::max()
        };
        for (size_t n : {size_t(16), size_t(64), size_t(128), size_t(1000), size_t(20000)}) {
            std::vector<int> v(n);
            for (auto& x : v) x = extremes[rng() % extremes.size()];
            verify_all(v, "extremes_" + std::to_string(n));
        }
    }

    // 3. Special patterns & adversarial distributions (including hidden unsampled outliers!).
    for (size_t n : {size_t(10000), size_t(100000), size_t(3000000)}) {
        // Already sorted
        {
            std::vector<int> v(n);
            std::iota(v.begin(), v.end(), -static_cast<int>(n / 2));
            verify_all(v, "sorted_" + std::to_string(n));
        }
        // Reverse sorted
        {
            std::vector<int> v(n);
            for (size_t i = 0; i < n; ++i) v[i] = static_cast<int>(n - i) - 1000;
            verify_all(v, "reverse_" + std::to_string(n));
        }
        // Sorted with small unsorted tail
        {
            std::vector<int> v(n);
            std::iota(v.begin(), v.end(), 0);
            for (size_t k = 1; k <= 20; ++k) v[n - k] = full_dist(rng);
            verify_all(v, "sorted_tail_" + std::to_string(n));
        }
        // All equal
        {
            std::vector<int> v(n, -42);
            verify_all(v, "all_equal_" + std::to_string(n));
        }
        // All equal except 1 hidden outlier (forces speculative all-equal fallback!)
        {
            std::vector<int> v(n, 7);
            v[n / 2 + 13] = std::numeric_limits<int>::min();
            v[n / 3 + 7] = std::numeric_limits<int>::max();
            verify_all(v, "equal_hidden_outliers_" + std::to_string(n));
        }
        // Compact range [0, 1000) + 1 hidden outlier (forces speculative counting fallback!)
        {
            std::vector<int> v(n);
            for (auto& x : v) x = static_cast<int>(rng() % 1000);
            v[n / 2 + 17] = std::numeric_limits<int>::min();
            verify_all(v, "compact_hidden_outlier_" + std::to_string(n));
        }
        // Binary {INT_MIN, INT_MIN + 1} (range == 1)
        {
            std::vector<int> v(n);
            for (auto& x : v) x = std::numeric_limits<int>::min() + static_cast<int>(rng() & 1u);
            verify_all(v, "binary_" + std::to_string(n));
        }
        // Range crossing 2^22 boundary
        {
            std::vector<int> v(n);
            for (auto& x : v) x = (1 << 22) - 500000 + static_cast<int>(rng() % 1000000);
            verify_all(v, "cross_2p22_" + std::to_string(n));
        }
        // 25-bit range
        {
            std::vector<int> v(n);
            for (auto& x : v) x = -10000000 + static_cast<int>(rng() % 20000000);
            verify_all(v, "range_25bit_" + std::to_string(n));
        }
        // Heavily skewed: 99% in small range + 1% full 32-bit
        {
            std::vector<int> v(n);
            for (size_t i = 0; i < n; ++i) {
                v[i] = (i % 100 == 0) ? full_dist(rng) : static_cast<int>(rng() % 50000);
            }
            verify_all(v, "heavy_skew_small_" + std::to_string(n));
        }
        // Heavily skewed: 99% in wide local range + 1% full 32-bit
        {
            std::vector<int> v(n);
            for (size_t i = 0; i < n; ++i) {
                v[i] = (i % 100 == 0) ? full_dist(rng) : static_cast<int>(rng() % 2000000);
            }
            verify_all(v, "heavy_skew_wide_" + std::to_string(n));
        }
        // Only lowest 11 bits varying (negative prefix)
        {
            std::vector<int> v(n);
            for (auto& x : v) x = -4096 + static_cast<int>(rng() % 1000);
            verify_all(v, "low11_neg_" + std::to_string(n));
        }
        // Pipe organ
        {
            std::vector<int> v(n);
            for (size_t i = 0; i < n; ++i) v[i] = static_cast<int>(i < n / 2 ? i : n - i);
            verify_all(v, "pipe_organ_" + std::to_string(n));
        }
        // Sawtooth
        {
            std::vector<int> v(n);
            for (size_t i = 0; i < n; ++i) v[i] = static_cast<int>(i % 4096);
            verify_all(v, "sawtooth_" + std::to_string(n));
        }
    }

    std::cout << "All correctness tests PASSED (sortInts & sortIntsRu)!\n\n";
}

template <typename Fn>
double measure_best_ms(const std::vector<int>& orig, Fn fn, int iters) {
    double best = 1e18;
    for (int it = 0; it < iters; ++it) {
        std::vector<int> v = orig;
        const auto t0 = std::chrono::steady_clock::now();
        fn(v);
        const auto t1 = std::chrono::steady_clock::now();
        if (!std::is_sorted(v.begin(), v.end())) {
            std::cerr << "Benchmark output not sorted!\n";
            std::exit(1);
        }
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        if (ms < best) best = ms;
    }
    return best;
}

template <typename Fn>
double measure_batch_best_ns(const std::vector<std::vector<int>>& orig_batch, Fn fn, int reps) {
    double best = 1e18;
    for (int r = 0; r < reps; ++r) {
        auto batch = orig_batch;
        const auto t0 = std::chrono::steady_clock::now();
        for (auto& v : batch) {
            fn(v);
        }
        const auto t1 = std::chrono::steady_clock::now();
        for (const auto& v : batch) {
            if (!std::is_sorted(v.begin(), v.end())) {
                std::cerr << "Small-batch benchmark output not sorted!\n";
                std::exit(1);
            }
        }
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() /
                          static_cast<double>(batch.size());
        if (ns < best) best = ns;
    }
    return best;
}

void run_benchmarks() {
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> full_dist(
        std::numeric_limits<int>::min(),
        std::numeric_limits<int>::max()
    );

    // Part 1: Small arrays (batched, reported in ns/sort)
    std::cout << "=== Small Arrays (Uniform 32-bit int, ns/sort) ===\n";
    std::cout << std::left << std::setw(14) << "Size"
              << std::right << std::setw(13) << "std::sort"
              << std::setw(13) << "sortInts"
              << std::setw(13) << "sortIntsRu"
              << std::setw(12) << "Ru/std\n";
    std::cout << std::string(65, '-') << "\n";

    for (size_t n : {size_t(8), size_t(16), size_t(24), size_t(32),
                     size_t(48), size_t(64), size_t(96), size_t(128), size_t(256), size_t(512)}) {
        const size_t batches = std::max<size_t>(200, 100000 / n);
        std::vector<std::vector<int>> batch(batches, std::vector<int>(n));
        for (auto& v : batch) {
            for (auto& x : v) x = full_dist(rng);
        }
        const double t_std = measure_batch_best_ns(batch, [](auto& x) { std::sort(x.begin(), x.end()); }, 5);
        const double t_en  = measure_batch_best_ns(batch, sortInts, 5);
        const double t_ru  = measure_batch_best_ns(batch, sortIntsRu, 5);
        std::cout << std::left << std::setw(14) << ("n = " + std::to_string(n))
                  << std::right << std::fixed << std::setprecision(1)
                  << std::setw(10) << t_std << " ns"
                  << std::setw(10) << t_en  << " ns"
                  << std::setw(10) << t_ru  << " ns"
                  << std::setw(10) << std::setprecision(2) << (t_std / t_ru) << "x\n";
    }

    auto print_row = [](const std::string& label, size_t n, double t_std, double t_en, double t_ru) {
        const double throughput_m = (static_cast<double>(n) / (t_ru * 1e-3)) / 1e6;
        std::cout << std::left << std::setw(34) << label
                  << std::right << std::fixed << std::setprecision(3)
                  << std::setw(10) << t_std << " ms"
                  << std::setw(10) << t_en  << " ms"
                  << std::setw(10) << t_ru  << " ms"
                  << std::setw(9)  << std::setprecision(2) << (t_std / t_ru) << "x"
                  << std::setw(10) << std::setprecision(1) << throughput_m << " M/s\n";
    };

    // Part 2: Medium/Large scaling
    std::cout << "\n=== Medium & Large Arrays ===\n";
    std::cout << std::left << std::setw(34) << "Workload"
              << std::right << std::setw(13) << "std::sort"
              << std::setw(13) << "sortInts"
              << std::setw(13) << "sortIntsRu"
              << std::setw(10) << "Ru/std"
              << std::setw(14) << "Ru M/s\n";
    std::cout << std::string(97, '-') << "\n";

    for (size_t n : {size_t(1000), size_t(10000), size_t(100000), size_t(1000000), size_t(10000000)}) {
        std::vector<int> v(n);
        for (auto& x : v) x = full_dist(rng);
        const int iters = (n >= 10000000) ? 5 : (n >= 1000000 ? 7 : 15);
        print_row("Uniform 32-bit (n=" + std::to_string(n) + ")", n,
                  measure_best_ms(v, [](auto& x) { std::sort(x.begin(), x.end()); }, iters),
                  measure_best_ms(v, sortInts, iters),
                  measure_best_ms(v, sortIntsRu, iters));
    }

    // Part 3: Diverse distributions at n = 5,000,000
    std::cout << std::string(97, '-') << "\n";
    const size_t N = 5000000;
    const int iters = 5;

    auto bench_dist = [&](const std::string& name, const std::vector<int>& v) {
        print_row(name, v.size(),
                  measure_best_ms(v, [](auto& x) { std::sort(x.begin(), x.end()); }, iters),
                  measure_best_ms(v, sortInts, iters),
                  measure_best_ms(v, sortIntsRu, iters));
    };

    {
        std::vector<int> v(N);
        for (auto& x : v) x = static_cast<int>(rng() % 1000000);
        bench_dist("Range [0, 1M) (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        for (auto& x : v) x = static_cast<int>(rng() % 10000);
        bench_dist("Small range [0, 10K) (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        for (auto& x : v) x = static_cast<int>(rng() & 1u);
        bench_dist("Binary {0, 1} (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        std::iota(v.begin(), v.end(), -2500000);
        bench_dist("Already sorted (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        for (size_t i = 0; i < N; ++i) v[i] = static_cast<int>(N - i);
        bench_dist("Reverse sorted (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        std::iota(v.begin(), v.end(), 0);
        for (size_t k = 1; k <= 32; ++k) v[N - k] = full_dist(rng);
        bench_dist("Sorted + 32 unsorted tail (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        std::iota(v.begin(), v.end(), 0);
        for (size_t k = 0; k < N / 100; ++k) {
            std::swap(v[rng() % N], v[rng() % N]);
        }
        bench_dist("Nearly sorted 1% swaps (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        for (size_t i = 0; i < N; ++i) {
            v[i] = (i % 100 == 0) ? full_dist(rng) : static_cast<int>(rng() % 50000);
        }
        bench_dist("Heavy skew 99%/1% (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        std::normal_distribution<double> gdist(0.0, 1e6);
        for (auto& x : v) x = static_cast<int>(gdist(rng));
        bench_dist("Gaussian sigma=1e6 (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        for (size_t i = 0; i < N; ++i) {
            v[i] = static_cast<int>(i < N / 2 ? i : N - i);
        }
        bench_dist("Pipe organ (n=5M)", v);
    }
    {
        std::vector<int> v(N);
        for (size_t i = 0; i < N; ++i) {
            v[i] = static_cast<int>(i % 4096);
        }
        bench_dist("Sawtooth mod 4096 (n=5M)", v);
    }
}

} // namespace

int main(int argc, char** argv) {
    bool skip_tests = false;
    bool tests_only = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--skip-tests") == 0) {
            skip_tests = true;
        } else if (std::strcmp(argv[i], "--tests-only") == 0) {
            tests_only = true;
        }
    }

    if (!skip_tests) {
        run_correctness_tests();
    }
    if (!tests_only) {
        run_benchmarks();
    }
    return 0;
}
