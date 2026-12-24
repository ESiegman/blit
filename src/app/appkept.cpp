// The terminals kept running: "Show the kept terminals". Every terminal
// here whose program outlives blit (termkeep.hpp), each asked how it is:
// those open in this window, those another blit has, and those that no
// blit has, which Enter joins and which end by themselves once they have
// been idle for terminal.keep_idle hours.
#include "appkept.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "common.hpp"
#include "doc.hpp"
#include "termkeep.hpp"
#include "termtabs.hpp"

namespace blit {

namespace {

std::string span(u64 s) {
    char b[48];
    if (s < 60) std::snprintf(b, sizeof b, "%u s", static_cast<unsigned>(s));
    else if (s < 3600) std::snprintf(b, sizeof b, "%u min", static_cast<unsigned>(s / 60));
    else if (s < 48 * 3600) std::snprintf(b, sizeof b, s / 60 % 60 ? "%u h %u min" : "%u h", static_cast<unsigned>(s / 3600), static_cast<unsigned>(s / 60 % 60));
    else std::snprintf(b, sizeof b, "%u days", static_cast<unsigned>(s / 86400));
    return b;
}

// A folder from ~, where it is in the home folder.
std::string home_short(const std::string& path) {
    const char* home = std::getenv("HOME");
    const std::string h = home ? home : "";
    if (h.size() < 2 || !path.starts_with(h) || (path.size() > h.size() && path[h.size()] != '/')) return path;
    return "~" + path.substr(h.size());
}

// A line of `text` a tab's row can have: no line ends, and not the whole of a script.
std::string one_line(std::string text) {
    for (char& c : text)
        if (static_cast<unsigned char>(c) < ' ') c = ' ';
    constexpr size_t kMost = 100;
    if (text.size() > kMost) {
        size_t n = kMost;
        while (n && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
        text = text.substr(0, n) + "\xE2\x80\xA6";
    }
    return text;
}

// A kept terminal, with what only the system knows of it.
struct Row {
    KeptInfo k;
    std::string what, dir;
    u64 tab = 0;  // here: its tab
};

std::string how(const Row& r) {
    const KeptInfo& k = r.k;
    std::string s;
    if (k.ended) s = (k.status == 0 ? "done" : "ended with code " + std::to_string(k.status)) + ", ran for " + span(k.ran_ms / 1000);
    else if (k.working()) s = k.shell() ? "running, its shell open for " + span(k.ran_ms / 1000) : "running for " + span(k.ran_ms / 1000);
    else s = "at its prompt";
    if (!k.joined && !k.working()) {
        const std::string left = span(k.idle_s > k.quiet_s ? k.idle_s - k.quiet_s : 0);
        if (k.idle_s) s += k.ended ? ", listed for " + left + " more" : ", ends in " + left;
    }
    return s;
}

}  // namespace

struct KeptTermsFeature::Ui {
    u64 tab = 0;
    std::vector<Row> rows;
    std::vector<size_t> lines;  // each line's row (SIZE_MAX: none)
    bool asking = false, again = false, asked = false;
};

KeptTermsFeature::Ui& KeptTermsFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

void KeptTermsFeature::open() {
    panels_.view_open(&ui().tab, "Kept terminals");
    fill();
    look();
}

bool KeptTermsFeature::settled() const { return !ui_ || !ui_->asking; }

void KeptTermsFeature::look() {
    Ui& u = ui();
    if (std::exchange(u.asking, true)) {
        u.again = true;
        return;
    }
    tasks_.job([this](std::stop_token) -> std::function<void()> {
        std::vector<Row> rows;
        for (KeptInfo& k : kept_list()) {
            Row r;
            r.dir = k.ended ? std::string() : TermTabs::process_folder(k.pid);
            if (r.dir.empty()) r.dir = k.cwd;
            r.what = !k.title.empty() ? k.title : k.command;
            if (r.what.empty()) r.what = k.ended ? std::string("shell") : TermTabs::process_words(k.front > 0 ? k.front : k.pid);
            r.what = one_line(std::move(r.what));
            r.k = std::move(k);
            rows.push_back(std::move(r));
        }
        return [this, rows = std::move(rows)]() mutable {
            Ui& ui = *ui_;
            ui.rows = std::move(rows);
            ui.asking = false, ui.asked = true;
            fill();
            if (std::exchange(ui.again, false)) look();
        };
    });
}

void KeptTermsFeature::fill() {
    Ui& u = ui();
    Doc* d = docs_.find_doc(u.tab);
    if (!d) return;
    const std::vector<std::pair<u64, std::string>> here = terms_.term_kept();
    for (Row& r : u.rows) {
        r.tab = 0;
        for (const auto& [tab, id] : here)
            if (id == r.k.id) r.tab = tab;
    }
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    u.lines.clear();
    auto line = [&](const std::string& t, u8 st, size_t row = SIZE_MAX) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += t + "\n";
        u.lines.push_back(row);
    };
    // (The names and the folders each in a column, as wide as the widest.)
    size_t names = 0, dirs = 0;
    auto cols = [](const std::string& s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; })); };
    for (const Row& r : u.rows) names = std::max(names, std::min<size_t>(cols(r.what), 48)), dirs = std::max(dirs, std::min<size_t>(cols(home_short(r.dir)), 48));
    auto group = [&](const char* head, auto&& in, const char* none) {
        bool any = false;
        for (size_t i = 0; i < u.rows.size(); ++i) {
            const Row& r = u.rows[i];
            if (!in(r)) continue;
            if (!any) line(head, 3);
            any = true;
            const std::string dir = one_line(home_short(r.dir));
            line("  " + r.what + std::string(names + 2 - std::min(names, cols(r.what)), ' ') + dir + std::string(dirs + 2 - std::min(dirs, cols(dir)), ' ') + how(r), 0, i);
        }
        if (!any && *none) line(head, 3), line(none, 4);
        if (any || *none) line("", 0);
    };
    group("Not open in any window", [](const Row& r) { return !r.k.joined && !r.tab; }, u.asked ? "  none" : "  looking\xE2\x80\xA6");
    group("Open in this window", [](const Row& r) { return r.tab != 0; }, "");
    group("Open in another blit", [](const Row& r) { return r.k.joined && !r.tab; }, "");
    line("Enter: open it here, or go to its tab   Delete: end it   r: look again", 4);
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), -1, 0);
}

bool KeptTermsFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    Ui& u = *ui_;
    const u64 at = docs_.front_cursor_line();
    const size_t row = at < u.lines.size() ? u.lines[at] : SIZE_MAX;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (row == SIZE_MAX) return true;
            const Row r = u.rows[row];
            if (r.tab) terms_.tab_show_docked(r.tab, true);
            else if (r.k.joined) status_.notify("Another blit has that terminal: its window has it");
            else terms_.term_join(r.k, true);
            look();
            return true;
        }
        case SDLK_DELETE:
        case SDLK_BACKSPACE: {
            if (row == SIZE_MAX) return true;
            const Row r = u.rows[row];
            if (r.k.working() && !status_.confirm("\"" + r.what + "\" is still running. End it?", "End it", "Cancel", false)) return true;
            if (r.tab) layout_.doc_close_forced(r.tab);  // (its program ends with its tab)
            else if (!kept_end(r.k.id)) status_.notify("It had ended already");
            std::erase_if(u.rows, [&](const Row& o) { return o.k.id == r.k.id; });
            fill();
            return true;
        }
        case SDLK_R:
            look();
            panels_.key_taken();
            return true;
        default: return false;
    }
}

// Blit has started, and its folder's terminals have come back: programs
// still running (or done since) that no window has, and that no folder will
// bring back as it is opened, are said, once.
void KeptTermsFeature::started(bool folders_restore) {
    tasks_.job([this, folders_restore](std::stop_token) -> std::function<void()> {
        size_t running = 0, done = 0;
        std::string name;
        for (const KeptInfo& k : kept_list()) {
            if (k.joined || (!k.ended && !k.working()) || (folders_restore && !k.root.empty())) continue;
            ++(k.ended ? done : running);
            name = one_line(!k.title.empty() ? k.title : !k.command.empty() ? k.command : TermTabs::process_words(k.front));
        }
        if (!running && !done) return {};
        return [this, running, done, name] {
            const std::string text = running + done > 1 ? std::to_string(running + done) + " programs left running have no window" + (done ? " (" + std::to_string(done) + " done)" : "")
                                     : running          ? "\"" + name + "\" is still running, and has no window"
                                                        : "\"" + name + "\", left running, is done";
            status_.notify_act(text, 0, "Show the kept terminals", [this] { open(); });
        };
    });
}

}  // namespace blit
