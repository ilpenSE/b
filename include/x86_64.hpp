#pragma once

#include "codegen.hpp"

class X86_64Codegen final : public Codegen {
public:
  X86_64Codegen(const Module &mod, const Scope &scope, const Target &t,
                std::unique_ptr<AsmDialect> dialect)
  : Codegen(mod, scope, t, std::move(dialect)) {}

  virtual void gen_func_prolog(std::string_view name) override;
  virtual void gen_func_epilog(std::string_view name) override;

#define X(Enum) virtual void gen_##Enum(const Function &fn, const Instr &instr) override;
OPS
#undef X
};
