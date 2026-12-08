#include "common.hpp"
#include "flag.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "ir.hpp"
#include <string_view>
#include <vector>

void dump_ast(const Program &program, int depth = 0);
void dumper(const Node *n, int depth);

constexpr flag::Table tbl{
  flag::Spec{"--help", "Print this help message", "-h"},
  flag::Spec{"--dump-ast", "Dumps AST of each file"},
  flag::Spec{"--output", "Set output file", "-o", flag::Kind::Str},
  flag::Spec{"--emit-ir", "Emit intermediate representation of compiled source code"},
};

std::string to_string(Module &mod, Operand &operand)
{
  switch (operand.type) {
  case OperandType::Reg:    return std::format("Reg({})", operand.imm);
  case OperandType::Imm:    return std::format("Imm({})", operand.imm);
  case OperandType::Global: return std::format("Global({})", operand.name);
  case OperandType::Label:  return std::format("Label({})", operand.name);
  case OperandType::Str:    return std::format("Str({})", mod.strings[operand.idx]);
  case OperandType::Slot:   return std::format("Slot({})", operand.idx);
  default: return "<unknown>";
  }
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
    Lexer lexer(f);
    Parser parser(lexer, f);

    Program program = parser.parse_program();
    auto output_file = p.get("--output", "a.out");
    println("output file: {}", output_file);

    if (p.has("--dump-ast")) {
      println("AST of program '{}':", f.name);
      dump_ast(program);
      println("\n");
      continue;
    }

    IR irg(f);
    Module module = irg.generate(program);

    for (auto &[name, ctx] : module.functions) {
      println("Function '{}':", name);
      auto &block = ctx.blocks[0];

      std::vector<std::string> parts;
      std::string joined;

      for (auto &instr : block.instrs) {
        if (instr.dst) parts.push_back(to_string(module, *instr.dst));
        if (instr.a)   parts.push_back(to_string(module, *instr.a));
        if (instr.b)   parts.push_back(to_string(module, *instr.b));

        for (auto &a : instr.args) parts.push_back(to_string(module, a));

        for (size_t i = 0; i < parts.size(); i++) {
          if (i) joined += ' ';
          joined += parts[i];
        }
        println("    {}({})", to_string(instr.op), joined);
        parts.clear();
        joined.clear();
      }
    }

    for (auto &str : module.strings) {
      println("String: '{}'", str);
    }

//     if (p.has("--emit-ir")) {
//       println("Intermediate representation of '{}':", f.name);
//       println("{}\n\n", ir);
//       continue;
//     }

    // TODO: Codegen
  }
}

static std::string join_params(const std::vector<Node *> &ps) {
  std::string out;
  for (size_t i = 0; i < ps.size(); i++) {
    if (i) out += ", ";
    out += std::get<Name>(*ps[i]).name;
  }
  return out;
}

static void indent(int depth) { for (int i = 0; i < depth; i++) print("  "); }

void dump_ast(const Program &program, int depth)
{
  indent(depth);

  println("Program");
  for (const VarDef &var : program.globals) {
    print("Global ");
    if (var.is_vector) {
      if (var.size) println("{}[{}]", var.name, *var.size);
      else println("{}[]", var.name);
    } else println("{}", var.name);
    for (Node *v : var.values) dumper(v, depth + 2);
  }

  for (const FunDef &f : program.functions) {
    indent(depth + 1);
    println("FunDef {}({})", f.name, join_params(f.params));
    dumper(f.body, depth + 2);
  }
}

void dumper(const Node *n, int depth)
{
  if (!n) { println("<null>"); return; }

  std::visit(overloaded{
    [&](const Null&) {
      println("Null");
    },
    [&](const Unary &unary) {
      println("Unary {} ({})", op_text(unary.op), unary.op);
      dumper(unary.operand, depth + 1);
    },
    [&](const Deref &d) {
      println("Deref");
      dumper(d.operand, depth + 1);
    },
    [&](const Label &l) {
      println("Label {}", l.name);
      dumper(l.body, depth + 1);
    },
    [&](const CaseLabel &l) {
      println("CaseLabel");
      dumper(l.value, depth + 1);
      dumper(l.body, depth + 1);
    },
    [&](const SwitchStmt &l) {
      println("SwitchStmt");
      dumper(l.cond, depth + 1);
      dumper(l.body, depth + 1);
    },
    [&](const AddrOf &ao) {
      println("AddrOf");
      dumper(ao.operand, depth + 1);
    },
    [&](const AutoDecl &ad) {
      println("AutoDecl");
      for (const AutoVar &av : ad.vars) {
        indent(depth + 1);
        print("{}", av.name);
        if (av.size) {
          print("[{}]", *av.size);
        }
        println("");
      }
    },
    [&](const VarDef &vd){
      indent(depth + 1);
      print("VarDef ");
      if (vd.is_vector) {
        if (vd.size) println("{}[{}]", vd.name, *vd.size);
        else println("{}[]", vd.name);
      } else println("{}", vd.name);
      for (Node *v : vd.values) dumper(v, depth + 2);
    },
    [&](const Ternary &t) {
      println("Ternary");
      dumper(t.cond, depth + 1);
      dumper(t.then_expr, depth + 1);
      if (t.else_expr) dumper(t.else_expr, depth + 1);
    },
    [&](const GotoStmt &g) {
      println("Goto");
      dumper(g.label, depth + 1);
    },
    [&](const ReturnStmt &r) {
      println("Return");
      dumper(r.ret_val, depth + 1);
    },
    [&](const WhileStmt &w) {
      println("While");
      dumper(w.cond, depth + 1);
      dumper(w.body, depth + 1);
    },
    [&](const Assign &a) {
      println("{}", a.op == TokenType::Eq ? "Assignment" : to_cstr(a.op));
      dumper(a.target, depth + 1);
      dumper(a.value, depth + 1);
    },
    [&](const IncDec &id) {
      println("{}{}", (id.prefix ? "Pre" : "Post"), id.op);
      dumper(id.value, depth + 1);
    },
    [&](const Block &b) {
      println("Block");
      for (const Node *s : b.stmts) dumper(s, depth + 1);
    },
    [&](const ExtrnDecl &x) {
      print("Extrn");
      for (const auto &[name, _] : x.names) print(" {}", name);
      println("");
    },
    [&](const FunCall &c) {
      println("Call");
      indent(depth + 1); println("callee:");
      dumper(c.callee, depth + 2);
      indent(depth + 1); println("args:");
      for (const Node *a : c.args) dumper(a, depth + 2);
    },
    [&](const BinOp &b) {
      println("BinOp '{}'", b.op);
      dumper(b.lhs, depth + 1);
      dumper(b.rhs, depth + 1);
    },
    [&](const IfStmt &i) {
      println("If");
      dumper(i.cond, depth + 1);
      dumper(i.then_body, depth + 1);
      if (i.else_body) dumper(i.else_body, depth + 1);
    },
    [&](const Name &n)   { println("Name {}", n.name); },
    [&](const Number &n) { println("Number {}", n.value); },
    [&](const Char &c)   { println("Char 0x{:x}", c.value); },
    [&](const String &s) { println("String \"{}\"", s.value); },
    [&](const FunDef &f) {
      println("FunDef {}({})", f.name, join_params(f.params));
      dumper(f.body, depth + 1);
    },
  }, *n);
}
