#include "parser.hpp"
#include <unordered_map>

ast::Program Parser::parse_program()
{
  ast::Program prog{};

  while (!expect(TokenType::End)) {
    size_t before = m_pos;
    if (m_tok.type == TokenType::Ident) {
      Location loc = m_tok.loc;
      std::string_view name = m_tok.lexeme;
      consume();

      // Function definition
      if (expect(TokenType::OParen)) {
        if (prog.functions.contains(name)) {
          diag_error({.loc=loc, .len=name.size()}, "redefinition of function: '{}'", name);
          diag_note({.loc=prog.functions[name].loc, .len=name.size()}, "previous definition here");
        } else prog.functions[name] = parse_func(name, loc);
      } else {
        // Global constant definition
        if (prog.globals.contains(name)) {
          diag_error({.loc=loc, .len=name.size()}, "redefinition of global variable: '{}'", name);
          diag_note({.loc=prog.globals[name].loc, .len=name.size()}, "previous definition here");
        } else prog.globals[name] = parse_global(name, loc);
      }
    } else {
      synchronize(TokenType::Ident);
      if (!expect(TokenType::Ident)) diag_error("expected an identifier");
    }
    if (m_pos == before) consume();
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
    }
    if (!expect(TokenType::CBracket)) {
      diag_error("expected numerical constant or ']'");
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

  if (!expect(TokenType::Semicolon)) diag_error("expected ';'");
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
      size_t before = m_pos;
      stmts.push_back(parse_stmt());
      if (m_pos == before) consume();
    }
    if (!expect(TokenType::CCurly)) diag_error("expected '}}'");
    return node(ast::Block{.stmts=std::move(stmts)}, saved_loc);
  }

  if (m_tok.type == TokenType::Ident) {
    auto keyword = keyword_of(m_tok.lexeme);
    if (keyword != Keyword::None) {
      switch (keyword) {
      case Keyword::If: return parse_ifstmt();
      case Keyword::Else: {
        diag_error("else without if");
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
    synchronize(TokenType::Semicolon, TokenType::CCurly);
    if (!expect(TokenType::Semicolon)) diag_error("expected ';'");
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
    } else if (m_tok.type != TokenType::Semicolon && m_tok.type != TokenType::Comma) {
      // something like auto a "hello"; legal according to BNF
      // but it's meaningless in context of B
      diag_error("array size must be number");
      consume();
    }

    vars.push_back(std::move(var));

    if (expect(TokenType::Comma)) continue;
    break;
  }

  if (!expect(TokenType::Semicolon)) diag_error("expected ';'");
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
  if (!expect(TokenType::Colon)) diag_error("expected ':' in case statement");
  ast::Node *body = parse_stmt();
  return node(ast::CaseLabel{value, body}, saved_loc);
}

// if ( rvalue ) statement {else statement}01
ast::Node *Parser::parse_ifstmt()
{
  Location saved_loc = m_tok.loc;
  consume(); // if
  if (!expect(TokenType::OParen)) diag_error("expected '('");
  ast::Node *cond = parse_rvalue();
  if (!expect(TokenType::CParen)) diag_error("expected ')'");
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
    if (!expect(TokenType::Semicolon)) diag_error("expected ',' or';'");
    break;
  }
  return node(ast::ExtrnDecl{.names=std::move(names)}, saved_loc);
}

// while ( rvalue ) statement
ast::Node *Parser::parse_while()
{
  Location saved_loc = m_tok.loc;
  consume(); // while
  if (!expect(TokenType::OParen)) diag_error("expected '(' in while condition");
  ast::Node *cond = parse_rvalue();
  if (!expect(TokenType::CParen)) diag_error("expected ')' in while condition");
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
  if (!expect(TokenType::Semicolon)) diag_error("expected ';' in goto statement");
  return node(ast::GotoStmt{label}, saved_loc);
}

// return {( rvalue )}01 ;
ast::Node *Parser::parse_return()
{
  Location saved_loc = m_tok.loc;
  consume(); // return
  if (!expect(TokenType::OParen)) {
    diag_error("expected '(' before return value");
    return nullptr;
  }

  ast::Node *ret_val = nullptr;
  if (!expect(TokenType::CParen)) {
    ret_val = parse_rvalue();
    if (!ret_val) return nullptr;
    if (!expect(TokenType::CParen)) diag_error("expected ')' after return value");
  }

  if (!expect(TokenType::Semicolon)) diag_error("expected ';' in return statement");
  return node(ast::ReturnStmt{ret_val}, saved_loc);
}

ast::Node *Parser::parse_primary()
{
  // sub-expression case: (node)
  if (expect(TokenType::OParen)) {
    ast::Node *e = parse_rvalue();
    if (!expect(TokenType::CParen)) diag_error("expected ')'");
    return e;
  }

  return parse_ival();
}

ast::Node *Parser::parse_const()
{
  if (!is_constant(m_tok.type)) {
    diag_error("expected a constant");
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
    if (n > 8) diag_error({.loc=m_tok.loc, .len=n}, "too many characters ({}) in a literal maximum can be 8", n);
    else if (n == 0) diag_error("empty character literals are not allowed");
    else value = pack_chars(escaped);
    return node(ast::Char{value}, saved_loc);
  }
  case TokenType::Number: {
    auto sv = m_tok.lexeme;
    bool is_octal = *sv.data() == '0';
    int64_t value = 0;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value, is_octal ? 8 : 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
      diag_error("invalid number");
    }
    return node(ast::Number{value}, saved_loc);
  }
  case TokenType::String: {
    return node(ast::String{escape_chars(m_tok)}, saved_loc);
  }
  default: {
    diag_error("expected an expression");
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
    Location  op_loc = m_tok.loc;
    int prec = binop_prec(op);
    if (prec < min_prec) break;
    consume();
    ast::Node *rhs = parse_binary(prec + 1);
    if (!rhs) return nullptr;

    auto *r = node(ast::BinOp{op, lhs, rhs}, op_loc);
    auto *c = fold_const(r);
    if (c) lhs = c;
    else lhs = r;
  }
  return lhs;
}

ast::Node *Parser::fold_const(ast::Node *n)
{
  if (holds_one_of<ast::Char, ast::Number>(*n)) return n;

  if (auto *v = std::get_if<ast::BinOp>(n)) {
    if (!v->lhs->is_const() || !v->rhs->is_const()) return nullptr;
    ast::Char   *lc = std::get_if<ast::Char>(v->lhs);
    ast::Number *ln = std::get_if<ast::Number>(v->lhs);

    ast::Char   *rc = std::get_if<ast::Char>(v->rhs);
    ast::Number *rn = std::get_if<ast::Number>(v->rhs);

    auto fold_binop = [&]<class T>(T l, T r) -> T {
      switch (v->op) {
      case TokenType::Asterisk:    return l * r;
      case TokenType::Slash: {
        if (r == 0) {
          diag_warning({.loc=n->loc}, "division by zero is undefined behavior");
          throw;
          //return std::nullopt; // don't fold, give it to runtime to crash
        }
        return l / r;
      };
      case TokenType::Mod:         return l % r;
      case TokenType::Plus:        return l + r;
      case TokenType::Minus:       return l - r;
      case TokenType::Shl:         return l << (r & 63);
      case TokenType::Shr:         return l >> (r & 63);
      case TokenType::LessThan:    return l < r;
      case TokenType::LessEq:      return l <= r;
      case TokenType::GreaterThan: return l > r;
      case TokenType::GreaterEq:   return l >= r;
      case TokenType::EqEq:        return l == r;
      case TokenType::NotEq:       return l != r;
      case TokenType::Ampersand:   return l & r;
      case TokenType::Pipe:        return l | r;
      default: break;
      }
      throw;
    };

    try {
      if (lc) {
        uint64_t l = lc->value, r;
        if (rc) r = rc->value;
        else r = rn->value;
        return node(ast::Char{fold_binop(l, r)}, n->loc);
      } else {
        int64_t l = ln->value, r;
        if (rc) r = rc->value;
        else r = rn->value;
        return node(ast::Number{fold_binop(l, r)}, n->loc);
      }
    } catch (...) {
      return nullptr;
    }

    return nullptr;
  }

  if (auto *v = std::get_if<ast::Unary>(n)) {
    if (!v->operand->is_const()) return nullptr;
    ast::Char   *oc = std::get_if<ast::Char>(v->operand);
    ast::Number *on = std::get_if<ast::Number>(v->operand);

    auto fold_unary = [&]<class T>(T val) -> T {
      switch (v->op) {
      case TokenType::Minus: return ~val + 1;
      case TokenType::Not: return !val;
      default: unreachable();
      }
    };

    if (oc) {
      return node(ast::Char{fold_unary(oc->value)}, n->loc);
    } else {
      return node(ast::Number{fold_unary(on->value)}, n->loc);
    }

    return nullptr;
  }
  return nullptr;
}

ast::Node *Parser::parse_unary()
{
  switch (m_tok.type) {
  case TokenType::Inc: case TokenType::Dec:
  case TokenType::Minus: case TokenType::Not: {
    Location op_loc = m_tok.loc;
    TokenType op = m_tok.type;
    consume();
    ast::Node *operand = parse_unary();
    if (!operand) return nullptr;

    if (op == TokenType::Inc || op == TokenType::Dec) {
      if (!operand->is_lvalue()) {
        diag_error({.loc=op_loc, .len=2}, "lvalue required in pre-{} operator",
                     (op == TokenType::Inc ? "increment" : "decrement"));
      }
      return node(ast::IncDec{.prefix=true, .op=op, .value=operand}, op_loc);
    }

    auto *n = node(ast::Unary{.op=op, .operand=operand}, op_loc);
    if (op == TokenType::Minus || op == TokenType::Not) {
      auto *c = fold_const(n);
      if (c) return c;
    }
    return n;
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
    if (!operand->is_lvalue()) diag_error({.loc=op_loc}, "can only take address of an lvalue");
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
  if (!expect(TokenType::Question)) return cond;
  ast::Node *then_expr = parse_binary(0);
  if (!then_expr) return cond;
  if (!expect(TokenType::Colon)) diag_error("expected ':' after ternary expression");
  ast::Node *else_expr = parse_ternary();
  if (!else_expr) return nullptr;

  if (cond->is_const()) {
    uint64_t c = cond->get_const();
    return c ? then_expr : else_expr;
  }
  return node(ast::Ternary{cond, then_expr, else_expr}, saved_loc);
}

ast::Node *Parser::parse_assignment()
{
  ast::Node *target = parse_ternary();
  if (!target) return nullptr;
  Location op_loc = m_tok.loc;
  TokenType op = m_tok.type;

  if (!is_assign_op(m_tok.type)) return target;
  consume();
  if (!target->is_lvalue()) {
    diag_error({.loc=op_loc, .len=op_text(op).size()}, "lvalue required as left operand of assignment");
  }
  ast::Node *value = parse_assignment(); // Assignments bind right to left
  if (!value) return nullptr;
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
          auto *n = parse_rvalue();
          if (!n) return nullptr;
          args.push_back(n);
          if (expect(TokenType::Comma)) continue;
          if (!expect(TokenType::CParen)) diag_error("expected ',' or ')'");
          break;
        }
      }
      e = node(ast::FunCall{.callee=e, .args=std::move(args)}, e->loc);
    } else if (m_tok.type == TokenType::Inc || m_tok.type == TokenType::Dec) {
      TokenType op = m_tok.type;
      if (!e->is_lvalue()) {
        diag_error({.loc=m_tok.loc, .len=2}, "lvalue required in post-{} operator",
                   (op == TokenType::Inc ? "increment" : "decrement"));
      }
      consume();
      e = node(ast::IncDec{.prefix=false, .op=op, .value=e}, e->loc);
    } else if (expect(TokenType::OBracket)) {
      // v[1] == *(v + 1)
      ast::Node *idx = parse_rvalue();
      if (!idx) return e;
      if (!expect(TokenType::CBracket)) diag_error("expected ']' after expression");
      return node(ast::Index{.base=e, .idx=idx}, e->loc);
    } else break;
  }
  return e;
}

ast::FunDef Parser::parse_func(std::string_view name, Location loc)
{
  std::vector<ast::Name> params{};
  while (!expect(TokenType::CParen)) {
    if (m_tok.type != TokenType::Ident) {
      diag_error("expected an identifier in function parameters");
      break;
    }
    params.push_back(ast::Name{m_tok.lexeme, m_tok.loc});
    consume();

    if (expect(TokenType::Comma)) continue;
    if (!expect(TokenType::CParen)) diag_error("expected ',' or ')'");
    break;
  }

  ast::Node *body = nullptr;
  if (m_tok.type != TokenType::Semicolon && m_tok.type == TokenType::OCurly) {
    body = parse_stmt();
  } else diag_error("expected '{{'");
  return {name, std::move(params), body, loc};
}

static void dumper(const ast::Node *n, std::string &out, int depth);
static void indent(std::string &out, int depth) { out.append(depth*2, ' '); }
static std::string join_params(const std::vector<ast::Name> &ps);

void dump_ast(const ast::Program &program, std::string &out, int depth)
{
  indent(out, depth);

  out += "Program\n";
  for (const auto &[name, var] : program.globals) {
    out += "Global ";
    if (var.is_vector) {
      if (var.size) format_append(out, "{}[{}]", name, *var.size);
      else format_append(out, "{}[]", name);
    } else format_append(out, "{}", name);
    out += '\n';
    for (ast::Node *v : var.values) dumper(v, out, depth + 1);
  }

  for (const auto &[name, f] : program.functions) {
    format_append(out, "FunDef {}({})\n", name, join_params(f.params));
    dumper(f.body, out, depth + 1);
  }
}

static std::string join_params(const std::vector<ast::Name> &ps) {
  std::string out;
  for (size_t i = 0; auto &[name, _] : ps) {
    if (i != 0) out += ", ";
    out += name;
    i++;
  }
  return out;
}

static void dumper(const ast::Node *n, std::string &out, int depth)
{
  indent(out, depth);
  if (!n) { out += "<null>\n"; return; }

  match(n,
    [&](const ast::Unary &unary) {
      format_append(out, "Unary {} ({})\n", op_text(unary.op), unary.op);
      dumper(unary.operand, out, depth + 1);
    },
    [&](const ast::Deref &d) {
      out += "Deref\n";
      dumper(d.operand, out, depth + 1);
    },
    [&](const ast::Index &d) {
      out += "Index\n";
      dumper(d.base, out, depth + 1);
      dumper(d.idx,  out, depth + 1);
    },
    [&](const ast::Label &l) {
      out += "Label ";
      out += l.name;
      out += '\n';
      dumper(l.body, out, depth + 1);
    },
    [&](const ast::CaseLabel &l) {
      out += "CaseLabel\n";
      dumper(l.value, out, depth + 1);
      dumper(l.body, out, depth + 1);
    },
    [&](const ast::SwitchStmt &l) {
      out += "SwitchStmt\n";
      dumper(l.cond, out, depth + 1);
      dumper(l.body, out, depth + 1);
    },
    [&](const ast::AddrOf &ao) {
      out += "AddrOf\n";
      dumper(ao.operand, out, depth + 1);
    },
    [&](const ast::AutoDecl &ad) {
      out += "AutoDecl\n";
      for (const ast::AutoVar &av : ad.vars) {
        indent(out, depth + 1);
        out += av.name;
        if (av.size) {
          format_append(out, "[{}]", *av.size);
        }
        out += '\n';
      }
    },
    [&](const ast::Ternary &t) {
      out += "Ternary\n";
      dumper(t.cond, out, depth + 1);
      dumper(t.then_expr, out, depth + 1);
      if (t.else_expr) dumper(t.else_expr, out, depth + 1);
    },
    [&](const ast::GotoStmt &g) {
      out += "Goto\n";
      dumper(g.label, out, depth + 1);
    },
    [&](const ast::ReturnStmt &r) {
      out += "Return\n";
      dumper(r.ret_val, out, depth + 1);
    },
    [&](const ast::WhileStmt &w) {
      out += "While\n";
      dumper(w.cond, out, depth + 1);
      dumper(w.body, out, depth + 1);
    },
    [&](const ast::Assign &a) {
      out += a.op == TokenType::Eq ? "Assignment" : to_string(a.op);
      out += '\n';
      dumper(a.target, out, depth + 1);
      dumper(a.value, out, depth + 1);
    },
    [&](const ast::IncDec &id) {
      out += id.prefix ? "Pre" : "Post";
      out += to_string(id.op);
      out += '\n';
      dumper(id.value, out, depth + 1);
    },
    [&](const ast::Block &b) {
      out += "Block\n";
      for (const ast::Node *s : b.stmts) dumper(s, out, depth + 1);
    },
    [&](const ast::ExtrnDecl &x) {
      out += "Extrn";
      for (const auto &[name, _] : x.names) {
        out += ' ';
        out += name;
      }
      out += '\n';
    },
    [&](const ast::FunCall &c) {
      out += "Call\n";
      indent(out, depth + 1); out += "callee:\n";
      dumper(c.callee, out, depth + 2);
      indent(out, depth + 1); out += "args:\n";
      for (const ast::Node *a : c.args) dumper(a, out, depth + 2);
    },
    [&](const ast::BinOp &b) {
      format_append(out, "BinOp '{}'\n", b.op);
      dumper(b.lhs, out, depth + 1);
      dumper(b.rhs, out, depth + 1);
    },
    [&](const ast::IfStmt &i) {
      out += "If\n";
      dumper(i.cond, out, depth + 1);
      dumper(i.then_body, out, depth + 1);
      if (i.else_body) dumper(i.else_body, out, depth + 1);
    },
    [&](const ast::Name &n)   { format_append(out, "Name {}\n", n.name); },
    [&](const ast::Number &n) { format_append(out, "Number {}\n", n.value); },
    [&](const ast::Char &c)   { format_append(out, "Char 0x{:x}\n", c.value); },
    [&](const ast::String &s) { format_append(out, "String \"{}\"\n", s.value); }
  );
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
        diag_error("stray escape character");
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
        diag_error({.loc=m_tok.loc, .off=size_t(it - sv.cbegin() - 1), .len=2}, "invalid escape character: '*{}'", *it);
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
