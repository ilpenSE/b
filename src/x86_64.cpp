#include "x86_64.hpp"

void X86_64Codegen::gen_func_prolog(std::string_view name)
{

}

void X86_64Codegen::gen_func_epilog(std::string_view name)
{

}

void X86_64Codegen::gen_None(const Function &fn, const Instr &instr) { todo("None"); }
void X86_64Codegen::gen_Load(const Function &fn, const Instr &instr) { todo("Load"); }
void X86_64Codegen::gen_Store(const Function &fn, const Instr &instr) { todo("Store"); }
void X86_64Codegen::gen_Call(const Function &fn, const Instr &instr) { todo("Call"); }
void X86_64Codegen::gen_Ret(const Function &fn, const Instr &instr) { todo("Ret"); }
void X86_64Codegen::gen_AddrOf(const Function &fn, const Instr &instr) { todo("AddrOf"); }
void X86_64Codegen::gen_Add(const Function &fn, const Instr &instr) { todo("Add"); }
void X86_64Codegen::gen_Sub(const Function &fn, const Instr &instr) { todo("Sub"); }
void X86_64Codegen::gen_Mult(const Function &fn, const Instr &instr) { todo("Mult"); }
void X86_64Codegen::gen_Div(const Function &fn, const Instr &instr) { todo("Div"); }
void X86_64Codegen::gen_Mod(const Function &fn, const Instr &instr) { todo("Mod"); }
void X86_64Codegen::gen_And(const Function &fn, const Instr &instr) { todo("And"); }
void X86_64Codegen::gen_Or(const Function &fn, const Instr &instr) { todo("Or"); }
void X86_64Codegen::gen_Shl(const Function &fn, const Instr &instr) { todo("Shl"); }
void X86_64Codegen::gen_Shr(const Function &fn, const Instr &instr) { todo("Shr"); }
void X86_64Codegen::gen_Not(const Function &fn, const Instr &instr) { todo("Not"); }
void X86_64Codegen::gen_Neg(const Function &fn, const Instr &instr) { todo("Neg"); }
void X86_64Codegen::gen_Jmp(const Function &fn, const Instr &instr) { todo("Jmp"); }
void X86_64Codegen::gen_Gt(const Function &fn, const Instr &instr) { todo("Gt"); }
void X86_64Codegen::gen_Ge(const Function &fn, const Instr &instr) { todo("Ge"); }
void X86_64Codegen::gen_Lt(const Function &fn, const Instr &instr) { todo("Lt"); }
void X86_64Codegen::gen_Le(const Function &fn, const Instr &instr) { todo("Le"); }
void X86_64Codegen::gen_Eq(const Function &fn, const Instr &instr) { todo("Eq"); }
void X86_64Codegen::gen_NotEq(const Function &fn, const Instr &instr) { todo("NotEq"); }
void X86_64Codegen::gen_Br(const Function &fn, const Instr &instr) { todo("Br"); }
