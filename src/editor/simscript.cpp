#include "simscript.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "strutil.hpp"

namespace blit {

namespace {

struct Token {
    std::string text;
    bool quoted = false;
};

// A line's words, its strings undone; false, with why.
bool split(std::string_view line, std::vector<Token>* out, std::string* why) {
    for (size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (c == ' ' || c == '\t' || c == '\r') {
            ++i;
            continue;
        }
        if (c == '#') return true;
        Token t;
        if (c == '"') {
            t.quoted = true;
            for (++i;; ++i) {
                if (i >= line.size()) return *why = "a \" is missing", false;
                if (line[i] == '"') break;
                if (line[i] != '\\') {
                    t.text += line[i];
                    continue;
                }
                if (++i >= line.size()) return *why = "a \" is missing", false;
                switch (line[i]) {
                    case 'r': t.text += '\r'; break;
                    case 'n': t.text += '\n'; break;
                    case 't': t.text += '\t'; break;
                    case '0': t.text += '\0'; break;
                    case '\\': case '"': t.text += line[i]; break;
                    case 'x': {
                        const std::string two(line.substr(i + 1, 2));
                        char* end = nullptr;
                        const long v = std::strtol(two.c_str(), &end, 16);
                        if (two.size() != 2 || *end || !std::isxdigit(static_cast<unsigned char>(two[0]))) return *why = "\\x takes two hexadecimal digits", false;
                        t.text += static_cast<char>(v);
                        i += 2;
                        break;
                    }
                    default: return *why = std::string("\\") + line[i] + " is not known: \\r, \\n, \\t, \\0, \\\", \\\\ and \\xHH are", false;
                }
            }
            ++i;
        } else if (line.substr(i, 2) == "->") {
            t.text = "->", i += 2;
        } else if (c == '=' || c == ',') {
            t.text = c, ++i;
            if (c == ',') continue;
        } else {
            while (i < line.size() && !std::string_view(" \t\r\"#=,").contains(line[i]) && line.substr(i, 2) != "->") t.text += line[i++];
        }
        out->push_back(std::move(t));
    }
    return true;
}

bool number(const std::string& s, u64* out) {
    if (s.empty() || !std::isdigit(static_cast<unsigned char>(s[0]))) return false;
    char* end = nullptr;
    *out = std::strtoull(s.c_str(), &end, 0);
    return !*end;
}
bool real(const std::string& s, double* out) {
    if (s.empty()) return false;
    char* end = nullptr;
    *out = std::strtod(s.c_str(), &end);
    return !*end && std::isfinite(*out);
}

// One line, taken word by word.
struct Line {
    std::vector<Token> t;
    size_t at = 0;
    std::string why{};

    bool more() const { return at < t.size(); }
    bool is(std::string_view w) const { return more() && !t[at].quoted && t[at].text == w; }
    bool take(std::string_view w) { return is(w) ? (++at, true) : false; }
    void fail(const std::string& w) {
        if (why.empty()) why = w;
    }
    std::string word(const char* what) {
        if (!more() || t[at].quoted) return fail(std::string(what) + " is missing"), std::string();
        return t[at++].text;
    }
    std::string text(const char* what) {
        if (!more() || !t[at].quoted) return fail(std::string(what) + " is missing, in quotes"), std::string();
        return t[at++].text;
    }
    u64 time() {
        u64 ns = 0;
        const std::string w = word("a time (250ms, 2s)");
        if (why.empty() && !sim_time(w, &ns)) fail("\"" + w + "\" is no time: 250ms, 2s, 20us");
        return ns;
    }
    bool level(bool* high) {
        for (const auto& [w, h] : {std::pair{"high", true}, {"low", false}, {"1", true}, {"0", false}})
            if (take(w)) return *high = h, true;
        return false;
    }
    // "bit 3 of ADDRESS"
    void bit(BoardStep* s) {
        u64 n = 0;
        const std::string w = word("the bit's number");
        if (why.empty() && (!number(w, &n) || n > 31)) fail("\"" + w + "\" is no bit: 0 to 31");
        s->bit = static_cast<int>(n);
        if (!take("of")) fail("a bit is said as \"bit 3 of ADDRESS\"");
        s->what = word("the address (0x40021000, a node's label and +0x1c, a variable)");
    }
};

struct Reader {
    SimScript out;
    u32 line = 0;

    void problem(const std::string& w) { out.problems.push_back({line, w}); }

    void step(Line& l, const std::string& verb, const std::string& only, std::string_view said) {
        BoardStep s;
        s.line = line, s.only = only, s.said = std::string(str_trim(said));
        const auto lasting = [&] {
            if (l.take("for")) s.time = l.time();
        };
        if (verb == "press" || verb == "release") {
            s.kind = verb == "press" ? BoardStep::kPress : BoardStep::kRelease;
            s.what = l.word("the button (its node's label, or its alias)");
            lasting();
        } else if (verb == "set") {
            s.what = l.word("what to set");
            u64 reg = 0;
            if (l.take("=")) {
                s.kind = BoardStep::kWrite;
                u64 v = 0;
                const std::string w = l.word("the value");
                if (l.why.empty() && !number(w, &v)) l.fail("\"" + w + "\" is no number");
                s.value = static_cast<double>(v);
            } else if (l.level(&s.high) || (l.is("on") && l.take("on") && (s.high = true)) || l.take("off")) {
                s.kind = BoardStep::kSet, s.text = l.t[l.at - 1].text;
            } else if (l.at + 1 < l.t.size() && l.t[l.at + 1].text == "=" && number(l.t[l.at].text, &reg)) {
                s.kind = BoardStep::kRegister, s.at = reg, l.at += 2;
                while (l.more() && !l.is("for")) {
                    const std::string w = l.word("a byte");
                    char* end = nullptr;
                    const unsigned long v = std::strtoul(w.c_str(), &end, 16);
                    if (w.empty() || *end || v > 0xff) {
                        l.fail("\"" + w + "\" is no byte: two hexadecimal digits");
                        break;
                    }
                    s.bytes += static_cast<char>(v);
                }
                if (s.bytes.empty()) l.fail("the bytes are missing: \"set " + s.what + " 0x00 = 1f 80\"");
            } else {
                s.kind = BoardStep::kSet;
                s.channel = l.word("a level (high, low, on, off) or a channel and its value");
                const std::string w = l.word("the value");
                if (l.why.empty() && !real(w, &s.value)) l.fail("\"" + w + "\" is no number");
            }
        } else if (verb == "feed") {
            s.kind = BoardStep::kFeed;
            s.what = l.word("what to feed");
            if (!l.is("from")) s.channel = l.word("the channel");
            if (!l.take("from")) l.fail("\"from FILE\" is missing");
            s.text = l.more() && l.t[l.at].quoted ? l.text("the file") : l.word("the file");
            if (l.take("column")) s.column = l.more() && l.t[l.at].quoted ? l.text("the column") : l.word("the column");
            if (l.take("every")) s.every = l.time();
            else l.fail("\"every TIME\" is missing: how long each value stays");
            if (l.why.empty() && !s.every) l.fail("\"every\" takes a time longer than none");
        } else if (verb == "send") {
            s.kind = BoardStep::kSend;
            s.what = l.word("the serial port"), s.text = l.text("what to send");
        } else if (verb == "drop") {
            s.kind = BoardStep::kDrop;
            u64 n = 0;
            const std::string w = l.word("how many");
            if (l.why.empty() && (!number(w, &n) || !n || n > 1'000'000)) l.fail("\"drop 3 replies from DEVICE\"");
            s.count = static_cast<u32>(n);
            if (!l.take("replies") && !l.take("reply")) l.fail("\"drop 3 replies from DEVICE\"");
            if (!l.take("from")) l.fail("\"drop 3 replies from DEVICE\"");
            s.what = l.word("the device");
        } else if (verb == "unplug" || verb == "plug") {
            s.kind = verb == "plug" ? BoardStep::kPlug : BoardStep::kUnplug;
            s.what = l.word("the device");
            if (verb == "unplug") lasting();
        } else if (verb == "stick") {
            if (l.take("bit")) s.kind = BoardStep::kStickBit, l.bit(&s);
            else s.kind = BoardStep::kStickPin, s.what = l.word("the pin");
            if (!l.level(&s.high)) l.fail("high or low is missing");
            lasting();
        } else if (verb == "free") {
            if (l.take("all")) s.kind = BoardStep::kFreeAll;
            else if (l.take("bit")) s.kind = BoardStep::kFreeBit, l.bit(&s);
            else s.kind = BoardStep::kFreePin, s.what = l.word("the pin");
        } else if (verb == "brownout") {
            s.kind = BoardStep::kBrownout;
            s.time = l.more() ? l.time() : 50'000'000;
        } else if (verb == "wait") {
            s.kind = BoardStep::kWait, s.time = l.time();
        } else if (verb == "at") {
            s.kind = BoardStep::kAt, s.time = l.time();
        } else if (verb == "expect" || verb == "never") {
            s.kind = verb == "expect" ? BoardStep::kExpect : BoardStep::kNever;
            s.text = l.text("the text");
            if (l.why.empty() && s.text.empty()) l.fail("the text is empty");
            if (l.take("on")) s.what = l.word("the serial port");
            if (verb == "expect") s.time = l.take("within") ? l.time() : 5'000'000'000;
        } else if (verb == "monitor") {
            s.kind = BoardStep::kMonitor, s.text = l.text("the monitor's command");
        } else {
            return problem("\"" + verb + "\" is not known here: press, release, set, feed, send, drop, unplug, plug, stick, free, brownout, wait, at, expect, never and monitor are");
        }
        if (!l.why.empty()) return problem(l.why);
        if (l.more()) return problem("\"" + l.t[l.at].text + "\" is one word too many");
        out.steps.push_back(std::move(s));
    }

    void read(std::string_view raw, bool* in_device) {
        std::vector<Token> t;
        if (std::string why; !split(raw, &t, &why)) return problem(why);
        if (t.empty()) return;
        Line l{std::move(t)};
        if (l.t[0].quoted) {
            if (!*in_device) return problem("a device's rule (\"AT\\r\" -> \"OK\\r\\n\") goes under its \"device NAME on UART\"");
            SimDevice::Rule r;
            r.line = line, r.when = l.text("what it hears");
            if (!l.take("->")) l.fail("a rule is \"what it hears\" -> \"what it answers\"");
            r.reply = l.text("what it answers");
            if (l.take("after")) r.after = l.time();
            if (l.why.empty() && r.when.empty()) l.fail("what it hears is empty");
            if (l.why.empty() && l.more()) l.fail("\"" + l.t[l.at].text + "\" is one word too many");
            if (!l.why.empty()) return problem(l.why);
            out.devices.back().rules.push_back(std::move(r));
            return;
        }
        *in_device = false;
        std::string verb = l.word("");
        std::string only;
        if (verb.size() > 1 && verb.back() == ':') {
            only = verb.substr(0, verb.size() - 1);
            verb = l.word("what to do");
            if (!l.why.empty()) return problem(l.why);
        }
        const auto rest = [&] {
            std::vector<std::string> w;
            while (l.more()) w.push_back(l.t[l.at++].text);
            if (w.empty()) problem("\"" + verb + "\" says nothing");
            return w;
        };
        const bool header = verb == "board" || verb == "program" || verb == "machine" || verb == "console" || verb == "run" || verb == "device";
        if (header && !only.empty()) return problem("\"" + verb + "\" is for every simulator: leave \"" + only + ":\" out");
        if (header && !out.steps.empty()) return problem("\"" + verb + "\" goes before the first thing that happens");
        if (verb == "board") {
            for (std::string& w : rest()) out.board.push_back(std::move(w));
        } else if (verb == "program" || verb == "machine" || verb == "console") {
            const std::vector<std::string> w = rest();
            if (w.size() > 1) return problem("\"" + verb + "\" takes one name");
            if (!w.empty()) (verb == "program" ? out.program : verb == "machine" ? out.machine : out.console) = w[0];
        } else if (verb == "run") {
            if (!l.take("on")) return problem("\"run on renode, qemu\"");
            for (std::string& w : rest()) out.run_on.push_back(std::move(w));
        } else if (verb == "device") {
            SimDevice d;
            d.line = line, d.name = l.word("the device's name");
            if (!l.take("on")) l.fail("\"device NAME on UART\"");
            d.uart = l.word("the serial port it is on");
            if (l.why.empty() && l.more()) l.fail("\"" + l.t[l.at].text + "\" is one word too many");
            if (!l.why.empty()) return problem(l.why);
            if (std::ranges::any_of(out.devices, [&](const SimDevice& o) { return o.name == d.name; })) problem("there is a device " + d.name + " already");
            out.devices.push_back(std::move(d));
            *in_device = true;
        } else {
            step(l, verb, only, raw);
        }
    }
};

}  // namespace

SimScript sim_script_read(std::string_view text) {
    Reader r;
    bool in_device = false;
    for (const std::string_view line : str_split(text, '\n')) {
        ++r.line;
        r.read(line, &in_device);
    }
    for (const SimDevice& d : r.out.devices)
        if (d.rules.empty()) r.out.problems.push_back({d.line, d.name + " has no rules: under it, \"what it hears\" -> \"what it answers\""});
    return std::move(r.out);
}

bool sim_time(std::string_view s, u64* ns) {
    const std::string t(s);
    char* end = nullptr;
    if (t.empty() || !std::isdigit(static_cast<unsigned char>(t[0]))) return false;
    const double v = std::strtod(t.c_str(), &end);
    static constexpr std::pair<std::string_view, double> kUnits[] = {{"ns", 1}, {"us", 1e3}, {"ms", 1e6}, {"s", 1e9}, {"min", 60e9}};
    for (const auto& [unit, by] : kUnits)
        if (unit == end) {
            if (v * by > 1e15) return false;  // (eleven days)
            *ns = static_cast<u64>(v * by + 0.5);
            return true;
        }
    return false;
}

std::string sim_time_text(u64 ns) {
    char b[40];
    if (ns && ns < 1'000'000) std::snprintf(b, sizeof b, "%gus", static_cast<double>(ns) / 1e3);
    else if (ns < 1'000'000'000) std::snprintf(b, sizeof b, "%gms", static_cast<double>(ns) / 1e6);
    else std::snprintf(b, sizeof b, "%gs", static_cast<double>(ns) / 1e9);
    return b;
}

std::string sim_shown(std::string_view s) {
    std::string out;
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (c == '\r') out += "\\r";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '"' || c == '\\') (out += '\\') += c;
        else if (u < 0x20 || u == 0x7f) {
            char b[8];
            std::snprintf(b, sizeof b, "\\x%02x", u);
            out += b;
        } else out += c;
    }
    return out;
}

bool sim_column(std::string_view text, std::string_view column, std::vector<double>* out, std::string* why) {
    out->clear();
    size_t at = std::string_view::npos;  // which cell
    u64 n = 0;
    const bool counted = number(std::string(column), &n) && n > 0;
    if (counted) at = static_cast<size_t>(n - 1);
    bool first = true;
    u32 line = 0;
    for (std::string_view row : str_split(text, '\n')) {
        ++line;
        row = str_trim(row);
        if (row.empty() || row[0] == '#') continue;
        const char sep = row.contains(',') ? ',' : row.contains(';') ? ';' : row.contains('\t') ? '\t' : ' ';
        std::vector<std::string> cells;
        for (const std::string_view c : str_split(row, sep))
            if (const std::string_view w = str_trim(c, " \t\r\""); !w.empty() || sep != ' ') cells.emplace_back(w);
        double v = 0;
        if (first) {
            first = false;
            const bool names = std::ranges::none_of(cells, [&](const std::string& c) { return real(c, &v); });
            if (names) {
                if (counted || column.empty()) continue;
                const auto it = std::ranges::find(cells, column);
                if (it == cells.end()) return *why = "no column \"" + std::string(column) + "\"", false;
                at = static_cast<size_t>(it - cells.begin());
                continue;
            }
            if (!column.empty() && !counted) return *why = "its first line names no columns: say \"" + std::string(column) + "\" as a number, from 1", false;
        }
        const size_t cell = at == std::string_view::npos ? cells.size() - 1 : at;
        if (cell >= cells.size() || !real(cells[cell], &v)) return *why = "line " + std::to_string(line) + " has no number there", false;
        out->push_back(v);
    }
    if (out->empty()) return *why = "it has no values", false;
    return true;
}

}  // namespace blit
