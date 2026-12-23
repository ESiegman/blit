#include "itraceunit.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdlib>

#include "../core/elf.hpp"
#include "json.hpp"

namespace blit {

namespace {

// The registers as the chips' manuals and the makers' headers have them:
//   - Arm's MTB: CoreSight MTB-M0+ technical reference; where it is, the
//     chips' SVDs. The buffer starts at a multiple of its size, and POSITION
//     counts from BASE.
//   - Arm's ETM and the trace memory controller (TMC) behind it: the
//     Cortex-M7's ETM and CoreSight SoC-400's technical references; where
//     they are on an STM32H7, its reference manual (RM0433).
//   - Espressif's: ESP-IDF's soc/trace_reg.h; their packets, the ESP32-P4's
//     technical reference. The other chips' manuals are less plain on two
//     points, so both ways are tried on what is recorded ("either").
//   - The RISC-V Trace Control Interface (version 1.0, ratified): any core
//     with it, once a project says where its encoder and its RAM sink are.
constexpr const char* kBuiltIn = R"json({ "traces": [
{ "name": "Micro Trace Buffer", "format": "mtb",
  "chips": { "ATSAMD21*": { "MTB": "0x41006000" }, "ATSAMR21*": { "MTB": "0x41006000" }, "ATSAML22*": { "MTB": "0x4100A000" },
             "MKL*": { "MTB": "0xF0000000" }, "MKE*Z*": { "MTB": "0xF0000000" }, "MKV1*": { "MTB": "0xF0000000" }, "MKW01*": { "MTB": "0xF0000000" }, "EFM32HG*": { "MTB": "0xF0040000" } },
  "svd": { "MTB": "MTB" },
  "buffer": { "symbols": ["blit_trace", "mtb_buffer", "__mtb_buffer"], "power": true, "most": "0x8000" },
  "start": ["[MTB + 4] = 0", "[MTB + 8] = 0", "[MTB] = base - [MTB + 12]", "[MTB + 4] = 0x80000000 | order - 4"],
  "stop": ["[MTB + 4] &= 0x7FFFFFFF", "pointer = base + ([MTB] & size - 8)", "wrapped = [MTB] >> 2 & 1"] },

{ "name": "ETM and trace FIFO", "format": "etm4",
  "chips": { "STM32H7*": { "ETM": "0xE0041000", "TMC": "0x5C014000", "FUNNEL": "0x5C013000", "DBGMCU": "0x5C001000" } },
  "fifo": "TMC + 0x10",
  "start": ["[0xE000EDFC] |= 0x1000000", "[DBGMCU + 4] |= 0x700000",
            "[FUNNEL + 0xFB0] = 0xC5ACCE55", "[FUNNEL] |= 3",
            "[TMC + 0xFB0] = 0xC5ACCE55", "[TMC + 0x20] = 0", "wait [TMC + 0xC] & 4", "[TMC + 0x28] = 0", "[TMC + 0x304] = 0x133", "[TMC + 0x1C] = 0", "[TMC + 0x20] = 1",
            "[ETM + 0xFB0] = 0xC5ACCE55", "[ETM + 4] = 0", "wait [ETM + 0xC] & 1",
            "[ETM + 0x10] = 1", "[ETM + 0x20] = 0", "[ETM + 0x24] = 0", "[ETM + 0x2C] = 0", "[ETM + 0x34] = 8", "[ETM + 0x40] = 2",
            "[ETM + 0x80] = 0x201", "[ETM + 0x84] = 0", "[ETM + 0x88] = 0", "[ETM + 0x8C] = 0", "[ETM + 4] = 1"],
  "stop": ["[ETM + 4] = 0", "wait [ETM + 0xC] & 1", "[TMC + 0x304] = 0x1133", "[TMC + 0x304] = 0x1173", "wait [TMC + 0xC] & 4",
           "with config = [ETM + 0x10]", "with idr0 = [ETM + 0x1E0]", "with idr2 = [ETM + 0x1E8]", "with idr8 = [ETM + 0x180]",
           "size = [TMC + 4] * 4", "wrapped = [TMC + 0xC] & 1"],
  "with": { "framed": 1, "id": 2 } },

{ "name": "RISC-V trace encoder", "format": "etrace",
  "chips": { "ESP32-P4*": { "TRACE": "0x3FF04000", "CLOCK": "0x3FF04044" }, "ESP32-C5*": { "TRACE": "0x600C0000", "CLOCK": "0x600960FC" }, "ESP32-C61*": { "TRACE": "0x600C0000", "CLOCK": "0x600960D0" } },
  "buffer": { "symbols": ["blit_trace"] },
  "start": ["[CLOCK] |= 1", "[CLOCK] &= ~2", "[TRACE + 0x44] |= 1", "[TRACE + 0x20] = 2", "[TRACE + 0x3C] = 0x80", "[TRACE + 0x24] = 0",
            "[TRACE] = base", "[TRACE + 4] = limit", "[TRACE + 0xC] = 1", "[TRACE + 0x14] = 2", "[TRACE + 0x1C] = 3", "[TRACE + 0x20] = 0xD"],
  "stop": ["[TRACE + 0x20] = 6", "wait [TRACE + 0x10] & 1", "pointer = [TRACE + 8]", "wrapped = [TRACE + 0x18] >> 1 & 1"],
  "with": { "index": 1, "flags-first": 1, "privilege-bits": 1 },
  "either": [ { "delta-lsb": 0 }, { "flags-first": 0 }, { "privilege-bits": 2 }, { "flags-first": 0, "privilege-bits": 2 } ] },

{ "name": "RISC-V trace encoder", "like": "RISC-V trace encoder",
  "chips": { "ESP32-C6*": { "TRACE": "0x600C0000", "CLOCK": "0x600960FC" }, "ESP32-H2*": { "TRACE": "0x600C0000", "CLOCK": "0x600960F8" } },
  "start": ["[CLOCK] |= 1", "[CLOCK] &= ~2", "[TRACE + 0x28] = 1", "[TRACE + 0x20] = 2", "[TRACE + 0x24] = 0x80",
            "[TRACE] = base", "[TRACE + 4] = limit", "[TRACE + 0xC] = 1", "[TRACE + 0x14] = 2", "[TRACE + 0x1C] = 3", "[TRACE + 0x20] = 0xD"] },

{ "name": "RISC-V trace control interface", "format": "etrace",
  "buffer": { "symbols": ["blit_trace"] },
  "start": ["[SINK] = 1", "wait [SINK] & 1", "[SINK + 0x10] = base", "[SINK + 0x14] = 0", "[SINK + 0x18] = limit - 4", "[SINK + 0x1C] = 0", "[SINK + 0x20] = base", "[SINK + 0x24] = 0", "[SINK] = 0x13",
            "[ENCODER] = 1", "wait [ENCODER] & 1", "[ENCODER + 8] = 0", "[ENCODER] = 0x210061", "[ENCODER] = 0x210067"],
  "stop": ["[ENCODER] &= ~4", "[ENCODER] &= ~2", "wait [ENCODER] & 8", "[SINK] &= ~2", "wait [SINK] & 8", "pointer = [SINK + 0x20] & ~3", "wrapped = [SINK + 0x20] & 1"],
  "either": [ { "support-bits": 1 } ] },

{ "name": "RISC-V trace control interface, its own memory", "like": "RISC-V trace control interface",
  "buffer": {}, "fifo": "SINK + 0x40",
  "start": ["[SINK] = 1", "wait [SINK] & 1", "[SINK + 0x20] = 0", "[SINK] = 3",
            "[ENCODER] = 1", "wait [ENCODER] & 1", "[ENCODER + 8] = 0", "[ENCODER] = 0x210061", "[ENCODER] = 0x210067"],
  "stop": ["[ENCODER] &= ~4", "[ENCODER] &= ~2", "wait [ENCODER] & 8", "[SINK] &= ~2", "wait [SINK] & 8", "pointer = [SINK + 0x20] & ~3", "wrapped = [SINK + 0x20] & 1",
           "[SINK + 0x28] = pointer * wrapped", "size = pointer + wrapped * (size - pointer)"] }
] })json";

// ---------------------------------------------------------------- sums

class Sum {
public:
    Sum(std::string_view s, const std::map<std::string, u64>& names, const std::map<u64, u32>& read) : s_(s), names_(names), read_(read) {}
    u64 all() {
        const u64 v = level(0);
        space();
        if (at_ < s_.size()) fail("\"" + std::string(s_.substr(at_)) + "\" is left over");
        return v;
    }
    std::optional<u64> need;
    std::string why;

private:
    struct Op {
        std::string_view text;
        int level;
    };
    void fail(std::string w) {
        if (why.empty()) why = std::move(w);
        at_ = s_.size();
    }
    void space() {
        while (at_ < s_.size() && s_[at_] == ' ') ++at_;
    }
    bool take(char c) {
        space();
        if (at_ >= s_.size() || s_[at_] != c) return false;
        ++at_;
        return true;
    }
    u64 level(int from) {
        static constexpr Op kOps[] = {{"|", 0}, {"&", 1}, {"==", 2}, {"!=", 2}, {"<<", 3}, {">>", 3}, {"+", 4}, {"-", 4}, {"*", 5}};
        if (from > 5) return one();
        u64 v = level(from + 1);
        for (;;) {
            space();
            const Op* op = nullptr;
            for (const Op& o : kOps)
                if (s_.substr(at_).starts_with(o.text)) op = &o;
            if (!op || op->level != from) return v;
            at_ += op->text.size();
            const u64 b = level(from + 1);
            switch (op->text[0]) {
                case '|': v |= b; break;
                case '&': v &= b; break;
                case '=': v = v == b; break;
                case '!': v = v != b; break;
                case '<': v = b < 64 ? v << b : 0; break;
                case '>': v = b < 64 ? v >> b : 0; break;
                case '+': v += b; break;
                case '-': v -= b; break;
                default: v *= b;
            }
        }
    }
    u64 one() {
        if (take('~')) return ~one();
        if (take('-')) return 0 - one();
        if (take('(')) {
            const u64 v = level(0);
            if (!take(')')) fail("a ) is missing");
            return v;
        }
        if (take('[')) {
            const u64 a = level(0);
            if (!take(']')) fail("a ] is missing");
            if (need || !why.empty()) return 0;
            if (const auto r = read_.find(a); r != read_.end()) return r->second;
            need = a;
            return 0;
        }
        space();
        const size_t from = at_;
        while (at_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[at_])) || s_[at_] == '_')) ++at_;
        const std::string word(s_.substr(from, at_ - from));
        if (word.empty()) return fail(at_ < s_.size() ? "\"" + std::string(s_.substr(at_)) + "\" is no value" : "a value is missing"), 0;
        if (std::isdigit(static_cast<unsigned char>(word[0]))) {
            char* end = nullptr;
            const u64 v = std::strtoull(word.c_str(), &end, 0);
            if (*end) fail("\"" + word + "\" is no number");
            return v;
        }
        const auto i = names_.find(word);
        if (i == names_.end()) return fail("nothing says what " + word + " is"), 0;
        return i->second;
    }
    std::string_view s_;
    const std::map<std::string, u64>& names_;
    const std::map<u64, u32>& read_;
    size_t at_ = 0;
};

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    return s;
}

// ---------------------------------------------------------------- the file

std::string plain(std::string_view name) {
    std::string s;
    for (const char c : name)
        if (c != '-' && c != '_' && c != ' ') s += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
bool like(std::string_view pattern, std::string_view name) {
    if (pattern.empty()) return name.empty();
    if (pattern[0] != '*') return !name.empty() && pattern[0] == name[0] && like(pattern.substr(1), name.substr(1));
    for (size_t i = 0; i <= name.size(); ++i)
        if (like(pattern.substr(1), name.substr(i))) return true;
    return false;
}

bool number(const json::Value& v, u64* out) {
    if (v.is_number()) return *out = static_cast<u64>(v.integer()), true;
    std::string why;
    std::optional<u64> need;
    const auto n = v.is_string() ? it_sum(v.str(), {}, {}, &need, &why) : std::nullopt;
    if (n) *out = *n;
    return n.has_value();
}
bool numbers(const json::Value& v, std::map<std::string, u64>* out) {
    bool good = true;
    for (const json::Value m : v) good &= number(m, &(*out)[std::string(m.key())]);
    return good;
}
void strings(const json::Value& v, std::vector<std::string>* out) {
    if (!v.exists()) return;
    out->clear();
    for (const json::Value s : v) out->emplace_back(s.str());
}

}  // namespace

std::optional<u64> it_sum(std::string_view text, const std::map<std::string, u64>& names, const std::map<u64, u32>& read, std::optional<u64>* need, std::string* why) {
    Sum s(text, names, read);
    const u64 v = s.all();
    if (!s.why.empty()) return *why = s.why, std::nullopt;
    if (s.need) return *need = s.need, std::nullopt;
    return v;
}

std::vector<ItUnit> it_units(std::string_view text, const std::vector<ItUnit>& before, std::string* why) {
    std::vector<ItUnit> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "it is no JSON (" + doc.error_where() + ")", out;
    if (!doc.root()["traces"].is_array()) return out;
    for (const json::Value v : doc.root()["traces"]) {
        ItUnit u;
        const std::string name(v["name"].str());
        auto wrong = [&](const std::string& w) { *why += (why->empty() ? "" : "; ") + (name.empty() ? std::string("a unit with no name") : "\"" + name + "\"") + " " + w; };
        if (const json::Value l = v["like"]; l.exists()) {
            const ItUnit* from = nullptr;
            for (const std::vector<ItUnit>* all : {&before, static_cast<const std::vector<ItUnit>*>(&out)})
                for (const ItUnit& b : *all)
                    if (!from && b.name == l.str()) from = &b;
            if (!from) {
                wrong("is like \"" + std::string(l.str()) + "\", which there is none of");
                continue;
            }
            u = *from;
            u.chips.clear();
        }
        u.name = name;
        if (v["format"].exists()) u.format = v["format"].str();
        bool good = numbers(v["let"], &u.let) && numbers(v["with"], &u.with);
        for (const json::Value c : v["chips"]) good &= numbers(c, &u.chips.emplace_back(std::string(c.key()), std::map<std::string, u64>()).second);
        for (const json::Value s : v["svd"]) u.svd[std::string(s.key())] = s.str();
        strings(v["start"], &u.start);
        strings(v["stop"], &u.stop);
        if (const json::Value b = v["buffer"]; b.exists()) {
            u.symbols.clear();
            strings(b["symbols"], &u.symbols);
            if (b["power"].exists()) u.power = b["power"].boolean();
            if (b["most"].exists()) good &= number(b["most"], &u.most);
            if (b["base"].exists()) good &= number(b["base"], &u.let["base"]);
            if (b["size"].exists()) good &= number(b["size"], &u.let["size"]);
        }
        if (v["fifo"].exists()) u.fifo = v["fifo"].str();
        if (v["either"].exists()) u.either.clear();
        for (const json::Value e : v["either"]) good &= numbers(e, &u.either.emplace_back());
        if (!good) wrong("has a number that is none");
        else if (!it_format(u.format)) wrong("has the format \"" + u.format + "\", which blit does not read");
        else if (u.start.empty() || u.stop.empty()) wrong("does not say how it is started and stopped");
        else out.push_back(std::move(u));
    }
    return out;
}

const std::vector<ItUnit>& it_built_in() {
    static const std::vector<ItUnit> kUnits = [] {
        std::string why;
        return it_units(kBuiltIn, {}, &why);
    }();
    return kUnits;
}

const ItUnit* it_unit_of(const std::vector<ItUnit>& units, const std::vector<std::string>& chips, const std::map<std::string, u64>& peripherals, std::map<std::string, u64>* names) {
    for (const ItUnit& u : units) {
        for (const auto& [pattern, let] : u.chips)
            for (const std::string& chip : chips)
                if (!chip.empty() && like(plain(pattern), plain(chip))) {
                    *names = let;
                    names->insert(u.let.begin(), u.let.end());
                    return &u;
                }
        std::map<std::string, u64> found = u.let;
        bool all = !u.svd.empty();
        for (const auto& [name, peripheral] : u.svd) {
            const auto p = peripherals.find(peripheral);
            if (p == peripherals.end()) all = false;
            else found[name] = p->second;
        }
        if (all) return *names = std::move(found), &u;
    }
    return nullptr;
}

bool it_buffer(const ItUnit& u, const Elf& program, std::map<std::string, u64>* names, std::string* why) {
    if (!u.fifo.empty()) return true;
    u64 base = 0, size = 0;
    if (names->contains("base") && names->contains("size")) base = (*names)["base"], size = (*names)["size"];
    for (const std::string& name : u.symbols) {
        if (size) break;
        for (const ElfSymbol& s : program.symbols())
            if (s.name == name && s.size) base = s.value, size = s.size;
    }
    if (u.most && size > u.most) size = u.most;
    if (u.power && size) {  // the largest block in it that will do
        const u64 end = base + size;
        for (u64 block = std::bit_floor(size);; block /= 2) {
            const u64 from = (base + block - 1) & ~(block - 1);
            if (block < 16) size = 0;
            else if (from + block > end) continue;
            else base = from, size = block;
            break;
        }
    } else size &= ~u64{3};
    if (!size) {
        const std::string name = u.symbols.empty() ? "" : u.symbols[0];
        *why = name.empty() ? "its description names no buffer"
                            : "it writes into the chip's RAM, and the program keeps no room for it. Add this to it: " + std::string(u.power ? "__attribute__((aligned(4096), used))" : "__attribute__((aligned(4), used))") +
                                  " unsigned char " + name + "[4096];";
        return false;
    }
    (*names)["base"] = base, (*names)["size"] = size, (*names)["limit"] = base + size;
    (*names)["order"] = static_cast<u64>(std::bit_width(size) - 1);
    return true;
}

ItSequence::Act ItSequence::ask() {
    while (at_ < steps_.size()) {
        const std::string_view step = trimmed(steps_[at_]);
        std::string why;
        std::optional<u64> need;
        auto failed = [&](const std::string& w) { return Act{Act::kFailed, 0, 0, "\"" + std::string(step) + "\": " + w}; };
        auto value = [&](std::string_view s) { return it_sum(s, names_, read_, &need, &why); };
        auto next = [&] { ++at_, read_.clear(), waited_ = 0; };
        if (step.starts_with("wait ")) {
            const auto v = value(step.substr(5));
            if (!v && need) return asked_ = *need, Act{Act::kRead, *need, 0, {}};
            if (!v) return failed(why);
            if (*v) {
                next();
                continue;
            }
            if (++waited_ >= kPatience) return failed("waited for it in vain");
            read_.clear();
            continue;
        }
        // The "=" of the step: not one of "==", "!=".
        size_t eq = 0, depth = 0;
        for (; eq < step.size(); ++eq) {
            if (step[eq] == '[' || step[eq] == '(') ++depth;
            else if ((step[eq] == ']' || step[eq] == ')') && depth) --depth;
            else if (step[eq] == '=' && !depth) break;
        }
        if (!eq || eq >= step.size()) return failed("it is no step");
        const char op = step[eq - 1] == '|' || step[eq - 1] == '&' ? step[eq - 1] : ' ';
        const std::string_view to = trimmed(step.substr(0, eq - (op != ' '))), from = step.substr(eq + 1);
        const bool memory = to.starts_with('[') && to.ends_with(']');
        const auto v = value(from);
        if (!v && !need) return failed(why);
        std::optional<u64> addr;
        if (v && memory) {
            addr = value(to.substr(1, to.size() - 2));
            if (!addr && !need) return failed(why);
            if (addr && op != ' ' && !read_.contains(*addr)) need = addr;
        }
        if (need) return asked_ = *need, Act{Act::kRead, *need, 0, {}};
        if (!memory) {
            if (to.empty() || op != ' ') return failed("it is no step");
            names_[std::string(to)] = *v;
            next();
            continue;
        }
        const u32 old = op == ' ' ? 0 : read_[*addr];
        const u32 now = op == '|' ? old | static_cast<u32>(*v) : op == '&' ? old & static_cast<u32>(*v) : static_cast<u32>(*v);
        next();
        return Act{Act::kWrite, *addr, now, {}};
    }
    return {};
}

ItRecording it_recorded(const ItUnit& u, const std::map<std::string, u64>& names, std::string memory) {
    ItRecording r;
    r.format = u.format, r.chip = u.name, r.with = u.with, r.either = u.either;
    for (const auto& [name, value] : names)
        if (name.starts_with("with ")) r.with[name.substr(5)] = value;
    auto get = [&](const char* name, u64 otherwise) {
        const auto i = names.find(name);
        return i == names.end() ? otherwise : i->second;
    };
    r.wrapped = get("wrapped", 0);
    if (!u.fifo.empty()) {  // (it gives the oldest first, and ones when it has no more)
        while (memory.ends_with("\xFF\xFF\xFF\xFF")) memory.resize(memory.size() - 4);
        return r.bytes = std::move(memory), r;
    }
    const u64 base = get("base", 0), at = std::min<u64>(get("pointer", base) - base, memory.size());
    r.bytes = (r.wrapped ? memory.substr(at) : std::string()) + memory.substr(0, at);
    return r;
}

}  // namespace blit
