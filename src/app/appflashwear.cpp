// Flash wear (appflashwear.hpp). "Show the flash wear from the board" reads
// a filesystem partition off the board (an ESP-IDF project's by its
// partition table, any other board's by the address and size typed) with
// the board's own flash tool; "Show the flash wear of an image…" takes a
// file that has one. The map is a picture tab's, with its zoom and its
// moving about; h j k l choose a sector, w goes to the most worn, c has the
// colours be of a sector's rated life, t opens it all as a table, r reads
// it again.
#include "appflashwear.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

#include "appesp.hpp"
#include "boardcmd.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "espparts.hpp"
#include "flashwear.hpp"
#include "flashweardraw.hpp"
#include "frame.hpp"
#include "fsimage.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#include "missing.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

namespace {

constexpr u64 kMost = 256u << 20;

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

}  // namespace

struct FlashWearFeature::Ui {
    FlashWear wear;
    FlashWearShown shown;
    FlashWearAt at;  // (as last painted)
    std::string file;
    bool board = false;  // (read off the board: r does that again)
    u64 doc = 0, paint_gen = 0, theme = 0;
    float px = 0;
    int w = 0, h = 0;
    bool to_view = false;
    std::string picture;
};

void FlashWearFeature::from_board() {
    if (esp_.here()) return esp_.fs_save_then([this](const std::string& file, const EspPart& p, FsKind) { read(file, p.name, p.offset, true); });
    const BuildTask* const c = build_.board_config();
    if (!c) return status_.notify("Reading the flash needs a run configuration with a board, or an ESP-IDF project (Show the flash wear of an image\xE2\x80\xA6 takes a file)", 1);
    status_.ask("The filesystem in the board's flash: its ADDRESS and SIZE", typed_.empty() ? std::string("0x10100000 1M") : typed_, [this, board = c->board](const std::string& text) -> std::string {
        char at[32] = "", size[32] = "";
        if (std::sscanf(text.c_str(), "%31s %31s", at, size) != 2 || !fs_size_of(size)) return "Not an address and a size (0x10100000 1M): " + text;
        typed_ = text;
        const u64 from = std::strtoull(at, nullptr, 0);
        const u32 n = fs_size_of(size);
        const std::string dir = cache_dir() + "/fsimage", out = dir + "/flash.bin";
        std::string why;
        if (cache_dir().empty() || !fs_mkdirs(dir, &why)) return status_.notify("Nowhere to keep what is read", 1), std::string();
        probe_located(tasks_, board, workspace_.build_root(), [this, from, n, out, name = std::string(at)](const Board& b) { save(b, from, n, out, name); });
        return {};
    });
}

// The board's flash read into `out` by its tool, then shown.
void FlashWearFeature::save(const Board& b, u64 from, u32 n, const std::string& out, const std::string& name) {
    const BoardMemory m = board_flash_save(b, from, n, out);
    if (m.command.empty()) return status_.notify("The flash cannot be read: " + m.why, 1);
    device_run(devices_, tasks_, status_, board_claim(b, workspace_.build_root(), "reading its flash"), workspace_.build_root(), m.command, "Read the board's flash", DeviceAfter::kAsWas,
               [this, out, from, name, tool = m.tool](int status) {
                   if (status == 127) return status_.notify(not_installed_for(tool, workspace_.build_root()), 1);
                   if (status != 0) return status_.notify(tool + " could not read the flash: its output is in its tab", 1);
                   read(out, name, from, true);
               });
}

void FlashWearFeature::pick() {
    const std::string root = workspace_.work_root();
    status_.ask_file("An image of the filesystem's flash", root.empty() ? std::string() : root + "/", [this](const std::string& p) {
        if (!p.empty()) read(full_path(p), leaf(p), 0, false);
    });
}

void FlashWearFeature::read(const std::string& file, const std::string& name, u64 base, bool board) {
    ++busy_;
    tasks_.job([this, file, name, base, board](std::stop_token stop) -> std::function<void()> {
        std::string bytes, why;
        FlashWear w;
        const bool ok = fs_read_whole(file, &bytes, &why, kMost, stop) && flash_wear_read(bytes, &w, &why);
        return [this, ok, why, w = std::move(w), file, name, base, board]() mutable {
            --busy_;
            if (!ok) return status_.notify("No flash wear in " + name + ": " + why, 1);
            const u64 was = ui_ ? ui_->doc : 0;
            const u64 gen = ui_ ? ui_->paint_gen : 0;
            const bool same = ui_ && ui_->file == file;
            FlashWearShown shown;
            if (same) shown = ui_->shown;
            ui_ = std::make_shared<Ui>();
            Ui& u = *ui_;
            u.wear = std::move(w), u.file = file, u.board = board, u.doc = was, u.paint_gen = gen, u.shown = std::move(shown);
            u.shown.name = name, u.shown.base = base;
            if (u.shown.sector >= u.wear.sectors.size()) u.shown.sector = kNoSector;
            u.picture = "flashwear:0";
            if (!u.doc || !panels_.tab_open(u.doc)) {
                Doc* const d = docs_.new_doc();
                d->read_only = true;
                u.doc = d->id;
                static const u8 kClear[4] = {0, 0, 0, 0};
                panels_.picture_made(u.picture, kClear, 1, 1);
                d->image = panels_.picture_view(u.picture);
            }
            docs_.find_doc(u.doc)->title = "Flash wear: " + name;
            docs_.show_doc(u.doc);
            footer();
            paint();
        };
    });
}

void FlashWearFeature::sync() {
    if (!ui_ || !panels_.tab_open(ui_->doc)) return;
    const TabLooks lk = panels_.tab_looks();
    const u64 rated = static_cast<u64>(workspace_.config().flash_rated_erases);
    if (ui_->theme == lk.theme_gen && ui_->px == lk.font->px() && ui_->shown.rated == rated) return;
    paint();
    footer();
}

// The picture made again, on a thread, as the tab now stands.
void FlashWearFeature::paint() {
    Ui& u = *ui_;
    if (!panels_.tab_open(u.doc)) return;
    const TabLooks lk = panels_.tab_looks();
    u.theme = lk.theme_gen, u.px = lk.font->px();
    u.shown.rated = static_cast<u64>(workspace_.config().flash_rated_erases);
    FlashWearStyle st;
    md_ink_colours(*lk.colours, lk.theme->bg, st.palette.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, st.palette.bg);
    st.density = std::max(1.0f, lk.density);
    st.size = lk.font->px() / st.density;
    const u64 gen = ++u.paint_gen;
    ++busy_;
    tasks_.job([this, gen, st, hold = ui_, wear = u.wear, shown = u.shown, path = lk.font->path(), index = lk.font->index(), fallbacks = font_fallbacks()](std::stop_token) mutable -> std::function<void()> {
        DiagramFont font;
        font.open(path, index, fallbacks);
        st.font = &font;
        FlashWearAt at;
        RasterImage img = flash_wear_draw(wear, shown, st, &at);
        return [this, gen, at, hold, w = img.w(), h = img.h(), rgba = std::move(img.pixels())] {
            --busy_;
            Doc* const d = ui_ == hold ? docs_.find_doc(ui_->doc) : nullptr;
            if (!d || !d->image || gen != ui_->paint_gen) return;
            Ui& now = *ui_;
            now.picture = "flashwear:" + std::to_string(gen) + "/" + d->title;  // (the picture tab's bottom row shows what is after the slash)
            panels_.picture_made(now.picture, rgba.data(), w, h, true);
            ImageTabs::repoint(*d->image, now.picture);
            now.at = at, now.w = w, now.h = h;
            ImageTabs::drawn(*d->image, static_cast<double>(at.scale), 0);
            if (std::exchange(now.to_view, false) && now.shown.sector != kNoSector) {
                const RasterPoint m = flash_wear_middle(at, now.shown.sector);
                ImageTabs::reveal(*d->image, static_cast<double>(m.x / at.w), static_cast<double>(m.y / at.h));
            }
            views_.pictures_unmade([&](const std::string& n) { return !n.starts_with("flashwear:") || n == now.picture; });
            status_.redraw();
        };
    });
}

// The bottom row: the sector chosen, or all of them; and the keys.
void FlashWearFeature::footer() {
    const Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d || !d->image) return;
    const u64 rated = static_cast<u64>(workspace_.config().flash_rated_erases);
    std::string info;
    if (u.shown.sector != kNoSector) {
        info = wear_sector_words(u.wear, u.shown.sector, u.shown.base, rated);
    } else {
        const WearSummary s = wear_summary(u.wear);
        info = s.known ? "most worn: " + wear_sector_words(u.wear, s.worst, u.shown.base, rated) : u.wear.layer + " \xC2\xB7 no sector's erases are counted";
    }
    ImageTabs::footer(*d->image, info, {{"h j k l", "move"}, {"w", "most worn"}, {"c", u.shown.of_life ? "of the most worn" : "of its rated life"}, {"t", "as a table"}, {"r", "read again"}, {"+ - 0", "zoom"}});
}

void FlashWearFeature::choose(size_t sector) {
    ui_->shown.sector = sector;
    ui_->to_view = true;
    footer();
    paint();
    status_.redraw();
}

void FlashWearFeature::click(Doc& d, float px, float py) {
    if (!ui_ || d.id != ui_->doc || !d.image) return;
    double ix = 0, iy = 0;
    if (!ImageTabs::picture_at(*d.image, px, py, &ix, &iy)) return;
    const FlashWearAt& at = ui_->at;
    const size_t n = flash_wear_hit(ui_->wear, at, static_cast<float>(ix) / at.scale, static_cast<float>(iy) / at.scale);
    if (n == kNoSector) return;
    choose(n);
    ui_->to_view = false;  // (it is where the mouse is)
}

bool FlashWearFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !panels_.tab_in_front(ui_->doc) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    Ui& u = *ui_;
    const size_t n = u.wear.sectors.size(), cols = flash_wear_columns(n), at = u.shown.sector;
    const auto go = [&](bool can, size_t to) {
        panels_.key_taken();
        if (at == kNoSector) choose(wear_summary(u.wear).worst);
        else if (can) choose(to);
        return true;
    };
    switch (k.key) {
        case SDLK_LEFT:
        case SDLK_H: return go(at > 0, at - 1);
        case SDLK_RIGHT:
        case SDLK_L: return go(at + 1 < n, at + 1);
        case SDLK_UP:
        case SDLK_K: return go(at >= cols, at - cols);
        case SDLK_DOWN:
        case SDLK_J: return go(at + cols < n, at + cols);
        case SDLK_W: return panels_.key_taken(), choose(wear_summary(u.wear).worst), true;
        case SDLK_C:
            panels_.key_taken();
            u.shown.of_life = !u.shown.of_life;
            footer();
            paint();
            return true;
        case SDLK_T:
            panels_.key_taken();
            panels_.open_page("Flash wear, as a table: " + u.shown.name, wear_markdown(u.wear, u.shown.name, u.shown.base, static_cast<u64>(workspace_.config().flash_rated_erases)));
            return true;
        case SDLK_R:
            panels_.key_taken();
            if (u.board) from_board();
            else read(std::string(u.file), std::string(u.shown.name), u.shown.base, false);
            return true;
        case SDLK_ESCAPE:
            if (at == kNoSector) return false;
            panels_.key_taken();
            choose(kNoSector);
            return true;
        default: return false;
    }
}

std::string FlashWearFeature::dump() const {
    if (!ui_) return "no flash wear";
    const Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d) return "no tab";
    std::string out = d->title + " | " + u.wear.layer + " | " + std::to_string(u.wear.sectors.size()) + "x" + std::to_string(u.wear.sector) + " | " + std::to_string(u.w) + "x" + std::to_string(u.h) + (u.shown.of_life ? " | of its life |" : " |");
    for (const WearSector& s : u.wear.sectors) out += " " + (s.known == WearKnown::kNothing ? std::string("-") : std::to_string(s.erases)) + "fdmsk"[static_cast<size_t>(s.use)];
    if (u.shown.sector != kNoSector) out += " | " + wear_sector_words(u.wear, u.shown.sector, u.shown.base, u.shown.rated);
    return out;
}

}  // namespace blit
