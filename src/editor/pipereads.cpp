// The commands known to only read (pipechain.hpp), which a pipeline built
// step by step runs by itself. A command is a row of kCommands: the options
// of it that write a file, or run a program, and how many names it takes
// before the last is one it writes to. awk's and sed's programs, find's
// tests, git's commands and what xargs runs are looked into. Whatever is not
// here, or cannot be told, is taken to write.
#include <algorithm>
#include <span>

#include "pipechain.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

struct Command {
    std::string_view name;
    std::string_view shorts = {};  // options that write or run something: letters,
    std::string_view longs = {};   // and names (" --output --pre "), any beginning of one too
    int names = -1;                // the most it takes besides options (-1: any number)
    std::string_view with = {};    // (its options that have a value after them)
    bool guarded() const { return !shorts.empty() || !longs.empty() || names >= 0; }
};

constexpr Command kCommands[] = {
    {"["}, {"addr2line"}, {"arch"}, {"b2sum"}, {"base32", "o", "--output"}, {"base64", "o", "--output"}, {"basename"}, {"bzcat"}, {"c++filt"},
    {"cat"}, {"cksum"}, {"cmp"}, {"column"}, {"comm"}, {"cut"}, {"date", "s", "--set", 0, "dfrvjzI"}, {"df"}, {"diff"}, {"dirname"},
    {"dmesg", "cCDEn", "--clear --read-clear --console-off --console-on --console-level"}, {"du"}, {"echo"}, {"egrep"}, {"expand"}, {"expr"}, {"false"},
    {"fd", "xX", "--exec --exec-batch"}, {"fgrep"}, {"file", "C", "--compile"}, {"fmt"}, {"fold"}, {"free"}, {"getconf"}, {"grep"}, {"groups"}, {"gzcat"}, {"head"},
    {"hexdump"}, {"hostname", "bF", "--file --boot", 0}, {"iconv", "o", "--output"}, {"id"}, {"join"},
    {"journalctl", {}, "--vacuum-size --vacuum-time --vacuum-files --rotate --flush --sync --relinquish-var --smart-relinquish-var --setup-keys --update-catalog --cursor-file"},
    {"jq"}, {"last"}, {"ldd"}, {"ls"}, {"lsblk"}, {"lscpu"}, {"lsmod"}, {"lsof"}, {"lspci"}, {"lsusb"}, {"lzcat"}, {"md5"}, {"md5sum"}, {"nl"}, {"nm", {}, "--plugin"}, {"nproc"},
    {"numfmt"}, {"objdump"}, {"od"}, {"otool"}, {"paste"}, {"pgrep"}, {"pr"}, {"printenv"}, {"printf"}, {"ps"}, {"pwd"}, {"readelf"}, {"readlink"}, {"realpath"}, {"rev"},
    {"rg", {}, "--pre --hostname-bin"}, {"seq"}, {"sha1sum"}, {"sha224sum"}, {"sha256sum"}, {"sha384sum"}, {"sha512sum"}, {"shasum"}, {"shuf", "o", "--output"}, {"size"},
    {"sort", "o", "--output --compress-program"}, {"stat"}, {"strings"}, {"tac"}, {"tail"}, {"test"}, {"tr"}, {"tree", "oR", "--output"}, {"true"}, {"tsort"},
    {"uname"}, {"unexpand"}, {"uniq", {}, {}, 1, "fsw"}, {"uptime"}, {"vmstat"}, {"wc"}, {"which"}, {"who"}, {"whoami"}, {"xxd", {}, {}, 1, "clsgoRn"}, {"xzcat"},
    {"yq", "is", "--inplace --in-place --split-exp --split-exp-file"}, {"zcat"}, {"zegrep"}, {"zfgrep"}, {"zgrep"}, {"zstdcat"},
};
// Those with a target's name before theirs too (arm-none-eabi-nm, llvm-objdump).
constexpr std::string_view kBinaryTools[] = {"nm", "objdump", "readelf", "size", "strings", "addr2line", "c++filt"};

constexpr std::string_view kGitReads[] = {"blame", "cat-file", "describe", "diff", "diff-tree", "for-each-ref", "grep", "log", "ls-files", "ls-tree", "merge-base", "name-rev", "rev-list", "rev-parse", "shortlog", "show", "show-ref", "status"};

const Command* known(std::string_view name) {
    const auto find = [](std::string_view n) {
        const auto at = std::ranges::find(kCommands, n, &Command::name);
        return at == std::end(kCommands) ? nullptr : &*at;
    };
    if (const Command* c = find(name)) return c;
    const size_t dash = name.rfind('-');
    if (dash != kNone && dash > 0 && std::ranges::find(kBinaryTools, name.substr(dash + 1)) != std::end(kBinaryTools)) return find(name.substr(dash + 1));
    return nullptr;
}

// Whether a long option (its = and value off) is one of these, or a beginning of one.
bool long_of(std::string_view option, std::string_view names) {
    option = option.substr(0, option.find('='));
    if (option.size() < 3) return false;
    while (!names.empty()) {
        const size_t end = std::min(names.find(' '), names.size());
        if (names.substr(0, end).starts_with(option)) return true;
        names.remove_prefix(std::min(end + 1, names.size()));
    }
    return false;
}

const std::string kGiven = "what it is given ($(...), or a pattern) may be an option that writes";

using Args = std::span<const PipeWord>;

std::string plain_writes(const Command& c, Args args) {
    if (!c.guarded()) return {};
    int names = 0;
    bool options = true;
    for (size_t i = 0; i < args.size(); ++i) {
        const PipeWord& w = args[i];
        const std::string_view t = w.text;
        if (w.unknown) return kGiven;
        if (options && t == "--") {
            options = false;
        } else if (options && t.starts_with("--")) {
            if (long_of(t, c.longs)) return std::string(c.name) + " " + w.text + " writes a file or runs a program";
        } else if (options && t.size() > 1 && t[0] == '-') {
            if (t.find_first_of(c.shorts) != kNone) return std::string(c.name) + " " + w.text + " writes a file or runs a program";
            if (c.with.contains(t.back())) ++i;  // (its value)
        } else if (c.name == "date" && t.starts_with('+')) {
        } else if (c.names >= 0 && ++names > c.names) {
            return c.names ? std::string(c.name) + " writes to its last file, " + w.text : std::string(c.name) + " " + w.text + " sets it";
        }
    }
    return {};
}

// ---- awk: print > file, print | command, "command" | getline, system()

std::string awk_program_writes(std::string_view p) {
    char before = '\n';  // the last character that was no blank
    int depth = 0;
    bool print = false;  // in a print statement, outside its brackets a > is a file
    for (size_t i = 0; i < p.size(); ++i) {
        const char c = p[i];
        if (c == ' ' || c == '\t' || c == '\r') continue;
        if (c == '\\' && i + 1 < p.size() && p[i + 1] == '\n') {
            ++i;
            continue;
        }
        if (c == '"') {
            for (++i; i < p.size() && p[i] != '"'; ++i)
                if (p[i] == '\\') ++i;
            before = '"';
            continue;
        }
        if (c == '#') {
            while (i + 1 < p.size() && p[i + 1] != '\n') ++i;
            continue;
        }
        if (c == '/' && std::string_view("\n(,{};!~&|").contains(before)) {
            bool bracket = false;
            for (++i; i < p.size() && p[i] != '/' && p[i] != '\n'; ++i) {
                if (p[i] == '\\') ++i;
                else if (p[i] == '[') bracket = true;
                else if (p[i] == ']') bracket = false;
            }
            if (bracket) return "its awk program cannot be read";  // (a / inside [ ]: awks differ)
            before = '/';
            continue;
        }
        if (c == '@') return "its awk program calls a function by its name, or loads another";
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
            const size_t from = i;
            while (i + 1 < p.size() && ((p[i + 1] >= 'a' && p[i + 1] <= 'z') || (p[i + 1] >= 'A' && p[i + 1] <= 'Z') || (p[i + 1] >= '0' && p[i + 1] <= '9') || p[i + 1] == '_')) ++i;
            const std::string_view word = p.substr(from, i + 1 - from);
            if (word == "system") return "its awk program runs a command, with system()";
            if (word == "print" || word == "printf") print = true, depth = 0;
            before = 'a';
            continue;
        }
        if (c == '|') {
            if (i + 1 < p.size() && p[i + 1] == '|') ++i;
            else return "its awk program runs a command, with |";
        }
        if (c == '(' || c == '[') ++depth;
        if (c == ')' || c == ']') --depth;
        if (c == ';' || c == '{' || c == '}' || c == '\n') print = false;
        if (c == '>' && print && depth <= 0) return "its awk program writes a file, with print >";
        before = c;
    }
    return {};
}

std::string awk_writes(Args args) {
    size_t i = 0;
    for (; i < args.size(); ++i) {
        const std::string_view t = args[i].text;
        if (args[i].unknown || (args[i].named && !t.starts_with("-v") && !t.starts_with("-F"))) return "its awk program is not known until it runs";
        if (t == "--") {
            ++i;
            break;
        }
        if (t.size() < 2 || t[0] != '-') break;
        if (t[1] != 'F' && t[1] != 'v') return "awk " + args[i].text + " is not known to only read";
        if (t.size() == 2) ++i;
    }
    if (i >= args.size()) return {};
    if (args[i].unknown || args[i].named) return "its awk program is not known until it runs";
    return awk_program_writes(args[i].text);
}

// ---- sed: w, s///w, e, s///e, -i

constexpr const char* kSedUnread = "its sed script is not known to only read";

std::string sed_script_writes(std::string_view s) {
    size_t i = 0;
    const auto past = [&](char end) {  // to the delimiter (a [ ] may hold it), and over it
        bool bracket = false;
        for (; i < s.size(); ++i) {
            if (s[i] == '\n') return false;
            if (s[i] == '\\') ++i;
            else if (s[i] == '[' && !bracket) bracket = true;
            else if (s[i] == ']') bracket = false;
            else if (s[i] == end) return ++i, !bracket;  // (in a [ ]: seds differ)
        }
        return false;
    };
    const auto blanks = [&] {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    };
    const auto digits = [&] {
        while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '~' || s[i] == '+')) ++i;
    };
    const auto address = [&] {
        if (i >= s.size()) return true;
        if (s[i] == '/') {
            if (++i; !past('/')) return false;
        } else if (s[i] == '\\' && i + 2 < s.size()) {
            const char end = s[i + 1];
            if (i += 2; !past(end)) return false;
        } else if (s[i] == '$') {
            return ++i, true;
        } else {
            return digits(), true;
        }
        while (i < s.size() && (s[i] == 'I' || s[i] == 'M')) ++i;
        return true;
    };
    while (true) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == ';' || s[i] == '}')) ++i;
        if (i >= s.size()) return {};
        if (s[i] == '#') {
            i = std::min(s.find('\n', i), s.size());
            continue;
        }
        if (!address()) return kSedUnread;
        blanks();
        if (i < s.size() && s[i] == ',') {
            ++i;
            blanks();
            if (!address()) return kSedUnread;
            blanks();
        }
        while (i < s.size() && (s[i] == '!' || s[i] == ' ')) ++i;
        if (i >= s.size()) return kSedUnread;
        const char c = s[i++];
        if (c == '{') continue;
        if (c == 's' || c == 'y') {
            if (i >= s.size()) return kSedUnread;
            const char end = s[i++];
            if (end == '\\' || end == '\n' || !past(end)) return kSedUnread;
            // (The replacement has no [ ] of its own.)
            for (; i < s.size() && s[i] != end; ++i)
                if (s[i] == '\\') ++i;
            if (i >= s.size()) return kSedUnread;
            ++i;
            while (i < s.size() && (std::string_view("gpiIM").contains(s[i]) || (s[i] >= '0' && s[i] <= '9'))) ++i;
            if (i < s.size() && s[i] == 'w') return "its sed script writes a file, with s///w";
            if (i < s.size() && s[i] == 'e') return "its sed script runs a command, with s///e";
        } else if (c == 'w' || c == 'W') {
            return "its sed script writes a file, with w";
        } else if (c == 'e') {
            return "its sed script runs a command, with e";
        } else if (c == 'q' || c == 'Q' || c == 'l') {
            blanks();
            digits();
        } else if (c == 'b' || c == 't' || c == 'T' || c == ':') {
            while (i < s.size() && s[i] != ';' && s[i] != '\n' && s[i] != '}') ++i;
        } else if (!std::string_view("pdDPgGhHxnN=").contains(c)) {
            return kSedUnread;
        }
        blanks();
        if (i < s.size() && !std::string_view(";\n}#").contains(s[i])) return kSedUnread;
    }
}

std::string sed_writes(Args args) {
    bool script = false;
    std::vector<std::string_view> scripts, files;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string_view t = args[i].text;
        if (args[i].unknown || args[i].named) return "its sed script is not known until it runs";
        if (t.starts_with("--")) {
            if (t.starts_with("--expression=")) scripts.push_back(t.substr(13)), script = true;
            else if (t != "--" && t != "--quiet" && t != "--silent" && t != "--regexp-extended" && t != "--separate" && t != "--null-data" && t != "--posix")
                return "sed " + args[i].text + " is not known to only read";
        } else if (t.size() > 1 && t[0] == '-') {
            for (size_t k = 1; k < t.size(); ++k) {
                if (std::string_view("nErsuz").contains(t[k])) continue;
                if (t[k] == 'i') return "sed " + args[i].text + " changes its files";
                if (t[k] != 'e') return "sed " + args[i].text + " is not known to only read";
                script = true;
                if (k + 1 < t.size()) scripts.push_back(t.substr(k + 1));
                else if (++i < args.size() && !args[i].unknown && !args[i].named) scripts.push_back(args[i].text);
                else return "its sed script is not known until it runs";
                break;
            }
        } else {
            files.push_back(t);
        }
    }
    if (!script && !files.empty()) scripts.push_back(files.front());
    for (const std::string_view s : scripts)
        if (std::string why = sed_script_writes(s); !why.empty()) return why;
    return {};
}

std::string find_writes(Args args) {
    for (const PipeWord& w : args) {
        if (w.unknown) return kGiven;
        for (const std::string_view bad : {"-exec", "-execdir", "-ok", "-okdir"})
            if (w.text == bad) return "find " + w.text + " runs a command";
        if (w.text == "-delete") return "find -delete deletes files";
        if (w.text.starts_with("-fprint") || w.text == "-fls") return "find " + w.text + " writes a file";
    }
    return {};
}

std::string git_writes(Args args, const PipeReads& reads) {
    size_t i = 0;
    while (i < args.size() && args[i].text == "--no-pager") ++i;
    if (i >= args.size()) return {};
    const std::string& what = args[i].text;
    if (args[i].unknown || args[i].named || std::ranges::find(kGitReads, what) == std::end(kGitReads)) return "git " + what + " is not known to only read";
    if (!reads.git) return "this folder is not trusted, and its git settings may name programs";
    for (const PipeWord& w : args.subspan(i + 1)) {
        if (w.unknown) return kGiven;
        if (w.text == "--") break;
        if (long_of(w.text, "--output --open-files-in-pager --ext-diff --textconv --filters") || (what == "grep" && w.text.starts_with("-O"))) return "git " + what + " " + w.text + " writes a file or runs a program";
    }
    return {};
}

std::string xargs_writes(Args args) {
    size_t i = 0;
    for (; i < args.size(); ++i) {
        const std::string_view t = args[i].text;
        if (args[i].unknown || args[i].named) return "what xargs runs is not known until it runs";
        if (t.size() < 2 || t[0] != '-') break;
        if (t == "--") {
            ++i;
            break;
        }
        if (t == "--null" || t == "--no-run-if-empty" || t == "--verbose" || (t.starts_with("--") && t.contains('=') && !t.starts_with("--process-slot"))) continue;
        if (t.starts_with("--")) return "xargs " + args[i].text + " is not known to only read";
        if (t == "-0" || t == "-r" || t == "-t" || t == "-x") continue;
        if (!std::string_view("nLIPdsRE").contains(t[1])) return "xargs " + args[i].text + " is not known to only read";
        if (t.size() == 2) ++i;
    }
    if (i >= args.size()) return {};  // (echo)
    const Command* c = known(args[i].text);
    if (!c || c->guarded()) return "xargs runs " + args[i].text + ", which may write with what it is given";
    return {};
}

}  // namespace

std::string pipe_words_write(const std::vector<PipeWord>& words, const PipeReads& reads) {
    const PipeWord& first = words.front();
    if (first.unknown || first.named) return "the command is not known until it runs";
    std::string name = first.text;
    for (const std::string_view bin : {"/bin/", "/usr/bin/", "/usr/local/bin/", "/opt/homebrew/bin/"})
        if (name.starts_with(bin) && name.find('/', bin.size()) == kNone) name.erase(0, bin.size());
    const Args args = Args(words).subspan(1);
    if (std::ranges::find(reads.also, name) != reads.also.end()) return {};
    if (name == "awk" || name == "gawk" || name == "mawk" || name == "nawk") return awk_writes(args);
    if (name == "sed" || name == "gsed") return sed_writes(args);
    if (name == "find") return find_writes(args);
    if (name == "git") return git_writes(args, reads);
    if (name == "xargs") return xargs_writes(args);
    if (name == "env" && args.empty()) return {};
    const Command* c = known(name);
    if (!c) return name + " is not known to only read";
    return plain_writes(*c, args);
}

}  // namespace blit
