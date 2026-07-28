/**
 * natural.cpp — natural ILP formulation for the BPPS.
 */

#include "natural.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std;
using Clock = chrono::high_resolution_clock;
using Sec   = chrono::duration<double>;

// Per-class bin-packing heuristics.

namespace {

// Each heuristic returns bins of global item indices.

static vector<vector<int>> next_fit_assign(
    const vector<int>& items, const vector<int>& weights, int capacity)
{
    if (items.empty()) return {};
    vector<vector<int>> bins(1);
    int remaining = capacity;
    for (int k = 0; k < (int)items.size(); ++k) {
        int w = weights[k];
        if (w > remaining) {
            bins.emplace_back();
            remaining = capacity;
        }
        bins.back().push_back(items[k]);
        remaining -= w;
    }
    return bins;
}

static vector<vector<int>> first_fit_assign(
    const vector<int>& items, const vector<int>& weights, int capacity)
{
    vector<vector<int>> bins;
    vector<int> remaining;
    for (int k = 0; k < (int)items.size(); ++k) {
        int w = weights[k];
        bool placed = false;
        for (int b = 0; b < (int)bins.size(); ++b) {
            if (remaining[b] >= w) {
                bins[b].push_back(items[k]);
                remaining[b] -= w;
                placed = true;
                break;
            }
        }
        if (!placed) {
            bins.push_back({items[k]});
            remaining.push_back(capacity - w);
        }
    }
    return bins;
}

static vector<vector<int>> best_fit_assign(
    const vector<int>& items, const vector<int>& weights, int capacity)
{
    vector<vector<int>> bins;
    vector<int> remaining;
    for (int k = 0; k < (int)items.size(); ++k) {
        int w = weights[k];
        int best_idx = -1, best_rem = capacity + 1;
        for (int b = 0; b < (int)bins.size(); ++b) {
            if (remaining[b] >= w && remaining[b] < best_rem) {
                best_rem = remaining[b];
                best_idx = b;
            }
        }
        if (best_idx >= 0) {
            bins[best_idx].push_back(items[k]);
            remaining[best_idx] -= w;
        } else {
            bins.push_back({items[k]});
            remaining.push_back(capacity - w);
        }
    }
    return bins;
}

// Keep the best result across next-, first-, and best-fit.
static vector<vector<int>> best_assign_for_ordering(
    const vector<int>& items, const vector<int>& weights, int capacity)
{
    auto a1 = next_fit_assign(items, weights, capacity);
    auto a2 = first_fit_assign(items, weights, capacity);
    auto a3 = best_fit_assign(items, weights, capacity);
    if (a1.size() <= a2.size() && a1.size() <= a3.size()) return a1;
    if (a2.size() <= a3.size()) return a2;
    return a3;
}

} // namespace


HeuristicSolution compute_heuristic_solution(const Instance& I)
{
    HeuristicSolution sol;
    sol.available = true;

    for (int c = 0; c < I.m; ++c) {
        if (I.cls[c].empty()) continue;

        const int cap = I.C - I.s[c];
        if (cap <= 0)
            throw runtime_error(
                "Cannot compute bin upper bound: class "
                + to_string(c) + " has setup weight >= bin capacity.");

        const auto& global_items = I.cls[c];
        const int K = (int)global_items.size();

        vector<int> weights;
        weights.reserve(K);
        for (int j : global_items) weights.push_back(I.wt[j]);

        vector<int> indices(K);
        iota(indices.begin(), indices.end(), 0);

        vector<int> perm_items(K), perm_weights(K);
        auto eval = [&]() -> vector<vector<int>> {
            for (int k = 0; k < K; ++k) {
                perm_items[k]   = global_items[indices[k]];
                perm_weights[k] = weights[indices[k]];
            }
            return best_assign_for_ordering(perm_items, perm_weights, cap);
        };

        // Non-increasing order first.
        sort(indices.begin(), indices.end(), [&](int a, int b) {
            return weights[a] > weights[b];
        });
        auto best = eval();

        mt19937 rng(42);
        for (int trial = 1; trial < 50; ++trial) {
            shuffle(indices.begin(), indices.end(), rng);
            auto result = eval();
            if (result.size() < best.size())
                best = std::move(result);
        }

        for (auto& bin : best) {
            sol.bins.push_back(std::move(bin));
            sol.obj_val += I.b + I.f[c];
        }
    }

    return sol;
}


#ifdef BPPS_HAVE_GUROBI
SolveResult solve_natural_gurobi(const string& model_name,
                                 const Instance& I,
                                 int num_bins,
                                 double tlim,
                                 const string& lp_out,
                                 bool solve_lp,
                                 SolveOptions options);
#endif

#ifdef BPPS_HAVE_CPLEX
SolveResult solve_natural_cplex(const string& model_name,
                                const Instance& I,
                                int num_bins,
                                double tlim,
                                const string& lp_out,
                                bool solve_lp,
                                SolveOptions options);
#endif


RunResult run_natural(Solver solver, const Instance& I, double tlim,
                      const string& lp_out, bool solve_lp,
                      SolveOptions options)
{
    auto t0 = Clock::now();

    int num_bins;
    if (options.add_bin_ub) {
        if (options.heur_sol != nullptr && options.heur_sol->available) {
            num_bins = static_cast<int>(options.heur_sol->bins.size());
            printf("Bin upper bound (pre-computed): %d\n", num_bins);
        } else {
            printf("Computing bin upper bound... ");
            fflush(stdout);
            num_bins = compute_bin_upper_bound(I);
            printf("%d\n", num_bins);
        }
    } else {
        num_bins = I.n;
    }

    const int num_x_vars = I.n * num_bins;
    const int num_y_vars = I.m * num_bins;
    const int num_z_vars = num_bins;
    const int total_vars = num_x_vars + num_y_vars + num_z_vars;

    printf("Model    : Natural ILP  "
           "(B=%d%s, x-vars=%d, y-vars=%d, z-vars=%d, total=%d)\n\n",
           num_bins,
           options.add_bin_ub ? " [bin-ub]" : "",
           num_x_vars, num_y_vars, num_z_vars, total_vars);

    const double t_build = Sec(Clock::now() - t0).count();

    const SolveResult sr = solve_natural_model(solver, "BPPS_Natural",
                                               I, num_bins, tlim,
                                               lp_out, solve_lp, options);

    const double total = Sec(Clock::now() - t0).count();
    printf("\nTotal wall time: %.4f s\n", total);

    // `nodes` represents the number of bins for reporting purposes.
    return RunResult{num_bins, 0, t_build, sr, total};
}
