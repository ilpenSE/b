#pragma once

#include <string>
#include "parser.hpp"
#include <unordered_map>

#define SYMBOL_TYPES \
  X(Global) \
  X(Function) \
  X(Extrn) \
  X(Auto) \
  X(Param)

enum class SymbolType {
#define X(Enum) Enum,
SYMBOL_TYPES
#undef X
};

constexpr std::string_view to_string(SymbolType st)
{
  switch (st) {
#define X(Enum) case SymbolType::Enum: return #Enum;
SYMBOL_TYPES
#undef X
  default: return "<unknown>";
  }
}

SPECIALIZE_SV_FORMATTER_FOR(SymbolType);

struct Symbol {
  SymbolType type;
  Location loc;
  bool is_vector = false;
  std::optional<int64_t> size;
  int slot = -1; // stack slot index for Auto/Param

  std::string to_string() const {
    if (type == SymbolType::Auto || type == SymbolType::Param) {
      return std::format("Symbol{{.type={}, .slot={}, .loc={}}}", type, slot, loc);
    }

    return std::format("Symbol{{.type={}, .loc={}}}", type, loc);
  }
};

SPECIALIZE_STR_FORMATTER_FOR_STRUCT(Symbol);

using Symbols = std::unordered_map<std::string_view, Symbol>;

struct Scope {
  Scope *parent = nullptr;
  Symbols symbols;

  template <typename F> requires std::invocable<F, Location, std::string_view>
  void add_extrn(const ExtrnDecl &ed, F on_collision) {
    for (const auto &[name, loc] : ed.names) {
      if (symbols.contains(name)) {
        on_collision(loc, name);
        continue;
      }
      symbols[name] = {.type=SymbolType::Extrn, .loc=loc};
    }
  }

  void add_extrn(const ExtrnDecl &ed) {
    add_extrn(ed, [](Location, std::string_view){});
  }

  template <typename F> requires std::invocable<F, Location, std::string_view>
  void add_auto(const AutoDecl &ad, int &nslots, F on_collision = {})
  {
    for (const auto &[name, size, loc] : ad.vars) {
      if (symbols.contains(name)) {
        on_collision(loc, name);
        continue;
      }
      if (size) {
        symbols[name] = {.type=SymbolType::Auto, .loc=loc, .is_vector=true, .size=*size + 1, .slot=nslots};
        nslots += *size + 1;
      } else
        symbols[name] = {.type=SymbolType::Auto, .loc=loc, .slot=nslots++};
    }
  }

  void add_auto(const ExtrnDecl &ed) {
    add_extrn(ed, [](Location, std::string_view){});
  }

  std::optional<Symbol> lookup(std::string_view name) const
  {
    for (const Scope *s = this; s; s = s->parent) {
      if (auto it = s->symbols.find(name); it != s->symbols.end()) return it->second;
    }
    return std::nullopt;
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

  std::string to_string() const
  {
    return std::format("{}({})", ::to_string(type), effective_field());
  }

  constexpr std::string effective_field() const
  {
    switch (type) {
    case OperandType::Reg:
    case OperandType::Imm:
      return std::format("{}", imm);
    case OperandType::Global:
    case OperandType::Label:
      return std::format("{}", name);
    case OperandType::Str:
    case OperandType::Slot:
      return std::format("{}", idx);
    default: return "<unknown>";
    }
  }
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
  Scope scope{};
  int nparams = 0;
  int nslots = 0; // auto + vector space
  int next_reg = 0;

  BasicBlock *current_block = nullptr;
};

struct Module {
  std::unordered_map<std::string_view, Function> functions;
  std::unordered_map<std::string_view, GlobalData> globals;
  std::vector<std::string> strings;

  // Converts IR to human-readable string
  std::string to_string(size_t indent = 4);
};

class IR {
  const File &m_tu;
  Module m_module{};
  Scope m_global{};

  void generate_func(const FunDef &func);
  void generate_global(const VarDef &var);
  // TODO: generate while auto and other statements...

  void declare_global(const VarDef &var);
  void define_function(const FunDef &func);

  // Makers for operand
  Operand make_str(const std::string &str);

  Operand const_operand(const Scope &scope, Node *n);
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

  static Operand make_imm(int64_t val) {
    return Operand{.type=OperandType::Imm, .imm=val};
  }

  Module generate(Program program);
};
