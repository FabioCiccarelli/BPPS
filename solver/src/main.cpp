/**
 * main.cpp — BPPS solver
 *
 * Usage:
 *   bpps <instance> <time_limit_sec> [options]
 *
 * Options:
 *   --model arcflow|natural   Select formulation (default: arcflow)
 *   --add-mcis                Add minimum class inequalities
 *   --add-mbi                 Add minimum bin inequality
 *   --bin-ub                  Use heuristic binUB as B (natural only)
 *   --warm-start              Use heuristic solution as MIP warm start (both models)
 *   --solver grb              Use Gurobi (default)
 *   --solver cpx              Use CPLEX
 *   --lp <file.lp>            Write the LP relaxation to file before solving
 *   --solve-lp                Solve LP relaxation (continuous variables)
 *   --results <file>          Append results to file (default: results.txt)
 *   --save-sol                Save the best integer solution to a .sol file
 *   --sol-dir <dir>           Directory for the .sol file (default: current dir)
 *
 * Examples:
 *   bpps ../instances/toy_small.sbpp 60
 *   bpps ../instances/toy_small.sbpp 60 --model natural --bin-ub
 *   bpps ../instances/toy_small.sbpp 60 --model natural --add-mcis --add-mbi
 *   bpps ../instances/toy_small.sbpp 60 --warm-start
 *   bpps ../instances/toy_small.sbpp 60 --model natural --bin-ub --warm-start
 *   bpps ../instances/toy_small.sbpp 60 --solver cpx --lp out.lp
 *   bpps ../instances/toy_small.sbpp 60 --add-mcis --add-mbi --solve-lp
 *   bpps ../instances/toy_small.sbpp 60 --save-sol --sol-dir /tmp/solutions
 */

#include "arcflow.h"
#include "instance.h"
#include "natural.h"
#include "solver.h"
#include <climits>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <sys/stat.h>

static void print_run_summary(const RunResult& rr)
{
    const SolveResult& sr = rr.solve;

    printf("\nSolver stats:\n");
    printf("  Variables   : %d\n",  sr.num_vars);
    printf("  Constraints : %d\n",  sr.num_constrs);
    printf("  Nodes       : %lld\n", sr.nodes_explored);

    if (!std::isnan(sr.root_dual))
        printf("  Root dual   : %.6f\n", sr.root_dual);
    else
        printf("  Root dual   : n.d.\n");

    const SolutionStats& s = sr.sol_stats;
    if (!s.available) {
        printf("\nSolution stats: n.d.  (no feasible integer solution)\n");
        return;
    }

    printf("\nSolution stats:\n");
    printf("  Open bins   : %d\n", s.num_bins);
    printf("  Items/bin   : min=%-4d  max=%-4d  avg=%.2f\n",
           s.items_min, s.items_max, s.items_avg);
    printf("  Classes/bin : min=%-4d  max=%-4d  avg=%.2f\n",
           s.classes_min, s.classes_max, s.classes_avg);
    printf("  Fill/bin    : min=%.2f%%  max=%.2f%%  avg=%.2f%%\n",
           s.fill_min, s.fill_max, s.fill_avg);
}

using namespace std;

// Command-line helpers.

static void usage(const char* argv0)
{
    fprintf(stderr,
        "Usage: %s <instance> <time_limit_sec> [options]\n"
        "Options:\n"
        "  --model arcflow|natural  Select formulation (default: arcflow)\n"
        "  --add-mcis               Add minimum class inequalities\n"
        "  --add-mbi                Add minimum bin inequality\n"
        "  --bin-ub                 Use heuristic binUB as B (natural only)\n"
        "  --warm-start             Use heuristic solution as MIP warm start\n"
        "  --solver grb|cpx         Select solver (default: first available build)\n"
        "  --lp <file.lp>           Write LP relaxation to file\n"
        "  --solve-lp               Solve LP relaxation (continuous variables)\n"
        "  --results <file>         Append results to file (default: results.txt)\n"
        "  --save-sol               Save best integer solution to <instance>.sol\n"
        "  --sol-dir <dir>          Directory for .sol file (default: current dir)\n",
        argv0);
}

static string get_arg(int& i, int argc, char** argv, const string& flag)
{
    if (i + 1 >= argc) {
        fprintf(stderr, "Error: %s requires an argument.\n", flag.c_str());
        exit(1);
    }
    return argv[++i];
}

// Results file helper.

static void write_results(const string& results_file,
                          const string& inst_name,
                          const string& model,
                          const string& solver_name,
                          const string& solve_type,
                          bool add_mcis,
                          bool add_mbi,
                          bool add_bin_ub,
                          bool warm_start,
                          long long bin_lb,
                          int bin_ub,
                          const Instance& I,
                          const RunResult& rr)
{
    // Check if file exists and is non-empty; if not, write header first.
    bool write_header = false;
    struct stat st;
    if (stat(results_file.c_str(), &st) != 0 || st.st_size == 0)
        write_header = true;

    FILE* f = fopen(results_file.c_str(), "a");
    if (!f) {
        fprintf(stderr, "Warning: cannot open '%s' for appending results.\n",
                results_file.c_str());
        return;
    }

    if (write_header) {
        fprintf(f, "instance\tmodel\tsolver\ttype\tMCIs\tMBI\tuseBinUB\twarmStart\t"
                   "n\tm\tcapacity\tbinCost\t"
                   "binLB\tbinUB\t"
                   "afNodes\tafArcs\tbuildTime\tsolveTime\ttotalTime\t"
                   "status\tprimalBound\tdualBound\t"
                   "bbNodes\t"
                   "solBins\tminItems\tmaxItems\tavgItems\t"
                   "minClasses\tmaxClasses\tavgClasses\t"
                   "minFill\tmaxFill\tavgFill\n");
    }

    fprintf(f, "%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%d\t%d\t%d\t%d\t%lld\t%d\t"
               "%d\t%d\t%.4f\t%.4f\t%.4f\t"
               "%s\t",
            inst_name.c_str(),
            model.c_str(),
            solver_name.c_str(),
            solve_type.c_str(),
            add_mcis    ? "yes" : "no",
            add_mbi     ? "yes" : "no",
            add_bin_ub  ? "yes" : "no",
            warm_start  ? "yes" : "no",
            I.n, I.m, I.C, I.b,
            bin_lb, bin_ub,
            rr.nodes, rr.arcs,
            rr.build_time, rr.solve.solve_time, rr.total_time,
            rr.solve.status_str.c_str());

    if (!isnan(rr.solve.obj_val))
        fprintf(f, "%.6f\t", rr.solve.obj_val);
    else
        fprintf(f, "NA\t");

    if (!isnan(rr.solve.obj_bound))
        fprintf(f, "%.6f\t", rr.solve.obj_bound);
    else
        fprintf(f, "-1\t");


    fprintf(f, "%lld\t", rr.solve.nodes_explored);

    // LP runs and runs without an incumbent have no solution statistics.
    const SolutionStats& s = rr.solve.sol_stats;
    if (s.available) {
        fprintf(f, "%d\t%d\t%d\t%.4f\t%d\t%d\t%.4f\t%.4f\t%.4f\t%.4f\n",
                s.num_bins,
                s.items_min,   s.items_max,   s.items_avg,
                s.classes_min, s.classes_max, s.classes_avg,
                s.fill_min,    s.fill_max,    s.fill_avg);
    } else {
        fprintf(f, "NA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\tNA\n");
    }

    fclose(f);
}


static string basename_of(const string& path)
{
    auto pos = path.find_last_of("/\\");
    return (pos == string::npos) ? path : path.substr(pos + 1);
}


static string sol_path(const string& inst_path, const string& sol_dir)
{
    string base = basename_of(inst_path);
    auto dot = base.find_last_of('.');
    if (dot != string::npos)
        base = base.substr(0, dot);
    base += ".sol";
    return sol_dir.empty() ? base : sol_dir + "/" + base;
}

static void write_sol_file(const string& path,
                           int cost,
                           const SolutionDetail& detail)
{
    FILE* f = fopen(path.c_str(), "w");
    if (!f) {
        fprintf(stderr, "Warning: cannot write solution to '%s'.\n", path.c_str());
        return;
    }

    fprintf(f, "%d\t%d\n", cost, static_cast<int>(detail.bins.size()));
    for (int b = 0; b < static_cast<int>(detail.bins.size()); ++b) {
        const BinDetail& bin = detail.bins[b];
        fprintf(f, "bin_%d\t%d", b + 1, bin.capacity_used);
        for (int item : bin.items)
            fprintf(f, "\titem_%d", item + 1);
        fprintf(f, "\n");
    }

    fclose(f);
    printf("Solution written to %s\n", path.c_str());
}


int main(int argc, char** argv)
{
    if (argc < 3) { usage(argv[0]); return 1; }

    const string inst_path = argv[1];

    // Internal graph validation; no solver is required.
    for (int i = 2; i < argc; ++i) {
        if (string(argv[i]) == "--check-lift") {
            Instance Ic;
            try {
                Ic = parse_instance(inst_path);
            } catch (const exception& e) {
                fprintf(stderr, "Error: %s\n", e.what());
                return 1;
            }
            bool ok = false;
            printf("Instance : %s  (n=%d m=%d C=%d)\n",
                   inst_path.c_str(), Ic.n, Ic.m, Ic.C);
            printf("%s", check_direct_lifting(Ic, &ok).c_str());
            return ok ? 0 : 2;
        }
    }

    const double tlim      = stod(argv[2]);

    const Solver default_slv = default_solver();
    string solver_str   = solver_cli_name(default_slv);
    string model_str    = "arcflow";
    string lp_out       = "";
    bool   solve_lp     = false;
    bool   add_mcis     = false;
    bool   add_mbi      = false;
    bool   add_bin_ub   = false;
    bool   warm_start   = false;
    string results_file = "results.txt";
    bool   save_sol     = false;
    string sol_dir      = "";

    for (int i = 3; i < argc; ++i) {
        string arg = argv[i];

        if (arg == "--solver") {
            solver_str = get_arg(i, argc, argv, "--solver");
            if (solver_str != "grb" && solver_str != "cpx") {
                fprintf(stderr, "Error: unknown solver '%s'. "
                        "Choose 'grb' or 'cpx'.\n",
                        solver_str.c_str());
                return 1;
            }
        } else if (arg == "--model") {
            model_str = get_arg(i, argc, argv, "--model");
            if (model_str != "arcflow" && model_str != "natural") {
                fprintf(stderr, "Error: unknown model '%s'. "
                        "Choose 'arcflow' or 'natural'.\n",
                        model_str.c_str());
                return 1;
            }
        } else if (arg == "--lp") {
            lp_out = get_arg(i, argc, argv, "--lp");
        } else if (arg == "--solve-lp") {
            solve_lp = true;
        } else if (arg == "--add-mcis") {
            add_mcis = true;
        } else if (arg == "--add-mbi") {
            add_mbi = true;
        } else if (arg == "--bin-ub") {
            add_bin_ub = true;
        } else if (arg == "--warm-start") {
            warm_start = true;
        } else if (arg == "--results") {
            results_file = get_arg(i, argc, argv, "--results");
        } else if (arg == "--save-sol") {
            save_sol = true;
        } else if (arg == "--sol-dir") {
            sol_dir = get_arg(i, argc, argv, "--sol-dir");
        } else {
            fprintf(stderr, "Error: unknown option '%s'.\n", arg.c_str());
            usage(argv[0]);
            return 1;
        }
    }

    // --bin-ub is only meaningful for the natural formulation.
    if (add_bin_ub && model_str == "arcflow") {
        fprintf(stderr,
                "Warning: --bin-ub has no effect for the arc-flow model; ignoring.\n");
        add_bin_ub = false;
    }

    const Solver solver = (solver_str == "cpx") ? Solver::CPLEX : Solver::GUROBI;
    if (!solver_available(solver)) {
        fprintf(stderr,
                "Error: solver '%s' is not available in this build. Available: %s\n",
                solver_str.c_str(), available_solvers_cli().c_str());
        return 1;
    }

    Instance I;
    try {
        I = parse_instance(inst_path);
    } catch (const exception& e) {
        fprintf(stderr, "Error: %s\n", e.what());
        return 1;
    }

    // Bounds are reported for every run.
    const long long bin_lb  = compute_min_bin_lb(I);
    HeuristicSolution heur_sol = compute_heuristic_solution(I);
    const int bin_ub = static_cast<int>(heur_sol.bins.size());

    printf("Instance : %s\n", inst_path.c_str());
    printf("  n=%-4d  m=%-3d  C=%-6d  b=%d\n", I.n, I.m, I.C, I.b);
    printf("  binLB=%-4lld  binUB=%d\n", bin_lb, bin_ub);
    printf("  solver=%s\n", solver_display_name(solver));

    {
        bool any = add_mcis || add_mbi || add_bin_ub || warm_start;
        if (any) {
            printf("  extras=");
            bool first = true;
            if (add_mcis)    { printf("MCIs");                         first = false; }
            if (add_mbi)     { printf(first ? "MBI"        : " + MBI");        first = false; }
            if (add_bin_ub)  { printf(first ? "bin-ub"     : " + bin-ub");     first = false; }
            if (warm_start)  { printf(first ? "warm-start" : " + warm-start"); first = false; }
            printf("\n");
        }
    }

    // Report the heuristic used for the warm start.
    if (warm_start && heur_sol.available) {
        std::vector<int> item_class(I.n, -1);
        for (int c = 0; c < I.m; ++c)
            for (int j : I.cls[c]) item_class[j] = c;

        // Count class activations in the heuristic solution.
        std::vector<int> class_activations(I.m, 0);
        for (const auto& bin : heur_sol.bins)
            if (!bin.empty()) class_activations[item_class[bin.front()]]++;

        printf("\n  warm-start (heuristic):\n");
        printf("    bins used : %d\n", (int)heur_sol.bins.size());
        printf("    objective : %d\n", heur_sol.obj_val);
        printf("    class activations (bins per class):\n");
        for (int c = 0; c < I.m; ++c)
            if (class_activations[c] > 0)
                printf("      class %-3d : %d  (setup cost f=%d)\n",
                       c, class_activations[c], I.f[c]);
    }
    printf("\n");

    const string solve_type  = solve_lp ? "LP" : "ILP";
    const string inst_name   = basename_of(inst_path);
    SolveOptions opts;
    opts.add_mcis   = add_mcis;
    opts.add_mbi    = add_mbi;
    opts.add_bin_ub = add_bin_ub;
    opts.warm_start = warm_start;
    opts.heur_sol   = &heur_sol;

    RunResult rr;
    try {
        if (model_str == "natural") {
            rr = run_natural(solver, I, tlim, lp_out, solve_lp, opts);
        } else {
            rr = run_arcflow(solver, I, tlim, lp_out, solve_lp, opts);
        }
    } catch (const exception& e) {
        fprintf(stderr, "Error: %s\n", e.what());
        return 1;
    } catch (...) {
        fprintf(stderr, "Error: unexpected solver exception\n");
        return 1;
    }

    print_run_summary(rr);

    if (!solve_lp && rr.solve.sol_detail.available) {
        const int reported = static_cast<int>(std::round(rr.solve.obj_val));
        const VerifyResult vr = verify_solution(rr.solve.sol_detail, I, reported);
        printf("\nSolution verification:\n");
        if (vr.feasible) {
            printf("  Feasible    : YES\n");
            printf("  Computed obj: %d  (reported: %d)  match=%s\n",
                   vr.computed_obj, reported, vr.obj_match ? "YES" : "NO ***");
            if (!vr.obj_match)
                fprintf(stderr, "ERROR: objective mismatch — %s\n",
                        vr.infeas_reason.c_str());
        } else {
            fprintf(stderr, "ERROR: infeasible solution — %s\n",
                    vr.infeas_reason.c_str());
            printf("  Feasible    : NO  (see stderr for details)\n");
        }
    }

    if (save_sol && !solve_lp) {
        if (rr.solve.sol_detail.available) {
            const int cost = static_cast<int>(std::round(rr.solve.obj_val));
            write_sol_file(sol_path(inst_path, sol_dir), cost, rr.solve.sol_detail);
        } else {
            printf("--save-sol: no integer solution available, skipping.\n");
        }
    }

    write_results(results_file, inst_name, model_str, solver_str,
                  solve_type, add_mcis, add_mbi, add_bin_ub, warm_start,
                  bin_lb, bin_ub, I, rr);

    return 0;
}
