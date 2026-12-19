/**
 * @file flag.hpp
 * @brief Command line flags parser in C++20
 * @author ilpeN
 *
 * Usage:
 * @code
 * #include "flag.hpp"
 *
 * // This table is checked at compile-time if any redefinition happened or not
 * constexpr flag::Table tbl{{
 *   {.name="--help", .desc="Print this help message", .alias="-h"},
 *   {.name="--foo",  .desc="Foo", .alias="-f", .kind=flag::Kind::Str},
 *   {.name="--bar",  .desc="Bar", .alias="-b", .kind=flag::Kind::Int},
 * }};
 *
 * int main(int argc, char **argv) {
 *   const char *program_name = *argv;
 *   flag::Parser p{tbl};
 *   // argv should contain program name
 *   // It pops argc and argv it parsed
 *   if (!p.parse(argc, argv)) {
 *     p.usage(program_name, stderr);
 *     return 1;
 *   }
 *
 *   // Check if bool flag is set/provided
 *   if (p.has("--help")) {
 *     p.usage(program_name, stdout);
 *     return 0;
 *   }
 *
 *   if (auto f = p.get("--foo"); f) { // get() returns std::optional<std::string_view>
 *     std::cout << *f << std::endl;
 *     return 0;
 *   }
 *
 *   if (auto b = p.get_int("--bar"); b) { // get_int() returns std::optional<int>
 *     // Also you can specify integer value through template args:
 *     // p.get_int<size_t>("--bar");
 *     // But default is int and it should be 'std::integral' type
 *     std::cout << *b << std::endl;
 *     return 0;
 *   }
 * }
 * @endcode
 *
 * @copyright MIT License
*/
#ifndef FLAG_HPP
#define FLAG_HPP

#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstdarg>
#include <optional>
#include <algorithm>
#include <charconv>
#include <string_view>
#include <source_location>
#include <array>

namespace flag {

/**
 * @brief Shift 1 arg from command line arguments
*/
inline const char *shift(int &argc, char **&argv)
{ return argc == 0 ? nullptr : (argc--, *argv++); }

/**
 * @brief Kind of a flag
 * This enumeration can be used as bitwise flags.
 * But only merging Str/Int and Directive makes sense
 * if you want something like this: -fsanitize=address
*/
enum class Kind : unsigned char {
  None = 0,
  Bool = 1 << 0, /**< Set the flag if it's provided or not (default) */
  Int = 1 << 1, /**< Interpret the value as integer (value is mandatory) */
  Str = 1 << 2, /**< Interpret the value as string (value is mandatory) */
  /**
     -fXXX flag in gcc/clang, Flag name is directive itself. (Do NOT put -fname in table)
      automatically adds -f and -fno- prefixes and creates same flag with -fno- variant
      Automatically adds "Enables/Disables" to the beginning of description
      @code
      {.name="merge-strings", .desc="string merging", .kind=flag::Kind::Directive}
      // This will create -fmerge-strings and -fno-merge-strings flags
      // And description'll be "Enables string merging" for -fmerge-strings
      // or "Disables string merging" for -fno-merge-strings
      @endcode
      You can add Str kind if that directive has to have a value
      For instance: -fsanitize=XXX flag implementation would be:
      @code
      {.name="sanitize", .desc="sanitizers", .kind=flag::Kind::Directive|flag::Kind::Str}
      // "-fsanitize=address", "-fsanitize address",
      // "-fno-sanitize=address" or "-fno-sanitize address" is valid
      @endcode
      Also you can do this stuff with Int instead of Str.
      But as soon as you put Str or Int value becomes mandatory
   */
  Directive = 1 << 3,
};

// Operator overloads for Kind enum
inline constexpr Kind operator|(Kind lhs, Kind rhs) {
  return static_cast<Kind>(
    static_cast<std::underlying_type_t<Kind>>(lhs) |
    static_cast<std::underlying_type_t<Kind>>(rhs)
  );
}

inline constexpr Kind& operator|=(Kind& lhs, Kind rhs)
{ lhs = lhs | rhs; return lhs; }

inline constexpr Kind operator&(Kind lhs, Kind rhs) {
  return static_cast<Kind>(
    static_cast<std::underlying_type_t<Kind>>(lhs) &
    static_cast<std::underlying_type_t<Kind>>(rhs)
  );
}

inline constexpr bool operator==(Kind lhs, Kind rhs) {
  return static_cast<std::underlying_type_t<Kind>>(lhs) ==
         static_cast<std::underlying_type_t<Kind>>(rhs);
}

inline constexpr bool operator!=(Kind lhs, Kind rhs)
{ return !(lhs == rhs); }

inline constexpr bool is_set(Kind flags, Kind value)
{ return (flags & value) != Kind::None; }

/**
 * @brief Defines specification of a flag
 * You construct these to create the table
 * If kind is Directive, name and desc is not final thing
*/
struct Spec {
  std::string_view name; /**< Name should be exact match for flag (you have to write '--' or '-' if you want short/long options) */
  std::string_view desc{}; /**< Description of the flag */
  std::string_view alias{}; /**< Alias to this flag */
  Kind kind = Kind::Bool; /**< Kind of flag @see Kind enum */
  std::source_location defined_at = std::source_location::current(); /**< Location where this flag is defined at source code */
};

template <std::size_t N>
struct Table {
  std::array<Spec, N> specs;

  consteval Table(const Spec (&s)[N]) {
    for (size_t i = 0; i < N; i++) specs[i] = s[i];

    for (size_t i = 0; i < N; i++) {
      for (size_t j = i + 1; j < N; j++) {
        if (specs[i].name == specs[j].name)
          throw "flag redefinition";
      }
    }
  }
};

struct Value {
  bool set = false;
  bool provided = false; // True if -f directive is provided false if -fno is provided
  std::string_view str{};
};

template <std::size_t N>
class Parser {
  std::array<Spec, N> m_specs;
  std::array<Value, N> m_vals{};
  std::string_view m_usage_str = "[...OPTIONS]";

  constexpr std::size_t find(std::string_view n) const
  {
    for (std::size_t i = 0; i < N; ++i) {
      if (m_specs[i].name == n || (!m_specs[i].alias.empty() && m_specs[i].alias == n))
        return i;
    }
    return N;
  }

  void report_error(const char *fmt, ...) const {
    fprintf(stderr, "ERROR: ");
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
  }

public:
  constexpr explicit Parser(const Table<N> &tbl) : m_specs(tbl.specs) {}

  // Usage string is what you put after program name in usage()
  // It'll look like this: "Usage: <program_name> <usage_str>"
  void set_usage_str(std::string_view usage_str)
  { m_usage_str = usage_str; }

  // @Precondition: argv should contain program name or it'll skip first option
  bool parse(int &argc, char **&argv)
  {
    int out = 1;
    for (int i = 1; i < argc; i++) {
      std::string_view arg = argv[i];

      if (arg == "--") {
        i++;
        for (; i < argc; i++) argv[out++] = argv[i];
        break;
      }

      if (!arg.starts_with('-') || arg == "-") {
        argv[out++] = argv[i];
        continue;
      }

      // Inline arguments: --key=value
      std::optional<std::string_view> inline_val = std::nullopt;
      if (auto eq = arg.find('='); eq != arg.npos) {
        inline_val = arg.substr(eq + 1);
        arg = arg.substr(0, eq);
      }

      bool dir_no = false;
      if (arg.starts_with("-f")) {
        auto chopped = arg;
        chopped.remove_prefix(2);
        bool no = false;
        if (chopped.starts_with("no-")) { no = true; chopped.remove_prefix(3); }
        auto idx = find(chopped);
        if (idx != N && is_set(m_specs[idx].kind, Kind::Directive)) {
          arg = chopped;
          dir_no = no;
        }
      }

      auto idx = find(arg);
      if (idx == N) {
        report_error("unknown option: %.*s", (int)arg.size(), arg.data());
        return false;
      }

      auto &v = m_vals[idx];
      auto &k = m_specs[idx].kind;

      if (is_set(k, Kind::Directive)) v.provided = !dir_no;
      v.set = true;

      if (is_set(k, Kind::Str|Kind::Int)) {
        if (inline_val.has_value()) v.str = *inline_val;
        else if (i + 1 < argc)      v.str = argv[++i];
        else {
          report_error("%.*s requires %s value", (int)arg.size(), arg.data(),
                      is_set(k, Kind::Str) ? "a string" : "an integer");
          return false;
        }
      }
      if (is_set(k, Kind::Bool)) continue;
    }

    argc = out;
    argv[argc] = nullptr;
    return true;
  }

  // Get if a flag is set or not
  bool has(std::string_view name) const {
    auto idx = find(name);
    if (idx == N) return false;
    return m_vals[idx].set;
  }

  // Returns true if a directive is provided with -fXXX false if -fno-XXX
  bool provided(std::string_view name) const {
    auto idx = find(name);
    if (idx == N) return false;
    return m_vals[idx].provided;
  }

  // Get string value of certain flag
  // Flag can be --key=value or --key value
  std::string_view get(std::string_view name, std::string_view def) const
  {
    size_t idx = find(name);
    if (idx == N) return def;
    const auto &v = m_vals[idx];
    return v.set ? v.str : def;
  }

  std::optional<std::string_view> get(std::string_view name) const
  {
    size_t idx = find(name);
    if (idx == N) return std::nullopt;
    const auto &v = m_vals[idx];
    if (v.set) return v.str;
    return std::nullopt;
  }

  // Get a flag's value as any integral type (default is int)
  template <std::integral Integer = int>
  std::optional<Integer> get_int(std::string_view name, Integer def = {}) const
  {
    size_t idx = find(name);
    if (idx == N) return std::nullopt;
    const auto &v = m_vals[idx];
    Integer out = def;
    auto [p, ec] = std::from_chars(v.str.data(), v.str.data() + v.str.size(), out);
    if (!v.set || ec != std::errc{} || p != v.str.data() + v.str.size()) return std::nullopt;
    return out;
  }

  // Print usage and options
  // Copyright: https://github.com/ilpenSE
  void usage(const char *prog, FILE *f = stdout) const
  {
    fprintf(f, "Usage: %s %.*s\n", prog, (int)m_usage_str.size(), m_usage_str.data());
    fprintf(f, "Options:\n");
    constexpr int fno_s = sizeof("-fno-")-1;
    constexpr int f_s   = sizeof("-f")-1;
    int max_alias_size = 0, max_name_size = 0;
    for (const auto &s : m_specs) {
      max_alias_size = std::max<int>(max_alias_size, (int)s.alias.size());
      int n = (int)s.name.size();
      if (is_set(s.kind, Kind::Directive)) n += fno_s;
      max_name_size  = std::max<int>(max_name_size, n);
    }

    for (const auto &s : m_specs) {
      bool is_dir = is_set(s.kind, Kind::Directive);
      int n = fprintf(f, "  %-*.*s %c ",
                      max_alias_size,
                      (int)s.alias.size(), s.alias.data(),
                      s.alias.size() > 0 ? '|' : ' ');
      fprintf(f, "%s%.*s: %*s%s%.*s\n",
              is_dir ? "-f" : "",
              (int)s.name.size(), s.name.data(),
              max_name_size - ((int)s.name.size() + is_dir*f_s), "",
              is_dir ? "Enables " : "",
              (int)s.desc.size(), s.desc.data());
      if (is_dir) {
        fprintf(f, "%*s-fno-%.*s: %*sDisables %.*s\n",
                n, "",
                (int)s.name.size(), s.name.data(),
                max_name_size - ((int)s.name.size() + fno_s), "",
                (int)s.desc.size(), s.desc.data());
      }
    }
  }
};

template <size_t N>
Parser(const Table<N> &) -> Parser<N>;

} // namespace flag

#endif // FLAG_HPP
