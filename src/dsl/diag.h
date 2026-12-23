#pragma once
#include <algorithm>
#include <string>
#include <vector>

namespace ms {
struct Diag {
  int line = 0;
  int col = 0;
  std::string msg;
  std::string file;
  bool operator==(const Diag&) const = default;
};
using Diags = std::vector<Diag>;

// Adds `d` unless it is already there: one written line can be compiled many
// times (once per voice, per port of a list, per instance of a sub).
inline void add_once(Diags& ds, Diag d) {
  if (std::find(ds.begin(), ds.end(), d) == ds.end()) ds.push_back(std::move(d));
}
}  // namespace ms
