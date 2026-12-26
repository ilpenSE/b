/**
 * @file flag.hpp
 * @brief Pull-based CLI Flag Parser for >=C++20
 * @author ilpeN
 * @version 2.2
 *
 * Usage:
 * @code
 * #include "flag.hpp"
 *
 * // Using printers from implementation detail, this is for example case but you can do that
 * using flag::detail::println;
 * using flag::detail::eprintln;
 *
 * bool help;
 * std::optional<int> foo;
 * std::string_view bar = "this is default bar";
 *
 * // This table is checked at compile-time if any redefinition happened or not
 * constexpr flag::Table commands{{
 *   {.name="--help", .desc="Print help message", .alias="-h", .bind=&help},
 *   {.name="--foo",  .desc="Foo", .alias="-f", .bind=&foo},
 *   {.name="--bar",  .desc="Bar", .alias="-b", .bind=&bar},
 * }};
 *
 * int main(int argc, char **argv) {
 *   const char *program_name = flag::shift(argc, argv);
 *   {
 *     flag::Parser p{commands};
 *     while (p.next(argc, argv)) { // Poll an arg
 *       auto c = p.current;
 *       if (p.error != flag::Error::None) { // Check error
 *         eprintln("ERROR: {}: {}", c, p.error); // Report error
 *         return 1;
 *       }
 *     }
 *   }
 *
 *   // Checking if --help is present
 *   if (help) {
 *     commands.usage(program_name);
 *     return 0;
 *   }
 *
 *   if (foo) {
 *     println("foo: {}", *foo);
 *   } else {
 *     eprintln("ERROR: foo is required");
 *     return 1;
 *   }
 *
 *   println("bar: \"x{}\"", bar);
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

// When this macro defined, is_colored_tty() only checks
// NO_COLOR env variable and doesn't call OS API
// Btw, it checks NO_COLOR env var no matter this macro defined or not
#ifndef FLAG_NO_TTY_CHECK
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif // WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif // NOMINMAX
#include <windows.h>
#include <io.h>
#else // POSIX
#include <unistd.h>
#endif // _WIN32
#endif // FLAG_NO_TTY_CHECK

namespace flag {

// You can change these if you want
static constexpr std::string_view
  toggle_prefix = "-f",
  toggle_no     = "no-";
// -ffoo, -fno-foo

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

#ifdef FLAG_NO_TTY_CHECK
  return true;
#else
#ifdef _WIN32
  int fd = _fileno(f);
  if (fd < 0) return false;
  intptr_t ih = _get_osfhandle(fd);
  if (ih == -1 || ih == -2) return false;
  HANDLE h = reinterpret_cast<HANDLE>(ih);

  DWORD mode;
  if (!GetConsoleMode(h, &mode)) return false;
  return SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
#else // POSIX
  return isatty(fileno(f));
#endif // _WIN32
#endif // FLAG_NO_TTY_CHECK
}

using Loc = std::source_location;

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
  return "<unknown>";
}

/**
 * @brief Toggle (fka Directive) type of flag, -fNAME sets true, -fno-NAME sets false
 * It can accept integer or string value
*/
struct Toggle {
  bool *set = nullptr;
  std::variant<std::monostate,
    int *, std::string_view *,
    std::optional<int> *, std::optional<std::string_view> *> value;
};

/**
 * @brief The type/kind of bound variable and storage
*/
using Bind = std::variant<
  bool *, // Will set true if flag is provided

  // Will set value of flag, if flag is not provided, it's not set
  int *, std::string_view *,

  // Will set value of flag if present, std::nullopt if flag isn't present
  std::optional<int> *, std::optional<std::string_view> *,
  Toggle
>;

/** Implementation detail */
namespace detail {

// Joins several compile-time string views into one single string literal and creates string view out of it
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
  detail::println(stdout, fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void eprintln(std::format_string<Args...> fmt, Args &&...args)
{
  detail::println(stderr, fmt, std::forward<Args>(args)...);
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
  detail::print(stdout, fmt, std::forward<Args>(args)...);
}

template <typename... Args>
inline void eprint(std::format_string<Args...> fmt, Args &&...args)
{
  detail::print(stderr, fmt, std::forward<Args>(args)...);
}

constexpr std::string_view BASH_RED   = "\x1b[0;31m";
constexpr std::string_view BASH_CYAN  = "\x1b[0;36m";
constexpr std::string_view BASH_RESET = "\x1b[0m";
constexpr std::string_view BASH_GREEN = "\x1b[0;32m";
constexpr std::string_view BASH_LABEL = "\x1b[38;2;150;166;200m";

static constexpr std::string_view toggle_no_prefix =
  join_strings<toggle_prefix, toggle_no>::value; // -fno-

struct Spelling {
  std::string_view prefix, body;

  constexpr size_t size() const {
    return prefix.size() + body.size();
  }

  constexpr char at(size_t i) const {
    return i < prefix.size() ? prefix[i] : body[i - prefix.size()];
  }

  constexpr bool operator==(const Spelling &other) const {
    if (size() != other.size()) return false;
    for (size_t i = 0; i < size(); i++) {
      if (at(i) != other.at(i)) return false;
    }
    return true;
  }

  constexpr bool operator!=(const Spelling &other) const {
    return !(*this == other);
  }

  static Spelling make(std::string_view arg) {
    static constexpr std::string_view possible_prefixes[] = {
      toggle_prefix, detail::toggle_no_prefix
    };

    for (auto pp : possible_prefixes) {
      if (arg.starts_with(pp)) {
        arg.remove_prefix(pp.size());
        return {.prefix=pp, .body=arg};
      }
    }

    return {.body=arg};
  }
};

template <typename>
inline constexpr bool always_false_v = false;

} // namespace detail

/**
 * @brief Specification of a flag.
 * @note Specifications with same name should NOT be defined more than once.
*/
struct Spec {
  std::string_view name; /**< Name should be exact match for flag (you have to write '--' or '-' if you want short/long options) */
  std::string_view desc{}; /**< Description of the flag */
  std::string_view alias{}; /**< Alias to this flag */
  Bind bind; /**< Variable to bind the value/state of flag */

  Loc defined_at = Loc::current(); /**< Location where this flag is defined at source code */

  constexpr bool is_toggle() const { return std::holds_alternative<Toggle>(bind); }
  constexpr bool is_switch() const { return std::holds_alternative<bool *>(bind); }

  constexpr std::array<detail::Spelling, 4> spellings() const
  {
    if (!is_toggle()) return {{
      {"", name}, {"", alias}, {}, {}
    }};
    return {{
      {toggle_prefix, name}, {detail::toggle_no_prefix, name},
      {toggle_prefix, alias}, {detail::toggle_no_prefix, alias}
    }};
  }
};

/**
 * @brief The table that contains all specifications
 * It must be defined with `constexpr` otherwise it won't be able to
 * check if a flag is redefined.
 * If a flag is redefined, it throws an error at compile-time
 * @code
 * constexpr flag::Table tbl{{
 *   {.name="--help", .desc="Print this help message", .alias="-h", .bind=&help},
 *   // so on...
 * }};
 * @endcode
*/
template <std::size_t N>
struct Table {
  std::array<Spec, N> specs;

  consteval Table(const Spec (&s)[N]) {
    for (size_t i = 0; i < N; i++) specs[i] = s[i];

    for (size_t i = 0; i < N; i++) {
      check_spec(specs[i]);
      for (size_t j = i + 1; j < N; j++) check_collision(specs[i], specs[j]);
    }
  }

  static consteval void check_name(std::string_view n, bool toggle)
  {
    if (n.find('=') != n.npos) throw "Flag name or alias should NOT contain '='";

    if (toggle) {
      if (n.starts_with('-')) throw "Toggle name or alias should NOT start with '-'";
    } else {
      if (!n.starts_with('-')) throw "Flag that's not toggle name or alias must start with '-'";
      if (n == "-" || n == "--") throw "'-' and '--' are reserved";
    }
  }

  static consteval void check_spec(const Spec &s)
  {
    if (s.name.empty()) throw "Flag name is empty!";
    check_name(s.name, s.is_toggle());
    if (!s.alias.empty()) check_name(s.alias, s.is_toggle());
    if (s.name == s.alias) throw "Flag's name and alias literally same";

    const bool null = std::visit([&](auto b) {
      if constexpr (std::same_as<decltype(b), Toggle>) return b.set == nullptr;
      else return b == nullptr;
    }, s.bind);

    if (null) throw "Flag is NOT bound to a variable!";
  }

  static consteval void check_collision(const Spec &l, const Spec &r)
  {
    for (const auto &ls : l.spellings()) {
      for (const auto &rs : r.spellings()) {
        if (!ls.body.empty() && !rs.body.empty() && ls == rs)
          throw "Two flags have same spelling (name, alias or toggle (-f/-fno) form)";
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

    static constexpr std::string_view
      obracket      = "[",
      cbracket      = "]",
      defval_prefix = "[=",
      defval_suffix = "]",
      defval_on     = "on",
      defval_off    = "off",
      defval_nodef  = "?";

    constexpr std::string_view prefix =
      detail::join_strings<toggle_prefix, obracket, toggle_no, cbracket>::value;

    bool colored_tty = is_colored_tty(f);
    auto clr_lbl = colored_tty ? detail::BASH_LABEL : "";
    auto clr_rst = colored_tty ? detail::BASH_RESET : "";
    auto clr_cyn = colored_tty ? detail::BASH_CYAN : "";

    detail::println(f, "{}Usage{}: {}{}{} {}",
                    clr_lbl, clr_rst, clr_cyn, prog, clr_rst, usage_str);
    detail::println(f, "{}Options{}:", clr_lbl, clr_rst);

    auto compute = [&](const Spec &s) {
      struct {
        std::variant<std::monostate, std::string_view, int, bool> default_value;
        std::string_view prefix;
        size_t alias_sz, name_sz, desc_sz;
        bool is_togg;
      } r = {
        .prefix   = "",
        .alias_sz = s.alias.size(),
        .name_sz  = s.name.size(),
        .desc_sz  = s.desc.size(),
        .is_togg  = s.is_toggle(),
      };

      auto visitor = [&](const auto &self, auto b) -> decltype(r.default_value) {
        using B = decltype(b);
        if constexpr (std::same_as<B, Toggle>) {
          if (std::holds_alternative<std::monostate>(b.value))
            return *b.set;
          else
            return std::visit([&](auto b){ return self(self, b); }, b.value);
        } else if constexpr (std::same_as<B, std::optional<int> *> ||
          std::same_as<B, std::optional<std::string_view> *>) {
          if (b->has_value()) return b->value();
          return std::monostate{};
        } else if constexpr (std::same_as<B, std::string_view *> ||
          std::same_as<B, int *>) {
          return *b;
        } else if constexpr (std::same_as<B, bool *>) {
          return *b;
        } else if constexpr (std::same_as<B, std::monostate>) {
          return b;
        } else static_assert(detail::always_false_v<B>, "T: not in variant");
      };

      r.default_value = std::visit([&](auto b) { return visitor(visitor, b); }, s.bind);

      size_t value_size = 0;
      auto *defvalp = &r.default_value;
      if (int *i = std::get_if<int>(defvalp)) {
        value_size = *i < 0 ? 1 : 0;
        do {
          ++value_size;
          *i /= 10;
        } while (*i != 0);
      } else if (bool *b = std::get_if<bool>(defvalp)) {
        value_size = *b ? defval_on.size() : defval_off.size();
      } else if (std::get_if<std::monostate>(defvalp)) {
        value_size = defval_nodef.size();
      } else if (auto *s = std::get_if<std::string_view>(defvalp)) {
        value_size = s->size() + 2; // 2: quotes
      }
      r.desc_sz += value_size + defval_prefix.size() + defval_suffix.size() + 1; // 1: space

      if (r.is_togg) {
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

    for (const Spec &s : specs) {
      auto fixed = compute(s);
      const bool has_alias = s.alias.size() > 0;

      detail::print(f, "{:<{}}│ ", "", offset);

      if (has_alias) {
        detail::print(f, "{:<{}}{}{}", "", alias_w - fixed.alias_sz, fixed.prefix, s.alias);
      } else {
        detail::print(f, "{:<{}}", "", alias_w);
      }

      detail::print(f, " │ {}{} {:<{}}│ {} ",
                      fixed.prefix,
                      s.name,
                      "", name_w - fixed.name_sz,
                      s.desc);

      detail::print("{}", defval_prefix);

      auto *defvalp = &fixed.default_value;
      if (int *i = std::get_if<int>(defvalp)) {
        detail::print("{}", *i);
      } else if (bool *b = std::get_if<bool>(defvalp)) {
        detail::print("{}", *b ? defval_on : defval_off);
      } else if (std::holds_alternative<std::monostate>(*defvalp)) {
        detail::print("{}", defval_nodef);
      } else {
        detail::print("\"{}\"", std::get<std::string_view>(*defvalp));
      }

      detail::println("{}{:<{}} │", defval_suffix, "", desc_w - fixed.desc_sz);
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
 * It's pull-based parser; you, the developer, organize the loop and before that,
 * you must construct this class.
 *
 * Constructor takes commands table. This is the source-of-truth of next()
 * When it's constructed, next() can be called
*/
template <size_t N>
class Parser {
public:
  // Instead of getters, we directly made'em public

  /** Current flag name, or the argument itself if positional / unrecognized */
  std::string_view current{};

  /** True if current is a positional argument */
  bool positional = false;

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
    positional = false;

    const char *argp = shift(argc, argv);
    if (!argp) return false; // end case
    std::string_view arg = argp;

    // every arg after '--' is positional
    if (!m_flags_done && arg == "--") {
      m_flags_done = true;
      return next(argc, argv);
    }

    current = arg;

    // args without prefix '-' or everything after '-' is positional
    if (m_flags_done || arg == "-" || !arg.starts_with('-')) {
      positional = true;
      return true;
    }

    bool has_inline = false;
    std::optional<std::string_view> inline_val = std::nullopt;
    if (auto eq = arg.find('='); eq != arg.npos) { // inline values
      if (eq != arg.size() - 1) inline_val = arg.substr(eq + 1);
      arg = arg.substr(0, eq);
      has_inline = true;
      current = arg; // current is just normalized form
    }

    const auto [s, sp_idx] = find(arg);
    if (!s) {
      error = Error::UnrecognizedOption;
      return true;
    }

    bool takes_value = false;
    bool value_required = true;
    if (auto *t = std::get_if<Toggle>(&s->bind); t) {
      *t->set = sp_idx % 2 == 0; // even: -f, odd: -fno-
      takes_value = !std::holds_alternative<std::monostate>(t->value);
      value_required = false;
    } else {
      takes_value = !s->is_switch();
    }

    std::optional<std::string_view> value = std::nullopt;
    if (takes_value) {
      if (has_inline) {
        if (!inline_val && value_required) {
          error = Error::NoValueProvided;
          return true;
        }
        if (inline_val) value = *inline_val;
      } else {
        const char *valp = shift(argc, argv);
        if (!valp && value_required) {
          error = Error::NoValueProvided;
          return true;
        }
        if (valp) value = valp;
      }
    }

    if (!takes_value && has_inline) {
      error = Error::InvalidValue;
      return true;
    }

    auto handle_value = [&](auto &variant) {
      std::visit([&](auto b) -> void {
        using B = decltype(b);
        if constexpr (std::same_as<B, int *> ||
          std::same_as<B, std::optional<int> *>) {
          if (!value) return;
          const char *end = value->data() + value->size();
          int out;
          auto [ptr, ec] = std::from_chars(value->data(), end, out);
          if (ec != std::errc{} || ptr != end) {
            error = Error::InvalidValue;
          } else *b = out;
        } else if constexpr (std::same_as<B, std::string_view *> ||
          std::same_as<B, std::optional<std::string_view> *>) {
          if (value) *b = *value;
        } else if constexpr (std::same_as<B, bool *>) {
          *b = true;
        }
      }, variant);
    };

    if (auto *it = std::get_if<Toggle>(&s->bind)) handle_value(it->value);
    else handle_value(s->bind);

    return true;
  }

private:
  std::array<Spec, N> m_specs;
  bool m_flags_done = false;

  constexpr std::pair<const Spec *, size_t> find(std::string_view name) const {
    // arg = -fbaz, -fno-baz, --bar
    for (const Spec &s : m_specs) {
      auto forms = s.spellings();
      for (size_t i = 0; i < forms.size(); i++) {
        if (forms[i].body.empty() || forms[i] != detail::Spelling::make(name)) continue;
        return {&s, i};
      }
    }
    return {};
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
