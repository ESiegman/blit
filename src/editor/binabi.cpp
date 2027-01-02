#include "binabi.hpp"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>
#include <tuple>

#include "addrsrc.hpp"
#include "binfile.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "paths.hpp"
#include "process.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"

namespace blit {

const char* abi_verdict_name(AbiVerdict v) { return v == AbiVerdict::kBreaks ? "Breaks" : v == AbiVerdict::kMayBreak ? "May break" : "Harmless"; }

size_t AbiReport::count(AbiVerdict v) const {
    return static_cast<size_t>(std::ranges::count(changes, v, &AbiChange::verdict));
}

const AbiPlace* AbiPlaces::of(const AbiChange& c) const {
    const auto& in = c.what == AbiChange::kType ? types : symbols;
    const auto it = in.find(c.what == AbiChange::kType ? std::string(abi_bare_type(c.name)) : c.symbol);
    return it == in.end() ? nullptr : &it->second;
}

std::string AbiPlaces::symbol_of(const std::string& name, const AbiPlace& at) const {
    // ("virtual double geo::Box::area() const": geo::Box::area; "int (*hook)(int)" is not looked for)
    const auto plain = [](std::string_view s) {
        s = s.substr(0, s.find('('));
        // (A template's arguments may have spaces: "f<unsigned int>".)
        int in = 0;
        size_t from = s.size();
        while (from > 0) {
            const char c = s[from - 1];
            in += c == '>' ? 1 : c == '<' ? -1 : 0;
            if (in == 0 && (c == ' ' || c == '*' || c == '&')) break;
            --from;
        }
        return s.substr(from);
    };
    // (Their names point into `symbols`, which its dump has filled by now.)
    if (named_.empty())
        for (const auto& [symbol, _] : symbols) named_.emplace(plain(demangled(symbol)), &symbol);
    std::string only;
    size_t many = 0;
    const auto [from, to] = named_.equal_range(std::string(plain(name)));
    for (auto it = from; it != to; ++it, ++many) {
        only = *it->second;
        const AbiPlace& place = symbols.at(only);
        if (at.line && place.line == at.line && path_base(place.file) == path_base(at.file)) return only;
    }
    return many == 1 ? only : std::string();
}

const std::vector<AbiChecker>& abi_checkers() {
    static const std::vector<AbiChecker> kCheckers = {abi_libabigail(), abi_compliance_checker()};
    return kCheckers;
}

std::string abi_missing(const AbiChecker& c) {
    for (const char* const program : c.programs)
        if (program_on_path(program).empty()) return program;
    return {};
}

bool abi_reads(const BinFile& f) { return f.elf && f.elf->type() >= 1 && f.elf->type() <= 3; }  // (an object, a program, a shared library or one placed as such)

// ---------------------------------------------------------------- words

std::string abi_in_bytes(std::string_view line) {
    static constexpr std::string_view kBits = " (in bits)";
    std::string s(line);
    const size_t unit = s.find(kBits);
    if (unit == std::string::npos) return s;
    // The numbers before it: "from A to B", or "offset A".
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    std::vector<std::pair<size_t, u64>> numbers;  // (where each starts)
    size_t at = unit;
    for (int i = 0; i < 2; ++i) {
        size_t from = at;
        while (from > 0 && digit(s[from - 1])) --from;
        if (from == at || at - from > 18) break;
        numbers.emplace_back(from, std::strtoull(s.c_str() + from, nullptr, 10));
        if (from < 4 || std::string_view(s).substr(from - 4, 4) != " to ") break;
        at = from - 4;
    }
    if (numbers.empty() || std::ranges::any_of(numbers, [](const auto& n) { return n.second % 8; })) {
        s.replace(unit, kBits.size(), " bits");
        return s;
    }
    s.replace(unit, kBits.size(), numbers[0].second == 8 ? " byte" : " bytes");
    for (const auto& [from, n] : numbers) {
        size_t end = from;
        while (end < s.size() && digit(s[end])) ++end;
        s.replace(from, end - from, std::to_string(n / 8));
    }
    return s;
}

std::string_view abi_bare_type(std::string_view name) {
    for (const std::string_view word : {"struct ", "class ", "union ", "enum ", "typedef "})
        if (name.starts_with(word)) return name.substr(word.size());
    return name;
}

AbiChange& abi_change_of(AbiReport* r, AbiChange::What what, const std::string& name, const std::string& symbol) {
    for (AbiChange& c : r->changes)
        if (c.what == what && (symbol.empty() ? abi_bare_type(c.name) == abi_bare_type(name) : c.symbol == symbol)) return c;
    r->changes.push_back({what, AbiChange::kChanged, AbiVerdict::kHarmless, name, symbol, {}, {}, {}, {}});
    return r->changes.back();
}

void abi_sort(AbiReport* r) {
    std::ranges::stable_sort(r->changes, {}, [](const AbiChange& c) { return std::tuple(c.verdict, c.how, c.what, abi_bare_type(c.name)); });
}

std::string abi_summary(const AbiReport& r) {
    if (r.changes.empty()) return "no difference";
    std::string out;
    const auto say = [&](size_t n, const std::string& words) {
        if (n) out += (out.empty() ? "" : ", ") + std::to_string(n) + " " + words;
    };
    const size_t breaks = r.count(AbiVerdict::kBreaks);
    say(breaks, breaks == 1 ? "breaks" : "break");
    say(r.count(AbiVerdict::kMayBreak), "may break");
    say(r.count(AbiVerdict::kHarmless), "harmless");
    return out;
}

std::vector<BuildProblem> abi_problems(const AbiReport& r, const std::string& older) {
    std::vector<BuildProblem> out;
    for (const AbiChange& c : r.changes) {
        if (c.verdict == AbiVerdict::kHarmless) continue;
        const AbiPlace& at = c.now.file.empty() ? c.was : c.now;
        if (at.file.empty()) continue;
        BuildProblem p;
        p.path = at.file, p.line = std::max(at.line, 1u);
        p.severity = c.verdict == AbiVerdict::kBreaks ? 1 : 2;
        p.message = std::string(p.severity == 1 ? "ABI break: " : "ABI may break: ") + c.name;
        if (c.how == AbiChange::kRemoved) p.message += " was removed (" + older + " has it here)";
        else if (!c.details.empty()) p.message += ": " + c.details.front() + (c.details.size() > 1 ? ", and " + std::to_string(c.details.size() - 1) + " more" : "");
        for (size_t i = 1; i < c.details.size() && i < 20; ++i) p.notes.push_back({{}, 0, 0, c.details[i]});
        if (!c.users.empty()) p.notes.push_back({{}, 0, 0, "used by " + c.users.front() + (c.users.size() > 1 ? " and " + std::to_string(c.users.size() - 1) + " more" : "")});
        if (!c.now.file.empty() && !c.was.file.empty() && c.was.file != c.now.file) p.notes.push_back({c.was.file, c.was.line, 0, "as " + older + " has it"});
        out.push_back(std::move(p));
    }
    return out;
}

// ---------------------------------------------------------------- the check

namespace {

namespace fs = std::filesystem;

constexpr u64 kMostDump = u64{2} << 30;

// Files of its own, gone with it.
struct Folder {
    std::string path;
    explicit Folder(const std::string& in) : path(in + "/abi-XXXXXX") {
        if (!::mkdtemp(path.data())) path.clear();
    }
    ~Folder() {
        std::error_code e;
        if (!path.empty()) fs::remove_all(path, e);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
};

// What a checker said went wrong: its line that says ERROR, else its last.
std::string said(std::string_view out) {
    std::string_view last;
    for (std::string_view l : str_split(out, '\n')) {
        l = str_trim(l);
        if (l.starts_with("ERROR: ")) return std::string(l.substr(7));
        if (!l.empty()) last = l;
    }
    return std::string(last);
}

// A build's places made whole paths: a bare name by the debug information
// (a function's own address, then the one source of that name), else looked
// for in its folder.
class Finder {
public:
    explicit Finder(const AbiSide& side) : side_(side) {
        if (side.file && side.file->elf) source_ = std::make_unique<AddrSource>(side.file->elf);
    }
    AbiPlace whole(AbiPlace p, const std::string& symbol) {
        p = found(std::move(p), symbol);
        for (const std::string& in : side_.built_in)
            if (p.file.size() > in.size() + 1 && p.file.starts_with(in) && p.file[in.size()] == '/') {
                const auto [it, fresh] = was_.try_emplace(p.file);
                if (const std::string at = side_.root + p.file.substr(in.size()); fresh) it->second = fs_kind(at) == 1 ? at : p.file;
                p.file = it->second;
                break;
            }
        return p;
    }

private:
    AbiPlace found(AbiPlace p, const std::string& symbol) {
        if (p.file.empty() || p.file.starts_with('/')) return p;
        if (const std::string at = side_.root + "/" + p.file; !side_.root.empty() && fs_kind(at) == 1) return p.file = at, p;
        const std::string base(path_base(p.file));
        if (source_ && !symbol.empty()) {
            for (const BinSymbol& s : side_.file->symbols) {
                if (s.needed || s.name != symbol) continue;
                const std::vector<SourceFrame> frames = source_->lookup(s.addr);
                if (!frames.empty() && path_base(frames.back().path) == base && fs_kind(frames.back().path) == 1) return p.file = frames.back().path, p;
                break;
            }
        }
        const auto [it, fresh] = found_.try_emplace(p.file);
        if (fresh) it->second = look(base);
        p.file = it->second.empty() ? p.file : it->second;
        return p;
    }

    std::string look(const std::string& base) {
        if (source_)
            for (const std::string& f : source_->files())
                if (path_base(f) == base && fs_kind(f) == 1) return f;
        if (side_.root.empty()) return {};
        for (const std::string& f : files_under(side_.root, {base}, 6, 200))
            if (path_base(f) == base) return f;
        return {};
    }
    const AbiSide& side_;
    std::unique_ptr<AddrSource> source_;
    std::unordered_map<std::string, std::string> found_, was_;
};

std::string soname(const BinFile& f) {
    for (const auto& [k, v] : f.notes)
        if (k == "known as") return v;
    return {};
}

bool has_debug(const BinFile& f) { return f.elf && (f.elf->section(".debug_info") || f.elf->section(".zdebug_info")); }

}  // namespace

std::shared_ptr<const AbiReport> abi_check(const AbiChecker& c, const AbiSide& was, const AbiSide& now, const std::string& dir, std::stop_token stop, std::string* why) {
    const AbiSide* const sides[] = {&was, &now};
    for (const AbiSide* s : sides) {
        if (!s->file || !abi_reads(*s->file)) return *why = s->name + " is no ELF program, library or object: the ABI checkers read those", nullptr;
        if (c.wants_debug && !has_debug(*s->file)) return *why = s->name + " has no debug information, which " + c.name + " needs: build it with -g", nullptr;
    }
    if (was.file->machine != now.file->machine) return *why = was.name + " is for " + was.file->machine + " and " + now.name + " for " + now.file->machine + ": nothing built for one runs with the other", nullptr;
    if (const std::string lacks = abi_missing(c); !lacks.empty()) return *why = lacks + " is not installed (" + c.install + ")", nullptr;

    const Folder folder(dir);
    if (folder.path.empty()) return *why = dir + ": " + errno_text(errno), nullptr;
    const auto run = [&](const std::vector<std::string>& argv, std::string* out) {
        ProcessSpec s;
        s.argv = argv, s.cwd = folder.path, s.group = true, s.err = c.says ? Stdio::kPipe : Stdio::kOut;
        std::string err;
        const int status = process_run(std::move(s), out, 0, stop, {}, &err);
        if (status != 0 && str_trim(*out).empty()) *out = err;
        return status;
    };
    // Both written down at once: each is its own work.
    const std::string dumps[] = {folder.path + "/was.dump", folder.path + "/now.dump"};
    std::string words[2];
    {
        std::jthread other = jthread_start([&] { run(c.dump(was.path, dumps[0]), &words[0]); });
        run(c.dump(now.path, dumps[1]), &words[1]);
    }
    if (stop.stop_requested()) return *why = "stopped", nullptr;
    std::string texts[2];
    for (size_t i = 0; i < 2; ++i) {
        std::string err;
        if (fs_kind(dumps[i]) != 1 || !fs_read_whole(dumps[i], &texts[i], &err, kMostDump, stop) || texts[i].empty())
            return *why = std::string(c.programs.front()) + " could not read " + sides[i]->name + (said(words[i]).empty() ? "" : ": " + said(words[i])), nullptr;
    }
    std::string out;
    const std::string report = folder.path + "/report";
    const int status = run(c.compare(dumps[0], dumps[1], report), &out);
    if (stop.stop_requested()) return *why = "stopped", nullptr;
    if (!c.worked(status)) return *why = std::string(c.name) + ": " + (said(out).empty() ? "it ended with " + std::to_string(status) : said(out)), nullptr;
    if (!c.says) {
        out.clear();
        std::string err;
        if (!fs_read_whole(report, &out, &err, kMostDump, stop)) return *why = std::string(c.name) + " wrote no report", nullptr;
    }
    auto r = std::make_shared<AbiReport>();
    r->checker = c.name;
    if (!c.read(out, r.get(), why)) return nullptr;

    // Where each is written, now and then (the names the report leaves out are the newer build's).
    for (const size_t i : {size_t{1}, size_t{0}}) {
        AbiPlaces places;
        c.places(texts[i], &places);
        texts[i].clear(), texts[i].shrink_to_fit();
        Finder find(*sides[i]);
        for (AbiChange& x : r->changes) {
            if (i && x.what != AbiChange::kType && x.symbol.empty()) x.symbol = places.symbol_of(x.name, x.now);
            if (x.how == (i ? AbiChange::kRemoved : AbiChange::kAdded)) continue;
            if (const AbiPlace* const p = places.of(x)) (i ? x.now : x.was) = find.whole(*p, x.symbol);
        }
    }
    // What the two files say themselves, whatever the checker does.
    const std::string before = soname(*was.file), after = soname(*now.file);
    if (before != after) r->notes.push_back("Known as " + (before.empty() ? "nothing" : before) + " before and " + (after.empty() ? "nothing" : after) + " now: programs already built do not load this one");
    else if (!after.empty() && r->count(AbiVerdict::kBreaks)) r->notes.push_back("Still known as " + after + ": programs already built load this one, and break");
    for (const AbiSide* s : sides)
        if (!has_debug(*s->file)) r->notes.push_back(s->name + " has no debug information: only names are compared, not types (build it with -g)");
    abi_sort(r.get());
    return r;
}

}  // namespace blit
