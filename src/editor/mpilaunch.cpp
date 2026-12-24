#include "mpilaunch.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>

#include "compat.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kRecorder[] = {
#embed "mpirun/blit_mpiwait.c" suffix(, )
    0};
#else
constexpr char kRecorder[] = {
#include "embed/blit_mpiwait.c.inc"
    0};
#endif

using Env = std::span<const std::pair<std::string, std::string>>;

std::vector<std::string> env_open_mpi(Env env) {
    std::vector<std::string> out;
    for (const auto& [name, value] : env) out.push_back("-x"), out.push_back(name + "=" + value);
    return out;
}
std::vector<std::string> env_hydra(Env env) {
    std::vector<std::string> out;
    for (const auto& [name, value] : env) out.push_back("-genv"), out.push_back(name), out.push_back(value);
    return out;
}
std::vector<std::string> env_srun(Env env) {
    std::string all = "--export=ALL";
    for (const auto& [name, value] : env) all += "," + name + "=" + value;
    return {all};
}

const std::array<MpiLauncher, 4> kLaunchers{{
    {"openmpi", "Open MPI", "Open MPI", {"--tag-output"}, {"--tag-output", "-tag-output", "--output"}, env_open_mpi, "USR1"},
    {"intel", "Intel MPI", "Intel(R) MPI", {"-prepend-rank"}, {"-prepend-rank", "-l"}, env_hydra, "TERM"},
    // (Its own label, [3], is what a program's text may have in it: blit's is not.)
    {"mpich", "MPICH", "HYDRA", {"-prepend-pattern", "<blit:%r>"}, {"-prepend-rank", "-l", "-prepend-pattern"}, env_hydra, "TERM"},
    {"slurm", "Slurm", "slurm", {"--label"}, {"--label", "-l"}, env_srun, "USR1"},
}};

constexpr std::string_view kNames[] = {"mpirun", "mpiexec", "orterun", "prterun", "srun"};

// A launcher's name, whatever is after it (mpirun.mpich, mpiexec.hydra, mpiexec-openmpi-mp).
bool is_launcher(std::string_view word) {
    const std::string_view leaf = path_base(word);
    return std::ranges::any_of(kNames, [&](std::string_view n) { return leaf == n || (leaf.starts_with(n) && (leaf[n.size()] == '.' || leaf[n.size()] == '-')); });
}

struct Word {
    std::string text;  // its quotes gone
    size_t at = 0, end = 0;
    bool first = false;  // (a command's: after a && or a ;)
};

// A shell command's words and where each is. What a shell would work out in
// them ($NAME, `...`) stays as it is typed.
std::vector<Word> words_of(std::string_view s) {
    std::vector<Word> out;
    bool first = true;
    for (size_t i = 0; i < s.size();) {
        if (kSpace.find(s[i]) != std::string_view::npos) {
            if (s[i] == '\n') first = true;
            ++i;
            continue;
        }
        if (std::string_view(";&|()").find(s[i]) != std::string_view::npos) {
            first = true, ++i;
            continue;
        }
        Word w;
        w.at = i, w.first = std::exchange(first, false);
        for (char quote = 0; i < s.size(); ++i) {
            const char c = s[i];
            if (quote) {
                if (c == quote) quote = 0;
                else w.text += c;
            } else if (c == '\'' || c == '"') {
                quote = c;
            } else if (c == '\\' && i + 1 < s.size()) {
                w.text += s[++i];
            } else if (std::string_view(" \t\r\n;&|()").find(c) != std::string_view::npos) {
                break;
            } else {
                w.text += c;
            }
        }
        w.end = i;
        out.push_back(std::move(w));
    }
    return out;
}

// Whether a word may stand before the command itself.
bool before_command(std::string_view w) {
    static constexpr std::string_view kBefore[] = {"env", "time", "nice", "exec", "command", "nohup"};
    if (std::ranges::find(kBefore, w) != std::end(kBefore)) return true;
    const size_t eq = w.find('=');
    return eq != std::string_view::npos && eq > 0 && w.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") == eq;
}

constexpr std::string_view kMark = "==blit== ";

}  // namespace

std::span<const MpiLauncher> mpi_launchers() { return kLaunchers; }

MpiCommand mpi_command(std::string_view command) {
    bool may = false;
    for (const Word& w : words_of(command)) {
        may = may || w.first;
        if (!may) continue;
        if (is_launcher(w.text)) return {w.text, w.at, w.end};
        may = before_command(w.text);
    }
    return {};
}

u32 mpi_ranks_asked(std::string_view command) {
    const MpiCommand c = mpi_command(command);
    if (!c.found()) return 0;
    const std::vector<Word> words = words_of(command.substr(c.end));
    static constexpr std::string_view kHow[] = {"-np", "-n", "--np", "--n", "--ntasks"};
    u32 n = 0;
    for (size_t i = 0; i < words.size() && !(i && words[i].first); ++i)
        for (const std::string_view how : kHow) {
            const std::string_view w = words[i].text;
            std::string number;
            if (w == how && i + 1 < words.size()) number = words[i + 1].text;
            else if (w.starts_with(how) && w.size() > how.size() && w[how.size()] == '=') number = w.substr(how.size() + 1);
            if (!number.empty()) n += static_cast<u32>(std::clamp(std::atol(number.c_str()), 0L, 10'000'000L));
        }
    return n;
}

std::string mpi_probe(std::string_view launcher) {
    // (mpicc from beside the launcher, named as it is: Debian's mpirun is a
    // link to mpirun.openmpi, whose compiler is mpicc.openmpi.)
    const std::string l = sh_word(launcher), mark = "echo '" + std::string(kMark);
    return "l=$(command -v " + l + ") || { " + mark + "none'; exit 0; }\n" +
           mark + "system'; uname -s\n" +
           mark + "version'; " + l + " --version </dev/null 2>&1 | head -n 6\n" +
           mark + "cc'\n"
           "r=$(readlink -f \"$l\" 2>/dev/null) || r=$l\n"
           "for p in \"$l\" \"$r\"; do\n"
           "  b=${p##*/}; case $b in *.*) s=.${b#*.} ;; *) s= ;; esac\n"
           "  [ -n \"$s\" ] && [ -x \"${p%/*}/mpicc$s\" ] && { echo \"${p%/*}/mpicc$s\"; exit 0; }\n"
           "done\n"
           "for p in \"$l\" \"$r\"; do [ -x \"${p%/*}/mpicc\" ] && { echo \"${p%/*}/mpicc\"; exit 0; }; done\n"
           "command -v mpicc || true\n";
}

MpiFound mpi_found(std::string_view out) {
    MpiFound f;
    std::string part;
    for (const std::string_view line : str_split(out, '\n')) {
        if (line.starts_with(kMark)) {
            part = line.substr(kMark.size());
            continue;
        }
        const std::string_view t = str_trim(line);
        if (t.empty()) continue;
        if (part == "system" && f.system.empty()) f.system = t;
        if (part == "cc" && f.cc.empty()) f.cc = t;
        if (part != "version") continue;
        if (f.version.empty()) f.version = t;
        if (!f.launcher)
            for (const MpiLauncher& l : kLaunchers)
                if (t.find(l.says) != std::string_view::npos) {
                    f.launcher = &l;
                    break;
                }
    }
    return f;
}

std::string_view mpi_recorder_source() { return {kRecorder, sizeof kRecorder - 1}; }

std::string mpi_records_dir(const std::string& dir) { return dir + "/waits"; }

std::string mpi_recorder_script(const std::string& dir, const MpiFound& found) {
    const bool mac = found.system == "Darwin";
    const std::string d = sh_word(dir), cc = sh_word(found.cc), lib = mac ? "blit_mpiwait.dylib" : "blit_mpiwait.so";
    // (Named by what it was made of and with; the folder is the project's, so that a cluster's other nodes have it.)
    return "set -e\nmkdir -p " + d + "\ncd " + d + "\ncat > blit_mpiwait.c.new\n"
           "k=$( { cat blit_mpiwait.c.new; " + cc + " -show 2>/dev/null; " + cc + " --version; } | cksum | tr -d ' ')\n"
           "if [ ! -f " + lib + " ] || [ \"$(cat made 2>/dev/null)\" != \"$k\" ]; then\n"
           "  mv blit_mpiwait.c.new blit_mpiwait.c\n"
           "  " + cc + " -O2 -fPIC " + (mac ? "-dynamiclib" : "-shared") + " -o " + lib + ".new blit_mpiwait.c -lpthread" + (mac ? "" : " -ldl") + "\n"
           "  mv " + lib + ".new " + lib + "\n  echo \"$k\" > made\nfi\n"
           "rm -f blit_mpiwait.c.new\nrm -rf waits\nmkdir waits\n[ -f .gitignore ] || echo '*' > .gitignore\n"
           "echo \"$PWD/" + lib + "\"\n";
}

std::string mpi_run_script(const std::string& command, const std::string& dir) {
    return "mkdir -p " + sh_word(dir) + " && echo $$ > " + sh_word(dir + "/pid") + "\n" + command + "\n";
}

std::string mpi_stop_script(const std::string& dir, const MpiLauncher& l) {
    // (The shell itself, where it is still there, is left to end with what it runs.)
    const std::string how = l.stop;
    return "p=$(cat " + sh_word(dir + "/pid") + ") || exit 1\n"
           "k=$(ps -A -o pid= -o ppid= -o comm= | awk -v p=\"$p\" '{ n = $3; sub(/.*\\//, \"\", n) } ($1 == p || $2 == p) && n !~ /^-?(sh|bash|dash|zsh|ksh|time)$/ { print $1 }')\n"
           "[ -n \"$k\" ] || exit 1\nkill -" + how + " $k\n" + (how == "TERM" ? "" : "sleep 0.5\nkill -TERM $k 2>/dev/null\n") + "true\n";
}

std::string mpi_command_for(std::string_view command, const MpiCommand& at, const MpiFound& found, const std::string& recorder, const std::string& dir) {
    if (!at.found() || !found.launcher) return std::string(command);
    const MpiLauncher& l = *found.launcher;
    std::string more;
    const std::vector<Word> after = words_of(command.substr(at.end));
    const bool labelled = std::ranges::any_of(after, [&](const Word& w) {
        return std::ranges::any_of(l.own_labels, [&](std::string_view o) { return w.text == o || (o.starts_with("--") && w.text.starts_with(std::string(o) + "=")); });
    });
    if (!labelled)
        for (const std::string_view w : l.label) more += " " + sh_word(w);
    if (!recorder.empty()) {
        const std::vector<std::pair<std::string, std::string>> env{{found.system == "Darwin" ? "DYLD_INSERT_LIBRARIES" : "LD_PRELOAD", recorder}, {"BLIT_MPI_WAITS", mpi_records_dir(dir)}};
        for (const std::string& w : l.env(env)) more += " " + sh_word(w, "=,");
    }
    return std::string(command.substr(0, at.end)) + more + std::string(command.substr(at.end));
}

}  // namespace blit
