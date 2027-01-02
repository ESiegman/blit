#include "config.hpp"
#include "strutil.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <variant>

namespace blit {

namespace {


constexpr Rgb hex(u32 v) {
    return {static_cast<float>((v >> 16) & 255) / 255.0f, static_cast<float>((v >> 8) & 255) / 255.0f,
            static_cast<float>(v & 255) / 255.0f};
}

using Syn = std::initializer_list<std::pair<const char*, u32>>;
using Sty = std::initializer_list<std::pair<const char*, const char*>>;

void set_all(ThemeColors& t, Syn list) {
    for (const auto& [name, rgb] : list) t.set_syntax(name, hex(rgb));
}

// Italic and bold, in the words the config file uses.
void style_all(ThemeColors& t, Sty list) {
    for (const auto& [name, words] : list) {
        ThemeColors::Entry e;
        e.capture = name;
        parse_token_style(words, &e);
        t.set_syntax(e);
    }
}

// Rosé Pine (https://rosepinetheme.com). Interface: background is "base",
// text is "text", selection is "highlight med", the cursor is "rose", the
// scroll bar is "muted". Syntax follows the palette's stated roles: pine for
// keywords, foam for types and properties, rose for functions and booleans,
// gold for strings and constants, iris for parameters and preprocessor, love
// for builtin variables, subtle for comments, operators and punctuation.
// Italic and bold as the theme's editor ports have them: italic comments,
// variables, parameters and properties; bold builtins and headings.
// Indent line colours for a theme: each given colour, pulled most of the way
// toward the background so that the lines sit behind the text.
std::vector<Rgb> guide_colours(u32 background, std::initializer_list<u32> colours) {
    const Rgb bg = hex(background);
    std::vector<Rgb> out;
    for (const u32 c : colours) {
        const Rgb x = hex(c);
        constexpr float k = 0.45f;
        out.push_back({bg.r + (x.r - bg.r) * k, bg.g + (x.g - bg.g) * k, bg.b + (x.b - bg.b) * k});
    }
    return out;
}

ThemeColors rose_pine(u32 base, u32 surface, u32 text, u32 highlight_med, u32 highlight_high, u32 muted, u32 subtle,
                      u32 love, u32 gold, u32 rose, u32 pine, u32 foam, u32 iris) {
    ThemeColors t{};
    t.background = hex(base);
    t.foreground = hex(text);
    t.selection = hex(highlight_med);
    t.cursor = hex(rose);
    t.scrollbar = hex(muted);
    // Diagnostics as the palette assigns them: love for errors, gold for
    // warnings, foam for information, iris for hints. Popups sit on
    // "surface" with a "highlight high" outline.
    t.error = hex(love);
    t.warning = hex(gold);
    t.info = hex(foam);
    t.hint = hex(iris);
    t.muted = hex(muted);
    t.accent = hex(rose);
    t.popup = hex(surface);
    t.popup_border = hex(highlight_high);
    t.guides = guide_colours(base, {rose, gold, foam, iris, pine, love});
    t.brackets = {hex(gold), hex(iris), hex(foam)};
    set_all(t, {
        {"comment", subtle}, {"comment.error", love}, {"comment.warning", gold}, {"comment.todo", rose}, {"comment.note", pine},
        {"string", gold}, {"string.escape", pine}, {"string.regexp", iris}, {"string.special.url", iris},
        {"character", gold}, {"number", gold}, {"boolean", rose},
        {"constant", gold}, {"function", rose}, {"constructor", foam},
        {"keyword", pine}, {"keyword.operator", subtle}, {"keyword.storage", foam}, {"keyword.directive", iris},
        {"operator", subtle}, {"punctuation", subtle},
        {"type", foam}, {"attribute", iris}, {"property", foam},
        {"variable", text}, {"variable.builtin", love}, {"variable.parameter", iris}, {"variable.member", foam},
        {"module", text}, {"label", foam},
        {"tag", foam}, {"tag.attribute", iris}, {"tag.delimiter", subtle},
        {"markup.heading", iris}, {"markup.link", iris}, {"markup.raw", foam}, {"markup.list", pine},
        {"markup.quote", subtle}, {"markup.math", foam},
        {"diff.plus", foam}, {"diff.minus", love}, {"diff.delta", rose},
    });
    style_all(t, {
        {"comment", "italic"}, {"variable", "italic"}, {"variable.member", "regular"}, {"variable.builtin", "bold"},
        {"variable.parameter.builtin", "bold"}, {"property", "italic"},
        {"constant.builtin", "bold"}, {"module.builtin", "bold"}, {"type.builtin", "bold"},
        {"attribute.builtin", "bold"}, {"function.builtin", "bold"},
        {"markup.italic", "italic"}, {"markup.strong", "bold"}, {"markup.heading", "bold"},
        {"markup.link.url", "underline"}, {"markup.strikethrough", "strikethrough"},
    });
    return t;
}

void add_builtin_themes(Config& c) {
    auto base = [](u32 bg, u32 fg, u32 sel, u32 cursor, u32 bar, u32 error, u32 warning, u32 info, u32 hint, u32 muted,
                   u32 accent, u32 popup, u32 border) {
        ThemeColors t{};
        t.background = hex(bg);
        t.foreground = hex(fg);
        t.selection = hex(sel);
        t.cursor = hex(cursor);
        t.scrollbar = hex(bar);
        t.error = hex(error);
        t.warning = hex(warning);
        t.info = hex(info);
        t.hint = hex(hint);
        t.muted = hex(muted);
        t.accent = hex(accent);
        t.popup = hex(popup);
        t.popup_border = hex(border);
        return t;
    };
    //                          background foreground selection cursor  scrollbar error     warning   info      hint      muted     accent    popup     border
    c.themes["blit-dark"] = base(0x1c1d21, 0xdbdedb, 0x304f80, 0xffffff, 0x7b7e86, 0xe06c75, 0xe5c07b, 0x61afef, 0x56b6c2, 0x7f848e, 0x61afef, 0x26282e, 0x41444d);
    set_all(c.themes["blit-dark"], {
        {"comment", 0x7f848e}, {"string", 0x98c379}, {"string.escape", 0x56b6c2}, {"string.regexp", 0x56b6c2},
        {"character", 0x98c379}, {"number", 0xd19a66}, {"boolean", 0xd19a66}, {"constant", 0xd19a66},
        {"function", 0x61afef}, {"constructor", 0xe5c07b}, {"keyword", 0xc678dd}, {"keyword.operator", 0xc678dd},
        {"operator", 0x9aa2b1}, {"punctuation", 0x9aa2b1}, {"type", 0xe5c07b}, {"attribute", 0xd19a66},
        {"property", 0xe06c75}, {"variable.builtin", 0xe06c75}, {"variable.member", 0xe06c75},
        {"module", 0xe5c07b}, {"label", 0xe06c75}, {"tag", 0xe06c75}, {"tag.attribute", 0xd19a66},
        {"tag.delimiter", 0x9aa2b1}, {"markup.heading", 0xe06c75}, {"markup.link", 0x61afef}, {"markup.raw", 0x98c379},
        {"markup.list", 0xc678dd}, {"markup.quote", 0x7f848e}, {"diff.plus", 0x98c379}, {"diff.minus", 0xe06c75},
        {"diff.delta", 0xe5c07b},
    });
    c.themes["blit-dark"].guides = guide_colours(0x1c1d21, {0x61afef, 0xe5c07b, 0x98c379, 0xc678dd, 0xe06c75, 0x56b6c2});
    c.themes["blit-dark"].brackets = {hex(0xe5c07b), hex(0xc678dd), hex(0x61afef)};
    const Sty plain_styles = {{"comment", "italic"}, {"markup.italic", "italic"}, {"markup.strong", "bold"},
                              {"markup.heading", "bold"}, {"markup.link.url", "underline"}, {"markup.strikethrough", "strikethrough"}};
    style_all(c.themes["blit-dark"], plain_styles);
    c.themes["blit-light"] = base(0xffffff, 0x1a1a1c, 0xb3d4ff, 0x000000, 0x9a9aa0, 0xca3c2c, 0xa87b00, 0x325cc0, 0x0184bc, 0x75777e, 0x325cc0, 0xf3f3f5, 0xcfd0d6);
    set_all(c.themes["blit-light"], {
        {"comment", 0x75777e}, {"string", 0x448c27}, {"string.escape", 0x0184bc}, {"string.regexp", 0x0184bc},
        {"character", 0x448c27}, {"number", 0x986801}, {"boolean", 0x986801}, {"constant", 0x986801},
        {"function", 0x325cc0}, {"constructor", 0xa87b00}, {"keyword", 0xa626a4}, {"keyword.operator", 0xa626a4},
        {"operator", 0x5c5f69}, {"punctuation", 0x5c5f69}, {"type", 0xa87b00}, {"attribute", 0x986801},
        {"property", 0xca3c2c}, {"variable.builtin", 0xca3c2c}, {"variable.member", 0xca3c2c},
        {"module", 0xa87b00}, {"label", 0xca3c2c}, {"tag", 0xca3c2c}, {"tag.attribute", 0x986801},
        {"tag.delimiter", 0x5c5f69}, {"markup.heading", 0xca3c2c}, {"markup.link", 0x325cc0}, {"markup.raw", 0x448c27},
        {"markup.list", 0xa626a4}, {"markup.quote", 0x75777e}, {"diff.plus", 0x448c27}, {"diff.minus", 0xca3c2c},
        {"diff.delta", 0xa87b00},
    });
    c.themes["blit-light"].guides = guide_colours(0xffffff, {0x325cc0, 0xa87b00, 0x448c27, 0xa626a4, 0xca3c2c, 0x0184bc});
    c.themes["blit-light"].brackets = {hex(0xa87b00), hex(0xa626a4), hex(0x325cc0)};
    style_all(c.themes["blit-light"], plain_styles);
    // High contrast, dark and light: the text and the chrome at 7:1 or more
    // against the ground (WCAG's AAA), no faint greys (comments are a
    // light grey and italic, not a dim one), a yellow cursor, the outlines
    // of boxes in the text's own colour.
    //                                       background foreground selection cursor  scrollbar error     warning   info      hint      muted     accent    popup     border
    c.themes["high-contrast-dark"] = base(0x000000, 0xffffff, 0x1d4f9e, 0xffff00, 0xd0d0d0, 0xff8080, 0xffd700, 0x7cc4ff, 0x66e0e0, 0xd0d0d0, 0x7cc4ff, 0x0a0a0a, 0xffffff);
    set_all(c.themes["high-contrast-dark"], {
        {"comment", 0xd0d0d0}, {"string", 0x9cff9c}, {"string.escape", 0x66e0e0}, {"string.regexp", 0x66e0e0},
        {"character", 0x9cff9c}, {"number", 0xffc070}, {"boolean", 0xffc070}, {"constant", 0xffc070},
        {"function", 0x7cc4ff}, {"constructor", 0xffe066}, {"keyword", 0xffa0ff}, {"keyword.operator", 0xffa0ff},
        {"operator", 0xffffff}, {"punctuation", 0xffffff}, {"type", 0xffe066}, {"attribute", 0xffc070},
        {"property", 0xffb0b0}, {"variable.builtin", 0xffb0b0}, {"variable.member", 0xffb0b0},
        {"module", 0xffe066}, {"label", 0xffb0b0}, {"tag", 0xffb0b0}, {"tag.attribute", 0xffc070},
        {"tag.delimiter", 0xffffff}, {"markup.heading", 0xffe066}, {"markup.link", 0x7cc4ff}, {"markup.raw", 0x9cff9c},
        {"markup.list", 0xffa0ff}, {"markup.quote", 0xd0d0d0}, {"diff.plus", 0x9cff9c}, {"diff.minus", 0xff8080},
        {"diff.delta", 0xffd700},
    });
    c.themes["high-contrast-dark"].guides = guide_colours(0x000000, {0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff, 0xffffff});
    c.themes["high-contrast-dark"].brackets = {hex(0xffe066), hex(0xffa0ff), hex(0x7cc4ff)};
    style_all(c.themes["high-contrast-dark"], plain_styles);
    c.themes["high-contrast-light"] = base(0xffffff, 0x000000, 0xa8c8ff, 0x000000, 0x404040, 0xa00000, 0x6b4a00, 0x003c9e, 0x005a5a, 0x3a3a3a, 0x003c9e, 0xf4f4f4, 0x000000);
    set_all(c.themes["high-contrast-light"], {
        {"comment", 0x3a3a3a}, {"string", 0x005c00}, {"string.escape", 0x005a5a}, {"string.regexp", 0x005a5a},
        {"character", 0x005c00}, {"number", 0x7a3d00}, {"boolean", 0x7a3d00}, {"constant", 0x7a3d00},
        {"function", 0x003c9e}, {"constructor", 0x5c4300}, {"keyword", 0x7a007a}, {"keyword.operator", 0x7a007a},
        {"operator", 0x000000}, {"punctuation", 0x000000}, {"type", 0x5c4300}, {"attribute", 0x7a3d00},
        {"property", 0x8a0000}, {"variable.builtin", 0x8a0000}, {"variable.member", 0x8a0000},
        {"module", 0x5c4300}, {"label", 0x8a0000}, {"tag", 0x8a0000}, {"tag.attribute", 0x7a3d00},
        {"tag.delimiter", 0x000000}, {"markup.heading", 0x8a0000}, {"markup.link", 0x003c9e}, {"markup.raw", 0x005c00},
        {"markup.list", 0x7a007a}, {"markup.quote", 0x3a3a3a}, {"diff.plus", 0x005c00}, {"diff.minus", 0xa00000},
        {"diff.delta", 0x6b4a00},
    });
    c.themes["high-contrast-light"].guides = guide_colours(0xffffff, {0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000});
    c.themes["high-contrast-light"].brackets = {hex(0x5c4300), hex(0x7a007a), hex(0x003c9e)};
    style_all(c.themes["high-contrast-light"], plain_styles);
    // Graphite and Paper (to pick, not the defaults). A warm graphite ground (or a paper
    // one) and its ink, the chrome a step off it, hairlines rather than
    // panels of grey; one signal colour, sodium, kept for state (a build
    // running or failed, a board connected, the caret's place); syntax set
    // by weight first (keywords in the ink, bold) and a few earthy hues
    // (brass functions, clay strings, verdigris types, slate numbers), so
    // that code reads like a drawing, not a fruit bowl.
    //                               background foreground selection cursor  scrollbar error     warning   info      hint      muted     accent    popup     border
    c.themes["graphite"] = base(0x1a1917, 0xd6d0c2, 0x3a362f, 0xf2a65a, 0x57534b, 0xe0604a, 0xd9a441, 0x8fb3c0, 0x8fb8a3, 0x868073, 0xf08c3c, 0x211f1c, 0x34312c);
    set_all(c.themes["graphite"], {
        {"comment", 0x7d776b}, {"string", 0xd49a74}, {"string.escape", 0xe3b98f}, {"string.regexp", 0xe3b98f},
        {"character", 0xd49a74}, {"number", 0x9dbcc6}, {"boolean", 0x9dbcc6}, {"constant", 0x9dbcc6},
        {"function", 0xe2c486}, {"function.call", 0xd9c08e}, {"constructor", 0xe2c486}, {"keyword", 0xeee8da}, {"keyword.operator", 0xeee8da},
        {"keyword.directive", 0xb9a37a}, {"operator", 0xa59e90}, {"punctuation", 0x8f897c}, {"type", 0x93bfa5}, {"type.builtin", 0x93bfa5},
        {"attribute", 0xb9a37a}, {"property", 0xcbc3b2}, {"variable.builtin", 0xeee8da}, {"variable.member", 0xcbc3b2},
        {"variable.parameter", 0xd6d0c2}, {"module", 0xcbc3b2}, {"label", 0xe2c486}, {"tag", 0xe2c486}, {"tag.attribute", 0xb9a37a},
        {"tag.delimiter", 0x8f897c}, {"markup.heading", 0xeee8da}, {"markup.link", 0x9dbcc6}, {"markup.raw", 0xd49a74},
        {"markup.list", 0xf08c3c}, {"markup.quote", 0x7d776b}, {"diff.plus", 0x93bfa5}, {"diff.minus", 0xe0604a}, {"diff.delta", 0xd9a441},
    });
    c.themes["graphite"].guides = guide_colours(0x1a1917, {0x46423b, 0x46423b, 0x46423b, 0x46423b, 0x46423b, 0x46423b});
    c.themes["graphite"].brackets = {};
    const Sty ink_styles = {{"comment", "italic"}, {"keyword", "bold"}, {"keyword.operator", "bold"}, {"variable.builtin", "bold"}, {"markup.italic", "italic"},
                            {"markup.strong", "bold"}, {"markup.heading", "bold"}, {"markup.link.url", "underline"}, {"markup.strikethrough", "strikethrough"}};
    style_all(c.themes["graphite"], ink_styles);
    c.themes["paper"] = base(0xf6f3ec, 0x25231f, 0xe0d8c6, 0xc4561a, 0xb3ac9e, 0xb8382a, 0x9a6a00, 0x2f6577, 0x2f6b5c, 0x746e62, 0xc4561a, 0xece8de, 0xd8d1c3);
    set_all(c.themes["paper"], {
        {"comment", 0x8a8476}, {"string", 0x9c4a22}, {"string.escape", 0x7a3a18}, {"string.regexp", 0x7a3a18},
        {"character", 0x9c4a22}, {"number", 0x2f6577}, {"boolean", 0x2f6577}, {"constant", 0x2f6577},
        {"function", 0x7c5300}, {"function.call", 0x7c5300}, {"constructor", 0x7c5300}, {"keyword", 0x1b1a16}, {"keyword.operator", 0x1b1a16},
        {"keyword.directive", 0x76653e}, {"operator", 0x55514a}, {"punctuation", 0x6b665c}, {"type", 0x2f6b5c}, {"type.builtin", 0x2f6b5c},
        {"attribute", 0x76653e}, {"property", 0x4a463d}, {"variable.builtin", 0x1b1a16}, {"variable.member", 0x4a463d},
        {"module", 0x4a463d}, {"label", 0x7c5300}, {"tag", 0x7c5300}, {"tag.attribute", 0x76653e}, {"tag.delimiter", 0x6b665c},
        {"markup.heading", 0x1b1a16}, {"markup.link", 0x2f6577}, {"markup.raw", 0x9c4a22}, {"markup.list", 0xc4561a},
        {"markup.quote", 0x8a8476}, {"diff.plus", 0x2f6b5c}, {"diff.minus", 0xb8382a}, {"diff.delta", 0x9a6a00},
    });
    c.themes["paper"].guides = guide_colours(0xf6f3ec, {0xdcd5c7, 0xdcd5c7, 0xdcd5c7, 0xdcd5c7, 0xdcd5c7, 0xdcd5c7});
    c.themes["paper"].brackets = {};
    style_all(c.themes["paper"], ink_styles);
    //                                  base      surface   text      hl med    hl high   muted     subtle    love      gold      rose      pine      foam      iris
    c.themes["rose-pine"] = rose_pine(0x191724, 0x1f1d2e, 0xe0def4, 0x403d52, 0x524f67, 0x6e6a86, 0x908caa, 0xeb6f92, 0xf6c177, 0xebbcba, 0x31748f, 0x9ccfd8, 0xc4a7e7);
    c.themes["rose-pine-moon"] = rose_pine(0x232136, 0x2a273f, 0xe0def4, 0x44415a, 0x56526e, 0x6e6a86, 0x908caa, 0xeb6f92, 0xf6c177, 0xea9a97, 0x3e8fb0, 0x9ccfd8, 0xc4a7e7);
    c.themes["rose-pine-dawn"] = rose_pine(0xfaf4ed, 0xfffaf3, 0x575279, 0xdfdad9, 0xcecacd, 0x9893a5, 0x797593, 0xb4637a, 0xea9d34, 0xd7827e, 0x286983, 0x56949f, 0x907aa9);
    // (Dawn's muted is 2.7:1 on its base: secondary text, line numbers and
    // the status bar take the palette's next step, subtle, 4:1.)
    c.themes["rose-pine-dawn"].muted = hex(0x797593);
}

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// Reads one quoted string from the front of s and removes it from s.
bool take_string(std::string_view& s, std::string* out) {
    s = trim(s);
    if (s.empty() || (s[0] != '"' && s[0] != '\'')) return false;
    const char quote = s[0];
    out->clear();
    for (size_t i = 1; i < s.size(); ++i) {
        const char c = s[i];
        if (c == quote) {
            s.remove_prefix(i + 1);
            return true;
        }
        if (c == '\\' && quote == '"' && i + 1 < s.size()) {
            const char e = s[++i];
            *out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
        } else {
            *out += c;
        }
    }
    return false;  // no closing quote
}

bool as_string(std::string_view v, std::string* out) {
    return take_string(v, out) && trim(v).empty();
}

bool as_number(std::string_view v, double* out) {
    const std::string s(trim(v));
    if (s.empty()) return false;
    char* end = nullptr;
    *out = std::strtod(s.c_str(), &end);
    return end && *end == '\0' && !std::isnan(*out);  // (0/0 in an init.lua: no number, and in no range)
}

bool as_bool(std::string_view v, bool* out) {
    v = trim(v);
    if (v == "true") *out = true;
    else if (v == "false") *out = false;
    else return false;
    return true;
}

bool as_string_array(std::string_view v, std::vector<std::string>* out) {
    v = trim(v);
    if (v.size() < 2 || v.front() != '[' || v.back() != ']') return false;
    v = trim(v.substr(1, v.size() - 2));
    out->clear();
    while (!v.empty()) {
        std::string item;
        if (!take_string(v, &item)) return false;
        out->push_back(std::move(item));
        v = trim(v);
        if (v.empty()) break;
        if (v.front() != ',') return false;
        v = trim(v.substr(1));
    }
    return true;
}

// One setting at a time (see make_config() and config_set()): its key, its
// value as a literal ("14", "\"text\"", "true", "[\"a\", \"b\"]"), and
// where it was made, for the warning if it is wrong.
// The words a setting can be, for one of a few: the settings screen offers
// them (config_choices), and nothing else is taken. `on` and `off` are what
// true and false stand for, where they are taken too; `also` is one more
// that is taken as it is written, and not offered.
struct Choice {
    const char* words[6];
    const char *on = nullptr, *off = nullptr;
    const char* also = nullptr;
    constexpr std::span<const char* const> all() const {
        size_t n = 0;
        while (n < std::size(words) && words[n]) ++n;
        return {words, n};
    }
};
constexpr Choice kAutoOnOff{{"auto", "on", "off"}, "on", "off"};
constexpr Choice kClipboards{{"unnamedplus", "unnamed", "unnamed,unnamedplus", ""}, nullptr, nullptr, "unnamedplus,unnamed"};
constexpr Choice kAutosaves{{"off", "focus", "pause"}};
constexpr Choice kMotion{{"system", "on", "off"}, "on", "off"};
constexpr Choice kGpus{{"auto", "integrated", "discrete"}};
constexpr Choice kPolls{{"network", "always", "never"}};
constexpr Choice kDocstrings{{"google", "numpy", "sphinx"}};
constexpr Choice kForges{{"auto", "github", "gitlab", "gitea", "bitbucket", "sourcehut"}};  // (git.forges.HOST: all but the first)
constexpr Choice kWarmBuilds{{"auto", "always", "never"}};
constexpr Choice kLints{{"auto", "verilator", "verible", "none"}};
constexpr Choice kDrivers{{"design", "text"}};
constexpr Choice kSimulators{{"auto", "icarus", "verilator", "xsim", "ghdl", "nvc"}};
constexpr Choice kCitations{{"numbers", "author-year"}};
constexpr Choice kPapers{{"letter", "a4"}};
constexpr Choice kLineEnds{{"cr", "lf", "crlf"}};
constexpr Choice kOsc52{{"allow", "ask", "off"}, "allow", "off"};
constexpr Choice kChannels{{"stable", "preview"}};

// "a", "b" or "c".
std::string one_of(std::span<const char* const> words) {
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) out += (i == 0 ? "\"" : i + 1 == words.size() ? " or \"" : ", \"") + std::string(words[i]) + "\"";
    return out;
}

// The settings that have one value (a switch, a number in a range, a text,
// one of a few words, a list of texts), each once, here: the row both sets
// it (Parser::set, which checks it) and reads it (config_get, config_keys),
// and has the words the settings screen offers (config_choices). A new one
// is a row here, with what it does in settingdocs.cpp (init.example.lua and
// the settings screen are made from that) and its field in config.hpp.
// Parser::set has by hand only what is not one value: a table by name
// (remote.hosts.NAME, themes.NAME), or a setting that sets two (theme).
enum Adds : u8 { kAdds };  // a list that each setting of it adds to: the project file's to the user's
struct Plain {
    const char* key;
    std::variant<bool Config::*, float Config::*, double Config::*, int Config::*, u32 Config::*, std::string Config::*, std::vector<std::string> Config::*> member;
    double lo = 0, hi = 0;           // (a number's range)
    const Choice* choice = nullptr;  // (a text that is one of a few)
    const char* should = nullptr;    // what it should be, in words (a list's; a number's where its range does not say it all)
    bool adds = false;

    constexpr Plain(const char* k, bool Config::*m) : key(k), member(m) {}
    template <typename T>
    constexpr Plain(const char* k, T Config::*m, double least, double most, const char* words = nullptr) : key(k), member(m), lo(least), hi(most), should(words) {}
    constexpr Plain(const char* k, std::string Config::*m) : key(k), member(m) {}
    constexpr Plain(const char* k, std::string Config::*m, const Choice& c) : key(k), member(m), choice(&c) {}
    constexpr Plain(const char* k, std::vector<std::string> Config::*m, const char* words) : key(k), member(m), should(words) {}
    constexpr Plain(const char* k, std::vector<std::string> Config::*m, Adds, const char* words) : key(k), member(m), should(words), adds(true) {}
};
const Plain kPlain[] = {
    {"font.ligatures", &Config::ligatures},
    {"font.size", &Config::font_size, 4, 200},
    {"font.line_height", &Config::line_height, 0.5, 4},
    {"font.family", &Config::font_family},
    {"font.style", &Config::font_style},
    {"font.features", &Config::font_features, "a list like [\"ss01\", \"zero\"]"},
    {"font.contrast", &Config::font_contrast, 0, 2},
    {"theme.dark", &Config::theme_dark},
    {"theme.light", &Config::theme_light},
    {"editor.colour_swatches", &Config::colour_swatches},
    {"editor.likeliest_first", &Config::likeliest_first},
    {"editor.tab_width", &Config::tab_width, 1, 32},
    {"editor.indent_width", &Config::indent_width, 0, 32},
    {"editor.scrolloff", &Config::scrolloff, 0, 999},
    {"editor.ruler", &Config::ruler, 0, 999},
    {"editor.clipboard_history", &Config::clipboard_history, 0, 1000},
    {"editor.large_file_mb", &Config::large_file_mb, 0, 2047},
    {"editor.long_line", &Config::long_line, 0, 1u << 30},
    {"editor.autosave_ms", &Config::autosave_ms, 100, 600'000},
    {"editor.leader", &Config::leader},
    {"editor.undo_levels", &Config::undo_levels, 1, 1'000'000},
    {"editor.clipboard", &Config::clipboard, kClipboards},
    {"editor.ignore_case", &Config::ignore_case},
    {"editor.smart_case", &Config::smart_case},
    {"editor.whitespace", &Config::whitespace},
    {"editor.redact_secrets", &Config::redact_secrets},
    {"editor.line_numbers", &Config::line_numbers},
    {"editor.relative_numbers", &Config::relative_numbers},
    {"editor.indent_guides", &Config::indent_guides},
    {"editor.tab_bar", &Config::tab_bar},
    {"editor.toolbar", &Config::toolbar},
    {"editor.status_bar", &Config::status_bar},
    {"editor.quiet_progress", &Config::quiet_progress},
    {"editor.quiet_gutter", &Config::quiet_gutter},
    {"editor.start_screen", &Config::start_screen},
    {"editor.breadcrumbs", &Config::breadcrumbs},
    {"editor.sticky_scroll", &Config::sticky_scroll},
    {"editor.close_pairs", &Config::close_pairs},
    {"editor.restore", &Config::restore},
    {"editor.local_history", &Config::local_history},
    {"editor.persistent_undo", &Config::persistent_undo},
    {"editor.paste_reindent", &Config::paste_reindent},
    {"editor.paste_strip_prompts", &Config::paste_strip_prompts},
    {"editor.trim_trailing", &Config::trim_trailing},
    {"editor.trim_whole_file", &Config::trim_whole_file},
    {"editor.primary_selection", &Config::primary_selection},
    {"editor.keep_scratch", &Config::keep_scratch},
    {"editor.minimap", &Config::minimap},
    {"editor.spell_check", &Config::spell},
    {"editor.spell_language", &Config::spell_language},
    {"editor.soft_wrap", &Config::soft_wrap},
    {"editor.autosave", &Config::autosave, kAutosaves},
    {"editor.soft_wrap_languages", &Config::soft_wrap_languages, "a list like [\"markdown\", \"text\"]"},
    {"editor.modal", &Config::modal},
    {"editor.word_completion", &Config::word_completion},
    {"editor.postfix_completion", &Config::postfix_completion},
    {"editor.final_newline", &Config::final_newline},
    {"scroll.lines", &Config::scroll_lines, 0.1, 100},
    {"scroll.ease_ms", &Config::scroll_ease_ms, 0, 2000},
    {"scroll.momentum", &Config::scroll_momentum},
    {"look.colour_blind", &Config::look_colour_blind},
    {"look.jump_pulse", &Config::look_jump_pulse},
    {"look.presentation_keys", &Config::presentation_keys},
    {"look.presentation_quiet", &Config::presentation_quiet},
    {"look.rounding", &Config::look_rounding, 0, 16},
    {"look.cursor_glide_ms", &Config::look_cursor_glide_ms, 0, 1000},
    {"look.dim_inactive", &Config::look_dim_inactive, 0, 0.6},
    {"look.presentation_size", &Config::presentation_size, 0, 96, "a size from 6 to 96, or 0"},
    {"look.ui_scale", &Config::ui_scale, 0.75, 2.5, "a number from 0.75 to 2.5 (1 is the usual size)"},
    {"look.shadows", &Config::look_shadows},
    {"look.animations", &Config::look_animations},
    {"look.reduce_motion", &Config::reduce_motion, kMotion},
    {"window.width", &Config::window_width, 200, 16000},
    {"window.height", &Config::window_height, 100, 16000},
    {"window.gpu", &Config::window_gpu, kGpus},
    {"panel.open", &Config::panel_open},
    {"panel.reveal", &Config::panel_reveal},
    {"panel.width", &Config::panel_width, 12, 200},
    {"panel.watch", &Config::watch},
    {"panel.watch_poll", &Config::watch_poll, kPolls},
    {"layout.debug", &Config::layout_debug},
    {"keys.timeout_ms", &Config::key_timeout_ms, 0, 60000},
    {"keys.leader", &Config::key_leader},
    {"search.vendor_read_only", &Config::vendor_read_only},
    {"search.preview", &Config::search_preview},
    {"search.ignore", &Config::search_ignore, "a list like [\"*.log\", \"/dist/\"]"},
    {"search.gitignore", &Config::search_gitignore},
    {"search.hidden", &Config::search_hidden},
    {"search.vendor", &Config::vendor_globs, "a list like [\"third_party/\", \"*.pb.cc\"]"},
    {"files.native_dialogs", &Config::native_dialogs},
    {"paths.auto", &Config::path_auto},
    {"project.state_in_repo", &Config::state_in_repo},
    {"trust.projects", &Config::trust_projects},
    {"history.commands", &Config::history_commands},
    {"history.answers", &Config::history_answers},
    {"syntax.enabled", &Config::syntax},
    {"syntax.auto_install", &Config::syntax_auto_install},
    {"syntax.max_file_mb", &Config::syntax_max_mb, 0, 2047},
    {"syntax.parser_dirs", &Config::parser_dirs, "a list of folders"},
    {"syntax.query_dirs", &Config::query_dirs, "a list of folders"},
    {"syntax.install", &Config::syntax_install, "a list like [\"cpp\", \"python\"]"},
    {"syntax.italic", &Config::syntax_italic},
    {"syntax.bold", &Config::syntax_bold},
    {"syntax.bracket_colors", &Config::syntax_brackets},
    {"lsp.max_file_mb", &Config::lsp_max_mb, 0, 2047},
    {"lsp.hover_ms", &Config::lsp_hover_ms, 0, 10000},
    {"lsp.enabled", &Config::lsp},
    {"lsp.completion", &Config::lsp_completion},
    {"lsp.inline_diagnostics", &Config::lsp_inline},
    {"lsp.format_on_save", &Config::lsp_format_on_save},
    {"lsp.inlay_hints", &Config::lsp_inlay_hints},
    {"lsp.semantic_colors", &Config::lsp_semantic},
    {"lsp.highlight_uses", &Config::lsp_uses},
    {"lsp.reference_counts", &Config::lsp_ref_counts},
    {"lsp.code_lenses", &Config::lsp_code_lenses},
    {"lsp.signature_marks", &Config::lsp_signatures},
    {"lsp.code_actions_on_save", &Config::lsp_actions_on_save, "a list like {\"source.organizeImports\", \"source.fixAll\"}"},
    {"format.on_save", &Config::format_on_save},
    {"format.changed_lines", &Config::format_changed_lines},
    {"docstring.style", &Config::docstring_style, kDocstrings},
    {"git.enabled", &Config::git},
    {"git.working_set", &Config::working_set},
    {"git.change_coupling", &Config::change_coupling},
    {"git.recount_patches", &Config::recount_patches},
    {"git.secret_scan", &Config::secret_scan},
    {"git.config_status", &Config::config_status},
    {"git.blame_ignore_revs", &Config::git_blame_ignore_revs},
    {"git.forge", &Config::git_forge, kForges},
    {"commands.verification", &Config::cmd_verification, kAutoOnOff},
    {"commands.instruments", &Config::cmd_instruments, kAutoOnOff},
    {"commands.share", &Config::cmd_share, kAutoOnOff},
    {"commands.architecture", &Config::cmd_architecture, kAutoOnOff},
    {"commands.eda", &Config::cmd_eda, kAutoOnOff},
    {"commands.analysis", &Config::cmd_analysis, kAutoOnOff},
    {"commands.fpga", &Config::cmd_fpga, kAutoOnOff},
    {"commands.hdl", &Config::cmd_hdl, kAutoOnOff},
    {"commands.mcu", &Config::cmd_mcu, kAutoOnOff},
    {"commands.esp32", &Config::cmd_esp, kAutoOnOff},
    {"commands.stm32", &Config::cmd_stm, kAutoOnOff},
    {"commands.gpu", &Config::cmd_gpu, kAutoOnOff},
    {"commands.matlab", &Config::cmd_matlab, kAutoOnOff},
    {"bench.warmup", &Config::bench_warmup, 0, 1000},
    {"bench.runs", &Config::bench_runs, 5, 10000},
    {"bench.seconds", &Config::bench_seconds, 0, 3600},
    {"build.provenance", &Config::provenance},
    {"build.kept_mb", &Config::kept_mb, 0, 1 << 24},
    {"build.results_mb", &Config::results_mb, 0, 1 << 24},
    {"build.notify", &Config::build_notify},
    {"build.region_warn", &Config::region_warn, 0, 100},
    {"check.rules", &Config::check_rules, kAdds, "a list like [\"~/src/semgrep-rules/c\"]"},
    {"compiler.builds", &Config::compiler_builds, kAdds, "a list like [\"~/build/llvm\"]"},
    {"crash.reports", &Config::crash_reports},
    {"debug.inline_values", &Config::debug_inline_values},
    {"debug.registers", &Config::debug_registers},
    {"debug.debuginfod", &Config::debug_debuginfod},
    {"debug.precision_path", &Config::debug_precision_path},
    {"debug.bundle_leave_out", &Config::debug_bundle_leave_out, "a list like [\"projectname\"]"},
    {"devices.machines", &Config::devices_machines, "a list like [\"labpc\"]"},
    {"diag.slow_ms", &Config::slow_ms, 1, 60000},
    {"docs.devdocs", &Config::docs_devdocs},
    {"docs.packs", &Config::docs_packs},
    {"docs.hosts", &Config::docs_hosts, "a list like [\"docs.example.com\"]"},
    {"docs.search_without", &Config::docs_search_without, "a list like [\"notes\", \"man pages\"]"},
    {"docs.pdfs", &Config::docs_pdfs, kAdds, "a list like [\"~/Documents/Datasheets\"]"},
    {"docs.sphinx", &Config::docs_sphinx, "a list like [\"mypkg=https://mypkg.readthedocs.io/en/latest/\"]"},
    {"farm.coordinator", &Config::farm_coordinator},
    {"farm.lease_minutes", &Config::farm_lease_minutes, 1, 100'000},
    {"flash.dump_look", &Config::flash_dump_look},
    {"flash.rated_erases", &Config::flash_rated_erases, 100, 10'000'000},
    {"fpga.warm_build", &Config::fpga_warm_build, kWarmBuilds},
    {"gpu.status", &Config::gpu_status},
    {"gpu.arch", &Config::gpu_arch},
    {"gpu.scabbard_path", &Config::gpu_scabbard_path},
    {"hdl.checks", &Config::hdl_checks},
    {"hdl.signal_notes", &Config::hdl_signal_notes},
    {"hdl.filelist", &Config::hdl_filelist},
    {"hdl.lint", &Config::hdl_lint, kLints},
    {"hdl.drivers", &Config::hdl_drivers, kDrivers},
    {"hdl.simulator", &Config::hdl_simulator, kSimulators},
    {"markdown.web_pictures", &Config::markdown_web_pictures},
    {"markdown.pdf_font", &Config::markdown_pdf_font},
    {"markdown.citation_style", &Config::markdown_citation_style, kCitations},
    {"markdown.paper", &Config::markdown_paper, kPapers},
    {"matlab.checks", &Config::matlab_checks},
    {"matlab.checkcode", &Config::matlab_checkcode},
    {"matlab.session", &Config::matlab_session},
    {"matlab.release", &Config::matlab_release},
    {"notebook.keep_kernels", &Config::notebook_keep_kernels},
    {"notebook.reactive", &Config::notebook_reactive},
    {"notebook.show_costs", &Config::notebook_show_costs},
    {"notebook.keep_idle", &Config::notebook_keep_idle, 0, 8760},
    {"notes.live", &Config::notes_live},
    {"notes.new_cards", &Config::notes_new_cards, 0, 10000},
    {"notes.folder", &Config::notes_folder},
    {"notify.job_seconds", &Config::notify_job_seconds, 0, 86400},
    {"notify.muted", &Config::notify_muted, "a list of kinds like [\"build\", \"git\"]"},
    {"perf.hud", &Config::perf_hud},
    {"perf.cache_line", &Config::perf_cache_line, 0, 4096},
    {"pins.max", &Config::pins_max, 1, 99},
    {"pipeline.reads", &Config::pipeline_reads, kAdds, "a list like [\"kubectl\", \"mytool\"]"},
    {"python.plots", &Config::python_plots},
    {"python.activate", &Config::python_activate},
    {"python.autoreload", &Config::python_autoreload},
    {"python.strip_outputs", &Config::python_strip_outputs},
    {"python.interpreter", &Config::python_interpreter},
    {"python.pytest_args", &Config::python_pytest_args},
    {"python.kernel_wrap", &Config::python_kernel_wrap, "a list like [\"srun\", \"--pty\"]"},
    {"remote.remember_passwords", &Config::remember_passwords},
    {"remote.ports_detect", &Config::ports_detect},
    {"remote.host_colors", &Config::host_colors},
    {"remote.agent_idle", &Config::agent_idle, 1, 1440},
    {"remote.askpass_timeout", &Config::askpass_timeout, 1, 3600},
    {"remote.poll", &Config::remote_poll, 1, 600},
    {"remote.agent_keep", &Config::agent_keep, 1, 720},
    {"remote.askpass", &Config::askpass},
    {"remote.askpass_terminals", &Config::askpass_terminals},
    {"rtt.line_end", &Config::rtt_line_end, kLineEnds},
    {"script.timeout_ms", &Config::script_timeout_ms, 100, 600000},
    {"script.input_timeout_ms", &Config::script_input_timeout_ms, 10, 600000},
    {"script.memory_mb", &Config::script_memory_mb, 16, 16384},
    {"script.storage_mb", &Config::script_storage_mb, 1, 16384},
    {"script.hardware_arm_minutes", &Config::script_hardware_arm_minutes, 1, 1440},
    {"serial.baud", &Config::serial_baud, 50, 20'000'000},
    {"serial.line_end", &Config::serial_line_end, kLineEnds},
    {"shader.timeout_ms", &Config::shader_timeout_ms, 100, 600000},
    {"share.name", &Config::share_name},
    {"slurm.salloc", &Config::slurm_salloc},
    {"slurm.poll", &Config::slurm_poll, 1, 3600},
    {"spec.path", &Config::spec_path},
    {"spec.errors", &Config::spec_errors},
    {"sql.check", &Config::sql_check},
    {"terminal.shell_integration", &Config::term_integration},
    {"terminal.notify", &Config::term_notify},
    {"terminal.bell", &Config::term_bell},
    {"terminal.command_times", &Config::term_command_times},
    {"terminal.keep", &Config::term_keep},
    {"terminal.split_height", &Config::term_split_height, 0.1, 500},
    {"terminal.keep_idle", &Config::term_keep_idle, 0, 8760},
    {"terminal.notify_after", &Config::term_notify_after, 0, 86400},
    {"terminal.paste_confirm", &Config::term_paste_confirm},
    {"terminal.predict", &Config::term_predict, kAutoOnOff},
    {"terminal.osc52", &Config::term_osc52, kOsc52},
    {"terminal.scrollback", &Config::term_scrollback, 0, 1'000'000},
    {"terminal.fold_over", &Config::term_fold_over, 0, 1'000'000},
    {"terminal.env_project", &Config::term_env_project},
    {"terminal.env_preset", &Config::term_env_preset},
    {"terminal.env_run", &Config::term_env_run},
    {"terminal.env_file", &Config::term_env_file},
    {"test.hypothesis_stats", &Config::test_hypothesis},
    {"test.max_runs", &Config::test_repeat, 2, 100000},
    {"test.stress_runs", &Config::test_stress_runs, 1, 1000000},
    {"test.stress_jobs", &Config::test_stress_jobs, 0, 1024},
    {"test.stress_seconds", &Config::test_stress_seconds, 1, 86400},
    {"test.golden_update", &Config::test_golden_update},
    {"test.jobs", &Config::test_jobs, 0, 1024},
    {"test.golden_files", &Config::test_golden_files, "a list like [\"tests/data/*.txt\"]"},
    {"timeline.max_mb", &Config::timeline_max_mb, 16, 1 << 20},
    {"updates.check", &Config::update_check},
    {"updates.auto", &Config::update_auto},
    {"updates.channel", &Config::update_channel, kChannels},
    {"wave.source_values", &Config::wave_source_values},
    {"wave.remote_fetch_mb", &Config::wave_remote_fetch_mb, 1, 1 << 20},
};

const Plain* plain_of(std::string_view key) {
    const Plain* p = std::ranges::find(kPlain, key, [](const Plain& x) { return std::string_view(x.key); });
    return p == std::end(kPlain) ? nullptr : p;
}

struct Parser {
    Config& c;
    std::string from;
    std::vector<ThemeColors::Entry> everywhere;                         // syntax.styles.*
    std::vector<std::pair<std::string, ThemeColors::Entry>> per_theme;  // themes.NAME.syntax.*

    void warn(const std::string& what) { c.warnings += (from.empty() ? std::string("init.lua") : from) + ": " + what + "\n"; }

    // (Each of these leaves what it had where the value is wrong, and says so.)
    bool text(std::string_view key, std::string_view v, std::string* out) {
        if (as_string(v, out)) return true;
        warn(std::string(key) + " should be a quoted string");
        return false;
    }
    bool flag(std::string_view key, std::string_view v, bool* out) {
        if (as_bool(v, out)) return true;
        warn(std::string(key) + " should be true or false");
        return false;
    }
    bool chosen(std::string_view key, std::string_view v, const Choice& of, std::string* out) {
        std::string w;
        bool b = false;
        if (of.on && as_bool(v, &b)) w = b ? of.on : of.off;
        else if (!as_string(v, &w) || (std::ranges::find(of.all(), w, [](const char* x) { return std::string_view(x); }) == of.all().end() && !(of.also && w == of.also))) {
            warn(std::string(key) + " should be " + one_of(of.all()));
            return false;
        }
        *out = std::move(w);
        return true;
    }
    bool texts(std::string_view key, std::string_view v, bool adds, const char* should, std::vector<std::string>* out) {
        std::vector<std::string> l;
        if (!as_string_array(v, &l)) {
            warn(std::string(key) + " should be " + should);
            return false;
        }
        if (!adds) *out = std::move(l);
        else
            for (std::string& f : l)
                if (std::ranges::find(*out, f) == out->end()) out->push_back(std::move(f));
        return true;
    }
    bool number(std::string_view key, std::string_view v, double lo, double hi, const char* should, auto* out) {
        double d;
        if (!as_number(v, &d) || !(d >= lo && d <= hi)) {
            // (Whole numbers as they are, others with no trailing zeros.)
            auto shown = [](double x) {
                char b[32];
                std::snprintf(b, sizeof b, "%g", x);
                return std::string(b);
            };
            warn(std::string(key) + " should be " + (should ? std::string(should) : "a number from " + shown(lo) + " to " + shown(hi)));
            return false;
        }
        *out = static_cast<std::remove_pointer_t<decltype(out)>>(d);
        return true;
    }
    void colour(std::string_view key, std::string_view v, Rgb* out) {
        std::string s;
        if (!as_string(v, &s) || !parse_color(s, out)) warn(std::string(key) + " should be a colour like \"#1a2b3c\"");
    }

    bool token_style(std::string_view key, std::string_view capture, std::string_view v, ThemeColors::Entry* e) {
        std::string str;
        if (capture.empty() || !as_string(v, &str) || !parse_token_style(str, e)) {
            warn(std::string(key) + " should be a colour and/or style like \"#1a2b3c italic\"");
            return false;
        }
        e->capture = capture;
        return true;
    }

    // Token styles go in once the whole file is read: first the ones for
    // every theme, then each theme's own, so the more specific one wins
    // wherever the two tables sit in the file.
    void finish() {
        for (auto& [name, theme] : c.themes)
            for (const ThemeColors::Entry& e : everywhere) theme.set_syntax(e);
        for (const auto& [name, e] : per_theme) c.themes.find(name)->second.set_syntax(e);
    }

    bool plain(const Plain& p, std::string_view v) {
        return std::visit(
            [&](auto m) {
                using T = std::remove_reference_t<decltype(c.*m)>;
                if constexpr (std::is_same_v<T, bool>) return flag(p.key, v, &(c.*m));
                else if constexpr (std::is_same_v<T, std::string>) return p.choice ? chosen(p.key, v, *p.choice, &(c.*m)) : text(p.key, v, &(c.*m));
                else if constexpr (std::is_same_v<T, std::vector<std::string>>) return texts(p.key, v, p.adds, p.should, &(c.*m));
                else return number(p.key, v, p.lo, p.hi, p.should, &(c.*m));
            },
            p.member);
    }

    void set(std::string_view key, std::string_view v) {
        if (const Plain* p = plain_of(key)) {
            if (!plain(*p, v)) return;
            if (key == "lsp.reference_counts") c.lsp_ref_counts_set = true;
            if (key == "docs.search_without")
                for (std::string& s : c.docs_search_without) {
                    s = str_lower(s);
                    if (s != "docsets" && s != "man pages" && s != "pdfs" && s != "project" && s != "notes") warn("docs.search_without: \"" + s + "\" should be docsets, man pages, pdfs, project or notes");
                }
            return;
        }
        if (key == "theme") {  // one theme for both modes
            text(key, v, &c.theme_dark);
            c.theme_light = c.theme_dark;
            return;
        }
        if (key.starts_with("remote.ports.")) {  // remote.ports.NAME.host, .forward
            const std::string_view rest = key.substr(13);
            const size_t dot = rest.rfind('.');
            const std::string_view name = dot == std::string_view::npos ? std::string_view{} : rest.substr(0, dot), field = dot == std::string_view::npos ? rest : rest.substr(dot + 1);
            if (name.empty() || (field != "host" && field != "forward")) return warn(std::string(key) + ": a port's settings are host and forward");
            PortPreset& pp = c.remote_ports[std::string(name)];
            return void(text(key, v, field == "host" ? &pp.host : &pp.forward));
        }
        if (key.starts_with("remote.hosts.")) {
            // remote.hosts.NAME.env.VAR, .wrap, .agent_dir, .via (NAME may have
            // dots in it: login.cluster.org; so it is what is between).
            const std::string_view rest = key.substr(13);
            const size_t env = rest.rfind(".env.");
            std::string_view name, field;
            if (rest.ends_with(".wrap")) name = rest.substr(0, rest.size() - 5), field = "wrap";
            else if (rest.ends_with(".color")) name = rest.substr(0, rest.size() - 6), field = "color";
            else if (rest.ends_with(".forward_agent")) name = rest.substr(0, rest.size() - 14), field = "forward_agent";
            else if (rest.ends_with(".control_master")) name = rest.substr(0, rest.size() - 15), field = "control_master";
            else if (rest.ends_with(".agent_dir")) name = rest.substr(0, rest.size() - 10), field = "agent_dir";
            else if (rest.ends_with(".via")) name = rest.substr(0, rest.size() - 4), field = "via";
            else if (env != std::string_view::npos && env > 0) name = rest.substr(0, env), field = rest.substr(env + 1);
            if (name.empty()) return warn(std::string(key) + ": a host's settings are env, wrap, agent_dir, via, color, forward_agent and control_master");
            HostSettings& h = c.remote_hosts[std::string(name)];
            if (field == "forward_agent" || field == "control_master") {
                if (!as_bool(v, field == "forward_agent" ? &h.forward_agent : &h.control_master)) warn(std::string(key) + " should be true or false");
                return;
            }
            if (field == "color") {
                std::string col;
                const bool hex = as_string(v, &col) && col.size() == 7 && col[0] == '#' &&
                                 std::all_of(col.begin() + 1, col.end(), [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; });
                if (!hex && col != "none" && !col.empty()) return warn(std::string(key) + " should be a colour like \"#3a7bd5\", or \"none\"");
                h.color = std::move(col);
                return;
            }
            if (field == "wrap") {
                if (!as_string_array(v, &h.wrap)) warn(std::string(key) + " should be a list like [\"apptainer\", \"exec\", \"img.sif\"]");
                return;
            }
            if (field == "via") {
                if (!as_string_array(v, &h.via) || std::ranges::any_of(h.via, [](const std::string& w) { return w.find_first_of("'\n") != std::string::npos; })) {
                    h.via.clear();
                    warn(std::string(key) + " should be a list like [\"srun\", \"--jobid=48211\", \"--overlap\", \"--unbuffered\"], with no ' in it");
                }
                return;
            }
            std::string s;
            if (field == "agent_dir") {
                if (!as_string(v, &s) || s.find_first_of("'\"`\\\n") != std::string::npos) return warn(std::string(key) + " should be a folder like \"/scratch/$USER/blit\", with no quotes in it");
                while (s.size() > 1 && s.back() == '/') s.pop_back();
                h.agent_dir = std::move(s);
                return;
            }
            const std::string var(field.substr(4));
            if (var.empty() || var.find('=') != std::string::npos) return warn(std::string(key) + ": env's names are variables' names");
            double d;
            bool b;
            if (as_number(v, &d)) s = std::string(trim(v));
            else if (as_bool(v, &b)) s = b ? "1" : "0";
            else if (!as_string(v, &s)) return warn(std::string(key) + " should be a quoted string");
            std::erase_if(h.env, [&](const std::string& e) { return e.starts_with(var + "="); });
            h.env.push_back(var + "=" + s);
            return;
        }
        if (key.starts_with("paths.map.")) {  // paths.map["/build/src"] = "src"
            const std::string printed(key.substr(10));
            std::string to;
            if (printed.empty() || !as_string(v, &to)) return warn(std::string(key) + " should be a folder, like paths.map[\"/build/src\"] = \"src\"");
            std::erase_if(c.path_map, [&](const auto& m) { return m.first == printed; });
            if (!to.empty()) c.path_map.emplace_back(printed, to);
            return;
        }
        if (key.starts_with("format.programs.")) {  // format.programs.LANGUAGE = { "ruff", "format", "-" }
            const std::string lang(key.substr(16));
            std::vector<std::string> words;
            if (lang.empty() || !as_string_array(v, &words)) return warn(std::string(key) + " should be a list like [\"ruff\", \"format\", \"-\"]");
            if (words.empty()) c.format_programs.erase(lang);
            else c.format_programs[lang] = std::move(words);
            return;
        }
        if (key.starts_with("lsp.servers.")) {
            // lsp.servers.NAME.FIELD: how to run one language server. A
            // built-in server of that name is the starting point.
            // (language_id is a string, or a table by language:
            // lsp.servers.NAME.language_id.LANGUAGE. settings and
            // init_options are JSON, or a table: lsp.servers.NAME.settings.A.B,
            // each value kept with its path.)
            const size_t ids = key.find(".language_id.", 12);
            const size_t in_settings = key.find(".settings.", 12), in_options = key.find(".init_options.", 12);
            const size_t table = std::min(in_settings, in_options);
            const size_t dot = ids != std::string_view::npos ? ids : table != std::string_view::npos ? table : key.rfind('.');
            const std::string_view name = dot > 12 ? key.substr(12, dot - 12) : std::string_view{}, field = key.substr(dot + 1);
            if (name.empty()) return warn("language servers go under [lsp.servers.NAME]");
            LspServer* s = nullptr;
            for (LspServer& have : c.lsp_servers)
                if (have.name == name) s = &have;
            if (!s) {
                c.lsp_servers.push_back({});
                s = &c.lsp_servers.back();
                s->name = name;
            }
            if (field == "command" || field == "languages" || field == "roots" || field == "roles") {
                std::vector<std::string>* list = field == "command" ? &s->command : field == "languages" ? &s->languages : field == "roots" ? &s->roots : &s->roles;
                if (!as_string_array(v, list)) warn(std::string(key) + " should be a list like [\"clangd\", \"--log=error\"]");
                return;
            }
            if (field == "enabled") {
                if (!as_bool(v, &s->enabled)) warn(std::string(key) + " should be true or false");
                return;
            }
            if (table != std::string_view::npos && ids == std::string_view::npos) {  // (a value in a table of settings)
                const bool opts = table == in_options;
                const std::string path(key.substr(table + (opts ? 14 : 10)));
                std::string json;
                auto quote = [&](const std::string& t) {
                    std::string q = "\"";
                    for (const unsigned char ch : t) {
                        if (ch == '"' || ch == '\\') q += '\\', q += static_cast<char>(ch);
                        else if (ch == '\n') q += "\\n";
                        else if (ch == '\t') q += "\\t";
                        else if (ch < 0x20) {
                            char u[8];
                            std::snprintf(u, sizeof u, "\\u%04x", ch);
                            q += u;
                        } else q += static_cast<char>(ch);
                    }
                    return q + "\"";
                };
                std::string str;
                std::vector<std::string> list;
                bool b = false;
                double n = 0;
                if (as_bool(v, &b)) json = b ? "true" : "false";
                else if (as_number(v, &n)) json = std::string(trim(v));
                else if (as_string(v, &str)) json = quote(str);
                else if (as_string_array(v, &list)) {
                    json = "[";
                    for (size_t k = 0; k < list.size(); ++k) json += (k ? "," : "") + quote(list[k]);
                    json += "]";
                } else return warn(std::string(key) + " should be a string, a number, true or false, or a list of strings");
                auto& at = opts ? s->init_options_at : s->settings_at;
                std::erase_if(at, [&](const auto& p) { return p.first == path; });
                at.emplace_back(path, std::move(json));
                return;
            }
            if (field == "init_options") return void(text(key, v, &s->init_options));
            if (field == "settings") return void(text(key, v, &s->settings));
            if (field == "language_id" || ids != std::string_view::npos) {
                const std::string language(ids != std::string_view::npos ? key.substr(ids + 13) : std::string_view{});
                std::string id;
                if (!as_string(v, &id) || id.empty())
                    return warn(std::string(key) + " should be a name like \"cuda-cpp\", or a table of them by language");
                if (language.empty()) s->language_ids.clear();  // (one for every language)
                s->language_ids[language] = id;
                return;
            }
        }
        if (key.starts_with("git.forges.")) {
            // git.forge: every remote's; git.forges.HOST (git.forges["git.example.edu"]: HOST may have dots in it), one host's.
            const std::span<const char* const> hosts = kForges.all().subspan(1);
            std::string f;
            if (!as_string(v, &f) || std::ranges::find(hosts, f, [](const char* x) { return std::string_view(x); }) == hosts.end()) return warn(std::string(key) + " should be " + one_of(hosts));
            if (key.size() > 11) c.git_forges[str_lower(key.substr(11))] = f;
            else warn(std::string(key) + ": the host is missing (git.forges[\"git.example.edu\"] = \"gitlab\")");
            return;
        }
        if (key.starts_with("git.forge_urls")) {
            std::string url;
            if (!as_string(v, &url) || (!url.starts_with("https://") && !url.starts_with("http://"))) return warn(std::string(key) + " should be an address like \"https://git.example.edu:3000\"");
            if (key.size() <= 15) return warn(std::string(key) + ": the host is missing (git.forge_urls[\"git.example.edu\"] = \"https://git.example.edu:3000\")");
            std::string host(key.substr(15));
            for (char& ch : host) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            c.git_forge_urls[host] = url;
            return;
        }
        if (key == "git.blame") return warn(std::string("git.blame is no longer a setting: blame shows in a file when the command Show or hide who changed each line (git blame), or the Git tab's Blame, turns it on"));
        if (key.starts_with("syntax.grammars.")) {
            // syntax.grammars.NAME.FIELD: where one grammar comes from.
            const size_t dot = key.rfind('.');
            const std::string_view name = dot > 16 ? key.substr(16, dot - 16) : std::string_view{}, field = key.substr(dot + 1);
            if (name.empty()) return warn("grammars go under [syntax.grammars.NAME]");
            GrammarSource* g = nullptr;
            for (GrammarSource& have : c.grammars)
                if (have.name == name) g = &have;
            if (!g) {
                c.grammars.push_back({});
                g = &c.grammars.back();
                g->name = name;
            }
            if (field == "repo") return void(text(key, v, &g->repo));
            if (field == "rev") return void(text(key, v, &g->rev));
            if (field == "path") return void(text(key, v, &g->path));
            if (field == "parser") return void(text(key, v, &g->parser));
            if (field == "comment") return void(text(key, v, &g->comment));
            if (field == "name") return void(text(key, v, &g->display));
            if (field == "filenames") {
                std::vector<std::string> list;
                if (!as_string_array(v, &list)) return warn(std::string(key) + " should be a list like [\"Kconfig\", \"*_defconfig\"]");
                for (const std::string& f : list)
                    if (f.empty() || f.find_first_of("/\\") != std::string::npos)
                        return warn(std::string(key) + ": \"" + f + "\" is not a file's name like \"Kconfig\" or \"*_defconfig\"");
                g->filenames = std::move(list);
                return;
            }
            if (field == "inherits") {
                if (!as_string_array(v, &g->inherits)) warn(std::string(key) + " should be a list like [\"c\"]");
                return;
            }
            if (field == "extensions") {
                // Kept as file endings in small letters, without the dot,
                // the way the file's name is looked up.
                std::vector<std::string> list;
                if (!as_string_array(v, &list)) return warn(std::string(key) + " should be a list like [\"rs\"]");
                for (std::string& e : list) {
                    if (e.starts_with('.')) e.erase(0, 1);
                    for (char& ch : e) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (e.empty() || e.find_first_of("./\\ ") != std::string::npos)
                        return warn(std::string(key) + ": \"" + e + "\" is not a file ending like \"rs\"");
                }
                g->extensions = std::move(list);
                return;
            }
        }
        if (key.starts_with("syntax.styles.")) {
            // How one kind of token is drawn in every theme.
            ThemeColors::Entry e;
            if (token_style(key, key.substr(14), v, &e)) everywhere.push_back(std::move(e));
            return;
        }
        if (const size_t syn = key.find(".syntax."); key.starts_with("themes.") && syn != std::string_view::npos && syn > 7) {
            // themes.NAME.syntax.CAPTURE: how one kind of token is drawn.
            const std::string_view name = key.substr(7, syn - 7);
            auto it = c.themes.find(name);
            if (it == c.themes.end()) it = c.themes.emplace(std::string(name), c.themes.find("blit-dark")->second).first;
            ThemeColors::Entry e;
            if (token_style(key, key.substr(syn + 8), v, &e)) per_theme.emplace_back(it->first, std::move(e));
            return;
        }
        if (key.starts_with("themes.")) {
            // themes.NAME.colour: a new theme, or changes to a built-in one.
            const size_t dot = key.rfind('.');
            const std::string_view name = key.substr(7, dot > 7 ? dot - 7 : 0), field = key.substr(dot + 1);
            if (name.empty()) return warn("theme colours go under [themes.NAME]");
            auto it = c.themes.find(name);
            if (it == c.themes.end()) it = c.themes.emplace(std::string(name), c.themes.find("blit-dark")->second).first;
            ThemeColors& t = it->second;
            if (field == "background") return colour(key, v, &t.background);
            if (field == "foreground") return colour(key, v, &t.foreground);
            if (field == "selection") return colour(key, v, &t.selection);
            if (field == "cursor") return colour(key, v, &t.cursor);
            if (field == "scrollbar") return colour(key, v, &t.scrollbar);
            if (field == "error") return colour(key, v, &t.error);
            if (field == "warning") return colour(key, v, &t.warning);
            if (field == "info") return colour(key, v, &t.info);
            if (field == "hint") return colour(key, v, &t.hint);
            if (field == "muted") return colour(key, v, &t.muted);
            if (field == "accent") return colour(key, v, &t.accent);
            if (field == "popup") return colour(key, v, &t.popup);
            if (field == "popup_border") return colour(key, v, &t.popup_border);
            if (field == "guides") {
                std::vector<std::string> names;
                std::vector<Rgb> colours;
                bool ok = as_string_array(v, &names) && !names.empty() && names.size() <= 6;
                for (const std::string& n : names) {
                    Rgb rgb{};
                    ok = ok && parse_color(n, &rgb);
                    colours.push_back(rgb);
                }
                if (!ok) return warn(std::string(key) + " should be a list of one to six colours like [\"#eb6f92\", \"#f6c177\"]");
                t.guides = std::move(colours);
                return;
            }
            if (field == "ansi") {
                std::vector<std::string> names;
                std::vector<Rgb> colours;
                bool ok = as_string_array(v, &names) && names.size() == 16;
                for (const std::string& n : names) {
                    Rgb rgb{};
                    ok = ok && parse_color(n, &rgb);
                    colours.push_back(rgb);
                }
                if (!ok) return warn(std::string(key) + " should be a list of the 16 terminal colours, black to white then the bright ones, like [\"#000000\", \"#cd3131\", ...]");
                t.ansi = std::move(colours);
                return;
            }
            if (field == "brackets") {
                std::vector<std::string> names;
                std::vector<Rgb> colours;
                bool ok = as_string_array(v, &names) && names.size() <= 6;
                for (const std::string& n : names) {
                    Rgb rgb{};
                    ok = ok && parse_color(n, &rgb);
                    colours.push_back(rgb);
                }
                if (!ok) return warn(std::string(key) + " should be a list of up to six colours like [\"#f6c177\", \"#c4a7e7\"]");
                t.brackets = std::move(colours);
                return;
            }
        }
        // (A name that is nearly a setting's: that one suggested. Underscores
        // left out count for nothing: tabbar is tab_bar.)
        std::string near;
        size_t best = ~size_t{0};
        auto bare = [](std::string_view n) {
            std::string o;
            for (const char ch : n)
                if (ch != '_') o += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return o;
        };
        const std::string want = bare(key);
        for (const char* known : config_keys()) {
            const std::string k = bare(known);
            std::vector<size_t> row(k.size() + 1);
            for (size_t j = 0; j <= k.size(); ++j) row[j] = j;
            for (size_t i = 1; i <= want.size(); ++i) {
                size_t diag = row[0];
                row[0] = i;
                for (size_t j = 1; j <= k.size(); ++j) {
                    const size_t up = row[j];
                    row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (want[i - 1] == k[j - 1] ? 0 : 1)});
                    diag = up;
                }
            }
            if (row[k.size()] < best) best = row[k.size()], near = known;
        }
        const size_t allowed = std::max<size_t>(2, want.size() / 5);
        warn("unknown setting " + std::string(key) + (best <= allowed && !near.empty() ? " (did you mean " + near + "?)" : ""));
    }
};

}  // namespace

bool parse_color(std::string_view s, Rgb* out) {
    s = trim(s);
    if (s.empty() || s[0] != '#' || (s.size() != 4 && s.size() != 7)) return false;
    u32 v = 0;
    for (char ch : s.substr(1)) {
        const u32 d = ch >= '0' && ch <= '9'   ? static_cast<u32>(ch - '0')
                      : ch >= 'a' && ch <= 'f' ? static_cast<u32>(ch - 'a' + 10)
                      : ch >= 'A' && ch <= 'F' ? static_cast<u32>(ch - 'A' + 10)
                                               : 99u;
        if (d > 15) return false;
        v = s.size() == 4 ? (v << 8) | (d * 17) : (v << 4) | d;  // "#abc" means "#aabbcc"
    }
    *out = hex(v);
    return true;
}

bool parse_token_style(std::string_view s, ThemeColors::Entry* out) {
    bool any = false;
    for (s = trim(s); !s.empty(); s = trim(s)) {
        const size_t sp = s.find_first_of(" \t,");
        const std::string_view word = s.substr(0, sp);
        s = sp == std::string_view::npos ? std::string_view{} : s.substr(sp + 1);
        if (word.empty()) continue;
        if (word == "italic") out->italic = 1;
        else if (word == "bold") out->bold = 1;
        else if (word == "underline") out->underline = 1;
        else if (word == "strikethrough" || word == "strike") out->strike = 1;
        else if (word == "regular") out->italic = out->bold = out->underline = out->strike = 0;
        else if (parse_color(word, &out->color)) out->has_color = true;
        else return false;
        any = true;
    }
    return any;
}

TokenStyle ThemeColors::syntax_style(std::string_view capture) const {
    const std::string_view asked = capture;
    TokenStyle out{foreground, false, false};
    bool color = false, italic = false, bold = false, underline = false, strike = false;  // which of them are settled
    bool found = false;
    for (;;) {
        for (const Entry& e : syntax) {
            if (e.capture != capture) continue;
            found = true;
            if (!color && e.has_color) out.color = e.color, color = true;
            if (!italic && e.italic >= 0) out.italic = e.italic != 0, italic = true;
            if (!bold && e.bold >= 0) out.bold = e.bold != 0, bold = true;
            if (!underline && e.underline >= 0) out.underline = e.underline != 0, underline = true;
            if (!strike && e.strike >= 0) out.strike = e.strike != 0, strike = true;
            break;
        }
        const size_t dot = capture.rfind('.');
        if (dot == std::string_view::npos || (color && italic && bold && underline && strike)) break;
        capture = capture.substr(0, dot);
    }
    if (found) return out;
    // Highlight queries do not all use the same names for the same things:
    // some say "field" where others say "property", or "repeat" for a loop
    // keyword. A name the theme says nothing about is read as the usual
    // one for it.
    static const struct {
        std::string_view name, same_as;
    } other_names[] = {
        {"delimiter", "punctuation"},     {"escape", "string.escape"},  {"repeat", "keyword.repeat"},
        {"conditional", "keyword.conditional"}, {"include", "keyword.import"}, {"exception", "keyword.exception"},
        {"preproc", "keyword.directive"}, {"field", "property"},        {"parameter", "variable.parameter"},
        {"method", "function.method"},    {"namespace", "module"},      {"text.title", "markup.heading"},
        {"text.literal", "markup.raw"},   {"text.uri", "markup.link"},  {"text.reference", "markup.link"},
        {"text.strong", "markup.strong"}, {"text.emphasis", "markup.italic"},
    };
    for (const auto& n : other_names) {
        if (asked == n.name || (asked.size() > n.name.size() && asked.starts_with(n.name) && asked[n.name.size()] == '.'))
            return syntax_style(n.same_as);
    }
    return out;
}

void ThemeColors::set_syntax(const Entry& e) {
    for (Entry& have : syntax) {
        if (have.capture != e.capture) continue;
        if (e.has_color) have.color = e.color, have.has_color = true;
        if (e.italic >= 0) have.italic = e.italic;
        if (e.bold >= 0) have.bold = e.bold;
        if (e.underline >= 0) have.underline = e.underline;
        if (e.strike >= 0) have.strike = e.strike;
        return;
    }
    syntax.push_back(e);
}

void ThemeColors::set_syntax(std::string_view capture, Rgb c) {
    Entry e;
    e.capture = capture;
    e.color = c;
    e.has_color = true;
    set_syntax(e);
}

u32 Config::font_styles() const {
    u32 mask = 0;
    for (const bool dark : {true, false}) {
        const ThemeColors& t = theme(dark);
        for (const ThemeColors::Entry& e : t.syntax) mask |= 1u << font_style_of(t.syntax_style(e.capture));
    }
    return mask & ~1u;
}

void colour_blind_safe(ThemeColors* t, bool dark) {
    // (On a light background the darker of each, to be read on white.)
    const Rgb blue = hex(dark ? 0x56b4e9 : 0x0072b2), orange = hex(dark ? 0xe69f00 : 0xb35c00), vermilion = hex(dark ? 0xff7f3f : 0xd55e00),
              yellow = hex(dark ? 0xf0e442 : 0x8a6d00), purple = hex(dark ? 0xcc79a7 : 0xa0507c);
    t->error = vermilion;
    t->warning = yellow;
    t->info = blue;
    t->hint = purple;
    t->set_syntax("diff.plus", blue);
    t->set_syntax("diff.minus", orange);
    t->set_syntax("diff.delta", purple);
}

const ThemeColors& Config::theme(bool dark) const {
    auto it = themes.find(dark ? theme_dark : theme_light);
    if (it == themes.end()) it = themes.find(dark ? "blit-dark" : "blit-light");
    return it->second;
}

std::string default_init_path() {
    if (const char* p = std::getenv("BLIT_INIT"); p && *p) return p;
#if defined(_WIN32)
    if (const char* a = std::getenv("APPDATA")) return std::string(a) + "\\blit\\init.lua";
    return "init.lua";
#else
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) return std::string(x) + "/blit/init.lua";
    if (const char* h = std::getenv("HOME")) return std::string(h) + "/.config/blit/init.lua";
    return "init.lua";
#endif
}

std::string system_init_path() {
    auto file = [](const std::string& p) {
        struct stat st;
        return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
    };
    if (const char* p = std::getenv("BLIT_SYSTEM_INIT")) return *p && file(p) ? std::string(p) : std::string();
#if defined(__APPLE__)
    if (file("/Library/Application Support/blit/init.lua")) return "/Library/Application Support/blit/init.lua";
#elif !defined(_WIN32)
    const char* dirs = std::getenv("XDG_CONFIG_DIRS");
    std::string_view rest = dirs && *dirs ? dirs : "/etc/xdg";
    while (!rest.empty()) {
        const size_t colon = rest.find(':');
        const std::string_view dir = rest.substr(0, colon);
        rest = colon == std::string_view::npos ? std::string_view{} : rest.substr(colon + 1);
        if (dir.empty() || dir[0] != '/') continue;
        if (std::string p = std::string(dir) + "/blit/init.lua"; file(p)) return p;
    }
#endif
    return {};
}

Config make_config(std::span<const ConfigSetting> settings) {
    Config c;
    add_builtin_themes(c);
    // All of them as one: the token styles for every theme go in before
    // each theme's own, so that a theme's own wins wherever it was set.
    Parser p{c, "init.lua", {}, {}};
    for (const ConfigSetting& s : settings) {
        p.from = s.from.empty() ? std::string("init.lua") : s.from;
        p.set(s.key, s.value);
    }
    p.finish();
    if (!c.themes.contains(c.theme_dark)) c.warnings += "unknown theme " + c.theme_dark + "\n";
    if (c.theme_light != c.theme_dark && !c.themes.contains(c.theme_light)) c.warnings += "unknown theme " + c.theme_light + "\n";
    return c;
}

std::string config_set(Config& c, const ConfigSetting& s) {
    const size_t had = c.warnings.size();
    Parser p{c, s.from.empty() ? std::string("init.lua") : s.from, {}, {}};
    p.set(s.key, s.value);
    p.finish();
    // (Only what this setting names: a wrong one elsewhere is not its fault.)
    const bool both = s.key == "theme";
    if ((both || s.key == "theme.dark") && !c.themes.contains(c.theme_dark)) c.warnings += "unknown theme " + c.theme_dark + "\n";
    else if ((both || s.key == "theme.light") && !c.themes.contains(c.theme_light)) c.warnings += "unknown theme " + c.theme_light + "\n";
    std::string said = c.warnings.substr(had);
    c.warnings.resize(had);
    return said;
}

std::string toml_quote(std::string_view s) {
    std::string out = "\"";
    for (const char ch : s) {
        if (ch == '\\' || ch == '"') out += '\\', out += ch;
        else if (ch == '\n') out += "\\n";
        else if (ch == '\t') out += "\\t";
        else out += ch;
    }
    return out + '"';
}

namespace {

ConfigValue flag(bool b) {
    ConfigValue v;
    v.kind = ConfigValue::kBool, v.flag = b;
    return v;
}
ConfigValue num(double n) {
    ConfigValue v;
    v.kind = ConfigValue::kNumber, v.number = n;
    return v;
}
ConfigValue str(const std::string& s) {
    ConfigValue v;
    v.kind = ConfigValue::kText, v.text = s;
    return v;
}
ConfigValue list(const std::vector<std::string>& l) {
    ConfigValue v;
    v.kind = ConfigValue::kList, v.list = l;
    return v;
}
}  // namespace

ConfigValue config_get(const Config& c, std::string_view key) {
    const Plain* p = plain_of(key);
    if (!p) return {};
    return std::visit(
        [&](auto m) {
            using T = std::remove_cvref_t<decltype(c.*m)>;
            if constexpr (std::is_same_v<T, bool>) return flag(c.*m);
            else if constexpr (std::is_same_v<T, std::string>) return str(c.*m);
            else if constexpr (std::is_same_v<T, std::vector<std::string>>) return list(c.*m);
            else return num(static_cast<double>(c.*m));
        },
        p->member);
}

std::string config_lua(const ConfigValue& v) {
    auto quote = [](std::string_view s) {
        std::string q = "\"";
        for (const char ch : s) {
            if (ch == '"' || ch == '\\') q += '\\', q += ch;
            else if (ch == '\n') q += "\\n";
            else if (static_cast<unsigned char>(ch) < 0x20) {  // (three digits: a digit after it is not taken into it)
                char e[8];
                std::snprintf(e, sizeof e, "\\%03u", static_cast<unsigned>(static_cast<unsigned char>(ch)));
                q += e;
            }
            else q += ch;
        }
        return q + "\"";
    };
    switch (v.kind) {
        case ConfigValue::kBool: return v.flag ? "true" : "false";
        case ConfigValue::kNumber: {
            char b[32];
            std::snprintf(b, sizeof b, "%g", v.number);
            return b;
        }
        case ConfigValue::kText: return quote(v.text);
        case ConfigValue::kList: {
            std::string out = "{";
            for (size_t i = 0; i < v.list.size(); ++i) out += (i ? ", " : " ") + quote(v.list[i]);
            return out + (v.list.empty() ? "}" : " }");
        }
        default: return {};
    }
}

std::span<const char* const> config_choices(std::string_view key) {
    const Plain* p = plain_of(key);
    return p && p->choice ? p->choice->all() : std::span<const char* const>{};
}

std::span<const char* const> config_keys() {
    static const std::vector<const char*> keys = [] {
        std::vector<const char*> k;
        for (const Plain& p : kPlain) k.push_back(p.key);
        return k;
    }();
    return keys;
}

}  // namespace blit
