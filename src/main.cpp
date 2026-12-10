#include "common.hpp"
#include "flag.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "ir.hpp"
#include <string_view>
#include <vector>

void dump_ast(const ast::Program &program, std::string &out, int depth = 0);
void dumper(const ast::Node *n, std::string &out, int depth);

constexpr flag::Table tbl{
  flag::Spec{"--help", "Print this help message", "-h"},
  flag::Spec{"--dump-ast", "Dumps AST of each file"},
  flag::Spec{"--output", "Set output file", "-o", flag::Kind::Str},
  flag::Spec{"--emit-ir", "Emit intermediate representation of compiled source code"},
};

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

  for (const File &f : input_files) {
    size_t errcnt = 0;
    defer {
      if (errcnt != 0) eprintln("total errors: {}", errcnt);
    };

    Lexer lexer(f);
    Parser parser(lexer, f);

    ast::Program program = parser.parse_program();
    errcnt += parser.error_count();
    if (errcnt != 0) continue;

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
    Module module = irg.generate(program);
    errcnt += irg.error_count();
    if (errcnt != 0) continue;

    if (p.has("--emit-ir")) {
      std::string output_file = std::move(f.name);
      output_file += ".ir";
      if (!write_entire_file(output_file, module.to_string())) {
        panic("could not write entire file: {}", output_file);
      }
      continue;
    }

    auto output_file = p.get("--output", "a.out");
    println("output file: {}", output_file);

    // TODO: Codegen
  }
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
