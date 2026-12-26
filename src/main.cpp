#include "common.hpp"
#include "flag.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "ir.hpp"
#include "codegen.hpp"
#include "x86_64.hpp"
#include "linker.hpp"

#include <string_view>
#include <vector>
#include <memory>
#include <ranges>

#include <cassert>
#include <cstring>

void dump_ast(const ast::Program &program, std::string &out, int depth = 0);
void dumper(const ast::Node *n, std::string &out, int depth);
std::optional<size_t> find_target(std::string_view target);
std::unique_ptr<Codegen> make_codegen(const CompilerConfig &cfg, const Target &t,
                                      Assembler assembler, const ir::Module &mod, const ir::Scope &s);
void list_targets(FILE *f = stdout);
std::string &replace_extension(std::string &str, std::string_view ext);

struct {
  std::optional<std::string_view> output_file;
  std::string_view target = DEFAULT_TARGET;
  bool help, list_targets, dump_ast, emit_ir,
    emit_asm, verbose, only_compile;
} flags;

CompilerConfig cfg = {
  .fold_consts    = true,
  .merge_strings  = false,
  .register_alloc = true,
  .dce            = false,
};

constexpr flag::Table tbl{{
  {
    .name="--output", .desc="Set output file",
    .alias="-o",
    .bind=&flags.output_file,
  },

  {
    .name="--target", .desc="Specify target compiled to",
    .alias="-t",
    .bind=&flags.target,
  },

  {
    .name="--list-targets", .desc="List compilation targets",
    .alias="--targets",
    .bind=&flags.list_targets,
  },

  {
    .name="--dump-ast", .desc="Emit AST of each file",
    .bind=&flags.dump_ast,
  },

  {
    .name="--emit-ir", .desc="Emit intermediate representation",
    .bind=&flags.emit_ir,
  },

  {
    .name="-S", .desc="Emit generated assembly",
    .bind=&flags.emit_asm,
  },

  {
    .name="-c", .desc="Do not link, only generate object files",
    .bind=&flags.only_compile,
  },

  {
    .name="--verbose", .desc="Shows internal invocations and their outputs",
    .alias="-v",
    .bind=&flags.verbose,
  },

  {
    .name="fold-consts", .desc="Constant folding (not implemented yet)",
    .bind=flag::Toggle{.set=&cfg.fold_consts},
  },

  {
    .name="dce", .desc="Dead code elimination (not implemented yet)",
    .bind=flag::Toggle{.set=&cfg.dce},
  },

  {
    .name="register-alloc", .desc="Register allocation",
    .bind=flag::Toggle{.set=&cfg.register_alloc},
  },

  {
    .name="merge-strings", .desc="String merging/interning",
    .alias="intern-strings",
    .bind=flag::Toggle{.set=&cfg.merge_strings},
  },

  {
    .name="--help", .desc="Print this help message", .alias="-h",
    .bind=&flags.help,
  },
}};

constexpr auto targets = std::to_array<std::string_view>({
  "x86_64-fasm-linux", "x86_64-fasm-windows",
  // Add x86_64-masm-windows because ml64.exe (MASM assembler) bundled with MSVC devkit
  // and add GAS for linux
});

consteval std::pair<Target, Assembler> parse_target(std::string_view str)
{
  auto rest = str;
  auto next = [&]{
    auto pos = rest.find('-');
    auto part = rest.substr(0, pos);
    rest.remove_prefix(pos == std::string_view::npos ? rest.size() : pos + 1);
    return part;
  };

  Target t;
  t.arch = to_arch(next());
  if (t.arch == Arch::None) throw "unknown architecture";

  auto as = to_assembler(next());
  if (as == Assembler::None) throw "unknown assembler";

  t.os = to_os(next());
  if (t.os == Os::None) throw "unknown OS";

  return {t, as};
}

constexpr auto target_specs = []() consteval {
  std::array<std::pair<Target, Assembler>, targets.size()> specs;
  for (size_t i = 0; i < targets.size(); i++) {
    specs[i] = parse_target(targets[i]);
  }
  return specs;
}();

constexpr std::string_view os_obj_ext(Os os)
{
  switch (os) {
  case Os::Linux:   return "o";
  case Os::Windows: return "obj";
  case Os::Darwin:  return "o";
  default: break;
  }
  return "<unknown>";
}

namespace fs = std::filesystem;

const char *program_name;

void usage(FILE *f = stdout)
{
  static auto usage_str = std::format("{}<...input files> {}[...OPTIONS]{}",
                                      BASH_CUSTOM_YELLOW, BASH_GREEN, BASH_RESET);
  tbl.usage(program_name, usage_str, f);
}

int main(int argc, char **argv)
{
  std::error_code ec;
  program_name = flag::shift(argc, argv);
  std::vector<File> input_files;

  {
    flag::Parser p{tbl};
    while (p.next(argc, argv)) {
      auto c = p.current;
      if (p.error != flag::Error::None) {
        if (c == "--target") {
          list_targets(stderr);
          panic("--target requires a target value!");
        } else {
          usage(stderr);
          log_err("ERROR: {}: {}", c, p.error);
          panic();
        }
      }

      if (p.positional) {
        // Dangerous because std::string_view doesn't guarantee null termination
        // but since it's coming from argv, and every element in argv is null terminated, this is fine
        auto fres = read_entire_file(c.data());
        if (fres) {
          input_files.push_back(std::move(*fres));
        } else panic("could not find file: {}", c);
      }
    }
  }

  if (flags.help) {
    usage();
    return 0;
  }

  if (flags.list_targets) {
    list_targets();
    return 0;
  }

  // Extract target
  auto idx = find_target(flags.target);
  if (!idx) {
    list_targets(stderr);
    panic("target not found: '{}'", flags.target);
  }
  const auto &[target, assembler] = target_specs[*idx];

  if (input_files.size() == 0) {
    panic("no input files");
  }

  // Main loop of each file
  int ret = 0;

  bool link = true;
  std::vector<std::string> objs{};
  defer {
    if (!flags.only_compile)
      for (const auto &o : objs) fs::remove(o, ec);
  };

  for (File &f : input_files) {
    defer {
      if (f.nwrn != 0) eprintln("total warnings: {}", f.nwrn);
      if (f.nerr != 0) eprintln("total errors:   {}", f.nerr);
    };

    Lexer lexer(f, cfg);
    Parser parser(lexer, f, cfg);

    ast::Program program = parser.parse_program();
    if (f.nerr != 0) { ret = 1; continue; }

    if (flags.dump_ast) {
      replace_extension(f.name, "ast");

      std::string result{};
      dump_ast(program, result);
      if (!write_entire_file(f.name, result)) {
        panic("could not write entire file: {}", f.name);
      }

      link = false;
      continue;
    }

    IR irg(f, cfg);
    const auto &[module, gscope] = irg.generate(program);
    if (f.nerr != 0) { ret = 1; continue; }

    if (flags.emit_ir) {
      replace_extension(f.name, "ir");
      if (!write_entire_file(f.name, module.to_string())) {
        panic("could not write entire file: {}", f.name);
      }
      link = false;
      continue;
    }

    // Assembly generation
    auto cg = make_codegen(cfg, target, assembler, module, gscope);
    auto assembly = cg->generate();

    replace_extension(f.name, "s");
    if (!write_entire_file(f.name, assembly)) {
      panic("could not write entire file: {}", f.name);
    }

    if (flags.emit_asm) continue;

    bool con = false;
    switch (assembler) {
    case Assembler::Fasm: {
      if (!invoke_backend("fasm", {f.name}, flags.verbose, !flags.verbose)) { ret = 1; con = true; }
    } break;
    case Assembler::Count: case Assembler::None: break;
    }
    fs::remove(f.name, ec);
    if (con) continue;

    replace_extension(f.name, os_obj_ext(target.os));
    objs.push_back(std::move(f.name));
  }

  if (ret != 0) return ret;

  // Linking
  if (!flags.emit_asm && !flags.only_compile && link) {
    std::vector<std::string> link_cmd{};

    if (!flags.output_file) flags.output_file = default_output(target.os);
    auto [bin, info, flavor] = linker::find(target.os, target.arch);

    switch (flavor) {
    case linker::Flavor::Gnu: {
      auto [dir, tried_ones] = linker::find_crt_dir(target.os, target.arch);
      if (!dir) {
        log_fatal("CRT / libc not found!\nTried:");
        for (const auto &t : tried_ones) {
          log_fatal("{}", t.string());
        }
        panic();
      }
      linker::gnu_args(*dir, info, objs, link_cmd);
    } break;
    case linker::Flavor::Msvc: {
      linker::msvc_args(info, objs, link_cmd);
    } break;
    case linker::Flavor::MinGW: {
      link_cmd.insert(link_cmd.end(), objs.begin(), objs.end());
    } break;
    }

    linker::output(flavor, *flags.output_file, link_cmd);
    if (!invoke_linker(bin, link_cmd, flags.verbose)) return 1;
  }

  return ret;
}

static std::string join_params(const std::vector<ast::Name> &ps) {
  std::string out;
  for (size_t i = 0; auto &[name, _] : ps) {
    if (i != 0) out += ", ";
    out += name;
    i++;
  }
  return out;
}

static void indent(std::string &out, int depth) { out.append(depth*2, ' '); }

void dump_ast(const ast::Program &program, std::string &out, int depth)
{
  indent(out, depth);

  out += "Program\n";
  for (const auto &[name, var] : program.globals) {
    out += "Global ";
    if (var.is_vector) {
      if (var.size) format_append(out, "{}[{}]", name, *var.size);
      else format_append(out, "{}[]", name);
    } else format_append(out, "{}", name);
    out += '\n';
    for (ast::Node *v : var.values) dumper(v, out, depth + 1);
  }

  for (const auto &[name, f] : program.functions) {
    format_append(out, "FunDef {}({})\n", name, join_params(f.params));
    dumper(f.body, out, depth + 1);
  }
}

void dumper(const ast::Node *n, std::string &out, int depth)
{
  indent(out, depth);
  if (!n) { out += "<null>\n"; return; }

  match(n,
    [&](const ast::Unary &unary) {
      format_append(out, "Unary {} ({})\n", op_text(unary.op), unary.op);
      dumper(unary.operand, out, depth + 1);
    },
    [&](const ast::Deref &d) {
      out += "Deref\n";
      dumper(d.operand, out, depth + 1);
    },
    [&](const ast::Label &l) {
      out += "Label ";
      out += l.name;
      out += '\n';
      dumper(l.body, out, depth + 1);
    },
    [&](const ast::CaseLabel &l) {
      out += "CaseLabel\n";
      dumper(l.value, out, depth + 1);
      dumper(l.body, out, depth + 1);
    },
    [&](const ast::SwitchStmt &l) {
      out += "SwitchStmt\n";
      dumper(l.cond, out, depth + 1);
      dumper(l.body, out, depth + 1);
    },
    [&](const ast::AddrOf &ao) {
      out += "AddrOf\n";
      dumper(ao.operand, out, depth + 1);
    },
    [&](const ast::AutoDecl &ad) {
      out += "AutoDecl\n";
      for (const ast::AutoVar &av : ad.vars) {
        indent(out, depth + 1);
        out += av.name;
        if (av.size) {
          format_append(out, "[{}]", *av.size);
        }
        out += '\n';
      }
    },
    [&](const ast::Ternary &t) {
      out += "Ternary\n";
      dumper(t.cond, out, depth + 1);
      dumper(t.then_expr, out, depth + 1);
      if (t.else_expr) dumper(t.else_expr, out, depth + 1);
    },
    [&](const ast::GotoStmt &g) {
      out += "Goto\n";
      dumper(g.label, out, depth + 1);
    },
    [&](const ast::ReturnStmt &r) {
      out += "Return\n";
      dumper(r.ret_val, out, depth + 1);
    },
    [&](const ast::WhileStmt &w) {
      out += "While\n";
      dumper(w.cond, out, depth + 1);
      dumper(w.body, out, depth + 1);
    },
    [&](const ast::Assign &a) {
      out += a.op == TokenType::Eq ? "Assignment" : to_string(a.op);
      out += '\n';
      dumper(a.target, out, depth + 1);
      dumper(a.value, out, depth + 1);
    },
    [&](const ast::IncDec &id) {
      out += id.prefix ? "Pre" : "Post";
      out += to_string(id.op);
      out += '\n';
      dumper(id.value, out, depth + 1);
    },
    [&](const ast::Block &b) {
      out += "Block\n";
      for (const ast::Node *s : b.stmts) dumper(s, out, depth + 1);
    },
    [&](const ast::ExtrnDecl &x) {
      out += "Extrn";
      for (const auto &[name, _] : x.names) {
        out += ' ';
        out += name;
      }
      out += '\n';
    },
    [&](const ast::FunCall &c) {
      out += "Call\n";
      indent(out, depth + 1); out += "callee:\n";
      dumper(c.callee, out, depth + 2);
      indent(out, depth + 1); out += "args:\n";
      for (const ast::Node *a : c.args) dumper(a, out, depth + 2);
    },
    [&](const ast::BinOp &b) {
      format_append(out, "BinOp '{}'\n", b.op);
      dumper(b.lhs, out, depth + 1);
      dumper(b.rhs, out, depth + 1);
    },
    [&](const ast::IfStmt &i) {
      out += "If\n";
      dumper(i.cond, out, depth + 1);
      dumper(i.then_body, out, depth + 1);
      if (i.else_body) dumper(i.else_body, out, depth + 1);
    },
    [&](const ast::Name &n)   { format_append(out, "Name {}\n", n.name); },
    [&](const ast::Number &n) { format_append(out, "Number {}\n", n.value); },
    [&](const ast::Char &c)   { format_append(out, "Char 0x{:x}\n", c.value); },
    [&](const ast::String &s) { format_append(out, "String \"{}\"\n", s.value); }
  );
}

std::optional<size_t> find_target(std::string_view target)
{
  for (size_t i = 0; const auto &t : targets) {
    if (t == target) return i;
    i++;
  }
  return std::nullopt;
}

std::unique_ptr<Codegen> make_codegen(const CompilerConfig &cfg, const Target &t, Assembler assembler, const ir::Module &mod, const ir::Scope &s)
{
  std::unique_ptr<as::Dialect> dialect;
  switch (assembler) {
  case Assembler::Fasm: dialect = std::make_unique<as::Fasm>(t.os); break;
  case Assembler::None: case Assembler::Count: return nullptr;
  }

  switch (t.arch) {
  case Arch::X86_64: return std::make_unique<x86_64::Codegen>(cfg, mod, s, t, std::move(dialect));
  case Arch::AARCH64: todo("aarch64 is not supported");
  case Arch::None: case Arch::Count: return nullptr;
  }

  return nullptr;
}

void list_targets(FILE *f)
{
  println(f, "Available targets:");
  for (const auto &t : targets) {
    print(f, "    {}", t);
    if (t == DEFAULT_TARGET) print(f, " (default)");
    println(f, "");
  }
  println("");
}

std::string &replace_extension(std::string &str, std::string_view ext)
{
  auto dot = str.find_last_of('.');
  if (dot == std::string::npos) return str;
  if (dot < str.size() - 1) str.erase(dot + 1);
  str += ext;
  return str;
}
