#include "cfg.hpp"
#include <algorithm>

namespace cfg {

template <class F>
static void each_use_of(const ir::Op &op, F f)
{
  auto ptr = [&](const ir::Place &p) {
    if (auto x = std::get_if<ir::operand::Ptr>(&p)) return f(x->reg.idx);
  };

  auto reg = [&](const ir::Operand &o) {
    if (auto x = std::get_if<ir::operand::Reg>(&o)) return f(x->idx);
  };

  match(op,
        [&](const ir::Load &o)   { ptr(o.src); },
        [&](const ir::Store &o)  { ptr(o.dst); reg(o.src); },
        [&](const ir::AddrOf &o) { ptr(o.value); },
        [&](const ir::Binary &o) { reg(o.lhs); reg(o.rhs); },
        [&](const ir::Unary &o)  { reg(o.value); },
        [&](const ir::Call &o)   { for (const auto &a : o.args) reg(a); },
        [&](const ir::Ret &o)    { reg(o.value); },
        [&](const ir::Br &o)     { reg(o.cond); },
        [&](const auto &o)       { }
       );
}

// Returns index of what op writes to
// Returns -1 if op doesn't write to anywhere
static int def_of(const ir::Op &op)
{
  return match(op,
       [](const ir::Load &o)   { return o.dst.idx; },
       [](const ir::AddrOf &o) { return o.dst.idx; },
       [](const ir::Binary &o) { return o.dst.idx; },
       [](const ir::Unary &o)  { return o.dst.idx; },
       [](const ir::Call &o)   { return o.retval.idx; },
       [](const auto &o)       { return -1; }
       );
}

void dce(ir::Function &fn)
{
  for (bool changed = true; changed;) {
    changed = false;
    auto graph = ControlFlowGraph::make(fn);
    auto liveness = cfg::Liveness::make(fn, graph);

    for (size_t b = 0; b < fn.blocks.size(); b++) {
      auto live = liveness.out[b];
      auto &ops = fn.blocks[b].ops;
      std::vector<ir::Op> kept;

      for (auto it = ops.rbegin(); it != ops.rend(); ++it) {
        int d = def_of(*it);

        if (d >= 0 && !live[d] && !holds<ir::Call>(*it)) {
          changed = true;
          continue; // Don't remove function calls because they can have side-effects
        }

        if (d >= 0) live[d] = false;
        each_use_of(*it, [&](int i){ live[i] = true; });
        kept.push_back(std::move(*it));
      }

      std::ranges::reverse(kept);
      ops = std::move(kept);
    }
  }
}

Liveness Liveness::make(const ir::Function &fn, const ControlFlowGraph &cfg)
{
  size_t nblocks = fn.blocks.size();
  int nregs = fn.next_reg;
  Liveness l{.in={nblocks, Set(nregs)}, .out={nblocks, Set(nregs)}};

  /*
    0: i = 0; s = 0;
    1: Br i < 0 then -> 2 else -> 3
    2: printf i, i++ -> 1
    3: ret 0
   */

  // Breaks loop if something in liveness has not changed
  for (bool changed = true; changed;) {
    changed = false;
    for (size_t i = nblocks; i-- > 0;) { // iterate from end so it can be faster
      // Build live_out
      Set out(nregs);
      for (ir::BlockIdx sidx : cfg.succ[i]) {
        for (int j = 0; j < nregs; j++) {
          if (l.in[sidx][j]) out[j] = true;
        }
      }

      // Build live_in
      Set live = out;
      auto &ops = fn.blocks[i].ops;
      for (auto it = ops.rbegin(); it != ops.rend(); ++it) {
        if (int d = def_of(*it); d >= 0) live[d] = false; // def
        each_use_of(*it, [&](int v){ live[v] = true; }); // use
      }

      if (live != l.in[i] || out != l.out[i]) changed = true;
      l.in[i] = std::move(live);
      l.out[i] = std::move(out);
    }
  }

  return l;
}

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

ControlFlowGraph ControlFlowGraph::make(const ir::Function &fn)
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
