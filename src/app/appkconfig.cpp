// "Configure the project (Kconfig)" (milestone 18): an ESP-IDF project's
// Kconfig as a tab of its own, through `idf.py confserver` (ESP-IDF's
// JSON server for IDEs, esp-idf-kconfig's kconfserver): its menus from
// build/config/kconfig_menus.json (written as CMake configures, which
// confserver does first), its values, visibility and ranges from the
// server, each change sent as it is made and what it changed shown;
// saved to sdkconfig when asked (s), as menuconfig's Save. Run with the
// Build tab's ESP-IDF environment (its Menuconfig task's setup).
#include <memory>
#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <deque>
#include <mutex>
#include <thread>

#include "appkconfig.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "fuzzy.hpp"
#include "kconfig.hpp"
#include "remote.hpp"
#include "rtt.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct KconfigFeature::KcUi {
    // The server, and what its reader has taken from it.
    Spawned proc;
    std::jthread reader;
    std::mutex mu;
    std::deque<std::string> replies;  // (its JSON lines, not yet taken in)
    std::string said;                 // (the rest of what it wrote: CMake's, its errors; the last 16 KB)
    bool ended = false;
    std::string root;
    // The view.
    Kconfig kc;
    bool started = false, menus = false, unsaved = false;
    std::string why;      // (it could not start, or ended: why)
    std::string changed;  // (what the last change did: "3 others shown", an error)
    u64 doc = 0;
    std::set<u32> open;
    std::string filter;
    std::vector<u32> lines;  // (each line's item; ~0u none)
    u32 asked = ~0u;         // (the item whose change is on its way: its line kept)

    ~KcUi() {
        reader.request_stop();
        if (reader.joinable()) reader.join();
        spawn_end(proc, 1000);
    }
};

namespace {

constexpr u32 kNone = ~0u;

void send_line(int fd, std::string line) {
    line += '\n';
    size_t at = 0;
    while (fd >= 0 && at < line.size()) {
        const ssize_t k = ::write(fd, line.data() + at, line.size() - at);
        if (k > 0) {
            at += static_cast<size_t>(k);
        } else if (k < 0 && errno == EAGAIN) {
            pollfd p{fd, POLLOUT, 0};
            ::poll(&p, 1, 200);
        } else {
            return;
        }
    }
}

}  // namespace

void KconfigFeature::open() {
    // (One open: brought to the front.)
    if (ui_ && !ui_->ended && ui_->doc && panels_.tab_open(ui_->doc)) {
        panels_.view_open(&ui_->doc, "Kconfig");
        return;
    }
    const std::string root = workspace_.build_root();
    const BuildTask* task = nullptr;
    const std::vector<BuildTask> tasks = build_.build_tasks();
    for (const BuildTask& t : tasks)
        if (t.system == "ESP-IDF" && t.name == "Menuconfig") task = &t;
    if (!task) return status_.notify("The Kconfig view is ESP-IDF's (idf.py confserver): " + (root.empty() ? std::string("no folder is open") : "this folder is no ESP-IDF project"), 1);
    if (!task->missing.empty()) return status_.notify(task->missing, 1);
    if (is_remote(root)) return status_.notify("The Kconfig view runs idf.py confserver on this machine; the project is on another (its Menuconfig task works there)", 1);
    std::string cmd = task->cmd;
    if (const size_t at = cmd.find("menuconfig"); at != std::string::npos) cmd.replace(at, 10, "confserver");
    if (!task->setup.empty()) cmd = task->setup + " && " + cmd;
    ui_ = std::make_shared<KcUi>();
    KcUi& ui = *ui_;
    ui.root = root;
    std::string why;
    ui.proc = spawn_piped({"/bin/sh", "-c", cmd}, root, true, true, true, &why);
    if (ui.proc.pid < 0) {
        ui_.reset();
        return status_.notify("Cannot start idf.py confserver: " + why, 1);
    }
    KcUi* raw = &ui;
    ui.reader = std::jthread([raw](std::stop_token stop) {
        char buf[8192];
        std::string line;
        bool out = true, err = true;
        while (!stop.stop_requested() && (out || err)) {
            pollfd p[2] = {{out ? raw->proc.out : -1, POLLIN, 0}, {err ? raw->proc.err : -1, POLLIN, 0}};
            if (::poll(p, 2, 200) <= 0) continue;
            bool woke = false;
            for (int i = 0; i < 2; ++i) {
                if (!(p[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
                const ssize_t k = ::read(p[i].fd, buf, sizeof buf);
                if (k <= 0) {
                    if (!(k < 0 && errno == EAGAIN)) (i == 0 ? out : err) = false;
                    continue;
                }
                std::lock_guard lock(raw->mu);
                if (i == 1) {
                    raw->said.append(buf, static_cast<size_t>(k));
                } else {
                    // (Its replies are lines of JSON; CMake's words before them kept with the rest.)
                    line.append(buf, static_cast<size_t>(k));
                    for (size_t nl; (nl = line.find('\n')) != std::string::npos; line.erase(0, nl + 1)) {
                        std::string_view l(line.data(), nl);
                        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
                        if (l.starts_with('{')) raw->replies.emplace_back(l), woke = true;
                        else raw->said.append(l).append("\n");
                    }
                }
                if (raw->said.size() > 16384) raw->said.erase(0, raw->said.size() - 16384);
            }
            if (woke) post_wake(Wake::kKconfig);
        }
        if (stop.stop_requested()) return;
        {
            std::lock_guard lock(raw->mu);
            raw->ended = true;
        }
        post_wake(Wake::kKconfig);
    });
    panels_.view_open(&ui.doc, "Kconfig");
    fill(0);
}

// What the server has sent taken in: the first reply all of it (and the
// menus, which CMake has written by then), each later one what a change
// did; and its end.
void KconfigFeature::done() {
    if (!ui_) return;
    KcUi& ui = *ui_;
    std::deque<std::string> replies;
    bool ended = false;
    std::string said;
    {
        std::lock_guard lock(ui.mu);
        replies.swap(ui.replies);
        ended = ui.ended;
        if (ended) said = ui.said;
    }
    if (!ui.doc || !panels_.tab_open(ui.doc)) {  // (its tab closed: the server too)
        ui_.reset();
        return;
    }
    i64 at = -1;
    for (const std::string& r : replies) {
        std::vector<std::string> errors;
        if (!ui.kc.take(r, &errors)) continue;
        if (!ui.started) {
            ui.started = true;
            std::string text, why;
            if (!fs_read(ui.root + "/build/config/kconfig_menus.json", &text, 64u << 20) || !ui.kc.read_menus(text, &why)) {
                ui.why = "No menus: build/config/kconfig_menus.json " + (text.empty() ? std::string("is not there") : why);
                continue;
            }
            ui.menus = true;
            at = 0;
            continue;
        }
        ui.changed = errors.empty() ? std::string() : errors.front();
        if (!errors.empty()) status_.notify("Kconfig: " + errors.front(), 1);
    }
    if (ended && !ui.started) {
        // (Its own words: the last lines it wrote.)
        std::string last = said;
        while (!last.empty() && last.back() == '\n') last.pop_back();
        size_t from = last.size();
        for (int n = 0; n < 4 && from != std::string::npos && from > 0; ++n) from = last.rfind('\n', from - 1);
        ui.why = "idf.py confserver ended" + (last.empty() ? std::string() : ": " + last.substr(from == std::string::npos ? 0 : from + 1));
    } else if (ended) {
        ui.why = "idf.py confserver has ended";
    }
    if (ui.asked != kNone) {
        for (size_t i = 0; i < ui.lines.size(); ++i)
            if (ui.lines[i] == ui.asked) at = static_cast<i64>(i);
        ui.asked = kNone;
    }
    fill(at);
    if (ended) {
        spawn_end(ui.proc);
        ui.proc = {};
    }
}

// The tab's lines: a heading (the project, what is unsaved, the filter),
// then the menus' items on show, indented, menus and choices with ▸ or ▾,
// a value not its default marked •, an item's name after it (muted).
void KconfigFeature::fill(i64 at) {
    KcUi& ui = *ui_;
    if (!panels_.tab_open(ui.doc)) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    std::string head = "Kconfig of " + ui.root.substr(ui.root.find_last_of('/') + 1);
    if (!ui.started && ui.why.empty()) head += ": starting idf.py confserver (CMake configures the project first)\xE2\x80\xA6";
    else if (ui.unsaved) head += " \xC2\xB7 changed, not saved (s saves to sdkconfig)";
    else if (ui.started) head += " \xC2\xB7 as sdkconfig has it";
    add(head + "\n", 0);
    ui.lines.push_back(kNone);
    std::string sub = "Enter sets or opens \xC2\xB7 Tab opens \xC2\xB7 / filters \xC2\xB7 ? its help \xC2\xB7 d its default \xC2\xB7 s saves";
    if (!ui.filter.empty()) sub += " \xC2\xB7 \"" + ui.filter + "\"";
    add(sub + "\n", 4);
    ui.lines.push_back(kNone);
    if (!ui.why.empty()) {
        add(ui.why + "\n", 3);
        ui.lines.push_back(kNone);
    }
    if (ui.menus) {
        const Kconfig& kc = ui.kc;
        const bool folds = row_filter(ui.filter).words.empty();
        for (const Kconfig::Row& r : kc.rows(ui.open, ui.filter)) {
            const KcItem& it = kc.items()[r.item];
            std::string row(static_cast<size_t>(r.depth) * 2, ' ');
            const bool shut = folds && !ui.open.contains(r.item);
            row += it.kids.empty() ? "  " : shut ? "\xE2\x96\xB8 " : "\xE2\x96\xBE ";
            const bool menu = it.type == "menu";
            add(row + kc.row_text(r.item), menu ? 3 : 0);
            if (!menu && it.type != "choice" && !kc.is_default(r.item)) add(" \xE2\x80\xA2", 3);
            if (!it.name.empty() && !menu) add("  " + it.name, 4);
            add("\n", 0);
            ui.lines.push_back(r.item);
        }
    }
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), at, 0);
}

// A symbol's new value sent; the tab drawn again once the server says what it changed.
void KconfigFeature::set(u32 item, const KcValue& v) {
    KcUi& ui = *ui_;
    if (ui.ended || ui.proc.in < 0) return status_.notify("idf.py confserver has ended: open the Kconfig view again", 1);
    ui.asked = item;
    ui.unsaved = true;
    send_line(ui.proc.in, ui.kc.set_request(item, v));
}

bool KconfigFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (!panels_.view_keys()) return false;
    KcUi& ui = *ui_;
    if (!ui.menus) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 line = docs_.front_cursor_line();
    const u32 n = line < ui.lines.size() ? ui.lines[line] : kNone;
    const Kconfig& kc = ui.kc;
    auto toggle_open = [&] {
        if (!ui.open.erase(n)) ui.open.insert(n);
        fill(static_cast<i64>(line));
    };
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        panels_.key_taken();
        if (n == kNone) return true;
        const KcItem& it = kc.items()[n];
        if (it.type == "menu" || it.type == "choice") {
            if (row_filter(ui.filter).words.empty()) toggle_open();
            return true;
        }
        if (it.type == "bool") {
            const KcValue* v = kc.value(n);
            const bool option = it.parent != kNone && kc.items()[it.parent].type == "choice";
            if (option && v && v->b) return true;  // (the option chosen: chosen still)
            KcValue nv;
            nv.kind = KcValue::kBool, nv.b = !(v && v->kind == KcValue::kBool && v->b);
            set(n, nv);
            return true;
        }
        if (it.type == "int" || it.type == "hex" || it.type == "string" || it.type == "float") {
            const std::string now = kc.value_text(n);
            std::string prompt = it.title + (it.name.empty() ? std::string() : " (" + it.name + ")");
            if (it.has_range) prompt += ", " + std::to_string(it.lo) + " to " + std::to_string(it.hi);
            status_.ask(prompt, now, [this, n](const std::string& typed) {
                if (!ui_ || !ui_->menus || n >= ui_->kc.items().size()) return;
                KcValue v;
                std::string why;
                if (!ui_->kc.parse(n, typed, &v, &why)) return status_.notify(why, 1);
                set(n, v);
            }, AskKeep::kNever);  // (a Wi-Fi password may be one)
            return true;
        }
        return true;
    }
    if (k.key == SDLK_TAB && !shift) {
        panels_.key_taken();
        if (n != kNone && !kc.items()[n].kids.empty() && row_filter(ui.filter).words.empty()) toggle_open();
        return true;
    }
    if (k.key == SDLK_SLASH && !shift) {
        panels_.key_taken();
        status_.ask("Filter the Kconfig by title or name (nothing: all)", ui.filter, [this](const std::string& typed) {
            if (!ui_) return;
            ui_->filter = typed;
            fill(0);
        });
        return true;
    }
    if (k.key == SDLK_SLASH && shift) {  // ? its help
        panels_.key_taken();
        if (n == kNone) return true;
        const KcItem& it = kc.items()[n];
        // (Why it has its value: its default or not, and what it depends on.)
        std::string detail = it.help.empty() ? std::string("No help.") : it.help;
        if (it.type != "menu") detail += kc.is_default(n) ? "\n\nIts default value." : "\n\nNot its default value (d puts it back).";
        if (!it.depends.empty()) detail += "\nDepends on " + it.depends + ".";
        status_.notify(it.title + (it.name.empty() ? std::string() : " (CONFIG_" + it.name + ")"), 0, detail);
        return true;
    }
    if (k.key == SDLK_D && !shift) {
        panels_.key_taken();
        if (n == kNone || kc.key(n).empty()) return true;
        if (kc.version() < 3) return status_.notify("This ESP-IDF's confserver cannot reset a value to its default (protocol 3 can)", 1), true;
        if (ui.ended || ui.proc.in < 0) return status_.notify("idf.py confserver has ended: open the Kconfig view again", 1), true;
        ui.asked = n;
        ui.unsaved = true;
        send_line(ui.proc.in, "{\"version\":3,\"reset\":[\"" + kc.key(n) + "\"]}");
        return true;
    }
    if (k.key == SDLK_S && !shift) {
        panels_.key_taken();
        if (ui.ended || ui.proc.in < 0) return status_.notify("idf.py confserver has ended: open the Kconfig view again", 1), true;
        send_line(ui.proc.in, kc.save_request());
        ui.unsaved = false;
        fill(static_cast<i64>(line));
        status_.notify("Kconfig saved to sdkconfig");
        return true;
    }
    return false;
}

std::string KconfigFeature::dump() {
    if (!ui_ || !ui_->doc) return "no kconfig";
    if (!panels_.tab_open(ui_->doc)) return "no kconfig";
    std::string out = panels_.tab_text(ui_->doc);
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

}  // namespace blit
