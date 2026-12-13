#include "codegen.hpp"

std::string Codegen::generate()
{
  m_dialect->header();

  // External symbols
  for (const auto &[_, fn] : m_ir.functions) {
    for (const auto &[name, sym] : fn.scope.symbols) {
      switch (sym.type) {
      case ir::SymbolType::Extrn: m_dialect->extrn(name); break;
      default: break;
      }
    }
  }

  m_dialect->section(as::Section::Code);
  for (const auto &[name, fn] : m_ir.functions) {
    m_dialect->global(name);
    m_dialect->label(name);

    gen_func_prolog(fn);
    for (size_t i = 0; const auto &b : fn.blocks) {
      if (i != 0) {
        m_asm += ".L";
        m_dialect->label(b.label);
      }
      for (const auto &op : b.ops) {
        emit_op(fn, op);
      }
      i++;
    }
    gen_func_epilog();
  }

  m_dialect->section(as::Section::Rodata);
  for (size_t i = 0; const auto &str : m_ir.strings) {
    m_dialect->label(std::format("str{}", i));
    m_dialect->data_bytes(reinterpret_cast<const uint8_t *>(str.c_str()), str.size());
    i++;
  }

  m_dialect->footer();
  return std::move(m_asm);
}
