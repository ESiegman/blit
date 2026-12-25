// Which commands and paths write to hardware (src/core/hwtools.hpp): the
// flashers and probes always, build tools only for their hardware steps,
// commands inside a shell line, programs run by env, sudo or python -m,
// and the device files under /dev/ and /sys/.
#include <cstdio>
#include <string>
#include <vector>

#include "hwtools.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void check(const char* what, bool got, bool want) { check(what, std::string(got ? "true" : "false"), std::string(want ? "true" : "false")); }

int main() {
    // Always a hardware tool, wherever it is installed.
    check("openocd", hardware_tool({"openocd", "-f", "board.cfg"}), "openocd");
    check("a full path", hardware_tool({"/opt/homebrew/bin/openocd"}), "openocd");
    check("esptool.py", hardware_tool({"esptool.py", "--chip", "esp32", "write_flash", "0x0", "a.bin"}), "esptool.py");
    check("espefuse", hardware_tool({"espefuse", "burn_efuse", "X"}), "espefuse");
    check("STM32_Programmer_CLI", hardware_tool({"STM32_Programmer_CLI", "-c", "port=SWD", "-e", "all"}), "STM32_Programmer_CLI");
    check("JLinkExe.exe", hardware_tool({"C:/SEGGER/JLinkExe.exe"}), "JLinkExe");
    check("probe-rs", hardware_tool({"probe-rs", "download", "x.elf"}), "probe-rs");
    check("openFPGALoader", hardware_tool({"openFPGALoader", "-b", "basys3", "top.bit"}), "openFPGALoader");
    check("dfu-util", hardware_tool({"dfu-util", "-D", "x.bin"}), "dfu-util");
    check("cansend, a frame put on a bus", hardware_tool({"cansend", "can0", "123#00"}), "cansend");
    check("python-can's player", hardware_tool({"python3", "-m", "can.player", "-i", "socketcan", "x.log"}), "can.player");
    check("candump only listens", hardware_tool({"candump", "can0"}), "");
    check("uhubctl, a USB port's power", hardware_tool({"uhubctl", "-l", "1-1", "-p", "2", "-a", "off"}), "uhubctl");
    check("ykushcmd", hardware_tool({"ykushcmd", "-d", "1"}), "ykushcmd");
    // Not hardware.
    check("ls", hardware_tool({"ls", "-l"}), "");
    check("git", hardware_tool({"git", "status"}), "");
    check("empty", hardware_tool({}), "");
    check("a program named after a tool's argument", hardware_tool({"echo", "openocd"}), "");
    // Build tools, only for a hardware step.
    check("idf.py build", hardware_tool({"idf.py", "build"}), "");
    check("idf.py flash", hardware_tool({"idf.py", "-p", "/dev/ttyUSB0", "flash"}), "idf.py flash");
    check("idf.py erase-flash", hardware_tool({"idf.py", "erase-flash"}), "idf.py erase-flash");
    check("idf.py efuse-burn", hardware_tool({"idf.py", "efuse-burn", "X"}), "idf.py efuse-burn");
    check("idf.py monitor", hardware_tool({"idf.py", "monitor"}), "idf.py monitor");
    check("west build", hardware_tool({"west", "build", "-b", "nrf52dk"}), "");
    check("west flash", hardware_tool({"west", "flash"}), "west flash");
    check("west build's flash target", hardware_tool({"west", "build", "-d", "build/nrf", "-t", "flash"}), "west build -t flash");
    check("its simulator's", hardware_tool({"west", "build", "-t", "run"}), "");
    check("pio run", hardware_tool({"pio", "run"}), "");
    check("pio run -t upload", hardware_tool({"pio", "run", "-t", "upload"}), "pio -t upload");
    check("platformio --target=uploadfs", hardware_tool({"platformio", "run", "--target=uploadfs"}), "pio -t uploadfs");
    check("pio -t erase", hardware_tool({"pio", "run", "-e", "esp32", "-t", "erase"}), "pio -t erase");
    check("make", hardware_tool({"make", "-j8"}), "");
    check("make flash", hardware_tool({"make", "-C", "fw", "flash"}), "make flash");
    check("make with a folder named flash", hardware_tool({"make", "-C", "flash", "all"}), "");
    check("make -j flash", hardware_tool({"make", "-j", "flash"}), "make flash");
    check("make -j 4 flash", hardware_tool({"make", "-j", "4", "flash"}), "make flash");
    check("make -l flash", hardware_tool({"make", "-l", "flash"}), "make flash");
    check("make -l 2.5 all", hardware_tool({"make", "-l", "2.5", "all"}), "");
    check("ninja upload", hardware_tool({"ninja", "upload"}), "ninja upload");
    check("cmake --build --target flash", hardware_tool({"cmake", "--build", "build", "--target", "flash"}), "cmake --build --target flash");
    check("cmake --build", hardware_tool({"cmake", "--build", "build"}), "");
    check("cargo build", hardware_tool({"cargo", "build"}), "");
    check("cargo flash", hardware_tool({"cargo", "flash", "--chip", "nRF52840_xxAA"}), "cargo flash");
    check("arduino-cli compile", hardware_tool({"arduino-cli", "compile", "--fqbn", "x"}), "");
    check("arduino-cli upload", hardware_tool({"arduino-cli", "upload", "-p", "/dev/ttyACM0"}), "arduino-cli upload");
    // Programs that run another.
    check("env", hardware_tool({"env", "A=1", "openocd"}), "openocd");
    check("sudo -u", hardware_tool({"sudo", "-u", "me", "dfu-util", "-l"}), "dfu-util");
    check("timeout", hardware_tool({"timeout", "10", "st-flash", "write", "x.bin", "0x8000000"}), "st-flash");
    check("nice -n", hardware_tool({"nice", "-n", "5", "make", "flash"}), "make flash");
    check("python -m esptool", hardware_tool({"python3", "-m", "esptool", "chip_id"}), "esptool");
    check("python -m platformio", hardware_tool({"python3", "-m", "platformio", "run", "-t", "upload"}), "pio -t upload");
    check("python idf.py", hardware_tool({"python", "/esp/idf/tools/idf.py", "flash"}), "idf.py flash");
    check("python -c", hardware_tool({"python3", "-c", "print(1)"}), "");
    check("python -W ignore -m", hardware_tool({"python", "-W", "ignore", "-m", "esptool", "write_flash", "0", "a.bin"}), "esptool");
    check("python -X dev -m", hardware_tool({"python3", "-X", "dev", "-u", "-m", "esptool"}), "esptool");
    check("python -Wignore -um", hardware_tool({"python3", "-Wignore", "-um", "esptool"}), "esptool");
    check("python -Xdev script", hardware_tool({"python3", "-X", "dev", "esptool.py"}), "esptool.py");
    check("python -c's words", hardware_tool({"python3", "-c", "import sys", "esptool.py"}), "");
    check("uv run", hardware_tool({"uv", "run", "esptool.py", "chip_id"}), "esptool.py");
    check("sudo -p", hardware_tool({"sudo", "-p", "Password: ", "openocd"}), "openocd");
    check("sudo --user", hardware_tool({"sudo", "--user", "me", "openocd"}), "openocd");
    check("sudo -nu", hardware_tool({"sudo", "-nu", "me", "openocd"}), "openocd");
    check("time -o", hardware_tool({"time", "-o", "t.txt", "-f", "%e", "openocd"}), "openocd");
    check("time -p", hardware_tool({"time", "-p", "openocd"}), "openocd");
    check("env -S", hardware_tool({"env", "-S", "A=1 openocd -f x.cfg"}), "openocd");
    check("env -S's words after it", hardware_tool({"env", "-S", "make", "flash"}), "make flash");
    check("taskset's mask", hardware_tool({"taskset", "f", "openocd"}), "openocd");
    check("taskset -c", hardware_tool({"taskset", "-c", "0,1", "openocd"}), "openocd");
    check("chrt", hardware_tool({"chrt", "-f", "10", "openocd"}), "openocd");
    check("timeout --signal", hardware_tool({"timeout", "--signal", "INT", "$T", "openocd"}), "openocd");
    check("stdbuf", hardware_tool({"stdbuf", "-o", "L", "openocd"}), "openocd");
    check("flock", hardware_tool({"flock", "/tmp/l", "esptool.py", "write_flash", "0", "a.bin"}), "esptool.py");
    check("flock -w", hardware_tool({"flock", "-n", "-w", "5", "/tmp/l", "openocd"}), "openocd");
    check("flock -c", hardware_tool({"flock", "/tmp/l", "-c", "cd fw && make flash"}), "make flash");
    check("flock and make", hardware_tool({"flock", "/tmp/l", "make", "all"}), "");
    check("setsid", hardware_tool({"setsid", "-f", "openocd"}), "openocd");
    check("script -qc", hardware_tool({"script", "-qc", "st-flash write a.bin 0x8000000", "/dev/null"}), "st-flash");
    check("script's file first", hardware_tool({"script", "-q", "-t", "0", "/dev/null", "st-flash", "erase"}), "st-flash");
    check("script's file only", hardware_tool({"script", "openocd"}), "");
    check("su -c", hardware_tool({"su", "-c", "openocd -f x.cfg"}), "openocd");
    check("su's user, then -c", hardware_tool({"su", "-", "me", "-c", "openocd"}), "openocd");
    check("su --command=", hardware_tool({"su", "me", "--command=openocd"}), "openocd");
    check("su's user", hardware_tool({"su", "openocd"}), "");
    check("ssh", hardware_tool({"ssh", "pi", "openocd", "-f", "x.cfg"}), "openocd");
    check("ssh -p", hardware_tool({"ssh", "-tp", "2222", "-i", "key", "me@pi", "cd fw; make flash"}), "make flash");
    check("ssh and ls", hardware_tool({"ssh", "openocd", "ls"}), "");
    check("eval", hardware_tool({"eval", "openocd", "-f", "x"}), "openocd");
    check("eval in a line", hardware_tool_in_shell("eval \"make $X flash\""), "make flash");
    check("watch", hardware_tool({"watch", "-n", "5", "make flash"}), "make flash");
    check("one in another in another", hardware_tool({"sudo", "flock", "/tmp/l", "sh", "-c", "eval 'setsid openocd'"}), "openocd");
    // Programs told to write a device.
    check("dd", hardware_tool({"dd", "if=a.img", "of=/dev/sdb", "bs=4M"}), "dd of=/dev/sdb");
    check("dd reads one", hardware_tool({"dd", "if=/dev/sdb", "of=a.img"}), "");
    check("cp", hardware_tool({"cp", "fw.bin", "/dev/ttyUSB0"}), "cp to /dev/ttyUSB0");
    check("cp from one", hardware_tool({"cp", "/dev/ttyUSB0", "log.txt"}), "");
    check("cp to /dev/null", hardware_tool({"cp", "a", "/dev/null"}), "");
    check("cp's option last", hardware_tool({"sudo", "cp", "a", "/dev/sdb", "-v"}), "cp to /dev/sdb");
    check("tee", hardware_tool({"tee", "-a", "log.txt", "/dev/ttyACM0"}), "tee /dev/ttyACM0");
    check("a GPIO by tee", hardware_tool_in_shell("echo 1 | sudo tee /sys/class/gpio/export"), "tee /sys/class/gpio/export");
    check("ln -s to one", hardware_tool({"ln", "-s", "/dev/ttyUSB0"}), "");
    check("ls", hardware_tool({"ls", "/dev/ttyUSB0"}), "");
    // A shell given a command (os.execute and io.popen run so).
    check("sh -c", hardware_tool({"/bin/sh", "-c", "openocd -f x.cfg"}), "openocd");
    check("bash -lc", hardware_tool({"bash", "-lc", "cd fw && make flash"}), "make flash");
    check("sh -c harmless", hardware_tool({"/bin/sh", "-c", "echo openocd | grep o"}), "");
    check("a script file to sh", hardware_tool({"sh", "build.sh"}), "");
    // Command lines.
    check("a pipe", hardware_tool_in_shell("cat x | picotool load -"), "picotool");
    check("after ;", hardware_tool_in_shell("echo hi; avrdude -p m328p"), "avrdude");
    check("after &&", hardware_tool_in_shell("make && make upload"), "make upload");
    check("after ||", hardware_tool_in_shell("false || nrfjprog --eraseall"), "nrfjprog");
    check("a variable first", hardware_tool_in_shell("PORT=/dev/ttyUSB0 esptool.py chip_id"), "esptool.py");
    check("in $( )", hardware_tool_in_shell("echo $(openocd --version)"), "openocd");
    check("in back quotes", hardware_tool_in_shell("x=`pyocd list`"), "pyocd");
    check("$( ) in quotes", hardware_tool_in_shell("echo \"$(st-flash write fw.bin 0x8000000)\""), "st-flash");
    check("back quotes in quotes", hardware_tool_in_shell("echo \"a `openocd` b\""), "openocd");
    check("$( ) in $( )", hardware_tool_in_shell("echo \"$(echo \"$(pyocd list)\")\""), "pyocd");
    check("a ) in quotes in $( )", hardware_tool_in_shell("echo \"$(echo ')'; openocd)\""), "openocd");
    check("not run: \\$( )", hardware_tool_in_shell("echo \"\\$(openocd)\""), "");
    check("not run: in single quotes", hardware_tool_in_shell("echo '$(openocd)'"), "");
    check("words after $( )", hardware_tool_in_shell("echo $(date) openocd"), "");
    check("$( ) before the place", hardware_tool_in_shell("cp $(ls *.bin) /dev/ttyUSB0"), "cp to /dev/ttyUSB0");
    check("one left open", hardware_tool_in_shell("echo \"$(openocd"), "openocd");
    check("in ${ }", hardware_tool_in_shell("echo ${X:-$(openocd)}"), "openocd");
    std::string deep;
    for (int i = 0; i < 100'000; ++i) deep += "\"$(";
    check("very deep", hardware_tool_in_shell(deep), "");
    // Output sent to a device.
    check(">", hardware_tool_in_shell("cat fw.bin > /dev/ttyUSB0"), "cat > /dev/ttyUSB0");
    check(">>, no spaces", hardware_tool_in_shell("echo hi>>/dev/ttyUSB0"), "echo > /dev/ttyUSB0");
    check(">|", hardware_tool_in_shell("echo hi >| '/dev/ttyUSB0'"), "echo > /dev/ttyUSB0");
    check("1>", hardware_tool_in_shell("echo hi 1>/dev/ttyUSB0 2>&1"), "echo > /dev/ttyUSB0");
    check("&>", hardware_tool_in_shell("echo hi &>/dev/ttyUSB0"), "echo > /dev/ttyUSB0");
    check("exec 3<>", hardware_tool_in_shell("exec 3<>/dev/ttyUSB0"), "exec > /dev/ttyUSB0");
    check("a group's", hardware_tool_in_shell("(echo a; echo b) > /dev/ttyUSB0"), "> /dev/ttyUSB0");
    check("first in the line", hardware_tool_in_shell(">/dev/ttyUSB0 echo a"), "echo > /dev/ttyUSB0");
    check("a variable in it", hardware_tool_in_shell("echo a > /dev/${PORT}"), "echo > /dev/${PORT}");
    check("sh -c's", hardware_tool({"sh", "-c", "cat fw.bin > /dev/ttyUSB0"}), "cat > /dev/ttyUSB0");
    check("read from one", hardware_tool_in_shell("head -1 < /dev/ttyUSB0"), "");
    check("to nothing", hardware_tool_in_shell("ls >/dev/null 2>&1"), "");
    check("and what follows it", hardware_tool_in_shell("ls >/dev/null 2>&1; openocd"), "openocd");
    check("a > in quotes", hardware_tool_in_shell("echo '> /dev/ttyUSB0'"), "");
    check("to a program", hardware_tool_in_shell("ls > >(openocd)"), "openocd");
    check("a connection", hardware_tool_in_shell("exec 3<>/dev/tcp/localhost/80"), "");
    check("a connection to OpenOCD", hardware_tool_in_shell("echo reset > /dev/tcp/localhost/4444"), "echo > /dev/tcp/localhost/4444");
    check("xargs -I {}", hardware_tool_in_shell("ls | xargs -I {} cp {} /dev/ttyUSB0"), "cp to /dev/ttyUSB0");
    check("if then", hardware_tool_in_shell("if true; then flashrom -p ch341a_spi; fi"), "flashrom");
    check("quoted", hardware_tool_in_shell("'/usr/bin/openocd' -f \"a b.cfg\""), "openocd");
    check("only in quotes", hardware_tool_in_shell("echo 'openocd; esptool'"), "");
    check("a comment", hardware_tool_in_shell("ls # openocd"), "");
    check("nothing", hardware_tool_in_shell(""), "");
    check("words only", hardware_tool_in_shell("grep -r flash src"), "");
    // Device files.
    check("/dev/ttyUSB0", hardware_path("/dev/ttyUSB0"), true);
    check("/dev/cu.usbmodem1", hardware_path("/dev/cu.usbmodem1"), true);
    check("/dev/null", hardware_path("/dev/null"), false);
    check("/dev/stdout", hardware_path("/dev/stdout"), false);
    check("/dev/fd/1", hardware_path("/dev/fd/1"), false);
    check("/dev/shm/x", hardware_path("/dev/shm/x"), false);
    check("dot dot into /dev", hardware_path("/tmp/../dev/ttyACM0"), true);
    check("dot dot out of /dev", hardware_path("/dev/../tmp/x"), false);
    check("a GPIO", hardware_path("/sys/class/gpio/export"), true);
    check("a bus", hardware_path("/sys/bus/usb/drivers/x/bind"), true);
    check("/sys/kernel", hardware_path("/sys/kernel/mm/x"), false);
    check("a file", hardware_path("/home/me/dev/x"), false);
    check("relative", hardware_path("dev/ttyUSB0"), false);
    check("/dev itself", hardware_path("/dev"), false);
    // Ports of debug servers and instruments.
    check("OpenOCD's port", hardware_port(4444), "OpenOCD");
    check("a SCPI instrument's port", hardware_port(5025), "a SCPI instrument");
    check("a web server's port", hardware_port(80), "");
    check("no port", hardware_port(0), "");
    check("a tool named from the folder, behind timeout", hardware_tool({"timeout", ".5", "./openocd"}), "openocd");
    // The program a command line runs.
    check("a program", program_run("./build/inventory 100"), "inventory");
    check("behind nice and its value", program_run("nice -n 5 ./build/inventory 100"), "inventory");
    check("behind sudo", program_run("sudo ./app"), "app");
    check("sudo as someone, with a variable", program_run("sudo -u me DEBUG=1 ./app"), "app");
    check("env's -u and its value", program_run("env -u HOME ./app"), "app");
    check("timeout's signal and its time", program_run("timeout -s KILL 5s ./app"), "app");
    check("the long option", program_run("timeout --signal KILL 5 ./app"), "app");
    check("a variable whose value is a path", program_run("LD_LIBRARY_PATH=/opt/lib ./app"), "app");
    check("runners in runners", program_run("env A=1 nice taskset -c 0-3 ./app"), "app");
    check("a path with an =", program_run("./a=b/app"), "app");
    check("a path with a blank", program_run("\"./my build/app\" x"), "app");
    check("after the shell's own", program_run("cd build && ulimit -c unlimited; ./app"), "app");
    check("the first of a pipeline", program_run("./app 2>&1 | tee log"), "app");
    check("a variable's folder", program_run("${BUILD}/app"), "app");
    check("a command's answer as the folder", program_run("$(git rev-parse --show-toplevel)/build/app"), "app");
    check("in a shell", program_run("sh -c 'exec ./app 1'"), "app");
    check("a script", program_run("bash run.sh"), "bash");
    check("nothing", program_run("A=1"), "");
    check("as written, with its folder", program_run_as("cd build && sudo ./bin/app 1"), "./bin/app");
    check("a full path, as written", program_run_as("\"/opt/my tools/app\" x"), "/opt/my tools/app");
    check("on the PATH: its name", program_run_as("nice app"), "app");
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
