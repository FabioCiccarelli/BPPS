# Solver documentation

This repository contains the implementation of two formulations for the Bin Packing Problem with Setups
(BPPS):

- the `arcflow` formulation (default): the arc-flow model, as described in the paper below.
- the `natural` formulation: the natural assignment model using item, class-activation, and bin-use variables.

The implementation is associated with:

> **The Bin Packing Problem with Setups: Formulation, Structural Properties and Computational Insights**  
> R. Baldacci, F. Ciccarelli, S. Coniglio, V. Dose and F. Furini.  
> [Read the article](https://arxiv.org/abs/2509.10075)

## Requirements

- CMake 3.16 or later
- A C++17 compiler
- Gurobi and/or IBM ILOG CPLEX, including the C++ API

The solver license must be configured according to the selected solver's
installation instructions.

## Build

Clone the repository and enter it:

```bash
git clone https://github.com/FabioCiccarelli/BPPS.git
cd BPPS
```

### Gurobi

Set `GUROBI_HOME` to the Gurobi `linux64` directory, then configure and build:

```bash
export GUROBI_HOME=/path/to/gurobi/linux64
cmake -S . -B build
cmake --build build -j
```

The same path can be passed directly to CMake:

```bash
cmake -S . -B build -DGUROBI_HOME=/path/to/gurobi/linux64
cmake --build build -j
```

### CPLEX

Enable CPLEX explicitly and provide the CPLEX Studio root:

```bash
cmake -S . -B build \
  -DBPPS_WITH_GUROBI=OFF \
  -DBPPS_WITH_CPLEX=ON \
  -DCPLEX_STUDIO_HOME=/path/to/CPLEX_Studio
cmake --build build -j
```

To compile both backends, keep Gurobi enabled and add
`-DBPPS_WITH_CPLEX=ON -DCPLEX_STUDIO_HOME=/path/to/CPLEX_Studio` to the Gurobi
configuration command.

The executable is `build/bpps`.

## Run

```bash
./build/bpps <instance> <time_limit_sec> [options]
```

For example, solve the included instance with the arc-flow formulation for one
minute:

```bash
./build/bpps ../data/example_1a.txt 60 --model arcflow
```

Use the natural formulation with the same instance:

```bash
./build/bpps ../data/example_1a.txt 60 --model natural
```

If both backends were built, select one with `--solver`:

```bash
./build/bpps ../data/example_1a.txt 60 --model arcflow --solver grb
./build/bpps ../data/example_1a.txt 60 --model natural --solver cpx
```

### Options

- `--model arcflow|natural`: formulation to solve; `arcflow` is the default.
- `--solver grb|cpx`: solver backend; defaults to the available backend.
- `--solve-lp`: solve the LP relaxation.
- `--lp <file.lp>`: write the model to an LP file.
- `--add-mcis`: add minimum class inequalities.
- `--add-mbi`: add the minimum bin inequality.
- `--bin-ub`: use the heuristic bin upper bound in the natural formulation.
- `--warm-start`: use the heuristic solution as a MIP start.
- `--results <file>`: append a row of results to a TSV file. The default is
  `results.txt`.
- `--save-sol`: save the best integer solution.
- `--sol-dir <dir>`: directory for saved solution files.

`--bin-ub` applies only to the natural formulation. The result file includes
the formulation, solver status, bounds, timing, and solution statistics.
