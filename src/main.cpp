#include "common.hpp"
#include "flag.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "ir.hpp"
#include <string_view>
#include <vector>

void dump_ast(const Node *e, int depth = 0);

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

    Node *program = parser.parse_program();
    auto output_file = p.get("--output", "a.out");
    println("output file: {}", output_file);

    if (p.has("--dump-ast")) {
      println("AST of program '{}':", f.name);
      dump_ast(program);
      println("\n");
      continue;
    }

    IR irg(f);
    Module module = irg.generate(std::get<Program>(*program));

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

void dump_ast(const Node *node, int depth)
{
  indent(depth);
  if (!node) { println("<null>"); return; }

  auto print_var_def = [&](const VarDef &vd){
    indent(depth + 1);
    print("VarDef ");
    if (vd.is_vector) {
      if (vd.size) println("{}[{}]", vd.name, *vd.size);
      else println("{}[]", vd.name);
    } else println("{}", vd.name);
    for (Node *v : vd.values) dump_ast(v, depth + 2);
  };

  std::visit(overloaded{
    [&](const Null&) {
      println("Null");
    },
    [&](const Unary &unary) {
      println("Unary {} ({})", op_text(unary.op), unary.op);
      dump_ast(unary.operand, depth + 1);
    },
    [&](const Deref &d) {
      println("Deref");
      dump_ast(d.operand, depth + 1);
    },
    [&](const Label &l) {
      println("Label {}", l.name);
      dump_ast(l.body, depth + 1);
    },
    [&](const CaseLabel &l) {
      println("CaseLabel");
      dump_ast(l.value, depth + 1);
      dump_ast(l.body, depth + 1);
    },
    [&](const SwitchStmt &l) {
      println("SwitchStmt");
      dump_ast(l.cond, depth + 1);
      dump_ast(l.body, depth + 1);
    },
    [&](const AddrOf &ao) {
      println("AddrOf");
      dump_ast(ao.operand, depth + 1);
    },
    [&](const AutoVar &v) {
      print("{}", v.name);
      if (v.size) {
        print("[{}]", *v.size);
      }
      println("");
    },
    [&](const AutoDecl &ad) {
      println("AutoDecl");
      for (Node *nv : ad.vars) {
        indent(depth + 1);
        dump_ast(nv);
      }
    },
    print_var_def, // VarDef
    [&](const Ternary &t) {
      println("Ternary");
      dump_ast(t.cond, depth + 1);
      dump_ast(t.then_expr, depth + 1);
      if (t.else_expr) dump_ast(t.else_expr, depth + 1);
    },
    [&](const GotoStmt &g) {
      println("Goto");
      dump_ast(g.label, depth + 1);
    },
    [&](const ReturnStmt &r) {
      println("Return");
      dump_ast(r.ret_val, depth + 1);
    },
    [&](const WhileStmt &w) {
      println("While");
      dump_ast(w.cond, depth + 1);
      dump_ast(w.body, depth + 1);
    },
    [&](const Assign &a) {
      println("{}", a.op == TokenType::Eq ? "Assignment" : to_cstr(a.op));
      dump_ast(a.target, depth + 1);
      dump_ast(a.value, depth + 1);
    },
    [&](const IncDec &id) {
      println("{}{}", (id.prefix ? "Pre" : "Post"), id.op);
      dump_ast(id.value, depth + 1);
    },
    [&](const Program &p) {
      println("Program");
      for (Node *var : p.globals) {
        print_var_def(std::get<VarDef>(*var));
      }

      for (Node *func : p.functions) {
        auto f = std::get<FunDef>(*func);
        indent(depth + 1);
        println("FunDef {}({})", f.name, join_params(f.params));
        dump_ast(f.body, depth + 2);
      }
    },
    [&](const Block &b) {
      println("Block");
      for (const Node *s : b.stmts) dump_ast(s, depth + 1);
    },
    [&](const ExtrnDecl &x) {
      print("Extrn");
      for (Node *n : x.names) print(" {}", std::get<Name>(*n).name);
      println("");
    },
    [&](const FunCall &c) {
      println("Call");
      indent(depth + 1); println("callee:");
      dump_ast(c.callee, depth + 2);
      indent(depth + 1); println("args:");
      for (const Node *a : c.args) dump_ast(a, depth + 2);
    },
    [&](const BinOp &b) {
      println("BinOp '{}'", b.op);
      dump_ast(b.lhs, depth + 1);
      dump_ast(b.rhs, depth + 1);
    },
    [&](const IfStmt &i) {
      println("If");
      dump_ast(i.cond, depth + 1);
      dump_ast(i.then_body, depth + 1);
      if (i.else_body) dump_ast(i.else_body, depth + 1);
    },
    [&](const Name &n)   { println("Name {}", n.name); },
    [&](const Number &n) { println("Number {}", n.value); },
    [&](const Char &c)   { println("Char 0x{:x}", c.value); },
    [&](const String &s) { println("String \"{}\"", s.value); },
    [&](const FunDef &f) {
      println("FunDef {}({})", f.name, join_params(f.params));
      dump_ast(f.body, depth + 1);
    },
  }, *node);
}
