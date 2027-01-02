// "Save the waves as CSV or a picture…" and "Copy the waves as a table": appwavesave.hpp.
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
    status_.ask("Save the waves as (.csv: a line a change, .svg, .png)", start + "-waves.csv", [this, dump, id = front->id](const std::string& typed) -> std::string {
        Doc* const d = docs_.find_doc(id);
        if (typed.empty() || !d || !d->wave) return {};
        std::string path = full_path(typed);
        const bool picture = path.ends_with(".svg") || path.ends_with(".png");
        if (!picture && !path.ends_with(".csv")) path += ".csv";
        auto e = std::make_shared<WaveExport>();
        std::string why;
        if (!WaveTabs::to_export(*d->wave, e.get(), &why)) return status_.notify(why, 1), std::string();
        if (!is_remote(dump) && path == full_path(dump)) return "That is the dump itself: choose another name";
        const auto w = std::make_shared<FileWrite>(path, "the waves saved");
        if (!writes_.write_ask(*w, &why)) return why;
        if (picture) return diagrams_.save_drawing(w, [e](const DiagramStyle& st, Drawing* out, std::string*) { return wave_export_draw(*e, st, out); }), std::string();
        tasks_.job([this, e, w, path, refuse = status_.ask_again()](std::stop_token stop) -> std::function<void()> {
            constexpr u64 kMostLines = 2'000'000;
            std::string text, no;
            const bool made = wave_export_csv(*e, kMostLines, stop, &text, &no);
            const auto lines = std::ranges::count(text, '\n') - 1;
            if (made && !w->put(std::move(text), &no) && no.empty()) no = "it could not be written";
            return [this, w, path, no, lines, refuse, n = e->signals()] {
                if (!no.empty()) return refuse("Not saved: " + no);
                writes_.write_kept(std::move(*w));
                status_.notify("Saved " + std::string(path_base(path)) + ": " + std::to_string(n) + (n == 1 ? " signal, " : " signals, ") + std::to_string(lines) + (lines == 1 ? " line" : " lines"), 0, path);
            };
        });
        return {};
    });
}

void WaveSaveFeature::copy_table() {
    const Doc* const front = docs_.front_doc();
    if (!front || !front->wave) return status_.notify("The tab in front shows no waves");
    auto e = std::make_shared<WaveExport>();
    if (std::string why; !WaveTabs::to_export(*front->wave, e.get(), &why)) return status_.notify(why, 1);
    tasks_.job([this, e](std::stop_token stop) -> std::function<void()> {
        constexpr u64 kMostLines = 100'000;
        std::string text, clock, no;
        if (!wave_export_table(*e, kMostLines, stop, &text, &clock, &no)) return [this, no] { status_.notify("Not copied: " + no, 1); };
        const size_t n = e->signals() - (clock.empty() ? 0 : 1);
        const auto lines = std::ranges::count(text, '\n') - 1;
        return [this, text = std::move(text), clock, n, lines] {
            input_.clip_put(text);
            status_.notify("Copied " + std::to_string(n) + (n == 1 ? " signal" : " signals") + " as a table: " + std::to_string(lines) + (lines == 1 ? " line" : " lines") +
                           (clock.empty() ? ", one a change" : ", one a rise of " + clock));
        };
    });
}

}  // namespace blit
