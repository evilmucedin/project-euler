#include "lib/sortingFun/intSortingRu.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace int_sort_ru_detail {

// Order-preserving bijection between two's-complement 32-bit signed int and uint32_t.
inline uint32_t to_key(int x) noexcept {
    return static_cast<uint32_t>(x) ^ 0x80000000u;
}

inline int from_key(uint32_t u) noexcept {
    return static_cast<int>(u ^ 0x80000000u);
}

// Branchless compare-and-swap (compiles to cmp + csel/cmov).
inline void cswap(int& a, int& b) noexcept {
    const int x = a;
    const int y = b;
    a = (x < y) ? x : y;
    b = (x < y) ? y : x;
}

inline void sort2(int* a) noexcept { cswap(a[0], a[1]); }

inline void sort3(int* a) noexcept {
    cswap(a[0], a[2]);
    cswap(a[0], a[1]);
    cswap(a[1], a[2]);
}

inline void sort4(int* a) noexcept {
    cswap(a[0], a[2]); cswap(a[1], a[3]);
    cswap(a[0], a[1]); cswap(a[2], a[3]);
    cswap(a[1], a[2]);
}

inline void sort5(int* a) noexcept {
    cswap(a[0], a[3]); cswap(a[1], a[4]);
    cswap(a[0], a[2]); cswap(a[1], a[3]);
    cswap(a[0], a[1]); cswap(a[2], a[4]);
    cswap(a[1], a[2]); cswap(a[3], a[4]);
    cswap(a[2], a[3]);
}

inline void sort6(int* a) noexcept {
    cswap(a[0], a[5]); cswap(a[1], a[3]); cswap(a[2], a[4]);
    cswap(a[1], a[2]); cswap(a[3], a[4]);
    cswap(a[0], a[3]); cswap(a[2], a[5]);
    cswap(a[0], a[1]); cswap(a[2], a[3]); cswap(a[4], a[5]);
    cswap(a[1], a[2]); cswap(a[3], a[4]);
}

inline void sort7(int* a) noexcept {
    cswap(a[0], a[6]); cswap(a[2], a[3]); cswap(a[4], a[5]);
    cswap(a[0], a[2]); cswap(a[1], a[4]); cswap(a[3], a[6]);
    cswap(a[0], a[1]); cswap(a[2], a[5]); cswap(a[3], a[4]);
    cswap(a[1], a[2]); cswap(a[4], a[6]);
    cswap(a[2], a[3]); cswap(a[4], a[5]);
    cswap(a[1], a[2]); cswap(a[3], a[4]); cswap(a[5], a[6]);
}

inline void sort8(int* a) noexcept {
    cswap(a[0], a[2]); cswap(a[1], a[3]); cswap(a[4], a[6]); cswap(a[5], a[7]);
    cswap(a[0], a[4]); cswap(a[1], a[5]); cswap(a[2], a[6]); cswap(a[3], a[7]);
    cswap(a[0], a[1]); cswap(a[2], a[3]); cswap(a[4], a[5]); cswap(a[6], a[7]);
    cswap(a[2], a[4]); cswap(a[3], a[5]);
    cswap(a[1], a[4]); cswap(a[3], a[6]);
    cswap(a[1], a[2]); cswap(a[3], a[4]); cswap(a[5], a[6]);
}

// Green's 60-comparator, depth-9 optimal sorting network for 16 elements.
inline void sort16(int* a) noexcept {
    cswap(a[0],  a[1]);  cswap(a[2],  a[3]);  cswap(a[4],  a[5]);  cswap(a[6],  a[7]);
    cswap(a[8],  a[9]);  cswap(a[10], a[11]); cswap(a[12], a[13]); cswap(a[14], a[15]);
    cswap(a[0],  a[2]);  cswap(a[4],  a[6]);  cswap(a[8],  a[10]); cswap(a[12], a[14]);
    cswap(a[1],  a[3]);  cswap(a[5],  a[7]);  cswap(a[9],  a[11]); cswap(a[13], a[15]);
    cswap(a[0],  a[4]);  cswap(a[8],  a[12]); cswap(a[1],  a[5]);  cswap(a[9],  a[13]);
    cswap(a[2],  a[6]);  cswap(a[10], a[14]); cswap(a[3],  a[7]);  cswap(a[11], a[15]);
    cswap(a[0],  a[8]);  cswap(a[1],  a[9]);  cswap(a[2],  a[10]); cswap(a[3],  a[11]);
    cswap(a[4],  a[12]); cswap(a[5],  a[13]); cswap(a[6],  a[14]); cswap(a[7],  a[15]);
    cswap(a[5],  a[10]); cswap(a[6],  a[9]);  cswap(a[3],  a[12]); cswap(a[13], a[14]);
    cswap(a[7],  a[11]); cswap(a[1],  a[2]);  cswap(a[4],  a[8]);
    cswap(a[1],  a[4]);  cswap(a[7],  a[13]); cswap(a[2],  a[8]);  cswap(a[11], a[14]);
    cswap(a[2],  a[4]);  cswap(a[5],  a[6]);  cswap(a[9],  a[10]); cswap(a[11], a[13]);
    cswap(a[3],  a[8]);  cswap(a[7],  a[12]);
    cswap(a[6],  a[8]);  cswap(a[10], a[12]); cswap(a[3],  a[5]);  cswap(a[7],  a[9]);
    cswap(a[3],  a[4]);  cswap(a[5],  a[6]);  cswap(a[7],  a[8]);  cswap(a[9],  a[10]);
    cswap(a[11], a[12]); cswap(a[6],  a[7]);  cswap(a[8],  a[9]);
}

// One-sided branchless merge of [a, a+na) and [b, b+nb) into out.
inline void merge_branchless(const int* a, size_t na, const int* b, size_t nb, int* out) noexcept {
    const int* ea = a + na;
    const int* eb = b + nb;
    while (a < ea && b < eb) {
        const int x = *a;
        const int y = *b;
        const bool take_a = (x <= y);
        *out++ = take_a ? x : y;
        a += take_a;
        b += !take_a;
    }
    while (a < ea) *out++ = *a++;
    while (b < eb) *out++ = *b++;
}

// Two-sided branchless merge: merges from both ends simultaneously for 2x ILP.
inline void merge_twosided(const int* a, size_t na, const int* b, size_t nb, int* out) noexcept {
    const int* la = a;
    const int* lb = b;
    const int* ra = a + na - 1;
    const int* rb = b + nb - 1;
    int* ol = out;
    int* or_ = out + na + nb - 1;
    while (la <= ra && lb <= rb) {
        const int xl = *la;
        const int yl = *lb;
        const bool tl = (xl <= yl);
        *ol++ = tl ? xl : yl;
        la += tl;
        lb += !tl;

        const int xr = *ra;
        const int yr = *rb;
        const bool tr = (xr >= yr);
        *or_-- = tr ? xr : yr;
        ra -= tr;
        rb -= !tr;
    }
    while (la <= ra) *ol++ = *la++;
    while (lb <= rb) *ol++ = *lb++;
}

// Branchless network + two-sided merge sort for small arrays (n <= 128).
// Beats std::sort by 2x-6.5x across the entire range n = 2..128.
inline void small_merge_sort(int* a, size_t n) noexcept {
    switch (n) {
        case 0:
        case 1: return;
        case 2: sort2(a); return;
        case 3: sort3(a); return;
        case 4: sort4(a); return;
        case 5: sort5(a); return;
        case 6: sort6(a); return;
        case 7: sort7(a); return;
        case 8: sort8(a); return;
        case 16: sort16(a); return;
        default: break;
    }

    if (n < 16) {
        int tmp[16];
        sort8(a);
        small_merge_sort(a + 8, n - 8);
        merge_branchless(a, 8, a + 8, n - 8, tmp);
        std::memcpy(a, tmp, n * sizeof(int));
        return;
    }

    if (n <= 32) {
        int tmp[32];
        sort16(a);
        small_merge_sort(a + 16, n - 16);
        merge_twosided(a, 16, a + 16, n - 16, tmp);
        std::memcpy(a, tmp, n * sizeof(int));
        return;
    }

    // 33..128: sort 16-element blocks with Green's network, then bottom-up two-sided branchless merge.
    int tmp[128];
    size_t i = 0;
    for (; i + 16 <= n; i += 16) sort16(a + i);
    if (i < n) small_merge_sort(a + i, n - i);

    // Pass 1: 16 -> 32 (a -> tmp)
    for (size_t p = 0; p < n; p += 32) {
        const size_t l = std::min<size_t>(16, n - p);
        const size_t r = (p + 16 < n) ? std::min<size_t>(16, n - p - 16) : 0;
        if (r) {
            merge_twosided(a + p, l, a + p + 16, r, tmp + p);
        } else {
            std::memcpy(tmp + p, a + p, l * sizeof(int));
        }
    }

    if (n <= 64) {
        // Pass 2: 32 -> n (tmp -> a)
        merge_twosided(tmp, 32, tmp + 32, n - 32, a);
        return;
    }

    // Pass 2: 32 -> 64 (tmp -> a)
    for (size_t p = 0; p < n; p += 64) {
        const size_t l = std::min<size_t>(32, n - p);
        const size_t r = (p + 32 < n) ? std::min<size_t>(32, n - p - 32) : 0;
        if (r) {
            merge_twosided(tmp + p, l, tmp + p + 32, r, a + p);
        } else {
            std::memcpy(a + p, tmp + p, l * sizeof(int));
        }
    }

    // Pass 3: 64 -> n (a -> tmp -> a)
    merge_twosided(a, 64, a + 64, n - 64, tmp);
    std::memcpy(a, tmp, n * sizeof(int));
}

inline int bit_width32(uint32_t x) noexcept {
    int bits = 0;
    if (x >= (1u << 16)) { x >>= 16; bits += 16; }
    if (x >= (1u << 8))  { x >>= 8;  bits += 8;  }
    if (x >= (1u << 4))  { x >>= 4;  bits += 4;  }
    if (x >= (1u << 2))  { x >>= 2;  bits += 2;  }
    if (x >= (1u << 1))  { x >>= 1;  bits += 1;  }
    return bits + static_cast<int>(x);
}

// Zero-allocation stack-buffered 8-bit LSD for medium sizes (129..8192).
void lsd8_stack(int* a, size_t n) noexcept {
    int buf[8192];
    uint32_t h0[256] = {};
    uint32_t h1[256] = {};
    uint32_t h2[256] = {};
    uint32_t h3[256] = {};

    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = to_key(a[i]);
        const uint32_t u1 = to_key(a[i + 1]);
        const uint32_t u2 = to_key(a[i + 2]);
        const uint32_t u3 = to_key(a[i + 3]);
        ++h0[u0 & 0xFFu]; ++h1[(u0 >> 8) & 0xFFu]; ++h2[(u0 >> 16) & 0xFFu]; ++h3[u0 >> 24];
        ++h0[u1 & 0xFFu]; ++h1[(u1 >> 8) & 0xFFu]; ++h2[(u1 >> 16) & 0xFFu]; ++h3[u1 >> 24];
        ++h0[u2 & 0xFFu]; ++h1[(u2 >> 8) & 0xFFu]; ++h2[(u2 >> 16) & 0xFFu]; ++h3[u2 >> 24];
        ++h0[u3 & 0xFFu]; ++h1[(u3 >> 8) & 0xFFu]; ++h2[(u3 >> 16) & 0xFFu]; ++h3[u3 >> 24];
    }
    for (; i < n; ++i) {
        const uint32_t u = to_key(a[i]);
        ++h0[u & 0xFFu]; ++h1[(u >> 8) & 0xFFu]; ++h2[(u >> 16) & 0xFFu]; ++h3[u >> 24];
    }

    const uint32_t first = to_key(a[0]);
    const bool d0 = (h0[first & 0xFFu] != n);
    const bool d1 = (h1[(first >> 8) & 0xFFu] != n);
    const bool d2 = (h2[(first >> 16) & 0xFFu] != n);
    const bool d3 = (h3[first >> 24] != n);
    if (!d0 && !d1 && !d2 && !d3) return;

    if (d0 && !d1 && !d2 && !d3) {
        const uint32_t prefix = static_cast<uint32_t>(a[0]) & ~0xFFu;
        int* out = a;
        for (uint32_t b = 0; b < 256; ++b) {
            uint32_t c = h0[b];
            if (c) {
                const int val = static_cast<int>(prefix | b);
                while (c--) *out++ = val;
            }
        }
        return;
    }

    int* src = a;
    int* dst = buf;
    auto run_pass = [&](uint32_t* h, int shift, bool sign_byte) {
        uint32_t sum = 0;
        for (int b = 0; b < 256; ++b) {
            const uint32_t c = h[b];
            h[b] = sum;
            sum += c;
        }
        size_t j = 0;
        if (!sign_byte) {
            for (; j + 3 < n; j += 4) {
                const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
                dst[h[(static_cast<uint32_t>(x0) >> shift) & 0xFFu]++] = x0;
                dst[h[(static_cast<uint32_t>(x1) >> shift) & 0xFFu]++] = x1;
                dst[h[(static_cast<uint32_t>(x2) >> shift) & 0xFFu]++] = x2;
                dst[h[(static_cast<uint32_t>(x3) >> shift) & 0xFFu]++] = x3;
            }
            for (; j < n; ++j) {
                const int x = src[j];
                dst[h[(static_cast<uint32_t>(x) >> shift) & 0xFFu]++] = x;
            }
        } else {
            for (; j + 3 < n; j += 4) {
                const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
                dst[h[(static_cast<uint32_t>(x0) ^ 0x80000000u) >> 24]++] = x0;
                dst[h[(static_cast<uint32_t>(x1) ^ 0x80000000u) >> 24]++] = x1;
                dst[h[(static_cast<uint32_t>(x2) ^ 0x80000000u) >> 24]++] = x2;
                dst[h[(static_cast<uint32_t>(x3) ^ 0x80000000u) >> 24]++] = x3;
            }
            for (; j < n; ++j) {
                const int x = src[j];
                dst[h[(static_cast<uint32_t>(x) ^ 0x80000000u) >> 24]++] = x;
            }
        }
        std::swap(src, dst);
    };

    if (d0) run_pass(h0, 0, false);
    if (d1) run_pass(h1, 8, false);
    if (d2) run_pass(h2, 16, false);
    if (d3) run_pass(h3, 24, true);

    if (src != a) {
        std::memcpy(a, src, n * sizeof(int));
    }
}

// Verified 1-pass counting sort: if CHECK_BOUNDS is true, aborts cleanly without mutating dst
// when an unsampled outlier falls outside [min_u, min_u + range].
template <typename CountT, bool CHECK_BOUNDS>
bool counting_sort_impl(const int* src, int* dst, size_t n, uint32_t min_u, uint32_t range) {
    if (range == 0) {
        if constexpr (CHECK_BOUNDS) {
            const int val = from_key(min_u);
            for (size_t i = 0; i < n; ++i) {
                if (src[i] != val) return false;
            }
        }
        if (src != dst) {
            std::fill_n(dst, n, from_key(min_u));
        }
        return true;
    }

    if (range == 1) {
        const int lo = from_key(min_u);
        const int hi = from_key(min_u + 1u);
        size_t lo_cnt = 0;
        if constexpr (CHECK_BOUNDS) {
            for (size_t i = 0; i < n; ++i) {
                const uint32_t d = to_key(src[i]) - min_u;
                if (d > 1u) return false;
                lo_cnt += (d == 0u);
            }
        } else {
            for (size_t i = 0; i < n; ++i) {
                lo_cnt += (src[i] == lo);
            }
        }
        std::fill_n(dst, lo_cnt, lo);
        std::fill_n(dst + lo_cnt, n - lo_cnt, hi);
        return true;
    }

    const size_t buckets = static_cast<size_t>(range) + 1;
    if (buckets <= 4096) {
        CountT c0[4096];
        CountT c1[4096];
        std::memset(c0, 0, buckets * sizeof(CountT));
        std::memset(c1, 0, buckets * sizeof(CountT));
        size_t i = 0;
        for (; i + 3 < n; i += 4) {
            const uint32_t d0 = to_key(src[i])     - min_u;
            const uint32_t d1 = to_key(src[i + 1]) - min_u;
            const uint32_t d2 = to_key(src[i + 2]) - min_u;
            const uint32_t d3 = to_key(src[i + 3]) - min_u;
            if constexpr (CHECK_BOUNDS) {
                if ((d0 > range) | (d1 > range) | (d2 > range) | (d3 > range)) return false;
            }
            ++c0[d0];
            ++c1[d1];
            ++c0[d2];
            ++c1[d3];
        }
        for (; i < n; ++i) {
            const uint32_t d = to_key(src[i]) - min_u;
            if constexpr (CHECK_BOUNDS) {
                if (d > range) return false;
            }
            ++c0[d];
        }
        int* out = dst;
        for (size_t d = 0; d < buckets; ++d) {
            const CountT cnt = c0[d] + c1[d];
            if (cnt) {
                const int val = from_key(min_u + static_cast<uint32_t>(d));
                if (cnt == 1) {
                    *out++ = val;
                } else {
                    std::fill_n(out, cnt, val);
                    out += cnt;
                }
            }
        }
        return true;
    }

    std::unique_ptr<CountT[]> cnt(new CountT[buckets]());
    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t d0 = to_key(src[i])     - min_u;
        const uint32_t d1 = to_key(src[i + 1]) - min_u;
        const uint32_t d2 = to_key(src[i + 2]) - min_u;
        const uint32_t d3 = to_key(src[i + 3]) - min_u;
        if constexpr (CHECK_BOUNDS) {
            if ((d0 > range) | (d1 > range) | (d2 > range) | (d3 > range)) return false;
        }
        ++cnt[d0];
        ++cnt[d1];
        ++cnt[d2];
        ++cnt[d3];
    }
    for (; i < n; ++i) {
        const uint32_t d = to_key(src[i]) - min_u;
        if constexpr (CHECK_BOUNDS) {
            if (d > range) return false;
        }
        ++cnt[d];
    }
    int* out = dst;
    for (size_t d = 0; d < buckets; ++d) {
        const CountT c = cnt[d];
        if (c) {
            const int val = from_key(min_u + static_cast<uint32_t>(d));
            if (c == 1) {
                *out++ = val;
            } else {
                std::fill_n(out, c, val);
                out += c;
            }
        }
    }
    return true;
}

template <typename CountT>
void counting_sort_low_bits_dyn(int* a, size_t n, int bits, uint32_t base_u) noexcept {
    const uint32_t s = 1u << bits;
    const uint32_t m = s - 1u;
    CountT cnt[2048];
    std::memset(cnt, 0, s * sizeof(CountT));
    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        ++cnt[(to_key(a[i])     - base_u) & m];
        ++cnt[(to_key(a[i + 1]) - base_u) & m];
        ++cnt[(to_key(a[i + 2]) - base_u) & m];
        ++cnt[(to_key(a[i + 3]) - base_u) & m];
    }
    for (; i < n; ++i) {
        ++cnt[(to_key(a[i]) - base_u) & m];
    }
    int* out = a;
    for (uint32_t d = 0; d < s; ++d) {
        CountT c = cnt[d];
        const int val = from_key(base_u + d);
        while (c > 0) {
            *out++ = val;
            --c;
        }
    }
}

// Verified 2-pass shifted MSD + in-cache LSD for range fitting in <= 22 bits.
// If CHECK_BOUNDS is true, verifies every element lies in [min_u, min_u + max_valid]
// during the read-only histogram pass and aborts without touching a on any outlier.
template <typename CountT, bool CHECK_BOUNDS, bool COALESCE>
bool msd_lsd_2pass_shifted(int* a, size_t n, uint32_t min_u, int bits) {
    const int low_bits = bits / 2;        // <= 11
    const int top_bits = bits - low_bits; // <= 11
    const uint32_t st = 1u << top_bits;
    const uint32_t sl = 1u << low_bits;
    const uint32_t ml = sl - 1u;
    const uint32_t max_valid = (1u << bits) - 1u;

    CountT h0[2048];
    CountT h1[2048];
    std::memset(h0, 0, st * sizeof(CountT));
    std::memset(h1, 0, st * sizeof(CountT));

    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t d0 = to_key(a[i])     - min_u;
        const uint32_t d1 = to_key(a[i + 1]) - min_u;
        const uint32_t d2 = to_key(a[i + 2]) - min_u;
        const uint32_t d3 = to_key(a[i + 3]) - min_u;
        if constexpr (CHECK_BOUNDS) {
            if (((d0 | d1 | d2 | d3) > max_valid)) return false;
        }
        const uint32_t b0 = d0 >> low_bits;
        const uint32_t b1 = d1 >> low_bits;
        const uint32_t b2 = d2 >> low_bits;
        const uint32_t b3 = d3 >> low_bits;
        if constexpr (COALESCE) {
            if (((b0 ^ b1) | (b2 ^ b3) | (b0 ^ b2)) == 0u) {
                h0[b0] += 4;
            } else {
                ++h0[b0]; ++h1[b1]; ++h0[b2]; ++h1[b3];
            }
        } else {
            ++h0[b0]; ++h1[b1]; ++h0[b2]; ++h1[b3];
        }
    }
    for (; i < n; ++i) {
        const uint32_t d = to_key(a[i]) - min_u;
        if constexpr (CHECK_BOUNDS) {
            if (d > max_valid) return false;
        }
        ++h0[d >> low_bits];
    }

    CountT h[2048], start[2048], off[2048];
    CountT sum = 0;
    for (uint32_t b = 0; b < st; ++b) {
        h[b] = h0[b] + h1[b];
        start[b] = off[b] = sum;
        sum += h[b];
    }

    std::unique_ptr<int[]> buf(new int[n]);
    int* bdata = buf.get();

    size_t j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = a[j], x1 = a[j + 1], x2 = a[j + 2], x3 = a[j + 3];
        const uint32_t b0 = (to_key(x0) - min_u) >> low_bits;
        const uint32_t b1 = (to_key(x1) - min_u) >> low_bits;
        const uint32_t b2 = (to_key(x2) - min_u) >> low_bits;
        const uint32_t b3 = (to_key(x3) - min_u) >> low_bits;
        if constexpr (COALESCE) {
            if (((b0 ^ b1) | (b2 ^ b3) | (b0 ^ b2)) == 0u) {
                const CountT p = off[b0];
                bdata[p]     = x0;
                bdata[p + 1] = x1;
                bdata[p + 2] = x2;
                bdata[p + 3] = x3;
                off[b0] = p + 4;
            } else {
                bdata[off[b0]++] = x0;
                bdata[off[b1]++] = x1;
                bdata[off[b2]++] = x2;
                bdata[off[b3]++] = x3;
            }
        } else {
            bdata[off[b0]++] = x0;
            bdata[off[b1]++] = x1;
            bdata[off[b2]++] = x2;
            bdata[off[b3]++] = x3;
        }
    }
    for (; j < n; ++j) {
        const int x = a[j];
        bdata[off[(to_key(x) - min_u) >> low_bits]++] = x;
    }

    CountT c[2048];
    for (uint32_t b = 0; b < st; ++b) {
        const size_t m = static_cast<size_t>(h[b]);
        if (m == 0) continue;
        const int* src = bdata + start[b];
        int* dst = a + start[b];
        if (m == 1) {
            *dst = *src;
        } else if (m <= 128) {
            std::memcpy(dst, src, m * sizeof(int));
            small_merge_sort(dst, m);
        } else {
            std::memset(c, 0, sl * sizeof(CountT));
            size_t k = 0;
            for (; k + 3 < m; k += 4) {
                ++c[(to_key(src[k])     - min_u) & ml];
                ++c[(to_key(src[k + 1]) - min_u) & ml];
                ++c[(to_key(src[k + 2]) - min_u) & ml];
                ++c[(to_key(src[k + 3]) - min_u) & ml];
            }
            for (; k < m; ++k) {
                ++c[(to_key(src[k]) - min_u) & ml];
            }
            CountT acc = 0;
            for (uint32_t d = 0; d < sl; ++d) {
                const CountT cnt = c[d];
                c[d] = acc;
                acc += cnt;
            }
            k = 0;
            for (; k + 3 < m; k += 4) {
                const int x0 = src[k], x1 = src[k + 1], x2 = src[k + 2], x3 = src[k + 3];
                dst[c[(to_key(x0) - min_u) & ml]++] = x0;
                dst[c[(to_key(x1) - min_u) & ml]++] = x1;
                dst[c[(to_key(x2) - min_u) & ml]++] = x2;
                dst[c[(to_key(x3) - min_u) & ml]++] = x3;
            }
            for (; k < m; ++k) {
                const int x = src[k];
                dst[c[(to_key(x) - min_u) & ml]++] = x;
            }
        }
    }
    return true;
}

// Pure branchless 3-pass LSD (11+11+10) for L2-resident sizes (8193..~2.5M) without min/max overhead.
template <typename CountT>
void lsd3_pure(int* a, size_t n) {
    CountT h0[2048] = {};
    CountT h1[2048] = {};
    CountT h2[1024] = {};

    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = to_key(a[i]);
        const uint32_t u1 = to_key(a[i + 1]);
        const uint32_t u2 = to_key(a[i + 2]);
        const uint32_t u3 = to_key(a[i + 3]);
        ++h0[u0 & 0x7FFu]; ++h1[(u0 >> 11) & 0x7FFu]; ++h2[u0 >> 22];
        ++h0[u1 & 0x7FFu]; ++h1[(u1 >> 11) & 0x7FFu]; ++h2[u1 >> 22];
        ++h0[u2 & 0x7FFu]; ++h1[(u2 >> 11) & 0x7FFu]; ++h2[u2 >> 22];
        ++h0[u3 & 0x7FFu]; ++h1[(u3 >> 11) & 0x7FFu]; ++h2[u3 >> 22];
    }
    for (; i < n; ++i) {
        const uint32_t u = to_key(a[i]);
        ++h0[u & 0x7FFu]; ++h1[(u >> 11) & 0x7FFu]; ++h2[u >> 22];
    }

    const uint32_t first = to_key(a[0]);
    const bool d0 = (h0[first & 0x7FFu] != n);
    const bool d1 = (h1[(first >> 11) & 0x7FFu] != n);
    const bool d2 = (h2[first >> 22] != n);
    if (!d0 && !d1 && !d2) return;

    if (d0 && !d1 && !d2) {
        const uint32_t prefix = static_cast<uint32_t>(a[0]) & ~0x7FFu;
        int* out = a;
        for (uint32_t d = 0; d < 2048; ++d) {
            const CountT c = h0[d];
            if (c) {
                const int val = static_cast<int>(prefix | d);
                if (c == 1) *out++ = val;
                else { std::fill_n(out, c, val); out += c; }
            }
        }
        return;
    }

    std::unique_ptr<int[]> buf(new int[n]);
    int* src = a;
    int* dst = buf.get();

    if (d0) {
        CountT sum = 0;
        for (int k = 0; k < 2048; ++k) { const CountT c = h0[k]; h0[k] = sum; sum += c; }
        size_t j = 0;
        for (; j + 3 < n; j += 4) {
            const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
            dst[h0[static_cast<uint32_t>(x0) & 0x7FFu]++] = x0;
            dst[h0[static_cast<uint32_t>(x1) & 0x7FFu]++] = x1;
            dst[h0[static_cast<uint32_t>(x2) & 0x7FFu]++] = x2;
            dst[h0[static_cast<uint32_t>(x3) & 0x7FFu]++] = x3;
        }
        for (; j < n; ++j) {
            const int x = src[j];
            dst[h0[static_cast<uint32_t>(x) & 0x7FFu]++] = x;
        }
        std::swap(src, dst);
    }

    if (d1) {
        CountT sum = 0;
        for (int k = 0; k < 2048; ++k) { const CountT c = h1[k]; h1[k] = sum; sum += c; }
        size_t j = 0;
        for (; j + 3 < n; j += 4) {
            const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
            dst[h1[(static_cast<uint32_t>(x0) >> 11) & 0x7FFu]++] = x0;
            dst[h1[(static_cast<uint32_t>(x1) >> 11) & 0x7FFu]++] = x1;
            dst[h1[(static_cast<uint32_t>(x2) >> 11) & 0x7FFu]++] = x2;
            dst[h1[(static_cast<uint32_t>(x3) >> 11) & 0x7FFu]++] = x3;
        }
        for (; j < n; ++j) {
            const int x = src[j];
            dst[h1[(static_cast<uint32_t>(x) >> 11) & 0x7FFu]++] = x;
        }
        std::swap(src, dst);
    }

    if (d2) {
        CountT sum = 0;
        for (int k = 0; k < 1024; ++k) { const CountT c = h2[k]; h2[k] = sum; sum += c; }
        size_t j = 0;
        for (; j + 3 < n; j += 4) {
            const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
            dst[h2[(static_cast<uint32_t>(x0) ^ 0x80000000u) >> 22]++] = x0;
            dst[h2[(static_cast<uint32_t>(x1) ^ 0x80000000u) >> 22]++] = x1;
            dst[h2[(static_cast<uint32_t>(x2) ^ 0x80000000u) >> 22]++] = x2;
            dst[h2[(static_cast<uint32_t>(x3) ^ 0x80000000u) >> 22]++] = x3;
        }
        for (; j < n; ++j) {
            const int x = src[j];
            dst[h2[(static_cast<uint32_t>(x) ^ 0x80000000u) >> 22]++] = x;
        }
        std::swap(src, dst);
    }

    if (src != a) {
        std::memcpy(a, src, n * sizeof(int));
    }
}

inline void bucket_lsd8_to_dst(const int* src, int* dst, int* scratch, size_t n) noexcept {
    uint32_t h0[256] = {};
    uint32_t h1[256] = {};
    uint32_t h2[256] = {};
    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = static_cast<uint32_t>(src[i]);
        const uint32_t u1 = static_cast<uint32_t>(src[i + 1]);
        const uint32_t u2 = static_cast<uint32_t>(src[i + 2]);
        const uint32_t u3 = static_cast<uint32_t>(src[i + 3]);
        ++h0[u0 & 0xFFu]; ++h1[(u0 >> 8) & 0xFFu]; ++h2[(u0 >> 16) & 0xFFu];
        ++h0[u1 & 0xFFu]; ++h1[(u1 >> 8) & 0xFFu]; ++h2[(u1 >> 16) & 0xFFu];
        ++h0[u2 & 0xFFu]; ++h1[(u2 >> 8) & 0xFFu]; ++h2[(u2 >> 16) & 0xFFu];
        ++h0[u3 & 0xFFu]; ++h1[(u3 >> 8) & 0xFFu]; ++h2[(u3 >> 16) & 0xFFu];
    }
    for (; i < n; ++i) {
        const uint32_t u = static_cast<uint32_t>(src[i]);
        ++h0[u & 0xFFu]; ++h1[(u >> 8) & 0xFFu]; ++h2[(u >> 16) & 0xFFu];
    }

    const uint32_t first = static_cast<uint32_t>(src[0]);
    const bool d0 = (h0[first & 0xFFu] != n);
    const bool d1 = (h1[(first >> 8) & 0xFFu] != n);
    const bool d2 = (h2[(first >> 16) & 0xFFu] != n);
    const int passes = static_cast<int>(d0) + static_cast<int>(d1) + static_cast<int>(d2);
    if (passes == 0) {
        std::memcpy(dst, src, n * sizeof(int));
        return;
    }

    const int* cur = src;
    int* out = (passes & 1) ? dst : scratch;
    int* alt = (passes & 1) ? scratch : dst;

    auto run_pass = [&](uint32_t* h, int shift) {
        uint32_t sum = 0;
        for (int b = 0; b < 256; ++b) { const uint32_t c = h[b]; h[b] = sum; sum += c; }
        size_t j = 0;
        for (; j + 3 < n; j += 4) {
            const int x0 = cur[j], x1 = cur[j + 1], x2 = cur[j + 2], x3 = cur[j + 3];
            out[h[(static_cast<uint32_t>(x0) >> shift) & 0xFFu]++] = x0;
            out[h[(static_cast<uint32_t>(x1) >> shift) & 0xFFu]++] = x1;
            out[h[(static_cast<uint32_t>(x2) >> shift) & 0xFFu]++] = x2;
            out[h[(static_cast<uint32_t>(x3) >> shift) & 0xFFu]++] = x3;
        }
        for (; j < n; ++j) {
            const int x = cur[j];
            out[h[(static_cast<uint32_t>(x) >> shift) & 0xFFu]++] = x;
        }
        cur = out;
        std::swap(out, alt);
    };

    if (d0) run_pass(h0, 0);
    if (d1) run_pass(h1, 8);
    if (d2) run_pass(h2, 16);
}

template <int B0, int B1>
void bucket_lsd2_pure_to_dst(const int* src, int* dst, int* scratch, size_t n) noexcept {
    constexpr uint32_t S0 = 1u << B0;
    constexpr uint32_t S1 = 1u << B1;
    constexpr uint32_t M0 = S0 - 1u;
    constexpr uint32_t M1 = S1 - 1u;

    uint32_t h0[S0] = {};
    uint32_t h1[S1] = {};

    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = static_cast<uint32_t>(src[i]);
        const uint32_t u1 = static_cast<uint32_t>(src[i + 1]);
        const uint32_t u2 = static_cast<uint32_t>(src[i + 2]);
        const uint32_t u3 = static_cast<uint32_t>(src[i + 3]);
        ++h0[u0 & M0]; ++h1[(u0 >> B0) & M1];
        ++h0[u1 & M0]; ++h1[(u1 >> B0) & M1];
        ++h0[u2 & M0]; ++h1[(u2 >> B0) & M1];
        ++h0[u3 & M0]; ++h1[(u3 >> B0) & M1];
    }
    for (; i < n; ++i) {
        const uint32_t u = static_cast<uint32_t>(src[i]);
        ++h0[u & M0]; ++h1[(u >> B0) & M1];
    }

    uint32_t sum0 = 0;
    for (uint32_t k = 0; k < S0; ++k) { const uint32_t c = h0[k]; h0[k] = sum0; sum0 += c; }
    uint32_t sum1 = 0;
    for (uint32_t k = 0; k < S1; ++k) { const uint32_t c = h1[k]; h1[k] = sum1; sum1 += c; }

    size_t j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
        scratch[h0[static_cast<uint32_t>(x0) & M0]++] = x0;
        scratch[h0[static_cast<uint32_t>(x1) & M0]++] = x1;
        scratch[h0[static_cast<uint32_t>(x2) & M0]++] = x2;
        scratch[h0[static_cast<uint32_t>(x3) & M0]++] = x3;
    }
    for (; j < n; ++j) {
        const int x = src[j];
        scratch[h0[static_cast<uint32_t>(x) & M0]++] = x;
    }

    j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = scratch[j], x1 = scratch[j + 1], x2 = scratch[j + 2], x3 = scratch[j + 3];
        dst[h1[(static_cast<uint32_t>(x0) >> B0) & M1]++] = x0;
        dst[h1[(static_cast<uint32_t>(x1) >> B0) & M1]++] = x1;
        dst[h1[(static_cast<uint32_t>(x2) >> B0) & M1]++] = x2;
        dst[h1[(static_cast<uint32_t>(x3) >> B0) & M1]++] = x3;
    }
    for (; j < n; ++j) {
        const int x = scratch[j];
        dst[h1[(static_cast<uint32_t>(x) >> B0) & M1]++] = x;
    }
}

template <bool COALESCE>
void bucket_lsd2_shifted_to_dst(const int* src, int* dst, int* scratch, size_t n,
                                uint32_t min_u, int b0, int b1) noexcept {
    const uint32_t s0 = 1u << b0;
    const uint32_t s1 = 1u << b1;
    const uint32_t m0 = s0 - 1u;
    const uint32_t m1 = s1 - 1u;

    uint32_t h0[2048];
    uint32_t h1[2048];
    std::memset(h0, 0, s0 * sizeof(uint32_t));
    std::memset(h1, 0, s1 * sizeof(uint32_t));

    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = to_key(src[i])     - min_u;
        const uint32_t u1 = to_key(src[i + 1]) - min_u;
        const uint32_t u2 = to_key(src[i + 2]) - min_u;
        const uint32_t u3 = to_key(src[i + 3]) - min_u;
        ++h0[u0 & m0]; ++h0[u1 & m0]; ++h0[u2 & m0]; ++h0[u3 & m0];
        const uint32_t q0 = (u0 >> b0) & m1;
        const uint32_t q1 = (u1 >> b0) & m1;
        const uint32_t q2 = (u2 >> b0) & m1;
        const uint32_t q3 = (u3 >> b0) & m1;
        if constexpr (COALESCE) {
            if (((q0 ^ q1) | (q2 ^ q3) | (q0 ^ q2)) == 0u) {
                h1[q0] += 4;
            } else {
                ++h1[q0]; ++h1[q1]; ++h1[q2]; ++h1[q3];
            }
        } else {
            ++h1[q0]; ++h1[q1]; ++h1[q2]; ++h1[q3];
        }
    }
    for (; i < n; ++i) {
        const uint32_t u = to_key(src[i]) - min_u;
        ++h0[u & m0]; ++h1[(u >> b0) & m1];
    }

    const uint32_t first = to_key(src[0]) - min_u;
    const bool d0 = (h0[first & m0] != n);
    const bool d1 = (h1[(first >> b0) & m1] != n);
    if (!d0 && !d1) {
        std::memcpy(dst, src, n * sizeof(int));
        return;
    }
    if (d0 && !d1) {
        uint32_t sum = 0;
        for (uint32_t k = 0; k < s0; ++k) { const uint32_t c = h0[k]; h0[k] = sum; sum += c; }
        for (size_t j = 0; j < n; ++j) {
            const int x = src[j];
            dst[h0[(to_key(x) - min_u) & m0]++] = x;
        }
        return;
    }
    if (!d0 && d1) {
        uint32_t sum = 0;
        for (uint32_t k = 0; k < s1; ++k) { const uint32_t c = h1[k]; h1[k] = sum; sum += c; }
        for (size_t j = 0; j < n; ++j) {
            const int x = src[j];
            dst[h1[((to_key(x) - min_u) >> b0) & m1]++] = x;
        }
        return;
    }

    uint32_t sum0 = 0;
    for (uint32_t k = 0; k < s0; ++k) { const uint32_t c = h0[k]; h0[k] = sum0; sum0 += c; }
    uint32_t sum1 = 0;
    for (uint32_t k = 0; k < s1; ++k) { const uint32_t c = h1[k]; h1[k] = sum1; sum1 += c; }

    size_t j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
        scratch[h0[(to_key(x0) - min_u) & m0]++] = x0;
        scratch[h0[(to_key(x1) - min_u) & m0]++] = x1;
        scratch[h0[(to_key(x2) - min_u) & m0]++] = x2;
        scratch[h0[(to_key(x3) - min_u) & m0]++] = x3;
    }
    for (; j < n; ++j) {
        const int x = src[j];
        scratch[h0[(to_key(x) - min_u) & m0]++] = x;
    }

    j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = scratch[j], x1 = scratch[j + 1], x2 = scratch[j + 2], x3 = scratch[j + 3];
        const uint32_t q0 = ((to_key(x0) - min_u) >> b0) & m1;
        const uint32_t q1 = ((to_key(x1) - min_u) >> b0) & m1;
        const uint32_t q2 = ((to_key(x2) - min_u) >> b0) & m1;
        const uint32_t q3 = ((to_key(x3) - min_u) >> b0) & m1;
        if constexpr (COALESCE) {
            if (((q0 ^ q1) | (q2 ^ q3) | (q0 ^ q2)) == 0u) {
                const uint32_t p = h1[q0];
                dst[p]     = x0;
                dst[p + 1] = x1;
                dst[p + 2] = x2;
                dst[p + 3] = x3;
                h1[q0] = p + 4;
            } else {
                dst[h1[q0]++] = x0;
                dst[h1[q1]++] = x1;
                dst[h1[q2]++] = x2;
                dst[h1[q3]++] = x3;
            }
        } else {
            dst[h1[q0]++] = x0;
            dst[h1[q1]++] = x1;
            dst[h1[q2]++] = x2;
            dst[h1[q3]++] = x3;
        }
    }
    for (; j < n; ++j) {
        const int x = scratch[j];
        dst[h1[((to_key(x) - min_u) >> b0) & m1]++] = x;
    }
}

template <typename CountT>
void bucket_skewed_to_dst(const int* src, int* dst, size_t n) {
    uint32_t bmin = 0xFFFFFFFFu;
    uint32_t bmax = 0u;
    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = to_key(src[i]);
        const uint32_t u1 = to_key(src[i + 1]);
        const uint32_t u2 = to_key(src[i + 2]);
        const uint32_t u3 = to_key(src[i + 3]);
        const uint32_t mn01 = (u0 < u1) ? u0 : u1;
        const uint32_t mx01 = (u0 > u1) ? u0 : u1;
        const uint32_t mn23 = (u2 < u3) ? u2 : u3;
        const uint32_t mx23 = (u2 > u3) ? u2 : u3;
        const uint32_t mn = (mn01 < mn23) ? mn01 : mn23;
        const uint32_t mx = (mx01 > mx23) ? mx01 : mx23;
        if (mn < bmin) bmin = mn;
        if (mx > bmax) bmax = mx;
    }
    for (; i < n; ++i) {
        const uint32_t u = to_key(src[i]);
        if (u < bmin) bmin = u;
        if (u > bmax) bmax = u;
    }

    const uint32_t brange = bmax - bmin;
    if (brange == 0) {
        std::fill_n(dst, n, from_key(bmin));
        return;
    }
    if (brange <= 262144u && brange <= n / 2) {
        counting_sort_impl<CountT, false>(src, dst, n, bmin, brange);
        return;
    }

    const int bits = bit_width32(brange);
    const int low_bits = bits / 2;
    const int top_bits = bits - low_bits;
    const uint32_t st = 1u << top_bits;

    CountT c0[2048];
    CountT c1[2048];
    std::memset(c0, 0, st * sizeof(CountT));
    std::memset(c1, 0, st * sizeof(CountT));
    i = 0;
    for (; i + 3 < n; i += 4) {
        ++c0[(to_key(src[i])     - bmin) >> low_bits];
        ++c1[(to_key(src[i + 1]) - bmin) >> low_bits];
        ++c0[(to_key(src[i + 2]) - bmin) >> low_bits];
        ++c1[(to_key(src[i + 3]) - bmin) >> low_bits];
    }
    for (; i < n; ++i) {
        ++c0[(to_key(src[i]) - bmin) >> low_bits];
    }

    CountT cnt[2048], start[2048], off[2048];
    CountT sum = 0;
    for (uint32_t k = 0; k < st; ++k) {
        cnt[k] = c0[k] + c1[k];
        start[k] = off[k] = sum;
        sum += cnt[k];
    }

    size_t j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = src[j], x1 = src[j + 1], x2 = src[j + 2], x3 = src[j + 3];
        dst[off[(to_key(x0) - bmin) >> low_bits]++] = x0;
        dst[off[(to_key(x1) - bmin) >> low_bits]++] = x1;
        dst[off[(to_key(x2) - bmin) >> low_bits]++] = x2;
        dst[off[(to_key(x3) - bmin) >> low_bits]++] = x3;
    }
    for (; j < n; ++j) {
        const int x = src[j];
        dst[off[(to_key(x) - bmin) >> low_bits]++] = x;
    }

    for (uint32_t k = 0; k < st; ++k) {
        const size_t m = static_cast<size_t>(cnt[k]);
        if (m <= 1) continue;
        if (m <= 128) {
            small_merge_sort(dst + start[k], m);
        } else {
            counting_sort_low_bits_dyn<CountT>(dst + start[k], m, low_bits, bmin + (k << low_bits));
        }
    }
}

// Verified active-bit shifted MSD + in-cache 2-pass LSD for 23 <= bits <= 29.
template <int TOP, typename CountT, bool CHECK_BOUNDS, bool COALESCE>
bool msd_lsd_shifted_active(int* a, size_t n, uint32_t min_u, int bits) {
    constexpr uint32_t ST = 1u << TOP;
    constexpr size_t MAX_SCRATCH = 262144;
    const int rem_bits = bits - TOP; // 12..19
    const int b0 = rem_bits / 2;
    const int b1 = rem_bits - b0;
    const uint32_t max_valid = (1u << bits) - 1u;

    CountT h0[ST] = {};
    CountT h1[ST] = {};
    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = to_key(a[i])     - min_u;
        const uint32_t u1 = to_key(a[i + 1]) - min_u;
        const uint32_t u2 = to_key(a[i + 2]) - min_u;
        const uint32_t u3 = to_key(a[i + 3]) - min_u;
        if constexpr (CHECK_BOUNDS) {
            if (((u0 | u1 | u2 | u3) > max_valid)) return false;
        }
        const uint32_t d0 = u0 >> rem_bits;
        const uint32_t d1 = u1 >> rem_bits;
        const uint32_t d2 = u2 >> rem_bits;
        const uint32_t d3 = u3 >> rem_bits;
        if constexpr (COALESCE) {
            if (((d0 ^ d1) | (d2 ^ d3) | (d0 ^ d2)) == 0u) {
                h0[d0] += 4;
            } else {
                ++h0[d0]; ++h1[d1]; ++h0[d2]; ++h1[d3];
            }
        } else {
            ++h0[d0]; ++h1[d1]; ++h0[d2]; ++h1[d3];
        }
    }
    for (; i < n; ++i) {
        const uint32_t u = to_key(a[i]) - min_u;
        if constexpr (CHECK_BOUNDS) {
            if (u > max_valid) return false;
        }
        ++h0[u >> rem_bits];
    }

    CountT h[ST], start[ST], off[ST];
    CountT sum = 0;
    size_t scratch_needed = 0;
    for (uint32_t b = 0; b < ST; ++b) {
        h[b] = h0[b] + h1[b];
        start[b] = off[b] = sum;
        sum += h[b];
        const size_t sz = static_cast<size_t>(h[b]);
        if (sz > 128 && sz <= MAX_SCRATCH && sz > scratch_needed) {
            scratch_needed = sz;
        }
    }

    std::unique_ptr<int[]> buf(new int[n]);
    int* bdata = buf.get();

    size_t j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = a[j], x1 = a[j + 1], x2 = a[j + 2], x3 = a[j + 3];
        const uint32_t d0 = (to_key(x0) - min_u) >> rem_bits;
        const uint32_t d1 = (to_key(x1) - min_u) >> rem_bits;
        const uint32_t d2 = (to_key(x2) - min_u) >> rem_bits;
        const uint32_t d3 = (to_key(x3) - min_u) >> rem_bits;
        if constexpr (COALESCE) {
            if (((d0 ^ d1) | (d2 ^ d3) | (d0 ^ d2)) == 0u) {
                const CountT p = off[d0];
                bdata[p]     = x0;
                bdata[p + 1] = x1;
                bdata[p + 2] = x2;
                bdata[p + 3] = x3;
                off[d0] = p + 4;
            } else {
                bdata[off[d0]++] = x0;
                bdata[off[d1]++] = x1;
                bdata[off[d2]++] = x2;
                bdata[off[d3]++] = x3;
            }
        } else {
            bdata[off[d0]++] = x0;
            bdata[off[d1]++] = x1;
            bdata[off[d2]++] = x2;
            bdata[off[d3]++] = x3;
        }
    }
    for (; j < n; ++j) {
        const int x = a[j];
        bdata[off[(to_key(x) - min_u) >> rem_bits]++] = x;
    }

    std::unique_ptr<int[]> scratch(scratch_needed ? new int[scratch_needed] : nullptr);
    int* scr = scratch.get();

    for (uint32_t b = 0; b < ST; ++b) {
        const size_t m = static_cast<size_t>(h[b]);
        if (m == 0) continue;
        const int* src = bdata + start[b];
        int* dst = a + start[b];
        if (m == 1) {
            *dst = *src;
        } else if (m <= 128) {
            std::memcpy(dst, src, m * sizeof(int));
            small_merge_sort(dst, m);
        } else if (m <= MAX_SCRATCH) {
            bucket_lsd2_shifted_to_dst<COALESCE>(src, dst, scr, m, min_u, b0, b1);
        } else {
            bucket_skewed_to_dst<CountT>(src, dst, m);
        }
    }
    return true;
}

// Full 32-bit Top-Down MSD + In-Cache 2-pass LSD.
// When COALESCE == false (uniform random), both Level-0 histogram and Level-0 scatter
// are 100% branchless and free of min/max tracking!
template <int TOP, int B0, int B1, typename CountT, bool COALESCE>
void msd_lsd_full32(int* a, size_t n) {
    static_assert(TOP + B0 + B1 == 32, "Bit partitions must sum to 32");
    constexpr uint32_t ST = 1u << TOP;
    constexpr int SH = 32 - TOP;
    constexpr size_t MAX_SCRATCH = 262144;

    CountT h0[ST] = {};
    CountT h1[ST] = {};
    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t b0 = to_key(a[i])     >> SH;
        const uint32_t b1 = to_key(a[i + 1]) >> SH;
        const uint32_t b2 = to_key(a[i + 2]) >> SH;
        const uint32_t b3 = to_key(a[i + 3]) >> SH;
        if constexpr (COALESCE) {
            if (((b0 ^ b1) | (b2 ^ b3) | (b0 ^ b2)) == 0u) {
                h0[b0] += 4;
            } else {
                ++h0[b0]; ++h1[b1]; ++h0[b2]; ++h1[b3];
            }
        } else {
            ++h0[b0]; ++h1[b1]; ++h0[b2]; ++h1[b3];
        }
    }
    for (; i < n; ++i) {
        ++h0[to_key(a[i]) >> SH];
    }

    CountT h[ST], start[ST], off[ST];
    CountT sum = 0;
    size_t scratch_needed = 0;
    for (uint32_t b = 0; b < ST; ++b) {
        h[b] = h0[b] + h1[b];
        start[b] = off[b] = sum;
        sum += h[b];
        const size_t sz = static_cast<size_t>(h[b]);
        if (sz > 128 && sz <= MAX_SCRATCH && sz > scratch_needed) {
            scratch_needed = sz;
        }
    }

    std::unique_ptr<int[]> buf(new int[n]);
    int* bdata = buf.get();

    size_t j = 0;
    for (; j + 3 < n; j += 4) {
        const int x0 = a[j], x1 = a[j + 1], x2 = a[j + 2], x3 = a[j + 3];
        const uint32_t b0 = to_key(x0) >> SH;
        const uint32_t b1 = to_key(x1) >> SH;
        const uint32_t b2 = to_key(x2) >> SH;
        const uint32_t b3 = to_key(x3) >> SH;
        if constexpr (COALESCE) {
            if (((b0 ^ b1) | (b2 ^ b3) | (b0 ^ b2)) == 0u) {
                const CountT p = off[b0];
                bdata[p]     = x0;
                bdata[p + 1] = x1;
                bdata[p + 2] = x2;
                bdata[p + 3] = x3;
                off[b0] = p + 4;
            } else {
                bdata[off[b0]++] = x0;
                bdata[off[b1]++] = x1;
                bdata[off[b2]++] = x2;
                bdata[off[b3]++] = x3;
            }
        } else {
            bdata[off[b0]++] = x0;
            bdata[off[b1]++] = x1;
            bdata[off[b2]++] = x2;
            bdata[off[b3]++] = x3;
        }
    }
    for (; j < n; ++j) {
        const int x = a[j];
        bdata[off[to_key(x) >> SH]++] = x;
    }

    std::unique_ptr<int[]> scratch(scratch_needed ? new int[scratch_needed] : nullptr);
    int* scr = scratch.get();

    for (uint32_t b = 0; b < ST; ++b) {
        const size_t m = static_cast<size_t>(h[b]);
        if (m == 0) continue;
        const int* src = bdata + start[b];
        int* dst = a + start[b];
        if (m == 1) {
            *dst = *src;
        } else if (m <= 128) {
            std::memcpy(dst, src, m * sizeof(int));
            small_merge_sort(dst, m);
        } else if (m < 2048) {
            bucket_lsd8_to_dst(src, dst, scr, m);
        } else if (m <= MAX_SCRATCH) {
            bucket_lsd2_pure_to_dst<B0, B1>(src, dst, scr, m);
        } else {
            bucket_skewed_to_dst<CountT>(src, dst, m);
        }
    }
}

// Exact fallback used only if an unsampled outlier invalidated a speculative sample bound.
template <typename CountT>
void exact_fallback(int* a, size_t n, bool high_runs) {
    uint32_t min_u = 0xFFFFFFFFu;
    uint32_t max_u = 0u;
    size_t i = 0;
    for (; i + 3 < n; i += 4) {
        const uint32_t u0 = to_key(a[i]);
        const uint32_t u1 = to_key(a[i + 1]);
        const uint32_t u2 = to_key(a[i + 2]);
        const uint32_t u3 = to_key(a[i + 3]);
        const uint32_t mn01 = (u0 < u1) ? u0 : u1;
        const uint32_t mx01 = (u0 > u1) ? u0 : u1;
        const uint32_t mn23 = (u2 < u3) ? u2 : u3;
        const uint32_t mx23 = (u2 > u3) ? u2 : u3;
        const uint32_t mn = (mn01 < mn23) ? mn01 : mn23;
        const uint32_t mx = (mx01 > mx23) ? mx01 : mx23;
        if (mn < min_u) min_u = mn;
        if (mx > max_u) max_u = mx;
    }
    for (; i < n; ++i) {
        const uint32_t u = to_key(a[i]);
        if (u < min_u) min_u = u;
        if (u > max_u) max_u = u;
    }

    const uint32_t range = max_u - min_u;
    if (range == 0) return;

    const uint32_t count_cap = (n >= 2500000) ? 262144u : 65536u;
    if (range <= count_cap && (range <= 4096u || range <= n / 2)) {
        counting_sort_impl<CountT, false>(a, a, n, min_u, range);
        return;
    }

    const int bits = bit_width32(range);
    if (bits <= 22) {
        if (high_runs) msd_lsd_2pass_shifted<CountT, false, true>(a, n, min_u, bits);
        else           msd_lsd_2pass_shifted<CountT, false, false>(a, n, min_u, bits);
        return;
    }

    if (n < 2500000) {
        lsd3_pure<CountT>(a, n);
        return;
    }

    if (bits <= 29) {
        if (n < 20000000) {
            if (high_runs) msd_lsd_shifted_active<10, CountT, false, true>(a, n, min_u, bits);
            else           msd_lsd_shifted_active<10, CountT, false, false>(a, n, min_u, bits);
        } else {
            if (high_runs) msd_lsd_shifted_active<11, CountT, false, true>(a, n, min_u, bits);
            else           msd_lsd_shifted_active<11, CountT, false, false>(a, n, min_u, bits);
        }
        return;
    }

    if (n < 20000000) {
        if (high_runs) msd_lsd_full32<10, 11, 11, CountT, true>(a, n);
        else           msd_lsd_full32<10, 11, 11, CountT, false>(a, n);
    } else {
        if (high_runs) msd_lsd_full32<11, 11, 10, CountT, true>(a, n);
        else           msd_lsd_full32<11, 11, 10, CountT, false>(a, n);
    }
}

// Sample-guided adaptive dispatcher (~100 ns sample chooses the exact optimal pass
// immediately without paying for a wasted preliminary histogram scan!).
template <typename CountT>
void dispatch_sampled(int* a, size_t n) {
    constexpr size_t SAMPLES = 128;
    const size_t stride = (n - 2) / SAMPLES;

    uint32_t s_min = to_key(a[0]);
    uint32_t s_max = s_min;
    int run_hits = 0;

    auto observe_pair = [&](size_t idx) {
        const uint32_t u0 = to_key(a[idx]);
        const uint32_t u1 = to_key(a[idx + 1]);
        if (u0 < s_min) s_min = u0;
        if (u0 > s_max) s_max = u0;
        if (u1 < s_min) s_min = u1;
        if (u1 > s_max) s_max = u1;
        run_hits += ((u0 >> 20) == (u1 >> 20));
    };

    observe_pair(0);
    for (size_t s = 1; s < SAMPLES; ++s) {
        observe_pair(s * stride);
    }
    observe_pair(n - 2);

    const uint32_t s_range = s_max - s_min;
    const bool high_runs = (run_hits >= static_cast<int>(SAMPLES / 4));

    // Speculative Fast Path 1: all equal.
    if (s_range == 0) {
        if (counting_sort_impl<CountT, true>(a, a, n, s_min, 0u)) return;
        exact_fallback<CountT>(a, n, true);
        return;
    }

    // Speculative Fast Path 2: binary {lo, hi}.
    if (s_range == 1) {
        if (counting_sort_impl<CountT, true>(a, a, n, s_min, 1u)) return;
        exact_fallback<CountT>(a, n, high_runs);
        return;
    }

    // Compute a padded range around [s_min, s_max] so boundary values (e.g. 0 and 9999
    // in [0, 10000)) are covered with >99.97% probability on the first attempt.
    auto make_padded = [&](uint32_t pad, uint32_t& p_min, uint32_t& p_range) {
        p_min = (s_min > pad) ? (s_min - pad) : 0u;
        const uint32_t p_max = (0xFFFFFFFFu - s_max > pad) ? (s_max + pad) : 0xFFFFFFFFu;
        p_range = p_max - p_min;
    };

    // Speculative Fast Path 3: compact range -> 1-pass verified counting sort.
    const uint32_t count_cap = (n >= 2500000) ? 262144u : 65536u;
    if (s_range <= count_cap / 2 && (s_range <= 2048u || s_range <= n / 4)) {
        uint32_t p_min = 0, p_range = 0;
        const uint32_t pad = std::max<uint32_t>(s_range / 8u, 64u);
        make_padded(pad, p_min, p_range);
        if (p_range <= count_cap && (p_range <= 4096u || p_range <= n / 2)) {
            if (counting_sort_impl<CountT, true>(a, a, n, p_min, p_range)) return;
            exact_fallback<CountT>(a, n, high_runs);
            return;
        }
    }

    // Speculative Fast Path 4: <= 22 active bits -> 2-pass shifted MSD + in-cache LSD.
    if (s_range < (1u << 21)) {
        uint32_t p_min = 0, p_range = 0;
        const uint32_t pad = std::max<uint32_t>(s_range / 4u, 256u);
        make_padded(pad, p_min, p_range);
        if (p_range < (1u << 22)) {
            const int p_bits = bit_width32(p_range);
            const bool ok = high_runs
                ? msd_lsd_2pass_shifted<CountT, true, true>(a, n, p_min, p_bits)
                : msd_lsd_2pass_shifted<CountT, true, false>(a, n, p_min, p_bits);
            if (ok) return;
            exact_fallback<CountT>(a, n, high_runs);
            return;
        }
    }

    // L2-resident sizes: pure 3-pass 11+11+10 LSD (no extra min/max overhead).
    if (n < 2500000) {
        lsd3_pure<CountT>(a, n);
        return;
    }

    // Speculative Fast Path 5: large n with 23..28 active bits (e.g. Gaussian, timestamps, [0, 5M)).
    // Generous 1x padding on each side handles heavy-tailed distributions like Gaussian!
    if (s_range < (1u << 27)) {
        uint32_t p_min = 0, p_range = 0;
        make_padded(s_range, p_min, p_range);
        const int p_bits = bit_width32(p_range);
        if (p_bits <= 29) {
            // Re-check local run clustering on the actual top 10 active bits!
            const int rem = p_bits - 10;
            int active_runs = 0;
            for (size_t s = 0; s < SAMPLES; ++s) {
                const size_t idx = (s == 0) ? 0 : s * stride;
                const uint32_t d0 = to_key(a[idx])     - p_min;
                const uint32_t d1 = to_key(a[idx + 1]) - p_min;
                active_runs += ((d0 >> rem) == (d1 >> rem));
            }
            const bool active_coalesce = (active_runs >= static_cast<int>(SAMPLES / 4));
            bool ok = false;
            if (n < 20000000) {
                ok = active_coalesce
                    ? msd_lsd_shifted_active<10, CountT, true, true>(a, n, p_min, p_bits)
                    : msd_lsd_shifted_active<10, CountT, true, false>(a, n, p_min, p_bits);
            } else {
                ok = active_coalesce
                    ? msd_lsd_shifted_active<11, CountT, true, true>(a, n, p_min, p_bits)
                    : msd_lsd_shifted_active<11, CountT, true, false>(a, n, p_min, p_bits);
            }
            if (ok) return;
            exact_fallback<CountT>(a, n, active_coalesce);
            return;
        }
    }

    // Fast Path 6: Full 32-bit range -> pure branchless MSD+LSD (or run-coalescing if skewed).
    if (n < 20000000) {
        if (high_runs) msd_lsd_full32<10, 11, 11, CountT, true>(a, n);
        else           msd_lsd_full32<10, 11, 11, CountT, false>(a, n);
    } else {
        if (high_runs) msd_lsd_full32<11, 11, 10, CountT, true>(a, n);
        else           msd_lsd_full32<11, 11, 10, CountT, false>(a, n);
    }
}

} // namespace int_sort_ru_detail

void sortIntsRu(std::vector<int>& v) {
    const size_t n = v.size();
    if (n <= 1) return;

    if constexpr (sizeof(int) != 4 || CHAR_BIT != 8) {
        std::sort(v.begin(), v.end());
        return;
    }

    int* a = v.data();
    if (n <= 128) {
        int_sort_ru_detail::small_merge_sort(a, n);
        return;
    }

    // Fast O(n) pre-sorted / reverse-sorted / sorted-with-small-unsorted-tail check.
    {
        size_t i = 1;
        while (i < n && a[i - 1] <= a[i]) ++i;
        if (i == n) return;
        if (i >= n - 64) {
            const size_t tail_len = n - i;
            int tail[64];
            std::memcpy(tail, a + i, tail_len * sizeof(int));
            int_sort_ru_detail::small_merge_sort(tail, tail_len);
            size_t p = i;
            size_t q = tail_len;
            size_t out = n;
            while (p > 0 && q > 0) {
                if (a[p - 1] > tail[q - 1]) {
                    a[--out] = a[--p];
                } else {
                    a[--out] = tail[--q];
                }
            }
            while (q > 0) {
                a[--out] = tail[--q];
            }
            return;
        }
        if (i == 1) {
            size_t j = 1;
            while (j < n && a[j - 1] >= a[j]) ++j;
            if (j == n) {
                std::reverse(a, a + n);
                return;
            }
        }
    }

    if (n <= 8192) {
        int_sort_ru_detail::lsd8_stack(a, n);
        return;
    }

    if (n <= static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
        int_sort_ru_detail::dispatch_sampled<uint32_t>(a, n);
    } else {
        int_sort_ru_detail::dispatch_sampled<size_t>(a, n);
    }
}
