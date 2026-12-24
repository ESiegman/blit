// Values in the text (valuedecode.hpp): in the hover, a literal in every base,
// as a floating-point number's parts, its bytes swapped, the time it counts
// to; Base64 and JWTs decoded; "Change the value here in any form…" (or a
// click on a row of the hover) has one of those typed anew and writes the
// text's own form of it back. What a JWT or Base64 holds is not kept among
// the answers, nor said in a message. "Cycle the number's base" writes the
// literal at the cursor in the next base (0x10, 16, 0b10000, 0o20, Verilog's
// 8'hFF, 8'd255 ... the same way); and a calculator: "Calculate…" (or Vim's
// :Calc EXPR) works an expression out, its answer listed in decimal, hex
// and binary, Enter putting the one chosen in at the cursor.
#include <ctime>

#include "appnumber.hpp"
#include "calc.hpp"
#include "doc.hpp"
#include "valuedecode.hpp"
#include "vim.hpp"

namespace blit {

namespace {

bool c_like(const std::string& lang) {
    return lang == "c" || lang == "cpp" || lang == "cuda" || lang == "hip" || lang == "objc" || lang == "glsl" || lang == "hlsl" || lang == "metal" || lang == "opencl";
}

// How far local time is ahead of UTC then, in seconds.
i64 local_ahead(i64 utc) {
    const std::time_t t = static_cast<std::time_t>(utc);
    std::tm tm{};
    return localtime_r(&t, &tm) ? static_cast<i64>(tm.tm_gmtoff) : 0;
}

ValueAsk ask_of(const std::string& lang, bool wanted) {
    return {c_like(lang), wanted, static_cast<i64>(std::time(nullptr)), local_ahead};
}

// The line a place is on, and where it starts; false: longer than is looked
// at (a token with many claims is a few thousand bytes).
constexpr u64 kLongest = 64 << 10;
bool line_at(const Editor& ed, u64 off, std::string* text, u64* start) {
    const u64 line = ed.buf.line_of(off), end = ed.line_end(line);
    *start = ed.buf.line_start(line);
    if (end - *start > kLongest) return false;
    *text = ed.buf.text(*start, end - *start);
    return true;
}

}  // namespace

ValueHover NumberFeature::hover(u64 off) const {
    const Doc& d = *docs_.front_doc();
    if (d.drawn_over() || off >= d.ed.buf.size()) return {};
    std::string text;
    u64 start = 0;
    DecodedValue v;
    if (!line_at(d.ed, off, &text, &start) || off - start >= text.size() || !value_decode(text, static_cast<size_t>(off - start), ask_of(docs_.front_language(), false), &v)) return {};
    ValueHover out{start + v.start, start + v.end, {}};
    for (ValueRow& r : v.rows) out.rows.push_back({std::move(r.text), d.read_only ? -2 : r.form, r.muted});
    return out;
}

void NumberFeature::edit() { edit(docs_.front_doc()->ed.cursor(), -1); }

void NumberFeature::edit(u64 off, int form) {
    const Doc& d = *docs_.front_doc();
    if (d.read_only || d.drawn_over()) return status_.notify("This tab cannot be changed");
    std::string text;
    u64 start = 0;
    DecodedValue v;
    if (!line_at(d.ed, off, &text, &start)) return status_.notify("This line is too long to look for a value in");
    if (!value_decode(text, static_cast<size_t>(off - start), ask_of(docs_.front_language(), true), &v)) return status_.notify("No number, Base64 or JWT at the cursor");
    const u64 doc = d.id, revision = d.ed.revision();
    if (form >= 0) return form_typed(doc, revision, off, form);
    // (Its values beside the names, not in them: a row chosen is kept for
    // "Repeat the last command", what a token says is not.)
    std::vector<std::string> names, values;
    for (const ValueForm& f : v.forms) names.push_back(f.name), values.push_back(f.text);
    status_.choose(v.kind == DecodedValue::kNumber ? "Change the number as" : v.kind == DecodedValue::kJwt ? "Change the JWT's" : "Change the Base64's", std::move(names), [this, doc, revision, off](int i) {
        if (i >= 0) form_typed(doc, revision, off, i);
    });
    status_.find_notes(std::move(values));
}

// One of its forms, asked for in a line that starts as it is now.
void NumberFeature::form_typed(u64 doc, u64 revision, u64 off, int form) {
    // The value again, as long as the text is the one it was read in.
    const auto read = [this, doc, revision, off](std::string* text, u64* start, DecodedValue* v, ValueAsk* ask) -> Doc* {
        Doc* d = docs_.find_doc(doc);
        if (!d || d != docs_.front_doc() || d->read_only || d->ed.revision() != revision) return nullptr;
        *ask = ask_of(docs_.front_language(), true);
        return line_at(d->ed, off, text, start) && value_decode(*text, static_cast<size_t>(off - *start), *ask, v) ? d : nullptr;
    };
    std::string text;
    u64 start = 0;
    DecodedValue v;
    ValueAsk how;
    if (!read(&text, &start, &v, &how) || static_cast<size_t>(form) >= v.forms.size()) return status_.notify("The text has changed: nothing was written", 1);
    const ValueForm& f = v.forms[static_cast<size_t>(form)];
    status_.ask(v.secret() ? "New " + f.name : f.name, f.text, [this, read, form](const std::string& typed) {
        std::string line, now, why;
        u64 from = 0;
        DecodedValue was;
        ValueAsk ask;
        Doc* d = read(&line, &from, &was, &ask);
        if (!d) return status_.notify("The text has changed: nothing was written", 1);
        if (!value_encode(line, was, static_cast<size_t>(form), typed, ask, &now, &why)) return status_.notify("Not changed: " + why, 1);
        if (now == std::string_view(line).substr(was.start, was.end - was.start)) return;
        d->ed.replace(from + was.start, from + was.end, now);
        d->ed.move_to(from + was.start, false);
        docs_.vim_attach();
        status_.redraw();
        if (was.kind == DecodedValue::kJwt) status_.notify("Changed. The token's signature no longer matches: it has to be signed again");
    }, v.secret() ? AskKeep::kNever : AskKeep::kKeep);
}

void NumberFeature::cycle() {
    Doc& d = *docs_.front_doc();
    if (d.read_only) return;
    Editor& ed = d.ed;
    const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), ls = ed.buf.line_start(line), le = ed.line_end(line);
    const std::string text = ed.buf.text(ls, le - ls);
    NumberLit n;
    const bool c = c_like(docs_.front_language());
    // (At the cursor; else the first one after it on the line, as Ctrl-A finds one.)
    bool found = number_at(text, static_cast<size_t>(cur - ls), &n, c);
    for (size_t at = static_cast<size_t>(cur - ls); !found && at < text.size(); ++at)
        if (text[at] >= '0' && text[at] <= '9' && (at == 0 || !std::isalnum(static_cast<u8>(text[at - 1])))) found = number_at(text, at, &n, c);
    if (!found) return status_.notify("No number at the cursor");
    if (n.is_float) return status_.notify("A floating-point number is written in decimal only");
    const std::string next = number_next_base(n, c);
    ed.replace(ls + n.start, ls + n.end, next);
    ed.move_to(ls + n.start, false);
    docs_.vim_attach();
    status_.redraw();
}

void NumberFeature::calc_open(const std::string& expr) {
    auto answer = [this](const std::string& typed) {
        CalcValue v;
        std::string why;
        if (!calc_eval(typed, &v, &why)) return status_.notify("Calculate: " + why, 1);
        std::vector<std::string> rows = calc_rows(v);
        const u64 doc = docs_.front_doc()->id;
        status_.notify(typed + " = " + rows[0]);
        status_.find_preview_item(typed + " =", rows, 0, nullptr, [this, doc, rows](int i) {
            Doc* d = docs_.find_doc(doc);
            if (!d || d != docs_.front_doc() || i < 0 || static_cast<size_t>(i) >= rows.size() || d->read_only) return;
            docs_.paste(rows[static_cast<size_t>(i)]);
            status_.redraw();
        }, nullptr);
    };
    if (!expr.empty()) return answer(expr);
    status_.ask("Calculate", {}, answer);
}

}  // namespace blit
