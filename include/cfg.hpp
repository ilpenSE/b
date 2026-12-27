#pragma once
#include "ir.hpp"
#include <vector>

struct ControlFlowGraph {
  std::vector<std::vector<ir::BlockIdx>> succ, pred;

  static ControlFlowGraph make(const ir::Function &fn);
};

namespace cfg {

using Set = std::vector<bool>;

struct Liveness {
  std::vector<Set> in, out;

  static Liveness make(const ir::Function &fn, const ControlFlowGraph &cfg);
};

extern void dce(ir::Function &fn);

extern std::vector<bool> reachable_blocks(const ir::Function &fn);
extern std::vector<ir::BlockIdx> successors(const ir::Block &b);

} // namespace cfg
