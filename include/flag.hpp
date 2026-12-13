#ifndef FLAG_HPP
#define FLAG_HPP

#include <optional>
#include <charconv>
#include <string_view>
#include <cstdio>
#include <source_location>

namespace flag {
inline const char *shift(int &argc, char **&argv)
{ return argc == 0 ? nullptr : (argc--, *argv++); }

enum class Kind : unsigned char { Bool, Int, Str };

struct Spec {
  std::string_view name;
  std::string_view alias{};
  std::string_view desc{};
  Kind kind = Kind::Bool;
  std::source_location defined_at;

  consteval Spec(std::string_view name, std::string_view desc, std::string_view alias = {}, Kind kind = Kind::Bool,
                 std::source_location loc = std::source_location::current())
  : name(name), alias(alias), desc(desc), kind(kind), defined_at(loc) {}
};

template <std::size_t N>
struct Table {
  std::array<Spec, N> specs;

  template <typename... S>
  constexpr Table(S... s) : specs{s...} {
    for (size_t i = 0; i < N; i++) {
      for (size_t j = i + 1; j < N; j++) {
        if (specs[i].name == specs[j].name)
          throw "flag redefinition";
      }
    }
  }
};

template <typename... S>
Table(S...) -> Table<sizeof...(S)>;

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

      auto idx = find(arg);
      if (idx == N) {
        std::fprintf(stderr, "ERROR: unknown option: %.*s\n", (int)arg.size(), arg.data());
        return false;
      }

      m_vals[idx].set = true;
      if (m_specs[idx].kind == Kind::Bool) continue;
      if (inline_val.has_value()) m_vals[idx].str = *inline_val;
      else if (i + 1 < argc)      m_vals[idx].str = argv[++i];
      else {
        std::fprintf(stderr, "ERROR: %.*s requires a value\n", (int)arg.size(), arg.data());
        return false;
      }
    }

    argc = out;
    argv[argc] = nullptr;
    return true;
  }

  // Get if a flag is set (provided) or not
  // get_bool can be alias to this
  bool has(std::string_view name) const { return m_vals[find(name)].set; }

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
  void usage(const char *prog, FILE *f = stdout) const
  {
    std::fprintf(f, "Usage: %s %.*s\n", prog, (int)m_usage_str.size(), m_usage_str.data());
    std::fprintf(f, "Options:\n");
    for (const auto &s : m_specs) {
      std::fprintf(stderr, "  %-4.*s %c %-14.*s: %.*s\n",
                   (int)s.alias.size(), s.alias.data(),
                   s.alias.size() > 0 ? '|' : ' ',
                   (int)s.name.size(), s.name.data(),
                   (int)s.desc.size(), s.desc.data());
    }
  }
};

template <size_t N>
Parser(const Table<N> &) -> Parser<N>;

} // namespace flag

#endif // FLAG_HPP
