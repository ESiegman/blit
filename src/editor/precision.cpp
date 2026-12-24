#include "precision.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numeric>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kPart = "==blit== ";  // (plain text: Engine's lines have no control characters)
constexpr size_t kMostPrinted = 1u << 20;  // (of the program's output, compared)

}  // namespace

const std::vector<PrecisionChecker>& precision_checkers() {
    // The first one a machine has is the one that runs, unless another is chosen.
    static const std::vector<PrecisionChecker> kCheckers = {
        {"herbgrind", "Herbgrind", {"herbgrind"}, {"Linux x86_64"}, "the bits each operation loses, with which inputs, and the results that spoils (one run)",
         "https://herbgrind.ucsd.edu", herbgrind_run},
        {"verrou", "Verrou", {"verrou"}, {"Linux x86_64", "Linux aarch64"}, "where digits cancel, and the lines whose rounding changes what is printed (many runs)",
         "https://github.com/edf-hpc/verrou", verrou_run},
    };
    return kCheckers;
}

void precision_sort(PrecisionReport* r) {
    std::vector<size_t> order(r->losses.size()), now(r->losses.size());
    std::iota(order.begin(), order.end(), size_t{0});
    const auto worst = [&](size_t i) { return std::max(r->losses[i].bits, r->losses[i].most); };
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return worst(a) > worst(b); });
    std::vector<PrecisionLoss> sorted;
    for (size_t i = 0; i < order.size(); ++i) now[order[i]] = i, sorted.push_back(std::move(r->losses[order[i]]));
    r->losses = std::move(sorted);
    for (PrecisionResult& x : r->results) {
        for (size_t& c : x.causes) c = now[c];
        std::ranges::sort(x.causes);
    }
}

// ---- which checkers there are

std::string precision_probe(const std::vector<std::string>& folders) {
    std::string s = "printf 'machine %s\\n' \"$(uname -sm)\"\n"
                    "has() { [ -n \"$2\" ] && \"$2\" --tool=\"$1\" --help >/dev/null 2>&1 && printf 'tool %s %s\\n' \"$1\" \"$2\"; }\n";
    for (const PrecisionChecker& c : precision_checkers()) {
        std::string tries;
        for (const std::string& f : folders) tries += " " + sh_word(f + "/bin/valgrind") + " " + sh_word(f + "/valgrind");
        for (const char* n : c.commands) tries += " \"$(command -v " + std::string(n) + ")\"";
        s += "for v in" + tries + " \"$(command -v valgrind)\"; do has " + c.id + " \"$v\" && break; done\n";
    }
    return s + "exit 0\n";
}

PrecisionFound precision_found(std::string_view out) {
    PrecisionFound f;
    for (const std::string_view l : str_split(out, '\n')) {
        if (l.starts_with("machine ")) f.machine = l.substr(8);
        if (!l.starts_with("tool ")) continue;
        const std::string_view rest = l.substr(5);
        const size_t at = rest.find(' ');
        if (at != std::string_view::npos && at + 1 < rest.size()) f.tools.emplace(rest.substr(0, at), rest.substr(at + 1));
    }
    return f;
}

std::string precision_missing(const PrecisionFound& found, const std::string& host) {
    const std::string where = host.empty() ? "this machine" : host;
    std::string all, fit;
    for (const PrecisionChecker& c : precision_checkers()) {
        all += (all.empty() ? "" : " nor ") + std::string(c.name);
        if (std::ranges::any_of(c.machines, [&](const char* m) { return found.machine == m; })) fit += (fit.empty() ? "" : ", or ") + std::string(c.name) + " (" + c.home + ")";
    }
    if (found.machine.empty()) return "Could not ask " + where + " which precision checkers it has";
    if (fit.empty())
        return "Neither " + all + " runs on " + where + " (" + found.machine + "): they need Linux. Open the project on a Linux machine to check its precision there";
    return "Neither " + all + " is installed on " + where + ". Install " + fit + ", and name its folder in blit.opt.debug.precision_path if it is not on PATH";
}

// ---- a run's parts

std::string precision_part(std::string_view name, std::string_view command) {
    return "printf '\\n" + std::string(kPart) + "%s\\n' " + sh_word(std::string(name)) + "; " + std::string(command) + "\n";
}

std::map<std::string, std::string> precision_parts(std::string_view out) {
    std::map<std::string, std::string> parts;
    std::string name;
    bool first = true;
    for (const std::string_view line : str_split(out, '\n')) {
        if (line.starts_with(kPart)) {
            name = line.substr(kPart.size()), first = true;
            parts[name];
            continue;
        }
        std::string& p = parts[name];
        if (!first) p += '\n';
        p += line, first = false;
    }
    parts.erase("");
    return parts;
}

std::string precision_script(const PrecisionTarget& target, const std::string& tool, const std::string& options, const std::string& after) {
    return "d=$(mktemp -d) || exit 1\ntrap 'rm -rf \"$d\"' EXIT\ntrap 'exit 143' TERM INT HUP\ncat >\"$d/in\"\n" + sh_word(target.valgrind) + " --tool=" + tool + " " + options + " -- " + sh_word(target.program) +
           (target.args.empty() ? std::string() : " " + target.args) + " >\"$d/out\" 2>\"$d/err\" </dev/null\ns=$?\n" + precision_part("status", "echo $s") +
           precision_part("out", "head -c " + std::to_string(kMostPrinted) + " \"$d/out\"") + precision_part("err", "tail -c 65536 \"$d/err\"") + after;
}

std::string precision_failed(const std::map<std::string, std::string>& parts) {
    const auto err = parts.find("err");
    if (!parts.contains("status") || err == parts.end()) return "it did not run to its end";
    std::string assertion;
    for (const std::string_view l : str_split(err->second, '\n')) {
        if (l.starts_with("valgrind: ") && !l.starts_with("valgrind: warning") && !l.starts_with("valgrind: continuing")) return std::string(str_trim(l.substr(10)));
        if (assertion.empty() && l.find(": the 'impossible' happened") != std::string_view::npos) assertion = str_trim(l);
    }
    return assertion;
}

// ---- the numbers a program prints

std::vector<PrintedNumber> printed_numbers(std::string_view out) {
    std::vector<PrintedNumber> found;
    const auto digit = [&](size_t i) { return i < out.size() && std::isdigit(static_cast<unsigned char>(out[i])); };
    const auto word = [&](size_t i) { return i < out.size() && (std::isalnum(static_cast<unsigned char>(out[i])) || out[i] == '_'); };
    for (size_t i = 0; i < out.size();) {
        // (A name's own digits, x2 or crc32, are no number.)
        if (word(i) && i > 0 && word(i - 1)) {
            ++i;
            continue;
        }
        size_t at = i;
        if ((out[at] == '-' || out[at] == '+') && !(i > 0 && word(i - 1))) ++at;
        std::string lower = str_lower(out.substr(at, 3));
        if ((lower == "nan" || lower == "inf") && !word(at + 3)) {
            const bool nan = lower == "nan";
            found.push_back({std::string(out.substr(i, at + 3 - i)), nan ? std::nan("") : out[i] == '-' ? -HUGE_VAL : HUGE_VAL, 1, 0});
            i = at + 3;
            continue;
        }
        if (!digit(at) && !(at < out.size() && out[at] == '.' && digit(at + 1))) {
            ++i;
            continue;
        }
        const size_t start = at;
        int places = 0, digits = 0;
        bool dot = false, leading = true;
        for (; digit(at) || (!dot && at < out.size() && out[at] == '.' && (digit(at + 1) || at > start)); ++at) {
            if (out[at] == '.') {
                dot = true;
                continue;
            }
            if (dot) ++places;
            leading = leading && out[at] == '0';
            if (!leading) ++digits;
        }
        int exponent = 0;
        if (at < out.size() && (out[at] == 'e' || out[at] == 'E')) {
            size_t e = at + 1;
            if (e < out.size() && (out[e] == '-' || out[e] == '+')) ++e;
            if (digit(e)) {
                const size_t from = at + 1;
                while (digit(e)) ++e;
                exponent = std::atoi(std::string(out.substr(from, e - from)).c_str());
                at = e;
            }
        }
        if (word(at)) {  // (0x1f, 3rd, a hash: no number of the program's arithmetic)
            while (word(at)) ++at;
            i = at;
            continue;
        }
        PrintedNumber n;
        n.text = out.substr(i, at - i);
        n.value = std::strtod(n.text.c_str(), nullptr);
        n.digits = std::max(digits, 1);
        n.unit = std::pow(10.0, exponent - places);
        found.push_back(std::move(n));
        i = at;
    }
    return found;
}

i32 digits_that_hold(const PrintedNumber& a, const PrintedNumber& b) {
    if (std::isnan(a.value) || std::isnan(b.value)) return std::isnan(a.value) && std::isnan(b.value) ? a.digits : 0;
    if (a.value == b.value) return a.digits;
    if (std::isinf(a.value) || std::isinf(b.value)) return 0;
    const double off = std::fabs(a.value - b.value);
    if (off <= 1.5 * std::max(a.unit, b.unit)) return a.digits;
    const double share = off / std::max(std::fabs(a.value), std::fabs(b.value));
    return std::clamp(static_cast<i32>(std::floor(-std::log10(share))), 0, a.digits);
}

}  // namespace blit
