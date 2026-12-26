#include "cfg.hpp"

static ControlFlowGraph make(const ir::Function &fn)
{
  auto n = fn.blocks.size();
  ControlFlowGraph g{.succ=decltype(g.succ)(n), .pred=decltype(g.pred)(n)};
  auto seen = cfg::reachable_blocks(fn);

  for (size_t i = 0; i < n; i++) {
    if (!seen[i]) continue;
    g.succ[i] = cfg::successors(fn.blocks[i]);
    for (auto idx : g.succ[i]) {
      g.pred[idx].push_back(i);
    }
  }

  return g;
}

namespace cfg {

std::vector<ir::BlockIdx> successors(const ir::Block &b)
{
  const ir::Op &last = b.ops.back();

  if (auto j = std::get_if<ir::Jmp>(&last)) {
    return {j->block.idx};
  }

  if (auto j = std::get_if<ir::Br>(&last)) {
    return {j->then_b.idx, j->else_b.idx};
  }

  return {}; // Ret
}

std::vector<bool> reachable_blocks(const ir::Function &fn)
{
  std::vector<bool> seen(fn.blocks.size(), false);
  std::vector<ir::BlockIdx> todo{0};

  while (!todo.empty()) {
    auto i = todo.back(); todo.pop_back();

    if (seen[i]) continue;
    seen[i] = true;

    for (auto sidx : successors(fn.blocks[i])) {
      todo.push_back(sidx);
    }
  }

  return seen;
}

} // namespace cfg
