#include "matedit.hpp"

#include <zlib.h>

#include <algorithm>

#include "utf8.hpp"

namespace blit {

namespace {

enum : u32 { miINT8 = 1, miUINT8 = 2, miUINT16 = 4, miINT32 = 5, miUINT32 = 6, miMATRIX = 14, miCOMPRESSED = 15, miUTF8 = 16, miUTF16 = 17 };
enum : u8 { mxCELL = 1, mxSTRUCT = 2, mxCHAR = 4 };
constexpr int kMostDepth = 32;
constexpr size_t kMostBytes = 1u << 28;  // (a variable of code, unpacked)
constexpr size_t kHeader = 128, kSubsystem = 116;

u32 le32(std::string_view b, size_t at) {
    u32 v = 0;
    for (size_t i = 4; i-- > 0;) v = v << 8 | static_cast<u8>(b[at + i]);
    return v;
}
void add32(std::string& b, u32 v) {
    for (int i = 0; i < 4; ++i) b += static_cast<char>(v >> (8 * i) & 0xFF);
}

void put_utf8(std::string& out, u32 c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
        return;
    }
    const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    out += static_cast<char>((0xF00 >> (more + 1) & 0xFF) | c >> (6 * more));
    for (int i = more; i-- > 0;) out += static_cast<char>(0x80 | (c >> (6 * i) & 0x3F));
}

struct Tag {
    u32 type = 0;
    size_t data = 0, size = 0, next = 0;
};

bool tag_at(std::string_view b, size_t at, size_t end, Tag* t, std::string* why) {
    if (at > end || end - at < 8) return *why = "the model ends in the middle of a value", false;
    const u32 first = le32(b, at);
    if (first >> 16) {  // (small: its bytes in the tag's second half)
        if (first >> 16 > 4) return *why = "a value's tag in the model is damaged", false;
        *t = {first & 0xFFFF, at + 4, first >> 16, at + 8};
        return true;
    }
    const size_t n = le32(b, at + 4);
    if (n > end - at - 8) return *why = "the model ends in the middle of a value", false;
    *t = {first, at + 8, n, std::min(end, at + 8 + (first == miCOMPRESSED ? n : (n + 7) / 8 * 8))};
    return true;
}

// Characters as the file keeps them, as UTF-8; false if they are not text.
bool characters(std::string_view b, const Tag& t, std::string* out) {
    const std::string_view s = b.substr(t.data, t.size);
    if (t.type == miUTF8 || t.type == miUINT8 || t.type == miINT8) {
        *out = s;
        return true;
    }
    if (t.type != miUINT16 && t.type != miUTF16) return false;
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
        u32 c = static_cast<u8>(s[i]) | static_cast<u32>(static_cast<u8>(s[i + 1])) << 8;
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < s.size()) {
            const u32 low = static_cast<u8>(s[i + 2]) | static_cast<u32>(static_cast<u8>(s[i + 3])) << 8;
            if (low < 0xDC00 || low > 0xDFFF) return false;
            c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
            i += 2;
        } else if (c >= 0xD800 && c < 0xE000) {
            return false;
        }
        put_utf8(*out, c);
    }
    return true;
}

bool parse(std::string_view b, size_t at, size_t end, int depth, MatNode* n, std::string* why) {
    Tag whole;
    if (!tag_at(b, at, end, &whole, why)) return false;
    if (whole.type != miMATRIX) return *why = "the model holds a value of an unknown kind", false;
    if (depth > kMostDepth) return *why = "the model's values are nested too deep", false;
    n->at = at;
    n->end = whole.next;
    if (whole.size == 0) return true;  // ([]: no class of its own)
    const size_t stop = whole.data + whole.size;
    Tag flags, dims, name;
    if (!tag_at(b, whole.data, stop, &flags, why)) return false;
    if (flags.size < 8) return *why = "a value's flags in the model are damaged", false;
    n->cls = static_cast<u8>(b[flags.data]);
    if (n->cls != mxCELL && n->cls != mxSTRUCT && n->cls != mxCHAR && depth > 0) return true;  // (kept as it is, not read)
    if (!tag_at(b, flags.next, stop, &dims, why) || !tag_at(b, dims.next, stop, &name, why)) return false;
    n->name = b.substr(name.data, name.size);
    if (n->cls != mxCELL && n->cls != mxSTRUCT && n->cls != mxCHAR) return true;
    for (size_t i = 0; i + 4 <= dims.size; i += 4) n->dims.push_back(le32(b, dims.data + i));
    if (n->dims.size() < 2) return *why = "a value in the model has no size", false;
    size_t next = name.next;
    if (n->cls == mxCHAR) {
        Tag t;
        if (n->count() == 0) return true;
        if (!tag_at(b, next, stop, &t, why)) return false;
        if (!characters(b, t, &n->text)) return *why = "text in the model is of an unknown kind", false;
        return true;
    }
    u64 kids = n->count();
    if (n->cls == mxSTRUCT) {
        Tag len, names;
        n->names_at = next;
        if (!tag_at(b, next, stop, &len, why) || !tag_at(b, len.next, stop, &names, why)) return false;
        const size_t each = len.size >= 4 ? le32(b, len.data) : 0;
        if (each == 0 || each > 4096) return *why = "a struct's field names in the model are damaged", false;
        for (size_t i = 0; i + each <= names.size; i += each) {
            const std::string_view f = b.substr(names.data + i, each);
            n->fields.emplace_back(f.substr(0, f.find('\0')));
        }
        next = names.next;
        if (kids > whole.size) return *why = "a struct in the model has fewer values than its size says", false;
        kids *= n->fields.size();
    }
    if (kids > (stop - std::min(stop, next)) / 8) return *why = "a value in the model has fewer parts than its size says", false;
    n->kids.resize(static_cast<size_t>(kids));
    for (MatNode& k : n->kids) {
        if (!parse(b, next, stop, depth + 1, &k, why)) return false;
        next = k.end;
    }
    return true;
}

bool unpack(std::string_view in, std::string* out, std::string* why) {
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return *why = "zlib could not start", false;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = static_cast<uInt>(in.size());
    char buf[1 << 15];
    int r = Z_OK;
    while (r == Z_OK && out->size() <= kMostBytes) {
        z.next_out = reinterpret_cast<Bytef*>(buf);
        z.avail_out = sizeof buf;
        r = inflate(&z, Z_NO_FLUSH);
        out->append(buf, sizeof buf - z.avail_out);
    }
    inflateEnd(&z);
    if (r != Z_STREAM_END) return *why = out->size() > kMostBytes ? "the model is larger than can be read here" : "the model is damaged", false;
    return true;
}

// The first bytes of an unpacked variable: enough for its name.
std::string_view name_of(std::string_view b) {
    Tag whole, flags, dims, name;
    std::string why;
    if (!tag_at(b, 0, b.size(), &whole, &why) || whole.type != miMATRIX || !tag_at(b, whole.data, b.size(), &flags, &why) || flags.size < 8) return {};
    if (!tag_at(b, flags.next, b.size(), &dims, &why)) return {};
    if (static_cast<u8>(b[flags.data]) == 17) return b.substr(dims.data, dims.size);  // (an object: no size before its name)
    return tag_at(b, dims.next, b.size(), &name, &why) ? b.substr(name.data, name.size) : std::string_view{};
}

std::string element(u32 type, std::string_view data) {
    std::string out;
    if (!data.empty() && data.size() <= 4 && type != miMATRIX) {
        add32(out, type | static_cast<u32>(data.size()) << 16);
        out += data;
        out.resize(8, '\0');
        return out;
    }
    add32(out, type);
    add32(out, static_cast<u32>(data.size()));
    out += data;
    out.resize((out.size() + 7) / 8 * 8, '\0');
    return out;
}

std::string head_of(u8 cls, u32 rows, u32 cols) {
    std::string flags, dims;
    add32(flags, cls);
    add32(flags, 0);
    add32(dims, rows);
    add32(dims, cols);
    return element(miUINT32, flags) + element(miINT32, dims) + element(miINT8, "");
}

std::string row_element(std::string_view line) {
    std::string units;
    auto unit = [&](u32 u) {
        units += static_cast<char>(u & 0xFF);
        units += static_cast<char>(u >> 8 & 0xFF);
    };
    for (size_t i = 0; i < line.size();) {
        const auto c = decode_utf8(reinterpret_cast<const u8*>(line.data()) + i, line.size() - i);
        if (c.cp >= 0x10000) unit(0xD800 + ((c.cp - 0x10000) >> 10)), unit(0xDC00 + ((c.cp - 0x10000) & 0x3FF));
        else unit(c.cp);
        i += c.len;
    }
    const u32 n = static_cast<u32>(units.size() / 2);
    return element(miMATRIX, head_of(mxCHAR, n ? 1 : 0, n) + element(miUINT16, units));
}

bool within(const MatNode& n, const MatNode* x) { return x->at >= n.at && x->end <= n.end; }

// A value's bytes again, with what is put in it and in the values in it.
std::string again(const std::string& b, const MatNode& n, const std::vector<MatPut>& puts) {
    for (const MatPut& p : puts)
        if (p.node == &n && p.field.empty()) return p.element;
    if (std::ranges::none_of(puts, [&](const MatPut& p) { return within(n, p.node); })) return b.substr(n.at, n.end - n.at);
    const auto add = std::ranges::find_if(puts, [&](const MatPut& p) { return p.node == &n; });
    const size_t data = n.at + 8, first = n.kids.empty() ? n.end : n.kids.front().at;
    std::string body;
    if (add == puts.end()) {
        body = b.substr(data, first - data);
    } else {  // (its field names, with one more)
        size_t each = add->field.size() + 1;
        for (const std::string& f : n.fields) each = std::max(each, f.size() + 1);
        each = std::max<size_t>(each, 32);
        std::string names, len;
        auto name = [&](const std::string& f) { names += f, names.append(each - f.size(), '\0'); };
        for (const std::string& f : n.fields) name(f);
        name(add->field);
        add32(len, static_cast<u32>(each));
        body = b.substr(data, n.names_at - data) + element(miINT32, len) + element(miINT8, names);
    }
    for (const MatNode& k : n.kids) body += again(b, k, puts);
    if (add != puts.end()) body += add->element;
    else if (!n.kids.empty()) body += b.substr(n.kids.back().end, n.end - n.kids.back().end);
    return element(miMATRIX, body);
}

}  // namespace

u64 MatNode::count() const {
    u64 n = dims.empty() ? 0 : 1;
    for (const u32 d : dims) {
        n *= d;
        if (n > 0xFFFFFFFFull) return 0xFFFFFFFFull;
    }
    return n;
}

const MatNode* MatNode::field(std::string_view f, u64 element) const {
    const auto it = std::ranges::find(fields, f);
    if (cls != mxSTRUCT || it == fields.end() || element >= count()) return nullptr;
    return &kids[static_cast<size_t>(element) * fields.size() + static_cast<size_t>(it - fields.begin())];
}

bool MatNode::lines(std::vector<std::string>* out) const {
    out->clear();
    if (cls == mxCHAR) {
        if (count() && dims[0] != 1) return false;
        if (count()) out->push_back(text);
        return true;
    }
    if (cls == mxCELL) {
        for (const MatNode& k : kids) {
            if (k.cls != mxCHAR && !(k.cls == 0 && k.end - k.at == 8)) return false;
            if (k.count() && k.dims[0] != 1) return false;
            out->push_back(k.text);
        }
        return true;
    }
    return cls == 0;  // ([]: none)
}

bool mat_var(std::string_view file, std::string_view name, MatVar* out, std::string* why) {
    if (file.size() < kHeader || !file.starts_with("MATLAB 5.0")) return *why = "its model is not a MAT-file blit writes", false;
    if (file.substr(126, 2) != "IM") return *why = "its model is a big-endian MAT-file", false;
    for (size_t at = kHeader; at < file.size();) {
        Tag t;
        if (!tag_at(file, at, file.size(), &t, why)) return false;
        std::string unpacked;
        if (t.type == miCOMPRESSED) {
            if (!unpack(file.substr(t.data, t.size), &unpacked, why)) return false;
        } else {
            unpacked = file.substr(at, t.next - at);
        }
        if (name_of(unpacked) == name) {
            out->bytes = std::move(unpacked);
            out->at = at;
            out->end = t.next;
            out->packed = t.type == miCOMPRESSED;
            out->root = {};
            return parse(out->bytes, 0, out->bytes.size(), 0, &out->root, why);
        }
        at = t.next;
    }
    return *why = "its model has no \"" + std::string(name) + "\"", false;
}

std::string mat_lines_element(const std::vector<std::string>& lines, bool row) {
    const u32 n = static_cast<u32>(lines.size());
    std::string body = head_of(mxCELL, row ? 1 : n, row ? n : 1);
    for (const std::string& l : lines) body += row_element(l);
    return element(miMATRIX, body);
}

bool mat_put(std::string_view file, const MatVar& var, const std::vector<MatPut>& puts, std::string* out, std::string* why) {
    out->clear();
    for (const MatPut& p : puts)
        if (!p.field.empty() && (p.node->cls != mxSTRUCT || p.node->count() != 1)) return *why = "the model has no one place for " + p.field, false;
    std::string made = again(var.bytes, var.root, puts);
    if (var.packed) {
        uLongf n = compressBound(static_cast<uLong>(made.size()));
        std::string z(n, '\0');
        if (compress(reinterpret_cast<Bytef*>(z.data()), &n, reinterpret_cast<const Bytef*>(made.data()), static_cast<uLong>(made.size())) != Z_OK)
            return *why = "zlib could not pack the model", false;
        z.resize(n);
        made.clear();
        add32(made, miCOMPRESSED);
        add32(made, static_cast<u32>(z.size()));
        made += z;
    }
    // MATLAB's own part (the components' objects) is where the header says:
    // after the variable, it moves. MATLAB refuses a file that points past it.
    std::string header(file.substr(0, kHeader));
    u64 sub = 0;
    for (size_t i = 8; i-- > 0;) sub = sub << 8 | static_cast<u8>(header[kSubsystem + i]);
    if (sub != 0 && sub != 0x2020202020202020ull) {
        bool starts = false;
        for (size_t at = kHeader; at < file.size() && !starts;) {
            Tag t;
            if (!tag_at(file, at, file.size(), &t, why)) return false;
            starts = at == sub;
            at = t.next;
        }
        if (!starts) return *why = "its model's header points nowhere", false;
        if (sub > var.at) sub = sub - (var.end - var.at) + made.size();
        for (size_t i = 0; i < 8; ++i) header[kSubsystem + i] = static_cast<char>(sub >> (8 * i) & 0xFF);
    }
    *out = header + std::string(file.substr(kHeader, var.at - kHeader)) + made + std::string(file.substr(var.end));
    return true;
}

}  // namespace blit
