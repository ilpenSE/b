#pragma once
#include "lexer.hpp"
#include "common.hpp"
#include <vector>
#include <string_view>
#include <string>
#include <variant>
#include <cstdint>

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
  case TokenType::Mod:     return 10;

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
  X(Number, int64_t value;) \
  X(Char, uint64_t value;) \
  X(String, std::string value; ) \
  X(Name, std::string_view name; Location loc; ) \
  X(Block,      std::vector<Node *> stmts; ) \
  X(IfStmt,     Node *cond, *then_body, *else_body /*Nullable*/; ) \
  X(ExtrnDecl,  std::vector<Name> names; ) \
  X(ReturnStmt, Node *ret_val /*Nullable*/; ) \
  X(FunCall,    Node *callee; std::vector<Node *> args; ) \
  X(BinOp,      TokenType op; Node *lhs; Node *rhs; ) \
  X(Unary,      TokenType op; Node *operand; ) \
  X(Assign,     TokenType op; Node *target, *value; ) \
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
  std::optional<int64_t> size; // nullopt: single word, value: size of vector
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
  std::vector<FunDef> functions;
  std::vector<VarDef> globals;

  Program() = default;
  DISABLE_COPY(Program)
  DEFAULT_MOVE(Program)
  ~Program();
};

using NodeVariant = std::variant<
  std::monostate
  #define X(StName, ...) , StName
  AST_NODES
  #undef X
>;

struct Node : NodeVariant {
  using variant::variant;
  using variant::operator=;
  Location loc;

  Node() = default;
  DISABLE_COPY(Node)
  DEFAULT_MOVE(Node)
  ~Node();
};

template <typename T>
concept NodeType = is_alternative_of<T, NodeVariant>::value;

template <NodeType T>
Node *node(T val, Location loc)
{
  auto *node = new Node;
  *node = std::move(val);
  node->loc = loc;
  return node;
}
constexpr std::string_view to_string(const Node *n)
{
  std::string_view result;
  std::visit(overloaded{
#define X(StName, ...) [&](StName){ result = #StName; },
AST_NODES
#undef X
  }, *n);
  return result;
}

constexpr bool is_lvalue(const Node *node)
{
  return node && is_one_of<Name, Deref>(*node);
}

constexpr bool is_expr(const Node *n)
{
  return std::visit([](const auto &v){
    using T = std::decay_t<decltype(v)>;
    return std::is_same_v<T, Number> || std::is_same_v<T, String> ||
           std::is_same_v<T, Char>   || std::is_same_v<T, Name>   ||
           std::is_same_v<T, BinOp>  || std::is_same_v<T, Unary>  ||
           std::is_same_v<T, Ternary>|| std::is_same_v<T, Assign> ||
           std::is_same_v<T, IncDec> || std::is_same_v<T, Deref>  ||
           std::is_same_v<T, AddrOf> || std::is_same_v<T, FunCall>;
  }, *n);
}
} // namespace ast

class Parser {
  Lexer &m_l;
  const File &m_tu;
  Token m_tok; // current token / cursor
  Token m_next; // next token / lookahead
  size_t m_nerr = 0;

  struct ReportErrorOpts {
    std::optional<Location> loc = std::nullopt;
    size_t off = 0, len = 1;
  };

  template <typename... Args>
  void report_error(ReportErrorOpts opts, std::format_string<Args...> fmt, Args &&...args)
  {
    std::string msg = std::format(fmt, std::forward<Args>(args)...);
    Location eloc = opts.loc ? *opts.loc : m_tok.loc;

    auto l = m_tu.line(eloc.row);
    eprintln("{}:{}:{}: error: {}", m_tu.name, eloc.row + 1, eloc.col, msg);
    eprintln("{:5} | {}", eloc.row + 1, l);
    eprintln("      | {}{}", std::string(eloc.col + opts.off, ' '), std::string(std::max<size_t>(opts.len, 1), '^'));
    m_nerr++;
  }

  template <typename... Args>
  void report_error(std::format_string<Args...> fmt, Args &&...args)
  { report_error({}, fmt, std::forward<Args>(args)...); }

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
  { m_tok = m_next; m_next = m_l.next(); }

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
  Parser(Lexer &lexer, const File &f) : m_l(lexer), m_tu(f) { consume(); consume(); }

  ast::Program parse_program();

  auto error_count() const { return m_nerr; }
};
