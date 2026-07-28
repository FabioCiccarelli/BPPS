#pragma once

#include "graph.h"
#include "instance.h"
#include "solver.h"

#include <string>

/**
 * Builds a feasible per-class packing for an upper bound and warm start.
 */
HeuristicSolution compute_heuristic_solution(const Instance& I);

/// Returns the heuristic bin-count upper bound.
inline int compute_bin_upper_bound(const Instance& I) {
    return static_cast<int>(compute_heuristic_solution(I).bins.size());
}

/**
 * Builds and solves the natural ILP or its LP relaxation.
 */
RunResult run_natural(Solver solver, const Instance& I, double tlim,
                      const std::string& lp_out, bool solve_lp,
                      SolveOptions options);
