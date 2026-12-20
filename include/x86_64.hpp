#pragma once

#include "codegen.hpp"

namespace x86_64 {

using RegOrMem = Operand;

class Codegen final : public ::Codegen {
private:
  const ABI *m_abi;
  std::vector<Operand> m_regmap; // maps IR register idx -> Reg/Mem
  StackFrame sf{};
  std::vector<codegen::Interval> m_iv;

  bool is_unused(ir::operand::Reg r) const
  { return m_iv[r.idx].last == m_iv[r.idx].def; }

  // They use scratch if needed
  void mov(const Operand &dst, const Operand &src)
  { scratch(m_abi->scratch, Instr::Mov, dst, src); }

  void lea(const Operand &dst, const Operand &src);

  // TODO: Factor out this scratch trick in these arithmetic operations
  void imul(const ir::Binary &b);

  // idiv_res = rax => result, rdx => mod
  void idiv(const Reg &idiv_res, const ir::Binary &b);

  // @Precondition: op should be Shl or Shr
  void bitsh(ir::BinOp op, const ir::Binary &b);

  // @Precondition: op should be Eq, NotEq, Gt, Ge, Lt, Le
  void cmp(ir::BinOp op, const ir::Binary &b);

  // @Precondition: op should be one of them: add, sub, and, or
  void arith(ir::BinOp op, const ir::Binary &b);

  // Uses scratch register then emits instruction if dst == mem AND (src == mem OR src big immediate (cannot fit 32 bits))
  // If this doesn't satisfied, emits instruction normally.
  // Returns true if scratch is used.
  bool scratch(const Reg &sc_reg, Instr instr, const Operand &dst, const Operand &src);
  bool arith_scratch(Instr instr, const Operand &dst, const Operand &src)
  { return scratch(m_abi->scratch2, instr, dst, src); }

  Operand make_operand(const ir::Place &p)
  {
    if (auto it = std::get_if<ir::operand::Ptr>(&p); it) {
      RegOrMem loc = map_reg(it->reg);
      if (auto r = std::get_if<Reg>(&loc)) return Mem{.base=*r};

      emit(Instr::Mov, m_abi->scratch2, loc);
      return Mem{.base=m_abi->scratch2};
    }
    return make_operand(p.to_operand());
  }

  Operand make_operand(const ir::Operand &o)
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

  void load(const Operand &dst, const Operand &src);
  void load_to_reg(const Reg &reg, const Operand &value);
  void load_to_mem(const Mem &mem, const Operand &value);

  RegOrMem map_reg(const ir::operand::Reg &r) const
  { return m_regmap[r.idx]; } // @Postcondition: Return variant either holds Reg or Mem nothing else

public:
  Codegen(const CompilerConfig &cfg, const ir::Module &mod, const ir::Scope &scope,
          const Target &t, std::unique_ptr<as::Dialect> dialect)
  : ::Codegen(cfg, mod, scope, t, std::move(dialect)), m_abi(to_abi(t.os)) {}

  void gen_func_prolog(const ir::Function &fn) override;
  void gen_func_epilog() override;
  void emit_op(const ir::Function &fn, as::Label label, const ir::Op &op) override;
};

} // namespace x86_64
