// A capture as RenderDoc itself writes it out (`renderdoccmd convert -c
// zip.xml`, or `-c xml`), read into the same model as an .rdc
// (gfxcapture.hpp): every API and every version of RenderDoc's, as whoever
// exported it had. Its buffers are in the .zip beside it, each a file by
// its number.
#include <charconv>
#include <cstdio>
#include <memory>
#include <utility>

#include "archive.hpp"
#include "gfxcapture.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

constexpr u32 kDepthMost = 200;

template <class T>
T number(std::string_view s) {
    T v{};
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

struct Buffers {
    Archive zip;
    std::unordered_map<std::string_view, const ArchiveEntry*> by_name;
};

struct Maker {
    GfxCapture* out;
    Buffers* zip;
    u64 taken = 0;

    std::string_view buffer(std::string_view n) {
        char name[24];
        std::snprintf(name, sizeof name, "%06llu", static_cast<unsigned long long>(number<u64>(n)));
        const auto it = zip->by_name.find(name);
        if (it == zip->by_name.end() || taken + it->second->size > kGfxMost) return {};
        std::string& b = out->kept.emplace_back();
        std::string why;
        if (!archive_take(zip->zip, *it->second, &b, &why)) b.clear();
        taken += b.size();
        return b;
    }

    void value(const XmlNode& x, GfxValue* v, u32 depth) {
        using K = GfxValue::Kind;
        v->name = out->word(x.attr("name"));
        v->type = out->word(x.attr("typename"));
        const std::string_view tag = x.name;
        if (tag == "struct" || tag == "array" || tag == "chunk") {
            v->kind = tag == "array" ? K::kArray : K::kStruct;
            if (depth >= kDepthMost) return;
            v->kids.resize(x.kids.size());
            for (size_t i = 0; i < x.kids.size(); ++i) value(*x.kids[i], &v->kids[i], depth + 1);
        } else if (tag == "string") {
            v->kind = K::kText;
            v->text = x.text;
        } else if (tag == "enum") {
            v->kind = K::kEnum;
            v->u = x.text.starts_with('-') ? static_cast<u64>(number<i64>(x.text)) : number<u64>(x.text);
            v->text = x.attr("string");
            if (x.text == "0" && v->text.ends_with("(0)")) v->text = {};  // (no name: "VkImageCreateFlagBits(0)")
        } else if (tag == "uint" || tag == "char") {
            v->kind = K::kUint;
            v->u = tag == "char" && !x.text.empty() ? static_cast<u8>(x.text[0]) : number<u64>(x.text);
        } else if (tag == "int") {
            v->kind = K::kInt;
            v->u = static_cast<u64>(number<i64>(x.text));
        } else if (tag == "float") {
            v->kind = K::kFloat;
            v->f = number<double>(x.text);
        } else if (tag == "bool") {
            v->kind = K::kBool;
            v->u = x.text == "true";
        } else if (tag == "ResourceId") {
            v->kind = K::kResource;
            v->u = number<u64>(x.text);
        } else if (tag == "buffer") {
            v->kind = K::kBytes;
            v->bytes = buffer(x.text);
        }
    }
};

}  // namespace

bool gfx_read_xml(std::string_view text, std::string buffers, GfxCapture* out, std::string* why, std::stop_token stop) {
    const std::unique_ptr<XmlNode> doc = xml_parse(text);
    const XmlNode* rdc = doc ? doc->kid("rdc") : nullptr;
    const XmlNode* chunks = rdc ? rdc->kid("chunks") : nullptr;
    if (!chunks) return *why = "it is not a capture RenderDoc wrote as XML", false;
    Buffers zip;
    if (!buffers.empty()) {
        if (!archive_read(std::move(buffers), "buffers.zip", &zip.zip, why)) return false;
        for (const ArchiveEntry& e : zip.zip.entries) zip.by_name.emplace(e.path, &e);
    }
    out->kind = "RenderDoc capture, as XML";
    out->xml = true;
    out->version = number<u64>(chunks->attr("version"));
    if (const XmlNode* h = rdc->kid("header")) {
        out->api = h->get("driver");
        if (const XmlNode* t = h->kid("thumbnail"))
            if (const auto it = zip.by_name.find(t->text); it != zip.by_name.end()) {
                std::string none;
                if (!archive_take(zip.zip, *it->second, &out->thumbnail, &none)) out->thumbnail.clear();
            }
    }
    if (out->api.empty()) out->api = "Unknown API";
    Maker m{out, &zip};
    out->calls.reserve(chunks->kids.size());
    out->values.reserve(chunks->kids.size());
    for (const std::unique_ptr<XmlNode>& x : chunks->kids) {
        if (x->name != "chunk") continue;
        if (stop.stop_requested()) return *why = "stopped", false;
        GfxCall c;
        c.id = number<u32>(x->attr("id"));
        c.name = out->word(x->attr("name"));
        c.len = number<u64>(x->attr("length"));
        c.thread = number<u64>(x->attr("threadID"));
        c.start_us = number<double>(x->attr("timestamp"));
        if (const std::string took = x->attr("duration"); !took.empty()) c.took_us = number<double>(took);
        out->calls.push_back(c);
        GfxValue& v = out->values.emplace_back();
        m.value(*x, &v, 0);
        v.name = v.type = c.name;
    }
    return !out->calls.empty() || (*why = "it holds no calls", false);
}

}  // namespace blit
