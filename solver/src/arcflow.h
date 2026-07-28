#pragma once

#include "graph.h"
#include "instance.h"
#include "solver.h"

#include <string>

/**
 * Builds the BPPS arc-flow graph used by the solver.
 */
Graph build_graph_arcflow(const Instance& I);

/**
 * Internal validation helper. Sets `ok` when provided.
 */
std::string check_direct_lifting(const Instance& I, bool* ok = nullptr);

SolveResult solve_arcflow(Solver solver, const Instance& I, const Graph& g,
                          double tlim, const std::string& lp_out,
                          bool solve_lp, SolveOptions options);

RunResult run_arcflow(Solver solver, const Instance& I, double tlim,
                      const std::string& lp_out, bool solve_lp,
                      SolveOptions options);
