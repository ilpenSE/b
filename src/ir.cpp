#include "ir.hpp"

void IR::generate_func(const FunDef &func)
{
  todo();
}

void IR::generate_global(const VarDef &var)
{
  todo();
}

std::string IR::generate(Program program)
{
  for (const auto &var : program.globals) {
    generate_global(var);
  }

  for (const auto &fun : program.functions) {
    generate_func(fun);
  }

  return m_ir;
}
