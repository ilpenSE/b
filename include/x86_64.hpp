#pragma once

#include "codegen.hpp"

namespace x86_64 {
enum class Width : uint8_t { B8 = 0, B16, B32, B64, Count };
enum class Class : uint8_t { Gpr /* General Purpose Register */ = 0, Xmm, Count };

struct Reg {
  uint16_t id = 0;
  Width width = Width::B64;
  Class cls = Class::Gpr;
  bool is_virtual = false; // for register allocations in future

  Reg() {}

  constexpr Reg(uint16_t id, Width w, Class c, bool virt = false)
  : id(id), width(w), cls(c), is_virtual(virt) {}

  consteval Reg(const char *n) {
    std::string_view name = n;
    for (uint16_t i = 0; i < std::size(k_gpr); ++i) {
      for (uint8_t w = 0; w < size_t(Width::Count); ++w) {
        if (k_gpr[i][w] == name) {
          id = i; width = Width(w); cls = Class::Gpr; return;
        }
      }
    }
    for (uint16_t i = 0; i < std::size(k_xmm); ++i) {
      if (k_xmm[i] == name) {
        id = i; cls = Class::Xmm; return;
      }
    }
    throw "unknown register"; // it errors out in compile-time with of course bunch of meaningless messages
  }

  constexpr std::string_view name() const {
    return cls == Class::Xmm ? k_xmm[id] : k_gpr[id][int(width)];
  }

  constexpr bool operator==(const Reg &) const = default;

  static constexpr std::string_view k_xmm[] = {
    "xmm0", "xmm1", "xmm2",  "xmm3",  "xmm4",  "xmm5",  "xmm6",  "xmm7",
    "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15",
  };

  static constexpr std::string_view k_gpr[][size_t(Width::Count)] = {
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

struct StrSym {
  int idx; int64_t off = 0;
};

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
  Width width;
};

using Operand = std::variant<Reg, Imm, Mem, Sym, StrSym>;

struct ABI {
  std::span<const Reg> int_args;
  std::span<const Reg> float_args;
  std::span<const Reg> callee_saved;
  Reg ret; // Return value
  size_t shadow_space; // Some weird shit only makes sense for Windows
  size_t alignment; // Stack Alignment
};

// SystemV
constexpr Reg sysv_int_args[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
constexpr Reg sysv_callee_saved[] = {"rbx", "rsp", "rbp", "r12", "r13", "r14", "r15"};

constexpr ABI systemv_abi = {
  .int_args = sysv_int_args,
  .callee_saved = sysv_callee_saved,
  .ret = "rax",
  .shadow_space = 0,
  .alignment = 16,
};

// Win64
constexpr Reg win64_int_args[] = { "rcx", "rdx", "r8", "r9"};
constexpr Reg win64_callee_saved[] = {"rbx", "rbp", "rdi", "rsi", "rsp", "r12",
                                          "r13", "r14", "r15", "xmm6", "xmm7", "xmm8",
                                          "xmm9", "xmm10", "xmm11", "xmm12", "xmm13",
                                          "xmm14", "xmm15"};

constexpr ABI win64_abi = {
  .int_args = win64_int_args,
  .callee_saved = win64_callee_saved,
  .ret = "rax",
  .shadow_space = 32,
  .alignment = 16,
};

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

class Codegen final : public ::Codegen {
private:
  const ABI *m_abi;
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
SPECIALIZE_FORMATTER_FOR(x86_64::Imm, "{}", val.value)

// TODO: Fix these
SPECIALIZE_FORMATTER_FOR(x86_64::Mem, "<todo_mem>")
SPECIALIZE_FORMATTER_FOR(x86_64::Sym, "[{}+{}]", val.name, val.off)

template <>
struct std::formatter<x86_64::Operand> : std::formatter<std::string> {
  auto format(const x86_64::Operand &val, std::format_context& ctx) const
  {
    return std::visit([&](const auto &v) { return std::format_to(ctx.out(), "{}", v); }, val);
  }
};
