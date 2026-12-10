#include "codegen.hpp"

void Codegen::generate_header()
{
  m_asm += "format ELF64\n";
  for (const auto &[name, _] : m_ir.functions) {
    format_append(m_asm, "public {}\n", name);
  }
  m_asm += "\n";
}

void Codegen::generate_code()
{
  m_asm += "section '.text' executable\n";
  for (const auto &[name, fn] : m_ir.functions) {
    generate_func(name, fn);
  }
  m_asm += "\n";
}

void Codegen::generate_func(std::string_view name, const Function &fn)
{
  m_asm += name;
  m_asm += ":\n";

  for (const auto &[_, instrs] : fn.blocks) {
    for (const auto &instr : instrs) {
      indent();

      switch (instr.op) {
      case Op::Call: {
        for (size_t i = 0; const auto &arg : instr.args) {
          auto a = call_reg(i);
          if (!a) todo("allocate args on stack");

          switch (arg.type) {
          case OperandType::Imm: generate_mov(*a, arg.imm); break;
          case OperandType::Str: generate_lea(*a, {std::format("str{}", arg.idx)}); break;
          default: break;
          }
        }
        if (instr.args.size() > 0) indent();
        append("call {}", instr.dst->name);
      } break;
      case Op::Ret: {
        generate_mov(Register("rax"), instr.a->imm);
        indent();
        m_asm += "ret";
      } break;
      default: break;
      }
      m_asm += "\n";
    }
  }
}

void Codegen::generate_data()
{
  todo();
}

void Codegen::generate_rodata()
{
  append("section '.rodata'\n");

  for (size_t i = 0; const auto &str : m_ir.strings) {
    indent();
    append("str{} db \"{}\", 0", i, str);
    i++;
  }
  m_asm += "\n";
}

std::string Codegen::generate()
{
  generate_header();

  for (const auto &[_, fn] : m_ir.functions) {
    for (const auto &[name, sym] : fn.scope.symbols) {
      switch (sym.type) {
      case SymbolType::Extrn: {
        append("extrn '{0}' as _{0}\n", name);
        append("{0} = PLT _{0}\n", name);
      } break;
      default: break;
      }
    }
  }

  generate_code();
  generate_rodata();
  return std::move(m_asm);
}
