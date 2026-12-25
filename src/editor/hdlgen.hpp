#pragma once
// Languages that write Verilog: Veryl, Amaranth and SpinalHDL. The one
// adapter between a design's generated Verilog, which its index, its waves,
// yosys and the simulators read, and the sources it was made from, which
// are what a person reads and edits.
//
// A language is a row of hdl_frontends(): how its sources and the Verilog
// it writes are known, what that Verilog says of where each part came from
// (Veryl's source map, Amaranth's `src` attributes, SpinalHDL's `// @
// Counter.scala l14`), and a reader of what its sources declare, for the
// parts nothing is said of. HdlOrigins puts the two together, both ways:
// from a place in the generated Verilog to the original, and from a line of
// the original to the modules and the signals made from it.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "hdlindex.hpp"

namespace blit {

// Where a part of a generated source came from, as the text (or the map
// beside it) says.
struct HdlMark {
    u32 line = 0, col = 0;  // in the generated text, from 1 (col 0: its whole line)
    u32 last = 0;           // the last line it covers
    HdlPlace from;          // its file as written there; col 0 where only the line is said
    bool copied = false;    // its lines copied one for one: the nth is the original's nth
};

// What an original source declares: a module (a class, for the languages
// inside another one), its lines, and the names in it.
struct HdlOriginal {
    struct Name {
        std::string made;     // as the generated Verilog names it: io_en
        std::string written;  // as its source does, whole: io.en
        HdlPlace at;
        u32 from = 0, to = 0;  // the lines of the scope it is declared in, where its last word alone names it
        std::string of;        // the module (or class) it is an instance of, "" unknown
    };
    std::string name;
    HdlPlace at;
    u32 last = 0;                    // its last line
    bool hardware = false;           // a module of its own (not a plain class)
    std::vector<std::string> bases;  // the classes and traits it extends
    std::vector<Name> names;
};

// A source's text, by its path.
using HdlTexts = std::map<std::string, std::string>;

struct HdlFrontend {
    const char* name;                          // Veryl
    std::vector<std::string_view> endings;     // its sources' (".veryl")
    // Whether a source with that ending is its own, not another program of
    // the language it is written in (null: always).
    bool (*own)(std::string_view text);
    // Whether a folder is a project of it: the names in it, and a file's text.
    bool (*project)(const std::vector<std::string>& names, const std::function<std::string(const std::string&)>& read);
    bool (*wrote)(std::string_view verilog);   // whether it wrote this Verilog (or VHDL)
    std::vector<HdlMark> (*marks)(std::string_view verilog, std::string_view map);
    std::vector<HdlOriginal> (*read)(const std::string& path, std::string_view text);
    bool exact;       // its marks say where each name is declared (else the name, looked up in the source, goes before them)
    bool attributes;  // its Verilog says so in (* src = "FILE:LINE" *), which yosys keeps
    const char* comment;  // what its sources' comments start with
    const char* top;  // what its simulator and its Verilog call a design's top, whatever its name ("": its own)
    const char* join;  // what the parts of a name are put together with (io.en: io_en)
    const char* assign;  // its assignment, where the marks may be left out ("" none)
    const char* make;  // how its Verilog is made, for a person who has none yet
    // Where a test of its own, which its tool names but gives no line of,
    // says a message: the line with it, else the test's own (null: its tool says).
    bool (*test_at)(std::string_view text, std::string_view test, std::string_view message, HdlPlace* at);
};
const std::vector<HdlFrontend>& hdl_frontends();

// The language a source is written in, by its name (and its text, where
// given); null if it is not one of them.
const HdlFrontend* hdl_frontend_of(std::string_view path, const std::string* text = nullptr);
// The one that wrote a Verilog source; null if none did (it was written by hand).
const HdlFrontend* hdl_frontend_wrote(std::string_view verilog);
// The languages a folder is a project of.
std::vector<const HdlFrontend*> hdl_frontends_in(const std::vector<std::string>& names, const std::function<std::string(const std::string&)>& read);

// A generated source: its text, and that of the map it names, if it does.
struct HdlMadeFile {
    std::string path, text, map_path, map;
};
// The map a generated source names in its last line (//# sourceMappingURL=),
// as a path; "" for none.
std::string hdl_map_path(const std::string& path, std::string_view text);

// The files under a folder that matter to these languages: their sources,
// and the Verilog and VHDL that one of them may have written (not looked
// into here). `list` gives a folder's names, each with whether it is one
// itself. Hidden folders and those of installed packages are left out.
struct HdlGenFiles {
    std::vector<std::string> originals, verilog;
};
using HdlLister = std::function<std::vector<std::pair<std::string, bool>>(const std::string& dir)>;
HdlGenFiles hdl_gen_files(const std::string& root, const std::vector<const HdlFrontend*>& langs, const HdlLister& list);

// Which original each part of a design came from.
class HdlOrigins {
public:
    // `ix`: the generated Verilog's index (null: none has been made yet).
    HdlOrigins(std::shared_ptr<const HdlIndex> ix, const std::vector<HdlMadeFile>& made, std::shared_ptr<const HdlTexts> originals);

    // The design's index with the originals no Verilog was made from added,
    // as their own text declares them (a testbench Veryl runs itself, a
    // design not built yet), their places in the originals. Every module
    // below is one of its.
    const std::shared_ptr<const HdlIndex>& index() const { return ix_; }

    bool any() const { return !of_.empty() || !files_.empty(); }
    // The language that wrote a source of the design (null: it was written by hand).
    const HdlFrontend* wrote(const std::string& file) const {
        const auto f = files_.find(file);
        return f == files_.end() ? nullptr : f->second.lang;
    }
    // The original of a place in a generated source; false (and *from the
    // place itself) if it is not one or its original is not known.
    bool place(const HdlPlace& made, HdlPlace* from) const;
    // Where a name of a module is declared in its original (the module itself: name ""), and
    // where the generated text says a declaration is from, as written there ("" none).
    bool name_place(const std::string& module, const std::string& name, HdlPlace* from) const;
    HdlPlace said(const HdlPlace& made) const;
    bool known(const std::string& file) const { return lines_.contains(file); }  // (one of the originals)
    std::string line_text(const HdlPlace& from) const;  // the original's line, its lead off ("" if it is not one of the originals)

    // The modules made from the one that a line of an original is in, and what
    // the line names of one of them: each name's columns (from 0) and the
    // generated name.
    std::vector<const HdlModule*> made_here(const std::string& file, u32 line) const;
    struct Named {
        size_t col = 0, end = 0;
        std::string written, made;
        bool instance = false;
    };
    std::vector<Named> names(const HdlModule& m, const std::string& file, u32 line, std::string_view text) const;
    // The one at a column (from 0): the name up to the part the cursor is on, else all of it.
    bool name_at(const HdlModule& m, const std::string& file, u32 line, std::string_view text, size_t col, Named* out) const;
    // What an original's module is called there, "" if the line is in none.
    std::string original_here(const std::string& file, u32 line) const;
    // The places in the generated sources made from a line of an original, a line of each once.
    std::vector<HdlPlace> made_places(const std::string& file, u32 line) const;

private:
    struct File {
        const HdlFrontend* lang = nullptr;
        std::vector<std::string> lines;
        std::vector<HdlMark> marks;                 // by line and column
        std::vector<const HdlModule*> modules;      // by line
        std::shared_ptr<const HdlIndex> own;        // its own, where the design's index has its modules from another file (a simulator's copy)
        std::map<std::string, std::string> source;  // each file its marks name: the original's path
    };
    struct Original {
        const HdlFrontend* lang = nullptr;
        HdlOriginal o;
    };
    struct Part {  // a word of a line's dotted name
        std::string text;
        size_t col = 0;
    };
    std::string resolved(const std::string& written, const std::string& base) const;
    const HdlMark* mark_at(const File& f, u32 line, u32 col) const;
    bool marked(const File& f, const HdlMark& k, u32 line, bool project, HdlPlace* out) const;
    const HdlOriginal::Name* named(const Original& o, std::string_view made, bool whole, int deep = 0) const;
    const HdlOriginal::Name* written(const Original& o, std::string_view chain, u32 line, int deep = 0) const;
    const Original* original_at(const std::string& file, u32 line) const;
    const Original* original_of(const HdlModule& m) const;
    const Original* by_name(const HdlModule& m, std::string_view name) const;
    const std::string* line_of(const std::string& file, u32 line) const;
    bool derived(const Original& o, const Original& base, int deep = 0) const;
    bool chain_name(const HdlModule& m, const Original& o, const std::vector<Part>& parts, size_t upto, u32 line, Named* out) const;
    void link_all();
    void link(const File& f, const HdlModule& m);
    void add_originals();
    bool assigned(const Original& o, std::string_view written, HdlPlace* at) const;

    std::shared_ptr<const HdlIndex> ix_;
    std::map<std::string, File> files_;
    std::map<std::string, std::vector<std::string>> lines_;         // the originals' lines
    std::vector<Original> all_;
    std::map<std::string, std::vector<size_t>> by_name_, by_file_;  // (into all_)
    std::map<const HdlModule*, size_t> of_;                         // each module's original
};

// A module of an index by its name, also where it is written without the
// backslash of an escaped one (yosys's names, a dump's); null if there is none.
const HdlModule* hdl_module_named(const HdlIndex& ix, const std::string& name);

// Their parts (hdlgenveryl.cpp, hdlgenamaranth.cpp, hdlgenspinal.cpp).
HdlFrontend hdl_veryl();
HdlFrontend hdl_amaranth();
HdlFrontend hdl_spinal();

// The words and marks of such a source, for their readers.
struct GenTok {
    enum Kind : u8 { kIdent, kString, kNumber, kMark, kEnd };
    Kind kind = kMark;
    std::string text;       // a string's: what is between its quotes
    u32 line = 0, col = 0;  // from 1
    u32 indent = 0;         // the columns before its line's first word
    bool first = false;     // its line's first
};
struct GenStyle {
    std::string_view comment;    // to the line's end
    bool blocks = false;         // /* ... */, one inside another
    bool triple = false;         // """..."""
    bool single = false;         // 'a string' (else a mark of its own)
    bool embedded = false;       // {{{ ... }}}, another language's text: left out
};
std::vector<GenTok> gen_tokens(std::string_view s, const GenStyle& style);  // (one kEnd after the last)

}  // namespace blit
