// RenderDoc's .rdc files read (gfxcapture.hpp). The file: a header, the
// frame's thumbnail, what made it, then sections, each a kind, a name and
// its bytes, packed with LZ4 or Zstandard in pages. The frame's section is
// chunks, one a call (and some of RenderDoc's own: what each resource held
// as the frame started), 64 bytes apart: a number that says which call,
// when, how long, and its parameters one after another, which GfxApi's
// tables name (gfx/calls.z).
#include "gfxcapture.hpp"

#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

#include "amount.hpp"
#include "compat.hpp"  // (BLIT_HAS_EMBED)
#include "fsio.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr u8 kPacked[] = {
#embed "gfx/calls.z"
};
#else
constexpr u8 kPacked[] = {0};  // (a compiler without #embed, as an older clangd: calls by number alone)
#endif

constexpr u32 kDepthMost = 64;           // (structures in each other)
constexpr size_t kValuesMost = 4u << 20;  // (one call's)

enum class Base : u8 { kUnsigned, kSigned, kFloat, kBool, kChar, kText, kBytes, kId, kEnum, kStruct, kNext, kRest };

struct Field {
    std::string_view name, type;
    Base base = Base::kUnsigned;
    u8 size = 4;
    u8 arrays = 0;
    bool optional = false, repeats = false;
    u32 ref = 0;  // an enum's or a struct's
    u32 since = 0, until = ~0u;
    u8 when = 0;  // 1: only if `asks` says so, 2: only if it does not
    std::string_view asks;
    std::vector<u64> values;
};

struct Shape {
    std::string_view name;
    std::vector<Field> fields;
};

struct Words {
    std::string_view name;
    bool flags = false;
    u8 size = 4;
    std::vector<std::pair<u64, std::string_view>> of;
};

struct Chunk {
    std::string_view name;
    bool known = false;
    Shape shape;
};

std::string_view next_word(std::string_view* s, char by) {
    const size_t e = s->find(by);
    const std::string_view w = s->substr(0, e);
    s->remove_prefix(e == std::string_view::npos ? s->size() : e + 1);
    return w;
}

u64 number(std::string_view s) {
    i64 v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return static_cast<u64>(v);
}

std::string unpacked() {
    std::string text(1u << 20, '\0');
    for (;;) {
        uLongf size = static_cast<uLongf>(text.size());
        const int r = uncompress(reinterpret_cast<Bytef*>(text.data()), &size, kPacked, static_cast<uLong>(sizeof kPacked));
        if (r == Z_BUF_ERROR && text.size() < (64u << 20)) {
            text.resize(text.size() * 2);
            continue;
        }
        text.resize(r == Z_OK ? static_cast<size_t>(size) : 0);
        return text;
    }
}

}  // namespace

struct GfxApi {
    std::string_view name;
    std::unordered_map<u32, Chunk> chunks;
    std::unordered_map<std::string_view, Shape> initial;
};

namespace {

// calls.z read: gfx/generate.py says what its lines are.
struct Tables {
    std::string text;
    std::vector<Words> words;
    std::vector<Shape> shapes;
    std::unordered_map<std::string_view, u32> word_at, shape_at;
    std::map<u64, u32> next;  // a Vulkan sType's structure
    std::vector<std::unique_ptr<GfxApi>> apis;

    Tables() : text(unpacked()) {
        std::vector<std::pair<Shape*, std::string_view>> late;  // (fields are read once every name is known)
        std::vector<std::pair<u64, std::string_view>> nexts;
        std::vector<std::string_view> shape_lines;
        std::string_view all = text;
        GfxApi* api = nullptr;
        while (!all.empty()) {
            std::string_view line = next_word(&all, '\n');
            std::string_view fields = line;
            std::string_view head = next_word(&fields, '|');
            const std::string_view kind = next_word(&head, ' ');
            if (kind == "enum" || kind == "flags") {
                Words w;
                w.name = next_word(&head, ' ');
                w.flags = kind == "flags";
                w.size = static_cast<u8>(number(head));
                while (!fields.empty()) {
                    std::string_view one = next_word(&fields, '|');
                    const u64 v = number(next_word(&one, '='));
                    w.of.emplace_back(v, one);
                }
                if (!w.flags) std::ranges::stable_sort(w.of, {}, &std::pair<u64, std::string_view>::first);
                word_at.emplace(w.name, static_cast<u32>(words.size()));
                words.push_back(std::move(w));
            } else if (kind == "struct") {
                shape_at.emplace(head, static_cast<u32>(shapes.size()));
                shapes.push_back({head, {}});
                shape_lines.push_back(fields);
            } else if (kind == "next") {
                const u64 v = number(next_word(&head, ' '));
                nexts.emplace_back(v, head);
            } else if (kind == "api") {
                api = apis.emplace_back(std::make_unique<GfxApi>()).get();
                api->name = next_word(&head, ' ');
            } else if (kind == "chunk" && api) {
                const u32 id = static_cast<u32>(number(next_word(&head, ' ')));
                Chunk& c = api->chunks[id];
                c.name = c.shape.name = head;
                c.known = fields != "?";
                if (c.known) late.emplace_back(&c.shape, fields);
            } else if (kind == "initial" && api) {
                Shape& s = api->initial[head];
                s.name = head;
                late.emplace_back(&s, fields);
            }
        }
        for (size_t i = 0; i < shapes.size(); ++i) read_fields(&shapes[i], shape_lines[i]);
        for (auto& [s, f] : late) read_fields(s, f);
        for (const auto& [v, s] : nexts)
            if (const auto it = shape_at.find(s); it != shape_at.end()) next[v] = it->second;
        std::ranges::replace(text, '~', ' ');  // (a name's spaces)
    }

    void read_fields(Shape* s, std::string_view line) {
        while (!line.empty()) {
            std::string_view one = next_word(&line, '|');
            Field f;
            f.name = next_word(&one, ' ');
            if (f.name == "next") {
                f.base = Base::kNext;
                s->fields.push_back(std::move(f));
                continue;
            }
            f.type = next_word(&one, ' ');
            type_of(&f);
            while (!one.empty()) {
                std::string_view m = next_word(&one, ' ');
                if (m == "[]") {
                    ++f.arrays;
                } else if (m == "?") {
                    f.optional = true;
                } else if (m == "*") {
                    f.repeats = true;
                } else {
                    const std::string_view what = next_word(&m, '=');
                    if (what == "since") {
                        f.since = static_cast<u32>(number(m));
                    } else if (what == "until") {
                        f.until = static_cast<u32>(number(m));
                    } else {
                        f.when = what == "if" ? 1 : 2;
                        f.asks = next_word(&m, ':');
                        while (!m.empty()) f.values.push_back(number(next_word(&m, ',')));
                    }
                }
            }
            s->fields.push_back(std::move(f));
        }
    }

    void type_of(Field* f) const {
        struct Named {
            std::string_view name;
            Base base;
            u8 size;
        };
        static constexpr Named kNamed[] = {{"u8", Base::kUnsigned, 1}, {"u16", Base::kUnsigned, 2}, {"u32", Base::kUnsigned, 4}, {"u64", Base::kUnsigned, 8}, {"i8", Base::kSigned, 1}, {"i16", Base::kSigned, 2}, {"i32", Base::kSigned, 4}, {"i64", Base::kSigned, 8}, {"f32", Base::kFloat, 4}, {"f64", Base::kFloat, 8}, {"bool", Base::kBool, 1}, {"char", Base::kChar, 1}, {"str", Base::kText, 0}, {"buf", Base::kBytes, 0}, {"rest", Base::kRest, 0}, {"id", Base::kId, 8}};
        for (const Named& n : kNamed)
            if (n.name == f->type) return f->base = n.base, f->size = n.size, void();
        if (f->type.starts_with("id:")) return f->base = Base::kId, f->size = 8, f->type.remove_prefix(3);
        if (const auto e = word_at.find(f->type); e != word_at.end()) return f->base = Base::kEnum, f->ref = e->second, f->size = words[e->second].size, void();
        const auto s = shape_at.find(f->type);
        f->base = Base::kStruct;
        f->ref = s == shape_at.end() ? ~0u : s->second;
    }
};

const Tables& tables() {
    static const Tables t;
    return t;
}

std::string word_for(const Words& w, u64 v) {
    if (!w.flags) {
        const auto it = std::ranges::lower_bound(w.of, v, {}, &std::pair<u64, std::string_view>::first);
        return it != w.of.end() && it->first == v ? std::string(it->second) : std::string();
    }
    std::string out;
    u64 left = v;
    for (const auto& [bit, name] : w.of) {
        if (bit ? (left & bit) != bit : v != 0) continue;
        out += (out.empty() ? "" : " | ") + std::string(name);
        left &= ~bit;
    }
    if (left && !out.empty()) {
        char s[24];
        std::snprintf(s, sizeof s, " | 0x%llx", static_cast<unsigned long long>(left));
        out += s;
    }
    return out;
}

// One call's bytes read into values.
struct Reader {
    std::string_view data;  // (the whole section: buffers are aligned in it)
    u64 at = 0, end = 0;
    u64 version = 0;
    const Tables& t = tables();
    size_t made = 0;
    std::string why;

    bool fail(std::string w) {
        if (why.empty()) why = std::move(w);
        return false;
    }
    bool take(u32 n, u64* v) {
        if (n > end - at) return fail("it is shorter than its parameters");
        *v = 0;
        std::memcpy(v, data.data() + at, n);
        at += n;
        return true;
    }
    bool bytes(u64 n, std::string_view* out) {
        if (n > end - at) return fail("it is shorter than its parameters");
        *out = data.substr(static_cast<size_t>(at), static_cast<size_t>(n));
        at += n;
        return true;
    }

    bool one(const Field& f, GfxValue* v, u32 depth) {
        if (++made > kValuesMost) return fail("it has more values than are read");
        v->type = f.type;
        switch (f.base) {
            case Base::kUnsigned:
            case Base::kChar:
                v->kind = GfxValue::Kind::kUint;
                return take(f.size, &v->u);
            case Base::kSigned: {
                v->kind = GfxValue::Kind::kInt;
                if (!take(f.size, &v->u)) return false;
                const u32 up = 64 - 8u * f.size;
                v->u = static_cast<u64>(static_cast<i64>(v->u << up) >> up);
                return true;
            }
            case Base::kFloat:
                v->kind = GfxValue::Kind::kFloat;
                if (!take(f.size, &v->u)) return false;
                v->f = f.size == 4 ? static_cast<double>(std::bit_cast<float>(static_cast<u32>(v->u))) : std::bit_cast<double>(v->u);
                return true;
            case Base::kBool: v->kind = GfxValue::Kind::kBool; return take(1, &v->u);
            case Base::kId: v->kind = GfxValue::Kind::kResource; return take(8, &v->u);
            case Base::kEnum:
                v->kind = GfxValue::Kind::kEnum;
                if (!take(f.size, &v->u)) return false;
                // (An enum's value is an int's.)
                v->text = word_for(t.words[f.ref], v->u);
                return true;
            case Base::kText: {
                v->kind = GfxValue::Kind::kText;
                u64 n;
                std::string_view s;
                if (!take(4, &n) || !bytes(n, &s)) return false;
                v->text = s;
                return true;
            }
            case Base::kBytes: {
                v->kind = GfxValue::Kind::kBytes;
                u64 n;
                if (!take(8, &n)) return false;
                const u64 up = (at + 63) & ~u64{63};
                if (up > end && n) return fail("it is shorter than its parameters");
                at = std::min(up, end);
                return bytes(n, &v->bytes);
            }
            case Base::kRest:
                v->kind = GfxValue::Kind::kBytes;
                return bytes(end - at, &v->bytes);
            case Base::kStruct:
                if (f.ref == ~0u) return fail("blit's tables do not say what its " + std::string(f.type) + " holds");
                return shape(t.shapes[f.ref], v, depth + 1);
            case Base::kNext: break;
        }
        return fail("blit's tables are damaged");
    }

    bool array(const Field& f, u8 levels, GfxValue* v, u32 depth) {
        if (!levels) return one(f, v, depth);
        v->kind = GfxValue::Kind::kArray;
        v->type = f.type;
        u64 n;
        if (!take(8, &n)) return false;
        if (n > end - at) return fail("it is shorter than its parameters");  // (each takes a byte at least)
        v->kids.reserve(static_cast<size_t>(std::min<u64>(n, 4096)));
        for (u64 i = 0; i < n; ++i)
            if (!array(f, static_cast<u8>(levels - 1), &v->kids.emplace_back(), depth)) return false;
        return true;
    }

    // Whether what is left is only what RenderDoc left room for and did not need: it filled that with 0xBB.
    bool padding() const {
        const std::string_view rest = data.substr(static_cast<size_t>(at), static_cast<size_t>(end - at));
        return rest.find_first_not_of('\xBB') == std::string_view::npos;
    }

    bool wanted(const Field& f, const GfxValue& of) const {
        if (version < f.since || version >= f.until) return false;
        if (!f.when) return true;
        const GfxValue* by = of.kid(f.asks);
        const u64 v = by ? by->u : 0;
        const bool says = f.values.empty() ? v != 0 : std::ranges::find(f.values, v) != f.values.end();
        return says == (f.when == 1);
    }

    bool shape(const Shape& s, GfxValue* v, u32 depth) {
        v->kind = GfxValue::Kind::kStruct;
        if (v->type.empty()) v->type = s.name;
        return depth > kDepthMost ? fail("its structures are too deep in each other") : fields(s, v, depth);
    }

    bool fields(const Shape& s, GfxValue* v, u32 depth) {
        for (const Field& f : s.fields) {
            if (f.base == Base::kNext) {
                if (!next(v, depth)) return false;
                continue;
            }
            if (!wanted(f, *v)) continue;
            if (f.repeats && padding()) continue;
            do {
                GfxValue& k = v->kids.emplace_back();
                k.name = f.name;
                k.type = f.type;
                u64 there = 1;
                if (f.optional && !take(1, &there)) return false;
                if (there && !array(f, f.arrays, &k, depth)) return false;
            } while (f.repeats && !padding());
        }
        return true;
    }

    // A Vulkan structure's sType, and the one behind it, if there is one.
    bool next(GfxValue* v, u32 depth) {
        static const u32 kTypes = [] {
            const auto it = tables().word_at.find("VkStructureType");
            return it == tables().word_at.end() ? ~0u : it->second;
        }();
        if (kTypes == ~0u) return fail("blit's tables are damaged");
        GfxValue& s = v->kids.emplace_back();
        s.name = "sType";
        s.type = "VkStructureType";
        s.kind = GfxValue::Kind::kEnum;
        if (!take(4, &s.u)) return false;
        s.text = word_for(t.words[kTypes], s.u);
        GfxValue& p = v->kids.emplace_back();
        p.name = "pNext";
        p.type = "void *";
        u64 there, kind;
        if (!take(1, &there)) return false;
        if (!there) return true;
        if (!take(4, &kind)) return false;
        const auto it = this->t.next.find(kind);
        if (it == this->t.next.end()) {
            const std::string w = word_for(t.words[kTypes], kind);
            return fail("blit's tables do not say what " + (w.empty() ? "structure " + std::to_string(kind) : w) + " holds");
        }
        if (!take(1, &there)) return false;
        p.type = {};
        return !there || shape(t.shapes[it->second], &p, depth + 1);
    }
};

struct Section {
    GfxSection about;
    u64 version = 0;
    u32 flags = 0;
    std::string_view bytes;
};

struct Rdc {
    std::string made_by;
    std::string_view thumbnail;
    u32 driver = 0;
    double ticks_us = 1;  // (a microsecond's)
    u64 base = 0;
    std::vector<Section> sections;
};

bool cut_short(std::string* why) { return *why = "the capture is cut short", false; }

bool read_file(std::string_view file, Rdc* r, std::string* why) {
    if (!gfx_is_rdc(file)) return *why = "it is not a RenderDoc capture", false;
    PackedBytes b{file};
    const u32 version = b.u32_at(8);
    const u64 head = b.u32_at(12);
    if (version < 0x100 || version > 0x1FF) return *why = "it is of a version of RenderDoc's files blit does not read (" + std::to_string(version >> 8) + "." + std::to_string(version & 0xFF) + ")", false;
    r->made_by = std::string(b.cut(16, 16)).c_str();  // ("1.47 v1.47": its version, then what it was built from)
    r->made_by.resize(std::min(r->made_by.find(' '), r->made_by.size()));
    u64 at = 32;
    const u64 length = b.u32_at(at + 4);
    r->thumbnail = b.cut(at + 8, length);
    at += 8 + length;
    at += 8;  // (the machine's number)
    r->driver = b.u32_at(at);
    const u64 name = b.has(at + 4, 1) ? b.at(at + 4, 1) : 0;
    at += 5 + name;
    if (version >= 0x102 && b.has(at, 16)) {
        r->base = b.at(at, 8);
        const double f = std::bit_cast<double>(b.at(at + 8, 8));
        if (std::isfinite(f) && f > 0) r->ticks_us = f;
    }
    if (!b.ok || head > file.size() || head < at) return cut_short(why);
    at = head;
    while (at < file.size()) {
        Section s;
        const u8 ascii = static_cast<u8>(file[static_cast<size_t>(at)]);
        if (ascii == 'A') {  // (as text: "A", its length, its type, its version, its name, a line each)
            std::string_view rest = file.substr(static_cast<size_t>(at));
            const size_t whole = rest.size();
            next_word(&rest, '\n');
            const u64 n = number(next_word(&rest, '\n'));
            s.about.type = static_cast<u32>(number(next_word(&rest, '\n')));
            s.version = number(next_word(&rest, '\n'));
            s.about.name = next_word(&rest, '\n');
            if (n > rest.size()) return cut_short(why);
            s.bytes = rest.substr(0, static_cast<size_t>(n));
            s.about.bytes = n;
            at += whole - rest.size() + n;
        } else {
            if (!b.has(at, 40)) return cut_short(why);
            s.about.type = b.u32_at(at + 4);
            const u64 packed = b.at(at + 8, 8);
            s.about.bytes = b.at(at + 16, 8);
            s.version = b.at(at + 24, 8);
            s.flags = b.u32_at(at + 32);
            const u64 n = b.u32_at(at + 36);
            if (!b.has(at + 40, n) || !b.has(at + 40 + n, packed)) return cut_short(why);
            s.about.name = std::string(b.cut(at + 40, n)).c_str();
            s.bytes = b.cut(at + 40 + n, packed);
            at += 40 + n + packed;
        }
        r->sections.push_back(std::move(s));
    }
    return true;
}

bool unpack_section(const Section& s, std::string* out, std::string* why, std::stop_token stop) {
    if (s.about.bytes > kGfxMost) return *why = "its calls take " + size_text(s.about.bytes) + " unpacked; blit reads up to " + size_text(kGfxMost), false;
    const bool lz4 = s.flags & 2, zstd = s.flags & 4;
    if (!lz4 && !zstd) return *out = s.bytes, true;
    PackedBytes b{s.bytes};
    out->clear();
    out->reserve(static_cast<size_t>(std::min<u64>(s.about.bytes, s.bytes.size() * 32 + 4096)));  // (what the file says is not believed past that)
    u64 at = 0;
    while (at < s.bytes.size() && out->size() < s.about.bytes) {
        if (stop.stop_requested()) return *why = "stopped", false;
        if (!b.has(at, 4)) return cut_short(why);
        const u32 n = b.u32_at(at);
        at += 4;
        if (!b.has(at, n)) return cut_short(why);
        const std::string_view page = b.cut(at, n);
        at += n;
        const u64 most = s.about.bytes - out->size();
        u64 used;
        if (lz4 ? !unpack_lz4_next(page, out->size() > 65536 ? out->size() - 65536 : 0, most, out, why) : !unpack_zstd(page, most, out, &used, why)) return false;
    }
    return out->size() == s.about.bytes || cut_short(why);
}

struct Driver {
    u32 number;
    std::string_view name, tables;
};
// (RDCDriver: the captures' own numbers.)
constexpr Driver kDrivers[] = {{1, "D3D11", "D3D11"}, {2, "OpenGL", "OpenGL"}, {4, "D3D12", "D3D12"}, {8, "Vulkan", "Vulkan"}, {9, "OpenGL ES", "OpenGL"}, {11, "Metal", ""}};

}  // namespace

const GfxValue* GfxValue::kid(std::string_view n) const {
    for (const GfxValue& k : kids)
        if (k.name == n) return &k;
    return nullptr;
}

const GfxValue* GfxValue::at(std::string_view path) const {
    const GfxValue* v = this;
    while (v && !path.empty()) {
        // (A name may have dots of its own: "geometry.triangles".)
        if (const GfxValue* whole = v->kid(path)) return whole;
        const std::string_view w = next_word(&path, '.');
        if (v->kind == Kind::kArray) {
            const u64 i = number(w);
            v = !w.empty() && w[0] >= '0' && w[0] <= '9' && i < v->kids.size() ? &v->kids[static_cast<size_t>(i)] : nullptr;
        } else {
            v = v->kid(w);
        }
    }
    return v;
}

u64 GfxValue::num(std::string_view path, u64 otherwise) const {
    const GfxValue* v = at(path);
    if (!v || v->kind == Kind::kNull || v->kind == Kind::kStruct || v->kind == Kind::kText) return otherwise;
    if (v->kind == Kind::kArray) return v->kids.size();
    if (v->kind == Kind::kFloat) return v->f > 0 && v->f < 1.8e19 ? static_cast<u64>(v->f) : 0;
    return v->u;
}

std::string GfxValue::word(std::string_view path) const {
    const GfxValue* v = at(path);
    return v ? v->text : std::string();
}

std::string GfxValue::line(size_t most) const {
    char s[64];
    switch (kind) {
        case Kind::kNull: return "NULL";
        case Kind::kUint: return std::to_string(u);
        case Kind::kInt: return std::to_string(static_cast<i64>(u));
        case Kind::kBool: return u ? "true" : "false";
        case Kind::kText: return text;
        case Kind::kResource: return u ? std::string(type.empty() || type == "id" ? "Resource" : type) + " " + std::to_string(u) : "none";
        case Kind::kEnum: return text.empty() ? std::to_string(u) : text;
        case Kind::kBytes: return size_text(bytes.size());
        case Kind::kFloat: {
            const auto [p, e] = std::to_chars(s, s + sizeof s, static_cast<float>(f) == f ? static_cast<double>(static_cast<float>(f)) : f);
            if (static_cast<double>(static_cast<float>(f)) == f) {
                const auto r = std::to_chars(s, s + sizeof s, static_cast<float>(f));
                return std::string(s, r.ptr);
            }
            return e == std::errc() ? std::string(s, p) : "?";
        }
        case Kind::kStruct:
        case Kind::kArray: break;
    }
    if (kids.empty()) return kind == Kind::kArray ? "[]" : "{}";
    const bool list = kind == Kind::kArray;
    std::string out = list ? "[" : "{ ";
    for (size_t i = 0; i < kids.size(); ++i) {
        if (i) out += ", ";
        if (out.size() >= most) return out + "\xE2\x80\xA6" + (list ? "]" : " }");
        out += kids[i].line(most > out.size() ? most - out.size() : 1);
    }
    return out + (list ? "]" : " }");
}

std::string_view GfxCapture::word(std::string_view w) {
    if (const auto it = words.find(w); it != words.end()) return it->second;
    const std::string_view k = kept.emplace_back(w);
    words.emplace(k, k);
    return k;
}

bool GfxCapture::read(size_t call, GfxValue* out, std::string* why) const {
    *out = {};
    if (call >= calls.size()) return *why = "there is no such call", false;
    if (xml) return *out = values[call], true;
    const GfxCall& c = calls[call];
    out->name = out->type = c.name;
    out->kind = GfxValue::Kind::kStruct;
    if (!api_) return *why = "blit's tables do not say what this API's calls hold", false;
    const auto it = api_->chunks.find(c.id);
    if (it == api_->chunks.end() || (!it->second.known && !(c.id == 3 && !api_->initial.empty()))) return *why = "blit's tables do not say what it holds", false;
    Reader r{data, c.at, c.at + c.len, version, tables(), 0, {}};
    bool good = r.fields(it->second.shape, out, 0);
    if (good && c.id == 3) {  // (what a resource held as the frame started: by its kind)
        const GfxValue* k = out->kid("type");
        if (!k) k = out->kid("Type");
        const auto of = api_->initial.find(k ? std::string_view(k->text) : std::string_view());
        if (of == api_->initial.end()) return *why = "blit's tables do not say what it holds", false;
        good = r.fields(of->second, out, 0);
    }
    if (!good) return *why = r.why, false;
    if (!r.padding()) return *why = "RenderDoc " + (made_by.empty() ? std::string("of another version") : made_by) + " wrote it another way than blit's tables say (" + std::to_string(r.end - r.at) + " bytes are left over)", false;
    return true;
}

bool gfx_is_rdc(std::string_view head) { return head.size() >= 32 && head.starts_with(std::string_view("RDOC\0\0\0\0", 8)); }

bool gfx_opens(std::string_view path) {
    const std::string p = str_lower(path);
    return p.ends_with(".rdc") || p.ends_with(".zip.xml") || p.ends_with(".rdc.xml");
}

bool gfx_rdc_section(std::string_view file, u32 type, std::string* out, std::string* why) {
    Rdc r;
    if (!read_file(file, &r, why)) return false;
    for (const Section& s : r.sections)
        if (s.about.type == type) return unpack_section(s, out, why, {});
    return *why = "it has no such section", false;
}

bool gfx_read_rdc(std::string_view file, GfxCapture* out, std::string* why, std::stop_token stop) {
    Rdc r;
    if (!read_file(file, &r, why)) return false;
    out->kind = "RenderDoc capture";
    out->made_by = r.made_by;
    out->thumbnail = r.thumbnail;
    out->api = "API " + std::to_string(r.driver);
    for (const Driver& d : kDrivers)
        if (d.number == r.driver) {
            out->api = d.name;
            for (const std::unique_ptr<GfxApi>& a : tables().apis)
                if (a->name == d.tables) out->api_ = a.get();
        }
    const Section* frame = nullptr;
    for (const Section& s : r.sections) {
        out->sections.push_back(s.about);
        if (s.about.type == 1) frame = &s;
        if (s.about.type == 6 && !unpack_section(s, &out->profile, why, stop)) return false;
    }
    if (!frame) return *why = "it holds no frame", false;
    out->version = frame->version;
    if (!unpack_section(*frame, &out->data, why, stop)) return false;

    PackedBytes b{out->data};
    u64 at = 0;
    while (b.has(at, 4)) {
        const u32 c = b.u32_at(at);
        if (!c) break;
        GfxCall k;
        k.id = c & 0xFFFF;
        at += 4;
        if (c & 0x10000) {  // (where it was called from: addresses in the program's memory then)
            const u64 n = b.u32_at(at);
            at += 4 + 8 * n;
        }
        if (c & 0x20000) k.thread = b.at(at, 8), at += 8;
        if (c & 0x40000) k.took_us = static_cast<double>(static_cast<i64>(b.at(at, 8))) / r.ticks_us, at += 8;
        if (c & 0x80000) k.start_us = static_cast<double>(static_cast<i64>(b.at(at, 8) - r.base)) / r.ticks_us, at += 8;
        const u32 wide = c & 0x100000 ? 8 : 4;
        k.len = b.at(at, wide);
        at += wide;
        k.at = at;
        if (!b.ok || !b.has(at, k.len)) return cut_short(why);
        at = (at + k.len + 63) & ~u64{63};
        const GfxApi* a = out->api_;
        const auto it = a ? a->chunks.find(k.id) : decltype(a->chunks.find(0)){};
        if (k.id == 3)
            k.name = "Internal::Initial Contents";
        else if (a && it != a->chunks.end())
            k.name = it->second.name;
        else
            k.name = out->word("Call " + std::to_string(k.id));
        out->calls.push_back(k);
        if (out->calls.size() % 65536 == 0 && stop.stop_requested()) return *why = "stopped", false;
    }
    if (out->calls.empty()) return *why = "it holds no calls", false;
    if (out->api_ && std::ranges::none_of(out->api_->chunks, [](const auto& c) { return c.first >= 1000 && c.second.known; })) out->api_ = nullptr;  // (their names only)
    return true;
}

bool gfx_read_file(const std::string& path, GfxCapture* out, std::string* why, std::stop_token stop) {
    std::string bytes;
    if (!fs_read_whole(path, &bytes, why, kGfxMost, stop)) return false;
    if (gfx_is_rdc(bytes)) return gfx_read_rdc(bytes, out, why, stop);
    if (const size_t from = bytes.find_first_not_of(" \t\r\n\xEF\xBB\xBF"); from == std::string::npos || bytes[from] != '<') return *why = "it is not a RenderDoc capture", false;
    std::string zip;
    if (path.ends_with(".zip.xml")) {
        std::string none;
        if (!fs_read_whole(path.substr(0, path.size() - 4), &zip, &none, kGfxMost, stop)) zip.clear();  // (its buffers are then said to be elsewhere)
    }
    return gfx_read_xml(bytes, std::move(zip), out, why, stop);
}

}  // namespace blit
