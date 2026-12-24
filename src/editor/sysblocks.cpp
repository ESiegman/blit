#include "sysblocks.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <format>
#include <optional>

namespace blit {

namespace {

constexpr int kFarthest = 10'000;  // cells a block may be from 0, 0
constexpr u32 kWidest = 1u << 24;  // bits

// A line's words: a quoted one (its quotes and \ off), "->", or what is
// between spaces; what is after a # is a comment.
struct Tok {
    std::string text;
    bool quoted = false;
    u64 at = 0, to = 0;  // (its bytes in the text, its quotes too)
};

struct Line {
    u64 at = 0, to = 0;  // (without its line end)
    std::vector<Tok> toks;
    std::string bad;  // (a quote left open)
};

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::vector<Line> lines_of(std::string_view text) {
    std::vector<Line> out;
    for (size_t at = 0; at <= text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        Line l;
        l.at = at, l.to = nl;
        if (l.to > l.at && text[l.to - 1] == '\r') --l.to;
        for (size_t i = at; i < l.to;) {
            if (blank(text[i])) {
                ++i;
                continue;
            }
            if (text[i] == '#') break;
            Tok t;
            t.at = i;
            if (text[i] == '"') {
                t.quoted = true;
                bool shut = false;
                for (++i; i < l.to && !shut; ++i) {
                    if (text[i] == '\\' && i + 1 < l.to) t.text += text[++i];
                    else if (text[i] == '"') shut = true;
                    else t.text += text[i];
                }
                if (!shut) l.bad = "a quote is not closed";
            } else if (text.substr(i, 2) == "->") {
                t.text = "->", i += 2;
            } else {
                while (i < l.to && !blank(text[i]) && text[i] != '"' && text.substr(i, 2) != "->") t.text += text[i++];
            }
            t.to = i;
            l.toks.push_back(std::move(t));
        }
        out.push_back(std::move(l));
        at = nl + 1;
    }
    return out;
}

std::string quoted(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c == '\n' || c == '\r' ? ' ' : c;
    }
    return out + "\"";
}

bool name_ok(std::string_view s) { return !s.empty() && s.find_first_of(" \t\r\n.\"#[]=~") == std::string_view::npos && s.find("->") == std::string_view::npos; }

std::optional<int> number(std::string_view s) {
    int n = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), n);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size() || n < -kFarthest || n > kFarthest) return std::nullopt;
    return n;
}

// "axis[24]"; false: why.
bool type_read(std::string_view s, SysType* out, std::string* why) {
    const size_t open = s.find('[');
    out->name = std::string(s.substr(0, open));
    out->width = 0;
    if (out->name.empty() || out->name.find_first_of("]=\"") != std::string::npos) return *why = "a type is a name, or a name[width]: " + std::string(s), false;
    if (open == std::string_view::npos) return true;
    const std::string_view n = s.substr(open + 1);
    u32 w = 0;
    const auto r = std::from_chars(n.data(), n.data() + n.size(), w);
    if (r.ec != std::errc() || r.ptr + 1 != n.data() + n.size() || *r.ptr != ']' || w == 0 || w > kWidest) return *why = "a width is a number of bits: " + std::string(s), false;
    out->width = w;
    return true;
}

// 0x4000_0000, 4096, 4K, 1M.
std::optional<u64> amount(std::string_view s) {
    std::string n;
    for (const char c : s)
        if (c != '_') n += c;
    int shift = 0;
    if (!n.empty() && !n.starts_with("0x") && !n.starts_with("0X")) {
        const size_t unit = std::string_view("KMGT").find(n.back());
        if (unit != std::string_view::npos) shift = 10 * (static_cast<int>(unit) + 1), n.pop_back();
    }
    const bool hex = n.starts_with("0x") || n.starts_with("0X");
    const char *from = n.data() + (hex ? 2 : 0), *to = n.data() + n.size();
    u64 v = 0;
    const auto r = std::from_chars(from, to, v, hex ? 16 : 10);
    if (r.ec != std::errc() || r.ptr != to || from == to || (shift && v > (~u64{0} >> shift))) return std::nullopt;
    return v << shift;
}

// An address and a size as written, after a port's `at`; false: why.
bool place_read(std::string_view base, std::string_view size, SysPort* p, std::string* why) {
    p->at = std::string(base) + " " + std::string(size);
    const std::optional<u64> b = amount(base), n = amount(size);
    if (!b) return *why = "not an address: " + std::string(base), false;
    if (!n || !std::has_single_bit(*n)) return *why = "a size is a power of two (4K, 64K, 1M): " + std::string(size), false;
    if (*b % *n) return *why = "an address is a multiple of its size: " + sys_address(*b) + " is not one of " + std::string(size), false;
    p->base = *b, p->size = *n;
    return true;
}

std::optional<SysDir> dir_of(std::string_view s) {
    if (s == "in") return SysDir::kIn;
    if (s == "out") return SysDir::kOut;
    if (s == "io") return SysDir::kIo;
    return std::nullopt;
}

const char* dir_name(SysDir d) { return d == SysDir::kIn ? "in" : d == SysDir::kOut ? "out" : "io"; }

std::string type_text(const SysType& t) { return t.name + (t.width ? "[" + std::to_string(t.width) + "]" : ""); }

}  // namespace

bool sys_file(std::string_view path) { return path.ends_with(".blocks"); }

int SysDesign::find(std::string_view block) const {
    for (size_t k = 0; k < blocks.size(); ++k)
        if (blocks[k].name == block) return static_cast<int>(k);
    return -1;
}

SysEnd SysDesign::end(std::string_view dotted) const {
    SysEnd e;
    const size_t dot = dotted.find('.');
    e.block = find(dotted.substr(0, dot));
    if (e.block < 0 || dot == std::string_view::npos) return e;
    const std::vector<SysPort>& ports = blocks[static_cast<size_t>(e.block)].ports;
    for (size_t k = 0; k < ports.size(); ++k)
        if (ports[k].name == dotted.substr(dot + 1)) e.port = static_cast<int>(k);
    return e;
}

const SysFact* SysBlock::fact(std::string_view what) const {
    const auto it = std::ranges::find(facts, what, &SysFact::what);
    return it == facts.end() ? nullptr : &*it;
}

u32 SysBlock::last_line() const {
    u32 last = line;
    for (const SysPort& p : ports) last = std::max(last, p.line);
    for (const SysFact& f : facts) last = std::max(last, f.line);
    return last;
}

bool sys_bridged(std::string_view a, std::string_view b) {
    static constexpr std::string_view kBurst[] = {"axi4", "axi"}, kLite[] = {"axil", "axi4lite", "axilite"};
    auto one = [](std::string_view s) { return std::ranges::contains(kBurst, s) || std::ranges::contains(kLite, s); };
    return one(a) && one(b);
}

std::string sys_address(u64 a) {
    std::string s = a >> 32 ? std::format("{:016x}", a) : std::format("{:08x}", a);
    for (size_t k = s.size(); k > 4;) s.insert(k -= 4, "_");
    return "0x" + s;
}

std::string SysDesign::name(SysEnd e) const {
    if (e.block < 0) return {};
    const SysBlock& b = blocks[static_cast<size_t>(e.block)];
    return e.port < 0 ? b.name : b.name + "." + b.ports[static_cast<size_t>(e.port)].name;
}

namespace {

// What wires [0, before) and the ports themselves say of a wire.
std::string wrong_of(const SysDesign& d, SysEnd from, SysEnd to, size_t before, std::string* mark) {
    const SysPort &a = d.port(from), &b = d.port(to);
    std::string why, brief;
    auto say = [&](const std::string& w, const std::string& m) {
        why += (why.empty() ? "" : "; ") + w;
        if (brief.empty()) brief = m;
    };
    if (from == to) say("a port wired to itself", "to itself");
    else if (a.dir == SysDir::kIn && b.dir == SysDir::kIn) say("both ends are inputs", "in \xE2\x86\x92 in");
    else if (a.dir == SysDir::kOut && b.dir == SysDir::kOut) say("both ends are outputs", "out \xE2\x86\x92 out");
    else if (a.dir == SysDir::kIn || b.dir == SysDir::kOut) say("it runs backwards, from " + std::string(dir_name(a.dir)) + " to " + dir_name(b.dir), "backwards");
    if (!a.is.name.empty() && !b.is.name.empty()) {
        if (a.is.name != b.is.name && !(!b.at.empty() && sys_bridged(a.is.name, b.is.name))) say("types differ, " + type_text(a.is) + " and " + type_text(b.is), a.is.name + " \xE2\x89\xA0 " + b.is.name);
        else if (a.is.width && b.is.width && a.is.width != b.is.width)
            say("widths differ, " + std::to_string(a.is.width) + " and " + std::to_string(b.is.width) + " bits", std::to_string(a.is.width) + " \xE2\x89\xA0 " + std::to_string(b.is.width) + " bits");
    }
    for (size_t k = 0; k < std::min(before, d.wires.size()); ++k) {
        const SysWire& w = d.wires[k];
        if ((w.from == from && w.to == to) || (w.from == to && w.to == from)) {
            say("wired already", "twice");
            break;
        }
        if (w.to == to && b.dir == SysDir::kIn && b.at.empty()) {
            say(d.name(w.from) + " drives " + d.name(to) + " too", "driven twice");
            break;
        }
    }
    if (mark) *mark = brief;
    return why;
}

}  // namespace

std::string sys_wrong(const SysDesign& d, SysEnd from, SysEnd to, int but, std::string* mark) { return wrong_of(d, from, to, but < 0 ? d.wires.size() : static_cast<size_t>(but), mark); }

namespace {

// The slaves that have some of the same addresses, where one master reaches both.
void clashes(SysDesign* d) {
    struct Slave {
        SysEnd at;
        std::vector<SysEnd> masters;
    };
    std::vector<Slave> all;
    for (const SysWire& w : d->wires) {
        if (d->port(w.to).size == 0) continue;
        auto it = std::ranges::find(all, w.to, &Slave::at);
        if (it == all.end()) it = all.insert(it, {w.to, {}});
        it->masters.push_back(w.from);
    }
    auto port = [&](SysEnd e) -> SysPort& { return d->blocks[static_cast<size_t>(e.block)].ports[static_cast<size_t>(e.port)]; };
    std::ranges::sort(all, {}, [&](const Slave& s) { return port(s.at).line; });
    for (size_t j = 0; j < all.size(); ++j)
        for (size_t i = 0; i < j; ++i) {
            SysPort &a = port(all[i].at), &b = port(all[j].at);
            if (a.base > b.last() || b.base > a.last()) continue;
            if (std::ranges::find_first_of(all[i].masters, all[j].masters) == all[i].masters.end()) continue;
            a.clash = b.clash = true;
            d->mistakes.push_back({b.line, std::format("{}, {} to {}, overlaps {} (line {}), {} to {}", d->name(all[j].at), sys_address(b.base), sys_address(b.last()), d->name(all[i].at), a.line,
                                                       sys_address(a.base), sys_address(a.last()))});
        }
}

}  // namespace

SysDesign sys_read(std::string_view text) {
    SysDesign d;
    const std::vector<Line> lines = lines_of(text);
    auto bad = [&](size_t k, const std::string& why) { d.mistakes.push_back({static_cast<u32>(k + 1), why}); };
    std::vector<size_t> wires;
    int in = -1;  // the block whose ports come (-1: none; -2: one that did not read)
    for (size_t k = 0; k < lines.size(); ++k) {
        const Line& l = lines[k];
        const std::vector<Tok>& t = l.toks;
        if (t.empty()) continue;
        const std::string& word = t[0].text;
        if (!l.bad.empty()) {
            if (word == "block") in = -2;
            bad(k, l.bad);
            continue;
        }
        if (const std::optional<SysDir> dir = dir_of(word); dir && !t[0].quoted) {
            if (in == -2) continue;  // (of a block already said to be wrong)
            SysPort p;
            p.dir = *dir, p.line = static_cast<u32>(k + 1);
            std::string why;
            if (in < 0) bad(k, "a port comes under its block");
            else if (t.size() < 2 || t[1].quoted || !name_ok(t[1].text)) bad(k, "a port has a name: " + word + " NAME TYPE");
            else if (t.size() > 3 && (t.size() != 6 || t[3].text != "at")) bad(k, "a port is " + word + " NAME TYPE, its type one word; and a slave's address, at ADDRESS SIZE");
            else {
                SysBlock& b = d.blocks[static_cast<size_t>(in)];
                p.name = t[1].text;
                if (std::ranges::any_of(b.ports, [&](const SysPort& o) { return o.name == p.name; })) {
                    bad(k, b.name + " has a port " + p.name + " already");
                    continue;
                }
                if (t.size() >= 3) {
                    if (type_read(t[2].text, &p.is, &why)) p.type = t[2].text;
                    else p.is = {}, bad(k, why);
                }
                if (t.size() == 6) {
                    if (*dir != SysDir::kIn) bad(k, "only an input has an address: the slave's end of a bus");
                    else if (!place_read(t[4].text, t[5].text, &p, &why)) bad(k, why);
                }
                b.ports.push_back(std::move(p));
            }
            continue;
        }
        if (!t[0].quoted && (word == "module" || word == "param" || word == "regs" || word == "external")) {
            if (in == -2) continue;
            const size_t takes = word == "param" ? 3 : word == "external" ? 1 : 2;
            if (in < 0) bad(k, word + " comes under its block");
            else if (t.size() != takes) bad(k, word == "param" ? "a parameter is param NAME VALUE" : word == "external" ? "external is alone on its line" : word == "regs" ? "a register map is regs \"FILE\"" : "a module is module NAME");
            else {
                SysBlock& b = d.blocks[static_cast<size_t>(in)];
                SysFact f;
                f.what = word, f.line = static_cast<u32>(k + 1);
                if (takes > 1) f.value = t.back().text;
                if (takes > 2) f.name = t[1].text;
                if (std::ranges::any_of(b.facts, [&](const SysFact& o) { return o.what == f.what && o.name == f.name; })) bad(k, b.name + " says its " + (f.name.empty() ? word : f.name) + " already");
                else b.facts.push_back(std::move(f));
            }
            continue;
        }
        if (word == "block") {
            in = -2;
            SysBlock b;
            b.line = static_cast<u32>(k + 1);
            if (t.size() < 2 || t[1].quoted || !name_ok(t[1].text)) {
                bad(k, "a block has a name: block NAME \"label\" at X Y");
                continue;
            }
            b.name = t[1].text;
            size_t i = 2;
            if (i < t.size() && t[i].quoted) b.label = t[i++].text;
            if (i < t.size() && t[i].text == "at" && !t[i].quoted) {
                const std::optional<int> x = i + 1 < t.size() ? number(t[i + 1].text) : std::nullopt, y = i + 2 < t.size() ? number(t[i + 2].text) : std::nullopt;
                if (x && y) b.placed = true, b.x = *x, b.y = *y, i += 3;
            }
            if (d.find(b.name) >= 0) {
                bad(k, "there is a block " + b.name + " already");
                continue;
            }
            if (i < t.size()) bad(k, "a block is block NAME \"label\" at X Y: " + t[i].text + " is not read");
            in = static_cast<int>(d.blocks.size());
            d.blocks.push_back(std::move(b));
            continue;
        }
        in = -1;
        if (word == "system") {
            if (t.size() != 2) bad(k, "a title is one text: system \"TITLE\"");
            else d.title = t[1].text, d.title_line = static_cast<u32>(k + 1);
        } else if (word == "type") {
            SysType is;
            std::string why;
            if (t.size() != 4 || t[2].text != "=" || !name_ok(t[1].text)) bad(k, "a type is type NAME = TYPE");
            else if (!type_read(t[3].text, &is, &why)) bad(k, why);
            else if (std::ranges::any_of(d.types, [&](const auto& o) { return o.first == t[1].text; })) bad(k, "there is a type " + t[1].text + " already");
            else d.types.emplace_back(t[1].text, is);
        } else if (word == "wire") {
            wires.push_back(k);  // (its blocks may come after it)
        } else {
            bad(k, "not a statement: " + word + " (system, type, block, in, out, io, module, param, regs, external, wire)");
        }
    }
    // Types' names followed (the width nearest the port is the one meant).
    for (SysBlock& b : d.blocks)
        for (SysPort& p : b.ports) {
            size_t steps = 0;
            for (; steps <= d.types.size(); ++steps) {
                const auto it = std::ranges::find(d.types, p.is.name, &std::pair<std::string, SysType>::first);
                if (it == d.types.end()) break;
                p.is = {it->second.name, p.is.width ? p.is.width : it->second.width};
            }
            if (steps > d.types.size()) bad(p.line - 1, "the type " + p.type + " is only itself"), p.is = {};
        }
    for (const size_t k : wires) {
        const std::vector<Tok>& t = lines[k].toks;
        if (t.size() < 4 || t.size() > 5 || t[2].text != "->" || t[1].quoted || t[3].quoted || (t.size() == 5 && !t[4].quoted)) {
            bad(k, "a wire is wire BLOCK.PORT -> BLOCK.PORT \"label\"");
            continue;
        }
        SysWire w;
        w.line = static_cast<u32>(k + 1);
        bool there = true;
        for (const size_t i : {size_t{1}, size_t{3}}) {
            const SysEnd e = d.end(t[i].text);
            const std::string block = t[i].text.substr(0, t[i].text.find('.'));
            if (e.block < 0) bad(k, "no block " + block), there = false;
            else if (e.port < 0) bad(k, t[i].text == block ? "which port of " + block + "? (" + block + ".PORT)" : "no port " + t[i].text), there = false;
            (i == 1 ? w.from : w.to) = e;
        }
        if (!there) continue;
        if (t.size() == 5) w.label = t[4].text;
        w.wrong = wrong_of(d, w.from, w.to, d.wires.size(), &w.mark);
        d.wires.push_back(std::move(w));
    }
    clashes(&d);
    std::ranges::stable_sort(d.mistakes, {}, &SysMistake::line);
    sys_place(&d, false);
    return d;
}

std::string sys_wire_id(size_t wire) { return "~" + std::to_string(wire); }

SysPick sys_pick(const SysDesign& d, std::string_view id) {
    SysPick p;
    if (id.starts_with('~')) {
        const std::optional<int> n = number(id.substr(1));
        if (n && *n >= 0 && static_cast<size_t>(*n) < d.wires.size()) p.kind = SysPick::kWire, p.wire = *n;
        return p;
    }
    p.at = d.end(id);
    if (p.at.block < 0) return p;
    if (p.at.port >= 0) p.kind = SysPick::kPort;
    else if (id.find('.') == std::string_view::npos) p.kind = SysPick::kBlock;
    return p;
}

// ---------------------------------------------------------------- edits

namespace {

struct Edit {
    std::string_view text;
    SysDesign d;
    std::vector<Line> lines;
    SysEdit out;
    std::vector<bool> gone;  // (lines taken out)

    explicit Edit(std::string_view t) : text(t), d(sys_read(t)), lines(lines_of(t)), gone(lines.size(), false) {}

    const Line& line(u32 no) const { return lines[no - 1]; }
    void put(u64 at, u64 to, std::string with) { out.changes.push_back({at, to, std::move(with)}); }
    // A line of its own after line `no`.
    void after(u32 no, const std::string& s) { put(line(no).to, line(no).to, "\n" + s); }
    void at_end(const std::string& s, bool apart) {
        const bool fresh = text.empty() || text.ends_with('\n');
        const bool parted = text.empty() || text.ends_with("\n\n");
        put(text.size(), text.size(), std::string(fresh ? "" : "\n") + (apart && !parted ? "\n" : "") + s + "\n");
    }
    // Where a block is said.
    void place(const SysBlock& b, int x, int y) {
        const Line& l = line(b.line);
        size_t i = 2;
        if (i < l.toks.size() && l.toks[i].quoted) ++i;
        const std::string at = "at " + std::to_string(x) + " " + std::to_string(y);
        if (b.placed) put(l.toks[i].at, l.toks[i + 2].to, at);
        else put(l.toks[i - 1].to, l.toks[i - 1].to, " " + at);
    }
    // The blocks with no place of their own given the one they are drawn at,
    // so that an edit does not move them.
    void hold(int but = -1) {
        for (size_t k = 0; k < d.blocks.size(); ++k)
            if (!d.blocks[k].placed && static_cast<int>(k) != but) place(d.blocks[k], d.blocks[k].x, d.blocks[k].y);
    }
    void drop(u32 no) { gone[no - 1] = true; }
    SysEdit done(std::string chosen) {
        for (size_t k = 0; k < lines.size(); ++k) {
            if (!gone[k]) continue;
            size_t last = k;
            while (last + 1 < lines.size() && gone[last + 1]) ++last;
            const bool to_end = last + 1 == lines.size();  // (no line after it: the line end before it goes)
            put(to_end && k > 0 ? lines[k - 1].to : lines[k].at, to_end ? text.size() : lines[last + 1].at, "");
            k = last;
        }
        std::ranges::stable_sort(out.changes, {}, &TextChange::at);
        out.chosen = std::move(chosen);
        return std::move(out);
    }
    SysEdit no(std::string why) {
        SysEdit e;
        e.why = std::move(why);
        return e;
    }
};

// What was typed for a block: cam "Image sensor", or its label alone, the
// name then made from it.
bool block_typed(std::string_view typed, std::string* name, std::string* label, std::string* why) {
    const std::vector<Line> l = lines_of(typed.substr(0, typed.find('\n')));
    const std::vector<Tok>& t = l[0].toks;
    name->clear(), label->clear();
    if (t.empty()) return *why = "A block has a name", false;
    if (!l[0].bad.empty()) return *why = "A quote is not closed", false;
    if (t.size() == 1 && !t[0].quoted && name_ok(t[0].text)) return *name = t[0].text, true;
    if (t.size() == 2 && !t[0].quoted && t[1].quoted && name_ok(t[0].text)) return *name = t[0].text, *label = t[1].text, true;
    for (const Tok& w : t) *label += (label->empty() ? "" : " ") + w.text;
    for (const char c : *label) {
        const bool fine = !blank(c) && name_ok(std::string_view(&c, 1));
        if (fine) *name += c;
        else if (!name->empty() && name->back() != '_') *name += '_';
    }
    while (name->ends_with('_')) name->pop_back();
    if (!name_ok(*name)) return *why = "Not a block's name: " + std::string(typed), false;
    return true;
}

// And for a port: out video axis[24].
bool port_typed(std::string_view typed, SysPort* p, std::string* why) {
    const std::vector<Line> l = lines_of(typed.substr(0, typed.find('\n')));
    std::vector<Tok> t = l[0].toks;
    if (!t.empty())
        if (const std::optional<SysDir> dir = dir_of(t[0].text); dir && t.size() > 1) p->dir = *dir, t.erase(t.begin());
    if (t.empty()) return *why = "A port has a name", false;
    if ((t.size() > 2 && (t.size() != 5 || t[2].text != "at")) || t[0].quoted || !name_ok(t[0].text))
        return *why = "A port is in, out or io, a name and a type (out video axis[24]), and a slave's address and size (in s_axi axil[32] at 0x4000_0000 4K)", false;
    p->name = t[0].text;
    p->type = t.size() >= 2 ? t[1].text : std::string();
    std::string said;
    if (t.size() == 5) {
        if (p->dir != SysDir::kIn) return *why = "Only an input has an address: the slave's end of a bus", false;
        if (!place_read(t[3].text, t[4].text, p, &said)) return *why = static_cast<char>(said[0] - ('a' - 'A')) + said.substr(1), false;
    }
    if (!p->type.empty() && !type_read(p->type, &p->is, &said)) return *why = "Not a type, " + said, false;
    return true;
}

std::string port_text(const SysPort& p) { return std::string(dir_name(p.dir)) + " " + p.name + (p.type.empty() ? "" : " " + p.type) + (p.at.empty() ? "" : " at " + p.at); }

std::string block_text(const std::string& name, const std::string& label) { return name + (label.empty() ? "" : " " + quoted(label)); }

// The wire two ports would make, from the one that drives.
void oriented(const SysDesign& d, SysEnd* a, SysEnd* b) {
    const SysDir x = d.port(*a).dir, y = d.port(*b).dir;
    if ((x == SysDir::kIn && y != SysDir::kIn) || (x == SysDir::kIo && y == SysDir::kOut)) std::swap(*a, *b);
}

}  // namespace

SysEdit sys_add_block(std::string_view text, std::string_view typed, int x, int y) {
    Edit e(text);
    SysBlock b;
    std::string why;
    if (!block_typed(typed, &b.name, &b.label, &why)) return e.no(why);
    if (e.d.find(b.name) >= 0) return e.no("There is a block " + b.name + " already");
    const SysBox size = sys_box_size(b, e.d);
    const auto [px, py] = sys_free(sys_plan(e.d, false), std::clamp(x, -kFarthest, kFarthest), std::clamp(y, -kFarthest, kFarthest), size.w, size.h);
    const std::string s = "block " + block_text(b.name, b.label) + " at " + std::to_string(px) + " " + std::to_string(py);
    e.hold();
    if (e.d.blocks.empty()) {
        e.at_end(s, true);
    } else {  // (after the last block, before the wires)
        u32 last = 0;
        for (const SysBlock& o : e.d.blocks) last = std::max(last, o.last_line());
        if (last == e.lines.size()) e.at_end(s, true);
        else e.after(last, "\n" + s);
    }
    return e.done(b.name);
}

SysEdit sys_add_port(std::string_view text, std::string_view block, std::string_view typed) {
    Edit e(text);
    const int k = e.d.find(block);
    if (k < 0) return e.no("No block " + std::string(block));
    const SysBlock& b = e.d.blocks[static_cast<size_t>(k)];
    SysPort p;
    std::string why;
    if (!port_typed(typed, &p, &why)) return e.no(why);
    if (std::ranges::any_of(b.ports, [&](const SysPort& o) { return o.name == p.name; })) return e.no(b.name + " has a port " + p.name + " already");
    std::string indent = "  ";
    const u32 last = b.last_line();
    if (last != b.line) {
        const Line& l = e.line(last);
        indent = std::string(text.substr(l.at, l.toks[0].at - l.at));
    }
    e.hold();
    e.after(last, indent + port_text(p));
    return e.done(b.name + "." + p.name);
}

SysEdit sys_add_wire(std::string_view text, SysEnd a, SysEnd b) {
    Edit e(text);
    if (a == b) return e.no("A wire goes from one port to another");
    oriented(e.d, &a, &b);
    const SysDir x = e.d.port(a).dir, y = e.d.port(b).dir;
    if (x == y && x != SysDir::kIo) return e.no(e.d.name(a) + " and " + e.d.name(b) + (x == SysDir::kIn ? " are both inputs" : " are both outputs"));
    for (const SysWire& w : e.d.wires)
        if ((w.from == a && w.to == b) || (w.from == b && w.to == a)) return e.no(e.d.name(a) + " and " + e.d.name(b) + " are wired already");
    const std::string s = "wire " + e.d.name(a) + " -> " + e.d.name(b);
    e.hold();
    if (e.d.wires.empty()) e.at_end(s, true);
    else e.after(e.d.wires.back().line, s);
    return e.done(sys_wire_id(e.d.wires.size()));
}

std::string sys_typed(const SysDesign& d, const SysPick& p) {
    switch (p.kind) {
        case SysPick::kBlock: {
            const SysBlock& b = d.blocks[static_cast<size_t>(p.at.block)];
            return block_text(b.name, b.label);
        }
        case SysPick::kPort: return port_text(d.port(p.at));
        case SysPick::kWire: return d.wires[static_cast<size_t>(p.wire)].label;
        case SysPick::kNone: break;
    }
    return d.title;
}

SysEdit sys_retype(std::string_view text, const SysPick& p, std::string_view typed) {
    Edit e(text);
    std::string why;
    // The ends of wires that name a block or a port that has another name now.
    auto follow = [&](const std::string& block, const std::string& port, SysEnd was) {
        for (const SysWire& w : e.d.wires)
            for (const bool first : {true, false}) {
                const SysEnd end = first ? w.from : w.to;
                if (end.block != was.block || (was.port >= 0 && end.port != was.port)) continue;
                const Tok& t = e.line(w.line).toks[first ? 1 : 3];
                const std::string now = block + "." + (was.port >= 0 ? port : e.d.port(end).name);
                if (now != t.text) e.put(t.at, t.to, now);
            }
    };
    switch (p.kind) {
        case SysPick::kBlock: {
            std::string name, label;
            if (!block_typed(typed, &name, &label, &why)) return e.no(why);
            const SysBlock& b = e.d.blocks[static_cast<size_t>(p.at.block)];
            if (const int o = e.d.find(name); o >= 0 && o != p.at.block) return e.no("There is a block " + name + " already");
            const Line& l = e.line(b.line);
            const bool had = l.toks.size() > 2 && l.toks[2].quoted;
            e.put(l.toks[1].at, l.toks[had ? 2 : 1].to, block_text(name, label));
            follow(name, {}, p.at);
            e.hold();
            return e.done(name);
        }
        case SysPick::kPort: {
            SysPort now;
            now.dir = e.d.port(p.at).dir;
            if (!port_typed(typed, &now, &why)) return e.no(why);
            const SysBlock& b = e.d.blocks[static_cast<size_t>(p.at.block)];
            for (size_t k = 0; k < b.ports.size(); ++k)
                if (b.ports[k].name == now.name && static_cast<int>(k) != p.at.port) return e.no(b.name + " has a port " + now.name + " already");
            const Line& l = e.line(e.d.port(p.at).line);
            e.put(l.toks.front().at, l.toks.back().to, port_text(now));
            follow(b.name, now.name, p.at);
            e.hold();
            return e.done(b.name + "." + now.name);
        }
        case SysPick::kWire: {
            const Line& l = e.line(e.d.wires[static_cast<size_t>(p.wire)].line);
            e.put(l.toks[3].to, l.toks.back().to, typed.empty() ? std::string() : " " + quoted(typed));
            e.hold();
            return e.done(sys_wire_id(static_cast<size_t>(p.wire)));
        }
        case SysPick::kNone: break;
    }
    if (e.d.title_line) {
        const Line& l = e.line(e.d.title_line);
        if (typed.empty()) e.drop(e.d.title_line);
        else e.put(l.toks[1].at, l.toks[1].to, quoted(typed));
    } else if (!typed.empty()) {
        e.put(0, 0, "system " + quoted(typed) + "\n" + (text.empty() ? "" : "\n"));
    }
    e.hold();
    return e.done({});
}

SysEdit sys_remove(std::string_view text, const SysPick& p) {
    Edit e(text);
    std::string next;
    auto unwire = [&](SysEnd was) {
        for (const SysWire& w : e.d.wires)
            if ((w.from.block == was.block && (was.port < 0 || w.from.port == was.port)) || (w.to.block == was.block && (was.port < 0 || w.to.port == was.port))) e.drop(w.line);
    };
    switch (p.kind) {
        case SysPick::kBlock: {
            const SysBlock& b = e.d.blocks[static_cast<size_t>(p.at.block)];
            // (Its lines, and what is between them; a blank line after it goes with it.)
            const u32 last = b.last_line();
            for (u32 k = b.line; k <= last; ++k) e.drop(k);
            if (last < e.lines.size() && e.lines[last].at == e.lines[last].to && last + 1 < e.lines.size()) e.drop(last + 1);
            unwire(p.at);
            e.hold(p.at.block);
            break;
        }
        case SysPick::kPort:
            e.drop(e.d.port(p.at).line);
            unwire(p.at);
            e.hold();
            next = e.d.blocks[static_cast<size_t>(p.at.block)].name;
            break;
        case SysPick::kWire: {
            const SysWire& w = e.d.wires[static_cast<size_t>(p.wire)];
            e.drop(w.line);
            e.hold();
            next = e.d.name(w.from);
            break;
        }
        case SysPick::kNone: return e.no("Nothing is chosen");
    }
    return e.done(next);
}

SysEdit sys_move(std::string_view text, int block, int dx, int dy) {
    Edit e(text);
    if (block < 0 || static_cast<size_t>(block) >= e.d.blocks.size()) return e.no("No block is chosen");
    const SysBlock& b = e.d.blocks[static_cast<size_t>(block)];
    e.place(b, std::clamp(b.x + dx, -kFarthest, kFarthest), std::clamp(b.y + dy, -kFarthest, kFarthest));
    e.hold(block);
    return e.done(b.name);
}

SysEdit sys_arrange(std::string_view text) {
    Edit e(text);
    if (e.d.blocks.empty()) return e.no("No blocks to lay out");
    SysDesign now = e.d;
    sys_place(&now, true);
    for (size_t k = 0; k < e.d.blocks.size(); ++k) e.place(e.d.blocks[k], now.blocks[k].x, now.blocks[k].y);
    return e.done({});
}

std::vector<SysChoice> sys_choices(const SysDesign& d, SysEnd from) {
    std::vector<std::pair<int, SysChoice>> all;
    if (from.block < 0) return {};
    const std::vector<SysPort>& own = d.blocks[static_cast<size_t>(from.block)].ports;
    for (size_t k = 0; k < own.size(); ++k) {
        if (from.port >= 0 && static_cast<int>(k) != from.port) continue;
        for (size_t b = 0; b < d.blocks.size(); ++b)
            for (size_t p = 0; p < d.blocks[b].ports.size(); ++p) {
                SysEnd x{from.block, static_cast<int>(k)}, y{static_cast<int>(b), static_cast<int>(p)};
                if (x == y) continue;
                oriented(d, &x, &y);
                const SysPort &px = d.port(x), &py = d.port(y);
                if (px.dir == py.dir && px.dir != SysDir::kIo) continue;
                if (std::ranges::any_of(d.wires, [&](const SysWire& w) { return (w.from == x && w.to == y) || (w.from == y && w.to == x); })) continue;
                if (std::ranges::any_of(all, [&](const auto& had) { return (had.second.from == x && had.second.to == y) || (had.second.from == y && had.second.to == x); })) continue;  // (between two ports of its own)
                SysChoice c{x, y, sys_wrong(d, x, y, -1)};
                const bool checked = !px.is.name.empty() && !py.is.name.empty();
                const int rank = !c.wrong.empty() ? 4 : (checked ? 0 : 2) + (x.block == y.block ? 1 : 0);
                all.emplace_back(rank, std::move(c));
            }
    }
    std::ranges::stable_sort(all, {}, &std::pair<int, SysChoice>::first);
    std::vector<SysChoice> out;
    for (auto& [rank, c] : all) out.push_back(std::move(c));
    return out;
}

// ---------------------------------------------------------------- as a diagram

namespace {

constexpr std::string_view kMark = "%%blocks";

std::string port_about(const SysDesign& d, SysEnd e) {
    const SysPort& p = d.port(e);
    std::string s = d.name(e) + " \xC2\xB7 " + dir_name(p.dir);
    if (!p.type.empty()) s += " \xC2\xB7 " + p.type + (type_text(p.is) != p.type && !p.is.name.empty() ? " = " + type_text(p.is) : "");
    if (p.size) s += " \xC2\xB7 " + sys_address(p.base) + " to " + sys_address(p.last());
    std::string to;
    for (const SysWire& w : d.wires) {
        if (w.from == e) to += (to.empty() ? "" : ", ") + std::string("to ") + d.name(w.to);
        else if (w.to == e) to += (to.empty() ? "" : ", ") + std::string("from ") + d.name(w.from);
    }
    return s + " \xC2\xB7 " + (to.empty() ? "not wired" : to);
}

std::string count_of(size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

// Every node of the drawing, by its id, what is said of it, its line and its keys.
std::vector<DiagramNode> nodes_of(const SysDesign& d, const std::string& path) {
    using Keys = std::vector<std::pair<std::string, std::string>>;
    static const Keys kBlock = {{"Enter", "its ports"}, {"H J K L", "move"}, {"p", "add a port"}, {"w", "wire"}, {"e", "rename"}, {"x", "remove"}, {"s", "its text"}};
    static const Keys kPort = {{"j k", "ports"}, {"Enter", "its wire"}, {"w", "wire"}, {"e", "change"}, {"x", "remove"}, {"Esc", "its block"}};
    static const Keys kWire = {{"Enter", "its other end"}, {"j k", "wires"}, {"e", "label"}, {"x", "remove"}, {"s", "its text"}};
    std::vector<DiagramNode> out;
    auto add = [&](std::string id, std::string about, u32 line, const Keys& keys) {
        DiagramNode n;
        n.id = std::move(id), n.about = std::move(about), n.file = path, n.line = line, n.keys = keys;
        out.push_back(std::move(n));
    };
    for (size_t b = 0; b < d.blocks.size(); ++b) {
        const SysBlock& k = d.blocks[b];
        add(k.name, k.name + (k.label.empty() ? "" : " \xC2\xB7 " + k.label) + " \xC2\xB7 " + count_of(k.ports.size(), "port") + " \xC2\xB7 at " + std::to_string(k.x) + " " + std::to_string(k.y), k.line, kBlock);
        for (size_t p = 0; p < k.ports.size(); ++p) {
            const SysEnd e{static_cast<int>(b), static_cast<int>(p)};
            add(d.name(e), port_about(d, e), k.ports[p].line, kPort);
        }
    }
    for (size_t w = 0; w < d.wires.size(); ++w) {
        const SysWire& k = d.wires[w];
        add(sys_wire_id(w), d.name(k.from) + " \xE2\x86\x92 " + d.name(k.to) + (k.label.empty() ? "" : " \xC2\xB7 " + k.label) + (k.wrong.empty() ? "" : " \xC2\xB7 " + k.wrong), k.line, kWire);
    }
    return out;
}

}  // namespace

bool sys_is_source(std::string_view source) { return source.starts_with(kMark); }

std::string sys_source(std::string_view text, const SysHeld& h) {
    std::string s(kMark);
    if (h.on) {
        s += " " + std::to_string(h.x0) + " " + std::to_string(h.y0) + " " + std::to_string(h.x1) + " " + std::to_string(h.y1);
        if (!h.pull.empty()) s += " " + std::to_string(static_cast<int>(h.px * 16)) + " " + std::to_string(static_cast<int>(h.py * 16)) + " " + h.pull;
    }
    return s + "\n" + std::string(text);
}

std::vector<DiagramSaid> sys_said(std::string_view source) {
    const SysDesign d = sys_read(source);
    DiagramSaid s;
    s.mermaid = sys_source(source);
    for (const SysMistake& m : d.mistakes) s.left_out.push_back("line " + std::to_string(m.line) + ": " + m.text);
    for (DiagramNode& n : nodes_of(d, {})) s.nodes.push_back({std::move(n.id), std::move(n.about), n.line});
    return {std::move(s)};
}

DiagramPage sys_page(const std::string& name, std::string_view text, const std::string& path, const SysHeld& held) {
    const SysDesign d = sys_read(text);
    DiagramPage p;
    p.title = "Diagram: " + name;
    p.heading = name;
    DiagramPart part;
    part.source = sys_source(text, held);
    constexpr size_t kSaid = 6;  // (mistakes said over the drawing)
    for (size_t k = 0; k < std::min(d.mistakes.size(), kSaid); ++k) part.about += (k ? "\n" : "") + std::string("line ") + std::to_string(d.mistakes[k].line) + ": " + d.mistakes[k].text;
    if (d.mistakes.size() > kSaid) part.about += "\nand " + std::to_string(d.mistakes.size() - kSaid) + " more";
    p.diagrams.push_back(std::move(part));
    p.nodes = nodes_of(d, path);
    const auto wrong = static_cast<size_t>(std::ranges::count_if(d.wires, [](const SysWire& w) { return !w.wrong.empty(); }));
    p.said = count_of(d.blocks.size(), "block") + " \xC2\xB7 " + count_of(d.wires.size(), "wire") + (wrong ? " \xC2\xB7 " + std::to_string(wrong) + (wrong == 1 ? " does not match" : " do not match") : "");
    p.own_keys = true;
    p.keys = {{"a", "add a block"}};
    if (!d.blocks.empty()) p.keys.push_back({"h j k l", "choose"});
    if (wrong) p.keys.push_back({"] [", "what does not match"});
    if (!d.blocks.empty()) p.keys.push_back({"o", "lay out"});
    if (std::ranges::any_of(d.blocks, [](const SysBlock& b) { return std::ranges::any_of(b.ports, [](const SysPort& o) { return o.size != 0; }); })) p.keys.push_back({"G", "make its HDL"});
    p.keys.push_back({"e", "title"});
    p.keys.push_back({"u", "undo"});
    return p;
}

}  // namespace blit
