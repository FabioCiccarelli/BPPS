/**
 * solver_gurobi.cpp — Gurobi back-ends for solve_model() and solve_natural_model().
 */

#include "solver.h"
#include "gurobi_c++.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

// Captures the dual bound at the root node (node 0 of the B&B tree).
class BppCallback : public GRBCallback {
public:
    double root_dual   = std::numeric_limits<double>::quiet_NaN();
    bool   captured    = false;
    void callback() override {
        if (where == GRB_CB_MIPNODE && !captured) {
            if (getDoubleInfo(GRB_CB_MIPNODE_NODCNT) < 0.5) {
                root_dual = getDoubleInfo(GRB_CB_MIPNODE_OBJBND);
                captured  = true;
            }
        }
    }
};

using namespace std;

// Shared result extraction.

static SolveResult extract_gurobi_result(GRBModel& model, bool solve_lp)
{
    SolveResult sr;
    sr.solve_time    = model.get(GRB_DoubleAttr_Runtime);
    sr.obj_val       = nan("");
    sr.obj_bound     = nan("");
    try { sr.num_vars    = model.get(GRB_IntAttr_NumVars);    } catch (...) {}
    try { sr.num_constrs = model.get(GRB_IntAttr_NumConstrs); } catch (...) {}
    if (!solve_lp)
        try { sr.nodes_explored = static_cast<long long>(model.get(GRB_DoubleAttr_NodeCount)); } catch (...) {}

    const int gstatus = model.get(GRB_IntAttr_Status);

    switch (gstatus) {
        case GRB_LOADED:          sr.status_str = "Loaded";      break;
        case GRB_OPTIMAL:         sr.status_str = "Optimal";     break;
        case GRB_INFEASIBLE:      sr.status_str = "Infeasible";  break;
        case GRB_INF_OR_UNBD:     sr.status_str = "InfOrUnbd";   break;
        case GRB_UNBOUNDED:       sr.status_str = "Unbounded";   break;
        case GRB_CUTOFF:          sr.status_str = "CutOff";      break;
        case GRB_ITERATION_LIMIT: sr.status_str = "IterLimit";   break;
        case GRB_NODE_LIMIT:      sr.status_str = "NodeLimit";   break;
        case GRB_TIME_LIMIT:      sr.status_str = "TimeLimit";   break;
        case GRB_SOLUTION_LIMIT:  sr.status_str = "SolLimit";    break;
        case GRB_INTERRUPTED:     sr.status_str = "Interrupted"; break;
        case GRB_NUMERIC:         sr.status_str = "Numeric";     break;
        case GRB_SUBOPTIMAL:      sr.status_str = "SubOptimal";  break;
        default:                  sr.status_str = "Other";       break;
    }

    // Use SolCount as the authoritative check for a feasible solution.
    const bool has_sol = (model.get(GRB_IntAttr_SolCount) > 0);

    auto finite_val = [](double v) { return (fabs(v) < 1e50) ? v : nan(""); };

    if (has_sol) {
        try { sr.obj_val   = finite_val(model.get(GRB_DoubleAttr_ObjVal));   } catch (...) {}
        try { sr.obj_bound = finite_val(model.get(GRB_DoubleAttr_ObjBound)); } catch (...) {}
    } else if (gstatus == GRB_TIME_LIMIT || gstatus == GRB_OPTIMAL) {
        try { sr.obj_bound = finite_val(model.get(GRB_DoubleAttr_ObjBound)); } catch (...) {}
    }

    if (gstatus == GRB_OPTIMAL && isnan(sr.obj_bound))
        sr.obj_bound = sr.obj_val;

    if (gstatus == GRB_OPTIMAL) {
        printf("\nOPTIMAL   obj = %.6f\n", sr.obj_val);
    } else if (gstatus == GRB_TIME_LIMIT) {
        if (has_sol) {
            double gap = nan("");
            if (!solve_lp)
                try { gap = 100.0 * model.get(GRB_DoubleAttr_MIPGap); } catch (...) {}
            if (!solve_lp && !isnan(gap))
                printf("\nTIME LIMIT  obj = %.6f  bound = %.6f  gap = %.2f%%\n",
                       sr.obj_val, sr.obj_bound, gap);
            else
                printf("\nTIME LIMIT  obj = %.6f  bound = %.6f\n",
                       sr.obj_val, sr.obj_bound);
        } else {
            if (!isnan(sr.obj_bound))
                printf("\nTIME LIMIT  (no feasible solution found)  bound = %.6f\n",
                       sr.obj_bound);
            else
                printf("\nTIME LIMIT  (no feasible solution found)\n");
        }
    } else {
        printf("Solver status = %s  (no feasible solution found)\n",
               sr.status_str.c_str());
    }

    return sr;
}

// Arc-flow model.

SolveResult solve_model_gurobi(const string& model_name,
                               const Instance& I,
                               const Graph& g,
                               double tlim,
                               const string& lp_out,
                               bool solve_lp,
                               SolveOptions options)
{
    const int A = static_cast<int>(g.arcs.size());

    // The callback must outlive the model.
    BppCallback cb;

    GRBEnv env(true);
    env.set(GRB_IntParam_LogToConsole, 1);
    env.start();

    GRBModel model(env);
    model.set(GRB_StringAttr_ModelName, model_name);
    model.set(GRB_DoubleParam_TimeLimit, tlim);
    model.set(GRB_IntParam_Threads, 1);
    model.set(GRB_IntAttr_ModelSense, GRB_MINIMIZE);
    if (!solve_lp)
        model.set(GRB_DoubleParam_MIPGapAbs, 1.0 - 1e-6);

    const char vtype = solve_lp ? GRB_CONTINUOUS : GRB_INTEGER;

    vector<GRBVar> x(A);
    for (int i = 0; i < A; ++i) {
        const auto& arc = g.arcs[i];
        const double hi = (arc.ub >= 0) ? static_cast<double>(arc.ub) : GRB_INFINITY;
        x[i] = model.addVar(0.0, hi,
                            static_cast<double>(arc.cost),
                            vtype,
                            "x" + to_string(i));
    }
    model.update();

    if (!solve_lp) {
        for (int i = 0; i < A; ++i) {
            const auto& arc = g.arcs[i];
            if (arc.act_cls < 0)
                continue;
            const int priority = (arc.from == SOURCE) ? 20 : 10;
            x[i].set(GRB_IntAttr_BranchPriority, priority);
        }
    }

    // Flow conservation at every internal node
    for (int v = 2; v < g.N; ++v) {
        GRBLinExpr bal;
        for (int a : g.in[v])  bal += x[a];
        for (int a : g.out[v]) bal -= x[a];
        model.addConstr(bal == 0.0, "fc" + to_string(v));
    }

    // Demand constraints
    for (auto& [cw, aids] : g.item_arc_ids) {
        const int cls = cw.first, wt = cw.second;
        int cnt = 0;
        for (int j : I.cls[cls])
            if (I.wt[j] == wt) ++cnt;
        GRBLinExpr expr;
        for (int a : aids) expr += x[a];
        const string name = "dem_c" + to_string(cls) + "_w" + to_string(wt);
        model.addConstr(expr == cnt, name);
    }

    if (options.add_mcis) {
        const auto gamma = compute_min_class_activations(I);
        for (int c = 0; c < I.m; ++c) {
            if (gamma[c] <= 0)
                continue;
            GRBLinExpr expr;
            auto it = g.activation_arc_ids.find(c);
            if (it != g.activation_arc_ids.end()) {
                for (int a : it->second)
                    expr += x[a];
            }
            model.addConstr(expr >= static_cast<double>(gamma[c]),
                            "mci_c" + to_string(c));
        }
    }

    if (options.add_mbi) {
        const long long min_bins = compute_min_bin_lb(I);
        GRBLinExpr expr;
        for (int a : g.out[SOURCE])
            expr += x[a];
        model.addConstr(expr >= static_cast<double>(min_bins), "mbi");
    }

    if (!lp_out.empty()) {
        model.write(lp_out);
        printf("LP written to %s\n", lp_out.c_str());
    }

    // Warm start from heuristic solution
    if (!solve_lp && options.warm_start && options.heur_sol != nullptr &&
        options.heur_sol->available) {
        const auto flows = route_heuristic_solution(*options.heur_sol, g, I);
        if (!flows.empty()) {
            printf("[Warm start] Injecting arc-flow solution\n");
            // Use a complete MIP start.
            for (int i = 0; i < A; ++i)
                x[i].set(GRB_DoubleAttr_Start, static_cast<double>(flows[i]));
        } else {
            printf("[Warm start] Arc-flow routing failed, skipping\n");
        }
    }

    if (!solve_lp)
        model.setCallback(&cb);

    model.optimize();

    SolveResult sr = extract_gurobi_result(model, solve_lp);

    if (!solve_lp && cb.captured) {
        sr.root_dual = cb.root_dual;
    } else if (!solve_lp) {
        // Root LP was not completed; the dual bound from the solver is spurious.
        sr.obj_bound = std::numeric_limits<double>::quiet_NaN();
    } else if (solve_lp && !isnan(sr.obj_val)) {
        sr.root_dual = sr.obj_val;
    }

    if (!solve_lp && model.get(GRB_IntAttr_SolCount) > 0) {
        std::vector<double> flow(A);
        for (int i = 0; i < A; ++i)
            try { flow[i] = x[i].get(GRB_DoubleAttr_X); } catch (...) {}
        sr.sol_detail = decode_arcflow_solution(flow, g, I);
        sr.sol_stats  = compute_sol_stats(sr.sol_detail, I);
    }

    return sr;
}

// Natural formulation.

SolveResult solve_natural_gurobi(const string& model_name,
                                 const Instance& I,
                                 int num_bins,
                                 double tlim,
                                 const string& lp_out,
                                 bool solve_lp,
                                 SolveOptions options)
{
    const int n = I.n;
    const int m = I.m;
    const int B = num_bins;

    // Map each item to its class index.
    vector<int> item_class(n, -1);
    for (int c = 0; c < m; ++c)
        for (int i : I.cls[c])
            item_class[i] = c;

    // The callback must outlive the model.
    BppCallback cb;

    GRBEnv env(true);
    env.set(GRB_IntParam_LogToConsole, 1);
    env.start();

    GRBModel model(env);
    model.set(GRB_StringAttr_ModelName, model_name);
    model.set(GRB_DoubleParam_TimeLimit, tlim);
    model.set(GRB_IntParam_Threads, 1);
    model.set(GRB_IntAttr_ModelSense, GRB_MINIMIZE);
    if (!solve_lp)
        model.set(GRB_DoubleParam_MIPGapAbs, 1.0 - 1e-6);

    // Variable type: binary for ILP, continuous [0,1] for LP relaxation.
    const char vtype = solve_lp ? GRB_CONTINUOUS : GRB_BINARY;

    // x[i][b] = 1 if item i is packed into bin b  (objective coefficient 0)
    vector<vector<GRBVar>> x(n, vector<GRBVar>(B));
    for (int i = 0; i < n; ++i) {
        for (int b = 0; b < B; ++b) {
            x[i][b] = model.addVar(0.0, 1.0, 0.0, vtype,
                                   "x_" + to_string(i) + "_" + to_string(b));
        }
    }

    // y[c][b] = 1 if class c is active in bin b  (objective coefficient f[c])
    vector<vector<GRBVar>> y(m, vector<GRBVar>(B));
    for (int c = 0; c < m; ++c) {
        for (int b = 0; b < B; ++b) {
            y[c][b] = model.addVar(0.0, 1.0,
                                   static_cast<double>(I.f[c]),
                                   vtype,
                                   "y_" + to_string(c) + "_" + to_string(b));
        }
    }

    // z[b] = 1 if bin b is used  (objective coefficient I.b = bin opening cost)
    vector<GRBVar> z(B);
    for (int b = 0; b < B; ++b) {
        z[b] = model.addVar(0.0, 1.0,
                            static_cast<double>(I.b),
                            vtype,
                            "z_" + to_string(b));
    }

    model.update();

    // Assignment constraints: every item must be packed in exactly one bin.
    for (int i = 0; i < n; ++i) {
        GRBLinExpr expr;
        for (int b = 0; b < B; ++b)
            expr += x[i][b];
        model.addConstr(expr == 1.0, "assign_" + to_string(i));
    }

    // Capacity constraints: total weight in each bin cannot exceed C * z[b].
    for (int b = 0; b < B; ++b) {
        GRBLinExpr lhs;
        for (int i = 0; i < n; ++i)
            lhs += static_cast<double>(I.wt[i]) * x[i][b];
        for (int c = 0; c < m; ++c)
            lhs += static_cast<double>(I.s[c]) * y[c][b];
        model.addConstr(lhs <= static_cast<double>(I.C) * z[b],
                        "cap_" + to_string(b));
    }

    // Linking constraints: an item can only go into bin b if its class is active there.
    for (int i = 0; i < n; ++i) {
        const int c = item_class[i];
        for (int b = 0; b < B; ++b) {
            model.addConstr(x[i][b] <= y[c][b],
                            "link_i" + to_string(i) + "_b" + to_string(b));
        }
    }

    // Minimum Class Inequalities: each class must be active in at least gamma_c bins.
    if (options.add_mcis) {
        const auto gamma = compute_min_class_activations(I);
        for (int c = 0; c < m; ++c) {
            if (gamma[c] <= 0)
                continue;
            GRBLinExpr expr;
            for (int b = 0; b < B; ++b)
                expr += y[c][b];
            model.addConstr(expr >= static_cast<double>(gamma[c]),
                            "mci_c" + to_string(c));
        }
    }

    // Minimum Bin Inequality: at least lb bins must be used.
    if (options.add_mbi) {
        const long long lb = compute_min_bin_lb(I);
        GRBLinExpr expr;
        for (int b = 0; b < B; ++b)
            expr += z[b];
        model.addConstr(expr >= static_cast<double>(lb), "mbi");
    }

    if (!lp_out.empty()) {
        model.write(lp_out);
        printf("LP written to %s\n", lp_out.c_str());
    }

    // Warm start from heuristic solution
    if (!solve_lp && options.warm_start && options.heur_sol != nullptr &&
        options.heur_sol->available) {
        const auto& wsol = *options.heur_sol;
        const int Bh = std::min((int)wsol.bins.size(), B);
        printf("[Warm start] Injecting natural ILP solution\n");
        // Use a complete MIP start.
        for (int b = 0; b < B; ++b)
            z[b].set(GRB_DoubleAttr_Start, b < Bh ? 1.0 : 0.0);
        for (int i = 0; i < n; ++i)
            for (int b = 0; b < B; ++b)
                x[i][b].set(GRB_DoubleAttr_Start, 0.0);
        for (int c = 0; c < m; ++c)
            for (int b = 0; b < B; ++b)
                y[c][b].set(GRB_DoubleAttr_Start, 0.0);
        for (int b = 0; b < Bh; ++b) {
            for (int i : wsol.bins[b]) {
                x[i][b].set(GRB_DoubleAttr_Start, 1.0);
                y[item_class[i]][b].set(GRB_DoubleAttr_Start, 1.0);
            }
        }
    }

    if (!solve_lp)
        model.setCallback(&cb);

    model.optimize();

    SolveResult sr = extract_gurobi_result(model, solve_lp);

    if (!solve_lp && cb.captured) {
        sr.root_dual = cb.root_dual;
    } else if (!solve_lp) {
        // Root LP was not completed; the dual bound from the solver is spurious.
        sr.obj_bound = std::numeric_limits<double>::quiet_NaN();
    } else if (solve_lp && !isnan(sr.obj_val)) {
        sr.root_dual = sr.obj_val;
    }

    if (!solve_lp && model.get(GRB_IntAttr_SolCount) > 0) {
        std::vector<double> z_vals(B);
        std::vector<std::vector<double>> x_vals(n, std::vector<double>(B));
        std::vector<std::vector<double>> y_vals(m, std::vector<double>(B));
        for (int b = 0; b < B; ++b)  z_vals[b] = z[b].get(GRB_DoubleAttr_X);
        for (int i = 0; i < n; ++i)
            for (int b = 0; b < B; ++b)
                x_vals[i][b] = x[i][b].get(GRB_DoubleAttr_X);
        for (int c = 0; c < m; ++c)
            for (int b = 0; b < B; ++b)
                y_vals[c][b] = y[c][b].get(GRB_DoubleAttr_X);
        sr.sol_detail = decode_natural_solution(z_vals, x_vals, y_vals, B, I);
        sr.sol_stats  = compute_sol_stats(sr.sol_detail, I);
    }

    return sr;
}
