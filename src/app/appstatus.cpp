// The status bar: a row across the bottom of the window, under the splits
// and the side panel. On the left Vim's mode (with modal editing), the
// repository (the branch, how far it is ahead of and behind the one it
// follows, the lines of this file changed since the last commit, how many
// files are changed) and the file (its path in the project folder, unsaved
// or read only); on the right what a script put there (blit.ui.status), the
// language server's problems, a Python file's project's Python, the
// cursor's line and column, a prose file's words, the indentation, the line endings, the language
// and its server ("(no colours)" when the language's grammar is not
// installed). A click on the repository opens the Git tab of the side
// panel, one on the problems the Problems tab; one on the line and column
// opens Go to line, one on the Python the Pythons to choose from, and one on
// the indentation, the line endings or the language a small list that
// changes it for the file. What is under way (a task's run and how far its
// steps have got, a language server's work, blit's notes of what it is
// doing) is one part on the right, the newest and how many more ("⟳ Build
// 412/1290 +2"); a click opens the Messages tool window, what is under way
// listed at its top over everything said, each at its time. A large file on its way from another machine
// says how much of it has come ("loading 12 of 40 MB…": the file in front;
// another, by its name), and a click there stops it. On the start screen it
// names the project folder and the settings file instead.
//
// Its cells are made again only when something it shows has changed; a
// frame that changes nothing in it costs a comparison of a few numbers.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "amount.hpp"
#include "app.hpp"
#include "appcommands.hpp"
#include "appconfigsync.hpp"
#include "appdebug.hpp"
#include "appmatlab.hpp"
#include "appplugins.hpp"
#include "applsp.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appshare.hpp"
#include "appdiag.hpp"
#include "appgitlab.hpp"
#include "appgitmore.hpp"
#include "apppr.hpp"
#include "appnotebook.hpp"
#include "apparch.hpp"
#include "apppython.hpp"
#include "appslurm.hpp"
#include "appgpu.hpp"
#include "appjson.hpp"
#include "appmessages.hpp"
#include "appencoding.hpp"
#include "appliterate.hpp"
#include "appnoterun.hpp"
#include "appscriptdocs.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "encoding.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "hops.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "paintnote.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "treehost.hpp"
#include "scripthooks.hpp"
#include "termtabs.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"
#include "vim.hpp"
#include "wordcount.hpp"
#include "wake.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

enum Action : u8 { kNone, kGitTab, kProblemsTab, kReconnect, kSettings, kGoLine, kIndent, kLineEnds, kLanguage, kPython, kStopFetch, kGrammar, kScript, kServers, kEncoding, kCiChecks, kServerDown, kProgress, kConfigSync, kMaximized, kSizeLocked, kFromNote };

// The bar's tones (Popup::tones), behind Vim's mode: the muted ink's in
// Normal and Command mode, the accent's in the modes that change the text.
enum : u32 { kToneMuted = 1, kToneAccent = 2, kToneHost = 3 };  // (and the machine's own colour behind its name)

// One part of the bar: its text, its ink, what a click on it does, how many
// blank columns come before it (after the first), and (on the right) how
// soon it goes when there is not room for all: the lowest first.
struct Seg {
    std::string text;
    Ink in = ink::kMuted;
    Action action = kNone;
    u32 gap = 2;
    int keep = 0;
    bool shrink = false;  // a path's folders: shortened from the start before anything goes
    u32 tone = 0;         // a lit run behind it, in this of the bar's tones (0: none)
    u32 least = 0;        // the columns it takes at the least (the mode's: the longest name's, so that what follows stays put)
    u32 icon = 0;         // the bytes of its text that are an icon and its space (the font's, where it has one)
    // In the studio frame: an icon drawn in its place (UiIcon; -1 none) and
    // the bytes of the text it stands for; and where it was put (columns).
    int ui_icon = -1;
    u32 skip = 0;
    u32 at = 0, span = 0;
    std::string script{};  // a plugin's item: its id (kScript)
    bool timing = false;   // a measure of time (a connection's latency): left out of status_dump, whose tests cannot know it
};
constexpr u64 kWordsMost = 1u << 20;  // bytes of a prose file whose words are counted as it is typed in
constexpr float kStatusPt = 12;  // (the studio frame's bar: its text, in points)

}  // namespace

// A language's name as people write it ("C++" for "cpp"): the name its
// grammar gives it (in the settings, or built in), or one from this list;
// one not listed with a capital.
std::string language_name(const std::string& id, std::span<const GrammarSource> own) {
    for (const std::span<const GrammarSource> list : {own, std::span<const GrammarSource>(builtin_grammars())})
        for (const GrammarSource& g : list)
            if (g.name == id && !g.display.empty()) return g.display;
    if (const TextReader* r = text_reader(id)) return r->name;
    static const struct {
        const char* id;
        const char* name;
    } names[] = {{"cpp", "C++"},   {"c", "C"},         {"json", "JSON"},   {"toml", "TOML"},
                 {"yaml", "YAML"}, {"bash", "Shell"},  {"cmake", "CMake"}, {"make", "Makefile"}};
    for (const auto& n : names)
        if (id == n.id) return n.name;
    std::string out = id;
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 32);
    for (char& c : out)
        if (c == '_') c = ' ';
    return out;
}

namespace {

// A .h among C's sources and no C++'s (its folder, the one above, and that
// one's src and include): C's header, not C++'s, whatever the grammar is.
bool c_header(const std::string& path) {
    if (!path.ends_with(".h") || is_remote(path)) return false;
    const std::string dir = parent_of(path), up = parent_of(dir);
    bool c = false;
    for (const std::string& d : {dir, up, up + "/src", up + "/include"})
        for (const FsEntry& e : fs_list(d)) {
            if (e.dir) continue;
            const std::string& n = e.name;
            if (n.ends_with(".cpp") || n.ends_with(".cc") || n.ends_with(".cxx") || n.ends_with(".hpp") || n.ends_with(".hh") || n.ends_with(".cu") || n.ends_with(".mm")) return false;
            c = c || n.ends_with(".c");
        }
    return c;
}

std::string count_text(u64 n) {
    char b[32];
    std::snprintf(b, sizeof b, "%llu", static_cast<unsigned long long>(n));
    return b;
}

// Vim's mode as the bar names it.
const char* mode_name(Vim::Mode m) {
    switch (m) {
        case Vim::kInsert: return "INSERT";
        case Vim::kReplace: return "REPLACE";
        case Vim::kVisual: return "VISUAL";
        case Vim::kVisualLine: return "V-LINE";
        case Vim::kVisualBlock: return "V-BLOCK";
        case Vim::kCommand: return "COMMAND";
        default: return "NORMAL";
    }
}
constexpr u32 kModeCols = 7;  // the longest of those names

}  // namespace

struct App::StatusUi {
    u64 key = 0;
    TextBox box;
    std::vector<Seg> left, right;
    // Where each part landed, for clicks: [c0, c1) and what it does.
    struct Spot {
        u32 c0, c1;
        Action action;
        std::string_view text;  // (its part's, in left or right: they stay as they are until the spots are made again)
        std::string_view script;  // (a plugin's item's id, as text is)
    };
    std::vector<Spot> spots;
    // Where the cursor is: what it was made from, its part in `right`, and
    // the columns it took.
    u64 at_key = 0;
    size_t at_seg = ~size_t{0};
    u32 at_c0 = 0, at_w = 0;
    // The language of a file, kept for it (it looks at the file's name and
    // first line), and whether its grammar is missing (that looks at the disk).
    u64 lang_doc = ~0ull, colours_key = ~0ull;
    std::string lang_path, lang, lang_chosen;
    bool no_colours = false, c_header = false;
    // The project folder a file is shown in while the side panel has none:
    // the one the panel would open at, kept for the file (finding it looks
    // at the disk).
    u64 base_doc = ~0ull;
    std::string base_path, base;
    // The language server's problems in the file, counted once for each set
    // of them (and of the build's, which may have found some of them too).
    u64 diag_gen = ~0ull, diag_doc = ~0ull, diag_build = ~0ull;
    size_t errors = 0, warnings = 0;
    // A prose file's words, and those of what is selected in it: counted
    // once for each text and selection (words_text).
    struct Words {
        u64 doc = ~0ull, rev = ~0ull, lo = 0, hi = 0, all = 0, some = 0;
    } words;
    std::string words_text;  // ("": none told)
    u64 fetch = 0;  // the file on its way from another machine that a click on it stops (Remote::fetches)
    float tones[8][4] = {};  // (Popup::tones)
    float host_tone[4] = {};  // the machine's colour behind its name (alpha 0: none)
};

int App::status_px() const {
    if (!cfg_.status_bar || !font_ || focus_mode_ || !chrome_here()) return 0;
    if (studio_on()) return std::max(font_->cell_h() + font_->cell_h() / 4, pt(26));
    return font_->cell_h() + font_->cell_h() / 4;
}

void App::status_layout(int w, int h, FrameDesc& fd) {
    const int tall = status_px();
    if (!tall || fd.popup_count >= std::size(fd.popups)) return;
    if (!status_) status_ = std::make_shared<StatusUi>();
    StatusUi& u = *status_;
    Font& font = *font_;
    const Look l = look();
    const int cw = font.cell_w(), ch = font.cell_h(), pad_x = l.edge;
    const u32 cols = static_cast<u32>(std::max(1, (w - 2 * pad_x) / cw));
    Doc& d = *pane_->doc;
    const Editor& ed = d.ed;
    // (A terminal's tab, a profile's, a picture's, a PDF's and waves' have no
    // lines and columns of their own, and nothing for Vim's modes to do; nor
    // has a view blit made and drew without line numbers, a dashboard, the
    // Sizes, the stack's depth: its own words, not a file's place and language.)
    const bool view = d.no_numbers && d.read_only && ed.path.empty() && !d.title.empty();
    const bool text = (d.has_own_text() || d.md) && !view;
    // (A view blit made, read only: the debug console, the memory, a dashboard,
    // a listing in its cache: no indentation or line ends of a file's.)
    static const std::string cache = cache_dir();
    const bool generated = (d.read_only && d.given.empty() && (ed.path.empty() || ed.path.starts_with(cache))) || debug().console_doc(d);
    const bool start = start_shown();  // the start screen, or its New project tab: the project folder and the settings file
    const bool page = d.report || d.settings;  // (a report blit wrote, the settings screen: read, no mode, place or language to show)
    const bool modal = cfg_.modal && text && !start && !page;
    const bool round = l.pill > 0;
    const std::string* root = panel_root();
    // In the studio frame its words are in the UI typeface over empty cells,
    // each part as many columns as its words take.
    const bool ui = ui_ && studio_on();
    const int icon_px = pt(14), icon_gap = pt(5);
    auto wid = [&](const Seg& s) -> u32 {
        if (!ui) return width_of(s.text);
        const std::string_view shown = std::string_view(s.text).substr(std::min<size_t>(s.skip, s.text.size()));
        const int px = (shown.empty() ? 0 : ui_->text_w(shown, kStatusPt, (s.in.style & Font::kBold) != 0)) + (s.ui_icon >= 0 ? icon_px + (shown.empty() ? 0 : icon_gap) : 0);
        return static_cast<u32>((px + cw - 1) / cw);
    };

    // Everything it shows, in a few numbers: when they are as they were, so are the cells.
    u64 key = kFnvStart;
    auto mix = [&](u64 v) { key = fnv1a_step(key, v); };
    const u64 path_hash = std::hash<std::string>{}(ed.path);
    mix(d.id);
    mix(ed.modified() ? 1 : 0);
    mix(d.read_only ? 1 : 0);
    mix(d.vendor_locked() ? 1 : 0);
    mix(MatlabFeature::app_fixed(d) ? 1 : 0);
    mix(d.loading ? 1 : 0);
    mix(script_docs().saving(d.id) ? 1 : 0);
    mix(remote_gen_);
    mix(cfg_.host_colors ? 1 : 2);
    const std::string ci = cfg_.git ? git_more().ci_status_text() : std::string();  // (the branch's checks, asked of gh a minute apart)
    mix(std::hash<std::string>{}(ci));
    for (const std::shared_ptr<Remote>& r : Remote::all()) mix(static_cast<u64>(r->latency_ms() + 2));  // (each connection's latency, as shown)
    mix(path_hash);
    mix(ed.path.empty() || d.table ? std::hash<std::string>{}(d.title) : 0);  // (a tab with no file is named by its title, which may change: a terminal's, a serial port's "(gone)"; so is a table blit wrote)
    // (Whether the colours are missing: what that depends on, as one number. The disk is looked at only when it changes.)
    const u64 colours = ((((d.id * 1000003 + path_hash) * 1000003 + grammars_gen_) * 4 + (d.syntax.active() ? 2 : 0) + (cfg_.syntax ? 1 : 0)) * 1000003) ^
                        std::hash<std::string>{}(d.lang);
    mix(colours);
    mix(ed.crlf() ? 1 : 0);
    mix(git().gen());
    mix(arch().gen());
    mix(d.hunks_gen);
    mix(lsp_->diagnostics_generation() * 1000003 + lsp_->state_generation());
    mix(build_counts_.prob_gen);
    mix(std::hash<std::string>{}(script_status_));
    mix(plugins().script_status_gen());
    mix(d.indent_tabs ? indent_step() + 1000 : indent_step());
    mix(cols);
    mix(font.generation());
    mix(start ? 1 : 0);
    mix(modal ? vim_->mode() + 1u : 0);
    mix(round ? 1 : 0);
    mix(ui ? 1 : 0);
    mix(root ? std::hash<std::string>{}(*root) : 0);
    bool kernel_lost = false;
    std::string kernel = start ? std::string() : notebooks().kernel_status(d, &kernel_lost);  // (a notebook's)
    if (kernel.empty() && !start) kernel = note_run().status(d, &kernel_lost);  // (a note's cells')
    mix(std::hash<std::string>{}(kernel));
    mix(python().gen());  // (the project's Python, named for a Python file)
    const std::string job = slurm().jobs_word();  // (the latest batch job still in the queue)
    mix(std::hash<std::string>{}(job));
    const std::string shared = sharing().word();  // (a shared session: sharing, and how many guests; or joined)
    mix(std::hash<std::string>{}(shared));
    const std::string gpu = gpu_dumps().word();  // (gpu.status: the GPU's busy and VRAM while a run or a debugging session is live)
    mix(std::hash<std::string>{}(gpu));
    const std::string focus = dbg().debug_gpu_focus();  // (stopped in a GPU wave: which, and its lane)
    mix(std::hash<std::string>{}(focus));
    const std::string armed = hardware_word();  // (hardware armed for scripts: the minutes left)
    mix(std::hash<std::string>{}(armed));
    const std::string from_note = start ? std::string() : literate().note_of(d);  // (a source file a note writes: that note)
    mix(std::hash<std::string>{}(from_note));
    const std::string locked = split_lock_word(*pane_);  // (the split's size, kept)
    mix(std::hash<std::string>{}(locked));
    mix(pane_->maximized ? 1 : 0);
    const std::string config = config_sync().word(font.has(0x2191) && font.has(0x2193));  // (git.config_status: blit's own configuration, committed and pushed or not)
    mix(std::hash<std::string>{}(config));
    // What is under way, said in one place (a build's run, a language
    // server's work, notes such as "Reading the stack usage…"): the newest,
    // and how many more. A click opens them out (progress_show).
    std::string doing, doing_time, doing_more;
    if (!start) {
        const std::vector<RunningJob> jobs = progress_jobs();
        if (!jobs.empty()) {
            const char* busy = font.has(0x27F3) ? "\xE2\x9F\xB3 " : font.has(0x21BB) ? "\xE2\x86\xBB " : font.has(0x25CC) ? "\xE2\x97\x8C " : "* ";  // ⟳, ↻, ◌, or *
            // (How far it is, and what is left of the room for its name.)
            const RunningJob& j = jobs.front();
            const std::string far = j.progress.empty() ? std::string() : (j.kind == "task" ? " " : ": ") + fit_text(j.progress, 24);
            doing = busy + fit_text(j.name, std::max<u32>(12, 36 - std::min<u32>(24, width_of(far)))) + far;
            if (const u64 ran = now_ns() - j.since_ns; ran >= 1'000'000'000ull) doing_time = running_time(ran);
            if (jobs.size() > 1) doing_more = "+" + std::to_string(jobs.size() - 1);
        }
    }
    mix(std::hash<std::string>{}(doing));
    mix(std::hash<std::string>{}(doing_time));
    mix(std::hash<std::string>{}(doing_more));
    // And apart from those, where the cursor is and what is selected (the
    // text's revision for what that holds): when only these change, as with
    // every key typed, and the words for them are as wide as they were, they
    // are written over their old place and nothing else is made again.
    u64 at_key = kFnvStart;
    auto mix_at = [&](u64 v) { at_key = fnv1a_step(at_key, v); };
    mix_at(ed.revision());
    mix_at(pane_->cur_line);
    mix_at(pane_->cur_col);
    mix_at(ed.anchor() ^ (ed.cursor() << 1));
    u64 vlo = 0, vhi = 0;
    const bool visual = vim_selection(&vlo, &vhi);
    mix_at(visual ? vlo * 31 + vhi : 0);
    if (!start && (u.lang_doc != d.id || u.lang_path != ed.path || u.lang_chosen != d.lang)) {
        u.lang_doc = d.id;
        u.lang_path = ed.path;
        u.lang_chosen = d.lang;
        u.lang = file_language();
        u.c_header = u.lang == "cpp" && d.lang.empty() && c_header(full_path(ed.path));
    }
    // (Prose: its words, or how many of them are selected. Not a large file's, which every key typed would read whole.)
    u.words_text.clear();
    if (text && !start && !page && !generated && !d.loading && prose_language(u.lang) && ed.buf.size() <= kWordsMost) {
        StatusUi::Words& had = u.words;
        const bool other = had.doc != d.id || had.rev != ed.revision();
        const u64 lo = ed.multi() ? 0 : visual ? vlo : std::min(ed.anchor(), ed.cursor()), hi = ed.multi() ? 0 : visual ? vhi : std::max(ed.anchor(), ed.cursor());
        if (other) had.all = word_count(ed.buf.text(0, ed.buf.size()));
        if (other || had.lo != lo || had.hi != hi) had.some = hi > lo ? word_count(ed.buf.text(lo, hi - lo)) : 0;
        had.doc = d.id, had.rev = ed.revision(), had.lo = lo, had.hi = hi;
        u.words_text = (hi > lo ? count_text(had.some) + " of " : std::string()) + count_text(had.all) + (had.all == 1 ? " word" : " words");
    }
    mix(std::hash<std::string>{}(u.words_text));
    auto at_text = [&] {
        std::string at = "Ln " + count_text(pane_->cur_line + 1) + ", Col " + count_text(static_cast<u64>(pane_->cur_col) + 1);
        u64 lo = visual ? vlo : std::min(ed.anchor(), ed.cursor()), hi = visual ? vhi : std::max(ed.anchor(), ed.cursor());
        if (ed.multi()) {  // (more carets than one: how many, for what one has selected says little)
            at += " (" + count_text(ed.carets().size() + 1) + " carets)";
        } else if (hi > lo) {
            const u64 l0 = ed.buf.line_of(lo), l1 = ed.buf.line_of(hi);
            if (l1 > l0) {  // (whole lines, Visual Line mode's too, end at the next one's start, which is not of them)
                const u64 n = l1 - l0 + (hi > ed.buf.line_start(l1));
                at += " (" + count_text(n) + (n == 1 ? " line)" : " lines)");
            } else if (hi - lo <= 65536) {  // (characters, counted; a longer stretch is told in bytes)
                const std::string t = ed.buf.text(lo, hi - lo);
                u64 chars = 0;
                for (const char c : t) chars += (static_cast<u8>(c) & 0xC0) != 0x80;
                at += " (" + count_text(chars) + " selected)";
            } else {
                at += " (" + size_text(hi - lo) + " selected)";
            }
        }
        return at;
    };
    if (key == u.key && at_key != u.at_key && u.at_seg < u.right.size()) {
        std::string at = at_text();
        if (wid(Seg{at}) == u.at_w) {
            if (!ui) put(u.box, font, 0, u.at_c0, at, ink::kMuted);
            Seg& s = u.right[u.at_seg];
            s.text = std::move(at);
            for (StatusUi::Spot& spot : u.spots)
                if (spot.action == kGoLine) spot.text = s.text;
            u.at_key = at_key;
        }
    }
    if (key != u.key || at_key != u.at_key) {
        u.key = key;
        u.at_key = at_key;
        u.left.clear();
        u.right.clear();
        u.host_tone[3] = 0;
        // A path as its folders (muted, and shortened from their start first
        // when there is not room) and its name.
        auto add_path = [&](const std::string& path, u32 gap) {
            const size_t slash = path.rfind('/');
            if (slash == std::string::npos || slash + 1 == path.size()) {
                u.left.push_back({path, ink::kStrong, kNone, gap});
                return;
            }
            u.left.push_back({path.substr(0, slash + 1), ink::kMuted, kNone, gap, 0, true});
            u.left.push_back({path.substr(slash + 1), ink::kStrong, kNone, 0});
        };

        // The plugins' items (blit.status.add): on the right, kept by their
        // priority; on the left, after the file. The start screen's too.
        auto add_plugins = [&] {
            for (const ScriptStatus& it : plugins().script_status_items()) {
                if (it.text.empty()) continue;
                Seg seg{it.text, Ink{it.ink, it.style}, it.clickable ? kScript : kNone, 2, it.priority};
                seg.script = it.id;
                (it.left ? u.left : u.right).push_back(std::move(seg));
            }
        };

        if (start) {
            // The start screen has no file: the folder it opens things in,
            // and the settings file (a click opens it).
            std::string folder = root ? *root : default_workdir();
            folder = tilde_path(folder);
            add_path(folder, 2);
            std::string settings = init_path_;
            settings = tilde_path(settings);
            if (fs_kind(init_path_) != 1) settings += " (not made yet)";  // (a click makes it, from the template)
            u.right.push_back({std::move(settings), ink::kMuted, kSettings, 2, 1});
            add_plugins();
        } else {
            const GitSummary g = git().summary();  // (git's generation above says when this changes)

            // Vim's mode, first, on a lit run of its own.
            if (modal) {
                const Vim::Mode m = vim_->mode();
                const bool resting = m == Vim::kNormal || m == Vim::kCommand;
                Seg s{mode_name(m), resting ? ink::kHeading : ink::kAccentStrong};
                s.tone = resting ? kToneMuted : kToneAccent;
                s.least = kModeCols + (round ? 1 : 0);
                u.left.push_back(std::move(s));
            }

            // The machine, when the tab in front is on another one (a file's
            // own, a terminal's; for one with neither, the folder's, or the
            // one a file or folder opened could not be reached on), and how
            // its connection is.
            {
                const std::string& own = d.term ? TermTabs::folder(*d.term) : ed.path;
                std::string host, there;
                if (split_remote(own, &host, &there) || (own.empty() && ((root && split_remote(*root, &host, &there)) || !(host = remote().unreached()).empty()))) {
                    std::shared_ptr<Remote> r;
                    for (const std::shared_ptr<Remote>& c : Remote::all())
                        if (c->host() == host) r = c;
                    const bool tree = tree_address(host);  // (a commit's or an image's: no connection to speak of)
                    const Remote::State st = tree ? Remote::kReady : r ? r->state() : Remote::kConnecting;
                    const char* icon = font.has(0x21C4) ? "\xE2\x87\x84 " : "";
                    Seg s;
                    s.action = kNone;
                    s.icon = static_cast<u32>(std::strlen(icon));
                    if (s.icon) s.ui_icon = static_cast<int>(UiIcon::kServer), s.skip = s.icon;
                    if (float rgb[3]; remote().host_rgb(host, rgb)) {  // (its own colour behind its name, as behind its tabs' icons)
                        s.tone = kToneHost;
                        u.host_tone[0] = rgb[0], u.host_tone[1] = rgb[1], u.host_tone[2] = rgb[2], u.host_tone[3] = 1;
                    }
                    if (st == Remote::kReady) {
                        s.text = icon + (tree ? tree_label(host) + " (read only)" : hop_label(host));
                        s.in = ink::kText;
                    } else if (st == Remote::kFailed && r->retrying()) {  // (made again by itself: a click tries now)
                        s.text = std::string(icon) + "reconnecting to " + hop_label(host) + "\xE2\x80\xA6";
                        s.in = ink::kMuted;
                        s.action = kReconnect;
                    } else if (st == Remote::kFailed) {
                        const std::string why = r->error();  // (ssh, or docker, not installed here: said, and not "not connected")
                        s.text = icon + hop_label(host) + (r->stopped()                                      ? ": agent stopped (connect again)"
                                                : why.find(" is not installed on ") != std::string::npos ? ": " + why
                                                                                                          : ": not connected (connect again)");
                        s.in = ink::kError;
                        s.action = kReconnect;
                    } else {
                        const std::string how = r ? r->progress() : std::string();
                        s.text = icon + (how.empty() ? "connecting to " + hop_label(host) : how) + "\xE2\x80\xA6";
                        s.in = ink::kMuted;
                    }
                    u.left.push_back(std::move(s));
                    // Its latency (the round trip of the pings the connection
                    // makes), muted while it is short, as a warning once a
                    // keystroke there would be felt to wait.
                    if (const i64 ms = st == Remote::kReady && r ? r->latency_ms() : -1; ms >= 0)
                        u.left.push_back({.text = std::to_string(ms) + " ms", .in = ms >= 300 ? ink::kWarning : ink::kMuted, .action = kNone, .gap = 1, .timing = true});
                }
            }

            // The repository: the branch, and how it stands with the one it follows.
            if (g.repo) {
                const char* branch_icon = font.has(0xE0A0) ? "\xEE\x82\xA0 " : "\xE2\x8E\x87 ";  // (the Git tab's too; ⎇ from a fallback face where the font has neither)
                u.left.push_back({std::string(branch_icon) + (g.branch.empty() ? "(" + g.head + ")" : g.branch), ink::kText, kGitTab});
                u.left.back().icon = static_cast<u32>(std::strlen(branch_icon));
                u.left.back().ui_icon = static_cast<int>(UiIcon::kBranch), u.left.back().skip = u.left.back().icon;
                std::string how;
                auto also = [&](const std::string& part) {
                    if (!how.empty()) how += ' ';
                    how += part;
                };
                if (g.ahead > 0) also((font.has(0x2191) ? "\xE2\x86\x91" : "+") + count_text(static_cast<u64>(g.ahead)));
                if (g.behind > 0) also((font.has(0x2193) ? "\xE2\x86\x93" : "-") + count_text(static_cast<u64>(g.behind)));
                if (g.merging) also("merging");
                if (!how.empty()) u.left.push_back({std::move(how), ink::kMuted, kGitTab, 1});
                // The branch's pull request and its CI checks (the Git tab's
                // word on them, "#12 ✓3 ✗1"; GitLab's, "!7 ✗"): red while one has
                // failed; a click opens the pull request's tab, its checks
                // listed, or the pipeline's.
                if (!ci.empty()) u.left.push_back({ci, ci.find("\xE2\x9C\x97") != std::string::npos ? ink::kError : ink::kMuted, kCiChecks, 1});
                // This file's lines that differ from the last commit.
                u64 added = 0, changed = 0, removed = 0;
                for (const GitHunk& k : d.hunks) {
                    if (k.kind == GitHunk::kAdded) added += k.count;
                    else if (k.kind == GitHunk::kModified) changed += k.count;
                    else removed += k.removed;
                }
                u32 gap = 2;  // (one between the counts)
                if (added) u.left.push_back({"+" + count_text(added), ink::kAdded, kGitTab, std::exchange(gap, 1u)});
                if (changed) u.left.push_back({"~" + count_text(changed), ink::kChanged, kGitTab, std::exchange(gap, 1u)});
                if (removed) u.left.push_back({(font.has(0x2212) ? "\xE2\x88\x92" : "-") + count_text(removed), ink::kRemoved, kGitTab, std::exchange(gap, 1u)});
                if (g.changed && g.untracked == g.changed)  // (all of them new: said so)
                    u.left.push_back({count_text(g.changed) + (g.changed == 1 ? " new file" : " new files"), ink::kMuted, kGitTab});
                else if (g.changed)
                    u.left.push_back({count_text(g.changed) + (g.changed == 1 ? " file changed" : " files changed"), ink::kMuted, kGitTab});
            }
            // The file: its path in the project folder when it is in it, else
            // with ~ for the home folder. The project folder is the side
            // panel's, or, before it has one, the one it would open at for
            // this file (the same whether git has answered or not); a file on
            // another machine has none until a folder there is opened (finding
            // one would ask that machine).
            {
                std::string path = !d.given.empty() ? d.given : ed.path.empty() ? (d.title.empty() ? std::string("untitled") : d.title) : full_path(ed.path);
                // (a table blit wrote for what it shows, a report's or a comparison's in its cache, a kernel's value: named by its tab, not by that file)
                const std::string own = cache_dir() + "/";
                const bool made = !ed.path.empty() && !d.title.empty() && d.table &&
                                  (path.starts_with(own) || path.substr(path.find_last_of('/') + 1).starts_with("blit-value-"));
                if (made) path = d.title;
                const std::string* base = root;
                if (!base && !ed.path.empty() && !is_remote(path)) {
                    if (u.base_doc != d.id || u.base_path != ed.path) {
                        u.base_doc = d.id;
                        u.base_path = ed.path;
                        u.base = default_workdir();
                    }
                    base = &u.base;
                }
                std::string base_full;  // (a folder named as "." or another relative path: the path it is)
                if (base && !base->empty() && (base->front() != '/' || base->ends_with("/.") || base->back() == '/') && !is_remote(*base)) {
                    base_full = full_path(*base);
                    if (base_full.ends_with("/.")) base_full.resize(base_full.size() - 2);
                    while (base_full.size() > 1 && base_full.back() == '/') base_full.pop_back();
                    base = &base_full;
                }
                std::string host, there;
                if (made) {
                } else if (!ed.path.empty() && base && !base->empty() && path.size() > base->size() + 1 && path.starts_with(*base) && path[base->size()] == '/') {
                    path.erase(0, base->size() + 1);
                } else if (split_remote(path, &host, &there)) {  // (on another machine, whose name is shown already: ~ for the home folder there)
                    path = there;
                    for (const std::shared_ptr<Remote>& c : Remote::all())
                        if (const std::string home_dir = c->host() == host ? c->home() : std::string();
                            !home_dir.empty() && path.size() > home_dir.size() + 1 && path.starts_with(home_dir) && path[home_dir.size()] == '/')
                            path = "~" + path.substr(home_dir.size());
                } else if (!ed.path.empty()) {
                    path = tilde_path(path);
                }
                add_path(path, g.repo ? 3 : 2);  // (a little more between the repository and the file)
                if (!from_note.empty()) u.left.push_back({"from " + std::string(path_base(from_note)), ink::kMuted, kFromNote, 2});  // (a click: that line of the note)
                // A large file on its way from another machine (remote_gen_
                // says when this changes): this one, or the latest of others.
                const std::vector<RemoteFetch> fetching = Remote::fetches();
                const RemoteFetch* coming = nullptr;
                for (const RemoteFetch& f : fetching)
                    if (!coming || coming->path != ed.path) coming = &f;
                u.fetch = coming ? coming->id : 0;
                const bool mine = coming && coming->path == ed.path;
                const std::string how = coming ? count_text(coming->done >> 20) + " of " + count_text((coming->total + (1u << 20) - 1) >> 20) + " MB\xE2\x80\xA6" : std::string();
                if (mine) u.left.push_back({"loading " + how, ink::kMuted, kStopFetch, 2});
                else if (d.loading) u.left.push_back({"loading\xE2\x80\xA6", ink::kMuted, kNone, 2});
                else if (remote().saving(d.id) || script_docs().saving(d.id)) u.left.push_back({"saving\xE2\x80\xA6", ink::kMuted, kNone, 2});  // (remote_gen_ says when this changes)
                else if (formatting(d.id)) u.left.push_back({"formatting\xE2\x80\xA6", ink::kMuted, kNone, 2});  // (and when this does: format_soon)
                else if (remote().save_queued(d.id)) u.left.push_back({"saved once " + (split_remote(ed.path, &host, &there) ? hop_label(host) : std::string("its machine")) + " is back", ink::kWarning, kNone, 2});
                else if (d.hunk_tab) u.left.push_back({"+ added  - taken away  " + key_symbols("Cmd+S", font) + " stage", ink::kMuted, kNone, 2});
                else if (d.merge) u.left.push_back({"t theirs  y yours  T Y all of them  b both  e each  x undo  a all simple  c ancestor  ] [ conflicts  " + key_symbols("Cmd+S", font) + " save", ink::kMuted, kNone, 2});  // (a merge's keys: read only, but for these)
                else if (d.read_only && (d.has_own_text() || d.md) && !d.settings) u.left.push_back({"read only", ink::kMuted, kNone, 2});  // (the settings' page: changed with Enter, not typed into)
                else if (d.vendor_locked()) u.left.push_back({d.vendored == "generated" ? "generated, read only" : d.vendored == "binary" ? "binary, read only" : "vendored, read only", ink::kMuted, kNone, 2});
                else if (MatlabFeature::app_fixed(d)) u.left.push_back({"App Designer's, read only", ink::kMuted, kNone, 2});  // (and the callbacks and the app's own functions not)
                else if (ed.modified()) u.left.push_back({font.has(0x25CF) ? "\xE2\x97\x8F" : "*", ink::kAccent, kNone, 1});
                if (coming && !mine) u.left.push_back({"fetching " + coming->path.substr(coming->path.find_last_of('/') + 1) + " " + how, ink::kMuted, kStopFetch, 2});
                // (what it usually changes with, by the history: quiet)
                if (cfg_.git && cfg_.change_coupling && !ed.path.empty() && !d.table && !d.pcap && !d.wave)
                    if (const std::string n = arch().note(full_path(ed.path)); !n.empty()) u.left.push_back({n, ink::kMuted, kNone, 3});
            }

            // On the right, what is least needed first to go.
            if (pane_->maximized) u.right.push_back({"Maximized", ink::kAccent, kMaximized, 2, 5});  // (a click: every split again)
            if (!locked.empty()) u.right.push_back({locked, ink::kText, kSizeLocked, 2, 3});  // (a click: let go)
            if (!config.empty()) u.right.push_back({config, config_sync().behindhand() ? ink::kText : ink::kMuted, kConfigSync, 2, 1});
            if (!script_status_.empty()) u.right.push_back({script_status_, ink::kText, kNone, 2, 4});  // (the user's own: kept over the indentation and line ends)
            add_plugins();
            if (!job.empty()) u.right.push_back({job, ink::kText, kNone, 2, 3});
            if (!gpu.empty()) u.right.push_back({gpu, ink::kText, kNone, 2, 3});
            if (!shared.empty()) u.right.push_back({shared, ink::kAccent, kNone, 2, 3});
            if (!focus.empty()) u.right.push_back({focus, ink::kAccent, kNone, 2, 3});
            if (!armed.empty()) u.right.push_back({armed, ink::kWarning, kNone, 2, 4});
            if (!doing.empty()) u.right.push_back({doing, ink::kMuted, kProgress, 2, 3});
            if (!doing_time.empty()) u.right.push_back({.text = doing_time, .in = ink::kMuted, .action = kProgress, .gap = 1, .keep = 3, .timing = true});
            if (!doing_more.empty()) u.right.push_back({doing_more, ink::kMuted, kProgress, 1, 3});
            // The problems: the language server's in the open file, and the
            // last build's across files. One both found (in the file, on the
            // same line, as serious) is counted once.
            u32 errors = build_counts_.errors, warnings = build_counts_.warnings;
            bool server_ready = false;
            const std::string* server = lsp_->server_of(d.id, &server_ready);
            if (const std::vector<Diagnostic>* diags = server ? lsp_->diagnostics_of(d.id) : nullptr) {
                if (u.diag_gen != lsp_->diagnostics_generation() || u.diag_doc != d.id || u.diag_build != build_counts_.prob_gen) {
                    u.diag_gen = lsp_->diagnostics_generation();
                    u.diag_doc = d.id;
                    u.diag_build = build_counts_.prob_gen;
                    u.errors = u.warnings = 0;
                    const std::string file = is_remote(ed.path) ? ed.path : full_path(ed.path);
                    std::vector<std::pair<u32, u8>> built;  // (line from 1, severity)
                    for (const BuildProblem& p : builds().build_problems())
                        if (p.path == file) built.emplace_back(p.line, p.severity);
                    std::ranges::sort(built);
                    std::vector<bool> taken(built.size());
                    for (const Diagnostic& x : *diags) {
                        if (x.severity != 1 && x.severity != 2) continue;
                        if (built.empty()) {  // (the usual case: nothing to match, so no line looked up)
                            ++(x.severity == 1 ? u.errors : u.warnings);
                            continue;
                        }
                        const std::pair<u32, u8> at{static_cast<u32>(ed.buf.line_of(std::min(x.start, ed.buf.size())) + 1), x.severity};
                        size_t i = static_cast<size_t>(std::ranges::lower_bound(built, at) - built.begin());
                        while (i < built.size() && built[i] == at && taken[i]) ++i;
                        if (i < built.size() && built[i] == at) {
                            taken[i] = true;
                            continue;
                        }
                        ++(x.severity == 1 ? u.errors : u.warnings);
                    }
                }
                errors += static_cast<u32>(u.errors), warnings += static_cast<u32>(u.warnings);
            }
            // (Nothing, while there is nothing to tell.)
            if (errors || warnings) {
                const char* err = font.has(0x2715) ? "\xE2\x9C\x95 " : "\xC3\x97 ";                                       // ✕, or ×
                const char* warn = font.has(0x26A0) ? "\xE2\x9A\xA0 " : font.has(0x25B2) ? "\xE2\x96\xB2 " : "! ";  // ⚠, or ▲
                u.right.push_back({err + count_text(errors), errors ? ink::kError : ink::kMuted, kProblemsTab, 2, 4});
                u.right.back().ui_icon = static_cast<int>(UiIcon::kError), u.right.back().skip = static_cast<u32>(std::strlen(err));
                u.right.push_back({warn + count_text(warnings), warnings ? ink::kWarning : ink::kMuted, kProblemsTab, 1, 4});
                u.right.back().ui_icon = static_cast<int>(UiIcon::kWarning), u.right.back().skip = static_cast<u32>(std::strlen(warn));
            }
            if (!kernel.empty()) u.right.push_back({kernel, kernel_lost ? ink::kError : ink::kMuted, kNone, 2, 3});
            bool py_missing = false;
            if (const std::string py = start ? std::string() : python().status_text(d, &py_missing); !py.empty())
                u.right.push_back({py, py_missing ? ink::kWarning : ink::kMuted, kPython, 2, 3});  // (a click: another chosen)
            if (text && !page) {
                // (Room kept for the file's longest line number and a column of
                // two figures: what is beside it does not come and go as it moves.)
                Seg at{at_text(), ink::kMuted, kGoLine, 2, 5};
                at.least = width_of("Ln " + count_text(ed.buf.line_count()) + ", Col " + count_text(10));
                u.right.push_back(std::move(at));
                if (!u.words_text.empty()) u.right.push_back({u.words_text, ink::kMuted, kNone, 2, 3});
            }
            // (A tree's: the path of the value its cursor is on, a message's bytes with it.)
            if (std::string value = d.jtree ? json_trees().at(d) : view ? messages().at(d.id) : std::string(); !value.empty()) u.right.push_back({std::move(value), ink::kMuted, kNone, 2, 5});
            const u32 step = text ? indent_step() : 0;
            if (text && !generated) u.right.push_back({d.indent_tabs ? std::string("Tabs") : "Spaces: " + count_text(step), ink::kMuted, kIndent, 2, 2});
            if (text && !generated && d.encoding) u.right.push_back({encoding_name(static_cast<Encoding>(d.encoding)), ink::kMuted, kEncoding, 2, 2});  // (UTF-8, the usual, goes unsaid)
            if (text && !generated) u.right.push_back({ed.crlf() ? "CRLF" : "LF", ink::kMuted, kLineEnds, 2, 2});
            if (u.colours_key != colours) {
                u.colours_key = colours;
                u.no_colours = grammar_missing();
                // (The first time a language shows plain for want of its
                // grammar, said once, with the button that installs it: a
                // fresh install from the sources has none, and "(no colours)"
                // alone is easy to miss. Not in the tests' driven runs, whose
                // output would change, unless they ask: BLIT_OFFER_COLOURS.)
                static std::vector<std::string> offered;
                const bool driven = opt_.drive && !std::getenv("BLIT_OFFER_COLOURS");
                if (u.no_colours && !driven && !u.lang.empty() && std::ranges::find(offered, u.lang) == offered.end()) {
                    offered.push_back(u.lang);
                    notify_act(language_name(u.lang, cfg_.grammars) + " shows no colours: its grammar is not installed (blit builds it with the C compiler, cc)", 0,
                               "Install colours", [this, lang = u.lang] {
                                   const std::vector<GrammarSource> list = grammar_list(cfg_.grammars);
                                   const GrammarSource* src = find_grammar(list, grammar_parser(list, lang));
                                   if (!src || src->repo.empty()) return notify("No grammar is known for " + language_name(lang, cfg_.grammars), 1);
                                   grammars_->set_notify([] { post_wake(Wake::kGrammar); });
                                   grammars_->forgive();
                                   grammars_->request(list, src->name);
                                   notify("Installing the " + language_name(lang, cfg_.grammars) + " grammar\xE2\x80\xA6");
                               });
                }
            }
            if (d.report) u.right.push_back({"Report", ink::kMuted, kNone, 2, 3});  // (one blit wrote is a view too, without the text's place: said all the same)
            if (text && !page) {
                // (A .hip.cpp is C++'s to the grammar and clangd: named as what it is. A .hip is HIP's own.)
                const bool hip = u.lang == "cpp" && ed.path.ends_with(".hip.cpp");
                u.right.push_back({hip ? std::string("HIP") : u.c_header ? std::string("C") : u.lang.empty() ? std::string("Plain text") : language_name(u.lang, cfg_.grammars), ink::kMuted, kLanguage, 2, 3});
                // (What a narrow window drops first: the rest stays where it was without it.)
                // (A click fetches and builds its grammar, as the command does.)
                if (u.no_colours) u.right.push_back({"(no colours)", ink::kMuted, kGrammar, 1, 1});
                if (server && !server->empty()) {  // (the tab's own: none for a tab on no server; what it is busy with, as it says)
                    // (What it is busy with is the progress's: progress_items.)
                    const std::string* busy = server_ready && !cfg_.quiet_progress ? lsp_->progress_of(d.id) : nullptr;
                    std::string named = *server;
                    for (const std::string& other : lsp_->beside_of(d.id)) named += " + " + other;  // (the servers beside it: Ruff beside basedpyright)
                    u.right.push_back({"\xC2\xB7 " + named + (!server_ready ? " (starting)" : busy ? " (" + *busy + ")" : ""), ink::kMuted, kServers, 1, 2});  // (a click: every server, appdiag.cpp)  // (before the language)
                } else if (const Lsp::Down* down = server ? nullptr : lsp_->down_of(d.id)) {
                    // (The server it went without: one that stopped (held back,
                    // or about to start again) or would not start. A click:
                    // restart it, or its log.)
                    const char* how = !down->crashed ? " (would not start)" : down->held ? " (stopped)" : " (restarting)";
                    u.right.push_back({"\xC2\xB7 " + down->shown + how, down->crashed && !down->held ? ink::kMuted : ink::kWarning, kServerDown, 2, 2});
                }
            }
        }

        // Laid out: the left from the start, the right against the end. What
        // does not fit goes: the right's least needed parts first (and what
        // of the left still does not fit is cut, with an ellipsis).
        auto width = [&](const std::vector<Seg>& v) {
            u32 n = 0;
            for (size_t i = 0; i < v.size(); ++i) n += std::max(wid(v[i]), v[i].least) + (i ? v[i].gap : 0);
            return n;
        };
        auto over = [&] { return static_cast<i64>(width(u.left)) + static_cast<i64>(width(u.right)) + 3 - static_cast<i64>(cols); };
        // First the icons (a font's own pictures for a branch, another
        // machine): the words beside them say it without them.
        for (Seg& s : u.left)
            if (s.icon && over() > 0) s.text.erase(0, s.icon), s.icon = 0, s.ui_icon = -1, s.skip = 0;
        // Then the room kept beside the line and column (a narrow window's
        // words are worth more than their staying put).
        for (Seg& s : u.right)
            if (s.action == kGoLine && over() > 0) s.least = 0;
        // Then what is barely needed ("(no colours)": the rest stays as it would be without it).
        for (size_t i = u.right.size(); i-- > 0 && over() > 0;)
            if (u.right[i].keep <= 1) u.right.erase(u.right.begin() + static_cast<std::ptrdiff_t>(i));
        // Then the path's folders, from their start ("…/src/"), and if
        // that is not enough, all of them.
        for (size_t i = 0; i < u.left.size() && over() > 0; ++i) {
            if (!u.left[i].shrink) continue;
            Seg& f = u.left[i];
            const i64 cut = over() + 1;  // (and one column for the "…")
            size_t at = 0;
            for (i64 n = 0; n < cut && at < f.text.size(); ++n) at += decode_utf8(reinterpret_cast<const u8*>(f.text.data()) + at, f.text.size() - at).len;
            at = at > 0 ? f.text.find('/', at - 1) : 0;  // (whole folders go)
            if (at != std::string::npos && at + 1 < f.text.size()) {
                f.text = "\xE2\x80\xA6" + f.text.substr(at);
            } else {
                if (i + 1 < u.left.size()) u.left[i + 1].gap = f.gap;
                u.left.erase(u.left.begin() + static_cast<std::ptrdiff_t>(i));
            }
            break;
        }
        while (!u.right.empty() && over() > 0) {
            auto least = std::min_element(u.right.begin(), u.right.end(), [](const Seg& a, const Seg& b) { return a.keep < b.keep; });
            u.right.erase(least);
        }
        u.box.resize(cols, 1);
        u.spots.clear();
        u32 c = 0;
        for (Seg& s : u.left) s.span = 0;
        for (size_t i = 0; i < u.left.size(); ++i) {
            Seg& s = u.left[i];
            if (i > 0) c += s.gap;
            if (c >= cols) break;
            const u32 c0 = c, room = cols - c;
            if (ui) c = c0 + std::min(wid(s), room), s.at = c0, s.span = c - c0;
            else c = width_of(s.text) <= room ? put(u.box, font, 0, c, s.text, s.in) : put(u.box, font, 0, c, fit_text(s.text, room, s.shrink), s.in);
            if (s.tone) {
                // A lit run, with a column after the text for its rounded end.
                const u32 end = std::min(cols, c + (round ? 1u : 0u));
                for (u32 k = c0; k < end; ++k) u.box.cells[k] |= kCellSelected | (s.tone << kCellDecoShift);
                c = end;
            }
            c = std::max(c, std::min(cols, c0 + s.least));
            if (s.action != kNone) u.spots.push_back({c0, c, s.action, s.text, s.script});
        }
        const u32 right_w = width(u.right);
        c = cols > right_w ? cols - right_w : 0;
        u.at_seg = ~size_t{0};
        for (size_t i = 0; i < u.right.size(); ++i) {
            Seg& s = u.right[i];
            if (i > 0) c += s.gap;
            const u32 c0 = c;
            if (ui) c = c0 + wid(s), s.at = c0, s.span = c - c0;
            else c = put(u.box, font, 0, c, s.text, s.in);
            if (s.action != kNone) u.spots.push_back({c0, c, s.action, s.text, s.script});
            if (s.action == kGoLine) u.at_seg = i, u.at_c0 = c0, u.at_w = c - c0;
            c = std::max(c, std::min(cols, c0 + s.least));  // (its room kept: what follows stays put)
        }
    }
    Popup& p = fd.popups[fd.popup_count++];
    p.x = 0;
    p.y = h - tall;
    p.w = w;
    p.h = tall;
    p.pad_x = pad_x;
    p.pad_y = (tall - ch) / 2;
    p.cols = u.box.cols;
    p.rows = 1;
    p.cells = u.box.cells.data();
    paint_sites(p, u.box);
    paint_ground(fd, PaintPart::kStatus, {0, h - tall, w, h}, "status bar");
    for (const StatusUi::Spot& s : u.spots) paint_hit(fd, PaintPart::kStatus, {pad_x + static_cast<int>(s.c0) * cw, h - tall, pad_x + static_cast<int>(s.c1) * cw, h}, "part", s.text);
    p.border_px = 0;
    if (u.host_tone[3] > 0) {  // (the machine's colour behind its name)
        for (int i = 0; i < 3; ++i) u.tones[kToneHost][i] = theme_.popup_bg[i] + (u.host_tone[i] - theme_.popup_bg[i]) * 0.5f;
        u.tones[kToneHost][3] = 1;
        p.tones = &u.tones[0][0];
    }
    if (modal) {
        // The mode's tones: the bar's background washed with an ink's colour
        // (worked out each frame: the theme changes with the file in front).
        const float* bg = theme_.popup_bg;
        auto wash = [&](float* out, const float* in, float k) {
            for (int i = 0; i < 3; ++i) out[i] = bg[i] + (in[i] - bg[i]) * k;
            out[3] = 1;
        };
        wash(u.tones[kToneMuted], theme_.palette[kInkMuted], 0.18f);
        wash(u.tones[kToneAccent], theme_.palette[kInkAccent], 0.22f);
        p.tones = &u.tones[0][0];
        // Rounded, it reaches out into the margin to the inset, as a lit row does.
        if (round) {
            p.pill = l.pill;
            p.pill_out = static_cast<float>(std::max(0, pad_x - l.inset));
            p.pill_dy = std::round(scale_);
        }
    }
    if (ui) {
        // The studio frame's: a line over it, the part under the mouse on a
        // rounded box, and each part's icon and words.
        const Chrome c = chrome();
        p.bg = theme_.popup_bg;
        UiPaint& paint = *ui_;
        paint.over_popups();
        paint.unclip();
        const int y0 = h - tall;
        paint.rect(0, y0, w, std::max(1, pt(0.5f)), c.line);
        const int mx = static_cast<int>(mouse_x_ * density_), my = static_cast<int>(mouse_y_ * density_);
        if (my >= y0 && my < h)
            for (const StatusUi::Spot& s : u.spots) {
                const int x0 = pad_x + static_cast<int>(s.c0) * cw - pt(5), x1 = pad_x + static_cast<int>(s.c1) * cw + pt(5);
                if (mx >= x0 && mx < x1) paint.rect(x0, y0 + pt(3), x1 - x0, tall - pt(6), c.hover, static_cast<float>(pt(4)));
            }
        int prev_end = -1;  // (a part with no gap before it goes on from the last's words: a path's name after its folders)
        auto draw = [&](const Seg& s) {
            if (!s.span) return;
            int x = s.gap == 0 && prev_end >= 0 ? prev_end : pad_x + static_cast<int>(s.at) * cw;
            const int most = static_cast<int>(s.span) * cw;
            const float* ink = theme_.palette[s.in.ink];
            const std::string_view shown = std::string_view(s.text).substr(std::min<size_t>(s.skip, s.text.size()));
            if (s.ui_icon >= 0) {
                paint.icon(static_cast<UiIcon>(s.ui_icon), x, y0 + (tall - icon_px) / 2, icon_px, ink);
                x += icon_px + icon_gap;
            }
            prev_end = shown.empty() ? x : x + paint.text(x, y0, tall, shown, kStatusPt, ink, (s.in.style & Font::kBold) != 0, pad_x + static_cast<int>(s.at) * cw + most - x + cw);
        };
        for (const Seg& s : u.left) draw(s);
        prev_end = -1;
        for (const Seg& s : u.right) draw(s);
    }
}

bool App::status_mouse_down(const SDL_MouseButtonEvent& b) {
    const int tall = status_px();
    if (!tall || !status_) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    if (py < px_h_ - tall) return false;
    if (b.button == SDL_BUTTON_LEFT) {
        const int cw = font_->cell_w(), pad_x = look().edge;
        const u32 col = px > pad_x ? static_cast<u32>((px - pad_x) / cw) : 0;
        for (const StatusUi::Spot& s : status_->spots)
            if (col >= s.c0 && col < s.c1) {
                if (s.action == kGitTab) panel_show_git();
                else if (s.action == kCiChecks) {
                    if (const i64 n = s.text.starts_with("#") ? std::atoll(std::string(s.text.substr(1)).c_str()) : 0) prs().tab(n);
                    else gitlab().branch_open();  // ("!7 ✓", "CI ✗")
                }
                else if (s.action == kProblemsTab) panel_show_problems();
                else if (s.action == kReconnect) remote().reconnect();
                else if (s.action == kSettings) settings_open();
                else if (s.action == kGoLine) find_open(kFindNames, ":");  // (Go to file's ":120")
                else if (s.action == kIndent) status_pick(0);
                else if (s.action == kLineEnds) status_pick(1);
                else if (s.action == kEncoding) encodings().pick();
                else if (s.action == kLanguage) status_pick(2);
                else if (s.action == kGrammar) grammar_install();
                else if (s.action == kPython) python().choose();
                else if (s.action == kStopFetch) Remote::stop_fetch(status_->fetch);
                else if (s.action == kScript) plugins().script_status_click(std::string(s.script));
                else if (s.action == kServers) diag().servers_show();
                else if (s.action == kServerDown) lsp().lsp_down_choose();
                else if (s.action == kProgress) progress_show();
                else if (s.action == kMaximized) split_maximize(0);
                else if (s.action == kSizeLocked) split_lock(kLockWidth | kLockHeight, 0);
                else if (s.action == kFromNote) literate().go();
                else if (s.action == kConfigSync) config_sync().say();
                break;
            }
    }
    dirty_ = true;
    return true;  // (the bar has the click, whatever it was on)
}

// A click on the middle of the part of the bar whose text starts with
// `part` (one that is just that first: "Python", the language, before
// "Python 3.12 (.venv)"), through the real event handler (for the tests).
bool App::status_click(const std::string& part) {
    if (!status_ || !status_px()) return false;
    const bool whole = std::ranges::any_of(status_->spots, [&](const StatusUi::Spot& s) { return s.text == part; });
    for (const StatusUi::Spot& s : status_->spots) {
        if (whole ? s.text != part : !s.text.starts_with(part)) continue;
        SDL_Event e{};
        e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.clicks = 1;
        e.button.x = static_cast<float>(look().edge + static_cast<int>((s.c0 + s.c1) * static_cast<u32>(font_->cell_w()) / 2)) / density_;
        e.button.y = static_cast<float>(px_h_ - status_px() / 2) / density_;
        handle(e);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- the lists a click opens

namespace {

constexpr u32 kIndentSteps[] = {2, 3, 4, 8};  // (spaces; the first row is tabs)

}  // namespace

void App::status_pick(int what) {
    Doc& d = *pane_->doc;
    const u64 id = d.id;
    if (what == 0) {  // the indentation: tabs, or so many spaces
        std::vector<std::string> items{"Tabs"};
        size_t at = 0;
        const u32 step = indent_step();
        for (const u32 n : kIndentSteps) {
            if (!d.indent_tabs && n == step) at = items.size();
            items.push_back("Spaces: " + count_text(n));
        }
        find_preview_item("Indentation", std::move(items), at, nullptr, [this, id](int i) {
            Doc* doc = find_doc(id);
            if (!doc || i < 0) return;
            doc->indent_chosen = true, doc->ec_indent = false;
            doc->indent_tabs = i == 0;
            doc->indent_step = i == 0 ? 0 : kIndentSteps[i - 1];
            if (pane_->doc == doc) vim_attach();  // (what Vim's > shifts by)
            dirty_ = true;
        }, nullptr);
    } else if (what == 1) {  // the line ends
        find_preview_item("Line endings", {"LF", "CRLF"}, d.ed.crlf() ? 1 : 0, nullptr, [this, id](int i) {
            if (Doc* doc = find_doc(id); doc && i >= 0) set_line_ends(*doc, i == 1);
        }, nullptr);
    } else {  // the language: every one blit knows of, by its name, and plain text first
        std::vector<std::string> ids;
        const std::vector<GrammarSource> list = grammar_list(cfg_.grammars);
        for (const GrammarSource& g : list)  // (not one only installed along with another: Markdown's inline text)
            if (std::ranges::none_of(list, [&](const GrammarSource& o) { return std::ranges::find(o.with, g.name) != o.with.end(); })) ids.push_back(g.name);
        for (const TextReader& r : text_readers()) ids.push_back(r.lang);  // (and those blit reads itself)
        std::sort(ids.begin(), ids.end(), [this](const std::string& a, const std::string& b) {
            return SDL_strcasecmp(language_name(a, cfg_.grammars).c_str(), language_name(b, cfg_.grammars).c_str()) < 0;
        });
        ids.insert(ids.begin(), "-");
        const std::string now = file_language();
        // (Its grammar missing: getting it is the first row.)
        const bool get = grammar_missing() && std::ranges::find(ids, now) != ids.end();
        std::vector<std::string> items;
        size_t at = 0;
        if (get) items.push_back("Install the " + language_name(now, cfg_.grammars) + " grammar");
        for (const std::string& lang : ids) {
            if (lang == (now.empty() ? "-" : now)) at = items.size();
            items.push_back(lang == "-" ? std::string("Plain text") : language_name(lang, cfg_.grammars));
        }
        find_preview_item("Language", std::move(items), at, nullptr, [this, id, ids, get](int i) {
            Doc* doc = find_doc(id);
            if (!doc || i < 0) return;
            if (get && i == 0) return grammar_install();
            set_language(*doc, ids[static_cast<size_t>(i - (get ? 1 : 0))]);
        }, nullptr);
    }
}

// A file's line ends made all one kind ("\r\n", or "\n"), as one step to undo;
// what Enter puts in from then on is that kind.
void App::set_line_ends(Doc& d, bool crlf) {
    if (d.read_only || d.drawn_over()) return notify("This file is read-only");
    if (vendor_refuse(d)) return;  // (vendored code or a binary, until allowed: said why)
    Editor& ed = d.ed;
    const std::string text = ed.buf.text(0, ed.buf.size());
    std::string out;
    out.reserve(text.size() + (crlf ? text.size() / 32 : 0));
    const u64 cursor = ed.cursor();
    u64 moved_to = cursor;
    for (size_t i = 0; i < text.size(); ++i) {
        if (i == cursor) moved_to = out.size();
        const char c = text[i];
        if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;  // (the \n after it says what goes)
        if (c == '\n' && crlf) out += '\r';
        out += c;
    }
    if (cursor >= text.size()) moved_to = out.size();
    ed.set_crlf(crlf);
    if (out != text) {
        ed.replace(0, ed.buf.size(), out);
        ed.move_to(std::min<u64>(moved_to, ed.buf.size()), false);
        if (pane_->doc == &d) vim_mouse();  // (Vim takes the cursor where it is)
    }
    pane_->cache_rev = ~0ull;
    dirty_ = true;
}

// A file's language, chosen ("-": plain text): its colours and what the
// scripts are told (FileType) follow; its language server stays the one
// its name says.
void App::set_language(Doc& d, const std::string& lang) {
    d.lang = lang;
    Doc* const front = pane_->doc;
    const double top = front == &d ? pane_->scroll_y : d.scroll_y;
    pane_->doc = &d;  // (its colours start again, wherever it is)
    stop_syntax();
    start_syntax(static_cast<u64>(std::max(0.0, top)) / static_cast<u64>(text_ch()));
    pane_->doc = front;
    if (script_) script_filetype(d.id);
    grammars_pending_ = true;  // (auto_install may want this one's grammar)
    pick_theme();
    dirty_ = true;
}

// ---------------------------------------------------------------- what is under way

// What is under way, for the status bar's one progress: the list of running
// jobs (runningjobs.hpp) but for its quiet ones, the build's tasks first,
// then the newest. Empty with status.quiet_progress off: each says so where
// it did before (the server's beside its name, a note in a box).
std::vector<RunningJob> App::progress_jobs() {
    std::vector<RunningJob> out;
    if (!cfg_.quiet_progress) return out;
    // (The language server of the file in front, at work: "clangd: indexing 1/2".)
    bool ready = false;
    const Doc& d = *pane_->doc;
    const std::string* const server = lsp_->server_of(d.id, &ready);
    const std::string* const busy = server && ready ? lsp_->progress_of(d.id) : nullptr;
    RunningJobs& jobs = running_jobs();
    if (busy && !jobs.has("server " + *server))
        jobs.begin({.name = *server,
                    .kind = "language server",
                    .key = "server " + *server,
                    .progress = [this, name = *server] { return server_progress(name); },
                    .live = [this, name = *server] { return !server_progress(name).empty(); }});
    jobs_follow();
    out = jobs.list();
    std::erase_if(out, [](const RunningJob& j) { return j.quiet; });
    std::ranges::stable_partition(out, [](const RunningJob& j) { return j.kind == "task"; });
    return out;
}

// (The same in words, each with its time: first, as a narrow panel cuts a long one's end.)
std::vector<std::string> App::progress_items() {
    std::vector<std::string> out;
    for (const RunningJob& j : progress_jobs())
        out.push_back(running_time(now_ns() - j.since_ns) + "  " + j.name + (j.machine.empty() ? "" : " on " + j.machine) + (j.progress.empty() ? "" : ": " + j.progress));
    return out;
}

// What a language server says it is at, of the file in front ("": nothing).
std::string App::server_progress(const std::string& name) const {
    bool ready = false;
    const std::string* const server = lsp_->server_of(pane_->doc->id, &ready);
    const std::string* const busy = server && ready && *server == name ? lsp_->progress_of(pane_->doc->id) : nullptr;
    return busy ? *busy : std::string();
}

// The progress opened out: the Messages tool window (everything said, each
// at its time), with what is under way now listed at its top (appright.cpp).
// (The plain frame has no tool windows: a box of the same, as :messages
// is, the last 40 messages under what is under way.)
void App::progress_show() {
    if (studio_on() && ui_ && !start_shown()) {
        if (right_tool() != kRightMessages) right_toggle(kRightMessages);
        else right_close();
        dirty_ = true;
        return;
    }
    if (!script_ensure()) return;
    ScriptUi& s = *script_;
    ScriptUi::Float f;
    f.id = s.next_float++;
    const std::vector<std::string> doing = progress_items();
    if (!doing.empty()) {
        f.lines.push_back("Under way:");
        for (const std::string& what : doing) f.lines.push_back("  " + what);
        f.lines.push_back("");
    }
    const size_t from = s.messages.size() > 40 ? s.messages.size() - 40 : 0;
    for (size_t i = from; i < s.messages.size(); ++i) {
        char when[16] = "";
        if (i < s.message_times.size()) {
            const std::time_t t = static_cast<std::time_t>(s.message_times[i] / 1000);
            std::tm tm{};
            localtime_r(&t, &tm);
            std::strftime(when, sizeof when, "%H:%M:%S ", &tm);
        }
        const std::string& m = s.messages[i];
        f.lines.push_back(when + m.substr(0, m.find('\n')));
    }
    if (f.lines.empty()) f.lines.push_back("Nothing under way, and nothing said yet");
    f.title = "Under way and said";
    f.at = kAtCenter;
    f.doc = pane_->doc->id;
    f.cursor = pane_->doc->ed.cursor();
    s.floats.push_back(std::move(f));
    dirty_ = true;
}

// What the bar shows, as text (for the tests).
std::string App::status_dump(bool timing) const {
    if (!status_ || !status_px()) return "no status bar";
    std::string out;
    for (const Seg& s : status_->left)
        if (timing || !s.timing) out += (out.empty() || s.gap == 0 ? "" : " ") + s.text;
    out += " |";
    for (const Seg& s : status_->right) out += " " + s.text;
    return out;
}

BLIT_COMMANDS(Status, 540) {
    cmds.own("Show the messages", {}, [this] { messages_show(); });  // (each kept whole: :messages)
    cmds.own("Mute messages like\xE2\x80\xA6", {}, [this] { mute_choose(); });
    cmds.own("Unmute messages\xE2\x80\xA6", {}, [this] { unmute_choose(); });
    // The messages' boxes from the keyboard: shut them (Esc does too, in
    // Normal mode), or press the newest one's button (Install, Trust ...).
    cmds.own("Dismiss the messages", {}, [this] {
        if (!toasts_dismiss()) notify("No messages on show");
    });
    cmds.own("Press the message's button", {key(SDLK_RETURN, kP | kS)}, [this] {
        if (!toast_act_newest()) notify("No message offers anything");
    });
    cmds.own("Stop a background job\xE2\x80\xA6", {}, [this] { jobs_cancel_choose(); });
    cmds.own("Show the work under way", {}, [this] { progress_show(); });
    cmds.own("Change the encoding\xE2\x80\xA6", {}, [this] { encodings().pick(); });
    cmds.own("Change the line endings\xE2\x80\xA6", {}, [this] { status_pick(1); });
}

}  // namespace blit
