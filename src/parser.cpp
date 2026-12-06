#include "parser.hpp"
#include <unordered_map>

template <typename... Ts>
static bool is_one_of(const Node &n)
{
  return (std::holds_alternative<Ts>(n) || ...);
}

bool is_lvalue(Node *node)
{
  return node && is_one_of<Name, Deref>(*node);
}

Node *Parser::parse_program()
{
  std::vector<Node *> functions;
  std::vector<Node *> globals;

  while (!expect(TokenType::End)) {
    if (m_tok.type == TokenType::Ident) {
      Location loc = m_tok.loc;
      std::string_view name = m_tok.lexeme;
      consume();

      // Function definition
      if (expect(TokenType::OParen)) {
        functions.push_back(parse_func(name, loc));
      } else {
        // Global constant definition
        VarDef def{.name=name};
        if (expect(TokenType::OBracket)) {
          def.is_vector = true;
          if (m_tok.type == TokenType::Number) {
            Node *n = parse_primary();
            def.size = std::get<Number>(*n).value;
          }
          if (!expect(TokenType::CBracket)) report_error("expected ']'");
        }

        if (m_tok.type != TokenType::Semicolon) {
          while (true) {
            Node *v = parse_ival();
            if (v) def.values.push_back(v);
            if (expect(TokenType::Comma)) continue;
            break;
          }
        }

        if (!expect(TokenType::Semicolon)) report_error("expected ';'");
        globals.push_back(node(std::move(def), loc));
      }
    } else {
      report_error("expected an identifier");
      consume();
    }
  }

  return node(Program{.functions=std::move(functions), .globals=std::move(globals)}, {});
}

Node *Parser::parse_stmt()
{
  Location saved_loc = m_tok.loc;

  // null statement: ;
  if (expect(TokenType::Semicolon)) return node(Null{}, saved_loc);

  // { {statement}0 }
  if (expect(TokenType::OCurly)) {
    std::vector<Node *> stmts;
    while (m_tok.type != TokenType::CCurly && m_tok.type != TokenType::End) {
      stmts.push_back(parse_stmt());
    }
    if (!expect(TokenType::CCurly)) report_error("expected '}}'");
    return node(Block{.stmts=std::move(stmts)}, saved_loc);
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

  Node *e = parse_rvalue();
  if (!expect(TokenType::Semicolon)) {
    report_error("expected ';'");
    // panic-mode, if any syntax error happens
    // consume all tokens until a safe synchronization point
    while (m_tok.type != TokenType::End &&
      m_tok.type != TokenType::Semicolon &&
      m_tok.type != TokenType::CCurly) {
      consume();
    }
    expect(TokenType::Semicolon);
  }
  return e;
}

// name : statement (labels)
Node *Parser::parse_label()
{
  Location saved_loc = m_tok.loc;
  std::string_view name = m_tok.lexeme;
  consume(); // name
  consume(); // :
  Node *body = parse_stmt();
  return node(Label{name, body}, saved_loc);
}

// auto name {constant}01 {, name {constant}01}0 ;  statement
Node *Parser::parse_autodecl()
{
  Location saved_loc = m_tok.loc;
  consume(); // auto

  std::vector<Node *> vars;

  while (m_tok.type == TokenType::Ident) {
    AutoVar var{.name=m_tok.lexeme};
    Location var_loc = m_tok.loc;
    consume(); // name

    if (m_tok.type == TokenType::Number) {
      var.size = std::get<Number>(*parse_atom()).value;
    } else if (is_constant(m_tok.type)) {
      // something like auto a "hello"; legal according to BNF
      // but it's meaningless in context of B
      report_error("array size must be number");
      consume();
    }

    vars.push_back(node(AutoVar{std::move(var)}, var_loc));

    if (expect(TokenType::Comma)) continue;
    break;
  }

  if (!expect(TokenType::Semicolon)) report_error("expected ';'");
  return node(AutoDecl{std::move(vars)}, saved_loc);
}

// switch rvalue statement
Node *Parser::parse_switch()
{
  Location saved_loc = m_tok.loc;
  consume(); // switch
  Node *cond = parse_rvalue();
  Node *body = parse_stmt();
  return node(SwitchStmt{cond, body}, saved_loc);
}

// case constant : statement
Node *Parser::parse_case()
{
  Location saved_loc = m_tok.loc;
  consume(); // case
  Node *value = parse_const();
  if (!expect(TokenType::Colon)) report_error("expected ':' in case statement");
  Node *body = parse_stmt();
  return node(CaseLabel{value, body}, saved_loc);
}

// if ( rvalue ) statement {else statement}01
Node *Parser::parse_ifstmt()
{
  Location saved_loc = m_tok.loc;
  consume(); // if
  if (!expect(TokenType::OParen)) report_error("expected '('");
  Node *cond = parse_rvalue();
  if (!expect(TokenType::CParen)) report_error("expected ')'");
  Node *then_body = parse_stmt();
  Node *else_body = nullptr;
  if (iskey(Keyword::Else)) {
    consume(); // else
    else_body = parse_stmt();
  }
  return node(IfStmt{cond, then_body, else_body}, saved_loc);
}

// extrn name {, name}0 ; statement
Node *Parser::parse_extrn()
{
  Location saved_loc = m_tok.loc;
  consume(); // extrn
  std::vector<Node *> names;
  while (m_tok.type == TokenType::Ident) {
    names.push_back(node(Name{m_tok.lexeme}, m_tok.loc));
    consume();
    if (expect(TokenType::Comma)) continue;
    if (!expect(TokenType::Semicolon)) report_error("expected ',' or';'");
    break;
  }
  return node(ExtrnDecl{.names=std::move(names)}, saved_loc);
}

// while ( rvalue ) statement
Node *Parser::parse_while()
{
  Location saved_loc = m_tok.loc;
  consume(); // while
  if (!expect(TokenType::OParen)) report_error("expected '(' in while condition");
  Node *cond = parse_rvalue();
  if (!expect(TokenType::CParen)) report_error("expected ')' in while condition");
  if (!cond) return nullptr;

  Node *body = parse_stmt();
  return node(WhileStmt{cond, body}, saved_loc);
}

// goto rvalue ;
Node *Parser::parse_goto()
{
  Location saved_loc = m_tok.loc;
  consume(); // goto
  Node *label = parse_rvalue();
  if (!label) return nullptr;
  if (!expect(TokenType::Semicolon)) report_error("expected ';' in goto statement");
  return node(GotoStmt{label}, saved_loc);
}

// return {( rvalue )}01 ;
Node *Parser::parse_return()
{
  Location saved_loc = m_tok.loc;
  consume(); // return
  Node *ret_val = nullptr;
  if (!expect(TokenType::Semicolon)) {
    ret_val = parse_rvalue();
    if (!expect(TokenType::Semicolon)) report_error("expected ';' in return statement");
  }
  return node(ReturnStmt{ret_val}, saved_loc);
}

Node *Parser::parse_primary()
{
  // sub-expression case: (node)
  if (expect(TokenType::OParen)) {
    Node *e = parse_rvalue();
    if (!expect(TokenType::CParen)) report_error("expected ')'");
    return e;
  }

  return parse_ival();
}

Node *Parser::parse_const()
{
  if (!is_constant(m_tok.type)) {
    report_error("expected a constant");
    return nullptr;
  }
  return parse_atom();
}

Node *Parser::parse_ival()
{
  if (m_tok.type == TokenType::Ident) return parse_atom();
  return parse_const();
}

Node *Parser::parse_atom()
{
  defer { consume(); };
  Location saved_loc = m_tok.loc;
  switch (m_tok.type) {
  case TokenType::Ident: {
    std::string_view name = m_tok.lexeme;
    return node(Name{name}, saved_loc);
  }
  case TokenType::Char: {
    std::string escaped = escape_chars(m_tok);
    uint64_t value = 0;
    size_t n = escaped.size();
    if (n > 8) report_error({.len=n}, "too many characters ({}) in a literal maximum can be 8", n);
    else if (n == 0) report_error("empty character literals are not allowed");
    else value = pack_chars(escaped);
    return node(Char{value}, saved_loc);
  }
  case TokenType::Number: {
    auto sv = m_tok.lexeme;
    bool is_octal = *sv.data() == '0';
    int64_t value = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value, is_octal ? 8 : 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
      report_error("invalid number");
    }
    return node(Number{value}, saved_loc);
  }
  case TokenType::String: {
    return node(String{escape_chars(m_tok)}, saved_loc);
  }
  default: {
    report_error("expected an expression");
    return nullptr;
  }
  }
}

Node *Parser::parse_rvalue()
{
  return parse_assignment();
}

Node *Parser::parse_binary(int min_prec)
{
  Node *lhs = parse_unary();
  if (!lhs) return nullptr;
  while (true) {
    TokenType op = m_tok.type;
    int prec = binop_prec(op);
    if (prec < min_prec) break;
    consume();
    Node *rhs = parse_binary(prec + 1);
    if (!rhs) return lhs;
    lhs = node(BinOp{op, lhs, rhs}, lhs->loc);
  }
  return lhs;
}

Node *Parser::parse_unary()
{
  switch (m_tok.type) {
  case TokenType::Inc: case TokenType::Dec:
  case TokenType::Minus: case TokenType::Not: {
    // TODO: constant folding if possible
    Location op_loc = m_tok.loc;
    TokenType op = m_tok.type;
    consume();
    Node *operand = parse_unary();

    if (op == TokenType::Inc || op == TokenType::Dec) {
      if (!is_lvalue(operand)) {
        report_error({.loc=op_loc, .len=2}, "lvalue required in pre-{} operator",
                     (op == TokenType::Inc ? "increment" : "decrement"));
      }
    }

    if (!operand) return nullptr;
    return node(Unary{.op=op, .operand=operand}, op_loc);
  }
  case TokenType::Asterisk: {
    Location op_loc = m_tok.loc;
    consume();
    Node *operand = parse_unary();
    if (!operand) return nullptr;
    return node(Deref{operand}, op_loc);
  }
  case TokenType::Ampersand: {
    Location op_loc = m_tok.loc;
    consume();
    Node *operand = parse_unary();
    if (!operand) return nullptr;
    if (!is_lvalue(operand)) report_error({.loc=op_loc}, "can only take address of an lvalue");
    return node(AddrOf{operand}, op_loc);
  }
  default: break;
  }
  return parse_postfix();
}

Node *Parser::parse_ternary()
{
  Node *cond = parse_binary(0);
  Location saved_loc = cond->loc;
  if (!cond || !expect(TokenType::Question)) return cond;
  Node *then_expr = parse_binary(0);
  if (!expect(TokenType::Colon)) report_error("expected ':' after ternary expression");
  Node *else_expr = parse_ternary();
  return node(Ternary{cond, then_expr, else_expr}, saved_loc);
}

Node *Parser::parse_assignment()
{
  Node *target = parse_ternary();
  Location op_loc = m_tok.loc;
  TokenType op = m_tok.type;

  if (!target || !is_assign_op(m_tok.type)) return target;
  consume();
  Node *value = parse_assignment(); // Assignments bind right to left
  if (!is_lvalue(target)) {
    report_error({.loc=op_loc, .len=op_text(op).size()}, "lvalue required as left operand of assignment");
  }
  if (!value) return target;
  return node(Assign{op, target, value}, op_loc);
}

Node *Parser::parse_postfix()
{
  // B allows calling constants like 'a'(); or 1();
  // So we don't constraint that primary expression must be identifier
  Node *e = parse_primary();
  while (e) {
    if (expect(TokenType::OParen)) {
      std::vector<Node *> args;
      if (!expect(TokenType::CParen)) {
        while (true) {
          args.push_back(parse_rvalue());
          if (expect(TokenType::Comma)) continue;
          if (!expect(TokenType::CParen)) report_error("expected ',' or ')'");
          break;
        }
      }
      e = node(FunCall{.callee=e, .args=std::move(args)}, e->loc);
    } else if (m_tok.type == TokenType::Inc || m_tok.type == TokenType::Dec) {
      TokenType op = m_tok.type;
      if (!is_lvalue(e)) {
        report_error({.len=2}, "lvalue required in post-{} operator", (op == TokenType::Inc ? "increment" : "decrement"));
      }
      consume();
      e = node(IncDec{.prefix=false, .op=op, .value=e}, e->loc);
    } else if (expect(TokenType::OBracket)) {
      Node *idx = parse_rvalue();
      if (!expect(TokenType::CBracket)) report_error("expected ']' after expression");
      if (!idx) return e;
      return node(Deref{.operand=node(BinOp{.op=TokenType::Plus, .lhs=e, .rhs=idx}, e->loc)}, e->loc);
    } else break;
  }
  return e;
}

Node *Parser::parse_func(std::string_view name, Location loc)
{
  std::vector<Node *> params{};
  while (!expect(TokenType::CParen)) {
    if (m_tok.type != TokenType::Ident) {
      report_error("expected an identifier in function parameters");
      break;
    }
    params.push_back(node(Name{m_tok.lexeme}, m_tok.loc));
    consume();

    if (expect(TokenType::Comma)) continue;
    if (!expect(TokenType::CParen)) report_error("expected ',' or ')'");
    break;
  }

  Node *body = nullptr;
  if (m_tok.type != TokenType::Semicolon && m_tok.type == TokenType::OCurly) {
    body = parse_stmt();
  } else report_error("expected '{{'");
  return node(FunDef{name, std::move(params), body}, loc);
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

bool Parser::expect(TokenType type)
{
  if (m_tok.type != type) return false;
  consume();
  return true;
}

bool Parser::iskey(Keyword keyword)
{
  return (m_tok.type == TokenType::Ident && keyword_of(m_tok.lexeme) == keyword);
}

void Parser::consume()
{ m_tok = m_next; m_next = m_l.next(); }

int binop_prec(TokenType t)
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

const char *to_cstr(Keyword keyword)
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

Keyword keyword_of(std::string_view s) {
  static const std::unordered_map<std::string_view, Keyword> table = {
    {"auto", Keyword::Auto},   {"extrn", Keyword::Extrn},
    {"goto", Keyword::Goto},   {"if", Keyword::If},
    {"else", Keyword::Else},   {"while", Keyword::While},
    {"switch", Keyword::Switch}, {"case", Keyword::Case},
    {"return", Keyword::Return},
  };
  auto it = table.find(s);
  return it == table.end() ? Keyword::None : it->second;
}
