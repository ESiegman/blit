// The binary inspector's tabs (src/editor/bininspect.hpp) with a window
// that is none: each page's text, its keys, what they ask for and where
// they lead, on the files of tests/binaries.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "archive.hpp"
#include "binfile.hpp"
#include "buildscan.hpp"
#include "bininspect.hpp"
#include "bytevalues.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "hexrows.hpp"

using namespace blit;

namespace {

int failed = 0;
std::string dir;

void check(const char* what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n%s\n", what, got.c_str());
    ++failed;
}

std::shared_ptr<const BinFile> file(const std::string& name) {
    std::string b, why;
    check(("read " + name).c_str(), fs_read_whole(dir + "/" + name, &b, &why, u64{64} << 20, {}), why);
    BinInput in;
    in.path = dir + "/" + name;
    in.bytes = std::make_shared<const std::string>(std::move(b));
    in.any = true;
    auto f = bin_read(std::move(in), &why);
    check(("open " + name).c_str(), f != nullptr, why);
    return f ? f : std::make_shared<const BinFile>();
}

// What it is asked is kept; what is typed is given at once; work is done there and then.
struct Window : BinHost {
    std::string asked_for, said, refused, typed, picked, opened, gone, tabled, offered;
    int choice = -1;
    u64 edited = ~0ull;
    size_t part = ~size_t{0};
    int fills = 0;
    std::string listed;
    void filled() override { ++fills; }
    void say(const std::string& text, int) override { said = text; }
    void ask(const std::string&, const std::string&, AskTake answer) override { given(answer(typed)); }
    AskRefuse ask_again() override {
        return [this](const std::string& why) { given(why); };
    }
    void given(const std::string& why) {
        if (!why.empty()) refused = why;
    }
    void ask_file(const std::string&, AskTake to) override { given(to(picked)); }
    void choose(const std::string&, std::vector<std::string> rows, std::function<void(int)> chosen) override {
        offered.clear();
        for (const std::string& r : rows) offered += (offered.empty() ? "" : "|") + r;
        chosen(choice);
    }
    void work(std::function<std::function<void()>(std::stop_token)> job) override {
        if (const std::function<void()> back = job({})) back();
    }
    bool source(const std::string& path, u32 line, const std::string& name) override { return gone = path + ":" + std::to_string(line) + " " + name, true; }
    void open(const std::string& path) override { opened = path; }
    void open_part(size_t p) override { part = p; }
    void edit_bytes(u64 offset) override { edited = offset; }
    void layout(const std::string& spec, std::function<void(const StructLayout* s, const std::string& why)> then) override {
        StructLayout s;
        std::string why;
        const bool ok = struct_parse(spec, &s, &why);
        then(ok ? &s : nullptr, why);
    }
    void table(const std::string& title, std::string tsv) override { tabled = title + "\n" + tsv; }
    std::string scratch() override {
        const char* tmp = std::getenv("TMPDIR");  // (the test's own: /tmp is every test's)
        return tmp ? tmp : "/tmp";
    }
    std::string root() override { return dir; }
    // (Chosen at once: `picked`, or a map alone.)
    BinView* view = nullptr;
    std::string map;
    void earlier(const std::string& tab, const std::string&) override {
        asked_for = tab;
        if (!picked.empty() || !map.empty()) view->tab(tab)->against({.path = picked, .map = map, .name = picked.empty() ? "its map" : picked.substr(picked.rfind('/') + 1)});
    }
    void problems(const std::string& title, std::vector<BuildProblem> found) override { listed = title + " " + std::to_string(found.size()); }
    std::string part_name, part_tab, taken, saved_as, saved;
    std::shared_ptr<const std::string> part_bytes;
    void open_bytes(const std::string& name, std::shared_ptr<const std::string> bytes, const std::string& tab) override { part_name = name, part_bytes = std::move(bytes), part_tab = tab; }
    void extract(const std::string& name, std::shared_ptr<const Archive> files, const std::string& under) override { taken = name + ": " + under + " of " + std::to_string(files->entries.size()); }
    void save(const std::string&, const std::string& name, std::string contents) override { saved_as = name, saved = std::move(contents); }
    std::string version() override { return "9.8.7"; }
};

struct Seen {
    Window w;
    BinView v;
    explicit Seen(const std::string& name) : v(w, dir + "/" + name, name, file(name)) { w.view = &v, v.show("Overview"); }
    Seen(const std::string& name, std::shared_ptr<const BinFile> f) : v(w, {}, name, std::move(f)) { w.view = &v, v.show("Overview"); }
    const std::string& text() const { return v.page().text; }
    u32 line_of(const std::string& has) const {
        const size_t at = text().find(has);
        return at == std::string::npos ? 0 : static_cast<u32>(std::count(text().begin(), text().begin() + static_cast<std::ptrdiff_t>(at), '\n'));
    }
    void press(int key, const std::string& on = {}, bool shift = false, u32 col = 0) { v.key({key, shift, on.empty() ? BinView::kHead : line_of(on), col}); }
    void want(const char* what, std::initializer_list<const char*> parts) {
        for (const char* p : parts) check((std::string(what) + ": " + p).c_str(), text().find(p) != std::string::npos, text());
    }
};

constexpr int kEnter = BinKey::kEnter, kBack = BinKey::kBack, kTab = BinKey::kTab;

void overview() {
    Seen s("prog-x64.elf");
    s.want("overview", {" 1 Overview ", " 7 Compare ", " 8 ABI ", " 9 Debug info ", " 0 Contents ", " Checksums ", " Parts ", "prog-x64.elf \xC2\xB7 ELF \xC2\xB7 executable", "x86-64", "Libraries it needs  2", "libhelp.so", "not found here", "Ranges", "Segments", "LOAD"});
    check("a strip of its sections", s.v.page().strip.blocks.size() > 10 && s.v.page().refs[s.v.page().strip.at] == BinPage::kNoRef);
    check("a page's lines and refs go together", s.v.page().refs.size() == static_cast<size_t>(std::count(s.text().begin(), s.text().end(), '\n')));
    s.press(kEnter, "libhelp.so");
    check("a library not found is said", s.w.said.find("not found") != std::string::npos, s.w.said);
    s.press('t', {}, true);
    check("everything as a table", s.w.tabled.find("section\t.text\t0x15f0\t117\tPROGBITS\tRX") != std::string::npos && s.w.tabled.find("needs\tlibc.so.6") != std::string::npos && s.w.tabled.find("symbol\tkTable\t0x390\t600\tobject\tglobal") != std::string::npos, s.w.tabled);
    s.press(kEnter, "0x000015f0  file");
    check("a segment's bytes", s.v.front() == "Hex", std::string(s.v.front()));
    s.want("all of it", {"LOAD", "0x000015f0", "add_up", "start"});
    s.press('1');
    s.press(kEnter, "0x00000000  file");
    s.want("a range of several sections, and the headers", {"00000000  7f 45 4c 46", "kTable"});
    s.press('e', "00000010");
    check("edited in the file", s.w.edited == 0x10);
    s.press('1');
    check("by its number", s.v.front() == "Overview");
    s.press(kTab);
    check("the next tab", s.v.front() == "Sections");
    s.press(kTab, {}, true);
    s.press(kTab, {}, true);
    check("and round to the last", s.v.front() == "Parts");
    s.press('0');
    check("the tenth by 0", s.v.front() == "Contents");
    check("a click on a tab's word", s.v.click(0, 14, 1) && s.v.front() == "Sections");
    Seen a("libprog.a");
    a.want("an archive", {"Files in it  2", "prog.o", "x86-64 object"});
    a.press(kEnter, "help.o  ");
    check("a member opened", a.w.part == 1);
    Seen m("prog-rv32.map");
    check("a map has no sections to show", !m.v.tab("Sections") && m.v.tab("Size"));
}

void sections() {
    Seen s("prog-x64.elf");
    s.v.show("Sections");
    s.want("sections", {"29 sections, as in the file", ".rodata", "read-only", "zeroed", "Bits a byte"});
    s.press('s', ".text ");
    s.want("sorted", {"biggest first"});
    check("the biggest first", s.line_of(".bss") < s.line_of(".relro_padding") && s.line_of(".relro_padding") < s.line_of(".text "), s.text());
    check("the cursor stays on its section", s.v.page().line == static_cast<i64>(s.line_of(".text ")));
    s.w.typed = "RODATA";
    s.press('/');
    s.want("filtered", {"1 section,", ".rodata"});
    s.w.typed = "";
    s.press('/');
    s.press(kEnter, ".bss");
    check("zeroed has no bytes", s.v.front() == "Sections" && s.w.said.find("zeroed") != std::string::npos, s.w.said);
    const std::vector<BinPage::Block> blocks = s.v.page().strip.blocks;  // (the page is made again)
    for (const BinPage::Block& b : blocks)
        if (b.label == ".data") s.v.block(b.ref);
    check("a block goes to its line", s.v.page().line == static_cast<i64>(s.line_of(".data ")) && s.v.page().strip.chosen != BinPage::kNoRef);
    // What is said of the block under the mouse.
    for (const BinPage::Block& b : blocks) {
        if (b.label == ".rodata") check("a block under the mouse: its section, and the bytes there", bin_block_says(b, 0.999).starts_with(".rodata  0x") && bin_block_says(b, 0.999).find(" bits a byte, ") != std::string::npos && bin_block_says(b, 0.999).find("at +0x0:") != std::string::npos, bin_block_says(b, 0.999));
        if (b.label == ".bss") check("one that is only room", bin_block_says(b, 0.5).ends_with("only room, zeroed at startup"), bin_block_says(b, 0.5));
    }
    const std::vector<u8> heat{0, 100, 180, 255};
    const BinPage::Block four{"x", 4096, &heat, 0, "x  4.0 KB"};
    check("from its start", bin_block_says(four, -1) == "x  4.0 KB  \xC2\xB7  at +0x0: 0.0 bits a byte, nearly all the same", bin_block_says(four, -1));
    check("tables", bin_block_says(four, 0.25) == "x  4.0 KB  \xC2\xB7  at +0x400: 3.1 bits a byte, as text and tables are", bin_block_says(four, 0.25));
    check("code", bin_block_says(four, 0.6) == "x  4.0 KB  \xC2\xB7  at +0x800: 5.6 bits a byte, as code is", bin_block_says(four, 0.6));
    check("to its end", bin_block_says(four, 1) == "x  4.0 KB  \xC2\xB7  at +0xc00: 8.0 bits a byte, as packed or encrypted bytes are", bin_block_says(four, 1));
    // A tab picked from the list of those there are.
    s.v.choose_tab();
    check("nothing picked: where it was", s.v.front() == "Sections", std::string(s.v.front()));
    check("the tabs listed", s.w.offered == "Overview|Sections|Hex|Symbols|Size|Instructions|Compare|ABI|Debug info|Contents|Checksums|Parts", s.w.offered);
    s.w.choice = 4;
    s.v.choose_tab();
    check("one picked", s.v.front() == "Size", std::string(s.v.front()));
    s.w.choice = -1;
    Seen none("prog-rv32.map");
    none.v.choose_tab();
    check("only those with something to say", none.w.offered.find("Size") != std::string::npos && none.w.offered.find("Symbols") == std::string::npos, none.w.offered);
    s.v.show("Sections");
    s.press('y', ".text ");
    check("its symbols", s.v.front() == "Symbols" && s.text().find("in .text") != std::string::npos && s.text().find("kTable") == std::string::npos, s.text());
}

void hex() {
    Seen s("prog-rv32.elf");
    s.v.show("Sections");
    s.press(kEnter, ".rodata");
    s.want("hex", {".rodata", "0x80001004", "80001004  07 01 02 03", "kTable"});
    check("the row's symbol after it", s.text().find("|  kTable") != std::string::npos, s.text());
    s.w.typed = "struct { uint8_t a; uint8_t b; uint16_t c; } big";
    s.press('o', "80001004  07", false, 13);  // (from the second byte)
    s.want("a struct laid", {"struct at 0x80001005 (4 bytes, big-endian)", "uint8_t", "a=0x01", "c=0x0300"});
    s.press('~', "80001004  07", false, 13);
    s.want("~: the other order, laid where it was", {"struct at 0x80001005 (4 bytes)", "a=0x01", "c=0x0003"});
    s.press('u');
    check("and taken off", s.text().find("a=0x01") == std::string::npos);
    BytesHere here;
    bool on = false;
    const u32 row = s.line_of("80001004  07");
    check("the bytes at a place, in the order last read", s.v.front_tab().bytes_at(row, 13, &here, &on) && on && here.at == 0x80001005 && here.bytes.starts_with("\x01\x02\x03") && !here.big && !here.laid, std::to_string(here.at));
    check("between two of them, and above them all", s.v.front_tab().bytes_at(row, 12, &here, &on) && !on && !s.v.front_tab().bytes_at(1, 0, &here, &on));
    // (A struct with an array, bit-fields and padding: bytevalues_test.cpp has its whole list.)
    s.w.typed = "struct { u8 a; u16 v[2]; u32 m:3; }";
    s.press('o', "80001004  07", false, 10);
    s.want("its bit-field and its padding listed", {"  +0x0001    1 byte  (padding)  01\n", "  +0x0006.0  u32:3   m          ", "  a=0x07  v={0x0302, 0x0000}  m="});
    s.press('u');
    s.w.typed = "counter";
    s.press('a');
    s.want("a symbol gone to", {"80000000  2a 00 00 00"});
    s.w.typed = "0x20000000 + 4";
    s.press('a');
    check("an address", s.v.page().line == static_cast<i64>(s.line_of("20000000  ")) && s.v.page().col == 22, std::to_string(s.v.page().col));
    s.press('e', "20000000  ", false, 22);
    const auto f = file("prog-rv32.elf");
    check("edited where it is in the file", s.w.edited == f->sections[0].offset + 4, std::to_string(s.w.edited));
    s.press('n');
    s.want("the next section", {".data"});
    s.press('w');
    s.want("the whole file", {"The whole file", "00000000  7f 45 4c 46"});
    s.press('e', "00000010  ");
    check("edited there", s.w.edited == 0x10);
    s.w.typed = "0x7fffffff";
    s.press('a');
    check("past its end", s.w.refused.find("bytes") != std::string::npos);
    Seen m("prog-x64.macho");  // (addresses past 32 bits)
    m.v.show("Hex", {BinGoal::kRange, 0, 0x100000622, 1});
    check("a longer address's columns", m.v.page().col == 1 + 10 + 6 && m.text().find("100000620  07 01 02") != std::string::npos, m.text());
}

void symbols() {
    Seen s("prog-rv32.elf");
    s.v.show("Symbols");
    s.want("symbols", {"biggest first", "zeroed", "4 KB", "rv-prog.o", "rv-help.o"});
    s.press(kEnter, "add_up");
    check("its source", s.w.gone == "./prog.c:9 add_up", s.w.gone);
    s.w.typed = "rv-help";
    s.press('/');
    check("filtered by its object", s.text().find("helped") != std::string::npos && s.text().find("add_up") == std::string::npos, s.text());
    s.w.typed = "";
    s.press('/');
    s.press('x', "kTable");
    check("its bytes", s.v.front() == "Hex" && s.text().find("07 01 02 03") != std::string::npos);
    Seen x("prog-x64.elf");
    x.v.show("Symbols");
    x.press('v'), x.press('v'), x.press('v');
    x.want("those needed", {"2 needed", "puts", "help"});
    x.press('d', "puts");
    check("not in this file", x.v.front() == "Symbols" && x.w.said.find("not in this file") != std::string::npos, x.w.said);
    x.press('t', {}, true);
    check("as a table", x.w.tabled.starts_with("prog-x64.elf symbols\nName\tAddress") && x.w.tabled.find("puts\t\t0\tneeded") != std::string::npos, x.w.tabled);
    Seen a("libprog.a");
    a.v.show("Symbols");
    a.press('v'), a.press('v'), a.press('v');
    a.press(kEnter, "help ");
    check("the member that gives it", a.w.part == 1, a.text());
}

void size() {
    Seen s("prog-rv32.elf");
    s.v.show("Size");
    s.want("by the map beside it", {"from prog-rv32.map", ".text", "\xE2\x96\xB8"});
    check("its treemap", s.v.page().tree && s.v.page().node == 0);
    s.w.typed = "add_up";
    s.press('/');
    s.want("filtered", {"add_up", "rv-prog.o"});
    s.press(kEnter, "add_up  ");
    check("a leaf's source", s.w.gone.find("prog.c") != std::string::npos, s.w.gone + s.w.said);
    s.w.typed = "";
    s.press('/');
    for (u32 i = 0; i < s.v.page().tree->nodes.size(); ++i)
        if (s.v.page().tree->nodes[i].name == ".rodata" && s.v.page().node != i) {
            s.v.node(i);
            break;
        }
    check("a box gone into", s.v.page().node != 0 && s.v.page().tree->nodes[s.v.page().node].name == ".rodata");
    s.press(kBack);
    check("and out", s.v.page().node == s.v.page().tree->nodes[s.v.page().node].parent || s.v.page().tree->nodes[s.v.page().node].name != ".rodata");
    s.press('t');
    check("the treemap over it all", s.v.page().tree_whole);
    s.press('t');
    check("and away", !s.v.page().tree);
    Seen m("prog-arm64.macho");
    m.v.show("Size");
    m.w.typed = "add_up";
    m.press('/');
    m.want("a Mach-O's", {"__TEXT", "__text", "arm64-prog.o"});
    Seen mapped("prog-mac.macho");
    mapped.v.show("Size");
    mapped.want("a Mach-O's by its map", {"from prog-mac.map (Mach-O linker map)", "__TEXT", "__unwind_info"});
    mapped.w.typed = "help";
    mapped.press('/');
    mapped.want("its objects", {"libmac.a(mac-help.o)"});
    Seen l("prog-rv32.map");
    l.v.show("Size");
    l.want("a map by itself", {"from prog-rv32.map (LLD map)", ".text"});
}

void compare() {
    Seen s("prog-rv32.elf");
    s.v.show("Compare");
    s.want("nothing yet", {"c chooses what to compare prog-rv32.elf with"});
    s.w.picked = dir + "/prog-rv32.elf";
    s.press('c');
    s.want("the same", {"prog-rv32.elf \xE2\x87\x84 prog-rv32.elf: the same", "Bytes in memory  the same"});
    // A flash read back, with a byte that differs and the end missing.
    FwImage flash = bin_image(*s.v.file);
    flash.format = "read back";
    for (FwRange& r : flash.ranges)
        if (r.addr <= 0x20000006 && 0x20000006 - r.addr < r.bytes.size()) r.bytes[0x20000006 - r.addr] = 'X';
    flash.ranges.pop_back();
    static_cast<BinCompareTab*>(s.v.tab("Compare"))->put("the flash", bin_of_image(std::move(flash)));
    s.want("a flash", {"the flash: read back", "2 differences", "differ  add_up", "only in prog-rv32.elf"});
    check("an image has no sections of its own to miss", s.text().find("gone") == std::string::npos && s.text().find("\nSections  ") == std::string::npos, s.text());
    s.press(kEnter, "0x20000006");
    s.want("both files' bytes there", {"\xE2\x96\xBE " "0x20000006", "      the flash", "20000000"});
    s.press('x', "0x20000006");
    check("its bytes", s.v.front() == "Hex");
    // Against another program.
    Seen t("prog-x64.elf");
    t.v.show("Compare");
    t.v.tab("Compare")->against({.path = dir + "/libhelp.so", .name = "libhelp.so"});
    t.want("another file", {"Sections", ".rodata", "new", "Symbols", "helped", "gone", "Libraries", "needed now"});
    t.press('t', {}, true);
    check("as a table", t.w.tabled.find("Kind\tName\tBefore\tAfter\tChange") != std::string::npos && t.w.tabled.find("symbol\tkTable\t-\t600\t+600") != std::string::npos, t.w.tabled);
    t.press(kEnter, "kTable");
    check("a symbol gone to", t.v.front() == "Symbols" && t.v.page().line == static_cast<i64>(t.line_of("kTable")), std::string(t.v.front()) + std::to_string(t.v.page().line) + t.text());
    // A local symbol, known by its source file too: another file's of the same name is not it.
    std::string text = *file("prog-x64.elf")->bytes, why;
    const std::string entry("\x51\x16\0\0\0\0\0\0\x14\0\0\0\0\0\0\0", 16);  // (hidden's address and size, in .symtab)
    if (const size_t at = text.rfind(entry); at != std::string::npos) text[at + 8] = '\x18';
    const std::string grown = t.w.scratch() + "/grown.elf";
    check("a build of another size", fs_write(grown, text, &why), why);
    t.v.tab("Compare")->against({.path = grown, .name = "grown.elf"});
    t.v.show("Compare");
    t.want("a static function's size", {"hidden (prog.c)"});
    t.press('7');
    t.w.picked = dir + "/prog.c";
    t.press('c');
    t.want("not one of these", {"prog.c: not a program"});
}

// A function edited that kept its size, in a program, an object and a
// Mac's: in the Compare tab and the Size tab, and none that only moved.
void edited() {
    for (const std::string name : {"thumb-%.elf", "x86_64-%.o", "mac-arm64-%.macho", "mac-arm64-%.o"}) {
        const auto build = [&](const char* of) { return "../bindiff/" + std::string(name).replace(name.find('%'), 1, of); };
        Seen s(build("now"));
        s.w.picked = dir + "/" + build("was");
        s.v.show("Compare");
        s.press('c');
        s.want("edited at one size", {"Symbols", "other_number", "other_call", "other bytes", "fresh"});
        check("not one that only moved", s.text().find("moved_") == std::string::npos, s.text());
        const bool object = name.ends_with(".o");
        check("an object's sections of the same size say so", !object || s.text().find(".text ") != std::string::npos || s.text().find("__text ") != std::string::npos, s.text());
        s.press('t', {}, true);
        check("as a table", s.w.tabled.find("symbol\tother_number\t") != std::string::npos && s.w.tabled.find("\t0\tother bytes\n") != std::string::npos && s.w.tabled.find("symbol\tfresh\t-\t") != std::string::npos, s.w.tabled);
        s.press(kEnter, "other_number");
        check("gone to", s.v.front() == "Symbols" && s.v.page().line == static_cast<i64>(s.line_of("other_number")), std::string(s.v.front()) + "\n" + s.text());
        s.v.show("Size");
        for (int i = 0; i < 5 && s.text().find("\nby symbol") == std::string::npos && s.text().find("\n by symbol") == std::string::npos && s.text().find("by symbol, ") == std::string::npos; ++i) s.press('b');
        s.press('c');
        s.want("the Size tab", {"by symbol, compared with ", "other bytes"});
        const std::string& t = s.text();
        const auto row = [&](const char* of) {
            const size_t at = t.find(of);
            return at == std::string::npos ? std::string() : t.substr(t.rfind('\n', at) + 1, t.find('\n', at) - t.rfind('\n', at) - 1);
        };
        check("edited, in the Size tab", row("  other_number").find("other bytes") != std::string::npos, t);
        check("moved, in the Size tab", !row("  moved_call").empty() && row("  moved_call").find("other bytes") == std::string::npos, t);
        check("those edited come first", s.line_of("  other_number") < s.line_of("  moved_call"), t);
    }
}

void code() {
    // (The objdumps a machine has are not the test's: what is asked of them.)
    Seen s("prog-x64.elf");
    s.v.show("Instructions");
    s.want("the entry's section", {".text", "x86-64"});
    s.v.show("Instructions", {BinGoal::kRange, 0, 0x1600, 0});
    s.want("an address's function", {"add_up  0x000015f0"});
    s.w.typed = "nothing_so_named";
    s.press('a');
    check("no such function", s.w.refused.find("No function") != std::string::npos, s.w.refused);
    Seen f("flash", bin_of_image([] {
               FwImage i;
               i.format = "read back", i.ranges.push_back({0x08000000, std::string("\x01\x20\x70\x47", 4), {}});
               return i;
           }()));
    f.v.show("Instructions");
    f.want("no processor known", {"m chooses"});
    f.press('w');
    f.v.show("Hex");
    f.press('e', "08000000");
    check("no file to edit", f.w.edited == ~0ull && f.w.said.find("no file") != std::string::npos, f.w.said);
}

void again() {
    // The file read again (after a build): each tab as it was.
    Seen a("prog-x64.elf"), b("prog-x64.elf");
    a.v.show("Symbols");
    a.press('v'), a.press('v'), a.press('s');
    a.v.show("Compare");
    a.v.tab("Compare")->against({.path = dir + "/libhelp.so", .name = "libhelp.so"});
    a.v.show("Hex", {BinGoal::kSymbol, [&] {
                         u32 i = 0;
                         while (a.v.file->symbols[i].name != "kTable") ++i;
                         return i;
                     }(), 0, 0});
    b.v.carry(a.v);
    check("on the same tab", b.v.front() == "Hex");
    b.v.show("Hex");
    b.want("the same bytes", {".rodata  0x00000390", "|  kTable"});
    b.v.show("Symbols");
    b.want("the same symbols, in the same order", {"exported", "by address"});
    b.v.show("Compare");
    b.want("compared with the same file", {"prog-x64.elf \xE2\x87\x84 libhelp.so"});
}

// A flash image opened down to a file in a filesystem in it, each on the
// way as it says, and what is asked of the window for one.
void contents() {
    Seen s("router.bin", file("../nest/router.bin"));
    s.v.show("Contents");
    s.want("what is found in it", {"found inside", "U-Boot image", "SquashFS", "Name", "What it is"});
    check("a strip of it", s.v.page().strip.blocks.size() > 2 && std::ranges::any_of(s.v.page().strip.blocks, [](const auto& b) { return b.ref == BinPage::kNoRef && b.label.empty(); }));
    s.press(kEnter, "SquashFS");
    s.want("its files in their folders", {"\xE2\x96\xB8 bin", "\xE2\x96\xB8 etc", "\xE2\x96\xB8 a folder"});
    s.press(kEnter, "\xE2\x96\xB8 bin");
    s.want("a folder", {"\xE2\x96\xBE bin", "busybox", "sh ", "\xE2\x86\x92 busybox"});
    s.press(kEnter, "\xE2\x86\x92 busybox");
    check("a link gone to", s.v.page().line == static_cast<i64>(s.line_of("busybox")), s.text());
    s.press(kEnter, "\xE2\x96\xB8 etc");
    s.press(kEnter, "motd");
    check("a file of no format is opened as one", s.w.part_name == "motd" && s.w.part_tab.empty() && *s.w.part_bytes == "hello from the inside\n", s.w.part_name);
    s.press('e', "\xE2\x96\xBE etc");
    check("a folder taken out", s.w.taken.starts_with("etc: etc of "), s.w.taken);
    s.press('e', "SquashFS");
    check("all of it taken out", s.w.taken.find(":  of ") != std::string::npos, s.w.taken);
    s.press('w', "motd");
    check("a file written", s.w.saved_as == "motd" && s.w.saved.size() == 22, s.w.saved_as);
    s.press('w', "SquashFS");
    check("the filesystem written, by its ending", s.w.saved_as.ends_with(".squashfs") && s.w.saved.starts_with("hsqs"), s.w.saved_as);
    s.press('c', "busybox  ");
    check("a file's checksums, in an inspector of its own", s.w.part_name == "busybox" && s.w.part_tab == "Checksums", s.w.part_name);
    s.press('t', {}, true);
    check("as a table", s.w.tabled.find("/bin/busybox\tfile\t") != std::string::npos && s.w.tabled.find("\tSquashFS\t") != std::string::npos, s.w.tabled);
    s.w.typed = "MOTD";
    s.press('/');
    s.want("filtered", {"etc/motd"});
    check("the others left out", s.text().find("os-release") == std::string::npos, s.text());
    s.w.typed = "";
    s.press('/');
    // Read again: what was open is open.
    Seen again("router.bin", file("../nest/router.bin"));
    again.v.carry(s.v);
    again.v.show("Contents");
    again.want("open as it was", {"\xE2\x96\xBE etc", "motd", "\xE2\x96\xB8 a folder"});
    s.press('x', "SquashFS");
    check("its bytes", s.v.front() == "Hex", std::string(s.v.front()));
    s.want("where it is", {"|hsqs"});
    s.v.show("Contents");
    s.press('c', "SquashFS");
    check("its checksums", s.v.front() == "Checksums", std::string(s.v.front()));

    // A packed filesystem: the model says what it is, and it opens on its
    // files, through what packed it.
    Window w;
    BinView x(w, {}, "root.cpio.gz", file("../nest/root.cpio.gz"));
    check("on its contents first", x.front() == "Contents" && x.file->holds && x.file->format == "gzip", x.file->format);
    x.show("Contents");
    check("straight on to the files", x.page().text.find("\xE2\x96\xBE root.cpio") != std::string::npos && x.page().text.find("\xE2\x96\xB8 etc") != std::string::npos, x.page().text);
    // One written as text has its addresses; one with nothing in it says so.
    Seen none("prog.c");
    none.v.show("Contents");
    none.want("nothing", {"No filesystem, archive"});
    check("a map has no such tab", !Seen("prog-rv32.map").v.tab("Contents"));
}

void checksums() {
    Seen s("esp-app.bin", file("../nest/esp-app.bin"));
    s.v.show("Checksums");
    s.want("stored and worked out", {"The whole file", "Stored in the file  2, all right", "ESP image: all of it  SHA-256", "ESP image: its segments  XOR of bytes", "started from 0xEF", "CRC-32/MPEG-2", "SHA-512"});
    s.press(kEnter, "all of it  SHA-256");
    check("where one is", s.v.front() == "Hex");
    // A value that is one of them, its bytes the other way round.
    const std::string crc = s.text();
    s.v.show("Checksums");
    const std::string row = s.text().substr(s.text().find("  CRC-32  "));
    const std::string value = row.substr(row.find("0x") + 2, 8);
    s.w.typed = value.substr(6, 2) + value.substr(4, 2) + value.substr(2, 2) + value.substr(0, 2);
    s.press('v');
    s.want("the one it is", {"is its CRC-32"});
    s.w.typed = "00112233";
    s.press('v');
    s.want("none of them", {"is none of these"});
    s.w.typed = "not hex";
    s.press('v');
    check("not a value", s.w.refused.find("not a value") != std::string::npos, s.w.refused);
    s.w.typed = "@0x0+16";
    s.press('a');
    s.want("a range", {"in the file, 0x00000000\xE2\x80\x93" "0x0000000f", "16 B"});
    for (const char* bad : {"nothing", "0x10..0x1", "@0xFFFFFFF+4", "0x1+0"}) {
        s.w.refused.clear(), s.w.typed = bad;
        s.press('a');
        check((std::string("refused: ") + bad).c_str(), !s.w.refused.empty());
    }
    s.press('t', {}, true);
    check("as a table", s.w.tabled.find("ESP image: all of it\tSHA-256\t") != std::string::npos && s.w.tabled.find("in the file, ") != std::string::npos, s.w.tabled);

    // A program: a section, a symbol, addresses, and the image as flashed.
    Seen e("prog-rv32.elf");
    e.v.show("Sections");
    e.press('c', ".text ");
    check("a section's", e.v.front() == "Checksums");
    e.want("of the section", {".text  0x20000000"});
    e.w.typed = "kTable";
    e.press('a');
    e.want("of a symbol", {"kTable  0x"});
    e.w.typed = "0x20000000+8";
    e.press('a');
    e.want("of addresses", {"0x20000000\xE2\x80\x93" "0x20000007"});
    e.press('w');
    check("ranges too far apart for one image", e.w.said.find("too far apart") != std::string::npos, e.w.said);
    Seen h("prog-x64.elf");
    h.v.show("Checksums");
    h.press('w');
    h.want("as flashed", {"The image as flashed, 0x00000000", "of gaps filled with 0xFF", "w the file"});
    Seen again("prog-x64.elf");
    again.v.carry(h.v);
    again.v.show("Checksums");
    again.want("the same range when it is read again", {"The image as flashed"});
    h.press('w');
    h.want("and back", {"The whole file"});

    // A wrong one is said to be.
    std::string b = *file("../nest/esp-app.bin")->bytes;
    b.back() ^= 1;
    BinInput in;
    std::string why;
    in.name = "bad.bin", in.bytes = std::make_shared<const std::string>(b);
    Seen bad("bad.bin", bin_read(std::move(in), &why));
    bad.v.show("Checksums");
    bad.want("a wrong one", {"2, 1 wrong", "\xE2\x9C\x97 ESP image: all of it", "the bytes give"});
}

void parts() {
    Seen s("router.bin", file("../nest/router.bin"));
    s.v.show("Parts");
    s.want("its parts", {"with a version", "U-Boot", "2023.07.02", "musl", "1.2.4-r2", "BusyBox", "Test Linux", "MIT", "Found in"});
    s.press(kEnter, "musl ");
    s.want("where one was found", {"lib/apk/db/installed: the package database", "package URL  pkg:apk/testlinux/musl@1.2.4-r2?arch=armv7"});
    s.w.choice = 0;
    s.press('e');
    check("as CycloneDX", s.w.saved_as == "router.bin.cdx.json" && s.w.saved.find("\"specVersion\": \"1.5\"") != std::string::npos && s.w.saved.find("9.8.7") != std::string::npos, s.w.saved_as);
    s.w.choice = 1;
    s.press('e');
    check("as SPDX", s.w.saved_as == "router.bin.spdx.json" && s.w.saved.find("SPDX-2.3") != std::string::npos, s.w.saved_as);
    s.press('t', {}, true);
    check("as a table", s.w.tabled.find("musl\t1.2.4-r2\tpackage\tMIT\tpkg:apk/") != std::string::npos, s.w.tabled);
    s.w.typed = "busy";
    s.press('/');
    check("filtered", s.text().find("musl") == std::string::npos && s.text().find("busybox") != std::string::npos, s.text());
    Seen e("prog-x64.elf");
    e.v.show("Parts");
    e.want("a program's libraries and its compiler", {"libc.so.6", "libhelp.so", "shared", "LLD", "22.1.8", "build tool"});
}

}  // namespace

// The Size tab's other ways to add the bytes up, and another build beside them.
void size_by() {
    Seen s("../debuginfo/gcc5.elf");
    s.v.show("Size");
    s.press('b');
    s.want("by section", {"13.8 KB in the file \xC2\xB7 928 B in memory", "by section\n", "(section headers)", ".debug_info", ".bss", "b by source file"});
    check("the biggest first", s.line_of(".debug_info") < s.line_of(".text"), s.text());
    s.press(kEnter, ".debug_abbrev");
    s.want("a section opened: whose it is", {"    shapes.cpp"});
    s.press('b');
    s.want("by source", {"by source file\n", "\xE2\x96\xB8 scale.cpp", "(debug information several files use)"});
    s.press('b');
    s.press(kEnter, "scale(int, shop::Point const&)");
    check("a symbol's source", s.w.gone == "scale.cpp:6 scale" || s.w.gone.find("scale.cpp") != std::string::npos, s.w.gone + s.w.said);
    s.press('b');
    s.want("by template", {"by template\n", "\xE2\x96\xB8 shop::Ring<\xE2\x80\xA6>", "(from no template)", "b by memory region"});
    s.press(kEnter, "shop::Ring<");
    s.want("a template opened", {"shop::Ring<\xE2\x80\xA6>::push"});
    s.press('t', {}, true);
    check("as a table", s.w.tabled.find("by template\nName\tIn\tKind\tFile\tMemory\n") != std::string::npos && s.w.tabled.find("shop::Ring<\xE2\x80\xA6>\t\ttemplate\t58\t58\n") != std::string::npos, s.w.tabled);
    // Against another build, in each.
    s.w.picked = dir + "/../debuginfo/gcc4.elf";
    s.press('c');
    s.want("compared", {"by template, compared with gcc4.elf", "13.8 KB (+", "928 B (\xC2\xB1" "0) in memory", "Change", "c by itself"});
    s.press('b');
    s.want("the regions compared", {"gcc5.elf (ELF), compared with gcc4.elf"});
    s.press('b');
    s.want("the sections compared", {".debug_loclists (new)", ".debug_loc (gone)"});
    check("the biggest change first", s.line_of(".debug_info") < s.line_of(".debug_abbrev") && s.line_of(".debug_loc (gone)") < s.line_of("(section headers)"), s.text());
    s.press('t', {}, true);
    check("compared as a table", s.w.tabled.find("Name\tIn\tKind\tFile\tMemory\tBefore\tChange\n") != std::string::npos, s.w.tabled);
    s.press('s');
    check("by name", s.line_of(".bss") < s.line_of(".comment") && s.line_of(".comment") < s.line_of(".text"), s.text());
    Seen again("../debuginfo/gcc5.elf");
    again.v.carry(s.v);
    again.v.show("Size");
    again.want("read again: as it was", {"by section, compared with gcc4.elf"});
    s.press('c');
    check("by itself again", s.text().find("compared") == std::string::npos, s.text());
    s.w.picked = dir + "/help.c";
    s.press('c');
    s.want("one that is no program", {"help.c: "});
    // Against a map alone, kept of an earlier build: by region, and only so.
    Seen old("prog-rv32.elf");
    old.v.show("Size");
    old.press('b');
    old.w.map = dir + "/../sizemap/before.map";
    old.press('c');
    old.want("against a map", {"from prog-rv32.map (LLD map), compared with its map", "c by itself"});
    old.press('b');
    old.want("no other way for it", {"from prog-rv32.map (LLD map), compared with its map"});
    check("nor is one offered", old.text().find("b by") == std::string::npos, old.text());
    Seen bare("prog-x64.elf");
    bare.w.map = old.w.map;
    bare.v.show("Size");
    bare.press('c');
    bare.want("a program with no map has nothing to set beside one", {"prog-x64.elf has no linker's map to set beside the one kept of that build"});
    // A program with nothing that says whose it is; an archive; a map alone.
    Seen m("prog-arm64.macho");
    m.v.show("Size");
    m.press('b');
    m.want("a Mach-O by section", {"__TEXT,__text", "(signature)", "49.3 KB in the file"});
    Seen a("libprog.a");
    a.v.show("Size");
    a.press('b'), a.press('b');
    a.want("an archive by member", {"\xE2\x96\xB8 prog.o", "\xE2\x96\xB8 help.o"});
    Seen map("prog-rv32.map");
    map.v.show("Size");
    map.press('b');
    map.want("a map alone has its own way only", {"from prog-rv32.map (LLD map)"});
    check("and does not say otherwise", map.text().find("b by") == std::string::npos);
    Seen d("../debuginfo/split5-shapes.dwo");
    d.v.show("Size");
    d.want("nothing of it in memory: by section", {"by section\n", ".debug_info.dwo"});
}

void debug_info() {
    Seen s("../debuginfo/gcc5.elf");
    s.v.show("Debug info");
    s.want("the files", {"7.0 KB of debug information for 2 files \xC2\xB7 DWARF 5 \xC2\xB7 50.6% of the file", "2 files, the most first", "322 B  shapes.cpp", "54 B  scale.cpp", "used by several files, kept once", "o its types"});
    s.press(kEnter, "  scale.cpp");
    s.want("one opened", {"written in            C++14 or later, DWARF 5", "compiled by           GNU C++20", ".debug_line           146 B of 606 B"});
    s.press('g', "  scale.cpp");
    check("its source", s.w.gone.starts_with("scale.cpp:1"), s.w.gone);
    s.press('v');
    s.want("the types", {"7 types, biggest first", "32 B  struct   shop::Box", "shapes.hpp:18", "enum     shop::Color"});
    s.press(kEnter, "shop::Box ");
    s.want("one's members", {"+0x0c           1 B  shop::Color", "nothing uses these", "bit 1\xE2\x80\x93" "3  u32          mode"});
    s.press(kEnter, "shop::Color  color");
    s.want("a member's type opened", {"kGreen"});
    s.press('g', "shop::Color  color");
    check("where the struct is", s.w.gone == "shapes.hpp:18 shop::Box", s.w.gone);
    s.w.typed = "u32";
    s.press('/');
    s.want("a typedef, by the filter", {"typedef  u32", "\"u32\""});
    s.w.typed = "";
    s.press('/');
    s.press('v');
    s.want("the variables", {"0x00402020       256 B  table", "int[64]", "scale.cpp:4", "static"});
    s.press(kEnter, " table ");
    check("a variable's source", s.w.gone == "scale.cpp:4 table", s.w.gone);
    s.press('x', " table ");
    check("its bytes", s.v.front() == "Hex" && s.text().find("table") != std::string::npos, s.text());
    s.v.show("Debug info");
    s.press('x', " shop::small ");
    check("one that is zeroed: said", s.v.front() == "Debug info" && s.w.said.find("zeroed") != std::string::npos, s.w.said);
    s.press('v');
    s.want("the functions", {"9 functions, biggest first", "207 B  run"});
    s.press(kEnter, "  run  ");
    s.want("what one has", {"parameter  count", "the value rdi as the function began", "variable   next", "[frame \xE2\x88\x92 52]", "inlined    shop::Box::area() const"});
    s.press(kEnter, "variable   next");
    check("a local's line", s.w.gone.starts_with("shapes.cpp:35"), s.w.gone);
    s.press('t', {}, true);
    check("the functions as a table", s.w.tabled.find("run\t0x004001f0\t207\tshapes.cpp:28") != std::string::npos, s.w.tabled);
    s.press('v');
    s.want("the lines", {"shapes.cpp:28:31", "no place to stop", "the end of a run of code"});
    s.press(kEnter, "shapes.cpp:28:31");
    check("a line's source", s.w.gone.starts_with("shapes.cpp:28"), s.w.gone);
    s.press(kBack);
    s.want("back to the files", {"2 files, the most first"});
    s.press('l', "  scale.cpp");
    s.want("the other's lines", {"scale.cpp: ", "scale.cpp:7:"});
    s.press(kBack);
    s.press('o', "  scale.cpp");
    s.want("only one file's", {"of scale.cpp alone (Backspace: all)"});
    s.press('v'), s.press('v');
    check("its functions alone", s.text().find("scale(int") != std::string::npos && s.text().find("  run  ") == std::string::npos, s.text());
    s.press(kBack);
    s.want("all again", {"  run  "});
    Seen again("../debuginfo/gcc5.elf");
    again.v.carry(s.v);
    again.v.show("Debug info");
    again.want("read again: where it was", {"9 functions, biggest first"});
    // From a file apart; from .dwo files; without them; none at all.
    Seen a("../debuginfo/apart.elf");
    a.v.show("Debug info");
    a.want("a stripped program's", {"read from ", "apart.elf.debug", "322 B  shapes.cpp"});
    a.press('v'), a.press('v');
    a.press('x', " table ");
    check("its bytes in the program itself", a.v.front() == "Hex" && a.text().find("\n00402020  01 00 00 00") != std::string::npos, a.text());
    Seen o("../debuginfo/riscv.o");
    o.v.show("Debug info");
    o.press('v'), o.press('v');
    o.want("an object's, by section", {".bss + 0x8"});
    Seen n("cxx-x64.o");
    check("one with none has no such tab", !n.v.tab("Debug info"));
    Seen z("../debuginfo/split5.elf");
    z.v.show("Debug info");
    z.press('v');
    z.want("split into .dwo files", {"struct   shop::Box"});
    Seen g("lost.elf", file("../debuginfo/split5.elf"));
    g.v.show("Debug info");
    g.want("those not found: said", {"The types, variables and functions of 2 files are in .dwo files that are not here (split5-shapes.dwo, \xE2\x80\xA6)"});
}

// f's words narrow each tab: every one must match, "!word" leaves out.
void filtered() {
    Seen s("prog-rv32.elf");
    s.v.show("Symbols");
    s.w.typed = "rv- !rv-help";
    s.press('/');
    check("a word left out of the symbols", s.text().find("add_up") != std::string::npos && s.text().find("helped") == std::string::npos, s.text());
}

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: %s DIR\n", argv[0]), 2;
    dir = std::string(argv[1]) + "/binaries";
    overview();
    sections();
    hex();
    symbols();
    size();
    size_by();
    compare();
    edited();
    code();
    debug_info();
    again();
    contents();
    checksums();
    parts();
    filtered();
    if (!failed) std::printf("bininspect: ok\n");
    return failed ? 1 : 0;
}
