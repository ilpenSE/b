/**
 * @file flag.hpp
 * @brief Immediate-mode CLI flag parser for >=C++20
 * @author ilpeN
 * @version 2.0
 *
 * Usage:
 * @code
 * #include "flag.hpp"
 *
 * // Using printers from implementation detail, this is for example case but you can do that
 * using flag::detail::println;
 * using flag::detail::eprintln;
 *
 * // This table is checked at compile-time if any redefinition happened or not
 * constexpr flag::Table commands{{
 *   {.name="--help", .desc="Print this help message", .alias="-h"},
 *   {.name="--foo",  .desc="Foo", .alias="-f", .kind=flag::Kind::Int},
 *   {.name="--bar",  .desc="Bar", .alias="-b", .kind=flag::Kind::Str},
 * }};
 *
 * int main(int argc, char **argv) {
 *   flag::Map flags;
 *   const char *program_name = flag::shift(argc, argv);
 *   {
 *     flag::Parser p{commands};
 *     while (p.next(argc, argv)) { // Poll an arg
 *       flag::Value &val = p.current;
 *       if (p.error != flag::Error::None) { // Check error
 *         eprintln("ERROR: {}: {}", val.name, p.error); // Report error
 *         return 1;
 *       }
 *       flags[val.name] = val; // Push it to flags hash map
 *     }
 *   }
 *
 *   // Checking if --help is present
 *   if (flags.contains("--help")) {
 *     commands.usage(program_name);
 *     return 0;
 *   }
 *
 *   // Helper for looking up from unordered_map, it uses find() from STL
 *   if (auto v = flags.get<int>("--foo"); v) {
 *     // Use unwrap here because checking integer for --foo is already handled in parser
 *     println("foo: {}", *v);
 *   } // I can put else here and make --foo mandatory
 * }
 * @endcode
 *
 * @copyright MIT License
*/
#ifndef FLAG_HPP
#define FLAG_HPP

#include <cstdio>
#include <cstdint>
#include <variant>
#include <string>
#include <source_location>
#include <optional>
#include <charconv>
#include <array>
#include <format>
#include <unordered_map>

// For is_colored_tty()
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

/** Implementation detail */
namespace flag::detail {

template <const std::string_view &...Parts>
struct join_strings {
  static constexpr auto storage = []{
    std::array<char, (Parts.size() + ... + 0) + 1> out{}; // +1: \0
    auto it = out.begin();
    ((it = std::ranges::copy(Parts, it).out), ...);
    return out;
  }();
  static constexpr std::string_view value{storage.data(), storage.size() - 1};
};

template <typename... Args>
inline void println(FILE *f, std::format_string<Args...> fmt, Args &&...args)
{
  auto s = std::format(fmt, std::forward<Args>(args)...);
  fwrite(s.c_str(), 1, s.size(), f); fputc('\n', f);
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
  fwrite(s.c_str(), 1, s.size(), f);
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

constexpr std::string_view BASH_RED   = "\x1b[0;31m";
constexpr std::string_view BASH_CYAN  = "\x1b[0;36m";
constexpr std::string_view BASH_RESET = "\x1b[0m";
constexpr std::string_view BASH_GREEN = "\x1b[0;32m";
constexpr std::string_view BASH_LABEL = "\x1b[38;2;150;166;200m";

} // namespace flag::detail

namespace flag {

/** Pops an element from argv, returns nullptr if argv is empty */
inline const char *shift(int &argc, char **&argv)
{ return argc == 0 ? nullptr : (argc--, *argv++); }

/**
 * @brief Check if @p f supports ANSI bash escape codes
 * @note On Windows this also enables virtual terminal processing on the console.
 * @param f FILE * to terminal/console file descriptor
*/
inline bool is_colored_tty(FILE *f = stdout) {
  // https://no-color.org
  const char *no_color = std::getenv("NO_COLOR");
  if (no_color && *no_color) return false;

#ifdef _WIN32
  int fd = _fileno(f);
  if (fd < 0) return false;
  intptr_t ih = _get_osfhandle(fd);
  if (ih == -1 || ih == -2) return false;
  HANDLE h = reinterpret_cast<HANDLE>(ih);

  DWORD mode;
  if (!GetConsoleMode(h, &mode)) return false;
  return SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
#else
  return isatty(fileno(f));
#endif
}

/**
 * @brief Kind/type of an argument
*/
enum class Kind : uint8_t {
  None = 0u,
  Bool, /**< Doesn't have value, providing it in CLI is enough. */
  Str, Int, /**< Requires a value. */
  Directive, /**< Value is optional. */
};

// Order should be exactly same order as Kind enum
// This may be error-prone to library developer(s).
using DirectivePair = std::pair<bool, std::string_view>;
using Data = std::variant<std::monostate, bool, std::string_view, int, DirectivePair>;

/**
 * @brief Parsed CLI arg's value structure.
*/
struct Value {
  std::string_view name; /**< Resolved name. */
  Data as; /**< Data of arg's value depending on kind. */

  /** Calculator for kind depending on the data. */
  Kind kind() const { return static_cast<Kind>(as.index()); }

  /** Unwrap/getters for data ones end with _or have default fallback value. */
  template <class T>
  T unwrap_or(T fallback) const {
    const T *p = std::get_if<T>(&as);
    return p ? fallback : *p;
  }

  template <class T>
  T unwrap() const { return std::get<T>(as); }

  template <class T>
  T get_or(T fallback) const { return unwrap_or<T>(fallback); }

  template <class T>
  T get() const { return unwrap<T>(); }
};

/**
 * @brief Library's error code enumeration. Parser::next() reports errors with this enum.
*/
enum class Error {
  None = 0, NoValueProvided, UnrecognizedOption, InvalidValue,
  // Maybe shorten them like this: None, NoVal, UnOpt
  // But this is unreadable but at the same time, user usually
  // only refers to None in code and we have to_string method
  // to convert this enum to human-readable text when printing.
};

using Loc = std::source_location;

/**
 * @brief Convert Error enum @p e to std::string_view
 * @note std::formatter specialization for Error is defined,
 * so you can use Error enum directly in format string
*/
constexpr std::string_view to_string(Error e)
{
  switch (e) {
  case Error::None:               return "<no error>";
  case Error::NoValueProvided:    return "no value provided";
  case Error::UnrecognizedOption: return "unrecognized option";
  case Error::InvalidValue:       return "invalid value";
  }
}

/**
 * @brief Specification of a flag.
 * @note Specifications with same name should NOT be defined more than once.
*/
struct Spec {
  std::string_view name; /**< Name should be exact match for flag (you have to write '--' or '-' if you want short/long options) */
  std::string_view desc{}; /**< Description of the flag */
  std::string_view alias{}; /**< Alias to this flag */
  Kind kind = Kind::Bool; /**< Kind of flag @see Kind enum */
  Loc defined_at = Loc::current(); /**< Location where this flag is defined at source code */

  bool takes_value() const {
    return kind == Kind::Int || kind == Kind::Str || kind == Kind::Directive;
  }
};

/**
 * @brief The table that contains all specifications
 * It must be defined with `constexpr` otherwise it won't be able to
 * check if a flag is redefined.
 * If a flag is redefined, it throws an error at compile-time
 * @code
 * constexpr flag::Table tbl{{
 *   {.name="--help", .desc="Print this help message", .alias="-h"},
 *   // so on...
 * }};
 * @endcode
*/
template <std::size_t N>
struct Table {
  std::array<Spec, N> specs;

  // To have more readable diagnostics at compiler error
  // yet, only clang shows this lines, gcc shits itself
  constexpr void check_unique(std::string_view name, std::string_view previous,
                              unsigned redefined_line, unsigned previous_line) {
    if (name == previous) throw "flag redefinition";
  }

  // TODO: Check if an alias points to existing command and process directives with other kinds more correctly.
  consteval Table(const Spec (&s)[N]) {
    for (size_t i = 0; i < N; i++) specs[i] = s[i];

    for (size_t i = 0; i < N; i++) {
      for (size_t j = i + 1; j < N; j++) {
        check_unique(specs[i].name, specs[j].name,
                     specs[i].defined_at.line(), specs[j].defined_at.line());
      }
    }
  }

  /**
   * @brief Print help / flags table to @p f with alias, name and description.
   * @param prog Program name. (usually argv's first element)
   * @param usage_str String that's displayed after program name
   * @param f FILE * to print.
   * @note If terminal doesn't support colors (it can be piped or in old Windows versions)
   * it won't colorize `Usage` and `Options` labels. But the table isn't colorized anyway.
   * @todo Get terminal width to determine to word-wrap description
   */
  void usage(const char *prog, std::string_view usage_str, FILE *f = stdout) const
  {
    constexpr size_t offset = 0; // table offset from left
    constexpr std::string_view prefix = "-f[no-]";

    bool colored_tty = is_colored_tty(f);
    auto clr_lbl = colored_tty ? detail::BASH_LABEL : "";
    auto clr_rst = colored_tty ? detail::BASH_RESET : "";
    auto clr_cyn = colored_tty ? detail::BASH_CYAN : "";

    detail::println(f, "{}Usage{}: {}{}{} {}",
                    clr_lbl, clr_rst, clr_cyn, prog, clr_rst, usage_str);
    detail::println(f, "{}Options{}:", clr_lbl, clr_rst);

    auto compute = [prefix](const Spec &s) {
      struct {
        std::string_view prefix;
        size_t alias_sz, name_sz, desc_sz;
        bool is_dir;
      } r = {
        .prefix   = "",
        .alias_sz = s.alias.size(),
        .name_sz  = s.name.size(),
        .desc_sz  = s.desc.size(),
        .is_dir   = s.kind == Kind::Directive,
      };

      if (r.is_dir) {
        r.prefix = prefix;
        if (r.alias_sz > 0) r.alias_sz += prefix.size();
        r.name_sz += prefix.size();
      }
      return r;
    };

    // Min widths for "Alias", "Name", "Description"
    size_t alias_w = 5, name_w = 4, desc_w = 11;
    for (const auto &s : specs) {
      auto r = compute(s);
      alias_w = std::max(alias_w, r.alias_sz);
      name_w  = std::max(name_w,  r.name_sz);
      desc_w  = std::max(desc_w,  r.desc_sz);
    }

    detail::println(f, "{:<{}}┌─{:─<{}}─┬─{:─<{}}─┬─{:─<{}}─┐",
                    "", offset, "", alias_w, "", name_w, "", desc_w);
    detail::println(f, "{:<{}}│ {:^{}} │ {:^{}} │ {: ^{}} │",
                    "", offset, "Alias", alias_w, "Name", name_w, "Description", desc_w);
    detail::println(f, "{:<{}}├─{:─<{}}─┼─{:─<{}}─┼─{:─<{}}─┤",
                    "", offset, "", alias_w, "", name_w, "", desc_w);

    for (const auto &s : specs) {
      auto fixed = compute(s);
      const bool has_alias = s.alias.size() > 0;

      detail::print(f, "{:<{}}│ ", "", offset);

      if (has_alias) {
        detail::print(f, "{:<{}}{}{}", "", alias_w - fixed.alias_sz, fixed.prefix, s.alias);
      } else {
        detail::print(f, "{:<{}}", "", alias_w);
      }

      detail::println(f, " │ {}{} {:<{}}│ {:<{}} │",
                      fixed.prefix,
                      s.name,
                      "", name_w - fixed.name_sz,
                      s.desc, desc_w);
    }
    detail::println(f, "{:<{}}└─{:─<{}}─┴─{:─<{}}─┴─{:─<{}}─┘", "", offset, "", alias_w, "", name_w, "", desc_w);
  }

  /**
   * @brief Overload for usage that doesn't accept usage_str
   */
  void usage(const char *prog, FILE *f = stdout) const
  {
    bool colored_tty = is_colored_tty(f);
    static constexpr std::string_view default_one = "[...OPTIONS]";
    if (colored_tty) {
      usage(prog, detail::join_strings<detail::BASH_GREEN, default_one, detail::BASH_RESET>::value, f);
    } else usage(prog, default_one, f);
  }
};

/**
 * @brief Main parser class this should be constructed once and never be moved or copied
 * It's immediate-mode like parser; you, the developer, organize the loop and before that,
 * you must construct this class. Constructor's like parser_begin() and destructor's like
 * parser_end().
 *
 * Constructor takes commands table. This is the source-of-truth of next()
 * When it's constructed, next() can be called
*/
template <size_t N>
class Parser {
public:
  // Instead of getters, we directly made'em public

  /**
   * @brief Current cursor of next(), it can be used while parsing
   * @see next() and example at the beginning of the header
   */
  Value current{};

  /**
   * @brief Error cursor of next(), similar to errno in libc.
   * @code
   * if (p.error != flag::Error::None) {
   *   // Handle error
   * }
   * @endcode
   */
  Error error{};

  constexpr explicit Parser(const Table<N> &tbl) : m_specs(tbl.specs) {}

  // Parser shouldn't be copyable or movable
  // So, disable all copy/move semantics
  Parser(const Parser &)            = delete;
  Parser &operator=(const Parser &) = delete;
  Parser(Parser &&)                 = delete;
  Parser &&operator=(Parser &&)     = delete;
  ~Parser() {} // end

  /**
   * @brief Immediately get next arg from CLI. This should be in loop.
   * @param argc Count of args.
   * @param argv Pointer to args vector.
   * @return False if it hit args' end true otherwise.
   * @note It can fail though it returns true, Check errors with `error` class member.
   *
   * @detail:
   * Why it should return false when it reached end?
   * Because we have error member to report errors.
   * This unlocks opportunity to report where exactly next() has failed.
   * And cursor named "current" holds it. Also user may skip some errors
   * if they want or report errors to their users much more clear when
   * a flag accepts couple of things like an enum and with this solution
   * user may dump what exactly their users put there. This may prevent
   * "X is not valid" and not printing what can be X. Although developer,
   * the user, knows what is valid X.
   */
  bool next(int &argc, char **&argv) {
    error = {};

    const char *argp = shift(argc, argv);
    if (!argp) return false; // end case
    std::string_view arg = argp;

    // Skip '--' or '-' (positional args)
    if (arg == "--" || arg == "-") {
      return next(argc, argv);
    }

    current.name = arg;

    // positional arg
    if (!arg.starts_with('-')) {
      current.as = std::monostate{};
      return true;
    }

    bool has_inline = false;
    std::optional<std::string_view> inline_val = std::nullopt;
    if (auto eq = arg.find('='); eq != arg.npos) { // inline values
      if (eq != arg.size() - 1) inline_val = arg.substr(eq + 1);
      arg = arg.substr(0, eq);
      has_inline = true;
    }

    const Spec *s;
    bool is_directive = false;
    bool enabled = true;

    if (arg.starts_with("-f")) {
      auto chopped = arg.substr(2);
      if (chopped.starts_with("no-")) {
        enabled = false;
        chopped.remove_prefix(3);
      }
      s = find(chopped);
      is_directive = s && s->kind == Kind::Directive;
    }

    if (!is_directive) {
      s = find(arg);
      if (s && s->kind == Kind::Directive) s = nullptr;
    }

    if (!s) {
      if (arg.starts_with('-')) error = Error::UnrecognizedOption;
      return true;
    }

    // alias, current.name should contain resolved name
    current.name = s->name;

    std::string_view value = "bogus";
    if (s->takes_value()) {
      if (has_inline) {
        if (!inline_val) {
          error = Error::NoValueProvided;
          return true;
        }
        value = *inline_val;
      } else {
        const char *valp = shift(argc, argv);
        if (!valp) {
          error = Error::NoValueProvided;
          return true;
        }
        value = valp;
      }
    }

    switch (s->kind) {
    case Kind::Bool: current.as = true; break;
    case Kind::Str:  current.as = value; break;
    case Kind::Int:  {
      const char *end = value.data() + value.size();
      int out;
      auto [ptr, ec] = std::from_chars(value.data(), end, out);
      if (ec != std::errc{} || ptr != end) {
        error = Error::InvalidValue;
        return true;
      }
      current.as = out;
    } break;
    case Kind::Directive: {
      current.as = DirectivePair{enabled, value};
    } break;
    case Kind::None: current.as = std::monostate{}; break;
    }

    return true;
  }

private:
  std::array<Spec, N> m_specs;

  constexpr const Spec *find(std::string_view name) const {
    for (const Spec &s : m_specs) {
      if (s.name == name || (!s.alias.empty() && name == s.alias)) return &s;
    }
    return nullptr;
  }
};

using MapType = std::unordered_map<std::string_view, Value>;

struct Map : MapType {
  using MapType::MapType;

  auto *lookup(std::string_view key) const {
    auto it = find(key);
    return it != end() ? &it->second : nullptr;
  }

  template <class T>
  using value_t = std::conditional_t<
    std::convertible_to<T, std::string_view>, std::string_view, T>;

  template <class T>
  std::optional<T> get(std::string_view key) const {
    auto *it = lookup(key);
    if (!it) return std::nullopt;
    return it->template unwrap<T>();
  }

  template <class T>
  value_t<T> get(std::string_view key, T fallback) const {
    return get<value_t<T>>(key).value_or(fallback);
  }
};

} // namespace flag

template <>
struct std::formatter<flag::Error> : std::formatter<std::string_view> {
  auto format(const flag::Error e, std::format_context &ctx) const {
    return std::format_to(ctx.out(), "{}", to_string(e));
  }
};

#endif // FLAG_HPP
