# station

A weather station: a sensor board, an FPGA that takes its serial line, and
the program that reads it.

| Folder | What it is |
|---|---|
| `src/` | the reader on this computer |
| `firmware/` | an STM32 that samples the sensors |
| `rtl/` | a Basys 3 that receives the samples |
| `kernels/` | a year of samples smoothed on a GPU |
