// "Show where the bytes are" (milestone 18, the embedded design's E11): a
// board's firmware as a tree, memory region, output section, object or
// archive member, input section, symbol, each with its size and share
// (sizemap.hpp reads the linker's map, else the ELF), and beside it the
// node's children as a squarified treemap painted on a worker. Each time
// it is shown the map is kept in the project's sizes/<run
// configuration>/ (the last ten that differ), and "Compare the sizes with
// an earlier build…" shows the tree with each node's growth, the biggest
// movers first.
#include <memory>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <mutex>
#include <set>
#include <thread>

#include "addrsrc.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "strutil.hpp"
#include "appsize.hpp"
#include "diagram.hpp"
#include "elf.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#include "picturestore.hpp"
#include "sizemap.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

struct SizeFeature::SizeUi {
    // A reading or a painting on a worker, and what it came back with.
    std::mutex mu;
    struct Done {
        bool painted = false;
        std::string why;
        std::shared_ptr<SizeTree> tree;
        std::shared_ptr<const AddrSource> src;
        std::vector<u8> rgba;
        int w = 0, h = 0;
        u64 gen = 0;
    };
    std::vector<Done> done;
    std::vector<std::jthread> threads;
    int busy = 0;
    // The view.
    std::shared_ptr<SizeTree> tree;
    std::shared_ptr<const AddrSource> src;  // (the ELF's, for Enter's way to a symbol's source)
    std::string map, elf, kept;              // (kept: where this map was kept, project_state's sizes/...)
    std::string compared;                    // (the build it is compared with: "" none)
    u64 doc = 0, pic_doc = 0, gen = 0;
    std::set<u32> open;
    u32 zoom = 0;  // (the node whose children the treemap shows)
    bool by_name = false;
    std::string filter;
    std::vector<u32> lines;  // (each line's node; ~0u none)
    std::string picture;
};

namespace {

constexpr u32 kNoNode = ~0u;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string base_name(const std::string& p) { return std::string(path_base(p)); }

std::string signed_words(i64 d) { return d == 0 ? "\xC2\xB1" "0" : (d > 0 ? "+" : "\xE2\x88\x92") + size_words(static_cast<u64>(d > 0 ? d : -d)); }

std::string share(u64 part, u64 whole) {
    if (!whole) return {};
    char b[16];
    std::snprintf(b, sizeof b, "%.1f%%", 100.0 * static_cast<double>(part) / static_cast<double>(whole));
    return b;
}

// The firmware's map, where the linker wrote one: beside the ELF (fw.map,
// fw.elf.map), else the newest .map in its folder.
std::string map_beside(const std::string& elf) {
    const std::string dir = parent_of(elf), base = base_name(elf);
    const std::string stem = base.substr(0, base.rfind('.'));
    for (const std::string& c : {dir + "/" + stem + ".map", elf + ".map"})
        if (fs_kind(c) == 1) return c;
    std::string best;
    i64 when = -1;
    for (const FsEntry& e : fs_list(dir)) {
        if (e.dir || !e.name.ends_with(".map")) continue;
        struct stat st{};
        if (::stat((dir + "/" + e.name).c_str(), &st) == 0 && static_cast<i64>(st.st_mtime) > when) when = st.st_mtime, best = dir + "/" + e.name;
    }
    return best;
}

std::string config_dir(const std::string& root, const std::string& config) {
    std::string c = config.empty() ? std::string("firmware") : config;
    for (char& ch : c)
        if (ch == '/' || ch == '\\' || ch == ' ') ch = '_';
    return project_state(root, "sizes") + "/" + c;
}

}  // namespace

// The board's ELF and map, read on a worker; `before`, a map kept from an
// earlier build, compared with.
void SizeFeature::open(const std::string& before) {
    if (!sizeui_) sizeui_ = std::make_shared<SizeUi>();
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    const std::string root = workspace_.build_root();
    std::string elf = c ? (!c->board.elf.empty() ? c->board.elf : c->program) : std::string();
    if (!elf.empty() && elf[0] != '/' && !is_remote(elf)) elf = root + "/" + elf;
    if (elf.empty() || fs_kind(elf) != 1) {
        if (!before.empty()) return;
        // (The board's ELF, named, not built yet: said, not a file asked for.)
        if (!elf.empty() && c && c->board.set) {
            const std::string shown = elf.starts_with(root + "/") ? elf.substr(root.size() + 1) : elf;
            return status_.notify(shown + " (" + c->name + "'s firmware) is not built yet: Build makes it", 1);
        }
        return status_.ask_file("Where the bytes are: the firmware's ELF or the linker's map", {}, [this](const std::string& typed) {
            if (typed.empty()) return;
            if (!sizeui_) sizeui_ = std::make_shared<SizeUi>();
            const std::string p = typed[0] == '/' ? typed : workspace_.build_root() + "/" + typed;
            // (An ELF chosen: the linker's map beside it read with it, for its regions' names and sizes.)
            read_elf(p.ends_with(".map") ? std::string() : p, p.ends_with(".map") ? p : map_beside(p), {}, {});
        });
    }
    const std::string map = map_beside(elf);
    read_elf(elf, map, before, root.empty() || is_remote(root) ? std::string() : config_dir(root, c ? c->name : std::string()));
}

void SizeFeature::read_elf(const std::string& elf, const std::string& map, const std::string& before, const std::string& keep_in) {
    SizeUi& ui = *sizeui_;
    std::shared_ptr<SizeUi> keep = sizeui_;
    ui.map = map, ui.elf = elf, ui.compared = before;
    ++ui.busy;
    status_.notify("Reading where the bytes are\xE2\x80\xA6");
    // (A build's own sizes, not an earlier one's: its numbers kept at the commit, runfeed.hpp.)
    const std::string proj = before.empty() && !keep_in.empty() ? feed_root(workspace_.build_root(), workspace_.open_folder()) : std::string();
    ui.threads.emplace_back([keep, elf, map, before, keep_in, proj](std::stop_token stop) {
        SizeUi::Done r;
        std::string why, bytes, text;
        std::shared_ptr<const Elf> e;
        if (!elf.empty() && fs_read_whole(elf, &bytes, &why, Elf::kMaxFile, stop)) e = Elf::read(std::move(bytes), &why);
        auto t = std::make_shared<SizeTree>();
        if (!map.empty() && fs_read_whole(map, &text, &why, u64{1} << 30, stop)) {
            if (!size_from_map(text, e.get(), t.get(), &why)) r.why = base_name(map) + ": " + why;
        } else if (e) {
            if (!size_from_elf(*e, t.get(), &why)) r.why = base_name(elf) + ": " + why;
        } else {
            r.why = (elf.empty() ? map : elf) + ": " + (why.empty() ? std::string("it could not be read") : why);
        }
        if (r.why.empty()) {
            // (Kept, where it differs from the last kept: its own copy, by when it was made.)
            if (!keep_in.empty() && !map.empty()) {
                std::string err;
                (void)fs_mkdirs(keep_in, &err);  // (what is made in it says if this failed)
                std::vector<std::string> kept;
                for (const FsEntry& f : fs_list(keep_in))
                    if (!f.dir && f.name.ends_with(".map")) kept.push_back(f.name);
                std::ranges::sort(kept);
                std::string last;
                if (kept.empty() || !fs_read(keep_in + "/" + kept.back(), &last, u64{1} << 30) || last != text) {
                    char stamp[32];
                    const std::time_t now = std::time(nullptr);
                    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&now));
                    std::string name;  // (20261203-142233-01.map: a second in the same second -02)
                    for (int k = 1; name.empty() || fs_kind(keep_in + "/" + name) != 0; ++k) {
                        char seq[16];
                        std::snprintf(seq, sizeof seq, "-%02d", k);
                        name = std::string(stamp) + seq + ".map";
                    }
                    (void)fs_write(keep_in + "/" + name, text, &err);  // (a map kept for comparing later: the sizes are shown either way)
                    kept.push_back(name);
                    std::ranges::sort(kept);
                }
                while (kept.size() > 10) {
                    ::remove((keep_in + "/" + kept.front()).c_str());
                    kept.erase(kept.begin());
                }
            }
            if (!before.empty()) {
                std::string old;
                SizeTree b;
                if (fs_read(before, &old, u64{1} << 30) && size_from_map(old, e.get(), &b, &why)) size_compare(t.get(), b);
                else r.why = base_name(before) + ": " + (why.empty() ? std::string("it could not be read") : why);
            }
            size_sort(t.get(), false, !before.empty());
            if (!proj.empty()) feed_keep_metrics(proj, size_metrics(*t));
            r.tree = std::move(t);
            if (e) r.src = std::make_shared<AddrSource>(e);
        }
        std::lock_guard l(keep->mu);
        keep->done.push_back(std::move(r));
        post_wake(Wake::kSizes);
    });
}

// "Compare the sizes with an earlier build…": the maps kept for the board, newest first.
void SizeFeature::compare_pick() {
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("No folder of a project here to have kept its builds' sizes", 1);
    const std::string dir = config_dir(root, c ? c->name : std::string());
    std::vector<std::string> kept;
    for (const FsEntry& f : fs_list(dir))
        if (!f.dir && f.name.ends_with(".map")) kept.push_back(f.name);
    std::ranges::sort(kept, std::greater<>());
    if (kept.size() < 2) return status_.notify("No earlier build's sizes kept yet: each \"Show where the bytes are\" keeps one (" + dir + ")", 1);
    std::vector<std::string> rows;
    for (const std::string& k : kept) {
        const std::string s = k.substr(0, k.size() - 4);  // (20261203-142233-01)
        const std::string seq = s.size() == 18 && s.substr(15) != "-01" ? " (" + std::to_string(std::atoi(s.c_str() + 16)) + ")" : std::string();
        rows.push_back(s.size() >= 15 ? s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(9, 2) + ":" + s.substr(11, 2) + ":" + s.substr(13, 2) + seq : s);
    }
    rows.erase(rows.begin()), kept.erase(kept.begin());  // (the newest is this build's)
    status_.choose("Compare the sizes with the build of", rows, [this, dir, kept](int i) {
        if (i >= 0 && static_cast<size_t>(i) < kept.size()) open(dir + "/" + kept[static_cast<size_t>(i)]);
    });
}

void SizeFeature::done() {
    if (!sizeui_) return;
    SizeUi& ui = *sizeui_;
    std::vector<SizeUi::Done> done;
    {
        std::lock_guard l(ui.mu);
        done.swap(ui.done);
    }
    for (SizeUi::Done& r : done) {
        --ui.busy;
        if (r.painted) {
            if (r.gen != ui.gen || !ui.pic_doc || !panels_.tab_open(ui.pic_doc)) continue;
            Doc* d = docs_.find_doc(ui.pic_doc);
            ui.picture = "sizes:" + std::to_string(ui.pic_doc) + ":" + std::to_string(r.gen) + "/" + d->title;
            panels_.picture_made(ui.picture, r.rgba.data(), r.w, r.h, true);
            if (d->image) {
                ImageTabs::repoint(*d->image, ui.picture);
                // (What it shows, by its own name and size: not a picture's.)
                if (ui.tree && ui.zoom < ui.tree->nodes.size()) {
                    const SizeNode& n = ui.tree->nodes[ui.zoom];
                    ImageTabs::footer(*d->image, (n.name.empty() ? std::string("everything") : n.name) + " \xC2\xB7 " + size_words(n.size),
                                      {{"Enter", "into one (Sizes tab)"}, {"Backspace", "out"}, {"+ - 0", "zoom"}});
                }
            }
            status_.redraw();
            continue;
        }
        status_.unnotify("Reading where the bytes are\xE2\x80\xA6");
        if (!r.why.empty()) {
            status_.notify(r.why, 1);
            continue;
        }
        ui.tree = std::move(r.tree);
        ui.src = std::move(r.src);
        ui.open.clear();
        ui.zoom = 0;
        ui.open.insert(0);
        for (const u32 k : ui.tree->nodes[0].kids)  // (the regions open, their sections shown; what was thrown away shut)
            if (ui.tree->nodes[k].kind != SizeNode::kDiscarded) ui.open.insert(k);
        Doc* d = panels_.view_open(&ui.doc, "Sizes");
        (void)d;
        fill(0);
        // (The treemap: a picture tab after it.)
        if (!ui.pic_doc || !panels_.tab_open(ui.pic_doc)) {
            panels_.new_doc_behind([&](Doc& p) {
                p.title = "Treemap";
                p.read_only = true;
                ui.pic_doc = p.id;
                ui.picture = "sizes:" + std::to_string(p.id) + ":0";
                static const u8 kClear[4] = {0, 0, 0, 0};
                panels_.picture_made(ui.picture, kClear, 1, 1);
                p.image = panels_.picture_view(ui.picture);
            });
        }
        paint();
    }
}

bool SizeFeature::busy() const { return sizeui_ && sizeui_->busy > 0; }

// The tree's lines: a heading with the regions' use, then the open nodes'
// children, each indented, with its size, its share of its parent's, and
// compared, its growth; an archive member's line says what pulled it in.
void SizeFeature::fill(i64 at) {
    SizeUi& ui = *sizeui_;
    Doc* d = ui.doc ? docs_.find_doc(ui.doc) : nullptr;
    if (!d || !ui.tree) return;
    const SizeTree& t = *ui.tree;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    std::string head;
    for (const SizeRegion& r : t.regions) {
        if (!r.used) continue;
        head += (head.empty() ? "" : " \xC2\xB7 ") + r.name + " " + size_words(r.used);
        if (r.length && r.length < (u64{1} << 40)) head += " of " + size_words(r.length) + " (" + share(r.used, r.length) + ")";
    }
    add(head + "\n", 0);
    ui.lines.push_back(kNoNode);
    add("from " + (ui.map.empty() ? base_name(ui.elf) : base_name(ui.map)) + " (" + t.from + ")" + (ui.compared.empty() ? "" : ", compared with the build of " + base_name(ui.compared).substr(0, 15)) +
            (ui.filter.empty() ? "" : " \xC2\xB7 \"" + ui.filter + "\"") + (ui.by_name ? " \xC2\xB7 by name" : "") + "\n",
        4);
    ui.lines.push_back(kNoNode);
    // (Under a filter: the nodes whose name has it, and those above them, open.)
    std::vector<char> shown(t.nodes.size(), ui.filter.empty() ? 1 : 0);
    if (!ui.filter.empty()) {
        const std::string f = lower(ui.filter);
        for (u32 i = 1; i < t.nodes.size(); ++i)
            if (lower(t.nodes[i].name).find(f) != std::string::npos)
                for (u32 k = i; k != 0 && !shown[k]; k = t.nodes[k].parent) shown[k] = 1;
    }
    const bool cmp = !ui.compared.empty();
    std::function<void(u32, int)> walk = [&](u32 n, int depth) {
        const SizeNode& p = t.nodes[n];
        for (const u32 k : p.kids) {
            if (!shown[k]) continue;
            const SizeNode& x = t.nodes[k];
            const bool open = ui.filter.empty() ? ui.open.contains(k) : std::ranges::any_of(x.kids, [&](u32 c) { return shown[c] != 0; });
            std::string row(static_cast<size_t>(depth) * 2, ' ');
            row += x.kids.empty() ? "  " : open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ";
            const u8 st = x.kind == SizeNode::kDiscarded || x.kind == SizeNode::kFill || x.kind == SizeNode::kLoadCopy ? 4 : 0;
            add(row + x.name, st);
            add("  " + size_words(x.size), 0);
            if (const std::string s = share(x.size, p.size); !s.empty() && p.kind != SizeNode::kRoot) add("  " + s, 4);
            if (cmp) {
                const i64 g = static_cast<i64>(x.size) - std::max<i64>(x.before, 0);
                if (g != 0) add("  " + signed_words(g) + (x.before == 0 ? " (new)" : x.size == 0 ? " (gone)" : ""), 3);
            }
            add("\n", 0);
            ui.lines.push_back(k);
            if (x.kind == SizeNode::kObject && !x.why.empty() && open) {
                add(std::string(static_cast<size_t>(depth) * 2 + 4, ' ') + "pulled in by " + x.why + "\n", 4);
                ui.lines.push_back(k);
            }
            if (open) walk(k, depth + 1);
        }
    };
    walk(0, 0);
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), at, 0);
}

// The treemap of the zoomed node's children (two levels), on a worker.
void SizeFeature::paint() {
    SizeUi& ui = *sizeui_;
    if (!ui.tree || !ui.pic_doc || !panels_.tab_open(ui.pic_doc)) return;
    const TabLooks lk = panels_.tab_looks();
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    const std::string font_path = lk.font->path();
    const int font_index = lk.font->index();
    const float size = lk.font->px() / std::max(1.0f, lk.density);
    const float density = std::max(1.0f, lk.density);
    const std::vector<FontFile> fallbacks = font_fallbacks();
    std::shared_ptr<const SizeTree> tree = ui.tree;
    const u32 zoom = ui.zoom;
    const u64 gen = ++ui.gen;
    std::shared_ptr<SizeUi> keep = sizeui_;
    ++ui.busy;
    ui.threads.emplace_back([keep, tree, zoom, gen, pal, font_path, font_index, size, density, fallbacks](std::stop_token) {
        SizeUi::Done r;
        r.painted = true, r.gen = gen;
        DiagramFont font;
        font.open(font_path, font_index, fallbacks);
        const float W = 960, H = 600, top = size * 2.2f;
        Drawing dr;
        dr.w = W, dr.h = H + top;
        const SizeNode& z = tree->nodes[zoom];
        // (At the top, each region's own: their sum counts what is copied
        // from flash to RAM (.data) twice.)
        std::string head = zoom ? tree->path(zoom) + "  " + size_words(z.size) : std::string("Where the bytes are");
        if (!zoom)
            for (size_t k = 0; k < z.kids.size(); ++k) head += (k ? ", " : "  ") + tree->nodes[z.kids[k]].name + " " + size_words(tree->nodes[z.kids[k]].size);
        dr.text(head, 4, size * 1.4f, size, pal.of(kMdText), font, 0, true);
        static constexpr u8 kTints[] = {kMdSlice0, kMdSlice1, kMdSlice2, kMdSlice3, kMdAnsiBlue, kMdAnsiMagenta, kMdAnsiCyan, kMdAnsiGreen};
        size_t colour = 0;
        std::map<u32, u8> tint_of;  // (a first-level box's tint, its children's lighter)
        // (A label cut to fit, "…" at its end; "" where not even a letter does.)
        auto fit = [&](std::string t, float fs, float room, bool bold) {
            if (font.width(t, fs, bold) <= room) return t;
            while (!t.empty()) {
                do t.pop_back();
                while (!t.empty() && (static_cast<u8>(t.back()) & 0xC0) == 0x80);
                if (font.width(t + "\xE2\x80\xA6", fs, bold) <= room) return t.size() < 3 ? std::string() : t + "\xE2\x80\xA6";
            }
            return t;
        };
        // (An archive member by its own name: "libc_a-printf.o", not "libc_nano.a(libc_a-printf.o)".)
        auto shown = [](const std::string& name) {
            const size_t open = name.find('(');
            return open != std::string::npos && name.ends_with(")") && name.find(".a(") != std::string::npos ? name.substr(open + 1, name.size() - open - 2) : name;
        };
        for (const SizeBox& b : size_treemap(*tree, zoom, W, H, 2)) {
            const SizeNode& n = tree->nodes[b.node];
            if (b.level == 2 && tree->nodes[n.parent].kids.size() == 1) continue;  // (one box in one: nothing to say)
            u8 tint = kMdSlice0;
            if (b.level == 1) tint = tint_of[b.node] = kTints[colour++ % std::size(kTints)];
            else if (const auto it = tint_of.find(n.parent); it != tint_of.end()) tint = it->second;
            RasterPath p;
            p.rect(b.x + 1, b.y + top + 1, std::max(0.f, b.w - 2), std::max(0.f, b.h - 2), 2);
            dr.shape(std::move(p), pal.tone(tint, b.level == 1 ? 0.35f : 0.6f), pal.of(kMdBorder), 1);
            // (Its name and size where they fit: a box with boxes in it at its top, one with none in its middle.)
            const float fs = size * (b.level == 1 ? 0.95f : 0.8f), room = b.w - 10;
            if (room < fs || b.h < fs * 1.5f) continue;
            const std::string name = shown(n.name), sz = size_words(n.size);
            const bool nested = b.level == 1 && n.kids.size() > 1 && b.h > fs * 4;
            if (nested || b.h < fs * 3) {  // (one line: "name  size", the size left off where it does not fit)
                const float y = nested ? b.y + top + fs * 1.15f : b.y + top + b.h / 2 + fs * 0.35f;
                const std::string both = name + "  " + sz;
                dr.text(fit(font.width(both, fs, b.level == 1) <= room ? both : name, fs, room, b.level == 1), b.x + 5, y, fs, pal.of(kMdText), font, 0, b.level == 1);
            } else {
                const float y = b.y + top + b.h / 2 - fs * 0.25f;
                dr.text(fit(name, fs, room, b.level == 1), b.x + 5, y, fs, pal.of(kMdText), font, 0, b.level == 1);
                dr.text(fit(sz, fs, room, false), b.x + 5, y + fs * 1.3f, fs, pal.of(kMdText), font);
            }
        }
        const float scale = std::min({density, 4096 / std::max(1.0f, dr.w), 4096 / std::max(1.0f, dr.h)});
        RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
        diagram_paint(dr, scale, font, &img);
        std::vector<u8>& px = img.pixels();
        const float bg[3] = {pal.bg[0] * 255, pal.bg[1] * 255, pal.bg[2] * 255};
        for (size_t i = 0; i + 3 < px.size(); i += 4) {
            const float a = px[i + 3] / 255.f;
            for (int c = 0; c < 3; ++c) px[i + static_cast<size_t>(c)] = static_cast<u8>(std::min(255.f, px[i + static_cast<size_t>(c)] + bg[c] * (1 - a)));
            px[i + 3] = 255;
        }
        r.w = img.w(), r.h = img.h();
        r.rgba = std::move(px);
        std::lock_guard l(keep->mu);
        keep->done.push_back(std::move(r));
        post_wake(Wake::kSizes);
    });
}

// The tree's keys: Enter opens or shuts a node, and the treemap shows its
// children (one with none: its source, where the ELF says); Backspace
// shows its parent's in the treemap; s sorts by size or by name; / filters
// by name.
bool SizeFeature::key(const SDL_KeyboardEvent& k) {
    if (!sizeui_ || !sizeui_->doc || !panels_.tab_in_front(sizeui_->doc) || !sizeui_->tree) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (!panels_.view_keys()) return false;
    SizeUi& ui = *sizeui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 line = docs_.front_cursor_line();
    const u32 n = line < ui.lines.size() ? ui.lines[line] : kNoNode;
    auto line_of = [&](u32 node) {
        for (size_t i = 0; i < ui.lines.size(); ++i)
            if (ui.lines[i] == node) return static_cast<i64>(i);
        return static_cast<i64>(line);
    };
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        panels_.key_taken();
        if (n == kNoNode) return true;
        const SizeNode& x = ui.tree->nodes[n];
        if (!x.kids.empty()) {
            if (!ui.open.erase(n)) ui.open.insert(n), ui.zoom = n;
            else ui.zoom = x.parent;
            fill(line_of(n));
            paint();
            return true;
        }
        // (A leaf: where the ELF says its code or data is from.)
        if (ui.src && x.addr) {
            const std::vector<SourceFrame> f = ui.src->lookup(x.addr);
            if (!f.empty() && !f.back().path.empty() && f.back().line) {
                const std::string path = f.back().path;
                const u64 l = f.back().line - 1;
                if (docs_.open_file(path.c_str())) {
                    Doc& d = *docs_.front_doc();
                    if (d.loading) {
                        d.goto_line = l, d.goto_col = 0, d.goto_utf16 = false;
                    } else {
                        d.ed.move_to(d.ed.buf.line_start(std::min<u64>(l, d.ed.buf.line_count() - 1)), false);
                        docs_.cursor_shown();
                    }
                }
                return true;
            }
        }
        status_.notify(x.name + ": the ELF says nothing of where it is from");
        return true;
    }
    if (k.key == SDLK_BACKSPACE && !shift) {
        panels_.key_taken();
        if (ui.zoom != 0) {
            ui.zoom = ui.tree->nodes[ui.zoom].parent;
            paint();
        }
        return true;
    }
    if (k.key == SDLK_S && !shift) {
        panels_.key_taken();
        ui.by_name = !ui.by_name;
        size_sort(ui.tree.get(), ui.by_name, !ui.compared.empty());
        fill(n == kNoNode ? 0 : line_of(n));
        return true;
    }
    if (k.key == SDLK_SLASH) {
        panels_.key_taken();
        status_.ask("Filter the sizes by name (nothing: all)", ui.filter, [this](const std::string& typed) {
            if (!sizeui_) return;
            sizeui_->filter = typed;
            fill(0);
        });
        return true;
    }
    return false;
}

bool SizeFeature::symbol(const std::string& raw, const std::string& nice, std::string* place, std::string* why, std::string* region) {
    if (!sizeui_ || !sizeui_->tree) return false;
    const SizeTree& t = *sizeui_->tree;
    for (u32 n = 0; n < t.nodes.size(); ++n) {
        const SizeNode& x = t.nodes[n];
        if (x.kind != SizeNode::kSymbol || (x.name != raw && x.name != nice && demangled(x.name) != nice)) continue;
        *place = n ? t.path(x.parent) : std::string();
        why->clear();
        region->clear();
        for (u32 up = x.parent; up; up = t.nodes[up].parent) {
            const SizeNode& a = t.nodes[up];
            if (why->empty() && !a.why.empty()) *why = a.why;
            if (a.kind == SizeNode::kRegion)
                for (const SizeRegion& r : t.regions)
                    if (r.name == a.name && r.length) {
                        char b[96];
                        std::snprintf(b, sizeof b, "%s %.0f%% full (%llu of %llu bytes)", r.name.c_str(), 100.0 * static_cast<double>(r.used) / static_cast<double>(r.length),
                                      static_cast<unsigned long long>(r.used), static_cast<unsigned long long>(r.length));
                        *region = b;
                    }
        }
        return true;
    }
    return false;
}

std::string SizeFeature::dump() {
    if (!sizeui_ || !sizeui_->doc) return "no sizes";
    if (!panels_.tab_open(sizeui_->doc)) return "no sizes";
    std::string out = panels_.tab_text(sizeui_->doc);
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

std::string SizeFeature::treemap_dump() {
    if (!sizeui_ || !sizeui_->tree) return "no treemap";
    const SizeTree& t = *sizeui_->tree;
    std::string out = sizeui_->zoom ? t.path(sizeui_->zoom) : std::string("all");
    for (const SizeBox& b : size_treemap(t, sizeui_->zoom, 1200, 750, 1)) {
        char s[96];
        std::snprintf(s, sizeof s, " | %s %.0fx%.0f", t.nodes[b.node].name.c_str(), b.w, b.h);
        out += s;
    }
    return out;
}

}  // namespace blit
