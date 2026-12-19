#ifndef FLAG_HPP
#define FLAG_HPP

#include <cassert>
#include <optional>
#include <charconv>
#include <string_view>
#include <cstdio>
#include <source_location>

namespace flag {
inline const char *shift(int &argc, char **&argv)
{ return argc == 0 ? nullptr : (argc--, *argv++); }

enum class Kind : unsigned char {
  None = 0,
  Bool = 1 << 0,
  Int = 1 << 1,
  Str = 1 << 2,
  Directive = 1 << 3,
};

inline constexpr Kind operator |(Kind lhs, Kind rhs) {
  return static_cast<Kind>(
    static_cast<std::underlying_type_t<Kind>>(lhs) |
    static_cast<std::underlying_type_t<Kind>>(rhs)
  );
}

inline constexpr Kind& operator |=(Kind& lhs, Kind rhs)
{ lhs = lhs | rhs; return lhs; }

inline constexpr Kind operator &(Kind lhs, Kind rhs) {
  return static_cast<Kind>(
    static_cast<std::underlying_type_t<Kind>>(lhs) &
    static_cast<std::underlying_type_t<Kind>>(rhs)
  );
}

inline constexpr bool operator ==(Kind lhs, Kind rhs) {
  return static_cast<std::underlying_type_t<Kind>>(lhs) ==
         static_cast<std::underlying_type_t<Kind>>(rhs);
}

inline constexpr bool operator !=(Kind lhs, Kind rhs)
{ return !(lhs == rhs); }

inline constexpr bool is_set(Kind perms, Kind value)
{ return (perms & value) != Kind::None; }

struct Spec {
  std::string_view name;
  std::string_view desc{};
  std::string_view alias{};
  Kind kind = Kind::Bool;
  std::source_location defined_at = std::source_location::current();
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
        if (chopped.starts_with("no-")) { dir_no = true; arg.remove_prefix(3); }
        auto idx = find(chopped);
        if (idx != N && is_set(m_specs[idx].kind, Kind::Directive)) arg = chopped;
      }

      auto idx = find(arg);
      if (idx == N) {
        std::fprintf(stderr, "ERROR: unknown option: %.*s\n", (int)arg.size(), arg.data());
        return false;
      }

      if (is_set(m_specs[idx].kind, Kind::Directive)) m_vals[idx].set = !dir_no;
      else m_vals[idx].set = true;
      if (is_set(m_specs[idx].kind, Kind::Str)) {
        if (inline_val.has_value()) m_vals[idx].str = *inline_val;
        else if (i + 1 < argc)      m_vals[idx].str = argv[++i];
        else {
          std::fprintf(stderr, "ERROR: %.*s requires a value\n", (int)arg.size(), arg.data());
          return false;
        }
      }
      if (is_set(m_specs[idx].kind, Kind::Bool)) continue;
    }

    argc = out;
    argv[argc] = nullptr;
    return true;
  }

  // Get if a flag is set (provided for boolean, no -fno-* provided for directives) or not
  bool has(std::string_view name) const {
    auto idx = find(name);
    assert(idx != N);
    return m_vals[idx].set;
  }

  // Get string value of certain flag
  // Flag can be --key=value or --key value
  std::string_view get(std::string_view name, std::string_view def = {}) const
  {
    size_t idx = find(name);
    if (idx == N) return {};
    const auto &v = m_vals[idx];
    return v.set ? v.str : def;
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
    std::fprintf(f, "Usage: %s %.*s\n", prog, (int)m_usage_str.size(), m_usage_str.data());
    std::fprintf(f, "Options:\n");
    constexpr int fno_s = sizeof("-fno-")-1;
    constexpr int f_s   = sizeof("-f")-1;
    int max_alias_size, max_name_size = 0;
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
