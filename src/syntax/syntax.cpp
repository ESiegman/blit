#include "syntax.hpp"
#include "fnv.hpp"
#include "owngrammars.hpp"

#include <tree_sitter/api.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <numeric>
#include <unordered_map>

#include "commonregex.hpp"
#include "config.hpp"
#include "grammars.hpp"
#include "match.hpp"
#include "matlab.hpp"
#include "qos.hpp"
#include "regex.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#endif
#if defined(__APPLE__)
#include <malloc/malloc.h>
#endif

namespace blit {

namespace {

// ---------------------------------------------------------------- tree-sitter's memory

#if defined(__APPLE__)
// Compiling a highlight query has tree-sitter ask for a table of 4.4 MB for
// a moment, five at once while the query is compiled in parts. macOS's
// malloc keeps memory that size, once given back, as it was: 21 MB that the
// program held for the rest of its life (a quarter of what it holds when
// idle). Blocks that large are taken from the system directly, and go back
// to it when freed. Each has its size in front of it; one of them is told by
// where it starts in a page and by malloc not knowing it.
constexpr size_t kBig = 1u << 20;
constexpr uintptr_t kHead = 16;
bool ts_big(void* p) { return p && (reinterpret_cast<uintptr_t>(p) & 0x3FFF) == kHead && malloc_size(p) == 0; }
size_t ts_big_size(void* p) { return *reinterpret_cast<size_t*>(static_cast<char*>(p) - kHead); }
void* ts_big_alloc(size_t n) {
    void* m = mmap(nullptr, n + kHead, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);  // (zeroed, page aligned)
    if (m == MAP_FAILED) return nullptr;
    *static_cast<size_t*>(m) = n;
    return static_cast<char*>(m) + kHead;
}
void ts_big_free(void* p) { munmap(static_cast<char*>(p) - kHead, ts_big_size(p) + kHead); }
void* ts_alloc(size_t n) { return n >= kBig ? ts_big_alloc(n) : std::malloc(n); }
void* ts_zalloc(size_t count, size_t size) { return count * size >= kBig ? ts_big_alloc(count * size) : std::calloc(count, size); }
void ts_release(void* p) {
    if (ts_big(p)) ts_big_free(p);
    else std::free(p);
}
void* ts_resize(void* p, size_t n) {
    const bool big = ts_big(p);
    if (!big && n < kBig) return std::realloc(p, n);
    if (big && n >= kBig && n <= ts_big_size(p)) return p;
    void* q = ts_alloc(n);
    if (q && p) std::memcpy(q, p, std::min(n, big ? ts_big_size(p) : malloc_size(p)));
    if (q) ts_release(p);
    return q;
}
// (Before tree-sitter is first used: at start.)
const bool ts_allocator_set = (ts_set_allocator(ts_alloc, ts_zalloc, ts_resize, ts_release), true);
#endif

constexpr u8 kSkip = 0xFF;  // a capture that is not a colour (@spell, @_internal, ...)
// The styles a bracket gets by how deep it is, round and round.
constexpr const char* kBracketStyles[] = {"bracket.0", "bracket.1", "bracket.2"};
constexpr u32 kBracketDepths = 3;
// The syntax thread's stack, and how deep shape() walks into a tree by
// recursion on it: a level takes two calls (well under 4 KB with the
// sanitizers' larger frames), and code is rarely more than a few hundred
// deep (each `else if` of a chain is two levels). Generated code a
// thousand parentheses deep and more once ran the system's 512 KB out and
// crashed blit; past kMostLevels the rest of a node is left unseen.
constexpr size_t kSyntaxStack = 64u << 20;
constexpr u32 kMostLevels = 8192;

// ---------------------------------------------------------------- files and folders

bool file_exists(const std::string& path) {
#if defined(_WIN32)
    return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

bool read_file(const std::string& path, std::string* out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char buf[8192];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out->append(buf, n);
    std::fclose(f);
    return true;
}

// Where grammars and queries are looked for: folders from the settings, then
// the one beside init.lua (for grammars put there by hand), then the one
// blit installs into, then the release's own beside the program (see
// grammars.hpp). The installed copy of `lang` is passed over where the
// release carries a newer one than it.
std::vector<std::string> search_dirs(const std::vector<std::string>& extra, const char* sub, const std::string& lang, const SyntaxOptions& o) {
    std::vector<std::string> d = extra;
    const std::string cfg = default_init_path();
    const size_t slash = cfg.find_last_of("/\\");
    if (slash != std::string::npos) d.push_back(cfg.substr(0, slash + 1) + sub);
    const std::string carried = bundled_grammar_dir();
    if (carried.empty() || !grammar_superseded(o.grammars, lang)) d.push_back(grammar_dir() + "/" + sub);
    if (!carried.empty()) d.push_back(carried + "/" + sub);
    return d;
}

std::vector<std::string> parser_dirs(const std::string& lang, const SyntaxOptions& o) { return search_dirs(o.parser_dirs, "parsers", lang, o); }

std::vector<std::string> query_dirs(const std::string& lang, const SyntaxOptions& o) { return search_dirs(o.query_dirs, "queries", lang, o); }

// The language whose grammar a language uses: its own, or an alias's.
const std::string& parser_of(const std::string& lang, const SyntaxOptions& o) {
    for (const auto& [name, parser] : o.parsers)
        if (name == lang) return parser;
    return lang;
}

std::string find_parser(const std::string& lang, const SyntaxOptions& o) {
    for (const std::string& dir : parser_dirs(lang, o))
        for (const char* ext : {".so", ".dylib", ".dll"}) {
            std::string p = dir + "/" + lang + ext;
            if (file_exists(p)) return p;
        }
    return {};
}

// ---------------------------------------------------------------- grammars

// Grammars are shared libraries exporting tree_sitter_<name>(). Once loaded
// they stay loaded.
const TSLanguage* load_language(const std::string& lang, const SyntaxOptions& o, std::string* err) {
    static std::mutex mu;
    static std::map<std::string, const TSLanguage*> loaded;
    std::lock_guard lk(mu);
    if (auto it = loaded.find(lang); it != loaded.end()) return it->second;

    const std::string path = find_parser(lang, o);
    if (const OwnGrammar* own = path.empty() ? own_grammar(lang) : nullptr) return loaded[lang] = own->language();
    if (path.empty()) {
        *err = "no tree-sitter grammar installed for " + lang;
        return nullptr;
    }
    const std::string symbol = grammar_symbol(lang);
#if defined(_WIN32)
    HMODULE lib = LoadLibraryA(path.c_str());
    void* fn = lib ? reinterpret_cast<void*>(GetProcAddress(lib, symbol.c_str())) : nullptr;
#else
    void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    void* fn = lib ? dlsym(lib, symbol.c_str()) : nullptr;
#endif
    if (!fn) {
        *err = "cannot load grammar " + path;
        return nullptr;
    }
    const TSLanguage* l = reinterpret_cast<const TSLanguage* (*)()>(fn)();
    const u32 abi = l ? ts_language_abi_version(l) : 0;
    if (abi < TREE_SITTER_MIN_COMPATIBLE_LANGUAGE_VERSION || abi > TREE_SITTER_LANGUAGE_VERSION) {
        *err = "grammar " + path + " was built for another tree-sitter version";
        return nullptr;
    }
    loaded[lang] = l;
    return l;
}

// ---------------------------------------------------------------- query text

// Reads <dir>/<lang>/highlights.scm from the first folder at or after
// `from` that has it, with any "; inherits: a,b" parents in front, and
// after it the language's own highlights-more.scm, which a language that
// inherits from it does not get.
bool load_query(const std::string& lang, const std::vector<std::string>& dirs, size_t from, std::string* out, int depth) {
    if (depth > 6) return false;
    std::string text;
    size_t d = from;
    for (; d < dirs.size(); ++d)
        if (read_file(dirs[d] + "/" + lang + "/highlights.scm", &text)) break;
    if (d == dirs.size()) return false;

    // Leading comment lines may name languages whose queries come first.
    size_t at = 0;
    while (at < text.size() && text[at] == ';') {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view line(text.data() + at, nl - at);
        const size_t key = line.find("inherits:");
        if (key != std::string_view::npos) {
            std::string name;
            for (char c : std::string(line.substr(key + 9)) + ",") {
                if (c == ',') {
                    if (!name.empty()) load_query(name, dirs, 0, out, depth + 1);  // optional ones may be missing
                    name.clear();
                } else if (c != ' ' && c != '(' && c != ')' && c != '\r' && c != '\t') {
                    name += c;
                }
            }
        }
        at = nl + 1;
    }
    *out += text;
    *out += '\n';
    if (depth == 0 && read_file(dirs[d] + "/" + lang + "/highlights-more.scm", &text)) *out += text + '\n';
    return true;
}

// Walks query text outside strings and comments. `on_pattern(offset)` is
// called where each top-level pattern starts, `on_capture(name)` for each
// @capture.
template <class OnPattern, class OnCapture>
void scan_query(std::string_view s, OnPattern&& on_pattern, OnCapture&& on_capture) {
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == ';') {
            while (i < s.size() && s[i] != '\n') ++i;
        } else if (c == '"') {
            if (depth == 0) on_pattern(i);
            for (++i; i < s.size() && s[i] != '"'; ++i)
                if (s[i] == '\\') ++i;
        } else if (c == '(' || c == '[') {
            if (depth++ == 0) on_pattern(i);
        } else if (c == ')' || c == ']') {
            --depth;
        } else if (c == '@') {
            size_t j = i + 1;
            while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_' || s[j] == '.' || s[j] == '-')) ++j;
            on_capture(s.substr(i + 1, j - i - 1));
            i = j - 1;
        }
    }
}

// Style id for a capture name: 0 clears (@none), kSkip is not a colour.
u8 style_of(std::string_view name, const std::vector<std::string>& names) {
    if (name == "none") return 0;
    if (name.empty() || name[0] == '_' || name == "spell" || name == "nospell" || name.starts_with("conceal")) return kSkip;
    const size_t id = static_cast<size_t>(std::find(names.begin(), names.end(), name) - names.begin());
    return id < names.size() ? static_cast<u8>(id) : kSkip;
}

// ---------------------------------------------------------------- compiled queries

struct Pred {
    enum Kind : u8 { kEq, kAnyOf, kLua, kRegex, kVim, kContains, kAncestor, kParent } kind;
    bool negate = false;
    bool any = false;            // one matching node is enough (default: all must match)
    bool other_capture = false;  // kEq against another capture's text
    u32 capture = 0, capture2 = 0;
    std::vector<std::string> args;
    std::vector<Regex> regex;
    std::shared_ptr<const VimRegex> vim;  // (kVim's)
};

struct Pattern {
    std::vector<Pred> preds;
    int priority = 100;
    bool disabled = false;  // has a predicate blit cannot evaluate
};

// One compiled query: the whole highlights file, or a slice of its patterns.
// Immutable once built, so any number of documents can share it.
struct QuerySet {
    TSQuery* query = nullptr;
    std::vector<u8> capture_style;  // per query capture: style id, 0 for @none, or kSkip
    std::vector<Pattern> patterns;
    u32 pattern_base = 0;  // index of its first pattern within the whole file

    QuerySet() = default;
    QuerySet(QuerySet&& o) noexcept
        : query(o.query), capture_style(std::move(o.capture_style)), patterns(std::move(o.patterns)), pattern_base(o.pattern_base) {
        o.query = nullptr;
    }
    QuerySet& operator=(QuerySet&&) = delete;
    ~QuerySet() {
        if (query) ts_query_delete(query);
    }
};

void compile_predicates(QuerySet& qs) {
    TSQuery* query = qs.query;
    const u32 npat = ts_query_pattern_count(query);
    qs.patterns.resize(npat);
    for (u32 pi = 0; pi < npat; ++pi) {
        u32 nsteps = 0;
        const TSQueryPredicateStep* steps = ts_query_predicates_for_pattern(query, pi, &nsteps);
        Pattern& pat = qs.patterns[pi];
        for (u32 at = 0; at < nsteps;) {
            u32 end = at;
            while (end < nsteps && steps[end].type != TSQueryPredicateStepTypeDone) ++end;
            auto str = [&](u32 k) {
                u32 len = 0;
                const char* s = ts_query_string_value_for_id(query, steps[k].value_id, &len);
                return std::string(s, len);
            };
            if (end > at && steps[at].type == TSQueryPredicateStepTypeString) {
                std::string name = str(at);
                if (name == "set!") {
                    if (end - at == 3 && steps[at + 1].type == TSQueryPredicateStepTypeString && str(at + 1) == "priority")
                        pat.priority = std::clamp(std::atoi(str(at + 2).c_str()), 0, 255);
                } else if (name.ends_with("!")) {
                    // other directives (offsets, conceal) do not change colours
                } else if (name == "is-not?" || name == "is?") {
                    // Properties of a node, of which grammars use one:
                    // "local", for names a locals query has seen defined.
                    // blit runs no locals query, so nothing is ever local:
                    // "is-not? local" always holds, "is? local" never does.
                    if (name == "is?") pat.disabled = true;
                } else if (end - at >= 3 && steps[at + 1].type == TSQueryPredicateStepTypeCapture) {
                    Pred p{};
                    if (name.starts_with("not-")) {
                        p.negate = true;
                        name.erase(0, 4);
                    }
                    if (name.starts_with("any-") && name != "any-of?") {
                        p.any = true;
                        name.erase(0, 4);
                    }
                    p.capture = steps[at + 1].value_id;
                    bool known = true;
                    if (name == "eq?") p.kind = Pred::kEq;
                    else if (name == "any-of?") p.kind = Pred::kAnyOf;
                    else if (name == "lua-match?") p.kind = Pred::kLua;
                    else if (name == "match?") p.kind = Pred::kRegex;
                    else if (name == "vim-match?") p.kind = Pred::kVim;
                    else if (name == "contains?") p.kind = Pred::kContains;
                    else if (name == "has-ancestor?") p.kind = Pred::kAncestor;
                    else if (name == "has-parent?") p.kind = Pred::kParent;
                    else known = false;
                    for (u32 k = at + 2; k < end && known; ++k) {
                        if (steps[k].type == TSQueryPredicateStepTypeCapture) {
                            if (p.kind == Pred::kEq && k == at + 2) {
                                p.other_capture = true;
                                p.capture2 = steps[k].value_id;
                            } else {
                                known = false;
                            }
                        } else {
                            p.args.push_back(str(k));
                        }
                    }
                    if (known && p.kind == Pred::kRegex) {
                        for (const std::string& a : p.args) {
                            p.regex.emplace_back(a);
                            known = known && p.regex.back().ok();
                        }
                    }
                    if (known && p.kind == Pred::kVim && !p.args.empty()) {
                        // ("Very magic" unless the pattern says otherwise, as Neovim reads it: "(a|b)+" there needs no \.)
                        const std::string& a = p.args[0];
                        const bool says = a.size() >= 2 && a[0] == '\\' && std::string_view("vmMV").find(a[1]) != std::string_view::npos;
                        std::string error;
                        p.vim = VimRegex::compile(says ? a : "\\v" + a, {}, &error);
                        known = p.vim != nullptr;
                    }
                    if (known && (p.other_capture || !p.args.empty())) pat.preds.push_back(std::move(p));
                    else pat.disabled = true;
                } else {
                    pat.disabled = true;  // a test in a shape blit does not know
                }
            }
            at = end + 1;
        }
    }
}

bool compile_set(const TSLanguage* language, std::string_view src, const std::vector<std::string>& names, u32 base,
                 QuerySet* out, u32* err_off) {
    TSQueryError err_type = TSQueryErrorNone;
    out->query = ts_query_new(language, src.data(), static_cast<u32>(src.size()), err_off, &err_type);
    if (!out->query) return false;
    const u32 ncap = ts_query_capture_count(out->query);
    out->capture_style.resize(ncap);
    for (u32 i = 0; i < ncap; ++i) {
        u32 len = 0;
        const char* s = ts_query_capture_name_for_id(out->query, i, &len);
        out->capture_style[i] = style_of(std::string_view(s, len), names);
    }
    out->pattern_base = base;
    compile_predicates(*out);
    return true;
}

// Everything compiled for one language, shared by all documents in it and
// kept for the life of the program. Compiling happens on background threads;
// users wait on `cv` for whichever of the two forms they can use.
//
// Why two forms: compiling a big highlight query in one piece is slow (the
// C++ one takes about 100 ms), and tree-sitter cannot do it in parallel. Cut
// into a few slices it compiles on several threads in under half the time,
// but running several queries costs a tree walk each, so the slices are only
// a stopgap until the whole query is ready.
struct Bundle {
    const TSLanguage* language = nullptr;
    bool verilog = false;  // (SystemVerilog's grammar: its structure from a table, structure_sv)
    bool tablegen = false, gccmd = false;  // (compiler definition files: what defines what from a table)
    bool matlab = false;   // (MATLAB's: its definitions have no body field, its sections no brackets)
    std::vector<std::string> names{""};  // style names; index = style id
    std::mutex mu;
    std::condition_variable cv;
    bool whole_done = false, parts_done = false;
    bool parts_usable = true;     // false once the whole query turned out to come from another file
    std::vector<QuerySet> whole;  // one entry when it compiled
    std::vector<QuerySet> parts;  // the slices, when all of them compiled
    std::string error;
};

std::shared_ptr<Bundle> get_bundle(const std::string& lang, const SyntaxOptions& opt, std::string* err) {
    static std::mutex mu;
    static std::map<std::string, std::shared_ptr<Bundle>> bundles;
    std::string key = lang + '\n' + static_cast<char>('0' + opt.compile);
    for (const std::string& d : opt.parser_dirs) key += '\n' + d;
    for (const std::string& d : opt.query_dirs) key += '\n' + d;
    std::lock_guard lk(mu);
    if (auto it = bundles.find(key); it != bundles.end()) return it->second;

    auto b = std::make_shared<Bundle>();
    b->language = load_language(lang, opt, err);
    b->verilog = lang == "systemverilog" || lang == "verilog" || parser_of(lang, opt) == "systemverilog";
    b->tablegen = lang == "tablegen";
    b->gccmd = lang == "gccmd";
    b->matlab = lang == "matlab" || parser_of(lang, opt) == "matlab";
    if (!b->language) return nullptr;

    // Every folder's version of the query, best first. Later ones are only
    // tried if an earlier one does not fit the grammar.
    const std::vector<std::string> dirs = query_dirs(lang, opt);
    auto sources = std::make_shared<std::vector<std::string>>();
    std::string first_dir;
    for (size_t d = 0; d < dirs.size(); ++d) {
        if (!file_exists(dirs[d] + "/" + lang + "/highlights.scm")) continue;
        std::string src;
        if (load_query(lang, dirs, d, &src, 0)) {
            if (sources->empty()) first_dir = dirs[d];
            sources->push_back(std::move(src));
        }
    }
    if (const OwnGrammar* own = sources->empty() ? own_grammar(lang) : nullptr) sources->emplace_back(own->highlights);
    if (sources->empty()) {
        *err = "no highlight query installed for " + lang;
        return nullptr;
    }
    auto collect_names = [](std::string_view src, std::vector<std::string>* names) {
        names->assign(1, "");
        scan_query(src, [](size_t) {}, [&](std::string_view name) {
            if (name == "none" || name.empty() || name[0] == '_' || name == "spell" || name == "nospell" || name.starts_with("conceal")) return;
            if (names->size() < 250 && std::find(names->begin(), names->end(), name) == names->end()) names->emplace_back(name);
        });
        for (const char* style : kBracketStyles)  // (brackets by depth: painted by the worker, not the query)
            if (std::find(names->begin(), names->end(), style) == names->end()) names->emplace_back(style);
    };
    collect_names(sources->front(), &b->names);

    // The slices: consecutive runs of top-level patterns of the first source.
    std::vector<size_t> starts;
    scan_query(sources->front(), [&](size_t at) { starts.push_back(at); }, [](std::string_view) {});
    const unsigned hw = std::thread::hardware_concurrency();
    u32 nparts = opt.compile == SyntaxOptions::kWholeOnly ? 0 : hw >= 8 ? 4 : hw >= 4 ? 2 : 0;
    if (opt.compile == SyntaxOptions::kPartsOnly) nparts = 4;
    if (starts.size() < nparts * 4) nparts = 0;
    if (nparts == 0) b->parts_done = true;
    if (opt.compile == SyntaxOptions::kPartsOnly && nparts > 0) b->whole_done = true;
    const auto names0 = std::make_shared<const std::vector<std::string>>(b->names);

    if (!b->whole_done) {
        thread_start([b, sources, lang, first_dir, names0, collect_names] {
            std::vector<QuerySet> done;
            std::vector<std::string> names = *names0;
            u32 first_err = 0;
            for (size_t i = 0; i < sources->size() && done.empty(); ++i) {
                if (i > 0) collect_names((*sources)[i], &names);
                QuerySet qs;
                u32 err_off = 0;
                if (compile_set(b->language, (*sources)[i], names, 0, &qs, &err_off)) done.push_back(std::move(qs));
                else if (i == 0) first_err = err_off;
            }
            std::lock_guard lk2(b->mu);
            if (done.empty())
                b->error = "highlight query for " + lang + " in " + first_dir + " does not fit the grammar (offset " +
                           std::to_string(first_err) + ")";
            else if (names != b->names) {  // an alternative query was used: the slices do not match it
                b->names = std::move(names);
                b->parts_usable = false;  // (left in place: a document may be reading them right now)
            }
            b->whole = std::move(done);
            b->whole_done = true;
            b->cv.notify_all();
        }).detach();
    }
    if (nparts > 0) {
        auto built = std::make_shared<std::vector<QuerySet>>(nparts);
        auto left = std::make_shared<std::atomic<u32>>(nparts);
        auto ok = std::make_shared<std::atomic<bool>>(true);
        for (u32 k = 0; k < nparts; ++k) {
            const size_t p0 = starts.size() * k / nparts, p1 = starts.size() * (k + 1) / nparts;
            const size_t from = starts[p0], to = p1 < starts.size() ? starts[p1] : sources->front().size();
            thread_start([b, sources, built, left, ok, names0, k, from, to, p0, p1] {
                u32 err_off = 0;
                QuerySet& qs = (*built)[k];
                const std::string_view src(sources->front().data() + from, to - from);
                if (!compile_set(b->language, src, *names0, static_cast<u32>(p0), &qs, &err_off) ||
                    ts_query_pattern_count(qs.query) != p1 - p0)
                    ok->store(false);
                if (left->fetch_sub(1) == 1) {  // the last slice to finish hands them all over
                    std::lock_guard lk2(b->mu);
                    if (ok->load() && b->parts_usable) b->parts = std::move(*built);
                    b->parts_done = true;
                    b->cv.notify_all();
                }
            }).detach();
        }
    }
    bundles[key] = b;
    return b;
}

struct Cap {
    u32 start, end;
    u32 pattern;  // index within the whole query file
    u8 style;
    u8 priority;
};

}  // namespace

// ---------------------------------------------------------------- snapshot

void Syntax::Snapshot::index() {
    starts.resize(pieces.size());
    u32 at = 0;
    for (size_t i = 0; i < pieces.size(); ++i) {
        starts[i] = at;
        at += pieces[i].len;
    }
    size = at;
    hint = 0;
}

const char* Syntax::Snapshot::read(u32 byte, u32* len) const {
    if (byte >= size) {
        *len = 0;
        return "";
    }
    size_t i = hint;
    auto holds = [&](size_t k) { return k < pieces.size() && starts[k] <= byte && byte - starts[k] < pieces[k].len; };
    if (!holds(i)) {
        if (holds(i + 1)) ++i;  // the usual case: reading on from the previous piece
        else i = static_cast<size_t>(std::upper_bound(starts.begin(), starts.end(), byte) - starts.begin()) - 1;
        hint = i;
    }
    const u32 local = byte - starts[i];
    *len = pieces[i].len - local;
    return pieces[i].p + local;
}

void Syntax::Snapshot::copy(u32 start, u32 len, std::string* out) const {
    out->clear();
    while (len > 0) {
        u32 n;
        const char* p = read(start, &n);
        if (n == 0) break;
        n = std::min(n, len);
        out->append(p, n);
        start += n;
        len -= n;
    }
}

// ---------------------------------------------------------------- engine

// Everything the worker thread owns for one document.
struct Injections;

struct Syntax::Engine {
    std::shared_ptr<Bundle> bundle;
    TSParser* parser = nullptr;
    TSTree* tree = nullptr;
    Snapshot snap;

    const std::vector<QuerySet>* sets = nullptr;  // the whole query, or its slices
    std::vector<TSQueryCursor*> cursors;
    bool names_sent = false;
    bool failed = false;

    // For has-parent? / has-ancestor?: a cursor that stays near the last
    // node asked about, so finding a parent does not start from the root.
    TSTreeCursor walk{};
    bool walking = false;

    // Style of every byte of the highlighted range, kept between passes so a
    // small pass can update part of it.
    std::vector<u8> paint;
    u32 paint_lo = 0, paint_hi = 0;
    bool paint_valid = false;

    // A language read by a function instead (TextReader): what it is, and
    // what it gave for the text the last job was of. No tree then.
    const TextReader* reader = nullptr;
    SyntaxStructure read_shape;
    std::shared_ptr<const void> read_facts;

    std::vector<Cap> caps;
    std::string text, text2;
    std::string own_text;  // (block_at's: the text its snapshot is of)

    // Brackets' styles by depth (0: no such style), and the shape last
    // made, to go out with the colours.
    u8 bracket_style[kBracketDepths] = {};
    SyntaxStructure shaped;
    // What shape() needs to know of each kind of node, worked out from its
    // type's name the first time one is met.
    struct Kind {
        bool known = false;
        u8 definition = 0;  // see definition_kind()
        u8 fold = 0;        // 1 a comment, 2 a block, 3 a #if
        char bracket = 0;   // an anonymous node that is one bracket
        // (SystemVerilog's, from its table: how its name is found, and
        // whether it is a block of words that pair up)
        u8 named = 0;        // 1 a name field (its own, or its header's or body's), 2 the label after ':', 3 an instance's, 4 a word ("initial")
        bool words = false;
        const char* word = nullptr;  // (named 4)
    };
    std::vector<Kind> kinds;
    const Kind& kind_of(TSNode n);
    // (SystemVerilog's) a definition's name node; a block's pair of words.
    TSNode sv_name(TSNode n, u8 how);
    bool sv_words(TSNode n, SyntaxWords* out, u32* close_row);

    ~Engine() {
        if (injection_cursor) ts_query_cursor_delete(injection_cursor);
        for (TSQueryCursor* c : cursors) ts_query_cursor_delete(c);
        if (walking) ts_tree_cursor_delete(&walk);
        if (tree) ts_tree_delete(tree);
        if (parser) ts_parser_delete(parser);
    }

    // The node's text, without copying when it lies in one piece.
    std::string_view node_text(TSNode n, std::string* buf, u32 cap = 1u << 16) {
        const u32 s = ts_node_start_byte(n), len = std::min(ts_node_end_byte(n) - s, cap);
        u32 avail = 0;
        const char* p = snap.read(s, &avail);
        if (avail >= len) return {p, len};
        snap.copy(s, len, buf);
        return *buf;
    }

    void use(const std::vector<QuerySet>* next) {
        for (TSQueryCursor* c : cursors) ts_query_cursor_delete(c);
        cursors.clear();
        sets = next;
        for (size_t i = 0; i < sets->size(); ++i) {
            cursors.push_back(ts_query_cursor_new());
            ts_query_cursor_set_match_limit(cursors.back(), 256);
        }
    }

    bool seek(TSNode node);
    bool ancestor_listed(const Pred& p, TSNode node);
    bool test(const Pred& p, const TSQueryMatch& m, TSNode node);
    bool accept(const Pattern& pat, const TSQueryMatch& m);
    template <class Stale>
    bool collect(u32 lo, u32 hi, Stale&& stale);
    void paint_caps(u32 lo, u32 hi);
    void shift_paint(const TextEdit& e);
    void marks(Highlights* out) const;
    void shape(u32 lo, u32 hi, SyntaxStructure* out, bool paint_brackets);
    void exits(u32 at, SyntaxExits* out);
    // Other languages inside this one's strings (Syntax::injection_for), and
    // Markdown's code blocks: painted over [lo, hi) with their own
    // grammar's colours, their style names after the bundle's.
    const SyntaxOptions* opt = nullptr;
    std::string lang;
    std::vector<std::string> extra_names;
    std::vector<std::shared_ptr<Bundle>> inject_waiting;  // (grammars inside this one still compiling: painted again once they are ready)
    void inject(u32 lo, u32 hi);
    u32 vis_lo = 0, vis_hi = 0;  // (what is on screen, whose texts inject() parses first)
    bool inject_more = false;    // (inject() left some of them for another pass)
    // (The grammar's injections query; an engine for each language inside
    // this one, its parser and queries kept; each injected text's styles
    // as last painted, by its language and text, so that one not changed
    // is not parsed again.)
    std::shared_ptr<const Injections> injections;
    bool injections_read = false;
    TSQueryCursor* injection_cursor = nullptr;
    std::map<std::string, std::unique_ptr<Engine>> subs;
    struct Kept {
        std::vector<u8> styles;  // a style for each byte, by that language's names
        SyntaxStructure shape;   // (a Markdown code block's: its brackets, folds and definitions, from its first byte and line)
    };
    std::unordered_map<u64, Kept> inject_kept;
    // Markdown's code blocks met by the last inject(): where each one's code
    // starts, and what was made of it (in inject_kept, until the next).
    struct Block {
        u32 at = 0, row = 0;
        const Kept* kept = nullptr;
    };
    std::vector<Block> blocks;
    void shape_blocks(SyntaxStructure* out) const;  // what they hold put in with the rest
    // The code block a stretch is in, parsed by itself: an engine with its
    // tree (null: it is in none, or in a language not installed), and where
    // its code starts. *content: the node of this tree that holds it.
    std::unique_ptr<Engine> asked;
    u64 asked_key = 0;
    Engine* block_at(u32 lo, u32 hi, u32* base, TSNode* content);
    bool parse_piece(const std::string& code, const std::vector<std::pair<u32, u32>>& cuts);  // this one's tree, of a piece of another's text
    void find_bracket_styles(const std::vector<std::string>& names) {
        for (u32 k = 0; k < kBracketDepths; ++k) {
            const auto it = std::ranges::find(names, std::string_view(kBracketStyles[k]));
            bracket_style[k] = it == names.end() ? 0 : static_cast<u8>(it - names.begin());
        }
    }
    size_t inject_kept_bytes = 0;
    u8 style_for(const std::string& name);
};

// Puts `walk` on the node. From there its parents are a step away.
bool Syntax::Engine::seek(TSNode node) {
    const u32 s = ts_node_start_byte(node), e = ts_node_end_byte(node);
    if (s == e) return false;  // empty nodes cannot be found by position
    if (!walking) {
        walk = ts_tree_cursor_new(ts_tree_root_node(tree));
        walking = true;
    }
    for (;;) {  // up until the current node contains the target
        const TSNode cur = ts_tree_cursor_current_node(&walk);
        if (ts_node_start_byte(cur) <= s && ts_node_end_byte(cur) >= e) break;
        if (!ts_tree_cursor_goto_parent(&walk)) break;
    }
    for (int depth = 0; depth < 4096; ++depth) {  // then down to it
        const TSNode cur = ts_tree_cursor_current_node(&walk);
        if (ts_node_eq(cur, node)) return true;
        if (ts_tree_cursor_goto_first_child_for_byte(&walk, s) < 0) return false;
        const TSNode child = ts_tree_cursor_current_node(&walk);
        if (ts_node_start_byte(child) > s || ts_node_end_byte(child) < e) return false;
    }
    return false;
}

bool Syntax::Engine::ancestor_listed(const Pred& p, TSNode node) {
    auto listed = [&](TSNode n) {
        const char* t = ts_node_type(n);
        for (const std::string& a : p.args)
            if (a == t) return true;
        return false;
    };
    if (!seek(node)) {  // rare: fall back to tree-sitter's own, slower, lookup
        for (TSNode n = ts_node_parent(node); !ts_node_is_null(n); n = ts_node_parent(n)) {
            if (listed(n)) return true;
            if (p.kind == Pred::kParent) break;
        }
        return false;
    }
    if (p.kind == Pred::kParent) return ts_tree_cursor_goto_parent(&walk) && listed(ts_tree_cursor_current_node(&walk));
    TSTreeCursor up = ts_tree_cursor_copy(&walk);  // climb on a copy; `walk` stays put for the next lookup
    bool found = false;
    while (!found && ts_tree_cursor_goto_parent(&up)) found = listed(ts_tree_cursor_current_node(&up));
    ts_tree_cursor_delete(&up);
    return found;
}

bool Syntax::Engine::test(const Pred& p, const TSQueryMatch& m, TSNode node) {
    switch (p.kind) {
        case Pred::kAncestor:
        case Pred::kParent: return ancestor_listed(p, node);
        case Pred::kEq:
        case Pred::kAnyOf: {
            const u32 len = ts_node_end_byte(node) - ts_node_start_byte(node);
            if (p.other_capture) {
                for (u16 k = 0; k < m.capture_count; ++k)
                    if (m.captures[k].index == p.capture2) return node_text(node, &text) == node_text(m.captures[k].node, &text2);
                return false;
            }
            bool possible = false;  // only look at the text if some argument has its length
            for (const std::string& a : p.args) possible = possible || a.size() == len;
            if (!possible) return false;
            const std::string_view t = node_text(node, &text);
            for (const std::string& a : p.args)
                if (a == t) return true;
            return false;
        }
        case Pred::kLua: return lua_match(node_text(node, &text), p.args[0]);
        case Pred::kRegex: return p.regex[0].search(node_text(node, &text));
        case Pred::kVim: return p.vim->found_in(node_text(node, &text));
        case Pred::kContains: {
            const std::string_view t = node_text(node, &text);
            for (const std::string& a : p.args)
                if (t.find(a) != std::string_view::npos) return true;
            return false;
        }
    }
    return false;
}

bool Syntax::Engine::accept(const Pattern& pat, const TSQueryMatch& m) {
    for (const Pred& p : pat.preds) {
        bool seen = false, all = true, any = false;
        for (u16 k = 0; k < m.capture_count; ++k) {
            if (m.captures[k].index != p.capture) continue;
            seen = true;
            const bool r = test(p, m, m.captures[k].node) != p.negate;
            all = all && r;
            any = any || r;
        }
        if (seen && !(p.any ? any : all)) return false;
    }
    return true;
}

// Runs the highlight query over bytes [lo, hi) and gathers the captures in
// painting order. Returns false if `stale()` said to give up.
template <class Stale>
bool Syntax::Engine::collect(u32 lo, u32 hi, Stale&& stale) {
    caps.clear();
    bool mixed = false;
    u32 seen = 0;
    const TSNode root = ts_tree_root_node(tree);
    for (size_t k = 0; k < sets->size(); ++k) {
        const QuerySet& qs = (*sets)[k];
        TSQueryCursor* cursor = cursors[k];
        ts_query_cursor_set_byte_range(cursor, lo, hi);
        ts_query_cursor_exec(cursor, qs.query, root);
        TSQueryMatch m;
        u32 ci = 0;
        // The captures of one match arrive one at a time; remember the verdict.
        u32 memo_id = ~0u, memo_pattern = ~0u;
        bool memo_ok = false;
        while (ts_query_cursor_next_capture(cursor, &m, &ci)) {
            if ((++seen & 511) == 0 && stale()) return false;
            const TSQueryCapture& c = m.captures[ci];
            const u8 style = qs.capture_style[c.index];
            if (style == kSkip) continue;
            const Pattern& pat = qs.patterns[m.pattern_index];
            if (pat.disabled) continue;
            if (!pat.preds.empty()) {
                if (m.id != memo_id || m.pattern_index != memo_pattern) {
                    memo_id = m.id;
                    memo_pattern = m.pattern_index;
                    memo_ok = accept(pat, m);
                }
                if (!memo_ok) continue;
            }
            const u32 s = std::max(ts_node_start_byte(c.node), lo), e = std::min(ts_node_end_byte(c.node), hi);
            if (e <= s) continue;
            caps.push_back({s, e, qs.pattern_base + m.pattern_index, style, static_cast<u8>(pat.priority)});
            mixed = mixed || pat.priority != 100;
        }
    }
    // Later captures paint over earlier ones: by priority,
    // then by where the node starts (so inner nodes win over outer ones),
    // then by where the pattern sits in the query file (later wins). One
    // query delivers its captures in that order already; slices need merging.
    if (sets->size() > 1 || mixed)
        std::stable_sort(caps.begin(), caps.end(), [](const Cap& a, const Cap& b) {
            if (a.priority != b.priority) return a.priority < b.priority;
            if (a.start != b.start) return a.start < b.start;
            return a.pattern < b.pattern;
        });
    return true;
}

// Repaints [lo, hi) of the kept range from the gathered captures.
void Syntax::Engine::paint_caps(u32 lo, u32 hi) {
    std::memset(&paint[lo - paint_lo], 0, hi - lo);
    for (const Cap& c : caps) {
        const u32 s = std::max(c.start, lo), e = std::min(c.end, hi);
        if (e > s) std::memset(&paint[s - paint_lo], c.style, e - s);
    }
}

// Keeps the painted range lined up with the text across an edit.
void Syntax::Engine::shift_paint(const TextEdit& ed) {
    if (!paint_valid) return;
    const u64 start = ed.start, old_len = ed.old_end - ed.start, new_len = ed.new_end - ed.start;
    if (start >= paint_hi) return;
    if (start + old_len <= paint_lo) {
        paint_lo = static_cast<u32>(paint_lo + new_len - old_len);
        paint_hi = static_cast<u32>(paint_hi + new_len - old_len);
        return;
    }
    if (start < paint_lo || start + old_len > paint_hi) {
        paint_valid = false;
        return;
    }
    const size_t at = static_cast<size_t>(start - paint_lo);
    const u8 fill = at > 0 ? paint[at - 1] : 0;
    paint.erase(paint.begin() + static_cast<ptrdiff_t>(at), paint.begin() + static_cast<ptrdiff_t>(at + old_len));
    paint.insert(paint.begin() + static_cast<ptrdiff_t>(at), static_cast<size_t>(new_len), fill);
    paint_hi = static_cast<u32>(paint_hi + new_len - old_len);
}

// The painted range as style runs.
void Syntax::Engine::marks(Highlights* out) const {
    out->clear();
    const u32 n = paint_hi - paint_lo;
    if (n == 0) return;
    out->base = paint_lo;
    out->end = paint_hi;
    const u8* p = paint.data();
    u8 cur = p[0];
    out->off.push_back(0);
    out->style.push_back(cur);
    for (u32 i = 1; i < n; ++i) {
        if (p[i] != cur) {
            cur = p[i];
            out->off.push_back(i);
            out->style.push_back(cur);
        }
    }
    out->seal();
}

// ---------------------------------------------------------------- injections

std::string Syntax::injection_for(std::string_view host, std::string_view node, std::string_view text, std::string_view before) {
    const bool raw = node == "raw_string_literal";
    // A word in a comment just before the string: /* glsl */ R"(...)", or "// hlsl" on the line above.
    if (raw) {
        const std::string b = str_lower(before.substr(before.size() > 120 ? before.size() - 120 : 0));
        const size_t block = b.rfind("/*"), line = b.rfind("//");
        const size_t from = block == std::string::npos ? line : line == std::string::npos ? block : std::max(block, line);
        if (from != std::string::npos) {
            const std::string_view comment = std::string_view(b).substr(from);
            for (const std::string_view l : {"glsl", "hlsl", "wgsl", "sql", "metal"}) {
                const size_t at = comment.find(l);
                if (at == std::string_view::npos) continue;
                const size_t e = at + l.size();
                if ((at > 0 && std::isalnum(static_cast<u8>(comment[at - 1]))) || (e < comment.size() && std::isalnum(static_cast<u8>(comment[e])))) continue;
                return std::string(l);
            }
        }
    }
    // SQL: a string whose first word is one a statement starts with.
    static constexpr std::string_view kHosts[] = {"python", "cpp", "c", "cuda", "hip", "rust", "go", "java", "javascript", "typescript", "lua", "ruby", "php", "bash", "kotlin", "c_sharp"};
    if (std::ranges::find(kHosts, host) == std::end(kHosts)) return {};
    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<u8>(text[i]))) ++i;
    size_t e = i;
    while (e < text.size() && std::isalpha(static_cast<u8>(text[e]))) ++e;
    if (e == i || e >= text.size() || !std::isspace(static_cast<u8>(text[e]))) return {};
    const std::string word = str_lower(text.substr(i, e - i));
    static constexpr std::string_view kSql[] = {"select", "insert", "update", "delete", "with", "create", "alter", "drop"};
    if (std::ranges::find(kSql, word) == std::end(kSql)) return {};
    // A statement, not a sentence: the word in capitals or in small
    // letters ("Select the item" is a docstring's), and words after it that
    // a statement of its kind has ("with you" is not one).
    const std::string_view as_written = text.substr(i, e - i);
    const bool upper = std::ranges::all_of(as_written, [](char c) { return std::isupper(static_cast<u8>(c)) != 0; });
    const bool small = std::ranges::all_of(as_written, [](char c) { return std::islower(static_cast<u8>(c)) != 0; });
    if (!upper && !small) return {};
    const std::string rest = str_lower(text.substr(e, 300)) + " ";
    auto has = [&](std::string_view w) { return rest.find(w) != std::string::npos; };
    const bool fits = word == "select"   ? has(" from ") || has(" from\n") || rest.starts_with(" 1 ") || rest.starts_with(" *")
                      : word == "insert" ? has(" into ")
                      : word == "update" ? has(" set ")
                      : word == "delete" ? has(" from ")
                      : word == "with"   ? has(" as (") || has(" as(") || has(" recursive ")
                                         : has(" table ") || has(" index ") || has(" view ") || has(" database ") || has(" schema ") || has(" trigger ");
    if (!fits) return {};
    return "sql";
}

u8 Syntax::Engine::style_for(const std::string& name) {
    if (name.empty()) return 0;
    {
        std::lock_guard lk(bundle->mu);
        const auto it = std::ranges::find(bundle->names, name);
        if (it != bundle->names.end()) return static_cast<u8>(it - bundle->names.begin());
        const size_t base = bundle->names.size();
        const auto x = std::ranges::find(extra_names, name);
        if (x != extra_names.end()) return static_cast<u8>(base + static_cast<size_t>(x - extra_names.begin()));
        if (base + extra_names.size() >= 250) return 0;
        extra_names.push_back(name);
        names_sent = false;
        return static_cast<u8>(base + extra_names.size() - 1);
    }
}

// A grammar's injections query (queries/LANG/injections.scm, as its
// repository has it): where its files have other languages in them. Read
// and compiled once a language. The captures' standard names
// (@injection.content, @injection.language, #set! injection.language) and
// the older ones (@content, @language).
struct Injections {
    QuerySet qs;  // (its predicates as a highlight query's)
    u32 content = ~0u, language = ~0u;
    std::vector<std::string> language_of;  // each pattern's #set! injection.language ("": none)
    std::vector<std::pair<int, int>> offset;  // and its #offset! of the content, in columns: what is around it left out (TableGen's [{ and }])
};

static std::shared_ptr<const Injections> get_injections(const std::string& lang, const TSLanguage* language, const SyntaxOptions& opt) {
    static std::mutex mu;
    static std::map<std::string, std::shared_ptr<const Injections>> all;
    std::string key = lang;
    for (const std::string& d : opt.query_dirs) key += '\n' + d;
    std::lock_guard lk(mu);
    if (auto it = all.find(key); it != all.end()) return it->second;
    std::shared_ptr<Injections> inj;
    std::string src;
    for (const std::string& d : query_dirs(lang, opt))
        if (read_file(d + "/" + lang + "/injections.scm", &src)) break;
    if (const OwnGrammar* own = src.empty() ? own_grammar(lang) : nullptr) src = own->injections;
    u32 err_off = 0;
    if (!src.empty() && language) {
        inj = std::make_shared<Injections>();
        if (!compile_set(language, src, {""}, 0, &inj->qs, &err_off)) {
            inj.reset();
        } else {
            TSQuery* q = inj->qs.query;
            for (u32 i = 0; i < ts_query_capture_count(q); ++i) {
                // (The name, then its length: the length is only set by the
                // call, and a constructor's arguments are read in no set order.)
                u32 len = 0;
                const char* s = ts_query_capture_name_for_id(q, i, &len);
                const std::string_view name(s, len);
                if (name == "injection.content" || name == "content") inj->content = i;
                else if (name == "injection.language" || name == "language") inj->language = i;
            }
            inj->language_of.resize(ts_query_pattern_count(q));
            inj->offset.resize(ts_query_pattern_count(q));
            for (u32 pi = 0; pi < ts_query_pattern_count(q); ++pi) {
                u32 n = 0;
                const TSQueryPredicateStep* steps = ts_query_predicates_for_pattern(q, pi, &n);
                auto str = [&](u32 k) {
                    u32 len = 0;
                    const char* v = ts_query_string_value_for_id(q, steps[k].value_id, &len);
                    return std::string(v, len);
                };
                for (u32 at = 0; at + 2 < n; ++at)
                    if (steps[at].type == TSQueryPredicateStepTypeString && str(at) == "set!" && steps[at + 1].type == TSQueryPredicateStepTypeString &&
                        steps[at + 2].type == TSQueryPredicateStepTypeString && str(at + 1) == "injection.language")
                        inj->language_of[pi] = str(at + 2);
                for (u32 at = 0; at + 5 < n; ++at)  // (#offset! @content rows columns rows columns: of rows, only none)
                    if (steps[at].type == TSQueryPredicateStepTypeString && str(at) == "offset!" && steps[at + 1].type == TSQueryPredicateStepTypeCapture &&
                        str(at + 2) == "0" && str(at + 4) == "0")
                        inj->offset[pi] = {std::atoi(str(at + 3).c_str()), std::atoi(str(at + 5).c_str())};
            }
            if (inj->content == ~0u) inj.reset();
        }
    }
    all[key] = inj;
    return inj;
}

namespace {
u64 fnv(std::string_view a, std::string_view b) {
    u64 h = kFnvStart;
    for (const std::string_view s : {a, std::string_view("\0", 1), b})
        h = fnv1a(s, h);
    return h;
}
}  // namespace

// What the marks of a quote and the indentation of a list are in a node of
// Markdown's that spans lines (a code block's text, a paragraph): not the
// text's, as bytes from `from`.
static std::vector<std::pair<u32, u32>> continuations(TSNode n, u32 from, u32 to) {
    std::vector<std::pair<u32, u32>> out;
    for (u32 k = 0; k < ts_node_child_count(n); ++k) {
        const TSNode c = ts_node_child(n, k);
        const u32 s = ts_node_start_byte(c), e = ts_node_end_byte(c);
        if (s >= from && e <= to && e > s && std::string_view(ts_node_type(c)) == "block_continuation") out.emplace_back(s - from, e - from);
    }
    return out;
}

bool Syntax::Engine::parse_piece(const std::string& code, const std::vector<std::pair<u32, u32>>& cuts) {
    if (walking) ts_tree_cursor_delete(&walk), walking = false;
    if (tree) ts_tree_delete(tree);
    std::vector<TSRange> ranges;  // (the text but for `cuts`)
    if (!cuts.empty()) {
        TSPoint at{0, 0};
        u32 seen = 0;
        auto point = [&](u32 to) {
            for (; seen < to; ++seen) at = code[seen] == '\n' ? TSPoint{at.row + 1, 0} : TSPoint{at.row, at.column + 1};
            return at;
        };
        u32 from = 0;
        for (size_t k = 0; k <= cuts.size(); ++k) {
            const u32 to = k < cuts.size() ? cuts[k].first : static_cast<u32>(code.size());
            if (to > from) {
                const TSPoint a = point(from), b = point(to);
                ranges.push_back({a, b, from, to});
            }
            if (k < cuts.size()) from = cuts[k].second;
        }
    }
    ts_parser_set_included_ranges(parser, ranges.data(), static_cast<u32>(ranges.size()));
    tree = ts_parser_parse_string(parser, nullptr, code.data(), static_cast<u32>(code.size()));
    snap.pieces.assign(1, {code.data(), static_cast<u32>(code.size()), 0});
    snap.index();
    return tree != nullptr;
}

void Syntax::Engine::inject(u32 lo, u32 hi) {
    inject_waiting.clear();
    inject_more = false;
    blocks.clear();
    if (!opt || !tree || hi <= lo) return;
    const bool markdown = lang == "markdown";
    struct Region {
        std::string target;
        u32 cs = 0, ce = 0;
        TSNode node{};  // (Markdown's: what holds it)
    };
    std::vector<Region> regions;
    std::string buf, before;
    // (Whether bytes [a, b) meet one of the query's regions, which are by where they start and do not meet.)
    size_t queried = 0;
    auto covered = [&](u32 a, u32 b) {
        const auto end = regions.begin() + static_cast<std::ptrdiff_t>(queried);
        auto it = std::upper_bound(regions.begin(), end, a, [](u32 x, const Region& r) { return x < r.cs; });
        if (it != end && it->cs < b) return true;
        return it != regions.begin() && std::prev(it)->ce > a;
    };

    // What the grammar's own injections query says (Markdown's code blocks
    // and inline text; C++'s raw strings named by their delimiter...).
    if (!injections_read) {
        injections_read = true;
        injections = get_injections(parser_of(lang, *opt), bundle ? bundle->language : nullptr, *opt);
    }
    if (injections) {
        const Injections& inj = *injections;
        if (!injection_cursor) {
            injection_cursor = ts_query_cursor_new();
            ts_query_cursor_set_match_limit(injection_cursor, 256);
        }
        ts_query_cursor_set_byte_range(injection_cursor, lo, hi);
        ts_query_cursor_exec(injection_cursor, inj.qs.query, ts_tree_root_node(tree));
        TSQueryMatch m;
        while (regions.size() < 4096 && ts_query_cursor_next_match(injection_cursor, &m)) {
            const Pattern& pat = inj.qs.patterns[m.pattern_index];
            if (pat.disabled || (!pat.preds.empty() && !accept(pat, m))) continue;
            std::string target = inj.language_of[m.pattern_index];
            u32 cs = 0, ce = 0;
            TSNode node{};
            for (u16 k = 0; k < m.capture_count; ++k) {
                const TSQueryCapture& c = m.captures[k];
                if (c.index == inj.content) cs = ts_node_start_byte(c.node), ce = ts_node_end_byte(c.node), node = c.node;
                else if (c.index == inj.language && target.empty()) target = std::string(node_text(c.node, &buf, 64));
            }
            if (const auto [from, to] = inj.offset[m.pattern_index]; (from || to) && ce > cs) {
                cs = static_cast<u32>(std::max<i64>(0, i64{cs} + from));
                ce = static_cast<u32>(std::max<i64>(0, i64{ce} + to));
            }
            if (target.empty() || ce <= cs) continue;
            if (const size_t sp = target.find_first_of(" \t{"); sp != std::string::npos) target.resize(sp);
            target = Syntax::language_named(target, opt->grammars, *opt);
            if (!target.empty() && target != lang) regions.push_back({std::move(target), cs, ce, node});
        }
        std::ranges::stable_sort(regions, {}, &Region::cs);
        size_t keep = 0;  // (two patterns on one stretch: the first)
        for (size_t i = 0; i < regions.size(); ++i)
            if (keep == 0 || regions[i].cs >= regions[keep - 1].ce) {
                if (i != keep) regions[keep] = std::move(regions[i]);  // (not onto itself: a string moved onto itself is left empty)
                ++keep;
            }
        regions.resize(keep);
        queried = keep;
    }

    // And blit's own: Markdown's code blocks and inline text (for a grammar
    // installed before its injections were kept), and other languages in
    // strings (Syntax::injection_for).
    std::vector<TSNode> stack;
    if (!(markdown && injections)) stack.push_back(ts_tree_root_node(tree));  // (Markdown's query says it all)
    for (u32 seen = 0; !stack.empty() && regions.size() < 4096 && ++seen < 200000;) {
        const TSNode n = stack.back();
        stack.pop_back();
        const u32 s = ts_node_start_byte(n), e = ts_node_end_byte(n);
        if (e <= lo || s >= hi) continue;
        const std::string_view type = ts_node_type(n);
        std::string target;
        TSNode node{};
        u32 cs = 0, ce = 0;  // the contents
        if (markdown && type == "fenced_code_block") {
            for (u32 k = 0; k < ts_node_child_count(n); ++k) {
                const TSNode c = ts_node_child(n, k);
                const std::string_view ct = ts_node_type(c);
                if (ct == "info_string") {
                    std::string info(node_text(c, &buf, 64));
                    const size_t sp = info.find_first_of(" \t{");
                    if (sp != std::string::npos) info.resize(sp);
                    target = Syntax::language_named(info, opt->grammars, *opt);
                } else if (ct == "code_fence_content") {
                    cs = ts_node_start_byte(c), ce = ts_node_end_byte(c), node = c;
                }
            }
        } else if (markdown && (type == "inline" || type == "pipe_table_cell")) {
            target = "markdown_inline";
            cs = s, ce = e, node = n;
        } else if (!markdown && (type == "string_literal" || type == "raw_string_literal" || type == "string")) {
            for (u32 k = 0; k < ts_node_child_count(n); ++k) {
                const TSNode c = ts_node_child(n, k);
                const std::string_view ct = ts_node_type(c);
                if (ct == "string_content" || ct == "raw_string_content" || ct == "string_fragment") {
                    if (!cs) cs = ts_node_start_byte(c);
                    ce = ts_node_end_byte(c);
                }
            }
            if (ce > cs && !covered(cs, ce)) {
                const u32 b0 = s > 120 ? s - 120 : 0;
                before.clear();
                snap.copy(b0, s - b0, &before);
                buf.clear();
                snap.copy(cs, std::min<u32>(ce - cs, 4096), &buf);
                target = Syntax::injection_for(lang, type, buf, before);
                if (target == lang) target.clear();
            }
        } else {
            for (u32 k = ts_node_child_count(n); k-- > 0;) stack.push_back(ts_node_child(n, k));
            continue;
        }
        if (!target.empty() && ce > cs && !covered(cs, ce)) regions.push_back({std::move(target), cs, ce, node});
    }

    // Each painted with its own grammar's colours. One whose text was
    // painted before (unchanged since: a paragraph or block not typed in)
    // is taken from what was kept, not parsed again; at most 64 are parsed
    // a pass, those on screen first, the rest on later passes (inject_more).
    std::ranges::stable_partition(regions, [&](const Region& r) { return r.cs < vis_hi && r.ce > vis_lo; });
    if (inject_kept_bytes > (8u << 20) || inject_kept.size() > 4096) inject_kept.clear(), inject_kept_bytes = 0;
    u32 parsed = 0, bytes = 0;
    std::string inner;
    std::map<std::string, std::array<u8, 256>> maps;  // each language's styles as this grammar's
    for (const Region& r : regions) {
        if (r.ce - r.cs > (64u << 10) || !Syntax::installed(r.target, *opt)) continue;
        Engine* sub = nullptr;
        {
            auto it = subs.find(r.target);
            if (it == subs.end()) {
                // (only a grammar whose query is ready: one still compiling is
                // left for a later pass rather than holding this one up)
                std::string err;
                const std::shared_ptr<Bundle> other = get_bundle(parser_of(r.target, *opt), *opt, &err);
                if (!other) continue;
                const std::vector<QuerySet>* pick = nullptr;
                {
                    std::lock_guard lk(other->mu);
                    if (other->whole_done && !other->whole.empty()) pick = &other->whole;
                    else if (other->parts_done && other->parts_usable && !other->parts.empty()) pick = &other->parts;
                    else if (!(other->whole_done && other->parts_done) && std::ranges::find(inject_waiting, other) == inject_waiting.end())
                        inject_waiting.push_back(other);
                }
                if (!pick) continue;
                auto e = std::make_unique<Engine>();
                e->bundle = other;
                e->parser = ts_parser_new();
                if (!ts_parser_set_language(e->parser, other->language)) continue;
                e->use(pick);
                {
                    std::lock_guard lk(other->mu);
                    e->find_bracket_styles(other->names);
                }
                it = subs.emplace(r.target, std::move(e)).first;
            }
            sub = it->second.get();
        }
        inner.clear();
        snap.copy(r.cs, r.ce - r.cs, &inner);
        const std::vector<std::pair<u32, u32>> cuts = markdown && !ts_node_is_null(r.node) ? continuations(r.node, r.cs, r.ce) : std::vector<std::pair<u32, u32>>();
        const bool block = markdown && !ts_node_is_null(r.node) && std::string_view(ts_node_type(r.node)) == "code_fence_content";
        std::string what = r.target;
        for (const auto& [from, to] : cuts) what += ' ' + std::to_string(from) + '-' + std::to_string(to);
        const u64 key = fnv(what, inner);
        auto kept = inject_kept.find(key);
        if (kept == inject_kept.end()) {
            if (parsed >= 64 || bytes >= (256u << 10)) {
                inject_more = true;
                continue;
            }
            ++parsed;
            bytes += r.ce - r.cs;
            Engine& e = *sub;
            const u32 n = static_cast<u32>(inner.size());
            if (!e.parse_piece(inner, cuts)) continue;
            if (!e.collect(0, n, [] { return false; })) continue;
            e.paint.resize(n);
            e.paint_lo = 0;
            e.paint_hi = n;
            e.paint_caps(0, n);
            Kept made;
            if (block) e.shape(0, n, &made.shape, true);
            made.styles = std::move(e.paint);
            inject_kept_bytes += n;
            kept = inject_kept.emplace(key, std::move(made)).first;
            e.paint = {};
            e.snap.pieces.clear();  // (inner goes on to the next region)
        }
        auto m = maps.find(r.target);
        if (m == maps.end()) {
            std::vector<std::string> names;
            {
                std::lock_guard lk(sub->bundle->mu);
                names = sub->bundle->names;
            }
            std::array<u8, 256> map{};
            for (size_t k = 0; k < 256; ++k) map[k] = k < names.size() ? style_for(names[k]) : 0;
            m = maps.emplace(r.target, map).first;
        }
        if (block) blocks.push_back({r.cs, ts_node_start_point(r.node).row, &kept->second});
        const std::vector<u8>& styles = kept->second.styles;
        for (u32 k = std::max(r.cs, std::max(lo, paint_lo)); k < std::min({r.ce, hi, paint_hi}) && k - r.cs < styles.size(); ++k)
            if (const u8 st = m->second[styles[k - r.cs]]) paint[k - paint_lo] = st;
    }
}

void Syntax::Engine::shape_blocks(SyntaxStructure* out) const {
    if (blocks.empty()) return;
    const size_t own = out->scopes.size();
    for (const Block& b : blocks) {
        const SyntaxStructure& in = b.kept->shape;
        for (const auto& [open, close] : in.pairs) out->pairs.emplace_back(open + b.at, close + b.at);
        for (SyntaxWords w : in.words) {
            w.open += b.at, w.open_end += b.at, w.close += b.at, w.close_end += b.at;
            out->words.push_back(w);
        }
        for (const SyntaxFold& f : in.folds) out->folds.push_back({f.header + b.row, f.last + b.row});
        u32 depth = 0;  // (under the headings it is under)
        for (size_t k = 0; k < own; ++k) depth += out->scopes[k].start <= b.at && b.at < out->scopes[k].end;
        for (SyntaxScope sc : in.scopes) {
            sc.depth += depth, sc.start += b.at, sc.end += b.at, sc.name_at += b.at;
            out->scopes.push_back(std::move(sc));
        }
    }
    std::ranges::sort(out->pairs);
    std::ranges::stable_sort(out->words, {}, &SyntaxWords::open);
    std::ranges::stable_sort(out->scopes, {}, &SyntaxScope::start);
    std::ranges::sort(out->folds, [](const SyntaxFold& a, const SyntaxFold& b) { return a.header != b.header ? a.header < b.header : a.last > b.last; });
    out->folds.erase(std::ranges::unique(out->folds, [](const SyntaxFold& a, const SyntaxFold& b) { return a.header == b.header; }).begin(), out->folds.end());
}

Syntax::Engine* Syntax::Engine::block_at(u32 lo, u32 hi, u32* base, TSNode* content) {
    if (lang != "markdown" || !opt || !tree) return nullptr;
    TSNode n = ts_node_descendant_for_byte_range(ts_tree_root_node(tree), lo, hi);
    while (!ts_node_is_null(n) && std::string_view(ts_node_type(n)) != "fenced_code_block") n = ts_node_parent(n);
    if (ts_node_is_null(n)) return nullptr;
    std::string target, buf;
    *content = {};
    for (u32 k = 0; k < ts_node_child_count(n); ++k) {
        const TSNode c = ts_node_child(n, k);
        const std::string_view type = ts_node_type(c);
        if (type == "info_string") {
            std::string info(node_text(c, &buf, 64));
            if (const size_t sp = info.find_first_of(" \t{"); sp != std::string::npos) info.resize(sp);
            target = Syntax::language_named(info, opt->grammars, *opt);
        } else if (type == "code_fence_content") {
            *content = c;
        }
    }
    if (target.empty() || text_reader(target) || ts_node_is_null(*content)) return nullptr;
    const u32 s = ts_node_start_byte(*content), e = ts_node_end_byte(*content);
    if (lo < s || hi > e || e - s > (1u << 20)) return nullptr;
    *base = s;
    std::string inner;
    snap.copy(s, e - s, &inner);
    const std::vector<std::pair<u32, u32>> cuts = continuations(*content, s, e);
    std::string what = target;
    for (const auto& [from, to] : cuts) what += ' ' + std::to_string(from) + '-' + std::to_string(to);
    const u64 key = fnv(what, inner);
    if (asked && asked_key == key) return asked.get();
    std::string err;
    const std::shared_ptr<Bundle> bundle_there = get_bundle(parser_of(target, *opt), *opt, &err);
    if (!bundle_there) return nullptr;
    auto made = std::make_unique<Engine>();
    made->bundle = bundle_there;
    made->lang = target;
    made->parser = ts_parser_new();
    if (!ts_parser_set_language(made->parser, bundle_there->language)) return nullptr;
    made->own_text = std::move(inner);
    if (!made->parse_piece(made->own_text, cuts)) return nullptr;
    asked = std::move(made);
    asked_key = key;
    return asked.get();
}

// ---------------------------------------------------------------- shape

namespace {

// What kind of definition a node of this type is, as a language server's
// symbols are numbered (0: none). By the words grammars use in their node
// types: function_definition, class_specifier, impl_item, mod_item...
u8 definition_kind(std::string_view t) {
    static constexpr std::string_view kNot[] = {"call", "declarator", "parameter", "pointer", "signature", "reference", "expression", "argument", "_list", "identifier", "type_", "body"};
    for (const std::string_view x : kNot)
        if (t.find(x) != std::string_view::npos) return 0;
    auto has = [&](std::string_view x) { return t.find(x) != std::string_view::npos; };
    if (has("namespace")) return 3;
    if (has("module") || t == "mod_item") return 2;
    if (has("constructor")) return 9;
    if (has("interface") || has("trait")) return 11;
    if (has("enum")) return 10;
    if (has("struct") || has("union")) return 23;
    if (has("class") || has("impl")) return 5;
    if (has("method")) return 6;
    if (has("function")) return 12;
    return 0;
}

// The last line a node has anything on (one that ends at the start of a
// line ends on the line before).
u32 last_row(TSNode n) {
    const TSPoint p = ts_node_end_point(n);
    return p.column == 0 && p.row > 0 ? p.row - 1 : p.row;
}

}  // namespace

const Syntax::Engine::Kind& Syntax::Engine::kind_of(TSNode n) {
    const TSSymbol sym = ts_node_symbol(n);
    if (sym >= kinds.size()) kinds.resize(static_cast<size_t>(sym) + 1);
    Kind& k = kinds[sym];
    if (k.known) return k;
    k.known = true;
    const std::string_view type = ts_node_type(n);
    if (!ts_node_is_named(n)) {
        if (type.size() == 1 && std::string_view("()[]{}").find(type[0]) != std::string_view::npos) k.bracket = type[0];
        return k;
    }
    if (bundle && bundle->verilog) {  // (SystemVerilog: its own table, the generic guesses would miss most)
        struct Row {
            const char* type;
            u8 kind, named;
            bool words;
            const char* word;
        };
        static constexpr Row kSv[] = {
            {"module_declaration", 2, 1, true, nullptr},      {"interface_declaration", 11, 1, true, nullptr}, {"program_declaration", 2, 1, true, nullptr},
            {"package_declaration", 4, 1, true, nullptr},     {"class_declaration", 5, 1, true, nullptr},      {"function_declaration", 12, 1, true, nullptr},
            {"task_declaration", 12, 1, true, nullptr},       {"class_constructor_declaration", 9, 4, true, "new"}, {"checker_declaration", 2, 1, true, nullptr},
            {"covergroup_declaration", 23, 1, true, nullptr}, {"always_construct", 12, 2, false, nullptr},     {"initial_construct", 12, 4, false, "initial"},
            {"final_construct", 12, 4, false, "final"},       {"generate_block", 3, 1, true, nullptr},         {"seq_block", 3, 2, true, nullptr},
            {"par_block", 3, 2, true, nullptr},               {"module_instantiation", 19, 3, false, nullptr}, {"case_statement", 0, 0, true, nullptr},
            {"generate_region", 0, 0, true, nullptr},         {"clocking_declaration", 23, 1, true, nullptr},  {"property_declaration", 12, 1, true, nullptr},
            {"sequence_declaration", 12, 1, true, nullptr},   {"specify_block", 0, 0, true, nullptr},
        };
        for (const Row& r : kSv)
            if (type == r.type) {
                k.definition = r.kind, k.named = r.named, k.words = r.words, k.word = r.word;
                if (r.words) k.fold = 4;
                break;
            }
        if (type.find("comment") != std::string_view::npos) k.fold = 1;
        return k;
    }
    if (bundle && bundle->matlab) {  // (MATLAB: functions and classes named by their name field; a class's sections fold to their end)
        if (type == "function_definition") k.definition = 12, k.named = 1;
        else if (type == "class_definition") k.definition = 5, k.named = 1, k.fold = 3;
        else if (type == "methods" || type == "properties" || type == "events" || type == "enumeration" || type == "arguments_statement") k.fold = 3;
        else if (type == "comment") k.fold = 1;
        else if (type == "block") k.fold = 2;
        return k;
    }
    if (bundle && (bundle->tablegen || bundle->gccmd)) {  // (LLVM's TableGen and GCC's machine descriptions)
        struct Row {
            const char* type;
            u8 kind;
        };
        static constexpr Row kTd[] = {{"class", 5}, {"multiclass", 2}, {"def", 19}, {"defm", 19}, {"defset", 18}};
        static constexpr Row kMd[] = {{"pattern_definition", 19}, {"attribute_definition", 7}, {"iterator_definition", 26},
                                      {"operand_definition", 11}, {"constant_definition", 10}, {"pipeline_definition", 19}};
        for (const Row& r : bundle->tablegen ? std::span<const Row>(kTd) : std::span<const Row>(kMd))
            if (type == r.type) k.definition = r.kind, k.named = 5;
        if (type.find("comment") != std::string_view::npos) k.fold = 1;
        return k;
    }
    k.definition = definition_kind(type);
    k.fold = type.find("comment") != std::string_view::npos ? 1 : (type == "block" || type.ends_with("_block")) ? 2 : type.starts_with("preproc_if") ? 3 : 0;
    if (type == "section") k.fold = 1;  // (Markdown's: a heading and what is under it, to the next of its level)
    return k;
}

// A compiler definition's name, or (one with none: a define_split) the word that says what it is.
static TSNode definition_name(TSNode n) {
    const TSNode name = ts_node_child_by_field_name(n, "name", 4);
    return ts_node_is_null(name) ? ts_node_child_by_field_name(n, "kind", 4) : name;
}

// (SystemVerilog's) the node that names a definition, by how its table row
// says: 1 a name field, its own or a child's (module_ansi_header's,
// function_body_declaration's); 2 a block's label (the identifier after
// `begin :`), for an always block its statement's block's; 3 an
// instance's name (name_of_instance's instance_name).
TSNode Syntax::Engine::sv_name(TSNode n, u8 how) {
    TSNode none{};
    if (how == 1) {
        TSNode name = ts_node_child_by_field_name(n, "name", 4);
        if (!ts_node_is_null(name)) return name;
        const u32 count = ts_node_named_child_count(n);
        for (u32 i = 0; i < count && i < 4; ++i) {
            name = ts_node_child_by_field_name(ts_node_named_child(n, i), "name", 4);
            if (!ts_node_is_null(name)) return name;
        }
        return none;
    }
    if (how == 2) {
        // (down to the first block, a few levels: an always block's statement is one)
        TSNode at = n;
        for (int depth = 0; depth < 6 && !ts_node_is_null(at); ++depth) {
            const std::string_view t = ts_node_type(at);
            if (t == "seq_block" || t == "par_block") {
                const u32 count = ts_node_child_count(at);
                for (u32 i = 0; i + 1 < count && i < 4; ++i)
                    if (std::string_view(ts_node_type(ts_node_child(at, i))) == ":" && ts_node_is_named(ts_node_child(at, i + 1))) return ts_node_child(at, i + 1);
                return none;
            }
            TSNode next{};
            const u32 count = ts_node_named_child_count(at);
            for (u32 i = 0; i < count; ++i) {
                const TSNode c = ts_node_named_child(at, i);
                const std::string_view t2 = ts_node_type(c);
                if (t2 == "statement" || t2 == "statement_item" || t2 == "statement_or_null" || t2 == "procedural_timing_control_statement" || t2 == "seq_block" || t2 == "par_block") {
                    next = c;
                    if (t2 != "procedural_timing_control_statement") break;
                }
            }
            at = next;
        }
        return none;
    }
    if (how == 3) {
        TSNode at = n;
        for (int depth = 0; depth < 3 && !ts_node_is_null(at); ++depth) {
            const TSNode name = ts_node_child_by_field_name(at, "instance_name", 13);
            if (!ts_node_is_null(name)) return name;
            TSNode next{};
            const u32 count = ts_node_named_child_count(at);
            for (u32 i = 0; i < count; ++i) {
                const std::string_view t = ts_node_type(ts_node_named_child(at, i));
                if (t == "hierarchical_instance" || t == "name_of_instance") {
                    next = ts_node_named_child(at, i);
                    break;
                }
            }
            at = next;
        }
    }
    return none;
}

// (SystemVerilog's) a block's opening word (its first token: module,
// begin, case, fork, ...) and its closing one (end..., join...), found from
// its last tokens back (endfunction is its body's last).
bool Syntax::Engine::sv_words(TSNode n, SyntaxWords* out, u32* close_row) {
    TSNode first = n;
    while (ts_node_child_count(first) > 0) first = ts_node_child(first, 0);
    if (ts_node_is_null(first) || ts_node_is_named(first)) return false;
    const std::string_view open = ts_node_type(first);
    static constexpr std::string_view kOpen[] = {"module", "macromodule", "interface", "program", "package", "class", "function", "task", "begin", "case", "casex",
                                                 "casez", "randcase", "fork", "generate", "covergroup", "property", "sequence", "clocking", "checker", "config", "specify", "primitive", "table"};
    if (std::ranges::find(kOpen, open) == std::end(kOpen)) return false;
    // (the closing word: the last token that starts with end or join, from the back, a few levels down)
    TSNode at = n;
    for (int depth = 0; depth < 4 && !ts_node_is_null(at); ++depth) {
        TSNode deeper{};
        for (u32 i = ts_node_child_count(at); i-- > 0;) {
            const TSNode c = ts_node_child(at, i);
            const std::string_view t = ts_node_type(c);
            if (!ts_node_is_named(c) && (t.starts_with("end") || t.starts_with("join"))) {
                out->open = ts_node_start_byte(first), out->open_end = ts_node_end_byte(first);
                out->close = ts_node_start_byte(c), out->close_end = ts_node_end_byte(c);
                *close_row = ts_node_start_point(c).row;
                return true;
            }
            if (ts_node_is_named(c) && ts_node_child_count(c) > 0 && ts_node_is_null(deeper)) {
                const std::string_view ct = ts_node_type(c);
                if (ct.ends_with("_body_declaration") || ct.ends_with("_declaration") || ct == "class_constructor_declaration") deeper = c;
            }
            if (ts_node_is_named(c)) {
                if (t.ends_with("identifier")) continue;  // (end : label)
                break;  // (only what follows the last named child is the block's own end)
            }
        }
        at = deeper;
    }
    return false;
}

// The shape of bytes [lo, hi), and what encloses them: one walk down the
// tree, into the nodes that reach into the range. Brackets pair up among
// the children of a node (an opening one waits for the next closing one of
// its kind), each as deep as the pairs it is inside; a pair over three
// lines or more, an indented block, a comment of several lines and a #if
// fold; a node whose type names a definition and that has a body is one,
// named by its name (or its declarator's, or its type's).
void Syntax::Engine::shape(u32 lo, u32 hi, SyntaxStructure* out, bool paint_brackets) {
    out->clear();
    if (!tree) return;
    TSTreeCursor c = ts_tree_cursor_new(ts_tree_root_node(tree));
    std::string buf;
    struct Open {
        u32 at, row, depth;
        char ch;
    };
    auto paint_one = [&](u32 at, u32 depth) {
        const u8 style = bracket_style[depth % kBracketDepths];
        if (paint_brackets && style && at >= lo && at < hi && at >= paint_lo && at < paint_hi) paint[at - paint_lo] = style;
    };
    auto in_range = [&](u32 at) { return at >= lo && at < hi; };
    auto closer = [](char ch) { return ch == '(' ? ')' : ch == '[' ? ']' : '}'; };
    u32 levels = 0;  // (how deep in the tree the walk is: at most kMostLevels)
    auto pair = [&](u32 at, u32 row, u32 close, u32 close_row, u32 depth) {
        paint_one(at, depth);
        paint_one(close, depth);
        if (in_range(at) || in_range(close)) out->pairs.push_back({at, close});
        if (close_row > row + 1) out->folds.push_back({row, close_row - 1});
    };
    // The children of the node the cursor is on (`visit`), and one named
    // child among them (`one`): its folds, whether it is a definition, and
    // its own children.
    auto visit = [&](auto&& self, auto&& one, u32 depth, u32 parent_row, u32 scope_depth, u8 scope_kind) -> void {
        const TSNode parent = ts_tree_cursor_current_node(&c);
        // A node of many children (a file, a class's or a namespace's body)
        // is a list, with brackets at most first and last: its pair is taken
        // from its ends, and of its children only those that reach into the
        // range are looked at.
        if (ts_node_child_count(parent) > 32) {
            if (!ts_tree_cursor_goto_first_child(&c)) return;
            const TSNode first = ts_tree_cursor_current_node(&c);
            const char ch = kind_of(first).bracket;
            ts_tree_cursor_goto_parent(&c);
            const u32 end = ts_node_end_byte(parent);
            u32 len = 0;
            const char* last = end > 0 ? snap.read(end - 1, &len) : nullptr;
            if ((ch == '(' || ch == '[' || ch == '{') && last && len > 0 && *last == closer(ch)) {
                pair(ts_node_start_byte(first), ts_node_start_point(first).row, end - 1, ts_node_end_point(parent).row, depth);
                ++depth;
            }
            if (ts_tree_cursor_goto_first_child_for_byte(&c, lo) < 0) return;
            do {
                const TSNode n = ts_tree_cursor_current_node(&c);
                if (ts_node_start_byte(n) >= hi) break;
                if (ts_node_is_named(n) && ts_node_end_byte(n) > lo) one(self, one, n, depth, parent_row, scope_depth, scope_kind);
            } while (ts_tree_cursor_goto_next_sibling(&c));
            ts_tree_cursor_goto_parent(&c);
            return;
        }
        if (!ts_tree_cursor_goto_first_child(&c)) return;
        std::vector<Open> opens;
        do {
            const TSNode n = ts_tree_cursor_current_node(&c);
            const u32 s = ts_node_start_byte(n);
            if (!ts_node_is_named(n)) {
                const char ch = kind_of(n).bracket;
                if (ch == '(' || ch == '[' || ch == '{') {
                    const u32 d = depth + static_cast<u32>(opens.size());
                    opens.push_back({s, ts_node_start_point(n).row, d, ch});
                    paint_one(s, d);
                } else if (ch) {
                    for (size_t k = opens.size(); k-- > 0;) {
                        if (closer(opens[k].ch) != ch) continue;
                        const Open o = opens[k];
                        opens.resize(k);
                        pair(o.at, o.row, s, ts_node_start_point(n).row, o.depth);
                        break;
                    }
                }
                continue;
            }
            if (s >= hi && opens.empty()) break;  // (past the range, with nothing left to close)
            if (ts_node_end_byte(n) <= lo || s >= hi) continue;  // (beside the range: its brackets are its own)
            one(self, one, n, depth + static_cast<u32>(opens.size()), parent_row, scope_depth, scope_kind);
        } while (ts_tree_cursor_goto_next_sibling(&c));
        ts_tree_cursor_goto_parent(&c);
    };
    auto one = [&](auto&& visit_, auto&& self, TSNode n, u32 depth, u32 parent_row, u32 scope_depth, u8 scope_kind) -> void {
        const Kind k = kind_of(n);  // (a copy: kind_of() of a child may move them)
        const u32 row = ts_node_start_point(n).row;
        if (k.fold) {
            const u32 end_row = last_row(n);
            if (k.fold == 1 && end_row > row) {
                out->folds.push_back({row, end_row});
            } else if (k.fold == 3 && end_row > row + 1) {
                out->folds.push_back({row, end_row - 1});  // (the #endif stays)
            } else if (k.fold == 2 && end_row > parent_row) {
                const TSNode first = ts_node_child(n, 0);
                if (ts_node_is_null(first) || kind_of(first).bracket != '{') out->folds.push_back({parent_row, end_row});  // (an indented block; one in braces folds by them)
            }
        }
        u32 inner_depth = scope_depth;
        u8 inner_kind = scope_kind;
        if (k.words) {  // (SystemVerilog's: its opening word, its closing one, a fold between)
            SyntaxWords w;
            u32 close_row = 0;
            if (sv_words(n, &w, &close_row)) {
                if (w.close_end > lo && w.open < hi) out->words.push_back(w);
                if (close_row > row + 1) out->folds.push_back({row, close_row - 1});
            }
        }
        if (k.named) {  // (SystemVerilog's definitions: named from the table)
            std::string called;
            u64 name_at = ts_node_start_byte(n);
            const TSNode name = k.named == 5 ? definition_name(n) : sv_name(n, k.named);
            if (k.named == 4) called = k.word;
            else if (!ts_node_is_null(name)) called = node_text(name, &buf, 160), name_at = ts_node_start_byte(name);
            if (k.named == 5 && called.size() > 1 && called.front() == '"' && called.back() == '"') called = called.substr(1, called.size() - 2), ++name_at;
            if (k.named == 2) {  // (an always block: its kind, and its label if it has one)
                const std::string_view t = ts_node_type(n);
                if (t == "always_construct") {
                    const TSNode kw = ts_node_child(n, 0);
                    const std::string word = ts_node_is_null(kw) ? std::string("always") : std::string(node_text(kw, &buf, 40));
                    called = called.empty() ? word : word + " " + called;
                }
            }
            if (!called.empty() && k.definition) {
                u8 kind = k.definition;
                if (kind == 12 && scope_kind == 5 && bundle && bundle->matlab) kind = 6;  // (a function in a classdef's methods is its method)
                out->scopes.push_back({std::move(called), kind, scope_depth, ts_node_start_byte(n), ts_node_end_byte(n), name_at});
                inner_depth = scope_depth + 1;
                inner_kind = kind;
            }
        } else if (k.definition && !ts_node_is_null(ts_node_child_by_field_name(n, "body", 4))) {
            TSNode name = ts_node_child_by_field_name(n, "name", 4);
            if (ts_node_is_null(name)) {
                TSNode d = n;
                for (TSNode x; !ts_node_is_null(x = ts_node_child_by_field_name(d, "declarator", 10));) d = x;
                if (!ts_node_eq(d, n)) name = d;
            }
            if (ts_node_is_null(name)) name = ts_node_child_by_field_name(n, "type", 4);
            if (!ts_node_is_null(name)) {
                std::string called(node_text(name, &buf, 160));
                for (char& ch : called)
                    if (ch == '\n' || ch == '\t' || ch == '\r') ch = ' ';
                u8 kind = k.definition;
                if (kind == 12 && (scope_kind == 5 || scope_kind == 23 || scope_kind == 11)) kind = 6;  // (a function in a class is its method)
                out->scopes.push_back({std::move(called), kind, scope_depth, ts_node_start_byte(n), ts_node_end_byte(n), ts_node_start_byte(name)});
                inner_depth = scope_depth + 1;
                inner_kind = kind;
            }
        }
        if (levels >= kMostLevels) return;  // (its children's brackets, folds and definitions go unseen)
        ++levels;
        visit_(visit_, self, depth, row, inner_depth, inner_kind);
        --levels;
    };
    visit(visit, one, 0, 0, 0, 0);
    ts_tree_cursor_delete(&c);
    // At most one fold a line, the longest; and in order.
    std::ranges::sort(out->folds, [](const SyntaxFold& a, const SyntaxFold& b) { return a.header != b.header ? a.header < b.header : a.last > b.last; });
    out->folds.erase(std::ranges::unique(out->folds, [](const SyntaxFold& a, const SyntaxFold& b) { return a.header == b.header; }).begin(), out->folds.end());
    std::ranges::sort(out->pairs);
}

namespace {

// The node types that are functions (what a return in them leaves), as the
// grammars name them: a language whose grammar names another needs a word here.
bool function_node(std::string_view t) {
    static constexpr std::string_view kTypes[] = {
        "function_definition", "function_declaration", "function_item", "function_expression", "function", "local_function_statement",
        "generator_function", "generator_function_declaration", "method_definition", "method_declaration", "method", "singleton_method",
        "constructor_declaration", "compact_constructor_declaration", "destructor_declaration", "operator_declaration",
        "conversion_operator_declaration", "accessor_declaration", "secondary_constructor", "getter", "setter", "init_declaration",
        "deinit_declaration", "lambda_expression", "lambda", "arrow_function", "anonymous_function", "anonymous_method_expression", "func_literal",
        "closure_expression", "async_block", "lambda_literal", "task_declaration", "class_constructor_declaration", "subprogram_body",
        "subprogram_definition",
    };
    return std::ranges::find(kTypes, t) != std::end(kTypes);
}

// The words that leave a function, where a node that may be an exit starts with one.
bool exit_word(std::string_view w) {
    static constexpr std::string_view kWords[] = {"return", "co_return", "throw", "rethrow", "raise"};
    return std::ranges::find(kWords, w) != std::end(kWords);
}
bool throw_word(std::string_view w) { return w == "throw" || w == "rethrow" || w == "raise"; }

// The nodes looked into for one of those words: the statement or the
// expression (jump_expression and control_transfer_statement are a
// language's break and continue too, which their first word tells apart).
bool exit_node(std::string_view t) {
    static constexpr std::string_view kTypes[] = {
        "return_statement", "return_expression", "return", "co_return_statement", "throw_statement", "throw_expression", "raise_statement",
        "jump_statement", "jump_expression", "control_transfer_statement", "simple_return_statement",
    };
    return std::ranges::find(kTypes, t) != std::end(kTypes);
}

}  // namespace

// The innermost function around byte `at` and its exits. A throw inside a
// try whose handler takes anything (catch (...), a bare except, a
// JavaScript catch) leaves the try, not the function: it is not one.
void Syntax::Engine::exits(u32 at, SyntaxExits* out) {
    *out = {};
    if (!tree) return;
    TSNode fn{};
    // (On the line a function starts on, before it: in it. So the cursor at the line's start, or on its indent.)
    u32 from = at;
    for (u32 len = 0; from < snap.size;) {
        const char* p = snap.read(from, &len);
        if (!p || !len || (*p != ' ' && *p != '\t')) break;
        ++from;
    }
    for (TSNode n = ts_node_descendant_for_byte_range(ts_tree_root_node(tree), from, from); !ts_node_is_null(n); n = ts_node_parent(n))
        if (ts_node_is_named(n) && function_node(ts_node_type(n))) {
            fn = n;
            break;
        }
    if (ts_node_is_null(fn)) return;
    out->start = ts_node_start_byte(fn);
    out->end = ts_node_end_byte(fn);
    std::string buf;
    const bool js = lang == "javascript" || lang == "typescript" || lang == "tsx" || lang == "jsx";
    // Whether a try's handler takes anything thrown.
    auto takes_all = [&](TSNode n) {
        const std::string_view t = ts_node_type(n);
        if (!t.starts_with("catch") && !t.starts_with("except")) return false;
        if (js) return true;
        const u32 count = ts_node_child_count(n);
        for (u32 i = 1; i < count; ++i) {  // (what is between its word and its body: nothing, or "(...)")
            const TSNode c = ts_node_child(n, i);
            const std::string_view ct = ts_node_type(c);
            if (ct == ":" || ct == "block" || ct == "compound_statement") return true;
            return node_text(c, &buf, 16) == "(...)";
        }
        return false;
    };
    TSTreeCursor c = ts_tree_cursor_new(fn);
    u32 levels = 0;
    auto down = [&](auto&& self, bool caught) -> void {
        if (levels >= kMostLevels || !ts_tree_cursor_goto_first_child(&c)) return;
        ++levels;
        // (A try: what its body throws is caught, where one of its handlers takes all.)
        const TSNode parent = ts_node_parent(ts_tree_cursor_current_node(&c));
        const std::string_view pt = ts_node_is_null(parent) ? std::string_view() : std::string_view(ts_node_type(parent));
        bool all = false;
        if (pt == "try_statement" || pt == "try_expression") {
            const u32 count = ts_node_named_child_count(parent);
            for (u32 i = 0; i < count && !all; ++i) all = takes_all(ts_node_named_child(parent, i));
        }
        bool body = true;  // (up to its first handler)
        do {
            const TSNode n = ts_tree_cursor_current_node(&c);
            const std::string_view t = ts_node_type(n);
            if (all && (t.starts_with("catch") || t.starts_with("except") || t.starts_with("finally") || t.starts_with("else"))) body = false;
            if (!ts_node_is_named(n)) continue;
            const u32 s = ts_node_start_byte(n), e = ts_node_end_byte(n);
            if (function_node(t)) {
                out->inner.emplace_back(s, e);
                continue;
            }
            const bool in = caught || (all && body);
            if (exit_node(t)) {
                TSNode word = n;
                while (ts_node_child_count(word) > 0) word = ts_node_child(word, 0);
                const std::string_view w = node_text(word, &buf, 16);
                if (exit_word(w) && !(in && throw_word(w))) out->exits.emplace_back(ts_node_start_byte(word), ts_node_end_byte(word));
            } else if (t == "try_expression" && ts_node_child_count(n) > 1) {  // (Rust's `?`; another language's try ends in a block)
                const TSNode last = ts_node_child(n, ts_node_child_count(n) - 1);
                if (std::string_view(ts_node_type(last)) == "?") out->exits.emplace_back(ts_node_start_byte(last), ts_node_end_byte(last));
            } else if (t == "command") {  // (a shell's return and exit are commands)
                const TSNode name = ts_node_child(n, 0);
                const std::string_view w = node_text(name, &buf, 16);
                if (w == "return" || w == "exit") out->exits.emplace_back(ts_node_start_byte(name), ts_node_end_byte(name));
            }
            self(self, in);
        } while (ts_tree_cursor_goto_next_sibling(&c));
        ts_tree_cursor_goto_parent(&c);
        --levels;
    };
    down(down, false);
    ts_tree_cursor_delete(&c);
    std::ranges::sort(out->exits);
}

bool SyntaxStructure::word_mate(u64 at, u64* to) const {
    for (const SyntaxWords& w : words) {
        if (at >= w.open && at < w.open_end) return *to = w.close, true;
        if (at >= w.close && at < w.close_end) return *to = w.open, true;
    }
    return false;
}

const SyntaxWords* SyntaxStructure::word_block(u64 at, u32 count) const {
    std::vector<const SyntaxWords*> around;
    for (const SyntaxWords& w : words)
        if (w.open <= at && at < w.close_end) around.push_back(&w);
    std::ranges::sort(around, [](const SyntaxWords* a, const SyntaxWords* b) { return a->open > b->open; });
    return count >= 1 && count <= around.size() ? around[count - 1] : nullptr;
}

void SyntaxStructure::edit(const TextEdit& e) {
    const u64 start = e.start, old_end = e.old_end;
    const u64 d = e.new_end - e.old_end;  // (as two's complement: added, it moves either way)
    size_t keep = 0;
    for (SyntaxWords w : words) {
        if (w.close_end <= start) {
        } else if (w.open >= old_end) {
            w.open += d, w.open_end += d, w.close += d, w.close_end += d;
        } else if (w.open_end <= start && w.close >= old_end) {
            w.close += d, w.close_end += d;
        } else {
            continue;  // (a word of it was in what was cut)
        }
        words[keep++] = w;
    }
    words.resize(keep);
    keep = 0;
    for (auto& [o, cl] : pairs) {
        if (cl < start) {
        } else if (o >= old_end) {
            o += d, cl += d;
        } else if (o < start && cl >= old_end) {
            cl += d;
        } else {
            continue;  // (an end of it was in what was cut)
        }
        pairs[keep++] = {o, cl};
    }
    pairs.resize(keep);
    const i64 rows = static_cast<i64>(e.new_end_row) - static_cast<i64>(e.old_end_row);
    keep = 0;
    for (SyntaxFold f : folds) {
        if (e.start_row > f.last) {
        } else if (e.old_end_row < f.header) {
            f.header = static_cast<u32>(f.header + rows), f.last = static_cast<u32>(f.last + rows);
        } else if (e.start_row > f.header && e.old_end_row <= f.last) {  // in what folds
            f.last = static_cast<u32>(f.last + rows);
            if (f.last <= f.header) continue;
        } else if (!(e.start_row == f.header && e.old_end_row == f.header && rows == 0)) {
            continue;  // (its header line was split or joined)
        }
        folds[keep++] = f;
    }
    folds.resize(keep);
    keep = 0;
    for (SyntaxScope& sc : scopes) {
        if (sc.end < start) {
        } else if (sc.start >= old_end) {
            sc.start += d, sc.end += d, sc.name_at += d;
        } else if (sc.start < start && sc.end >= old_end) {
            sc.end += d;
            if (sc.name_at >= old_end) sc.name_at += d;
        } else {
            continue;
        }
        if (&scopes[keep] != &sc) scopes[keep] = std::move(sc);
        ++keep;
    }
    scopes.resize(keep);
}

// ---------------------------------------------------------------- languages

namespace {

std::vector<TextReader>& reader_list() {
    static std::vector<TextReader> list;  // (made by the first initializer that adds one)
    return list;
}

}  // namespace

void text_reader_add(TextReader r) { reader_list().push_back(std::move(r)); }
const std::vector<TextReader>& text_readers() { return reader_list(); }
const TextReader* text_reader(std::string_view lang) {
    for (const TextReader& r : reader_list())
        if (r.lang == lang) return &r;
    return nullptr;
}

// Built in: C, C++, Python, and the files around them (build
// files, settings, notes, scripts); JavaScript and TypeScript; hardware (SystemVerilog, Verilog,
// Tcl), shaders, CUDA and HIP and firmware's other files; MATLAB. Any other language
// comes from the settings (language_for).
namespace {
const struct {
    const char* ext;
    const char* lang;
} kByEnding[] = {
    {"c", "c"}, {"h", "cpp"}, {"ino", "cpp"}, {"pde", "cpp"}, {"cc", "cpp"}, {"cpp", "cpp"}, {"cxx", "cpp"}, {"hpp", "cpp"}, {"hh", "cpp"},
    {"hxx", "cpp"}, {"h++", "cpp"}, {"c++", "cpp"}, {"ipp", "cpp"}, {"tpp", "cpp"}, {"tcc", "cpp"}, {"inl", "cpp"}, {"hip", "hip"}, {"mm", "cpp"},
    {"cppm", "cpp"}, {"ixx", "cpp"}, {"mpp", "cpp"}, {"cxxm", "cpp"}, {"ccm", "cpp"}, {"c++m", "cpp"},  // (C++20 module units)  // (Objective-C++ to clangd; .m below)
    {"py", "python"}, {"pyi", "python"}, {"ipynb", "python"},
    {"cmake", "cmake"}, {"mk", "make"}, {"json", "json"}, {"jsonc", "json"}, {"bd", "json"}, {"toml", "toml"},
    {"yaml", "yaml"}, {"yml", "yaml"}, {"md", "markdown"}, {"markdown", "markdown"},
    {"sh", "bash"}, {"bash", "bash"}, {"zsh", "bash"}, {"lua", "lua"}, {"rs", "rust"},
    {"js", "javascript"}, {"mjs", "javascript"}, {"cjs", "javascript"}, {"jsx", "javascript"},
    {"ts", "typescript"}, {"mts", "typescript"}, {"cts", "typescript"}, {"tsx", "tsx"},
    {"sv", "systemverilog"}, {"svh", "systemverilog"}, {"v", "verilog"}, {"vh", "verilog"}, {"vhd", "vhdl"}, {"vhdl", "vhdl"}, {"vho", "vhdl"},
    {"veryl", "veryl"}, {"scala", "scala"}, {"sbt", "scala"}, {"sc", "scala"}, {"mill", "scala"},
    {"tcl", "tcl"}, {"tk", "tcl"}, {"tm", "tcl"}, {"xdc", "tcl"}, {"sdc", "tcl"},
    {"glsl", "glsl"}, {"vert", "glsl"}, {"frag", "glsl"}, {"comp", "glsl"}, {"geom", "glsl"}, {"tesc", "glsl"}, {"tese", "glsl"},
    {"mesh", "glsl"}, {"task", "glsl"}, {"rgen", "glsl"}, {"rint", "glsl"}, {"rahit", "glsl"}, {"rchit", "glsl"}, {"rmiss", "glsl"},
    {"rcall", "glsl"}, {"vsh", "glsl"}, {"fsh", "glsl"},
    {"hlsl", "hlsl"}, {"hlsli", "hlsl"}, {"fx", "hlsl"}, {"fxh", "hlsl"}, {"wgsl", "wgsl"}, {"slang", "slang"}, {"metal", "metal"},
    {"cu", "cuda"}, {"cuh", "cuda"},
    {"s", "asm"}, {"asm", "asm"}, {"pio", "pio"}, {"ld", "linkerscript"}, {"lds", "linkerscript"},
    {"td", "tablegen"}, {"sql", "sql"}, {"http", "http"}, {"rest", "http"}, {"qnt", "quint"}, {"tla", "tlaplus"}, {"als", "alloy"},
    {"dts", "devicetree"}, {"dtsi", "devicetree"}, {"dtso", "devicetree"}, {"overlay", "devicetree"},
    {"mlx", "matlab"},  // (a live script: shown as its code, read-only)
    {"mlapp", "matlab"},  // (an App Designer app: its code)
    {"tex", "latex"}, {"sty", "latex"}, {"cls", "latex"}, {"ltx", "latex"}, {"dtx", "latex"}, {"bib", "bibtex"}, {"typ", "typst"},
};
}  // namespace

std::string Syntax::language_for(std::string_view path, std::string_view first_line, std::span<const GrammarSource> own) {
    const size_t slash = path.find_last_of("/\\");
    const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    const size_t dot = name.rfind('.');
    std::string ext;
    if (dot != std::string_view::npos)
        for (char c : name.substr(dot + 1)) ext += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    // The settings first, so that they can add a language or take an
    // ending or a name from a built-in one.
    for (const GrammarSource& g : own)
        if (std::ranges::any_of(g.filenames, [&](const std::string& p) { return name_fits(name, p); })) return g.name;
    if (!ext.empty())
        for (const GrammarSource& g : own)
            if (std::ranges::find(g.extensions, ext) != g.extensions.end()) return g.name;

    // .md is Markdown's, and GCC's machine descriptions': those are in a GCC
    // tree's gcc/config, and start with a comment (;;) or a definition.
    if (ext == "md" && (first_line.starts_with(";;") || first_line.starts_with("(define_") || first_line.starts_with("(include \"") ||
                        (name != "README.md" && (path.find("gcc/config/") == 0 || path.find("/gcc/config/") != std::string_view::npos))))
        return "gccmd";
    // .cfg is many tools': TLC's (what a TLA+ module is checked for) by its first word.
    if (ext == "cfg")
        for (const std::string_view w : {"SPECIFICATION", "INIT", "NEXT", "CONSTANT", "INVARIANT", "PROPERT", "CHECK_DEADLOCK", "SYMMETRY", "\\*"})
            if (first_line.starts_with(w)) return "tlaplus";
    // .m is MATLAB's and Objective-C's: told apart by the first line.
    if (ext == "m") return m_file_is_matlab(first_line) ? "matlab" : "c";
    for (const auto& e : kByEnding)
        if (ext == e.ext) return e.lang;
    for (const TextReader& r : text_readers())
        if (r.is_file && r.is_file(name)) return r.lang;

    static const struct {
        const char* name;
        const char* lang;
    } by_name[] = {
        {"CMakeLists.txt", "cmake"}, {"Makefile", "make"}, {"makefile", "make"}, {"GNUmakefile", "make"}, {"Cargo.lock", "toml"},
        {".bashrc", "bash"}, {".zshrc", "bash"}, {".zprofile", "bash"}, {".bash_profile", "bash"}, {".profile", "bash"},
        // (Kconfig's own files, and the configurations made with it, which its grammar reads too.)
        {"Kconfig", "kconfig"}, {"Kconfig.*", "kconfig"}, {"sdkconfig", "kconfig"}, {"sdkconfig.*", "kconfig"},
        {"defconfig", "kconfig"}, {"*_defconfig", "kconfig"},
        // (clangd's, clang-format's and clang-tidy's settings are YAML: coloured
        // as it, and yaml-language-server checks them against their schemas.)
        {".clangd", "yaml"}, {".clang-format", "yaml"}, {"_clang-format", "yaml"}, {".clang-tidy", "yaml"},
    };
    for (const auto& e : by_name)
        if (name_fits(name, e.name)) return e.lang;

    if (first_line.starts_with("#!")) {
        static const struct {
            const char* word;
            const char* lang;
        } by_shebang[] = {{"python", "python"}, {"bash", "bash"}, {"zsh", "bash"}, {"/sh", "bash"}, {"env sh", "bash"}, {"lua", "lua"}, {"tclsh", "tcl"},
                         {"tsx", "typescript"}, {"ts-node", "typescript"}, {"deno", "typescript"}, {"bun", "typescript"}, {"node", "javascript"}};
        for (const auto& e : by_shebang)
            if (first_line.find(e.word) != std::string_view::npos) return e.lang;
    }
    return {};
}

bool Syntax::name_fits(std::string_view name, std::string_view pattern) {
    // (The last * met is where to go on from when the rest does not fit.)
    size_t n = 0, p = 0, star = std::string_view::npos, from = 0;
    while (n < name.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++n, ++p;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            from = n;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            n = ++from;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

SyntaxOptions syntax_options(const Config& cfg) {
    SyntaxOptions o;
    o.parser_dirs = cfg.parser_dirs;
    o.query_dirs = cfg.query_dirs;
    o.parsers = grammar_parsers(grammar_list(cfg.grammars));
    o.grammars = cfg.grammars;
    return o;
}

bool Syntax::installed(const std::string& lang, const SyntaxOptions& opt) {
    return !lang.empty() && (text_reader(lang) || own_grammar(parser_of(lang, opt)) || !find_parser(parser_of(lang, opt), opt).empty());
}

// The language whose grammar reads `lang` here: its own (or an alias's);
// until CUDA's is in, C++'s for it and HIP; until C++'s is, C's (headers
// still read well as C).
static std::string readable_as(const std::string& lang, const SyntaxOptions& opt) {
    std::string use = parser_of(lang, opt);
    if (use == "cuda" && !Syntax::installed(use, opt)) use = "cpp";
    if (use == "cpp" && !Syntax::installed(use, opt)) use = "c";
    return use;
}

// Other names a code block's language goes by (its files' endings are too).
static std::string language_alias(std::string_view name) {
    static const struct {
        const char* name;
        const char* lang;
    } aliases[] = {
        {"c++", "cpp"}, {"python3", "python"}, {"shell", "bash"}, {"objc", "c"}, {"objective-c", "c"}, {"octave", "matlab"}, {"node", "javascript"},
    };
    for (const auto& a : aliases)
        if (name == a.name) return a.lang;
    return {};
}

std::string Syntax::language_called(std::string_view name, std::span<const GrammarSource> own) {
    std::string n;
    for (const char c : name) n += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (std::string lang = language_alias(n); !lang.empty()) return lang;
    if (n.empty() || n.find_first_of("/\\.") != std::string::npos) return {};
    for (const GrammarSource& g : own)
        if (g.name == n) return n;
    for (const auto& e : kByEnding)
        if (n == e.lang) return n;
    if (std::string lang = language_for("x." + n, "", own); !lang.empty()) return lang;
    return language_for(n, "", own);
}

std::string Syntax::file_ending(std::string_view lang, std::span<const GrammarSource> own) {
    if (lang == "cpp") return "cpp";  // (a header's comes first in the list)
    if (lang == "matlab") return "m";
    for (const auto& e : kByEnding)
        if (lang == e.lang) return e.ext;
    for (const GrammarSource& g : own)
        if (g.name == lang && !g.extensions.empty()) return g.extensions[0];
    return std::string(lang);
}

// A code block's language, by its name, an alias, or a file ending.
std::string Syntax::language_named(std::string_view name, std::span<const GrammarSource> own, const SyntaxOptions& opt) {
    std::string lang = language_called(name, own);
    if (lang.empty() && name.find_first_of("/\\.") == std::string_view::npos && !name.empty()) {  // (a grammar put in by hand, known by its file alone)
        for (const char c : name) lang += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (!installed(lang, opt)) lang = readable_as(lang, opt);  // (as a file of it would be)
    return installed(lang, opt) ? lang : std::string();
}

bool Syntax::highlight_text(const std::string& lang, std::string_view text, const SyntaxOptions& opt, std::vector<u8>* styles,
                            std::vector<std::string>* names) {
    const std::string use = readable_as(lang, opt);
    if (text.empty() || text.size() > (4u << 20) || !installed(use, opt)) return false;
    if (const TextReader* r = text_reader(use)) {
        const TextRead got = r->read(text);
        names->assign(1, std::string());
        names->insert(names->end(), r->styles.begin(), r->styles.end());
        styles->assign(text.size(), 0);
        for (size_t i = 0; i < got.off.size(); ++i)
            std::fill(styles->begin() + got.off[i], i + 1 < got.off.size() ? styles->begin() + got.off[i + 1] : styles->end(), got.style[i]);
        return true;
    }
    Engine e;
    std::string err;
    e.bundle = get_bundle(use, opt, &err);
    if (!e.bundle) return false;
    e.parser = ts_parser_new();
    if (!ts_parser_set_language(e.parser, e.bundle->language)) return false;
    const u32 n = static_cast<u32>(text.size());
    e.tree = ts_parser_parse_string(e.parser, nullptr, text.data(), n);
    if (!e.tree) return false;
    e.snap.pieces.push_back({text.data(), n, 0});
    e.snap.index();
    {
        // The whole query, or its slices, whichever is ready first (as Syntax::work() picks).
        Bundle& b = *e.bundle;
        std::unique_lock lk(b.mu);
        const std::vector<QuerySet>* pick = nullptr;
        for (;;) {
            if (b.whole_done && !b.whole.empty()) pick = &b.whole;
            else if (b.parts_done && b.parts_usable && !b.parts.empty()) pick = &b.parts;
            if (pick || (b.whole_done && b.parts_done)) break;
            b.cv.wait_for(lk, std::chrono::milliseconds(2));
        }
        if (!pick) return false;
        *names = b.names;
        e.use(pick);
    }
    if (!e.collect(0, n, [] { return false; })) return false;
    e.paint.resize(n);
    e.paint_lo = 0;
    e.paint_hi = n;
    e.paint_caps(0, n);
    *styles = std::move(e.paint);
    return true;
}

// ---------------------------------------------------------------- main thread

bool Syntax::attach(const Buffer& buf, const std::string& lang, const SyntaxOptions& opt) {
    detach();
    const std::string use = readable_as(lang, opt);
    if (buf.size() > std::min<u64>(opt.max_bytes, 0x7FFFFFFFull) || !installed(use, opt)) return false;
    lang_ = use;
    opt_ = opt;
    active_ = true;
    held_.store(opt.hold_full_parse);
    attached_ns_ = now_ns();
    engine_ = new Engine;
    engine_->opt = &opt_;
    engine_->lang = lang_;
    engine_->reader = text_reader(lang_);
    thread_ = DeepThread(kSyntaxStack, [this] { run(); });
    return true;
}

// (The main thread's; of every document's, so that another Syntax in one's place has another.)
static u64 next_shape_gen() {
    static u64 made = 0;
    return ++made;
}

// What the last parse said, let go of: the colours, and the definitions,
// folds and brackets, which would be another language's from here on.
void Syntax::drop_result() {
    hl_.clear();
    shape_ = {};
    shape_gen_ = next_shape_gen();
    facts_.reset();
    facts_version_ = 0;
}

void Syntax::detach() {
    if (thread_.joinable()) {
        cancel_.store(true);
        {
            std::lock_guard lk(mu_);
            quit_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    delete engine_;
    engine_ = nullptr;
    active_ = false;
    lang_.clear();
    version_ = 0;
    unsent_.clear();
    recent_.clear();
    sent_any_ = false;
    asked_first_ = asked_last_ = 0;
    drop_result();
    names_.clear();
    ++names_version_;
    job_ = Job{};
    result_ = Result{};
    ask_ = soon_ = Ask{};
    stats_ = SyntaxStats{};
    busy_ = quit_ = false;
    cancel_.store(false);
    pending_.store(false);
    held_.store(false);
}

void Syntax::release() {
    if (!held_.exchange(false)) return;
    std::lock_guard lk(mu_);
    wake_.notify_all();
}

void Syntax::on_edit(const TextEdit& e) {
    if (!active_) return;
    ++version_;
    unsent_.push_back(e);
    recent_.emplace_back(version_, e);
    hl_.edit(e.start, e.old_end - e.start, e.new_end - e.start);  // keep the colours in step meanwhile
    shape_.edit(e);
}

void Syntax::before_replace() {
    again_.clear();
    if (!active_) return;
    opt_.hold_full_parse = held_.load();
    std::string lang = lang_;
    detach();
    again_ = std::move(lang);
}

void Syntax::replaced(const Buffer& buf) {
    if (again_.empty()) return;
    const std::string lang = std::exchange(again_, {});
    const SyntaxOptions opt = opt_;
    attach(buf, lang, opt);
}

void Syntax::want(const Buffer& buf, u64 first, u64 last) {
    if (!active_) return;
    const u64 lines = buf.line_count();
    last = std::min(last, lines - 1);
    first = std::min(first, last);

    // Ask again when the window is getting close to the edge of what was
    // highlighted, well before it shows.
    const u64 margin = opt_.margin_lines, guard = margin / 4;
    const bool near_top = asked_first_ > 0 && first < asked_first_ + guard;
    const bool near_bottom = asked_last_ + 1 < lines && last + guard > asked_last_;
    const bool reparse = !unsent_.empty() || !sent_any_;
    if (!reparse && !near_top && !near_bottom) return;

    auto line_byte = [&](u64 line) { return line >= lines ? buf.size() : buf.line_start(line); };
    Job j;
    j.valid = true;
    j.reparse = reparse;
    j.version = version_;
    const u64 from = std::saturating_sub(first, margin), to = std::min(lines - 1, std::saturating_add(last, margin));
    j.lo = line_byte(from);
    j.hi = line_byte(to + 1);
    j.vis_lo = line_byte(std::saturating_sub<u64>(first, 4));
    j.vis_hi = line_byte(last + 5);
    if (reparse) {
        buf.snapshot(&j.snap.pieces);
        j.edits = std::move(unsent_);
        unsent_.clear();
    }
    {
        std::lock_guard lk(mu_);
        if (job_.valid && job_.reparse) {  // the worker has not started the previous request: fold it into this one
            job_.edits.insert(job_.edits.end(), j.edits.begin(), j.edits.end());
            j.edits = std::move(job_.edits);
            if (!j.reparse) j.snap = std::move(job_.snap);
            j.reparse = true;
        }
        job_ = std::move(j);
        pending_.store(true);
    }
    wake_.notify_one();
    sent_any_ = true;
    asked_first_ = from;
    asked_last_ = to;
}

bool Syntax::poll() {
    Result r;
    {
        std::lock_guard lk(mu_);
        if (!result_.valid) return false;
        r = std::move(result_);
        result_ = Result{};
    }
    if (!r.message.empty()) message_ = std::move(r.message);
    if (r.failed) {
        active_ = false;
        drop_result();
        return true;
    }
    if (r.has_names) names_ = std::move(r.names), ++names_version_;
    // Bring the result up to date with edits made after it was computed.
    size_t keep = 0;
    for (size_t i = 0; i < recent_.size(); ++i) {
        if (recent_[i].first <= r.version) continue;
        const TextEdit& e = recent_[i].second;
        r.hl.edit(e.start, e.old_end - e.start, e.new_end - e.start);
        r.shape.edit(e);
        recent_[keep++] = recent_[i];
    }
    recent_.resize(keep);
    // The pass over the whole range usually confirms what the quick pass
    // over the visible lines already showed: then there is nothing to redraw.
    auto same_folds = [](const std::vector<SyntaxFold>& a, const std::vector<SyntaxFold>& b) {
        return std::ranges::equal(a, b, [](const SyntaxFold& x, const SyntaxFold& y) { return x.header == y.header && x.last == y.last; });
    };
    const bool changed = r.has_names || !hl_.same_as(r.hl) || shape_.pairs != r.shape.pairs || !same_folds(shape_.folds, r.shape.folds) ||
                         shape_.scopes.size() != r.shape.scopes.size();
    hl_ = std::move(r.hl);
    shape_ = std::move(r.shape);
    shape_gen_ = next_shape_gen();
    facts_ = std::move(r.facts);
    facts_version_ = r.version;
    return changed;
}

std::string Syntax::take_message() {
    std::string m = std::move(message_);
    message_.clear();
    return m;
}

void Syntax::wait_idle() {
    if (!thread_.joinable()) return;
    std::unique_lock lk(mu_);
    idle_.wait(lk, [&] { return !job_.valid && !busy_; });
}

bool Syntax::ask(const Buffer& buf, Ask& q, int wait_ms) {
    if (!active_ || !thread_.joinable()) return false;
    if (!unsent_.empty() || !sent_any_) want(buf, asked_first_, asked_last_);  // (the edits first: the answer is of the text as it is)
    q.version = version_;
    {
        std::lock_guard lk(mu_);
        ask_ = Ask{};
        ask_.kind = q.kind;
        ask_.version = q.version;
        ask_.lo = q.lo;
        ask_.hi = q.hi;
    }
    wake_.notify_one();
    std::unique_lock lk(mu_);
    const bool came = idle_.wait_for(lk, std::chrono::milliseconds(wait_ms), [&] { return ask_.answered; });
    const bool ok = came && ask_.ok;
    if (came) {
        q.ranges = std::move(ask_.ranges);
        q.blocks = std::move(ask_.blocks);
        q.all = std::move(ask_.all);
        q.exits = std::move(ask_.exits);
        q.facts = std::move(ask_.facts);
    }
    ask_ = Ask{};
    return ok;
}

bool Syntax::ask_around(const Buffer& buf, u64 lo, u64 hi, std::vector<std::pair<u64, u64>>* out, int wait_ms) {
    Ask q;
    q.kind = Ask::kAround;
    q.lo = lo;
    q.hi = hi;
    if (!ask(buf, q, wait_ms)) return false;
    *out = std::move(q.ranges);
    return true;
}

bool Syntax::ask_statements(const Buffer& buf, u64 at, std::vector<SyntaxStatements>* out, int wait_ms) {
    Ask q;
    q.kind = Ask::kStatements;
    q.lo = q.hi = at;
    if (!ask(buf, q, wait_ms)) return false;
    *out = std::move(q.blocks);
    return true;
}

bool Syntax::ask_all(const Buffer& buf, SyntaxStructure* out, int wait_ms) {
    Ask q;
    q.kind = Ask::kAll;
    if (!ask(buf, q, wait_ms)) return false;
    *out = std::move(q.all);
    return true;
}

bool Syntax::all_soon(const Buffer& buf, SyntaxStructure* out, int wait_ms) {
    if (!active_ || !thread_.joinable()) return false;
    if (!unsent_.empty() || !sent_any_) want(buf, asked_first_, asked_last_);
    std::unique_lock lk(mu_);
    if (soon_.kind != Ask::kAll || soon_.version != version_) {
        soon_ = Ask{};
        soon_.kind = Ask::kAll;
        soon_.version = version_;
        wake_.notify_one();
    }
    if (!idle_.wait_for(lk, std::chrono::milliseconds(wait_ms), [&] { return soon_.answered; })) return false;
    const Ask got = std::exchange(soon_, Ask{});
    if (got.ok) *out = got.all;
    return got.ok;
}

bool Syntax::ask_exits(const Buffer& buf, u64 at, SyntaxExits* out, int wait_ms) {
    Ask q;
    q.kind = Ask::kExits;
    q.lo = q.hi = at;
    if (!ask(buf, q, wait_ms)) return false;
    *out = std::move(q.exits);
    return true;
}

std::shared_ptr<const void> Syntax::facts(const Buffer& buf, int wait_ms) {
    if (!active_ || !text_reader(lang_)) return nullptr;
    if (facts_ && facts_version_ == version_) return facts_;
    if (wait_ms <= 0) return nullptr;
    Ask q;
    q.kind = Ask::kFacts;
    if (!ask(buf, q, wait_ms)) return nullptr;
    return std::move(q.facts);
}

namespace {

// The nodes whose children are statements, by the names the grammars give
// them, between spaces.
constexpr std::string_view kStatementNodes =
    " translation_unit source_file program module chunk block compound_statement statement_block declaration_list field_declaration_list class_body "
    "switch_body switch_block case_statement preproc_if preproc_ifdef preproc_else preproc_elif preproc_elifdef "
    "class_definition methods properties events enumeration "  // (MATLAB's class and its sections)
    "block_mapping block_sequence "                             // (YAML's)
    // SystemVerilog's:
    "module_declaration interface_declaration program_declaration package_declaration checker_declaration class_declaration "
    "class_constructor_declaration function_body_declaration task_body_declaration seq_block par_block generate_block generate_region "
    "case_generate_construct data_type constraint_block constraint_set covergroup_declaration bins_or_empty clocking_declaration specify_block ";
// And the children among them that say what the block is, by their field or their type.
constexpr std::string_view kNotStatementFields = " name condition alternative value label superclass superclasses ";
constexpr std::string_view kNotStatements = " attributes superclasses type_identifier identifier ";

bool among(std::string_view word, std::string_view list) {
    if (word.empty()) return false;
    for (size_t at = list.find(word); at != std::string_view::npos; at = list.find(word, at + 1))
        if (at > 0 && list[at - 1] == ' ' && list[at + word.size()] == ' ') return true;
    return false;
}

// Whether what ends in `t` is a whole statement of SystemVerilog's, whose
// nodes have their names, types and ports beside their statements: it ends
// in ; or }, or in a word that closes a block, with its label or without.
bool sv_statement(std::string_view t) {
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    auto word = [&] {
        while (!t.empty() && space(t.back())) t.remove_suffix(1);
        size_t a = t.size();
        while (a > 0 && (std::isalnum(static_cast<unsigned char>(t[a - 1])) || t[a - 1] == '_')) --a;
        const std::string_view w = t.substr(a);
        t.remove_suffix(w.size());
        while (!t.empty() && space(t.back())) t.remove_suffix(1);
        return w;
    };
    const std::string_view last = word();
    auto closes = [](std::string_view w) { return w.starts_with("end") || w.starts_with("join"); };
    if (last.empty()) return t.ends_with(';') || t.ends_with('}');
    if (closes(last)) return true;
    if (!t.ends_with(':')) return false;
    t.remove_suffix(1);
    return closes(word());
}

}  // namespace

// A node and those it is in, as ranges, after those found already.
static void around_nodes(TSNode from, std::vector<std::pair<u64, u64>>* ranges, u64 lo, u64 hi) {
    u64 have_lo = ranges->empty() ? lo : ranges->back().first, have_hi = ranges->empty() ? hi : ranges->back().second;
    auto offer = [&](u64 a, u64 b) {
        if (a <= have_lo && b >= have_hi && (a < have_lo || b > have_hi)) {
            ranges->emplace_back(a, b);
            have_lo = a, have_hi = b;
        }
    };
    for (TSNode n = from; !ts_node_is_null(n); n = ts_node_parent(n)) {
        const u32 count = ts_node_child_count(n);
        if (count >= 2) {
            const TSNode first = ts_node_child(n, 0), last = ts_node_child(n, count - 1);
            const std::string_view a = ts_node_type(first), b = ts_node_type(last);
            if (!ts_node_is_named(first) && !ts_node_is_named(last) &&
                ((a == "(" && b == ")") || (a == "[" && b == "]") || (a == "{" && b == "}") || (a == "\"" && b == "\"")))
                offer(ts_node_end_byte(first), ts_node_start_byte(last));
        }
        offer(ts_node_start_byte(n), ts_node_end_byte(n));
    }
}

// On the worker: a question, of the tree as it is (which is of the text it
// was asked about: the edits before it were sent first).
void Syntax::answer(Ask& q) {
    Engine& e = *engine_;
    q.ok = false;
    if (e.reader) {
        if (!e.read_facts || tree_version_ != q.version) return;
        if (q.kind == Ask::kAll) q.all = e.read_shape, q.ok = true;
        else if (q.kind == Ask::kFacts) q.facts = e.read_facts, q.ok = true;
        return;
    }
    if (!e.tree || tree_version_ != q.version) return;
    const u32 size = e.snap.size;
    if (q.kind == Ask::kAll) {
        e.shape(0, size, &q.all, false);
        q.ok = true;
        return;
    }
    // (In a Markdown code block, asked of its code.)
    u32 base = 0;
    TSNode content{};
    Engine* block = e.block_at(static_cast<u32>(std::min<u64>(q.lo, size)), static_cast<u32>(std::min<u64>(q.kind == Ask::kAround ? q.hi : q.lo, size)), &base, &content);
    if (block) {
        Ask in;
        in.kind = q.kind;
        in.lo = std::min<u64>(q.lo, size) - base;
        in.hi = std::min<u64>(std::max(q.lo, q.hi), size) - base;
        answer_tree(*block, in);
        for (SyntaxStatements& b : in.blocks)
            for (SyntaxStatements::Item& i : b.items) i.start += base, i.end += base;
        if (in.exits.end) in.exits.start += base, in.exits.end += base;
        for (auto* list : {&in.exits.exits, &in.exits.inner})
            for (auto& [a, b] : *list) a += base, b += base;
        for (auto& [a, b] : in.ranges) a += base, b += base;
        q.blocks = std::move(in.blocks), q.exits = std::move(in.exits), q.ranges = std::move(in.ranges), q.ok = in.ok;
        if (q.kind == Ask::kAround) around_nodes(content, &q.ranges, q.lo, q.hi);  // (then what the block is in)
        return;
    }
    answer_tree(e, q);
}

void Syntax::answer_tree(Engine& e, Ask& q) {
    const u32 size = e.snap.size;
    if (q.kind == Ask::kStatements) {
        // From the root down to the byte, each node on the way whose children are statements.
        const u32 at = static_cast<u32>(std::min<u64>(q.lo, size));
        const bool verilog = e.bundle && e.bundle->verilog;
        TSTreeCursor c = ts_tree_cursor_new(ts_tree_root_node(e.tree));
        std::string tail;
        for (;;) {
            const TSNode n = ts_tree_cursor_current_node(&c);
            if (among(ts_node_type(n), kStatementNodes) && ts_tree_cursor_goto_first_child(&c)) {
                SyntaxStatements b;
                u64 super = ~0ull;  // (SystemVerilog's super.new(...), which its grammar leaves in pieces: first, and to stay so)
                do {
                    const TSNode k = ts_tree_cursor_current_node(&c);
                    const u32 s = ts_node_start_byte(k), to = ts_node_end_byte(k);
                    const std::string_view type = ts_node_type(k);
                    if (verilog && type == "super") super = s;
                    if (verilog && type == ";" && super != ~0ull) b.items.push_back({std::exchange(super, ~0ull), to, true});
                    if (!ts_node_is_named(k) || to <= s || type.find("comment") != std::string_view::npos) continue;
                    const char* field = ts_tree_cursor_current_field_name(&c);
                    if ((field && among(field, kNotStatementFields)) || among(type, kNotStatements)) continue;
                    bool fixed = type == "access_specifier" || type == "ERROR" || type.find("directive") != std::string_view::npos;
                    if (!fixed && ts_node_is_extra(k)) continue;
                    if (verilog && !fixed) {
                        tail.clear();
                        e.snap.copy(to - s > 200 ? to - 200 : s, std::min<u32>(to - s, 200), &tail);
                        if (type.ends_with("_header") || (type != "bins_or_options" && !sv_statement(tail))) continue;
                    }
                    b.items.push_back({s, to, fixed});
                } while (ts_tree_cursor_goto_next_sibling(&c));
                ts_tree_cursor_goto_parent(&c);
                if (!b.items.empty()) q.blocks.push_back(std::move(b));
            }
            if (ts_tree_cursor_goto_first_child_for_byte(&c, at) < 0) break;
            if (ts_node_start_byte(ts_tree_cursor_current_node(&c)) > at) break;  // (between two)
        }
        ts_tree_cursor_delete(&c);
        std::ranges::reverse(q.blocks);
        q.ok = true;
        return;
    }
    if (q.kind == Ask::kExits) {
        e.exits(static_cast<u32>(std::min<u64>(q.lo, size)), &q.exits);
        q.ok = true;
        return;
    }
    // The nodes around the range, each larger than the last; a node in
    // brackets offers what is between them first.
    const u32 lo = static_cast<u32>(std::min<u64>(q.lo, size)), hi = static_cast<u32>(std::min<u64>(q.hi, size));
    around_nodes(ts_node_descendant_for_byte_range(ts_tree_root_node(e.tree), lo, hi), &q.ranges, lo, hi);
    q.ok = true;
}

SyntaxStats Syntax::stats() {
    std::lock_guard lk(mu_);
    return stats_;
}

// ---------------------------------------------------------------- worker thread

void Syntax::run() {
    thread_soon(Soon::kWaitedFor);
    const auto waiting = [](const Ask& a) { return a.kind != Ask::kNone && !a.answered; };
    for (;;) {
        Job job;
        Ask q;
        bool soon = false;
        {
            std::unique_lock lk(mu_);
            wake_.wait(lk, [&] { return job_.valid || waiting(ask_) || waiting(soon_) || quit_; });
            if (quit_) return;
            if (job_.valid) {  // (a question waits for the text before it to be parsed)
                job = std::move(job_);
                job_ = Job{};
                pending_.store(false);
            } else {
                soon = !waiting(ask_);  // (one that is waited for goes first)
                const Ask& from = soon ? soon_ : ask_;
                q.kind = from.kind;
                q.version = from.version;
                q.lo = from.lo;
                q.hi = from.hi;
            }
            busy_ = true;
        }
        if (job.valid) work(job);
        else answer(q);
        {
            std::lock_guard lk(mu_);
            busy_ = false;
            if (job.valid) ++stats_.jobs;
            else if (Ask& to = soon ? soon_ : ask_; to.kind == q.kind && to.version == q.version && !to.answered) {
                to.ranges = std::move(q.ranges);
                to.blocks = std::move(q.blocks);
                to.all = std::move(q.all);
                to.exits = std::move(q.exits);
                to.facts = std::move(q.facts);
                to.ok = q.ok;
                to.answered = true;
            }
        }
        idle_.notify_all();
    }
}

void Syntax::publish(Result&& r) {
    {
        std::lock_guard lk(mu_);
        if (result_.valid && result_.has_names && !r.has_names) {  // an uncollected result carried the names
            r.names = std::move(result_.names);
            r.has_names = true;
        }
        if (result_.valid && r.message.empty()) r.message = std::move(result_.message);
        r.valid = true;
        result_ = std::move(r);
    }
    if (notify_) notify_();
}

// A TextReader's language: the text read whole, each time it changes (its
// colours are the whole text's, so a scroll asks for nothing more).
void Syntax::work_reader(Job& job) {
    Engine& e = *engine_;
    if (!job.reparse) return;
    const u64 t0 = now_ns();
    e.snap = std::move(job.snap);
    e.snap.index();
    e.text.clear();
    e.snap.copy(0, e.snap.size, &e.text);
    TextRead got = e.reader->read(e.text);
    if (cancel_.load(std::memory_order_relaxed)) return;
    Result out;
    out.version = job.version;
    out.hl.base = 0;
    out.hl.end = e.snap.size;
    out.hl.off = std::move(got.off);
    out.hl.style = std::move(got.style);
    out.hl.seal();
    out.shape = got.shape;
    out.facts = got.facts;
    e.read_shape = std::move(got.shape);
    e.read_facts = std::move(got.facts);
    tree_version_ = job.version;
    if (!e.names_sent) {
        out.names.emplace_back();
        out.names.insert(out.names.end(), e.reader->styles.begin(), e.reader->styles.end());
        out.has_names = true;
        e.names_sent = true;
    }
    {
        std::lock_guard lk(mu_);
        stats_.parse_ms = static_cast<double>(now_ns() - t0) * 1e-6;
        stats_.marks = out.hl.size();
    }
    publish(std::move(out));
}

void Syntax::work(Job& job) {
    Engine& e = *engine_;
    if (e.reader) return work_reader(job);
    if (e.failed) return;  // nothing will work; the editor turns highlighting off
    auto fail = [&](const std::string& why) {
        e.failed = true;
        Result r;
        r.failed = true;
        r.message = why;
        publish(std::move(r));
    };
    auto since = [](u64 t0) { return static_cast<double>(now_ns() - t0) * 1e-6; };
    auto gone = [&] { return cancel_.load(std::memory_order_relaxed); };
    auto superseded = [&] { return gone() || pending_.load(std::memory_order_relaxed); };

    // First request: find the grammar. Its highlight query starts compiling
    // on other threads right away, while this one parses.
    if (!e.bundle) {
        std::string err;
        e.bundle = get_bundle(lang_, opt_, &err);
        if (!e.bundle) return fail(err);
        e.parser = ts_parser_new();
        if (!ts_parser_set_language(e.parser, e.bundle->language))
            return fail("grammar for " + lang_ + " does not match this tree-sitter version");
    }

    // Parses the snapshot, reusing `old` where the text did not change.
    // Null means the editor let go of the document meanwhile.
    auto parse = [&](TSTree* old) {
        TSInput input;
        input.payload = &e.snap;
        input.read = [](void* payload, uint32_t byte, TSPoint, uint32_t* n) {
            return static_cast<const Snapshot*>(payload)->read(byte, n);
        };
        input.encoding = TSInputEncodingUTF8;
        input.decode = nullptr;
        TSParseOptions po;
        po.payload = this;
        po.progress_callback = [](TSParseState* s) {
            return static_cast<Syntax*>(s->payload)->cancel_.load(std::memory_order_relaxed);
        };
        TSTree* t = ts_parser_parse_with_options(e.parser, old, input, po);
        if (!t) ts_parser_reset(e.parser);
        return t;
    };
    auto forget_walk = [&] {
        if (e.walking) ts_tree_cursor_delete(&e.walk);
        e.walking = false;
    };

    // Picks the compiled query: the whole one if it is ready, its slices if
    // they are, else waits for whichever comes first. False: failed or gone.
    auto choose = [&] {
        Bundle& b = *e.bundle;
        std::unique_lock lk(b.mu);
        const std::vector<QuerySet>* pick = nullptr;
        for (;;) {
            if (b.whole_done && !b.whole.empty()) pick = &b.whole;
            else if (b.parts_done && b.parts_usable && !b.parts.empty()) pick = &b.parts;
            if (pick || (b.whole_done && b.parts_done)) break;
            b.cv.wait_for(lk, std::chrono::milliseconds(2));
            if (gone()) return false;
        }
        if (!pick) {
            const std::string why = b.error.empty() ? "no usable highlight query for " + lang_ : b.error;
            lk.unlock();
            fail(why);
            return false;
        }
        if (pick != e.sets || !e.names_sent) {
            e.find_bracket_styles(b.names);
        }
        if (pick != e.sets) {
            const bool first = e.sets == nullptr;
            e.use(pick);
            e.paint_valid = false;  // repaint with the query now in use
            e.names_sent = false;
            e.extra_names.clear();  // (the bundle's names may have grown: the injected ones' ids come after them again)
            if (first) {
                std::lock_guard lk2(mu_);
                stats_.setup_ms = since(attached_ns_);
            }
        }
        return true;
    };

    auto send = [&] {
        Result out;
        out.version = job.version;
        e.marks(&out.hl);
        out.shape = std::move(e.shaped);
        if (!e.names_sent) {
            std::lock_guard lk(e.bundle->mu);
            out.names = e.bundle->names;
            out.names.insert(out.names.end(), e.extra_names.begin(), e.extra_names.end());
            out.has_names = true;
            e.names_sent = true;
        }
        {
            std::lock_guard lk(mu_);
            stats_.marks = out.hl.size();
            stats_.parts = static_cast<u32>(e.sets->size());
        }
        publish(std::move(out));
    };
    // Highlights all of [lo, hi) and makes it the kept range.
    auto full_pass = [&](u32 lo, u32 hi, auto&& stale) {
        if (hi <= lo) {
            e.paint_valid = false;
            e.paint_lo = e.paint_hi = lo;
            return true;
        }
        if (!e.collect(lo, hi, stale)) return false;
        e.paint.resize(hi - lo);
        e.paint_lo = lo;
        e.paint_hi = hi;
        e.paint_valid = true;
        e.paint_caps(lo, hi);
        e.inject(lo, hi);
        e.shape(lo, hi, &e.shaped, true);
        e.shape_blocks(&e.shaped);
        return true;
    };

    // The same, sent; then the texts in other languages that one pass left,
    // a pass at a time, each sent, until none is or something newer waits.
    e.vis_lo = static_cast<u32>(job.vis_lo), e.vis_hi = static_cast<u32>(job.vis_hi);
    auto send_full = [&](u32 lo, u32 hi) {
        if (!full_pass(lo, hi, superseded)) return false;
        send();
        for (int passes = 0; e.inject_more && passes < 256; ++passes) {
            if (superseded()) return false;
            e.inject(lo, hi);
            e.shape(lo, hi, &e.shaped, true);
            e.shape_blocks(&e.shaped);
            send();
        }
        return true;
    };

    if (job.reparse) {
        if (e.tree) {
            for (const TextEdit& ed : job.edits) {
                TSInputEdit ie;
                ie.start_byte = static_cast<u32>(ed.start);
                ie.old_end_byte = static_cast<u32>(ed.old_end);
                ie.new_end_byte = static_cast<u32>(ed.new_end);
                ie.start_point = {ed.start_row, ed.start_col};
                ie.old_end_point = {ed.old_end_row, ed.old_end_col};
                ie.new_end_point = {ed.new_end_row, ed.new_end_col};
                ts_tree_edit(e.tree, &ie);
                e.shift_paint(ed);
            }
        }
        e.snap = std::move(job.snap);
        e.snap.index();

        // A big file takes a while to parse (about 13 MB a second). When the
        // window is near its start, parse just that much first: text up to a
        // point parses the same whatever follows, so the first screen gets
        // its colours at once and the full parse follows.
        const u32 full = e.snap.size;
        const u64 quick_end = job.hi + (64u << 10);
        if (!e.tree && full > (256u << 10) && quick_end < full / 2) {
            const u64 t0 = now_ns();
            e.snap.size = static_cast<u32>(quick_end);
            TSTree* quick = parse(nullptr);
            e.snap.size = full;
            if (!quick) return;
            e.tree = quick;
            const bool shown = choose() && full_pass(static_cast<u32>(std::min<u64>(job.lo, quick_end)),
                                                     static_cast<u32>(std::min<u64>(job.hi, quick_end)), gone);
            if (shown) send();
            forget_walk();
            ts_tree_delete(quick);
            e.tree = nullptr;
            if (!shown) return;
            std::unique_lock lk(mu_);
            stats_.quick_ms = since(t0);
            // The first screen is coloured. If asked to, let the caller get
            // its window up before starting the long parse.
            wake_.wait(lk, [&] { return !held_.load() || quit_; });
            if (quit_) return;
        }

        const u64 t0 = now_ns();
        TSTree* next = parse(e.tree);
        if (!next) return;
        if (e.tree) ts_tree_delete(e.tree);
        e.tree = next;
        tree_version_ = job.version;
        forget_walk();
        std::lock_guard lk(mu_);
        stats_.parse_ms = since(t0);
    }
    if (!e.tree || !choose()) return;

    const u32 size = e.snap.size;
    const u32 lo = static_cast<u32>(std::min<u64>(job.lo, size)), hi = static_cast<u32>(std::min<u64>(job.hi, size));
    const u32 vlo = static_cast<u32>(std::min<u64>(job.vis_lo, size)), vhi = static_cast<u32>(std::min<u64>(job.vis_hi, size));

    // After an edit, the lines on screen first: a small pass, sent at once.
    if (job.reparse && e.paint_valid && vlo >= e.paint_lo && vhi <= e.paint_hi && vhi > vlo) {
        const u64 t0 = now_ns();
        if (!e.collect(vlo, vhi, gone)) return;
        e.paint_caps(vlo, vhi);
        e.inject(vlo, vhi);
        e.shape(vlo, vhi, &e.shaped, true);
        e.shape_blocks(&e.shaped);
        send();
        std::lock_guard lk(mu_);
        stats_.visible_ms = since(t0);
    }
    // Then the whole range, unless something newer is already waiting.
    const u64 t0 = now_ns();
    if (!send_full(lo, hi)) return;
    {
        std::lock_guard lk(mu_);
        stats_.query_ms = since(t0);
    }
    // A language inside this one whose grammar was still compiling (the
    // first Markdown file with a Python block, say): the host's colours are
    // sent without it, and once it is ready the range is painted again.
    // (Every one of them: Markdown's front matter (YAML) and its inline
    // text, say, each compiling at once.)
    if (const std::vector<std::shared_ptr<Bundle>> waiting = std::move(e.inject_waiting); !waiting.empty()) {
        e.inject_waiting.clear();
        const u64 until = now_ns() + 10'000'000'000ull;
        for (const std::shared_ptr<Bundle>& other : waiting) {
            std::unique_lock lk(other->mu);
            while (!(other->whole_done && !other->whole.empty()) && !(other->parts_done && other->parts_usable && !other->parts.empty()) && !(other->whole_done && other->parts_done)) {
                other->cv.wait_for(lk, std::chrono::milliseconds(5));
                if (superseded() || now_ns() > until) return;
            }
        }
        send_full(lo, hi);
    }
}

}  // namespace blit
