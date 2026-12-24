// Colours in code (src/editor/colourvalue.hpp): found in a line however they
// are written, written again with the way they were written kept, taken from
// form to form, and their contrast.
#include "colourvalue.hpp"

#include <cmath>
#include <cstdio>
#include <string>

using namespace blit;

namespace {

int failures = 0;

void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::fprintf(stderr, "%s:\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failures;
}

std::string hex(const Colour& c) { return colour_text(ColourForm::kHex, c); }

// Each colour of a line: as written, and as hex ("?" after one that only could be a colour).
std::string found(const std::string& line, const char* lang = "") {
    std::string out;
    for (const ColourLit& l : colours_in(line, lang)) out += (out.empty() ? "" : "; ") + line.substr(l.start, l.end - l.start) + "=" + hex(l.colour) + (l.sure ? "" : "?");
    return out;
}

// The first colour of a line written as another one.
std::string put(const std::string& line, const char* to, const char* lang = "") {
    const std::vector<ColourLit> all = colours_in(line, lang);
    if (all.empty()) return "none";
    const ColourLit& l = all.front();
    return line.substr(0, l.start) + colour_rewritten(l, line, colour_typed(to).value()) + line.substr(l.end);
}

std::string ratio(const char* a, const char* b) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", colour_contrast(colour_typed(a).value(), colour_typed(b).value()));
    return buf;
}

void finding() {
    is("hex", found("a: #ff8800; b: #f80; c: #FF880080; d: #f808", "css"), "#ff8800=#ff8800; #f80=#ff8800; #FF880080=#ff880080; #f808=#ff880088");
    is("a file's language by its extension", colour_lang("a/x.CSS") + " " + colour_lang("tri.frag") + " " + colour_lang("a.d/x"), "css glsl ");
    is("hex in a string", found("x = \"#336699\""), "#336699=#336699");
    is("an issue, an anchor, an entity", found("see #123, page#abcdef, &#123456; and #define"), "#123=#112233?");
    is("a comment's word", found("# the #facade of it"), "#facade=#facade?");
    is("numbers, on a line of a colour and not", found("u32 color = 0xFF8800;") + " | " + found("u32 mask = 0xFF8800u;"), "0xFF8800=#ff8800 | 0xFF8800=#ff8800?");
    is("eight digits: alpha first in a number", found("color = 0x80FF8800"), "0x80FF8800=#ff880080");
    is("eight digits: as the line says", found("rgba_color = 0xFF880080") + "; " + found("abgr = 0x800088FF, color"), "0xFF880080=#ff880080; 0x800088FF=#ff880080");
    is("eight digits: QML's", found("color: \"#80ff8800\"", "qml"), "#80ff8800=#ff880080");
    is("a register, too long or short", found("color = 0xFF88, 0xFF8800FF00"), "");
    is("css functions", found("a: rgb(255, 136, 0) rgba(255,136,0,.5) rgb(255 136 0 / 50%) rgb(100% 0% 0%)", "css"),
       "rgb(255, 136, 0)=#ff8800; rgba(255,136,0,.5)=#ff880080; rgb(255 136 0 / 50%)=#ff880080; rgb(100% 0% 0%)=#ff0000");
    is("hsl and hwb", found("a: hsl(32, 100%, 50%) hsl(120deg 100% 25%) hsla(0.5turn 100% 50% / .25) hwb(0 50% 0%) hwb(90 60% 60%)", "css"),
       "hsl(32, 100%, 50%)=#ff8800; hsl(120deg 100% 25%)=#008000; hsla(0.5turn 100% 50% / .25)=#00ffff40; hwb(0 50% 0%)=#ff8080; hwb(90 60% 60%)=#808080");
    is("oklab and oklch", found("a: oklch(0.62796 0.25768 29.234) oklab(62.8% 0.22486 0.12585) oklch(1 0 none)", "css"),
       "oklch(0.62796 0.25768 29.234)=#ff0000; oklab(62.8% 0.22486 0.12585)=#ff0000; oklch(1 0 none)=#ffffff");
    is("not numbers", found("a: rgb(var(--x), 1, 2) rgb(1 2) hsl(calc(1) 2% 3%)", "css"), "");
    is("floats", found("vec3 tint = vec3(1.0, 0.5, 0.0);"), "vec3(1.0, 0.5, 0.0)=#ff8000");
    is("floats of no colour", found("pos = vec3(1.0, 0.5, 0.0);"), "vec3(1.0, 0.5, 0.0)=#ff8000?");
    is("floats past one", found("color = vec3(1.0, 2.5, 0.0);"), "");
    is("floats with suffixes", found("ImVec4 clear_color = {0.2f, 0.4f, .6f, 1.f};"), "{0.2f, 0.4f, .6f, 1.f}=#336699");
    is("a name of its own", found("return glm::vec4(r, 1, 1, 1) + UIColor(red: 1.0, green: 0.5, blue: 0, alpha: 0.5)"), "UIColor(red: 1.0, green: 0.5, blue: 0, alpha: 0.5)=#ff800080");
    is("fields", found("c = {.r = 0.2f, .g = 0.4f, .b = 0.6f}; d = {\"r\": 1, \"g\": 0, \"b\": 0}"), "{.r = 0.2f, .g = 0.4f, .b = 0.6f}=#336699; {\"r\": 1, \"g\": 0, \"b\": 0}=#ff0000");
    is("matlab's", found("plot(x, 'Color', [0.2 0.4 0.6])", "matlab"), "[0.2 0.4 0.6]=#336699");
    is("bytes", found("SDL_Color c{255, 136, 0, 128}; QColor(0,0,255)"), "c{255, 136, 0, 128}=#ff880080; QColor(0,0,255)=#0000ff");
    is("bytes of nothing", found("int a[] = {1, 2, 3}; color(a, {1, 2, 3})"), "{1, 2, 3}=#010203?; {1, 2, 3}=#010203?");
    is("past a byte", found("Color(256, 0, 0) Color(-1, 0, 0) Color(1, 2, 3, 4, 5)"), "");
    is("a shader's rgb", found("rgb(1.0, 0.5, 0.0)"), "rgb(1.0, 0.5, 0.0)=#ff8000");
    is("names", found("color: Red; border: 1px solid tan;", "css") + " | " + found("ax.plot(x, color='tomato')") + " | " + found("s = 'red'"), "Red=#ff0000; tan=#d2b48c | tomato=#ff6347 | ");
    is("names that are not", found(".red { x: y } $red: blue-ish; a:red-x; --c: var(--red);", "css"), "");
    is("a name with a space after its colon only", found("a:hover, red { top: 1 }", "css"), "");
    const std::string line = "x: #123456;";
    is("at a byte", std::string(colour_at(line, 3, "css") ? "y" : "n") + (colour_at(line, 10, "css") ? "y" : "n") + (colour_at(line, 2, "css") ? "y" : "n"), "yyn");
}

void writing() {
    is("hex", put("a: #ff8800;", "#336699", "css"), "a: #336699;");
    is("hex, its case", put("a: #FF8800;", "#aabbcc", "css"), "a: #AABBCC;");
    is("three digits, while they can", put("a: #f80;", "#aabbcc", "css") + put("a: #f80;", "#aabbcd", "css"), "a: #abc;a: #aabbcd;");
    is("an opacity", put("a: #f80;", "#336699cc", "css") + put("a: #ff8800;", "#33669980", "css") + put("a: #ff880080;", "#336699", "css"), "a: #369c;a: #33669980;a: #336699ff;");
    is("a number", put("color = 0xFF8800u;", "#336699") + put("color = 0x80ff8800;", "#336699"), "color = 0x336699u;color = 0xff336699;");
    is("bgra", put("bgra = 0x0088FFFF", "#33669980"), "bgra = 0x99663380");
    is("rgb", put("a: rgb(255, 136, 0);", "#336699", "css") + put("a: rgb(255 136 0 / 50%);", "#33669940", "css"), "a: rgb(51, 102, 153);a: rgb(51 102 153 / 25%);");
    is("rgb, spaced", put("a: rgb( 255,136 , 0 )", "#336699", "css"), "a: rgb( 51,102 , 153 )");
    is("rgb with an opacity it had not", put("a: rgb(255, 136, 0);", "#33669980", "css") + put("a: rgb(255 136 0);", "#33669980", "css"), "a: rgba(51, 102, 153, 0.502);a: rgb(51 102 153 / 0.502);");
    is("percent", put("a: rgb(100% 50% 0%)", "#336699", "css"), "a: rgb(20% 40% 60%)");
    is("hsl", put("a: hsl(32, 100%, 50%);", "#336699", "css") + put("a: hsl(0.5turn 100% 50%);", "#ff0000", "css"), "a: hsl(210, 50%, 40%);a: hsl(0.0turn 100% 50%);");
    is("a gray keeps the hue there", put("a: hsl(32deg 100% 50%);", "#808080", "css"), "a: hsl(32deg 0% 50.2%);");
    is("floats", put("color = vec3(1.0, 0.5, 0.0);", "#336699"), "color = vec3(0.2, 0.4, 0.6);");
    is("floats, finer", put("color = vec3(1.0, 0.5, 0.0);", "#ff8811"), "color = vec3(1.0, 0.533, 0.067);");
    is("floats, their suffix and decimals", put("color = {1.00f, .50f, 0.f, 1.0f};", "#336699"), "color = {0.20f, .40f, 0.6f, 1.0f};");
    is("floats have no opacity to give", put("color = vec3(1.0, 0.5, 0.0);", "#33669980"), "color = vec3(0.2, 0.4, 0.6);");
    is("fields", put("c = {.r = 0.2f, .g = 0.4f, .b = 0.6f}", "#ff8000"), "c = {.r = 1.0f, .g = 0.502f, .b = 0.0f}");
    is("bytes", put("SDL_Color c{255, 136, 0, 128}", "#336699") + put("x color={255, 136, 0, 128}", "#336699"), "SDL_Color c{51, 102, 153, 255}x color={51, 102, 153, 255}");
    is("a name", put("color: tomato;", "#ff0000", "css") + put("color: tomato;", "#ff0001", "css"), "color: red;color: #ff0001;");
    is("the same colour is the same text", put("a: rgba( 255, 136,0 , .50 )", "rgba(255, 136, 0, 0.5)", "css") + put("a: Gray", "#808080", "css"), "a: rgba( 255, 136,0 , .50 )a: Gray");
    // Every form there and back, to the byte.
    for (const char* t : {"#000000", "#ffffff", "#336699", "#ff8800", "#010203", "#fe01fd", "#7f8081", "#12345678"})
        for (const ColourForm f : colour_forms()) {
            const std::string s = colour_text(f, colour_typed(t).value());
            if (f == ColourForm::kName && s.empty()) continue;
            if (f == ColourForm::kNumber && std::string(t).size() == 9) continue;  // (its opacity first)
            const std::string line = "color: " + s;
            const std::vector<ColourLit> all = colours_in(line, "css");
            is(std::string(colour_form_name(f)) + " of " + t + " (" + s + ")", all.empty() ? "none" : hex(all[0].colour), t);
            // ... and through what is written there.
            for (const char* to : {"#336699", "#fedcba"}) {
                const std::string now = put(line, to, "css");
                const std::vector<ColourLit> again = colours_in(now, "css");
                is(line + " made " + to + " (" + now + ")", again.empty() ? "none" : hex(again[0].colour).substr(0, 7), to);
            }
        }
}

void typing() {
    auto typed = [](const char* t) { return colour_typed(t) ? hex(*colour_typed(t)) : std::string("none"); };
    is("typed", typed("ff8800") + " " + typed(" #F80 ") + " " + typed("Tomato") + " " + typed("255, 136, 0") + " " + typed("1.0, 0.5, 0") + " " + typed("hsl(32 100% 50%)") + " " + typed("0xff8800") + " " + typed("vec3(1.0,0.5,0.0)"),
       "#ff8800 #ff8800 #ff6347 #ff8800 #ff8000 #ff8800 #ff8800 #ff8000");
    is("typed, not a colour", typed("") + " " + typed("hello") + " " + typed("12") + " " + typed("#ff88001") + " " + typed("#fff #000"), "none none none none none");
}

void contrast() {
    is("contrast", ratio("#000", "#fff") + " " + ratio("#fff", "#000") + " " + ratio("#777", "#fff") + " " + ratio("#767676", "#fff") + " " + ratio("#f00", "#fff"), "21.00 21.00 4.48 4.54 4.00");
    is("contrast through an opacity", ratio("#00000000", "#fff") + " " + ratio("#00000080", "#fff"), "1.00 4.00");
    is("grades", std::string(contrast_grade(7)) + ", " + contrast_grade(6.99) + ", " + contrast_grade(4.49) + ", " + contrast_grade(2.99), "AAA, AA, AA large, fails");
    const std::string css = "a { color: #111; }\nb {\n  color: #222;\n  background: url(x)\n    #eee;\n  border: 1px solid #333;\n}\nc { background-color: red }";
    auto partner = [&](const char* of) { const auto c = css_partner(css, css.find(of)); return c ? hex(*c) : std::string("none"); };
    is("the other of a rule's two", partner("#111") + " " + partner("#222") + " " + partner("#eee") + " " + partner("#333") + " " + partner("red"), "none #eeeeee #222222 none none");
}

void hue() {
    const Hsv h = colour_hsv(colour_typed("#336699").value());
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.0f %.2f %.2f", h.h, h.s, h.v);
    is("hsv", buf, "210 0.67 0.60");
    for (int i = 0; i < 0x1000000; i += 4099) {
        const Colour c{(i >> 16) / 255.0, ((i >> 8) & 255) / 255.0, (i & 255) / 255.0, 1};
        if (hex(hsv_colour(colour_hsv(c), 1)) != hex(c)) return is("hsv and back", hex(hsv_colour(colour_hsv(c), 1)), hex(c));
    }
}

}  // namespace

int main() {
    finding();
    writing();
    typing();
    contrast();
    hue();
    if (failures) std::fprintf(stderr, "%d failed\n", failures);
    return failures != 0;
}
