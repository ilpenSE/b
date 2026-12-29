#pragma once

#include "common.hpp"
#include <string>
#include "parser.hpp"
#include <unordered_map>
#include <cctype>

namespace ir {

#define SYMBOLS \
  X(Global,   bool is_vector = false; size_t size; ) \
  X(Function, ) \
  X(Extrn,    ) \
  X(Auto,     size_t size; int slot = -1; ) \
  X(Param,    int slot = -1;) \

namespace sym {
#define X(S, ...) struct S { __VA_ARGS__ };
SYMBOLS
#undef X
}

using SymbolVariant = variant_tail<
  void
#define X(S, ...) , sym::S
SYMBOLS
#undef X
>;

struct Symbol : SymbolVariant {
  using variant::variant;
  using variant::operator=;

  Location loc;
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
      symbols[name] = ir::sym::Extrn{};
      symbols[name].loc = loc;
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
      auto &s = symbols[name];
      if (size) {
        s = ir::sym::Auto{.size=*size, .slot=nslots};
        nslots += *size;
      } else s = ir::sym::Auto{.slot=nslots++};
      s.loc = loc;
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

using BlockIdx = int;

#define OPERANDS \
  X(Reg, int idx = 0; ) \
  X(Imm, int64_t imm = 0; ) \
  X(Glb, bool is_vector = false; std::string_view name{}; ) \
  X(Slt, int idx = 0; ) \
  X(Str, int idx = 0; ) \
  X(Lbl, std::string_view name{}; ) \
  X(Blk, BlockIdx idx = 0; ) \
  X(Nam, std::string_view name{}; ) \

namespace operand {
#define X(S, ...) \
  struct S { \
    __VA_ARGS__ \
    constexpr std::string_view to_string() const { return #S; } \
  };
OPERANDS
#undef X
  struct Ptr { operand::Reg reg{}; };
}

} // namespace ir

SPECIALIZE_FORMATTER_FOR(ir::operand::Reg, "%r{}", val.idx);
SPECIALIZE_FORMATTER_FOR(ir::operand::Str, "$str{}", val.idx);
SPECIALIZE_FORMATTER_FOR(ir::operand::Blk, ".L{}", val.idx);
SPECIALIZE_FORMATTER_FOR(ir::operand::Slt, "%m{}", val.idx);
SPECIALIZE_FORMATTER_FOR(ir::operand::Ptr, "[{}]", val.reg);

namespace ir {
using OperandVariant = variant_tail<
  void
  #define X(S, ...) , operand::S
  OPERANDS
  #undef X
>;

struct Operand : OperandVariant {
  using variant::variant;
  using variant::operator=;

  std::string to_string() const {
    return match(this,
      [&](const ir::operand::Lbl &v) { return std::format(".L{}", v.name); },
      [&](const ir::operand::Glb &v) { return std::format("${}", v.name); },
      [&](const ir::operand::Nam &v) { return std::format("${}", v.name); },
      [&](const ir::operand::Imm &v) { return std::format("#{}", v.imm);  },
      [&](const auto &v) { return std::format("{}", v); }
    );
  }
};

using PlaceVariant = std::variant<operand::Slt, operand::Glb, operand::Lbl, operand::Ptr, operand::Imm>;
struct Place : PlaceVariant {
  using PlaceVariant::PlaceVariant;
  using PlaceVariant::operator=;

  Operand to_operand() const {
    return match(*this,
                 [&](const operand::Ptr &ptr){ return ir::Operand{ptr.reg}; },
                 [&](const auto &v){ return ir::Operand{v}; });
  }

  std::string to_string() const {
    if (auto it = std::get_if<operand::Ptr>(this); it) {
      return std::format("{}", *it);
    }
    return to_operand().to_string();
  }
};

using PlaceOpt = std::optional<Place>;

struct GlobalData {
  bool is_vector;
  size_t words;
  std::vector<Operand> inits;
  Location loc;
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
  return "<unknown>";
}

#define OPS \
  X(None,   ) \
  X(Load,   ir::operand::Reg dst; Place src; ) \
  X(Store,  Place dst; Operand src; ) \
  X(Call,   ir::operand::Reg retval; ir::operand::Nam callee; std::vector<ir::Operand> args; ) \
  X(Ret,    Operand value; ) \
  X(AddrOf, ir::operand::Reg dst; Place value; ) \
  X(Binary, BinOp type;   ir::operand::Reg dst; Operand lhs, rhs; ) \
  X(Unary,  UnaryOp type; ir::operand::Reg dst; Operand value; ) \
  X(Jmp,    ir::operand::Blk block; ) \
  X(Br,     Operand cond; ir::operand::Blk then_b, else_b; ) \

#define X(StName, ...) struct StName { __VA_ARGS__ };
OPS
#undef X

using OpVariant = variant_tail<
  void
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
  case TokenType::CPlusAssign: case TokenType::PlusAssign: case TokenType::Plus:
    return BinOp::Add;

  case TokenType::CMinusAssign: case TokenType::MinusAssign: case TokenType::Minus:
    return BinOp::Sub;

  case TokenType::CMulAssign: case TokenType::MulAssign: case TokenType::Asterisk:
    return BinOp::Mult;

  case TokenType::CDivAssign: case TokenType::DivAssign: case TokenType::Slash:
    return BinOp::Div;

  case TokenType::CModAssign: case TokenType::ModAssign: case TokenType::Mod:
    return BinOp::Mod;

  case TokenType::CAndAssign: case TokenType::AndAssign: case TokenType::Ampersand:
    return BinOp::And;

  case TokenType::COrAssign: case TokenType::OrAssign: case TokenType::Pipe:
    return BinOp::Or;

  case TokenType::CShlAssign: case TokenType::ShlAssign: case TokenType::Shl:
    return BinOp::Shl;

  case TokenType::CShrAssign: case TokenType::ShrAssign: case TokenType::Shr:
    return BinOp::Shr;

  case TokenType::Inc:         return BinOp::Add;
  case TokenType::Dec:         return BinOp::Sub;
  case TokenType::GreaterThan: return BinOp::Gt;
  case TokenType::LessThan:    return BinOp::Lt;
  case TokenType::LessEq:      return BinOp::Le;
  case TokenType::GreaterEq:   return BinOp::Ge;
  case TokenType::EqEq:        return BinOp::Eq;
  case TokenType::NotEq:       return BinOp::NotEq;
  default:                     return BinOp::None;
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

struct Label {
  BlockIdx block;
  bool defined = false;
  bool used = false;
  Location loc{};
};

struct Case {
  BlockIdx idx;
  Location loc{};
};

struct Switch {
  std::unordered_map<int64_t /* value */, Case> cases;
  Case end_b;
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
    return holds_one_of<Jmp, Br, Ret>(ops.back());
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
  std::string to_string(size_t indent = 4) const;
};

using OperandOpt = std::optional<Operand>;

} // namespace ir

class IR {
  File &m_tu;
  const CompilerConfig &m_cfg;
  ir::Module m_module{};
  ir::Scope m_global{};

  void define_global(const ast::VarDef &var);
  void define_function(const ast::FunDef &func);
  void generate_stmt      (ir::Function &fn, const ast::Node *stmt);
  void generate_ifstmt    (ir::Function &fn, const ast::IfStmt &s);
  void generate_whilestmt (ir::Function &fn, const ast::WhileStmt &s);
  void generate_switchstmt(ir::Function &fn, const ast::SwitchStmt &s);
  void generate_caselabel (ir::Function &fn, const ast::CaseLabel &s, Location loc);
  void generate_return    (ir::Function &fn, const ast::ReturnStmt &s);
  void generate_ternary   (ir::Function &fn, const ast::Ternary &t, ir::operand::Slt &out);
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
    if (!condition) return;

    emit_br(fn, *condition, then_b, else_case ? else_b : end_b);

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
  ir::operand::Blk make_block(int idx)
  { return {idx}; }

  // Returns either Imm, Str, Glb (can fail)
  ir::OperandOpt const_operand(const ir::Scope &scope, const ast::Node *n);

  // Returns either Reg or what const_operand returns (can fail)
  ir::OperandOpt expr_operand(ir::Function &fn, const ast::Node *n);
  ir::PlaceOpt   lvalue_operand(ir::Function &fn, const ast::Node *n);

  ir::operand::Reg new_reg(ir::Function &fn)
  { return {fn.next_reg++}; }

  ir::Operand emit_binop(ir::Function &fn, ir::BinOp op, const ir::Operand &lhs, const ir::Operand &rhs)
  {
    auto dst = new_reg(fn);
    emit(fn, ir::Binary{.type=op, .dst=dst, .lhs=lhs, .rhs=rhs});
    return dst;
  }

  ir::Operand emit_unary(ir::Function &fn, ir::UnaryOp op, const ir::Operand &s)
  {
    auto dst = new_reg(fn);
    emit(fn, ir::Unary{.type=op, .dst=dst, .value=s});
    return dst;
  }

  ir::Operand emit_load(ir::Function &fn, const ir::Place &p)
  {
    auto dst = new_reg(fn);
    emit(fn, ir::Load{.dst=dst, .src=p});
    return dst;
  }

  ir::Operand emit_addrof(ir::Function &fn, const ir::Place &s)
  {
    auto dst = new_reg(fn);
    emit(fn, ir::AddrOf{.dst=dst, .value=s});
    return dst;
  }

  ir::Operand emit_func(ir::Function &fn, ir::operand::Nam callee, std::vector<ir::Operand> &&args)
  {
    auto retval = new_reg(fn);
    emit(fn, ir::Call{.retval=retval, .callee=callee, .args=std::move(args)});
    return retval;
  }

  void emit(ir::Function &fn, ir::Op &&op)
  { fn.cur().ops.push_back(std::move(op)); }

  void emit_store(ir::Function &fn, const ir::Place &dst, const ir::Operand &src)
  { emit(fn, ir::Store{.dst=dst, .src=src}); }

  // BlockIdx versions
  void emit_jmp(ir::Function &func, const ir::BlockIdx &idx)
  { emit_jmp(func, make_block(idx)); }
  void emit_jmp_if_open(ir::Function &func, const ir::BlockIdx &idx)
  { emit_jmp_if_open(func, make_block(idx)); }

  // Operand versions
  void emit_jmp(ir::Function &func, ir::operand::Blk block)
  { emit(func, ir::Jmp{.block=block}); }
  void emit_jmp_if_open(ir::Function &func, ir::operand::Blk block)
  { if (!func.is_terminated()) emit_jmp(func, block); }

  void emit_ret(ir::Function &func, const ir::Operand &o)
  { emit(func, ir::Ret{.value=o}); }

  // Br with BlockIdx and Operand except condition, it's always Operand
  void emit_br(ir::Function &func, const ir::Operand &c, ir::BlockIdx t, ir::BlockIdx e)
  { emit(func, ir::Br{.cond=c, .then_b=make_block(t), .else_b=make_block(e)}); }
  void emit_br(ir::Function &func, const ir::Operand &c, ir::operand::Blk t, ir::operand::Blk e)
  { emit(func, ir::Br{.cond=c, .then_b=t, .else_b=e}); }

  template <typename... Args>
  void diag(DiagLevel level, Location loc, std::format_string<Args...> fmt, Args &&...args)
  { m_tu.diag(level, {.loc=loc}, fmt, std::forward<Args>(args)...); }

  template <typename... Args>
  void diag(DiagLevel level, File::ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args)
  { m_tu.diag(level, opts, fmt, std::forward<Args>(args)...); }

#define X(E)                                                                                 \
  template <typename... Args>                                                                \
  void diag_##E(File::ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args) \
  { diag(DiagLevel::E, opts, fmt, std::forward<Args>(args)...); }                            \
  template <typename... Args>                                                                \
  void diag_##E(Location loc, std::format_string<Args...> fmt, Args &&...args)               \
  { diag(DiagLevel::E, loc, fmt, std::forward<Args>(args)...); }
DIAG_LEVELS
#undef X

public:
  IR(File &f, const CompilerConfig &cfg) : m_tu(f), m_cfg(cfg) {}

  static ir::Operand make_imm(int64_t val) {
    return ir::operand::Imm{val};
  }

  std::pair<const ir::Module &, const ir::Scope &> generate(const ast::Program &program);

  DISABLE_COPY(IR)
};

template <class T>
requires std::same_as<T, ir::BinOp> || std::same_as<T, ir::UnaryOp>
struct std::formatter<T> : std::formatter<std::string> {
  auto format(T val, std::format_context& ctx) const
  {
    std::string s{to_string(val)};
    for (char &c : s)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return std::formatter<std::string>::format(s, ctx);
  }
};
