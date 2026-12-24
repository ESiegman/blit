// A PDF's passage as a link names it (pdfpassage.hpp): the words kept of
// it, the link written and read back, and it found again: in another
// reader's spaces, among several the same, on a page it has moved to; and
// as a note quotes it, whose link the notes' own reader finds.
#include "pdfpassage.hpp"

#include <cstdio>
#include <string>
#include <vector>

#include "notefiles.hpp"
#include "notemd.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
}

using Pages = std::vector<std::string>;

// What is found of a passage: its page and its text there.
std::string found(const Pages& in, const PdfPassage& p) {
    const PdfPlace at = pdf_passage_find(p, static_cast<int>(in.size()), [&](int k) { return std::string_view(in[static_cast<size_t>(k)]); });
    if (at.page < 0) return "none";
    const std::string& a = in[static_cast<size_t>(at.page)];
    std::string out = std::to_string(at.page + 1) + ": ";
    if (at.page2 == at.page) return out + a.substr(at.from, at.to - at.from);
    return out + a.substr(at.from) + " / " + std::to_string(at.page2 + 1) + ": " + in[static_cast<size_t>(at.page2)].substr(0, at.to);
}

// The passage that says `text` (the nth of them) on a page.
PdfPassage of(const Pages& in, int page, const std::string& text, int nth = 0) {
    const std::string& t = in[static_cast<size_t>(page)];
    size_t at = t.find(text);
    while (nth-- > 0) at = t.find(text, at + 1);
    return pdf_passage_of(page, t, at, page, t, at + text.size());
}

}  // namespace

int main() {
    const Pages rm = {"RM0090 Reference manual\n", "Contents\n",
                      "6.3.10 RCC AHB1 peripheral clock enable register\nAddress offset: 0x30\nReset value: 0x0010 0000\nBits 31:23 Reserved\nBit 0 GPIOAEN: IO port A clock enable\nBits 8:5 Reserved\n",
                      "Set and cleared by software. The clock of a port has to be on before any of its\nregisters is written, or the write is\nlost.\n"};

    // What a link keeps: a short passage whole, a long one its ends.
    const PdfPassage shorter = of(rm, 2, "Address offset: 0x30");
    check("short: all of it", shorter.start + "|" + shorter.end, "Address offset: 0x30|");
    const PdfPassage longer = of(rm, 3, "The clock of a port has to be on before any of its\nregisters is written, or the write is\nlost.");
    check("long: its first and last words", longer.start + "|" + longer.end, "The clock of a port has|written, or the write is lost.");
    const PdfPassage over = pdf_passage_of(2, rm[2], rm[2].find("Bit 0"), 3, rm[3], rm[3].find(" The clock"));
    check("over two pages", over.start + "|" + over.end, "Bit 0 GPIOAEN: IO port A|Set and cleared by software.");

    // The link, written and read back.
    const std::string link = pdf_link("/home/me/Data sheets/RM0090 (rev #19).pdf", longer);
    check("the link", link, "/home/me/Data%20sheets/RM0090%20%28rev%20%2319%29.pdf#page=4&text=The%20clock%20of%20a%20port%20has,written%2C%20or%20the%20write%20is%20lost.&at=24-98");
    for (const PdfPassage& p : {shorter, longer, over}) {
        std::string path;
        PdfPassage back;
        check("read back", pdf_link_read(pdf_link("/ds/a b.pdf", p), &path, &back) && back == p ? path : "not the same", "/ds/a b.pdf");
    }
    auto read = [](const char* l) {
        std::string path;
        PdfPassage p;
        return pdf_link_read(l, &path, &p) ? path + " " + std::to_string(p.page + 1) + " " + p.start : std::string("no");
    };
    check("a page alone", read("ds/RM.PDF#page=12"), "ds/RM.PDF 12 ");
    check("a page alone, written", pdf_link("RM.pdf", {.page = 11, .page2 = 11, .start = {}, .end = {}}), "RM.pdf#page=12");
    check("another machine's", read("ssh://box/ds/a.pdf#page=2"), "ssh://box/ds/a.pdf 2 ");
    check("a file: address", read("file:///ds/a.pdf#page=2"), "/ds/a.pdf 2 ");
    check("the web's", read("https://st.com/a.pdf#page=2"), "no");
    check("no page", read("a.pdf#chapter"), "no");
    check("page 0", read("a.pdf#page=0"), "no");
    check("a note's heading", read("a.md#page=2"), "no");
    check("no name", read("/ds/.pdf#page=2"), "no");
    check("a broken %", read("a%2.pdf#page=1&text=50%"), "a%2.pdf 1 50%");
    check("from a folder", pdf_link_from("ds/a.pdf#page=1", "/my notes"), "/my%20notes/ds/a.pdf#page=1");
    check("(a whole path stays)", pdf_link_from("/ds/a.pdf#page=1", "/notes") + pdf_link_from("~/a.pdf#page=1", "/notes"), "/ds/a.pdf#page=1~/a.pdf#page=1");

    // Found again.
    check("where it was", found(rm, shorter), "3: Address offset: 0x30");
    check("its ends", found(rm, longer), "4: The clock of a port has to be on before any of its\nregisters is written, or the write is\nlost.");
    check("over two pages, found", found(rm, over), "3: Bit 0 GPIOAEN: IO port A clock enable\nBits 8:5 Reserved\n / 4: Set and cleared by software.");
    Pages other = rm;  // (another reader's: other line ends and spaces, the one letter fi, a soft hyphen)
    other[2] = "6.3.10  RCC AHB1 peripheral\nclock enable register Address\toffset:\xC2\xA0"
               "0x30 Reset value";
    check("in other spaces", found(other, shorter), "3: Address\toffset:\xC2\xA0"
                                                    "0x30");
    const Pages fi = {"the con\xEF\xAC\x81guration of a \xC2\xADpin"}, plain = {"the configuration of a pin"};
    check("one letter for fi", found(plain, of(fi, 0, "con\xEF\xAC\x81guration of a")), "1: configuration of a");
    check("and the other way", found(fi, of(plain, 0, "configuration of a pin")), "1: con\xEF\xAC\x81guration of a \xC2\xADpin");
    const PdfPassage second = of(rm, 2, "Reserved", 1);
    const PdfPlace at = pdf_passage_find(second, 4, [&](int k) { return std::string_view(rm[static_cast<size_t>(k)]); });
    check("the second of two the same", std::to_string(at.from == rm[2].rfind("Reserved")), "1");
    Pages later = rm;  // (a revision with two pages more before it)
    later.insert(later.begin(), {"New", "Pages"});
    check("on a page further on", found(later, longer).substr(0, 25), "6: The clock of a port ha");
    check("over two pages, further on", found(later, over).substr(0, 9), "5: Bit 0 ");
    check("a word alone is not looked for elsewhere", found(later, second), "none");
    Pages gone = rm;
    gone[3] = "Set and cleared by software.\n";
    check("not there any more", found(gone, longer), "none");
    gone[3] = "The clock of a port has to be on.";
    check("its end gone: its start", found(gone, longer), "4: The clock of a port has");
    check("a page the document has not", found({"one page"}, longer), "none");
    check("no words: nothing to find", found(rm, {}), "none");

    // What the library is asked for.
    check("its whole words", pdf_passage_words(longer), "clock of a port has");
    check("(too few)", pdf_passage_words(shorter), "");

    // As a note has it.
    const std::string entry = pdf_passage_entry("RCC_AHB1ENR [31:0] = *p; #define\nX_ is a high-\nspeed clock\n\n1. $x$ ", "/ds/RM_0090_.pdf", {.page = 2, .page2 = 2, .start = "RCC", .end = {}, .at = 4, .to = 9});
    check("quoted", entry,
          "> RCC_AHB1ENR \\[31:0\\] = \\*p; \\#define X\\_ is a high-speed clock\n>\n> 1\\. \\$x\\$\n>\n> [RM_0090\\_, page 3](/ds/RM_0090_.pdf#page=3&text=RCC&at=4-9)\n");
    const Note note = note_read(entry);
    check("the notes' reader: one link, no tag", std::to_string(note.links.size()) + " " + std::to_string(note.tags.size()), "1 0");
    std::string path;
    PdfPassage back;
    if (!note.links.empty()) check("its link, whole", pdf_link_read(note.links[0].target + "#" + note.links[0].heading, &path, &back) ? path + " " + back.start + " " + std::to_string(back.to) : "no", "/ds/RM_0090_.pdf RCC 9");
    check("two pages", pdf_passage_entry("x", "/a.pdf", over).substr(0, 24), "> x\n>\n> [a, pages 3-4](/");
    check("nothing said", pdf_passage_entry(" \n ", "/a.pdf", over), "");
    check("its note", pdf_passage_note("/ds/RM0090_rev19.pdf") + " " + pdf_passage_note("/ds/.a[1]: b.PDF") + " " + pdf_passage_note("/ds/##.pdf"), "RM0090_rev19.md a 1   b.md PDF.md");
    std::string why;
    check("a name a note can have", note_new_file(pdf_passage_note("/ds/.a[1]: b.PDF"), &why) + why, "a 1   b.md");

    if (failures) return std::printf("%d failed\n", failures), 1;
    std::printf("ok\n");
    return 0;
}
