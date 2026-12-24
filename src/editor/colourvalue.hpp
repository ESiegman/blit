#pragma once
// Colours in code: the colours a line has, however a language or a library
// writes them (#ff8800, #f80, 0xFF8800, rgb(255 136 0 / 50%), hsl(), hwb(),
// oklab(), oklch(), vec3(1.0, 0.53, 0.0), {255, 136, 0, 255}, a CSS name),
// another colour put in place of one with the way it was written kept (the
// digits, the separators, the suffixes, the order of its bytes), and the
// contrast of two as WCAG 2 has it. Text in, data out: no window, no file.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A colour, sRGB as it is written, each part 0 to 1.
struct Colour {
    double r = 0, g = 0, b = 0, a = 1;
};

enum class ColourForm : u8 { kHex, kNumber, kRgb, kHsl, kHwb, kOklab, kOklch, kFloats, kInts, kName };

// The order of the bytes in eight hex digits (six are always RRGGBB, or
// BBGGRR where the eight would start or end with blue so).
enum class ColourOrder : u8 { kRgba, kArgb, kAbgr, kBgra };
inline constexpr size_t kColourOrders = 4;
const char* colour_order_name(ColourOrder o);

// A colour found in a line.
struct ColourLit {
    // One of its numbers, as written: where (in the line), for which part of
    // the colour (0 to 2, 3 its opacity), its decimals, what follows it.
    struct Part {
        size_t at = 0, end = 0;  // the digits, without the unit or suffix
        u8 channel = 0;
        u8 decimals = 0;
        bool percent = false;
        bool bare_dot = false;  // ".5"
        double unit = 1;        // (what the number is times, in degrees: a turn is 360)
    };
    size_t start = 0, end = 0;  // the whole of it, bytes of the line
    ColourForm form = ColourForm::kHex;
    Colour colour;
    bool sure = false;  // it can only be a colour, or the line says that it is one (else: three numbers that could be)
    // Hex digits:
    size_t digits = 0;  // how many
    bool upper = false;
    ColourOrder order = ColourOrder::kRgba;
    // The others:
    std::vector<Part> parts;
    bool commas = true;      // between the numbers
    bool alpha_255 = false;  // its fourth number goes to 255
    // Whether it says an opacity, or can be made to.
    bool has_alpha() const;
    bool takes_alpha() const { return form != ColourForm::kFloats && form != ColourForm::kInts ? true : has_alpha(); }
};

// The colours of a line, in its order. `lang`: the language it is in, as
// blit names them ("css", "cpp", ...; "" for none).
std::vector<ColourLit> colours_in(std::string_view line, std::string_view lang);
// The one at (or touching) a byte of it.
std::optional<ColourLit> colour_at(std::string_view line, size_t at, std::string_view lang);

// `lit`, found in `line`, written again as another colour in the way it is
// written there: a number that stays the same is left as it is.
std::string colour_rewritten(const ColourLit& lit, std::string_view line, const Colour& c);
// A colour in a form of its own ("" for one the form cannot say: a name
// that no colour of CSS's has).
std::string colour_text(ColourForm form, const Colour& c);
// The forms colour_text() has, in the order they are offered.
const std::vector<ColourForm>& colour_forms();
const char* colour_form_name(ColourForm f);

// Three, four, six or eight hex digits as a colour (nothing else in them).
Colour colour_digits(std::string_view digits, ColourOrder order);

// A colour typed by someone: any of the above, or its hex digits alone.
std::optional<Colour> colour_typed(std::string_view text);
// CSS's name for a colour, as 0xRRGGBB (nothing: no such name).
std::optional<u32> css_colour(std::string_view lower_name);

// Hue in degrees, the rest 0 to 1.
struct Hsv {
    double h = 0, s = 0, v = 0;
};
Hsv colour_hsv(const Colour& c);
Colour hsv_colour(const Hsv& h, double alpha);

// The contrast of a colour on another (seen through, where it is), 1 to 21.
double colour_contrast(const Colour& on_top, const Colour& under);
// What that passes in words: "AAA", "AA", "AA large" (text of 18 points, or
// 14 in bold, and the parts of an interface) or "fails".
const char* contrast_grade(double ratio);
// The other colour of the pair a colour in a style sheet is one of: `color`'s
// background and a background's `color`, in the same braces. `at`: the
// colour's first byte in `text`.
std::optional<Colour> css_partner(std::string_view text, size_t at);
// Whether a language is a style sheet (a name after a colon is a colour).
bool colour_sheet(std::string_view lang);
// The language of a file that nothing else names, by its extension: those
// where a colour reads in its own way (style sheets, shaders, QML, Android's XML).
std::string colour_lang(std::string_view path);

}  // namespace blit
