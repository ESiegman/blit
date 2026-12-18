// The language servers' side of the editor: every tab's document open on
// its server, squiggles under problems, the completion list, hover and
// signature popups, go to definition, references, rename, formatting, code
// actions, inlay hints and the servers' colours.
//
// Everything here reacts to results the client has already parsed (see
// lsp.hpp). Nothing waits for a server, except formatting before a save,
// which waits a moment at most.
#include <algorithm>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <span>
#include <unordered_set>

#include <sys/stat.h>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appemb.hpp"
#include "appremote.hpp"
#include "appdiag.hpp"
#include "appdocs.hpp"
#include "appasm.hpp"
#include "appclang.hpp"
#include "appcmake.hpp"
#include "appspell.hpp"
#include "appnotebook.hpp"
#include "apppytools.hpp"
#include "appupdate.hpp"
#include "apppython.hpp"
#include "apphdl.hpp"
#include "apppins.hpp"
#include "applibrary.hpp"
#include "appreport.hpp"
#include "appfwlibs.hpp"
#include "appnumber.hpp"
#include "strutil.hpp"
#include "render.hpp"
#include "remotewatch.hpp"
#include "watch.hpp"
#include "debugger.hpp"
#include "fwlibs.hpp"
#include "cmakeproj.hpp"
#include "git.hpp"
#include "trust.hpp"
#include "lsp.hpp"
#include "projenv.hpp"
#include "engine.hpp"
#include "install.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "json.hpp"
#include "look.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

constexpr u64 kNoteAfterTyping = 1'500'000'000;  // (the cursor line's note back once typing has paused this long)
constexpr u64 kGhostAfterNs = 150'000'000;  // (ghost text asked for once typing has paused this long)

// A snippet's text as plain text: ${1:x} as x, $1 and ${1} as nothing, \$ as $.
static std::string snippet_plain(std::string_view s) {
    std::string out;
    int open = 0;  // (placeholders begun whose closing brace is still to come)
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            out += s[++i];
        } else if (s[i] == '$' && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1]))) {
            while (i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1]))) ++i;
        } else if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '{') {
            size_t j = i + 2;
            while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) ++j;
            if (j < s.size() && s[j] == ':') {
                ++open;  // (its default goes in)
                i = j;
            } else {
                while (j < s.size() && s[j] != '}') ++j;
                i = j;
            }
        } else if (s[i] == '}' && open > 0) {
            --open;
        } else {
            out += s[i];
        }
    }
    return out;
}

namespace {

// The module a Python import the server could not resolve names
// (pyright's and basedpyright's reportMissingImports and
// reportMissingModuleSource, pylint's import-error through pylsp, mypy's
// import-not-found), its top package ("yaml" of "yaml.loader"); "" for any
// other problem. Its package is offered as a fix: "Add the import's package
// to the project" (apppytools.cpp).
std::string missing_import(const Diagnostic& x) {
    static constexpr std::string_view kCodes[] = {"reportMissingImports", "reportMissingModuleSource", "import-error", "E0401", "import-not-found", "import-untyped"};
    static constexpr std::string_view kSaid[] = {"could not be resolved", "Unable to import", "No module named", "Cannot find implementation or library stub"};
    const bool code = std::ranges::find(kCodes, std::string_view(x.code)) != std::end(kCodes);
    if (!code && std::ranges::none_of(kSaid, [&](std::string_view s) { return x.message.find(s) != std::string::npos; })) return {};
    const size_t q = x.message.find_first_of("\"'");
    if (q == std::string::npos) return {};
    const size_t e = x.message.find(x.message[q], q + 1);
    std::string m = x.message.substr(q + 1, e == std::string::npos ? std::string::npos : e - q - 1);
    m = m.substr(0, m.find('.'));
    if (m.empty() || std::ranges::any_of(m, [](char c) { return !(std::isalnum(static_cast<unsigned char>(c)) || c == '_'); })) return {};
    return m;
}

// A path's last part, its name.
std::string_view base_name(std::string_view path) { return path_base(path); }

bool word_byte(u8 b) { return std::isalnum(b) || b == '_' || b >= 0x80; }

// The widest an information box (hover, signature help) grows, in cells.
constexpr u32 kInfoCols = 72;

// One letter for a completion's kind, and the ink it is drawn in: what can
// be called stands out, the rest is quiet (the problems' inks are for problems).
struct KindTag {
    char letter;
    u32 ink;
};

KindTag kind_tag(u8 kind) {
    const u32 fn = ink::kAccent.ink, type = ink::kMuted.ink, var = ink::kMuted.ink, key = ink::kMuted.ink;
    switch (kind) {
        case 2: return {'m', fn};     // method
        case 3: return {'f', fn};     // function
        case 4: return {'c', fn};     // constructor
        case 5: return {'d', var};    // field
        case 6: return {'v', var};    // variable
        case 7: return {'C', type};   // class
        case 8: return {'I', type};   // interface
        case 9: return {'M', type};   // module
        case 10: return {'p', var};   // property
        case 13: return {'E', type};  // enum
        case 14: return {'k', key};   // keyword
        case 15: return {'s', key};   // snippet
        case 17: return {'F', kInkMuted};  // file
        case 20: return {'e', var};   // enum member
        case 21: return {'K', var};   // constant
        case 22: return {'S', type};  // struct
        case 25: return {'T', type};  // type parameter
        default: return {' ', kInkMuted};
    }
}

// A line of popup text with how to draw it.
struct Line {
    std::string text;
    u32 ink = 0;
    u32 style = 0;      // Font::kBold, ...
    bool rule = false;  // a horizontal line instead of text
    // A stretch to draw differently (the argument being typed).
    u32 mark0 = 0, mark1 = 0, mark_ink = 0, mark_style = 0;
    // Or runs of their own (code in its colours): each one's end in bytes, ink and style.
    std::vector<std::array<u32, 3>> runs = {};
};

// A line's runs from byte `from` for `len` bytes, after `pre` bytes of the
// line's own ink (a wrapped line's piece, indented).
std::vector<std::array<u32, 3>> runs_of(const Line& l, size_t pre, size_t from, size_t len) {
    std::vector<std::array<u32, 3>> out;
    if (l.runs.empty()) return out;
    if (pre) out.push_back({static_cast<u32>(pre), l.ink, l.style});
    u32 at = 0;
    for (const auto& r : l.runs) {
        const size_t a = std::max<size_t>(at, from), b = std::min<size_t>(r[0], from + len);
        if (b > a) out.push_back({static_cast<u32>(pre + b - from), r[1], r[2]});
        at = r[0];
    }
    return out;
}

// Breaks lines that are wider than `width`, at spaces where there are any.
// At most max_rows lines come back; a last line of "…" says there was more.
std::vector<Line> wrap(const std::vector<Line>& in, u32 width, size_t max_rows) {
    std::vector<Line> out;
    for (const Line& l : in) {
        if (l.rule || width_of(l.text) <= width) {
            out.push_back(l);
            continue;
        }
        // Continuation lines keep the indentation of the first.
        const size_t indent = std::min<size_t>(l.text.find_first_not_of(' '), width / 2);
        std::string_view rest = l.text;
        bool first = true;
        while (!rest.empty()) {
            const u32 room = first ? width : width - static_cast<u32>(indent);
            // The longest prefix that fits, in bytes.
            size_t fit = 0, last_space = 0;
            u32 w = 0;
            const u8* p = reinterpret_cast<const u8*>(rest.data());
            while (fit < rest.size()) {
                const Decoded d = decode_utf8(p + fit, rest.size() - fit);
                const u32 cw = cp_width(d.cp);
                if (w + cw > room) break;
                if (rest[fit] == ' ') last_space = fit;
                w += cw;
                fit += d.len;
            }
            if (fit < rest.size() && last_space > room / 3) fit = last_space;
            if (fit == 0) fit = rest.size();  // a cell too narrow for even one character
            Line piece = l;
            piece.mark0 = piece.mark1 = 0;
            piece.text = (first ? std::string() : std::string(indent, ' ')) + std::string(rest.substr(0, fit));
            piece.runs = runs_of(l, first ? 0 : indent, static_cast<size_t>(rest.data() - l.text.data()), fit);
            out.push_back(std::move(piece));
            rest.remove_prefix(fit);
            while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
            first = false;
        }
    }
    if (out.size() > max_rows) {
        out.resize(max_rows);
        out.back() = Line{"\xE2\x80\xA6", kInkMuted, 0, false, 0, 0, 0, 0};
    }
    return out;
}

// Lays out lines, one per row, and sizes the box to fit them.
void set_lines(TextBox& box, Font& font, const std::vector<Line>& lines, u32 min_cols = 1) {
    u32 widest = min_cols;
    for (const Line& l : lines) widest = std::max(widest, width_of(l.text));
    box.resize(widest, static_cast<u32>(lines.size()));
    for (u32 r = 0; r < box.rows; ++r) {
        const Line& l = lines[r];
        if (l.rule) {
            for (u32 c = 0; c < box.cols; ++c) box.put(font, r, c, "\xE2\x94\x80", kInkMuted);  // a box-drawing dash
        } else if (!l.runs.empty()) {
            u32 at = 0, c = 0;
            for (const auto& run : l.runs) {
                if (run[0] <= at || run[0] > l.text.size()) continue;
                c = box.put(font, r, c, std::string_view(l.text).substr(at, run[0] - at), run[1], run[2]);
                at = run[0];
            }
            if (at < l.text.size()) box.put(font, r, c, std::string_view(l.text).substr(at), l.ink, l.style);
        } else if (l.mark1 > l.mark0 && l.mark1 <= l.text.size()) {
            u32 c = box.put(font, r, 0, std::string_view(l.text).substr(0, l.mark0), l.ink, l.style);
            c = box.put(font, r, c, std::string_view(l.text).substr(l.mark0, l.mark1 - l.mark0), l.mark_ink, l.mark_style);
            box.put(font, r, c, std::string_view(l.text).substr(l.mark1), l.ink, l.style);
        } else {
            box.put(font, r, 0, l.text, l.ink, l.style);
        }
    }
}

const char* severity_word(u8 s) {
    return s == 1 ? "error" : s == 2 ? "warning" : s == 3 ? "info" : "hint";
}

// A tab whose text a language server could follow (not a diff, a
// terminal, a profile, a preview, a picture or a PDF).
bool server_text(const Doc& d) { return !d.read_only && d.has_own_text(); }

// The program a server is run as, as a warning names it ("basedpyright-langserver", not the entry's "pyright").
std::string program_of(const LspServer& s) {
    const std::string& c = s.command[0];
    return c.substr(c.rfind('/') == std::string::npos ? 0 : c.rfind('/') + 1);
}

// Why a key that asks the language server for something (completion,
// hover, definition) got nothing, in words for the bottom line: the server
// that would serve the file and what keeps it, where that is known.
std::string why_no_server(const Config& cfg, const Lsp& lsp, bool following, const std::vector<std::string>& failed, const Doc& d) {
    if (following && lsp.attached() && !lsp.ready()) return lsp.server_name() + " is still starting";
    const std::string why = "No language server for this file: ";
    if (!cfg.lsp) return why + "language servers are off (lsp.enabled in Settings)";
    if (const Lsp::Down* down = lsp.down_of(d.id)) {
        if (!down->crashed) return why + down->shown + " would not start (Restart this file's language server tries it again)";
        if (!down->held) return down->shown + " stopped and is starting again";
        return why + down->shown + " stopped too often (Restart this file's language server)";
    }
    if (d.ed.path.empty()) return why + "it has no name yet";
    if (static_cast<double>(d.ed.buf.size()) > static_cast<double>(cfg.lsp_max_mb) * 1048576.0) return why + "it is larger than lsp.max_file_mb (Settings)";
    if (is_remote(d.ed.path)) return why + "none started on its machine";
    char head[128];
    const u64 n = d.ed.buf.read(0, head, sizeof head);
    const std::string_view first(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
    const std::string lang = lsp_language(Syntax::language_for(d.ed.path, first, cfg.grammars));
    if (lang.empty()) return why + "its language is not one blit knows";
    const std::vector<LspServer> servers = lsp_server_list(cfg.lsp_servers, cfg.lsp_ghost);
    const LspServer *missing = nullptr, *broke = nullptr;
    for (const LspServer& s : servers) {
        if (!s.enabled || s.command.empty() || std::find(s.languages.begin(), s.languages.end(), lang) == s.languages.end()) continue;
        if (Lsp::find_program(s.command[0]).empty()) {
            if (!missing) missing = &s;
        } else if (std::find(failed.begin(), failed.end(), s.name) != failed.end()) {
            if (!broke) broke = &s;
        } else {
            return s.name + " has not started yet";
        }
        if (missing && broke) break;
    }
    if (broke) return why + broke->name + " would not start (lsp.servers in Settings)";
    if (missing) return why + not_installed(program_of(*missing), {}) + " (lsp.servers in Settings)";
    return why + "none is set up for " + lang + " (lsp.servers in Settings)";
}

// None of the servers set up for a language is installed on a machine, in
// words: said once, when a file of it is opened.
std::string no_server_installed(const std::string& language, const std::vector<std::string>& names, const std::string& host) {
    if (names.size() > 1)  // (the first of them blit can install, offered)
        for (const std::string& n : names)
            if (install_known(n)) {
                missing_note(n, host);
                break;
            }
    std::string list;
    for (size_t i = 0; i < names.size(); ++i) list += (i == 0 ? "" : i + 1 == names.size() ? " or " : ", ") + names[i];
    return "No language server for " + language + ": " +
           (names.size() == 1 ? not_installed(names[0], host) : "none of " + list + " is installed on " + machine_name(host)) + " (lsp.servers in Settings)";
}

}  // namespace
// A file's name as a list shows it: from the project folder, or from ~.
std::string shown_name(const std::string& path, const std::string* root) {
    if (root && path.size() > root->size() + 1 && path.starts_with(*root) && path[root->size()] == '/') return path.substr(root->size() + 1);
    const char* home = SDL_getenv("HOME");
    const size_t h = home ? std::strlen(home) : 0;
    if (h > 1 && path.size() > h && path.starts_with(home) && path[h] == '/') return "~" + path.substr(h);
    return path;
}
namespace {

// C and C++'s headers and sources, by their extensions.
constexpr std::string_view kHeaders[] = {".h", ".hpp", ".hh", ".hxx", ".inl", ".cuh"};
constexpr std::string_view kSources[] = {".cpp", ".cc", ".cxx", ".c", ".cu", ".hip", ".m", ".mm", ".cppm", ".ixx", ".mpp", ".cxxm", ".ccm"};
bool header_file(std::string_view path) {
    const size_t slash = path.rfind('/'), dot = path.rfind('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) return false;
    return std::ranges::find(kHeaders, path.substr(dot)) != std::end(kHeaders);
}

// Edits as byte ranges, applied last first so that the earlier ones' places
// hold; ones that overlap one already made are left out.
struct Change {
    u64 start, end;
    std::string_view text;
};
void sort_changes(std::vector<Change>& c) {
    std::stable_sort(c.begin(), c.end(), [](const Change& x, const Change& y) { return x.start > y.start; });
    u64 floor = ~0ull;
    std::erase_if(c, [&](const Change& x) {
        if (x.end > floor) return true;
        floor = x.start;
        return false;
    });
}

// Where the last part of a qualified name starting at `at` is ("push" in
// `Ring::push`, `Ring<T>::push`, `~Ring` in `Ring::~Ring`): what a server
// is asked about for the member itself rather than its class.
u64 last_name_part(const Buffer& b, u64 at) {
    const std::string t = b.text(at, std::min<u64>(b.size() - std::min(at, b.size()), 256));
    auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<u8>(c) >= 0x80; };
    size_t i = 0, last = 0;
    for (;;) {
        while (i < t.size() && word(t[i])) ++i;
        if (i < t.size() && t[i] == '<') {  // (a template's arguments, nested)
            int depth = 0;
            for (; i < t.size(); ++i) {
                if (t[i] == '<') ++depth;
                else if (t[i] == '>' && --depth == 0) break;
                else if (t[i] == ';' || t[i] == '{' || t[i] == '\n') break;
            }
            if (i >= t.size() || t[i] != '>') break;
            ++i;
        }
        if (i + 1 >= t.size() || t[i] != ':' || t[i + 1] != ':') break;
        i += 2;
        if (i < t.size() && t[i] == '~') ++i;
        if (i >= t.size() || !word(t[i])) break;
        last = i;
    }
    return at + last;
}

}  // namespace

// A call or type hierarchy being looked through (the find box's list, a
// tree): its rows in the order shown, each with its depth and whether its
// level is open; the row whose level is being asked for (-1: the first
// items, from the cursor's place).
struct HierRow {
    LspHierItem item;
    u32 depth = 0;
    bool open = false;
};

namespace {

enum : u32 { kSymFunctions = 1, kSymTypes = 2, kSymVariables = 4, kSymMacros = 8, kSymModules = 16 };

// A symbol's kind as the filters group them: functions (and methods,
// constructors, operators), types, variables (fields, properties,
// constants, enum members), macros (as servers report them: clangd's,
// and constants named in capitals), namespaces and modules.
u32 symbol_kind_bit(const LspSymbol& y) {
    switch (y.kind) {
        case 6: case 9: case 12: case 25: return kSymFunctions;
        case 5: case 10: case 11: case 23: case 26: return kSymTypes;
        case 2: case 3: case 4: return kSymModules;
        case 15: return kSymMacros;
        case 7: case 8: case 13: case 14: case 22: {
            const bool capitals = y.name.size() > 1 && std::ranges::all_of(y.name, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
            return kSymVariables | (capitals && (y.kind == 14 || y.kind == 13) ? kSymMacros : 0u);
        }
        default: return 0;
    }
}

// The kinds a query asks for ("fn:draw", "type: Widget"; a word ending in
// ":" first, the start of a kind's name), and the name to look for.
u32 symbol_kinds_typed(const std::string& typed, std::string* name) {
    *name = typed;
    const size_t colon = typed.find(':');
    if (colon == std::string::npos || colon == 0 || typed.compare(0, colon, std::string(colon, ' ')) == 0) return 0;
    std::string word = typed.substr(0, colon);
    while (!word.empty() && word.front() == ' ') word.erase(0, 1);
    for (char& c : word) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (word.empty() || word.find(' ') != std::string::npos || (colon + 1 < typed.size() && typed[colon + 1] == ':')) return 0;  // ("ns::name" is a name)
    static const std::pair<const char*, u32> kKinds[] = {{"function", kSymFunctions}, {"fn", kSymFunctions}, {"method", kSymFunctions}, {"type", kSymTypes},
                                                         {"class", kSymTypes},         {"struct", kSymTypes},     {"variable", kSymVariables}, {"var", kSymVariables},
                                                         {"field", kSymVariables},     {"constant", kSymVariables}, {"macro", kSymMacros},  {"define", kSymMacros},
                                                         {"namespace", kSymModules},   {"ns", kSymModules},       {"module", kSymModules}};
    for (const auto& [k, bit] : kKinds)
        if (std::string_view(k).starts_with(word)) {
            size_t rest = colon + 1;
            while (rest < typed.size() && typed[rest] == ' ') ++rest;
            *name = typed.substr(rest);
            return bit;
        }
    return 0;
}

}  // namespace

struct App::Assist {
    // The completion list.
    bool comp_open = false, comp_pending = false;
    u64 comp_anchor = 0;  // where the word being completed starts
    char comp_trigger = 0;
    struct Shown {
        u32 item;
        int score;
    };
    std::vector<Shown> shown;  // items that match what is typed, best first
    // For each problem, the furthest any up to it reaches (see lsp_decorate()).
    std::vector<u64> reach;
    u64 reach_gen = ~0ull, reach_doc = ~0ull;
    // What `shown` was made for: a longer word typed onto that one can only
    // match items that are there.
    std::string comp_prefix;
    u64 comp_serial = ~0ull, comp_from = 0;
    // The list made here where no server completes: the words of the open
    // files of the language (the file's own nearest the cursor first) and
    // one's own snippets for it. own: it is the one shown.
    bool own = false;
    bool moved = false;  // (a choice moved to in the list since it was filled: Return takes it)
    bool asked = false;  // (the list asked for, Ctrl+Space: Return takes its first)
    std::vector<CompletionItem> own_items;
    u64 own_serial = 1ull << 62;
    // A notebook's kernel's completions (appnotebook.cpp), for the word at
    // kernel_anchor: put after the server's (or the words'), those it has
    // not; `merged` is the two, made again when either changes.
    std::vector<CompletionItem> kernel_items;
    u64 kernel_anchor = ~0ull, kernel_serial = 0;
    // The plugins' (blit.complete), each source's for the word at script_anchor, and all of them.
    std::vector<std::pair<std::string, std::vector<CompletionItem>>> script_by;
    std::vector<CompletionItem> script_items;
    u64 script_anchor = ~0ull, script_serial = 0;
    std::vector<CompletionItem> merged;
    u64 merged_base = ~0ull, merged_kernel = ~0ull, merged_serial = 1ull << 61;
    u32 sel = 0, top = 0;
    TextBox comp_box, doc_box;
    SDL_Rect comp_rect{};
    u32 comp_rows = 0;

    // The hover popup: problems at a spot, then what the server says about it.
    bool hover_open = false, hover_pending = false, hover_at_cursor = false;
    u64 hover_off = 0, hover_w0 = 0, hover_w1 = 0;
    std::vector<Line> hover_lines;
    TextBox hover_box;
    SDL_Rect hover_rect{};
    float mouse_x = -1, mouse_y = -1;
    i64 mouse_line = -1, mouse_col = -1;
    u64 hover_due_ns = 0;

    // Signature help.
    bool sig_open = false;
    TextBox sig_box;

    // Squiggles and the message at the end of the cursor's line, as last
    // worked out, and what they were worked out for.
    std::vector<GridDeco> decos;
    std::vector<GridNote> notes;
    std::vector<u32> note_cells;
    u64 deco_gen = ~0ull, deco_top = ~0ull, deco_rev = ~0ull, deco_line = ~0ull, deco_doc = ~0ull;
    u32 deco_rows = 0, deco_font = ~0u, deco_edge = ~0u;
    bool deco_typing = false;  // (the cursor line's note left out while typing)
    u64 typed_ns = 0;          // when text was last typed (the note comes back once it has paused)
    // Ghost text (textDocument/inlineCompletion), asked for once typing has
    // paused: each suggestion as what goes after the cursor and the end of
    // what it replaces, for the place it was asked about.
    struct Ghost {
        std::string text;
        u64 end = 0;
    };
    u64 ghost_due_ns = 0;
    u64 ghost_doc = 0, ghost_rev = 0, ghost_at = 0;
    std::vector<Ghost> ghosts;
    size_t ghost_pick = 0;
    std::vector<u32> ghost_cells;
    std::vector<GridNote> ghost_inserts;
    TextBox diag_box;          // the cursor line's problems in full, under it
    u64 deco_key = 0;

    // Servers that would not start, or died, since the settings were last
    // read. They are not tried again; the next one for the language is.
    std::vector<std::string> failed;
    // Tabs that no server took, by document and the name it had then: not
    // looked at again until something changes (a server comes or goes).
    std::vector<std::pair<u64, std::string>> tried;
    bool waiting = false;  // a file waits for its server (its project's environment, or a server there finding its project)
    // Languages (and "@host" there) whose servers were said not to be installed.
    std::set<std::string> said_missing;
    bool notify_set = false;

    // Found references, and which of them F4 went to last; while `refs_live`
    // they are what F4 steps through (another list in the box ends that).
    std::vector<LspPlace> refs;
    i64 refs_at = -1;
    bool refs_pending = false, refs_live = false, refs_picker = false;
    std::string refs_word = "Reference";  // what F4 says each is ("Implementation 2 of 3")
    // Implementations, type definitions or declarations asked for; the other
    // half of a header and source pair; the outline; the project's symbols
    // shown as they come.
    bool places_pending = false, switch_pending = false, outline_pending = false, outline_dock = false, symbols_live = false;
    std::vector<LspSymbol> symbol_rows;
    // The project's symbols: the kinds asked for ("fn:" before the name
    // typed; 0: any), and whether those in files outside the project folder
    // (the libraries', the system's) are listed (Option+D).
    u32 symbol_kinds = 0;
    bool symbol_deps = true;
    std::vector<LspSymbol> outline_rows;  // (the outline on show: the server's, or the tree's)
    std::vector<HierRow> hier_rows;  // a hierarchy on show (hier_show)
    // How many references each definition on show has (lens_marks): for
    // the document in front as of a version of it (the tag the answers
    // come with), by where the name is; what has been asked; when to ask
    // (typing has paused); the notes drawn of them.
    // Each definition is known by its name, its kind and which of the
    // definitions so named and so kind it is (lens_name): its count stays
    // through edits elsewhere, and is asked again only for one whose name
    // changed or that is new, or for all once the file is saved.
    u64 lens_doc = 0, lens_rev = ~0ull, lens_tag = 0, lens_due_ns = 0;
    bool lens_partial = false;  // (none while the server knows the open files only: counted afresh once it knows more)
    bool lens_reask = false;    // (all to be asked again: saved, or the server knows more)
    std::map<std::string, u32> lens_counts;
    std::set<std::string> lens_asked;
    std::map<u64, std::string> lens_pending;  // asked, by the offset asked at (the answer's): for which definition
    std::vector<GridNote> lens_notes;
    std::vector<std::vector<u32>> lens_cells;
    std::vector<std::string> lens_texts;
    // What a click on a line's note does, by its columns: a count (k = the
    // definition's place) or a server's lens (k = its index).
    struct LensHit {
        u64 line = 0;
        u32 col0 = 0, col1 = 0;
        bool server = false;
        u64 k = 0;
    };
    std::vector<LensHit> lens_hits;
    u64 lens_key[6] = {};
    std::string hier_title;
    u8 hier_kind = 0;
    // A document link asked for (gx 1, Cmd+click 2), where, and what is
    // written there, for when the server has none there.
    u8 link_pending = 0;
    u64 link_off = 0;
    std::string link_word;
    int hier_asking = -1;
    bool hier_waiting = false;
    // The uses of the symbol at the cursor: asked once the cursor has rested,
    // drawn while it stays on one of them and the text is as it was.
    u64 uses_due_ns = 0;
    u64 uses_seen_doc = 0, uses_seen_rev = ~0ull, uses_seen_cur = ~0ull;  // (the cursor as the last frame had it)
    u64 uses_doc = 0, uses_rev = ~0ull;                                   // (what the uses shown are of)
    u64 uses_ask_doc = 0, uses_ask_rev = ~0ull;                           // (what the last asked were of)
    std::vector<std::pair<u64, u64>> uses;                                // (in order)
    std::vector<GridDeco> decos_all;  // (the problems' marks and the uses', together)
    // A rename under way: asked where the name is, then for the new name.
    // (While the server knows the open files only, first where the name is
    // declared, then where it is defined: see lsp_rename_checked.)
    bool rename_pending = false;
    u8 rename_checking = 0;  // 1: where it is declared asked, 2: where it is defined
    u64 rename_doc = 0, rename_off = 0;
    std::string rename_to;
    // Formatting asked for (and, before a save, waited for).
    bool format_pending = false, format_quiet = false;
    // Code actions asked for, and one being resolved before it is applied.
    bool actions_pending = false, resolving = false;
    // (Asked for actions of one kind, "source.organizeImports" say, to be
    // made at once, the first the server offers: by the command, or before
    // a save, quietly.)
    std::string source_kind;
    bool source_quiet = false, resolving_quiet = false;
    u8 actions_only = 0;          // (lsp_actions_only: 1 the refactorings, 2 an #include added)
    bool rename_preview = false;  // (lsp_rename_preview: the edits as a results tab first)
    std::string command_asked;  // the name of a command run for its answer (Run a language server command…), until it comes
    u32 command_server = 0;     // the server it was run by
    std::function<void(const std::string& result, bool failed)> command_then;  // (one run by blit itself: its answer to that)
    u64 actions_doc = 0;
    // Lines of the document in front with a problem the server can fix.
    u64 marks_doc = ~0ull, marks_gen = ~0ull;
    std::vector<u64> fix_lines;
    std::vector<u64> action_lines;  // where Option+Enter found a fix (until the server's problems next change)

    // Each view's inlay hints and the servers' colours, as last worked out,
    // and what for.
    struct Extras {
        u64 doc = ~0ull, rev = ~0ull, rev_ns = 0;  // the text, and since when it has been as it is
        // Inlay hints: notes between characters, and their cells.
        std::vector<GridNote> notes;
        std::vector<u32> cells;
        std::vector<std::string> labels;  // (for the tests)
        u64 hints_key = ~0ull;
        // The servers' colours over tree-sitter's: the visible lines' marks,
        // and the cell bits of each style (tree-sitter's ids first, then
        // one for each kind of token that is coloured).
        Highlights merged;
        u64 merged_key = ~0ull;
        u64 merged_first = 0, merged_last = 0;  // the lines it covers, [first, last)
        u32 lut[256] = {};
        u32 styles = 0;                         // tree-sitter's styles the table has
        u64 lut_key = ~0ull;
        std::vector<u8> type_style;            // the server's token type -> style id (0: left to tree-sitter)
        std::vector<u8> builtin_style;         // the same, for one from the language's own library
        std::vector<std::pair<u32, Rgb>> inks;  // the palette entries the table took, and their colours
        std::vector<std::string> made;         // the capture each style past tree-sitter's is
        // The lines the preprocessor leaves out (clangd's "comment" tokens):
        // that kind of token, and which of tree-sitter's styles are
        // comments already.
        int comment_type = -1;
        std::vector<bool> ts_comment;
        // Code not needed (faded) and deprecated (struck through), laid
        // over whichever marks the view has: its marks and style table.
        Highlights tagged;
        u32 tag_lut[256] = {};
        u64 tag_key = ~0ull;
        std::string tag_said;  // (for the tests: the stretches, as "LINE:COL-COL faded|struck")
    };
    Extras extras[kMaxViews];
    u64 extras_due_ns = 0;  // when a text will have stood still long enough to ask about it

    // Go to definition: where to land once another file has opened, and
    // the places to go back to.
    struct Place {
        std::string path;
        u64 off = 0;
    };
    std::vector<Place> back;
};

App::App()
    : gpu_(std::make_unique<Renderer>()),
      lsp_(std::make_unique<Lsp>()),
      git_(std::make_unique<Git>()),
      vim_(std::make_unique<Vim>()),
      assist_(std::make_unique<Assist>()),
      grammars_(std::make_unique<GrammarInstaller>()) {
    splits_create();
    // (Git in a folder not trusted runs none of what its own .git/config and hooks name: git.hpp.)
    git_trust_check([](const std::string& root) { return folder_held_back(root); });
    vim_create();
    fx_create();
    find_create();
    tabs_create();
    panel_create();
}
// (Git goes before the documents do, and by then its worker has stopped: no
// document needs to tell it anything on the way out.)
App::~App() {
    if (features_) updates().timer_stop();  // (appupdate.cpp: the hourly look for a release)
    // (The wave views changed by hand since the last frame drew them: kept
    // all the same, by the views' thread before it stops.)
    waves_keep();
    // (The threads that hand their news to the main thread through main_,
    // capturing this: stopped and joined while all they touch is here.)
    assembly().sweep_end();
    copy_threads_end();
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) d->git = nullptr;
}

// ---------------------------------------------------------------- lifecycle

// Servers that failed on another machine may be tried again (its
// connection is back).
void App::lsp_forget_failed(const std::string& suffix) {
    if (!assist_) return;
    std::erase_if(assist_->failed, [&](const std::string& n) { return n.ends_with(suffix); });
    assist_->tried.clear();
}

// Every tab whose text a server could have gets its document opened on one
// (started if need be), and one that no longer could is closed. Returns at
// once; the servers report in through sync_lsp().
void App::lsp_reconcile() {
    Assist& a = *assist_;
    if (!cfg_.lsp) return lsp_->shutdown();
    const std::vector<LspServer> all = lsp_server_list(cfg_.lsp_servers, cfg_.lsp_ghost);
    std::vector<LspServer> here;  // (another machine's are filtered by its own failures, below)
    for (const LspServer& s : all)
        if (std::find(a.failed.begin(), a.failed.end(), s.name) == a.failed.end()) {
            here.push_back(s);
            hdl().hdl_server_args(&here.back());  // (a Verilog project's file list, for its server)
            cmake().server_args(&here.back());  // (clangd: the active CMake configuration's commands and compilers)
            clang_tools().clangd_overrides(&here.back());   // (clangd: the headers' contexts, the define set chosen; appclang.cpp)
        }
    lsp_->start_commands(here);
    const double most = static_cast<double>(cfg_.lsp_max_mb) * 1048576.0;
    a.waiting = false;
    for (Doc* dp : open_docs()) {  // (each once, however many splits show it)
            Doc& d = *dp;
            const bool wanted = server_text(d) && !d.loading && !d.ed.path.empty() && static_cast<double>(d.ed.buf.size()) <= most;
            if (const std::string* as = lsp_->opened_as(d.id)) {
                if (wanted && *as == d.ed.path) {
                    lsp_->refresh(d.id);  // (read again from disk meanwhile: sent again)
                    continue;
                }
                lsp_->close_doc(d.id);
            }
            if (!wanted) continue;
            if (std::ranges::any_of(a.tried, [&](const auto& t) { return t.first == d.id && t.second == d.ed.path; })) continue;
            char head[128];
            const u64 n = d.ed.buf.read(0, head, sizeof head);
            const std::string_view first(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
            const std::string lang = lsp_language(Syntax::language_for(d.ed.path, first, cfg_.grammars));
            std::string host, there;
            const bool remote = split_remote(d.ed.path, &host, &there);
            std::vector<LspServer> theirs;
            if (remote)
                for (const LspServer& s : all)
                    if (std::find(a.failed.begin(), a.failed.end(), s.name + "@" + host) == a.failed.end()) theirs.push_back(s);
            bool wait = false;
            if (lsp_->open(d.id, d.ed, d.ed.path, lang, remote ? theirs : here, &wait)) {
                if (!remote && (lang == "c" || lang == "cpp" || lang == "cuda")) cdb_check(d.ed.path);  // (clangd without its command: said once)
                continue;
            }
            if (wait) {
                a.waiting = true;
                continue;
            }
            a.tried.push_back({d.id, d.ed.path});
            // None taken here: none of the language's servers installed, said (another machine's says so itself).
            if (remote || lang.empty() || a.said_missing.contains(lang)) continue;
            std::vector<std::string> names;
            bool installed = false;
            for (const LspServer& s : here)
                if (s.enabled && !s.command.empty() && std::ranges::find(s.languages, lang) != s.languages.end())
                    names.push_back(program_of(s)), installed = installed || !Lsp::find_program(s.command[0]).empty();
            if (names.empty() || installed) continue;
            a.said_missing.insert(lang);
            // (Said once for a project, not each time it is opened: the
            // status bar and the Settings still say it.)
            const std::string* root = panel_root();
            if (root && !root->empty()) {
                std::string key = "no server said: " + lang;
                for (const std::string& server : names) key += " " + server;
                if (cmake_choice(*root, key) == "1") continue;
                cmake_choice_set(*root, key, "1");
            }
            notify(no_server_installed(language_name(lang, cfg_.grammars), names, {}), 1);
        }
}

// The document in front is the one the questions are about. Any tab that
// has no server yet is offered one.
void App::start_lsp() {
    Assist& a = *assist_;
    if (!a.notify_set) {
        a.notify_set = true;
        lsp_->set_notify([] {  // on a client's thread: wake the event loop
            post_wake(Wake::kLsp);
        });
        Lsp::set_log_dir(cache_dir() + "/lsp");  // (each server's log: "Show the language server's log")
        project_env_notify([] { post_wake(Wake::kProjectEnv); });
        lsp_->set_env_source([](const std::string& dir, std::vector<std::string>* vars) {  // (the project's environment: projenv.hpp)
            const ProjectEnv e = project_env(dir);
            if (!e.ready) return false;
            *vars = e.vars;
            return true;
        });
        lsp_->set_folder_source([this] {  // (the folder worked in: a MATLAB server's root where nothing else marks one)
            const std::string* root = panel_root();
            return root && !root->empty() && !is_remote(*root) ? *root : std::string();
        });
        // (init.lua's folder and the plugins': blit's Lua API written as a
        // library for lua-language-server, so `blit` and its settings are known.)
        lsp_->set_lua_library([this](const std::string& root) {
            const std::string init = init_path_.empty() ? default_init_path() : init_path_;
            const std::string config = parent_of(init), plugins = grammar_dir() + "/plugins";
            const bool ours = root == config || root.starts_with(config + "/") || root.starts_with(plugins + "/");
            if (!ours) return std::string();
            const std::string dir = cache_dir() + "/lua-meta";
            const std::string text = lua_meta_text();
            std::string had;
            if (!fs_read(dir + "/blit.lua", &had, 4u << 20) || had != text) {
                std::string why;
                (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
                (void)fs_write(dir + "/blit.lua", text, &why);  // (without it the server knows blit's API less: the scripts are checked either way)
            }
            return dir;
        });
        lsp_->set_python_source([this](const std::string& root) {  // (the project's Python: apppython.cpp)
            const std::optional<PyFound> f = python().known(root);
            return f ? f->exe : std::string();
        });
    }
    lsp_reconcile();
    Doc* d = pane_->doc;
    if (d && lsp_->is_open(d->id)) {
        lsp_->follow(d->id);
        lsp_doc_ = d;
    } else {
        lsp_->follow(0);
        lsp_doc_ = nullptr;
    }
}

// Must run before the buffer of the document in front is replaced
// (keep_server false: its document is closed, to be opened again) or
// another document comes to the front (true: it stays open).
void App::stop_lsp(bool keep_server) {
    Assist& a = *assist_;
    if (lsp_doc_ && !keep_server) lsp_->close_doc(lsp_doc_->id);
    lsp_doc_ = nullptr;
    lsp_->unfollow();
    lsp_close(kPopAll);
    a.decos.clear();
    a.notes.clear();
    a.deco_gen = ~0ull;
    lsp_pending_ = false;
}

// A file saved: if no server took it when it was opened (a new file, its
// folder not made yet), it is offered to them again.
void App::lsp_saved_new(const Doc& d) {
    if (std::erase_if(assist_->tried, [&](const auto& t) { return t.first == d.id; })) lsp_pending_ = true;
}

// A document is about to go: its server lets go of it first.
void App::lsp_forget(const Doc& d) {
    if (lsp_doc_ == &d) stop_lsp();
    lsp_->close_doc(d.id);
    std::erase_if(assist_->tried, [&](const auto& t) { return t.first == d.id; });
}

void App::lsp_close(u32 what) {
    Assist& a = *assist_;
    if ((what & kPopCompletion) && (a.comp_open || a.comp_pending)) {
        a.comp_open = a.comp_pending = false;
        a.own = a.asked = false;
        dirty_ = true;
    }
    if ((what & kPopHover) && (a.hover_open || a.hover_pending || a.hover_due_ns)) {
        a.hover_open = a.hover_pending = false;
        a.hover_due_ns = 0;
        dirty_ = true;
    }
    if ((what & kPopSignature) && a.sig_open) {
        a.sig_open = false;
        dirty_ = true;
    }
}

// Takes in what the servers have sent since last time.
void App::sync_lsp() {
    Assist& a = *assist_;
    if (a.refs_picker && !find_open_) a.refs_picker = false;  // (chosen from, or shut)
    if (find_open_ && !a.refs_picker) a.refs_live = false;     // another list in the box: F4 is its
    const u32 news = lsp_->poll();
    if (!news) return;
    if (news & Lsp::kState) {
        const std::string msg = lsp_->take_message();
        if (!msg.empty()) std::fprintf(stderr, "blit: %s\n", msg.c_str());
        // A server that stopped by itself: said, and started again (Lsp
        // waits a moment first), or, too often, held back with a way back.
        for (const Lsp::Down& c : lsp_->take_crashes()) {
            const std::string project = c.root.substr(c.root.rfind('/') + 1);
            if (!c.held) {
                notify(c.why + ": starting it again", 1);
                continue;
            }
            const std::string shown = c.shown, root = c.root;
            notify_act(c.why + ", " + std::to_string(c.at.size()) + " times in " + std::to_string(Lsp::kRestartWindowNs / 60'000'000'000ull) +
                           " minutes: not started again for " + project + " (Show the language server's log says why)",
                       2, "Restart", [this, shown, root] { lsp_restart_server(shown, root); });
        }
        // What a server says to the user (its errors and warnings: a
        // configuration it cannot use, a workspace it cannot load), and its
        // questions, whose answers are chosen from a list (a button opens it,
        // rather than a list taking the keys from the typing).
        for (Lsp::ServerMessage& m : lsp_->take_server_messages()) {
            const std::string text = m.server + ": " + m.text;
            const int level = m.type == 1 ? 2 : m.type == 2 ? 1 : 0;
            if (!m.serial) {
                notify(text, level);
                continue;
            }
            if (m.actions.empty()) {
                notify(text, level);
                lsp_->answer_message(m.serial, -1, {});
                continue;
            }
            const u64 serial = m.serial;
            std::vector<std::string> actions = std::move(m.actions);
            const std::string prompt = m.text;
            if (actions.size() == 1)
                notify_act(text, level, actions[0], [this, serial, actions] { lsp_->answer_message(serial, 0, actions); });
            else
                notify_act(text, level, "Choose\xE2\x80\xA6", [this, serial, actions, prompt] {
                    find_choose_item(prompt, actions, [this, serial, actions](int i) { lsp_->answer_message(serial, i, actions); });
                });
        }
        // Those servers are out; another one for the language may do.
        for (std::string& name : lsp_->take_failed()) a.failed.push_back(std::move(name));
        for (const Lsp::Missing& m : lsp_->take_missing())
            if (a.said_missing.insert(m.language + "@" + m.host).second) {
                // (Each server there by its program, as here: the entries' names are what the worker knows them by.)
                std::vector<std::string> programs;
                const std::vector<LspServer> all = lsp_server_list(cfg_.lsp_servers, cfg_.lsp_ghost);
                for (const std::string& n : m.names) {
                    const auto it = std::ranges::find(all, n, &LspServer::name);
                    programs.push_back(it != all.end() && !it->command.empty() ? program_of(*it) : n);
                }
                notify(no_server_installed(language_name(m.language, cfg_.grammars), programs, m.host), 1);
            }
        a.tried.clear();
        if (lsp_doc_ && !lsp_->is_open(lsp_doc_->id)) {
            lsp_doc_ = nullptr;
            lsp_close(kPopAll);
        }
        lsp_pending_ = true;  // (and the tabs it had, or that waited for one to come up, are offered another)
        dirty_ = true;
    }
    if (news & (Lsp::kDiagnostics | Lsp::kHints | Lsp::kTokens | Lsp::kProgress | Lsp::kLenses)) dirty_ = true;
    if (news & Lsp::kLenses) assist_->lens_key[0] = ~0ull;  // (drawn again)
    if ((news & (Lsp::kState | Lsp::kProgress)) && a.lens_partial != lsp_->partial()) {
        a.lens_partial = lsp_->partial();
        a.lens_reask = true;  // (the counts it had asked again, or none)
    }
    if (news & Lsp::kDiagnostics) {  // (the gutter's marks of fixes, looked at again)
        a.action_lines.clear();
        ++lsp_marks_gen_;
    }
    if (news & Lsp::kWatchers) lsp_files_watch();
    if (news & Lsp::kInline) {  // (ghost text: kept where it is still for the place asked about, and the text then)
        a.ghosts.clear();
        a.ghost_pick = 0;
        const Editor& ed = pane_->doc->ed;
        if (pane_->doc->id == a.ghost_doc && ed.revision() == a.ghost_rev && ed.cursor() == a.ghost_at && !ed.has_selection()) {
            const u64 at = a.ghost_at;
            for (const Lsp::InlineItem& it : lsp_->inline_items()) {
                if (it.start > at || it.end < at || it.end > ed.buf.size()) continue;
                // (What it replaces before the cursor is what is typed there already: the rest is what goes in.)
                const std::string typed = ed.buf.text(it.start, at - it.start);
                std::string text = it.snippet ? snippet_plain(it.text) : it.text;
                if (!text.starts_with(typed)) continue;
                text.erase(0, typed.size());
                if (text.empty() && it.end == at) continue;
                if (std::ranges::any_of(a.ghosts, [&](const Assist::Ghost& g) { return g.text == text && g.end == it.end; })) continue;
                a.ghosts.push_back({std::move(text), it.end});
            }
        }
        dirty_ = true;
    }
    if ((news & Lsp::kCompletion) && a.comp_pending) {
        a.comp_pending = false;
        if (!filter_completions()) lsp_close(kPopCompletion);
        dirty_ = true;
    } else if (news & Lsp::kCompletion) {
        dirty_ = true;  // (an item's documentation filled in)
    }
    if (news & Lsp::kInspect) lab_inspected();  // (the Inspector's answers: apptargets.cpp)
    if ((news & Lsp::kHover) && a.hover_pending && lsp_->hover_offset() == a.hover_off) {
        a.hover_pending = false;
        const std::vector<InfoLine>& lines = lsp_->hover_lines();
        if (!lines.empty()) {
            if (!a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
            // Drawn to be read at a glance: the heading's kind quiet and its
            // name bold in the colour the editor gives that kind of name; the
            // declaration, types and parameters in the code's colours; the
            // labels of the rest ("Type:", "provided by") quiet.
            const Doc& doc = *pane_->doc;
            const std::string lang = doc.syntax.language();
            const ThemeColors tc = cfg_.theme(dark());
            auto ink_of = [&](std::string_view cap) -> std::array<u32, 2> {
                const std::vector<std::string>& names = doc.syntax.style_names();
                for (std::string_view c = cap; !c.empty(); c = c.substr(0, c.rfind('.') == std::string_view::npos ? 0 : c.rfind('.'))) {
                    for (size_t k = 1; k < names.size() && k < 256; ++k)
                        if (names[k] == c && doc.style_bits[k]) return {(doc.style_bits[k] >> kCellInkShift) & 31u, (doc.style_bits[k] >> Font::kStyleShift) & (Font::kStyles - 1)};
                    if (c.find('.') == std::string_view::npos) break;
                }
                const Rgb want = tc.syntax_color(cap);
                for (u32 k = 1; k < kInkSyntaxEnd; ++k)
                    if (theme_.palette[k][0] == want.r && theme_.palette[k][1] == want.g && theme_.palette[k][2] == want.b) return {k, 0};
                return {0, 0};
            };
            auto code_runs = [&](std::string_view code, size_t at, std::vector<std::array<u32, 3>>* runs) {
                const auto caps = code_captures(lang, code);
                if (caps.empty()) {
                    runs->push_back({static_cast<u32>(at + code.size()), 0, 0});
                    return;
                }
                for (const auto& [end, cap] : caps) {
                    const std::array<u32, 2> k = cap.empty() ? std::array<u32, 2>{0, 0} : ink_of(cap);
                    runs->push_back({static_cast<u32>(at + end), k[0], k[1]});
                }
            };
            bool headed = false, in_params = false;
            for (const InfoLine& l : lines) {
                Line out;
                out.text = l.text;
                out.rule = l.kind == InfoLine::kRule;
                const std::string_view t = l.text;
                if (l.kind == InfoLine::kHeading) {
                    out.ink = ink::kHeading.ink;
                    out.style = ink::kHeading.style;
                    // ("function step", "field mass", "class Body": the kind, then the name.)
                    if (const size_t sp = t.find(' '); !headed && sp != std::string_view::npos && sp < 24 && t.find(' ', sp + 1) == std::string_view::npos) {
                        static const std::pair<std::string_view, std::string_view> kKinds[] = {
                            {"function", "function"}, {"method", "function.method"}, {"constructor", "constructor"}, {"destructor", "function.method"}, {"field", "property"},
                            {"property", "property"}, {"variable", "variable"}, {"param", "variable.parameter"}, {"parameter", "variable.parameter"}, {"class", "type"},
                            {"struct", "type"}, {"union", "type"}, {"enum", "type"}, {"type-alias", "type"}, {"typedef", "type"}, {"type", "type"}, {"concept", "type"},
                            {"macro", "function.macro"}, {"namespace", "module"}, {"enumerator", "constant"}, {"constant", "constant"}, {"template", "type"}};
                        std::string_view cap = "variable";
                        for (const auto& [k, c] : kKinds)
                            if (t.substr(0, sp) == k) cap = c;
                        std::array<u32, 2> k = ink_of(cap);
                        out.runs = {{static_cast<u32>(sp + 1), kInkMuted, 0}, {static_cast<u32>(t.size()), k[0], k[1] | Font::kBold}};
                    }
                    headed = true;
                } else if (l.kind == InfoLine::kCode) {
                    code_runs(t, 0, &out.runs);
                } else if (l.kind == InfoLine::kProse) {
                    // (clangd's facts, a label and a value; a parameter of the list after "Parameters:".)
                    static const std::string_view kCodeAfter[] = {"Type: ", "\xE2\x86\x92 ", "Value = ", "Value: "};
                    static const std::string_view kQuiet[] = {"provided by ", "Provided by ", "Parameters", "Template parameters", "Size: ", "Offset: ", "Passed ", "// In "};
                    bool done = false;
                    for (const std::string_view lead : kCodeAfter)
                        if (!done && t.starts_with(lead) && t.size() > lead.size()) {
                            out.runs.push_back({static_cast<u32>(lead.size()), kInkMuted, 0});
                            code_runs(t.substr(lead.size()), lead.size(), &out.runs);
                            done = true;
                        }
                    if (!done && in_params && t.starts_with("- ")) {
                        out.runs.push_back({2, kInkMuted, 0});
                        code_runs(t.substr(2), 2, &out.runs);
                        done = true;
                    }
                    for (const std::string_view lead : kQuiet)
                        if (!done && t.starts_with(lead)) {
                            const size_t colon = t.find(": ");
                            if (lead.ends_with(": ") && colon != std::string_view::npos) out.runs = {{static_cast<u32>(colon + 2), kInkMuted, 0}, {static_cast<u32>(t.size()), 0, 0}};
                            else out.ink = kInkMuted;
                            done = true;
                        }
                    if (t.starts_with("Parameters") || t.starts_with("Template parameters")) in_params = true;
                    else if (!t.starts_with("- ")) in_params = false;
                } else {
                    in_params = false;
                }
                a.hover_lines.push_back(std::move(out));
            }
            a.hover_open = true;
            dirty_ = true;
        } else if (a.hover_at_cursor && !a.hover_open && pane_->doc->ed.cursor() == a.hover_off) {
            docs().lookup(a.hover_off);  // (K, and the server has nothing to say: the word's man page or pydoc)
        }
    }
    if (news & Lsp::kSignature) {
        const bool open = !lsp_->signature_info().empty();
        if (open || a.sig_open) dirty_ = true;
        a.sig_open = open;
    }
    if ((news & Lsp::kDefinition) && peek_pending_) {  // (asked for a peek: the place in a box, apppeek.cpp)
        peek_pending_ = false;
        peek_show(lsp_->definition_target());
    } else if (news & Lsp::kDefinition) {
        goto_definition();
    }
    if ((news & Lsp::kLink) && a.link_pending) {
        const bool click = a.link_pending == 2;
        a.link_pending = 0;
        const LspLink& l = lsp_->link_target();
        if (l.found) link_follow(l);
        else link_unlinked(a.link_off, std::exchange(a.link_word, {}), click);
    }

    // References: in a list, the file, the line and its text, as Search in files has them.
    if ((news & Lsp::kReferences) && a.refs_pending) {
        a.refs_pending = false;
        lsp_show_places(lsp_->reference_list(), "Reference");
        dirty_ = true;
    }

    // Implementations and the like: one gone to, several listed.
    if ((news & Lsp::kPlaces) && a.rename_checking) {
        const bool defined = a.rename_checking == 2;
        a.rename_checking = 0;
        lsp_rename_checked(lsp_->place_list(), defined);
    }
    if ((news & Lsp::kPlaces) && a.places_pending) {
        a.places_pending = false;
        static const char* const kWords[] = {"Implementation", "Type definition", "Declaration", "Definition"};
        lsp_show_places(lsp_->place_list(), kWords[static_cast<u8>(lsp_->place_kind())]);
    }
    if ((news & Lsp::kSwitch) && a.switch_pending) {
        a.switch_pending = false;
        const std::string other = lsp_->switch_target();
        if (other.empty()) other_half_open(pane_->doc->ed.path);  // (clangd did not know: looked for beside it)
        else if (remember_place(), !open_path(other.c_str())) notify("Cannot open " + other);
    }
    if ((news & Lsp::kHierarchy) && a.hier_waiting) hier_take();
    if (news & Lsp::kCounts) {
        for (const Lsp::RefCount& r : lsp_->take_counts())
            if (const auto it = a.lens_pending.find(r.offset); r.tag == a.lens_tag && it != a.lens_pending.end()) {
                a.lens_counts[it->second] = r.count;
                a.lens_pending.erase(it);
                a.lens_due_ns = now_ns();  // (room for another to be asked, if any on show is still to be)
            }
        a.lens_key[0] = ~0ull;  // (drawn again)
        dirty_ = true;
    }
    // (An empty outline, as a server gives while it starts or indexes: the
    // syntax tree's definitions instead, where it has some.)
    auto outline_of = [&](bool* from_tree) {
        std::vector<LspSymbol> list = lsp_->outline_list();
        *from_tree = false;
        if (!list.empty() || lsp_doc_ != pane_->doc) return list;
        Doc& d = *pane_->doc;
        SyntaxStructure all;
        if (d.syntax.active() && d.syntax.ask_all(d.ed.buf, &all)) list = tree_symbols(d, all);
        *from_tree = !list.empty();
        return list;
    };
    if ((news & Lsp::kOutline) && a.outline_dock) {  // (the docked Outline's: appright.cpp)
        a.outline_dock = false;
        bool tree = false;
        right_outline_take(outline_of(&tree), true);
    }
    if ((news & Lsp::kOutline) && a.outline_pending) {
        a.outline_pending = false;
        bool tree = false;
        std::vector<LspSymbol> list = outline_of(&tree);
        if (tree) notify(lsp_->server_name() + " gave no symbols (yet): these are the syntax tree's");
        outline_show(std::move(list), ~0ull);
    }
    if ((news & Lsp::kSymbols) && find_everywhere_open()) {  // (Search everywhere's)
        a.symbol_rows = lsp_->found_symbols();
        find_everywhere_rebuild();
    } else if ((news & Lsp::kSymbols) && a.symbols_live) {
        if (!find_open_) {
            a.symbols_live = false;
        } else {
            a.symbol_rows = lsp_->found_symbols();
            // (Those of the kinds asked for, and in the project folder unless dependencies are wanted.)
            const std::string* top = panel_root();
            const std::string inside = (top ? *top : default_workdir()) + "/";
            std::erase_if(a.symbol_rows, [&](const LspSymbol& y) {
                return (a.symbol_kinds && !(a.symbol_kinds & symbol_kind_bit(y))) || (!a.symbol_deps && !y.path.starts_with(inside));
            });
            std::vector<std::string> items;
            const std::string* root = panel_root();
            for (const LspSymbol& y : a.symbol_rows) {
                std::string row = y.name;
                if (const char* k = symbol_kind_name(y.kind); *k) row += std::string("  \xC2\xB7 ") + k;
                if (!y.container.empty()) row += "  in " + y.container;
                row += "  \xC2\xB7 " + shown_name(y.path, root) + ":" + std::to_string(y.line + 1);
                items.push_back(std::move(row));
            }
            find_set_items(std::move(items));
        }
    }
    if (news & Lsp::kHighlights) {
        a.uses = lsp_->highlights();
        std::ranges::sort(a.uses);
        a.uses_doc = a.uses_ask_doc;  // (an answer to text since changed is never shown)
        a.uses_rev = a.uses_ask_rev;
        dirty_ = true;
    }

    // Rename: the name the server says can be renamed, then a new one for it.
    if ((news & Lsp::kRenameRange) && a.rename_pending) {
        a.rename_pending = false;
        if (lsp_->rename_lo() >= lsp_->rename_hi() || lsp_->front() != a.rename_doc) {
            notify(lsp_->rename_error().empty() ? std::string("Nothing to rename here") : lsp_->rename_error().starts_with("Cannot rename") ? lsp_->rename_error() : "Cannot rename: " + lsp_->rename_error());
        } else {
            const std::string was = lsp_->rename_placeholder();
            a.rename_off = lsp_->rename_lo();
            find_choose(kFindInput, "Rename " + was + " to", was, [this, was](const std::string& name) {
                Assist& x = *assist_;
                if (name.empty() || name == was) return;
                if (!lsp_->can_rename() || lsp_->front() != x.rename_doc) return notify("The file changed: rename again");
                x.rename_to = name;
                x.rename_pending = true;
                lsp_->rename(x.rename_off, name);
            });
        }
    }
    if ((news & Lsp::kRename) && a.rename_pending) {
        a.rename_pending = false;
        const LspWorkspaceEdit& e = lsp_->rename_edit();
        if (!lsp_->rename_error().empty()) {
            notify(lsp_->rename_error().starts_with("Cannot rename") ? lsp_->rename_error() : "Cannot rename: " + lsp_->rename_error());
        } else if (e.empty()) {
            notify("Nothing to rename");
        } else if (std::exchange(a.rename_preview, false)) {
            // Each edit as a hit of a results tab: dd drops one, "Replace in
            // the hits left" makes those left.
            std::vector<ResultHit> hits;
            for (const LspFileEdit& f : e.files)
                for (size_t k = 0; k < f.edits.size(); ++k) {
                    const LspTextEdit& t = f.edits[k];
                    ResultHit h;
                    h.path = f.path;
                    h.line = t.l0;
                    h.col = t.c0;
                    h.len = t.l1 == t.l0 && t.c1 > t.c0 ? t.c1 - t.c0 : 0;
                    h.label = "\xE2\x86\x92 " + t.text;
                    h.tag = static_cast<u32>(k);
                    hits.push_back(std::move(h));
                }
            results_show_edit("Rename to " + a.rename_to, std::move(hits), std::make_shared<LspWorkspaceEdit>(e));
        } else {
            // What it changes, file by file: Enter makes the change.
            size_t edits = 0;
            for (const LspFileEdit& f : e.files) edits += f.edits.size();
            std::vector<std::string> items;
            const bool partial = lsp_->partial();  // (said in the box, and once it is done)
            items.push_back("Rename to " + a.rename_to + ": " + std::to_string(edits) + (edits == 1 ? " edit in " : " edits in ") + std::to_string(e.files.size()) +
                            (e.files.size() == 1 ? " file" : " files") + (partial ? " (open files only)" : ""));
            const std::string* root = panel_root();
            for (const LspFileEdit& f : e.files)
                items.push_back(shown_name(f.path, root) + "  " + std::to_string(f.edits.size()) + (f.edits.size() == 1 ? " edit" : " edits"));
            // (Each open file it changes, as its text is now: the change is
            // about that text, and is not made to one typed in since.)
            std::vector<std::pair<u64, u64>> revs;
            for (const LspFileEdit& f : e.files)
                if (const Doc* d = lsp_edit_doc(f.path)) revs.emplace_back(d->id, d->ed.revision());
            auto edit = std::make_shared<LspWorkspaceEdit>(e);
            find_choose_item("Rename", std::move(items), [this, edit, revs, partial](int) {
                std::vector<u64> clean, dirty;  // (the open files it changes: saved with it, unless they had changes of their own)
                for (const auto& [id, rev] : revs) {
                    const Doc* d = find_doc(id);
                    if (!d || d->ed.revision() != rev) return notify("Cannot rename: the text changed meanwhile");
                    (d->ed.modified() ? dirty : clean).push_back(id);
                }
                std::string said;
                lsp_apply(*edit, &said);
                if (partial) said.insert(std::min(said.find(';'), said.size()), " (open files only)");  // (after how much changed)
                auto unchanged = [&](u64 id) {  // (one it could not change: read only, or still loading)
                    const Doc* d = find_doc(id);
                    return !d || std::ranges::count(revs, std::pair<u64, u64>{id, d->ed.revision()}) > 0;
                };
                std::erase_if(clean, unchanged);
                std::erase_if(dirty, unchanged);
                said += save_changed(clean, dirty);
                notify("Renamed: " + said);
            });
        }
    }

    // Formatting: made as one step that undo takes back.
    if ((news & Lsp::kFormat) && a.format_pending) {
        a.format_pending = false;
        const bool only = std::exchange(format_changed_, false);  // (the changed lines only)
        Doc* d = find_doc(lsp_->format_key());
        const std::vector<Lsp::ByteEdit>& edits = lsp_->format_edits();
        if (!d) {
        } else if (lsp_->format_failed()) {
            notify("Not formatted: the file changed meanwhile, or the server would not");
        } else if (edits.empty()) {
            if (!a.format_quiet) notify("Nothing to format");
        } else if (only && [&] {  // (the changed lines only: the formatted text, and those of it)
                       std::vector<Change> c;
                       for (const Lsp::ByteEdit& e : edits) c.push_back({e.start, e.end, e.text});
                       sort_changes(c);
                       std::string text = d->ed.buf.text(0, d->ed.buf.size());
                       for (auto x = c.rbegin(); x != c.rend(); ++x)
                           if (x->end <= text.size() && x->start <= x->end) text.replace(x->start, x->end - x->start, x->text);
                       return format_only_changed(*d, text);
                   }()) {
            if (!a.format_quiet) notify("Formatted the changed lines");
        } else {
            std::vector<Change> c;
            for (const Lsp::ByteEdit& e : edits) c.push_back({e.start, e.end, e.text});
            sort_changes(c);
            Editor& ed = d->ed;
            u64 cur = ed.cursor();
            ed.begin_group();
            for (const Change& x : c) {
                if (x.end > ed.buf.size()) continue;
                ed.replace(x.start, x.end, x.text);
                if (x.end <= cur) cur = cur + x.text.size() - (x.end - x.start);
                else if (x.start < cur) cur = x.start + std::min<u64>(x.text.size(), cur - x.start);
            }
            ed.end_group();
            ed.move_to(std::min(cur, ed.buf.size()), false);
            for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
            if (!d->indent_chosen) d->indent_rev = ~0ull;  // (indented as the formatter does now: guessed again)
            if (!a.format_quiet) notify("Formatted");
            if (cfg_.modal) vim_attach();
        }
        dirty_ = true;
    }

    // Code actions: a menu; a resolved one, its edit made.
    if ((news & Lsp::kActions) && (a.actions_pending || a.resolving)) {
        const bool resolved = a.resolving;
        a.actions_pending = a.resolving = false;
        const std::vector<LspAction>& acts = lsp_->actions();
        const bool quiet = std::exchange(a.resolving_quiet, false);
        if (resolved) {
            if (!acts.empty() && !acts[0].disabled.empty()) {
                if (!quiet) notify(acts[0].title + ": " + acts[0].disabled);
            } else if (!acts.empty()) {
                std::string said;
                if (!acts[0].edit.empty()) lsp_apply(acts[0].edit, &said);
                if (quiet) {
                } else if (!acts[0].command.empty()) {
                    if (!client_command(acts[0].command, acts[0].server)) lsp_->execute(acts[0]);
                } else {
                    notify(acts[0].title);
                }
            }
        } else if (!a.source_kind.empty()) {  // (one kind, made at once: Organize imports, Fix all, or before a save)
            const std::string kind = std::exchange(a.source_kind, {});
            const bool still = std::exchange(a.source_quiet, false);
            const LspAction* pick = nullptr;
            for (const LspAction& x : acts)
                if (x.disabled.empty() && (x.kind == kind || x.kind.starts_with(kind + "."))) {
                    pick = &x;
                    break;
                }
            if (!pick) {
                if (!still) notify(kind == "source.organizeImports" ? "Nothing to organize in the imports" : kind == "source.fixAll" ? "Nothing to fix in this file" : "No " + kind + " here", 1);
            } else if (pick->edit.empty() && pick->command.empty() && !pick->resolve.empty()) {  // (its edit filled in when asked)
                a.resolving = true;
                a.resolving_quiet = still;
                lsp_->resolve_action(*pick);
            } else {
                std::string said;
                if (!pick->edit.empty()) lsp_apply(pick->edit, &said);
                if (still) {  // (before a save: a command's edit would come after the file is written)
                } else if (!pick->command.empty()) {
                    if (!client_command(pick->command, pick->server)) lsp_->execute(*pick);
                } else {
                    notify(pick->title);
                }
            }
        } else if (lsp_->front() != a.actions_doc || (acts.empty() && lsp_imports_missing().empty() && lsp_headers_missing().empty())) {
            a.actions_only = 0;
            notify("No actions here");
        } else {
            // (Of one sort only: the refactorings, or the fixes that add an #include.)
            std::vector<LspAction> some;
            const u8 only = std::exchange(a.actions_only, 0);
            for (const LspAction& x : acts) {
                const bool include = x.title.find("#include") != std::string::npos || x.title.starts_with("Include ") || x.title.starts_with("Add include");
                if (only == 0 || (only == 1 && x.kind.starts_with("refactor")) || (only == 2 && include)) some.push_back(x);
            }
            // (blit's own: an import on the cursor's line the server could
            // not resolve, its package added to the project, first.)
            if (only == 0) {
                std::vector<LspAction> own;
                for (const std::string& m : lsp_imports_missing()) {
                    LspAction x;
                    x.title = "Add the import's package to the project (" + m + ")";
                    x.kind = "quickfix";
                    x.command = R"({"command":"blit.addPackage","arguments":[)";
                    json::quote(x.command, m);
                    x.command += "]}";
                    own.push_back(std::move(x));
                }
                for (const std::string& h : lsp_headers_missing()) {  // (a firmware project's header not found: a library that has it)
                    LspAction x;
                    x.title = "Add a library for " + h + " to the project\xE2\x80\xA6";
                    x.kind = "quickfix";
                    x.command = R"({"command":"blit.addLibrary","arguments":[)";
                    json::quote(x.command, include_wanted("#include <" + h + ">"));
                    x.command += "]}";
                    own.push_back(std::move(x));
                }
                some.insert(some.begin(), own.begin(), own.end());
                // (And the page explaining the rule of each problem on the
                // cursor's line that names one: Ruff's, clang-tidy's.)
                std::vector<std::string> pages;
                const Buffer& b = pane_->doc->ed.buf;
                for (const Diagnostic& x : lsp_->diagnostics())
                    if (!x.href.empty() && x.start <= b.size() && b.line_of(x.start) == pane_->cur_line && std::ranges::find(pages, x.href) == pages.end()) {
                        pages.push_back(x.href);
                        LspAction r;
                        r.title = "Open the rule's documentation (" + (x.code.empty() ? x.source : x.code) + ")";
                        r.kind = "blit.rule";
                        r.command = R"({"command":"blit.openRule","arguments":[)";
                        json::quote(r.command, x.href);
                        r.command += "]}";
                        some.push_back(std::move(r));
                    }
            }
            if (some.empty()) notify(only == 1 ? "No refactorings here" : "No #include to add here (on a name the compiler does not know)");
            std::vector<std::string> items;
            bool fixes = false;
            for (const LspAction& x : some) {
                items.push_back(x.title + (x.disabled.empty() ? "" : " (" + x.disabled + ")"));
                fixes = fixes || x.kind.starts_with("quickfix");
            }
            if (fixes && std::find(a.action_lines.begin(), a.action_lines.end(), pane_->cur_line) == a.action_lines.end()) {
                a.action_lines.push_back(pane_->cur_line);
                ++lsp_marks_gen_;
            }
            auto list = std::make_shared<std::vector<LspAction>>(some);
            auto run = [this, list](int i) {
                Assist& x = *assist_;
                if (i < 0 || static_cast<size_t>(i) >= list->size()) return;
                const LspAction& act = (*list)[static_cast<size_t>(i)];
                if (!act.disabled.empty()) return notify(act.title + ": " + act.disabled);
                if (!act.resolve.empty()) {  // (the server fills in its edit when asked)
                    x.resolving = true;
                    lsp_->resolve_action(act);
                    return;
                }
                std::string said;
                if (!act.edit.empty()) lsp_apply(act.edit, &said);
                if (!act.command.empty()) {  // (what it changes, the server asks for, under its own name)
                    if (!client_command(act.command, act.server)) lsp_->execute(act);
                } else {
                    notify(act.title);
                }
            };
            if (some.empty()) {
            } else if (only == 2 && list->size() == 1) {
                run(0);  // (one header to include: included)
            } else {
                find_choose_item(only == 1 ? "Refactor" : only == 2 ? "Include" : "Actions", std::move(items), run);
            }
        }
        dirty_ = true;
    }

    // A server asks for a file to be shown (slang-server's Go to Instantiation): there.
    if (news & Lsp::kShow) {
        bool at = false, utf16 = false, external = false;
        const LspLocation& l = lsp_->show_document(&at, &utf16, &external);
        if (external) {
            notify("A language server asks to open " + l.path);
        } else if (at) {
            lsp_go_place(l.path, l.line, l.character, utf16);
        } else {
            go_to_place(l.path, 1, 0);
        }
        dirty_ = true;
    }

    // A command run for its answer: the places it names, else what it says.
    if (news & Lsp::kRaw) script_lsp_answers();  // (blit.lsp.request's)
    if ((news & Lsp::kCommand) && !a.command_asked.empty()) {
        const std::string name = std::exchange(a.command_asked, {});
        if (auto then = std::exchange(a.command_then, {})) then(lsp_->command_result(), lsp_->command_failed());
        else command_answer(name, lsp_->command_result(), lsp_->command_failed(), lsp_->counts_utf16(a.command_server));
    }

    // A server asks for an edit to be made (a command's).
    if (news & Lsp::kApplyEdit) {
        LspWorkspaceEdit e;
        std::string label, said;
        while (lsp_->take_apply(&e, &label)) {
            lsp_->answer_apply(lsp_apply(e, &said));
            if (!label.empty()) notify(label);
        }
        dirty_ = true;
    }
}

// ---------------------------------------------------------------- changes to files

// A workspace edit (a rename, a fix): a file open in a tab is changed there,
// as one step that undo takes back; any other is read, changed and written,
// here or on another machine, what it had kept for "Undo the last change to
// files". All or nothing: each file is read, changed and looked at first,
// and if one cannot be (read-only, not readable, still loading), none is
// changed; one whose write then fails has those written before it put
// back. *said: how much changed, in words.
bool App::lsp_apply(const LspWorkspaceEdit& e, std::string* said) {
    size_t edits = 0, files = 0;
    std::vector<std::string> failed;
    std::vector<FilesUndo::File> closed;
    for (const LspFileEdit& f : e.files) {
        if (const Doc* d = lsp_edit_doc(f.path)) {
            if (d->read_only || d->loading) failed.push_back(std::string(base_name(f.path)) + (d->read_only ? " (read only)" : " (still loading)"));
            continue;
        }
        std::string text;
        if (!fs_read(f.path, &text, 64u << 20)) {
            failed.push_back(std::string(base_name(f.path)) + " (cannot be read)");
            continue;
        }
        std::vector<Change> c;
        for (const LspTextEdit& t : f.edits) {
            const u64 a0 = Lsp::offset_in(text, t.l0, t.c0, e.utf16), a1 = Lsp::offset_in(text, t.l1, t.c1, e.utf16);
            if (a1 >= a0) c.push_back({a0, a1, t.text});
        }
        if (c.empty()) continue;
        sort_changes(c);
        std::string out = text;
        for (const Change& x : c) out.replace(x.start, x.end - x.start, x.text);
        closed.push_back({f.path, std::move(text), std::move(out)});
        edits += c.size();
        ++files;
    }
    if (failed.empty()) files_write(closed, true, &failed);
    if (!failed.empty()) {
        *said = "nothing changed, as " + std::to_string(failed.size()) + (failed.size() == 1 ? " file cannot be: " : " files cannot be: ") + files_said(failed);
        if (!e.unsupported.empty()) *said += "; not done either: " + e.unsupported;
        return false;
    }
    FilesUndo undo{"the language server's edit", std::move(closed), {}};
    for (const LspFileEdit& f : e.files) {
        Doc* d = lsp_edit_doc(f.path);
        if (!d) continue;
        std::vector<Change> c;
        for (const LspTextEdit& t : f.edits) {
            const u64 a0 = Lsp::offset_at(d->ed.buf, t.l0, t.c0, e.utf16), a1 = Lsp::offset_at(d->ed.buf, t.l1, t.c1, e.utf16);
            if (a1 >= a0) c.push_back({a0, a1, t.text});
        }
        if (c.empty()) continue;
        sort_changes(c);
        Editor& ed = d->ed;
        const u64 before = ed.save_point();
        u64 cur = ed.cursor();
        ed.begin_group();
        for (const Change& x : c) {
            ed.replace(x.start, x.end, x.text);
            if (x.end <= cur) cur = cur + x.text.size() - (x.end - x.start);
            else if (x.start < cur) cur = x.start + std::min<u64>(x.text.size(), cur - x.start);
        }
        ed.end_group();
        ed.move_to(std::min(cur, ed.buf.size()), false);
        undo.open.push_back({d->id, before, ed.save_point(), false});
        edits += c.size();
        ++files;
    }
    const bool closed_changed = !undo.files.empty();
    if (closed_changed || undo.open.size() > 1) files_undo_ = std::move(undo);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    if (cfg_.modal) vim_attach();
    find_stale();
    dirty_ = true;
    *said = std::to_string(edits) + (edits == 1 ? " edit in " : " edits in ") + std::to_string(files) + (files == 1 ? " file" : " files");
    if (!e.unsupported.empty()) *said += "; not done: " + e.unsupported;
    return true;
}

Doc* App::lsp_edit_doc(const std::string& path) {
    if (const u64 key = lsp_->key_of(path))
        if (Doc* d = find_doc(key)) return d;
    Pane* where = nullptr;
    size_t at = 0;
    return find_open(is_remote(path) ? path : full_path(path), &where, &at) ? where->docs[at].get() : nullptr;
}

// ---------------------------------------------------------------- references, rename, formatting, actions

void App::lsp_references() {
    Assist& a = *assist_;
    if (!lsp_->ready() || !lsp_->can_references()) {
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + " does not find references" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    a.refs_pending = true;
    lsp_->references(pane_->doc->ed.cursor());
}

// Alt+Shift+F12: where the definition is, asked for a peek (apppeek.cpp).
void App::peek_open() {
    Assist& a = *assist_;
    if (!lsp_->ready() || !lsp_->can_define()) {
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + " does not find definitions" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    peek_pending_ = true;
    lsp_->definition(pane_->doc->ed.cursor());
}

// The next (or previous) of the references found, round the ends. False
// when there is no list for F4 to go through.
bool App::lsp_step(int by) {
    Assist& a = *assist_;
    if (a.refs_picker && !find_open_) a.refs_picker = false;
    if (find_open_ && !a.refs_picker) a.refs_live = false;
    if (!a.refs_live || a.refs.empty()) return false;
    const i64 n = static_cast<i64>(a.refs.size());
    a.refs_at = a.refs_at < 0 ? (by < 0 ? n - 1 : 0) : ((a.refs_at + by) % n + n) % n;
    const LspPlace& p = a.refs[static_cast<size_t>(a.refs_at)];
    const u64 key = lsp_->key_of(p.path);
    Pane* where = nullptr;
    size_t at = 0;
    // (A column as the server counts, found in a file whose text could not be
    // read then: worked out against its text, here or once it has come.)
    auto column = [&p](const Doc& d) -> u64 {
        if (!p.utf16 || p.line >= d.ed.buf.line_count()) return p.col;
        return Lsp::offset_at(d.ed.buf, p.line, p.col, true) - d.ed.buf.line_start(p.line);
    };
    if (key && find_doc(key, &where, &at)) {
        remember_place();
        focus_pane(where);
        tab_show(at);
        show_place(p.line, column(*where->docs[at]));
    } else if (!go_to_place(p.path, p.line + 1, p.col + 1)) {
        return true;
    } else if (p.utf16) {
        Doc& d = *pane_->doc;
        if (d.loading) d.goto_utf16 = true;  // (goto_col is p.col: show_place)
        else show_place(p.line, column(d));
    }
    notify(a.refs_word + " " + std::to_string(a.refs_at + 1) + " of " + std::to_string(n));
    return true;
}

// Places a server found, in the list References has (F4 then steps through
// them): with one, it is gone to straight away (references are always listed).
// What a reference does with the name, read from its line: 1 writes it (an
// assignment's left side, ++ or -- on it, a declaration with a value), 2
// calls it (a "(" after it), 0 reads it. (Where the line's bytes are not
// known, another machine's counted in UTF-16, a read.)
static int reference_kind(const LspPlace& p) {
    const std::string_view t = p.text;
    if (p.utf16 || p.end_col > t.size() || p.col >= p.end_col) return 0;
    std::string_view after = t.substr(p.end_col), before = t.substr(0, p.col);
    while (!after.empty() && (after.front() == ' ' || after.front() == '\t')) after.remove_prefix(1);
    while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1);
    if (after.starts_with("(")) return 2;
    // (A template's arguments before the call: name<int>(...).)
    if (after.starts_with("<")) {
        const size_t close = after.find('>');
        if (close != std::string_view::npos && after.substr(close + 1).starts_with("(") && after.substr(0, close).find_first_of(";=") == std::string_view::npos) return 2;
    }
    if (after.starts_with("++") || after.starts_with("--") || before.ends_with("++") || before.ends_with("--")) return 1;
    static constexpr std::string_view kOps[] = {"+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", ":=", "**=", "//="};
    for (const std::string_view op : kOps)
        if (after.starts_with(op)) return 1;
    if (after.starts_with("=") && !after.starts_with("==") && !after.starts_with("=>")) return 1;
    // (A typed declaration with a value: "x: int = 3", "let x: T = ...".)
    if (after.starts_with(":") && !after.starts_with("::")) {
        const size_t eq = after.find('=');
        if (eq != std::string_view::npos && after.substr(eq).substr(0, 2) != "==" && after.substr(0, eq).find_first_of("(){};") == std::string_view::npos) return 1;
    }
    return 0;
}

void App::lsp_show_places(std::vector<LspPlace> list, const std::string& word) {
    Assist& a = *assist_;
    a.refs = std::move(list);
    a.refs_at = -1;
    a.refs_word = word;
    std::string lower = word;
    lower[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lower[0])));
    const bool partial = word == "Reference" && lsp_->partial();  // (the server knows the open files only: said in the heading)
    if (a.refs.empty()) {
        a.refs_live = false;
        notify(word == "Reference" ? std::string("No references found") + (partial ? " (open files only)" : "") : "No " + lower + " found");
        return;
    }
    if (a.refs.size() == 1 && word != "Reference") {
        a.refs_live = true;
        a.refs_picker = false;
        lsp_step(1);
        a.refs_live = false;
        return;
    }
    std::vector<std::string> items;
    const std::string* root = panel_root();
    auto row_of = [&](const LspPlace& p) {
        std::string_view text = p.text;
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
        return shown_name(p.path, root) + ":" + std::to_string(p.line + 1) + "  " + std::string(text);
    };
    // References: under a heading for each kind there is, where there is
    // more than one: where the name is written (assigned, ++), called, and
    // only read. (Each row's reference, in the order F4 goes through them.)
    std::vector<int> ref_of;
    std::vector<bool> heads;
    std::vector<int> kinds(a.refs.size(), 0);
    for (size_t i = 0; i < a.refs.size(); ++i) kinds[i] = word == "Reference" ? reference_kind(a.refs[i]) : 0;
    const bool grouped = std::ranges::any_of(kinds, [&](int k) { return k != kinds[0]; });
    static const char* const kGroups[] = {"Reads", "Writes", "Calls"};
    for (const int kind : grouped ? std::initializer_list<int>{1, 2, 0} : std::initializer_list<int>{kinds.empty() ? 0 : kinds[0]}) {
        const auto n = std::ranges::count(kinds, kind);
        if (n == 0) continue;
        if (grouped) {
            items.push_back(std::string(kGroups[kind]) + " (" + std::to_string(n) + ")");
            ref_of.push_back(-1);
            heads.push_back(true);
        }
        for (size_t i = 0; i < a.refs.size(); ++i)
            if (kinds[i] == kind) {
                items.push_back(row_of(a.refs[i]));
                ref_of.push_back(static_cast<int>(i));
                heads.push_back(false);
            }
    }
    const std::string title = (word == "Type definition" ? std::string("Type definitions") : word + "s") + " (" + std::to_string(a.refs.size()) +
                              (partial ? ", open files only)" : ")");
    find_choose_item(title, std::move(items), [this, ref_of](int i) {
        Assist& x = *assist_;
        if (i < 0 || static_cast<size_t>(i) >= ref_of.size() || ref_of[static_cast<size_t>(i)] < 0) return;
        x.refs_at = ref_of[static_cast<size_t>(i)] - 1;
        lsp_step(1);
    });
    if (grouped) find_headings(std::move(heads));
    a.refs_live = a.refs_picker = true;
}

void App::lsp_places(Lsp::PlaceKind kind) {
    Assist& a = *assist_;
    static const char* const kWhat[] = {"implementations", "type definitions", "declarations", "definitions"};
    if (!lsp_->ready() || lsp_doc_ != pane_->doc) {
        if (server_text(*pane_->doc)) notify(why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    if (!lsp_->can_place(kind)) {
        if (kind == Lsp::kDeclaration && lsp_->can_define()) {  // (a server with no declarations: the definition)
            lsp_->definition(pane_->doc->ed.cursor());
            return;
        }
        notify(lsp_->server_name() + " does not find " + kWhat[static_cast<u8>(kind)]);
        return;
    }
    lsp_close(kPopAll);
    a.places_pending = true;
    a.rename_checking = 0;
    lsp_->places(pane_->doc->ed.cursor(), kind);
}

namespace {

// Where the other half of a file is looked for first, in order (a file's
// whole path, without ssh://host for another machine's; and its project's
// folder, or ""): the file of the same name with the other kind of
// extension beside it, then in the include and source folders of the
// folders above it, as far as the project's. False if it has no other half.
struct Halves {
    std::string stem;
    std::span<const std::string_view> exts;  // (the other kind's)
    std::vector<std::string> near;
};
bool halves_of(const std::string& full, const std::string& root, Halves* h) {
    const size_t slash = full.rfind('/'), dot = full.rfind('.');
    if (slash == std::string::npos || dot == std::string::npos || dot < slash) return false;
    const std::string dir = full.substr(0, slash), ext = full.substr(dot);
    h->stem = full.substr(slash + 1, dot - slash - 1);
    const bool header = std::ranges::find(kHeaders, std::string_view(ext)) != std::end(kHeaders);
    const bool source = std::ranges::find(kSources, std::string_view(ext)) != std::end(kSources);
    if (!header && !source) return false;
    h->exts = header ? std::span<const std::string_view>(kSources) : std::span<const std::string_view>(kHeaders);
    for (const std::string_view e : h->exts) h->near.push_back(dir + "/" + h->stem + std::string(e));
    std::string up = dir;
    for (int levels = 0; levels < 4 && !up.empty(); ++levels) {
        for (const char* sub : {"/include/", "/src/", "/source/", "/inc/", "/lib/"})
            for (const std::string_view e : h->exts) h->near.push_back(up + sub + h->stem + std::string(e));
        if (up == root) break;
        const size_t s = up.rfind('/');
        if (s == std::string::npos || s == 0) break;
        up.resize(s);
    }
    return true;
}

// Of the files found in the project with that name, the one whose folder
// shares most of the path with it.
void nearer(const std::string& p, const std::string& full, std::string* best, size_t* best_common) {
    size_t common = 0;
    while (common < p.size() && common < full.size() && p[common] == full[common]) ++common;
    if (common > *best_common) *best = p, *best_common = common;
}

// The same on another machine, on an errand's thread: the places near it
// looked at in one command there, then the project's files of that name
// listed in another. (Each by sh, whatever the login shell there is.)
std::string other_half_there(const std::string& path, const std::string& project) {
    std::string host, full, root_host, root;
    if (!split_remote(path, &host, &full)) return {};
    if (!split_remote(project, &root_host, &root) || root_host != host) root.clear();
    Halves h;
    if (!halves_of(full, root, &h)) return {};
    const std::string at = remote_path(host, full.substr(0, full.rfind('/')));
    std::string cmd = "for p in";
    for (const std::string& p : h.near) cmd += " " + sh_word(p);
    cmd += "; do [ -f \"$p\" ] && { printf '%s\\n' \"$p\"; exit 0; }; done; exit 1";
    std::string out;
    if (fs_run(at, "sh -c " + sh_word(cmd), &out, 30'000) && !out.empty()) return remote_path(host, out.substr(0, out.find('\n')));
    if (root.empty()) return {};
    cmd = "find " + sh_word(root) + " -mindepth 1 \\( -type d \\( -name '.*' -o -name 'build*' -o -name node_modules -o -name out \\) -prune \\) -o \\( -type f \\(";
    for (size_t i = 0; i < h.exts.size(); ++i) cmd += std::string(i ? " -o" : "") + " -name " + sh_word(h.stem + std::string(h.exts[i]));
    cmd += " \\) -print \\) 2>/dev/null | head -n 1000";
    fs_run(at, "sh -c " + sh_word(cmd), &out, 30'000);
    std::string best;
    size_t best_common = 0;
    for (size_t a = 0; a < out.size();) {
        const size_t nl = std::min(out.find('\n', a), out.size());
        if (nl > a) nearer(out.substr(a, nl - a), full, &best, &best_common);
        a = nl + 1;
    }
    return best.empty() ? best : remote_path(host, best);
}

}  // namespace

// The file of the same name with the other kind of extension: beside it;
// then in the include and source folders of the folders above it; then
// anywhere in the project (the nearest to it), a few thousand entries at most.
// (Not another machine's: other_half_open looks for that there.)
std::string App::other_half(const std::string& path) const {
    if (path.empty() || is_remote(path)) return {};
    const std::string full = full_path(path);
    const std::string* root = panel_root();
    Halves h;
    if (!halves_of(full, root ? *root : std::string(), &h)) return {};
    auto is_file = [](const std::string& p) {
        struct stat st;
        return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
    };
    for (const std::string& p : h.near)
        if (is_file(p)) return p;
    // Anywhere in the project: the one whose folder shares most of the path.
    if (!root) return {};
    std::string best;
    size_t best_common = 0, seen = 0;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(*root, std::filesystem::directory_options::skip_permission_denied, ec);
         it != std::filesystem::recursive_directory_iterator() && seen < 20000; it.increment(ec), ++seen) {
        if (ec) break;
        const std::string name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (name.starts_with(".") || name.starts_with("build") || name == "node_modules" || name == "out") it.disable_recursion_pending();
            continue;
        }
        const size_t d = name.rfind('.');
        if (d == std::string::npos || name.substr(0, d) != h.stem) continue;
        if (std::ranges::find(h.exts, std::string_view(name).substr(d)) == h.exts.end()) continue;
        nearer(it->path().string(), full, &best, &best_common);
    }
    return best;
}

// The other half opened, where there is one (and the place left
// remembered); else the bottom line says there is none. Another machine's
// is looked for there, on an errand: it opens when found, if the file is
// still the one in front.
void App::other_half_open(const std::string& path) {
    auto open_it = [this, path](const std::string& other) {
        if (other.empty()) notify("No header or source found for " + std::string(base_name(path)));
        else if (remember_place(), !open_path(other.c_str())) notify("Cannot open " + other);
    };
    if (!is_remote(path)) return open_it(other_half(path));
    const std::string* root = panel_root();
    remote().errand([this, path, project = root ? *root : std::string(), doc = pane_->doc->id, open_it](std::stop_token) -> std::function<void()> {
        std::string other = other_half_there(path, project);
        return [this, path, doc, open_it, other = std::move(other)] {
            if (pane_->doc && pane_->doc->id == doc && pane_->doc->ed.path == path) open_it(other);
        };
    });
}

void App::lsp_switch_header() {
    Assist& a = *assist_;
    const std::string& path = pane_->doc->ed.path;
    if (path.empty()) return notify("This file has no name yet");
    if (lsp_->ready() && lsp_doc_ == pane_->doc && lsp_->can_switch()) {  // (clangd knows, from what includes what)
        a.switch_pending = true;
        lsp_->switch_header();
        return;
    }
    other_half_open(path);
}

void App::outline_show(std::vector<LspSymbol> symbols, u64 pick) {
    if (outline_dock_ask_) return right_outline_take(std::move(symbols), false);  // (asked for the docked Outline)
    Assist& a = *assist_;
    a.outline_rows = std::move(symbols);
    const std::vector<LspSymbol>& all = a.outline_rows;
    {
        if (all.empty()) {
            notify("No symbols in " + std::string(base_name(pane_->doc->ed.path)));
        } else {
            // Each with its kind and the server's detail, indented as nested;
            // the one the cursor is in chosen to start with.
            std::vector<std::string> items;
            size_t at = 0;
            const u64 cur = pane_->doc->ed.cursor();
            for (size_t i = 0; i < all.size(); ++i) {
                const LspSymbol& y = all[i];
                std::string row(2 * std::min<u32>(y.depth, 8), ' ');
                row += y.name;
                if (!y.detail.empty() && y.detail.size() < 60) row += (y.detail.front() == '(' ? "" : " ") + y.detail;
                if (const char* k = symbol_kind_name(y.kind); *k) row += std::string("  \xC2\xB7 ") + k;
                items.push_back(std::move(row));
                if (pick == ~0ull ? y.offset <= cur : y.offset == pick) at = i;
            }
            const u64 back_off = cur;
            const double back_y = pane_->target_y;
            find_preview_item("Outline of " + std::string(base_name(pane_->doc->ed.path)), std::move(items), at,
                              [this](int i) {  // (the view follows the choice; the cursor stays until Enter)
                                  const std::vector<LspSymbol>& list = assist_->outline_rows;
                                  if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
                                  const Editor& ed = pane_->doc->ed;
                                  const u64 line = ed.buf.line_of(std::min(list[static_cast<size_t>(i)].offset, ed.buf.size()));
                                  const double ch = text_ch(), vh = view_h();
                                  pane_->target_y = std::clamp(static_cast<double>(row_of_line(line)) * ch - vh / 3, 0.0, std::max(0.0, max_scroll_y()));
                                  dirty_ = true;
                              },
                              [this](int i) {
                                  const std::vector<LspSymbol>& list = assist_->outline_rows;
                                  if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
                                  remember_place();
                                  pane_->doc->ed.move_to(std::min(list[static_cast<size_t>(i)].offset, pane_->doc->ed.buf.size()), false);
                                  scroll_to_cursor();
                              },
                              [this, back_off, back_y] {
                                  pane_->doc->ed.move_to(std::min(back_off, pane_->doc->ed.buf.size()), false);
                                  pane_->target_y = back_y;
                                  dirty_ = true;
                              });
        }
    }
}

void App::lsp_outline_dock() {
    assist_->outline_dock = true;
    lsp_->outline();
}

void App::lsp_outline() {
    Assist& a = *assist_;
    if (!lsp_->ready() || lsp_doc_ != pane_->doc || !lsp_->can_outline()) {
        // No server that gives one: the definitions the syntax tree has (a Markdown file's headings).
        if (fpga_reports().outline() || docs().markdown_outline() || embedded().ldscript_outline()) return;
        Doc& d = *pane_->doc;
        SyntaxStructure all;
        if (d.syntax.active() && d.syntax.ask_all(d.ed.buf, &all)) {
            lsp_close(kPopAll);
            outline_show(tree_symbols(d, all), ~0ull);
        } else if (server_text(d)) {
            notify(lsp_->ready() && lsp_doc_ == pane_->doc ? lsp_->server_name() + " gives no outline" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, d));
        }
        return;
    }
    lsp_close(kPopAll);
    a.outline_pending = true;
    lsp_->outline();
}

// A document's definitions as the syntax tree has them, as a server's
// symbols would be.
std::vector<LspSymbol> App::tree_symbols(const Doc& d, const SyntaxStructure& s) {
    std::vector<LspSymbol> out;
    for (const SyntaxScope& sc : s.scopes) {
        LspSymbol y;
        y.name = sc.name;
        y.kind = sc.kind;
        y.depth = sc.depth;
        y.path = d.ed.path;
        y.offset = sc.name_at;
        y.line = static_cast<u32>(d.ed.buf.line_of(std::min(sc.name_at, d.ed.buf.size())));
        y.character = static_cast<u32>(sc.name_at - d.ed.buf.line_start(y.line));
        out.push_back(std::move(y));
    }
    return out;
}

// Whether the uses found are to be shown: of this text as it is, two or
// more, the cursor on one of them and nothing selected.
bool App::lsp_uses_shown() const {
    const Assist& a = *assist_;
    const Editor& ed = pane_->doc->ed;
    if (a.uses.size() < 2 || a.uses_doc != pane_->doc->id || a.uses_rev != ed.revision() || ed.has_selection()) return false;
    const u64 cur = ed.cursor();
    auto after = std::ranges::upper_bound(a.uses, cur, {}, &std::pair<u64, u64>::first);
    return after != a.uses.begin() && cur <= std::prev(after)->second;
}

std::string App::lsp_uses_dump() {
    Assist& a = *assist_;
    const Editor& ed = pane_->doc->ed;
    if (!lsp_uses_shown()) return "uses: none";
    std::string out = "uses:";
    for (const auto& [lo, hi] : a.uses) {
        const u64 line = ed.buf.line_of(lo), start = ed.buf.line_start(line);
        out += " " + std::to_string(line + 1) + ":" + std::to_string(lo - start + 1) + "-" + std::to_string(hi - start + 1);
    }
    return out;
}

void App::lsp_find_symbols() {
    Assist& a = *assist_;
    if (!lsp_->can_find_symbols()) {
        // No server that finds them: the definitions the syntax tree has in
        // the files that are open.
        std::vector<LspSymbol> rows;
        std::vector<u64> seen;
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) {
                if (std::ranges::find(seen, d->id) != seen.end()) continue;
                seen.push_back(d->id);
                SyntaxStructure all;
                if (d->syntax.active() && d->syntax.ask_all(d->ed.buf, &all))
                    for (LspSymbol& y : tree_symbols(*d, all)) rows.push_back(std::move(y));
            }
        if (!rows.empty()) {
            lsp_close(kPopAll);
            a.symbol_rows = std::move(rows);
            std::vector<std::string> items;
            const std::string* root = panel_root();
            for (const LspSymbol& y : a.symbol_rows) {
                std::string row = y.name;
                if (const char* k = symbol_kind_name(y.kind); *k) row += std::string("  \xC2\xB7 ") + k;
                row += "  \xC2\xB7 " + shown_name(y.path, root) + ":" + std::to_string(y.line + 1);
                items.push_back(std::move(row));
            }
            find_choose_item("Symbols in the open files", std::move(items), [this](int i) {
                if (i >= 0) lsp_go_symbol(static_cast<size_t>(i));
            });
            return;
        }
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + " does not find the project's symbols" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    a.symbol_rows.clear();
    // "fn:" (or "type:", "var:", "macro:", "ns:") before what is typed: only
    // that kind; Option+D: those outside the project folder too, or not.
    auto ask = [this](const std::string& typed) {
        Assist& x = *assist_;
        std::string name;
        x.symbol_kinds = symbol_kinds_typed(typed, &name);
        const std::string* top = panel_root();
        lsp_->find_symbols(name, top ? *top : std::string());
    };
    auto footer = [this] {
        find_ask_footer(std::string("fn: type: var: macro: ns: narrow by kind  \xC2\xB7  ") + key_symbols(kPrimaryMod == SDL_KMOD_GUI ? "Option+D" : "Alt+D", *font_) +
                        (assist_->symbol_deps ? " leaves out other folders' symbols" : " brings in other folders' symbols"));
    };
    find_live_items("Symbols in the project", ask, [this](int i) {
        if (i >= 0) lsp_go_symbol(static_cast<size_t>(i));
    });
    find_filter_by([](const std::string& typed) {
        std::string name;
        symbol_kinds_typed(typed, &name);
        return name;
    });
    find_on_alt([this, ask, footer](SDL_Keycode key) {
        if (key != SDLK_D) return false;
        assist_->symbol_deps = !assist_->symbol_deps;
        footer();
        ask(find_typed());
        return true;
    });
    footer();
    a.symbols_live = true;
}

void App::lsp_go_symbol(size_t i) {
    Assist& a = *assist_;
    if (i >= a.symbol_rows.size()) return;
    const LspSymbol y = a.symbol_rows[i];
    const u64 key = lsp_->key_of(y.path);
    Pane* where = nullptr;
    size_t at = 0;
    remember_place();
    if (key && find_doc(key, &where, &at)) {
        focus_pane(where);
        tab_show(at);
        pane_->doc->ed.move_to(Lsp::offset_at(pane_->doc->ed.buf, y.line, y.character, lsp_->counts_utf16()), false);
        scroll_to_cursor();
    } else if (go_to_place(y.path, y.line + 1, 1)) {
        // (Its column is as the server counts: worked out against the text,
        // once it is here.)
        Doc& d = *pane_->doc;
        if (d.loading) {
            d.goto_col = y.character;
            d.goto_utf16 = lsp_->counts_utf16();
        } else {
            d.ed.move_to(Lsp::offset_at(d.ed.buf, y.line, y.character, lsp_->counts_utf16()), false);
            scroll_to_cursor();
        }
    }
}

void App::lsp_everywhere_ask(const std::string& typed) {
    Assist& a = *assist_;
    a.symbols_live = false;
    if (typed.empty() || !lsp_->can_find_symbols()) {
        a.symbol_rows.clear();
        return;
    }
    const std::string* top = panel_root();
    lsp_->find_symbols(typed, top ? *top : std::string());  // (the rows there are stay, those that still match, until the answer comes)
}

std::vector<std::pair<std::string, std::string>> App::lsp_symbol_rows() const {
    const Assist& a = *assist_;
    std::vector<std::pair<std::string, std::string>> rows;
    const std::string* root = panel_root();
    for (const LspSymbol& y : a.symbol_rows) {
        std::string what = symbol_kind_name(y.kind);
        if (!y.container.empty()) what += (what.empty() ? "in " : " in ") + y.container;
        what += (what.empty() ? "" : "  \xC2\xB7 ") + shown_name(y.path, root) + ":" + std::to_string(y.line + 1);
        rows.emplace_back(y.name, std::move(what));
    }
    return rows;
}

// "Organize imports" and "Fix all in file": the server's action of that
// kind for the whole file, made at once.
void App::lsp_source_action(const std::string& kind) {
    Assist& a = *assist_;
    if (!lsp_->ready() || lsp_doc_ != pane_->doc || !lsp_->can_act()) {
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + " offers no actions" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    a.actions_pending = true;
    a.actions_doc = pane_->doc->id;
    a.source_kind = kind;
    a.source_quiet = false;
    lsp_->code_actions(0, pane_->doc->ed.buf.size(), ~0ull, 0, {kind});
}

// Before the file in front is written: the kinds of action
// lsp.code_actions_on_save names, each made in turn (its edit; a command,
// whose edit would come after the file is written, is not run), a second
// at most for all of them.
void App::lsp_actions_on_save() {
    Assist& a = *assist_;
    if (!cfg_.lsp || cfg_.lsp_actions_on_save.empty()) return;
    Doc& d = *pane_->doc;
    if (!lsp_->is_open(d.id)) return;
    lsp_->follow(d.id);
    lsp_doc_ = &d;
    const u64 until = now_ns() + 1'000'000'000ull;
    for (const std::string& kind : cfg_.lsp_actions_on_save) {
        if (!lsp_->ready() || !lsp_->can_act() || now_ns() >= until) break;
        a.actions_pending = true;
        a.actions_doc = d.id;
        a.source_kind = kind;
        a.source_quiet = true;
        lsp_->code_actions(0, d.ed.buf.size(), ~0ull, 0, {kind}, true);
        while ((a.actions_pending || a.resolving) && now_ns() < until) {
            lsp_->wait(10);
            sync_lsp();
        }
    }
    a.actions_pending = a.resolving = a.resolving_quiet = a.source_quiet = false;
    a.source_kind.clear();
}

void App::lsp_actions_only(u8 what) {
    lsp_actions();
    if (assist_->actions_pending) assist_->actions_only = what;
}

void App::lsp_rename_preview() {
    lsp_rename();
    Assist& a = *assist_;
    a.rename_preview = a.rename_pending || a.rename_checking;
}

void App::lsp_rename() {
    Assist& a = *assist_;
    a.rename_preview = false;
    if (!lsp_->ready() || !lsp_->can_rename()) {
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + " does not rename" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    a.rename_doc = pane_->doc->id;
    if (lsp_->partial() && (lsp_->can_place(Lsp::kDeclaration) || lsp_->can_place(Lsp::kDefinitions))) {  // (where it is declared and defined, first)
        const bool declared = lsp_->can_place(Lsp::kDeclaration);
        a.rename_checking = declared ? 1 : 2;
        a.places_pending = false;
        lsp_->places(pane_->doc->ed.cursor(), declared ? Lsp::kDeclaration : Lsp::kDefinitions);
        return;
    }
    a.rename_pending = true;
    lsp_->prepare_rename(pane_->doc->ed.cursor());
}

// While the server knows the open files only, a rename changes the open
// files and no others. So a name is not renamed when it is declared or
// defined in a file that is not open (left as it was, the build would
// break there), nor when it is declared or defined in a header: a header
// is there for files that use it, and the server cannot see those that
// are not open (clangd with its index off even gives a header's
// declaration as the definition when the file that defines it is not
// open). Asked first where it is declared, then where it is defined; then
// the rename goes on.
void App::lsp_rename_checked(const std::vector<LspPlace>& found, bool defined) {
    Assist& a = *assist_;
    if (lsp_->front() != a.rename_doc || pane_->doc->id != a.rename_doc) return notify("The file changed: rename again");
    const std::string* root = panel_root();
    for (const LspPlace& p : found)
        if (!lsp_edit_doc(p.path))
            return notify(std::string("Cannot rename: it is ") + (defined ? "defined" : "declared") + " in " + shown_name(p.path, root) + ", which is not open, and " +
                          lsp_->partial_why());
    for (const LspPlace& p : found)
        if (header_file(p.path))
            return notify(std::string("Cannot rename: it is ") + (defined ? "defined" : "declared") + " in " + shown_name(p.path, root) + ", a header that files not open may use, and " +
                          lsp_->partial_why());
    if (!defined && lsp_->can_place(Lsp::kDefinitions)) {
        a.rename_checking = 2;
        lsp_->places(pane_->doc->ed.cursor(), Lsp::kDefinitions);
        return;
    }
    a.rename_pending = true;
    lsp_->prepare_rename(pane_->doc->ed.cursor());
}

// The file in front formatted by its language's program (format.programs):
// its text on the program's input, the program's output in its place as one
// undo step, only what changed replaced (the cursor and marks stay put).
// False if its language has no program. Waited for here: a save that is
// not asked for by a key (one before a build, saving all as blit quits),
// whose file must be written when it returns, waits 2 s at most and is
// written unformatted after that (Cmd+S and :w do not wait: format_soon).
bool App::format_with_program() {
    Doc& d = *pane_->doc;
    EngineSpec spec;
    if (!format_program_spec(d, &spec)) return false;
    const std::string program = spec.argv[0], host = spec.host;
    std::string out, err;
    std::mutex mu;
    EngineExit ex;
    auto e = Engine::run(
        std::move(spec),
        [&](std::string_view line, Engine::Stream st) {
            std::lock_guard l(mu);
            (st == Engine::kErr ? err : out).append(line).push_back('\n');
        },
        [&](const EngineExit& x) {
            std::lock_guard l(mu);
            ex = x;
        });
    if (!e->wait(2'000)) {
        e->cancel();
        e->wait(1'000);
        std::lock_guard l(mu);
        return notify(program + " took too long to format it: saved unformatted", 1), true;
    }
    std::lock_guard l(mu);
    format_program_take(d, ex, std::move(out), err, program, host);
    return true;
}

// The program for the document's language and how it is run (false: it
// has none), its text on its input: on its machine, from its folder.
bool App::format_program_spec(const Doc& d, EngineSpec* spec) {
    const std::string lang = file_language();
    const auto it = cfg_.format_programs.find(lang);
    // (VHDL with none set: VSG's fixes where it is installed here, on a copy
    // of the text, as vsg changes a file in place; what it cannot fix is
    // left, and is no failure)
    std::vector<std::string> vsg;
    if ((it == cfg_.format_programs.end() || it->second.empty()) && lang == "vhdl" && !is_remote(full_path(d.ed.path)) && !Lsp::find_program("vsg").empty())
        vsg = {"sh", "-c", "d=$(mktemp -d) && cat > \"$d/f.vhd\" && { vsg -f \"$d/f.vhd\" --fix >/dev/null 2>&1; cat \"$d/f.vhd\"; rm -rf \"$d\"; }"};
    if (vsg.empty() && (it == cfg_.format_programs.end() || it->second.empty())) return false;
    const std::vector<std::string>& program = vsg.empty() ? it->second : vsg;
    std::string host, there;
    const std::string full = full_path(d.ed.path);
    const bool remote = split_remote(full, &host, &there);
    const std::string file = remote ? there : full;
    std::vector<std::string> argv;
    for (std::string w : program) {
        for (size_t at = w.find("{file}"); at != std::string::npos; at = w.find("{file}", at + file.size())) w.replace(at, 6, file);
        argv.push_back(std::move(w));
    }
    spec->host = host;
    spec->argv = std::move(argv);
    spec->cwd = file.empty() ? std::string() : parent_of(file);
    spec->input = d.ed.buf.text(0, d.ed.buf.size());
    spec->timeout_ms = 10'000;
    return true;
}

// What the program gave back, put in (or why not, said).
void App::format_program_take(Doc& d, const EngineExit& ex, std::string out, const std::string& err, const std::string& program, const std::string& host) {
    if (!ex.started || ex.code == 127) return notify(!ex.error.empty() ? ex.error : not_installed(program, host), 1);
    if (ex.timed_out) return notify(program + " took too long to format it", 1);
    if (ex.code != 0) {
        std::string why = err.empty() ? out : err;
        while (!why.empty() && why.back() == '\n') why.pop_back();
        if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
        return notify(program + " could not format it" + (why.empty() ? std::string() : ": " + why), 2);
    }
    // (lines came a line at a time: the file's last newline as it was)
    const std::string was = d.ed.buf.text(0, d.ed.buf.size());
    if (!was.ends_with('\n') && out.ends_with('\n')) out.pop_back();
    if (out == was) return;
    if (format_changed_ && format_only_changed(d, out)) return;
    size_t pre = 0;
    while (pre < out.size() && pre < was.size() && out[pre] == was[pre]) ++pre;
    size_t post = 0;
    while (post < out.size() - pre && post < was.size() - pre && out[out.size() - 1 - post] == was[was.size() - 1 - post]) ++post;
    d.ed.replace(pre, was.size() - post, std::string_view(out).substr(pre, out.size() - pre - post));
    dirty_ = true;
}

// The file in front formatted by its program off the main thread, the
// window going on meanwhile (the status bar says "formatting…"), and then
// saved if asked (Cmd+S, :w, with format.on_save). Typed into meanwhile,
// the program's text is of a text that is no longer there: the file is
// saved as it is now, unformatted. False if its language has no program.
bool App::format_soon(bool then_save, bool changed_only) {
    Doc& d = *pane_->doc;
    EngineSpec spec;
    if (!format_program_spec(d, &spec)) return false;
    const u64 id = d.id;
    if (const auto it = formatting_.find(id); it != formatting_.end()) {  // (one on its way already: it saves, if asked now, when it is done)
        it->second = it->second || then_save;
        return true;
    }
    formatting_[id] = then_save;
    ++remote_gen_;  // (the status bar says "formatting…")
    dirty_ = true;
    const std::string program = spec.argv[0], host = spec.host;
    const u64 rev = d.ed.revision();
    auto out = std::make_shared<std::string>(), err = std::make_shared<std::string>();
    auto self = std::make_shared<std::shared_ptr<Engine>>();
    *self = Engine::run(
        std::move(spec), [out, err](std::string_view line, Engine::Stream st) { (st == Engine::kErr ? *err : *out).append(line).push_back('\n'); },
        [this, out, err, self, id, rev, changed_only, program, host](const EngineExit& x) {
            main_.post([this, out, err, self, id, rev, changed_only, program, host, x] {
                std::erase(host_runs_, *self);
                self->reset();  // (it held itself, through this)
                const bool save_after = formatting_[id];
                formatting_.erase(id);
                ++remote_gen_;
                dirty_ = true;
                Pane* where = nullptr;
                size_t at = 0;
                Doc* doc = find_doc(id, &where, &at);
                if (!doc || !where) return;
                // (The document in front of its split for now, as a
                // save takes the one in front: the view as it was after.)
                Pane* const focused = pane_;
                Doc* const front = where->doc;
                pane_ = where, where->doc = doc;
                if (doc->ed.revision() == rev) {
                    format_changed_ = changed_only;
                    format_program_take(*doc, x, std::move(*out), *err, program, host);
                    format_changed_ = false;
                } else if (save_after) {
                    notify("Changed while " + program + " formatted it: saved unformatted", 1);
                }
                if (save_after) {
                    format_saving_ = true;  // (formatted already: not again)
                    save();
                    format_saving_ = false;
                }
                if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == where; }) && where->doc == doc) where->doc = front;
                if (std::ranges::any_of(panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == focused; })) pane_ = focused;
            });
        });
    host_runs_.push_back(*self);
    return true;
}

bool App::formatting(u64 doc) const { return formatting_.contains(doc); }

// Cmd+S, :w: the file in front saved, formatted first by its program
// (format.on_save) without the window waiting for it.
void App::save_key() {
    if ((cfg_.format_on_save || cfg_.lsp_format_on_save) && !pane_->doc->ed.path.empty() && !pane_->doc->read_only && pane_->doc->title.empty() &&
        format_soon(true, cfg_.format_changed_lines))
        return;
    save();
}

void App::lsp_format() {
    if (format_soon(false, false)) return;  // (its language's program, where it has one, off the main thread)
    Doc& d = *pane_->doc;
    u64 lo = d.ed.sel_min(), hi = d.ed.sel_max();
    if (cfg_.modal) {
        vim_attach();
        if (!vim_selection(&lo, &hi)) lo = hi = 0;
    }
    if (hi > lo) {
        const Buffer& b = d.ed.buf;
        return lsp_format_lines(b.line_of(lo), b.line_of(hi > lo ? hi - 1 : hi));
    }
    lsp_format_lines(~0ull, ~0ull);
}

// Lines l0 to l1 (both ~0: the whole file).
void App::lsp_format_lines(u64 l0, u64 l1) {
    Assist& a = *assist_;
    const bool whole = l0 == ~0ull;
    if (!lsp_->ready() || !lsp_->can_format(!whole)) {
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + " does not format" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    const Buffer& b = pane_->doc->ed.buf;
    u64 lo = 0, hi = 0;
    if (!whole) {
        l1 = std::min(std::max(l0, l1), b.line_count() - 1);
        lo = b.line_start(std::min(l0, l1));
        hi = l1 + 1 < b.line_count() ? b.line_start(l1 + 1) : b.size();
    }
    a.format_pending = true;
    a.format_quiet = false;
    const auto [width, spaces] = format_indent();
    lsp_->format(lo, hi, whole, 0, width, spaces);
}

// The indentation a server is to format the file in front with (its
// tabSize and insertSpaces): the file's own, as the status bar has it (a
// level's width, not how wide a tab is drawn), and tabs or spaces as it
// is indented.
std::pair<u32, bool> App::format_indent() {
    Doc& d = *pane_->doc;
    const u32 step = indent_step();
    bool tabs = d.indent_tabs;
    if (!d.indent_chosen && d.indent_rev == ~0ull) d.ed.guess_indent(&tabs);  // (the width from the settings: tabs or spaces as the text has them)
    return {tabs ? std::max<u32>(1, d.ed.tab_width) : step, !tabs};
}

// Before the file in front is written: formatted, if its server formats,
// waiting a second at most for it (whatever else arrives meanwhile is taken
// in as usual).
void App::lsp_format_on_save() {
    Assist& a = *assist_;
    lsp_actions_on_save();  // (imports organized, fixes made: then formatted)
    if (format_saving_) return;  // (formatted already, off the main thread: format_soon)
    format_changed_ = cfg_.format_changed_lines;
    if ((cfg_.format_on_save || cfg_.lsp_format_on_save) && format_with_program()) return void(format_changed_ = false);  // (its language's program first)
    if (!cfg_.lsp || !cfg_.lsp_format_on_save) return;
    Doc& d = *pane_->doc;
    if (!lsp_->is_open(d.id)) return;
    lsp_->follow(d.id);
    lsp_doc_ = &d;
    if (!lsp_->can_format(false)) return;
    a.format_pending = true;
    a.format_quiet = true;
    const auto [width, spaces] = format_indent();
    lsp_->format(0, 0, true, d.id, width, spaces);
    const u64 until = now_ns() + 1'000'000'000ull;
    while (a.format_pending && now_ns() < until) {
        lsp_->wait(10);
        sync_lsp();
    }
    a.format_pending = false;
    format_changed_ = false;
}

// "Format the changed lines": the whole file formatted (by its language's
// program, else its server), and only what touches the lines changed since
// the last commit taken. A file with no committed version is all new.
void App::format_changed() {
    if (format_soon(false, true)) return;  // (its language's program, off the main thread)
    format_changed_ = true;
    lsp_format_lines(~0ull, ~0ull);
    if (!assist_->format_pending) format_changed_ = false;
}

bool App::format_only_changed(Doc& d, const std::string& formatted) {
    format_changed_ = false;
    if (!d.hunks_base) return false;
    const std::string was = d.ed.buf.text(0, d.ed.buf.size());
    const std::vector<LineEdit> edits = changed_line_edits(*d.hunks_base, was, formatted);
    if (edits.empty()) return true;
    Editor& ed = d.ed;
    u64 cur = ed.cursor();
    ed.begin_group();
    for (auto x = edits.rbegin(); x != edits.rend(); ++x) {  // (from the end: each edit's place stays as it was)
        ed.replace(x->start, x->end, x->text);
        if (x->end <= cur) cur = cur + x->text.size() - (x->end - x->start);
        else if (x->start < cur) cur = x->start + std::min<u64>(x->text.size(), cur - x->start);
    }
    ed.end_group();
    ed.move_to(std::min(cur, ed.buf.size()), false);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    if (cfg_.modal) vim_attach();
    dirty_ = true;
    return true;
}

void App::lsp_actions() {
    Assist& a = *assist_;
    if (spelling().fix()) return;  // (on a word underlined as wrong: its spelling, appspell.cpp)
    if (!lsp_->ready() || !lsp_->can_act()) {
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + " offers no actions" : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    Editor& ed = pane_->doc->ed;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    if (cfg_.modal) {
        vim_attach();
        if (!vim_selection(&lo, &hi)) lo = hi = ed.cursor();
    }
    // (The cursor on a line whose problem has a fix ("fix available"), but
    // not on the problem's own place (clang puts a missing ';' in the next
    // line's number): that problem given with the question, so its fixes
    // are offered with what can be done where the cursor is.)
    u64 also_lo = ~0ull, also_hi = 0;
    if (lo == hi && lsp_->front() == pane_->doc->id) {
        const Buffer& b = ed.buf;
        const u64 line = b.line_of(lo), l0 = b.line_start(line), l1 = b.line_start(line + 1);
        const Diagnostic* on = nullptr;
        bool touched = false;
        for (const Diagnostic& x : lsp_->diagnostics()) {
            if (x.start <= lo && std::max(x.end, x.start + 1) >= lo) touched = true;
            else if (x.fixes && !on && x.start >= l0 && x.start < l1) on = &x;
        }
        if (!touched && on) also_lo = on->start, also_hi = std::max(on->end, on->start);
    }
    a.actions_pending = true;
    a.actions_doc = pane_->doc->id;
    lsp_->code_actions(lo, hi, also_lo, also_hi);
}

// The modules imported on the cursor's line of the front file that its
// server could not resolve (missing_import), each once.
std::vector<std::string> App::lsp_imports_missing() {
    std::vector<std::string> out;
    const Doc& d = *pane_->doc;
    const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id);
    if (!diags) return out;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    for (const Diagnostic& x : *diags)
        if (d.ed.buf.line_of(std::min(x.start, d.ed.buf.size())) == line)
            if (std::string m = missing_import(x); !m.empty() && std::ranges::find(out, m) == out.end()) out.push_back(std::move(m));
    return out;
}

// The headers on the cursor's line the compiler did not find, each once, in
// a PlatformIO, Arduino or ESP-IDF project (a library may have them).
std::vector<std::string> App::lsp_headers_missing() {
    std::vector<std::string> out;
    const Doc& d = *pane_->doc;
    const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id);
    if (!diags) return out;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    for (const Diagnostic& x : *diags)
        if (d.ed.buf.line_of(std::min(x.start, d.ed.buf.size())) == line)
            if (std::string h = header_not_found(x.code, x.message); !h.empty() && std::ranges::find(out, h) == out.end()) out.push_back(std::move(h));
    BuildTask sys;
    if (!out.empty() && !fw_libs().system_task(&sys, nullptr)) out.clear();
    return out;
}

// The mark in the gutter beside a line with a problem the server can fix:
// one it said so of (clangd says it of each problem), or one where Option+Enter
// found a fix.
u32 App::lsp_gutter(const Doc& d, u64 line) {
    Assist& a = *assist_;
    const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id);
    if (!diags || diags->empty()) return 0;
    if (a.marks_doc != d.id || a.marks_gen != lsp_marks_gen_) {
        a.marks_doc = d.id;
        a.marks_gen = lsp_marks_gen_;
        std::vector<u64> lines;
        for (const Diagnostic& x : *diags)
            if (x.fixes || !missing_import(x).empty()) lines.push_back(d.ed.buf.line_of(std::min(x.start, d.ed.buf.size())));  // (an import not resolved: blit's own fix)
        if (d.id == a.actions_doc)
            for (const u64 l : a.action_lines) lines.push_back(l);
        std::sort(lines.begin(), lines.end());
        lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
        a.fix_lines = std::move(lines);
    }
    if (!std::binary_search(a.fix_lines.begin(), a.fix_lines.end(), line)) return 0;
    const char32_t bulb = font_->has(0xF0335) ? 0xF0335 : 0x2022;  // (a Nerd Font's light bulb, else a dot)
    return (font_->glyph(bulb) & (Font::kWide - 1)) | (kInkDiagnostic + 1) << kCellInkShift;
}

// (Tests.) The view in front's inlay hints as they are put in ("line:col
// label"), and the servers' colours laid over tree-sitter's ("text=capture",
// or with `colours` "text=capture#rrggbb").
std::string App::lsp_extras_dump(bool colours) {
    const Assist::Extras& x = assist_->extras[pane_->view];
    std::string out = "hints:";
    for (size_t i = 0; i < x.notes.size() && i < x.labels.size(); ++i)
        out += " " + std::to_string(x.notes[i].line + 1) + ":" + std::to_string(x.notes[i].col + 1) + "[" + x.labels[i] + "]";
    out += " | colours:";
    const Highlights& m = x.merged;
    if (x.doc == pane_->doc->id)
        for (size_t i = 0; i < m.size(); ++i) {
            if (m.style[i] < x.styles || m.style[i] - x.styles >= x.made.size()) continue;
            const u64 a = m.at(i), b = i + 1 < m.size() ? m.at(i + 1) : m.end;
            out += " " + pane_->doc->ed.buf.text(a, std::min<u64>(b - a, 40)) + "=" + x.made[m.style[i] - x.styles];
            if (colours) {
                const float* c = theme_.palette[(x.lut[m.style[i]] >> kCellInkShift) & 31];
                char hex[8];
                std::snprintf(hex, sizeof hex, "#%02x%02x%02x", static_cast<int>(c[0] * 255 + 0.5f), static_cast<int>(c[1] * 255 + 0.5f), static_cast<int>(c[2] * 255 + 0.5f));
                out += hex;
            }
        }
    return out;
}

std::string App::tags_dump() {
    const std::string& said = assist_->extras[pane_->view].tag_said;
    return said.empty() ? "no tags" : said;
}

std::string App::signature_dump() {
    if (!assist_->sig_open) return "no signature";
    const SignatureInfo& s = lsp_->signature_info();
    std::string out = s.label;
    if (s.param_end > s.param_start && s.param_end <= out.size()) out = out.substr(0, s.param_start) + "[" + out.substr(s.param_start, s.param_end - s.param_start) + "]" + out.substr(s.param_end);
    return out + " " + std::to_string(s.index + 1) + "/" + std::to_string(s.count);
}

std::string App::completion_dump() {
    const Assist& a = *assist_;
    if (!a.comp_open) return "no completions";
    const std::vector<CompletionItem>& items = comp_items();
    std::string out;
    for (const auto& s : a.shown) out += (out.empty() ? "" : " | ") + items[s.item].label + (items[s.item].detail.empty() ? "" : "  " + items[s.item].detail);
    if (a.sel < a.shown.size() && !items[a.shown[a.sel].item].doc.empty()) {
        std::string doc = items[a.shown[a.sel].item].doc;
        std::replace(doc.begin(), doc.end(), '\n', ' ');
        out += " || " + doc;
    }
    return out;
}

std::string App::lsp_dump() {
    std::string out = lsp_->servers_dump() + " |";
    for (Doc* d : open_docs()) {
            if (d->ed.path.empty()) continue;
            const size_t slash = d->ed.path.rfind('/');
            out += " " + d->ed.path.substr(slash == std::string::npos ? 0 : slash + 1) + (lsp_->is_open(d->id) ? "+" : "-");
        }
    const std::vector<Diagnostic>* front = lsp_->diagnostics_of(pane_->doc->id);
    out += " | front " + std::string(lsp_doc_ == pane_->doc ? "followed" : "not followed") + " " + std::to_string(front ? front->size() : 0);
    return out;
}

// The hover box as last laid out: its rows, its top and bottom, and the
// window's height; or none.
std::string App::hover_dump(bool text) {
    const Assist& a = *assist_;
    if (!a.hover_open || a.hover_rect.h <= 0) return "no hover";
    if (text) {
        std::string out;
        for (const Line& l : a.hover_lines) out += (out.empty() ? "" : " / ") + l.text;
        return out;
    }
    return "hover " + std::to_string(a.hover_box.rows) + " rows, " + std::to_string(a.hover_rect.y) + " to " + std::to_string(a.hover_rect.y + a.hover_rect.h) + " of " +
           std::to_string(px_h_);
}

// ---------------------------------------------------------------- completion

// The list completions are chosen from: the server's, or the one made here.
const std::vector<CompletionItem>& App::comp_items() const {
    Assist& a = *assist_;
    const std::vector<CompletionItem>& base = a.own ? a.own_items : lsp_->completions();
    const bool kernel = !a.kernel_items.empty() && a.kernel_anchor == a.comp_anchor, plugins = !a.script_items.empty() && a.script_anchor == a.comp_anchor;
    if (!kernel && !plugins) return base;
    const u64 base_serial = a.own ? a.own_serial : lsp_->completions_serial(), extra_serial = (kernel ? a.kernel_serial : 0) * 1000003 + (plugins ? a.script_serial + 1 : 0);
    if (a.merged_base != base_serial || a.merged_kernel != extra_serial) {
        // (A server's own first, then the plugins', then the kernel's; where
        // there is no server, the kernel's and the plugins' before the files' words.)
        static const std::vector<CompletionItem> none;
        const std::vector<CompletionItem>& kern = kernel ? a.kernel_items : none;
        const std::vector<CompletionItem>& plug = plugins ? a.script_items : none;
        const std::vector<CompletionItem>* order[3] = {&base, &plug, &kern};
        if (a.own) order[0] = &kern, order[1] = &plug, order[2] = &base;
        a.merged.clear();
        std::unordered_set<std::string> seen;
        for (const std::vector<CompletionItem>* list : order)
            for (const CompletionItem& it : *list)
                if (seen.insert(it.label).second) a.merged.push_back(it);
        a.merged_base = base_serial, a.merged_kernel = extra_serial;
        ++a.merged_serial;
    }
    return a.merged;
}
u64 App::comp_items_serial() const {
    const Assist& a = *assist_;
    if ((a.kernel_items.empty() || a.kernel_anchor != a.comp_anchor) && (a.script_items.empty() || a.script_anchor != a.comp_anchor)) return a.own ? a.own_serial : lsp_->completions_serial();
    comp_items();
    return a.merged_serial;
}

// A notebook's kernel's completions for the word that starts at `anchor`:
// shown with the rest, the list opened if it was not (the server had
// none, or has not answered yet).
void App::comp_kernel(u64 anchor, std::vector<CompletionItem> items) {
    Assist& a = *assist_;
    if (anchor != a.comp_anchor || pane_->doc->ed.cursor() < anchor) return;
    a.kernel_items = std::move(items);
    a.kernel_anchor = anchor;
    ++a.kernel_serial;
    if (!filter_completions() && !a.comp_pending) lsp_close(kPopCompletion);
    dirty_ = true;
}

void App::comp_script(u64 doc, u64 anchor, const std::string& source, std::vector<CompletionItem> items) {
    Assist& a = *assist_;
    if (pane_->doc->id != doc || anchor != a.comp_anchor || pane_->doc->ed.cursor() < anchor) return;
    if (a.script_anchor != anchor) a.script_by.clear(), a.script_anchor = anchor;
    auto it = std::ranges::find_if(a.script_by, [&](const auto& x) { return x.first == source; });
    if (it == a.script_by.end()) a.script_by.emplace_back(source, std::move(items));
    else it->second = std::move(items);
    a.script_items.clear();
    for (const auto& [id, list] : a.script_by) a.script_items.insert(a.script_items.end(), list.begin(), list.end());
    ++a.script_serial;
    if (!filter_completions() && !a.comp_pending) lsp_close(kPopCompletion);
    dirty_ = true;
}

void App::hover_script(u64 doc, u64 off, std::vector<HoverLine> lines) {
    Assist& a = *assist_;
    if (pane_->doc->id != doc || a.hover_off != off || lines.empty()) return;
    if (!a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
    for (HoverLine& l : lines) {
        Line out;
        out.text = std::move(l.text);
        out.ink = l.ink;
        out.style = l.style;
        out.rule = l.rule;
        a.hover_lines.push_back(std::move(out));
    }
    a.hover_open = true;
    dirty_ = true;
}

// Whether the file in front completes from its words and snippets: no server
// that completes, and text one types in.
bool App::own_completion() const {
    const Doc* d = pane_->doc;
    if (!cfg_.word_completion || !d || d->read_only || d->drawn_over() || d->sch) return false;
    return !(lsp_->ready() && lsp_->can_complete() && lsp_doc_ == d);
}

// A file of a language other than prose (plain text, Markdown).
bool App::code_file() const {
    const std::string l = file_language();
    return !l.empty() && l != "markdown" && l != "text";
}

// The words of the open files of the file's language (its own first, nearest
// the cursor first; none shorter than three letters or longer than sixty;
// the word at the cursor left out) and one's own snippets for the language.
void App::own_completions(u64 start, u64 cur) {
    Assist& a = *assist_;
    a.own_items.clear();
    ++a.own_serial;
    const std::string lang = file_language();
    embedded().ldscript_completions(&a.own_items);  // (a linker script's: its regions, sections and symbols, ld's words: appemb.cpp)
    pins().xdc_items(&a.own_items);  // (an XDC file's: the top's ports, its commands: apppins.cpp)
    snippet_items(lang, &a.own_items);
    std::unordered_set<std::string> seen;
    for (const CompletionItem& it : a.own_items) seen.insert(it.label);
    auto add_words = [&](const Buffer& b, u64 from, u64 to, std::vector<std::pair<u64, std::string>>* out) {
        std::string text = b.text(from, to - from);
        for (size_t i = 0; i < text.size();) {
            if (!word_byte(static_cast<u8>(text[i])) || std::isdigit(static_cast<unsigned char>(text[i]))) {
                // (a number, or a word's tail after one: skipped whole)
                if (std::isdigit(static_cast<unsigned char>(text[i])))
                    while (i < text.size() && word_byte(static_cast<u8>(text[i]))) ++i;
                else
                    ++i;
                continue;
            }
            size_t e = i;
            while (e < text.size() && word_byte(static_cast<u8>(text[e]))) ++e;
            const u64 at = from + i;
            if (e - i >= 3 && e - i <= 60 && !(at <= cur && from + e >= start)) out->push_back({at, text.substr(i, e - i)});
            i = e;
        }
    };
    // (Its own: two megabytes about the cursor at most.)
    Editor& ed = pane_->doc->ed;
    const u64 size = ed.buf.size(), span = 1u << 20;
    std::vector<std::pair<u64, std::string>> words;
    add_words(ed.buf, cur > span ? cur - span : 0, std::min(size, cur + span), &words);
    std::ranges::stable_sort(words, [cur](const auto& x, const auto& y) {
        const u64 dx = x.first > cur ? x.first - cur : cur - x.first, dy = y.first > cur ? y.first - cur : cur - y.first;
        return dx < dy;
    });
    auto take = [&](const std::string& w, const char* from) {
        if (a.own_items.size() >= 5000 || !seen.insert(w).second) return;
        CompletionItem it;
        it.label = it.filter = it.insert = w;
        it.kind = 1;  // (Text)
        it.detail = from;
        a.own_items.push_back(std::move(it));
    };
    for (const auto& [at, w] : words) take(w, "");
    for (Doc* d : open_docs()) {  // (the other open files of its language: a megabyte of each)
        if (d == pane_->doc || d->loading || doc_language(*d) != lang) continue;
        std::vector<std::pair<u64, std::string>> theirs;
        add_words(d->ed.buf, 0, std::min<u64>(d->ed.buf.size(), span), &theirs);
        const std::string name = d->ed.path.substr(d->ed.path.find_last_of('/') + 1);
        for (const auto& [at, w] : theirs) take(w, name.c_str());
    }
}

void App::request_completion(char trigger, bool again) {
    Assist& a = *assist_;
    a.kernel_items.clear();
    a.kernel_anchor = ~0ull;
    a.script_by.clear();
    a.script_items.clear();
    a.script_anchor = ~0ull;
    if (own_completion()) {  // (no server completes this file: its words and snippets)
        const u64 cur = pane_->doc->ed.cursor();
        u64 start = cur;
        char b;
        while (start > 0 && cur - start < 200 && pane_->doc->ed.buf.read(start - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --start;
        a.comp_anchor = start;
        a.comp_trigger = 0;
        a.comp_pending = false;
        a.own = true;
        own_completions(start, cur);
        if (!filter_completions()) lsp_close(kPopCompletion);
        notebooks().complete_ask(start);  // (a notebook's: its kernel's too)
        script_complete_ask(start);  // (and the plugins')
        dirty_ = true;
        return;
    }
    if (!lsp_->can_complete()) return;
    a.own = false;
    const u64 cur = pane_->doc->ed.cursor();
    u64 start = cur;
    if (!trigger) {
        char b;
        while (start > 0 && cur - start < 200 && pane_->doc->ed.buf.read(start - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --start;
    }
    // (Asked again for a list the server said was incomplete: the list on
    // show stays until the fuller one comes, its anchor and trigger kept.)
    if (!again || !a.comp_open) {
        a.comp_anchor = start;
        a.comp_trigger = trigger;
        a.comp_open = false;
    }
    a.comp_pending = true;
    lsp_->complete(cur, again ? a.comp_trigger : trigger, again);
    notebooks().complete_ask(start);  // (a notebook's: its kernel's too)
    script_complete_ask(start);  // (and the plugins')
}

// Narrows the list to what matches the word typed so far. False if the
// list has nothing left to offer (or the cursor has left the word).
bool App::filter_completions() {
    Assist& a = *assist_;
    const u64 cur = pane_->doc->ed.cursor();
    const u64 was = a.comp_serial;
    a.comp_serial = ~0ull;  // (until `shown` is made again below)
    if (cur < a.comp_anchor || cur - a.comp_anchor > 200) return false;
    const std::string prefix = pane_->doc->ed.buf.text(a.comp_anchor, cur - a.comp_anchor);
    for (const char c : prefix)
        if (!word_byte(static_cast<u8>(c))) return false;
    const std::vector<CompletionItem>& items = comp_items();
    // A letter typed onto the word: only what matched before can match now.
    // (Matching is by letters in order, so what has all of the longer word's has all of the shorter's.)
    const bool narrower = a.comp_from == a.comp_anchor && prefix.size() > a.comp_prefix.size() && prefix.starts_with(a.comp_prefix);
    if (narrower && was == comp_items_serial()) {
        size_t keep = 0;
        for (const Assist::Shown& x : a.shown)
            if (const int score = lsp_match(prefix, items[x.item].filter); score >= 0) a.shown[keep++] = {x.item, score};
        a.shown.resize(keep);
    } else {
        a.shown.clear();
        for (u32 i = 0; i < items.size(); ++i) {
            const int score = lsp_match(prefix, items[i].filter);
            if (score >= 0) a.shown.push_back({i, score});
        }
    }
    // The best class of match first; within a class, the server's order
    // where it gave one (it ranks by scope, type and use: the member before
    // libc's name of the same length), its preselected item first, else the
    // closer match.
    if (!prefix.empty())
        std::sort(a.shown.begin(), a.shown.end(), [&](const Assist::Shown& x, const Assist::Shown& y) {
            const int cx = lsp_match_class(x.score), cy = lsp_match_class(y.score);
            if (cx != cy) return cx > cy;
            const CompletionItem &ix = items[x.item], &iy = items[y.item];
            if (ix.preselect != iy.preselect) return ix.preselect;
            if (ix.sorted != iy.sorted) return ix.sorted;  // (a server's ranked items before the words of the open files)
            if (!ix.sorted && x.score != y.score) return x.score > y.score;
            return x.item < y.item;
        });
    a.comp_prefix = prefix;
    a.comp_from = a.comp_anchor;
    a.comp_serial = comp_items_serial();
    // One candidate that is already typed out is nothing to offer.
    if (a.shown.empty() || (a.shown.size() == 1 && items[a.shown[0].item].insert == prefix)) return false;
    a.sel = a.top = 0;
    a.moved = false;
    a.comp_open = true;
    return true;
}

// Whether the completion chosen is what is typed already (nothing it
// would change: no snippet, no edit elsewhere).
bool App::completion_is_typed() {
    Assist& a = *assist_;
    if (!a.comp_open || a.sel >= a.shown.size()) return false;
    const CompletionItem& item = comp_items()[a.shown[a.sel].item];
    if (!item.extra.empty() || item.replace_tail) return false;
    const Editor& ed = pane_->doc->ed;
    const u64 cur = ed.cursor();
    u64 from = item.replace_from != ~0ull ? std::min(item.replace_from, cur) : a.comp_anchor;
    if (from > cur) from = cur;
    if (cur - from != item.insert.size() || item.insert.empty()) return false;
    if (item.snippet && item.insert.find_first_of("$\\") != std::string::npos) return false;
    return ed.buf.text(from, cur - from) == item.insert;
}

void App::accept_completion() {
    Assist& a = *assist_;
    if (!a.comp_open || a.sel >= a.shown.size()) return;
    const CompletionItem item = comp_items()[a.shown[a.sel].item];  // a copy: the edit below invalidates the list
    lsp_close(kPopCompletion);
    const u64 cur = pane_->doc->ed.cursor();
    u64 from = item.replace_from != ~0ull ? std::min(item.replace_from, cur) : a.comp_anchor;
    if (from > cur) from = cur;
    // (and what of the line after the cursor its edit covers: the rest of a word, a closing quote)
    const u64 to = item.replace_tail ? std::min<u64>(cur + item.replace_tail, pane_->doc->ed.line_end(pane_->doc->ed.buf.line_of(cur))) : cur;
    if (item.snippet) {  // with its tab stops: the edits elsewhere first (all before it), then it
        u64 at = from, end = to;
        std::vector<CompletionItem::Extra> extra = item.extra;
        std::sort(extra.begin(), extra.end(), [](const auto& x, const auto& y) { return x.start > y.start; });
        for (const CompletionItem::Extra& x : extra) {
            if (x.end > from || x.start > x.end) continue;
            pane_->doc->ed.replace(x.start, x.end, x.text);
            at = at + x.text.size() - (x.end - x.start);
            end = end + x.text.size() - (x.end - x.start);
        }
        snippet_expand(item.insert, at, end, {});
        return;
    }
    pane_->doc->ed.replace(from, to, item.insert);
    // Edits elsewhere (an import, say), last first so earlier ones stay put.
    if (!item.extra.empty()) {
        u64 end = pane_->doc->ed.cursor();
        std::vector<CompletionItem::Extra> extra = item.extra;
        std::sort(extra.begin(), extra.end(), [](const auto& x, const auto& y) { return x.start > y.start; });
        for (const CompletionItem::Extra& x : extra) {
            if (x.end > from || x.start > x.end) continue;  // not safely before what was just typed
            pane_->doc->ed.replace(x.start, x.end, x.text);
            end = end + x.text.size() - (x.end - x.start);
        }
        pane_->doc->ed.move_to(end, false);
    }
    scroll_to_cursor();
}

// ---------------------------------------------------------------- hover

// Opens the popup for the text at `off`: the problems reported there right
// away, and the server's description when it arrives.
// A peripheral's register (PERIPH->REG) at `off` while a board is stopped:
// what its SVD says, and its value now, first in the hover (as it comes).
bool App::periph_hover(u64 off, bool ask) {
    {
        const Buffer& tb = pane_->doc->ed.buf;
        const u64 line = tb.line_of(off), start = tb.line_start(line);
        const std::string text = tb.text(start, std::min<u64>(pane_->doc->ed.line_end(line) - start, 2000));
        const size_t at = static_cast<size_t>(off - start);
        auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        size_t a0 = at, a1 = at;
        while (a0 > 0 && ident(text[a0 - 1])) --a0;
        while (a1 < text.size() && ident(text[a1])) ++a1;
        std::string periph, reg;
        if (a1 + 2 < text.size() && text.compare(a1, 2, "->") == 0) {  // (on the peripheral)
            size_t r1 = a1 + 2;
            while (r1 < text.size() && ident(text[r1])) ++r1;
            periph = text.substr(a0, a1 - a0), reg = text.substr(a1 + 2, r1 - a1 - 2);
        } else if (a0 >= 2 && text.compare(a0 - 2, 2, "->") == 0) {  // (on the register)
            size_t p0 = a0 - 2;
            while (p0 > 0 && ident(text[p0 - 1])) --p0;
            periph = text.substr(p0, a0 - 2 - p0), reg = text.substr(a0, a1 - a0);
        }
        const u64 asked = off;
        if (periph.empty() || reg.empty()) return false;
        if (!ask) return dbg().debug_periph_hover(periph, reg, {});
        return dbg().debug_periph_hover(periph, reg, [this, asked](std::vector<std::string> said) {
                Assist& h = *assist_;
                if (h.hover_off != asked || said.empty()) return;
                std::vector<Line> lines;
                for (size_t i = 0; i < said.size(); ++i) {
                    Line l;
                    l.text = said[i];
                    if (i == 0) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
                    lines.push_back(std::move(l));
                }
                if (!h.hover_lines.empty()) lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
                h.hover_lines.insert(h.hover_lines.begin(), lines.begin(), lines.end());
                h.hover_open = true;
                dirty_ = true;
            });
    }
}

void App::show_hover(u64 off, bool at_cursor) {
    Assist& a = *assist_;
    const std::vector<std::string> number = number_tools().hover(off);  // (a number literal: its value in every base)
    if (at_cursor && number.empty() && !lsp_->ready() && server_text(*pane_->doc) && !periph_hover(off, false) && !script_sources(true) && embedded().ldscript_hover(off).empty() && !pins().xdc_port_info(off, nullptr, nullptr)) {  // (Vim's K, with nobody to ask; a register while a board is stopped needs none)
        if (docs().lookup(off)) return;  // (the word's man page or pydoc, by the file's language)
        notify(why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    u64 w0 = off, w1 = off;
    char b;
    while (w0 > 0 && off - w0 < 200 && pane_->doc->ed.buf.read(w0 - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --w0;
    while (w1 < pane_->doc->ed.buf.size() && w1 - off < 200 && pane_->doc->ed.buf.read(w1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) ++w1;
    a.hover_lines.clear();
    a.hover_open = a.hover_pending = false;
    for (const Diagnostic& d : lsp_->diagnostics()) {
        if (d.start > std::max(off, w1) || std::max(d.end, d.start + 1) <= std::min(off, w0)) continue;
        if (!a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        const u32 ink = kInkDiagnostic + d.severity - 1;
        std::string_view rest = d.message;
        bool first = true;
        while (!rest.empty()) {
            const size_t nl = rest.find('\n');
            Line l;
            l.text = (first ? std::string(severity_word(d.severity)) + ": " : std::string()) + std::string(rest.substr(0, nl));
            l.ink = ink;
            a.hover_lines.push_back(std::move(l));
            rest = nl == std::string_view::npos ? std::string_view{} : rest.substr(nl + 1);
            first = false;
        }
        for (const DiagRelated& r : d.related) {  // (what clangd says in its notes: in the message, where the client does not take them apart)
            Line l;
            l.text = r.path.substr(r.path.rfind('/') + 1) + ":" + std::to_string(r.line + 1) + ":" + std::to_string(r.col + 1) + ": " + r.message;
            l.ink = kInkMuted;
            a.hover_lines.push_back(std::move(l));
        }
        if (!d.source.empty() || !d.code.empty()) {
            Line l;
            l.text = d.source + (d.source.empty() || d.code.empty() ? "" : " ") + d.code;
            l.ink = kInkMuted;
            a.hover_lines.push_back(std::move(l));
        }
    }
    for (size_t i = 0; i < number.size(); ++i) {
        if (i == 0 && !a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        Line l;
        l.text = number[i];
        if (i == 0) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
        a.hover_lines.push_back(std::move(l));
    }
    a.hover_off = off;
    a.hover_w0 = w0;
    a.hover_w1 = w1;
    a.hover_at_cursor = at_cursor;
    if (const std::vector<std::string> ld = embedded().ldscript_hover(off); !ld.empty()) {  // (a linker script's region, section or symbol: appemb.cpp)
        if (!a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        for (size_t i = 0; i < ld.size(); ++i) {
            Line l;
            l.text = ld[i];
            if (i == 0) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
            a.hover_lines.push_back(std::move(l));
        }
    }
    if (std::vector<std::string> port; pins().xdc_port_info(off, &port, nullptr)) {  // (a port of the top in an XDC file: its declaration, apppins.cpp)
        if (!a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        for (size_t i = 0; i < port.size(); ++i) {
            Line l;
            l.text = port[i];
            if (i == 0) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
            else if (i + 1 == port.size()) l.ink = kInkMuted;
            a.hover_lines.push_back(std::move(l));
        }
    }
    a.hover_open = !a.hover_lines.empty();
    if (periph_hover(off)) a.hover_pending = true;
    // Stopped in the debugger: the value of what the name is (with the
    // members before it: p->pos.x), first, as the debugger has it now.
    if (w1 > w0 && debug_stopped()) {
        const Buffer& tb = pane_->doc->ed.buf;
        const u64 ls = tb.line_start(tb.line_of(w0));
        const std::string before = tb.text(ls, w0 - ls);
        size_t e0 = before.size();
        for (;;) {  // (back over ".name" and "->name")
            size_t k = e0;
            if (k >= 1 && before[k - 1] == '.') k -= 1;
            else if (k >= 2 && before[k - 2] == '-' && before[k - 1] == '>') k -= 2;
            else break;
            size_t n = k;
            while (n > 0 && word_byte(static_cast<u8>(before[n - 1]))) --n;
            if (n == k) break;
            e0 = n;
        }
        const std::string expr = before.substr(e0) + tb.text(w0, w1 - w0);
        const u64 asked = off;
        if (!expr.empty() && !std::isdigit(static_cast<unsigned char>(expr[0])))
            if (dbg().debug_hover_value(expr, [this, asked, expr](std::string value, std::string type) {
                    Assist& h = *assist_;
                    if (h.hover_off != asked) return;
                    std::vector<Line> lines;
                    for (char& ch : value)
                        if (ch == '\n' || ch == '\r') ch = ' ';
                    if (value.size() > 400) value = value.substr(0, 400) + "\xE2\x80\xA6";
                    Line l;
                    l.text = expr + " = " + value;
                    l.ink = ink::kStrong.ink, l.style = ink::kStrong.style;
                    // (the value in its kind's colour, the name bold before it)
                    const Ink vin = value_ink_in_editor(tab_looks(), value);
                    l.mark0 = static_cast<u32>(expr.size() + 3), l.mark1 = static_cast<u32>(l.text.size());
                    l.mark_ink = vin.ink, l.mark_style = vin.style;
                    lines.push_back(std::move(l));
                    if (!type.empty()) {
                        Line t;
                        t.text = type + "  \xC2\xB7  the debugger's value now";
                        t.ink = kInkMuted;
                        lines.push_back(std::move(t));
                    }
                    if (!h.hover_lines.empty()) lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
                    h.hover_lines.insert(h.hover_lines.begin(), lines.begin(), lines.end());
                    h.hover_open = true;
                    dirty_ = true;
                }))
                a.hover_pending = true;
    }
    if (lsp_->can_hover() && w1 > w0) {
        lsp_->hover(off);
        a.hover_pending = true;
    }
    script_hover_ask(off, w0, w1, !at_cursor);  // (the plugins': blit.hover)
    if (a.hover_open) dirty_ = true;
}

// A second K on the place the hover is open for: what it says, in the Docs
// tab. False if it is not open there (K then shows it).
bool App::hover_to_docs() {
    Assist& a = *assist_;
    if (!a.hover_open || !a.hover_at_cursor || a.hover_off != pane_->doc->ed.cursor() || lsp_->hover_markdown().empty()) return false;
    const std::string word = a.hover_w1 > a.hover_w0 ? pane_->doc->ed.buf.text(a.hover_w0, a.hover_w1 - a.hover_w0) : std::string();
    lsp_close(kPopHover);
    docs().from_hover(word, lsp_->hover_markdown());
    return true;
}

// Milliseconds until the mouse has rested long enough for a hover, or a
// server with no documents left is to stop; -1 if neither.
int App::lsp_wait_ms() const {
    const Assist& a = *assist_;
    u64 due = a.hover_due_ns;
    if (const u64 stop = lsp_->next_tick_ns(); stop && (!due || stop < due)) due = stop;
    if (a.extras_due_ns && (!due || a.extras_due_ns < due)) due = a.extras_due_ns;
    if (a.uses_due_ns && (!due || a.uses_due_ns < due)) due = a.uses_due_ns;
    if (a.lens_due_ns && (!due || a.lens_due_ns < due)) due = a.lens_due_ns;
    if (a.ghost_due_ns && (!due || a.ghost_due_ns < due)) due = a.ghost_due_ns;
    // (typing paused: the cursor line's note back then)
    if (const u64 back = a.typed_ns + kNoteAfterTyping; a.typed_ns && back > now_ns() && (!due || back < due)) due = back;
    if (!due) return -1;
    const u64 now = now_ns();
    return due <= now ? 0 : static_cast<int>(std::min<u64>((due - now) / 1'000'000 + 1, 1u << 30));
}

void App::lsp_tick() {
    Assist& a = *assist_;
    if (a.ghost_due_ns && now_ns() >= a.ghost_due_ns) {  // (typing has paused: ghost text asked for)
        a.ghost_due_ns = 0;
        ghost_ask(false);
    }
    if (const u64 stop = lsp_->next_tick_ns(); stop && now_ns() >= stop && lsp_->tick()) {  // (a server that stopped: its pause is over)
        lsp_pending_ = true;
        dirty_ = true;
    }
    if (a.extras_due_ns && now_ns() >= a.extras_due_ns) {  // (a frame asks for the hints and colours now due)
        a.extras_due_ns = 0;
        dirty_ = true;
    }
    if (a.lens_due_ns && now_ns() >= a.lens_due_ns) dirty_ = true;  // (typing has paused: a frame asks for the counts)
    if (a.uses_due_ns && now_ns() >= a.uses_due_ns) {  // (the cursor has rested: the uses of what it is on)
        a.uses_due_ns = 0;
        const Editor& ed = pane_->doc->ed;
        auto word = [&](u64 at) {  // (on a name, or just after one)
            char c = 0;
            return at < ed.buf.size() && ed.buf.read(at, &c, 1) == 1 &&
                   (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80);
        };
        const u64 cur = ed.cursor();
        if (cfg_.lsp_uses && lsp_->ready() && lsp_doc_ == pane_->doc && lsp_->can_highlight() && !ed.has_selection() &&
            (word(cur) || (cur > 0 && word(cur - 1)))) {
            a.uses_ask_doc = pane_->doc->id;
            a.uses_ask_rev = ed.revision();
            lsp_->highlight(cur);
        }
    }
    if (!a.hover_due_ns || now_ns() < a.hover_due_ns) return;
    a.hover_due_ns = 0;
    if ((!lsp_->ready() && !script_sources(true) && !debug_stopped()) || a.comp_open || dragging_ || a.mouse_line < 0) return;
    if (static_cast<u64>(a.mouse_line) >= pane_->doc->ed.buf.line_count()) return;
    const u64 line = static_cast<u64>(a.mouse_line);
    const u64 start = pane_->doc->ed.buf.line_start(line), end = pane_->doc->ed.line_end(line);
    // Past the end of the line there is nothing to describe, except a
    // problem reported right at the end.
    const u32 width = pane_->doc->ed.col_between(start, end);
    if (static_cast<u64>(a.mouse_col) > width) return;
    show_hover(pane_->doc->ed.off_at(line, static_cast<u32>(a.mouse_col)), false);
}

// The view moved under a resting pointer (the debugger's stop shown): the
// hover the pointer had, or was about to have, given up until it moves.
void App::hover_quiet() {
    Assist& a = *assist_;
    a.hover_due_ns = 0;
    a.mouse_line = -1;
    if (a.hover_open && !a.hover_at_cursor) lsp_close(kPopHover);
}

void App::lsp_mouse(float x, float y) {
    Assist& a = *assist_;
    if (!lsp_->ready() && !script_sources(true) && !debug_stopped()) return;
    a.mouse_x = x;
    a.mouse_y = y;
    const int cw = text_cw(), ch = text_ch();
    const double px = x * density_, py = y * density_;
    const double tx = px - pane_->text_x + std::llround(pane_->scroll_x) - pad_x_, ty = py - pane_->text_y + std::llround(pane_->scroll_y);
    const i64 line = ty < 0 ? -1 : static_cast<i64>(line_of_row(static_cast<u64>(ty / ch)));
    i64 col = tx < 0 ? -1 : static_cast<i64>(tx / cw);
    if (const Wrap* w = wrap_on(); w && ty >= 0 && col >= 0) col += w->start_col(static_cast<u64>(ty / ch));  // (a wrapped line's row)
    if (line == a.mouse_line && col == a.mouse_col) return;
    a.mouse_line = line;
    a.mouse_col = col;
    if (a.hover_open && !a.hover_at_cursor) {
        const bool in_popup = px >= a.hover_rect.x && px < a.hover_rect.x + a.hover_rect.w && py >= a.hover_rect.y &&
                              py < a.hover_rect.y + a.hover_rect.h;
        bool on_word = false;
        if (line >= 0 && static_cast<u64>(line) < pane_->doc->ed.buf.line_count() && col >= 0) {
            const u64 off = pane_->doc->ed.off_at(static_cast<u64>(line), static_cast<u32>(col));
            on_word = off >= a.hover_w0 && off <= a.hover_w1 && pane_->doc->ed.buf.line_of(a.hover_off) == static_cast<u64>(line);
        }
        if (!in_popup && !on_word) lsp_close(kPopHover);
        else return;
    }
    a.hover_pending = false;
    a.hover_due_ns = line >= 0 && col >= 0 ? now_ns() + static_cast<u64>(cfg_.lsp_hover_ms * 1e6f) : 0;
}

// ---------------------------------------------------------------- definition

void App::goto_definition() {
    Assist& a = *assist_;
    if (embedded().ldscript_definition()) return;  // (a linker script's own names: appemb.cpp)
    if (!lsp_->ready() && pins().xdc_goto_port(false)) return;  // (a port's name in an XDC file: its declaration in the RTL, apppins.cpp)
    if (!lsp_->ready()) {  // (Vim's gd, with nobody to ask)
        if (bindings_definition(nullptr)) return;  // (Python: a pybind11 or nanobind binding's C++, appnav.cpp)
        if (server_text(*pane_->doc)) notify(why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    const LspLocation loc = lsp_->definition_target();
    // (Python, and the server finds nothing, or only a stub or a library's
    // file: the C++ the name is bound to, from the project's bindings.)
    if (bindings_definition(&loc)) return;
    // Several (an overloaded name, a virtual call, a module defined in two
    // places): listed, to choose from, as the references are.
    if (lsp_->definition_places().size() > 1) {
        remember_place();
        lsp_show_places(lsp_->definition_places(), "Definition");
        return;
    }
    if (!loc.valid()) return definition_missing();
    const bool utf16 = lsp_->counts_utf16();
    const Assist::Place here{lsp_->path(), pane_->doc->ed.cursor()};
    jump_record();  // (Ctrl+- comes back here: app.cpp)
    if (loc.path != lsp_->path() && !open_path(loc.path.c_str())) return;  // in another file, which gets a tab
    a.back.push_back(here);
    if (a.back.size() > 64) a.back.erase(a.back.begin());
    if (pane_->doc->loading) {  // (on its way from another machine: the place, when it is here)
        pane_->doc->goto_line = loc.line;
        pane_->doc->goto_col = loc.character;
        pane_->doc->goto_utf16 = utf16;
        return;
    }
    pane_->doc->ed.move_to(Lsp::offset_at(pane_->doc->ed.buf, loc.line, loc.character, utf16), false);
    scroll_to_cursor(true);
}

// The server found no definition: one the syntax tree has in this file,
// by its name, else said, with the project searched for the name offered.
void App::definition_missing() {
    Doc& d = *pane_->doc;
    const u64 cur = d.ed.cursor();
    u64 a = cur, b = cur;
    char ch = 0;
    while (a > 0 && cur - a < 256 && d.ed.buf.read(a - 1, &ch, 1) == 1 && word_byte(static_cast<u8>(ch))) --a;
    while (b < d.ed.buf.size() && b - cur < 256 && d.ed.buf.read(b, &ch, 1) == 1 && word_byte(static_cast<u8>(ch))) ++b;
    const std::string word = d.ed.buf.text(a, b - a);
    if (word.empty()) return notify("No definition found", 1);
    for (const SyntaxScope& sc : d.syntax.structure().scopes) {
        const std::string_view name = sc.name;
        const bool same = name == word || (name.size() > word.size() + 2 && name.ends_with(word) && name.substr(0, name.size() - word.size()).ends_with("::"));
        if (!same || sc.name_at >= d.ed.buf.size() || (cur >= sc.name_at && cur <= sc.name_at + name.size())) continue;
        jump_record();
        assist_->back.push_back({lsp_->path(), cur});
        d.ed.move_to(sc.name_at, false);
        scroll_to_cursor(true);
        return notify("The server found no definition of '" + word + "': this one is the syntax tree's, in this file");
    }
    notify_act("No definition found for '" + word + "'", 1, "Search the project", [this, word] { find_open(kFindText, word); });
}

// A place a server names (a line and a column from 0, the column as the
// server counts): the file at it, a column in UTF-16 units worked out
// against its text, here or once it has come.
void App::lsp_go_place(const std::string& path, u32 line, u32 character, bool utf16) {
    if (!go_to_place(path, line + 1, character + 1) || !utf16) return;
    Doc& d = *pane_->doc;
    if (d.loading) d.goto_utf16 = true;  // (goto_col is the server's: show_place)
    else if (line < d.ed.buf.line_count()) show_place(line, Lsp::offset_at(d.ed.buf, line, character, true) - d.ed.buf.line_start(line));
}

// Notes where the cursor is, as somewhere go_back() returns to (before
// going to a file or a line that was searched for).
void App::remember_place() {
    jump_record();  // (into the one list Ctrl+- walks: app.cpp)
    Assist& a = *assist_;
    if (pane_->doc->ed.path.empty()) return;
    a.back.push_back({lsp_->attached() ? lsp_->path() : pane_->doc->ed.path, pane_->doc->ed.cursor()});
    if (a.back.size() > 64) a.back.erase(a.back.begin());
}

void App::go_back() {
    Assist& a = *assist_;
    if (a.back.empty()) return;
    const Assist::Place place = a.back.back();
    a.back.pop_back();
    if (place.path != (lsp_->attached() ? lsp_->path() : pane_->doc->ed.path) && !open_path(place.path.c_str())) return;
    pane_->doc->ed.move_to(std::min<u64>(place.off, pane_->doc->ed.buf.size()), false);
    scroll_to_cursor(true);
}

// ---------------------------------------------------------------- ghost text

// Ghost text on show: for the tab in front, as it was when it was asked
// for, the cursor where it was (in Insert mode, with Vim's).
bool App::ghost_shown() {
    const Assist& a = *assist_;
    const Doc& d = *pane_->doc;
    return !a.ghosts.empty() && a.ghost_pick < a.ghosts.size() && d.id == a.ghost_doc && d.ed.revision() == a.ghost_rev && d.ed.cursor() == a.ghost_at &&
           !d.ed.has_selection() && (!cfg_.modal || vim_->mode() == Vim::kInsert);
}

void App::ghost_ask(bool invoked) {
    Assist& a = *assist_;
    if (!cfg_.lsp || lsp_doc_ != pane_->doc || !lsp_->can_inline(cfg_.lsp_ghost)) {
        if (invoked) notify(cfg_.lsp_ghost == "off" ? "Ghost text is off (lsp.inline_completion)" : "No language server of this file's offers ghost text (lsp.inline_completion)");
        return;
    }
    const Editor& ed = pane_->doc->ed;
    a.ghost_doc = pane_->doc->id;
    a.ghost_rev = ed.revision();
    a.ghost_at = ed.cursor();
    lsp_->inline_complete(a.ghost_at, invoked, cfg_.lsp_ghost);
}

void App::ghost_clear() {
    Assist& a = *assist_;
    if (!a.ghosts.empty()) dirty_ = true;
    a.ghosts.clear();
    a.ghost_due_ns = 0;
}

bool App::ghost_accept() {
    Assist& a = *assist_;
    if (!ghost_shown() || a.ghost_pick >= a.ghosts.size()) return false;
    const Assist::Ghost g = a.ghosts[a.ghost_pick];
    Editor& ed = pane_->doc->ed;
    ed.replace(a.ghost_at, std::max(g.end, a.ghost_at), g.text);
    ed.move_to(a.ghost_at + g.text.size(), false);
    a.ghosts.clear();
    scroll_to_cursor();
    dirty_ = true;
    return true;
}

void App::ghost_cycle(int by) {
    Assist& a = *assist_;
    if (!ghost_shown()) return ghost_ask(true);  // (none on show: asked for)
    const size_t n = a.ghosts.size();
    a.ghost_pick = (a.ghost_pick + n + static_cast<size_t>(by < 0 ? n - 1 : 1)) % n;
    dirty_ = true;
}

// Tab takes it (unless the completion list is open: that is Tab's first),
// Alt+] and Alt+[ show the others, Esc lets it go (and does what it does).
bool App::ghost_key(const SDL_KeyboardEvent& k) {
    Assist& a = *assist_;
    if (!ghost_shown()) return false;
    const bool alt = k.mod & SDL_KMOD_ALT, other = k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_SHIFT);
    if (k.key == SDLK_TAB && !alt && !other && !a.comp_open) return ghost_accept();
    if (alt && !other && (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET)) {
        ghost_cycle(k.key == SDLK_RIGHTBRACKET ? 1 : -1);
        term_drop_text_ = true;
        return true;
    }
    if (k.key == SDLK_ESCAPE) ghost_clear();
    return false;
}

// The suggestion on show, drawn dim after the cursor as a note between
// characters (an inlay hint's way): its first line, and how many more.
void App::ghost_layout(FrameDesc& fd) {
    Assist& a = *assist_;
    const Doc& d = *pane_->doc;
    if (!ghost_shown() || a.ghost_pick >= a.ghosts.size() || pane_->view >= fd.view_count) return;
    GridSpec& g = fd.views[pane_->view].grid;
    if (g.doc != d.id) return;
    const std::string& all = a.ghosts[a.ghost_pick].text;
    std::string text = all.substr(0, all.find('\n'));
    for (size_t at; (at = text.find('\t')) != std::string::npos;) text.replace(at, 1, std::string(std::max<u32>(1, cfg_.tab_width), ' '));
    if (text.size() > 400) text.resize(400);
    if (const size_t more = static_cast<size_t>(std::count(all.begin(), all.end(), '\n')); more)
        text += "  \xE2\x8F\x8E +" + std::to_string(more) + (more == 1 ? " line" : " lines");
    if (a.ghosts.size() > 1) text += "  (" + std::to_string(a.ghost_pick + 1) + "/" + std::to_string(a.ghosts.size()) + ")";
    if (text.empty()) return;
    TextBox box;
    box.resize(std::max<u32>(1, width_of(text)), 1);
    put(box, *font_, 0, 0, text, ink::kMuted);
    a.ghost_cells = std::move(box.cells);
    const Buffer& b = d.ed.buf;
    const u64 line = b.line_of(a.ghost_at);
    const GridNote note{line, d.ed.col_between(b.line_start(line), a.ghost_at), a.ghost_cells.data(), static_cast<u32>(a.ghost_cells.size())};
    a.ghost_inserts.assign(g.inserts.begin(), g.inserts.end());
    const auto at = std::ranges::find_if(a.ghost_inserts, [&](const GridNote& n) { return n.line > note.line || (n.line == note.line && n.col > note.col); });
    a.ghost_inserts.insert(at, note);
    g.inserts = a.ghost_inserts;
}

std::string App::ghost_dump() {
    Assist& a = *assist_;
    if (!ghost_shown() || a.ghost_pick >= a.ghosts.size()) return "none";
    return a.ghosts[a.ghost_pick].text + (a.ghosts.size() > 1 ? " (" + std::to_string(a.ghost_pick + 1) + "/" + std::to_string(a.ghosts.size()) + ")" : std::string());
}

// ---------------------------------------------------------------- input

// After typed text has gone in.
void App::lsp_typed(std::string_view text) {
    Assist& a = *assist_;
    a.typed_ns = now_ns();
    // Ghost text: what was shown goes as the text changes; asked for again
    // once typing has paused (in Insert mode, with Vim's modes).
    a.ghosts.clear();
    a.ghost_due_ns = 0;
    if (!text.empty() && cfg_.lsp && cfg_.lsp_ghost != "off" && lsp_doc_ == pane_->doc && (!cfg_.modal || vim_->mode() == Vim::kInsert) &&
        lsp_->can_inline(cfg_.lsp_ghost))
        a.ghost_due_ns = now_ns() + kGhostAfterNs;
    if (text.empty()) return;
    if (own_completion()) {  // (no server completes it: its words and snippets, from the third letter of a word typed in code)
        const char c = text.back();
        const bool ident = word_byte(static_cast<u8>(c));
        if (a.comp_open) {
            if (!ident || !filter_completions()) lsp_close(kPopCompletion);
            dirty_ = true;
        } else if (c == '.' && cfg_.lsp_completion && notebooks().kernel_up()) {  // (a notebook's kernel knows what a value has)
            request_completion('.');
        } else if (ident && cfg_.lsp_completion && code_file()) {  // (in prose, only when asked: Return there ends a line)
            const u64 cur = pane_->doc->ed.cursor();
            u64 start = cur;
            char b;
            while (start > 0 && cur - start < 4 && pane_->doc->ed.buf.read(start - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --start;
            if (cur - start >= 3 && !std::isdigit(static_cast<unsigned char>(pane_->doc->ed.buf.text(start, 1)[0]))) request_completion(0);
        }
        if (!lsp_->ready()) return;
    }
    if (!lsp_->ready()) return;
    lsp_close(kPopHover);
    const char c = text.back();
    const bool ident = word_byte(static_cast<u8>(c));
    if (a.own) {
        // (done above)
    } else if (a.comp_open) {
        // (A list the server said was incomplete: asked again at once, as
        // TriggerForIncompleteCompletions, the rows that still match kept
        // meanwhile; none left, the popup waits for the answer rather than
        // closing until the next key.)
        const bool incomplete = lsp_->completions_incomplete();
        if (!ident) {
            lsp_close(kPopCompletion);
        } else if (!filter_completions()) {
            if (incomplete) {
                a.comp_open = false;
                request_completion(0, true);
            } else {
                lsp_close(kPopCompletion);
            }
        } else if (incomplete) {
            request_completion(0, true);
        }
        dirty_ = true;
    } else if (a.comp_pending && !ident) {
        lsp_close(kPopCompletion);
    }
    if (!a.comp_open && !a.comp_pending && cfg_.lsp_completion && !own_completion()) {
        if (text.size() == 1 && lsp_->completion_trigger(c)) request_completion(c);
        else if (ident) request_completion(0);
    }
    // Signature help: asked when a character the server names is typed,
    // and again as typing goes on while it shows (an inner call's ")" too:
    // it closes when the server says the cursor has left the call).
    if (text.size() == 1 && lsp_->signature_trigger(c)) lsp_->signature(pane_->doc->ed.cursor(), c, a.sig_open);
    else if (a.sig_open) lsp_->signature(pane_->doc->ed.cursor(), 0, true);
}

bool App::lsp_completing() const { return assist_->comp_open; }

// A key press, before the editor sees it. True if it was for a popup or a
// language-server command.
// Option+Up and Option+Down: the overloads of the call, while its
// signature shows and it has more than one (else the line moves, as the
// command has it: so this is asked first).
bool App::lsp_overload_key(const SDL_KeyboardEvent& k) {
    const Assist& a = *assist_;
    const bool ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT, cmd = k.mod & kPrimaryMod;
    if (!a.sig_open || a.comp_open || !alt || ctrl || cmd || shift || (k.key != SDLK_UP && k.key != SDLK_DOWN)) return false;
    if (!lsp_->signature_next(k.key == SDLK_DOWN ? 1 : -1)) return false;
    dirty_ = true;
    return true;
}

bool App::lsp_key(const SDL_KeyboardEvent& k) {
    Assist& a = *assist_;
    if (ghost_key(k)) return true;
    const bool ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    const bool cmd = k.mod & kPrimaryMod;
    if (k.key == SDLK_ESCAPE && !alt) {
        if (!(a.comp_open || a.comp_pending || a.hover_open || a.sig_open)) return false;
        lsp_close(kPopAll);
        return true;
    }
    if (lsp_overload_key(k)) return true;
    if (a.comp_open) {
        const u32 n = static_cast<u32>(a.shown.size()), page = std::max<u32>(1, a.comp_rows);
        auto move = [&](i64 by) {
            const i64 to = static_cast<i64>(a.sel) + by;
            // One step past either end wraps round; a page stops at the end.
            a.sel = by == 1 && to >= n ? 0 : by == -1 && to < 0 ? n - 1 : static_cast<u32>(std::clamp<i64>(to, 0, n - 1));
            a.moved = true;
            dirty_ = true;
        };
        switch (k.key) {
            case SDLK_DOWN: move(1); return true;
            case SDLK_UP: move(-1); return true;
            case SDLK_PAGEDOWN: move(page); return true;
            case SDLK_PAGEUP: move(-static_cast<i64>(page)); return true;
            case SDLK_N:
                if (ctrl) return move(1), true;
                break;
            case SDLK_P:
                if (ctrl) return move(-1), true;
                break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                // (One that would put in what is typed already, `end` after
                // `end`: the list goes, and Enter is a new line, as with no
                // list. Tab takes it all the same.)
                if (completion_is_typed()) {
                    lsp_close(kPopCompletion);
                    return false;
                }
                // (The file's own words, offered as one types: Return ends
                // the line unless one was gone to in the list; Tab takes it.
                // A snippet is taken, and so is what a notebook's kernel
                // offers, the merged list's first.)
                if (a.own && !a.moved && !a.asked && a.sel < a.shown.size() && !comp_items()[a.shown[a.sel].item].snippet &&
                    !(!a.kernel_items.empty() && a.kernel_anchor == a.comp_anchor && a.shown[a.sel].item < a.kernel_items.size())) {
                    lsp_close(kPopCompletion);
                    return false;
                }
                accept_completion();
                return true;
            case SDLK_TAB: accept_completion(); return true;
            default: break;
        }
    }
    // References, rename, formatting and code actions (each says why, when
    // nobody can answer). (The text Option+Shift+F types is not typed.)
    if (k.key == SDLK_F12 && shift && !ctrl && !alt && !cmd) return lsp_references(), true;
    if (k.key == SDLK_F2 && !shift && !ctrl && !alt && !cmd) return lsp_rename(), true;
    if (k.key == SDLK_F && alt && shift && !ctrl && !cmd) {
        lsp_format();
        term_drop_text_ = true;
        return true;
    }
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && alt && !shift && !ctrl && !cmd) {
        lsp_actions();
        term_drop_text_ = true;
        return true;
    }
    if (((ctrl && k.key == SDLK_SPACE && !shift) || (alt && k.key == SDLK_ESCAPE)) && own_completion()) {  // (no server completes it: its words and snippets)
        request_completion(0);
        a.asked = true;
        return true;
    }
    if (!lsp_->ready()) {
        if (k.key == SDLK_F12 && !cmd && !alt && !shift && !ctrl && bindings_definition(nullptr)) return true;  // (Python: a pybind11 or nanobind binding's C++, appnav.cpp)
        // The keys that ask a server for something say why nothing comes of them.
        const bool asks = (ctrl && k.key == SDLK_SPACE) || (alt && k.key == SDLK_ESCAPE) || (cmd && k.key == SDLK_I) || (k.key == SDLK_F12 && !cmd && !alt);
        if (cmd && k.key == SDLK_I && !shift && !alt && (kPrimaryMod == SDL_KMOD_CTRL || !ctrl)) {  // (a peripheral's register while a board is stopped needs no server; Ctrl is Cmd off a Mac)
            if (a.hover_open && a.hover_at_cursor) return lsp_close(kPopHover), true;
            if (periph_hover(pane_->doc->ed.cursor(), false) || script_sources(true)) {  // (or a plugin's words: blit.hover)
                show_hover(pane_->doc->ed.cursor(), true);
                return true;
            }
        }
        if (!asks || !server_text(*pane_->doc)) return false;
        notify(why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return true;
    }
    // Ctrl+Space, or Option+Escape as macOS has it: complete here.
    if ((ctrl && k.key == SDLK_SPACE && !shift) || (alt && k.key == SDLK_ESCAPE)) {
        request_completion(0);
        return true;
    }
    // (Ctrl-S in Insert mode is Neovim's key for it, where Ctrl-S is not "save".)
    const bool vim_insert = cfg_.modal && kPrimaryMod != SDL_KMOD_CTRL && (vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace);
    if ((ctrl && shift && k.key == SDLK_SPACE) || (vim_insert && ctrl && !shift && !alt && k.key == SDLK_S)) {
        lsp_->signature(pane_->doc->ed.cursor());
        return true;
    }
    if (cmd && k.key == SDLK_I) {
        if (a.hover_open && a.hover_at_cursor) lsp_close(kPopHover);
        else show_hover(pane_->doc->ed.cursor(), true);
        return true;
    }
    if (k.key == SDLK_F12 && !shift && !alt && !cmd && !ctrl) {
        lsp_->definition(pane_->doc->ed.cursor());
        return true;
    }
    // Back to where the last jump came from: Ctrl+- on macOS, Alt+Left
    // elsewhere.
#if defined(__APPLE__)
    const bool back = ctrl && k.key == SDLK_MINUS;
#else
    const bool back = alt && k.key == SDLK_LEFT;
#endif
    if (back && !assist_->back.empty()) {
        go_back();
        return true;
    }
    return false;
}

// After a key that moved the cursor or changed the text (other than typing).
void App::lsp_after_key(SDL_Keycode key) {
    Assist& a = *assist_;
    if (!lsp_->attached()) return;
    lsp_close(kPopHover);
    if (a.comp_open || a.comp_pending) {
        const u64 cur = pane_->doc->ed.cursor();
        const bool still = key == SDLK_BACKSPACE && cur >= a.comp_anchor && (cur > a.comp_anchor || a.comp_trigger);
        if (!still) lsp_close(kPopCompletion);
        else if (a.comp_open && lsp_->completions_incomplete()) request_completion(0, true);  // (fewer letters: what the server left out may match now)
        else if (a.comp_open && !filter_completions()) lsp_close(kPopCompletion);
        dirty_ = true;
    }
    // (On another line too, as in an argument list one argument a line:
    // the server says when the cursor is out of the call.)
    if (a.sig_open) lsp_->signature(pane_->doc->ed.cursor(), 0, true);
}

// A mouse press. True if it was used up here: a click on the completion
// list picks from it, and Cmd+click goes to the definition.
bool App::lsp_click(float x, float y, bool cmd) {
    Assist& a = *assist_;
    const int px = static_cast<int>(x * density_), py = static_cast<int>(y * density_);
    if (a.comp_open && px >= a.comp_rect.x && px < a.comp_rect.x + a.comp_rect.w && py >= a.comp_rect.y &&
        py < a.comp_rect.y + a.comp_rect.h) {
        const int row = (py - a.comp_rect.y - font_->cell_h() / 4) / font_->cell_h();
        if (row >= 0 && a.top + static_cast<u32>(row) < a.shown.size()) {
            a.sel = a.top + static_cast<u32>(row);
            accept_completion();
        }
        return true;
    }
    lsp_close(kPopAll);
    if (cmd && (lsp_->can_link() || lsp_->can_define())) {
        lsp_link(offset_at_point(x, y), {}, true);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- links

// The server's links are asked for whole (it has no question for one
// place), each time: they change with the text, and are wanted seldom.
void App::lsp_link(u64 offset, std::string word, bool click) {
    Assist& a = *assist_;
    if (lsp_->can_link()) {
        a.link_pending = click ? 2 : 1;
        a.link_off = offset;
        a.link_word = std::move(word);
        lsp_->link(offset);
        return;
    }
    link_unlinked(offset, std::move(word), click);
}

// A link of the server's: an address to the system's opener, a file to a
// tab (at its line, if it names one).
void App::link_follow(const LspLink& l) {
    if (!l.url.empty()) {
        docs().open_link(l.url);
        return;
    }
    if (!l.at.valid()) {
        notify("The link goes nowhere the server says");
        return;
    }
    if (l.line) {
        go_to_place(l.at.path, l.at.line + 1, l.at.character + 1);
        return;
    }
    if (!is_remote(l.at.path) && !SDL_GetPathInfo(l.at.path.c_str(), nullptr)) {
        notify("No file " + l.at.path, 1);
        return;
    }
    remember_place();
    open_path(l.at.path.c_str(), true);
}

// No link of the server's there: a click goes to the definition, as
// before; gx takes what is written there, an address to the opener and
// anything else as gf takes a file's name.
void App::link_unlinked(u64 offset, std::string word, bool click) {
    if (click) {
        if (lsp_->can_define()) lsp_->definition(offset);
        return;
    }
    // (A sentence's full stop after an address, or the bracket around it, is not part of it.)
    while (!word.empty() && std::strchr(".,;:!?", word.back())) word.pop_back();
    for (const auto& [open, close] : {std::pair{'(', ')'}, std::pair{'[', ']'}, std::pair{'{', '}'}}) {
        if (!word.empty() && word.front() == open && std::ranges::count(word, close) <= 1) word.erase(0, 1);
        if (!word.empty() && word.back() == close && std::ranges::count(word, open) < std::ranges::count(word, close)) word.pop_back();
    }
    while (!word.empty() && std::strchr(".,;:!?", word.back())) word.pop_back();
    if (word.empty()) {
        notify("No link under the cursor");
        return;
    }
    const size_t scheme = word.find("://");
    const bool address = (scheme != std::string::npos && scheme > 0 &&
                          std::all_of(word.begin(), word.begin() + static_cast<std::ptrdiff_t>(scheme), [](char c) { return std::isalnum(static_cast<u8>(c)) || c == '+' || c == '-' || c == '.'; })) ||
                         word.starts_with("mailto:") || word.starts_with("www.");
    if (!address) {
        if (doc_library().link(word)) return;  // (RM0090#page=12: the document library's)
        open_named(word);
        return;
    }
    if (word.starts_with("file://")) {  // (a file of this machine's: in blit)
        std::string path = Lsp::uri_path(word);
        if (!path.empty()) {
            if (!SDL_GetPathInfo(path.c_str(), nullptr)) notify("No file " + path, 1);
            else go_to_place(path, 0, 0);
            return;
        }
    }
    docs().open_link(word.starts_with("www.") ? "https://" + word : word);
}

void App::open_url(const std::string& url) {
    if (const char* e = std::getenv("BLIT_NO_OPEN"); e && *e && std::strcmp(e, "0") != 0) {  // (the tests: said, not opened in the browser)
        std::fprintf(stderr, "open url: %s\n", url.c_str());
        return;
    }
    if (win_) SDL_OpenURL(url.c_str());
    else std::fprintf(stderr, "blit: opens %s\n", url.c_str());
}

// ---------------------------------------------------------------- drawing

// Works out the squiggles for the visible lines and the message for the
// cursor's line. Redone only when the text, the view or the diagnostics
// change.
void App::lsp_decorate(const GridSpec& g) {
    Assist& a = *assist_;
    static const std::vector<Diagnostic> none;
    const std::vector<Diagnostic>* of = lsp_->diagnostics_of(pane_->doc->id);  // (the split's own file's, whether or not it is followed yet)
    const std::vector<Diagnostic>& diags = of ? *of : none;
    if (diags.empty()) {
        a.decos.clear();
        a.notes.clear();
        a.deco_gen = ~0ull;
        return;
    }
    // The first column the view's right edge cuts (a message stops short of it).
    const i64 right = std::llround(pane_->scroll_x) - pad_x_ + (pane_->x1 - pane_->text_x);
    const u32 edge = right > 0 ? static_cast<u32>(right / text_cw()) : 0;
    // (While typing, in Insert mode or a moment after a key typed: the
    // cursor line's note not drawn, as it would change with every key.)
    const bool typing = (cfg_.modal && (vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace)) || (a.typed_ns && now_ns() < a.typed_ns + kNoteAfterTyping);
    if (a.deco_typing == typing && a.deco_gen == lsp_->diagnostics_generation() && a.deco_top == g.top_line && a.deco_rows == g.rows && a.deco_key == g.rows_key && a.deco_doc == pane_->doc->id &&
        a.deco_rev == pane_->doc->ed.revision() && a.deco_line == pane_->cur_line && a.deco_font == font_->generation() && a.deco_edge == edge)
        return;
    a.deco_typing = typing;
    a.deco_gen = lsp_->diagnostics_generation();
    a.deco_doc = pane_->doc->id;
    a.deco_top = g.top_line;
    a.deco_rows = g.rows;
    a.deco_key = g.rows_key;
    a.deco_rev = pane_->doc->ed.revision();
    a.deco_line = pane_->cur_line;
    a.deco_font = font_->generation();
    a.deco_edge = edge;
    a.decos.clear();
    a.notes.clear();
    a.note_cells.clear();

    const Buffer& b = pane_->doc->ed.buf;
    const u64 lines = b.line_count();
    const u64 first = g.top_line, last = std::min<u64>(lines, g.bottom());  // [first, last)
    if (first >= last) return;
    const u64 lo = b.line_start(first), hi = last >= lines ? b.size() + 1 : b.line_start(last);
    // The first problem that reaches into view: the furthest any reaches,
    // of those up to each one, only grows, so it can be searched for.
    if (a.reach_gen != lsp_->diagnostics_generation() || a.reach.size() != diags.size() || a.reach_doc != pane_->doc->id) {
        a.reach_gen = lsp_->diagnostics_generation();
        a.reach_doc = pane_->doc->id;
        a.reach.resize(diags.size());
        u64 far = 0;
        for (size_t i = 0; i < diags.size(); ++i) a.reach[i] = far = std::max(far, std::max(diags[i].end, diags[i].start + 1));
    }
    const size_t from = static_cast<size_t>(std::upper_bound(a.reach.begin(), a.reach.end(), lo) - a.reach.begin());
    const Diagnostic* note = nullptr;
    for (size_t i = from; i < diags.size(); ++i) {
        const Diagnostic& d = diags[i];
        if (d.start >= hi) break;  // sorted by start
        if (std::max(d.end, d.start + 1) <= lo) continue;
        if (d.severity == 4 && (d.tags & Diagnostic::kUnnecessary)) continue;  // (code not needed: drawn faded instead, lsp_tags)
        const u64 l0 = std::max(first, b.line_of(d.start)), l1 = std::min(last - 1, b.line_of(d.end));
        for (u64 line = l0; line <= l1; ++line) {
            const u64 ls = b.line_start(line);
            GridDeco deco;
            deco.line = line;
            deco.kind = d.severity;
            deco.col0 = d.start > ls ? pane_->doc->ed.col_between(ls, d.start) : 0;
            deco.col1 = b.line_of(d.end) == line ? pane_->doc->ed.col_between(ls, d.end) : pane_->doc->ed.col_between(ls, pane_->doc->ed.line_end(line));
            if (deco.col1 <= deco.col0) deco.col1 = deco.col0 + 1;  // a problem at a point still shows
            a.decos.push_back(deco);
        }
        // The cursor's line shows its first error in words. (Warnings and
        // hints keep to their underline: the hover and the Problems tab say them.)
        if (cfg_.lsp_inline && !typing && !note && d.severity == 1 && b.line_of(d.start) <= pane_->cur_line && b.line_of(d.end) >= pane_->cur_line &&
            pane_->cur_line >= first && pane_->cur_line < last)
            note = &d;
    }
    if (note) {
        // Three columns after the code, and cut short of the view's edge; with
        // only a few columns left there, not at all.
        const u64 ls = b.line_start(pane_->cur_line);
        const u32 col = pane_->doc->ed.col_between(ls, pane_->doc->ed.line_end(pane_->cur_line)) + 3;
        const u32 room = edge > col + 1 ? edge - col - 1 : 0;
        if (room >= 8) {
            const std::string text = fit_text(std::string_view(note->message).substr(0, note->message.find('\n')), room);
            TextBox box;
            box.resize(std::max<u32>(width_of(text), 1), 1);
            put(box, *font_, 0, 0, text, ink::kError);
            a.note_cells = std::move(box.cells);
            a.notes.push_back({pane_->cur_line, col, a.note_cells.data(), static_cast<u32>(a.note_cells.size())});
        }
    }
}

// Adds the language server's part of a frame: underlines, and whichever
// popups are open.
void App::lsp_layout(int w, int h, FrameDesc& fd) {
    Assist& a = *assist_;
    popups_drawn_ = 0;
    if (a.refs_picker && !find_open_) a.refs_picker = false;
    if (find_open_ && !a.refs_picker) a.refs_live = false;  // (another list in the box: F4 is its)
    lsp_extras(fd);
    lsp_tags(fd);
    ghost_layout(fd);
    if (!lsp_->attached() && !lsp_->diagnostics_of(pane_->doc->id) && !a.hover_open && !a.comp_open) return;  // (with no server: a hover of a register while a board is stopped; the file's own words to complete)
    // The wave under a problem: about a tenth of a line high.
    const float amp = std::max(1.0f, std::round(1.1f * scale_)), thick = std::max(1.0f, 0.75f * scale_);
    fd.squiggle[0] = 4 * amp;
    fd.squiggle[1] = amp;
    fd.squiggle[2] = thick;
    fd.squiggle[3] = amp + thick * 0.5f + 0.5f;
    // Problems show in the split that has the keyboard: its file is the one
    // the language server is following.
    if (focus_view_ < fd.view_count) {
        GridSpec& grid = fd.views[focus_view_].grid;
        lsp_decorate(grid);
        grid.decos = a.decos;
        grid.notes = a.notes;
        // The uses of the symbol at the cursor: asked for once it has rested
        // (lsp_tick), shown while it stays on one of them and the text is
        // as it was when they were found.
        const Editor& ed = pane_->doc->ed;
        const u64 cur = ed.cursor();
        if (cur != a.uses_seen_cur || pane_->doc->id != a.uses_seen_doc || ed.revision() != a.uses_seen_rev) {
            a.uses_seen_cur = cur, a.uses_seen_doc = pane_->doc->id, a.uses_seen_rev = ed.revision();
            a.uses_due_ns = cfg_.lsp_uses ? now_ns() + 120'000'000 : 0;
        }
        if (lsp_uses_shown()) {
            a.decos_all.assign(a.decos.begin(), a.decos.end());
            const u64 lines = ed.buf.line_count(), bottom = std::min<u64>(grid.bottom(), lines);
            const u64 from = ed.buf.line_start(std::min(grid.top_line, lines ? lines - 1 : 0)), to = bottom < lines ? ed.buf.line_start(bottom) : ed.buf.size() + 1;
            for (auto it = std::ranges::lower_bound(a.uses, from, {}, &std::pair<u64, u64>::first); it != a.uses.end() && it->first < to; ++it) {  // (those on show alone)
                const auto [lo, hi] = *it;
                const u64 line = ed.buf.line_of(lo);
                if (ed.buf.line_of(hi) != line) continue;
                const u64 start = ed.buf.line_start(line);
                const u32 c0 = ed.col_between(start, lo), c1 = ed.col_between(start, hi);
                a.decos_all.push_back({line, c0, std::max(c1, c0 + 1), kDecoMatch});
            }
            grid.decos = a.decos_all;
        }
    }

    const int cw = font_->cell_w(), ch = font_->cell_h();
    const int tcw = text_cw(), tch = text_ch();  // (the text's cells: a zoomed split's own; the boxes keep the window's)
    const i64 sx = std::llround(pane_->scroll_x), sy = std::llround(pane_->scroll_y);
    const Look lk = look();
    const int pad_x = lk.edge, pad_y = lk.pad_y, gap = lk.gap;
    const float border = static_cast<float>(lk.hair);
    // Pixel position of the top-left of the character cell at an offset.
    auto at_offset = [&](u64 off, int* x, int* y) {
        const u64 line = pane_->doc->ed.buf.line_of(off);
        *x = static_cast<int>(pane_->text_x + pad_x_ + static_cast<i64>(pane_->doc->ed.col_between(pane_->doc->ed.buf.line_start(line), off)) * tcw - sx);
        *y = static_cast<int>(pane_->text_y + static_cast<i64>(row_of_line(line)) * tch - sy);
    };
    // Places a box so that its text starts at x and it sits just below the
    // line at y, or just above when `above` is asked for or there is no
    // room below. Returns false if the line is not on screen.
    auto place = [&](const TextBox& box, int x, int y, bool above, SDL_Rect* rect, int kind) -> Popup* {
        if (fd.popup_count >= std::size(fd.popups) || box.cols == 0 || box.rows == 0) return nullptr;
        if (y + tch <= 0 || y >= h) return nullptr;
        Popup& p = fd.popups[fd.popup_count];
        p.cols = box.cols;
        p.rows = box.rows;
        p.cells = box.cells.data();
        p.pad_x = pad_x;
        p.pad_y = pad_y;
        p.w = static_cast<int>(box.cols) * cw + 2 * pad_x;
        p.h = static_cast<int>(box.rows) * ch + 2 * pad_y;
        p.border_px = border;
        const int below_y = y + tch + gap, above_y = y - p.h - gap;
        const bool fits_below = below_y + p.h <= h, fits_above = above_y >= 0;
        p.y = above ? (fits_above || !fits_below ? above_y : below_y) : (fits_below || !fits_above ? below_y : above_y);
        p.x = std::clamp(x - pad_x, std::min(pane_->text_x, std::max(0, w - p.w)), std::max(0, w - p.w));
        if (rect) *rect = {p.x, p.y, p.w, p.h};
        fx_float(p, kind);
        ++fd.popup_count;
        return &p;
    };
    const u32 max_cols = static_cast<u32>(std::max(20, (w - 4 * cw) / cw));

    // The cursor line's problems in full, under it, when the note at its
    // end does not say all of them (several, or a message of more lines or
    // more than fits there); not while typing, nor over another box.
    if (cfg_.lsp_inline && !a.sig_open && !a.hover_open && !a.comp_open && !a.deco_typing) {
        static const std::vector<Diagnostic> none;
        const std::vector<Diagnostic>* of = lsp_->diagnostics_of(pane_->doc->id);
        const Buffer& b = pane_->doc->ed.buf;
        std::vector<const Diagnostic*> here;
        for (const Diagnostic& d : of ? *of : none)
            if (b.line_of(d.start) <= pane_->cur_line && b.line_of(std::max(d.end, d.start)) >= pane_->cur_line) here.push_back(&d);
        bool more = here.size() > 1;
        if (here.size() == 1) {
            const std::string& msg = here[0]->message;
            const u32 room = a.notes.empty() ? 0 : a.notes.front().count;  // (what the note had room for)
            more = msg.find('\n') != std::string::npos || here[0]->severity != 1 || width_of(msg) > room;
        }
        if (more && !here.empty()) {
            std::vector<Line> lines;
            for (const Diagnostic* d : here) {
                const u32 ink = d->severity == 1 ? ink::kError.ink : d->severity == 2 ? kInkDiagnostic + 1 : kInkMuted;
                std::string_view rest = d->message;
                bool first = true;
                while (!rest.empty() || first) {
                    const size_t nl = rest.find('\n');
                    lines.push_back({std::string(rest.substr(0, nl)), first ? ink : kInkMuted, 0, false, 0, 0, 0, 0});
                    rest = nl == std::string_view::npos ? std::string_view{} : rest.substr(nl + 1);
                    first = false;
                }
            }
            set_lines(a.diag_box, *font_, wrap(lines, std::min<u32>(max_cols, 100), 12));
            int x, y;
            at_offset(b.line_start(pane_->cur_line), &x, &y);
            place(a.diag_box, x, y, false, nullptr, kFxHover);
        }
    }

    if (a.sig_open) {
        const SignatureInfo& sig = lsp_->signature_info();
        std::vector<Line> lines;
        Line l;
        l.text = sig.label;
        l.mark0 = sig.param_start;
        l.mark1 = sig.param_end;
        l.mark_ink = ink::kAccentStrong.ink;  // (the argument being typed: where the cursor is)
        l.mark_style = ink::kAccentStrong.style;
        if (sig.count > 1) l.text += "   " + std::to_string(sig.index + 1) + "/" + std::to_string(sig.count);
        lines.push_back(std::move(l));
        for (const InfoLine& d : sig.doc) {
            if (lines.size() >= 4) break;
            lines.push_back({d.text, kInkMuted, 0, false, 0, 0, 0, 0});
        }
        set_lines(a.sig_box, *font_, wrap(lines, std::min<u32>(max_cols, kInfoCols), 6));
        int x, y;
        at_offset(pane_->doc->ed.cursor(), &x, &y);
        place(a.sig_box, x, y, true, nullptr, kFxSignature);
    }

    if (a.comp_open && !a.shown.empty()) {
        const std::vector<CompletionItem>& items = comp_items();
        const u32 rows = std::min<u32>(static_cast<u32>(a.shown.size()), 10);
        a.comp_rows = rows;
        a.sel = std::min<u32>(a.sel, static_cast<u32>(a.shown.size()) - 1);
        if (a.sel < a.top) a.top = a.sel;
        if (a.sel >= a.top + rows) a.top = a.sel - rows + 1;
        a.top = std::min<u32>(a.top, static_cast<u32>(a.shown.size()) - rows);
        // Columns: kind letter, label, then the detail in a quieter ink.
        u32 label_w = 8, detail_w = 0;
        for (u32 r = 0; r < rows; ++r) {
            const CompletionItem& it = items[a.shown[a.top + r].item];
            label_w = std::max(label_w, width_of(it.label));
            detail_w = std::max(detail_w, width_of(it.detail));
        }
        label_w = std::min<u32>(label_w, 48);
        detail_w = std::min<u32>(detail_w, 36);
        const u32 cols = std::min<u32>(max_cols, 2 + label_w + (detail_w ? 2 + detail_w : 0));
        a.comp_box.resize(cols, rows);
        const std::string prefix = pane_->doc->ed.cursor() >= a.comp_anchor ? pane_->doc->ed.buf.text(a.comp_anchor, pane_->doc->ed.cursor() - a.comp_anchor) : std::string();
        std::vector<u32> hits;
        for (u32 r = 0; r < rows; ++r) {
            const CompletionItem& it = items[a.shown[a.top + r].item];
            const KindTag tag = kind_tag(it.kind);
            a.comp_box.put(*font_, r, 0, std::string_view(&tag.letter, 1), tag.ink);
            // The letters that matched what was typed stand out.
            const bool same = it.filter == it.label || it.label.starts_with(it.filter);
            if (same) lsp_match(prefix, it.filter, &hits);
            else hits.clear();
            u32 c = 2;
            size_t hit = 0;
            const u8* p = reinterpret_cast<const u8*>(it.label.data());
            for (size_t i = 0; i < it.label.size() && c < 2 + label_w;) {
                const Decoded d = decode_utf8(p + i, it.label.size() - i);
                while (hit < hits.size() && hits[hit] < i) ++hit;
                const bool matched = hit < hits.size() && hits[hit] == i;
                Ink in = matched ? ink::kAccentStrong : ink::kText;
                if (it.deprecated && font_->ensure_style(in.style | Font::kStrike)) in.style |= Font::kStrike;  // (deprecated: struck through)
                c = put(a.comp_box, *font_, r, c, std::string_view(it.label).substr(i, d.len), in);
                i += d.len;
            }
            if (detail_w) put(a.comp_box, *font_, r, 2 + label_w + 2, it.detail, ink::kMuted);
            if (a.top + r == a.sel) a.comp_box.select_row(r);
        }
        int x, y;
        at_offset(a.comp_anchor, &x, &y);
        const Popup* list = place(a.comp_box, x - 2 * cw, y, false, &a.comp_rect, kFxCompletion);
        // What the selected item is, beside the list (the server asked for
        // the rest of it, where it said little).
        if (!a.own) lsp_->resolve_completion(a.shown[a.sel].item);
        const CompletionItem& sel = items[a.shown[a.sel].item];
        if (list && (!sel.doc.empty() || width_of(sel.detail) > detail_w)) {
            std::vector<Line> lines;
            if (!sel.detail.empty()) lines.push_back({sel.detail, 0, 0, false, 0, 0, 0, 0});
            if (!sel.doc.empty()) {
                if (!lines.empty()) lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
                std::string_view rest = sel.doc;
                while (!rest.empty()) {
                    const size_t nl = rest.find('\n');
                    lines.push_back({std::string(rest.substr(0, nl)), kInkMuted, 0, false, 0, 0, 0, 0});
                    rest = nl == std::string_view::npos ? std::string_view{} : rest.substr(nl + 1);
                }
            }
            const int right = list->x + list->w, room_right = w - right - gap, room_left = list->x - gap;
            const int room = std::max(room_right, room_left);
            const u32 doc_cols = static_cast<u32>(std::clamp((room - 2 * pad_x) / cw, 0, 56));
            if (doc_cols >= 16 && fd.popup_count < std::size(fd.popups)) {
                set_lines(a.doc_box, *font_, wrap(lines, doc_cols, 12));
                Popup& p = fd.popups[fd.popup_count++];
                p.cols = a.doc_box.cols;
                p.rows = a.doc_box.rows;
                p.cells = a.doc_box.cells.data();
                p.pad_x = pad_x;
                p.pad_y = pad_y;
                p.w = static_cast<int>(p.cols) * cw + 2 * pad_x;
                p.h = static_cast<int>(p.rows) * ch + 2 * pad_y;
                p.border_px = border;
                p.x = room_right >= p.w || room_right >= room_left ? right + gap : list->x - gap - p.w;
                p.y = std::clamp(a.comp_rect.y, 0, std::max(0, h - p.h));
                fx_float(p, kFxDoc);
            }
        }
    }

    if (a.hover_open && !a.hover_lines.empty()) {
        int x, y;
        at_offset(a.hover_at_cursor ? pane_->doc->ed.cursor() : a.hover_w0, &x, &y);
        // No more rows than there is room for on the roomier side of the
        // line (the rest is "…"), so that none of it is off the window.
        const int room = std::max(y - gap, h - (y + tch + gap)) - 2 * pad_y;
        set_lines(a.hover_box, *font_, wrap(a.hover_lines, std::min<u32>(max_cols, kInfoCols), static_cast<size_t>(std::clamp(room / ch, 1, 18))));
        if (!place(a.hover_box, x, y, !a.sig_open, &a.hover_rect, kFxHover)) a.hover_rect = {};
    }
    popups_drawn_ = fd.popup_count;
}

u32 App::lsp_popups_open() const { return popups_drawn_; }

// The settings changed: every server stops, to be started again as they
// now say, and those that failed may be tried again.
void App::lsp_forgive() {
    assist_->failed.clear();
    assist_->tried.clear();
    assist_->said_missing.clear();
    lsp_doc_ = nullptr;
    lsp_->shutdown();
}

// ---------------------------------------------------------------- inlay hints and semantic colours

namespace {

// How long a text stands still before its hints and colours are asked for
// again (each key would otherwise ask, and the answers be out of date).
constexpr u64 kSettleNs = 250'000'000;

// The servers' kinds of token that say more than tree-sitter does, and the
// capture each is coloured as when the theme has no "lsp.KIND" of its own.
// (Keywords, strings, numbers and operators are left to tree-sitter, which
// tells more of them apart; so are plain variables. A comment is clangd's
// line that the preprocessor leaves out, drawn as a comment is: see
// Lsp's drop_device_lines() for those of a HIP device branch.)
struct TokenCapture {
    std::string_view type, capture, builtin;
};
constexpr TokenCapture kTokenCaptures[] = {
    {"namespace", "module", "module"},
    {"type", "type", "type.builtin"},
    {"class", "type", "type.builtin"},
    {"enum", "type", "type.builtin"},
    {"interface", "type", "type.builtin"},
    {"struct", "type", "type.builtin"},
    {"concept", "type", "type"},
    {"typeParameter", "type.parameter", "type.parameter"},
    {"parameter", "variable.parameter", "variable.parameter"},
    {"property", "property", "property"},
    {"enumMember", "constant", "constant.builtin"},
    {"function", "function", "function.builtin"},
    {"method", "function.method", "function.builtin"},
    {"macro", "function.macro", "function.macro"},
    {"decorator", "attribute", "attribute"},
    {"comment", "comment", "comment"},
};

}  // namespace

// An inlay hint as it is drawn: its label (cut short if it is long), with
// the room the server asks for either side.
std::string App::hint_text(const InlayHint& h) { return (h.pad_left ? " " : "") + fit_text(h.label, 40) + (h.pad_right ? " " : ""); }

// Each view's inlay hints (as notes between characters) and the servers'
// colours (a layer of marks over tree-sitter's, for the lines on show),
// asked for once a text has stood still a moment, and worked out again only
// when what they are made from changes.
void App::lsp_extras(FrameDesc& fd) {
    Assist& a = *assist_;
    a.extras_due_ns = 0;
    if (!cfg_.lsp || (!cfg_.lsp_inlay_hints && !cfg_.lsp_semantic)) return;
    const u64 now = now_ns();
    for (const std::unique_ptr<Pane>& pp : panes_) {
        Pane& p = *pp;
        if (!p.doc || p.view >= fd.view_count) continue;
        Doc& d = *p.doc;
        GridSpec& g = fd.views[p.view].grid;
        if (fd.views[p.view].buf != &d.ed.buf || g.doc != d.id || !lsp_->is_open(d.id)) continue;
        Assist::Extras& x = a.extras[p.view];
        if (x.doc != d.id || x.rev != d.ed.revision()) {
            x.rev_ns = x.doc == d.id ? now : 0;  // (another file in the view: asked about at once)
            x.doc = d.id;
            x.rev = d.ed.revision();
            x.hints_key = x.merged_key = ~0ull;
        }
        const bool settled = now - x.rev_ns >= kSettleNs;
        if (!settled && (!a.extras_due_ns || x.rev_ns + kSettleNs < a.extras_due_ns)) a.extras_due_ns = x.rev_ns + kSettleNs;
        const Buffer& b = d.ed.buf;
        const u64 lines = b.line_count();
        const u64 first = g.top_line, last = std::min<u64>(lines, g.bottom());  // [first, last)
        if (first >= last) continue;

        // Inlay hints: those on show, but not on the cursor's line, where
        // the cursor goes by the text's own columns.
        if (cfg_.lsp_inlay_hints && lsp_->can_hint(d.id)) {
            if (settled && !lsp_->hints_cover(d.id, first, last - 1))
                lsp_->ask_hints(d.id, first > g.rows / 2 ? first - g.rows / 2 : 0, last + g.rows / 2);
            const u64 key = (((lsp_->hints_generation(d.id) * 1000003 + first) * 1000003 + last) * 1000003 + p.cur_line) * 1000003 + font_->generation();
            if (key != x.hints_key) {
                x.hints_key = key;
                x.notes.clear();
                x.cells.clear();
                x.labels.clear();
                const std::vector<InlayHint>& hints = *lsp_->hints(d.id);
                const u64 lo = b.line_start(first), hi = last < lines ? b.line_start(last) : b.size() + 1;
                auto from = std::lower_bound(hints.begin(), hints.end(), lo, [](const InlayHint& h, u64 off) { return h.off < off; });
                std::vector<std::pair<size_t, u32>> spans;  // (where in cells, how many) of each note
                TextBox box;
                for (auto it = from; it != hints.end() && it->off < hi; ++it) {
                    const u64 line = b.line_of(std::min(it->off, b.size()));
                    if (line == p.cur_line) continue;
                    const std::string text = hint_text(*it);
                    box.resize(std::max<u32>(1, width_of(text)), 1);
                    put(box, *font_, 0, 0, text, ink::kMuted);
                    x.notes.push_back({line, d.ed.col_between(b.line_start(line), it->off), nullptr, box.cols});
                    spans.push_back({x.cells.size(), box.cols});
                    x.labels.push_back(text);
                    x.cells.insert(x.cells.end(), box.cells.begin(), box.cells.end());
                }
                for (size_t i = 0; i < x.notes.size(); ++i) x.notes[i].cells = x.cells.data() + spans[i].first;
                // (In order of line and column: they come so, as the hints are sorted by place.)
            }
            g.inserts = x.notes;
        }

        // The servers' colours, laid over tree-sitter's where they say more.
        // (A file with no tree-sitter colours of its own gets the server's alone.)
        const std::vector<SemanticToken>* toks = lsp_->tokens(d.id);
        const Highlights* own = d.syntax.active() ? &d.syntax.highlights() : nullptr;
        static const Highlights kNone;
        if (cfg_.lsp_semantic && lsp_->can_tokens(d.id) && !d.marks && g.highlights == own) {
            if (settled && !lsp_->tokens_current(d.id)) lsp_->ask_tokens(d.id);
            if (!toks || toks->empty()) continue;
            // The style table: tree-sitter's styles as pick_theme() made
            // them, then one for each kind of token, in an ink of its own
            // (or one already showing that colour).
            const std::vector<std::string>& types = *lsp_->token_types(d.id);
            const u32 styles = own ? static_cast<u32>(std::min<size_t>(d.syntax.style_names().size(), 256)) : 1;
            bool inks_hold = true;
            for (const auto& [ink, c] : x.inks)
                inks_hold = inks_hold && theme_.palette[ink][0] == c.r && theme_.palette[ink][1] == c.g && theme_.palette[ink][2] == c.b && theme_.palette[ink][3] == 1;
            const u64 lut_key = (reinterpret_cast<u64>(&types) * 31 + styles) * 2 + (dark() ? 1 : 0);
            if (lut_key != x.lut_key || !inks_hold || x.styles != styles || (own && std::memcmp(x.lut, d.style_bits, styles * sizeof(u32)) != 0)) {
                x.lut_key = lut_key;
                x.styles = styles;
                x.merged_key = ~0ull;
                if (own) std::memcpy(x.lut, d.style_bits, styles * sizeof(u32));
                std::fill(x.lut + (own ? styles : 0), x.lut + 256, 0u);
                x.inks.clear();
                x.type_style.assign(types.size(), 0);
                x.builtin_style.assign(types.size(), 0);
                const ThemeColors& tc = cfg_.theme(dark());  // (as pick_theme() chose it)
                u32 next = styles;
                std::vector<std::string>& made = x.made;
                made.clear();
                auto style_of = [&](const std::string& capture) -> u8 {
                    for (size_t i = 0; i < made.size(); ++i)
                        if (made[i] == capture) return static_cast<u8>(styles + i);
                    if (next >= 256) return 0;
                    const TokenStyle st = tc.syntax_style(capture);
                    u32 face = cfg_.font_style_of(st);
                    if (!font_->ensure_style(face)) face = 0;
                    // The ink: one already that colour, else a free one.
                    u32 ink = 0;
                    for (u32 i = 1; i < kInkSyntaxEnd && !ink; ++i)
                        if (theme_.palette[i][3] == 1 && theme_.palette[i][0] == st.color.r && theme_.palette[i][1] == st.color.g && theme_.palette[i][2] == st.color.b) ink = i;
                    for (u32 i = 1; i < kInkSyntaxEnd && !ink; ++i)
                        if (theme_.palette[i][3] == 0) {
                            ink = i;
                            std::ranges::copy(std::array<float, 4>{st.color.r, st.color.g, st.color.b, 1}, theme_.palette[i]);
                            std::ranges::copy(std::array<float, 4>{st.color.r, st.color.g, st.color.b, 1}, fd.theme.palette[i]);  // (this frame's copy was taken already)
                        }
                    if (ink) x.inks.push_back({ink, st.color});
                    x.lut[next] = (ink << kCellInkShift) | (face << Font::kStyleShift);
                    made.push_back(capture);
                    return static_cast<u8>(next++);
                };
                for (size_t t = 0; t < types.size(); ++t)
                    for (const TokenCapture& tcap : kTokenCaptures) {
                        if (types[t] != tcap.type) continue;
                        // A theme's own "lsp.KIND" first, else the capture tree-sitter would use.
                        const std::string theme_key = "lsp." + types[t];
                        const bool themed = std::ranges::any_of(tc.syntax, [&](const ThemeColors::Entry& e) { return e.capture == theme_key; });
                        x.type_style[t] = style_of(themed ? theme_key : std::string(tcap.capture));
                        x.builtin_style[t] = style_of(themed ? theme_key : std::string(tcap.builtin));
                    }
                x.comment_type = -1;
                for (size_t t = 0; t < types.size() && x.comment_type < 0; ++t)
                    if (types[t] == "comment" && x.type_style[t]) x.comment_type = static_cast<int>(t);
                x.ts_comment.assign(styles, false);
                if (own)
                    for (u32 i = 0; i < styles; ++i) x.ts_comment[i] = d.syntax.style_names()[i].starts_with("comment");
                dirty_ = true;
            }
            // The marks for the lines on show: tree-sitter's, with the
            // tokens' runs laid over them. Made again when either changes,
            // for the lines on show, or when the view goes past the lines
            // they were made for, then for half a screen more above and
            // below as well (scrolling makes them again only now and then).
            const Highlights& hl = own ? *own : kNone;
            const u64 merged_key = (((lsp_->tokens_generation(d.id) * 1000003 + reinterpret_cast<u64>(hl.off.data())) * 1000003 + hl.size()) * 1000003 + hl.base) * 1000003 + x.lut_key;
            if (merged_key != x.merged_key || first < x.merged_first || last > x.merged_last) {
                const u64 more = merged_key == x.merged_key ? g.rows / 2 : 0;
                x.merged_key = merged_key;
                x.merged_first = first > more ? first - more : 0;
                x.merged_last = std::min(lines, last + more);
                const std::vector<std::string>& mods = *lsp_->token_modifiers(d.id);
                u32 library = 0;  // (the modifier bit for "defaultLibrary")
                for (size_t i = 0; i < mods.size() && i < 32; ++i)
                    if (mods[i] == "defaultLibrary") library = 1u << i;
                const u64 lo = b.line_start(x.merged_first), hi = x.merged_last < lines ? b.line_start(x.merged_last) : b.size();
                Highlights& m = x.merged;
                m.clear();
                m.base = lo;
                m.end = hi;
                size_t si = hl.empty() ? 0 : hl.upper(lo);  // tree-sitter's next mark
                u8 ts = si > 0 && lo < hl.end ? hl.style[si - 1] : 0;
                auto put_mark = [&](u64 at, u8 style) {
                    if (!m.off.empty() && m.style.back() == style) return;
                    if (!m.off.empty() && m.off.back() == static_cast<u32>(at - lo)) {
                        m.style.back() = style;
                        return;
                    }
                    m.off.push_back(static_cast<u32>(at - lo));
                    m.style.push_back(style);
                };
                // Tree-sitter's marks from `from` up to `to`, with the style in force at `from`.
                auto syntax_to = [&](u64 from, u64 to) {
                    while (si < hl.size() && hl.at(si) <= from) ts = hl.style[si++];
                    if (from >= hl.end) ts = 0;
                    put_mark(from, ts);
                    while (si < hl.size() && hl.at(si) < to) {
                        ts = hl.style[si];
                        put_mark(hl.at(si++), ts);
                    }
                };
                u64 pos = lo;
                auto t = std::lower_bound(toks->begin(), toks->end(), lo, [](const SemanticToken& k, u64 off) { return k.end <= off; });
                for (; t != toks->end() && t->start < hi; ++t) {
                    if (t->type >= x.type_style.size()) continue;
                    const u8 style = (t->mods & library) ? x.builtin_style[t->type] : x.type_style[t->type];
                    const u64 s0 = std::max(t->start, lo), s1 = std::min(t->end, hi);
                    if (!style || s0 < pos || s1 <= s0) continue;
                    if (t->type == x.comment_type) {  // a line left out: not over a comment of tree-sitter's
                        const size_t at = hl.empty() || s0 >= hl.end ? 0 : hl.upper(s0);
                        if (at > 0 && hl.style[at - 1] < x.ts_comment.size() && x.ts_comment[hl.style[at - 1]]) continue;
                    }
                    if (s0 > pos) syntax_to(pos, s0);
                    put_mark(s0, style);
                    pos = s1;
                }
                if (pos < hi) syntax_to(pos, hi);
                m.seal();
            }
            g.highlights = &x.merged;
            g.style_bits = x.lut;
        }
    }
}


// Code the servers say is not needed (an unused import or variable,
// tagged Unnecessary: faded, as VS Code does) or is deprecated (tagged so,
// or a semantic token with the "deprecated" modifier: struck through),
// laid over the colours of each view's lines on show.
void App::lsp_tags(FrameDesc& fd) {
    Assist& a = *assist_;
    if (!cfg_.lsp) return;
    for (const std::unique_ptr<Pane>& pp : panes_) {
        Pane& p = *pp;
        if (!p.doc || p.view >= fd.view_count) continue;
        Doc& d = *p.doc;
        GridSpec& g = fd.views[p.view].grid;
        if (fd.views[p.view].buf != &d.ed.buf || g.doc != d.id || !lsp_->is_open(d.id)) continue;
        Assist::Extras& x = a.extras[p.view];
        const Buffer& b = d.ed.buf;
        const u64 lines = b.line_count(), first = g.top_line, last = std::min<u64>(lines, g.bottom());
        if (first >= last) continue;
        const u64 lo = b.line_start(first), hi = last < lines ? b.line_start(last) : b.size();
        // The stretches on show, each with what it is.
        struct Run {
            u64 s, e;
            u8 tags;
        };
        std::vector<Run> runs;
        if (const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id))
            for (const Diagnostic& k : *diags) {
                if (k.start >= hi) break;  // (sorted by start)
                if (!k.tags || k.end <= lo || k.end <= k.start) continue;
                runs.push_back({std::max(k.start, lo), std::min(k.end, hi), k.tags});
            }
        u32 deprecated = 0;
        if (cfg_.lsp_semantic && lsp_->can_tokens(d.id))
            if (const std::vector<std::string>* mods = lsp_->token_modifiers(d.id))
                for (size_t i = 0; i < mods->size() && i < 32; ++i)
                    if ((*mods)[i] == "deprecated") deprecated = 1u << i;
        if (const std::vector<SemanticToken>* toks = deprecated ? lsp_->tokens(d.id) : nullptr) {
            auto t = std::lower_bound(toks->begin(), toks->end(), lo, [](const SemanticToken& k, u64 off) { return k.end <= off; });
            for (; t != toks->end() && t->start < hi; ++t)
                if (t->mods & deprecated) runs.push_back({std::max(t->start, lo), std::min(t->end, hi), Diagnostic::kDeprecated});
        }
        if (runs.empty()) {
            x.tag_said.clear();
            continue;
        }
        std::ranges::sort(runs, {}, &Run::s);
        const Highlights* base = g.highlights;
        const u32* bits = g.style_bits;
        u64 key = (((lsp_->diagnostics_generation() * 1000003 + lsp_->tokens_generation(d.id)) * 1000003 + d.ed.revision()) * 1000003 + lo) * 1000003 + hi;
        key = ((key * 1000003 + reinterpret_cast<u64>(base)) * 1000003 + (base ? base->size() + base->base : 0)) * 1000003 + reinterpret_cast<u64>(bits);
        key = key * 1000003 + (bits ? bits[0] + bits[1] * 7 + bits[2] * 13 : 0) + font_->generation();
        if (key != x.tag_key) {
            x.tag_key = key;
            // The table: the view's own, then a faded or struck one of each
            // style that is under a tag, made as needed.
            if (bits) std::memcpy(x.tag_lut, bits, sizeof x.tag_lut);
            else std::fill(std::begin(x.tag_lut), std::end(x.tag_lut), 0u);
            u32 next = 1;
            if (base)
                for (size_t i = base->lower(lo); i < base->size() && base->at(i) < hi; ++i) next = std::max<u32>(next, base->style[i] + 1u);
            if (base && base->lower(lo) > 0) next = std::max<u32>(next, base->style[base->lower(lo) - 1] + 1u);
            if (bits && base == &x.merged) next = std::max<u32>(next, x.styles + static_cast<u32>(x.made.size()));
            std::map<u32, u8> made;  // (a style and its tags: the new style)
            auto restyle = [&](u8 style, u8 tags) -> u8 {
                const u32 k = style | (static_cast<u32>(tags) << 8);
                if (const auto it = made.find(k); it != made.end()) return it->second;
                if (next >= 256) return style;
                u32 cell = x.tag_lut[style];
                if (tags & Diagnostic::kUnnecessary) cell = (cell & ~(31u << kCellInkShift)) | (kInkMuted << kCellInkShift);
                if (tags & Diagnostic::kDeprecated) {
                    const u32 face = ((cell & Font::kStyleMask) >> Font::kStyleShift) | Font::kStrike;
                    if (font_->ensure_style(face)) cell = (cell & ~Font::kStyleMask) | (face << Font::kStyleShift);
                }
                x.tag_lut[next] = cell;
                return made[k] = static_cast<u8>(next++);
            };
            // The marks: the view's, each stretch under a tag in its other style.
            Highlights& m = x.tagged;
            m.clear();
            m.base = lo;
            m.end = hi;
            auto put_mark = [&](u64 at, u8 style) {
                if (!m.off.empty() && m.style.back() == style) return;
                if (!m.off.empty() && m.off.back() == static_cast<u32>(at - lo)) {
                    m.style.back() = style;
                    return;
                }
                m.off.push_back(static_cast<u32>(at - lo));
                m.style.push_back(style);
            };
            // Every place either changes, in order: the view's marks, and the tags' edges.
            std::vector<u64> cuts{lo};
            if (base)
                for (size_t i = base->lower(lo); i < base->size() && base->at(i) < hi; ++i) cuts.push_back(base->at(i));
            for (const Run& r : runs) cuts.push_back(r.s), cuts.push_back(r.e);
            std::ranges::sort(cuts);
            cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
            for (const u64 at : cuts) {
                if (at >= hi) break;
                u8 style = 0;
                if (base && at >= base->base && at < base->end) {
                    const size_t i = base->upper(at);
                    style = i > 0 ? base->style[i - 1] : 0;
                }
                u8 tags = 0;
                for (const Run& r : runs) {
                    if (r.s > at) break;
                    if (r.e > at) tags |= r.tags;
                }
                put_mark(at, tags ? restyle(style, tags) : style);
            }
            m.seal();
            x.tag_said.clear();
            for (const Run& r : runs) {
                const u64 line = b.line_of(r.s), ls = b.line_start(line);
                x.tag_said += (x.tag_said.empty() ? "" : " ") + std::to_string(line + 1) + ":" + std::to_string(r.s - ls) + "-" + std::to_string(r.e - ls) +
                              ((r.tags & Diagnostic::kUnnecessary) ? " faded" : "") + ((r.tags & Diagnostic::kDeprecated) ? " struck" : "");
            }
        }
        g.highlights = &x.tagged;
        g.style_bits = x.tag_lut;
    }
}

// ---------------------------------------------------------------- call and type hierarchies

// The calls to the function at the cursor (or from it), or the type's
// supertypes (or subtypes): in the find box, a level at a time.
void App::hier_show(u8 kind) {
    Assist& a = *assist_;
    const bool types = kind >= Lsp::kSupertypes;
    if (!lsp_->ready() || !lsp_->can_hierarchy(types)) {
        if (server_text(*pane_->doc))
            notify(lsp_->ready() ? lsp_->server_name() + (types ? " has no type hierarchy" : " has no call hierarchy")
                                : why_no_server(cfg_, *lsp_, lsp_doc_ == pane_->doc, a.failed, *pane_->doc));
        return;
    }
    lsp_close(kPopAll);
    a.hier_rows.clear();
    a.hier_kind = kind;
    a.hier_asking = -1;
    a.hier_waiting = true;
    lsp_->hierarchy_prepare(pane_->doc->ed.cursor(), types);
}

namespace {

std::string hier_row_text(const HierRow& r, bool leaf_known, const std::string* root) {
    std::string row(2 * std::min<u32>(r.depth, 12), ' ');
    row += r.open ? "\xE2\x96\xBE " : leaf_known ? "  " : "\xE2\x96\xB8 ";  // ▾ open, ▸ not yet
    // (clangd's detail is the name with its scope: that, in the name's place.)
    const std::string& d = r.item.detail;
    const bool scoped = d.size() > r.item.name.size() + 2 && d.ends_with("::" + r.item.name);
    row += scoped ? d : r.item.name;
    if (!scoped && !d.empty() && d != r.item.name && d.size() < 60) row += (d.front() == '(' ? "" : " ") + d;
    if (const char* k = symbol_kind_name(static_cast<u8>(r.item.kind)); *k) row += std::string("  \xC2\xB7 ") + k;
    // (Outside the project, an SDK's header: its name alone, math.h:467.)
    std::string where = shown_name(r.item.at.path, root);
    if (where.starts_with('/') || where.starts_with('~')) where = where.substr(where.find_last_of('/') + 1);
    row += "  \xC2\xB7 " + where + ":" + std::to_string(r.item.at.line + 1);
    return row;
}

}  // namespace

// For a results tab (appresults.cpp): the references found last (kind 1),
// or the rows of the hierarchy on show, each where it is, named (kind 2).
bool App::lsp_results(int kind, std::vector<ResultHit>* out, std::string* what) {
    Assist& a = *assist_;
    if (kind == 1) {
        if (a.refs.empty()) return false;
        *what = (a.refs_word == "Type definition" ? std::string("Type definitions") : a.refs_word + "s");
        for (const LspPlace& p : a.refs) {
            ResultHit h;
            h.path = p.path, h.line = p.line, h.col = p.utf16 ? 0 : p.col;
            h.len = !p.utf16 && p.end_col > p.col ? p.end_col - p.col : 0;
            h.text = p.text;
            out->push_back(std::move(h));
        }
        return true;
    }
    if (a.hier_rows.empty()) return false;
    *what = a.hier_title;
    for (const HierRow& r : a.hier_rows) {
        if (!r.item.at.valid()) continue;
        ResultHit h;
        h.path = r.item.at.path, h.line = r.item.at.line;
        h.label = std::string(2 * std::min<u32>(r.depth, 12), ' ') + r.item.name;
        out->push_back(std::move(h));
    }
    return !out->empty();
}

std::vector<std::string> App::hier_texts() {
    Assist& a = *assist_;
    const std::string* root = panel_root();
    std::vector<std::string> out;
    for (size_t i = 0; i < a.hier_rows.size(); ++i) {
        const HierRow& r = a.hier_rows[i];
        const bool leaf = r.open || (i + 1 < a.hier_rows.size() && a.hier_rows[i + 1].depth > r.depth);
        out.push_back(hier_row_text(r, leaf && !r.open, root));
    }
    return out;
}

// The server's answer: the first items (shown, and the first opened a
// level), or the level under the row asked about.
void App::hier_take() {
    Assist& a = *assist_;
    a.hier_waiting = false;
    std::vector<LspHierItem> items = lsp_->hierarchy_list();
    static const char* const kTitles[] = {"Calls to ", "Calls from ", "Supertypes of ", "Subtypes of "};
    if (a.hier_asking < 0) {
        if (items.empty()) {
            notify(a.hier_kind >= Lsp::kSupertypes ? "No type here" : "No function here");
            return;
        }
        for (LspHierItem& it : items) a.hier_rows.push_back({std::move(it), 0, false});
        a.hier_title = kTitles[a.hier_kind] + a.hier_rows[0].item.name;
        find_choose_item(a.hier_title, hier_texts(), [this](int i) { hier_go(i); });
        find_on_side([this](int i, bool right) { return hier_side(i, right); });
        hier_open(0);
        return;
    }
    const size_t at = static_cast<size_t>(a.hier_asking);
    if (at >= a.hier_rows.size() || !find_open_) return;  // (the box has gone since)
    const u32 depth = a.hier_rows[at].depth + 1;
    a.hier_rows[at].open = true;
    if (items.empty() && at > 0) {  // (opened, and nothing under it: said, not an empty level; the first row's is the title's)
        static const char* const kNone[] = {"No calls to it", "It calls nothing", "No supertypes", "No subtypes"};
        notify(std::string(kNone[a.hier_kind]) + ": " + a.hier_rows[at].item.name);
    }
    std::vector<HierRow> under;
    for (LspHierItem& it : items) under.push_back({std::move(it), depth, false});
    a.hier_rows.insert(a.hier_rows.begin() + static_cast<std::ptrdiff_t>(at + 1), under.begin(), under.end());
    find_set_rows(hier_texts(), at);
}

// A row's level asked for.
void App::hier_open(size_t i) {
    Assist& a = *assist_;
    if (i >= a.hier_rows.size() || a.hier_waiting) return;
    static const Lsp::HierKind kKinds[] = {Lsp::kCallsIn, Lsp::kCallsOut, Lsp::kSupertypes, Lsp::kSubtypes};
    a.hier_asking = static_cast<int>(i);
    a.hier_waiting = true;
    lsp_->hierarchy_expand(a.hier_rows[i].item.raw, kKinds[a.hier_kind]);
}

// Right on a row: its level, asked for; Left: an open one closed, else
// the choice to the row it is under.
bool App::hier_side(int index, bool right) {
    Assist& a = *assist_;
    if (index < 0 || static_cast<size_t>(index) >= a.hier_rows.size()) return false;
    const size_t i = static_cast<size_t>(index);
    HierRow& r = a.hier_rows[i];
    if (right) {
        if (!r.open) hier_open(i);
        return true;
    }
    if (r.open) {
        size_t end = i + 1;
        while (end < a.hier_rows.size() && a.hier_rows[end].depth > r.depth) ++end;
        a.hier_rows.erase(a.hier_rows.begin() + static_cast<std::ptrdiff_t>(i + 1), a.hier_rows.begin() + static_cast<std::ptrdiff_t>(end));
        r.open = false;
        find_set_rows(hier_texts(), i);
        return true;
    }
    for (size_t k = i; k-- > 0;)
        if (a.hier_rows[k].depth < r.depth) {
            find_set_rows(hier_texts(), k);
            break;
        }
    return true;
}

// Enter: to the row's place (a call coming in: where it calls).
void App::hier_go(int index) {
    Assist& a = *assist_;
    if (index < 0 || static_cast<size_t>(index) >= a.hier_rows.size()) return;
    const LspLocation at = a.hier_rows[static_cast<size_t>(index)].item.at;
    remember_place();
    if (at.path != pane_->doc->ed.path && full_path(pane_->doc->ed.path) != at.path && !open_path(at.path.c_str())) return;
    if (pane_->doc->loading) {
        pane_->doc->goto_line = at.line;
        pane_->doc->goto_col = at.character;
        pane_->doc->goto_utf16 = lsp_->counts_utf16();
        return;
    }
    pane_->doc->ed.move_to(Lsp::offset_at(pane_->doc->ed.buf, at.line, at.character, lsp_->counts_utf16()), false);
    scroll_to_cursor();
}

// For the tests: the hierarchy's rows as shown, or none.
std::string App::hier_dump() {
    Assist& a = *assist_;
    if (a.hier_waiting) return "waiting";
    std::string out;
    for (const std::string& t : hier_texts()) out += (out.empty() ? "" : " | ") + t;
    return out.empty() ? "no hierarchy" : out;
}

// ---------------------------------------------------------------- reference counts

// Whether a server finds references by searching the whole project each
// time, with no index (pyright and its kin, pylsp): counts after every
// definition would keep it busy, so they are not asked of it unless
// lsp.reference_counts is set on.
static bool references_unindexed(const std::string& server) {
    const std::string name = server.substr(0, server.find('@'));
    return name == "pyright" || name == "basedpyright" || name == "pylsp" || name == "jedi" || name == "jedi-language-server";
}

// After each definition on show in the split in front (a function, a
// method, a class, a struct, as the syntax tree has them), how many
// references the server finds to it, muted. Asked for once typing has
// paused, a few at a time as they come into view; through edits each
// keeps its count (asked again only for a definition that is new or
// renamed), and all are asked again when the file is saved.
void App::lens_marks(FrameDesc& fd) {
    Assist& a = *assist_;
    if (focus_view_ >= fd.view_count || !lsp_->ready() || lsp_doc_ != pane_->doc) return;
    Doc& d = *pane_->doc;
    // (Counts: none while clangd knows the open files only, which would count those alone.)
    const bool counts = cfg_.lsp_ref_counts && lsp_->can_references() && !lsp_->partial() && (cfg_.lsp_ref_counts_set || !references_unindexed(lsp_->server_name()));
    const bool lenses = cfg_.lsp_code_lenses && lsp_->can_lens(d.id);
    if (!counts && !lenses) return;
    const u64 now = now_ns();
    constexpr size_t kInFlight = 3;  // (references asked at once: the server's workers are left for the file being typed in)
    if (a.lens_doc != d.id) {  // (another file: the counts it had are gone)
        a.lens_doc = d.id;
        a.lens_rev = d.ed.revision();
        ++a.lens_tag;
        a.lens_counts.clear();
        a.lens_asked.clear();
        a.lens_pending.clear();
        a.lens_reask = false;
        a.lens_due_ns = now + 400'000'000ull;
        a.lens_key[0] = ~0ull;
    } else if (a.lens_reask) {  // (saved, or the server knows more: each asked again, its count shown meanwhile)
        a.lens_reask = false;
        a.lens_rev = d.ed.revision();
        ++a.lens_tag;
        a.lens_asked.clear();
        a.lens_pending.clear();
        a.lens_due_ns = now + 150'000'000ull;
        a.lens_key[0] = ~0ull;
    } else if (a.lens_rev != d.ed.revision()) {  // (typed in: the new and renamed ones asked once typing has paused)
        a.lens_rev = d.ed.revision();
        a.lens_due_ns = now + 400'000'000ull;
        a.lens_key[0] = ~0ull;
    }
    GridSpec& g = fd.views[focus_view_].grid;
    const std::vector<SyntaxScope>& scopes = d.syntax.structure().scopes;
    auto counted = [](u8 kind) { return kind == 12 || kind == 6 || kind == 5 || kind == 23 || kind == 9 || kind == 11 || kind == 10; };
    // Each counted definition on show, by its name (see Assist::lens_counts).
    std::vector<std::pair<const SyntaxScope*, std::string>> shown;
    {
        std::map<std::string, u32> seen;
        for (const SyntaxScope& sc : scopes) {
            if (!counted(sc.kind) || sc.name_at >= d.ed.buf.size()) continue;
            std::string name = sc.name + '\x1f' + std::to_string(sc.kind);
            name += '\x1f' + std::to_string(seen[name]++);
            const u64 line = d.ed.buf.line_of(sc.name_at);
            if (line >= g.top_line && line < g.bottom()) shown.emplace_back(&sc, std::move(name));
        }
    }
    // (While the server says it is busy, an index being built: asked once it is done.)
    const bool busy = lsp_->progress_of(d.id) != nullptr;
    const bool due = a.lens_due_ns && now >= a.lens_due_ns;
    if (due && counts && !busy) {
        a.lens_due_ns = 0;
        for (const auto& [sc, name] : shown) {
            if (lsp_->counts_asked() >= kInFlight) break;
            if (a.lens_asked.contains(name)) continue;
            a.lens_asked.insert(name);
            const u64 at = last_name_part(d.ed.buf, sc->name_at);  // (a member defined out of its class: its own count, not the class's)
            a.lens_pending[at] = name;
            lsp_->count_references(at, a.lens_tag);
        }
    } else if (due) {
        a.lens_due_ns = 0;
    }
    if (!a.lens_due_ns && counts && !busy)  // (more on show to ask for, or scrolled to more: asked for as the answers come, or in a moment)
        for (const auto& [sc, name] : shown)
            if (!a.lens_asked.contains(name)) {
                if (lsp_->counts_asked() < kInFlight) a.lens_due_ns = now + 150'000'000ull;
                break;
            }
    // The server's lenses: the whole file's, once typing has paused.
    if (lenses && !a.lens_due_ns && !lsp_->lenses_current(d.id)) lsp_->ask_lenses(d.id);
    const std::vector<CodeLens>* server = lenses ? lsp_->lenses(d.id) : nullptr;
    if (a.lens_counts.empty() && (!server || server->empty())) {
        a.lens_hits.clear();
        a.lens_notes.clear();
        a.lens_texts.clear();
        return;
    }
    u64 counted_sum = a.lens_counts.size();  // (what the counts on show are: drawn again when any changes)
    for (const auto& [sc, name] : shown)
        if (const auto it = a.lens_counts.find(name); it != a.lens_counts.end()) counted_sum = counted_sum * 1000003 + it->second + sc->name_at;
    const u64 key[6] = {a.lens_rev, g.top_line, g.bottom(), counted_sum, font_->generation(), server ? lsp_->lenses_generation(d.id) + 1 : 0};
    if (!std::equal(std::begin(key), std::end(key), std::begin(a.lens_key))) {
        std::copy(std::begin(key), std::end(key), std::begin(a.lens_key));
        a.lens_notes.clear();
        a.lens_cells.clear();
        a.lens_texts.clear();
        a.lens_hits.clear();
        // Each line's pieces: its definition's count first, then the server's lenses, in order.
        std::map<u64, std::vector<std::pair<std::string, Assist::LensHit>>> lines;
        for (const auto& [sc, name] : shown) {
            const auto it = a.lens_counts.find(name);
            if (it == a.lens_counts.end()) continue;
            const u64 at = last_name_part(d.ed.buf, sc->name_at), line = d.ed.buf.line_of(sc->name_at);
            if (lines.contains(line)) continue;
            const u32 n = it->second;
            lines[line].push_back({n == 1 ? "1 reference" : std::to_string(n) + " references", {line, 0, 0, false, at}});
        }
        if (server)
            for (size_t i = 0; i < server->size(); ++i) {
                const CodeLens& l = (*server)[i];
                if (l.off > d.ed.buf.size()) continue;
                const u64 line = d.ed.buf.line_of(l.off);
                if (line < g.top_line || line >= g.bottom()) continue;
                if (l.title.empty()) {  // (still to be filled in: asked for, as it comes into view)
                    lsp_->resolve_lens(d.id, i);
                    continue;
                }
                // ("$(play) Run": VS Code's icon names, left out.)
                std::string title = l.title;
                for (size_t at = title.find("$("); at != std::string::npos; at = title.find("$(", at)) {
                    const size_t end = title.find(')', at);
                    if (end == std::string::npos) break;
                    title.erase(at, end + 1 - at);
                    while (at < title.size() && title[at] == ' ') title.erase(at, 1);
                }
                if (!title.empty()) lines[line].push_back({title, {line, 0, 0, true, i}});
            }
        Font& font = *font_;
        for (auto& [line, pieces] : lines) {
            const u64 start = d.ed.buf.line_start(line);
            const u32 col = d.ed.col_between(start, d.ed.line_end(line)) + 3;
            std::string said;
            for (auto& [text, hit] : pieces) {
                if (!said.empty()) said += " \xC2\xB7 ";
                hit.col0 = col + width_of(said);
                said += text;
                hit.col1 = col + width_of(said);
                a.lens_hits.push_back(hit);
            }
            TextBox box;
            box.resize(width_of(said), 1);
            put(box, font, 0, 0, said, ink::kMuted);
            a.lens_cells.push_back(std::move(box.cells));
            a.lens_texts.push_back(std::to_string(line + 1) + ": " + said);
            a.lens_notes.push_back({line, col, nullptr, static_cast<u32>(a.lens_cells.back().size())});
        }
        for (size_t k = 0; k < a.lens_notes.size(); ++k) a.lens_notes[k].cells = a.lens_cells[k].data();
    }
    if (a.lens_notes.empty()) return;
    // Each where nothing else is said (a problem's message, a value while debugging, come first).
    lens_view_notes_.assign(g.notes.begin(), g.notes.end());
    for (const GridNote& n : a.lens_notes)
        if (std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.line == n.line; })) lens_view_notes_.push_back(n);
    g.notes = lens_view_notes_;
}

// A click on a count: those references, listed as Find references lists
// them. On a server's lens: its command run, by the server where it runs
// it, else the editor's own commands blit knows (showing references).
bool App::lens_click(const SDL_MouseButtonEvent& b) {
    Assist& a = *assist_;
    if (b.button != SDL_BUTTON_LEFT || a.lens_hits.empty() || a.lens_doc != pane_->doc->id || a.lens_rev != pane_->doc->ed.revision() || !lsp_->ready()) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    if (py < pane_->text_y || py >= pane_->y1 || px < pane_->text_x || px >= pane_->x1) return false;
    u64 line = 0;
    u32 col = 0;
    point_line_col(b.x, b.y, &line, &col);
    for (size_t i = 0; i < a.lens_hits.size(); ++i) {
        const Assist::LensHit& h = a.lens_hits[i];
        if (h.line != line || col < h.col0 || col >= h.col1) continue;
        lens_run(i);
        return true;
    }
    return false;
}

// The note's i-th piece, as a click on it.
void App::lens_run(size_t i) {
    Assist& a = *assist_;
    if (i >= a.lens_hits.size()) return;
    const Assist::LensHit h = a.lens_hits[i];
    {
        lsp_close(kPopAll);
        if (!h.server) {
            a.refs_pending = true;
            lsp_->references(h.k, false);  // (those counted: not the definition itself)
            return;
        }
        lens_do(pane_->doc->id, h.k);
    }
}

void App::lens_do(u64 doc, size_t k) {
    const std::vector<CodeLens>* list = lsp_->lenses(doc);
    if (!list || k >= list->size()) return;
    const CodeLens& l = (*list)[k];
    if (l.name.empty()) return;  // (says something, does nothing)
    if (lsp_->runs_command(l.name)) {
        LspAction x;
        x.title = l.title;
        x.command = l.command;
        lsp_->execute(x);
    } else if (l.name == "editor.action.showReferences" || l.name == "editor.action.findReferences" || l.name == "editor.action.peekLocations") {
        assist_->refs_pending = true;
        lsp_->references(l.off, false);
    } else if (!client_command(l.command, 0)) {
        notify(l.name + " is a command of another editor's, which blit does not have", 1);
    }
}

namespace {

// A place a command's argument or answer names: a Location ({uri, range}),
// a LocationLink ({targetUri, targetSelectionRange}), or one under
// "location"; its line's text read where the file is here.
bool json_place(json::Value v, LspPlace* out) {
    if (!v.is_object()) return false;
    if (v["location"].is_object()) return json_place(v["location"], out);
    const bool link = v["targetUri"].is_string();
    const std::string uri(link ? v["targetUri"].str() : v["uri"].str());
    if (uri.empty()) return false;
    json::Value r = link ? (v["targetSelectionRange"].is_object() ? v["targetSelectionRange"] : v["targetRange"]) : v["range"];
    out->path = Lsp::uri_path(uri);
    if (out->path.empty()) return false;
    out->line = static_cast<u32>(r["start"]["line"].integer());
    out->col = static_cast<u32>(r["start"]["character"].integer());
    out->end_col = r["end"]["line"].integer() == r["start"]["line"].integer() ? static_cast<u32>(r["end"]["character"].integer()) : out->col;
    std::string text;
    if (!is_remote(out->path) && fs_read(out->path, &text)) {
        size_t at = 0;
        for (u32 l = 0; l < out->line && at != std::string::npos; ++l) at = text.find('\n', at), at = at == std::string::npos ? at : at + 1;
        if (at != std::string::npos) out->text = text.substr(at, text.find('\n', at) - at);
    }
    return true;
}

}  // namespace

// The commands a server's lenses and actions name that the editor itself
// carries out (slang-server's): slang.quickPick, a list to choose from, the
// command it names then run with the value chosen; slang.showLocation, the
// place it names; slang.showInHierarchy, the hierarchical path's
// declaration (the HDL path map). False: none of those.
bool App::client_command(const std::string& command, u32 server) {
    json::Doc doc;
    if (!doc.parse(command)) return false;
    const json::Value v = doc.root();
    const std::string name(v["command"].str());
    const json::Value args = v["arguments"];
    if (name == "blit.addLibrary") {  // (blit's own fix for a firmware header not found: lsp_headers_missing)
        fw_libs().add(std::string(args.at(0).str()));
        return true;
    }
    if (name == "blit.addPackage") {  // (blit's own fix for an import not resolved: lsp_imports_missing)
        py_tools().py_add_dependency(std::string(args.at(0).str()));
        return true;
    }
    if (name == "blit.openRule") {  // (a problem's rule explained: its codeDescription.href)
        open_url(std::string(args.at(0).str()));
        return true;
    }
    if (name == "slang.quickPick") {
        const json::Value pick = args.at(0);
        std::vector<std::string> items, values;
        for (json::Value it : pick["items"]) {
            const std::string desc(it["description"].str());
            items.push_back(std::string(it["label"].str()) + (desc.empty() ? "" : "  " + desc));
            std::string value;
            json::dump(value, it["value"].exists() ? it["value"] : it["label"]);
            values.push_back(std::move(value));
        }
        const std::string then(pick["onSelectCommand"].str());
        if (items.empty()) return notify("Nothing to choose from"), true;
        std::string prompt(pick["placeholder"].str());
        if (prompt.empty()) prompt = "Choose";
        find_choose_item(prompt, std::move(items), [this, values, then, server](int i) {
            if (i < 0 || static_cast<size_t>(i) >= values.size() || then.empty()) return;
            LspAction x;
            x.title = then;
            x.server = server;
            x.command = R"({"command":)";
            json::quote(x.command, then);
            x.command += R"(,"arguments":[)" + values[static_cast<size_t>(i)] + "]}";
            if (!client_command(x.command, server)) lsp_->execute(x);
        });
        return true;
    }
    if (name == "slang.showLocation") {
        LspPlace p;
        bool found = json_place(args.at(0), &p);
        if (!found && args.at(0).is_string()) {  // (a URI, then a position)
            p.path = Lsp::uri_path(args.at(0).str());
            json::Value at = args.at(1)["position"].is_object() ? args.at(1)["position"] : args.at(1);
            p.line = static_cast<u32>(at["line"].integer());
            p.col = static_cast<u32>(at["character"].integer());
            found = !p.path.empty();
        }
        if (!found) return notify("slang.showLocation names no place", 1), true;
        lsp_go_place(p.path, p.line, p.col, lsp_->counts_utf16(server));
        return true;
    }
    if (name == "slang.showInHierarchy") {
        const json::Value a0 = args.at(0);
        const std::string path(a0.is_string() ? a0.str() : a0["hierPath"].is_string() ? a0["hierPath"].str() : a0["path"].str());
        if (path.empty()) return notify("slang.showInHierarchy names no path", 1), true;
        hdl().hdl_go_path(path);
        return true;
    }
    return false;
}

// Run a language server command…: one of the commands the file's servers
// run, with arguments typed as JSON (none: an empty list); its answer comes
// to command_answer().
void App::lsp_run_command() {
    const std::vector<std::pair<std::string, u32>> list = lsp_->commands();
    if (list.empty()) return notify(lsp_->ready() ? lsp_->server_name() + " runs no commands" : "No language server for this file");
    std::vector<std::string> items;
    const u32 own = list.front().second;
    for (const auto& [name, server] : list) items.push_back(name + (server == own ? std::string() : "  " + lsp_->server_shown(server)));
    find_choose_item("Run a language server command", std::move(items), [this, list](int i) {
        if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
        const auto [name, server] = list[static_cast<size_t>(i)];
        find_choose(kFindInput, "Arguments of " + name + " (JSON: a list, or values with commas)", {}, [this, name, server](const std::string& typed) {
            std::string args = typed;
            while (!args.empty() && args.back() == ' ') args.pop_back();
            json::Doc d, several;
            if (args.empty()) args = "[]";
            else if (d.parse(args) && d.root().is_array()) {}  // (a list: the arguments)
            else if (several.parse("[" + args + "]")) args = "[" + args + "]";  // (one value, or several with commas)
            else return notify("Not JSON: " + typed, 1);
            std::string cmd = R"({"command":)";
            json::quote(cmd, name);
            cmd += R"(,"arguments":)" + args + "}";
            assist_->command_asked = name;
            assist_->command_server = server;
            assist_->command_then = {};
            lsp_->run_command(cmd, server);
        });
    });
}

// A command one of the file's servers runs (slang-server's slang.getScope),
// run by blit for its answer, which goes to `then` (on the main thread).
// False if none of them runs it, or one is still being answered.
bool App::lsp_ask_command(const std::string& name, const std::string& args, std::function<void(const std::string& result, bool failed)> then) {
    if (!assist_ || !assist_->command_asked.empty()) return false;
    for (const auto& [n, server] : lsp_->commands()) {
        if (n != name) continue;
        std::string cmd = R"({"command":)";
        json::quote(cmd, name);
        cmd += R"(,"arguments":)" + args + "}";
        assist_->command_asked = name;
        assist_->command_server = server;
        assist_->command_then = std::move(then);
        lsp_->run_command(cmd, server);
        return true;
    }
    return false;
}

// A command's answer: the places it names, to choose from (one: gone to),
// else what it said.
void App::command_answer(const std::string& name, const std::string& result, bool failed, bool utf16) {
    if (failed) return notify(name + ": " + (result.empty() ? std::string("failed") : result), 1);
    json::Doc d;
    std::vector<LspPlace> places;
    if (d.parse(result)) {
        const json::Value v = d.root();
        if (v.is_array()) {
            for (json::Value x : v) {
                LspPlace p;
                if (!json_place(x, &p)) continue;
                if (x["path"].is_string()) p.text = x["path"].str();  // (slang-server's: the hierarchical name of each)
                p.utf16 = utf16;
                places.push_back(std::move(p));
            }
        } else if (LspPlace p; json_place(v, &p)) {
            p.utf16 = utf16;
            places.push_back(std::move(p));
        }
    }
    if (!places.empty()) return lsp_show_places(std::move(places), "Place");
    std::string said = result == "null" || result.empty() ? std::string("done") : result;
    if (said.size() > 300) said = said.substr(0, 299) + "\xE2\x80\xA6";
    notify(name + ": " + said);
}

// A file saved: what refers to what may have changed.
void App::lens_saved() {
    if (assist_) assist_->lens_reask = true;
}

// (Tests: lspwait.) Something asked of the language servers not answered,
// or due to be asked once the cursor has rested or typing has paused (the
// uses of the name at the cursor, the hints and colours on show). The
// reference counts are lensdump's own to wait for.
bool App::lsp_waiting() const { return assist_ && assist_->waiting; }

bool App::lsp_asking() const {
    const Assist& a = *assist_;
    return lsp_pending_ || lsp_->asking() || a.uses_due_ns || a.extras_due_ns || a.waiting;
}

// Counts due to be asked for, or asked for and not yet answered.
bool App::lens_waiting() const {
    const Assist& a = *assist_;
    return a.lens_due_ns || !a.lens_pending.empty() || lsp_->asking();
}

// For the tests: the counts drawn in the split in front, or none.
std::string App::lens_dump() {
    Assist& a = *assist_;
    std::string out;
    for (const std::string& t : a.lens_texts) out += (out.empty() ? "" : " | ") + t;
    return out.empty() ? "no counts" : out;
}

// A C or C++ source clangd has: whether a compile_commands.json it would
// find has its command, looked at on a thread; said once if not (a file
// missing from one, once for that file; none there, once for the project),
// since clangd then guesses its flags and its errors may not be the
// build's. A header is left alone: clangd takes one's from a source.
int compile_command_known(const std::string& file, const std::string& root, std::string* db);

struct App::CdbUi {
    std::mutex mu;
    std::vector<std::string> said;  // (under mu) what to say
    std::set<std::string> asked, projects;
    std::vector<std::jthread> threads;
};

void App::cdb_check(const std::string& path) {
    static constexpr std::string_view kHeaderEnds[] = {".h", ".hh", ".hpp", ".hxx", ".h++", ".inl", ".ipp", ".cuh", ".tcc"};
    for (const std::string_view h : kHeaderEnds)
        if (path.ends_with(h)) return;
    if (!cdb_) cdb_ = std::make_shared<CdbUi>();
    if (!cdb_->asked.insert(path).second) return;
    // (A file opened alone: its project is the folder above it that has a
    // database, as clangd looks for one, else its repository's.)
    std::string root = panel_root() ? *panel_root() : std::string();
    if (root.empty()) {
        std::string repo;
        int up = 0;
        for (std::string dir = parent_of(path); !dir.empty() && up < 8; dir = parent_of(dir), ++up) {
            if (fs_kind(dir + "/compile_commands.json") == 1 || fs_kind(dir + "/build/compile_commands.json") == 1) {
                root = dir;
                break;
            }
            if (repo.empty() && fs_kind(dir + "/.git") != 0) repo = dir;
            if (parent_of(dir) == dir) break;
        }
        if (root.empty()) root = repo.empty() ? parent_of(path) : repo;
    }
    std::shared_ptr<CdbUi> keep = cdb_;
    cdb_->threads.emplace_back([keep, path, root](std::stop_token) {
        std::string db;
        const int known = compile_command_known(path, root, &db);
        if (known == 1) return;
        // (clangd has its flags another way: a compile_flags.txt, or a
        // .clangd that names where its database is, as blit's own templates
        // write, beside the file or in a folder above it in the project.)
        for (std::string dir = parent_of(path); !dir.empty(); dir = parent_of(dir)) {
            if (fs_kind(dir + "/compile_flags.txt") == 1) return;
            std::string conf, why;
            if (fs_kind(dir + "/.clangd") == 1 && fs_read_whole(dir + "/.clangd", &conf, &why, 1u << 20, {}) && conf.find("CompilationDatabase") != std::string::npos) return;
            if (dir == root || parent_of(dir) == dir) break;  // (up to the project's folder; a file outside it, up to /)
        }
        const std::string name = path.substr(path.rfind('/') + 1);
        std::string said = known == 0 ? "No compile command for " + name + " in " + db + ": clangd guesses its flags"
                                      : "No compile_commands.json for " + name + " (nor in a build folder): clangd guesses its flags";
        // (A Makefile's project: the Build tab's task that writes one.)
        if (known < 0)
            for (const char* mk : {"/Makefile", "/makefile", "/GNUmakefile"})
                if (fs_kind(root + mk) == 1) {
                    said += " (the Build tab's compile_commands.json task writes one)";
                    break;
                }
        {
            std::lock_guard l(keep->mu);
            if (known < 0 && !keep->projects.insert(root).second) return;  // (once for a project)
            keep->said.push_back(std::move(said));
        }
        post_wake(Wake::kCdb);
    });
}

// A compilation database that has appeared (a build wrote one): the
// messages that said a file had none are taken away (they are not true
// now), and each file is asked about again as it is opened.
void App::cdb_forget() {
    unnotify_starting("No compile_commands.json for ");
    unnotify_starting("No compile command for ");
    if (!cdb_) return;
    std::lock_guard l(cdb_->mu);
    cdb_->asked.clear();
    cdb_->projects.clear();
    std::erase_if(cdb_->said, [](const std::string& s) { return s.starts_with("No compile_commands.json for "); });
}

void App::cdb_done() {
    if (!cdb_) return;
    std::vector<std::string> said;
    {
        std::lock_guard l(cdb_->mu);
        said.swap(cdb_->said);
    }
    for (const std::string& s : said) notify(s, 1);
}

// ---------------------------------------------------------------- files watched

struct App::FilesUi {
    std::mutex mu;
    std::condition_variable_any cv;
    std::vector<std::string> seed, dirs, trees;  // what the thread is to look at
    std::vector<FileChange> out;                 // what it found
    std::vector<std::string> seeded;             // (the main thread's: the roots asked for)
    FileSnapshots snaps;                         // (the thread's own)
    std::jthread worker;
};

void App::lsp_files_watch() {
    if (!lsp_->watches_files()) return;
    if (!files_) {
        files_ = std::make_shared<FilesUi>();
        FilesUi* f = files_.get();
        f->worker = std::jthread([f](std::stop_token stop) {
            static const std::vector<std::string> kSkip = {"node_modules", ".cache", "__pycache__", ".mypy_cache", ".pytest_cache", ".ruff_cache"};
            while (!stop.stop_requested()) {
                std::vector<std::string> seed, dirs, trees;
                {
                    std::unique_lock l(f->mu);
                    f->cv.wait(l, stop, [&] { return !f->seed.empty() || !f->dirs.empty() || !f->trees.empty(); });
                    if (stop.stop_requested()) return;
                    seed.swap(f->seed);
                    dirs.swap(f->dirs);
                    trees.swap(f->trees);
                }
                for (const std::string& r : seed) f->snaps.seed(r, kSkip, 200'000, stop);
                for (const std::string& t : trees)
                    for (std::string& d : f->snaps.under(t))
                        if (std::ranges::find(dirs, d) == dirs.end()) dirs.push_back(std::move(d));
                std::vector<FileChange> found = f->snaps.look(dirs);
                if (found.empty()) continue;
                {
                    std::lock_guard l(f->mu);
                    for (FileChange& c : found) f->out.push_back(std::move(c));
                }
                post_wake(Wake::kLspFiles);
            }
        });
    }
    std::vector<std::string> roots = lsp_->watched_roots();
    std::erase_if(roots, [&](const std::string& r) { return std::ranges::find(files_->seeded, r) != files_->seeded.end(); });
    if (roots.empty()) return;
    for (const std::string& r : roots) files_->seeded.push_back(r);
    {
        std::lock_guard l(files_->mu);
        for (const std::string& r : roots) files_->seed.push_back(r);
    }
    files_->cv.notify_one();
}

void App::lsp_files_heard(const std::vector<std::string>& dirs, const std::vector<std::string>& trees) {
    if (!files_ || (dirs.empty() && trees.empty())) return;
    {
        std::lock_guard l(files_->mu);
        for (const std::string& d : dirs)
            if (std::ranges::find(files_->dirs, d) == files_->dirs.end()) files_->dirs.push_back(d);
        for (const std::string& d : trees) files_->trees.push_back(d);
    }
    files_->cv.notify_one();
}

void App::lsp_files_done() {
    if (!files_) return;
    std::vector<FileChange> found;
    {
        std::lock_guard l(files_->mu);
        found.swap(files_->out);
    }
    if (!found.empty()) lsp_->files_changed(found);
}

// "Restart the language server": every server stopped, the ones that
// would not start forgiven, and the open files' servers started again.
void App::lsp_restart() {
    Assist& a = *assist_;
    stop_lsp();
    a.failed.clear();
    a.tried.clear();
    a.said_missing.clear();
    lsp_->shutdown();
    start_lsp();
    notify(cfg_.lsp ? "Language servers started again" : "Language servers are off (lsp.enabled in Settings)");
}

// "Restart this file's language server": that one alone stopped (if it
// runs) and started again, forgiven if it had stopped too often; the
// other servers, the other projects' too, go on as they are.
void App::lsp_restart_one() {
    if (!cfg_.lsp) return notify("Language servers are off (lsp.enabled in Settings)");
    Doc* d = pane_->doc;
    stop_lsp(true);
    const std::string name = lsp_->restart(d->id);
    assist_->tried.clear();
    start_lsp();
    notify(name.empty() ? "No language server for this file" : name + " started again", name.empty() ? 1 : 0);
}

void App::lsp_restart_server(const std::string& shown, const std::string& root) {
    stop_lsp(true);
    const bool any = lsp_->restart_server(shown, root);
    assist_->tried.clear();
    start_lsp();
    if (any) notify(shown + " started again");
}

// A click on the status bar's "clangd (stopped)": start it again, its log,
// or every server's state.
void App::lsp_down_choose() {
    const Lsp::Down* d = lsp_->down_of(pane_->doc->id);
    if (!d) return diag().servers_show();
    const std::string name = d->name, shown = d->shown;
    find_choose_item(d->why.empty() ? shown : d->why, {"Restart " + shown, "Show " + shown + "'s log", "Show the language servers"}, [this, name](int i) {
        if (i == 0) lsp_restart_one();
        else if (i == 1) lsp_log_of(name);
        else if (i == 2) diag().servers_show();
    });
}

std::vector<std::string> App::lsp_failed() const {
    std::vector<std::string> out = assist_ ? assist_->failed : std::vector<std::string>();
    for (const Lsp::Down& d : lsp_->downs())
        if (d.remote.empty() && (!d.crashed || d.held)) out.push_back(d.shown);
    return out;
}

// "Show the language server's log": the log of the server the file in
// front has (else the last one started, or the one it went without),
// opened as a file.
void App::lsp_log() {
    std::string name = lsp_->attached() ? lsp_->server_name() : std::string();
    if (const Lsp::Down* d = name.empty() ? lsp_->down_of(pane_->doc->id) : nullptr) name = d->name;
    if (const size_t at = name.find('@'); at != std::string::npos) name.resize(at);  // (another machine's: name@host)
    if (name.empty()) return notify("No language server for this file", 1);
    lsp_log_of(name);
}

void App::lsp_log_of(const std::string& name) {
    const std::string path = Lsp::log_path(name);
    if (fs_kind(path) != 1) return notify("No log of " + name + " yet", 1);
    open_path(path.c_str(), true);
}

// Vim's Ctrl-X Ctrl-F in Insert mode: the path before the cursor
// completed from its folder (one written from / or ~/ from there, else
// from the file's own folder), a folder's name with its slash.
void App::complete_path() {
    Assist& a = *assist_;
    Editor& ed = pane_->doc->ed;
    const u64 cur = ed.cursor();
    u64 start = cur;
    char b;
    auto path_byte = [](char c) { return word_byte(static_cast<u8>(c)) || c == '/' || c == '.' || c == '-' || c == '~' || c == '+' || c == '@'; };
    while (start > 0 && cur - start < 1000 && ed.buf.read(start - 1, &b, 1) == 1 && path_byte(b)) --start;
    const std::string typed = ed.buf.text(start, cur - start);
    const size_t slash = typed.rfind('/');
    std::string dir = slash == std::string::npos ? std::string() : typed.substr(0, slash + 1);
    const std::string here = pane_->doc->ed.path.empty() ? std::string() : full_path(pane_->doc->ed.path);
    if (dir.starts_with("~/")) {
        const char* home = SDL_getenv("HOME");
        dir = std::string(home ? home : "") + dir.substr(1);
    } else if (!dir.starts_with('/')) {
        const std::string* root = panel_root();
        const std::string base = !here.empty() ? here.substr(0, here.rfind('/')) : root ? *root : default_workdir();
        dir = base + "/" + dir;
    }
    if (is_remote(dir)) return notify("Ctrl-X Ctrl-F completes paths on this machine", 1);
    const std::string name = slash == std::string::npos ? typed : typed.substr(slash + 1);
    a.kernel_items.clear();
    a.kernel_anchor = ~0ull;
    a.script_by.clear();
    a.script_items.clear();
    a.script_anchor = ~0ull;
    a.own_items.clear();
    ++a.own_serial;
    std::vector<FsEntry> entries = fs_list(dir);
    std::ranges::sort(entries, [](const FsEntry& x, const FsEntry& y) { return x.dir != y.dir ? x.dir : x.name < y.name; });
    const u64 anchor = start + (slash == std::string::npos ? 0 : slash + 1);
    for (const FsEntry& e : entries) {
        if (e.name == "." || e.name == ".." || (e.name.starts_with('.') && !name.starts_with('.')) || !e.name.starts_with(name)) continue;
        CompletionItem it;
        it.label = e.name + (e.dir ? "/" : "");
        it.insert = it.label;
        it.filter = e.name;
        it.kind = e.dir ? 19 : 17;  // (the protocol's Folder, File)
        it.detail = e.dir ? "folder" : "file";
        it.replace_from = anchor;
        a.own_items.push_back(std::move(it));
    }
    // (Shown as they are, by the start of their names: a file's name has
    // dots and dashes the word filter would stop at.)
    a.comp_anchor = a.comp_from = anchor;
    a.comp_prefix = name;
    a.comp_trigger = 0;
    a.comp_pending = false;
    a.own = true;
    a.shown.clear();
    for (u32 i = 0; i < a.own_items.size(); ++i) a.shown.push_back({i, 0});
    if (a.shown.empty() || (a.shown.size() == 1 && a.own_items[0].insert == name)) {
        lsp_close(kPopCompletion);
        return notify("No file in " + dir + (name.empty() ? std::string() : " starts with " + name), 1);
    }
    a.comp_serial = comp_items_serial();
    a.sel = a.top = 0;
    a.moved = false;
    a.asked = true;  // (Return takes the first)
    a.comp_open = true;
    dirty_ = true;
}

// Ctrl-X in Vim's Insert mode, then what to complete: Ctrl-F a path,
// Ctrl-N or Ctrl-P the words (as the list has them). Any other key goes
// on as typed.
bool App::ctrl_x_key(const SDL_KeyboardEvent& k) {
    if (!cfg_.modal || vim_->mode() != Vim::kInsert) return ctrl_x_ = false;
    if (k.key == SDLK_LCTRL || k.key == SDLK_RCTRL || k.key == SDLK_LSHIFT || k.key == SDLK_RSHIFT || k.key == SDLK_LALT || k.key == SDLK_RALT || k.key == SDLK_LGUI ||
        k.key == SDLK_RGUI)
        return false;
    const bool ctrl = (k.mod & SDL_KMOD_CTRL) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT));
    if (std::exchange(ctrl_x_, false)) {
        if (ctrl && k.key == SDLK_F) return complete_path(), true;
        if (ctrl && (k.key == SDLK_N || k.key == SDLK_P)) return request_completion(0), true;
        return false;
    }
    if (ctrl && k.key == SDLK_X && !pane_->doc->read_only) {
        ctrl_x_ = true;
        notify("-- ^X mode (^F a path, ^N the words)");
        return true;
    }
    return false;
}

}  // namespace blit
