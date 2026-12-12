#include "x86_64.hpp"

void X86_64Codegen::emit_op(const ir::Function &fn, const ir::Op &op)
{
  std::visit(overloaded{
    [&](const ir::None   &v) {},
    [&](const ir::Load   &v) {},
    [&](const ir::Store  &v) {},
    [&](const ir::Ret    &v) {},
    [&](const ir::AddrOf &v) {},
    [&](const ir::Jmp    &v) {},
    [&](const ir::Br     &v) {},
    [&](const ir::Call   &v) {},
    [&](const ir::Binary &v) {},
    [&](const ir::Unary  &v) {},
  }, op);
}

void X86_64Codegen::gen_func_prolog(std::string_view name)
{

}

void X86_64Codegen::gen_func_epilog(std::string_view name)
{

}
