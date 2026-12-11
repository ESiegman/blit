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
            for (char c = a[0]; c <= b[0]; ++c) idx.push_back(std::string(1, c));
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
    std::string access;
};

Defaults defaults_of(const X& x, Defaults d) {
    if (const std::string s = x.get("size"); !s.empty()) d.size = static_cast<u32>(num(s));
    if (const std::string a = x.get("access"); !a.empty()) d.access = a;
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

// (An array's elements, and all the registers of a file, at most: a file's
// dim is any number it says, and clusters of clusters multiply.)
constexpr u64 kMostDim = 4096;
constexpr size_t kMostRegisters = 1u << 20;

// A registers element's registers and clusters, at `base` (a cluster's own address added).
void registers_of(const X& regs, u64 base, const std::string& prefix, Defaults d, std::vector<SvdRegister>* out) {
    if (out->size() >= kMostRegisters) return;
    std::map<std::string, const X*> by_name;
    for (const auto& r : regs.kids)
        if (r->name == "register") by_name[r->get("name")] = r.get();
    for (const auto& rp : regs.kids) {
        const X& r = *rp;
        if (r.name == "cluster") {
            const u64 off = num(r.get("addressOffset"));
            const u32 dim = static_cast<u32>(std::min<u64>(num(r.get("dim")), kMostDim));
            const u64 inc = num(r.get("dimIncrement"));
            const Defaults cd = defaults_of(r, d);
            if (dim > 1) {
                const std::vector<std::string> names = dim_names(r, r.get("name"), dim);
                for (u32 k = 0; k < dim && out->size() < kMostRegisters; ++k) registers_of(r, base + off + inc * k, prefix + names[k] + ".", cd, out);
            } else {
                std::string n = r.get("name");
                if (const size_t p = n.find("[%s]"); p != std::string::npos) n.erase(p);
                registers_of(r, base + off, prefix + n + ".", cd, out);
            }
            continue;
        }
        if (r.name != "register") continue;
        const X* like = by_name.contains(r.attr("derivedFrom")) ? by_name[r.attr("derivedFrom")] : nullptr;
        auto get = [&](std::string_view n) {
            std::string v = r.get(n);
            return v.empty() && like ? like->get(n) : v;
        };
        const Defaults rd = defaults_of(r, like ? defaults_of(*like, d) : d);
        SvdRegister one;
        one.description = squash(get("description"));
        one.size = rd.size;
        one.access = rd.access;
        one.read_clears = !get("readAction").empty();
        one.modified = squash(get("modifiedWriteValues"));
        one.reset = num(get("resetValue"));
        const X* fields = r.kid("fields");
        if (!fields && like) fields = like->kid("fields");
        one.fields = fields_of(fields);
        const u64 off = num(get("addressOffset"));
        const u32 dim = static_cast<u32>(std::min<u64>(num(r.get("dim")), kMostDim));
        if (dim > 1) {
            const u64 inc = num(r.get("dimIncrement"));
            const std::vector<std::string> names = dim_names(r, get("name"), dim);
            for (u32 k = 0; k < dim && out->size() < kMostRegisters; ++k) {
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
    for (const auto& pp : ps->kids) {
        if (pp->name != "peripheral") continue;
        const X& p = *pp;
        const X* like = by_name.contains(p.attr("derivedFrom")) ? by_name[p.attr("derivedFrom")] : nullptr;
        SvdPeripheral one;
        one.name = p.get("name");
        one.base = num(p.get("baseAddress"));
        one.description = squash(!p.get("description").empty() || !like ? p.get("description") : like->get("description"));
        one.group = !p.get("groupName").empty() || !like ? p.get("groupName") : like->get("groupName");
        const Defaults pd = defaults_of(p, like ? defaults_of(*like, dd) : dd);
        const X* regs = p.kid("registers");
        if (!regs && like) regs = like->kid("registers");
        if (regs) registers_of(*regs, one.base, "", pd, &one.registers);
        for (const auto& k : p.kids)  // (its interrupts: a derived one names its own)
            if (k->name == "interrupt" && !k->get("value").empty()) {
                const u32 n = static_cast<u32>(num(k->get("value")));
                if (!irqs.contains(n)) irqs[n] = {squash(k->get("name")), squash(k->get("description")), n};
            }
        out->peripherals.push_back(std::move(one));
    }
    for (auto& [n, i] : irqs) out->interrupts.push_back(std::move(i));
    return true;
}

u64 svd_field_value(const SvdField& f, u64 reg) { return f.width >= 64 ? reg >> f.lsb : (reg >> f.lsb) & ((u64{1} << f.width) - 1); }

std::string svd_value_name(const SvdField& f, u64 value) {
    for (const SvdValue& v : f.values)
        if (v.value == value) return v.name;
    return {};
}

const SvdInterrupt* Svd::interrupt(u32 n) const {
    const auto it = std::ranges::lower_bound(interrupts, n, {}, &SvdInterrupt::value);
    return it != interrupts.end() && it->value == n ? &*it : nullptr;
}

bool svd_writable(const SvdRegister& r, const SvdField* f, std::string* why) {
    const std::string& access = f && !f->access.empty() ? f->access : r.access;
    if (access == "read-only") return *why = (f ? f->name : r.name) + " is read only", false;
    if (f && (r.access == "write-only" || r.access == "writeOnce")) return *why = r.name + " cannot be read, so not a field of it alone: F2 on the register writes it whole", false;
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
