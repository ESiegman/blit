// A compiler's IR drawn, in a diagram tab beside it: the control flow of
// the function the cursor is in (in the IR, or in the source it is made
// of), its dominator tree, and the file's calls (irgraph.hpp makes the
// diagrams). A node chosen has its lines lit in the IR and in the source;
// as the IR is made again, or edited, the graphs of it are drawn again.
// Which IR it is, is its adapter's alone to know (ir.hpp).
#include "appirgraph.hpp"

#include <algorithm>
#include <utility>

#include "asmtab.hpp"
#include "doc.hpp"
#include "syntax.hpp"

namespace blit {

IrGraphFeature::From IrGraphFeature::here() {
    From f;
    const Doc* const d = docs_.front_doc();
    if (!d) return f;
    f.tab = d->id;
    f.at = d->ed.cursor();
    f.line = static_cast<u32>(d->ed.buf.line_of(f.at) + 1);
    if (!d->syntax.active()) return f;
    u64 start = 0;
    for (const SyntaxScope& s : d->syntax.structure().scopes) {  // (the innermost function's, or a method's)
        if ((s.kind != 6 && s.kind != 9 && s.kind != 12) || f.at < s.start || f.at >= s.end || (f.first && s.start < start)) continue;
        start = s.start;
        f.first = static_cast<u32>(d->ed.buf.line_of(s.start) + 1);
        f.last = static_cast<u32>(d->ed.buf.line_of(s.end ? s.end - 1 : 0) + 1);
        f.name = s.name;
    }
    return f;
}

void IrGraphFeature::open(IrGraphKind kind, u64 ir, From from) {
    if (!ir) return;
    std::erase_if(asked_, [&](const Asked& a) { return a.ir == ir && a.kind == kind; });
    asked_.push_back({kind, ir, std::move(from)});
    status_.redraw();
}

// What was read of an IR's text as it is now (null: not yet, or, `failed`,
// there is none).
std::shared_ptr<const IrText> IrGraphFeature::read(Doc& ir, bool* failed) {
    *failed = false;
    if (ir.loading || (ir.asmv && ir.asmv->asking)) return nullptr;
    if ((ir.asmv && ir.asmv->line.empty()) || !ir_adapter(ir.syntax.language())) return *failed = true, nullptr;
    return std::static_pointer_cast<const IrText>(ir.syntax.facts(ir.ed.buf));
}

IrGraphPlace IrGraphFeature::place(const Doc& ir) {
    IrGraphPlace p;
    p.tab = ir.id;
    const IrAdapter* const a = ir_adapter(ir.syntax.language());
    p.ir = a ? a->name : "IR";
    if (!ir.asmv) return p.file = ir.ed.path, p;
    p.source = ir.asmv->path;
    p.line = ir.asmv->line;
    if (const Doc* const src = docs_.find_doc(ir.asmv->source)) p.source_tab = src->id, p.source_text = src->ed.buf.text(0, src->ed.buf.size());
    return p;
}

void IrGraphFeature::show(IrGraphKind kind, u64 id, u32 function, u64 at) {
    Doc* const ir = docs_.find_doc(id);
    bool failed = false;
    const auto t = ir ? read(*ir, &failed) : nullptr;
    if (!t || (kind != IrGraphKind::kCalls && function >= t->functions.size())) return status_.notify("The IR has changed: ask again");
    DiagramPage page = ir_graph_page(kind, *t, ir->ed.buf.text(0, ir->ed.buf.size()), function, at, place(*ir));
    const u64 rev = ir->ed.revision();
    // Beside the IR: where another of its graphs is, else in a split of its
    // own, else (no room for one) in the IR's.
    Pane* into = nullptr;
    for (const Shown& s : shown_)
        if (!into && s.ir == id) into = layout_.tab_split(s.tab);
    if (Pane* const beside = layout_.tab_split(id); !into && beside) {
        layout_.tab_shown_there(id);
        into = layout_.split_beside(beside);
        if (!into) into = beside;
    }
    if (into) input_.keys_back(into);
    const u64 tab = panels_.open_diagram(std::move(page));
    std::erase_if(shown_, [&](const Shown& s) { return s.tab == tab; });
    shown_.push_back({kind, tab, id, rev, function < t->functions.size() ? t->functions[function].name : std::string()});
    status_.redraw();
}

void IrGraphFeature::draw(const Asked& a, Doc& ir, const IrText& t) {
    const u32 count = static_cast<u32>(t.functions.size());
    if (a.kind != IrGraphKind::kCalls && !count) return status_.notify("No function has its code in this IR");
    std::vector<u32> of;
    u64 at = ~u64{0};
    const bool own = a.from.tab == ir.id;
    if (own) {
        at = a.from.at;
        if (const IrFunction* const f = t.function_at(at)) of = {static_cast<u32>(f - t.functions.data())};
    } else if (ir.asmv) {
        const std::vector<u32>& line = ir.asmv->line;
        // The IR's first line of the source's line the cursor is on, in a function.
        auto of_line = [&](u32 function) {
            for (u32 row = 0; row < line.size() && row < ir.ed.buf.line_count(); ++row)
                if (line[row] == a.from.line)
                    if (const u64 start = ir.ed.buf.line_start(row); const IrFunction* const f = t.function_at(start))
                        if (function == ~0u || f == &t.functions[function]) return start;
            return ~u64{0};
        };
        if (a.from.first) {
            of = ir_functions_of(t, ir.ed.buf.text(0, ir.ed.buf.size()), line, a.from.first, a.from.last, a.from.name);
            if (of.empty() && a.kind != IrGraphKind::kCalls)
                return status_.notify((a.from.name.empty() ? "This function" : a.from.name) + " has no code of its own in this IR: inlined where it is called, or not used");
        } else if (const u64 start = of_line(~0u); start != ~u64{0}) {
            of = {static_cast<u32>(t.function_at(start) - t.functions.data())};
        }
        if (of.size() == 1) at = of_line(of[0]);
    }
    if (a.kind == IrGraphKind::kCalls) return show(a.kind, ir.id, of.empty() ? ~0u : of[0], ~u64{0});
    if (of.size() == 1) return show(a.kind, ir.id, of[0], at);
    // Several (a template's, clones), or the cursor is in none: which.
    if (of.empty())
        for (u32 f = 0; f < count; ++f) of.push_back(f);
    if (of.size() == 1) return show(a.kind, ir.id, of[0], ~u64{0});
    std::vector<std::string> items;
    for (const u32 f : of) items.push_back(ir_function_full(t.functions[f]));
    status_.choose(a.kind == IrGraphKind::kFlow ? "The control flow of" : "The dominator tree of", std::move(items), [this, a, of, id = ir.id](int i) {
        if (i >= 0 && static_cast<size_t>(i) < of.size()) show(a.kind, id, of[static_cast<size_t>(i)], ~u64{0});
    });
}

void IrGraphFeature::sync() {
    for (size_t k = 0; k < asked_.size();) {
        Doc* const ir = docs_.find_doc(asked_[k].ir);
        bool failed = !ir;
        const auto t = ir ? read(*ir, &failed) : nullptr;
        if (!t && !failed) {
            ++k;
            continue;
        }
        const Asked a = std::move(asked_[k]);
        asked_.erase(asked_.begin() + static_cast<std::ptrdiff_t>(k));
        if (t) draw(a, *ir, *t);
        else if (ir) status_.notify("There is no IR to draw: its tab says why");
    }
    std::erase_if(shown_, [&](const Shown& s) { return !panels_.tab_open(s.tab); });
    for (Shown& s : shown_) {
        Doc* const ir = docs_.find_doc(s.ir);
        if (!ir || ir->ed.revision() == s.rev) continue;
        bool failed = false;
        const auto t = read(*ir, &failed);
        if (!t) continue;
        s.rev = ir->ed.revision();
        // (Another IR has other names for it: the source's then.)
        IrFunction was;
        was.name = s.function;
        u32 f = ~0u;
        for (u32 k = 0; k < t->functions.size() && f == ~0u; ++k)
            if (t->functions[k].name == s.function) f = k;
        for (u32 k = 0; k < t->functions.size() && f == ~0u && !s.function.empty(); ++k)
            if (ir_function_name(t->functions[k]) == ir_function_name(was)) f = k;
        if (f == ~0u && s.kind != IrGraphKind::kCalls) {
            DiagramPage none;
            none.title = (s.kind == IrGraphKind::kFlow ? "Control flow: " : "Dominator tree: ") + ir_function_name(was);
            none.heading = ir_function_full(was);
            none.diagrams.push_back({"", "", "It has no code of its own in the IR any more.", {}});
            panels_.diagram_again(s.tab, std::move(none));
            continue;
        }
        if (f != ~0u) s.function = t->functions[f].name;
        panels_.diagram_again(s.tab, ir_graph_page(s.kind, *t, ir->ed.buf.text(0, ir->ed.buf.size()), f, ~u64{0}, place(*ir)));
    }
}

}  // namespace blit
