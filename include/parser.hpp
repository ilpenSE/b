#pragma once
#include "lexer.hpp"
#include "common.hpp"
#include <vector>
#include <string_view>
#include <string>
#include <variant>
#include <cstdint>
#include "types.hpp"
#include <memory>

#define KEYWORDS \
  X(None, "none") \
  X(Auto, "auto") \
  X(Extrn, "extrn") \
  X(Goto, "goto") \
  X(If, "if") \
  X(Else, "else") \
  X(While, "while") \
  X(Switch, "switch") \
  X(Case, "case") \
  X(Return, "return")

enum class Keyword {
  #define X(Enumeration, _) Enumeration,
  KEYWORDS
  #undef X
};

constexpr std::string_view to_string(Keyword keyword)
{
  switch (keyword) {
#define X(Enumeration, String) case Keyword::Enumeration: return String;
KEYWORDS
#undef X
  default: return "<invalid>";
  }
}

SPECIALIZE_SV_FORMATTER_FOR(Keyword);

extern Keyword keyword_of(std::string_view s);

constexpr int binop_prec(TokenType t)
{
  switch (t) {
  case TokenType::Asterisk:
  case TokenType::Slash:
  case TokenType::Mod:        return 10;

  case TokenType::Plus:
  case TokenType::Minus:       return 9;

  case TokenType::Shl:
  case TokenType::Shr:         return 8;

  case TokenType::LessThan:
  case TokenType::LessEq:
  case TokenType::GreaterThan:
  case TokenType::GreaterEq:   return 7;

  case TokenType::EqEq:
  case TokenType::NotEq:       return 6;

  case TokenType::Ampersand:   return 5;
  case TokenType::Pipe:        return 4;

  default:                     return -1;
  }
}

namespace ast {
struct Node;
struct AutoVar;

#define AST_NODES \
  X(Number,     int64_t value;) \
  X(Char,       uint64_t value;) \
  X(String,     std::string value; ) \
  X(Name,       std::string_view name; Location loc; ) \
  X(Block,      std::vector<Node *> stmts; ) \
  X(IfStmt,     Node *cond, *then_body, *else_body /*Nullable*/; ) \
  X(ExtrnDecl,  std::vector<Name> names; ) \
  X(ReturnStmt, Node *ret_val /*Nullable*/; ) \
  X(FunCall,    Node *callee; std::vector<Node *> args; ) \
  X(BinOp,      TokenType op; Node *lhs; Node *rhs; ) \
  X(Unary,      TokenType op; Node *operand; ) \
  X(Assign,     TokenType op; Node *target, *value; ) \
  X(Index,      Node *base, *idx; ) \
  X(Deref,      Node *operand; ) \
  X(AddrOf,     Node *operand; ) \
  X(AutoDecl,   std::vector<AutoVar> vars; ) \
  X(IncDec,     bool prefix; TokenType op; Node *value; ) \
  X(Ternary,    Node *cond, *then_expr, *else_expr; ) \
  X(WhileStmt,  Node *cond; Node *body; ) \
  X(GotoStmt,   Node *label; ) \
  X(Label,      std::string_view name; Node *body; ) \
  X(SwitchStmt, Node *cond, *body; ) \
  X(CaseLabel,  Node *value, *body; ) \

#define X(StName, ...) struct StName { __VA_ARGS__ };
AST_NODES
#undef X

struct AutoVar {
  std::string_view name;
  std::optional<size_t> size; // nullopt: single word, value: size of vector
  Location loc;
};

struct FunDef {
  std::string_view name;
  std::vector<Name> params;
  Node *body;
  Location loc;
};

struct VarDef {
  std::string_view name;
  bool is_vector = false;
  std::optional<int64_t> size = std::nullopt /* v[] -> nullopt */;
  std::vector<Node *> values;
  Location loc;
};

struct Program {
  std::unordered_map<std::string_view, FunDef> functions;
  std::unordered_map<std::string_view, VarDef> globals;

  Program() = default;
  DISABLE_COPY(Program)
  DEFAULT_MOVE(Program)
  ~Program() = default;
};

using NodeVariant = variant_tail<
  void
  #define X(StName, ...) , StName
  AST_NODES
  #undef X
>;

struct Node : NodeVariant {
  using variant::variant;
  using variant::operator=;
  Location loc;

  constexpr bool is_lvalue() const
  { return holds_one_of<Name, Deref, Index>(*this); }

  constexpr uint64_t get_const() const
  {
    return match<uint64_t>(this,
          [&](Number n){ return n.value; },
          [&](Char c)  { return c.value; },
          [&](auto &)  { return 0; }
         );
  }

  constexpr bool is_const() const
  { return holds_one_of<Number, Char>(*this); }

  constexpr bool is_expr() const
  {
    return match(this,
                 [&](const one_of<
                   Number,  String,
                   Char,    Name,
                   BinOp,   Unary,
                   Ternary, Assign,
                   IncDec,  Deref,
                   AddrOf,  FunCall
                   > auto &){ return true; },
                 [&](const auto &){ return false; });
  }

  constexpr std::string_view to_string() const
  {
    return match(this,
      #define X(StName, ...) [&](StName) { return #StName; },
      AST_NODES
      #undef X
      [&](auto&) {return "<unknown>";}
    );
  }

  Node() = default;
  DISABLE_COPY(Node)
  DEFAULT_MOVE(Node)
  ~Node() = default;
};

template <typename T>
concept NodeType = is_alternative_of<T, NodeVariant>::value;

} // namespace ast

extern void dump_ast(const ast::Program &program, std::string &out, int depth = 0);

class Parser {
  Lexer &m_l;
  File &m_tu;
  const CompilerConfig &m_cfg;
  Token m_tok; // current token / cursor
  Token m_next; // next token / lookahead
  size_t m_pos = 0;

  char get_escape_char() const { return m_cfg.c_escape_char ? '\\' : '*'; }

  // We use arena to barf our garbage out
  // Arena is deleted when Parser goes out-of-scope in main loop
  std::vector<std::unique_ptr<ast::Node>> m_arena{};
  template <ast::NodeType T>
  ast::Node *node(T val, Location loc)
  {
    auto &p = m_arena.emplace_back(std::make_unique<ast::Node>());
    *p = std::move(val);
    p->loc = loc;
    return p.get();
  }

  template <typename... Args>
  void diag(DiagLevel level, std::format_string<Args...> fmt, Args &&...args)
  { m_tu.diag(level, {.loc=m_tok.loc}, fmt, std::forward<Args>(args)...); }

  template <typename... Args>
  void diag(DiagLevel level, File::ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args)
  { m_tu.diag(level, opts, fmt, std::forward<Args>(args)...); }

#define X(E) \
  template <typename... Args> \
  void diag_##E(File::ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args) \
  { diag(DiagLevel::E, opts, fmt, std::forward<Args>(args)...); } \
  template <typename... Args> \
  void diag_##E(std::format_string<Args...> fmt, Args &&...args) \
  { diag(DiagLevel::E, {.loc=m_tok.loc}, fmt, std::forward<Args>(args)...); }
DIAG_LEVELS
#undef X

  bool expect(TokenType type)
  {
    if (m_tok.type != type) return false;
    consume();
    return true;
  }

  bool iskey(Keyword keyword) const
  {
    return (m_tok.type == TokenType::Ident && keyword_of(m_tok.lexeme) == keyword);
  }

  void consume()
  { m_tok = m_next; m_next = m_l.next(); m_pos++; }

  std::string escape_chars(Token lit);
  uint64_t pack_chars(std::string_view sv);

  // panic-mode, if any syntax error happens
  // consume all tokens until a safe synchronization point(s)
  template <typename... Points>
  void synchronize(Points &&...points)
  {
    while (m_tok.type != TokenType::End && ((m_tok.type != points) && ...)) {
      consume();
    }
  }

  ast::Node *fold_const(ast::Node *node);

  ast::FunDef parse_func(std::string_view name, Location loc);
  ast::VarDef parse_global(std::string_view name, Location loc);
  ast::Node *parse_stmt();

  ast::Node *parse_atom();
  ast::Node *parse_const();
  ast::Node *parse_ival();
  ast::Node *parse_primary();
  ast::Node *parse_rvalue();
  ast::Node *parse_postfix();
  ast::Node *parse_ternary();
  ast::Node *parse_assignment();
  ast::Node *parse_unary();
  ast::Node *parse_binary(int min_prec);

  ast::Node *parse_label();
  ast::Node *parse_extrn();
  ast::Node *parse_ifstmt();
  ast::Node *parse_while();
  ast::Node *parse_goto();
  ast::Node *parse_return();
  ast::Node *parse_autodecl();
  ast::Node *parse_switch();
  ast::Node *parse_case();
public:
  Parser(Lexer &lexer, File &f, const CompilerConfig &cfg) : m_l(lexer), m_tu(f), m_cfg(cfg) { consume(); consume(); }

  ast::Program parse_program();

  ~Parser() = default;
  DISABLE_COPY(Parser);
  DISABLE_MOVE(Parser);
};
