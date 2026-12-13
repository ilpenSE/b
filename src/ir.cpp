#include "ir.hpp"
#define DEBUG 0

std::pair<const ir::Module &, const ir::Scope &> IR::generate(const ast::Program &program)
{
  for (const ast::FunDef &fun : program.functions)
    m_global.symbols[fun.name] = {.type=ir::SymbolType::Function, .loc=fun.loc};

  for (const ast::VarDef &var : program.globals)   declare_global(var);

  for (const ast::FunDef &fun : program.functions) define_function(fun);

  return {m_module, m_global};
}

void IR::define_function(const ast::FunDef &fn)
{
  ir::Function fctx;
  fctx.scope.parent = &m_global;

  for (auto &[name, loc] : fn.params) {
    int slot = fctx.nslots++;
    if (fctx.scope.symbols.contains(name)) {
      report_error(loc, "duplicate parameter: '{}'", name);
      continue;
    }
    fctx.scope.symbols[name] = {.type=ir::SymbolType::Param, .loc=loc, .slot=slot};
  }
  fctx.nparams = fn.params.size();

  fctx.new_block("fn.entry");
  fctx.set_block(0);

  std::span<ast::Node *const> stmts;
  if (auto it = std::get_if<ast::Block>(fn.body)) {
    stmts = it->stmts;
  } else stmts = {&fn.body, 1};

  for (const ast::Node *stmt : stmts) {
    generate_stmt(fctx, stmt);
  }

  // validate gotos
  for (auto &[name, info] : fctx.labels) {
    if (info.used && !info.defined) {
      report_error(info.loc, "undefined label: '{}'", name);
    }
  }

  // finish function, implicit return to all unfinished labels
  for (size_t i = 0; i < fctx.blocks.size(); i++) {
    if (!fctx.is_terminated(i)) fctx.blocks[i].ops.push_back(ir::Ret{make_imm(0)});
  }

  m_module.functions[fn.name] = std::move(fctx);
}

void IR::generate_stmt(ir::Function &fn, const ast::Node *stmt)
{
  if (!stmt) return;

  if (is_expr(stmt)) {
    expr_operand(fn, stmt);
    return;
  }

  std::visit(overloaded{
    [&](const ast::Block &b){ for (const ast::Node *n : b.stmts) generate_stmt(fn, n); },
    [&](const ast::ExtrnDecl &ed){ fn.scope.add_extrn(ed); },
    [&](const ast::AutoDecl &ad){
      fn.scope.add_auto(ad, fn.nslots, [this](Location loc, std::string_view name){
        report_error(loc, "redefition of automatic variable '{}'", name);
      });
    },
    [&](const ast::ReturnStmt &s) { generate_return(fn, s); },
    [&](const ast::WhileStmt &ws) { generate_whilestmt(fn, ws); },
    [&](const ast::GotoStmt &gs)  { generate_goto(fn, gs, stmt->loc); },
    [&](const ast::SwitchStmt &is){ generate_switchstmt(fn, is); },
    [&](const ast::IfStmt &is)    { generate_ifstmt(fn, is); },
    [&](const ast::CaseLabel &l)  { generate_caselabel(fn, l, stmt->loc); },
    [&](const ast::Label &l)      { generate_label(fn, l, stmt->loc); },
    [&](auto){
      eprintln("add statement '{}' in function scope", to_string(stmt));
      todo();
    },
  }, *stmt);
}

void IR::generate_label(ir::Function &fn, const ast::Label &l, Location loc)
{
  ir::Label &info = fn.label_info(l.name);
  if (info.defined) {
    report_error(loc, "redefinition of label: '{}'", l.name);
    return;
  }
  info.defined = true;

  auto b = info.block;
  emit_jmp_if_open(fn, b);
  fn.set_block(b);
  generate_stmt(fn, l.body);
}

void IR::generate_goto(ir::Function &fn, const ast::GotoStmt &s, Location loc)
{
  if (!std::holds_alternative<ast::Name>(*s.label)) {
    report_error(loc, "computed goto not supported");
    return;
  }
  auto name = std::get<ast::Name>(*s.label).name;
  ir::Label &info = fn.label_info(name);

  if (!info.used) {
    info.used = true;
    info.loc = loc;
  }

  emit_jmp(fn, info.block);
  fn.set_block(fn.new_block("after.goto"));
}

void IR::generate_caselabel(ir::Function &fn, const ast::CaseLabel &s, Location loc)
{
  if (fn.switches.empty()) {
    report_error(loc, "case outside switch");
    return;
  }
  auto &sc = fn.switches.back();

  if (!is_one_of<ast::Number, ast::Char>(*s.value)) {
    report_error(loc, "case expression should be constant");
    return;
  }
  int64_t v = const_operand(fn.scope, s.value).imm;
  if (sc.cases.contains(v)) {
    report_error(loc, "duplicate case");
    return;
  }

  auto b = fn.new_block("case");
  emit_jmp_if_open(fn, b);
  fn.set_block(b);
  sc.cases[v] = b;
  generate_stmt(fn, s.body);
}

void IR::generate_switchstmt(ir::Function &fn, const ast::SwitchStmt &s)
{
  ir::Operand cond = expr_operand(fn, s.cond);

  auto dispatch_b = fn.new_block("switch.dispatch");
  auto body_b     = fn.new_block("switch.body");
  auto end_b      = fn.new_block("switch.end");

  emit_jmp(fn, dispatch_b);
  fn.switches.push_back({.end_b=end_b});
  fn.set_block(body_b);
  generate_stmt(fn, s.body);
  emit_jmp_if_open(fn, end_b);
  ir::Switch ctx = std::move(fn.switches.back());
  fn.switches.pop_back();

  fn.set_block(dispatch_b);
  for (auto &[val, bidx] : ctx.cases) {
    auto next = fn.new_block("switch.next");
    auto c = emit_binop(fn, ir::BinOp::Eq, cond, make_imm(val));
    emit_br(fn, c, bidx, next);
    fn.set_block(next);
  }

  fn.set_block(end_b);
}

void IR::generate_whilestmt(ir::Function &fn, const ast::WhileStmt &ws)
{
  auto cond_b = fn.new_block("while.cond");
  auto body_b = fn.new_block("while.body");
  auto end_b = fn.new_block("while.end");

  emit_jmp_if_open(fn, cond_b);
  fn.set_block(cond_b);

  auto condition = expr_operand(fn, ws.cond);

  emit_br(fn, condition, body_b, end_b);

  fn.set_block(body_b);
  generate_stmt(fn, ws.body);
  emit_jmp_if_open(fn, cond_b);

  fn.set_block(end_b);
}

void IR::generate_ifstmt(ir::Function &fn, const ast::IfStmt &s)
{
  generate_conditional(fn, s.cond, s.then_body, s.else_body,
                       [&](const ast::Node *n){
                         generate_stmt(fn, n);
                       },
                       [&](const ast::Node *n){
                         generate_stmt(fn, n);
                       });
}

void IR::generate_ternary(ir::Function &fn, const ast::Ternary &t, ir::Operand &out)
{
  generate_conditional(fn, t.cond, t.then_expr, t.else_expr,
                       [&](const ast::Node *n){
                         emit_store(fn, out, expr_operand(fn, n));
                       },
                       [&](const ast::Node *n){
                         emit_store(fn, out, expr_operand(fn, n));
                       });
}

void IR::generate_return(ir::Function &fn, const ast::ReturnStmt &retstmt)
{
  auto operand = retstmt.ret_val ? expr_operand(fn, retstmt.ret_val) : make_imm(0);
  emit_ret(fn, operand);
  fn.set_block(fn.new_block("unreachable"));
}

void IR::declare_global(const ast::VarDef &vd)
{
  if (m_module.globals.contains(vd.name)) {
    report_error(vd.loc, "redefinition of global variable '{}'", vd.name);
    return;
  }

  ir::GlobalData data;
  data.is_vector = vd.is_vector;

  for (ast::Node *n : vd.values)
    data.inits.push_back(const_operand(m_global, n));

  if (!vd.is_vector) { // x
    data.words = std::max<int>(1, vd.values.size());
  } else if (vd.size) { // x[NUMBER]
    data.words = *vd.size + 1; // Original B: v[n] means v has n + 1 words
    if (vd.values.size() > data.words) {
      report_error(vd.loc, "too many initializers ({}) for vector with explicit size: {}", vd.values.size(), data.words);
    }
  } else { // x[]
    data.words = vd.values.size();
  }

  m_global.symbols[vd.name] = {.type=ir::SymbolType::Global, .loc=vd.loc, .is_vector=data.is_vector, .size=vd.values.size()};
  m_module.globals[vd.name] = std::move(data);
}

ir::Operand IR::lvalue_operand(ir::Function &fn, ast::Node *n)
{
  ir::Operand ret = make_imm(0);
  std::visit(overloaded{
    [&](ast::Name id){
      auto s = fn.scope.lookup(id.name);
      if (!s) {
        report_error(n->loc, "undeclared identifier: '{}'", id.name);
        return;
      }

      switch (s->type) {
      case ir::SymbolType::Auto:
      case ir::SymbolType::Param:
        ret = {.type=ir::OperandType::Slot, .idx=s->slot};
        break;
      case ir::SymbolType::Global:
        ret = {.type=ir::OperandType::Global, .name=id.name};
        break;
      case ir::SymbolType::Extrn: {
        auto g = m_global.lookup(id.name);
        if (g && g->type == ir::SymbolType::Global) {
          ret = {.type=ir::OperandType::Global, .name=id.name};
        } else ret = {.type=ir::OperandType::Label, .name=id.name};
      } break;
      case ir::SymbolType::Function: {
        report_error(n->loc, "cannot take lvalue of function: '{}'", id.name);
      } break;
      }
    },
    [&](ast::Deref d){
      ret = expr_operand(fn, d.operand);
    },
    [&](auto){
      report_error(n->loc, "lvalue required");
    },
  }, *n);

  return ret;
}

ir::Operand IR::expr_operand(ir::Function &fn, const ast::Node *n)
{
  ir::Operand r;
  std::visit(overloaded{
    [&](const ast::FunCall &fc){
      std::vector<ir::Operand> args;
      for (const ast::Node *n : fc.args) {
        args.push_back(expr_operand(fn, n));
      }

      if (!std::holds_alternative<ast::Name>(*fc.callee)) {
        report_error(fc.callee->loc, "only functions can be called");
        return;
      }
      ir::Operand callee = {.type=ir::OperandType::Label, .name=std::get<ast::Name>(*fc.callee).name};

      r = emit_func(fn, callee, std::move(args));
    },
    [&](const ast::Ternary &t){
      ir::Operand slot = {.type=ir::OperandType::Slot, .idx=fn.nslots++};
      generate_ternary(fn, t, slot);
      r = emit_load(fn, slot);
    },
    [&](const ast::Unary &u){
      auto operand = expr_operand(fn, u.operand);
      r = emit_unary(fn, ir::unary_op_of(u.op), operand);
    },
    [&](const ast::BinOp &bo){
      auto lhs = expr_operand(fn, bo.lhs);
      auto rhs = expr_operand(fn, bo.rhs);

      r = emit_binop(fn, ir::binop_of(bo.op), lhs, rhs);
    },
    [&](const ast::IncDec &id){
      auto loc = lvalue_operand(fn, id.value);
      ir::Operand old = emit_load(fn, loc);
      ir::Operand neu = emit_binop(fn, ir::binop_of(id.op), old, make_imm(1));
      emit_store(fn, loc, neu);
      r = id.prefix ? neu : old;
    },
    [&](const ast::Assign &as){
      auto lhs = lvalue_operand(fn, as.target);

      ir::Operand val;
      if (as.op == TokenType::Eq) {
        val = expr_operand(fn, as.value);
      } else {
        auto old = emit_load(fn, lhs);
        ir::Operand rhs = expr_operand(fn, as.value);
        val = emit_binop(fn, ir::binop_of(as.op), old, rhs);
      }

      emit_store(fn, lhs, val);
      r = val;
    },
    [&](ast::Deref d){
      r = emit_load(fn, expr_operand(fn, d.operand));
    },
    [&](ast::AddrOf ao){
      ir::Operand loc = lvalue_operand(fn, ao.operand);
      if (loc.type == ir::OperandType::Slot || loc.type == ir::OperandType::Global) {
        r = emit_addrof(fn, loc);
      } else r = loc;
    },
    [&](ast::Name ident){
      auto name = ident.name;

      auto s = fn.scope.lookup(name);
      if (!s) {
        report_error(n->loc, "undeclared identifier: '{}'", name);
        return;
      }

      switch(s->type) {
      case ir::SymbolType::Extrn:
      case ir::SymbolType::Function: r = {.type=ir::OperandType::Label, .name=name}; break;
      case ir::SymbolType::Auto:
      case ir::SymbolType::Param: {
        ir::Operand slot = {.type=ir::OperandType::Slot, .idx=s->slot};
        if (s->is_vector) r = emit_addrof(fn, slot);
        else r = emit_load(fn, slot);
      } break;
      case ir::SymbolType::Global: {
        ir::Operand g = {.type=ir::OperandType::Global, .name=name};
        r = s->is_vector ? g : emit_load(fn, g);
      } break;
      }
    },
    [&](auto){
      r = const_operand(fn.scope, n);
    },
  }, *n);
  return r;
}

ir::Operand IR::const_operand(const ir::Scope &scope, const ast::Node *n)
{
  if (auto *num   = std::get_if<ast::Number>(n)) return make_imm(num->value);
  if (auto *ch    = std::get_if<ast::Char>(n))   return make_imm(ch->value);
  if (auto *str   = std::get_if<ast::String>(n)) return make_str(str->value);
  if (auto *ident = std::get_if<ast::Name>(n)) {
    auto s = scope.lookup(ident->name);
    if (s) {
      if (s->type != ir::SymbolType::Global) {
        report_error(n->loc, "expression is not constant");
      }
      return make_imm(0);
    } else {
      report_error(n->loc, "undeclared identifier: '{}'", ident->name);
      return make_imm(0);
    }
  }
  report_error(n->loc, "must be constant");
  return make_imm(0);
}

ir::Operand IR::make_str(const std::string &str)
{
  // TODO: String interning here
  m_module.strings.push_back(str);
  return {.type=ir::OperandType::Str, .idx=(int)m_module.strings.size() - 1};
}

std::string ir::Module::to_string(size_t indentation) const
{
  std::string result;

  auto indent = [&](){ result.append(indentation, ' '); };

  for (auto &[name, data] : globals) {
    format_append(result, "global {}", name);

    if (data.is_vector) {
      format_append(result, "[{}]", data.words);
    }

    result += " = ";
    for (size_t i = 0; i < data.words; i++) {
      if (i != 0) result += ", ";
      if (i < data.inits.size()) {
        result += data.inits[i].to_string();
      } else {
        result += "Imm(0)";
      }
    }
    result += "\n";
  }

  result += "\n";
  for (auto &[name, ctx] : functions) {
#if DEBUG
    for (auto &[name, sym] : ctx.scope.symbols) {
      println("{}: {}", name, sym);
    }
#endif

    format_append(result, "fn {}({}):\n", name, ctx.nparams);
    for (size_t i = 0; auto &block : ctx.blocks) {
      format_append(result, "{}({}):\n", block.label, i);
      for (auto &op : block.ops) {
        indent();
        result += ir::to_string(op);
        result += '(';

        size_t start = result.size();
        auto append_str = [&](std::string_view str){
          if (result.size() != start) result += ", ";
          result += str;
        };
        auto append_op = [&](const Operand &o){ append_str(o.to_string()); };

        std::visit(overloaded{
          [&](const None   &v) {},
          [&](const Load   &v) { append_op(v.dst); append_op(v.src); },
          [&](const Store  &v) { append_op(v.dst); append_op(v.src); },
          [&](const Ret    &v) { append_op(v.value); },
          [&](const AddrOf &v) { append_op(v.dst); append_op(v.value); },
          [&](const Jmp    &v) { append_op(v.block); },
          [&](const Br     &v) { append_op(v.cond); append_op(v.then_b); append_op(v.else_b); },
          [&](const Call   &v) {
            append_op(v.callee); append_op(v.retval);
            for (auto &a : v.args) append_op(a);
          },
          [&](const Binary &v) {
            append_str(ir::to_string(v.type));
            append_op(v.dst); append_op(v.lhs); append_op(v.rhs);
          },
          [&](const Unary  &v) {
            append_str(ir::to_string(v.type));
            append_op(v.dst); append_op(v.value);
          },
        }, op);

        result += ")\n";
      }
      i++;
    }
  }

  result += "\nstrings:\n";
  for (size_t i = 0; auto &str : strings) {
    indent();
    format_append(result, "{}: '{}'\n", i, str);
    i++;
  }

  return result;
}
