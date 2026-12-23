// The readers of flashparts.hpp.
#include "flashparts.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>

#include "strutil.hpp"
#include "tclread.hpp"

namespace blit {

bool flash_number(std::string_view text, u64* out) {
    text = str_trim(text);
    const bool hex = text.starts_with("0x") || text.starts_with("0X");
    if (hex) text.remove_prefix(2);
    u64 v = 0;
    size_t n = 0;
    for (; n < text.size(); ++n) {
        const char c = text[n];
        const int d = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) break;
        const u64 base = hex ? 16 : 10;
        if (v > (~u64{0} - static_cast<u64>(d)) / base) return false;
        v = v * base + static_cast<u64>(d);
    }
    if (!n) return false;
    const std::string unit = str_lower(str_trim(text.substr(n)));
    const int shift = unit.empty() ? 0 : unit == "k" || unit == "kb" || unit == "kib" ? 10 : unit == "m" || unit == "mb" || unit == "mib" ? 20 : -1;
    if (shift < 0 || v > ~u64{0} >> shift) return false;
    *out = v << shift;
    return true;
}

// ---------------------------------------------------------------- bitstreams

namespace {

// AMD's .bit: a header of fields (the design, the part, the date, the time),
// each a letter, a length and its text, before the bytes; programmers leave
// it out.
void bit_header(std::string_view b, Bitstream* out) {
    auto two = [&](size_t at) { return static_cast<size_t>(static_cast<u8>(b[at]) << 8 | static_cast<u8>(b[at + 1])); };
    if (b.size() < 13 || two(0) != 9) return;
    size_t at = 2 + 9 + 2;
    while (at + 3 <= b.size()) {
        const char field = b[at++];
        if (field == 'e') {  // (the bytes: their count in four)
            if (at + 4 <= b.size()) out->header = at + 4;
            return;
        }
        if (field < 'a' || field > 'd') return;
        const size_t n = two(at);
        at += 2;
        if (n > b.size() - at) return;
        if (field == 'b') out->part = std::string(b.substr(at, n ? n - 1 : 0));
        at += n;
    }
}
// Trellis's and Diamond's: "Part: LFE5U-25F-6CABGA381" among the comments
// before the preamble, which go into the flash with it.
void lattice_comment(std::string_view b, Bitstream* out) {
    const std::string_view head = b.substr(0, 1024);
    const size_t at = head.find("Part: ");
    if (at == std::string_view::npos) return;
    const std::string_view rest = head.substr(at + 6);
    size_t n = 0;
    while (n < rest.size() && (std::isalnum(static_cast<u8>(rest[n])) || rest[n] == '-')) ++n;
    out->part = std::string(rest.substr(0, n));
}

struct BitstreamFamily {
    std::string_view family;
    std::string_view sync;  // the word its configuration starts with, in its first 4 KB
    void (*header)(std::string_view, Bitstream*);
};
constexpr BitstreamFamily kBitstreams[] = {
    {"AMD (Xilinx)", "\xAA\x99\x55\x66", bit_header},
    {"Lattice iCE40", "\x7E\xAA\x99\x7E", nullptr},
    {"Lattice", "\xFF\xFF\xBD\xB3", lattice_comment},
};

}  // namespace

Bitstream bitstream_of(std::string_view bytes) {
    Bitstream out;
    const std::string_view head = bytes.substr(0, 4096);
    size_t first = std::string_view::npos;
    const BitstreamFamily* is = nullptr;
    for (const BitstreamFamily& f : kBitstreams)
        if (const size_t at = head.find(f.sync); at < first) first = at, is = &f;
    if (!is) return out;
    out.family = is->family;
    if (is->header) is->header(bytes, &out);
    return out;
}

// ---------------------------------------------------------------- a devicetree

namespace {

struct DtNode {
    std::vector<std::string> labels;
    std::string name;
    std::map<std::string, std::string> props;  // (each value as written)
    std::vector<DtNode> children;
    u32 line = 0;
};

class DtReader {
public:
    explicit DtReader(std::string_view s) : s_(s) {}
    DtNode read() {
        DtNode root;
        body(&root, 0);
        return root;
    }

private:
    char at(size_t i) const { return i < s_.size() ? s_[i] : '\0'; }
    void step() {
        if (at(i_) == '\n') ++line_;
        ++i_;
    }
    void space() {
        while (i_ < s_.size()) {
            if (at(i_) == '/' && at(i_ + 1) == '*') {
                const size_t e = s_.find("*/", i_ + 2);
                const size_t stop = e == std::string_view::npos ? s_.size() : e + 2;
                while (i_ < stop) step();
            } else if (at(i_) == '/' && at(i_ + 1) == '/') {
                while (i_ < s_.size() && at(i_) != '\n') step();
            } else if (at(i_) == ' ' || at(i_) == '\t' || at(i_) == '\r' || at(i_) == '\n') {
                step();
            } else {
                return;
            }
        }
    }
    // What is up to one of `ends` outside quotes, comments left out.
    std::string until(std::string_view ends) {
        std::string out;
        bool in = false;
        while (i_ < s_.size()) {
            if (!in && at(i_) == '/' && (at(i_ + 1) == '*' || at(i_ + 1) == '/')) {
                space();
                continue;
            }
            const char c = at(i_);
            if (c == '"') in = !in;
            if (!in && ends.find(c) != std::string_view::npos) break;
            out += c;
            step();
        }
        return std::string(str_trim(out));
    }
    void body(DtNode* n, int depth) {
        while (true) {
            space();
            if (i_ >= s_.size()) return;
            if (at(i_) == '}') {
                step();
                return;
            }
            if (at(i_) == ';') {
                step();
                continue;
            }
            const u32 line = line_;
            const std::string head = until("{;=}");
            if (at(i_) == '{') {
                step();
                DtNode child;
                child.line = line;
                std::string_view h = head;
                for (size_t c = h.find(':'); c != std::string_view::npos; c = h.find(':')) child.labels.emplace_back(str_trim(h.substr(0, c))), h.remove_prefix(c + 1);
                child.name = std::string(str_trim(h));
                if (depth > 64) return;
                body(&child, depth + 1);
                n->children.push_back(std::move(child));
            } else if (at(i_) == '=') {
                step();
                n->props[head] = until(";");
            } else if (!head.empty()) {
                n->props[head] = "";
            }
        }
    }
    std::string_view s_;
    size_t i_ = 0;
    u32 line_ = 1;
};

// "< 0x0 0xc000 >" as its numbers.
std::vector<u64> cells(const std::string& v) {
    std::vector<u64> out;
    std::string w;
    for (const char c : v + " ") {
        if (c != '<' && c != '>' && c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != ',') {
            w += c;
            continue;
        }
        if (u64 n = 0; !w.empty() && flash_number(w, &n)) out.push_back(n);
        w.clear();
    }
    return out;
}
std::string string_of(const std::string& v) {
    const size_t a = v.find('"'), b = v.find('"', a + 1);
    return a == std::string::npos || b == std::string::npos ? std::string() : v.substr(a + 1, b - a - 1);
}
const std::string* prop(const DtNode& n, const std::string& name) {
    const auto it = n.props.find(name);
    return it == n.props.end() ? nullptr : &it->second;
}

}  // namespace

std::vector<FlashLayout> flash_from_devicetree(std::string_view dts, const std::string& file) {
    std::vector<FlashLayout> out;
    const DtNode root = DtReader(dts).read();
    const std::function<void(const DtNode&)> walk = [&](const DtNode& n) {
        for (const DtNode& c : n.children) {
            // (Grouped in a node of their own, or each in the flash's: Zephyr's mapped partitions.)
            const auto is = [](const DtNode& x, const char* what) {
                const std::string* const kind = prop(x, "compatible");
                return kind && kind->find(what) != std::string::npos;
            };
            const bool lone = is(c, "mapped-partition");
            if (lone && &c != &*std::ranges::find_if(n.children, [&](const DtNode& x) { return is(x, "mapped-partition"); })) continue;  // (read with the first)
            if (!lone && c.name != "partitions" && !is(c, "fixed-partitions")) {
                walk(c);
                continue;
            }
            const DtNode& holder = lone ? n : c;
            FlashLayout l;
            l.name = n.labels.empty() ? n.name.substr(0, n.name.find('@')) : n.labels.front();
            l.source = std::string(path_base(file));
            if (const std::string* reg = prop(n, "reg")) {
                const std::vector<u64> r = cells(*reg);
                if (r.size() == 2) l.mapped = true, l.base = r[0], l.size = r[1];
            }
            // (A chip on a bus: its size in bits, and its address a chip select.)
            if (const std::string* bits = prop(n, "size"); bits && !l.size)
                if (const std::vector<u64> v = cells(*bits); !v.empty()) l.size = v[0] / 8;
            if (const std::string* erase = prop(n, "erase-block-size"))
                if (const std::vector<u64> v = cells(*erase); !v.empty() && v[0]) l.erase = {{0, v[0], l.size ? l.size / v[0] : ~u64{0}}};
            for (const DtNode& p : holder.children) {
                if (lone && !is(p, "mapped-partition")) continue;
                if (const std::string* on = prop(p, "status"); on && on->find("disabled") != std::string::npos) continue;
                const std::string* const reg = prop(p, "reg");
                const std::vector<u64> r = reg ? cells(*reg) : std::vector<u64>();
                if (r.size() < 2) continue;
                FlashSlot s;
                const std::string node = p.labels.empty() ? p.name : p.labels.front();
                s.name = node, s.at = r[r.size() - 2], s.size = r.back();
                if (const std::string* label = prop(p, "label")) s.what = string_of(*label);
                s.program = std::ranges::any_of(p.labels, [](const std::string& x) { return x == "slot0_partition" || x == "slot1_partition"; });
                s.file = file, s.line = p.line;
                l.slots.push_back(std::move(s));
            }
            if (!l.slots.empty()) out.push_back(std::move(l));
        }
    };
    walk(root);
    return out;
}

// ---------------------------------------------------------------- partitions.yml

std::vector<FlashLayout> flash_from_partitions_yml(std::string_view yml, const std::string& file) {
    struct Part {
        FlashSlot slot;
        std::string region;
        std::vector<std::string> span;
        bool has_at = false;
    };
    std::vector<Part> parts;
    u32 no = 0;
    std::string list;
    for (std::string_view line : str_split(yml, '\n')) {
        ++no;
        const std::string_view t = str_trim(line);
        if (t.empty() || t.front() == '#') continue;
        if (line.front() != ' ' && line.front() != '-' && t.ends_with(':')) {
            Part p;
            p.slot.name = std::string(t.substr(0, t.size() - 1)), p.slot.file = file, p.slot.line = no;
            parts.push_back(std::move(p));
            list.clear();
            continue;
        }
        if (parts.empty()) continue;
        Part& p = parts.back();
        if (t.starts_with("- ")) {
            if (list == "span" || list == "orig_span") p.span.emplace_back(str_trim(t.substr(2)));
            continue;
        }
        const size_t colon = t.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = t.substr(0, colon), value = str_trim(t.substr(colon + 1));
        list = std::string(key);
        if (key == "address") p.has_at = flash_number(value, &p.slot.at);
        else if (key == "size") (void)flash_number(value, &p.slot.size);
        else if (key == "region") p.region = std::string(value);
    }
    std::vector<FlashLayout> out;
    for (const Part& p : parts) {
        if (!p.has_at || !p.slot.size || p.region.find("flash") == std::string::npos) continue;
        const Part* holder = nullptr;  // (the widest that holds it)
        for (const Part& q : parts)
            if (std::ranges::find(q.span, p.slot.name) != q.span.end() && q.region == p.region && (!holder || q.slot.size > holder->slot.size)) holder = &q;
        if (holder) continue;
        auto it = std::ranges::find(out, p.region, &FlashLayout::name);
        if (it == out.end()) {
            FlashLayout l;
            l.name = p.region, l.source = std::string(path_base(file));
            out.push_back(std::move(l));
            it = out.end() - 1;
        }
        FlashSlot s = p.slot;
        for (const std::string& in : p.span) s.what += (s.what.empty() ? "" : ", ") + in;
        s.program = s.name == "app" || s.name == "mcuboot_primary" || s.name == "mcuboot_secondary";
        it->slots.push_back(std::move(s));
    }
    return out;
}

// ---------------------------------------------------------------- commands

const std::vector<FlashWriter>& flash_writers() {
    static const std::vector<FlashWriter> rows = {
        {"iceprog", FlashWriter::kOffset, "", "-o", "", "-d|-I|-e", "-r|-R|-c|-S|-t|-Q", "", 64 << 10, "-i"},
        {"ecpprog", FlashWriter::kOffset, "", "-o", "", "-d|-I|-e|-k", "-r|-R|-c|-S|-t", "", 64 << 10, "-i"},
        {"openFPGALoader", FlashWriter::kOffset, "", "-o|--offset", "", "-b|--board|-c|--cable|-d|--device|--fpga-part|--freq|--ftdi-serial|--usb-serial-num|--cable-index|--ftdi-channel|--file-type|--file-size|--target-flash|--flash-sector|--misc-device|--index-chain|--pins|--busdev-num|--vid|"
         "--pid|--altsetting|-B|--bridge|--probe-firmware|--protect-flash|--status-pin|--verbose-level|--ip|--port|--mcufw|--secondary-bitstream|--user-flash|--read-register",
         "--dump-flash|--detect|-m|--write-sram", "-f|--write-flash|-o|--offset", 64 << 10, ""},
        {"esptool", FlashWriter::kPairs, "write_flash|write-flash", "", "", "-p|--port|-b|--baud|-c|--chip|-a|--after|--before|--connect-attempts|-fm|--flash_mode|--flash-mode|-ff|--flash_freq|--flash-freq|-fs|--flash_size|--flash-size", "", "", 4 << 10, ""},
        {"st-flash", FlashWriter::kAfter, "write", "", "", "--serial|--flash|--freq", "", "", 0, ""},
        {"dfu-util", FlashWriter::kNamed, "", "-s|--dfuse-address", "-D|--download", "-d|--device|-a|--alt|-S|--serial|-p|--path|-c|--cfg|-i|--intf|-t|--transfer-size", "-U|--upload|-l|--list", "", 0, ""},
    };
    return rows;
}

namespace {

bool one_of(std::string_view list, std::string_view w) {
    for (const std::string_view x : str_split(list, '|'))
        if (!x.empty() && x == w) return true;
    return false;
}

// A command line's words, as sh takes quotes, a command at a time (&&, ;, |).
std::vector<std::vector<std::string>> commands_of(std::string_view s) {
    std::vector<std::vector<std::string>> out(1);
    std::string w;
    bool any = false;
    char quote = 0;
    auto end_word = [&] {
        if (any) out.back().push_back(std::exchange(w, {}));
        any = false;
    };
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == quote) quote = 0;
            else w += c;
        } else if (c == '"' || c == '\'') {
            quote = c, any = true;
        } else if (c == '\\' && i + 1 < s.size()) {
            w += s[++i], any = true;
        } else if (c == ' ' || c == '\t') {
            end_word();
        } else if (c == '#' && !any) {
            break;
        } else if (c == ';' || c == '&' || c == '|') {
            end_word();
            if (!out.back().empty()) out.emplace_back();
        } else {
            w += c, any = true;
        }
    }
    end_word();
    return out;
}

// "/opt/oss/bin/iceprog", "esptool.py": the row's program?
bool runs(std::string_view word, const FlashWriter& f) {
    const std::string_view leaf = path_base(word);
    return leaf == f.name || (leaf.size() > f.name.size() && leaf.starts_with(f.name) && leaf.substr(f.name.size()) == ".py");
}

void read_command(const std::vector<std::string>& words, u32 line, std::vector<FlashWrite>* out) {
    const FlashWriter* f = nullptr;
    size_t at = 0;
    for (size_t i = 0; i < words.size() && !f; ++i)  // (sudo, env and make's @ and - before it; python -m esptool)
        for (const FlashWriter& row : flash_writers())
            if (std::string_view w = words[i]; runs(i == 0 ? w.substr(std::min(w.find_first_not_of("@-+"), w.size())) : w, row)) {
                f = &row, at = i + 1;
                break;
            }
    if (!f) return;
    std::string offset, file;
    std::vector<std::string> plain;
    bool writes = f->needs.empty();
    u64 erase = f->erase;
    for (size_t i = at; i < words.size(); ++i) {
        std::string w = words[i], value;
        bool has = false;
        if (w.starts_with("--"))
            if (const size_t eq = w.find('='); eq != std::string::npos) value = w.substr(eq + 1), w.resize(eq), has = true;
        auto take = [&] {
            if (!has && i + 1 < words.size()) value = words[++i];
            return value;
        };
        if (one_of(f->not_flash, w)) return;
        writes |= one_of(f->needs, w);
        if (one_of(f->offset, w)) offset = take();
        else if (one_of(f->file, w)) file = take();
        else if (one_of(f->takes, w)) (void)take();
        else if (one_of(f->erase_option, w)) {
            if (u64 kb = 0; flash_number(take(), &kb) && kb) erase = kb << 10;
        } else if (w.size() > 2 && w[0] == '-' && w[1] != '-' && one_of(f->offset, w.substr(0, 2))) offset = w.substr(2);  // (-o1M)
        else if (!w.starts_with('-')) plain.push_back(w);
    }
    if (!writes) return;
    auto add = [&](const std::string& path, std::string to) {
        FlashWrite x;
        x.tool = std::string(f->name), x.file = path, x.line = line, x.erase = erase;
        if (f->form == FlashWriter::kNamed) to = to.substr(0, to.find(':'));  // (dfu-util's 0x08000000:leave)
        x.at = to;
        x.known = path.find('$') == std::string::npos && (to.empty() || flash_number(to, &x.offset));
        out->push_back(std::move(x));
    };
    switch (f->form) {
        case FlashWriter::kOffset:
            if (!plain.empty()) add(plain.back(), offset);
            break;
        case FlashWriter::kNamed:
            if (!file.empty()) add(file, offset);
            break;
        default: {
            size_t k = 0;
            while (k < plain.size() && !one_of(f->command, plain[k])) ++k;
            if (k == plain.size()) return;
            for (++k; k + 1 < plain.size(); k += 2) {
                const bool after = f->form == FlashWriter::kAfter;
                add(plain[after ? k : k + 1], plain[after ? k + 1 : k]);
                if (after) break;
            }
        }
    }
}

// A Makefile's or a shell script's variables put in: $(X), ${X}, a shell's $X, a rule's $< $^ $@ $*.
std::string put_in(std::string_view s, const std::map<std::string, std::string>& vars, bool make, int depth = 0) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '$' || i + 1 >= s.size() || depth > 20) {
            out += s[i];
            continue;
        }
        size_t from = i + 1, n = 1, whole = 2;
        if (s[from] == '(' || s[from] == '{') {
            const size_t close = s.find(s[from] == '(' ? ')' : '}', from);
            if (close == std::string_view::npos) {
                out += s[i];
                continue;
            }
            ++from, n = close - from, whole = close + 1 - i;
        } else if (!make) {
            n = 0;
            while (from + n < s.size() && (std::isalnum(static_cast<u8>(s[from + n])) || s[from + n] == '_')) ++n;
            whole = n + 1;
        }
        std::string name(s.substr(from, n));
        if (make && name == "$") {
            out += '$', ++i;
            continue;
        }
        // (A shell's default: ${X:-1M}.)
        std::string otherwise;
        bool has = false;
        if (const size_t d = name.find(":-"); !make && d != std::string::npos) otherwise = name.substr(d + 2), name.resize(d), has = true;
        if (const auto v = vars.find(name); v != vars.end()) out += put_in(v->second, vars, make, depth + 1);
        else if (has) out += otherwise;
        else out += s.substr(i, whole);
        i += whole - 1;
    }
    return out;
}

bool name_char(char c) { return std::isalnum(static_cast<u8>(c)) || c == '_' || c == '-' || c == '.'; }

}  // namespace

std::vector<FlashWrite> flash_writes(std::string_view text, bool make) {
    std::vector<FlashWrite> out;
    if (std::ranges::none_of(flash_writers(), [&](const FlashWriter& f) { return text.find(f.name) != std::string_view::npos; })) return out;
    // Lines joined where a \ ends one.
    struct Line {
        std::string text;
        u32 no;
    };
    std::vector<Line> lines;
    bool joined = false;
    u32 no = 0;
    for (std::string_view l : str_split(text, '\n')) {
        ++no;
        if (l.ends_with('\r')) l.remove_suffix(1);
        const bool more = l.ends_with('\\');
        if (more) l.remove_suffix(1);
        if (joined) lines.back().text += " " + std::string(str_trim(l));
        else lines.push_back({std::string(l), no});
        joined = more;
    }
    // The variables first: make reads them all before it runs a rule. (In a script, each as it stands when it is come to.)
    std::map<std::string, std::string> vars;
    auto assigned = [&](const std::string& l, bool soft_taken) {
        std::string_view s = l;
        if (make && s.starts_with('\t')) return false;
        s = str_trim(s);
        for (const std::string_view w : {"export ", "override ", "local ", "readonly "})
            if (s.starts_with(w)) s = str_trim(s.substr(w.size()));
        size_t n = 0;
        while (n < s.size() && name_char(s[n])) ++n;
        if (!n) return false;
        std::string_view rest = make ? str_trim_left(s.substr(n)) : s.substr(n);
        const bool soft = rest.starts_with("?=");
        const bool add = rest.starts_with("+=");
        size_t op = 0;
        for (const std::string_view o : {"::=", ":=", "?=", "+=", "="})
            if (!op && rest.starts_with(o)) op = o.size();
        if (!op || (!make && op != 1)) return false;
        std::string_view v = str_trim(rest.substr(op));
        const std::string name(s.substr(0, n));
        if (make) {
            if (const size_t c = v.find(" #"); c != std::string_view::npos) v = str_trim(v.substr(0, c));
        } else {
            const std::vector<std::vector<std::string>> words = commands_of(v);
            if (words.size() > 1 || words[0].size() > 1) return false;  // (X=1 command)
            vars[name] = words[0].empty() ? std::string() : put_in(words[0][0], vars, make);
            return true;
        }
        if (soft && soft_taken && vars.contains(name)) return true;
        if (add && vars.contains(name)) vars[name] += " " + std::string(v);
        else vars[name] = std::string(v);
        return true;
    };
    if (make)
        for (const Line& l : lines) (void)assigned(l.text, true);
    std::map<std::string, std::string> in_rule = vars;
    for (const Line& l : lines) {
        if (make && !l.text.starts_with('\t')) {
            const std::string_view s = str_trim(l.text);
            const size_t colon = s.find(':');
            if (s.empty() || s.front() == '#' || colon == std::string_view::npos || (colon + 1 < s.size() && (s[colon + 1] == '=' || s[colon + 1] == ':'))) continue;
            if (const size_t eq = s.find('='); eq < colon) continue;
            // A rule: its target and what it is made from.
            in_rule = vars;
            const auto first = [](std::string_view w) {
                w = str_trim(w);
                return std::string(w.substr(0, w.find_first_of(" \t")));
            };
            std::string_view needs = s.substr(colon + 1);
            const size_t recipe = needs.find(';');
            needs = needs.substr(0, std::min({needs.find('|'), recipe, needs.size()}));
            const std::string all = put_in(str_trim(needs), vars, make), target = first(put_in(s.substr(0, colon), vars, make));
            if (all.find('%') == std::string::npos && target.find('%') == std::string::npos) in_rule["<"] = first(all), in_rule["^"] = all, in_rule["@"] = target;
            if (recipe != std::string_view::npos)
                for (const std::vector<std::string>& c : commands_of(put_in(s.substr(colon + 2 + recipe), in_rule, make))) read_command(c, l.no, &out);
            continue;
        }
        if (!make && assigned(l.text, true)) continue;
        for (const std::vector<std::string>& c : commands_of(put_in(l.text, make ? in_rule : vars, make))) read_command(c, l.no, &out);
    }
    return out;
}

std::vector<FlashWrite> flash_writes_tcl(std::string_view text) {
    std::vector<FlashWrite> out;
    if (text.find("write_cfgmem") == std::string_view::npos) return out;
    for (const TclRan& c : tcl_run(text)) {
        if (c.words.empty() || c.words[0] != "write_cfgmem") continue;
        u64 size = 0;
        std::vector<std::string> given;
        for (size_t i = 1; i + 1 < c.words.size(); ++i) {
            const std::string& w = c.words[i];
            if (w == "-size" && flash_number(c.words[i + 1], &size)) size <<= 20, ++i;  // (MB)
            else if (w == "-loadbit" || w == "-loaddata") given.push_back(c.words[++i]);  // ("up 0x0 top.bit up 0x400000 golden.bit")
        }
        for (const std::string& g : given) {
            // (UG835: "up|down ADDRESS FILE [FILE...]" again and again, the files after the first one after another, an address hex with or without its 0x.)
            FlashWrite x;
            x.tool = "write_cfgmem", x.line = c.line, x.flash_size = size, x.together = true;
            bool placed = false;
            const std::vector<std::string> w = tcl_words(g);
            for (size_t i = 0; i < w.size(); ++i) {
                if ((w[i] == "up" || w[i] == "down") && i + 1 < w.size()) {
                    x.down = w[i] == "down", x.follows = false, x.at = w[++i];
                    placed = flash_number(x.at.starts_with("0x") || x.at.starts_with("0X") ? x.at : "0x" + x.at, &x.offset);
                    continue;
                }
                x.file = w[i];
                x.known = placed && x.file.find_first_of("$[") == std::string::npos;
                out.push_back(x);
                x.follows = true;
            }
        }
    }
    return out;
}

}  // namespace blit
