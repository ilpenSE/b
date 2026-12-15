#include "parser.hpp"
#include <unordered_map>

ast::Program Parser::parse_program()
{
  ast::Program prog{};

  while (!expect(TokenType::End)) {
    if (m_tok.type == TokenType::Ident) {
      Location loc = m_tok.loc;
      std::string_view name = m_tok.lexeme;
      consume();

      // Function definition
      if (expect(TokenType::OParen)) {
        prog.functions.push_back(parse_func(name, loc));
      } else {
        // Global constant definition
        prog.globals.push_back(parse_global(name, loc));
      }
    } else {
      report_error("expected an identifier");
      synchronize(TokenType::Ident);
    }
  }

  return prog;
}

ast::VarDef Parser::parse_global(std::string_view name, Location loc)
{
  ast::VarDef def{.name=name, .loc=loc};
  if (expect(TokenType::OBracket)) {
    def.is_vector = true;
    if (m_tok.type == TokenType::Number) {
      ast::Node *n = parse_primary();
      def.size = std::get<ast::Number>(*n).value;
      delete n;
    }
    if (!expect(TokenType::CBracket)) {
      report_error("expected numerical constant or ']'");
      return def;
    }
  }

  if (m_tok.type != TokenType::Semicolon) {
    while (true) {
      ast::Node *v = parse_ival();
      if (v) def.values.push_back(v);
      if (expect(TokenType::Comma)) continue;
      break;
    }
  }

  if (!expect(TokenType::Semicolon)) report_error("expected ';'");
  return def;
}

ast::Node *Parser::parse_stmt()
{
  Location saved_loc = m_tok.loc;

  // null statement: ;
  if (expect(TokenType::Semicolon)) return nullptr;

  // { {statement}0 }
  if (expect(TokenType::OCurly)) {
    std::vector<ast::Node *> stmts;
    while (m_tok.type != TokenType::CCurly && m_tok.type != TokenType::End) {
      stmts.push_back(parse_stmt());
    }
    if (!expect(TokenType::CCurly)) report_error("expected '}}'");
    return node(ast::Block{.stmts=std::move(stmts)}, saved_loc);
  }

  if (m_tok.type == TokenType::Ident) {
    auto keyword = keyword_of(m_tok.lexeme);
    if (keyword != Keyword::None) {
      switch (keyword) {
      case Keyword::If: return parse_ifstmt();
      case Keyword::Else: {
        report_error("else without if");
        consume();
        // Simulate if that else has if and parse statement
        return parse_stmt();
      }
      case Keyword::Extrn: return parse_extrn();
      case Keyword::While: return parse_while();
      case Keyword::Goto: return parse_goto();
      case Keyword::Return: return parse_return();
      case Keyword::Auto: return parse_autodecl();
      case Keyword::Switch: return parse_switch();
      case Keyword::Case: return parse_case();
      default: unreachable("keyword switch-case");
      }
    }
    if (m_next.type == TokenType::Colon) {
      return parse_label();
    }
  }

  ast::Node *e = parse_rvalue();
  if (!expect(TokenType::Semicolon)) {
    report_error("expected ';'");
    synchronize(TokenType::Semicolon, TokenType::CCurly);
    expect(TokenType::Semicolon);
  }
  return e;
}

// name : statement (labels)
ast::Node *Parser::parse_label()
{
  Location saved_loc = m_tok.loc;
  std::string_view name = m_tok.lexeme;
  consume(); // name
  consume(); // :
  ast::Node *body = parse_stmt();
  return node(ast::Label{name, body}, saved_loc);
}

// auto name {constant}01 {, name {constant}01}0 ;  statement
ast::Node *Parser::parse_autodecl()
{
  Location saved_loc = m_tok.loc;
  consume(); // auto

  std::vector<ast::AutoVar> vars;

  while (m_tok.type == TokenType::Ident) {
    ast::AutoVar var{.name=m_tok.lexeme, .loc=m_tok.loc};
    consume(); // name

    if (m_tok.type == TokenType::Number) {
      auto *n = parse_atom();
      var.size = std::get<ast::Number>(*n).value;
      delete n;
    } else if (m_tok.type != TokenType::Semicolon && m_tok.type != TokenType::Comma) {
      // something like auto a "hello"; legal according to BNF
      // but it's meaningless in context of B
      report_error("array size must be number");
      consume();
    }

    vars.push_back(std::move(var));

    if (expect(TokenType::Comma)) continue;
    break;
  }

  if (!expect(TokenType::Semicolon)) report_error("expected ';'");
  return node(ast::AutoDecl{std::move(vars)}, saved_loc);
}

// switch rvalue statement
ast::Node *Parser::parse_switch()
{
  Location saved_loc = m_tok.loc;
  consume(); // switch
  ast::Node *cond = parse_rvalue();
  ast::Node *body = parse_stmt();
  return node(ast::SwitchStmt{cond, body}, saved_loc);
}

// case constant : statement
ast::Node *Parser::parse_case()
{
  Location saved_loc = m_tok.loc;
  consume(); // case
  ast::Node *value = parse_const();
  if (!expect(TokenType::Colon)) report_error("expected ':' in case statement");
  ast::Node *body = parse_stmt();
  return node(ast::CaseLabel{value, body}, saved_loc);
}

// if ( rvalue ) statement {else statement}01
ast::Node *Parser::parse_ifstmt()
{
  Location saved_loc = m_tok.loc;
  consume(); // if
  if (!expect(TokenType::OParen)) report_error("expected '('");
  ast::Node *cond = parse_rvalue();
  if (!expect(TokenType::CParen)) report_error("expected ')'");
  ast::Node *then_body = parse_stmt();
  ast::Node *else_body = nullptr;
  if (iskey(Keyword::Else)) {
    consume(); // else
    else_body = parse_stmt();
  }
  return node(ast::IfStmt{cond, then_body, else_body}, saved_loc);
}

// extrn name {, name}0 ; statement
ast::Node *Parser::parse_extrn()
{
  Location saved_loc = m_tok.loc;
  consume(); // extrn
  std::vector<ast::Name> names;
  while (m_tok.type == TokenType::Ident) {
    names.push_back({m_tok.lexeme, m_tok.loc});
    consume();
    if (expect(TokenType::Comma)) continue;
    if (!expect(TokenType::Semicolon)) report_error("expected ',' or';'");
    break;
  }
  return node(ast::ExtrnDecl{.names=std::move(names)}, saved_loc);
}

// while ( rvalue ) statement
ast::Node *Parser::parse_while()
{
  Location saved_loc = m_tok.loc;
  consume(); // while
  if (!expect(TokenType::OParen)) report_error("expected '(' in while condition");
  ast::Node *cond = parse_rvalue();
  if (!expect(TokenType::CParen)) report_error("expected ')' in while condition");
  if (!cond) return nullptr;

  ast::Node *body = parse_stmt();
  return node(ast::WhileStmt{cond, body}, saved_loc);
}

// goto rvalue ;
ast::Node *Parser::parse_goto()
{
  Location saved_loc = m_tok.loc;
  consume(); // goto
  ast::Node *label = parse_rvalue();
  if (!label) return nullptr;
  if (!expect(TokenType::Semicolon)) report_error("expected ';' in goto statement");
  return node(ast::GotoStmt{label}, saved_loc);
}

// return {( rvalue )}01 ;
ast::Node *Parser::parse_return()
{
  Location saved_loc = m_tok.loc;
  consume(); // return
  ast::Node *ret_val = nullptr;
  if (!expect(TokenType::Semicolon)) {
    ret_val = parse_rvalue();
    if (!expect(TokenType::Semicolon)) report_error("expected ';' in return statement");
  }
  return node(ast::ReturnStmt{ret_val}, saved_loc);
}

ast::Node *Parser::parse_primary()
{
  // sub-expression case: (node)
  if (expect(TokenType::OParen)) {
    ast::Node *e = parse_rvalue();
    if (!expect(TokenType::CParen)) report_error("expected ')'");
    return e;
  }

  return parse_ival();
}

ast::Node *Parser::parse_const()
{
  if (!is_constant(m_tok.type)) {
    report_error("expected a constant");
    return nullptr;
  }
  return parse_atom();
}

ast::Node *Parser::parse_ival()
{
  if (m_tok.type == TokenType::Ident) return parse_atom();
  return parse_const();
}

ast::Node *Parser::parse_atom()
{
  defer { consume(); };
  Location saved_loc = m_tok.loc;
  switch (m_tok.type) {
  case TokenType::Ident: {
    std::string_view name = m_tok.lexeme;
    return node(ast::Name{name}, saved_loc);
  }
  case TokenType::Char: {
    std::string escaped = escape_chars(m_tok);
    uint64_t value = 0;
    size_t n = escaped.size();
    if (n > 8) report_error({.len=n}, "too many characters ({}) in a literal maximum can be 8", n);
    else if (n == 0) report_error("empty character literals are not allowed");
    else value = pack_chars(escaped);
    return node(ast::Char{value}, saved_loc);
  }
  case TokenType::Number: {
    auto sv = m_tok.lexeme;
    bool is_octal = *sv.data() == '0';
    int64_t value = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value, is_octal ? 8 : 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
      report_error("invalid number");
    }
    return node(ast::Number{value}, saved_loc);
  }
  case TokenType::String: {
    return node(ast::String{escape_chars(m_tok)}, saved_loc);
  }
  default: {
    report_error("expected an expression");
    return nullptr;
  }
  }
}

ast::Node *Parser::parse_rvalue()
{
  return parse_assignment();
}

ast::Node *Parser::parse_binary(int min_prec)
{
  ast::Node *lhs = parse_unary();
  if (!lhs) return nullptr;
  while (true) {
    TokenType op = m_tok.type;
    int prec = binop_prec(op);
    if (prec < min_prec) break;
    consume();
    ast::Node *rhs = parse_binary(prec + 1);
    if (!rhs) return lhs;
    lhs = node(ast::BinOp{op, lhs, rhs}, lhs->loc);
  }
  return lhs;
}

ast::Node *Parser::parse_unary()
{
  switch (m_tok.type) {
  case TokenType::Inc: case TokenType::Dec:
  case TokenType::Minus: case TokenType::Not: {
    // TODO: constant folding if possible
    Location op_loc = m_tok.loc;
    TokenType op = m_tok.type;
    consume();
    ast::Node *operand = parse_unary();
    if (!operand) return nullptr;

    if (op == TokenType::Inc || op == TokenType::Dec) {
      if (!is_lvalue(operand)) {
        report_error({.loc=op_loc, .len=2}, "lvalue required in pre-{} operator",
                     (op == TokenType::Inc ? "increment" : "decrement"));
      }
      return node(ast::IncDec{.prefix=true, .op=op, .value=operand}, op_loc);
    }

    return node(ast::Unary{.op=op, .operand=operand}, op_loc);
  }
  case TokenType::Asterisk: {
    Location op_loc = m_tok.loc;
    consume();
    ast::Node *operand = parse_unary();
    if (!operand) return nullptr;
    return node(ast::Deref{operand}, op_loc);
  }
  case TokenType::Ampersand: {
    Location op_loc = m_tok.loc;
    consume();
    ast::Node *operand = parse_unary();
    if (!operand) return nullptr;
    if (!is_lvalue(operand)) report_error({.loc=op_loc}, "can only take address of an lvalue");
    return node(ast::AddrOf{operand}, op_loc);
  }
  default: break;
  }
  return parse_postfix();
}

ast::Node *Parser::parse_ternary()
{
  ast::Node *cond = parse_binary(0);
  if (!cond) return nullptr;
  Location saved_loc = cond->loc;
  if (!cond || !expect(TokenType::Question)) return cond;
  ast::Node *then_expr = parse_binary(0);
  if (!expect(TokenType::Colon)) report_error("expected ':' after ternary expression");
  ast::Node *else_expr = parse_ternary();
  return node(ast::Ternary{cond, then_expr, else_expr}, saved_loc);
}

ast::Node *Parser::parse_assignment()
{
  ast::Node *target = parse_ternary();
  Location op_loc = m_tok.loc;
  TokenType op = m_tok.type;

  if (!target || !is_assign_op(m_tok.type)) return target;
  consume();
  ast::Node *value = parse_assignment(); // Assignments bind right to left
  if (!is_lvalue(target)) {
    report_error({.loc=op_loc, .len=op_text(op).size()}, "lvalue required as left operand of assignment");
  }
  if (!value) return target;
  return node(ast::Assign{op, target, value}, op_loc);
}

ast::Node *Parser::parse_postfix()
{
  // B allows calling constants like 'a'(); or 1();
  // So we don't constraint that primary expression must be identifier
  ast::Node *e = parse_primary();
  while (e) {
    if (expect(TokenType::OParen)) {
      std::vector<ast::Node *> args;
      if (!expect(TokenType::CParen)) {
        while (true) {
          args.push_back(parse_rvalue());
          if (expect(TokenType::Comma)) continue;
          if (!expect(TokenType::CParen)) report_error("expected ',' or ')'");
          break;
        }
      }
      e = node(ast::FunCall{.callee=e, .args=std::move(args)}, e->loc);
    } else if (m_tok.type == TokenType::Inc || m_tok.type == TokenType::Dec) {
      TokenType op = m_tok.type;
      if (!is_lvalue(e)) {
        report_error({.len=2}, "lvalue required in post-{} operator", (op == TokenType::Inc ? "increment" : "decrement"));
      }
      consume();
      e = node(ast::IncDec{.prefix=false, .op=op, .value=e}, e->loc);
    } else if (expect(TokenType::OBracket)) {
      ast::Node *idx = parse_rvalue();
      if (!expect(TokenType::CBracket)) report_error("expected ']' after expression");
      if (!idx) return e;
      return node(ast::Deref{.operand=node(ast::BinOp{.op=TokenType::Plus, .lhs=e, .rhs=idx}, e->loc)}, e->loc);
    } else break;
  }
  return e;
}

ast::FunDef Parser::parse_func(std::string_view name, Location loc)
{
  std::vector<ast::Name> params{};
  while (!expect(TokenType::CParen)) {
    if (m_tok.type != TokenType::Ident) {
      report_error("expected an identifier in function parameters");
      break;
    }
    params.push_back(ast::Name{m_tok.lexeme, m_tok.loc});
    consume();

    if (expect(TokenType::Comma)) continue;
    if (!expect(TokenType::CParen)) report_error("expected ',' or ')'");
    break;
  }

  ast::Node *body = nullptr;
  if (m_tok.type != TokenType::Semicolon && m_tok.type == TokenType::OCurly) {
    body = parse_stmt();
  } else report_error("expected '{{'");
  return {name, std::move(params), body, loc};
}

// Helpers

// @Precondition: lit.type == TokenType::String || lit.type == TokenType::Character
std::string Parser::escape_chars(Token lit)
{
  std::string v;
  auto sv = lit.lexeme;

  for (auto it = sv.cbegin(); it != sv.cend(); it++) {
    if (*it == '*') {
      ++it;
      if (it == sv.cend()) {
        report_error("stray escape character");
        return v;
      }

      switch (*it) {
      case '0': v.push_back('\0'); break;
      case 'e': v.push_back('\x04'); break;
      case '(': v.push_back('{'); break;
      case ')': v.push_back('}'); break;
      case 't': v.push_back('\t'); break;
      case '*': v.push_back('*'); break;
      case '"': v.push_back('"'); break;
      case '\'': v.push_back('\''); break;
      case 'n': v.push_back('\n'); break;
      default: {
        report_error({.off=size_t(it - sv.cbegin() - 1), .len=2}, "invalid escape character: '*{}'", *it);
        return v;
      }
      }
    } else v.push_back(*it);
  }
  return v;
}

// @Precondition: 0 < sv.size() <= 8
uint64_t Parser::pack_chars(std::string_view sv)
{
  uint64_t v = 0;
  for (size_t i = 0; i < sv.size(); i++) {
    v |= (uint64_t)((unsigned char)sv[i]) << (8 * i);
  }
  return v;
}

Keyword keyword_of(std::string_view s)
{
  static const std::unordered_map<std::string_view, Keyword> table = {
#define X(Enumeration, String) {String, Keyword::Enumeration},
KEYWORDS
#undef X
  };
  auto it = table.find(s);
  return it == table.end() ? Keyword::None : it->second;
}

namespace ast {
Program::~Program()
{
  for (const auto &fn : functions) delete fn.body;

  for (VarDef &v : globals) for (Node *n : v.values) delete n;
}

Node::~Node()
{
  match(this,
    [&](const IfStmt     &s) {
      delete s.cond;
      delete s.then_body;
      delete s.else_body;
    },
    [&](const ReturnStmt &s) { delete s.ret_val; },
    [&](const Block    &s) { for (const Node *n : s.stmts) delete n; },
    [&](const FunCall    &s) {
      delete s.callee;
      for (const Node *n : s.args) delete n;
    },
    [&](const BinOp      &s) { delete s.lhs; delete s.rhs; },
    [&](const Unary      &s) { delete s.operand; },
    [&](const Assign     &s) { delete s.target; delete s.value; },
    [&](const Deref      &s) { delete s.operand; },
    [&](const AddrOf     &s) { delete s.operand; },
    [&](const IncDec     &s) { delete s.value; },
    [&](const Ternary    &s) {
      delete s.cond;
      delete s.then_expr;
      delete s.else_expr;
    },
    [&](const WhileStmt  &s) { delete s.body; delete s.cond; },
    [&](const GotoStmt &s) { delete s.label; },
    [&](const Label      &s) { delete s.body; },
    [&](const SwitchStmt &s) { delete s.body; delete s.cond; },
    [&](const CaseLabel  &s) { delete s.body; delete s.value; },
    [&](const auto&) {}
  );
}

} // namespace ast
