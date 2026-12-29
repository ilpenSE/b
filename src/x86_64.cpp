#include "x86_64.hpp"
#include "ir.hpp"

namespace x86_64 {

void Codegen::emit_op(const ir::Function &fn, as::Label label, const ir::Op &op)
{
  (void)fn; (void)label;
  match(op,
        [&](const ir::None   &v) {},
        [&](const ir::Load   &v) {
          if (is_unused(v.dst)) return;
          load(map_reg(v.dst), make_operand(v.src));
        },
        [&](const ir::Store  &v) {
          auto dst = make_operand(v.dst);
          load(dst, make_operand(v.src));
        },
        [&](const ir::Ret    &v) {
          load_to_reg(m_abi->ret, make_operand(v.value));
          emit(Instr::Jmp, codegen::epilog_lbl);
        },
        [&](const ir::AddrOf &v) {
          lea(map_reg(v.dst), make_operand(v.value));
        },
        [&](const ir::Jmp    &v) {
          emit(Instr::Jmp, as::Label{.idx=(size_t)v.block.idx});
        },
        [&](const ir::Br     &v) {
          // cmp cond, 0
          // jnz then_b
          // jmp else_b
          auto c = make_operand(v.cond);
          bool sc = false;

          if (holds<as::Imm>(c)) { load_to_reg(m_abi->scratch2, c); sc = true; }

          emit(Instr::Cmp, sc ? m_abi->scratch2 : c, as::Imm{0});
          emit(Instr::Jnz, make_operand(v.then_b));
          emit(Instr::Jmp, make_operand(v.else_b));
        },
        [&](const ir::Call   &v) {
          auto nregs = m_abi->int_args.size();
          // Stack args
          for (size_t i = nregs; i < v.args.size(); i++) {
            load_to_mem({.base=rsp, .disp=int32_t(m_abi->shadow_space + 8 * (i - nregs))}, make_operand(v.args[i]));
          }

          // Int args
          for (size_t i = 0; i < std::min(nregs, v.args.size()); i++) {
            load_to_reg(m_abi->int_args[i], make_operand(v.args[i]));
          }

          // Zero al to state that we're not gonna use xmm registers
          // to pass args to variadic function
          // We don't know if it's variadic or not, so zero it anyway
          emit(Instr::Xor, Reg("eax"), Reg("eax"));
          emit(Instr::Call, v.callee.name);
          if (!is_unused(v.retval)) load(map_reg(v.retval), m_abi->ret);
        },
        [&](const ir::Binary &v) {
          if (is_unused(v.dst)) return;

          switch (v.type) {
          case ir::BinOp::Add: case ir::BinOp::Sub:
          case ir::BinOp::And: case ir::BinOp::Or:
            arith(v.type, v);
            break;
          case ir::BinOp::Mult: imul(v); break;
          case ir::BinOp::Div:  idiv("rax", v); break;
          case ir::BinOp::Mod:  idiv("rdx", v); break;
          case ir::BinOp::Shl: case ir::BinOp::Shr:
            bitsh(v.type, v);
            break;
          case ir::BinOp::Gt: case ir::BinOp::Ge:
          case ir::BinOp::Lt: case ir::BinOp::Le:
          case ir::BinOp::Eq: case ir::BinOp::NotEq:
            cmp(v.type, v);
            break;
          default: unreachable();
          }
        },
        [&](const ir::Unary &v) {
          if (is_unused(v.dst)) return;

          auto dst = map_reg(v.dst);
          load(dst, make_operand(v.value));

          switch (v.type) {
            case ir::UnaryOp::Neg: {
              emit(Instr::Neg, dst);
            } break;
          case ir::UnaryOp::Not: {
            bool sc = arith_scratch(Instr::Test, dst, dst);
            emit(Instr::Sete, Reg("al"));
            emit(Instr::Movzx, sc ? m_abi->scratch2 : dst, Reg("al"));
            if (sc) emit(Instr::Mov, dst, m_abi->scratch2);
          } break;
          default: break;
          }
        }
       );
}

void Codegen::load(const Operand &dst, const Operand &src)
{
  match(dst,
       [&](Reg r)        { load_to_reg(r, src); },
       [&](Mem m)        { load_to_mem(m, src); },
       [&](as::GlbSym)   { lea(dst, src); },
       [&](as::External) { mov(dst, src); },
       [&](one_of<as::GlbAddr, as::StrAddr>auto const& a) { mov(a, src); },
       [&](auto&){ unreachable(); }
       );
}

void Codegen::cmp(ir::BinOp op, const ir::Binary &b)
{
  Instr i;
  switch (op) {
  case ir::BinOp::Eq:    i = Instr::Sete;  break;
  case ir::BinOp::NotEq: i = Instr::Setne; break;
  case ir::BinOp::Ge:    i = Instr::Setge; break;
  case ir::BinOp::Gt:    i = Instr::Setg;  break;
  case ir::BinOp::Lt:    i = Instr::Setl;  break;
  case ir::BinOp::Le:    i = Instr::Setle; break;
  default: unreachable();
  }

  auto dst = map_reg(b.dst);
  load(dst, make_operand(b.lhs));
  auto rhs = make_operand(b.rhs);
  bool sc = arith_scratch(Instr::Cmp, dst, rhs);
  emit(i, Reg("al"));

  if (sc) {
    emit(Instr::Movzx, m_abi->scratch2, Reg("al"));
  } else {
    if (holds<Mem>(dst)) { sc = true; emit(Instr::Mov, m_abi->scratch2, dst); }
    emit(Instr::Movzx, sc ? m_abi->scratch2 : dst, Reg("al"));
  }
  if (sc) emit(Instr::Mov, dst, m_abi->scratch2);
}

bool Codegen::fuse_cmp_br(const ir::Op &a, const ir::Op &b)
{
  auto *br = std::get_if<ir::Br>(&b);
  if (!br) return false;
  auto *c = std::get_if<ir::operand::Reg>(&br->cond);
  if (!c) return false;

  if (auto *una = std::get_if<ir::Unary>(&a)) {
    if (una->type != ir::UnaryOp::Not || c->idx != una->dst.idx) return false;
    load(m_abi->scratch, make_operand(una->value));
    emit(Instr::Cmp, m_abi->scratch, as::Imm{0});
    emit(Instr::Je, make_operand(br->then_b));
    emit(Instr::Jmp, make_operand(br->else_b));
    return true;
  }

  auto *bin = std::get_if<ir::Binary>(&a);
  if (!bin || c->idx != bin->dst.idx) return false;

  Instr i;
  switch (bin->type) {
  case ir::BinOp::Eq:    i = Instr::Je;  break;
  case ir::BinOp::NotEq: i = Instr::Jne; break;
  case ir::BinOp::Lt:    i = Instr::Jl;  break;
  case ir::BinOp::Le:    i = Instr::Jle; break;
  case ir::BinOp::Gt:    i = Instr::Jg;  break;
  case ir::BinOp::Ge:    i = Instr::Jge; break;
  default: return false;
  }

  load(m_abi->scratch, make_operand(bin->lhs));
  arith_scratch(Instr::Cmp, m_abi->scratch, make_operand(bin->rhs));
  emit(i, make_operand(br->then_b));
  emit(Instr::Jmp, make_operand(br->else_b));
  return true;
}

// if rhs isn't constant, rhs >= 64 or rhs < 0
// behavior is undefined according to C11 6.5.7 and B specification
// But x86 masks the count
void Codegen::bitsh(ir::BinOp op, const ir::Binary &b)
{
  Instr i;
  if (op == ir::BinOp::Shl) i = Instr::Shl;
  else if (op == ir::BinOp::Shr) i = Instr::Shr;
  else unreachable();

  auto dst = map_reg(b.dst);
  load(dst, make_operand(b.lhs));
  auto rhs = make_operand(b.rhs);

  if (auto it = std::get_if<as::Imm>(&rhs); it) {
    if (it->value < 0 || it->value >= 64) {
      emit(Instr::Xor, dst, dst);
    } else emit(i, dst, *it);
  } else {
    // Others go through cl register
    load_to_reg("rcx", rhs);
    emit(i, dst, Reg("cl"));
  }
}

void Codegen::idiv(const Reg &idiv_res, const ir::Binary &b)
{
  load_to_reg(Reg("rax"), make_operand(b.lhs));
  emit(Instr::Cqo);
  auto rhs = make_operand(b.rhs);
  if (auto it = std::get_if<as::Imm>(&rhs); it) {
    load_to_reg(m_abi->scratch2, *it);
    emit(Instr::Idiv, m_abi->scratch2);
  } else emit(Instr::Idiv, rhs);
  load(map_reg(b.dst), idiv_res);
}

void Codegen::imul(const ir::Binary &b)
{
  auto dst = map_reg(b.dst);
  auto lhs = make_operand(b.lhs);

  // imul's destination operand HAVE TO be register for some reason
  Reg eff_reg;
  if (auto r = std::get_if<Reg>(&dst); r) eff_reg = *r;
  else eff_reg = m_abi->scratch2;

  load(eff_reg, lhs);
  emit(Instr::Imul, eff_reg, make_operand(b.rhs));
  load(dst, eff_reg);
}

void Codegen::arith(ir::BinOp op, const ir::Binary &b)
{
  Instr i;
  switch (op) {
  case ir::BinOp::Add:  i = Instr::Add; break;
  case ir::BinOp::Sub:  i = Instr::Sub; break;
  case ir::BinOp::And:  i = Instr::And; break;
  case ir::BinOp::Or:   i = Instr::Or; break;
  default: unreachable();
  }

  auto dst = map_reg(b.dst);
  auto rhs = make_operand(b.rhs);
  load(dst, make_operand(b.lhs));

  arith_scratch(i, dst, rhs);
}

bool Codegen::scratch(const Reg &sc_reg, Instr instr, const Operand &dst, const Operand &src)
{
  int64_t imm = 0;
  if (auto it = std::get_if<as::Imm>(&src); it) {
    imm = it->value;
  }

  bool use_sc = dst.is_mem();
  use_sc &= src.is_mem() || !fits_i32(imm);

  if (use_sc) {
    emit(Instr::Mov, sc_reg, src);
    emit(instr, dst, sc_reg);
  } else emit(instr, dst, src);

  return use_sc;
}

void Codegen::lea(const Operand &dst, const Operand &src)
{
  if (dst.is_mem()) {
    emit(Instr::Lea, m_abi->scratch, src);
    emit(Instr::Mov, dst, m_abi->scratch);
  } else emit(Instr::Lea, dst, src);
}

void Codegen::load_to_mem(const Mem &mem, const Operand &src)
{
  match(src,
        [&](Reg)                                            { emit(Instr::Mov, mem, src); },
        [&](one_of<Mem, as::GlbSym, as::StrSym>auto const&) { mov(mem, src); },
        [&](one_of<as::GlbAddr, as::StrAddr>auto const& a)  { lea(mem, a); },
        [&](as::Imm i)                                      { mov(mem, src); },
        [&](auto&)                                          { unreachable(); }
       );
}

void Codegen::load_to_reg(const Reg &reg, const Operand &src)
{
  match(src,
    [&](as::Imm imm)                                   { emit(Instr::Mov, reg, imm); },
    [&](Reg r)                                         { if (reg != r) emit(Instr::Mov, reg, r); },
    [&](one_of<as::StrAddr, as::GlbAddr>auto const &)  { emit(Instr::Lea, reg, src); },
    [&](one_of<as::StrSym, as::GlbSym>auto const&)     { emit(Instr::Mov, reg, src); },
    [&](const Mem &m)                                  { emit(Instr::Mov, reg, src); },
    [&](auto &)                                        { unreachable(); }
  );
}

void Codegen::gen_func_prolog(const ir::Function &fn)
{
  sf.alignment = m_abi->alignment;
  sf.regparams_count = std::min<size_t>(fn.nparams, m_abi->int_args.size());
  sf.stack_params_count = fn.nparams - sf.regparams_count;
  sf.locals_count = fn.nslots - sf.stack_params_count;
  sf.shadow_space = m_abi->shadow_space;

  m_iv = compute_intervals(fn);
  m_regmap = allocate_regs<Operand, Reg, Mem>(fn, m_abi, sf, rbp, m_iv, m_cfg.register_alloc);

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

  // TODO: Omit rbp (frame pointer) in -O2
  emit(Instr::Push, rbp);
  emit(Instr::Mov, rbp, rsp);

  // Save callee-saved registers
  for (const Reg r : sf.saved_regs) {
    emit(Instr::Push, r);
  }

  size_t frame_size = sf.frame_size();
  if (frame_size) emit(Instr::Sub, rsp, as::Imm{(int64_t)frame_size});

  for (size_t i = 0; i < sf.regparams_count; i++)
    emit(Instr::Mov, Mem{.base=rbp, .disp=sf.slot_offset(i)}, m_abi->int_args[i]);
}

void Codegen::gen_func_epilog()
{
  if (!sf.saved_regs.empty()) {
    // Free the stack frame (locals + reg params + spills)
    size_t frame_size = sf.frame_size();
    if (frame_size) emit(Instr::Lea, rsp, Mem{.base=rbp, .disp=-8 * int(sf.saved_regs.size())});

    // Restore callee-saved registers in reverse order which we pushed
    for (auto it = sf.saved_regs.rbegin(); it != sf.saved_regs.rend(); ++it) {
      emit(Instr::Pop, *it);
    }

    // TODO: Omit leave and pop rbp if -fomit-frame-pointer is set (-O2)
    emit(Instr::Pop, rbp);
  } else emit(Instr::Leave);

  emit(Instr::Ret);
}

} // namespace x86_64
