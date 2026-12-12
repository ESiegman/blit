// Numbers in code (calc.hpp): a literal's value in every base in the hover
// (and as signed, and as a character); "Cycle the number's base" writes the
// literal at the cursor in the next base (0x10, 16, 0b10000, 0o20, Verilog's
// 8'hFF, 8'd255 ... the same way); and a calculator: "Calculate…" (or Vim's
// :Calc EXPR) works an expression out, its answer listed in decimal, hex
// and binary, Enter putting the one chosen in at the cursor.
#include "app.hpp"
#include "calc.hpp"
#include "vim.hpp"

namespace blit {

namespace {

bool c_like(const std::string& lang) {
    return lang == "c" || lang == "cpp" || lang == "cuda" || lang == "hip" || lang == "objc" || lang == "glsl" || lang == "hlsl" || lang == "metal" || lang == "opencl";
}

}  // namespace

std::vector<std::string> App::number_hover(u64 off) const {
    const Doc& d = *pane_->doc;
    if (d.term || d.image || d.pdf || d.table || d.wave || off >= d.ed.buf.size()) return {};
    const u64 line = d.ed.buf.line_of(off), ls = d.ed.buf.line_start(line), le = d.ed.line_end(line);
    if (le - ls > 4096) return {};
    const std::string text = d.ed.buf.text(ls, le - ls);
    NumberLit n;
    if (!number_at(text, static_cast<size_t>(off - ls), &n, c_like(file_language()))) return {};
    if (!n.is_float && n.value < 10 && n.base == 10) return {};  // (a 0 or a 7: nothing to say)
    return number_views(n);
}

void App::number_cycle() {
    Doc& d = *pane_->doc;
    if (d.read_only) return;
    Editor& ed = d.ed;
    const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), ls = ed.buf.line_start(line), le = ed.line_end(line);
    const std::string text = ed.buf.text(ls, le - ls);
    NumberLit n;
    const bool c = c_like(file_language());
    // (At the cursor; else the first one after it on the line, as Ctrl-A finds one.)
    bool found = number_at(text, static_cast<size_t>(cur - ls), &n, c);
    for (size_t at = static_cast<size_t>(cur - ls); !found && at < text.size(); ++at)
        if (text[at] >= '0' && text[at] <= '9' && (at == 0 || !std::isalnum(static_cast<u8>(text[at - 1])))) found = number_at(text, at, &n, c);
    if (!found) return notify("No number at the cursor");
    if (n.is_float) return notify("A floating-point number is written in decimal only");
    const std::string next = number_next_base(n, c);
    ed.replace(ls + n.start, ls + n.end, next);
    ed.move_to(ls + n.start, false);
    if (cfg_.modal) vim_attach();
    dirty_ = true;
}

void App::calc_open(const std::string& expr) {
    auto answer = [this](const std::string& typed) {
        CalcValue v;
        std::string why;
        if (!calc_eval(typed, &v, &why)) return notify("Calculate: " + why, 1);
        std::vector<std::string> rows = calc_rows(v);
        const u64 doc = pane_->doc->id;
        notify(typed + " = " + rows[0]);
        find_preview_item(typed + " =", rows, 0, nullptr, [this, doc, rows](int i) {
            Doc* d = find_doc(doc);
            if (!d || d != pane_->doc || i < 0 || static_cast<size_t>(i) >= rows.size() || d->read_only) return;
            if (cfg_.modal) {
                vim_attach();
                vim_->set_register('"', rows[static_cast<size_t>(i)], false);
                vim_->keys(d->ed, vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace ? "<C-r>\"" : "p");
                vim_after(Vim::kHandled);
            } else {
                d->ed.insert(rows[static_cast<size_t>(i)]);
                scroll_to_cursor();
            }
            dirty_ = true;
        }, nullptr);
    };
    if (!expr.empty()) return answer(expr);
    find_choose(kFindInput, "Calculate", {}, answer);
}

}  // namespace blit
