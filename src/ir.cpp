#include "ir.hpp"

Module IR::generate(Program program)
{
  for (Node *var : program.globals)   declare_global(var);
  for (Node *func : program.functions) define_function(func);

  return std::move(m_module);
}

void IR::define_function(Node *func)
{
  auto fn = std::get<FunDef>(*func);

  Function fctx;
  fctx.scope = new Scope;
  fctx.scope->parent = &m_global;

  for (size_t i = 0; i < fn.params.size(); i++) {
    Node *nparam = fn.params[i];
    auto name = std::get<Name>(*nparam).name;
    fctx.scope->symbols[name] = {.type=SymbolType::Param, .loc=nparam->loc, .slot=(int)i};
  }
  fctx.nparams = fn.params.size();

  auto block = std::get<Block>(*fn.body);
  fctx.blocks.push_back({}); // root block
  fctx.current_block = &fctx.blocks[0];

  for (Node *stmt : block.stmts) {
    if (is_expr(stmt)) {
      expr_operand(fctx, stmt);
      continue;
    }

    std::visit(overloaded{
      [&](const ExtrnDecl &ed){
        fctx.scope->add_extrn(ed);
      },
      [&](const AutoDecl &ad){
        fctx.scope->add_auto(ad, fctx.nslots, [this](Location loc, std::string_view name){
          report_error(loc, "redefition of automatic variable '{}'", name);
        });
      },
      [&](const Null &){},
      [&](auto){
        eprintln("add statement '{}' in function scope", to_string(stmt));
        todo();
      },
    }, *stmt);
  }

  m_module.functions[fn.name] = fctx;
}

void IR::declare_global(Node *var)
{
  auto vd = std::get<VarDef>(*var);

  if (m_module.globals.contains(vd.name)) {
    report_error(var->loc, "redefinition of '{}'", vd.name);
    return;
  }

  GlobalData data;
  data.is_vector = vd.is_vector;

  for (Node *n : vd.values)
    data.inits.push_back(const_operand(&m_global, n));

  if (!vd.is_vector) { // x
    data.words = std::max<int>(1, vd.values.size());
  } else if (vd.size) { // x[NUMBER]
    data.words = *vd.size + 1; // Original B: v[n] means v has n + 1 words
    if (vd.values.size() > data.words) {
      report_error(var->loc, "too many initializers ({}) for vector with explicit size: {}", vd.values.size(), data.words);
    }
  } else { // x[]
    data.words = vd.values.size();
  }

  m_module.globals[vd.name] = data;
}

Operand IR::lvalue_operand(Function &fn, Node *n)
{
  Operand ret = make_imm(0);
  std::visit(overloaded{
    [&](Name id){
      Symbol *s = fn.scope->lookup(id.name);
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
        Symbol *g = m_global.lookup(id.name);
        if (g && g->type == SymbolType::Global) {
          ret = {.type=OperandType::Global, .name=id.name};
        } else ret = {.type=OperandType::Label, .name=id.name};
      } break;
      case SymbolType::Function: {
        report_error(n->loc, "cannot take lvalue of function: '{}'", id.name);
      } break;
      }
    },
    [&](Deref d){
      ret = expr_operand(fn, d.operand);
    },
    [&](auto){
      report_error(n->loc, "lvalue required");
    },
  }, *n);

  return ret;
}

Operand IR::expr_operand(Function &fn, Node *n)
{
  Operand r;
  std::visit(overloaded{
    [&](const FunCall &fc){
      std::vector<Operand> args;
      for (Node *n : fc.args) {
        args.push_back(expr_operand(fn, n));
      }

      if (!std::holds_alternative<Name>(*fc.callee)) {
        report_error(fc.callee->loc, "only functions call be called");
        return;
      }
      Operand callee = {.type=OperandType::Label, .name=std::get<Name>(*fc.callee).name};

      r = emit_func(fn, callee, std::move(args));
    },
    [&](const Unary &u){
      auto operand = expr_operand(fn, u.operand);
      r = emit_unary(fn, unary_op_of(u.op), operand);
    },
    [&](const BinOp &bo){
      auto lhs = expr_operand(fn, bo.lhs);
      auto rhs = expr_operand(fn, bo.rhs);

      r = emit_binop(fn, bo.op, lhs, rhs);
    },
    [&](const Assign &as){
      auto lhs = lvalue_operand(fn, as.target);

      Operand val;
      if (as.op == TokenType::Eq) {
        val = expr_operand(fn, as.value);
      } else {
        auto old = emit_load(fn, lhs);
        Operand rhs = expr_operand(fn, as.value);
        val = emit_binop(fn, as.op, old, rhs);
      }

      emit(fn, {.op=Op::Store, .a=lhs, .b=val});
      r = val;
    },
    [&](Deref d){
      r = emit_load(fn, expr_operand(fn, d.operand));
    },
    [&](AddrOf ao){
      Operand loc = lvalue_operand(fn, ao.operand);
      if (loc.type == OperandType::Slot || loc.type == OperandType::Global) {
        r = emit_addrof(fn, loc);
      } else r = loc;
    },
    [&](Name ident){
      auto name = ident.name;

      Symbol *s = fn.scope->lookup(name);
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

Operand IR::const_operand(Scope *scope, Node *n)
{
  if (auto *num = std::get_if<Number>(n)) return make_imm(num->value);
  if (auto *ch = std::get_if<Char>(n)) return make_imm(ch->value);
  if (auto *str = std::get_if<String>(n)) return make_str(str->value);
  if (auto *ident = std::get_if<Name>(n)) {
    Symbol *s = scope->lookup(ident->name);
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
  fn.current_block->instrs.push_back(instr);
}

Operand IR::emit_binop(Function &fn, TokenType op, const Operand &lhs, const Operand &rhs)
{
  Operand dst = new_reg(fn);
  emit(fn, {.op=binop_of(op), .a=lhs, .b=rhs});
  return dst;
}

Operand IR::emit_unary(Function &fn, Op op, const Operand &s)
{
  Operand dst = new_reg(fn);
  emit(fn, {.op=op, .dst=dst, .a=s});
  return dst;
}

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
