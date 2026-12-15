#pragma once

#include "codegen.hpp"

namespace x86_64 {

struct Reg {
  uint16_t id = 0;
  as::Width width = as::Width::B64;
  bool is_virtual = false; // for register allocations in future

  Reg() {}

  constexpr Reg(uint16_t id, as::Width w, bool virt = false)
  : id(id), width(w), is_virtual(virt) {}

  consteval Reg(const char *n) {
    std::string_view name = n;
    for (uint16_t i = 0; i < std::size(k_gpr); ++i) {
      for (uint8_t w = 0; w < size_t(as::Width::Count); ++w) {
        if (k_gpr[i][w] == name) {
          id = i; width = as::Width(w); return;
        }
      }
    }
    throw "unknown register"; // it errors out in compile-time with of course bunch of meaningless messages
  }

  constexpr std::string_view name() const {
    return k_gpr[id][int(width)];
  }

  constexpr bool operator==(const Reg &) const = default;

  static constexpr std::string_view k_gpr[][size_t(as::Width::Count)] = {
    {"al", "ax", "eax", "rax"}, {"cl", "cx", "ecx", "rcx"},
    {"dl", "dx", "edx", "rdx"}, {"bl", "bx", "ebx", "rbx"},
    {"spl", "sp", "esp", "rsp"}, {"bpl", "bp", "ebp", "rbp"},
    {"sil", "si", "esi", "rsi"}, {"dil", "di", "edi", "rdi"},
    {"r8b", "r8w", "r8d", "r8"}, {"r9b", "r9w", "r9d", "r9"},
    {"r10b", "r10w", "r10d", "r10"}, {"r11b", "r11w", "r11d", "r11"},
    {"r12b", "r12w", "r12d", "r12"}, {"r13b", "r13w", "r13d", "r13"},
    {"r14b", "r14w", "r14d", "r14"}, {"r15b", "r15w", "r15d", "r15"},
  };
};

struct Imm { int64_t value; };

struct StrSym { int idx; };
struct GlbSym { std::string_view name; };

struct Sym {
  std::string_view name;
  int64_t off;
};

struct Mem {
  std::optional<Reg> base;
  std::optional<Reg> index;
  uint8_t scale = 1;
  int32_t disp = 0;
  std::optional<Sym> sym;
  as::Width width;
};

using Operand = std::variant<Reg, Imm, Mem, Sym, StrSym, GlbSym>;

using ABI = codegen::ABI<Reg>;

// SystemV
constexpr Reg sysv_int_args[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
constexpr Reg sysv_callee_saved[] = {"rbx", "r12", "r13", "r14", "r15"};
constexpr Reg sysv_caller_saved[] = {"rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11"};

constexpr ABI systemv_abi = {
  .int_args = sysv_int_args,
  .callee_saved = sysv_callee_saved,
  .caller_saved = sysv_caller_saved,
  .ret = "rax",
  .shadow_space = 0,
  .alignment = 16,
};

// Win64
constexpr Reg win64_int_args[] = { "rcx", "rdx", "r8", "r9"};
constexpr Reg win64_callee_saved[] = {"rbx", "rdi", "rsi", "r12", "r13", "r14", "r15"};
constexpr Reg win64_caller_saved[] = {"rax", "rcx", "rdx", "r8", "r9", "r10", "r11"};

constexpr ABI win64_abi = {
  .int_args = win64_int_args,
  .callee_saved = win64_callee_saved,
  .caller_saved = win64_caller_saved,
  .ret = "rax",
  .shadow_space = 32,
  .alignment = 16,
};

constexpr Reg rbp = "rbp";
constexpr Reg rsp = "rsp";

constexpr const ABI *to_abi(Os os)
{
  switch (os) {
  case Os::Linux: return &systemv_abi;
  case Os::Windows: return &win64_abi;
  case Os::Darwin: todo("ABI for Darwin");
  case Os::None: case Os::Count: break;
  }
  return nullptr;
}

using StackFrame = codegen::StackFrame<Reg>;

class Codegen final : public ::Codegen {
private:
  const ABI *m_abi;
  std::vector<Operand> m_regmap; // maps IR register idx -> Reg/Mem
  StackFrame sf{};

  Operand operand_ir2asm(const ir::Operand &o);
  void load_to_reg(const Reg &reg, const ir::Operand &o);

public:
  Codegen(const ir::Module &mod, const ir::Scope &scope, const Target &t,
                std::unique_ptr<as::Dialect> dialect)
  : ::Codegen(mod, scope, t, std::move(dialect)), m_abi(to_abi(t.os)) {}

  void gen_func_prolog(const ir::Function &fn) override;
  void gen_func_epilog() override;
  void emit_op(const ir::Function &fn, const ir::Op &op) override;
};

} // namespace x86_64

SPECIALIZE_FORMATTER_FOR(x86_64::Reg, "{}", val.name())
SPECIALIZE_FORMATTER_FOR(x86_64::StrSym, "[str{}]", val.idx)
SPECIALIZE_FORMATTER_FOR(x86_64::GlbSym, "[glob_{}]", val.name)
SPECIALIZE_FORMATTER_FOR(x86_64::Imm, "{}", val.value)

template <>
struct std::formatter<x86_64::Sym> : std::formatter<std::string> {
  auto format(const x86_64::Sym &sym, std::format_context &ctx) const {
    auto out = ctx.out();
    out = std::format_to(out, "[");

    bool has_term = false;
    auto add = [&]<typename... Args>(std::format_string<Args...> fmt, Args &&...args){
      if (has_term) out = std::format_to(out, " + ");
      out = std::format_to(out, fmt, std::forward<Args>(args)...);
      has_term = true;
    };

    add("{}", sym.name);

    if (sym.off) {
      if (sym.off > 0) add("{}", sym.off);
      else { has_term = false; add("-{}", -sym.off); }
    }
    return std::format_to(out, "]");
  }
};

template <>
struct std::formatter<x86_64::Mem> : std::formatter<std::string> {
  auto format(const x86_64::Mem &mem, std::format_context &ctx) const {
    auto out = ctx.out();
    out = std::format_to(out, "[");

    bool has_term = false;
    auto add = [&]<typename... Args>(std::format_string<Args...> fmt, Args &&...args){
      if (has_term) out = std::format_to(out, " + ");
      out = std::format_to(out, fmt, std::forward<Args>(args)...);
      has_term = true;
    };

    if (mem.sym) add("{}", mem.sym->name);
    if (mem.base) add("{}", *mem.base);

    if (mem.index) {
      if (mem.scale == 1) add("{}", *mem.index);
      else add("{} * {}", *mem.index, mem.scale);
    }

    if (mem.disp > 0) add("{}", mem.disp);
    else if (mem.disp < 0) { has_term = false; add("-{}", -static_cast<int64_t>(mem.disp)); }

    return std::format_to(out, "]");
  }
};

template <>
struct std::formatter<x86_64::Operand> : std::formatter<std::string> {
  auto format(const x86_64::Operand &val, std::format_context& ctx) const
  {
    return match(val, [&](const auto &v) { return std::format_to(ctx.out(), "{}", v); });
  }
};
