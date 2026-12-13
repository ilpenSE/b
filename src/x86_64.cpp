#include "x86_64.hpp"

namespace x86_64 {
void Codegen::emit_op(const ir::Function &fn, const ir::Op &op)
{
  (void)fn;
  std::visit(overloaded{
    [&](const ir::None   &v) {},
    [&](const ir::Load   &v) {},
    [&](const ir::Store  &v) {},
    [&](const ir::Ret    &v) {
      load_to_reg(m_abi->ret, v.value);
    },
    [&](const ir::AddrOf &v) {},
    [&](const ir::Jmp    &v) {},
    [&](const ir::Br     &v) {},
    [&](const ir::Call   &v) {
      for (size_t i = 0; const auto &a : v.args) {
        Reg reg;
        if (i > m_abi->int_args.size()) todo("allocate args on stack");
        else reg = m_abi->int_args[i];
        load_to_reg(reg, a);
        i++;
      }
      line("call {}", v.callee.name);
    },
    [&](const ir::Binary &v) {},
    [&](const ir::Unary  &v) {},
  }, op);
}

Operand Codegen::operand_ir2asm(const ir::Operand &o)
{
  switch (o.type) {
  case ir::OperandType::Imm:    return Imm{o.imm};
  case ir::OperandType::Str:    return StrSym{.idx=o.idx, .off=0};
  case ir::OperandType::Global: todo("convert ir::Global to asm operand, eff: name");
  case ir::OperandType::Slot:   todo("convert ir::Slot to asm operand, eff: idx");
  case ir::OperandType::Label:  todo("convert ir::Label to asm operand, eff: name");
  case ir::OperandType::Reg:    todo("convert ir::Reg to asm operand, eff: idx");
  case ir::OperandType::Block:  break;
  }
  return {};
}

void Codegen::load_to_reg(const Reg &reg, const ir::Operand &o)
{
  std::string_view op;

  switch (o.type) {
  case ir::OperandType::Imm:
  case ir::OperandType::Reg:
    op = "mov"; break;
  case ir::OperandType::Str: op = "lea"; break;
  case ir::OperandType::Global: todo("load global to register, eff: name");
  case ir::OperandType::Slot:   todo("load slot to register, eff: idx");
  case ir::OperandType::Label:  todo("load label to register, eff: name");
  case ir::OperandType::Block: break;
  }

  line("{} {}, {}", op, reg, operand_ir2asm(o));
}

void Codegen::gen_func_prolog(const ir::Function &fn)
{
  line("push rbp");
  line("mov rbp, rsp");
  auto nreg_params = std::min<size_t>(fn.nparams, m_abi->int_args.size());
  auto nstack_params = fn.nparams - nreg_params;
  auto nlocal = fn.nslots - nstack_params;

  size_t bytes = 0;
  if (m_abi->alignment == 16) {
    bytes = (nlocal * 8 + 15) & ~15; // round 16
  } else todo("stack alignment is not 16 bytes");
  if (bytes) line("sub rsp, {}", bytes);

  for (size_t i = 0; i < nreg_params; i++)
    line("mov qword [rbp - {}], {}", 8 * (i + 1), m_abi->int_args[i]);
}

void Codegen::gen_func_epilog()
{
  line("leave");
  line("ret");
}

} // namespace x86_64
