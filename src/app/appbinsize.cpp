// "Show where the bytes are" and "Compare the sizes with an earlier
// build…": a board's firmware in the binary inspector's Size tab
// (bininspect.hpp), read with the linker's map beside it. Each time it is
// shown the map is kept in the project's sizes/<run configuration>/ (the
// last ten that differ), so that a later build can be set against it, and
// its numbers are kept at the commit (runfeed.hpp).
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>

#include "addrsrc.hpp"
#include "appbinary.hpp"
#include "bininspect.hpp"
#include "build.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostMap = u64{1} << 30;

std::string config_dir(const std::string& root, const std::string& config) {
    std::string c = config.empty() ? std::string("firmware") : config;
    for (char& ch : c)
        if (ch == '/' || ch == '\\' || ch == ' ') ch = '_';
    return project_state(root, "sizes") + "/" + c;
}

std::vector<std::string> kept_in(const std::string& dir) {
    std::vector<std::string> kept;
    for (const FsEntry& f : fs_list(dir))
        if (!f.dir && f.name.ends_with(".map")) kept.push_back(f.name);
    std::ranges::sort(kept);
    return kept;
}

// A map kept, where it differs from the last kept: its own copy, named by
// when it was made (20261203-142233-01.map: a second in the same second -02).
void keep_map(const std::string& dir, const std::string& text) {
    std::string err, last;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    std::vector<std::string> kept = kept_in(dir);
    if (kept.empty() || !fs_read(dir + "/" + kept.back(), &last, kMostMap) || last != text) {
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&now));
        std::string name;
        for (int k = 1; name.empty() || fs_kind(dir + "/" + name) != 0; ++k) {
            char seq[16];
            std::snprintf(seq, sizeof seq, "-%02d", k);
            name = std::string(stamp) + seq + ".map";
        }
        (void)fs_write(dir + "/" + name, text, &err);  // (kept for comparing later: the sizes are shown either way)
        kept.push_back(name);
        std::ranges::sort(kept);
    }
    for (; kept.size() > 10; kept.erase(kept.begin())) ::remove((dir + "/" + kept.front()).c_str());
}

}  // namespace

// The board's ELF and map; `before`, a map kept from an earlier build,
// compared with.
void BinaryFeature::sizes(const std::string& before) {
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    const std::string root = workspace_.build_root();
    std::string elf = c ? c->elf(root) : std::string();
    // (An inspector in front, of another file than the board's: its sizes.)
    std::string shown;
    if (BinView* const v = front_view(&shown); v && before.empty() && (elf.empty() || shown != elf)) return v->show("Size");
    if (!elf.empty() && fs_kind(elf) == 1) return sizes_read(elf, bin_map_beside(elf), before, root.empty() || is_remote(root) ? std::string() : config_dir(root, c->name));
    if (!before.empty()) return;
    // (The board's ELF, named, not built yet: said, not a file asked for.)
    if (!elf.empty() && c->board.set) {
        return status_.notify((elf.starts_with(root + "/") ? elf.substr(root.size() + 1) : elf) + " (" + c->name + "'s firmware) is not built yet: Build makes it", 1);
    }
    status_.ask_file("Where the bytes are: the program, library or linker's map", {}, [this](const std::string& typed) {
        if (typed.empty()) return;
        const std::string p = typed[0] == '/' ? typed : workspace_.build_root() + "/" + typed;
        // (An ELF chosen: the linker's map beside it read with it, for its regions' names and sizes.)
        sizes_read(p, p.ends_with(".map") ? p : bin_map_beside(p), {}, {});
    });
}

void BinaryFeature::sizes_read(const std::string& elf, const std::string& map, const std::string& before, const std::string& keep_in) {
    // (A build's own sizes, not an earlier one's: its numbers kept at the commit.)
    const std::string proj = before.empty() && !keep_in.empty() ? feed_root(workspace_.build_root(), workspace_.open_folder()) : std::string();
    open(elf, [this, map, before, keep_in, proj](BinView& v) {
        BinTab* const tab = v.tab("Size");
        if (!tab) return v.show("Size");  // (which says why not)
        auto* const size = static_cast<BinSizeTab*>(tab);
        size->expect();
        v.show("Size");
        v.host.work([this, size, name = v.name, file = v.file, map, before, keep_in, proj](std::stop_token stop) -> std::function<void()> {
            const auto t = std::make_shared<SizeTree>();
            std::string why, text, wrong;
            if (!map.empty() && fs_read_whole(map, &text, &why, kMostMap, stop)) {
                if (!size_from_map(text, file->elf.get(), t.get(), &why)) wrong = std::string(path_base(map)) + ": " + why;
            } else if (!bin_sizes(*file, t.get(), &why)) {
                wrong = name + ": " + why;
            }
            std::string old, compared;
            // (Read before this build's is kept, which can put the oldest away.)
            const bool had = !before.empty() && fs_read(before, &old, kMostMap);
            if (wrong.empty() && !keep_in.empty() && !text.empty()) keep_map(keep_in, text);
            if (wrong.empty() && !before.empty()) {
                SizeTree b;
                compared = "the build of " + std::string(path_base(before)).substr(0, 15);
                if (had && size_from_map(old, file->elf.get(), &b, &why)) size_compare(t.get(), b);
                else wrong = std::string(path_base(before)) + ": " + (why.empty() ? std::string("it could not be read") : why);
            }
            if (!wrong.empty())
                return [this, size, wrong] {
                    size->failed(wrong);
                    status_.notify(wrong, 1);
                };
            size_sort(t.get(), false, !before.empty());
            if (!proj.empty()) feed_keep_metrics(proj, size_metrics(*t));
            return [this, size, t, compared, from = text.empty() ? name : std::string(path_base(map))] {
                sizes_ = t;
                size->put({t, from, compared});
            };
        });
    });
}

// "Compare the sizes with an earlier build…": the maps kept for the board, newest first.
void BinaryFeature::sizes_pick() {
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("No folder of a project here to have kept its builds' sizes", 1);
    const std::string dir = config_dir(root, c ? c->name : std::string()), elf = c ? c->elf(root) : std::string();
    tasks_.job([this, dir, elf](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> kept = kept_in(dir);
        std::ranges::reverse(kept);
        // (This build's own, if it was shown: not one to compare it with.)
        std::string now, was, why;
        if (const std::string map = elf.empty() || kept.empty() ? std::string() : bin_map_beside(elf); !map.empty() && fs_read_whole(map, &now, &why, kMostMap, stop))
            std::erase_if(kept, [&](const std::string& k) {
                std::error_code e;
                return std::filesystem::file_size(dir + "/" + k, e) == now.size() && !e && fs_read_whole(dir + "/" + k, &was, &why, kMostMap, stop) && was == now;
            });
        return [this, dir, kept = std::move(kept)] { sizes_choose(dir, kept); };
    });
}

void BinaryFeature::sizes_choose(const std::string& dir, const std::vector<std::string>& kept) {
    if (kept.empty()) return status_.notify("No earlier build's sizes kept yet: each \"Show where the bytes are\" keeps one (" + dir + ")", 1);
    std::vector<std::string> rows;
    for (const std::string& k : kept) {
        const std::string s = k.substr(0, k.size() - 4);  // (20261203-142233-01)
        const std::string seq = s.size() == 18 && s.substr(15) != "-01" ? " (" + std::to_string(std::atoi(s.c_str() + 16)) + ")" : std::string();
        rows.push_back(s.size() >= 15 ? s.substr(0, 4) + "-" + s.substr(4, 2) + "-" + s.substr(6, 2) + " " + s.substr(9, 2) + ":" + s.substr(11, 2) + ":" + s.substr(13, 2) + seq : s);
    }
    status_.choose("Compare the sizes with the build of", std::move(rows), [this, dir, kept](int i) {
        if (i >= 0 && static_cast<size_t>(i) < kept.size()) sizes(dir + "/" + kept[static_cast<size_t>(i)]);
    });
}

bool BinaryFeature::symbol(const std::string& raw, const std::string& nice, std::string* place, std::string* why, std::string* region, double* full) {
    if (!sizes_) return false;
    const SizeTree& t = *sizes_;
    for (u32 n = 0; n < t.nodes.size(); ++n) {
        const SizeNode& x = t.nodes[n];
        if (x.kind != SizeNode::kSymbol || (x.name != raw && x.name != nice && demangled(x.name) != nice)) continue;
        *place = n ? t.path(x.parent) : std::string();
        why->clear(), region->clear(), *full = 0;
        for (u32 up = x.parent; up; up = t.nodes[up].parent) {
            const SizeNode& a = t.nodes[up];
            if (why->empty() && !a.why.empty()) *why = a.why;
            if (a.kind == SizeNode::kRegion)
                for (const SizeRegion& r : t.regions)
                    if (r.name == a.name && r.length) {
                        *full = static_cast<double>(r.used) / static_cast<double>(r.length);
                        char b[96];
                        std::snprintf(b, sizeof b, "%s %.0f%% full (%llu of %llu bytes)", r.name.c_str(), 100.0 * *full,
                                      static_cast<unsigned long long>(r.used), static_cast<unsigned long long>(r.length));
                        *region = b;
                    }
        }
        return true;
    }
    return false;
}

}  // namespace blit
