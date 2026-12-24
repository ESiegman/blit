// The settings screen: a tab of every setting, under the headings
// init.example.lua groups them by, each with its value, where it was set
// (init.lua's line, overrides.conf's, the workspace's, a profile's, the
// project's) and what the template says of it. Enter changes one (a switch
// is flipped, a theme picked, anything else typed); Delete takes its line
// out of overrides.conf; O opens overrides.conf at its line, else init.lua
// at its. A change is written into overrides.conf beside init.lua
// (overrides.hpp: `KEY = VALUE`, read as data and never run), which wins
// over init.lua; init.lua itself is never rewritten. It is saved and put
// into effect at once (unless overrides.conf is open with changes not
// saved: then the line is put there, for those to be saved with it).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "applsp.hpp"
#include "appinstance.hpp"
#include "appupdate.hpp"
#include "appterm.hpp"
#include "appspell.hpp"
#include "strutil.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"
#include "overrides.hpp"
#include "vim.hpp"

namespace blit {

struct SettingsView {
    struct Item {
        std::string key;    // empty: a heading
        std::string title;  // a heading's
        std::string about;  // what the template says of it
    };
    std::vector<Item> items;     // in the order shown
    std::vector<u32> line_item;  // each line's item (~0u: a blank line)
    u32 cols = 0;                // the width it was laid out for, in cells (0: any)
};

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// Where a line's comment starts (outside quotes), else npos.
size_t comment_at(std::string_view s) {
    char quote = 0;
    for (size_t i = 0; i + 1 < s.size(); ++i) {
        if (quote) {
            if (s[i] == '\\') ++i;
            else if (s[i] == quote) quote = 0;
        } else if (s[i] == '"' || s[i] == '\'') {
            quote = s[i];
        } else if (s[i] == '-' && s[i + 1] == '-') {
            return i;
        }
    }
    return std::string_view::npos;
}

// "blit.opt.KEY = ..." (after any "--"): KEY, and where the value starts.
bool setting_line(std::string_view t, std::string* key, size_t* value) {
    std::string_view s = t.substr(std::min(t.size(), t.find_first_not_of(" \t")));
    if (s.starts_with("--")) {
        s.remove_prefix(2);
        s = s.substr(std::min(s.size(), s.find_first_not_of(' ')));
    }
    if (!s.starts_with("blit.opt.")) return false;
    s.remove_prefix(9);
    size_t n = 0;
    while (n < s.size() && (std::isalnum(static_cast<unsigned char>(s[n])) || s[n] == '_' || s[n] == '.')) ++n;
    if (!n) return false;
    std::string_view rest = s.substr(n);
    const size_t eq = rest.find_first_not_of(' ');
    if (eq == std::string_view::npos || rest[eq] != '=' || (eq + 1 < rest.size() && rest[eq + 1] == '=')) return false;
    *key = std::string(s.substr(0, n));
    *value = static_cast<size_t>(rest.data() + eq + 1 - t.data());
    return true;
}

bool is_key(std::string_view k) {
    for (const char* c : config_keys())
        if (k == c) return true;
    return false;
}

// Every setting at its default.
const Config& defaults() {
    static const Config c = make_config();
    return c;
}

// The first sentence of a paragraph.
std::string first_sentence(const std::string& p) {
    const size_t dot = p.find(". ");
    return dot == std::string::npos ? p : p.substr(0, dot + 1);
}

// What the template says: its headings, and under each its settings with
// what it says of them (the comment on the line, else the paragraph above).
std::vector<SettingsView::Item> items_of_template() {
    std::vector<SettingsView::Item> out;
    std::vector<std::string> seen;
    std::string para;
    const std::string_view text = init_template();
    SettingsView::Item* last = nullptr;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(at, end - at);
        at = end + 1;
        const std::string_view t = trim(line);
        if (t.empty()) {
            para.clear();
            last = nullptr;
            continue;
        }
        if (t.starts_with("------")) {  // a heading
            const std::string_view name = trim(t.substr(t.find_first_not_of('-') == std::string_view::npos ? t.size() : t.find_first_not_of('-')));
            if (!name.empty()) out.push_back({{}, std::string(name), {}});
            para.clear();
            last = nullptr;
            continue;
        }
        std::string key;
        size_t value = 0;
        if (setting_line(line, &key, &value)) {
            last = nullptr;
            if (!is_key(key) || std::ranges::find(seen, key) != seen.end()) continue;
            seen.push_back(key);
            const std::string_view rest = line.substr(value);
            const size_t c = comment_at(rest);
            std::string about = c == std::string_view::npos ? first_sentence(para) : std::string(trim(rest.substr(c + 2)));
            out.push_back({key, {}, std::move(about)});
            last = &out.back();
            continue;
        }
        if (!t.starts_with("--")) {
            last = nullptr;
            continue;
        }
        std::string_view words = trim(t.substr(2));
        if (last && words.starts_with("--")) {  // (more of the comment on the setting above)
            last->about += " " + std::string(trim(words.substr(2)));
            continue;
        }
        last = nullptr;
        if (!words.empty()) para += (para.empty() ? "" : " ") + std::string(words);
    }
    // (A heading with no settings under it, as the template has for what is not a setting: left out.)
    for (size_t i = out.size(); i-- > 0;)
        if (out[i].key.empty() && (i + 1 == out.size() || out[i + 1].key.empty())) out.erase(out.begin() + static_cast<std::ptrdiff_t>(i));
    // Whatever the template leaves out, at the end.
    bool others = false;
    for (const char* k : config_keys()) {
        if (std::ranges::find(seen, std::string(k)) != seen.end()) continue;
        if (!others) out.push_back({{}, "others", {}}), others = true;
        out.push_back({k, {}, {}});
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
    d->settings->items = items_of_template();
    tab_show(pane_->tab + 1);
    if (blank) tab_close(was, true);
    panel_focus(false);
    settings_lay(*d);
    // (The cursor on the first setting.)
    for (u64 l = 0; l < d->settings->line_item.size(); ++l)
        if (const u32 i = d->settings->line_item[l]; i != ~0u && !d->settings->items[i].key.empty()) {
            d->ed.move_to(d->ed.buf.line_start(l), false);
            break;
        }
}

// The tab's text: a heading (in the accent), then its settings, a line
// each: the key, the value (one not the default in the added colour), and,
// muted, what it does.
void App::settings_lay(Doc& d) {
    SettingsView& sv = *d.settings;
    const u64 row = d.ed.buf.line_of(d.ed.cursor());
    const u32 at_item = row < sv.line_item.size() ? sv.line_item[row] : ~0u;
    // The width of the split it is in: a line that does not fit has what
    // the setting does on the lines under it, words wrapped.
    sv.cols = 0;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& o : p->docs)
            if (o.get() == &d) sv.cols = wrap_width(*p);
    // Each setting's value and what it does (where a file sets it, first).
    struct Shown {
        std::string now, about;
        u8 about_style = 4;
    };
    std::vector<Shown> shown(sv.items.size());
    for (size_t i = 0; i < sv.items.size(); ++i) {
        const SettingsView::Item& it = sv.items[i];
        if (it.key.empty()) continue;
        Shown& w = shown[i];
        w.now = config_lua(config_get(cfg_, it.key));
        w.about = it.about;
        // (Where it was set, when a file sets it: init.lua's line, or the project's .blit/init.lua's.)
        if (const std::string from = setting_from(it.key); !from.empty()) w.about = from + (w.about.empty() ? "" : " \xC2\xB7 " + w.about);
        if (it.key == "editor.spell_check")  // (on, but nothing to check with here: why, as a warning)
            if (const std::string why = spelling().not_checked(); !why.empty()) w.about = "not checked here: " + why, w.about_style = 5;
    }
    auto gap_of = [](const std::string& now) -> size_t { return now.size() < 14 ? 14 - now.size() : 2; };
    // A section's names' column: as wide as its longest name. Its settings
    // say what they do beside their values when every one of them fits the
    // width, and under them when one does not.
    std::vector<size_t> wide_of(sv.items.size(), 0);
    std::vector<bool> under_of(sv.items.size(), false);
    for (size_t i = 0, from = 0; i <= sv.items.size(); ++i)
        if (i == sv.items.size() || sv.items[i].key.empty()) {
            size_t wide = 0;
            for (size_t j = from; j < i; ++j) wide = std::max(wide, sv.items[j].key.size());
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
        const u32 at = static_cast<u32>(text.size());
        if (!style.empty() && style.back() == st) return;
        if (!off.empty() && off.back() == at) style.back() = st;
        else off.push_back(at), style.push_back(st);
    };
    sv.line_item.clear();
    // (Its keys, first.)
    mark(4);
    text += "Enter changes the setting under the cursor \xC2\xB7 d puts it back to its default \xC2\xB7 o opens its line in init.lua \xC2\xB7 / finds one\n";
    sv.line_item.push_back(~0u);
    for (u32 i = 0; i < sv.items.size(); ++i) {
        const SettingsView::Item& it = sv.items[i];
        if (it.key.empty()) {
            if (!text.empty()) text += '\n', sv.line_item.push_back(~0u);
            mark(3);
            std::string title = it.title;  // (init.example.lua's "the font": a heading's capital)
            if (!title.empty() && title[0] >= 'a' && title[0] <= 'z') title[0] = static_cast<char>(title[0] - 'a' + 'A');
            text += title + '\n';
            sv.line_item.push_back(i);
            continue;
        }
        mark(0);
        text += "  " + it.key;
        text.append(wide_of[i] + 2 - it.key.size(), ' ');
        const std::string& now = shown[i].now;
        const std::string& about = shown[i].about;
        const u8 about_style = shown[i].about_style;
        mark(now == config_lua(config_get(defaults(), it.key)) ? 0 : 1);
        text += now;
        if (!about.empty() && !under_of[i]) {
            text.append(gap_of(now), ' ');
            mark(about_style);
            text += about;
        } else if (!about.empty()) {
            // (Under it, indented past the name's start, as many lines as it takes.)
            const size_t indent = 4, room = sv.cols > indent + 12 ? sv.cols - indent : 12;
            size_t k = 0;
            while (k < about.size()) {
                size_t end = std::min(about.size(), k + room);
                if (end < about.size()) {
                    const size_t sp = about.rfind(' ', end);
                    if (sp != std::string::npos && sp > k) end = sp;
                }
                text += '\n';
                sv.line_item.push_back(i);
                mark(0);
                text.append(indent, ' ');
                mark(about_style);
                text += about.substr(k, end - k);
                k = end;
                while (k < about.size() && about[k] == ' ') ++k;
            }
        }
        text += '\n';
        sv.line_item.push_back(i);
    }
    if (!text.empty()) text.pop_back();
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
    if (at_item != ~0u)
        for (u64 l = 0; l < sv.line_item.size(); ++l)
            if (sv.line_item[l] == at_item) {
                to = l;
                break;
            }
    d.ed.move_to(d.ed.buf.line_start(to), false);
    dirty_ = true;
}

void App::settings_fit(Pane& p) {
    if (p.doc->settings && p.doc->settings->cols != wrap_width(p)) settings_lay(*p.doc);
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
    return i == ~0u ? std::string() : d.settings->items[i].key;
}

bool App::settings_key(const SDL_KeyboardEvent& k) {
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
    if (cfg_.modal) {  // (not while a command or a search is typed)
        vim_attach();
        const Vim::Mode m = vim_->mode();
        if (m == Vim::kCommand || m == Vim::kInsert || m == Vim::kReplace || vim_->awaiting_char() || !vim_->showcmd().empty()) return false;
    }
    const std::string key = settings_key_here();
    switch (k.key) {
        // (Space and Backspace are Vim's motions, and the leader's: a stray
        // one never changes a setting. d and Delete ask first.)
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (!key.empty()) settings_change(key);
            break;
        case SDLK_D:
        case SDLK_DELETE:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            if (key.empty()) break;
            if (std::string text; !fs_read(overrides_path(), &text, 4u << 20) || !overrides_line_of(text, key)) {
                const std::string from = setting_from(key);
                notify(key + " has no line in overrides.conf" + (from.empty() ? ": it is the default" : "; it is set in " + from));
                break;
            }
            if (confirm("Take " + key + "'s line out of overrides.conf?", "Take it out"))
                settings_write(key, nullptr);
            break;
        case SDLK_O:
            if (k.mod & SDL_KMOD_SHIFT) return false;
            if (key.empty()) open_config();
            else open_override(key);
            break;
        default: return false;
    }
    if (k.key == SDLK_D || k.key == SDLK_O) terms().drop_text();  // (only these make text, which would be typed; another's flag would eat the next key's)
    dirty_ = true;
    return true;
}

// A new value for it: a switch flipped; a theme picked from the themes;
// anything else typed (a list's items with commas between).
void App::settings_change(const std::string& key) {
    const ConfigValue now = config_get(cfg_, key);
    if (now.kind == ConfigValue::kBool) {
        ConfigValue v = now;
        v.flag = !v.flag;
        settings_write(key, &v);
        return;
    }
    if (key == "theme.dark" || key == "theme.light") {
        // (The slot's own kind first: a light theme for the dark slot is
        // there to be chosen, after them, and says what it is.)
        const bool want_dark = key == "theme.dark";
        std::vector<std::string> names, shown, others, others_shown;
        for (const auto& [name, colours] : cfg_.themes) {
            const Rgb& b = colours.background;
            const bool dark = 0.2126f * b.r + 0.7152f * b.g + 0.0722f * b.b < 0.5f;
            if (dark == want_dark) names.push_back(name), shown.push_back(name);
            else others.push_back(name), others_shown.push_back(name + (dark ? "  (dark)" : "  (light)"));
        }
        names.insert(names.end(), others.begin(), others.end());
        shown.insert(shown.end(), others_shown.begin(), others_shown.end());
        find_choose_item(key, shown, [this, key, names](int i) {
            if (i < 0) return;
            ConfigValue v;
            v.kind = ConfigValue::kText;
            v.text = names[static_cast<size_t>(i)];
            settings_write(key, &v);
        });
        return;
    }
    // (One of a few words: picked from them, never typed blind.)
    if (const std::span<const char* const> words = config_choices(key); !words.empty()) {
        std::vector<std::string> shown;
        for (const char* w : words) shown.push_back(std::string(w) + (now.kind == ConfigValue::kText && now.text == w ? "  (now)" : ""));
        find_choose_item(key, shown, [this, key, words](int i) {
            if (i < 0) return;
            ConfigValue v;
            v.kind = ConfigValue::kText;
            v.text = words[static_cast<size_t>(i)];
            settings_write(key, &v);
        });
        return;
    }
    find_choose(kFindInput, key, typed_of(now), [this, key, kind = now.kind](const std::string& typed) {
        ConfigValue v;
        v.kind = kind;
        const std::string_view t = trim(typed);
        if (kind == ConfigValue::kNumber) {
            char* end = nullptr;
            const std::string s(t);
            v.number = std::strtod(s.c_str(), &end);
            if (s.empty() || *end) return notify(key + ": not a number", kError);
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
        settings_write(key, &v);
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
    overrides_stamp_ = stamp_of(path);
    if (opt_.clean) return;
    std::string text;
    if (!fs_read(path, &text, 4u << 20)) return;
    OverridesFile f = overrides_parse(text);
    for (const OverridesFile::Line& l : f.settings) override_settings_.push_back({l.key, config_literal(l.value), "overrides.conf:" + std::to_string(l.line)});
    override_profiles_ = std::move(f.profiles);
    for (const std::string& e : f.errors) notify(e, kError);
}

bool App::overrides_check() {
    if (opt_.clean || stamp_of(overrides_path()) == overrides_stamp_) return false;
    overrides_load();
    profiles_check(false);
    apply_config(make_config(all_settings()));
    settings_relay();
    return true;
}

// The override's line in overrides.conf, else init.lua's line for it (where
// it is set there, or its template's line).
void App::open_override(const std::string& key) {
    std::string text;
    const std::string path = overrides_path();
    const u32 line = fs_read(path, &text, 4u << 20) ? overrides_line_of(text, key) : 0;
    if (!line) return open_setting(key);
    lsp().remember_place();  // (Ctrl-O comes back from it)
    if (!open_path(path.c_str()) || pane_->doc->loading) return;
    Editor& ed = pane_->doc->ed;
    const u64 start = ed.buf.line_start(std::min<u64>(line - 1, ed.buf.line_count() - 1));
    const std::string here = ed.buf.text(start, std::min<u64>(ed.line_end(ed.buf.line_of(start)) - start, 4096));
    size_t at = here.find('=');  // (at its value, as init.lua's line is opened)
    at = at == std::string::npos ? 0 : std::min(here.find_first_not_of(' ', at + 1), here.size());
    ed.move_to(start + at, false);
    scroll_to_cursor(true);
    dirty_ = true;
}

// The setting made (nullptr: its line taken out) in overrides.conf, which
// is data: read again and put into effect at once, no script run. Where a
// layer above it (a workspace's, a profile, the project's) or, taken out,
// init.lua still makes it otherwise, that is said.
void App::settings_write(const std::string& key, const ConfigValue* v) {
    if (v) {
        Config probe = cfg_;
        if (const std::string wrong = config_set(probe, {key, config_literal(*v), "Settings"}); !wrong.empty()) return notify(wrong, kError);
    }
    const std::string path = overrides_path();
    // overrides.conf open in a tab: the line put there (and saved, if it
    // had no changes of its own).
    Doc* open = nullptr;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (!d->ed.path.empty() && !d->read_only && full_path(d->ed.path) == full_path(path)) open = d.get();
    if (open) {
        Editor& ed = open->ed;
        const bool changes = ed.modified();
        const std::string was = ed.buf.text(0, ed.buf.size());
        const std::string now = overrides_set(was, key, v);
        if (now != was) {
            size_t a = 0;
            while (a < was.size() && a < now.size() && was[a] == now[a]) ++a;
            size_t b = 0;
            while (b < was.size() - a && b < now.size() - a && was[was.size() - 1 - b] == now[now.size() - 1 - b]) ++b;
            ed.replace(a, was.size() - b, now.substr(a, now.size() - a - b));
        }
        if (changes) return notify("overrides.conf has changes not saved: the setting is put there, to be saved with them");
        std::string err;
        if (now != was && !ed.save(&err)) return tell(SDL_MESSAGEBOX_ERROR, err.c_str());
        open->disk_stamp = stamp_of(full_path(ed.path));
    } else {
        std::string was;
        fs_read(path, &was, 4u << 20);
        const std::string now = overrides_set(was, key, v);
        std::string err;
        if (now != was && (!fs_mkdirs(parent_of(path), &err) || !fs_write(path, now, &err))) return tell(SDL_MESSAGEBOX_ERROR, ("cannot save: " + path + " (" + err + ")").c_str());
    }
    overrides_load();
    profiles_check(false);
    apply_config(make_config(all_settings()));
    settings_relay();
    const std::string from = setting_from(key);
    if (v && config_lua(config_get(cfg_, key)) != config_lua(*v) && !from.empty() && !from.starts_with("overrides.conf"))
        notify(key + " is also set in " + from + ", which wins over overrides.conf");
    else if (!v && !from.empty())
        notify(key + " is still set in " + from + " (" + config_lua(config_get(cfg_, key)) + ")");
    dirty_ = true;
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
    cmds.own("Put the blit command on the PATH", {}, [this] { instances().install_command(); });
}

}  // namespace blit
