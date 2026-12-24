// Flattened device trees (nest.hpp): a board's own (.dtb), opened as its
// source, and U-Boot's FIT images (.itb), which are one with a kernel, a
// ramdisk and device trees as its /images, each opened as a file.
#include <algorithm>

#include "nest.hpp"
#include "strutil.hpp"
#include "unpack.hpp"

namespace blit {

namespace {

using namespace std::string_view_literals;

struct Property {
    std::string_view name, value;
};
struct Node {
    std::string_view name;
    int depth = 0;
    std::vector<Property> props;
    std::string_view text(std::string_view p) const {
        for (const Property& q : props)
            if (q.name == p) return q.value.substr(0, q.value.find('\0'));
        return {};
    }
    const Property* prop(std::string_view p) const {
        const auto it = std::ranges::find(props, p, &Property::name);
        return it == props.end() ? nullptr : &*it;
    }
};

// The nodes, each before those in it.
bool nodes_of(std::string_view b, std::vector<Node>* out) {
    PackedBytes r{b, false};
    const u64 structs = r.u32_at(8), strings = r.u32_at(12);
    if (!r.ok || strings > b.size()) return false;
    const std::string_view names = b.substr(static_cast<size_t>(strings));
    std::vector<size_t> open;
    for (u64 p = structs; out->size() < kNestFiles;) {
        const u32 token = r.u32_at(p);
        p += 4;
        if (!r.ok) return false;
        if (token == 1) {
            const std::string_view name = b.substr(static_cast<size_t>(std::min<u64>(p, b.size())));
            const size_t n = name.find('\0');
            if (n == std::string_view::npos || open.size() > 64) return false;
            out->push_back({name.substr(0, n), static_cast<int>(open.size()), {}});
            open.push_back(out->size() - 1);
            p += (n + 4) / 4 * 4;
        } else if (token == 2) {
            if (open.empty()) return false;
            open.pop_back();
        } else if (token == 3) {
            const u32 len = r.u32_at(p), at = r.u32_at(p + 4);
            if (!r.ok || open.empty() || at >= names.size() || !r.has(p + 8, len)) return false;
            const std::string_view name = names.substr(at);
            (*out)[open.back()].props.push_back({name.substr(0, name.find('\0')), r.cut(p + 8, len)});
            p += 8 + (u64{len} + 3) / 4 * 4;
        } else if (token == 9) {
            return open.empty() && !out->empty();
        } else if (token != 4) {
            return false;
        }
    }
    return false;
}

struct Image {
    const Node* node = nullptr;
    u64 at = 0, size = 0;
};
// A FIT's images: their bytes in the tree, or after it.
std::vector<Image> images_of(std::string_view b, const std::vector<Node>& nodes) {
    std::vector<Image> out;
    PackedBytes r{b, false};
    const u64 whole = (u64{r.u32_at(4)} + 3) / 4 * 4;
    bool in = false;
    const auto cell = [](const Property* p) { return p && p->value.size() == 4 ? PackedBytes{p->value, false}.at(0, 4) : ~0ull; };
    for (const Node& n : nodes) {
        if (n.depth == 1) in = n.name == "images";
        if (!in || n.depth != 2) continue;
        Image i{&n};
        if (const Property* d = n.prop("data")) i.at = static_cast<u64>(d->value.data() - b.data()), i.size = d->value.size();
        else {
            i.size = cell(n.prop("data-size"));
            if (const u64 at = cell(n.prop("data-position")); at != ~0ull) i.at = at;
            else i.at = cell(n.prop("data-offset")) + whole;
            if (i.size == ~0ull || !r.has(i.at, i.size)) continue;
        }
        out.push_back(i);
    }
    return out;
}

// A property as a .dts writes it: strings, else cells, else bytes.
std::string written(std::string_view v) {
    if (v.empty()) return {};
    bool text = v.back() == '\0' && v[0] != '\0';
    for (size_t i = 0; i < v.size() && text; ++i) text = v[i] == '\0' ? i + 1 == v.size() || v[i + 1] != '\0' : static_cast<u8>(v[i]) >= ' ' && static_cast<u8>(v[i]) < 0x7F;
    std::string out = " = ";
    if (text) {
        v.remove_suffix(1);
        bool first = true;
        for (const std::string_view s : str_split(v, '\0')) {
            out += first ? "\"" : ", \"";
            for (const char c : s) out += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
            out += '"', first = false;
        }
        return out;
    }
    PackedBytes r{v, false};
    if (v.size() % 4 == 0) {
        out += "<";
        for (u64 i = 0; i < v.size(); i += 4) out += (i ? " " : "") + hex_u64(r.at(i, 4));
        return out + ">";
    }
    out += "[";
    for (u64 i = 0; i < v.size(); ++i) out += (i ? " " : "") + hex_u64(r.at(i, 1), 2).substr(2);
    return out + "]";
}

std::string source_of(const std::vector<Node>& nodes) {
    std::string out = "/dts-v1/;\n\n";
    std::vector<int> open;
    const auto tabs = [](int n) { return std::string(static_cast<size_t>(n), '\t'); };
    for (const Node& n : nodes) {
        while (!open.empty() && open.back() >= n.depth) out += tabs(open.back()) + "};\n", open.pop_back();
        out += (n.depth ? "\n" : "") + tabs(n.depth) + (n.depth ? std::string(n.name) : "/") + " {\n";
        for (const Property& p : n.props) out += tabs(n.depth + 1) + std::string(p.name) + written(p.value) + ";\n";
        open.push_back(n.depth);
    }
    while (!open.empty()) out += tabs(open.back()) + "};\n", open.pop_back();
    return out;
}

bool here(std::string_view all, u64 at, NestFound* f) {
    PackedBytes r{all.substr(static_cast<size_t>(at)), false};
    const u64 size = r.u32_at(4);
    const u32 version = r.u32_at(20), oldest = r.u32_at(24);
    if (!r.ok || size < 56 || size > r.b.size() || version < 16 || version > 32 || oldest > version || r.u32_at(8) >= size || r.u32_at(12) >= size) return false;
    std::vector<Node> nodes;
    if (!nodes_of(r.cut(0, size), &nodes)) return false;
    const std::vector<Image> images = images_of(r.b, nodes);
    f->size = size;
    if (images.empty()) {
        const std::string model = nest_plain(nodes[0].text("model"), 80), fits = nest_plain(nodes[0].text("compatible"), 80);
        f->what = model.empty() ? fits.empty() ? std::to_string(nodes.size()) + " nodes" : fits : model;
        return true;
    }
    for (const Image& i : images) f->size = std::max(f->size, i.at + i.size);
    f->what = "FIT, " + std::to_string(images.size()) + (images.size() == 1 ? " image" : " images");
    const std::string about = nest_plain(nodes[0].text("description"), 80);
    if (!about.empty()) f->what += ", \"" + about + "\"";
    return true;
}

bool open(std::string_view b, std::shared_ptr<const void> held, const std::string& name, Archive* out, std::string* why) {
    std::vector<Node> nodes;
    PackedBytes r{b, false};
    const u64 size = r.u32_at(4);
    if (!r.has(0, size) || !nodes_of(b.substr(0, static_cast<size_t>(size)), &nodes)) return *why = "damaged", false;
    const std::vector<Image> images = images_of(b, nodes);
    for (const Image& i : images) {
        ArchiveEntry e;
        const std::string_view bytes = b.substr(static_cast<size_t>(i.at), static_cast<size_t>(i.size));
        const Packing* const p = packing_of(bytes);
        const std::string type = std::string(i.node->text("type"));
        e.path = nest_plain(i.node->name, 200);
        if (!nest_name_ok(e.path)) e.path = "image" + std::to_string(out->entries.size() + 1);
        e.path += type == "flat_dt" ? ".dtb" : p ? p->ending : ".bin";
        e.at = i.at, e.size = e.packed = i.size;
        out->entries.push_back(std::move(e));
    }
    // (And the tree itself as its source; a FIT's without its images.)
    std::vector<Node> said = nodes;
    if (!images.empty())
        for (Node& n : said) std::erase_if(n.props, [](const Property& p) { return p.name == "data" && p.value.size() > 256; });
    out->bytes = source_of(said);
    ArchiveEntry e;
    const std::string base(path_base(name));
    e.path = (images.empty() && base.ends_with(".dtb") && base.size() > 4 ? base.substr(0, base.size() - 4) : "tree") + ".dts";
    e.at = ~0ull, e.size = e.packed = out->bytes.size();
    out->entries.push_back(std::move(e));
    out->take = [slices = nest_slices(b, std::move(held)), text = out->bytes](const ArchiveEntry& a, std::string* bytes, std::string* no) {
        if (a.at == ~0ull) return *bytes = text, true;
        return slices(a, bytes, no);
    };
    return true;
}

}  // namespace

std::vector<NestFitHash> nest_fit_hashes(std::string_view b) {
    std::vector<NestFitHash> out;
    std::vector<Node> nodes;
    if (!b.starts_with("\xD0\x0D\xFE\xED") || !nodes_of(b, &nodes)) return out;
    for (const Image& i : images_of(b, nodes))
        for (const Node* n = i.node + 1; n != nodes.data() + nodes.size() && n->depth > i.node->depth; ++n) {
            const Property* const v = n->prop("value");
            if (!v || !(n->name.starts_with("hash") || n->name.starts_with("checksum"))) continue;
            out.push_back({nest_plain(i.node->name), nest_plain(n->text("algo")), static_cast<u64>(v->value.data() - b.data()), v->value.size(), i.at, i.size});
        }
    return out;
}

const NestKind kNestDeviceTree = {"device tree", NestKind::kImage, ".dtb", {"\xD0\x0D\xFE\xED"sv}, 0, here, open, ""};

}  // namespace blit
