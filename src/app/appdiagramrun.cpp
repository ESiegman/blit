#include "appdiagramrun.hpp"

#include <algorithm>
#include <utility>

#include "diagramtab.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "frame.hpp"
#include "look.hpp"
#include "statemachine.hpp"
#include "strutil.hpp"
#include "timingcheck.hpp"

namespace blit {

// A diagram tab of this feature's, and what it is of.
struct DiagramRunFeature::Going {
    u64 tab = 0;
    u64 doc = 0;      // the text it is from (0: not followed)
    u64 rev = 0;      // (as last read)
    size_t nth = 0;   // which of the text's diagrams of its kind
    bool timing = false;
    std::string name, file;
    u32 first = 0;    // the source's first line in the file (0: it is in none)
    std::string source;
    SmLabels labels = SmLabels::kEvents;
    StateMachine machine;
    SmRun run;
    std::string error;  // (it does not read as it is now)
    u64 theme = 0;
};

namespace {

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// A text's diagrams of one kind.
std::vector<DiagramFence> fences_of(const Doc& d, bool timing) {
    std::vector<DiagramFence> all = diagram_fences(d.ed.buf.text(0, d.ed.buf.size()));
    std::erase_if(all, [&](const DiagramFence& f) { return timing ? !f.timing : !f.state; });
    return all;
}

}  // namespace

DiagramRunFeature::DiagramRunFeature(BufferAccess& docs, PanelHost& panels, Status& status, HdlAccess& hdl) : docs_(docs), panels_(panels), status_(status), hdl_(hdl) {}
DiagramRunFeature::~DiagramRunFeature() = default;

DiagramRunFeature::Going* DiagramRunFeature::of_tab(u64 tab) {
    const auto it = std::ranges::find(going_, tab, &Going::tab);
    return it == going_.end() ? nullptr : &*it;
}

void DiagramRunFeature::run() {
    if (const Doc* d = docs_.front_doc(); d && d->sch) {  // (an HDL design's, as yosys found it: its arrows are conditions)
        Going g;
        if (!hdl_.state_machine_shown(*d, &g.name, &g.source)) return status_.notify("No state machine on show in this tab", 1);
        g.labels = SmLabels::kConditions;
        return start(std::move(g));
    }
    pick(false);
}

void DiagramRunFeature::check() { pick(true); }

// The diagram at the cursor, else the text's only one, else one chosen.
void DiagramRunFeature::pick(bool timing) {
    const Doc* d = docs_.front_doc();
    std::vector<DiagramFence> all;
    if (d && d->has_own_text()) all = fences_of(*d, timing);
    if (all.empty())
        return status_.notify(timing ? "No timing diagram in this file (a wavedrom block in Markdown, or a .wavedrom file)"
                                     : "No state diagram in this file (a mermaid stateDiagram block in Markdown, a .mmd file, or an HDL state machine's tab)", 1);
    const u64 id = d->id;
    std::vector<std::string> names;
    for (size_t k = 0; k < all.size(); ++k) {
        const std::string own = all[k].heading.empty() ? (d->ed.path.empty() ? std::string("untitled") : leaf(d->ed.path)) : all[k].heading;
        size_t same = 1;
        for (size_t j = 0; j < k; ++j) same += all[j].heading == all[k].heading;
        names.push_back(own + (same > 1 ? " (" + std::to_string(same) + ")" : ""));
    }
    auto go = [this, id, timing, names](size_t nth) {
        const Doc* from = docs_.find_doc(id);
        if (!from) return;
        const std::vector<DiagramFence> now = fences_of(*from, timing);
        if (nth >= now.size() || nth >= names.size()) return;
        Going g;
        g.doc = id, g.rev = from->ed.revision(), g.nth = nth, g.timing = timing;
        g.name = names[nth], g.file = from->ed.path, g.first = now[nth].first, g.source = now[nth].source;
        start(std::move(g));
    };
    const u32 line = static_cast<u32>(d->ed.buf.line_of(d->ed.cursor())) + 1;
    for (size_t k = 0; k < all.size(); ++k)
        if (line + 1 >= all[k].first && line <= all[k].last + 1) return go(k);
    if (all.size() == 1) return go(0);
    std::vector<std::string> items;
    for (size_t k = 0; k < all.size(); ++k) items.push_back(names[k] + "  line " + std::to_string(all[k].first));
    status_.choose(timing ? "Which timing diagram" : "Which state machine", std::move(items), [go](int k) {
        if (k >= 0) go(static_cast<size_t>(k));
    });
}

// Its source read, its run begun (again: taken again, as far as it goes).
void DiagramRunFeature::read(Going& g, bool again) {
    g.error.clear();
    if (g.timing) return;
    StateMachine m;
    if (!statemachine_read(g.source, &m, &g.error, g.labels)) return;
    g.machine = std::move(m);
    if (!again) {
        g.run = statemachine_run(g.machine);
        return;
    }
    size_t lost = 0;
    g.run = statemachine_again(g.machine, g.run.taken, &lost);
    if (lost) status_.notify(g.name + ": edited, the last " + (lost == 1 ? std::string("step") : std::to_string(lost) + " steps") + " of its run no longer there");
}

void DiagramRunFeature::start(Going g) {
    read(g, false);
    if (!g.error.empty()) return status_.notify(g.name + ": " + g.error, 1);
    g.tab = 0;
    show(g);
    std::erase_if(going_, [&](const Going& o) { return o.tab == g.tab; });  // (shown again: the same tab)
    going_.push_back(std::move(g));
}

// Its page made and shown: in a tab of its own the first time, there from then on.
void DiagramRunFeature::show(Going& g) {
    DiagramPage page;
    const TabLooks lk = panels_.tab_looks();
    g.theme = lk.theme_gen;
    if (g.timing) {
        page = timing_page(g.name, g.source, g.file, g.first);
    } else {
        DiagramPalette pal;
        md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
        std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
        const SmColours c{diagram_hex(pal.tone(kMdAccent, 0.3f)), diagram_hex(pal.of(kMdAccent)), diagram_hex(pal.of(kMdAccent)), diagram_hex(pal.of(kMdError)), diagram_hex(pal.of(kMdAnsiYellow))};
        page = statemachine_page(g.name, g.source, g.machine, g.run, c, g.file, g.first);
        if (!g.error.empty()) page.diagrams[0].source.clear(), page.diagrams[0].about.clear(), page.diagrams[0].why = g.error, page.badges.clear(), page.keys.clear();
    }
    if (g.tab) panels_.diagram_again(g.tab, std::move(page));
    else g.tab = panels_.open_diagram(std::move(page));
}

void DiagramRunFeature::sync() {
    if (going_.empty()) return;
    std::erase_if(going_, [&](const Going& g) { return !panels_.tab_open(g.tab); });
    const u64 theme = panels_.tab_looks().theme_gen;
    for (Going& g : going_) {
        bool again = g.theme != theme;
        if (const Doc* d = g.doc ? docs_.find_doc(g.doc) : nullptr; d && !d->loading && d->ed.revision() != g.rev) {
            g.rev = d->ed.revision();
            const std::vector<DiagramFence> now = fences_of(*d, g.timing);
            if (g.nth < now.size() && (now[g.nth].source != g.source || now[g.nth].first != g.first)) {
                g.source = now[g.nth].source, g.first = now[g.nth].first;
                read(g, true);
                again = true;
            }
        }
        if (again) show(g);
    }
}

bool DiagramRunFeature::key(const SDL_KeyboardEvent& k) {
    if (going_.empty() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT))) return false;
    const Doc* d = docs_.front_doc();
    Going* g = d && d->diagram ? of_tab(d->id) : nullptr;
    if (!g || g->timing || !g->error.empty()) return false;
    auto back = [&](size_t to) {
        if (g->run.taken.empty()) return;
        g->run.taken.resize(to), g->run.places.resize(to + 1);
        show(*g);
    };
    if (k.key >= SDLK_1 && k.key <= SDLK_9) {
        const std::vector<SmStep> steps = statemachine_steps(g->machine, g->run.places.back());
        const size_t n = static_cast<size_t>(k.key - SDLK_1);
        if (n >= steps.size()) return true;
        g->run.places.push_back(statemachine_take(g->machine, g->run.places.back(), steps[n]));
        g->run.taken.push_back(steps[n]);
        show(*g);
        return true;
    }
    switch (k.key) {
        case SDLK_U:
        case SDLK_BACKSPACE: back(g->run.taken.empty() ? 0 : g->run.taken.size() - 1); return true;
        case SDLK_R: back(0); return true;
        case SDLK_E:
            status_.ask("Events to send (start, tick*3)", "", [this, tab = g->tab](const std::string& typed) -> std::string {
                Going* to = of_tab(tab);
                if (!to) return {};
                std::string err;
                const bool sent = statemachine_send(to->machine, &to->run, typed, &err);
                show(*to);
                return sent ? std::string() : err;
            });
            return true;
        default: return false;
    }
}

}  // namespace blit
