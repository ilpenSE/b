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

std::unique_ptr<Codegen> make_codegen(const CompilerConfig &cfg, const Target &t,
                                      Assembler assembler, const ir::Module &mod, const ir::Scope &s);
void list_targets(FILE *f = stdout);
std::string &replace_extension(std::string &str, std::string_view ext);

struct {
  std::string_view output_file;
  std::string_view target = DEFAULT_TARGET;
  bool help, list_targets, dump_ast, emit_ir,
    emit_asm, verbose, only_compile;
} flags;

CompilerConfig cfg = {
  .c_compound_assignments = false,
  .fold_consts    = true,
  .merge_strings  = false,
  .register_alloc = true,
  .dce            = false,
  .cxx_comments   = false,
  .c_escape_char  = false,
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
    .name="c-compound-assignments", .desc="Make compound assignments like in C",
    .bind=flag::Toggle{.set=&cfg.c_compound_assignments},
  },

  {
    .name="c-escape-char", .desc="Make escape char like in C (\\)",
    .bind=flag::Toggle{.set=&cfg.c_escape_char},
  },

  {
    .name="c++-comments", .desc="Support for C++ style (//) comments",
    .bind=flag::Toggle{.set=&cfg.cxx_comments},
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

constexpr std::optional<size_t> find_target(std::string_view target)
{
  for (size_t i = 0; const auto &t : targets) {
    if (t == target) return i;
    i++;
  }
  return std::nullopt;
}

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
  auto [target, assembler] = target_specs[*find_target(DEFAULT_TARGET)];
  flags.output_file = default_output(target.os);

  {
    flag::Parser p{tbl};
    while (p.next(argc, argv)) {
      auto c = p.current;
      // Immediately extract target and set default for output file
      if (c == "--target") {
        if (p.error != flag::Error::None) {
          list_targets(stderr);
          panic("--target requires a target value!");
        }

        auto idx = find_target(flags.target);
        if (!idx) {
          list_targets(stderr);
          panic("target not found: '{}'", flags.target);
        }

        std::tie(target, assembler) = target_specs[*idx];
        flags.output_file = default_output(target.os);
      }

      if (p.error != flag::Error::None) {
        usage(stderr);
        log_err("{}: {}", c, p.error);
        panic();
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

    linker::output(flavor, flags.output_file, link_cmd);
    if (!invoke_linker(bin, link_cmd, flags.verbose)) return 1;
  }

  return ret;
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
