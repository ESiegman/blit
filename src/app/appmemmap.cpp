// The memory-map designer's commands and its picture's keys: what is typed
// is a line of the map (memmap.hpp), put into its text as one edit, and the
// picture follows. Files are written as one change ("Undo the last change
// to files" takes them back), over one blit did not write only when told to.
#include "appmemmap.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "buildscan.hpp"
#include "diagramlang.hpp"
#include "diagrampage.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "memmap.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string text_of(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }

// "a/board" of "a/board.memmap".
std::string stem_of(const std::string& path) {
    const size_t dot = path.rfind('.'), slash = path.rfind('/');
    return dot == std::string::npos || (slash != std::string::npos && dot <= slash + 1) ? path : path.substr(0, dot);
}

std::string beside(const std::string& path, const std::string& name) { return name.starts_with('/') ? name : std::string(path_dir(path)) + "/" + name; }

// The steps that make a file's text this one (none: it is so already).
void write_steps(const std::string& path, const std::string& text, FileTx* tx) {
    if (fs_kind(path) == 1) {
        std::string was;
        if (fs_read(path, &was, 16u << 20) && was == text) return;
        tx->steps.push_back({FileStep::kText, path, {}, was, text});
        return;
    }
    std::vector<std::string> dirs;  // (the folders it needs, the outermost last)
    for (std::string dir(path_dir(path)); !dir.empty() && fs_kind(dir) == 0; dir = path_dir(dir)) dirs.push_back(dir);
    for (auto it = dirs.rbegin(); it != dirs.rend(); ++it)
        if (std::ranges::none_of(tx->steps, [&](const FileStep& s) { return s.kind == FileStep::kMakeDir && s.path == *it; })) tx->steps.push_back({FileStep::kMakeDir, *it, {}, {}, {}});
    tx->steps.push_back({FileStep::kMake, path, {}, {}, text});
}

}  // namespace

Doc* MemmapFeature::map_here(int* item, bool say) {
    *item = -1;
    Doc* d = docs_.front_doc();
    std::string node;
    const bool picture = d && d->diagram;
    if (picture) d = docs_.find_doc(panels_.diagram_follows(&node));
    if (!d || !d->ed.path.ends_with(".memmap")) {
        if (say) status_.notify("Open a memory map (.memmap) first, or make one: New memory map\xE2\x80\xA6", 1);
        return nullptr;
    }
    const MemMap m = memmap_parse(text_of(*d));
    if (picture) return *item = memmap_node_item(m, node), d;
    const u64 line = d->ed.buf.line_of(d->ed.cursor()) + 1;
    for (size_t k = 0; k < m.items.size(); ++k)
        if (line >= m.items[k].line && line <= m.items[k].last) *item = static_cast<int>(k);
    return d;
}

void MemmapFeature::edit(u64 doc, u64 at, u64 to, const std::string& with) {
    Doc* const d = docs_.find_doc(doc);
    if (!d) return;
    if (d->read_only) return status_.notify("The memory map is read-only here", 1);
    d->ed.replace(at, to, with);
    d->ed.move_to(std::min(at, d->ed.buf.size()), false);
    if (d == docs_.front_doc()) {
        if (workspace_.config().modal) docs_.vim_attach();
        docs_.cursor_shown();
    }
    status_.redraw();
}

bool MemmapFeature::make_file(const std::string& path, const std::string& text) {
    FileTx tx{"the new memory map", 0, {}};
    write_steps(path, text, &tx);
    std::vector<std::string> failed;
    if (!tx.empty() && !session_.files_do(tx, &failed)) return status_.notify("Not written: " + session_.files_said(failed), 2), false;
    if (!tx.empty()) session_.files_undo_keep(FilesUndo{std::move(tx), {}, {}});
    panels_.panel_refresh();
    if (!docs_.open_file(path, true)) return false;
    panels_.diagram_beside();
    return true;
}

void MemmapFeature::make() {
    std::vector<std::string> names;
    for (const MemTarget& t : memmap_targets()) names.emplace_back(t.label);
    status_.choose("A memory map for", std::move(names), [this](int k) {
        if (k < 0 || static_cast<size_t>(k) >= memmap_targets().size()) return;
        const std::string root = workspace_.work_root();
        status_.ask("New memory map", (root.empty() ? "" : root + "/") + "board.memmap", [this, k](const std::string& typed) -> std::string {
            if (typed.empty()) return {};
            const std::string path = typed.ends_with(".memmap") ? typed : typed + ".memmap";
            if (fs_kind(path) != 0) return path + " is there already";
            (void)make_file(path, memmap_starter(memmap_targets()[static_cast<size_t>(k)], std::string(path_base(stem_of(path)))));
            return {};
        });
    });
}

void MemmapFeature::draw() {
    const Doc* const d = docs_.front_doc();
    if (d && (d->diagram || memmap_file(d->ed.path))) return panels_.diagram_beside();
    status_.notify("Open a memory map (.memmap) or a linker script (.ld) first", 1);
}

void MemmapFeature::read_text(const std::string& from, const std::string& text) {
    std::vector<std::string> left;
    const MemMap m = memmap_from_ld(text, &left);
    if (std::ranges::none_of(m.items, [](const MemItem& it) { return it.kind == MemItem::kRegion; }))
        return status_.notify(std::string(path_base(from)) + " has no MEMORY regions to draw", 1);
    status_.ask("Read " + std::string(path_base(from)) + " into", stem_of(from) + ".memmap", [this, m, left](const std::string& typed) {
        if (typed.empty()) return;
        const std::string path = typed.ends_with(".memmap") ? typed : typed + ".memmap";
        if (fs_kind(path) != 0 && !status_.confirm(std::string(path_base(path)) + " is there already.", "Write over it")) return;
        if (!make_file(path, memmap_text(m))) return;
        if (left.empty()) return;
        std::string all;
        for (const std::string& l : left) all += l + "\n";
        status_.notify("Left out of the map: " + left[0] + (left.size() > 1 ? " (and " + std::to_string(left.size() - 1) + " more)" : ""), 1, all);
    });
}

void MemmapFeature::read_script() {
    const Doc* const d = docs_.front_doc();
    if (d && !d->diagram && memmap_script(d->ed.path)) return read_text(d->ed.path, text_of(*d));
    status_.ask_file("Read which linker script?", workspace_.work_root(), [this](const std::string& path) -> std::string {
        std::string text;
        if (!fs_read(path, &text, 16u << 20)) return "Could not read " + path;
        read_text(path, text);
        return {};
    });
}

void MemmapFeature::write() {
    int item = -1;
    Doc* const d = map_here(&item);
    if (!d) return;
    const std::string path = d->ed.path, name(path_base(path));
    const MemMap m = memmap_parse(text_of(*d));
    // (What is wrong with it, in the Problems tab: none, and last time's are gone.)
    std::vector<BuildProblem> found;
    const MemPlan plan = memmap_plan(m);
    for (const MemProblem& p : plan.problems) {
        BuildProblem b;
        b.path = path, b.line = p.line, b.severity = p.severity, b.message = p.text;
        found.push_back(std::move(b));
    }
    panels_.own_problems("Memory map: " + name, "memory map", std::move(found));
    for (const MemProblem& p : plan.problems)
        if (p.severity == 1) return status_.notify("Not written: line " + std::to_string(p.line) + ": " + p.text, 2);
    if (std::ranges::none_of(m.items, [](const MemItem& it) { return it.kind == MemItem::kRegion; })) return status_.notify("Not written: the map has no regions", 1);
    const std::string stem(path_base(stem_of(path)));
    const std::string ld = beside(path, m.linker.empty() ? stem + ".ld" : m.linker), header = beside(path, m.header.empty() ? stem + ".h" : m.header);
    FileTx tx{"the memory map's files", 0, {}};
    for (const auto& [to, text] : {std::pair{ld, memmap_ld(m, name)}, std::pair{header, memmap_header(m, name, std::string(path_base(header)))}}) {
        const std::string leaf(path_base(to));
        for (const Doc* o : docs_.open_docs())
            if (o->ed.path == to && o->ed.modified()) return status_.notify("Not written: " + leaf + " has changes not saved", 1);
        std::string was;
        if (fs_kind(to) == 1 && !(fs_read(to, &was, 16u << 20) && memmap_generated(was)) && was != text &&
            !status_.confirm(leaf + " was not written from a memory map.", "Write over it", "Cancel", false))
            return;
        write_steps(to, text, &tx);
    }
    const std::string both = std::string(path_base(ld)) + " and " + std::string(path_base(header));
    if (tx.empty()) return status_.notify(both + " are as the map says already");
    std::vector<std::string> failed;
    if (!session_.files_do(tx, &failed)) return status_.notify("Not written: " + session_.files_said(failed), 2);
    session_.files_undo_keep(FilesUndo{std::move(tx), {}, {}});
    panels_.panel_refresh();
    status_.notify("Wrote " + both + (plan.problems.empty() ? "" : ": line " + std::to_string(plan.problems[0].line) + ": " + plan.problems[0].text), plan.problems.empty() ? 0 : 1);
}

void MemmapFeature::add(bool region) {
    int item = -1;
    Doc* const d = map_here(&item);
    if (!d) return;
    const std::string text = text_of(*d);
    const MemMap m = memmap_parse(text);
    std::string line = memmap_new_region(m);
    if (!region) {
        // (In the region chosen, or the chosen section's, else the last.)
        std::string in;
        for (const MemItem& it : m.items)
            if (it.kind == MemItem::kRegion) in = it.name;
        if (in.empty()) return status_.notify("Add a region first: a section goes in one", 1);
        if (item >= 0) {
            const MemItem& at = m.items[static_cast<size_t>(item)];
            in = at.kind == MemItem::kRegion ? at.name : at.kind == MemItem::kSection ? at.region : in;
        }
        line = "section .name in " + in + " size 4K";
    }
    status_.ask(region ? "Add a region" : "Add a section", line, [this, id = d->id, item](const std::string& typed) -> std::string {
        Doc* const now = docs_.find_doc(id);
        if (!now || typed.empty()) return {};
        const std::string was = text_of(*now);
        TextChange c;
        std::string why;
        if (!memmap_add(was, memmap_parse(was), item, typed, &c, &why)) return "Not added: " + why;
        edit(id, c.at, c.to, c.with);
        return {};
    });
    status_.find_ask_footer(region ? "region NAME rwx at ADDRESS size SIZE \"note\", or device NAME at ADDRESS size SIZE"
                                   : "section .name in REGION from REGION at ADDRESS size SIZE align N keep");
}

void MemmapFeature::change() {
    int item = -1;
    Doc* const d = map_here(&item);
    if (!d) return;
    const std::string text = text_of(*d);
    const MemMap m = memmap_parse(text);
    if (item < 0 || m.items[static_cast<size_t>(item)].kind >= MemItem::kScript) return status_.notify("Choose a region or a section to change first", 1);
    const std::string was = memmap_head(text, m.items[static_cast<size_t>(item)]);
    status_.ask("Change " + m.items[static_cast<size_t>(item)].name, was, [this, id = d->id, item, was](const std::string& typed) -> std::string {
        Doc* const now = docs_.find_doc(id);
        if (!now || typed.empty() || typed == was) return {};
        const std::string t = text_of(*now);
        TextChange c;
        std::string why;
        if (!memmap_change(t, memmap_parse(t), item, typed, &c, &why)) return "Not changed: " + why;
        edit(id, c.at, c.to, c.with);
        return {};
    });
}

void MemmapFeature::take_out() {
    int item = -1;
    Doc* const d = map_here(&item);
    if (!d) return;
    const std::string text = text_of(*d);
    TextChange c;
    std::string why;
    if (!memmap_change(text, memmap_parse(text), item, "", &c, &why)) return status_.notify("Choose a region or a section to take out first", 1);
    edit(d->id, c.at, c.to, c.with);
}

void MemmapFeature::move(int by) {
    int item = -1;
    Doc* const d = map_here(&item);
    if (!d) return;
    const std::string text = text_of(*d);
    TextChange c;
    if (memmap_move(text, memmap_parse(text), item, by, &c)) edit(d->id, c.at, c.to, c.with);
}

bool MemmapFeature::key(const SDL_KeyboardEvent& k) {
    const Doc* const front = docs_.front_doc();
    if (!front || !front->diagram || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    int item = -1;
    if (!map_here(&item, false)) return false;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (shift ? k.key != SDLK_J && k.key != SDLK_K : k.key != SDLK_A && k.key != SDLK_R && k.key != SDLK_C && k.key != SDLK_X && k.key != SDLK_W) return false;
    panels_.key_taken();
    switch (k.key) {
        case SDLK_A: add(false); break;
        case SDLK_R: add(true); break;
        case SDLK_C: change(); break;
        case SDLK_X: take_out(); break;
        case SDLK_W: write(); break;
        default: move(k.key == SDLK_J ? 1 : -1); break;
    }
    return true;
}

}  // namespace blit
