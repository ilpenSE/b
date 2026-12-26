#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <variant>
#include <format>
#include <vector>
#include <source_location>
#include <concepts>

constexpr bool fits_i32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }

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

template<class T, class... Ts>
concept one_of = (std::same_as<std::remove_cvref_t<T>, Ts> || ...);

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
{ return (std::holds_alternative<Ts>(n) || ...); }

template <typename T>
constexpr bool holds(const auto &n)
{ return std::holds_alternative<T>(n); }

template <typename... Args>
void format_append(std::string &out, std::format_string<Args...> fmt, Args &&...args)
{
  std::format_to(std::back_inserter(out), fmt, std::forward<Args>(args)...);
}

extern bool call_cmd(bool linker, const char *program, const std::vector<std::string> &args, bool debug = false, bool silent = false);

inline bool invoke_linker(const char *program, const std::vector<std::string> &args, bool debug = false, bool silent = false)
{ return call_cmd(true, program, args, debug, silent); }

inline bool invoke_backend(const char *program, const std::vector<std::string> &args, bool debug = false, bool silent = false)
{ return call_cmd(false, program, args, debug, silent); }

// Simple wrappers for disabling copy and let compiler to generate move semantics
// So you don't have to type the class/struct name for 4 times
#define DISABLE_COPY(Type) \
  Type(const Type &) = delete; \
  Type &operator=(const Type &) = delete;

#define DISABLE_MOVE(Type) \
  Type(Type &&) noexcept = delete; \
  Type &operator=(Type &&) noexcept = delete;

#define DEFAULT_MOVE(Type) \
  Type(Type &&) noexcept = default; \
  Type &operator=(Type &&) noexcept = default;

struct File;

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

constexpr auto BASH_RED = "\x1b[0;31m";
constexpr auto BASH_RESET = "\x1b[0m";
constexpr auto BASH_CUSTOM_YELLOW = "\x1b[38;2;255;221;51m";
constexpr auto BASH_GREEN = "\x1b[0;32m";

template <typename... Args>
inline void log_err(std::format_string<Args...> fmt, Args &&... args)
{
  eprint("{}ERROR: {}", BASH_RED, BASH_RESET);
  eprintln(fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void log_fatal(std::format_string<Args...> fmt, Args &&... args)
{
  eprint("{}FATAL: {}", BASH_RED, BASH_RESET);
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
  log_fatal(fmt, std::forward<Args>(args)...);
  eprintln("compilation terminated.");
  std::exit(1);
}

[[noreturn]]
inline Never panic()
{
  eprintln("compilation terminated.");
  std::exit(1);
}
