#pragma once
#include <string_view>
#include "common.hpp"
#include "ir.hpp"
#include "asm_dialect.hpp"
#include <memory>
#include <numeric>
#include <algorithm>

namespace codegen {
  template <class RegT>
  struct ABI {
    std::span<const RegT> int_args;
    std::span<const RegT> callee_saved;
    std::span<const RegT> caller_saved;
    RegT ret; // Return value
    size_t shadow_space; // Some weird shit only makes sense for Windows
    size_t alignment; // Stack Alignment

    bool is_callee_saved(RegT r) const
    {
      for (const auto &c : callee_saved) {
        if (c == r) return true;
      }
      return false;
    }
  };

  /*
    => SystemV Stack:

    ──────────────────── Higher addresses
    ... (Stack params)
    [rbp+16]  Stack param 1

    [rbp+8]   Return address
    [rbp]     Saved RBP

    [rbp-8]   Saved RBX
    [rbp-16]  Saved R12
    ... (Saved registers)

    [rbp-24]  Param 1 (RDI)
    [rbp-32]  Param 2 (RSI)
    ... (Register Params)

    [rbp-40]  Local 1
    [rbp-48]  Local 2
    ... Locals

    [rbp-56]  Spill 1
    [rbp-64]  Spill 2
    ... Spills

    [rbp-80]  Padding
    ──────────────────── Lower addresses

    => Win64 Stack:

    ──────────────────── Higher Addresses
    ... (Stack params)
    [rbp+48]  Stack param 1

    ... (Shadow space)
    [rbp+16]  Shadow space (32 byte on win64 abi)

    [rbp+8]   Return address
    [rbp]     Saved RBP

    [rbp-8]   Saved RBX
    [rbp-16]  Saved R12
    ... (Saved registers)

    [rbp-24]  Param 1 (RDI)
    [rbp-32]  Param 2 (RSI)
    ... (Register Params)

    [rbp-40]  Local 1
    [rbp-48]  Local 2
    ... Locals

    [rbp-56]  Spill 1
    [rbp-64]  Spill 2
    ... Spills

    [rbp-80]  Padding

    ... (Outgoing args)
    [rsp+32] Outgoing arg 1

    ... (Shadow space)
    [rsp+0]   Shadow space (32 byte on win64 abi)
    ──────────────────── Lower addresses
   */
  template <class RegT>
  struct StackFrame {
    size_t params_count; // register
    size_t locals_count;
    size_t stack_params_count;
    size_t spill_count;
    std::vector<RegT> saved_regs;
    size_t alignment;

    size_t shadow_space;
    size_t max_stack_args;
    size_t outgoing_size;
    bool has_calls;

    size_t raw_frame_size() const {
      return (params_count + locals_count + spill_count) * 8 + outgoing_size;
    }

    size_t padding() const {
      size_t used = saved_regs.size() * 8 + raw_frame_size();
      return (alignment - used % alignment) % alignment;
    }

    size_t frame_size() const {
      return raw_frame_size() + padding();
    }

    // rbp + offset:
    size_t stack_param_off(size_t i) const {
      return 16 + shadow_space + 8 * i;
    }

    // rbp - offset:
    size_t param_offset(size_t i) const {
      return 8 * (saved_regs.size() + i + 1);
    }

    size_t local_offset(size_t i) const {
      return param_offset(saved_regs.size() + i);
    }

    size_t spill_offset(size_t i) const {
      return local_offset(locals_count + i);
    }
  };

  struct Interval {
    int def = -1; // Location where it's defined
    int last = -1; // Location where it's last used
    bool crosses_call = false; // If that register crossess "call"s
  };
} // namespace codegen

class Codegen {
public:
  virtual ~Codegen() = default;
  std::string generate();

protected:
  Codegen(const ir::Module &mod, const ir::Scope &scope, const Target &t, std::unique_ptr<as::Dialect> dialect) :
    m_asm({}), m_ir(mod), m_global(scope), m_target(t), m_dialect(std::move(dialect))
  {
    m_dialect->out = &m_asm;
  }

  std::string m_asm;
  const ir::Module &m_ir;
  const ir::Scope &m_global;
  const Target &m_target;
  std::unique_ptr<as::Dialect> m_dialect;

  virtual void gen_func_prolog(const ir::Function &fn) = 0;
  virtual void gen_func_epilog() = 0;
  virtual void emit_op(const ir::Function &fn, const ir::Op &op) = 0;

  std::vector<codegen::Interval> compute_intervals(const ir::Function &fn);

  template <class OperandT, class RegT, class MemT>
  auto allocate_regs(const ir::Function &fn, const codegen::ABI<RegT> *abi, codegen::StackFrame<RegT> &sf, RegT rbp)
  {
    auto iv = compute_intervals(fn);
    std::vector<OperandT> loc(fn.next_reg);

    std::vector<RegT> free_caller(abi->caller_saved.begin(), abi->caller_saved.end());
    std::vector<RegT> free_callee(abi->callee_saved.begin(), abi->callee_saved.end());
    std::vector<int> active;
    int spill_count = 0;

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
        if (abi->is_callee_saved(*r)) sf.saved_regs.push_back(*r);
        active.push_back(v);
      } else {
        loc[v] = MemT{.base=rbp, .disp = -8 * (fn.nslots + ++spill_count)};
      }
    }

    sf.spill_count = spill_count;
    return loc;
  }

  // Helpers for generating assembly lines
  void indent() { m_asm.append(4, ' '); }

  void line(std::string_view str)
  { indent(); m_asm += str; m_asm += '\n'; }

  template <typename... Args>
  void line(std::format_string<Args...> fmt, Args &&...args)
  {
    indent();
    format_append(m_asm, fmt, std::forward<Args>(args)...);
    m_asm += '\n';
  }
};
