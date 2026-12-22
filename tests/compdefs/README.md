Two small compilers' source trees and what their builds generated, for
`compdefs_test.cpp` and `drive/compdefs.py`: written for these tests in the
form LLVM's TableGen files and GCC's machine descriptions have, each with
RISC-V and MSP430. `@SOURCE@` in a build is the tree's folder, put in when
the tests copy it. The `.td` files are whole (llvm-tblgen reads them);
`records.txt` is what llvm-tblgen 22 prints of RISC-V's.
