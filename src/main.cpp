#include "common.hpp"
#include "flag.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "ir.hpp"
#include <string_view>
#include <vector>
#include "codegen.hpp"
#include "x86_64.hpp"
#include <memory>
#include <ranges>

// POSIX
#include <spawn.h>
#include <sys/wait.h>

extern char **environ;

void dump_ast(const ast::Program &program, std::string &out, int depth = 0);
void dumper(const ast::Node *n, std::string &out, int depth);

constexpr flag::Table tbl{
  flag::Spec{"--help", "Print this help message", "-h"},
  flag::Spec{"--dump-ast", "Dumps AST of each file"},
  flag::Spec{"--output", "Set output file", "-o", flag::Kind::Str},
  flag::Spec{"--emit-ir", "Emit intermediate representation of compiled source code"},
  flag::Spec{"--target", "Specify target compiled to", "-t", flag::Kind::Str},
  flag::Spec{"--list-targets", "List compilation targets"},
};

// TODO: Parse strings at compile time and generate Codegen classes much more easily.
std::vector<std::string_view> targets = {
  "x86_64-fasm-linux", "x86_64-fasm-windows",
};

std::unique_ptr<Codegen> make_codegen(std::string_view target, const ir::Module &mod, const ir::Scope &s)
{
  Arch arch;
  std::unique_ptr<AsmDialect> dialect;
  const Target *t = nullptr;

  for (size_t i = 0; i < 3; i++) {
    auto pos = target.find('-');
    auto chopped = target.substr(0, pos);
    target.remove_prefix(pos == std::string_view::npos ? target.size() : pos + 1);

    switch (i) {
    case 0: {
      if (chopped == "x86_64") arch = Arch::X86_64;
      else return nullptr;
    } break;
    case 1: {
      if (chopped == "fasm") dialect = std::make_unique<FasmDialect>();
      else return nullptr;
    } break;
    case 2: {
      if (chopped == "linux") dialect->os = Os::Linux;
      else if (chopped == "windows") dialect->os = Os::Windows;
      else return nullptr;
    } break;
    default: return nullptr;
    }
  }

  switch (arch) {
  case Arch::X86_64: {
    switch (dialect->os) {
    case Os::Linux: t = &systemv_x86_64_target; break;
    case Os::Windows: t = &win64_x86_64_target; break;
    case Os::Darwin: todo("macos support"); break;
    }
    return std::make_unique<X86_64Codegen>(mod, s, *t, std::move(dialect));
  };
  case Arch::AARCH64: todo("aarch64 support"); break;
  case Arch::Count: break;
  }

  return nullptr;
}

std::optional<size_t> find_target(std::string_view target)
{
  for (size_t i = 0; const auto &t : targets) {
    if (t == target) return i;
    i++;
  }
  return std::nullopt;
}

#ifdef __x86_64__

#ifdef __linux__
  #define DEFAULT_TARGET "x86_64-fasm-linux"
#elif defined(_WIN32)
  #define DEFAULT_TARGET "x86_64-fasm-windows"
#elif defined(__APPLE__) && defined(__MACH__)
  #error "MacOS not supported"
#else
  #error "Unsupported platform"
#endif // __linux__

#elif defined(__aarch64__) || defined(_M_ARM64)
  #error "ARM64 not supported"
#else
  #error "Architecture not supported"
#endif

void list_targets(FILE *f = stdout)
{
  println(f, "Targets:");
  for (const auto &t : targets) {
    print(f, "    {}", t);
    if (t == DEFAULT_TARGET) print(f, "(default)");
    println(f, "");
  }
}

template <typename... Args>
bool call_cmd(const char *program, Args &&...args)
{
  std::vector<char *> argv;
  argv.push_back(const_cast<char *>(program));
  (argv.emplace_back(const_cast<char *>(std::forward<Args>(args))), ...);

  print("Command: ");
  for (size_t i = 0; char *a : argv) {
    if (i != 0) print(" ");
    print("{}", a);
    i++;
  }
  println("");

  argv.push_back(nullptr);

  pid_t pid;
  if (posix_spawnp(&pid, program, nullptr, nullptr, argv.data(), environ) != 0) return false;

  int wstatus = 0;
  waitpid(pid, &wstatus, 0);
  if (WIFEXITED(wstatus)) return true;
  return false;
}

int main(int argc, char **argv)
{
  const char *program_name = *argv;
  std::vector<File> input_files;

  flag::Parser p{tbl};

  p.set_usage_str("<...input files> [...OPTIONS]");

  if (!p.parse(argc, argv)) {
    p.usage(program_name, stderr);
    panic();
  }

  if (p.has("--help")) {
    p.usage(program_name, stderr);
    return 0;
  }

  if (p.has("--list-targets")) {
    list_targets();
    return 0;
  }

  auto target = p.get("--target", DEFAULT_TARGET);
  if (!find_target(target)) {
    list_targets(stderr);
    panic("target not found: '{}'", target);
  }

  for (int i = 1; i < argc; i++) {
    std::string_view arg = argv[i];
    if (*arg.data() != '-') {
      auto fres = read_entire_file(argv[i]);
      if (fres) {
        input_files.push_back(std::move(*fres));
      } else panic("could not find file: {}", arg);
    }
  }

  if (input_files.size() == 0) {
    panic("no input files");
  }

  int ret = 0;
  for (const File &f : input_files) {
    size_t errcnt = 0;
    defer {
      if (errcnt != 0) eprintln("total errors: {}", errcnt);
    };

    Lexer lexer(f);
    Parser parser(lexer, f);

    ast::Program program = parser.parse_program();
    errcnt += parser.error_count();
    if (errcnt != 0) { ret = 1; continue; }

    if (p.has("--dump-ast")) {
      std::string output_file = std::move(f.name);
      output_file += ".ast";

      std::string result{};
      dump_ast(program, result);
      if (!write_entire_file(output_file, result)) {
        panic("could not write entire file: {}", output_file);
      }
      continue;
    }

    IR irg(f);
    auto [module, gscope] = irg.generate(program);
    errcnt += irg.error_count();
    if (errcnt != 0) { ret = 1; continue; }

    if (p.has("--emit-ir")) {
      std::string output_file = std::move(f.name);
      output_file += ".ir";
      if (!write_entire_file(output_file, module.to_string())) {
        panic("could not write entire file: {}", output_file);
      }
      continue;
    }

    auto output_file = p.get("--output", "a.out");

    auto cg = make_codegen(target, module, gscope);
    auto assembly = cg->generate();

    auto s_file = f.name;
    s_file += ".s";
    if (!write_entire_file(s_file, assembly)) {
      panic("could not write entire file: {}", s_file);
    }

    // fasm s_file
    if (!call_cmd("fasm", s_file.c_str())) { ret = 1; continue; }

    auto o_file = f.name;
    o_file += ".o";
    if (!call_cmd("gcc", o_file.c_str(), "-o", output_file.data())) ret = 1;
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
  for (const ast::VarDef &var : program.globals) {
    out += "Global ";
    if (var.is_vector) {
      if (var.size) format_append(out, "{}[{}]", var.name, *var.size);
      else format_append(out, "{}[]", var.name);
    } else format_append(out, "{}", var.name);
    out += '\n';
    for (ast::Node *v : var.values) dumper(v, out, depth + 2);
  }

  for (const ast::FunDef &f : program.functions) {
    indent(out, depth + 1);
    format_append(out, "FunDef {}({})\n", f.name, join_params(f.params));
    dumper(f.body, out, depth + 2);
  }
}

void dumper(const ast::Node *n, std::string &out, int depth)
{
  indent(out, depth);
  if (!n) { out += "<null>\n"; return; }

  std::visit(overloaded{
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
    [&](const ast::String &s) { format_append(out, "String \"{}\"\n", s.value); },
  }, *n);
}
