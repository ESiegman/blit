// Where the ranks of an MPI program waited (appmpimap.hpp). The map is a
// picture tab's, with its zoom and its moving about; h j k l choose a cell,
// Enter goes to the call it waited in, b to the step that was held up most,
// s chooses what a step is, t cuts the run into slices of time, c has the
// colours be of time, i lists the calls.
#include "appmpimap.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "amount.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#include "mpiwait.hpp"
#include "mpiwaitdraw.hpp"
#include "render.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

struct MpiMapFeature::Data {
    std::shared_ptr<const MpiWaits> waits;
    std::vector<MpiStepRule> rules;
    size_t rule = 0, calls_rule = 0;  // (calls_rule: the one t goes back to)
    std::shared_ptr<const MpiMap> map;
    MpiMapShown shown;
    MpiMapAt at;  // (as last painted)
    std::string note, picture;
    u64 doc = 0, paint_gen = 0, theme = 0;
    float px = 0;
    int w = 0, h = 0;
    bool to_view = false;
};

MpiMapFeature::MpiMapFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, ViewAccess& views)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), views_(views), d_(std::make_shared<Data>()) {}
MpiMapFeature::~MpiMapFeature() = default;

bool MpiMapFeature::any() const { return d_->waits != nullptr; }

std::string MpiMapFeature::take(std::shared_ptr<const MpiWaits> w, const std::string& command, const std::string& note, bool now) {
    auto next = std::make_shared<Data>();
    next->doc = d_->doc, next->paint_gen = d_->paint_gen;  // (its tab stays)
    d_ = std::move(next);
    Data& d = *d_;
    d.waits = std::move(w), d.note = note, d.shown.name = command;
    d.rules = mpi_step_rules(*d.waits);
    cut(mpi_step_rule_best(*d.waits, d.rules));
    if (now || (d.doc && panels_.tab_open(d.doc))) show();
    return mpi_verdict_words(*d.waits, *d.map);
}

// The run cut into steps another way.
void MpiMapFeature::cut(size_t rule) {
    Data& d = *d_;
    if (rule >= d.rules.size()) return;
    d.rule = rule;
    if (!d.rules[rule].time) d.calls_rule = rule;
    d.map = std::make_shared<const MpiMap>(mpi_map(*d.waits, d.rules[rule]));
    d.shown.rank = d.shown.step = kNoCell;
}

void MpiMapFeature::show() {
    Data& d = *d_;
    if (!d.waits) return status_.notify("No MPI program's waiting has been recorded yet: \"Record where the MPI ranks wait\xE2\x80\xA6\" does");
    if (!d.doc || !panels_.tab_open(d.doc)) {
        Doc* const doc = docs_.new_doc();
        doc->read_only = true;
        d.doc = doc->id;
        d.picture = "mpiwait:0";
        static const u8 kClear[4] = {0, 0, 0, 0};
        panels_.picture_made(d.picture, kClear, 1, 1);
        doc->image = panels_.picture_view(d.picture);
    }
    docs_.find_doc(d.doc)->title = "Where the MPI ranks wait";
    docs_.show_doc(d.doc);
    footer();
    paint();
}

void MpiMapFeature::sync() {
    const Data& d = *d_;
    if (!d.waits || !d.doc || !panels_.tab_open(d.doc)) return;
    const TabLooks lk = panels_.tab_looks();
    if (d.theme == lk.theme_gen && d.px == lk.font->px()) return;
    paint();
    footer();
}

// The picture made again, on a thread, as the tab now stands.
void MpiMapFeature::paint() {
    Data& d = *d_;
    if (!panels_.tab_open(d.doc)) return;
    const TabLooks lk = panels_.tab_looks();
    d.theme = lk.theme_gen, d.px = lk.font->px();
    MpiMapStyle st;
    md_ink_colours(*lk.colours, lk.theme->bg, st.palette.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, st.palette.bg);
    st.density = std::max(1.0f, lk.density);
    st.size = lk.font->px() / st.density;
    const u64 gen = ++d.paint_gen;
    ++busy_;
    tasks_.job([this, gen, st, hold = d_, waits = d.waits, map = d.map, shown = d.shown, path = lk.font->path(), index = lk.font->index(), fallbacks = font_fallbacks()](std::stop_token) mutable -> std::function<void()> {
        DiagramFont font;
        font.open(path, index, fallbacks);
        st.font = &font;
        MpiMapAt at;
        RasterImage img = mpi_map_draw(*waits, *map, shown, st, &at);
        return [this, gen, at, hold, w = img.w(), h = img.h(), rgba = std::move(img.pixels())] {
            --busy_;
            Doc* const doc = d_ == hold ? docs_.find_doc(d_->doc) : nullptr;
            if (!doc || !doc->image || gen != d_->paint_gen) return;
            Data& now = *d_;
            now.picture = "mpiwait:" + std::to_string(gen) + "/" + doc->title;  // (the picture tab's bottom row shows what is after the slash)
            panels_.picture_made(now.picture, rgba.data(), w, h, true);
            ImageTabs::repoint(*doc->image, now.picture);
            now.at = at, now.w = w, now.h = h;
            ImageTabs::drawn(*doc->image, static_cast<double>(at.scale), 0);
            if (std::exchange(now.to_view, false) && now.shown.rank != kNoCell) {
                const RasterPoint m = mpi_map_middle(at, now.shown.rank, now.shown.step);
                ImageTabs::reveal(*doc->image, static_cast<double>(m.x / at.w), static_cast<double>(m.y / at.h));
            }
            views_.pictures_unmade([&](const std::string& n) { return !n.starts_with("mpiwait:") || n == now.picture; });
            status_.redraw();
        };
    });
}

// The bottom row: the cell chosen, or what is amiss with the record; and the keys.
void MpiMapFeature::footer() {
    const Data& d = *d_;
    const Doc* const doc = docs_.find_doc(d.doc);
    if (!doc || !doc->image) return;
    std::string info = d.shown.rank != kNoCell ? mpi_cell_words(*d.waits, *d.map, d.shown.rank, d.shown.step) : d.note;
    ImageTabs::footer(*doc->image, info,
                      {{"h j k l", "move"}, {"Enter", "the call"}, {"b", "worst step"}, {"s", "what a step is"}, {"t", d.map->rule.time ? "steps" : "slices of time"}, {"c", d.shown.time ? "share of the step" : "time waited"}, {"i", "the calls"}, {"+ - 0", "zoom"}});
}

void MpiMapFeature::choose(size_t rank, size_t step) {
    d_->shown.rank = rank, d_->shown.step = step;
    d_->to_view = true;
    footer();
    paint();
    status_.redraw();
}

void MpiMapFeature::click(Doc& doc, float px, float py) {
    Data& d = *d_;
    if (!d.map || doc.id != d.doc || !doc.image) return;
    double ix = 0, iy = 0;
    if (!ImageTabs::picture_at(*doc.image, px, py, &ix, &iy)) return;
    const auto [rank, step] = mpi_map_hit(d.at, static_cast<float>(ix) / d.at.scale, static_cast<float>(iy) / d.at.scale);
    if (rank == kNoCell || rank >= d.waits->ranks.size() || step >= d.map->steps) return;
    choose(rank, step);
    d.to_view = false;  // (it is where the mouse is)
}

void MpiMapFeature::source(int site) {
    if (site < 0) return status_.notify("It waited in no MPI call there");
    const MpiSite& s = d_->waits->sites[static_cast<size_t>(site)];
    if (!s.line) return status_.notify(mpi_site_words(s) + ": its line is not known (built without -g?)");
    if (!docs_.go_to(s.file, s.line, 1)) status_.notify(s.file + " is not here", 1);
}

// The calls the ranks waited in, the longest first, one chosen gone to.
void MpiMapFeature::sites() {
    const std::shared_ptr<const MpiWaits> w = d_->waits;
    std::vector<int> order;
    for (size_t i = 0; i < w->sites.size(); ++i)
        if (w->sites[i].ns) order.push_back(static_cast<int>(i));
    std::ranges::stable_sort(order, std::greater<>(), [&](int i) { return w->sites[static_cast<size_t>(i)].ns; });
    std::vector<std::string> rows;
    for (const int i : order) {
        const MpiSite& s = w->sites[static_cast<size_t>(i)];
        rows.push_back(mpi_site_words(s) + "  \xC2\xB7 " + time_text(static_cast<double>(s.ns)) + " over " + std::to_string(s.calls) + (s.calls == 1 ? " call" : " calls") + ", the longest " + time_text(static_cast<double>(s.most)));
    }
    if (rows.empty()) return status_.notify("The ranks waited in no MPI call");
    status_.choose("The ranks waited in", std::move(rows), [this, order](int i) {
        if (i >= 0 && static_cast<size_t>(i) < order.size()) source(order[static_cast<size_t>(i)]);
    });
}

bool MpiMapFeature::key(const SDL_KeyboardEvent& k) {
    Data& d = *d_;
    if (!d.map || !d.doc || !panels_.tab_in_front(d.doc) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const size_t ranks = d.waits->ranks.size(), steps = d.map->steps, rank = d.shown.rank, step = d.shown.step;
    const bool chosen = rank != kNoCell;
    const auto worst = [&] {
        const size_t s = mpi_worst_step(*d.map, -1);
        if (s >= steps) return choose(0, 0);
        choose(static_cast<size_t>(d.map->late[s]), s);
    };
    const auto go = [&](bool can, size_t r, size_t s) {
        if (!chosen) worst();
        else if (can) choose(r, s);
    };
    const auto again = [&](size_t rule) {
        cut(rule);
        footer();
        paint();
    };
    if (!ranks || !steps) return false;
    switch (k.key) {
        case SDLK_LEFT:
        case SDLK_H: go(step > 0, rank, step - 1); break;
        case SDLK_RIGHT:
        case SDLK_L: go(step + 1 < steps, rank, step + 1); break;
        case SDLK_UP:
        case SDLK_K: go(rank > 0, rank - 1, step); break;
        case SDLK_DOWN:
        case SDLK_J: go(rank + 1 < ranks, rank + 1, step); break;
        case SDLK_B: worst(); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: source(chosen ? d.map->at(rank, step).top : d.map->verdict.where); break;
        case SDLK_S: {
            std::vector<std::string> rows;
            for (const MpiStepRule& r : d.rules) rows.push_back(r.words + "  \xC2\xB7 " + std::to_string(r.steps));
            status_.choose("A step is", std::move(rows), [this, hold = d_](int i) {
                if (i < 0 || d_ != hold) return;
                cut(static_cast<size_t>(i));
                footer();
                paint();
            });
            break;
        }
        case SDLK_T: again(d.map->rule.time ? d.calls_rule : d.rules.size() - 1); break;
        case SDLK_C:
            d.shown.time = !d.shown.time;
            footer();
            paint();
            break;
        case SDLK_I: sites(); break;
        case SDLK_ESCAPE:
            if (!chosen) return false;
            choose(kNoCell, kNoCell);
            break;
        default: return false;
    }
    panels_.key_taken();
    return true;
}

std::string MpiMapFeature::dump() const {
    const Data& d = *d_;
    if (!d.map) return "no record";
    const Doc* const doc = d.doc ? docs_.find_doc(d.doc) : nullptr;
    std::string s = (doc ? doc->title + " " + std::to_string(d.w) + "x" + std::to_string(d.h) : std::string("no tab")) + " | " + mpi_verdict_words(*d.waits, *d.map);
    s += " | " + std::to_string(d.waits->ranks.size()) + " ranks, " + std::to_string(d.map->steps) + " columns of " + std::to_string(d.map->all) + ", " + d.map->rule.words + (d.shown.time ? ", as time" : "") + " |";
    for (const MpiCell& c : d.map->of_rank) s += " " + std::to_string(std::lround(c.share() * 100));
    if (d.shown.rank != kNoCell) s += " | " + mpi_cell_words(*d.waits, *d.map, d.shown.rank, d.shown.step);
    if (!d.note.empty()) s += " | " + d.note;
    return s;
}

}  // namespace blit
