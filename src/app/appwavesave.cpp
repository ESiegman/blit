// "Save the waves as CSV or a picture…": appwavesave.hpp.
#include "appwavesave.hpp"

#include <algorithm>

#include "appdiagramview.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "waveexport.hpp"
#include "wavetabs.hpp"

namespace blit {

void WaveSaveFeature::save() {
    const Doc* const front = docs_.front_doc();
    if (!front || !front->wave) return status_.notify("The tab in front shows no waves");
    const std::string dump = WaveTabs::path(*front->wave);
    std::string start = is_remote(dump) ? workspace_.work_root() + "/" + std::string(path_base(dump)) : full_path(dump);
    if (const size_t dot = start.find_last_of('.'); dot != std::string::npos && dot > start.find_last_of('/') + 1) start.resize(dot);
    status_.ask("Save the waves as (.csv: a line a change, .svg, .png)", start + "-waves.csv", [this, dump, id = front->id](const std::string& typed) {
        Doc* const d = docs_.find_doc(id);
        if (typed.empty() || !d || !d->wave) return;
        std::string path = full_path(typed);
        const bool picture = path.ends_with(".svg") || path.ends_with(".png");
        if (!picture && !path.ends_with(".csv")) path += ".csv";
        auto e = std::make_shared<WaveExport>();
        std::string why;
        if (!WaveTabs::to_export(*d->wave, e.get(), &why)) return status_.notify(why, 1);
        if (fs_kind(path) == 2) return status_.notify(path + " is a folder", 1);
        if (!is_remote(dump) && path == full_path(dump)) return status_.notify("That is the dump itself: choose another name", 1);
        if (fs_kind(path) == 1 && !status_.confirm(std::string(path_base(path)) + " is there: write over it?", "Write over it")) return;
        if (picture) return diagrams_.save_drawing(path, [e](const DiagramStyle& st, Drawing* out, std::string*) { return wave_export_draw(*e, st, out); });
        tasks_.job([this, e, path](std::stop_token stop) -> std::function<void()> {
            constexpr u64 kMostLines = 2'000'000;
            std::string text, no;
            if (wave_export_csv(*e, kMostLines, stop, &text, &no) && !fs_write(path, text, &no) && no.empty()) no = "it could not be written";
            const auto lines = std::ranges::count(text, '\n') - 1;
            return [this, path, no, lines, n = e->signals()] {
                if (!no.empty()) return status_.notify("Not saved: " + no, 1);
                status_.notify("Saved " + std::string(path_base(path)) + ": " + std::to_string(n) + (n == 1 ? " signal, " : " signals, ") + std::to_string(lines) + (lines == 1 ? " line" : " lines"), 0, path);
            };
        });
    });
}

}  // namespace blit
