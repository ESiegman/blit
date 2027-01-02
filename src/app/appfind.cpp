// Finding things, in a box over the window: files by name (Cmd+P), lines by
// what is in them (Cmd+Shift+F), and, where the system's file dialogs used
// to be, a path typed with the folder's contents listed under it: a file
// to open (Cmd+O), a name to save under, a folder to work in. The names and
// the text are looked for by the worker in finder.cpp; this is the box, its
// keys and what choosing something does.
#include <dirent.h>
#include <glob.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <unordered_map>
#include <array>
#include <set>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>

#include <SDL3/SDL.h>

#include "appeditorconfig.hpp"
#include "app.hpp"
#include "appcommands.hpp"
#include "appvim.hpp"
#include "appterm.hpp"
#include "appfind.hpp"
#include "findbox.hpp"
#include "jobqueue.hpp"
#include "appir.hpp"
#include "applsp.hpp"
#include "appdesktop.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appscriptdocs.hpp"
#include "appworkset.hpp"
#include "luma.hpp"
#include "paths.hpp"
#include "scripthooks.hpp"
#include "safewrite.hpp"
#include "secret.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "treehost.hpp"
#include "encoding.hpp"
#include "finder.hpp"
#include "findmore.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "look.hpp"
#include "paintnote.hpp"
#include "regex.hpp"
#include "syntax.hpp"
#include "term.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "tracecpu.hpp"
#include "tree.hpp"
#include "utf16.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

std::string command_former_names(std::string_view title);  // (appcommands.cpp)

namespace {

constexpr u32 kMaxRows = 14;  // results shown at once
constexpr u64 kWalkAgainNs = 2'000'000'000;  // the folder is read again at most this often (unless something says it changed)
constexpr u32 kTypeRoom = 24;  // the field has room for this much typed, however little is
constexpr u32 kFieldTone = 1;  // (Popup::tones: the field's cells)
// The secondary text (muted) of the row chosen: an ink of the box's own
// palette, a syntax ink's (the box shows no code), in a colour that reads
// on the chosen row's background.
constexpr u32 kInkChosenMuted = 1;
// A list's swatches (find_swatches): inks of the box's palette after that
// one, in place of the rest of the syntax inks.
constexpr u32 kInkSwatch = 2, kSwatchInks = kInkSyntaxEnd - kInkSwatch;
constexpr size_t kMostRecent = 8;  // Go to file with nothing typed: how many files opened lately it lists

// The keys the footer names, by what the box is for.
constexpr std::string_view kCmdEnter = kPrimaryMod == SDL_KMOD_GUI ? "Cmd+Enter" : "Ctrl+Enter";
constexpr std::string_view kCmdShiftF = kPrimaryMod == SDL_KMOD_GUI ? "Cmd+Shift+F" : "Ctrl+Shift+F";
constexpr std::string_view kCmdShiftH = kPrimaryMod == SDL_KMOD_GUI ? "Cmd+Shift+H" : "Ctrl+Shift+H";
constexpr std::string_view kCmdOptionF = kPrimaryMod == SDL_KMOD_GUI ? "Cmd+Option+F" : "Ctrl+Alt+F";
constexpr std::string_view kOptionK = kPrimaryMod == SDL_KMOD_GUI ? "Option+K" : "Alt+K";
// (Tab goes on to the next in the box: the next row, this one marked; the
// other field, the next kind, the name completed. What turns one search into another has a
// chord: the one that opens that search.)
constexpr std::string_view kOptionEnter = kPrimaryMod == SDL_KMOD_GUI ? "Option+Enter" : "Alt+Enter";
constexpr std::string_view kOptionL = kPrimaryMod == SDL_KMOD_GUI ? "Option+L" : "Alt+L";
constexpr std::string_view kOptionUp = kPrimaryMod == SDL_KMOD_GUI ? "Option+Up" : "Alt+Up";
constexpr std::string_view kShiftDelete = kPrimaryMod == SDL_KMOD_GUI ? "Shift+Fn+Delete" : "Shift+Delete";  // (a Mac's keyboard has the forward Delete with Fn)
constexpr std::string_view kOptionM = kPrimaryMod == SDL_KMOD_GUI ? "Option+M" : "Alt+M";
constexpr Hint kHintsNames[] = {{"Enter", "open"}, {kCmdEnter, "open beside"}, {kCmdShiftF, "search in files"}, {"Tab", "mark"}};
constexpr Hint kHintsLine[] = {{"Enter", "go to the line"}};
constexpr Hint kHintsText[] = {{"Enter", "open"}, {kCmdEnter, "open beside"}, {kCmdShiftH, "replace"}, {"Tab", "mark"}};
constexpr Hint kHintsMarked[] = {{"Enter", "open those marked"}, {kCmdEnter, "beside"}, {kOptionM, "mark or unmark"}};
constexpr Hint kHintsPickMark[] = {{"Enter", "choose"}, {"Tab", "mark"}, {"Esc", "cancel"}};
constexpr Hint kHintsPickMarked[] = {{"Enter", "take those marked"}, {"Tab", "mark or unmark"}, {"Esc", "cancel"}};
constexpr Hint kHintsBack[] = {{"Backspace", "back to files"}};
constexpr Hint kHintsTextReplace[] = {{kCmdEnter, "replace all"}, {kOptionEnter, "see each change"}, {"Enter", "open"}, {"Tab", "other field"}};
constexpr Hint kHintsFile[] = {{"Enter", "next"}, {"Shift+Enter", "previous"}, {kCmdOptionF, "replace"}};
constexpr Hint kHintsFileReplace[] = {{"Enter", "replace"}, {kCmdEnter, "all"}, {"Tab", "other field"}};
constexpr Hint kHintsTextShown[] = {{kCmdEnter, "see each change"}, {"Enter", "open"}, {"Tab", "other field"}};
constexpr Hint kHintsSure[] = {{"Enter", "replace"}, {kOptionEnter, "see each change"}, {"Esc", "not now"}};
constexpr std::string_view kWithLabel = "Replace with";
constexpr std::string_view kGlobsLabel = "In files";
// Matches counted in the file ("3 of 12"), at most, and in a file no larger
// than this: a count is made again at every letter typed, and a regular
// expression is read at about half a gigabyte a second (text as it stands
// at several).
constexpr u64 kCountBytes = 64ull << 20, kCountBytesRegex = 8ull << 20;
constexpr Hint kHintsCommand[] = {{"Enter", "run"}, {kOptionK, "find by keys"}};
constexpr Hint kHintsCapture[] = {{kOptionK, "back to typing"}};
constexpr Hint kHintsAll[] = {{"Enter", "open"}, {"Tab", "next kind"}};
// Search everywhere: how many of each kind at most.
constexpr size_t kAllFiles = 8, kAllSymbols = 6, kAllCommands = 6, kAllSettings = 5;
constexpr Hint kHintsOpen[] = {{"Enter", "open"}, {"Tab", "complete"}};
constexpr Hint kHintsSave[] = {{"Enter", "save"}, {"Tab", "complete"}};
constexpr Hint kHintsFolder[] = {{"Enter", "choose"}, {"Tab", "go into"}};
constexpr Hint kHintsPick[] = {{"Enter", "choose"}, {"Esc", "cancel"}};
constexpr Hint kHintsTree[] = {{"Enter", "choose"}, {"\xE2\x86\x92", "open"}, {"\xE2\x86\x90", "close"}};  // (a list that is a tree: find_on_side)
constexpr Hint kHintsInput[] = {{"Enter", "accept"}, {"Esc", "cancel"}};
constexpr Hint kHintsAsk[] = {{"Enter", "send"}, {"Esc", "cancel connecting"}};
constexpr Hint kHintsAskProgram[] = {{"Enter", "send"}, {"Esc", "cancel"}};  // (a program's question: git's, ssh's, sudo's)
constexpr Hint kHintsAskKeep[] = {{"Enter", "send"}, {"Esc", "cancel"}, {"Tab", "keep in the keychain"}};  // (a key's passphrase)

// The preview beside Go to file's and Search in files' rows (or under
// them, in a narrow window): the chosen file's first lines, or the lines
// around the line found, read and coloured on a thread of its own, so that
// a held arrow key never waits on a file. What is asked last is what is
// read; one asked for while another is being read takes its place. The
// lines come plain first, and coloured once its grammar has coloured them.
constexpr u32 kPreviewLines = 120;          // read at most, from the first shown
constexpr u64 kPreviewReadMost = 8u << 20;  // a line further into a file than this is not looked for
constexpr u64 kPreviewColourMost = 512u << 10;  // and colours only for this much from its start
constexpr u32 kPreviewInks = FindBox::kPreviewInks;  // the syntax colours the preview has (the palette's swatch inks)
constexpr u32 kPreviewTab = 4;              // columns a tab takes in it
constexpr u32 kPreviewBeside = 100;         // a box this wide (columns) has it beside the rows
constexpr u32 kPreviewUnder = 6;            // and else, under them, so many rows of it
constexpr u32 kPreviewTaller = 8;           // and so many more, for a list that asks (pv_tall) in a window with the height

}  // namespace

struct FindPreviewGot {
    u64 serial = 0;
    std::string path;
    i64 line = -1;
    u64 first = 0;                      // the line (from 0) lines[0] is
    std::vector<std::string> lines;
    std::vector<std::vector<u8>> styles;  // (coloured) a style for each byte of each line, by names
    std::vector<std::string> names;
    std::string note;                   // in place of lines: why there are none
    bool coloured = false;
    bool given = false;                 // (text of no file: no line numbers)
};

struct FindPreview {
    struct Ask {
        u64 serial = 0;
        std::string path;   // a file here, or on another machine (ssh://host/...)
        bool given = false; // or this text, in this language, `path` what it is called
        std::string text, lang;
        i64 line = -1;      // the line found (from 0); -1: the file's top
        u32 rows = 14;      // how many lines are shown
        SyntaxOptions syntax;
        std::vector<GrammarSource> grammars;
        bool colour = true;
    };
    using Got = FindPreviewGot;
    std::mutex mu;
    bool asked = false, busy = false;
    Ask want;
    std::shared_ptr<const Got> got;
    JobLane lane{"find:preview"};  // (last: closed before what its jobs use goes)

    // What is asked last is what is read: a post supersedes the one before.
    void ask(Ask a) {
        std::lock_guard l(mu);
        want = std::move(a);
        asked = true;
        lane.post([this](const CancelToken& t) { run(t); }, {.priority = Priority::kInteractive});
    }
    bool idle() {
        std::lock_guard l(mu);
        return !asked && !busy;
    }
    std::shared_ptr<const Got> take() {
        std::lock_guard l(mu);
        return got;
    }
    void publish(std::shared_ptr<Got> g, const CancelToken& t) {
        {
            std::lock_guard l(mu);
            if (t.cancelled()) return;  // (another was asked for meanwhile: this one is not shown)
            got = std::move(g);
        }
        post_wake(Wake::kFind);
    }
    void run(const CancelToken& t) {
        Ask a;
        {
            std::lock_guard l(mu);
            if (!asked || t.cancelled()) return;  // (overtaken: what is wanted now is for the job posted with it)
            a = std::move(want);
            asked = false;
            busy = true;
        }
        read(a, t);
        std::lock_guard l(mu);
        busy = false;
    }
    // The file's lines from the one shown first; a binary file, one too
    // large to look so far into, or one not read, says so instead.
    void read(const Ask& a, const CancelToken& t) {
        auto g = std::make_shared<Got>();
        g->serial = a.serial;
        g->path = a.path;
        g->line = a.line;
        g->given = a.given;
        std::string text = a.text;
        // Read on until the lines wanted are in (and, for colours, from the
        // start of the file: a fragment begun inside a comment colours badly).
        const u64 want_lines = static_cast<u64>(a.line < 0 ? 0 : a.line) + a.rows + kPreviewLines;
        u64 lines = 0;
        std::string there;
        if (a.given) {  // (its text is here)
        } else if (is_remote(a.path)) {  // (another machine's: asked of its agent a part at a time, as far as the lines wanted)
            const std::shared_ptr<Remote> r = remote_for(a.path, &there, 5'000);
            RemoteStat st;
            if (!r || !r->stat(there, &st) || st.kind != 1) {
                g->note = !r ? "Not read: " + remote_error(a.path) : "Not read: not a file there";
                return publish(std::move(g), t);
            }
            constexpr u64 kPart = 256u << 10;
            for (u64 at = 0; at < st.size && (lines <= want_lines || utf16_bom(text)) && text.size() < kPreviewReadMost && !t.cancelled();) {
                std::string part;
                if (r->fetch(there, at, std::min(kPart, st.size - at), kPart, &part) != 0 || part.empty()) break;
                lines += static_cast<u64>(std::ranges::count(part, '\n'));
                text += part;
                at += part.size();
            }
            if (t.cancelled()) return;
        } else {
            FILE* fp = std::fopen(a.path.c_str(), "rb");
            if (!fp) {
                g->note = "Not read: " + std::string(std::strerror(errno));
                return publish(std::move(g), t);
            }
            char buf[65536];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, fp)) > 0;) {
                lines += static_cast<u64>(std::count(buf, buf + n, '\n'));
                text.append(buf, n);
                if ((lines > want_lines && !utf16_bom(text)) || text.size() >= kPreviewReadMost) break;
            }
            std::fclose(fp);
        }
        if (!a.given && utf16_bom(text)) {  // (as the search reads it; its lines are not its bytes', and its end may be cut in a character)
            text.resize(text.size() & ~size_t{1});
            if (!utf16_to_utf8(&text)) text.resize(text.size() - 2), (void)utf16_to_utf8(&text);
        }
        if (std::memchr(text.data(), 0, std::min<size_t>(text.size(), 8192))) {
            g->note = "A binary file";
            return publish(std::move(g), t);
        }
        // The first line shown: the file's top, or a third of the way up
        // from the line found.
        const u64 above = a.rows / 3;
        g->first = a.line < 0 ? 0 : static_cast<u64>(a.line) > above ? static_cast<u64>(a.line) - above : 0;
        size_t from = 0;
        for (u64 l = 0; l < g->first; ++l) {
            const size_t nl = text.find('\n', from);
            if (nl == std::string::npos) {
                g->note = "No line " + std::to_string(a.line + 1) + " in the first " + std::to_string(kPreviewReadMost >> 20) + " MB";
                return publish(std::move(g), t);
            }
            from = nl + 1;
        }
        std::vector<std::pair<size_t, size_t>> spans;  // (each line's start and end in text)
        for (size_t at = from; spans.size() < kPreviewLines && at <= text.size();) {
            size_t nl = text.find('\n', at);
            if (nl == std::string::npos) nl = text.size();
            size_t end = nl;
            if (end > at && text[end - 1] == '\r') --end;
            if (at == text.size() && !spans.empty()) break;  // (no line after the last newline)
            spans.emplace_back(at, end);
            at = nl + 1;
        }
        for (const auto& [b, e] : spans) g->lines.emplace_back(text, b, std::min<size_t>(e - b, 1000));
        publish(std::make_shared<Got>(*g), t);
        // Then its colours, by its grammar (the first time a language is
        // used, waiting for its query: the plain lines are on show meanwhile).
        if (!a.colour || text.empty() || t.cancelled()) return;
        const size_t nl = text.find('\n');
        const std::string lang = a.given || !a.lang.empty() ? a.lang : Syntax::language_for(a.path, std::string_view(text).substr(0, std::min(nl, size_t{200})), a.grammars);
        if (lang.empty()) return;
        const size_t upto = spans.empty() ? 0 : spans.back().second;
        size_t start = 0;  // (a line far into a big file: coloured from a little above what is shown)
        if (upto > kPreviewColourMost) {
            start = text.rfind('\n', from > 4096 ? from - 4096 : 0);
            start = start == std::string::npos ? 0 : start + 1;
        }
        std::vector<u8> styles;
        if (!Syntax::highlight_text(lang, std::string_view(text).substr(start, upto - start), a.syntax, &styles, &g->names) || t.cancelled()) return;
        for (const auto& [b, e] : spans) {
            std::vector<u8> one(std::min<size_t>(e - b, 1000), 0);
            for (size_t k = 0; k < one.size(); ++k)
                if (b + k >= start && b + k - start < styles.size()) one[k] = styles[b + k - start];
            g->styles.push_back(std::move(one));
        }
        g->coloured = true;
        publish(std::move(g), t);
    }
};

namespace {

// What Go to file is asked, apart: a name, and a line (and a column) to go
// to in the file chosen ("render.cpp:120", "render.cpp:120:5"; ":120" is
// a line of the file in front). Numbers from 1; 0: none.
void split_place(std::string_view t, std::string* name, u64* line, u64* col) {
    *line = *col = 0;
    auto number = [](std::string_view s, u64* out) {
        if (s.empty() || s.size() > 9) return false;
        u64 v = 0;
        for (const char c : s) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + static_cast<u64>(c - '0');
        }
        *out = v;
        return true;
    };
    // (Filters after it are set aside: "render:120 ext:cpp".)
    size_t end = t.size();
    for (;;) {
        while (end > 0 && t[end - 1] == ' ') --end;
        const size_t gap = t.substr(0, end).rfind(' '), from = gap == std::string_view::npos ? 0 : gap + 1;
        const std::string_view w = t.substr(from, end - from);
        if (w.empty()) return name->assign(t), void();
        const std::vector<FuzzyTerm> terms = fuzzy_terms(w);
        const bool number_after = !terms.empty() && terms[0].kind == FuzzyTerm::kNot && w.find(':') != std::string_view::npos;
        if ((terms.empty() || terms[0].filter()) && !number_after) {
            end = from;
            continue;
        }
        break;
    }
    const std::string_view after = t.substr(end);
    t = t.substr(0, end);
    while (!t.empty() && t.back() == ':') t.remove_suffix(1);  // (the number is on its way)
    if (const size_t a = t.rfind(':'); a != std::string_view::npos && number(t.substr(a + 1), line)) {
        t = t.substr(0, a);
        if (const size_t b = t.rfind(':'); b != std::string_view::npos && number(t.substr(b + 1), col)) {
            std::swap(*line, *col);  // (the last number was the column)
            t = t.substr(0, b);
        }
    }
    name->assign(t).append(after);
}

// Why the machine a folder is on cannot be asked now, as Go to file says it
// ("": it can, or the folder is this machine's). Asked of the connection as
// it stands: nothing waits.
std::string host_down(const std::string& root) {
    std::string host, there;
    if (!split_remote(root, &host, &there)) return {};
    for (const std::shared_ptr<Remote>& r : Remote::all()) {
        if (r->host() != host || r->state() == Remote::kReady) continue;
        std::string why = remote_error(root);
        if (!why.empty()) why[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(why[0])));
        return why;
    }
    return {};
}

// As it is shown where nothing is typed onto it: a commit's or an image's by its name.
std::string shown_path(const std::string& path) { return tree_address(path) ? tree_shown(path) : tilde_path(path); }

// A path as it is typed, in full: "~" is the home folder, and one that does
// not start at the root starts at `base`.
// On another machine ("ssh://host/path", or anything typed while the
// working directory is on one), "~" is the home folder there, once the
// connection has said where that is.
std::string in_full(std::string_view typed, const std::string& base) {
    typed = remote_typed(typed);
    std::string host, there;
    auto home_there = [&](std::string_view rest) {  // rest: what follows "~"
        for (const std::shared_ptr<Remote>& r : Remote::all())
            if (r->host() == host && !r->home().empty()) return remote_path(host, r->home() + std::string(rest));
        return remote_path(host, "/~" + std::string(rest));
    };
    if (is_remote(typed)) {
        if (split_remote(typed, &host, &there) && (there == "/~" || there.starts_with("/~/"))) return home_there(std::string_view(there).substr(2));
        return std::string(typed);
    }
    if (split_remote(base, &host, &there)) {
        if (typed == "~" || typed.starts_with("~/")) return home_there(typed.substr(1));
        if (typed.starts_with("/")) return remote_path(host, typed);
        return base + "/" + std::string(typed);
    }
    if (typed == "~" || typed.starts_with("~/")) return home_dir() + std::string(typed.substr(1));
    if (typed.starts_with("/")) return std::string(typed);
    return base + "/" + std::string(typed);
}

// The machines ~/.ssh/config names (each "Host" that is not a pattern), and
// the files it includes (Include, a pattern of names, those not from / from
// ~/.ssh; as deep as ssh allows, 16), for "ssh://" typed into the box that
// opens a file or a folder. (Match names no machine: it is ssh's to apply.)
void ssh_hosts_in(const std::string& file, int depth, std::vector<std::string>& out) {
    size_t n = 0;
    char* text = static_cast<char*>(SDL_LoadFile(file.c_str(), &n));
    if (!text) return;
    std::string_view all(text, n);
    const auto word = [](std::string_view& line) {
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '=')) line.remove_prefix(1);
        size_t k = 0;
        if (!line.empty() && line.front() == '"') {
            k = line.find('"', 1);
            const std::string_view w = line.substr(1, k == std::string_view::npos ? std::string_view::npos : k - 1);
            line.remove_prefix(k == std::string_view::npos ? line.size() : k + 1);
            return w;
        }
        while (k < line.size() && line[k] != ' ' && line[k] != '\t' && line[k] != '\r' && line[k] != '=') ++k;
        const std::string_view w = line.substr(0, k);
        line.remove_prefix(k);
        return w;
    };
    while (!all.empty()) {
        const size_t nl = all.find('\n');
        std::string_view line = all.substr(0, nl);
        all = nl == std::string_view::npos ? std::string_view{} : all.substr(nl + 1);
        const std::string_view key = word(line);
        if (SDL_strncasecmp(std::string(key).c_str(), "include", 8) == 0 && key.size() == 7) {
            if (depth >= 16) continue;
            for (std::string_view pat = word(line); !pat.empty(); pat = word(line)) {
                std::string full(pat);
                if (full.starts_with("~/")) full = home_dir() + full.substr(1);
                else if (full[0] != '/') full = home_dir() + "/.ssh/" + full;
                glob_t g{};
                if (::glob(full.c_str(), 0, nullptr, &g) == 0)
                    for (size_t i = 0; i < g.gl_pathc; ++i) ssh_hosts_in(g.gl_pathv[i], depth + 1, out);
                globfree(&g);
            }
            continue;
        }
        if (key.size() != 4 || SDL_strncasecmp(key.data(), "host", 4) != 0) continue;
        for (std::string_view name = word(line); !name.empty(); name = word(line))
            if (name.find_first_of("*?!") == std::string_view::npos && std::ranges::find(out, name) == out.end()) out.emplace_back(name);
    }
    SDL_free(text);
}

std::vector<std::string> ssh_hosts() {
    std::vector<std::string> out;
    ssh_hosts_in(home_dir() + "/.ssh/config", 0, out);
    return out;
}

void pop_char(std::string* s) {
    while (!s->empty() && is_cont(static_cast<u8>(s->back()))) s->pop_back();
    if (!s->empty()) s->pop_back();
}

// A line found, and what replacing makes of it: the bytes of each match in
// the one, and of what each became in the other, to be lit. (A new line
// put in shows as "↵".)
void preview(std::string_view line, const Vim::Pattern& p, std::string_view with, bool rules, std::vector<u32>* lit, std::string* after, std::vector<u32>* lit_after) {
    u64 from = 0;
    std::string made;
    Vim::each_whole(line, p, 0, line.size() + 1, false, [&](const RegexMatch& m) {
        if (m.start < from) return true;
        after->append(line.substr(from, m.start - from));
        for (u64 k = m.start; k < m.end && k < line.size(); ++k) lit->push_back(static_cast<u32>(k));
        made.clear();
        Vim::replacement(m, with, rules, [&](u64 x, u64 y) { return std::string(line.substr(x, y > x ? y - x : 0)); }, &made);
        if (p.keep_case) Vim::match_case(line.substr(m.start, m.end > m.start ? m.end - m.start : 0), &made);
        const size_t a = after->size();
        for (const char ch : made) {
            if (ch == '\n') *after += "\xE2\x86\xB5";
            else *after += ch;
        }
        for (size_t k = a; k < after->size(); ++k) lit_after->push_back(static_cast<u32>(k));
        from = m.end;
        return lit->size() < 4000;
    });
    after->append(line.substr(std::min<u64>(from, line.size())));
}

// The bytes of each match of a pattern in a line, to be lit.
void lit_matches(std::string_view line, const Vim::Pattern& p, std::vector<u32>* lit) {
    Vim::each_whole(line, p, 0, line.size() + 1, false, [&](const RegexMatch& m) {
        for (u64 k = m.start; k < m.end && k < line.size(); ++k) lit->push_back(static_cast<u32>(k));
        return lit->size() < 4000;
    });
}

}  // namespace

// The box's state is FindBox's (findbox.hpp: the features' too);
// what it does, App's.
struct App::Find : FindBox {
    // (Find is the App's, and can reach what the App keeps to itself.)
    static void keep_looked_for(App& a, bool chosen);
    static const char* kept_field(const Find& f);
    static void preview_ask(App& a);
    static void preview_read(App& a, FindPreview::Ask ask);
    static void list_near(App& a);
    static void build_all(App& a);
    static void load_commands(App& a);
    static void go(App& a, u64 line, u64 col);
    static bool open_beside(App& a, const std::string& path);
    static bool open_in(App& a, Pane* dest, const std::string& path, bool drop_blank);
    static void tried(App& a);
    static void say(App& a, const std::string& text);
    static void symbols(App& a);
    static bool mark_of(App& a, size_t i, Mark* out);
    static bool is_marked(App& a, size_t i);
    static void open_marked(App& a);
};

std::string FindBox::too_big_said(const FindResults& r) const {
    if (!r.text || !r.too_big) return {};
    return std::to_string(r.too_big) + (r.too_big == 1 ? " file" : " files") + " over " + std::to_string(walked_opt.max_file_bytes >> 20) + " MB not searched";
}

std::shared_ptr<const FindResults> FindBox::marked_hits() const {
    if (marks.empty() || !shown || !shown->index) return nullptr;
    auto ix = std::make_shared<FileIndex>();
    ix->root = shown->index->root;
    auto r = std::make_shared<FindResults>();
    r->text = true;
    std::vector<const Mark*> in;  // (as a search has them: by file, then by line)
    for (const Mark& m : marks) in.push_back(&m);
    std::ranges::sort(in, [](const Mark* x, const Mark* y) { return x->rel != y->rel ? x->rel < y->rel : x->hit.line < y->hit.line; });
    const std::string* rel = nullptr;
    for (const Mark* m : in) {
        if (!rel || *rel != m->rel) {
            ix->offs.push_back(static_cast<u32>(ix->names.size()));
            ix->names += m->rel;
        }
        rel = &m->rel;
        r->hits.push_back(m->hit);
        r->hits.back().file = static_cast<u32>(ix->offs.size() - 1);
    }
    r->matched = r->hits.size();
    r->files_hit = ix->offs.size();
    ix->offs.push_back(static_cast<u32>(ix->names.size()));
    r->index = std::move(ix);
    return r;
}

Vim::Pattern FindBox::pattern_of(const FindBox& f) {
    Vim::Pattern p = Vim::make_pattern(f.typed, f.regex, f.exact, f.word);
    p.keep_case = f.keep_case;
    return p;
}

std::string FindBox::where_text() const {
    std::string w = shown_path(root);
    if (scope == kScopeFolder && !scope_folder.empty()) w += "/" + scope_folder.substr(0, scope_folder.size() - 1);
    if (scope == kScopeChanged) w = "Changed files in " + w;
    else if (scope == kScopeOpen) w = "Open files in " + w;
    if (vendor_out) w += ", vendored code left out";
    if (!scope_note.empty()) w += " (" + scope_note + ")";
    return w;
}

// The files Go to file lists with nothing typed: those pinned, each with
// its key; those open, the one used last first and the one in front last
// (so that Enter goes back to the file before); and those opened lately.
// Once something is typed, these and the files used lately in the folder
// come first among those that match about as well (frecency: each by how
// often it has come to the front, and how lately).
void App::Find::list_near(App& a) {
    Find& f = *a.find_;
    a.use_note();
    f.near.clear();
    std::vector<std::string> preferred;
    std::vector<int> boosts;
    const i64 now = static_cast<i64>(std::time(nullptr));
    auto prefer = [&](const std::string& full) {
        if (!full.starts_with(f.root + "/")) return;
        std::string rel = full.substr(f.root.size() + 1);
        if (std::ranges::find(preferred, rel) != preferred.end()) return;
        const auto use = a.uses_.find(full);
        preferred.push_back(std::move(rel));
        boosts.push_back(use == a.uses_.end() ? 0 : use_boost(use->second, now));
    };
    auto add = [&](const std::string& full) {
        if (full.empty() || std::ranges::any_of(f.near, [&](const Near& e) { return e.full == full; })) return false;
        Near e;
        e.full = full;
        const size_t slash = full.rfind('/');
        e.name = slash == std::string::npos ? full : full.substr(slash + 1);
        const std::string dir = slash == std::string::npos ? std::string() : full.substr(0, slash);
        if (full.starts_with(f.root + "/")) {  // (in the folder: from it)
            prefer(full);
            e.folder = dir.size() > f.root.size() ? dir.substr(f.root.size() + 1) : std::string();
        } else {
            e.folder = shown_path(dir);
        }
        f.near.push_back(std::move(e));
        return true;
    };
    auto section = [&](const char* heading, size_t from) {  // (a heading with nothing under it goes)
        if (f.near.size() == from + 1) f.near.pop_back();
        else f.near[from].heading = heading;
    };
    size_t from = f.near.size();
    f.near.emplace_back();
    for (size_t i = 0; i < a.pins_.size(); ++i)
        if (add(a.pins_[i])) f.near.back().pin = static_cast<u32>(i + 1);
    section("Pinned", from);
    from = f.near.size();
    f.near.emplace_back();
    // (The open files by when each was last in front, the latest first; one
    // never counted, in the order of the tabs, after those.)
    std::vector<std::pair<std::pair<i64, u64>, std::string>> open;
    for (const std::unique_ptr<Pane>& p : a.panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d.get() != a.pane_->doc && !d->ed.path.empty() && d->title.empty()) {
                std::string full = full_path(d->ed.path);
                const auto use = a.uses_.find(full);
                open.emplace_back(use == a.uses_.end() ? std::pair<i64, u64>{} : std::pair{use->second.when, use->second.seq}, std::move(full));
            }
    std::ranges::stable_sort(open, [](const auto& x, const auto& y) { return x.first > y.first; });
    for (const auto& [when, full] : open) add(full);
    if (!a.pane_->doc->ed.path.empty() && a.pane_->doc->title.empty()) add(full_path(a.pane_->doc->ed.path));
    section("Open", from);
    // (The files visited on the branch checked out: its working set.)
    from = f.near.size();
    f.near.emplace_back();
    size_t branch = 0;
    for (const std::string& p : a.workset().files())
        if (branch < kMostRecent && add(p)) ++branch;
    section("This branch", from);
    from = f.near.size();
    f.near.emplace_back();
    size_t recent = 0;
    for (const std::string& p : a.recent_files(kMostRecent * 2))
        if (recent < kMostRecent && add(p)) ++recent;
    section("Recent", from);
    // (Then the rest of the folder's files used lately, the most used first.)
    std::vector<std::pair<int, const std::string*>> used;
    for (const auto& [full, use] : a.uses_)
        if (full.starts_with(f.root + "/")) used.emplace_back(use_boost(use, now), &full);
    std::ranges::stable_sort(used, [](const auto& x, const auto& y) { return x.first > y.first; });
    for (const auto& [boost, full] : used) prefer(*full);
    f.engine->set_preferred(std::move(preferred), std::move(boosts));
    // (The files open from outside the folder: found by name too, as Search
    // everywhere finds them; not those of the session's other folders, which
    // the list has already.)
    const std::vector<std::string> extras = is_remote(f.root) ? std::vector<std::string>() : a.panel_extras();
    auto listed = [&](const std::string& full) {
        return full.starts_with(f.root + "/") || std::ranges::any_of(extras, [&](const std::string& e) { return full.starts_with(e + "/"); });
    };
    std::vector<std::string> outside;
    for (const std::unique_ptr<Pane>& p : a.panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (!d->ed.path.empty() && d->title.empty() && !is_remote(d->ed.path))
                if (std::string full = full_path(d->ed.path); !listed(full) && std::ranges::find(outside, full) == outside.end()) outside.push_back(std::move(full));
    f.engine->set_outside(std::move(outside));
}

// The chosen row's file, for the preview: asked of its reader when it is
// another file or line than the one last asked for (one on another
// machine: read there by its agent, as far as the lines shown).
void App::Find::preview_ask(App& a) {
    Find& f = *a.find_;
    if (f.pv_own) {  // (what find_preview_given was given, read once the box says how many rows of it show)
        if (!f.pv_given || f.pv_path.empty() || !f.pv_note.empty() || f.pv_rows <= f.pv_given_rows) return;
        f.pv_given_rows = f.pv_rows;
        FindPreview::Ask ask;
        ask.path = f.pv_path;
        ask.line = f.pv_line;
        ask.given = f.pv_given->given;
        ask.text = f.pv_given->text;
        ask.lang = f.pv_given->lang;
        return preview_read(a, std::move(ask));
    }
    std::string path;
    i64 line = -1;
    if (f.sigil) {
    } else if (f.sections()) {
        if (f.sel < f.near.size() && f.near[f.sel].heading.empty() && f.near[f.sel].kind == Near::kFile) path = f.near[f.sel].full;
    } else if ((f.mode == kFindNames || f.mode == kFindText) && f.shown && f.shown->index && f.sel < f.shown->hits.size()) {
        const FindHit& hit = f.shown->hits[f.sel];
        path = index_path(*f.shown->index, f.shown->index->path(hit.file));
        if (f.mode == kFindText) line = hit.line;
        else if (f.go_line) line = static_cast<i64>(f.go_line) - 1;
    }
    if (path == f.pv_path && line == f.pv_line) return;
    f.pv_path = path;
    f.pv_line = line;
    f.pv_note.clear();
    f.touch();
    if (path.empty()) return;
    FindPreview::Ask ask;
    ask.path = path;
    ask.line = line;
    preview_read(a, std::move(ask));
}

void App::Find::preview_read(App& a, FindPreview::Ask ask) {
    Find& f = *a.find_;
    if (!f.preview) f.preview = std::make_shared<FindPreview>();
    ask.serial = ++f.pv_serial;
    ask.rows = std::max<u32>(f.pv_rows, 1);
    ask.colour = a.cfg_.syntax;
    ask.syntax = syntax_options(a.cfg_);
    ask.syntax.max_bytes = kPreviewColourMost * 2;
    ask.grammars = a.cfg_.grammars;
    f.preview->ask(std::move(ask));
}

// A list whose rows are shown as they are chosen (a script's: blit.ui.select
// with a preview): the box as wide and as tall as Go to file's, and what it
// is given for the row chosen shown beside the rows: a file from a line, or
// text in a language; `note` when there is nothing to show, and why.
void App::find_preview_own() {
    if (!find_open_ || find_->mode != kFindPick) return;
    find_->pv_own = true;
    find_->touch();
}

void App::find_preview_given(ListPreview p) {
    Find& f = *find_;
    if (!find_open_ || !f.pv_own) return;
    f.pv_note = p.note;
    f.pv_path = p.given && p.path.empty() ? "(text)" : p.path;
    f.pv_line = p.line;
    ++f.pv_serial;  // (what is being read for the row before it is not this one's)
    f.pv_given = std::make_shared<ListPreview>(std::move(p));
    f.touch();
    f.pv_given_rows = 0;
    dirty_ = true;
}

// The item chosen in the list on show (its place in what was given), or -1.
i64 App::find_pick_at() const {
    const Find& f = *find_;
    return find_open_ && f.mode == kFindPick && f.sel < f.entries.size() ? static_cast<i64>(f.entries[f.sel].index) : -1;
}

// ---------------------------------------------------------------- frecency, pins, recent commands

// How far up Go to file a file's use takes it, as fuzzy scores go (a letter
// matched is 16): by how many times it has come to the front, counted for
// more the more lately it last did, as zoxide weighs a folder.
int App::use_boost(const FileUse& u, i64 now) {
    if (!u.count) return 0;
    const i64 age = now - u.when;
    const double weight = age < 3600 ? 4 : age < 86400 ? 2 : age < 7 * 86400 ? 0.5 : 0.25;
    return std::min(24, static_cast<int>(6 * std::log2(1 + u.count * weight)));
}

// The file in front, counted once each time it comes there (opened, its
// tab chosen, gone to), but not as a session brings files back.
void App::use_note() {
    if (!pane_ || !pane_->doc || restoring_) return;
    const Doc& d = *pane_->doc;
    if (d.id == used_front_) return;
    used_front_ = d.id;
    panel_front(d.file().empty() || (!d.title.empty() && d.page_of.empty()) ? std::string() : full_path(d.file()));
    if (d.ed.path.empty() || !d.title.empty() || pane_->floating) return;
    FileUse& u = uses_[full_path(d.ed.path)];
    ++u.count;
    u.when = static_cast<i64>(std::time(nullptr));
    u.seq = ++use_seq_;
    // (The 400 used most lately are kept.)
    if (uses_.size() > 400) {
        auto oldest = uses_.begin();
        for (auto it = uses_.begin(); it != uses_.end(); ++it)
            if (it->second.when < oldest->second.when) oldest = it;
        uses_.erase(oldest);
    }
}

// The file in front pinned (at the end of the pins), or unpinned if it is
// pinned; at most pins.max (four unless set). Said on the bottom line.
void App::pin_toggle() {
    const Doc& d = *pane_->doc;
    if (d.ed.path.empty() || !d.title.empty()) {
        notify("Only a file can be pinned");
        return;
    }
    const std::string full = full_path(d.ed.path), name = full.substr(full.rfind('/') + 1);
    if (const auto it = std::ranges::find(pins_, full); it != pins_.end()) {
        pins_.erase(it);
        notify("Unpinned " + name);
    } else if (pins_.size() >= cfg_.pins_max) {
        notify(std::to_string(pins_.size()) + " files are pinned: unpin one first, or raise blit.opt.pins.max (Edit the pinned files lists them)", 1);
        return;
    } else {
        pins_.push_back(full);
        notify("Pinned " + name + (pins_.size() <= 4 ? " (" + chord_text(static_cast<SDL_Keycode>(SDLK_0 + pins_.size()), SDL_KMOD_ALT) + ")" : " (" + std::to_string(pins_.size()) + ": in Go to file's list)"));
    }
    dirty_ = true;
}

void App::pin_go(size_t n) {
    if (n >= pins_.size()) {
        notify("No file is pinned at " + std::to_string(n + 1) + (pins_.empty() ? std::string(": ") + chord_text(SDLK_0, SDL_KMOD_ALT) + " pins the file in front" : std::string()));
        return;
    }
    lsp().remember_place();  // (Ctrl-O comes back from it)
    open_path(pins_[n].c_str());
    dirty_ = true;
}

// The pinned files as text, a path a line, in their order: lines moved,
// taken away or added, then saved, are the pins.
void App::pins_edit() {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->pins_list) {
                focus_pane(p.get());
                tab_show(i);
                return;
            }
    std::string text;
    for (const std::string& pin : pins_) text += pin + "\n";
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "Pinned files";
    d->pins_list = true;
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    tab_show(pane_->tab + 1);
    panel_focus(false);
    notify("A path a line, in order (the first four on Alt-1 to Alt-4): save to keep them");
}

bool App::pins_apply(Doc& d) {
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    std::vector<std::string> pins;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
        line.erase(0, std::min(line.find_first_not_of(" \t"), line.size()));
        at = end + 1;
        if (line.empty()) continue;
        line = full_path(line);
        if (std::ranges::find(pins, line) == pins.end()) pins.push_back(std::move(line));
    }
    if (pins.size() > cfg_.pins_max) {
        notify(std::to_string(pins.size()) + " files, but blit.opt.pins.max is " + std::to_string(cfg_.pins_max) + ": take some away, or raise it", 1);
        return false;
    }
    pins_ = std::move(pins);
    d.ed.mark_saved();
    notify(pins_.empty() ? std::string("No file is pinned") : std::to_string(pins_.size()) + (pins_.size() == 1 ? " file pinned" : " files pinned"));
    dirty_ = true;
    return true;
}

std::string App::pins_dump() const {
    std::string out = "pins:";
    for (size_t i = 0; i < pins_.size(); ++i) out += " " + std::to_string(i + 1) + "=" + pins_[i].substr(pins_[i].rfind('/') + 1);
    return pins_.empty() ? "pins: none" : out;
}

// The file in front, at a line (from 0) and a byte in it, with the line in
// the middle of the view.
void App::Find::go(App& a, u64 line, u64 col) {
    Doc& d = *a.pane_->doc;
    if (d.loading) {  // (on its way from another machine: there when it comes)
        d.goto_line = line;
        d.goto_col = static_cast<u32>(std::min<u64>(col, ~0u));
        d.goto_utf16 = false;
        return;
    }
    Editor& ed = d.ed;
    line = std::min<u64>(line, ed.buf.line_count() - 1);
    const u64 start = ed.buf.line_start(line);
    ed.move_to(std::min(start + col, ed.line_end(line)), false);
    a.vim_mouse();  // (Vim takes the cursor's new place as it would a click's)
    a.scroll_to_cursor();
    const double ch = a.font_->cell_h();
    a.fold_reveal();  // (a line folded away: its fold opens)
    a.pane_->target_y = std::clamp(static_cast<double>(a.row_of_line(line)) * ch - (a.view_h() - ch) / 2, 0.0, std::max(a.max_scroll_y(), 0.0));
    a.pane_->scroll_y = a.pane_->target_y;
    a.jump_landed();
    a.dirty_ = true;
}

void App::show_place(u64 line, u64 col) { Find::go(*this, line, col); }

// Opens a file in the split to the right of the one with the keyboard (a
// new one if there is none there), which gets the keyboard; a file
// another split shows is shown there too.
bool App::Find::open_beside(App& a, const std::string& path) {
    a.maximize_off(a.pane_->win);  // (the one beside it is behind it)
    const Pane& here = *a.pane_;
    Pane* dest = a.pane_at(here.x1 + 4, (here.y0 + here.y1) / 2);
    if (!dest) dest = a.split_pane(a.pane_, kEdgeRight);
    if (!dest) return a.open_path(path.c_str());  // (no room for another split)
    return open_in(a, dest, path, false);
}

// Opens a file in a split, which gets the keyboard: in its tab there if
// it has one; a file another split shows, as a second view of the same
// text (a picture, a PDF or the like moves there instead). drop_blank: the
// split was made for it (Cmd+\), and the new file it was made with goes if
// nothing was typed in it.
bool App::Find::open_in(App& a, Pane* dest, const std::string& path, bool drop_blank) {
    const std::string full = full_path(path);
    auto done = [&] {
        a.panel_focus(false);
        a.pick_theme();
        a.dirty_ = true;
        return true;
    };
    for (size_t i = 0; i < dest->docs.size(); ++i)
        if (!dest->docs[i]->ed.path.empty() && full_path(dest->docs[i]->ed.path) == full) {
            a.focus_pane(dest);
            a.tab_show(i);
            return done();
        }
    Pane* where = nullptr;
    size_t index = 0;
    if (a.find_open(full, &where, &index) && where != dest && a.shareable(*where->docs[index])) {
        a.focus_pane(dest);
        if (dest->docs.empty()) {
            a.add_doc(0);
            a.tab_show(0);
        }
        a.show_also(where, index);  // (in place of the split's new file, if nothing was typed in it)
        return done();
    }
    if (a.find_open(full, &where, &index)) {
        const u64 id = where->docs[index]->id;
        a.move_doc(where, index, dest, dest->docs.size());
        a.focus_pane(dest);
        for (size_t i = 0; drop_blank && i < a.pane_->docs.size() && a.pane_->docs.size() > 1; ++i) {
            const Doc& d = *a.pane_->docs[i];
            if (d.id != id && d.ed.path.empty() && !d.ed.modified() && d.ed.buf.size() == 0 && d.title.empty() && d.has_own_text()) {
                a.tab_close(i, true);
                break;
            }
        }
        return done();
    }
    a.focus_pane(dest);
    if (dest->docs.empty()) {  // a new split: a new file, which the one opened takes the place of
        a.add_doc(0);
        a.tab_show(0);
    }
    if (!a.open_path(path.c_str())) return false;
    return done();
}

// The list of earlier searches that the field with the keyboard has (null: none).
const char* App::Find::kept_field(const Find& f) {
    const bool looks = f.mode == kFindText || f.mode == kFindFile;
    if (looks && f.in_with) return "Find: replace with";
    if (looks && f.in_globs) return "Find: in files";
    switch (f.mode) {
        case kFindNames: return "Find: files";
        case kFindText: return "Find: text in files";
        case kFindFile: return "Find: text in the file";
        case kFindAll: return "Find: everywhere";
        default: return nullptr;
    }
}

// The box shuts, or turns to something else: what was looked for, kept. A
// name typed in Go to file only when it led to a file: it is a few letters
// of one. (What the box put there itself was not looked for.)
void App::Find::keep_looked_for(App& a, bool chosen) {
    const Find& f = *a.find_;
    if (f.mode == kFindNames || f.mode == kFindAll) {
        if (chosen && !f.query.empty() && !f.sigil) a.find_kept(f.mode == kFindNames ? "Find: files" : "Find: everywhere", f.typed);
        return;
    }
    if (f.mode != kFindText && f.mode != kFindFile) return;
    const bool went = chosen || f.used;
    if (f.typed.empty() || (!went && f.typed == f.opened_with)) return;
    if (f.mode == kFindText && !f.globs.empty()) a.find_kept("Find: in files", f.globs);
    if (f.replacing && went && !f.with.empty()) a.find_kept("Find: replace with", f.with);
    a.find_kept(f.mode == kFindText ? "Find: text in files" : "Find: text in the file", f.typed);
}

// A word on the bottom line: Vim's, with its modes on; else a message box.
void App::Find::say(App& a, const std::string& text) {
    if (a.cfg_.modal) a.vim_->say(text);
    else a.notify(text);
    a.dirty_ = true;
}

void App::find_create() { find_ = std::make_shared<Find>(); }
FindBox& App::find_state() { return *find_; }
void App::find_say(const std::string& text) { Find::say(*this, text); }

void App::find_save_for(u64 doc) { find_->save_doc = doc; }
void App::find_copy_for(const std::string& from, bool here) {
    find_->copy_from = from;
    find_->copy_here = here;
    find_->listed.clear();
    find_query();  // (listed again: what is typed is this machine's path, or the other's)
}

bool App::find_is_open() const { return find_open_; }

// The box is open for a name to save a file under.
bool App::naming_file() const { return find_open_ && find_->mode == kFindSave; }

// Opens the box (or, open already, turns it to another purpose).
// (Typed answers to ssh are not left in memory.)
static void wipe(std::string& s) {
    volatile char* p = s.data();
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}

// Files come and go: the next time the box opens it reads the folder again.
void App::find_stale() { find_->stale = true; }

void App::find_open(int mode, const std::string& typed) {
    Find& f = *find_;
    if (mode != kFindAsk) find_held_drop();  // (opened over a question: the box under that does not come back)
    if (find_open_ && f.script() && !(mode == f.mode && f.script())) find_close(false);  // (a script's picker is answered "nothing")
    f.chose = nullptr;  // (see find_choose)
    f.chose_item = nullptr;
    f.chose_marked = nullptr;
    f.sigil = 0;
    f.back_to = -1;
    f.typed_changed = nullptr;
    f.as_given = false;
    f.waiting.clear();
    f.on_tab = nullptr;
    f.chose_typed = nullptr;
    f.moved = nullptr;
    f.on_side = nullptr;
    f.question.clear();
    f.swatch.clear();
    f.item_notes.clear();
    f.item_reasons.clear();
    f.item_heads.clear();
    f.on_alt = nullptr;
    f.filter_by = nullptr;
    f.copy_from.clear();
    f.copy_here = false;
    if (auto back = std::exchange(f.cancelled, nullptr)) back();  // (what a list tried out is put back)
    if (mode != kFindNames && mode != kFindText) f.into_pane = 0;  // (Tab between those two keeps it)
    if (find_open_ && f.mode == kFindAsk && mode != kFindAsk) {  // (ssh's question waits, and comes back when this box shuts)
        wipe(f.typed);
        f.ask_id = 0;
    }
    lsp().lsp_close(LspFeature::kPopAll);
    if (find_open_) f.keep_hits(), qf_from_search();  // (for F4 to go through, and ]q)
    if (find_open_) Find::keep_looked_for(*this, false);
    find_kept_step(nullptr, 0, {}, nullptr);
    f.marks.clear();
    finding().term_let_go();  // (a terminal's search turned to something else)
    const std::string* root = panel_root();
    std::string workdir = root ? *root : default_workdir();
    // (With a file of a commit or an image in front, or a folder of one
    // chosen to search in: that tree's files, not the project's.)
    if (mode == kFindText && f.scope == kScopeFolder) {
        if (!f.scope_tree.empty()) workdir = f.scope_tree;
    } else if (const std::string front = pane_ && pane_->doc && (mode == kFindNames || (mode == kFindText && f.scope != kScopeChanged)) ? pane_->doc->file() : std::string(); tree_address(front)) {
        std::string host, there;
        workdir = panel_extras_top(front);
        if (workdir.empty() && split_remote(front, &host, &there)) workdir = remote_prefix(host);
    }
    find_open_ = true;
    if (mode != kFindAsk) f.secret = false;  // (find_ask's own, set before; find_ask_hidden's, after)
    f.mode = mode;
    f.typed = typed;
    f.sel = f.top = 0;
    f.hover = -1;
    // A line put there to start from (a name to rename, a value to change,
    // a list's choice) is selected: typing replaces it, an arrow key keeps
    // it to type onto. (A path is typed onto: it is where to look.)
    f.all = !typed.empty() && (mode == kFindInput || mode == kFindPick);
    f.beside = false;
    f.replacing = f.in_with = f.with_all = f.asking = f.show_first = false;  // (asked for afterwards, by whoever wants them)
    f.in_globs = f.globs_all = false;
    f.cur_ok = false;
    f.seen_cols = 0;  // (as wide as this purpose needs)
    f.pv_own = f.pv_tall = false;
    f.pv_given = nullptr;
    f.pv_path.clear();  // (the preview read afresh)
    f.pv_line = -2;
    f.pv_note.clear();
    f.pv = nullptr;
    if (mode == kFindFile) {  // the file in front, from where its cursor (or selection) is
        f.file_doc = pane_->doc->id;
        const Editor& ed = pane_->doc->ed;
        u64 lo = 0, hi = 0;
        f.file_from = vim_selection(&lo, &hi) ? lo : ed.has_selection() ? ed.sel_min() : ed.cursor();
        f.all = !f.typed.empty();  // (typing replaces what was put there)
        f.in_sel = false;
        f.sel_lo = f.sel_hi = 0;  // (FindFeature::file_open's to say)
        f.starts_key = 0;
    }
    if (mode == kFindNames || mode == kFindText || mode == kFindAll) {
        if (!f.engine) {
            f.engine = std::make_unique<Finder>(&finder_hooks());
            f.engine->set_notify([] {
                post_wake(Wake::kFind);
            });
        }
        FinderOptions o;
        o.ignore = cfg_.search_ignore;
        o.hidden = cfg_.search_hidden;
        o.gitignore = cfg_.search_gitignore;
        if (!is_remote(workdir)) o.also = panel_extras();  // (the session's other folders, on this machine)
        const bool other = f.root != workdir || o.ignore != f.walked_opt.ignore || o.hidden != f.walked_opt.hidden || o.gitignore != f.walked_opt.gitignore || o.also != f.walked_opt.also;
        const u64 now = SDL_GetTicksNS();
        const bool unread = f.shown && f.shown->index && !f.shown->index->error.empty();  // (another machine's that could not be listed: asked again)
        const bool walk = other || f.stale || unread || !f.walked_ns || now - f.walked_ns > kWalkAgainNs;
        f.walked_opt = o;
        f.engine->set_options(std::move(o));
        if (f.root != workdir) f.shown = nullptr;
        f.root = workdir;
        if (walk) {  // (in the background: what is typed is searched for in the list there is, and again when the new one is in)
            f.walked_ns = now;
            f.stale = false;
            f.engine->index(workdir);
        }
        if (mode == kFindNames) Find::list_near(*this);
        if (mode == kFindText && f.typed.empty()) {
            // What is selected in the text is what is searched for (its first
            // line); else what was searched for last. Either is selected, so
            // that typing replaces it.
            const Editor& ed = pane_->doc->ed;
            u64 lo = 0, hi = 0;
            if (!vim_selection(&lo, &hi) && ed.has_selection()) lo = ed.sel_min(), hi = ed.sel_max();
            if (hi > lo) {
                std::string words = ed.buf.text(lo, std::min<u64>(hi - lo, 400));
                if (const size_t nl = words.find('\n'); nl != std::string::npos) words.resize(nl);
                else if (hi - lo > 400) pop_char(&words);  // (it may have been cut in the middle of a character)
                const size_t a = words.find_first_not_of(" \t\r"), b = words.find_last_not_of(" \t\r");
                f.typed = a == std::string::npos ? std::string() : words.substr(a, b + 1 - a);
            }
            if (f.typed.empty()) f.typed = f.last_text;
            f.all = !f.typed.empty();
        }
    } else if (f.path() && f.typed.empty()) {
        f.typed = tilde_path(workdir) + "/";  // a path starts in the working directory
    }
    f.opened_with = f.typed;
    f.used = false;
    f.has_kept = Find::kept_field(f) && find_kept_any(Find::kept_field(f));
    find_query();
    dirty_ = true;
}

void App::find_resume() {
    Find& f = *find_;
    if (find_open_) find_close(false);
    const Find::Last l = f.resume;
    if (l.mode < 0) return notify("No finder has been open yet", 1);
    if (l.mode == kFindPick) {
        find_choose_item(l.prompt, l.typed_changed ? std::vector<std::string>() : l.items, l.chose_item, l.typed);
        f.all = false;  // (typed onto, as it was left)
        if (l.typed_changed) {  // (rows that come as it is typed: asked for again)
            f.as_given = l.as_given;
            f.typed_changed = l.typed_changed;
            f.typed_asked = f.typed;
            f.typed_changed(f.typed);
        } else {
            if (!l.notes.empty()) find_notes(l.notes);
            if (!l.reasons.empty()) find_reasons(l.reasons);
            if (!l.heads.empty()) find_headings(l.heads);
            if (l.chose_marked) find_on_mark(l.chose_marked);
        }
        f.on_alt = l.on_alt;
    } else {
        if (l.mode == kFindCommand || l.mode == kFindAll) {  // (the commands' rows, as the command search makes them)
            Find::load_commands(*this);
            f.capture = f.chord_query = false;
        }
        find_open(l.mode, l.typed);
        f.all = false;
    }
    // (the row it was on: kept as the rows come, where they are not here yet)
    const size_t n = f.count();
    f.sel = n ? std::min<u32>(l.sel, static_cast<u32>(n - 1)) : l.sel;
    f.top = std::min(l.top, f.sel);
    dirty_ = true;
}

void App::find_drop_script() {
    if (find_->held && find_->held->script()) find_held_drop();
    if (find_open_ && find_->script()) find_close(false);
}

void App::find_pick(std::vector<std::string> items, const std::string& prompt, bool input, const std::string& typed) {
    Find& f = *find_;
    if (find_open_ && f.script()) find_close(false);  // (the one open is answered "nothing" first)
    f.items = std::move(items);
    f.prompt = prompt;
    find_open(input ? kFindInput : kFindPick, typed);
    f.all = false;  // (a script's default is typed onto, as vim.ui.input's is)
}

FindBox::Held FindBox::now() const {  // the box as it is, whole
    const FindBox& f = *this;
    Held h;
    h.mode = f.mode, h.back_to = f.back_to;
    h.typed = f.typed, h.prompt = f.prompt, h.question = f.question, h.waiting = f.waiting, h.copy_from = f.copy_from;
    h.sel = f.sel, h.top = f.top;
    h.question_warns = f.question_warns, h.any_name = f.any_name, h.as_given = f.as_given, h.copy_here = f.copy_here, h.secret = f.secret, h.all = f.all;
    h.replacing = f.replacing, h.in_with = f.in_with, h.with_all = f.with_all, h.in_globs = f.in_globs, h.globs_all = f.globs_all, h.show_first = f.show_first;
    h.in_sel = f.in_sel, h.pv_own = f.pv_own, h.pv_tall = f.pv_tall, h.into_pane = f.into_pane, h.file_doc = f.file_doc, h.file_from = f.file_from, h.sel_lo = f.sel_lo, h.sel_hi = f.sel_hi;
    h.moved_at = f.moved_at;
    h.items = f.items, h.item_notes = f.item_notes, h.item_reasons = f.item_reasons, h.item_heads = f.item_heads, h.swatch = f.swatch;
    h.marks = f.marks;
    h.chose = f.chose, h.typed_changed = f.typed_changed, h.on_tab = f.on_tab;
    h.chose_typed = f.chose_typed, h.chose_item = f.chose_item, h.moved = f.moved;
    h.chose_marked = f.chose_marked, h.cancelled = f.cancelled, h.on_side = f.on_side;
    h.on_alt = f.on_alt, h.filter_by = f.filter_by;
    return h;
}

FindBox::Given::~Given() {
    if (box.secret) wipe(box.typed);
}

// The box open now put aside, whole, for ssh's or a program's question to
// take its place; put back as it was once that is answered; or, when
// another box opens over the question, let go of as if it had been closed.
void App::find_hold() {
    Find& f = *find_;
    f.held = f.now();
    f.marks.clear();
    f.chose = nullptr, f.typed_changed = nullptr, f.on_tab = nullptr, f.chose_typed = nullptr, f.chose_item = nullptr, f.moved = nullptr;
    f.chose_marked = nullptr, f.cancelled = nullptr, f.on_side = nullptr, f.on_alt = nullptr, f.filter_by = nullptr;
    if (f.secret) wipe(f.typed);  // (kept with the box alone)
}

void App::find_unhold() {
    Find& f = *find_;
    if (!f.held) return;
    Find::Held h = std::move(*f.held);
    f.held.reset();
    find_put_back(std::move(h));
}

template <class Held>
void App::find_put_back(Held h) {
    Find& f = *find_;
    f.items = std::move(h.items);
    f.prompt = h.prompt;
    find_open(h.mode, h.typed);
    f.typed = h.typed, f.all = h.all, f.back_to = h.back_to;
    f.question = h.question, f.question_warns = h.question_warns, f.waiting = h.waiting, f.copy_from = h.copy_from, f.copy_here = h.copy_here;
    f.any_name = h.any_name, f.secret = h.secret, f.into_pane = h.into_pane;
    f.replacing = h.replacing, f.in_with = h.in_with, f.with_all = h.with_all, f.in_globs = h.in_globs, f.globs_all = h.globs_all, f.show_first = h.show_first;
    f.pv_own = h.pv_own, f.pv_tall = h.pv_tall, f.moved_at = h.moved_at;
    if (f.file() && f.file_doc == h.file_doc) f.file_from = h.file_from, f.in_sel = h.in_sel, f.sel_lo = h.sel_lo, f.sel_hi = h.sel_hi;
    f.item_notes = std::move(h.item_notes), f.item_reasons = std::move(h.item_reasons), f.item_heads = std::move(h.item_heads), f.swatch = std::move(h.swatch);
    f.marks = std::move(h.marks);
    f.chose = std::move(h.chose), f.on_tab = std::move(h.on_tab), f.chose_typed = std::move(h.chose_typed);
    f.chose_item = std::move(h.chose_item), f.moved = std::move(h.moved), f.chose_marked = std::move(h.chose_marked);
    f.cancelled = std::move(h.cancelled), f.on_side = std::move(h.on_side), f.on_alt = std::move(h.on_alt), f.filter_by = std::move(h.filter_by);
    f.as_given = h.as_given, f.typed_changed = std::move(h.typed_changed);
    if (h.secret) wipe(h.typed);
    f.typed_asked = f.typed;
    find_query();  // (read again, with what it is for)
    if (f.typed_changed) f.typed_changed(f.typed);  // (rows that came meanwhile had no list to go to: asked for again)
    // (The row it was on; a list from the worker has none yet: kept as they come.)
    const size_t n = f.count();
    f.sel = n ? std::min<u32>(h.sel, static_cast<u32>(n - 1)) : h.sel;
    f.top = std::min(h.top, f.sel);
    f.touch();
}

void App::find_held_drop() {
    Find& f = *find_;
    if (!f.held) return;
    Find::Held h = std::move(*f.held);
    f.held.reset();
    if (h.secret) wipe(h.typed);
    if (h.mode == kFindSave) quit_after_save_ = close_after_save_ = false;  // (as closing it: no name)
    if (h.cancelled) h.cancelled();
    if (h.script()) script_chose(false, -1, {});
}

void App::find_ask(const RemoteAsk& a) {
    Find& f = *find_;
    if (find_open_ && f.mode != kFindAsk) find_hold();  // (that box comes back when this is answered)
    f.ask_id = a.id;
    f.ask_host = a.host;
    f.secret = a.secret;
    // (A program's: which one asks, before what it asks.)
    f.prompt = a.who.empty() || a.prompt.starts_with(a.who) || a.prompt.starts_with("[" + a.who + "]") ? a.prompt : a.who + ": " + a.prompt;
    f.ask_program = a.program;
    f.ask_keep = a.keep;
    f.ask_keeping = a.keep && cfg_.remember_passwords;
    find_open(kFindAsk);
}

// The command search: every command, with its keys.
void App::palette_open() {
    Find& f = *find_;
    if (find_open_ && f.script()) find_close(false);
    Find::load_commands(*this);
    f.capture = f.chord_query = false;
    find_open(kFindCommand);
}

// The command search, looking up the next keys pressed (Option+K in it).
void App::palette_keys() {
    palette_open();
    find_->capture = true;
}

// Search everywhere: the commands searched as the command search has them.
void App::find_everywhere() {
    Find& f = *find_;
    if (find_open_ && f.script()) find_close(false);
    Find::load_commands(*this);
    f.capture = f.chord_query = false;
    f.typed_asked.clear();
    find_open(kFindAll);
}

bool App::find_everywhere_open() const { return find_open_ && find_->mode == kFindAll; }

void App::find_everywhere_rebuild() {
    if (find_everywhere_open()) Find::build_all(*this);
}

// Every command, with its keys and what is searched: its name and its keys, in words.
void App::Find::load_commands(App& a) {
    Find& f = *a.find_;
    f.items.clear();
    f.item_keys.clear();
    f.item_search.clear();
    f.item_syms.clear();
    f.item_ids.clear();
    for (PaletteItem& it : a.palette_items()) {
        if (!(it.id & 0x80000000u) && !a.lab_allows(it.title)) continue;  // (a kind of target the project does not have: an FPGA's, with no FPGA; never a plugin's)
        std::string words = it.title + " " + it.keys;
        // (Words a command is looked for by that its name does not have.)
        // (Other editors' words, VS Code's mostly, for the commands people look for by them.)
        static constexpr std::pair<std::string_view, std::string_view> kAlso[] = {
            {"Choose the probe\xE2\x80\xA6", " board cable port"},
            {"Show the devices", " hardware usb probe cable serial port meter instrument in use"},
            {"Show the board farm", " labgrid jumpstarter lab remote hardware reserve lock power console place exporter lease"},
            {"Open a debug bundle\xE2\x80\xA6", " crash report session shared replay"},
            {"Comment or uncomment the lines", " toggle line comment"},
            {"Transform the text\xE2\x80\xA6", " sort lines unique duplicates reverse trim blanks uppercase lowercase title escape unescape encode decode base64 url hex"},
            {"Change the name's case (snake, camel, Pascal, kebab, upper)", " snake_case camelCase PascalCase kebab-case UPPER_CASE transform"},
            {"Generate a table or test data\xE2\x80\xA6", " lookup lut formula sine fixed point random prbs lfsr uuid guid seed readmemh mem array pattern"},
            {"Quantize a filter from MATLAB\xE2\x80\xA6", " fixed point coefficients fir iir biquad sos round export hdl verilog vhdl digitalfilter"},
            {"Quantize a filter from SciPy\xE2\x80\xA6", " fixed point coefficients fir iir biquad sos round export hdl verilog vhdl python"},
            {"Go to line\xE2\x80\xA6", " goto line number"},
            {"Make the text bigger", " zoom in font size increase"},
            {"Make the text smaller", " zoom out font size decrease"},
            {"Reset text size", " zoom reset font size"},
            {"Make the interface bigger", " zoom ui scale"},
            {"Make the interface smaller", " zoom ui scale"},
            {"Reset the interface size", " zoom ui scale"},
            {"Show the keys", " keybindings keyboard shortcuts hotkeys"},
            {"Open the manual", " help documentation docs"},
            {"About blit", " version"},
            {"Command search", " command palette"},
            {"Go to file", " quick open"},
            {"Search in files", " find in files grep"},
            {"Replace in files", " find and replace in files"},
            {"Show or hide the side panel", " toggle sidebar explorer"},
            {"Show Files", " explorer sidebar tree"},
            {"Show or hide the terminal", " toggle panel integrated terminal"},
            {"Soft wrap (on or off)", " word wrap"},
            {"Settings", " preferences options configuration"},
            {"Choose a theme\xE2\x80\xA6", " color colour scheme"},
            {"Go to a symbol in the project", " workspace symbol"},
            {"Show the file's outline", " document symbol breadcrumbs"},
            {"Format the file, or the selected lines", " format document prettier"},
            {"Rename the symbol\xE2\x80\xA6", " refactor"},
            {"Move the lines up", " move line up"},
            {"Move the lines down", " move line down"},
            {"Delete the lines", " delete line remove"},
            {"Remove the invisible characters", " delete zero width bidi unicode strip"},
            {"Split to the right", " split editor"},
            {"Close the tab", " close editor"},
            {"Close the other tabs", " close other editors"},
            {"Close all tabs", " close all editors"},
            {"Reopen the closed tab", " reopen closed editor undo close"},
            {"Copy the file's path", " copy full absolute path of active file"},
            {"Copy the file's path in the project", " copy relative path of active file"},
            {"Copy the file's path and line", " copy path:line number reference location"},
            {"Duplicate the file", " copy file folder save a copy"},
            {"Rename the file\xE2\x80\xA6", " move file"},
            {"Revert to disk", " revert file reload discard changes"},
            {"Stop trusting this folder", " untrust restricted mode"},
            {"Show what this is", " hover"},
            {"Show the GPU's waves", " warps cuda threads lanes"},
            {"Show the GPU's vector registers", " cuda warp lanes"},
            {"Show the GPU's dispatches", " cuda kernels devices agents queues"},
            {"Check a GPU program for memory errors and races\xE2\x80\xA6", " asan racecheck memcheck cuda compute-sanitizer"},
        };
        for (const auto& [title, also] : kAlso)
            if (it.title == title) words += also;
        words += command_former_names(it.title);
        for (char& ch : words)
            if (ch == '+') ch = ' ';
        // (One that turns something on or off says which it is now, before its keys.)
        const std::string syms = key_symbols(it.keys, *a.font_);
        f.item_syms.push_back(it.state < 0 ? syms : std::string(it.state ? "on" : "off") + (syms.empty() ? "" : "  " + syms));
        f.items.push_back(std::move(it.title));
        f.item_keys.push_back(std::move(it.keys));
        f.item_search.push_back(std::move(words));
        f.item_ids.push_back(it.id);
    }
    f.item_places = a.command_places(f.items, f.item_ids);
}

// Search everywhere's rows: with nothing typed, the files open and opened
// lately, as Go to file has them; else the best few of each kind that has
// what is typed, under its heading. The row chosen stays chosen as rows
// come (the files from the worker, the symbols from the server); until a
// key has moved it, the first is.
void App::Find::build_all(App& a) {
    Find& f = *a.find_;
    Near was;
    const bool keep = f.moved_all && f.sel < f.near.size() && f.near[f.sel].heading.empty();
    if (keep) was = f.near[f.sel];
    if (f.query.empty()) {
        list_near(a);
    } else {
        f.near.clear();
        const std::vector<FuzzyTerm> terms = fuzzy_terms(f.query);
        auto section = [&](const char* heading) {
            Near e;
            e.heading = heading;
            f.near.push_back(std::move(e));
            return f.near.size();
        };
        auto close = [&](size_t from) {  // (a heading with nothing under it goes)
            if (f.near.size() == from) f.near.pop_back();
        };
        // (Another machine's folder with no connection to it: why its files
        // and symbols are missing, or may be old, first; the rest is here.)
        const bool ours = f.shown && !f.shown->text && f.shown->index && f.shown->index->root == f.root;
        if (std::string why = host_down(f.root); !why.empty() || (ours && !f.shown->note.empty())) {
            Near e;
            e.kind = Near::kNote;
            e.heading = why.empty() ? f.shown->note : std::move(why);
            f.near.push_back(std::move(e));
        }
        size_t from = section("Files");
        if (ours) {
            const bool current = f.shown->serial == f.serial;
            for (size_t i = 0; i < f.shown->hits.size() && f.near.size() - from < kAllFiles; ++i) {
                const std::string_view rel = f.shown->index->path(f.shown->hits[i].file);
                if (!current && fuzzy_path_score(terms, rel) < 0) continue;  // (an earlier search's, until this one's come: those that still match)
                if (rel.starts_with("../")) continue;  // (an open file outside the folder: below, by its whole path)
                Near e;
                e.full = index_path(*f.shown->index, rel);
                const size_t slash = rel.rfind('/');
                e.name = std::string(slash == std::string_view::npos ? rel : rel.substr(slash + 1));
                if (slash != std::string_view::npos) e.folder = std::string(rel.substr(0, slash));
                f.near.push_back(std::move(e));
            }
        }
        // (Open files outside the folder, which its search cannot list:
        // init.lua, a plugin's file, another project's.)
        std::set<std::string> outside_seen;
        for (const std::unique_ptr<Pane>& p : a.panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) {
                if (d->ed.path.empty() || !d->title.empty() || f.near.size() - from >= kAllFiles) continue;
                std::string full = is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path);
                if (!f.root.empty() && full.starts_with(f.root + "/")) continue;
                const size_t slash = full.rfind('/');
                const std::string name = slash == std::string::npos ? full : full.substr(slash + 1);
                if (std::ranges::any_of(terms, [&](const FuzzyTerm& t) { return fuzzy_path_score({&t, 1}, t.filter() ? full : name) < 0; }) || !outside_seen.insert(full).second) continue;
                Near e;
                e.full = full;
                e.name = name;
                e.folder = slash == std::string::npos ? std::string() : full.substr(0, slash);
                f.near.push_back(std::move(e));
            }
        close(from);
        // (A symbol's name has the words; its filters are of its place too.)
        auto matches = [&](const std::pair<std::string, std::string>& s) {
            return std::ranges::all_of(terms, [&](const FuzzyTerm& t) { return fuzzy_score(t, t.filter() ? s.first + "  " + s.second : s.first) >= 0; });
        };
        from = section("Symbols");
        const std::vector<std::pair<std::string, std::string>>& symbols = a.lsp().lsp_symbol_rows();
        // (The project's own first, in the server's order: a system
        // header's, an SDK's macros, after them.)
        std::vector<u32> order;
        std::vector<int> outside(symbols.size());
        for (u32 i = 0; i < symbols.size(); ++i) {
            if (!matches(symbols[i])) continue;  // (the server's answer to what was typed before, until this one's comes)
            const std::string& said = symbols[i].second;
            const size_t dot = said.rfind("\xC2\xB7 ");
            const std::string_view where = dot == std::string::npos ? std::string_view(said) : std::string_view(said).substr(dot + 3);
            outside[i] = !where.empty() && (where.front() == '/' || where.front() == '~');
            order.push_back(i);
        }
        std::ranges::stable_partition(order, [&](u32 i) { return !outside[i]; });
        for (const u32 i : order) {
            if (f.near.size() - from >= kAllSymbols) break;
            Near e;
            e.kind = Near::kSymbol;
            e.index = i;
            e.name = symbols[i].first;
            e.folder = symbols[i].second;
            f.near.push_back(std::move(e));
        }
        close(from);
        from = section("Commands");
        for (size_t i = 0; i < f.entries.size() && i < kAllCommands; ++i) {
            Near e;
            e.kind = Near::kCommand;
            e.index = f.entries[i].index;
            e.name = f.entries[i].name;
            f.near.push_back(std::move(e));
        }
        close(from);
        from = section("Settings");
        for (size_t i = 0; i < f.settings_found.size() && i < kAllSettings; ++i) {
            Near e;
            e.kind = Near::kSetting;
            e.name = f.settings_found[i].name;
            e.folder = config_lua(config_get(a.cfg_, e.name));
            f.near.push_back(std::move(e));
        }
        close(from);
    }
    size_t sel = f.near.size();
    if (keep)
        for (size_t i = 0; i < f.near.size() && sel == f.near.size(); ++i)
            if (const Near& e = f.near[i]; e.heading.empty() && e.kind == was.kind && e.full == was.full && e.name == was.name && e.folder == was.folder) sel = i;
    if (sel == f.near.size()) {
        sel = 0;
        while (sel < f.near.size() && !f.near[sel].heading.empty()) ++sel;
        if (sel == f.near.size()) sel = 0;
    }
    f.sel = static_cast<u32>(sel);
    f.touch();
    a.dirty_ = true;
}

// The box, for a path or a line that comes back to `chose` (kFindOpen: a
// file, kFindFolder: a folder, kFindInput: what is typed after `prompt`).
// (`onto`: `typed` is what was typed to open it, typed onto; else a line to
// start from, selected.)
void App::find_choose(int mode, const std::string& prompt, const std::string& typed, AskTake chose, bool onto, AskKeep keep) {
    Find& f = *find_;
    if (find_open_ && f.script()) find_close(false);
    f.items.clear();
    f.prompt = prompt;
    find_open(mode, typed);
    if (onto) f.all = false;
    f.chose = std::move(chose);
    f.any_name = false;
    command_asks(prompt, keep);
    if (mode == kFindFolder) find_query();  // (a new folder's name is offered once there is someone to hear it)
}

void App::find_ask_hidden(const std::string& prompt, AskTake chose) {
    find_choose(kFindInput, prompt, {}, std::move(chose), false, AskKeep::kNever);
    find_->secret = true;
}

void App::find_give(CommandAnswer a, const AskTake& chose, const std::string& given) {
    Find& f = *find_;
    const auto g = std::make_shared<Find::Given>();
    g->box = f.now(), g->typed_times = typed_times_;
    g->take_back = command_answered(std::move(a));
    if (f.mode == kFindInput) {
        f.chose = nullptr;
        if (f.secret) wipe(f.typed), f.secret = false;  // (a token: not left in the box)
        find_open_ = false;  // (shut without a script hearing of it)
        pane_->cache_rev = ~0ull;
        dirty_ = true;
    } else {
        find_close(true);
    }
    const auto before = std::exchange(f.giving, g);
    const std::string why = chose(given);
    const AskRefuse again = find_ask_again();
    f.giving = before;
    if (!why.empty()) again(why);
}

AskRefuse App::find_ask_again() {
    return [this, g = find_->giving](const std::string& why) {
        if (!g || find_open_ || typed_times_ != g->typed_times) return notify(why, 1);  // (another box has come since, or the user types on: not taken from under them)
        Find& f = *find_;
        g->take_back();
        find_put_back(g->box);
        f.question = why, f.question_warns = true;
        if (f.mode != kFindInput && f.mode != kFindPick) {  // (a file or a folder: its path is in the line, and would leave no room for why)
            std::string path = f.typed;
            while (path.size() > 1 && path.ends_with('/')) path.pop_back();
            for (const std::string& p : {full_path(path), path})
                if (const size_t at = p.size() > 1 ? f.question.find(p) : std::string::npos; at != std::string::npos) {
                    f.question.replace(at, p.size(), path_base(p));
                    break;
                }
        }
        if (f.mode == kFindInput || f.mode == kFindPick) f.all = !f.typed.empty();  // (as it was opened: typing replaces it, an arrow keeps it)
        f.touch();
        dirty_ = true;
    };
}

// (The box just opened for a file: a name not there is an answer too.)
void App::find_any_name() {
    find_->any_name = true;
    find_query();
}

// The box, with a list of blit's own to choose from: `chose` hears which (its index in items).
void App::find_choose_item(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chose, const std::string& typed) {
    Find& f = *find_;
    if (find_open_ && f.script()) find_close(false);
    // (The symbols "@" or "#" asked for: with what is typed after it, and a way back.)
    const bool asked = find_open_ && f.sigil;
    const int from = f.mode;
    const std::string start = asked ? f.typed.substr(1) : typed;
    f.items = std::move(items);
    f.prompt = prompt;
    f.typed_changed = {};
    find_open(kFindPick, start);
    f.chose_item = std::move(chose);
    if (asked) f.all = false, f.back_to = from;
    command_asks(prompt, AskKeep::kKeep);
}

// The box's question as "Repeat the last command" answers it (command_replay).
int App::find_replay(const CommandAnswer& a, int how) {
    Find& f = *find_;
    if (!find_open_ || f.mode != a.mode || ask_key(f.prompt) != a.prompt) return kReplayOther;
    if (f.mode == kFindPick && f.items.empty() && !f.typed_changed) return kReplayWait;
    if (a.withheld || f.secret || f.typed_changed || !how) return kReplayShown;
    if (!f.question.empty() && (f.mode == kFindPick || f.question_warns)) how = 1;  // (under a line to type, it only says how)
    if (a.mode == kFindInput) {
        f.typed = a.text;
        f.all = !f.typed.empty();
        find_query();
    } else if (a.mode == kFindPick) {
        f.typed = a.typed ? a.text : std::string();
        f.all = a.typed;
        find_query();
        if (a.typed && !f.entries.empty()) return kReplayShown;
        if (!a.rows.empty()) {  // (several, marked: every one of them there and told from the rest, or none is marked)
            std::vector<Find::Mark> marks;
            for (const std::string& text : a.rows) {
                if (!f.chose_marked || std::ranges::count(f.items, text) != 1) return kReplayShown;
                const int at = static_cast<int>(std::ranges::find(f.items, text) - f.items.begin());
                Find::Mark m;
                m.key = std::to_string(at);  // (Find::mark_of's, for a list of blit's own)
                m.item = at;
                marks.push_back(std::move(m));
            }
            f.marks = std::move(marks);
        } else if (!a.typed) {
            const auto row = [&](const Find::Entry& e) { return e.index < f.items.size() && f.items[e.index] == a.text; };
            if (std::ranges::count_if(f.entries, row) != 1) return kReplayShown;  // (gone, or two of them: chosen by hand)
            f.sel = static_cast<u32>(std::ranges::find_if(f.entries, row) - f.entries.begin());
        }
    } else {  // (a file or a folder)
        if (how == 2 && f.chose) {
            const AskTake chose = f.chose;
            find_give(a, chose, a.text);
            return kReplayDone;
        }
        f.typed = tilde_path(a.text);
        find_query();
    }
    f.touch();
    if (how != 2) return kReplayShown;
    find_accept();
    return kReplayDone;
}

void App::find_choose_items(const std::string& prompt, std::vector<std::string> items, std::function<void(std::vector<int>)> chose) {
    find_choose_item(prompt, std::move(items), [chose](int i) {
        if (i >= 0) chose({i});
    });
    find_on_mark(std::move(chose));
}

void App::find_live_items(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) {
    find_choose_item(prompt, {}, std::move(chose));
    Find& f = *find_;
    f.typed_changed = std::move(typed);
    f.typed_asked = f.typed;
    f.typed_changed(f.typed);
}

// The same, its rows (what typed gives find_set_items) shown as they come,
// in their order: what is typed is a question, not a filter of them.
void App::find_live_rows(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) {
    find_choose_item(prompt, {}, std::move(chose));
    Find& f = *find_;
    f.as_given = true;
    f.typed_changed = std::move(typed);
    f.typed_asked = f.typed;
    f.typed_changed(f.typed);
}

void App::find_headings(std::vector<bool> heads) {
    Find& f = *find_;
    f.item_heads = std::move(heads);
    find_query();
}

void App::find_on_alt(std::function<bool(SDL_Keycode)> fn) { find_->on_alt = std::move(fn); }

void App::find_filter_by(std::function<std::string(const std::string&)> fn) {
    find_->filter_by = std::move(fn);
    find_query();
}

void App::find_notes(std::vector<std::string> notes) {
    if (!find_open_ || find_->mode != kFindPick) return;
    find_->item_notes = std::move(notes);
    find_->touch();
}

void App::find_reasons(std::vector<std::string> why) {
    if (!find_open_ || find_->mode != kFindPick) return;
    find_->item_reasons = std::move(why);
    find_->touch();
}

void App::find_swatches(const std::vector<std::array<float, 4>>& colours) {
    if (!find_open_ || find_->mode != kFindPick) return;
    Find& f = *find_;
    f.swatch.assign(f.items.size(), 0);
    u32 used = 0;
    for (size_t i = 0; i < f.items.size() && i < colours.size(); ++i) {
        const std::array<float, 4>& c = colours[i];
        if (!(c[3] > 0)) continue;
        u32 k = 0;  // (one ink a colour)
        while (k < used && !std::equal(c.begin(), c.begin() + 3, f.swatch_rgb[k])) ++k;
        if (k == used) {
            if (used == kSwatchInks) continue;
            std::copy(c.begin(), c.end(), f.swatch_rgb[used++]);
            f.swatch_rgb[k][3] = 1;
        }
        f.swatch[i] = static_cast<u8>(kInkSwatch + k);
    }
    f.palette_gen = ~0ull;  // (the palette made again, with them)
    f.touch();
    dirty_ = true;
}

// A list of blit's own that is a question about something (the rows its
// answers): the question, in the footer, where the box says what it looks in.
// (Or, a warning, why its rows are fewer than they would be; under a line to
// type, what may be typed.)
void App::find_ask_footer(const std::string& question, bool warning) {
    if (!find_open_ || (find_->mode != kFindPick && find_->mode != kFindInput)) return;
    if (warning) command_is_careful();
    find_->question = question;
    find_->question_warns = warning;
    find_->touch();
    dirty_ = true;
}

// A line being typed (kFindInput, blit's own): Tab hears it (to complete it), and what is typed is changed.
void App::find_on_tab(std::function<void(const std::string&)> fn) {
    if (find_open_) find_->on_tab = std::move(fn);
}

// A list of blit's own where what is typed is an answer too: Enter with no
// row that has it gives it to fn (with nothing typed, Enter still does
// nothing).
void App::find_take_typed(AskTake fn) {
    if (find_open_ && find_->mode == kFindPick) find_->chose_typed = std::move(fn);
}

void App::find_set_typed(const std::string& typed) {
    if (!find_open_) return;
    find_->typed = typed;
    find_->touch();
    dirty_ = true;
}

std::string App::find_typed() const { return find_open_ ? find_->typed : std::string(); }

void App::find_set_items(std::vector<std::string> items) {
    Find& f = *find_;
    if (!find_open_ || f.mode != kFindPick || !f.typed_changed) return;
    f.items = std::move(items);
    f.waiting.clear();
    find_query();  // (the rows that have what is typed, the best first)
}

// A list opened before its rows have come (find_set_items brings them):
// what it says until then, "Reading the man pages…". Keys typed meanwhile
// are what is typed in it, not in the file behind it.
void App::find_wait(const std::string& what) {
    if (!find_open_ || find_->mode != kFindPick) return;
    find_->waiting = what;
    dirty_ = true;
}

// (Also one under a question: its rows, come now, open over that, which is asked again after.)
bool App::find_waiting(const std::string& prompt) const {
    if (!find_open_) return false;
    const Find& f = *find_;
    if (f.mode == kFindAsk && f.held) return f.held->mode == kFindPick && f.held->prompt == prompt && !f.held->waiting.empty();
    return f.mode == kFindPick && f.prompt == prompt && !f.waiting.empty();
}

// A list that is a tree: Right and Left on its rows (find_set_rows gives it
// the rows it has then).
void App::find_on_side(std::function<bool(int, bool)> fn) {
    if (find_open_) find_->on_side = std::move(fn);
}

void App::find_on_mark(std::function<void(std::vector<int>)> marked) {
    if (!find_open_ || find_->mode != kFindPick) return;
    find_->chose_marked = std::move(marked);
    find_->marks.clear();
    find_->touch();
}

char App::find_sigil() const { return find_open_ ? find_->sigil : '\0'; }

bool App::find_none(const std::string& why) {
    if (!find_sigil()) return false;
    find_->sigil_note = why;
    find_->touch();
    dirty_ = true;
    return true;
}

// "@" or "#" typed first: the symbols are asked for, once, and their list
// takes this one's place when they are here (find_choose_item).
void App::Find::symbols(App& a) {
    Find& f = *a.find_;
    f.near.clear();
    f.entries.clear();
    f.settings_found.clear();
    f.filters.clear();
    f.query.clear();
    f.go_line = f.go_col = 0;
    if (f.sigil == f.typed[0]) return;
    f.sigil = f.typed[0];
    f.sigil_note = f.sigil == '@' ? "Asking for this file's symbols\xE2\x80\xA6" : "Asking for the project's symbols\xE2\x80\xA6";
    if (f.sigil == '@') a.lsp().lsp_outline();
    else a.lsp().lsp_find_symbols();
}

// ---------------------------------------------------------------- rows marked

// What the row at `i` is, to mark it; false for one there is no taking
// several of (a heading, a command, a folder).
bool App::Find::mark_of(App& a, size_t i, Mark* out) {
    Find& f = *a.find_;
    if (i >= f.count() || f.heading(i)) return false;
    if (f.sections()) {
        if (f.near[i].kind != Near::kFile) return false;
        out->path = f.near[i].full;
    } else if (f.mode == kFindNames || f.mode == kFindText) {
        const FindHit& hit = f.shown->hits[i];
        out->rel = std::string(f.shown->index->path(hit.file));
        out->path = index_path(*f.shown->index, out->rel);
        if (f.mode == kFindText) {
            out->hit = hit;
            out->key = out->path + ":" + std::to_string(hit.line);
            return true;
        }
    } else if (f.mode == kFindOpen && !f.chose) {
        if (f.entries[i].kind != Entry::kPlain || f.entries[i].dir) return false;
        out->path = f.dir + f.entries[i].name;
    } else if (f.mode == kFindPick && f.chose_marked) {
        out->item = static_cast<int>(f.entries[i].index);
        out->key = std::to_string(out->item);
        return true;
    } else {
        return false;
    }
    out->key = out->path;
    return true;
}

bool App::Find::is_marked(App& a, size_t i) {
    const Find& f = *a.find_;
    Mark m;
    return !f.marks.empty() && mark_of(a, i, &m) && f.mark_at(m.key) < f.marks.size();
}

// The row chosen marked, or no longer; with `next`, the one after it chosen.
void App::find_mark(bool next) {
    Find& f = *find_;
    if (!find_open_ || f.sigil) return;
    find_current(400);  // (the rows of what is typed now)
    FindBox::Mark m;
    if (!Find::mark_of(*this, f.sel, &m)) return;
    if (const size_t at = f.mark_at(m.key); at < f.marks.size()) f.marks.erase(f.marks.begin() + static_cast<std::ptrdiff_t>(at));
    else f.marks.push_back(std::move(m));
    f.asking = false;
    if (next && f.sel + 1 < f.count()) find_move(1);
    f.touch();
    dirty_ = true;
}

// Every file marked, opened: in the order they were marked, each at the
// first of its lines marked, and the first of them in front.
void App::Find::open_marked(App& a) {
    Find& f = *a.find_;
    const std::vector<Mark> marks = f.marks;
    const bool beside = std::exchange(f.beside, false), text = f.mode == kFindText;
    Pane* into = nullptr;
    for (const std::unique_ptr<Pane>& p : a.panes_)
        if (f.into_pane && p->id == f.into_pane) into = p.get();
    if (text) {  // (F4 and ]q go on from the first)
        f.keep_hits();
        f.last_text = f.typed;
        f.last_at = 0;
        a.qf_from_search();
        if (f.last.get() == a.qf_.from) a.qf_.at = 0;
    }
    f.marks.clear();
    const std::shared_ptr<const FindResults> kept = f.last;
    const i64 kept_at = f.last_at;
    a.find_close(true);
    if (text) {  // (the marked hits, not all those the box had on show)
        f.last = kept;
        f.last_at = kept_at;
        a.qf_from_search();
    }
    a.lsp().remember_place();  // (Ctrl-O comes back from it)
    std::vector<std::string> opened;
    bool first = true;
    for (const Mark& m : marks) {
        if (std::ranges::find(opened, m.path) != opened.end()) continue;
        const bool ok = beside && first ? open_beside(a, m.path) : beside ? open_in(a, a.pane_, m.path, false) : into && first ? open_in(a, into, m.path, true) : a.open_path(m.path.c_str());
        if (!ok) continue;
        first = false;
        opened.push_back(m.path);
        if (!text) continue;
        const FindHit* at = &m.hit;
        for (const Mark& o : marks)
            if (o.path == m.path && o.hit.line < at->line) at = &o.hit;
        go(a, at->line, at->col);
    }
    if (opened.size() > 1) (void)open_in(a, a.pane_, opened.front(), false);
    a.dirty_ = true;
}

// A list of blit's own given other rows while it is open, the choice on
// the row at `at` (with nothing typed, the rows are in their order).
void App::find_set_rows(std::vector<std::string> items, size_t at) {
    Find& f = *find_;
    if (!find_open_ || f.mode != kFindPick) return;
    f.items = std::move(items);
    find_query();
    for (size_t i = 0; i < f.entries.size(); ++i)
        if (f.entries[i].index == at) f.sel = static_cast<u32>(i);
    f.moved_at = static_cast<int>(at);
    f.touch();
    dirty_ = true;
}

// The same, with each row tried out as the choice comes to it, from the
// one at `at` (which is in effect already).
void App::find_preview_item(const std::string& prompt, std::vector<std::string> items, size_t at, std::function<void(int)> moved,
                            std::function<void(int)> chose, std::function<void()> cancelled) {
    find_choose_item(prompt, std::move(items), std::move(chose));
    Find& f = *find_;
    const bool begun = f.back_to >= 0 && !f.typed.empty();  // (opened with a name typed: the best match, not where the cursor is)
    for (size_t i = 0; i < f.entries.size() && !begun; ++i)
        if (f.entries[i].index == at) f.sel = static_cast<u32>(i);
    f.moved = std::move(moved);
    f.cancelled = std::move(cancelled);
    f.moved_at = static_cast<int>(at);
    if (begun) Find::tried(*this);
    f.touch();
}

// The list just opened: `dropped` once it goes with nothing chosen.
void App::find_on_drop(std::function<void()> dropped) { find_->cancelled = std::move(dropped); }

// The choice has moved in a list whose rows are tried out: this one is.
void App::Find::tried(App& a) {
    Find& f = *a.find_;
    if (!f.moved || f.mode != kFindPick || f.sel >= f.entries.size()) return;
    const int index = static_cast<int>(f.entries[f.sel].index);
    if (index == f.moved_at) return;
    f.moved_at = index;
    f.moved(index);
}

// Go to file, for a split just made: what is chosen goes into it, and Esc
// leaves it with the new file it has.
void App::find_for_split(Pane* p) {
    find_open(kFindNames);
    find_->into_pane = p ? p->id : 0;
}

// What is typed in the box is a secret, or answers a question of ssh's or a
// program's (which may want one without saying so).
bool App::find_secret() const { return find_open_ && (find_->secret || find_->mode == kFindAsk); }

u64 App::find_ask_id() const { return find_open_ && find_->mode == kFindAsk ? find_->ask_id : 0; }

// The question went unanswered (the connection ended): the box goes.
void App::find_drop_ask() {
    if (find_ask_id()) {
        find_->ask_id = 0;  // (nobody to tell)
        find_close(false);
    }
}

void App::find_close(bool chosen) {
    Find& f = *find_;
    if (!find_open_) return;
    if (!chosen && f.mode != kFindAsk) command_box_shut();
    if (f.mode == kFindAsk) {
        if (!chosen && f.ask_id) Remote::answer(f.ask_id, nullptr);  // (connecting fails)
        f.ask_id = 0;
        wipe(f.typed);
        find_open_ = false;
        pane_->cache_rev = ~0ull;
        dirty_ = true;
        find_unhold();  // the box that was open before the question
        remote().asks();  // (another question, if there is one)
        return;
    }
    // (what Reopen the last finder opens again: the finders that look for
    // something, and blit's own lists, not a line asked for or a script's)
    if (f.mode == kFindNames || f.mode == kFindText || f.mode == kFindAll || f.mode == kFindCommand ||
        (f.mode == kFindPick && f.chose_item && !f.moved && !f.on_side && !f.chose_typed)) {
        Find::Last& l = f.resume;
        l = {};
        l.mode = f.mode, l.typed = f.typed, l.sel = f.sel, l.top = f.top;
        if (f.mode == kFindPick) {
            l.prompt = f.prompt, l.items = f.items, l.notes = f.item_notes, l.reasons = f.item_reasons, l.heads = f.item_heads;
            l.chose_item = f.chose_item, l.typed_changed = f.typed_changed, l.as_given = f.as_given;
            l.chose_marked = f.chose_marked, l.on_alt = f.on_alt;
        }
    }
    Find::keep_looked_for(*this, chosen);
    find_kept_step(nullptr, 0, {}, nullptr);
    find_open_ = false;
    if (f.secret) wipe(f.typed), f.secret = false;  // (a token not given: not left in the box either)
    f.keep_hits();  // (for F4 to go through)
    f.marks.clear();
    f.sigil = 0;
    qf_from_search();  // (and the quickfix list's: ]q, :cnext)
    if (f.mode == kFindFile && !f.pattern.empty() && !f.pattern.bad()) {  // what Cmd+G (and with modes n) goes on with
        f.last_file = f.pattern;
        if (cfg_.modal) vim_->set_search(f.pattern);
    }
    finding().term_let_go();
    f.beside = f.all = f.asking = false;
    if (f.engine) f.engine->cancel();
    if (!chosen && f.mode == kFindSave) quit_after_save_ = close_after_save_ = false;  // no name: what was to follow the save does not
    pane_->cache_rev = ~0ull;
    dirty_ = true;
    if (!chosen && f.script() && !f.chose && !f.chose_item) script_chose(false, -1, {});  // (the script hears that nothing was chosen)
    f.chose = nullptr;
    f.chose_item = nullptr;
    f.typed_changed = nullptr;
    f.on_tab = nullptr;
    f.chose_typed = nullptr;
    f.moved = nullptr;
    f.on_side = nullptr;
    f.into_pane = 0;
    if (auto back = std::exchange(f.cancelled, nullptr); back && !chosen) back();  // (Esc: what was tried out is put back)
    remote().asks();  // (a question ssh asked while this box was open)
}

// What is typed has changed: ask the worker again, or list the folder again.
void App::find_query() {
    Find& f = *find_;
    f.sel = f.top = 0;
    f.hover = -1;
    f.touch();
    dirty_ = true;
    if ((f.mode == kFindNames || f.mode == kFindAll) && (f.typed.starts_with('@') || f.typed.starts_with('#'))) return Find::symbols(*this);
    f.sigil = 0;
    auto filters_of = [&](std::string_view typed) {
        f.filters = fuzzy_terms(typed);
        const bool none = f.filters.empty();
        std::erase_if(f.filters, [](const FuzzyTerm& t) { return !t.filter(); });
        return !none;  // (whether anything is asked: not by "!" alone)
    };
    f.filters.clear();
    if (f.mode == kFindNames) {
        split_place(f.typed, &f.query, &f.go_line, &f.go_col);
        if (!filters_of(f.query)) f.query.clear();
        if (f.query.empty() && !f.typed.empty() && f.near.empty()) Find::list_near(*this);
        while (f.heading(f.sel)) ++f.sel;  // (a heading is not chosen; one is never last)
        f.serial = f.engine->find_names(f.query);
        return;
    }
    if (f.mode == kFindAll) {  // files from the worker, symbols from the server, and here the commands and settings that have every word typed
        const size_t s0 = f.typed.find_first_not_of(' '), s1 = f.typed.find_last_not_of(' ');
        f.query = s0 == std::string::npos ? std::string() : f.typed.substr(s0, s1 + 1 - s0);
        if (!filters_of(f.query)) f.query.clear();
        f.moved_all = false;
        f.entries.clear();
        f.settings_found.clear();
        if (!f.query.empty()) {
            f.serial = f.engine->find_names(f.query);
            const std::vector<FuzzyTerm> terms = fuzzy_terms(f.query);
            auto score_of = [&](std::string_view s) {
                int score = 0;
                for (const FuzzyTerm& t : terms) {
                    const int one = fuzzy_score(t, s);
                    if (one < 0 || !fuzzy_word_starts(t, s)) return -1;  // (closer than the command search's: a few of each kind are shown)
                    score += one;
                }
                return score;
            };
            for (u32 i = 0; i < f.items.size(); ++i)
                if (const int score = score_of(f.item_search[i]); score >= 0) f.entries.push_back({f.items[i], false, Find::Entry::kPlain, score, i});
            const std::span<const char* const> keys = config_keys();
            for (u32 i = 0; i < keys.size(); ++i)
                if (const int score = score_of(keys[i]); score >= 0) f.settings_found.push_back({keys[i], false, Find::Entry::kPlain, score, i});
            auto best = [](const Find::Entry& x, const Find::Entry& y) { return x.score > y.score; };
            std::stable_sort(f.entries.begin(), f.entries.end(), best);
            std::stable_sort(f.settings_found.begin(), f.settings_found.end(), best);
        }
        if (f.query != f.typed_asked) {
            f.typed_asked = f.query;
            lsp().lsp_everywhere_ask(fuzzy_words(f.query));
        }
        Find::build_all(*this);
        return;
    }
    if (f.mode == kFindText) {
        if (!f.typed.empty()) f.last_text = f.typed;
        // Words, as a rule; a pattern with regular expressions on; and with
        // "Replace with" there, what is typed as it stands, as replacing needs.
        f.pattern = f.regex || f.replacing ? FindBox::pattern_of(f) : Vim::Pattern{};
        // (Filters are taken out of words only: a pattern, and what is to be
        // replaced, are as typed.)
        TextAsked asked{f.typed, {}};
        if (!f.regex && !f.replacing) asked = text_asked(f.typed);
        f.words = std::move(asked.text);
        f.filters = std::move(asked.filters);
        f.serial = f.engine->find_text(f.words, TextQuery{f.regex, f.replacing && !f.regex, f.exact, f.word}, finding().scope_of());
        return;
    }
    if (f.mode == kFindFile) return finding().file_query();
    if (f.mode == kFindAsk) {
        f.entries.clear();
        return;
    }
    if (f.mode == kFindCommand) {  // the commands whose name or keys have every word typed, the best first
        f.entries.clear();
        // Keys (pressed after Tab, or typed with a +): the commands with exactly those keys.
        if (f.chord_query || f.typed.find('+') != std::string::npos) {
            const std::string want = str_lower(f.typed);
            for (u32 i = 0; i < f.items.size(); ++i) {
                const std::string keys = str_lower(f.item_keys[i]);
                for (size_t at = 0; at <= keys.size();) {
                    const size_t gap = keys.find("  ", at);
                    if (keys.substr(at, gap == std::string::npos ? std::string::npos : gap - at) == want) {
                        f.entries.push_back({f.items[i], false, Find::Entry::kPlain, 0, i});
                        break;
                    }
                    if (gap == std::string::npos) break;
                    at = gap + 2;
                }
            }
            // (A script's mapping of those keys first: in its modes it is what they do.)
            std::ranges::stable_partition(f.entries, [&](const Find::Entry& e) { return (f.item_ids[e.index] & 0xC0000000u) == kMappingItem; });
            if (!f.entries.empty() || f.chord_query) return;
        }
        const std::vector<FuzzyTerm> terms = fuzzy_terms(f.typed);
        (void)filters_of(f.typed);
        // How closely a term is in a command's name: a word of it (0), the
        // start of one (1), each letter at a word's start or after the one
        // before (2), or only scattered (3). The closest come first, so
        // "git" finds Git's commands before GitHub's, and "theme" the theme
        // chooser before "Show the memory".
        auto tier_of = [](const FuzzyTerm& t, std::string_view name) {
            if (t.filter()) return 0;
            int best = 3;
            for (size_t i = 0; i < name.size();) {
                const auto word_char = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) != 0; };
                if (!word_char(name[i])) {
                    ++i;
                    continue;
                }
                size_t j = i;
                while (j < name.size() && word_char(name[j])) ++j;
                const std::string_view w = name.substr(i, j - i);
                if (w.size() >= t.text.size() && std::equal(t.text.begin(), t.text.end(), w.begin(), [&](char a, char b) {
                        return t.exact_case ? a == b : a == std::tolower(static_cast<unsigned char>(b));
                    }))
                    best = std::min(best, w.size() == t.text.size() ? 0 : 1);
                i = j;
            }
            return best < 3 ? best : fuzzy_word_starts(t, name) ? 2 : 3;
        };
        std::vector<int> tiers;  // (each entry's)
        for (u32 i = 0; i < f.items.size(); ++i) {
            int score = 0, tier = 0;
            bool all = true;
            for (const FuzzyTerm& t : terms) {
                const int one = fuzzy_score(t, f.item_search[i]);
                if (one < 0) {
                    all = false;
                    break;
                }
                score += one;
                tier = std::max(tier, tier_of(t, f.item_search[i]));
            }
            if (all) {
                // (Of equals, a name that has what was typed before one that
                // has it only in its keys: "split right" finds "Go to the
                // split on the right" before "Make the split wider (Cmd+Ctrl+Right)".)
                const bool named = std::ranges::all_of(terms, [&](const FuzzyTerm& t) { return fuzzy_score(t, f.items[i]) >= 0; });
                // (The whole name typed, "show debug" for Show Debug, first
                // of all; the start of one, before names that only have its
                // words.)
                std::string typed = f.typed, name = f.items[i];
                while (!typed.empty() && typed.back() == ' ') typed.pop_back();
                for (std::string* x : {&typed, &name})
                    for (char& ch : *x) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (name.ends_with("\xE2\x80\xA6")) name.resize(name.size() - 3);
                const int whole = typed.empty() ? 0 : name == typed ? 300000 : typed.size() >= 4 && name.starts_with(typed) ? 40000 : 0;
                f.entries.push_back({f.items[i], false, Find::Entry::kPlain, score - tier * 100000 - (named ? 0 : 50000) + whole, i});
                tiers.push_back(tier);
            }
        }
        // (Letters only scattered over a name, "close" in "Chain-load a
        // preset's toolchain through vcpkg": left out once a few names have
        // what was typed closer.)
        if (std::ranges::count_if(tiers, [](int t) { return t < 3; }) >= 3) {
            size_t k = 0;
            std::erase_if(f.entries, [&](const Find::Entry&) { return tiers[k++] >= 3; });
        }
        // The likeliest first (appactionrank.cpp): with nothing typed, all in
        // that order; else those that match as well as each other.
        auto points = [&](const Find::Entry& e) { return e.index < f.item_places.size() ? f.item_places[e.index].points : 0.0; };
        std::stable_sort(f.entries.begin(), f.entries.end(), [&](const Find::Entry& a, const Find::Entry& b) {
            if (!terms.empty() && a.score != b.score) return a.score > b.score;
            if (const double pa = points(a), pb = points(b); pa != pb || terms.empty()) return pa > pb;
            return a.name.size() < b.name.size();  // (of names as close and as likely as each other: the shorter, "Git: Commit" before "Git: Comment on the issue…")
        });
        return;
    }
    if (f.script()) {
        // A script's items, those that have every word typed in them, the best first.
        f.entries.clear();
        if (f.mode == kFindInput) return;
        if (f.typed_changed && f.typed != f.typed_asked) {  // (rows that come from elsewhere: asked for again)
            f.typed_asked = f.typed;
            f.typed_changed(f.typed);
            f.entries.clear();  // (rows given at once, find_set_items's, are listed below as any are)
        }
        if (f.as_given) {  // (find_live_rows: what is typed was the question, these are its answers)
            for (u32 i = 0; i < f.items.size(); ++i) f.entries.push_back({f.items[i], false, Find::Entry::kPlain, 0, i});
            Find::tried(*this);
            return;
        }
        const std::string by = f.filter_by ? f.filter_by(f.typed) : f.typed;
        const std::vector<FuzzyTerm> terms = fuzzy_terms(by);
        (void)filters_of(by);
        for (u32 i = 0; i < f.items.size(); ++i) {
            if (!terms.empty() && i < f.item_heads.size() && f.item_heads[i]) continue;  // (headings go once something is typed)
            int score = 0;
            bool all = true;
            for (const FuzzyTerm& t : terms) {
                const int one = fuzzy_score(t, f.items[i]);
                if (one < 0) {
                    all = false;
                    break;
                }
                score += one;
            }
            if (all) f.entries.push_back({f.items[i], false, Find::Entry::kPlain, score - static_cast<int>(std::min<size_t>(f.items[i].size(), 64) / 8), i});
        }
        if (!terms.empty()) std::stable_sort(f.entries.begin(), f.entries.end(), [](const Find::Entry& a, const Find::Entry& b) { return a.score > b.score; });
        while (f.heading(f.sel) && f.sel + 1 < f.entries.size()) ++f.sel;  // (a heading is not chosen)
        Find::tried(*this);  // (what is typed has put another row first)
        return;
    }
    const std::string* root = panel_root();
    // (A copy saved on this machine of one on another: its paths are this machine's.)
    const std::string full = in_full(f.typed, f.copy_here ? home_dir() : root ? *root : default_workdir());
    const size_t slash = full.rfind('/');
    f.dir = full.substr(0, slash + 1);
    f.leaf = full.substr(slash + 1);
    // (An address that names its commit or image already: that is the folder,
    // before a slash is typed after it.)
    if (TreeAddress a; tree_address(full) && !f.leaf.empty() && (full.starts_with("fw") || full.find('@') != std::string::npos) && tree_address_read(full_path(full), &a) && a.path == "/" &&
                       (is_remote(a.of) || fs_kind(a.of) == (a.scheme == "fw" ? 1 : 2)))
        f.dir = full + "/", f.leaf.clear();
    if (f.dir != f.listed) {
        f.listed = f.dir;
        f.listing.clear();
        std::vector<RemoteEntry> list;
        // (An address as it is typed, "fw:///home/me/router.bin/etc/", made
        // whole; before it names its image, the folders here it goes through.)
        std::string look = tree_address(f.dir) ? full_path(f.dir) : f.dir;
        if (f.dir.starts_with("fw:///") && fs_kind(f.dir.substr(5)) == 2) look = f.dir.substr(5);
        if (f.dir == "ssh://") {  // the machines there are to go to: those gone to lately first, each with the folders Recent holds there
            std::vector<std::string> hosts, rest = ssh_hosts();
            std::vector<std::pair<std::string, std::string>> folders;  // (host, path there), the latest first
            for (const std::string& r : recent_remote_folders()) {
                std::string host, there;
                if (!split_remote(r, &host, &there) || hop_host(host)) continue;
                if (std::ranges::find(hosts, host) == hosts.end()) hosts.push_back(host);
                folders.emplace_back(host, there);
            }
            std::erase_if(rest, [&](const std::string& h) { return std::ranges::find(hosts, h) != hosts.end(); });
            std::sort(rest.begin(), rest.end(), [](const std::string& a, const std::string& b) {
                const int c = SDL_strcasecmp(a.c_str(), b.c_str());
                return c != 0 ? c < 0 : a < b;
            });
            for (const std::string& h : hosts) {
                f.listing.push_back({h, true, Find::Entry::kPlain, 0});
                int n = 0;
                for (const auto& [fh, there] : folders)
                    if (fh == h && n++ < 3) f.listing.push_back({h + there, true, Find::Entry::kPlain, 0});
            }
            for (std::string& h : rest) f.listing.push_back({std::move(h), true, Find::Entry::kPlain, 0});
        } else if (is_remote(look)) {  // a folder on another machine: listed on a thread, and here when it has been (see find_remote_ready)
            if (remote().listing(look, &list))
                for (RemoteEntry& e : list) f.listing.push_back({std::move(e.name), e.dir, Find::Entry::kPlain, 0});
            else f.listed.clear();
        } else if (DIR* d = ::opendir(look.c_str())) {
            while (const dirent* e = ::readdir(d)) {
                const char* name = e->d_name;
                if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
                bool dir = e->d_type == DT_DIR;
                if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
                    struct stat st;
                    if (::stat((look + name).c_str(), &st) != 0) continue;
                    dir = S_ISDIR(st.st_mode);
                }
                f.listing.push_back({name, dir, Find::Entry::kPlain, 0});
            }
            ::closedir(d);
        }
        // Folders first, then by name, capitals among the small letters (the machines in their own order).
        if (f.dir != "ssh://") std::sort(f.listing.begin(), f.listing.end(), [](const Find::Entry& a, const Find::Entry& b) {
            if (a.dir != b.dir) return a.dir;
            const int c = SDL_strcasecmp(a.name.c_str(), b.name.c_str());
            return c != 0 ? c < 0 : a.name < b.name;
        });
    }
    f.entries.clear();
    const bool folders_only = f.mode == kFindFolder;
    // (A folder is chosen by going into it and taking "this folder", which
    // is the first row there; while a name is being typed the folders it
    // matches come first.)
    // (Among the machines there is no folder to take, nor one above.)
    const bool machines = f.dir == "ssh://";
    if (folders_only && f.leaf.empty() && !machines) f.entries.push_back({".", true, Find::Entry::kHere, 0});
    if (f.leaf.empty()) {
        if (f.dir.size() > 1 && !machines) f.entries.push_back({"..", true, Find::Entry::kParent, 0});
        for (const Find::Entry& e : f.listing)
            if ((e.dir || !folders_only) && e.name[0] != '.') f.entries.push_back(e);  // (names with a dot in front show once a dot is typed)
        return;
    }
    const std::vector<FuzzyTerm> terms = plain_terms(f.leaf);  // (a name, whatever it starts with)
    std::vector<Find::Entry> some;
    bool exact = false;
    for (const Find::Entry& e : f.listing) {
        if (!e.dir && folders_only) continue;
        const int s = terms.empty() ? 0 : fuzzy_score(terms[0], e.name);
        if (s < 0) continue;
        some.push_back(e);
        some.back().score = s - static_cast<int>(std::min<size_t>(e.name.size(), 64));  // of equals, the shorter name
        exact = exact || e.name == f.leaf;
    }
    std::stable_sort(some.begin(), some.end(), [](const Find::Entry& a, const Find::Entry& b) { return a.score > b.score; });
    // A machine ~/.ssh/config does not name (user@host, an address): it as typed, first.
    if (f.dir == "ssh://" && !exact && f.leaf.find_first_of(" \t/") == std::string::npos && f.leaf.front() != '-')
        some.insert(some.begin(), {f.leaf, true, Find::Entry::kPlain, 0});
    // A name that is not there yet: one to save under, or a new file to open.
    // (Not where a file there is asked for, a program to debug, a profile to
    // open: a name not there is no answer.)
    const bool existing = f.mode == kFindOpen && f.chose && !f.any_name;
    if (!exact && !folders_only && !existing && (f.mode == kFindSave || some.empty())) f.entries.push_back({f.leaf, false, Find::Entry::kNew, 0});
    // (A folder asked for that may be made, such as where to extract to: the name typed, first.)
    if (!exact && folders_only && f.chose && f.dir != "ssh://") f.entries.push_back({f.leaf, false, Find::Entry::kNew, 0});
    for (Find::Entry& e : some) f.entries.push_back(std::move(e));
    // (To save under a name already there is to choose it: it comes first.)
    if (f.mode == kFindSave && exact)
        std::stable_partition(f.entries.begin(), f.entries.end(), [&](const Find::Entry& e) { return e.name == f.leaf; });
}

// The worker has something new (or the preview's reader has).
void App::find_sync() {
    Find& f = *find_;
    if (find_open_ && f.preview)
        if (std::shared_ptr<const FindPreviewGot> g = f.preview->take(); g != f.pv) {
            f.pv = std::move(g);
            f.touch();
            dirty_ = true;
        }
    if (!find_open_ || !f.engine || (f.mode != kFindNames && f.mode != kFindText && f.mode != kFindAll)) return;
    std::shared_ptr<const FindResults> r = f.engine->results();
    if (!r || r->text != (f.mode == kFindText)) return;
    // (An answer to an earlier search is shown until the one asked for
    // comes, but only of the same folder.)
    if (r->index && r->index->root != f.root) return;
    // (The answer already shown, again: the preview's reader woke this, and
    // the rows are as they were. Made again, Search everywhere's would
    // choose their first row, and the list turned by the wheel would turn back.)
    if (r == f.shown) return;
    f.shown = std::move(r);
    if (f.sigil) return;
    if (f.mode == kFindAll) return Find::build_all(*this);
    const size_t n = f.count();
    if (f.sel >= n) f.sel = n ? static_cast<u32>(n - 1) : 0;
    f.touch();
    dirty_ = true;
}

// Are the rows on show the answer to what is typed now? A key that acts
// on a row (Enter, an arrow) may come before the worker has answered the
// last letter; it waits a moment for the answer rather than act on the rows
// of an earlier search, or on none. (Not with the connection to the
// folder's machine lost: then the rows on show are what it acts on.)
bool App::find_current(int wait_ms) {
    Find& f = *find_;
    if ((f.mode != kFindNames && f.mode != kFindText) || f.sigil || f.nearby() || f.line_only()) return true;  // (the rows are not the worker's)
    if (!f.engine) return false;
    auto current = [&] { return f.shown && f.shown->serial == f.serial && f.shown->index && f.shown->index->root == f.root; };
    if (!current() && host_down(f.root).empty()) {  // (not for a machine there is no connection to: its worker may wait on it for long)
        f.engine->wait_idle_for(wait_ms);
        find_sync();
    }
    return current();
}

// The file a save was waiting for a name for gets it, and is saved.
void App::save_named(const std::string& path, u64 doc, bool fresh) {
    const bool quitting = quit_after_save_, closing = close_after_save_;
    quit_after_save_ = close_after_save_ = false;
    size_t at = 0;
    Pane* where = nullptr;
    if (!find_doc(doc, &where, &at)) return;  // (the tab may have gone meanwhile)
    focus_pane(where);
    tab_show(at);
    if (path.find("lua://") != std::string::npos) return notify("What is saved under a name of its own is a file: lua://... is a script's to provide", 1);
    if (fresh && !is_remote(path) && fs_kind(path)) return notify("Not saved: " + path + " is there already", 1);
    lsp().stop_lsp();  // it knows the file by its name
    const std::string was = pane_->doc->ed.path;
    // (A document a script provides is that file from here on.)
    const std::string given = std::exchange(pane_->doc->given, {}), title = pane_->doc->title;
    if (!given.empty()) pane_->doc->title.clear();
    pane_->doc->ed.path = path;
    if (path != was) editorconfig().renamed(*pane_->doc);
    pane_->doc->renamed_from = was;  // (to another machine: the saver puts it back if the write fails)
    const bool moved = std::exchange(pane_->doc->disk_moved, pane_->doc->disk_moved && path == was);  // (another file: what became of the old one is not asked about)
    pane_->doc->save_fresh = fresh;  // (on another machine: looked for there, before it is written)
    // (Another file's place taken: that one kept, to be undone. On another machine the saver looks after it.)
    const bool saved = path == was || fresh || is_remote(path) ? save() : write_over(FileWrite(path, "the file saved as " + std::string(path_base(path))), [this] { return save(); });
    Doc* const d = find_doc(doc, &where, &at);
    if (!d) return;
    d->save_fresh = false;
    d->renamed_from.reset();
    if (!saved && d->ed.path == path) {  // (not written: the tab keeps the name it had, and its file)
        d->ed.path = was;
        if (path != was) editorconfig().renamed(*d);
        if (!given.empty()) d->given = given, d->title = title;
        d->disk_moved = moved;
        lsp_pending_ = true;
        return;
    }
    if (!given.empty()) script_docs().closed(doc);
    if (!d->ed.modified() || remote().saving(doc)) {  // (to another machine: closing and quitting wait for it)
        if (closing) tab_close(at);
        if (quitting) request_quit();  // on to the next unsaved file, or out
    }
}

// Enter: open what is chosen, go into the folder chosen, save under the
// name typed.
void App::find_accept() {
    Find& f = *find_;
    if (f.sigil) return;  // (the symbols are on their way)
    if (!f.marks.empty() && f.mode != kFindPick && !f.asking) return Find::open_marked(*this);
    if (f.mode == kFindAll) {
        // (Enter just after typing: the files for what was typed, waited for
        // a moment; not for a machine there is no connection to, which may
        // be waited for by the worker for a long while.)
        if (!f.query.empty() && f.engine && !(f.shown && f.shown->serial == f.serial) && host_down(f.root).empty()) {
            f.engine->wait_idle_for(400);
            find_sync();
        }
        if (f.sel >= f.near.size() || f.heading(f.sel)) return;
        const Find::Near e = f.near[f.sel];
        const bool beside = std::exchange(f.beside, false);
        const u32 command = e.kind == Find::Near::kCommand ? f.item_ids[e.index] : 0;
        find_close(true);
        switch (e.kind) {
            case Find::Near::kFile:
                lsp().remember_place();  // (Ctrl-O comes back from it)
                if (beside) Find::open_beside(*this, e.full);
                else open_path(e.full.c_str());
                break;
            case Find::Near::kSymbol: lsp().lsp_go_symbol(e.index); break;
            case Find::Near::kCommand: palette_run(command, RunBy::kSearch); break;
            case Find::Near::kSetting: open_setting(e.name); break;
            default: break;
        }
        dirty_ = true;
        return;
    }
    if (f.mode == kFindCommand) {
        if (f.sel >= f.entries.size()) return;
        const u32 id = f.item_ids[f.entries[f.sel].index];
        find_close(true);
        palette_run(id, RunBy::kSearch);
        return;
    }
    if (f.mode == kFindAsk) {  // the answer, to ssh (or to the program asking)
        const u64 id = std::exchange(f.ask_id, 0);
        // (A password or passphrase kept by the system, to be answered from
        // there next time: remote.remember_passwords; a key's passphrase a
        // program asked for, with Tab.)
        // (Never a one-time code's: remote_prompt_keepable.)
        const bool keep = f.ask_program ? f.ask_keep && f.ask_keeping : cfg_.remember_passwords && f.secret;
        if (keep && !f.typed.empty()) {
            std::string key;
            for (const RemoteAsk& a : Remote::asks())  // (by the prompt as asked: the box's may have its program before it)
                if (a.id == id && (a.program || remote_prompt_keepable(a.prompt))) key = RemoteFeature::ask_key(a.program, a.host, a.prompt);
            std::string why;
            const bool kept = !key.empty() && secret_set_soon(key, f.typed, &why);
            if (!key.empty() && !kept) notify("Not kept in the keychain: " + why, 1);
            // (One the keychain has not answered yet may be kept all the same.)
            if (f.ask_program && (kept || (!key.empty() && secret_changing(key)))) remote().ask_kept(key, true);
        }
        Remote::answer(id, &f.typed);
        find_close(true);
        return;
    }
    if (f.mode == kFindInput && f.chose) {
        const AskTake chose = f.chose;
        std::string typed = f.typed;
        find_give({kFindInput, {}, typed}, chose, typed);  // (one that is a secret: not kept)
        wipe(typed);
        return;
    }
    if (f.script()) {
        if (f.mode == kFindPick && f.sel >= f.entries.size()) {
            if (!f.chose_typed || f.typed.empty()) return;
            const AskTake chose = f.chose_typed;
            const std::string typed = f.typed;
            return find_give({kFindPick, {}, typed, true}, chose, typed);
        }
        if (f.heading(f.sel)) return;
        const int index = f.mode == kFindPick ? static_cast<int>(f.entries[f.sel].index) : -1;
        const std::string typed = f.typed;
        if (f.chose_marked && !f.marks.empty()) {  // (the rows marked, not the one chosen; in the list's order)
            auto chose = f.chose_marked;
            std::vector<int> marked;
            for (const Find::Mark& m : f.marks) marked.push_back(m.item);
            std::ranges::sort(marked);
            CommandAnswer a{kFindPick, {}, {}, false, f.typed_changed != nullptr, {}};
            for (const int at : marked) a.rows.push_back(static_cast<size_t>(at) < f.items.size() ? f.items[static_cast<size_t>(at)] : std::string());
            command_answered(std::move(a));
            find_close(true);
            chose(std::move(marked));
            return;
        }
        if (f.chose_item) {  // blit's own list
            auto chose = f.chose_item;  // (a copy: the list is kept for Reopen the last finder as it shuts)
            command_answered({kFindPick, {}, static_cast<size_t>(index) < f.items.size() ? f.items[static_cast<size_t>(index)] : std::string(), false, f.typed_changed != nullptr});
            find_close(true);
            chose(index);
            return;
        }
        find_close(true);
        script_chose(true, index, typed);
        return;
    }
    if (f.mode == kFindFile) {  // (Enter: the next match, or with "Replace with" there, this one replaced)
        f.used = true;
        if (f.replacing) finding().file_replace(false);
        else finding().file_go(f.cur_ok ? f.cur.start : finding().from_of(), true, !f.cur_ok);
        finding().file_count();
        return;
    }
    if (f.mode == kFindText && f.asking) return finding().files_replace();
    if (f.mode == kFindNames || f.mode == kFindText) {
        const bool beside = std::exchange(f.beside, false);
        Pane* into = nullptr;  // (the split it was opened for, if it still is)
        for (const std::unique_ptr<Pane>& p : panes_)
            if (f.into_pane && p->id == f.into_pane) into = p.get();
        if (f.line_only()) {  // ":120": a line of the file in front
            if (!f.go_line) return;  // (no number yet)
            const u64 line = f.go_line - 1, col = f.go_col ? f.go_col - 1 : 0;
            find_close(true);
            lsp().remember_place();  // (Ctrl-O comes back from it)
            Find::go(*this, line, col);
            return;
        }
        std::string path;
        u64 line = ~0ull, col = 0;  // (from 0; ~0: wherever the file is shown)
        if (f.nearby()) {
            if (f.sel >= f.near.size() || f.heading(f.sel)) return;
            path = f.near[f.sel].full;
        } else {
            if (!find_current(400) || f.sel >= f.shown->hits.size()) return;
            const FindHit& hit = f.shown->hits[f.sel];
            path = index_path(*f.shown->index, f.shown->index->path(hit.file));
            if (f.mode == kFindText) {  // the line found, and F4 goes on from it
                line = hit.line;
                col = hit.col;
                f.last = f.shown;
                f.last_at = f.sel;
                f.last_text = f.typed;
                qf_from_search();
                if (f.last.get() == qf_.from) qf_.at = f.sel;  // (]q goes on from it)
            } else if (f.go_line) {
                line = f.go_line - 1;
                col = f.go_col ? f.go_col - 1 : 0;
            }
        }
        find_close(true);
        lsp().remember_place();  // (Ctrl-O comes back from it)
        if (!(beside ? Find::open_beside(*this, path) : into ? Find::open_in(*this, into, path, true) : open_path(path.c_str()))) return;
        if (line != ~0ull) Find::go(*this, line, col);
        dirty_ = true;
        return;
    }
    if (f.sel >= f.entries.size()) return;
    const Find::Entry e = f.entries[f.sel];
    const std::string here = f.dir.size() > 1 ? f.dir.substr(0, f.dir.size() - 1) : f.dir;
    if (e.kind == Find::Entry::kParent) {
        const std::string up = parent_of(here);
        f.typed = tilde_path(up) + (up == "/" ? "" : "/");
        return find_query();
    }
    if (e.kind == Find::Entry::kHere) {
        if (const AskTake chose = f.chose) return find_give({f.mode, {}, here}, chose, here);
        find_close(true);
        project_open(here);  // (its session, if it has one)
        return;
    }
    if (e.kind == Find::Entry::kNew && f.mode == kFindFolder && f.chose) {  // (a folder to be made: it, as typed)
        const AskTake chose = f.chose;
        const std::string path = f.dir + e.name;
        return find_give({f.mode, {}, path}, chose, path);
    }
    const bool whole = f.mode == kFindOpen && ((f.chose && (e.name.ends_with(".trace") || uftrace_folder_of(f.dir + e.name) == f.dir + e.name)) || is_uftrace_folder(f.dir + e.name));
    if (e.dir && !whole) {  // into it (a machine: its home folder; a recording that is a folder, Instruments' .trace or uftrace's, is chosen whole)
        f.typed = f.dir == "ssh://" ? f.dir + e.name + "/~/" : tilde_path(f.dir + e.name) + "/";
        return find_query();
    }
    const std::string path = f.dir + e.name;
    if (f.mode == kFindOpen && f.chose) {
        const AskTake chose = f.chose;
        return find_give({f.mode, {}, path}, chose, path);
    }
    if (f.mode == kFindOpen) {
        find_close(true);
        lsp().remember_place();
        open_path(path.c_str());
        return;
    }
    if (f.mode == kFindSave) {
        const u64 doc = f.save_doc;
        // (One here is looked for again: it may be newer than the list. There, the saver looks.)
        const bool replace = e.kind != Find::Entry::kNew || (!is_remote(path) && fs_kind(path) != 0);
        const std::string from = f.copy_from;
        auto to = std::make_shared<FileWrite>(path, from.empty() ? "the file saved as " + e.name : "the copy saved");
        to->tab = from.empty() ? doc : 0;
        if (replace && is_remote(path)) {  // (looked at as it is written: the machine is not waited for here)
            if (!confirm(file_taken_question({e.name}, FileOrigin::kUnknown), "Write over it")) return;
        } else if (std::string why; replace && !write_ask(*to, &why)) {
            return why.empty() ? void() : notify("Not saved: " + why, 1);
        }
        find_close(true);
        if (!from.empty()) return remote().copy_file(from, std::move(to), replace);
        save_named(path, doc, !replace);  // (one made there since the folder was listed is not written over)
    }
}

// Tab: a path is completed with the row chosen; names and text change
// places (what is typed stays).
void App::find_tab() {
    Find& f = *find_;
    if (f.mode == kFindAsk) {  // a key's passphrase: kept in the keychain once sent, or not
        if (!f.ask_keep) return;
        f.ask_keeping = !f.ask_keeping;
        f.touch();
        dirty_ = true;
        return;
    }
    // Search in files and Find, with "Replace with": from one field to the other.
    if (f.mode == kFindText || f.mode == kFindFile) {
        // (Round the fields there are: what is typed, Replace with, In files.)
        const bool with = f.replacing, globs = f.globs_shown();
        if (!with && !globs) return f.mode == kFindText ? find_mark(true) : void();
        if (f.in_with) f.in_with = false, f.in_globs = globs;
        else if (f.in_globs) f.in_globs = false;
        else if (with) f.in_with = true;
        else f.in_globs = true;
        f.asking = false;
        f.touch();
        dirty_ = true;
        return;
    }
    if (f.mode == kFindAll) {  // the first row of the next kind, round from the last
        const size_t n = f.near.size();
        size_t i = f.sel + 1;
        while (i < n && !f.heading(i)) ++i;
        if (i >= n) i = 0;
        while (i < n && f.heading(i)) ++i;
        if (i >= n) return;
        f.sel = static_cast<u32>(i);
        f.moved_all = true;
        f.touch();
        dirty_ = true;
        return;
    }
    if (f.mode == kFindNames || (f.mode == kFindPick && f.chose_marked)) return find_mark(true);  // (this row marked, or not, and the next chosen)
    if (f.mode == kFindInput && f.on_tab) {  // (a line of blit's own that Tab completes)
        const auto fn = f.on_tab;
        fn(f.typed);
        return;
    }
    if (!f.path() || f.sel >= f.entries.size()) return;
    const Find::Entry& e = f.entries[f.sel];
    if (e.kind != Find::Entry::kPlain) return;
    f.typed = f.dir == "ssh://" ? f.dir + e.name + "/~/" : tilde_path(f.dir + e.name) + (e.dir ? "/" : "");
    find_query();
}

void App::find_move(i64 by) {
    Find& f = *find_;
    if (f.mode == kFindInput) {  // a line of blit's own: what it was answered before (appcmduse.cpp)
        if (std::string was; f.chose && !f.secret && command_answer_step(by < 0 ? 1 : -1, f.typed, &was)) {
            f.typed = std::move(was);
            f.all = false;
            find_query();
            dirty_ = true;
        }
        return;
    }
    // (A key pressed just after typing moves in what was typed's results:
    // they are waited for a moment if they are not in yet. Once they are,
    // nothing is waited for, however fast the key repeats.)
    find_current(100);
    const i64 n = static_cast<i64>(f.count());
    if (n == 0) return;
    // Up from the first is the last, and down from the last the first; a page stops at the ends.
    i64 to = static_cast<i64>(f.sel) + by;
    if (by == 1 || by == -1) {
        to = ((to % n) + n) % n;
        for (i64 k = 0; k < n && f.heading(static_cast<size_t>(to)); ++k) to = ((to + by) % n + n) % n;  // (over a heading)
    } else {
        to = std::clamp<i64>(to, 0, n - 1);
        // (On a heading: the nearest row past it, or else before it.)
        const i64 step = by < 0 ? -1 : 1;
        for (i64 a = to, b = to; f.heading(static_cast<size_t>(to));) {
            a += step, b -= step;
            if (a >= 0 && a < n && !f.heading(static_cast<size_t>(a))) to = a;
            else if (b >= 0 && b < n && !f.heading(static_cast<size_t>(b))) to = b;
            else if ((a < 0 || a >= n) && (b < 0 || b >= n)) return;
        }
    }
    f.sel = static_cast<u32>(to);
    f.moved_all = true;
    f.touch();
    dirty_ = true;
    Find::tried(*this);
}

// A key press. While the box is open they are all its own; closed, three
// of them open it.
bool App::find_key(const SDL_KeyboardEvent& k) {
    Find& f = *find_;
    const bool cmd = k.mod & kPrimaryMod, shift = k.mod & SDL_KMOD_SHIFT, ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT;
    int want = -1;
    // (Keys being looked up are looked up, the box's own included: Cmd+O
    // says it is Open, and does not open it.)
    const bool looking_up = find_open_ && f.mode == kFindCommand && f.capture && !(alt && !cmd && !ctrl && k.key == SDLK_K);
    if (looking_up) {
    } else if (cmd && !alt && k.key == SDLK_P && !shift) want = kFindNames;
    else if (cmd && !alt && k.key == SDLK_F && shift) want = kFindText;
    else if (k.key == SDLK_O && !shift && ((cmd && !alt) || (kCtrlShared && alt && !ctrl))) want = kFindOpen;  // (Alt+O too where Vim may have Ctrl+O)
    if (want >= 0) {
        if (want == kFindOpen && !find_open_ && desktop().native_dialog(kFindOpen)) return true;  // (files.native_dialogs: the system's own dialog: appdesktop.cpp)
        if (find_open_ && f.mode == want) find_close(false);  // the same key again shuts it
        else if (const bool on = find_open_ && want != kFindOpen && (f.mode == kFindNames || f.mode == kFindText); on) find_open(want, f.typed), f.opened_with.clear();  // (typed by a person, in the other box)
        else find_open(want);
        return true;
    }
    if (!find_open_) return false;
    if (cmd && k.key == SDLK_BACKSLASH && !looking_up) {  // another split: this box shuts, and the split is made as ever
        find_close(false);
        return false;
    }
    // (While the box is open the commands' keys are not looked at: those that are about finding are its own.)
    if (cmd && k.key == SDLK_F && !shift && !looking_up) {  // Cmd+F, and Cmd+Option+F with "Replace with"
        if (f.mode == kFindFile && !alt) find_close(false);
        else find_in_file(alt);
        return true;
    }
    if (cmd && shift && !alt && k.key == SDLK_H && !looking_up) {
        finding().replace_in_files();
        return true;
    }
    f.drop_text = f.drop_option = false;
    if (alt && !cmd && !ctrl && f.mode == kFindPick && f.on_alt && f.on_alt(k.key)) {  // (a list of blit's own: its own keys)
        f.drop_option = true;
        return true;
    }
    if (alt && !cmd && !ctrl && (k.key == SDLK_R || k.key == SDLK_C || k.key == SDLK_W || (k.key == SDLK_P && f.replacing)) && (f.mode == kFindText || f.mode == kFindFile)) {
        finding().toggle(k.key == SDLK_R ? kToggleRegex : k.key == SDLK_C ? kToggleCase : k.key == SDLK_W ? kToggleWord : kToggleKeepCase);
        f.drop_option = true;  // (Option+R types "®", Option+C "ç", Option+W "∑", Option+P "π")
        return true;
    }
    if (alt && !cmd && !ctrl && k.key == SDLK_L && f.mode == kFindFile) {  // only in the selection
        finding().toggle(kToggleSel);
        f.drop_option = true;  // (Option+L types "¬")
        return true;
    }
    // What was looked for before, brought back into the field with the keyboard: Option+Up, and Option+Down to what was being typed.
    if (const char* field = Find::kept_field(f); field && alt && !cmd && !ctrl && !shift && (k.key == SDLK_UP || k.key == SDLK_DOWN)) {
        std::string& in = f.in_with ? f.with : f.in_globs ? f.globs : f.typed;
        if (std::string was; find_kept_step(field, k.key == SDLK_UP ? 1 : -1, in, &was)) {
            in = std::move(was);
            (f.in_with ? f.with_all : f.in_globs ? f.globs_all : f.all) = false;
            f.asking = false;
            if (!f.in_with) find_query();
            f.touch();
            dirty_ = true;
        }
        return true;
    }
    // One brought back that is wrong, or no longer wanted: forgotten.
    if (k.key == SDLK_DELETE && shift && !alt && !cmd && !ctrl && (Find::kept_field(f) || (f.mode == kFindInput && f.chose && !f.secret))) {
        const char* field = Find::kept_field(f);
        std::string& in = f.in_with ? f.with : f.in_globs ? f.globs : f.typed;
        if (answer_shown(field, in)) {
            answer_forget(field, &in);
            (f.in_with ? f.with_all : f.in_globs ? f.globs_all : f.all) = false;
            f.asking = false;
            if (!f.in_with) find_query();
            f.touch();
            dirty_ = true;
        }
        return true;
    }
    if (alt && !cmd && !ctrl && (k.key == SDLK_G || k.key == SDLK_S || k.key == SDLK_V) && f.mode == kFindText) {  // which files: the globs, the scope, vendored code
        if (k.key == SDLK_G) finding().globs();
        else if (k.key == SDLK_S) finding().scope_next();
        else finding().toggle(kToggleVendor);
        f.drop_option = true;
        return true;
    }
    if (alt && !cmd && !ctrl && k.key == SDLK_M) {  // the row marked, as Tab does where it is free to
        find_mark(true);
        f.drop_option = true;  // (Option+M types "µ")
        return true;
    }
    if (f.mode == kFindCommand && alt && !cmd && !ctrl && k.key == SDLK_K) {  // Option+K: the next keys pressed are looked up (again: back to typing)
        f.capture = !f.capture;
        f.drop_option = true;  // (Option+K types "˚")
        f.touch();
        dirty_ = true;
        return true;
    }
    if (f.mode == kFindFile && ((cmd && k.key == SDLK_G) || k.key == SDLK_F3 || k.key == SDLK_UP || k.key == SDLK_DOWN)) {  // the next match, or the one before
        f.used = true;
        const bool back = k.key == SDLK_UP || ((k.key == SDLK_G || k.key == SDLK_F3) && shift);
        finding().file_go(f.cur_ok ? f.cur.start : finding().from_of(), !back, false);
        finding().file_count();
        return true;
    }
    if (f.mode == kFindCommand && f.capture) {  // keys to look up: what they are is what is searched for
        const SDL_Keycode key = k.key;
        if (key == SDLK_LSHIFT || key == SDLK_RSHIFT || key == SDLK_LCTRL || key == SDLK_RCTRL || key == SDLK_LALT || key == SDLK_RALT || key == SDLK_LGUI ||
            key == SDLK_RGUI)
            return true;
        f.capture = false;
        f.typed = chord_text(k.key, k.mod);
        f.chord_query = true;
        f.drop_text = true;
        find_query();
        // (Ctrl+W in Normal mode is Vim's: said, with the key that does
        // Close the tab there, the first the command search shows.)
        f.chord_note.clear();
        const bool mapped = !f.entries.empty() && (f.item_ids[f.entries.front().index] & 0xC0000000u) == kMappingItem;  // (a script's mapping has them first)
        if (const std::string who = mapped ? std::string() : modal().key_taken_by(k); !who.empty()) {
            f.chord_note = f.typed + " is " + who + " here";
            if (!f.entries.empty()) {
                const Find::Entry& e = f.entries.front();
                const std::string& keys = f.item_keys[e.index];
                const std::string first = keys.substr(0, keys.find("  "));
                f.chord_note += ": " + f.items[e.index] + (first != f.typed ? " is " + first : std::string(" has no other key (Enter runs it)"));
            }
        }
        return true;
    }
    if (f.mode == kFindCommand && f.chord_query && k.key == SDLK_BACKSPACE) {  // (keys looked up go whole)
        f.chord_query = false;
        f.typed.clear();
        find_query();
        return true;
    }
    if (f.asking && k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) {  // the question has its answer: anything but Enter is "no"
        f.asking = false;
        f.touch();
        dirty_ = true;
        if (k.key == SDLK_ESCAPE) return true;
    }
    // The field with the keyboard: what is typed, "Replace with", or In files.
    std::string& field = f.in_with ? f.with : f.in_globs ? f.globs : f.typed;
    bool& lit = f.in_with ? f.with_all : f.in_globs ? f.globs_all : f.all;
    auto fresh = [&] {  // (what is selected, and keys looked up, go whole)
        const bool keys = std::exchange(f.chord_query, false);
        if (std::exchange(lit, false) || keys) field.clear();
    };
    auto edited = [&] {
        if (f.in_with) {  // (nothing to look for again: the previews are drawn afresh)
            f.touch();
            dirty_ = true;
        } else {
            find_query();
        }
    };
    const i64 page = std::max<i64>(1, static_cast<i64>(f.list_rows) - 1);
    switch (k.key) {
        case SDLK_ESCAPE: find_close(false); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (f.mode == kFindFile) {
                f.used = true;
                if (cmd && f.replacing) finding().file_replace(true);
                else if (shift) finding().file_go(f.cur_ok ? f.cur.start : finding().from_of(), false, false), finding().file_count();
                else find_accept();
                break;
            }
            if (f.mode == kFindText && f.replacing && ((k.mod & SDL_KMOD_ALT) || (cmd && f.show_first))) {  // (each change shown first)
                finding().files_preview();
                break;
            }
            if (f.mode == kFindText && f.replacing && cmd && !f.asking) {
                finding().files_ask();
                break;
            }
            f.beside = cmd && (f.mode == kFindNames || f.mode == kFindText || f.mode == kFindAll);  // (Cmd+Enter: in the split to the right)
            find_accept();
            break;
        case SDLK_TAB: find_tab(); break;
        case SDLK_UP: find_move(-1); break;
        case SDLK_DOWN: find_move(1); break;
        case SDLK_PAGEUP: find_move(-page); break;
        case SDLK_PAGEDOWN: find_move(page); break;
        case SDLK_LEFT:
        case SDLK_RIGHT:
            if (f.on_side && f.mode == kFindPick && f.typed.empty() && f.sel < f.entries.size() && f.on_side(static_cast<int>(f.entries[f.sel].index), k.key == SDLK_RIGHT))
                break;
            [[fallthrough]];
        case SDLK_HOME:
        case SDLK_END:
            if (lit) {  // what is typed stays, no longer selected, to be typed onto
                lit = false;
                f.touch();
                dirty_ = true;
            }
            break;
        case SDLK_BACKSPACE:
            if (f.back_to >= 0 && f.typed.empty()) {  // (symbols that "@" or "#" listed: that taken back too)
                find_open(f.back_to);
                break;
            }
            if (field.empty()) break;
            if (lit) {  // selected: it all goes
                field.clear();
                lit = false;
            } else if (cmd || alt) {
                // A word back; in a path, a folder back. (Cmd with it on a
                // Mac takes the whole line; elsewhere Ctrl is the word key.)
                const bool path = f.path();
                const char stop = path ? '/' : ' ';
                while (!field.empty() && field.back() == stop) field.pop_back();
                while (!field.empty() && field.back() != stop) field.pop_back();
                if (cmd && !kCtrlShared && !path) field.clear();
            } else {
                pop_char(&field);
            }
            edited();
            break;
        default:
            if (cmd && k.key == SDLK_A) {  // all that is typed selected (typing replaces it)
                if (!field.empty() && !lit) {
                    lit = true;
                    f.touch();
                    dirty_ = true;
                }
            } else if (ctrl && (k.key == SDLK_P || k.key == SDLK_K)) find_move(-1);
            else if (ctrl && (k.key == SDLK_N || k.key == SDLK_J)) find_move(1);
            else if (ctrl && k.key == SDLK_U) fresh(), field.clear(), edited();
            else if (ctrl && k.key == SDLK_W) {
                fresh();
                while (!field.empty() && (field.back() == ' ' || field.back() == '/')) field.pop_back();
                while (!field.empty() && field.back() != ' ' && field.back() != '/') field.pop_back();
                edited();
            } else if (cmd && k.key == SDLK_V) {
                // What the clipboard holds, as far as its first line goes (in place of what is typed, if that is selected).
                {
                    const std::string clip = clip_get();
                    std::string_view text = clip;
                    text = text.substr(0, text.find('\n'));
                    fresh();
                    // (What replaces goes in whole: it is written into files. What is looked for has a limit.)
                    constexpr size_t kPasteMost = 400;
                    size_t cut = f.in_with ? text.size() : std::min(text.size(), kPasteMost);
                    while (cut < text.size() && cut > 0 && is_cont(static_cast<u8>(text[cut]))) --cut;
                    field += text.substr(0, cut);
                    edited();
                    if (cut < text.size()) notify("Only the first " + std::to_string(cut) + " bytes of what is on the clipboard were pasted", 1);
                }
            }
            break;
    }
    return true;
}

// Typed text goes into the box while it is open (into the field with the keyboard).
bool App::find_typed(const char* text) {
    Find& f = *find_;
    if (!find_open_) return false;
    if (f.drop_text) {
        f.drop_text = false;
        return true;
    }
    if (std::exchange(f.drop_option, false) && static_cast<u8>(text[0]) >= 0x80) return true;
    if (f.asking) {  // (typing is no answer to the question)
        f.asking = false;
        f.touch();
    }
    if (f.in_with) {
        if (std::exchange(f.with_all, false)) f.with.clear();
        f.with += text;
        f.touch();
        dirty_ = true;
        return true;
    }
    if (f.in_globs) {  // (the files to look in: searched again)
        if (std::exchange(f.globs_all, false)) f.globs.clear();
        f.globs += text;
        find_query();
        return true;
    }
    // (Typing after keys looked up starts a search of its own; typed over
    // what is selected, replaces it.)
    if (f.chord_query || f.all) {
        f.chord_query = f.all = false;
        f.typed.clear();
    }
    // (Search everywhere, empty: ">" goes to the commands alone, ":" to a line, as in other editors.)
    if (const std::string_view t = text; f.mode == kFindAll && f.typed.empty() && (t == ">" || t == ":")) {
        if (t == ">") palette_open();
        else find_open(kFindNames, ":");
        return true;
    }
    f.typed += text;
    find_query();
    return true;
}

// The row of results a point (in pixels) is on, or -1.
int App::find_row_at(int px, int py) const {
    const Find& f = *find_;
    if (!find_open_ || px < f.rect.x || px >= f.rect.x + f.rect.w || py < f.rect.y || py >= f.rect.y + f.rect.h) return -1;
    const int ch = font_->cell_h(), pad_y = look().pad_y;
    const int row = (py - f.rect.y - pad_y) / ch - static_cast<int>(f.fields());  // (under the fields)
    if (py < f.rect.y + pad_y || row < 0 || row >= static_cast<int>(f.list_rows)) return -1;
    if (f.list_cols && (px - f.rect.x - look().edge) / font_->cell_w() >= static_cast<int>(f.list_cols)) return -1;  // (over the preview)
    const size_t at = f.top + static_cast<size_t>(row);
    return at < f.count() ? static_cast<int>(at) : -1;
}

bool App::find_mouse_down(const SDL_MouseButtonEvent& b) {
    Find& f = *find_;
    if (!find_open_) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    const bool inside = px >= f.rect.x && px < f.rect.x + f.rect.w && py >= f.rect.y && py < f.rect.y + f.rect.h;
    if (!inside) {  // a click beside it shuts it
        find_close(false);
        return true;
    }
    // The toggles in the field: ".*" (regular expressions), "Aa" (case)
    // and "W" (whole words), "Sel" (only in the selection); in Replace with's, "Ab" (each match's case kept).
    if (f.toggle_col && b.button == SDL_BUTTON_LEFT && py >= f.rect.y + look().pad_y && py < f.rect.y + look().pad_y + font_->cell_h()) {
        const int col = (px - f.rect.x - look().edge) / font_->cell_w();
        if (col >= static_cast<int>(f.toggle_col) && col < static_cast<int>(f.toggle_col) + (f.toggle_sel ? 11 : 7)) {
            finding().toggle(col < static_cast<int>(f.toggle_col) + 3 ? kToggleRegex : col < static_cast<int>(f.toggle_col) + 6 ? kToggleCase : col < static_cast<int>(f.toggle_col) + 8 ? kToggleWord : kToggleSel);
            return true;
        }
    }
    if (f.keep_case_col && b.button == SDL_BUTTON_LEFT && py >= f.rect.y + look().pad_y + font_->cell_h() && py < f.rect.y + look().pad_y + 2 * font_->cell_h()) {
        const int col = (px - f.rect.x - look().edge) / font_->cell_w();
        if (col >= static_cast<int>(f.keep_case_col) && col < static_cast<int>(f.keep_case_col) + 2) {
            finding().toggle(kToggleKeepCase);
            return true;
        }
    }
    const int row = find_row_at(px, py);
    if (row >= 0 && b.button == SDL_BUTTON_LEFT && !f.heading(static_cast<size_t>(row))) {
        f.sel = static_cast<u32>(row);
        f.moved_all = true;
        if (SDL_GetModState() & kPrimaryMod) find_mark(false);  // (Cmd and a click: marked, and the box stays)
        else if (Find::Mark m; !f.marks.empty() && !Find::is_marked(*this, f.sel) && Find::mark_of(*this, f.sel, &m)) find_mark(false), find_accept();  // (a click takes the row it is on too)
        else find_accept();
    }
    return true;
}

bool App::find_mouse_motion(const SDL_MouseMotionEvent& m) {
    Find& f = *find_;
    if (!find_open_) return false;
    const int row = find_row_at(static_cast<int>(m.x * density_), static_cast<int>(m.y * density_));
    if (row != f.hover) {
        f.hover = row;
        f.touch();
        dirty_ = true;
    }
    return true;
}

bool App::find_wheel(const SDL_MouseWheelEvent& w) {
    Find& f = *find_;
    if (!find_open_) return false;
    const i64 n = static_cast<i64>(f.count()), rows = static_cast<i64>(f.list_rows);
    const i64 by = w.y > 0 ? -std::max<i64>(1, std::llround(w.y * 3)) : w.y < 0 ? std::max<i64>(1, std::llround(-w.y * 3)) : 0;
    const i64 top = std::clamp<i64>(static_cast<i64>(f.top) + by, 0, std::max<i64>(0, n - rows));
    if (top != static_cast<i64>(f.top)) {
        f.top = static_cast<u32>(top);
        // (The chosen row stays among the ones on show, and is not a heading;
        // in Search everywhere, it stays chosen as more rows come, as a key's
        // move keeps it, so that the list stays where it was turned.)
        f.sel = static_cast<u32>(std::clamp<i64>(f.sel, top, top + std::max<i64>(rows, 1) - 1));
        while (f.heading(f.sel) && f.sel + 1 < n) ++f.sel;
        f.moved_all = true;
        f.touch();
        dirty_ = true;
        Find::tried(*this);
    }
    return true;
}

// ---------------------------------------------------------------- drawing

// The box: a field (what the box is for, what is typed, how many there
// are), the rows, and a footer (where it looks, and its keys), all from one
// left edge. It is as wide as what is in it needs, up to kLookPickerCols, or
// three fifths of a wider window. Go to file, Search in files and Search
// everywhere show the chosen row's file beside the rows, the box then as
// wide as it goes and as tall as it goes (so that it does not change shape
// as rows come and go); or, where that is too narrow, under the rows.
void App::find_layout(int w, int h, FrameDesc& fd) {
    Find& f = *find_;
    if (!find_open_ || fd.popup_count >= std::size(fd.popups)) return;
    Font& font = *font_;
    const Look l = look();
    const int cw = font.cell_w(), ch = font.cell_h(), pad_x = l.edge, pad_y = l.pad_y;
    const u32 cap = static_cast<u32>(std::clamp((w - 2 * pad_x) / cw - 4, 20, std::max(static_cast<int>(kLookPickerCols), w * 3 / 5 / std::max(cw, 1))));
    const u32 room = static_cast<u32>(std::clamp((h * 7 / 10 - 2 * pad_y) / ch - 2, 3, static_cast<int>(kMaxRows)));
    const size_t n = f.count();
    // (Search everywhere with only commands and settings found: no file to
    // show, so no room kept for one, and the rows have it.)
    const bool files_found = f.mode != kFindAll || std::ranges::any_of(f.near, [](const Find::Near& e) { return e.heading.empty() && (e.kind == Find::Near::kFile || e.kind == Find::Near::kSymbol); });
    const bool previews = cfg_.search_preview && files_found && ((f.mode == kFindNames && !f.line_only()) || f.mode == kFindText || f.mode == kFindAll || (f.mode == kFindPick && f.pv_own));
    f.pv_beside = previews && cap >= kPreviewBeside;
    const bool under = previews && !f.pv_beside && room >= 3 + kPreviewUnder + 1;
    if (f.mode == kFindInput || f.mode == kFindAsk || f.mode == kFindFile) f.list_rows = 0;
    else if (f.pv_beside) f.list_rows = room;
    else f.list_rows = static_cast<u32>(std::min<size_t>(under ? room - kPreviewUnder - 1 : room, std::max<size_t>(n, 1)));
    const int spare = (h * 7 / 10 - 2 * pad_y) / ch - 2 - static_cast<int>(room);
    f.pv_rows = f.pv_beside ? f.list_rows : under ? kPreviewUnder + (f.pv_tall ? static_cast<u32>(std::clamp(spare, 0, static_cast<int>(kPreviewTaller))) : 0) : 0;
    // The chosen row is kept among those on show.
    if (f.sel < f.top) f.top = f.sel;
    if (f.sel >= f.top + f.list_rows) f.top = f.sel + 1 - f.list_rows;
    if (f.top + f.list_rows > n) f.top = n > f.list_rows ? static_cast<u32>(n - f.list_rows) : 0;
    const u32 fields = f.fields();
    const u32 rows = fields + f.list_rows + (under ? 1 + f.pv_rows : 0) + 1;  // the fields, the rows, the preview under them, the footer
    if (previews) Find::preview_ask(*this);
    // The field's tone: the box's background a little way toward a chosen
    // row's. (Each frame: it is not in the cells, and the theme may change.)
    for (int k = 0; k < 3; ++k) f.tones[kFieldTone][k] = theme_.popup_bg[k] + (theme_.sel[k] - theme_.popup_bg[k]) * 0.35f;
    f.tones[kFieldTone][3] = 1;
    // The inks: the theme's, and the muted of the row chosen, taken toward
    // the text's colour until it reads on that row's background (4.5:1),
    // or as far as the text's colour itself. (Made again with the theme.)
    if (f.palette_gen != theme_gen_) {
        f.palette_gen = theme_gen_;
        std::memcpy(f.palette, theme_.palette, sizeof f.palette);
        float* lit = f.palette[kInkChosenMuted];
        for (int step = 0; step <= 8; ++step) {
            for (int k = 0; k < 3; ++k) lit[k] = theme_.palette[kInkMuted][k] + (theme_.fg[k] - theme_.palette[kInkMuted][k]) * static_cast<float>(step) / 8;
            if (contrast_ratio(lit, theme_.sel) >= 4.5f) break;
        }
        lit[3] = 1;
        for (u32 k = 0; k < kSwatchInks; ++k) std::copy(f.swatch_rgb[k], f.swatch_rgb[k] + 4, f.palette[kInkSwatch + k]);
    }
    // The preview's syntax colours, in the inks the swatches have elsewhere
    // (a list with swatches has no preview): each colour its styles use, one
    // ink, as the text's are given theirs (pick_theme), the rest plain.
    if (previews && f.pv && (f.pv_inked != f.pv.get() || f.pv_theme != theme_gen_)) {
        f.pv_inked = f.pv.get();
        f.pv_theme = theme_gen_;
        f.pv_ink.assign(f.pv->names.size(), 0);
        const ThemeColors& tc = cfg_.theme(dark());
        u32 used = 0;
        for (size_t s = 1; s < f.pv->names.size(); ++s) {
            const std::string& name = f.pv->names[s];
            const Rgb c = tc.syntax_style(name.starts_with("bracket.") ? std::string_view("punctuation.bracket") : std::string_view(name)).color;
            u32 k = 0;
            while (k < used && (f.pv_rgb[k][0] != c.r || f.pv_rgb[k][1] != c.g || f.pv_rgb[k][2] != c.b)) ++k;
            if (k == used) {
                if (used == std::min(kPreviewInks, kSwatchInks)) continue;  // (out of inks: plain)
                f.pv_rgb[used][0] = c.r, f.pv_rgb[used][1] = c.g, f.pv_rgb[used][2] = c.b, f.pv_rgb[used][3] = 1;
                ++used;
            }
            f.pv_ink[s] = static_cast<u8>(kInkSwatch + k);
        }
        f.touch();
    }
    if (previews)
        for (u32 k = 0; k < std::min(kPreviewInks, kSwatchInks); ++k) std::copy(f.pv_rgb[k], f.pv_rgb[k] + 4, f.palette[kInkSwatch + k]);

    if (f.drawn != f.state || f.drawn_font != font.generation() || f.drawn_cap != cap || f.drawn_rows != rows) {
        f.drawn = f.state;
        f.drawn_font = font.generation();
        f.drawn_cap = cap;
        f.drawn_rows = rows;
        TextBox& box = f.box;
        const bool nerd = font.has(0xE5FF) && font.has(0xE61D);
        const bool path = f.path(), names = f.mode == kFindNames, text = f.mode == kFindText, listed = f.mode == kFindPick || f.mode == kFindCommand;
        const bool infile = f.mode == kFindFile, toggles = text || infile;
        const bool lit_by_pattern = text && (f.regex || f.replacing) && !f.pattern.empty() && !f.pattern.bad();

        // The field: a word that says what the box is for, what is typed (a
        // secret as a dot for each letter, keys looked up as keys) and how
        // many there are.
        static const char* const kLabel[] = {"Go to file", "Search in files", "Open", "Save as", "Folder", "Pick", "Input", "ssh", "Command search", "Find", "Search everywhere"};
        const std::string_view label = (f.script() || f.mode == kFindAsk || f.chose) && !f.prompt.empty() ? std::string_view(f.prompt)
                                       : f.mode == kFindFolder && f.dir == "ssh://"                     ? std::string_view("Server")  // (the machines, before a folder on one)
                                                                                                        : std::string_view(kLabel[f.mode]);
        const bool secret = f.secret, pressed = f.mode == kFindCommand && f.chord_query;
        std::string masked;
        if (secret)
            for (size_t i = 0; i < f.typed.size(); ++i)
                if (!is_cont(static_cast<u8>(f.typed[i]))) masked += font.has(0x2022) ? "\xE2\x80\xA2" : "*";
        if (pressed) masked = key_symbols(f.typed, font);
        const std::string_view typed = secret || pressed ? std::string_view(masked) : std::string_view(f.typed);
        const bool reading = (names || text) && (!f.shown || !f.shown->index || f.shown->indexing);
        const size_t files = f.shown && f.shown->index ? f.shown->index->size() : 0;
        size_t longest = 0;  // (a search for text: its longest word; a phrase or a pattern, all of it)
        if (text && (f.regex || f.replacing)) longest = f.pattern.bad() ? 0 : f.regex ? std::max<size_t>(f.typed.size(), f.typed.empty() ? 0 : 2) : f.typed.size();
        else if (text)
            for (const FuzzyTerm& t : plain_terms(f.words)) longest = std::max(longest, t.text.size());
        std::string count;
        bool going = reading;  // (there may be more: an ellipsis after the count)
        if (names && f.shown && f.shown->index && !f.line_only()) {
            const std::string total = std::to_string(files) + (f.shown->index->truncated ? "+" : "");
            count = f.nearby() ? total + " files" : std::to_string(f.shown->matched) + " / " + total;
        } else if (text && longest >= 2 && f.shown && f.shown->text) {
            u64 found = f.shown->matched;  // (lines; with "Replace with" there, the matches on them)
            if (f.replacing) {
                found = 0;
                for (const FindHit& hit : f.shown->hits) found += hit.count;
            }
            count = std::to_string(found) + (f.shown->capped ? "+" : "") + " in " + std::to_string(f.shown->files_hit) + (f.shown->files_hit == 1 ? " file" : " files");
            going = going || f.shown->searching;
        } else if (infile && !f.pattern.empty() && !f.pattern.bad()) {
            finding().file_count();  // (the text may have changed under the box)
            if (f.counted && f.starts.empty()) {
                count = "No matches";
            } else if (f.counted) {
                const u64 at = f.cur_ok ? static_cast<u64>(std::lower_bound(f.starts.begin(), f.starts.end(), f.cur.start) - f.starts.begin()) : f.starts.size();
                const std::string total = std::to_string(f.starts.size()) + (f.starts_capped ? "+" : "");
                count = at < f.starts.size() && f.starts[at] == f.cur.start ? std::to_string(at + 1) + " of " + total : total + (f.starts.size() == 1 ? " match" : " matches");
            } else if (!f.cur_ok) {
                count = "No match";
            } else if ((f.in_sel ? f.sel_hi - f.sel_lo : pane_->doc->ed.buf.size()) > (f.pattern.re ? kCountBytesRegex : kCountBytes)) {
                count = std::string("Not counted: over ") + (f.pattern.re ? "8" : "64") + " MB";  // (counting at every letter typed would hold typing up)
            }
        } else if (f.mode == kFindPick || (f.mode == kFindCommand && !f.capture)) {
            count = std::to_string(n) + " / " + std::to_string(f.items.size());
        } else if (f.mode == kFindAll && !f.query.empty()) {  // (what was found, its headings left out)
            const size_t hits = static_cast<size_t>(std::ranges::count_if(f.near, [](const Find::Near& e) { return e.heading.empty(); }));
            count = hits ? std::to_string(hits) + " found" : std::string();
        } else if (path && f.listed != f.dir && remote().listing_busy()) {
            count = "Listing\xE2\x80\xA6";  // (a folder on another machine, on its way)
        }
        if (going && !count.empty()) count += "\xE2\x80\xA6";

        // The footer: where the box looks (or what it waits for), and its keys.
        std::string where;
        std::span<const Hint> hints;
        switch (f.mode) {
            case kFindNames: hints = f.sigil ? std::span<const Hint>(kHintsBack) : f.line_only() ? std::span<const Hint>(kHintsLine) : std::span<const Hint>(kHintsNames); break;
            case kFindText: hints = f.asking ? std::span<const Hint>(kHintsSure) : f.replacing && f.show_first ? std::span<const Hint>(kHintsTextShown) : f.replacing ? std::span<const Hint>(kHintsTextReplace) : std::span<const Hint>(kHintsText); break;
            case kFindFile: hints = f.replacing ? std::span<const Hint>(kHintsFileReplace) : std::span<const Hint>(kHintsFile); break;
            case kFindOpen: hints = kHintsOpen; break;
            case kFindSave: hints = kHintsSave; break;
            case kFindFolder: hints = kHintsFolder; break;
            case kFindPick:
                hints = f.on_side ? std::span<const Hint>(kHintsTree) : f.chose_marked ? std::span<const Hint>(kHintsPickMark) : std::span<const Hint>(kHintsPick);
                if (f.back_to >= 0 && f.typed.empty()) hints = kHintsBack;
                if (f.sel < f.entries.size() && f.entries[f.sel].index < f.item_reasons.size()) where = f.item_reasons[f.entries[f.sel].index];
                break;
            case kFindInput: hints = kHintsInput; break;
            case kFindAll: hints = kHintsAll; break;
            case kFindAsk:
                hints = f.ask_keep ? std::span<const Hint>(kHintsAskKeep) : f.ask_program ? std::span<const Hint>(kHintsAskProgram) : std::span<const Hint>(kHintsAsk);
                where = (f.ask_host.empty() && f.ask_program ? std::string("this machine") : f.ask_host) + (f.secret ? " (hidden as it is typed)" : "");
                if (f.ask_keeping) where += ", to be kept in the keychain";
                break;
            case kFindCommand:
                hints = f.capture ? std::span<const Hint>(kHintsCapture) : std::span<const Hint>(kHintsCommand);
                if (f.capture) where = "Press the keys to look up";
                else if (f.chord_query && !f.chord_note.empty()) where = f.chord_note;
                else if (f.sel < f.entries.size() && f.entries[f.sel].index < f.item_places.size())  // (why the row chosen is where it is)
                    where = (f.typed.empty() ? "" : "matches what is typed \xC2\xB7 ") + f.item_places[f.entries[f.sel].index].why;
                break;
            default: break;
        }
        if (!f.marks.empty() && !f.asking) hints = f.mode == kFindPick ? std::span<const Hint>(kHintsPickMarked) : std::span<const Hint>(kHintsMarked);
        // (A hint that names a command's key: the key it has now, as
        // init.lua's blit.keys may have changed it, and that works here.)
        std::vector<Hint> live(hints.begin(), hints.end());
        std::array<std::string, 8> live_keys;
        {
            static constexpr std::pair<std::string_view, std::string_view> kOf[] = {
                {kCmdShiftF, "Search in files"}, {kCmdShiftH, "Replace in files"}, {kCmdOptionF, "Replace in this file"}, {kOptionK, "Command search: find by keys"}};
            for (size_t i = 0; i < live.size() && i < live_keys.size(); ++i)
                for (const auto& [lit, title] : kOf)
                    if (live[i].first == lit) {
                        SDL_KeyboardEvent e{};
                        if (command_key_now(title, &e)) live_keys[i] = chord_text(e.key, e.mod), live[i].first = live_keys[i];
                    }
            // (Said while they help: something was selected to keep to; nothing typed yet, and there is something to bring back.)
            if (infile && !f.in_sel && f.sel_hi > f.sel_lo) live.push_back({kOptionL, "in the selection"});
            else if (f.has_kept && !f.asking && Find::kept_field(f) && (f.typed.empty() || f.all)) live.push_back({kOptionUp, "earlier"});
            // (An earlier answer or search brought back, and left as it was: how to be rid of it.)
            if (!f.asking && (Find::kept_field(f) || (f.mode == kFindInput && f.chose && !f.secret)) && answer_shown(Find::kept_field(f), f.in_with ? f.with : f.in_globs ? f.globs : f.typed))
                live.push_back({kShiftDelete, "forget it"});
            hints = live;
        }
        if (names || f.mode == kFindAll) where = shown_path(f.root);
        if (text) where = f.where_text();  // (and which of its files: the scope)
        // What the footer says in place of where: the question before
        // replacing in files, or why what is typed is no pattern.
        Ink where_ink = ink::kMuted;
        if (toggles && f.pattern.bad()) {
            where = f.pattern.error;
            where_ink = ink::kError;
        } else if ((f.mode == kFindPick || f.mode == kFindInput || f.chose) && !f.question.empty()) {
            where = f.question;
            where_ink = f.question_warns ? ink::kWarning : ink::kAccentStrong;
        } else if (f.asking) {
            where = "Replace " + std::to_string(f.ask_hits) + (f.ask_hits == 1 ? " hit in " : " hits in ") + std::to_string(f.ask_files) + (f.ask_files == 1 ? " file?" : " files?");
            where_ink = ink::kAccentStrong;
        } else if (infile) {
            const std::string& in = pane_->doc->ed.path;
            where = in.empty() ? std::string("in this file") : "in " + in.substr(in.rfind('/') + 1);
            if (f.in_sel) {  // (which lines: the match chosen is what is selected now)
                const Buffer& buf = pane_->doc->ed.buf;
                const FindBox::Part part = f.part(buf);
                const u64 a = buf.line_of(part.lo) + 1, b = buf.line_of(part.end > part.lo && part.top == part.end ? part.end - 1 : part.end) + 1;
                where = "in the selection, line" + (a == b ? " " + std::to_string(a) : "s " + std::to_string(a) + " to " + std::to_string(b)) + (in.empty() ? "" : " of " + in.substr(in.rfind('/') + 1));
                where_ink = ink::kAccentStrong;  // (said whole, if need be in place of a key)
            }
        }

        // Before it, how many rows are marked and what the filters typed let in.
        std::string narrowed = f.marks.empty() || f.asking ? std::string() : std::to_string(f.marks.size()) + " marked";
        if (const std::string said = f.asking ? std::string() : filters_said(f.filters); !said.empty()) narrowed += (narrowed.empty() ? "" : "  \xC2\xB7 ") + said;
        // (And what the search did not look in, for its size: a match in there is not among these.)
        const std::string passed_over = text && f.shown && !f.asking && !f.pattern.bad() ? f.too_big_said(*f.shown) : std::string();
        if (!passed_over.empty()) narrowed += (narrowed.empty() ? "" : "  \xC2\xB7 ") + passed_over;
        if (!narrowed.empty()) where = narrowed + (where.empty() ? "" : "  \xC2\xB7 " + where);
        f.foot = where;

        // A list with nothing in it says why, or what to do.
        std::string empty;
        bool empty_plain = false;  // (it says what Enter does)
        if (n == 0 && f.list_rows > 0) {
            const std::string_view asked = names ? std::string_view(f.query) : path ? std::string_view(f.leaf) : std::string_view(f.typed);
            const std::string quoted = "'" + fit_text(asked, 40) + "'";
            if (f.sigil) {
                empty = f.sigil_note;
            } else if (f.line_only()) {
                const std::string& in = pane_->doc->ed.path;
                const std::string file = in.empty() ? std::string("this file") : in.substr(in.rfind('/') + 1);
                empty = f.go_line ? "Go to line " + std::to_string(f.go_line) + (f.go_col ? ", column " + std::to_string(f.go_col) : std::string()) + " of " + file
                                  : std::to_string(pane_->doc->ed.buf.line_count()) + " lines in " + file;
                empty_plain = f.go_line != 0;
            } else if (names) {
                empty = reading && !files   ? std::string("Reading the folder\xE2\x80\xA6")
                        : f.shown && !f.shown->note.empty() ? f.shown->note  // (another machine's that cannot be listed: why)
                        : !asked.empty()    ? "No file matches " + quoted
                        : !panel_root()     ? "Choose a project folder: " + command_keys_now("Open a folder\xE2\x80\xA6")
                                            : "No files in " + shown_path(f.root);
            } else if (text) {
                empty = f.pattern.bad()                                                                   ? std::string("Not a pattern: see below")
                        : longest < 2                                                                     ? std::string(f.regex     ? "Type a pattern"
                                                                                                                        : f.replacing ? "Type two letters or more, as they stand"
                                                                                                                                      : "Type two letters or more; words in any order")
                        : !f.shown || !f.shown->text || f.shown->searching || (reading && !files) ? std::string("Searching\xE2\x80\xA6")
                        : !f.shown->note.empty()                                                  ? f.shown->note
                                                                                                  : "No line has " + quoted;
            } else if (path) {
                empty = f.listed != f.dir && remote().listing_busy() ? "Listing\xE2\x80\xA6"
                        : f.dir == "ssh://"                        ? "Type user@host, or a Host ~/.ssh/config names"
                                                                   : "Nothing here by that name";
            } else if (f.mode == kFindCommand) {
                empty = f.chord_query ? std::string("No command has those keys") : "No command matches " + quoted;
            } else if (f.mode == kFindAll) {
                empty = f.query.empty() ? std::string("Type to find files, symbols, commands and settings") : "Nothing matches " + quoted;
            } else {
                empty = !f.waiting.empty() ? f.waiting : "Nothing matches " + quoted;
            }
        }

        // The rows on show, measured first: the box is as wide as they need.
        const std::vector<FuzzyTerm> terms = path || text ? plain_terms(path ? f.leaf : f.words) : fuzzy_terms(names ? f.query : f.typed);
        const std::string here = path ? tilde_path(f.dir.size() > 1 ? f.dir.substr(0, f.dir.size() - 1) : f.dir) : std::string();
        const std::string_view note = f.mode == kFindSave ? "save under this name" : f.mode == kFindFolder ? "a new folder" : "a new file";
        // Lines found: the file and line number of each, fainter, in a
        // column as wide as the widest of those on show (but no wider than
        // two fifths of the widest box), so that the lines start level.
        const u32 most = std::max<u32>(12, (f.pv_beside ? cap / 2 : cap) * 2 / 5);
        // A list's swatches: a block in the item's colour, then a space, before each.
        const u32 swatched = f.mode == kFindPick && !f.swatch.empty() ? 2 : 0;
        const char* swatch_glyph = font.can_draw(0x25A0) ? "\xE2\x96\xA0" : font.can_draw(0x2588) ? "\xE2\x96\x88" : "#";
        std::vector<std::string> wheres;
        u32 where_cols = 0, need_rows = 0;
        for (u32 r = 0; r < f.list_rows && f.top + r < n; ++r) {
            const size_t i = f.top + r;
            u32 need = 0;
            if (f.sections()) {
                const Find::Near& e = f.near[i];
                need = !e.heading.empty()                   ? width_of(e.heading)
                       : e.kind == Find::Near::kCommand ? 3 + width_of(e.name) + 3 + width_of(f.item_syms[e.index])
                                                        : 3 + width_of(e.name) + (e.folder.empty() ? 0 : 2 + width_of(e.folder));
            } else if (names) {
                const std::string_view full = f.shown->index->path(f.shown->hits[i].file);
                need = 3 + width_of(full) + (full.find('/') == std::string_view::npos ? 0 : 1);  // (the name, two spaces and its folder)
            } else if (text) {
                const FindHit& hit = f.shown->hits[i];
                wheres.push_back(fit_text(std::string(f.shown->index->path(hit.file)) + ":" + std::to_string(hit.line + 1), most, true));
                where_cols = std::max(where_cols, width_of(wheres.back()));
                std::string_view line = hit.text;
                line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
                need = width_of(line) * (f.replacing ? 2 : 1) + (f.replacing ? 3 : 0);  // (before → after)
            } else if (listed) {
                const Find::Entry& e = f.entries[i];
                const u32 kw = f.mode == kFindCommand ? width_of(f.item_syms[e.index]) : f.mode == kFindPick && e.index < f.item_notes.size() ? width_of(f.item_notes[e.index]) : 0;
                need = swatched + width_of(e.name) + (kw ? 3 + kw : 0);
            } else {
                const Find::Entry& e = f.entries[i];
                need = 3 + (e.kind == Find::Entry::kHere     ? width_of("Use this folder") + 2 + width_of(here)
                            : e.kind == Find::Entry::kParent ? 4 + width_of("the folder above")
                            : e.kind == Find::Entry::kNew    ? width_of(e.name) + 2 + width_of(note)
                                                             : width_of(e.name) + (e.dir ? 1 : 0));
            }
            need_rows = std::max(need_rows, need);
        }
        if (text && need_rows) need_rows += where_cols + 2;
        // (Both fields' text starts in one column, past the longer label.)
        const u32 label_w = std::max({width_of(label), f.replacing && toggles ? width_of(kWithLabel) : 0u, f.globs_shown() ? width_of(kGlobsLabel) : 0u});
        const bool toggle_sel = infile && !pane_->doc->term;
        const u32 toggles_w = toggles ? 2 + 7 + (toggle_sel ? 4 : 0) : 0;  // ".* Aa W", in a file "Sel" too, two columns from what is before
        u32 need = label_w + 2 + std::max(width_of(typed) + 1, kTypeRoom) + (count.empty() ? 0 : 2 + width_of(count)) + toggles_w;
        need = std::max(need, (where.empty() ? 0 : width_of(where) + 3) + hints_width(hints, font));
        need = std::max({need, need_rows, width_of(empty)});
        f.seen_cols = std::max(f.seen_cols, need);
        // (A script's rows can be a word each: its preview has the width all the same.)
        const u32 cols = f.pv_beside || (f.pv_own && f.pv_rows) ? cap : std::min(f.seen_cols, cap);
        box.resize(cols, rows);
        // With the preview beside them, the rows take the left of the box
        // (Search in files' half, for its lines; the others' two fifths), a
        // line down between, and the preview the rest.
        const u32 lc = f.pv_beside ? (text ? cols / 2 : cols * 2 / 5) : cols;
        f.list_cols = f.pv_beside ? lc : 0;
        // In the UI face but for what is typed, the lines found (paths and
        // code) and the preview: those in the code font.
        f.code_from.assign(rows, 0xFFFF);
        // (A label longer than half of it is cut: what is typed starts there.)
        for (u32 r = 0; r < fields && r < rows; ++r) f.code_from[r] = static_cast<u16>(std::min<u32>(std::min(label_w, std::max<u32>(cols / 2, 8)) + 2, 0xFFFE));
        for (u32 r = fields; r < rows - 1; ++r) {
            if (text || (under && r >= fields + f.list_rows)) f.code_from[r] = 0;
            else if (f.pv_beside) f.code_from[r] = static_cast<u16>(lc);
        }

        auto icon = [&](u32 row, u32 col, const FileIcon& ic) {
            if (col + 2 > cols) return;
            u32* cell = box.cells.data() + static_cast<size_t>(row) * cols + col;
            if (nerd) {
                cell[0] = (font.glyph(ic.nerd) & (Font::kWide - 1)) | (ic.ink << kCellInkShift);
            } else {
                const u32 slot = font.icon(ic.drawn);
                cell[0] = slot | (ic.ink << kCellInkShift);
                cell[1] = (slot + 1) | (ic.ink << kCellInkShift);
            }
        };
        // Text with the letters that matched (by where they start, in bytes
        // from `shift` on) in the accent, bold; cut, with an ellipsis, where
        // it is wider than `fit`.
        auto marked = [&](u32 row, u32 col, std::string_view s, const std::vector<u32>& at, size_t shift, Ink in, u32 fit) {
            if (fit == 0) return col;
            const bool cut = width_of(s) > fit;
            const u32 end = col + fit - (cut ? 1 : 0);
            const u8* p = reinterpret_cast<const u8*>(s.data());
            for (size_t i = 0; i < s.size();) {
                const Decoded d = decode_utf8(p + i, s.size() - i);
                if (col + cp_width(d.cp) > end) break;
                const bool hit = std::find(at.begin(), at.end(), static_cast<u32>(i + shift)) != at.end();
                col = put(box, font, row, col, s.substr(i, d.len), hit ? ink::kAccentStrong : in);
                i += d.len;
            }
            if (cut) col = put(box, font, row, col, "\xE2\x80\xA6", in);
            return col;
        };

        // The field. Its cells take its tone, but for what is selected in it
        // (lit as a chosen row is) and the caret after what is typed: a thin
        // bar in the accent where the font can draw one; else a lit cell,
        // and then the field keeps the box's own background (a lit cell's
        // rounded ends would cut into the tone).
        const bool bar = font.can_draw(0x258F);
        put(box, font, 0, 0, fit_text(label, std::max<u32>(cols / 2, 8)), ink::kHeading);
        u32 c = std::min(label_w, std::max<u32>(cols / 2, 8)) + 2;
        const u32 text_col = c;
        // The toggles at the right end: lit when on.
        u32 right_end = cols;
        f.toggle_col = 0;
        if (toggles && cols > c + 8 + toggles_w) {
            f.toggle_col = cols - toggles_w + 2;
            put(box, font, 0, f.toggle_col, ".*", f.regex ? ink::kAccentStrong : ink::kMuted);
            put(box, font, 0, f.toggle_col + 3, "Aa", f.exact ? ink::kAccentStrong : ink::kMuted);
            put(box, font, 0, f.toggle_col + 6, "W", f.word ? ink::kAccentStrong : ink::kMuted);
            f.toggle_sel = toggle_sel;
            if (toggle_sel) put(box, font, 0, f.toggle_col + 8, "Sel", f.in_sel ? ink::kAccentStrong : ink::kMuted);
            right_end = cols - toggles_w;
        }
        const u32 count_w = width_of(count);
        const u32 stop = count_w && c + 8 + 2 + count_w <= right_end ? right_end - count_w - 2 : right_end;  // (what is typed ends before the count)
        std::string_view t = typed;
        const u32 space = stop > c + 1 ? stop - c - 1 : 0;  // (and one for the caret)
        if (width_of(t) > space && space > 1) {  // too long for the line: its end shows
            c = put(box, font, 0, c, "\xE2\x80\xA6", ink::kMuted);
            t = tail_fit(t, space - 1);
        }
        const u32 from = c;
        c = put(box, font, 0, c, t, ink::kText);
        if (stop < right_end) put(box, font, 0, right_end - count_w, count, infile && count.starts_with("No") ? ink::kError : ink::kMuted);
        // The caret (or what is selected) in the field that has the keyboard.
        auto caret = [&](u32 row, u32 a, u32 b, bool all) {
            u32* cells = box.cells.data() + static_cast<size_t>(row) * cols;
            if (all) {  // (typing replaces it)
                for (u32 k = a; k < b; ++k) cells[k] |= kCellSelected;
            } else if (b < cols) {
                if (bar) put(box, font, row, b, "\xE2\x96\x8F", ink::kAccent);
                else cells[b] |= kCellSelected;
            }
        };
        if (!f.in_with && !f.in_globs) caret(0, from, c, f.all);
        // "Replace with", under it, with "Ab" at its right end (each match's case kept).
        f.keep_case_col = 0;
        if (f.replacing && toggles) {
            put(box, font, 1, 0, kWithLabel, ink::kHeading);
            std::string_view wt = f.with;
            u32 wright = cols;
            if (cols > text_col + 8 + 4) {
                f.keep_case_col = cols - 2;
                put(box, font, 1, f.keep_case_col, "Ab", f.keep_case ? ink::kAccentStrong : ink::kMuted);
                wright = cols - 4;
            }
            const u32 wspace = wright > text_col + 1 ? wright - text_col - 1 : 0;
            u32 wc = text_col;
            if (width_of(wt) > wspace && wspace > 1) {  // too long for the line: its end shows
                wc = put(box, font, 1, wc, "\xE2\x80\xA6", ink::kMuted);
                wt = tail_fit(wt, wspace - 1);
            }
            const u32 wfrom = wc;
            wc = put(box, font, 1, wc, wt, ink::kText);
            if (f.in_with) caret(1, wfrom, wc, f.with_all);
        }
        // In files, under them: the globs that say which files.
        if (f.globs_shown()) {
            const u32 gr = f.globs_row();
            put(box, font, gr, 0, kGlobsLabel, ink::kHeading);
            std::string_view gt = f.globs;
            const u32 gspace = cols > text_col + 1 ? cols - text_col - 1 : 0;
            u32 gc = text_col;
            if (width_of(gt) > gspace && gspace > 1) {
                gc = put(box, font, gr, gc, "\xE2\x80\xA6", ink::kMuted);
                gt = tail_fit(gt, gspace - 1);
            }
            const u32 gfrom = gc;
            if (gt.empty() && !f.in_globs) put(box, font, gr, gc, "*.cpp src/ !test/", ink::kMuted);
            else gc = put(box, font, gr, gc, gt, ink::kText);
            if (f.in_globs) caret(gr, gfrom, gc, f.globs_all);
        }
        if (bar)
            for (u32 k = 0; k < cols * fields; ++k)
                if (!(box.cells[k] & kCellSelected)) box.cells[k] |= kCellSelected | kFieldTone << kCellDecoShift;

        // The rows.
        std::vector<u32> at;
        for (u32 r = 0; r < f.list_rows; ++r) {
            const size_t i = f.top + r;
            const u32 row = fields + r;
            if (i >= n) {
                if (r == 0) put(box, font, row, 0, fit_text(empty, lc), empty_plain ? ink::kText : ink::kMuted);
                continue;
            }
            at.clear();
            if (f.sections()) {
                const Find::Near& e = f.near[i];
                if (!e.heading.empty()) {  // (never chosen, nor lit under the mouse)
                    if (e.kind == Find::Near::kNote) put(box, font, row, 0, fit_text(e.heading, lc), ink::kMuted);
                    else put(box, font, row, 0, e.heading, ink::kHeading);
                    continue;
                }
                // A file with its icon; the other kinds level with it. The
                // letters that matched lit; then, fainter, its folder, what
                // it is and where, or a setting's value; a command's keys at
                // the right.
                size_t shift = 0;
                if (e.kind == Find::Near::kFile) {
                    icon(row, 0, file_icon(e.name, false, false));
                    if (f.everywhere() && !terms.empty()) {
                        const std::string rel = e.folder.empty() ? e.name : e.folder + "/" + e.name;
                        fuzzy_path_score(terms, rel, &at);
                        shift = rel.size() - e.name.size();
                    }
                } else {
                    for (const FuzzyTerm& term : terms) fuzzy_score(term, e.name, &at);
                }
                // (A pinned file: its key, as a command's.)
                const std::string pin_keys = e.pin ? key_symbols(chord_text(static_cast<SDL_Keycode>(SDLK_0 + e.pin), SDL_KMOD_ALT), font) : std::string();
                const std::string_view keys = e.kind == Find::Near::kCommand ? std::string_view(f.item_syms[e.index]) : std::string_view(pin_keys);
                u32 kw = width_of(keys);
                if (kw + 2 + 8 + 3 > lc) kw = 0;
                const u32 col = marked(row, 3, e.name, at, shift, ink::kText, (kw ? lc - kw - 2 : lc) - 3) + 2;
                if (kw) put(box, font, row, lc - kw, keys, ink::kMuted);
                else if (!e.folder.empty() && lc > col + 4) put(box, font, row, col, fit_text(e.folder, lc - col, e.kind == Find::Near::kFile), ink::kMuted);
            } else if (names) {
                const std::string_view full = f.shown->index->path(f.shown->hits[i].file);
                const size_t slash = full.rfind('/');
                const size_t name = slash == std::string_view::npos ? 0 : slash + 1;
                if (!terms.empty()) fuzzy_path_score(terms, full, &at);
                icon(row, 0, file_icon(full.substr(name), false, false));
                // The name, the letters that matched lit; then the folder
                // it is in, fainter and as it is.
                const u32 col = marked(row, 3, full.substr(name), at, name, ink::kText, lc - 3) + 2;
                if (name > 0 && lc > col + 4) put(box, font, row, col, fit_text(full.substr(0, name - 1), lc - col, true), ink::kMuted);
            } else if (text) {
                const FindHit& hit = f.shown->hits[i];
                put(box, font, row, 0, wheres[r], ink::kMuted);
                const u32 col = std::min(where_cols + 2, lc);
                std::string_view line = hit.text;
                line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
                if (f.replacing && lit_by_pattern) {  // the line as it is, and as replacing leaves it
                    std::string after;
                    std::vector<u32> at_after;
                    preview(line, f.pattern, f.with, f.regex, &at, &after, &at_after);
                    const u32 room_cols = lc > col ? lc - col : 0, half = room_cols > 3 ? (room_cols - 3) / 2 : 0;
                    const u32 c2 = marked(row, col, line, at, 0, ink::kMuted, half);
                    const u32 arrow = put(box, font, row, c2 + 1, "\xE2\x86\x92", ink::kMuted) + 1;
                    if (arrow < lc) marked(row, arrow, after, at_after, 0, ink::kText, lc - arrow);
                } else {
                    if (lit_by_pattern) {
                        lit_matches(line, f.pattern, &at);
                    } else {
                        for (const FuzzyTerm& term : terms)
                            for (size_t start = 0, found; (found = find_term(line, term, start)) != std::string_view::npos; start = found + term.text.size())
                                for (size_t k = 0; k < term.text.size(); ++k) at.push_back(static_cast<u32>(found + k));
                    }
                    marked(row, col, line, at, 0, ink::kText, lc - col);
                }
            } else if (listed) {
                const Find::Entry& e = f.entries[i];
                if (f.heading(i)) {  // (never chosen, nor lit under the mouse)
                    put(box, font, row, 0, fit_text(e.name, lc), ink::kHeading);
                    continue;
                }
                for (const FuzzyTerm& term : terms) fuzzy_score(term, e.name, &at);
                // A command's keys at the right, as far from the edge as its name is on the left.
                const std::string_view keys = f.mode == kFindCommand                                    ? std::string_view(f.item_syms[e.index])
                                              : f.mode == kFindPick && e.index < f.item_notes.size() ? std::string_view(f.item_notes[e.index])
                                                                                                       : std::string_view();
                u32 kw = width_of(keys);
                if (kw + 2 + 8 > lc) kw = 0;
                if (swatched && e.index < f.swatch.size() && f.swatch[e.index]) put(box, font, row, 0, swatch_glyph, Ink{f.swatch[e.index], 0});
                marked(row, swatched, e.name, at, 0, ink::kText, (kw ? lc - kw - 2 : lc) - std::min(swatched, lc));
                if (kw) put(box, font, row, lc - kw, keys, ink::kMuted);
            } else {
                const Find::Entry& e = f.entries[i];
                icon(row, 0, file_icon(e.kind == Find::Entry::kHere || e.kind == Find::Entry::kParent ? std::string_view() : std::string_view(e.name), e.dir, false));
                if (e.kind == Find::Entry::kHere) {
                    const u32 col = put(box, font, row, 3, "Use this folder", ink::kStrong) + 2;
                    if (lc > col + 4) put(box, font, row, col, fit_text(here, lc - col, true), ink::kMuted);
                } else if (e.kind == Find::Entry::kParent) {
                    const u32 col = put(box, font, row, 3, "..", ink::kText) + 2;
                    put(box, font, row, col, "the folder above", ink::kMuted);
                } else if (e.kind == Find::Entry::kNew) {
                    const u32 col = put(box, font, row, 3, fit_text(e.name, lc - 3), ink::kStrong) + 2;
                    put(box, font, row, col, note, ink::kMuted);
                } else if (f.dir == "ssh://" && e.name.find('/') == std::string::npos) {  // a machine: its sign in place of a folder's, no slash
                    for (u32 k = 0; k < 2; ++k) box.cells[static_cast<size_t>(row) * cols + k] = 0;
                    put(box, font, row, 0, font.has(0x21C4) ? "\xE2\x87\x84" : ">", ink::kAccent);
                    if (!terms.empty()) fuzzy_score(terms[0], e.name, &at);
                    marked(row, 3, e.name, at, 0, ink::kText, lc - 3);
                } else {
                    if (!terms.empty()) fuzzy_score(terms[0], e.name, &at);
                    const u32 col = marked(row, 3, e.name, at, 0, ink::kText, lc - 3 - (e.dir ? 1 : 0));
                    if (e.dir) put(box, font, row, col, "/", ink::kMuted);
                }
            }
            // (Marked: a tick at its right end, over what is there.)
            if (lc > 12 && Find::is_marked(*this, i)) {
                for (u32 k = lc - 3; k < lc; ++k) box.cells[static_cast<size_t>(row) * cols + k] = 0;
                put(box, font, row, lc - 1, font.can_draw(0x2713) ? "\xE2\x9C\x93" : "*", ink::kAccentStrong);
            }
            if (i == f.sel) {
                for (u32 k = 0; k < lc; ++k) box.cells[static_cast<size_t>(row) * cols + k] |= kCellSelected;
                for (u32 k = 0; k < lc; ++k) {  // (its muted text in the ink that reads there)
                    u32& cell = box.cells[static_cast<size_t>(row) * cols + k];
                    if (((cell >> kCellInkShift) & 31) == kInkMuted) cell = (cell & ~(31u << kCellInkShift)) | (kInkChosenMuted << kCellInkShift);
                }
            } else if (static_cast<int>(i) == f.hover)
                for (u32 k = 0; k < lc; ++k) box.cells[static_cast<size_t>(row) * cols + k] |= kCellHover;
        }

        // The preview: a line down between it and the rows (or across, over
        // it); the chosen row's file's lines, numbered, in its colours, the
        // line found lit; or why there are none.
        if (f.pv_rows) {
            const u32 r0 = f.pv_beside ? fields : fields + f.list_rows + 1, c0 = f.pv_beside ? lc + 3 : 0;
            const u32 width = cols > c0 ? cols - c0 : 0;
            const char* rule = f.pv_beside ? (font.can_draw(0x2502) ? "\xE2\x94\x82" : "|") : (font.can_draw(0x2500) ? "\xE2\x94\x80" : "-");
            if (f.pv_beside)
                for (u32 r = 0; r < f.pv_rows; ++r) put(box, font, r0 + r, lc + 1, rule, ink::kMuted);
            else
                for (u32 k = 0; k < cols; ++k) put(box, font, r0 - 1, k, rule, ink::kMuted);
            const std::shared_ptr<const FindPreviewGot>& g = f.pv;
            const bool current = g && !f.pv_path.empty() && g->serial == f.pv_serial;
            if (!f.pv_note.empty() || (current && !g->note.empty())) {
                put(box, font, r0, c0, fit_text(f.pv_note.empty() ? g->note : f.pv_note, width), ink::kMuted);
            } else if (current && width > 4) {
                const u64 last = g->first + std::min<u64>(g->lines.size(), f.pv_rows);
                const u32 digits = static_cast<u32>(std::to_string(std::max<u64>(last, 1)).size());
                const u32 code = g->given ? 0 : std::min(width, digits + 1);
                for (u32 r = 0; r < f.pv_rows && r < g->lines.size(); ++r) {
                    const u64 no = g->first + r;
                    const u32 row = r0 + r;
                    const std::string num = std::to_string(no + 1);
                    if (!g->given) put(box, font, row, c0 + digits - static_cast<u32>(num.size()), num, ink::kMuted);
                    const std::string_view shown = g->lines[r];
                    const std::vector<u8>* styles = g->coloured && r < g->styles.size() ? &g->styles[r] : nullptr;
                    const u8* p = reinterpret_cast<const u8*>(shown.data());
                    const u32 room_left = width - code;
                    u32 col = 0;
                    for (size_t i = 0; i < shown.size() && col < room_left;) {
                        if (shown[i] == '\t') {
                            col = std::min((col / kPreviewTab + 1) * kPreviewTab, room_left);
                            ++i;
                            continue;
                        }
                        const Decoded d = decode_utf8(p + i, shown.size() - i);
                        const u32 wide = cp_width(d.cp);
                        if (col + std::max<u32>(wide, 1) > room_left && wide) break;
                        u32 in = 0;
                        if (styles && i < styles->size() && (*styles)[i] < f.pv_ink.size()) in = f.pv_ink[(*styles)[i]];
                        put(box, font, row, c0 + code + col, shown.substr(i, std::max<u32>(d.len, 1)), Ink{in, 0});
                        col += wide;
                        i += std::max<u32>(d.len, 1);
                    }
                    if (g->line >= 0 && no == static_cast<u64>(g->line))  // (the line found, lit as a row under the mouse is)
                        for (u32 k = c0; k < cols; ++k) box.cells[static_cast<size_t>(row) * cols + k] |= kCellHover;
                }
            }
        }

        // The footer: where, on the left; as many of the keys as fit, on the right.
        const u32 foot = rows - 1;
        // (A question, and files not searched, need their room more than the keys do: the last of them make way where that shows it whole.)
        std::vector<Hint> shown = fit_hints(hints, cols, font);
        if (where_ink.ink == ink::kAccentStrong.ink || where_ink.ink == ink::kWarning.ink || !passed_over.empty())
            if (const u32 whole = width_of(passed_over.empty() ? where : narrowed); whole <= cols)
                while (!shown.empty() && whole + hints_width(shown, font) + 3 > cols) shown.pop_back();
        const u32 hw = hints_width(shown, font);
        const u32 left = hw == 0 ? cols : cols > hw + 3 ? cols - hw - 3 : 0;
        if (!where.empty() && left >= 8) put(box, font, foot, 0, fit_text(where, left, (names || text) && narrowed.empty() && where_ink.ink == ink::kMuted.ink), where_ink);
        put_hints(box, font, foot, cols - hw, shown);
    }

    Popup& p = fd.popups[fd.popup_count++];
    p.cols = f.box.cols;
    p.rows = f.box.rows;
    p.cells = f.box.cells.data();
    paint_sites(p, f.box);
    p.pad_x = pad_x;
    p.pad_y = pad_y;
    p.w = static_cast<int>(p.cols) * cw + 2 * pad_x;
    p.h = static_cast<int>(p.rows) * ch + 2 * pad_y;
    p.x = std::max(0, (w - p.w) / 2);
    // Near the top, and at the same height whatever is in it, so that it does not jump about as results come and go.
    p.y = std::min(std::max(tabs_px() + ch, h / 9), std::max(0, h - p.h));
    // Over the start screen, its lower edge on the edge of a row there, so that no row shows half of itself
    // under it (the tagline's tops did): moved down less than a row, the same whatever is in it.
    if (const int g = f.mode == kFindFile ? -1 : start_grid_y(); g >= 0) {
        const int off = ((p.y + p.h - g) % ch + ch) % ch;
        if (off > 0 && p.y + p.h + ch - off <= h) p.y += ch - off;
    }
    if (f.mode == kFindFile) {  // finding in the file: at the top right of its split, over as little of the text as may be
        p.x = std::clamp(pane_->x1 - p.w - l.gap - l.edge, 0, std::max(0, w - p.w));
        p.y = std::clamp(pane_->text_y + l.gap, 0, std::max(0, h - p.h));
    }
    p.border_px = static_cast<float>(l.hair);
    p.tones = &f.tones[0][0];
    p.palette = &f.palette[0][0];
    p.ui = true;
    p.code_inks = ((1u << kInkSyntaxEnd) - 1) & ~((1u << kInkSwatch) - 1);  // (the swatches' and the preview's)
    if (f.code_from.size() == p.rows) p.code_from = f.code_from.data();
    f.rect = {p.x, p.y, p.w, p.h};
    paint_ground(fd, PaintPart::kFinder, {0, 0, w, h}, "shuts it");
    paint_hit(fd, PaintPart::kFinder, {p.x, p.y, p.x + p.w, p.y + p.h}, "box");
    for (u32 r = 0; r < f.list_rows && f.top + r < f.count(); ++r) {  // (as find_row_at has them)
        const int y = p.y + pad_y + static_cast<int>(f.fields() + r) * ch, x1 = f.list_cols ? p.x + pad_x + static_cast<int>(f.list_cols) * cw : p.x + p.w;
        if (!f.heading(f.top + r)) paint_hit(fd, PaintPart::kFinder, {p.x, y, x1, y + ch}, "row");
    }
    if (f.toggle_col) paint_hit(fd, PaintPart::kFinder, {p.x + pad_x + static_cast<int>(f.toggle_col) * cw, p.y + pad_y, p.x + pad_x + static_cast<int>(f.toggle_col + (f.toggle_sel ? 11 : 7)) * cw, p.y + pad_y + ch}, "toggles");
    if (f.keep_case_col) paint_hit(fd, PaintPart::kFinder, {p.x + pad_x + static_cast<int>(f.keep_case_col) * cw, p.y + pad_y + ch, p.x + pad_x + static_cast<int>(f.keep_case_col + 2) * cw, p.y + pad_y + 2 * ch}, "toggle", "Ab");
    fx_float(p, kFxFinder);
}

std::string App::find_heading() const { return find_open_ ? find_->prompt : "closed"; }

// For a screen reader: what the box is for, what is typed in it (a secret
// as stars), and the row chosen in its list ("" none).
void App::find_a11y(std::string* heading, std::string* typed, std::string* chosen) const {
    const Find& f = *find_;
    *heading = f.prompt.empty() ? std::string("Find") : f.prompt;
    *typed = f.secret ? std::string(f.typed.size(), '*') : f.typed;
    chosen->clear();
    if (f.everywhere() || f.nearby()) {
        if (f.sel < f.near.size()) *chosen = f.near[f.sel].folder.empty() ? f.near[f.sel].name : f.near[f.sel].folder + "/" + f.near[f.sel].name;
    } else if (f.mode == kFindNames && f.shown && f.sel < f.shown->hits.size()) {
        *chosen = std::string(f.shown->index->path(f.shown->hits[f.sel].file));
    } else if (f.mode == kFindText && f.shown && f.sel < f.shown->hits.size()) {
        const FindHit& h = f.shown->hits[f.sel];
        *chosen = std::string(f.shown->index->path(h.file)) + " line " + std::to_string(h.line + 1) + ": " + h.text;
    } else if (f.sel < f.entries.size()) {
        *chosen = f.entries[f.sel].name;
        if (f.mode == kFindCommand && f.entries[f.sel].index < f.item_keys.size() && !f.item_keys[f.entries[f.sel].index].empty())
            *chosen += ", " + f.item_keys[f.entries[f.sel].index];
    }
    if (Find::is_marked(const_cast<App&>(*this), f.sel)) *chosen += ", marked";
}

// (Tests.) The preview as last drawn: beside or under the rows (and their
// columns), the file and the line it is of, its first lines (as many as
// asked, `most`) with the line found marked, and whether it is coloured.
std::string App::find_preview_dump() {
    Find& f = *find_;
    if (!find_open_) return "closed";
    if (!f.pv_rows) return "no preview";
    std::string out = std::string(f.pv_beside ? "beside" : "under") + (f.pv_beside ? " " + std::to_string(f.list_cols) + "/" + std::to_string(f.box.cols) : std::string());
    if (f.pv_path.empty()) return out + (f.pv_note.empty() ? " nothing" : " (" + f.pv_note + ")");
    const std::string& root = f.root;
    out += " " + (f.pv_path.starts_with(root + "/") ? f.pv_path.substr(root.size() + 1) : f.pv_path) + (f.pv_line >= 0 ? ":" + std::to_string(f.pv_line + 1) : std::string());
    if (!f.pv_note.empty()) return out + " (" + f.pv_note + ")";
    const std::shared_ptr<const FindPreviewGot>& g = f.pv;
    if (!g || g->serial != f.pv_serial) return out + " (not read yet)";
    if (!g->note.empty()) return out + " (" + g->note + ")";
    out += g->coloured ? " coloured" : " plain";
    for (size_t r = 0; r < g->lines.size() && r < 4; ++r) out += std::string(r ? " | " : ": ") + (g->line >= 0 && g->first + r == static_cast<u64>(g->line) ? ">" : "") + std::to_string(g->first + r + 1) + " " + g->lines[r];
    return out;
}
// (Tests.) The colour of the secondary text of the first row not chosen
// and of the row chosen, each with its contrast on its row's background.
std::string App::find_inks_dump() {
    Find& f = *find_;
    if (!find_open_) return "closed";
    const TextBox& box = f.box;
    std::string muted = "none", chosen = "none";
    for (u32 r = 0; r < f.list_rows; ++r) {
        const u32 row = f.fields() + r;
        const bool lit = f.top + r == f.sel;
        if ((lit ? chosen : muted) != "none") continue;
        for (u32 k = 3; k < box.cols; ++k) {
            const u32 cell = box.cells[static_cast<size_t>(row) * box.cols + k], ink = (cell >> kCellInkShift) & 31;
            if ((cell & 0xFFFF) <= 32 || ink == 0 || ink == kInkAccent) continue;
            const float* c = f.palette[ink];
            char text[32];
            std::snprintf(text, sizeof text, "#%02x%02x%02x %.2f", static_cast<int>(c[0] * 255 + 0.5f), static_cast<int>(c[1] * 255 + 0.5f), static_cast<int>(c[2] * 255 + 0.5f),
                          static_cast<double>(contrast_ratio(c, lit ? theme_.sel : theme_.popup_bg)));
            (lit ? chosen : muted) = text;
            break;
        }
    }
    return "muted " + muted + ", chosen " + chosen;
}

// Where things stand, on one line (for the tests): what the box is for,
// what is typed, how many rows there are, and the first few of them, the
// chosen one marked.
std::string App::find_scroll() const {
    if (!find_open_) return "closed";
    const Find& f = *find_;
    return "top " + std::to_string(f.top) + " sel " + std::to_string(f.sel) + " of " + std::to_string(f.count());
}

std::string App::find_foot() {
    return find_open_ ? find_->foot : "closed";
}

std::string App::find_row_notes() {
    if (!find_open_) return "closed";
    std::string out;
    for (size_t i = 0; i < find_->count() && i < 6 && find_->mode == kFindPick; ++i) {
        const size_t item = find_->entries[i].index;
        out += (i ? " | " : "") + (item < find_->item_notes.size() ? find_->item_notes[item] : std::string());
    }
    return out;
}

std::string App::find_prompt() const { return find_open_ ? find_->prompt : std::string(); }

std::string App::find_dump() {
    Find& f = *find_;
    auto tick = [&](size_t i) { return std::string(Find::is_marked(*this, i) ? "\xE2\x9C\x93" : ""); };
    static const char* const kMode[] = {"names", "text", "open", "save", "folder", "pick", "input", "ask", "commands", "file", "everywhere"};
    if (!find_open_) return "closed";
    // Find in the file, and the replace fields: what is typed in each, the toggles, how many, which.
    std::string extra;
    if (f.replacing && (f.mode == kFindText || f.mode == kFindFile)) extra += std::string(" with") + (f.in_with ? ">" : "") + " [" + f.with + "]";
    if (f.mode == kFindText || f.mode == kFindFile)
        extra += std::string(f.regex ? " .*" : "") + (f.exact ? " Aa" : "") + (f.word ? " W" : "") + (f.in_sel && f.file() ? " Sel" : "") + (f.keep_case && f.replacing ? " Ab" : "") + (f.pattern.bad() ? " (" + f.pattern.error + ")" : "");
    if (f.mode == kFindText && f.globs_shown()) extra += std::string(" in") + (f.in_globs ? ">" : "") + " [" + f.globs + "]";
    if (f.mode == kFindText && (f.scope != kScopeAll || f.vendor_out)) {
        static const char* const kScopeName[] = {"all", "changed", "open", "folder"};
        extra += std::string(" {") + kScopeName[f.scope] + (f.scope == kScopeFolder ? " " + f.scope_folder : std::string()) + (f.vendor_out ? " -vendor" : "") + "}";
    }
    if (f.asking) extra += " asking " + std::to_string(f.ask_hits) + " in " + std::to_string(f.ask_files);
    if ((f.mode == kFindPick || f.question_warns) && !f.question.empty()) extra += " (" + f.question + ")";
    if (f.mode == kFindFile) {
        finding().file_count();
        std::string out = "file [" + f.typed + "]" + extra;
        if (f.counted) {
            const u64 at = f.cur_ok ? static_cast<u64>(std::lower_bound(f.starts.begin(), f.starts.end(), f.cur.start) - f.starts.begin()) : f.starts.size();
            out += " " + (at < f.starts.size() && f.starts[at] == f.cur.start ? std::to_string(at + 1) : std::string("-")) + " of " + std::to_string(f.starts.size());
        }
        if (f.cur_ok) out += " at " + std::to_string(f.cur.start) + "-" + std::to_string(f.cur.end);
        return out;
    }
    std::string typed = f.typed;
    if (f.secret) typed.assign(f.typed.size(), '*');  // (never a secret in a dump)
    if (f.mode == kFindAsk) {
        return "ask " + f.ask_host + " \"" + f.prompt + "\" [" + typed + "]" + (f.ask_keep ? f.ask_keeping ? " keep" : " (Tab: keep)" : "");
    }
    if (f.sigil) return std::string(kMode[f.mode]) + " [" + typed + "] (" + f.sigil_note + ")";
    if (f.everywhere()) {  // Search everywhere: each kind's heading, then its rows
        const auto rows = std::ranges::count_if(f.near, [](const Find::Near& e) { return e.heading.empty(); });
        std::string out = "everywhere [" + f.typed + "] " + std::to_string(rows) + " :";
        for (size_t i = 0; i < f.near.size() && i < 32; ++i) {
            const Find::Near& e = f.near[i];
            if (!e.heading.empty()) {
                out += e.kind == Find::Near::kNote ? " (" + e.heading + ")" : " " + e.heading + ":";
                continue;
            }
            out += (i == f.sel ? " >" : " ") + tick(i);
            if (e.kind == Find::Near::kFile) out += e.folder.empty() ? e.name : e.folder + "/" + e.name;
            else if (e.kind == Find::Near::kSetting) out += e.name + "=" + e.folder;
            else if (e.kind == Find::Near::kSymbol) out += e.name + " (" + e.folder + ")";
            else out += e.name;
        }
        return out;
    }
    if (f.nearby()) {  // Go to file with nothing typed: the files open and opened lately, after "Open:" and "Recent:"
        const auto files = std::ranges::count_if(f.near, [](const Find::Near& e) { return e.heading.empty(); });
        std::string out = "names [] " + std::to_string(files) + " of " + std::to_string(f.shown ? f.shown->matched : 0) + " :";
        for (size_t i = 0; i < f.near.size() && i < 6; ++i) {
            const Find::Near& e = f.near[i];
            if (!e.heading.empty()) out += " " + e.heading + ":";
            else out += (i == f.sel ? " >" : " ") + tick(i) + (e.folder.empty() ? e.name : e.folder + "/" + e.name);
        }
        return out;
    }
    std::string out = std::string(kMode[f.mode]) + " [" + typed + "]" + extra + " " + std::to_string(f.count());
    if ((f.mode == kFindNames || f.mode == kFindText) && f.shown) out += " of " + std::to_string(f.shown->matched);
    out += " :";
    for (size_t i = 0; i < f.count() && i < 6; ++i) {
        out += (i == f.sel ? " >" : " ") + tick(i);
        if (f.mode == kFindNames) out += std::string(f.shown->index->path(f.shown->hits[i].file));
        else if (f.mode == kFindText) {
            const FindHit& h = f.shown->hits[i];
            out += std::string(f.shown->index->path(h.file)) + ":" + std::to_string(h.line + 1) + ":" + std::to_string(h.col + 1);
            if (f.replacing && !f.pattern.empty() && !f.pattern.bad()) {  // (the preview: what the line becomes)
                std::vector<u32> a, b;
                std::string after;
                preview(h.text, f.pattern, f.with, f.regex, &a, &after, &b);
                out += "=" + after;
            }
        }
        else if (f.mode == kFindCommand) out += f.entries[i].name + (f.item_keys[f.entries[i].index].empty() ? "" : " (" + f.item_keys[f.entries[i].index] + ")");
        else if (f.mode == kFindPick && !f.swatch.empty()) {  // (each row's swatch as last drawn: its first cell's ink's colour, or "-" for none)
            const size_t cell = (static_cast<size_t>(f.fields()) + i - f.top) * f.box.cols;
            char rgb[16] = "-";
            if (i >= f.top && i < f.top + f.list_rows && cell < f.box.cells.size() && (f.box.cells[cell] & 0xFFFF) > 32) {
                const float* c = f.palette[(f.box.cells[cell] >> kCellInkShift) & 31];
                std::snprintf(rgb, sizeof rgb, "#%02x%02x%02x", static_cast<int>(c[0] * 255 + 0.5f), static_cast<int>(c[1] * 255 + 0.5f), static_cast<int>(c[2] * 255 + 0.5f));
            }
            out += std::string(rgb) + " " + f.entries[i].name;
        }
        else out += f.entries[i].kind == Find::Entry::kNew ? "+" + f.entries[i].name : f.entries[i].name + (f.entries[i].dir ? "/" : "");
    }
    if ((f.mode == kFindNames || f.mode == kFindText) && f.shown && f.count() == 0 && !f.shown->note.empty()) out += " (" + f.shown->note + ")";  // (why there is nothing)
    if (f.mode == kFindText && f.shown && f.shown->too_big) out += " (" + f.too_big_said(*f.shown) + ")";
    if (f.mode == kFindCommand && f.chord_query && !f.chord_note.empty()) out += " (" + f.chord_note + ")";  // (keys looked up that are Vim's here)
    return out;
}

// Waits for the worker to finish what it was asked (scripted runs).
// A connection is up: a folder on that machine typed into the box is listed now.
void App::find_remote_ready() {
    if (!find_open_ || !find_) return;
    Find& f = *find_;
    if ((f.mode == kFindOpen || f.mode == kFindFolder || f.mode == kFindSave) && f.listed != f.dir && is_remote(f.dir)) find_query();
    // Search everywhere in a folder there: whether its connection is lost
    // said or unsaid, and one that could not be listed for want of it
    // listed again now that it can be.
    if (f.mode == kFindAll && is_remote(f.root)) {
        const FileIndex* failed = f.shown && f.shown->index && !f.shown->index->error.empty() ? f.shown->index.get() : nullptr;
        if (failed && failed != f.unlisted && host_down(f.root).empty()) {
            f.unlisted = failed;
            f.walked_ns = SDL_GetTicksNS();
            f.stale = false;
            f.engine->index(f.root);
            if (!f.query.empty()) f.serial = f.engine->find_names(f.query);
        }
        Find::build_all(*this);
    }
}

void App::find_settle(bool listing, u64 limit_ms) {
    // (A folder on another machine is listed on the connection's thread:
    // its listing too, when asked.)
    settle_until([&] { return !find_busy() && !(listing && remote().listing_busy()); }, limit_ms);
    if (listing) remote().sync();
    find_sync();
}

}  // namespace blit

namespace blit {

std::string App::find_edge_dump() {
    const int g = start_grid_y();
    if (g < 0 || !find_open_) return "no start screen";
    const int ch = font_->cell_h();
    return "edge " + std::to_string(((find_->rect.y + find_->rect.h - g) % ch + ch) % ch);
}

// The hits last kept (F4's) as the quickfix list, if they are not already.
void App::qf_from_search() {
    Find& f = *find_;
    if (!f.last || !f.last->index || f.last->hits.empty() || f.last.get() == qf_.from) return;
    std::vector<ResultHit> items;
    items.reserve(f.last->hits.size());
    for (const FindHit& h : f.last->hits) {
        ResultHit x;
        x.path = index_path(*f.last->index, f.last->index->path(h.file));
        if (!is_remote(x.path)) x.path = full_path(x.path);
        x.line = h.line, x.col = h.col;
        x.text = h.text;
        items.push_back(std::move(x));
    }
    qf_set("Search: " + f.last_text, std::move(items), f.last.get());
}

// ---------------------------------------------------------------- vendored and generated code

// Why a file counts as vendored or generated: the first of search.vendor's
// globs its path from the project folder matches, or "generated" when its
// first lines say so; "" if neither.
std::string App::vendor_reason(const std::string& full, std::string_view head) const {
    const std::string* root = panel_root();
    const std::string top = root ? *root : default_workdir();
    if (full.starts_with(top + "/")) {
        const std::string rel = full.substr(top.size() + 1);
        for (const std::string& g : cfg_.vendor_globs)
            if (FindScope::matches(g, rel)) return g;
    }
    return generated_marker(head) ? "generated" : std::string();
}

// A file just opened (or read again): vendored or generated code is noted
// on it, and is not to be typed in until allowed.
void App::vendor_note(Doc& d) {
    if (!cfg_.vendor_read_only || d.ed.path.empty() || !d.title.empty() || d.read_only || is_remote(d.ed.path)) return;
    const std::string head = d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 1024));
    d.vendored = vendor_reason(full_path(d.ed.path), head);
}

// A file with a NUL in its first 8 KB (and not UTF-16, whose NULs are its
// ASCII's other halves): an object file, a firmware image, a .dat opened by
// a click or gf. Not typed in until allowed ("Allow editing this vendored
// file"; "Open the file as hex" edits its bytes), and, typed in or not,
// saved with its bytes as they are (no last newline put on, nothing
// trimmed). (Open as text: the text_open_ of a command that asked for its
// text is let be.)
void App::binary_note(Doc& d) {
    if (d.ed.path.empty() || encoding_utf16(static_cast<Encoding>(d.encoding))) return;
    char head[8192];
    const u64 n = d.ed.buf.read(0, head, sizeof head);
    if (std::memchr(head, '\0', static_cast<size_t>(n)) == nullptr) return;
    d.binary = true;
    if (!text_open_ && d.vendored.empty()) d.vendored = "binary";
}

// An edit to a document that is vendored code: refused, and said why (once
// a second at most: a held key says it once).
bool App::vendor_refuse(Doc& d) {
    if (!d.vendor_locked()) return false;
    static u64 said_ns = 0;
    if (now_ns() - said_ns > 1'000'000'000ull) {
        said_ns = now_ns();
        const std::string name = d.ed.path.substr(d.ed.path.rfind('/') + 1);
        if (d.vendored == "binary")
            notify_act(name + " looks binary (it has NUL bytes): not changed here. \"Open the file as hex\" changes its bytes; \"Allow editing this vendored file\" lets you type in it as text", 1,
                       "Open with the system's app", [this, path = d.ed.path] { open_with_system(path); });
        else
            notify(name + (d.vendored == "generated" ? " says it was generated" : " is vendored code (" + d.vendored + ")") +
                       ": not changed here. \"Allow editing this vendored file\" lets you change it", 1);
    }
    dirty_ = true;
    return true;
}

void App::vendor_allow() {
    Doc& d = *pane_->doc;
    if (d.vendored.empty()) return notify("This file is not vendored or generated code: it can be changed as it is");
    d.vendor_allowed = !d.vendor_allowed;
    if (cfg_.modal) vim_attach();
    notify(d.vendor_allowed ? "This file can be changed now (until it is closed)" : "This file is read only again");
    dirty_ = true;
}

bool App::find_busy() const { return find_ && ((find_->engine && !find_->engine->idle()) || (find_open_ && find_->preview && !find_->preview->idle())); }

BLIT_COMMANDS(Finding, 300) {
    cmds.sent("Go to file", {key(SDLK_P, kP)});
    // A line of the file in front: Go to file with ":" typed (Ctrl+G, as
    // VS Code has it; blit's Vim has no use for Ctrl+G, and :120 and 120G
    // do it there too).
    cmds.own("Go to line\xE2\x80\xA6", {key(SDLK_G, kC)}, [this] {
        if (panel_has_keyboard()) panel_focus(false);
        find_open(kFindNames, ":");
    });
    cmds.sent("Search in files", {key(SDLK_F, kP | kS)});
    cmds.own("Find in this file", also({key(SDLK_F, kP)}, {key(SDLK_F, kA)}), [this] { find_in_file(); });
    cmds.own("Replace in this file", {key(SDLK_F, kP | kA)}, [this] { find_in_file(true); });
    cmds.own("Replace in files", {key(SDLK_H, kP | kS)}, [this] { finding().replace_in_files(); });
    cmds.own("Replace in files, showing each change first", {}, [this] { finding().replace_shown_first(); });
    // Pinned files: up to four per project folder (blit.opt.pins.max more), the first four each on a key of its own (g1 to g4 in Normal mode too, kVimCommands).
    cmds.own("Pin this file (or unpin it)", {key(SDLK_0, kA)}, [this] { pin_toggle(); });
    cmds.own("Edit the pinned files", {}, [this] { pins_edit(); });
    for (u32 n = 1; n <= 4; ++n) cmds.own("Go to pinned file " + std::to_string(n), {key(static_cast<SDL_Keycode>(SDLK_0 + n), kA)}, [this, n] { pin_go(n - 1); });
    // (Their keys work while a find box is open, and are its own then: Option
    // and a letter types a character everywhere else.)
    cmds.push({"Find: regular expressions on or off", {key(SDLK_R, kA)}, false, [this] { finding().toggle(kToggleRegex); }});
    cmds.push({"Find: match case on or off", {key(SDLK_C, kA)}, false, [this] { finding().toggle(kToggleCase); }});
    cmds.push({"Find: whole words on or off", {key(SDLK_W, kA)}, false, [this] { finding().toggle(kToggleWord); }});
    cmds.push({"Find: mark the row (or unmark it), to take several", {key(SDLK_M, kA)}, false, [this] {
        if (find_open_) find_mark(true);
        else notify("Tab marks a row in Go to file, Search in files and other lists, and Enter then takes all those marked");
    }});
    // (These keys only in the box: Option and the letter types a character elsewhere.)
    cmds.own("Replace: keep each match's case (on or off)", {}, [this] { finding().toggle(kToggleKeepCase); });
    cmds.own("Find: only in the selection (on or off)", {}, [this] {  // (with the box shut: it opens, to replace in what is selected)
        if (!find_open_ || find_->mode != kFindFile) find_in_file(true);
        if (find_open_) finding().toggle(kToggleSel);
    });
    cmds.renamed("Replace: keep each match's case, or not", "Replace: keep each match's case (on or off)");
    cmds.own("Search in files: leave vendored code out (on or off)", {}, [this] { finding().toggle(kToggleVendor); });
    cmds.renamed("Search in files: leave vendored code out, or not", "Search in files: leave vendored code out (on or off)");
    cmds.own("Search in files: only some files (globs)", {}, [this] { finding().globs(); });
    cmds.own("Search in files: in the changed files", {}, [this] { finding().scope(kScopeChanged); });
    cmds.own("Search in files: in the open files", {}, [this] { finding().scope(kScopeOpen); });
    cmds.own("Search in files: in every file", {}, [this] { finding().scope(kScopeAll); });
    cmds.own("Search in files: in a folder\xE2\x80\xA6", {}, [this] {
        const std::string* root = panel_root();
        find_choose(kFindFolder, "Search in", (root ? *root : default_workdir()) + "/", [this](const std::string& path) {
            if (!path.empty()) finding().scope(kScopeFolder, path);
        });
    });
    cmds.own("Find the next match", {mac_keys() ? key(SDLK_G, kP) : key(SDLK_F3)}, [this] { Commands::find_next(*this, true); });
    cmds.own("Find the previous match", {mac_keys() ? key(SDLK_G, kP | kS) : key(SDLK_F3, kS)}, [this] { Commands::find_next(*this, false); });
    // (Or of the references found, while their list is the last one made.)
    cmds.own("Go to the next hit of Search in files", {key(SDLK_F4)}, [this] { if (!ir().step(1) && !lsp().lsp_step(1)) finding().step(1); });
    cmds.own("Go to the previous hit of Search in files", {key(SDLK_F4, kS)}, [this] { if (!ir().step(-1) && !lsp().lsp_step(-1)) finding().step(-1); });
    cmds.own("Allow editing this vendored file", {}, [this] { vendor_allow(); });
    cmds.own("Reopen the last finder", {}, [this] { find_resume(); });
    cmds.own("Search everywhere", also({key(SDLK_K, kP)}, {key(SDLK_K, kP | kS)}), [this] { find_everywhere(); });  // (Ctrl+K is Vim's in its modes)
}

}  // namespace blit
