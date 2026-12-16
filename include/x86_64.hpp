#pragma once

#include "codegen.hpp"

namespace x86_64 {

using RegOrMem = Operand;

class Codegen final : public ::Codegen {
private:
  const ABI *m_abi;
  std::vector<Operand> m_regmap; // maps IR register idx -> Reg/Mem
  StackFrame sf{};

  // They use scratch if needed
  void mov(const Operand &dst, const Operand &src);
  void lea(const Operand &dst, const Operand &src);

  Operand operand_ir2asm(const ir::Operand &o);
  void load(const Operand &dst, const Operand &src);
  void load_to_reg(const Reg &reg, const Operand &value);
  void load_to_mem(const Mem &mem, const Operand &value);

  RegOrMem map_reg(const ir::operand::Reg &r) const {
    return match<RegOrMem>(m_regmap[r.idx],
      [&](const Reg &v){ return v; },
      [&](const Mem &v){ return v; },
      [&](const auto&) { return unreachable(); }
         );
  }

public:
  Codegen(const ir::Module &mod, const ir::Scope &scope, const Target &t,
                std::unique_ptr<as::Dialect> dialect)
  : ::Codegen(mod, scope, t, std::move(dialect)), m_abi(to_abi(t.os)) {}

  void gen_func_prolog(const ir::Function &fn) override;
  void gen_func_epilog() override;
  void emit_op(const ir::Function &fn, as::Label label, const ir::Op &op) override;
};

} // namespace x86_64
