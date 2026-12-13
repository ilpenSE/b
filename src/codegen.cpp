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

  std::unordered_map<std::string_view, ir::GlobalData> zero_globals;

  m_dialect->section(as::Section::Data);
  for (const auto &[name, gd] : m_ir.globals) {
    if (gd.inits.size() == 0) {
      zero_globals[name] = std::move(gd);
      continue;
    }
    m_dialect->label(std::format("glob_{}", name));
    m_dialect->data_words(gd.inits, gd.words);
  }

  m_dialect->section(as::Section::Bss);
  for (const auto &[name, gd] : zero_globals) {
    m_dialect->label(std::format("glob_{}", name));
    m_dialect->reserve(as::Width::B64, gd.words);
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
