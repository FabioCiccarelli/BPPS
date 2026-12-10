
# BPPS Repository

<br>

<p align="center">
  <img src="BPPS_logo.png" alt="BPPS logo" width="600"/>
</p>

<br>


This repository is associated with the research paper:

> **"The Bin Packing Problem with Setups: Formulations, Structural Properties and Computational Insights"**  
> by R. Baldacci, F. Ciccarelli, S. Coniglio, V. Dose and F. Furini.  
>
> 📄 [**Read the article**](https://doi.org/10.1016/j.ejor.2026.11.005)

It contains the entire set of 576 randomly generated instances + 36 real-world instances for the Bin Packing Problem with Setups (BPPS), the random instance generator, implementations of the formulations discussed in the paper, and an extended version of the computational results reported in the paper.

<br>

## 🎯 Problem Overview

The BPPS is a generalization of the classical Bin Packing Problem where items are partitioned into classes. When at least one item from a given class is packed into a bin, both a setup weight (reducing available capacity) and a setup cost are incurred. The objective is to determine a minimum-cost partition of items into bins such that:

- The total weight of items plus setup weights of active classes does not exceed bin capacity in any bin;
- The total cost — including bin costs and class-specific setup costs — is minimized.

This problem naturally arises in production planning and logistics applications where different item types require specific preparation or configuration steps.

In the referenced paper, we:

- introduce a natural Integer Linear Programming (ILP) formulation for the Bin Packing Problem with Setups (BPPS) and show that its LP relaxation can yield arbitrarily weak lower bounds in the worst case;
- propose the Minimum Classes Inequalities (MCIs), which strengthen the LP relaxation and guarantee a worst-case performance ratio of 1/2 with respect to the optimal BPPS value;
- derive the Minimum Bins Inequality (MBI) and an upper bound on the number of bins in any optimal solution, reducing the number of variables and constraints of the ILP formulation;
- develop an arc-flow formulation for the BPPS, based on a tailored graph construction and compression procedure, and show that its LP relaxation dominates that of the natural formulation; the MCIs and MBI are extended to this formulation as well;
- build a benchmark of 576 randomly generated instances and 36 real-world instances from a vehicle-routing application and demonstrate that the natural formulation is more effective on instances with small or medium item weights, while the arc-flow formulation dominates on instances with large item weights and on the real-world testbed.

<br>

## 📁 Repository Structure

- **[`data/`](data/)**: Instance data and documentation
  - [`data/instances/`](data/instances/): Directory containing all BPPS instance files (576 randomly generated instances + 36 real-world instances)
  - [`data/bestSol/`](data/bestSol/): Directory containing the best known solutions for all the instances of the testbed
  - [`data/computational_results.xlsx`](data/computational_results.xlsx): Extended computational results reported in the paper (detailed per-instance results)
  - Two small example instances, referring to Figure 1 of the paper.
  
- **[`generator/`](generator/)**: Random instance generation toolkit
  - [`generator/bpps_instance_generator.py`](generator/bpps_instance_generator.py): Python script for generating new BPPS random instances
  - [`generator/example_usage.py`](generator/example_usage.py): Examples demonstrating different ways to use the generator
  - [`generator/configs/`](generator/configs/): Example configuration files for instance generation

- **[`solver/`](solver/)**: Implementations of the natural and arc-flow formulations (see the [solver documentation](solver/README.md) for build and usage instructions)
    

<br>


## 📖 Citation

If you use this dataset or the instance generator in academic work, please cite:

```bibtex
@article{BALDACCI2026,
        title = {The Bin Packing Problem with Setups: Formulations, structural properties and computational insights},
        journal = {European Journal of Operational Research},
        year = {2026},
        issn = {0377-2217},
        doi = {https://doi.org/10.1016/j.ejor.2026.11.005},
        author = {Roberto Baldacci and Fabio Ciccarelli and Valerio Dose and Stefano Coniglio and Fabio Furini}
        }
```
---

<br>

For further information, please contact: <f.ciccarelli@uniroma1.it>
