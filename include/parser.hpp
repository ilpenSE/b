#pragma once
#include "lexer.hpp"
#include "common.hpp"
#include <vector>
#include <string_view>
#include <string>
#include <variant>
#include <cstdint>

enum class Keyword { None, Auto, Extrn, Goto, If, Else, While, Switch, Case, Return };

constexpr std::string_view to_string(Keyword keyword)
{
  switch (keyword) {
  case Keyword::Auto: return "auto";
  case Keyword::Extrn: return "extrn";
  case Keyword::Goto: return "goto";
  case Keyword::If: return "if";
  case Keyword::Else: return "else";
  case Keyword::While: return "while";
  case Keyword::Switch: return "switch";
  case Keyword::Case: return "case";
  case Keyword::Return: return "return";
  default: return "<invalid>";
  }
}

extern Keyword keyword_of(std::string_view s);

template <>
struct std::formatter<Keyword> : std::formatter<std::string_view> {
  auto format(Keyword keyword, std::format_context& ctx) const
  {
    return std::formatter<std::string_view>::format(to_string(keyword), ctx);
  }
};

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

struct Node;

// ivals
struct Number { int64_t value; };
struct String { std::string value; };
struct Char   { uint64_t value; };
struct Name   { std::string_view name; Location loc; };

// definition
struct FunDef {
  std::string_view name;
  std::vector<Name> params;
  Node *body;
  Location loc;
};
struct VarDef {
  std::string_view name;
  bool is_vector = false;
  std::optional<int64_t> size = std::nullopt; // v[] -> nullopt
  std::vector<Node *> values;
  Location loc;
};

// statement
struct Block      { std::vector<Node *> stmts; };
struct IfStmt     { Node *cond, *then_body, *else_body; };
struct ExtrnDecl  { std::vector<Name> names; };
struct GotoStmt   { Node *label; };
struct ReturnStmt { Node *ret_val; };
struct WhileStmt  { Node *cond; Node *body; };
struct SwitchStmt { Node *cond, *body; };
struct CaseLabel  { Node *value, *body; };
struct Label      { std::string_view name; Node *body; };
struct Null {};
struct FunCall {
  Node *callee;
  std::vector<Node *> args;
};

// operators
struct IncDec {
  bool prefix;
  TokenType op;
  Node *value;
};
struct BinOp   { TokenType op; Node *lhs; Node *rhs; };
struct Unary   { TokenType op; Node *operand; };
struct Ternary { Node *cond, *then_expr, *else_expr; };
struct Assign  { TokenType op; Node *target, *value; };
struct Deref   { Node *operand; };
struct AddrOf  { Node *operand; };

struct AutoVar {
  std::string_view name;
  std::optional<int64_t> size; // nullopt: single word, value: size of vector
  Location loc;
};
struct AutoDecl { std::vector<AutoVar> vars; };

struct Program {
  std::vector<FunDef> functions;
  std::vector<VarDef> globals;
};

using NodeVariant = std::variant<
  Number, String, Char, Name, BinOp, FunCall,
  ExtrnDecl, IfStmt, Block, FunDef, Null, AutoDecl,
  IncDec, Unary, Ternary, Assign, Deref, AddrOf, VarDef,
  GotoStmt, ReturnStmt, WhileStmt, Label, SwitchStmt, CaseLabel
>;

struct Node : NodeVariant {
  using variant::variant;
  using variant::operator=;
  Location loc;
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

constexpr std::string_view to_string(Node *n)
{
  std::string_view result;
  std::visit(overloaded{
  [&](Number    ) {result="Number";},
  [&](String    ) {result="String";},
  [&](Char      ) {result="Char";},
  [&](Name      ) {result="Name";},
  [&](BinOp     ) {result="BinOp";},
  [&](FunCall   ) {result="FunCall";},
  [&](ExtrnDecl ) {result="ExtrnDecl";},
  [&](IfStmt    ) {result="IfStmt";},
  [&](Block     ) {result="Block";},
  [&](FunDef    ) {result="FunDef";},
  [&](Null      ) {result="Null";},
  [&](Program   ) {result="Program";},
  [&](IncDec    ) {result="IncDec";},
  [&](Unary     ) {result="Unary";},
  [&](Ternary   ) {result="Ternary";},
  [&](Assign    ) {result="Assign";},
  [&](Deref     ) {result="Deref";},
  [&](AddrOf    ) {result="AddrOf";},
  [&](VarDef    ) {result="VarDef";},
  [&](GotoStmt  ) {result="GotoStmt";},
  [&](ReturnStmt) {result="ReturnStmt";},
  [&](WhileStmt ) {result="WhileStmt";},
  [&](Label     ) {result="Label";},
  [&](SwitchStmt) {result="SwitchStmt";},
  [&](CaseLabel ) {result="CaseLabel";},
  [&](AutoDecl  ) {result="AutoDecl";},
  [&](AutoVar   ) {result="AutoVar";},
  }, *n);
  return result;
}

template <typename... Ts>
constexpr bool is_one_of(const Node &n)
{
  return (std::holds_alternative<Ts>(n) || ...);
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

  FunDef parse_func(std::string_view name, Location loc);
  VarDef parse_global(std::string_view name, Location loc);
  Node *parse_stmt();

  Node *parse_atom();
  Node *parse_const();
  Node *parse_ival();
  Node *parse_primary();
  Node *parse_rvalue();
  Node *parse_postfix();
  Node *parse_ternary();
  Node *parse_assignment();
  Node *parse_unary();
  Node *parse_binary(int min_prec);

  Node *parse_label();
  Node *parse_extrn();
  Node *parse_ifstmt();
  Node *parse_while();
  Node *parse_goto();
  Node *parse_return();
  Node *parse_autodecl();
  Node *parse_switch();
  Node *parse_case();
public:
  Parser(Lexer &lexer, const File &f) : m_l(lexer), m_tu(f) { consume(); consume(); }

  Program parse_program();

  auto error_count() const { return m_nerr; }
};
