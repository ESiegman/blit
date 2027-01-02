// The settings screen: a tab of every setting, under the headings
// settingdocs.cpp groups them by, each with its value, where it was set
// (init.lua's line, overrides.conf's, the workspace's, a profile's, the
// project's) and what it does, and first, where the .editorconfig of the
// file last in front wins over it for that file, what it says and where. C
// shows only what is changed. Enter changes one (a switch is flipped, a
// theme or a font picked by seeing each, anything else typed); Delete takes
// its line out of overrides.conf; O opens overrides.conf at its line, else
// init.lua at its. The theme and font profiles are rows under the theme:
// Enter opens the line that declares one, S saves the look there is now as
// another. A change to what a profile makes goes into the profile, in its
// section of overrides.conf. Any other is written into overrides.conf beside init.lua
// (overrides.hpp: `KEY = VALUE`, read as data and never run), which wins
// over init.lua; init.lua itself is never rewritten. It is saved and put
// into effect at once (unless overrides.conf is open with changes not
// saved: then the line is put there, for those to be saved with it).
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "appeditorconfig.hpp"
#include "applsp.hpp"
#include "appinstance.hpp"
#include "appupdate.hpp"
#include "appterm.hpp"
#include "appspell.hpp"
#include "luma.hpp"
#include "strutil.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"
#include "overrides.hpp"
#include "paths.hpp"
#include "profilematch.hpp"
#include "editorconfig.hpp"
#include "findbox.hpp"
#include "settingdocs.hpp"
#include "vim.hpp"

namespace blit {

struct SettingsView {
    struct Item {
        enum Kind : u8 { kHead, kSetting, kProfile, kNote };
        Kind kind = kHead;
        std::string key;    // a setting's; a profile's place ("init.lua:12")
        std::string title;  // a heading's, a profile's name
        std::string about;  // what it does; a note's words
        bool has_value() const { return kind == kSetting || kind == kProfile; }
        bool same(const Item& o) const { return kind == o.kind && key == o.key && title == o.title; }
    };
    std::vector<Item> items;     // in the order shown
    bool changed = false;        // only what is changed
    std::string file;            // the file in front, and what made its marks (file_state)
    std::vector<u32> line_item;  // each line's item (~0u: a blank line)
    u32 cols = 0;                // the width it was laid out for, in cells (0: any)
    std::string spelling;        // what it said then of spelling's dictionaries (read on a thread, so known later)
};

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// Every setting at its default.
const Config& defaults() {
    static const Config c = make_config();
    return c;
}

using Item = SettingsView::Item;

// The settings under their headings, with what each does (settingdocs.cpp).
std::vector<Item> items_of_template() {
    std::vector<Item> out;
    for (const SettingPart& p : setting_parts()) {
        if (p.kind == SettingPart::kHead) out.push_back({Item::kHead, {}, p.text, {}});
        else if (p.kind != SettingPart::kText) out.push_back({Item::kSetting, p.key, {}, keys_as_here(p.text)});
    }
    return out;
}

// What a file has of its own over the settings, as a word that changes when
// that does: the settings are laid out again then.
std::string file_state(const Doc* d) {
    if (!d) return {};
    return std::to_string(d->id) + " " + d->ed.path + " " + std::to_string(reinterpret_cast<uintptr_t>(d->ec.get())) + (d->indent_chosen ? d->ec_indent ? " e" : " c" : " -") +
           std::to_string(d->indent_step);
}

// The settings a file has otherwise, each with what makes it so: its
// .editorconfig's, and the indentation chosen for it in the status bar.
std::vector<EditorConfigWin> wins_of(const Doc* d) {
    std::vector<EditorConfigWin> out;
    if (!d) return out;
    if (d->ec) out = editorconfig_wins(*d->ec, full_path(d->ed.path));
    if (d->indent_chosen && !d->ec_indent) {
        std::erase_if(out, [](const EditorConfigWin& w) { return w.key == "editor.indent_width"; });
        out.push_back({"editor.indent_width", d->indent_tabs || !d->indent_step ? "tabs" : std::to_string(d->indent_step), "the status bar"});
    }
    return out;
}

// As it is typed in the box: the text itself, a list's items with commas.
std::string typed_of(const ConfigValue& v) {
    switch (v.kind) {
        case ConfigValue::kNumber: {
            char buf[48];
            std::snprintf(buf, sizeof buf, "%g", v.number);
            return buf;
        }
        case ConfigValue::kText: return v.text;
        case ConfigValue::kList: {
            std::string out;
            for (const std::string& s : v.list) out += (out.empty() ? "" : ", ") + s;
            return out;
        }
        default: return {};
    }
}

}  // namespace

// The tab, or the one there is already.
void App::settings_open() {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->settings) {
                focus_pane(p.get());
                tab_show(i);
                panel_focus(false);
                settings_lay(*p->docs[i]);
                return;
            }
    // (In place of an empty tab with no name, as a file opened would be.)
    const bool blank = pane_->doc->ed.path.empty() && !pane_->doc->ed.modified() && pane_->doc->ed.buf.size() == 0 && !pane_->doc->read_only;
    const size_t was = pane_->tab;
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "Settings";
    d->read_only = true;
    d->settings = std::make_shared<SettingsView>();
    tab_show(pane_->tab + 1);
    if (blank) tab_close(was, true);
    panel_focus(false);
    settings_lay(*d);
    // (The cursor on the first setting.)
    for (u64 l = 0; l < d->settings->line_item.size(); ++l)
        if (const u32 i = d->settings->line_item[l]; i != ~0u && d->settings->items[i].kind == Item::kSetting) {
            d->ed.move_to(d->ed.buf.line_start(l), false);
            break;
        }
}

// The tab's text: a heading (in the accent), then its settings, a line
// each: the key, the value (one not the default in the added colour), and,
// muted, what it does; what the file in front has in its place before that,
// in a warning's colour.
void App::settings_lay(Doc& d) {
    SettingsView& sv = *d.settings;
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    std::optional<Item> at;  // (what the cursor is on, which may have another line after)
    if (row < sv.line_item.size() && sv.line_item[row] != ~0u) at = sv.items[sv.line_item[row]];
    // The width of the split it is in: a line that does not fit has what
    // the setting does on the lines under it, words wrapped.
    sv.cols = 0;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& o : p->docs)
            if (o.get() == &d) sv.cols = wrap_width(*p);
    Doc* const file = find_doc(file_front_);
    if (file && !file->ec_read) editorconfig().load(*file);
    sv.file = file_state(file);
    const std::vector<EditorConfigWin> wins = wins_of(file);
    // What is shown, and each one's value and what it does (where a file sets it, first).
    struct Shown {
        std::string now, mark, about;
        u8 about_style = 4;
        bool lit = false;
    };
    std::vector<Shown> shown;
    sv.items.clear();
    const auto show = [&](Item it, Shown w = {}) { sv.items.push_back(std::move(it)), shown.push_back(std::move(w)); };
    const std::vector<SettingsProfile> profiles = profiles_all();
    const auto show_profiles = [&] {
        if (profiles.empty() && sv.changed) return;
        show({Item::kHead, {}, "theme and font profiles", {}});
        if (profiles.empty()) show({Item::kNote, {}, {}, "None yet. s saves the theme and font as they are now as one, for a display or a time of day."});
        const std::string display = profile_display();
        const LocalClock clock = profile_clock();
        for (const SettingsProfile& p : profiles) {
            Shown w;
            w.lit = profile_applies(p, display, clock);
            w.now = w.lit ? "applies now" : "not now";
            w.about = p.where + " \xC2\xB7 " + profile_when(p) + " \xC2\xB7 sets ";
            for (size_t i = 0; i < p.set.size(); ++i) w.about += (i ? ", " : "") + p.set[i].key + " = " + p.set[i].value;
            if (p.set.empty()) w.about += "nothing";
            show({Item::kProfile, p.where, p.name, {}}, std::move(w));
        }
    };
    size_t count = 0;  // (the settings shown)
    const auto head_done = [&] {  // (a heading nothing came under goes; the profiles come after the theme's)
        const bool theme = !sv.items.empty() && sv.items.back().key.starts_with("theme.");
        if (!sv.items.empty() && sv.items.back().kind == Item::kHead) sv.items.pop_back(), shown.pop_back();
        return theme;
    };
    bool profiles_shown = false;
    const auto next_head = [&](bool theme) {
        if ((head_done() || theme) && !profiles_shown) show_profiles(), profiles_shown = true;
    };
    bool in_theme = false;
    for (Item& it : items_of_template()) {
        if (it.kind == Item::kHead) {
            next_head(in_theme);
            in_theme = false;
            show(std::move(it));
            continue;
        }
        in_theme = in_theme || it.key.starts_with("theme.");
        Shown w;
        const std::string from = setting_from(it.key);
        w.now = config_lua(config_get(cfg_, it.key));
        w.lit = w.now != config_lua(config_get(defaults(), it.key));
        for (const EditorConfigWin& win : wins)
            if (win.key == it.key) w.mark = win.where + " makes it " + win.value + " for " + std::string(base_name(file->ed.path));
        if (sv.changed && !w.lit && from.empty() && w.mark.empty()) continue;
        ++count;
        w.about = it.about;
        // (Where it was set, when a file sets it: init.lua's line, or the project's .blit/init.lua's.)
        if (!from.empty()) w.about = from + (w.about.empty() ? "" : " \xC2\xB7 " + w.about);
        if (it.key == "editor.spell_check")  // (on, but nothing to check with here: why, as a warning)
            if (const std::string why = spelling().not_checked(); !why.empty()) w.about = "not checked here: " + why, w.about_style = 5;
        if (it.key == "editor.spell_language")
            if (sv.spelling = spelling().missing(); !sv.spelling.empty()) w.about = sv.spelling, w.about_style = 5;
        show(std::move(it), std::move(w));
    }
    next_head(in_theme);
    // (The mark and what it does are one text, the mark its first bytes.)
    std::vector<size_t> marked(shown.size(), 0);
    for (size_t i = 0; i < shown.size(); ++i) {
        if (shown[i].mark.empty()) continue;
        marked[i] = shown[i].mark.size();
        shown[i].about = shown[i].mark + (shown[i].about.empty() ? "" : " \xC2\xB7 " + shown[i].about);
    }
    auto name_of = [&](size_t i) -> const std::string& { return sv.items[i].kind == Item::kProfile ? sv.items[i].title : sv.items[i].key; };
    auto gap_of = [](const std::string& now) -> size_t { return now.size() < 14 ? 14 - now.size() : 2; };
    // A section's names' column: as wide as its longest name. Its settings
    // say what they do beside their values when every one of them fits the
    // width, and under them when one does not.
    std::vector<size_t> wide_of(sv.items.size(), 0);
    std::vector<bool> under_of(sv.items.size(), false);
    for (size_t i = 0, from = 0; i <= sv.items.size(); ++i)
        if (i == sv.items.size() || sv.items[i].kind == Item::kHead) {
            size_t wide = 0;
            for (size_t j = from; j < i; ++j) wide = std::max(wide, name_of(j).size());
            bool under = false;
            for (size_t j = from; j < i && sv.cols; ++j)
                if (!shown[j].about.empty()) under = under || 2 + wide + 2 + shown[j].now.size() + gap_of(shown[j].now) + shown[j].about.size() > sv.cols;
            for (size_t j = from; j < i; ++j) wide_of[j] = wide, under_of[j] = under;
            from = i + 1;
        }
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto mark = [&](u8 st) {
        const u32 here = static_cast<u32>(text.size());
        if (!style.empty() && style.back() == st) return;
        if (!off.empty() && off.back() == here) style.back() = st;
        else off.push_back(here), style.push_back(st);
    };
    // Words from `k` to `end` of a text whose first `lead` bytes are a mark.
    auto words = [&](const std::string& s, size_t k, size_t end, size_t lead, u8 st) {
        if (k < lead) {
            const size_t stop = std::min(end, lead);
            mark(5);
            text += s.substr(k, stop - k);
            k = stop;
        }
        if (k < end) mark(st), text += s.substr(k, end - k);
    };
    // A text on as many lines as it takes, each indented and `item`'s.
    auto wrapped = [&](const std::string& s, size_t indent, size_t lead, u8 st, u32 item) {
        const size_t room = !sv.cols ? s.size() : sv.cols > indent + 12 ? sv.cols - indent : 12;
        for (size_t k = 0; k < s.size();) {
            size_t end = std::min(s.size(), k + room);
            if (end < s.size()) {
                const size_t sp = s.rfind(' ', end);
                if (sp != std::string::npos && sp > k) end = sp;
            }
            if (!text.empty()) text += '\n';
            sv.line_item.push_back(item);
            mark(0);
            text.append(indent, ' ');
            words(s, k, end, lead, st);
            k = end;
            while (k < s.size() && s[k] == ' ') ++k;
        }
    };
    sv.line_item.clear();
    // (Its keys, first.)
    wrapped("Enter changes the setting under the cursor \xC2\xB7 d puts it back to its default \xC2\xB7 o opens its line \xC2\xB7 c shows " +
                std::string(sv.changed ? "every setting" : "only what is changed") + " \xC2\xB7 s saves this look as a profile \xC2\xB7 / finds one",
            0, 0, 4, ~0u);
    if (sv.changed) {
        std::string what = count ? "Only what is changed: " + std::to_string(count) + (count == 1 ? " setting" : " settings") : std::string("Nothing is changed: every setting is at its default");
        if (!wins.empty()) what += ", those " + std::string(base_name(file->ed.path)) + " has otherwise among them";
        wrapped(what + ".", 0, 0, 3, ~0u);
    }
    for (u32 i = 0; i < sv.items.size(); ++i) {
        const Item& it = sv.items[i];
        if (it.kind == Item::kHead) {
            text += '\n', sv.line_item.push_back(~0u);
            mark(3);
            std::string title = it.title;  // (settingdocs.cpp's "the font": a heading's capital)
            if (!title.empty() && title[0] >= 'a' && title[0] <= 'z') title[0] = static_cast<char>(title[0] - 'a' + 'A');
            text += '\n' + title;
            sv.line_item.push_back(i);
            continue;
        }
        if (it.kind == Item::kNote) {
            wrapped(it.about, 2, 0, 4, i);
            continue;
        }
        mark(0);
        text += "\n  " + name_of(i);
        sv.line_item.push_back(i);
        text.append(wide_of[i] + 2 - name_of(i).size(), ' ');
        const std::string& now = shown[i].now;
        const std::string& about = shown[i].about;
        mark(shown[i].lit ? 1 : 0);
        text += now;
        if (about.empty()) continue;
        if (under_of[i]) {
            wrapped(about, 4, marked[i], shown[i].about_style, i);  // (under it, indented past the name's start)
        } else {
            text.append(gap_of(now), ' ');
            words(about, 0, about.size(), marked[i], shown[i].about_style);
        }
    }
    d.measurer = {};
    d.ed.open_bytes({}, text);
    d.ed.mark_saved();
    auto h = std::make_unique<Highlights>();
    h->base = 0;
    h->end = text.size();
    h->off = std::move(off);
    h->style = std::move(style);
    h->seal();
    d.marks = std::move(h);
    d.ui_face = true;      // (a page: in the UI face, in the studio frame)
    d.no_numbers = true;
    d.style_bits[1] = kInkAdded << kCellInkShift;
    d.style_bits[3] = kInkAccent << kCellInkShift;
    d.style_bits[4] = kInkMuted << kCellInkShift;
    d.style_bits[5] = (kInkDiagnostic + 1) << kCellInkShift;  // (a warning's colour)
    d.widest_rev = d.indent_rev = ~0ull;
    // (The cursor kept on its setting, though the lines before it have changed.)
    u64 to = std::min<u64>(row, d.ed.buf.line_count() - 1);
    if (at) {
        u64 first = ~0ull;  // (gone from what is shown: on the first setting there is)
        bool found = false;
        for (u64 l = 0; l < sv.line_item.size() && !found; ++l) {
            const u32 i = sv.line_item[l];
            if (i == ~0u) continue;
            if (first == ~0ull && sv.items[i].has_value()) first = l;
            if (sv.items[i].same(*at)) to = l, found = true;
        }
        if (!found && first != ~0ull) to = first;
    }
    d.ed.move_to(d.ed.buf.line_start(to), false);
    dirty_ = true;
}

void App::settings_fit(Pane& p) {
    if (const SettingsView* sv = p.doc->settings.get(); sv && (sv->cols != wrap_width(p) || sv->spelling != spelling().missing() || sv->file != file_state(find_doc(file_front_)))) settings_lay(*p.doc);
}

// Every settings tab made again (the settings have changed).
void App::settings_relay() {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d->settings) settings_lay(*d);
}

// The setting under the cursor, or empty.
std::string App::settings_key_here() const {
    const Doc& d = *pane_->doc;
    if (!d.settings) return {};
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    if (row >= d.settings->line_item.size()) return {};
    const u32 i = d.settings->line_item[row];
    return i == ~0u || d.settings->items[i].kind != Item::kSetting ? std::string() : d.settings->items[i].key;
}

bool App::settings_key(const SDL_KeyboardEvent& k) {
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
    if (cfg_.modal) {  // (not while a command or a search is typed)
        vim_attach();
        const Vim::Mode m = vim_->mode();
        if (m == Vim::kCommand || m == Vim::kInsert || m == Vim::kReplace || vim_->awaiting_char() || !vim_->showcmd().empty()) return false;
    }
    const std::string key = settings_key_here();
    // (On a profile's row: that one.)
    std::optional<SettingsProfile> profile;
    if (const Doc& d = *pane_->doc; true)
        if (const u64 row = d.ed.buf.line_of(d.ed.cursor()); row < d.settings->line_item.size() && d.settings->line_item[row] != ~0u)
            if (const Item& it = d.settings->items[d.settings->line_item[row]]; it.kind == Item::kProfile)
                for (const SettingsProfile& p : profiles_all())
                    if (p.where == it.key && p.name == it.title) profile = p;
    switch (k.key) {
        // (Space and Backspace are Vim's motions, and the leader's: a stray
        // one never changes a setting. d and Delete ask first.)
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (profile) profile_open(*profile);
            else if (!key.empty()) settings_change(key);
            break;
        case SDLK_C:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            pane_->doc->settings->changed = !pane_->doc->settings->changed;
            settings_lay(*pane_->doc);
            pane_->scroll_y = pane_->target_y = 0;  // (from the top, if the cursor's line is in sight then)
            scroll_to_cursor(true);
            break;
        case SDLK_S:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            profile_save_ask();
            break;
        case SDLK_D:
        case SDLK_DELETE:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            if (profile) notify("Profile " + profile->name + " is declared in " + profile->where + ": o opens it, to change or take out");
            else if (!key.empty()) settings_take_out(key);
            break;
        case SDLK_O:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            if (profile) profile_open(*profile);
            else if (key.empty()) open_config();
            else open_override(key);
            break;
        default: return false;
    }
    if (k.key == SDLK_D || k.key == SDLK_O || k.key == SDLK_C || k.key == SDLK_S) terms().drop_text();  // (only these make text, which would be typed; another's flag would eat the next key's)
    dirty_ = true;
    return true;
}

void App::settings_take_out(const std::string& key) {
    std::string text;
    fs_read(overrides_path(), &text, 4u << 20);
    if (const std::optional<SettingsProfile> p = profile_making(key)) {
        if (overrides_set_profile(text, *p, key, nullptr) == text) {  // (init.lua's, or a theme line's, which is both modes')
            const u32 line = overrides_line_of_profile(text, *p, key);
            notify(key + " is set by the profile " + p->name + " in " + (line ? "overrides.conf:" + std::to_string(line) : p->where) + ": o opens it");
        } else if (confirm("Take " + key + "'s line out of the profile " + p->name + " in overrides.conf?", "Take it out")) {
            settings_write(key, nullptr);
        }
        return;
    }
    if (!overrides_line_of(text, key)) {
        const std::string from = setting_from(key);
        return notify(key + " has no line in overrides.conf" + (from.empty() ? ": it is the default" : "; it is set in " + from));
    }
    if (confirm("Take " + key + "'s line out of overrides.conf?", "Take it out")) settings_write(key, nullptr);
}

// A setting that is one of a few words: picked from them, never typed
// blind ("(none)" for the empty one). False for any other setting.
bool App::setting_pick(const std::string& key, std::function<void(const ConfigValue&)> take) {
    const std::span<const char* const> words = config_choices(key);
    if (words.empty()) return false;
    const ConfigValue now = config_get(cfg_, key);
    std::vector<std::string> shown;
    for (const std::string_view w : words) shown.push_back(std::string(w.empty() ? "(none)" : w) + (now.text == w ? "  (now)" : ""));
    find_choose_item(key, shown, [words, take = std::move(take)](int i) {
        if (i < 0 || static_cast<size_t>(i) >= words.size()) return;
        ConfigValue v;
        v.kind = ConfigValue::kText;
        v.text = words[static_cast<size_t>(i)];
        take(v);
    });
    return true;
}

// A new value for it: a switch flipped; a theme or a font picked, each
// tried as the choice comes to it, one of a few words from those; anything else typed (a list's items with commas between).
void App::settings_change(const std::string& key) {
    const ConfigValue now = config_get(cfg_, key);
    if (now.kind == ConfigValue::kBool) {
        ConfigValue v = now;
        v.flag = !v.flag;
        settings_write(key, &v);
        return;
    }
    if (key == "theme.dark" || key == "theme.light") return theme_choose(key == "theme.dark");
    if (key == "font.family") return font_choose();
    if (setting_pick(key, [this, key](const ConfigValue& v) { settings_write(key, &v); })) return;
    find_choose(kFindInput, key, typed_of(now), [this, key, kind = now.kind](const std::string& typed) -> std::string {
        ConfigValue v;
        v.kind = kind;
        const std::string_view t = trim(typed);
        if (kind == ConfigValue::kNumber) {
            char* end = nullptr;
            const std::string s(t);
            v.number = std::strtod(s.c_str(), &end);
            if (s.empty() || *end) return key + ": not a number";
        } else if (kind == ConfigValue::kList) {
            for (size_t at = 0; at <= t.size();) {
                size_t comma = t.find(',', at);
                if (comma == std::string_view::npos) comma = t.size();
                if (const std::string_view item = trim(t.substr(at, comma - at)); !item.empty()) v.list.emplace_back(item);
                at = comma + 1;
            }
        } else {
            v.text = std::string(t);
        }
        Config probe = cfg_;
        if (std::string wrong = config_set(probe, {key, config_literal(v), "Settings"}); !wrong.empty()) return wrong;
        settings_write(key, &v);
        return {};
    }, false, AskKeep::kNever);  // (the value now is what is offered: and one may be a secret)
}

std::string App::overrides_path() const {
    const std::string init = init_path_.empty() ? default_init_path() : init_path_;
    return parent_of(init) + "/overrides.conf";
}

// overrides.conf read again: its settings (each said to be its line's)
// and its profiles; a line it cannot read is said, with its number.
void App::overrides_load() {
    override_settings_.clear();
    override_profiles_.clear();
    const std::string path = overrides_path();
    overrides_stamp_ = file_stamp(path);
    if (opt_.clean) return;
    std::string text;
    if (!fs_read(path, &text, 4u << 20)) return;
    OverridesFile f = overrides_parse(text);
    for (const OverridesFile::Line& l : f.settings) override_settings_.push_back({l.key, config_literal(l.value), "overrides.conf:" + std::to_string(l.line)});
    override_profiles_ = std::move(f.profiles);
    for (const std::string& e : f.errors) notify(e, kError);
}

bool App::overrides_check() {
    if (opt_.clean || file_stamp(overrides_path()) == overrides_stamp_) return false;
    overrides_load();
    profiles_check(false);
    apply_config(make_config(all_settings()));
    settings_relay();
    return true;
}

// The override's line in overrides.conf (in the section of the profile that
// makes it, where one does), else init.lua's line for it (where it is set
// there, or its template's line).
void App::open_override(const std::string& key) {
    std::string text;
    fs_read(overrides_path(), &text, 4u << 20);
    if (const std::optional<SettingsProfile> p = profile_making(key)) {
        const u32 line = overrides_line_of_profile(text, *p, key);
        return line ? open_overrides_line(line) : profile_open(*p);
    }
    const u32 line = overrides_line_of(text, key);
    if (!line) return open_setting(key);
    open_overrides_line(line);
}

void App::open_overrides_line(u32 line) {
    lsp().remember_place();  // (Ctrl-O comes back from it)
    if (!open_path(overrides_path().c_str()) || pane_->doc->loading) return;
    Editor& ed = pane_->doc->ed;
    const u64 start = ed.buf.line_start(std::min<u64>(line - 1, ed.buf.line_count() - 1));
    const std::string here = ed.buf.text(start, std::min<u64>(ed.line_end(ed.buf.line_of(start)) - start, 4096));
    size_t at = here.find('=');  // (at its value, as init.lua's line is opened)
    at = at == std::string::npos ? 0 : std::min(here.find_first_not_of(' ', at + 1), here.size());
    ed.move_to(start + at, false);
    scroll_to_cursor(true);
    dirty_ = true;
}

// overrides.conf's text changed, written, read again and put into effect at
// once, no script run. Open in a tab, the change is made there, and saved if
// the tab had no changes of its own; if it had, `what` ("the setting") is
// said to wait for them, and false is the answer.
bool App::overrides_edit(const std::string& what, const std::function<std::string(const std::string&)>& change) {
    const std::string path = overrides_path();
    Doc* open = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (!d->ed.path.empty() && !d->read_only && full_path(d->ed.path) == full_path(path)) open = d.get();
    if (open) {
        Editor& ed = open->ed;
        const bool changes = ed.modified();
        const std::string was = ed.buf.text(0, ed.buf.size());
        const std::string now = change(was);
        if (now != was) {
            size_t a = 0;
            while (a < was.size() && a < now.size() && was[a] == now[a]) ++a;
            size_t b = 0;
            while (b < was.size() - a && b < now.size() - a && was[was.size() - 1 - b] == now[now.size() - 1 - b]) ++b;
            ed.replace(a, was.size() - b, now.substr(a, now.size() - a - b));
        }
        if (changes) return notify("overrides.conf has changes not saved: " + what + " is put there, to be saved with them"), false;
        std::string err;
        if (now != was && !ed.save(&err)) return tell(SDL_MESSAGEBOX_ERROR, err.c_str()), false;
        open->disk_stamp = file_stamp(full_path(ed.path));
    } else {
        std::string was;
        if (!fs_read(path, &was, 4u << 20) && fs_kind(path) == 1)  // (there, and not to be read: never written over)
            return tell(SDL_MESSAGEBOX_ERROR, ("cannot read: " + path + ", so " + what + " is not written").c_str()), false;
        const std::string now = change(was);
        std::string err;
        if (now != was && (!fs_mkdirs(parent_of(path), &err) || !fs_write(path, now, &err))) return tell(SDL_MESSAGEBOX_ERROR, ("cannot save: " + path + " (" + err + ")").c_str()), false;
    }
    overrides_load();
    profiles_check(false);
    apply_config(make_config(all_settings()));
    settings_relay();
    dirty_ = true;
    return true;
}

// The setting made (nullptr: its line taken out) in overrides.conf: where a
// profile makes it now, in that profile's section there (one init.lua
// declares gets a section of its name and conditions, which is over it).
// Where a layer above it (a workspace's, a profile, the project's) or, taken
// out, init.lua still makes it otherwise, that is said.
void App::settings_write(const std::string& key, const ConfigValue* v) {
    if (v) {
        Config probe = cfg_;
        if (const std::string wrong = config_set(probe, {key, config_literal(*v), "Settings"}); !wrong.empty()) return notify(wrong, kError);
    }
    const std::optional<SettingsProfile> profile = profile_making(key);
    if (!overrides_edit("the setting", [&](const std::string& was) { return profile ? overrides_set_profile(was, *profile, key, v) : overrides_set(was, key, v); })) return;
    const std::string from = setting_from(key), into = profile ? "profile " + profile->name : std::string("overrides.conf");
    const bool other = v && config_lua(config_get(cfg_, key)) != config_lua(*v) && !from.empty() && !from.starts_with(into);
    if (other) notify(key + " is also set in " + from + ", which wins over " + (profile ? "the " : "") + into);
    else if (!v && !from.empty()) notify(key + " is still set in " + from + " (" + config_lua(config_get(cfg_, key)) + ")");
    else if (v && profile) notify(key + " is changed in the profile " + profile->name + (profile->line ? std::string() : ", in overrides.conf, over " + profile->where));
    dirty_ = true;
}

// ---------------------------------------------------------------- choosing a font

namespace {

// What a font is seen by: the letters told apart only in a good one, and code.
const char* const kFontSample =
    "0O 1lI| `'\" {}[]() ;:,.\n"
    "-> => != <= >= == && ||\n"
    "\n"
    "// The quick brown fox jumps\n"
    "// over the lazy dog: 0123456789\n"
    "int sum(const int* v, int n) {\n"
    "    int total = 0;\n"
    "    for (int i = 0; i < n; ++i)\n"
    "        total += v[i];\n"
    "    return total;\n"
    "}\n";

}  // namespace

// The text set in a family (""; the system's own), or again in the
// settings' (nullopt), each view kept at its place in the text.
void App::font_try(std::optional<std::string> family) {
    if (family == font_tried_) return;
    font_tried_ = std::move(family);
    const int old_cw = font_->cell_w(), old_ch = font_->cell_h();
    std::string err;
    if (load_font(&err)) rescale_scroll(old_cw, old_ch);
    else notify(err, kWarn);
    pick_theme();
    dirty_ = true;
}

// Every monospace family installed in a list, the one in use chosen, the
// text and a sample beside the list set in each as the choice comes to it.
// Esc puts back the font there was; Enter writes the one chosen, as the
// settings screen writes any setting. A name or a font file's path that no
// row has can be typed. (The fonts are looked through on a thread.)
void App::font_choose() {
    const std::string was = cfg_.font_family, prompt = "Font";
    const auto names = std::make_shared<std::vector<std::string>>();
    const auto sample = [this] {
        ListPreview p;
        p.text = kFontSample, p.lang = "cpp", p.path = font_->family(), p.given = true;
        find_preview_given(std::move(p));
    };
    const auto write = [this](const std::string& family) {
        ConfigValue v;
        v.kind = ConfigValue::kText;
        v.text = family;
        settings_write("font.family", &v);
        if (opt_.font) notify("--font has " + std::string(opt_.font) + " in use until blit starts without it");
    };
    find_preview_item(prompt, {}, 0,
                      [this, names, sample](int i) {
                          if (static_cast<size_t>(i) >= names->size()) return;
                          font_try((*names)[static_cast<size_t>(i)]);
                          sample();
                      },
                      [this, names, write](int i) {
                          font_try(std::nullopt);
                          if (i >= 0 && static_cast<size_t>(i) < names->size()) write((*names)[static_cast<size_t>(i)]);
                      },
                      [this] { font_try(std::nullopt); });
    find_take_typed([this, write](const std::string& typed) -> std::string {
        // (In no row: a font file's path, or part of a family's name, if a font comes of it.)
        FontSpec spec = font_spec(scale_);
        spec.family = std::string(trim(typed));
        Font probe;
        std::string err, warnings;
        if (!probe.init(spec, &err, &warnings) || !warnings.empty()) return std::string(trim(warnings.empty() ? err : warnings.substr(0, warnings.find('\n'))));
        font_try(std::nullopt);
        write(spec.family);
        return {};
    });
    find_preview_own();
    find_wait("Looking through the fonts\xE2\x80\xA6");
    cpp_job([names, was, prompt, sample](std::stop_token) -> std::function<void(App&)> {
        return [names, was, prompt, sample, found = mono_families()](App& a) {
            if (!a.find_waiting(prompt)) return;
            std::vector<std::string> rows, notes;
            size_t at = 0;
            const auto add = [&](const std::string& family, const std::string& shown, const std::string& note) {
                names->push_back(family), rows.push_back(shown), notes.push_back(note);
            };
            add("", "The system's own monospace font", was.empty() ? "in use" : "");
            if (!was.empty() && std::ranges::none_of(found, [&](const std::string& f) { return same_family(f, was); })) at = names->size(), add(was, was, "in use");  // (a file's path, or part of a name)
            for (const std::string& f : found) {
                const bool now = same_family(f, was);
                if (now) at = names->size();
                add(f, f, now ? "in use" : "");
            }
            a.find_wait({});
            a.find_set_rows(std::move(rows), at);
            a.find_notes(std::move(notes));
            sample();
        };
    });
}

// For the tests: the setting under the cursor and its value as shown.
std::string App::settings_dump() {
    const Doc& d = *pane_->doc;
    if (!d.settings) return "no settings tab";
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    // (The setting's lines, as one: what it does may be on the lines under it.)
    const std::vector<u32>& li = d.settings->line_item;
    u64 first = row, last = row;
    if (row < li.size() && li[row] != ~0u) {
        while (first > 0 && li[first - 1] == li[row]) --first;
        while (last + 1 < li.size() && li[last + 1] == li[row]) ++last;
    }
    std::string line;
    for (u64 r = first; r <= last; ++r) {
        const u64 a = d.ed.buf.line_start(r);
        line += (r == first ? "" : " ") + d.ed.buf.text(a, d.ed.line_end(r) - a);
    }
    return "settings: " + std::to_string(d.settings->items.size()) + " items, line: " + line;
}

BLIT_COMMANDS(Settings, 1700) {
    cmds.sent("Settings", {key(SDLK_COMMA, kP)});
    cmds.own("Open init.lua", {}, [this] { open_config(); });
    cmds.own("Open the settings screen's overrides (overrides.conf)", {}, [this] {
        // (Made with its header the first time: every line a comment.)
        const std::string path = overrides_path();
        if (std::string err; fs_kind(path) != 1 && (!fs_mkdirs(parent_of(path), &err) || !fs_write(path, std::string(kOverridesHeader), &err))) return notify("cannot make " + path + ": " + err, kError);
        open_path(path.c_str());
    });
    cmds.own("Check for updates", {}, [this] { updates().check(UpdateFeature::Ask::kUser); });
    cmds.own("Skip this update", {}, [this] { updates().check(UpdateFeature::Ask::kSkip); });
    cmds.own("Go back to the blit before", {}, [this] { updates().go_back(); });
    cmds.own("Choose a theme\xE2\x80\xA6", {}, [this] { theme_choose(); });
    cmds.own("Choose a font\xE2\x80\xA6", {}, [this] { font_choose(); });
    cmds.own("Put the blit command on the PATH", {}, [this] { instances().install_command(); });
}

}  // namespace blit
