#pragma once

#include <string>
#include "parser.hpp"
#include <unordered_map>

enum class SymbolType {
  Global, Function, Extrn, Auto, Param
};

struct Symbol {
  SymbolType type;
  Location loc;
  bool is_vector = false;
  std::optional<int64_t> size;
  int slot = -1; // stack slot index for Auto/Param
};

using Symbols = std::unordered_map<std::string_view, Symbol>;

struct Scope {
  Scope *parent = nullptr;
  Symbols symbols;

  template <typename F> requires std::invocable<F, Location, std::string_view>
  void add_extrn(ExtrnDecl &ed, F on_collision) {
    for (Node *n : ed.names) {
      auto name = std::get<Name>(*n).name;
      if (symbols.contains(name)) {
        on_collision(n->loc, name);
        continue;
      }
      symbols[name] = {.type=SymbolType::Extrn, .loc=n->loc};
    }
  }

  template <typename F> requires std::invocable<F, Location, std::string_view>
  void add_auto(AutoDecl &ad, F on_collision)
  {
    for (Node *n : ad.vars) {
      auto av = std::get<AutoVar>(*n);
      if (symbols.contains(av.name)) {
        on_collision(n->loc, av.name);
        continue;
      }
      if (av.size) {
        symbols[av.name] = {.type=SymbolType::Auto, .loc=n->loc, .is_vector=true, .size=*av.size + 1};
      } else
        symbols[av.name] = {.type=SymbolType::Auto, .loc=n->loc};
    }
  }

  Symbol *lookup(std::string_view name)
  {
    for (Scope *s = this; s; s = s->parent) {
      if (auto it = s->symbols.find(name); it != s->symbols.end()) return &it->second;
    }
    return nullptr;
  }
};

using Reg = int;

enum class OperandType {
  Reg, Imm, Global, Slot, Str
};

struct Operand {
  OperandType type;
  int64_t imm = 0;
  std::string_view name;
  int idx = 0;
};

struct GlobalData {
  bool is_vector;
  size_t words;
  std::vector<Operand> inits;
};

enum class Op {
  Load, Store, Call, Ret
};

struct Instr {
  Op op;
  Operand dst, a, b;
  std::vector<Operand> args; // for function calls
};

struct BasicBlock {
  std::string_view label;
  std::vector<Instr> instrs;
};

struct Function {
  std::vector<BasicBlock> blocks;
  Scope *scope;
  int nparams;
  int nslots; // auto + vector space
};

struct Module {
  std::unordered_map<std::string_view, Function> functions;
  std::unordered_map<std::string_view, GlobalData> globals;
  std::vector<std::string> strings;
};

class IR {
  const File &m_tu;
  Module m_module{};
  Scope m_global{};

  void generate_func(const FunDef &func);
  void generate_global(const VarDef &var);
  // TODO: generate while auto and other statements...

  void declare_global(Node *var);
  void define_function(Node *func);

  // Makers for operand
  Operand make_str(const std::string &str);
  Operand make_imm(int64_t val) {
    return Operand{.type=OperandType::Imm, .imm=val};
  }
  Operand const_operand(Node *n);

  struct ReportErrorOpts {
    size_t off = 0, len = 1;
  };

  template <typename... Args>
  void report_error(Location loc, ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args)
  {
    std::string msg = std::format(fmt, std::forward<Args>(args)...);

    auto l = m_tu.line(loc.row);
    eprintln("{}:{}:{}: error: {}", m_tu.name, loc.row + 1, loc.col, msg);
    eprintln("{:5} | {}", loc.row + 1, l);
    eprintln("      | {}{}", std::string(loc.col + opts.off, ' '), std::string(std::max<size_t>(opts.len, 1), '^'));
  }

  template <typename... Args>
  void report_error(Location loc, std::format_string<Args...> fmt, Args &&...args)
  { report_error(loc, {}, fmt, std::forward<Args>(args)...); }

public:
  IR(const File &f) : m_tu(f) {}

  Module generate(Program program);
};
