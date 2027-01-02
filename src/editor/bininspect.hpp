#pragma once
// The binary inspector: one tab of the window for a program, library,
// object file, archive, firmware image or linker map (binfile.hpp reads
// it), with tabs of its own: Overview, Sections, Hex, Symbols, Size,
// Instructions, Compare, ABI, Debug info, Contents, Checksums, Parts. This
// is what each shows and does with a key, as text and what is painted over
// it; appbinary.cpp puts it in the window.
//
// To add a tab: a class of BinTab in a file of its own, and a row in
// bin_tabs() (bininspect.cpp). It is given its BinView (the file, the other
// tabs, the host) and keeps its own state; it knows no format, only
// BinFile. Nothing else has a list of them: the strip of tabs, the keys and
// "Inspect a binary…" are made from the table.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "askanswer.hpp"
#include "binfile.hpp"
#include "common.hpp"
#include "sizemap.hpp"

namespace blit {

class AddrSource;
struct Archive;
struct BytesHere;  // (bytevalues.hpp)
struct BuildProblem;
class DebugInfo;
struct StructLayout;

// The runs a page's text is coloured in (appbinary.cpp gives each its ink).
enum BinStyle : u8 { kBinPlain, kBinAdded, kBinBad, kBinAccent, kBinMuted, kBinFieldA, kBinFieldB, kBinName };

// A page: its text, what each line of it stands for, and what is painted.
struct BinPage {
    static constexpr u32 kNoRef = ~0u;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<u32> refs;  // each line's number to its tab (kNoRef: none)
    i64 line = -1;          // the cursor goes to this line (-1: where it is)
    u32 col = 0;

    // A strip of blocks across the page, over `rows` lines left empty from
    // `at`: each as wide as its size, coloured by its heat (BinSection's).
    struct Block {
        std::string label;
        u64 size = 0;
        const std::vector<u8>* heat = nullptr;  // (null: nothing of it is in the file)
        u32 ref = 0;                            // what its tab is told when it is clicked
        std::string what;                       // said of it under the mouse: its name, where it is, its size
    };
    struct Strip {
        u32 at = 0, rows = 0;
        std::vector<Block> blocks;
        u32 chosen = kNoRef;
    } strip;
    // A treemap beside the text: a node's children (null: none).
    std::shared_ptr<const SizeTree> tree;
    u32 node = 0;
    bool tree_whole = false;  // over all of it, not beside
    u32 tree_from = 0;        // (beside: only where so many columns are left of it)

    void add(std::string_view s, u8 st = kBinPlain);
    void end(u32 ref = kNoRef);  // the line ended
    void line_of(std::string_view s, u8 st = kBinPlain, u32 ref = kNoRef) { add(s, st), end(ref); }
    u32 lines() const { return static_cast<u32>(refs.size()); }
    i64 of_ref(u32 ref) const;  // the first line that stands for it (-1: none)
};

// A key as a tab is told it: a letter or sign, or one of these.
struct BinKey {
    static constexpr int kEnter = 13, kBack = 8, kTab = 9;
    int key = 0;
    bool shift = false;
    u32 line = 0, col = 0;     // where the cursor is
    u32 ref = BinPage::kNoRef;  // that line's
};

// An earlier build to compare a file with: one kept as it was made, what a
// commit builds, or any file.
struct EarlierBuild {
    std::string path = {};  // the program ("": its linker's map alone was kept)
    std::string map = {};  // that map (the one beside a program is found there)
    std::string name = {};  // what it is called: "fw.elf at a1b2c3d"
    std::string sources = {};  // the folder its sources are in, or a commit's tree (git_address; "": the project's)
    std::vector<std::string> built_in = {};  // the folders it may have been built in, which `sources` is as it was
};

// What the inspector asks of the window it is in. (A test's own does it without one.)
class BinHost {
public:
    virtual ~BinHost() = default;
    virtual void filled() = 0;  // the page was made again
    virtual void say(const std::string& text, int level = 0) = 0;
    virtual void ask(const std::string& prompt, const std::string& typed, AskTake answer) = 0;
    virtual void ask_file(const std::string& prompt, AskTake picked) = 0;
    virtual AskRefuse ask_again() = 0;  // (Status::ask_again: why the answer being given will not do)
    virtual void choose(const std::string& prompt, std::vector<std::string> rows, std::function<void(int)> chosen) = 0;
    // Work done off the main thread, then what it gives back done on it (if
    // the inspector is still open).
    virtual void work(std::function<std::function<void()>(std::stop_token)> job) = 0;
    // A source file gone to, at a line (0: where `name` is written); false:
    // it is not here.
    virtual bool source(const std::string& path, u32 line, const std::string& name) = 0;
    virtual void open(const std::string& path) = 0;  // another file, in an inspector of its own
    virtual void open_part(size_t part) = 0;         // a part of this one
    virtual void edit_bytes(u64 offset) = 0;         // this file in the hex editor, at a byte
    virtual void layout(const std::string& spec, std::function<void(const StructLayout* s, const std::string& why)> then) = 0;  // a C struct by its name, or as typed (null: why not), at once or later
    virtual void table(const std::string& title, std::string tsv) = 0;                      // rows as a table tab
    virtual std::string scratch() = 0;                                                     // a folder to write in
    virtual std::string root() = 0;                                                        // the project's folder ("": none)
    // An earlier build of this file chosen, the one way every tab that
    // compares two builds asks for one (appbinearlier.cpp): of those kept, a
    // commit to build, or any file. It is given to the tab named (BinTab::against),
    // at once or once it is built.
    virtual void earlier(const std::string& tab, const std::string& prompt) = 0;
    virtual void problems(const std::string& title, std::vector<BuildProblem> found) = 0;  // in the Problems list, in place of its last
    // Bytes that are no file here: in an inspector of their own, on the tab
    // named; with none named, what blit does not inspect is opened as a file, read only.
    virtual void open_bytes(const std::string& name, std::shared_ptr<const std::string> bytes, const std::string& tab) = 0;
    virtual void extract(const std::string& name, std::shared_ptr<const Archive> files, const std::string& under) = 0;  // files taken out to a folder that is asked for
    virtual void save(const std::string& prompt, const std::string& name, std::string contents) = 0;                    // written to a file that is asked for
    virtual std::string version() = 0;                                                                                  // blit's own
};

// What one tab asks another to show.
struct BinGoal {
    enum What : u8 { kNothing, kWhole, kSection, kSymbol, kRange, kPiece } what = kNothing;
    u32 index = 0;          // of the section or the symbol; kPiece: of bin_pieces()
    u64 addr = 0, len = 0;  // the range (kPiece: from the piece's start)
};

class BinView;

class BinTab {
public:
    explicit BinTab(BinView& v) : v_(v) {}
    virtual ~BinTab() = default;
    virtual void fill(BinPage& p) = 0;
    virtual std::string keys() const = 0;               // its keys in words, under the strip of tabs
    virtual bool key(const BinKey& k) { return (void)k, false; }
    virtual void block(u32 ref) { (void)ref; }          // a block of its strip clicked
    virtual void node(u32 n) { (void)n; }               // a box of its treemap clicked
    virtual void show(const BinGoal& g) { (void)g; }    // what to show, before it is
    // The bytes at a place on its page, where it shows bytes (false: none
    // there); `on`: the place is one of the byte's own columns, not beside them.
    virtual bool bytes_at(u32 line, u32 col, BytesHere* out, bool* on) const { return (void)line, (void)col, (void)out, (void)on, false; }
    // The file read again: what this one was asked to show, its filter and
    // order, by names and addresses (`was` is of the same kind).
    virtual void carry(const BinTab& was) { (void)was; }
    // Compared with another build of the file (BinHost::earlier's answer).
    virtual void against(const EarlierBuild& b) { (void)b; }

protected:
    void again();  // its page made again, if it is the one shown (work it asked for is done)
    BinView& v_;
};

struct BinTabKind {
    const char* name;
    bool (*fits)(const BinView& v);  // whether it has anything to say of this file
    std::unique_ptr<BinTab> (*make)(BinView& v);
};
const std::vector<BinTabKind>& bin_tabs();

class BinView {
public:
    static constexpr u32 kHead = 3;  // the page's lines before the tab's own: the tabs, the keys, a blank one

    BinView(BinHost& host, std::string path, std::string name, std::shared_ptr<const BinFile> file);
    ~BinView();
    BinView(const BinView&) = delete;
    BinView& operator=(const BinView&) = delete;

    BinHost& host;
    const std::string path, name;  // (path: "" for a file that is none, a flash read back)
    const std::shared_ptr<const BinFile> file;

    const std::vector<size_t>& tabs() const { return tabs_; }  // those with something to say (bin_tabs()'s numbers)
    std::string_view front() const { return bin_tabs()[at_].name; }
    // A tab by its name, made if it is not yet (null: there is none that fits).
    BinTab* tab(std::string_view name);
    void show(std::string_view name, const BinGoal& goal = {});
    void choose_tab();  // one of them picked from a list
    // As another view of the same file, read before: its tabs, where they were.
    void carry(const BinView& was);
    // The page made again, the cursor where it was, or on `line`.
    void refresh(i64 line = -1);
    const BinPage& page() const { return page_; }

    bool key(BinKey k);
    bool click(u32 line, u32 col, int clicks);  // (true: it was on something of the page's)
    void block(u32 ref) { front_tab().block(ref); }
    void node(u32 n) { front_tab().node(n); }
    BinTab& front_tab();

    // For the tabs: its debug information (null: none to read), a symbol's
    // source gone to, a symbol's object as the debug information says it.
    std::shared_ptr<AddrSource> debug();
    void to_source(u32 symbol);
    // All that information holds (debuginfo.hpp), from the file or from the
    // one that has it apart (a .dSYM, a .debug file): read once, off the main
    // thread, `then` called when it is, or at once. info() is null, and
    // info_why() says why, when there is none.
    void with_info(std::function<void()> then);
    const std::shared_ptr<const DebugInfo>& info() const { return info_; }
    const std::string& info_why() const { return info_why_; }
    const std::string& info_from() const { return info_from_; }  // the file apart ("": this one)
    // The bytes a symbol or a section is of (empty: none in the file).
    std::string_view bytes_of(const BinSymbol& s) const;

private:
    std::vector<size_t> tabs_;
    std::vector<std::unique_ptr<BinTab>> made_;  // (by bin_tabs()'s number)
    std::vector<i64> lines_;                     // where the cursor was in each
    size_t at_ = 0;
    bool filling_ = false, again_ = false;
    BinPage page_;
    std::shared_ptr<AddrSource> debug_;
    bool debug_asked_ = false;
    std::shared_ptr<const DebugInfo> info_;
    std::string info_why_, info_from_;
    enum : u8 { kNotAsked, kReading, kRead } info_state_ = kNotAsked;
    std::vector<std::function<void()>> info_waits_;
    std::vector<std::pair<u32, u32>> words_;  // the strip of tabs: each one's columns
};

// ---- What the tabs share (bininspect.cpp).

std::string bin_hex(u64 v);                          // "0x08000000"
size_t bin_address_width(const BinFile& f);          // a column of its addresses, and a gap
std::string bin_span(u64 at, u64 len);               // "0x08000000–0x0800001f"
std::string bin_change(i64 by);                      // "+1.2 KB", "−80 B", "±0"
std::string bin_pad(std::string s, size_t width);    // to a width in columns, cut with an ellipsis and a space past it
std::string bin_right(std::string s, size_t width);  // the same, at its right
std::string bin_cell(std::string s);                 // a table's cell: no tabs or line ends
bool bin_has(std::string_view name, std::string_view typed);  // a filter's answer, letter case aside ("": all)
const char* bin_use(BinSection::Use u);              // "code", "zeroed"
const char* bin_kind(BinSymbol::Kind k);
const char* bin_bind(const BinSymbol& s);
std::string bin_spark(const std::vector<u8>& heat, size_t cells);  // the heat as a row of block characters
// Its sections with bytes or room as the page's strip, over three lines.
void bin_strip(const BinFile& f, BinPage* p, u32 chosen);
// What a strip says with the mouse on a block, `along` it (0 to 1): what it
// is, and how random the bytes there are.
std::string bin_block_says(const BinPage::Block& b, double along);
// Where a strip's blocks are across `width` pixels: each by its size, none
// narrower than `least` while there is room; blocks.size() + 1 edges.
std::vector<int> bin_edges(const std::vector<BinPage::Block>& blocks, int width, int least);

// What an address is in, to show its bytes: a section (~0u: none). Of two
// that have it, the one of `prefer` or the first with bytes.
u32 bin_section_at(const BinFile& f, u64 addr, u32 prefer = ~0u);
// The section of another file that has one's name (~0u: none has).
u32 bin_same_section(const BinFile& f, u32 section, const BinFile& other);
// Where a section's byte is in the file (~0: it is not there as it is: the
// section is packed, or none of the file's).
u64 bin_file_offset(const BinFile& f, const BinSection& s, u64 byte);

// A program's debug information wherever it is: the file's own, else that of
// the file beside it that has it apart, whose path is then `from`. Null, and
// why, when there is none. On a worker.
std::shared_ptr<const DebugInfo> bin_debug_info(const std::string& path, std::shared_ptr<const BinFile> f, std::string* from, std::string* why, std::stop_token stop);

// The size tree of any file: its sections and symbols, by the object each
// is from where that is known (an ELF's as size_from_elf has it).
bool bin_sizes(const BinFile& f, SizeTree* out, std::string* why);
// The linker map beside a program: PROGRAM.map, or its name's, else the
// newest .map in its folder ("": none).
std::string bin_map_beside(const std::string& program);
// The same, if it is this program's: named after it, or saying that it is
// the map of it (size_map_program); its text read, where that is asked for.
// On a worker.
std::string bin_own_map(const std::string& program, std::string* text, std::stop_token stop);
// That map read, with its name.
bool bin_map_of(const std::string& program, const BinFile& f, SizeTree* out, std::string* name, std::stop_token stop);

// The tabs whose state others set: the Size tab's tree (appbinsize.cpp
// reads a board's, with its map, or against an earlier build's), the
// Compare tab's other file.
struct BinSizes {
    std::shared_ptr<SizeTree> tree;
    std::string from;      // what it was read from ("fw.map")
    std::string compared;  // the build it is set against ("": none)
};
class BinSizeTab : public BinTab {
public:
    using BinTab::BinTab;
    virtual void expect() = 0;                         // sizes are being read for it: it reads none itself
    virtual void put(BinSizes s) = 0;
    virtual void failed(const std::string& why) = 0;  // they could not be
    virtual const BinSizes* sizes() const = 0;  // (null: not read yet)
};
class BinCompareTab : public BinTab {
public:
    using BinTab::BinTab;
    virtual void put(std::string name, std::shared_ptr<const BinFile> other) = 0;
};

std::unique_ptr<BinTab> bin_tab_overview(BinView& v);
std::unique_ptr<BinTab> bin_tab_sections(BinView& v);
std::unique_ptr<BinTab> bin_tab_hex(BinView& v);
std::unique_ptr<BinTab> bin_tab_symbols(BinView& v);
std::unique_ptr<BinTab> bin_tab_size(BinView& v);
std::unique_ptr<BinTab> bin_tab_code(BinView& v);
std::unique_ptr<BinTab> bin_tab_compare(BinView& v);
std::unique_ptr<BinTab> bin_tab_abi(BinView& v);
std::unique_ptr<BinTab> bin_tab_debug(BinView& v);
std::unique_ptr<BinTab> bin_tab_contents(BinView& v);
std::unique_ptr<BinTab> bin_tab_checksums(BinView& v);
std::unique_ptr<BinTab> bin_tab_parts(BinView& v);

}  // namespace blit
