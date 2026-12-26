#include "spell.hpp"

#include <algorithm>
#include <unordered_set>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>

#include "casemap.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

#if !defined(__APPLE__) && !defined(_WIN32)
#include <iconv.h>

#include <hunspell/hunspell.h>
#endif

namespace blit {

namespace {

// A word as dictionaries have it: its apostrophes straight.
std::string straight(std::string_view word) {
    std::string w(word);
    for (size_t at = 0; (at = w.find("\xE2\x80\x99", at)) != std::string::npos; ++at) w.replace(at, 3, "'");
    return w;
}

}  // namespace

// ---------------------------------------------------------------- the languages

namespace {

// A language's name to compare: "pt-BR" as "pt_br"; and the language alone, "pt".
std::string plain(std::string_view name) {
    std::string out = str_lower(name);
    std::ranges::replace(out, '-', '_');
    return out;
}
std::string tongue(std::string_view name) {
    const std::string p = plain(name);
    return p.substr(0, p.find('_'));
}

}  // namespace

std::vector<std::string> spell_languages(std::string_view setting) {
    std::vector<std::string> out;
    for (size_t at = 0; at < setting.size();) {
        const size_t end = std::min(setting.find_first_of(", ;", at), setting.size());
        const std::string_view l = setting.substr(at, end - at);
        if (!l.empty() && std::ranges::none_of(out, [&](const std::string& o) { return plain(o) == plain(l); })) out.emplace_back(l);
        at = end + 1;
    }
    if (out.empty()) out.emplace_back("en");
    return out;
}

std::string spell_pick(std::string_view language, const std::vector<std::string>& there) {
    auto named = [&](const std::string& name) {
        const auto at = std::ranges::find(there, name, [](const std::string& t) { return plain(t); });
        return at == there.end() ? std::string() : *at;
    };
    const std::string whole = plain(language), bare = tongue(language);
    std::vector<std::string> wanted = {bare + "_" + bare, bare};  // ("de": de_DE, then de)
    if (bare == "en") wanted = {"en_us", "en_gb", "en"};
    if (whole != bare) wanted.insert(wanted.begin(), whole);
    for (const std::string& w : wanted)
        if (std::string got = named(w); !got.empty()) return got;
    std::string other;
    for (const std::string& t : there)
        if (plain(t).starts_with(bare + "_") && (other.empty() || t < other)) other = t;
    return other;
}

namespace {

// The scripts words are told apart by. A letter past ASCII that is in none
// of the others is Latin's (é, ß, ő).
enum : SpellScripts { kLatin = 2, kGreek = 4, kCyrillic = 8, kArmenian = 16, kHebrew = 32, kArabic = 64, kIndic = 128, kGeorgian = 256, kHangul = 512, kOther = 1024 };

SpellScripts script_of(u32 cp) {
    if (cp < 0x80) return kSpellAscii;
    if (cp < 0x370 || (cp >= 0x1E00 && cp < 0x1F00) || cp == 0x2060 || (cp >= 0x200C && cp <= 0x200D)) return kLatin;
    if (cp < 0x400 || (cp >= 0x1F00 && cp < 0x2000)) return kGreek;
    if (cp < 0x530) return kCyrillic;
    if (cp < 0x590) return kArmenian;
    if (cp < 0x600) return kHebrew;
    if (cp < 0x780) return kArabic;
    if (cp >= 0x900 && cp < 0xE00) return kIndic;
    if (cp >= 0x10A0 && cp < 0x1100) return kGeorgian;
    if ((cp >= 0xAC00 && cp < 0xD7A4) || (cp >= 0x1100 && cp < 0x1200)) return kHangul;
    return kOther;  // (scripts with no blanks between words among them: never checked)
}

}  // namespace

bool spell_english(const std::vector<std::string>& languages) {
    return std::ranges::any_of(languages, [](const std::string& l) { return tongue(l) == "en"; });
}

SpellScripts spell_scripts(const std::vector<std::string>& languages) {
    static constexpr std::pair<std::string_view, SpellScripts> kOwn[] = {
        {" el ", kGreek}, {" ru uk be bg mk mn kk ky tg tt ", kCyrillic}, {" sr ", kCyrillic | kLatin | kSpellAscii}, {" hy ", kArmenian}, {" he yi ", kHebrew},
        {" ar fa ur ps ckb ", kArabic}, {" hi mr ne sa bn as pa gu or ta te kn ml si ", kIndic}, {" ka ", kGeorgian}, {" ko ", kHangul}};
    SpellScripts out = 0;
    for (const std::string& l : languages) {
        const std::string bare = " " + tongue(l) + " ";
        SpellScripts own = bare == " en " ? kSpellAscii : kSpellAscii | kLatin;
        for (const auto& [names, scripts] : kOwn)
            if (names.find(bare) != std::string_view::npos) own = scripts;
        out |= own;
    }
    return out;
}

// ---------------------------------------------------------------- the words

std::vector<std::pair<u32, u32>> spell_words(std::string_view t, SpellScripts scripts) {
    std::vector<std::pair<u32, u32>> out;
    // How many bytes the letter at `at` takes: 0 if there is none (a sign, a
    // blank, a digit; past ASCII a curly quote, a dash, an ellipsis, an emoji).
    auto letter = [&](size_t at) -> size_t {
        if (at >= t.size()) return 0;
        const unsigned char c = static_cast<unsigned char>(t[at]);
        if (c < 0x80) return std::isalpha(c) ? 1 : 0;
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(t.data()) + at, t.size() - at);
        // (In words, though word_class has them as signs: the feminine and
        // masculine ordinals, a soft hyphen, a micro sign, joiners.)
        const bool in_words = d.cp == 0xAA || d.cp == 0xAD || d.cp == 0xB5 || d.cp == 0xBA || (d.cp >= 0x200C && d.cp <= 0x200D) || d.cp == 0x2060;
        return in_words || (word_class(d.cp) >= 2 && !cp_pictographic(d.cp)) ? std::max<size_t>(d.len, 1) : 0;
    };
    // An apostrophe, straight or curly: its bytes.
    auto apostrophe = [&](size_t at) -> size_t { return t[at] == '\'' ? 1 : t.substr(at).starts_with("\xE2\x80\x99") ? 3 : 0; };
    size_t i = 0;
    while (i < t.size()) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        if (!letter(i) && !std::isdigit(c) && c != '_') {
            i += c < 0x80 ? 1 : std::max<size_t>(decode_utf8(reinterpret_cast<const u8*>(t.data()) + i, t.size() - i).len, 1);
            continue;
        }
        // A run of what names are made of; it counts only if it is a word.
        size_t e = i;
        bool code = false, caps = true;  // (a name in code; nothing but capitals)
        size_t letters = 0;
        SpellScripts in = 0;
        while (e < t.size()) {
            const unsigned char d = static_cast<unsigned char>(t[e]);
            if (const size_t n = letter(e)) {
                const u32 cp = d < 0x80 ? d : decode_utf8(reinterpret_cast<const u8*>(t.data()) + e, t.size() - e).cp;
                in |= script_of(cp);
                if (case_lower(cp) == cp) caps = false;
                else if (e > i) code = true;
                ++letters;
                e += n;
            } else if (std::isdigit(d) || d == '_') {
                code = true;
                ++e;
            } else if (const size_t a = apostrophe(e); a && letter(e + a) && e > i) {
                e += a;
            } else {
                break;
            }
        }
        const bool joined = (i > 0 && (t[i - 1] == '.' || t[i - 1] == '/' || t[i - 1] == '\\' || t[i - 1] == '@' || t[i - 1] == ':' || t[i - 1] == '-' || t[i - 1] == '#' || t[i - 1] == '$')) ||
                            (e < t.size() && (t[e] == '/' || t[e] == '\\' || t[e] == '@' || t[e] == '(' ||
                                              // (a "." or ":" joining it to what follows: "example.com", "http://", "mailto:a"; not "Note: this")
                                              ((t[e] == '.' || t[e] == ':') && e + 1 < t.size() && (std::isalnum(static_cast<unsigned char>(t[e + 1])) || (t[e] == ':' && t[e + 1] == '/')))));
        // (A word of Latin letters with an accent is of the ASCII ones too: where only those are wanted, left out.)
        if (!code && !joined && !caps && (letters >= 3 || (in == kSpellAscii && e - i >= 3)) && !(in & ~scripts)) out.emplace_back(static_cast<u32>(i), static_cast<u32>(e - i));
        i = e;
    }
    return out;
}

#if !defined(__APPLE__) && !defined(_WIN32)

// Hunspell, linked in (third_party/hunspell), its dictionaries read the
// first time they are wanted, one for each language: the system's where it
// has one, else blit's own en_US (SCOWL's, installed beside the program in
// share/blit/hunspell, and in a build folder beside it in hunspell/).
namespace {

// A dictionary, and words between UTF-8 and the encoding it is in.
struct Dict {
    Hunhandle* h = nullptr;
    iconv_t in = kNo, out = kNo;  // (kNo: it is in UTF-8, or the system cannot convert its encoding)
    bool utf8 = false;
    static inline const iconv_t kNo = reinterpret_cast<iconv_t>(-1);

    Dict(const std::string& aff, const std::string& dic) : h(Hunspell_create(aff.c_str(), dic.c_str())) {
        if (!h) return;
        std::string name = Hunspell_get_dic_encoding(h);
        utf8 = str_lower(name) == "utf-8";
        if (utf8) return;
        if (name.starts_with("microsoft-")) name.erase(0, 10);
        if (name == "TIS620-2533") name = "TIS-620";
        in = ::iconv_open(name.c_str(), "UTF-8"), out = ::iconv_open("UTF-8", name.c_str());
    }
    Dict(const Dict&) = delete;
    Dict& operator=(const Dict&) = delete;
    ~Dict() {
        if (h) Hunspell_destroy(h);
        if (in != kNo) ::iconv_close(in);
        if (out != kNo) ::iconv_close(out);
    }
    // False: the word has a letter the encoding has not (or none can be converted).
    bool turned(iconv_t cd, std::string_view word, std::string* to) const {
        if (utf8 || std::ranges::none_of(word, [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) return *to = word, true;
        if (cd == kNo) return false;
        std::string from(word), room(word.size() * 4, '\0');
        char *f = from.data(), *t = room.data();
        size_t nf = from.size(), nt = room.size();
        ::iconv(cd, nullptr, nullptr, nullptr, nullptr);
        if (::iconv(cd, &f, &nf, &t, &nt) == static_cast<size_t>(-1)) return false;
        *to = room.substr(0, room.size() - nt);
        return true;
    }
    bool ok(const std::string& word) const {
        std::string w;
        if (!turned(in, word, &w)) return in == kNo;  // (nothing can be said of it)
        return Hunspell_spell(h, w.c_str()) != 0;
    }
    void add(const std::string& word) const {
        if (std::string w; turned(in, word, &w)) Hunspell_add(h, w.c_str());
    }
};

struct Hun {
    std::mutex mu;
    std::vector<std::string> languages = {"en"};
    bool tried = false;
    std::vector<std::unique_ptr<Dict>> dicts;
    std::string why;  // what is missing
};

Hun& hun() {
    static Hun x;
    return x;
}

std::string words_file() {
    const char* d = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    return (d && *d ? std::string(d) : std::string(home ? home : "") + "/.local/share") + "/blit/words";
}

// The dictionaries of a folder, by their names.
std::vector<std::string> dicts_in(const std::string& dir) {
    std::vector<std::string> out;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && e.name.ends_with(".dic") && !e.name.starts_with("hyph_")) out.push_back(e.name.substr(0, e.name.size() - 4));
    return out;
}

// (Under its lock.)
bool open_it(Hun& x) {
    if (x.tried) return !x.dicts.empty();
    x.tried = true;
    // (BLIT_HUNSPELL_DIRS, a list split by ':', in place of all of these, for the tests.)
    std::vector<std::string> dirs = {"/usr/share/hunspell", "/usr/share/myspell", "/usr/share/myspell/dicts", "/usr/local/share/hunspell"};
    if (const std::string dir(path_dir(program_path())); !dir.empty()) {  // (blit's own: installed, or in a build folder)
        dirs.push_back(dir + "/../share/blit/hunspell");
        dirs.push_back(dir + "/hunspell");
    }
    if (const char* e = std::getenv("BLIT_HUNSPELL_DIRS"); e && *e) {
        dirs.clear();
        for (std::string_view l = e; !l.empty();) {
            const size_t colon = l.find(':');
            dirs.emplace_back(l.substr(0, colon));
            l = colon == std::string_view::npos ? std::string_view{} : l.substr(colon + 1);
        }
    }
    std::vector<std::pair<std::string, std::vector<std::string>>> there;
    for (const std::string& dir : dirs) there.emplace_back(dir, dicts_in(dir));
    std::string missing;
    for (const std::string& l : x.languages) {
        std::unique_ptr<Dict> got;
        // (The country asked for, in any folder, before another in an earlier one; then the first folder with
        // one, the system's before blit's own.)
        for (const bool exact : {true, false})
            for (const auto& [dir, names] : there) {
                if (got) break;
                const std::string name = spell_pick(l, names);
                if (name.empty() || (exact && (plain(l) == tongue(l) || plain(name) != plain(l)))) continue;
                got = std::make_unique<Dict>(dir + "/" + name + ".aff", dir + "/" + name + ".dic");
                if (!got->h) got.reset();
            }
        if (got) x.dicts.push_back(std::move(got));
        else if (tongue(l) == "en") missing += std::string(missing.empty() ? "" : ", and ") + "there is no English dictionary (en_US, en_GB or en) for Hunspell on " + machine_name({});
        else missing += std::string(missing.empty() ? "" : ", and ") + "there is no dictionary of \"" + l + "\" for Hunspell on " + machine_name({});
    }
    x.why = std::move(missing);
    if (x.dicts.empty()) return false;
    if (FILE* f = std::fopen(words_file().c_str(), "rb")) {  // (the words added before)
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            std::string w(line);
            while (!w.empty() && (w.back() == '\n' || w.back() == '\r')) w.pop_back();
            if (!w.empty())
                for (const auto& d : x.dicts) d->add(w);
        }
        std::fclose(f);
    }
    return true;
}

}  // namespace

void spell_use(const std::vector<std::string>& languages) {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    if (x.languages == languages) return;
    x.languages = languages;
    x.dicts.clear(), x.why.clear(), x.tried = false;
}

bool spell_ready() {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    return open_it(x);
}

std::string spell_missing() {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    return x.why;
}

bool spell_ok(std::string_view word) {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    if (!open_it(x)) return true;
    const std::string w = straight(word);
    return std::ranges::any_of(x.dicts, [&](const auto& d) { return d->ok(w); });
}

std::vector<std::string> spell_suggest(std::string_view word) {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    std::vector<std::string> out;
    if (!open_it(x)) return out;
    for (const auto& d : x.dicts) {
        std::string w;
        if (!d->turned(d->in, straight(word), &w)) continue;
        char** list = nullptr;
        const int n = Hunspell_suggest(d->h, &list, w.c_str());
        for (int i = 0; i < n && out.size() < 12; ++i)
            if (std::string s; d->turned(d->out, list[i], &s) && std::ranges::find(out, s) == out.end()) out.push_back(std::move(s));
        if (list) Hunspell_free_list(d->h, &list, n);
    }
    return out;
}

void spell_learn(std::string_view word) {
    Hun& x = hun();
    std::lock_guard lock(x.mu);
    if (!open_it(x)) return;
    const std::string w = straight(word);
    for (const auto& d : x.dicts) d->add(w);
    if (FILE* f = std::fopen(words_file().c_str(), "ab")) {
        std::fprintf(f, "%s\n", w.c_str());
        std::fclose(f);
    }
}

#elif defined(__APPLE__)

extern "C" {
int blit_spell_ready(void);
int blit_spell_languages(char* out, size_t room);
int blit_spell_ok(const char* s, size_t n, const char* language);
int blit_spell_suggest(const char* s, size_t n, const char* language, char* out, size_t room);
void blit_spell_learn(const char* s, size_t n);
}

namespace {

// What a call of the above wrote: so many strings, each ended by a 0.
std::vector<std::string> strings_of(const char* buf, int n) {
    std::vector<std::string> out;
    for (size_t at = 0; n > 0; --n) {
        out.emplace_back(buf + at);
        at += out.back().size() + 1;
    }
    return out;
}

// The system's names of the languages in use ("en", "pt_BR"), and what is missing.
struct Mac {
    std::mutex mu;
    std::vector<std::string> languages = {"en"}, names;
    bool tried = false;
    std::string why;
};

Mac& mac() {
    static Mac x;
    return x;
}

// (A copy: the checker is asked with nothing locked.)
std::vector<std::string> names_now() {
    Mac& x = mac();
    std::lock_guard lock(x.mu);
    if (x.tried) return x.names;
    x.tried = true;
    static const bool ready = blit_spell_ready() != 0;
    if (!ready) return x.why = "the system's spell checker cannot be reached on this Mac", x.names;
    char buf[4096];
    const std::vector<std::string> there = strings_of(buf, blit_spell_languages(buf, sizeof buf));
    for (const std::string& l : x.languages) {
        // (English with no country is "en": the system's own, whichever that is.)
        const std::string name = plain(l) == "en" ? "en" : spell_pick(l, there);
        if (!name.empty()) x.names.push_back(name);
        else x.why += std::string(x.why.empty() ? "" : ", and ") + "the system's spell checker has no \"" + l + "\" on this Mac";
    }
    return x.names;
}

}  // namespace

void spell_use(const std::vector<std::string>& languages) {
    Mac& x = mac();
    std::lock_guard lock(x.mu);
    if (x.languages == languages) return;
    x.languages = languages;
    x.names.clear(), x.why.clear(), x.tried = false;
}
bool spell_ready() { return !names_now().empty(); }
std::string spell_missing() {
    names_now();
    std::lock_guard lock(mac().mu);
    return mac().why;
}
bool spell_ok(std::string_view word) {
    const std::vector<std::string> names = names_now();
    return names.empty() || std::ranges::any_of(names, [&](const std::string& l) { return blit_spell_ok(word.data(), word.size(), l.c_str()) != 0; });
}
std::vector<std::string> spell_suggest(std::string_view word) {
    std::vector<std::string> out;
    for (const std::string& l : names_now()) {
        char buf[2048];
        for (std::string& s : strings_of(buf, blit_spell_suggest(word.data(), word.size(), l.c_str(), buf, sizeof buf)))
            if (out.size() < 12 && std::ranges::find(out, s) == out.end()) out.push_back(std::move(s));
    }
    return out;
}
void spell_learn(std::string_view word) { blit_spell_learn(word.data(), word.size()); }

#else

void spell_use(const std::vector<std::string>&) {}
bool spell_ready() { return false; }
std::string spell_missing() { return "there is no spell checker blit can use here"; }
bool spell_ok(std::string_view) { return true; }
std::vector<std::string> spell_suggest(std::string_view) { return {}; }
void spell_learn(std::string_view) {}

#endif

bool spell_technical(std::string_view word) {
    static const std::unordered_set<std::string_view> kWords = {
        // C, C++ and systems
        "malloc", "calloc", "realloc", "struct", "structs", "enum", "enums", "typedef", "typedefs", "constexpr", "consteval", "noexcept", "nullptr", "sizeof",
        "alignof", "decltype", "const", "inline", "inlined", "namespace", "namespaces", "lambda", "lambdas", "ptr", "ptrs", "args", "argv", "argc", "kwargs",
        "stdin", "stdout", "stderr", "printf", "sprintf", "snprintf", "fprintf", "scanf", "strcpy", "strlen", "memcpy", "memset", "memmove", "mmap", "munmap",
        "mutex", "mutexes", "async", "await", "coroutine", "coroutines", "iterator", "iterators", "iter", "init", "inits", "deinit", "dtor", "ctor", "ctors",
        "dtors", "vtable", "rvalue", "lvalue", "rvalues", "lvalues", "accessor", "accessors", "getter", "getters", "setter", "setters", "bool", "bools",
        "int", "ints", "uint", "float", "floats", "src", "dst", "tmp", "buf", "bufs", "len", "addr", "addrs", "idx", "num", "nums", "func", "funcs", "param",
        "params", "config", "configs", "repo", "repos", "dir", "dirs", "env", "envs", "util", "utils", "impl", "impls", "deps", "lib", "libs", "libc", "glibc",
        "newlib", "toolchain", "toolchains", "linker", "linkers", "cmake", "makefile", "makefiles", "ninja", "clangd", "gdb", "lldb", "valgrind", "sanitizer",
        "sanitizers", "segfault", "segfaults", "syscall", "syscalls", "errno", "endian", "endianness", "dereference", "dereferenced", "dereferencing",
        "refactor", "refactored", "refactoring", "backend", "backends", "frontend", "frontends", "runtime", "runtimes", "codegen", "multithreaded", "threadpool",
        "allocator", "allocators", "deallocate", "deallocated", "deallocation", "unaligned", "bitfield", "bitfields", "bitmask", "bitmasks", "hashmap",
        "hashtable", "dict", "dicts", "tuple", "tuples", "json", "yaml", "toml", "regex", "regexes", "utf", "ascii", "unicode", "http", "https", "url", "urls",
        "uri", "uris", "api", "apis", "cli", "gui", "ui", "ux", "ok", "todo", "fixme", "xxx", "eof", "nul", "nullable", "boolean", "booleans", "bitwise",
        "unsigned", "signedness", "overflowed", "underflow", "underflows", "subnormal", "denormal", "simd", "avx", "sse", "neon", "opcode", "opcodes",
        "mnemonic", "mnemonics", "prologue", "epilogue", "callee", "callees", "inlining", "memoize", "memoized", "precompute", "precomputed", "lookup",
        "lookups", "pointee", "pointees", "aliasing", "struct's", "enum's",
        // Python and data
        "numpy", "scipy", "pandas", "matplotlib", "pytest", "dtype", "dtypes", "ndarray", "ndarrays", "docstring", "docstrings", "stdlib", "venv", "virtualenv",
        "pyproject", "setuptools", "pybind", "ctypes", "cython", "jupyter", "csv", "tsv", "parquet", "hdf", "dataframe", "dataframes", "matlab", "simulink",
        // Hardware, HDL, embedded
        "verilog", "systemverilog", "vhdl", "testbench", "testbenches", "posedge", "negedge", "clk", "rst", "fsm", "fsms", "alu", "fifo", "fifos", "sram",
        "dram", "bram", "lut", "luts", "dsp", "dsps", "fpga", "fpgas", "asic", "asics", "rtl", "synth", "netlist", "netlists", "bitstream", "bitstreams",
        "uart", "uarts", "spi", "gpio", "gpios", "dma", "irq", "irqs", "isr", "isrs", "nvic", "rtos", "mcu", "mcus", "soc", "socs", "baud", "debounce",
        "debounced", "debouncing", "mux", "muxes", "demux", "flops", "flipflop", "latched", "combinational", "combinatorial", "synthesizable", "synthesizes",
        "vivado", "veryl", "amaranth", "scala", "sbt", "verilator", "iverilog", "yosys", "nextpnr", "xdc", "pll", "plls", "mmcm", "ila", "jtag", "swd", "dfu", "stm", "esp", "idf", "freertos",
        "firmware", "bootloader", "bootloaders", "flashed", "flashing", "periph", "peripherals", "systick", "hal", "cmsis", "eeprom", "ecc", "crc", "crcs",
        // GPUs
        "gpu", "gpus", "cpu", "cpus", "hip", "rocm", "cuda", "opencl", "vulkan", "metal", "wavefront", "wavefronts", "warp", "warps", "vgpr", "vgprs", "sgpr",
        "sgprs", "lds", "hbm", "vram", "kernels", "threadblock", "threadblocks", "occupancy", "hipify", "rocprof", "rocgdb", "shader", "shaders", "texel",
        "texels", "rasterize", "rasterizer", "framebuffer", "framebuffers", "swapchain", "dispatch", "dispatches", "dispatched", "subgroup", "subgroups",
        "coalesced", "uncoalesced", "coalescing", "workgroup", "workgroups", "covergroup", "covergroups", "coverpoint", "coverpoints", "loopback", "loopbacks",
    };
    std::string low = straight(word);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (kWords.contains(low)) return true;
    if (low.size() > 3 && low.back() == 's' && kWords.contains(std::string_view(low).substr(0, low.size() - 1))) return true;  // (a plural)
    return false;
}

bool spell_british(std::string_view word) {
    // (Each British ending, and the American one the dictionary has.)
    static constexpr std::pair<std::string_view, std::string_view> kEnds[] = {
        {"isation", "ization"}, {"isations", "izations"}, {"ising", "izing"}, {"ised", "ized"}, {"ise", "ize"}, {"ises", "izes"}, {"yse", "yze"},
        {"ysed", "yzed"}, {"ysing", "yzing"}, {"our", "or"}, {"ours", "ors"}, {"oured", "ored"}, {"ouring", "oring"}, {"ourite", "orite"}, {"tre", "ter"},
        {"tres", "ters"}, {"ogue", "og"}, {"ogues", "ogs"}, {"lled", "led"}, {"lling", "ling"}, {"ence", "ense"}, {"ae", "e"}};
    const std::string w = straight(word);
    for (const auto& [gb, us] : kEnds) {
        if (w.size() <= gb.size() + 1 || !w.ends_with(gb)) continue;
        if (spell_ok(w.substr(0, w.size() - gb.size()) + std::string(us))) return true;
    }
    // ("behaviour" in the middle: "behaviours", "colourful", "favourite".)
    if (const size_t our = w.find("our"); our != std::string::npos && our > 2 && our + 3 < w.size())
        if (spell_ok(w.substr(0, our) + "or" + w.substr(our + 3))) return true;
    return false;
}

}  // namespace blit
