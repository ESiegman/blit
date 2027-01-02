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
#include <map>
#include <set>
#include <span>
#include <unordered_set>

#include <sys/stat.h>

#include <SDL3/SDL.h>

#include "actionrank.hpp"
#include "applsp.hpp"
#include "bitslice.hpp"
#include "fnv.hpp"
#include "keymods.hpp"
#include "paths.hpp"
#include "postfix.hpp"
#include "config.hpp"
#include "filewatch.hpp"
#include "fuzzy.hpp"
#include "jobqueue.hpp"
#include "doc.hpp"
#include "encoding.hpp"
#include "appemb.hpp"
#include "appremote.hpp"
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
#include "uri.hpp"
#include "watch.hpp"
#include "debugger.hpp"
#include "debugtext.hpp"
#include "fwlibs.hpp"
#include "cmakeproj.hpp"
#include "git.hpp"
#include "trust.hpp"
#include "editorder.hpp"
#include "lsp.hpp"
#include "projenv.hpp"
#include "pyarrays.hpp"
#include "engine.hpp"
#include "findbox.hpp"
#include "install.hpp"
#include "jsproject.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "json.hpp"
#include "notecells.hpp"
#include "notefolders.hpp"
#include "notemd.hpp"
#include "look.hpp"
#include "refactorplan.hpp"
#include "missing.hpp"
#include "paintnote.hpp"
#include "remote.hpp"
#include "signatures.hpp"
#include "treehost.hpp"
#include "textbox.hpp"
#include "usekind.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

// (app.hpp's: statusbar's and luaapi.cpp's.)
std::string language_name(const std::string& id, std::span<const GrammarSource> own);
std::string lua_meta_text();

constexpr u64 kNoteAfterTyping = 1'500'000'000;  // (the cursor line's note back once typing has paused this long)

namespace {

// The module a Python import the server could not resolve names
// (pyright's and basedpyright's reportMissingImports and
// reportMissingModuleSource, pylint's import-error through pylsp, mypy's
// and ty's import-not-found), its top package ("yaml" of "yaml.loader"); "" for any
// other problem. Its package is offered as a fix: "Add the import's package
// to the project" (apppytools.cpp).
std::string missing_import(const Diagnostic& x) {
    static constexpr std::string_view kCodes[] = {"reportMissingImports", "reportMissingModuleSource", "import-error", "E0401", "import-not-found", "import-untyped", "unresolved-import"};
    static constexpr std::string_view kSaid[] = {"could not be resolved", "Unable to import", "No module named", "Cannot find implementation or library stub", "Cannot resolve imported module"};
    const bool code = std::ranges::find(kCodes, std::string_view(x.code)) != std::end(kCodes);
    if (!code && std::ranges::none_of(kSaid, [&](std::string_view s) { return x.message.find(s) != std::string::npos; })) return {};
    const size_t q = x.message.find_first_of("\"'`");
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
// And the rows it has, at most.
constexpr u32 kHoverRows = 18;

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
    bool picture = false;  // blanks a formula is drawn over (Assist::hover_math)
    int form = -2;         // a decoded value's: what a click changes (LspAccess::value_edit; -2: nothing)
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
            // (What of the marked stretch is in this piece, after its indentation.)
            const size_t at = static_cast<size_t>(rest.data() - l.text.data()), pre = first ? 0 : indent;
            const size_t m0 = std::clamp<size_t>(l.mark0, at, at + fit), m1 = std::clamp<size_t>(l.mark1, at, at + fit);
            piece.mark0 = m1 > m0 ? static_cast<u32>(pre + m0 - at) : 0;
            piece.mark1 = m1 > m0 ? static_cast<u32>(pre + m1 - at) : 0;
            piece.text = (first ? std::string() : std::string(indent, ' ')) + std::string(rest.substr(0, fit));
            piece.runs = runs_of(l, pre, at, fit);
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
bool server_text(const Doc& d) { return !d.read_only && !d.app && d.has_own_text(); }

// The program a server is run as, as a warning names it ("basedpyright-langserver", not the entry's "pyright").
std::string program_of(const LspServer& s) {
    const std::string& c = s.command[0];
    return c.substr(c.rfind('/') == std::string::npos ? 0 : c.rfind('/') + 1);
}

// Why a key that asks the language server for something (completion,
// hover, definition) got nothing, in words for the bottom line: the server
// that would serve the file and what keeps it, where that is known.
// (`cell`: the language of the note's cell the cursor is in, "" for a file.)
std::string why_no_server(const Config& cfg, const Lsp& lsp, bool following, const std::vector<std::string>& failed, const Doc& d, const std::vector<LspServer>& servers, const std::string& cell) {
    if (following && lsp.attached() && !lsp.ready()) return lsp.server_name() + " is still starting";
    const std::string why = cell.empty() ? "No language server for this file: " : "No language server for this cell: ";
    if (!cfg.lsp) return why + "language servers are off (lsp.enabled in Settings)";
    if (const Lsp::Down* down = lsp.down_of(d.id)) {
        if (!down->crashed) return why + down->shown + " would not start (Restart this file's language server tries it again)";
        if (!down->held) return down->shown + " stopped and is starting again";
        if (down->by_hand) return why + down->why + " (Restart this file's language server starts it)";
        return why + down->shown + " stopped too often (Restart this file's language server)";
    }
    if (d.ed.path.empty()) return why + "it has no name yet";
    if (static_cast<double>(d.ed.buf.size()) > static_cast<double>(cfg.lsp_max_mb) * 1048576.0) return why + "it is larger than lsp.max_file_mb (Settings)";
    if (tree_address(d.ed.path)) return why + tree_label(d.ed.path) + " is only to read";
    if (is_remote(d.ed.path)) return why + "none started on its machine";
    char head[128];
    const u64 n = d.ed.buf.read(0, head, sizeof head);
    const std::string_view first(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
    if (!cell.empty() && !lsp.has_cells(d.id)) return why + "only a note's cells have one (notes.folder in Settings)";
    const std::string lang = lsp_language(cell.empty() ? Syntax::language_for(d.ed.path, first, cfg.grammars) : cell == "text" ? std::string() : cell);
    if (lang.empty()) return why + "its language is not one blit knows";
    const LspServer *missing = nullptr, *broke = nullptr;
    for (const LspServer& s : servers) {
        if (!s.enabled || s.command.empty() || std::find(s.languages.begin(), s.languages.end(), lang) == s.languages.end()) continue;
        if (Lsp::server_program(s).empty()) {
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
namespace {

// A workspace edit's files made, renamed and deleted, as said after its
// edits (", 1 file renamed"); nothing when it has none.
std::string ops_said(const std::vector<LspFileOp>& ops) {
    size_t made = 0, moved = 0, gone = 0;
    for (const LspFileOp& op : ops) (op.kind == LspFileOp::kCreate ? made : op.kind == LspFileOp::kRename ? moved : gone) += 1;
    std::string out;
    auto add = [&](size_t n, const char* done) {
        if (n) out += ", " + std::to_string(n) + (n == 1 ? " file " : " files ") + done;
    };
    add(made, "made");
    add(moved, "renamed");
    add(gone, "deleted");
    return out;
}

// Edits as byte ranges, applied last first so that the earlier ones' places
// hold (edits_in_order says which come first at one place).
struct Change {
    u64 start, end;
    std::string_view text;
};
void sort_changes(std::vector<Change>& c) {
    edits_in_order(&c);
    std::ranges::reverse(c);
}
// The text a formatter's edits make of `was`.
std::string formatted_text(const std::string& was, const std::vector<Lsp::ByteEdit>& edits) {
    std::vector<PlanEdit> c;
    for (const Lsp::ByteEdit& e : edits)
        if (e.end <= was.size()) c.push_back({e.start, e.end, e.text, c.size()});
    edits_in_order(&c);
    return plan_made(was, c);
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
    u8 way = 0;  // (in a type hierarchy both ways: Lsp::kSupertypes a parent, Lsp::kSubtypes a child; 0 the type itself)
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

struct LspFeature::Assist {
    // Each folder added beside the first: its language servers as its
    // settings made them at the last reconcile (lsp_reconcile).
    std::map<std::string, std::vector<LspServer>> folder_servers;
    std::set<std::string> env_late;  // folders whose project's environment had not come as their servers were started (project_vars)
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
    bool note_names = false;  // (it is of notes' names, for a [[link]]: note_completion)
    bool asked = false;  // (the list asked for, Ctrl+Space: Return takes its first)
    std::vector<CompletionItem> own_items;
    u64 own_serial = 1ull << 62;
    // What own_items' words are of: the file, where the word being typed
    // starts, how long the text is without that word, the other files'
    // texts; and own_items as they were made (own_serial).
    struct OwnFrom {
        u64 doc = 0, start = ~0ull, rest = 0, others = 0, serial = ~0ull;
        bool operator==(const OwnFrom&) const = default;
    } own_from;
    bool own_typed = false;  // asked by a letter typed
    // A notebook's kernel's completions (appnotebook.cpp), for the word at
    // kernel_anchor: put after the server's (or the words'), those it has
    // not; `merged` is the two, made again when either changes.
    std::vector<CompletionItem> kernel_items;
    u64 kernel_anchor = ~0ull, kernel_serial = 0;
    // The plugins' (blit.complete), each source's for the word at script_anchor, and all of them.
    std::vector<std::pair<std::string, std::vector<CompletionItem>>> script_by;
    std::vector<CompletionItem> script_items;
    u64 script_anchor = ~0ull, script_serial = 0;
    // The postfix templates (postfix.hpp) for the expression before the word
    // at postfix_anchor; the last postfix_members have a member's name.
    std::vector<CompletionItem> postfix_items;
    size_t postfix_members = 0;
    u64 postfix_anchor = ~0ull, postfix_serial = 0;
    std::vector<CompletionItem> merged;
    u64 merged_base = ~0ull, merged_kernel = ~0ull, merged_serial = 1ull << 61;
    u32 sel = 0, top = 0;
    TextBox comp_box, doc_box;
    SDL_Rect comp_rect{};
    u32 comp_rows = 0;

    // The hover popup: problems at a spot, then what the server says about it.
    bool hover_open = false, hover_pending = false, hover_at_cursor = false;
    bool hover_bits = false;  // an HDL slice's bits are still to come (bits_said)
    bool hover_array = false;  // and an array of a running Python (array_hover)
    bool hover_drawn = false;  // (it is there: the debugger's value of it, all its numbers in a line, is not)
    size_t hover_value = 0;    // (that value's rows, the box's first)
    u64 hover_off = 0, hover_w0 = 0, hover_w1 = 0;
    u64 hover_serial = 0;  // another for each hover, and once it is shut: an answer for an earlier one is let go
    std::vector<Line> hover_lines;
    std::vector<int> hover_forms;  // each row's as drawn (Line::form)
    int hover_pad = 0;             // from the box's top to its first row
    MathHover hover_math;  // the formula over its rows (picture "": none)
    TextBox hover_box;
    SDL_Rect hover_rect{};
    float mouse_x = -1, mouse_y = -1;
    i64 mouse_line = -1, mouse_col = -1;
    u64 hover_due_ns = 0;

    // Signature help.
    bool sig_open = false;
    SignatureInfo own_sig;  // (one blit read itself, shown before a server's)
    TextBox sig_box;
    std::vector<std::string> sig_rows;  // (tests: its rows as drawn, what is marked in [])

    // Squiggles and the message at the end of the cursor's line, as last
    // worked out, and what they were worked out for.
    std::vector<GridDeco> decos;
    std::vector<GridNote> notes;
    std::vector<u32> note_cells;
    u64 deco_gen = ~0ull, deco_top = ~0ull, deco_rev = ~0ull, deco_line = ~0ull, deco_doc = ~0ull;
    u32 deco_rows = 0, deco_font = ~0u, deco_edge = ~0u;
    bool deco_typing = false;  // (the cursor line's note left out while typing)
    u64 typed_ns = 0;          // when text was last typed (the note comes back once it has paused)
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
    bool places_pending = false, switch_pending = false, outline_pending = false, outline_typed = false, outline_dock = false, symbols_live = false;
    std::vector<LspSymbol> symbol_rows;
    bool symbols_shown_ok = false;  // (Search everywhere's rows, symbols_shown, are of those in symbol_rows)
    std::vector<std::pair<std::string, std::string>> symbols_shown;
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
    std::vector<u64> lens_lines;  // the lines whose note is drawn (another note comes before it), in order: a click is for those alone
    u64 lens_key[6] = {};
    // The definitions counted, each by its name (as lens_counts has it) and
    // where that is: made again as the text or its tree changes, not each frame.
    struct LensName {
        u64 at = 0, line = 0;
        std::string name;
    };
    std::vector<LensName> lens_names;
    u64 lens_names_doc = 0, lens_names_rev = ~0ull, lens_names_gen = ~0ull;
    std::string hier_title;
    u8 hier_kind = 0;
    // A document link asked for (gx 1, Cmd+click 2), where, and what is
    // written there, for when the server has none there.
    u8 link_pending = 0;
    u64 link_off = 0;
    std::string link_word;
    int hier_asking = -1;
    bool hier_waiting = false;
    bool hier_children = false;  // (both ways: the type's parents are in, its children asked for)
    // The next or the previous read or write of the name at the cursor
    // (use_go), asked for where the server's answer is not in: which way
    // (0: none), and of what text and place.
    int go_by = 0;
    bool go_write = false;
    u64 go_doc = 0, go_rev = ~0ull, go_cur = 0;
    // The uses of the symbol at the cursor: asked once the cursor has rested,
    // drawn while it stays on one of them and the text is as it was.
    u64 uses_due_ns = 0;
    u64 uses_seen_doc = 0, uses_seen_rev = ~0ull, uses_seen_cur = ~0ull;  // (the cursor as the last frame had it)
    u64 uses_doc = 0, uses_rev = ~0ull;                                   // (what the uses shown are of)
    u64 uses_ask_doc = 0, uses_ask_rev = ~0ull;                           // (what the last asked were of)
    std::vector<std::pair<u64, u64>> uses;                                // (in order)
    std::vector<NameUse> uses_of;  // (the same, with what each does: use_go's; of found_doc's text as of found_rev)
    u64 found_doc = 0, found_rev = ~0ull;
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
    // The lines asked for (the first and the last), of a server that formats
    // whole files alone: of its edits, theirs are made.
    std::optional<std::pair<u64, u64>> format_lines;
    // Code actions asked for, and one being resolved before it is applied.
    bool actions_pending = false, resolving = false;
    // (Asked for actions of one kind, "source.organizeImports" say, to be
    // made at once, the first the server offers: by the command, or before
    // a save, quietly.)
    std::string source_kind;
    bool source_quiet = false, resolving_quiet = false;
    u8 actions_only = 0;          // (lsp_actions_only: 1 the refactorings, 2 an #include added)
    bool rename_preview = false;  // (lsp_rename_preview: each edit shown first)
    bool actions_preview = false;  // (lsp_actions_preview, or Option+Enter in the list: the one chosen shown first, though it changes one file)
    std::string action_title;     // (the last one chosen: what its command's edit is called, when the server does not say)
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
    // Files about to be moved: what the servers were asked of it, not all
    // answered (`then` moves them), and the answers kept until they are.
    struct Moving {
        u64 tag = 0;
        Lsp::Moves moves;
        std::function<void()> then;
        size_t left = 0;     // answers to come
        u64 due_ns = 0;      // waited for no longer
        u64 say_ns = 0;      // when what is waited for is said (0: it was)
        std::vector<LspWorkspaceEdit> got;
    };
    std::vector<Moving> moving, moving_done;
    u64 moving_last = 0;
    u64 extras_due_ns = 0;  // when a text will have stood still long enough to ask about it

    // Go to definition: where to land once another file has opened, and
    // the places to go back to.
    struct Place {
        std::string path;
        u64 off = 0;
    };
    std::vector<Place> back;
};

LspFeature::LspFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug,
                       BoardAccess& board, HdlAccess& hdl_tools, LspAccess& code, RefactorAccess& refactors, PythonAccess& python, NotebookAccess& notebooks,
                       ScriptAccess& scripts, DocsAccess& pages, TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, InputAccess& input,
                       SessionAccess& session)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), debug_(debug), board_(board), hdl_tools_(hdl_tools),
      code_(code), refactors_(refactors), python_(python), notebooks_(notebooks), scripts_(scripts), pages_(pages), terms_(terms), frame_(frame), layout_(layout),
      input_(input), session_(session), lsp_(&code.lsp_client()), assist_(std::make_unique<Assist>()) {}
LspFeature::~LspFeature() = default;

// ---------------------------------------------------------------- lifecycle

// Servers that failed on another machine may be tried again (its
// connection is back).
void LspFeature::lsp_forget_failed(const std::string& suffix) {
    if (!assist_) return;
    std::erase_if(assist_->failed, [&](const std::string& n) { return n.ends_with(suffix); });
    assist_->tried.clear();
    lsp_->forgive_cells();
}

// Every tab whose text a server could have gets its document opened on one
// (started if need be), and one that no longer could is closed. Returns at
// once; the servers report in through sync_lsp().
void LspFeature::lsp_reconcile() {
    Assist& a = *assist_;
    if (!workspace_.config().lsp) return lsp_->shutdown();
    const std::vector<LspServer> all = lsp_server_list(workspace_.config().lsp_servers);
    // (With folders added beside the first, each session folder has a list
    // of its own: the first's from the settings, made for its project; an
    // added one's from init.lua and its own .blit/init.lua's lsp settings.
    // A file outside them all, and every file without them, has today's.)
    const std::vector<std::string> extras = workspace_.extra_folders();
    const std::string* open = workspace_.open_folder();
    const std::string first = open && !extras.empty() ? *open : std::string();
    if (!extras.empty()) {
        // (An added folder's settings changed (its init.lua edited, or
        // init.lua's): its servers start again with them, as the settings'
        // do when they change (every server, as there).)
        std::map<std::string, std::vector<LspServer>> now;
        bool changed = false;
        for (const std::string& f : extras) {
            if (f == first || is_remote(f)) continue;
            std::vector<LspServer> own = code_.folder_lsp_servers(f);
            if (const auto was = a.folder_servers.find(f); was != a.folder_servers.end() && was->second != own) changed = true;
            now[f] = std::move(own);
        }
        a.folder_servers = std::move(now);
        if (changed) {
            stop_lsp();
            lsp_forgive();
        }
    } else {
        a.folder_servers.clear();
    }
    // Each folder's list, with what the folder's project gives its servers
    // (another machine's are filtered by its own failures, below).
    std::map<std::string, std::vector<LspServer>> lists;
    auto list_of = [&](const std::string& folder) -> const std::vector<LspServer>& {
        if (const auto it = lists.find(folder); it != lists.end()) return it->second;
        const auto own = a.folder_servers.find(folder);
        const std::vector<LspServer>& from = own != a.folder_servers.end() ? own->second : all;
        std::vector<LspServer>& out = lists[folder];
        for (const LspServer& s : from)
            if (std::find(a.failed.begin(), a.failed.end(), s.name) == a.failed.end()) {
                out.push_back(s);
                hdl_tools_.hdl_server_args(&out.back(), folder);  // (a Verilog project's file list, for its server)
                code_.cmake_server_args(&out.back(), folder);  // (clangd: the active CMake configuration's commands and compilers)
                code_.clangd_overrides(&out.back(), folder);   // (clangd: the headers' contexts, the define set chosen; appclang.cpp)
            }
        return out;
    };
    const std::vector<LspServer>& here = list_of(first);
    lsp_->start_commands(here, first);  // (with added folders, the first's servers: each other folder's are told its own, below)
    const double most = static_cast<double>(workspace_.config().lsp_max_mb) * 1048576.0;
    a.waiting = false;
    for (Doc* dp : docs_.open_docs()) {  // (each once, however many splits show it)
            Doc& d = *dp;
            // (A large file, or one with a very long line: none until allowed, appbigfile.cpp;
            // nor one of a folder of notes that may not run anything, appnotefolders.cpp.)
            const bool wanted = server_text(d) && !d.loading && !d.ed.path.empty() && !tree_address(d.ed.path) &&
                                (d.large_allowed || (!d.large && static_cast<double>(d.ed.buf.size()) <= most)) && workspace_.may_run(full_path(d.ed.path));
            cells_reconcile(d, wanted, extras.empty(), list_of);
            if (const std::string* as = lsp_->opened_as(d.id)) {
                if (wanted && *as == d.ed.path) {
                    lsp_->refresh(d.id);  // (read again from disk meanwhile: sent again)
                    continue;
                }
                lsp_->close_doc(d.id);
                if (wanted) cells_reconcile(d, wanted, extras.empty(), list_of);  // (its cells closed with it)
            }
            if (!wanted) continue;
            if (std::ranges::any_of(a.tried, [&](const auto& t) { return t.first == d.id && t.second == d.ed.path; })) continue;
            char head[128];
            const u64 n = d.ed.buf.read(0, head, sizeof head);
            const std::string_view first_line(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
            const std::string lang = lsp_language(Syntax::language_for(d.ed.path, first_line, workspace_.config().grammars));
            std::string host, there;
            const bool remote = split_remote(d.ed.path, &host, &there);
            std::vector<LspServer> theirs;
            if (remote)
                for (const LspServer& s : all)
                    if (std::find(a.failed.begin(), a.failed.end(), s.name + "@" + host) == a.failed.end()) theirs.push_back(s);
            // (Its session folder's servers: "" outside them all, and without added folders.)
            const std::string folder = extras.empty() || remote ? std::string() : code_.folder_of(d.ed.path);
            const std::vector<LspServer>& mine = folder.empty() ? list_of(std::string()) : list_of(folder);
            bool wait = false;
            if (lsp_->open(d.id, d.ed, d.ed.path, lang, remote ? theirs : mine, &wait)) {
                if (!remote && (lang == "c" || lang == "cpp" || lang == "cuda")) code_.cdb_check(d.ed.path);  // (clangd without its command: said once)
                continue;
            }
            if (wait) {
                a.waiting = true;
                continue;
            }
            a.tried.push_back({d.id, d.ed.path});
            // None taken here: none of the language's servers installed, said (another machine's says so itself).
            if (!remote && !lang.empty()) none_installed(lang, mine, folder);
        }
    for (const auto& [folder, list] : lists)
        if (!folder.empty() && folder != first) lsp_->start_commands(list, folder);
}

// None of a language's servers taken for a file: said, where none is installed.
void LspFeature::none_installed(const std::string& lang, const std::vector<LspServer>& mine, const std::string& folder) {
    Assist& a = *assist_;
    if (a.said_missing.contains(lang)) return;
    std::vector<std::string> names;
    bool installed = false;
    for (const LspServer& s : mine)
        if (s.enabled && !s.command.empty() && std::ranges::find(s.languages, lang) != s.languages.end())
            names.push_back(program_of(s)), installed = installed || !Lsp::server_program(s).empty();
    if (names.empty() || installed) return;
    a.said_missing.insert(lang);
    // (Said once for a project, not each time it is opened: the
    // status bar and the Settings still say it.)
    const std::string* root = folder.empty() ? workspace_.open_folder() : &folder;
    if (root && !root->empty()) {
        std::string key = "no server said: " + lang;
        for (const std::string& server : names) key += " " + server;
        if (cmake_choice(*root, key) == "1") return;
        cmake_choice_set(*root, key, "1");
    }
    const bool was = status_.answering(false);  // (found missing as a file was opened: not what was asked)
    status_.notify(no_server_installed(language_name(lang, workspace_.config().grammars), names, {}), 1);
    status_.answering(was);
}

// A note's cells on their languages' servers, the ones there are now (a
// language written in it since is one more server; its last cell gone, one
// less). Notes only, the Markdown files of the notes folder: a README's
// blocks are of many programs, and hardly ever whole.
void LspFeature::cells_reconcile(Doc& d, bool wanted, bool one_folder, const std::function<const std::vector<LspServer>&(const std::string&)>& list_of) {
    std::string notes;
    if (wanted && !is_remote(d.ed.path) && note_file(d.ed.path)) {
        const NoteFolders& all = workspace_.notes_folders();
        if (const std::string place = all.place(full_path(d.ed.path)); !place.empty()) notes = all.all()[all.of(place)].path;
    }
    if (notes.empty() || d.ed.buf.size() > kCellsMost) return lsp_->close_cells(d.id);
    LspCellSource source;
    source.folder = notes;
    source.ending = [this](const std::string& lang) { return Syntax::file_ending(lang, workspace_.config().grammars); };
    source.read = [this, id = d.id](std::string_view) {
        std::vector<LspCell> out;
        if (Doc* on = docs_.find_doc(id))
            for (const LspCell& c : docs_.doc_cells(*on)) {
                if (c.language == "text") continue;
                out.push_back(c);
                out.back().language = lsp_language(c.language);
            }
        return out;
    };
    const std::string folder = one_folder ? std::string() : code_.folder_of(d.ed.path);
    const std::vector<LspServer>& mine = list_of(folder);
    bool wait = false;
    for (const std::string& lang : lsp_->open_cells(d.id, d.ed, d.ed.path, source, mine, &wait)) none_installed(lang, mine, folder);
    if (wait) assist_->waiting = true;
}

// Why a file has no server, by its session folder's servers (a folder
// added beside the first has its own: lsp_reconcile).
std::string LspFeature::why_none(const Doc& d) {
    if (std::string why; workspace_.config().lsp && !d.ed.path.empty() && !workspace_.may_run(full_path(d.ed.path), &why)) return why;
    const std::string folder = workspace_.extra_folders().empty() || is_remote(d.ed.path) ? std::string() : code_.folder_of(d.ed.path);
    const std::vector<LspServer> servers = folder.empty() ? lsp_server_list(workspace_.config().lsp_servers) : code_.folder_lsp_servers(folder);
    const LspCell* cell = &d == docs_.front_doc() ? docs_.front_cell() : nullptr;
    return why_no_server(workspace_.config(), *lsp_, lsp_doc_ == docs_.front_doc(), assist_->failed, d, servers, cell ? cell->language : std::string());
}

// The environment of the project a folder is in (projenv.hpp), for its
// servers; false while it is being asked. One that did not come in time, or
// could not be asked, is noted: its servers start without it, and again once
// it has come (env_came).
bool LspFeature::project_vars(const std::string& dir, std::vector<std::string>* vars) {
    const ProjectEnv e = project_env(dir);
    if (!e.ready) return false;
    if (e.error.empty()) assist_->env_late.erase(dir);
    else assist_->env_late.insert(dir);
    *vars = e.vars;
    // (A JavaScript project's own tools, its TypeScript's server, before any other's.)
    if (is_remote(dir)) return true;
    const std::string bins = js_bin_path(dir);
    if (bins.empty()) return true;
    std::string path;
    if (!project_env_get(*vars, "PATH", &path)) path = std::getenv("PATH") ? std::getenv("PATH") : "";
    std::erase_if(*vars, [](const std::string& v) { return v.starts_with("PATH="); });
    vars->push_back("PATH=" + bins + (path.empty() ? "" : ":" + path));
    return true;
}

void LspFeature::env_came() {
    if (!assist_) return;
    for (const std::string& dir : std::vector<std::string>(assist_->env_late.begin(), assist_->env_late.end()))
        if (std::vector<std::string> vars; project_vars(dir, &vars) && !assist_->env_late.contains(dir)) lsp_->env_came(dir, vars);
    for (const auto& [shown, root] : lsp_->take_outdated()) lsp_restart_server(shown, root, false);
}

// The document in front is the one the questions are about. Any tab that
// has no server yet is offered one.
void LspFeature::start_lsp() {
    Assist& a = *assist_;
    if (!a.notify_set) {
        a.notify_set = true;
        lsp_->set_notify([] {  // on a client's thread: wake the event loop
            post_wake(Wake::kLsp);
        });
        Lsp::set_log_dir(cache_dir() + "/lsp");  // (each server's log: "Show the language server's log")
        project_env_notify([] { post_wake(Wake::kProjectEnv); });
        lsp_->set_env_source([this](const std::string& dir, std::vector<std::string>* vars) { return project_vars(dir, vars); });
        lsp_->set_folder_source([this](const std::string& dir) {  // (the session folder holding it: a MATLAB server's root where nothing else marks one)
            if (std::string top = code_.folder_of(dir); !top.empty() && !is_remote(top)) return top;
            const std::string* root = workspace_.open_folder();
            return root && !root->empty() && !is_remote(*root) ? *root : std::string();
        });
        // (init.lua's folder and the plugins': blit's Lua API written as a
        // library for lua-language-server, so `blit` and its settings are known.)
        lsp_->set_lua_library([this](const std::string& root) {
            const std::string init = scripts_.init_path().empty() ? default_init_path() : scripts_.init_path();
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
            const std::optional<PyFound> f = python_.python_known(root);
            return f ? f->exe : std::string();
        });
    }
    lsp_reconcile();
    Doc* d = docs_.front_doc();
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
void LspFeature::stop_lsp(bool keep_server) {
    Assist& a = *assist_;
    if (lsp_doc_ && !keep_server) lsp_->close_doc(lsp_doc_->id);
    lsp_doc_ = nullptr;
    lsp_->unfollow();
    lsp_close(kPopAll);
    a.decos.clear();
    a.notes.clear();
    a.deco_gen = ~0ull;
    code_.lsp_soon(false);
}

// A file saved: if no server took it when it was opened (a new file, its
// folder not made yet), it is offered to them again.
void LspFeature::lsp_saved_new(const Doc& d) {
    if (std::erase_if(assist_->tried, [&](const auto& t) { return t.first == d.id; })) code_.lsp_soon(true);
}

// A document is about to go: its server lets go of it first.
void LspFeature::lsp_forget(const Doc& d) {
    if (lsp_doc_ == &d) stop_lsp();
    lsp_->close_doc(d.id);
    std::erase_if(assist_->tried, [&](const auto& t) { return t.first == d.id; });
}

void LspFeature::lsp_close(u32 what) {
    Assist& a = *assist_;
    if ((what & kPopCompletion) && (a.comp_open || a.comp_pending)) {
        a.comp_open = a.comp_pending = false;
        a.own = a.asked = false;
        status_.redraw();
    }
    if (what & kPopHover) cell_free(), ++a.hover_serial;
    if ((what & kPopHover) && (a.hover_open || a.hover_pending || a.hover_bits || a.hover_array || a.hover_due_ns)) {
        a.hover_open = a.hover_pending = a.hover_bits = a.hover_array = false;
        a.hover_due_ns = 0;
        status_.redraw();
    }
    if ((what & kPopSignature) && a.sig_open) {
        a.sig_open = false;
        a.own_sig = {};
        status_.redraw();
    }
}

// What is asked of a note's servers is about the cell of a place the mouse
// is on, not the cursor's; and of the cursor's again.
void LspFeature::cell_look(u64 off) {
    if (const Doc* d = docs_.front_doc(); d && lsp_doc_ == d && lsp_->has_cells(d->id)) lsp_->follow(d->id, off);
}
void LspFeature::cell_free() {
    if (lsp_doc_ && lsp_->has_cells(lsp_doc_->id)) lsp_->follow(lsp_doc_->id);
}

// Takes in what the servers have sent since last time.
void LspFeature::sync_lsp() {
    Assist& a = *assist_;
    if (a.refs_picker && !status_.find_open()) a.refs_picker = false;  // (chosen from, or shut)
    if (status_.find_open() && !a.refs_picker) a.refs_live = false;     // another list in the box: F4 is its
    const u32 news = lsp_->poll();
    for (const auto& [shown, root] : lsp_->take_outdated()) lsp_restart_server(shown, root, false);
    if (!news) return;
    if (news & Lsp::kState) {
        const bool was = status_.answering(false);  // (what the servers say by themselves; what was asked of them, below)
        const std::string msg = lsp_->take_message();
        if (!msg.empty()) std::fprintf(stderr, "blit: %s\n", msg.c_str());
        // A server that stopped by itself: said, and started again (Lsp
        // waits a moment first), or, too often, held back with a way back.
        for (const Lsp::Down& c : lsp_->take_crashes()) {
            const std::string project = c.root.substr(c.root.rfind('/') + 1);
            if (!c.held) {
                status_.notify(c.why + ": starting it again", 1);
                continue;
            }
            const std::string shown = c.shown, root = c.root;
            status_.notify_act(c.why + ", " + std::to_string(c.at.size()) + " times in " + std::to_string(Lsp::kRestartWindowNs / 60'000'000'000ull) +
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
                status_.notify(text, level);
                continue;
            }
            if (m.actions.empty()) {
                status_.notify(text, level);
                lsp_->answer_message(m.serial, -1, {});
                continue;
            }
            status_.answering(true);  // (a question: it waits for its answer)
            const u64 serial = m.serial;
            std::vector<std::string> actions = std::move(m.actions);
            const std::string prompt = m.text;
            if (actions.size() == 1)
                status_.notify_act(text, level, actions[0], [this, serial, actions] { lsp_->answer_message(serial, 0, actions); });
            else
                status_.notify_act(text, level, "Choose\xE2\x80\xA6", [this, serial, actions, prompt] {
                    status_.choose(prompt, actions, [this, serial, actions](int i) { lsp_->answer_message(serial, i, actions); });
                    status_.choose_dropped([this, serial, actions] { lsp_->answer_message(serial, -1, actions); });  // (the server hears that none was)
                });
            status_.answering(false);
        }
        // Those servers are out; another one for the language may do.
        for (std::string& name : lsp_->take_failed()) a.failed.push_back(std::move(name));
        for (const Lsp::Missing& m : lsp_->take_missing())
            if (a.said_missing.insert(m.language + "@" + m.host).second) {
                // (Each server there by its program, as here: the entries' names are what the worker knows them by.)
                std::vector<std::string> programs;
                const std::vector<LspServer> all = lsp_server_list(workspace_.config().lsp_servers);
                for (const std::string& n : m.names) {
                    const auto it = std::ranges::find(all, n, &LspServer::name);
                    programs.push_back(it != all.end() && !it->command.empty() ? program_of(*it) : n);
                }
                status_.notify(no_server_installed(language_name(m.language, workspace_.config().grammars), programs, m.host), 1);
            }
        a.tried.clear();
        lsp_->forgive_cells();
        if (lsp_doc_ && !lsp_->is_open(lsp_doc_->id)) {
            lsp_doc_ = nullptr;
            lsp_close(kPopAll);
        }
        code_.lsp_soon(true);  // (and the tabs it had, or that waited for one to come up, are offered another)
        status_.redraw();
        status_.answering(was);
    }
    if (news & (Lsp::kDiagnostics | Lsp::kHints | Lsp::kTokens | Lsp::kProgress | Lsp::kLenses)) status_.redraw();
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
    if ((news & Lsp::kCompletion) && a.comp_pending) {
        a.comp_pending = false;
        if (!filter_completions()) lsp_close(kPopCompletion);
        status_.redraw();
    } else if (news & Lsp::kCompletion) {
        status_.redraw();  // (an item's documentation filled in)
    }
    if (news & Lsp::kInspect) code_.lab_inspected();  // (the Inspector's answers: apptargets.cpp)
    if ((news & Lsp::kHover) && a.hover_pending && lsp_->hover_offset() == a.hover_off) {
        a.hover_pending = false;
        const std::vector<InfoLine>& lines = lsp_->hover_lines();
        if (!lines.empty()) {
            if (!a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
            // Drawn to be read at a glance: the heading's kind quiet and its
            // name bold in the colour the editor gives that kind of name; the
            // declaration, types and parameters in the code's colours; the
            // labels of the rest ("Type:", "provided by") quiet.
            const Doc& doc = *docs_.front_doc();
            const std::string lang = doc.syntax.language();
            const ThemeColors tc = workspace_.config().theme(frame_.dark());
            auto ink_of = [&](std::string_view cap) -> std::array<u32, 2> {
                const std::vector<std::string>& names = doc.syntax.style_names();
                for (std::string_view c = cap; !c.empty(); c = c.substr(0, c.rfind('.') == std::string_view::npos ? 0 : c.rfind('.'))) {
                    for (size_t k = 1; k < names.size() && k < 256; ++k)
                        if (names[k] == c && doc.style_bits[k]) return {(doc.style_bits[k] >> kCellInkShift) & 31u, (doc.style_bits[k] >> Font::kStyleShift) & (Font::kStyles - 1)};
                    if (c.find('.') == std::string_view::npos) break;
                }
                const Rgb want = tc.syntax_color(cap);
                for (u32 k = 1; k < kInkSyntaxEnd; ++k)
                    if (frame_.frame_theme().palette[k][0] == want.r && frame_.frame_theme().palette[k][1] == want.g && frame_.frame_theme().palette[k][2] == want.b) return {k, 0};
                return {0, 0};
            };
            auto code_runs = [&](std::string_view code, size_t at, std::vector<std::array<u32, 3>>* runs) {
                const auto caps = code_.code_captures(lang, code);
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
            status_.redraw();
        } else if (a.hover_at_cursor && !a.hover_open && !a.hover_bits && !a.hover_array && docs_.front_doc()->ed.cursor() == a.hover_off) {
            pages_.docs_lookup(a.hover_off);  // (K, and the server has nothing to say: the word's man page or pydoc)
        }
    }
    if (news & Lsp::kSignature) {
        const bool open = !lsp_->signature_info().empty() || !a.own_sig.empty();
        if (open || a.sig_open) status_.redraw();
        a.sig_open = open;
    }
    if ((news & Lsp::kDefinition) && code_.peek_taken()) {  // (asked for a peek: the place in a box, apppeek.cpp)
        code_.peek_show(lsp_->definition_target());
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
        status_.redraw();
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
        if (other.empty()) other_half_open(docs_.front_doc()->ed.path);  // (clangd did not know: looked for beside it)
        else if (remember_place(), !docs_.open_file(other, false)) status_.notify("Cannot open " + other);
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
        status_.redraw();
    }
    // (An empty outline, as a server gives while it starts or indexes: the
    // syntax tree's definitions instead, where it has some.)
    auto outline_of = [&](bool* from_tree) {
        std::vector<LspSymbol> list = lsp_->outline_list();
        *from_tree = false;
        if (!list.empty() || lsp_doc_ != docs_.front_doc()) return list;
        Doc& d = *docs_.front_doc();
        SyntaxStructure all;
        if (d.syntax.active() && d.syntax.ask_all(d.ed.buf, &all)) list = tree_symbols(d, all);
        *from_tree = !list.empty();
        return list;
    };
    if ((news & Lsp::kOutline) && a.outline_dock) {  // (the docked Outline's: appright.cpp)
        a.outline_dock = false;
        bool tree = false;
        code_.right_outline_take(outline_of(&tree), true);
    }
    if ((news & Lsp::kOutline) && a.outline_pending) {
        a.outline_pending = false;
        const bool dropped = std::exchange(a.outline_typed, false) && input_.find_sigil() != '@';  // (Go to file's "@", taken back meanwhile)
        bool tree = false;
        std::vector<LspSymbol> list = dropped ? std::vector<LspSymbol>() : outline_of(&tree);
        if (tree) status_.notify(lsp_->server_name() + " gave no symbols (yet): these are the syntax tree's");
        if (!dropped) outline_show(std::move(list), ~0ull);
    }
    if ((news & Lsp::kSymbols) && input_.find_everywhere_open()) {  // (Search everywhere's)
        a.symbol_rows = lsp_->found_symbols();
        a.symbols_shown_ok = false;
        input_.find_everywhere_rebuild();
    } else if ((news & Lsp::kSymbols) && a.symbols_live) {
        if (!status_.find_open()) {
            a.symbols_live = false;
        } else {
            a.symbol_rows = lsp_->found_symbols();
            a.symbols_shown_ok = false;
            // (Those of the kinds asked for, and in the project folder unless dependencies are wanted.)
            const std::string* top = workspace_.open_folder();
            const std::string inside = (top ? *top : workspace_.default_workdir()) + "/";
            std::erase_if(a.symbol_rows, [&](const LspSymbol& y) {
                return (a.symbol_kinds && !(a.symbol_kinds & symbol_kind_bit(y))) || (!a.symbol_deps && !y.path.starts_with(inside));
            });
            std::vector<std::string> items;
            const std::string* root = workspace_.open_folder();
            for (const LspSymbol& y : a.symbol_rows) {
                std::string row = y.name;
                if (const char* k = symbol_kind_name(y.kind); *k) row += std::string("  \xC2\xB7 ") + k;
                if (!y.container.empty()) row += "  in " + y.container;
                row += "  \xC2\xB7 " + short_path(y.path, root) + ":" + std::to_string(y.line + 1);
                items.push_back(std::move(row));
            }
            status_.find_set_items(std::move(items));
        }
    }
    if (news & Lsp::kHighlights) {
        uses_take();
        status_.redraw();
    }

    // Rename: the name the server says can be renamed, then a new one for it.
    if ((news & Lsp::kRenameRange) && a.rename_pending) {
        a.rename_pending = false;
        if (lsp_->rename_lo() >= lsp_->rename_hi() || lsp_->front() != a.rename_doc) {
            status_.notify(lsp_->rename_error().empty() ? std::string("Nothing to rename here") : lsp_->rename_error().starts_with("Cannot rename") ? lsp_->rename_error() : "Cannot rename: " + lsp_->rename_error());
        } else {
            const std::string was = lsp_->rename_placeholder();
            a.rename_off = lsp_->rename_lo();
            status_.ask("Rename " + was + " to", was, [this, was](const std::string& name) -> std::string {
                Assist& x = *assist_;
                if (name.empty() || name == was) return {};
                if (!lsp_->can_rename() || lsp_->front() != x.rename_doc) return status_.notify("The file changed: rename again"), std::string();
                x.rename_to = name;
                x.rename_pending = true;
                lsp_->rename(x.rename_off, name);
                return {};
            });
        }
    }
    if ((news & Lsp::kRename) && a.rename_pending) {
        a.rename_pending = false;
        const LspWorkspaceEdit& e = lsp_->rename_edit();
        if (!lsp_->rename_error().empty()) {
            status_.notify(lsp_->rename_error().starts_with("Cannot rename") ? lsp_->rename_error() : "Cannot rename: " + lsp_->rename_error());
        } else if (e.empty()) {
            status_.notify("Nothing to rename");
        } else {
            // What it changes, file by file: Enter makes the change, or (asked
            // for so) each edit shown first, to be ticked or not.
            RefactorAsk ask;
            ask.title = "Rename to " + a.rename_to;
            ask.what = "the rename";
            ask.done = "Renamed";
            if (lsp_->partial()) ask.note = " (open files only)";  // (said in the box, and once it is done)
            ask.edit = std::make_shared<LspWorkspaceEdit>(e);
            if (std::exchange(a.rename_preview, false)) refactors_.refactor_show(std::move(ask));
            else refactors_.refactor_offer("Rename", "Rename to " + a.rename_to, std::move(ask));
        }
    }

    // Formatting: made as one step that undo takes back.
    if ((news & Lsp::kFormat) && a.format_pending) {
        a.format_pending = false;
        const bool only = code_.format_changed_take();  // (the changed lines only)
        const auto part = std::exchange(a.format_lines, std::nullopt);
        Doc* d = docs_.find_doc(lsp_->format_key());
        const std::vector<Lsp::ByteEdit>& edits = lsp_->format_edits();
        if (!d) {
        } else if (lsp_->format_failed()) {
            status_.notify("Not formatted: the file changed meanwhile, or the server would not");
        } else if (edits.empty()) {
            if (!a.format_quiet) status_.notify("Nothing to format");
        } else if (part) {  // (the server formats whole files alone: of what it did, the lines asked for)
            const std::string was = d->ed.buf.text(0, d->ed.buf.size());
            const Buffer& b = d->ed.buf;
            const u64 lo = b.line_start(std::min(part->first, b.line_count() - 1)), hi = part->second + 1 < b.line_count() ? b.line_start(part->second + 1) : b.size();
            std::vector<Lsp::ByteEdit> near = edits;
            std::erase_if(near, [&](const Lsp::ByteEdit& e) { return e.end < lo || e.start > hi; });
            const std::vector<LineEdit> kept = line_edits_within(was, formatted_text(was, near), static_cast<u32>(part->first), static_cast<u32>(part->second));
            if (!kept.empty()) code_.line_edits_make(*d, kept);
            if (!a.format_quiet) status_.notify(kept.empty() ? "Nothing to format in the lines selected" : "Formatted");
        } else if (only && [&] {  // (the changed lines only: the formatted text, and those of it)
                       return code_.format_only_changed(*d, formatted_text(d->ed.buf.text(0, d->ed.buf.size()), edits));
                   }()) {
            if (!a.format_quiet) status_.notify("Formatted the changed lines");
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
            frame_.splits_relaid();
            if (!d->indent_chosen) d->indent_rev = ~0ull;  // (indented as the formatter does now: guessed again)
            if (!a.format_quiet) status_.notify("Formatted");
            if (workspace_.config().modal) docs_.vim_attach();
        }
        status_.redraw();
    }

    // Code actions: a menu; a resolved one, its edit made.
    if ((news & Lsp::kActions) && (a.actions_pending || a.resolving)) {
        const bool resolved = a.resolving;
        a.actions_pending = a.resolving = false;
        const std::vector<LspAction>& acts = lsp_->actions();
        const bool quiet = std::exchange(a.resolving_quiet, false);
        if (resolved) {
            if (!acts.empty() && !acts[0].disabled.empty()) {
                if (!quiet) status_.notify(acts[0].title + ": " + acts[0].disabled);
            } else if (!acts.empty()) {
                std::string said;
                if (!quiet) action_make(acts[0]);
                else if (!acts[0].edit.empty()) lsp_apply(acts[0].edit, &said);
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
                if (!still) status_.notify(kind == "source.organizeImports" ? "Nothing to organize in the imports" : kind == "source.fixAll" ? "Nothing to fix in this file" : "No " + kind + " here", 1);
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
                    status_.notify(pick->title);
                }
            }
        } else if (lsp_->front() != a.actions_doc || (acts.empty() && lsp_imports_missing().empty() && lsp_headers_missing().empty() && code_.signature_actions().empty())) {
            a.actions_only = 0;
            status_.notify("No actions here");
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
                for (const std::string& h : lsp_headers_missing()) {  // (a header not found, in firmware or a CMake project: a library that has it)
                    LspAction x;
                    x.title = "Add a library for " + h + " to the project\xE2\x80\xA6";
                    x.kind = "quickfix";
                    x.command = R"({"command":"blit.addLibrary","arguments":[)";
                    json::quote(x.command, h);
                    x.command += "]}";
                    own.push_back(std::move(x));
                }
                for (auto& [title, what] : code_.signature_actions()) {  // (the declaration or definition that goes with the one here)
                    LspAction x;
                    x.title = std::move(title);
                    x.kind = "refactor";
                    x.command = R"({"command":"blit.signature","arguments":[)";
                    json::quote(x.command, what);
                    x.command += "]}";
                    own.push_back(std::move(x));
                }
                some.insert(some.begin(), own.begin(), own.end());
                // (And the page explaining the rule of each problem on the
                // cursor's line that names one: Ruff's, clang-tidy's.)
                std::vector<std::string> pages;
                const Buffer& b = docs_.front_doc()->ed.buf;
                for (const Diagnostic& x : lsp_->diagnostics())
                    if (!x.href.empty() && x.start <= b.size() && b.line_of(x.start) == frame_.front_split().cur_line && std::ranges::find(pages, x.href) == pages.end()) {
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
            if (some.empty()) status_.notify(only == 1 ? "No refactorings here" : "No #include to add here (on a name the compiler does not know)");
            // The likeliest first (editor.likeliest_first): the fixes of a
            // problem, the server's own choice of them, those picked before.
            std::vector<ActionSeen> seen;
            for (const LspAction& x : some) {
                ActionSeen s;
                s.key = "fix: " + fix_shape(x.title);
                auto gives = [&](double fit, const char* because) { s.fit += fit, s.because += (s.because.empty() ? "" : " \xC2\xB7 ") + std::string(because); };
                if (x.kind.starts_with("quickfix")) gives(kFitFront, "fixes a problem here");
                if (x.preferred) gives(kFitHere, "the language server's choice");
                if (!x.disabled.empty()) gives(kFitNever, "cannot be done now");
                seen.push_back(std::move(s));
            }
            std::vector<std::string> why;
            if (const std::vector<ActionPlace> places = input_.menu_places(seen); !places.empty()) {
                std::vector<LspAction> ordered;
                std::vector<ActionSeen> ordered_seen;
                for (const size_t i : action_order(places)) {
                    ordered.push_back(std::move(some[i]));
                    ordered_seen.push_back(std::move(seen[i]));
                    why.push_back(places[i].why);
                }
                some = std::move(ordered), seen = std::move(ordered_seen);
            }
            // (And how to see its edit first, on those that have one: not
            // those of blit's own.)
            const std::string first = key_symbols(kPrimaryMod == SDL_KMOD_GUI ? "Option+Enter" : "Alt+Enter", frame_.font()) + ": its edit first";
            why.resize(some.size());
            for (size_t i = 0; i < some.size() && !a.actions_preview; ++i)
                if (some[i].disabled.empty() && !some[i].command.starts_with(R"({"command":"blit.)")) why[i] = first + (why[i].empty() ? "" : " \xC2\xB7 ") + why[i];
            std::vector<std::string> items;
            bool fixes = false;
            for (const LspAction& x : some) {
                items.push_back(x.title + (x.disabled.empty() ? "" : " (" + x.disabled + ")"));
                fixes = fixes || x.kind.starts_with("quickfix");
            }
            if (fixes && std::find(a.action_lines.begin(), a.action_lines.end(), frame_.front_split().cur_line) == a.action_lines.end()) {
                a.action_lines.push_back(frame_.front_split().cur_line);
                ++lsp_marks_gen_;
            }
            auto list = std::make_shared<std::vector<LspAction>>(some);
            auto run = [this, list, seen](int i) {
                Assist& x = *assist_;
                if (i < 0 || static_cast<size_t>(i) >= list->size()) return;
                const LspAction& act = (*list)[static_cast<size_t>(i)];
                if (!act.disabled.empty()) return status_.notify(act.title + ": " + act.disabled);
                input_.menu_picked(seen[static_cast<size_t>(i)].key);
                if (!act.resolve.empty()) {  // (the server fills in its edit when asked)
                    x.resolving = true;
                    lsp_->resolve_action(act);
                    return;
                }
                action_make(act);
            };
            if (some.empty()) {
            } else if (only == 2 && list->size() == 1) {
                run(0);  // (one header to include: included)
            } else {
                status_.choose(only == 1 ? "Refactor" : only == 2 ? "Include" : "Actions", std::move(items), run);
                status_.find_reasons(std::move(why));
                // (Enter's work too, from there: the row chosen, its edit shown first.)
                input_.find_on_alt([this](u32 key) {
                    if ((key == SDLK_RETURN || key == SDLK_KP_ENTER) && !input_.find_state().entries.empty()) assist_->actions_preview = true;
                    return false;
                });
            }
        }
        status_.redraw();
    }

    // A server asks for a file to be shown (slang-server's Go to Instantiation): there.
    if (news & Lsp::kShow) {
        bool at = false, utf16 = false, external = false;
        const LspLocation& l = lsp_->show_document(&at, &utf16, &external);
        if (external) {
            status_.notify("A language server asks to open " + l.path);
        } else if (at) {
            lsp_go_place(l.path, l.line, l.character, utf16);
        } else {
            docs_.go_to(l.path, 1, 0);
        }
        status_.redraw();
    }

    // A command run for its answer: the places it names, else what it says.
    if (news & Lsp::kRaw) code_.script_lsp_answers();  // (blit.lsp.request's)
    if (news & Lsp::kMoving) {
        for (auto& [tag, edit] : lsp_->take_moving()) {
            const auto it = std::ranges::find(a.moving, tag, &Assist::Moving::tag);
            if (it == a.moving.end()) continue;  // (too late: they are moved)
            if (!edit.empty()) it->got.push_back(std::move(edit));
            if (it->left) --it->left;
        }
        moving_look();
    }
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
            if (edit_shown_first(e)) {  // (looked over first: the server hears once it is made, or put aside)
                const u64 held = lsp_->hold_apply();
                edit_show(label.empty() ? std::exchange(a.action_title, {}) : label, e, [this, held](bool made) { lsp_->answer_held(held, made); });
                continue;
            }
            lsp_->answer_apply(lsp_apply(e, &said));
            if (!label.empty()) status_.notify(label);
        }
        status_.redraw();
    }
}

// ---------------------------------------------------------------- changes to files

// Whether an edit a server gives for an action is shown before it is made:
// one to more than one file, or any, when the actions were asked for so.
bool LspFeature::edit_shown_first(const LspWorkspaceEdit& e) const {
    std::set<std::string> files;
    for (const LspFileEdit& f : e.files) files.insert(f.path);
    for (const LspFileOp& op : e.ops) files.insert(op.path);
    return files.size() > 1 || (assist_->actions_preview && !files.empty());
}

void LspFeature::edit_show(const std::string& title, const LspWorkspaceEdit& e, std::function<void(bool)> then) {
    assist_->actions_preview = false;
    RefactorAsk ask;
    ask.title = title.empty() ? std::string("The language server's edit") : title;
    ask.what = title.empty() ? std::string("the language server's edit") : "\"" + title + "\"";
    ask.done = ask.title;
    ask.edit = std::make_shared<LspWorkspaceEdit>(e);
    ask.save = e.files.size() > 1 || !e.ops.empty();  // (one file's is left to be saved, as when it is not shown first)
    ask.then = std::move(then);
    refactors_.refactor_show(std::move(ask));
}

// An action's edit made (one to several files, once looked over), then its
// command, if it has one (what that changes, the server asks for, under
// its own name).
void LspFeature::action_make(LspAction act) {
    assist_->action_title = act.title;
    auto after = [this, act] {
        if (act.command.empty()) return;
        if (!client_command(act.command, act.server)) lsp_->execute(act);
    };
    if (act.edit.empty()) {
        if (act.command.empty()) status_.notify(act.title);
        return after();
    }
    if (edit_shown_first(act.edit)) return edit_show(act.title, act.edit, [after](bool made) { if (made) after(); });
    std::string said;
    lsp_apply(act.edit, &said);
    if (act.command.empty()) status_.notify(act.title);
    after();
}

// A workspace edit (a rename, a fix, a refactoring): a file open in a tab
// is changed there, as one step that undo takes back; any other is read,
// changed and written, here or on another machine; files are made, renamed
// and deleted as it asks, in its order (a renamed file's tab follows it).
// All or nothing, as one change to files (FilesUndo, appfiletx.cpp) that
// "Undo the last change to files" takes back: each file is read, changed
// and looked at first, and if one cannot be (read-only, not readable,
// still loading, a name taken), none is changed; one whose write then fails
// has those done before it put back. *said: how much changed, in words, and
// (saved after, as `how` asks) which open files were not saved.
bool LspFeature::lsp_apply(const LspWorkspaceEdit& e, std::string* said, const EditHow& how) {
    FilesChange change;
    change.save = how.save, change.keep = how.keep;
    change.moved_from = how.moved_from, change.moved_to = how.moved_to;
    FileTx& tx = change.tx;
    tx.what = how.what;
    std::vector<std::string>& failed = change.failed;
    std::map<std::string, std::string> from;  // (a path renamed to: where its text is now)
    std::map<std::string, std::string> texts;  // (a file's text as the steps so far leave it, once read)
    auto real = [&](std::string p) {
        for (auto it = from.find(p); it != from.end(); it = from.find(p)) p = it->second;
        return p;
    };
    auto there = [&](const std::string& p) { return texts.contains(p) || fs_kind(real(p)) != 0; };
    auto text_of = [&](const std::string& p, std::string* out) {
        if (auto it = texts.find(p); it != texts.end()) return *out = it->second, true;
        if (!fs_read(real(p), out, 64u << 20)) return false;
        texts[p] = *out;
        return true;
    };
    auto op_steps = [&](const LspFileOp& op) {
        switch (op.kind) {
            case LspFileOp::kCreate:
                if (there(op.path)) {
                    if (op.ignore && !op.overwrite) return;
                    std::string was;
                    if (!op.overwrite || !text_of(op.path, &was)) return failed.push_back(std::string(path_base(op.path)) + " (is there already)");
                    tx.steps.push_back({FileStep::kText, op.path, {}, was, {}});
                } else {
                    tx.steps.push_back({FileStep::kMake, op.path, {}, {}, {}});
                }
                texts[op.path] = {};
                return;
            case LspFileOp::kRename: {
                if (there(op.to)) {
                    if (op.ignore && !op.overwrite) return;
                    std::string was;
                    if (!op.overwrite || fs_kind(real(op.to)) != 1 || !text_of(op.to, &was)) return failed.push_back(std::string(path_base(op.to)) + " (is there already)");
                    tx.steps.push_back({FileStep::kDelete, op.to, {}, was, {}});
                    texts.erase(op.to);
                }
                if (!there(op.path)) return failed.push_back(std::string(path_base(op.path)) + " (not there)");
                tx.steps.push_back({FileStep::kMove, op.path, op.to, {}, {}});
                if (auto it = texts.find(op.path); it != texts.end()) texts[op.to] = std::move(it->second), texts.erase(op.path);
                from[op.to] = op.path;
                return;
            }
            case LspFileOp::kDelete: {
                if (!there(op.path)) {
                    if (!op.ignore) failed.push_back(std::string(path_base(op.path)) + " (not there)");
                    return;
                }
                if (const Doc* d = lsp_edit_doc(real(op.path)); d && d->ed.modified()) return failed.push_back(std::string(path_base(op.path)) + " (has changes not saved)");
                std::string was;
                if (fs_kind(real(op.path)) == 2) {
                    if (!op.recursive && !fs_list(real(op.path)).empty()) return failed.push_back(std::string(path_base(op.path)) + " (has files in it)");
                    tx.steps.push_back({FileStep::kTrash, op.path, {}, {}, {}});  // (a folder: to the Trash, to be taken back by hand)
                } else if (!text_of(op.path, &was)) {
                    return failed.push_back(std::string(path_base(op.path)) + " (cannot be read)");
                } else {
                    tx.steps.push_back({FileStep::kDelete, op.path, {}, was, {}});
                }
                texts.erase(op.path);
                return;
            }
        }
    };
    size_t op = 0;
    for (size_t k = 0; k <= e.files.size(); ++k) {
        for (; op < e.ops.size() && e.ops[op].at <= k; ++op) op_steps(e.ops[op]);
        if (k == e.files.size()) break;
        const LspFileEdit& f = e.files[k];
        if (Doc* d = lsp_edit_doc(real(f.path))) {
            change.tab(*d, std::string(path_base(f.path)), [&f, utf16 = e.utf16](Doc& to) -> u64 {
                Editor& ed = to.ed;
                std::vector<Change> c;
                for (const LspTextEdit& t : f.edits) {
                    const u64 a0 = Lsp::offset_at(ed.buf, t.l0, t.c0, utf16), a1 = Lsp::offset_at(ed.buf, t.l1, t.c1, utf16);
                    if (a1 >= a0) c.push_back({a0, a1, t.text});
                }
                if (c.empty()) return 0;
                sort_changes(c);
                u64 cur = ed.cursor();
                ed.begin_group();
                for (const Change& x : c) {
                    ed.replace(x.start, x.end, x.text);
                    if (x.end <= cur) cur = cur + x.text.size() - (x.end - x.start);
                    else if (x.start < cur) cur = x.start + std::min<u64>(x.text.size(), cur - x.start);
                }
                ed.end_group();
                ed.move_to(std::min(cur, ed.buf.size()), false);
                return c.size();
            });
            continue;
        }
        std::string text;
        if (!text_of(f.path, &text)) {
            failed.push_back(std::string(path_base(f.path)) + " (cannot be read)");
            continue;
        }
        const Encoding in = encoding_searched(&text);  // (UTF-16: changed as text, written as it was)
        const std::vector<PlanEdit> c = plan_edits(text, f.edits, e.utf16);
        if (c.empty()) continue;
        std::string out = encoding_encode(plan_made(text, c), in);
        // (A file made or changed by a step before: that step's text becomes this one.)
        auto same = std::ranges::find_if(tx.steps, [&](const FileStep& s) { return s.path == f.path && (s.kind == FileStep::kMake || s.kind == FileStep::kText); });
        if (same != tx.steps.end()) same->after = out;
        else tx.steps.push_back({FileStep::kText, f.path, {}, encoding_before(std::move(text), in), out});
        texts[f.path] = std::move(out);
        change.places += c.size();
        ++change.files;
    }
    if (!session_.files_apply(change)) {
        *said = "nothing changed, " + change.why;
        if (!e.unsupported.empty()) *said += "; not done either: " + e.unsupported;
        return false;
    }
    if (workspace_.config().modal) docs_.vim_attach();
    input_.find_stale();
    const u64 edits = change.places, files = change.files;
    *said = (files || e.ops.empty() ? std::to_string(edits) + (edits == 1 ? " edit in " : " edits in ") + std::to_string(files) + (files == 1 ? " file" : " files") + ops_said(e.ops) : ops_said(e.ops).substr(2));  // ("1 file made", a workspace edit of files alone)
    if (!e.unsupported.empty()) *said += "; not done: " + e.unsupported;
    *said += change.unsaved;
    return true;
}

// ---------------------------------------------------------------- files moved

namespace {
constexpr u64 kMovingWait = 5'000'000'000, kMovingSay = 400'000'000;  // (a move waits no longer for the servers; what for is said after)
constexpr const char* kMovingSaid = "Asking the language server what names it\xE2\x80\xA6";
}  // namespace

void LspFeature::lsp_files_moving(const std::vector<std::pair<std::string, std::string>>& moves, std::function<void()> then) {
    Assist& a = *assist_;
    const size_t asked = lsp_->files_moving(moves, ++a.moving_last);
    if (!asked) return then();
    a.moving.push_back({a.moving_last, moves, std::move(then), asked, now_ns() + kMovingWait, now_ns() + kMovingSay, {}});
}

// Those whose servers have answered, or had their time: moved now.
void LspFeature::moving_look() {
    Assist& a = *assist_;
    const u64 now = now_ns();
    for (size_t i = 0; i < a.moving.size();) {
        Assist::Moving& m = a.moving[i];
        if (m.left && now < m.due_ns) {
            if (m.say_ns && now >= m.say_ns) m.say_ns = 0, status_.notify(kMovingSaid);
            ++i;
            continue;
        }
        Assist::Moving done = std::move(m);
        a.moving.erase(a.moving.begin() + static_cast<std::ptrdiff_t>(i));
        if (!done.say_ns) status_.unnotify(kMovingSaid);
        const std::function<void()> then = std::move(done.then);
        if (!done.got.empty()) a.moving_done.push_back(std::move(done));
        if (a.moving_done.size() > 16) a.moving_done.erase(a.moving_done.begin());  // (moves that then could not be made)
        then();
        i = 0;  // (it may have asked again)
    }
}

std::vector<LspWorkspaceEdit> LspFeature::lsp_files_moved(const std::vector<std::pair<std::string, std::string>>& moves) {
    lsp_->files_moved(moves);
    std::vector<LspWorkspaceEdit> out;
    std::erase_if(assist_->moving_done, [&](Assist::Moving& m) {
        if (std::ranges::find(moves, m.moves.front()) == moves.end()) return false;
        std::ranges::move(m.got, std::back_inserter(out));
        return true;
    });
    return out;
}

Doc* LspFeature::lsp_edit_doc(const std::string& path) {
    if (const u64 key = lsp_->key_of(path))
        if (Doc* d = docs_.find_doc(key)) return d;
    const u64 id = layout_.open_id(is_remote(path) ? path : full_path(path));
    return id ? docs_.find_doc(id) : nullptr;
}

// ---------------------------------------------------------------- references, rename, formatting, actions

void LspFeature::lsp_references() {
    Assist& a = *assist_;
    if (code_.ir_uses(docs_.front_doc()->ed.cursor())) return;  // (a name in a compiler's IR: appir.cpp)
    if (code_.note_uses(docs_.front_doc()->ed.cursor())) return;  // (a note: the links to it, or to the one its link names)
    if (!lsp_->ready() || !lsp_->can_references()) {
        if (server_text(*docs_.front_doc()))
            status_.notify(lsp_->ready() ? lsp_->server_name() + " does not find references" : why_none(*docs_.front_doc()));
        return;
    }
    lsp_close(kPopAll);
    a.refs_pending = true;
    lsp_->references(docs_.front_doc()->ed.cursor());
}

// Alt+Shift+F12: where the definition is, asked for a peek (apppeek.cpp).
void LspFeature::peek_open() {
    if (code_.note_peek(docs_.front_doc()->ed.cursor())) return;  // (a link in a note: appnotelinks.cpp)
    if (!lsp_->ready() || !lsp_->can_define()) {
        if (server_text(*docs_.front_doc()))
            status_.notify(lsp_->ready() ? lsp_->server_name() + " does not find definitions" : why_none(*docs_.front_doc()));
        return;
    }
    lsp_close(kPopAll);
    code_.peek_wait();
    lsp_->definition(docs_.front_doc()->ed.cursor());
}

// The next (or previous) of the references found, round the ends. False
// when there is no list for F4 to go through.
bool LspFeature::lsp_step(int by) {
    Assist& a = *assist_;
    if (a.refs_picker && !status_.find_open()) a.refs_picker = false;
    if (status_.find_open() && !a.refs_picker) a.refs_live = false;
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
    if (key && layout_.tab_find(key, &where, &at)) {
        remember_place();
        layout_.tab_focus_at(where, at);
        layout_.show_place(p.line, column(*docs_.find_doc(key)));
    } else if (!docs_.go_to(p.path, p.line + 1, p.col + 1)) {
        return true;
    } else if (p.utf16) {
        Doc& d = *docs_.front_doc();
        if (d.loading) d.goto_utf16 = true;  // (goto_col is p.col: show_place)
        else layout_.show_place(p.line, column(d));
    }
    status_.notify(a.refs_word + " " + std::to_string(a.refs_at + 1) + " of " + std::to_string(n));
    return true;
}

// What a reference does with the name, read from its line: 1 writes it, 2
// calls it, 0 reads it or declares it. (Where the line's bytes are not
// known, another machine's counted in UTF-16, a read.)
static int reference_kind(const LspPlace& p) {
    if (p.utf16) return 0;
    const NameUseKind k = use_kind(p.text, p.col, p.end_col);
    return k == NameUseKind::kWrite ? 1 : k == NameUseKind::kCall ? 2 : 0;
}

// Places a server found, in the list References has (F4 then steps through
// them): with one, it is gone to straight away (references are always listed).
void LspFeature::lsp_show_places(std::vector<LspPlace> list, const std::string& word) {
    Assist& a = *assist_;
    a.refs = std::move(list);
    a.refs_at = -1;
    a.refs_word = word;
    std::string lower = word;
    lower[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lower[0])));
    const bool partial = word == "Reference" && lsp_->partial();  // (the server knows the open files only: said in the heading)
    if (a.refs.empty()) {
        a.refs_live = false;
        status_.notify(word == "Reference" ? std::string("No references found") + (partial ? " (open files only)" : "") : "No " + lower + " found");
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
    const std::string* root = workspace_.open_folder();
    auto row_of = [&](const LspPlace& p) {
        std::string_view text = p.text;
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
        return short_path(p.path, root) + ":" + std::to_string(p.line + 1) + "  " + std::string(text);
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
    status_.choose(title, std::move(items), [this, ref_of](int i) {
        Assist& x = *assist_;
        if (i < 0 || static_cast<size_t>(i) >= ref_of.size() || ref_of[static_cast<size_t>(i)] < 0) return;
        x.refs_at = ref_of[static_cast<size_t>(i)] - 1;
        lsp_step(1);
    });
    if (grouped) input_.find_headings(std::move(heads));
    a.refs_live = a.refs_picker = true;
}

void LspFeature::lsp_places(Lsp::PlaceKind kind) {
    Assist& a = *assist_;
    static const char* const kWhat[] = {"implementations", "type definitions", "declarations", "definitions"};
    if (!lsp_->ready() || lsp_doc_ != docs_.front_doc()) {
        if (server_text(*docs_.front_doc())) status_.notify(why_none(*docs_.front_doc()));
        return;
    }
    if (!lsp_->can_place(kind)) {
        if (kind == Lsp::kDeclaration && lsp_->can_define()) {  // (a server with no declarations: the definition)
            lsp_->definition(docs_.front_doc()->ed.cursor());
            return;
        }
        status_.notify(lsp_->server_name() + " does not find " + kWhat[static_cast<u8>(kind)]);
        return;
    }
    lsp_close(kPopAll);
    a.places_pending = true;
    a.rename_checking = 0;
    lsp_->places(docs_.front_doc()->ed.cursor(), kind);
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
    if (!sig_file(ext)) return false;
    h->exts = sig_header(ext) ? c_source_endings() : c_header_endings();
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

// The one of the places near it that is there.
std::string half_near(const Halves& h) {
    for (const std::string& p : h.near)
        if (fs_kind(p) == 1) return p;
    return {};
}

// Anywhere in the project: the one whose folder shares most of the path.
// (A worker's call: a big project's folders, not in the disk's cache, are
// seconds of reading.)
std::string half_in_project(const std::string& full, const std::string& root, const Halves& h) {
    if (root.empty()) return {};
    std::string best;
    size_t best_common = 0, seen = 0;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, ec);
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

}  // namespace

// The file of the same name with the other kind of extension: beside it;
// then in the include and source folders of the folders above it; then
// anywhere in the project (the nearest to it), a few thousand entries at
// most. (A worker's call: LspFeature::other_half_ask is the main thread's.)
std::string other_half_of(const std::string& path, const std::string& root) {
    if (path.empty()) return {};
    if (is_remote(path)) return other_half_there(path, root);
    const std::string full = full_path(path);
    Halves h;
    if (!halves_of(full, root, &h)) return {};
    std::string near = half_near(h);
    return near.empty() ? half_in_project(full, root, h) : near;
}

// The other half of the file in front, to `then` ("": none): at once where
// it is near it; else looked for in the project on a worker (another
// machine's there, on an errand), and told if the file is still the one in
// front.
void LspFeature::other_half_ask(const std::string& path, std::function<void(const std::string& other)> then) {
    const std::string* const open = workspace_.open_folder();
    const std::string root = open ? *open : std::string();
    if (!is_remote(path)) {
        Halves h;
        if (!halves_of(full_path(path), root, &h)) return then({});
        if (const std::string near = half_near(h); !near.empty() || root.empty()) return then(near);
    }
    auto look = [this, path, root, doc = docs_.front_doc()->id, given = docs_.front_doc()->ed.path, then = std::move(then)](std::stop_token) -> std::function<void()> {
        return [this, doc, given, then, other = other_half_of(path, root)] {
            if (docs_.front_doc() && docs_.front_doc()->id == doc && docs_.front_doc()->ed.path == given) then(other);
        };
    };
    if (is_remote(path)) tasks_.remote_errand(std::move(look));
    else tasks_.job(std::move(look));
}

// The other half opened, where there is one (and the place left
// remembered); else the bottom line says there is none.
void LspFeature::other_half_open(const std::string& path) {
    other_half_ask(path, [this, path](const std::string& other) {
        if (other.empty()) status_.notify("No header or source found for " + std::string(base_name(path)));
        else if (remember_place(), !docs_.open_file(other, false)) status_.notify("Cannot open " + other);
    });
}

void LspFeature::lsp_switch_header() {
    Assist& a = *assist_;
    const std::string& path = docs_.front_doc()->ed.path;
    if (path.empty()) return status_.notify("This file has no name yet");
    if (lsp_->ready() && lsp_doc_ == docs_.front_doc() && lsp_->can_switch()) {  // (clangd knows, from what includes what)
        a.switch_pending = true;
        lsp_->switch_header();
        return;
    }
    other_half_open(path);
}

// Why there are no symbols: in Go to file's list, where "@" or "#" asked
// for them there; else as a message.
void LspFeature::say_none(const std::string& why) {
    if (!input_.find_none(why)) status_.notify(why);
}

void LspFeature::outline_show(std::vector<LspSymbol> symbols, u64 pick) {
    if (code_.outline_docked()) return code_.right_outline_take(std::move(symbols), false);  // (asked for the docked Outline)
    Assist& a = *assist_;
    a.outline_rows = std::move(symbols);
    const std::vector<LspSymbol>& all = a.outline_rows;
    const bool any = !all.empty();
    if (filter_.on() && any) {  // (the filter's: those it keeps, and what they are in)
        const std::vector<u8> kept = symbols_kept(filter_, all, visibility_of(*docs_.front_doc(), all));
        size_t n = 0;
        for (size_t i = 0; i < kept.size(); ++i)
            if (kept[i]) {
                if (n != i) a.outline_rows[n] = std::move(a.outline_rows[i]);
                ++n;
            }
        a.outline_rows.resize(n);
    }
    {
        if (all.empty()) {
            say_none(any ? "The outline's filter (" + filter_words(filter_) + ") keeps no symbol of this file" : "No symbols in " + std::string(base_name(docs_.front_doc()->ed.path)));
        } else {
            // Each with its kind and the server's detail, indented as nested;
            // the one the cursor is in chosen to start with.
            std::vector<std::string> items;
            size_t at = 0;
            const u64 cur = docs_.front_doc()->ed.cursor();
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
            const double back_y = frame_.front_target_y();
            status_.find_preview_item("Outline of " + std::string(base_name(docs_.front_doc()->ed.path)) + (filter_.on() ? " (" + filter_words(filter_) + ")" : ""), std::move(items), at,
                              [this](int i) {  // (the view follows the choice; the cursor stays until Enter)
                                  const std::vector<LspSymbol>& list = assist_->outline_rows;
                                  if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
                                  const Editor& ed = docs_.front_doc()->ed;
                                  const u64 line = ed.buf.line_of(std::min(list[static_cast<size_t>(i)].offset, ed.buf.size()));
                                  const double ch = frame_.text_ch(), vh = frame_.view_h();
                                  frame_.front_target_y_set(std::clamp(static_cast<double>(frame_.row_of_line(line)) * ch - vh / 3, 0.0, std::max(0.0, frame_.max_scroll_y())));
                                  status_.redraw();
                              },
                              [this](int i) {
                                  const std::vector<LspSymbol>& list = assist_->outline_rows;
                                  if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
                                  remember_place();
                                  docs_.front_doc()->ed.move_to(std::min(list[static_cast<size_t>(i)].offset, docs_.front_doc()->ed.buf.size()), false);
                                  docs_.cursor_shown();
                              },
                              [this, back_off, back_y] {
                                  docs_.front_doc()->ed.move_to(std::min(back_off, docs_.front_doc()->ed.buf.size()), false);
                                  frame_.front_target_y_set(back_y);
                                  status_.redraw();
                              });
        }
    }
}

// ---------------------------------------------------------------- the outline's filter

std::vector<u8> LspFeature::visibility_of(const Doc& d, const std::vector<LspSymbol>& syms) const {
    const std::string lang = docs_.doc_language(d);
    if (!visibility_known(lang) || d.ed.buf.size() > (32u << 20)) return {};
    return symbol_visibility(lang, d.ed.buf.text(0, d.ed.buf.size()), syms);
}

void LspFeature::outline_filter_set(const SymbolFilter& f) {
    if (f == filter_) return;
    filter_ = f;
    status_.redraw();
}

// "Filter the outline by kind and visibility": each kind and each
// visibility with a tick, turned on or off by Enter (the list stays) or by
// Right and Left; the last row shows everything again.
void LspFeature::outline_filter_choose(size_t at) {
    struct Row {
        const char* name;
        u8 group, vis;
    };
    static constexpr Row kRows[] = {
        {"Types", kGroupTypes, 0},   {"Functions and methods", kGroupFunctions, 0}, {"Variables, fields and constants", kGroupVariables, 0},
        {"Other kinds", kGroupOther, 0}, {"Public", 0, kVisPublic}, {"Protected (and a package's own)", 0, kVisProtected}, {"Private", 0, kVisPrivate},
    };
    auto rows = [this] {
        std::vector<std::string> out;
        for (const Row& r : kRows) out.push_back(std::string((r.group ? filter_.groups & r.group : filter_.vis & r.vis) ? "\xE2\x9C\x93 " : "\xE2\x98\x90 ") + r.name);
        out.push_back("Show everything");
        return out;
    };
    auto turn = [this](int i) {
        SymbolFilter f = filter_;
        if (i < 0) return;
        if (static_cast<size_t>(i) >= std::size(kRows)) f = {};
        else f.groups ^= kRows[i].group, f.vis ^= kRows[i].vis;
        outline_filter_set(f);
    };
    status_.choose("Filter the outline", rows(), [this, turn](int i) {
        if (i < 0) return;
        turn(i);
        if (static_cast<size_t>(i) < std::size(kRows)) outline_filter_choose(static_cast<size_t>(i));  // (more to turn on or off; Esc is done)
    });
    if (at) input_.find_set_rows(rows(), at);
}

void LspFeature::lsp_outline_dock() {
    assist_->outline_dock = true;
    lsp_->outline();
}

void LspFeature::lsp_outline() {
    Assist& a = *assist_;
    if (!lsp_->ready() || lsp_doc_ != docs_.front_doc() || !lsp_->can_outline()) {
        // No server that gives one: the definitions the syntax tree has (a Markdown file's headings).
        if (hdl_tools_.fpga_outline() || pages_.markdown_outline() || board_.ldscript_outline()) return;
        Doc& d = *docs_.front_doc();
        SyntaxStructure all;
        if (d.syntax.active() && d.syntax.ask_all(d.ed.buf, &all)) {
            lsp_close(kPopAll);
            outline_show(tree_symbols(d, all), ~0ull);
        } else if (server_text(d)) {
            say_none(lsp_->ready() && lsp_doc_ == docs_.front_doc() ? lsp_->server_name() + " gives no outline" : why_none(d));
        } else {
            (void)input_.find_none("This tab has no symbols");
        }
        return;
    }
    lsp_close(kPopAll);
    a.outline_pending = true;
    a.outline_typed = input_.find_sigil() == '@';
    lsp_->outline();
}

// A document's definitions as the syntax tree has them, as a server's
// symbols would be.
std::vector<LspSymbol> LspFeature::tree_symbols(const Doc& d, const SyntaxStructure& s) {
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
        y.first_line = static_cast<u32>(d.ed.buf.line_of(std::min(sc.start, d.ed.buf.size())));
        y.last_line = static_cast<u32>(d.ed.buf.line_of(std::min(std::max(sc.end, sc.start + 1) - 1, d.ed.buf.size())));
        out.push_back(std::move(y));
    }
    return out;
}

// The uses of the name at a place asked for, in the text as it is.
void LspFeature::uses_ask(u64 at) {
    Assist& a = *assist_;
    a.uses_ask_doc = docs_.front_doc()->id;
    a.uses_ask_rev = docs_.front_doc()->ed.revision();
    lsp_->highlight(at);
}

// The server's answer: the uses to mark (lsp.highlight_uses), and what each
// does with the name, as the server says, else as its line reads.
void LspFeature::uses_take() {
    Assist& a = *assist_;
    std::vector<LspUse> found = lsp_->highlights();
    std::ranges::sort(found, {}, &LspUse::start);
    a.uses.clear();
    if (workspace_.config().lsp_uses)
        for (const LspUse& u : found) a.uses.emplace_back(u.start, u.end);
    a.uses_doc = a.uses_ask_doc;  // (an answer to text since changed is never shown)
    a.uses_rev = a.uses_ask_rev;
    a.uses_of.clear();
    a.found_doc = a.uses_ask_doc;
    a.found_rev = a.uses_ask_rev;
    const Doc& d = *docs_.front_doc();
    if (d.id != a.found_doc || d.ed.revision() != a.found_rev) {
        a.go_by = 0;
        return;
    }
    for (const LspUse& u : found) {
        NameUse n{u.start, u.end, u.kind == 3, u.kind == 2};
        if (u.kind == 1) {  // (not said: clangd's for a declaration, a call, an argument by reference; some servers' for every one)
            const u64 line = d.ed.buf.line_of(u.start), ls = d.ed.buf.line_start(line);
            const std::string text = d.ed.buf.text(ls, std::min<u64>(d.ed.line_end(line) - ls, 4096));
            const NameUseKind k = use_kind(text, u.start - ls, u.end - ls);
            n.write = k == NameUseKind::kWrite;
            n.read = k == NameUseKind::kRead || k == NameUseKind::kCall;
        }
        a.uses_of.push_back(n);
    }
    a.uses_of = uses_of_name(std::move(a.uses_of), d.ed.cursor(), [&](u64 from, u64 to) { return d.ed.buf.text(from, to - from); });
    if (a.go_by && a.go_doc == d.id && a.go_rev == d.ed.revision() && a.go_cur == d.ed.cursor()) use_step_to();
    a.go_by = 0;
}

// "Go to the next read of this name" and the rest: from the cursor, round
// the ends of the file; asked of the server where the uses it found last
// are not of this name in this text.
void LspFeature::use_go(bool write, int by) {
    Assist& a = *assist_;
    Doc& d = *docs_.front_doc();
    if (!lsp_->ready() || lsp_doc_ != &d || !lsp_->can_highlight()) {
        if (server_text(d)) status_.notify(lsp_->ready() && lsp_doc_ == &d ? lsp_->server_name() + " does not say where a name is read and written" : why_none(d));
        else status_.notify("This tab has no names to go through");
        return;
    }
    const u64 cur = d.ed.cursor();
    a.go_by = by, a.go_write = write;
    a.go_doc = d.id, a.go_rev = d.ed.revision(), a.go_cur = cur;
    if (a.found_doc == d.id && a.found_rev == d.ed.revision() && std::ranges::any_of(a.uses_of, [&](const NameUse& u) { return cur >= u.start && cur <= u.end; })) {
        use_step_to();
        a.go_by = 0;
        return;
    }
    uses_ask(cur);
}

void LspFeature::use_step_to() {
    Assist& a = *assist_;
    Editor& ed = docs_.front_doc()->ed;
    const char* const what = a.go_write ? "write" : "read";
    if (a.uses_of.empty()) return status_.notify("No name here");
    const UseStep s = use_step(a.uses_of, ed.cursor(), a.go_write, a.go_by);
    const std::string name = ed.buf.text(a.uses_of[0].start, std::min<u64>(a.uses_of[0].end - a.uses_of[0].start, 80));
    if (s.at < 0) return status_.notify("Nothing " + std::string(a.go_write ? "writes " : "reads ") + name + " in this file");
    if (s.only) return status_.notify("The only " + std::string(what) + " of " + name + " in this file");
    remember_place();
    ed.move_to(a.uses_of[static_cast<size_t>(s.at)].start, false);
    docs_.cursor_shown();
    status_.redraw();
    status_.notify((a.go_write ? "Write " : "Read ") + std::to_string(s.number) + " of " + std::to_string(s.count) + (s.round ? a.go_by > 0 ? ", from the top" : ", from the end" : ""));
}

// Whether the uses found are to be shown: of this text as it is, two or
// more, the cursor on one of them and nothing selected.
bool LspFeature::lsp_uses_shown() const {
    const Assist& a = *assist_;
    const Editor& ed = docs_.front_doc()->ed;
    if (a.uses.size() < 2 || a.uses_doc != docs_.front_doc()->id || a.uses_rev != ed.revision() || ed.has_selection()) return false;
    const u64 cur = ed.cursor();
    auto after = std::ranges::upper_bound(a.uses, cur, {}, &std::pair<u64, u64>::first);
    return after != a.uses.begin() && cur <= std::prev(after)->second;
}

std::string LspFeature::lsp_uses_dump() {
    Assist& a = *assist_;
    const Editor& ed = docs_.front_doc()->ed;
    if (!lsp_uses_shown()) return "uses: none";
    std::string out = "uses:";
    for (const auto& [lo, hi] : a.uses) {
        const u64 line = ed.buf.line_of(lo), start = ed.buf.line_start(line);
        out += " " + std::to_string(line + 1) + ":" + std::to_string(lo - start + 1) + "-" + std::to_string(hi - start + 1);
    }
    return out;
}

void LspFeature::lsp_find_symbols() {
    Assist& a = *assist_;
    if (!lsp_->can_find_symbols()) {
        // No server that finds them: the definitions the syntax tree has in
        // the files that are open.
        std::vector<LspSymbol> rows;
        std::vector<u64> seen;
        layout_.each_tab([&](Doc& d, bool) {
            if (std::ranges::find(seen, d.id) != seen.end()) return;
            seen.push_back(d.id);
            SyntaxStructure all;
            if (d.syntax.active() && d.syntax.ask_all(d.ed.buf, &all))
                for (LspSymbol& y : tree_symbols(d, all)) rows.push_back(std::move(y));
        });
        if (!rows.empty()) {
            lsp_close(kPopAll);
            a.symbol_rows = std::move(rows);
            a.symbols_shown_ok = false;
            std::vector<std::string> items;
            const std::string* root = workspace_.open_folder();
            for (const LspSymbol& y : a.symbol_rows) {
                std::string row = y.name;
                if (const char* k = symbol_kind_name(y.kind); *k) row += std::string("  \xC2\xB7 ") + k;
                row += "  \xC2\xB7 " + short_path(y.path, root) + ":" + std::to_string(y.line + 1);
                items.push_back(std::move(row));
            }
            status_.choose("Symbols in the open files", std::move(items), [this](int i) {
                if (i >= 0) lsp_go_symbol(static_cast<size_t>(i));
            });
            return;
        }
        if (server_text(*docs_.front_doc()))
            say_none(lsp_->ready() ? lsp_->server_name() + " does not find the project's symbols" : why_none(*docs_.front_doc()));
        else (void)input_.find_none("No language server here: open one of the project's source files first");
        return;
    }
    lsp_close(kPopAll);
    a.symbol_rows.clear();
    a.symbols_shown_ok = false;
    // "fn:" (or "type:", "var:", "macro:", "ns:") before what is typed: only
    // that kind; Option+D: those outside the project folder too, or not.
    auto ask = [this](const std::string& typed) {
        Assist& x = *assist_;
        std::string name;
        x.symbol_kinds = symbol_kinds_typed(typed, &name);
        name = fuzzy_words(name);  // (its filters are the list's)
        const std::string* top = workspace_.open_folder();
        lsp_->find_symbols(name, top ? *top : std::string());
    };
    auto footer = [this] {
        status_.find_ask_footer(std::string("fn: type: var: macro: ns: narrow by kind  \xC2\xB7  ") + key_symbols(kPrimaryMod == SDL_KMOD_GUI ? "Option+D" : "Alt+D", frame_.font()) +
                        (assist_->symbol_deps ? " leaves out other folders' symbols" : " brings in other folders' symbols"));
    };
    input_.find_live_items("Symbols in the project", ask, [this](int i) {
        if (i >= 0) lsp_go_symbol(static_cast<size_t>(i));
    });
    input_.find_filter_by([](const std::string& typed) {
        std::string name;
        symbol_kinds_typed(typed, &name);
        return name;
    });
    input_.find_on_alt([this, ask, footer](SDL_Keycode key) {
        if (key != SDLK_D) return false;
        assist_->symbol_deps = !assist_->symbol_deps;
        footer();
        ask(input_.find_typed_text());
        return true;
    });
    footer();
    a.symbols_live = true;
}

void LspFeature::lsp_go_symbol(size_t i) {
    Assist& a = *assist_;
    if (i >= a.symbol_rows.size()) return;
    const LspSymbol y = a.symbol_rows[i];
    const u64 key = lsp_->key_of(y.path);
    Pane* where = nullptr;
    size_t at = 0;
    remember_place();
    if (key && layout_.tab_find(key, &where, &at)) {
        layout_.tab_focus_at(where, at);
        docs_.front_doc()->ed.move_to(Lsp::offset_at(docs_.front_doc()->ed.buf, y.line, y.character, y.utf16), false);
        docs_.cursor_shown();
    } else if (docs_.go_to(y.path, y.line + 1, 1)) {
        // (Its column is as the server counts: worked out against the text,
        // once it is here.)
        Doc& d = *docs_.front_doc();
        if (d.loading) {
            d.goto_col = y.character;
            d.goto_utf16 = y.utf16;
        } else {
            d.ed.move_to(Lsp::offset_at(d.ed.buf, y.line, y.character, y.utf16), false);
            docs_.cursor_shown();
        }
    }
}

void LspFeature::lsp_everywhere_ask(const std::string& typed) {
    Assist& a = *assist_;
    a.symbols_live = false;
    if (typed.empty() || !lsp_->can_find_symbols()) {
        a.symbol_rows.clear();
        a.symbols_shown_ok = false;
        return;
    }
    const std::string* top = workspace_.open_folder();
    lsp_->find_symbols(typed, top ? *top : std::string());  // (the rows there are stay, those that still match, until the answer comes)
}

const std::vector<std::pair<std::string, std::string>>& LspFeature::lsp_symbol_rows() {
    Assist& a = *assist_;
    std::vector<std::pair<std::string, std::string>>& rows = a.symbols_shown;
    if (std::exchange(a.symbols_shown_ok, true)) return rows;
    rows.clear();
    const std::string* root = workspace_.open_folder();
    for (const LspSymbol& y : a.symbol_rows) {
        std::string what = symbol_kind_name(y.kind);
        if (!y.container.empty()) what += (what.empty() ? "in " : " in ") + y.container;
        what += (what.empty() ? "" : "  \xC2\xB7 ") + short_path(y.path, root) + ":" + std::to_string(y.line + 1);
        rows.emplace_back(y.name, std::move(what));
    }
    return rows;
}

// "Organize imports" and "Fix all in file": the server's action of that
// kind for the whole file, made at once.
void LspFeature::lsp_source_action(const std::string& kind) {
    Assist& a = *assist_;
    if (!lsp_->ready() || lsp_doc_ != docs_.front_doc() || !lsp_->can_act()) {
        if (server_text(*docs_.front_doc()))
            status_.notify(lsp_->ready() ? lsp_->server_name() + " offers no actions" : why_none(*docs_.front_doc()));
        return;
    }
    lsp_close(kPopAll);
    a.actions_pending = true;
    a.actions_doc = docs_.front_doc()->id;
    a.source_kind = kind;
    a.source_quiet = a.resolving = a.resolving_quiet = a.actions_preview = false;
    a.actions_only = 0;
    lsp_->code_actions(0, docs_.front_doc()->ed.buf.size(), ~0ull, 0, {kind});
}

// Before the file in front is written: the kinds of action
// lsp.code_actions_on_save names, each made in turn (its edit; a command,
// whose edit would come after the file is written, is not run), a second
// at most for all of them.
void LspFeature::lsp_actions_on_save() {
    Assist& a = *assist_;
    if (!workspace_.config().lsp || workspace_.config().lsp_actions_on_save.empty()) return;
    Doc& d = *docs_.front_doc();
    if (!lsp_->is_open(d.id) || lsp_->has_cells(d.id)) return;  // (a note's cells are left as they are written)
    lsp_->follow(d.id);
    lsp_doc_ = &d;
    const u64 until = now_ns() + 1'000'000'000ull;
    for (const std::string& kind : workspace_.config().lsp_actions_on_save) {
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

void LspFeature::lsp_actions_only(u8 what) {
    lsp_actions();
    if (assist_->actions_pending) assist_->actions_only = what;
}

// The code actions here, the one chosen shown before it is made.
void LspFeature::lsp_actions_preview() {
    lsp_actions();
    assist_->actions_preview = assist_->actions_pending;
}

void LspFeature::lsp_rename_preview() {
    lsp_rename();
    Assist& a = *assist_;
    a.rename_preview = a.rename_pending || a.rename_checking;
}

void LspFeature::lsp_rename() {
    Assist& a = *assist_;
    a.rename_preview = false;
    if (!lsp_->ready() || !lsp_->can_rename()) {
        if (server_text(*docs_.front_doc()))
            status_.notify(lsp_->ready() ? lsp_->server_name() + " does not rename" : why_none(*docs_.front_doc()));
        return;
    }
    lsp_close(kPopAll);
    a.rename_doc = docs_.front_doc()->id;
    if (lsp_->partial() && (lsp_->can_place(Lsp::kDeclaration) || lsp_->can_place(Lsp::kDefinitions))) {  // (where it is declared and defined, first)
        const bool declared = lsp_->can_place(Lsp::kDeclaration);
        a.rename_checking = declared ? 1 : 2;
        a.places_pending = false;
        lsp_->places(docs_.front_doc()->ed.cursor(), declared ? Lsp::kDeclaration : Lsp::kDefinitions);
        return;
    }
    a.rename_pending = true;
    lsp_->prepare_rename(docs_.front_doc()->ed.cursor());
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
void LspFeature::lsp_rename_checked(const std::vector<LspPlace>& found, bool defined) {
    Assist& a = *assist_;
    if (lsp_->front() != a.rename_doc || docs_.front_doc()->id != a.rename_doc) return status_.notify("The file changed: rename again");
    const std::string* root = workspace_.open_folder();
    for (const LspPlace& p : found)
        if (!lsp_edit_doc(p.path))
            return status_.notify(std::string("Cannot rename: it is ") + (defined ? "defined" : "declared") + " in " + short_path(p.path, root) + ", which is not open, and " +
                          lsp_->partial_why());
    for (const LspPlace& p : found)
        if (sig_header(p.path))
            return status_.notify(std::string("Cannot rename: it is ") + (defined ? "defined" : "declared") + " in " + short_path(p.path, root) + ", a header that files not open may use, and " +
                          lsp_->partial_why());
    if (!defined && lsp_->can_place(Lsp::kDefinitions)) {
        a.rename_checking = 2;
        lsp_->places(docs_.front_doc()->ed.cursor(), Lsp::kDefinitions);
        return;
    }
    a.rename_pending = true;
    lsp_->prepare_rename(docs_.front_doc()->ed.cursor());
}

void LspFeature::lsp_format() {
    if (code_.format_soon(false, false)) return;  // (its language's program, where it has one, off the main thread)
    Doc& d = *docs_.front_doc();
    u64 lo = d.ed.sel_min(), hi = d.ed.sel_max();
    if (workspace_.config().modal) {
        docs_.vim_attach();
        if (!input_.vim_selected(&lo, &hi)) lo = hi = 0;
    }
    if (hi > lo) {
        const Buffer& b = d.ed.buf;
        return lsp_format_lines(b.line_of(lo), b.line_of(hi > lo ? hi - 1 : hi));
    }
    lsp_format_lines(~0ull, ~0ull);
}

// Lines l0 to l1 (both ~0: the whole file).
void LspFeature::lsp_format_lines(u64 l0, u64 l1) {
    Assist& a = *assist_;
    const bool whole = l0 == ~0ull;
    if (!lsp_->ready() || !lsp_->can_format(!whole)) {
        if (server_text(*docs_.front_doc()))
            status_.notify(lsp_->ready() ? lsp_->server_name() + " does not format" : why_none(*docs_.front_doc()));
        return;
    }
    lsp_close(kPopAll);
    const Buffer& b = docs_.front_doc()->ed.buf;
    u64 lo = 0, hi = 0;
    if (!whole) {
        l1 = std::min(std::max(l0, l1), b.line_count() - 1);
        lo = b.line_start(std::min(l0, l1));
        hi = l1 + 1 < b.line_count() ? b.line_start(l1 + 1) : b.size();
    }
    a.format_pending = true;
    a.format_quiet = false;
    a.format_lines.reset();
    if (!whole && !lsp_->can_format_range()) a.format_lines = {std::min(l0, l1), l1};
    const auto [width, spaces] = code_.format_indent();
    lsp_->format(lo, hi, whole, 0, width, spaces);
}

// Before the file in front is written: formatted, if its server formats,
// waiting a second at most for it (whatever else arrives meanwhile is taken
// in as usual).
void LspFeature::lsp_format_on_save() {
    Assist& a = *assist_;
    lsp_actions_on_save();  // (imports organized, fixes made: then formatted)
    if (code_.format_saving()) return;  // (formatted already, off the main thread: format_soon)
    code_.format_changed_set(workspace_.config().format_changed_lines);
    struct Clear {  // (whatever comes of it: the next format is of the whole file, or says itself that it is not)
        LspAccess& code;
        ~Clear() { code.format_changed_set(false); }
    } const clear{code_};
    if ((workspace_.config().format_on_save || workspace_.config().lsp_format_on_save) && code_.format_with_program()) return;  // (its language's program first)
    if (!workspace_.config().lsp || !workspace_.config().lsp_format_on_save) return;
    Doc& d = *docs_.front_doc();
    if (!lsp_->is_open(d.id) || lsp_->has_cells(d.id)) return;
    lsp_->follow(d.id);
    lsp_doc_ = &d;
    if (!lsp_->can_format(false)) return;
    a.format_pending = true;
    a.format_quiet = true;
    a.format_lines.reset();
    const auto [width, spaces] = code_.format_indent();
    lsp_->format(0, 0, true, d.id, width, spaces);
    const u64 until = now_ns() + 1'000'000'000ull;
    while (a.format_pending && now_ns() < until) {
        lsp_->wait(10);
        sync_lsp();
    }
    a.format_pending = false;
}

// What can be done about the signature at the cursor, as a list of its own.
bool LspFeature::signature_actions_offer() {
    std::vector<std::pair<std::string, std::string>> some = code_.signature_actions();
    if (some.empty()) return false;
    std::vector<std::string> titles, whats;
    for (auto& [title, what] : some) titles.push_back(std::move(title)), whats.push_back(std::move(what));
    status_.choose("Actions", std::move(titles), [this, whats](int i) {
        if (i >= 0 && static_cast<size_t>(i) < whats.size()) code_.signature_run(whats[static_cast<size_t>(i)]);
    });
    return true;
}

void LspFeature::lsp_actions() {
    Assist& a = *assist_;
    a.actions_preview = false;
    a.actions_only = 0;
    if (code_.spelling_fix()) return;  // (on a word underlined as wrong: its spelling, appspell.cpp)
    if (!lsp_->ready() || !lsp_->can_act()) {
        if (signature_actions_offer()) return;  // (blit's own, with no server)
        if (server_text(*docs_.front_doc()))
            status_.notify(lsp_->ready() ? lsp_->server_name() + " offers no actions" : why_none(*docs_.front_doc()));
        return;
    }
    lsp_close(kPopAll);
    Editor& ed = docs_.front_doc()->ed;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    if (workspace_.config().modal) {
        docs_.vim_attach();
        if (!input_.vim_selected(&lo, &hi)) lo = hi = ed.cursor();
    }
    // (The cursor on a line whose problem has a fix ("fix available"), but
    // not on the problem's own place (clang puts a missing ';' in the next
    // line's number): that problem given with the question, so its fixes
    // are offered with what can be done where the cursor is.)
    u64 also_lo = ~0ull, also_hi = 0;
    if (lo == hi && lsp_->front() == docs_.front_doc()->id) {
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
    // (One of a kind asked for before, its answer still to come: this one's is not that.)
    a.source_kind.clear();
    a.source_quiet = a.resolving = a.resolving_quiet = false;
    a.actions_pending = true;
    a.actions_doc = docs_.front_doc()->id;
    lsp_->code_actions(lo, hi, also_lo, also_hi);
}

// The modules imported on the cursor's line of the front file that its
// server could not resolve (missing_import), each once.
std::vector<std::string> LspFeature::lsp_imports_missing() {
    std::vector<std::string> out;
    const Doc& d = *docs_.front_doc();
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
std::vector<std::string> LspFeature::lsp_headers_missing() {
    std::vector<std::string> out;
    const Doc& d = *docs_.front_doc();
    const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id);
    if (!diags) return out;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    for (const Diagnostic& x : *diags)
        if (d.ed.buf.line_of(std::min(x.start, d.ed.buf.size())) == line)
            if (std::string h = header_not_found(x.code, x.message); !h.empty() && std::ranges::find(out, h) == out.end()) out.push_back(std::move(h));
    if (!out.empty() && !board_.lib_add_here()) out.clear();
    return out;
}

// The mark in the gutter beside a line with a problem the server can fix:
// one it said so of (clangd says it of each problem), or one where Option+Enter
// found a fix.
u32 LspFeature::lsp_gutter(const Doc& d, u64 line) {
    Assist& a = *assist_;
    const std::vector<Diagnostic>* diags = lsp_->diagnostics_of(d.id);
    const bool found = d.id == a.actions_doc && !a.action_lines.empty();  // (Option+Enter's: it may find one where the server reports no problem)
    if ((!diags || diags->empty()) && !found) return 0;
    if (a.marks_doc != d.id || a.marks_gen != lsp_marks_gen_) {
        a.marks_doc = d.id;
        a.marks_gen = lsp_marks_gen_;
        std::vector<u64> lines;
        for (const Diagnostic& x : diags ? *diags : std::vector<Diagnostic>())
            if (x.fixes || !missing_import(x).empty()) lines.push_back(d.ed.buf.line_of(std::min(x.start, d.ed.buf.size())));  // (an import not resolved: blit's own fix)
        if (found)
            for (const u64 l : a.action_lines) lines.push_back(l);
        std::sort(lines.begin(), lines.end());
        lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
        a.fix_lines = std::move(lines);
    }
    if (!std::binary_search(a.fix_lines.begin(), a.fix_lines.end(), line)) return 0;
    const char32_t bulb = frame_.font().has(0xF0335) ? 0xF0335 : 0x2022;  // (a Nerd Font's light bulb, else a dot)
    return (frame_.font().glyph(bulb) & (Font::kWide - 1)) | (kInkDiagnostic + 1) << kCellInkShift;
}

// (Tests.) The view in front's inlay hints as they are put in ("line:col
// label"), and the servers' colours laid over tree-sitter's ("text=capture",
// or with `colours` "text=capture#rrggbb").
std::string LspFeature::lsp_extras_dump(bool colours) {
    const Assist::Extras& x = assist_->extras[frame_.front_split().view];
    std::string out = "hints:";
    for (size_t i = 0; i < x.notes.size() && i < x.labels.size(); ++i)
        out += " " + std::to_string(x.notes[i].line + 1) + ":" + std::to_string(x.notes[i].col + 1) + "[" + x.labels[i] + "]";
    out += " | colours:";
    const Highlights& m = x.merged;
    if (x.doc == docs_.front_doc()->id)
        for (size_t i = 0; i < m.size(); ++i) {
            if (m.style[i] < x.styles || m.style[i] - x.styles >= x.made.size()) continue;
            const u64 a = m.at(i), b = i + 1 < m.size() ? m.at(i + 1) : m.end;
            out += " " + docs_.front_doc()->ed.buf.text(a, std::min<u64>(b - a, 40)) + "=" + x.made[m.style[i] - x.styles];
            if (colours) {
                const float* c = frame_.frame_theme().palette[(x.lut[m.style[i]] >> kCellInkShift) & 31];
                char hex[8];
                std::snprintf(hex, sizeof hex, "#%02x%02x%02x", static_cast<int>(c[0] * 255 + 0.5f), static_cast<int>(c[1] * 255 + 0.5f), static_cast<int>(c[2] * 255 + 0.5f));
                out += hex;
            }
        }
    return out;
}

std::string LspFeature::tags_dump() {
    const std::string& said = assist_->extras[frame_.front_split().view].tag_said;
    return said.empty() ? "no tags" : said;
}

std::string LspFeature::signature_dump(bool rows) {
    if (!assist_->sig_open) return "no signature";
    if (rows) {
        std::string all;
        for (const std::string& row : assist_->sig_rows) all += (all.empty() ? "" : " / ") + row;
        return all;
    }
    const SignatureInfo& s = assist_->own_sig.empty() ? lsp_->signature_info() : assist_->own_sig;
    std::string out = s.label;
    if (s.param_end > s.param_start && s.param_end <= out.size()) out = out.substr(0, s.param_start) + "[" + out.substr(s.param_start, s.param_end - s.param_start) + "]" + out.substr(s.param_end);
    return out + " " + std::to_string(s.index + 1) + "/" + std::to_string(s.count);
}

std::string LspFeature::completion_dump() {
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

std::string LspFeature::lsp_dump() {
    std::string out = lsp_->servers_dump() + " |";
    for (Doc* d : docs_.open_docs()) {
            if (d->ed.path.empty()) continue;
            const size_t slash = d->ed.path.rfind('/');
            out += " " + d->ed.path.substr(slash == std::string::npos ? 0 : slash + 1) + (lsp_->is_open(d->id) ? "+" : "-");
        }
    const std::vector<Diagnostic>* front = lsp_->diagnostics_of(docs_.front_doc()->id);
    out += " | front " + std::string(lsp_doc_ == docs_.front_doc() ? "followed" : "not followed") + " " + std::to_string(front ? front->size() : 0);
    return out;
}

// The hover box as last laid out: its rows, its top and bottom, and the
// window's height; or none.
bool LspFeature::hover_waits() const { return assist_ && (assist_->hover_bits || assist_->hover_array); }

std::string LspFeature::hover_dump(bool text) {
    const Assist& a = *assist_;
    if (!a.hover_open || a.hover_rect.h <= 0) return "no hover";
    if (text) {
        std::string out;
        bool drawn = false;
        for (const Line& l : a.hover_lines) {
            if (l.picture && std::exchange(drawn, true)) continue;
            out += (out.empty() ? "" : " / ") + (l.picture ? "math: " + a.hover_math.said + " " + std::to_string(a.hover_math.cols) + "x" + std::to_string(a.hover_math.rows) : l.text);
        }
        return out;
    }
    return "hover " + std::to_string(a.hover_box.rows) + " rows, " + std::to_string(a.hover_rect.y) + " to " + std::to_string(a.hover_rect.y + a.hover_rect.h) + " of " +
           std::to_string(frame_.window_h());
}

// Where a row of the box is in the window (a script's click on it).
bool LspFeature::hover_row(int row, float* x, float* y) const {
    const Assist& a = *assist_;
    if (!a.hover_open || a.hover_rect.h <= 0 || row < 0 || static_cast<u32>(row) >= a.hover_box.rows) return false;
    const int ch = frame_.font().cell_h();
    *x = static_cast<float>(a.hover_rect.x + a.hover_rect.w / 2) / frame_.density();
    *y = static_cast<float>(a.hover_rect.y + a.hover_pad + row * ch + ch / 2) / frame_.density();
    return true;
}

// ---------------------------------------------------------------- completion

// The list completions are chosen from: the server's, or the one made here.
const std::vector<CompletionItem>& LspFeature::comp_items() const {
    Assist& a = *assist_;
    const std::vector<CompletionItem>& base = a.own ? a.own_items : lsp_->completions();
    const bool kernel = !a.kernel_items.empty() && a.kernel_anchor == a.comp_anchor, plugins = !a.script_items.empty() && a.script_anchor == a.comp_anchor;
    const bool postfix = !a.postfix_items.empty() && a.postfix_anchor == a.comp_anchor;
    if (!kernel && !plugins && !postfix) return base;
    const u64 base_serial = a.own ? a.own_serial : lsp_->completions_serial(), extra_serial = ((kernel ? a.kernel_serial : 0) * 1000003 + (plugins ? a.script_serial + 1 : 0)) * 1000003 + (postfix ? a.postfix_serial + 1 : 0);
    if (a.merged_base != base_serial || a.merged_kernel != extra_serial) {
        // (A server's own first, then the plugins', then the kernel's; where
        // there is no server, the kernel's and the plugins' before the files' words.)
        static const std::vector<CompletionItem> none;
        const std::vector<CompletionItem>& kern = kernel ? a.kernel_items : none;
        const std::vector<CompletionItem>& plug = plugins ? a.script_items : none;
        const std::vector<CompletionItem>* order[3] = {&base, &plug, &kern};
        if (a.own) order[0] = &kern, order[1] = &plug, order[2] = &base;
        // (The postfix templates: after a server's, but those it has itself;
        // before the files' words, but those that may be a member.)
        const std::span<const CompletionItem> post = postfix ? std::span<const CompletionItem>(a.postfix_items) : std::span<const CompletionItem>();
        const size_t first = a.own ? post.size() - std::min(post.size(), a.postfix_members) : 0;
        a.merged.clear();
        std::unordered_set<std::string> seen;
        for (const std::vector<CompletionItem>* list : order) {
            if (list == &base && a.own)
                for (const CompletionItem& it : post.first(first)) seen.insert(it.label), a.merged.push_back(it);
            for (const CompletionItem& it : *list)
                if (seen.insert(it.label).second || (list == &base && !a.own)) a.merged.push_back(it);  // (a server's all kept, in its places: resolve_completion goes by them)
        }
        for (const CompletionItem& it : post.subspan(first))
            if (a.own || std::ranges::none_of(base, [&](const CompletionItem& x) { return postfix_same(it.label, it.also, x.label, x.kind); })) a.merged.push_back(it);
        a.merged_base = base_serial, a.merged_kernel = extra_serial;
        ++a.merged_serial;
    }
    return a.merged;
}
u64 LspFeature::comp_items_serial() const {
    const Assist& a = *assist_;
    if ((a.kernel_items.empty() || a.kernel_anchor != a.comp_anchor) && (a.script_items.empty() || a.script_anchor != a.comp_anchor) &&
        (a.postfix_items.empty() || a.postfix_anchor != a.comp_anchor))
        return a.own ? a.own_serial : lsp_->completions_serial();
    comp_items();
    return a.merged_serial;
}

// A notebook's kernel's completions for the word that starts at `anchor`:
// shown with the rest, the list opened if it was not (the server had
// none, or has not answered yet).
void LspFeature::comp_kernel(u64 anchor, std::vector<CompletionItem> items) {
    Assist& a = *assist_;
    if (anchor != a.comp_anchor || docs_.front_doc()->ed.cursor() < anchor) return;
    a.kernel_items = std::move(items);
    a.kernel_anchor = anchor;
    ++a.kernel_serial;
    if (!filter_completions() && !a.comp_pending) lsp_close(kPopCompletion);
    status_.redraw();
}

void LspFeature::comp_script(u64 doc, u64 anchor, const std::string& source, std::vector<CompletionItem> items) {
    Assist& a = *assist_;
    if (docs_.front_doc()->id != doc || anchor != a.comp_anchor || docs_.front_doc()->ed.cursor() < anchor) return;
    if (a.script_anchor != anchor) a.script_by.clear(), a.script_anchor = anchor;
    auto it = std::ranges::find_if(a.script_by, [&](const auto& x) { return x.first == source; });
    if (it == a.script_by.end()) a.script_by.emplace_back(source, std::move(items));
    else it->second = std::move(items);
    a.script_items.clear();
    for (const auto& [id, list] : a.script_by) a.script_items.insert(a.script_items.end(), list.begin(), list.end());
    ++a.script_serial;
    if (!filter_completions() && !a.comp_pending) lsp_close(kPopCompletion);
    status_.redraw();
}

void LspFeature::hover_script(u64 doc, u64 off, std::vector<HoverLine> lines) {
    Assist& a = *assist_;
    if (docs_.front_doc()->id != doc || a.hover_off != off || lines.empty()) return;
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
    status_.redraw();
}

// Whether the file in front completes from its words and snippets: no server
// that completes, and text one types in.
bool LspFeature::own_completion() const {
    const Doc* d = docs_.front_doc();
    if (!workspace_.config().word_completion || !d || d->read_only || d->drawn_over() || d->sch) return false;
    return !(lsp_->ready() && lsp_->can_complete() && lsp_doc_ == d);
}

// A file of a language other than prose (plain text, Markdown), or a note's cell of one.
bool LspFeature::code_file() const {
    const std::string l = docs_.code_language();
    return !l.empty() && l != "markdown" && l != "text";
}

// The words of the open files of the file's language (its own first, nearest
// the cursor first; none shorter than three letters or longer than sixty;
// the word at the cursor left out) and one's own snippets for the language.
void LspFeature::own_completions(u64 start, u64 cur) {
    Assist& a = *assist_;
    const std::string lang = docs_.code_language();
    // (Another letter of the word they were gathered for, which none of them
    // began with, say: the same words, up to 3 MB of text not read again.
    // Typing asks here; a list asked for is made afresh.)
    const Buffer& own = docs_.front_doc()->ed.buf;
    Assist::OwnFrom key{docs_.front_doc()->id, start, own.size() - (cur - start), std::hash<std::string>{}(lang), a.own_serial};
    for (const Doc* d : docs_.open_docs())
        if (d != docs_.front_doc() && !d->loading) key.others = fnv1a_step(key.others, d->id * 1000003 + d->ed.revision());
    if (a.own_typed && key == a.own_from) return;
    a.own_items.clear();
    key.serial = ++a.own_serial;
    a.own_from = key;
    board_.ldscript_completions(&a.own_items);  // (a linker script's: its regions, sections and symbols, ld's words: appemb.cpp)
    hdl_tools_.xdc_items(&a.own_items);  // (an XDC file's: the top's ports, its commands: apppins.cpp)
    code_.snippet_items(lang, &a.own_items);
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
    Editor& ed = docs_.front_doc()->ed;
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
    for (Doc* d : docs_.open_docs()) {  // (the other open files of its language: a megabyte of each)
        if (d == docs_.front_doc() || d->loading || (docs_.doc_language(*d) != lang && docs_.doc_language(*d) != docs_.front_language())) continue;
        std::vector<std::pair<u64, std::string>> theirs;
        add_words(d->ed.buf, 0, std::min<u64>(d->ed.buf.size(), span), &theirs);
        const std::string name = d->ed.path.substr(d->ed.path.find_last_of('/') + 1);
        for (const auto& [at, w] : theirs) take(w, name.c_str());
    }
}

// The names that go with a [[link]] being typed in a note (or in SQL, with
// what is typed: its database's tables and columns), listed as they
// come from the notes (any text goes in a name: not only a word's letters);
// the list shut where the cursor has left the link.
bool LspFeature::note_completion(bool ask) {
    Assist& a = *assist_;
    const bool on = a.comp_open && a.note_names;
    if (!ask && !on && !workspace_.config().lsp_completion) return false;
    std::vector<CompletionItem> items;
    u64 from = 0;
    u32 tail = 0;
    const bool note = code_.note_names(!on, &from, &tail, &items);
    const bool server = lsp_->ready() && lsp_->can_complete() && lsp_doc_ == docs_.front_doc() && !code_.sql_cell();  // (one that completes SQL: its own)
    const bool argument = !note && code_.matlab_names(ask, &from, &tail, &items);  // (a MATLAB call's: its function says which, a server or not)
    if (!note && !argument && (server || !code_.sql_names(ask, &from, &tail, &items))) {
        if (on) lsp_close(kPopCompletion), status_.redraw();
        return false;
    }
    const bool asked = note || ask || (on && a.asked);
    lsp_close(kPopCompletion | kPopHover);
    a.kernel_items.clear();
    a.kernel_anchor = ~0ull;
    a.script_by.clear();
    a.script_items.clear();
    a.script_anchor = ~0ull;
    a.postfix_items.clear();
    a.own_items = std::move(items);
    ++a.own_serial;
    a.own = a.note_names = true;
    a.asked = asked;  // (Return takes the first)
    a.comp_anchor = a.comp_from = from;
    a.comp_prefix = docs_.front_doc()->ed.buf.text(from, docs_.front_doc()->ed.cursor() - from);
    a.comp_trigger = 0;
    a.comp_pending = false;
    a.shown.clear();
    for (u32 i = 0; i < a.own_items.size(); ++i) a.shown.push_back({i, 0});
    a.comp_serial = comp_items_serial();
    a.sel = a.top = 0;
    a.moved = false;
    a.comp_open = !a.shown.empty();
    status_.redraw();
    return true;
}

// The postfix templates that go with what is before the word at `start`.
void LspFeature::postfix_ask(u64 start) {
    Assist& a = *assist_;
    code_.postfix_items(start, &a.postfix_items, &a.postfix_members);
    a.postfix_anchor = start;
    ++a.postfix_serial;
}

void LspFeature::request_completion(char trigger, bool again) {
    Assist& a = *assist_;
    if (!again && note_completion(true)) return;
    a.note_names = false;
    if (!again) {  // (asked again, the list on show stays, and what is in it)
        a.kernel_items.clear();
        a.kernel_anchor = ~0ull;
        a.script_by.clear();
        a.script_items.clear();
        a.script_anchor = ~0ull;
    }
    if (own_completion()) {  // (no server completes this file: its words and snippets)
        const u64 cur = docs_.front_doc()->ed.cursor();
        u64 start = cur;
        char b;
        while (start > 0 && cur - start < 200 && docs_.front_doc()->ed.buf.read(start - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --start;
        a.comp_anchor = start;
        a.comp_trigger = 0;
        a.comp_pending = false;
        a.own = true;
        own_completions(start, cur);
        postfix_ask(start);
        if (!filter_completions()) lsp_close(kPopCompletion);
        notebooks_.notebook_complete_ask(start);  // (a notebook's: its kernel's too)
        code_.script_complete_ask(start);  // (and the plugins')
        status_.redraw();
        return;
    }
    if (!lsp_->can_complete()) return;
    a.own = false;
    const u64 cur = docs_.front_doc()->ed.cursor();
    u64 start = cur;
    if (!trigger) {
        char b;
        while (start > 0 && cur - start < 200 && docs_.front_doc()->ed.buf.read(start - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --start;
    }
    // (Asked again for a list the server said was incomplete: the list on
    // show stays until the fuller one comes, its anchor and trigger kept.)
    if (!again || !a.comp_open) {
        a.comp_anchor = start;
        a.comp_trigger = trigger;
        a.comp_open = false;
    }
    a.comp_pending = true;
    if (!again) postfix_ask(start);
    lsp_->complete(cur, again ? a.comp_trigger : trigger, again);
    notebooks_.notebook_complete_ask(start);  // (a notebook's: its kernel's too)
    code_.script_complete_ask(start);  // (and the plugins')
}

// Narrows the list to what matches the word typed so far. False if the
// list has nothing left to offer (or the cursor has left the word).
bool LspFeature::filter_completions() {
    Assist& a = *assist_;
    const u64 cur = docs_.front_doc()->ed.cursor();
    const u64 was = a.comp_serial;
    a.comp_serial = ~0ull;  // (until `shown` is made again below)
    if (cur < a.comp_anchor || cur - a.comp_anchor > 200) return false;
    const std::string prefix = docs_.front_doc()->ed.buf.text(a.comp_anchor, cur - a.comp_anchor);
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
    // After a dot (where the postfix templates are), what a kernel or a
    // plugin knows the value has comes before them and the files' words.
    const bool dotted = !a.postfix_items.empty() && a.postfix_anchor == a.comp_anchor;
    const auto guess = [dotted](const CompletionItem& it) { return dotted && (it.postfix || it.kind == 1); };
    if (!prefix.empty())
        std::sort(a.shown.begin(), a.shown.end(), [&](const Assist::Shown& x, const Assist::Shown& y) {
            const int cx = lsp_match_class(x.score), cy = lsp_match_class(y.score);
            if (cx != cy) return cx > cy;
            const CompletionItem &ix = items[x.item], &iy = items[y.item];
            if (ix.preselect != iy.preselect) return ix.preselect;
            if (ix.sorted != iy.sorted) return ix.sorted;  // (a server's ranked items before the words of the open files)
            if (guess(ix) != guess(iy)) return guess(iy);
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
bool LspFeature::completion_is_typed() {
    Assist& a = *assist_;
    if (!a.comp_open || a.sel >= a.shown.size()) return false;
    const CompletionItem& item = comp_items()[a.shown[a.sel].item];
    if (!item.extra.empty() || item.replace_tail) return false;
    const Editor& ed = docs_.front_doc()->ed;
    const u64 cur = ed.cursor();
    u64 from = item.replace_from != ~0ull ? std::min(item.replace_from, cur) : a.comp_anchor;
    if (from > cur) from = cur;
    if (cur - from != item.insert.size() || item.insert.empty()) return false;
    if (item.snippet && item.insert.find_first_of("$\\") != std::string::npos) return false;
    return ed.buf.text(from, cur - from) == item.insert;
}

void LspFeature::accept_completion() {
    Assist& a = *assist_;
    if (!a.comp_open || a.sel >= a.shown.size()) return;
    const CompletionItem item = comp_items()[a.shown[a.sel].item];  // a copy: the edit below invalidates the list
    lsp_close(kPopCompletion);
    Editor& ed = docs_.front_doc()->ed;
    const u64 cur = ed.cursor();
    u64 from = item.replace_from != ~0ull ? std::min(item.replace_from, cur) : a.comp_anchor;
    if (from > cur) from = cur;
    // (and what of the line after the cursor its edit covers: the rest of a word, a closing quote)
    const u64 to = item.replace_tail ? std::min<u64>(cur + item.replace_tail, ed.line_end(ed.buf.line_of(cur))) : cur;
    // Edits elsewhere (an import, say), last first so earlier ones stay put: by how many bytes they moved what is after them.
    const auto elsewhere = [&] {
        std::vector<CompletionItem::Extra> extra = item.extra;
        edits_in_order(&extra);
        std::ranges::reverse(extra);
        u64 moved = 0;
        for (const CompletionItem::Extra& x : extra) {
            if (x.end > from || x.start > x.end) continue;  // not safely before what was just typed
            ed.replace(x.start, x.end, x.text);
            moved += x.text.size() - (x.end - x.start);
        }
        return moved;
    };
    if (item.snippet || ed.multi()) {  // with its tab stops, or at every caret: the edits elsewhere first (all before it), then it
        const bool several = ed.multi();
        if (several) ed.begin_group(cur);
        const u64 moved = elsewhere();
        ed.move_to(cur + moved, false);
        if (item.snippet) {
            docs_.snippet(item.insert, from + moved, to + moved, {}, item.own);
        } else {
            const std::string before = ed.buf.text(from + moved, cur - from), after = ed.buf.text(cur + moved, to - cur);
            ed.each_caret([&] {
                const auto [start, end] = ed.same_around(before, after);
                ed.replace(start, end, item.insert);
            });
        }
        if (several) ed.end_group();
        if (item.snippet) return;
    } else {
        ed.replace(from, to, item.insert);
        if (!item.extra.empty()) {
            const u64 end = ed.cursor();
            ed.move_to(end + elsewhere(), false);
        }
    }
    docs_.cursor_shown();
    own_signature(0);
    if (a.note_names && item.insert.ends_with('=')) note_completion(false);  // (an argument's name: its values next)
}

// ---------------------------------------------------------------- hover

// Opens the popup for the text at `off`: the problems reported there right
// away, and the server's description when it arrives.
// A peripheral's register (PERIPH->REG) at `off` while a board is stopped:
// what its SVD says, and its value now, first in the hover (as it comes).
bool LspFeature::periph_hover(u64 off, bool ask) {
    {
        const Buffer& tb = docs_.front_doc()->ed.buf;
        const u64 line = tb.line_of(off), start = tb.line_start(line);
        // (The line around it: of a very long one, the thousand bytes either side.)
        const u64 end = docs_.front_doc()->ed.line_end(line), from = off - start > 1000 ? off - 1000 : start;
        const std::string text = tb.text(from, std::min<u64>(end - std::min(from, end), 2000));
        const size_t at = static_cast<size_t>(off - from);
        if (at > text.size()) return false;  // (past the line's end)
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
        // (Else named another way: a macro, an offset from a base, Rust's.)
        if ((periph.empty() || reg.empty() || !debug_.debug_periph_hover(periph, reg, {})) && !debug_.register_at(*docs_.front_doc(), line, static_cast<size_t>(off - start), &periph, &reg)) return false;
        if (!ask) return debug_.debug_periph_hover(periph, reg, {});
        return debug_.debug_periph_hover(periph, reg, [this, asked = assist_->hover_serial](std::vector<std::string> said) {
                Assist& h = *assist_;
                if (h.hover_serial != asked || said.empty()) return;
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
                status_.redraw();
            });
    }
}

// The bits of an HDL source's slice or concatenation (apphdlbits.cpp), above
// what else the hover says.
void LspFeature::bits_said(u64 off, const std::vector<BitsLine>& said) {
    Assist& h = *assist_;
    if (h.hover_off != off || !std::exchange(h.hover_bits, false) || said.empty()) return;
    std::vector<Line> lines;
    for (const BitsLine& s : said) {
        Line l;
        l.text = s.text;
        if (s.kind == BitsLine::Kind::kTitle) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
        if (s.kind == BitsLine::Kind::kMuted) l.ink = kInkMuted;
        if (s.kind == BitsLine::Kind::kMark) l.ink = ink::kAccent.ink;
        l.mark0 = s.from, l.mark1 = s.to, l.mark_ink = ink::kStrong.ink, l.mark_style = ink::kStrong.style;
        lines.push_back(std::move(l));
    }
    if (!h.hover_lines.empty()) lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
    h.hover_lines.insert(h.hover_lines.begin(), lines.begin(), lines.end());
    h.hover_open = true;
    status_.redraw();
}

bool LspFeature::array_hover(u64 off, const std::string& expr, const std::function<void()>& none) {
    return notebooks_.nb_python(docs_.front_doc()->ed.buf.line_of(off), py_arrays_source(), py_array_ask_look(expr), [this, off, expr, none](bool ok, const std::string& said) {
        Assist& h = *assist_;
        if (h.hover_off != off || !std::exchange(h.hover_array, false)) return;  // (put away since)
        const std::vector<ArrayRow> rows = ok ? py_array_rows(expr, said) : std::vector<ArrayRow>();
        if (rows.empty()) {
            if (none) none();
            else if (h.hover_at_cursor && !h.hover_open && !h.hover_pending && docs_.front_doc()->ed.cursor() == off) pages_.docs_lookup(off);  // (as when the server has nothing to say)
            return;
        }
        h.hover_lines.erase(h.hover_lines.begin(), h.hover_lines.begin() + static_cast<std::ptrdiff_t>(std::min(std::exchange(h.hover_value, 0), h.hover_lines.size())));
        h.hover_drawn = true;
        std::vector<Line> lines;
        for (const ArrayRow& r : rows) {
            Line l;
            l.text = r.text;
            for (const ArrayRow::Run& run : r.runs) {
                static constexpr Ink kInks[] = {ink::kText, ink::kMuted, ink::kHeading, ink::kAccent, ink::kError};  // (ArrayRow::Kind's)
                l.runs.push_back({run.end, kInks[run.kind].ink, kInks[run.kind].style});
            }
            lines.push_back(std::move(l));
        }
        if (!h.hover_lines.empty()) lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        h.hover_lines.insert(h.hover_lines.begin(), lines.begin(), lines.end());
        h.hover_open = true;
        status_.redraw();
    });
}

void LspFeature::show_hover(u64 off, bool at_cursor) {
    Assist& a = *assist_;
    ++a.hover_serial;
    if (!at_cursor) cell_look(off);
    ValueHover decoded = code_.value_hover(off, !at_cursor);  // (a number, Base64 or a JWT: decoded; a colour)
    // Math in Markdown: it drawn, no taller than the rows a hover has.
    const bool math = code_.math_at(off, std::clamp(static_cast<u32>(frame_.window_w() / frame_.font().cell_w()), 20u, kInfoCols + 4) - 4, kHoverRows - 4, &a.hover_math);
    if (!math) a.hover_math = {};
    std::vector<std::string> cited = code_.cite_hover(off);  // (a citation in Markdown: its entry)
    if (cited.empty() && !at_cursor) cited = code_.matlab_hover(off);  // (a MATLAB function's arguments; K is its help)
    const bool alone = at_cursor && !math && decoded.rows.empty() && !lsp_->ready() && server_text(*docs_.front_doc()) && !periph_hover(off, false) && !code_.script_sources(true) && board_.ldscript_hover(off).empty() && cited.empty() && !hdl_tools_.xdc_port_info(off, nullptr, nullptr) && !hdl_tools_.hdl_bits_hover(off, nullptr);  // (Vim's K, with nobody to ask; a register while a board is stopped needs none)
    auto no_one = [this, off] {
        if (!pages_.docs_lookup(off)) status_.notify(why_none(*docs_.front_doc()));  // (the word's man page or pydoc, by the file's language)
    };
    u64 w0 = off, w1 = off;
    char b;
    while (w0 > 0 && off - w0 < 200 && docs_.front_doc()->ed.buf.read(w0 - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --w0;
    while (w1 < docs_.front_doc()->ed.buf.size() && w1 - off < 200 && docs_.front_doc()->ed.buf.read(w1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) ++w1;
    const bool bits = hdl_tools_.hdl_bits_hover(off, nullptr);
    if (bits && std::ranges::all_of(docs_.front_doc()->ed.buf.text(w0, w1 - w0), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) decoded.rows.clear();  // (an HDL slice's 7 in [7:0]: a place, no value)
    a.hover_lines.clear();
    a.hover_open = a.hover_pending = a.hover_bits = a.hover_array = a.hover_drawn = false;
    a.hover_value = 0;
    if (math) {
        w0 = a.hover_math.from, w1 = a.hover_math.to;
        for (u32 r = 0; r < a.hover_math.rows; ++r) {
            Line l;
            for (u32 c = 0; c < a.hover_math.cols; ++c) l.text += "\xC2\xA0";
            l.picture = true;
            a.hover_lines.push_back(std::move(l));
        }
        if (a.hover_math.picture.empty()) {  // (as text, as in the preview, and why)
            Line said, why;
            said.text = a.hover_math.said;
            why.text = "Shown as text: " + a.hover_math.why;
            why.ink = kInkMuted;
            if (!said.text.empty()) a.hover_lines.push_back(std::move(said));
            a.hover_lines.push_back(std::move(why));
        }
    }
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
    for (size_t i = 0; i < decoded.rows.size(); ++i) {
        if (i == 0 && !a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        Line l;
        l.text = std::move(decoded.rows[i].text);
        l.form = decoded.rows[i].form;
        if (decoded.rows[i].muted) l.ink = kInkMuted;
        else if (i == 0) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
        a.hover_lines.push_back(std::move(l));
    }
    a.hover_off = off;
    // (All of a value, a token's points and dashes with it.)
    a.hover_w0 = decoded.rows.empty() ? w0 : std::min(w0, decoded.from);
    a.hover_w1 = decoded.rows.empty() ? w1 : std::max(w1, decoded.to);
    a.hover_at_cursor = at_cursor;
    if (const std::vector<std::string> ld = board_.ldscript_hover(off); !ld.empty()) {  // (a linker script's region, section or symbol: appemb.cpp)
        if (!a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        for (size_t i = 0; i < ld.size(); ++i) {
            Line l;
            l.text = ld[i];
            if (i == 0) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
            a.hover_lines.push_back(std::move(l));
        }
    }
    for (size_t i = 0; i < cited.size(); ++i) {
        if (i == 0 && !a.hover_lines.empty()) a.hover_lines.push_back({"", 0, 0, true, 0, 0, 0, 0});
        Line l;
        l.text = cited[i];
        if (i == 0) l.ink = ink::kHeading.ink, l.style = ink::kHeading.style;
        a.hover_lines.push_back(std::move(l));
    }
    if (std::vector<std::string> port; hdl_tools_.xdc_port_info(off, &port, nullptr)) {  // (a port of the top in an XDC file: its declaration, apppins.cpp)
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
    if (bits && hdl_tools_.hdl_bits_hover(off, [this, off](const std::vector<BitsLine>& said) { bits_said(off, said); })) a.hover_bits = true;
    // The name there with the members before it (p->pos.x), "" for a number.
    const std::string dotted = [&]() -> std::string {
        if (w1 <= w0) return {};
        const Buffer& tb = docs_.front_doc()->ed.buf;
        const u64 ls = tb.line_start(tb.line_of(w0));
        return expr_at(tb.text(ls, w1 - ls), w0 - ls);
    }();
    // Stopped in the debugger: the value of what it is, first, as the debugger has it now.
    if (debug_.debug_stopped() && (!alone || notebooks_.nb_python_up(docs_.front_doc()->ed.buf.line_of(off)))) {
        const std::string& expr = dotted;
        const u64 asked = a.hover_serial;
        if (!expr.empty())
            if (debug_.debug_hover_value(expr, [this, asked, expr](std::string value, std::string type) {
                    Assist& h = *assist_;
                    if (h.hover_serial != asked || h.hover_drawn) return;
                    std::vector<Line> lines;
                    for (char& ch : value)
                        if (ch == '\n' || ch == '\r') ch = ' ';
                    if (value.size() > 400) value = value.substr(0, 400) + "\xE2\x80\xA6";
                    Line l;
                    l.text = expr + " = " + value;
                    l.ink = ink::kStrong.ink, l.style = ink::kStrong.style;
                    // (the value in its kind's colour, the name bold before it)
                    const Ink vin = value_ink_in_editor(panels_.tab_looks(), value);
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
                    h.hover_value = lines.size();
                    h.hover_open = true;
                    status_.redraw();
                }))
                a.hover_pending = true;
    }
    // An array of the kernel's, or of the paused Python program's: its shape, range and a small plot.
    if (!dotted.empty() && dotted.find("->") == std::string::npos && !math && array_hover(off, dotted, alone && !a.hover_pending ? no_one : std::function<void()>())) a.hover_array = true;
    else if (alone && !a.hover_pending) return no_one();
    if (lsp_->can_hover() && w1 > w0 && !math) {
        lsp_->hover(off);
        a.hover_pending = true;
    }
    code_.script_hover_ask(off, w0, w1, !at_cursor);  // (the plugins': blit.hover)
    if (a.hover_open) status_.redraw();
}

// A second K on the place the hover is open for: what it says, in the Docs
// tab. False if it is not open there (K then shows it).
bool LspFeature::hover_to_docs() {
    Assist& a = *assist_;
    if (!a.hover_open || !a.hover_at_cursor || a.hover_off != docs_.front_doc()->ed.cursor() || lsp_->hover_markdown().empty()) return false;
    const std::string word = a.hover_w1 > a.hover_w0 ? docs_.front_doc()->ed.buf.text(a.hover_w0, a.hover_w1 - a.hover_w0) : std::string();
    lsp_close(kPopHover);
    pages_.docs_from_hover(word, lsp_->hover_markdown());
    return true;
}

// Milliseconds until the mouse has rested long enough for a hover, or a
// server with no documents left is to stop; -1 if neither.
int LspFeature::lsp_wait_ms() const {
    const Assist& a = *assist_;
    u64 due = a.hover_due_ns;
    if (const u64 stop = lsp_->next_tick_ns(); stop && (!due || stop < due)) due = stop;
    if (a.extras_due_ns && (!due || a.extras_due_ns < due)) due = a.extras_due_ns;
    for (const Assist::Moving& m : a.moving)
        if (const u64 next = m.say_ns ? m.say_ns : m.due_ns; !due || next < due) due = next;
    if (a.uses_due_ns && (!due || a.uses_due_ns < due)) due = a.uses_due_ns;
    if (a.lens_due_ns && (!due || a.lens_due_ns < due)) due = a.lens_due_ns;
    // (typing paused: the cursor line's note back then)
    if (const u64 back = a.typed_ns + kNoteAfterTyping; a.typed_ns && back > now_ns() && (!due || back < due)) due = back;
    if (!due) return -1;
    const u64 now = now_ns();
    return due <= now ? 0 : static_cast<int>(std::min<u64>((due - now) / 1'000'000 + 1, 1u << 30));
}

void LspFeature::lsp_tick() {
    Assist& a = *assist_;
    if (const u64 stop = lsp_->next_tick_ns(); stop && now_ns() >= stop && lsp_->tick()) {  // (a server that stopped: its pause is over)
        code_.lsp_soon(true);
        status_.redraw();
    }
    if (lsp_doc_ && lsp_->has_cells(lsp_doc_->id) && !a.hover_open && !a.hover_pending && !a.link_pending && !lsp_->asking_place()) cell_free();
    if (const Doc* d = docs_.front_doc(); d && lsp_->cells_wait(d->id)) code_.lsp_soon(true);  // (a cell in another language: its server)
    if (!a.moving.empty()) moving_look();
    if (a.extras_due_ns && now_ns() >= a.extras_due_ns) {  // (a frame asks for the hints and colours now due)
        a.extras_due_ns = 0;
        status_.redraw();
    }
    if (a.lens_due_ns && now_ns() >= a.lens_due_ns) status_.redraw();  // (typing has paused: a frame asks for the counts)
    if (a.uses_due_ns && now_ns() >= a.uses_due_ns) {  // (the cursor has rested: the uses of what it is on)
        a.uses_due_ns = 0;
        const Editor& ed = docs_.front_doc()->ed;
        auto word = [&](u64 at) {  // (on a name, or just after one)
            char c = 0;
            return at < ed.buf.size() && ed.buf.read(at, &c, 1) == 1 &&
                   (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80);
        };
        const u64 cur = ed.cursor();
        if (workspace_.config().lsp_uses && lsp_->ready() && lsp_doc_ == docs_.front_doc() && lsp_->can_highlight() && !ed.has_selection() &&
            (word(cur) || (cur > 0 && word(cur - 1)))) {
            uses_ask(cur);
        }
    }
    if (!a.hover_due_ns || now_ns() < a.hover_due_ns) return;
    a.hover_due_ns = 0;
    if (!hover_answers() || a.comp_open || frame_.dragging() || a.mouse_line < 0) return;
    if (static_cast<u64>(a.mouse_line) >= docs_.front_doc()->ed.buf.line_count()) return;
    const u64 line = static_cast<u64>(a.mouse_line);
    const u64 start = docs_.front_doc()->ed.buf.line_start(line), end = docs_.front_doc()->ed.line_end(line);
    // Past the end of the line there is nothing to describe, except a
    // problem reported right at the end.
    const u32 width = docs_.front_doc()->ed.col_between(start, end);
    if (static_cast<u64>(a.mouse_col) > width) return;
    show_hover(docs_.front_doc()->ed.off_at(line, static_cast<u32>(a.mouse_col)), false);
}

// The view moved under a resting pointer (the debugger's stop shown): the
// hover the pointer had, or was about to have, given up until it moves.
void LspFeature::hover_quiet() {
    Assist& a = *assist_;
    a.hover_due_ns = 0;
    a.mouse_line = -1;
    if (a.hover_open && !a.hover_at_cursor) lsp_close(kPopHover);
}

// Whether the mouse resting on the text in front may have something said of
// it: by a server, a plugin or the debugger, or by blit itself (a value
// decoded or a colour in any text, Markdown's math, an HDL source's slices).
bool LspFeature::hover_answers() {
    return docs_.front_doc()->has_own_text() || lsp_->ready() || code_.script_sources(true) || debug_.debug_stopped();
}

void LspFeature::lsp_mouse(float x, float y) {
    Assist& a = *assist_;
    if (!hover_answers()) return;
    a.mouse_x = x;
    a.mouse_y = y;
    const int cw = frame_.text_cw(), ch = frame_.text_ch();
    const double px = x * frame_.density(), py = y * frame_.density();
    const double tx = px - frame_.front_split().text_x + std::llround(frame_.front_split().scroll_x) - frame_.front_split().pad_x, ty = py - frame_.front_split().text_y + std::llround(frame_.front_split().scroll_y);
    i64 line = ty < 0 ? -1 : static_cast<i64>(frame_.line_of_row(static_cast<u64>(ty / ch)));
    i64 col = tx < 0 ? -1 : static_cast<i64>(tx / cw);
    if (ty >= 0 && col >= 0) {  // (a wrapped line's row, or a note's line that is drawn)
        u64 shown = 0;
        u32 at = 0;
        frame_.cell_shows(static_cast<u64>(ty / ch), static_cast<u32>(col), &shown, &at);
        line = static_cast<i64>(shown), col = at;
    }
    if (line == a.mouse_line && col == a.mouse_col) return;
    a.mouse_line = line;
    a.mouse_col = col;
    if (a.hover_open && !a.hover_at_cursor) {
        const bool in_popup = px >= a.hover_rect.x && px < a.hover_rect.x + a.hover_rect.w && py >= a.hover_rect.y &&
                              py < a.hover_rect.y + a.hover_rect.h;
        bool on_word = false;
        if (line >= 0 && static_cast<u64>(line) < docs_.front_doc()->ed.buf.line_count() && col >= 0) {
            const u64 off = docs_.front_doc()->ed.off_at(static_cast<u64>(line), static_cast<u32>(col));
            on_word = off >= a.hover_w0 && off <= a.hover_w1 && (docs_.front_doc()->ed.buf.line_of(a.hover_off) == static_cast<u64>(line) || a.hover_math.to);
        }
        if (!in_popup && !on_word) lsp_close(kPopHover);
        else return;
    }
    a.hover_pending = a.hover_bits = a.hover_array = false;
    if (!a.hover_at_cursor) ++a.hover_serial;  // (nor is an answer still to come for where the mouse was)
    a.hover_due_ns = line >= 0 && col >= 0 ? now_ns() + static_cast<u64>(workspace_.config().lsp_hover_ms * 1e6f) : 0;
}

// Off the text: nothing more is said of the word it was on, and what is said
// goes, unless the mouse is in that box (which may reach over a bar) or has
// left the window.
void LspFeature::lsp_mouse_away(float x, float y) {
    Assist& a = *assist_;
    a.hover_due_ns = 0;
    a.mouse_line = a.mouse_col = -1;
    if (a.hover_at_cursor || (x < 0 && y < 0)) return;
    const double px = x * frame_.density(), py = y * frame_.density();
    const SDL_Rect& r = a.hover_rect;
    if (a.hover_open && px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h) return;
    ++a.hover_serial;  // (nor is an answer still to come)
    if (a.hover_open || a.hover_pending || a.hover_bits || a.hover_array) lsp_close(kPopHover);
}

// ---------------------------------------------------------------- definition

void LspFeature::goto_definition() {
    Assist& a = *assist_;
    if (code_.ir_definition(docs_.front_doc()->ed.cursor(), false)) return;  // (a name in a compiler's IR: appir.cpp)
    if (code_.note_follow(docs_.front_doc()->ed.cursor())) return;           // (a link in a note: appnotelinks.cpp)
    if (board_.ldscript_definition()) return;  // (a linker script's own names: appemb.cpp)
    if (!lsp_->ready() && hdl_tools_.xdc_goto_port(false)) return;  // (a port's name in an XDC file: its declaration in the RTL, apppins.cpp)
    if (!lsp_->ready()) {  // (Vim's gd, with nobody to ask)
        if (code_.bindings_definition(nullptr)) return;  // (Python: a pybind11 or nanobind binding's C++, appnav.cpp)
        if (code_.compiler_definition(~0ull)) return;    // (TableGen, a GCC machine description: appcompdefs.cpp)
        if (server_text(*docs_.front_doc())) status_.notify(why_none(*docs_.front_doc()));
        return;
    }
    const LspLocation loc = lsp_->definition_target();
    // (Python, and the server finds nothing, or only a stub or a library's
    // file: the C++ the name is bound to, from the project's bindings.)
    if (code_.bindings_definition(&loc)) return;
    // Several (an overloaded name, a virtual call, a module defined in two
    // places): listed, to choose from, as the references are.
    if (lsp_->definition_places().size() > 1) {
        remember_place();
        lsp_show_places(lsp_->definition_places(), "Definition");
        return;
    }
    if (!loc.valid()) return definition_missing();
    const bool utf16 = lsp_->counts_utf16();
    const Assist::Place here{lsp_->path(), docs_.front_doc()->ed.cursor()};
    input_.jump_record();  // (Ctrl+- comes back here: app.cpp)
    if (loc.path != lsp_->path() && !docs_.open_file(loc.path, false)) return;  // in another file, which gets a tab
    a.back.push_back(here);
    if (a.back.size() > 64) a.back.erase(a.back.begin());
    if (docs_.front_doc()->loading) {  // (on its way from another machine: the place, when it is here)
        docs_.front_doc()->goto_line = loc.line;
        docs_.front_doc()->goto_col = loc.character;
        docs_.front_doc()->goto_utf16 = utf16;
        return;
    }
    docs_.front_doc()->ed.move_to(Lsp::offset_at(docs_.front_doc()->ed.buf, loc.line, loc.character, utf16), false);
    input_.cursor_jumped();
}

// The server found no definition: one the syntax tree has in this file,
// by its name, else said, with the project searched for the name offered.
void LspFeature::definition_missing() {
    Doc& d = *docs_.front_doc();
    const u64 cur = d.ed.cursor();
    u64 a = cur, b = cur;
    char ch = 0;
    while (a > 0 && cur - a < 256 && d.ed.buf.read(a - 1, &ch, 1) == 1 && word_byte(static_cast<u8>(ch))) --a;
    while (b < d.ed.buf.size() && b - cur < 256 && d.ed.buf.read(b, &ch, 1) == 1 && word_byte(static_cast<u8>(ch))) ++b;
    const std::string word = d.ed.buf.text(a, b - a);
    if (word.empty()) return status_.notify("No definition found", 1);
    for (const SyntaxScope& sc : d.syntax.structure().scopes) {
        const std::string_view name = sc.name;
        const bool same = name == word || (name.size() > word.size() + 2 && name.ends_with(word) && name.substr(0, name.size() - word.size()).ends_with("::"));
        if (!same || sc.name_at >= d.ed.buf.size() || (cur >= sc.name_at && cur <= sc.name_at + name.size())) continue;
        input_.jump_record();
        assist_->back.push_back({lsp_->path(), cur});
        d.ed.move_to(sc.name_at, false);
        input_.cursor_jumped();
        return status_.notify("The server found no definition of '" + word + "': this one is the syntax tree's, in this file");
    }
    status_.notify_act("No definition found for '" + word + "'", 1, "Search the project", [this, word] { input_.find_in_files(word); });
}

// A place a server names (a line and a column from 0, the column as the
// server counts): the file at it, a column in UTF-16 units worked out
// against its text, here or once it has come.
bool LspFeature::lsp_go_place(const std::string& path, u32 line, u32 character, bool utf16) {
    if (!docs_.go_to(path, line + 1, character + 1)) return false;
    if (!utf16) return true;
    Doc& d = *docs_.front_doc();
    if (d.loading) d.goto_utf16 = true;  // (goto_col is the server's: show_place)
    else if (line < d.ed.buf.line_count()) layout_.show_place(line, Lsp::offset_at(d.ed.buf, line, character, true) - d.ed.buf.line_start(line));
    return true;
}

// Notes where the cursor is, as somewhere go_back() returns to (before
// going to a file or a line that was searched for).
void LspFeature::remember_place() {
    input_.jump_record();  // (into the one list Ctrl+- walks: app.cpp)
    Assist& a = *assist_;
    if (docs_.front_doc()->ed.path.empty()) return;
    a.back.push_back({lsp_->attached() ? lsp_->path() : docs_.front_doc()->ed.path, docs_.front_doc()->ed.cursor()});
    if (a.back.size() > 64) a.back.erase(a.back.begin());
}

void LspFeature::go_back() {
    Assist& a = *assist_;
    if (a.back.empty()) return;
    const Assist::Place place = a.back.back();
    a.back.pop_back();
    if (place.path != (lsp_->attached() ? lsp_->path() : docs_.front_doc()->ed.path) && !docs_.open_file(place.path, false)) return;
    docs_.front_doc()->ed.move_to(std::min<u64>(place.off, docs_.front_doc()->ed.buf.size()), false);
    input_.cursor_jumped();
}

// ---------------------------------------------------------------- input

// After typed text has gone in.
void LspFeature::lsp_typed(std::string_view text) {
    Assist& a = *assist_;
    a.typed_ns = now_ns();
    if (text.empty()) return;
    own_signature(text.back());
    if (note_completion(false)) return;
    if (own_completion()) {  // (no server completes it: its words and snippets, from the third letter of a word typed in code)
        const char c = text.back();
        const bool ident = word_byte(static_cast<u8>(c));
        if (a.comp_open) {
            if (!ident || !filter_completions()) lsp_close(kPopCompletion);
            status_.redraw();
        } else if (c == '.' && workspace_.config().lsp_completion && notebooks_.notebook_kernel_up()) {  // (a notebook's kernel knows what a value has)
            request_completion('.');
        } else if (ident && workspace_.config().lsp_completion && code_file()) {  // (in prose, only when asked: Return there ends a line)
            const u64 cur = docs_.front_doc()->ed.cursor();
            u64 start = cur;
            char b;
            while (start > 0 && cur - start < 4 && docs_.front_doc()->ed.buf.read(start - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --start;
            if (std::isdigit(static_cast<unsigned char>(docs_.front_doc()->ed.buf.text(start, 1)[0]))) {
                // (a number)
            } else if (cur - start >= 3) {
                a.own_typed = true;
                request_completion(0);
                a.own_typed = false;
            } else if (start > 0 && docs_.front_doc()->ed.buf.read(start - 1, &b, 1) == 1 && b == '.') {  // (a postfix template's name: from its first letter)
                postfix_ask(start);
                const std::string typed = docs_.front_doc()->ed.buf.text(start, cur - start);
                if (std::ranges::any_of(a.postfix_items, [&](const CompletionItem& it) { return it.label.starts_with(typed); })) request_completion(0);
            }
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
        status_.redraw();
    } else if (a.comp_pending && !ident) {
        lsp_close(kPopCompletion);
    }
    if (!a.comp_open && !a.comp_pending && workspace_.config().lsp_completion && !own_completion()) {
        if (text.size() == 1 && lsp_->completion_trigger(c)) request_completion(c);
        else if (ident) request_completion(0);
    }
    // Signature help: asked when a character the server names is typed,
    // and again as typing goes on while it shows (an inner call's ")" too:
    // it closes when the server says the cursor has left the call).
    if (text.size() == 1 && lsp_->signature_trigger(c)) lsp_->signature(docs_.front_doc()->ed.cursor(), c, a.sig_open);
    else if (a.sig_open) lsp_->signature(docs_.front_doc()->ed.cursor(), 0, true);
}

// The signature of the call at the cursor where blit reads it itself (a
// MATLAB function's, from its arguments block), as a ( or a , is typed (0:
// nothing was), and again while it shows.
void LspFeature::own_signature(char typed) {
    Assist& a = *assist_;
    const bool on = a.sig_open && !a.own_sig.empty();
    if (!on && typed != '(' && typed != ',') return;
    SignatureInfo s;
    if (code_.matlab_signature(&s)) {
        a.own_sig = std::move(s);
        a.sig_open = true;
    } else if (on) {
        lsp_close(kPopSignature);
    } else {
        return;
    }
    status_.redraw();
}

bool LspFeature::lsp_completing() const { return assist_->comp_open; }

// A key press, before the editor sees it. True if it was for a popup or a
// language-server command.
// Option+Up and Option+Down: the overloads of the call, while its
// signature shows and it has more than one (else the line moves, as the
// command has it: so this is asked first).
bool LspFeature::lsp_overload_key(const SDL_KeyboardEvent& k) {
    const Assist& a = *assist_;
    const bool ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT, cmd = k.mod & kPrimaryMod;
    if (!a.sig_open || a.comp_open || !alt || ctrl || cmd || shift || (k.key != SDLK_UP && k.key != SDLK_DOWN)) return false;
    if (!lsp_->signature_next(k.key == SDLK_DOWN ? 1 : -1)) return false;
    status_.redraw();
    return true;
}

bool LspFeature::lsp_key(const SDL_KeyboardEvent& k) {
    Assist& a = *assist_;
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
            status_.redraw();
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
                // (A postfix template whose name is not all typed: `a = p.n`
                // and Return is a line's end, not "!p".)
                if (const CompletionItem& it = comp_items()[a.shown[std::min<size_t>(a.sel, a.shown.size() - 1)].item]; it.postfix && !a.moved && !a.asked && it.label != a.comp_prefix) {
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
    if (k.key == SDLK_F12 && !shift && !ctrl && !alt && !cmd && (code_.ir_definition(docs_.front_doc()->ed.cursor(), false) || code_.note_follow(docs_.front_doc()->ed.cursor()))) return true;
    if (k.key == SDLK_F2 && !shift && !ctrl && !alt && !cmd) return lsp_rename(), true;
    if (k.key == SDLK_F && alt && shift && !ctrl && !cmd) {
        lsp_format();
        terms_.term_drop_text();
        return true;
    }
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && alt && !shift && !ctrl && !cmd) {
        lsp_actions();
        terms_.term_drop_text();
        return true;
    }
    if (((ctrl && k.key == SDLK_SPACE && !shift) || (alt && k.key == SDLK_ESCAPE)) && own_completion()) {  // (no server completes it: its words and snippets)
        request_completion(0);
        a.asked = true;
        return true;
    }
    // (Ctrl-S in Insert mode is Neovim's key for it, where Ctrl-S is not "save".)
    const bool vim_insert = workspace_.config().modal && kPrimaryMod != SDL_KMOD_CTRL && (input_.vim_mode() == Vim::kInsert || input_.vim_mode() == Vim::kReplace);
    if ((ctrl && shift && k.key == SDLK_SPACE) || (vim_insert && ctrl && !shift && !alt && k.key == SDLK_S)) {  // (one blit reads itself needs no server)
        own_signature('(');
        if (!a.own_sig.empty()) return true;
        if (lsp_->ready()) return lsp_->signature(docs_.front_doc()->ed.cursor()), true;
    }
    if (!lsp_->ready()) {
        if (k.key == SDLK_F12 && !cmd && !alt && !shift && !ctrl && code_.bindings_definition(nullptr)) return true;  // (Python: a pybind11 or nanobind binding's C++, appnav.cpp)
        if (k.key == SDLK_F12 && !cmd && !alt && !shift && !ctrl && code_.compiler_definition(~0ull)) return true;  // (TableGen, a GCC machine description: appcompdefs.cpp)
        // The keys that ask a server for something say why nothing comes of them.
        const bool asks = (ctrl && k.key == SDLK_SPACE) || (alt && k.key == SDLK_ESCAPE) || (cmd && k.key == SDLK_I) || (k.key == SDLK_F12 && !cmd && !alt);
        if (cmd && k.key == SDLK_I && !shift && !alt && (kPrimaryMod == SDL_KMOD_CTRL || !ctrl)) {  // (a peripheral's register while a board is stopped needs no server; Ctrl is Cmd off a Mac)
            if (a.hover_open && a.hover_at_cursor) return lsp_close(kPopHover), true;
            if (!code_.value_hover(docs_.front_doc()->ed.cursor(), false).rows.empty() || notebooks_.nb_python_up(docs_.front_doc()->ed.buf.line_of(docs_.front_doc()->ed.cursor())) || periph_hover(docs_.front_doc()->ed.cursor(), false) || code_.script_sources(true) || code_.math_at(docs_.front_doc()->ed.cursor(), 0, 0, nullptr) || !code_.cite_hover(docs_.front_doc()->ed.cursor()).empty() || hdl_tools_.hdl_bits_hover(docs_.front_doc()->ed.cursor(), nullptr)) {  // (or a plugin's words: blit.hover; or math, or a citation)
                show_hover(docs_.front_doc()->ed.cursor(), true);
                return true;
            }
        }
        if (!asks || !server_text(*docs_.front_doc())) return false;
        status_.notify(why_none(*docs_.front_doc()));
        return true;
    }
    // Ctrl+Space, or Option+Escape as macOS has it: complete here.
    if ((ctrl && k.key == SDLK_SPACE && !shift) || (alt && k.key == SDLK_ESCAPE)) {
        request_completion(0);
        a.asked = true;
        return true;
    }
    if (cmd && k.key == SDLK_I) {
        if (a.hover_open && a.hover_at_cursor) lsp_close(kPopHover);
        else show_hover(docs_.front_doc()->ed.cursor(), true);
        return true;
    }
    if (k.key == SDLK_F12 && !shift && !alt && !cmd && !ctrl) {
        lsp_->definition(docs_.front_doc()->ed.cursor());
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
void LspFeature::lsp_after_key(SDL_Keycode key) {
    Assist& a = *assist_;
    own_signature(0);
    if (a.comp_open && a.note_names) return void(note_completion(false));
    if (!lsp_->attached()) return;
    lsp_close(kPopHover);
    if (a.comp_open || a.comp_pending) {
        const u64 cur = docs_.front_doc()->ed.cursor();
        const bool still = key == SDLK_BACKSPACE && cur >= a.comp_anchor && (cur > a.comp_anchor || a.comp_trigger);
        if (!still) lsp_close(kPopCompletion);
        else if (a.comp_open && lsp_->completions_incomplete()) request_completion(0, true);  // (fewer letters: what the server left out may match now)
        else if (a.comp_open && !filter_completions()) lsp_close(kPopCompletion);
        status_.redraw();
    }
    // (On another line too, as in an argument list one argument a line:
    // the server says when the cursor is out of the call.)
    if (a.sig_open) lsp_->signature(docs_.front_doc()->ed.cursor(), 0, true);
}

// A mouse press. True if it was used up here: a click on the completion
// list picks from it, and Cmd+click goes to the definition.
bool LspFeature::lsp_click(float x, float y, bool cmd) {
    Assist& a = *assist_;
    const int px = static_cast<int>(x * frame_.density()), py = static_cast<int>(y * frame_.density());
    if (a.comp_open && px >= a.comp_rect.x && px < a.comp_rect.x + a.comp_rect.w && py >= a.comp_rect.y &&
        py < a.comp_rect.y + a.comp_rect.h) {
        const int row = (py - a.comp_rect.y - frame_.font().cell_h() / 4) / frame_.font().cell_h();
        if (row >= 0 && a.top + static_cast<u32>(row) < a.shown.size()) {
            a.sel = a.top + static_cast<u32>(row);
            accept_completion();
        }
        return true;
    }
    if (!cmd && a.hover_open && px >= a.hover_rect.x && px < a.hover_rect.x + a.hover_rect.w && py >= a.hover_rect.y && py < a.hover_rect.y + a.hover_rect.h) {
        const int row = py < a.hover_rect.y + a.hover_pad ? -1 : (py - a.hover_rect.y - a.hover_pad) / frame_.font().cell_h();
        const int form = row >= 0 && static_cast<size_t>(row) < a.hover_forms.size() ? a.hover_forms[static_cast<size_t>(row)] : -2;
        if (form >= -1) {  // (a decoded value's row: that form of it typed anew)
            const u64 off = a.hover_off;
            lsp_close(kPopAll);
            code_.value_edit(off, form);
            return true;
        }
    }
    lsp_close(kPopAll);
    if (cmd && (code_.ir_definition(frame_.offset_at_point(x, y), true) || code_.note_follow(frame_.offset_at_point(x, y)))) return true;
    if (cmd) cell_look(frame_.offset_at_point(x, y));
    if (cmd && (lsp_->can_link() || lsp_->can_define())) {
        lsp_link(frame_.offset_at_point(x, y), {}, true);
        return true;
    }
    return cmd && !lsp_->ready() && code_.compiler_definition(frame_.offset_at_point(x, y));
}

// ---------------------------------------------------------------- links

// The server's links are asked for whole (it has no question for one
// place), each time: they change with the text, and are wanted seldom.
void LspFeature::lsp_link(u64 offset, std::string word, bool click) {
    Assist& a = *assist_;
    if (code_.note_follow(offset)) return;  // (a link in a note: appnotelinks.cpp)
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
void LspFeature::link_follow(const LspLink& l) {
    if (!l.url.empty()) {
        layout_.open_link(l.url, false);
        return;
    }
    if (!l.at.valid()) {
        status_.notify("The link goes nowhere the server says");
        return;
    }
    if (l.line) {
        docs_.go_to(l.at.path, l.at.line + 1, l.at.character + 1);
        return;
    }
    if (!is_remote(l.at.path) && !SDL_GetPathInfo(l.at.path.c_str(), nullptr)) {
        status_.notify("No file " + l.at.path, 1);
        return;
    }
    remember_place();
    docs_.open_file(l.at.path, true);
}

// No link of the server's there: a click goes to the definition, as
// before; gx takes what is written there, an address to the opener and
// anything else as gf takes a file's name.
void LspFeature::link_unlinked(u64 offset, std::string word, bool click) {
    if (click) {
        if (lsp_->can_define()) lsp_->definition(offset);
        return;
    }
    // (A sentence's full stop after an address, or the bracket around it, is not part of it.)
    word = uri_trimmed(std::string(word));
    if (word.empty()) {
        status_.notify("No link under the cursor");
        return;
    }
    const size_t scheme = word.find("://");
    const bool address = (scheme != std::string::npos && scheme > 0 &&
                          std::all_of(word.begin(), word.begin() + static_cast<std::ptrdiff_t>(scheme), [](char c) { return std::isalnum(static_cast<u8>(c)) || c == '+' || c == '-' || c == '.'; })) ||
                         word.starts_with("mailto:") || word.starts_with("www.");
    if (!address) {
        if (pages_.doc_library_link(word)) return;  // (RM0090#page=12: the document library's)
        pages_.open_named(word);
        return;
    }
    if (word.starts_with("file://")) {  // (a file of this machine's: in blit)
        std::string path = Lsp::uri_path(word);
        if (!path.empty()) {
            if (!SDL_GetPathInfo(path.c_str(), nullptr)) status_.notify("No file " + path, 1);
            else docs_.go_to(path, 0, 0);
            return;
        }
    }
    layout_.open_link(word.starts_with("www.") ? "https://" + word : word, false);
}

// Works out the squiggles for the visible lines and the message for the
// cursor's line. Redone only when the text, the view or the diagnostics
// change.
void LspFeature::lsp_decorate(const GridSpec& g) {
    Assist& a = *assist_;
    static const std::vector<Diagnostic> none;
    const std::vector<Diagnostic>* of = lsp_->diagnostics_of(docs_.front_doc()->id);  // (the split's own file's, whether or not it is followed yet)
    const std::vector<Diagnostic>& diags = of ? *of : none;
    if (diags.empty()) {
        a.decos.clear();
        a.notes.clear();
        a.deco_gen = ~0ull;
        return;
    }
    // The first column the view's right edge cuts (a message stops short of it).
    const i64 right = std::llround(frame_.front_split().scroll_x) - frame_.front_split().pad_x + (frame_.front_split().x1 - frame_.front_split().text_x);
    const u32 edge = right > 0 ? static_cast<u32>(right / frame_.text_cw()) : 0;
    // (While typing, in Insert mode or a moment after a key typed: the
    // cursor line's note not drawn, as it would change with every key.)
    const bool typing = (workspace_.config().modal && (input_.vim_mode() == Vim::kInsert || input_.vim_mode() == Vim::kReplace)) || (a.typed_ns && now_ns() < a.typed_ns + kNoteAfterTyping);
    if (a.deco_typing == typing && a.deco_gen == lsp_->diagnostics_generation() && a.deco_top == g.top_line && a.deco_rows == g.rows && a.deco_key == g.rows_key && a.deco_doc == docs_.front_doc()->id &&
        a.deco_rev == docs_.front_doc()->ed.revision() && a.deco_line == frame_.front_split().cur_line && a.deco_font == frame_.font().generation() && a.deco_edge == edge)
        return;
    a.deco_typing = typing;
    a.deco_gen = lsp_->diagnostics_generation();
    a.deco_doc = docs_.front_doc()->id;
    a.deco_top = g.top_line;
    a.deco_rows = g.rows;
    a.deco_key = g.rows_key;
    a.deco_rev = docs_.front_doc()->ed.revision();
    a.deco_line = frame_.front_split().cur_line;
    a.deco_font = frame_.font().generation();
    a.deco_edge = edge;
    a.decos.clear();
    a.notes.clear();
    a.note_cells.clear();

    const Buffer& b = docs_.front_doc()->ed.buf;
    const u64 lines = b.line_count();
    const u64 first = g.top_line, last = std::min<u64>(lines, g.bottom());  // [first, last)
    if (first >= last) return;
    const u64 lo = b.line_start(first), hi = last >= lines ? b.size() + 1 : b.line_start(last);
    // The first problem that reaches into view: the furthest any reaches,
    // of those up to each one, only grows, so it can be searched for.
    if (a.reach_gen != lsp_->diagnostics_generation() || a.reach.size() != diags.size() || a.reach_doc != docs_.front_doc()->id) {
        a.reach_gen = lsp_->diagnostics_generation();
        a.reach_doc = docs_.front_doc()->id;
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
        const u64 end_line = b.line_of(d.end > d.start ? d.end - 1 : d.end);  // (one that ends as a line starts is not on that line)
        const u64 l0 = std::max(first, b.line_of(d.start)), l1 = std::min(last - 1, end_line);
        for (u64 line = l0; line <= l1; ++line) {
            const u64 ls = b.line_start(line);
            GridDeco deco;
            deco.line = line;
            deco.kind = d.severity;
            deco.col0 = d.start > ls ? docs_.front_doc()->ed.col_between(ls, d.start) : 0;
            deco.col1 = b.line_of(d.end) == line ? docs_.front_doc()->ed.col_between(ls, d.end) : docs_.front_doc()->ed.col_between(ls, docs_.front_doc()->ed.line_end(line));
            if (deco.col1 <= deco.col0) deco.col1 = deco.col0 + 1;  // a problem at a point still shows
            a.decos.push_back(deco);
        }
        // The cursor's line shows its first error in words. (Warnings and
        // hints keep to their underline: the hover and the Problems tab say them.)
        if (workspace_.config().lsp_inline && !typing && !note && d.severity == 1 && b.line_of(d.start) <= frame_.front_split().cur_line && end_line >= frame_.front_split().cur_line &&
            frame_.front_split().cur_line >= first && frame_.front_split().cur_line < last)
            note = &d;
    }
    if (note) {
        // Three columns after the code, and cut short of the view's edge; with
        // only a few columns left there, not at all.
        const u64 ls = b.line_start(frame_.front_split().cur_line);
        const u32 col = docs_.front_doc()->ed.col_between(ls, docs_.front_doc()->ed.line_end(frame_.front_split().cur_line)) + 3;
        const u32 room = edge > col + 1 ? edge - col - 1 : 0;
        if (room >= 8) {
            const std::string text = fit_text(std::string_view(note->message).substr(0, note->message.find('\n')), room);
            TextBox box;
            box.resize(std::max<u32>(width_of(text), 1), 1);
            put(box, frame_.font(), 0, 0, text, ink::kError);
            a.note_cells = std::move(box.cells);
            a.notes.push_back({frame_.front_split().cur_line, col, a.note_cells.data(), static_cast<u32>(a.note_cells.size())});
        }
    }
}

// Adds the language server's part of a frame: underlines, and whichever
// popups are open.
void LspFeature::lsp_layout(int w, int h, FrameDesc& fd) {
    Assist& a = *assist_;
    popups_drawn_ = 0;
    a.comp_rect = a.hover_rect = {};  // (where each is drawn below: nowhere, its line scrolled off, and no click is for it)
    if (a.refs_picker && !status_.find_open()) a.refs_picker = false;
    if (status_.find_open() && !a.refs_picker) a.refs_live = false;  // (another list in the box: F4 is its)
    lsp_extras(fd);
    lsp_tags(fd);
    if (!lsp_->attached() && !lsp_->diagnostics_of(docs_.front_doc()->id) && !a.hover_open && !a.comp_open && !a.sig_open) return;  // (with no server: a hover of a register while a board is stopped; the file's own words to complete)
    // The wave under a problem: about a tenth of a line high.
    const float amp = std::max(1.0f, std::round(1.1f * frame_.text_scale())), thick = std::max(1.0f, 0.75f * frame_.text_scale());
    fd.squiggle[0] = 4 * amp;
    fd.squiggle[1] = amp;
    fd.squiggle[2] = thick;
    fd.squiggle[3] = amp + thick * 0.5f + 0.5f;
    // Problems show in the split that has the keyboard: its file is the one
    // the language server is following.
    if (frame_.focus_view() < fd.view_count) {
        GridSpec& grid = fd.views[frame_.focus_view()].grid;
        lsp_decorate(grid);
        grid.decos = a.decos;
        grid.notes = a.notes;
        // The uses of the symbol at the cursor: asked for once it has rested
        // (lsp_tick), shown while it stays on one of them and the text is
        // as it was when they were found.
        const Editor& ed = docs_.front_doc()->ed;
        const u64 cur = ed.cursor();
        if (cur != a.uses_seen_cur || docs_.front_doc()->id != a.uses_seen_doc || ed.revision() != a.uses_seen_rev) {
            a.uses_seen_cur = cur, a.uses_seen_doc = docs_.front_doc()->id, a.uses_seen_rev = ed.revision();
            a.uses_due_ns = workspace_.config().lsp_uses ? now_ns() + 120'000'000 : 0;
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

    const int cw = frame_.font().cell_w(), ch = frame_.font().cell_h();
    const int tcw = frame_.text_cw(), tch = frame_.text_ch();  // (the text's cells: a zoomed split's own; the boxes keep the window's)
    const i64 sx = std::llround(frame_.front_split().scroll_x), sy = std::llround(frame_.front_split().scroll_y);
    const Look lk = frame_.look();
    const int pad_x = lk.edge, pad_y = lk.pad_y, gap = lk.gap;
    const float border = static_cast<float>(lk.hair);
    // Pixel position of the top-left of the character cell at an offset.
    auto at_offset = [&](u64 off, int* x, int* y) {
        const Editor& ed = docs_.front_doc()->ed;
        const u64 line = ed.buf.line_of(off);
        u64 row = 0;
        u32 cell = 0;
        frame_.shown_at(line, ed.col_between(ed.buf.line_start(line), off), &row, &cell);
        *x = static_cast<int>(frame_.front_split().text_x + frame_.front_split().pad_x + static_cast<i64>(cell) * tcw - sx);
        *y = static_cast<int>(frame_.front_split().text_y + static_cast<i64>(row) * tch - sy);
    };
    // Places a box so that its text starts at x and it sits just below the
    // line at y, or just above when `above` is asked for or there is no
    // room below. Returns false if the line is not on screen.
    auto place = [&](const TextBox& box, int x, int y, bool above, SDL_Rect* rect, int kind, PaintSite at = PaintSite::current()) -> Popup* {
        if (fd.popup_count >= std::size(fd.popups) || box.cols == 0 || box.rows == 0) return nullptr;
        if (y + tch <= 0 || y >= h) return nullptr;
        Popup& p = paint_slot(fd.popups, fd.popup_count, at);
        p.cols = box.cols;
        p.rows = box.rows;
        p.cells = box.cells.data();
        paint_sites(p, box);
        p.pad_x = pad_x;
        p.pad_y = pad_y;
        p.w = static_cast<int>(box.cols) * cw + 2 * pad_x;
        p.h = static_cast<int>(box.rows) * ch + 2 * pad_y;
        p.border_px = border;
        const int below_y = y + tch + gap, above_y = y - p.h - gap;
        const bool fits_below = below_y + p.h <= h, fits_above = above_y >= 0;
        p.y = above ? (fits_above || !fits_below ? above_y : below_y) : (fits_below || !fits_above ? below_y : above_y);
        p.x = std::clamp(x - pad_x, std::min(frame_.front_split().text_x, std::max(0, w - p.w)), std::max(0, w - p.w));
        if (rect) *rect = {p.x, p.y, p.w, p.h};
        frame_.float_popup(p, kind);
        ++fd.popup_count;
        return &p;
    };
    const u32 max_cols = static_cast<u32>(std::max(20, (w - 4 * cw) / cw));

    // The cursor line's problems in full, under it, when the note at its
    // end does not say all of them (several, or a message of more lines or
    // more than fits there); not while typing, nor over another box.
    if (workspace_.config().lsp_inline && !a.sig_open && !a.hover_open && !a.comp_open && !a.deco_typing) {
        static const std::vector<Diagnostic> none;
        const std::vector<Diagnostic>* of = lsp_->diagnostics_of(docs_.front_doc()->id);
        const Buffer& b = docs_.front_doc()->ed.buf;
        std::vector<const Diagnostic*> here;
        for (const Diagnostic& d : of ? *of : none)  // (one that ends as a line starts is not on that line)
            if (b.line_of(d.start) <= frame_.front_split().cur_line && b.line_of(d.end > d.start ? d.end - 1 : d.start) >= frame_.front_split().cur_line) here.push_back(&d);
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
            set_lines(a.diag_box, frame_.font(), wrap(lines, std::min<u32>(max_cols, 100), 12));
            int x, y;
            at_offset(b.line_start(frame_.front_split().cur_line), &x, &y);
            place(a.diag_box, x, y, false, nullptr, kFxHover);
        }
    }

    if (a.sig_open) {
        const SignatureInfo& sig = a.own_sig.empty() ? lsp_->signature_info() : a.own_sig;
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
        const std::vector<Line> rows = wrap(lines, std::min<u32>(max_cols, kInfoCols), 6);
        a.sig_rows.clear();
        for (const Line& row : rows) a.sig_rows.push_back(row.mark1 > row.mark0 ? row.text.substr(0, row.mark0) + "[" + row.text.substr(row.mark0, row.mark1 - row.mark0) + "]" + row.text.substr(row.mark1) : row.text);
        set_lines(a.sig_box, frame_.font(), rows);
        int x, y;
        at_offset(docs_.front_doc()->ed.cursor(), &x, &y);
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
        const std::string prefix = docs_.front_doc()->ed.cursor() >= a.comp_anchor ? docs_.front_doc()->ed.buf.text(a.comp_anchor, docs_.front_doc()->ed.cursor() - a.comp_anchor) : std::string();
        std::vector<u32> hits;
        for (u32 r = 0; r < rows; ++r) {
            const CompletionItem& it = items[a.shown[a.top + r].item];
            const KindTag tag = kind_tag(it.kind);
            a.comp_box.put(frame_.font(), r, 0, std::string_view(&tag.letter, 1), tag.ink);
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
                if (it.deprecated && frame_.font().ensure_style(in.style | Font::kStrike)) in.style |= Font::kStrike;  // (deprecated: struck through)
                c = put(a.comp_box, frame_.font(), r, c, std::string_view(it.label).substr(i, d.len), in);
                i += d.len;
            }
            if (detail_w) put(a.comp_box, frame_.font(), r, 2 + label_w + 2, it.detail, ink::kMuted);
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
                set_lines(a.doc_box, frame_.font(), wrap(lines, doc_cols, 12));
                Popup& p = fd.popups[fd.popup_count++];
                p.cols = a.doc_box.cols;
                p.rows = a.doc_box.rows;
                p.cells = a.doc_box.cells.data();
                paint_sites(p, a.doc_box);
                p.pad_x = pad_x;
                p.pad_y = pad_y;
                p.w = static_cast<int>(p.cols) * cw + 2 * pad_x;
                p.h = static_cast<int>(p.rows) * ch + 2 * pad_y;
                p.border_px = border;
                p.x = room_right >= p.w || room_right >= room_left ? right + gap : list->x - gap - p.w;
                p.y = std::clamp(a.comp_rect.y, 0, std::max(0, h - p.h));
                frame_.float_popup(p, kFxDoc);
            }
        }
    }

    if (a.hover_open && !a.hover_lines.empty()) {
        int x, y;
        at_offset(a.hover_at_cursor ? docs_.front_doc()->ed.cursor() : a.hover_w0, &x, &y);
        // No more rows than there is room for on the roomier side of the
        // line (the rest is "…"), so that none of it is off the window.
        const int room = std::max(y - gap, h - (y + tch + gap)) - 2 * pad_y;
        const std::vector<Line> lines = wrap(a.hover_lines, std::min<u32>(max_cols, kInfoCols), static_cast<size_t>(std::clamp(room / ch, 1, static_cast<int>(kHoverRows))));
        set_lines(a.hover_box, frame_.font(), lines);
        a.hover_forms.clear();
        for (const Line& l : lines) a.hover_forms.push_back(l.form);
        a.hover_pad = pad_y;
        const Popup* p = place(a.hover_box, x, y, !a.sig_open, &a.hover_rect, kFxHover);
        if (!p) a.hover_rect = {};
        // The formula, over the rows of blanks kept for it.
        const auto at = std::ranges::find_if(lines, [](const Line& l) { return l.picture; });
        if (p && at != lines.end() && fd.picture_count < std::size(fd.pictures)) {
            const MathHover& m = a.hover_math;
            PictureDraw& d = fd.pictures[fd.picture_count++];
            d = PictureDraw{};
            d.image = code_.math_image(m.picture);
            const int left = p->x + p->pad_x + m.dx, top = p->y + p->pad_y + static_cast<int>(at - lines.begin()) * ch + m.dy;
            d.rect[0] = static_cast<float>(left), d.rect[1] = static_cast<float>(top);
            d.rect[2] = static_cast<float>(left + m.w), d.rect[3] = static_cast<float>(top + m.h);
            d.clip[0] = p->x, d.clip[1] = p->y, d.clip[2] = p->x + p->w, d.clip[3] = p->y + p->h;
            d.after = fd.popup_count;
            d.opacity = p->opacity;
            d.clear = true;
        }
    }
    popups_drawn_ = fd.popup_count;
}

u32 LspFeature::lsp_popups_open() const { return popups_drawn_; }

// The settings changed: every server stops, to be started again as they
// now say, and those that failed may be tried again.
void LspFeature::lsp_forgive() {
    assist_->failed.clear();
    assist_->tried.clear();
    lsp_->forgive_cells();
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
std::string LspFeature::hint_text(const InlayHint& h) { return (h.pad_left ? " " : "") + fit_text(h.label, 40) + (h.pad_right ? " " : ""); }

// Each view's inlay hints (as notes between characters) and the servers'
// colours (a layer of marks over tree-sitter's, for the lines on show),
// asked for once a text has stood still a moment, and worked out again only
// when what they are made from changes.
void LspFeature::lsp_extras(FrameDesc& fd) {
    Assist& a = *assist_;
    a.extras_due_ns = 0;
    if (!workspace_.config().lsp || (!workspace_.config().lsp_inlay_hints && !workspace_.config().lsp_semantic)) return;
    const u64 now = now_ns();
    for (const auto& [split, front] : layout_.front_splits()) {
        const u32 view = frame_.split_view(split);
        if (view >= fd.view_count) continue;
        Doc& d = *front;
        GridSpec& g = fd.views[view].grid;
        if (fd.views[view].buf != &d.ed.buf || g.doc != d.id || !lsp_->is_open(d.id)) continue;
        Assist::Extras& x = a.extras[view];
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
        if (workspace_.config().lsp_inlay_hints && lsp_->can_hint(d.id)) {
            if (settled && !lsp_->hints_cover(d.id, first, last - 1))
                lsp_->ask_hints(d.id, first > g.rows / 2 ? first - g.rows / 2 : 0, last + g.rows / 2);
            const u64 key = (((lsp_->hints_generation(d.id) * 1000003 + first) * 1000003 + last) * 1000003 + frame_.split_cursor_line(split)) * 1000003 + frame_.font().generation();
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
                    if (line == frame_.split_cursor_line(split)) continue;
                    const std::string text = hint_text(*it);
                    box.resize(std::max<u32>(1, width_of(text)), 1);
                    put(box, frame_.font(), 0, 0, text, ink::kMuted);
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
        if (workspace_.config().lsp_semantic && lsp_->can_tokens(d.id) && !d.marks && g.highlights == own) {
            if (settled && !lsp_->tokens_current(d.id)) lsp_->ask_tokens(d.id);
            if (!toks || toks->empty()) continue;
            // The style table: tree-sitter's styles as pick_theme() made
            // them, then one for each kind of token, in an ink of its own
            // (or one already showing that colour).
            const std::vector<std::string>& types = *lsp_->token_types(d.id);
            const u32 styles = own ? static_cast<u32>(std::min<size_t>(d.syntax.style_names().size(), 256)) : 1;
            bool inks_hold = true;
            for (const auto& [ink, c] : x.inks)
                inks_hold = inks_hold && frame_.frame_theme().palette[ink][0] == c.r && frame_.frame_theme().palette[ink][1] == c.g && frame_.frame_theme().palette[ink][2] == c.b && frame_.frame_theme().palette[ink][3] == 1;
            const u64 lut_key = ((reinterpret_cast<u64>(&types) + types.size()) * 31 + styles) * 2 + (frame_.dark() ? 1 : 0);
            if (lut_key != x.lut_key || !inks_hold || x.styles != styles || (own && std::memcmp(x.lut, d.style_bits, styles * sizeof(u32)) != 0)) {
                x.lut_key = lut_key;
                x.styles = styles;
                x.merged_key = ~0ull;
                if (own) std::memcpy(x.lut, d.style_bits, styles * sizeof(u32));
                std::fill(x.lut + (own ? styles : 0), x.lut + 256, 0u);
                x.inks.clear();
                x.type_style.assign(types.size(), 0);
                x.builtin_style.assign(types.size(), 0);
                const ThemeColors& tc = workspace_.config().theme(frame_.dark());  // (as pick_theme() chose it)
                u32 next = styles;
                std::vector<std::string>& made = x.made;
                made.clear();
                auto style_of = [&](const std::string& capture) -> u8 {
                    for (size_t i = 0; i < made.size(); ++i)
                        if (made[i] == capture) return static_cast<u8>(styles + i);
                    if (next >= 256) return 0;
                    const TokenStyle st = tc.syntax_style(capture);
                    u32 face = workspace_.config().font_style_of(st);
                    if (!frame_.font().ensure_style(face)) face = 0;
                    // The ink: one already that colour, else a free one.
                    u32 ink = 0;
                    for (u32 i = 1; i < kInkSyntaxEnd && !ink; ++i)
                        if (frame_.frame_theme().palette[i][3] == 1 && frame_.frame_theme().palette[i][0] == st.color.r && frame_.frame_theme().palette[i][1] == st.color.g && frame_.frame_theme().palette[i][2] == st.color.b) ink = i;
                    for (u32 i = 1; i < kInkSyntaxEnd && !ink; ++i)
                        if (frame_.frame_theme().palette[i][3] == 0) {
                            ink = i;
                            frame_.palette_set(i, {st.color.r, st.color.g, st.color.b, 1});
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
                status_.redraw();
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
void LspFeature::lsp_tags(FrameDesc& fd) {
    Assist& a = *assist_;
    if (!workspace_.config().lsp) return;
    for (const auto& [split, front] : layout_.front_splits()) {
        const u32 view = frame_.split_view(split);
        if (view >= fd.view_count) continue;
        Doc& d = *front;
        GridSpec& g = fd.views[view].grid;
        if (fd.views[view].buf != &d.ed.buf || g.doc != d.id || !lsp_->is_open(d.id)) continue;
        Assist::Extras& x = a.extras[view];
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
        if (workspace_.config().lsp_semantic && lsp_->can_tokens(d.id))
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
        key = key * 1000003 + (bits ? bits[0] + bits[1] * 7 + bits[2] * 13 : 0) + frame_.font().generation();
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
                    if (frame_.font().ensure_style(face)) cell = (cell & ~Font::kStyleMask) | (face << Font::kStyleShift);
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
// supertypes (or subtypes, or both in one tree): in the find box, a level
// at a time.
void LspFeature::hier_show(u8 kind) {
    Assist& a = *assist_;
    const bool types = kind >= Lsp::kSupertypes;  // (kTypesBothWays too)
    if (!lsp_->ready() || !lsp_->can_hierarchy(types)) {
        if (server_text(*docs_.front_doc()))
            status_.notify(lsp_->ready() ? lsp_->server_name() + (types ? " has no type hierarchy" : " has no call hierarchy")
                                : why_none(*docs_.front_doc()));
        return;
    }
    lsp_close(kPopAll);
    a.hier_rows.clear();
    a.hier_kind = kind;
    a.hier_asking = -1;
    a.hier_waiting = true;
    a.hier_children = false;
    lsp_->hierarchy_prepare(docs_.front_doc()->ed.cursor(), types);
}

namespace {

// In a type hierarchy both ways: a parent (↑) or a child (↓).
const char* way_mark(const HierRow& r) { return r.way == Lsp::kSupertypes ? "\xE2\x86\x91 " : r.way == Lsp::kSubtypes ? "\xE2\x86\x93 " : ""; }

std::string hier_row_text(const HierRow& r, bool leaf_known, const std::string* root) {
    std::string row(2 * std::min<u32>(r.depth, 12), ' ');
    row += r.open ? "\xE2\x96\xBE " : leaf_known ? "  " : "\xE2\x96\xB8 ";  // ▾ open, ▸ not yet
    row += way_mark(r);
    // (clangd's detail is the name with its scope: that, in the name's place.)
    const std::string& d = r.item.detail;
    const bool scoped = d.size() > r.item.name.size() + 2 && d.ends_with("::" + r.item.name);
    row += scoped ? d : r.item.name;
    if (!scoped && !d.empty() && d != r.item.name && d.size() < 60) row += (d.front() == '(' ? "" : " ") + d;
    if (const char* k = symbol_kind_name(static_cast<u8>(r.item.kind)); *k) row += std::string("  \xC2\xB7 ") + k;
    // (Outside the project, an SDK's header: its name alone, math.h:467.)
    std::string where = short_path(r.item.at.path, root);
    if (where.starts_with('/') || where.starts_with('~')) where = where.substr(where.find_last_of('/') + 1);
    row += "  \xC2\xB7 " + where + ":" + std::to_string(r.item.at.line + 1);
    return row;
}

}  // namespace

// For a results tab (appresults.cpp): the references found last (kind 1),
// or the rows of the hierarchy on show, each where it is, named (kind 2).
bool LspFeature::lsp_results(int kind, std::vector<ResultHit>* out, std::string* what) {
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
        h.label = std::string(2 * std::min<u32>(r.depth, 12), ' ') + way_mark(r) + r.item.name;
        out->push_back(std::move(h));
    }
    return !out->empty();
}

std::vector<std::string> LspFeature::hier_texts() {
    Assist& a = *assist_;
    const std::string* root = workspace_.open_folder();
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
void LspFeature::hier_take() {
    Assist& a = *assist_;
    a.hier_waiting = false;
    std::vector<LspHierItem> items = lsp_->hierarchy_list();
    static const char* const kTitles[] = {"Calls to ", "Calls from ", "Supertypes of ", "Subtypes of ", "Type hierarchy of "};
    if (a.hier_asking < 0) {
        if (items.empty()) {
            status_.notify(a.hier_kind >= Lsp::kSupertypes ? "No type here" : "No function here");
            return;
        }
        for (LspHierItem& it : items) a.hier_rows.push_back({std::move(it), 0, false, 0});
        a.hier_title = kTitles[a.hier_kind] + a.hier_rows[0].item.name;
        status_.choose(a.hier_title, hier_texts(), [this](int i) { hier_go(i); });
        input_.find_on_side([this](int i, bool right) { return hier_side(i, right); });
        hier_open(0);
        return;
    }
    const size_t at = static_cast<size_t>(a.hier_asking);
    if (at >= a.hier_rows.size() || !status_.find_open()) return;  // (the box has gone since)
    const u32 depth = a.hier_rows[at].depth + 1;
    if (a.hier_kind == kTypesBothWays) return hier_take_both(at, std::move(items));
    a.hier_rows[at].open = true;
    if (items.empty() && at > 0) {  // (opened, and nothing under it: said, not an empty level; the first row's is the title's)
        static const char* const kNone[] = {"No calls to it", "It calls nothing", "No supertypes", "No subtypes"};
        status_.notify(std::string(kNone[a.hier_kind]) + ": " + a.hier_rows[at].item.name);
    }
    std::vector<HierRow> under;
    for (LspHierItem& it : items) under.push_back({std::move(it), depth, false, 0});
    a.hier_rows.insert(a.hier_rows.begin() + static_cast<std::ptrdiff_t>(at + 1), under.begin(), under.end());
    input_.find_set_rows(hier_texts(), at);
}

// A type hierarchy both ways, a level's answer: under the type itself its
// parents (then its children are asked for, and come after them); under a
// parent its own parents, under a child its own children.
void LspFeature::hier_take_both(size_t at, std::vector<LspHierItem> items) {
    Assist& a = *assist_;
    const u32 depth = a.hier_rows[at].depth + 1;
    const std::string name = a.hier_rows[at].item.name;
    const bool itself = a.hier_rows[at].way == 0, children = itself && a.hier_children;
    const u8 way = itself ? static_cast<u8>(children ? Lsp::kSubtypes : Lsp::kSupertypes) : a.hier_rows[at].way;
    a.hier_rows[at].open = true;
    size_t to = at + 1;
    while (children && to < a.hier_rows.size() && a.hier_rows[to].depth >= depth) ++to;  // (after the parents)
    if (items.empty() && !itself) status_.notify((way == Lsp::kSupertypes ? "No parents: " : "No children: ") + name);
    if (items.empty() && children && to == at + 1) status_.notify("No parents and no children: " + name);
    std::vector<HierRow> under;
    for (LspHierItem& it : items) under.push_back({std::move(it), depth, false, way});
    a.hier_rows.insert(a.hier_rows.begin() + static_cast<std::ptrdiff_t>(to), under.begin(), under.end());
    a.hier_children = itself && !children;
    if (a.hier_children) {
        a.hier_waiting = true;
        lsp_->hierarchy_expand(a.hier_rows[at].item.raw, Lsp::kSubtypes);
    }
    input_.find_set_rows(hier_texts(), at);
}

// A row's level asked for.
void LspFeature::hier_open(size_t i) {
    Assist& a = *assist_;
    if (i >= a.hier_rows.size() || a.hier_waiting) return;
    static const Lsp::HierKind kKinds[] = {Lsp::kCallsIn, Lsp::kCallsOut, Lsp::kSupertypes, Lsp::kSubtypes};
    a.hier_asking = static_cast<int>(i);
    a.hier_waiting = true;
    a.hier_children = false;
    const u8 way = a.hier_rows[i].way;
    lsp_->hierarchy_expand(a.hier_rows[i].item.raw, a.hier_kind != kTypesBothWays ? kKinds[a.hier_kind] : way == Lsp::kSubtypes ? Lsp::kSubtypes : Lsp::kSupertypes);
}

// Right on a row: its level, asked for; Left: an open one closed, else
// the choice to the row it is under.
bool LspFeature::hier_side(int index, bool right) {
    Assist& a = *assist_;
    if (index < 0 || static_cast<size_t>(index) >= a.hier_rows.size()) return false;
    const size_t i = static_cast<size_t>(index);
    HierRow& r = a.hier_rows[i];
    if (right) {
        if (!r.open) hier_open(i);
        return true;
    }
    if (r.open) {
        if (a.hier_waiting) return true;  // (its rows are on their way)
        size_t end = i + 1;
        while (end < a.hier_rows.size() && a.hier_rows[end].depth > r.depth) ++end;
        a.hier_rows.erase(a.hier_rows.begin() + static_cast<std::ptrdiff_t>(i + 1), a.hier_rows.begin() + static_cast<std::ptrdiff_t>(end));
        r.open = false;
        input_.find_set_rows(hier_texts(), i);
        return true;
    }
    for (size_t k = i; k-- > 0;)
        if (a.hier_rows[k].depth < r.depth) {
            input_.find_set_rows(hier_texts(), k);
            break;
        }
    return true;
}

// Enter: to the row's place (a call coming in: where it calls).
void LspFeature::hier_go(int index) {
    Assist& a = *assist_;
    if (index < 0 || static_cast<size_t>(index) >= a.hier_rows.size()) return;
    const LspLocation at = a.hier_rows[static_cast<size_t>(index)].item.at;
    remember_place();
    if (at.path != docs_.front_doc()->ed.path && full_path(docs_.front_doc()->ed.path) != at.path && !docs_.open_file(at.path, false)) return;
    if (docs_.front_doc()->loading) {
        docs_.front_doc()->goto_line = at.line;
        docs_.front_doc()->goto_col = at.character;
        docs_.front_doc()->goto_utf16 = lsp_->counts_utf16();
        return;
    }
    docs_.front_doc()->ed.move_to(Lsp::offset_at(docs_.front_doc()->ed.buf, at.line, at.character, lsp_->counts_utf16()), false);
    docs_.cursor_shown();
}

// For the tests: the hierarchy's rows as shown, or none.
std::string LspFeature::hier_dump() {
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
    return name == "pyright" || name == "basedpyright" || name == "ty" || name == "pylsp" || name == "jedi" || name == "jedi-language-server";
}

// After each definition on show in the split in front (a function, a
// method, a class, a struct, as the syntax tree has them), how many
// references the server finds to it, muted. Asked for once typing has
// paused, a few at a time as they come into view; through edits each
// keeps its count (asked again only for a definition that is new or
// renamed), and all are asked again when the file is saved.
void LspFeature::lens_marks(FrameDesc& fd) {
    Assist& a = *assist_;
    a.lens_lines.clear();
    // (Nothing to ask here, as a tab with no server is in front: not still
    // due, which would draw frame after frame, but once its file is back.)
    auto later = [&] {
        if (std::exchange(a.lens_due_ns, 0)) a.lens_rev = ~0ull;
    };
    if (frame_.focus_view() >= fd.view_count || lsp_doc_ != docs_.front_doc() || !lsp_doc_) return later();
    Doc& d = *docs_.front_doc();
    const bool cells = lsp_->has_cells(d.id);  // (a note's: each cell's definitions counted by its own server, wherever the cursor is)
    if (!cells && !lsp_->ready()) return later();
    // (Counts: none while clangd knows the open files only, which would count those alone.)
    const bool counts = workspace_.config().lsp_ref_counts && (cells ? lsp_->can_count(d.id) : lsp_->can_references() && !lsp_->partial() && (workspace_.config().lsp_ref_counts_set || !references_unindexed(lsp_->server_name())));
    const bool lenses = workspace_.config().lsp_code_lenses && lsp_->can_lens(d.id);
    if (!counts && !lenses) return later();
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
    GridSpec& g = fd.views[frame_.focus_view()].grid;
    auto counted = [](u8 kind) { return kind == 12 || kind == 6 || kind == 5 || kind == 23 || kind == 9 || kind == 11 || kind == 10; };
    // Each counted definition on show, by its name (see Assist::lens_counts).
    if (a.lens_names_doc != d.id || a.lens_names_rev != d.ed.revision() || a.lens_names_gen != d.syntax.structure_generation()) {
        a.lens_names_doc = d.id, a.lens_names_rev = d.ed.revision(), a.lens_names_gen = d.syntax.structure_generation();
        a.lens_names.clear();
        std::map<std::string, u32> seen;
        for (const SyntaxScope& sc : d.syntax.structure().scopes) {
            if (!counted(sc.kind) || sc.name_at >= d.ed.buf.size()) continue;
            std::string name = sc.name + '\x1f' + std::to_string(sc.kind);
            name += '\x1f' + std::to_string(seen[name]++);
            a.lens_names.push_back({sc.name_at, d.ed.buf.line_of(sc.name_at), std::move(name)});
        }
    }
    std::vector<const Assist::LensName*> shown;
    for (const Assist::LensName& n : a.lens_names) {
        if (n.line < g.top_line || n.line >= g.bottom()) continue;
        if (cells) {  // (its cell's server finds them, or none does)
            const std::string by = lsp_->counted_by(d.id, n.at);
            if (by.empty() || (!workspace_.config().lsp_ref_counts_set && references_unindexed(by))) continue;
        }
        shown.push_back(&n);
    }
    // (While the server says it is busy, an index being built: asked once it is done.)
    const bool busy = lsp_->progress_of(d.id) != nullptr;
    const bool due = a.lens_due_ns && now >= a.lens_due_ns;
    if (due && counts && !busy) {
        a.lens_due_ns = 0;
        for (const Assist::LensName* const n : shown) {
            if (lsp_->counts_asked() >= kInFlight) break;
            if (!a.lens_asked.insert(n->name).second) continue;
            const u64 at = last_name_part(d.ed.buf, n->at);  // (a member defined out of its class: its own count, not the class's)
            a.lens_pending[at] = n->name;
            lsp_->count_references(at, a.lens_tag);
        }
    } else if (due) {
        a.lens_due_ns = 0;
    }
    if (!a.lens_due_ns && counts && !busy)  // (more on show to ask for, or scrolled to more: asked for as the answers come, or in a moment)
        for (const Assist::LensName* const n : shown)
            if (!a.lens_asked.contains(n->name)) {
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
    for (const Assist::LensName* const n : shown)
        if (const auto it = a.lens_counts.find(n->name); it != a.lens_counts.end()) counted_sum = counted_sum * 1000003 + it->second + n->at;
    const u64 key[6] = {a.lens_rev, g.top_line, g.bottom(), counted_sum, frame_.font().generation(), server ? lsp_->lenses_generation(d.id) + 1 : 0};
    if (!std::equal(std::begin(key), std::end(key), std::begin(a.lens_key))) {
        std::copy(std::begin(key), std::end(key), std::begin(a.lens_key));
        a.lens_notes.clear();
        a.lens_cells.clear();
        a.lens_texts.clear();
        a.lens_hits.clear();
        // Each line's pieces: its definition's count first, then the server's lenses, in order.
        std::map<u64, std::vector<std::pair<std::string, Assist::LensHit>>> lines;
        for (const Assist::LensName* const def : shown) {
            const auto it = a.lens_counts.find(def->name);
            if (it == a.lens_counts.end()) continue;
            const u64 at = last_name_part(d.ed.buf, def->at), line = def->line;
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
        Font& font = frame_.font();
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
        if (std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.after(n.line); })) lens_view_notes_.push_back(n), a.lens_lines.push_back(n.line);
    g.notes = lens_view_notes_;
}

// A click on a count: those references, listed as Find references lists
// them. On a server's lens: its command run, by the server where it runs
// it, else the editor's own commands blit knows (showing references).
bool LspFeature::lens_click(const SDL_MouseButtonEvent& b) {
    Assist& a = *assist_;
    if (b.button != SDL_BUTTON_LEFT || a.lens_hits.empty() || a.lens_doc != docs_.front_doc()->id || a.lens_rev != docs_.front_doc()->ed.revision() || !lsp_->ready()) return false;
    const int px = static_cast<int>(b.x * frame_.density()), py = static_cast<int>(b.y * frame_.density());
    if (py < frame_.front_split().text_y || py >= frame_.front_split().y1 || px < frame_.front_split().text_x || px >= frame_.front_split().x1) return false;
    u64 line = 0;
    u32 col = 0;
    frame_.point_line_col(b.x, b.y, &line, &col);
    if (!std::ranges::binary_search(a.lens_lines, line)) return false;
    for (size_t i = 0; i < a.lens_hits.size(); ++i) {
        const Assist::LensHit& h = a.lens_hits[i];
        if (h.line != line || col < h.col0 || col >= h.col1) continue;
        lens_run(i);
        return true;
    }
    return false;
}

// The note's i-th piece, as a click on it.
void LspFeature::lens_run(size_t i) {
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
        lens_do(docs_.front_doc()->id, h.k);
    }
}

void LspFeature::lens_do(u64 doc, size_t k) {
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
        status_.notify(l.name + " is a command of another editor's, which blit does not have", 1);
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
bool LspFeature::client_command(const std::string& command, u32 server) {
    json::Doc doc;
    if (!doc.parse(command)) return false;
    const json::Value v = doc.root();
    const std::string name(v["command"].str());
    const json::Value args = v["arguments"];
    if (name == "blit.addLibrary") {  // (blit's own fix for a header not found: lsp_headers_missing)
        board_.lib_add(std::string(args.at(0).str()));
        return true;
    }
    if (name == "blit.signature") {  // (a declaration and its definition made to match: appsigsync.cpp)
        code_.signature_run(args.at(0).str());
        return true;
    }
    if (name == "blit.addPackage") {  // (blit's own fix for an import not resolved: lsp_imports_missing)
        python_.py_add_dependency(std::string(args.at(0).str()));
        return true;
    }
    if (name == "blit.openRule") {  // (a problem's rule explained: its codeDescription.href)
        panels_.open_link_outside(std::string(args.at(0).str()));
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
        if (items.empty()) return status_.notify("Nothing to choose from"), true;
        std::string prompt(pick["placeholder"].str());
        if (prompt.empty()) prompt = "Choose";
        status_.choose(prompt, std::move(items), [this, values, then, server](int i) {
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
        if (!found) return status_.notify("slang.showLocation names no place", 1), true;
        lsp_go_place(p.path, p.line, p.col, lsp_->counts_utf16(server));
        return true;
    }
    if (name == "slang.showInHierarchy") {
        const json::Value a0 = args.at(0);
        const std::string path(a0.is_string() ? a0.str() : a0["hierPath"].is_string() ? a0["hierPath"].str() : a0["path"].str());
        if (path.empty()) return status_.notify("slang.showInHierarchy names no path", 1), true;
        hdl_tools_.hdl_go_path(path);
        return true;
    }
    return false;
}

// Run a language server command…: one of the commands the file's servers
// run, with arguments typed as JSON (none: an empty list); its answer comes
// to command_answer().
void LspFeature::lsp_run_command() {
    const std::vector<std::pair<std::string, u32>> list = lsp_->commands();
    if (list.empty()) return status_.notify(lsp_->ready() ? lsp_->server_name() + " runs no commands" : "No language server for this file");
    std::vector<std::string> items;
    const u32 own = list.front().second;
    for (const auto& [name, server] : list) items.push_back(name + (server == own ? std::string() : "  " + lsp_->server_shown(server)));
    status_.choose("Run a language server command", std::move(items), [this, list](int i) {
        if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
        const auto [name, server] = list[static_cast<size_t>(i)];
        status_.ask("Arguments of " + name + " (JSON: a list, or values with commas)", {}, [this, name, server](const std::string& typed) -> std::string {
            std::string args = typed;
            while (!args.empty() && args.back() == ' ') args.pop_back();
            json::Doc d, several;
            if (args.empty()) args = "[]";
            else if (d.parse(args) && d.root().is_array()) {}  // (a list: the arguments)
            else if (several.parse("[" + args + "]")) args = "[" + args + "]";  // (one value, or several with commas)
            else return "Not JSON: " + typed;
            std::string cmd = R"({"command":)";
            json::quote(cmd, name);
            cmd += R"(,"arguments":)" + args + "}";
            if (!lsp_->run_command(cmd, server)) return status_.notify(name + " was not run: its language server is not up", 1), std::string();
            if (auto then = std::exchange(assist_->command_then, {})) then({}, true);  // (blit's own, asked before it: its answer will not come)
            assist_->command_asked = name;
            assist_->command_server = server;
            return {};
        });
    });
}

// A command one of the file's servers runs (slang-server's slang.getScope),
// run by blit for its answer, which goes to `then` (on the main thread).
// False if none of them runs it, or one is still being answered.
bool LspFeature::lsp_ask_command(const std::string& name, const std::string& args, std::function<void(const std::string& result, bool failed)> then) {
    if (!assist_ || !assist_->command_asked.empty()) return false;
    for (const auto& [n, server] : lsp_->commands()) {
        if (n != name) continue;
        std::string cmd = R"({"command":)";
        json::quote(cmd, name);
        cmd += R"(,"arguments":)" + args + "}";
        if (!lsp_->run_command(cmd, server)) return false;
        assist_->command_asked = name;
        assist_->command_server = server;
        assist_->command_then = std::move(then);
        return true;
    }
    return false;
}

// A command's answer: the places it names, to choose from (one: gone to),
// else what it said.
void LspFeature::command_answer(const std::string& name, const std::string& result, bool failed, bool utf16) {
    if (failed) return status_.notify(name + ": " + (result.empty() ? std::string("failed") : result), 1);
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
    status_.notify(name + ": " + said);
}

// A file saved: what refers to what may have changed.
void LspFeature::lens_saved() {
    if (assist_) assist_->lens_reask = true;
}

// (Tests: lspwait.) Something asked of the language servers not answered,
// or due to be asked once the cursor has rested or typing has paused (the
// uses of the name at the cursor, the hints and colours on show). The
// reference counts are lensdump's own to wait for.
bool LspFeature::format_pending() const { return assist_->format_pending; }
bool LspFeature::lsp_waiting() const { return assist_ && assist_->waiting; }

bool LspFeature::lsp_asking() const {
    const Assist& a = *assist_;
    return code_.lsp_soon_due() || lsp_->asking() || a.uses_due_ns || a.extras_due_ns || a.waiting;
}

// Counts due to be asked for, or asked for and not yet answered.
bool LspFeature::lens_waiting() const {
    const Assist& a = *assist_;
    return a.lens_due_ns || !a.lens_pending.empty() || lsp_->asking();
}

// For the tests: the counts drawn in the split in front, or none.
std::string LspFeature::lens_dump() {
    Assist& a = *assist_;
    std::string out;
    for (const std::string& t : a.lens_texts) out += (out.empty() ? "" : " | ") + t;
    return out.empty() ? "no counts" : out;
}

// The language servers' watched files, looked at on the job queue: the
// folders' files first read (seed), then the folders heard of looked at
// again, by one job at a time, on a lane of their own.
struct LspFeature::FilesUi {
    std::mutex mu;
    std::vector<std::string> seed, dirs, trees;  // what is to be looked at
    std::vector<FileChange> out;                 // what was found
    std::vector<std::string> seeded;             // (the main thread's: the roots asked for)
    FileSnapshots snaps;                         // (its jobs': they run one at a time)
    bool queued = false;                         // (under mu) a job is posted that has not yet taken what is to be looked at
    bool later = false;                          // (under mu) one is, for the folders that could not be read
    JobLane lane{"lsp:files"};                   // (last: closed before what its jobs use goes)

    // (Under mu.) A job, if none is queued: those posted are not
    // superseded, as each takes what is there when it starts.
    void more() {
        if (queued) return;
        queued = true;
        lane.post([this](const CancelToken& t) { look(t); }, {.priority = Priority::kBackground, .supersede = false});
    }
    void look(const CancelToken& t) {
        static const std::vector<std::string> kSkip = {"node_modules", ".cache", "__pycache__", ".mypy_cache", ".pytest_cache", ".ruff_cache"};
        std::vector<std::string> seed_now, dirs_now, trees_now;
        {
            std::lock_guard l(mu);
            queued = false;
            seed_now.swap(seed);
            dirs_now.swap(dirs);
            trees_now.swap(trees);
        }
        for (const std::string& r : seed_now) snaps.seed(r, kSkip, 200'000, t.stop());
        if (t.cancelled()) return;
        for (const std::string& tr : trees_now)
            for (std::string& d : snaps.under(tr))
                if (std::ranges::find(dirs_now, d) == dirs_now.end()) dirs_now.push_back(std::move(d));
        std::vector<FileChange> found = snaps.look(dirs_now);
        if (std::lock_guard l(mu); snaps.missed() && !std::exchange(later, true))
            lane.post([this](const CancelToken& t2) {
                {
                    std::lock_guard l2(mu);
                    later = false;
                }
                look(t2);
            }, {.priority = Priority::kBackground, .supersede = false, .delay_ms = 5000});
        if (found.empty()) return;
        {
            std::lock_guard l(mu);
            for (FileChange& c : found) out.push_back(std::move(c));
        }
        post_wake(Wake::kLspFiles);
    }
};

void LspFeature::lsp_files_watch() {
    if (!lsp_->watches_files()) return;
    if (!files_) files_ = std::make_shared<FilesUi>();
    std::vector<std::string> roots = lsp_->watched_roots();
    std::erase_if(roots, [&](const std::string& r) { return std::ranges::find(files_->seeded, r) != files_->seeded.end(); });
    if (roots.empty()) return;
    for (const std::string& r : roots) files_->seeded.push_back(r);
    std::lock_guard l(files_->mu);
    for (const std::string& r : roots) files_->seed.push_back(r);
    files_->more();
}

void LspFeature::lsp_files_heard(const std::vector<std::string>& dirs, const std::vector<std::string>& trees) {
    if (!files_ || (dirs.empty() && trees.empty())) return;
    std::lock_guard l(files_->mu);
    for (const std::string& d : dirs)
        if (std::ranges::find(files_->dirs, d) == files_->dirs.end()) files_->dirs.push_back(d);
    for (const std::string& d : trees) files_->trees.push_back(d);
    files_->more();
}

void LspFeature::lsp_files_done() {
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
void LspFeature::lsp_restart() {
    Assist& a = *assist_;
    stop_lsp();
    a.failed.clear();
    a.tried.clear();
    lsp_->forgive_cells();
    a.said_missing.clear();
    lsp_->shutdown();
    start_lsp();
    status_.notify(workspace_.config().lsp ? "Language servers started again" : "Language servers are off (lsp.enabled in Settings)");
}

// "Restart this file's language server": that one alone stopped (if it
// runs) and started again, forgiven if it had stopped too often; the
// other servers, the other projects' too, go on as they are.
void LspFeature::lsp_restart_one() {
    if (!workspace_.config().lsp) return status_.notify("Language servers are off (lsp.enabled in Settings)");
    Doc* d = docs_.front_doc();
    stop_lsp(true);
    const std::string name = lsp_->restart(d->id);
    assist_->tried.clear();
    lsp_->forgive_cells();
    start_lsp();
    status_.notify(name.empty() ? "No language server for this file" : name + " started again", name.empty() ? 1 : 0);
}

void LspFeature::lsp_restart_server(const std::string& shown, const std::string& root, bool say) {
    stop_lsp(true);
    const bool any = lsp_->restart_server(shown, root);
    assist_->tried.clear();
    lsp_->forgive_cells();
    start_lsp();
    if (any && say) status_.notify(shown + " started again");
}

// "Stop or start a language server": each running one to stop, the front
// file's first, and each that stopped to start again.
void LspFeature::lsp_stop_choose() {
    if (!workspace_.config().lsp) return status_.notify("Language servers are off (lsp.enabled in Settings)");
    struct Row {
        std::string shown, root;
        bool stop = true;
    };
    std::vector<Row> rows;
    for (const Lsp::ServerRow& r : lsp_->server_rows()) rows.push_back({r.shown, r.root});
    const Doc* const front = docs_.front_doc();
    if (const std::string* mine = lsp_->server_of(front->id)) {
        const std::string path = is_remote(front->ed.path) ? front->ed.path : full_path(front->ed.path);
        std::ranges::stable_partition(rows, [&](const Row& r) { return r.shown == *mine && path.starts_with(r.root + "/"); });
    }
    for (const Lsp::Down& d : lsp_->downs())
        if (!d.crashed || d.held || !d.due) rows.push_back({d.shown, d.root, d.crashed && !d.held});  // (one in its pause: not to come back)
    if (rows.empty()) return status_.notify("No language server is running");
    std::vector<std::string> names, roots;
    for (const Row& r : rows) {
        names.push_back((r.stop ? "Stop " : "Start ") + r.shown + " (" + std::string(path_base(r.root)) + ")");
        roots.push_back(is_remote(r.root) ? r.root : tilde_path(r.root));
    }
    status_.choose("Stop or start a language server", std::move(names), [this, rows](int i) {
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        const Row& r = rows[static_cast<size_t>(i)];
        r.stop ? lsp_stop_server(r.shown, r.root) : lsp_restart_server(r.shown, r.root);
    });
    status_.find_notes(std::move(roots));
}

void LspFeature::lsp_stop_server(const std::string& shown, const std::string& root) {
    stop_lsp(true);
    const bool any = lsp_->hold_server(shown, root);
    start_lsp();
    if (!any) return status_.notify(shown + " is not running");
    status_.notify_act(shown + " stopped for " + std::string(path_base(root)) + ", until you start it again", 0, "Start", [this, shown, root] { lsp_restart_server(shown, root); });
}

// A click on the status bar's "clangd (stopped)": start it again, its log,
// or every server's state.
void LspFeature::lsp_down_choose() {
    const Lsp::Down* d = lsp_->down_of(docs_.front_doc()->id);
    if (!d) return code_.servers_show();
    const std::string name = d->name, shown = d->shown, root = d->root;
    std::vector<std::string> rows = {(d->by_hand ? "Start " : "Restart ") + shown, "Show " + shown + "'s log", "Show the language servers"};
    if (d->crashed && !d->held) rows.push_back("Stop " + shown + " (it is about to start again)");
    status_.choose(d->why.empty() ? shown : d->why, std::move(rows), [this, name, shown, root](int i) {
        if (i == 0) lsp_restart_one();
        else if (i == 1) lsp_log_of(name);
        else if (i == 2) code_.servers_show();
        else if (i == 3) lsp_stop_server(shown, root);
    });
}

std::vector<std::string> LspFeature::lsp_failed() const {
    std::vector<std::string> out = assist_ ? assist_->failed : std::vector<std::string>();
    for (const Lsp::Down& d : lsp_->downs())
        if (d.remote.empty() && (!d.crashed || d.held)) out.push_back(d.shown);
    return out;
}

// "Show the language server's log": the log of the server the file in
// front has (else the last one started, or the one it went without),
// opened as a file.
void LspFeature::lsp_log() {
    std::string name = lsp_->attached() ? lsp_->server_name() : std::string();
    if (const Lsp::Down* d = name.empty() ? lsp_->down_of(docs_.front_doc()->id) : nullptr) name = d->name;
    if (const size_t at = name.find('@'); at != std::string::npos) name.resize(at);  // (another machine's: name@host)
    if (name.empty()) return status_.notify("No language server for this file", 1);
    lsp_log_of(name);
}

void LspFeature::lsp_log_of(const std::string& name) {
    const std::string path = Lsp::log_path(name);
    if (fs_kind(path) != 1) return status_.notify("No log of " + name + " yet", 1);
    docs_.open_file(path, true);
}
// ---------------------------------------------------------------- paths

// Vim's Ctrl-X Ctrl-F in Insert mode: the path before the cursor
// completed from its folder (one written from / or ~/ from there, else
// from the file's own folder), a folder's name with its slash.
void LspFeature::complete_path() {
    Assist& a = *assist_;
    Editor& ed = docs_.front_doc()->ed;
    const u64 cur = ed.cursor();
    u64 start = cur;
    char b;
    auto path_byte = [](char c) { return word_byte(static_cast<u8>(c)) || c == '/' || c == '.' || c == '-' || c == '~' || c == '+' || c == '@'; };
    while (start > 0 && cur - start < 1000 && ed.buf.read(start - 1, &b, 1) == 1 && path_byte(b)) --start;
    const std::string typed = ed.buf.text(start, cur - start);
    const size_t slash = typed.rfind('/');
    std::string dir = slash == std::string::npos ? std::string() : typed.substr(0, slash + 1);
    const std::string here = docs_.front_doc()->ed.path.empty() ? std::string() : full_path(docs_.front_doc()->ed.path);
    if (dir.starts_with("~/")) {
        dir = from_tilde(dir);
    } else if (!dir.starts_with('/')) {
        const std::string* root = workspace_.open_folder();
        const std::string base = !here.empty() ? here.substr(0, here.rfind('/')) : root ? *root : workspace_.default_workdir();
        dir = base + "/" + dir;
    }
    if (is_remote(dir)) return status_.notify("Ctrl-X Ctrl-F completes paths on this machine", 1);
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
    a.note_names = false;
    a.shown.clear();
    for (u32 i = 0; i < a.own_items.size(); ++i) a.shown.push_back({i, 0});
    if (a.shown.empty() || (a.shown.size() == 1 && a.own_items[0].insert == name)) {
        lsp_close(kPopCompletion);
        return status_.notify("No file in " + dir + (name.empty() ? std::string() : " starts with " + name), 1);
    }
    a.comp_serial = comp_items_serial();
    a.sel = a.top = 0;
    a.moved = false;
    a.asked = true;  // (Return takes the first)
    a.comp_open = true;
    status_.redraw();
}

}  // namespace blit
