#pragma once
#include <string_view>
#include <unordered_map>
#include "ir.hpp"

extern std::unordered_map<std::string_view, int> targets;

class Codegen {
public:
  Codegen(const Module &mod, const Scope &scope) : m_ir(mod), m_global(scope) {}

  std::string generate();

  using Register = std::string_view;
  using Imm = int64_t;

  struct Memory {
    Register reg;
    int64_t off = 0;

    std::string to_string()
    {
      // base + index * scale + displacement
      if (off == 0) return std::format("[{}]", reg);
      return std::format("[{}-{}]", reg, off);
    }
  };
private:
  const Module &m_ir;
  const Scope &m_global;
  std::string m_asm{};

  void indent() { m_asm.append(4, ' '); }

  constexpr std::optional<Register> call_reg(size_t n)
  {
    constexpr std::string_view tabl[] = {
      "rdi", "rsi", "rdx", "rcx", "r8", "r9",
    };
    if (n < sizeof(tabl)/sizeof(*tabl)) return tabl[n];
    return std::nullopt; // args on stack
  }

  template <typename... Args>
  void append(std::format_string<Args...> fmt, Args &&...args)
  {
    format_append(m_asm, fmt, std::forward<Args>(args)...);
  }

  void generate_lea(Register dst, Memory src)
  { append("lea {}, {}\n", dst, src.to_string()); }

  template <typename Dst, typename Src>
  requires (std::same_as<Dst, Register> || std::same_as<Dst, Memory>) &&
            (std::same_as<Src, Register> || std::same_as<Src, Imm>)
  void generate_mov(Dst dst, Src src)
  {
    append("mov ");

    if constexpr (std::is_same_v<Dst, Register>) {
      append("{}", dst);
    } else {
      m_asm += src.to_string();
    }

    append(", {}\n", src);
  }

  void generate_header();
  void generate_code();
  void generate_func(std::string_view name, const Function &fn);
  void generate_data();
  void generate_rodata();
};
