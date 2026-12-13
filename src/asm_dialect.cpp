#include "asm_dialect.hpp"
#include <cctype>

namespace as {

// FASM BEGIN
void Fasm::header()
{
  switch (os) {
  case Os::Linux:   *out += "format ELF64\n"; break;
  case Os::Windows: *out += "format MS64 COFF\n"; break;
  case Os::Darwin:  todo("fasm header for macos"); break;
  case Os::None: case Os::Count: break;
  }
}

void Fasm::extrn(std::string_view sym)
{
  emitln("extrn '{0}' as _{0}", sym);
  emitln("{0} = PLT _{0}", sym);
}

void Fasm::section(Section s)
{
  bool coff = os == Os::Windows;
  std::string_view line;

  switch (s) {
  case Section::Code:
    line = coff ? "section '.text' code readable executable"
                : "section '.text' executable";
    break;
  case Section::Data:
    line = coff ? "section '.data' data readable writeable"
                : "section '.data' writeable";
    break;
  case Section::Rodata:
    line = coff ? "section '.rdata' data readable"
                : "section '.rodata'";
    break;
  case Section::Bss:
    line = coff ? "section '.bss' data readable writeable"
                : "section '.bss' writeable";
    break;
  }

  emitln("\n{}", line);
}

void Fasm::data_bytes(const uint8_t *bytes, size_t count)
{
  indent();
  emit("db ");

  bool first = true;
  bool instr = false;

  for (size_t i = 0; i < count; i++) {
    auto b = bytes[i];
    bool printable = std::isprint(b) && b != '\'';
    if (printable) {
      if (!instr) {
        if (!first) *out += ", ";
        *out += '\'';
        instr = true;
      }
      *out += static_cast<char>(b);
    } else {
      if (instr) {
        *out += '\'';
        instr = false;
      }
      if (!first) *out += ", ";
      emit("{}", b);
    }
    first = false;
  }

  if (instr) {
    *out += '\'';
  }
  *out += '\n';
}

void Fasm::footer()
{ if (os == Os::Linux) emitln("\nsection '.note.GNU-stack'"); }

void Fasm::global(std::string_view sym)
{ emitln("public {}", sym); }

void Fasm::label(std::string_view sym)
{ emitln("{}:", sym); }

// FASM END

} // namespace as
