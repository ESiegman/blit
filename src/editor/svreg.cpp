#include "svreg.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <utility>

#include "strutil.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

// A number as the files write one: 16, 0x10, 0b101, 'h10, 8'h10, 8'd16 (_ allowed).
bool number(std::string_view raw, u64* v) {
    std::string s;
    for (const char c : trim(raw))
        if (c != '_') s += c;
    if (s.empty()) return false;
    int base = 10;
    size_t i = 0;
    if (const size_t q = s.find('\''); q != std::string::npos) {
        i = q + 1;
        if (i < s.size() && (s[i] == 's' || s[i] == 'S')) ++i;
        const char b = i < s.size() ? static_cast<char>(std::tolower(static_cast<unsigned char>(s[i]))) : 'd';
        base = b == 'h' ? 16 : b == 'b' ? 2 : b == 'o' ? 8 : 10;
        ++i;
    } else if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16, i = 2;
    } else if (s.size() > 2 && s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        base = 2, i = 2;
    }
    if (i >= s.size()) return false;
    const std::string d = s.substr(i);
    char* end = nullptr;
    const unsigned long long r = std::strtoull(d.c_str(), &end, base);
    if (end == d.c_str() || *end) return false;
    *v = r;
    return true;
}

// What a write does, and a read: SystemRDL's onwrite and onread, IP-XACT's
// modifiedWriteValue and readAction, and UVM's word for it.
struct Effect {
    std::string_view rdl, ipxact, word;
};
constexpr Effect kOnWrite[] = {
    {"woclr", "onetoclear", "W1C"}, {"woset", "onetoset", "W1S"},  {"wot", "onetotoggle", "W1T"}, {"wzc", "zerotoclear", "W0C"},
    {"wzs", "zerotoset", "W0S"},    {"wzt", "zerototoggle", "W0T"}, {"wclr", "clear", "WC"},       {"wset", "set", "WS"},
};
constexpr Effect kOnRead[] = {{"rclr", "clear", "RC"}, {"rset", "set", "RS"}};

// UVM's word for an access: what the software may do, and what that does
// beside (each "" or a word of the tables above). Write-only bits that a 1
// written clears are "WO1C", which UVM has no word for.
std::string access_word(bool read, bool write, bool once, std::string_view on_write, std::string_view on_read) {
    if (write && !on_write.empty()) return read ? std::string(on_write) : "WO" + std::string(on_write.substr(1));
    if (read && !on_read.empty()) return (write ? "W" : "") + std::string(on_read);
    if (once) return "W1";
    return !write ? "RO" : !read ? "WO" : "RW";
}

std::string ipxact_access(std::string_view a, std::string_view modified, std::string_view read_action) {
    const std::string x = str_lower(a), m = str_lower(modified), r = str_lower(read_action);
    const auto word = [](std::span<const Effect> of, const std::string& is) {
        const auto e = std::ranges::find(of, is, &Effect::ipxact);
        return e == of.end() ? std::string_view() : e->word;
    };
    const bool once = x == "read-writeonce" || x == "writeonce";
    if (!x.empty() && x != "read-write" && x != "read-only" && x != "write-only" && !once) return std::string(a);
    return access_word(x != "write-only", x != "read-only", once, word(kOnWrite, m), word(kOnRead, r));
}

u64 mask(u32 bits) { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }

void finish(Reg& r) {
    std::ranges::sort(r.fields, {}, &RegField::lsb);
    // (its own reset's bits kept where no field has them)
    for (const RegField& f : r.fields)
        if (f.has_reset && f.lsb < 64) r.reset = (r.reset & ~(mask(f.width) << f.lsb)) | (f.reset & mask(f.width)) << f.lsb;
    if (r.access.empty()) {
        std::string a;
        for (const RegField& f : r.fields) a = a.empty() || a == f.access ? f.access : std::string("RW");
        r.access = a.empty() ? "RW" : a;
    }
}

}  // namespace

std::vector<std::string> reg_signal_names(std::string_view signal) {
    std::vector<std::string> names{str_lower(signal.substr(signal.rfind('.') == std::string_view::npos ? 0 : signal.rfind('.') + 1))};
    for (size_t i = 0; i < names.size() && names.size() < 32; ++i) {
        const std::string n = names[i];
        for (const std::string_view end : {"_q", "_d", "_r", "_reg", "_ff", "_next", "_nxt", "_i", "_o", "_storage", "_status"})
            if (n.size() > end.size() && n.ends_with(end)) names.push_back(n.substr(0, n.size() - end.size()));
        for (const std::string_view start : {"r_", "reg_", "s_"})
            if (n.size() > start.size() && n.starts_with(start)) names.push_back(n.substr(start.size()));
    }
    return names;
}

std::string reg_file_name(std::string_view name) {
    std::string out(name);
    for (char& c : out)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-' && c != '.') c = '_';
    if (out.starts_with('.')) out[0] = '_';
    return out;
}

std::string reg_hex(u64 v, u32 bits) {
    char b[32];
    std::snprintf(b, sizeof b, "0x%0*llx", static_cast<int>(std::max<u32>(1, (bits + 3) / 4)), static_cast<unsigned long long>(v));
    return b;
}

bool reg_read_ipxact(std::string_view text, RegMap* out, std::string* why) {
    *out = {};
    const std::unique_ptr<XmlNode> root = xml_parse(text);
    const XmlNode* comp = root ? root->kid("component") : nullptr;
    if (!comp) return *why = "not an IP-XACT component (no <component>)", false;
    out->name = comp->get("name");
    const XmlNode* maps = comp->kid("memoryMaps");
    if (!maps) return *why = "the component has no memory maps", false;
    // (where each register's element starts in the file: by its name, in order, for Enter)
    std::vector<std::pair<std::string, u32>> lines;
    {
        u32 ln = 1;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n') ++ln;
            if (text[i] != '<' || text.substr(i, 2) == "</") continue;
            const size_t e = text.find_first_of(" >", i);
            std::string_view tag = text.substr(i + 1, e == std::string_view::npos ? 0 : e - i - 1);
            if (const size_t c = tag.find(':'); c != std::string_view::npos) tag.remove_prefix(c + 1);
            if (tag != "register") continue;
            const size_t n = text.find("name>", i);
            if (n == std::string_view::npos) continue;
            const size_t ne = text.find('<', n + 5);
            lines.push_back({trim(text.substr(n + 5, ne - n - 5)), ln});
        }
    }
    size_t line_at = 0;
    auto line_of = [&](const std::string& name) -> u32 {
        for (size_t k = line_at; k < lines.size(); ++k)
            if (lines[k].first == name) {
                line_at = k + 1;
                return lines[k].second;
            }
        return 0;
    };
    for (const auto& mm : maps->kids) {
        if (mm->name != "memoryMap") continue;
        for (const auto& ab : mm->kids) {
            if (ab->name != "addressBlock") continue;
            RegBlock b;
            b.name = ab->get("name");
            number(ab->get("baseAddress"), &b.base);
            u64 bw = 32;
            number(ab->get("width"), &bw);
            const std::string block_access = ab->get("access");
            std::function<void(const XmlNode&, u64, const std::string&)> walk = [&](const XmlNode& n, u64 off, const std::string& prefix) {
                for (const auto& k : n.kids) {
                    if (k->name == "registerFile") {
                        u64 o = 0;
                        number(k->get("addressOffset"), &o);
                        walk(*k, off + o, prefix + k->get("name") + ".");
                        continue;
                    }
                    if (k->name != "register") continue;
                    Reg r;
                    r.name = prefix + k->get("name");
                    r.desc = trim(k->get("description"));
                    r.line = line_of(k->get("name"));
                    u64 o = 0, size = bw;
                    number(k->get("addressOffset"), &o);
                    number(k->get("size"), &size);
                    r.offset = off + o, r.width = static_cast<u32>(size);
                    const std::string acc = k->get("access").empty() ? block_access : k->get("access");
                    if (const XmlNode* rs = k->kid("reset")) number(rs->get("value"), &r.reset);
                    for (const auto& f : k->kids) {
                        if (f->name != "field") continue;
                        RegField fd;
                        fd.name = f->get("name");
                        fd.desc = trim(f->get("description"));
                        u64 lsb = 0, w = 1;
                        number(f->get("bitOffset"), &lsb);
                        number(f->get("bitWidth"), &w);
                        fd.lsb = static_cast<u32>(lsb), fd.width = static_cast<u32>(w);
                        const XmlNode* rs = f->kid("resets");
                        rs = rs ? rs->kid("reset") : f->kid("reset");
                        if (rs && number(rs->get("value"), &fd.reset)) fd.has_reset = true;
                        else if (!f->kid("resets") && k->kid("reset")) fd.has_reset = true, fd.reset = (r.reset >> fd.lsb) & mask(fd.width);
                        fd.access = ipxact_access(f->get("access").empty() ? acc : f->get("access"), f->get("modifiedWriteValue"), f->get("readAction"));
                        r.fields.push_back(std::move(fd));
                    }
                    if (r.fields.empty()) r.access = ipxact_access(acc, {}, {});
                    finish(r);
                    b.regs.push_back(std::move(r));
                }
            };
            walk(*ab, 0, {});
            std::ranges::stable_sort(b.regs, {}, &Reg::offset);
            out->blocks.push_back(std::move(b));
        }
    }
    if (out->blocks.empty()) return *why = "no address blocks in its memory maps", false;
    return true;
}

// ---------------------------------------------------------------- SystemRDL

namespace {

struct Tok {
    std::string t;
    u32 line = 0;
    bool word = false, str = false;
};

// Whether what follows a ` is one of the preprocessor's directives (else it is a macro's name).
bool directive(std::string_view s) {
    size_t e = 0;
    while (e < s.size() && std::isalpha(static_cast<unsigned char>(s[e]))) ++e;
    static constexpr std::string_view kWords[] = {"include", "define", "undef", "ifdef", "ifndef", "elsif", "else", "endif", "line"};
    return std::ranges::contains(kWords, s.substr(0, e)) && (e == s.size() || (s[e] != '_' && !std::isdigit(static_cast<unsigned char>(s[e]))));
}

std::vector<Tok> rdl_tokens(std::string_view s) {
    std::vector<Tok> out;
    u32 line = 1;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\n') {
            ++line, ++i;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (s.compare(i, 2, "//") == 0) {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (s.compare(i, 2, "/*") == 0) {
            const size_t e = s.find("*/", i + 2);
            for (size_t k = i; k < std::min(e, s.size()); ++k) line += s[k] == '\n';
            i = e == std::string_view::npos ? s.size() : e + 2;
            continue;
        }
        if (c == '"') {
            std::string v;
            const u32 at = line;
            for (++i; i < s.size() && s[i] != '"'; ++i) {
                if (s[i] == '\\' && i + 1 < s.size()) ++i;
                if (s[i] == '\n') ++line;
                v += s[i];
            }
            ++i;
            out.push_back({v, at, false, true});
            continue;
        }
        if (c == '`' && directive(s.substr(i + 1))) {  // (`include "common.rdl": to its line's end, and on past a \ there)
            for (; i < s.size() && s[i] != '\n'; ++i)
                if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '\n') ++i, ++line;
            continue;
        }
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '\'') {
            size_t e = i;
            while (e < s.size() && (std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '_' || s[e] == '\'')) ++e;
            out.push_back({std::string(s.substr(i, e - i)), line, true, false});
            i = e;
            continue;
        }
        if (s.compare(i, 2, "+=") == 0 || s.compare(i, 2, "%=") == 0 || s.compare(i, 2, "->") == 0) {
            out.push_back({std::string(s.substr(i, 2)), line, false, false});
            i += 2;
            continue;
        }
        out.push_back({std::string(1, c), line, false, false});
        ++i;
    }
    return out;
}

struct RdlInst;
struct RdlDef {
    std::string kind;  // addrmap regfile reg field
    std::string name;
    std::map<std::string, std::string> props;  // as written (sw: rw, regwidth: 32, desc: ...)
    std::vector<RdlInst> kids;
    u32 line = 0;
    const RdlDef* of = nullptr;  // (a copy, with an instance's defaults: the definition it is of)
};
struct RdlInst {
    std::shared_ptr<RdlDef> def;
    std::string name;
    std::vector<u64> dims;
    bool at_set = false, stride_set = false;
    u64 at = 0, stride = 0;
    bool range = false;  // [msb:lsb]
    u64 msb = 0, lsb = 0, width = 0;
    bool has_reset = false;
    u64 reset = 0;
    u32 line = 0;

    u64 count() const {
        u64 n = 1;
        for (const u64 d : dims) n = std::min<u64>(n * std::clamp<u64>(d, 1, 4096), 4096);
        return n;
    }
    // What the k-th of an array adds to its name.
    std::string index(u64 k) const { return dims.empty() ? std::string() : "[" + std::to_string(k) + "]"; }
};

struct Rdl {
    std::vector<Tok> t;
    size_t i = 0;
    std::string why;
    std::map<std::string, std::shared_ptr<RdlDef>> defs;
    std::vector<std::shared_ptr<RdlDef>> tops;   // addrmaps defined at the top level, in order
    std::vector<RdlInst> top_insts;              // instances at the top level

    bool at(std::string_view s) const { return i < t.size() && t[i].t == s && !t[i].str; }
    bool eat(std::string_view s) {
        if (!at(s)) return false;
        ++i;
        return true;
    }
    bool fail(std::string w) {
        if (why.empty()) why = "line " + std::to_string(i < t.size() ? t[i].line : (t.empty() ? 0 : t.back().line)) + ": " + std::move(w);
        return false;
    }
    // Past a statement it does not know: to its ';' (brackets balanced).
    void skip_statement() {
        int depth = 0;
        for (; i < t.size(); ++i) {
            if (t[i].str) continue;
            if (t[i].t == "{" || t[i].t == "(" || t[i].t == "[") ++depth;
            else if (t[i].t == "}" || t[i].t == ")" || t[i].t == "]") --depth;
            else if (t[i].t == ";" && depth <= 0) {
                ++i;
                return;
            }
            if (depth < 0) return;
        }
    }
    static bool component(std::string_view w) { return w == "addrmap" || w == "regfile" || w == "reg" || w == "field" || w == "mem"; }

    bool num(u64* v) {
        if (i >= t.size() || !number(t[i].t, v)) return fail("a number was expected, not \"" + (i < t.size() ? t[i].t : std::string()) + "\"");
        ++i;
        return true;
    }

    // A body's statements until its '}'. `defaults`: those of what it is in, which
    // hold in it too, except where it has its own.
    bool body(RdlDef& d, std::map<std::string, std::string> defaults) {
        std::map<std::string, std::string> own;
        while (i < t.size() && !at("}")) {
            if (eat(";")) continue;
            if (at("default")) {
                ++i;
                if (i + 2 < t.size() && t[i + 1].t == "=") {
                    defaults[t[i].t] = own[t[i].t] = t[i + 2].t;
                    i += 3;
                    eat(";");
                } else if (i + 1 < t.size() && t[i].word && t[i + 1].t == ";") {  // (default woclr;)
                    defaults[t[i].t] = own[t[i].t] = "true";
                    i += 2;
                } else {
                    skip_statement();
                }
                continue;
            }
            if (at("enum") || at("property") || at("signal") || at("constraint") || at("struct")) {
                skip_statement();
                continue;
            }
            const bool external = eat("external") || eat("internal");
            (void)external;
            if (i < t.size() && component(t[i].t)) {
                if (!definition(&d, defaults)) return false;
                continue;
            }
            // NAME = value; (a property), NAME; (a boolean property), TYPE inst ...; (an instance of a named definition)
            if (i + 1 < t.size() && t[i].word && (t[i + 1].t == "=" || t[i + 1].t == ";")) {
                const std::string key = t[i].t;
                if (t[i + 1].t == ";") {
                    d.props[key] = "true";
                    i += 2;
                    continue;
                }
                i += 2;
                std::string v;
                while (i < t.size() && !at(";")) v += (v.empty() ? "" : " ") + t[i++].t;
                d.props[key] = v;
                eat(";");
                continue;
            }
            if (i + 1 < t.size() && t[i].word && t[i + 1].t == "->") {  // (inst->prop = value: a property of a child)
                skip_statement();
                continue;
            }
            if (i < t.size() && t[i].word && defs.contains(t[i].t)) {
                const std::shared_ptr<RdlDef> def = defs[t[i].t];
                ++i;
                if (!instances(def, &d.kids)) return false;
                continue;
            }
            skip_statement();
        }
        // (Given to a copy: another instance of the same definition may be where there are other defaults, or none.)
        for (RdlInst& in : d.kids) {
            if (!in.def || std::ranges::all_of(own, [&](const auto& p) { return in.def->props.contains(p.first); })) continue;
            const RdlDef* const of = in.def->of ? in.def->of : in.def.get();
            in.def = std::make_shared<RdlDef>(*in.def);
            in.def->of = of;
            in.def->props.insert(own.begin(), own.end());
        }
        return true;
    }

    // addrmap NAME { ... } [instances] ;   or   reg { ... } name ...;
    bool definition(RdlDef* parent, const std::map<std::string, std::string>& defaults) {
        auto d = std::make_shared<RdlDef>();
        d->kind = t[i].t;
        d->line = t[i].line;
        ++i;
        if (i < t.size() && t[i].word && !at("{")) d->name = t[i++].t;
        if (!eat("{")) return fail("a { was expected after " + d->kind + (d->name.empty() ? "" : " " + d->name));
        if (!body(*d, defaults)) return false;
        if (!eat("}")) return fail("the } of " + d->kind + " " + d->name + " is missing");
        for (const auto& [k, v] : defaults)
            if (!d->props.contains(k)) d->props[k] = v;
        if (!d->name.empty()) defs[d->name] = d;
        if (at(";")) {
            ++i;
            if (!parent && d->kind == "addrmap") tops.push_back(d);
            return true;
        }
        return instances(d, parent ? &parent->kids : &top_insts);
    }

    // name [dims] [msb:lsb] = reset @ addr += stride, ... ;
    bool instances(const std::shared_ptr<RdlDef>& def, std::vector<RdlInst>* into) {
        for (;;) {
            if (i >= t.size() || !t[i].word) return fail("an instance's name was expected");
            RdlInst in;
            in.def = def;
            in.name = t[i].t;
            in.line = t[i].line;
            ++i;
            while (eat("[")) {
                u64 a = 0;
                if (!num(&a)) return false;
                if (eat(":")) {
                    u64 b = 0;
                    if (!num(&b)) return false;
                    in.range = true, in.msb = std::max(a, b), in.lsb = std::min(a, b);
                } else if (def->kind == "field") {
                    in.width = a;
                } else {
                    in.dims.push_back(a);
                }
                if (!eat("]")) return fail("a ] was expected");
            }
            if (eat("(")) {  // (parameters: not followed)
                --i;
                int depth = 0;
                for (; i < t.size(); ++i) {
                    if (t[i].t == "(") ++depth;
                    else if (t[i].t == ")" && --depth == 0) break;
                }
                ++i;
            }
            if (eat("=")) {
                if (!num(&in.reset)) return false;
                in.has_reset = true;
            }
            if (eat("@")) {
                if (!num(&in.at)) return false;
                in.at_set = true;
            }
            if (eat("+=")) {
                if (!num(&in.stride)) return false;
                in.stride_set = true;
            }
            if (eat("%=")) {
                u64 al = 0;
                if (!num(&al)) return false;
            }
            into->push_back(std::move(in));
            if (eat(",")) continue;
            if (eat(";")) return true;
            return fail("a ; was expected after the instance " + into->back().name);
        }
    }

    bool parse() {
        while (i < t.size()) {
            if (eat(";")) continue;
            if (at("enum") || at("property") || at("signal") || at("struct")) {
                skip_statement();
                continue;
            }
            if (component(t[i].t)) {
                if (!definition(nullptr, {})) return false;
                continue;
            }
            if (t[i].word && defs.contains(t[i].t)) {
                const std::shared_ptr<RdlDef> def = defs[t[i].t];
                ++i;
                if (!instances(def, &top_insts)) return false;
                continue;
            }
            skip_statement();
        }
        return true;
    }
};

std::string rdl_access(const std::map<std::string, std::string>& p) {
    auto get = [&](const char* k) {
        const auto it = p.find(k);
        return it == p.end() ? std::string() : str_lower(it->second);
    };
    const std::string sw = get("sw"), onwrite = get("onwrite"), onread = get("onread");
    const auto word = [&](std::span<const Effect> of, const std::string& is) {  // (onwrite = woclr, or the property alone: woclr, rclr = true)
        const auto e = std::ranges::find_if(of, [&](const Effect& x) { return x.rdl == is || (is.empty() && get(std::string(x.rdl).c_str()) == "true"); });
        return e == of.end() ? std::string_view() : e->word;
    };
    const bool read = sw != "w" && sw != "w1", write = sw != "r";
    return access_word(read, write, sw == "w1" || sw == "rw1", word(kOnWrite, onwrite), word(kOnRead, onread));
}

std::string prop(const RdlDef& d, const char* k) {
    const auto it = d.props.find(k);
    return it == d.props.end() ? std::string() : it->second;
}

}  // namespace

bool reg_read_rdl(std::string_view text, RegMap* out, std::string* why) {
    *out = {};
    Rdl p;
    p.t = rdl_tokens(text);
    if (!p.parse()) return *why = p.why, false;
    // The top: the last instance of an addrmap at the top level, by its name and
    // address; else an addrmap no other instantiates (the last such).
    std::shared_ptr<RdlDef> top;
    std::map<const RdlDef*, bool> used;
    std::function<void(const RdlDef&)> mark = [&](const RdlDef& d) {
        for (const RdlInst& k : d.kids)
            if (k.def && !std::exchange(used[k.def->of ? k.def->of : k.def.get()], true)) mark(*k.def);
    };
    for (const auto& [n, d] : p.defs) mark(*d);
    for (const std::shared_ptr<RdlDef>& d : p.tops)
        if (!used[d.get()]) top = d;
    u64 top_base = 0;
    std::string top_name;
    for (const RdlInst& in : p.top_insts)
        if (in.def && in.def->kind == "addrmap") top = in.def, top_base = in.at, top_name = in.name;
    if (!top && !p.tops.empty()) top = p.tops.back();
    if (!top) return *why = "no addrmap in it", false;
    out->name = top_name.empty() ? top->name : top_name;
    // Each child addrmap of the top is a block; registers right under the top are a block of the top's name.
    auto reg_of = [&](const RdlInst& in, const std::string& path, u64 offset) {
        const RdlDef& d = *in.def;
        Reg r;
        r.name = path;
        r.offset = offset;
        u64 w = 32;
        if (!prop(d, "regwidth").empty()) number(prop(d, "regwidth"), &w);
        r.width = static_cast<u32>(w);
        r.desc = prop(d, "desc");
        r.line = in.line;
        r.from = d.name.empty() ? d.line : in.line;
        u32 next = 0;
        for (const RdlInst& f : d.kids) {
            if (!f.def || f.def->kind != "field") continue;
            RegField fd;
            fd.name = f.name;
            if (f.range) fd.lsb = static_cast<u32>(f.lsb), fd.width = static_cast<u32>(f.msb - f.lsb + 1);
            else {
                u64 fw = f.width;
                if (!fw && !prop(*f.def, "fieldwidth").empty()) number(prop(*f.def, "fieldwidth"), &fw);
                fd.lsb = next, fd.width = static_cast<u32>(fw ? fw : 1);
            }
            next = fd.lsb + fd.width;
            if (f.has_reset) fd.has_reset = true, fd.reset = f.reset;
            else if (!prop(*f.def, "reset").empty() && number(prop(*f.def, "reset"), &fd.reset)) fd.has_reset = true;
            fd.access = rdl_access(f.def->props);
            fd.desc = prop(*f.def, "desc");
            r.fields.push_back(std::move(fd));
        }
        finish(r);
        return r;
    };
    // Registers of a stretch (an addrmap or regfile), placed: @ given, else after the last, aligned to its size.
    std::function<void(const RdlDef&, u64, const std::string&, std::vector<Reg>&)> place = [&](const RdlDef& d, u64 base, const std::string& prefix, std::vector<Reg>& regs) {
        u64 next = 0;
        for (const RdlInst& in : d.kids) {
            if (!in.def || in.def->kind == "field" || in.def->kind == "mem") continue;
            const u64 count = in.count();
            // (its size: a register's bytes; a regfile's, from its own registers)
            u64 size = 4;
            std::vector<Reg> inner;
            if (in.def->kind == "reg") {
                u64 w = 32;
                if (!prop(*in.def, "regwidth").empty()) number(prop(*in.def, "regwidth"), &w);
                size = std::max<u64>(1, w / 8);
            } else {
                place(*in.def, 0, {}, inner);
                u64 end = 0;
                for (const Reg& r : inner) end = std::max(end, r.offset + r.width / 8);
                size = std::max<u64>(4, end);
            }
            u64 at = in.at_set ? in.at : (next + size - 1) / size * size;
            if (!in.at_set && in.def->kind != "reg") {  // (a regfile is aligned to a power of two at least its size)
                u64 al = 1;
                while (al < size) al <<= 1;
                at = (next + al - 1) / al * al;
            }
            const u64 stride = in.stride_set ? in.stride : size;
            for (u64 k = 0; k < count; ++k) {
                const std::string name = prefix + in.name + in.index(k);
                const u64 off = base + at + k * stride;
                if (in.def->kind == "reg") {
                    regs.push_back(reg_of(in, name, off));
                } else if (in.def->kind == "regfile") {
                    for (Reg r : inner) {
                        r.name = name + "." + r.name;
                        r.offset += off;
                        regs.push_back(std::move(r));
                    }
                } else {  // (an addrmap inside a regfile's place: its registers too)
                    place(*in.def, off, name + ".", regs);
                }
            }
            next = at + (count - 1) * stride + size;
        }
    };
    RegBlock own;
    own.name = out->name;
    own.base = top_base;
    u64 next = 0;
    for (const RdlInst& in : top->kids) {
        if (in.def && in.def->kind == "addrmap") {
            std::vector<Reg> regs;
            place(*in.def, 0, {}, regs);
            u64 end = 0;
            for (const Reg& r : regs) end = std::max(end, r.offset + r.width / 8);
            const u64 at = in.at_set ? in.at : next;
            std::ranges::stable_sort(regs, {}, &Reg::offset);
            const u64 size = std::max<u64>(end, 4), stride = in.stride_set ? in.stride : size, count = in.count();
            for (u64 k = 0; k < count; ++k) {  // (an array's: a block each)
                RegBlock b;
                b.name = in.name + in.index(k);
                b.base = top_base + at + k * stride;
                b.regs = regs;
                out->blocks.push_back(std::move(b));
            }
            next = at + (count - 1) * stride + size;
        }
    }
    RdlDef just_regs = *top;
    std::erase_if(just_regs.kids, [](const RdlInst& k) { return !k.def || k.def->kind == "addrmap"; });
    place(just_regs, 0, {}, own.regs);
    if (!own.regs.empty()) {
        std::ranges::stable_sort(own.regs, {}, &Reg::offset);
        out->blocks.insert(out->blocks.begin(), std::move(own));
    }
    if (out->blocks.empty()) return *why = "the addrmap " + out->name + " has no registers", false;
    return true;
}

bool reg_read(std::string_view path, std::string_view text, RegMap* out, std::string* why) {
    const std::string p = str_lower(path);
    if (p.ends_with(".xml") || p.ends_with(".ipxact") || trim(text.substr(0, 200)).starts_with("<")) return reg_read_ipxact(text, out, why);
    return reg_read_rdl(text, out, why);
}

namespace {

std::string ident(std::string_view s) {
    std::string out;
    for (const char c : s) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    while (out.find("__") != std::string::npos) out.erase(out.find("__"), 1);
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) out = "r_" + out;
    return out;
}

// A name as a member of a class of the UVM package: SystemVerilog's own words,
// and what UVM's class has under that name already, with an _ after them.
std::string member(std::string_view s) {
    static constexpr std::string_view kTaken[] = {
        "accept_on", "alias", "always", "always_comb", "always_ff", "always_latch", "and", "assert", "assign", "assume", "automatic", "before", "begin", "bind", "bins", "binsof", "bit", "break",
        "buf", "bufif0", "bufif1", "byte", "case", "casex", "casez", "cell", "chandle", "checker", "class", "clocking", "cmos", "config", "const", "constraint", "context", "continue", "cover",
        "covergroup", "coverpoint", "cross", "deassign", "default", "defparam", "design", "disable", "dist", "do", "edge", "else", "end", "endcase", "endchecker", "endclass", "endclocking",
        "endconfig", "endfunction", "endgenerate", "endgroup", "endinterface", "endmodule", "endpackage", "endprimitive", "endprogram", "endproperty", "endsequence", "endspecify", "endtable",
        "endtask", "enum", "event", "eventually", "expect", "export", "extends", "extern", "final", "first_match", "for", "force", "foreach", "forever", "fork", "forkjoin", "function", "generate",
        "genvar", "global", "highz0", "highz1", "if", "iff", "ifnone", "ignore_bins", "illegal_bins", "implements", "implies", "import", "incdir", "include", "initial", "inout", "input", "inside",
        "instance", "int", "integer", "interconnect", "interface", "intersect", "join", "join_any", "join_none", "large", "let", "liblist", "library", "local", "localparam", "logic", "longint",
        "macromodule", "matches", "medium", "modport", "module", "nand", "negedge", "nettype", "new", "nexttime", "nmos", "nor", "noshowcancelled", "not", "notif0", "notif1", "null", "or", "output",
        "package", "packed", "parameter", "pmos", "posedge", "primitive", "priority", "program", "property", "protected", "pull0", "pull1", "pulldown", "pullup", "pulsestyle_ondetect",
        "pulsestyle_onevent", "pure", "rand", "randc", "randcase", "randsequence", "rcmos", "real", "realtime", "ref", "reg", "reject_on", "release", "repeat", "restrict", "return", "rnmos", "rpmos",
        "rtran", "rtranif0", "rtranif1", "s_always", "s_eventually", "s_nexttime", "s_until", "s_until_with", "scalared", "sequence", "shortint", "shortreal", "showcancelled", "signed", "small",
        "soft", "solve", "specify", "specparam", "static", "string", "strong", "strong0", "strong1", "struct", "super", "supply0", "supply1", "sync_accept_on", "sync_reject_on", "table", "tagged",
        "task", "this", "throughout", "time", "timeprecision", "timeunit", "tran", "tranif0", "tranif1", "tri", "tri0", "tri1", "triand", "trior", "trireg", "type", "typedef", "union", "unique",
        "unique0", "unsigned", "until", "until_with", "untyped", "use", "uwire", "var", "vectored", "virtual", "void", "wait", "wait_order", "wand", "weak", "weak0", "weak1", "while", "wildcard",
        "wire", "with", "within", "wor", "xnor", "xor",
        // (what the package writes in the class, and `uvm_object_utils)
        "build", "create", "default_map", "get_object_type", "get_type", "get_type_name", "type_id"};
    std::string out = ident(s);
    if (std::ranges::contains(kTaken, out)) out += '_';
    return out;
}

std::string sv_hex(u64 v, u32 bits) {
    char b[40];
    std::snprintf(b, sizeof b, "%u'h%llx", std::max<u32>(1, bits), static_cast<unsigned long long>(v));
    return b;
}

// UVM's access names.
std::string uvm_access(const std::string& a) {
    static constexpr std::string_view kWords[] = {"RO", "WO", "W1C", "W1S", "W1T", "W0C", "W0S", "W0T", "WC", "WS", "WOC", "WOS", "RC", "RS", "WRC", "WRS", "W1", "RW"};
    if (std::ranges::contains(kWords, a)) return a;
    return a.starts_with("WO") ? "WO" : "RW";
}

}  // namespace

std::string reg_sv_package(const RegMap& m) {
    const std::string pkg = ident(m.name.empty() ? "regs" : m.name);
    std::string o = "// Written by blit from " + m.name + "'s register map.\n";
    o += "package " + pkg + "_ral_pkg;\n  import uvm_pkg::*;\n  `include \"uvm_macros.svh\"\n\n";
    for (const RegBlock& b : m.blocks) {
        const std::string bn = ident(b.name);
        for (const Reg& r : b.regs) {
            const std::string cn = bn + "_" + ident(r.name) + "_reg";
            o += "  class " + cn + " extends uvm_reg;\n    `uvm_object_utils(" + cn + ")\n";
            for (const RegField& f : r.fields) o += "    " + std::string(f.access == "RO" ? "" : "rand ") + "uvm_reg_field " + member(f.name) + ";\n";
            o += "\n    function new(string name = \"" + cn + "\");\n      super.new(name, " + std::to_string(r.width) + ", UVM_NO_COVERAGE);\n    endfunction\n\n";
            o += "    virtual function void build();\n";
            for (const RegField& f : r.fields) {
                const std::string fn = member(f.name);
                o += "      " + fn + " = uvm_reg_field::type_id::create(\"" + fn + "\");\n";
                o += "      " + fn + ".configure(this, " + std::to_string(f.width) + ", " + std::to_string(f.lsb) + ", \"" + uvm_access(f.access) + "\", 0, " +
                     sv_hex(f.reset, f.width) + ", " + (f.has_reset ? "1" : "0") + ", " + (f.access == "RO" ? "0" : "1") + ", 0);\n";
            }
            if (r.fields.empty()) o += "      // (no fields)\n";
            o += "    endfunction\n  endclass\n\n";
        }
        const std::string blk = bn + "_block";
        o += "  class " + blk + " extends uvm_reg_block;\n    `uvm_object_utils(" + blk + ")\n";
        for (const Reg& r : b.regs) o += "    rand " + bn + "_" + ident(r.name) + "_reg " + member(r.name) + ";\n";
        o += "\n    function new(string name = \"" + blk + "\");\n      super.new(name, UVM_NO_COVERAGE);\n    endfunction\n\n";
        u32 bytes = 4;
        for (const Reg& r : b.regs) bytes = std::max(bytes, r.width / 8);
        o += "    virtual function void build();\n      default_map = create_map(\"default_map\", " + sv_hex(b.base, 64) + ", " + std::to_string(bytes) + ", UVM_LITTLE_ENDIAN);\n";
        for (const Reg& r : b.regs) {
            const std::string rn = member(r.name);
            o += "      " + rn + " = " + bn + "_" + ident(r.name) + "_reg::type_id::create(\"" + r.name + "\");\n";
            o += "      " + rn + ".configure(this);\n      " + rn + ".build();\n";
            o += "      default_map.add_reg(" + rn + ", " + sv_hex(r.offset, 32) + ", \"" + uvm_access(r.access) + "\");\n";
        }
        o += "      lock_model();\n    endfunction\n  endclass\n\n";
    }
    o += "endpackage\n";
    return o;
}

std::string reg_c_header(const RegMap& m) {
    const std::string top = str_upper(ident(m.name.empty() ? "regs" : m.name));
    std::string o = "/* Written by blit from " + m.name + "'s register map. */\n";
    o += "#ifndef " + top + "_REGS_H\n#define " + top + "_REGS_H\n\n";
    auto line = [&](const std::string& name, const std::string& value) {
        std::string l = "#define " + name;
        if (l.size() < 48) l.resize(48, ' ');
        o += l + " " + value + "\n";
    };
    for (const RegBlock& b : m.blocks) {
        const std::string bn = str_upper(ident(b.name));
        o += "/* " + b.name + " */\n";
        line(bn + "_BASE", reg_hex(b.base, 32) + "u");
        for (const Reg& r : b.regs) {
            const std::string rn = bn + "_" + str_upper(ident(r.name));
            line(rn + "_OFFSET", reg_hex(r.offset, 16) + "u");
            line(rn + "_RESET", reg_hex(r.reset, r.width) + "u");
            for (const RegField& f : r.fields) {
                const std::string fn = rn + "_" + str_upper(ident(f.name));
                line(fn + "_SHIFT", std::to_string(f.lsb) + "u");
                line(fn + "_MASK", reg_hex(mask(f.width) << f.lsb, r.width) + "u");
            }
        }
        o += "\n";
    }
    o += "#endif\n";
    return o;
}

}  // namespace blit
