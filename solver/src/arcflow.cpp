/**
 * arcflow.cpp — arc-flow graph construction for the BPPS.
 *
 * The graph construction and compression follow the formulation used in the
 * accompanying paper. Source-to-sink paths represent feasible bin patterns.
 */

#include "arcflow.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <queue>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

using namespace std;
using Clock = chrono::high_resolution_clock;
using Sec   = chrono::duration<double>;

namespace {

/// FNV-1a hash for integer merge keys.
constexpr uint64_t FNV_SEED = 1469598103934665603ULL;

inline uint64_t fnv_step(uint64_t h, int v)
{
    h ^= static_cast<uint64_t>(static_cast<uint32_t>(v));
    return h * 1099511628211ULL;
}

template <size_t N>
struct IntArrayHash {
    size_t operator()(const array<int, N>& key) const
    {
        uint64_t h = FNV_SEED;
        for (int v : key)
            h = fnv_step(h, v);
        return static_cast<size_t>(h);
    }
};

// Temporary layered graph

enum class TempArcType {
    Bypass = 0,  ///< skip a class or an item slot (weight 0)
    Setup  = 1,  ///< activate class ref_cls (weight s[c], cost f[c])
    Item   = 2,  ///< pack an item of class ref_cls with weight ref_wt
    Loss   = 3,  ///< waste the remaining capacity to reach the sink
};

struct TempArc {
    int from;
    int to;
    int cost;
    TempArcType type;
    int ref_cls;
    int ref_wt;
};

struct TempGraph {
    vector<int> node_load;    ///< exact load (used capacity) at this node
    vector<int> node_stage;   ///< construction layer; strictly increases along arcs
    vector<int> node_active;  ///< -1=entry/exit layer; 0=active_no; 1=active_yes
    vector<TempArc> arcs;
    vector<vector<int>> out;
    vector<vector<int>> in;
};

struct TempBuildResult {
    TempGraph g;
    int source;
    int sink;
};

int add_temp_node(TempGraph& g, int load, int stage, int active = -1)
{
    const int id = static_cast<int>(g.node_load.size());
    g.node_load.push_back(load);
    g.node_stage.push_back(stage);
    g.node_active.push_back(active);
    g.out.emplace_back();
    g.in.emplace_back();
    return id;
}

void add_temp_arc(TempGraph& g, int from, int to, int cost,
                  TempArcType type, int ref_cls = -1, int ref_wt = -1)
{
    const int id = static_cast<int>(g.arcs.size());
    g.arcs.push_back({from, to, cost, type, ref_cls, ref_wt});
    g.out[from].push_back(id);
    g.in[to].push_back(id);
}

int temp_arc_weight(const TempArc& arc, const Instance& I)
{
    if (arc.type == TempArcType::Item)
        return arc.ref_wt;
    if (arc.type == TempArcType::Setup)
        return I.s[arc.ref_cls];
    return 0;
}

vector<int> sorted_item_weights(const Instance& I, int c)
{
    vector<int> weights;
    weights.reserve(I.cls[c].size());
    for (int j : I.cls[c])
        weights.push_back(I.wt[j]);
    // Larger items first reduces the number of intermediate states.
    sort(weights.begin(), weights.end(), greater<int>());
    return weights;
}

// Zero-weight item arcs would create self-loops after compression.
void validate_instance(const Instance& I)
{
    for (int w : I.wt)
        if (w <= 0)
            throw runtime_error("Arc-flow model requires item weights >= 1.");
    for (int s : I.s)
        if (s < 0)
            throw runtime_error("Arc-flow model requires setup weights >= 0.");
}

/**
 * Build the layered graph before compression. Nodes are keyed by load, stage,
 * and class-activation state.
 */
TempBuildResult build_temp_graph(const Instance& I)
{
    validate_instance(I);

    TempGraph g;
    int stage = 0;

    // node_map: (load, stage, active) → node id
    unordered_map<array<int, 3>, int, IntArrayHash<3>> node_map;
    node_map.reserve((I.C + 1) * 4);

    auto get_or_create = [&](int load, int stg, int active) -> int {
        const array<int, 3> key = {load, stg, active};
        const auto [it, inserted] = node_map.emplace(key, (int)g.node_load.size());
        if (inserted) {
            g.node_load.push_back(load);
            g.node_stage.push_back(stg);
            g.node_active.push_back(active);
            g.out.emplace_back();
            g.in.emplace_back();
        }
        return it->second;
    };

    const int source = get_or_create(0, 0, -1);
    int s_prev = 0;  // stage of the current entry/exit layer

    for (int c = 0; c < I.m; ++c) {
        if (I.cls[c].empty())
            continue;

        // Setup arc.
        const int s_setup_c = ++stage;
        for (int load = 0; load <= I.C; ++load) {
            const auto it = node_map.find({load, s_prev, -1});
            if (it == node_map.end() || load + I.s[c] > I.C)
                continue;
            const int u    = it->second;
            const int v    = get_or_create(load + I.s[c], s_setup_c, 0);
            const int cost = I.f[c] + (u == source ? I.b : 0);
            add_temp_arc(g, u, v, cost, TempArcType::Setup, c);
        }

        // One stage per item slot.
        const auto weights = sorted_item_weights(I, c);
        const int K        = static_cast<int>(weights.size());
        int s_prec         = s_setup_c;

        for (int k = 0; k < K; ++k) {
            const int w   = weights[k];
            const int s_k = ++stage;

            for (int load = 0; load <= I.C; ++load) {
                // Packing an item activates the class.
                const auto it_no = node_map.find({load, s_prec, 0});
                if (it_no != node_map.end()) {
                    const int u = it_no->second;
                    add_temp_arc(g, u, get_or_create(load, s_k, 0),
                                 0, TempArcType::Bypass);
                    if (load + w <= I.C)
                        add_temp_arc(g, u, get_or_create(load + w, s_k, 1),
                                     0, TempArcType::Item, c, w);
                }
                // The class remains active after its first item.
                const auto it_yes = node_map.find({load, s_prec, 1});
                if (it_yes != node_map.end()) {
                    const int u = it_yes->second;
                    add_temp_arc(g, u, get_or_create(load, s_k, 1),
                                 0, TempArcType::Bypass);
                    if (load + w <= I.C)
                        add_temp_arc(g, u, get_or_create(load + w, s_k, 1),
                                     0, TempArcType::Item, c, w);
                }
            }
            s_prec = s_k;
        }
        // Exit layer. Inactive paths have no exit, excluding empty activations.
        const int s_exit_c = ++stage;
        for (int load = 0; load <= I.C; ++load) {
            const auto it_e = node_map.find({load, s_prev, -1});
            if (it_e != node_map.end()) {
                const int u    = it_e->second;
                const int cost = (u == source ? I.b : 0);
                add_temp_arc(g, u, get_or_create(load, s_exit_c, -1),
                             cost, TempArcType::Bypass);
            }
            const auto it_y = node_map.find({load, s_prec, 1});
            if (it_y != node_map.end()) {
                add_temp_arc(g, it_y->second, get_or_create(load, s_exit_c, -1),
                             0, TempArcType::Bypass);
            }
        }
        s_prev = s_exit_c;
    }

    // Loss arcs from non-empty final states.
    ++stage;
    const int sink = add_temp_node(g, I.C, stage, -1);
    for (int load = 1; load <= I.C; ++load) {
        const auto it = node_map.find({load, s_prev, -1});
        if (it != node_map.end())
            add_temp_arc(g, it->second, sink, 0, TempArcType::Loss);
    }

    return {std::move(g), source, sink};
}

// Remove nodes that cannot reach the sink.

TempBuildResult prune_to_sink(const TempBuildResult& raw)
{
    const int n = static_cast<int>(raw.g.node_load.size());
    vector<char> keep(n, false);
    queue<int> q;

    if (raw.sink >= 0 && raw.sink < n) {
        keep[raw.sink] = true;
        q.push(raw.sink);
    }

    while (!q.empty()) {
        const int v = q.front();
        q.pop();
        for (int aid : raw.g.in[v]) {
            const int u = raw.g.arcs[aid].from;
            if (keep[u])
                continue;
            keep[u] = true;
            q.push(u);
        }
    }

    vector<int> old_to_new(n, -1);
    TempGraph g;
    for (int old = 0; old < n; ++old) {
        if (keep[old])
            old_to_new[old] = add_temp_node(g, raw.g.node_load[old],
                                            raw.g.node_stage[old],
                                            raw.g.node_active[old]);
    }

    for (const auto& arc : raw.g.arcs) {
        if (!keep[arc.from] || !keep[arc.to])
            continue;
        add_temp_arc(g, old_to_new[arc.from], old_to_new[arc.to], arc.cost,
                     arc.type, arc.ref_cls, arc.ref_wt);
    }

    return {
        std::move(g),
        raw.source >= 0 && keep[raw.source] ? old_to_new[raw.source] : -1,
        raw.sink >= 0 && keep[raw.sink] ? old_to_new[raw.sink] : -1,
    };
}

// Graph compression

// Metadata retained for the final compression step.
struct Step3Result {
    Graph g;
    vector<int> node_stage;       ///< construction stage for each node (-1 for SOURCE/SINK)
    vector<int> node_sink_label;  ///< sink label from the temp graph (-1 for SOURCE/SINK)
};

/**
 * Stores the compressed graph, stage, and backward label for each node.
 */
vector<int> compute_sink_labels(const TempBuildResult& temp, const Instance& I)
{
    const int n = static_cast<int>(temp.g.node_load.size());
    vector<int> longest(n, -1);
    longest[temp.sink] = 0;

    for (int u = n - 1; u >= 0; --u) {
        if (u == temp.sink)
            continue;
        int best = -1;
        for (int aid : temp.g.out[u]) {
            const auto& arc = temp.g.arcs[aid];
            if (longest[arc.to] >= 0)
                best = max(best, temp_arc_weight(arc, I) + longest[arc.to]);
        }
        longest[u] = best;
    }

    vector<int> label(n, -1);
    for (int u = 0; u < n; ++u)
        if (longest[u] >= 0)
            label[u] = I.C - longest[u];
    return label;
}

/// Adds an arc and updates the indices used by the solver.
struct GraphArcAdder {
    Graph& g;
    unordered_map<array<int, 6>, int, IntArrayHash<6>> seen;

    void operator()(int from, int to, int cost,
                    int item_cls, int item_wt, int act_cls)
    {
        if (from == to) {
            if (item_cls >= 0 || act_cls >= 0)
                throw logic_error("Arc-flow compression produced a weighted self-loop.");
            return;  // a bypass collapsing onto one node carries no information
        }

        const array<int, 6> key = {from, to, cost, item_cls, item_wt, act_cls};
        if (!seen.emplace(key, 1).second)
            return;

        const int id = static_cast<int>(g.arcs.size());
        g.arcs.push_back({from, to, cost, item_cls, item_wt, /*ub=*/-1, act_cls});
        g.out[from].push_back(id);
        g.in[to].push_back(id);
        if (item_cls >= 0)
            g.item_arc_ids[{item_cls, item_wt}].push_back(id);
        if (act_cls >= 0)
            g.activation_arc_ids[act_cls].push_back(id);
    }
};

Graph empty_graph()
{
    return Graph{2, {}, vector<vector<int>>(2), vector<vector<int>>(2), {}, {}};
}

/**
 * Merges temporary nodes with the same stage and backward label.
 */
Step3Result build_sink_label_quotient(const TempBuildResult& temp, const Instance& I)
{
    auto empty = []{
        Step3Result r;
        r.g = Graph{2, {}, vector<vector<int>>(2), vector<vector<int>>(2), {}, {}};
        r.node_stage.assign(2, -1);
        r.node_sink_label.assign(2, -1);
        return r;
    };

    if (temp.source < 0 || temp.sink < 0)
        return empty();

    const auto label = compute_sink_labels(temp, I);
    if (label[temp.source] < 0)
        return empty();

    const int n = static_cast<int>(temp.g.node_load.size());
    vector<int> node_id(n, -1);
    unordered_map<array<int, 2>, int, IntArrayHash<2>> key_to_id;
    key_to_id.reserve(n);
    int next_id = 2;

    for (int u = 0; u < n; ++u) {
        if (label[u] < 0)
            continue;
        if (u == temp.source) { node_id[u] = SOURCE; continue; }
        if (u == temp.sink)   { node_id[u] = SINK;   continue; }

        const array<int, 2> key = {temp.g.node_stage[u], label[u]};
        const auto [it, inserted] = key_to_id.emplace(key, next_id);
        if (inserted)
            ++next_id;
        node_id[u] = it->second;
    }

    Step3Result result;
    Graph& g = result.g;
    g.N = next_id;
    g.out.assign(g.N, {});
    g.in.assign(g.N, {});

    result.node_stage.assign(g.N, -1);
    result.node_sink_label.assign(g.N, -1);
    for (const auto& [key, id] : key_to_id) {
        result.node_stage[id]      = key[0];
        result.node_sink_label[id] = key[1];
    }

    GraphArcAdder add_arc{g, {}};
    add_arc.seen.reserve(temp.g.arcs.size());
    for (const auto& arc : temp.g.arcs) {
        if (node_id[arc.from] < 0 || node_id[arc.to] < 0)
            continue;
        const bool is_item  = arc.type == TempArcType::Item;
        const bool is_setup = arc.type == TempArcType::Setup;
        add_arc(node_id[arc.from], node_id[arc.to], arc.cost,
                is_item ? arc.ref_cls : -1,
                is_item ? arc.ref_wt : -1,
                is_setup ? arc.ref_cls : -1);
    }
    return result;
}

// Compressed graph builder

/**
 * Builds the compressed graph with a memoized traversal. `states_out`, when
 * provided, receives the number of visited dynamic-programming states.
 */
Step3Result build_step3_direct(const Instance& I, bool lift = false,
                               long long* states_out = nullptr)
{
    validate_instance(I);
    const int m = I.m;
    const int C = I.C;

    // Stage numbering mirrors build_temp_graph.
    // E[c]           = stage of Entry(c)        (exit stage of class c-1)
    // stg_setup[c]   = stage of AfterSetup(c)
    // stg_slot[c][k] = stage of Slot(c, k, *)
    vector<int> E(m + 1, 0);
    vector<int> stg_setup(m, -1);
    vector<vector<int>> stg_slot(m);
    vector<vector<int>> wts(m);          // sorted item weights per class

    {
        int stg = 0;
        E[0] = 0;
        for (int c = 0; c < m; ++c) {
            if (I.cls[c].empty()) { E[c + 1] = E[c]; continue; }
            wts[c]       = sorted_item_weights(I, c);
            stg_setup[c] = ++stg;
            const int K  = (int)wts[c].size();
            stg_slot[c].resize(K);
            for (int k = 0; k < K; ++k) stg_slot[c][k] = ++stg;
            E[c + 1] = ++stg;                     // exit stage = E[c+1]
        }
    }

    // SOURCE and SINK are pre-allocated.
    Step3Result result;
    Graph& g = result.g;
    g.N = 2;
    g.out.assign(2, {});
    g.in.assign(2, {});
    result.node_stage.assign(2, -1);
    result.node_sink_label.assign(2, -1);

    int next_id = 2;
    unordered_map<array<int, 2>, int, IntArrayHash<2>> step3_id;

    auto get_or_create_node = [&](int s, int lbl) -> int {
        auto [it, ins] = step3_id.emplace(array<int, 2>{s, lbl}, next_id);
        if (ins) {
            ++next_id; ++g.N;
            g.out.emplace_back();
            g.in.emplace_back();
            result.node_stage.push_back(s);
            result.node_sink_label.push_back(lbl);
        }
        return it->second;
    };

    // Stage of a phase node encoded as (cls, slot, active):
    //   Entry(c)        : slot = -1, active = -1
    //   AfterSetup(c)   : slot = -1, active =  0
    //   Slot(c, k, act) : slot =  k ≥ 0, active ∈ {0,1}
    auto get_stage = [&](int cls, int slot, int active) -> int {
        if (slot < 0) return (active < 0) ? E[cls] : stg_setup[cls];
        return stg_slot[cls][slot];
    };

    GraphArcAdder add_arc{g, {}};

    // Maximum additional load reachable from each state.
    unordered_map<array<int, 4>, int, IntArrayHash<4>> mf_memo;
    function<int(int, int, int, int)> maxfill =
        [&](int cls, int slot, int active, int r) -> int
    {
        const array<int, 4> k = {cls, slot, active, r};
        if (auto it = mf_memo.find(k); it != mf_memo.end()) return it->second;

        int best = -1;   // −∞ : no feasible suffix found yet
        auto relax = [&](int child, int w) {
            if (child >= 0) best = max(best, w + child);
        };

        if (slot < 0 && active < 0) {
            // Entry(cls)
            if (cls == m) {
                // Loss arc to SINK (weight 0), only for a non-empty bin
                // (load ≥ 1  ⇔  r ≤ C−1).
                if (r <= C - 1) best = max(best, 0);
            } else {
                relax(maxfill(cls + 1, -1, -1, r), 0);                 // class-bypass
                if (!I.cls[cls].empty() && I.s[cls] <= r)              // setup
                    relax(maxfill(cls, -1, 0, r - I.s[cls]), I.s[cls]);
            }
        } else {
            // Slot(cls, slot, active) or AfterSetup(cls) = Slot(cls,−1,0)
            const auto& W = wts[cls];
            const int K = (int)W.size();
            const int j = slot + 1;
            if (j < K) {
                const int w = W[j];
                relax(maxfill(cls, j, active, r), 0);                  // bypass slot
                if (w <= r) relax(maxfill(cls, j, 1, r - w), w);       // pack item
            } else {
                if (active == 1) relax(maxfill(cls + 1, -1, -1, r), 0); // exit (active_yes only)
            }
        }
        mf_memo[k] = best;
        return best;
    };

    // Memo: key = {cls, slot, active, load} → sink_label, or -1 if infeasible.
    // When lifting is on, `load` in the key is the canonical (lifted) load.
    unordered_map<array<int, 4>, int, IntArrayHash<4>> memo;

    // Memoised DFS.  Returns the sink_label of (cls,slot,active,load), or -1.
    function<int(int, int, int, int)> Build =
        [&](int cls, int slot, int active, int load) -> int
    {
        // Preserve load-zero states so empty bins remain infeasible.
        if (lift && load >= 1) {
            const int mf = maxfill(cls, slot, active, C - load);
            if (mf < 0) return -1;          // infeasible suffix (memoised by maxfill)
            load = C - mf;                  // canonical (lifted) load == sink_label
        }

        const array<int, 4> mkey = {cls, slot, active, load};
        {
            auto it = memo.find(mkey);
            if (it != memo.end()) return it->second;
        }

        // Entry(0) is only ever reached as the root call, so the load value is
        // irrelevant to identifying the source (it is 0 unlifted, lifted otherwise).
        const bool is_src  = (cls == 0 && slot < 0 && active < 0);
        const int  bincost = is_src ? I.b : 0;

        struct Succ {
            int ccls, cslot, cact, cload;
            int clabel, weight, cost;
            int icls, iwt, acls;
            bool is_sink;
        };
        Succ succs[2]; int ns = 0;

        // Recurse into a candidate successor; skip if infeasible.
        auto push = [&](int cc, int cs, int ca, int cl,
                        int w, int cost, int ic, int iw, int ac, bool snk) {
            const int clbl = snk ? C : Build(cc, cs, ca, cl);
            if (clbl < 0) return;
            succs[ns++] = {cc, cs, ca, cl, clbl, w, cost, ic, iw, ac, snk};
        };

        if (slot < 0 && active < 0) {
            // Entry(cls) -------------------------------------------------------
            if (cls == m) {
                // Final exit layer: loss arc to SINK if bin is non-empty
                if (load >= 1)
                    succs[ns++] = {-1,-1,-1,-1, C, 0,0, -1,-1,-1, true};
            } else {
                // Class-bypass → Entry(cls+1)
                push(cls+1, -1,-1, load,  0, bincost,              -1,-1,-1, false);
                // Setup → AfterSetup(cls)  (if class non-empty and fits)
                if (!I.cls[cls].empty() && load + I.s[cls] <= C)
                    push(cls, -1, 0, load + I.s[cls],
                         I.s[cls], I.f[cls] + bincost, -1,-1, cls, false);
            }
        } else {
            // Slot(cls, slot, active) or AfterSetup(cls) = Slot(cls, -1, 0) ----
            const auto& W = wts[cls];
            const int K   = (int)W.size();
            const int j   = slot + 1;         // next slot index

            if (j < K) {
                const int w = W[j];
                // Bypass → same active flag
                push(cls, j, active, load,    0,0, -1,-1,-1, false);
                // Pack item → active_yes
                if (load + w <= C)
                    push(cls, j, 1, load + w, w,0, cls, w,-1, false);
            } else {
                // Last slot: exit only if active_yes
                // active_no has no exit — structurally excludes empty activations
                if (active == 1)
                    push(cls+1,-1,-1, load,   0,0, -1,-1,-1, false);
            }
        }

        if (ns == 0) { memo[mkey] = -1; return -1; }

        // sink_label(u) = min over feasible successors of (child_label − weight)
        int label = C + 1;
        for (int i = 0; i < ns; ++i)
            label = min(label, succs[i].clabel - succs[i].weight);

        // Invariant: a lifted (load ≥ 1) state already carries its canonical
        // load, so the independently computed sink_label must coincide with it.
        // load-0 states are left unlifted, so this need not hold for them.
        assert(!lift || load == 0 || label == load);

        // Register (or look up) this node
        const int uid = is_src
                        ? SOURCE
                        : get_or_create_node(get_stage(cls, slot, active), label);

        // Emit arcs; child nodes were registered during their own Build calls
        for (int i = 0; i < ns; ++i) {
            const auto& s = succs[i];
            const int vid = s.is_sink
                            ? SINK
                            : step3_id.at(array<int, 2>{get_stage(s.ccls, s.cslot, s.cact),
                                                         s.clabel});
            add_arc(uid, vid, s.cost, s.icls, s.iwt, s.acls);
        }

        memo[mkey] = label;
        return label;
    };

    const int root = Build(0, -1, -1, 0);
    if (states_out) *states_out = static_cast<long long>(memo.size());
    if (root < 0) {
        Step3Result r;
        r.g = {2, {}, vector<vector<int>>(2), vector<vector<int>>(2), {}, {}};
        r.node_stage.assign(2, -1);
        r.node_sink_label.assign(2, -1);
        return r;
    }
    return result;
}

// Graph utilities

int graph_arc_weight(const Arc& arc, const Instance& I)
{
    if (arc.item_cls >= 0)
        return arc.item_wt;
    if (arc.act_cls >= 0)
        return I.s[arc.act_cls];
    return 0;
}

vector<int> topological_order(const Graph& g)
{
    vector<int> indeg(g.N, 0);
    for (int v = 0; v < g.N; ++v)
        indeg[v] = static_cast<int>(g.in[v].size());

    queue<int> q;
    for (int v = 0; v < g.N; ++v)
        if (indeg[v] == 0)
            q.push(v);

    vector<int> order;
    order.reserve(g.N);
    while (!q.empty()) {
        const int v = q.front();
        q.pop();
        order.push_back(v);
        for (int aid : g.out[v])
            if (--indeg[g.arcs[aid].to] == 0)
                q.push(g.arcs[aid].to);
    }

    if (static_cast<int>(order.size()) != g.N)
        throw runtime_error("Arc-flow compression requires an acyclic graph.");
    return order;
}

// Step 4 compression

/// Longest arc-weight path from SOURCE to each node in g (forward sweep).
/// Returns -1 for nodes unreachable from SOURCE.
vector<int> compute_source_labels(const Graph& g, const Instance& I)
{
    const auto order = topological_order(g);
    vector<int> longest(g.N, -1);
    longest[SOURCE] = 0;
    for (int v : order) {
        if (longest[v] < 0)
            continue;
        for (int aid : g.out[v]) {
            const auto& arc = g.arcs[aid];
            longest[arc.to] = max(longest[arc.to],
                                  longest[v] + graph_arc_weight(arc, I));
        }
    }
    return longest;
}


/**
 * Merges nodes with the same stage and forward label.
 */
Graph build_source_label_quotient(const Step3Result& s3, const Instance& I)
{
    if (s3.g.N <= 2)
        return s3.g;

    const auto src_label = compute_source_labels(s3.g, I);
    if (src_label[SINK] < 0)
        return s3.g;

    vector<int> node_cid(s3.g.N, -1);
    unordered_map<array<int, 2>, int, IntArrayHash<2>> key_to_cid;
    key_to_cid.reserve(s3.g.N);
    int next_id = 2;

    for (int u = 0; u < s3.g.N; ++u) {
        if (u == SOURCE) { node_cid[u] = SOURCE; continue; }
        if (u == SINK)   { node_cid[u] = SINK;   continue; }
        if (src_label[u] < 0)
            continue;  // disconnected node: will be absent from result

        const array<int, 2> key = {s3.node_stage[u], src_label[u]};
        const auto [it, inserted] = key_to_cid.emplace(key, next_id);
        if (inserted)
            ++next_id;
        node_cid[u] = it->second;
    }

    Graph g;
    g.N = next_id;
    g.out.assign(g.N, {});
    g.in.assign(g.N, {});

    GraphArcAdder add_arc{g, {}};
    add_arc.seen.reserve(s3.g.arcs.size());
    for (const auto& arc : s3.g.arcs) {
        const int from = node_cid[arc.from];
        const int to   = node_cid[arc.to];
        if (from < 0 || to < 0)
            continue;
        add_arc(from, to, arc.cost, arc.item_cls, arc.item_wt, arc.act_cls);
    }
    return g;
}

// Validate the final graph.

void verify_graph(const Graph& g, const Instance& I)
{
    if (g.N <= 2)
        return;

    // Longest source→sink path by arc weight must fit in one bin. Together
    // with the layer structure (each item layer crossed at most once) this
    // is the condition for every path to be a feasible bin pattern.
    vector<int> longest(g.N, -1);
    longest[SOURCE] = 0;
    for (int v : topological_order(g)) {
        if (longest[v] < 0)
            continue;
        for (int aid : g.out[v]) {
            const auto& arc = g.arcs[aid];
            longest[arc.to] = max(longest[arc.to],
                                  longest[v] + graph_arc_weight(arc, I));
        }
    }
    if (longest[SINK] > I.C)
        throw logic_error("Arc-flow graph admits a path exceeding the bin capacity.");
}

// Final compression and validation.
Graph finalize_arcflow_graph(const Step3Result& s3, const Instance& I)
{
    Graph g = build_source_label_quotient(s3, I);
    verify_graph(g, I);
    return g;
}

} // namespace

Graph build_graph_arcflow(const Instance& I)
{
    return finalize_arcflow_graph(build_step3_direct(I), I);
}

// Internal consistency check for the optional state-lifting path.
std::string check_direct_lifting(const Instance& I, bool* ok)
{
    long long st_plain = 0, st_lift = 0;
    const auto tp0 = Clock::now();
    const Step3Result a = build_step3_direct(I, /*lift=*/false, &st_plain);
    const double t_plain = Sec(Clock::now() - tp0).count();
    const auto tl0 = Clock::now();
    const Step3Result b = build_step3_direct(I, /*lift=*/true,  &st_lift);
    const double t_lift = Sec(Clock::now() - tl0).count();
    fprintf(stderr, "  build time: no-lift %.4f s   lifted %.4f s\n", t_plain, t_lift);

    auto canon = [](const Step3Result& s) {
        auto key_of = [&](int u) -> array<int, 2> {
            if (u == SOURCE) return {-2, -2};
            if (u == SINK)   return {-3, -3};
            return {s.node_stage[u], s.node_sink_label[u]};
        };
        vector<array<int, 2>> nodes;
        nodes.reserve(s.g.N);
        for (int u = 0; u < s.g.N; ++u) nodes.push_back(key_of(u));
        sort(nodes.begin(), nodes.end());
        vector<array<int, 8>> arcs;
        arcs.reserve(s.g.arcs.size());
        for (const auto& arc : s.g.arcs) {
            const auto f = key_of(arc.from);
            const auto t = key_of(arc.to);
            arcs.push_back({f[0], f[1], t[0], t[1],
                            arc.cost, arc.item_cls, arc.item_wt, arc.act_cls});
        }
        sort(arcs.begin(), arcs.end());
        return make_pair(nodes, arcs);
    };

    const auto ca = canon(a);
    const auto cb = canon(b);
    const bool nodes_eq = (ca.first == cb.first);
    const bool arcs_eq  = (ca.second == cb.second);
    const bool pass = nodes_eq && arcs_eq;
    if (ok) *ok = pass;

    if (!arcs_eq) {
        vector<array<int,8>> only_plain, only_lift;
        set_difference(ca.second.begin(), ca.second.end(),
                       cb.second.begin(), cb.second.end(), back_inserter(only_plain));
        set_difference(cb.second.begin(), cb.second.end(),
                       ca.second.begin(), ca.second.end(), back_inserter(only_lift));
        auto dump = [](const char* tag, const vector<array<int,8>>& v) {
            for (const auto& a : v)
                printf("    %s from(st=%d,lbl=%d) to(st=%d,lbl=%d) cost=%d item=(%d,%d) act=%d\n",
                       tag, a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7]);
        };
        printf("  arcs only in NO-LIFT (%d):\n", (int)only_plain.size()); dump("-", only_plain);
        printf("  arcs only in LIFTED  (%d):\n", (int)only_lift.size());  dump("+", only_lift);
    }

    char buf[640];
    snprintf(buf, sizeof buf,
        "  no-lift : %d nodes  %d arcs   (%lld DP states explored)\n"
        "  lifted  : %d nodes  %d arcs   (%lld DP states explored)\n"
        "  node set match: %s    arc multiset match: %s\n"
        "  => %s\n",
        a.g.N, static_cast<int>(a.g.arcs.size()), st_plain,
        b.g.N, static_cast<int>(b.g.arcs.size()), st_lift,
        nodes_eq ? "yes" : "NO", arcs_eq ? "yes" : "NO",
        pass ? "EQUIVALENT" : "*** MISMATCH ***");
    return std::string(buf);
}

SolveResult solve_arcflow(Solver solver, const Instance& I, const Graph& g,
                          double tlim, const string& lp_out,
                          bool solve_lp, SolveOptions options)
{
    return solve_model(solver, "BPPS_ArcFlow",
                       I, g, tlim, lp_out, solve_lp, options);
}

RunResult run_arcflow(Solver solver, const Instance& I, double tlim,
                      const string& lp_out, bool solve_lp,
                      SolveOptions options)
{
    auto t0 = Clock::now();

    printf("Model    : Arc-flow  "
           "(direct Step-3: single-pass sink-label quotient, "
           "Step-4 source-label compression)\n\n");

    const Step3Result s3 = build_step3_direct(I);
    const double t3 = Sec(Clock::now() - t0).count();
    const Graph g3b = finalize_arcflow_graph(s3, I);
    const double t_build = Sec(Clock::now() - t0).count();

    printf("Step-3   : %d nodes  %d arcs  (direct, %.4f s)\n",
           s3.g.N, static_cast<int>(s3.g.arcs.size()), t3);
    printf("Step-4   : %d nodes  %d arcs  (%.4f s; total build %.4f s)\n\n",
           g3b.N, static_cast<int>(g3b.arcs.size()),
           t_build - t3, t_build);

    auto sr = solve_arcflow(solver, I, g3b, tlim, lp_out, solve_lp, options);

    const double total = Sec(Clock::now() - t0).count();
    printf("\nTotal wall time: %.4f s\n", total);

    return RunResult{g3b.N, static_cast<int>(g3b.arcs.size()), t_build, sr, total};
}
