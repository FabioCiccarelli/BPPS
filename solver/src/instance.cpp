#include "instance.h"
#include <fstream>
#include <stdexcept>

Instance parse_instance(const std::string& path)
{
    std::ifstream fin(path);
    if (!fin) throw std::runtime_error("Cannot open: " + path);

    Instance I;
    fin >> I.n >> I.m >> I.C >> I.b;

    I.s.resize(I.m);
    I.f.resize(I.m);
    I.cls.resize(I.m);
    I.wt.resize(I.n);

    std::vector<int> cnt(I.m);
    for (int c = 0; c < I.m; ++c) {
        int fn;
        fin >> fn >> I.s[c] >> cnt[c];
        I.f[c] = -fn;   // file stores the negative of the setup cost
    }

    int idx = 0;
    for (int c = 0; c < I.m; ++c)
        for (int i = 0; i < cnt[c]; ++i) {
            fin >> I.wt[idx];
            I.cls[c].push_back(idx++);
        }

    if (idx != I.n)
        throw std::runtime_error("Item count mismatch in instance file.");

    return I;
}
