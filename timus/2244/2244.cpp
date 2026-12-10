#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

using namespace std;

namespace {

using i64 = long long;
using i128 = __int128_t;

struct FastInput {
    static constexpr size_t BUF_SIZE = 1 << 20;
    char buf[BUF_SIZE];
    size_t pos = 0;
    size_t len = 0;

    inline int nextChar() {
        if (pos >= len) {
            len = fread(buf, 1, BUF_SIZE, stdin);
            pos = 0;
            if (len == 0) return EOF;
        }
        return static_cast<unsigned char>(buf[pos++]);
    }

    bool readInt(i64& out) {
        int c = nextChar();
        while (c != EOF && c <= ' ') c = nextChar();
        if (c == EOF) return false;
        bool neg = false;
        if (c == '-') {
            neg = true;
            c = nextChar();
        }
        i64 val = 0;
        while (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            c = nextChar();
        }
        out = neg ? -val : val;
        return true;
    }

    bool readTokenChar(char& out) {
        int c = nextChar();
        while (c != EOF && c <= ' ') c = nextChar();
        if (c == EOF) return false;
        out = static_cast<char>(c);
        return true;
    }
};

struct Pt {
    i64 x = 0;
    i64 y = 0;
};

inline int halfPlane(const Pt& p) {
    return (p.y < 0 || (p.y == 0 && p.x < 0)) ? 1 : 0;
}

// Safe for |a|, |b| <= 2e9: |a.x*b.y - a.y*b.x| <= 8e18 < LLONG_MAX (9.22e18).
inline i64 cross64(const Pt& a, const Pt& b) {
    return a.x * b.y - a.y * b.x;
}

inline i128 cross128(const Pt& a, const Pt& b) {
    return static_cast<i128>(a.x) * b.y - static_cast<i128>(a.y) * b.x;
}

inline bool angleLess(const Pt& a, const Pt& b) {
    const int ha = halfPlane(a);
    const int hb = halfPlane(b);
    if (ha != hb) return ha < hb;
    return cross64(a, b) > 0;
}

inline bool sameRay(const Pt& a, const Pt& b) {
    return halfPlane(a) == halfPlane(b) && cross64(a, b) == 0;
}

struct Seg {
    Pt a;
    Pt b;
    Pt diff;       // b - a
    i128 abCross;  // cross(a, b) > 0
};

struct SweepEvent {
    Pt p;
    int segId;
    int type;  // +1 insert at a, -1 erase at b
};

struct SegCmp {
    const vector<Seg>* segs;
    const Pt* curRay;

    bool operator()(int i, int j) const {
        if (i == j) return false;
        const auto& si = (*segs)[i];
        const auto& sj = (*segs)[j];
        const i128 di = cross128(*curRay, si.diff);
        const i128 dj = cross128(*curRay, sj.diff);
        return si.abCross * dj < sj.abCross * di;
    }
};

struct Fenwick {
    int n = 0;
    vector<int> bit;

    explicit Fenwick(int size = 0) : n(size), bit(size + 1, 0) {}

    void add(int idx, int delta) {
        for (int i = idx + 1; i <= n; i += i & -i) {
            bit[i] += delta;
        }
    }

    int prefix(int idx) const {
        int s = 0;
        for (int i = idx + 1; i > 0; i -= i & -i) {
            s += bit[i];
        }
        return s;
    }

    // Inclusive sum on [l, r].
    int rangeSum(int l, int r) const {
        if (l > r) return 0;
        return prefix(r) - (l > 0 ? prefix(l - 1) : 0);
    }
};

struct QueryEvent {
    char type;  // 'T' or 'R'
    int idx;    // 0-based rune index for 'T'
    Pt p;
};

}  // namespace

int main() {
    static FastInput in;

    Pt viewDir;
    if (!in.readInt(viewDir.x) || !in.readInt(viewDir.y)) return 0;

    i64 n64 = 0;
    in.readInt(n64);
    const int n = static_cast<int>(n64);
    vector<Seg> segs(n);
    vector<SweepEvent> events;
    events.reserve(2 * n);

    for (int i = 0; i < n; ++i) {
        Pt a, b;
        in.readInt(a.x);
        in.readInt(a.y);
        in.readInt(b.x);
        in.readInt(b.y);
        i128 c = cross128(a, b);
        if (c < 0) {
            swap(a, b);
            c = -c;
        }
        segs[i] = {a, b, {b.x - a.x, b.y - a.y}, c};
        events.push_back({a, i, +1});
        events.push_back({b, i, -1});
    }

    i64 m64 = 0;
    in.readInt(m64);
    const int m = static_cast<int>(m64);
    vector<Pt> runes(m);
    for (int i = 0; i < m; ++i) {
        in.readInt(runes[i].x);
        in.readInt(runes[i].y);
    }

    i64 q64 = 0;
    in.readInt(q64);
    const int q = static_cast<int>(q64);
    vector<QueryEvent> queries(q);
    for (int i = 0; i < q; ++i) {
        in.readTokenChar(queries[i].type);
        if (queries[i].type == 'T') {
            i64 idx64 = 0;
            in.readInt(idx64);
            queries[i].idx = static_cast<int>(idx64 - 1);
            in.readInt(queries[i].p.x);
            in.readInt(queries[i].p.y);
        } else {
            queries[i].idx = -1;
            in.readInt(queries[i].p.x);
            in.readInt(queries[i].p.y);
        }
    }

    // Part 1: Radial sweep over segment endpoints to find the front-most segment per sector.
    sort(events.begin(), events.end(),
         [](const SweepEvent& u, const SweepEvent& v) { return angleLess(u.p, v.p); });

    Pt curRay{1, 0};
    SegCmp cmp{&segs, &curRay};
    set<int, SegCmp> active(cmp);
    vector<set<int, SegCmp>::iterator> iter(n);

    // Segments wrapping across angle 0 (positive x-axis) are active before event 0.
    for (int i = 0; i < n; ++i) {
        if (angleLess(segs[i].b, segs[i].a)) {
            iter[i] = active.insert(i).first;
        }
    }

    const int numSectors = 2 * n;
    vector<Pt> sectorRays(numSectors);
    vector<int> frontSeg(numSectors, -1);
    for (int k = 0; k < numSectors; ++k) {
        curRay = events[k].p;
        sectorRays[k] = curRay;
        const int id = events[k].segId;
        if (events[k].type == +1) {
            iter[id] = active.insert(id).first;
        } else {
            active.erase(iter[id]);
        }
        frontSeg[k] = active.empty() ? -1 : *active.begin();
    }

    auto isVisible = [&](const Pt& p) -> bool {
        const int pos = static_cast<int>(
            upper_bound(sectorRays.begin(), sectorRays.end(), p, angleLess) - sectorRays.begin());
        const int sector = (pos == 0) ? (numSectors - 1) : (pos - 1);
        const int sid = frontSeg[sector];
        if (sid == -1) return true;
        // Strictly closer to origin than segment sid (lying on segment counts as blocked).
        return cross128(p, segs[sid].diff) < segs[sid].abCross;
    };

    // Part 2: Coordinate-compress all rune rays (initial + teleport destinations) into a Fenwick tree.
    vector<Pt> uniqRays;
    uniqRays.reserve(m + q);
    for (const auto& p : runes) uniqRays.push_back(p);
    for (const auto& ev : queries) {
        if (ev.type == 'T') uniqRays.push_back(ev.p);
    }
    sort(uniqRays.begin(), uniqRays.end(), angleLess);
    uniqRays.erase(unique(uniqRays.begin(), uniqRays.end(), sameRay), uniqRays.end());
    const int kRays = static_cast<int>(uniqRays.size());

    auto rayRank = [&](const Pt& p) -> int {
        return static_cast<int>(
            lower_bound(uniqRays.begin(), uniqRays.end(), p, angleLess) - uniqRays.begin());
    };

    Fenwick bit(kRays);
    vector<int> runeRank(m, -1);
    vector<char> runeVis(m, 0);

    for (int i = 0; i < m; ++i) {
        runeRank[i] = rayRank(runes[i]);
        if (isVisible(runes[i])) {
            runeVis[i] = 1;
            bit.add(runeRank[i], +1);
        }
    }

    auto countInView = [&](const Pt& v) -> int {
        if (kRays == 0) return 0;
        // Exact integer vectors for -45 deg and +45 deg rotations (scaled by sqrt(2)).
        const Pt leftRay{v.x + v.y, v.y - v.x};
        const Pt rightRay{v.x - v.y, v.x + v.y};
        const int lIdx = static_cast<int>(
            lower_bound(uniqRays.begin(), uniqRays.end(), leftRay, angleLess) - uniqRays.begin());
        const int rIdx = static_cast<int>(
            upper_bound(uniqRays.begin(), uniqRays.end(), rightRay, angleLess) - uniqRays.begin());
        if (angleLess(leftRay, rightRay)) {
            return bit.rangeSum(lIdx, rIdx - 1);
        }
        return bit.rangeSum(lIdx, kRays - 1) + bit.rangeSum(0, rIdx - 1);
    };

    string outBuf;
    outBuf.reserve(static_cast<size_t>(q + 1) * 8);
    auto appendInt = [&](int x) {
        char tmp[16];
        int len = 0;
        if (x == 0) {
            tmp[len++] = '0';
        } else {
            while (x > 0) {
                tmp[len++] = static_cast<char>('0' + (x % 10));
                x /= 10;
            }
        }
        while (len > 0) outBuf.push_back(tmp[--len]);
        outBuf.push_back('\n');
    };

    appendInt(countInView(viewDir));
    for (const auto& ev : queries) {
        if (ev.type == 'R') {
            viewDir = ev.p;
        } else {
            const int i = ev.idx;
            if (runeVis[i]) {
                bit.add(runeRank[i], -1);
                runeVis[i] = 0;
            }
            runeRank[i] = rayRank(ev.p);
            if (isVisible(ev.p)) {
                runeVis[i] = 1;
                bit.add(runeRank[i], +1);
            }
        }
        appendInt(countInView(viewDir));
    }

    fwrite(outBuf.data(), 1, outBuf.size(), stdout);
    return 0;
}
