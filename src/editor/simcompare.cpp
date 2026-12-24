#include "simcompare.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <unordered_map>

#include "corereg.hpp"
#include "json.hpp"
#include "profilematch.hpp"
#include "strutil.hpp"
#include "svd.hpp"

namespace blit {

namespace {

constexpr u8 kPlain = 0, kAccent = 3, kQuiet = 4, kBad = 5;
constexpr std::string_view kHead = "blit compare record 1";

std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
u64 all_bits(u32 bits) { return bits >= 64 ? ~u64{0} : (u64{1} << bits) - 1; }

// The parts of a value that have names of their own.
struct Part {
    std::string name;
    u64 mask = 0;
    const SvdField* field = nullptr;
};
std::vector<Part> parts_of(const CompareValue& v, const Svd* svd) {
    std::vector<Part> out;
    if (v.kind == CompareValue::kInterrupt) return {{"enabled", kIrqEnabled}, {"pending", kIrqPending}, {"active", kIrqActive}, {"priority", ~u64{0} << 8}};
    const size_t dot = v.name.find('.');
    if (v.kind != CompareValue::kRegister || !svd || dot == std::string::npos) return out;
    if (const SvdRegister* r = svd->reg(std::string_view(v.name).substr(0, dot), std::string_view(v.name).substr(dot + 1)))
        for (const SvdField& f : r->fields) out.push_back({f.name, f.mask(), &f});
    return out;
}

// "TIM2.CNT at main" as its name and its point ("": any).
std::pair<std::string_view, std::string_view> pattern_of(std::string_view s) {
    s = str_trim(s);
    const size_t at = s.find(" at ");
    return at == std::string_view::npos ? std::pair{s, std::string_view()} : std::pair{str_trim(s.substr(0, at)), str_trim(s.substr(at + 4))};
}
u64 left_out_by(std::string_view pattern, const std::string& full, const std::vector<Part>& parts, const std::string& point) {
    const auto [name, where] = pattern_of(pattern);
    if (name.empty() || (!where.empty() && !display_match(where, point))) return 0;
    if (display_match(name, full)) return ~u64{0};
    u64 mask = 0;
    if (name.size() > full.size())
        for (const Part& p : parts)
            if (display_match(name, full + "." + p.name)) mask |= p.mask;
    return mask;
}

std::string value_text(const CompareValue& v) {
    if (!v.read) return "not read";
    if (v.kind != CompareValue::kInterrupt) return hex_u64(v.value, static_cast<int>(std::max<u32>(1, v.bits / 4)));
    std::string s = v.value & kIrqEnabled ? "on" : "off";
    if (v.value & kIrqEnabled || v.value >> 8) s += ", priority " + std::to_string(v.value >> 8);
    if (v.value & kIrqPending) s += ", pending";
    if (v.value & kIrqActive) s += ", active";
    return s;
}

// What differs, by the names there are for it.
std::string words_of(const CompareValue& a, const CompareValue& b, u64 differ, const std::vector<Part>& parts) {
    if (!a.read || !b.read || a.kind == CompareValue::kInterrupt) return {};
    if (a.kind == CompareValue::kCore) {
        const std::string x = core_reg_words(a.name, a.value), y = core_reg_words(b.name, b.value);
        return x.empty() || y.empty() || x == y ? std::string() : x + " / " + y;
    }
    std::string out;
    size_t more = 0, shown = 0;
    for (const Part& p : parts) {
        if (!(p.mask & differ)) continue;
        if (++shown > 4) {
            ++more;
            continue;
        }
        const auto said = [&](u64 whole) {
            const u64 v = svd_field_value(*p.field, whole);
            const std::string name = svd_value_name(*p.field, v);
            return !name.empty() ? name : v < 10 ? std::to_string(v) : hex_u64(v);
        };
        out += (out.empty() ? "" : ", ") + p.name + " " + said(a.value) + " / " + said(b.value);
    }
    return more ? out + ", +" + std::to_string(more) : out;
}

size_t cells_of(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}
std::string cut(std::string s, size_t most) {
    if (cells_of(s) <= most) return s;
    size_t at = 0;
    for (size_t n = 0; at < s.size(); ++at)
        if ((static_cast<unsigned char>(s[at]) & 0xC0) != 0x80 && ++n == most) break;
    return s.substr(0, at) + "\xE2\x80\xA6";
}
std::string point_name(const std::string& point, u32 nth) { return nth > 1 ? point + " (arrival " + std::to_string(nth) + ")" : point; }

}  // namespace

// ---------------------------------------------------------------- the file

bool compare_config_read(std::string_view text, CompareConfig* out, std::string* why) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "not JSON (at " + doc.error_where() + ")", false;
    const json::Value r = doc.root();
    if (!r.is_object()) return *why = "not an object, { \"points\": [...] }", false;
    for (const json::Value v : r) {
        const std::string key(v.key());
        const std::pair<std::string_view, std::string*> kWords[] = {{"simulator", &out->simulator}, {"board", &out->board}, {"board_config", &out->board_name}, {"reset", &out->reset}, {"program", &out->program}, {"svd", &out->svd}};
        const std::pair<std::string_view, std::vector<std::string>*> kLists[] = {{"points", &out->points}, {"registers", &out->registers}, {"leave_out", &out->leave_out}, {"devicetree", &out->devicetree}};
        if (const auto w = std::ranges::find(kWords, key, &std::pair<std::string_view, std::string*>::first); w != std::end(kWords)) {
            if (!v.is_string()) return *why = "\"" + key + "\" is a text", false;
            *w->second = std::string(v.str());
        } else if (const auto l = std::ranges::find(kLists, key, &std::pair<std::string_view, std::vector<std::string>*>::first); l != std::end(kLists)) {
            if (v.is_string()) l->second->emplace_back(v.str());
            else if (!v.is_array()) return *why = "\"" + key + "\" is a list of texts", false;
            for (const json::Value x : v) {
                if (!x.is_string()) return *why = "\"" + key + "\" is a list of texts", false;
                l->second->emplace_back(x.str());
            }
        } else if (key == "within_ms") {
            if (!v.is_number() || v.number() < 1 || v.number() > 3'600'000) return *why = "\"within_ms\" is a number of milliseconds", false;
            out->within_ms = static_cast<u32>(v.number());
        } else {
            return *why = "\"" + key + "\" is not known: simulator, board, board_config, reset, points, registers, leave_out, devicetree, program, svd and within_ms are", false;
        }
    }
    if (out->board.empty()) out->board = "probe";
    return true;
}

std::string compare_config_text(const CompareConfig& c) {
    std::string out = "{\n";
    const auto word = [&](const char* key, const std::string& v) { out += (out.size() > 2 ? ",\n  \"" : "  \"") + std::string(key) + "\": " + json::quoted(v); };
    const auto list = [&](const char* key, const std::vector<std::string>& v) {
        out += (out.size() > 2 ? ",\n  \"" : "  \"") + std::string(key) + "\": [";
        // (A line each where they are many: a list that grows a value at a time.)
        for (size_t i = 0; i < v.size(); ++i) out += (i ? "," : "") + std::string(v.size() > 4 ? "\n    " : i ? " " : "") + json::quoted(v[i]);
        out += v.size() > 4 ? "\n  ]" : "]";
    };
    if (!c.simulator.empty()) word("simulator", c.simulator);
    word("board", c.board);
    if (!c.board_name.empty()) word("board_config", c.board_name);
    if (!c.reset.empty()) word("reset", c.reset);
    if (!c.program.empty()) word("program", c.program);
    if (!c.svd.empty()) word("svd", c.svd);
    if (!c.devicetree.empty()) list("devicetree", c.devicetree);
    list("points", c.points);
    list("registers", c.registers);
    list("leave_out", c.leave_out);
    out += ",\n  \"within_ms\": " + std::to_string(c.within_ms);
    return out + "\n}\n";
}

ComparePointSaid compare_point_said(std::string_view text) {
    text = str_trim(text);
    ComparePointSaid p{std::string(text), 1};
    const size_t x = text.rfind(" x");
    if (x == std::string_view::npos) return p;
    const std::string_view n = text.substr(x + 2);
    if (n.empty() || n.size() > 4 || n.find_first_not_of("0123456789") != std::string_view::npos) return p;
    p.name = str_trim(text.substr(0, x)), p.times = std::max(1u, static_cast<u32>(std::atoi(std::string(n).c_str())));
    return p;
}

bool compare_wanted(const std::vector<std::string>& registers, std::string_view peripheral, std::string_view reg) {
    if (registers.empty()) return true;
    const std::string full = std::string(peripheral) + "." + std::string(reg);
    return std::ranges::any_of(registers, [&](const std::string& r) { return !r.empty() && (display_match(r, peripheral) || display_match(r, full)); });
}

// ---------------------------------------------------------------- a record

std::string CompareValue::full() const { return (kind == kCore ? "core." : kind == kInterrupt ? "interrupt." : "") + name; }

namespace {
constexpr std::string_view kKinds[] = {"core", "interrupt", "register"};
}

std::string compare_record_text(const CompareRecord& r) {
    // (A field each between tabs: no name has one, nor a line's end.)
    const auto clean = [](std::string s) {
        std::ranges::replace_if(s, [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
        return s;
    };
    std::string out = std::string(kHead) + "\n";
    out += "title\t" + clean(r.title) + "\nname\t" + clean(r.name) + "\nprogram\t" + clean(r.program) + "\nwhen\t" + clean(r.when) + "\n";
    for (const std::string& n : r.notes) out += "note\t" + clean(n) + "\n";
    for (const CompareStop& s : r.stops) {
        out += "stop\t" + clean(s.point) + "\t" + std::to_string(s.nth) + "\t" + hex_u64(s.pc) + "\t" + clean(s.place) + "\t" + (s.interrupts ? "interrupts" : "") + "\n";
        for (const CompareValue& v : s.values)
            out += std::string(kKinds[v.kind]) + "\t" + clean(v.name) + "\t" + std::to_string(v.bits) + "\t" + (v.read ? hex_u64(v.value) : "-") + (v.moving ? "\t" + hex_u64(v.moving) : "") + "\n";
    }
    for (const CompareRecord::Missed& m : r.missed) out += "missed\t" + clean(m.point) + "\t" + std::to_string(m.nth) + "\t" + clean(m.why) + "\n";
    return out;
}

bool compare_record_read(std::string_view text, CompareRecord* out, std::string* why) {
    *out = {};
    const std::vector<std::string_view> lines = str_split(text, '\n');
    if (lines.empty() || str_trim(lines[0]) != kHead) return *why = "not a record of a comparison", false;
    const auto number = [](std::string_view s) { return std::strtoull(std::string(s).c_str(), nullptr, 0); };
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        std::vector<std::string_view> f = str_split(lines[i], '\t');
        const std::string_view key = f[0];
        const size_t had = f.size();
        f.resize(std::max<size_t>(had, 6));
        if (key == "title") out->title = f[1];
        else if (key == "name") out->name = f[1];
        else if (key == "program") out->program = f[1];
        else if (key == "when") out->when = f[1];
        else if (key == "note") out->notes.emplace_back(f[1]);
        else if (key == "stop") out->stops.push_back({std::string(f[1]), static_cast<u32>(number(f[2])), number(f[3]), std::string(f[4]), f[5] == "interrupts", {}});
        else if (key == "missed") out->missed.push_back({std::string(f[1]), static_cast<u32>(number(f[2])), std::string(f[3])});
        else {
            const auto kind = std::ranges::find(kKinds, key);
            if (kind == std::end(kKinds) || had < 4 || out->stops.empty()) return *why = "line " + std::to_string(i + 1) + " is not one of a record's", false;
            CompareValue v;
            v.kind = static_cast<CompareValue::Kind>(kind - std::begin(kKinds)), v.name = f[1], v.bits = static_cast<u32>(number(f[2]));
            v.read = f[3] != "-", v.value = v.read ? number(f[3]) : 0, v.moving = number(f[4]);
            out->stops.back().values.push_back(std::move(v));
        }
    }
    return true;
}

// ---------------------------------------------------------------- compared

u64 compare_left_out(const std::vector<std::string>& leave_out, const CompareValue& v, const std::string& point, const Svd* svd) {
    if (leave_out.empty()) return 0;
    const std::vector<Part> parts = parts_of(v, svd);
    const std::string full = v.full();
    u64 mask = 0;
    for (const std::string& p : leave_out) mask |= left_out_by(p, full, parts, point);
    return mask;
}

size_t compare_put_back(std::vector<std::string>* leave_out, const CompareValue& v, const std::string& point, const Svd* svd) {
    const std::vector<Part> parts = parts_of(v, svd);
    return std::erase_if(*leave_out, [&](const std::string& p) { return left_out_by(p, v.full(), parts, point) != 0; });
}

bool CompareResult::same() const {
    return !differ && silent.empty() && order.empty() && std::ranges::all_of(at, [](const CompareAt& p) { return p.a && p.b; });
}

CompareResult compare_records(const CompareRecord& a, const CompareRecord& b, const std::vector<std::string>& leave_out, const Svd* svd) {
    CompareResult r;
    r.a_title = a.title, r.b_title = b.title, r.a = a.name, r.b = b.name, r.a_program = a.program, r.b_program = b.program;
    for (const CompareRecord* s : {&a, &b})
        for (const std::string& n : s->notes) r.notes.push_back(s->name + ": " + n);
    const auto stop_of = [](const CompareRecord& s, const std::string& point, u32 nth) {
        const auto it = std::ranges::find_if(s.stops, [&](const CompareStop& x) { return x.point == point && x.nth == nth; });
        return it == s.stops.end() ? nullptr : &*it;
    };
    const auto why_not = [](const CompareRecord& s, const std::string& point, u32 nth) {
        const auto it = std::ranges::find_if(s.missed, [&](const CompareRecord::Missed& x) { return x.point == point && x.nth == nth; });
        return it == s.missed.end() ? std::string() : it->why;
    };

    std::set<std::string> compared, moving, unread, left;
    std::unordered_map<std::string, std::pair<u64, u64>> last;  // what differed at the point before, by its name
    struct Quiet {
        bool zero_a = true, zero_b = true;
        std::set<std::string> differ, all;
    };
    std::map<std::string, Quiet> peripherals;
    std::vector<std::pair<std::string, u32>> order_a, order_b;

    for (const CompareStop& x : a.stops) {
        const CompareStop* y = stop_of(b, x.point, x.nth);
        CompareAt at{.point = x.point, .place = x.place, .nth = x.nth, .a = true, .b = y != nullptr, .why = {}, .rows = {}};
        if (!y) {
            at.why = why_not(b, x.point, x.nth);
            r.at.push_back(std::move(at));
            continue;
        }
        order_a.emplace_back(x.point, x.nth);
        std::unordered_map<std::string, const CompareValue*> other;
        for (const CompareValue& v : y->values) other.emplace(v.full(), &v);
        std::vector<std::pair<const CompareValue*, const CompareValue*>> pairs;
        std::vector<CompareValue> off;  // (interrupts one side alone has something to say of)
        off.reserve(x.values.size() + y->values.size());
        std::set<std::string> seen;
        for (const CompareValue& v : x.values) {
            const auto it = other.find(v.full());
            seen.insert(v.full());
            if (it != other.end()) pairs.emplace_back(&v, it->second);
            else if (v.kind == CompareValue::kInterrupt && y->interrupts) off.push_back({v.kind, v.name, v.bits, true, 0, 0}), pairs.emplace_back(&v, &off.back());
        }
        for (const CompareValue& v : y->values)
            if (v.kind == CompareValue::kInterrupt && x.interrupts && !seen.contains(v.full())) off.push_back({v.kind, v.name, v.bits, true, 0, 0}), pairs.emplace_back(&off.back(), &v);
        std::ranges::stable_sort(pairs, {}, [](const auto& p) { return p.first->kind; });

        std::unordered_map<std::string, std::pair<u64, u64>> now;
        for (const auto& [va, vb] : pairs) {
            const std::string full = va->full();
            const std::vector<Part> parts = parts_of(*va, svd);
            const u64 out = leave_out.empty() ? 0 : compare_left_out(leave_out, *va, x.point, svd);
            // (A counter's field moves as a whole, though its high bits stood still just then.)
            u64 moved = va->moving | vb->moving;
            if (moved) {
                u64 wide = 0, named = 0;
                for (const Part& p : parts) named |= p.mask, wide |= p.mask & moved ? p.mask : 0;
                moved = moved & ~named ? wide | ~named : wide;
            }
            CompareRow row{*va, *vb, 0, 0, false, {}};
            if (!va->read && !vb->read) {
                unread.insert(full);
                continue;
            }
            const u64 bits = all_bits(std::max(va->bits, vb->bits)) & ~moved;
            const u64 differ = va->read != vb->read ? bits : (va->value ^ vb->value) & bits;
            if (moved) moving.insert(full);
            if (out) left.insert(full);
            if (bits & ~out) compared.insert(full);
            row.differ = differ & ~out, row.left_out = differ & out;
            if (va->kind == CompareValue::kRegister && !(out == ~u64{0})) {
                Quiet& q = peripherals[va->name.substr(0, va->name.find('.'))];
                q.all.insert(full);
                if (va->read && va->value) q.zero_a = false;
                if (vb->read && vb->value) q.zero_b = false;
                if (row.differ) q.differ.insert(full);
            }
            if (!row.differ && !row.left_out) continue;
            row.words = words_of(*va, *vb, row.differ ? row.differ : row.left_out, parts);
            const std::pair<u64, u64> values{va->read ? va->value : ~u64{0}, vb->read ? vb->value : ~u64{0}};
            if (const auto it = last.find(full); it != last.end() && it->second == values) row.before = true;
            now[full] = values;
            if (row.differ) ++r.differ;
            at.rows.push_back(std::move(row));
        }
        last = std::move(now);
        r.at.push_back(std::move(at));
    }
    for (const CompareStop& y : b.stops) {
        if (stop_of(a, y.point, y.nth)) order_b.emplace_back(y.point, y.nth);
        else r.at.push_back({.point = y.point, .place = y.place, .nth = y.nth, .a = false, .b = true, .why = why_not(a, y.point, y.nth), .rows = {}});
    }
    // Points neither came to.
    for (const CompareRecord::Missed& m : a.missed)
        if (!stop_of(b, m.point, m.nth) && std::ranges::any_of(b.missed, [&](const CompareRecord::Missed& o) { return o.point == m.point && o.nth == m.nth; }))
            r.at.push_back({.point = m.point, .place = {}, .nth = m.nth, .a = false, .b = false, .why = m.why, .rows = {}});

    for (size_t i = 0; i < std::min(order_a.size(), order_b.size()); ++i)
        if (order_a[i] != order_b[i]) {
            r.order = r.a + " came to " + point_name(order_a[i].first, order_a[i].second) + " before " + point_name(order_b[i].first, order_b[i].second) + ", " + r.b + " the other way round";
            break;
        }
    for (const auto& [name, q] : peripherals)
        if (q.zero_a != q.zero_b && q.differ.size() >= 2) r.silent.push_back({name, q.zero_a, q.differ.size()});
    for (const CompareAt& p : r.at)
        for (const CompareRow& row : p.rows)
            if (row.differ && row.a.kind == CompareValue::kRegister && std::ranges::find(r.silent, row.a.name.substr(0, row.a.name.find('.')), &CompareResult::Silent::peripheral) != r.silent.end()) --r.differ;
    r.compared = compared.size(), r.moving = moving.size(), r.unread = unread.size(), r.left_out = left.size();
    return r;
}

// ---------------------------------------------------------------- shown

void compare_text(ChipText* out, const CompareResult& r, const CompareView& view) {
    const auto line = [&](std::string_view s, u8 st = kPlain, std::pair<i64, i64> row = {-1, 0}) { out->put(s, st), out->end(row); };
    line(r.a_title + " and " + r.b_title, kAccent);
    if (r.a_program != r.b_program) line("Not the same program: " + r.a_program + " and " + r.b_program, kBad);
    else if (!r.a_program.empty()) line(r.a_program, kQuiet);

    size_t both = 0, neither = 0;
    for (const CompareAt& p : r.at) neither += !p.a && !p.b, both += p.a && p.b && std::ranges::none_of(p.rows, [](const CompareRow& w) { return w.differ != 0; });
    const size_t came = r.at.size() - neither;
    if (r.at.empty()) line("No point was looked at");
    else if (both < came) line("They differ at " + std::to_string(came - both) + " of " + counted(came, "point", "points"), kBad);
    else if (came) line("The same at " + (came == 1 ? std::string("the one point") : "all " + std::to_string(came) + " points"));
    if (neither) line("Neither came to " + counted(neither, came ? "other point" : "point", came ? "other points" : "points"), kBad);
    std::string of = counted(r.compared, "value", "values") + " compared";
    for (const auto& [n, what] : {std::pair{r.moving, " moved while the program stood still"}, {r.left_out, r.left_out == 1 ? " is left out" : " are left out"}, {r.unread, " could not be read"}})
        if (n) of += ", " + std::to_string(n) + what;
    line(of, kQuiet);
    for (const std::string& n : r.notes) line(n, kQuiet);
    if (!r.order.empty()) line(r.order, kBad);

    const auto silent = [&](const CompareRow& w) {
        return w.a.kind == CompareValue::kRegister && std::ranges::find(r.silent, w.a.name.substr(0, w.a.name.find('.')), &CompareResult::Silent::peripheral) != r.silent.end();
    };
    // The columns, the same at every point.
    size_t name = 12, wide_a = cells_of(r.a), wide_b = cells_of(r.b);
    const auto shown = [&](const CompareRow& w) { return (w.differ ? view.whole || (!w.before && !silent(w)) : view.left); };
    for (const CompareAt& p : r.at)
        for (const CompareRow& w : p.rows)
            if (shown(w)) name = std::max(name, cells_of(w.a.full())), wide_a = std::max(wide_a, cells_of(value_text(w.a))), wide_b = std::max(wide_b, cells_of(value_text(w.b)));
    name = std::min<size_t>(name, 32);
    const size_t col_a = 4 + name + 2, col_b = col_a + wide_a + 2, col_words = col_b + wide_b + 2;

    if (!r.silent.empty()) {
        line("");
        for (size_t i = 0; i < r.silent.size(); ++i) {
            const CompareResult::Silent& s = r.silent[i];
            out->put(s.peripheral, kBad);
            out->put(" reads as zero in " + (s.in_a ? r.a : r.b) + " at every point (" + counted(s.registers, "register", "registers") + "): is it there?");
            out->end({-2, static_cast<i64>(i)});
        }
    }
    for (size_t i = 0; i < r.at.size(); ++i) {
        const CompareAt& p = r.at[i];
        const std::pair<i64, i64> own{static_cast<i64>(i), -1};
        line("");
        out->put(point_name(p.point, p.nth), kAccent);
        if (!p.place.empty() && p.place != p.point) out->put("  " + p.place, kQuiet);
        if (!p.a || !p.b) {
            out->put(!p.a && !p.b ? "  neither came here" : "  " + (p.a ? r.b : r.a) + " did not come here", kBad);
            out->end(own);
            if (!p.why.empty()) out->to(4), line(p.why, kPlain, own);
            continue;
        }
        const size_t differ = static_cast<size_t>(std::ranges::count_if(p.rows, [&](const CompareRow& w) { return w.differ && !silent(w); }));
        const size_t before = static_cast<size_t>(std::ranges::count_if(p.rows, [&](const CompareRow& w) { return w.differ && w.before && !silent(w); }));
        if (!differ) out->put("  the same", kQuiet);
        else out->put("  " + counted(differ, "differs", "differ"), kBad);
        out->end(own);
        if (std::ranges::any_of(p.rows, shown)) {
            out->to(col_a), out->put(r.a, kQuiet), out->to(col_b), out->put(r.b, kQuiet), out->end(own);
        }
        for (size_t k = 0; k < p.rows.size(); ++k) {
            const CompareRow& w = p.rows[k];
            if (!shown(w)) continue;
            const u8 st = w.differ ? kPlain : kQuiet;
            out->to(4), out->put(cut(w.a.full(), name), st);
            out->to(col_a), out->put(value_text(w.a), w.differ ? kBad : kQuiet);
            out->to(col_b), out->put(value_text(w.b), w.differ ? kBad : kQuiet);
            const std::string words = w.differ ? w.words : "left out" + (w.words.empty() ? "" : ": " + w.words);
            if (!words.empty()) out->to(col_words), out->put(words, kQuiet);
            out->end({static_cast<i64>(i), static_cast<i64>(k)});
        }
        if (before && !view.whole) out->to(4), line(std::to_string(before) + " as at the point before", kQuiet, own);
    }
    if (!view.keys) return;
    line("");
    line("x leaves out the value under the cursor, X only at its point", kQuiet);
    line("l lists what is left out, a every difference at each point", kQuiet);
    line("Enter goes to the point's source, k keeps the board's record", kQuiet);
    line("r runs both again, b the simulator against the board as it was", kQuiet);
}

}  // namespace blit
