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
  void add_extrn(const ExtrnDecl &ed, F on_collision) {
    for (Node *n : ed.names) {
      auto name = std::get<Name>(*n).name;
      if (symbols.contains(name)) {
        on_collision(n->loc, name);
        continue;
      }
      symbols[name] = {.type=SymbolType::Extrn, .loc=n->loc};
    }
  }

  void add_extrn(const ExtrnDecl &ed) {
    add_extrn(ed, [](Location, std::string_view){});
  }

  template <typename F> requires std::invocable<F, Location, std::string_view>
  void add_auto(const AutoDecl &ad, int &nslots, F on_collision = {})
  {
    for (Node *n : ad.vars) {
      auto av = std::get<AutoVar>(*n);
      if (symbols.contains(av.name)) {
        on_collision(n->loc, av.name);
        continue;
      }
      if (av.size) {
        symbols[av.name] = {.type=SymbolType::Auto, .loc=n->loc, .is_vector=true, .size=*av.size + 1, .slot=nslots};
        nslots += *av.size + 1;
      } else
        symbols[av.name] = {.type=SymbolType::Auto, .loc=n->loc, .slot=nslots++};
    }
  }

  void add_auto(const ExtrnDecl &ed) {
    add_extrn(ed, [](Location, std::string_view){});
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
  Reg, Imm, Global, Slot, Str, Label
};

constexpr std::string_view to_string(OperandType ot)
{
  switch (ot) {
  case OperandType::Reg: return "Reg";
  case OperandType::Imm: return "Imm";
  case OperandType::Global: return "Global";
  case OperandType::Str: return "Str";
  case OperandType::Slot: return "Slot";
  case OperandType::Label: return "Label";
  default: return "<unknown>";
  }
}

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
  None = 0, Load, Store, Call, Ret, AddrOf,
  Add, Sub, Mult, Div, Mod, And, Or, Shl, Shr,
  Not, Neg,
};

constexpr Op unary_op_of(TokenType tt)
{
  switch (tt) {
  case TokenType::Minus: return Op::Neg;
  case TokenType::Not: return Op::Not;
  default: return Op::None;
  }
}

constexpr Op binop_of(TokenType tt)
{
  switch (tt) {
  case TokenType::PlusAssign:
  case TokenType::Plus:
    return Op::Add;
  case TokenType::MinusAssign:
  case TokenType::Minus:
    return Op::Sub;
  case TokenType::MulAssign:
  case TokenType::Asterisk:
    return Op::Mult;
  case TokenType::DivAssign:
  case TokenType::Slash:
    return Op::Div;
  case TokenType::ModAssign:
  case TokenType::Mod:
    return Op::Mod;
  case TokenType::AndAssign:
  case TokenType::Ampersand:
    return Op::And;
  case TokenType::OrAssign:
  case TokenType::Pipe:
    return Op::Or;
  case TokenType::ShlAssign:
  case TokenType::Shl:
    return Op::Shl;
  case TokenType::ShrAssign:
  case TokenType::Shr:
    return Op::Shr;
  default: return Op::None;
  }
}

constexpr std::string_view to_string(Op op)
{
  switch (op) {
  case Op::None: return "None";
  case Op::Load: return "Load";
  case Op::Store: return "Store";
  case Op::Call: return "Call";
  case Op::Ret: return "Ret";
  case Op::AddrOf: return "AddrOf";
  case Op::Add: return "Add";
  case Op::Sub: return "Sub";
  case Op::Mult: return "Mult";
  case Op::Div: return "Div";
  case Op::Mod: return "Mod";
  case Op::And: return "And";
  case Op::Or: return "Or";
  case Op::Shl: return "Shl";
  case Op::Shr: return "Shr";
  case Op::Not: return "Not";
  case Op::Neg: return "Neg";
  default: return "<unknown>";
  }
}

struct Instr {
  Op op;
  std::optional<Operand> dst, a, b;
  std::vector<Operand> args; // for function calls
};

struct BasicBlock {
  std::string_view label{};
  std::vector<Instr> instrs{};
};

struct Function {
  std::vector<BasicBlock> blocks{};
  Scope *scope;
  int nparams = 0;
  int nslots = 0; // auto + vector space
  int next_reg = 0;

  BasicBlock *current_block = nullptr;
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
  Operand const_operand(Scope *scope, Node *n);
  Operand expr_operand(Function &fn, Node *n);
  Operand lvalue_operand(Function &fn, Node *n);


  Operand new_reg(Function &fn);

  void emit(Function &fn, const Instr &instr);
  Operand emit_binop (Function &func, TokenType op, const Operand &lhs, const Operand &rhs);
  Operand emit_unary (Function &func, Op op, const Operand &s);
  Operand emit_load  (Function &func, const Operand &s);
  Operand emit_addrof(Function &func, const Operand &s);
  Operand emit_func(Function &fn, const Operand &callee, std::vector<Operand> &&args);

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
