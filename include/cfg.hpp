#pragma once
#include "types.hpp"
#include "ir.hpp"
#include <vector>

namespace cfg {
extern std::vector<bool> reachable_blocks(const ir::Function &fn);
extern std::vector<ir::BlockIdx> successors(const ir::Block &b);
} // namespace cfg

struct ControlFlowGraph {
  std::vector<std::vector<ir::BlockIdx>> succ, pred;

  static ControlFlowGraph make(const ir::Function &fn);
};
