# Crash dumps from a board's flash

What `tests/flashdump_test.cpp` and `tests/drive/flashdump.py` read:

- `esp32.dump`, `esp32c3.dump`: ESP-IDF's core dump partition after an
  `abort()`, an Xtensa's and a RISC-V's, with `esp32.elf` and `esp32c3.elf`,
  the program that made each.
- `esp32-tasks.dump`: the older form, of the tasks' stacks and not an ELF.

They were recorded on real chips by Espressif, for the tests of
[esp-coredump](https://github.com/espressif/esp-coredump) (`tests/esp32`,
`tests/esp32c3`, `tests/test_apps`), under the Apache License 2.0, which is
in [LICENSE](LICENSE). `shrink.py` made these of them, and says what it changed: the ELFs
hold only what reading the dumps takes, so the SHA-256 each dump has of its
ELF, and its checksum, are written anew. The registers, stacks and memory are
as they were recorded.

Zephyr's flash images are made in the tests from `tests/zephyr`'s dumps
(recorded in QEMU), with the header its flash backend writes before one.
