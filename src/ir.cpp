#include "ir.hpp"
#define DEBUG 0

std::pair<Module, Scope> IR::generate(const ast::Program &program)
{
  for (const ast::FunDef &fun : program.functions) define_function(fun);
  for (const ast::VarDef &var : program.globals)   declare_global(var);

  return {std::move(m_module), std::move(m_global)};
}

void IR::define_function(const ast::FunDef &fn)
{
  Function fctx;
  fctx.scope.parent = &m_global;

  for (auto &[name, loc] : fn.params) {
    int slot = fctx.nslots++;
    if (fctx.scope.symbols.contains(name)) {
      report_error(loc, "duplicate parameter: '{}'", name);
      continue;
    }
    fctx.scope.symbols[name] = {.type=SymbolType::Param, .loc=loc, .slot=slot};
  }
  fctx.nparams = fn.params.size();

  fctx.new_block("entry");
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
    if (!fctx.is_terminated(i)) fctx.blocks[i].instrs.push_back({.op=Op::Ret, .a=make_imm(0)});
  }

  m_module.functions[fn.name] = fctx;
}

void IR::generate_stmt(Function &fn, const ast::Node *stmt)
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

void IR::generate_label(Function &fn, const ast::Label &l, Location loc)
{
  Label &info = fn.label_info(l.name);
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

void IR::generate_goto(Function &fn, const ast::GotoStmt &s, Location loc)
{
  if (!std::holds_alternative<ast::Name>(*s.label)) {
    report_error(loc, "computed goto not supported");
    return;
  }
  auto name = std::get<ast::Name>(*s.label).name;
  Label &info = fn.label_info(name);

  if (!info.used) {
    info.used = true;
    info.loc = loc;
  }

  emit_jmp(fn, info.block);
  fn.set_block(fn.new_block("after.goto"));
}

void IR::generate_caselabel(Function &fn, const ast::CaseLabel &s, Location loc)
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

void IR::generate_switchstmt(Function &fn, const ast::SwitchStmt &s)
{
  Operand cond = expr_operand(fn, s.cond);

  auto dispatch_b = fn.new_block("switch.dispatch");
  auto body_b     = fn.new_block("switch.body");
  auto end_b      = fn.new_block("switch.end");

  emit_jmp(fn, dispatch_b);
  fn.switches.push_back({.end_b=end_b});
  fn.set_block(body_b);
  generate_stmt(fn, s.body);
  emit_jmp_if_open(fn, end_b);
  Switch ctx = std::move(fn.switches.back());
  fn.switches.pop_back();

  fn.set_block(dispatch_b);
  for (auto &[val, bidx] : ctx.cases) {
    auto next = fn.new_block("switch.next");
    auto c = emit_binop(fn, Op::Eq, cond, make_imm(val));
    emit(fn, {.op=Op::Br, .a=c, .b=make_block(bidx), .args={make_block(next)}});
    fn.set_block(next);
  }

  fn.set_block(end_b);
}

void IR::generate_whilestmt(Function &fn, const ast::WhileStmt &ws)
{
  auto cond_b = fn.new_block("while.cond");
  auto body_b = fn.new_block("while.body");
  auto end_b = fn.new_block("while.end");

  emit_jmp_if_open(fn, cond_b);
  fn.set_block(cond_b);

  auto condition = expr_operand(fn, ws.cond);

  emit(fn, {.op=Op::Br, .a=condition, .b=make_block(body_b),
            .args={make_block(end_b)}});

  fn.set_block(body_b);
  generate_stmt(fn, ws.body);
  emit_jmp_if_open(fn, cond_b);

  fn.set_block(end_b);
}

void IR::generate_ifstmt(Function &fn, const ast::IfStmt &s)
{
  generate_conditional(fn, s.cond, s.then_body, s.else_body,
                       [&](const ast::Node *n){
                         generate_stmt(fn, n);
                       },
                       [&](const ast::Node *n){
                         generate_stmt(fn, n);
                       });
}

void IR::generate_ternary(Function &fn, const ast::Ternary &t, Operand &out)
{
  generate_conditional(fn, t.cond, t.then_expr, t.else_expr,
                       [&](const ast::Node *n){
                         emit_store(fn, out, expr_operand(fn, n));
                       },
                       [&](const ast::Node *n){
                         emit_store(fn, out, expr_operand(fn, n));
                       });
}

void IR::generate_return(Function &fn, const ast::ReturnStmt &retstmt)
{
  auto operand = retstmt.ret_val ? expr_operand(fn, retstmt.ret_val) : make_imm(0);
  emit_ret(fn, operand);
  fn.set_block(fn.new_block("unreachable"));
}

void IR::emit_jmp(Function &func, BlockIdx bidx)
{ emit(func, {.op=Op::Jmp, .a=make_block(bidx)}); }

void IR::emit_ret(Function &func, const Operand &o)
{ emit(func, {.op=Op::Ret, .a=o}); }

void IR::emit_jmp_if_open(Function &func, BlockIdx bidx)
{
  if (!func.is_terminated()) emit_jmp(func, bidx);
}

void IR::declare_global(const ast::VarDef &vd)
{
  if (m_module.globals.contains(vd.name)) {
    report_error(vd.loc, "redefinition of global variable '{}'", vd.name);
    return;
  }

  GlobalData data;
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

  m_module.globals[vd.name] = data;
}

Operand IR::lvalue_operand(Function &fn, ast::Node *n)
{
  Operand ret = make_imm(0);
  std::visit(overloaded{
    [&](ast::Name id){
      auto s = fn.scope.lookup(id.name);
      if (!s) {
        report_error(n->loc, "undeclared identifier: '{}'", id.name);
        return;
      }

      switch (s->type) {
      case SymbolType::Auto:
      case SymbolType::Param:
        ret = {.type=OperandType::Slot, .idx=s->slot};
        break;
      case SymbolType::Global:
        ret = {.type=OperandType::Global, .name=id.name};
        break;
      case SymbolType::Extrn: {
        auto g = m_global.lookup(id.name);
        if (g && g->type == SymbolType::Global) {
          ret = {.type=OperandType::Global, .name=id.name};
        } else ret = {.type=OperandType::Label, .name=id.name};
      } break;
      case SymbolType::Function: {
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

Operand IR::expr_operand(Function &fn, const ast::Node *n)
{
  Operand r;
  std::visit(overloaded{
    [&](const ast::FunCall &fc){
      std::vector<Operand> args;
      for (const ast::Node *n : fc.args) {
        args.push_back(expr_operand(fn, n));
      }

      if (!std::holds_alternative<ast::Name>(*fc.callee)) {
        report_error(fc.callee->loc, "only functions can be called");
        return;
      }
      Operand callee = {.type=OperandType::Label, .name=std::get<ast::Name>(*fc.callee).name};

      r = emit_func(fn, callee, std::move(args));
    },
    [&](const ast::Ternary &t){
      Operand slot = {.type=OperandType::Slot, .idx=fn.nslots++};
      generate_ternary(fn, t, slot);
      r = emit_load(fn, slot);
    },
    [&](const ast::Unary &u){
      auto operand = expr_operand(fn, u.operand);
      r = emit_unary(fn, unary_op_of(u.op), operand);
    },
    [&](const ast::BinOp &bo){
      auto lhs = expr_operand(fn, bo.lhs);
      auto rhs = expr_operand(fn, bo.rhs);

      r = emit_binop(fn, binop_of(bo.op), lhs, rhs);
    },
    [&](const ast::IncDec &id){
      auto loc = lvalue_operand(fn, id.value);
      Operand old = emit_load(fn, loc);
      Operand neu = emit_binop(fn, binop_of(id.op), old, make_imm(1));
      emit_store(fn, loc, neu);
      r = id.prefix ? neu : old;
    },
    [&](const ast::Assign &as){
      auto lhs = lvalue_operand(fn, as.target);

      Operand val;
      if (as.op == TokenType::Eq) {
        val = expr_operand(fn, as.value);
      } else {
        auto old = emit_load(fn, lhs);
        Operand rhs = expr_operand(fn, as.value);
        val = emit_binop(fn, binop_of(as.op), old, rhs);
      }

      emit_store(fn, lhs, val);
      r = val;
    },
    [&](ast::Deref d){
      r = emit_load(fn, expr_operand(fn, d.operand));
    },
    [&](ast::AddrOf ao){
      Operand loc = lvalue_operand(fn, ao.operand);
      if (loc.type == OperandType::Slot || loc.type == OperandType::Global) {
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
      case SymbolType::Extrn:
      case SymbolType::Function: r = {.type=OperandType::Label, .name=name}; break;
      case SymbolType::Auto:
      case SymbolType::Param: {
        Operand slot = {.type=OperandType::Slot, .idx=s->slot};
        if (s->is_vector) r = emit_addrof(fn, slot);
        else r = emit_load(fn, slot);
      } break;
      case SymbolType::Global: {
        Operand g = {.type=OperandType::Global, .name=name};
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

Operand IR::const_operand(const Scope &scope, const ast::Node *n)
{
  if (auto *num   = std::get_if<ast::Number>(n)) return make_imm(num->value);
  if (auto *ch    = std::get_if<ast::Char>(n))   return make_imm(ch->value);
  if (auto *str   = std::get_if<ast::String>(n)) return make_str(str->value);
  if (auto *ident = std::get_if<ast::Name>(n)) {
    auto s = scope.lookup(ident->name);
    if (s) {
      if (s->type != SymbolType::Global) {
        report_error(n->loc, "expression is not constant");
      }
      return {.type=OperandType::Global, .name=ident->name};
    } else {
      report_error(n->loc, "undeclared identifier: '{}'", ident->name);
      return make_imm(0);
    }
  }
  report_error(n->loc, "must be constant");
  return make_imm(0);
}

void IR::emit(Function &fn, const Instr &instr)
{
  fn.cur().instrs.push_back(instr);
}

Operand IR::emit_binop(Function &fn, Op op, const Operand &lhs, const Operand &rhs)
{
  Operand dst = new_reg(fn);
  emit(fn, {.op=op, .dst=dst, .a=lhs, .b=rhs});
  return dst;
}

Operand IR::emit_unary(Function &fn, Op op, const Operand &s)
{
  Operand dst = new_reg(fn);
  emit(fn, {.op=op, .dst=dst, .a=s});
  return dst;
}

void IR::emit_store(Function &fn, const Operand &dst, const Operand &src)
{ emit(fn, {.op=Op::Store, .dst=dst, .a=src}); }

Operand IR::emit_load(Function &fn, const Operand &s)
{ return emit_unary(fn, Op::Load, s); }

Operand IR::emit_addrof(Function &fn, const Operand &s)
{ return emit_unary(fn, Op::AddrOf, s); }

Operand IR::emit_func(Function &fn, const Operand &callee, std::vector<Operand> &&args)
{
  Operand retval = new_reg(fn);
  emit(fn, {.op=Op::Call, .dst=callee, .args=std::move(args)});
  return retval;
}

Operand IR::new_reg(Function &fn) {
  return {.type=OperandType::Reg, .idx=fn.next_reg++};
}

Operand IR::make_str(const std::string &str)
{
  // TODO: String interning here
  m_module.strings.push_back(str);
  return {.type=OperandType::Str, .idx=(int)m_module.strings.size() - 1};
}

std::string Module::to_string(size_t indentation)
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
      for (auto &instr : block.instrs) {
        indent();
        result += ::to_string(instr.op);
        result += '(';

        size_t start = result.size();
        auto append_op = [&](const Operand &o){
          if (result.size() != start) result += ", ";
          result += o.to_string();
        };

        if (instr.dst) append_op(*instr.dst);
        if (instr.a)   append_op(*instr.a);
        if (instr.b)   append_op(*instr.b);
        for (auto &a : instr.args) append_op(a);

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
