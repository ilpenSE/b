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
    fctx.scope->symbols[name] = Symbol{.type=SymbolType::Param, .loc=nparam->loc, .slot=(int)i};
  }
  fctx.nparams = fn.params.size();

  auto block = std::get<Block>(*fn.body);
  for (Node *stmt : block.stmts) {
    if (auto *extrndecl = std::get_if<ExtrnDecl>(stmt)) {
      fctx.scope->add_extrn(*extrndecl, [](Location, std::string_view){});
    } else if (auto *autodecl = std::get_if<AutoDecl>(stmt)) {
      fctx.scope->add_auto(*autodecl, [this](Location loc, std::string_view name){
        report_error(loc, "redefition of automatic variable '{}'", name);
      });
    } else {
      todo();
    }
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
    data.inits.push_back(const_operand(n));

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

Operand IR::const_operand(Node *n)
{
  if (auto *num = std::get_if<Number>(n)) return make_imm(num->value);
  if (auto *ch = std::get_if<Char>(n)) return make_imm(ch->value);
  if (auto *str = std::get_if<String>(n)) return make_str(str->value);
  if (auto *ident = std::get_if<Name>(n)) {
    Symbol *s = m_global.lookup(ident->name);
    if (s) {
      return {.type=OperandType::Global, .name=ident->name};
    } else {
      report_error(n->loc, "undeclared identifier: '{}'", ident->name);
      return make_imm(0);
    }
  }
  report_error(n->loc, "global initializer must be constant");
  return make_imm(0);
}

Operand IR::make_str(const std::string &str)
{
  // TODO: String interning here
  m_module.strings.push_back(str);
  return {.type=OperandType::Str, .idx=(int)m_module.strings.size() - 1};
}
