# B Compiler

- NOTE: It's NOT finished!!!
- B is early-form of C programming language created by Ken Thompson.
- Written in C++20, build system is CMake.
- We follow classic B conventions as much as possible.
- This is a toy compiler, should not be taken seriously.

## Deviations

- Compound assignments are like in C. So we have `+=` instead of `=+`
- Word size is 64 bits. Because all modern computers are 64 bit.
- Strings're terminated with `\0` (null-terminator) not `*e` (end-of-file) to interact with libc.

## References
- B Manual: https://www.nokia.com/bell-labs/about/dennis-m-ritchie/kbman.html
