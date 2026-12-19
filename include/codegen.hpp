#pragma once
#include <string_view>
#include "common.hpp"
#include "ir.hpp"
#include "asm_dialect.hpp"
#include <memory>
#include <numeric>
#include <algorithm>

class Codegen {
public:
  virtual ~Codegen() = default;
  std::string generate();

protected:
  Codegen(const CompilerConfig &cfg, const ir::Module &mod, const ir::Scope &scope,
          const Target &t, std::unique_ptr<as::Dialect> dialect) :
    m_cfg(cfg), m_asm({}), m_ir(mod), m_global(scope), m_target(t), m_dialect(std::move(dialect))
  {
    m_dialect->out = &m_asm;
  }

  const CompilerConfig &m_cfg;
  std::string m_asm;
  const ir::Module &m_ir;
  const ir::Scope &m_global;
  const Target &m_target;
  std::unique_ptr<as::Dialect> m_dialect;

  void emit(x86_64::Instr instr)
  { m_dialect->instr(instr); }

  void emit(x86_64::Instr instr, const x86_64::Operand &o)
  { m_dialect->instr(instr, o); }

  void emit(x86_64::Instr instr, const x86_64::Operand &dst, const x86_64::Operand &src)
  { m_dialect->instr(instr, dst, src); }

  virtual void gen_func_prolog(const ir::Function &fn) = 0;
  virtual void gen_func_epilog() = 0;
  virtual void emit_op(const ir::Function &fn, as::Label label, const ir::Op &op) = 0;

  std::vector<codegen::Interval> compute_intervals(const ir::Function &fn);

  template <class OperandT, class RegT, class MemT>
  auto allocate_regs(const ir::Function &fn, const codegen::ABI<RegT> *abi, codegen::StackFrame<RegT> &sf, RegT rbp)
  {
    auto iv = compute_intervals(fn);
    std::vector<OperandT> loc(fn.next_reg);

    std::vector<RegT> free_caller = abi->allocatable_caller();
    std::vector<RegT> free_callee(abi->callee_saved.begin(), abi->callee_saved.end());
    std::vector<int> active;
    std::vector<int> spills;

    // Test case for spills
    if (std::getenv("B_NO_REGS")) { free_caller.clear(); free_callee.clear(); }

    std::vector<int> order(fn.next_reg); // reg index -> def count
    std::iota(order.begin(), order.end(), 0);
    std::ranges::sort(order, {}, [&](int v) { return iv[v].def; });

    for (int v : order) {
      if (iv[v].def < 0) continue;

      std::erase_if(active, [&](int a){
        if (iv[a].last >= iv[v].def) return false;
        auto r = std::get<RegT>(loc[a]);
        (abi->is_callee_saved(r) ? free_callee : free_caller).push_back(r);
        return true;
      });

      std::optional<RegT> r = std::nullopt;
      if (!iv[v].crosses_call && !free_caller.empty()) {
        r = free_caller.back(); free_caller.pop_back();
      } else if (!free_callee.empty()) {
        r = free_callee.back(); free_callee.pop_back();
      }

      if (r) {
        loc[v] = *r;
        if (abi->is_callee_saved(*r) && std::ranges::find(sf.saved_regs, *r) == sf.saved_regs.end())
          sf.saved_regs.push_back(*r);
        active.push_back(v);
      } else {
        spills.push_back(v);
      }
    }

    for (size_t i = 0; i < spills.size(); i++) {
      loc[spills[i]] = MemT{.base=rbp, .disp = sf.spill_offset(i)};
    }
    sf.spill_count = spills.size();

    return loc;
  }

  // Helpers for generating assembly lines
  void indent() { m_asm.append(4, ' '); }

  void nline()
  { m_asm += '\n'; }

  void line(std::string_view str)
  { indent(); m_asm += str; nline(); }

  template <typename... Args>
  void line(std::format_string<Args...> fmt, Args &&...args)
  {
    indent();
    format_append(m_asm, fmt, std::forward<Args>(args)...);
    nline();
  }
};
