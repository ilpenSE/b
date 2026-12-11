#include "codegen.hpp"

void Codegen::emit_instr(const Function &fn, const Instr &instr)
{
  switch (instr.op) {
#define X(Enum) case Op::Enum: gen_##Enum(fn, instr); break;
    OPS
#undef X
  }
}

std::string Codegen::generate()
{
  m_dialect->header();

  m_dialect->section(Section::Code);
  for (const auto &[name, fn] : m_ir.functions) {
    m_dialect->global(name);
    m_dialect->label(name);

    gen_func_prolog(name);
    for (const auto &b : fn.blocks) {
      m_dialect->label(b.label);
      for (const auto &instr : b.instrs) {
        indent();
        emit_instr(fn, instr);
      }
    }
    gen_func_epilog(name);
  }

  m_dialect->section(Section::Rodata);
  for (size_t i = 0; const auto &str : m_ir.strings) {
    m_dialect->label(std::format("str{}", i));
    // m_dialect->data_bytes();
    i++;
  }

  m_dialect->footer();
  return std::move(m_asm);
}
