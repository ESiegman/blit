// Races between the CPU and the GPU (gpurace.hpp): blit's recorder's report
// read, the project's places found for it, and what is said of a pair: which
// wait is missing, by what the two accesses are.
#include "gpurace.hpp"

#include <algorithm>
#include <map>
#include <tuple>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// ---- races.jsonl, what blit's recorder writes (gpurace/blit_gpurace.cpp)

GpuRacePlace place_read(json::Value v) {
    GpuRacePlace p;
    p.file = v["file"].str(), p.function = v["function"].str();
    p.line = static_cast<u32>(std::max<i64>(0, v["line"].integer())), p.col = static_cast<u32>(std::max<i64>(0, v["column"].integer()));
    return p;
}
std::vector<GpuRacePlace> stack_read(json::Value v) {
    std::vector<GpuRacePlace> s;
    for (const json::Value f : v) s.push_back(place_read(f));
    return s;
}

GpuRaceAccess access_read(json::Value v) {
    GpuRaceAccess a;
    a.gpu = v["side"].str() == "gpu";
    a.write = v["write"].boolean(), a.atomic = v["atomic"].boolean(), a.guessed = v["guessed"].boolean();
    a.stack = stack_read(v["stack"]);
    if (a.gpu) {
        a.stream = v["stream"].integer(-1), a.call = v["call"].str(), a.kernel = v["kernel"].str();
        a.event_after = v["event_after"].boolean(), a.waited_after = v["waited_after"].boolean();
        a.at = place_read(v["at"]);
        a.known = !a.call.empty();
    } else {
        a.thread = v["main"].boolean() ? 0 : v["tid"].integer();
    }
    return a;
}

bool wrote_lines(std::string_view report) { return report.starts_with("{\"begin\":"); }

GpuRaceReport read_lines(std::string_view report) {
    GpuRaceReport r;
    size_t begun = 0, ended = 0;
    r.counted = true;
    for (const std::string_view line : str_split(report, '\n')) {
        json::Doc doc;
        if (line.empty() || !doc.parse(std::string(line))) continue;  // (a last line cut short)
        const json::Value v = doc.root();
        if (v["begin"].exists()) ++begun;
        if (v["end"].exists()) {
            ++ended;
            r.launches += static_cast<u64>(v["launches"].integer()), r.copies += static_cast<u64>(v["copies"].integer());
            r.waits += static_cast<u64>(v["waits"].integer()), r.streams += static_cast<u64>(v["streams"].integer());
            r.cpu_only = r.cpu_only || v["cpu"].boolean();
        }
        if (const std::string_view note = v["note"].str(); !note.empty()) {
            std::vector<std::string>& to = note == "signature" ? r.by_types : r.unseen;
            if (const std::string of(v["of"].str()); !std::ranges::contains(to, of)) to.push_back(of);
        }
        const json::Value two = v["race"];
        if (two.size() != 2) continue;
        GpuRacePair p;
        p.second = access_read(two.at(0)), p.first = access_read(two.at(1));  // (the later is written first)
        const json::Value m = v["memory"];
        p.allocated = m["call"].str(), p.name = m["name"].str();
        p.size = static_cast<u64>(m["size"].integer()), p.byte = static_cast<u64>(m["byte"].integer());
        p.made_stack = stack_read(m["stack"]);
        r.pairs.push_back(std::move(p));
    }
    r.ended = begun == ended;
    return r;
}

// ---- words

std::string short_name(const std::string& function) {
    std::string s = function.substr(0, function.find('('));
    if (const size_t space = s.rfind(' '); space != std::string::npos && s.find('<') == std::string::npos) s.erase(0, space + 1);
    return s.empty() ? function : s;
}

std::string named_place(const GpuRacePlace& p) {
    if (p.file.empty()) return p.function.empty() ? "a line that is not known" : short_name(p.function);
    return std::string(path_base(p.file)) + ":" + std::to_string(p.line);
}

// "the kernel saxpy", "hipMemcpyAsync", "the CPU".
std::string who(const GpuRaceAccess& a) {
    if (!a.gpu) return a.thread ? "the CPU's thread " + std::to_string(a.thread) : "the CPU";
    if (!a.kernel.empty()) return "the kernel " + short_name(a.kernel);
    return a.call.empty() ? "the GPU" : a.call;
}

std::string prefix_of(const GpuRacePair& p) {
    for (const GpuRaceAccess* a : {&p.first, &p.second})
        if (a->call.find("cuda") != std::string::npos) return "cuda";
    return p.allocated.find("cuda") != std::string::npos ? "cuda" : "hip";
}

std::string queue_of(const GpuRaceAccess& a) {
    if (a.stream == 0) return "the default stream";
    return a.queue.empty() ? "its stream" : a.queue == "stream" ? a.queue : "stream " + a.queue;
}
std::string queue_word(const GpuRaceAccess& a, const char* otherwise) { return a.queue.empty() ? otherwise : a.queue; }

std::string num(u64 v) {
    std::string s = std::to_string(v), o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i && (s.size() - i) % 3 == 0) o += ',';
        o += s[i];
    }
    return o;
}
std::string esc(std::string_view s) {
    std::string o;
    for (const char c : s) {
        if (std::string_view("\\*_[]|<>`").contains(c)) o += '\\';
        o += c;
    }
    return o;
}
std::string count(u64 n, const char* one, const char* many) { return num(n) + " " + (n == 1 ? one : many); }

std::string upper_first(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

std::string title(const GpuRaceAccess& a) { return a.gpu && a.kernel.empty() ? who(a) : upper_first(who(a)); }

std::string memory_words(const GpuRacePair& p) {
    std::string s;
    if (!p.name.empty()) s = p.name + ", ";
    if (p.size) s += count(p.size, "byte", "bytes");
    else s += "memory";
    if (!p.allocated.empty() && p.allocated != "global" && p.allocated != "heap") s += " from " + p.allocated;
    else if (p.allocated == "heap") s += " from the heap";
    if (p.size) s += ", met at byte " + num(p.byte);
    return s;
}

}  // namespace

const std::vector<GpuRaceChecker>& gpu_race_checkers() {
    static const std::vector<GpuRaceChecker> all = {
        {"blit", "blit's recorder", "HIP and CUDA, nothing to install; a kernel counts as using each buffer to its end", "races.jsonl", wrote_lines, read_lines},
        {"scabbard", "Scabbard", "HIP on AMD GPUs, LLNL's; it sees each address a kernel uses, and needs installing", "scabbard.txt", gpurace_is_scabbard, gpurace_read_scabbard},
    };
    return all;
}

GpuRaceReport gpurace_read(std::string_view text) {
    for (const GpuRaceChecker& c : gpu_race_checkers())
        if (c.wrote(text)) {
            GpuRaceReport r = c.read(text);
            r.checker = c.name;
            return r;
        }
    GpuRaceReport r;
    r.error = "it is not a report of blit's recorder (races.jsonl) or of Scabbard";
    return r;
}

// ---- the project's places

std::string gpurace_queue(std::string_view line, const std::string& call, const std::string& kernel) {
    // The arguments between the brackets that begin at `at` (past the first).
    const auto split = [&](size_t at, std::string_view close) {
        std::vector<std::string> args(1);
        for (int depth = 0; at < line.size(); ++at) {
            if (!depth && line.substr(at).starts_with(close)) return args;
            const char c = line[at];
            if (c == '(' || c == '[' || c == '{') ++depth;
            if (c == ')' || c == ']' || c == '}') --depth;
            if (c == ',' && !depth) args.emplace_back();
            else args.back() += c;
        }
        return std::vector<std::string>();  // (it goes on in the next line)
    };
    std::vector<std::string> args;
    size_t want = 0;
    if (!kernel.empty()) {
        const std::string name = short_name(kernel);
        size_t from = line.find(name.substr(name.rfind(':') + 1));
        from = line.find("<<<", from == std::string_view::npos ? 0 : from);
        if (from == std::string_view::npos) return {};
        args = split(from + 3, ">>>"), want = 3;
    } else {
        std::string plain = call;
        for (const char* tail : {"_spt", "_ptsz", "_ptds"})
            if (plain.ends_with(tail)) plain.erase(plain.size() - std::string_view(tail).size());
        const size_t from = line.find(plain + "(");
        if (from == std::string_view::npos || plain.empty()) return {};
        args = split(from + plain.size() + 1, ")");
        if (args.size() < 2 || (!plain.ends_with("Async") && !plain.ends_with("WithStream"))) return {};
        want = args.size() - 1;
    }
    if (args.size() <= want) return {};
    std::string s(str_trim(args[want]));
    // (A flag, a number: not a stream's name.)
    if (s.empty() || s == "0" || s == "NULL" || s == "nullptr" || s.find("Memcpy") != std::string::npos || (s[0] >= '0' && s[0] <= '9')) return {};
    return s;
}

void gpurace_places(GpuRaceReport* r, const GpuRaceWhere& where, const std::function<std::string(const std::string&)>& text) {
    std::map<std::string, std::string> full, texts;
    const auto text_of = [&](const std::string& path) -> const std::string& {
        const auto [at, fresh] = texts.try_emplace(path);
        if (fresh) at->second = text(path);
        return at->second;
    };
    const auto own = [&](const std::string& path) {  // (a copy's file: the project's)
        const bool copy = !where.tree.empty() && path.starts_with(where.tree + "/");
        return where.prefix + (copy ? where.root + path.substr(where.tree.size()) : path);
    };
    const auto find = [&](const std::string& name) -> std::string {
        if (name.empty()) return {};
        const auto [at, fresh] = full.try_emplace(name);
        if (!fresh) return at->second;
        if (name[0] == '/') return at->second = own(name);
        std::string_view rest = name;
        while (rest.starts_with("./")) rest.remove_prefix(2);
        for (const std::string& dir : where.dirs)
            if (const std::string path = own(dir + "/" + std::string(rest)); !text_of(path).empty()) return at->second = path;
        return at->second = where.prefix + where.root + "/" + std::string(rest);
    };
    const std::string inside = where.prefix + where.root + "/";
    const auto in_project = [&](const GpuRacePlace& p) { return p.line && p.file.starts_with(inside) && !p.file.starts_with(inside + ".blit/"); };
    const auto of_stack = [&](std::vector<GpuRacePlace>* stack, const std::string& kernel) {
        for (GpuRacePlace& p : *stack) p.file = find(p.file);
        // (A launch goes through a stub the compiler made, in the project's own
        // file at the kernel's line; nvcc's has one more, of the kernel's name.)
        if (!kernel.empty())
            for (size_t i = std::max<size_t>(stack->size(), 1) - 1; i-- > 0;)
                if (const std::string& f = (*stack)[i].function; f.find("__device_stub__") != std::string::npos || short_name(f) == short_name(kernel)) {
                    stack->erase(stack->begin(), stack->begin() + static_cast<std::ptrdiff_t>(i) + 1);
                    break;
                }
        for (const GpuRacePlace& p : *stack)
            if (in_project(p)) return p;
        for (const GpuRacePlace& p : *stack)
            if (p.line && !p.file.empty()) return p;
        return stack->empty() ? GpuRacePlace() : stack->front();
    };
    for (GpuRacePair& p : r->pairs) {
        for (GpuRaceAccess* a : {&p.first, &p.second}) {
            a->at.file = find(a->at.file), a->from.file = find(a->from.file);
            if (!a->stack.empty()) (a->gpu ? a->from : a->at) = of_stack(&a->stack, a->kernel);
            if (!a->gpu || a->stream == 0 || !a->from.line) continue;
            const std::vector<std::string_view> lines = str_split(text_of(a->from.file), '\n');
            // (A call may be written over several lines: the debug line is one of them.)
            for (size_t l = a->from.line; l <= a->from.line + 3 && l <= lines.size() && a->queue.empty(); ++l) {
                std::string some;
                for (size_t k = a->from.line - 1; k < l; ++k) some += std::string(lines[k]) + " ";
                a->queue = gpurace_queue(some, a->call, a->kernel);
            }
        }
        p.made.file = find(p.made.file);
        // (A wait goes where the GPU was given its work, not in some function
        // that was handed the result.)
        const std::vector<GpuRacePlace>&later = p.second.stack, &given = p.first.stack;
        for (const GpuRacePlace& f : later) {
            if (!p.first.gpu || f.function.empty() || !in_project(f)) continue;
            if (!std::ranges::any_of(given, [&](const GpuRacePlace& g) { return g.function == f.function && in_project(g); })) continue;
            const GpuRacePlace& at = gpurace_at(p);
            if (f.file != at.file || f.line != at.line) p.fix = f;
            break;
        }
        if (!p.made_stack.empty()) p.made = of_stack(&p.made_stack, {});
    }
    // The pairs of the same two lines are one (a loop's, unrolled).
    std::vector<GpuRacePair> kept;
    std::map<std::tuple<std::string, u32, bool, std::string, u32, bool, std::string, std::string>, size_t> seen;
    const auto spot = [](const GpuRaceAccess& a) -> const GpuRacePlace& { return a.gpu && a.from.line ? a.from : a.at; };
    for (GpuRacePair& p : r->pairs) {
        const GpuRacePlace &x = spot(p.first), &y = spot(p.second);
        const auto [at, fresh] = seen.try_emplace({x.file, x.line, p.first.write, y.file, y.line, p.second.write, x.file.empty() ? p.first.kernel : "", p.allocated + p.name + p.made.file + std::to_string(p.made.line)}, kept.size());
        if (fresh) kept.push_back(std::move(p));
        else kept[at->second].times += p.times, kept[at->second].certain = kept[at->second].certain || p.certain;
    }
    r->pairs = std::move(kept);
}

// ---- what is said of a pair

const GpuRacePlace& gpurace_at(const GpuRacePair& p) { return p.second.gpu && p.second.from.line ? p.second.from : p.second.at; }

std::string gpurace_what(const GpuRacePair& p) {
    const GpuRaceAccess &a = p.first, &b = p.second;
    const std::string does = b.write ? "writes" : "reads", did = a.write ? "writing" : "reading";
    const std::string what = p.name.empty() ? "memory" : p.name;
    const std::string may = std::string(" may still be ") + did;
    if (a.gpu && b.gpu) return title(b) + " on " + queue_of(b) + " " + does + " " + what + " that " + who(a) + " on " + queue_of(a) + may;
    if (a.gpu) return title(b) + " " + does + " " + what + " that " + who(a) + may;
    return title(b) + " " + does + " " + what + " that " + who(a) + may;
}

std::string gpurace_wait(const GpuRacePair& p, bool at_it) {
    const GpuRaceAccess &a = p.first, &b = p.second;
    const std::string api = prefix_of(p), before = "before " + (p.fix.line && !at_it ? named_place(p.fix) : std::string("this line"));
    if (!a.gpu)  // (the CPU's own order: a launch waits for all its own thread did)
        return "make " + who(b) + "'s launch wait for " + who(a) + ": join that thread, or have it signal (a condition variable, or an atomic stored with release and loaded with acquire), " + before;
    if (b.gpu) {
        const std::string wait = api + "StreamWaitEvent(" + (b.stream == 0 ? "nullptr" : queue_word(b, "this stream")) + ", event, 0)";
        if (a.event_after) return "add " + wait + " " + before + ", with the event that is recorded on " + queue_of(a) + " after " + who(a);
        return "record an event on " + queue_of(a) + " after " + who(a) + " (" + api + "EventRecord(event, " + (a.stream == 0 ? "nullptr" : queue_word(a, "that stream")) + ")) and add " + wait + " " + before;
    }
    if (a.waited_after) return "another thread waits for " + queue_of(a) + ", but nothing makes this one wait for that thread: join it, or have it signal (a condition variable, or an atomic stored with release and loaded with acquire), " + before;
    std::string call;
    if (a.event_after) call = api + "EventSynchronize(event), with the event recorded after " + who(a) + ",";
    else if (a.stream == 0) call = api + "DeviceSynchronize()";
    else if (a.queue.empty()) call = api + "StreamSynchronize(stream), with the stream " + (a.known ? who(a) : "the kernel") + " was given to,";
    else call = api + "StreamSynchronize(" + a.queue + ")";
    std::string s = "add " + call + " " + before;
    if (a.kernel.empty() && a.call.ends_with("MemcpyAsync")) s += ", or make the copy one that waits (" + api + "Memcpy)";
    return s;
}

std::vector<BuildProblem> gpurace_problems(const GpuRaceReport& r) {
    std::vector<BuildProblem> out;
    for (const GpuRacePair& p : r.pairs) {
        const GpuRacePlace& at = gpurace_at(p);
        BuildProblem b;
        b.path = at.file, b.line = std::max<u32>(1, at.line), b.col = at.col;
        const bool sure = p.certain && !p.first.guessed && !p.second.guessed;
        b.severity = sure ? 1 : 2;
        b.code = p.first.gpu && p.second.gpu ? "stream-race" : "cpu-gpu-race";
        b.message = gpurace_what(p) + ": " + gpurace_wait(p);
        const auto note = [&](const GpuRacePlace& n, std::string words) {
            if (n.line && !n.file.empty()) b.notes.push_back({n.file, n.line, n.col, std::move(words)});
            else b.notes.push_back({{}, 0, 0, std::move(words)});
        };
        for (const GpuRaceAccess* a : {&p.first, &p.second}) {
            if (!a->known) continue;
            const char* does = a->write ? " writes it here" : " reads it here";
            if (a->gpu && a->from.line && a == &p.first) note(a->from, who(*a) + (a->kernel.empty() ? does : " is launched here, on " + queue_of(*a)));
            if (a->gpu && !a->kernel.empty() && (a->at.line || !a->from.line)) note(a->at, who(*a) + does);
            if (!a->gpu && a == &p.first) note(a->at, who(*a) + does);
            if (a->guessed) note({}, "what " + who(*a) + " does with it is taken from its arguments' types: its code was not read");
        }
        if (p.fix.line) note(p.fix, gpurace_wait(p, true));
        if (p.made.line) note(p.made, "the memory is made here (" + memory_words(p) + ")");
        out.push_back(std::move(b));
    }
    return out;
}

std::string gpurace_headline(const GpuRaceReport& r) {
    const std::string of = r.program.empty() ? std::string() : " in " + std::string(path_base(r.program));
    if (!r.pairs.empty()) return count(r.pairs.size(), "race", "races") + " between the CPU and the GPU" + of + (r.ended ? "" : " (it stopped before its end)");
    if (!r.ended) return "No race was seen" + of + " before it stopped, which was before its end";
    if (r.counted && !r.launches && !r.copies) return upper_first(of.empty() ? "the program" : of.substr(4)) + " gave the GPU nothing to do, so there was nothing to check";
    return "No races between the CPU and the GPU" + of;
}

std::string gpurace_page(const GpuRaceReport& r, const std::string& root) {
    const auto place = [&](const GpuRacePlace& p) {
        if (p.file.empty() || !p.line) return esc(named_place(p));
        std::string shown = p.file;
        if (!root.empty() && shown.starts_with(root + "/")) shown = shown.substr(root.size() + 1);
        std::string url;
        for (const char c : p.file) url += c == ' ' ? "%20" : c == '(' ? "%28" : c == ')' ? "%29" : std::string(1, c);
        return "[" + esc(shown + ":" + std::to_string(p.line)) + "](" + url + "#L" + std::to_string(p.line) + ")";
    };
    std::string md = "# Races between the CPU and the GPU\n\n" + esc(gpurace_headline(r)) + ".";
    if (r.counted)
        md += " It made " + count(r.launches, "launch", "launches") + " and " + count(r.copies, "copy or fill", "copies and fills") + " on " + count(r.streams, "stream", "streams") + ", and waited " + (r.waits == 1 ? "once" : num(r.waits) + " times") + ".";
    if (r.status) md += " The program ended with status " + std::to_string(r.status) + ".";
    md += "\n\nChecked with " + esc(r.checker) + ".\n";
    size_t n = 0;
    for (const GpuRacePair& p : r.pairs) {
        md += "\n## " + std::to_string(++n) + ". " + esc(gpurace_what(p)) + "\n\n";
        // (The place it names is the link to it; "this line" has its own after it.)
        std::string wait = esc(gpurace_wait(p));
        const std::string named = p.fix.line ? esc(named_place(p.fix)) : std::string();
        if (const size_t at = named.empty() ? std::string::npos : wait.find(named); at != std::string::npos) wait.replace(at, named.size(), place(p.fix));
        else wait += " (" + place(gpurace_at(p)) + ")";
        md += "**The missing wait:** " + wait + ".\n\n| | Access | Given to the GPU at | Reads or writes at |\n|---|---|---|---|\n";
        for (const GpuRaceAccess* a : {&p.first, &p.second}) {
            md += std::string("| ") + (a == &p.first ? "First" : "Then") + " | " + esc(title(*a) + (a->write ? " writes" : " reads") + (a->atomic ? " (atomic)" : "") + (a->gpu && a->known ? " on " + queue_of(*a) : ""));
            md += " | " + (a->gpu && a->from.line ? place(a->from) : std::string("\xE2\x80\x94")) + " | " + (a->at.line ? place(a->at) : std::string("\xE2\x80\x94")) + " |\n";
        }
        md += "\nThe memory: " + esc(memory_words(p)) + (p.made.line ? ", made at " + place(p.made) : std::string()) + ".";
        if (p.times > 1) md += " Seen " + num(p.times) + " times.";
        if (!p.certain) md += " " + esc(r.checker) + " calls this one possible: it saw no wait, and could not tell the order from the run.";
        if (p.first.guessed || p.second.guessed) md += " What the kernel does with it is taken from its arguments' types, as its code could not be read.";
        md += "\n";
        for (const GpuRaceAccess* a : {&p.first, &p.second}) {
            if (a->stack.size() < 2) continue;
            md += "\n" + esc(title(*a)) + (a->gpu ? " was given from:\n\n" : " was in:\n\n");
            const auto own = [&](const GpuRacePlace& f) { return !root.empty() && f.file.starts_with(root + "/"); };
            const bool any = std::ranges::any_of(a->stack, own);
            for (const GpuRacePlace& f : a->stack)  // (a library's own calls between left out)
                if (f.line && (own(f) || !any)) md += "- " + esc(short_name(f.function)) + ", " + place(f) + "\n";
        }
    }
    const auto list = [&](const std::string& title, const std::vector<std::string>& names) {
        if (names.empty()) return;
        md += "\n" + title + "\n\n";
        for (const std::string& k : names) md += "- " + esc(k) + "\n";
    };
    if (!r.by_types.empty() || !r.unseen.empty() || r.cpu_only || r.counted) md += "\n## What this check sees\n";
    if (r.counted)
        md += "\nA kernel is taken to use a buffer from the pointer it is given to the buffer's end, so a pair that works on two halves of one buffer at once is listed too. Only what this run did is checked. Once a race is found on some bytes, later ones on the same bytes are not: check again after a fix.\n";
    list("The code of these kernels was not found, so their arguments' types say what they do (a const pointer is read, another is read and written):", r.by_types);
    list("These could not be followed, so races with them are missed:", r.unseen);
    if (r.cpu_only) md += "\nThe CPU's own threads race with each other too. ThreadSanitizer's words on them are in the tsan files" + (r.folder.empty() ? " of the run's folder" : " in " + esc(r.folder)) + ".\n";
    return md;
}

}  // namespace blit
