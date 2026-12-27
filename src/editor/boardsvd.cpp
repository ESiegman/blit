// Which SVD describes a board's chip. See boardsvd.hpp.
#include "boardsvd.hpp"

#include "esptools.hpp"
#include "fsio.hpp"
#include "packs.hpp"
#include "remote.hpp"
#include "svd.hpp"

namespace blit {

BoardSvd board_svd_of(const std::string& root, const Board& board) { return {path_in(root, board.svd), board.chip, board.svd_no_read}; }

std::string pack_svd(const std::string& chip) {
    if (chip.empty()) return {};
    const std::string dir = cache_dir() + "/docs/packs";
    for (const FsEntry& e : fs_list(dir)) {
        if (!e.dir) continue;
        const std::string pdsc = dir + "/" + e.name + "/" + e.name + ".pdsc";
        std::string xml;
        std::vector<PackDevice> devices;
        std::string why;
        if (!fs_read(pdsc, &xml, 256u << 20) || !pack_pdsc_read(xml, &devices, &why)) continue;
        const PackDevice* d = pack_device(devices, chip);
        if (!d || d->svd.empty()) continue;
        const std::string svd = dir + "/" + e.name + "/" + d->svd;
        if (fs_kind(svd) == 1) return svd;
    }
    return esp_svd(chip);  // (Arm's index has no pack of Espressif's: its chips are not Arm's)
}

std::string board_svd_file(const BoardSvd& of) { return of.file.empty() ? pack_svd(of.chip) : of.file; }

bool board_svd_read(const std::string& file, const std::vector<std::string>& no_read, Svd* out, std::string* why, const std::stop_token& stop) {
    std::string text, said;
    if (!fs_read_whole(file, &text, &said, 128u << 20, stop) || !svd_read(text, out, &said)) return *why = file + ": " + said, false;
    if (!no_read.empty()) svd_mark_reads_change(out, no_read);  // (the board's own: run.json's svd.no_read)
    return true;
}

}  // namespace blit
