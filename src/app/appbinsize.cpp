// "Show where the bytes are": a board's firmware in the binary inspector's
// Size tab (bininspect.hpp), read with the linker's map beside it. Each time
// it is shown the build is kept, as one that blit ran is (appbinearlier.cpp),
// so that a later one can be set against it, and its numbers are kept at
// the commit (runfeed.hpp).
#include <cstdio>

#include "addrsrc.hpp"
#include "appbinary.hpp"
#include "bininspect.hpp"
#include "build.hpp"
#include "config.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostMap = u64{1} << 30;

}  // namespace

// The board's ELF and map.
void BinaryFeature::sizes() {
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.run_config();
    const std::string root = workspace_.build_root();
    std::string elf = c ? c->elf(root) : std::string();
    // (An inspector in front, of another file than the board's: its sizes.)
    std::string shown;
    if (BinView* const v = front_view(&shown); v && (elf.empty() || shown != elf)) return v->show("Size");
    if (!elf.empty() && fs_kind(elf) == 1) return sizes_read(elf, bin_map_beside(elf), root.empty() || is_remote(root) ? std::string() : root);
    // (The board's ELF, named, not built yet: said, not a file asked for.)
    if (!elf.empty() && c->board.set) {
        return status_.notify((elf.starts_with(root + "/") ? elf.substr(root.size() + 1) : elf) + " (" + c->name + "'s firmware) is not built yet: Build makes it", 1);
    }
    status_.ask_file("Where the bytes are: the program, library or linker's map", {}, [this](const std::string& typed) {
        if (typed.empty()) return;
        const std::string p = typed_path(workspace_.build_root(), typed);
        // (An ELF chosen: the linker's map beside it read with it, for its regions' names and sizes.)
        sizes_read(p, p.ends_with(".map") ? p : bin_map_beside(p), {});
    });
}

void BinaryFeature::sizes_read(const std::string& elf, const std::string& map, const std::string& keep_in) {
    const std::string proj = !keep_in.empty() ? feed_root(workspace_.build_root(), workspace_.open_folder()) : std::string();
    open(elf, [this, elf, map, keep_in, proj, limit = static_cast<u64>(workspace_.config().kept_mb) << 20](BinView& v) {
        BinTab* const tab = v.tab("Size");
        if (!tab) return v.show("Size");  // (which says why not)
        auto* const size = static_cast<BinSizeTab*>(tab);
        size->expect();
        v.show("Size");
        v.host.work([this, size, name = v.name, file = v.file, elf, map, keep_in, proj, limit](std::stop_token stop) -> std::function<void()> {
            const auto t = std::make_shared<SizeTree>();
            std::string why, text, wrong;
            if (!map.empty() && fs_read_whole(map, &text, &why, kMostMap, stop)) {
                if (!size_from_map(text, file->elf.get(), t.get(), &why)) wrong = std::string(path_base(map)) + ": " + why;
            } else if (!bin_sizes(*file, t.get(), &why)) {
                wrong = name + ": " + why;
            }
            if (!wrong.empty())
                return [this, size, wrong] {
                    size->failed(wrong);
                    status_.notify(wrong, 1);
                };
            size_sort(t.get(), false, false);
            const std::string lost = keep_in.empty() ? std::string() : keep_shown(keep_in, elf, limit, stop);
            if (!proj.empty()) feed_keep_metrics(proj, size_metrics(*t));
            return [this, size, t, keep_in, lost, from = text.empty() ? name : std::string(path_base(map))] {
                sizes_ = t;
                if (!keep_in.empty()) not_kept_ = {keep_in, lost};
                size->put({t, from, {}});
            };
        });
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
