#pragma once

#include "codegen.hpp"

class X86_64Codegen final : public Codegen {
public:
  X86_64Codegen(const ir::Module &mod, const ir::Scope &scope, const Target &t,
                std::unique_ptr<AsmDialect> dialect)
  : Codegen(mod, scope, t, std::move(dialect)) {}

  void gen_func_prolog(std::string_view name) override;
  void gen_func_epilog(std::string_view name) override;
  void emit_op(const ir::Function &fn, const ir::Op &op) override;
};
