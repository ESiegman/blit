# Embedded: boards, probes and firmware

Boards and probes found over USB, flashing, debugging on the chip, fault reports, RTOS tasks and timelines, the serial monitor, RTT and SWO. Also ESP-IDF, PlatformIO, Arduino and MicroPython, STM32CubeMX and KiCad, devicetrees and their pins, power traces, firmware images, MCUboot, CAN, BLE, USB and bench instruments.

**Out of the box**, with Arm's GCC and a probe tool (probe-rs or OpenOCD)
installed: a board plugged in over USB is found, the firmware builds from
the Build tab, Flash programs it, and F5 debugs it on the chip. ESP-IDF,
PlatformIO and the rest are used where the project has them. A missing
tool is named, with an Install button.

On this page: [ESP-IDF and PlatformIO](#esp-idf-and-platformio) · [Zephyr](#zephyr) · [The board: probe and port](#the-board-probe-and-port) · [Devices](#devices) · [Flashing the board](#flashing-the-board) · [Debugging the board](#debugging-the-board) · [The logic here, its hardware on the board](#the-logic-here-its-hardware-on-the-board) · [Where the bytes are](#where-the-bytes-are) · [Linker scripts](#linker-scripts) · [A memory map drawn](#a-memory-map-drawn) · [Board actions](#board-actions) · [An ESP32's partition table and NVS](#an-esp32s-partition-table-and-nvs) · [Bench instruments (SCPI)](#bench-instruments-scpi) · [A USB device's descriptors](#a-usb-devices-descriptors) · [BLE devices](#ble-devices) · [Filesystem images](#filesystem-images) · [Flash wear](#flash-wear) · [Signed images and MCUboot's slots](#signed-images-and-mcuboots-slots) · [Device updates](#device-updates) · [Wokwi](#wokwi) · [Simulated boards](#simulated-boards) · [The simulator and the board compared](#the-simulator-and-the-board-compared) · [TrustZone's two images](#trustzones-two-images) · [Packets, timing and pinouts](#packets-timing-and-pinouts) · [A CAN bus](#a-can-bus) · [DMA buffers, caches and the MPU (STM32H7)](#dma-buffers-caches-and-the-mpu-stm32h7) · [Stack depth](#stack-depth) · [A register's number as its fields](#a-registers-number-as-its-fields) · [Which interrupts and tasks share which globals](#which-interrupts-and-tasks-share-which-globals) · [RTOS tasks and queues](#rtos-tasks-and-queues) · [The heap as a map](#the-heap-as-a-map) · [RTOS timeline (SystemView)](#rtos-timeline-systemview) · [Firmware images](#firmware-images) · [Kconfig (ESP-IDF)](#kconfig-esp-idf) · [STM32CubeMX projects (.ioc)](#stm32cubemx-projects-ioc) · [Devicetree](#devicetree) · [Power traces (PPK2)](#power-traces-ppk2) · [One time cursor across tabs](#one-time-cursor-across-tabs) · [Crash dumps decoded](#crash-dumps-decoded) · [Core dumps from a board](#core-dumps-from-a-board) · [Crash dumps kept in flash](#crash-dumps-kept-in-flash) · [The serial monitor](#the-serial-monitor) · [RTT, semihosting and defmt](#rtt-semihosting-and-defmt) · [SWO: ITM text, exception trace, PC sampling](#swo-itm-text-exception-trace-pc-sampling) · [An instruction trace from the chip](#an-instruction-trace-from-the-chip)

## ESP-IDF and PlatformIO

A folder that is an ESP-IDF project, a PlatformIO one, an Arduino sketch or a MicroPython board's files has its tasks
in the Build tab with nothing to set up: blit reads the project's own
files, and finds the SDK on the folder's machine (here, or the host of
an ssh project) without its export script being sourced first.

### ESP-IDF

A project is ESP-IDF's when a line of its `CMakeLists.txt`,
spaces left out, begins with `include($ENV{IDF_PATH}/tools/cmake/project.cmake)`
(or v2's `tools/cmakev2/idf.cmake`), as idf.py itself tests (v6.1). Such a
`CMakeLists.txt` is not offered to CMake as well. Its tasks, under
**ESP-IDF**:

| Task | What runs |
|---|---|
| Build (the Run button's) | `idf.py build` |
| Flash | "Flash the board" (below): esptool with the files and addresses the build wrote in `build/flasher_args.json`, built first |
| Monitor | the board's serial port in a [serial tab](#the-serial-monitor), at the project's speed (its sdkconfig's `CONFIG_ESPTOOLPY_MONITOR_BAUD`, else `CONFIG_ESP_CONSOLE_UART_BAUDRATE`, else 115200) |
| Menuconfig | `idf.py menuconfig`, in a tab of its own that has the keyboard (a long task) |
| Size | `idf.py size` |
| Set target | `idf.py set-target TARGET`, the target chosen from ESP-IDF's own list (its preview ones with `--preview`) |
| Reconfigure, Clean, Full clean | `idf.py reconfigure`, `clean`, `fullclean` |

ESP-IDF is looked for in `IDF_PATH` (blit's environment here; the login
shell's on a host), then where Espressif's installation manager says it
put it (`~/.espressif/eim_idf.json`, the one chosen there first), then
`~/esp/esp-idf`, then `~/esp/esp-idf-v6.1` or `~/esp/v6.1/esp-idf` (the
newest); its Python environment where `install.sh` makes it
(`~/.espressif/python_env/idf6.1_py3.14_env`, for that ESP-IDF's version
and the newest Python, or where `IDF_TOOLS_PATH` says), or the manager's.
Each command then runs after ESP-IDF's environment is set up as
`export.sh` would (`idf_tools.py export`, run by that Python, puts its
toolchains, its Python environment and its own tools on the PATH; about a
tenth of a second, where sourcing `export.sh` takes most of one; what it
says besides is shown when it fails, as a toolchain not installed, and
not on every run). What
was found is kept for the machine while blit runs (looked for again
a few seconds on if it was not). Where it is not installed, that is said once, under
the ESP-IDF heading, and again on a task's row when it is run: `ESP-IDF is not installed on this
Mac (not in IDF_PATH, ~/esp or ~/.espressif)`, or `ESP-IDF's tools and
Python environment are not installed on lab: ~/esp/esp-idf/install.sh sets
them up`, with an **Install** button ([below](#installing-esp-idf)). Errors in the build's output (GCC's, the linker's, CMake's) are
problems, as any build's.

#### Installing ESP-IDF

**Install**, on that message, on the New project form's or in "Install a
missing program…", asks first, with what it would fetch and how big it
is: ESP-IDF 6.1.1 from Espressif's GitHub (312.7 MB, checked against the
SHA-256 blit knows, into `~/esp/esp-idf-v6.1.1`), then, by ESP-IDF's own
`idf_tools.py`, the compiler, gdb and OpenOCD of the chip the project's
`sdkconfig` (or `sdkconfig.defaults`) names (about 240 MB for an ESP32 or
ESP32-S3, 440 MB for a RISC-V one, 610 MB for an ESP32-S2; every chip's,
660 MB, where it names none), CMake and Ninja where the machine has none,
and its Python packages (about 60 MB). Unpacked, it is some GB in `~/esp`
and `~/.espressif`. It needs Python 3.10 or newer: the machine's own, else
uv's, else its package manager's. Nothing of it needs root but that.
An ESP-IDF that is there without its tools gets those alone, and so does
one set to a chip whose compiler was not installed (`idf.py set-target
esp32c6` where only the ESP32-S3's was: `ESP-IDF's tools for the ESP32-C6
are not installed on this Mac`). Once it is in, the tasks run, with
nothing else to set up.

### PlatformIO

A folder with a `platformio.ini`. It is read as
PlatformIO reads it: sections, `key = value` (or `key: value`), values
going on over indented lines, `;` and `#` comments (inline ones after a
space), each env's options through its `extends` and `[env]`,
`${section.option}`, `${this.option}`, `${this.__env__}` and
`${sysenv.NAME}` put in, and `[platformio]`'s `extra_configs` (paths from
the folder, a wildcard in the last part). Each `[env:NAME]` has its
tasks, those of `default_envs` first, the first env's Build the Run
button's; with more than one env, each is named after its task, `Build
(pico)`:

| Task | What runs |
|---|---|
| Build | `pio run -e NAME` |
| Upload | for an RP2040 or RP2350 (the `raspberrypi` platform, or a board whose MCU is one) uploaded with picotool (PlatformIO's default for it) or `mbed`: "Flash the board", picotool with `.pio/build/NAME/firmware.elf` (or the `.uf2` copied to the boot ROM's volume, for `mbed`), built first; any other: `pio run -e NAME -t upload` |
| Monitor | the board's serial port in a serial tab, at the env's `monitor_speed` (PlatformIO's default, 9600, when none), its port its `monitor_port`, else `upload_port` (when either is a path and no wildcard) |
| Test | `pio test -e NAME` (when the project has a `test` folder, or its `test_dir`) |
| Clean | `pio run -e NAME -t clean` |
| Compile database | `pio run -e NAME -t compiledb`, the `compile_commands.json` clangd reads |

A board whose manifest (in the installed platform:
`~/.platformio/platforms/raspberrypi/boards/pico.json`) says
`use_1200bps_touch`, as Arduino's cores for the RP2040 do, runs firmware
picotool cannot reset into BOOTSEL. Its upload first opens and closes its
serial port at 1200 baud (`Resetting into BOOTSEL: /dev/cu.usbmodem1101
at 1200 baud`), which such firmware takes as "into the boot ROM", and
waits for the boot ROM (5 s at most) before picotool loads it. A serial
tab on that port, however it was opened, lets go of it for the upload and
has it back after. Board actions, a filesystem image's flash and a read of
the flash reset such a board the same way, and start its program again. So
does "Flash the board" for a Pico SDK project whose board still runs
Arduino's firmware, or another that is known by its port alone.

pio is the one on the PATH, else PlatformIO's own
(`~/.platformio/penv/bin/pio`, as its installer and VS Code's extension
put it) or `~/.local/bin/pio` (uv tool's, pipx's), put on the PATH for
each task. Where there is none, its heading says (and a task run says again) `PlatformIO is not
installed on this Mac (no pio on the PATH, nor in
~/.platformio/penv/bin)`, with an **Install** button (uv, pacman, Homebrew,
MacPorts or apk). PlatformIO itself is small; it fetches each board's
compiler, often some hundred MB, the first time it is built for.

**Flash and Monitor** are blit's own: the board flashed as [Flashing the
board](#flashing-the-board) says, progress and all, and its port opened as
"Open the board's serial monitor" does. With no run configuration that
has a board, the project's own is the board: its chip (ESP-IDF's target,
or the PlatformIO board's MCU), its ELF and speed, and no probe; "Flash
the board" and "Open the board's serial monitor" take it too. A board
chosen with "Choose the probe…" (a run configuration's) is the one
flashed and monitored, its probe and port first, what it does not say
(its ELF, chip, speed) the project's. With no port known, Monitor opens
the one port plugged in that a board of that chip could be on (for an
ESP32, Espressif's USB-Serial/JTAG or a CP210x or CH34x bridge; for an
RP2040 or RP2350, Raspberry Pi's devices); with several, they are offered
to choose from (the choice kept for the folder while blit runs); with
none, it says `No serial port of an ESP32's is plugged in to this Mac`.
esptool with no port given is left to find the board itself, unless just
one such port is plugged in. ESP-IDF's own esptool, in its Python
environment (the version its build wrote `flasher_args.json` for, as
`idf.py flash` takes it), is run before the PATH's. A serial tab on the
board's port lets go of it while a flash runs, and has it back after; so
it does while PlatformIO's own upload (`pio run -t upload`) or its tests
on the board (`pio test`, any env but a `native` one) run, the port being
the board's as Monitor finds it.

### Arduino sketches

A folder holding `NAME.ino`, `NAME` the folder's
own name, as arduino-cli and the Arduino IDE make a sketch (and with no
`platformio.ini`, whose `src` may hold one), is built by arduino-cli.
`.ino` files are C++ to the editor and to clangd. Its board is
`sketch.yaml`'s (`default_fqbn`, `default_port`, and
`default_port_config`'s `baudrate`), as `arduino-cli board attach`
writes it; or each of its `profiles`, the `default_profile`'s first,
built with `--profile NAME` and named after its task (`Build (pico)`).
The build goes to `build/` in the sketch, its `compile_commands.json`
there, where clangd looks for it. Its tasks, under **Arduino**:

| Task | What runs |
|---|---|
| Build (the Run button's) | `arduino-cli compile --build-path build --fqbn FQBN .` |
| Upload | an RP2040's or RP2350's (Earle Philhower's `rp2040` core, Arduino's `mbed_rp2040`): "Flash the board", picotool with `build/NAME.ino.elf`, built first (its core's firmware reset into BOOTSEL by a 1200 baud touch); any other: `arduino-cli upload --input-dir build --fqbn FQBN -p PORT .` (where `sketch.yaml` names no port, the one of the board [chosen](#the-board-probe-and-port)) |
| Monitor | the board's serial port in a serial tab, at `sketch.yaml`'s baud rate, else 115200 |
| Compile database | `arduino-cli compile --only-compilation-database --build-path build ...` |
| Install the core | `arduino-cli core update-index` and `core install VENDOR:ARCH`, with the core's package index where it is not Arduino's own (Espressif's for `esp32`, Earle Philhower's for `rp2040`, STMicroelectronics' for `STMicroelectronics`) |
| Choose the board | (when `sketch.yaml` names none) `arduino-cli board attach -b FQBN .`, the board chosen from an ESP32's, an ESP32-S3's, -C3's and -C6's, the Pico's, Pico W's and Pico 2's, and STM32 ones, written to `sketch.yaml` |
| Clean | `rm -rf build` |

The board's chip, for debugging and the serial port's choice, is its
FQBN's (`esp32:esp32:esp32s3` an ESP32-S3; `rp2040:rp2040:rpipico2` an
RP2350), its ELF `build/NAME.ino.elf`. An ESP32's sketch is flashed and
debugged as an ESP-IDF project is once its board is chosen: "Flash the
board" writes the files its core's build lists in `build/flash_args`, F5
finds the gdb and the OpenOCD that came with the core ([Espressif's
tools](#espressifs-tools)), and the partition table is
`build/partitions.csv`, the one its core chose. arduino-cli is the PATH's, else
`~/bin`'s or `~/.local/bin`'s (where its install script leaves it, and a
login shell finds it but blit may not); where there is none, its heading
says so, and a task run has an **Install** button (pacman, Homebrew,
MacPorts, apt or apk: about 10 MB). The board's core is then fetched by
"Install the core".

### MicroPython

A folder whose `main.py`, `boot.py` or `code.py` imports
`machine` (or `micropython`, or CircuitPython's `board`), or a MicroPico
or Pymakr project (`.micropico`, `pymakr.conf`), is a board's files,
run on it by mpremote. Its tasks, under **MicroPython**, each letting go
of the board's port while it runs (a serial tab on it has it back
after):

| Task | What runs |
|---|---|
| Run main.py on the board (the Run button's) | `mpremote run main.py`: the board runs it from here, its output in the task's tab, nothing written to its flash |
| Run the file on the board | `mpremote run FILE`, the file in front |
| Copy to the board | `mpremote cp -r FILES :`: the folder's `.py`, `.mpy` and `.json` files and its `lib` folder, onto the board's filesystem |
| Files on the board | `mpremote fs ls :` |
| Reset the board | `mpremote reset` |
| REPL | the board's serial port in a serial tab, at 115200 baud: its `>>>` prompt, what is typed going to the board as it is |

mpremote finds the board itself (the first USB serial port that answers
as one); it is the PATH's, else `~/.local/bin`'s (pipx's, uv tool's).

These replace the `blit.build.add` systems the embedded trial wrote for
PlatformIO in init.lua; `blit.build.remove("ESP-IDF")` or
`blit.build.remove("PlatformIO")` turns either off (an ESP-IDF project's
`CMakeLists.txt` is then CMake's).

### Adding a library

"Add a library to the project…" (`\ h +`) searches the registry of the
project's system through its own tool and adds the one chosen the way that
system adds one, in a terminal: PlatformIO's registry with `pio pkg search
"type:library …"`, added with `pio pkg install --library owner/name@^version`
(which writes it into `lib_deps` in platformio.ini); the Arduino library
index with `arduino-cli lib search`, added with `arduino-cli lib install`;
the ESP Component Registry (its web API, asked by `curl` on this
machine), added with `idf.py add-dependency namespace/name^version`
(which writes main/idf_component.yml). The tools run with the environment
the project's build tasks use (ESP-IDF's export, PlatformIO's own
environment), on the project's machine, and the compile database is made
again after (PlatformIO's and Arduino's "Compile database" task, ESP-IDF's
reconfigure) so that the language server finds the new headers. On an
`#include` line the search starts with the header's name, and a header the
compiler did not find (`'Adafruit_BME280.h' file not found`) offers "Add a
library for Adafruit_BME280.h to the project…" among its fixes (Option+Enter).
For ESP-IDF, a name typed whole (`espressif/led_strip`) is added as typed
if the registry cannot be reached. In a CMake project with none of these
systems the same command adds one of [vcpkg's ports](build-and-test.md#vcpkg-in-a-project).

## Zephyr

A folder whose `CMakeLists.txt` finds the package Zephyr
(`find_package(Zephyr ...)`) is an application, and its tasks are in the
Build tab under **Zephyr**. A west workspace, or a repository with a
`west.yml` or a `zephyr/module.yml`, has those of each application up to
two folders down, each task named after its own.

blit reads what is already built (`build`, `build-NAME` or
`build/NAME`): the `CMakeCache.txt`, the `runners.yaml` and, under
sysbuild, the `domains.yaml` there say the board, the ELF and the ways it
can be flashed. Each build folder has its tasks, named after its board
when there are several:

| Task | What runs |
|---|---|
| Build | `west build -d build` |
| Flash | "Flash the board" (below): `west flash` with the runner that drives the probe |
| Monitor | the board's serial port in a serial tab, at 115200 baud |
| Run | a `native_sim` build: `build/zephyr/zephyr.exe`, built first, on this machine; F5 debugs it as any program here |
| Run in QEMU | a build for one of QEMU's boards: `west build -d build -t run` (Ctrl+A, then X, ends it); F5 debugs it in QEMU |
| Simulate | where the board has a simulator of its own (Renode): `west simulate -d build` |
| Menuconfig, Clean, Build from scratch | `west build -d build -t menuconfig`, `-t clean`, and `west build -d build -p always` |
| Build for a board (Build for another board, once there is one) | asks for the board, from every board `west boards` lists in the workspace (its modules' too), and builds for it in `build/BOARD` |

A folder with no build yet has only the last (and Build, where
`west config build.board` names the board). west is the workspace's own
(`.venv/bin/west`, as Zephyr's Getting Started guide installs it), else the
one on the PATH, `~/zephyrproject`'s or `~/.local/bin`'s. An application
outside a workspace builds with `ZEPHYR_BASE`'s Zephyr, else
`~/zephyrproject`'s. What is missing is said under the heading: `west is
not installed on this Mac (not on the PATH, nor in ~/zephyrproject/.venv)`.
Zephyr finds its compiler itself (the Zephyr SDK, or
`ZEPHYR_TOOLCHAIN_VARIANT`), as it does in a terminal.

**Flash and debug go through west**, so that a board is flashed as its
makers set it up: with one of the runners it lists. When the board names
no probe, blit looks at those plugged in and takes the one a runner of the
board's can drive; it says which, and asks when there are several (and
remembers the answer for the folder while it runs). The runner is then
the board's usual one if that drives the probe, else the first that does.
Debugging needs a runner that serves gdb: jlink, openocd, pyocd,
probe-rs, stlink_gdbserver, or linkserver. With sysbuild, the images it makes (MCUboot and
the application) are flashed together, and debugging is on the
application's.

A run configuration can say it all instead:

```json
{ "name": "motor", "program": "build/zephyr/zephyr.elf",
  "board": {
    "flash": "west", "debug": "west",
    "west": { "build": "build", "flash": "pyocd", "debug": "openocd" } } }
```

`west.build` is the build folder; `west.flash` and `west.debug` name
runners, and are left out to have blit choose. Twister's test reports are
read in the Tests tab ([test reports](build-and-test.md)), Zephyr's
threads in the [Kernel tab](#rtos-tasks-and-queues), and its core dumps
[at their fault](#core-dumps-from-a-board), and its
[devicetree](#devicetree) with the line that set each property.

## The board: probe and port

"Choose the probe…" (Command search, or Enter on **Board** in the Debug
tab) lists what is plugged in over USB, read by blit itself (IOKit on a
Mac, `/sys/bus/usb` on Linux; no tool is run), one row each:

```
ST-LINK V3E  004D00283133510F37363734  /dev/cu.usbmodem14203
Black Magic Probe  7BB180B4  /dev/cu.usbmodem7BB180B43  gdb /dev/cu.usbmodem7BB180B41
Digilent FT2232 (FPGA)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
CP210x serial bridge (CP2102N USB to UART Bridge Controller)  0001  /dev/cu.usbserial-0001
```

Debug probes and FPGA programmers come first (ST-LINK V1 to V3 and the
ST-LINKs on Nucleo and Discovery boards, SEGGER J-Link, the Raspberry Pi
Debug Probe and any other CMSIS-DAP, Espressif's USB-Serial/JTAG on the
ESP32-S3, C3 and C6, Black Magic, FTDI chips and Digilent's boards), then
the RP2040's and RP2350's boot ROMs (an RP2040's with no serial number:
its boot ROM's is its version, the same on every RP2040) and an STM32's
DFU boot ROM, then serial ports alone (CP210x,
CH340, FTDI's serial chips, a Pico's USB serial, any other). A probe and
its serial port are one row: its name, its serial number (with two of
the same probe, that is what tells them apart), and its port; a Black
Magic Probe's GDB server port follows. Hubs never show, and other
devices (a keyboard, a camera) only when nothing else is plugged in. In
a project on another machine the devices are that machine's, listed by
blit's agent there (`blit-agent --usb`), each row ending `on HOST`.

**The board a project is for** is read from its own files when no run
configuration says it, so that Flash, F5 and the Peripherals tab have a chip
to go by. A run configuration with a board but no chip has the chip filled
in, for as long as blit runs: nothing is written.

| Project | Where its chip is |
|---|---|
| Rust with probe-rs | `--chip` of the runner in `.cargo/config.toml`, `chip` in `Embed.toml` |
| Pico SDK | `pico_sdk_init` in `CMakeLists.txt`, with `PICO_BOARD` or `PICO_PLATFORM` |
| STM32CubeMX | `Mcu.UserName` in the `.ioc` |
| CMSIS solutions | `device:` in `*.csolution.yml` or `*.cproject.yml` |
| Keil µVision | `<Device>` in the `.uvprojx` |
| SEGGER Embedded Studio | the target device in the `.emProject` |
| OpenOCD | the interface and target scripts an `openocd.cfg` sources |

(ESP-IDF, PlatformIO, Arduino and Zephyr projects say it themselves, as
above.)

**The matching probe is found** when the board names none: before a flash
or a debug session, the probe plugged in that goes with the chip (an ST-LINK
for an STM32, a J-Link for a Nordic, an ESP32's own USB) is used, and
blit says which. When several fit, it asks, and remembers the answer for
the folder while it runs. When none does, the tool is run as before and says
what it needs.

Enter writes the one chosen into the `board` of the run configuration
the Run button runs (else the file's first; a folder with no
`.blit/run.json` gets one), keeping the rest of the file as you wrote
it:

```json
{ "name": "fw", "program": "build/fw.elf",
  "board": {
    "probe": { "kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e" },
    "serial": { "port": "/dev/cu.usbmodem14203", "baud": 115200 },
    "chip": "STM32F411CEUx",
    "elf": "build/fw.elf",
    "svd": "svd/STM32F411.svd",
    "flash": "probe-rs",
    "debug": "probe-rs" } }
```

- `probe`: the probe's `kind` (`stlink`, `jlink`, `cmsis-dap`,
  `esp-usb-jtag`, `blackmagic`, `ftdi`, `rp-boot`, ...), its `serial`
  number as the tools take it (an ST-LINK V2's binary one in hex, as
  probe-rs writes it), its `usb` vendor and product ids, and for Black
  Magic its `gdb` port. `"probe": "stlink"` (a kind's name) is read
  as its kind, and `"probe": "SERIAL"` as its serial number.
- `serial`: its console's `port`, and the `baud` you give it
  (`"serial": "PORT"` is read too). Choosing a serial port alone (a
  CP210x on an ESP32 board) sets the port and takes the probe out;
  choosing a probe with no port takes the port out, and keeps the baud.
  A Pico's USB serial (the Pico SDK's) is the board itself: choosing it
  sets the port and a probe of kind `pico-serial` with its serial number,
  which picotool finds the board by.
- `chip`, `elf`, `svd` (paths from the folder), `flash` (the tool:
  `"esptool"`, `"openocd"`, `"probe-rs"`, `"jlink"`, `"picotool"`,
  `"uf2"`, `"dfu-util"`, `"pyocd"`, `"stm32cubeprogrammer"`,
  `"openfpgaloader"`, `"vivado"`, `"iceprog"`, `"icesprog"`, `"tinyprog"`,
  `"ecpprog"`, `"quartus"`, `"pgrcmd"`, `"xsdb"`, `"west"`, `"avrdude"`,
  `"bossac"`, `"teensy_loader_cli"`, `"wlink"`, `"wchisp"` or `"mspdebug"`;
  `{ "tool": ... }` too) and `debug` (a preset's
  name; `{ "preset": ... }` too) are yours to write; choosing a probe
  leaves them as they are (a [board blit knows](#the-microcontroller-boards-blit-knows)
  by its USB fills in the `chip` and `flash` that are not there).
- `rtt` and `semihosting` (`true`, or an object) open the board's RTT
  channels and its semihosting output as tabs with its debug session:
  see "RTT, semihosting and defmt".
- The `flash` object may also say where a raw `.bin` goes (`"address":
  "0x08000000"`), openFPGALoader's `board` (`"basys3"`) or `cable`
  (`"digilent"`), the ids of a board loaded through its DFU bootloader
  (`"cable": "dfu", "usb": "1209:b1c0", "alt": "0"`), `"sram": false` for
  an FPGA that is loaded only through its flash, OpenOCD's `interface` and `target` scripts
  (`"interface/stlink.cfg"`, `"target/stm32f4x.cfg"`), J-Link's and
  pyOCD's `device` (else the `chip` is), dfu-util's `alt` (the alternate
  setting, else 0), pgrcmd's `xcf` (its chain file, else the newest
  `.xcf` under the folder), xsdb's `script` (the Tcl file it runs) and the
  chip's erase `sectors` (see "Only the
  sectors that changed" under Flashing the board); `bitstream` beside it
  is an FPGA's.

The Debug tab shows the board's probe, its serial number and its port
under **Board** for a configuration that has one, each on a row of its own,
and **Firmware** (its ELF) in place of a program's arguments and folder. A
board whose probe has no debugger to go through (a DFU or other boot ROM)
says so there, and F5 says what to do (a `"debug"` on the board, or an SWD
probe) rather than debug the firmware as a program of this machine's.

### The Boards view

Where openFPGALoader is installed (on the project's
machine), the same list has the FPGA boards and cables it sees, each
after the row of the USB device it is on. Its `--scan-usb` lists the
cables; for each FTDI chip (and each JTAG cable of another maker's it
knows) its `--detect` (through Digilent's cable for a Digilent board, by
the chip's serial number) says which FPGA is on it, and each board in
openFPGALoader's own list with that FPGA on a Digilent cable is a row of
its own. The serial number of a board of Digilent's starts with the
number it is sold as (410-183, a Basys 3, has `210183...`), so that board
alone is listed; a separate cable's does not say what it is plugged into. Where an
FPGA's cable is plugged in and openFPGALoader is not installed, the list
has the cable alone and blit says so (`openFPGALoader is not installed on
this Mac: the boards on its cables are not named`):

```
Digilent FT2232 (FPGA)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
Basys 3 (xc7a35t)  210183A8F2C1  /dev/cu.usbserial-210183A8F2C11
```

Enter on one writes it as the probe picker writes a probe, and its
`flash` too: `{ "tool": "openfpgaloader", "board": "basys3" }` (an FPGA
on a board openFPGALoader does not name: its `cable`), keeping the flash
object's other members. A cable with no FPGA answering adds nothing.

A board whose USB name says which it is (an iCEBreaker, an iCEstick, a
ULX3S, an OrangeCrab, a Fomu, a TinyFPGA BX, a pico-ice) is a row by that
name with no openFPGALoader asked, and its `flash` is what loads that board:
see [the boards blit knows](fpga.md#the-boards-blit-knows).

### Permissions on Linux

A probe or a serial adapter that is not yours
to open fails with `LIBUSB_ERROR_ACCESS`, `insufficient permissions` or
`Permission denied`; after a flash fails that way blit points to **Check
the probe and serial port permissions** (`\hn`). It opens a
**Permissions** tab that lists the probes and serial adapters plugged in
(ST-LINK, J-Link, CMSIS-DAP and the Raspberry Pi Debug Probe, FTDI,
Espressif's USB-Serial/JTAG, WCH and Silicon Labs bridges), whether each
is yours to open and whether a udev rule covers it; the serial ports
(`/dev/ttyACM*`, `/dev/ttyUSB*`) and their group; whether you are in
that group (`dialout`, or `uucp` on Arch) and in `plugdev`; and the
commands that fix what is missing:

```
sudo cp ~/.cache/blit/60-blit-probes.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo usermod -aG dialout,plugdev $USER
```

with the rules themselves (written to that file, `MODE="0660"`,
`TAG+="uaccess"`, the USB devices for `plugdev` where the machine has that
group, the serial ports for the serial group it found). The rules also
keep ModemManager off the probes' serial ports
(`ENV{ID_MM_DEVICE_IGNORE}="1"`): it otherwise sends AT commands to each
new `ttyACM` port for several seconds after it appears, so blit's open
fails with "in use by another program" just after a flash, and firmware
that reads its UART sees the AT bytes. blit runs none of the commands:
they need `sudo`, and a group joined counts from the next login.

## Devices

**Show the devices** (`\ h .`) lists the hardware on the desk in one tab:
debug probes, FPGA cables, boot ROMs, power meters, bench instruments,
logic analyzers, CAN adapters and serial ports, under a heading for each
machine. A row is the device's kind, its name and serial number, its
ports, who is using it, and the run configurations it is the board of (or,
for an FPGA cable, the boards openFPGALoader finds on it). Its user is a
debug session, a serial monitor, a flash, a recording of blit's, or a
program outside blit with its process id (`minicom (pid 4121)`). A run
configuration's board whose probe is not there says `not plugged in`. One
that Linux does not let you open says `not yours to open`, or
`ttyACM0 not yours to open` where only its port is shut.

**Choose the probe…** shows the same beside each probe (`in use: debugging
fw`, `not yours to open`), and under the list what to do about the one
chosen. So does the list that a flash opens when several probes fit the
board.

The machines are this one, the project's, those of the other folders open
and of the serial tabs, and those `blit.opt.devices.machines` names
(`{ "labpc" }`, as ssh names them). Another machine's devices are read by
blit's agent there. While the tab is on show the list follows what is
plugged in and out.

- **Enter** lists what the device can do: a serial monitor on one of its
  ports, flash a board it is the probe of, make it the run
  configuration's probe, record with a PPK2, let go of it, its USB
  descriptors. A serial port of this machine also has its [device images and
  updates](#device-updates). An instrument can be connected to, [its traces
  captured](#an-oscilloscopes-traces) and the [supply rails](#supply-rails)
  on it shown, each with its address filled in. Where `.blit/rails.csv` has
  no rail on it, blit offers to add a row to fill in. For a
  device that is not yours to open, the first entry is the fix: the
  [permissions check](#permissions-on-linux), or for another machine's device what to
  run there.
- **x** asks blit's own user of the device to let go of it: a debug session
  ends, a serial tab stays and says `(released)`. (Its command, or Enter on
  the port, opens it again.) A program outside blit is only named.
- **r** looks again, and asks openFPGALoader again which FPGA is on each
  cable. **a** adds a machine until blit is closed.

openFPGALoader is asked only when the tab opens, on **r** and when a cable
is plugged in, and never while something else has a cable or a
microcontroller's board is on one. Without it a cable is listed without its
boards.

### One owner at a time

A probe, a cable or a port has one user at a time, and blit passes it on:
nothing has to be closed by hand. A flash, a [board
action](#board-actions), a read-back or a filesystem image's flash
borrows the board. The debug session ends, the serial monitors on it let go
of their ports, RTT's server and [Vivado's hardware
session](fpga.md#the-ila-tab) close; the tool runs; then each has the device
again. A debug session on a board just flashed starts at the new program's
`main`, its breakpoints kept; after an erase or a failed flash it does not
start again, and says so. An attached session attaches again.

A debugger and a serial monitor share a probe, as they use different sides
of it, and so do monitors on two ports of one cable. A debug session that
starts while RTT's server has the probe takes it over, and the server
starts again when the session ends. A serial monitor opened while a flash
has the port waits, and opens after it.

What would lose data is not interrupted: while a PPK2 records or a CAN bus
is watched, the work that needs that device says who has it and does not
start. Stop what you do not want back (Shift+F5, closing the tab) while it
is lent, and it is not started again.

### A board farm

**Show the board farm** (`\ h : f`) lists the boards that several people
share through [Labgrid](https://labgrid.readthedocs.io) or
[Jumpstarter](https://jumpstarter.dev): each with its other names, whether
it is free, yours or who has it, until when, and its tags. blit asks the
farm's own program, `labgrid-client` or `jmp`, which must be installed and
set up here; one that is not is named, and the other farm is listed all the
same.

- **s** reserves a free board, and releases yours. For one that somebody
  else has it waits in line, in a terminal tab, until the board is yours.
- **p** switches your board's power off and on, **c** opens its console in
  a terminal tab.
- **Enter** lists all that the board can do, *Write firmware to it…* among it: a
  file from this machine is written the way the farm does it (Labgrid's
  `bootstrap`, a Jumpstarter driver that has `flash`), and never while
  something else of blit's uses the board.
- **r** asks again; while the tab is on show it follows by itself.

*Switch my farm board's power off and on* (`\ h : p`) and *Open my farm
board's console* (`\ h : c`) do so from anywhere, for the board you have.
Only a board that you have reserved can be switched or written to, and a
Lua script can only once [hardware is
armed](hardware-tests.md#only-while-armed) for scripts.

Which Labgrid coordinator is `LG_COORDINATOR`'s to say, from the
environment or the project's `.env`, or `blit.opt.farm.coordinator`'s
(`"lab.example:20408"`). Jumpstarter is asked as `jmp login` left it, and a
board is reserved for `blit.opt.farm.lease_minutes` (120). Its power and
console are the drivers called `power` and `serial`, as its examples name
them. A board on another machine that no farm shares is reached over ssh:
see [On another machine](#on-another-machine).

### Scripts and tests on the board

A Lua script can flash the board, talk to its port, measure its current and
check what comes, and run as a test on each board you have:
[Hardware from Lua, and hardware tests](hardware-tests.md). What is connected to
a board for that (a power meter, a CAN bus, a switched USB port) is its
`"bench"` in `.blit/run.json`.

## Flashing the board

![F5 on a board: the firmware built and flashed through its ST-LINK with a progress bar, then stopped at main](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/flash.webp)

"Flash the board" (Command search; **Cmd+Ctrl+B**, Alt+Shift+B where
Ctrl is the editor's key; `gB` in Normal mode) flashes the board of the
run configuration the Run button runs (else the first configuration that
has a board). Its build runs first (the configuration's `build`, else
the Build tab's Build or `make`; when there is none, nothing), and if
that went well, the board's tool, in the output terminal, as a task of
kind `flash`: the Run button and the configuration's row show its stage
and percent as it goes, then what it came to (`Flashed 40.2 KB in 1.83 s,
verified`), and a failure is a problem in the tool's own words. One flash
runs at a time: asked again while the board is being written, blit says "A
flash is under way" and that one goes on.

The tool is the board's `flash`, else the one its probe's kind says:
esptool for Espressif's USB-Serial/JTAG (and for a board with no probe
whose `chip` is an ESP32, or that is only a serial port, such as the
DevKit's USB serial bridge chosen in the probe picker, when an ESP-IDF
build wrote `flasher_args.json`, whose chip it takes), openFPGALoader for an FTDI
chip (a Digilent board), probe-rs for an ST-LINK or a CMSIS-DAP, J-Link
Commander for a J-Link, picotool for an RP2040 or RP2350 (its boot ROM,
or a Pico SDK program's USB serial; and for a board with no probe, or
only a serial port, whose ELF a Pico SDK build made: its `CMakeCache.txt`
says so), dfu-util for an STM32's DFU boot ROM, avrdude for an AVR,
mspdebug for an MSP430, probe-rs for a WCH-Link, wchisp for a WCH chip in
its USB boot loader, OpenOCD for a Tiva's ICDI, a Nu-Link, a KitProg and
NXP's Kinetis (which probe-rs does not know). bossac, teensy_loader_cli,
wlink, pyOCD,
STM32CubeProgrammer, iceprog, icesprog, tinyprog, ecpprog, quartus_pgm,
pgrcmd and xsdb are run where the
board's `flash` names them. Each is run by its path on the machine the
project is on, and blit says so when it is not there. **Program the
FPGA's flash** asks first ("Don't" the first answer), with the command it
runs under the question: what is written stays, and the board starts
from it from then on.

| Tool | What runs |
|---|---|
| esptool | `esptool --chip esp32s3 -p PORT --before default-reset --after hard-reset write-flash --flash-mode dio … 0x0 build/bootloader/bootloader.bin 0x8000 … 0x10000 build/app.bin` (write-flash reads back what it wrote) |
| OpenOCD | `openocd -f interface/stlink.cfg -c 'adapter serial SERIAL' -f target/stm32f4x.cfg -c 'program build/fw.elf verify reset exit'`; an ST-LINK V2 by where it is plugged in, `adapter usb location 6-3`, found by its serial number when the run starts (its serial number is binary, which OpenOCD reads otherwise than the system does: a clone gives it another one); for an ESP32, Espressif's `openocd-esp32` with `program_esp FILE ADDRESS verify` for each file |
| probe-rs | `probe-rs download --chip CHIP --probe VID:PID:SERIAL --non-interactive --verify --reset build/fw.elf` (a `.bin` with `--binary-format bin --base-address ADDRESS`) |
| J-Link | `JLinkExe -NoGui 1 -ExitOnError 1 -USB SERIAL -CommandFile FILE`, the file made for the run: `device CHIP`, `si SWD`, `speed 4000`, `connect`, `loadfile build/fw.elf`, `r`, `g`, `exit` (loadfile reads back what it wrote) |
| openFPGALoader | `openFPGALoader -b basys3 --usb-serial-num SERIAL build/top.bit` (or `-c digilent`), into SRAM; `-f --verify` for the FPGA's flash |
| Vivado (`"flash": "vivado"`) | `vivado -mode batch -nojournal -nolog -notrace -source FILE`, the file made for the run: the hardware manager, the cable whose name has the probe's serial number, the device whose part begins the board's `chip` (`xc7a35t` for `xc7a35tcpg236-1`; else the first of AMD's), `program_hw_devices` with the bitstream into SRAM; for the FPGA's flash, `write_cfgmem` (an `.mcs` beside the file, the bitstream's own SPI bus width as `-interface`), `create_hw_cfgmem` with the board's flash part, `program_hw_cfgmem` (erase, program, verify), then `boot_hw_device` |
| picotool | `picotool load -v -x build/blinky.elf --ser SERIAL -f`: read back, then run; `--ser` the board's serial number (left out for an RP2040's boot ROM, which has none of its own); `-f` always, which reboots a board running the Pico SDK's USB serial into BOOTSEL first and leaves one in BOOTSEL as it is; a `.uf2`, or a `.bin` with `-o ADDRESS` (the flash object's `address`, else the start of flash) |
| UF2 copy (`"flash": "uf2"`) | the `.uf2` beside the ELF copied to the boot ROM's (or another UF2 bootloader's) volume, then done once the board restarts (below) |
| dfu-util | `dfu-util -d VID:PID -S SERIAL -a 0 -s ADDRESS:leave -D build/fw.bin` (DfuSe, the flash object's `address`; without one, `-R` after), the `.bin` (or `.dfu`) beside the ELF; it reads nothing back. An STM32 whose probe is another device (an ST-LINK beside the board's own USB cable), or that names none, is written through its boot ROM: `-d 0483:df11`. For an STM32's DFU boot ROM (DfuSe) with no `address`, where the ELF loads first (`objcopy -O binary` starts the `.bin` there: 0x08000000 on most); the board gone to run what was written before dfu-util's last question, which dfu-util then calls an error (exit code 74), is flashed, the code said in the tab |
| pyOCD (`"flash": "pyocd"`) | `pyocd load -W -t TARGET -u SERIAL build/fw.elf` (a `.bin` with `-a ADDRESS --format bin`), the target the flash object's `device`, else the `chip`, in lower case (its own names, `stm32h743xx`, or a chip's whose pack `pyocd pack install` has added; its gdb server is given the same); it reads nothing back |
| STM32CubeProgrammer (`"flash": "stm32cubeprogrammer"`) | `STM32_Programmer_CLI -c port=SWD sn=SERIAL -w build/fw.elf [ADDRESS] -v -rst` |
| iceprog, ecpprog | `iceprog -d s:0x0403:0x6010:SERIAL -S build/top.bin` into SRAM; without `-S` the flash, read back after (ecpprog the same, for an ECP5 or a CrossLink-NX) |
| pgrcmd (`"flash": "pgrcmd"`) | `pgrcmd -infile impl/top.xcf`: what it does (the device, the bitstream, the cable, SRAM or flash) is the chain file's to say, so it is run every time |
| xsdb (`"flash": { "tool": "xsdb", "script": "software/hw/program.tcl" }`) | `xsdb software/hw/program.tcl`, AMD's debugger with a script of its commands, as [software from a hardware handoff](fpga.md#software-from-a-hardware-handoff) has one: it does what the script says, so it is run every time |
| avrdude | `avrdude -p ATmega328P -c arduino -P PORT -D -U flash:w:build/fw.elf:e`: `-c` is the flash object's `interface` (an Arduino's boot loader: `arduino`, `wiring`, `avr109` or `jtag2updi`, the last two with `-r`, a touch at 1200 baud first), else the programmer chosen as the probe (`-c avrispmkII -P usb:SERIAL`); `-b` its `baud`. Read back after |
| bossac (`"flash": "bossac"`) | `bossac -a -p PORT -e -w -v -R -o OFFSET build/fw.bin` (`-b` too for a SAM3X), the `.bin` beside the ELF at the ELF's own place in the flash, past the boot loader |
| teensy_loader_cli | `teensy_loader_cli --mcu=TEENSY41 -w -v build/fw.hex`: which Teensy is the flash object's `device`; it waits until you press the board's button |
| wlink, wchisp | `wlink -d VID:PID:SERIAL flash build/fw.elf` through a WCH-Link; `wchisp flash build/fw.elf` over USB, to a WCH chip started in its boot loader (BOOT0) |
| mspdebug | `mspdebug tilib 'prog build/fw.elf' 'verify build/fw.elf' reset`: the driver is the flash object's `interface`, else the probe's (`ezfet`, `tilib`, `rf2500`) |
| west (`"flash": "west"`, and every [Zephyr](#zephyr) build) | `west flash -d build --skip-rebuild -r RUNNER --dev-id SERIAL`: the runner is the board's `west.flash`, else the one that drives the probe; `--serial SERIAL` for openocd, `--esp-device PORT` for esp32. What the runner then prints is its own tool's |

What is written is the board's `elf` (else the configuration's
`program`); for an ESP-IDF project (esptool, or OpenOCD for an ESP32),
the files and addresses its build wrote in `flasher_args.json` beside the
ELF (else in `build/`), with its flash options and chip; for an Arduino
sketch's ESP32, those in the `flash_args` its core writes there; a `.bin`
goes to the flash object's `address`. An FPGA's is the board's `bitstream`, else
the newest `.bit` under the folder (else the newest `.bin`). A tool that
writes another kind of file than the ELF takes the one beside it of the
same name, as the Pico SDK writes them (`build/blinky.uf2` and
`build/blinky.bin` beside `build/blinky.elf`); a configuration's program
named without its `.elf` (`build/blinky`, as one made for a folder is)
is the `.elf` beside it. What is written is read before the tool runs:
one that is not there is said, and the board is not touched (picotool
with `-f` would have rebooted it into BOOTSEL first).

### Built on another machine, flashed from this one

The project on another machine ([remote.md](remote.md)), the board on
your desk: `flash = "here"` in the project's `.blit/sync.toml`, which also
says [which files its builds send back](remote.md#files-a-build-sends-back).
"Flash the board" then builds there, brings the image here (whether a rule
names it or not; an ESP-IDF build's every file) with the others the
rules name, those that changed alone, and runs the board's tool on this
machine, in the folder here. An `.elf`, a `.bin` and a `.bit` alike. The
probe picker and the Devices tab list this machine's probes for it, and a
tool that is not installed is looked for, and named, here.

An image that is not the one there now is never flashed. When its build
failed, when the file is gone, when the machine cannot be reached or a
copy cannot be made, blit says why (`Not flashed: there is no build/fw.elf
on box`) and the board is not touched. A bitstream is not loaded
after its synthesis failed, as the one still there is an earlier
design's: "Flash anyway" loads it.

The debugger, Board actions, RTT, the look for a crash dump and west stay
on the project's machine: F5 on such a board says so (a simulated one,
under QEMU, is debugged there as ever), and so does a flash with `west`,
which needs its build folder.

### The UF2 copy

Where picotool is not installed (or the board's
`flash` is `"uf2"`), an RP2040 or RP2350 in BOOTSEL is flashed by copying
the `.uf2` to its boot ROM's volume, found by the `INFO_UF2.TXT` its boot
ROM writes (`Board-ID: RPI-RP2`, `RP2350`), not by its name: in
`/Volumes` on a Mac, `/media`, `/media/USER` and `/run/media/USER` on
Linux. It is copied a piece at a time, each flushed, the Run button
showing the bytes that go into the flash (`Program 52% 16.0/30.8 KB`,
half the file's: a UF2 block carries 256 bytes of flash), and is done
when the volume goes, the boot ROM restarting the board once it has every
block (`Flashed 30.8 KB in 3.02 s`); still there 10 s after, or gone before
its last piece, it failed. A
`.uf2` that is not a UF2, or that has no block of the RP2040's family
for an RP2040, is said before anything is copied. With no picotool and no
volume, blit says so (`picotool is not installed on this Mac, and no
RPI-RP2 volume is mounted: hold BOOTSEL while plugging the board in`);
with two such volumes, which one is the board's is not known, and it
says that. A volume that is mounted and that blit may not read is said so:
macOS asks before a program reads a removable volume, and System Settings
has the answer under Privacy & Security, Files & Folders. macOS may say the volume was not ejected properly as the
board restarts.

Other boards whose bootloader takes a UF2 are flashed the same way with
`"flash": "uf2"` in the board: a SAMD21 or SAMD51, an nRF52840 with
Adafruit's bootloader, an ESP32-S2 or S3 with TinyUF2, any whose volume
has an `INFO_UF2.TXT` naming a UF2 bootloader. Start the board in its
bootloader first (on most, two quick presses of the reset button). The
image is the `.uf2` beside the ELF, or the board's `elf` naming one. A
board whose `chip` says it is no RP2040 or RP2350 is never given to a
Raspberry Pi boot ROM's volume, nor the other way round; which chip a
`.uf2` is for is checked before the copy for an RP2040 alone, as other
bootloaders leave out the blocks that are not theirs.

Vivado, when it is not on the PATH (its `settings64.sh` not sourced),
is looked for where AMD installs it, the newest version there:
`/tools/Xilinx/VERSION/Vivado/bin/vivado` (2025.1 on) or
`/tools/Xilinx/Vivado/VERSION/bin/vivado` (before), and the same under
`/opt/Xilinx` and your home folder's `Xilinx`. A `hw_server` it starts (none was running) is ended with
it, so that openFPGALoader can use the cable at once; one that was
running already is left as it was, and one left by a run that failed or was
stopped keeps the cable for about a minute. Choosing
the board again in the probe picker keeps a board set to Vivado so.

OpenOCD's, esptool's, openFPGALoader's, Vivado's, picotool's,
dfu-util's and iceprog's output reaches the terminal through a pipe, where
each prints the same progress as on a terminal; probe-rs (whose bars are
not drawn at all when its output is not a terminal), pyOCD (whose bar has
no percent there), ecpprog (whose IDCODE and status lines a pipe holds
back until it ends), J-Link Commander, STM32CubeProgrammer and pgrcmd are
given the terminal itself.

### A layout that cannot work

Before anything is written, blit looks at [what the flash will
hold](#what-the-flash-will-hold). A bitstream over the firmware, or
partitions over each other, is asked about first.

### Only if changed

A flash that went well is remembered for the chip
(its probe, or its port), whichever run configuration flashed it, for as
long as blit runs: a hash of what the image puts into the target (an
ELF's loadable segments, so a build that changed only its debug
information is the same image; any other file whole), with the tool,
the probe and the target. "Flash the board" with the same again does
not run the tool, and the row and the button say `Not flashed: unchanged
since the last flash`. Another configuration flashed through the same
probe replaces what is remembered, so flashing A, then B, then A again
flashes A. "Flash anyway" flashes it whatever was flashed before. A
flash that failed, was stopped or whose tab was closed is never
remembered as done, and the board's flash before it is forgotten too;
so is it after anything else that writes the chip: Board actions' erase,
recover and option-byte or eFuse writes, gdb's `load` (a board with no
flash tool, or typed in the console, as are the server's `monitor flash`
commands), and another task that flashes (an ESP-IDF or PlatformIO
project's own Flash). With probe-rs, OpenOCD, pyOCD and
STM32CubeProgrammer, before a flash is skipped or only its changed
sectors are written, the chip is read back (the image's first 16 bytes,
its vector table): one that no longer holds what blit flashed last
(erased, or flashed from a terminal) is flashed whole, and the summary
says `all of it written: the chip no longer held what blit flashed last`.

While F5 or a script waits for a flash whose build still runs, "Flash the
board" says so and leaves that one to go on. If another folder is opened
before the flash's tool starts, the flash is called off, and that is said.

### ESP-IDF secure boot and flash encryption

Before flashing an ESP-IDF
build (esptool, or Espressif's OpenOCD), blit reads the project's
`sdkconfig` with the same checks as **Check secure boot and flash
encryption (ESP-IDF)**, and the chip's eFuses with `espefuse summary` on
the board's port. When the build turns on secure boot, or flash
encryption, and the chip does not have it burnt yet, the bootloader
burns it at the first boot after the flash. Secure boot and release-mode
encryption cannot be undone, so the flash is refused unless the board
has `"actions": { "irreversible": true }` in `.blit/run.json`; then, and
for development-mode encryption, blit asks first ("Don't" first, what the
first boot burns in words, the command under it), once per chip and
setting while blit runs.

### Only the sectors that changed

Flashed once well, a board flashed
again with a changed image (the same tool, probe and target) has only
the flash sectors written whose contents changed. Each sector the new
image puts bytes into is compared with the same sector as the last image
left it (the image's bytes, 0xff where it has none, as an erased sector
reads); those that differ are written whole as `.bin` files in the
project's `.blit/flash/` (ignored by git), next ones joined, and the
summary says how many: `Flashed 40.2 KB in 1.24 s, verified · 1 of 3
sectors written, 2 unchanged`. OpenOCD is given `program FILE ADDRESS
verify` for each run of sectors (each erases only the sectors it
covers), probe-rs a download of each `.bin` at its base address, pyOCD
`FILE@ADDRESS` for each, STM32CubeProgrammer `-w FILE ADDRESS -v` for
each. When every sector changed, none did, the image has bytes outside
the flash (an ELF that loads into RAM), or the tool is another
(esptool, J-Link, picotool, dfu-util, OpenOCD for an ESP32), the image
is flashed whole, as is the first flash after blit starts (what is on
the board is not known before) and "Flash anyway".

The sectors are those blit knows for the board's `chip`: an
STM32H742/743/750/753's 128 KB sectors, eight a bank, bank 2 at
0x08100000 (H72x/H73x one bank; H7A3/B3 8 KB), F2/F4's 16, 64 and 128
KB, F7's, and for the families with small pages (F0, F1, F3, G0, G4,
L0 to L5, U0, U5, WB, WL, C0, H5) 8 KB, a multiple of each of their
pages; an RP2040's and RP2350's 4 KB from 0x10000000; an nRF5x's 4 KB
from 0. The flash object's `sectors` gives another layout, as spans of
COUNTxSIZE from a start, a bank after a `;`
(`"0x08000000:4x16K,1x64K,7x128K;0x08100000:4x16K,1x64K,7x128K"`), and
`"sectors": false` always flashes the whole image. With OpenOCD, the
STM32H7s with two banks (H742/743/753, H745/747/755/757, H7A3/B3) use
its `target/stm32h7x_dual_bank.cfg`, as plain `stm32h7x.cfg` declares
bank 1 alone: bank 2 is then written, and Board actions' erase and
mass-erase clear both banks.

An STM32H7 whose program sleeps from power-on stops the clock of its
core's debug port, and OpenOCD's usual ST-LINK driver then finds no core
(`Cortex-M PARTNO 0x0 is unrecognized`). So for an STM32H7, blit has
OpenOCD tell the chip's DBGMCU to keep that clock on before it looks for
the core, and drives an ST-LINK directly (`interface/stlink-dap.cfg`,
`transport select dapdirect_swd`), which that takes. This needs an
ST-LINK whose firmware is V2J24 or later; an older one works with the
flash object's `"interface": "interface/stlink.cfg"`.

### Connecting under reset

Firmware that turns its SWD pins into GPIO,
sleeps in a low-power mode, or faults as soon as it starts leaves the
probe nothing to connect to: the tool says so (`unable to connect to the
target`, `Error: init mode failed`, `No STM32 target found`,
`DP initialisation failed`). When a flash fails that way, blit says that
**Flash the board, connecting under reset** (`\hU`) holds the chip in
reset while the probe connects, so that none of the firmware has run.
That command flashes the whole image once, through the board's tool's own
words for it: OpenOCD `reset_config srst_only srst_nogate
connect_assert_srst`, probe-rs `--connect-under-reset`, pyOCD
`--connect under-reset`, STM32CubeProgrammer `mode=UR`. The probe's
reset line has to reach the chip's NRST (an ST-LINK on a Nucleo's does).
For a board that always needs it, the flash object's `"under_reset":
true` does it on every flash. A tool with no such word (esptool,
picotool, dfu-util) says so instead of flashing. When even that cannot
reach the chip, **Board actions…** has **Mass-erase a chip that will not
connect** (below).

Debugging such firmware needs the same. **Debug the board, connecting
under reset** (`\dH`) is F5 with the chip held in reset as the probe
connects (and its flash, if F5 flashes it, so too): probe-rs's gdb server
`--connect-under-reset`, OpenOCD `reset_config srst_only srst_nogate
connect_assert_srst`, pyOCD's gdb server `-O connect_mode=under-reset`.
A board session that fails to attach because the probe could not reach
the core says so. The debug object's `"under_reset": true` does it for
every session; with none, the flash object's `under_reset` counts for
debugging too.

If the reset line does not hold the chip, probe-rs times out and blit
says that the probe's RST has to reach the chip's NRST. Some ST-LINK V2
clones only drive that pin for an STM8, whatever it is wired to.

### When the probe and the chip lose data

Long or loose SWD wires lose a word now and then. A flash then fails on
one run and works on the next, with a different message each time:
probe-rs's `Command failed with status SwdApFault`, `RAM contents did not
match`, `Flash content verification failed`, OpenOCD's `** Verify Failed
**`. blit says that it is the link: push the wires in, use shorter ones,
and add a second ground. A slower clock does not always help. When
another program has the probe, blit says that instead, and [the Devices
tab](#devices) names it.

### Programming an FPGA

For a board flashed with openFPGALoader,
"Flash the board" and "Program the FPGA (SRAM)" load the bitstream into
its SRAM (a task of kind `program`), every time: what is in SRAM is gone
when the board's power is, which blit cannot see. "Program the FPGA's
flash" writes it into the board's flash (`-f --verify`), and is not run
again with the same bitstream, as a flash is not.

A soft processor's new program needs no new place and route: it is [put
in the bitstream's block RAM](fpga.md#a-new-program-without-place-and-route)
and loaded.

Through Vivado, the board's flash is written as the part it is, which
Vivado cannot find out by itself: the flash object's `cfgmem`, named as
Vivado's `get_cfgmem_parts` lists it, else the one blit knows for the
board (`"board": "basys3"`: `mx25l3273f-spi-x1_x2_x4`, the Macronix
MX25L3233F of today's Basys 3, which Vivado names so; an older Basys 3
has a Spansion `s25fl032p-spi-x1_x2_x4`). With neither, blit says the
flash part is needed. A part that is not the one on the board fails
before anything is erased, in Vivado's words (`Flash Programming
Unsuccessful. Part selected s25fl032p, but part mx25l3273f detected.`).
The bitstream is written for the SPI bus width it was made with
(`BITSTREAM.CONFIG.SPI_BUSWIDTH`, 1 unless set), which blit reads from it,
as `write_cfgmem` takes no other. After, the FPGA boots from its flash,
and the summary is `Flashed in 54 s, verified` (the time
`program_hw_cfgmem` gives itself).

```json
"board": {
  "probe": {"kind": "ftdi", "serial": "210183A8F2C1", "usb": "0403:6010"},
  "chip": "xc7a35tcpg236-1",
  "flash": {"tool": "vivado", "board": "basys3", "cfgmem": "mx25l3273f-spi-x1_x2_x4"}
}
```

### Espressif's tools

esptool, espefuse, OpenOCD and the gdb for an ESP32 are looked for on the
PATH, then where ESP-IDF (`~/.espressif`, or `IDF_TOOLS_PATH`), Arduino's
ESP32 core and PlatformIO install their own, the newest of each: blit
needs no ESP-IDF shell to start from. An OpenOCD on the PATH that is not
Espressif's (Homebrew's) knows no ESP32-S3, so Espressif's is used where
there is one.

A run configuration's board that names only its probe or its port takes
its chip and its ELF from the project's own Flash or Upload task.

Espressif's gdb is built for some versions of Python (3.8 to 3.14 in its
17.1), and blit debugs through its Python. Where `python3` is another
one, blit looks for one it can use: ESP-IDF's own, Homebrew's, uv's,
pyenv's or python.org's. With none, the debug session says which versions
it takes. (The gdb that Arduino's core has for a Mac is built for Intel
processors, and on Apple silicon needs an Intel Python; ESP-IDF's is
built for both.)

## The microcontroller boards blit knows

95 boards, one table for all of blit: [New project](build-and-test.md#new-projects)'s
Arduino, PlatformIO and Zephyr kinds, a sketch's **Choose the board**, the
chip of an Arduino or PlatformIO build, and the probe picker, which names
a board that has USB ids of its own (or a DAPLink that says its board) and
writes its chip and what loads it into `.blit/run.json`. Any other board
works as before, by its chip, its probe and its tool.

| Board | Chip | New project makes for it |
|---|---|---|
| Arduino Uno R3 | ATmega328P | Arduino, PlatformIO |
| Arduino Nano | ATmega328P | Arduino, PlatformIO |
| Arduino Nano (old bootloader) | ATmega328P | Arduino, PlatformIO |
| Arduino Mega 2560 | ATmega2560 | Arduino, PlatformIO |
| Arduino Leonardo | ATmega32U4 | Arduino, PlatformIO |
| Arduino Micro | ATmega32U4 | Arduino, PlatformIO |
| Arduino Nano Every | ATmega4809 | Arduino, PlatformIO |
| Arduino Uno WiFi Rev2 | ATmega4809 | Arduino, PlatformIO |
| Arduino Uno R4 Minima | R7FA4M1AB | Arduino, PlatformIO, Zephyr |
| Arduino Uno R4 WiFi | R7FA4M1AB | Arduino, PlatformIO, Zephyr |
| Arduino Nano R4 | R7FA4M1AB | Arduino, PlatformIO |
| Arduino Zero | ATSAMD21G18A | Arduino, PlatformIO, Zephyr |
| Arduino MKR WiFi 1010 | ATSAMD21G18A | Arduino, PlatformIO |
| Arduino MKR Zero | ATSAMD21G18A | Arduino, PlatformIO, Zephyr |
| Arduino Nano 33 IoT | ATSAMD21G18A | Arduino, PlatformIO, Zephyr |
| Arduino Nano 33 BLE | nRF52840_xxAA | Arduino, PlatformIO, Zephyr |
| Arduino Due | ATSAM3X8E | Arduino, PlatformIO, Zephyr |
| Arduino Giga R1 WiFi | STM32H747XI | Arduino, PlatformIO, Zephyr |
| Arduino Nano Matter | EFR32MG24B220F1536IM48 | Arduino |
| Adafruit Feather M0 | ATSAMD21G18A | Arduino, PlatformIO, Zephyr |
| Adafruit Feather M0 Express | ATSAMD21G18A | Arduino, PlatformIO |
| Adafruit Feather M4 Express | ATSAMD51J19A | Arduino, PlatformIO, Zephyr |
| Adafruit Metro M4 | ATSAMD51J19A | Arduino, PlatformIO |
| Adafruit ItsyBitsy M4 | ATSAMD51G19A | Arduino, PlatformIO, Zephyr |
| Adafruit Trinket M0 | ATSAMD21E18A | Arduino, PlatformIO, Zephyr |
| Adafruit Feather nRF52840 Express | nRF52840_xxAA | Arduino, PlatformIO, Zephyr |
| Adafruit ItsyBitsy nRF52840 | nRF52840_xxAA | Arduino, PlatformIO, Zephyr |
| Seeed XIAO SAMD21 | ATSAMD21G18A | Arduino, PlatformIO, Zephyr |
| Seeed XIAO nRF52840 | nRF52840_xxAA | Arduino, Zephyr |
| Seeed XIAO nRF52840 Sense | nRF52840_xxAA | Arduino, Zephyr |
| Seeed XIAO MG24 | EFR32MG24B220F1536IM48 | Arduino, Zephyr |
| Teensy 4.1 | MIMXRT1062 | Arduino, PlatformIO, Zephyr |
| Teensy 4.0 | MIMXRT1062 | Arduino, PlatformIO, Zephyr |
| Teensy 3.6 | MK66FX1M0 | Arduino, PlatformIO |
| Teensy 3.5 | MK64FX512 | Arduino, PlatformIO |
| Teensy 3.2 | MK20DX256 | Arduino, PlatformIO |
| Teensy LC | MKL26Z64 | Arduino, PlatformIO |
| Nordic nRF52 DK | nRF52832_xxAA | PlatformIO, Zephyr |
| Nordic nRF52833 DK | nRF52833_xxAA | Zephyr |
| Nordic nRF52840 DK | nRF52840_xxAA | PlatformIO, Zephyr |
| Nordic nRF52840 Dongle | nRF52840_xxAA | Zephyr |
| Nordic nRF5340 DK | nRF5340_xxAA | Zephyr |
| Nordic nRF54L15 DK | nRF54L15 | Zephyr |
| Nordic nRF9160 DK | nRF9160_xxAA | Zephyr |
| Nordic nRF9151 DK | nRF9151_xxAA | Zephyr |
| BBC micro:bit V2 | nRF52833_xxAA | Zephyr |
| NXP FRDM-K64F | MK64FN1M0VLL12 | Zephyr |
| NXP FRDM-KL25Z | MKL25Z128VLK4 | Zephyr |
| NXP FRDM-MCXN947 | MCXN947 | Zephyr |
| NXP FRDM-MCXA153 | MCXA153 | Zephyr |
| NXP LPCXpresso55S69 | LPC55S69JBD100 | Zephyr |
| NXP MIMXRT1050-EVK | MIMXRT1050_hyperflash | Zephyr |
| NXP MIMXRT1060-EVK | MIMXRT1060 | Zephyr |
| TI LP-MSPM0G3507 | MSPM0G3507 | Zephyr |
| TI CC1352R1 LaunchPad | CC1352R | Zephyr |
| TI CC26x2R1 LaunchPad | CC2652R | Zephyr |
| TI LP-EM-CC2340R5 | CC2340R5 | Zephyr |
| TI Tiva C LaunchPad (TM4C123) | TM4C123GH6PM | PlatformIO |
| TI Tiva C LaunchPad (TM4C1294) | TM4C1294NCPDT | PlatformIO |
| TI MSP430G2553 LaunchPad | MSP430G2553 | PlatformIO |
| TI MSP430F5529 LaunchPad | MSP430F5529 | PlatformIO |
| TI MSP430FR5969 LaunchPad | MSP430FR5969 | PlatformIO |
| Renesas EK-RA4M1 | R7FA4M1AB | Zephyr |
| Renesas EK-RA6M5 | R7FA6M5BH | Zephyr |
| Renesas EK-RA8M1 | R7FA8M1AH | Zephyr |
| Renesas FPB-RA4E1 | R7FA4E10D | Zephyr |
| Silicon Labs xG24 Dev Kit | EFR32MG24B310F1536IM48 | Arduino, Zephyr |
| Silicon Labs xG24 Explorer Kit | EFR32MG24B210F1536IM48 | Arduino, Zephyr |
| Silicon Labs Giant Gecko 11 (SLSTK3701A) | EFM32GG11B820F2048GL192 | Zephyr |
| WCH CH32V003 EVT | CH32V003F4P6 | Arduino, PlatformIO, Zephyr |
| WCH CH32V203 EVT | CH32V203C8T6 | Arduino, PlatformIO |
| WCH CH32V307 EVT | CH32V307VCT6 | Arduino, PlatformIO, Zephyr |
| GigaDevice GD32F407V-START | GD32F407VK | Zephyr |
| GigaDevice GD32F450I-EVAL | GD32F450IK | Zephyr |
| GigaDevice GD32VF103V-EVAL | GD32VF103VBT6 | Zephyr |
| Microchip SAM D21 Xplained Pro | ATSAMD21J18A | Zephyr |
| Microchip SAM E54 Xplained Pro | ATSAME54P20A | Zephyr |
| Microchip SAM E70 Xplained | ATSAME70Q21B | Zephyr |
| Microchip ATmega4809 Curiosity Nano | ATmega4809 | PlatformIO |
| Microchip AVR128DB48 Curiosity Nano | AVR128DB48 | PlatformIO |
| Infineon PSoC 6 (CY8CPROTO-062-4343W) | CY8C624ABZI-S2D44 | Zephyr |
| Infineon XMC4700 Relax Kit | XMC4700-F144x2048 | Zephyr |
| ESP32 Dev Module | esp32 | Arduino, PlatformIO, Zephyr |
| ESP32-S3 Dev Module | esp32s3 | Arduino, PlatformIO, Zephyr |
| ESP32-C3 Dev Module | esp32c3 | Arduino, PlatformIO, Zephyr |
| ESP32-C6 Dev Module | esp32c6 | Arduino, Zephyr |
| Raspberry Pi Pico | RP2040 | Arduino, PlatformIO, Zephyr |
| Raspberry Pi Pico W | RP2040 | Arduino, Zephyr |
| Raspberry Pi Pico 2 | RP235x | Arduino, Zephyr |
| STM32 Nucleo-F401RE | STM32F401RETx | Arduino, PlatformIO, Zephyr |
| STM32 Nucleo-F446RE | STM32F446RETx | Arduino, PlatformIO, Zephyr |
| STM32 Nucleo-G474RE | STM32G474RETx | Arduino, PlatformIO, Zephyr |
| STM32 Nucleo-L476RG | STM32L476RGTx | Arduino, PlatformIO, Zephyr |
| STM32 Nucleo-H743ZI | STM32H743ZITx | Arduino, PlatformIO, Zephyr |
| STM32F103 Blue Pill | STM32F103C8 | Arduino, PlatformIO |

PlatformIO's compiler for the WCH boards does not start on a Mac (macOS
refuses the library its assembler loads): build those there with Arduino,
or with PlatformIO on Linux.

## Debugging the board

F5 on a run configuration with a board (one whose `debug` names no
debugger of its own) debugs the board through its **preset**: the board's
`debug`, else the one its probe's kind says (probe-rs for an ST-LINK or a
CMSIS-DAP probe or a WCH-Link, `openocd` for a Tiva's ICDI, a Nu-Link, a
KitProg or a Kinetis, `mspdebug` for an MSP430, `simavr` for an AVR, `jlink` for a J-Link, `esp` for Espressif's
USB-Serial/JTAG, `blackmagic` for a Black Magic Probe). It builds the
configuration (its `build`, as Run does), flashes the board as [Flashing
the board](#flashing-the-board) does (only if the image changed: else the
row says `Not flashed: unchanged since the last flash`), then starts the
preset's gdb server and the cross gdb, resets and halts the board, and
runs to `main` (`app_main` on an ESP32), where it stops. The Debug tab
says *Flashing the board…* meanwhile, and a flash that fails starts
nothing. After a flash the probe is waited for, up to 10 s, until it is
on the USB again (an ESP32's USB-Serial/JTAG comes back only once the
program flashed has started). A board with no flash tool is loaded by gdb itself (`load`,
after the reset). From there it is a debugging session as any other:
breakpoints, steps, the call stack, the variables and the registers, the
debug console (where `monitor ...` reaches the gdb server). An RTOS's
tasks that the gdb server lists are the Debug tab's threads, each with
its own call stack: the OpenOCD preset turns on `-rtos auto` (FreeRTOS,
Zephyr, ThreadX and the others OpenOCD knows, found by their symbols),
and Espressif's has FreeRTOS on by default. With probe-rs, whose gdb
server lists no tasks, the Kernel tab shows where each FreeRTOS task
that is not running is (below). Restart builds, flashes (if
changed), resets and runs to `main` again, the breakpoints kept (the last
session's gdb server is gone before the next starts: the debug panel says
`Waiting for the last session to let go of the probe…` meanwhile, and the
window stays live). Flash the board and Board actions during a session end
it, run once the gdb server has let go of the probe, and start it again
([Devices](#one-owner-at-a-time)). Shift+F5 lets the
board go, and it runs on; the gdb server ends with the session: none is
left behind.

*Attach to the running board* (Command search, or **Attach to the board**
in the Debug tab) connects to the board as it is: nothing built, flashed
or reset; it stops where it is, to look at a hung program, and Shift+F5
lets it run on. (On an ESP32, Espressif's OpenOCD resets the chip as gdb
connects when the program has turned on memory protection, as ESP-IDF's
do, unless it is told the flash's size is 0; attaching tells it so, which
leaves only the core's own breakpoints, two on an ESP32-S3.)

```json
"board": {
  "probe": { "kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e" },
  "chip": "STM32F411CEUx",
  "elf": "build/fw.elf",
  "debug": { "preset": "openocd", "gdb": "arm-none-eabi-gdb", "port": 3333, "main": "main" }
}
```

| Preset | What it starts |
|---|---|
| `probe-rs` | `probe-rs gdb --chip CHIP --probe VID:PID:SERIAL --non-interactive --gdb-connection-string 127.0.0.1:1337`, gdb attached to it; reset with `monitor reset halt` |
| `openocd` | started by gdb itself through a pipe (`target remote \| openocd -c 'gdb_port pipe' -c 'tcl_port disabled' -c 'telnet_port disabled' -f INTERFACE -c 'adapter serial SERIAL' -f TARGET`, an ST-LINK V2 by `adapter usb location` as in flashing, and the target resumed when gdb lets go), the same scripts as flashing takes (the flash object's `interface` and `target`, else the probe's and the chip's) |
| `jlink` | `JLinkGDBServerCLExe -device CHIP -if SWD -speed 4000 -port 2331 -swoport 2332 -telnetport 2333 -select USB=SERIAL -singlerun -nogui`; reset with `monitor reset` |
| `esp` | Espressif's OpenOCD (`openocd-esp32`, else `openocd`) through a pipe, as `openocd`, with `interface/esp_usb_jtag.cfg` and `target/esp32s3.cfg`; Espressif's gdb for the chip (`xtensa-esp32s3-elf-gdb`, `riscv32-esp-elf-gdb`); two hardware watchpoints; to `app_main` |
| `blackmagic` | no server: the probe's own GDB port (`probe.gdb`, which the probe picker writes) as `-iex 'target extended-remote PORT' -iex 'monitor swd_scan'` on gdb's command line, then `attach 1`; loaded by gdb |
| `pyocd` | `pyocd gdbserver -t CHIP -u SERIAL -p 3333 -T 3334` (the chip as pyOCD's target type, in lower case) |
| `qemu` | QEMU started by gdb through a pipe: `qemu-system-arm -M MACHINE -nographic -monitor none -serial none -kernel ELF -S -gdb stdio` (`qemu-system-riscv32` for a RISC-V ELF); ended with the session. With semihosting or RTT shown, QEMU runs beside gdb with its gdb stub on a Unix socket of the session's own in `/tmp` on the machine it runs on (`debug.port` given: that TCP port), so that two sessions at once never meet. Attaching: to a QEMU already running with its gdb port (`-s`, or `-gdb tcp::PORT`) |
| `renode` | `renode --disable-gui SCRIPT -e 'machine StartGdbServer 3333'`, or with no script `-e 'mach create' -e 'machine LoadPlatformDescription @PLATFORM' -e 'sysbus LoadELF @ELF'`; `monitor start`; ended with the session |
| `wokwi` | `wokwi-cli --timeout 0 --gdb-server-port 3333 --elf ELF .` from the project's folder (its `wokwi.toml` and `diagram.json`): Wokwi's simulator on its servers, with the token in `WOKWI_CLI_TOKEN`, paused until gdb attaches (gdb waits up to a minute for its port); ended with the session. Attaching: to a `wokwi-cli -g PORT` already running |
| `simavr` | an AVR, simulated: `simavr -m CHIP -f 16000000 -g 1234 ELF` (the clock is `machine`, in Hz), for the chips simavr has (an Uno's, a Mega's, a Leonardo's; no ATmega4809 or AVR Dx). No server blit drives speaks an AVR's own debugWIRE or UPDI |
| `mspdebug` | an MSP430: `mspdebug tilib 'gdb 2000'`, reset with `monitor reset` |
| `hw_server` | AMD's `hw_server -s tcp:127.0.0.1:3121`, gdb attached to its port for the kind of processor (`port`: 3000 for a 32-bit Arm, which is the default, 3001 for a 64-bit one, 3002 for a MicroBlaze, 3004 for a 32-bit RISC-V); one that is running already is used as it is. No reset: the tool that programmed the FPGA left the processor stopped |
| `west` | a [Zephyr](#zephyr) build's: `west debugserver -d build --skip-rebuild -r RUNNER --gdb-port PORT`, the runner the board's `west.debug`, else one that serves gdb and drives the probe; for a board of QEMU's, `west build -d build -t debugserver_qemu` (port 1234). The gdb is the Zephyr SDK's where the build names it |

The `debug` object's other members: `gdb`, the gdb to use (else the one
for the ELF's machine: `arm-none-eabi-gdb` or `gdb-multiarch` for Arm,
Espressif's for the chip for Xtensa, `riscv32-esp-elf-gdb`,
`riscv64-unknown-elf-gdb`, `riscv-none-elf-gdb`, `riscv64-elf-gdb` or
`gdb-multiarch` for RISC-V, and last the plain `gdb` where it is built
for that architecture too, as Arch Linux's and Fedora's are; one built
with Python goes before one without, as the Arm GNU Toolchain's
`arm-none-eabi-gdb` is; read from the ELF's header, else guessed from
the chip); `port`, the gdb server's (else, for probe-rs, pyOCD, the J-Link
GDB Server and a Renode or Wokwi session it starts, a free port of the
session's own on this machine, so that a server a crashed session left,
or another window's board, is never the one gdb reaches; the ports in the
table above where the folder is on another machine); `machine`,
QEMU's machine (`mps2-an385`, `netduinoplus2`, `olimex-stm32-h405`, ...)
or Renode's platform (a `.repl`). For QEMU with none, the machine is the
one QEMU has for the chip: STM32F100 `stm32vldiscovery`, STM32F205
`netduino2`, STM32F405 `netduinoplus2`, STM32L475 `b-l475e-iot01a`, nRF51
`microbit`, LM3S6965 and LM3S811 their evaluation boards, an ESP32's own
name in Espressif's QEMU; for another microcontroller (an STM32H7) blit
says QEMU has no machine for it and suggests a generic one
(`mps2-an500` for a Cortex-M7); `script`, Renode's
`.resc`, which loads the ELF; `main`, where F5 runs to; and `symbols`,
another image's ELF (from the project's folder) whose symbols gdb adds
once attached (`add-symbol-file`), so that a TrustZone project's secure
and non-secure images are debugged together: `elf` the one flashed and
run, `symbols` the other (flashed by its own run configuration). The run
configuration's own `debug.arguments` and `debug.after`, where it has
them, are laid over the preset's and run after its commands.

Three more are for a processor in an FPGA, whose program lives in memory
and not in a flash, so that programming the FPGA does not bring it:
`"load": true` has gdb load the ELF at each F5 even where the board has a
flash tool (the processor is then only halted, not reset, which would undo
its setup); `init`, a file of gdb's commands run before the load (a DDR
controller set up); and `memory`, how much QEMU gives its machine
(`"128M"`). [Software from a hardware
handoff](fpga.md#software-from-a-hardware-handoff) writes them.

### Time travel under QEMU

*Record the firmware under QEMU* (`\dRq`)
runs the run configuration's board (its debug preset `qemu`) in QEMU's
record mode in a terminal tab: the guest runs deterministically
(`-icount shift=auto,rr=record`), its inputs logged to a file and its
first state kept as a snapshot in a small qcow2 of its own, until the
run is stopped (*Stop the build*) once the bug has happened. The ELF it
ran is kept beside the log, in blit's cache (`qemu-rr/`), so a rebuild
does not spoil the recording. *Replay a QEMU recording…* (`\dRQ`, the
newest, or chosen where there are several) debugs it again with QEMU in
replay mode: the run goes as it went, and Step back, Step back into,
Step back out and Continue backwards work as for rr, QEMU going back to
the snapshot and replaying forward to the step before. A HardFault
caught in a recording can be stepped back to the store that caused it.
QEMU models few of an STM32's peripherals, so this suits logic more
than drivers; ESP32 and RP2040 are not in upstream QEMU. It needs
`qemu-img` beside QEMU.

### Chained sessions

A run configuration's `debug.chain` names other
run configurations, in order, whose sessions start after its own: a
second core, the network core of an nRF53, a bootloader and its
application. F5 starts the configuration's session; once it has first
stopped (at `main`), it is kept aside and the next one in the chain is
built, flashed and started as F5 would start it, and so on. All of them
are then listed under *Sessions* in the Debug tab, with the last in
front, and the configuration that began the chain is chosen again. If a
session in the chain ends before it stops, the rest are not started, and
blit says which one ended.

```json
{ "name": "m7", "program": "build/cm7.elf", "board": { ... },
  "debug": { "chain": ["m4"] } },
{ "name": "m4", "program": "build/cm4.elf", "board": { ... } }
```

The gdb must be 14 or later, built with Python (gdb's DAP is written in
it): where it is not installed, too old, or built without Python, F5 says
so with the machine (`arm-none-eabi-gdb is not installed on this Mac (nor
gdb-multiarch, a gdb built for Arm)`, `arm-none-eabi-gdb on this Mac was built without
Python, which gdb -i dap needs`: the Arm GNU Toolchain's own
`arm-none-eabi-gdb` is one; its `arm-none-eabi-gdb-py`, or a package
manager's `arm-none-eabi-gdb`, has Python), and the same for the gdb
server. When the attach fails, what the server last said as an error
follows gdb's words. In a project on another machine the gdb, the server
and the probe are that machine's.

### The fault report

When the board stops in a fault, wherever it stopped (paused in a hung
board's fault handler, at a breakpoint there, or on its own), a **Fault**
section at the top of the Debug tab says what it is in a line, and the
line that faulted says it too:

```
UsageFault: UNDEFINSTR, undefined instruction; thread stack (PSP); no FPU frame; stacked PC 0x08001a3c in motor.c:212
```

#### Why it last reset

**Show why the chip last reset** (`\h,r`) reads the register the chip keeps
that in and says it in a line, then each flag that is set, what it means,
those that come with another as a matter of course, and how they are
cleared:

```
The independent watchdog ran out (IWDGRSTF)
STM32, GD32 and CH32, read at this stop
```

It is read at each stop, and live while the board runs where the live watch
can be. Starting to debug resets the board, which adds a cause of its own:
**Attach to the running board** (`\ha`) joins it as it is. blit knows the
STM32, GD32 and CH32 families, Nordic's nRF52, nRF53 and nRF91, the RP2040
and RP2350, SAM, Kinetis, i.MX RT, the ESP32s, the FE310 and the K210, by
the names their SVDs have for the register and its fields.

Another chip is described in the project's `.blit/chip.json`, whose rules
are looked at before blit's own (its other units too: [Describing a
chip](#describing-a-chip)):

```json
{ "resets": [ {
    "name": "My SoC",
    "registers": ["SYS.RSTINFO@0xF0001000"],
    "flags": [
      { "field": "WDT", "bits": "2", "cause": "the watchdog ran out", "implies": ["PIN"] },
      { "field": "PIN", "bits": "0", "cause": "the reset pin was pulled low" } ],
    "codes": [ { "field": "CAUSE", "bits": "7:4", "values": { "1": "power came on", "2": "the supply browned out" } } ],
    "none": "nothing is recorded: it was cleared since",
    "cleared": "Write 1 to RSTINFO's bit 31" } ] }
```

A register is named as the SVD names it, `PERIPHERAL.REGISTER`; `@ADDRESS`
and each field's `bits` make it work with no SVD. `flags` are bits, one a
cause, the most telling first; `implies` names those that are set with it
anyway. `codes` are numbers, a cause each value.

#### Interrupts, memory protection and DMA rings

Three tabs show what the chip's units are set to, on an Arm chip and on a
RISC-V one alike. Each is read at a stop; **the interrupts** and **the
rings** are read live too while the board runs, where the live watch can
be (through OpenOCD's Tcl port or QEMU), and the first line says which. A
tab that is open as a session starts opens that connection.

**Show the interrupt priorities** (`\h,i`) lists the interrupts that are
enabled, the most urgent first, and which interrupts which:

```
4 levels that interrupt one another, 2 orders within each
(AIRCR.PRIGROUP is 5)

                            level
number interrupt  priority  -1  0   1   2   3    main code
   -13 HardFault  fixed     ■   ▶   ▶   ▶   ▶    ▶
     8 TIMER0     1         ·   ■   ▶   ▶   ▶    ▶
     0 UART0_RX   2         ·   ·   ■   ▶   ▶    ▶
     1 UART0_TX   3         ·   ·   ■   ▶   ▶    ▶
```

A column is a level. `▶`: it interrupts a handler of that level; `■`: its
own, whose interrupts are taken one after another; `·`: it waits. On a
Cortex-M the levels are what the priority grouping leaves to preempt, as
wide as the SVD's `nvicPrioBits`; UART0's two above share one, and differ
only in their order. On a RISC-V chip with a PLIC a handler is interrupted
only if it turns interrupts on again, so the mark is `▷` and the condition
is said below; each of its contexts has a matrix of its own. What keeps an
interrupt from being taken now is said beside it (BASEPRI, the PLIC's
threshold), and above the table what stops them all (PRIMASK, `mstatus`).
Which are running and which wait is said too, but the PLIC does not tell
which it is handling. **Enter** on one names those it interrupts, those
that interrupt it and those of its level; **a** shows those not enabled.
SysTick is listed whether it runs or not, since reading its control
register clears a flag.

**Show the memory protection map** (`\h,p`) is the address space from its
lowest address, a line for each stretch in which the same holds:

```
                                                     region
address                 size       privileged  user  0  1  2   decided by
0x20000000 - 0x20000fff 4 KB       rw-         ---      ░░ ██  region 2  write-back
0x20001000 - 0x203fffff 4 MB       rw-         rw-      ██     region 1  write-back
```

`██` is the region that decides, `░░` one that covers the stretch but is
overruled: on an Armv7-M MPU the highest number decides, on a RISC-V PMP
the lowest, and on an Armv8-M MPU two that overlap are a fault. Subregions
that are off, the default map, a PMP's locked regions and its Smepmp rules
(`mseccfg`) are taken into account, and the SVD's peripherals are named
where they are. Regions that decide nothing are listed below the map. An
MPU shows one region at a time: blit chooses each in turn (`MPU_RNR`) and
puts the register back, which it can do only while the board is stopped.

**Show the DMA rings** (`\h,d`) follows each descriptor ring of the chip's
DMA from the register that holds its start:

```
6 descriptors of 16 bytes from 0x20000000: 4 the DMA's, 2 the firmware's

    0  □ ■ ■ ■ ■ □
         ↑ the DMA is here

     # whose         at          buffer      bytes
     0 the firmware  0x20000000  0x20000060  64       first, last
→    1 the DMA       0x20000010  0x200000a0  64
```

It says when a receive ring has nothing left for the DMA to fill, when a
ring does not close, and when the DMA is somewhere else. blit knows the
descriptors of the Ethernet controllers of the STM32F1 to F7, H5 and H7,
the CH32, the ESP32, the SAM E5x and E70, Zynq and PolarFire SoC, Kinetis
and i.MX RT, and those of the GDMA of the ESP32-S3, C3, C6 and H2. **a**
adds a ring by its first descriptor, whichever registers the chip has:
`rx_ring`, a pointer to it, or an address; **d** takes it away.

#### Describing a chip

What blit knows of these units is data, and a project adds its own in
`.blit/chip.json`: a soft core's interrupt controller, another protection
unit, a DMA engine of your own. Its descriptions are looked at before
blit's, and read again each time a tab is opened and at each stop.

Its `traces` say how its trace unit is used:
[An instruction trace from the chip](#an-instruction-trace-from-the-chip).

```json
{ "interrupts": [ {
    "name": "My SoC",
    "registers": { "intc": "INTC@0xF0000000" },
    "end": "16",
    "enabled": "@intc[n]", "pending": "@(intc + 4)[n]",
    "set": "@(intc + 0x40 + 4 * n)", "level": "set[7:4]", "order": "set[3:0]",
    "urgent": "low" } ],
  "rings": [ {
    "name": "My DMA", "direction": "receive",
    "registers": { "base": "DMA.BASE@0xF0001000", "current?": "DMA.CURRENT" },
    "head": "@base", "now": "@current", "size": "16",
    "owner": "@at[31]", "buffer": "@(at + 4)", "length": "@at[15:0]",
    "next": "@at[30] ? head : at + size",
    "says": [ { "if": "@at[29]", "say": "error" } ] } ] }
```

`registers` names addresses: `PERIPHERAL.REGISTER`, or `PERIPHERAL` alone
for its base, as the SVD has them; `|` between names to be tried in turn;
`@ADDRESS` for a chip whose SVD does not have it. A description fits a
chip that has them all, but those whose name ends in `?`, and whose `if`,
where it has one, is not 0. `let` names expressions the ones after it use.

Everything else is an expression, with C's operators on unsigned numbers,
and:

| Written | Means |
|---|---|
| `@name`, `@(address)` | the 32-bit word there |
| `$mie`, `$pmpaddr{n}` | a register of the core's, as the debugger names it |
| `x[7:4]`, `x[n]` | those bits of it, or that one |
| `has(x)` | 1 where `x` can be read |
| `known(address)` | 1 where the SVD has a register there |
| `pick(i, a, b, ...)`, `ones(x)` | the `i`-th of the values after it; how many bits are set |
| `irqs`, `priority_bits`, `word` | the SVD's interrupts and `nvicPrioBits`; the bits of a register of the core's |

- **`interrupts`**: for each `n` from `first` (0) to before `end`, its
  `enabled`, `pending`, `active`, `set` (its priority as the register has
  it), `priority` (as it is shown), `level` and `order`, and `never` where
  a priority is never taken. `urgent` says whether the `low` or the `high`
  level comes first, `nests` on what condition one interrupts another,
  `held` what keeps one from being taken. `fixed` lists the core's own.
- **`protection`**: `on`, `count`, and for each region `n` its `region` (1:
  it is in use), `start`, `size` and each mode's `access`: `r`, `w` and `x`,
  joined with `|`. `parts` and `off` are its subregions, `wins` which of two
  that overlap decides (`last`, `first` or `none`), `spans` what holds where
  no region does. `select` names the `register` that chooses a region, and
  the addresses it then `shows`.
- **`rings`**: from `head`, each descriptor at `at` (the `i`-th): `owner`
  (1: the hardware's), `buffer`, `length` and `next`, 0 where it ends. `now`
  is where the DMA is, `hardware` and `software` what the two are called.

`says` and `notes` are words about a region or a descriptor and about the
whole, each with an `if`; `{expression}` in them is worked out. `each` is
for several of a kind: up to `most`, `t` their number, while its `if`
holds. blit's own descriptions, in src/editor/chiprules.cpp, are examples.

#### Memory compared

**Take a memory snapshot…** (`\h,m`) keeps a stretch of the stopped
board's memory: an expression (`rx_buf`, `*motor`: the whole object), or an
expression or an address and a length (`rx_buf, 32`, `0x20000000, 4K`, up
to 16 MB). One with a register in it that reading changes is refused, and
says which. The last 50 are kept with blit's state for the project, so one
from yesterday's build is there today.

**Compare two memory snapshots…** (`\h,c`) asks for the earlier one, then
for another, or for **the memory now**, which is read again at each stop.
The tab has them side by side, sixteen bytes a row, the bytes that differ
in the accent colour, rows that are the same folded away. **n** and **N** go
to the next and the last row that differs, **a** shows every row or only
those. Two that overlap are compared address by address; two that do not
(the same buffer, moved by a new build), from the start of each.

#### Peripherals

A board whose run configuration names its SVD (`"svd":
"STM32H743.svd"` in its `board`, from the folder) has its peripheral
registers to look at while it is stopped. **Show the peripherals** opens a
tab of the chip's peripherals (from the SVD: `derivedFrom`, `dim` arrays
and clusters as it says), a line each with its base address. Enter on one
opens it: each register read with the debugger (`readMemory`, the word it
is in), its value, and under it each field, its bits, its value and the
name the SVD gives that value (`IMPLEMENTER [31:24] = 0x41  ARM`). After
the value comes the one it has after a reset, where the SVD says it
(`(reset 0xa8000000)`), and a field that differs from its own says that
too: `MODER1 [3:2] = 0x1  Output  (reset 0x2 Alternate)`. A
register that reading changes is never read unasked, and says so: the
SVD's `readAction` (a status register that clears as it is read), and the
ones vendors' SVDs leave unmarked, which blit knows by name (a UART's,
SPI's or I2C's data register, whose read takes the received byte and
clears RXNE and ORE; an ADC's, the RNG's, SDMMC's and DCMI's FIFOs, USB
OTG's GRXSTSP and others). The board's `"svd": { "path": "...",
"no_read": ["USART2.DR"] }` adds more; a write-only one is
not either. Those open are read again at each stop. While the board is
stopped, **Cmd+I** (Vim's `K`) on `PERIPH->REG` in the source (as CMSIS's
headers name them: `USART2->CR1`) shows that register: its address, size,
access and description, its value now and after a reset, and its fields (in hex, as the tab
writes them).

Without `board.svd`, the SVD of the chip's pack is used when *Find the
pack for this chip…* has fetched it before; an ESP32's, for which there is
no such pack, is the one Arduino's ESP32 core (or PlatformIO's copy)
installs. On a Cortex-M (as the SVD's
`<cpu>` says, else as its registers say at a stop) the core's own
peripherals are added after the chip's, at the architecture's addresses,
so a board with no SVD at all still has them: **NVIC**, each interrupt's
enable, pending, active and priority (as wide as the SVD's
`nvicPrioBits`), named from the SVD's interrupts (`USART2`); **SCB**, with
CPUID, ICSR, VTOR, AIRCR, the handler priorities and the fault status
registers; **SysTick**; and the **MPU** (the v6-M, v7-M or v8-M layout:
RNR chooses the region RBAR and the rest show). A chip's own SCB, SysTick
or MPU, where its SVD has one, stays in their place; its NVIC gives way.

The tab's keys, while the board is stopped:

- **F2** on a register writes it whole (a number: `0x1234`, `0b101`,
  `42`); on a field, its named values to choose from (or a number), and
  only that field is written: the register is read, the field changed in
  it, and written back, with the bits of the other fields that a 1 clears
  or a 0 sets (the SVD's `modifiedWriteValues`: `oneToClear`, ...)
  written as the value that leaves them as they are. Read-only fields and
  registers, and a field of a register that cannot be read (or that
  reading changes), say why not.
  The register is read again after.
- **Right** and **Left** open and shut a peripheral (Enter too); **Enter**
  on a register reads it again, even one that reading changes.
- **r** reads the open peripherals again, and the register under the
  cursor even where reading it changes it.
- **h** shows values in hex, binary or decimal in turn.
- **p** pins the peripheral to the top (kept in the folder's session).
- **/** filters by the name of a peripheral, its group or a register;
  nothing typed shows them all.

Values that changed since the stop before are in the accent colour.

#### Live watch

**Watch live…** adds an expression, a global's or a
static's (`motor.speed`, `samples[3]`, `state`), to the **Live watch**
tab, whose values update by themselves while the board runs:

```
Live watch · 10 Hz · OpenOCD's Tcl port · running
total  = 2726724423  unsigned int  0x20000000
mode   = RUN (1)  enum mode  0x20000004
gains  = {1, 0.5, 0.25}  float [3]  0x20000008
```

At a stop, the debugger says what each expression is: its address, its
size and its type (gdb's `ptype/o`, a struct's members named: `{speed = 1.5,
error = -3, ...}`); then its bytes are
read through a second connection to the board's server, which gdb cannot
give while the board runs: OpenOCD's Tcl port (`read_memory`; OpenOCD
serves gdb and this at once, and a Cortex-M reads its memory while it
runs), or QEMU's QMP (`xp`). A session started while the tab has
expressions (or registers are shown in the source, or the program has an
RTOS the [Kernel tab](#while-the-board-runs) reads) opens that connection;
one started with none reads from the next session on. probe-rs's gdb server holds the probe alone, so for an
ST-LINK or CMSIS-DAP board live watch needs `"debug": "openocd"` in its
`board`; J-Link and pyOCD are not had yet. An ESP32's, an ESP32-S2's and an
ESP32-S3's memory can be read only while the program is stopped (their
cores are Xtensa's, which read it for the debugger themselves): the tab
says so while it runs, and has the values as of the last stop. Values are read only while the
tab is in front, and the tab is drawn again only when one changes; those
that changed in the last read are in the accent colour. Expressions are
kept in the folder's session.

The tab's keys: **a** adds an expression, **Enter** changes the one under
the cursor (nothing typed takes it away), **d** or **Delete** takes it
away, **h** shows values in hex or not, **+** and **-** change the rate
(1, 2, 5, 10, 20, 50, 100, 200, 500 or 1000 reads a second; 10 at
first; how fast the server answers is the real limit), **p** plots the
values (or stops plotting them), **t** sets the trigger, **r** arms a
single capture again.

#### Probes in the source

**Probe this** (`\dl`) on a global or a
static in the editor (the name the cursor is in, a member's path with
it, or the selection) adds it to the live watch and draws it in the
source: while the board runs, each line in view that names it ends with
its value, the least and most it has been since the session began, and a
sparkline of its last 24 reads, taken at the live watch's rate. At a
stop the inline values take their place. (On an ESP32, ESP32-S2 or ESP32-S3
the value is the last stop's, and says so.) Probes are read whatever tab is
in front. A local can't be probed, since its address is only its frame's
or it lives in a register: blit asks gdb where the name lives and says
so on its lines instead of showing a stale value. **Probe this** on a
probed name removes it; **Remove the probes** (`\du`) removes them all.
Probes last as long as blit runs, as the live watch's expressions do.

#### Registers in the source

**Show registers in the source (or hide them)** (`\h,s`) draws the chip's
registers, which its SVD names (see [Peripherals](#peripherals)), after the
lines in view that read or write them:

```
TIMER0->CTRL = TIMER_CTRL_EN;       ● CTRL = 0x00000001  EN=1
BOARD_LEDS = n & 3;                 ● LED0 = 0x00000002  LED1=1
if (UART0->DATA) return;            ● DATA: not read: reading it changes it
```

After its value come the fields the line names, or, where it names none,
those that changed and those that are not zero, up to four (`+3`: how many
more). While the board runs they are read live, as often as the live watch
is and through the same connection (OpenOCD's Tcl port or QEMU); with
another debug server, and on an ESP32, ESP32-S2 or ESP32-S3 (whose memory
can be read only while the program is stopped), they are read at each stop,
and say `(at the last stop)` while it runs. What changed is in the accent colour: at a stop,
since the stop before; while it runs, since the last stop. Only the
registers named in view are read, each whole, in one access of its own
size, and never one that reading changes or one that is write only: those
say so.

A register is found however the source spells it: CMSIS's `GPIOA->ODR`,
the Pico SDK's `sio_hw->gpio_out`, GigaDevice's `GPIO_OCTL(GPIOA)`,
SiFive's `GPIO_REG(GPIO_OUTPUT_VAL)`, ESP-IDF's `GPIO_OUT_REG`, Rust's
`dp.GPIOA.odr`; and through the project's own macros (`BOARD_LEDS`
above), which blit expands from the file, the headers it includes and the
`-D`s of its compile command, down to the address. The hover (**Cmd+I**,
Vim's `K`) knows them the same way. C, C++ and Rust sources have them.

They are off at first, since a chip's SVD may not say that reading one of
its registers changes something: `"svd": { "no_read": [...] }` names more
of those. `blit.opt.debug.registers = true` in `init.lua` shows them in every
session. The connection that reads them live is opened as a session starts,
if they are shown (or the live watch has expressions, or the program has
an RTOS) by then.

#### The live watch as a scope

**Plot the live watch** (**p** in its tab,
`\hw`) writes every read's values to a VCD in blit's cache, which a wave
tab beside it follows, each value an analog lane (an array's elements one
each, `gains_0`, `gains_1`, ...; a struct's bytes are not plotted). While
it is plotted, the values are read whatever tab is in front. With no
trigger it rolls: each read is added at the end, as the serial monitor's
plot does. **Set the live watch's trigger…** (**t**, `\hW`) takes one of
its expressions, an edge and a level, and how many samples to keep
before the edge and to take from it:

```
total rises 2147483648 pre 50 post 200 single
motor.speed falls 0
error crosses 10 pre 0 post 500
```

`rises` is a read below the level followed by one at or above it,
`falls` the other way, `crosses` either. The plot then shows only the
capture: the samples before the edge (as many as were read, up to
`pre`), the one that met it and those after it, its time 0 the first of
them, with a `trigger` lane that steps to 1 at the edge. In normal mode
(the default) each new edge's capture takes the last one's place; with
`single` the first is kept and the trigger waits until **r** arms it
again. An empty trigger goes back to rolling. The tab's first line says
the trigger, how many samples were read and how many captures made.
Reads come no faster than the server answers each (a few hundred a
second through OpenOCD's Tcl port at best), so an edge shorter than
that between two reads is not seen.

**Show the fault report** (that section's row, or Command search) opens
it wide in a tab: every bit set in words, the stacked frame and the
faulting address where it is valid. Enter on the stacked PC (or LR,
mepc, EPC1, A0) shows its source and its instructions: the faulting
frame chosen in the call stack where gdb unwound through the exception,
else the line the ELF names, with the disassembly in the tab beside it.
The section goes when the board runs on.

- **Cortex-M.** A stop with IPSR 3 to 7 (HardFault, MemManage, BusFault,
  UsageFault, SecureFault), or in a fault handler by its name (CMSIS's
  `HardFault_Handler` and the rest, the Pico SDK's `isr_hardfault`,
  libopencm3's `hard_fault_handler`). The report reads CPUID, CFSR, HFSR,
  MMFAR, BFAR and AFSR (`0xE000ED28` to `0xE000ED3C`), and on ARMv8-M
  with the Security Extension SFSR and SFAR; EXC_RETURN from LR, else
  from gdb's frame for the exception: which stack the core stacked the
  frame on (PSP, or MSP at the exception's entry) and whether it stacked
  the FPU's state (26 words, not 8); then the stacked R0 to R3, R12, LR,
  PC and xPSR, and the stack pointer before the exception. A HardFault
  forced from a configurable fault says which. An imprecise bus fault
  on a Cortex-M3 or M4 says that `ACTLR.DISDEFWBUF` makes such faults
  precise (or that it is set already). A Cortex-M0, M0+ or M23 has no
  fault status registers: the report says so and gives the stacked
  frame.
- **RISC-V.** A stop in the trap handler (its PC in the function at
  mtvec's base) for an exception: mcause named from the privileged
  specification, mepc, and mtval (the faulting address, or the
  instruction's bits, as the cause has it).
- **Xtensa (ESP32, ESP32-S3).** With a debugger attached, ESP-IDF's panic
  handler sets a breakpoint at the instruction that faulted and returns
  to it, so the board stops there: EXCCAUSE (named as ESP-IDF names it,
  `StoreProhibited`), EPC1 and EXCVADDR, from the core's registers.
  Stopped in the panic handler itself, they come from the frame it was
  given (`xt_unhandled_exception`'s or `panicHandler`'s `frame`), with
  A0's return address; ESP-IDF's own causes (an interrupt watchdog, a
  double exception) are named. On a RISC-V ESP32 (C3, C6) the same:
  stopped at the breakpoint ESP-IDF's panic handler has the debugger set
  (the PC at mepc, by a trigger), mcause, mepc and mtval from the core's
  registers; in the panic handler, from its frame.

The registers come from the debugger's Registers scope and the memory
from its readMemory, so any of the presets' gdbs gives them; the names
come from the board's ELF, read off the main thread. On QEMU every bus
fault is precise, a store's too (a real Cortex-M3's write buffer makes a
store's imprecise).

### Cycles, pins and clocks

**Count cycles between stops (DWT), or stop counting** (`\hy`), at a
stop of a board's session, starts the Cortex-M's cycle counter (DEMCR's
TRCENA, DWT_CTRL's CYCCNTENA) from zero; at the next stop (F5 on to a
breakpoint on the second line) blit says how many cycles ran, and the
time at the core's clock: `Since the last stop: 12345 cycles, 30.9 µs at
400 MHz`. The counter is zeroed again at each stop, so each breakpoint
after says the cycles since the one before, until the command is run
again. The clock is the board's `swo.cpu_hz`, else the firmware's
`SystemCoreClock`, read at each stop. The counter runs through
interrupts and is 32 bits (10.7 s at 400 MHz); an M0 or M0+ has none.

**Measure cycles over the selected lines (DWT)** (`\hY`) does the same
between two lines without placing breakpoints by hand: it puts
breakpoints of its own (hollow until the debugger takes them, and never
saved with the folder's session) on the first and the last line selected.
At the stop on the first it starts the counter and goes on by itself; at
the stop on the second it says the count after that line, *4210 cycles,
10.5 µs at 400 MHz from line 12*, and takes its breakpoints away. Its breakpoint on the first line goes as
soon as counting starts, so a line that runs again before the second,
such as a `for` line whose loop test is at the bottom (at `-O1` gdb puts
that line at the loop's start and at its back edge), does not stop on
each pass: every stop's halt and resume would add some 35 cycles to the
count. A line that already had a breakpoint of yours keeps it; its stops
before the second line go on counting, and the count says how many there
were. The count includes the few
cycles the core takes to leave the first line's breakpoint: on an H743,
26005 from the `for` line of a loop the chip itself timed at 25997, and
26012 from the line before it. **Measure cycles from this line**
(`\hA`) and **Measure cycles to this line** (`\hE`) choose the two
lines one at a time, from the cursor, for lines too far apart to select.
If the session is already stopped on the first line, counting starts at
once. Ending the session takes the breakpoints away too.

**Show the GPIO pins** (`\hg`) opens a **GPIO** tab: one list of what each
pin of the project is for, by port. A pin has the project's name for it,
its signal, and the line that sets it, and while a board is stopped, the
mode it is really in and its level:

```
PA0   BUTTON  GPIO_Input   input  in 1                                              blinky.ioc:12
PA2           USART2_TX    AF7 push-pull, low speed  in 1                           blinky.ioc:13
PA5   HEATER  GPIO_Output  input  in 0                     ✗ set to be an output    blinky.ioc:16
```

A pin in another mode than the one it is set to is marked, with what it is
set to be, and the top of the list says how many are. A GPIO that the
project does not give a direction may be an input or an output, and
nothing is marked where the project does not say a mode (a pin only the
sources name, an oscillator's).

The names come from whichever of these the folder has, read as they are on
disk, and again as one of them is saved:

- its CubeMX project (the `.ioc` in front, else the folder's own, else the first below it);
- its devicetree: the one [Show the devicetree](#devicetree) was last used on, else the newest Zephyr build's, else the folder's only board;
- the pins its C, C++ and Rust sources name (`LED_Pin` and `LED_GPIO_Port`, `#define LED PA5`);
- its FPGA constraint files, under a heading of their own.

What cannot be read is said at the top, and the rest is still listed.

| Key | |
|---|---|
| `Enter` | Go to the line that sets the pin, else to the one that names it |
| `a` | Assign it, in the `.ioc` as [Pins](#stm32cubemx-projects-ioc) does, or in the devicetree as [its pins](#devicetree) do |
| `r` | Read the project and the registers again |

The modes are read at every stop (MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR,
AFRL, AFRH): the mode (input, output, analog, an alternate function by
number), output type, speed and pull, and the input and output levels. The
ports and their addresses are those of the board's SVD, for any chip with
this layout of registers (GigaDevice's and Artery's too), else those of the
board's `chip` (STM32's families but the F1). Another chip's list has the
names alone. A port whose clock is off has no registers to read (an STM32H7
answers with whatever was last on the bus), and is said to be off.

**Show the PIO state machines** (`\hI`) opens a **PIO** tab for an
RP2040 or RP2350 (the board's `chip`; or any chip whose SVD names PIO0,
PIO1 and PIO2), read at every stop: for each block its IRQ flags, and for
each of its four state machines whether it runs (or is stalled), its
program counter and the instruction there, disassembled as pioasm's
disassembler writes it with the side-set and delay the machine is set up
for (`jmp !x, 11 side 1 [1]`), its FIFOs' levels against their depth (8
when joined), its clock divider, wrap and autopush or autopull
thresholds, and what FDEBUG says has gone wrong since it was cleared (a
pull from an empty TX FIFO, a push to a full RX one). The RX FIFOs are
never read (a read pops one), nor the instruction memory (it cannot be
read). The program a machine runs is found among the project's: pioasm's
headers (`ws2812.pio.h`, which the Pico SDK's `pico_generate_pio_header`
writes in the build folder, or one kept beside the source), and a `.pio`
with none, assembled by pioasm for this; the one whose wrap the
machine's lies at, holding the machine's instruction where the machine is
(a jump's target moved by where it was loaded). Its name and its
instruction's line in the `.pio` follow (`· ws2812 +1 (ws2812.pio:12)`);
Enter goes there. `r` reads it all again.

#### PIO programs

A `.pio` file is coloured by the assembly grammar (its
directives, labels, instructions, `;` comments), and checked by pioasm
as it is opened and saved: its errors in the Problems tab, under
"PIO (pioasm)", at their line and column. pioasm is the PATH's, else the
one the Pico SDK's CMake built in the build folder (`build/pioasm`), the
Pico extension for VS Code's (`~/.pico-sdk/tools/VERSION/pioasm`), or
PlatformIO's (`tool-pioasm-rp2040-earlephilhower`); with none, nothing is
said.

**Show the clock tree** (`\hc`) opens a **Clock tree** tab: the CubeMX
project's RCC settings in the folder (the oscillators, PLL1's /M, ×N and
P, Q, R, SYSCLK and its source, the AHB and APB dividers, with the
frequencies CubeMX stored), and, at a stop of an STM32H7 board's
session, the same worked out from RCC's registers as the firmware left
them (CR, CFGR, D1CFGR to D3CFGR, PLLCKSELR, PLL1DIVR, read at every
stop): what CubeMX was told and what the chip runs at, one above the
other. HSE's frequency comes from the .ioc's `HSE_VALUE`.

## The logic here, its hardware on the board

An application's logic can be built and run on this machine, while the
functions of its hardware layer (a HAL, a BSP, drivers) are carried out
by a real board. A small program on the board waits to be asked for a
call, makes it and sends back what it gave. A change of the logic then
takes a compile here, not a flash, and the board keeps what it was set
to.

"Set up logic to run here, its hardware on the board…" (`\hhhs`) asks
for the header that declares the hardware's functions, the source with
the logic's `main`, and how the board is reached. It writes
`.blit/hostlogic.json`, yours to change:

```json
{
  "active": "thermostat",
  "configs": [
    { "name": "thermostat",
      "logic": { "sources": ["app/main.c", "app/control.c"], "incdirs": ["app", "hal"] },
      "hardware": { "headers": ["hal/hal.h"], "board_files": "board_calls", "slow_ms": 5,
                    "calls": { "delay_ms": "here",
                               "fifo_read": { "data": "out[8]", "slow_ms": 20 } } },
      "link": "serial:/dev/ttyACM0 115200" }
  ]
}
```

| Command | Keys | What it does |
|---|---|---|
| Run the logic here, its hardware calls on the board | `\hhhr` | builds the logic, reaches the board and starts the logic in a terminal, with its calls in a tab |
| Replay the recorded hardware calls… | `\hhhp` | the same with no board: a recording answers |
| Show the hardware calls | `\hhhh` | the tab of its calls |
| Keep the recording of the hardware calls… | `\hhhk` | the last run's calls copied into the project |
| Set up logic to run here, its hardware on the board… | `\hhhs` | above |
| Choose the logic that runs here… | `\hhhc` | which one the others mean, where there are several ([your choice](hdl.md#which-configuration-is-used), the file left as it is) |
| Edit the logic that runs here | `\hhhe` | opens `.blit/hostlogic.json` |
| Stop the logic and let go of the board | `\hhhx` | ends the logic and the link |

**The board's program** is made of your hardware layer's own sources,
the four C files blit writes in `board_files` (`blit_board_calls.c`,
`blit_board.c` and their headers), and a `main`:

```c
#include "blit_board.h"

int main(void) {
    board_init();                          /* the clocks, the pins, the UART */
    blit_board_serial(uart_get, uart_put); /* over serial alone */
    for (;;) blit_board_serve();
}
```

`uart_get` gives a byte that has come, or -1; `uart_put` sends one.
Build and flash it as any other program. It is C99 with nothing of a
processor, a compiler or a library in it. Until the board answers, the
tab says what is waited for, and the logic starts by itself once it
does. When the header changes so that calls are carried otherwise, the
files are written again and the logic waits for the board's new program:
the two sides never disagree about what a call means.

**A save** of a source or a header the logic was built from compiles
what it reaches and starts the logic again. The link stays open and the
board is left running, so what the last run set in the hardware stays
set. A source that does not compile is in the Problems list, and the
logic built before it goes on.

**The calls' tab** lists each function with its calls, its typical and
its worst time, and then the calls themselves with their arguments, what
they gave, and when. A time is the whole call's, as the logic waited for
it. `slow_ms` is the limit, for all or for one function. A function over
it is marked, with how often. Where the bytes alone take longer than the
limit, it is said to be too slow for this link: no change of the board's
code will help, a faster port or a probe may. In the tab:

| Key | What it does |
|---|---|
| Enter | goes to the function's declaration |
| `f` | shows one function's calls alone, or all again |
| `r`, `s` | starts the logic again; stops it and lets go of the board |
| `k`, `p` | keeps the recording; replays one |

**A recording** is kept of every run (the last two, and those you keep,
as text files with a `.calls` ending). Replayed, each call is given what
the board gave then: in the recording's order for as long as the logic
asks for the same, else what the same call gave where it was made at
all. The first call that differs is said, so a recording also tells
whether a change of the logic changes what it does to the hardware.
Answers come at once, and the times shown are the board's.

**The link**, `"link"`:

| Value | What it is |
|---|---|
| `"serial"`, `"serial:/dev/ttyACM0 115200"` | the board's port, or this one; 115200 8N1 unless it says |
| `"probe"` | the memory of the running board, through the tool of its run configuration's debug preset: OpenOCD, probe-rs, pyOCD or J-Link's server (also QEMU's and Renode's own) |
| `"gdb:HOST:PORT"`, `"openocd:HOST:PORT"` | a gdb server, or OpenOCD's Tcl port, that runs already |

Over a probe the board needs no UART: blit writes a call into
`blit_board_box` in its memory and reads the answer there. It finds it
in the board's program, `"elf"` (else the run configuration's). A server
that cannot read a processor's memory while it runs has it stopped for
each access, and that is counted in the times. Lost or spoiled bytes on
a port are found by a checksum and sent again, and a call is never made
twice for that. The port or probe is one the [Devices view](#devices)
lists: flashing borrows it, and the logic starts again after. A link
that writes to the board needs [hardware armed](hardware-tests.md) when
a script opens it.

**What can be carried**: numbers, `bool`, enums, floats, text, structs
of these, fixed arrays, and pointers to them. A pointer to `const` goes
to the board, another comes back. How many a pointer has is taken from a
parameter named as a length beside it (`length`, `len`, `size`,
`count`…), and `"calls"` says it otherwise: `"out[6]"`, `"in[2 * n]"`,
`"inout[length]"`, or `"handle"` for a pointer that is only the board's
own to follow. A function that is `"here"` is not carried: the logic has
its own. What blit cannot carry it leaves out, and the tab says why;
logic that calls it does not link, with that sentence.

The logic is compiled by `compiler` (`cc`; `cxx` for C++) with `cflags`,
`defines` and `ldflags`, and is given `args`. For a project with a build
of its own, `"build"` is its command, `{files}` in it the two sources
blit adds, and `"program"` is what it makes.

What it cannot do:

- The board cannot call the logic: an interrupt's or a driver's callback
  has nowhere to go. Have the logic ask (`button_pressed()`).
- A variable the hardware layer shares (`extern`) and its inline
  functions and macros that touch registers are not calls: the logic
  sees this machine's.
- One call is made at a time, and each waits for the link: about two
  milliseconds at 115200 baud, and 9 more for each 100 bytes.
- On a processor with a data cache, `blit_board_box` has to be in memory
  that is not cached, or a probe reads what was there before.
- A call may take 512 bytes with its answer (`BLIT_BOARD_ROOM` on the
  board's compile raises it), and 5 seconds (`"answer_ms"`).
- The project and the board are on this machine. Closing the calls' tab
  ends the run.

It has been run on QEMU's emulated Arm (Cortex-M3) and RISC-V (FE310)
boards, over their serial ports and through QEMU's gdb server, and on an
STM32H743 through an ST-LINK V2 and OpenOCD, where a call took about 7
milliseconds and 2 more for each 100 bytes. The other three probe tools'
servers have not been tried with a probe, nor a real board's serial port.

What blit makes for a run is in `.blit/hostlogic/NAME`, which git is
told to leave out.

## Where the bytes are

**Show where the bytes are** reads the board's firmware (the run
configuration's `board.elf`, else its program) and the map the linker
wrote beside it (`fw.map` or `fw.elf.map`, else the newest `.map` in its
folder; GNU ld's and LLD's are both read), and shows them in the Size tab
of the [binary inspector](binaries.md) as a tree, with a treemap beside it:

![where the bytes are: a Cortex-M firmware as a tree of region, section, object and symbol, with a treemap](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/sizes.png)

```
FLASH 4.0 KB of 512 KB (0.8%) · RAM 352 B of 128 KB (0.3%)
from fw.map (GNU ld map)
▾ FLASH  4.0 KB
  ▾ .text  3.9 KB  97.7%
    ▾ libg_nano.a(libc_a-nano-svfprintf.o)  1.1 KB  27.1%
        pulled in by libg_nano.a(libc_a-snprintf.o) (_svfprintf_r)
      ▸ .text  1.0 KB  94.7%
    ▸ main.o  74 B  1.9%
    .data (its load copy)  84 B  2.1%
▾ RAM  352 B
  ▸ .bss  268 B  76.1%
  ▸ .data  84 B  23.9%
▸ Discarded input sections  390 B
```

Each memory region holds its output sections, each section the objects
and archive members in it (a member says which file and symbol pulled it
in), each of those its input sections, and those their symbols. A
section copied from flash to RAM at startup is in both: where it runs,
and as its load copy where it is stored. With no map, the ELF's sections
and symbols are shown.

**Enter** opens or shuts a node, and the treemap shows the children of the
one opened, two levels deep; on a symbol or input section it opens the
source the ELF says it is from. **Backspace** shows the treemap's parent,
**t** puts the treemap over the whole page or away, **s** sorts by name or
by size, and **/** shows only the nodes whose names have what is typed,
with those above them. The other tabs have the firmware's
[sections, bytes, symbols and instructions](binaries.md).

Each build blit runs, and each showing, keeps the firmware and its map at
the commit they were built from. **Compare the sizes with an earlier build…**
lists them, with the project's commits: the one chosen, which blit builds if
it was not kept, is compared with this build ([An earlier build](binaries.md#an-earlier-build)),
and each node says how much it grew or shrank (new or gone), the
biggest movers first. The maps an older blit kept by date are listed too.

## Linker scripts

In a GNU ld script (`.ld`, `.lds`), the Outline lists its MEMORY
regions, each with its origin and length, and its output sections, each
with the region it goes to and the one it is loaded from (`.data  >
RAM_D1 AT> FLASH`). Go to definition (F12, Vim's `gd`) goes from a
region's name after `>` or in `ORIGIN(RAM)` to its line in MEMORY, from a
symbol to where the script assigns it (`_estack = ...`, `PROVIDE(end =
.)`). The hover over a region says its origin, length and end, how much
of it the newest linker map uses (beside the board's ELF, else under the
folder: `used 212.4 KB of 512 KB (41.5%)`), and the sections in it; over
a section, where it is placed and loaded from; over a symbol, what it is
set to. Completion offers the script's own regions, sections and symbols
first (each with what it is: `RAM_D1  region 0x24000000, 512K`), then
ld's commands and functions (`KEEP`, `ALIGN`, `ORIGIN`, `PROVIDE`...). No
language server is needed. Cmd+Shift+V (Ctrl+Alt+V on Linux) draws the script's
[memory map](#a-memory-map-drawn) beside it. A region that is too small or
nearly full is [said after a build](#memory-regions-after-a-build).

## A memory map drawn

A `.memmap` file is a chip's memory laid out once: its regions, what goes
in each, and its peripherals. blit draws it beside the text as you type,
and writes the GNU linker script and the C header from it. **New memory
map…** (`\ h = n`) starts one for a RISC-V soft core or an Arm
microcontroller; **Read a linker script into a memory map…** (`\ h = i`)
makes one of a script you have. A map is lines of text:

```memmap
memmap "Sensor board"
target riscv
stack_size = 4K

region FLASH rx  at 0x20400000 size 512K "SPI flash, run in place"
region RAM   rwx at 0x80000000 size 16K
device UART0 at 0x10013000 size 4K "console"

script ENTRY(_start)
section .init in FLASH keep
section .text in FLASH size 96K
section .data in RAM from FLASH size 2K
section .bss in RAM size 1K
section .stack in RAM at ORIGIN(RAM) + LENGTH(RAM) - stack_size size stack_size
```

| Line | What it says |
|---|---|
| `region NAME rwx at ADDRESS size SIZE "note"` | A region of the script's MEMORY; `rwx` is what it is for |
| `device NAME at ADDRESS size SIZE "note"` | Registers: in the picture and the header, not in the script |
| `section .name in REGION` | An output section. Sections are linked in the order they are written |
| `NAME = NUMBER` | A number with a name, for the lines after it, the script and the header |
| `script STATEMENT`, `script { ... }` | The linker's own statements, kept as they are (`ENTRY`, `PROVIDE`, `ASSERT`) |
| `target riscv`, `target arm`, `target aarch64`, `target microblaze` | What the processor's scripts need: its architecture, RISC-V's global pointer, Arm's unwind table, a MicroBlaze's small data |
| `linker FILE`, `header FILE`, `prefix SOC_` | The files written (else the map's own name) and what the header's names start with (else `MEM_`) |
| `# ...` | A comment |

A section can also say `from REGION` (where it is loaded from, to be
copied at start: `> RAM AT> FLASH`), `at ADDRESS`, `size SIZE`, `align N`,
`keep` (never dropped as unused), `noload`, and `reserve` (it only takes
room, as `.stack` and `.heap` do). Numbers are the linker's: `0x20000000`, `64K`, `1M`,
`ORIGIN(RAM) + LENGTH(RAM) - 4K`. Without lines of its own, a section
takes the input sections its name says (`.data` takes `.data`, `.data.*`
and the small data) between two symbols, `__data_start` and `__data_end`,
and `__data_load` is where it is loaded from. Lines in `{ }` after it are the
linker's, used in place of those. A size you give is a budget: the script stops the
link when the section is larger.

**In the picture**, the lowest address is at the top. Each region is a box
with a row for each thing in it: sections, the copies they are loaded
from, the room reserved, and what is free, with the region to scale at its
right. Dashed boxes between regions are addresses nothing has. What
overlaps, and what does not fit, is a row in red, said under the picture
with its line. A section with no size has "size not said", and the free
room after it "at most".

| Key | In the picture |
|---|---|
| `j` `k`, or a click | choose a box; Enter goes to its line |
| `a`, `r` | add a section (in the chosen region), a region |
| `c`, `x` | change the chosen one's line, take it out |
| `J` `K` | move it after the next one, before the one above |
| `w` | write the linker script and the C header |
| `t` | the map as tables |

Each is one edit of the text, which undo takes back. The commands
(**Add a region to the memory map…**, **Add a section to the memory
map…**, **Change the memory map's line…**, **Write the memory map's linker
script and C header**) do the same from the text, at the cursor.

**Writing** makes `board.ld` and `board.h` beside `board.memmap`. Nothing
is written while a line cannot be read, sections overlap or something does not fit: the
Problems tab lists why. Regions that overlap (one memory at two addresses)
are only a warning. Files of those names that are not as blit wrote them are
asked about first, both in one question, and "Undo the last change to files"
takes both back ([a name that is taken](editing.md#a-name-that-is-taken)). The header has each region's
and device's `MEM_RAM_ORIGIN`, `MEM_RAM_LENGTH` and `MEM_RAM_END`, the
named numbers, and the sections' symbols for startup code.

**Reading a script back in** keeps everything in it: a section's own lines, `PHDRS`,
`REGION_ALIAS`, `/DISCARD/`, comments. Writing the map again gives a script that
links the same. What it cannot keep (an `INCLUDE` inside MEMORY) is said, with
its line. The script is written for GNU ld, and LLVM's lld reads it too.

A Markdown file draws a map in a code block that starts with
` ```memmap `, as it draws Mermaid's diagrams.

## What the flash will hold

**Show the flash layout** (`\ h = f`) draws a flash as it will be once
everything is written: the bitstream, the bootloader, the firmware and the
partitions, to scale, with what is free. What cannot work is red, said
under the picture, and in the Problems tab at the line that says so. Enter
or a click goes from a box to that line. The page's tab is brought up to
date after each build.

It is put together from the first of these the project has:

| Where it is said | What is read |
|---|---|
| `flash.parts` in the board of `run.json` | [below](#parts-said-in-runjson) |
| An ESP-IDF build | `flasher_args.json`, the partition table as built, `sdkconfig`; the lines are the CSV's |
| An Arduino sketch's build for an ESP32 | `build/flash_args` and `build/partitions.csv` |
| A Zephyr build | the partitions in `zephyr.dts` (`fixed-partitions` and `zephyr,mapped-partition`), or nRF Connect's `partitions.yml`; MCUboot and the signed program |
| Commands that write a flash, in a Makefile, a shell script, a Tcl script or a task | `iceprog`, `ecpprog`, `openFPGALoader -f`, `esptool`, `st-flash`, `dfu-util` and Vivado's `write_cfgmem`, each with its offset; variables are worked out, nothing is run |
| The board alone | its bitstream, or its program where it is linked |

A bitstream is known by its first bytes: AMD (Xilinx) `.bit` and `.bin`,
Lattice iCE40, and Lattice's others (ECP5 and the like).

**What cannot work:** two files over each other (it says by how much, and
the first free sector), partitions over each other or past the end of the
flash, a file too big for its partition, or not at its start, a program
over a bootloader's trailer, and a program linked to run from an address
it is not written to. **What is warned of:** two files in one erase sector
(writing one erases a part of the other), a partition nearly full, an
update that does not fit the other slot, and a linker script that lets the
program grow past its partition.

Before **Flash the board** or **Program the FPGA's flash** writes
anything, the same is looked at. If it cannot work, blit asks, with
"Don't flash it" first. A script is refused.

### Memory regions after a build

After a build, a memory region that overflowed is an error in the Problems
tab, with its line in the linker script. One that is nearly full is a
warning. The numbers come from the program's linker map, from
`-Wl,--print-memory-usage`, or from the linker's own error, by GNU ld or
LLVM's lld (whose map does not list the regions, so the linker script is
read for them). A `.heap` or `.stack` section is not counted: many scripts
give those all that is left. Nor is room that is kept, which has a region
of just its size (an ESP32-S3's `.rtc_reserved`).

`blit.opt.build.region_warn = 90` is how full, in percent, is nearly full,
for a region and for a partition. `0` warns only of what does not fit.

This is looked at when the project's run configuration has a board, or the
linker says how full its regions are.

### Parts said in run.json

For a flash no build describes, name the parts:

```json
"board": {
  "elf": "fw/build/fw.elf",
  "bitstream": "impl/top.bit",
  "flash": {
    "tool": "openfpgaloader", "board": "arty",
    "size": "16M",
    "parts": [
      { "name": "firmware", "file": "fw/build/fw.bin", "at": "0x400000", "room": "1M" },
      { "name": "settings", "at": "0xFF0000", "room": "64K" }
    ]
  }
}
```

- `file` is what is written. Without one, the room is only kept.
- `at` is from the flash's start, or an address the processor reads it at.
  An ELF, Intel HEX, S-record or UF2 file has its own addresses and needs none.
- `room` is how much is kept for it.
- `size` is the flash's own size. For a microcontroller blit knows, it is the chip's.
- `mapped` is the address the processor reads the flash at (`"0x20000000"`),
  so that the linker script's regions can be compared with the parts.

The board's `bitstream` is at the start and its `elf` where it is linked,
unless a part says otherwise.

### Limits

- A command whose offset comes from another program (`$(shell ...)`) is not
  placed: the page says which. So is a file that is not built yet.
- When two files go to one place, the page has the board's own, else the
  newer one, and says so.
- A bitstream that is compressed or encrypted has its real size only once it is built.
- Tried with a real ESP-IDF 6.1 build and its ESP32-S3, not with a real Zephyr or nRF Connect build: those files
  were written in the layout their documentation and sources give. The Lattice bitstreams and the linkers'
  output and maps are the real tools'.

## Board actions

**Board actions…** lists what can be done to the board without a debug
session, using the tool the board's run configuration flashes with:

| Tool | Actions |
|---|---|
| probe-rs | erase the chip; recover a locked chip (`--allow-erase-all`); reset |
| OpenOCD | erase (`flash erase_sector 0 0 last`); reset; halt; resume |
| J-Link | erase; reset; halt; resume |
| pyOCD | erase; reset; halt; resume |
| esptool (ESP32) | erase the flash; reset; show the eFuses (`espefuse summary`, then a reset: espefuse leaves the chip in its boot ROM, its program not running) |
| STM32CubeProgrammer | erase (`-e all`); reset (`-rst`) |
| picotool (RP2040, RP2350) | erase the flash (`erase -a`); reset (`reboot`); reset into BOOTSEL (`reboot -u`) |
| dfu-util, a DfuSe boot ROM (ST's, or a board with `flash.address`) | erase (`-s :mass-erase:force`); leave the boot ROM and run the program (`-s ADDRESS:leave`) |
| dfu-util, any other DFU | reset out of the DFU boot loader (`-e -R`); take the running program into it (`-e`) |

An STM32 board also gets **Show the option bytes** and **Remove
read-out protection** (level 1 to 0, which erases the flash), through
STM32CubeProgrammer's CLI. An nRF board gets **Recover a locked chip**
(`nrfutil device recover`). Each action runs in the Build tab's
output. The probe and port are the board's.

The option bytes and eFuses each open as a table of name, value and
meaning, grouped as the tool groups them. Press `r` to read them again.
In the option bytes, Enter writes the value you type (`-ob NAME=VALUE`),
then reads the table again. Every write asks first, "Don't" first, with
what that option byte does in words (where the chip starts, write
protection, TrustZone, the watchdogs, read-out protection level 1 and the
way back from it, which erases the flash) and the command under it.

**Actions that cannot be undone are not listed unless the board opts
in.** These are read-out protection level 2 (RDP `0xCC`, which turns the
debug port off for good) and burning an eFuse; the list says which it
leaves out, and why. Opting in means adding
`"actions": { "irreversible": true }` to the board in `.blit/run.json`.
Even then blit asks once, stating the effect in words, with "Don't" as
the first answer and the command it runs under the question. Without the
opt-in, the eFuses table is read only, and writing RDP `0xCC` in the
option bytes is refused (however it is written: `0xCC`, `0x00CC`, `204`),
as are an STM32H7's `SECURITY` bit and an STM32H5's `PRODUCT_STATE`,
which only move one way. An erase (and Remove read-out protection, which
erases) asks first too, the command shown. A board flashed through the
STM32 DFU boot ROM gets its STM32 actions over USB (`-c port=usb1`), not
through a probe it may not have.

### Mass erase, connecting under reset

For a board flashed with
probe-rs, OpenOCD, pyOCD or STM32CubeProgrammer, Board actions… also lists
**Mass-erase a chip that will not connect**: the whole flash erased with
the probe connecting under reset (probe-rs `erase --allow-erase-all
--connect-under-reset`, OpenOCD `connect_assert_srst` then `flash
erase_sector 0 0 last`, pyOCD `erase --chip --connect under-reset`,
STM32CubeProgrammer `mode=UR -e all`), which gets past firmware that
locks the probe out as it starts. blit asks first: "Mass erase: the
whole flash goes, the program and any data or keys kept in it, and
cannot be had back", with "Don't" first and the command under it.
STM32CubeProgrammer also gets **Reset the board, connecting under
reset** (`mode=UR -rst`).

## An ESP32's partition table and NVS

**Show the partition table (ESP-IDF)** (`\ h e p`) shows the
project's partition table on a page: the CSV in front, else the one
sdkconfig names (`CONFIG_PARTITION_TABLE_CUSTOM_FILENAME`) or ESP-IDF's
built-in table it picks (single app, large single app, two OTA), else
`partitions.csv`, else the one an Arduino sketch was built with
(`build/partitions.csv`). Offsets left out are worked out as ESP-IDF's
`gen_esp32part.py` does (after the table at `CONFIG_PARTITION_TABLE_OFFSET`,
apps on 64 KB boundaries, data on 4 KB), sizes may have K and M, and each
row has its offset, end and size; partitions that overlap, an app not on a
64 KB boundary, and one that runs past the flash's end (sdkconfig's
`CONFIG_ESPTOOLPY_FLASHSIZE`) are said on their rows.

**Read the NVS from the board (ESP-IDF)** (`\ h e n`) reads the nvs
partition off the board with esptool (`read_flash`, with the board's port
and chip from its run configuration) in a terminal tab, then shows its
keys on a page: namespace, key, type and value (numbers, strings, and
blobs as their first bytes in hex with their size), and how many pages
are active, full and empty. In a folder on another machine esptool runs
there, and what it read is fetched and removed from there. **Show an NVS image…** (`\ h e N`) does
the same for a file: a dump, or one `nvs_partition_gen.py` made.

## Bench instruments (SCPI)

**Connect to an instrument (SCPI)…** (`\ h h c`) opens a tab on a
bench supply, multimeter, scope or load that speaks SCPI. Type its address:

- a LAN instrument by its host (`192.168.1.50`, port 5025 unless you give
  one: `scope.lab:5555`), or VISA's `TCPIP0::HOST::PORT::SOCKET`. An IPv6
  address is taken as it is (`fe80::1%en0`), or in brackets before a port
  (`[fe80::1%en0]:5555`). This needs nothing installed;
- a USBTMC device file (`/dev/usbtmc0`, Linux) or a serial port
  (`/dev/ttyUSB0@9600`; 9600 baud unless given);
- any other VISA resource (`USB0::0x1AB1::0x04CE::DS1ZA1::INSTR`,
  `TCPIP::host::INSTR`, `GPIB0::5::INSTR`), opened through PyVISA,
  in the project's Python where it has it, else `python3`; where neither
  does, the message has an **Install** button (PyVISA and pyvisa-py, into
  the project's environment). `BLIT_VISA_BACKEND=@py` picks pyvisa-py over a
  system VISA, `BLIT_SCPI_PYTHON` the Python.

The tab asks `*IDN?` first, and keeps a transcript. `i` (or Enter) sends a
command; a query (one whose header ends with `?`) has its answer shown under
it, with a 3-second timeout (an answer that comes later is thrown away,
never shown as the next query's). **Send the lines to the instrument**
(`\ h h s`) sends the editor's selection, or the line the cursor is on
(the cursor then moves down a line), to the instrument connected last.
That way a file of SCPI lines is a script you step through; `#` starts a
comment. `l` logs a reading: type a query and how often (`MEAS:VOLT? every
0.5`). Its number goes into a wave tab beside the transcript as it comes,
to measure and compare there (a supply's current next to the firmware's
own trace); `x` stops, and `s` saves the readings as CSV: the seconds
from the log's start and the value. Each instrument's link runs on its
own thread, so a slow one never holds up the window. Closing its tab
closes the link.

### An oscilloscope's traces

**Capture an oscilloscope's traces…** (`\ h h o`) reads what a scope has
into a wave tab. Type its address, as above; each channel that is on is a
plot in volts, by the label the scope has for it, and `trigger` marks the
trigger. After the address you can say more:

- `192.168.1.60 single`: arm it, wait for its trigger, then read that. A
  message says it is waiting, with **Stop** on it (**Stop the oscilloscope's
  capture**, `\ h h O`);
- `192.168.1.60 1,3`: those channels, whether they are on or not;
- `192.168.1.60 points=50000`: how many samples to keep of each channel, a
  million unless you say. Of a longer record the lowest and the highest of each stretch are
  kept, so a glitch one sample wide is still there.

A scope that was running is stopped, read, and set running again. Its trace
is on the [shared time cursor](#one-time-cursor-across-tabs), so an edge on
the scope marks the line the board printed then. A scope does not say when
it triggered: blit takes the time from when the scope says it stopped,
and the message says how far off that may be ("give or take 6 ms"). A
scope that had stopped before you asked cannot be placed; **Align this
tab's time with the shared cursor** (`\Ta`) does it by hand.

### Supply rails

**Show the supply rails** (`\ h h r`) shows the project's rails in a tab:
what each is set to, whether it is on, and the volts, amps and watts it
measures. The rails are in a table, `.blit/rails.csv`, which blit offers to
make. A row is a step, made from the top down:

```csv
rail,instrument,channel,volts,amps,wait ms
3V3,192.168.1.50,1,3.3,0.5,
1V2,192.168.1.50,2,1.2,1,10
VBAT,/dev/usbtmc0,1,4.2,,
3V3,,,2.7,,500
VBAT,,,off,,
```

A rail's first row names its supply and channel, sets its volts and the most
amps (left as they are when empty), and turns it on. A later row for the same
rail sets it again, or turns it `off`. `wait ms` is how long to wait before
the step. Opening the tab only asks the supplies how they are: nothing is
set or turned on until you say so.

- `t` runs the table. A step the supply refuses ends the run there, and
  the message names the table's line; the rails before it stay on.
- `0` turns every rail off (**Turn every supply rail off**, `\ h h 0`,
  from anywhere): the last one first, before anything else that is waiting.
- `o` turns the rail on the cursor's line on or off, `v` sets its volts and
  `a` its most amps (`250 mA`).
- `l` logs every rail's volts, amps and watts into a wave tab, on the
  shared time cursor. `x` stops the log, or the table's run.
- `m` measures again; `e` opens the table.

What a supply answers with an error is said as it words it. Closing the tab
leaves the supplies as they are. Scripts reach the same rails: see
[Supplies and rails](hardware-tests.md#supplies-and-rails).

### Describing an instrument

Each make says these things in commands of its own. blit has descriptions
of these, chosen by the answer to `*IDN?`:

| | |
| --- | --- |
| Oscilloscopes | Keysight InfiniiVision (2000 to 6000 X, 1000 X, EDUX), Rigol DS1000Z and MSO1000Z, Tektronix MDO3000, MDO4000, DPO and MSO 2000 to 4000, Tektronix 2 to 6 Series, Siglent SDS1000X-E and SDS2000X-E |
| Supplies | Keysight E36311A to E36313A, Rigol DP800, Siglent SPD3303X |

They follow the makers' programming guides and were tried on simulated
instruments only, none yet on a real one.

Another make needs no change to blit: put its commands in a file in the
project, `.blit/instruments/NAME.json`. A supply that takes the usual SCPI
commands needs four lines:

```json
{ "name": "ACME PSU",
  "like": "SCPI supply",
  "makers": ["ACME"],
  "models": ["PSU3*"] }
```

`like` takes everything not said here from another description, one of
blit's (by the names in the table's rows: `Rigol DS1000Z`, `Rigol DP800`,
`Siglent SPD3303X`, `Keysight E36300`, `Keysight InfiniiVision`,
`Tektronix MDO and DPO`) or one of yours read before it. `makers` and `models` are matched with the first two
fields of the `*IDN?` answer (`*` is any letters, `?` one). A project's file comes
before blit's own, so it can also correct one. A file holds one
description or a list of them. A file that is wrong is left out, and blit says why.

| Key | |
| --- | --- |
| `kind` | `scope` or `supply` |
| `channels` | their names, as the commands write them in `{ch}` |
| `pause_ms` | a rest between two commands, for one that loses them otherwise |

Every command is a text or a list of them, sent in order. A supply's:

| Key | |
| --- | --- |
| `volts`, `amps`, `on`, `off` | set `{v}` volts, set the most amps to `{a}`, turn channel `{ch}` on and off |
| `measured volts?`, `measured amps?` | what it measures |
| `volts?`, `amps?`, `on?` | how it is set (left out: not shown) |
| `is_on` | when `on?` answers with more than on or off, a formula of its number `x` and of `ch`: `(x >> 4) & 1` |
| `error?` | its next error, 0 when there is none |

A scope's:

| Key | |
| --- | --- |
| `was` | queries asked first; their answers can go into later commands as `{name}` |
| `begin`, `end` | sent before and after everything else |
| `shown`, `label` | whether channel `{ch}` is on, and its label |
| `state` | whether it is running: `stopped` is the word it answers with when it is not, or `running` a formula of its number `x` |
| `stop`, `run`, `single` | stop it, run it again, arm it for one trigger |
| `setup` | choose channel `{ch}` and the format its samples come in |
| `values` | numbers for the formulas, each a name with its query, or `[query, field]` for one field of an answer with commas |
| `count` | how many samples there are, a formula |
| `chunk`, `part` | the most samples in one read, and the commands that choose samples `{first}` to `{last}` |
| `scale` | like `values`, for those asked again once a part is chosen |
| `read` | the query that answers with the samples, as a block (`#9000001200…`) |
| `bytes`, `signed`, `big_endian` | a sample is 1 or 2 bytes, signed or not, the high byte first or not |
| `to_volts`, `to_seconds` | formulas of the values: a sample's number `x` to volts, its place `i` (from 0) to seconds from the trigger |

## A USB device's descriptors

**Show a USB device's descriptors…** (`\ h h u`) lists the USB devices
plugged in (the board's first, when its run configuration names its serial
port) and shows what the one picked enumerated as. On Linux the
descriptors come from sysfs; on macOS from the device through IOKit. No
tool is needed either way. For a folder on another machine the devices are
that machine's, and their descriptors are read there if it runs Linux. The page has the device (vendor and product ids,
strings, USB version and speed, class, EP0's size), each configuration
(length, power, attributes), its interface associations, interfaces (class
named: CDC ACM, HID, mass storage, DFU, USBTMC…), their class-specific
descriptors (CDC's header, call management, ACM and union, HID's report
length, DFU's transfer size) and endpoints (address, type, packet size,
interval).

Above the tree come the mistakes device firmware makes, as errors and
warnings: lengths that don't add up (`wTotalLength`, a `bLength` past the
end), counts that don't match (`bNumInterfaces`, `bNumEndpoints`,
`bNumConfigurations`), interface numbers that skip, an endpoint used by
two interfaces, packet sizes and intervals the speed doesn't allow (a
full-speed bulk endpoint on a high-speed device), a CDC function in a
composite device without an interface association (the serial port that
never appears on Windows), a CDC union naming an interface that isn't
there, and a missing serial number string.

## BLE devices

**Scan for BLE devices…** (`\ h h b`) listens for five seconds and
lists what is advertising nearby: name, address, signal strength (the
nearest first) and the services it advertises. The one picked is connected
to in a tab of its GATT: each service, and under it each characteristic
with its UUID, name and properties. In the tab, Enter (or `r`) reads the
characteristic at the cursor, and its value is shown in hex, as text when
it is text, and as a number when it is 1 to 4 bytes. `w` writes one (bytes
in hex, `01ff`, or `"text"`), and `n` turns its notifications on or off,
the values coming in as they change, with a count. One device at a time:
connecting to another lets the first go, as does closing the tab. This is
for checking an ESP32's or a Pico W's GATT server from the machine you
work on. **Show the BLE exchange as a sequence diagram** (`\ h h B`) opens a
[diagram tab](files.md#diagram-tabs) of the last 2,000 lines passed with
the device, drawn by blit as a sequence diagram: the reads, writes and notifications
turned on and off as blit's, the device's answers and the values it
notified, connecting and errors as notes, each characteristic by its name
(else the first 8 of its UUID) and each message after the first by its
time.

The radio is reached through bleak (MIT), in a helper of blit's own
(`blit_ble.py`), run with a Python venv blit makes for it
(`~/.local/share/blit/venvs/blit-ble`) when you first scan and agree to
install it. On macOS the first scan asks for Bluetooth permission for
blit; on Linux it goes through BlueZ.

## Filesystem images

**Build the filesystem image…** (`\ h H b`) makes a LittleFS, SPIFFS or
FAT image from a folder of files (`data/` when there is one, else the one
picked) for the board's flash:

- In an ESP-IDF project it is for a partition of the table that holds a
  filesystem (a `data` partition of subtype `spiffs`, `littlefs` or `fat`;
  the one picked, when there are several), which gives its size and offset.
  A `spiffs` partition holds LittleFS when the project uses esp_littlefs
  (its component in `idf_component.yml`, `managed_components` or
  `components`). The image is built with `mklittlefs`, ESP-IDF's
  `spiffsgen.py` (else `mkspiffs`), or ESP-IDF's `wl_fatfsgen.py` (FAT in
  its wear-levelling layer, as `esp_vfs_fat_spiflash` mounts it, with the
  long names and the sector size sdkconfig sets): those of the ESP-IDF that
  builds the project.
- For an RP2040 or RP2350 (or any other board) type its kind, size and
  flash address (`littlefs 1M 0x10100000`, for arduino-pico's or
  littlefs-lib's region). FAT without ESP-IDF is made with mtools.

The image goes in `build/`, and **Flash the filesystem image**
(`\ h H f`) writes the last one built to the board: with esptool at the
partition's offset (the board's chip and port from its run configuration),
or with picotool at the flash address (`picotool load -v FILE -t bin -o
ADDRESS --ser SERIAL -f`: read back, and the program started again). An
image whose build failed is not flashed. In a folder on another machine, it is built and flashed there.

**Show a filesystem image…** (`\ h H s`) unpacks an image (LittleFS and
FAT are told by their bytes; for SPIFFS, which has no magic, you're asked)
into a folder of blit's, and lists its files with their sizes; each opens
with a click. blit reads all three itself: none of the tools that make them
is needed. **Read the filesystem from the board (ESP-IDF)** (`\ h H r`)
reads the partition off the board with esptool first. An image on another
machine is fetched, and unpacked here. ESP-IDF's wear levelling moves the
sectors of a FAT partition the board writes to; that is undone first. (An
image of one that is not whole, its last sectors missing, can't be put in
order.) A file that is damaged is listed with why, and the others are read.

## Flash wear

**Show the flash wear from the board** (`\ h H w`) reads a filesystem's
partition off the board and draws how often each of its sectors was
erased, as a map: one square a sector, coloured by its erases, with what it
is used for (file data, metadata, free, spare). In an ESP-IDF project it is
a partition of the table, read by esptool; for any other board you type the
flash address and size, and the tool the board is flashed with reads them
(picotool, OpenOCD, pyOCD, STM32CubeProgrammer, J-Link; OpenOCD for a tool
that reads nothing back; picotool restarts the board's program).
**Show the flash wear of an image…** (`\ h H i`)
draws a file already read off a board. Only reading is done: the board's
flash is not written.

`h j k l`, the arrows or a click choose a sector, whose address, use and
erases are said at the bottom; `w` the most worn; `c` colours by the most
worn sector or by the erases a sector is rated for
(`blit.opt.flash.rated_erases`, 100000: look it up in your flash's
datasheet); `t` opens it as a table; `r` reads again; Esc chooses none.

The numbers are the ones the filesystem keeps for itself, and none keeps
them all, so each says what it is:

- **LittleFS** numbers each erase of a metadata block, in the block. For
  the two superblocks (0 and 1) that is their own count ("counted"). Any
  other pair's count goes along when LittleFS moves a directory to fresh
  blocks to spread the wear, so it is "its directory's count": some of
  those erases were elsewhere. File data and free blocks have none.
- **ESP-IDF's wear levelling** (under FAT) counts erases over the whole
  partition and deals them out evenly, so its data sectors all have the
  same number, an "average". Its own state sectors are counted. The count
  starts over from time to time, and the table says after how many erases.
- **SPIFFS** keeps no count for each sector, FAT without wear levelling
  none at all, and an encrypted partition can't be read this way: blit
  says which.

## Signed images and MCUboot's slots

**Sign the image (MCUboot)…** (`\ h V s`) runs MCUboot's `imgtool
sign` on the board's image. Its command line is guessed from the project
and shown in the box first, to change before Enter runs it: the `.pem` key
in the project, the `.bin` beside the board's ELF, version 1.0.0, and the
slot's size, the header's size and the alignment from the build: a Zephyr
build's `zephyr.dts` (`slot0_partition`, the flash's
`write-block-size`) and `.config` (`CONFIG_ROM_START_OFFSET`), or nRF
Connect SDK's `pm.config`. When the build says nothing, the line has
`<slot-size>` for you to fill in (Enter refuses to run it as it is), as a
wrong slot size puts the trailer where MCUboot does not look. A key that
is one of MCUboot's published sample keys (`root-ec-p256.pem`,
`root-rsa-2048.pem` and the others, recognised by their contents, not
their names) is named in the question and again when it runs: its
private half is public, so a board that trusts it boots anyone's image.
Check the rest against your bootloader's layout; add `--confirm` for an image that needs no test boot, or `--pad`
to fill the slot. The line is remembered for next time. When it's signed,
the image is shown as **Show an MCUboot image…** (`\ h V i`) shows one:
its version, sizes, flags (encrypted, non-bootable, RAM-loaded…) and its
TLVs in a table. Its SHA-256 is checked against its bytes here, and with
imgtool and a key in the project its signature is checked by `imgtool
verify`, which is said at the bottom of the window. (`pip install imgtool`
installs it; `imgtool keygen -k root-ec-p256.pem -t ecdsa-p256` makes a
key.)

**Read the MCUboot slots from the board…** (`\ h V r`) asks for the
primary slot's address, the secondary's and their size (from your
bootloader's flash map), and reads each slot's header and trailer: through
the debugger while the board is stopped in a session, else OpenOCD, or
esptool for an ESP32. The page says what is in each slot (its version, or
erased), each trailer's magic, `image_ok` and `copy_done`, and what MCUboot
does at the next reset: nothing, a test swap (reverted unless the new image
confirms itself), a permanent one, or a revert of an unconfirmed test. A
trailer's fields are as far apart as the bootloader's writes are long
(`BOOT_MAX_ALIGN`: 8, 16 or 32), which its magic says when that is above 8;
without a magic, it is the flash's `write-block-size` in the project's
Zephyr build, or 8.

## Device updates

**Device images and updates…** (`\ h V d`) lists the images on a device
that boots with MCUboot and answers SMP (Zephyr's MCUmgr, and the others
that speak it), over its serial port or Bluetooth, with no other tool
needed. Choose one of this machine's serial ports, or **Scan for Bluetooth
devices…**, which puts those that say they answer SMP first; or type
`/dev/ttyACM0 921600` (another speed) or `ble:ADDRESS`. The firmware needs
SMP switched on: in Zephyr `CONFIG_MCUMGR`, its image and OS groups, and
the UART, shell or Bluetooth transport.

The tab has a row for each slot, with its image's version, hash and what
it is (running, on test, confirmed, swapped in at the next reset), and says
what the next reset does. Its keys:

| Key | |
|---|---|
| `u` | send a signed image, have it tried at a reset, reset, and check what runs then (**Update the device…**, `\ h V u`) |
| `c` | confirm the image that runs, so that it stays (**Confirm the device's running image**, `\ h V c`) |
| `b` | go back to the other image (**Roll the device back to its other image**, `\ h V b`) |
| `x` | reset the device |
| `l` | send an image only |
| `t` | try the image on the cursor's row at the next reset |
| `e` | erase the slot on the cursor's row (asked first) |
| `r` | read the images again, or connect again |
| `o` | another device |
| Esc | stop what is under way |

An update is on test until you confirm it: if the new image does not
start, hangs until its watchdog resets it, or is reset for any reason
before then, MCUboot puts the old one back. `b` does that by hand: an
image on test is undone by a reset, and from a confirmed one the other
image is confirmed and swapped in. After each reset blit asks the device
which image it runs, so one the bootloader refused (signed with another
key, say) is told as that and not as an update.

The signed images found in the project are offered, the newest first; a
path can be typed. A file that is not a whole, signed MCUboot image is not
sent, and one that is on the device already is not sent twice. An upload
that was cut off goes on from where the device says it is.

The port is shared as the others are ([Devices](#devices)): a serial
monitor on it lets go while the tab is open and connected, and a flash
borrows it from the tab. Scripts need [hardware armed](hardware-tests.md#only-while-armed) for all of
this. The ports are this machine's; a board on a machine reached over ssh
is not updated this way.

## Wokwi

[Wokwi](https://wokwi.com) simulates ESP32, STM32 and RP2040 boards
with the parts wired to them in its `diagram.json` (LEDs, displays,
buttons, sensors). blit runs it through `wokwi-cli`, from the project's
folder, which needs a `wokwi.toml` (`wokwi-cli init` writes it and the
diagram) and the token from Wokwi's CI dashboard in `WOKWI_CLI_TOKEN`
or [kept in the keychain](remote.md#tokens-in-the-keychain):
the simulation runs on Wokwi's servers. blit says so when either is
missing.

- **Simulate the board in Wokwi** (`\ h h w`) runs it in a terminal
  with its serial port shown there, and what you type goes to it, until
  you stop it.
- **Run a Wokwi scenario…** (`\ h h W`) offers the project's scenarios
  (YAML files of a `name`, a `version` and `steps`) and runs the one
  picked, for 2 minutes of simulated time at most. When it ends, blit
  says whether it passed, failed or timed out, and opens what the
  diagram's logic analyser captured (`build/wokwi.vcd`) as waves.
- **F5** on a board whose `debug` is `"wokwi"` debugs the simulation,
  as any board is (see the presets above).

## Simulated boards

A **board script** says what happens to a board while its firmware runs: a
button pressed, a sensor's values, a modem that stops answering, a supply
that fails. blit runs it on a simulated board, in
[Renode](https://renode.io) or [QEMU](https://www.qemu.org), and says at
which line the firmware did not do what was expected. The script names what
the [devicetree](#devicetree) names, so the same one runs on another board
or in the other simulator.

```
# modem.simscript
board boards/plank.dts
program build/app.elf

device modem on uart4
    "AT\r" -> "OK\r\n" after 20ms

expect "modem ready" within 2s
press sw0
expect "button pressed"

drop 4 replies from modem
expect "modem lost"
stick bit 3 of mode high
expect "memory fault"
brownout 50ms
expect "boot"
```

**Run a board script…** (`\hhx`) lists the folder's `.simscript` files, the
one in front first, each with the simulators it can be run in. The run is a
task: its tab shows what the firmware printed and what was done to the
board, with the board's own time, and a step that failed is in the Problems
list at its line. A script is also read each time it is saved.

A build pipeline runs the same thing. The exit status is 0 when the script
passed, 1 when it did not, and 2 when it could not be run:

```sh
blit --board-sim modem.simscript
blit --board-sim modem.simscript --with renode --with qemu --elf build/app.elf --board boards/plank.dts
```

`--elf`, `--board` (a board's `.dts`, then its overlays) and `--machine` go
before what the script says. `--root` is the project's folder.
`--write-board FILE.repl` writes the [Renode board](#the-renode-board) and
runs nothing.

Renode comes from
[its releases](https://github.com/renode/renode/releases) (1.16 or later,
its folder on the `PATH`), QEMU from its packages (`qemu-system-arm`,
`qemu-system-riscv`; `brew install qemu`). With neither simulator named,
blit takes the first that is installed and can do all the script asks,
Renode before QEMU. One that is missing is named, and the other still runs.

### What a script can say

First, what it runs. All of these can be left out where the project says
them:

| Line | |
|---|---|
| `board FILE.dts OVERLAY…` | The devicetree, from the script's folder: a board's source and its overlays, a compiled `.dtb`, or a build's folder. Without it, the project's own |
| `program FILE` | The ELF. Without it, the run configuration's, or a Zephyr build's |
| `console UART` | The serial port `expect` listens to. Without it, the devicetree's console |
| `machine NAME` | QEMU's machine, for a board blit does not know one for (`qemu-system-arm -M help`) |
| `run on renode qemu` | The simulators to run it in, one after the other |
| `device NAME on UART` | Another device on a serial port, with a rule on each line under it: `"what it hears" -> "what it answers" after 20ms` |

Then what happens, one line after another:

| Line | |
|---|---|
| `press sw0 for 80ms`, `release sw0` | A button, by its label or alias. Active low or high as its `gpios` say |
| `set gpioc.13 high`, `set hts221.drdy-gpios low` | A level at a pin. `on` and `off` mean what the pin's flags say |
| `set tmp108 temperature 21.5` | What a sensor measures, by the name of its model's channel. A name that is wrong is answered with those there are |
| `set hts221 0x0f = bc 01` | Bytes in a device's registers, for one that has no model |
| `set usart2+0x1c = 0xc0` | A word at an address, in a device's registers or in a variable |
| `feed tmp108 temperature from warm.csv column celsius every 100ms` | A column of a file, a value at a time. For a pin, 0 is low; for a serial port, each line of a text file is sent |
| `send uart4 "RING\r\n"` | Bytes to a serial port |
| `wait 200ms`, `at 2s` | Time passes; the next line comes at this time |
| `expect "ready" on uart4 within 2s` | Waits for a text, 5 seconds where no time is said. Each `expect` looks after the one before |
| `never "HardFault"` | From here on, this text fails the script |
| `monitor "info registers"` | A command for the simulator's own monitor, its answer shown |

And the faults:

| Line | |
|---|---|
| `drop 3 replies from modem` | The next answers of a device are lost: one of the script's own, or one on an I2C bus, which then does not acknowledge its address |
| `unplug modem for 2s`, `plug modem` | The device is not there |
| `stick gpioc.4 low for 1s` | A pin that stays as it is, whatever is done to it |
| `stick bit 14 of rcc+0x04 high` | A bit that reads the same whatever is written: of a device's register, an address or a variable |
| `free gpioc.4`, `free bit 14 of rcc+0x04`, `free all` | No longer stuck |
| `brownout 50ms` | The supply fails for a time. RAM comes back with anything in it, flash as it was, and the chip starts again with a brown-out as its reason, where blit knows that register |

A press, an unplug or a stuck pin with `for TIME` goes on beside the lines
after it. Times are written `20us`, `250ms`, `1.5s`, `2min`. A line that
starts with `renode:` or `qemu:` is for that simulator alone.

What each simulator can do:

| | Renode | QEMU |
|---|---|---|
| The board | Made from the devicetree | One of QEMU's own machines, the one that is this board |
| Pins, serial ports, stuck pins, brown-outs | ✓ | ✓ |
| Sensors | Those Renode has a model of, and registers for any other | Those QEMU has (TMP105 and LM75, TMP421, LSM303DLHC) |
| Dropped replies on an I2C bus | ✓ | |
| Stuck bits | Registers and memory | Memory |
| Time | The board's own: the same each run, slower or faster than a clock | As it passes, so a run is not quite the same twice |

Something the simulator cannot do is said before the run starts, at its
line.

### The Renode board

**Make a Renode board from the devicetree** (`\hhR`) writes the board as
a Renode platform, `.blit/sim/BOARD.repl`, and opens it. A board script
does the same by itself for each run; the file is for debugging on the
board, or to go on from: under another name, as the command writes over
it. F5 debugs on it with this in the run configuration's `board`:

```json
"debug": { "preset": "renode", "machine": ".blit/sim/plank.repl" }
```

The processor (Cortex-M, RISC-V), its memories, interrupt controllers and
every device that is on are placed and wired as the tree says. Clock
controllers, power controllers and flash controllers that only have to say
"ready" are registers that say it. A device blit has no model for is a
stretch of registers that read as zero, and is listed. A model that an older
Renode lacks is left out in the same way, with a note.

### Describing a simulated part

What stands for a device is data. A project adds its own in
`.blit/simboard.json`, looked at before blit's:

```json
{
  "parts": [
    { "device": ["acme,uart"], "kind": "uart", "renode": "UART.NS16550",
      "with": { "wideRegisters": true }, "irq": "IRQ" },
    { "device": ["acme,clock"], "stub": {
        "ready": ["0x00[17] = 0x00[16]"],
        "start": { "0x00": "0x1" }, "brownout": { "0x74": "0x8" } } },
    { "device": ["acme,thermometer"], "kind": "sensor", "renode": "Sensors.TMP108",
      "qemu": "tmp105", "channels": { "Temperature": ["temperature", 1000] } }
  ],
  "machines": [ { "board": ["acme,plank"], "qemu": "mps2-an385" } ]
}
```

- **`device`**: its `compatible`; `*` stands for anything. `chip` limits a row to boards with one of these `compatible`, `when` to a property's value.
- **`kind`**: `processor`, `cpu lines` (an interrupt controller whose lines are the processor's own), `controller`, `uart`, `gpio`, `i2c`, `spi` or `sensor`. None for any other device.
- **`renode`**: Renode's model, and `with` its parameters. `"clock"` is what the processor runs at, `"$PROP"` a property's value, `"&COMPATIBLE"` the name of that part of the board.
- **`irq`**: the output that is its interrupt: `"IRQ"`, a list by the names of its interrupts, or `"numbered"` for one output each.
- **`stub`**: registers in place of a model. They keep what is written. `ready` makes bits follow others, `start` is what they hold at power-on, and `brownout` what they hold after one.
- **`qemu`**, **`channels`**: QEMU's device for a sensor, and for each channel its property and what a value is multiplied by.
- **`machines`**: the QEMU machine a `board` is.

blit's own, in src/editor/simmodels.cpp, are examples.

### Limits

- A simulated board is as good as its models. A driver that waits for something a model leaves out does not get past it: `monitor` shows where.
- Processors other than Cortex-M and RISC-V have no Renode board. QEMU runs any it has a machine for, with `machine`.
- Dropped replies are for I2C devices and a script's own. On SPI nothing tells an answer from none.
- In QEMU a stuck bit stops the program for a moment at each write to its byte, so timing changes.

## The simulator and the board compared

A simulator is only as good as its models, and a board can hold a surprise
of its own. "Compare the simulator with the board" (`\hh==`) runs the same
program on both, stops each at the same points, and lists where their
registers and interrupts differ. A driver that waits for a bit the
simulator never sets, a clock left at its reset value, an interrupt that
is pending on one side alone are each a line.

Both sides are reached through their gdb servers. The simulator is one
blit starts: [QEMU or Renode](#simulated-boards), with the machine the run
configuration, the devicetree or the comparison names. The board is the
run configuration's, through its [debug probe](#the-board-probe-and-port);
it is reset first, and what holds the probe (a debug session, a monitor)
lets go of it until the comparison is over. The board must hold the
program compared: blit reads it back, and offers to flash it where it is
another.

| Command | Keys | What it does |
|---|---|---|
| Compare the simulator with the board | `\hh==` | runs the program on both, and shows what differs |
| Compare the simulator with the board as it was | `\hh=b` | the simulator alone, against what the board had the last time |
| Show what differed between the simulator and the board | `\hh=h` | the last comparison again, nothing run |
| Edit how the simulator and the board are compared | `\hh=e` | opens `.blit/simcompare.json` |

The points are the breakpoints that are set, or those
`.blit/simcompare.json` names:

```json
{
  "simulator": "qemu:mps2-an385",
  "board": "probe",
  "points": ["main", "app.c:42", "UART0_Handler x3"],
  "registers": ["core", "interrupts", "UART0", "TIM2.CR1", "MODE@0x40020000"],
  "leave_out": ["TIM2.CNT", "RCC.CR.HSIRDY", "core.r3 at main"]
}
```

- **`simulator`**, **`board`**: a side each. `qemu`, `qemu:MACHINE`, `renode`, `renode:FILE` (a `.repl` or `.resc`), `probe` (the run configuration's board), `gdb:HOST:PORT` (a gdb server that runs already), or the file of a record. Without `simulator`: the first one here that has the board. Two simulators can be compared as well.
- **`points`**: a function, `FILE:LINE` or an address. `x3`: its first three arrivals, each compared.
- **`registers`**: `core`, `interrupts`, a peripheral, a register, or one of no SVD as `NAME@ADDRESS`; `*` stands for anything. Without it, all of the chip's that can be read with no effect.
- **`leave_out`**: what is not compared ([below](#what-always-differs)).
- **`svd`**, **`program`**, **`board_config`**: where they are not the run configuration's: the chip's SVD file, the ELF, and which run configuration is the board's. **`devicetree`**: the files of the simulated board's.
- **`reset`**: the server's command that starts the board's program anew, halted (`reset halt` for OpenOCD, probe-rs and pyOCD, `reset` for J-Link). `"-"`: none, it goes on from where it is. A `gdb:` side is not reset unless this says how.
- **`within_ms`**: how long a program may take to the next point (10 s). One that does not come is a difference too, and the tab says where it was.

In the tab:

```
QEMU 11.0.3 (mps2-an385) and the board (CM3DS_MPS2, openocd)
app.elf 95358268b28d
They differ at 3 of 3 points
61 values compared, 1 is left out

RCC reads as zero in QEMU at every point (2 registers): is it there?

main  app.c:61  2 differ
                    QEMU                    the board
    interrupt.IRQ8  off                     off, priority 4
    UART0.CTRL      0x00000000              0x00000002

step  app.c:12  2 differ
                    QEMU                    the board
    interrupt.IRQ8  on, priority 3          on, priority 7
    UART0.CTRL      0x00000003              0x00000001

TIMER0_Handler  app.c:25  2 differ
                    QEMU                    the board
    interrupt.IRQ8  on, priority 3, active  on, priority 7, active
    1 as at the point before
```

A value that differs as it did at the point before is only counted. A
peripheral that reads as zero on one side at every point is one line: most
likely the simulator has no model of it.

| Key | What it does |
|---|---|
| `x` | leaves out the value under the cursor from now on, or puts it back |
| `X` | leaves it out at this point alone |
| `l` | lists what is left out too |
| `a` | shows every difference at each point, also those that were there before |
| Enter | goes to the point's source |
| `r` | runs both again |
| `b` | runs the simulator again, against the board as it was |
| `k` | keeps the board's record in the project |
| `s` | stops a run |

### What always differs

Some values never agree: a counter, a chip's serial number, a ready bit
the simulator does not have. `x` on such a value writes it into
`leave_out`, by its name: a register (`TIM2.CNT`), a field
(`RCC.CR.HSIRDY`), a whole peripheral (`RNG.*`), a core register
(`core.r3`), an interrupt or a part of it (`interrupt.UART0.pending`).
With ` at POINT` behind it, it is left out there alone. The rest of a
register whose field is left out is still compared.

Each value is read twice at a point. One that moved while the program
stood still is not compared, only counted.

### With no board, and in CI

What each side had is kept in `.blit/compare`, as text. `k` copies the
board's into the project. Named as `"board"`, it is compared with the
simulator from then on, on a machine with no board:

```bash
blit --board-compare
blit --board-compare --simulator renode:board.repl --board recordings/board.record
blit --board-compare --board gdb:127.0.0.1:3333 --elf build/app.elf --svd chip.svd --at main --at app.c:42 --leave-out 'TIM2.CNT' --keep recordings/board.record
```

It exits with 0 where the two are the same, 1 where they differ and 2
where they could not be compared. It reads `.blit/simcompare.json` of the
folder it is run in (or `--root DIR`), or the file it is given.

### Limits

- Tried on QEMU and Renode, on Arm and RISC-V, with a simulator behind a probe's gdb server in the board's place, and with QEMU's `olimex-stm32-h405` against a real STM32H743.
- Without an SVD only the core's registers and, on Cortex-M, the interrupt controller are compared.
- A register whose read has an effect (a FIFO, a flag cleared by reading) is never read.
- The points are where both programs stop, so a stop changes what depends on time: timers, watchdogs, a peer on a bus.
- A chip has few breakpoints of its own, and those in flash need one each. A point that has no room waits until another is done with, and the tab says so.
- A dual-core chip is compared by the core its gdb server serves first.

## TrustZone's two images

**Check the TrustZone images (secure and non-secure)…** (`\ h V t`)
checks an Armv8-M project's two images against each other (STM32L5, U5
and H5; RP2350's Arm cores). They are the board's `elf` and
`debug.symbols` where its run configuration has both, else the two asked
for, in either order: the secure one is the one with entry functions.
A page says:

- **Entry functions**: each `cmse_nonsecure_entry` function
  (`__acle_se_NAME` in the secure image), its veneer (`NAME`), whether
  the veneer starts with an SG instruction and is in `.gnu.sgstubs`,
  and where the non-secure image calls it. A function with no veneer
  means the secure image wasn't linked with `--cmse-implib`.
- **Stale calls**: the non-secure image has each veneer's address from
  the import library it was linked against (`--out-implib`). When the
  secure image is built again and its veneers move, a non-secure image
  not linked again calls where a veneer no longer is, and faults with
  INVEP. blit marks such a call stale and says to build the non-secure
  image again.
- **Where they load**: each image's code, data and RAM. Overlap is a
  problem; STM32's secure alias (flash at `0x0C000000` for
  `0x08000000`, SRAM at `0x30000000` for `0x20000000`) counts as the
  same memory as its non-secure address.
- **The SAU**, as the project's CMSIS partition header sets it up
  (`partition_<device>.h`'s `SAU_INIT_*`, as STM32CubeMX writes it; one
  under a `Secure` folder first): each veneer must be in a non-secure
  callable region, and the non-secure image's memory in non-secure
  regions. Where the SAU is set up in code instead (the Pico SDK's
  RP2350), this part is left out.

## Packets, timing and pinouts

### Packets built from their fields

**Build and send packets** (`\ h * b`) opens the **Packets** tab: each
packet the project's `.blit/packets.json` describes, with its fields,
their values and the bytes they make, the length and the CRC worked out.
With no such file yet, blit offers to write one to begin with. Enter on a
field changes its value there (for the packets you send one at a time; the
file, and the sequences in it, keep theirs), `s` sends the packet, `r`
runs a sequence, `x` stops it, `d` lets go of the devices, `e` opens the
file. **Send a packet…** (`\ h * s`) picks one from anywhere. What was sent
and what came back is listed below, the newest first.

```json
{
  "links": {
    "mcu": {"serial": "board", "baud": 115200},
    "car": {"can": "can0"},
    "flash": {"spi": "/dev/spidev0.0", "hz": 1000000, "mode": 0}
  },
  "packets": {
    "read": {
      "link": "mcu",
      "start": "AA 55",
      "fields": [
        {"name": "len", "type": "u8", "length": true},
        {"name": "cmd", "type": "u8", "is": 1},
        {"name": "sensor", "type": "u8", "value": "TEMP", "values": {"TEMP": 0, "VOLTS": 1}}
      ],
      "crc": "crc16-modbus"
    },
    "ask for the VIN": {
      "link": "car",
      "id": "0x7E0",
      "fields": [
        {"name": "len", "type": "u8", "is": 3},
        {"name": "service", "type": "u8", "is": "0x22"},
        {"name": "did", "type": "u16be", "value": "0xF190"}
      ]
    }
  }
}
```

A packet's layout is written as a serial decoder's is ([Binary
frames](#binary-frames): start bytes, typed fields, a length, a CRC), but
that it may have no start bytes. A field's `value` is what it is unless
something else is said, `"is"` one that is always that (which is also how a
reply is known for the packet it is), and `values` gives names to some of
its numbers. A number may be an expression with those names (`READ | 0x80`,
`2 * 60`); a field with a `scale` is given as it reads (`21.5`). A value
that doesn't fit its field is refused, never cut short. On CAN a packet has
an `id` (`"extended": true` for one of 29 bits that would fit 11) and up to
8 bytes, or CAN FD's sizes up to 64.

| Link | Reached by |
|---|---|
| `"serial": "/dev/ttyACM0"`, or `"board"` for the run configuration's; `baud`, `framing` (`"8E1"`) | blit itself |
| `"can": "can0"` | can-utils' `candump` and `cansend` |
| `"can": "slcan:/dev/ttyACM1"`, `bitrate` | python-can, any adapter it drives |
| `"spi": "/dev/spidev0.0"`, `hz`, `mode` | Linux's spidev, by the Python package `spidev` |
| `"spi": "ftdi://ftdi:232h/1"`, `hz`, `mode`, `cs` | an FTDI cable, by the Python package `pyftdi` |
| `"spi": {"command": ["my-spi", "--bus", "2"]}` | a program of your own, run for each transfer: given the bytes in hex, it prints those it read in hex. Only in a folder you trust |

A packet that is not sent but looked for in [packet captures](files.md#the-projects-own-packets)
has a UDP or TCP `port` in place of a `link`.

A link is opened by the first packet sent on it and kept until the tab is
closed. It is listed in the [Devices](#devices) tab, and a serial monitor,
a flash or a debugger that needs the same port gets it. Opening a serial
port resets some boards (an Arduino Uno, many an ESP32): what is sent while
such a board boots is lost, so begin its sequences with a `wait`. The
devices are this machine's, also in a remote project.

### Sequences

**Run a packet sequence…** (`\ h * r`) sends packets one after another and
checks each reply; the first step that fails ends it, and says why (`both
sensors failed at step 1: reading: status is BUSY, not OK`). **Stop the
packet sequence** is `\ h * x`.

```json
"sequences": {
  "both sensors": [
    {"send": "read", "expect": "reading", "where": {"status": "OK", "value": "-40..85"},
     "timeout": 500, "retries": 2, "keep": {"temp": "value"}},
    {"wait": 100},
    {"send": "read", "with": {"sensor": "VOLTS"}, "expect": "reading", "where": {"value": ">= 3.0"}}
  ],
  "soak": {"times": 1000, "steps": [{"send": "read", "expect": "reading"}]}
}
```

- `send` a packet, `with` other values for some of its fields.
- `expect` the packet that is to come within `timeout` ms (1000). What else
  comes meanwhile is passed over: noise, another packet, one with a wrong
  CRC (the last is named if nothing better comes). Bytes from before the
  request don't count as its reply.
- `where` says what its fields have to be: a value or its name, `!= 0`,
  `>= 3.0`, `20..30`, or a list of which any will do.
- `keep` a field for later steps, as `$seq` in `with` and `where`
  (`"seq": "$seq + 1"`): `"keep": "seq"`, a list, or `{"name": "field"}`.
- `retries`: the whole step again, up to so many times, when no reply came
  or it wasn't what `where` says.
- `wait` so many ms, after the step's reply or by itself.
- `times`: the whole sequence again; what was kept stays.

Over SPI a reply has to be of a fixed size, and is clocked out after what is
sent, with the link's `fill` byte (0). `"overlap": true` takes it from the
same clocks instead, for a device that answers while it is asked.

Scripts can start neither command unless hardware is
[armed](hardware-tests.md#only-while-armed).

### A bus's timing

**Work out a bus's timing…** (`\ h * t`) asks for the peripheral, its clock
and the rate (`16MHz 115200`, `80M 500k 2M` for CAN FD), and lists the
dividers that come nearest, each with the rate it really gives and the
error. Enter on a row shows what goes in the registers, `r` asks for another
clock or rate, `o` for another peripheral. The peripherals of the run
configuration's chip come first, and where the project has an STM32CubeMX
file the clock is the one it says.

| Bus | Peripherals |
|---|---|
| UART | STM32, ATmega, RP2040 and RP2350 (Arm PL011), ESP32 |
| SPI | STM32, ATmega, RP2040 and RP2350 (Arm PL022), ESP32 |
| I2C | STM32 with `TIMINGR` or with `CCR`, ATmega, RP2040 and RP2350 (Synopsys DW_apb_i2c), ESP32 |
| CAN | STM32 bxCAN, Bosch M_CAN with CAN FD (STM32 G0, G4, H5, H7, L5 and U5, ATSAM), ESP32 TWAI, MCP2515, NXP FlexCAN |

The ESP32's family differs: the S3 and the C, H and P chips have a smaller
UART and SPI divider, and their I2C, like the S2's, keeps SCL high for the
sum of two registers. Each has its own entry, and the board's is the one marked. (The
ESP32-S3's I2C was measured on a board; the others' are from ESP-IDF's
driver.)

A row marked `!` breaks a rule of the bus, which is said below it: a UART
more than 2 % off, I2C's SCL low or high for less than its specification
asks, a CAN bit of under 8 quanta. For CAN each row also has its sample point
and how far off each node's clock may be.

SPI's rate is a ceiling, the most the device takes: only dividers that keep
to it are listed, the fastest of them first, however much nearer a faster one
comes (`80MHz 70M` on an ESP32 gives 40 MHz, not 80). Where none is slow
enough there is no row, and the closest rate is said with its dividers.
I2C's dividers are rounded to the slower side too, but one that has run out
is still listed, with its error. A UART's and CAN's come near from either
side.

More can be said after the rate: `sample=80` (CAN's sample point in percent;
otherwise 87.5, 80 above 500 kbit/s and 75 above 800), `rise=250 fall=30`
(I2C's edges in ns, which are part of each period), `mode=fast` (only a mode
with that in its name). Dividers a project already has are checked by saying
them: `n=8.6875` (a UART's or SPI's; with `pre=` where there are two),
`pre=12 low=20 high=16` (I2C), `pre=5 seg1=9 seg2=6` (CAN, in quanta; `seg1`
is everything from the first quantum to the sample point). An SPI's that are
faster than the rate said are shown, marked `!`. A 0 is checked like any other
number: `pre=1 n=0` on an ATmega's I2C is `TWBR` 0, and where a divider cannot
be 0 the tab says what it can be. `rise=0` and `fall=0` are edges that take no
time; left out, the registers are worked out for the longest the
specification allows.

A peripheral that is not listed is described in `.blit/bus-timing.json`:

```json
{"units": [{
  "name": "my SoC's UART", "bus": "uart", "chips": ["mysoc"],
  "clock": "sys_clk", "hz": 50000000,
  "modes": [{"times": 1, "n": {"from": 1, "to": 65536}, "set": {"DIV": "n - 1"}}]
}]}
```

A UART's or SPI's rate is clock / (`times` × `pre` × `n`), CAN's is clock /
(`times` × `pre` × (1 + `seg1` + `seg2`)), each divider a range (`from`,
`to`, `step`) or its `values`. I2C has either one count `n`, for a low time
of `low_times` × `pre` × `n` + `low_plus` clocks and a high time likewise,
or, with `"split": true`, a `low` and a `high` of its own, each times `pre`.
`set` has the registers' expressions. CAN FD's faster dividers go in `data`,
beside `modes`.

### Clocks

**Work out a clock…** (`\ h * k`) asks for the PLL, the clock in and those
wanted out (`8 -> 168, 48`, in MHz unless a unit is said), and lists the
settings that come nearest, each with what it really gives and how far off
that is. The PLLs of the run configuration's chip, of the project's
STM32CubeMX file or of its FPGA's part come first; the crystal is the one the
CubeMX file says, the speed grade the part's.

| Maker | PLLs |
|---|---|
| ST | STM32 F0, F1, F2, F3, F4, F7, G0, G4, H5, H7, L0, L1, L4, L4+, U5, WB: with the AHB's and APBs' prescalers and the FLASH's wait states |
| AMD (Xilinx) | MMCM and PLL of the 7 series, UltraScale and UltraScale+, by speed grade |
| Lattice | iCE40, ECP5, MachXO2 and MachXO3, Nexus |
| Gowin | GW1N, GW1NR, GW1NZ, GW1NSR, GW2A, GW2AR |
| Intel (Altera) | Cyclone IV E, Cyclone 10 LP, MAX 10 (`altpll`) |
| Raspberry Pi | RP2040, RP2350 |

In the tab, Enter on a row shows its settings and code, `r` asks for other
clocks, `o` for another PLL, `y` copies the code, and `w` writes it: for an
FPGA a Verilog module and its instance, as
[Make a clock](hdl.md#clocks-and-ip) does, for a microcontroller C at the
cursor of the source that was in front (ST's HAL, the pico-sdk).

More can be said in what is asked:

- a source by its name, `HSI 170`, or with its clock, `HSE=25 168`
  (`PAD=12 48` for an iCE40's own clock pin);
- `-` for an output not wanted (`100 -> -, 50`), or outputs by name
  (`SYSCLK=168MHz Q=48MHz`);
- `grade=-2` for another speed grade;
- settings a project already has, to check them: `8 d=8 m=336 p=2 q=7`
  gives the clocks they make, and what breaks the chip's limits.

A PLL that is not listed is described in `.blit/clocks.json`. All have one
shape: the phase detector runs at in / `d`, the VCO at that × `m` (×
`post`, where the feedback is taken after an output's divider), an output at
the VCO / its `div` (/ `then`, where there is a second divider).

```json
{"plls": [{
  "name": "my SoC's PLL", "chips": ["mysoc"], "clock": "XTAL", "hz": 24000000, "usual": "200",
  "in": [10, 50], "d": {"from": 1, "to": 63}, "m": {"from": 16, "to": 255},
  "pfd": [2, 25], "vco": [400, 1000], "prefer": "high",
  "outputs": [{"name": "CPU", "div": {"values": [1, 2, 4, 8]}, "hz": [1, 400]}],
  "set": {"PLLCFG": "(d - 1) * 256 + m:x", "CPUDIV": "log2(cpu)"},
  "code": "init"
}], "codes": {"init": {"language": "c", "lines": [
  "SYS->PLLCFG = ${(d - 1) * 256 + m:x};  // ${f_cpu:mhz} MHz"]}}}
```

Limits are in MHz, `hz` in Hz. A divider is a range (`from`, `to`, `step`)
or its `values`; `prefer` is the VCO wanted of settings equally near
(`high`, `low` or a frequency). `set` and the code's `${…}` are expressions
of `in`, `d`, `m`, `pfd`, `vco`, each output's divider by its name in small
letters and its frequency as `f_name`; after a `:` comes how it is written
(`mhz`, `x` for hexadecimal, `.3` for decimals, `b7` for binary digits).
`sources`, `grades` and `modes` are lists of variants, each with a `name` and
whatever it has different. `buses` are clocks divided from the first output,
each no faster than its `most`.

### Pinout cards

**Look up a pinout…** (`\ h * p`) searches the pinouts of connectors and
boards by the connector's name, a pin's or a signal's (`usb-c cc1`,
`esp32 gpio17`, `swclk`), and draws the card with its pins as they lie:
ground in one colour, supplies in another, what each pin can do beside it.
The project's own cards come first, then those for the run configuration's
chip or the design's FPGA. In the tab, `o` looks up another and `y` copies
the row.

- **Debug and programming**: ARM Cortex (10, 20 and 20 with trace), ST's
  STDC14, Tag-Connect, Raspberry Pi's 3 pins, AVR ISP, JTAG and UPDI, PIC
  ICSP, and the JTAG headers of Xilinx, Intel and Microchip.
- **Between boards**: Pmod, mikroBUS, UEXT, Qwiic and STEMMA QT, Grove, an
  FTDI cable's serial.
- **Everything else**: USB (A, B, Mini, Micro, USB 3, USB-C), HDMI, DVI, VGA,
  RJ45, RS-232, CAN, OBD-II, SD and microSD, SIM, M.2, mini PCIe, PCIe x1, ATX.
- **Boards**: Raspberry Pi and Pico, Arduino Uno, Leonardo, Nano and Nano
  ESP32, Adafruit's Feathers, ESP32-DevKitC and ESP32-S3-DevKitC-1, ST's
  Nucleo-64, the Blue Pill, the PocketBeagle, and the FPGA's pins on each FPGA
  board New Project knows.

A card of the project's own goes in `.blit/pinouts.json`:

```json
{"cards": [{
  "name": "Motor board J3", "words": "encoder pwm", "layout": "pairs",
  "pins": [["1", "3V3"], ["2", "GND"], ["3", "ENC_A", "PB4, TIM3_CH1"], ["4", "ENC_B", "PB5, TIM3_CH2"]]
}]}
```

`layout` is `list` (one under the other), `pairs` (a pin header's two rows,
odd and even), `dip` (down the left side and up the right; `left` says how
many are on the left) or `columns` (down one, then down the other). A board
with several connectors has `parts`, each with a `name`, `layout` and `pins`.
`words` are others it is found by, `chips` how the chips it is for begin.

## A CAN bus

**Watch the CAN bus…** (`\ h q w`) asks for the interface and records
what goes by on it: a SocketCAN one (`can0`, `vcan0`) through can-utils'
`candump -L`, or an adapter python-can drives, typed as
`INTERFACE:CHANNEL` (`slcan:/dev/tty.usbmodem1`, `pcan:PCAN_USBBUS1`,
`gs_usb:0`; on a Mac, where there is no SocketCAN, this is the way).
**Open a CAN log…** (`\ h q o`) reads a log instead: `candump -L`'s
lines, candump's own layout, python-can's logger's, or a Vector ASC log.

Either way the frames go through the project's CAN database, a DBC or a
KCD file (Kayak's XML): the one there is, or the one picked when there are
several (and, of a KCD file with several buses, the bus picked). With none
they are shown raw. The **CAN bus** tab has a row for each id, with its
message's name, how many frames came, their period and the last one's bytes,
and under it its signals decoded (Intel and Motorola byte orders, signed and
floating point ones, factor, offset and unit, multiplexed signals by their
multiplexer's value, and value tables' names: `Gear = Drive`). The same
frames go into a VCD in a wave tab beside it, each message's signals a trace
(with the bus's id, length and data), so a signal can be measured and
compared there as any other. While watching, the tab and the wave read on as
frames come.

In the tab, `s` (or **Send a CAN frame…**, `\ h q s`) sends one, typed
as cansend takes it (`123#DEADBEEF`, `18FEF100#01`, `123#R`; put the
interface first for another bus), with `cansend` or python-can; `x` (or
**Stop watching the CAN bus**, `\ h q x`) stops watching.

### Finding unknown signals

The bytes that have changed since the tab was opened are lit in each row:
in one colour where one of the database's signals has them, in another where
none does, on a lit background if they changed in the last half second. `b` (or
**Show the bits of the CAN messages (on or off)**, `\ h q b`) puts each
message's bits under it, highest first in each byte, lit the same way, and
lists the changing ones that are in no signal as the fields they look to be,
written `START|LENGTH` as a DBC does: `changes, in no signal: 60|4 (32
changes)`. Bits side by side are taken for one field until one changes
clearly more often than the bit below it, as the lowest bit of the next
field does.

`c` (or **Forget which CAN bits have changed**, `\ h q c`) starts over: press
it, then a pedal or a switch, and what lights up is what that moved.

### J1939

On a J1939 bus (trucks, tractors, marine engines) a message is known by its
parameter group, not its whole id, so the database's message is found
whoever sends it and at whatever priority. Under each id the tab says what
is in it: `PGN 65226, from 00 to all, priority 6`. Values J1939 keeps for
"not available" and "error" are said as that, and left out of the wave.

A message longer than 8 bytes comes in several frames (up to 1,785 bytes,
announced to all or sent to one address). blit joins them and gives the whole
message a row, a decode and a wave of its own; one whose frames stopped
coming is counted in the header as cut short.

blit reads a bus this way when the DBC says so (`VFrameFormat` or
`ProtocolType`), or once a message has come in several frames. `j` (or **Read
the CAN bus as J1939 (on or off)**, `\ h q j`) sets it by hand, as a KCD file
has no way to say it. The names of parameter groups are the database's to
give (SAE sells the list), so without a database only the
protocol's own groups have a name.

### Replaying a log

**Replay a CAN log…** (`\ h q r`, or `r` in the tab of a log) sends a log's
frames onto a bus again. It asks for the log, which of its buses if it has
several, the bus to send onto (any that can be watched), and how: at the log's
own speed, a multiple of it, as fast as the bus takes them, or one frame at a
time. A SocketCAN bus (`can0`, or a virtual one, `vcan0`) is written to
directly, any other through python-can: the project's own Python where it
has it, else `python3` (so for watching and sending too). Where neither
does, the message has an **Install** button, into the project's environment.

The **CAN replay** tab shows the frames just sent and those next, decoded,
and how late after the log's times they went out, on average and at most.

| Key | Command | |
|---|---|---|
| `p` | **Pause the CAN replay, or go on** (`\ h q p`) | |
| `n` | **Send the CAN replay's next frame** (`\ h q n`) | and pauses after it |
| `+`, `-` | | faster, slower |
| `x` | **Stop the CAN replay** (`\ h q X`) | closing the tab does too |

Error frames in a log are left out, as only a bus makes those. A log with no
times (candump's without `-t` or `-L`) can be sent a frame at a time or all
at once. A script can begin or drive a replay only while [hardware is armed for
scripts](plugins.md#limits-and-hardware).

### As a sequence diagram

**Show the CAN bus as a sequence diagram** (`\ h q d`) opens a [diagram
tab](files.md#diagram-tabs) of the last 2,000 frames, watched or from
the log, drawn by blit as a sequence diagram: each from the node that sends its message, as the
DBC has it, to each node that reads one of its signals (to the bus when
none does, or when there is no DBC), with its message's name and its
signals' values (`Engine Speed=1500 rpm, Gear=Drive`), else its id and
bytes. A run of the same frame is shown once with a count (`×12`), and
each frame after the first by its time.

**Show the ULP programs (ESP-IDF)** (`\ h e u`) shows the programs
the project's build made for the ultra-low-power coprocessor (the
ESP32's FSM ULP, the S2's and S3's ULP RISC-V, the LP core on the C5,
C6 and P4), each from its folder under `build/esp-idf` (what
`ulp_embed_binary` makes: `NAME.ld` and `NAME.elf`). For each, the page
says how much RTC memory it takes against what sdkconfig reserves
(`CONFIG_ULP_COPROC_RESERVE_MEM`; more is a problem), and lists the
variables it shares with the main core (`ulp_NAME`) with their
addresses, sizes and the lines of the main core's code that use them.
On the FSM ULP, which writes only the low 16 bits of a variable (the
high half holds the address of the instruction that wrote it), a read
in the main core's code that doesn't mask it (`& UINT16_MAX`,
`& 0xFFFF`, a `uint16_t` cast) is warned of. **Watch the ULP's
variables live (ESP-IDF)** (`\ h e U`) puts them all in the live
watch, so you can see them change while the board runs.

**Show the heap trace (ESP-IDF)** (`\ h e h`) reads what ESP-IDF's
heap tracing printed. Have the firmware call `heap_trace_init_standalone()`
with a buffer of records, then `heap_trace_start(HEAP_TRACE_LEAKS)` (or
`HEAP_TRACE_ALL`) and `heap_trace_stop()` around the code in question, then
`heap_trace_dump()`; with the serial monitor (or a saved log) in front, the
command takes the last dump in it. Each record's callers are found in the
board's ELF, and the records are put together by call site: the first
caller outside the heap's own functions (malloc, heap_caps_*, operator
new…). The page has a row for each site (allocations, bytes, and how many
are still allocated, the leaks first) and the largest site's callers. The
sites with allocations not freed go in the quickfix list, to step through
in the source. When the records filled up, the page says so: later
allocations were not recorded.

**Check secure boot and flash encryption (ESP-IDF)** (`\ h e s`)
puts what the project's sdkconfig asks for (secure boot v1 or v2, or
signed apps alone; flash encryption in development or release mode) next
to what the chip has burnt, read with `espefuse summary` when there is an
ESP32 board in the run configurations. Under that come plain findings,
dangers first:

- a chip that will not boot this build (secure boot or encryption burnt,
  and the project built without it);
- what the next boot burns for good (secure boot's key digest, release
  mode's encryption key), and how many turns development mode's count
  has left;
- the signing key not there, or committed to git, or in the folder and
  not in `.gitignore`;
- a partition table too early for a secure boot bootloader, `nvs` marked
  encrypted, NVS left unencrypted, and the insecure options left on.

Nothing here burns an eFuse. **Make a secure boot signing key
(espsecure)** (`\ h e K`) makes the key sdkconfig names (the
`espsecure` command line shown first), and never over a key that's
already there, which boards may trust.

## DMA buffers, caches and the MPU (STM32H7)

**Check the DMA buffers, caches and MPU (STM32H7)** (`\hC`) finds the
mistakes that make an H7's DMA transfers read stale or wrong bytes
without any fault, and lists them in the Problems tab, each at the HAL
call that uses the buffer, with why:

- a buffer in DTCM (0x20000000), which DMA1, DMA2 and MDMA's AXI port
  cannot reach (an error);
- a buffer used by BDMA (LPUART1, SPI6, I2C4, SAI4, ADC3, DFSDM2, as the
  handle's `Instance` says) outside SRAM4 (0x38000000), the only RAM
  BDMA reaches (an error);
- with the data cache on (`SCB_EnableDCache` in the sources), a buffer
  in cacheable RAM (AXI SRAM, SRAM1 to SRAM4) that no non-cacheable MPU
  region covers (the regions `HAL_MPU_ConfigRegion` sets, read from the
  assignments before each call) and that is not 32-byte aligned and
  sized, or that the sources never clean (`SCB_CleanDCache_by_Addr`,
  before a transmit) or invalidate (`SCB_InvalidateDCache_by_Addr`,
  after a receive) (warnings);
- a buffer that is not a global or static in the ELF (a local's address
  given to DMA, gone by the time the transfer ends: a warning). One
  declared `static` inside a function, or in a namespace, is found; of
  several with one name, a buffer is told of only when it would be wrong
  whichever it is.

The buffers' addresses and sizes come from the board's ELF (else the
newest `.elf` under the folder); the calls (`HAL_xxx_..._DMA(&h, buf,
n)`, both buffers of a `TransmitReceive`, a memory's or a register's
address before the buffer passed over, `HAL_DMA_Start`'s source and
destination), MPU regions and cache
calls from the project's own `.c` and `.cpp` files (ST's `Drivers/` and
`Middlewares/`, build folders and hidden ones left out), read off the main thread. The check knows an
H7's memory map only: a project for another chip (as its board, its
`.ioc` file or the headers it includes say) is not checked, which blit
says, and one that names no chip is read as an H7's, said too. A project
with no such call is told that there was nothing to check.

## Stack depth

**Show the stack depth** reads the stack usage files that GCC writes
when the firmware is compiled with `-fstack-usage` (a `.su` file for
each object, with each function's frame) and `-fcallgraph-info=su` (a
`.ci` file for each object, with its calls; GCC 10 and later). blit looks
for them under the build folder of the board's ELF (else the folder's
`build/`, else the folder itself). For CMake, add
`add_compile_options(-fstack-usage -fcallgraph-info=su)`.

The **Stack depth** tab lists each entry point, meaning each function that
nothing calls (`main`, the interrupt handlers), with its worst-case
depth: its own frame plus the deepest path through what it calls. The
deepest entry point is opened along the path that reaches that depth.
Each function also shows its own frame. Next to a depth, blit says when it
cannot be bounded:

- recursive (a call back into a function on the path, marked `↻`);
- a frame of unbounded size (`alloca`, a variable-length array);
- calls through a pointer (not followed);
- calls code with no stack data (a library built without `-fstack-usage`,
  counted as zero).

The first line also says whether the stack is big enough: `main`'s worst
path, plus the deepest interrupt handler (the entry points named
`..._Handler`, `..._IRQHandler`, `..._isr`) and the core's exception
frame (32 B; 104 B for a hard-float ELF, whose exceptions stack the FPU's
registers too), against the stack the linker gave: `_Min_Stack_Size`
(CubeMX's linker scripts), or `__StackTop` minus `__StackLimit`
(CMSIS's), read from the board's ELF. Interrupt priorities are set as the
program runs, so nesting is given as its bound: what every handler on
top of the others would need, and "enough unless interrupts nest" when
only that does not fit. An ESP-IDF program's `app_main` runs in a task,
whose stack is `CONFIG_ESP_MAIN_TASK_STACK_SIZE` (sdkconfig) and takes no
interrupts: it is measured against that alone.

Enter goes to the function in its source, and Tab opens or shuts its
calls. `/` filters by name and also lists matching functions that are
called from elsewhere. With only `.su` files, the tab lists each
function's frame, largest first.

## A register's number as its fields

**Show the bit fields of the number at the cursor** (`\cB`) splits a
number written to a peripheral's register (`USART1->CR1 = 0x200C;`,
`WRITE_REG(USART1->CR1, 0x200C)`, `SET_BIT`, `CLEAR_BIT`, `MODIFY_REG`)
into the register's fields from the board's SVD (the session's, else
the run configuration's `board.svd`, else the one in its chip's pack,
once fetched): each field's bits, its value, the
SVD's name for it and its description, the highest bits first. Choosing
a field flips a one-bit field, offers a field's named values, or asks
for a wider field's number; the number is written again as it was (`0x`
and its digits, more where needed, `u` or `UL`; C++'s `'` groups), as
one step to undo, and the list comes back for the next field.

The same works in SystemVerilog for a constant of a packed struct's type
(`localparam cfg_t CFG = 7'h2D;`, `cfg_t c = ...`, `cfg_t'(...)`): its
fields from the typedef in the files open, an enum's names for a field of
that enum type, the number written again as `7'h..`.

## Which interrupts and tasks share which globals

**Show which interrupts and tasks share which globals** (`\hog`) reads the
project's C and C++ and finds its entry points:

- `main`, `app_main`, and Arduino's `setup` and `loop`.
- Interrupt handlers by name (`*_IRQHandler`, `*_Handler`, `*_isr`; not
  `Reset_Handler`, which runs before `main` and calls it), by an
  interrupt attribute, by AVR's `ISR(vector)` (each named by its vector), or by registration (`IRQ_CONNECT`, `irq_set_exclusive_handler`,
  `gpio_set_irq_enabled_with_callback`, `add_repeating_timer_ms`,
  `gpio_isr_handler_add`, `esp_intr_alloc`, `attachInterrupt`, ...).
  STM32 HAL callbacks (`HAL_*Callback`) count too, since they run in the
  interrupt that calls them.
- Tasks: `xTaskCreate` and its forms, `osThreadNew`, `k_thread_create`,
  `multicore_launch_core1`, and a FreeRTOS timer's callback.

From each entry point it follows the calls to the project's functions
and notes every global read and written on the way, and whether
interrupts were off (a critical section) or a mutex was held. The report
lists the candidate races first: a global an interrupt writes and a task
reads or writes with interrupts on, one that isn't `volatile` though an
interrupt writes it, two tasks using one with no critical section or
mutex, and, as worth a look, a task writing one an interrupt reads (a
problem for anything wider than one word). Then comes a grid of entry
points against the globals two or more of them use, with R and W, `!`
where some use is with interrupts on and `·` where all of it is
protected. Each line links to its place in the source. `_Atomic`
globals are left out of the candidates.

These are candidates, not proof. The sources are read by their words,
with no preprocessor and no types, so code under `#if` counts whichever
branch it's in, calls through function pointers aren't followed, and a
local is told from a global only by being declared in the function. In
C++, a call `x.f()` counts as one of every class's `f`, as the type of `x`
isn't known, and functions written inside a class's body aren't read.

## RTOS tasks and queues

**Show the RTOS's tasks and queues** opens the **Kernel** tab, which
reads FreeRTOS's state (or Zephyr's or ThreadX's, below) each time a
board's session stops, and four times a second [while the board
runs](#while-the-board-runs). gdb is asked
for the layouts of the kernel's structures from the firmware's debug
information, and the kernel's lists are then read from the board's
memory. The tab lists:

![FreeRTOS's tasks and queues read from the stopped board: state, what each waits on, stack use, and who holds the mutex](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/rtos.png)

- each task, highest priority first, with its state (running, ready,
  blocked, suspended, deleted) and priority. An inherited priority is
  shown with the task's own priority beside it.
- what a blocked task waits on: receiving from or sending to a queue,
  taking a semaphore or mutex, a notification, or a delay.
- each task's stack: the bytes free now (not for the running task, whose
  stack pointer the kernel has only as of its last switch), the least it has had free (the
  part of FreeRTOS's 0xA5 fill still untouched), and its size where the
  build records `pxEndOfStack`.
- where a FreeRTOS task that is not running is (`in xQueueReceive
  (queue.c:1572) ← rx_task (main.c:88)`): the registers the port saved on
  the task's stack when it was switched out are read, gdb unwinds from
  them, and the core's own registers are put back. This works through any
  gdb server, probe-rs's included. It is done for FreeRTOS's Cortex-M
  ports, its RISC-V port (32 and 64 bits) and ESP-IDF's ports to RISC-V
  and Xtensa (there no register is changed: the frames are followed
  through the stack). On another processor, and for Zephyr's and ThreadX's
  threads, the tab says that this is not shown.
- the queues, semaphores and mutexes that the queue registry names
  (`vQueueAddToRegistry`, with `configQUEUE_REGISTRY_SIZE` above 0): how
  many items each holds, who waits on it, and which task holds a mutex.

**Enter** on a task goes to what it waits on, and on a mutex to the task
that holds it. **r** reads everything again. Once the session ends, the
tab keeps what it read at the last stop. Builds with more than one core
(ESP-IDF's FreeRTOS, FreeRTOS SMP) mark the task running on each core.
tasks.c must be built with debug information (`-g`), and the board must
use gdb, as all of blit's board presets do.

Under **Heap** it shows FreeRTOS's heap, found by the variables each
heap_N.c keeps:

- heap_4 and heap_5: the bytes free now (`xFreeBytesRemaining`), the
  least there have ever been (`xMinimumEverFreeBytesRemaining`), the
  allocations and frees made, and the free list walked from `xStart` to
  `pxEnd`, each free block with its address and size, the largest and the
  sum. heap_4's size is its `ucHeap`'s; heap_5's regions are given at run
  time, so its size is not known. FreeRTOS 11's heap protector
  (`configENABLE_HEAP_PROTECTOR`) is undone with the build's
  `xHeapCanary`. A list that runs into a block that was given out, or
  past 4096 blocks, is cut there and said to be.
- heap_2: the bytes free and its free list (which it keeps by size and
  never joins); it keeps no least-ever free.
- heap_1: the bytes left of `ucHeap`; it never frees.
- heap_3 is the C library's `malloc`, which keeps nothing FreeRTOS's own
  that can be read: the tab says so, as for a build with no heap.

The same tab lists **Zephyr**'s and **ThreadX**'s threads. For Zephyr,
the list in `_kernel.threads` (kept only with `CONFIG_THREAD_MONITOR=y`,
which `CONFIG_DEBUG_THREAD_INFO` turns on; without it the tab says so),
each thread's name (`CONFIG_THREAD_NAME`; else its address), priority
(below 0 a cooperative thread), state (running, ready, blocked on a wait
queue, sleeping, suspended, dead) and stack (free now from its saved
stack pointer, and the least it has had free from the 0xAA fill of
`CONFIG_INIT_STACKS`). Under them come Zephyr's message queues,
semaphores, mutexes, queues, FIFOs and LIFOs that are variables of the
firmware (as `K_MSGQ_DEFINE` and its kind make them): what each holds,
who waits on it, and which thread holds a mutex. Those made at run time
are not found. For ThreadX, the ring of created threads from
`_tx_thread_created_ptr`, each with its priority, state, the queue,
semaphore, mutex, event flags or pool it waits on by name, and its stack
(the 0xEF fill of ThreadX's stack checking). Both are sorted with the
most urgent first, the lowest number. ThreadX's queues, and either
one's heaps, are not read.

### While the board runs

With the tab on show, tasks, stacks, queues and the heap's sums are read
as the program runs, the core never halted, and the tab's first line
says so: `FreeRTOS live, through OpenOCD's Tcl port · tick 48210 · 6
tasks · 3 queues · CPU 37% busy`. It needs what the live watch needs:
OpenOCD 0.12 or newer, or QEMU ([the live watch](#live-watch)). Where the
board can't be read as it runs (an ESP32's, -S2's and -S3's cannot), the
tab says why, and is read at each stop as before. The kernel's layouts are asked of gdb at the session's
first stop, so a session that attached to a running board shows its tasks
once it has been paused once.

Each task then has its **share of the CPU**, in percent, over the last two
seconds, and the first line how busy the CPU was, which is all but the
idle task:

- counted by the kernel, where it is built to: FreeRTOS with
  `configGENERATE_RUN_TIME_STATS` 1 (and its timer), Zephyr with
  `CONFIG_THREAD_RUNTIME_STATS=y`. A task's time is added up as it is switched out, so one that runs
  for long without a switch shows it late.
- else sampled: which task is running is looked at up to forty times a
  second, over the last five seconds. That is a rough figure, and one
  that can be wrong when a task runs in step with the looks.

The lists change as they are read. A task caught between two of them is
looked at by itself and stays in the tab; a queue whose items can't be
counted that moment shows no count. The heap's free blocks and where each
blocked task is (its call path) are read at a stop only. On a chip with a
data cache (Cortex-M7), a debugger reads past the cache: what the core
has written and not yet flushed is seen late.

**r** has nothing to do while the tab is live. At the next stop
everything is read again.

## The heap as a map

"Show the board's heap as a map" (`\ d , h`) draws the heap of the board
being debugged: each block its allocator has given out, and the holes
between them, by address. Nothing is added to the firmware. blit reads the
headers the allocator keeps in the memory itself, through the debugger at
each stop, and while the board runs where [the live watch](#live-watch)
can (OpenOCD 0.12 or newer, or QEMU), the core never halted.

It knows these allocators, and shows each one the firmware has:

| Allocator | |
|---|---|
| FreeRTOS | heap_1, heap_2, heap_4 and heap_5, with `configENABLE_HEAP_PROTECTOR` too |
| newlib | its own malloc, and newlib-nano's |
| picolibc | |
| Zephyr | every `k_heap` and `sys_heap`, the system heap among them |
| ESP-IDF | multi_heap, an arena for each region of memory it has |

The map is read as [a program's](debug-and-profile.md#a-live-heap-map) is.
**A leak** is red, and the tab says `Keeps growing: blocks of 128 B, +3 KB
in 24 blocks over 12.0 s`. **A fragmented heap** is full of empty gaps, and the
third line says how much free memory is in how many holes and how large the
largest is. The keys are the same (`+ - 0`, `c`, `a`), and **r** reads it
again at a stop.

An allocator on a board does not keep who asked for a block. Blocks are
grouped by their size, headers included, but for those the kernel's lists
name: a FreeRTOS task's stack or control block (`blink's stack`), a queue. How
long a block has been held is counted from when blit first saw it.

A header that makes no sense ends the walk, and the tab says where in red:
`the header at 0x200010c8 is no block's: written over, by the block before
it as a rule`. While the board runs, a heap that changes under the read is
read again, and the last whole one stays on show.

- The firmware needs its symbols. The structures of FreeRTOS, Zephyr and
  ESP-IDF need `-g` too; the C libraries' do not.
- newlib-nano does not keep where its heap ends. blit looks for the variable
  that `_sbrk` keeps it in (`__sbrk_heap_end` as STM32CubeMX writes it,
  `heap_end`, `curbrk`); without one, the end is taken to be the first word
  that is no block's, and the tab says so.
- heap_5's regions are read from the firmware's array of `HeapRegion_t`. If
  that is a local variable, what is held before a region's first free block
  is not shown, and the tab says so.
- ESP-IDF can be built to use the heap code in the chip's ROM
  (`CONFIG_HEAP_TLSF_USE_ROM_IMPL`), whose structures gdb can't see. The tab
  says so.

## RTOS timeline (SystemView)

![the RTOS timeline from a SystemView recording: each task's and interrupt's runs, and the marks](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/systemview.png)

The Kernel tab shows the tasks as they are when the board stops. To see
them over time, as the program runs, blit reads SEGGER SystemView's
recordings. The program records with SEGGER's SystemView target code
(FreeRTOS, Zephyr, embOS and ThreadX all have its hooks; ESP-IDF's
`apptrace` writes the same format) and sends its packets over RTT, on a
channel named `SysView`.

- **Live, over RTT.** "Open the board's RTT" opens the `SysView` channel
  as a tab like the others, but sends it SystemView's start command (and
  asks for the task list and the system's description, as SEGGER's own
  host does) and keeps the packets instead of printing them. The tab
  shows one line that counts what has come: `SystemView: 1,834 events, 5
  tasks, 2.40 s`. It keeps 256 MB at most. With probe-rs, whose RTT
  cannot send down a channel before it is open, the program must call
  `SEGGER_SYSVIEW_Start()` itself.
- **Show the RTOS timeline (SystemView)** (Space h L) writes what the
  channel has sent so far to blit's cache (`sysview/`, dropped after a
  day: copy it to keep it), as a `.SVDat` file that SystemView itself
  opens too, and opens it in the **Trace** tab. With no
  SysView channel open, it asks for a recording to open. Opening a
  `.SVDat` file (from the tree, Go to file, or the command line) does the
  same.
- **Restart the SystemView recording** (Space h Q) stops the recording on
  the target, drops what was kept, and starts it again: a timeline from
  now.

In the Trace tab, the system (from the description's `N=`) is a group
with a track for each task, in the order they were created, named from
the task list. A task's track has two rows: the times it was ready, and
inside them the times it ran. A ready span says why the task stopped
being ready (`blocked, cause N`, SystemView's cause code). Interrupts
have a track of their own, named from the description (`I#15=SysTick`)
or by number. There are tracks for the timers (when there are any),
idle time, the program's marks (`SEGGER_SYSVIEW_MarkStart`/`Stop`, and
`SEGGER_SYSVIEW_Mark` as instants), and a **CPU load %** counter: the
time not idle in each millisecond. What a task printed with
`SEGGER_SYSVIEW_Print*` is an instant on its track, and the target's
overflow (packets it dropped) is an instant on the group, with the
count in the tab's line.

The reader was written from SEGGER's published target source (the
packet IDs, the variable-length numbers, the timestamp deltas). The
tests feed it recordings encoded by blit's own test code from that
source, not ones made by SystemView on a board, so a recording that
reads wrongly is worth a report with the `.SVDat`.

## Firmware images

An ELF, Intel HEX (`.hex`), S-records (`.srec`, `.s19`, `.s28`, `.s37`,
`.mot`), a UF2 or a `.bin` opens in the [binary inspector](binaries.md): the
address ranges it puts bytes into, its size and entry, and what its header
says (a UF2's family and blocks, an S-record's header; an ESP32 app image, a
`.bin` starting with 0xE9, its chip, flash mode and size, and each segment's
load address and where that is). **Enter** on a range shows its bytes, a
section's as it is where it runs. A `.hex` or `.srec` that is not one opens
as text.

![a firmware image in the binary inspector: its flash and RAM, its sections and their bytes](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/fwimage.png)

The [Contents](binaries.md#contents), [Checksums](binaries.md#checksums) and
[Parts](binaries.md#parts) tabs open the filesystems and images inside it,
check the CRCs and hashes stored in it, and list the libraries it is made of.

**Compare the firmware image with another build…** compares the image in front (else the
board's firmware, else the project's program) with [an earlier build](binaries.md#an-earlier-build)
of it or any other image, in the inspector's
[Compare tab](binaries.md#compare): it says they are the same, or lists
the address ranges where bytes differ and those only one of them has.
Enter on one shows both images' bytes there.

**Read the flash back and compare** reads what the board holds where its
firmware goes, and compares the two there: through the board's session while it
is stopped (F5, then F6), else through OpenOCD's `dump_image` (the board
running on), with the probe and target its flash settings name, else with
the tool the board is flashed with, where that reads (an RP2040's or
RP2350's by picotool, which needs no probe and restarts its program). An ESP32's
program is read with esptool, from where its build flashes it, and compared
with the `.bin` written there. It answers "is what is on the chip what I built".

## Kconfig (ESP-IDF)

**Configure the project (Kconfig)** shows an ESP-IDF project's
configuration in a tab, the way menuconfig does, without a terminal:
blit runs `idf.py confserver` (ESP-IDF's JSON server for IDEs) with the
same environment as the Build tab's ESP-IDF tasks, reads the menus from
`build/config/kconfig_menus.json` (which CMake writes as it configures,
the first thing confserver does), and asks the server for every value.

![ESP-IDF's Kconfig in a tab, as menuconfig has it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/kconfig.png)

Each line is a menu (`▸` shut, `▾` open), a choice (its option chosen
after it, the options under it as `( )` and `(•)`), a switch (`[ ]`,
`[x]`), or a number or text (`Title: value`), with its symbol's name
after it; `•` marks a value that is not its default. Only what the
server says is visible is shown, so a setting that depends on a switch
appears when the switch is turned on.

| Key | What it does |
|---|---|
| Enter | turns a switch on or off, chooses an option, opens or shuts a menu or choice, or asks for a number or text (checked against its range) |
| Tab | opens or shuts the line's children (a switch that has some, too) |
| `/` | filters by title or symbol name; the menus above each match are opened |
| `?` | shows the line's help, whether it has its default value, and what it depends on |
| `d` | puts its default back (ESP-IDF's confserver protocol 3) |
| `s` | saves to `sdkconfig` |

Each change is sent to the server as it is made and the tab shows what
it changed; nothing is written until `s`. The first line says whether
there are changes not saved. Closing the tab ends the server. A project
on another machine is configured with its Menuconfig task instead.

## STM32CubeMX projects (.ioc)

Opening a `.ioc`, or **Show the CubeMX project's pins and clocks** (the
`.ioc` in front, else the folder's), shows the project in two tabs (named
with a line, `blit led.ioc:14`, its text is opened there instead).
**Pins** lists every pin of the package in order of position, with what
CubeMX assigned it (`GPIO_Output`, `USART2_TX`, `SYS_JTMS-SWDIO`), its
label, and its mode; power, reset and boot pins are dimmed. Below them
come the modes that have no pin (SysTick), the peripherals in use, and
the clocks as CubeMX stored them in the file (`SYSCLK 72 MHz`, `APB1
36 MHz`), followed by RCC's sources, multipliers and dividers. blit does
not solve the clock tree: these are the values CubeMX worked out when it
last saved the project. **Package** draws the chip, with each pin in its
place, coloured by what it is used for (GPIO, a peripheral, the system's
debug and oscillator pins, power), and its name and label beside it; a
BGA's or WLCSP's balls are drawn as a grid. "Open as text" shows the
file itself.

![an STM32CubeMX project: its pins in package order with what each is assigned, and the package drawn](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/ioc.png)

| Key (in Pins) | What it does |
|---|---|
| Enter | goes to the line of the `.ioc` that sets the pin, in its text |
| `a` | assigns the pin: `GPIO_Output`, `GPIO_Input`, `GPIO_Analog`, one of the signals the pin can carry, or `Reset_State` to free it |
| `l` | sets the pin's label (its `GPIO_Label`) |
| `g` | runs CubeMX's code generator on the project (`STM32CubeMX -q` with `config load` and `project generate`), its output in the Build tab. It asks first, as CubeMX rewrites `Core/`, `Drivers/` and the Makefile outside the USER CODE blocks, and says how many files git has uncommitted under the project; with a tab of the project's not saved it refuses until it is |
| `f` | fetches the MCU's pin data, when it is not here (it asks first) |

Both tabs count the pins the same way: those assigned, of the package's
I/O pins (`8 of 37 I/O pins assigned`).

Each change is written to the `.ioc` at once, but not while its text is
open with changes that are not saved; once saved, Pins shows them. Only the pin's own keys
and the pin list change; every other line is kept as it was, so CubeMX
opens the file as before (freeing a pin also takes a shared signal's
`SH.` keys with it). A peripheral signal assigned this way still needs its
peripheral's mode set in CubeMX: when the project does not enable that
peripheral yet (it is not among the `Mcu.IP` lines), blit says so, as
CubeMX would otherwise drop the pin or generate no code for it.

The package and each pin's signals come from ST's pin data: the MCU's
file from [STM32_open_pin_data](https://github.com/STMicroelectronics/STM32_open_pin_data)
(BSD-3-Clause), which holds the same files as CubeMX's own `db/mcu`.
blit looks for it in `BLIT_STM32_PIN_DATA`, in
`~/.local/share/blit/stm32-pins`, and where CubeMX is installed
(`~/STM32CubeMX`, `/Applications/STMicroelectronics/STM32CubeMX.app`,
`/opt/st/stm32cubemx`). If none has it, the Pins tab still lists the
assigned pins, and `f` offers to fetch the one file (15 to 150 KB) into
`~/.local/share/blit/stm32-pins`, naming it and where it comes from
before anything is fetched. CubeMX itself is found on the `PATH`, in
those same places, or through `BLIT_CUBEMX`; ST's installer needs an
account on st.com, so blit does not offer to install it.

### USER CODE blocks

In a C file CubeMX generates (one with
`/* USER CODE BEGIN ... */` and `/* USER CODE END ... */` lines), the
lines inside each block are marked in the gutter with a green bar: what
is kept when CubeMX generates the code again. The first edit outside the
blocks in such a file says that it will be lost, once a file.

**Preview CubeMX's generation** (`\hG`) generates the code from a copy
of the project's .ioc into a folder of its own under blit's cache (the
project's `Core` copied in first, so that its USER CODE is kept as it
would be), then compares it with the project's files (`diff -ru`, ST's
`Drivers` and `Middlewares` left out) in the Build tab: what the next
"Generate code" would change, without changing anything.

![a KiCad schematic checked against the CubeMX .ioc: the pins that disagree](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/kicad.png)

### KiCad schematics

**Show the schematic (KiCad)** (`\hhk`) takes the
project's root schematic: the `.kicad_sch` beside the folder's
`.kicad_pro`, or the one in front (its project's root if it is a sheet).
It lists the parts and nets on a page and, where KiCad's `kicad-cli` is
installed (on the PATH, or in KiCad's Mac app), opens the root sheet drawn
as SVG in an image tab. **Check the schematic against the CubeMX pins
(KiCad)** (`\hhK`) finds the MCU (the part with the most port pins, `PA0`
and on, preferring one whose value names the `.ioc`'s part) and compares
each of its pins with the `.ioc`. A pin the `.ioc` assigns that the
schematic connects to nothing, and a pin wired in the schematic that the
`.ioc` leaves free, are warnings. So are SDA and SCL, or MOSI and MISO,
crossed between net name and signal. A UART net named TX on an RX pin
(often named from the other end), and a net whose name doesn't match the
pin's label, are notes. They show on a page and as problems on the
`.ioc`'s line for the pin. The nets come from `kicad-cli sch export
netlist` when it is there. Without it, blit reads the schematic files
itself:

- symbols from the schematic's embedded library, rotated, then mirrored;
- wires joined at their ends and at junctions (a wire end on another wire's middle needs a junction, as in KiCad);
- labels local to their sheet, global labels everywhere;
- power symbols named by their value;
- hierarchical labels joined to their sheet's pins, with sheets followed.

Buses are not followed. On the test projects (KiCad 9) the files read this
way give the same nets as `kicad-cli`.

### From a signal to the board, and KiCad linked

**Follow the signal to the board (KiCad)** (`\hhn`) draws the whole way of
the signal at the cursor, as a diagram: where it is in the sources, the
chip's pin or ball, the net, what the net goes through (a resistor, an LED,
a resistor pack), and the connector or the chip at its end. It starts from:

- a top-level port of the Verilog or VHDL design, or a port of a module below that comes out at one;
- a constraint's line (`.xdc`, `.sdc`, `.pcf`, `.lpf`, `.pdc`, `.cst`, `.qsf`);
- a pin the firmware names: STM32's `LED_Pin` and `LED_GPIO_Port`, ESP-IDF's `GPIO_NUM_5`, Nordic's `NRF_GPIO_PIN_MAP(0,13)`, `PB5`, or a plain number with PIN, GPIO or LED in its name;
- a line that uses a pin (`GPIOA, GPIO_PIN_5`), or an `.ioc` pin's line.

Anywhere else it lists them all to choose from. blit finds the chip on the
board by its pins: an FPGA's by the package's numbers, a microcontroller's
by the names on its symbol, the part the project names first. A signal that
ends at another chip goes on to the port or firmware pin there. Supplies are
not followed. Each net says how it is routed (`2 pads, 14.2 mm on F.Cu`).
`Enter` goes to a signal's source, and `t` opens the steps as a table. What
does not agree is outlined and said: a pin with nothing on it, a pin the
chip has not, a layout that is behind its schematic.

**Show the board (KiCad)** (`\hhp`) draws the layout (`.kicad_pcb`) and
each sheet of the schematic in a tab, the signal at the cursor lit. A click
chooses a net, a part or a pin, and the bottom row says which port or
firmware pin is on it, also through series parts.

| Key | |
|---|---|
| `Tab` | The next drawing: the layout, then each sheet |
| `/` | Find a net or a part by name, or a net by its signal |
| `Enter` (`gd`) | Go to the signal's place in the sources |
| `t` | Follow the net as a diagram |
| `z` | Only what is round it, or all |
| `L` | Link with KiCad, or unlink |
| `r` | Read the files again (blit does so when they are saved) |
| `Esc` | Let go of what is chosen |

A layout with no schematic beside it is read alone. KiCad 6 to 10 files are
read. Text on the board other than the parts' names is left out.

**Link with KiCad** (`\hhl`) lights what you choose in blit in a KiCad
that is running, and what you choose there in blit. KiCad has two ways in,
and blit uses whichever is there:

- **Its editors started on their own** (`eeschema led.kicad_sch`, or the Schematic Editor opened from the desktop, not from KiCad's project window). They listen on this machine's ports 4243 and 4242, and nothing needs setting up. The PCB editor lights nets this way, not parts. With both editors on their own, they hear blit but tell only each other what you choose.
- **KiCad 9's API**, for the PCB editor, also from the project window. Turn it on in KiCad under Preferences, Plugins, "Enable KiCad API". Nets, parts and pads go both ways.

KiCad 9's API has no schematic, so the Schematic Editor is linked only
when it is started on its own. Its cross-probing settings (Preferences,
Schematic Editor, Display Options) apply. blit matches what is selected in
the PCB editor by the saved file, so save the board after changing it.
Nothing is sent before you link, and nothing leaves this machine.

## Devicetree

For Zephyr applications, and for boards in a Linux kernel or U-Boot tree.
blit reads the tree from its sources each time, so an overlay's effect
shows as you save it, before any build.

**Show the devicetree** (`\hht`) shows the final tree, each property with
the file and line that set it. What an overlay set is coloured, and what
was there before is said beside it, with its own line
(`app.overlay:4  was <115200> (plank.dts:25)`). The cursor starts on the
line of the file you came from.

| Key | |
|---|---|
| `Enter` | Go to the line that set it |
| `b` | Go to the line that had set it before |
| `o` | Only what the overlays set, or all of it |
| `e` | Only the devices that are on, or all of them |
| `l` | Lay another overlay over it, or take one off (`a` does too, here) |
| `p` | The pins of the device at the cursor |

**Show the devicetree's pins** (`\hhT`) lists the pins of each device that
is on: those of its `pinctrl` states, its GPIOs and its interrupts on a
pin, also through a connector's `gpio-map`. A signal an overlay moved says
where it was (`USART1_TX, was PA9`), and the pins it left are listed as
free. A pin that two devices use is listed first, and is a problem at the
line that made it one, in the text and in the Problems list. It is a hint
only where both devices take the pin by the same property (a shared reset,
maybe meant), or where the line is in a file that isn't yours, as in
Zephyr's own boards. A device's sleep state may use the pins of its
default state, and a pin set up as a GPIO by `pinctrl` may be the same
device's GPIO; neither counts.

| Key | |
|---|---|
| `Enter` | Go to where the pin is written |
| `a` | Put the device's signal on another pin |
| `b` | Go to where the device takes it |
| `t` | The device in the tree |
| `l` | Lay another overlay over it, or take one off |
| `s` | Hold the pins against the schematic, or leave it out |

`a` lists the pins the signal can be on, and who has each already. A GPIO
can go to any pin of the chip's GPIO controllers; a peripheral's signal to
those the chip's files have a `pinctrl` state for (`&usart1_tx_pb6` to
`&usart1_tx_pa9`). The line is changed in the file's tab, unsaved: one undo.
Where the line is in a file that isn't yours, as in Zephyr's own boards, the
property is set again at the end of the application's overlay
(`app.overlay` is made if there is none). Pins written as a group in one
state (nRF's `psels`, most of Linux's) cannot be moved this way: `a` goes to
their line.

**Check the devicetree against the schematic (KiCad)** (`\hhv`) adds the
net each pin is on in the project's [KiCad schematic](#kicad-schematics),
and what is at its other end. A pin connected to nothing or to a supply,
one whose net is named for another signal, and SDA and SCL or MOSI and
MISO crossed are warnings; TX and RX named from the other end are a note.
Pins wired in the schematic that no device uses are listed too.

Where the tree comes from:

- **A Zephyr build's folder**: the board, shields and overlays its last configuration used (`build_info.yml`, Zephyr 4.0 and later), and the overlay in front if the build hasn't taken it in yet. Each image of a sysbuild is one to choose.
- **A board's `.dts`** in front, or one that includes the `.dtsi` in front, with the include folders of the kernel, U-Boot or Zephyr tree it is in.
- **An overlay** (`.dtso`, `.overlay`) in front with no build: blit lays it over the board it is named for, or asks which.
- **A compiled tree** (`.dtb`), which says no files and lines.

The sources go through a C compiler's preprocessor (the build's own, else
`cc`, `gcc` or `clang`). Where there is none, the tree of the last build
is shown, and that is said. What the preprocessor or the reader finds
wrong is a problem at its line. Files on another machine are not read.
Bindings are not checked: Zephyr's build and `dt-validate` do that.

### Describing a pin controller

Each pin controller writes a pin in its own way. blit knows those of STM32,
nRF, ESP32, RP2040 and RP2350, Renesas RA, Silicon Labs, i.MX, i.MX RT,
TI's CC13xx, CC26xx, AM335x and K3, SiFive, Rockchip, Raspberry Pi,
MediaTek, Microchip SAM, Allwinner and Qualcomm. Others are read by the
pins the sources name (`UART0_TX_PA1`), and what cannot be read is listed
under the table. A project adds its own in `.blit/pins.json`, looked at
before blit's:

```json
{ "pins": [ {
    "name": "My SoC", "controller": ["acme,soc-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0[15:8]", "gpio": "c0[3:0] == 0" } ],
    "named": "P{letter n / 16}{n % 16}",
    "gpio": [ { "controller": ["acme,soc-gpio"], "pin": "bank * 16 + c0" } ] } ] }
```

- **`controller`**: the pin controller's `compatible`; `*` stands for anything.
- **`read`**: the `property` that lists pins, how many `cells` each takes (1), and from these (`c0`, `c1`...) the `pin`'s number, when it is `none`, when it is set as a plain `gpio` or as `analog`, and the number of the alternate function it is given (`af`). With `refs`, each cell names a node that has the cells.
- **`named`**: the pin's name from its number `n`; `letter` makes 0 an A. Without it, the name is what follows one of `said` in the sources' macros (`_IOMUXC_`).
- **`gpio`**: for a GPIO controller, the pin's number from a GPIO's cells. `bank` is what the controller's label ends in (`gpio2`: 2, `gpiob`: 1). `through` names a property that lists the pins' nodes instead.
- **`with`**: names for properties of the pins' node or of the controller, for use in the expressions.

The expressions are those of [a chip's description](#describing-a-chip).
blit's own, in src/editor/dtpinrules.cpp, are examples.

## Power traces (PPK2)

**Record the board's current with a PPK2…** records a Nordic Power
Profiler Kit II: the board's current, and the PPK2's eight logic inputs,
in a wave tab beside what you were in that follows them as they come.
Choose the way the PPK2 is wired: as an ampere meter (the board powered
on its own, at the voltage you choose, which the PPK2's calibration
takes) or as a source meter (the PPK2 powers the board at that voltage,
and stops powering it when the recording stops); `source 1800` or
`ampere 3000` typed sets any voltage from 0.8 V to 5 V. **Stop recording
the PPK2** ends it; the tab keeps what it has.

![a Nordic PPK2 power trace: the board's current as it sleeps and wakes, with its logic pins under it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/power.png)

The current is the PPK2's 100,000 samples a second averaged to 10,000,
in microamps (`current_uA`), with the lowest and highest sample of each
(`lowest_uA`, `highest_uA`) so that a spike shorter than 0.1 ms still
shows; each is a plot (see "Plots" under Waves), and the logic inputs
are `D0` to `D7`. The markers, `v` and the cursor measure between
edges as in any dump; the recording is a VCD in blit's cache
(`numbers/`, dropped after a day). Its VCD says when it began by the
wall clock, so its cursor and the serial and RTT monitors' lines move
together ([One time cursor across tabs](#one-time-cursor-across-tabs)).

**Save the PPK2 recording as CSV…** (`\hPc`) writes the last recording
(this session's, or the newest in blit's cache; one still under way, up
to now) for a spreadsheet or a script: `seconds` from the first sample,
`current_uA`, `lowest_uA` and `highest_uA`, then a column of 0 and 1 for
each logic input, under the name the board gives it. An input that
changes between two samples has a line of its own, with no current.

The PPK2 is talked to through [ppk2-api](https://github.com/IRNAS/ppk2-api-python)
(IRNAS, GPL-2.0), run by a helper of blit's (`blit_ppk2.py`, written to
`~/.local/share/blit/ppk2/`) in a process of its own: blit neither links
nor ships it. The first time, blit offers to install it and pyserial
(ppk2-api 0.9.2, 16 KB, and pyserial 3.5, 91 KB, from PyPI) into a venv
of its own (`~/.local/share/blit/venvs/blit-ppk2`), saying so before
anything is fetched. The first PPK2 plugged in is used.

### Energy per region

To measure what a piece of code costs, drive a
GPIO high around it and wire the GPIO to one of the PPK2's logic inputs:

```c
HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_SET);    // STM32 HAL
radio_send(packet);
HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
// ESP-IDF: gpio_set_level(GPIO_NUM_5, 1) ... 0; Pico SDK: gpio_put(5, 1) ... 0
```

The board can name the inputs in its run configuration, `"board": { ...,
"ppk2": { "D0": "radio send", "D3": "sensor read" } }`. **Show the
energy per region** (`\hPe`) reads the last recording (this session's, or
the newest in blit's cache) and writes a table. For each input that went
high it gives the passes, the energy of each on average, the time high,
the energy in all, its share and the mean current. A last row covers the
time in no region. The voltage is the one the recording was made at,
and energy is current times that voltage over time, from the samples
averaged to 0.1 ms, so a region shorter than that is measured only as
well as its share of a 0.1 ms bin.

The energy of each region's pass is also kept with [the project's numbers by
commit](build-and-test.md#what-changed-since-a-commit) (`energy a pass:
radio send`), or the board's mean power where no input went high. It is
kept at the commit that was checked out when the recording began, so a
recording can be read after the next commit; the page names that commit. One
made outside git, or still going on, isn't kept.

This works the same on ESP32, RP2040
and STM32, since it needs only a GPIO. Energy per function, from the
SWO's PC samples lined up against the current, isn't done yet: blit's
SWO reader hasn't been tried on a board.

### Sleep, wakes and battery life

**Show sleep, wakes and battery life** (`\hPw`) works out from a recording
when the board slept, what woke it, and how long a battery will last. It
takes the recording in the tab in front, or the last one made. The waves
come up with two rows over the current, the sleep state and what woke the
chip. Beside them is a page with:

- the battery's life, with the sum it comes from;
- what drains it, the largest first: the sleep itself, each cause of
  waking, the battery's self-discharge. Each has the life without it;
- each sleep state's time and mean current, and each cause's wakes, with
  how long the chip stayed awake and the charge each one took;
- what doesn't add up: a state that draws more than it should, or a sleep
  the board announced while its current stayed up.

The recording can be from any meter:

- a PPK2, recorded by blit;
- an instrument's readings, logged with `l` in its tab (`MEAS:CURR? every
  0.02`), or the supply rails' log;
- a meter's own CSV or VCD, with **Open a current recording…** (`\hPo`).
  blit looks for a time column and a current column by their names and
  units: `Timestamp(ms),Current(uA),D0-D7`, `time,current (A),voltage (V)`.
  A current with no unit is taken to be in amps.

**Asleep** is what lies below a threshold blit finds between the current's
two levels. A pulse shorter than 1 ms is part of the sleep it is in, as a
regulator's are. A meter that reads slowly misses short wakes, or
measures only a piece of them.

**What woke it** comes from what the firmware logs. Print it as the chip
wakes (`Wakeup cause: RTC`, `Woken by the button`) and before it sleeps
(`Entering Stop 2`), with the serial or RTT monitor open. blit reads the
monitors' lines beside the recording by the wall clock, and gives each to
the nearest change of the current. A file made without a wall clock (the
nRF Connect program's CSV) can be lined up first with **Align this tab's
time with the shared cursor** in its waves; then ask again. Or wire what
wakes the chip to one of the meter's logic inputs, which needs no log.

**Edit the sleep states and the battery** (`\hPb`) opens
`.blit/power.json`, made with an example where there is none:

```json
{
  "states": { "Standby": "2 uA", "Stop 2": "20 uA" },
  "log": { "names": { "4": "RTC alarm" }, "bits": { "0x1": "Button" } },
  "wakes": { "D1": "Button" },
  "battery": { "mAh": 230, "usable": 85, "self_discharge": 1 },
  "use": { "RTC alarm": "every 15 min", "Button": "20 a day" }
}
```

- **`states`**: the sleep states, and the most each should draw. A sleep
  the log doesn't name is the first state it fits under.
- **`sleep`**: how a sleep is known. `"below": "20 uA"` sets the threshold,
  `"input": "!D1"` takes it from a logic input (`!`: while it is low), and
  `"shortest": "1 ms"` is the shortest sleep or wake that counts.
- **`log`**: `names` turns what the log prints into a cause's name, and
  `bits` names the bits of a number, as a wakeup flag register has.
  `sleep` and `wake` are regular expressions for lines worded another way;
  their first group is the state or the cause. `file` is a log to read,
  each line starting with its date and time, as **Log the serial port to a
  file…** writes it. `late` is how long after the event its line may come
  (`"250 ms"`).
- **`wakes`**: the logic inputs that wake the chip, by their number or the
  board's name for them.
- **`battery`**: its capacity in `mAh`, the percentage `usable` before the
  board browns out, and its `self_discharge` in percent a year. Behind a
  switching regulator, also its `volts` and the regulator's `efficiency`
  in percent.
- **`use`**: how often each cause comes in real use (`every 15 min`, `20 a
  day`, `never`; `*` for the others). The charge of each wake and the
  current asleep are the measured ones. Without it, the battery's life is
  that of the recording repeated.
- **`signal`**: which current, where a recording has several; and
  **`volts`**: the board's, where the recording doesn't say.

The life is the usable capacity divided by the average current. A real
cell also gives less when it is cold, old or asked for short peaks, which
`usable` has to allow for.

## One time cursor across tabs

The tabs that show time share one time cursor, the time bus: a wave tab
(a PPK2 recording among them), a trace tab, a [packet
capture](files.md#packet-captures), and a serial, RTT or semihosting monitor. Move the cursor in one, and every linked tab moves
to the same moment, each in its own time: a spike in the board's current
marks the line the board printed just before it, and choosing a line in
the monitor puts the current trace's cursor where that line came.

- In a wave tab and a trace tab, the cursor is the tab's own (moved by
  the mouse or the keys as always).
- In a packet capture, it is the packet chosen, or the last one that came
  by the shared cursor's moment.
- In a monitor, it is the line chosen: copy mode's cursor (**Copy mode
  in the terminal (Vim's keys over its lines)**), or the first line
  selected. Each line keeps the time it came by the host's clock, the
  times **Show or hide the serial port's times** shows. When the shared
  cursor moves elsewhere, the monitor selects the last line that came at
  or before it, and scrolls it into view (copy mode's cursor goes there
  instead, while copy mode is on).

The bus's time is the host's wall clock. A tab whose clock blit knows by
it is linked as it opens: a monitor, by its lines' times, and a PPK2
recording, whose VCD says when its first sample was (a `$comment` with
`unix_ns=` and the time in nanoseconds, which any tool's VCD may carry
too). So are an instrument's logged readings, a scope's traces and the supply
rails' log ([bench instruments](#bench-instruments-scpi)). So the current and the board's log line up with no setting. So do a packet capture's, unless its device counted from when it started. So
does a trace of system calls (strace's or fs_usage's, whose times are the
wall clock's) and a bpftrace program's plot (see
[system calls on a timeline](debug-and-profile.md#system-calls-on-a-timeline)).

A simulation's dump and another trace keep their own time, from their start,
and neither move nor follow the shared cursor until you line them up:

- **Align this tab's time with the shared cursor** (`\Ta`): the tab's cursor now
  is the shared cursor's moment. Do it once, at a moment you know in
  both tabs (an edge in the waves, the line the firmware prints at it),
  and the tab follows from then on. Do it again somewhere else, and its
  clock's drift is fitted too, against the bus's (the report gives it in
  parts per million).
- **Link this tab's time cursor (on or off)** (`\Tl`) lets a tab go its own way,
  and back. Linking two tabs that both keep their own time (two
  simulations, a simulation and a trace) shares their time from 0.
- **Shift this tab's time by…** (`\Ts`) moves the tab's time on the bus by a
  length you type (`1.5 ms`, `-20 us`): later on the bus for a positive
  one.
- **Clear this tab's time alignment** (`\Tc`) forgets its alignment.
- **Show the time bus** (`\Tt`) opens a page with the shared cursor and, for
  each tab, its clock, its offset, its drift, the moments it was lined up
  at, and where the cursor is in its own time.

A board's own clock is on the bus too, fitted as its records come: defmt's
target timestamps (each beside the host's time defmt-print gave it), and
the SWO trace's local timestamps (beside the time they came). Its counter
is unwrapped as it wraps (a 32-bit microsecond count every 71 minutes),
and a reading far off the fit so far (the board was reset) starts the fit
again. The page shows its offset and drift against the host's clock, or
the nanoseconds a tick where the timestamps are counts of a clock whose
rate is not given.

## Crash dumps decoded

When a firmware crashes and its dump comes out in a task's or a run's
output, or in a serial tab (see "The serial monitor"), each address in
it is told as its function and line of source,
in dim lines under the line that gave it, and the innermost frame of the
project's own code is a problem (`Crash at motor.c:9 in store
(StoreProhibited)`), its frames the problem's notes:

```
Backtrace: 0x4200d676:0x3fc9a0a0 0x42009135:0x3fc9a0c0 0x42009121:0x3fc9a0e0
0x4200d676: store at /home/me/crash/main/motor.c:8
 (inlined by) pid_step at /home/me/crash/main/motor.c:14
0x42009135: motor_run at /home/me/crash/main/motor.c:21
0x42009121: app_main at /home/me/crash/main/crash_main.c:10
```

The lines are written into the terminal after the dump's, as `idf.py
monitor` writes its own, so the transcript and a saved log keep them;
Cmd+click on one opens its place. The dumps read:

- **ESP-IDF** (and Arduino-ESP32, which is ESP-IDF underneath): `Guru
  Meditation Error: Core  0 panic'ed (...)`, every PC of its `Backtrace:`
  on Xtensa (ESP32, -S2, -S3), the register dump's `MEPC` and `RA` on
  RISC-V (-C3, -C6, -H2, -P4), and `abort() was called at PC 0x...`. A
  backtrace with no crash (the task watchdog's, `esp_backtrace_print`'s)
  is decoded too, and is no problem.
- **Zephyr**'s fatal errors, on Arm (`***** BUS FAULT *****`, the
  `Faulting instruction address (r15/pc)` and `r14/lr`) and on RISC-V
  (`mcause: 7, Store/AMO access fault`, `mepc`, `ra` and the `call trace`).
- **Your own format**: `crash` in a run configuration, a Lua pattern
  (as `blit.build.matcher` takes them) or a list of them. A line one of
  them takes is a dump's, and the hexadecimal numbers in its first
  capture (the whole match, with no capture) are its addresses,
  innermost first; lines one after another that they take are one dump:

```json
{ "name": "fw", "program": "build/fw.elf",
  "board": { "elf": "build/fw.elf" },
  "crash": "^bt:(.*)$" }
```

The ELF is the board's `elf` of the task's run configuration (for a
task of the Build tab's, of the one the Run button runs, else the first
with a board; for a serial tab, of the configuration whose board's port
it is), else the newest `*.elf` or `*.axf` the build made in the
project (`.pio` included). blit reads it itself (ELF32 and ELF64,
DWARF 2 to 5, sections compressed with zlib; no `addr2line` is run), when
a dump first needs it, and keeps it until it changes; a unit's line
table and functions are read the first time an address in it is asked
about. In a project on another machine the ELF is read through
the connection. An address the ELF has no code at (the ROM's) is left
out; with no ELF at all, one line under the first dump says why. Where
the board says which ELF it runs (ESP-IDF's `ELF file SHA256: 2bd7d9c6b`
after a crash) and that is not the one here, a line under it says that
the places may be wrong: the project was built again and not flashed. A
frame's file is the project's own when it is under the project and not
in `build`, `managed_components`, `.pio` or `_deps`; with none of its
own, the problem is at the innermost frame with a place. The same crash
again (a board that crashes at each start) is the one problem, its count
on its row. A task whose command is `idf.py ... monitor` (or
esp-idf-monitor), which decodes its own, has no lines added, and a
program whose own decoded lines are seen after a dump has none added to
the dumps after; the problems are still added.

## Core dumps from a board

Firmware can save its own memory and registers when it crashes. blit opens
such a dump in the debugger at the fault: the source line, the call
stack of every thread, the variables and memory, with the [fault
report](#debugging-the-board) saying what happened.

- **From a terminal.** When a task, a run or a serial tab prints a dump,
  blit keeps it and says `The board crashed and wrote a core dump, kept`,
  with **Debug the core**. The newest 20 of a project are kept in blit's own
  state, not in the project.
- **From a file.** *Debug a core file…* (`\ d k`) takes a saved log with
  the dump somewhere in it, or the dump's bytes.

The dumps read are **Zephyr's** (`CONFIG_DEBUG_COREDUMP=y`), as its
logging backend prints them (`#CD:BEGIN#` to `#CD:END#`) and as bytes, on
Cortex-M, 32 and 64-bit RISC-V, 64-bit Arm, x86 and Xtensa. With
`CONFIG_DEBUG_COREDUMP_MEMORY_DUMP_THREADS` or
`CONFIG_DEBUG_COREDUMP_MEMORY_DUMP_LINKER_RAM` the other threads are listed
too, by name. **ESP-IDF's** are read too, as a log has them (base64 between
`CORE DUMP START` and `CORE DUMP END`) and as bytes.

The ELF is found for you: the board's, else the newest in the project
that the dump can be of. One for another processor, or with no code where
the board stopped, is passed over, and when none fits blit says why and
asks. A dump of Zephyr's does not say which build it came from, so an ELF rebuilt
since may still be taken: check that the source line makes sense. One of
ESP-IDF's does say, and another build's ELF is not taken.

Nothing runs in a dump: stepping and calling functions are not there. What the
dump left out (a minimal one has little besides the stack) reads as not
available, but code and constants come from the ELF. The debugger is
gdb, for the processor as [Debugging the board](#debugging-the-board) finds
it; blit serves the dump to it (`blit --dump-server DUMP ELF`, which
any gdb can use: `target remote | blit --dump-server crash.log
zephyr.elf`). A project on another machine has its dump and ELF copied here
for the session.

## Crash dumps kept in flash

A firmware can write the dump of its crash into a partition of its own
flash, where it stays until the next one. **Read the crash dump from the
board** (`\ h H c`) reads it and opens it in the debugger where the
firmware crashed, with every task's stack, its registers and the memory
the dump holds; the fault report says why, in words. Nothing can be run
on: it is the moment of the crash. The dumps read:

- **ESP-IDF's** (`CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH`; ESP-IDF v4 to
  v6), of the Xtensa chips (ESP32, -S2, -S3) and the RISC-V ones (-C2,
  -C3, -C5, -C6, -C61, -H2, -P4, -S31), in either of its forms: an ELF
  core, or each task's stack (`CONFIG_ESP_COREDUMP_DATA_FORMAT_BIN`).
- **Zephyr's** (`CONFIG_DEBUG_COREDUMP_BACKEND_FLASH_PARTITION`), of the
  processors in "Core dumps from a board" above.

Where it is comes from the project: the partition of ESP-IDF's table
whose subtype is `coredump`, the devicetree's partition labelled
`coredump-partition`, or a part of `run.json`'s board with "coredump" in
its name ("What the flash will hold"). With none, blit asks for an
address and a size. An ESP32's flash is read by `esptool` on its serial
port, which resets the chip; any other chip's by the board's flash tool
(probe-rs, OpenOCD, pyOCD, STM32CubeProgrammer or J-Link) as memory,
through the probe, while the program runs on. An RP2040's or RP2350's with
no probe is saved by picotool, which restarts its program. No more is read
than the dump is long. A partition in a flash beside the chip that the processor
does not see as memory cannot be read so, and blit says it.

The dump is opened with the ELF of the project that made it. ESP-IDF's
dump holds the start of its ELF's SHA-256, so a dump of another build is
refused, as is one of another architecture, with the reason. So are a
dump whose checksum is wrong, and flash that is encrypted. It needs a gdb
for the chip (Espressif's `xtensa-esp32-elf-gdb` for an ESP32), as
debugging the board does; blit names the one that is missing. Each dump
read is kept, the newest 20, in the project's state folder (in
`.blit/dumps` for a project on another machine), and **Debug a core
file…** opens one again.

blit says when a connected board holds a dump that you have not read
yet, with a button that reads it:

- In a serial monitor or a task's output, ESP-IDF's firmware says it
  itself, as it crashes and each time it starts (`Found core dump 9396
  bytes in flash`). It says no more of the dump than its size: one of the
  size of a dump you have read is said only once, as that.
- Any other chip's flash is looked at when the project opens, when
  blit's window comes to the front and when a debugging session ends:
  256 bytes, through the probe, with the program running on. That is
  done once each time the probe is plugged in, only for a folder you
  trust, and never while something else uses the probe.
  `blit.opt.flash.dump_look = false` turns it off. An ESP32 is not looked
  at this way, as it would be reset.

## The serial monitor

A serial port is a terminal tab whose program is the device: what the
board sends is drawn as a terminal draws it (ANSI colours, Cmd+click on a
`file:line`, Cmd+F, Shift+Page Up into the history, "Open the terminal's
lines as text"), and what you type goes to the board. It opens in the
terminals' split along the bottom, with the keyboard on it. blit opens
the port itself, through termios, on both systems; no monitor program is
run.

![the serial monitor: a board printing readings, and the numbers plotted as they come](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/serial.png)

- **"Open a serial port…"** lists the ports of the USB devices plugged
  in, named as the probe picker names them, with their serial numbers
  (`cu.usbmodem1101  Pico SDK USB serial (RP2040) (Pico)
  A58565170D696C53`). On Linux each row ends with its
  `/dev/serial/by-id` name, which the tab opens it by. A port already
  open in a tab says `(open)`, and Enter on it shows that tab. A path
  typed (`/dev/ttyAMA0`) opens that port. On a project on another machine
  that machine's ports come first, each ending `on box` (listed by blit's
  agent there), then this machine's; a path typed is on the project's
  machine, and `ssh://box/dev/ttyUSB1` names a port there from anywhere.
- **"Open the board's serial monitor"** opens the port of the board of
  the run configuration the Run button runs (`serial.port`, else the
  port of the device with the probe's serial number), at `blit.opt.serial.baud`,
  in one step; a second time, it shows the tab it opened. A board that
  says no port and no probe (a Pico SDK project's own, with no run
  configuration) is on the one port plugged in that a board of its chip
  could be on, as Monitor finds it. On a project on
  another machine the board's port is that machine's.

The tab is named for its port and speed (`cu.usbmodem1101 115200`;
`ttyACM0 230400 8E1` when the framing is not 8N1; `ttyACM0 on box
115200` for a port on another machine), and says `(opening)`,
`(gone)` or `(released)` while the port is not open. A line from the
board ending in LF alone starts a new line, as CR LF does; CR alone goes
back along the line (a count written over itself). The port is opened
for blit alone: another program that opens it (esptool, a second
monitor) is refused, and a port another program has is said on the tab
(`[ttyACM0 is in use by another program, trying again]`) and tried again
until it is free. A port the user may not open says which group owns it
(`it belongs to the uucp group, and eren is not in it`).

### Resets and flashing

When the board leaves USB (a reset, a flash, a
cable pulled) the tab stays, says `[gone at 14:02:03.120 (hung up);
waiting for A58565170D696C53]`, and waits for a device with the same
serial number (and the same interface) to come back, at whatever path it
comes back at, then opens it again; that line becomes `[gone from
14:02:03.120 to 14:02:05.880, 2.76 s (hung up)]`. "Flash the board" lets
go of the board's port (by its probe's serial number, or its port) before
the flash tool starts, so the tool can open it, and opens it again when
the tool has ended (`[released for flashing from ... to ..., 6.31 s]`), as
everything that needs the port does ([Devices](#one-owner-at-a-time)).

### On another machine

A port on the machine of an ssh project (the lab
box the board is plugged into) is as one here: blit's agent there runs as
the port's pump (`blit-agent --serial PORT SPEED`, see "Working on
another machine"), which opens the port there, waits there for the same
serial number after a hang-up, lets go of it for a flash run there (the
board's flash runs its tool on that machine) and takes it again, and
sets DTR, RTS, the speed and breaks as they are asked for, each step of a
reset at its own time there, whatever the connection's delay. What the
board sends comes back as the pump's output, under the connection's flow
control, and what is typed goes as it is (a 0xFF byte too). When the
connection goes, the pump goes with it, so the port is free there
meanwhile; once connected again the tab opens it again, and one line
marks the gap (`[gone from ... to ..., 4.12 s (connection to box lost)]`).

**Commands** (Command search; they act on the serial tab in front, else
the one on show, else the only one open):

| Command | |
|---|---|
| Change the port's speed and framing… | the speed (74880 typed, or any other), the framing (`8N1`, `8E1`, `7E1`, ...) and flow control (none, RTS/CTS, XON/XOFF); `115200 8E1` typed sets both |
| Change what Return sends to the port… | CR (a terminal's own), LF, or CR LF, for this tab; a paste's line ends are sent the same way |
| Show or hide the serial port's times | the host's time before each line (`14:02:03.120`), taken as the line's first byte came, so turning it on shows the times of what came before too |
| Show the serial port's bytes as hex, or as text | the same bytes as hex rows (16 a row, 8 in a narrow tab, a row ending at the line's LF), with the place and the bytes as text after each |
| Log the serial port to a file… | from now on, each line with its date and time before it (`2026-11-23 14:02:03.120 tick 5`), and the gaps' lines; "Stop logging the serial port" ends it |
| Log the serial port's raw bytes to a file… (`\hiB`) | from now on, the bytes the device sends as they are, with no dates and no line for a gap: for a binary protocol, to replay or parse later. In an RTT, defmt or SWO tab they are the channel's own bytes, before they are decoded; "Stop logging the serial port" ends it too |
| Watch the serial port for a pattern… (`\hiw`) | a text or a pattern (any case, unless it has a capital). The lines that match are coloured, those already in the tab too, and each new one is said in a notice with "Show it", or by a system notification while blit is behind other windows. The tab keeps up to 6, each in its own colour, and says one at most every 5 seconds, with how many came in between; "Stop watching the serial port for a pattern" (`\hiW`) ends one |
| Plot the numbers in the tab's lines | its lines of numbers plotted in a wave tab beside it (see "Plots of its numbers" below); "Save the plot's numbers as CSV…", "Stop plotting the tab's numbers" |
| Send the lines to the serial port (`\his`) | the lines selected in the file in front, or its cursor's line (the cursor then goes to the next), each ended as Return is sent; to an RTT tab too |
| Send a file to the serial port… | the file's bytes, raw, as fast as the port takes them; what is typed meanwhile (Ctrl+C too) goes before the rest of it, and "Stop sending the file to the serial port" gives up the rest |
| Send a file to the serial port a line at a time… (`\hip`) | a text file's lines, each ended as Return is sent (LF, CR LF or CR in the file alike), for a device that takes them no faster: after each, blit waits the time you type (`20`, `20 ms`, `0.5 s`; the line's own time on the wire is not part of it), or until the device shows the text you type again (its prompt, `uart:~$` or `>>>`, or a line of its own such as `ok`; in quotes, a prompt that is a number). A prompt that has not come back after 10 s ends it, saying after which line. Typing and "Stop sending the file to the serial port" work as above |
| Turn the port's DTR on or off, Turn the port's RTS on or off | the modem lines (both on when a port opens); set again when the port comes back |
| Reset the board through DTR/RTS (ESP32) | both off, then RTS on with DTR off (EN low, IO0 high) for 0.2 s, then RTS off: esptool's hard reset, through a bridge's transistors (a CH343, a CP2102) or the ESP32-S3's USB-Serial/JTAG |
| Reset the board through DTR (Arduino) | DTR and RTS off for 0.25 s, then on: the auto-reset capacitor's edge, as avrdude makes it |
| Send a break to the serial port | a break condition |
| Show the serial port as a sequence diagram | a [diagram tab](files.md#diagram-tabs) of the lines sent to the port and those it sent back (the last 64 KB each way), drawn as a sequence diagram: a line ends at LF, CR LF or CR, or where the direction turns or the port is quiet for 50 ms, and its bytes that are not text are shown as `\x07` |

**Crash dumps** the board prints are decoded in place, as in a run's
output (see "Crash dumps decoded"): each address of an ESP-IDF panic's
backtrace (or of the board's own format, `crash` in its run
configuration) told as its function and line, in dim lines under the
dump's line, each a Cmd+click place; they are kept with what the tab
keeps, drawn again with times or hex turned off and on, and written
into its log right under the dump's line. The ELF is the board's `elf`
of the run configuration whose board's monitor the tab is ("Open the
board's serial monitor"), or, for a port chosen from the picker or
typed, of the configuration whose board's `serial.port` (or probe's
serial number) it is; else the newest ELF the build made. The crash is
a problem in the Problems tab under the tab's own heading
(`cu.usbmodem1101 115200`), apart from the runs', counted again each
time it comes again (a board that crashes at each start), counted in
the status bar and gone to with F8 (F8 is blit's in a serial tab, not
the board's); its problems stay while the tab is open, the port gone or
not, and go when it closes. The dump is read on the port's own thread,
before the tab is drawn, so reading a large ELF the first time never
holds up drawing.

### Plots of its numbers

"Plot the numbers in the tab's lines" (a
serial tab's, or an RTT channel's) plots each line of numbers the board
prints from then on, in a wave tab beside it that follows them as they
come. A line of numbers is one the Arduino IDE's serial plotter draws
(numbers apart by spaces, tabs or commas, each alone or after a label
and `:` or `=`: `21.5 40`, `temp:21.5, hum:40`) or Teleplot's
(`>temp:21.5`, `>temp:TIME:21.5`, a unit after `§` and flags after `|`
left out); other lines are left out, so a board's log and its numbers
can share the port. Each name is a row (one with no label is named for
its place: `value1`, `value2`), drawn as a plot (see "Plots" under
Waves), at the time the host had the line (Teleplot's own times are
not used). A name that first comes later adds its row. "Save the plot's
numbers as CSV…" writes every line's numbers so far (the seconds from
the first line, then a column a name), and "Stop plotting the tab's
numbers" stops (the wave tab keeps what it has). The numbers go to a VCD
in blit's cache (`numbers/`, dropped after a day), so the wave tab's
markers, zoom and cursor work on them as on any dump.

Cmd+K clears the tab and what it keeps (the board is sent nothing). The
tab keeps the last 8 MB the board sent, with when each part came, which
is what times and hex draw from; Cmd+F never sends what you type in the
box to the board. There is no default key for any of these.

### Binary frames

**Decode the port's frames…** (`\hj`) chooses a
decoder for the tab's bytes: one described in the project's
`.blit/serial.json`, or one a script gives (`blit.serial.decoder`). Each
frame found is a dim line after what brought it (`telemetry  id=3
temp=21.5 volts=3.31`, and `(CRC wrong)` when its CRC does not match);
**Show the port's frames** (`\hD`) opens them as a table (a CSV under
blit's cache: the seconds since the first, each field, the CRC), the
last 20000 kept. A decoder describes a frame's layout:

```json
{
  "decoders": {
    "telemetry": {
      "start": "AA 55",
      "fields": [
        {"name": "len", "type": "u8", "length": true},
        {"name": "id", "type": "u8"},
        {"name": "temp", "type": "i16le", "scale": 0.1},
        {"name": "volts", "type": "f32be"},
        {"name": "rest", "type": "bytes", "size": "rest"}
      ],
      "crc": {"type": "crc16-ccitt", "endian": "big"}
    }
  }
}
```

`start` is the bytes a frame starts with (hex); each field has a type,
`u8`, `i8`, `u16`, `i16`, `u32`, `i32`, `u64`, `i64`, `f32` or `f64`,
little-endian unless it ends in `be` (`le` may be written), or `bytes`
(as hex), `text` or `skip` with a `size` in bytes or `"rest"` (what is
left before the CRC); `scale` multiplies a number as shown. A field with
`"length": true` counts the bytes after it up to the CRC (`"adjust"`
added, for a count that includes itself or the CRC). `crc` is one of `crc8`
(poly 0x07), `crc8-j1850`, `crc8-maxim`, `crc8-sensirion`, `crc16-ccitt`
(0x1021, from 0xFFFF), `crc16-xmodem` (0x1021, from 0), `crc16-x25`,
`crc16-modbus`, `crc32` (IEEE), `crc32c`, `sum8`, `lrc` and `xor8`, or one of
your own (`{"width": 16, "poly": "0x1021", "init": "0x1D0F", "xorout": 0,
"reflect": false}`), over the bytes after
the start (`"start": true` in the crc object: from the start bytes), in
the frame little-endian unless `"endian": "big"`. Bytes before a start
are skipped; a frame with a wrong CRC is shown, and the search goes on
from the byte after its start; a frame longer than `most` (1024, or what
the fields take where that is more) is none.

A script's decoder is given what has come and not yet been used, and
gives back its frames and how many bytes it used (what is left comes
again with the next bytes):

```lua
blit.serial.decoder("lines of key=value", function(bytes)
  local frames, used = {}, 0
  for line, stop in bytes:gmatch("([^\n]*)\n()") do
    local f = {}
    for k, v in line:gmatch("(%w+)=(%S+)") do f[k] = v end
    frames[#frames + 1] = f
    used = stop - 1
  end
  return frames, used
end)
```

Each frame is a string (shown as it is) or a table of named values
(shown by name, in order of name).

### Macros

`.blit/serial.json`'s `macros` names bytes to send:

```json
{
  "macros": [
    {"name": "status", "send": "AT+STATUS?\r\n", "key": "F2"},
    {"name": "ping", "send": "hex: AA 55 01 00 3C", "key": "Ctrl+F3"},
    {"name": "heartbeat", "send": "\\x02HB\\x03", "every": 500}
  ]
}
```

`send` is text with `\r`, `\n`, `\t`, `\0`, `\\` and `\xNN`, or
`hex:` and hex bytes. **Send a macro to the port…** (`\hM`) lists them;
a macro's `key` (as blit writes keys: `F2`, `Ctrl+Shift+1`, `Cmd+1` on a
Mac) sends it while its serial tab is in front, before the key would go
to the port. One with `every` (milliseconds) is sent again and again from
when it is chosen until it is chosen again ("Stop sending heartbeat") or
the tab closes. Each one-off send is a dim `sent status` line in the
tab. The file is read again when it changes.

### Settings

`blit.opt.serial.baud` (115200: the speed when the board's
configuration gives none) and `blit.opt.serial.line_end` (`"cr"`, `"lf"`
or `"crlf"`: what Return sends in a new tab).

### Limits

USB serial ports are listed, other ports (a Pi's
`/dev/ttyAMA0`) are opened by typing their path, and such a port, having
no serial number, is waited for at its path after a hang-up. A port on
another machine is that of the machine the agent runs on: a port on a
third machine beyond it is not reached.

## RTT, semihosting and defmt

A board's RTT channels and its semihosting output are tabs of the same
kind as the serial monitor's: a terminal tab whose program is the
stream, in the terminals' split, its ANSI colours drawn, Cmd+click on a
`file:line`, the host's times, hex, a log to a file, patterns watched for and Cmd+K as the
serial tab's commands give them (those commands act on whichever of
these tabs is in front), and crash dumps decoded in place with the
board's ELF, their crashes in Problems under the tab's heading. Their
lines share the time cursor with the wave and trace tabs, and defmt's and
SWO's timestamps put the board's own clock on it ([One time cursor across
tabs](#one-time-cursor-across-tabs)).

![RTT: defmt logs decoded with the firmware's ELF, one record a line, each at its level](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/rtt.png)

- **An RTT channel** is a tab of its own, named from the control block
  (`RTT 0: Terminal`, `RTT 1: defmt`) where the tool reads the names, else
  by number (`RTT 0`). What you type goes down the matching down-channel
  (a shell over RTT), Return as LF ("Change what Return sends to the
  port…" changes it for the tab).
- **The board's semihosting output** (the program's `SYS_WRITE0`,
  `SYS_WRITEC`, and `SYS_WRITE` to `:tt`: newlib's rdimon `printf`) is a
  tab called `Board output`.
- **defmt.** When the ELF has a `.defmt` section, the channel named
  `defmt` goes through `defmt-print -e ELF --json` (the engine: `cargo
  install defmt-print`; its JSON is schema 1), and each log is drawn as
  a line: the target's timestamp, the level in its colour (as defmt
  colours it: trace grey, debug white, info green, warn yellow, error
  red), the message, and its place, dim, a Cmd+click place. defmt-print
  is looked for on the PATH, then where `cargo install` puts it
  (`$CARGO_HOME/bin`, else `~/.cargo/bin`). In that tab
  the keys `1` to `5` show trace and up, debug and up, info and up, warn
  and up, or errors alone; the logs hidden are kept, and come back. A
  `defmt-print` missing or ending (a defmt version it does not read) is
  said on the tab's last line.

### With a debug session

In the board object of `.blit/run.json`:

```json
"board": { ..., "rtt": true, "semihosting": true }
"board": { ..., "rtt": { "port": 19021, "channels": [0, 1], "address": "0x20000400", "defmt": true },
               "semihosting": { "port": 19020, "defmt": true } }
```

F5 (or "Attach to the running board") then tells the preset's server to
serve them, and opens the tabs before the debugger starts. Each server
a tool is told to start is on a port no one listens on, chosen as the
session starts, so that two boards at once (or another program on
J-Link's 19021) are not in each other's way; a board's `port` puts
channel *n* on `port` + *n* instead, and `semihosting.port` its
semihosting.

**An ST-LINK board** names no preset of its own and is debugged through
probe-rs; with `rtt` or `semihosting` on, it is debugged through
`openocd` instead (the ST-LINK's interface script and the chip's target script),
which serves them while gdb debugs. A `"debug": "probe-rs"` written in
the board is kept, and the session says RTT cannot run beside it.

| Preset | RTT | Semihosting |
|---|---|---|
| `openocd` | its Tcl port opened on a free port; blit sets RTT up there at the ELF's `_SEGGER_RTT` (`rtt setup`), starts it again every 0.3 s until the program has made its control block (`rtt start` looks once), lists the channels and starts a server for each (`rtt server start`), and a tab connects to each. F5 zeroes the block first, as RAM outlives a reset and the last run's output would show as this one's. An OpenOCD whose RTT has only its server (Espressif's for the ESP32 chips) is said to have none, once | `arm semihosting enable` and `arm semihosting_redirect tcp PORT all` once attached, and the tab connects there |
| `pyocd` | a config file for its gdb server (`--config`) with the control block and a server per channel in `channels` (pyOCD looks for the block itself while the board runs) | `-S`, its console on the telnet port (the gdb port + 1) |
| `jlink` | `-RTTTelnetPort` on a free port (its own 19021 is left alone); `monitor exec SetRTTAddr` at the ELF's block; a tab per channel in `channels`, a channel other than 0 chosen by J-Link's config string as the tab connects | `monitor semihosting enable` and `monitor semihosting IOClient 1`, its output on the telnet port (the gdb port + 2) |
| `qemu` | none (QEMU has no RTT) | QEMU runs beside gdb with semihosting its own, its output in a file the tab reads as it grows (QEMU sends a `SYS_WRITE` to `:tt` to its own stdout alone) |
| `probe-rs` (named in the board) | none: its gdb server has neither, and one probe-rs at a time has the probe; said as the session starts | none |

`address` gives the control block's address where the ELF has no
`_SEGGER_RTT`; `channels` the up-channels a tool that does not list them
serves (pyOCD, J-Link: `[0]` unless said); `defmt` makes channel 0 (or the
one named `defmt`) a defmt tab, or not, whatever the ELF has;
`semihosting.defmt` makes the board's output defmt's frames
(defmt-semihosting). The tabs stay when the session ends: each says it
is waiting (`RTT 0: Terminal (waiting)`, and a dim last line, `[gone at
14:02:03.120 (closed by the other end); trying 127.0.0.1:52817]`), and
takes up again, one line marking the gap, when the next session serves
it (at the ports that session chose).

### On their own

"Open the board's RTT" starts the preset's tool for RTT
alone, for a board that runs, not halted and not reset: OpenOCD with its
Tcl port and no gdb port, J-Link's GDB server with `-nohalt`, pyOCD's
gdb server with `-M attach`, or probe-rs's DAP server (its RTT and
semihosting come as events; its defmt channels are decoded by probe-rs
itself, and its down-channels take nothing). With the board's debug
session under way, it shows that session's tabs. Either way the board's first
tab takes the keyboard, as the serial monitor does: what you type next goes to
the firmware. "Stop the board's RTT
server" ends it. A debug session or a flash that needs the probe has the
server stop, and it starts again afterwards. A tool that is not installed is said, naming it and the
machine (`openocd is not installed on this Mac`).

### What a stream lost

A firmware that writes faster than its probe reads loses some of it: RTT's
ring is full and what doesn't fit is skipped, the ITM makes more than the
SWO pin carries, a logger's own buffer runs over. blit says so when it
happens, with how much and for how long (`RTT 0: Terminal lost about 2.1
KB over 240 ms: the RTT buffer (1 KB) was full`), notes it in the stream's tab
where it is missing (`[lost here: ...]`) and in the tab's title, and
lists it in the **Stream health** tab. It is said once a minute at most
for each stream; the notes and the tab have them all.

**Show the streams' health** (`\hoh`) opens that tab. For each open stream
of a board's (RTT channels, SWO, semihosting) it shows what has come and
how fast, how full its ring is and has been at most, what the firmware
does when it is full (skip, cut off, or wait, and then how long it has
waited), and each loss with the time it began. **Enter** on a loss goes to
its place in the stream's tab. **c** forgets the losses so far.

How a loss is known, and how well:

| Stream | From | How much |
|---|---|---|
| an RTT channel through OpenOCD 0.12 or newer | its ring in the control block, read beside OpenOCD while the board runs, twenty times a second and more often as it fills | about: nothing on the chip counts what was skipped, so it is worked out from how long the ring stood full and how fast the firmware had been writing. At least, where the ring fills faster than blit gets to look at it (a busy machine, a slow link) |
| SystemView's channel | the target's own overflow packets | exact |
| SWO | the ITM's overflow packets | at least: a packet says that some were lost, not how many |
| defmt | a frame cut short, passed over by `defmt-print` | at least |
| a text log | Zephyr's `--- 12 messages dropped ---` and Linux's `** 3 printk messages dropped **` | exact, as the logger says |

With pyOCD, J-Link and probe-rs the ring can't be read beside the stream,
so a plain RTT channel's skipped bytes are not known there; the tab says
so for each stream. OpenOCD reads at most 1 KB of each channel ten times a
second, about 10 KB/s: a larger ring takes longer bursts, and
`SEGGER_RTT_MODE_BLOCK_IF_FIFO_FULL` makes the firmware wait instead.
Bursts shorter than a tenth of a second or so are found, but how much
they lost is then a rough figure, and usually too low.

### Settings

`blit.opt.rtt.line_end` (`"lf"`: what Return sends down an
RTT channel in a new tab).

### On another machine

A board plugged into the machine of an ssh
project is reached as one here: its tool runs there (the session's
server, or the one "Open the board's RTT" starts, its missing program
said with that machine's name), and each tab, and OpenOCD's driver,
connects to its port there through blit's agent run as a TCP pump
(`blit-agent --connect`; a channel nothing serves yet says `[waiting
for 127.0.0.1:19021: connection refused on box, trying again]`). Its ELF
is fetched here first, on a thread of its own, for the block's address,
`defmt-print` and crash dumps; pyOCD's config is written there, in the
agent's cache. The ports are chosen free here and taken to be free there
too: a tool that finds one taken says so (`couldn't bind`), which is
said. QEMU's output, written to a file there, and probe-rs's RTT, which
comes as its DAP server's events, are not reached there: blit says so.

### Limits

checked against stand-ins shaped as each tool serves its
ports, and on QEMU's mps2-an385 (semihosting, and defmt over it through
`defmt-print`); a board on another machine against the stand-ins through
the stand-in ssh.

## SWO: ITM text, exception trace, PC sampling

A Cortex-M's SWO pin, read through OpenOCD (the `openocd` preset; an
ST-LINK board with `swo` on gets it by default):

```json
"board": { ..., "swo": { "cpu_hz": 168000000 } }
```

`cpu_hz` is the core's clock, which the TPIU divides down to the pin's
speed (`baud`, 2,000,000 unless given); `port` is where OpenOCD serves
the trace (else a free one), and `"pc_sampling": false` or
`"exceptions": false` leaves either out. Once the session's gdb has
attached (or with "Open the board's RTT", once OpenOCD has started), blit
has OpenOCD serve what comes out of the pin on that port (its TPIU
`configure -protocol uart -formatter off -output :PORT`, then `enable`),
turns the ITM's ports on, and sets the DWT to send an exception's entries
and exits and a PC sample every 16,384 cycles, with local timestamps.

An STM32H7 has a trace clock of its own. While the core runs from PLL1 it
is PLL1's R output: `cpu_hz` is then that output's speed, and the program
has to turn it on (`DIVR1EN` in `RCC_PLLCFGR`). When it is off as blit
attaches, blit says so and leaves the SWO block alone, as looking at it
hangs the chip's debug bus until a reset. A program that is started from
reset sets its PLL later, which blit does not see: the tab then stays
empty.

The **SWO** tab shows what the program writes to the ITM's stimulus
ports: port 0's characters as they are (`ITM_SendChar`, a `_write` that
calls it), another port's lines after `[N] `; it has the serial tab's
times, hex, log and crash decoding. **Show the SWO trace's exceptions and
PC samples** opens a tab of what the DWT has said since the session
began: each exception by its entries (`SysTick`, `HardFault`, `IRQ 37`)
and, where timestamps came, the ticks spent inside it; and where the PC
samples fell, by the ELF's functions, the most first (`(asleep)`: the
core in WFI or WFE). Ask again to see it brought up to date. When the
trace overflows, that is said and counted as the RTT channels' losses are
([What a stream lost](#what-a-stream-lost)).

### Limits

checked against a stand-in OpenOCD that serves ITM packets as
the ARMv7-M manual lays them out. On a real STM32H743 OpenOCD has set SWO
up, but its ST-LINK had no SWO pin, so no packet of a board's has been
read yet. J-Link's,
pyOCD's and probe-rs's SWO are not read yet (said, when `swo` is on with
their preset).

## An instruction trace from the chip

Many chips can write down which way each branch went, at full speed and
with nothing added to the program, into a buffer of their own or of the
program's: Arm's Micro Trace Buffer (MTB) and ETM, RISC-V's trace
encoder. blit sets that up, reads the buffer, and follows the program
through its code to say which lines ran.

1. Stop where the trace is to begin (F5, a breakpoint).
2. **Record an instruction trace (or end it)** (`\h;r`) sets the chip's
   trace unit going and lets the program run on.
3. The next stop ends it: a breakpoint, a fault, a pause, or the same
   command again. The buffer is read and the lines that ran are shown, up
   to the one it stopped at.

```
     101  work  work.c
     101    72  samples[i] = steps[i](4 + i);
            limit  work.c
     106    17  if (x > 20)
     108    19  if (x < -20)
     110    21  return x;
```

At the left is how many instructions ran before; a function's lines are
under its name, further in the deeper it was called. What a loop repeats
is told once, with how often. Enter goes to the line, `t` shows the
timeline and `c` the coverage, which have commands of their own too:

- **Show the instruction trace** (`\h;l`): the last one recorded.
- **Show the instruction trace's timeline** (`\h;t`): the **Trace** tab,
  each function from its call to its return with those it called under it.
  A trace has no clock, so the ruler counts instructions.
- **Show the instruction trace's coverage** (`\h;c`): the lines that ran,
  and those of the same files that did not, in the gutter as the tests'
  coverage is.

A buffer holds only the last of what ran: it goes round, and what is
recorded starts in the middle. Where that is, and where bytes are damaged
or missing, a line in red says so, with the bytes passed over, and the
trace goes on from the next point that says where the program was. `n`
goes to the next such place.

Each recording is kept as a `.itrace` file with the project's state (the
last 50): opening one shows it again, as long as its program is there. If
that has been built again since, it says so.

### Chips it knows

| Chips | Their trace unit | Where it writes |
|---|---|---|
| SAM D21, R21, L22; Kinetis L, KE, KV1, KW01; EFM32HG; others whose SVD has an `MTB` | Micro Trace Buffer | an array of the program's |
| STM32H7 | ETM (ETMv4) | its own 2 to 4 KB trace FIFO |
| ESP32-C5, C6, C61, H2, P4 | RISC-V trace encoder (E-Trace) | an array of the program's |

The array is one the program sets aside, as large as you like (an MTB's a
power of two, and aligned to its size):

```c
__attribute__((aligned(4096), used)) unsigned char blit_trace[4096];
```

If the program has none, blit says so, with the line to add. An MTB
records in the same RAM the program uses; ETM and E-Trace buffers hold
several instructions a byte.

### A chip it does not know

A project's `.blit/chip.json` says how its chip's unit is used; its
`traces` are looked at before blit's own:

```json
{ "traces": [ {
    "name": "Our core's encoder",
    "format": "etrace",
    "chips": { "softcore*": { "ENC": "0x10000000" } },
    "buffer": { "symbols": ["blit_trace"] },
    "start": ["[ENC + 4] = base", "[ENC + 8] = limit", "[ENC] = 1"],
    "stop": ["[ENC] &= ~1", "wait [ENC + 0x10] & 1", "pointer = [ENC + 0xC]", "wrapped = [ENC + 0x10] >> 1 & 1"]
} ] }
```

- `format`: `mtb`, `etm4` or `etrace`. `with` gives the format's options.
  E-Trace: the widths of its fields (`address-bits`, `privilege-bits`,
  `ecause-bits`, `time-bits`, `context-bits`, `support-bits`,
  `source-bits`, `type-bits`, `timestamp-bytes`), the address bits left
  out (`address-lsb`, and `delta-lsb` in differences), and, where 1,
  `flags-first`, `full-address` and `index` (each packet has Espressif's
  header, with a number). ETMv4: `config`, `idr0`, `idr2` and `idr8` (its
  registers), `framed` and `id` (in CoreSight's frames, under that
  number). `either` lists more such sets: the one the program's code
  agrees with is used.
- `chips`: names as the run configuration's `chip` or the SVD gives them
  (`*` is any letters), each with names for the steps. `svd` names
  peripherals instead: any chip whose SVD has them.
- `buffer`: the arrays it may be (`symbols`), or a fixed `base` and
  `size`; `power` when its size must be a power of two, `most` its
  largest size. A unit with memory of its own has `fifo` in place of it,
  the register that gives the next word.
- `start` and `stop` are run one step after the other: `[ADDRESS] = VALUE`
  writes a 32-bit register, `|=` and `&=` change its bits, `wait VALUE`
  reads until it is not 0, `NAME = VALUE` names a value. Sums are C's.
  `base`, `size`, `limit` (the address after the buffer) and `order`
  (its size's logarithm) are given; `stop` leaves `pointer`, the address
  it would write next, and `wrapped`, whether it went round.
- `"like": "RISC-V trace control interface"` starts from one blit has:
  that one follows RISC-V's own standard, for a core whose `chips` say
  where its `ENCODER` and `SINK` registers are.

### Limits

The decoders agree with Arm's own (OpenCSD) on its test recordings, with
RISC-V's reference encoder, and with what QEMU ran. Setting a unit up is
tested against a stand-in on emulated boards, and follows each chip's
manual. On a real chip, the ETM and trace FIFO of an STM32H743 have
been tried; the others have not. Data, timestamps and
cycle counts are passed over. Trace over pins (TPIU, with a trace probe)
is not read. The program must be the ELF on this machine.
