#include "x86_64.hpp"

namespace x86_64 {

void Codegen::emit_op(const ir::Function &fn, const ir::Op &op)
{
  (void)fn;
  match(op,
        [&](const ir::None   &v) {},
        [&](const ir::Load   &v) {
          mov(operand_ir2asm(v.dst), operand_ir2asm(v.src));
        },
        [&](const ir::Store  &v) {
          mov(operand_ir2asm(v.dst), operand_ir2asm(v.src));
        },
        [&](const ir::Ret    &v) {
          load_to_reg(m_abi->ret, v.value);
        },
        [&](const ir::AddrOf &v) { todo("AddrOf"); },
        [&](const ir::Jmp    &v) { todo("Jmp"); },
        [&](const ir::Br     &v) { todo("Br"); },
        [&](const ir::Call   &v) {
          if (!holds_one_of<ir::operand::Lbl>(v.callee)) return;

          auto nregs = m_abi->int_args.size();
          for (size_t i = nregs; i < v.args.size(); i++) {
            mov(Mem{.base=rsp, .disp=int32_t(m_abi->shadow_space + 8 * (i - nregs))}, operand_ir2asm(v.args[i]));
          }

          for (size_t i = 0; i < std::min(nregs, v.args.size()); i++) {
            load_to_reg(m_abi->int_args[i], v.args[i]);
          }

          line("call {}", std::get<ir::operand::Lbl>(v.callee).name);
          // TODO: Make this more efficient by modifying register allocator
          mov(operand_ir2asm(v.retval), m_abi->ret);
        },
        [&](const ir::Binary &v) { todo("Binary"); },
        [&](const ir::Unary  &v) { todo("Unary"); }
       );
}

void Codegen::mov(const Operand &dst, const Operand &src)
{
  if (holds_one_of<Mem>(dst) && holds_one_of<Mem>(src)) { // TODO: Case for big imms
    m_dialect->mov(m_abi->scratch, src);
    m_dialect->mov(dst, m_abi->scratch);
  } else {
    m_dialect->mov(dst, src);
  }
}

Operand Codegen::operand_ir2asm(const ir::Operand &o)
{
  return match<Operand>
    (o,
     [&](ir::operand::Imm v){ return Imm{v.imm}; },
     [&](ir::operand::Str v){ return StrSym{v.idx}; },
     [&](ir::operand::Glb v){ return GlbSym{v.name}; },
     [&](ir::operand::Slt v){ return Mem{.base=rbp, .disp=-int32_t(sf.slot_offset(v.idx))}; },
     [&](ir::operand::Lbl v){ return todo("convert Lbl to asm operand"); },
     [&](ir::operand::Reg v){ return m_regmap[v.idx]; },
     [&](ir::operand::Blk v){ return todo("convert Blk to asm operand"); },
     [&](const auto &){ return Operand{}; }
    );
}

void Codegen::load_to_reg(const Reg &reg, const ir::Operand &o)
{
  if (holds_one_of<ir::operand::Blk>(o)) return;
  auto operand = operand_ir2asm(o);

  match(o,
    [&](ir::operand::Reg v){ m_dialect->mov(reg, operand); },
    [&](ir::operand::Imm v){ m_dialect->mov(reg, operand); },
    [&](ir::operand::Str v){ line("lea {}, {}", reg, operand); },
    [&](one_of<ir::operand::Blk, ir::operand::Glb, ir::operand::Slt, ir::operand::Lbl> auto) {
      unreachable();
    }
  );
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
    m_dialect->mov(Mem{.base=rbp, .disp=-int32_t(sf.slot_offset(i))}, m_abi->int_args[i]);
}

void Codegen::gen_func_epilog()
{
  if (!sf.saved_regs.empty()) {
    // Free the stack frame (locals + reg params + spills)
    size_t frame_size = sf.frame_size();
    if (frame_size) line("lea rsp, [rbp-{}]", 8 * sf.saved_regs.size());

    // Restore callee-saved registers in reverse order which we pushed
    for (auto it = sf.saved_regs.rbegin(); it != sf.saved_regs.rend(); ++it) {
      line("pop {}", *it);
    }
  }

  line("leave");
  line("ret");
}

} // namespace x86_64
