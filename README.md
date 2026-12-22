# B Compiler

> [!WARNING]
> This is a toy compiler, should not be taken seriously

- B is early-form of C programming language created by [Ken Thompson](https://en.wikipedia.org/wiki/Ken_Thompson)
- Written in [C++20](https://cppreference.com/cpp/20), build system is [CMake](https://cmake.org/)
- We follow classic B conventions as much as possible

## Quick Start

- Build the compiler:

```console
$ cmake -B build -DCMAKE_BUILD_TYPE=Release
$ cd build
$ make -j$(nproc)
```

- Build and run hello world:
```console
$ ./build/b ./examples/00_hello.b -o hello
$ ./hello
Hello, World!
```

- Checkout [examples](./examples) for further information

- Get flags you can use:
```console
$ ./build/b --help
```

## Dependencies

- Fasm as backend
- Gcc (linux) or MinGW (windows) as linker

## Editor Support

## [Emacs](https://www.gnu.org/software/emacs/)
- Copy [b-mode.el](./editors/emacs/b-mode.el) to your emacs config (`~/.emacs.d/lisp`, `~/.emacs.local/` or whatever)
- Require the mode: `(require 'b-mode)`
- You may have to load the file if it's not in load-path list: `(load-file "b-mode.el")` then require it
- It adds itself to auto mode list for files with extension `.b`

## [Vim](https://www.vim.org/) or [Neovim](https://neovim.io/)

- Copy files in `./editors/vim/` with corresponding folders to `~/.vim` if you're using vim, `~/.config/nvim` if you're using neovim.
- For example: `./editors/vim/syntax/blang.vim` goes to `~/.vim/syntax/blang.vim`
- Mode is officially called `blang` so you can set ft with vim command `:set ft=blang` manually

## Deviations

- Compound assignments are like in C. So we have `+=` instead of `=+`
- Word size is 64 bits. Because all modern computers are 64 bit.
- "Libb" (standart library of B) isn't used or implemented, using libc instead.
- Strings're terminated with `\0` (null-terminator) not `*e` (end-of-file) to interact with libc.

## Optimizations

- We support constant folding (always), string interning (`-fmerge-strings`) and register allocation (`-fregister-alloc`) for now.
- You can set optimization level to 0 or 1.

## References

- Official B Manual: https://www.nokia.com/bell-labs/about/dennis-m-ritchie/kbman.html
