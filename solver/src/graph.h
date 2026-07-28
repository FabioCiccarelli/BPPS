#pragma once
#include "instance.h"
#include <limits>
#include <map>
#include <utility>
#include <vector>

// Reserved node identifiers.
static constexpr int SOURCE = 0;
static constexpr int SINK   = 1;


struct Arc {
    int from, to, cost;
    int item_cls, item_wt;  ///< ≥0 for item arcs; -1 otherwise
    int ub;                  ///< upper bound on flow; -1 = unbounded (GRB_INFINITY)
    int act_cls;             ///< ≥0 for arcs that activate class act_cls; -1 otherwise
};

struct Graph {
    int N;                          ///< total nodes (SOURCE=0, SINK=1, internal ≥2)
    std::vector<Arc> arcs;
    std::vector<std::vector<int>> out;   ///< out[v] = arc indices leaving v
    std::vector<std::vector<int>> in;    ///< in[v]  = arc indices entering v
    /// item arc indices grouped by (class, weight) for demand constraints
    std::map<std::pair<int,int>, std::vector<int>> item_arc_ids;
    /// activation arc indices grouped by activated class for MCI constraints
    std::map<int, std::vector<int>> activation_arc_ids;
};

#include <string>


struct SolutionStats {
    bool   available   = false;
    int    num_bins    = 0;
    int    items_min   = 0, items_max   = 0;
    double items_avg   = 0.0;
    int    classes_min = 0, classes_max = 0;
    double classes_avg = 0.0;
    double fill_min    = 0.0, fill_max    = 0.0, fill_avg    = 0.0;
};

/// Items assigned to one bin.
struct BinDetail {
    int capacity_used = 0;
    std::vector<int> items;
};

/// Decoded integer solution.
struct SolutionDetail {
    bool available = false;
    std::vector<BinDetail> bins;
};

/// Heuristic solution used as an optional warm start.
struct HeuristicSolution {
    bool available = false;
    std::vector<std::vector<int>> bins;  ///< bins[b] = global item indices
    int obj_val = 0;                     ///< total cost of this solution
};

struct SolveResult {
    std::string status_str;   ///< solver-agnostic status ("Optimal", "TimeLimit", …)
    double obj_val;           ///< best objective value (NaN if no solution)
    double obj_bound;         ///< best bound (NaN if unavailable)
    double solve_time;        ///< solver runtime (seconds)
    int       num_vars      = 0;
    int       num_constrs   = 0;
    long long nodes_explored = 0;
    double    root_dual     = std::numeric_limits<double>::quiet_NaN();
    SolutionStats  sol_stats;
    SolutionDetail sol_detail;
};

struct RunResult {
    int    nodes, arcs;
    double build_time;   ///< graph construction wall time (seconds)
    SolveResult solve;
    double total_time;   ///< total wall time (seconds)
};

/// Solution feasibility and objective check.
struct VerifyResult {
    bool feasible     = false;  ///< true iff all capacity and coverage constraints hold
    int  computed_obj = 0;      ///< objective recomputed from SolutionDetail
    bool obj_match    = false;  ///< computed_obj == reported_obj (only valid when feasible)
    std::string infeas_reason;  ///< non-empty iff !feasible
};
