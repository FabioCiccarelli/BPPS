/**
 * solver.cpp — dispatcher for solve_model().
 *
 * Routes to the Gurobi or CPLEX back-end depending on the Solver option
 */

#include "solver.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

long long ceil_div(long long num, long long den)
{
    if (den <= 0)
        throw std::runtime_error("Invalid non-positive denominator in ceiling division.");
    return (num + den - 1) / den;
}

// Routes one heuristic bin through the arc-flow graph.
static bool route_bin_dfs(
    const Graph& g,
    int cur,
    std::map<std::pair<int,int>, int>& items_needed,
    const std::set<int>& classes_needed,
    std::set<int>& activated,
    std::vector<int>& flow)
{
    if (cur == SINK)
        return items_needed.empty();

    auto try_arc = [&](int a) -> bool {
        const Arc& arc = g.arcs[a];
        const bool is_act  = (arc.act_cls >= 0);
        const bool is_item = (arc.item_cls >= 0);

        if (is_act) {
            if (activated.count(arc.act_cls))        return false;
            if (!classes_needed.count(arc.act_cls))  return false;
        }
        if (is_item) {
            auto it = items_needed.find({arc.item_cls, arc.item_wt});
            if (it == items_needed.end() || it->second <= 0) return false;
        }

        bool act_new = false;
        if (is_act) { activated.insert(arc.act_cls); act_new = true; }
        bool consumed = false;
        std::pair<int,int> consumed_key;
        if (is_item) {
            consumed_key = {arc.item_cls, arc.item_wt};
            if (--items_needed[consumed_key] == 0)
                items_needed.erase(consumed_key);
            consumed = true;
        }
        flow[a]++;

        if (route_bin_dfs(g, arc.to, items_needed, classes_needed, activated, flow))
            return true;

        flow[a]--;
        if (act_new)  activated.erase(arc.act_cls);
        if (consumed) items_needed[consumed_key]++;
        return false;
    };

    // Prefer item and activation arcs before bypass and loss arcs.
    for (int a : g.out[cur]) {
        const Arc& arc = g.arcs[a];
        if (arc.act_cls < 0 && arc.item_cls < 0) continue;
        if (try_arc(a)) return true;
    }
    for (int a : g.out[cur]) {
        const Arc& arc = g.arcs[a];
        if (arc.act_cls >= 0 || arc.item_cls >= 0) continue;
        if (try_arc(a)) return true;
    }
    return false;
}

} // namespace

// Forward-declare back-end functions (defined in solver_gurobi.cpp / solver_cplex.cpp)
#ifdef BPPS_HAVE_GUROBI
SolveResult solve_model_gurobi(const std::string& model_name,
                               const Instance& I,
                               const Graph& g,
                               double tlim,
                               const std::string& lp_out,
                               bool solve_lp,
                               SolveOptions options);

SolveResult solve_natural_gurobi(const std::string& model_name,
                                 const Instance& I,
                                 int num_bins,
                                 double tlim,
                                 const std::string& lp_out,
                                 bool solve_lp,
                                 SolveOptions options);
#endif

#ifdef BPPS_HAVE_CPLEX
SolveResult solve_model_cplex(const std::string& model_name,
                              const Instance& I,
                              const Graph& g,
                              double tlim,
                              const std::string& lp_out,
                              bool solve_lp,
                              SolveOptions options);

SolveResult solve_natural_cplex(const std::string& model_name,
                                const Instance& I,
                                int num_bins,
                                double tlim,
                                const std::string& lp_out,
                                bool solve_lp,
                                SolveOptions options);
#endif

std::vector<long long> compute_min_class_activations(const Instance& I)
{
    std::vector<long long> gamma(I.m, 0);

    for (int c = 0; c < I.m; ++c) {
        long long total_weight = 0;
        for (int j : I.cls[c])
            total_weight += I.wt[j];
        if (total_weight == 0)
            continue;

        const long long usable_capacity = static_cast<long long>(I.C) - I.s[c];
        if (usable_capacity <= 0) {
            throw std::runtime_error(
                "Cannot compute minimum class inequality: class "
                + std::to_string(c)
                + " has setup weight >= bin capacity.");
        }

        gamma[c] = ceil_div(total_weight, usable_capacity);
    }

    return gamma;
}

long long compute_min_bin_lb(const Instance& I)
{
    const auto gamma = compute_min_class_activations(I);

    long long total_item_weight = 0;
    for (int w : I.wt)
        total_item_weight += w;

    long long total_setup_weight = 0;
    for (int c = 0; c < I.m; ++c)
        total_setup_weight += gamma[c] * static_cast<long long>(I.s[c]);

    return ceil_div(total_item_weight + total_setup_weight, I.C);
}

std::vector<int> route_heuristic_solution(const HeuristicSolution& sol,
                                          const Graph& g,
                                          const Instance& I)
{
    if (!sol.available || sol.bins.empty()) return {};

    std::vector<int> item_class(I.n, -1);
    for (int c = 0; c < I.m; ++c)
        for (int j : I.cls[c])
            item_class[j] = c;

    std::vector<int> flow(g.arcs.size(), 0);

    for (const auto& bin : sol.bins) {
        if (bin.empty()) continue;

        std::map<std::pair<int,int>, int> items_needed;
        std::set<int> classes_needed;
        for (int i : bin) {
            items_needed[{item_class[i], I.wt[i]}]++;
            classes_needed.insert(item_class[i]);
        }

        std::set<int> activated;
        if (!route_bin_dfs(g, SOURCE, items_needed, classes_needed, activated, flow))
            return {};
    }

    return flow;
}

SolutionStats compute_sol_stats(const SolutionDetail& detail, const Instance& I)
{
    SolutionStats stats;
    if (!detail.available || detail.bins.empty())
        return stats;

    // Map each global item index to its class (for counting classes per bin).
    std::vector<int> item_class(I.n, -1);
    for (int c = 0; c < I.m; ++c)
        for (int j : I.cls[c])
            item_class[j] = c;

    const int open_bins = static_cast<int>(detail.bins.size());
    int total_items = 0, total_classes = 0;
    double total_fill = 0.0;
    int items_min   = INT_MAX, items_max   = 0;
    int classes_min = INT_MAX, classes_max = 0;
    double fill_min  = 1e18,   fill_max    = -1e18;

    std::vector<char> seen(I.m, 0);  // scratch: distinct classes within one bin
    for (const auto& bin : detail.bins) {
        const int items = static_cast<int>(bin.items.size());

        // Count distinct item classes in the bin.
        int classes = 0;
        for (int j : bin.items) {
            const int c = item_class[j];
            if (c >= 0 && !seen[c]) { seen[c] = 1; ++classes; }
        }
        for (int j : bin.items) {        // reset scratch for the next bin
            const int c = item_class[j];
            if (c >= 0) seen[c] = 0;
        }

        const double fill = 100.0 * bin.capacity_used / I.C;

        items_min   = std::min(items_min,   items);
        items_max   = std::max(items_max,   items);
        classes_min = std::min(classes_min, classes);
        classes_max = std::max(classes_max, classes);
        fill_min    = std::min(fill_min, fill);
        fill_max    = std::max(fill_max, fill);
        total_items   += items;
        total_classes += classes;
        total_fill    += fill;
    }

    stats.available   = true;
    stats.num_bins    = open_bins;
    stats.items_min   = items_min;
    stats.items_max   = items_max;
    stats.items_avg   = static_cast<double>(total_items)   / open_bins;
    stats.classes_min = classes_min;
    stats.classes_max = classes_max;
    stats.classes_avg = static_cast<double>(total_classes) / open_bins;
    stats.fill_min    = fill_min;
    stats.fill_max    = fill_max;
    stats.fill_avg    = total_fill / open_bins;
    return stats;
}

SolutionDetail decode_arcflow_solution(const std::vector<double>& flow,
                                       const Graph& g,
                                       const Instance& I)
{
    SolutionDetail detail;
    const int A = static_cast<int>(flow.size());

    // Item pools are keyed by class and weight.
    std::map<std::pair<int,int>, std::vector<int>> pool;
    for (int c = 0; c < I.m; ++c)
        for (int j : I.cls[c])
            pool[{c, I.wt[j]}].push_back(j);
    std::map<std::pair<int,int>, int> pool_ptr;  // next unused index per pool

    std::vector<int> rem(A);
    for (int a = 0; a < A; ++a)
        rem[a] = static_cast<int>(std::round(flow[a]));

    while (true) {
        int seed = -1;
        for (int a : g.out[SOURCE]) {
            if (rem[a] > 0) { seed = a; break; }
        }
        if (seed < 0) break;

        rem[seed]--;
        int cur = g.arcs[seed].to;

        BinDetail bin;
        auto handle_arc = [&](const Arc& arc) {
            if (arc.act_cls >= 0)
                bin.capacity_used += I.s[arc.act_cls];
            if (arc.item_cls >= 0) {
                auto key = std::make_pair(arc.item_cls, arc.item_wt);
                bin.items.push_back(pool[key][pool_ptr[key]++]);
                bin.capacity_used += arc.item_wt;
            }
        };
        handle_arc(g.arcs[seed]);

        while (cur != SINK) {
            bool advanced = false;
            for (int a : g.out[cur]) {
                if (rem[a] <= 0) continue;
                rem[a]--;
                handle_arc(g.arcs[a]);
                cur = g.arcs[a].to;
                advanced = true;
                break;
            }
            if (!advanced) break;
        }

        detail.bins.push_back(std::move(bin));
    }

    detail.available = !detail.bins.empty();
    return detail;
}

SolutionDetail decode_natural_solution(const std::vector<double>& z_vals,
                                       const std::vector<std::vector<double>>& x_vals,
                                       const std::vector<std::vector<double>>& y_vals,
                                       int num_bins, const Instance& I)
{
    SolutionDetail detail;
    const double EPS = 0.5;

    for (int b = 0; b < num_bins; ++b) {
        if (z_vals[b] < EPS) continue;

        BinDetail bin;
        for (int i = 0; i < I.n; ++i) {
            if (x_vals[i][b] >= EPS) {
                bin.items.push_back(i);
                bin.capacity_used += I.wt[i];
            }
        }
        for (int c = 0; c < I.m; ++c) {
            if (y_vals[c][b] >= EPS)
                bin.capacity_used += I.s[c];
        }
        detail.bins.push_back(std::move(bin));
    }

    detail.available = !detail.bins.empty();
    return detail;
}

VerifyResult verify_solution(const SolutionDetail& detail,
                              const Instance& I,
                              int reported_obj)
{
    VerifyResult vr;
    if (!detail.available || detail.bins.empty()) {
        vr.infeas_reason = "no solution available";
        return vr;
    }

    // Build item-to-class map.
    std::vector<int> item_class(I.n, -1);
    for (int c = 0; c < I.m; ++c)
        for (int j : I.cls[c])
            item_class[j] = c;

    // Check that every item appears exactly once across all bins.
    std::vector<int> item_count(I.n, 0);
    for (const auto& bin : detail.bins)
        for (int j : bin.items) {
            if (j < 0 || j >= I.n) {
                vr.infeas_reason = "item index " + std::to_string(j) + " out of range";
                return vr;
            }
            item_count[j]++;
        }
    for (int i = 0; i < I.n; ++i) {
        if (item_count[i] != 1) {
            vr.infeas_reason = "item " + std::to_string(i) + " appears "
                               + std::to_string(item_count[i]) + " time(s)";
            return vr;
        }
    }

    // Check capacity per bin and accumulate objective.
    std::vector<bool> active(I.m, false);
    int computed_obj = 0;

    for (int b = 0; b < static_cast<int>(detail.bins.size()); ++b) {
        const BinDetail& bin = detail.bins[b];

        // Mark active classes from items in this bin.
        for (int j : bin.items)
            active[item_class[j]] = true;

        // Compute load: item weights + setup weights of active classes.
        int load = 0;
        for (int j : bin.items)
            load += I.wt[j];
        for (int c = 0; c < I.m; ++c)
            if (active[c])
                load += I.s[c];

        if (load > I.C) {
            vr.infeas_reason = "bin " + std::to_string(b) + " exceeds capacity: "
                               + std::to_string(load) + " > " + std::to_string(I.C);
            // Reset active flags before returning.
            std::fill(active.begin(), active.end(), false);
            return vr;
        }

        // Objective contribution: fixed bin cost + setup costs for active classes.
        computed_obj += I.b;
        for (int c = 0; c < I.m; ++c)
            if (active[c])
                computed_obj += I.f[c];

        // Reset active flags for next bin.
        std::fill(active.begin(), active.end(), false);
    }

    vr.feasible     = true;
    vr.computed_obj = computed_obj;
    vr.obj_match    = (computed_obj == reported_obj);
    if (!vr.obj_match)
        vr.infeas_reason = "objective mismatch: computed " + std::to_string(computed_obj)
                           + " vs reported " + std::to_string(reported_obj);
    return vr;
}

bool solver_available(Solver solver)
{
    switch (solver) {
        case Solver::GUROBI:
#ifdef BPPS_HAVE_GUROBI
            return true;
#else
            return false;
#endif
        case Solver::CPLEX:
#ifdef BPPS_HAVE_CPLEX
            return true;
#else
            return false;
#endif
        default:
            return false;
    }
}

Solver default_solver()
{
#ifdef BPPS_HAVE_GUROBI
    return Solver::GUROBI;
#elif defined(BPPS_HAVE_CPLEX)
    return Solver::CPLEX;
#else
    fprintf(stderr, "Error: no solver back-end available in this build.\n");
    std::exit(1);
#endif
}

const char* solver_cli_name(Solver solver)
{
    switch (solver) {
        case Solver::GUROBI: return "grb";
        case Solver::CPLEX:  return "cpx";
        default:             return "unknown";
    }
}

const char* solver_display_name(Solver solver)
{
    switch (solver) {
        case Solver::GUROBI: return "Gurobi";
        case Solver::CPLEX:  return "CPLEX";
        default:             return "Unknown";
    }
}

std::string available_solvers_cli()
{
    std::string out;
#ifdef BPPS_HAVE_GUROBI
    out += "grb";
#endif
#ifdef BPPS_HAVE_CPLEX
    if (!out.empty()) out += ", ";
    out += "cpx";
#endif
    return out.empty() ? "none" : out;
}

SolveResult solve_model(Solver solver,
                        const std::string& model_name,
                        const Instance& I,
                        const Graph& g,
                        double tlim,
                        const std::string& lp_out,
                        bool solve_lp,
                        SolveOptions options)
{
    switch (solver) {
        case Solver::GUROBI:
#ifdef BPPS_HAVE_GUROBI
            return solve_model_gurobi(model_name,
                                      I, g, tlim, lp_out, solve_lp, options);
#else
            fprintf(stderr,
                    "Error: solver 'grb' is not available in this build. Available: %s\n",
                    available_solvers_cli().c_str());
            std::exit(1);
#endif
        case Solver::CPLEX:
#ifdef BPPS_HAVE_CPLEX
            return solve_model_cplex(model_name,
                                     I, g, tlim, lp_out, solve_lp, options);
#else
            fprintf(stderr,
                    "Error: solver 'cpx' is not available in this build. Available: %s\n",
                    available_solvers_cli().c_str());
            std::exit(1);
#endif
        default:
            fprintf(stderr, "Error: unknown solver.\n");
            std::exit(1);
    }
}

SolveResult solve_natural_model(Solver solver,
                                const std::string& model_name,
                                const Instance& I,
                                int num_bins,
                                double tlim,
                                const std::string& lp_out,
                                bool solve_lp,
                                SolveOptions options)
{
    switch (solver) {
        case Solver::GUROBI:
#ifdef BPPS_HAVE_GUROBI
            return solve_natural_gurobi(model_name,
                                        I, num_bins, tlim, lp_out, solve_lp, options);
#else
            fprintf(stderr,
                    "Error: solver 'grb' is not available in this build. Available: %s\n",
                    available_solvers_cli().c_str());
            std::exit(1);
#endif
        case Solver::CPLEX:
#ifdef BPPS_HAVE_CPLEX
            return solve_natural_cplex(model_name,
                                       I, num_bins, tlim, lp_out, solve_lp, options);
#else
            fprintf(stderr,
                    "Error: solver 'cpx' is not available in this build. Available: %s\n",
                    available_solvers_cli().c_str());
            std::exit(1);
#endif
        default:
            fprintf(stderr, "Error: unknown solver.\n");
            std::exit(1);
    }
}
