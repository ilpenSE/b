#include "codegen.hpp"
#include "types.hpp"
#include <set>
#include "cfg.hpp"

std::string Codegen::generate()
{
  m_dialect->header();
  nline();

  // External symbols
  std::set<std::string_view> externs;
  for (const auto &[_, fn] : m_ir.functions) {
    for (const auto &[name, sym] : fn.scope.symbols) {
      match(sym,
        [&](ir::sym::Extrn){ externs.insert(name); },
        [&](const auto &){}
      );
    }
  }

  for (auto e : externs) m_dialect->extrn(e);

  if (m_ir.functions.size() > 0) m_dialect->section(as::Section::Code);
  for (const auto &[name, fn] : m_ir.functions) {
    nline();
    m_dialect->global(name);
    m_dialect->block(name);

    gen_func_prolog(fn);
    nline();

    auto seen = cfg::reachable_blocks(fn);
    for (size_t i = 0; i < fn.blocks.size(); i++) {
      if (!seen[i]) continue;

      const auto &b = fn.blocks[i];
      as::Label lbl = {.idx=i};
      if (i != 0) m_dialect->label(lbl); // No need to generate entry block
      for (size_t k = 0; k < b.ops.size(); k++) {
        if (k + 1 < b.ops.size() && fuse_cmp_br(b.ops[k], b.ops[k + 1])) {
          k++;
          continue;
        }
        emit_op(fn, lbl, b.ops[k]);
      }
    }

    nline();
    m_dialect->label(codegen::epilog_lbl);
    gen_func_epilog();
  }

  std::unordered_map<std::string_view, ir::GlobalData> zero_globals;

  if (m_ir.globals.size() > 0) m_dialect->section(as::Section::Data);
  for (const auto &[name, gd] : m_ir.globals) {
    if (gd.inits.size() == 0) {
      zero_globals[name] = std::move(gd);
      continue;
    }
    m_dialect->block(std::format("{}{}", as::glob_prefix, name));
    m_dialect->data_words(gd.inits, gd.words);
    nline();
  }

  if (zero_globals.size() > 0) m_dialect->section(as::Section::Bss);
  for (const auto &[name, gd] : zero_globals) {
    m_dialect->block(std::format("{}{}", as::glob_prefix, name));
    m_dialect->reserve(as::Width::B64, gd.words);
    nline();
  }

  if (m_ir.strings.size() > 0) m_dialect->section(as::Section::Rodata);
  for (size_t i = 0; const auto &str : m_ir.strings) {
    m_dialect->block(std::format("{}{}", as::str_prefix, int(i)));
    m_dialect->data_bytes(reinterpret_cast<const uint8_t *>(str.c_str()), str.size() + 1);
    nline();
    i++;
  }

  m_dialect->footer();
  return std::move(m_asm);
}

std::vector<codegen::Interval> Codegen::compute_intervals(const ir::Function &fn)
{
  std::vector<codegen::Interval> iv(fn.next_reg);
  std::vector<int> calls;
  int pos = 0;

  auto use = [&](const ir::Operand &o){
    if (auto it = std::get_if<ir::operand::Reg>(&o); it) {
      iv[it->idx].last = pos;
    }
  };
  auto uses = [&](const auto &...os) { (use(os), ...); };

  auto use_place = [&](const ir::Place &o){
    if (auto it = std::get_if<ir::operand::Ptr>(&o); it) {
      iv[it->reg.idx].last = pos;
    }
  };

  auto def = [&](const ir::Operand &o){
    if (auto it = std::get_if<ir::operand::Reg>(&o); it) {
      iv[it->idx].def = pos;
      iv[it->idx].last = std::max(iv[it->idx].last, pos);
    }
  };

  for (const auto &b : fn.blocks) {
    for (const auto &op : b.ops) {
      match(op,
        [&](const ir::Load &o)   { use_place(o.src); def(o.dst); },
        [&](const ir::Store &o)  { use_place(o.dst); use(o.src); },
        [&](const ir::AddrOf &o) { use_place(o.value); def(o.dst); },
        [&](const ir::Binary &o) { uses(o.lhs, o.rhs); def(o.dst); },
        [&](const ir::Unary &o)  { uses(o.value); def(o.dst); },
        [&](const ir::Ret &o)    { uses(o.value); },
        [&](const ir::Br &o)     { uses(o.cond); },
        [&](const ir::Call &o)     {
          use(o.callee);
          for (const auto &a : o.args) use(a);
          def(o.retval);
          calls.push_back(pos);
        },
        [&](const auto &) {}
      );
      pos++;
    }
  }

  for (auto &v : iv) {
    for (int c : calls) {
      if (v.def < c && c < v.last) { v.crosses_call = true; break; }
    }
  }

  return iv;
}
