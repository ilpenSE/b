#pragma once
#include <variant>
#include <format>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <source_location>
#include <concepts>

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

constexpr Os to_os(std::string_view str)
{
#define X(E, S) if (str == S) return Os::E;
OSES
#undef X
  return Os::None;
}

struct Target {
  std::string_view name;
  Os os;
  Arch arch;
  std::string_view sym_prefix{}; // Darwin: '_'
};

// simple wrapper for std::visit because STL doesnt provide useful shit
template<class... Ts> struct overloaded : Ts... {
  using Ts::operator()...;
};
template<class... Ts> overloaded(Ts...) -> overloaded<Ts...>;

// Simple wrapper around std::visit with overloaded structure
struct deduce {};
template <class R = deduce, class V, class... Fs>
constexpr auto match(V &&v, Fs &&...fs)
{
  overloaded f{std::forward<Fs>(fs)...};
  if constexpr (std::is_same_v<R, deduce>) return std::visit(std::move(f), std::forward<V>(v));
  else return std::visit<R>(std::move(f), std::forward<V>(v));
}

template<class R = deduce, class V, class... Fs>
constexpr auto match(V *v, Fs &&...fs) {
  return match<R>(*v, std::forward<Fs>(fs)...);
}

template<class T, class... Us>
concept one_of = (std::same_as<T, Us> || ...);

// Ignores first argument to have trailing commas
template<class Dummy, class... Ts>
using variant_tail = std::variant<Ts...>;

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
  { (void)val; return std::format_to(ctx.out(), __VA_ARGS__); } \
};

template <typename... Ts>
constexpr bool holds_one_of(const auto &n) // abbreviated function template
{
  return (std::holds_alternative<Ts>(n) || ...);
}

template <typename... Args>
void format_append(std::string &out, std::format_string<Args...> fmt, Args &&...args)
{
  std::format_to(std::back_inserter(out), fmt, std::forward<Args>(args)...);
}

extern bool call_cmd(const char *program, const std::vector<std::string> &args, bool debug = false, bool silent = false);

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
struct Never {
  template<class T> operator T() const { std::abort(); }
};

[[noreturn]]
inline Never todo(std::string_view msg = "", std::source_location loc = std::source_location::current())
{
  eprintln("{}:{}:{}: TODO: {}{}{}", loc.file_name(), loc.line(), loc.column(), loc.function_name(), (msg == "" ? "" : ": "), msg);
  std::exit(31);
}

[[noreturn]]
inline Never unreachable(std::string_view msg = "", std::source_location loc = std::source_location::current())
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
inline Never panic(std::format_string<Args...> fmt, Args &&...args)
{
  eprint(BASH_RED "fatal" BASH_RESET ": ");
  eprintln(fmt, std::forward<Args>(args)...);
  eprintln("compilation terminated.");
  std::exit(1);
}

[[noreturn]]
inline Never panic()
{
  eprintln("compilation terminated.");
  std::exit(1);
}
