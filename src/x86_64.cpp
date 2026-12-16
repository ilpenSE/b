#include "x86_64.hpp"

namespace x86_64 {

void Codegen::emit_op(const ir::Function &fn, as::Label label, const ir::Op &op)
{
  (void)fn; (void)label;
  match(op,
        [&](const ir::None   &v) {},
        [&](const ir::Load   &v) {
          auto src = operand_ir2asm(v.src);
          load(map_reg(v.dst), src);
        },
        [&](const ir::Store  &v) {
          load(operand_ir2asm(v.dst), operand_ir2asm(v.src));
        },
        [&](const ir::Ret    &v) {
          load_to_reg(m_abi->ret, operand_ir2asm(v.value));
          m_dialect->instr(Instr::jmp, codegen::epilog_lbl);
        },
        [&](const ir::AddrOf &v) { todo("AddrOf"); },
        [&](const ir::Jmp    &v) { todo("Jmp"); },
        [&](const ir::Br     &v) { todo("Br"); },
        [&](const ir::Call   &v) {
          auto nregs = m_abi->int_args.size();
          for (size_t i = nregs; i < v.args.size(); i++) {
            load_to_mem({.base=rsp, .disp=int32_t(m_abi->shadow_space + 8 * (i - nregs))}, operand_ir2asm(v.args[i]));
          }

          for (size_t i = 0; i < std::min(nregs, v.args.size()); i++) {
            load_to_reg(m_abi->int_args[i], operand_ir2asm(v.args[i]));
          }

          m_dialect->instr(Instr::call, v.callee.name);
          // TODO: Make this more efficient by modifying register allocator
          load(map_reg(v.retval), m_abi->ret);
        },
        [&](const ir::Binary &v) { todo("Binary"); },
        [&](const ir::Unary  &v) { todo("Unary"); }
       );
}

Operand Codegen::operand_ir2asm(const ir::Operand &o)
{
  return match<Operand>
    (o,
     [&](ir::operand::Imm v) -> Operand { return as::Imm{v.imm}; },
     [&](ir::operand::Str v) -> Operand { return as::StrAddr{v.idx}; },
     [&](ir::operand::Glb v) -> Operand { if (v.is_vector) return as::GlbAddr{v.name}; else return as::GlbSym{v.name}; },
     [&](ir::operand::Slt v) -> Operand { return Mem{.base=rbp, .disp=sf.slot_offset(v.idx)}; },
     [&](ir::operand::Lbl v) -> Operand { return as::External{v.name}; },
     [&](ir::operand::Reg v) -> Operand { return map_reg(v); },
     [&](ir::operand::Blk v) -> Operand { return todo("convert Blk to asm operand"); }, // .Lname_idx
     [&](auto &)             -> Operand { return {}; }
    );
}

void Codegen::load(const Operand &dst, const Operand &src)
{
  match(dst,
       [&](Reg r)        { load_to_reg(r, src); },
       [&](Mem m)        { load_to_mem(m, src); },
       [&](as::External) { mov(dst, src); },
       [&](as::Imm)      { todo("load to imm"); },
       [&](as::GlbSym)   { lea(dst, src); },
       [&](one_of<as::GlbAddr, as::StrAddr>auto const& a) { mov(a, src); },
       // you still have to write this even though you cover all of the cases because this is C++ and error messages doesn't help you as usual
       [&](auto&){ unreachable(); }
       );
}

void Codegen::mov(const Operand &dst, const Operand &src)
{
  if (dst.is_mem() && src.is_mem()) {
    m_dialect->instr(Instr::mov, m_abi->scratch, src);
    m_dialect->instr(Instr::mov, dst, m_abi->scratch);
  } else m_dialect->instr(Instr::mov, dst, src);
}

void Codegen::lea(const Operand &dst, const Operand &src)
{
  if (dst.is_mem()) {
    m_dialect->instr(Instr::lea, m_abi->scratch, src);
    m_dialect->instr(Instr::mov, dst, m_abi->scratch);
  } else m_dialect->instr(Instr::lea, dst, src);
}

void Codegen::load_to_mem(const Mem &mem, const Operand &src)
{
  match(src,
        [&](Reg) { m_dialect->instr(Instr::mov, mem, src); },
        [&](one_of<Mem, as::GlbSym, as::StrSym>auto const&) {
          mov(mem, src);
        },
        [&](one_of<as::GlbAddr, as::StrAddr>auto const& a){
          lea(mem, a);
        },
        [&](auto&){}
       );
}

void Codegen::load_to_reg(const Reg &reg, const Operand &src)
{
  match(src,
    [&](one_of<as::Imm, Reg> auto &)                   { m_dialect->instr(Instr::mov, reg, src); },
    [&](one_of<as::StrAddr, as::GlbAddr>auto const &)  { m_dialect->instr(Instr::lea, reg, src); },
    [&](one_of<as::StrSym, as::GlbSym>auto const&)     { m_dialect->instr(Instr::mov, reg, src); },
    [&](const Mem &m)                                  { m_dialect->instr(Instr::mov, reg, src); },
    [&](auto &)                                        { todo(); }
  );
}

void Codegen::gen_func_prolog(const ir::Function &fn)
{
  sf.alignment = m_abi->alignment;
  sf.regparams_count = std::min<size_t>(fn.nparams, m_abi->int_args.size());
  sf.stack_params_count = fn.nparams - sf.regparams_count;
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

  m_dialect->instr(Instr::push, rbp);
  m_dialect->instr(Instr::mov, rbp, rsp);

  // Save callee-saved registers
  for (const Reg r : sf.saved_regs) {
    m_dialect->instr(Instr::push, r);
  }

  size_t frame_size = sf.frame_size();
  if (frame_size) m_dialect->instr(Instr::sub, rsp, as::Imm{(int64_t)frame_size});

  for (size_t i = 0; i < sf.regparams_count; i++)
    m_dialect->instr(Instr::mov, Mem{.base=rbp, .disp=sf.slot_offset(i)}, m_abi->int_args[i]);
}

void Codegen::gen_func_epilog()
{
  if (!sf.saved_regs.empty()) {
    // Free the stack frame (locals + reg params + spills)
    size_t frame_size = sf.frame_size();
    if (frame_size) m_dialect->instr(Instr::lea, rsp, Mem{.base=rbp, .disp=-8 * int(sf.saved_regs.size())});

    // Restore callee-saved registers in reverse order which we pushed
    for (auto it = sf.saved_regs.rbegin(); it != sf.saved_regs.rend(); ++it) {
      m_dialect->instr(Instr::pop, *it);
    }
  }

  m_dialect->instr(Instr::leave);
  m_dialect->instr(Instr::ret);
}

} // namespace x86_64
