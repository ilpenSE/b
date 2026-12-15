#include "x86_64.hpp"

namespace x86_64 {
void Codegen::emit_op(const ir::Function &fn, const ir::Op &op)
{
  (void)fn;
  match(op,
        [&](const ir::None   &v) {},
        [&](const ir::Load   &v) {
          auto it = std::get_if<ir::operand::Reg>(&v.dst);
          if (!it) unreachable();
          Operand dst_operand = operand_ir2asm(*it);
          if (auto it = std::get_if<Reg>(&dst_operand); it) load_to_reg(*it, v.src);
          else if (auto it = std::get_if<Mem>(&dst_operand); it) todo("load to mem");
          else unreachable();
        },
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
            if (i >= m_abi->int_args.size()) todo("allocate args on stack");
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
     [&](ir::operand::Str v){ return StrSym{v.idx}; },
     [&](ir::operand::Glb v){ return GlbSym{v.name}; },
     [&](ir::operand::Slt v){ return todo("convert Slt to asm operand"); },
     [&](ir::operand::Lbl v){ return todo("convert Lbl to asm operand"); },
     [&](ir::operand::Reg v){ return m_regmap[v.idx]; },
     [&](ir::operand::Blk v){ return todo("convert Blk to asm operand"); },
     [&](const auto &){ return Operand{}; }
    );
}

void Codegen::load_to_reg(const Reg &reg, const ir::Operand &o)
{
  if (holds_one_of<ir::operand::Blk>(o)) return;

  auto op = match<std::string_view>(o,
                                   [&](one_of<ir::operand::Reg, ir::operand::Imm> auto) { return "mov"; },
                                   [&](ir::operand::Str){ return "lea"; },
                                   [&](ir::operand::Glb) { return "mov"; },
                                   [&](ir::operand::Slt) { return todo("load Slt to register"); },
                                   [&](ir::operand::Lbl) { return todo("load Lbl to register"); },
                                   [&](ir::operand::Blk) { return unreachable(); }
                                 );

  line("{} {}, {}", op, reg, operand_ir2asm(o));
}

void Codegen::gen_func_prolog(const ir::Function &fn)
{
  sf.alignment = m_abi->alignment;
  sf.params_count = std::min<size_t>(fn.nparams, m_abi->int_args.size());
  sf.stack_params_count = fn.nparams - sf.params_count;
  sf.locals_count = fn.nslots - sf.stack_params_count;
  sf.shadow_space = m_abi->shadow_space;

  m_regmap = allocate_regs<Operand, Reg, Mem>(fn, m_abi, sf, rbp);

  // Iterate through all ops and find every call that
  // allocates args on stack and we need how max they can be
  for (const auto &b : fn.blocks)
    for (const auto &op : b.ops) {
      if (!holds_one_of<ir::Call>(op)) continue;
      const auto &c = std::get<ir::Call>(op);
      sf.has_calls = true;
      if (c.args.size() > m_abi->int_args.size())
        sf.max_stack_args = std::max<size_t>(sf.max_stack_args, c.args.size() - m_abi->int_args.size());
    }

  // outgoing args is args on stack for caller to call function
  sf.outgoing_size = sf.has_calls ? sf.shadow_space + 8 * sf.max_stack_args : 0;

  line("push rbp");
  line("mov rbp, rsp");

  // Save callee-saved registers
  for (const Reg r : sf.saved_regs) {
    line("push {}", r);
  }

  size_t frame_size = sf.frame_size();
  if (frame_size) line("sub rsp, {}", frame_size);

  for (size_t i = 0; i < sf.params_count; i++)
    line("mov qword [rbp - {}], {}", sf.param_offset(i), m_abi->int_args[i]);
}

void Codegen::gen_func_epilog()
{
  // Free the stack frame (locals + reg params + spills)
  size_t frame_size = sf.frame_size();
  if (frame_size) line("add rsp, {}", frame_size);

  // Restore callee-saved registers in reverse order which we pushed
  for (auto it = sf.saved_regs.rbegin(); it != sf.saved_regs.rend(); ++it) {
    line("pop {}", *it);
  }

  line("leave");
  line("ret");
}

} // namespace x86_64
