/**
 * solver_cplex.cpp — CPLEX Concert back-ends for solve_model() and solve_natural_model().
 */

#include "solver.h"
#include <ilcplex/ilocplex.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace std;

ILOSTLBEGIN   // CPLEX macro: enables standard-library naming

// Branch callback for the root dual bound. The solve is single-threaded.
class BppBranchCallback : public IloCplex::BranchCallbackI {
    double* p_root_dual;
    bool*   p_root_captured;
public:
    BppBranchCallback(IloEnv env, double* rd, bool* rc)
        : IloCplex::BranchCallbackI(env),
          p_root_dual(rd), p_root_captured(rc) {}

    IloCplex::CallbackI* duplicateCallback() const override {
        return new BppBranchCallback(getEnv(), p_root_dual, p_root_captured);
    }

    void main() override {
        if (!*p_root_captured) {
            *p_root_dual    = getObjValue();
            *p_root_captured = true;
        }
    }
};

// Shared result extraction.

static SolveResult extract_cplex_result(IloCplex& cplex, bool solved, bool solve_lp)
{
    SolveResult sr;
    sr.obj_val       = nan("");
    sr.obj_bound     = nan("");
    sr.solve_time    = cplex.getTime();
    sr.status_str    = "Other";
    sr.num_vars      = cplex.getNcols();
    sr.num_constrs   = cplex.getNrows();
    sr.nodes_explored = solve_lp ? 0LL : static_cast<long long>(cplex.getNnodes());

    auto cstatus = cplex.getStatus();
    if      (cstatus == IloAlgorithm::Optimal)               sr.status_str = "Optimal";
    else if (cstatus == IloAlgorithm::Feasible)              sr.status_str = "Feasible";
    else if (cstatus == IloAlgorithm::Infeasible)            sr.status_str = "Infeasible";
    else if (cstatus == IloAlgorithm::Unbounded)             sr.status_str = "Unbounded";
    else if (cstatus == IloAlgorithm::InfeasibleOrUnbounded) sr.status_str = "InfOrUnbd";
    else if (cstatus == IloAlgorithm::Error)                 sr.status_str = "Error";

    auto dstatus = cplex.getCplexStatus();
    if (dstatus == IloCplex::CplexStatus::AbortTimeLim)
        sr.status_str = "TimeLimit";

    if (solved) {
        sr.obj_val = cplex.getObjValue();
        try { sr.obj_bound = cplex.getBestObjValue(); } catch (...) {}
        if (isinf(sr.obj_bound))
            sr.obj_bound = sr.obj_val;
    } else {
        try {
            sr.obj_bound = cplex.getBestObjValue();
            if (isinf(sr.obj_bound))
                sr.obj_bound = nan("");
        } catch (...) {}
    }

    if (sr.status_str == "Optimal" && isnan(sr.obj_bound))
        sr.obj_bound = sr.obj_val;

    if (sr.status_str == "Optimal") {
        printf("\nOPTIMAL   obj = %.6f\n", sr.obj_val);
    } else if (sr.status_str == "TimeLimit") {
        if (!isnan(sr.obj_val))
            printf("\nTIME LIMIT  obj = %.6f  bound = %.6f\n",
                   sr.obj_val, sr.obj_bound);
        else
            printf("\nTIME LIMIT  (no feasible solution found)  bound = %.6f\n",
                   sr.obj_bound);
    } else {
        printf("Solver status = %s  (no feasible solution found)\n",
               sr.status_str.c_str());
    }

    return sr;
}

// Arc-flow model.

SolveResult solve_model_cplex(const string& model_name,
                              const Instance& I,
                              const Graph& g,
                              double tlim,
                              const string& lp_out,
                              bool solve_lp,
                              SolveOptions options)
{
    const int A = static_cast<int>(g.arcs.size());

    IloEnv env;
    SolveResult sr;
    sr.obj_val    = nan("");
    sr.obj_bound  = nan("");
    sr.solve_time = 0.0;
    sr.status_str = "Other";

    try {
        IloModel ilp_model(env);
        ilp_model.setName(model_name.c_str());

        // Variables
        IloNumVarArray x(env, A);
        for (int i = 0; i < A; ++i) {
            const auto& arc = g.arcs[i];
            const double hi = (arc.ub >= 0) ? static_cast<double>(arc.ub) : IloInfinity;
            if (solve_lp)
                x[i] = IloNumVar(env, 0.0, hi, ILOFLOAT,
                                 ("x" + to_string(i)).c_str());
            else
                x[i] = IloNumVar(env, 0.0, hi, ILOINT,
                                 ("x" + to_string(i)).c_str());
        }

        // Objective
        IloExpr obj_expr(env);
        for (int i = 0; i < A; ++i)
            if (g.arcs[i].cost != 0)
                obj_expr += static_cast<double>(g.arcs[i].cost) * x[i];
        ilp_model.add(IloMinimize(env, obj_expr));
        obj_expr.end();

        // Flow conservation at every internal node
        for (int v = 2; v < g.N; ++v) {
            IloExpr bal(env);
            for (int a : g.in[v])  bal += x[a];
            for (int a : g.out[v]) bal -= x[a];
            ilp_model.add(bal == 0.0);
            bal.end();
        }

        // Demand constraints
        for (auto& [cw, aids] : g.item_arc_ids) {
            const int cls = cw.first, wt = cw.second;
            int cnt = 0;
            for (int j : I.cls[cls])
                if (I.wt[j] == wt) ++cnt;
            IloExpr expr(env);
            for (int a : aids) expr += x[a];
            ilp_model.add(expr == cnt);
            expr.end();
        }

        if (options.add_mcis) {
            const auto gamma = compute_min_class_activations(I);
            for (int c = 0; c < I.m; ++c) {
                if (gamma[c] <= 0)
                    continue;
                IloExpr expr(env);
                auto it = g.activation_arc_ids.find(c);
                if (it != g.activation_arc_ids.end()) {
                    for (int a : it->second)
                        expr += x[a];
                }
                ilp_model.add(expr >= static_cast<double>(gamma[c]));
                expr.end();
            }
        }

        if (options.add_mbi) {
            const long long min_bins = compute_min_bin_lb(I);
            IloExpr expr(env);
            for (int a : g.out[SOURCE])
                expr += x[a];
            ilp_model.add(expr >= static_cast<double>(min_bins));
            expr.end();
        }

        IloCplex cplex(ilp_model);
        cplex.setParam(IloCplex::Param::TimeLimit, tlim);
        cplex.setParam(IloCplex::Param::Threads, 1);

        if (!solve_lp) {
            cplex.setParam(IloCplex::Param::MIP::Tolerances::AbsMIPGap, 1.0 - 1e-6);
            cplex.setParam(IloCplex::Param::MIP::Strategy::Search,
                           IloCplex::Traditional);
            cplex.setParam(IloCplex::Param::MIP::Strategy::Order, IloTrue);

            for (int i = 0; i < A; ++i) {
                const auto& arc = g.arcs[i];
                if (arc.act_cls < 0)
                    continue;
                const int priority = (arc.from == SOURCE) ? 20 : 10;
                cplex.setPriority(x[i], priority);
            }
        }

        if (!lp_out.empty()) {
            cplex.exportModel(lp_out.c_str());
            printf("LP written to %s\n", lp_out.c_str());
        }

        // Warm start from heuristic solution
        if (!solve_lp && options.warm_start && options.heur_sol != nullptr &&
            options.heur_sol->available) {
            const auto flows = route_heuristic_solution(*options.heur_sol, g, I);
            if (!flows.empty()) {
                printf("[Warm start] Injecting arc-flow solution\n");
                // Use a complete MIP start.
                IloNumVarArray sv(env);
                IloNumArray    sv_vals(env);
                for (int i = 0; i < A; ++i) {
                    sv.add(x[i]);
                    sv_vals.add(static_cast<double>(flows[i]));
                }
                cplex.addMIPStart(sv, sv_vals, IloCplex::MIPStartAuto,
                                  "heuristic_start");
                sv.end();
                sv_vals.end();
            } else {
                printf("[Warm start] Arc-flow routing failed, skipping\n");
            }
        }

        double root_dual    = std::numeric_limits<double>::quiet_NaN();
        bool   root_captured = false;
        if (!solve_lp) {
            cplex.use(new BppBranchCallback(env, &root_dual, &root_captured));
        }

        const bool solved = cplex.solve();
        sr = extract_cplex_result(cplex, solved, solve_lp);

        if (!solve_lp && root_captured) {
            sr.root_dual = root_dual;
        } else if (!solve_lp) {
            // Root LP was not completed; the dual bound from the solver is spurious.
            sr.obj_bound = std::numeric_limits<double>::quiet_NaN();
        } else if (solve_lp && !isnan(sr.obj_val)) {
            sr.root_dual = sr.obj_val;
        }

        if (!solve_lp && !isnan(sr.obj_val)) {
            std::vector<double> flow(A);
            for (int i = 0; i < A; ++i)
                flow[i] = cplex.getValue(x[i]);
            sr.sol_detail = decode_arcflow_solution(flow, g, I);
            sr.sol_stats  = compute_sol_stats(sr.sol_detail, I);
        }

    } catch (IloException& e) {
        fprintf(stderr, "CPLEX exception: %s\n", e.getMessage());
        sr.status_str = "Error";
    }

    env.end();
    return sr;
}

// Natural formulation.

SolveResult solve_natural_cplex(const string& model_name,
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

    IloEnv env;
    SolveResult sr;
    sr.obj_val    = nan("");
    sr.obj_bound  = nan("");
    sr.solve_time = 0.0;
    sr.status_str = "Other";

    try {
        IloModel ilp_model(env);
        ilp_model.setName(model_name.c_str());

        // Variable type: boolean for ILP, continuous [0,1] for LP relaxation.
        const IloNumVar::Type vtype = solve_lp ? ILOFLOAT : ILOBOOL;

        // x[i][b] = 1 if item i is packed into bin b  (objective coefficient 0)
        vector<vector<IloNumVar>> x(n, vector<IloNumVar>(B));
        for (int i = 0; i < n; ++i) {
            for (int b = 0; b < B; ++b) {
                x[i][b] = IloNumVar(env, 0.0, 1.0, vtype,
                                    ("x_" + to_string(i) + "_" + to_string(b)).c_str());
            }
        }

        // y[c][b] = 1 if class c is active in bin b
        vector<vector<IloNumVar>> y(m, vector<IloNumVar>(B));
        for (int c = 0; c < m; ++c) {
            for (int b = 0; b < B; ++b) {
                y[c][b] = IloNumVar(env, 0.0, 1.0, vtype,
                                    ("y_" + to_string(c) + "_" + to_string(b)).c_str());
            }
        }

        // z[b] = 1 if bin b is used
        vector<IloNumVar> z(B);
        for (int b = 0; b < B; ++b) {
            z[b] = IloNumVar(env, 0.0, 1.0, vtype,
                             ("z_" + to_string(b)).c_str());
        }

        // Objective: min Σ_b ( I.b * z[b] + Σ_c f[c] * y[c][b] )
        IloExpr obj_expr(env);
        for (int b = 0; b < B; ++b) {
            obj_expr += static_cast<double>(I.b) * z[b];
            for (int c = 0; c < m; ++c)
                obj_expr += static_cast<double>(I.f[c]) * y[c][b];
        }
        ilp_model.add(IloMinimize(env, obj_expr));
        obj_expr.end();

        // Assignment constraints: every item must be packed in exactly one bin
        for (int i = 0; i < n; ++i) {
            IloExpr expr(env);
            for (int b = 0; b < B; ++b)
                expr += x[i][b];
            ilp_model.add(expr == 1.0);
            expr.end();
        }

        // Capacity constraints: total weight in each bin cannot exceed C * z[b].
        for (int b = 0; b < B; ++b) {
            IloExpr lhs(env);
            for (int i = 0; i < n; ++i)
                lhs += static_cast<double>(I.wt[i]) * x[i][b];
            for (int c = 0; c < m; ++c)
                lhs += static_cast<double>(I.s[c]) * y[c][b];
            ilp_model.add(lhs <= static_cast<double>(I.C) * z[b]);
            lhs.end();
        }

        // Linking constraints: an item can only go into bin b if its class is active there.
        for (int i = 0; i < n; ++i) {
            const int c = item_class[i];
            for (int b = 0; b < B; ++b) {
                ilp_model.add(x[i][b] <= y[c][b]);
            }
        }

        // Minimum Class Inequalities: each class must be active in at least gamma_c bins.
        if (options.add_mcis) {
            const auto gamma = compute_min_class_activations(I);
            for (int c = 0; c < m; ++c) {
                if (gamma[c] <= 0)
                    continue;
                IloExpr expr(env);
                for (int b = 0; b < B; ++b)
                    expr += y[c][b];
                ilp_model.add(expr >= static_cast<double>(gamma[c]));
                expr.end();
            }
        }

        // Minimum Bin Inequality: at least lb bins must be used.
        if (options.add_mbi) {
            const long long lb = compute_min_bin_lb(I);
            IloExpr expr(env);
            for (int b = 0; b < B; ++b)
                expr += z[b];
            ilp_model.add(expr >= static_cast<double>(lb));
            expr.end();
        }

        IloCplex cplex(ilp_model);
        cplex.setParam(IloCplex::Param::TimeLimit, tlim);
        cplex.setParam(IloCplex::Param::Threads, 1);
        if (!solve_lp)
            cplex.setParam(IloCplex::Param::MIP::Tolerances::AbsMIPGap, 1.0 - 1e-6);

        if (!lp_out.empty()) {
            cplex.exportModel(lp_out.c_str());
            printf("LP written to %s\n", lp_out.c_str());
        }

        // Warm start from heuristic solution
        if (!solve_lp && options.warm_start && options.heur_sol != nullptr &&
            options.heur_sol->available) {
            const auto& wsol = *options.heur_sol;
            const int Bh = std::min((int)wsol.bins.size(), B);
            printf("[Warm start] Injecting natural ILP solution\n");
            // Use a complete MIP start.
            std::vector<int> item_bin(n, -1);
            std::vector<int> bin_class(Bh, -1);
            for (int b = 0; b < Bh; ++b)
                for (int i : wsol.bins[b]) {
                    item_bin[i]  = b;
                    bin_class[b] = item_class[i];
                }
            IloNumVarArray sv(env);
            IloNumArray    sv_vals(env);
            for (int b = 0; b < B; ++b) {
                sv.add(z[b]);
                sv_vals.add(b < Bh ? 1.0 : 0.0);
            }
            for (int i = 0; i < n; ++i)
                for (int b = 0; b < B; ++b) {
                    sv.add(x[i][b]);
                    sv_vals.add(item_bin[i] == b ? 1.0 : 0.0);
                }
            for (int c = 0; c < m; ++c)
                for (int b = 0; b < B; ++b) {
                    sv.add(y[c][b]);
                    sv_vals.add((b < Bh && bin_class[b] == c) ? 1.0 : 0.0);
                }
            cplex.addMIPStart(sv, sv_vals, IloCplex::MIPStartAuto, "heuristic_start");
            sv.end();
            sv_vals.end();
        }

        double root_dual     = std::numeric_limits<double>::quiet_NaN();
        bool   root_captured = false;
        if (!solve_lp) {
            cplex.use(new BppBranchCallback(env, &root_dual, &root_captured));
        }

        const bool solved = cplex.solve();
        sr = extract_cplex_result(cplex, solved, solve_lp);

        if (!solve_lp && root_captured) {
            sr.root_dual = root_dual;
        } else if (!solve_lp) {
            // Root LP was not completed; the dual bound from the solver is spurious.
            sr.obj_bound = std::numeric_limits<double>::quiet_NaN();
        } else if (solve_lp && !isnan(sr.obj_val)) {
            sr.root_dual = sr.obj_val;
        }

        if (!solve_lp && !isnan(sr.obj_val)) {
            std::vector<double> z_vals(B);
            std::vector<std::vector<double>> x_vals(n, std::vector<double>(B));
            std::vector<std::vector<double>> y_vals(m, std::vector<double>(B));
            for (int b = 0; b < B; ++b)  z_vals[b] = cplex.getValue(z[b]);
            for (int i = 0; i < n; ++i)
                for (int b = 0; b < B; ++b)
                    x_vals[i][b] = cplex.getValue(x[i][b]);
            for (int c = 0; c < m; ++c)
                for (int b = 0; b < B; ++b)
                    y_vals[c][b] = cplex.getValue(y[c][b]);
            sr.sol_detail = decode_natural_solution(z_vals, x_vals, y_vals, B, I);
            sr.sol_stats  = compute_sol_stats(sr.sol_detail, I);
        }

    } catch (IloException& e) {
        fprintf(stderr, "CPLEX exception: %s\n", e.getMessage());
        sr.status_str = "Error";
    }

    env.end();
    return sr;
}
