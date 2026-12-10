// Advent of Code 2026, Day 10, Part 2: Icy Expanse (broadcast mode).
//
// In every region each robot lives in its own walled-off compartment holding
// exactly one shelter, so robots never interact. Each compartment is a
// deterministic automaton (cell x {U, D, L, R} -> cell), and a region's answer
// is the shortest instruction word driving all automata to their shelters
// simultaneously: a shortest path over the product of robot positions.
//
// The path is found with A*. The lower bound is the maximum over robot pairs
// of the exact two-robot distance, precomputed by reverse BFS on each pair's
// product automaton; a max of exact relaxations is consistent, so A* is
// optimal. Compartments with identical behaviour are deduplicated.
//
// Usage: 10_2 < input.txt

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <queue>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "advent/lib/aoc.h"

using namespace std;

namespace {

constexpr int kDr[4] = {-1, 1, 0, 0};  // U, D, L, R
constexpr int kDc[4] = {0, 0, -1, 1};

struct Automaton {
    vector<array<int, 4>> trans;  // trans[cell][dir] -> cell; start is cell 0
    int shelter = -1;

    int size() const { return static_cast<int>(trans.size()); }
    bool operator<(const Automaton& o) const {
        return tie(trans, shelter) < tie(o.trans, o.shelter);
    }
    bool operator==(const Automaton& o) const {
        return trans == o.trans && shelter == o.shelter;
    }
};

using Grid = vector<string>;

bool open(const Grid& g, int r, int c) {
    return r >= 0 && r < static_cast<int>(g.size()) && c >= 0 &&
           c < static_cast<int>(g[r].size()) && g[r][c] != '#';
}

// Relabel the compartment reachable from (r0, c0) in BFS order.
Automaton buildAutomaton(const Grid& g, int r0, int c0) {
    map<pair<int, int>, int> index;
    vector<pair<int, int>> order;
    index[{r0, c0}] = 0;
    order.push_back({r0, c0});
    for (size_t head = 0; head < order.size(); ++head) {
        auto [r, c] = order[head];
        for (int d = 0; d < 4; ++d) {
            int nr = r + kDr[d], nc = c + kDc[d];
            if (open(g, nr, nc) && !index.count({nr, nc})) {
                index[{nr, nc}] = static_cast<int>(order.size());
                order.push_back({nr, nc});
            }
        }
    }
    Automaton a;
    a.trans.resize(order.size());
    int shelters = 0;
    for (size_t i = 0; i < order.size(); ++i) {
        auto [r, c] = order[i];
        for (int d = 0; d < 4; ++d) {
            int nr = r + kDr[d], nc = c + kDc[d];
            a.trans[i][d] = open(g, nr, nc) ? index[{nr, nc}] : static_cast<int>(i);
        }
        if (g[r][c] == 'S') {
            a.shelter = static_cast<int>(i);
            ++shelters;
        }
    }
    if (shelters != 1) {
        throw runtime_error("each robot must have exactly one shelter");
    }
    return a;
}

// dist[x * b.size() + y]: fewest broadcasts bringing both robots home at once,
// or -1 if impossible.
vector<int> pairDistances(const Automaton& a, const Automaton& b) {
    const int na = a.size(), nb = b.size(), total = na * nb;
    // Reverse edges in CSR form.
    vector<int> start(total + 1, 0), edges(4 * total);
    for (int x = 0; x < na; ++x)
        for (int y = 0; y < nb; ++y)
            for (int d = 0; d < 4; ++d) ++start[a.trans[x][d] * nb + b.trans[y][d] + 1];
    for (int i = 0; i < total; ++i) start[i + 1] += start[i];
    vector<int> fill(start.begin(), start.end() - 1);
    for (int x = 0; x < na; ++x)
        for (int y = 0; y < nb; ++y)
            for (int d = 0; d < 4; ++d)
                edges[fill[a.trans[x][d] * nb + b.trans[y][d]]++] = x * nb + y;

    vector<int> dist(total, -1);
    vector<int> queue;
    queue.reserve(total);
    const int goal = a.shelter * nb + b.shelter;
    dist[goal] = 0;
    queue.push_back(goal);
    for (size_t head = 0; head < queue.size(); ++head) {
        int cur = queue[head];
        for (int e = start[cur]; e < start[cur + 1]; ++e) {
            int prev = edges[e];
            if (dist[prev] < 0) {
                dist[prev] = dist[cur] + 1;
                queue.push_back(prev);
            }
        }
    }
    return dist;
}

long long regionCost(const Grid& g) {
    vector<Automaton> autos;
    for (int r = 0; r < static_cast<int>(g.size()); ++r)
        for (int c = 0; c < static_cast<int>(g[r].size()); ++c)
            if (g[r][c] == '@') autos.push_back(buildAutomaton(g, r, c));
    sort(autos.begin(), autos.end());
    autos.erase(unique(autos.begin(), autos.end()), autos.end());
    const int n = static_cast<int>(autos.size());

    // Pack a joint state into 64 bits.
    vector<int> shift(n + 1, 0);
    for (int i = 0; i < n; ++i) {
        int bits = 1;
        while ((1 << bits) < autos[i].size()) ++bits;
        shift[i + 1] = shift[i] + bits;
    }
    if (shift[n] > 64) throw runtime_error("joint state does not fit in 64 bits");
    auto get = [&](uint64_t s, int i) {
        return static_cast<int>((s >> shift[i]) & ((uint64_t{1} << (shift[i + 1] - shift[i])) - 1));
    };

    struct Pair {
        int i, j, nb;
        vector<int> dist;
    };
    vector<Pair> pairs;
    if (n == 1) {
        pairs.push_back({0, 0, autos[0].size(), pairDistances(autos[0], autos[0])});
    } else {
        for (int i = 0; i < n; ++i)
            for (int j = i + 1; j < n; ++j)
                pairs.push_back({i, j, autos[j].size(), pairDistances(autos[i], autos[j])});
    }
    auto heuristic = [&](uint64_t s) {
        int best = 0;
        for (const auto& p : pairs) {
            int v = p.dist[get(s, p.i) * p.nb + get(s, p.j)];
            if (v < 0) return -1;
            best = max(best, v);
        }
        return best;
    };

    uint64_t goal = 0;
    for (int i = 0; i < n; ++i) goal |= static_cast<uint64_t>(autos[i].shelter) << shift[i];
    const uint64_t startState = 0;  // every robot starts at its cell 0
    int h0 = heuristic(startState);
    if (h0 < 0) throw runtime_error("robots cannot all reach shelters simultaneously");

    using Item = tuple<int, int, uint64_t>;  // f, g, state
    priority_queue<Item, vector<Item>, greater<Item>> heap;
    unordered_map<uint64_t, int> dist;
    dist[startState] = 0;
    heap.push({h0, 0, startState});
    while (!heap.empty()) {
        auto [f, gc, s] = heap.top();
        heap.pop();
        if (s == goal) return gc;
        if (gc > dist[s]) continue;
        for (int d = 0; d < 4; ++d) {
            uint64_t next = 0;
            for (int i = 0; i < n; ++i)
                next |= static_cast<uint64_t>(autos[i].trans[get(s, i)][d]) << shift[i];
            auto it = dist.find(next);
            if (it != dist.end() && it->second <= gc + 1) continue;
            int h = heuristic(next);
            if (h < 0) continue;
            dist[next] = gc + 1;
            heap.push({gc + 1 + h, gc + 1, next});
        }
    }
    throw runtime_error("robots cannot all reach shelters simultaneously");
}

}  // namespace

int main() {
    const auto lines = readInputLinesAll();
    long long product = 1;
    Grid region;
    auto flush = [&]() {
        if (region.empty()) return;
        long long cost = regionCost(region);
        cerr << "region cost: " << cost << endl;
        product *= cost;
        region.clear();
    };
    for (const auto& line : lines) {
        if (line.empty()) {
            flush();
        } else {
            region.push_back(line);
        }
    }
    flush();
    cout << product << endl;
    return 0;
}
