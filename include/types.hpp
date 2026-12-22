#pragma once

#include "common.hpp"
#include <cstdint>
#include <variant>
#include <string_view>
#include <string>
#include <optional>
#include <span>
#include <vector>
#include <unordered_map>
#include "flag.hpp"

#if defined(__x86_64__) || defined(_M_X64)
#define HOST_ARCH Arch::X86_64

#ifdef __linux__
  #define DEFAULT_TARGET "x86_64-fasm-linux"
  #define HOST_LINKER "ld"
  #define HOST_OS Os::Linux
#elif defined(_WIN32)
  #define DEFAULT_TARGET "x86_64-fasm-windows"
  #define HOST_LINKER "link.exe"
  #define HOST_OS Os::Windows
#elif defined(__APPLE__) && defined(__MACH__)
  #error "MacOS not supported"
#else
  #error "Unsupported platform"
#endif // __linux__

#elif defined(__aarch64__) || defined(_M_ARM64)
  #define HOST_ARCH Arch::AARCH64
  #error "ARM64 not supported"
#else
  #error "Architecture not supported"
#endif

struct CompilerConfig {
  bool fold_consts, merge_strings, register_alloc, dce;

  template <size_t N>
  static CompilerConfig make(const flag::Parser<N> &p) {
    return {
      .fold_consts    = p.has("fold-consts"),
      .merge_strings  = p.has("merge-strings"),
      .register_alloc = p.has("register-alloc"),
      .dce            = p.has("elide-dead-code"),
    };
  }
};

#define ARCHS \
  X(X86_64, "x86_64") \
  X(AARCH64, "aarch64") \

#define ASSEMBLERS \
  X(Fasm, "fasm") \

#define OSES \
  X(Linux, "linux") \
  X(Windows, "windows") \
  X(Darwin /*Not Supported for now*/, "darwin") \

enum class Arch {
  None,
#define X(E, _) E,
ARCHS
#undef X
  Count
};

constexpr Arch to_arch(std::string_view str)
{
#define X(E, S) if (str == S) return Arch::E;
ARCHS
#undef X
  return Arch::None;
}

constexpr std::string_view to_string(Arch arch)
{
  switch (arch) {
#define X(E, S) case Arch::E: return S;
ARCHS
#undef X
  default: return "<unknown>";
  }
}

SPECIALIZE_SV_FORMATTER_FOR(Arch);

enum class Assembler {
  None,
#define X(E, _) E,
ASSEMBLERS
#undef X
  Count
};

constexpr Assembler to_assembler(std::string_view str)
{
#define X(E, S) if (str == S) return Assembler::E;
ASSEMBLERS
#undef X
  return Assembler::None;
}

enum class Os {
  None,
#define X(E, _) E,
OSES
#undef X
  Count,
};

constexpr std::string_view default_output(Os os)
{
  switch (os) {
  case Os::Windows: return "a.exe";
  case Os::Linux:   return "a.out";
  case Os::Darwin:  todo();
  default: break;
  }
  return "<unknown>";
}

constexpr Os to_os(std::string_view str)
{
#define X(E, S) if (str == S) return Os::E;
OSES
#undef X
  return Os::None;
}

constexpr std::string_view to_string(Os os)
{
  switch (os) {
#define X(E, S) case Os::E: return S;
OSES
#undef X
  default: return "<unknown>";
  }
}

SPECIALIZE_SV_FORMATTER_FOR(Os);

struct Target {
  std::string_view name;
  Os os;
  Arch arch;
  std::string_view sym_prefix{}; // Darwin: '_'
};

#define DIAG_LEVELS \
  X(error) \
  X(note) \
  X(warning) \

enum class DiagLevel {
#define X(E) E,
DIAG_LEVELS
#undef X
};

constexpr std::string_view to_string(DiagLevel lvl)
{
  switch (lvl) {
#define X(E) case DiagLevel::E: return #E;
DIAG_LEVELS
#undef X
  }
  return "control reaches end of non-void function";
}

SPECIALIZE_SV_FORMATTER_FOR(DiagLevel);

struct Location {
  size_t row = 0, col = 0;
};

SPECIALIZE_FORMATTER_FOR(Location, "Location{{.row={},.col={}}}", val.row, val.col);

struct File {
  std::string name;
  std::string content;
  std::vector<size_t> line_starts;
  size_t nerr = 0;
  size_t nwrn = 0;

  void index_lines() {
    line_starts.push_back(0);
    for (size_t i = 0; i < content.size(); i++)
      if (content[i] == '\n') line_starts.push_back(i + 1);
  }

  std::string_view line(size_t row) const {
    if (row >= line_starts.size()) return {};
    std::string_view c = content;
    size_t b = line_starts[row];
    size_t e = (row + 1 < line_starts.size()) ? line_starts[row + 1] : c.size();
    while (e > b && (c[e - 1] == '\n' || c[e - 1] == '\r')) e--;
    return c.substr(b, e - b);
  }

  struct ReportErrorOpts {
    Location loc{};
    size_t off = 0, len = 1;
  };

  template <typename... Args>
  void diag(DiagLevel level, ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args)
  {
    std::string msg = std::format(fmt, std::forward<Args>(args)...);

    auto l = line(opts.loc.row);
    eprintln("{}:{}:{}: {}: {}", name, opts.loc.row + 1, opts.loc.col + 1, level, msg);
    eprintln("{:5} | {}", opts.loc.row + 1, l);
    eprintln("      | {}{}", std::string(opts.loc.col + opts.off, ' '), std::string(std::max<size_t>(opts.len, 1), '^'));

    if (level == DiagLevel::warning) nwrn++;
    else if (level == DiagLevel::error) nerr++;
  }

  template <typename... Args>
  void diag(DiagLevel level, std::format_string<Args...> fmt, Args &&...args)
  { diag(level, {}, fmt, std::forward<Args>(args)...); }

#define X(E) \
  template <typename... Args> \
  void diag_##E(ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args) \
  { diag(DiagLevel::E, opts, fmt, std::forward<Args>(args)...); } \
  template <typename... Args> \
  void diag_##E(std::format_string<Args...> fmt, Args &&...args) \
  { diag(DiagLevel::E, {}, fmt, std::forward<Args>(args)...); }

DIAG_LEVELS
#undef X
};

namespace as {

constexpr std::string_view str_prefix = "str";
constexpr std::string_view glob_prefix = "glob_";

enum class Section {
  Code, Data, Rodata, Bss,
};

enum class Width : uint8_t { B8 = 0, B16, B32, B64, Count };

using DataWord = std::variant<int64_t, std::string_view>;

using LabelIdx = size_t;

struct Label {
  std::optional<std::string_view> name;
  LabelIdx idx;
};
struct Imm { int64_t value; };

using Name = std::string_view;
struct External { std::string_view name; };

// Sym = value (formats with [])
// Addr = pure name (formats without [])
struct StrSym  { int idx; };
struct StrAddr { int idx; };
struct GlbSym  { std::string_view name; };
struct GlbAddr { std::string_view name; };

} // namespace as

namespace codegen {
  template <class RegT>
  struct ABI {
    std::span<const RegT> int_args;
    std::span<const RegT> callee_saved;
    std::span<const RegT> caller_saved;
    RegT ret; // Return value

    RegT scratch;  // Used to get around mov [], [] situations
    RegT scratch2; // Used in pointers if register that holds it is mapped to a spill
    size_t shadow_space; // Some weird shit only makes sense for Windows
    size_t alignment; // Stack Alignment

    std::vector<RegT> allocatable_caller() const
    {
      std::vector<RegT> out;
      for (const RegT &r : callee_saved) {
        if (r == ret || r == scratch || r == scratch2) continue;
        if (std::ranges::find(int_args, r) != int_args.end()) continue;
        out.push_back(r);
      }
      return out;
    }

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
    size_t stack_params_count;
    std::vector<RegT> saved_regs;
    size_t regparams_count;
    size_t locals_count;
    size_t spill_count;
    size_t alignment;

    size_t shadow_space;
    size_t max_stack_args;
    size_t outgoing_size;
    bool has_calls;

    size_t raw_frame_size() const {
      return (regparams_count + locals_count + spill_count) * 8 + outgoing_size;
    }

    size_t padding() const {
      size_t used = saved_regs.size() * 8 + raw_frame_size();
      return (alignment - used % alignment) % alignment;
    }

    size_t frame_size() const {
      return raw_frame_size() + padding();
    }

    // i is index in ir::Function::nslots
    // nslots => [reg params | stack params | locals (autos)]
    int slot_offset(size_t i) const {
      size_t nparams = stack_params_count + regparams_count;
      bool below_locals = i < nparams;
      bool above_regparams = regparams_count <= i;

      if (above_regparams && below_locals) return 16 + shadow_space + 8 * (i - regparams_count);

      return -8 * (saved_regs.size() + i - (above_regparams ? stack_params_count : 0) + 1);
    }

    // get offset of specific spill, i is spill's index
    int spill_offset(size_t i) const {
      return -8 * (saved_regs.size() + regparams_count + locals_count + i + 1);
    }
  };

  struct Interval {
    int def = -1; // Location where it's defined
    int last = -1; // Location where it's last used
    bool crosses_call = false; // If that register crossess "call"s
  };

  constexpr as::Label epilog_lbl{"epilog", 0};
} // namespace codegen

namespace x86_64 {

#define X86_64_INSTRS \
  X(Mov, "mov") \
  X(Lea, "lea") \
  X(Push, "push") \
  X(Pop, "pop") \
  X(Add, "add") \
  X(Sub, "sub") \
  X(Imul, "imul") \
  X(Idiv, "idiv") \
  X(Leave, "leave") \
  X(Ret, "ret") \
  X(Jmp, "jmp") \
  X(Call, "call") \
  X(Neg, "neg") \
  X(Test, "test") \
  X(Sete, "sete") \
  X(Setne, "setne") \
  X(Setl, "setl") \
  X(Setle, "setle") \
  X(Setg, "setg") \
  X(Setge, "setge") \
  X(Movzx, "movzx") \
  X(Cqo, "cqo") \
  X(And, "and") \
  X(Or, "or") \
  X(Shl, "shl") \
  X(Shr, "shr") \
  X(Xor, "xor") \
  X(Cmp, "cmp") \
  X(Jz, "jz") \
  X(Jnz, "jnz") \

enum class Instr {
#define X(E, _) E,
X86_64_INSTRS
#undef X
};

constexpr std::string_view to_string(Instr instr)
{
  switch (instr) {
#define X(E, S) case Instr::E: return S;
X86_64_INSTRS
#undef X
  }
  return "<unknown>";
}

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

struct Mem {
  std::optional<Reg> base;
  std::optional<Reg> index;
  uint8_t scale = 1;
  int32_t disp = 0;
  as::Width width = as::Width::B64;
};

using OperandVariant = std::variant<Reg, Mem, as::Imm, as::StrSym, as::StrAddr, as::GlbSym, as::GlbAddr, as::Label, as::Name, as::External>;

struct Operand : OperandVariant {
  using OperandVariant::OperandVariant;
  using OperandVariant::operator=;

  bool is_mem() const
  { return holds_one_of<as::GlbSym, as::StrSym, Mem, as::External>(*this); }
};

using ABI = codegen::ABI<Reg>;

// SystemV
constexpr Reg sysv_int_args[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
constexpr Reg sysv_callee_saved[] = {"rbx", "r12", "r13", "r14", "r15"};
constexpr Reg sysv_caller_saved[] = {"rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10"};

constexpr ABI systemv_abi = {
  .int_args = sysv_int_args,
  .callee_saved = sysv_callee_saved,
  .caller_saved = sysv_caller_saved,
  .ret = "rax",
  .scratch = "r11",
  .scratch2 = "r10",
  .shadow_space = 0,
  .alignment = 16,
};

// Win64
constexpr Reg win64_int_args[] = { "rcx", "rdx", "r8", "r9"};
constexpr Reg win64_callee_saved[] = {"rbx", "rdi", "rsi", "r12", "r13", "r14", "r15"};
constexpr Reg win64_caller_saved[] = {"rax", "rcx", "rdx", "r8", "r9", "r10"};

constexpr ABI win64_abi = {
  .int_args = win64_int_args,
  .callee_saved = win64_callee_saved,
  .caller_saved = win64_caller_saved,
  .ret = "rax",
  .scratch = "r11",
  .scratch2 = "r10",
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
  case Os::Darwin: return nullptr; // TODO: ABI for MacOS
  case Os::None: case Os::Count: break;
  }
  return nullptr;
}

using StackFrame = codegen::StackFrame<Reg>;

} // namespace x86_64

// SPECIALIZATIONS
SPECIALIZE_SV_FORMATTER_FOR(x86_64::Instr);
SPECIALIZE_FORMATTER_FOR(x86_64::Reg, "{}", val.name())
SPECIALIZE_FORMATTER_FOR(as::StrSym, "[{}{}]", as::str_prefix, val.idx)
SPECIALIZE_FORMATTER_FOR(as::StrAddr, "[{}{}]", as::str_prefix, val.idx)
SPECIALIZE_FORMATTER_FOR(as::GlbSym, "[{}{}]", as::glob_prefix, val.name)
SPECIALIZE_FORMATTER_FOR(as::GlbAddr, "[{}{}]", as::glob_prefix, val.name)
SPECIALIZE_FORMATTER_FOR(as::Imm, "{}", val.value)
SPECIALIZE_FORMATTER_FOR(as::External, "[{}]", val.name)

template <>
struct std::formatter<as::Label> : std::formatter<std::string_view> {
  auto format(const as::Label &lbl, std::format_context &ctx) const {
    auto out = ctx.out();
    out = std::format_to(out, ".L");

    if (lbl.name) {
      out = std::format_to(out, "{}", *lbl.name);
    }
    if (!lbl.name || lbl.idx != 0) out = std::format_to(out, "{}", lbl.idx);
    return out;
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
