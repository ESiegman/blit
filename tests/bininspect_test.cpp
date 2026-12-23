// The binary inspector's tabs (src/editor/bininspect.hpp) with a window
// that is none: each page's text, its keys, what they ask for and where
// they lead, on the files of tests/binaries.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "binfile.hpp"
#include "buildscan.hpp"
#include "bininspect.hpp"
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
    auto f = bin_read(std::move(in), &why);
    check(("open " + name).c_str(), f != nullptr, why);
    return f ? f : std::make_shared<const BinFile>();
}

// What it is asked is kept; what is typed is given at once; work is done there and then.
struct Window : BinHost {
    std::string said, typed, picked, opened, gone, tabled;
    int choice = -1;
    u64 edited = ~0ull;
    size_t part = ~size_t{0};
    int fills = 0, commits = 0;
    std::string listed;
    void filled() override { ++fills; }
    void say(const std::string& text, int) override { said = text; }
    void ask(const std::string&, const std::string&, std::function<void(const std::string&)> answer) override { answer(typed); }
    void ask_file(const std::string&, std::function<void(const std::string&)> to) override { to(picked); }
    void choose(const std::string&, std::vector<std::string>, std::function<void(int)> chosen) override { chosen(choice); }
    void work(std::function<std::function<void()>(std::stop_token)> job) override {
        if (const std::function<void()> back = job({})) back();
    }
    bool source(const std::string& path, u32 line, const std::string& name) override { return gone = path + ":" + std::to_string(line) + " " + name, true; }
    void open(const std::string& path) override { opened = path; }
    void open_part(size_t p) override { part = p; }
    void edit_bytes(u64 offset) override { edited = offset; }
    bool layout(const std::string& spec, StructLayout* out, std::string* why) override { return struct_parse(spec, out, why); }
    void table(const std::string& title, std::string tsv) override { tabled = title + "\n" + tsv; }
    std::string scratch() override {
        const char* tmp = std::getenv("TMPDIR");  // (the test's own: /tmp is every test's)
        return tmp ? tmp : "/tmp";
    }
    std::string root() override { return dir; }
    void earlier() override { ++commits; }
    void problems(const std::string& title, std::vector<BuildProblem> found) override { listed = title + " " + std::to_string(found.size()); }
};

struct Seen {
    Window w;
    BinView v;
    explicit Seen(const std::string& name) : v(w, dir + "/" + name, name, file(name)) { v.show("Overview"); }
    Seen(const std::string& name, std::shared_ptr<const BinFile> f) : v(w, {}, name, std::move(f)) { v.show("Overview"); }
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
    s.want("overview", {" 1 Overview ", " 7 Compare ", "prog-x64.elf \xC2\xB7 ELF \xC2\xB7 executable", "x86-64", "Libraries it needs  2", "libhelp.so", "not found here", "Ranges", "Segments", "LOAD"});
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
    check("and round to the last", s.v.front() == "Compare");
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
    s.press('u');
    check("and taken off", s.text().find("a=0x01") == std::string::npos);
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
    check("past its end", s.w.said.find("bytes") != std::string::npos);
    Seen m("prog-x64.macho");  // (addresses past 32 bits)
    m.v.show("Hex", {BinGoal::kRange, 0, 0x100000622, 1});
    check("a longer address's columns", m.v.page().col == 1 + 10 + 6 && m.text().find("100000620  07 01 02") != std::string::npos, m.text());
}

void symbols() {
    Seen s("prog-rv32.elf");
    s.v.show("Symbols");
    s.want("symbols", {"biggest first", "zeroed", "4.0 KB", "rv-prog.o", "rv-help.o"});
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
    Seen l("prog-rv32.map");
    l.v.show("Size");
    l.want("a map by itself", {"from prog-rv32.map (LLD map)", ".text"});
}

void compare() {
    Seen s("prog-rv32.elf");
    s.v.show("Compare");
    s.want("nothing yet", {"c chooses the file"});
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
    static_cast<BinCompareTab*>(t.v.tab("Compare"))->put_file(dir + "/libhelp.so");
    t.want("another file", {"Sections", ".rodata", "new", "Symbols", "helped", "gone", "Libraries", "needed now"});
    t.press('t', {}, true);
    check("as a table", t.w.tabled.find("Kind\tName\tBefore\tAfter\tChange") != std::string::npos && t.w.tabled.find("symbol\tkTable\t-\t600\t+600") != std::string::npos, t.w.tabled);
    t.press(kEnter, "kTable");
    check("a symbol gone to", t.v.front() == "Symbols" && t.v.page().line == static_cast<i64>(t.line_of("kTable")));
    t.press('7');
    t.w.picked = dir + "/prog.c";
    t.press('c');
    t.want("not one of these", {"prog.c: not a program"});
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
    check("no such function", s.w.said.find("No function") != std::string::npos, s.w.said);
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
    static_cast<BinCompareTab*>(a.v.tab("Compare"))->put_file(dir + "/libhelp.so");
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

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("usage: %s DIR\n", argv[0]), 2;
    dir = std::string(argv[1]) + "/binaries";
    overview();
    sections();
    hex();
    symbols();
    size();
    compare();
    code();
    again();
    if (!failed) std::printf("bininspect: ok\n");
    return failed ? 1 : 0;
}
