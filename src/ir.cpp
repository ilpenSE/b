#include "ir.hpp"
#define DEBUG 0

std::pair<const ir::Module &, const ir::Scope &> IR::generate(const ast::Program &program)
{
  for (const ast::FunDef &fun : program.functions)
    m_global.symbols[fun.name] = ir::sym::Function{.loc=fun.loc};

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
    fctx.scope.symbols[name] = ir::sym::Param{.loc=loc, .slot=slot};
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

  match(stmt,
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
    }
  );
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

  if (!holds_one_of<ast::Number, ast::Char>(*s.value)) {
    report_error(loc, "case only accepts constants (number or char literal)");
    return;
  }

  auto v = std::get<ir::operand::Imm>(const_operand(fn.scope, s.value)).imm;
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
    data.words = *vd.size;
    if (vd.values.size() > data.words) {
      report_error(vd.loc, "too many initializers ({}) for vector with explicit size: {}", vd.values.size(), data.words);
      data.words = vd.values.size();
    }
  } else { // x[]
    data.words = vd.values.size();
  }

  m_global.symbols[vd.name] = ir::sym::Global{.loc=vd.loc, .is_vector=data.is_vector, .size=data.words};
  m_module.globals[vd.name] = std::move(data);
}

ir::Operand IR::lvalue_operand(ir::Function &fn, ast::Node *n)
{
  return match(n,
    [&](ast::Name id){
      auto s = fn.scope.lookup(id.name);
      if (!s) {
        report_error(n->loc, "undeclared identifier: '{}'", id.name);
        return make_imm(0);
      }

       return match<ir::Operand>(*s,
         [&](const ir::sym::Auto  &v)  { return ir::operand::Slt{v.slot}; },
         [&](const ir::sym::Param &v)  { return ir::operand::Slt{v.slot}; },
         [&](const ir::sym::Global &v) { return ir::operand::Glb{id.name}; },
         [&](const ir::sym::Extrn &v) -> ir::Operand {
           auto g = m_global.lookup(id.name);
           if (g && std::holds_alternative<ir::sym::Global>(*g)) {
             return ir::operand::Glb{id.name};
           } else return ir::operand::Lbl{id.name};
         },
         [&](const ir::sym::Function &){
           report_error(n->loc, "cannot take lvalue of function: '{}'", id.name);
           return make_imm(0);
         }
       );
     },
     [&](ast::Deref d){
       return expr_operand(fn, d.operand);
     },
     [&](auto){
       report_error(n->loc, "lvalue required");
       return make_imm(0);
     }
    );
}

ir::Operand IR::expr_operand(ir::Function &fn, const ast::Node *n)
{
  return match(n,
    [&](const ast::FunCall &fc){
      std::vector<ir::Operand> args;
      for (const ast::Node *n : fc.args) {
        args.push_back(expr_operand(fn, n));
      }
      if (!std::holds_alternative<ast::Name>(*fc.callee)) {
        report_error(fc.callee->loc, "only functions can be called");
        return make_imm(0);
      }
      ir::Operand callee = ir::operand::Lbl{std::get<ast::Name>(*fc.callee).name};

      return emit_func(fn, callee, std::move(args));
    },
    [&](const ast::Ternary &t){
      ir::Operand slot = ir::operand::Slt{fn.nslots++};
      generate_ternary(fn, t, slot);
      return emit_load(fn, slot);
    },
    [&](const ast::Unary &u){
      auto operand = expr_operand(fn, u.operand);
      return emit_unary(fn, ir::unary_op_of(u.op), operand);
    },
    [&](const ast::BinOp &bo){
      auto lhs = expr_operand(fn, bo.lhs);
      auto rhs = expr_operand(fn, bo.rhs);

      return emit_binop(fn, ir::binop_of(bo.op), lhs, rhs);
    },
    [&](const ast::IncDec &id){
      auto loc = lvalue_operand(fn, id.value);
      ir::Operand old = emit_load(fn, loc);
      ir::Operand neu = emit_binop(fn, ir::binop_of(id.op), old, make_imm(1));
      emit_store(fn, loc, neu);
      return id.prefix ? neu : old;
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
      return val;
    },
    [&](ast::Deref d){
      return emit_load(fn, expr_operand(fn, d.operand));
    },
    [&](ast::AddrOf ao){
      ir::Operand loc = lvalue_operand(fn, ao.operand);
      if (holds_one_of<ir::operand::Slt, ir::operand::Glb>(loc)) {
        return emit_addrof(fn, loc);
      } else return loc;
    },
    [&](ast::Name ident){
      auto name = ident.name;

      auto s = fn.scope.lookup(name);
      if (!s) {
        report_error(n->loc, "undeclared identifier: '{}'", name);
        return make_imm(0);
      }

      return match<ir::Operand>(*s,
        [&](const one_of<ir::sym::Extrn, ir::sym::Function> auto &) {
          return ir::operand::Lbl{name};
        },
        [&](const ir::sym::Auto &v) {
          ir::Operand slot = ir::operand::Slt{v.slot};
          if (v.size) return emit_addrof(fn, slot);
          else return emit_load(fn, slot);
        },
        [&](const ir::sym::Param &v) {
          ir::Operand slot = ir::operand::Slt{v.slot};
          return emit_load(fn, slot);
        },
        [&](const ir::sym::Global &v) {
          ir::Operand g = ir::operand::Glb{name};
          return v.is_vector ? g : emit_load(fn, g);
        }
      );
    },
    [&](auto){
      return const_operand(fn.scope, n);
    }
  );
}

ir::Operand IR::const_operand(const ir::Scope &scope, const ast::Node *n)
{
  return match(n,
    [&](ast::Number num)        { return make_imm(num.value); },
    [&](ast::Char ch)           { return make_imm(ch.value); },
    [&](const ast::String &str) { return make_str(str.value); },
    [&](ast::Name ident) -> ir::Operand {
      auto name = ident.name;
      auto s = scope.lookup(name);
      if (s) {
        if (std::holds_alternative<ir::sym::Global>(*s)) {
          report_error(n->loc, "expression is not constant");
          return make_imm(0);
        }
        return ir::operand::Glb{name};
      } else {
        report_error(n->loc, "undeclared identifier: '{}'", name);
        return make_imm(0);
      }
    },
    [&](const auto &) {
      report_error(n->loc, "must be constant");
      return make_imm(0);
    }
  );
}

ir::Operand IR::make_str(const std::string &str)
{
  // TODO: String interning here
  m_module.strings.push_back(str);
  return ir::operand::Str{(int)m_module.strings.size() - 1};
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

        match(op,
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
          }
        );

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
