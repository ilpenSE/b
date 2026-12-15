#pragma once

#include "codegen.hpp"

namespace x86_64 {

class Codegen final : public ::Codegen {
private:
  const ABI *m_abi;
  std::vector<Operand> m_regmap; // maps IR register idx -> Reg/Mem
  StackFrame sf{};

  Operand operand_ir2asm(const ir::Operand &o);
  void load_to_reg(const Reg &reg, const ir::Operand &o);
  void mov(const Operand &dst, const Operand &src);

public:
  Codegen(const ir::Module &mod, const ir::Scope &scope, const Target &t,
                std::unique_ptr<as::Dialect> dialect)
  : ::Codegen(mod, scope, t, std::move(dialect)), m_abi(to_abi(t.os)) {}

  void gen_func_prolog(const ir::Function &fn) override;
  void gen_func_epilog() override;
  void emit_op(const ir::Function &fn, const ir::Op &op) override;
};

} // namespace x86_64
