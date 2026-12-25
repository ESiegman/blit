// Code variants in a Python or MATLAB script (variants.hpp): the lines
// chosen wrapped in two, one switched for another in place; what a run, a
// notebook cell or a kept benchmark ran notes the variants then active.
#include "appvariant.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "variants.hpp"

namespace blit {

// "Wrap the lines in variants": the lines chosen (or the cursor's) made the
// first of two variants, the second a commented copy to change.
void VariantFeature::wrap_lines() {
    Doc& d = *docs_.front_doc();
    const std::string c = variant_comment(d.ed.path.empty() ? std::string(docs_.doc_language(d) == "matlab" ? "x.m" : "x.py") : d.ed.path);
    if (c.empty() || d.read_only || d.term) return status_.notify("Variants: in a Python or MATLAB script");
    if (docs_.vendor_refuse(d)) return;
    Editor& ed = d.ed;
    u64 a = ed.buf.line_of(std::min(ed.cursor(), ed.anchor())), b = ed.buf.line_of(std::max(ed.cursor(), ed.anchor()));
    if (ed.has_selection() && b > a && ed.buf.line_start(b) == std::max(ed.cursor(), ed.anchor())) --b;  // (a selection that ends at a line's start: not that line)
    const u64 from = ed.buf.line_start(a), to = b + 1 < ed.buf.line_count() ? ed.buf.line_start(b + 1) : ed.buf.size();
    std::string lines = ed.buf.text(from, to - from);
    if (!lines.empty() && lines.back() == '\n') lines.pop_back();
    const std::string wrapped = variant_wrap(lines, c, "a", "b");
    ed.replace(from, to, to == ed.buf.size() && (lines.empty() || ed.buf.text(to - 1, 1) != "\n") ? wrapped.substr(0, wrapped.size() - 1) : wrapped);
    status_.redraw();
    status_.notify("Two variants, a (active) and b: change b, then \"Switch the variant\xE2\x80\xA6\" (rename them on their @variant lines)");
}

// "Switch the variant…": the block at the cursor's variants, the active one
// marked; the one chosen made active, the others commented out.
void VariantFeature::switch_pick() {
    Doc& d = *docs_.front_doc();
    const std::string c = variant_comment(d.ed.path.empty() ? std::string("x.py") : d.ed.path);
    if (c.empty()) return status_.notify("Variants: in a Python or MATLAB script");
    if (docs_.vendor_refuse(d)) return;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    const std::vector<VariantBlock> blocks = variant_blocks(text, c);
    const auto it = std::ranges::find_if(blocks, [&](const VariantBlock& b) { return line >= b.first && line <= b.end; });
    if (it == blocks.end()) return status_.notify("Put the cursor in a block of variants (" + c + " @variant NAME \xE2\x80\xA6 " + c + " @end)");
    std::vector<std::string> items;
    for (const VariantBlock::Variant& v : it->variants) items.push_back(v.name + (v.active ? "  (active)" : ""));
    status_.choose("Which variant?", std::move(items), [this, id = d.id, block = *it, c](int k) {
        if (k < 0 || static_cast<size_t>(k) >= block.variants.size()) return;
        Doc* x = docs_.find_doc(id);
        if (!x) return;
        const std::string now = x->ed.buf.text(0, x->ed.buf.size());
        std::string lines;
        if (!variant_switch(now, c, block, block.variants[static_cast<size_t>(k)].name, &lines)) return;
        const u64 from = x->ed.buf.line_start(block.first);
        const u64 to = block.end + 1 < x->ed.buf.line_count() ? x->ed.buf.line_start(block.end + 1) : x->ed.buf.size();
        if (to == x->ed.buf.size() && x->ed.buf.text(to - 1, 1) != "\n") lines.pop_back();
        x->ed.replace(from, to, lines);
        status_.redraw();
        status_.notify("Variant " + block.variants[static_cast<size_t>(k)].name + " active");
    });
}

// The variants active in a file's text as it is now (open, else on disk): "fast, slow".
std::string VariantFeature::variants_active(const std::string& path) {
    const std::string c = variant_comment(path);
    if (c.empty()) return {};
    std::string text;
    const Doc* open = nullptr;
    for (Doc* d : docs_.open_docs())
        if (!d->ed.path.empty() && full_path(d->ed.path) == path) open = d;
    if (open) text = open->ed.buf.text(0, open->ed.buf.size());
    else if (!fs_read(path, &text, 16u << 20)) return {};
    std::string out;
    for (const std::string& v : active_variants(text, c)) out += (out.empty() ? "" : ", ") + v;
    return out;
}

}  // namespace blit
