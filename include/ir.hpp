#pragma once

#include "common.hpp"
#include <string>
#include "parser.hpp"
#include <unordered_map>

namespace ir {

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
} // namespace ir

SPECIALIZE_SV_FORMATTER_FOR(ir::SymbolType)

namespace ir {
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

using Symbols = std::unordered_map<std::string_view, Symbol>;

struct Scope {
  Scope *parent = nullptr;
  Symbols symbols;

  template <typename F> requires std::invocable<F, Location, std::string_view>
  void add_extrn(const ast::ExtrnDecl &ed, F on_collision) {
    for (const auto &[name, loc] : ed.names) {
      if (symbols.contains(name)) {
        on_collision(loc, name);
        continue;
      }
      symbols[name] = {.type=SymbolType::Extrn, .loc=loc};
    }
  }

  void add_extrn(const ast::ExtrnDecl &ed) {
    add_extrn(ed, [](Location, std::string_view){});
  }

  template <typename F> requires std::invocable<F, Location, std::string_view>
  void add_auto(const ast::AutoDecl &ad, int &nslots, F on_collision = {})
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

  void add_auto(const ast::ExtrnDecl &ed) {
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

#define OPERAND_TYPES \
  X(Reg) \
  X(Imm) \
  X(Global) \
  X(Slot) \
  X(Str) \
  X(Label) \
  X(Block)

enum class OperandType {
#define X(Enum) Enum,
OPERAND_TYPES
#undef X
};

constexpr std::string_view to_string(OperandType ot)
{
  switch (ot) {
#define X(Enum) case OperandType::Enum: return #Enum;
OPERAND_TYPES
#undef X
  default: return "<unknown>";
  }
}

struct Operand {
  OperandType type{};
  int64_t imm = 0;
  std::string_view name{};
  int idx = 0;

  std::string to_string() const
  {
    return std::format("{}({})", ir::to_string(type), effective_field());
  }

  constexpr std::string effective_field() const
  {
    switch (type) {
    case OperandType::Reg:
      return std::format("{}", idx);
    case OperandType::Imm:
      return std::format("{}", imm);
    case OperandType::Global:
    case OperandType::Label:
      return std::format("{}", name);
    case OperandType::Block:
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

#define UNARYOPS \
 X(None) \
 X(Not) \
 X(Neg) \

enum class UnaryOp {
#define X(E) E,
UNARYOPS
#undef X
};

constexpr std::string_view to_string(UnaryOp uo)
{
  switch (uo) {
#define X(E) case UnaryOp::E: return #E;
UNARYOPS
#undef X
  }
  return "Fuck C++ control flow analyzer";
}

#define BINOPS \
  X(None) \
  X(Add) \
  X(Sub) \
  X(Mult) \
  X(Div) \
  X(Mod) \
  X(And) \
  X(Or) \
  X(Shl) \
  X(Shr) \
  X(Gt) \
  X(Ge) \
  X(Lt) \
  X(Le) \
  X(Eq) \
  X(NotEq) \

enum class BinOp {
#define X(Enum) Enum,
  BINOPS
#undef X
};

constexpr std::string_view to_string(BinOp bo)
{
  switch (bo) {
#define X(Enum) case BinOp::Enum: return #Enum;
BINOPS
#undef X
  }
  return "Fuck C++ control flow analyzer";
}

#define OPS \
  X(None,   ) \
  X(Load,   Operand dst, src; ) \
  X(Store,  Operand dst, src; ) \
  X(Call,   Operand retval, callee; std::vector<Operand> args; ) \
  X(Ret,    Operand value; ) \
  X(AddrOf, Operand dst, value; ) \
  X(Binary, BinOp type; Operand dst, lhs, rhs; ) \
  X(Unary,  UnaryOp type; Operand dst, value; ) \
  X(Jmp,    Operand block; ) \
  X(Br,     Operand cond, then_b, else_b; ) \

#define X(StName, ...) struct StName { __VA_ARGS__ };
OPS
#undef X

using OpVariant = std::variant<
  std::monostate
  #define X(StName, ...) , StName
  OPS
  #undef X
>;

struct Op : OpVariant {
  using variant::variant;
  using variant::operator=;

  Op() = default;
  DISABLE_COPY(Op)
  DEFAULT_MOVE(Op)
  ~Op() = default;
};

constexpr std::string_view to_string(const Op &op)
{
  std::string_view result;
  std::visit(overloaded{
#define X(StName, ...) [&](const StName &){ result = #StName; },
OPS
#undef X
  }, op);
  return result;
}

constexpr UnaryOp unary_op_of(TokenType tt)
{
  switch (tt) {
  case TokenType::Minus: return UnaryOp::Neg;
  case TokenType::Not: return UnaryOp::Not;
  default: return UnaryOp::None;
  }
}

constexpr BinOp binop_of(TokenType tt)
{
  switch (tt) {
  case TokenType::PlusAssign:
  case TokenType::Plus:
    return BinOp::Add;
  case TokenType::MinusAssign:
  case TokenType::Minus:
    return BinOp::Sub;
  case TokenType::MulAssign:
  case TokenType::Asterisk:
    return BinOp::Mult;
  case TokenType::DivAssign:
  case TokenType::Slash:
    return BinOp::Div;
  case TokenType::ModAssign:
  case TokenType::Mod:
    return BinOp::Mod;
  case TokenType::AndAssign:
  case TokenType::Ampersand:
    return BinOp::And;
  case TokenType::OrAssign:
  case TokenType::Pipe:
    return BinOp::Or;
  case TokenType::ShlAssign:
  case TokenType::Shl:
    return BinOp::Shl;
  case TokenType::ShrAssign:
  case TokenType::Shr:
    return BinOp::Shr;
  case TokenType::Inc:
    return BinOp::Add;
  case TokenType::Dec:
    return BinOp::Sub;
  case TokenType::GreaterThan:
    return BinOp::Gt;
  case TokenType::LessThan:
    return BinOp::Lt;
  case TokenType::LessEq:
    return BinOp::Le;
  case TokenType::GreaterEq:
    return BinOp::Ge;
  case TokenType::EqEq:
    return BinOp::Eq;
  case TokenType::NotEq:
    return BinOp::NotEq;
  default: return BinOp::None;
  }
}

// Move-only, DO NOT COPY!!
// Compiler'll generate shit ton of error messages because Op isn't copyable
// And deleting copy ctor makes Block non-aggregate and so you cannot use
// C99's designated initializer on it. C++ is a fucking horrible language.
struct Block {
  std::string_view label{};
  std::vector<Op> ops{};
};
using BlockIdx = size_t;

struct Label {
  BlockIdx block;
  bool defined = false;
  bool used = false;
  Location loc{};
};

struct Switch {
  std::unordered_map<int64_t /* value */, BlockIdx> cases;
  BlockIdx end_b;
};

// Move-only, DO NOT COPY!!
// Compiler'll generate shit ton of error messages because Op isn't copyable
// And deleting copy ctor makes Function non-aggregate and so you cannot use
// C99's designated initializer on it. C++ is a fucking horrible language.
struct Function {
  std::vector<Block> blocks{};
  std::unordered_map<std::string_view, Label> labels;
  std::vector<Switch> switches;

  Scope scope{};
  int nparams = 0;
  int nslots = 0; // auto + vector space
  int next_reg = 0;

  BlockIdx current_block = 0; // blocks may reallocate, keep index instead of pointer

  Block &cur() { return blocks[current_block]; }

  // returns true if given block is "terminated"
  // so it ends with terminator operand (jmp/ret/br)
  bool is_terminated(BlockIdx idx)
  {
    auto &ops = blocks[idx].ops;
    if (ops.empty()) return false;
    return is_one_of<Jmp, Br, Ret>(ops.back());
  }
  bool is_terminated() { return is_terminated(current_block); }

  void set_block(BlockIdx idx)
  { current_block = idx; }

  BlockIdx new_block(std::string_view name)
  {
    blocks.push_back({.label=name});
    return blocks.size() - 1;
  }

  Label &label_info(std::string_view name)
  {
    auto [it, inserted] = labels.try_emplace(name);
    if (inserted) it->second.block = new_block(name);
    return it->second;
  }
};

struct Module {
  std::unordered_map<std::string_view, Function> functions;
  std::unordered_map<std::string_view, GlobalData> globals;
  std::vector<std::string> strings;

  // Converts IR to human-readable string
  std::string to_string(size_t indent = 4);
};
} // namespace ir

SPECIALIZE_STR_FORMATTER_FOR_STRUCT(ir::Symbol)

class IR {
  const File &m_tu;
  ir::Module m_module{};
  ir::Scope m_global{};
  size_t m_nerr = 0;

  void generate_func(const ast::FunDef &func);
  void generate_global(const ast::VarDef &var);
  // TODO: generate while auto and other statements...

  void declare_global(const ast::VarDef &var);
  void define_function(const ast::FunDef &func);
  void generate_stmt      (ir::Function &fn, const ast::Node *stmt);
  void generate_ifstmt    (ir::Function &fn, const ast::IfStmt &s);
  void generate_whilestmt (ir::Function &fn, const ast::WhileStmt &s);
  void generate_switchstmt(ir::Function &fn, const ast::SwitchStmt &s);
  void generate_caselabel (ir::Function &fn, const ast::CaseLabel &s, Location loc);
  void generate_return    (ir::Function &fn, const ast::ReturnStmt &s);
  void generate_ternary   (ir::Function &fn, const ast::Ternary &t, ir::Operand &out);
  void generate_goto      (ir::Function &fn, const ast::GotoStmt &s, Location loc);
  void generate_label     (ir::Function &fn, const ast::Label &l, Location loc);

  template <typename ThenF, typename ElseF>
  requires std::invocable<ThenF, const ast::Node *> && std::invocable<ElseF, const ast::Node *>
  void generate_conditional(ir::Function &fn, const ast::Node *cond,
                            const ast::Node *then_case, const ast::Node *else_case,
                            ThenF on_then, ElseF on_else)
  {
    auto then_b = fn.new_block("cond.then");
    auto else_b = else_case ? fn.new_block("cond.else") : -1;
    auto end_b = fn.new_block("cond.end");

    auto condition = expr_operand(fn, cond);

    emit(fn, ir::Br{.cond=condition,
                    .then_b=make_block(then_b),
                    .else_b=make_block(else_case ? else_b : end_b)});

    fn.set_block(then_b);
    on_then(then_case);
    emit_jmp_if_open(fn, end_b);

    if (else_case) {
      fn.set_block(else_b);
      on_else(else_case);
      emit_jmp_if_open(fn, end_b);
    }

    fn.set_block(end_b);
  }

  // Makers for operand
  ir::Operand make_str(const std::string &str);
  ir::Operand make_block(int idx)
  { return {.type=ir::OperandType::Block, .idx=idx}; }

  ir::Operand const_operand(const ir::Scope &scope, const ast::Node *n);
  ir::Operand expr_operand(ir::Function &fn, const ast::Node *n);
  ir::Operand lvalue_operand(ir::Function &fn, ast::Node *n);

  ir::Operand new_reg(ir::Function &fn)
  { return {.type=ir::OperandType::Reg, .idx=fn.next_reg++}; }

  ir::Operand emit_binop(ir::Function &fn, ir::BinOp op, const ir::Operand &lhs, const ir::Operand &rhs)
  {
    ir::Operand dst = new_reg(fn);
    emit(fn, ir::Binary{.type=op, .dst=dst, .lhs=lhs, .rhs=rhs});
    return dst;
  }

  ir::Operand emit_unary(ir::Function &fn, ir::UnaryOp op, const ir::Operand &s)
  {
    ir::Operand dst = new_reg(fn);
    emit(fn, ir::Unary{.type=op, .dst=dst, .value=s});
    return dst;
  }

  ir::Operand emit_load(ir::Function &fn, const ir::Operand &s)
  {
    ir::Operand dst = new_reg(fn);
    emit(fn, ir::Load{.dst=dst, .src=s});
    return dst;
  }

  ir::Operand emit_addrof(ir::Function &fn, const ir::Operand &s)
  {
    ir::Operand dst = new_reg(fn);
    emit(fn, ir::AddrOf{.dst=dst, .value=s});
    return dst;
  }

  ir::Operand emit_func(ir::Function &fn, const ir::Operand &callee, std::vector<ir::Operand> &&args)
  {
    ir::Operand retval = new_reg(fn);
    emit(fn, ir::Call{.retval=retval, .callee=callee, .args=std::move(args)});
    return retval;
  }

  void emit(ir::Function &fn, ir::Op &&op)
  { fn.cur().ops.push_back(std::move(op)); }

  void emit_store(ir::Function &fn, const ir::Operand &dst, const ir::Operand &src)
  { emit(fn, ir::Store{.dst=dst, .src=src}); }

  // BlockIdx versions
  void emit_jmp(ir::Function &func, const ir::BlockIdx &idx)
  { emit_jmp(func, make_block(idx)); }
  void emit_jmp_if_open(ir::Function &func, const ir::BlockIdx &idx)
  { emit_jmp_if_open(func, make_block(idx)); }

  // Operand versions
  void emit_jmp(ir::Function &func, const ir::Operand &block)
  { emit(func, ir::Jmp{.block=block}); }
  void emit_jmp_if_open(ir::Function &func, const ir::Operand &block)
  { if (!func.is_terminated()) emit_jmp(func, block); }

  void emit_ret(ir::Function &func, const ir::Operand &o)
  { emit(func, ir::Ret{.value=o}); }

  // Br with BlockIdx and Operand except condition, it's always Operand
  void emit_br(ir::Function &func, const ir::Operand &c, const ir::BlockIdx &t, const ir::BlockIdx &e)
  { emit(func, ir::Br{.cond=c, .then_b=make_block(t), .else_b=make_block(e)}); }
  void emit_br(ir::Function &func, const ir::Operand &c, const ir::Operand &t, const ir::Operand &e)
  { emit(func, ir::Br{.cond=c, .then_b=t, .else_b=e}); }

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
    m_nerr++;
  }

  template <typename... Args>
  void report_error(Location loc, std::format_string<Args...> fmt, Args &&...args)
  { report_error(loc, {}, fmt, std::forward<Args>(args)...); }

public:
  IR(const File &f) : m_tu(f) {}

  static ir::Operand make_imm(int64_t val) {
    return ir::Operand{.type=ir::OperandType::Imm, .imm=val};
  }

  auto error_count() { return m_nerr; }
  std::pair<ir::Module, ir::Scope> generate(const ast::Program &program);
};
