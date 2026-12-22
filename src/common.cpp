#include "common.hpp"
#include <cstring>
#include "types.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
// POSIX
#include <spawn.h>
#include <fcntl.h>
#include <sys/wait.h>
#endif // _WIN32

extern char **environ;

bool call_cmd(bool linker, const char *program, const std::vector<std::string> &args, bool debug, bool silent)
{
#ifdef _WIN32
  std::string cmdline = "\"";
  cmdline += program;
  cmdline += '"';
  for (const auto &a : args) {
    cmdline += ' ';
    cmdline += a;
  }

  if (debug) println("Invoking {}: {}", linker ? "linker" : "backend", cmdline);

  HANDLE nul;
  if (silent) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = true;

    nul = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_WRITE,
                      &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nul == INVALID_HANDLE_VALUE) return -1;
  }

  STARTUPINFOA si{};
  si.cb         = sizeof(si);

  if (silent) {
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = nul;
    si.hStdError  = nul;
  }

  PROCESS_INFORMATION pi = {};
  BOOL ok = CreateProcessA(nullptr, cmdline.data(), nullptr, nullptr, silent, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);

  if (silent) CloseHandle(nul);
  if (!ok) {
    DWORD err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
      panic("{} '{}' not found!", linker ? "Linker" : "Backend", program);
    } else panic("CreateProcessA failed: {}", err);
  }

  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);

  return code == 0;
#else
  std::vector<char *> argv;
  argv.push_back(const_cast<char *>(program));
  for (const auto &str : args) argv.push_back(const_cast<char *>(str.data()));

  if (debug) {
    print("Invoking {}: ", linker ? "linker" : "backend");
    for (size_t i = 0; char *a : argv) {
      if (i++ != 0) print(" ");
      print("{}", a);
    }
    println("");
  }
  argv.push_back(nullptr);

  posix_spawn_file_actions_t fa;
  if (silent) {
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
  }

  pid_t pid;
  int err = posix_spawnp(&pid, program, silent ? &fa : nullptr, nullptr, argv.data(), environ);

  if (silent) posix_spawn_file_actions_destroy(&fa);

  if (err != 0) {
    if (err == ENOENT) panic("{} '{}' not found!", linker ? "Linker" : "Backend", program);
    else panic("spawn failed: {}", strerror(err));
  }

  int wstatus = 0;
  waitpid(pid, &wstatus, 0);
  if (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 0) return true;
  return false;
#endif // _WIN32
}

std::optional<File> read_entire_file(const char *file_name)
{
  FILE *f = fopen(file_name, "rb");
  if (!f) return std::nullopt;
  defer { fclose(f); };

  if (fseek(f, 0, SEEK_END) != 0) return std::nullopt;
  long lsize = ftell(f);
  if (lsize < 0) return std::nullopt;
  size_t size = (size_t)lsize;
  if (fseek(f, 0, SEEK_SET) != 0) return std::nullopt;

  std::string buffer(size + 1, '\0');
  size_t n = fread(buffer.data(), 1, size, f);
  if (n != size) return std::nullopt;
  File ret = {.name=file_name, .content=std::move(buffer)};
  ret.index_lines();
  return ret;
}

size_t write_entire_file(const std::string &name, const std::string &content)
{
  FILE *f = fopen(name.c_str(), "wb");
  if (!f) return 0;
  defer { fclose(f); };

  size_t w = fwrite(content.c_str(), 1, content.size(), f);
  if (w < content.size() && ferror(f)) return 0;
  return w;
}
