#include "x86_64.hpp"

namespace x86_64 {
void Codegen::emit_op(const ir::Function &fn, const ir::Op &op)
{
  (void)fn;
  match(op,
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
          if (!holds_one_of<ir::operand::Lbl>(v.callee)) return;

          for (size_t i = 0; const auto &a : v.args) {
            Reg reg;
            if (i > m_abi->int_args.size()) todo("allocate args on stack");
            else reg = m_abi->int_args[i];
            load_to_reg(reg, a);
            i++;
          }
          line("call {}", std::get<ir::operand::Lbl>(v.callee).name);
        },
        [&](const ir::Binary &v) {},
        [&](const ir::Unary  &v) {}
       );
}

Operand Codegen::operand_ir2asm(const ir::Operand &o)
{
  return match<Operand>
    (o,
     [&](ir::operand::Imm v){ return Imm{v.imm}; },
     [&](ir::operand::Str v){ return StrSym{.idx=v.idx, .off=0}; },
     [&](ir::operand::Glb v){ return todo("convert Glb to asm operand"); },
     [&](ir::operand::Slt v){ return todo("convert Slt to asm operand"); },
     [&](ir::operand::Lbl v){ return todo("convert Lbl to asm operand"); },
     [&](ir::operand::Reg v){ return todo("convert Reg to asm operand"); },
     [&](ir::operand::Blk v){ return todo("convert Blk to asm operand"); },
     [&](const auto &){ return Operand{}; }
    );
}

void Codegen::load_to_reg(const Reg &reg, const ir::Operand &o)
{
  if (holds_one_of<ir::operand::Blk>(o)) return;

  auto op = match<std::string_view>(o,
                                    [&](one_of<ir::operand::Reg, ir::operand::Imm> auto) { return "mov"; },
                                    [&](ir::operand::Str) { return "lea"; },
                                    [&](ir::operand::Glb) { return todo("load Glb to register"); },
                                    [&](ir::operand::Slt) { return todo("load Slt to register"); },
                                    [&](ir::operand::Lbl) { return todo("load Lbl to register"); },
                                    [&](ir::operand::Blk) { return unreachable(); }
                                   );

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
