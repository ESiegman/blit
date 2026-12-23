// Hardware tests: listed from their text, and what they say read (hwtests.hpp).
#include "hwtests.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "json.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Lua's text, a token at a time, its comments left out.
struct Tokens {
    std::string_view s;
    size_t at = 0;
    u32 line = 1;

    struct Token {
        enum Kind : u8 { kEnd, kWord, kString, kOther } kind = kEnd;
        std::string text;
        u32 line = 0;
    };

    // How many = are in a [==[ at i (-1: it is none).
    int long_open(size_t i) const {
        if (i >= s.size() || s[i] != '[') return -1;
        size_t j = i + 1;
        while (j < s.size() && s[j] == '=') ++j;
        return j < s.size() && s[j] == '[' ? static_cast<int>(j - i - 1) : -1;
    }
    std::string long_text(int level) {
        at += static_cast<size_t>(level) + 2;
        const std::string end = "]" + std::string(static_cast<size_t>(level), '=') + "]";
        const size_t e = std::min(s.find(end, at), s.size());
        std::string t(s.substr(at, e - at));
        line += static_cast<u32>(std::ranges::count(t, '\n'));
        at = std::min(e + end.size(), s.size());
        if (t.starts_with('\n')) t.erase(0, 1);
        return t;
    }
    Token next() {
        for (;;) {
            while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at]))) line += s[at++] == '\n';
            if (!s.substr(at).starts_with("--")) break;
            at += 2;
            if (const int level = long_open(at); level >= 0) long_text(level);
            else at = std::min(s.find('\n', at), s.size());
        }
        Token t;
        t.line = line;
        if (at >= s.size()) return t;
        if (word_char(s[at])) {
            t.kind = Token::kWord;
            while (at < s.size() && word_char(s[at])) t.text += s[at++];
        } else if (const char q = s[at]; q == '"' || q == '\'') {
            t.kind = Token::kString;
            for (++at; at < s.size() && s[at] != q && s[at] != '\n'; ++at) {
                if (s[at] != '\\' || at + 1 >= s.size()) {
                    t.text += s[at];
                    continue;
                }
                const char c = s[++at];
                if (c == '\n') ++line;
                t.text += c == 'n' ? '\n' : c == 't' ? '\t' : c;
            }
            if (at < s.size()) ++at;  // (one that is not closed ends with the text)
        } else if (const int level = long_open(at); level >= 0) {
            t.kind = Token::kString;
            t.text = long_text(level);
        } else {
            t.kind = Token::kOther;
            t.text = s[at++];
        }
        return t;
    }
};

}  // namespace

std::vector<HwTest> hw_tests_in(std::string_view lua) {
    std::vector<HwTest> out;
    Tokens in{lua};
    using T = Tokens::Token;
    int step = 0;  // (of: a name, ., test, ( or nothing, a string, and no .. after it)
    u32 line = 0;
    for (T t = in.next(); t.kind != T::kEnd;) {
        if (step == 1 && t.kind == T::kOther && t.text == ".") step = 2;
        else if (step == 2 && t.kind == T::kWord && t.text == "test") step = 3, line = t.line;
        else if (step == 3 && t.kind == T::kOther && t.text == "(") step = 4;
        else if (step == 4 && t.kind == T::kString) {
            const std::string name = t.text;
            t = in.next();
            step = 0;
            if (t.kind == T::kOther && t.text == ",") out.push_back({name, line});
            continue;
        } else {
            step = t.kind == T::kWord ? 1 : 0;
        }
        t = in.next();
    }
    return out;
}

bool hw_test_news(std::string_view json, HwTestNews* out) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return false;
    const json::Value v = doc.root();
    static constexpr std::pair<std::string_view, HwTestNews::Kind> kKinds[] = {
        {"begun", HwTestNews::kBegun},     {"log", HwTestNews::kLog},   {"measured", HwTestNews::kMeasured}, {"passed", HwTestNews::kPassed}, {"failed", HwTestNews::kFailed},
        {"skipped", HwTestNews::kSkipped}, {"file", HwTestNews::kFile}, {"run", HwTestNews::kRunOver},       {"over", HwTestNews::kOver},
    };
    const auto kind = std::ranges::find(kKinds, v["kind"].str(), [](const auto& k) { return k.first; });
    if (kind == std::end(kKinds)) return false;
    *out = {};
    out->kind = kind->second;
    out->run = static_cast<size_t>(std::max<i64>(0, v["run"].integer(1) - 1));  // (Lua's lists begin at 1)
    out->test = v["test"].str();
    out->line = static_cast<u32>(std::max<i64>(0, v["line"].integer()));
    out->file = v["file"].str();
    out->text = v["text"].str();
    out->ms = v["ms"].number();
    HwMeasure& m = out->measure;
    m.name = v["name"].str();
    m.unit = v["unit"].str();
    m.value = v["value"].number();
    if (v["min"].is_number()) m.least = v["min"].number();
    if (v["max"].is_number()) m.most = v["max"].number();
    m.ok = v["ok"].boolean(true);
    return true;
}

std::string hw_figure(double value, std::string_view unit) {
    // (A unit with a prefix, or none, moved to the one that leaves a number
    // from 1 to 1000. A unit it does not know stays as it is.)
    static constexpr std::string_view kPrefixes[] = {"p", "n", "u", "m", "", "k", "M", "G"};
    static constexpr std::string_view kBases[] = {"A", "V", "W", "J", "C", "s", "Hz", "Ohm", "F"};
    std::string shown(unit);
    double v = value;
    for (const std::string_view base : kBases) {
        if (!unit.ends_with(base) || !std::isfinite(value) || value == 0) continue;
        std::string p(unit.substr(0, unit.size() - base.size()));
        if (p == "\xC2\xB5") p = "u";
        const auto at = std::ranges::find(kPrefixes, std::string_view(p));
        if (at == std::end(kPrefixes)) continue;
        i64 i = at - std::begin(kPrefixes);
        while (std::fabs(v) >= 999.95 && i + 1 < static_cast<i64>(std::size(kPrefixes))) v /= 1000, ++i;
        while (std::fabs(v) < 0.99995 && i > 0) v *= 1000, --i;
        const std::string_view best = kPrefixes[static_cast<size_t>(i)];
        shown = (best == "u" ? "\xC2\xB5" : std::string(best)) + std::string(base);
        break;
    }
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", v);
    if (std::fabs(v) >= 9999.5 && std::fabs(v) < 1e15) std::snprintf(b, sizeof b, "%.0f", v);
    return shown.empty() ? b : std::string(b) + " " + shown;
}

std::string hw_measure_text(const HwMeasure& m) {
    std::string out = hw_figure(m.value, m.unit);
    if (m.least && m.most) out += " (" + hw_figure(*m.least, m.unit) + " to " + hw_figure(*m.most, m.unit) + ")";
    else if (m.most) out += " (at most " + hw_figure(*m.most, m.unit) + ")";
    else if (m.least) out += " (at least " + hw_figure(*m.least, m.unit) + ")";
    return out;
}

}  // namespace blit
