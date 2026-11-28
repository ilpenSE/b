#pragma once

#include <string>
#include "parser.hpp"

class IR {
  std::string m_ir{};

  void generate_func(const FunDef &func);
  void generate_global(const VarDef &var);
  // TODO: generate while auto and other statements...
public:
  IR() {}

  std::string generate(Program program);
};
