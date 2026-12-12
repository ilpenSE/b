#pragma once
#include <variant>
#include <format>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <source_location>
#include <span>

namespace as {
enum class Width : uint8_t { B8 = 0, B16, B32, B64, Count };
enum class Class : uint8_t { Gpr /* General Purpose Register */ = 0, Xmm, Count };

struct Reg {
  uint16_t id = 0;
  Width width = Width::B64;
  Class cls = Class::Gpr;
  bool is_virtual = false; // for register allocations in future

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

using Operand = std::variant<Reg, Imm, Mem, Sym>;

} // namespace as

enum class Arch {
  X86_64, AARCH64, Count
};

enum class Assembler {
  Fasm, Count
};

enum class Os {
  Linux = 0, Windows, Darwin /*Not Supported for now*/,
};

struct ABI {
  std::span<const as::Reg> int_args;
  std::span<const as::Reg> float_args;
  std::span<const as::Reg> callee_saved;
  as::Reg ret; // Return value
  size_t shadow_space; // Some weird shit only makes sense for Windows
  size_t alignment; // Stack Alignment
};

struct Target {
  Os os;
  ABI abi;
  std::string_view sym_prefix{}; // Darwin: '_'
};

constexpr as::Reg sysv_int_args[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9"};
constexpr as::Reg sysv_callee_saved[] = {"rbx", "rsp", "rbp", "r12", "r13", "r14", "r15"};

constexpr ABI systemv_x86_64_abi = {
  .int_args = sysv_int_args,
  .callee_saved = sysv_callee_saved,
  .ret = "rax",
  .shadow_space = 0,
  .alignment = 16,
};

constexpr Target systemv_x86_64_target = {
  .os = Os::Linux,
  .abi = systemv_x86_64_abi,
};

constexpr as::Reg win64_int_args[] = { "rcx", "rdx", "r8", "r9"};
constexpr as::Reg win64_callee_saved[] = {"rbx", "rbp", "rdi", "rsi", "rsp", "r12",
                                          "r13", "r14", "r15", "xmm6", "xmm7", "xmm8",
                                          "xmm9", "xmm10", "xmm11", "xmm12", "xmm13",
                                          "xmm14", "xmm15"};

constexpr ABI win64_x86_64_abi = {
  .int_args = win64_int_args,
  .callee_saved = win64_callee_saved,
  .ret = "rax",
  .shadow_space = 32,
  .alignment = 16,
};

constexpr Target win64_x86_64_target = {
  .os = Os::Windows,
  .abi = win64_x86_64_abi,
};

enum class Section {
  Code, Data, Rodata, Bss,
};

// simple wrapper for std::visit because STL doesnt provide useful shit
template<class... Ts> struct overloaded : Ts... {
  using Ts::operator()...;
  void operator()(std::monostate) const {}
};
template<class... Ts> overloaded(Ts...) -> overloaded<Ts...>;

// Automatic std::format wrappers because standart ones are so fucking verbose
// Whoever came up with this idea should hang themselves.
#define SPECIALIZE_SV_FORMATTER_FOR(Type) \
template <> \
struct std::formatter<Type> : std::formatter<std::string_view> { \
  auto format(Type val, std::format_context& ctx) const \
  { return std::formatter<std::string_view>::format(to_string(val), ctx); } \
};

#define SPECIALIZE_STR_FORMATTER_FOR_STRUCT(Type) \
template <> \
struct std::formatter<Type> : std::formatter<std::string> { \
  auto format(Type val, std::format_context& ctx) const \
  { return std::formatter<std::string>::format(val.to_string(), ctx); } \
};

#define SPECIALIZE_SV_FORMATTER_FOR_STRUCT(Type) \
template <> \
struct std::formatter<Type> : std::formatter<std::string_view> { \
  auto format(Type val, std::format_context& ctx) const \
  { return std::formatter<std::string_view>::format(val.to_string(), ctx); } \
};

#define SPECIALIZE_FORMATTER_FOR(Type, ...) \
template <> \
struct std::formatter<Type> : std::formatter<std::string> { \
  auto format(Type val, std::format_context& ctx) const \
  { return std::format_to(ctx.out(), __VA_ARGS__); } \
};

template <typename... Ts>
constexpr bool is_one_of(const auto &n) // abbreviated function template
{
  return (std::holds_alternative<Ts>(n) || ...);
}

template <typename... Args>
void format_append(std::string &out, std::format_string<Args...> fmt, Args &&...args)
{
  std::format_to(std::back_inserter(out), fmt, std::forward<Args>(args)...);
}

// Simple wrappers for disabling copy and let compiler to generate move semantics
// So you don't have to type the class/struct name for 4 TIMES IN ORDER TO DISABLE
// FUCKING COPY OR DEFAULTING MOVE SEMANTIC
#define DISABLE_COPY(Type) \
  Type(const Type &) = delete; \
  Type &operator=(const Type &) = delete;

#define DEFAULT_MOVE(Type) \
  Type(Type &&) noexcept = default; \
  Type &operator=(Type &&) noexcept = default;

struct File {
  std::string name;
  std::string content;
  std::vector<size_t> line_starts;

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
};

extern std::optional<File> read_entire_file(const char *file_name);
extern size_t write_entire_file(const std::string &name, const std::string &content);

// Simple defer in Slop++
struct DeferHelper {
  template <typename F>
  struct Guard {
    F f;
    ~Guard() { f(); }
  };
  template <typename F>
  Guard<F> operator +(F f) { return Guard<F>{std::move(f)}; }
};
#define _DEFER_CONCAT_(a, b) a##b
#define _DEFER_CONCAT(a, b) _DEFER_CONCAT_(a, b)
#define defer auto _DEFER_CONCAT(_defer_, __LINE__) = DeferHelper{} + [&]()

// Another thing that's useful but STL doesn't provide
template <typename T, typename Variant>
struct is_alternative_of;

template <typename T, typename... Ts>
struct is_alternative_of<T, std::variant<Ts...>>
    : std::bool_constant<(std::is_same_v<T, Ts> || ...)> {};

// Simple printers around C++20 format thing
// It took whole 3 years to just implement/standartize those
template <typename... Args>
inline void println(FILE *f, std::format_string<Args...> fmt, Args &&...args)
{
  auto s = std::format(fmt, std::forward<Args>(args)...);
  fprintf(f, "%.*s\n", (int)s.size(), s.c_str());
}

template <typename... Args>
inline void println(std::format_string<Args...> fmt, Args &&...args)
{
  println(stdout, fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void eprintln(std::format_string<Args...> fmt, Args &&...args)
{
  println(stderr, fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void print(FILE *f, std::format_string<Args...> fmt, Args &&...args)
{
  auto s = std::format(fmt, std::forward<Args>(args)...);
  fprintf(f, "%.*s", (int)s.size(), s.c_str());
}

template <typename... Args>
inline void print(std::format_string<Args...> fmt, Args &&...args)
{
  print(stdout, fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void eprint(std::format_string<Args...> fmt, Args &&...args)
{
  print(stderr, fmt, std::forward<Args>(args)...);
}

#define BASH_RED "\e[0;31m"
#define BASH_RESET "\e[0m"

template <typename... Args>
inline void log_err(std::format_string<Args...> fmt, Args &&... args)
{
  eprint(BASH_RED "ERROR: " BASH_RESET);
  eprintln(fmt, std::forward<Args>(args)...);
}

// Todo, panic and unreachable functions with horrible syntax of Slop++
[[noreturn]]
inline void todo(std::string_view msg = "", std::source_location loc = std::source_location::current())
{
  eprintln("{}:{}:{}: TODO: {}{}{}", loc.file_name(), loc.line(), loc.column(), loc.function_name(), (msg == "" ? "" : ": "), msg);
  std::exit(31);
}

[[noreturn]]
inline void unreachable(std::string_view msg = "", std::source_location loc = std::source_location::current())
{
  eprintln("{}:{}:{}: UNREACHABLE: {}{}{}", loc.file_name(), loc.line(), loc.column(), loc.function_name(), (msg == "" ? "" : ": "), msg);
#if defined(_MSC_VER) && !defined(__clang__) // MSVC
  __assume(false);
#else // GNUC, clang, etc.
  __builtin_unreachable();
#endif
}

template <typename... Args>
[[noreturn]]
inline void panic(std::format_string<Args...> fmt, Args &&...args)
{
  eprint(BASH_RED "fatal" BASH_RESET ": ");
  eprintln(fmt, std::forward<Args>(args)...);
  eprintln("compilation terminated.");
  std::exit(1);
}

[[noreturn]]
inline void panic()
{
  eprintln("compilation terminated.");
  std::exit(1);
}
