"""ESP-IDF's and PlatformIO's projects in the Build tab (buildsdk.cpp,
appfirmware.cpp): found from their own files (a CMakeLists.txt that
includes ESP-IDF's project.cmake, as idf.py v6.1.1 tests; platformio.ini's
envs, default_envs, extends and ${...}), their SDK found in the home
folder without its export script sourced (ESP-IDF's in ~/esp and its
Python environment in ~/.espressif, the newest Python's; PlatformIO's pio
in ~/.platformio/penv/bin), what is not installed said on the rows and
when run, the commands run with the SDK's environment, a compiler's error
in idf.py's output a problem, set-target's choice of ESP-IDF's own
targets, menuconfig's tab given the keyboard, Flash through blit's own
flash (esptool from ESP-IDF's environment with build/flasher_args.json;
picotool for an RP2040, the board reset into BOOTSEL by a 1200 baud touch
first) and Monitor in a serial tab at the project's speed, on the one port
its chip's board could be on.

The SDKs are stand-ins in a home folder made here: idf.py, idf_tools.py,
ESP-IDF's Python, pio, esptool and picotool are scripts that say what
they were given. The board is tests/fake-serial.py on a pseudo-terminal,
its USB device a Pico in a stand-in sysfs (as tests/drive/serial.py has it).
"""

import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def setup(t):
    """The home folder, sealed off from the machine's own boards and tools: no
    USB device but the stand-ins (an empty sysfs until the Pico's), and the
    flash tools on the PATH stand-ins that say they were the PATH's (a real
    esptool would look for a board on every serial port)."""
    t.init(INIT)
    home = t.path("home")
    os.makedirs(home, exist_ok=True)
    os.makedirs(t.path("nousb"), exist_ok=True)
    t.env.update({"HOME": home, "LOG": t.path("log"), "BLIT_USB_ROOT": t.path("nousb"), "BLIT_USB_DEV": t.path("nousb")})
    for k in ("IDF_PATH", "IDF_TOOLS_PATH", "PLATFORMIO_CORE_DIR"):
        t.env.pop(k, None)
    t.write("bin/esptool", '#!/bin/sh\necho "the PATH\'s esptool $*" >>"$LOG"\n', 0o755)
    t.write("bin/picotool", '#!/bin/sh\necho "picotool $*" >>"$LOG"\n[ "$1" = load ] && echo "Loading into Flash:   [==============================]  100%"\nexit 0\n', 0o755)
    t.real_path = t.env["PATH"]
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]


def run(t, folder, script, lines=1, env=None, after=None):
    """blit's last line (or `lines` of them, joined by " ~ "), the folder made
    here written ~ and a run's time T; then the log of what the stand-ins
    were given, if any, after " ~ ". (after: what a run's own line is made,
    in place of the time.)"""
    log = t.path("log")
    if os.path.exists(log):
        os.remove(log)
    out = t.once("workdir:%s;frame;%s" % (folder, script), size="1400x900", env=env)
    out = [re.sub(after or r"in [0-9.]+ (?:µs|ms|s)\]", "after T]" if after else "in T]", l.replace(t.dir, "~"), count=1) for l in out]
    got = " ~ ".join(out[-lines:]) if out else ""
    if os.path.exists(log):
        with open(log) as f:
            got += " ~ " + " ~ ".join(f.read().replace(t.dir, "~").rstrip("\n").split("\n"))
    return got


def last_line(t, folder, script, env, after):
    """A run's last line alone (no log), the folder written ~ and its time T."""
    out = t.once("workdir:%s;frame;%s" % (folder, script), size="1400x900", env=env)
    return re.sub(after, after.split(" ")[0] + " T]", out[-1].replace(t.dir, "~"), count=1) if out else ""


def esp_idf(t):
    """ESP-IDF v6.1 as install.sh leaves it: ~/esp/esp-idf, its Python
    environments in ~/.espressif/python_env (an older Python's that would
    not do, and 3.14's), idf_tools.py's export putting its tools/ on the
    PATH; and the project, hello_world as ESP-IDF's examples have it, set
    to the ESP32-S3."""
    setup(t)
    idf = "home/esp/esp-idf"
    t.write(idf + "/tools/cmake/version.cmake", "set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 1)\nset(IDF_VERSION_PATCH 1)\n")
    t.write(idf + "/tools/idf_py_actions/constants.py", "SUPPORTED_TARGETS = [\n    'esp32',\n    'esp32s3',\n]\nPREVIEW_TARGETS = ['linux', 'esp32h4']\n")
    # (Its export warns, as the lab box's does of the system's clangd; with
    # TOOLS_MISSING it fails, as with a toolchain not installed.)
    t.write(
        idf + "/tools/idf_tools.py",
        """[ "$1" = export ] || exit 2
if [ -n "${TOOLS_MISSING:-}" ]; then
    echo "ERROR: tool xtensa-esp-elf has no installed versions. Please run 'install.sh' to install it." >&2
    exit 1
fi
echo "WARNING: Not using an unsupported version of tool esp-clangd found in PATH: unknown." >&2
printf 'export IDF_PYTHON_ENV_PATH="%s";export PATH="%s/tools:$PATH"\\n' "$FAKE_ENV" "$IDF_PATH"
""",
    )
    # (idf.py says what it was given, and with what; a build of a project
    # with main/broken in it fails as GCC does.)
    t.write(
        idf + "/tools/idf.py",
        """#!/bin/sh
echo "idf.py $* (IDF_PATH=$IDF_PATH, env ${IDF_PYTHON_ENV_PATH##*/})"
if [ "$1" = build ] && [ -f main/broken ]; then
    echo "$PWD/main/hello_world_main.c:12:5: error: 'x' undeclared (first use in this function)"
    echo "ninja: build stopped: subcommand failed."
    exit 2
fi
""",
        0o755,
    )
    for py in ("3.9", "3.14"):
        e = t.path("home/.espressif/python_env/idf6.1_py%s_env" % py)
        t.write(e + "/bin/python", '#!/bin/sh\nFAKE_ENV=%s exec sh "$@"\n' % e, 0o755)
    t.write("home/.espressif/python_env/idf6.1_py3.9_env/bin/python", '#!/bin/sh\necho "the older Python was taken" >&2\nexit 1\n', 0o755)
    # (esptool in ESP-IDF's environment alone: not on the PATH.)
    t.write(
        "home/.espressif/python_env/idf6.1_py3.14_env/bin/esptool",
        '#!/bin/sh\necho "esptool $*" >>"$LOG"\nexec sh "%s/replay.sh" "%s/progress/esptool5.txt"\n' % (t.here, t.here),
        0o755,
    )
    t.write("hold/a", "")  # (its sample's one wait, let go of at once)
    t.env["REPLAY_HOLD"] = t.path("hold")
    t.write(
        "hello/CMakeLists.txt",
        """# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

include( $ENV{IDF_PATH}/tools/cmake/project.cmake )
project(hello_world)
""",
    )
    t.write("hello/sdkconfig", 'CONFIG_IDF_TARGET="esp32s3"\nCONFIG_ESPTOOLPY_MONITOR_BAUD=74880\n')
    t.write("hello/main/hello_world_main.c", "void app_main(void) {}\n")
    return t.path("hello")


ROWS = "Build: idf.py build | Flash: flash · esptool, build/flasher_args.json | Monitor: serial port at 74880 baud | Menuconfig: idf.py menuconfig | Size: idf.py size | Set target: idf.py set-target … | Reconfigure: idf.py reconfigure | Clean: idf.py clean | Full clean: idf.py fullclean"


def test_esp_idf(t):
    p = esp_idf(t)
    t.check("an ESP-IDF project: its tasks, Build the Run button's; not CMake's", run(t, p, "builddump"), "ESP-IDF: >Build Flash Monitor Menuconfig Size Set target Reconfigure Clean Full clean")
    t.check("each row's command; Flash and Monitor blit's own", run(t, p, "buildpanel;builddump:rows"), ROWS)
    t.check(
        "idf.py run with ESP-IDF's environment (export.sh never sourced): IDF_PATH, its newest Python's",
        run(t, p, "buildrun:Build;buildwait;builddump:text"),
        "|idf.py build (IDF_PATH=~/home/esp/esp-idf, env idf6.1_py3.14_env)|[done in T]",
    )
    t.check("the other tasks with it too", run(t, p, "buildrun:Size;buildwait;builddump:text"), "|idf.py size (IDF_PATH=~/home/esp/esp-idf, env idf6.1_py3.14_env)|[done in T]")
    t.check(
        "ESP-IDF's environment that cannot be set up: its own words, and nothing run",
        last_line(t, p, "buildrun:Build;buildwait;builddump:text", {"TOOLS_MISSING": "1"}, r"after [0-9.]+ (?:µs|ms|s)\]"),
        "|ERROR: tool xtensa-esp-elf has no installed versions. Please run 'install.sh' to install it.|[failed with 1 after T]",
    )
    t.write("hello/main/broken", "")
    got = run(t, p, "buildrun:Build;buildwait;progressdump;scandump", lines=2)
    os.remove(t.path("hello/main/broken"))
    t.check("a compiler's error in idf.py's output is a problem", got, "problems: 1 ~ E main/hello_world_main.c:12:5 'x' undeclared (first use in this function)")
    t.check("Set target: ESP-IDF's own targets to choose from, the preview ones as such", run(t, p, "buildrun:Set target;finddump"), "pick [] 4 : >esp32 esp32s3 linux (preview) esp32h4 (preview)")
    t.check(
        "the one chosen set, a preview one with --preview",
        run(t, p, "buildrun:Set target;text:h4;key:Return;buildwait;builddump:text"),
        "|idf.py --preview set-target esp32h4 (IDF_PATH=~/home/esp/esp-idf, env idf6.1_py3.14_env)|[done in T]",
    )
    # (Its tab once its run has ended: buildwait.)
    t.check("menuconfig's tab has the keyboard", run(t, p, "buildrun:Menuconfig;buildwait;tabsdump"), "Menuconfig")


def test_flash(t):
    # Flash: built first, then esptool (ESP-IDF's own, from its environment)
    # with the files and addresses the build wrote, the chip from it; the
    # progress on Flash's row.
    p = esp_idf(t)
    t.write(
        "hello/build/flasher_args.json",
        """{ "write_flash_args" : [ "--flash_mode", "dio", "--flash_size", "2MB", "--flash_freq", "80m" ],
  "flash_files" : { "0x0" : "bootloader/bootloader.bin", "0x10000" : "hello_world.bin", "0x8000" : "partition_table/partition-table.bin" },
  "extra_esptool_args" : { "after" : "hard_reset", "before" : "default_reset", "stub" : true, "chip" : "esp32s3" } }
""",
    )
    t.write("hello/build/bootloader/bootloader.bin", "boot")
    t.write("hello/build/partition_table/partition-table.bin", "parts")
    t.write("hello/build/hello_world.bin", "app")
    t.check(
        "Flash: Build first, then esptool from ESP-IDF's environment with flasher_args.json's files",
        run(t, p, "buildpanel;buildrun:Flash;flashwait;buildwait;builddump;progressdump", lines=2),
        "ESP-IDF: Build >Flash Monitor Menuconfig Size Set target Reconfigure Clean Full clean (last: 0) (Flashed 170.5 KB in 8.8 s, verified) ~ button: ▶ Flash · Flashed 170.5 KB | row: done · Flashed 170.5 KB in 8.8 s, verified ~ esptool --chip esp32s3 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-size 2MB --flash-freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x10000 build/hello_world.bin",
    )
    # ("Flash the board" with no run configuration: the project's own board.)
    t.check(
        "Flash the board: the project's own board when no run configuration has one",
        run(t, p, "command:Flash the board;flashwait;buildwait;progressdump"),
        "button: ▶ Build | row: done · Flashed 170.5 KB in 8.8 s, verified ~ esptool --chip esp32s3 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-size 2MB --flash-freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x10000 build/hello_world.bin",
    )
    # (A run configuration's board, the port chosen for it: its port, the rest the project's.)
    t.write("hello/.blit/run.json", '{ "configurations": [ { "name": "hello", "program": "build/hello", "board": { "serial": { "port": "/dev/ttyUSB7" } } } ] }\n')
    got = run(t, p, "buildpanel;buildrun:Flash;flashwait;buildwait;progressdump")
    shutil.rmtree(t.path("hello/.blit"))
    t.check(
        "a run configuration's board: its port, the image and chip the project's",
        got,
        "button: ▶ Flash · Flashed 170.5 KB | row: done · Flashed 170.5 KB in 8.8 s, verified ~ esptool --chip esp32s3 -p /dev/ttyUSB7 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-size 2MB --flash-freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x10000 build/hello_world.bin",
    )


def test_not_installed(t):
    # What is not installed: said on each row, and when run, and nothing run.
    p = esp_idf(t)
    machine = t.machine
    envs = t.path("home/.espressif/python_env")
    os.rename(envs + "/idf6.1_py3.14_env", t.path("env-away"))
    os.rename(envs + "/idf6.1_py3.9_env", t.path("env-older"))
    t.check(
        "no Python environment for this ESP-IDF: said once, under its heading, and where install.sh is",
        run(t, p, "buildpanel;builddump:rows"),
        "! ESP-IDF's tools and Python environment are not installed on %s: ~/esp/esp-idf/install.sh sets them up | " % machine + ROWS,
    )
    os.rename(t.path("env-away"), envs + "/idf6.1_py3.14_env")
    os.rename(t.path("env-older"), envs + "/idf6.1_py3.9_env")
    os.rename(t.path("home/esp/esp-idf"), t.path("idf-away"))
    t.check("no ESP-IDF: said when run, nothing run", run(t, p, "buildrun:Build;buildwait"), "blit: ESP-IDF is not installed on %s (not in IDF_PATH, ~/esp or ~/.espressif)" % machine)
    t.check(
        "and on the row of the task that was run, the others' their commands",
        run(t, p, "buildpanel;buildrun:Size;frame;builddump:rows"),
        "! ESP-IDF is not installed on {m} (not in IDF_PATH, ~/esp or ~/.espressif) | Build: idf.py build | Flash: flash · esptool, build/flasher_args.json | Monitor: serial port at 74880 baud | Menuconfig: idf.py menuconfig | Size: ESP-IDF is not installed on {m} (not in IDF_PATH, ~/esp or ~/.espressif) | Set target: idf.py set-target … | Reconfigure: idf.py reconfigure | Clean: idf.py clean | Full clean: idf.py fullclean".format(
            m=machine
        ),
    )
    t.check("nor flashed: its build cannot be run", run(t, p, "buildpanel;buildrun:Flash;flashwait"), "blit: ESP-IDF is not installed on %s (not in IDF_PATH, ~/esp or ~/.espressif): flashing hello_world did not start" % machine)
    # (IDF_PATH, in blit's environment, is looked in first.)
    t.check("IDF_PATH where it is elsewhere", last_line(t, p, "buildrun:Build;buildwait;builddump:text", {"IDF_PATH": t.path("idf-away")}, r"in [0-9.]+ (?:µs|ms|s)\]"), "|idf.py build (IDF_PATH=~/idf-away, env idf6.1_py3.14_env)|[done in T]")
    os.rename(t.path("idf-away"), t.path("home/esp/esp-idf"))


def test_cmake_only(t):
    # A CMakeLists.txt that only mentions ESP-IDF (in a comment) is CMake's.
    setup(t)
    c = os.path.dirname(t.write("plain/CMakeLists.txt", "# include($ENV{IDF_PATH}/tools/cmake/project.cmake)\ncmake_minimum_required(VERSION 3.22)\nproject(plain)\n"))
    t.check("not ESP-IDF's: CMake's", run(t, c, "builddump"), "CMake: >Build Test Configure")


def test_kconfig(t):
    # "Configure the project (Kconfig)": idf.py confserver (a stand-in,
    # tests/fake-idf/confserver.py) run with ESP-IDF's environment; its
    # menus from build/config/kconfig_menus.json, its values from the
    # server; a change sent and what it changed shown; saved when asked.
    p = esp_idf(t)
    t.write(
        "home/esp/esp-idf/tools/idf.py",
        '#!/bin/sh\nif [ "$1" = confserver ]; then echo "confserver with $IDF_PATH" >>"$LOG"; exec python3 "%s/fake-idf/confserver.py"; fi\necho "idf.py $*"\n' % t.here,
        0o755,
    )
    open_it = "command:Configure the project (Kconfig);kconfigwait:Settings"
    t.check(
        "its menus shut, from the server's first reply; run with ESP-IDF's environment",
        run(t, p, open_it + ";kconfigdump"),
        "Kconfig of hello · as sdkconfig has it|Enter sets or opens · Tab opens · / filters · ? its help · d its default · s saves|▸ ESP System Settings|▸ [ ] Use ANSI terminal colors in log output  LOG_COLORS ~ confserver with ~/home/esp/esp-idf",
    )
    t.check(
        "a menu opened; a choice's options under it",
        run(t, p, open_it + ";key:Down;key:Down;key:Return;key:Down;key:Down;key:Tab;kconfigdump"),
        "Kconfig of hello · as sdkconfig has it|Enter sets or opens · Tab opens · / filters · ? its help · d its default · s saves|▾ ESP System Settings|    UART console baud rate: 115200  ESP_CONSOLE_UART_BAUDRATE|  ▾ Channel for console output: Default: UART0  ESP_CONSOLE_UART|      (•) Default: UART0  ESP_CONSOLE_UART_DEFAULT|      ( ) USB CDC  ESP_CONSOLE_USB_CDC|▸ [ ] Use ANSI terminal colors in log output  LOG_COLORS ~ confserver with ~/home/esp/esp-idf",
    )
    t.check(
        "a bool set: what it shows shown (LOG_TAG), its value not the default",
        run(t, p, open_it + ";key:Down;key:Down;key:Down;key:Return;kconfigwait:[x];key:Tab;kconfigdump"),
        "Kconfig of hello · changed, not saved (s saves to sdkconfig)|Enter sets or opens · Tab opens · / filters · ? its help · d its default · s saves|▸ ESP System Settings|▾ [x] Use ANSI terminal colors in log output •  LOG_COLORS|    Log tag: \"app\"  LOG_TAG|    Log address: 0x1000  LOG_ADDR ~ confserver with ~/home/esp/esp-idf",
    )
    t.check(
        "an option chosen, a number typed, saved to sdkconfig",
        run(t, p, open_it + ";key:Down;key:Down;key:Return;key:Down;key:Down;key:Tab;key:Down;key:Down;key:Return;kconfigwait:(•) USB;key:Up;key:Up;key:Up;key:Return;findwait;key:ctrl+u;text:921600;key:Return;kconfigwait:921600;key:s;kconfigwait:as sdkconfig;kconfigdump"),
        "Kconfig of hello · as sdkconfig has it|Enter sets or opens · Tab opens · / filters · ? its help · d its default · s saves|▾ ESP System Settings|    UART console baud rate: 921600 •  ESP_CONSOLE_UART_BAUDRATE|  ▾ Channel for console output: USB CDC  ESP_CONSOLE_UART|      ( ) Default: UART0 •  ESP_CONSOLE_UART_DEFAULT|      (•) USB CDC •  ESP_CONSOLE_USB_CDC|▸ [ ] Use ANSI terminal colors in log output  LOG_COLORS ~ confserver with ~/home/esp/esp-idf",
    )
    # (Its blit has ended by now, the file written as it saved; waited for
    # all the same, where the write was still to come.)
    drive.wait_for(lambda: "921600" in open(t.path("hello/sdkconfig")).read(), seconds=10)
    with open(t.path("hello/sdkconfig")) as f:
        saved = f.read()
    t.check("sdkconfig as saved: its target kept", " ".join(sorted(l for l in saved.split("\n") if l)), 'CONFIG_ESPTOOLPY_MONITOR_BAUD=74880 CONFIG_ESP_CONSOLE_UART_BAUDRATE=921600 CONFIG_ESP_CONSOLE_UART_DEFAULT=n CONFIG_ESP_CONSOLE_USB_CDC=y CONFIG_IDF_TARGET="esp32s3" CONFIG_LOG_ADDR=0x1000 CONFIG_LOG_COLORS=n CONFIG_LOG_TAG="app"')
    t.check(
        "filtered: the menus above what matches open",
        run(t, p, open_it + ";key:/;findwait;text:usb;key:Return;kconfigdump"),
        "Kconfig of hello · as sdkconfig has it|Enter sets or opens · Tab opens · / filters · ? its help · d its default · s saves · \"usb\"|▾ ESP System Settings|  ▾ Channel for console output: USB CDC  ESP_CONSOLE_UART|      (•) USB CDC •  ESP_CONSOLE_USB_CDC ~ confserver with ~/home/esp/esp-idf",
    )
    got = run(t, p, open_it + ";key:Down;key:Down;key:Return;key:Down;key:Return;findwait;key:ctrl+u;text:12;key:Return;frame;finddump")
    t.check("a number out of range: said under the line, nothing sent", (got.startswith("[12]"), "(UART console baud rate is 1200 to 4000000)" in got, got.endswith(" ~ confserver with ~/home/esp/esp-idf")), (True, True, True))
    # (A folder that is no ESP-IDF project: said.)
    t.check("not ESP-IDF's", run(t, t.path("home"), "command:Configure the project (Kconfig)"), "blit: The Kconfig view is ESP-IDF's (idf.py confserver): this folder is no ESP-IDF project")


# ---------------------------------------------------------------- PlatformIO


def platformio(t):
    """pio where PlatformIO's installer puts it, not on the PATH; the
    raspberrypi platform installed, with the Pico's manifest (its firmware
    reset by a 1200 baud touch, as Arduino's core for it needs). (A machine
    with a pio of its own on the PATH, which blit rightly takes first: the
    stand-in goes before it on the PATH instead, and the cases of
    PlatformIO's own place, and of none at all, cannot be had there.) An
    upload of PlatformIO's own waits for the test to let it end (the file
    go), as a real one takes its time."""
    setup(t)
    pio = t.path("home/.platformio")
    penv = pio + "/penv/bin"
    real = shutil.which("pio", path=t.real_path) or shutil.which("platformio", path=t.real_path)
    if real:
        print("SKIP: firmware's cases of ~/.platformio/penv/bin, and of no pio, need no pio on the PATH (%s is)" % real)
        penv = t.path("bin")
    t.write(
        penv + "/pio",
        '#!/bin/sh\necho "pio $*"\ncase " $* " in *" -t upload "*) n=0; while [ ! -e "%s" ] && [ $n -lt 1000 ]; do sleep 0.01; n=$((n + 1)); done ;; esac\n' % t.path("go"),
        0o755,
    )
    t.write("home/.platformio/platforms/raspberrypi/boards/pico.json", '{ "build": { "mcu": "rp2040" }, "upload": { "use_1200bps_touch": true, "wait_for_upload_port": true } }\n')
    os.makedirs(t.path("fw/src"), exist_ok=True)
    os.makedirs(t.path("fw/test"), exist_ok=True)
    t.write(
        "fw/platformio.ini",
        """; PlatformIO Project Configuration File
[platformio]
default_envs = pico2

[env]
monitor_speed = 115200

[common]
platform = raspberrypi

[env:pico]
extends = common
board = pico
framework = arduino

[env:pico2]
platform = ${common.platform}
board = rpipico2
upload_protocol = cmsis-dap   ; a probe: PlatformIO's own upload

[env:s3]
platform = espressif32
board = esp32-s3-devkitc-1
monitor_speed: 74880
build_flags =
    -DNAME=${this.__env__}
""",
    )
    return t.path("fw"), real


def test_platformio_sections_and_folders(t):
    # A section's header with a comment after it; a build folder elsewhere,
    # its programs found there.
    platformio(t)
    t.write("pc/platformio.ini", "[platformio] ; all of it\nbuild_dir = %s\n[env:a]\nplatform = raspberrypi\nboard = pico\n[env:b] ; nano\nplatform = espressif32\nboard = esp32-s3-devkitc-1\n" % t.path("elsewhere"))
    f = t.path("pc")
    got = run(t, f, "builddump")
    t.check("both envs", ("Build (a)" in got, "Build (b)" in got), (True, True))
    got = t.once("workdir:%s;frame;buildsettle;lua:for _, x in ipairs(blit.build.tasks()) do if x.name == 'Upload (a)' then print(x.program) end end" % f)
    t.check("the program in its build folder", [l for l in got if "firmware.elf" in l], ["blit: %s/a/firmware.elf" % t.path("elsewhere")])


def test_platformio(t):
    f, _ = platformio(t)
    t.check(
        "PlatformIO: each env's tasks, default_envs first, its Build the Run button's",
        run(t, f, "builddump"),
        "PlatformIO: >Build (pico2) Upload (pico2) Monitor (pico2) Test (pico2) Clean (pico2) Compile database (pico2) Build (pico) Upload (pico) Monitor (pico) Test (pico) Clean (pico) Compile database (pico) Build (s3) Upload (s3) Monitor (s3) Test (s3) Clean (s3) Compile database (s3)",
    )
    t.check(
        "rows: an RP2040's upload blit's picotool, others PlatformIO's; speeds through [env] and an env's own",
        run(t, f, "buildpanel;builddump:rows"),
        "Build (pico2): pio run -e pico2 | Upload (pico2): flash · pio run -e pico2 -t upload | Monitor (pico2): serial port at 115200 baud | Test (pico2): pio test -e pico2 | Clean (pico2): pio run -e pico2 -t clean | Compile database (pico2): pio run -e pico2 -t compiledb | Build (pico): pio run -e pico | Upload (pico): flash · picotool .pio/build/pico/firmware.elf | Monitor (pico): serial port at 115200 baud | Test (pico): pio test -e pico | Clean (pico): pio run -e pico -t clean | Compile database (pico): pio run -e pico -t compiledb | Build (s3): pio run -e s3 | Upload (s3): flash · pio run -e s3 -t upload | Monitor (s3): serial port at 74880 baud | Test (s3): pio test -e s3 | Clean (s3): pio run -e s3 -t clean | Compile database (s3): pio run -e s3 -t compiledb",
    )
    t.check("pio run, from ~/.platformio/penv/bin (or the stand-in on the PATH)", run(t, f, "buildrun:Build (pico);buildwait;builddump:text"), "|pio run -e pico|[done in T]")


def test_arduino(t):
    """An Arduino sketch (blinky/blinky.ino): arduino-cli's tasks, its board
    from sketch.yaml (default_fqbn, default_port and the port's baud rate),
    an ESP32-S3's upload arduino-cli's own through that port and its core's
    install with Espressif's index; a Pico's profile uploaded by blit's
    picotool; a sketch naming no board offered the boards to attach; and
    arduino-cli from ~/bin when it is not on the PATH, else said missing."""
    setup(t)
    t.write("bin/arduino-cli", '#!/bin/sh\necho "arduino-cli $*"\n', 0o755)
    t.write("blinky/blinky.ino", "void setup() { pinMode(LED_BUILTIN, OUTPUT); }\nvoid loop() { digitalWrite(LED_BUILTIN, millis() / 500 % 2); }\n")
    t.write("blinky/sketch.yaml", "default_fqbn: esp32:esp32:esp32s3\ndefault_port: /dev/ttyACM3\ndefault_port_config:\n  baudrate: 921600\n")
    f = t.path("blinky")
    t.check("the sketch's tasks, Build the Run button's", run(t, f, "builddump"),
            "Arduino: >Build Upload Monitor Compile database Install the core Clean")
    t.check("rows: the board's FQBN and port, its baud rate, Espressif's index for its core", run(t, f, "buildpanel;builddump:rows"),
            "Build: arduino-cli compile --build-path build --fqbn esp32:esp32:esp32s3 . | Upload: flash \u00b7 arduino-cli upload --input-dir build --fqbn esp32:esp32:esp32s3 -p /dev/ttyACM3 . | "
            "Monitor: /dev/ttyACM3 at 921600 baud | Compile database: arduino-cli compile --only-compilation-database --build-path build --fqbn esp32:esp32:esp32s3 . | "
            "Install the core: arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json && arduino-cli core install esp32:esp32 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json | Clean: rm -rf build")
    t.check("arduino-cli run", run(t, f, "buildrun:Build;buildwait;builddump:text"), "|arduino-cli compile --build-path build --fqbn esp32:esp32:esp32s3 .|[done in T]")
    # An upload through a port the sketch names: once it has ended, blit
    # looks for a @variant in the files its command names, and the port is
    # none (a named pipe here, which nothing ever writes to: read, it would
    # wait for ever, as an ESP32-S3's port did).
    os.mkfifo(t.path("port"))
    t.write("blinky/sketch.yaml", "default_fqbn: esp32:esp32:esp32s3\ndefault_port: %s\n" % t.path("port"))
    t.check("uploaded through a port that says nothing", run(t, f, "buildrun:Upload;buildwait;builddump:text"),
            "|arduino-cli upload --input-dir build --fqbn esp32:esp32:esp32s3 -p %s .|[done in T]" % t.path("port").replace(t.dir, "~"))
    # A sketch that names no port: the one of the board chosen in blit.
    t.write("blinky/sketch.yaml", "default_fqbn: esp32:esp32:esp32s3\n")
    t.write("blinky/.blit/run.json", '{"configurations": [{"name": "blinky", "program": "build/blinky.ino.elf", "board": {"serial": {"port": "/dev/ttyFAKE7"}}}]}\n')
    t.check("uploaded through the chosen board's port", run(t, f, "buildrun:Upload;buildwait;builddump:text"),
            "|arduino-cli upload --input-dir build --fqbn esp32:esp32:esp32s3 . -p /dev/ttyFAKE7|[done in T]")
    os.remove(t.path("blinky/.blit/run.json"))
    # Profiles: the default first, a Pico's upload blit's own picotool.
    t.write("blinky/sketch.yaml", "default_profile: pico\nprofiles:\n  s3:\n    fqbn: esp32:esp32:esp32s3\n  pico:\n    fqbn: rp2040:rp2040:rpipico\n    port: /dev/ttyACM0\n")
    got = run(t, f, "buildpanel;builddump:rows")
    t.check("profiles: the default's first, built with --profile; a Pico's upload picotool's", got.startswith(
            "Build (pico): arduino-cli compile --build-path build --profile pico . | Upload (pico): flash \u00b7 picotool build/blinky.ino.elf | Monitor (pico): /dev/ttyACM0 at 115200 baud"), True)
    # A profile's own lists are no profiles, however far in the names are; a
    # Nano 33 BLE's chip is no RP2040, though its core's other board has one.
    t.write("blinky/sketch.yaml", "profiles:\n  ble:\n    fqbn: arduino:mbed_nano:nano33ble\n    platforms:\n      - platform: arduino:mbed_nano (4.0.2)\n    libraries:\n      - ArduinoBLE (1.3.6)\n")
    got = run(t, f, "buildpanel;builddump:rows")
    t.check("one profile, uploaded by arduino-cli", got.split(" | Monitor")[0], "Build: arduino-cli compile --build-path build --profile ble . | Upload: flash \u00b7 arduino-cli upload --input-dir build --profile ble .")
    t.write("blinky/sketch.yaml", "profiles:\n    connect:\n        fqbn: arduino:mbed_nano:nanorp2040connect\n        platforms:\n            - platform: arduino:mbed_nano (4.0.2)\n")
    t.check("its RP2040 board: picotool", "Upload: flash \u00b7 picotool build/blinky.ino.elf" in run(t, f, "buildpanel;builddump:rows"), True)
    # No board: one to choose.
    os.remove(t.path("blinky/sketch.yaml"))
    t.check("no board named: Choose the board", run(t, f, "builddump"), "Arduino: >Build Upload Monitor Compile database Choose the board Clean")
    # arduino-cli in ~/bin, not on the PATH; then nowhere.
    os.makedirs(t.path("home/bin"), exist_ok=True)
    os.rename(t.path("bin/arduino-cli"), t.path("home/bin/arduino-cli"))
    real = shutil.which("arduino-cli", path=t.real_path)
    if real:
        print("SKIP: arduino-cli's cases of ~/bin and of none need no arduino-cli on the PATH (%s is)" % real)
        return
    t.check("from ~/bin", run(t, f, "buildrun:Build;buildwait;builddump:text"), "|arduino-cli compile --build-path build .|[done in T]")
    os.remove(t.path("home/bin/arduino-cli"))
    t.check("none: said on running", run(t, f, "buildrun:Build;buildwait;builddump:text", lines=2), "blit: arduino-cli is not installed on %s (not on the PATH, nor in ~/bin or ~/.local/bin) ~ no output" % t.machine)


def test_micropython(t):
    """A MicroPython board's files (main.py importing machine, lib/):
    mpremote's tasks (main.py run, the file in front run, the files copied
    with lib/, listed, the board reset) and the REPL in a serial tab; a
    folder of Python that uses no board's modules is not one."""
    setup(t)
    t.write("bin/mpremote", '#!/bin/sh\necho "mpremote $*"\n', 0o755)
    t.write("mp/main.py", "import machine\nled = machine.Pin(25, machine.Pin.OUT)\nled.toggle()\n")
    t.write("mp/sensors.py", "def read():\n    return 21.5\n")
    t.write("mp/lib/ssd1306.py", "# driver\n")
    f = t.path("mp")
    t.check("tasks, main.py's run the Run button's", [l for l in run(t, f, "builddump").split(" | ") if l.startswith("MicroPython")][0],
            "MicroPython: >Run main.py on the board Run the file on the board Copy to the board Files on the board Reset the board REPL")
    got = run(t, f, "buildpanel;builddump:rows")
    t.check("rows: the folder's .py files and lib/ copied", "Copy to the board: mpremote cp -r lib main.py sensors.py : | Files on the board: mpremote fs ls : | Reset the board: mpremote reset | REPL: serial port at 115200 baud" in got, True)
    t.check("the file in front run on the board", run(t, f, "open:%s/sensors.py;buildrun:Run the file on the board;buildwait;builddump:text" % f), "|mpremote run %s/sensors.py|[done in T]" % f.replace(t.dir, "~"))
    t.write("py/main.py", "print('hello')\n")
    t.check("plain Python: not a board's", "MicroPython" in run(t, t.path("py"), "builddump"), False)
    t.write("ml/main.py", "import machine_learning\nfrom boards import x\nimport boardgame  # import machine\n")
    t.check("modules whose names only begin so: nor these", "MicroPython" in run(t, t.path("ml"), "builddump"), False)
    t.write("tw/main.py", "import time, machine\n")
    t.check("two modules in one import", "MicroPython" in run(t, t.path("tw"), "builddump"), True)


class Board:
    """The Pico, plugged in (a stand-in, tests/fake-serial.py): its USB
    device in a stand-in sysfs (vendor and product as given), its port
    ttyACM9; started afresh by start, told things by tell."""

    def __init__(self, t, product="005e", manufacturer="Arduino", name="RaspberryPi Pico", serial="FAKE0002"):
        self.t = t
        self.dev, self.usb, self.ctl, self.heard = t.path("dev"), t.path("usb"), t.path("ctl"), t.path("heard")
        self.iface = self.usb + "/1-3:1.0"
        self.ids = (product, manufacturer, name, serial)
        self.proc = None
        t.env["BLIT_USB_ROOT"], t.env["BLIT_USB_DEV"] = self.usb, self.dev

    def start(self):
        self.stop()
        for p in (self.dev, self.usb):
            shutil.rmtree(p, ignore_errors=True)
        for p in (self.ctl, self.heard):
            if os.path.exists(p):
                os.remove(p)
        os.makedirs(self.dev)
        os.makedirs(self.iface)
        os.mkfifo(self.ctl)
        product, manufacturer, name, serial = self.ids
        for k, v in (("idVendor", "2e8a"), ("idProduct", product), ("bDeviceClass", "00"), ("manufacturer", manufacturer), ("product", name), ("serial", serial)):
            self.t.write(self.usb + "/1-3/" + k, v + "\n")
        self.t.write(self.iface + "/bInterfaceNumber", "00\n")
        self.t.write(self.iface + "/interface", "Board CDC\n")
        self.proc = subprocess.Popen([sys.executable, os.path.join(self.t.here, "fake-serial.py"), self.dev, "ttyACM9", self.heard, self.ctl, self.iface])
        drive.wait_for(lambda: os.path.lexists(self.dev + "/ttyACM9"))

    def stop(self):
        if self.proc:
            self.proc.send_signal(signal.SIGTERM)
            self.proc.wait()
            self.proc = None


def agents(t):
    """The pids of blit's agents run in the test's home (the "other machine" is this one)."""
    out = subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout
    mark = t.path("home/.cache/blit/blit-agent")
    return [int(l.split(None, 1)[0]) for l in out.splitlines() if mark in l]


def end_agents(t):
    for pid in agents(t):
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


def test_pico(t):
    # The Pico, plugged in (a stand-in), running Arduino's core: Upload builds,
    # finds its port, resets it into BOOTSEL with a 1200 baud touch, then
    # picotool loads the ELF.
    f, _ = platformio(t)
    board = Board(t)
    t.write("fw/.pio/build/pico/firmware.elf", "firmware")
    try:
        board.start()
        t.check(
            "Upload: built, the Pico's port touched at 1200 baud, then picotool",
            run(t, f, "buildpanel;buildrun:Upload (pico);flashwait;buildwait;progressdump;builddump:text"),
            "|$ echo 'Resetting into BOOTSEL: ~/dev/ttyACM9 at 1200 baud'; { stty -f ~/dev/ttyACM9 1200 || stty -F ~/dev/ttyACM9 1200; } 2>/dev/null; i=0; until ~/bin/picotool info >/dev/null 2>&1 || [ $i -ge 50 ]; do sleep 0.1; i=$((i+1)); done; ~/bin/picotool load -v -x .pio/build/pico/firmware.elf -f"
            "|Resetting into BOOTSEL: ~/dev/ttyACM9 at 1200 baud|Loading into Flash:   [==============================]  100%|[done in T] ~ picotool info ~ picotool load -v -x .pio/build/pico/firmware.elf -f",
        )
        # Its port open in a serial tab chosen from the ports: let go of for
        # the touch, and had back. (With it held, the touch did nothing on a
        # real Pico: "No accessible RP-series devices in BOOTSEL mode were
        # found.") So for a flash that names no task.
        for how in ("buildrun:Upload (pico)", "command:Flash anyway"):
            board.start()
            b = t.blit(size="1400x900")
            b("workdir:%s;frame;buildsettle;%scommand:Open a serial port\u2026;serialwait;key:Return;serialstate:open" % (f, "" if "Upload" in how else "buildrun:Upload (pico);flashwait;buildwait;"))
            t.check("%s, the port open in a serial tab: let go of, and had back" % how, b.last("%s;flashwait;buildwait;serialstate:open;serialdump" % how).split(" || ")[0].split(" kept ")[1].split(" ")[-1], "1")
            b.close()
        # Monitor: the one port an RP2040's board could be on, at the env's speed;
        # its serial tab.
        board.start()
        t.check(
            "Monitor: the Pico's port found, at the env's speed",
            run(t, f, "buildpanel;buildrun:Monitor (pico);firmwarewait;serialstate:open;serialdump"),
            "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr on rts on serial FAKE0002 kept 0 gaps 0",
        )
        # A run configuration whose board says its chip and no port or probe:
        # the port found is opened, not looked for again.
        board.start()
        t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": ".pio/build/pico/firmware.elf", "board": { "chip": "rp2040" } } ] }\n')
        t.check(
            "Monitor, a run configuration's board with only a chip: the Pico's port",
            run(t, f, "buildpanel;buildrun:Monitor (pico);firmwarewait;serialstate:open;serialdump"),
            "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr on rts on serial FAKE0002 kept 0 gaps 0",
        )
        board.start()
        t.check(
            "\"Open the board's serial monitor\", the same board: the Pico's port",
            run(t, f, "buildsettle;command:Open the board's serial monitor;firmwarewait;serialstate:open;serialdump"),
            "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr on rts on serial FAKE0002 kept 0 gaps 0",
        )
        os.remove(t.path("fw/.blit/run.json"))
        # The project on another machine (tests/fake-ssh.sh standing in for ssh,
        # the same home there): the port its board is on there, opened there by
        # blit's agent (blit-agent --serial).
        board.start()
        os.makedirs(t.path("run"), mode=0o700, exist_ok=True)
        far = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.env["HOME"], "BLIT_AGENT_RUN": t.path("run"), "BLIT_AGENT_IDLE": "4"}
        got = run(t, f, "folder:ssh://box%s;remotewait;frame;buildpanel;buildrun:Monitor (pico);firmwarewait;serialstate:open;serialdump" % f, env=far)
        end_agents(t)
        t.check("Monitor on another machine: the Pico's port there, opened there", got, "ttyACM9 on box 115200: open ttyACM9 on box 115200 8N1 return CR dtr on rts on serial FAKE0002 kept 0 gaps 0")
        # Asked for as the folder there is opened, the connection to it not yet
        # made (an ssh that is slow to answer: held, BLIT_FAKE_DOWN's "hang",
        # until the folder's look has begun, as the frame after it is opened
        # begins it, the look here before it ended first): its tasks read once
        # it is, not an empty folder's while it is being made (GitHub's
        # runner, slow, 2026-11-24: "no Monitor (pico)").
        board.start()
        down = t.write("down", "hang")
        b = t.blit(size="1400x900", env=dict(far, BLIT_FAKE_DOWN=down))
        out = list(b.started)
        for step in ("workdir:%s;frame;buildsettle;folder:ssh://box%s;frame;buildpanel" % (f, f), None, "buildrun:Monitor (pico);firmwarewait;serialstate:open;serialdump"):
            if step is None:
                os.remove(down)  # (the connection made)
                continue
            a = b._send({"script": step})
            out += a.get("log", []) + a.get("out", [])
        b.close()
        end_agents(t)
        t.check("and opened as the connection there is still being made: read once it is", out[-1] if out else "", "ttyACM9 on box 115200: open ttyACM9 on box 115200 8N1 return CR dtr on rts on serial FAKE0002 kept 0 gaps 0")
        # A Pico SDK project with no run configuration, the board running
        # Arduino's firmware still (2e8a:00c0, as a real one answered): known
        # by its port alone, it is flashed through the same touch, not "No
        # debug probe for RP2040 is plugged in".
        t.write("sdk/CMakeLists.txt", "include(pico_sdk_import.cmake)\nproject(blinky C CXX ASM)\npico_sdk_init()\nadd_executable(blinky main.c)\n")
        t.write("bin/cmake", "#!/bin/sh\nexit 0\n", 0o755)
        os.makedirs(t.path("sdk/build"), exist_ok=True)
        with open(t.path("sdk/build/blinky.elf"), "wb") as e:  # (an Arm ELF's header, one load of 4 bytes)
            e.write(struct.pack("<4s3B9x2H5I6H", b"\x7fELF", 1, 1, 1, 2, 40, 1, 0x10000000, 52, 0, 0x05000000, 52, 32, 1, 40, 0, 0) + struct.pack("<8I", 1, 84, 0x10000000, 0x10000000, 4, 4, 5, 4) + b"\0" * 4)
        uno = Board(t, product="00c0")
        uno.start()
        try:
            got = run(t, t.path("sdk"), "buildsettle;command:Flash anyway;flashwait;buildwait;progressdump")
        finally:
            uno.stop()
        t.check("an SDK project's first flash of a board that runs Arduino's: by its port", re.sub(r"\S*/sdk/", "", got.split(" ~ ", 1)[-1]), "picotool info ~ picotool load -v -x build/blinky.elf -f")
        os.remove(t.path("bin/cmake"))
        # (No such port: said.)
        board.stop()
        shutil.rmtree(board.usb)
        os.makedirs(board.usb)
        t.check("no port of its chip's: said", run(t, f, "buildpanel;buildrun:Monitor (pico);firmwarewait"), "blit: No serial port of an RP2040's is plugged in to %s" % t.machine)
    finally:
        board.stop()
        end_agents(t)


def test_esp32_upload(t):
    # An ESP32's upload is PlatformIO's own (pio's stand-in waits over it for
    # the test to let it end): the serial tab on the env's monitor_port lets
    # go of the port while it runs, and has it back after, as blit's own
    # flash does.
    platformio(t)
    board = Board(t)
    t.env["BLIT_USB_ROOT"] = t.env["BLIT_USB_DEV"] = t.path("nousb")  # (the port named, on no USB device blit sees)
    e =os.path.dirname(t.write("esp/platformio.ini", "[env:s3]\nplatform = espressif32\nboard = esp32-s3-devkitc-1\nmonitor_speed = 115200\nmonitor_port = %s/ttyACM9\n" % board.dev))
    os.makedirs(e + "/src", exist_ok=True)
    try:
        board.start()
        b = t.blit(size="1400x900")
        b("workdir:%s;frame;buildpanel;buildrun:Monitor;serialstate:open;buildrun:Upload;serialstate:released" % e)
        t.write("go", "")  # (the upload done)
        got = b.last("buildwait;serialstate:open;serialdump")
        t.check("PlatformIO's own upload: the serial tab lets go of the port while it runs, and has it back", got, "ttyACM9 115200: open ttyACM9 115200 8N1 return CR dtr on rts on kept 0 gaps 1")
    finally:
        board.stop()


def test_no_pio(t):
    # No pio anywhere: said, on its rows and when run.
    f, real = platformio(t)
    if real:
        t.skip("a pio on the PATH (%s)" % real)
    os.rename(t.path("home/.platformio/penv"), t.path("penv-away"))
    t.check("no PlatformIO: said, and where it was looked for", run(t, f, "buildrun:Build (pico);buildwait"), "blit: PlatformIO is not installed on %s (no pio on the PATH, nor in ~/.platformio/penv/bin)" % t.machine)


BITS_SVD = """<?xml version="1.0"?>
<device><name>TOY</name><peripherals>
<peripheral><name>USART1</name><baseAddress>0x40011000</baseAddress><registers>
<register><name>CR1</name><addressOffset>0xC</addressOffset><size>32</size><fields>
<field><name>DEDT</name><description>Driver enable deassertion time</description><bitOffset>16</bitOffset><bitWidth>5</bitWidth></field>
<field><name>OVER8</name><description>Oversampling mode</description><bitOffset>15</bitOffset><bitWidth>1</bitWidth></field>
<field><name>UE</name><description>USART enable</description><bitOffset>13</bitOffset><bitWidth>1</bitWidth></field>
<field><name>PS</name><description>Parity selection</description><bitOffset>9</bitOffset><bitWidth>1</bitWidth>
<enumeratedValues><enumeratedValue><name>Even</name><value>0</value></enumeratedValue><enumeratedValue><name>Odd</name><value>1</value></enumeratedValue></enumeratedValues></field>
<field><name>TE</name><description>Transmitter enable</description><bitOffset>3</bitOffset><bitWidth>1</bitWidth></field>
<field><name>RE</name><description>Receiver enable</description><bitOffset>2</bitOffset><bitWidth>1</bitWidth></field>
</fields></register></registers></peripheral></peripherals></device>
"""

BITS_SV = """typedef enum logic [1:0] { IDLE, RUN, STOP = 3 } mode_t;
typedef struct packed {
  logic [3:0] div;  // the clock's divider
  mode_t mode;
  logic en;
} cfg_t;
localparam cfg_t CFG = 7'h2D;
"""


def test_bit_fields_of_a_number(t):
    # The number written to a register split into the SVD's fields: a bit
    # flipped, a wider field given a number, a named value chosen; the
    # number written again as it was (its base, its digits, its suffix).
    # Then a SystemVerilog constant, by its packed struct's typedef.
    setup(t)
    t.write("fw/toy.svd", BITS_SVD)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "toy", "svd": "toy.svd" } } ] }\n')
    c = t.write("fw/uart.c", "void init(void) {\n    USART1->CR1 = 0x200Cu;\n}\n")
    show = "command:Show the bit fields of the number at the cursor;frame;finddump"
    out = t.once("workdir:%s;open:%s;vim:2Gfx;%s;text:UE;key:Return;frame;finddump;key:Escape;vim:2Gfx;%s;text:DEDT;key:Return;key:ctrl+U;text:0x1f;key:Return;key:Escape;vim:2Gfx;%s;text:PS;key:Return;frame;finddump;text:Odd;key:Return;key:Escape;lsptext" % (t.path("fw"), c, show, show, show), c)
    picks = [l for l in out if l.startswith("pick")]
    t.check("its fields, highest first, each one's value", picks[0] if picks else out,
            "pick [] 6 : >DEDT [20:16] = 0x0  Driver enable deassertion time OVER8 [15] = 0  Oversampling mode UE [13] = 1  USART enable PS [9] = 0 (Even)  Parity selection TE [3] = 1  Transmitter enable RE [2] = 1  Receiver enable")
    t.check("UE flipped: the list again", picks[1].split(" : ")[0] if len(picks) > 1 else out, "pick [] 6")
    t.check("PS's named values", picks[-1] if picks else out, "pick [] 2 : >Even = 0 (as it is) Odd = 1")
    t.check("written again as it was: 0x, its digits (more where needed), u", out[-1] if out else "", "void init(void) { /     USART1->CR1 = 0x1F020Cu; / } / ")
    # No board.svd: the SVD of the chip's pack, fetched before, as the debugger takes it.
    t.write("cache/docs/packs/Acme.Toy_DFP/Acme.Toy_DFP.pdsc", '<?xml version="1.0"?>\n<package><vendor>Acme</vendor><name>Toy_DFP</name><devices><family Dfamily="Toy" Dvendor="Acme:1">'
            '<device Dname="toy"><debug svd="SVD/toy.svd"/></device></family></devices></package>\n')
    t.write("cache/docs/packs/Acme.Toy_DFP/SVD/toy.svd", BITS_SVD)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "toy" } } ] }\n')
    out = t.once("workdir:%s;open:%s;vim:2Gfx;%s" % (t.path("fw"), c, show), c)
    picks = [l for l in out if l.startswith("pick")]
    t.check("the chip's pack's, with no board.svd", picks[0][:39] if picks else out, "pick [] 6 : >DEDT [20:16] = 0x0  Driver")
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "other" } } ] }\n')
    out = [l for l in t.once("workdir:%s;open:%s;vim:2Gfx;%s" % (t.path("fw"), c, show), c) if "SVD" in l]
    t.check("neither: said", out[-1:], ["blit: Bit fields: the run configuration names no SVD (board.svd), and no pack fetched has its chip's, for USART1->CR1"])
    sv = t.write("fw/top.sv", BITS_SV)
    out = t.once("open:%s;vim:7Gf';%s;text:en;key:Return;key:Escape;vim:7Gf';%s;text:mode;key:Return;frame;finddump;text:RUN;key:Return;key:Escape;lsptext" % (sv, show, show), sv)
    picks = [l for l in out if l.startswith("pick")]
    t.check("a packed struct's fields, an enum's named values", picks[0] if picks else out, "pick [] 3 : >div [6:3] = 5 mode [2:1] = 2 en [0] = 1")
    t.check("mode's values", picks[-1] if picks else out, "pick [] 3 : >IDLE = 0 RUN = 1 STOP = 3")
    t.check("7'h, two digits", (out[-1] if out else "").split(" / ")[6], "localparam cfg_t CFG = 7'h2A;")
