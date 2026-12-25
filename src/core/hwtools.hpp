#pragma once
// Which commands and paths write to hardware: flashers, programmers and
// debug probes (openocd, esptool, probe-rs, JLinkExe...), build tools
// asked for a hardware step (idf.py flash, pio run -t upload, make flash,
// west flash), and device files (/dev/ttyUSB0). Scripts may run these only
// while the user has armed hardware for scripts (App::hardware_armed):
// blit.system, os.execute, io.popen, blit.fs.write and the build tasks a
// script runs ask here first. Pure functions, tested by tests/hwtools_test.cpp.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// The hardware tool a program and its arguments run, as words for a
// message ("openocd", "idf.py flash", "make flash"); "" when it is not one.
// A shell given a command (sh -c "...", eval, su -c, ssh HOST ...) is looked
// into, as are the programs that run another (env, sudo, nice, timeout,
// flock, setsid, xargs, python -m ...). So is a program told to write a
// device ("dd of=/dev/sdb", "cp to /dev/ttyUSB0", "tee /dev/ttyACM0").
std::string hardware_tool(const std::vector<std::string>& argv);

// The same for a command line as sh runs it: each command in it (after
// |, ;, &, &&, ||, a newline, ( or `, and in $( ) and ` ` also where they
// are in double quotes) looked at in turn, and the files their output goes
// to ("cat > /dev/ttyUSB0"); the first hardware tool found, "" when none is.
std::string hardware_tool_in_shell(std::string_view line);

// The program a command line runs, by its file's name: the first command's
// that is not the shell's own setting up (cd, ulimit), behind VAR=value,
// env, sudo, nice and the like with their options ("cd build && sudo -u me
// nice -n 5 ./inventory 100" is "inventory"); "" when there is none.
std::string program_run(std::string_view line);
// The same as the line has it, its folder with it: "./build/inventory".
std::string program_run_as(std::string_view line);

// Whether writing to this path writes to hardware: a device under /dev/
// (but /dev/null, /dev/zero, /dev/std*, /dev/fd/, /dev/tty, /dev/shm/ and
// the random devices) or a GPIO or bus under /sys/. The path is taken as
// it is written, "." and ".." resolved in it.
bool hardware_path(std::string_view path);

// What listens on this TCP port by custom and writes to hardware when told
// to ("OpenOCD", "a SCPI instrument"); "" for any other port.
std::string hardware_port(int port);

}  // namespace blit
