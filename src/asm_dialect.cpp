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
  switch (os) {
  case Os::Linux: {
    emitln("extrn '{0}' as _{0}", sym);
    emitln("{0} = PLT _{0}", sym);
  } break;
  case Os::Windows: {
    emitln("extrn {}", sym);
  } break;
  case Os::Darwin: todo("fasm extrn for macos");
  case Os::None: case Os::Count: break;
  }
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

void Fasm::data_int(Width w, int64_t value)
{ indent(); emitln("{} {}", k_define[int(w)], value); }

void Fasm::data_strsym(int idx)
{ indent(); emitln("dq {}{}", as::str_prefix, idx); }

void Fasm::data_glbsym(std::string_view name)
{ indent(); emitln("dq {}{}", as::glob_prefix, name); }

void Fasm::reserve(Width w, size_t n)
{ indent(); emitln("{} {}", k_reserve[int(w)], n); }

std::string_view Fasm::size_prefix(Width w) const
{ return k_size[int(w)]; }

void Fasm::instr(x86_64::Instr instr)
{ indent(); emitln("{}", instr); }

void Fasm::instr(x86_64::Instr instr, const x86_64::Operand &operand)
{
  indent();
  emit("{} ", instr);
  if (auto l = std::get_if<as::Label>(&operand); l) {
    emitln("{}", *l);
  } else emitln("{}", operand);
}

void Fasm::instr(x86_64::Instr instr, const x86_64::Operand &dst, const x86_64::Operand &src)
{
  indent();
  emit("{} ", instr);

  bool dst_brackets = false;

  // mov <size_prefix> <dst> <src> specification
  if (instr == x86_64::Instr::mov) {
    auto prefix_size = match<Width>(dst,
                                    [&](x86_64::Mem m){ return m.width; },
                                    [&](one_of<as::GlbSym, as::StrSym>auto const &){ return Width::B64; },
                                    [&](auto&){ return Width::Count; });
    if (prefix_size != Width::Count) emit("{} ", size_prefix(prefix_size));
  }

  if (dst_brackets) emit("[{}]", dst);
  else emit("{}", dst);

  emitln(", {}", src);
}

void Fasm::data_words(std::span<const ir::Operand> words, size_t total)
{
  for (size_t i = 0; i < words.size(); i += 8) {
    indent();
    emit("dq ");
    for (size_t j = i; j < std::min(i + 8, words.size()); j++) {
      if (i != j) *out += ", ";
      const auto &o = words[j];

      match(o,
        [&](ir::operand::Imm v){ emit("{}", v.imm); },
        [&](ir::operand::Str v){ emit("{}{}", as::str_prefix, v.idx); },
        [&](ir::operand::Glb v) {
          // Original B: "Initialization with a name initializes the external to the address of that name"
          // x 1;
          // y x; -> y holds pointer to x
          emit("{}{}", as::glob_prefix, v.name);
        },
        [&](const auto&){}
      );
    }
    *out += '\n';
  }

  // Zero initialize rest of the words
  if (total > words.size()) {
    indent();
    emitln("rq {}", total - words.size());
  }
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

void Fasm::label(Label label)
{
  emit(".L{}", label.name);
  if (label.idx != 0) emit("_{}", label.idx);
  emitln(":");
}

void Fasm::block(std::string_view block)
{ emitln("{}:", block); }

void Fasm::comment(std::string_view comment)
{ indent(); emitln("; {}", comment); }

// FASM END

} // namespace as
