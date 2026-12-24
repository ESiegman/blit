#include "pyrun.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <utility>
#include <vector>

#include "compat.hpp"
#include "json.hpp"
#include "profile.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kRunner[] = {
#embed "pyrun/blit_pyrun.py" suffix(, )
    0};
#else
constexpr char kRunner[] = {
#include "embed/blit_pyrun.py.inc"
    0};
#endif

constexpr const char* kLock = "waiting for the interpreter lock";
constexpr const char* kOther = "waiting for another lock or thread";

struct Place {
    std::string name, file;
    u32 line = 0;
};

std::vector<Place> places(const json::Value& frames) {
    std::vector<Place> out;
    for (const json::Value f : frames) out.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u32>(std::max<i64>(0, f.at(2).integer()))});
    return out;
}

bool parsed(std::string_view text, std::string_view kind, json::Doc* doc) {
    return doc->parse(std::string(text)) && doc->root().is_object() && doc->root()["blit_pyrun"].str() == kind;
}

std::string leaf(std::string_view path) { return std::string(path.substr(path.find_last_of('/') + 1)); }

// Text in a table's cell or a sentence, its marks not Markdown's.
std::string plain(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::string_view("\\`*_[]<>|#").find(c) != std::string_view::npos) out += '\\';
        out += c == '\n' ? ' ' : c;
    }
    return out;
}

std::string code(std::string_view s) {
    std::string out = "`";
    for (const char c : s) out += c == '`' ? '\'' : c == '|' ? '/' : c == '\n' ? ' ' : c;  // (a table's bar would end its cell)
    return out + "`";
}

std::string link(std::string_view file, u32 line, std::string_view prefix) {
    if (file.empty()) return "";
    std::string to = std::string(prefix) + std::string(file);
    std::string url;
    for (const char c : to) {
        if (c == ' ') url += "%20";
        else if (c == '(') url += "%28";
        else if (c == ')') url += "%29";
        else url += c;
    }
    return std::format("[{}:{}]({}#L{})", plain(leaf(file)), line, url, line);
}

std::string seconds(double ns) {
    if (ns >= 1e9) return std::format("{:.2f} s", ns * 1e-9);
    if (ns >= 1e6) return std::format("{:.0f} ms", ns * 1e-6);
    return ns > 0 ? "<1 ms" : "\xE2\x80\x93";
}

std::string bytes(double b) {
    if (b >= 1024.0 * 1024 * 1024) return std::format("{:.2f} GB", b / (1024.0 * 1024 * 1024));
    if (b >= 1024 * 1024) return std::format("{:.1f} MB", b / (1024 * 1024));
    if (b >= 1024) return std::format("{:.0f} KB", b / 1024);
    return std::format("{:.0f} B", b);
}

std::string count(i64 n) {
    std::string s = std::to_string(n);
    for (int at = static_cast<int>(s.size()) - 3; at > 0; at -= 3) s.insert(static_cast<size_t>(at), ",");
    return s;
}

std::string many(i64 n, std::string_view one, std::string_view more = {}) {
    return count(n) + " " + (n == 1 ? std::string(one) : more.empty() ? std::string(one) + "s" : std::string(more));
}

double percent(double part, double whole) { return whole > 0 ? 100 * part / whole : 0; }

// Eight counts as bars, for a type that grew.
std::string bars(const json::Value& counts) {
    double most = 0;
    for (const json::Value c : counts) most = std::max(most, c.number());
    std::string out;
    if (most <= 0) return out;
    for (const json::Value c : counts) {
        const int level = std::clamp(static_cast<int>(std::lround(c.number() / most * 7)), 0, 7);
        out += "\xE2\x96";
        out += static_cast<char>(0x81 + level);  // (U+2581 to U+2588)
    }
    return out;
}

struct Waits {
    double run = 0, core = 0, gil = 0, lock = 0, call = 0;
    double all() const { return run + core + gil + lock + call; }
};

Waits waits_of(const json::Value& t) { return {t["run"].number(), t["core"].number(), t["gil"].number(), t["lock"].number(), t["call"].number()}; }

Waits all_waits(const json::Value& root) {
    Waits w;
    for (const json::Value t : root["threads"]) {
        const Waits o = waits_of(t);
        w.run += o.run, w.core += o.core, w.gil += o.gil, w.lock += o.lock, w.call += o.call;
    }
    return w;
}

// What the Python run was: "Python 3.14.6, built to run without the
// interpreter lock (free-threaded), which loading numpy turned on".
std::string which_python(const json::Value& root) {
    std::string s = "Python " + plain(root["python"].str());
    if (!root["free"].boolean()) return s;
    s += ", free-threaded";
    if (!root["gil_end"].boolean(true)) return s + ", its interpreter lock off";
    return s + (root["gil_start"].boolean() ? ", but with its interpreter lock turned on from the start" : ", but its interpreter lock was turned on as it ran");
}

}  // namespace

std::string_view pyrun_helper() { return {kRunner, sizeof kRunner - 1}; }

bool pyrun_waits_profile(std::string_view text, Profile* out, std::string* why) {
    json::Doc doc;
    if (!parsed(text, "waits", &doc)) return *why = "not a Python program's waits as blit writes them", false;
    const json::Value root = doc.root();
    const std::vector<Place> at = places(root["frames"]);
    std::vector<std::string> threads;
    for (const json::Value t : root["threads"]) threads.emplace_back(t["name"].str());
    struct Stack {
        u32 thread = 0;
        const char* kind = kLock;
        std::vector<u32> frames;
    };
    std::vector<Stack> stacks;
    for (const json::Value s : root["stacks"]) {
        Stack k;
        k.thread = static_cast<u32>(std::max<i64>(0, s.at(0).integer()));
        k.kind = s.at(1).str() == "gil" ? kLock : kOther;
        for (const json::Value f : s.at(2)) {
            const i64 i = f.integer(-1);
            if (i < 0 || static_cast<size_t>(i) >= at.size()) return *why = "its frames do not match its stacks", false;
            k.frames.push_back(static_cast<u32>(i));
        }
        if (k.thread >= threads.size()) return *why = "its threads do not match its stacks", false;
        stacks.push_back(std::move(k));
    }
    Profile& p = *out;
    std::vector<Profile::Frame> frames;
    for (const json::Value s : root["samples"]) {
        const i64 i = s.at(0).integer(-1), w = s.at(2).integer();
        if (i < 0 || static_cast<size_t>(i) >= stacks.size() || w <= 0) continue;
        const Stack& k = stacks[static_cast<size_t>(i)];
        frames.clear();
        for (size_t f = k.frames.size(); f-- > 0;) {
            const Place& a = at[k.frames[f]];
            frames.push_back({a.name, a.file.empty() ? std::string_view("Python") : std::string_view(a.file), a.file, a.line});
        }
        frames.push_back({k.kind, "Python", {}, 0});
        p.add(frames, static_cast<u64>(w), k.thread + 1, threads[k.thread], static_cast<double>(s.at(1).integer()) * 1e-6);
    }
    p.unit = "ns";
    p.kind = "waiting";
    p.backend = "blit";
    p.seconds = std::max(p.seconds, root["seconds"].number());
    p.note = pyrun_summary(text);
    return true;
}

std::string pyrun_summary(std::string_view text) {
    json::Doc doc;
    if (parsed(text, "waits", &doc)) {
        const json::Value root = doc.root();
        const Waits w = all_waits(root);
        if (root["free"].boolean() && !root["gil_end"].boolean(true))
            return std::format("no interpreter lock to wait for; {:.2f} s waiting for other locks and threads", w.lock * 1e-9);
        const double wanted = w.run + w.core + w.gil;
        return std::format("{:.2f} s waiting for the interpreter lock, {:.0f}% of the time its threads had Python to run", w.gil * 1e-9, percent(w.gil, wanted));
    }
    if (parsed(text, "objects", &doc)) {
        const json::Value root = doc.root();
        std::string s = many(root["objects"].integer(), "object") + " held at the end, " + bytes(root["bytes"].number());
        if (const json::Value top = root["holders"].at(0); top.exists()) s += "; the most by " + std::string(top.at(0).str());
        i64 cycles = 0;
        for (const json::Value c : root["cycles"]) cycles += c.at(2).integer();
        if (cycles) s += "; " + many(cycles, "reference cycle") + " seen";
        return s;
    }
    return {};
}

std::string pyrun_waits_markdown(std::string_view text, std::string_view program, std::string_view prefix) {
    json::Doc doc;
    if (!parsed(text, "waits", &doc)) return {};
    const json::Value root = doc.root();
    const std::vector<Place> at = places(root["frames"]);
    const bool lock_there = root["gil_end"].boolean(true) || root["gil_start"].boolean(true);
    const Waits all = all_waits(root);
    std::string md = "# What " + plain(program) + "'s threads waited for\n\n";
    md += which_python(root) + ", " + std::format("{:.2f} s", root["seconds"].number()) + " with " + many(static_cast<i64>(root["threads"].size()), "thread") + ".\n\n";
    if (!lock_there) md += "**No thread waits for the interpreter lock here: this Python runs without it.**\n\n";
    else if (all.gil * 50 < all.run) md += "**Its threads hardly waited for the interpreter lock** (" + seconds(all.gil) + " in all).\n\n";
    else
        md += "**Its threads waited " + seconds(all.gil) + " for the interpreter lock**, " + std::format("{:.0f}%", percent(all.gil, all.run + all.core + all.gil)) +
              " of the time they had Python to run.\n\n";

    md += "| Thread | Ran | Interpreter lock | Another lock or thread | Waiting for a core | In a call (I/O, sleep) |\n|---|---:|---:|---:|---:|---:|\n";
    std::vector<std::pair<double, std::string>> rows;
    for (const json::Value t : root["threads"]) {
        const Waits w = waits_of(t);
        const auto cell = [&](double ns) { return seconds(ns) + (ns * 200 > w.all() ? std::format(" ({:.0f}%)", percent(ns, w.all())) : std::string()); };
        rows.emplace_back(w.gil + w.run, "| " + plain(t["name"].str()) + " | " + cell(w.run) + " | " + cell(w.gil) + " | " + cell(w.lock) + " | " + cell(w.core) + " | " + cell(w.call) + " |\n");
    }
    std::ranges::stable_sort(rows, [](const auto& a, const auto& b) { return a.first > b.first; });
    constexpr size_t kMost = 40;
    for (size_t i = 0; i < rows.size() && i < kMost; ++i) md += rows[i].second;
    if (rows.size() > kMost) md += "\n" + many(static_cast<i64>(rows.size() - kMost), "more thread") + " with less.\n";
    md += "\n";

    // Where the waits were: each stack's innermost place.
    std::map<std::pair<bool, u32>, std::pair<double, std::vector<i64>>> where;  // (the interpreter lock's; the frame) -> ns, threads
    std::vector<std::pair<bool, std::pair<i64, u32>>> stacks;
    for (const json::Value s : root["stacks"]) {
        const json::Value f = s.at(2);
        // (A wait inside threading.py, queue.py: said where the program calls it.)
        i64 best = -1;
        for (size_t k = f.size(); k-- > 0;) {
            const i64 i = f.at(k).integer(-1);
            if (i < 0 || static_cast<size_t>(i) >= at.size()) continue;
            if (best < 0) best = i;
            const std::string& file = at[static_cast<size_t>(i)].file;
            if (!file.empty() && file.find("/lib/python") == std::string::npos && file.find("-packages/") == std::string::npos) {
                best = i;
                break;
            }
        }
        stacks.push_back({s.at(1).str() == "gil", {s.at(0).integer(), best < 0 ? ~0u : static_cast<u32>(best)}});
    }
    for (const json::Value s : root["samples"]) {
        const i64 i = s.at(0).integer(-1);
        if (i < 0 || static_cast<size_t>(i) >= stacks.size()) continue;
        const auto& [gil, k] = stacks[static_cast<size_t>(i)];
        if (k.second == ~0u) continue;
        auto& w = where[{gil, k.second}];
        w.first += s.at(2).number();
        if (std::ranges::find(w.second, k.first) == w.second.end()) w.second.push_back(k.first);
    }
    const auto list = [&](bool gil, const std::string& title) {
        std::vector<std::pair<double, std::string>> found;
        for (const auto& [k, w] : where)
            if (k.first == gil && w.first >= 1e6)
                found.emplace_back(w.first, "- " + seconds(w.first) + " in " + code(at[k.second].name) + " " + link(at[k.second].file, at[k.second].line, prefix) +
                                                (w.second.size() > 1 ? ", " + many(static_cast<i64>(w.second.size()), "thread") : std::string()) + "\n");
        if (found.empty()) return;
        std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return a.first > b.first; });
        md += "## " + title + "\n\n";
        for (size_t i = 0; i < found.size() && i < 12; ++i) md += found[i].second;
        md += "\n";
    };
    const json::Value holders = root["holders"];
    if (holders.size() && all.gil >= 1e6) {
        double held = 0;
        for (const json::Value h : holders) held += h.at(1).number();
        md += "## Who held the interpreter lock meanwhile\n\n";
        u32 shown = 0;
        for (const json::Value h : holders) {
            const i64 i = h.at(0).integer(-1);
            const double share = percent(h.at(1).number(), held);
            if (i < 0 || static_cast<size_t>(i) >= at.size() || share < 1 || ++shown > 10) continue;
            const Place& a = at[static_cast<size_t>(i)];
            md += std::format("- {:.0f}%: ", share) + code(a.name) + " " + link(a.file, a.line, prefix) + "\n";
        }
        md += "\n";
    }
    list(true, "Where threads waited for the interpreter lock");
    list(false, "Where threads waited for another lock or thread");

    // What stands in the way of running without the interpreter lock.
    md += "## Running without the interpreter lock\n\n";
    const bool free = root["free"].boolean();
    std::string turned, undeclared, stable, ready;
    for (const json::Value m : root["modules"]) {
        const std::string name = code(m["name"].str()) + (m["package"].str().empty() ? std::string() : " (" + plain(m["package"].str()) + (m["version"].str().empty() ? "" : " " + plain(m["version"].str())) + ")");
        if (const json::Value by = m["turned"]; by.is_array()) turned += "- " + name + " turned the lock on" + (by.at(0).str().empty() ? std::string() : ", imported at " + link(by.at(0).str(), static_cast<u32>(by.at(1).integer()), prefix)) + "\n";
        else if (m["abi3"].boolean() && !free) stable += "- " + name + ": built for Python's stable ABI, which a free-threaded Python before 3.15 cannot load\n";
        else if (m["says"].type() == json::Type::Bool && m["says"].boolean()) ready += (ready.empty() ? "" : ", ") + name;
        else undeclared += "- " + name + "\n";
    }
    if (!turned.empty()) md += "What turned the interpreter lock on in this free-threaded Python:\n\n" + turned + "\nA later version of it may say that it runs without the lock; `PYTHON_GIL=0` keeps the lock off whatever it says, at your own risk.\n\n";
    else if (free && root["gil_start"].boolean()) md += "The lock was on from the start: `PYTHON_GIL=1` or `-X gil=1` asks for it.\n\n";
    if (!undeclared.empty())
        md += (free ? std::string("Extension modules that do not say they run without the lock (each would turn it on):\n\n")
                    : std::string("Extension modules that do not say they run without the lock. A free-threaded Python turns its lock on to load one, unless the package's own build for it says otherwise:\n\n")) + undeclared + "\n";
    if (!stable.empty()) md += "Extension modules that need another build:\n\n" + stable + "\n";
    if (!ready.empty()) md += "These say they run without it: " + ready + ".\n\n";
    if (turned.empty() && undeclared.empty() && stable.empty())
        md += free && !lock_there ? "Nothing it loaded turned the lock on.\n\n" : "None of the extension modules it loaded stands in the way" + std::string(free ? "" : ": a free-threaded Python (3.13t and later) could run its threads at once") + ".\n\n";

    md += "## How this was measured\n\nEach thread was looked at every 10 ms: its time on a core is the system's own count";
    if (!root["clock"].boolean()) md += " (not to be had here, so all its time counts as waiting)";
    md += root["exact"].boolean() ? ", and what it waited for is what the system says it was blocked on." : ", and what it waited for is read from the line it was at. A thread that waits for the interpreter lock after a call that blocked counts as still in that call.";
    if (root["missed"].boolean()) md += " Threads that Python's `threading` did not start are left out.";
    return md + "\n";
}

std::string pyrun_objects_markdown(std::string_view text, std::string_view program, std::string_view prefix) {
    json::Doc doc;
    if (!parsed(text, "objects", &doc)) return {};
    const json::Value root = doc.root();
    const double total = root["bytes"].number();
    const auto made = [&](const json::Value& at) { return at.is_array() ? link(at.at(0).str(), static_cast<u32>(at.at(1).integer()), prefix) : std::string(); };
    std::string md = "# What " + plain(program) + " still held when it ended\n\n";
    md += "Python " + plain(root["python"].str()) + (root["free"].boolean() ? ", free-threaded" : "") + std::format(", {:.2f} s. ", root["seconds"].number()) + "**" + many(root["objects"].integer(), "object") + ", " +
          bytes(total) + "**, that the program made and that its modules and threads still reach; at its peak " + bytes(root["peak"].number()) + " was in use.";
    if (root["cut"].boolean()) md += " (There were too many to follow them all: the rest are not counted.)";
    md += "\n\n";
    if (root["holders"].size()) {
        md += "## What holds the most\n\n| Held by | It is a | Objects under it | Size |\n|---|---|---:|---:|\n";
        for (const json::Value h : root["holders"])
            md += "| " + code(h.at(0).str()) + " | " + code(h.at(1).str()) + " | " + many(h.at(2).integer(), "object") + " | " + bytes(h.at(3).number()) + std::format(" ({:.0f}%)", percent(h.at(3).number(), total)) + " |\n";
        md += "\n";
    }
    if (root["kept"].size()) {
        md += "## What keeps each kind of object alive\n\n";
        bool grew = false;
        for (const json::Value k : root["kept"]) {
            const i64 n = k["count"].integer();
            md += "- **" + count(n) + "\xC3\x97 " + plain(k["type"].str()) + "**, " + bytes(k["bytes"].number());
            if (const std::string at = made(k["at"]); !at.empty()) md += ", made at " + at;
            if (const json::Value g = k["growth"]; g.size() && n > 1 && g.at(g.size() - 1).number() > g.at(0).number()) md += " " + bars(g), grew = true;
            md += "\n";
            for (const json::Value w : k["ways"]) {
                const i64 of = w.at(2).integer();
                md += "  - kept by " + code(std::string(w.at(0).str()) + std::string(w.at(1).str())) + (of < n ? " (" + count(of) + " of them)" : std::string()) + "\n";
            }
            if (const i64 more = k["more_ways"].integer(); more > 0) md += "  - and in " + many(more, "other way") + "\n";
        }
        md += "\n";
        if (grew) md += "The bars are how many of that type there were as the program ran: bars that only rise are a leak's.\n\n";
    }
    md += "## Reference cycles\n\n";
    const json::Value cycles = root["cycles"];
    const i64 freed = root["freed"].integer(), runs = root["collections"].integer();
    if (cycles.size()) {
        md += "Objects that hold each other: reference counting never frees them, so they stay until the cycle collector comes round. It freed " + many(freed, "object") + " in " + many(runs, "collection") + "; " +
              count(root["looked"].integer()) + " of the objects it found were looked at" + (root["left"].integer() ? ", " + count(root["left"].integer()) + " of them still waiting for it at the end" : std::string()) + ".\n\n";
        for (const json::Value c : cycles) {
            md += "- " + count(c.at(2).integer()) + "\xC3\x97 " + code(c.at(0).str()) + ", " + bytes(c.at(4).number());
            if (const std::string at = made(c.at(1)); !at.empty()) md += ", made at " + at;
            md += "\n";
        }
        md += "\nA `weakref` for the way back (a child's parent, a callback's owner) frees them as soon as they are let go of.\n";
    } else {
        md += "None of the program's own.\n";
    }
    if (const i64 bad = root["uncollectable"].integer(); bad > 0) md += "\n" + many(bad, "object") + " in `gc.garbage`: the collector could not free them.\n";
    return md;
}

}  // namespace blit
