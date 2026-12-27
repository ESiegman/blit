// The boards (fpgaboards.hpp), a block of lines each. A line is a word and
// what it says:
//   board NAME          starts a board; `like NAME` copies one above it first
//   family, part        xilinx7, ice40, ecp5, gowin or intel, and the part
//   file, match         its constraint file's name; what files and comments call it
//   from                whose file the pins were taken from
//   pnr, pack           nextpnr's options for the part, and the packer's
//   load, note          run.json's "flash" object; what to know before loading
//   clock MHZ PIN       (hfosc for the FPGA's own oscillator)
//   sw led btn cross    a bus, bit 0 first (cross: buttons, centre up left right down)
//   seg an dp hex       a scanned display; a digit with its own segments, right first
//   uart RX TX          into the FPGA, out of it
//   vga_r vga_g vga_b, vga_sync HS VS, pmod NAME PINS, xdc LINE
//   io VOLTS            the pins' voltage from here on (33 to begin with)
//   usb IDS WORDS       shown on USB by a product string of its own
//   jtag IDS CHIP       behind a cable others have, with this FPGA on it
//   sold N, cable NAME  Digilent's number for it; openFPGALoader's cable
// A bus starting with ~ is lit or pressed at 0. A pin "T8:18" is at 1.8 V.
#include "fpgaboards.hpp"

namespace blit {

// The pins are from Digilent's master XDC files, LiteX's litex-boards and
// amaranth-boards (both BSD-2-Clause), and the makers' own examples, as each
// board's `from` says; the USB product strings from apio's board list
// (FPGAwars/apio-definitions, GPL-3.0); the loaders' names and the FPGAs'
// from openFPGALoader v1.2.0 (src/board.hpp, src/part.hpp).
const char* const kFpgaBoardData = R"(
# Digilent's

board Basys 3
family xilinx7
part xc7a35tcpg236-1
file basys3
match basys
from Digilent's master file
load {"tool": "openfpgaloader", "board": "basys3"}
jtag 0403:6010 xc7a35
cable digilent
sold 183
clock 100 W5
sw V17 V16 W16 W17 W15 V15 W14 W13 V2 T3 T2 R3 W2 U1 T1 R2
led U16 E19 U19 V19 W18 U15 U14 V14 V13 V3 W3 U3 P3 N3 P1 L1
cross U18 T18 W19 T17 U17
seg W7 W6 U8 V8 U5 V5 U7
dp V7
an U2 U4 V4 W4
uart B18 A18
vga_r G19 H19 J19 N19
vga_g J17 H17 G17 D17
vga_b N18 L18 K18 J18
vga_sync P19 R19
pmod JA J1 L2 J2 G2 H1 K2 H2 G3

board Nexys A7-100T
family xilinx7
part xc7a100tcsg324-1
file nexys_a7
match nexys nexys4ddr
from Digilent's master file
load {"tool": "openfpgaloader", "board": "nexys_a7_100"}
jtag 0403:6010 xc7a100
cable digilent
sold 292
clock 100 E3
sw J15 L16 M13 R15 R17 T18 U18 R13 T8:18 U8:18 R16 T13 H6 U12 U11 V10
led H17 K15 J13 N14 R18 V17 U17 U16 V16 T15 U14 T16 V15 V14 V12 V11
cross N17 M18 P17 M17 P18
seg T10 R10 K16 K13 P15 T11 L18
dp H15
an J17 J18 T9 J14 P14 T14 K2 U13
uart C4 D4
vga_r A3 B4 C5 A4
vga_g C6 A5 B6 A6
vga_b B7 C7 D7 D8
vga_sync B11 B12
pmod JA C17 D18 E18 G17 D17 E17 F18 G18

board Nexys A7-50T
like Nexys A7-100T
part xc7a50ticsg324-1L
load {"tool": "openfpgaloader", "board": "nexys_a7_50"}
jtag 0403:6010 xc7a50t

board Nexys Video
family xilinx7
part xc7a200tsbg484-1
file nexys_video
match nexysvideo
from Digilent's master file
load {"tool": "openfpgaloader", "board": "nexysVideo"}
jtag 0403:6010 xc7a200
cable digilent_b
sold 316
clock 100 R4
io 12
sw E22 F21 G21 G22 H17 J16 K13 M17
cross B22 F15 C22 D14 D22
io 25
led T14 T15 T16 U16 V15 W16 W15 Y13
io 33
uart V18 AA19
pmod JA AB22 AB21 AB20 AB18 Y21 AA21 AA20 AA18

board Arty A7-35T
family xilinx7
part xc7a35ticsg324-1L
file arty_a7
match arty
from Digilent's master file
load {"tool": "openfpgaloader", "board": "arty_a7_35t"}
jtag 0403:6010 xc7a35
cable digilent
sold 319
clock 100 E3
sw A8 C11 C10 A10
led H5 J5 T9 T10
btn D9 C9 B9 B8
uart A9 D10
pmod JA G13 B11 A11 D12 D13 B18 A18 K16

board Arty A7-100T
like Arty A7-35T
part xc7a100tcsg324-1
load {"tool": "openfpgaloader", "board": "arty_a7_100t"}
jtag 0403:6010 xc7a100

board Arty S7-50
family xilinx7
part xc7s50csga324-1
file arty_s7
match artys7
from Digilent's master file
load {"tool": "openfpgaloader", "board": "arty_s7_50"}
jtag 0403:6010 xc7s50
cable digilent
sold 352
clock 12 F14
sw H14 H18 G18 M5:SSTL135
led E18 F13 E13 H15
btn G15 K16 J16 H13
uart V12 R12
pmod JA L17 L18 M14 N14 M16 M17 M18 N18
xdc set_property INTERNAL_VREF 0.675 [get_iobanks 34]

board Arty S7-25
like Arty S7-50
part xc7s25csga324-1
load {"tool": "openfpgaloader", "board": "arty_s7_25"}
jtag 0403:6010 xc7s25

board Arty Z7-20
family xilinx7
part xc7z020clg400-1
file arty_z7
match artyz7
from Digilent's master file
load {"tool": "openfpgaloader", "board": "arty_z7_20"}
jtag 0403:6010 xc7z020
cable digilent
sold 346
clock 125 H16
sw M20 M19
led R14 P14 N16 M14
btn D19 D20 L20 L19
pmod JA Y18 Y19 Y16 Y17 U18 U19 W18 W19

board Arty Z7-10
like Arty Z7-20
part xc7z010clg400-1
load {"tool": "openfpgaloader", "board": "arty_z7_10"}
jtag 0403:6010 xc7z010

board Cmod A7-35T
family xilinx7
part xc7a35tcpg236-1
file cmod_a7
match cmod
from Digilent's master file
load {"tool": "openfpgaloader", "board": "cmoda7_35t"}
jtag 0403:6010 xc7a35
cable digilent
sold 328
clock 12 L17
led A17 C16
btn A18 B18
uart J17 J18
pmod JA G17 G19 N18 L18 H17 H19 J19 K18

board Cmod A7-15T
like Cmod A7-35T
part xc7a15tcpg236-1
load {"tool": "openfpgaloader", "board": "cmoda7_15t"}
jtag 0403:6010 xc7a15

board Cmod S7
family xilinx7
part xc7s25csga225-1
file cmod_s7
match cmods7
from Digilent's master file
load {"tool": "openfpgaloader", "board": "cmod_s7"}
jtag 0403:6010 xc7s25
cable digilent
sold 376
clock 12 M9
led E2 K1 J1 E1
btn D2 D1
uart K15 L12
pmod JA J2 H2 H4 F3 H3 H1 G1 F4

board Cora Z7-10
family xilinx7
part xc7z010clg400-1
file cora_z7
match cora
from Digilent's master file (the LEDs are the two RGB ones: red, green and blue of each)
load {"tool": "openfpgaloader", "cable": "digilent"}
jtag 0403:6010 xc7z010
cable digilent
clock 125 H16
led N15 G17 L15 M15 L14 G14
btn D20 D19
pmod JA Y18 Y19 Y16 Y17 U18 U19 W18 W19

board Cora Z7-07S
like Cora Z7-10
part xc7z007sclg400-1
jtag 0403:6010 xc7z007s

board Zybo Z7-20
family xilinx7
part xc7z020clg400-1
file zybo_z7
match zyboz7
from Digilent's master file
load {"tool": "openfpgaloader", "board": "zybo_z7_20"}
jtag 0403:6010 xc7z020
cable digilent
sold 351
clock 125 K17
sw G15 P15 W13 T16
led M14 M15 G14 D18
btn K18 P16 K19 Y16
pmod JB V8 W8 U7 V7 Y7 Y6 V6 W6

board Zybo Z7-10
like Zybo Z7-20
part xc7z010clg400-1
load {"tool": "openfpgaloader", "board": "zybo_z7_10"}
jtag 0403:6010 xc7z010

board ZedBoard
family xilinx7
part xc7z020clg484-1
file zedboard
match zedboard
from Digilent's master file
load {"tool": "openfpgaloader", "board": "zedboard"}
jtag 0403:6014 xc7z020
cable digilent_hs2
clock 100 Y9
io 18
sw F22 G22 H22 F21 H19 H18 H17 M15
cross P16 T18 N15 R18 R16
io 33
led T22 T21 U22 U21 V22 W22 U19 U14
vga_r V20 U20 V19 V18
vga_g AB22 AA22 AB21 AA21
vga_b Y21 Y20 AB20 AB19
vga_sync AA19 Y19
pmod JA Y11 AA11 Y10 AA9 AB11 AB10 AB9 AA8

# AMD's parts on other makers' boards

board PYNQ-Z2
family xilinx7
part xc7z020clg400-1
file pynq_z2
match pynqz2
from litex-boards (tul_pynq_z2)
load {"tool": "openfpgaloader", "board": "pynq_z2"}
jtag 0403:6010 xc7z020
clock 125 H16
sw M20 M19
led R14 P14 N16 M14
btn D19 D20 L20 L19
pmod PMODA Y18 Y19 Y16 Y17 U18 U19 W18 W19

board PYNQ-Z1
like PYNQ-Z2
file pynq_z1
match pynqz1
from litex-boards (digilent_pynq_z1)
load {"tool": "openfpgaloader", "board": "pynq_z1"}
cable digilent

board Alchitry Au
family xilinx7
part xc7a35tftg256-1
file alchitry_au
match alchitryau
from litex-boards (alchitry_au)
load {"tool": "openfpgaloader", "board": "alchitry_au"}
jtag 0403:6010 xc7a35
usb 0403:6010 Alchitry Au
clock 100 N14
led K13 K12 L14 L13 M16 M14 M12 N16
uart P15 P16

board Alchitry Au+
like Alchitry Au
match alchitryauplus
part xc7a100tftg256-2
load {"tool": "openfpgaloader", "board": "alchitry_au_plus"}
jtag 0403:6010 xc7a100

board Mimas A7
family xilinx7
part xc7a50tfgg484-1
file mimas_a7
match mimasa7
from litex-boards (numato_mimas_a7)
load {"tool": "openfpgaloader", "board": "mimas_a7"}
usb 2a19:1009
clock 100 H4
led K17 J17 L14 L15 L16 K16 M15 M16
uart Y22 Y21

# Lattice's iCE40

board iCEBreaker
family ice40
part iCE40UP5K-SG48
file icebreaker
match icebreaker
from its maker's icebreaker.pcf
pnr --up5k --package sg48
load {"tool": "iceprog", "sram": false}
usb 0403:6010 iCEBreaker
clock 12 35
led ~ 11 37
btn ~ 10
uart 6 9
pmod PMOD1A 4 2 47 45 3 48 46 44

board iCEBreaker Bitsy
family ice40
part iCE40UP5K-SG48
file icebreaker_bitsy
match icebreakerbitsy bitsy
from litex-boards (icebreaker_bitsy, v1)
pnr --up5k --package sg48
load {"tool": "openfpgaloader", "board": "icebreaker-bitsy", "sram": false}
note It is loaded through its DFU bootloader: hold its button while plugging it in.
usb 1d50:6146 iCEBreaker bitsy
clock 12 35
led ~ 25 6
btn ~ 2

board iCEstick
family ice40
part iCE40HX1K-TQ144
file icestick
match icestick
from amaranth-boards (icestick)
pnr --hx1k --package tq144
load {"tool": "iceprog", "sram": false}
usb 0403:6010 Lattice FTUSB Interface Cable
clock 12 21
led 99 98 97 96 95
uart 9 8
pmod J2 78 79 80 81 87 88 90 91

board iCE40-HX8K Breakout
family ice40
part iCE40HX8K-CT256
file ice40_hx8k_b_evn
match ice40hx8kbevn ice40hx8k hx8kbevn
from amaranth-boards (ice40_hx8k_b_evn)
pnr --hx8k --package ct256
load {"tool": "iceprog", "sram": false}
usb 0403:6010 Lattice FTUSB Interface Cable
clock 12 J3
led C3 B3 C4 C5 A1 A2 B4 B5
uart B10 B12

board iCE40 UltraPlus Breakout
family ice40
part iCE40UP5K-SG48
file ice40_up5k_b_evn
match ice40up5kbevn ice40up5k up5kbevn
from litex-boards (lattice_ice40up5k_evn)
pnr --up5k --package sg48
load {"tool": "iceprog", "sram": false}
usb 0403:6010 Lattice iCE40UP5K Breakout
clock 12 35
led ~ 41 40 39
sw ~ 23 25 34 43

board TinyFPGA BX
family ice40
part iCE40LP8K-CM81
file tinyfpga_bx
match tinyfpgabx
from its maker's pins.pcf
pnr --lp8k --package cm81
load {"tool": "tinyprog"}
note It is loaded through its own bootloader: press its reset button first if a design is running.
usb 1d50:6130
clock 16 B2
led B3

board Alhambra II
family ice40
part iCE40HX4K-TQ144
file alhambra_ii
match alhambraii alhambra2
from icestudio's alhambra-ii pinout
pnr --hx8k --package tq144:4k
load {"tool": "openfpgaloader", "board": "ice40_generic", "sram": false}
usb 0403:6010 Alhambra II
clock 12 49
led 45 44 43 42 41 39 38 37
btn 34 33
uart 62 61

board Go Board
family ice40
part iCE40HX1K-VQ100
file go_board
match goboard nandlandgo
from amaranth-boards (nandland_go)
pnr --hx1k --package vq100
load {"tool": "iceprog", "sram": false}
clock 25 15
led 56 57 59 60
btn 53 51 54 52
hex 100 99 97 95 94 8 96
hex 3 4 93 91 90 1 2
uart 73 74
vga_r 36 37 40
vga_g 29 30 33
vga_b 28 41 42
vga_sync 26 27
pmod PMOD 65 64 63 62 78 79 80 81

board Fomu
family ice40
part iCE40UP5K-UWG30
file fomu
match fomu
from its maker's fomu-pvt.pcf, and litex-boards (kosagi_fomu_pvt)
pnr --up5k --package uwg30
load {"tool": "openfpgaloader", "board": "fomu", "sram": false}
note It is loaded through its bootloader, which runs when it is plugged in: unplug it and plug it in again to load another design.
usb 1209:5bf0
clock 48 F4
led ~ A5

board iCESugar
family ice40
part iCE40UP5K-SG48
file icesugar
match icesugar
from its maker's io.pcf
pnr --up5k --package sg48
load {"tool": "icesprog"}
usb 1d50:602b
clock 12 35
led ~ 40 41 39
sw 18 19 20 21
uart 4 6

board UPduino 3
family ice40
part iCE40UP5K-SG48
file upduino
match upduino
from its maker's upduino.pcf
pnr --up5k --package sg48
load {"tool": "iceprog", "sram": false}
usb 0403:6014 UPduino v3
clock 12 hfosc
led ~ 41 39 40

board pico-ice
family ice40
part iCE40UP5K-SG48
file pico_ice
match picoice
from apio's pico-ice example
pnr --up5k --package sg48
load {"tool": "openfpgaloader", "cable": "dfu", "usb": "1209:b1c0", "alt": "0", "sram": false}
usb 1209:b1c0
clock 12 hfosc
led ~ 41 39 40

board Alchitry Cu
family ice40
part iCE40HX8K-CB132
file alchitry_cu
match alchitrycu
from litex-boards (alchitry_cu)
pnr --hx8k --package cb132
load {"tool": "iceprog", "sram": false}
usb 0403:6010 Alchitry Cu
clock 100 P7
led J11 K11 K12 K14 L12 L14 M12 N14
uart P14 M9

# Lattice's ECP5

board ULX3S-85F
family ecp5
part LFE5U-85F-6BG381C
file ulx3s
match ulx3s
from its maker's ulx3s_v20.lpf
pnr --85k --package CABGA381 --speed 6
load {"tool": "openfpgaloader", "board": "ulx3s"}
usb 0403:6015 ULX3S FPGA 85K
clock 25 G2
sw E8 D8 D7 E7
led B2 C2 C1 D2 D1 E2 E1 H3
btn R1 T1 R18 V1 U1 H16
uart M1 L4

board ULX3S-45F
like ULX3S-85F
part LFE5U-45F-6BG381C
pnr --45k --package CABGA381 --speed 6
usb 0403:6015 ULX3S FPGA 45K

board ULX3S-25F
like ULX3S-85F
part LFE5U-25F-6BG381C
pnr --25k --package CABGA381 --speed 6
usb 0403:6015 ULX3S FPGA 25K

board ULX3S-12F
like ULX3S-85F
part LFE5U-12F-6BG381C
pnr --12k --package CABGA381 --speed 6
usb 0403:6015 ULX3S FPGA 12K

board OrangeCrab r0.2 25F
family ecp5
part LFE5U-25F-8MG285C
file orangecrab
match orangecrab
from its maker's orangecrab_r0.2.pcf
pnr --25k --package CSFBGA285 --speed 8
load {"tool": "openfpgaloader", "board": "orangeCrab", "sram": false}
note It is loaded through its DFU bootloader: hold its button while plugging it in.
usb 1209:5af0
clock 48 A9
led ~ K4 M3 J3
btn ~ J17

board OrangeCrab r0.2 85F
like OrangeCrab r0.2 25F
part LFE5U-85F-8MG285C
pnr --85k --package CSFBGA285 --speed 8

board ECP5 Evaluation Board
family ecp5
part LFE5UM5G-85F-8BG381
file ecp5_evn
match ecp5evn lfe5um5g85fevn
from litex-boards (lattice_ecp5_evn) and amaranth-boards (ecp5_5g_evn)
pnr --um5g-85k --package CABGA381 --speed 8
load {"tool": "openfpgaloader", "board": "ecp5_evn"}
jtag 0403:6010 LFE5UM5G-85
clock 12 A10
sw ~ J1 H1 K1 E15:25 D16:25 B16:25 C16:25 A16:25
io 25
led ~ A13 A12 B19 A18 B18 C17 A17 B17
btn ~ P4
io 33
uart P2 P3

board ECPIX-5 85F
family ecp5
part LFE5UM5G-85F-8BG554I
file ecpix5
match ecpix5
from litex-boards (lambdaconcept_ecpix5; the LEDs are the green ones of the four RGB)
pnr --um5g-85k --package CABGA554 --speed 8
load {"tool": "openfpgaloader", "board": "ecpix5"}
note A board of revision R03 (an FT4232 on USB) is openFPGALoader's ecpix5_r03: put that in .blit/run.json's flash.board.
jtag 0403:6010 LFE5UM5G-85
clock 100 K23
led ~ R23 K24 W21 R21
uart R26 R24
pmod PMOD0 T25 U25 U24 V24 T26 U26 V26 W26

board ECPIX-5 45F
like ECPIX-5 85F
part LFE5UM5G-45F-8BG554I
pnr --um5g-45k --package CABGA554 --speed 8
jtag 0403:6010 LFE5UM5G-45

board Colorlight i5
family ecp5
part LFE5U-25F-6BG381C
file colorlight_i5
match colorlighti5
from litex-boards (colorlight_i5, v7.0, with its extension board)
pnr --25k --package CABGA381 --speed 6
load {"tool": "openfpgaloader", "board": "colorlight-i5"}
clock 25 P3
led ~ U16
uart H18 J17

board iCESugar-pro
family ecp5
part LFE5U-25F-6BG256C
file icesugar_pro
match icesugarpro
from litex-boards (muselab_icesugar_pro)
pnr --25k --package CABGA256 --speed 6
load {"tool": "openfpgaloader", "cable": "cmsisdap", "usb": "1d50:602b"}
clock 25 P6
led ~ B11 A11 A12
uart A9 B9

board Icepi Zero
family ecp5
part LFE5U-25F-6BG256C
file icepi_zero
match icepizero
from litex-boards (icepi_zero)
pnr --25k --package CABGA256 --speed 6
load {"tool": "openfpgaloader", "board": "icepi-zero"}
clock 50 M1
led E13 D14 E12 C13 D13
btn ~ C4 C5
uart K16 K15

# Gowin's, on Sipeed's boards

board Tang Nano 9K
family gowin
part GW1NR-LV9QN88PC6/I5
file tang_nano_9k
match tangnano9k
from its maker's examples (TangNano-9K-example)
pnr --device GW1NR-LV9QN88PC6/I5 --vopt family=GW1N-9C
pack -d GW1N-9C --mspi_as_gpio --sspi_as_gpio
load {"tool": "openfpgaloader", "board": "tangnano9k"}
jtag 0403:6010 GW1N(R)-9C
clock 27 52
io 18
led ~ 10 11 13 14 15 16
btn ~ 3 4
io 33
uart 18 17

board Tang Nano 20K
family gowin
part GW2AR-LV18QN88C8/I7
file tang_nano_20k
match tangnano20k
from its maker's examples (TangNano-20K-example), and litex-boards (sipeed_tang_nano_20k)
pnr --device GW2AR-LV18QN88C8/I7 --vopt family=GW2A-18C
pack -d GW2A-18C
load {"tool": "openfpgaloader", "board": "tangnano20k"}
jtag 0403:6010 GW2A(R)-18(C)
clock 27 4
led ~ 15 16 17 18 19 20
btn 88 87
uart 70 69

board Tang Nano 4K
family gowin
part GW1NSR-LV4CQN48PC7/I6
file tang_nano_4k
match tangnano4k
from its maker's examples (TangNano-4K-example)
pnr --device GW1NSR-LV4CQN48PC7/I6 --vopt family=GW1NS-4
pack -d GW1NS-4 --mspi_as_gpio
load {"tool": "openfpgaloader", "board": "tangnano4k"}
jtag 0403:6010 GW1NSR-4C
clock 27 45
led 10
btn ~ 14:18 15:18

board Tang Nano 1K
family gowin
part GW1NZ-LV1QN48C6/I5
file tang_nano_1k
match tangnano1k
from apicula's examples (tangnano1k.cst)
pnr --device GW1NZ-LV1QN48C6/I5 --vopt family=GW1NZ-1
pack -d GW1NZ-1 --sspi_as_gpio --mspi_as_gpio
load {"tool": "openfpgaloader", "board": "tangnano1k"}
jtag 0403:6010 GW1NZ-1
clock 27 47
led ~ 9 10 11
btn ~ 13 44

board Tang Nano
family gowin
part GW1N-LV1QN48C6/I5
file tang_nano
match tangnano
from its maker's examples (Tang-Nano-examples)
pnr --device GW1N-LV1QN48C6/I5 --vopt family=GW1N-1
pack -d GW1N-1
load {"tool": "openfpgaloader", "board": "tangnano"}
jtag 0403:6010 GW1N-1
clock 24 35
led ~ 16 17 18
btn ~ 15 14

board Tang Primer 20K
family gowin
part GW2A-LV18PG256C8/I7
file tang_primer_20k
match tangprimer20k
from amaranth-boards (tang_primer_20k, on its Dock)
pnr --device GW2A-LV18PG256C8/I7 --vopt family=GW2A-18
pack -d GW2A-18
load {"tool": "openfpgaloader", "board": "tangprimer20k"}
jtag 0403:6010 GW2A(R)-18(C)
clock 27 H11
led ~ C13 A13 N16 N14 L14 L16
btn ~ T10 T3:15 T2:15 D7:15 C7:15
uart T13 M11

board Tang Primer 25K
family gowin
part GW5A-LV25MG121NC1/I0
file tang_primer_25k
match tangprimer25k
load {"tool": "openfpgaloader", "board": "tangprimer25k"}
jtag 0403:6010 GW5A-25

# Intel's (Altera's), mostly Terasic's boards

board DE10-Lite
family intel
part 10M50DAF484C7G
file de10_lite
match de10lite
from litex-boards (terasic_de10lite) and amaranth-boards (de10_lite)
load {"tool": "quartus"}
jtag 09fb:6001 10M50D
clock 50 P11
sw C10 C11 D12 C12 A12 B12 A13 A14 B14 F15
led A8 A9 A10 B10 D13 C13 E14 D14 A11 B11
btn ~ B8 A7
hex C14 E15 C15 C16 E16 D17 C17 D15
hex C18 D18 E18 B16 A17 A18 B17 A16
hex B20 A20 B19 A21 B21 C22 B22 A19
hex F21 E22 E21 C19 C20 D19 E17 D22
hex F18 E20 E19 J18 H19 F19 F20 F17
hex J20 K20 L18 N18 M20 N19 N20 L19
vga_r AA1 V1 Y2 Y1
vga_g W1 T2 R2 R1
vga_b P1 T1 P4 N2
vga_sync N3 N1

board DE10-Nano
family intel
part 5CSEBA6U23I7
file de10_nano
match de10nano
from litex-boards (terasic_de10nano)
load {"tool": "quartus", "device": "2"}
jtag 09fb:6810 5CSE*A6/5CSX*6
clock 50 V11
sw Y24 W24 W21 W20
led W15 AA24 V16 V15 AF26 AE26 Y16 AA23
btn ~ AH17 AH16

board DE0-Nano
family intel
part EP4CE22F17C6
file de0_nano
match de0nano
from litex-boards (terasic_de0nano)
load {"tool": "quartus"}
jtag 09fb:6001 EP3C25/EP4CE22/10CL025
clock 50 R8
sw M1 T8 B9 M15
led A15 A13 B13 A11 D1 F3 B1 L3
btn ~ J15 E1

board DE0-CV
family intel
part 5CEBA4F23C7
file de0_cv
match de0cv
from amaranth-boards (de0_cv)
load {"tool": "quartus"}
jtag 09fb:6001 5CE*A4
clock 50 M9
sw U13 V13 T13 T12 AA15 AB15 AA14 AA13 AB13 AB12
led AA2 AA1 W2 Y3 N2 N1 U2 U1 L2 L1
btn ~ U7 W9 M7 M6
hex U21 V21 W22 W21 Y22 Y21 AA22
hex AA20 AB20 AA19 AA18 AB18 AA17 U22
hex Y19 AB17 AA10 Y14 V14 AB22 AB21
hex Y16 W16 Y17 V16 U17 V18 V19
hex U20 Y20 V20 U16 U15 Y15 P9
hex N9 M8 T14 P14 C1 C2 W19
vga_r A9 B10 C9 A5
vga_g L7 K7 J7 J8
vga_b B6 B7 A8 A7
vga_sync H8 G8

board DE1-SoC
family intel
part 5CSEMA5F31C6
file de1_soc
match de1soc
from litex-boards (terasic_de1soc)
load {"tool": "quartus", "device": "2"}
jtag 09fb:6810 5CSE*A5/5CST*5/5CSX*5
clock 50 AF14
sw AB12 AC12 AF9 AF10 AD11 AD12 AE11 AC9 AD10 AE12
led V16 W16 V17 V18 W17 W19 Y19 W20 W21 Y21
btn ~ AA14 AA15 W15 Y16
hex AE26 AE27 AE28 AG27 AF28 AG28 AH28
hex AJ29 AH29 AH30 AG30 AF29 AF30 AD27
hex AB23 AE29 AD29 AC28 AD30 AC29 AC30
hex AD26 AC27 AD25 AC25 AB28 AB25 AB22
hex AA24 Y23 Y24 W22 W24 V23 W25
hex V25 AA28 Y27 AB27 AB26 AA26 AA25

board DE2-115
family intel
part EP4CE115F29C7
file de2_115
match de2115
from litex-boards (terasic_de2_115) and mipsfpga-plus (boards/de2_115)
load {"tool": "quartus"}
jtag 09fb:6001 EP3C120/EP4CE115/10CL120
clock 50 Y2
io 25
sw AB28 AC28 AC27 AD27 AB27 AC26 AD26 AB26 AC25 AB25 AC24 AB24 AB23 AA24 AA23 AA22 Y24 Y23
led G19 F19 E19 F21 F18 E18 J19 H19 J17 G17 J15 H16 J16 H17 F15 G15 G16 H15
btn ~ M23 M21 N21 R24
hex G18 F22 E17 L26 L25 J22 H22
hex M24 Y22 W21 W22 W25 U23 U24
hex AA25 AA26 Y25 W26 Y26 W27 W28
hex V21 U21 AB20:33 AA21:33 AD24:33 AF23:33 Y19:33
io 33
hex AB19 AA19 AG21 AH21 AE19 AF19 AE18
hex AD18 AC18 AB18 AH19 AG19 AF18 AH18
hex AA17 AB16 AA16 AB17 AB15 AA15 AC17
hex AD17 AE17 AG17 AH17 AF17 AG18 AA14
uart G12 G9

board Cyclone V GX Starter Kit
family intel
part 5CGXFC5C6F27C7
file c5g
match cyclonevgxstarter c5g
from litex-boards (terasic_c5g)
load {"tool": "quartus"}
jtag 09fb:6001 5CGT*5/5CGX*5
clock 50 R20
io 12
sw AC9 AE10 AD13 AC8 W11 AB10 V10 AC10 Y11 AE19
btn ~ P11 P12 Y15 Y16
hex V19 V18 V17 W18 Y20 Y19 Y18
hex AA18 AD26 AB19 AE26 AE25 AC19 AF24
io 25
led F7 F6 G6 G7 J8 J7 K10 K8 H7 J10 L7 K6 D8 E9 A5 B6 H8 H9
uart M9 L9
io 33

board CYC1000
family intel
part 10CL025YU256C8G
file cyc1000
match cyc1000
from litex-boards (trenz_cyc1000)
load {"tool": "quartus"}
jtag 0403:6010 EP3C25/EP4CE22/10CL025
usb 0403:6010 Arrow USB Blaster
clock 12 M2
led M6 T4 T3 R3 T2 R4 N5 N3
btn ~ N6
uart R7 T7

board MAX1000
family intel
part 10M08SAU169C8G
file max1000
match max1000
from litex-boards (trenz_max1000)
load {"tool": "quartus"}
jtag 0403:6010 10M08S
usb 0403:6010 Arrow USB Blaster
clock 12 H6
led A8 A9 A11 A10 B10 C9 C10 D8
btn ~ E6
uart A4 B4

# Names that are other boards', with pins of their own

other basys2 nexys2 nexys3 nexys4 cmods6 pynq icesugarnano tangnano20kpro tangmega de10standard de10agilex upduino2 upduinov2 colorlight tinyfpga
)";

}  // namespace blit
