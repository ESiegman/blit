// "Find the pack for this chip…" (milestone 12, packs.hpp): Arm's index of
// CMSIS-Packs (docs.packs: another, a mirror or a test's stand-in) fetched
// when asked for and kept a day; the pack chosen (its name guessed from
// the chip: the board's of the run configuration the Run button runs, else
// asked); its description fetched, the chip's device found in it; then the
// pack fetched and its books and SVD file taken out of it, and the books
// that are web addresses fetched, into blit's cache, whose packs folder the
// document library reads. The SVD becomes the board's board.svd. Nothing
// is fetched but on this command.
#include <memory>
#include <sys/stat.h>

#include <cctype>
#include <ctime>
#include <map>

#include "apppacks.hpp"
#include "build.hpp"
#include "config.hpp"
#include "netlog.hpp"
#include "doclib.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "packs.hpp"
#include "probes.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr const char* kIndex = "https://www.keil.com/pack/index.pidx";

std::string packs_dir() { return cache_dir() + "/docs/packs"; }

// What a web address's file is kept under: its own, whatever its last part.
std::string url_key(const std::string& url) { return std::to_string(std::hash<std::string>{}(url)); }

std::string index_file(const std::string& url) { return packs_dir() + "/index-" + url_key(url) + ".pidx"; }

// A command run (curl's), or why it failed; on a worker thread.
bool run_sh(const std::string& script, const std::stop_token& stop, std::string* why, u32 timeout_ms = 1'800'000) {
    EngineSpec es;
    es.argv = {"/bin/sh", "-c", script};
    es.timeout_ms = timeout_ms;
    const EngineSaid said = engine_say(std::move(es), stop);
    if (said.well()) return true;
    *why = !said.exit.started ? said.exit.error : said.err.empty() ? "curl failed" : said.err.substr(0, said.err.find('\n'));
    return false;
}

// A web address's file into `to` (written whole, or not at all).
bool fetch(const std::string& url, const std::string& to, const std::stop_token& stop, std::string* why) {
    std::string err;
    (void)fs_mkdirs(parent_of(to), &err);  // (what is made in it says if this failed)
    const std::string part = to + ".part";
    net_log("chip pack", url);
    if (!run_sh("curl -fsSL --max-time 1800 -A blit -o " + sh_word(part) + " --url " + sh_word(url) + " && mv -f " + sh_word(part) + " " + sh_word(to), stop, why)) {
        ::remove(part.c_str());
        *why = url + ": " + *why;
        return false;
    }
    return true;
}

// The start of a pack's name a chip's suggests (STM32F4 for STM32F407VGT6):
// its letters, its digits, and its next letter and digit.
std::string guess(const std::string& chip) {
    size_t i = 0;
    while (i < chip.size() && std::isalpha(static_cast<unsigned char>(chip[i]))) ++i;
    while (i < chip.size() && std::isdigit(static_cast<unsigned char>(chip[i]))) ++i;
    if (i < chip.size() && std::isalpha(static_cast<unsigned char>(chip[i]))) ++i;
    if (i < chip.size() && std::isdigit(static_cast<unsigned char>(chip[i]))) ++i;
    return chip.substr(0, i);
}

// The run configuration whose board is meant: the Run button's, else the
// folder's first (its name, and its board's chip).
std::pair<std::string, std::string> meant_board(const BuildTask* run, const std::string& root) {
    if (run) return {run->name, run->board.chip};
    std::string problem;
    if (root.empty() || is_remote(root)) return {};
    const std::vector<BuildTask> all = read_run_configs(root, &problem);
    return all.empty() ? std::pair<std::string, std::string>{} : std::pair{all.front().name, all.front().board.chip};
}

}  // namespace

struct PacksFeature::PackJob {
    std::string chip, root, config;
    PackRef pack;
    std::string why, device, svd;
    std::vector<std::string> books;
};

// The command: the chip, then the index.
void PacksFeature::find() {
    const std::string chip = meant_board(build_.run_config(), workspace_.build_root()).second;
    if (!chip.empty()) return index(chip);
    status_.ask("Find the pack for the chip", {}, [this](const std::string& typed) {
        if (!typed.empty()) index(typed);
    });
}

void PacksFeature::index(const std::string& chip) {
    if (busy_) return status_.notify("A pack is being fetched already", 1);
    const std::string url = index_url(), index = index_file(url);
    if (const i64 when = file_stamp(index) / 1'000'000'000; when > 0 && static_cast<i64>(std::time(nullptr)) - when < 24 * 3600) return list(chip);
    busy_ = true;
    status_.notify("Fetching the index of packs\xE2\x80\xA6");
    tasks_.job([this, chip, url, index](std::stop_token stop) -> std::function<void()> {
        std::string why;
        fetch(url, index, stop, &why);
        return [this, chip, why] {
            busy_ = false;
            status_.unnotify("Fetching the index of packs\xE2\x80\xA6");
            if (!why.empty()) return status_.notify("The index of packs could not be fetched: " + why, 1);
            list(chip);
        };
    });
}

std::string PacksFeature::index_url() const { return workspace_.config().docs_packs.empty() ? std::string(kIndex) : workspace_.config().docs_packs; }

// The index's packs to choose from, those like the chip's name first.
void PacksFeature::list(const std::string& chip) {
    std::string xml, why;
    std::vector<PackRef> refs;
    const std::string index = index_file(index_url());
    if (!fs_read(index, &xml, 64u << 20) || !pack_index_read(xml, &refs, &why)) {
        ::remove(index.c_str());  // (not an index, as a proxy's page is not: fetched again the next time)
        return status_.notify("The index of packs could not be read" + (why.empty() ? "" : ": " + why), 1);
    }
    std::vector<std::string> rows;
    for (const PackRef& r : refs) rows.push_back(r.vendor + "." + r.name + "   " + r.version);
    const std::string root = workspace_.build_root(), config = meant_board(build_.run_config(), root).first;
    status_.choose(
        "Pack for " + chip, std::move(rows),
        [this, refs, chip, root, config](int i) {
            if (i >= 0 && static_cast<size_t>(i) < refs.size()) take(refs[static_cast<size_t>(i)], chip, root, config);
        },
        guess(chip));
}

// The pack chosen: its description, the chip's device in it, the pack, its
// books and SVD; on a worker.
void PacksFeature::take(const PackRef& ref, const std::string& chip, const std::string& root, const std::string& config) {
    if (busy_) return status_.notify("A pack is being fetched already", 1);
    auto j = std::make_shared<PackJob>();
    j->pack = ref, j->chip = chip, j->root = root, j->config = config;
    busy_ = true;
    status_.notify("Fetching " + ref.vendor + "." + ref.name + "\xE2\x80\xA6");
    tasks_.job([this, j](std::stop_token stop) -> std::function<void()> {
        const PackRef& r = j->pack;
        const std::string dir = packs_dir() + "/" + r.vendor + "." + r.name;
        std::string why, xml;
        std::vector<PackDevice> devices;
        const PackDevice* d = nullptr;
        if (!fetch(r.pdsc(), dir + "/" + r.vendor + "." + r.name + ".pdsc", stop, &why)) {
        } else if (!fs_read(dir + "/" + r.vendor + "." + r.name + ".pdsc", &xml, 256u << 20) || !pack_pdsc_read(xml, &devices, &why)) {
            why = r.vendor + "." + r.name + ".pdsc: " + (why.empty() ? "it could not be read" : why);
        } else if (!(d = pack_device(devices, j->chip))) {
            why = "No " + j->chip + " in " + r.vendor + "." + r.name;
        } else {
            j->device = d->name;
            // (The files in the pack: its books that are not web addresses, and the SVD.)
            std::vector<std::string> inside;
            for (const PackBook& b : d->books)
                if (!b.web()) inside.push_back(b.name);
            if (!d->svd.empty()) inside.push_back(d->svd);
            if (!inside.empty()) {
                const std::string file = dir + "/" + r.vendor + "." + r.name + "." + r.version + ".pack";
                std::string zip;
                std::map<std::string, std::string> got;
                if (!fetch(r.pack(), file, stop, &why)) {
                } else if (!fs_read(file, &zip, u64{4} << 30) || !pack_extract(std::move(zip), inside, &got, &why)) {
                    why = r.vendor + "." + r.name + "." + r.version + ".pack: " + (why.empty() ? "it could not be read" : why);
                } else {
                    for (auto& [name, bytes] : got) {
                        std::string err;
                        const std::string to = dir + "/" + name;
                        (void)fs_mkdirs(parent_of(to), &err);  // (what is made in it says if this failed)
                        if (!fs_write(to, bytes, &err)) {
                            why = "Cannot write " + to + ": " + err;
                            break;
                        }
                        if (name == d->svd) j->svd = to;
                        else j->books.push_back(to);
                    }
                }
                ::remove(file.c_str());  // (the pack itself is not kept: what was wanted of it is)
            }
            for (const PackBook& b : d->books) {
                if (!why.empty()) break;
                if (!b.web()) continue;
                std::string leaf = b.name.substr(b.name.rfind('/') + 1);
                leaf = leaf.substr(0, leaf.find_first_of("?#"));
                if (leaf.empty()) continue;
                if (!leaf.ends_with(".pdf") && !leaf.ends_with(".PDF")) leaf += ".pdf";
                // (In a folder of its address's: two chips' books may be named alike.)
                const std::string to = dir + "/books/" + url_key(b.name) + "/" + leaf;
                if (fs_kind(to) != 1 && !fetch(b.name, to, stop, &why)) continue;
                ::remove((dir + "/books/" + leaf).c_str());  // (where blit kept it before: one of them)
                j->books.push_back(to);
            }
        }
        j->why = why;
        return [this, j] {
            busy_ = false;
            taken(*j);
        };
    });
}

// A pack has come, or has not.
void PacksFeature::taken(const PackJob& j) {
    status_.unnotify("Fetching " + j.pack.vendor + "." + j.pack.name + "\xE2\x80\xA6");
    if (!j.why.empty()) return status_.notify(j.why, 1);
    std::string said = j.pack.vendor + "." + j.pack.name + ": " + j.device + ", " + std::to_string(j.books.size()) + (j.books.size() == 1 ? " book" : " books") + " in the document library";
    // (Its SVD: the board's, in the run configuration the Run button runs.)
    if (!j.svd.empty() && !j.root.empty() && !j.config.empty() && !is_remote(j.root)) {
        const std::string path = j.root + "/" + kRunConfigs;
        std::string text, why;
        if (fs_read(path, &text) && board_set_text(text, j.config, "svd", j.svd, &why) && fs_write(path, text, &why)) {
            said += "; " + j.config + "'s board.svd: " + j.svd.substr(j.svd.rfind('/') + 1);
            build_.build_changed();
        } else {
            said += "; its SVD (" + j.svd + ") could not be given to " + j.config + (why.empty() ? "" : ": " + why);
        }
    } else if (!j.svd.empty()) {
        said += "; its SVD: " + j.svd;
    }
    debug_.chip_packs_changed();
    board_.library_sync(true);  // (read again: the packs' folder with it)
    status_.notify(said);
}

}  // namespace blit
