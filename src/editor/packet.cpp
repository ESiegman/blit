// Packets by their fields (packet.hpp).
#include "packet.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>

#include "calc.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string number_text(double v) {
    if (v == std::floor(v) && std::fabs(v) < 9e15) return std::to_string(static_cast<i64>(v));
    char b[40];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}

// A value as it is written in the file: a string, or a number as it is.
std::string value_text(const json::Value& v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_number()) return number_text(v.number());
    if (v.type() == json::Type::Bool) return v.boolean() ? "1" : "0";
    return {};
}

bool numeric(const FrameField& f) { return f.kind == 'u' || f.kind == 'i' || f.kind == 'f'; }

// $NAME is a value kept: a name of the calculator's from here on, or its
// text where the value is no number's.
bool work_out(const PacketField& f, std::string_view text, const PacketValues& kept, CalcValue* out, std::string* why) {
    std::string expr;
    for (const char c : text)
        if (c != '$') expr += c;
    CalcScope scope;
    scope.exact_divide = f.frame.kind == 'f' || f.frame.scale != 1;
    for (const auto& [name, v] : f.names) scope.names.emplace_back(name, CalcValue{false, v, 0});
    for (const auto& [name, v] : kept) {
        if (text.find("$" + name) == std::string_view::npos) continue;
        CalcValue n;
        std::string no;
        if (!calc_eval(v, &n, &no)) return *why = "$" + name + " is \"" + v + "\", not a number", false;
        scope.names.emplace_back(name, n);
    }
    std::string no;
    if (calc_eval(expr, out, &no, &scope)) return true;
    return *why = "\"" + std::string(text) + "\": " + no, false;
}

double real(const CalcValue& v) { return v.is_float ? v.f : static_cast<double>(v.i); }

void put_bytes(u64 v, u32 size, bool big, std::string* out) {
    for (u32 i = 0; i < size; ++i) *out += static_cast<char>(v >> (8 * (big ? size - 1 - i : i)));
}

// Text that is one kept value whole ("$challenge"), given back; else null.
const std::string* whole_kept(std::string_view text, const PacketValues& kept) {
    if (!text.starts_with('$')) return nullptr;
    const auto it = kept.find(text.substr(1));
    return it == kept.end() ? nullptr : &it->second;
}

bool field_bytes(const PacketField& f, const std::string& text, const PacketValues& kept, std::string* out, std::string* why) {
    const FrameField& d = f.frame;
    const auto no = [&](const std::string& what) { return *why = d.name + ": " + what, false; };
    if (!numeric(d)) {
        std::string b, said;
        const std::string* const k = whole_kept(text, kept);
        const std::string& t = k ? *k : text;
        if (d.kind == 'b' ? !hex_bytes(t, &b) : d.kind == 'c' && !macro_bytes(t, &b, &said)) return no(d.kind == 'b' ? "\"" + t + "\" is not hex bytes" : said);
        if (!d.rest) {
            if (b.size() > d.size) return no(std::to_string(b.size()) + " bytes, and there is room for " + std::to_string(d.size));
            if (d.kind == 'b' && !b.empty() && b.size() < d.size) return no(std::to_string(b.size()) + (b.size() == 1 ? " byte" : " bytes") + " where there are " + std::to_string(d.size));
            b.resize(d.size, '\0');
        }
        *out += b;
        return true;
    }
    CalcValue v;
    std::string said;
    if (!text.empty() && !work_out(f, text, kept, &v, &said)) return no(said);
    if (d.kind == 'f') {
        const double x = real(v) / d.scale;
        u64 raw = 0;
        if (d.size == 4) {
            const float y = static_cast<float>(x);
            u32 r;
            std::memcpy(&r, &y, 4);
            raw = r;
        } else {
            std::memcpy(&raw, &x, 8);
        }
        put_bytes(raw, d.size, d.big, out);
        return true;
    }
    if (d.scale != 1) v = {true, 0, real(v) / d.scale};
    if (v.is_float) {
        const double r = std::round(v.f);
        if (!(std::fabs(r) < 9.2e18)) return no(text + " does not fit " + packet_type(d));
        if (d.scale == 1 && r != v.f) return no(text + " is no whole number");
        v = {false, static_cast<i64>(r), 0};
    }
    const u32 bits = d.size * 8;
    const bool fits = bits == 64 || (d.kind == 'u' ? static_cast<u64>(v.i) >> bits == 0 : v.i >= -(i64{1} << (bits - 1)) && v.i < i64{1} << (bits - 1));
    if (!fits) {
        const double most = d.kind == 'u' ? std::ldexp(1.0, static_cast<int>(bits)) - 1 : std::ldexp(1.0, static_cast<int>(bits) - 1) - 1;
        return no((text.empty() ? std::to_string(v.i) : text) + " does not fit " + packet_type(d) + " (" + number_text((d.kind == 'u' ? 0 : -most - 1) * d.scale) + " to " + number_text(most * d.scale) + ")");
    }
    put_bytes(static_cast<u64>(v.i), d.size, d.big, out);
    return true;
}

}  // namespace

std::string packet_hex(std::string_view bytes) {
    std::string out;
    char b[8];
    for (const char c : bytes) std::snprintf(b, sizeof b, "%s%02X", out.empty() ? "" : " ", static_cast<u8>(c)), out += b;
    return out;
}

std::string packet_type(const FrameField& f) {
    if (!numeric(f)) return std::string(f.kind == 'b' ? "bytes" : f.kind == 'c' ? "text" : "skip") + (f.rest ? "" : " " + std::to_string(f.size));
    return std::string(1, f.kind) + std::to_string(f.size * 8) + (f.size == 1 ? "" : f.big ? "be" : "le");
}

const PacketField* PacketSpec::field(std::string_view n) const {
    for (const PacketField& f : fields)
        if (f.frame.name == n && f.frame.kind != 's') return &f;
    return nullptr;
}

size_t PacketSpec::fixed_size() const {
    size_t n = frame.start.size() + frame.crc.size();
    for (const PacketField& f : fields) {
        if (f.frame.rest) return 0;
        n += f.frame.size;
    }
    return n;
}

const PacketLink* PacketBook::link(std::string_view n) const {
    const auto it = std::ranges::find(links, n, &PacketLink::name);
    return it == links.end() ? nullptr : &*it;
}
const PacketSpec* PacketBook::packet(std::string_view n) const {
    const auto it = std::ranges::find(packets, n, &PacketSpec::name);
    return it == packets.end() ? nullptr : &*it;
}
const PacketSequence* PacketBook::sequence(std::string_view n) const {
    const auto it = std::ranges::find(sequences, n, &PacketSequence::name);
    return it == sequences.end() ? nullptr : &*it;
}

// ---------------------------------------------------------------- the file

namespace {

bool link_read(const json::Value& v, const std::string& name, PacketLink* out, std::string* why) {
    PacketLink l;
    l.name = name;
    const auto at = [&](const char* key, PacketLink::Kind kind) {
        if (!v[key].exists()) return false;
        l.kind = kind;
        l.at = std::string(v[key].str());
        for (const json::Value a : v[key]["command"]) l.command.emplace_back(a.str());
        return true;
    };
    if (!at("serial", PacketLink::kSerial) && !at("can", PacketLink::kCan) && !at("spi", PacketLink::kSpi))
        return *why = name + ": a link says where it is: \"serial\", \"can\" or \"spi\"", false;
    if (l.command.empty() ? l.at.empty() || l.at.starts_with('-') : l.kind != PacketLink::kSpi) return *why = name + ": no device is said", false;
    if (l.kind == PacketLink::kSerial) l.framing = value_text(v["baud"]) + (v["framing"].exists() ? " " + std::string(v["framing"].str()) : "");
    const double hz = v[l.kind == PacketLink::kCan ? "bitrate" : "hz"].number(l.kind == PacketLink::kSpi ? 1'000'000 : 0);
    if (hz < 0 || hz > 4e9) return *why = name + ": not a clock: " + number_text(hz), false;
    l.hz = static_cast<u32>(hz);
    l.mode = static_cast<int>(v["mode"].integer(0));
    if (l.mode < 0 || l.mode > 3) return *why = name + ": an SPI mode is 0 to 3", false;
    l.cs = static_cast<int>(v["cs"].integer(0));
    const std::string fill = value_text(v["fill"]);
    l.fill = static_cast<u8>(std::strtoul(fill.c_str(), nullptr, 0));
    *out = std::move(l);
    return true;
}

bool can_id_read(const json::Value& v, u32* id) {
    const std::string t = value_text(v);
    char* end = nullptr;
    const unsigned long long n = std::strtoull(t.c_str(), &end, 0);
    if (t.empty() || *end || n > 0x1FFFFFFF) return false;
    *id = static_cast<u32>(n);
    return true;
}

bool packet_spec_read(const json::Value& v, const std::string& name, const PacketBook& book, PacketSpec* out, std::string* why) {
    PacketSpec p;
    p.name = name;
    p.link = std::string(v["link"].str());
    const i64 port = v["port"].integer(0);
    if (port < 0 || port > 65535) return *why = name + ": no port is " + std::to_string(port), false;
    p.port = static_cast<u16>(port);
    if (p.link.empty() && !port && book.links.size() == 1) p.link = book.links.front().name;
    const PacketLink* const link = book.link(p.link);
    if (!link && !(p.link.empty() && port)) return *why = name + (p.link.empty() ? ": which \"link\" is it for? (or which \"port\", for one that is only read in packet captures)" : ": no link called " + p.link), false;
    if (!frame_spec_read(v, name, &p.frame, why, true)) return false;
    if (link && link->kind == PacketLink::kCan) {
        if (!can_id_read(v["id"], &p.id)) return *why = name + ": on CAN a packet has an \"id\" (\"0x123\")", false;
        p.extended = v["extended"].boolean(p.id > 0x7FF);
        if (p.id > 0x7FF && !p.extended) return *why = name + ": the id does not fit 11 bits, and it is not extended", false;
        if (p.fixed_size() > 64) return *why = name + ": " + std::to_string(p.fixed_size()) + " bytes, and a CAN frame has 8 (64 with CAN FD)", false;
    }
    size_t rest = 0;
    for (size_t i = 0; i < p.frame.fields.size(); ++i) {
        const json::Value j = v["fields"].at(i);
        PacketField f;
        f.frame = p.frame.fields[i];
        f.fixed = j["is"].exists();
        f.value = value_text(j[f.fixed ? "is" : "value"]);
        for (const json::Value n : j["values"]) f.names.emplace_back(std::string(n.key()), n.is_string() ? static_cast<i64>(std::strtoll(std::string(n.str()).c_str(), nullptr, 0)) : n.integer());
        if (f.frame.scale == 0) return *why = name + ": " + f.frame.name + "'s scale is 0", false;
        rest += f.frame.rest;
        p.fields.push_back(std::move(f));
    }
    if (rest > 1) return *why = name + ": two fields are both the rest of it", false;
    if (rest && !p.fields.back().frame.rest) return *why = name + ": the field that is the rest of it is its last", false;
    std::string bytes;
    if (!packet_build(p, {}, {}, &bytes, why)) return *why = name + ": " + *why, false;
    *out = std::move(p);
    return true;
}

bool step_read(const json::Value& v, const PacketBook& book, PacketStep* out, std::string* why) {
    PacketStep s;
    s.send = std::string(v["send"].str()), s.expect = std::string(v["expect"].str());
    s.wait_ms = static_cast<int>(std::clamp<i64>(v["wait"].integer(0), 0, 3'600'000));
    s.timeout_ms = static_cast<int>(std::clamp<i64>(v["timeout"].integer(1000), 1, 600'000));
    s.retries = static_cast<int>(std::clamp<i64>(v["retries"].integer(0), 0, 1000));
    s.overlap = v["overlap"].boolean(false);
    if (s.send.empty() && s.expect.empty() && !v["wait"].exists()) return *why = "it says none of \"send\", \"expect\" and \"wait\"", false;
    for (const std::string& n : {s.send, s.expect})
        if (!n.empty() && !book.packet(n)) return *why = "no packet called " + n, false;
    for (const std::string& n : {s.send, s.expect})
        if (!n.empty() && book.packet(n)->link.empty()) return *why = n + " has no \"link\": it is only read in packet captures", false;
    const PacketSpec* const to = book.packet(s.send);
    const PacketSpec* const from = book.packet(s.expect);
    for (const json::Value w : v["with"]) {
        const std::string f(w.key());
        if (!to || !to->field(f)) return *why = (to ? s.send + " has no field " : std::string("nothing is sent with ")) + f, false;
        s.with[f] = value_text(w);
    }
    for (const json::Value w : v["where"]) {
        const std::string f(w.key());
        if (!from || !from->field(f)) return *why = (from ? s.expect + " has no field " : std::string("nothing is expected with ")) + f, false;
        std::vector<std::string> any;
        for (const json::Value a : w)
            if (w.is_array()) any.push_back(value_text(a));
        if (!w.is_array()) any.push_back(value_text(w));
        s.where.emplace_back(f, std::move(any));
    }
    const json::Value keep = v["keep"];
    const auto kept = [&](const std::string& name, const std::string& f) {
        if (!from || !from->field(f)) return *why = (from ? s.expect + " has no field " : std::string("nothing is expected, to keep ")) + f, false;
        s.keep.emplace_back(name, f);
        return true;
    };
    if (keep.is_string() && !kept(std::string(keep.str()), std::string(keep.str()))) return false;
    if (keep.is_array() || keep.is_object())
        for (const json::Value k : keep)
            if (!kept(std::string(keep.is_array() ? k.str() : k.key()), std::string(k.str()))) return false;
    if (from) {
        const PacketLink* const l = book.link(from->link);
        const bool ends = from->fixed_size() || std::ranges::any_of(from->fields, [](const PacketField& f) { return f.frame.length; });
        if (l->kind == PacketLink::kSpi && !from->fixed_size()) return *why = "how much to read for a " + s.expect + " is not known: over SPI a reply is of a fixed size", false;
        if (l->kind != PacketLink::kCan && !ends) return *why = "where a " + s.expect + " ends cannot be told: it has no length field, and its last field is all the rest", false;
        if (to && to->link != from->link && l->kind == PacketLink::kSpi) return *why = "an SPI device answers on its own link", false;
    }
    if (s.retries && !from) return *why = "\"retries\" is for a step that expects something", false;
    *out = std::move(s);
    return true;
}

}  // namespace

PacketBook packet_book_read(std::string_view text, std::vector<std::string>* errors) {
    PacketBook b;
    json::Doc doc;
    if (!doc.parse(std::string(text))) {
        errors->push_back("it is not JSON (" + doc.error_where() + ")");
        return b;
    }
    std::string why;
    for (const json::Value v : doc.root()["links"]) {
        PacketLink l;
        if (link_read(v, std::string(v.key()), &l, &why)) b.links.push_back(std::move(l));
        else errors->push_back(why);
    }
    for (const json::Value v : doc.root()["packets"]) {
        PacketSpec p;
        if (packet_spec_read(v, std::string(v.key()), b, &p, &why)) b.packets.push_back(std::move(p));
        else errors->push_back(why);
    }
    for (const json::Value v : doc.root()["sequences"]) {
        PacketSequence s;
        s.name = std::string(v.key());
        s.times = static_cast<int>(std::clamp<i64>(v["times"].integer(1), 1, 1'000'000));
        bool ok = true;
        for (const json::Value st : v.is_array() ? v : v["steps"]) {
            PacketStep step;
            if (!step_read(st, b, &step, &why)) {
                errors->push_back(s.name + ", step " + std::to_string(s.steps.size() + 1) + ": " + why);
                ok = false;
                break;
            }
            s.steps.push_back(std::move(step));
        }
        if (ok && s.steps.empty()) errors->push_back(s.name + ": no steps"), ok = false;
        if (ok) b.sequences.push_back(std::move(s));
    }
    return b;
}

std::string packet_book_example() {
    return R"json({
  "links": {
    "mcu": {"serial": "board", "baud": 115200}
  },
  "packets": {
    "read": {
      "link": "mcu",
      "start": "AA 55",
      "fields": [
        {"name": "len", "type": "u8", "length": true},
        {"name": "cmd", "type": "u8", "is": 1},
        {"name": "sensor", "type": "u8", "value": "TEMP", "values": {"TEMP": 0, "VOLTS": 1}}
      ],
      "crc": "crc16-modbus"
    },
    "reading": {
      "link": "mcu",
      "start": "AA 55",
      "fields": [
        {"name": "len", "type": "u8", "length": true},
        {"name": "cmd", "type": "u8", "is": "0x81"},
        {"name": "status", "type": "u8", "values": {"OK": 0, "BUSY": 1}},
        {"name": "value", "type": "i16le", "scale": 0.1}
      ],
      "crc": "crc16-modbus"
    }
  },
  "sequences": {
    "both sensors": [
      {"send": "read", "expect": "reading", "where": {"status": "OK", "value": "-40..85"}, "timeout": 500, "retries": 2},
      {"wait": 100},
      {"send": "read", "with": {"sensor": "VOLTS"}, "expect": "reading", "where": {"status": "OK", "value": ">= 3.0"}}
    ]
  }
}
)json";
}

// ---------------------------------------------------------------- bytes

bool packet_build(const PacketSpec& p, const PacketValues& with, const PacketValues& kept, std::string* out, std::string* why) {
    for (const auto& [name, v] : with) {
        const PacketField* const f = p.field(name);
        if (!f) return *why = p.name + " has no field " + name, false;
        if (f->frame.length) return *why = name + ": it counts the bytes after it, which blit does", false;
    }
    std::string b = p.frame.start;
    size_t length_at = std::string::npos;
    const FrameField* length = nullptr;
    for (const PacketField& f : p.fields) {
        if (f.frame.length) {
            length_at = b.size(), length = &f.frame;
            b.append(f.frame.size, '\0');
            continue;
        }
        const auto it = with.find(f.frame.name);
        if (!field_bytes(f, it != with.end() ? it->second : f.value, kept, &b, why)) return false;
    }
    if (length) {
        const i64 n = static_cast<i64>(b.size() - length_at - length->size) - length->adjust;
        if (n < 0 || (length->size < 8 && static_cast<u64>(n) >> (8 * length->size))) return *why = length->name + ": a length of " + std::to_string(n) + " does not fit it", false;
        std::string l;
        put_bytes(static_cast<u64>(n), length->size, length->big, &l);
        b.replace(length_at, l.size(), l);
    }
    if (p.frame.crc.bits) {
        const u32 c = crc_of(p.frame.crc, std::string_view(b).substr(p.frame.crc_with_start ? 0 : p.frame.start.size()));
        put_bytes(c, p.frame.crc.size(), p.frame.crc_big, &b);
    }
    *out = std::move(b);
    return true;
}

const PacketRead::Field* PacketRead::field(std::string_view n) const {
    const auto it = std::ranges::find(fields, n, &Field::name);
    return it == fields.end() ? nullptr : &*it;
}

std::string PacketRead::words() const {
    std::string s;
    for (const Field& f : fields) s += (s.empty() ? "" : " ") + f.name + "=" + f.text;
    return s;
}

bool packet_read(const PacketSpec& p, std::string_view bytes, PacketRead* out, std::string* why) {
    *out = {};
    const FrameSpec& s = p.frame;
    if (!bytes.starts_with(s.start)) return *why = "other start bytes", false;
    const size_t crc = s.crc.size();
    if (bytes.size() < s.start.size() + crc) return *why = "only " + std::to_string(bytes.size()) + " bytes", false;
    const std::string_view body = bytes.substr(0, bytes.size() - crc);
    size_t at = s.start.size();
    for (const PacketField& pf : p.fields) {
        const FrameField& f = pf.frame;
        const size_t n = f.rest ? body.size() - at : f.size;
        if (at + n > body.size()) return *why = "only " + std::to_string(bytes.size()) + " bytes", false;
        const std::string_view b = body.substr(at, n);
        at += n;
        if (f.length && static_cast<i64>(bytes_value(b, f.big)) + f.adjust != static_cast<i64>(body.size() - at)) return *why = f.name + " says another length", false;
        if (f.kind == 's') continue;
        PacketRead::Field r{f.name, frame_value(f, b), {}, 0, 0};
        r.raw = r.text;
        r.at = static_cast<u32>(at - n), r.size = static_cast<u32>(n);
        if (f.kind == 'u' || f.kind == 'i') {
            FrameField plain = f;
            plain.scale = 1;
            const std::string whole = frame_value(plain, b);
            if (f.scale == 1)
                for (const auto& [name, v] : pf.names)
                    if (whole == std::to_string(v)) r.text = name;
        } else if (f.kind == 'f') {
            char t[40];
            const double v = std::strtod(r.text.c_str(), nullptr);
            std::snprintf(t, sizeof t, "%.9g", v);
            r.raw = t;
        }
        if (pf.fixed) {
            std::string want, no;
            if (field_bytes(pf, pf.value, {}, &want, &no) && want != b) return *why = f.name + " is " + r.text + ", not " + pf.value, false;
        }
        out->fields.push_back(std::move(r));
    }
    if (at != body.size()) return *why = std::to_string(body.size() - at) + " bytes too many", false;
    if (crc && static_cast<u32>(bytes_value(bytes.substr(body.size()), s.crc_big)) != crc_of(s.crc, body.substr(s.crc_with_start ? 0 : s.start.size())))
        return *why = "its CRC is wrong", out->crc_wrong = true, false;
    return true;
}

bool packet_check(const PacketField& f, const PacketRead::Field& got, std::string_view want, const PacketValues& kept, std::string* why) {
    why->clear();
    want = str_trim(want);
    if (!numeric(f.frame)) {
        const bool other = want.starts_with("!=");
        if (other) want = str_trim(want.substr(2));
        const std::string* const k = whole_kept(want, kept);
        std::string a, b;
        const std::string t = k ? *k : std::string(want);
        if (f.frame.kind == 'b') {
            if (!hex_bytes(t, &b)) return *why = f.frame.name + ": \"" + t + "\" is not hex bytes", false;
            (void)hex_bytes(got.raw, &a);
        } else {
            a = got.raw, b = t;
        }
        return (a == b) != other;
    }
    CalcValue v;
    const auto num = [&](std::string_view t) -> std::optional<double> {
        std::string no;
        if (work_out(f, str_trim(t), kept, &v, &no)) return real(v);
        *why = f.frame.name + ": " + no;
        return {};
    };
    // (A scaled value, or a float's, is as near as its own step.)
    const double x = std::strtod(got.raw.c_str(), nullptr);
    const double near = f.frame.kind == 'f' ? std::max(std::fabs(x) * 1e-6, 1e-12) : f.frame.scale != 1 ? std::fabs(f.frame.scale) * 0.5 : 0;
    if (const size_t dots = want.find(".."); dots != std::string_view::npos) {
        const auto a = num(want.substr(0, dots)), b = num(want.substr(dots + 2));
        return a && b && x >= *a - near && x <= *b + near;
    }
    constexpr std::string_view kOps[] = {"!=", ">=", "<=", "==", ">", "<"};
    std::string_view op = "==";
    for (const std::string_view o : kOps)
        if (want.starts_with(o)) {
            op = o, want.remove_prefix(o.size());
            break;
        }
    const auto y = num(want);
    if (!y) return false;
    // (Whole ones exactly: 64 bits are more than a double holds.)
    const bool whole = f.frame.scale == 1 && f.frame.kind != 'f' && !v.is_float;
    const bool same = whole ? got.raw == (f.frame.kind == 'u' ? std::to_string(static_cast<u64>(v.i)) : std::to_string(v.i)) : std::fabs(x - *y) <= near;
    if (op == "==") return same;
    if (op == "!=") return !same;
    if (op == ">=") return same || x > *y;
    if (op == "<=") return same || x < *y;
    return !same && (op == ">" ? x > *y : x < *y);
}

}  // namespace blit
