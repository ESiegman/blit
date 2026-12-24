// (linecontend.hpp)
#include "linecontend.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <map>
#include <optional>
#include <set>

#include "addrsrc.hpp"
#include "binfile.hpp"
#include "debuginfo.hpp"
#include "markdown.hpp"

namespace blit {

namespace {

constexpr size_t kLinesMost = 40;    // lines looked into (perf's report has them the most waited for first)
constexpr u32 kDeepMost = 8;         // structs in structs
constexpr u64 kElementsMost = 16;    // of an array, tried for the one that was touched

bool word_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<u8>(c) >= 0x80; }

template <class Fn>
void each_line(std::string_view text, const Fn& fn) {
    for (size_t p = 0; p < text.size();) {
        const size_t nl = std::min(text.find('\n', p), text.size());
        fn(text.substr(p, nl - p));
        p = nl + 1;
    }
}

std::vector<std::string_view> tokens(std::string_view l) {
    std::vector<std::string_view> out;
    for (size_t p = 0; (p = l.find_first_not_of(' ', p)) != std::string_view::npos;) {
        const size_t e = std::min(l.find(' ', p), l.size());
        out.push_back(l.substr(p, e - p));
        p = e;
    }
    return out;
}

u64 number(std::string_view s) { return std::strtoull(std::string(s).c_str(), nullptr, s.starts_with("0x") ? 16 : 10); }
bool digits(std::string_view s) { return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos; }
std::string_view leaf(std::string_view path) { return path.substr(path.rfind('/') + 1); }

// The compiler's and the system's own files: not where a field of the program's is.
bool systems(std::string_view path) {
    for (const char* p : {"/usr/", "/lib/", "/lib64/", "/opt/homebrew/", "/nix/store/"})
        if (path.starts_with(p) && !path.starts_with("/usr/src/") && !path.starts_with("/usr/local/")) return true;
    return path.find("/include/c++/") != std::string_view::npos || path.find("/lib/gcc/") != std::string_view::npos;
}

// "produce(long)" and "net::Ring<int>::push(int&&)": "produce()", "net::Ring<int>::push()".
std::string call(std::string_view f) {
    int deep = 0;
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] == '<') ++deep;
        else if (f[i] == '>' && deep) --deep;
        else if (f[i] == '(' && !deep && i && !f.substr(i).starts_with("(anonymous")) return std::string(f.substr(0, i)) + "()";
    }
    return std::string(f) + "()";
}

std::string times(u64 n) { return n == 1 ? "once" : std::to_string(n) + " times"; }
std::string counted(u64 n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

}  // namespace

// ---------------------------------------------------------------- perf's words

std::string contend_script(const std::string& program, const std::string& args) {
    return "if ! command -v perf >/dev/null 2>&1; then echo 'blit: no perf'; exit 0; fi; f=$(mktemp) && e=$(mktemp) && LC_ALL=C perf c2c record -o \"$f\" -- " + program + (args.empty() ? "" : " " + args) +
           " >/dev/null 2>\"$e\"; echo \"blit: status $?\"; head -n 8 \"$e\" | sed 's/^/blit: err /'; if [ -s \"$f\" ]; then "
           // (Where the program and its libraries were loaded: a line each.)
           "echo 'blit: maps'; perf script -i \"$f\" --show-mmap-events -F comm 2>/dev/null | grep PERF_RECORD_MMAP | grep / | sort -u; "
           "echo 'blit: report'; LC_ALL=C perf c2c report -i \"$f\" --stdio --full-symbols 2>\"$e\"; head -n 4 \"$e\" | sed 's/^/blit: err /'; fi; rm -f \"$f\" \"$e\" \"$f.old\"";
}

ContendRun contend_read(std::string_view text) {
    ContendRun run;
    std::vector<std::string> said;
    std::vector<double> columns;  // (the line's counts, which its rows are shares of)
    bool table = false, events = false, ran = false;
    each_line(text, [&](std::string_view l) {
        if (l == "blit: no perf") run.error = "perf is not installed";
        if (l.starts_with("blit: err ")) return said.emplace_back(l.substr(10)), void();
        if (l == "blit: report") ran = true;
        if (const size_t m = l.find("PERF_RECORD_MMAP"); m != std::string_view::npos) {
            // "ring PERF_RECORD_MMAP2 4242/4242: [0x401000(0x1000) @ 0x1000 fe:00 884777 0]: r-xp /srv/c2c/ring"
            const size_t open = l.find("[0x", m), size = l.find("(0x", m), from = l.find("@ ", m), close = l.find("]: ", m), path = close == std::string_view::npos ? close : l.find(" /", close + 3);
            if (open == std::string_view::npos || size == std::string_view::npos || from == std::string_view::npos || path == std::string_view::npos) return;
            ContendMap map{number(l.substr(open + 1, size - open - 1)), number(l.substr(size + 1, l.find(')', size) - size - 1)), number(l.substr(from + 2, l.find(' ', from + 2) - from - 2)), std::string(l.substr(close + 3, path - close - 3)), std::string(l.substr(path + 1))};
            if (std::ranges::none_of(run.maps, [&](const ContendMap& o) { return o.lo == map.lo && o.path == map.path; })) run.maps.push_back(std::move(map));
            return;
        }
        if (l.starts_with("  Events ")) events = true;
        else if (!l.starts_with("       ") || l.find(" : ") == std::string_view::npos) events = false;
        if (events) run.counted += (run.counted.empty() ? "" : ", ") + std::string(l.substr(l.find(" : ") + 3));
        if (l.find("Shared Cache Line Distribution Pareto") != std::string_view::npos) table = true;
        if (!table || l.starts_with("#")) return;
        const std::vector<std::string_view> w = tokens(l);
        if (w.size() > 4 && w.back().starts_with("0x") && std::ranges::all_of(w.begin(), w.end() - 1, digits)) {  // a line's own: its number, its counts, its address
            columns.clear();
            for (size_t i = 1; i + 1 < w.size(); ++i) columns.push_back(static_cast<double>(number(w[i])));
            ContendLine& to = run.lines.emplace_back();
            to.address = number(w.back());
            to.remote = static_cast<u64>(columns[0]), to.local = static_cast<u64>(columns[1]);
            for (size_t i = 2; i < columns.size(); ++i) to.stores += static_cast<u64>(columns[i]);
            return;
        }
        if (run.lines.empty() || w.size() < columns.size() + 5 || !w[0].ends_with('%')) return;
        // Its shares, the place in the line, whatever this perf has between, the code's address, numbers; then the symbol and after it.
        ContendAccess a;
        double waits = 0, stores = 0;
        size_t i = 0;
        for (; i < columns.size() && w[i].ends_with('%'); ++i) (i < 2 ? waits : stores) += columns[i] * std::strtod(std::string(w[i]).c_str(), nullptr) / 100;
        if (i != columns.size() || !w[i].starts_with("0x")) return;
        a.offset = number(w[i]);
        while (++i < w.size() && !w[i].starts_with("0x")) {}
        if (i >= w.size()) return;
        a.code = number(w[i]);
        while (i + 1 < w.size() && digits(w[i + 1])) ++i;
        a.cpus = static_cast<u32>(number(w[i]));
        a.waits = static_cast<u64>(std::llround(waits)), a.stores = static_cast<u64>(std::llround(stores));
        if (i + 1 < w.size()) {
            std::string_view rest = l.substr(static_cast<size_t>(w[i + 1].data() - l.data()));
            if (rest.starts_with('[') && rest.size() > 4) rest.remove_prefix(4);  // ("[.] ", "[k] ")
            std::vector<std::string> parts;
            for (size_t p = 0; p < rest.size();) {
                const size_t e = std::min(rest.find("  ", p), rest.size());
                parts.emplace_back(rest.substr(p, e - p));
                p = std::min(rest.find_first_not_of(' ', e), rest.size());
            }
            if (!parts.empty()) a.symbol = parts[0];
            if (parts.size() > 1) a.object = parts[1];
            if (parts.size() > 3)
                for (size_t k = 3; k < parts.size(); ++k) a.nodes += (k > 3 ? " " : "") + parts[k];
        }
        run.lines.back().at.push_back(std::move(a));
    });
    std::ranges::stable_sort(run.lines, std::greater<>(), &ContendLine::waits);
    std::erase_if(run.lines, [](const ContendLine& l) { return !l.waits(); });
    if (run.error.empty() && !table) {
        for (const std::string& s : said)
            if (s.find("no PMU supports the memory events") != std::string::npos || s.find("emory events not supported") != std::string::npos || s.find("not supported") != std::string::npos)
                run.error = "this machine does not sample memory accesses (Intel's and AMD's CPUs do, and Arm's that have SPE; a virtual machine often does not)";
        for (const std::string& s : said)
            if (run.error.empty() && (s.find("aranoid") != std::string::npos || s.find("ermission") != std::string::npos)) run.error = s;
        if (run.error.empty()) run.error = !said.empty() ? said[0] : ran ? "perf gave no report" : "nothing was recorded";
    }
    return run;
}

std::vector<std::string> contend_modules(const ContendRun& run) {
    std::vector<std::string> out;
    for (const ContendMap& m : run.maps) {
        if (systems(m.path) || std::ranges::find(out, m.path) != out.end()) continue;
        if (std::ranges::any_of(run.lines, [&](const ContendLine& l) {
                return (l.address >= m.lo && l.address < m.lo + m.size) || std::ranges::any_of(l.at, [&](const ContendAccess& a) { return a.object == leaf(m.path) || (a.code >= m.lo && a.code < m.lo + m.size); });
            }))
            out.push_back(m.path);
    }
    return out;
}

// ---------------------------------------------------------------- the fields

namespace {

// A member of a record as it lies in it, those of its bases and of the structs in it too.
struct Place {
    std::string name, leaf, type;  // "ring.head", "head"
    u64 at = 0, size = 0, each = 0;
    std::string path;
    u32 line = 0;
};

struct Record {
    const DebugInfo* info = nullptr;
    const DebugType* type = nullptr;
    u64 align = 1;
    std::vector<Place> places;
};

// What one module's debug information says of its types, by their names.
class Types {
public:
    explicit Types(const DebugInfo* info) : info_(info) {
        for (const DebugType& t : info->types())
            if ((t.kind == DebugType::kStruct || t.kind == DebugType::kClass || t.kind == DebugType::kUnion) && !t.declared && t.size) by_name_.try_emplace(t.name, &t);
    }
    const DebugInfo& info() const { return *info_; }
    bool ours(const DebugType& t) const {
        const std::string path = info_->path(t.unit, t.file);
        return !path.empty() && !systems(path);
    }
    // The struct a type's words are ("const net::Counts"), and an array's element.
    const DebugType* record(std::string_view words, u64* elements) const {
        *elements = 0;
        for (size_t b = words.rfind('['); words.ends_with(']') && b != std::string_view::npos; b = words.rfind('[')) {
            *elements = std::max<u64>(1, *elements) * number(words.substr(b + 1, words.size() - b - 2));
            words = words.substr(0, b);
            while (words.ends_with(' ')) words.remove_suffix(1);
        }
        for (const std::string_view q : {"const ", "volatile "})
            if (words.starts_with(q)) words.remove_prefix(q.size());
        const auto it = by_name_.find(words);
        return it == by_name_.end() ? nullptr : it->second;
    }
    const std::map<std::string, const DebugType*, std::less<>>& all() const { return by_name_; }

    // Its members, and those of what lies in it whole (an array's as one).
    void places(const DebugType& t, u64 at, const std::string& before, u32 deep, std::vector<Place>* out) const {
        for (const DebugMember& m : info_->members(t)) {
            if (m.kind == DebugMember::kBase) {
                if (const DebugType* b = info_->type_at(m.of); b && deep < kDeepMost && ours(*b)) places(*b, at + m.at, before, deep + 1, out);
                continue;
            }
            if (m.kind != DebugMember::kMember || !m.size) continue;
            u64 n = 0;
            const DebugType* const in = record(m.type, &n);
            const bool own = in && !n && deep < kDeepMost && ours(*in);
            if (m.name.empty()) {  // (a union or a struct with no name: its members are its owner's)
                if (const DebugType* u = info_->type_at(m.of); u && deep < kDeepMost) places(*u, at + m.at, before, deep + 1, out);
                continue;
            }
            const std::string path = info_->path(t.unit, m.file ? m.file : t.file);
            const u64 many = n ? n : elements(m.type);
            Place p{before + m.name, m.name, m.type, at + m.at, m.size, many && m.size % many == 0 ? m.size / many : 0, path, m.line};
            if (std::ranges::none_of(*out, [&](const Place& o) { return o.at == p.at && o.name == p.name; })) out->push_back(p);
            if (own) places(*in, at + m.at, before + m.name + ".", deep + 1, out);
        }
    }

    // The field at a place of a record: the deepest that is the program's own; "ring.head", "each[2]".
    std::optional<Place> find(const DebugType& t, u64 offset, u32 deep = 0) const {
        std::vector<Place> all;
        places(t, 0, "", 0, &all);
        const Place* best = nullptr;
        for (const Place& p : all)
            if (offset >= p.at && offset < p.at + p.size && (!best || p.size <= best->size)) best = &p;
        if (!best) return {};
        Place out = *best;
        const u64 in = offset - best->at;
        if (best->each) {
            const u64 k = in / best->each;
            out.name += "[" + std::to_string(k) + "]";
            u64 n = 0;
            const DebugType* const of = record(best->type, &n);
            if (of && deep < kDeepMost && ours(*of))
                if (std::optional<Place> inner = find(*of, in % best->each, deep + 1)) {
                    inner->name = out.name + "." + inner->name;
                    return inner;
                }
        }
        return out;
    }

private:
    static u64 elements(std::string_view type) {
        u64 n = 0;
        for (size_t b = type.rfind('['); type.ends_with(']') && b != std::string_view::npos; b = type.rfind('[')) {
            n = std::max<u64>(1, n) * number(type.substr(b + 1, type.size() - b - 2));
            type = type.substr(0, b);
        }
        return n;
    }
    const DebugInfo* info_;
    std::map<std::string, const DebugType*, std::less<>> by_name_;
};

void add_words(std::string_view text, std::set<std::string, std::less<>>* to) {
    for (size_t p = 0; p < text.size();) {
        size_t e = p;
        while (e < text.size() && word_char(text[e])) ++e;
        if (e > p) to->emplace(text.substr(p, e - p));
        p = e + 1;
    }
}

// Where a module was loaded: what to take from an address there for its own.
struct Loaded {
    const ContendModule* module = nullptr;
    std::shared_ptr<Types> types;
    u64 bias = 0;
    std::vector<ContendMap> maps;
    u64 lo = 0, hi = 0;  // its whole room, with what is only zeros
};

std::vector<Loaded> loaded(const ContendRun& run, const std::vector<ContendModule>& modules) {
    std::vector<Loaded> out;
    for (const ContendModule& m : modules) {
        if (!m.info || !m.code) continue;
        Loaded l;
        l.module = &m;
        for (const ContendMap& at : run.maps)
            if (at.path == m.path) l.maps.push_back(at);
        const BinFile& f = m.info->file();
        bool known = false;
        for (const ContendMap& at : l.maps)
            for (const BinSegment& s : f.segments) {
                if (s.bytes.empty() || !f.bytes) continue;
                const u64 from = static_cast<u64>(s.bytes.data() - f.bytes->data());  // (where it is in the file)
                if (known || at.offset + at.size <= from || at.offset >= from + s.bytes.size() || (s.addr - from) % 4096 != 0) continue;
                if ((at.flags.find('x') != std::string::npos) != (s.flags.find('X') != std::string::npos)) continue;  // (several may be of one page of the file)
                l.bias = at.lo - (at.offset + (s.addr - from));
                known = true;
            }
        if (!known) continue;
        l.lo = ~u64{0};
        for (const BinSegment& s : f.segments)
            if (s.size && s.name == "LOAD") l.lo = std::min(l.lo, s.addr + l.bias), l.hi = std::max(l.hi, s.addr + s.size + l.bias);
        l.types = std::make_shared<Types>(m.info.get());
        out.push_back(std::move(l));
    }
    return out;
}

struct Touch {  // an access, with what its source says
    const ContendAccess* a = nullptr;
    std::string function, path;  // the program's own code nearest to it
    u32 line = 0;
    std::vector<std::set<std::string, std::less<>>> names;  // of each of its frames, the innermost first
    std::set<std::string, std::less<>> types;               // the words of the types of what those lines name
    // How sure its source is of a name: 2 the line itself, 1 one it was inlined into.
    int says(std::string_view name) const {
        for (size_t i = 0; i < names.size(); ++i)
            if (names[i].contains(name)) return i ? 1 : 2;
        return 0;
    }
};

struct Fit {
    const Loaded* in = nullptr;
    const DebugType* type = nullptr;
    u64 base = 0;
    double score = 0;
};

}  // namespace

Contended contend_fields(const ContendRun& run, const std::vector<ContendModule>& modules, const ContendText& text) {
    Contended out;
    const std::vector<Loaded> mods = loaded(run, modules);
    const size_t lines = std::min(run.lines.size(), kLinesMost);
    out.doubt.resize(lines);

    std::map<std::string, std::string> sources;
    const auto source = [&](const std::string& path) -> const std::string& {
        const auto [it, fresh] = sources.try_emplace(path);
        if (fresh) it->second = text(path);
        return it->second;
    };
    const auto names_at = [&](const std::string& path, u32 line) {
        std::set<std::string, std::less<>> names;
        u32 n = 0;
        each_line(source(path), [&](std::string_view l) {
            if (++n == line) add_words(l, &names);
        });
        return names;
    };

    // The fields by their names: whose they may be.
    struct Named {
        const Loaded* in;
        const DebugType* type;
        u64 align;
        Place place;
    };
    std::multimap<std::string, Named, std::less<>> named;
    bool indexed = false;
    const auto index = [&] {
        if (indexed) return;
        indexed = true;
        for (const Loaded& l : mods)
            for (const auto& [name, t] : l.types->all()) {
                if (!l.types->ours(*t)) continue;
                std::vector<Place> places;
                l.types->places(*t, 0, "", 0, &places);
                const u64 align = std::max<u64>(1, l.types->info().align_of(*t));
                for (Place& p : places) {
                    std::string key = p.leaf;
                    named.emplace(std::move(key), Named{&l, t, align, std::move(p)});
                }
            }
    };

    for (size_t li = 0; li < lines; ++li) {
        const ContendLine& line = run.lines[li];
        std::vector<Touch> touches;
        for (const ContendAccess& a : line.at) {
            Touch t;
            t.a = &a;
            t.function = a.symbol;
            for (const Loaded& m : mods) {
                if (std::ranges::none_of(m.maps, [&](const ContendMap& at) { return a.code >= at.lo && a.code < at.lo + at.size; })) continue;
                const u64 own = a.code - m.bias;
                for (const SourceFrame& f : m.module->code->lookup(own)) {
                    if (f.path.empty() || !f.line || systems(f.path)) continue;
                    if (t.path.empty()) t.function = f.function, t.path = f.path, t.line = f.line;
                    t.names.push_back(names_at(f.path, f.line));
                }
                const auto named_there = [&](std::string_view n) { return n == "this" || t.says(n); };
                for (const DebugFunction& f : m.types->info().functions())
                    if (own >= f.addr && own < f.addr + f.size)
                        for (const DebugLocal& l : m.types->info().locals(f))
                            if (l.kind != DebugLocal::kInlined && named_there(l.name)) add_words(l.type, &t.types);
                for (const DebugVariable& v : m.types->info().variables())
                    if (named_there(v.name)) add_words(m.types->info().type_of(v.entry), &t.types);
                break;
            }
            touches.push_back(std::move(t));
        }

        const size_t first = out.fields.size();
        const auto put = [&](const Touch& t, const std::string& of, const Place& p) {
            const auto it = std::find_if(out.fields.begin() + static_cast<std::ptrdiff_t>(first), out.fields.end(), [&](const ContendField& f) { return f.of == of && f.name == p.name; });
            ContendField& f = it != out.fields.end() ? *it : out.fields.emplace_back();
            if (f.name.empty()) f.line = li, f.of = of, f.name = p.name, f.path = p.path, f.at = p.line, f.offset = t.a->offset;
            f.offset = std::min(f.offset, t.a->offset);
            f.waits += t.a->waits, f.stores += t.a->stores;
            const auto w = std::ranges::find_if(f.who, [&](const ContendWho& o) { return o.function == t.function && o.path == t.path && o.line == t.line; });
            ContendWho& who = w != f.who.end() ? *w : f.who.emplace_back(ContendWho{t.function, t.path, t.line});
            who.waits += t.a->waits, who.stores += t.a->stores, who.cpus = std::max(who.cpus, t.a->cpus);
        };

        // A variable's: its address says so.
        std::vector<const Touch*> left;
        for (const Touch& t : touches) {
            const u64 at = line.address + t.a->offset;
            bool found = false;
            for (const Loaded& m : mods) {
                if (at < m.lo || at >= m.hi) continue;
                const DebugInfo& info = m.types->info();
                for (const DebugVariable& v : info.variables()) {
                    const u64 own = at - m.bias;
                    if (v.thread || own < v.addr || (own - v.addr) >= std::max<u64>(1, info.size_of(v.entry))) continue;
                    Place p{v.name, v.name, info.type_of(v.entry), 0, info.size_of(v.entry), 0, info.path(v.unit, v.file), v.line};
                    u64 n = 0;
                    const DebugType* const type = m.types->record(p.type, &n);
                    u64 in = own - v.addr;
                    if (n && p.size % n == 0) p.name += "[" + std::to_string(in / (p.size / n)) + "]", in %= p.size / n;
                    std::string of;
                    if (type && m.types->ours(*type))
                        if (const std::optional<Place> f = m.types->find(*type, in)) of = type->name, p.name += "." + f->name, p.path = f->path, p.line = f->line;
                    put(t, of, p);
                    found = true;
                    break;
                }
                if (found) break;
            }
            if (!found) left.push_back(&t);
        }

        // What was allocated: the record whose fields are, there, those the source names. (More than one may lie on a line.)
        index();
        for (int round = 0; round < 4 && !left.empty(); ++round) {
            std::vector<Fit> fits;
            std::set<std::pair<const DebugType*, u64>> tried;
            for (const Touch* t : left) {
                const u64 at = line.address + t->a->offset;
                for (const auto& names : t->names)
                    for (const std::string& name : names)
                        for (auto [it, end] = named.equal_range(name); it != end; ++it) {
                            const Named& f = it->second;
                            const u64 n = f.place.each ? std::min(kElementsMost, f.place.size / f.place.each) : 1;
                            for (u64 k = 0; k < n; ++k) {
                                const u64 back = f.place.at + k * f.place.each;
                                if (back > at || (at - back) % f.align != 0 || !tried.emplace(f.type, at - back).second) continue;
                                fits.push_back({f.in, f.type, at - back, 0});
                            }
                        }
            }
            std::map<const DebugType*, std::vector<Place>> places;
            for (Fit& f : fits) {
                std::vector<Place>& its = places[f.type];
                if (its.empty()) f.in->types->places(*f.type, 0, "", 0, &its);
                for (const Touch* t : left) {
                    const u64 at = line.address + t->a->offset;
                    if (at < f.base || at >= f.base + f.type->size) continue;
                    int says = 0;
                    for (const Place& p : its)
                        if (at - f.base >= p.at && at - f.base < p.at + p.size && (p.each ? (at - f.base - p.at) % p.each == 0 : at - f.base == p.at)) says = std::max(says, t->says(p.leaf));
                    f.score += says ? says : -0.5;
                }
            }
            double best = 0;
            for (const Fit& f : fits) best = std::max(best, f.score);
            if (best <= 0) break;
            std::erase_if(fits, [&](const Fit& f) { return f.score < best - 1e-9; });
            // Those that say the same of each access are one answer (a struct, and one it lies in): the smallest gives it.
            const auto answer = [&](const Fit& f) {
                std::string s;
                for (const Touch* t : left) {
                    const u64 at = line.address + t->a->offset;
                    const std::optional<Place> p = at >= f.base && at < f.base + f.type->size ? f.in->types->find(*f.type, at - f.base) : std::nullopt;
                    s += p ? p->path + ":" + std::to_string(p->line) + ";" : ";";
                }
                return s;
            };
            std::ranges::stable_sort(fits, {}, [](const Fit& f) { return f.type->size; });
            std::vector<std::pair<std::string, Fit>> answers;
            for (const Fit& f : fits) {
                std::string s = answer(f);
                if (std::ranges::none_of(answers, [&](const auto& a) { return a.first == s; })) answers.emplace_back(std::move(s), f);
            }
            // Of several, the one of the type that those lines' variables and members are; else the one that the files which touch it speak of.
            const auto keep_most = [&](const std::function<size_t(const Fit&)>& score) {
                if (answers.size() < 2) return;
                std::vector<size_t> of;
                for (const auto& [s, f] : answers) of.push_back(score(f));
                const size_t most = std::ranges::max(of);
                std::vector<std::pair<std::string, Fit>> kept;
                for (size_t i = 0; i < answers.size(); ++i)
                    if (of[i] == most) kept.push_back(answers[i]);
                answers = std::move(kept);
            };
            const auto word_of = [](const Fit& f) {
                std::string_view word = f.type->name;
                word = word.substr(0, word.find('<'));
                if (const size_t c = word.rfind("::"); c != std::string_view::npos) word.remove_prefix(c + 2);
                return word;
            };
            keep_most([&](const Fit& f) {
                size_t n = 0;
                for (const Touch* t : left) {
                    bool of = t->types.contains(word_of(f));
                    for (const auto& names : t->names)
                        for (const std::string& name : names)
                            for (auto [it, end] = named.equal_range(name); it != end && !of; ++it) {
                                std::set<std::string, std::less<>> words;
                                add_words(it->second.place.type, &words);
                                of = words.contains(word_of(f));
                            }
                    n += of;
                }
                return n;
            });
            keep_most([&](const Fit& f) {
                std::set<std::string> seen;
                for (const Touch* t : left) {
                    std::set<std::string, std::less<>> words;
                    if (!t->path.empty() && seen.insert(t->path).second) add_words(source(t->path), &words);
                    if (words.contains(word_of(f))) return size_t{1};
                }
                return size_t{0};
            });
            if (answers.size() > 1) {
                std::string& doubt = out.doubt[li];
                std::set<std::string> said;
                for (size_t i = 0; i < answers.size() && said.size() < 4; ++i)
                    if (said.insert(answers[i].second.type->name).second) doubt += (doubt.empty() ? "" : " or ") + answers[i].second.type->name;
                break;
            }
            const Fit& f = answers[0].second;
            std::vector<const Touch*> rest;
            for (const Touch* t : left) {
                const u64 at = line.address + t->a->offset;
                const std::optional<Place> p = at >= f.base && at < f.base + f.type->size ? f.in->types->find(*f.type, at - f.base) : std::nullopt;
                if (p) put(*t, f.type->name, *p);
                else rest.push_back(t);
            }
            if (rest.size() == left.size()) break;
            left = std::move(rest);
        }
        for (const Touch* t : left) {
            Place p;
            p.name = std::format("+0x{:x}", t->a->offset);
            put(*t, "", p);
        }
        std::sort(out.fields.begin() + static_cast<std::ptrdiff_t>(first), out.fields.end(), [](const ContendField& a, const ContendField& b) { return a.offset < b.offset; });
    }
    return out;
}

// ---------------------------------------------------------------- said

namespace {

std::string writers(const ContendField& f, bool write) {
    std::string out;
    std::set<std::string> seen;
    for (const ContendWho& w : f.who)
        if ((write ? w.stores : w.waits) && !w.function.empty() && seen.insert(call(w.function)).second && seen.size() < 4) out += (out.empty() ? "" : ", ") + call(w.function);
    return out;
}

}  // namespace

std::string contend_words(const Contended& c, size_t field) {
    const ContendField& f = c.fields[field];
    std::string s = f.waits ? "waited for " + times(f.waits) + " in this run" : "written " + times(f.stores) + " (sampled)";
    // Who else is on its line: what others write there makes it wait too.
    std::string with;
    int n = 0;
    for (const ContendField& o : c.fields) {
        if (o.line != f.line || &o == &f || (!o.stores && !o.waits)) continue;
        if (++n > 3) continue;
        const std::string by = writers(o, true);
        with += (with.empty() ? "" : "; ") + (o.of == f.of || o.of.empty() ? o.name : o.of + "::" + o.name) + (by.empty() ? "" : ", which " + by + (by.find(", ") == std::string::npos ? " writes" : " write"));
    }
    if (!with.empty()) s += ": on one cache line with " + with + (n > 3 ? "; and " + std::to_string(n - 3) + " more" : "");
    else if (const std::string by = writers(f, true); !by.empty()) s += ": several CPUs use it, written by " + by;
    return s;
}

std::string contend_markdown(const ContendRun& run, const Contended& c, const std::string& program) {
    std::string md = "# Contended cache lines: " + program + "\n\n";
    if (!run.error.empty()) return md + "Not counted: " + run.error + ".\n";
    if (run.lines.empty()) return md + "No cache line was seen going from one CPU's cache to another's: nothing here is held up by it.\n";
    u64 all = 0;
    for (const ContendLine& l : run.lines) all += l.waits();
    md += counted(run.lines.size(), "cache line was", "cache lines were") + " fetched from another CPU's cache after that CPU had changed " + (run.lines.size() == 1 ? "it" : "them") + ", " + counted(all, "time", "times") +
          " in what was sampled" + (run.counted.empty() ? "" : " (`" + run.counted + "`)") + ".\n\n";
    for (size_t i = 0; i < std::min(run.lines.size(), c.doubt.size()); ++i) {
        const ContendLine& l = run.lines[i];
        std::set<std::string> names;
        for (const ContendField& f : c.fields)
            if (f.line == i && !f.of.empty()) names.insert(f.of);
        std::string of;
        for (const std::string& n : names) of += (of.empty() ? "" : ", ") + ("`" + n + "`");
        md += std::format("## {}{}\n\n{:.0f}% of the waits: {}{}. {} sampled there.\n\n", of.empty() ? "" : of + ", ", std::format("0x{:x}", l.address), 100.0 * static_cast<double>(l.waits()) / static_cast<double>(std::max<u64>(1, all)),
                          std::to_string(l.waits()), l.remote ? ", " + std::to_string(l.remote) + " of them for another package's or node's cache" : "", counted(l.stores, "write", "writes"));
        md += "| Byte | Field | Waited for | Written | By |\n|---:|---|---:|---:|---|\n";
        size_t used = 0;
        for (const ContendField& f : c.fields) {
            if (f.line != i) continue;
            ++used;
            std::string by;
            for (const ContendWho& w : f.who) {
                const std::string what = w.waits && w.stores ? "reads, writes" : w.stores ? "writes" : w.waits ? "reads" : "";
                by += (by.empty() ? "" : ", ") + ("`" + call(w.function) + "`") + (w.path.empty() ? "" : std::format(" [{}:{}]({}#L{})", md_escape(leaf(w.path)), w.line, w.path, w.line)) + (what.empty() ? "" : " " + what);
            }
            const std::string name = f.path.empty() ? "`" + f.name + "`" : std::format("[`{}`]({}#L{})", f.name, f.path, f.at);
            md += std::format("| {} | {} | {} | {} | {} |\n", f.offset, name, f.waits, f.stores, by);
        }
        if (!c.doubt[i].empty()) {
            std::string at;
            for (const ContendField& f : c.fields)
                if (f.line == i && !f.found()) at += (at.empty() ? "`" : ", `") + f.name + "`";
            md += "\nWhat " + at + (at.find(',') == std::string::npos ? " is" : " are") + " in is not certain: " + c.doubt[i] + ".\n";
        }
        else if (std::ranges::any_of(c.fields, [&](const ContendField& f) { return f.line == i && !f.found(); })) md += "\nWhat lies there is not known: no struct has the fields that this source names at that place (or it was built without `-g`).\n";
        if (used > 1) md += "\nDifferent fields on one line: `alignas(64)`, or padding, puts each on its own.\n";
        md += "\n";
    }
    if (run.lines.size() > c.doubt.size()) md += "And " + std::to_string(run.lines.size() - c.doubt.size()) + " lines less waited for.\n";
    return md;
}

}  // namespace blit
