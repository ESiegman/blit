#include "svd.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>

namespace blit {

namespace {

// A small XML tree: what an SVD needs (elements, their text and attributes).
struct X {
    std::string name, text;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<std::unique_ptr<X>> kids;
    const X* kid(std::string_view n) const {
        for (const auto& k : kids)
            if (k->name == n) return k.get();
        return nullptr;
    }
    std::string get(std::string_view n) const {
        const X* k = kid(n);
        return k ? k->text : std::string();
    }
    std::string attr(std::string_view n) const {
        for (const auto& [k, v] : attrs)
            if (k == n) return v;
        return {};
    }
};

std::string unescape(std::string_view s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            o += s[i];
            continue;
        }
        static const std::pair<std::string_view, char> kE[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
        bool took = false;
        for (const auto& [e, c] : kE)
            if (s.substr(i).starts_with(e)) {
                o += c, i += e.size() - 1, took = true;
                break;
            }
        if (!took) o += '&';
    }
    return o;
}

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

std::unique_ptr<X> parse(std::string_view s) {
    auto root = std::make_unique<X>();
    std::vector<X*> open{root.get()};
    size_t i = 0;
    while (i < s.size()) {
        const size_t lt = s.find('<', i);
        if (lt == std::string_view::npos) break;
        if (lt > i && open.size() > 1) open.back()->text += unescape(s.substr(i, lt - i));
        if (s.substr(lt).starts_with("<!--")) {
            const size_t e = s.find("-->", lt);
            i = e == std::string_view::npos ? s.size() : e + 3;
            continue;
        }
        if (s.substr(lt).starts_with("<?") || s.substr(lt).starts_with("<!")) {
            const size_t e = s.find('>', lt);
            i = e == std::string_view::npos ? s.size() : e + 1;
            continue;
        }
        const size_t gt = s.find('>', lt);
        if (gt == std::string_view::npos) break;
        std::string_view tag = s.substr(lt + 1, gt - lt - 1);
        i = gt + 1;
        if (tag.starts_with('/')) {
            if (open.size() > 1) open.pop_back();
            continue;
        }
        const bool empty = tag.ends_with('/');
        if (empty) tag.remove_suffix(1);
        size_t e = 0;
        while (e < tag.size() && !std::isspace(static_cast<unsigned char>(tag[e]))) ++e;
        auto x = std::make_unique<X>();
        x->name = std::string(tag.substr(0, e));
        if (const size_t colon = x->name.find(':'); colon != std::string::npos) x->name.erase(0, colon + 1);  // (a namespace's prefix)
        for (size_t a = e; a < tag.size();) {  // (attributes: name="value")
            while (a < tag.size() && std::isspace(static_cast<unsigned char>(tag[a]))) ++a;
            const size_t eq = tag.find('=', a);
            if (eq == std::string_view::npos) break;
            const size_t q = tag.find_first_of("\"'", eq);
            if (q == std::string_view::npos) break;
            const size_t qe = tag.find(tag[q], q + 1);
            if (qe == std::string_view::npos) break;
            std::string key(tag.substr(a, eq - a));
            while (!key.empty() && key.back() == ' ') key.pop_back();
            x->attrs.push_back({key, unescape(tag.substr(q + 1, qe - q - 1))});
            a = qe + 1;
        }
        X* p = x.get();
        open.back()->kids.push_back(std::move(x));
        if (!empty) open.push_back(p);
    }
    return root;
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

// A registers element's registers and clusters, at `base` (a cluster's own address added).
void registers_of(const X& regs, u64 base, const std::string& prefix, Defaults d, std::vector<SvdRegister>* out) {
    std::map<std::string, const X*> by_name;
    for (const auto& r : regs.kids)
        if (r->name == "register") by_name[r->get("name")] = r.get();
    for (const auto& rp : regs.kids) {
        const X& r = *rp;
        if (r.name == "cluster") {
            const u64 off = num(r.get("addressOffset"));
            const u32 dim = static_cast<u32>(num(r.get("dim")));
            const u64 inc = num(r.get("dimIncrement"));
            const Defaults cd = defaults_of(r, d);
            if (dim > 1) {
                const std::vector<std::string> names = dim_names(r, r.get("name"), dim);
                for (u32 k = 0; k < dim; ++k) registers_of(r, base + off + inc * k, prefix + names[k] + ".", cd, out);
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
        const X* fields = r.kid("fields");
        if (!fields && like) fields = like->kid("fields");
        one.fields = fields_of(fields);
        const u64 off = num(get("addressOffset"));
        const u32 dim = static_cast<u32>(num(r.get("dim")));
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
    const std::unique_ptr<X> root = parse(xml);
    const X* dev = root->kid("device");
    if (!dev) return *why = "not a CMSIS-SVD file (no <device>)", false;
    out->device = dev->get("name");
    const X* ps = dev->kid("peripherals");
    if (!ps) return *why = "it names no peripherals", false;
    const Defaults dd = defaults_of(*dev, {});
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
        out->peripherals.push_back(std::move(one));
    }
    return true;
}

u64 svd_field_value(const SvdField& f, u64 reg) { return f.width >= 64 ? reg >> f.lsb : (reg >> f.lsb) & ((u64{1} << f.width) - 1); }

std::string svd_value_name(const SvdField& f, u64 value) {
    for (const SvdValue& v : f.values)
        if (v.value == value) return v.name;
    return {};
}

}  // namespace blit
