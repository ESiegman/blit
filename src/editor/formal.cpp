#include "formal.hpp"
#include "eqycheck.hpp"
#include "strutil.hpp"
#include "waveview.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

std::vector<std::string> words(std::string_view s) { return str_owned(str_words(s)); }

template <typename F>
void each_line(std::string_view text, F&& f) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        f(line);
        at = nl + 1;
    }
}

bool hdl_file(std::string_view p) {
    for (const char* e : {".sv", ".v", ".svh", ".vh", ".vhd", ".vhdl"})
        if (p.ends_with(e)) return true;
    return false;
}

// The file's name a line ends with. It may have spaces in it: it starts after
// what the tools put before one ("... at FILE", "Assert failed in top: FILE",
// "$assert$FILE", "(FILE"), else after the last space.
std::string_view file_before(std::string_view line) {
    size_t start = 0;
    const auto after = [&](size_t at) { start = std::max(start, at); };
    if (const size_t at = line.rfind(" at "); at != std::string_view::npos) after(at + 4);
    if (const size_t in = line.find("failed in "); in != std::string_view::npos)
        if (const size_t at = line.find(": ", in); at != std::string_view::npos) after(at + 2);
    if (const size_t at = line.rfind('$'); at != std::string_view::npos) after(at + 1);
    if (const size_t at = line.rfind('('); at != std::string_view::npos && line.find(')', at) == std::string_view::npos) after(at + 1);  // (not a folder's: "rtl (old)/top.sv")
    if (!start)
        for (start = line.size(); start > 0 && !std::isspace(static_cast<unsigned char>(line[start - 1]));) --start;
    return line.substr(start);
}

// "counter.sv:20.5-20.27" in a line: the file, its line and column.
bool place_in(std::string_view line, SbyProperty* p) {
    for (size_t colon = line.find(':'); colon != std::string_view::npos; colon = line.find(':', colon + 1)) {
        const std::string_view file = file_before(line.substr(0, colon));
        if (!hdl_file(file) || colon + 1 >= line.size() || !std::isdigit(static_cast<unsigned char>(line[colon + 1]))) continue;
        char* end = nullptr;
        const char* digits = line.data() + colon + 1;
        const unsigned long l = std::strtoul(digits, &end, 10);
        unsigned long c = 0;
        if (end < line.data() + line.size() && *end == '.') c = std::strtoul(end + 1, nullptr, 10);
        p->file = std::string(file);
        p->line = static_cast<unsigned>(l);
        p->col = static_cast<unsigned>(c);
        return l > 0;
    }
    return false;
}

int step_in(std::string_view line) {
    const size_t at = line.find("in step ");
    if (at == std::string_view::npos) return -1;
    return std::atoi(std::string(line.substr(at + 8)).c_str());
}

}  // namespace

SbyFile sby_read(std::string_view text) {
    SbyFile f;
    std::string section;
    each_line(text, [&](std::string_view raw) {
        std::string_view line = raw;
        if (const size_t hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) return;
        if (line.front() == '[' && line.back() == ']') {
            const std::vector<std::string> w = words(line.substr(1, line.size() - 2));
            section = w.empty() ? std::string() : w[0];
            return;
        }
        if (section == "tasks") {
            // ("a b : tags": a and b are tasks; "a tags": a is.)
            const size_t colon = line.find(':');
            std::vector<std::string> w = words(colon == std::string_view::npos ? line : line.substr(0, colon));
            if (colon == std::string_view::npos && w.size() > 1) w.resize(1);
            for (std::string& t : w)
                if (std::ranges::find(f.tasks, t) == f.tasks.end()) f.tasks.push_back(std::move(t));
        } else if (section == "files") {
            // ("dest src": src is the file; a task's "name: file" too.)
            std::string_view l = line;
            if (const size_t colon = l.find(':'); colon != std::string_view::npos && l.find_first_of(" \t") > colon) l = trim(l.substr(colon + 1));
            const std::vector<std::string> w = words(l);
            if (!w.empty() && std::ranges::find(f.files, w.back()) == f.files.end()) f.files.push_back(w.back());
        }
    });
    return f;
}

std::string sby_workdir(std::string_view sby_path, std::string_view task) {
    std::string_view base = sby_path;
    if (base.ends_with(".sby")) base.remove_suffix(4);
    return std::string(base) + (task.empty() ? "" : "_" + std::string(task));
}

SbyOutcome sby_outcome(std::string_view status, std::string_view log) {
    SbyOutcome o;
    if (const std::vector<std::string> w = words(status); !w.empty()) o.status = w[0];
    std::string error;
    int step = -1;  // (the last "Checking assertions in step N")
    each_line(log, [&](std::string_view line) {
        // ("SBY 12:00:00 [counter_bmc] engine_0: ##   0:00:00  Assert failed in counter: ...": what follows the task's name.)
        if (line.starts_with("SBY ")) {
            if (const size_t close = line.find("] "); close != std::string_view::npos) line = line.substr(close + 2);
        }
        if (o.status.empty() && line.starts_with("DONE (")) {
            const size_t end = line.find_first_of(",)", 6);
            o.status = std::string(line.substr(6, end == std::string_view::npos ? std::string_view::npos : end - 6));
        }
        // (An induction step's failures are not the design's: the base case's are.)
        const size_t colon = line.find(": ");
        const std::string_view who = colon == std::string_view::npos ? std::string_view() : line.substr(0, colon);
        if (who.find("induction") != std::string_view::npos) return;
        if (const int s = step_in(line); s >= 0 && line.find("Checking assertions") != std::string_view::npos) step = s;
        const bool failed = line.find("Assert failed") != std::string_view::npos || line.find("failed assertion") != std::string_view::npos;
        const bool reached = line.find("eached cover statement") != std::string_view::npos;
        if (failed || reached) {
            SbyProperty p;
            p.cover = reached;
            if (place_in(line, &p)) {
                p.step = step_in(line) >= 0 ? step_in(line) : failed ? step : -1;
                // (The property's name: "failed assertion top.name at ...", "Assert failed in top: ... (name)".)
                if (const size_t a = line.find(failed ? "failed assertion " : "cover statement "); a != std::string_view::npos) {
                    const size_t from = a + (failed ? 17 : 16);
                    const size_t sp = line.find(" at ", from);  // (yosys's own name has the file's in it, spaces and all)
                    if (sp != std::string_view::npos && line.substr(from, 3) != "at " && line.substr(from, 8) != "in step ") p.name = std::string(line.substr(from, sp - from));
                } else if (const size_t open = line.rfind(" ("); open != std::string_view::npos && line.ends_with(")")) {
                    p.name = std::string(line.substr(open + 2, line.size() - open - 3));
                }
                auto same = std::ranges::find_if(o.failed, [&](const SbyProperty& q) { return q.file == p.file && q.line == p.line && q.cover == p.cover; });
                if (same == o.failed.end()) o.failed.push_back(std::move(p));
                else {
                    if (same->name.empty() || same->name.starts_with('$')) same->name = p.name.empty() ? same->name : p.name;
                    if (same->step < 0) same->step = p.step;
                }
            }
        }
        for (const char* t : {"counterexample trace: ", "Writing trace to VCD file: ", "trace: "}) {
            const size_t at = line.find(t);
            if (at == std::string_view::npos) continue;
            std::string path(trim(line.substr(at + std::string_view(t).size())));
            if (path.ends_with(".vcd") && std::ranges::find(o.traces, path) == o.traces.end()) o.traces.push_back(std::move(path));
            break;
        }
        if (error.empty() && (line.starts_with("ERROR:") || line.find(" ERROR: ") != std::string_view::npos || line.find("Unexpected response") != std::string_view::npos))
            error = std::string(trim(line.substr(line.find("ERROR") == std::string_view::npos ? 0 : line.find("ERROR:") + 6)));
        if (error.empty() && line.find("Assumptions are unsatisfiable") != std::string_view::npos) error = "Assumptions are unsatisfiable";
    });
    if (o.status == "PASS") o.result = TestCase::kPassed;
    else if (o.status == "FAIL" || o.status == "ERROR" || o.status == "TIMEOUT") o.result = TestCase::kFailed;
    else if (o.status == "UNKNOWN") o.result = TestCase::kFailed;
    const auto asserts = std::ranges::count(o.failed, false, &SbyProperty::cover);
    if (o.status == "FAIL" && asserts) {
        const SbyProperty& p = *std::ranges::find(o.failed, false, &SbyProperty::cover);
        const std::string at = p.file.substr(p.file.find_last_of('/') + 1) + ":" + std::to_string(p.line);
        o.message = "Assertion failed at " + at + (p.step >= 0 ? " in step " + std::to_string(p.step) : "") + (asserts > 1 ? " (and " + std::to_string(asserts - 1) + " more)" : "");
    } else if (o.status == "FAIL") {
        o.message = error.empty() ? "Failed" : error;
    } else if (o.status == "ERROR") {
        o.message = error.empty() ? "sby stopped with an error" : error;
    } else if (o.status == "TIMEOUT") {
        o.message = "Timed out";
    } else if (o.status == "UNKNOWN") {
        o.message = error.empty() ? "Unknown: neither proved nor disproved" : error;
    }
    // (A cover task passes with every cover reached; the steps are said all the same.)
    return o;
}

std::span<const FormalTool> formal_tools() {
    static const std::vector<FormalTool> kTools{
        {".sby", "sby", "the formal runs", sby_read, sby_workdir, {"status", "logfile.txt"},
         [](const std::string& work, const FormalRead& read) { return sby_outcome(read(work + "/status", 4096), read(work + "/logfile.txt", 8u << 20)); }, nullptr},
        {".eqy", "eqy", "the equivalence checks", [](std::string_view) { return SbyFile{}; }, eqy_workdir, {"logfile.txt"}, eqy_outcome, eqy_difference},
    };
    return kTools;
}

const FormalTool* formal_tool(std::string_view file) {
    for (const FormalTool& t : formal_tools())
        if (file.ends_with(t.ends)) return &t;
    return nullptr;
}

}  // namespace blit
