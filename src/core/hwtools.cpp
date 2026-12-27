// Which commands and paths write to hardware (hwtools.hpp): the programs
// that are always a flasher or a probe, the build tools that are one only
// for some of their steps, and the devices under /dev/ and /sys/.
#include "hwtools.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>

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
    "fujprog",       "tinyprog",       "icesprog",       "lpc21isp",        "wchisp",        "wlink",         "mpremote",         "ampy",           "rshell",
    "uf2conv",       "uf2conv.py",     "imxmfgtool",      "uuu",           "sunxi-fel",        "rkdeveloptool",  "mcumgr",
    "smpmgr",        "ecpdap",         "dapper",         "cansend",        "cangen",         "canplayer",
    "uhubctl",       "ykushcmd",       "xsdb",           "hw_server",
};

// Programs that run a command given in their arguments: what to pass over
// to find it.
struct Runner {
    std::string_view name;
    std::string_view values = {};       // the letters of options that take a value (-u me, -ume)
    std::string_view longs = {};        // the same for long options, " a b " (--user me; --user=me needs nothing)
    int operands = 0;                   // words before the command (timeout's time, flock's file, ssh's host)
    std::string_view line = {};         // options whose value is a command line for sh (su -c), by letter
    bool shell = false;                 // its words are joined and given to a shell (ssh, eval, watch)
};
constexpr int kAnywhere = 1 << 20;  // (as many as there are: su's options may come after the user's name)
constexpr Runner kRunners[] = {
    {.name = "env", .values = "uCPa", .longs = " unset chdir argv0 ", .line = "S"},
    {.name = "sudo", .values = "ugCDpRrtThU", .longs = " user group close-from chdir prompt chroot role type command-timeout host other-user "},
    {.name = "doas", .values = "uC"},
    {.name = "nice", .values = "n", .longs = " adjustment "},
    {.name = "ionice", .values = "cnpPu", .longs = " class classdata "},
    {.name = "nohup"},
    {.name = "time", .values = "of", .longs = " output format "},
    {.name = "timeout", .values = "sk", .longs = " signal kill-after ", .operands = 1},
    {.name = "stdbuf", .values = "ioe", .longs = " input output error "},
    {.name = "exec", .values = "a"},
    {.name = "command"},
    {.name = "builtin"},
    {.name = "xargs", .values = "nIPLsdEaJRS", .longs = " max-args max-procs max-chars delimiter arg-file "},
    {.name = "watch", .values = "nq", .longs = " interval equexit ", .shell = true},
    {.name = "chrt", .values = "TPD", .longs = " sched-runtime sched-period sched-deadline "},
    {.name = "taskset", .operands = 1},
    {.name = "caffeinate", .values = "tw"},
    {.name = "unbuffer"},
    {.name = "setsid"},
    {.name = "flock", .values = "wE", .longs = " wait timeout conflict-exit-code ", .operands = 1, .line = "c"},
    // (util-linux's: -c COMMAND; the BSDs' and macOS's: FILE COMMAND ...)
    {.name = "script", .values = "EIOBTmo", .longs = " echo log-in log-out log-io log-timing logging-format output-limit ", .operands = 1, .line = "c"},
    {.name = "su", .values = "gGswC", .longs = " group supp-group shell whitelist-environment ", .operands = kAnywhere, .line = "c"},
    {.name = "ssh", .values = "BbcDEeFIiJLlmOoPpQRSWw", .operands = 1, .shell = true},
    {.name = "sshpass", .values = "pfdP"},
    {.name = "eval", .shell = true},
    {.name = "strace", .values = "aeoOpPsSuUEbIX"},
    {.name = "chronic"},
    {.name = "busybox"},
};

const Runner* runner_of(std::string_view name) {
    const auto* const r = std::ranges::find(kRunners, name, &Runner::name);
    return r == std::end(kRunners) ? nullptr : r;
}

constexpr std::string_view kShells[] = {"sh", "bash", "zsh", "dash", "ksh", "mksh", "fish", "ash"};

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

bool is_number(std::string_view w) {
    return !w.empty() && std::isdigit(static_cast<unsigned char>(w[0])) && w.find_first_not_of("0123456789.") == std::string_view::npos;
}

constexpr int kDeepest = 32;  // (commands in commands: no one writes more)

std::string tool_of(const std::vector<std::string>& a, size_t at, int depth);
std::string tool_in_line(std::string_view line, int depth);

std::string joined(const std::vector<std::string>& a, size_t from) {
    std::string s;
    for (size_t i = from; i < a.size(); ++i) s += (s.empty() ? "" : " ") + a[i];
    return s;
}

// After a runner (env, sudo, timeout ...): its own options and words passed
// over, to the command among its words; or one given as a line for a shell.
struct Runs {
    size_t at;                                  // (a.size(): none)
    std::optional<std::string> line = {};
};
Runs past_runner(const Runner& r, const std::vector<std::string>& a, size_t at) {
    size_t i = at + 1;
    int operands = r.operands;
    bool options = true;
    for (; i < a.size(); ++i) {
        const std::string& w = a[i];
        if (!options || w.empty() || w[0] != '-') {
            if (operands > 0) {
                --operands;
                continue;
            }
            if (r.name == "chrt" && is_number(w)) continue;  // (its priority, which not every policy has)
            break;
        }
        if (w == "--") {
            options = false;
            continue;
        }
        if (w.starts_with("--")) {
            const size_t eq = w.find('=');
            const std::string name = w.substr(2, eq == std::string::npos ? eq : eq - 2);
            if (!r.line.empty() && (name == "command" || name == "session-command" || name == "split-string"))
                return {a.size(), eq == std::string::npos ? joined(a, i + 1) : w.substr(eq + 1) + " " + joined(a, i + 1)};
            if (eq == std::string::npos && r.longs.find(" " + name + " ") != std::string_view::npos) ++i;
            continue;
        }
        for (size_t k = 1; k < w.size(); ++k) {
            const bool last = k + 1 == w.size();
            if (r.line.find(w[k]) != std::string_view::npos) {
                if (!last) return {a.size(), w.substr(k + 1) + " " + joined(a, i + 1)};
                // (env -S: the words after it are the command's too. After another's -c they are a file or a user.)
                return {a.size(), r.name == "env" ? joined(a, i + 1) : i + 1 < a.size() ? a[i + 1] : std::string()};
            }
            if (r.values.find(w[k]) != std::string_view::npos) {
                if (last) ++i;
                break;
            }
            if (r.name == "script" && w[k] == 't' && last && i + 1 < a.size() && is_number(a[i + 1])) ++i;  // (macOS's: how often it is written out)
        }
    }
    if (i < a.size() && r.shell) return {a.size(), joined(a, i)};
    return {std::min(i, a.size())};
}

// python's own options passed over, to the module or the script it runs.
std::string after_python(const std::vector<std::string>& a, size_t at, int depth) {
    for (size_t i = at + 1; i < a.size(); ++i) {
        const std::string& w = a[i];
        if (w.empty()) continue;
        if (w[0] != '-') return tool_of(a, i, depth + 1);  // (a script: esptool.py, idf.py)
        if (w == "-") return {};                           // (a script from its input)
        if (w == "--check-hash-based-pycs") ++i;
        if (w.starts_with("--")) continue;
        for (size_t k = 1; k < w.size(); ++k) {
            const bool last = k + 1 == w.size();
            if (w[k] == 'c') return {};  // (Python's own code)
            if (w[k] == 'W' || w[k] == 'X') {
                if (last) ++i;
                break;
            }
            if (w[k] != 'm') continue;
            if (last && i + 1 >= a.size()) return {};
            const std::string mod = last ? a[i + 1] : w.substr(k + 1);
            if (in(kAlways, mod) || mod == "can.player" || mod == "can.bridge") return mod;
            if (mod == "platformio") {
                std::vector<std::string> rest(a.begin() + static_cast<std::ptrdiff_t>(last ? i + 1 : i), a.end());
                rest[0] = "pio";
                return tool_of(rest, 0, depth + 1);
            }
            return {};
        }
    }
    return {};
}

// A device file a program is told to write: where cp puts its copy, dd's of=, tee's files.
std::string device_written(const std::vector<std::string>& a, size_t at) {
    const std::string prog(base_of(a[at]));
    if (prog == "dd") {
        for (size_t i = at + 1; i < a.size(); ++i)
            if (a[i].starts_with("of=") && hardware_path(std::string_view(a[i]).substr(3))) return "dd " + a[i];
        return {};
    }
    const bool copies = prog == "cp" || prog == "mv" || prog == "install" || prog == "ln" || prog == "rsync";
    if (!copies && prog != "tee" && prog != "truncate" && prog != "shred" && prog != "sponge" && prog != "stty") return {};
    bool options = true;
    std::string_view last;  // (where cp puts it; a lone word is no copy's place: ln -s /dev/ttyUSB0)
    int words = 0;
    for (size_t i = at + 1; i < a.size(); ++i) {
        std::string_view w = a[i];
        const bool option = options && w.size() > 1 && w[0] == '-';
        if (option && w == "--") {
            options = false;
            continue;
        }
        if (option) {  // (cp -t FOLDER, --target-directory=FOLDER, stty -F/dev/ttyUSB0, --file=...)
            if (copies && prog != "rsync" && (w == "-t" || w == "--target-directory") && i + 1 < a.size()) w = a[++i];
            else if (const size_t slash = w.find('/'); slash != std::string_view::npos && (!copies || w.starts_with("-t") || w.starts_with("--target-directory="))) w = w.substr(slash);
            else continue;
        }
        if (copies && !option) last = w, ++words;
        else if (hardware_path(w)) return prog + (copies ? " to " : " ") + std::string(w);
    }
    return words > 1 && hardware_path(last) ? prog + " to " + std::string(last) : std::string();
}

std::string tool_of(const std::vector<std::string>& a, size_t at, int depth) {
    if (depth > kDeepest) return {};
    while (at < a.size() && is_assignment(a[at])) ++at;  // (VAR=value before the program)
    if (at >= a.size()) return {};
    const std::string_view prog = base_of(a[at]);
    if (prog.empty()) return {};
    if (in(kAlways, prog)) return std::string(prog);
    if (const Runner* const r = runner_of(prog)) {
        const Runs runs = past_runner(*r, a, at);
        return runs.line ? tool_in_line(*runs.line, depth + 1) : tool_of(a, runs.at, depth + 1);
    }
    if (std::string written = device_written(a, at); !written.empty()) return written;
    if (in(kShells, prog)) {
        for (size_t i = at + 1; i + 1 < a.size(); ++i) {
            const std::string& w = a[i];
            if (w.size() > 1 && w[0] == '-' && w[1] != '-' && w.find('c') != std::string::npos) return tool_in_line(a[i + 1], depth + 1);
        }
        return {};
    }
    // python -m esptool, uv run esptool.py, pipx run ...
    if (prog.starts_with("python") || prog == "py") return after_python(a, at, depth);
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
            if (w == "-C" || w == "-f" || w == "-o" || w == "-W" || w == "-I") {
                ++i;  // (its value)
                continue;
            }
            // (-j and -l need no number: in "make -j flash", flash is the target. A number is none.)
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

// One command of a line: its words, and the files its output is sent to.
struct Command {
    std::vector<std::string> words = {}, writes = {};
    int depth = 0;  // (the line's own; deeper: a $( )'s in it)
};

// Where the $( whose text starts at `i` is closed; the line's end when it is not.
size_t substitution_end(std::string_view s, size_t i, int depth) {
    if (depth > kDeepest) return s.size();
    int open = 1;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\\') {
            ++i;
        } else if (c == '\'') {
            i = s.find('\'', i + 1);
            if (i == std::string_view::npos) return s.size();
        } else if (c == '"') {
            for (++i; i < s.size() && s[i] != '"'; ++i) {
                if (s[i] == '\\') ++i;
                else if (s.substr(i).starts_with("$(")) i = substitution_end(s, i + 2, depth + 1);
            }
        } else if (c == '(') {
            ++open;
        } else if (c == ')' && --open == 0) {
            return i;
        }
    }
    return s.size();
}

// A command line's words as sh would make them (quotes and backslashes
// taken off), each command apart: |, ;, &, newline, (, ), { and } end one.
// What $( ) or ` ` runs is put before the command it stands in, quoted or
// not. Variables are left as they are written.
void commands_of(std::string_view line, int depth, std::vector<Command>& out) {
    if (depth > kDeepest) return;
    Command cur{.depth = depth};
    std::string word;
    bool have = false;
    int braces = 0;  // (open ones inside words: ${x}, /dev/{a,b})
    enum class To { kWords, kWrites, kNowhere } to = To::kWords;
    auto end_word = [&] {
        if (have && to == To::kWords) cur.words.push_back(std::move(word));
        if (have && to == To::kWrites) cur.writes.push_back(std::move(word));
        if (have) to = To::kWords;
        word.clear();
        have = false;
    };
    auto end_command = [&] {
        end_word();
        to = To::kWords;
        braces = 0;
        if (!cur.words.empty() || !cur.writes.empty()) out.push_back(std::move(cur));
        cur = {.depth = depth};
    };
    // The $( ) or ` ` that starts at `i`, looked into and passed over ("$()"
    // is left in the word); the index of its last character, or `i` when
    // none starts there.
    auto substitution = [&](size_t i) {
        size_t end = i;
        if (line[i] == '`') {
            std::string inner;
            for (end = i + 1; end < line.size() && line[end] != '`'; ++end) {
                if (line[end] == '\\' && end + 1 < line.size() && (line[end + 1] == '`' || line[end + 1] == '\\' || line[end + 1] == '$')) ++end;
                inner += line[end];
            }
            commands_of(inner, depth + 1, out);
        } else if (line.substr(i).starts_with("$(")) {
            end = substitution_end(line, i + 2, 0);
            commands_of(line.substr(i + 2, end - i - 2), depth + 1, out);
        } else {
            return i;
        }
        word += "$()";
        have = true;
        return end;
    };
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (const size_t after = substitution(i); after != i) {
            i = after;
        } else if (c == '\'') {
            const size_t close = line.find('\'', i + 1);
            const size_t stop = close == std::string_view::npos ? line.size() : close;
            word.append(line.substr(i + 1, stop - i - 1));
            have = true;
            i = stop;
        } else if (c == '"') {
            size_t k = i + 1;
            for (; k < line.size() && line[k] != '"'; ++k) {
                if (const size_t end = substitution(k); end != k) {
                    k = end;
                    continue;
                }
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
        } else if (c == '>' || c == '<' || (c == '&' && i + 1 < line.size() && line[i + 1] == '>')) {
            // >, >>, >|, 2>, &>, >&, <>: the next word is written. <, <<, <<<: read.
            if (c != '&' && have && word.find_first_not_of("0123456789") == std::string::npos) word.clear(), have = false;  // (which one: 2>)
            end_word();
            size_t k = c == '&' ? i + 1 : i;
            bool writes = false;
            for (; k < line.size() && (line[k] == '>' || line[k] == '<'); ++k) writes = writes || line[k] == '>';
            if (k < line.size() && (line[k] == '&' || line[k] == '|')) ++k;
            const bool process = k < line.size() && line[k] == '(';  // (<(command), >(command): a command, split off at its parenthesis)
            to = process ? To::kWords : writes ? To::kWrites : To::kNowhere;
            i = k - 1;
        } else if (c == '{' && (have || (i + 1 < line.size() && line[i + 1] == '}'))) {
            word += c;
            have = true;
            ++braces;
        } else if (c == '}' && braces > 0) {
            word += c;
            have = true;
            --braces;
        } else if (c == '|' || c == ';' || c == '&' || c == '\n' || c == '(' || c == ')' || c == '{' || c == '}') {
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
}

// A file a line sends output to that is a device. (bash's /dev/tcp/HOST/PORT
// is a connection: one to hardware when hardware listens on such a port.)
bool redirect_to_hardware(std::string_view path) {
    if (!path.starts_with("/dev/tcp/") && !path.starts_with("/dev/udp/")) return hardware_path(path);
    const std::string port(path.substr(path.rfind('/') + 1));
    return !hardware_port(std::atoi(port.c_str())).empty();
}

// Past a shell's own words before the program: if, then, do, !, ...
size_t past_shell_words(const std::vector<std::string>& words) {
    static constexpr std::string_view kWords[] = {"if", "then", "else", "elif", "do", "while", "until", "!", "fi", "done", "esac"};
    size_t at = 0;
    while (at < words.size() && in(kWords, words[at])) ++at;
    return at;
}

std::string tool_in_line(std::string_view line, int depth) {
    if (depth > kDeepest) return {};
    std::vector<Command> commands;
    commands_of(line, depth, commands);
    for (const Command& c : commands) {
        const size_t at = past_shell_words(c.words);
        if (std::string t = tool_of(c.words, at, depth); !t.empty()) return t;
        for (const std::string& f : c.writes)
            if (redirect_to_hardware(f)) return (at < c.words.size() ? std::string(base_of(c.words[at])) + " > " : "> ") + f;
    }
    return {};
}

std::string program_in_line(std::string_view line, int depth) {
    // (What a shell does itself before the program: "cd build && ./app", "ulimit -c unlimited; ./app".)
    static constexpr std::string_view kSettings[] = {"cd", "pushd", "popd", "export", "unset", "set", "ulimit", "umask", "source", "."};
    if (depth > kDeepest) return {};
    std::vector<Command> commands;
    commands_of(line, 0, commands);
    for (const Command& c : commands) {
        if (c.depth) continue;  // (what a $( ) runs, for its answer)
        const std::vector<std::string>& words = c.words;
        size_t at = past_shell_words(words);
        for (;;) {
            while (at < words.size() && is_assignment(words[at])) ++at;
            const Runner* const r = at < words.size() ? runner_of(base_of(words[at])) : nullptr;
            if (!r) break;
            const Runs runs = past_runner(*r, words, at);
            if (runs.line) return program_in_line(*runs.line, depth + 1);
            at = runs.at;
        }
        if (at >= words.size() || in(kSettings, words[at])) continue;
        if (in(kShells, base_of(words[at])) && at + 2 < words.size() && words[at + 1] == "-c") return program_in_line(words[at + 2], depth + 1);
        return words[at];
    }
    return {};
}

}  // namespace

std::string hardware_tool(const std::vector<std::string>& argv) { return tool_of(argv, 0, 0); }

std::string hardware_tool_in_shell(std::string_view line) { return tool_in_line(line, 0); }

std::string program_run_as(std::string_view line) { return program_in_line(line, 0); }
std::string program_run(std::string_view line) { return std::string(base_of(program_in_line(line, 0))); }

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
