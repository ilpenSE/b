#pragma once

#include "types.hpp"
#include <filesystem>

namespace linker {

namespace fs = std::filesystem;

// to determine flags
enum class Flavor { Gnu, Msvc, MinGW };

struct Info {
  Os os;
  Arch arch;
  const char *cross_ld       = nullptr; // Linux, cross link from host
  const char *machine        = nullptr; // -m value for GNU ld
  const char *msvc_machine   = nullptr; // for link.exe
  const char *dynamic_linker = nullptr; // only for Linux targets
};

constexpr Info LINKERS[] = {
  {
    .os=Os::Linux,   .arch=Arch::X86_64,
    .cross_ld="x86_64-linux-gnu-ld",
    .machine="elf_x86_64",
    .dynamic_linker="/lib64/ld-linux-x86-64.so.2",
  },

  {
    .os=Os::Linux,   .arch=Arch::AARCH64,
    .cross_ld="aarch64-linux-gnu-ld",
    .machine="aarch64linux",
    .dynamic_linker="/lib/ld-linux-aarch64.so.1",
  },

  {
    .os=Os::Windows, .arch=Arch::X86_64,
    .cross_ld="x86_64-w64-mingw32-gcc",
    .machine="i386pep",
    .msvc_machine="/MACHINE:X64",
  },

  {
    .os=Os::Windows, .arch=Arch::AARCH64,
    .cross_ld="aarch64-w64-mingw32-gcc",
    .machine="arm64pe",
    .msvc_machine="/MACHINE:ARM64",
  },
};

struct Linker {
  const char *bin;
  const Info *info;
  Flavor flavor;
};

// Return linker binary and entry pair from target and host
inline Linker find(Os target_os, Arch target_arch)
{
  for (const auto &e : LINKERS) {
    if (e.os == target_os && e.arch == target_arch) {
      const bool windows = e.os == Os::Windows;

      if (HOST_OS == Os::Windows)
        return windows ? Linker{"link.exe", &e, Flavor::Msvc}
          : Linker{"ld.lld.exe", &e, Flavor::Gnu};

      if (windows) return {e.cross_ld, &e, Flavor::MinGW};

      const bool native = e.os == HOST_OS && e.arch == HOST_ARCH;
      return {native ? "ld" : e.cross_ld, &e, Flavor::Gnu};
    }
  }

  unreachable();
}

inline void output(Flavor flav, std::string_view output, std::vector<std::string> &cmdline) {
  switch (flav) {
  case Flavor::Gnu: case Flavor::MinGW: {
    cmdline.push_back("-o");
    cmdline.emplace_back(output);
  } break;
  case Flavor::Msvc: {
    cmdline.push_back("/OUT:" + std::string(output));
  } break;
  }
}

inline std::pair<std::optional<fs::path>, std::vector<fs::path>> find_crt_dir(Os os, Arch arch)
{
  std::string triple = arch == Arch::X86_64 ? "x86_64" : "aarch64";

  switch (os) {
  case Os::Linux:   triple += "-linux-gnu"; break;
  case Os::Windows: triple += "-w64-mingw32"; break;
  case Os::Darwin:  todo();
  default: break;
  }

  std::vector<fs::path> dirs;

  if (arch == HOST_ARCH && os == HOST_OS) {
    dirs.insert(dirs.end(), {"/usr/lib64", "/usr/lib"});
  }

  for (auto &p : {
    "/usr/lib/" + triple,
    "/usr/" + triple + "/lib",
    "/usr/" + triple + "/lib64",
  }) dirs.emplace_back(std::move(p));

  for (const auto &dir : dirs) {
    std::error_code ec;
    if (fs::exists(dir / "crt1.o", ec)) return {dir, dirs};
  }
  return {std::nullopt, dirs};
}

inline void msvc_args(const Info *info, const std::vector<std::string> &objs, std::vector<std::string> &cmd)
{
  cmd.insert(cmd.end(), objs.begin(), objs.end());

  cmd.insert(cmd.end(), {
    "/SUBSYSTEM:CONSOLE",
    "msvcrt.lib", "ucrt.lib", "vcruntime.lib",
    "legacy_stdio_definitions.lib", "kernel32.lib"
  });
}

inline void gnu_args(const fs::path &crt_dir, const Info *info, const std::vector<std::string> &objs, std::vector<std::string> &cmd)
{
  bool pie = true;

  cmd.insert(cmd.end(), {
    "-m", info->machine,
    "-dynamic-linker", info->dynamic_linker,
    "-z", "noexecstack",
  });

  if (pie) cmd.push_back("-pie");

  cmd.push_back((crt_dir / (pie ? "Scrt1.o" : "crt1.o")).string());
  cmd.push_back((crt_dir / "crti.o").string());

  cmd.insert(cmd.end(), objs.begin(), objs.end());

  cmd.push_back("-L" + crt_dir.string());
  cmd.push_back("-lc");

  cmd.push_back((crt_dir / "crtn.o").string());
}

} // namespace linker
