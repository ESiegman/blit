#include "custominsn.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <mutex>

#include "calc.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string hex(u64 v, u32 digits = 1) { return hex_u64(v, static_cast<int>(digits)).substr(2); }

u64 low_bits(u32 n) { return n >= 64 ? ~0ull : (1ull << n) - 1; }

bool is_name(std::string_view s) {
    if (s.empty() || (s[0] >= '0' && s[0] <= '9')) return false;
    return std::ranges::all_of(s, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
}

bool number(std::string_view s, u32* out) {
    if (s.empty() || s.size() > 6) return false;
    u32 n = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return false;
        n = n * 10 + static_cast<u32>(c - '0');
    }
    return *out = n, true;
}

// "x#" and a first number: x0, x1, ... for each of the file's registers.
void read_registers(json::Value v, InsnRegisters* out) {
    const json::Value names = v.is_object() ? v["names"] : v;
    if (names.is_array())
        for (const json::Value n : names) out->names.emplace_back(n.str());
    else
        for (const std::string_view n : str_words(names.str())) out->names.emplace_back(n);
    for (const json::Value a : v["also"]) {
        const std::string name(a.key());
        const u32 n = static_cast<u32>(std::max<i64>(0, a.integer()));
        const size_t hash = name.find('#');
        if (hash == std::string::npos) out->also.emplace_back(name, n);
        else
            for (u32 i = n; i < out->names.size(); ++i) out->also.emplace_back(name.substr(0, hash) + std::to_string(i - n) + name.substr(hash + 1), i);
    }
    if (const std::string_view t = v["type"].str(); !t.empty()) out->type = std::string(t);
    if (const std::string_view c = v["constraint"].str(); !c.empty()) out->constraint = std::string(c);
}

// "x", "x out", "x inout": a register file, and which way.
InsnSetRule::Field read_field(std::string_view s) {
    InsnSetRule::Field f;
    const std::vector<std::string_view> w = str_words(s);
    if (!w.empty()) f.file = std::string(w[0]);
    f.written = w.size() > 1 && w[1] != "in";
    return f;
}

bool read_set(json::Value v, InsnSetRule* s, std::string* why) {
    s->id = std::string(v["id"].str()), s->title = std::string(v["title"].str());
    if (s->id.empty()) return *why = "a set without an \"id\"", false;
    if (s->title.empty()) s->title = s->id;
    const auto fail = [&](const std::string& w) { return *why = "the set " + s->id + ": " + w, false; };
    s->machine = static_cast<u16>(v["machine"].integer());
    if (!s->machine) return fail("no \"machine\" (its ELF's e_machine, a number)");
    s->unit = static_cast<u32>(v["unit"].integer(32));
    if (s->unit != 8 && s->unit != 16 && s->unit != 32) return fail("a \"unit\" is 8, 16 or 32 bits");
    s->first_high = v["first"].str() == "high";
    for (const json::Value l : v["lengths"]) {
        InsnBits b;
        const i64 bits = l.at(1).integer();
        if (!insn_bits(l.at(0).str(), &b) || b.bits != s->unit) return fail("a length is a first unit's " + std::to_string(s->unit) + " bits (0, 1 and -) and how many bits the whole has");
        if (bits < s->unit || bits > 64 || bits % s->unit) return fail("an instruction has up to 64 bits, in whole units");
        s->lengths.emplace_back(b, static_cast<u32>(bits));
    }
    for (const json::Value r : v["registers"]) {
        read_registers(r, &s->files[std::string(r.key())]);
        if (s->files[std::string(r.key())].names.empty()) return fail("the registers " + std::string(r.key()) + " have no \"names\"");
    }
    for (const json::Value f : v["fields"]) {
        const InsnSetRule::Field is = read_field(f.str());
        if (!s->files.contains(is.file)) return fail("its field " + std::string(f.key()) + " is of no registers it has: " + is.file);
        s->fields[std::string(f.key())] = is;
    }
    for (const json::Value d : v["directives"]) {
        u32 bits = 0;
        if (!number(d.key(), &bits) || !d.str().contains("{value}")) return fail("a directive is by the instruction's bits, with {value} in it");
        s->directives[bits] = std::string(d.str());
    }
    for (const json::Value r : v["room"]) {
        InsnBits b;
        if (!insn_bits(r.str(), &b) || (b.bits != s->unit && std::ranges::none_of(s->lengths, [&](const auto& l) { return l.second == b.bits; }))) return fail("its room " + std::string(r.key()) + " is not an instruction's bits (0, 1 and -)");
        s->spaces.emplace_back(b, std::string(r.key()));
    }
    s->defined = std::string(v["defined"].str());
    return true;
}

const std::vector<std::shared_ptr<const InsnSetRule>>& own_sets() {
    static const std::vector<std::shared_ptr<const InsnSetRule>> kSets = [] {
        std::vector<std::shared_ptr<const InsnSetRule>> out;
        json::Doc doc;
        if (!doc.parse(kInsnSets)) std::fprintf(stderr, "blit: its instruction sets: %s\n", doc.error_where().c_str());
        for (const json::Value v : doc.root()["sets"]) {
            auto s = std::make_shared<InsnSetRule>();
            std::string why;
            if (read_set(v, s.get(), &why)) out.push_back(std::move(s));
            else std::fprintf(stderr, "blit: its instruction sets: %s\n", why.c_str());
        }
        return out;
    }();
    return kSets;
}

// The bits a register file's numbers take.
u32 register_bits(const InsnRegisters& r) { return static_cast<u32>(std::bit_width(r.names.size() - 1)); }

// What an operand is, as the file says it: "x out", "signed*4", "pc*2",
// "unsigned+1", or its values' names.
bool read_operand(const InsnSetRule& set, json::Value v, InsnOperand* o, std::string* why) {
    if (v.is_array()) {
        o->kind = InsnOperand::kNamed;
        for (const json::Value n : v) {
            o->names.emplace_back(n.str());
            if (!is_name(o->names.back())) return *why = "the names of " + o->name + " are letters, digits and _", false;
        }
        return true;
    }
    if (!v.exists()) {
        if (const auto f = set.fields.find(o->name); f != set.fields.end()) o->kind = InsnOperand::kRegister, o->file = f->second.file, o->written = f->second.written, o->read = !o->written;
        return true;
    }
    const std::vector<std::string_view> w = str_words(v.str());
    const auto wrong = [&] {
        std::string files;
        for (const auto& [name, r] : set.files) files += name + ", ";
        return *why = o->name + " is \"" + std::string(v.str()) + "\", which is none of: " + files + "unsigned, signed, pc (each may have *4 or +1 after it), or a list of names", false;
    };
    if (w.empty()) return wrong();
    std::string_view kind = w[0];
    if (set.files.contains(std::string(kind))) {
        o->kind = InsnOperand::kRegister, o->file = std::string(kind);
        const auto f = set.fields.find(o->name);
        o->written = f != set.fields.end() && f->second.written;
        for (size_t i = 1; i < w.size(); ++i) {
            if (w[i] == "out") o->written = true;
            else if (w[i] == "in") o->written = false;
            else if (w[i] == "inout") o->written = true;
            else return wrong();
        }
        o->read = !o->written || (w.size() > 1 && w.back() == "inout");
        return true;
    }
    if (w.size() > 1) return wrong();
    const size_t sign = kind.find_first_of("*+");
    std::string_view more = sign == std::string_view::npos ? std::string_view() : kind.substr(sign);
    kind = kind.substr(0, sign);
    if (kind == "unsigned") o->kind = InsnOperand::kUnsigned;
    else if (kind == "signed") o->kind = InsnOperand::kSigned;
    else if (kind == "pc") o->kind = InsnOperand::kPcRelative;
    else return wrong();
    while (!more.empty()) {
        const char op = more[0];
        const size_t next = more.find_first_of("*+", 1);
        u32 n = 0;
        if (!number(more.substr(1, next == std::string_view::npos ? next : next - 1), &n) || (op == '*' && !n)) return wrong();
        if (op == '*') o->scale = n;
        else o->plus = n;
        more = next == std::string_view::npos ? std::string_view() : more.substr(next);
    }
    return true;
}

// An encoding: its fixed bits, and each operand's pieces.
bool read_encoding(const InsnSetRule& set, json::Value operands, CustomInsn* c, std::string* why) {
    struct Part {
        i64 operand = -1;  // (-1: fixed bits)
        InsnBits fixed;
        u32 width = 0, from = 0;
        bool cut = false;
    };
    std::vector<Part> parts;
    const auto operand = [&](std::string_view name) -> i64 {
        for (size_t i = 0; i < c->operands.size(); ++i)
            if (c->operands[i].name == name) return static_cast<i64>(i);
        InsnOperand o;
        o.name = std::string(name);
        if (!read_operand(set, operands[name], &o, why)) return -1;
        c->operands.push_back(std::move(o));
        return static_cast<i64>(c->operands.size()) - 1;
    };
    for (const std::string_view w : str_words(c->encoding)) {
        Part p;
        if (insn_bits(w, &p.fixed)) {
            p.width = p.fixed.bits;
            parts.push_back(p);
            continue;
        }
        const size_t mark = w.find_first_of(":[");
        const std::string_view name = w.substr(0, mark);
        if (!is_name(name)) return *why = "\"" + std::string(w) + "\" is not bits (0, 1 and -) nor an operand (rs1, imm:12, imm[11:5])", false;
        p.operand = operand(name);
        if (p.operand < 0) return false;
        const InsnOperand& o = c->operands[static_cast<size_t>(p.operand)];
        if (mark == std::string_view::npos) {
            if (o.kind == InsnOperand::kRegister) p.width = register_bits(set.files.at(o.file));
            else if (o.kind == InsnOperand::kNamed) p.width = std::max(1u, static_cast<u32>(std::bit_width(o.names.size() - 1)));
            else return *why = std::string(name) + " needs its width: " + std::string(name) + ":12, or " + std::string(name) + "[11:0]", false;
        } else if (w[mark] == ':') {
            if (!number(w.substr(mark + 1), &p.width) || !p.width || p.width > 64) return *why = "\"" + std::string(w) + "\": a width is 1 to 64", false;
        } else {
            const size_t colon = w.find(':', mark);
            u32 hi = 0, lo = 0;
            if (!w.ends_with(']') || !number(w.substr(mark + 1, (colon == std::string_view::npos ? w.size() - 1 : colon) - mark - 1), &hi) || (colon != std::string_view::npos && !number(w.substr(colon + 1, w.size() - colon - 2), &lo)))
                return *why = "\"" + std::string(w) + "\" is not an operand's bits (imm[11:5], imm[3])", false;
            if (colon == std::string_view::npos) lo = hi;
            if (hi < lo || hi > 63) return *why = "\"" + std::string(w) + "\": the high bit comes first", false;
            p.width = hi - lo + 1, p.from = lo, p.cut = true;
        }
        for (const Part& q : parts)
            if (q.operand == p.operand && (!q.cut || !p.cut || (p.from < q.from + q.width && q.from < p.from + p.width))) return *why = std::string(name) + " has the same bits twice", false;
        parts.push_back(p);
    }
    for (const Part& p : parts) c->is.bits += p.width;
    if (!c->is.bits) return *why = "no \"encoding\": its bits from the highest to the lowest, as in \"0000001 rs2 rs1 000 rd 0001011\"", false;
    if (c->is.bits > 64) return *why = "its encoding has " + std::to_string(c->is.bits) + " bits: 64 at most", false;
    u32 at = c->is.bits;
    for (const Part& p : parts) {
        at -= p.width;
        if (p.operand < 0) {
            c->is.mask |= p.fixed.mask << at, c->is.match |= p.fixed.match << at;
            continue;
        }
        InsnOperand& o = c->operands[static_cast<size_t>(p.operand)];
        o.pieces.push_back({at, p.width, p.from});
        o.width = std::max(o.width, p.from + p.width);
    }
    // (Its lowest bits may be left out, as a branch's: they are 0. One in the middle is a slip.)
    for (const InsnOperand& o : c->operands) {
        u32 low = 64, has = 0;
        for (const InsnOperand::Piece& p : o.pieces) low = std::min(low, p.from), has += p.width;
        if (has != o.width - low) return *why = o.name + "'s bits are not all in it: " + std::to_string(has) + " of its " + std::to_string(o.width - low) + " from " + o.name + "[" + std::to_string(o.width - 1) + "] to " + o.name + "[" + std::to_string(low) + "]", false;
    }
    return true;
}

// Its length held against what the set says of an instruction that starts so.
bool fits_length(const InsnSetRule& set, const CustomInsn& c, std::string* why) {
    std::string known;
    bool any = false;
    std::vector<u32> lengths;
    for (const auto& [b, bits] : set.lengths) lengths.push_back(bits);
    if (lengths.empty()) lengths.push_back(set.unit);
    for (const u32 l : lengths) any |= l == c.is.bits, known += (known.empty() ? "" : l == lengths.back() ? " or " : ", ") + std::to_string(l);
    if (!any) return *why = "its encoding has " + std::to_string(c.is.bits) + " bits: " + set.title + "'s instructions have " + known, false;
    const u32 shift = set.first_high ? c.is.bits - set.unit : 0;
    const u64 mask = c.is.mask >> shift & low_bits(set.unit), match = c.is.match >> shift & low_bits(set.unit);
    for (const auto& [b, bits] : set.lengths) {
        if ((match ^ b.match) & b.mask & mask) continue;  // (not like this)
        if (b.mask & ~mask) return true;                  // (its operands say)
        if (bits != c.is.bits) return *why = "a " + set.title + " instruction that starts with these bits has " + std::to_string(bits) + ", not " + std::to_string(c.is.bits), false;
        return true;
    }
    return true;
}

// What it does: "rs1 * rs2", or {"gives": "rs1 * rs2", "cycles": 3}.
bool read_model(json::Value v, CustomInsn* c, std::string* why) {
    if (!v.exists()) return true;
    InsnModel m;
    m.there = true;
    m.gives = std::string(str_trim(v.is_object() ? v["gives"].str() : v.str()));
    if (v.is_object() && v["cycles"].exists()) {
        const i64 n = v["cycles"].integer();
        if (n < 1 || n > 1000) return *why = "its model's \"cycles\" are 1 to 1000", false;
        m.cycles = static_cast<u32>(n);
    }
    const auto written = std::ranges::count_if(c->operands, &InsnOperand::written);
    if (written > 1) return *why = "a model gives one register's value, and it writes " + std::to_string(written), false;
    if (written && m.gives.empty()) return *why = "its model does not say what it writes: \"model\": \"rs1 + rs2\"", false;
    if (!written && !m.gives.empty()) return *why = "its model gives a value, and it writes no register", false;
    if (!m.gives.empty()) {
        // (Worked out once, each operand a number of its own: a slip is said here.)
        std::vector<std::pair<std::string, CalcValue>> names = {{"pc", {false, 4096, 0}}};
        for (const InsnOperand& o : c->operands) {
            if (!o.read) continue;
            const CalcValue some{false, 3 + 2 * static_cast<i64>(names.size()), 0};
            names.emplace_back(o.name, some);
            if (o.kind == InsnOperand::kRegister) names.emplace_back(o.name + "_u", some);
        }
        CalcScope scope;
        for (const auto& [n, value] : names) scope.names.emplace_back(n, value);
        CalcValue out;
        std::string wrong;
        if (!calc_eval(m.gives, &out, &wrong, &scope) && wrong != "division by zero") return *why = "its model, \"" + m.gives + "\": " + wrong, false;
    }
    c->model = std::move(m);
    return true;
}

u32 line_of(std::string_view text, size_t at) { return 1 + static_cast<u32>(std::ranges::count(text.substr(0, at), '\n')); }

}  // namespace

// ---------------------------------------------------------------- an instruction set

u32 InsnSetRule::bits_at(u32 first_unit) const {
    for (const auto& [b, bits] : lengths)
        if (b.takes(first_unit)) return bits;
    return unit;
}

u32 InsnSetRule::read(std::string_view bytes, size_t at, bool little, u64* word) const {
    const u32 each = unit / 8;
    const auto one = [&](size_t from) {
        u64 v = 0;
        for (u32 i = 0; i < each; ++i) v |= static_cast<u64>(static_cast<u8>(bytes[from + i])) << (8 * (little ? i : each - 1 - i));
        return v;
    };
    if (at > bytes.size() || bytes.size() - at < each) return 0;
    const u32 bits = bits_at(static_cast<u32>(one(at)));
    if (bytes.size() - at < bits / 8) return 0;
    *word = 0;
    for (u32 i = 0; i < bits / unit; ++i) *word |= one(at + i * each) << (first_high ? bits - unit * (i + 1) : unit * i);
    return bits;
}

// ---------------------------------------------------------------- an instruction

u64 InsnOperand::bits_of(u64 word) const {
    u64 v = 0;
    for (const Piece& p : pieces) v |= (word >> p.at & low_bits(p.width)) << p.from;
    return v;
}

i64 InsnOperand::value(u64 word) const {
    u64 v = bits_of(word);
    if ((kind == kSigned || kind == kPcRelative) && width && width < 64 && v >> (width - 1) & 1) v |= ~low_bits(width);
    return static_cast<i64>(v) * static_cast<i64>(scale) + plus;
}

const InsnOperand* CustomInsn::operand(std::string_view n) const {
    const auto it = std::ranges::find(operands, n, &InsnOperand::name);
    return it == operands.end() ? nullptr : &*it;
}

std::string CustomInsn::text(u64 word, u64 pc) const {
    std::string out;
    for (size_t i = 0; i < syntax.size(); ++i) {
        const size_t close = syntax[i] == '{' ? syntax.find('}', i) : std::string::npos;
        const InsnOperand* o = close == std::string::npos ? nullptr : operand(std::string_view(syntax).substr(i + 1, close - i - 1));
        if (!o) {
            out += syntax[i];
            continue;
        }
        i = close;
        const i64 v = o->value(word);
        const u64 n = o->bits_of(word);
        if (o->kind == InsnOperand::kRegister) {
            const std::vector<std::string>& names = set->files.at(o->file).names;
            out += n < names.size() ? names[n] : o->file + std::to_string(n);
        } else if (o->kind == InsnOperand::kNamed && n < o->names.size()) {
            out += o->names[n];
        } else if (o->kind == InsnOperand::kPcRelative) {
            out += "0x" + hex(pc + static_cast<u64>(v));
        } else {
            out += std::to_string(v);
        }
    }
    return out;
}

// ---------------------------------------------------------------- the file

bool insn_bits(std::string_view pattern, InsnBits* out) {
    InsnBits b;
    for (const char c : pattern) {
        if (c == ' ') continue;
        if (c != '0' && c != '1' && c != '-') return false;
        if (++b.bits > 64) return false;
        b.mask = b.mask << 1 | (c != '-'), b.match = b.match << 1 | (c == '1');
    }
    return b.bits ? (*out = b, true) : false;
}

InsnBook::InsnBook() : sets_(own_sets()) {}

bool InsnBook::read(const std::string& text) {
    sets_ = own_sets(), insns_.clear(), order_.clear(), faults_.clear(), watches_.clear(), header_.clear();
    json::Doc doc;
    if (!doc.parse(text)) return faults_.push_back({line_of(text, std::min(doc.error_at(), text.size())), true, "not JSON: " + doc.error_where()}), false;
    const json::Value root = doc.root();
    header_ = std::string(root["header"].str());
    std::string why;
    for (const json::Value v : root["sets"]) {
        auto s = std::make_shared<InsnSetRule>();
        if (!read_set(v, s.get(), &why)) {
            const size_t at = text.find("\"sets\"");
            faults_.push_back({line_of(text, at == std::string::npos ? 0 : at), true, why});
            continue;
        }
        // (One of blit's own described again takes its place.)
        std::erase_if(sets_, [&](const auto& have) { return have->id == s->id; });
        sets_.insert(sets_.begin(), std::move(s));
    }
    size_t from = 0;
    for (const json::Value v : root["instructions"]) {
        // (Each has an "encoding": where that is written is its line.)
        const size_t at = v["encoding"].exists() ? text.find("\"encoding\"", from) : std::string::npos;
        if (at != std::string::npos) from = at + 1;
        CustomInsn c;
        c.line = line_of(text, at == std::string::npos ? from : at);
        c.syntax = std::string(str_trim(v["syntax"].str())), c.encoding = std::string(str_trim(v["encoding"].str()));
        c.says = std::string(v["says"].str());
        const std::vector<std::string_view> w = str_words(c.syntax);
        c.name = v["name"].str().empty() ? w.empty() ? std::string() : std::string(w[0]) : std::string(v["name"].str());
        const std::string who = c.name.empty() ? "instruction " + std::to_string(insns_.size() + 1) : c.name;
        const auto fault = [&](const std::string& says, bool error = true) { faults_.push_back({c.line, error, who + ": " + says}); };
        const std::string set(v["set"].str());
        const auto s = std::ranges::find_if(sets_, [&](const auto& have) { return have->id == set; });
        if (s == sets_.end()) {
            std::string ids;
            for (const auto& have : sets_) ids += (ids.empty() ? "" : ", ") + have->id;
            fault(set.empty() ? "no \"set\": the instruction set it is in (" + ids + ")" : "no instruction set " + set + " (there are " + ids + "; another is described under \"sets\")");
            continue;
        }
        c.set = s->get();
        if (c.syntax.empty()) {
            fault("no \"syntax\": how it is written in assembly, as in \"fir.step {rd}, {rs1}, {rs2}\"");
            continue;
        }
        if (!read_encoding(*c.set, v["operands"], &c, &why) || !fits_length(*c.set, c, &why)) {
            fault(why);
            continue;
        }
        bool good = true;
        std::vector<std::string> said;
        for (size_t i = 0; (i = c.syntax.find('{', i)) != std::string::npos;) {
            const size_t close = c.syntax.find('}', i);
            const std::string n = c.syntax.substr(i + 1, close == std::string::npos ? close : close - i - 1);
            if (close == std::string::npos || !c.operand(n)) fault("its syntax has {" + n + "}, which its encoding does not"), good = false;
            said.push_back(n);
            i = close == std::string::npos ? c.syntax.size() : close + 1;
        }
        if (!good) continue;
        for (const json::Value o : v["operands"])
            if (!c.operand(o.key())) fault("its encoding has no " + std::string(o.key()), false);
        for (const InsnOperand& o : c.operands)
            if (std::ranges::find(said, o.name) == said.end()) fault("its syntax does not say " + o.name + ": it is not shown, and the assembler writes 0", false);
        // (A model that is wrong leaves the rest of it as good as it was.)
        if (!read_model(v["model"], &c, &why)) fault(why);
        // In the order they are written in assembly.
        std::ranges::stable_sort(c.operands, {}, [&](const InsnOperand& o) { return std::ranges::find(said, o.name) - said.begin(); });
        const auto room = [&](const InsnBits& b) { return b.bits == c.is.bits && !(b.mask & ~c.is.mask) && !((b.match ^ c.is.match) & b.mask); };
        if (std::ranges::any_of(c.set->spaces, [&](const auto& r) { return r.first.bits == c.is.bits; }) && std::ranges::none_of(c.set->spaces, [&](const auto& r) { return room(r.first); })) {
            std::string names;
            for (const auto& [b, name] : c.set->spaces) names += (names.empty() ? "" : ", ") + name;
            fault("outside the room " + c.set->title + " leaves for custom instructions (" + names + "): an extension may have it, now or later", false);
        }
        for (const CustomInsn& o : insns_) {
            if (o.set->machine != c.set->machine || o.is.bits != c.is.bits || ((o.is.match ^ c.is.match) & o.is.mask & c.is.mask)) continue;
            const bool narrower = o.is.mask != c.is.mask && (!(o.is.mask & ~c.is.mask) || !(c.is.mask & ~o.is.mask));
            if (!narrower) fault("the same word can be " + o.name + " (0x" + hex(o.is.match | c.is.match, c.is.bits / 4) + ")");
        }
        insns_.push_back(std::move(c));
    }
    for (u32 i = 0; i < insns_.size(); ++i) order_.push_back(i);
    std::ranges::stable_sort(order_, std::greater<>(), [&](u32 i) { return std::popcount(insns_[i].is.mask); });
    for (const json::Value v : root["watch"]) {
        InsnWatchText t;
        for (const auto& [key, to] : {std::pair{"name", &t.name}, {"clock", &t.clock}, {"insn", &t.insn}, {"pc", &t.pc}, {"start", &t.start}, {"start_id", &t.start_id}, {"done", &t.done},
                                      {"done_id", &t.done_id}, {"retired", &t.retired}, {"enters", &t.enters}, {"unless", &t.unless}})
            *to = std::string(v[key].str());
        watches_.push_back(std::move(t));
    }
    return true;
}

const InsnSetRule* InsnBook::set_of(u16 machine) const {
    for (const auto& s : sets_)
        if (s->machine == machine) return s.get();
    return nullptr;
}

const CustomInsn* InsnBook::find(u16 machine, u64 word, u32 bits) const {
    for (const u32 i : order_)
        if (insns_[i].set->machine == machine && insns_[i].is.bits == bits && insns_[i].is.takes(word)) return &insns_[i];
    return nullptr;
}

const CustomInsn* InsnBook::find(u16 machine, u64 word) const {
    for (const u32 i : order_)
        if ((!machine || insns_[i].set->machine == machine) && insns_[i].is.takes(word & low_bits(insns_[i].is.bits))) return &insns_[i];
    return nullptr;
}

const CustomInsn* InsnBook::find(u16 machine, bool little, std::string_view bytes, u64* word) const {
    // (A project may describe a second set of one machine.)
    for (const auto& s : sets_) {
        if (s->machine != machine) continue;
        const u32 bits = s->read(bytes, 0, little, word);
        const CustomInsn* c = bits ? find(machine, *word, bits) : nullptr;
        if (c && c->set == s.get()) return c;
    }
    return nullptr;
}

std::shared_ptr<const InsnBook> insn_book_of(const std::string& root) {
    static std::mutex mu;
    static std::map<std::string, std::pair<std::string, std::shared_ptr<const InsnBook>>> kept;
    std::string text;
    if (root.empty() || !fs_read(root + "/" + std::string(kInsnFile), &text, 1u << 20)) return nullptr;
    const std::lock_guard lock(mu);
    auto& [was, book] = kept[root];
    if (!book || was != text) {
        auto b = std::make_shared<InsnBook>();
        (void)b->read(text);
        was = std::move(text), book = std::move(b);
    }
    return book;
}

// ---------------------------------------------------------------- in a disassembly

namespace {

// The address an objdump's line starts with ("  80000124:\t..."), and what
// is after its colon.
bool code_line(std::string_view line, u64* at, size_t* after) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    const size_t from = i;
    u64 v = 0;
    for (; i < line.size(); ++i) {
        const char c = line[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) break;
        v = v << 4 | static_cast<u64>(d);
    }
    if (i == from || i - from > 16 || i >= line.size() || line[i] != ':') return false;
    return *at = v, *after = i + 1, true;
}

std::string only_hex(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) out += c;
        else if (c != ' ') return {};
    }
    return out;
}

}  // namespace

std::string insn_disassembly(const InsnBook& book, u16 machine, bool little, std::string_view out, const std::function<std::string_view(u64)>& bytes_at, std::vector<u64>* changed) {
    std::string to;
    if (book.insns().empty()) return std::string(out);
    to.reserve(out.size());
    u64 until = 0, since = 0;  // (inside one already said: an objdump that does not know it may go through it in halves)
    while (!out.empty()) {
        const size_t nl = out.find('\n');
        const std::string_view line = out.substr(0, nl);
        out = nl == std::string_view::npos ? std::string_view() : out.substr(nl + 1);
        u64 at = 0, word = 0;
        size_t after = 0;
        const bool code = code_line(line, &at, &after);
        if (code && at > since && at < until) continue;
        const std::string_view bytes = code ? bytes_at(at) : std::string_view();
        const CustomInsn* c = bytes.empty() ? nullptr : book.find(machine, little, bytes, &word);
        if (!c) {
            to += line;
            if (nl != std::string_view::npos) to += '\n';
            continue;
        }
        const u32 size = c->is.bits / 8;
        since = at, until = at + size;
        if (changed) changed->push_back(at);
        // The bytes, where the objdump wrote them: as a word, or as they
        // are in memory; all of it, or its first unit.
        size_t text = line.find_first_not_of(" \t", after);
        if (text == std::string_view::npos) text = line.size();
        const std::string whole = hex(word, size * 2);
        std::string memory;
        for (u32 i = 0; i < size; ++i) memory += hex(static_cast<u8>(bytes[i]), 2);
        to += line.substr(0, text);
        if (const size_t tab = line.find('\t', text); tab != std::string_view::npos) {
            const std::string raw = only_hex(str_trim(line.substr(text, tab - text)));
            const u32 unit = c->set->unit / 4;
            if (!raw.empty() && (raw == whole || raw == memory)) to += line.substr(text, tab + 1 - text);
            else if (raw.size() == unit && size * 2 > unit && (whole.starts_with(raw) || whole.ends_with(raw))) to += whole + "  \t";
        }
        std::string said = c->text(word, at);
        if (const size_t space = said.find(' '); space != std::string::npos) said[space] = '\t';
        to += said;
        if (nl != std::string_view::npos) to += '\n';
    }
    return to;
}

// ---------------------------------------------------------------- to begin with

std::string insn_first_text(u16 machine) {
    struct First {
        u16 machine;
        const char *set, *syntax, *encoding;
    };
    static constexpr First kFirst[] = {
        {243, "riscv", "my.insn {rd}, {rs1}, {rs2}", "0000000 rs2 rs1 000 rd 0001011"},
        {40, "thumb", "my.insn {rd}, {rn}, {rm}", "11101110 0100 rn rd 0000 0000 rm"},
        {92, "openrisc", "l.mine {rd}, {ra}, {rb}", "011100 rd ra rb 00000000000"},
        {8, "mips", "my.insn {rd}, {rs}, {rt}", "011100 rs rt rd 00000 010000"},
        {113, "nios2", "my.insn {rC}, {rA}, {rB}", "rA rB rC 111 00000000 110010"},
    };
    const First* f = std::ranges::find(kFirst, machine, &First::machine);
    if (f == std::end(kFirst)) f = kFirst;
    return "{\n  \"instructions\": [\n    { \"set\": \"" + std::string(f->set) + "\",\n      \"syntax\": \"" + f->syntax + "\",\n      \"encoding\": \"" + f->encoding +
           "\",\n      \"says\": \"what it does\" }\n  ]\n}\n";
}

}  // namespace blit
