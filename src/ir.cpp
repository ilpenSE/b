#include "ir.hpp"
#include "cfg.hpp"

static std::string normalize_str(const std::string &str);

std::pair<const ir::Module &, const ir::Scope &> IR::generate(const ast::Program &program)
{
  // First pass for just names
  // Because B allows implicit function calls/usage
  for (const auto &[name, fun] : program.functions) {
    auto &s = m_global.symbols[name];
    s = ir::sym::Function{};
    s.loc = fun.loc;
  }

  for (const auto &[name, var] : program.globals) {
    auto &s = m_global.symbols[name];
    s = ir::sym::Global{.is_vector=var.is_vector};
    s.loc = var.loc;
  }

  // Second pass for real implementation
  for (const auto &[_, var] : program.globals)   define_global(var);
  for (const auto &[_, fun] : program.functions) define_function(fun);

  // Third pass for DCE
  if (m_cfg.dce) {
    for (auto &[_, fn] : m_module.functions) {
      cfg::dce(fn);
    }
  }

  return {m_module, m_global};
}

void IR::define_function(const ast::FunDef &fn)
{
  ir::Function fctx;
  fctx.scope.parent = &m_global;

  for (auto &[name, loc] : fn.params) {
    if (fctx.scope.symbols.contains(name)) {
      diag_error({.loc=loc, .len=name.size()}, "duplicate parameter: '{}'", name);
      diag_note(fctx.scope.symbols[name].loc, "previous parameter here");
      continue;
    }
    auto &s = fctx.scope.symbols[name];
    s = ir::sym::Param{.slot=(int)fctx.nslots++};
    s.loc = loc;
  }
  fctx.nparams = fn.params.size();

  fctx.new_block("fn.entry");
  fctx.set_block(0);

  std::span<ast::Node *const> stmts;
  if (auto it = std::get_if<ast::Block>(fn.body)) {
    stmts = it->stmts;
  } else stmts = {&fn.body, 1};

  for (const ast::Node *stmt : stmts) {
    generate_stmt(fctx, stmt);
  }

  // validate gotos
  for (auto &[name, info] : fctx.labels) {
    if (info.used && !info.defined) {
      diag_error({.loc=info.loc, .len=name.size()}, "undefined label: '{}'", name);
    }
  }

  // finish function, implicit return to all unfinished labels
  for (size_t i = 0; i < fctx.blocks.size(); i++) {
    if (!fctx.is_terminated(i)) fctx.blocks[i].ops.push_back(ir::Ret{make_imm(0)});
  }

  m_module.functions[fn.name] = std::move(fctx);
}

void IR::generate_stmt(ir::Function &fn, const ast::Node *stmt)
{
  if (!stmt) return;

  if (stmt->is_expr()) {
    expr_operand(fn, stmt);
    return;
  }

  match(stmt,
    [&](const ast::Block &b){ for (const ast::Node *n : b.stmts) generate_stmt(fn, n); },
    [&](const ast::ExtrnDecl &ed){ fn.scope.add_extrn(ed); },
    [&](const ast::AutoDecl &ad){
      fn.scope.add_auto(ad, fn.nslots, [&](Location loc, std::string_view name) {
        diag_error({.loc=stmt->loc, .len=name.size()}, "redefition of automatic variable '{}'", name);
        diag_note({.loc=loc, .len=name.size()}, "previous definition here");
      });
    },
    [&](const ast::ReturnStmt &s) { generate_return(fn, s); },
    [&](const ast::WhileStmt &ws) { generate_whilestmt(fn, ws); },
    [&](const ast::GotoStmt &gs)  { generate_goto(fn, gs, stmt->loc); },
    [&](const ast::SwitchStmt &is){ generate_switchstmt(fn, is); },
    [&](const ast::IfStmt &is)    { generate_ifstmt(fn, is); },
    [&](const ast::CaseLabel &l)  { generate_caselabel(fn, l, stmt->loc); },
    [&](const ast::Label &l)      { generate_label(fn, l, stmt->loc); },
    [&](auto){ unreachable(); }
  );
}

void IR::generate_label(ir::Function &fn, const ast::Label &l, Location loc)
{
  ir::Label &info = fn.label_info(l.name);
  if (info.defined) {
    diag_error({.loc=loc, .len=l.name.size()}, "redefinition of label: '{}'", l.name);
    diag_note(info.loc, "previous definition here");
    return;
  }
  info.defined = true;

  auto b = info.block;
  emit_jmp_if_open(fn, b);
  fn.set_block(b);
  generate_stmt(fn, l.body);
}

void IR::generate_goto(ir::Function &fn, const ast::GotoStmt &s, Location loc)
{
  if (!holds<ast::Name>(*s.label)) {
    diag_error(loc, "computed goto not supported");
    return;
  }
  auto name = std::get<ast::Name>(*s.label).name;
  ir::Label &info = fn.label_info(name);

  if (!info.used) {
    info.used = true;
    info.loc = loc;
  }

  emit_jmp(fn, info.block);
  fn.set_block(fn.new_block("after.goto"));
}

void IR::generate_caselabel(ir::Function &fn, const ast::CaseLabel &s, Location loc)
{
  if (fn.switches.empty()) {
    diag_error(loc, "case outside switch");
    return;
  }
  auto &sc = fn.switches.back();

  auto fuck_cpp = const_operand(fn.scope, s.value);
  if (!fuck_cpp) return;
  auto v = std::get_if<ir::operand::Imm>(&*fuck_cpp);
  if (!v) {
    diag_error(loc, "case only accepts constants (number or char literal)");
    return;
  }
  auto imm = v->imm;

  if (sc.cases.contains(imm)) {
    diag_error(s.value->loc, "duplicate case");
    diag_note(sc.cases[imm].loc, "previous case here");
    return;
  }

  auto b = fn.new_block("case");
  emit_jmp_if_open(fn, b);
  fn.set_block(b);
  sc.cases[imm] = {.idx=b, .loc=s.value->loc};
  generate_stmt(fn, s.body);
}

void IR::generate_switchstmt(ir::Function &fn, const ast::SwitchStmt &s)
{
  auto cond = expr_operand(fn, s.cond);
  if (!cond) return;

  auto dispatch_b = fn.new_block("switch.dispatch");
  auto body_b     = fn.new_block("switch.body");
  auto end_b      = fn.new_block("switch.end");

  emit_jmp(fn, dispatch_b);
  fn.switches.push_back({.end_b={end_b}});
  fn.set_block(body_b);
  generate_stmt(fn, s.body);
  emit_jmp_if_open(fn, end_b);
  ir::Switch ctx = std::move(fn.switches.back());
  fn.switches.pop_back();

  fn.set_block(dispatch_b);
  for (auto &[val, casee] : ctx.cases) {
    auto next = fn.new_block("switch.next");
    auto c = emit_binop(fn, ir::BinOp::Eq, *cond, make_imm(val));
    emit_br(fn, c, casee.idx, next);
    fn.set_block(next);
  }
  emit_jmp(fn, end_b);
  fn.set_block(end_b);
}

void IR::generate_whilestmt(ir::Function &fn, const ast::WhileStmt &ws)
{
  auto cond_b = fn.new_block("while.cond");
  auto body_b = fn.new_block("while.body");
  auto end_b = fn.new_block("while.end");

  emit_jmp_if_open(fn, cond_b);
  fn.set_block(cond_b);

  auto condition = expr_operand(fn, ws.cond);
  if (!condition) return;

  emit_br(fn, *condition, body_b, end_b);

  fn.set_block(body_b);
  generate_stmt(fn, ws.body);
  emit_jmp_if_open(fn, cond_b);

  fn.set_block(end_b);
}

void IR::generate_ifstmt(ir::Function &fn, const ast::IfStmt &s)
{
  auto on = [&](const ast::Node *n){
    generate_stmt(fn, n);
  };
  generate_conditional(fn, s.cond, s.then_body, s.else_body, on, on);
}

void IR::generate_ternary(ir::Function &fn, const ast::Ternary &t, ir::operand::Slt &out)
{
  auto on = [&](const ast::Node *n){
    auto res = expr_operand(fn, n);
    if (!res) return;
    emit_store(fn, out, *res);
  };
  generate_conditional(fn, t.cond, t.then_expr, t.else_expr, on, on);
}

void IR::generate_return(ir::Function &fn, const ast::ReturnStmt &retstmt)
{
  auto operand = retstmt.ret_val ? expr_operand(fn, retstmt.ret_val) : make_imm(0);
  if (!operand) return;
  emit_ret(fn, *operand);
  fn.set_block(fn.new_block("fn.unreachable"));
}

void IR::define_global(const ast::VarDef &vd)
{
  if (m_module.globals.contains(vd.name)) {
    diag_error(vd.loc, "redefinition of global variable '{}'", vd.name);
    diag_note(m_module.globals[vd.name].loc, "previous definition here");
    return;
  }

  ir::GlobalData data;
  data.loc = vd.loc;
  data.is_vector = vd.is_vector;

  for (ast::Node *n : vd.values) {
    auto c = const_operand(m_global, n);
    if (c) data.inits.push_back(*c);
  }

  if (!vd.is_vector) { // x
    data.words = std::max<int>(1, vd.values.size());
  } else if (vd.size) { // x[NUMBER]
    data.words = *vd.size;
    if (vd.values.size() > data.words) {
      diag_error(vd.values[0]->loc, "too many initializers ({}) for vector with explicit size: {}", vd.values.size(), data.words);
      data.words = vd.values.size();
    }
  } else { // x[]
    data.words = vd.values.size();
  }

  m_module.globals[vd.name] = std::move(data);
}

ir::PlaceOpt IR::lvalue_operand(ir::Function &fn, const ast::Node *n)
{
  return match<ir::PlaceOpt>(n,
    [&](ast::Name id) -> ir::PlaceOpt {
      auto s = fn.scope.lookup(id.name);
      if (!s) {
        diag_error({.loc=n->loc, .len=id.name.size()}, "undeclared identifier: '{}'", id.name);
        return std::nullopt;
      }

       return match<ir::PlaceOpt>(*s,
         [&](const ir::sym::Auto  &v)  { return ir::operand::Slt{v.slot}; },
         [&](const ir::sym::Param &v)  { return ir::operand::Slt{v.slot}; },
         [&](const ir::sym::Global &v) { return ir::operand::Glb{v.is_vector, id.name}; },
         [&](const ir::sym::Extrn &v) -> ir::PlaceOpt {
           auto g = m_global.lookup(id.name);
           if (g) {
             if (auto it = std::get_if<ir::sym::Global>(&*g); it) {
               return ir::operand::Glb{it->is_vector, id.name};
             }
           }
           return ir::operand::Lbl{id.name};
         },
         [&](const ir::sym::Function &){
           diag_error({.loc=n->loc, .len=id.name.size()}, "cannot take lvalue of function: '{}'", id.name);
           return std::nullopt;
         }
       );
     },
     [&](ast::Index d) -> ir::PlaceOpt {
      auto base = expr_operand(fn, d.base);
      if (!base) return std::nullopt;
      auto idx = expr_operand(fn, d.idx);
      if (!idx) return std::nullopt;

      // Word size is 8 bytes, [] indexes by words:
      ir::Operand off;
      if (auto *c = std::get_if<ir::operand::Imm>(&*idx))
        off = make_imm(c->imm * 8);
      else
        off = emit_binop(fn, ir::BinOp::Mult, *idx, make_imm(8));

      auto addr = emit_binop(fn, ir::BinOp::Add, *base, off);
      return ir::operand::Ptr{std::get<ir::operand::Reg>(addr)};
     },
     [&](ast::Deref d) -> ir::PlaceOpt {
       auto res = expr_operand(fn, d.operand);
       if (!res) return std::nullopt;
       auto *imm = std::get_if<ir::operand::Imm>(&*res);
       auto *reg = std::get_if<ir::operand::Reg>(&*res);

       if (!imm && !reg) {
         diag_error(n->loc, "only dereference constants, variables (auto/global) or vectors");
         return std::nullopt;
       }
       return ir::operand::Ptr{imm ? std::get<ir::operand::Reg>(emit_load(fn, *imm)) : *reg};
     },
     [&](auto) -> ir::PlaceOpt {
       diag_error(n->loc, "lvalue required");
       return std::nullopt;
     }
    );
}

ir::OperandOpt IR::expr_operand(ir::Function &fn, const ast::Node *n)
{
  return match(n,
    [&](const ast::FunCall &fc) -> ir::OperandOpt {
      std::vector<ir::Operand> args;
      for (const ast::Node *n : fc.args) {
        auto operand = expr_operand(fn, n);
        if (operand) args.push_back(*operand);
      }

      auto *callee = std::get_if<ast::Name>(fc.callee);

      if (!callee) {
        diag_error(fc.callee->loc, "only functions can be called");
        return std::nullopt;
      }

      auto symbol = fn.scope.lookup(callee->name);

      if (!symbol) {
        diag_error({.loc=fc.callee->loc, .len=callee->name.size()}, "undefined function: '{}'", callee->name);
        return std::nullopt;
      }

      if (!holds_one_of<ir::sym::Function, ir::sym::Extrn>(*symbol)) {
        diag_error({.loc=fc.callee->loc, .len=callee->name.size()}, "'{}' is not a function", callee->name);
        diag_note(symbol->loc, "previous definition here");
        return std::nullopt;
      }

      return emit_func(fn, {callee->name}, std::move(args));
    },
    [&](const ast::Ternary &t)  -> ir::OperandOpt {
      ir::operand::Slt slot = {fn.nslots++};
      generate_ternary(fn, t, slot);
      return emit_load(fn, slot);
    },
    [&](const ast::Unary &u) -> ir::OperandOpt {
      auto operand = expr_operand(fn, u.operand);
      if (!operand) return std::nullopt;
      return emit_unary(fn, ir::unary_op_of(u.op), *operand);
    },
    [&](const ast::BinOp &bo) -> ir::OperandOpt {
      auto lhs = expr_operand(fn, bo.lhs);
      if (!lhs) return std::nullopt;
      auto rhs = expr_operand(fn, bo.rhs);
      if (!rhs) return std::nullopt;

      auto op = ir::binop_of(bo.op);
      if (op == ir::BinOp::Shl || op == ir::BinOp::Shr) {
        if (!holds<ir::operand::Imm>(*rhs)) {
          diag_warning(bo.rhs->loc, "right operand of shift operator isn't constant, result may be unexpected");
        }
      }

      return emit_binop(fn, op, *lhs, *rhs);
    },
    [&](const ast::IncDec &id) -> ir::OperandOpt {
      auto loc = lvalue_operand(fn, id.value);
      if (!loc) return std::nullopt;
      auto old = emit_load(fn, *loc);
      auto neu = emit_binop(fn, ir::binop_of(id.op), old, make_imm(1));
      emit_store(fn, *loc, neu);
      return id.prefix ? neu : old;
    },
    [&](const ast::Assign &as) -> ir::OperandOpt {
      auto lhs = lvalue_operand(fn, as.target);
      if (!lhs) return std::nullopt;

      ir::Operand val;
      if (as.op == TokenType::Eq) {
        auto opt = expr_operand(fn, as.value);
        if (!opt) return std::nullopt;
        val = std::move(*opt);
      } else {
        auto old = emit_load(fn, *lhs);
        auto rhs = expr_operand(fn, as.value);
        if (!rhs) return std::nullopt;
        val = emit_binop(fn, ir::binop_of(as.op), old, *rhs);
      }

      emit_store(fn, *lhs, val);
      return val;
    },
    [&](one_of<ast::Deref, ast::Index> auto const &) -> ir::OperandOpt {
      auto loc = lvalue_operand(fn, n);
      if (!loc) return std::nullopt;
      return emit_load(fn, *loc);
    },
    [&](const ast::AddrOf &ao) -> ir::OperandOpt {
      auto loc = lvalue_operand(fn, ao.operand);
      if (!loc) return std::nullopt;
      if (auto *p = std::get_if<ir::operand::Ptr>(&*loc)) {
        return p->reg;
      }
      return emit_addrof(fn, *loc);
    },
    [&](const ast::Name &ident) -> ir::OperandOpt {
      auto name = ident.name;

      auto s = fn.scope.lookup(name);
      if (!s) {
        diag_error({.loc=n->loc, .len=name.size()}, "undeclared identifier: '{}'", name);
        return std::nullopt;
      }

      return match<ir::OperandOpt>(*s,
        [&](one_of<ir::sym::Extrn, ir::sym::Function> auto const &) {
          return emit_addrof(fn, ir::operand::Lbl{name});
        },
        [&](const ir::sym::Auto &v) {
          if (v.size) return emit_addrof(fn, ir::operand::Slt{v.slot + (int)v.size - 1});
          else return emit_load(fn, ir::operand::Slt{v.slot});
        },
        [&](const ir::sym::Param &v) {
          ir::operand::Slt slot = {v.slot};
          return emit_load(fn, slot);
        },
        [&](const ir::sym::Global &v) {
          ir::operand::Glb g = {v.is_vector, name};
          return v.is_vector ? emit_addrof(fn, g) : emit_load(fn, g);
        }
      );
    },
    [&](const auto&) -> ir::OperandOpt {
      return const_operand(fn.scope, n);
    }
  );
}

ir::OperandOpt IR::const_operand(const ir::Scope &scope, const ast::Node *n)
{
  return match<ir::OperandOpt>(n,
    [&](ast::Number num)        -> ir::OperandOpt { return make_imm(num.value); },
    [&](ast::Char ch)           -> ir::OperandOpt { return make_imm(ch.value); },
    [&](const ast::String &str) -> ir::OperandOpt { return make_str(str.value); },
    [&](ast::Name ident) -> ir::OperandOpt {
      auto name = ident.name;
      auto s = scope.lookup(name);
      if (s) {
        auto it = std::get_if<ir::sym::Global>(&*s);
        if (!it) {
          diag_error(n->loc, "expression is not constant");
          return std::nullopt;
        }
        return ir::operand::Glb{it->is_vector, name};
      } else {
        diag_error({.loc=n->loc, .len=name.size()}, "undeclared identifier: '{}'", name);
        return std::nullopt;
      }
    },
    [&](const auto &) -> ir::OperandOpt {
      diag_error(n->loc, "must be constant");
      return std::nullopt;
    }
  );
}

ir::Operand IR::make_str(const std::string &str)
{
  int i = 0;
  bool found = false;

  if (m_cfg.merge_strings) {
    if (auto it = std::ranges::find(m_module.strings, str); it != m_module.strings.end()) {
      i = it - m_module.strings.begin();
      found = true;
    } else m_module.strings.push_back(str);
  } else m_module.strings.push_back(str);

  return ir::operand::Str{found ? i : (int)m_module.strings.size() - 1};
}

// Convert IR into human-readable language
// Function, global and string names start with $
// Register(Reg)/Memory(Slt) names start with % and following letter 'r' if register, 'm' if memory
// Immediates have prefix #
// Labels prefixed with .L
// TODO: Write BNF of this language and make a parser for it
std::string ir::Module::to_string(size_t indentation) const
{
  std::string result;
  static auto ap = [&]<typename... Args>(std::format_string<Args...> fmt, Args &&...args) {
    format_append(result, fmt, std::forward<Args>(args)...);
  };

  auto indent = [&](){ result.append(indentation, ' '); };

  for (auto &[name, data] : globals) {
    ap("$global {}", name);

    if (data.is_vector) {
      ap("[{}]", data.words);
    }

    result += " = ";
    for (size_t i = 0; i < data.words; i++) {
      if (i != 0) result += ", ";
      if (i < data.inits.size()) {
        result += data.inits[i].to_string();
      } else {
        result += "#0";
      }
    }
    result += "\n";
  }

  result += "\n";
  for (auto &[name, ctx] : functions) {
    ap("function ${}(#{}):\n", name, ctx.nparams);
    for (size_t i = 0; auto &block : ctx.blocks) {
      ap(".L{}: // {}\n", i, block.label);
      for (auto &op : block.ops) {
        indent();

        match(op,
          [&](const None   &v) {},
          [&](const Load   &v) {
            ap("ldr {}, {}", v.dst, v.src.to_string());
          },
          [&](const Store  &v) {
            ap("str {}, {}", v.dst.to_string(), v.src.to_string());
          },
          [&](const Ret    &v) {
            ap("ret {}", v.value.to_string());
          },
          [&](const AddrOf &v) {
            ap("lea {}, {}", v.dst, v.value.to_string());
          },
          [&](const Jmp    &v) {
            ap("jmp {}", v.block);
          },
          [&](const Br     &v) {
            ap("br {}, {}, {}", v.cond.to_string(), v.then_b, v.else_b);
          },
          [&](const Call   &v) {
            ap("call {}, ${}(", v.retval, v.callee.name);
            for (bool first = true; auto &a : v.args) {
              if (!first) result += ", ";
              ap("{}", a.to_string());
              first = false;
            }
            result += ")";
          },
          [&](const Binary &v) {
            ap("bin{} {}, {}, {}", v.type, v.dst, v.lhs.to_string(), v.rhs.to_string());
          },
          [&](const Unary  &v) {
            ap("una{} {}, {}", v.type, v.dst, v.value.to_string());
          }
        );

        result += "\n";
      }
      i++;
    }
    result += "\n";
  }

  result += "\nrodata:\n";
  for (size_t i = 0; auto &str : strings) {
    indent();
    ap("$str{}: '{}'\n", i, normalize_str(str));
    i++;
  }

  return result;
}

static std::string normalize_str(const std::string &str)
{
  std::string r{};

  for (char c : str) {
    switch (c) {
    case '\0':   r += "\\0"; break;
    case '\x04': r += "\\e"; break;
    case '\t':   r += "\\t"; break;
    case '\n':   r += "\\n"; break;
    case '\'':   r += "\\'"; break;
    case '\\':   r += "\\\\"; break;
    default: r += c;
    }
  }

  return r;
}
