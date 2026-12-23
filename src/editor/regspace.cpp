#include "regspace.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "json.hpp"
#include "svreg.hpp"

namespace blit {

namespace {

std::string upper(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return o;
}

bool ends_nocase(std::string_view s, std::string_view end) { return s.size() >= end.size() && upper(s.substr(s.size() - end.size())) == upper(end); }

std::string_view leaf(std::string_view path) { return path.substr(path.rfind('/') == std::string_view::npos ? 0 : path.rfind('/') + 1); }

std::string hex(u64 v, int digits = 1) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%0*llx", digits, static_cast<unsigned long long>(v));
    return b;
}

bool number(std::string_view s, u64* v) {
    std::string d;
    for (const char c : s)
        if (c != '_' && !std::isspace(static_cast<unsigned char>(c))) d += c;
    if (d.empty()) return false;
    const bool hexa = d.starts_with("0x") || d.starts_with("0X");
    char* end = nullptr;
    *v = std::strtoull(d.c_str(), &end, hexa ? 16 : 10);
    return *end == 0;
}

// ---------------------------------------------------------------- the kinds of file

// SystemRDL's and IP-XACT's maps (svreg.hpp) as the SVD's own terms.
struct AccessWord {
    std::string_view word, access, modified;
    bool read_clears = false;
};
constexpr AccessWord kAccess[] = {
    {"RO", "read-only", ""},
    {"WO", "write-only", ""},
    {"W1", "read-writeOnce", ""},
    {"W1C", "read-write", "oneToClear"},
    {"W1S", "read-write", "oneToSet"},
    {"W1T", "read-write", "oneToToggle"},
    {"W0C", "read-write", "zeroToClear"},
    {"W0S", "read-write", "zeroToSet"},
    {"W0T", "read-write", "zeroToToggle"},
    {"WC", "read-write", "clear"},
    {"WS", "read-write", "set"},
    {"WO1C", "write-only", "oneToClear"},
    {"WO1S", "write-only", "oneToSet"},
    {"WO1T", "write-only", "oneToToggle"},
    {"WO0C", "write-only", "zeroToClear"},
    {"WO0S", "write-only", "zeroToSet"},
    {"WO0T", "write-only", "zeroToToggle"},
    {"WOC", "write-only", "clear"},
    {"WOS", "write-only", "set"},
    {"RC", "read-only", "", true},
    {"RS", "read-only", "", true},
    {"WRC", "read-write", "", true},
    {"WRS", "read-write", "", true},
};
const AccessWord& access_of(std::string_view word) {
    static constexpr AccessWord kPlain{"RW", "read-write", ""};
    for (const AccessWord& a : kAccess)
        if (a.word == word) return a;
    return kPlain;
}

bool read_map(std::string_view path, std::string_view text, RegFile* out, std::string* why) {
    RegMap m;
    if (!reg_read(path, text, &m, why)) return false;
    out->svd.device = m.name;
    for (const RegBlock& b : m.blocks) {
        SvdPeripheral p;
        p.name = m.blocks.size() == 1 && !m.name.empty() ? m.name : b.name;
        p.base = b.base;
        std::vector<RegFile::Lines>& lines = out->lines.emplace_back();
        for (const Reg& r : b.regs) {
            SvdRegister s;
            s.name = r.name, s.description = r.desc;
            s.address = b.base + r.offset, s.size = r.width, s.reset = r.reset;
            const AccessWord& a = access_of(r.access);
            s.access = a.access, s.modified = a.modified, s.read_clears = s.read_changes = a.read_clears;
            s.reset_mask = 0;
            for (const RegField& f : r.fields) {
                if (f.has_reset) s.reset_mask |= (f.width >= 64 ? ~u64{0} : (u64{1} << f.width) - 1) << f.lsb;
                const AccessWord& fa = access_of(f.access);
                SvdField x;
                x.name = f.name, x.description = f.desc, x.lsb = f.lsb, x.width = f.width;
                x.access = fa.access, x.modified = fa.modified;
                s.read_clears |= fa.read_clears, s.read_changes |= fa.read_clears;
                s.fields.push_back(std::move(x));
            }
            p.registers.push_back(std::move(s));
            lines.push_back({r.line, r.from ? r.from : r.line});
        }
        out->svd.peripherals.push_back(std::move(p));
    }
    return true;
}

bool read_svd(std::string_view, std::string_view text, RegFile* out, std::string* why) { return svd_read(text, &out->svd, why); }

// LiteX's CSRs, as both of its files have them: each bank's base, and each
// register's place, how many words of the CSR bus it takes, and its access.
struct Csr {
    std::string name, type;
    u64 address = 0, words = 1;
};
struct CsrFile {
    std::vector<std::pair<std::string, u64>> bases;
    std::vector<Csr> registers;
    std::map<std::string, std::string> constants;
};
bool csrs(const CsrFile& f, RegFile* out, std::string* why) {
    if (f.bases.empty() || f.registers.empty()) return *why = "it names no CSRs", false;
    const auto constant = [&](const char* name, u64 otherwise) {
        const auto it = f.constants.find(name);
        u64 v = 0;
        return it != f.constants.end() && number(it->second, &v) && v ? v : otherwise;
    };
    const u32 width = static_cast<u32>(std::min<u64>(constant("config_csr_data_width", 32), 64));
    const u64 step = std::max<u64>(1, constant("config_csr_alignment", 32) / 8);
    const bool low_first = std::ranges::any_of(f.constants, [](const auto& c) { return c.first.starts_with("config_csr_ordering") && (c.first.ends_with("little") || c.second == "little"); });
    for (const auto& [name, base] : f.bases) out->svd.peripherals.push_back({.name = name, .description = {}, .group = {}, .base = base, .registers = {}});
    for (const Csr& c : f.registers) {
        // (The bank whose name is the longest that the register's starts with.)
        SvdPeripheral* bank = nullptr;
        for (SvdPeripheral& p : out->svd.peripherals)
            if (c.name.size() > p.name.size() + 1 && c.name.starts_with(p.name) && c.name[p.name.size()] == '_' && (!bank || p.name.size() > bank->name.size())) bank = &p;
        if (!bank) continue;
        const std::string own = c.name.substr(bank->name.size() + 1);
        const u64 words = std::clamp<u64>(c.words, 1, 1024);
        for (u64 w = 0; w < words; ++w) {
            // (One wider than the bus is a word after another, the highest first unless the SoC was built the other way.)
            const u64 part = low_first ? w : words - 1 - w;
            SvdRegister r;
            r.name = own;
            if (words > 1) r.name += "[" + std::to_string((part + 1) * width - 1) + ":" + std::to_string(part * width) + "]";
            r.address = c.address + w * step;
            r.size = width;
            r.reset_mask = 0;  // (neither file says it)
            r.access = c.type == "ro" ? "read-only" : "read-write";
            bank->registers.push_back(std::move(r));
        }
    }
    std::erase_if(out->svd.peripherals, [](const SvdPeripheral& p) { return p.registers.empty(); });
    if (out->svd.peripherals.empty()) return *why = "it names no CSRs", false;
    return true;
}

bool read_csr_json(std::string_view, std::string_view text, RegFile* out, std::string* why) {
    json::Doc d;
    if (!d.parse(std::string(text))) return *why = "not JSON at " + d.error_where(), false;
    CsrFile f;
    const auto num = [](json::Value v) {
        u64 n = 0;
        return v.is_string() ? (number(v.str(), &n) ? n : 0) : static_cast<u64>(v.number());
    };
    for (const json::Value b : d.root()["csr_bases"]) f.bases.emplace_back(b.key(), num(b));
    for (const json::Value r : d.root()["csr_registers"]) f.registers.push_back({std::string(r.key()), std::string(r["type"].str()), num(r["addr"]), num(r["size"])});
    for (const json::Value c : d.root()["constants"]) f.constants[std::string(c.key())] = c.is_string() ? std::string(c.str()) : c.is_number() ? std::to_string(static_cast<i64>(c.number())) : "";
    return csrs(f, out, why);
}

bool read_csr_csv(std::string_view, std::string_view text, RegFile* out, std::string* why) {
    CsrFile f;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        while (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        std::vector<std::string> cell;
        for (size_t i = 0; i <= l.size();) {
            const size_t c = std::min(l.find(',', i), l.size());
            cell.emplace_back(l.substr(i, c - i));
            i = c + 1;
        }
        cell.resize(std::max<size_t>(cell.size(), 5));
        u64 v = 0, n = 1;
        if (cell[0] == "csr_base" && number(cell[2], &v)) f.bases.emplace_back(cell[1], v);
        else if (cell[0] == "csr_register" && number(cell[2], &v)) number(cell[3], &n), f.registers.push_back({cell[1], cell[4], v, n});
        else if (cell[0] == "constant") f.constants[cell[1]] = cell[2];
    }
    return csrs(f, out, why);
}

// A kind of file, a row each: the endings its files have, what is near the
// start of one ("" nothing more is asked), and its reader.
struct Format {
    std::string_view ends, has;
    bool (*read)(std::string_view path, std::string_view text, RegFile* out, std::string* why);
};
constexpr Format kFormats[] = {
    {".rdl", "", read_map},
    {".xml", "ipxact:", read_map},
    {".xml", "spirit:", read_map},
    {".ipxact", "", read_map},
    {".svd", "<device", read_svd},
    {".xml", "<device", read_svd},
    {".json", "\"csr_bases\"", read_csr_json},
    {".csv", "csr_base,", read_csr_csv},
};
const Format* format_of(std::string_view path, std::string_view head) {
    for (const Format& f : kFormats)
        if (ends_nocase(path, f.ends) && (f.has.empty() || head.substr(0, 4096).find(f.has) != std::string_view::npos)) return &f;
    return nullptr;
}

std::string bits_of(const json::Value& v) { return v.is_string() ? std::string(v.str()) : std::string(); }

u64 bytes_of(const SvdRegister& r) { return std::max<u64>(1, (u64{r.size} + 7) / 8); }

// A register's name without what the readers made of it: "dma.chan[2]", "load[63:32]".
std::string plain_name(std::string_view reg) {
    reg.remove_prefix(reg.rfind('.') == std::string_view::npos ? 0 : reg.rfind('.') + 1);
    return std::string(reg.substr(0, reg.find('[')));
}

// The register a line of an SVD, a csr.json or a csr.csv is about: its
// peripheral's name and its own, or LiteX's of both ("", "timer0_en").
std::pair<std::string, std::string> named_on(std::string_view text, u32 line) {
    size_t at = 0;
    for (u32 n = 1; n < line && at < text.size(); ++n) at = std::min(text.find('\n', at), text.size() - 1) + 1;
    const std::string_view upto = text.substr(0, text.find('\n', at)), l = upto.substr(std::min(at, upto.size()));
    const auto name_in = [&](std::string_view open) -> std::string {
        const size_t p = upto.rfind(open);
        if (p == std::string_view::npos) return {};
        const size_t n = text.find("<name>", p), e = text.find('<', n == std::string_view::npos ? n : n + 6);
        return e == std::string_view::npos ? std::string() : std::string(text.substr(n + 6, e - n - 6));
    };
    if (text.substr(0, 4096).find("<device") != std::string_view::npos) return {name_in("<peripheral"), name_in("<register")};
    for (const auto& [open, close] : {std::pair{'"', '"'}, {',', ','}})
        if (const size_t p = l.find(open); p != std::string_view::npos)
            if (const size_t e = l.find(close, p + 1); e != std::string_view::npos) return {{}, std::string(l.substr(p + 1, e - p - 1))};
    return {};
}

}  // namespace

const std::initializer_list<std::string_view> kRegFileEnds = {".rdl", ".xml", ".ipxact", ".svd", "csr.json", "csr.csv"};

bool reg_file_is(std::string_view path, std::string_view head) { return format_of(path, head) != nullptr; }

bool reg_file_read(std::string_view path, std::string_view text, RegFile* out, std::string* why) {
    *out = {};
    const Format* f = format_of(path, text);
    if (!f) return *why = "not a register map blit knows (SystemRDL, IP-XACT, SVD, LiteX's csr.json or csr.csv)", false;
    if (!f->read(path, text, out, why)) return false;
    out->lines.resize(out->svd.peripherals.size());
    for (size_t i = 0; i < out->lines.size(); ++i) out->lines[i].resize(out->svd.peripherals[i].registers.size());
    return true;
}

// ---------------------------------------------------------------- .blit/registers.json

bool reg_config_read(std::string text, RegConfig* out, std::string* why) {
    *out = {};
    json::Doc d;
    if (!d.parse(std::move(text))) return *why = "not JSON at " + d.error_where(), false;
    const json::Value root = d.root();
    for (const json::Value m : root["maps"]) {
        RegMapUse u;
        u.file = m.is_string() ? std::string(m.str()) : bits_of(m["file"]);
        u.name = bits_of(m["name"]);
        if (u.file.empty()) return *why = "a map with no \"file\"", false;
        const json::Value b = m["base"];
        if (b.is_number()) u.base = static_cast<u64>(b.number());
        else if (b.is_string() && !number(b.str(), &u.base)) return *why = u.file + "'s \"base\" is no number: " + std::string(b.str()), false;
        out->maps.push_back(std::move(u));
    }
    const json::Value b = root["bridge"];
    BusBridge& g = out->bridge;
    g.kind = b.is_string() ? std::string(b.str()) : bits_of(b["kind"]);
    if (!bits_of(b["host"]).empty()) g.host = bits_of(b["host"]);
    g.port = static_cast<int>(b["port"].integer(0));
    g.server = bits_of(b["server"]), g.core = bits_of(b["core"]), g.read = bits_of(b["read"]), g.write = bits_of(b["write"]);
    return true;
}

std::string reg_config_text(const RegConfig& c) {
    const auto quoted = [](const std::string& s) {
        std::string q = "\"";
        for (const char ch : s) {
            if (ch == '"' || ch == '\\') q += '\\';
            q += ch;
        }
        return q + "\"";
    };
    std::string out = "{\n  \"maps\": [\n";
    for (size_t i = 0; i < c.maps.size(); ++i) {
        const RegMapUse& m = c.maps[i];
        out += "    { \"file\": " + quoted(m.file) + (m.name.empty() ? "" : ", \"name\": " + quoted(m.name)) + ", \"base\": " + quoted(hex(m.base, 8)) + " }" + (i + 1 < c.maps.size() ? "," : "") + "\n";
    }
    out += "  ],\n  \"bridge\": { \"kind\": " + quoted(c.bridge.kind);
    if (c.bridge.host != BusBridge{}.host) out += ", \"host\": " + quoted(c.bridge.host);
    if (c.bridge.port) out += ", \"port\": " + std::to_string(c.bridge.port);
    for (const auto& [key, v] : {std::pair{"server", &c.bridge.server}, {"core", &c.bridge.core}, {"read", &c.bridge.read}, {"write", &c.bridge.write}})
        if (!v->empty()) out += ", \"" + std::string(key) + "\": " + quoted(*v);
    return out + " }\n}\n";
}

// ---------------------------------------------------------------- the space

RegSpace::RegSpace(const std::vector<RegMapText>& files, RegConfig config) : config_(std::move(config)) {
    struct Read {
        const RegMapText* from = nullptr;
        RegFile file;
        size_t fields = 0;
    };
    std::vector<Read> read;
    for (const RegMapText& f : files) {
        Read r{&f, {}, 0};
        std::string why;
        if (!reg_file_read(f.path, f.text, &r.file, &why)) {
            notes_.push_back(std::string(leaf(f.path)) + ": " + why);
            continue;
        }
        for (const SvdPeripheral& p : r.file.svd.peripherals)
            for (const SvdRegister& s : p.registers) r.fields += s.fields.size();
        read.push_back(std::move(r));
    }
    struct Put {
        const Read* read = nullptr;
        size_t peripheral = 0;
        SvdPeripheral p;
    };
    std::vector<Put> put;
    const auto place_map = [&](const Read& r, const std::string& name, u64 base) {
        for (size_t i = 0; i < r.file.svd.peripherals.size(); ++i) {
            SvdPeripheral p = r.file.svd.peripherals[i];
            if (!name.empty()) p.name = r.file.svd.peripherals.size() == 1 ? name : name + "_" + p.name;
            if (p.name.empty()) p.name = std::string(leaf(r.from->path).substr(0, leaf(r.from->path).find('.')));
            p.base += base;
            for (SvdRegister& s : p.registers) s.address += base;
            put.push_back({&r, i, std::move(p)});
        }
    };
    if (!config_.maps.empty()) {
        for (const RegMapUse& u : config_.maps) {
            const auto it = std::ranges::find_if(read, [&](const Read& r) { return r.from->path == u.file || r.from->path.ends_with("/" + u.file); });
            if (it != read.end()) place_map(*it, u.name, u.base);
            else if (std::ranges::none_of(files, [&](const RegMapText& f) { return f.path == u.file || f.path.ends_with("/" + u.file); })) notes_.push_back(u.file + ": no such file");
        }
    } else {
        // (One SoC described twice, by its SVD and its csr.json: each
        // peripheral from the file that says the most of it.)
        std::ranges::stable_sort(read, std::greater{}, &Read::fields);
        for (const Read& r : read) {
            const size_t had = put.size();
            place_map(r, {}, 0);
            for (size_t i = put.size(); i-- > had;)
                if (std::any_of(put.begin(), put.begin() + static_cast<std::ptrdiff_t>(had), [&](const Put& o) { return o.p.base == put[i].p.base && upper(o.p.name) == upper(put[i].p.name); }))
                    put.erase(put.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    std::ranges::stable_sort(put, {}, [](const Put& x) { return x.p.base; });
    auto svd = std::make_shared<Svd>();
    std::set<std::string> names;
    for (Put& x : put) {
        const std::string name = x.p.name;
        for (int n = 2; !names.insert(upper(x.p.name)).second; ++n) x.p.name = name + "_" + std::to_string(n);
        std::ranges::copy(x.read->file.svd.interrupts, std::back_inserter(svd->interrupts));
        svd->peripherals.push_back(std::move(x.p));
    }
    svd_mark_reads_change(svd.get(), {});
    for (size_t i = 0; i < put.size(); ++i) {
        const SvdPeripheral& p = svd->peripherals[i];
        for (size_t k = 0; k < p.registers.size(); ++k) {
            const SvdRegister& r = p.registers[k];
            by_address_.push_back({r.address, r.address + bytes_of(r), {&p, &r}});
            const RegFile::Lines at = put[i].read->file.lines[put[i].peripheral][k];
            places_[&r] = {put[i].read->from->path, at.name, at.from};
        }
    }
    std::ranges::stable_sort(by_address_, {}, &Entry::begin);
    // (Two maps in one place: the bus cannot tell them apart.)
    std::set<std::pair<const SvdPeripheral*, const SvdPeripheral*>> said;
    for (size_t i = 0; i + 1 < by_address_.size(); ++i) {
        const Entry &a = by_address_[i], &b = by_address_[i + 1];
        if (a.at.peripheral == b.at.peripheral || b.begin >= a.end || !said.insert({a.at.peripheral, b.at.peripheral}).second) continue;
        notes_.push_back(a.at.peripheral->name + " and " + b.at.peripheral->name + " are both at " + hex(b.begin) + ": .blit/registers.json can say where each is (\"base\")");
    }
    svd_ = std::move(svd);
}

RegSpace::At RegSpace::at(u64 address) const {
    const std::vector<At> all = among(address, 1);
    return all.empty() ? At{} : all.front();
}

std::vector<RegSpace::At> RegSpace::among(u64 address, u64 n) const {
    std::vector<At> out;
    // (No register is wider than 1 KB: those that start further before end before it.)
    auto it = std::ranges::lower_bound(by_address_, address < 1024 ? 0 : address - 1024, {}, &Entry::begin);
    for (; it != by_address_.end() && it->begin < address + n; ++it)
        if (it->end > address) out.push_back(it->at);
    return out;
}

const SvdPeripheral* RegSpace::peripheral(std::string_view name) const {
    const std::string want = upper(name);
    for (const SvdPeripheral& p : svd_->peripherals)
        if (upper(p.name) == want) return &p;
    return nullptr;
}

RegSpace::At RegSpace::named(std::string_view full) const {
    // (A register's own name may have dots in it: "dma.chan[0].ctrl".)
    for (size_t dot = full.find('.'); dot != std::string_view::npos; dot = full.find('.', dot + 1)) {
        const SvdPeripheral* p = peripheral(full.substr(0, dot));
        if (!p) continue;
        const std::string want = upper(full.substr(dot + 1));
        for (const SvdRegister& r : p->registers)
            if (upper(r.name) == want) return {p, &r};
    }
    return {};
}

u64 RegSpace::on_port(const SvdPeripheral& p, u64 address) const {
    u64 end = p.base;
    for (const SvdRegister& r : p.registers) end = std::max(end, r.address + bytes_of(r));
    if (address >= p.base && address < end) return address;
    u64 span = 1;
    while (span < end - p.base) span <<= 1;
    return p.base + (address < span ? address : address & (std::max<u64>(span, 4096) - 1));
}

RegSpace::Place RegSpace::place(const SvdRegister& r) const {
    const auto it = places_.find(&r);
    return it == places_.end() ? Place{} : it->second;
}

std::vector<RegSpace::At> RegSpace::on_line(std::string_view file, u32 line, std::string_view text) const {
    // (The last that starts at or before it: a description goes on to the next one's.)
    std::vector<At> out;
    u32 best = 0;
    bool lines = false;
    for (const Entry& e : by_address_) {
        const Place& p = places_.at(e.at.reg);
        if (p.file != file || !p.line) continue;
        lines = true;
        if (p.from > line || p.from < best) continue;
        if (p.from > best) out.clear(), best = p.from;
        out.push_back(e.at);
    }
    if (lines) return out;
    // (A kind whose reader does not say where: the names in the text.)
    const auto [peripheral, reg] = named_on(text, line);
    if (reg.empty()) return out;
    for (const Entry& e : by_address_) {
        if (places_.at(e.at.reg).file != file) continue;
        const std::string own = plain_name(e.at.reg->name);
        const std::string& whose = e.at.peripheral->name;  // (with its own name in it, where the map or a second of that name gave it another)
        if (peripheral.empty() ? reg.ends_with("_" + own) && whose.find(reg.substr(0, reg.size() - own.size() - 1)) != std::string::npos
                               : whose.find(peripheral) != std::string::npos && own == plain_name(reg))
            out.push_back(e.at);
    }
    return out;
}

u32 reg_line(std::string_view text, std::string_view peripheral, std::string_view reg) {
    const std::string own = plain_name(reg);
    const auto line_at = [&](size_t at) { return static_cast<u32>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')) + 1; };
    // An SVD's: its name's element after its peripheral's.
    if (const size_t p = text.find("<name>" + std::string(peripheral) + "</name>"); p != std::string_view::npos)
        for (const char* open : {"<name>", "<displayName>"})
            if (const size_t r = text.find(open + own + "<", p); r != std::string_view::npos) return line_at(r);
    // LiteX's: "timer0_en", a key or a cell.
    const std::string flat = std::string(peripheral) + "_" + own;
    for (const std::string& want : {"\"" + flat + "\"", "," + flat + ","})
        if (const size_t r = text.find(want); r != std::string_view::npos) return line_at(r);
    return 0;
}

std::string reg_full(const RegSpace::At& a) { return a ? a.peripheral->name + "." + a.reg->name : std::string(); }

std::string reg_access(const SvdRegister& r, const SvdField* f) {
    const std::string& a = f && !f->access.empty() ? f->access : r.access;
    const std::string& m = f && !f->modified.empty() ? f->modified : r.modified;
    if (!f && r.read_clears) return a == "read-write" ? "WRC" : "RC";
    for (const AccessWord& w : kAccess)
        if (w.modified == m && !w.read_clears && (w.access == a || (!m.empty() && a.empty()))) return std::string(w.word);
    return "RW";
}

// ---------------------------------------------------------------- a bus's transfers in words

std::string bus_words(const RegSpace& space, const SvdPeripheral* port, const BusAccess& a, std::map<const SvdRegister*, u64>* seen) {
    const u64 at = port ? space.on_port(*port, a.address) : a.address;
    std::vector<std::string> said;
    for (const RegSpace::At& x : space.among(at, a.bytes.size())) {
        const SvdRegister& r = *x.reg;
        if (port && x.peripheral != port) continue;
        const u32 bytes = static_cast<u32>(std::min<u64>(bytes_of(r), 8));
        u64 value = 0, touched = 0;
        bool unknown = false;
        for (u32 b = 0; b < bytes; ++b) {
            const u64 lane = r.address + b - at;  // (wraps past the end where it is before the bus's first byte)
            if (lane >= a.bytes.size() || a.bytes[lane] == BusAccess::kIdle) continue;
            touched |= u64{0xff} << (8 * b);
            if (a.bytes[lane] == BusAccess::kUnknown) unknown = true;
            else value |= static_cast<u64>(a.bytes[lane]) << (8 * b);
        }
        if (!touched) continue;
        const u64 whole = r.size >= 64 ? ~u64{0} : (u64{1} << r.size) - 1;
        value &= whole, touched &= whole;
        std::string s = reg_full(x) + " = ";
        if (unknown) {
            said.push_back(s + "x");
            continue;
        }
        // (A digit whose bits the transfer left alone: "-".)
        std::string digits = hex(value, static_cast<int>(std::max<u32>(1, (r.size + 3) / 4)));
        for (size_t d = 0; d + 2 < digits.size(); ++d)
            if (!(touched >> (4 * d) & 15)) digits[digits.size() - 1 - d] = '-';
        s += digits;
        const auto was = seen ? seen->find(&r) : std::map<const SvdRegister*, u64>::iterator{};
        const bool known = seen && was != seen->end();
        std::vector<const SvdField*> changed, set;
        for (const SvdField& f : r.fields) {
            if (f.width >= r.size || !(f.mask() & touched)) continue;
            if (a.write && known && ((was->second ^ value) & f.mask() & touched)) changed.push_back(&f);
            else if (value & f.mask()) set.push_back(&f);
        }
        std::vector<const SvdField*>& shown = a.write && !changed.empty() ? changed : set;
        constexpr size_t kMost = 4;
        const size_t left = shown.size() > kMost ? shown.size() - kMost : 0;
        shown.resize(shown.size() - left);
        std::ranges::stable_sort(shown, std::greater{}, &SvdField::lsb);
        for (const SvdField* f : shown) {
            const u64 v = svd_field_value(*f, value);
            const std::string name = svd_value_name(*f, v);
            s += "  " + f->name + "=" + (name.empty() || std::isdigit(static_cast<unsigned char>(name[0])) ? (v > 9 ? hex(v) : std::to_string(v)) : name);
        }
        if (left) s += "  +" + std::to_string(left);
        if (a.write && r.access == "read-only") s += "  (read only)";
        if (!a.write && r.access == "write-only") s += "  (write only)";
        if (seen) {
            u64& now = (*seen)[&r];
            now = (now & ~touched) | value;
        }
        said.push_back(std::move(s));
    }
    std::string out;
    for (size_t i = 0; i < said.size() && i < 2; ++i) out += (i ? " | " : "") + said[i];
    if (said.size() > 2) out += " | +" + std::to_string(said.size() - 2) + " registers";
    return out;
}

std::string bus_words_register(std::string_view text) {
    while (!text.empty() && text[0] == ' ') text.remove_prefix(1);
    if (text.size() > 2 && text[1] == ' ') text.remove_prefix(2);  // ("W ", "R ")
    const size_t end = std::min(text.find(" = "), text.size());
    const std::string_view name = text.substr(0, end);
    return name.find('.') == std::string_view::npos || name.find(' ') != std::string_view::npos ? std::string() : std::string(name);
}

}  // namespace blit
