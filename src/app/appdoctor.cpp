// "Show the toolchains and PATH": toolchains.hpp's report, made on a
// worker (each program found is run to say its version) and shown in a
// tab of text, the project's build folders' compilers with it. A program
// that is absent and that blit can install (install.hpp) has an Install
// after its line.
#include "appdoctor.hpp"

#include <algorithm>

#include "doc.hpp"
#include "install.hpp"
#include "look.hpp"
#include "paths.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr std::string_view kInstallButton = "[Install]";

}  // namespace

ToolchainReport doctor_report(const std::string& root) {
    InstallHost here;
    here.managers = install_managers_here();
    return toolchain_report(root, tool_run, [&](const std::string& name) { return install_ways(name, here); });
}

void DoctorFeature::toolchains_show() {
    if (asking_) return;
    asking_ = true;
    status_.notify("Asking the toolchains their versions\xE2\x80\xA6");
    const std::string root = workspace_.work_root();
    tasks_.job([this, root](std::stop_token) -> std::function<void()> {
        std::string text = "The compilers, debuggers and build tools that programs blit starts would run (PATH as blit has it), each with its version and "
                           "the copies PATH hides behind it; those that are absent (Enter on one installs it, where blit can); versions that should agree "
                           "and do not; and what PATH's and the library paths' folders hide of each other. blit --doctor prints the same.\n\n";
        const u64 head = static_cast<u64>(std::ranges::count(text, '\n'));
        const ToolchainReport r = doctor_report(root);
        std::vector<size_t> at;
        text += toolchain_text(r, 12, &at);
        std::vector<std::pair<u64, std::string>> absent;
        for (size_t i = 0; i < r.absent.size(); ++i)
            if (r.absent[i].installs) absent.emplace_back(head + at[i], r.absent[i].name);
        return [this, text = std::move(text), absent = std::move(absent)]() mutable {
            asking_ = false;
            status_.unnotify("Asking the toolchains their versions\xE2\x80\xA6");
            layout_.text_tab("Toolchains and PATH", text);
            const Doc* const d = docs_.front_doc();
            tab_ = d->id, absent_ = std::move(absent);
            button_col_ = absent_.empty() ? 0 : d->ed.col_between(d->ed.buf.line_start(absent_[0].first), d->ed.line_end(absent_[0].first)) + 2;
        };
    });
}

void DoctorFeature::marks(FrameDesc& fd, Font& font) {
    if (absent_.empty()) return;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        if (g.doc != tab_ || !docs_.find_doc(tab_)) continue;
        if (font_ != font.generation()) {
            TextBox box;
            box.resize(width_of(kInstallButton), 1);
            box.put(font, 0, 0, kInstallButton, ink::kAccentStrong.ink, ink::kAccentStrong.style);
            font_ = font.generation(), cells_ = std::move(box.cells);
        }
        std::vector<GridNote>& all = notes_on_[vi];
        all.assign(g.notes.begin(), g.notes.end());
        for (const auto& [line, name] : absent_)
            if (line >= g.top_line && line < g.bottom()) all.push_back({line, button_col_, cells_.data(), static_cast<u32>(cells_.size())});
        g.notes = all;
    }
}

bool DoctorFeature::install(u64 line) {
    const auto it = std::ranges::find(absent_, line, &std::pair<u64, std::string>::first);
    if (it == absent_.end()) return false;
    if (program_on_path(it->second).empty()) status_.install_offer(it->second, "");
    else toolchains_show();  // (installed since: the report again)
    return true;
}

bool DoctorFeature::click(const SDL_MouseButtonEvent& b) {
    const Doc* const d = docs_.front_doc();
    if (b.button != SDL_BUTTON_LEFT || absent_.empty() || !d || d->id != tab_) return false;
    const int px = static_cast<int>(b.x * frame_.density()), py = static_cast<int>(b.y * frame_.density());
    const auto& split = frame_.front_split();
    if (py < split.text_y || py >= split.y1 || px < split.text_x || px >= split.x1) return false;
    u64 line = 0;
    u32 col = 0;
    frame_.point_line_col(b.x, b.y, &line, &col);
    return col >= button_col_ && col < button_col_ + width_of(kInstallButton) && install(line);
}

bool DoctorFeature::key(const SDL_KeyboardEvent& k) {
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    const Doc* const d = docs_.front_doc();
    return d && d->id == tab_ && install(d->ed.buf.line_of(d->ed.cursor()));
}

}  // namespace blit
