#include "asm_dialect.hpp"

void FasmDialect::header()
{
  switch (os) {
  case Os::Linux:   *out += "format ELF64\n"; break;
  case Os::Windows: *out += "format MS64 COFF\n"; break;
  case Os::Darwin:  todo("fasm header for macos"); break;
  }
}

void FasmDialect::section(Section s)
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

  emit("\n{}\n", line);
}

void FasmDialect::footer()
{ if (os == Os::Linux) emit("\nsection '.note.GNU-stack'\n"); }

void FasmDialect::global(std::string_view sym)
{ emit("public {}\n", sym); }

void FasmDialect::label(std::string_view sym)
{ emit("{}:\n", sym); }
