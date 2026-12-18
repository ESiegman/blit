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
#include <array>
#include <set>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appterm.hpp"
#include "applsp.hpp"
#include "appdesktop.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appworkset.hpp"
#include "scripthooks.hpp"
#include "safewrite.hpp"
#include "secret.hpp"
#include "remote.hpp"
#include "encoding.hpp"
#include "finder.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "look.hpp"
#include "regex.hpp"
#include "syntax.hpp"
#include "term.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "tree.hpp"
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
// (Tab has one meaning in the box: on to the next, the other field, the
// next kind, the name completed. What turns one search into another has a
// chord: the one that opens that search.)
constexpr Hint kHintsNames[] = {{"Enter", "open"}, {kCmdEnter, "open beside"}, {kCmdShiftF, "search in files"}};
constexpr Hint kHintsLine[] = {{"Enter", "go to the line"}};
constexpr Hint kHintsText[] = {{"Enter", "open"}, {kCmdEnter, "open beside"}, {kCmdShiftH, "replace"}};
constexpr Hint kHintsTextReplace[] = {{kCmdEnter, "replace all"}, {"Enter", "open"}, {"Tab", "other field"}};
constexpr Hint kHintsFile[] = {{"Enter", "next"}, {"Shift+Enter", "previous"}, {kCmdOptionF, "replace"}};
constexpr Hint kHintsFileReplace[] = {{"Enter", "replace"}, {kCmdEnter, "all"}, {"Tab", "other field"}};
constexpr Hint kHintsSure[] = {{"Enter", "replace"}, {"Esc", "not now"}};
constexpr std::string_view kWithLabel = "Replace with";
constexpr std::string_view kGlobsLabel = "In files";
// Matches counted in the file ("3 of 12"), at most, and in a file no larger
// than this: a count is made again at every letter typed, and a regular
// expression is read at about half a gigabyte a second (text as it stands
// at several).
constexpr u64 kMostCounted = 100000;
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
constexpr u32 kPreviewInks = 16;            // the syntax colours the preview has (the palette's swatch inks)
constexpr u32 kPreviewTab = 4;              // columns a tab takes in it
constexpr u32 kPreviewBeside = 100;         // a box this wide (columns) has it beside the rows
constexpr u32 kPreviewUnder = 6;            // and else, under them, so many rows of it

struct FindPreview {
    struct Ask {
        u64 serial = 0;
        std::string path;   // a file here, or on another machine (ssh://host/...)
        i64 line = -1;      // the line found (from 0); -1: the file's top
        u32 rows = 14;      // how many lines are shown
        SyntaxOptions syntax;
        std::vector<GrammarSource> grammars;
        bool colour = true;
    };
    struct Got {
        u64 serial = 0;
        std::string path;
        i64 line = -1;
        u64 first = 0;                      // the line (from 0) lines[0] is
        std::vector<std::string> lines;
        std::vector<std::vector<u8>> styles;  // (coloured) a style for each byte of each line, by names
        std::vector<std::string> names;
        std::string note;                   // in place of lines: why there are none
        bool coloured = false;
    };
    std::mutex mu;
    std::condition_variable_any cv;
    bool asked = false, busy = false;
    Ask want;
    std::shared_ptr<const Got> got;
    std::jthread thread;  // (last: stopped before what it uses goes)

    void ask(Ask a) {
        {
            std::lock_guard l(mu);
            want = std::move(a);
            asked = true;
        }
        if (!thread.joinable()) thread = std::jthread([this](std::stop_token st) { run(st); });
        cv.notify_one();
    }
    bool idle() {
        std::lock_guard l(mu);
        return !asked && !busy;
    }
    std::shared_ptr<const Got> take() {
        std::lock_guard l(mu);
        return got;
    }
    bool overtaken() {
        std::lock_guard l(mu);
        return asked;
    }
    void publish(std::shared_ptr<Got> g) {
        {
            std::lock_guard l(mu);
            got = std::move(g);
        }
        post_wake(Wake::kFind);
    }
    void run(std::stop_token st) {
        for (;;) {
            Ask a;
            {
                std::unique_lock l(mu);
                busy = false;
                if (!cv.wait(l, st, [&] { return asked; })) return;
                a = std::move(want);
                asked = false;
                busy = true;
            }
            read(a);
        }
    }
    // The file's lines from the one shown first; a binary file, one too
    // large to look so far into, or one not read, says so instead.
    void read(const Ask& a) {
        auto g = std::make_shared<Got>();
        g->serial = a.serial;
        g->path = a.path;
        g->line = a.line;
        std::string text;
        // Read on until the lines wanted are in (and, for colours, from the
        // start of the file: a fragment begun inside a comment colours badly).
        const u64 want_lines = static_cast<u64>(a.line < 0 ? 0 : a.line) + a.rows + kPreviewLines;
        u64 lines = 0;
        std::string there;
        if (is_remote(a.path)) {  // (another machine's: asked of its agent a part at a time, as far as the lines wanted)
            const std::shared_ptr<Remote> r = remote_for(a.path, &there, 5'000);
            RemoteStat st;
            if (!r || !r->stat(there, &st) || st.kind != 1) {
                g->note = !r ? "Not read: " + remote_error(a.path) : "Not read: not a file there";
                return publish(std::move(g));
            }
            constexpr u64 kPart = 256u << 10;
            for (u64 at = 0; at < st.size && lines <= want_lines && text.size() < kPreviewReadMost && !overtaken();) {
                std::string part;
                if (r->fetch(there, at, std::min(kPart, st.size - at), kPart, &part) != 0 || part.empty()) break;
                lines += static_cast<u64>(std::ranges::count(part, '\n'));
                text += part;
                at += part.size();
            }
            if (overtaken()) return;
        } else {
            FILE* fp = std::fopen(a.path.c_str(), "rb");
            if (!fp) {
                g->note = "Not read: " + std::string(std::strerror(errno));
                return publish(std::move(g));
            }
            char buf[65536];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, fp)) > 0;) {
                lines += static_cast<u64>(std::count(buf, buf + n, '\n'));
                text.append(buf, n);
                if (lines > want_lines || text.size() >= kPreviewReadMost) break;
            }
            std::fclose(fp);
        }
        if (std::memchr(text.data(), 0, std::min<size_t>(text.size(), 8192))) {
            g->note = "A binary file";
            return publish(std::move(g));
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
                return publish(std::move(g));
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
        publish(std::make_shared<Got>(*g));
        // Then its colours, by its grammar (the first time a language is
        // used, waiting for its query: the plain lines are on show meanwhile).
        if (!a.colour || text.empty() || overtaken()) return;
        const size_t nl = text.find('\n');
        const std::string lang = Syntax::language_for(a.path, std::string_view(text).substr(0, std::min(nl, size_t{200})), a.grammars);
        if (lang.empty()) return;
        const size_t upto = spans.empty() ? 0 : spans.back().second;
        size_t start = 0;  // (a line far into a big file: coloured from a little above what is shown)
        if (upto > kPreviewColourMost) {
            start = text.rfind('\n', from > 4096 ? from - 4096 : 0);
            start = start == std::string::npos ? 0 : start + 1;
        }
        std::vector<u8> styles;
        if (!Syntax::highlight_text(lang, std::string_view(text).substr(start, upto - start), a.syntax, &styles, &g->names) || overtaken()) return;
        for (const auto& [b, e] : spans) {
            std::vector<u8> one(std::min<size_t>(e - b, 1000), 0);
            for (size_t k = 0; k < one.size(); ++k)
                if (b + k >= start && b + k - start < styles.size()) one[k] = styles[b + k - start];
            g->styles.push_back(std::move(one));
        }
        g->coloured = true;
        publish(std::move(g));
    }
};

// How far apart two colours are to the eye: WCAG's contrast ratio, 1 to 21.
float contrast(const float* a, const float* b) {
    auto lum = [](const float* c) {
        auto lin = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * lin(c[0]) + 0.7152f * lin(c[1]) + 0.0722f * lin(c[2]);
    };
    const float x = lum(a), y = lum(b);
    return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f);
}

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
    while (!t.empty() && t.back() == ':') t.remove_suffix(1);  // (the number is on its way)
    if (const size_t a = t.rfind(':'); a != std::string_view::npos && number(t.substr(a + 1), line)) {
        t = t.substr(0, a);
        if (const size_t b = t.rfind(':'); b != std::string_view::npos && number(t.substr(b + 1), col)) {
            std::swap(*line, *col);  // (the last number was the column)
            t = t.substr(0, b);
        }
    }
    name->assign(t);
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

std::string home_dir() {
    const char* h = SDL_getenv("HOME");
    std::string s = h ? h : "";
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

// A path as it is shown: "~" for the home folder.
std::string tilde(const std::string& path) {
    const std::string h = home_dir();
    if (!h.empty() && (path == h || path.starts_with(h + "/"))) return "~" + path.substr(h.size());
    return path;
}

// A path as it is typed, in full: "~" is the home folder, and one that does
// not start at the root starts at `base`.
// On another machine ("ssh://host/path", or anything typed while the
// working directory is on one), "~" is the home folder there, once the
// connection has said where that is.
std::string in_full(std::string_view typed, const std::string& base) {
    // ("ssh://" or "docker://" typed after the folder the box starts in begins again there.)
    if (const size_t at = typed.rfind("ssh://"); at != std::string_view::npos) typed.remove_prefix(at);
    for (const char* scheme : {"docker://", "podman://", "k8s://"})
        if (const size_t at = typed.rfind(scheme); at != std::string_view::npos) typed.remove_prefix(at);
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

struct App::Find {
    int mode = kFindNames;
    std::string typed;
    u32 sel = 0, top = 0;
    int hover = -1;

    // Names and text: the worker, the folder it looks under, the search
    // last asked for and the answer on show.
    std::unique_ptr<Finder> engine;  // made when the box is first opened: it has a thread of its own
    std::string root;
    u64 serial = 0;
    std::shared_ptr<const FindResults> shown;
    // The folder is read again only when it may have changed: another one,
    // other settings, the window came back to the front, or the last reading
    // is a while old. Until then the list there is is searched at once.
    u64 walked_ns = 0;
    bool stale = true;
    FinderOptions walked_opt;
    const FileIndex* unlisted = nullptr;  // (another machine's that could not be listed, and has been asked for again)

    // A path: the folder typed so far (in full, with its slash), what is
    // in it, and of that what the rest of what is typed matches.
    struct Entry {
        enum : u8 { kPlain, kHere, kParent, kNew };
        std::string name;
        bool dir = false;
        u8 kind = kPlain;
        int score = 0;
        u32 index = 0;  // kFindPick: which of the items
    };
    std::string dir, leaf, listed;
    std::vector<Entry> listing, entries;
    u64 save_doc = 0;       // kFindSave: the document a name is wanted for
    std::string copy_from;  // kFindSave: or the file a copy of is to be saved (on another machine, or this one from one)
    bool any_name = false;  // kFindOpen with chose: a name not there is an answer too (where to write: Save the memory shown to)
    bool copy_here = false;  // (that copy on this machine: what is typed is this machine's path)

    // A script's picker (kFindPick) or line to type (kFindInput): what it
    // offers, and the word that says what it is for.
    std::vector<std::string> items;
    std::string prompt;
    std::string question;  // (a list of blit's own: what it asks, in the footer: find_ask_footer)
    bool question_warns = false;  // (or what went wrong getting its rows)
    bool script() const { return mode == kFindPick || mode == kFindInput; }
    // ssh's question (kFindAsk): which, from where, whether it is hidden as
    // typed, and the box that was open before it (to open again after).
    u64 ask_id = 0;
    std::string ask_host;
    // A program's question (git's, ssh's, sudo's, through the askpass), not
    // ssh's connecting; a key's passphrase may be kept in the keychain
    // (Tab), and whether it is to be.
    bool ask_program = false, ask_keep = false, ask_keeping = false;
    // Asked for by blit itself (the Profile tab): what is chosen or typed
    // goes here instead of being opened (a path) or to a script (a line).
    std::function<void(const std::string&)> chose;
    std::function<void(int)> chose_item;  // (a list of blit's own, kFindPick: which of the items)
    std::function<void(std::vector<int>)> chose_marked;  // (one whose rows Tab marks: find_on_mark)
    std::set<u32> marked;                                 // (and the items marked)
    // The last finder shut ("Reopen the last finder"): its kind, what was
    // typed and the row it was on; a list of blit's own with its rows and
    // what choosing one does (one whose rows come as it is typed asks again).
    struct Last {
        int mode = -1;
        std::string typed, prompt;
        u32 sel = 0, top = 0;
        std::vector<std::string> items, notes;
        std::vector<bool> heads;
        std::function<void(int)> chose_item;
        std::function<void(const std::string&)> typed_changed;
        bool as_given = false;
    };
    Last resume;
    std::function<void(const std::string&)> typed_changed;  // (one whose rows come as it is typed: find_live_items)
    bool as_given = false;  // (and its rows shown as they come, in their order: find_live_rows)
    std::string waiting;    // (a list whose rows are on their way: what its empty box says meanwhile, find_wait)
    std::function<void(const std::string&)> on_tab;  // (a line to type whose Tab completes it: find_on_tab)
    std::function<void(const std::string&)> chose_typed;  // (a list of blit's own that takes what is typed when no row has it: find_take_typed)
    std::string typed_asked;
    // A list of blit's own whose rows are tried out as the choice moves
    // (find_preview_item): the row last tried, and what Esc puts back.
    std::function<void(int)> moved;
    std::function<void()> cancelled;
    // A list that is a tree (find_on_side): Right and Left on a row, with
    // nothing typed, open it a level or close it. True: it was.
    std::function<bool(int, bool)> on_side;
    int moved_at = -1;
    u64 into_pane = 0;  // Go to file for a split just made (find_for_split): what is chosen opens there
    // The command search (kFindCommand): each command's keys and what is
    // searched (its name and its keys, in words), and whether the next keys
    // pressed are to be looked up rather than acted on.
    std::vector<std::string> item_keys, item_search, item_syms;  // (item_syms: the keys as the box shows them, ⇧⌘P)
    std::vector<u32> item_ids;
    bool capture = false, chord_query = false;  // (and whether what is typed is keys pressed)
    std::string chord_note;  // (keys looked up that are not the editor's in the tab in front: whose, and the command's key that works)
    bool drop_text = false;  // (the text a key looked up brings is not typed too)
    bool drop_option = false;  // (nor the character Option and a letter types, after a toggle: "®")
    bool secret = false;
    int back_mode = -1;
    std::string back_typed;
    bool path() const { return mode == kFindOpen || mode == kFindSave || mode == kFindFolder; }

    // Go to file with nothing typed: the files open (the one in front
    // last), then those opened lately, each kind under its heading. What is
    // looked for is what is typed without the line (and column) on its end.
    struct Near {
        enum : u8 { kFile, kSymbol, kCommand, kSetting, kNote };
        std::string heading;  // a heading's words; empty: a row (kNote: why a kind is missing, never chosen either)
        std::string full, name, folder;  // (Search everywhere's other kinds: the name, and in folder what it is)
        u8 kind = kFile;
        u32 index = 0;  // (a symbol's or a command's)
        u32 pin = 0;    // (a pinned file: its number, from 1)
    };
    std::vector<Near> near;
    // Search everywhere (kFindAll): its rows are near, each kind under its
    // heading; the settings that have what is typed (the commands are in
    // entries), and whether a key has moved the choice off the first row.
    std::vector<Entry> settings_found;
    bool moved_all = false;
    std::string query;
    u64 go_line = 0, go_col = 0;  // (from 1; 0: none)
    bool nearby() const { return mode == kFindNames && query.empty() && !go_line && typed != ":" && !near.empty(); }
    bool line_only() const { return mode == kFindNames && query.empty() && (go_line || typed == ":"); }  // (":" alone: the status bar's Ln, Col)
    bool everywhere() const { return mode == kFindAll; }
    bool sections() const { return nearby() || everywhere(); }  // (the rows are near's, under headings)
    bool heading(size_t i) const {
        if (sections()) return i < near.size() && !near[i].heading.empty();
        return mode == kFindPick && i < entries.size() && entries[i].index < item_heads.size() && item_heads[entries[i].index];
    }
    // A list of blit's own: which items are headings (find_headings), what
    // Option and a key do there (find_on_alt), and the part of what is typed
    // its rows are matched with (find_filter_by).
    std::vector<bool> item_heads;
    std::function<bool(SDL_Keycode)> on_alt;
    std::function<std::string(const std::string&)> filter_by;

    bool beside = false;  // what is chosen opens in the split to the right (Cmd+Enter)
    bool all = false;     // what is typed is selected: typing replaces it

    // Finding in the file in front (kFindFile), and replacing there and in
    // files (kFindText): the toggles (kept from one opening to the next),
    // the second field, and what is typed read as a pattern.
    bool regex = false, exact = false;
    bool word = false;       // whole words only (Option+W)
    bool keep_case = false;  // replacing: what replaces a match takes its case (Option+P: foo to bar, Foo to Bar, FOO to BAR)
    // Search in files: which files. The globs in a third field, In files
    // (Option+G shows it: "*.cpp src/ !test/"), the scope (Option+S: every
    // file, the changed ones, the open ones, a folder) and vendored code
    // left out (Option+V); each kept from one search to the next.
    bool globs_on = false, in_globs = false, globs_all = false;
    std::string globs;
    int scope = kScopeAll;
    std::string scope_folder;  // (kScopeFolder: from the folder searched, with its slash)
    bool vendor_out = false;
    std::string scope_note;    // (why the scope has no files: not a git repository)
    // (The changed or open files as last listed, and the open files' texts:
    // the same lists kept while nothing in them changes, so that a search
    // typed onto another is still narrowed to the files that one found.)
    std::shared_ptr<const std::vector<std::string>> scope_only;
    std::shared_ptr<const std::vector<std::pair<std::string, std::string>>> scope_texts;
    std::string scope_texts_key;
    u32 keep_case_col = 0;   // where "Ab" is drawn in the Replace with row (0: not drawn)
    bool replacing = false;  // "Replace with" is there
    bool in_with = false;    // and has the keyboard
    std::string with;
    bool with_all = false;   // what is in it is selected
    Vim::Pattern pattern;    // what is typed, read (kFindFile; kFindText's lines lit and previewed)
    u64 file_doc = 0, file_from = 0;  // kFindFile: the document, and where its cursor was when the box opened
    // The match on show, selected in the document, and the text it was found in.
    RegexMatch cur{};
    u64 cur_rev = ~0ull;
    bool cur_ok = false;
    // Where the matches in the file start ("3 of 12"), for the text and pattern they were counted for.
    std::vector<u64> starts;
    bool starts_capped = false, counted = false;
    u64 starts_key = 0;
    Vim::Pattern last_file;  // what kFindFile looked for last (Cmd+G with the box shut)
    // Finding in a terminal (kFindFile with its tab in front): its stored
    // lines as they were at the last key typed in the box, searched in
    // place of a file's text (taken again, as keys are typed, only if they
    // have changed); a count that goes up each time they are; and where
    // each match counted ends, to light them.
    TermLines term;
    Buffer term_text;
    u64 term_rev = 0;
    std::vector<u64> ends;
    // Replacing in files: the question asked first.
    bool asking = false;
    u64 ask_hits = 0, ask_files = 0;
    u32 toggle_col = 0;  // where ".*" is drawn in the field ("Aa" three columns on, "W" six)
    u32 fields() const { return 1 + (replacing && (mode == kFindText || mode == kFindFile) ? 1 : 0) + (globs_shown() ? 1 : 0); }
    bool globs_shown() const { return mode == kFindText && (globs_on || !globs.empty()); }
    u32 globs_row() const { return fields() - 1; }
    bool file() const { return mode == kFindFile; }
    // Search in files: what was last searched for (it is there again the
    // next time), and the hits last shown, to go through without the box
    // (find_step): which of them was last gone to (-1: none yet).
    std::string last_text;
    std::shared_ptr<const FindResults> last;
    i64 last_at = -1;
    void keep_hits() {  // (the hits on show, as the box shuts or turns to something else: from the first, unless one was chosen)
        if (mode != kFindText || !shown || !shown->text || shown->hits.empty() || shown == last) return;
        last = shown;
        last_at = -1;
        last_pattern = pattern;  // (and what replaces them: a results tab's replace)
        last_with = with;
        last_replacing = replacing;
        last_regex = regex;
    }
    Vim::Pattern last_pattern;
    std::string last_with;
    std::string where_text() const;  // (Search in files: where it looks, for the footer)
    bool last_replacing = false, last_regex = false;

    // The preview of the chosen row's file (FindPreview): its reader, what
    // was last asked of it and what it gave, and the palette's inks for
    // its syntax colours (by style; 0: plain).
    std::shared_ptr<FindPreview> preview;
    std::shared_ptr<const FindPreview::Got> pv;
    u64 pv_serial = 0;
    std::string pv_path;
    i64 pv_line = -2;
    std::string pv_note;  // (no file to read: why, in place of its lines)
    std::vector<u8> pv_ink;
    float pv_rgb[kPreviewInks][4] = {};
    const FindPreview::Got* pv_inked = nullptr;
    u64 pv_theme = ~0ull;
    u32 list_cols = 0;  // the rows' columns, with a preview beside them (0: the box's)
    std::vector<u16> code_from;  // (each row's: where what is in the code font starts, Popup::code_from)
    u32 pv_rows = 0;    // the preview's rows (beside: the list's; under it, its own)
    bool pv_beside = false;

    // The cells, and what they were made from.
    TextBox box;
    SDL_Rect rect{};
    u32 list_rows = 0;
    u64 state = 1, drawn = 0;
    u32 drawn_font = ~0u, drawn_cap = 0, drawn_rows = 0;
    u32 seen_cols = 0;  // the widest it has needed since it opened: it grows to fit, and does not shrink back and forth as rows come and go
    float tones[8][4] = {};
    float palette[32][4] = {};  // the theme's inks, the chosen row's muted (kInkChosenMuted) and the swatches' (kInkSwatch on)
    u64 palette_gen = ~0ull;    // the theme they were made from
    // A list of blit's own with a colour before each row (find_swatches):
    // each item's swatch, as an ink (0: none), and the colours of those inks.
    std::vector<u8> swatch;
    std::vector<std::string> item_notes;  // (a list of blit's own, find_notes: a muted word at the right of each row, where a command's keys go)
    float swatch_rgb[kSwatchInks][4] = {};
    void touch() { ++state; }

    size_t count() const {
        if (mode == kFindFile) return 0;
        if (sections()) return near.size();
        if (line_only()) return 0;
        if (mode == kFindNames || mode == kFindText) return shown ? shown->hits.size() : 0;
        return entries.size();
    }

    // (Find is the App's, and can reach what the App keeps to itself.)
    static void preview_ask(App& a);
    static void list_near(App& a);
    static void build_all(App& a);
    static void load_commands(App& a);
    static void go(App& a, u64 line, u64 col);
    static bool open_beside(App& a, const std::string& path);
    static bool open_in(App& a, Pane* dest, const std::string& path, bool drop_blank);
    static void tried(App& a);
    static void say(App& a, const std::string& text);
    // Finding and replacing in the file (kFindFile).
    static void file_query(App& a);
    static bool file_go(App& a, u64 from, bool forward, bool at_from);
    static void file_select(App& a, const RegexMatch& m);
    static void file_count(App& a);
    static void file_replace(App& a, bool all);
    static const Buffer& text_of(App& a);  // what is searched: the file's text, or the terminal's lines
    static u64 from_of(App& a);  // where a step goes on from with no match chosen: the cursor
    static void term_take(App& a, u64* from);
    static void term_let_go(App& a);
    // Replacing in files: the question, then the work.
    static void files_ask(App& a);
    static void files_replace(App& a);
    static FindScope scope_of(App& a);  // the files Search in files looks in
    static Vim::Pattern pattern_of(const Find& f);  // what is typed, read as a pattern with the toggles
};

Vim::Pattern App::Find::pattern_of(const Find& f) {
    Vim::Pattern p = Vim::make_pattern(f.typed, f.regex, f.exact, f.word);
    p.keep_case = f.keep_case;
    return p;
}

std::string App::Find::where_text() const {
    std::string w = tilde(root);
    if (scope == kScopeFolder && !scope_folder.empty()) w += "/" + scope_folder.substr(0, scope_folder.size() - 1);
    if (scope == kScopeChanged) w = "Changed files in " + w;
    else if (scope == kScopeOpen) w = "Open files in " + w;
    if (vendor_out) w += ", vendored code left out";
    if (!scope_note.empty()) w += " (" + scope_note + ")";
    return w;
}

// The files Search in files looks in: the globs typed, the scope, and
// vendored code (App::vendor_globs, and files that say they were
// generated) left out if asked.
FindScope App::Find::scope_of(App& a) {
    Find& f = *a.find_;
    FindScope sc;
    FindScope::parse(f.globs, &sc.include, &sc.exclude);
    f.scope_note.clear();
    if (f.vendor_out) {
        for (const std::string& g : a.cfg_.vendor_globs) sc.exclude.push_back(g);
        sc.skip_generated = true;
    }
    const std::string base = f.root + "/";
    auto keep_only = [&](std::vector<std::string> rels) {  // (the same list as before: the same pointer)
        std::sort(rels.begin(), rels.end());
        if (!f.scope_only || *f.scope_only != rels) f.scope_only = std::make_shared<const std::vector<std::string>>(std::move(rels));
        sc.only = f.scope_only;
    };
    if (f.scope == kScopeFolder && !f.scope_folder.empty()) sc.folder = f.scope_folder;
    if (f.scope == kScopeChanged) {
        std::vector<std::string> rels;
        if (const GitStatus* st = a.git().status_known()) {
            for (const GitEntry& e : st->entries) {
                const std::string full = st->root + "/" + e.path;
                if (full.starts_with(base)) rels.push_back(full.substr(base.size()));
            }
        } else {
            f.scope_note = a.cfg_.git ? "not a git repository, or git has not answered yet" : "git is off";
        }
        keep_only(std::move(rels));
    } else if (f.scope == kScopeOpen) {
        // The files open (in any split) under the folder; one with changes
        // not saved is searched as it is in its tab.
        std::vector<std::string> rels;
        std::vector<std::pair<std::string, std::string>> texts;
        std::string key;
        for (const std::unique_ptr<Pane>& p : a.panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) {
                if (d->ed.path.empty() || !d->title.empty() || d->loading) continue;
                const std::string full = full_path(d->ed.path);
                if (!full.starts_with(base)) continue;
                std::string rel = full.substr(base.size());
                if (std::ranges::find(rels, rel) != rels.end()) continue;
                rels.push_back(rel);
                if (d->ed.modified() && d->ed.buf.size() <= f.walked_opt.max_file_bytes) {
                    key += std::to_string(d->id) + ":" + std::to_string(d->ed.revision()) + ",";
                    texts.emplace_back(std::move(rel), d->ed.buf.text(0, d->ed.buf.size()));
                }
            }
        keep_only(std::move(rels));
        if (key != f.scope_texts_key || !f.scope_texts) {
            f.scope_texts_key = key;
            f.scope_texts = std::make_shared<const std::vector<std::pair<std::string, std::string>>>(std::move(texts));
        }
        if (!f.scope_texts->empty()) sc.texts = f.scope_texts;
    }
    return sc;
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
            e.folder = tilde(dir);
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
    std::string path;
    i64 line = -1;
    if (f.sections()) {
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
    if (!f.preview) f.preview = std::make_shared<FindPreview>();
    FindPreview::Ask ask;
    ask.serial = ++f.pv_serial;
    ask.path = path;
    ask.line = line;
    ask.rows = std::max<u32>(f.pv_rows, 1);
    ask.colour = a.cfg_.syntax;
    ask.syntax.parser_dirs = a.cfg_.parser_dirs;
    ask.syntax.query_dirs = a.cfg_.query_dirs;
    ask.syntax.parsers = grammar_parsers(grammar_list(a.cfg_.grammars));
    ask.syntax.max_bytes = kPreviewColourMost * 2;
    ask.grammars = a.cfg_.grammars;
    f.preview->ask(std::move(ask));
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
    panel_front(d.ed.path.empty() || !d.title.empty() ? std::string() : full_path(d.ed.path));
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

// A command run from the command search (or Search everywhere): first of
// those an empty command search lists. The last twenty are kept.
void App::command_used(const std::string& title) {
    if (title.empty()) return;
    std::erase(recent_commands_, title);
    recent_commands_.insert(recent_commands_.begin(), title);
    if (recent_commands_.size() > 20) recent_commands_.resize(20);
    if (const std::string file = kept_file("commands"); !file.empty()) {
        std::string out;
        for (const std::string& t : recent_commands_) out += t + "\n";
        if (const size_t slash = file.find_last_of('/'); slash != std::string::npos) SDL_CreateDirectory(file.substr(0, slash).c_str());
        std::string err;
        (void)fs_write(file, out, &err);  // (beside it, then in its place)
    }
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
    a.dirty_ = true;
}

void App::show_place(u64 line, u64 col) { Find::go(*this, line, col); }

// Opens a file in the split to the right of the one with the keyboard (a
// new one if there is none there), which gets the keyboard; a file
// another split shows is shown there too.
bool App::Find::open_beside(App& a, const std::string& path) {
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

// A word on the bottom line: Vim's, with its modes on; else a message box.
void App::Find::say(App& a, const std::string& text) {
    if (a.cfg_.modal) a.vim_->say(text);
    else a.notify(text);
    a.dirty_ = true;
}

// ---------------------------------------------------------------- finding and replacing in the file

// What is typed has changed: read it, and the first match from where the
// cursor was when the box opened is chosen (round the end if need be).
void App::Find::file_query(App& a) {
    Find& f = *a.find_;
    f.pattern = pattern_of(f);
    f.cur_ok = false;
    // (In a terminal, the nearest above the bottom of the view: its newest lines are there.)
    if (a.pane_->doc->id == f.file_doc && !f.pattern.empty() && !f.pattern.bad()) file_go(a, f.file_from, !a.pane_->doc->term, true);
    file_count(a);
    f.touch();
    a.dirty_ = true;
}

// The next match after `from` (or at it, with at_from), or the one before
// it, chosen; false if there is none.
bool App::Find::file_go(App& a, u64 from, bool forward, bool at_from) {
    Find& f = *a.find_;
    Doc& d = *a.pane_->doc;
    if (d.id != f.file_doc || f.pattern.empty() || f.pattern.bad()) return false;
    if (d.term) term_take(a, &from);
    RegexMatch m;
    const u64 after = at_from ? (from == 0 ? ~0ull : from - 1) : from;
    if (Vim::find(text_of(a), f.pattern, forward ? after : from, forward, true, nullptr, ~0ull, &m) == ~0ull) {
        f.cur_ok = false;
        f.touch();
        return false;
    }
    file_select(a, m);
    return true;
}

// A match, selected in the document (with modes, as Visual mode would
// select it), and shown.
void App::Find::file_select(App& a, const RegexMatch& m) {
    Find& f = *a.find_;
    if (a.pane_->doc->term) {  // (a terminal's: its view goes to the match's row, lit as what is selected)
        f.cur = m;
        f.cur_rev = f.term_rev;
        f.cur_ok = true;
        const auto row = std::upper_bound(f.term.rows.begin(), f.term.rows.end(), m.start) - f.term.rows.begin();
        a.terms().view_line(*a.pane_->doc, f.term.first + static_cast<u64>(std::max<i64>(row - 1, 0)));
        f.touch();
        a.dirty_ = true;
        return;
    }
    Editor& ed = a.pane_->doc->ed;
    f.cur = m;
    f.cur_rev = ed.revision();
    f.cur_ok = true;
    ed.move_to(m.start, false);
    if (m.end > m.start) ed.move_to(m.end, true);
    if (a.cfg_.modal) a.vim_mouse();
    a.pane_->cache_rev = ~0ull;
    a.scroll_to_cursor();
    f.touch();
    a.dirty_ = true;
}

// Where every match in the file starts, for "3 of 12": counted again only
// when the text or the pattern has changed (and not in a very large file).
void App::Find::file_count(App& a) {
    Find& f = *a.find_;
    const Doc& d = *a.pane_->doc;
    u64 key = 1469598103934665603ull;
    auto mix = [&](u64 v) { key = (key ^ v) * 1099511628211ull; };
    mix(d.id);
    mix(d.ed.revision());
    mix(d.term ? f.term_rev : 0);
    mix(std::hash<std::string>{}(f.pattern.text));
    mix(reinterpret_cast<u64>(f.pattern.re.get()));
    mix((f.pattern.ignore_case ? 1u : 0u) | (f.pattern.word ? 2u : 0u));
    if (key == f.starts_key) return;
    f.starts_key = key;
    f.starts.clear();
    f.ends.clear();
    f.starts_capped = false;
    const Buffer& text = text_of(a);
    f.counted = d.id == f.file_doc && !f.pattern.empty() && !f.pattern.bad() && text.size() <= (f.pattern.re ? kCountBytesRegex : kCountBytes);
    if (!f.counted) return;
    Vim::each_whole(text, f.pattern, 0, text.size() + 1, false, [&](const RegexMatch& m) {
        f.starts.push_back(m.start);
        if (d.term) f.ends.push_back(m.end);
        f.starts_capped = f.starts.size() >= kMostCounted;
        return !f.starts_capped;
    });
}

const Buffer& App::Find::text_of(App& a) { return a.pane_->doc->term ? a.find_->term_text : a.pane_->doc->ed.buf; }

u64 App::Find::from_of(App& a) { return a.pane_->doc->term ? a.find_->file_from : a.pane_->doc->ed.cursor(); }

// The terminal's lines taken again, if they have changed: the match chosen,
// where the box opened and `from` are moved to where their rows are now
// (a row gone: the top; the view's width changed: the bottom).
void App::Find::term_take(App& a, u64* from) {
    Find& f = *a.find_;
    std::vector<u64> rows = std::move(f.term.rows);
    const u64 first = f.term.first;
    const u32 cols = f.term.cols;
    const bool alt = f.term.alt;
    if (!a.terms().lines(*a.pane_->doc, &f.term)) {
        f.term.rows = std::move(rows);
        return;
    }
    f.term_text.load_view(f.term.text.data(), f.term.text.size());
    ++f.term_rev;
    const bool same = cols == f.term.cols && alt == f.term.alt;
    auto moved = [&](u64 at) -> u64 {
        if (!same || rows.empty()) return f.term.text.size();
        const size_t i = static_cast<size_t>(std::upper_bound(rows.begin(), rows.end(), at) - rows.begin()) - 1;  // (rows[0] is 0)
        const u64 line = first + i;
        if (line < f.term.first) return 0;
        const u64 j = line - f.term.first;
        if (j >= f.term.rows.size()) return f.term.text.size();
        const u64 end = j + 1 < f.term.rows.size() ? f.term.rows[j + 1] : f.term.text.size();
        return std::min(f.term.rows[j] + (at - rows[i]), end);
    };
    if (f.cur_ok) {
        const u64 len = f.cur.end - f.cur.start;
        f.cur.start = moved(f.cur.start);
        f.cur.end = std::min<u64>(f.cur.start + len, f.term.text.size());
        f.cur_ok = same;
    }
    f.file_from = moved(f.file_from);
    if (from) *from = moved(*from);
}

// The box no longer finds in a terminal: its view is back on the screen,
// live, and its lines are let go of.
void App::Find::term_let_go(App& a) {
    Find& f = *a.find_;
    if (f.term.gen == ~0ull) return;
    if (const Doc* d = a.find_doc(f.file_doc)) a.terms().view_line(*d, ~0ull);
    f.term = {};
    f.term_text.load_view(nullptr, 0);
    f.ends.clear();
    f.starts_key = 0;
}

// Enter with "Replace with" there: the match chosen becomes what is typed
// there (by :s's rules, with regular expressions on: \1, &, \n), and the
// next is chosen; if none was chosen (or the text has changed since), the
// next is chosen first. Cmd+Enter: all of them, in one undo step.
void App::Find::file_replace(App& a, bool all) {
    Find& f = *a.find_;
    Doc& d = *a.pane_->doc;
    Editor& ed = d.ed;
    if (d.id != f.file_doc || f.pattern.empty() || f.pattern.bad()) return;
    if (d.read_only) {
        say(a, "This tab is for reading: nothing is replaced");
        return;
    }
    if (all) {
        const u64 n = Vim::replace_all(ed, f.pattern, f.with, f.regex, 0, ed.buf.size() + 1);
        f.cur_ok = false;
        if (a.cfg_.modal) a.vim_mouse();
        a.pane_->cache_rev = ~0ull;
        a.scroll_to_cursor();
        file_count(a);
        f.touch();
        say(a, n == 0 ? std::string("Nothing to replace") : "Replaced " + std::to_string(n) + (n == 1 ? " match" : " matches"));
        return;
    }
    if (!f.cur_ok || f.cur_rev != ed.revision()) {
        file_go(a, ed.has_selection() ? ed.sel_min() : ed.cursor(), true, true);
        file_count(a);
        return;
    }
    std::string out;
    Vim::replacement(f.cur, f.with, f.regex, [&](u64 x, u64 y) { return ed.buf.text(x, y > x ? y - x : 0); }, &out);
    if (f.keep_case) Vim::match_case(ed.buf.text(f.cur.start, f.cur.end - f.cur.start), &out);
    const u64 at = f.cur.start, was_end = f.cur.end;
    ed.replace(at, was_end, out);
    // On from after what was put in (one of nothing in place of nothing: from the next character).
    u64 next = at + out.size();
    if (out.empty() && was_end == at) next = ed.next_char(next);
    f.cur_ok = false;
    if (!file_go(a, next, true, true)) {
        ed.move_to(at + out.size(), false);
        if (a.cfg_.modal) a.vim_mouse();
        a.scroll_to_cursor();
    }
    a.pane_->cache_rev = ~0ull;
    file_count(a);
    f.touch();
    a.dirty_ = true;
}

// ---------------------------------------------------------------- replacing in files

// Cmd+Enter with "Replace with" there: how many there are to replace, asked
// about first, in the box.
void App::Find::files_ask(App& a) {
    Find& f = *a.find_;
    if (f.pattern.empty() || f.pattern.bad() || !a.find_current(400) || !f.shown) return;
    const FindResults& r = *f.shown;
    if (r.searching) return say(a, "Still searching: replace when it has finished");
    if (r.capped) return say(a, "More than " + std::to_string(Finder::kMaxLines) + " lines have it: narrow the search to replace");
    u64 hits = 0;
    for (const FindHit& h : r.hits) hits += h.count;
    if (hits == 0) return say(a, "Nothing to replace");
    f.asking = true;
    f.ask_hits = hits;
    f.ask_files = r.files_hit;
    f.touch();
    a.dirty_ = true;
}

// Every hit replaced. A file open in a tab is changed there (one undo step)
// and saved, unless it had changes of its own, which are not written for
// it (the bottom line names it); any other is read, changed and written,
// here or on another machine, what it had kept: "Undo the last change to
// files" puts every one of them back.
void App::Find::files_replace(App& a) {
    Find& f = *a.find_;
    f.asking = false;
    const std::shared_ptr<const FindResults> r = f.shown;
    if (!r || !r->index || f.pattern.empty() || f.pattern.bad()) return;
    std::vector<u32> files;
    for (const FindHit& h : r->hits)
        if (files.empty() || files.back() != h.file) files.push_back(h.file);
    const Vim::Pattern p = f.pattern;
    const std::string with = f.with;
    const bool rules = f.regex;
    const u64 most = f.walked_opt.max_file_bytes;
    u64 hits = 0, changed = 0;
    std::vector<std::string> failed;
    std::vector<u64> clean, dirty;  // (the open files changed: saved after, unless they had changes of their own)
    FilesUndo undo{"the replace in files", {}, {}};
    std::vector<u64> counts;  // (the hits in each of undo.files)
    for (const u32 i : files) {
        const std::string rel(r->index->path(i));
        const std::string full = index_path(*r->index, rel);
        Pane* where = nullptr;
        size_t at = 0;
        u64 n = 0;
        if (a.find_open(full_path(full), &where, &at)) {
            Doc& d = *where->docs[at];
            if (d.read_only || d.loading) {
                failed.push_back(rel + (d.read_only ? " (read only)" : " (still loading)"));
                continue;
            }
            const bool had_changes = d.ed.modified();
            const u64 before = d.ed.save_point();
            n = Vim::replace_all(d.ed, p, with, rules, 0, d.ed.buf.size() + 1);
            where->cache_rev = ~0ull;
            if (n) {
                (had_changes ? dirty : clean).push_back(d.id);
                undo.open.push_back({d.id, before, d.ed.save_point(), !had_changes});
            }
        } else {
            std::string text;
            if (!fs_read(full, &text, most + 1) || text.size() > most) {
                failed.push_back(rel + (text.size() > most ? " (too large)" : " (cannot be read)"));
                continue;
            }
            std::string out = Vim::replace_text(text, p, with, rules, &n);
            if (n) {
                undo.files.push_back({full, std::move(text), std::move(out)});
                counts.push_back(n);
            }
            continue;
        }
        hits += n;
        changed += n ? 1 : 0;
    }
    {
        std::vector<FilesUndo::File> want = undo.files;
        std::vector<std::string> unwritten;
        a.files_write(undo.files, false, &unwritten);
        for (size_t k = 0, w = 0; k < want.size(); ++k) {  // (the hits of those written counted)
            if (w < undo.files.size() && undo.files[w].path == want[k].path) {
                hits += counts[k];
                ++changed;
                ++w;
            }
        }
        for (std::string& u : unwritten) failed.push_back(std::move(u));
    }
    a.find_close(true);
    const std::string unsaved = a.save_changed(clean, dirty);
    for (FilesUndo::Open& o : undo.open)
        if (o.saved && a.find_doc(o.doc) && a.find_doc(o.doc)->ed.modified()) o.saved = false;  // (not saved after all: a question, a failure)
    if (!undo.files.empty() || !undo.open.empty()) a.files_undo_ = std::move(undo);
    if (a.cfg_.modal) a.vim_attach();
    say(a, "Replaced " + std::to_string(hits) + (hits == 1 ? " hit in " : " hits in ") + std::to_string(changed) + (changed == 1 ? " file" : " files") +
               (failed.empty() ? std::string() : "; not in " + std::to_string(failed.size()) + (failed.size() == 1 ? " file: " : " files: ") + files_said(failed)) + unsaved);
}

std::string App::files_said(const std::vector<std::string>& names) {
    std::string out;
    const size_t shown = std::min<size_t>(names.size(), 5);
    for (size_t i = 0; i < shown; ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    if (names.size() > shown) out += " and " + std::to_string(names.size() - shown) + " more";
    return out;
}

bool App::files_write(std::vector<FilesUndo::File>& files, bool all, std::vector<std::string>* failed) {
    const size_t failed_before = failed->size();
    auto name = [](const std::string& path) { return std::string(base_name(path)); };
    if (all) {
        // (Each looked at first: one that is read-only, or cannot be
        // written, and none is.)
        for (const FilesUndo::File& f : files) {
            if (is_remote(f.path)) continue;
            if (file_read_only(f.path)) failed->push_back(name(f.path) + " (read-only)");
            else if (::access(f.path.c_str(), W_OK) != 0) failed->push_back(name(f.path) + " (" + std::strerror(errno) + ")");
        }
        if (failed->size() != failed_before) {
            files.clear();
            return false;
        }
    }
    std::vector<FilesUndo::File> written;
    for (FilesUndo::File& f : files) {
        std::string err;
        if (fs_write(f.path, f.after, &err)) {
            written.push_back(std::move(f));
            continue;
        }
        failed->push_back(name(f.path) + " (" + err + ")");
        if (all) {  // (those written put back: none changed)
            for (const FilesUndo::File& w : written)
                if (std::string back; !fs_write(w.path, w.before, &back)) failed->push_back(name(w.path) + " not put back (" + back + ")");
            written.clear();
            break;
        }
    }
    files = std::move(written);
    return failed->size() == failed_before;
}

// The last change to many files at once put back: each file not open that
// still has what it was given, its text before written again (read again
// in a tab opened since, as a step undo takes back); each open one taken
// back to its undo state before, if it is still in the one after (and
// saved again if it was saved then). One changed since is let be, and said.
void App::files_undo() {
    FilesUndo u = std::exchange(files_undo_, {});
    if (u.files.empty() && u.open.empty()) return notify("No change to files to undo", 1);
    std::vector<std::string> since, failed;
    std::vector<u64> save;
    size_t done = 0;
    for (const FilesUndo::Open& o : u.open) {
        Doc* d = find_doc(o.doc);
        if (!d) continue;
        if (d->ed.save_point() != o.after || !d->ed.undo_to(o.before)) {
            since.push_back(base_name(d->ed.path));
            continue;
        }
        for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
        if (o.saved) save.push_back(d->id);
        ++done;
    }
    for (const FilesUndo::File& f : u.files) {
        const std::string name(base_name(f.path));
        Pane* where = nullptr;
        size_t at = 0;
        Doc* open = find_open(is_remote(f.path) ? f.path : full_path(f.path), &where, &at) ? where->docs[at].get() : nullptr;
        std::string now, err;
        if (open ? open->ed.modified() || open->ed.buf.size() != f.after.size() || open->ed.buf.text(0, open->ed.buf.size()) != f.after
                 : !fs_read(f.path, &now, f.after.size() + 1) || now != f.after) {
            since.push_back(name);
            continue;
        }
        if (!fs_write(f.path, f.before, &err)) {
            failed.push_back(name + " (" + err + ")");
            continue;
        }
        if (open) {
            reread(*where, *open, &f.before);
            open->disk_stamp = stamp_of(open->ed.path);
        }
        ++done;
    }
    save_docs(save);
    if (cfg_.modal) vim_attach();
    find_stale();
    dirty_ = true;
    std::string said = "Put back " + std::to_string(done) + (done == 1 ? " file" : " files") + " (" + u.what + ")";
    if (!since.empty()) said += "; changed since, so let be: " + files_said(since);
    if (!failed.empty()) said += "; not written: " + files_said(failed);
    notify(said, since.empty() && failed.empty() ? 0 : 1);
}

// Search in files' hits for a results tab (appresults.cpp): those on show
// in the box, else the last shown; with what replaces them, where "Replace
// with" was there.
bool App::find_results(std::vector<ResultHit>* out, std::string* what, ResultReplace* replace) {
    Find& f = *find_;
    const bool open = find_open_ && f.mode == kFindText && f.shown && f.shown->text;
    if (open) find_current(2000);
    const std::shared_ptr<const FindResults> r = open ? f.shown : f.last;
    if (!r || !r->index || r->hits.empty()) return false;
    const Vim::Pattern& p = open ? f.pattern : f.last_pattern;
    const bool replacing = open ? f.replacing : f.last_replacing;
    *what = "Search: " + (open ? f.typed : f.last_text);
    if (replacing && !p.empty() && !p.bad()) {
        replace->pattern = p;
        replace->with = open ? f.with : f.last_with;
        replace->rules = open ? f.regex : f.last_regex;
    }
    for (const FindHit& h : r->hits) {
        ResultHit x;
        x.path = index_path(*r->index, r->index->path(h.file));
        if (!is_remote(x.path)) x.path = full_path(x.path);
        x.line = h.line, x.col = h.col;
        x.text = h.text;
        out->push_back(std::move(x));
    }
    if (open) find_close(false);
    return true;
}

void App::find_file_open(bool replace, const std::string& typed) {
    Find& f = *find_;
    Doc& d = *pane_->doc;
    if (d.term) {  // a terminal's stored lines, as they are now (nothing replaced there: it is the program's)
        if (find_open_ && f.mode == kFindFile && f.file_doc == d.id) return;
        find_open(kFindFile, typed);
        Find::term_take(*this, nullptr);
        f.file_from = f.term.below < f.term.rows.size() ? f.term.rows[f.term.below] : f.term.text.size();
        f.cur_ok = false;
        if (!f.typed.empty()) find_query();
        return;
    }
    if (cfg_.modal) {  // (out of Insert mode and the command line: the match is shown as Visual mode would select it)
        vim_attach();
        if (vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace || vim_->mode() == Vim::kCommand) {
            vim_->keys(d.ed, "<Esc>");
            vim_after(Vim::kHandled);
        }
    }
    if (find_open_ && f.mode == kFindFile && f.file_doc == d.id) {  // open already: "Replace with" comes, with the keyboard
        if (replace && !f.replacing) f.with_all = !f.with.empty();
        f.replacing = f.replacing || replace;
        f.in_with = f.replacing;
        f.touch();
        dirty_ = true;
        return;
    }
    find_open(kFindFile, f.regex ? regex_escape(typed, 0) : typed);
    if (replace) {
        f.replacing = true;
        f.with_all = !f.with.empty();
        f.touch();
    }
}

void App::find_replace_in_files() {
    Find& f = *find_;
    if (find_open_ && f.mode == kFindText) {  // open already: the field comes, or goes
        f.replacing = !f.replacing;
        f.in_with = f.replacing;
        f.with_all = f.replacing && !f.with.empty();
        f.asking = false;
        find_query();
        return;
    }
    find_open(kFindText);
    f.replacing = true;
    f.in_with = !f.typed.empty();  // (the keyboard where something is to be typed first)
    f.with_all = !f.with.empty();
    find_query();
}

void App::find_file_step(int by) {
    Find& f = *find_;
    Doc& d = *pane_->doc;
    Editor& ed = d.ed;
    if (f.last_file.empty() || f.last_file.bad()) {
        notify("Nothing to find yet: " + key_symbols(chord_text(SDLK_F, kPrimaryMod), *font_) + " finds in the file");
        return;
    }
    RegexMatch m;
    if (Vim::find(ed.buf, f.last_file, ed.sel_min(), by > 0, true, nullptr, ~0ull, &m) == ~0ull) {
        notify("No match for '" + f.last_file.text + "'");
        return;
    }
    ed.move_to(m.start, false);
    ed.move_to(m.end, true);
    scroll_to_cursor();
    dirty_ = true;
}

const Vim::Pattern* App::find_highlight() const {
    const Find& f = *find_;
    if (!find_open_ || f.mode != kFindFile || f.file_doc != pane_->doc->id || f.pattern.empty() || f.pattern.bad()) return nullptr;
    return &f.pattern;
}

void App::find_toggle(int which) {
    Find& f = *find_;
    bool& on = which == kToggleRegex ? f.regex : which == kToggleCase ? f.exact : which == kToggleWord ? f.word : which == kToggleKeepCase ? f.keep_case : f.vendor_out;
    on = !on;
    if (find_open_ && (f.mode == kFindFile || f.mode == kFindText)) {
        f.asking = false;
        find_query();
        return;
    }
    switch (which) {
        case kToggleRegex: Find::say(*this, f.regex ? "Regular expressions on, in Find and Search in files" : "Regular expressions off: text is found as it stands"); break;
        case kToggleCase: Find::say(*this, f.exact ? "Match case on, in Find and Search in files" : "Match case off: small letters match either case"); break;
        case kToggleWord: Find::say(*this, f.word ? "Whole words on, in Find and Search in files" : "Whole words off: a match may be part of a word"); break;
        case kToggleKeepCase: Find::say(*this, f.keep_case ? "Replacing keeps each match's case (foo to bar, Foo to Bar, FOO to BAR)" : "Replacing puts in what is typed, as it is typed"); break;
        default: Find::say(*this, f.vendor_out ? "Search in files leaves vendored and generated code out" : "Search in files looks in vendored and generated code too"); break;
    }
}

// Search in files' scope: every file, the changed ones, the open ones, or
// one folder (a path from the folder searched, or a whole path in it). The
// box opens (or searches again) with it.
void App::find_scope(int scope, const std::string& folder) {
    Find& f = *find_;
    f.scope = scope;
    if (scope == kScopeFolder) {
        const std::string* root = panel_root();
        const std::string top = root ? *root : default_workdir();
        std::string rel = folder;
        if (rel.starts_with(top + "/")) rel = rel.substr(top.size() + 1);
        else if (rel == top) rel.clear();
        while (!rel.empty() && rel.back() == '/') rel.pop_back();
        f.scope_folder = rel.empty() ? std::string() : rel + "/";
        if (rel.empty()) f.scope = kScopeAll;
    }
    if (find_open_ && f.mode == kFindText) find_query();
    else find_open(kFindText);
}

// Option+S in Search in files: on to the next scope (a folder only if one
// was chosen).
void App::find_scope_next() {
    Find& f = *find_;
    int next = f.scope + 1;
    if (next == kScopeFolder && f.scope_folder.empty()) next = kScopeAll;
    if (next > kScopeFolder) next = kScopeAll;
    f.scope = next;
    if (find_open_ && f.mode == kFindText) find_query();
    else find_open(kFindText);
}

// Option+G: the In files field, shown with the keyboard (again: back to
// what is typed; with nothing in it, it goes).
void App::find_globs() {
    Find& f = *find_;
    if (!find_open_ || f.mode != kFindText) find_open(kFindText);
    if (f.in_globs) {
        f.in_globs = false;
        f.globs_on = !f.globs.empty();
    } else {
        f.globs_on = true;
        f.in_globs = true;
        f.in_with = false;
        f.globs_all = !f.globs.empty();
    }
    f.touch();
    dirty_ = true;
}

void App::find_create() { find_ = std::make_shared<Find>(); }

void App::find_save_for(u64 doc) { find_->save_doc = doc; }
void App::find_copy_for(const std::string& from, bool here) {
    find_->copy_from = from;
    find_->copy_here = here;
    find_->listed.clear();
    find_query();  // (listed again: what is typed is this machine's path, or the other's)
}

bool App::find_is_open() const { return find_open_; }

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
    if (find_open_ && f.script() && !(mode == f.mode && f.script())) find_close(false);  // (a script's picker is answered "nothing")
    f.chose = nullptr;  // (see find_choose)
    f.chose_item = nullptr;
    f.chose_marked = nullptr;
    f.marked.clear();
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
        f.back_mode = -1;
    }
    lsp().lsp_close(LspFeature::kPopAll);
    if (find_open_) f.keep_hits(), qf_from_search();  // (for F4 to go through, and ]q)
    Find::term_let_go(*this);  // (a terminal's search turned to something else)
    const std::string* root = panel_root();
    const std::string workdir = root ? *root : default_workdir();
    find_open_ = true;
    f.mode = mode;
    f.typed = typed;
    f.sel = f.top = 0;
    f.hover = -1;
    // A line put there to start from (a name to rename, a value to change,
    // a list's choice) is selected: typing replaces it, an arrow key keeps
    // it to type onto. (A path is typed onto: it is where to look.)
    f.all = !typed.empty() && (mode == kFindInput || mode == kFindPick);
    f.beside = false;
    f.replacing = f.in_with = f.with_all = f.asking = false;  // (asked for afterwards, by whoever wants them)
    f.in_globs = f.globs_all = false;
    f.cur_ok = false;
    f.seen_cols = 0;  // (as wide as this purpose needs)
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
        f.starts_key = 0;
    }
    if (mode == kFindNames || mode == kFindText || mode == kFindAll) {
        if (!f.engine) {
            f.engine = std::make_unique<Finder>();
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
        f.typed = tilde(workdir) + "/";  // a path starts in the working directory
    }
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
            if (!l.heads.empty()) find_headings(l.heads);
        }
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

void App::find_ask(const RemoteAsk& a) {
    Find& f = *find_;
    if (find_open_ && f.script()) find_close(false);
    if (find_open_ && f.mode != kFindAsk) {  // (that box comes back when this is answered)
        f.back_mode = f.mode;
        f.back_typed = f.typed;
    }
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
    if (!recent_commands_read_) {  // (the commands run lately, as kept: a name a line, the latest first)
        recent_commands_read_ = true;
        size_t n = 0;
        const std::string file = kept_file("commands");
        if (char* text = file.empty() ? nullptr : static_cast<char*>(SDL_LoadFile(file.c_str(), &n))) {
            std::string_view all(text, n);
            while (!all.empty() && recent_commands_.size() < 20) {
                const size_t nl = all.find('\n');
                if (const std::string_view line = all.substr(0, nl); !line.empty()) recent_commands_.emplace_back(line);
                all = nl == std::string_view::npos ? std::string_view{} : all.substr(nl + 1);
            }
            SDL_free(text);
        }
    }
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
            {"Comment or uncomment the lines", " toggle line comment"},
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
            {"Split to the right", " split editor"},
            {"Close the tab", " close editor"},
            {"Show what this is", " hover"},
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
                if (fuzzy_path_score(terms, name) < 0 || !outside_seen.insert(full).second) continue;
                Near e;
                e.full = full;
                e.name = name;
                e.folder = slash == std::string::npos ? std::string() : full.substr(0, slash);
                f.near.push_back(std::move(e));
            }
        close(from);
        auto matches = [&](std::string_view s) {
            return std::ranges::all_of(terms, [&](const FuzzyTerm& t) { return fuzzy_score(t, s) >= 0; });
        };
        from = section("Symbols");
        const std::vector<std::pair<std::string, std::string>> symbols = a.lsp().lsp_symbol_rows();
        // (The project's own first, in the server's order: a system
        // header's, an SDK's macros, after them.)
        std::vector<u32> order;
        std::vector<int> outside(symbols.size());
        for (u32 i = 0; i < symbols.size(); ++i) {
            if (!matches(symbols[i].first)) continue;  // (the server's answer to what was typed before, until this one's comes)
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
void App::find_choose(int mode, const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> chose, bool onto) {
    Find& f = *find_;
    if (find_open_ && f.script()) find_close(false);
    f.items.clear();
    f.prompt = prompt;
    find_open(mode, typed);
    if (onto) f.all = false;
    f.chose = std::move(chose);
    f.any_name = false;
    if (mode == kFindFolder) find_query();  // (a new folder's name is offered once there is someone to hear it)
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
    f.items = std::move(items);
    f.prompt = prompt;
    f.typed_changed = {};
    find_open(kFindPick, typed);
    f.chose_item = std::move(chose);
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
// (Or, a warning, why its rows are fewer than they would be.)
void App::find_ask_footer(const std::string& question, bool warning) {
    if (!find_open_ || find_->mode != kFindPick) return;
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
void App::find_take_typed(std::function<void(const std::string&)> fn) {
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

bool App::find_waiting(const std::string& prompt) const { return find_open_ && find_->mode == kFindPick && find_->prompt == prompt && !find_->waiting.empty(); }

// A list that is a tree: Right and Left on its rows (find_set_rows gives it
// the rows it has then).
void App::find_on_side(std::function<bool(int, bool)> fn) {
    if (find_open_) find_->on_side = std::move(fn);
}

void App::find_on_mark(std::function<void(std::vector<int>)> marked) {
    if (!find_open_ || find_->mode != kFindPick) return;
    find_->chose_marked = std::move(marked);
    find_->marked.clear();
    if (find_->question.empty()) find_ask_footer("Tab marks a row (or unmarks it), Enter takes the marked");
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
    for (size_t i = 0; i < f.entries.size(); ++i)
        if (f.entries[i].index == at) f.sel = static_cast<u32>(i);
    f.moved = std::move(moved);
    f.cancelled = std::move(cancelled);
    f.moved_at = static_cast<int>(at);
    f.touch();
}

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

const std::vector<u64>* App::find_file_matches(u64 doc) {
    Find& f = *find_;
    if (!find_open_ || f.mode != kFindFile || f.file_doc != doc || f.pattern.empty() || f.pattern.bad()) return nullptr;
    Find::file_count(*this);
    return f.counted ? &f.starts : nullptr;
}

u64 App::find_term_key(u64 doc) {
    Find& f = *find_;
    if (!find_open_ || f.mode != kFindFile || f.file_doc != doc || pane_->doc->id != doc || f.pattern.empty() || f.pattern.bad()) return 0;
    Find::file_count(*this);
    if (!f.counted || f.starts.empty()) return 0;
    return (f.starts_key ^ (f.cur_ok ? f.cur.start * 2 + 1 : 0)) | 1;
}

// For each row on show, the matches that start or end on it, or go across
// it, in columns: the text's characters counted from the row's start (a
// wide one two columns), and a match that goes on past the row to its end.
void App::find_term_lit(u64 doc, u64 top, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) {
    out->clear();
    Find& f = *find_;
    if (!find_term_key(doc) || f.term.cols != cols || f.term.alt != alt || f.ends.size() != f.starts.size()) return;
    const std::string& text = f.term.text;
    auto col_of = [&](u64 from, u64 at) {  // (from a row's start)
        u32 col = 0;
        for (u64 i = from; i < at && i < text.size();) {
            const Decoded c = decode_utf8(reinterpret_cast<const u8*>(text.data()) + i, text.size() - i);
            col += static_cast<u32>(term_width(c.cp));  // (a mark is in the cell of the character before it)
            i += std::max<u32>(c.len, 1);
        }
        return col;
    };
    for (u32 r = 0; r < rows; ++r) {
        if (top + r < f.term.first) continue;
        const u64 i = top + r - f.term.first;
        if (i >= f.term.rows.size()) break;
        const u64 a = f.term.rows[i], b = i + 1 < f.term.rows.size() ? f.term.rows[i + 1] : text.size();
        // (The first match that ends after the row's start; on while they start before its end.)
        for (size_t k = static_cast<size_t>(std::upper_bound(f.ends.begin(), f.ends.end(), a) - f.ends.begin()); k < f.starts.size() && f.starts[k] < b; ++k) {
            if (f.ends[k] == f.starts[k]) continue;  // (one of nothing is not lit, as in the text)
            const u32 c0 = f.starts[k] > a ? col_of(a, f.starts[k]) : 0;
            const u32 c1 = f.ends[k] >= b ? cols : col_of(a, f.ends[k]);
            out->push_back({r, c0, std::min(std::max(c1, c0 + 1), cols), f.cur_ok && f.cur.start == f.starts[k]});
        }
    }
}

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
    if (f.mode == kFindAsk) {
        if (!chosen && f.ask_id) Remote::answer(f.ask_id, nullptr);  // (connecting fails)
        f.ask_id = 0;
        wipe(f.typed);
        find_open_ = false;
        pane_->cache_rev = ~0ull;
        dirty_ = true;
        if (f.back_mode >= 0) {  // the box that was open before the question
            const int mode = std::exchange(f.back_mode, -1);
            find_open(mode, std::exchange(f.back_typed, {}));
        }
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
            l.prompt = f.prompt, l.items = f.items, l.notes = f.item_notes, l.heads = f.item_heads;
            l.chose_item = f.chose_item, l.typed_changed = f.typed_changed, l.as_given = f.as_given;
        }
    }
    find_open_ = false;
    f.keep_hits();  // (for F4 to go through)
    qf_from_search();  // (and the quickfix list's: ]q, :cnext)
    if (f.mode == kFindFile && !f.pattern.empty() && !f.pattern.bad()) {  // what Cmd+G (and with modes n) goes on with
        f.last_file = f.pattern;
        if (cfg_.modal) vim_->set_search(f.pattern);
    }
    Find::term_let_go(*this);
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
    if (f.mode == kFindNames) {
        split_place(f.typed, &f.query, &f.go_line, &f.go_col);
        while (f.heading(f.sel)) ++f.sel;  // (a heading is not chosen; one is never last)
        f.serial = f.engine->find_names(f.query);
        return;
    }
    if (f.mode == kFindAll) {  // files from the worker, symbols from the server, and here the commands and settings that have every word typed
        const size_t s0 = f.typed.find_first_not_of(' '), s1 = f.typed.find_last_not_of(' ');
        f.query = s0 == std::string::npos ? std::string() : f.typed.substr(s0, s1 + 1 - s0);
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
            lsp().lsp_everywhere_ask(f.query);
        }
        Find::build_all(*this);
        return;
    }
    if (f.mode == kFindText) {
        if (!f.typed.empty()) f.last_text = f.typed;
        // Words, as a rule; a pattern with regular expressions on; and with
        // "Replace with" there, what is typed as it stands, as replacing needs.
        f.pattern = f.regex || f.replacing ? Find::pattern_of(f) : Vim::Pattern{};
        f.serial = f.engine->find_text(f.typed, TextQuery{f.regex, f.replacing && !f.regex, f.exact, f.word}, Find::scope_of(*this));
        return;
    }
    if (f.mode == kFindFile) return Find::file_query(*this);
    if (f.mode == kFindAsk) {
        f.entries.clear();
        return;
    }
    if (f.mode == kFindCommand) {  // the commands whose name or keys have every word typed, the best first
        f.entries.clear();
        // Keys (pressed after Tab, or typed with a +): the commands with exactly those keys.
        auto lower = [](std::string t) {
            for (char& ch : t) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return t;
        };
        if (f.chord_query || f.typed.find('+') != std::string::npos) {
            const std::string want = lower(f.typed);
            for (u32 i = 0; i < f.items.size(); ++i) {
                const std::string keys = lower(f.item_keys[i]);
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
        if (f.as_given) {
            for (u32 i = 0; i < f.items.size(); ++i) f.entries.push_back({f.items[i], false, Find::Entry::kPlain, 0, i});
            Find::tried(*this);
            return;
        }
        const std::vector<FuzzyTerm> terms = fuzzy_terms(f.typed);
        // How closely a term is in a command's name: a word of it (0), the
        // start of one (1), each letter at a word's start or after the one
        // before (2), or only scattered (3). The closest come first, so
        // "git" finds Git's commands before GitHub's, and "theme" the theme
        // chooser before "Show the memory".
        auto tier_of = [](const FuzzyTerm& t, std::string_view name) {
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
        // The commands run lately: first of all with nothing typed, the latest
        // first; first of those that match as well as each other otherwise.
        auto lately = [&](const Find::Entry& e) {
            const auto it = std::ranges::find(recent_commands_, e.name);
            return it == recent_commands_.end() ? recent_commands_.size() : static_cast<size_t>(it - recent_commands_.begin());
        };
        std::stable_sort(f.entries.begin(), f.entries.end(), [&](const Find::Entry& a, const Find::Entry& b) {
            if (!terms.empty() && a.score != b.score) return a.score > b.score;
            if (const size_t la = lately(a), lb = lately(b); la != lb || terms.empty()) return la < lb;
            return a.name.size() < b.name.size();  // (of names as close as each other, never run: the shorter, "Git: Commit" before "Git: Comment on the issue…")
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
        const std::vector<FuzzyTerm> terms = fuzzy_terms(f.filter_by ? f.filter_by(f.typed) : f.typed);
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
    if (f.dir != f.listed) {
        f.listed = f.dir;
        f.listing.clear();
        std::vector<RemoteEntry> list;
        if (f.dir == "ssh://") {  // the machines there are to go to: those gone to lately first, each with the folders Recent holds there
            std::vector<std::string> hosts, rest = ssh_hosts();
            std::vector<std::pair<std::string, std::string>> folders;  // (host, path there), the latest first
            for (const std::string& r : recent_remote_folders()) {
                std::string host, there;
                if (!split_remote(r, &host, &there) || container_host(host)) continue;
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
        } else if (is_remote(f.dir)) {  // a folder on another machine: listed on a thread, and here when it has been (see find_remote_ready)
            if (remote().listing(f.dir, &list))
                for (RemoteEntry& e : list) f.listing.push_back({std::move(e.name), e.dir, Find::Entry::kPlain, 0});
            else f.listed.clear();
        } else if (DIR* d = ::opendir(f.dir.c_str())) {
            while (const dirent* e = ::readdir(d)) {
                const char* name = e->d_name;
                if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
                bool dir = e->d_type == DT_DIR;
                if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
                    struct stat st;
                    if (::stat((f.dir + name).c_str(), &st) != 0) continue;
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
    const std::vector<FuzzyTerm> terms = fuzzy_terms(f.leaf);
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
        if (std::shared_ptr<const FindPreview::Got> g = f.preview->take(); g != f.pv) {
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
    if ((f.mode != kFindNames && f.mode != kFindText) || f.nearby() || f.line_only()) return true;  // (the rows are not the worker's)
    if (!f.engine) return false;
    auto current = [&] { return f.shown && f.shown->serial == f.serial && f.shown->index && f.shown->index->root == f.root; };
    if (!current() && host_down(f.root).empty()) {  // (not for a machine there is no connection to: its worker may wait on it for long)
        f.engine->wait_idle_for(wait_ms);
        find_sync();
    }
    return current();
}

// The file a save was waiting for a name for gets it, and is saved.
void App::save_named(const std::string& path, u64 doc) {
    const bool quitting = quit_after_save_, closing = close_after_save_;
    quit_after_save_ = close_after_save_ = false;
    size_t at = 0;
    Pane* where = nullptr;
    if (!find_doc(doc, &where, &at)) return;  // (the tab may have gone meanwhile)
    focus_pane(where);
    tab_show(at);
    lsp().stop_lsp();  // it knows the file by its name
    const std::string was = pane_->doc->ed.path;
    pane_->doc->ed.path = path;
    pane_->doc->renamed_from = was;  // (to another machine: the saver puts it back if the write fails)
    const bool moved = std::exchange(pane_->doc->disk_moved, pane_->doc->disk_moved && path == was);  // (another file: what became of the old one is not asked about)
    const bool saved = save();
    Doc* const d = find_doc(doc, &where, &at);
    if (!d) return;
    d->renamed_from.reset();
    if (!saved && d->ed.path == path) {  // (not written: the tab keeps the name it had, and its file)
        d->ed.path = was;
        d->disk_moved = moved;
        lsp_pending_ = true;
        return;
    }
    if (!d->ed.modified() || remote().saving(doc)) {  // (to another machine: closing and quitting wait for it)
        if (closing) tab_close(at);
        if (quitting) request_quit();  // on to the next unsaved file, or out
    }
}

// Enter: open what is chosen, go into the folder chosen, save under the
// name typed.
void App::find_accept() {
    Find& f = *find_;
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
        if (e.kind == Find::Near::kCommand) command_used(f.items[e.index]);
        find_close(true);
        switch (e.kind) {
            case Find::Near::kFile:
                lsp().remember_place();  // (Ctrl-O comes back from it)
                if (beside) Find::open_beside(*this, e.full);
                else open_path(e.full.c_str());
                break;
            case Find::Near::kSymbol: lsp().lsp_go_symbol(e.index); break;
            case Find::Near::kCommand: palette_run(command); break;
            case Find::Near::kSetting: open_setting(e.name); break;
            default: break;
        }
        dirty_ = true;
        return;
    }
    if (f.mode == kFindCommand) {
        if (f.sel >= f.entries.size()) return;
        const u32 id = f.item_ids[f.entries[f.sel].index];
        if (!f.as_given) command_used(f.items[f.entries[f.sel].index]);
        find_close(true);
        palette_run(id);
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
            if (std::string why; !key.empty() && !secret_set(key, f.typed, &why)) notify("Not kept in the keychain: " + why, 1);
            else if (!key.empty() && f.ask_program) remote().ask_kept(key, true);
        }
        Remote::answer(id, &f.typed);
        find_close(true);
        return;
    }
    if (f.mode == kFindInput && f.chose) {
        auto chose = std::move(f.chose);
        const std::string typed = f.typed;
        f.chose = nullptr;
        find_open_ = false;  // (shut without a script hearing of it)
        pane_->cache_rev = ~0ull;
        dirty_ = true;
        chose(typed);
        return;
    }
    if (f.script()) {
        if (f.mode == kFindPick && f.sel >= f.entries.size()) {
            if (!f.chose_typed || f.typed.empty()) return;
            auto chose = std::move(f.chose_typed);
            const std::string typed = f.typed;
            find_close(true);
            chose(typed);
            return;
        }
        if (f.heading(f.sel)) return;
        const int index = f.mode == kFindPick ? static_cast<int>(f.entries[f.sel].index) : -1;
        const std::string typed = f.typed;
        if (f.chose_marked && !f.marked.empty()) {  // (the rows marked with Tab, not the one chosen)
            auto chose = std::move(f.chose_marked);
            std::vector<int> marked(f.marked.begin(), f.marked.end());
            f.chose_item = nullptr;
            find_close(true);
            chose(std::move(marked));
            return;
        }
        if (f.chose_item) {  // blit's own list
            auto chose = f.chose_item;  // (a copy: the list is kept for Reopen the last finder as it shuts)
            find_close(true);
            chose(index);
            return;
        }
        find_close(true);
        script_chose(true, index, typed);
        return;
    }
    if (f.mode == kFindFile) {  // (Enter: the next match, or with "Replace with" there, this one replaced)
        if (f.replacing) Find::file_replace(*this, false);
        else Find::file_go(*this, f.cur_ok ? f.cur.start : Find::from_of(*this), true, !f.cur_ok);
        Find::file_count(*this);
        return;
    }
    if (f.mode == kFindText && f.asking) return Find::files_replace(*this);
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
        f.typed = tilde(up) + (up == "/" ? "" : "/");
        return find_query();
    }
    if (e.kind == Find::Entry::kHere) {
        if (auto chose = std::move(f.chose)) {
            find_close(true);
            return chose(here);
        }
        find_close(true);
        project_open(here);  // (its session, if it has one)
        return;
    }
    if (e.kind == Find::Entry::kNew && f.mode == kFindFolder && f.chose) {  // (a folder to be made: it, as typed)
        auto chose = std::move(f.chose);
        const std::string path = f.dir + e.name;
        find_close(true);
        return chose(path);
    }
    if (e.dir && !(f.mode == kFindOpen && f.chose && e.name.ends_with(".trace"))) {  // into it (a machine: its home folder; Instruments' .trace, a folder, is chosen whole)
        f.typed = f.dir == "ssh://" ? f.dir + e.name + "/~/" : tilde(f.dir + e.name) + "/";
        return find_query();
    }
    const std::string path = f.dir + e.name;
    if (f.mode == kFindOpen && f.chose) {
        auto chose = std::move(f.chose);
        find_close(true);
        return chose(path);
    }
    if (f.mode == kFindOpen) {
        find_close(true);
        lsp().remember_place();
        open_path(path.c_str());
        return;
    }
    if (f.mode == kFindSave) {
        if (e.kind != Find::Entry::kNew && win_) {  // (a scripted run has nobody to ask)
            const SDL_MessageBoxButtonData buttons[] = {{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"}, {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Replace"}};
            const std::string what = "\"" + e.name + "\" is there already. Replace it?";
            const SDL_MessageBoxData box{SDL_MESSAGEBOX_WARNING, win_, "blit", what.c_str(), 2, buttons, nullptr};
            int hit = 0;
            if (!SDL_ShowMessageBox(&box, &hit) || hit != 1) return;
        }
        const u64 doc = f.save_doc;
        const std::string from = f.copy_from;
        find_close(true);
        if (!from.empty()) return remote().copy_file(from, path);
        save_named(path, doc);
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
        if (!with && !globs) return;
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
    if (f.mode == kFindPick && f.chose_marked) {  // (a list whose rows Tab marks: this one marked, or not, and the next chosen)
        if (f.sel >= f.entries.size() || f.heading(f.sel)) return;
        const u32 i = f.entries[f.sel].index;
        if (!f.marked.erase(i)) f.marked.insert(i);
        f.item_notes.resize(f.items.size());
        f.item_notes[i] = f.marked.contains(i) ? "\xE2\x9C\x93 marked" : "";
        if (f.sel + 1 < f.entries.size()) ++f.sel;
        f.touch();
        dirty_ = true;
        return;
    }
    if (f.mode == kFindInput && f.on_tab) {  // (a line of blit's own that Tab completes)
        const auto fn = f.on_tab;
        fn(f.typed);
        return;
    }
    if (!f.path() || f.sel >= f.entries.size()) return;
    const Find::Entry& e = f.entries[f.sel];
    if (e.kind != Find::Entry::kPlain) return;
    f.typed = f.dir == "ssh://" ? f.dir + e.name + "/~/" : tilde(f.dir + e.name) + (e.dir ? "/" : "");
    find_query();
}

void App::find_move(i64 by) {
    Find& f = *find_;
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

// F4 (and Shift+F4, back): the next hit of the last search in files,
// opened without the box, and which of how many it is on the bottom line.
void App::find_step(int by) {
    Find& f = *find_;
    const std::shared_ptr<const FindResults> r = f.last;
    if (!r || !r->index || r->hits.empty()) {
        Find::say(*this, "No search in files yet: " + command_keys_now("Search in files"));
        return;
    }
    const i64 n = static_cast<i64>(r->hits.size());
    const i64 at = f.last_at < 0 ? (by < 0 ? n - 1 : 0) : ((f.last_at + by) % n + n) % n;
    f.last_at = at;
    const FindHit& hit = r->hits[static_cast<size_t>(at)];
    const std::string path = index_path(*r->index, r->index->path(hit.file));
    lsp().remember_place();  // (Ctrl-O comes back from it)
    if (!open_path(path.c_str())) return;
    Find::go(*this, hit.line, hit.col);
    Find::say(*this, "Hit " + std::to_string(at + 1) + " of " + std::to_string(n) + (r->capped ? "+" : ""));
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
        else find_open(want, find_open_ && want != kFindOpen && (f.mode == kFindNames || f.mode == kFindText) ? f.typed : std::string());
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
        find_replace_in_files();
        return true;
    }
    f.drop_text = f.drop_option = false;
    if (alt && !cmd && !ctrl && f.mode == kFindPick && f.on_alt && f.on_alt(k.key)) {  // (a list of blit's own: its own keys)
        f.drop_option = true;
        return true;
    }
    if (alt && !cmd && !ctrl && (k.key == SDLK_R || k.key == SDLK_C || k.key == SDLK_W || (k.key == SDLK_P && f.replacing)) && (f.mode == kFindText || f.mode == kFindFile)) {
        find_toggle(k.key == SDLK_R ? kToggleRegex : k.key == SDLK_C ? kToggleCase : k.key == SDLK_W ? kToggleWord : kToggleKeepCase);
        f.drop_option = true;  // (Option+R types "®", Option+C "ç", Option+W "∑", Option+P "π")
        return true;
    }
    if (alt && !cmd && !ctrl && (k.key == SDLK_G || k.key == SDLK_S || k.key == SDLK_V) && f.mode == kFindText) {  // which files: the globs, the scope, vendored code
        if (k.key == SDLK_G) find_globs();
        else if (k.key == SDLK_S) find_scope_next();
        else find_toggle(kToggleVendor);
        f.drop_option = true;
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
        const bool back = k.key == SDLK_UP || ((k.key == SDLK_G || k.key == SDLK_F3) && shift);
        Find::file_go(*this, f.cur_ok ? f.cur.start : Find::from_of(*this), !back, false);
        Find::file_count(*this);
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
        if (const std::string who = mapped ? std::string() : key_taken_by(k); !who.empty()) {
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
                if (cmd && f.replacing) Find::file_replace(*this, true);
                else if (shift) Find::file_go(*this, f.cur_ok ? f.cur.start : Find::from_of(*this), false, false), Find::file_count(*this);
                else find_accept();
                break;
            }
            if (f.mode == kFindText && f.replacing && cmd && !f.asking) {
                Find::files_ask(*this);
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
            else if (ctrl && k.key == SDLK_U) field.clear(), lit = false, edited();
            else if (ctrl && k.key == SDLK_W) {
                if (std::exchange(lit, false)) field.clear();
                while (!field.empty() && (field.back() == ' ' || field.back() == '/')) field.pop_back();
                while (!field.empty() && field.back() != ' ' && field.back() != '/') field.pop_back();
                edited();
            } else if (cmd && k.key == SDLK_V) {
                // What the clipboard holds, as far as its first line goes (in place of what is typed, if that is selected).
                if (char* clip = SDL_GetClipboardText()) {
                    std::string_view text = clip;
                    text = text.substr(0, text.find('\n'));
                    if (std::exchange(lit, false)) field.clear();
                    field += std::string(text.substr(0, 400));
                    SDL_free(clip);
                    edited();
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
    // and "W" (whole words); in Replace with's, "Ab" (each match's case kept).
    if (f.toggle_col && b.button == SDL_BUTTON_LEFT && py >= f.rect.y + look().pad_y && py < f.rect.y + look().pad_y + font_->cell_h()) {
        const int col = (px - f.rect.x - look().edge) / font_->cell_w();
        if (col >= static_cast<int>(f.toggle_col) && col < static_cast<int>(f.toggle_col) + 7) {
            find_toggle(col < static_cast<int>(f.toggle_col) + 3 ? kToggleRegex : col < static_cast<int>(f.toggle_col) + 6 ? kToggleCase : kToggleWord);
            return true;
        }
    }
    if (f.keep_case_col && b.button == SDL_BUTTON_LEFT && py >= f.rect.y + look().pad_y + font_->cell_h() && py < f.rect.y + look().pad_y + 2 * font_->cell_h()) {
        const int col = (px - f.rect.x - look().edge) / font_->cell_w();
        if (col >= static_cast<int>(f.keep_case_col) && col < static_cast<int>(f.keep_case_col) + 2) {
            find_toggle(kToggleKeepCase);
            return true;
        }
    }
    const int row = find_row_at(px, py);
    if (row >= 0 && b.button == SDL_BUTTON_LEFT && !f.heading(static_cast<size_t>(row))) {
        f.sel = static_cast<u32>(row);
        find_accept();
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
    const bool previews = cfg_.search_preview && files_found && ((f.mode == kFindNames && !f.line_only()) || f.mode == kFindText || f.mode == kFindAll);
    f.pv_beside = previews && cap >= kPreviewBeside;
    const bool under = previews && !f.pv_beside && room >= 3 + kPreviewUnder + 1;
    if (f.mode == kFindInput || f.mode == kFindAsk || f.mode == kFindFile) f.list_rows = 0;
    else if (f.pv_beside) f.list_rows = room;
    else f.list_rows = static_cast<u32>(std::min<size_t>(under ? room - kPreviewUnder - 1 : room, std::max<size_t>(n, 1)));
    f.pv_rows = f.pv_beside ? f.list_rows : under ? kPreviewUnder : 0;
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
            if (contrast(lit, theme_.sel) >= 4.5f) break;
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
        const bool secret = f.mode == kFindAsk && f.secret, pressed = f.mode == kFindCommand && f.chord_query;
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
            for (const FuzzyTerm& t : fuzzy_terms(f.typed)) longest = std::max(longest, t.text.size());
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
            Find::file_count(*this);  // (the text may have changed under the box)
            if (f.counted && f.starts.empty()) {
                count = "No matches";
            } else if (f.counted) {
                const u64 at = f.cur_ok ? static_cast<u64>(std::lower_bound(f.starts.begin(), f.starts.end(), f.cur.start) - f.starts.begin()) : f.starts.size();
                const std::string total = std::to_string(f.starts.size()) + (f.starts_capped ? "+" : "");
                count = at < f.starts.size() && f.starts[at] == f.cur.start ? std::to_string(at + 1) + " of " + total : total + (f.starts.size() == 1 ? " match" : " matches");
            } else if (!f.cur_ok) {
                count = "No match";
            } else if (pane_->doc->ed.buf.size() > (f.pattern.re ? kCountBytesRegex : kCountBytes)) {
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
            case kFindNames: hints = f.line_only() ? std::span<const Hint>(kHintsLine) : std::span<const Hint>(kHintsNames); break;
            case kFindText: hints = f.asking ? std::span<const Hint>(kHintsSure) : f.replacing ? std::span<const Hint>(kHintsTextReplace) : std::span<const Hint>(kHintsText); break;
            case kFindFile: hints = f.replacing ? std::span<const Hint>(kHintsFileReplace) : std::span<const Hint>(kHintsFile); break;
            case kFindOpen: hints = kHintsOpen; break;
            case kFindSave: hints = kHintsSave; break;
            case kFindFolder: hints = kHintsFolder; break;
            case kFindPick: hints = f.on_side ? std::span<const Hint>(kHintsTree) : std::span<const Hint>(kHintsPick); break;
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
                break;
            default: break;
        }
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
            hints = live;
        }
        if (names || f.mode == kFindAll) where = tilde(f.root);
        if (text) where = f.where_text();  // (and which of its files: the scope)
        // What the footer says in place of where: the question before
        // replacing in files, or why what is typed is no pattern.
        Ink where_ink = ink::kMuted;
        if (toggles && f.pattern.bad()) {
            where = f.pattern.error;
            where_ink = ink::kError;
        } else if (f.mode == kFindPick && !f.question.empty()) {
            where = f.question;
            where_ink = f.question_warns ? ink::kWarning : ink::kAccentStrong;
        } else if (f.asking) {
            where = "Replace " + std::to_string(f.ask_hits) + (f.ask_hits == 1 ? " hit in " : " hits in ") + std::to_string(f.ask_files) + (f.ask_files == 1 ? " file?" : " files?");
            where_ink = ink::kAccentStrong;
        } else if (infile) {
            const std::string& in = pane_->doc->ed.path;
            where = in.empty() ? std::string("in this file") : "in " + in.substr(in.rfind('/') + 1);
        }

        // A list with nothing in it says why, or what to do.
        std::string empty;
        bool empty_plain = false;  // (it says what Enter does)
        if (n == 0 && f.list_rows > 0) {
            const std::string_view asked = names ? std::string_view(f.query) : path ? std::string_view(f.leaf) : std::string_view(f.typed);
            const std::string quoted = "'" + fit_text(asked, 40) + "'";
            if (f.line_only()) {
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
                                            : "No files in " + tilde(f.root);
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
        const std::vector<FuzzyTerm> terms = fuzzy_terms(path ? f.leaf : names ? f.query : f.typed);
        const std::string here = path ? tilde(f.dir.size() > 1 ? f.dir.substr(0, f.dir.size() - 1) : f.dir) : std::string();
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
                const u32 kw = f.mode == kFindCommand ? width_of(f.item_syms[e.index]) : 0;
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
        const u32 toggles_w = toggles ? 2 + 7 : 0;  // ".* Aa W", two columns from what is before
        u32 need = label_w + 2 + std::max(width_of(typed) + 1, kTypeRoom) + (count.empty() ? 0 : 2 + width_of(count)) + toggles_w;
        need = std::max(need, (where.empty() ? 0 : width_of(where) + 3) + hints_width(hints, font));
        need = std::max({need, need_rows, width_of(empty)});
        f.seen_cols = std::max(f.seen_cols, need);
        const u32 cols = f.pv_beside ? cap : std::min(f.seen_cols, cap);
        box.resize(cols, rows);
        // With the preview beside them, the rows take the left of the box
        // (Search in files' half, for its lines; the others' two fifths), a
        // line down between, and the preview the rest.
        const u32 lc = f.pv_beside ? (text ? cols / 2 : cols * 2 / 5) : cols;
        f.list_cols = f.pv_beside ? lc : 0;
        // In the UI face but for what is typed, the lines found (paths and
        // code) and the preview: those in the code font.
        f.code_from.assign(rows, 0xFFFF);
        for (u32 r = 0; r < fields && r < rows; ++r) f.code_from[r] = static_cast<u16>(std::min<u32>(label_w + 2, 0xFFFE));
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
            f.toggle_col = cols - 7;
            put(box, font, 0, f.toggle_col, ".*", f.regex ? ink::kAccentStrong : ink::kMuted);
            put(box, font, 0, f.toggle_col + 3, "Aa", f.exact ? ink::kAccentStrong : ink::kMuted);
            put(box, font, 0, f.toggle_col + 6, "W", f.word ? ink::kAccentStrong : ink::kMuted);
            right_end = cols - toggles_w;
        }
        const u32 count_w = width_of(count);
        const u32 stop = count_w && c + 8 + 2 + count_w <= right_end ? right_end - count_w - 2 : right_end;  // (what is typed ends before the count)
        std::string_view t = typed;
        const u32 space = stop > c + 1 ? stop - c - 1 : 0;  // (and one for the caret)
        if (width_of(t) > space && space > 1) {  // too long for the line: its end shows
            size_t cut = t.size();
            for (u32 width = 0; cut > 0 && width < space - 1;) {
                --cut;
                if (!is_cont(static_cast<u8>(t[cut]))) ++width;
            }
            c = put(box, font, 0, c, "\xE2\x80\xA6", ink::kMuted);
            t = t.substr(cut);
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
                size_t cut = wt.size();
                for (u32 width = 0; cut > 0 && width < wspace - 1;) {
                    --cut;
                    if (!is_cont(static_cast<u8>(wt[cut]))) ++width;
                }
                wc = put(box, font, 1, wc, "\xE2\x80\xA6", ink::kMuted);
                wt = wt.substr(cut);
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
                size_t cut = gt.size();
                for (u32 width = 0; cut > 0 && width < gspace - 1;) {
                    --cut;
                    if (!is_cont(static_cast<u8>(gt[cut]))) ++width;
                }
                gc = put(box, font, gr, gc, "\xE2\x80\xA6", ink::kMuted);
                gt = gt.substr(cut);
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
            const std::shared_ptr<const FindPreview::Got>& g = f.pv;
            const bool current = g && !f.pv_path.empty() && g->path == f.pv_path && g->line == f.pv_line;
            if (!f.pv_note.empty() || (current && !g->note.empty())) {
                put(box, font, r0, c0, fit_text(f.pv_note.empty() ? g->note : f.pv_note, width), ink::kMuted);
            } else if (current && width > 4) {
                const u64 last = g->first + std::min<u64>(g->lines.size(), f.pv_rows);
                const u32 digits = static_cast<u32>(std::to_string(std::max<u64>(last, 1)).size());
                const u32 code = std::min(width, digits + 1);
                for (u32 r = 0; r < f.pv_rows && r < g->lines.size(); ++r) {
                    const u64 no = g->first + r;
                    const u32 row = r0 + r;
                    const std::string num = std::to_string(no + 1);
                    put(box, font, row, c0 + digits - static_cast<u32>(num.size()), num, ink::kMuted);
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
        const std::vector<Hint> shown = fit_hints(hints, cols, font);
        const u32 hw = hints_width(shown, font);
        const u32 left = hw == 0 ? cols : cols > hw + 3 ? cols - hw - 3 : 0;
        if (!where.empty() && left >= 8) put(box, font, foot, 0, fit_text(where, left, (names || text) && where_ink.ink == ink::kMuted.ink), where_ink);
        put_hints(box, font, foot, cols - hw, shown);
    }

    Popup& p = fd.popups[fd.popup_count++];
    p.cols = f.box.cols;
    p.rows = f.box.rows;
    p.cells = f.box.cells.data();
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
    fx_float(p, kFxFinder);
}

std::string App::find_heading() const { return find_open_ ? find_->prompt : "closed"; }

// For a screen reader: what the box is for, what is typed in it (a secret
// as stars), and the row chosen in its list ("" none).
void App::find_a11y(std::string* heading, std::string* typed, std::string* chosen) const {
    const Find& f = *find_;
    *heading = f.prompt.empty() ? std::string("Find") : f.prompt;
    *typed = f.mode == kFindAsk && f.secret ? std::string(f.typed.size(), '*') : f.typed;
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
}

// (Tests.) The preview as last drawn: beside or under the rows (and their
// columns), the file and the line it is of, its first lines (as many as
// asked, `most`) with the line found marked, and whether it is coloured.
std::string App::find_preview_dump() {
    Find& f = *find_;
    if (!find_open_) return "closed";
    if (!f.pv_rows) return "no preview";
    std::string out = std::string(f.pv_beside ? "beside" : "under") + (f.pv_beside ? " " + std::to_string(f.list_cols) + "/" + std::to_string(f.box.cols) : std::string());
    if (f.pv_path.empty()) return out + " nothing";
    const std::string& root = f.root;
    out += " " + (f.pv_path.starts_with(root + "/") ? f.pv_path.substr(root.size() + 1) : f.pv_path) + (f.pv_line >= 0 ? ":" + std::to_string(f.pv_line + 1) : std::string());
    if (!f.pv_note.empty()) return out + " (" + f.pv_note + ")";
    const std::shared_ptr<const FindPreview::Got>& g = f.pv;
    if (!g || g->path != f.pv_path || g->line != f.pv_line) return out + " (not read yet)";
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
                          static_cast<double>(contrast(c, lit ? theme_.sel : theme_.popup_bg)));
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

std::string App::find_dump() {
    Find& f = *find_;
    static const char* const kMode[] = {"names", "text", "open", "save", "folder", "pick", "input", "ask", "commands", "file", "everywhere"};
    if (!find_open_) return "closed";
    // Find in the file, and the replace fields: what is typed in each, the toggles, how many, which.
    std::string extra;
    if (f.replacing && (f.mode == kFindText || f.mode == kFindFile)) extra += std::string(" with") + (f.in_with ? ">" : "") + " [" + f.with + "]";
    if (f.mode == kFindText || f.mode == kFindFile)
        extra += std::string(f.regex ? " .*" : "") + (f.exact ? " Aa" : "") + (f.word ? " W" : "") + (f.keep_case && f.replacing ? " Ab" : "") + (f.pattern.bad() ? " (" + f.pattern.error + ")" : "");
    if (f.mode == kFindText && f.globs_shown()) extra += std::string(" in") + (f.in_globs ? ">" : "") + " [" + f.globs + "]";
    if (f.mode == kFindText && (f.scope != kScopeAll || f.vendor_out)) {
        static const char* const kScopeName[] = {"all", "changed", "open", "folder"};
        extra += std::string(" {") + kScopeName[f.scope] + (f.scope == kScopeFolder ? " " + f.scope_folder : std::string()) + (f.vendor_out ? " -vendor" : "") + "}";
    }
    if (f.asking) extra += " asking " + std::to_string(f.ask_hits) + " in " + std::to_string(f.ask_files);
    if (f.mode == kFindPick && !f.question.empty()) extra += " (" + f.question + ")";
    if (f.mode == kFindFile) {
        Find::file_count(*this);
        std::string out = "file [" + f.typed + "]" + extra;
        if (f.counted) {
            const u64 at = f.cur_ok ? static_cast<u64>(std::lower_bound(f.starts.begin(), f.starts.end(), f.cur.start) - f.starts.begin()) : f.starts.size();
            out += " " + (at < f.starts.size() && f.starts[at] == f.cur.start ? std::to_string(at + 1) : std::string("-")) + " of " + std::to_string(f.starts.size());
        }
        if (f.cur_ok) out += " at " + std::to_string(f.cur.start) + "-" + std::to_string(f.cur.end);
        return out;
    }
    std::string typed = f.typed;
    if (f.mode == kFindAsk) {  // (never a secret in a dump)
        if (f.secret) typed.assign(f.typed.size(), '*');
        return "ask " + f.ask_host + " \"" + f.prompt + "\" [" + typed + "]" + (f.ask_keep ? f.ask_keeping ? " keep" : " (Tab: keep)" : "");
    }
    if (f.everywhere()) {  // Search everywhere: each kind's heading, then its rows
        const auto rows = std::ranges::count_if(f.near, [](const Find::Near& e) { return e.heading.empty(); });
        std::string out = "everywhere [" + f.typed + "] " + std::to_string(rows) + " :";
        for (size_t i = 0; i < f.near.size() && i < 32; ++i) {
            const Find::Near& e = f.near[i];
            if (!e.heading.empty()) {
                out += e.kind == Find::Near::kNote ? " (" + e.heading + ")" : " " + e.heading + ":";
                continue;
            }
            out += i == f.sel ? " >" : " ";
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
            else out += (i == f.sel ? " >" : " ") + (e.folder.empty() ? e.name : e.folder + "/" + e.name);
        }
        return out;
    }
    std::string out = std::string(kMode[f.mode]) + " [" + typed + "]" + extra + " " + std::to_string(f.count());
    if ((f.mode == kFindNames || f.mode == kFindText) && f.shown) out += " of " + std::to_string(f.shown->matched);
    out += " :";
    for (size_t i = 0; i < f.count() && i < 6; ++i) {
        out += i == f.sel ? " >" : " ";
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
    if (d.ed.path.empty() || d.encoding == static_cast<u8>(Encoding::kUtf16Le) || d.encoding == static_cast<u8>(Encoding::kUtf16Be)) return;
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
            notify(name + " looks binary (it has NUL bytes): not changed here. \"Open the file as hex\" changes its bytes; \"Allow editing this vendored file\" lets you type in it as text", 1);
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

}  // namespace blit
