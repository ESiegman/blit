#include "svd.hpp"

#include "xmltree.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <ranges>

namespace blit {

namespace {

using X = XmlNode;

std::string squash(std::string_view s) {  // (a description's runs of blanks and line breaks, one space)
    std::string o;
    for (const char c : s) {
        const bool sp = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (sp) {
            if (!o.empty() && o.back() != ' ') o += ' ';
        } else {
            o += c;
        }
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

u64 num(std::string_view s) {
    std::string t;
    for (const char c : s)
        if (!std::isspace(static_cast<unsigned char>(c))) t += c;
    if (t.empty()) return 0;
    if (t.starts_with("#")) return std::strtoull(t.c_str() + 1, nullptr, 2);  // (#0101: binary)
    if (t.starts_with("0b") || t.starts_with("0B")) return std::strtoull(t.c_str() + 2, nullptr, 2);
    return std::strtoull(t.c_str(), nullptr, 0);
}

// dim's names: "%s" (or "[%s]") filled with each index (dimIndex: "0-3" or "A,B,C"; else 0, 1, ...).
std::vector<std::string> dim_names(const X& x, std::string_view name, u32 dim) {
    std::vector<std::string> idx;
    const std::string di = x.get("dimIndex");
    if (const size_t dash = di.find('-'); dash != std::string::npos && di.find(',') == std::string::npos) {
        const std::string a = di.substr(0, dash), b = di.substr(dash + 1);
        if (!a.empty() && std::isdigit(static_cast<unsigned char>(a[0])))
            for (u64 k = num(a); k <= num(b) && idx.size() < 4096; ++k) idx.push_back(std::to_string(k));
        else if (a.size() == 1 && b.size() == 1)
            for (int c = a[0]; c <= b[0]; ++c) idx.push_back(std::string(1, static_cast<char>(c)));  // (an int: past the last char there is an end)
    } else if (!di.empty()) {
        for (size_t at = 0; at <= di.size();) {
            const size_t c = std::min(di.find(',', at), di.size());
            idx.push_back(squash(di.substr(at, c - at)));
            at = c + 1;
        }
    }
    while (idx.size() < dim) idx.push_back(std::to_string(idx.size()));
    std::vector<std::string> out;
    for (u32 k = 0; k < dim; ++k) {
        std::string n(name);
        if (const size_t p = n.find("[%s]"); p != std::string::npos) n.replace(p, 4, idx[k]);
        else if (const size_t q = n.find("%s"); q != std::string::npos) n.replace(q, 2, idx[k]);
        else n += idx[k];
        out.push_back(std::move(n));
    }
    return out;
}

struct Defaults {
    u32 size = 32;
    std::string access, reset, reset_mask;  // (as written: empty where nothing says it)
};

Defaults defaults_of(const X& x, Defaults d) {
    if (const std::string s = x.get("size"); !s.empty()) d.size = static_cast<u32>(num(s));
    if (const std::string a = x.get("access"); !a.empty()) d.access = a;
    if (const std::string v = x.get("resetValue"); !v.empty()) d.reset = v;
    if (const std::string m = x.get("resetMask"); !m.empty()) d.reset_mask = m;
    return d;
}

std::vector<SvdField> fields_of(const X* fields) {
    std::vector<SvdField> out;
    if (!fields) return out;
    std::map<std::string, const X*> by_name;
    for (const auto& f : fields->kids)
        if (f->name == "field") by_name[f->get("name")] = f.get();
    for (const auto& fp : fields->kids) {
        if (fp->name != "field") continue;
        const X* f = fp.get();
        const X* base = by_name.contains(f->attr("derivedFrom")) ? by_name[f->attr("derivedFrom")] : nullptr;
        auto get = [&](std::string_view n) {
            std::string v = f->get(n);
            return v.empty() && base ? base->get(n) : v;
        };
        SvdField out_f;
        out_f.name = get("name");
        out_f.description = squash(get("description"));
        out_f.access = squash(get("access"));
        out_f.modified = squash(get("modifiedWriteValues"));
        if (const std::string r = get("bitRange"); !r.empty()) {  // ([msb:lsb])
            const size_t colon = r.find(':');
            const u32 msb = static_cast<u32>(num(r.substr(1, colon - 1))), lsb = static_cast<u32>(num(r.substr(colon + 1, r.size() - colon - 2)));
            out_f.lsb = lsb, out_f.width = msb >= lsb ? msb - lsb + 1 : 1;
        } else if (const std::string l = get("lsb"); !l.empty()) {
            out_f.lsb = static_cast<u32>(num(l));
            out_f.width = static_cast<u32>(num(get("msb"))) - out_f.lsb + 1;
        } else {
            out_f.lsb = static_cast<u32>(num(get("bitOffset")));
            out_f.width = std::max<u32>(1, static_cast<u32>(num(get("bitWidth"))));
        }
        const X* ev = f->kid("enumeratedValues");
        if (!ev && base) ev = base->kid("enumeratedValues");
        if (ev)
            for (const auto& v : ev->kids)
                if (v->name == "enumeratedValue" && !v->get("value").empty()) out_f.values.push_back({v->get("name"), squash(v->get("description")), num(v->get("value"))});
        out.push_back(std::move(out_f));
    }
    std::ranges::sort(out, [](const SvdField& a, const SvdField& b) { return a.lsb > b.lsb; });
    return out;
}

// (A malformed or hostile file's dim (4000000000), or clusters' dims
// multiplied, would expand until memory ran out: each dim is held to
// kMaxDim, and the registers of all the file to kMaxRegisters.)
constexpr u64 kMaxDim = 4096, kMaxRegisters = 1u << 17;
constexpr int kMaxDerived = 8;  // (derivedFrom followed this far: one like another like another...)

// What registers_of reads from: the file's peripherals by name (for a
// register derived from another peripheral's, "TIM1.CR1"), how many
// registers so far, and why the file is not usable.
struct Reading {
    const std::map<std::string, const X*>* peripherals = nullptr;
    u64 count = 0, clusters = 0;
    std::string why;
};

// A peripheral's registers element: its own, else that of the one it is
// derived from, and so on.
const X* registers_kid(const X* p, const std::map<std::string, const X*>& peripherals) {
    for (int depth = 0; p && depth <= kMaxDerived; ++depth) {
        if (const X* r = p->kid("registers")) return r;
        const auto it = peripherals.find(p->attr("derivedFrom"));
        p = it == peripherals.end() || it->second == p ? nullptr : it->second;
    }
    return nullptr;
}

// What a register's derivedFrom names: a register in the same list, or
// another peripheral's ("TIM1.CR1").
const X* register_named(std::string_view path, const std::map<std::string, const X*>& here, const Reading& rd) {
    if (path.empty()) return nullptr;
    if (const auto it = here.find(std::string(path)); it != here.end()) return it->second;
    const size_t dot = path.rfind('.');
    if (dot == std::string_view::npos || !rd.peripherals) return nullptr;
    const auto p = rd.peripherals->find(std::string(path.substr(0, dot)));
    if (p == rd.peripherals->end()) return nullptr;
    const X* regs = registers_kid(p->second, *rd.peripherals);
    if (!regs) return nullptr;
    for (const auto& r : regs->kids)
        if (r->name == "register" && r->get("name") == path.substr(dot + 1)) return r.get();
    return nullptr;
}

u32 dim_of(const X& x, Reading* rd) {
    const u64 dim = num(x.get("dim"));
    if (dim > kMaxDim) {
        if (rd->why.empty()) rd->why = x.get("name") + "'s dim (" + std::to_string(dim) + ") is more than " + std::to_string(kMaxDim);
        return 0;
    }
    return static_cast<u32>(dim);
}

// A registers element's registers and clusters, at `base` (a cluster's own address added).
void registers_of(const X& regs, u64 base, const std::string& prefix, Defaults d, std::vector<SvdRegister>* out, Reading* rdg) {
    std::map<std::string, const X*> by_name;
    for (const auto& r : regs.kids)
        if (r->name == "register") by_name[r->get("name")] = r.get();
    for (const auto& rp : regs.kids) {
        if (!rdg->why.empty()) return;
        const X& r = *rp;
        if (r.name == "cluster") {
            const u64 off = num(r.get("addressOffset"));
            const u32 dim = dim_of(r, rdg);
            const u64 inc = num(r.get("dimIncrement"));
            const Defaults cd = defaults_of(r, d);
            // (Each copy counts, whatever it holds: empty ones in empty ones take as long to go through.)
            if (rdg->why.empty() && (rdg->clusters += std::max<u32>(dim, 1)) > kMaxRegisters) rdg->why = "it has more than " + std::to_string(kMaxRegisters) + " clusters";
            if (!rdg->why.empty()) return;
            if (dim > 1) {
                const std::vector<std::string> names = dim_names(r, r.get("name"), dim);
                for (u32 k = 0; k < dim && rdg->why.empty(); ++k) registers_of(r, base + off + inc * k, prefix + names[k] + ".", cd, out, rdg);
            } else {
                std::string n = r.get("name");
                if (const size_t p = n.find("[%s]"); p != std::string::npos) n.erase(p);
                registers_of(r, base + off, prefix + n + ".", cd, out, rdg);
            }
            continue;
        }
        if (r.name != "register") continue;
        // (Derived from another, which may itself be derived: followed, a
        // few levels at most, each giving what the one before does not say.)
        std::vector<const X*> likes;
        for (const X* at = &r; likes.size() < kMaxDerived;) {
            const X* like = register_named(at->attr("derivedFrom"), by_name, *rdg);
            if (!like || like == at || std::ranges::find(likes, like) != likes.end()) break;
            likes.push_back(like);
            at = like;
        }
        auto get = [&](std::string_view n) {
            std::string v = r.get(n);
            for (const X* l : likes)
                if (v.empty()) v = l->get(n);
            return v;
        };
        Defaults rd = d;
        for (size_t i = likes.size(); i-- > 0;) rd = defaults_of(*likes[i], rd);
        rd = defaults_of(r, rd);
        SvdRegister one;
        one.description = squash(get("description"));
        one.size = rd.size;
        one.access = rd.access;
        one.read_clears = one.read_changes = !get("readAction").empty();
        one.modified = squash(get("modifiedWriteValues"));
        // (The device's, the peripheral's or the cluster's where the register says none.)
        one.reset = num(rd.reset);
        one.reset_mask = rd.reset.empty() ? 0 : rd.reset_mask.empty() ? ~u64{0} : num(rd.reset_mask);
        const X* fields = r.kid("fields");
        for (const X* l : likes)
            if (!fields) fields = l->kid("fields");
        one.fields = fields_of(fields);
        const u64 off = num(get("addressOffset"));
        const u32 dim = dim_of(r, rdg);
        if ((rdg->count += std::max<u32>(dim, 1)) > kMaxRegisters) {
            if (rdg->why.empty()) rdg->why = "it has more than " + std::to_string(kMaxRegisters) + " registers";
            return;
        }
        if (dim > 1) {
            const u64 inc = num(r.get("dimIncrement"));
            const std::vector<std::string> names = dim_names(r, get("name"), dim);
            for (u32 k = 0; k < dim; ++k) {
                SvdRegister e = one;
                e.name = prefix + names[k];
                e.address = base + off + inc * k;
                out->push_back(std::move(e));
            }
        } else {
            one.name = prefix + get("name");
            one.address = base + off;
            out->push_back(std::move(one));
        }
    }
}

}  // namespace

const SvdPeripheral* Svd::peripheral(std::string_view name) const {
    for (const SvdPeripheral& p : peripherals)
        if (p.name == name) return &p;
    return nullptr;
}

const SvdRegister* Svd::reg(std::string_view peripheral_name, std::string_view reg_name) const {
    const SvdPeripheral* p = peripheral(peripheral_name);
    if (!p) return nullptr;
    for (const SvdRegister& r : p->registers)
        if (r.name == reg_name) return &r;
    return nullptr;
}

bool svd_read(std::string_view xml, Svd* out, std::string* why) {
    const std::unique_ptr<X> root = xml_parse(xml);
    const X* dev = root->kid("device");
    if (!dev) return *why = "not a CMSIS-SVD file (no <device>)", false;
    out->device = dev->get("name");
    const X* ps = dev->kid("peripherals");
    if (!ps) return *why = "it names no peripherals", false;
    const Defaults dd = defaults_of(*dev, {});
    if (const X* cpu = dev->kid("cpu")) {
        out->cpu = squash(cpu->get("name"));
        out->nvic_bits = static_cast<u32>(num(cpu->get("nvicPrioBits")));
    }
    std::map<u32, SvdInterrupt> irqs;
    std::map<std::string, const X*> by_name;
    for (const auto& p : ps->kids)
        if (p->name == "peripheral") by_name[p->get("name")] = p.get();
    Reading rdg;
    rdg.peripherals = &by_name;
    for (const auto& pp : ps->kids) {
        if (pp->name != "peripheral") continue;
        const X& p = *pp;
        // (Derived from one that is derived from another (NXP's, Microchip's
        // files do so): each level gives what the one before does not say.)
        std::vector<const X*> likes;
        for (const X* at = &p; likes.size() < kMaxDerived;) {
            const auto it = by_name.find(at->attr("derivedFrom"));
            if (it == by_name.end() || it->second == at || std::ranges::find(likes, it->second) != likes.end()) break;
            likes.push_back(it->second);
            at = it->second;
        }
        auto get = [&](std::string_view n) {
            std::string v = p.get(n);
            for (const X* l : likes)
                if (v.empty()) v = l->get(n);
            return v;
        };
        SvdPeripheral one;
        one.name = p.get("name");
        one.base = num(p.get("baseAddress"));
        one.description = squash(get("description"));
        one.group = get("groupName");
        Defaults pd = dd;
        for (size_t i = likes.size(); i-- > 0;) pd = defaults_of(*likes[i], pd);
        pd = defaults_of(p, pd);
        if (const X* regs = registers_kid(&p, by_name)) registers_of(*regs, one.base, "", pd, &one.registers, &rdg);
        if (!rdg.why.empty()) return *why = "not a usable SVD: " + rdg.why, false;
        for (const auto& k : p.kids)  // (its interrupts: a derived one names its own)
            if (k->name == "interrupt" && !k->get("value").empty()) {
                const u32 n = static_cast<u32>(num(k->get("value")));
                if (!irqs.contains(n)) irqs[n] = {squash(k->get("name")), squash(k->get("description")), n};
            }
        out->peripherals.push_back(std::move(one));
    }
    for (auto& [n, i] : irqs) out->interrupts.push_back(std::move(i));
    svd_mark_reads_change(out, {});
    return true;
}

void svd_mark_reads_change(Svd* svd, const std::vector<std::string>& more) {
    // (Registers whose read takes something away, which vendors' SVDs do
    // not mark with a readAction: a UART's received byte (and its RXNE,
    // ORE flags), an SPI's or I2C's, an ADC's conversion (EOC), the RNG's
    // number, a FIFO's word (SDMMC, DCMI, CRYP's output, SAI's, USB OTG's
    // GRXSTSP), DFSDM's conversions; a RISC-V PLIC's claim, which takes the
    // interrupt; the RP2040's spinlocks, which a read locks. By the
    // peripheral's name or group, then the register's (a cluster's last
    // part; "^": the whole name, as an nRF's PSEL.RXD is only a pin's
    // number), "*" for the rest of a name.)
    struct Rule {
        std::string_view family;
        std::string_view regs[5];
    };
    static const Rule kRules[] = {
        {"USART", {"DR", "RDR", "DATA", "RXDATA"}},
        {"UART", {"DR", "RDR", "RXDATA", "^RXD", "FIFO"}},
        {"UART", {"UARTDR", "RBR", "DATA"}},
        {"LPUART", {"DR", "RDR"}},
        {"SPI", {"DR", "RXDR", "RXDATA", "SSPDR"}},
        {"QSPI", {"RXDATA"}},
        {"I2S", {"DR", "RXDR"}},
        {"I2C", {"DR", "RXDR", "DATA"}},
        {"ADC", {"DR", "FIFO"}},
        {"RNG", {"DR"}},
        {"DCMI", {"DR"}},
        {"SDMMC", {"FIFO"}},
        {"SDIO", {"FIFO"}},
        {"CRYP", {"DOUT"}},
        {"SAI", {"ADR", "BDR", "DR"}},
        {"SPDIFRX", {"DR"}},
        {"OTG", {"*GRXSTSP*"}},
        {"USB_OTG", {"*GRXSTSP*"}},
        {"DFSDM", {"*RDATAR", "*JDATAR"}},
        {"FMPI2C", {"RXDR"}},
        {"CEC", {"RXDR"}},
        {"SWPMI", {"RDR"}},
        {"PLIC", {"*CLAIM*"}},
        {"SIO", {"FIFO_RD", "SPINLOCK*", "*_POP_*"}},
        {"PIO", {"RXF*"}},
        {"USB_DEVICE", {"EP1"}},  // (an ESP32's USB-Serial/JTAG: what was typed to it)
        {"RMT", {"*DATA"}},
    };
    const auto is = [](std::string_view name, std::string_view want) {
        const bool any_before = want.starts_with('*'), any_after = want.ends_with('*');
        if (any_before) want.remove_prefix(1);
        if (any_after) want.remove_suffix(1);
        return any_before && any_after ? name.find(want) != name.npos : any_before ? name.ends_with(want) : any_after ? name.starts_with(want) : name == want;
    };
    auto upper = [](std::string_view s) {
        std::string o(s);
        for (char& c : o) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return o;
    };
    for (SvdPeripheral& p : svd->peripherals) {
        const std::string name = upper(p.name), group = upper(p.group);
        for (SvdRegister& r : p.registers) {
            if (r.read_clears) continue;
            const std::string full = upper(r.name);
            const std::string reg = full.substr(full.rfind('.') == std::string::npos ? 0 : full.rfind('.') + 1);
            for (const std::string& m : more)  // ("PERIPHERAL.REGISTER", the board's own: run.json's svd.no_read)
                if (upper(m) == name + "." + full) r.read_clears = true;
            for (const Rule& rule : kRules) {
                if (!name.starts_with(rule.family) && !group.starts_with(rule.family)) continue;
                for (const std::string_view want : rule.regs)
                    if (!want.empty() && (want[0] == '^' ? full == want.substr(1) : is(reg, want))) r.read_clears = true;
            }
        }
    }
}

i64 svd_words_value(const std::vector<i64>& words, u64 address, u32 size) {
    if (words.size() < svd_words(size) || words[0] < 0) return -1;
    if (size > 32) return words[1] < 0 ? -1 : static_cast<i64>(static_cast<u64>(words[0]) | static_cast<u64>(words[1]) << 32);
    return size < 32 ? (words[0] >> ((address & 3) * 8)) & ((i64{1} << size) - 1) : words[0];
}

u64 svd_field_value(const SvdField& f, u64 reg) { return f.width >= 64 ? reg >> f.lsb : (reg >> f.lsb) & ((u64{1} << f.width) - 1); }

std::string svd_value_name(const SvdField& f, u64 value) {
    for (const SvdValue& v : f.values)
        if (v.value == value) return v.name;
    return {};
}

std::string svd_reset_words(const SvdRegister& r, const std::function<std::string(u64, u32)>& number) {
    const u64 all = r.size >= 64 ? ~u64{0} : (u64{1} << r.size) - 1, said = r.reset_mask & all;
    if (!said) return {};
    u64 named = 0;  // (the bits that mean something: a register map says no more than its fields')
    for (const SvdField& f : r.fields) named |= f.mask();
    const bool whole = said == all || (named && (named & ~said) == 0);
    return "(reset " + number(r.reset & all, r.size) + (whole ? "" : ", of the bits " + number(said, r.size)) + ")";
}

std::string svd_reset_words(const SvdRegister& r, const SvdField& f, u64 now, const std::function<std::string(u64, u32)>& number) {
    const u64 was = svd_field_value(f, r.reset);
    if ((r.reset_mask & f.mask()) != f.mask() || was == now) return {};
    const std::string name = svd_value_name(f, was);
    return "(reset " + number(was, f.width) + (name.empty() ? "" : " " + name) + ")";
}

const SvdInterrupt* Svd::interrupt(u32 n) const {
    const auto it = std::ranges::lower_bound(interrupts, n, {}, &SvdInterrupt::value);
    return it != interrupts.end() && it->value == n ? &*it : nullptr;
}

bool svd_writable(const SvdRegister& r, const SvdField* f, std::string* why) {
    const std::string& access = f && !f->access.empty() ? f->access : r.access;
    if (access == "read-only") return *why = (f ? f->name : r.name) + " is read only", false;
    if (f && (r.access == "write-only" || r.access == "writeOnce")) return *why = r.name + " cannot be read, so not a field of it alone: F2 on the register writes it whole", false;
    if (f && r.read_clears) return *why = "reading " + r.name + " changes it, so not a field of it alone: F2 on the register writes it whole", false;
    return true;
}

u64 svd_field_write(const SvdRegister& r, const SvdField& f, u64 now, u64 value) {
    u64 out = (now & ~f.mask()) | ((value << f.lsb) & f.mask());
    for (const SvdField& o : r.fields) {
        if (&o == &f) continue;
        const std::string& m = o.modified.empty() ? r.modified : o.modified;
        if (m.starts_with("oneTo")) out &= ~o.mask();  // (a 1 written would clear, set or toggle it: 0 leaves it)
        else if (m.starts_with("zeroTo")) out |= o.mask();  // (and the other way round)
        const std::string& acc = o.access.empty() ? r.access : o.access;
        if (acc == "read-only") out &= ~o.mask();  // (ignored by the chip: written as 0, as CMSIS's headers do)
    }
    return (out & ~r.key_mask) | r.key;
}

}  // namespace blit
