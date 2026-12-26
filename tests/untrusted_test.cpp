// Readers of files from anywhere, given files made to hurt them: an HTML
// page and an XML file nested far deeper than any that reads (the walks
// that called themselves ran out of stack), and an SVD file whose arrays
// say they have billions of registers (htmldoc.cpp, xmltree.cpp, svd.cpp).
#include <cstdio>
#include <string>

#include "htmldoc.hpp"
#include "svd.hpp"
#include "xmltree.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failed;
}

int main() {
    // HTML: 200,000 <span>s one in another, a word at the bottom; and a
    // page that reads, as it did.
    {
        std::string deep = "<html><head><title>Deep</title></head><body><main>";
        for (int i = 0; i < 200000; ++i) deep += "<span>";
        deep += "bottom";
        for (int i = 0; i < 200000; ++i) deep += "</span>";
        deep += "</main></body></html>";
        const HtmlDoc d = html_read(deep, "https://example.invalid/");
        check("html: a page nested 200,000 deep read (its title)", d.title == "Deep");
        const HtmlDoc ok = html_read("<html><head><title>T</title></head><body><main><h1>Head</h1><p>Some <b>bold</b> text.</p><ul><li>one</li></ul></main></body></html>", "https://e.invalid/");
        check("html: an address's parentheses: as they are in pairs, else %28 and %29",
              html_read("<html><body><main><a href='/a_(b)'>x</a> <a href='/a)'>y</a></main></body></html>", "https://e.invalid/").markdown.find("[x](https://e.invalid/a_(b)) [y](https://e.invalid/a%29)") != std::string::npos);
        check("html: a page that reads, as before", ok.title == "T" && ok.markdown.find("# Head") != std::string::npos && ok.markdown.find("Some **bold** text.") != std::string::npos && ok.markdown.find("- one") != std::string::npos);
        const auto body = [](const std::string& html) {
            std::string md = html_read("<html><body>" + html + "</body></html>", "https://e.invalid/").markdown;
            while (!md.empty() && std::isspace(static_cast<unsigned char>(md.back()))) md.pop_back();
            return md;
        };
        check("html: a < of the text is no tag", body("<p>A std::vector&lt;int&gt; of &lt;stdio.h&gt;</p>") == "A std::vector\\<int> of \\<stdio.h>");
        check("html: a list's paragraphs, escaped once", body("<ul><li><p><b>Bold</b> and <code>a_b</code> and a_b</p></li><li>x<p>y</p></li></ul>") == "- **Bold** and `a_b` and a\\_b\n- x y");
        // (What a browser put on the clipboard, for "Paste as Markdown".)
        check("html: a copied piece as Markdown", html_copied("<meta charset='utf-8'><h2>Head</h2><p>Some <b>bold</b> <a href=\"https://e.invalid/x\">link</a></p><ul><li>one</li><li>two</li></ul>") ==
                                                      "## Head\n\nSome **bold** [link](https://e.invalid/x)\n\n- one\n- two");
        check("html: a copied header, footer and nav are what was selected", html_copied("<header><h1>T</h1></header><nav><p>a</p></nav><footer><p>b</p></footer>") == "# T\n\na\n\nb");
        check("html: Google Docs' <b> around everything is not bold", html_copied("<b style=\"font-weight:normal;\" id=\"docs-internal-guid-1\"><p>plain</p></b>") == "plain");
        check("html: a copied script and style left out", html_copied("<style>p{}</style><script>x()</script><p>t</p>") == "t");
        const auto title = [](const std::string& html) { return html_read(html, "https://e.invalid/").title; };
        check("html: a title as it is, no Markdown", title("<title> std::unique_ptr\n  * a\\b </title>") == "std::unique_ptr * a\\b" &&
              title("<body><h2><code>std::vector</code>&lt;T&gt;<br>push_back<a class='headerlink'>#</a></h2><p>x</p></body>") == "std::vector<T> push_back");
        check("html: addresses joined to a page's", url_join("https://host#x/y", "z") == "https://host/z" && url_join("https://host?a=b/c", "z") == "https://host/z" && url_join("https://host#x/y", "/z") == "https://host/z" &&
              url_join("https://host/a/b?q#x/y", "../z#w") == "https://host/z#w" && url_join("https://host/a", "#w") == "https://host/a#w");
        check("html: a table of one row, escaped once", body("<table><tr><td><code>a_b|c</code></td><td></td><td><b>d</b></td></tr></table>") == "`a_b|c` **d**");
        check("html: a link that goes nowhere, and a heading in a list", body("<ul><li><h3><code>a_b</code></h3>t <a><b>c</b></a></li></ul>") == "- `a_b` t **c**");
        check("html: a | in a table's cell still escaped", body("<table><tr><th>a|b</th><th>c</th></tr><tr><td>1</td><td>2</td></tr></table>").starts_with("| a\\|b | c |"));
    }
    // XML: 200,000 elements one in another, parsed and let go of; no
    // deeper than the reader goes.
    {
        std::string deep;
        for (int i = 0; i < 200000; ++i) deep += "<a>";
        for (int i = 0; i < 200000; ++i) deep += "</a>";
        size_t depth = 0;
        {
            const std::unique_ptr<XmlNode> root = xml_parse(deep);
            for (const XmlNode* n = root.get(); n && !n->kids.empty(); n = n->kids.front().get()) ++depth;
        }
        check("xml: a file nested 200,000 deep, parsed and let go of, no deeper than it goes", depth > 0 && depth <= kXmlMostDepth + 1);
        const std::unique_ptr<XmlNode> ok = xml_parse("<r><a x=\"1\">t</a><b/></r>");
        check("xml: a file that reads, as before", ok->kids.size() == 1 && ok->kids[0]->kids.size() == 2 && ok->kids[0]->kid("a")->attr("x") == "1" && ok->kids[0]->get("a") == "t");
    }
    {
        const std::unique_ptr<XmlNode> x = xml_parse("<!DOCTYPE r [ <!ENTITY e \"a>b\"> ]><r><a when=\"x > 1\" to='\"/>'>t<![CDATA[ if (a < b && c > d) ]]>u</a><b y=\"/\"/><c>5 &lt; 6</c></r>");
        const XmlNode* const r = x->kids.size() == 1 ? x->kids[0].get() : nullptr;
        check("xml: a > in a quoted value, and in a DOCTYPE", r && r->kids.size() == 3 && r->kid("a")->attr("when") == "x > 1" && r->kid("a")->attr("to") == "\"/>");
        check("xml: a CDATA section is text as it is", r && r->get("a") == "t if (a < b && c > d) u" && r->get("c") == "5 < 6");
        check("xml: a quote or a CDATA section left open", xml_parse("<r><a x=\"1>t</a></r>")->kids.size() == 1 && xml_parse("<r><![CDATA[ a").get() != nullptr);
    }
    // SVD: a register array of 4 billion, in a cluster of 4 billion.
    {
        const std::string svd =
            "<device><name>X</name><peripherals><peripheral><name>P</name><baseAddress>0x40000000</baseAddress><registers>"
            "<cluster><name>C%s</name><dim>4294967295</dim><dimIncrement>4</dimIncrement><addressOffset>0</addressOffset>"
            "<register><name>R%s</name><dim>4294967295</dim><dimIncrement>4</dimIncrement><addressOffset>0</addressOffset><size>32</size></register>"
            "</cluster></registers></peripheral></peripherals></device>";
        Svd s;
        std::string why;
        const bool read = svd_read(svd, &s, &why);
        size_t regs = 0;
        for (const SvdPeripheral& p : s.peripherals) regs += p.registers.size();
        // (Refused, with why, before any of it is expanded: svd.cpp's kMaxDim.)
        check("svd: arrays of billions, refused before they are expanded", !read && why.find("dim") != std::string::npos && regs == 0);
    }
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
