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
    if (fctx.scope.symbols.contains(name)) {
      report_error(loc, "duplicate parameter: '{}'", name);
      continue;
    }
    fctx.scope.symbols[name] = ir::sym::Param{.loc=loc, .slot=fctx.nslots++};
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

  // This is MAGNITUDES BETTER THAN C++ SHIT
//   if let Some(c) = const_operand(fn.scope, s.value) {
//     auto v = std::get<ir::operand::Imm>(c).imm;
//   } else return;
  auto fuck_cpp = const_operand(fn.scope, s.value);
  if (!fuck_cpp) return;
  auto v = std::get_if<ir::operand::Imm>(&*fuck_cpp); // std::get, std::holds_alternative accepts reference btw.
  if (!v) {
    report_error(loc, "case only accepts constants (number or char literal)");
    return;
  }
  auto imm = v->imm;

  if (sc.cases.contains(imm)) {
    report_error(loc, "duplicate case");
    return;
  }

  auto b = fn.new_block("case");
  emit_jmp_if_open(fn, b);
  fn.set_block(b);
  sc.cases[imm] = b;
  generate_stmt(fn, s.body);
}

void IR::generate_switchstmt(ir::Function &fn, const ast::SwitchStmt &s)
{
  auto cond = expr_operand(fn, s.cond);
  if (!cond) return;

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
    auto c = emit_binop(fn, ir::BinOp::Eq, *cond, make_imm(val));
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
  if (!condition) return;

  emit_br(fn, *condition, body_b, end_b);

  fn.set_block(body_b);
  generate_stmt(fn, ws.body);
  emit_jmp_if_open(fn, cond_b);

  fn.set_block(end_b);
}

void IR::generate_ifstmt(ir::Function &fn, const ast::IfStmt &s)
{
  auto on = [&](const ast::Node *n){
    generate_stmt(fn, n);
  };
  generate_conditional(fn, s.cond, s.then_body, s.else_body, on, on);
}

void IR::generate_ternary(ir::Function &fn, const ast::Ternary &t, ir::operand::Slt &out)
{
  auto on = [&](const ast::Node *n){
    auto res = expr_operand(fn, n);
    if (!res) return;
    emit_store(fn, out, *res);
  };
  generate_conditional(fn, t.cond, t.then_expr, t.else_expr, on, on);
}

void IR::generate_return(ir::Function &fn, const ast::ReturnStmt &retstmt)
{
  auto operand = retstmt.ret_val ? expr_operand(fn, retstmt.ret_val) : make_imm(0);
  if (!operand) return;
  emit_ret(fn, *operand);
  fn.set_block(fn.new_block("fn.unreachable"));
}

void IR::declare_global(const ast::VarDef &vd)
{
  if (m_module.globals.contains(vd.name)) {
    report_error(vd.loc, "redefinition of global variable '{}'", vd.name);
    return;
  }

  ir::GlobalData data;
  data.is_vector = vd.is_vector;

  for (ast::Node *n : vd.values) {
    auto c = const_operand(m_global, n);
    if (c) data.inits.push_back(*c);
  }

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

ir::PlaceOpt IR::lvalue_operand(ir::Function &fn, const ast::Node *n)
{
  // The designer behind this explicit return types and shit
  // should kill themselves because they're just a hindrance to humanity
  return match<ir::PlaceOpt>(n,
    [&](ast::Name id) -> ir::PlaceOpt {
      auto s = fn.scope.lookup(id.name);
      if (!s) {
        report_error(n->loc, "undeclared identifier: '{}'", id.name);
        return std::nullopt;
      }

       return match<ir::PlaceOpt>(*s, // son of a bitch compiler is addicted to ir::OperandOpt type so give it
         [&](const ir::sym::Auto  &v)  { return ir::operand::Slt{v.slot}; },
         [&](const ir::sym::Param &v)  { return ir::operand::Slt{v.slot}; },
         [&](const ir::sym::Global &v) { return ir::operand::Glb{v.is_vector, id.name}; },
         [&](const ir::sym::Extrn &v) -> ir::PlaceOpt {
           auto g = m_global.lookup(id.name);
           if (g) {
             if (auto it = std::get_if<ir::sym::Global>(&*g); it) {
               return ir::operand::Glb{it->is_vector, id.name};
             }
           }
           return ir::operand::Lbl{id.name};
         },
         [&](const ir::sym::Function &){
           report_error(n->loc, "cannot take lvalue of function: '{}'", id.name);
           return std::nullopt;
         }
       );
     },
     [&](ast::Deref d) -> ir::PlaceOpt {
       auto res = expr_operand(fn, d.operand);
       if (!res) return std::nullopt;
       bool is_imm = holds<ir::operand::Imm>(*res);
       if (!is_imm && !holds<ir::operand::Reg>(*res)) {
         report_error(n->loc, "only dereference constants, variables (auto/global) or vectors");
         return std::nullopt;
       }
       ir::Operand reg;
       if (is_imm) reg = emit_load(fn, std::get<ir::operand::Imm>(*res));
       else reg = std::move(*res);
       return ir::operand::Ptr{std::get<ir::operand::Reg>(reg)};
     },
     [&](auto) -> ir::PlaceOpt {
       report_error(n->loc, "lvalue required");
       return std::nullopt;
     }
    );
}

ir::OperandOpt IR::expr_operand(ir::Function &fn, const ast::Node *n)
{
  return match(n,
    [&](const ast::FunCall &fc) -> ir::OperandOpt {
      std::vector<ir::Operand> args;
      for (const ast::Node *n : fc.args) {
        auto operand = expr_operand(fn, n);
        if (operand) args.push_back(*operand);
      }
      if (!std::holds_alternative<ast::Name>(*fc.callee)) {
        report_error(fc.callee->loc, "only functions can be called");
        return std::nullopt;
      }
      ir::operand::Nam callee = {std::get<ast::Name>(*fc.callee).name};

      return emit_func(fn, callee, std::move(args));
    },
    [&](const ast::Ternary &t)  -> ir::OperandOpt {
      ir::operand::Slt slot = {fn.nslots++};
      generate_ternary(fn, t, slot);
      return emit_load(fn, slot);
    },
    [&](const ast::Unary &u) -> ir::OperandOpt {
      auto operand = expr_operand(fn, u.operand);
      if (!operand) return std::nullopt;
      return emit_unary(fn, ir::unary_op_of(u.op), *operand);
    },
    [&](const ast::BinOp &bo) -> ir::OperandOpt {
      auto lhs = expr_operand(fn, bo.lhs);
      if (!lhs) return std::nullopt;
      auto rhs = expr_operand(fn, bo.rhs);
      if (!rhs) return std::nullopt;

      return emit_binop(fn, ir::binop_of(bo.op), *lhs, *rhs);
    },
    [&](const ast::IncDec &id) -> ir::OperandOpt {
      auto loc = lvalue_operand(fn, id.value);
      if (!loc) return std::nullopt;
      auto old = emit_load(fn, *loc);
      auto neu = emit_binop(fn, ir::binop_of(id.op), old, make_imm(1));
      emit_store(fn, *loc, neu);
      return id.prefix ? neu : old;
    },
    [&](const ast::Assign &as) -> ir::OperandOpt {
      auto lhs = lvalue_operand(fn, as.target);
      if (!lhs) return std::nullopt;

      ir::Operand val;
      if (as.op == TokenType::Eq) {
        auto opt = expr_operand(fn, as.value);
        val = std::move(*opt);
      } else {
        auto old = emit_load(fn, *lhs);
        auto rhs = expr_operand(fn, as.value);
        if (!rhs) return std::nullopt;
        val = emit_binop(fn, ir::binop_of(as.op), old, *rhs);
      }

      emit_store(fn, *lhs, val);
      return val;
    },
    [&](ast::Deref d) -> ir::OperandOpt {
      auto loc = lvalue_operand(fn, n);
      if (!loc) return std::nullopt;
      return emit_load(fn, *loc);
    },
    [&](ast::AddrOf ao) -> ir::OperandOpt {
      auto loc = lvalue_operand(fn, ao.operand);
      if (!loc) return std::nullopt;
      // TODO: Fold &*p into p if loc holds Ptr (-O1)
      return emit_addrof(fn, *loc);
    },
    [&](ast::Name ident) -> ir::OperandOpt {
      auto name = ident.name;

      auto s = fn.scope.lookup(name);
      if (!s) {
        report_error(n->loc, "undeclared identifier: '{}'", name);
        return std::nullopt;
      }

      return match<ir::OperandOpt>(*s,
        [&](one_of<ir::sym::Extrn, ir::sym::Function> auto const &) {
          return emit_addrof(fn, ir::operand::Lbl{name});
        },
        [&](const ir::sym::Auto &v) {
          ir::operand::Slt slot = {v.slot};
          if (v.size) return emit_addrof(fn, slot);
          else return emit_load(fn, slot);
        },
        [&](const ir::sym::Param &v) {
          ir::operand::Slt slot = {v.slot};
          return emit_load(fn, slot);
        },
        [&](const ir::sym::Global &v) {
          ir::operand::Glb g = {v.is_vector, name};
          return v.is_vector ? emit_addrof(fn, g) : emit_load(fn, g);
        }
      );
    },
    [&](auto) -> ir::OperandOpt {
      return const_operand(fn.scope, n);
    }
  );
}

ir::OperandOpt IR::const_operand(const ir::Scope &scope, const ast::Node *n)
{
  // TODO: Constant folder (-O1)
  return match<ir::OperandOpt>(n,
    [&](ast::Number num)        -> ir::OperandOpt { return make_imm(num.value); },
    [&](ast::Char ch)           -> ir::OperandOpt { return make_imm(ch.value); },
    [&](const ast::String &str) -> ir::OperandOpt { return make_str(str.value); },
    [&](ast::Name ident) -> ir::OperandOpt {
      auto name = ident.name;
      auto s = scope.lookup(name);
      if (s) {
        auto it = std::get_if<ir::sym::Global>(&*s);
        if (!it) {
          report_error(n->loc, "expression is not constant");
          return std::nullopt;
        }
        return ir::operand::Glb{it->is_vector, name};
      } else {
        report_error(n->loc, "undeclared identifier: '{}'", name);
        return std::nullopt;
      }
    },
    [&](const auto &) -> ir::OperandOpt {
      report_error(n->loc, "must be constant");
      return std::nullopt;
    }
  );
}

ir::Operand IR::make_str(const std::string &str)
{
  // TODO: String interning here (-O1)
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

        auto append = [&]<typename T>(const T &o){ append_str(o.to_string()); };

        match(op,
          [&](const None   &v) {},
          [&](const Load   &v) { append(v.dst); append(v.src); },
          [&](const Store  &v) { append(v.dst); append(v.src); },
          [&](const Ret    &v) { append(v.value); },
          [&](const AddrOf &v) { append(v.dst); append(v.value); },
          [&](const Jmp    &v) { append(v.block); },
          [&](const Br     &v) { append(v.cond); append(v.then_b); append(v.else_b); },
          [&](const Call   &v) {
            append(v.callee); append(v.retval);
            for (auto &a : v.args) append(a);
          },
          [&](const Binary &v) {
            append_str(ir::to_string(v.type));
            append(v.dst); append(v.lhs); append(v.rhs);
          },
          [&](const Unary  &v) {
            append_str(ir::to_string(v.type));
            append(v.dst); append(v.value);
          }
        );

        result += ")\n";
      }
      i++;
    }
    result += "\n";
  }

  result += "\nstrings:\n";
  for (size_t i = 0; auto &str : strings) {
    indent();
    format_append(result, "{}: '{}'\n", i, str);
    i++;
  }

  return result;
}
