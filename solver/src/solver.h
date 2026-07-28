#pragma once
#include "graph.h"
#include "instance.h"
#include <string>


enum class Solver { GUROBI, CPLEX };

struct SolveOptions {
    bool add_mcis   = false;
    bool add_mbi    = false;
    bool add_bin_ub = false;              ///< only used by the natural ILP formulation
    bool warm_start = false;              ///< inject heur_sol as MIP start (both models)
    const HeuristicSolution* heur_sol = nullptr;  ///< pre-computed heuristic solution
};

std::vector<long long> compute_min_class_activations(const Instance& I);
long long compute_min_bin_lb(const Instance& I);

/// Converts a heuristic solution into an arc-flow warm start.
std::vector<int> route_heuristic_solution(const HeuristicSolution& sol,
                                          const Graph& g,
                                          const Instance& I);

/// Decode an integer arc-flow solution into full per-bin item assignments.
SolutionDetail decode_arcflow_solution(const std::vector<double>& flow,
                                       const Graph& g,
                                       const Instance& I);

/// Decode a natural ILP solution into full per-bin item assignments.
SolutionDetail decode_natural_solution(const std::vector<double>& z_vals,
                                       const std::vector<std::vector<double>>& x_vals,
                                       const std::vector<std::vector<double>>& y_vals,
                                       int num_bins, const Instance& I);

/// Computes per-bin statistics from a decoded solution.
SolutionStats compute_sol_stats(const SolutionDetail& detail, const Instance& I);

/// Checks item coverage, capacity, and the reported objective.
VerifyResult verify_solution(const SolutionDetail& detail,
                              const Instance& I,
                              int reported_obj);

bool solver_available(Solver solver);
Solver default_solver();
const char* solver_cli_name(Solver solver);
const char* solver_display_name(Solver solver);
std::string available_solvers_cli();

// Solves the arc-flow ILP or LP relaxation.

SolveResult solve_model(Solver solver,
                        const std::string& model_name,
                        const Instance& I,
                        const Graph& g,
                        double tlim,
                        const std::string& lp_out,
                        bool solve_lp,
                        SolveOptions options = {});

// Solves the natural ILP or LP relaxation.

SolveResult solve_natural_model(Solver solver,
                                const std::string& model_name,
                                const Instance& I,
                                int num_bins,
                                double tlim,
                                const std::string& lp_out,
                                bool solve_lp,
                                SolveOptions options = {});
