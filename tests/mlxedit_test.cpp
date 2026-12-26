// A live script (.mlx) edited as text and written back (mlxedit.hpp): what
// each paragraph is shown as, what an edit leaves as it was to the byte, the
// saved outputs that go with the code they are of, and scripts made live.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "archive.hpp"
#include "mlx.hpp"
#include "mlxedit.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string between(std::string s, const std::string& from, const std::string& to) {
    const size_t a = s.find(from);
    if (a == std::string::npos) return "(no " + from + ")";
    const size_t b = s.find(to, a + from.size());
    return s.substr(a + from.size(), b == std::string::npos ? b : b - a - from.size());
}

static std::string swapped(std::string s, const std::string& was, const std::string& now) {
    const size_t at = s.find(was);
    if (at == std::string::npos) return "(no " + was + ")";
    return s.replace(at, was.size(), now);
}

static std::string part(const std::string& bytes, const std::string& name) {
    Archive a;
    std::string why, out;
    if (!archive_read(bytes, "x.zip", &a, &why)) return "not a zip: " + why;
    for (const ArchiveEntry& e : a.entries)
        if (e.path == name) return archive_take(a, e, &out, &why) ? out : "not taken: " + why;
    return "(none)";
}

static const std::string kHead = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>";
static const std::string kTail = "</w:body></w:document>";
static std::string para(const std::string& style, const std::string& inner, const std::string& more = {}) {
    return "<w:p><w:pPr><w:pStyle w:val=\"" + style + "\"/>" + more + "<w:jc w:val=\"left\"/></w:pPr>" + inner + "</w:p>";
}
static std::string run(const std::string& text, const std::string& style = {}) { return "<w:r>" + (style.empty() ? "" : "<w:rPr>" + style + "</w:rPr>") + "<w:t>" + text + "</w:t></w:r>"; }
static std::string cdata(const std::string& code) { return "<w:r><w:t><![CDATA[" + code + "]]></w:t></w:r>"; }

int main(int argc, char** argv) {
    const std::string image = "<w:customXml w:element=\"image\"><w:customXmlPr><w:attr w:name=\"height\" w:val=\"120\"/><w:attr w:name=\"relationshipId\" w:val=\"rId1\"/></w:customXmlPr></w:customXml>";
    const std::string slider = "<w:customXml w:element=\"livecontrol\"><w:customXmlPr><w:attr w:name=\"context\" w:val=\"{}\"/></w:customXmlPr>" + run("5") + "</w:customXml>";
    const std::string table = "<w:tbl><w:tr><w:tc><w:p><w:r><w:t>cell</w:t></w:r></w:p><w:p><w:r><w:t>of two</w:t></w:r></w:p></w:tc></w:tr></w:tbl>";
    const std::string xml =
        kHead + para("title", run("Waves &amp; more")) +
        para("text", run("A ") + run("bold", "<w:b/>") + run(" and ", "") + run("code", "<w:rFonts w:cs=\"monospace\"/>") + run(" with x_1 * 2, ") +
                         "<w:customXml w:element=\"equation\"><w:customXmlPr><w:attr w:name=\"displayStyle\" w:val=\"false\"/></w:customXmlPr>" + run("\\frac{a_1}{b}") + "</w:customXml>" + run(" see ") +
                         "<w:hyperlink w:docLocation=\"https://example.org/a\">" + run("there") + "</w:hyperlink>") +
        para("text", image) + para("code", cdata("x = 1;\ny = x < 2 && true\nk = ") + slider + cdata("; % set\nz = 3;")) + "<w:p><w:pPr><w:sectPr/></w:pPr></w:p>" + para("heading", run("Next")) +
        para("ListParagraph", run("one"), "<w:numPr><w:numId w:val=\"1\"/></w:numPr>") + para("ListParagraph", run("two"), "<w:numPr><w:numId w:val=\"1\"/></w:numPr>") + table +
        para("code", cdata("disp(z)")) + kTail;
    const std::string text = mlx_edit_text(xml);
    check("as text", text,
          "%[text] # Waves & more\n"
          "%[text] A **bold** and `code` with x\\_1 \\* 2, $\\\\frac{a\\_1}{b}$ see [there](https://example.org/a)\n"
          "%[text] ![image](blit:1)\n"
          "x = 1;\ny = x < 2 && true\nk = 5; % set\nz = 3;\n"
          "%%\n%[text] ## Next\n%[text] - one\n%[text] - two\n%[text] ![table](blit:2)\ndisp(z)\n");
    check("nothing changed", std::to_string(mlx_edit_xml(xml, text) == xml), "1");
    check("only white space at the ends", std::to_string(mlx_edit_xml(xml, swapped(text, "x = 1;\n", "x = 1;  \n")) == xml), "1");

    // One line of code changed: that paragraph alone, its control kept.
    std::string now = mlx_edit_xml(xml, swapped(text, "x = 1;", "x = 10;"));
    check("a code line", now, swapped(xml, "x = 1;", "x = 10;"));
    now = mlx_edit_xml(xml, swapped(text, "z = 3;\n", "z = 3;\nw = 4;\n"));
    check("a code line added", now, swapped(xml, "z = 3;]]>", "z = 3;\nw = 4;]]>"));
    now = mlx_edit_xml(xml, swapped(text, "k = 5; % set", "k = 6; % set"));
    check("a control's line changed: its value as typed", between(now, "true", "z = 3"), "\nk = 6; % set\n");

    // A line of text: its marks read, its properties kept, all else as it was.
    now = mlx_edit_xml(xml, swapped(text, "see [there]", "or $x^2$, a * b, $5, <u>see</u> *it* [there]"));
    check("a text line", between(now, "</w:t></w:r></w:customXml>", "<w:hyperlink"),
          run(" or ") + "<w:customXml w:element=\"equation\"><w:customXmlPr><w:attr w:name=\"displayStyle\" w:val=\"false\"/></w:customXmlPr>" + run("x^2") + "</w:customXml>" + run(", a * b, $5, ") +
              run("see", "<w:u/>") + run(" ") + run("it", "<w:i/>") + run(" "));
    check("the equation before it", between(now, "displayStyle\" w:val=\"false\"/></w:customXmlPr><w:r><w:t>", "</w:t>"), "\\frac{a_1}{b}");
    check("the rest", std::to_string(now.find(image) != std::string::npos && now.find(slider) != std::string::npos && now.find(table) != std::string::npos), "1");
    now = mlx_edit_xml(xml, swapped(text, "%[text] ![image](blit:1)", "%[text] Its picture: ![image](blit:1)"));
    check("words by a picture", between(now, "Its picture: </w:t></w:r>", "</w:p>"), image);
    now = mlx_edit_xml(xml, swapped(swapped(text, "%[text] ![table](blit:2)\n", ""), "%[text] - one\n", "%[text] - one\n%[text] ![table](blit:2)\n"));
    check("a table moved", between(now, "one</w:t></w:r></w:p>", "</w:tbl>") + "</w:tbl>", table);
    now = mlx_edit_xml(xml, swapped(text, "%[text] - two\n", "%[text] - two\n%[text] - three \\\n%[text] 1. first\n"));
    check("list items added", between(now, "two</w:t></w:r></w:p>", "<w:tbl>"),
          para("ListParagraph", run("three"), "<w:numPr><w:numId w:val=\"1\"/></w:numPr>") + para("ListParagraph", run("first"), "<w:numPr><w:numId w:val=\"2\"/></w:numPr>"));
    now = mlx_edit_xml(xml, text + "%% The end\n%[text]{\"align\":\"center\"} Done\nclear\n");
    check("a section added", between(now, "disp(z)]]></w:t></w:r></w:p>", kTail),
          "<w:p><w:pPr><w:sectPr/></w:pPr></w:p>" + para("heading", run("The end")) + swapped(para("text", run("Done")), "\"left\"", "\"center\"") +
              "<w:p><w:pPr><w:pStyle w:val=\"code\"/></w:pPr>" + cdata("clear") + "</w:p>");
    check("read again as it was typed", mlx_edit_text(now).substr(text.size()), "%%\n%[text] ## The end\n%[text]{\"align\":\"center\"} Done\nclear\n");
    check("a CDATA's end in the code", mlx_edit_text(mlx_edit_xml(xml, "a = b[c[1]]>2;\n")), "a = b[c[1]]>2;\n");
    check("all of it gone", mlx_edit_xml(xml, ""), kHead + kTail);
    for (const char* bad : {"", "<w:body>", "<w:document><w:body><w:p></w:document>", "<w:body><w:p a=\">", "no xml"}) check("not a document", mlx_edit_text(bad), "");

    // A table of a line a row, as live code has it (MATLAB R2026b opens these, its cells as they were).
    const auto cell = [](const std::string& runs, const std::string& more = "") { return "<w:tc>" + more + para("text", runs) + "</w:tc>"; };
    const auto typed = [](const std::string& code) { return "<w:p><w:pPr><w:pStyle w:val=\"code\"/></w:pPr>" + cdata(code) + "</w:p>"; };
    const std::string rows = "%[text:table]\n%[text] | A | *b* |\n%[text] | --- | --- |\n%[text] | 1 \\| 2 |  |\n%[text:table]\n", look = "<w:tcPr><w:gridSpan w:val=\"1\"/></w:tcPr>";
    const std::string grid = "<w:tbl><w:tblPr/><w:tr>" + cell(run("A"), look) + cell(run("b", "<w:i/>")) + "</w:tr><w:tr>" + cell(run("1 | 2")) + cell("") + "</w:tr></w:tbl>";
    const std::string with = kHead + para("text", run("Before")) + grid + para("code", cdata("x = 1;")) + kTail, shown = "%[text] Before\n" + rows + "x = 1;\n";
    check("a table's rows", mlx_edit_text(with), shown);
    check("a table left alone", mlx_edit_xml(with, swapped(shown, "Before", "Above")), swapped(with, "Before", "Above"));
    check("a cell changed", mlx_edit_xml(with, swapped(shown, "| A |", "| **C** |")), swapped(with, run("A"), run("C", "<w:b/>")));
    check("a row added", mlx_edit_xml(with, swapped(shown, "2 |  |\n", "2 |  |\n%[text] | 3 |\n")), swapped(with, "</w:tr></w:tbl>", "</w:tr><w:tr>" + cell(run("3")) + cell("") + "</w:tr></w:tbl>"));
    check("a table gone", mlx_edit_xml(with, swapped(shown, rows, "")), swapped(with, grid, ""));
    check("a table's last line gone", mlx_edit_text(mlx_edit_xml(with, swapped(shown, " |  |\n%[text:table]\n", " |  |\n"))).substr(0, 29), "%[text] Before\n%[text:table]\n");
    check("a new one", mlx_edit_xml(kHead + kTail, "x = 1;\n" + rows + "y = 2;\n"), kHead + typed("x = 1;") + swapped(grid, look, "") + typed("y = 2;") + kTail);
    check("a table as live code", mlx_live_of_text(mlx_text_of_script(rows)).substr(0, rows.size()), rows);

    // The file: its other parts kept, its outputs only while the code is as it was.
    const std::vector<std::pair<std::string, std::string>> parts = {
        {"[Content_Types].xml", "<Types><Default Extension=\"xml\"/><Override PartName=\"/matlab/output.xml\" ContentType=\"o\"/><Override PartName=\"/metadata/a.xml\"/></Types>"},
        {"_rels/.rels", "<Relationships><Relationship Id=\"rId1\" Target=\"matlab/document.xml\"/><Relationship Id=\"rId2\" Target=\"matlab/output.xml\"/></Relationships>"},
        {"matlab/document.xml", xml},
        {"matlab/output.xml",
         "<embeddedOutputs><outputArray><element><type>variable</type><outputData><name>y</name><value>1 &lt; 2</value></outputData></element>"
         "<element><type>text</type><outputData><text>3\n</text></outputData></element></outputArray></embeddedOutputs>"},
        {"media/image1.png", std::string("\x89PNG\0\1\2", 7)}};
    std::string why, out;
    const std::string zip = archive_zip(parts, &why);
    check("opened", (mlx_edit_open(zip, &out, &why) ? "" : why) + out, text);
    check("saved unchanged: the same bytes", mlx_edit_save(zip, text, &out, &why) ? std::to_string(out == zip) : why, "1");
    check("saved, its text changed", mlx_edit_save(zip, swapped(text, "Next", "Then"), &out, &why) ? "" : why, "");
    check("its outputs kept", part(out, "matlab/output.xml"), parts[3].second);
    check("its picture kept", part(out, "media/image1.png"), parts[4].second);
    check("saved, its code changed", mlx_edit_save(zip, swapped(text, "x = 1;", "x = 2;"), &out, &why) ? "" : why, "");
    check("its outputs gone", part(out, "matlab/output.xml") + part(out, "_rels/.rels") + part(out, "[Content_Types].xml"),
          "(none)<Relationships><Relationship Id=\"rId1\" Target=\"matlab/document.xml\"/></Relationships><Types><Default Extension=\"xml\"/><Override PartName=\"/metadata/a.xml\"/></Types>");
    check("not one", mlx_edit_open("no zip", &out, &why) ? "read" : why.substr(0, 17), "not a live script");
    check("an import's outputs", mlx_import(zip, &out, &why) ? out.substr(out.find("%% Outputs")) : why, "%% Outputs saved with the live script\n% y = 1 < 2\n%\n% 3\n%\n");

    // A plain script made live, and live code as MATLAB's .m has it.
    const std::string live = mlx_text_of_script("%% Fit a line\n% Least squares, x_1.\nx = 1:3; % kept\n% a comment\n\n%%\ny = x;\n%% Plot\nplot(y)\n");
    check("a script", live, "%[text] # Fit a line\n%[text] Least squares, x\\_1.\nx = 1:3; % kept\n% a comment\n\n%%\ny = x;\n%%\n%[text] ## Plot\nplot(y)\n");
    check("a new one saved", mlx_edit_save("", live, &out, &why) && mlx_edit_open(out, &why, &why) ? why : "not: " + why, live);
    check("run as before", mlx_script(out, &why, &why) ? why : "not: " + why, "%% Fit a line\n% Least squares, x_1.\nx = 1:3; % kept\n% a comment\n\n%\ny = x;\n%\n%% Plot\nplot(y)\n");
    const std::string m = mlx_live_of_text("%[text] - a\n%[text] - b\n%[text] ![image](blit:3)\n%[text] See $$x$$\nx = 1;\n");
    check("as a .m", m.substr(0, m.find("\n\n")), "%[text] - a\n%[text] - b \\\n%[text] See $x$\nx = 1;");
    check("and back", mlx_text_of_script(swapped(m, "x = 1;", "x = 1; %[output:0abc]")), "%[text] - a\n%[text] - b \\\n%[text] See $x$\nx = 1;\n");

    if (argc > 1) {
        std::ifstream f(std::string(argv[1]) + "/waves.mlx", std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(f), {}};
        check("a file", mlx_edit_open(bytes, &out, &why) ? out : why,
              "%[text] # Waves\n%[text] A sine, **plotted** & saved.\nx = linspace(0, 2*pi, 100);\nif x(1) < 1 && true\n    plot(x, sin(x));\nend\n%[text] ## Next\ndisp(\"done\")\n");
        // Files made to hurt it: cut short, and with a byte changed.
        const std::string doc = part(zip, "matlab/document.xml");
        for (size_t i = 0; i < doc.size(); i += 7) {
            (void)mlx_edit_xml(doc.substr(0, i), text);
            std::string b = doc;
            b[i] = '<';
            (void)mlx_edit_xml(b, live);
        }
        std::string deep = kHead;
        for (int i = 0; i < 100000; ++i) deep += "<w:p>";
        check("nested past reason", mlx_edit_text(deep), "");
    }
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
