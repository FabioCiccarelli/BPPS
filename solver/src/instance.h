#pragma once
#include <string>
#include <vector>

/**
 * BPPS instance data. Setup weights and costs are charged once per active
 * class in a bin.
 */
struct Instance {
    int n, m, C, b;
    std::vector<int> s, f, wt;
    std::vector<std::vector<int>> cls;
};

/**
 * Parses the input format described in the README.
 */
Instance parse_instance(const std::string& path);
