# BPPS Instance Data

This directory contains the benchmark instances, computational results, and best known solutions for the Bin Packing Problem with Setups (BPPS).

## 📁 Directory Contents

- **`instances/`**: All BPPS instance files (576 random instances + 36 real-world instances)
- **`computational_results.xlsx`**: Instance-wise computational results — see [Computational Results](#-computational-results) below
- **`bestSol/`**: Best known solutions and optimality status — see [Best Known Solutions](#-best-known-solutions-bestsol) below
- **`example_1a.txt`**: Example instance corresponding to the illustrative instance shown in Figure 1a of the paper
- **`example_1b.txt`**: Example instance corresponding to the illustrative instance shown in Figure 1b of the paper

> **Note:** at present this directory ships only `bestSol/` and `computational_results.xlsx`. The `instances/` folder (576 random + 36 real-world instance files) will be added in a follow-up commit; the naming conventions below already describe its expected content.

<br>

## 🏷️ Random instance Naming Convention

Random instance files follow the structured naming pattern:
```
bpps_d{capacity}n{items}m{classes}w{min}_{max}s{min}_{max}f{flag}_seed{value}.txt
```

### Parameter Breakdown:
- **`d{capacity}`**: Bin capacity value
- **`n{items}`**: Number of items in the instance
- **`m{classes}`**: Number of item classes
- **`w{min}_{max}`**: Item weight range [min, max] as percentage of capacity
- **`s{min}_{max}`**: Setup weight range [min, max] as percentage of capacity
- **`f{flag}`**: Setup cost configuration
  - `f0` = no setup costs (only setup weights)
  - `f1` = with setup costs
- **`seed{value}`**: Random seed used for instance generation (currently always `0` for this dataset)

### Example:
`bpps_d10000n100m10w100_3000s100_1000f0_seed0.txt`
- Bin capacity: 10000
- No. items: 100
- No. classes: 10
- Item weights: 1-30% of capacity (100-3000)
- Setup weights: 1-10% of capacity (100-1000)
- No bin-setup costs (f0)
- Random seed: 0

<br>

## 🏷️ Real-world instance Naming Convention

Real-world instance files follow the pattern:
```
rw{Family}{NN}n{N}f{F}.dat
```

### Parameter Breakdown:
- **`{Family}`**: Instance family — `E`, `G`, or `H` in the original dataset
- **`{NN}`**: Two-digit progressive number within the family (`01`, `02`, `03`)
- **`n{N}`**: Number of items in the instance
- **`f{F}`**: Bin-setup cost of the frozen class

### Example:
`rwE01n100f10.dat` — family E, instance 01, 100 items, bin setup-cost f_2 = 10.

<br>

## 📄 Instance File Format

Both random (`.txt`) and real-world (`.dat`) instance files share the same tab-separated structure:

### Header Line
```
{no. of items} {no. of classes} {bin capacity} {bin cost}
```

### Class Definitions
One line per class containing:
```
{bin-setup cost} {setup weight} {item count}
```
**Note**: bin-setup costs are represented as negative values

### Item Weights
One weight per line, with items ordered by class:
- All items from class 1
- All items from class 2
- And so on...

### Complete Example
```
75	10	200	10
-4	3	5
-4	2	11
-2	4	8
-3	1	7
-5	3	6
-2	2	9
-4	4	5
-3	3	8
-2	1	10
-4	2	6
27
12
29
18
25
...
```

In this example:
- 75 items total, 10 classes, bin capacity 200, bin cost 10
- First class: setup cost -4, setup weight 3, 5 items
- Second class: setup cost -4, setup weight 2, 11 items
- Item weights follow (first 5 weights belong to class 1, next 11 to class 2, etc.)

<br>

## 📊 Instance Overview

The random instance testbed includes **576 instances** with the following characteristics:

### Capacity Values
- 200, 1000, 10000

### Item Counts
- 25, 50, 100, 200

### Class Counts
- 5, 10

### Weight Configurations
- **Item weights**: 1-10%, 10-20%, 20-30%, 1-30% of bin capacity
- **Setup weights**: 1-10%, 10-20%, 1-20% of bin capacity

### Setup Cost Configurations
- **f0**: No setup costs (only setup weights matter)
- **f1**: With setup costs (both setup weights and costs matter)

### Seeds
- Each configuration is generated only with random seed equal to 0

The real-world testbed adds **36 instances** across 3 families (`E`/`G`/`H`, 12 instances each), with 83–190 items, bin capacity 36 or 360, and a fixed bin cost of 100 (see [Real-world naming convention](#-real-world-instance-naming-convention)).

<br>

## 📊 Computational Results

`computational_results.xlsx` reports, for every instance, the performance of **7 formulation variants**: 4 variants of the **natural** formulation (Base, MCIs, MCIs+MBI, MCIs+MBI+binUB) and 3 variants of the **arc-flow** formulation (Base, MCIs, MCIs+MBI). It has 4 sheets:

- **`formulation_performance_random`** / **`formulation_performance_rw`** (576 / 36 rows): one row per instance. Each of the 7 formulation variants gets its own column block — `Status` (`Optimal`/`TimeLimit`), `Incumbent` (best objective value found), `Opt. gap %`, `Time (s)` (solution time). `Opt. gap % = (UB−LB)/UB × 100`, shown only for `TimeLimit` rows; it is `n.d.` when the solver could not produce a dual bound at all (this happens for some arc-flow runs).
- **`LP_relaxations_random`** / **`LP_relaxations_rw`**: one row per instance, with a `Best known value` / `opt?` pair followed by an `LP value` / `Int. gap %` column pair per formulation variant. `Int. gap % = (Best known value − LP value)/Best known value × 100`, computed against the single best known value across **all** 7 variants (not just that variant's own ILP run) whenever it is certified optimal by at least one of them; otherwise, or when the LP relaxation itself did not reach proven optimality within the time limit (this can happen for arc-flow LPs on random instances), the cell reads `n.d.`.

Instance-parameter columns (`Instance`, `n`, `m`, `d`, `Bin-setup costs`, `binLB`, `binUB`) are common to all 4 sheets and appear first. Random instances are sorted by `n`, then `m`, then `d`, then alphabetically; real-world instances keep their original order. Status/flag cells are color-coded (green = Optimal/Yes, amber = TimeLimit/No), and formulation blocks are colored by family (blue = natural, teal = arc-flow, graduated by enhancement level).

<br>

## 🏆 Best Known Solutions (`bestSol/`)

`bestSol/` holds the best known solution for every instance, aggregated **across all 7 formulation variants** described above:

- **`random/best_solutions_random.xlsx`** (576 rows) / **`real-world/best_solutions_rw.xlsx`** (36 rows): one row per instance with:
  - `Instance`, `n`, `m`, `d`, `Bin-setup cost` — instance parameters
  - `opt?` — `1` if the `Best known value` is proven optimal by **at least one** of the 7 formulation variants, `0` otherwise
  - `Best known value` — the lowest incumbent objective found by **any** of the 7 variants (i.e. the best available upper bound, even when no variant proved optimality)
  - `#Bins`, `Items/bin` (min/max/avg), `Classes/bin` (min/max/avg), `Fill %` (min/max/avg) — features of that best-known solution
- **`random/solutions/*.sol`** / **`real-world/solutions/*.sol`**: one file per instance with the actual best-known solution — a header line `{objective value} {#bins}` followed by one line per bin listing its fill and assigned items. The objective value in the header matches `Best known value` in the corresponding xlsx row.


