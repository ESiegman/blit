// Which commands and paths write to hardware (hwtools.hpp): the programs
// that are always a flasher or a probe, the build tools that are one only
// for some of their steps, and the devices under /dev/ and /sys/.
#include "hwtools.hpp"

#include <algorithm>
#include <cctype>

namespace blit {

namespace {

// Programs that write to a board, a chip or a probe whatever they are asked.
constexpr std::string_view kAlways[] = {
    "openocd",       "pyocd",          "probe-rs",        "cargo-flash",   "cargo-embed",      "esptool",        "esptool.py",
    "espefuse",      "espefuse.py",    "espsecure",       "espsecure.py",  "st-flash",         "st-util",        "STM32_Programmer_CLI",
    "STM32CubeProgrammer", "JLinkExe", "JLink",           "JLinkGDBServer", "JLinkGDBServerCLExe", "JLinkRTTClient", "nrfjprog",
    "nrfutil",       "picotool",       "dfu-util",        "avrdude",       "bossac",           "stm32flash",     "teensy_loader_cli",
    "openFPGALoader", "iceprog",       "ecpprog",         "djtgcfg",       "quartus_pgm",      "minipro",        "flashrom",
    "blhost",        "mspdebug",       "edbg",            "pk2cmd",        "ipecmd",           "ipecmd.sh",      "xc3sprog",
    "fujprog",       "tinyprog",       "lpc21isp",        "wchisp",        "mpremote",         "ampy",           "rshell",
    "uf2conv",       "uf2conv.py",     "imxmfgtool",      "uuu",           "sunxi-fel",        "rkdeveloptool",  "mcumgr",
    "smpmgr",        "ecpdap",         "dapper",         "cansend",        "cangen",         "canplayer",
    "uhubctl",       "ykushcmd",       "xsdb",           "hw_server",
};

// Programs that run the rest of their arguments as a command of its own.
constexpr std::string_view kRunners[] = {"env", "sudo", "doas", "nice", "ionice", "nohup", "time", "timeout", "stdbuf", "exec", "command",
                                         "builtin", "xargs", "watch", "chrt", "taskset", "caffeinate", "unbuffer"};

constexpr std::string_view kShells[] = {"sh", "bash", "zsh", "dash", "ksh", "mksh", "fish", "ash", "busybox"};

template <size_t N>
bool in(const std::string_view (&set)[N], std::string_view w) {
    return std::find(std::begin(set), std::end(set), w) != std::end(set);
}

std::string_view base_of(std::string_view p) {
    const size_t slash = p.find_last_of('/');
    if (slash != std::string_view::npos) p.remove_prefix(slash + 1);
    if (p.size() > 4 && p.ends_with(".exe")) p.remove_suffix(4);
    return p;
}

bool is_assignment(std::string_view w) {
    const size_t eq = w.find('=');
    if (eq == 0 || eq == std::string_view::npos) return false;
    for (size_t i = 0; i < eq; ++i)
        if (!(std::isalnum(static_cast<unsigned char>(w[i])) || w[i] == '_')) return false;
    return !std::isdigit(static_cast<unsigned char>(w[0]));
}

bool any_of_words(const std::vector<std::string>& a, size_t from, std::initializer_list<std::string_view> words) {
    for (size_t i = from; i < a.size(); ++i)
        for (const std::string_view w : words)
            if (a[i] == w) return true;
    return false;
}

// The steps of idf.py and west that write to the board.
bool idf_step(std::string_view w) {
    for (const std::string_view s : {"flash", "erase-flash", "erase_flash", "app-flash", "app_flash", "bootloader-flash", "bootloader_flash", "partition-table-flash",
                                     "partition_table_flash", "monitor", "dfu-flash", "encrypted-flash", "encrypted-app-flash", "openocd", "erase-otadata",
                                     "write-otadata"})
        if (w == s) return true;
    return w.starts_with("efuse-") || w.starts_with("efuse_") || w.ends_with("-flash") || w.ends_with("_flash");
}

// A make, ninja or cmake --build target that is a hardware step.
bool hw_target(std::string_view w) {
    for (const std::string_view s : {"flash", "upload", "program", "erase", "burn", "flash-all", "flash_all", "upload-all", "fuses"})
        if (w == s) return true;
    return w.starts_with("flash-") || w.starts_with("flash_") || w.starts_with("upload-") || w.starts_with("upload_");
}

std::string tool_of(const std::vector<std::string>& a, size_t at, int depth);

// Whether a runner's option takes the next word as its value.
bool takes_value(std::string_view runner, std::string_view option) {
    static constexpr struct {
        std::string_view runner, options;  // (each option with a space either side)
    } kTake[] = {
        {"env", " -u --unset -C --chdir -S --split-string "},
        {"sudo", " -u --user -g --group -C --close-from -D --chdir -h --host -p --prompt -R --chroot -r --role -t --type -T --command-timeout -U --other-user "},
        {"doas", " -u -C "},
        {"nice", " -n --adjustment "},
        {"ionice", " -c --class -n --classdata "},
        {"timeout", " -s --signal -k --kill-after "},
        {"stdbuf", " -i --input -o --output -e --error "},
        {"time", " -f --format -o --output "},
        {"exec", " -a "},
        {"xargs", " -n -I -P -L -s -d -E -a "},
        {"watch", " -n --interval "},
        {"chrt", " -T --sched-runtime -P --sched-period -D --sched-deadline "},
        {"taskset", " -c --cpu-list "},
        {"caffeinate", " -t -w "},
    };
    for (const auto& t : kTake)
        if (t.runner == runner) return t.options.find(" " + std::string(option) + " ") != std::string_view::npos;
    return false;
}

// Where the program a runner (env, sudo, timeout ...) runs is: past its own options and their values.
size_t past_runner(const std::vector<std::string>& a, size_t at) {
    const std::string_view runner = base_of(a[at]);
    size_t i = at + 1;
    while (i < a.size()) {
        const std::string& w = a[i];
        if ((runner == "env" || runner == "sudo") && is_assignment(w)) {
            ++i;
            continue;
        }
        if (!w.empty() && w[0] == '-') {
            i += takes_value(runner, w) ? 2 : 1;
            continue;
        }
        // (timeout's duration, chrt's priority, taskset's mask: one word, a number.)
        const size_t digit = w.starts_with('.') ? 1 : 0;
        if ((runner == "timeout" || runner == "chrt" || runner == "taskset") && w.size() > digit && std::isdigit(static_cast<unsigned char>(w[digit]))) ++i;
        break;
    }
    return std::min(i, a.size());
}

std::string tool_of(const std::vector<std::string>& a, size_t at, int depth) {
    if (depth > 8) return {};
    while (at < a.size() && is_assignment(a[at])) ++at;  // (VAR=value before the program)
    if (at >= a.size()) return {};
    const std::string_view prog = base_of(a[at]);
    if (prog.empty()) return {};
    if (in(kAlways, prog)) return std::string(prog);
    if (in(kRunners, prog)) return tool_of(a, past_runner(a, at), depth + 1);
    if (in(kShells, prog)) {
        for (size_t i = at + 1; i + 1 < a.size(); ++i) {
            const std::string& w = a[i];
            if (w.size() > 1 && w[0] == '-' && w[1] != '-' && w.find('c') != std::string::npos) return hardware_tool_in_shell(a[i + 1]);
        }
        return {};
    }
    // python -m esptool, uv run esptool.py, pipx run ...
    if (prog.starts_with("python") || prog == "py") {
        for (size_t i = at + 1; i < a.size(); ++i) {
            if (a[i] == "-m" && i + 1 < a.size()) {
                const std::string_view mod = a[i + 1];
                if (in(kAlways, mod) || mod == "espefuse" || mod == "espsecure" || mod == "can.player" || mod == "can.bridge") return std::string(mod);
                if (mod == "platformio") {
                    std::vector<std::string> rest(a.begin() + static_cast<std::ptrdiff_t>(i + 1), a.end());
                    rest[0] = "pio";
                    return tool_of(rest, 0, depth + 1);
                }
                return {};
            }
            if (!a[i].empty() && a[i][0] != '-') return tool_of(a, i, depth + 1);  // (a script: esptool.py, idf.py)
        }
        return {};
    }
    if ((prog == "uv" || prog == "pipx" || prog == "poetry" || prog == "pdm" || prog == "rye") && at + 2 < a.size() && a[at + 1] == "run") return tool_of(a, at + 2, depth + 1);
    if (prog == "idf.py" || prog == "idf") {
        for (size_t i = at + 1; i < a.size(); ++i)
            if (idf_step(a[i])) return "idf.py " + a[i];
        return {};
    }
    if (prog == "west") {
        for (size_t i = at + 1; i < a.size(); ++i) {
            if (a[i].empty() || a[i][0] == '-') continue;
            for (const std::string_view s : {"flash", "debug", "debugserver", "attach", "rtt", "erase"})
                if (a[i] == s) return "west " + a[i];
            // (west build's own targets: -t flash)
            for (size_t k = i + 1; a[i] == "build" && k + 1 < a.size() && a[k] != "--"; ++k)
                if ((a[k] == "-t" || a[k] == "--target") && (hw_target(a[k + 1]) || a[k + 1] == "debug" || a[k + 1] == "debugserver" || a[k + 1] == "attach")) return "west build -t " + a[k + 1];
            return {};  // (west's first word is its command)
        }
        return {};
    }
    if (prog == "pio" || prog == "platformio") {
        for (size_t i = at + 1; i < a.size(); ++i) {
            std::string_view t;
            if ((a[i] == "-t" || a[i] == "--target") && i + 1 < a.size()) t = a[i + 1];
            else if (a[i].starts_with("--target=")) t = std::string_view(a[i]).substr(9);
            else if (a[i].starts_with("-t") && a[i].size() > 2) t = std::string_view(a[i]).substr(2);
            if (t.empty()) continue;
            if (t.starts_with("upload") || t == "erase" || t == "program" || t == "fuses" || t == "bootloader" || t == "uploadfs" || t == "monitor") return "pio -t " + std::string(t);
        }
        if (at + 2 < a.size() && a[at + 1] == "device" && a[at + 2] == "monitor") return "pio device monitor";
        return {};
    }
    if (prog == "arduino-cli") {
        if (any_of_words(a, at + 1, {"upload", "burn-bootloader", "monitor"})) return "arduino-cli upload";
        if (any_of_words(a, at + 1, {"--upload", "-u"})) return "arduino-cli upload";
        return {};
    }
    if (prog == "cargo") {
        for (size_t i = at + 1; i < a.size(); ++i) {
            if (a[i].empty() || a[i][0] == '-' || a[i][0] == '+') continue;
            if (a[i] == "flash" || a[i] == "embed") return "cargo " + a[i];
            return {};
        }
        return {};
    }
    if (prog == "make" || prog == "gmake" || prog == "ninja" || prog == "mingw32-make") {
        for (size_t i = at + 1; i < a.size(); ++i) {
            const std::string& w = a[i];
            if (w == "-C" || w == "-f" || w == "-j" || w == "-l" || w == "-o" || w == "-W" || w == "-I" || w == "-k" || w == "-d" || w == "-t") {
                if (w != "-k" && w != "-d" && w != "-t") ++i;  // (its value)
                continue;
            }
            if (w.empty() || w[0] == '-' || is_assignment(w)) continue;
            if (hw_target(w)) return std::string(prog) + " " + w;
        }
        return {};
    }
    if (prog == "cmake") {
        bool build = false;
        for (size_t i = at + 1; i < a.size(); ++i) {
            if (a[i] == "--build") build = true;
            if (build && (a[i] == "--target" || a[i] == "-t") && i + 1 < a.size()) {
                for (size_t k = i + 1; k < a.size() && !a[k].starts_with("-"); ++k)
                    if (hw_target(a[k])) return "cmake --build --target " + a[k];
            }
            if (build && a[i].starts_with("--target=") && hw_target(std::string_view(a[i]).substr(9))) return "cmake --build " + a[i];
        }
        return {};
    }
    return {};
}

// A command line's words as sh would make them (quotes and backslashes
// taken off), each command apart: |, ;, &, newline, (, ), `, {, } and
// $( end one. Variables are left as they are written; `whole`: what is
// between ${ and }, $( and ) or two ` stays in its word.
std::vector<std::vector<std::string>> commands_of(std::string_view line, bool whole = false) {
    std::vector<std::vector<std::string>> out(1);
    std::string word;
    bool have = false;
    auto end_word = [&] {
        if (have) out.back().push_back(std::move(word));
        word.clear();
        have = false;
    };
    auto end_command = [&] {
        end_word();
        if (!out.back().empty()) out.emplace_back();
    };
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (whole && (c == '`' || (c == '$' && i + 1 < line.size() && (line[i + 1] == '{' || line[i + 1] == '(')))) {
            size_t end = i + 1;
            if (c == '`') {
                end = line.find('`', end);
            } else {
                const char open = line[end], close = open == '{' ? '}' : ')';
                for (int depth = 0; end < line.size(); ++end)
                    if ((depth += line[end] == open ? 1 : line[end] == close ? -1 : 0) == 0) break;
            }
            end = std::min(end, line.size() - 1);
            word.append(line.substr(i, end + 1 - i));
            have = true;
            i = end;
        } else if (c == '\'') {
            const size_t close = line.find('\'', i + 1);
            const size_t stop = close == std::string_view::npos ? line.size() : close;
            word.append(line.substr(i + 1, stop - i - 1));
            have = true;
            i = stop;
        } else if (c == '"') {
            size_t k = i + 1;
            for (; k < line.size() && line[k] != '"'; ++k) {
                if (line[k] == '\\' && k + 1 < line.size() && (line[k + 1] == '"' || line[k + 1] == '\\' || line[k + 1] == '$' || line[k + 1] == '`')) ++k;
                word += line[k];
            }
            have = true;
            i = k;
        } else if (c == '\\' && i + 1 < line.size()) {
            if (line[i + 1] != '\n') word += line[i + 1], have = true;
            ++i;
        } else if (c == ' ' || c == '\t') {
            end_word();
        } else if (c == '|' || c == ';' || c == '&' || c == '\n' || c == '(' || c == ')' || c == '`' || c == '{' || c == '}') {
            if (c == '(' && !word.empty() && word.back() == '$') word.pop_back(), have = !word.empty();
            end_command();
        } else if (c == '#' && !have) {
            const size_t nl = line.find('\n', i);
            if (nl == std::string_view::npos) break;
            i = nl - 1;
        } else {
            word += c;
            have = true;
        }
    }
    end_command();
    return out;
}

// Past a shell's own words before the program: if, then, do, !, ...
size_t past_shell_words(const std::vector<std::string>& words) {
    static constexpr std::string_view kWords[] = {"if", "then", "else", "elif", "do", "while", "until", "!", "fi", "done", "esac"};
    size_t at = 0;
    while (at < words.size() && in(kWords, words[at])) ++at;
    return at;
}

}  // namespace

std::string hardware_tool(const std::vector<std::string>& argv) { return tool_of(argv, 0, 0); }

std::string hardware_tool_in_shell(std::string_view line) {
    for (std::vector<std::string>& words : commands_of(line)) {
        const size_t at = past_shell_words(words);
        if (at >= words.size()) continue;
        if (at) words.erase(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(at));
        if (std::string t = tool_of(words, 0, 0); !t.empty()) return t;
    }
    return {};
}

std::string program_run(std::string_view line) {
    // (What a shell does itself before the program: "cd build && ./app", "ulimit -c unlimited; ./app".)
    static constexpr std::string_view kSettings[] = {"cd", "pushd", "popd", "export", "unset", "set", "ulimit", "umask", "source", "."};
    for (const std::vector<std::string>& words : commands_of(line, true)) {
        size_t at = past_shell_words(words);
        for (;;) {
            while (at < words.size() && is_assignment(words[at])) ++at;
            if (at >= words.size() || !in(kRunners, base_of(words[at]))) break;
            at = past_runner(words, at);
        }
        if (at >= words.size() || in(kSettings, words[at])) continue;
        if (in(kShells, base_of(words[at])) && at + 2 < words.size() && words[at + 1] == "-c") return program_run(words[at + 2]);
        return std::string(base_of(words[at]));
    }
    return {};
}

bool hardware_path(std::string_view path) {
    // "." and ".." taken out, as the path is written.
    std::vector<std::string_view> parts;
    const bool absolute = path.starts_with('/');
    size_t i = 0;
    while (i <= path.size()) {
        size_t slash = path.find('/', i);
        if (slash == std::string_view::npos) slash = path.size();
        const std::string_view p = path.substr(i, slash - i);
        if (p == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!p.empty() && p != ".") {
            parts.push_back(p);
        }
        i = slash + 1;
    }
    if (!absolute || parts.size() < 2) return false;
    if (parts[0] == "dev") {
        const std::string_view d = parts[1];
        for (const std::string_view safe : {"null", "zero", "full", "random", "urandom", "stdin", "stdout", "stderr", "tty", "fd", "shm", "ptmx", "pts"})
            if (d == safe) return false;
        return true;
    }
    if (parts[0] == "sys") {
        if (parts[1] == "class" && parts.size() >= 3)
            for (const std::string_view k : {"gpio", "pwm", "leds", "spidev", "i2c-dev", "i2c-adapter", "tty", "backlight", "rfkill"})
                if (parts[2] == k) return true;
        return parts[1] == "bus" || parts[1] == "devices" || parts[1] == "firmware";
    }
    return false;
}

std::string hardware_port(int port) {
    // (What listens there unless told otherwise: a new server goes in this list.)
    static constexpr struct {
        int port;
        std::string_view what;
    } kPorts[] = {
        {3333, "a debug server (OpenOCD, pyOCD)"}, {4444, "OpenOCD"},           {6666, "OpenOCD"},
        {2331, "J-Link's debug server"},           {2332, "J-Link's debug server"}, {19021, "J-Link's RTT"},
        {61234, "ST-LINK's debug server"},         {1337, "probe-rs"},           {3121, "Xilinx's hardware server"},
        {3240, "a USB device shared over the network"}, {5025, "a SCPI instrument"}, {5024, "a SCPI instrument"},
    };
    for (const auto& p : kPorts)
        if (p.port == port) return std::string(p.what);
    return {};
}

}  // namespace blit
