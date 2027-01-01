// "Step through the compiler's passes…": the front file compiled with its
// own command and the IR recorded after every pass (irpasses.hpp), then two
// tabs beside it. The list has every pass that ran, those that changed
// nothing dimmed, the others with how many lines they added and removed; the
// tab beside it has the IR after the pass the list's cursor is on, the lines
// that pass added and removed marked, or, with a step marked in the list,
// what changed between the two. The IR's tab is an IR tab like any other
// (AsmTab): its lines go with the source's, and its names are gone to.
//
// In the list, up and down go through the passes, ]p and [p to the next that
// changed something, m compares with the step it is on, Enter goes to the
// IR; there, ]c and [c go through the changes and ]p and [p through the
// passes. An IR's own file is run through its tool's passes (the command its
// RUN line has, or one asked for); a recording made elsewhere is read as it is.
#include "apppasses.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "asm.hpp"
#include "asmtab.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "isa.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "simrun.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kHead = 4;  // the list's lines above its rows

std::string leaf(const std::string& path) { return std::string(path_base(path)); }
std::string counted(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// Text in runs of one style each, as view_fill takes it.
struct Styled {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    void add(u8 st, std::string_view s) {
        if (s.empty()) return;
        if (style.empty() || style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    }
};

std::string recording(const std::string& path) { return "Recording the passes of " + leaf(path) + "\xE2\x80\xA6"; }

}  // namespace

PassesFeature::Stepper* PassesFeature::of(u64 list) {
    for (Stepper& s : all_)
        if (s.list == list) return &s;
    return nullptr;
}

// The one the tab in front is of: its list, its IR, or its file.
PassesFeature::Stepper* PassesFeature::front() {
    const u64 id = docs_.front_doc() ? docs_.front_doc()->id : 0;
    for (Stepper& s : all_)
        if (id && (s.list == id || s.ir == id || s.source == id) && (panels_.tab_open(s.list) || panels_.tab_open(s.ir))) return &s;
    return nullptr;
}

PassesFeature::Stepper* PassesFeature::front_said() {
    Stepper* const s = front();
    if (!s) return status_.notify("No passes recorded of this file: Step through the compiler's passes first"), nullptr;
    if (!s->record) return status_.notify(s->asking ? "The passes are still being recorded" : "No passes were recorded: the list says why"), nullptr;
    sync();  // (its list's cursor may have moved since the last frame)
    return s;
}

std::string PassesFeature::unit_name(const Stepper& s, u32 unit) const {
    if (unit == ~0u) return "the whole file";
    const std::string& n = s.record->units[unit].name;
    return n.empty() ? "what is in no function" : demangle_names(n);
}

// ---------------------------------------------------------------- recorded

void PassesFeature::open(Compile compile, const std::string& which) {
    Doc* d = docs_.front_doc();
    if (!d) return;
    if (d->asmv) {  // (its IR or its assembly in front: the file's)
        const u64 source = d->asmv->source;
        if (Pane* const p = layout_.tab_split(source)) input_.keys_back(p), docs_.show_doc(source);
        d = docs_.find_doc(source);
    } else if (const Stepper* const s = of(d->id)) {
        if (Pane* const p = layout_.tab_split(s->source)) input_.keys_back(p), docs_.show_doc(s->source);
        d = docs_.find_doc(s->source);
    }
    if (!d) return status_.notify("Its file is no longer open");
    if (!d->has_own_text() || d->read_only) return status_.notify("Not a file a compiler can be run on");
    if (d->ed.path.empty()) return status_.notify("The passes are recorded of the file on disk: save it first");
    const u64 id = d->id;
    const std::string text = d->ed.buf.text(0, std::min<u64>(d->ed.buf.size(), 1u << 20)), name = leaf(d->ed.path);
    for (const PassRecorder* by : pass_recorders())
        if (by->recorded(name, text)) return start(*d, *by, {}, {});
    if (const IrAdapter* const ir = ir_adapter(docs_.doc_language(*d))) {
        for (const PassRecorder* by : pass_recorders()) {
            if (by->ir != ir->lang || !by->tool_command) continue;
            std::string host, there;
            const std::string path = full_path(d->ed.path), file = split_remote(path, &host, &there) ? there : path;
            std::string run = pass_run_line(*by, text, file);
            if (run.empty()) run = by->tool_default + " " + sh_word(file);
            return status_.ask("Record the passes of", run, [this, id, by, compile](const std::string& command) {
                if (Doc* const doc = docs_.find_doc(id); doc && !str_trim(command).empty()) start(*doc, *by, compile, command);
            });
        }
        return status_.notify(ir->name + " is recorded as its source file is compiled, or read from the compiler's own dumps");
    }
    std::vector<const PassRecorder*> recorders;
    std::vector<std::string> items;
    size_t at = 0;
    for (const PassRecorder* by : pass_recorders()) {
        if (!which.empty() && by->name.starts_with(which)) return start(*d, *by, std::move(compile), {});
        if (by->name == last_) at = items.size();
        recorders.push_back(by);
        items.push_back(by->name);
    }
    status_.find_preview_item("Step through", std::move(items), at, nullptr, [this, id, recorders, compile = std::move(compile)](int i) {
        if (i < 0 || static_cast<size_t>(i) >= recorders.size()) return;
        last_ = recorders[static_cast<size_t>(i)]->name;
        if (Doc* const doc = docs_.find_doc(id)) start(*doc, *recorders[static_cast<size_t>(i)], compile, {});
    }, nullptr);
}

void PassesFeature::start(Doc& d, const PassRecorder& by, Compile compile, std::string tool) {
    Stepper* s = nullptr;
    for (Stepper& x : all_)
        if (x.source == d.id) s = &x;
    if (!s) s = &all_.emplace_back();
    if (s->by != &by) s->record = s->had = nullptr, s->unit = ~0u, s->from = kBefore;
    s->source = d.id;
    s->path = full_path(d.ed.path);
    s->by = &by;
    s->compile = std::move(compile);
    s->tool = std::move(tool);
    s->line = static_cast<u32>(d.ed.buf.line_of(d.ed.cursor()) + 1);
    tabs(*s);
    record(*s);
}

// Its two tabs, each in a split of its own to the right of the file's (those it has are kept).
void PassesFeature::tabs(Stepper& s) {
    Pane* const home = layout_.tab_split(s.source);
    if (!home) return;
    auto pane = [&](Pane* beside, float share) {
        Pane* const into = layout_.split_beside(beside);
        if (into && into != home) layout_.split_share(into, share);
        return into ? into : home;
    };
    auto tab = [&](Pane* into) {
        layout_.split_lend(into);
        Doc* const d = docs_.new_doc();
        d->read_only = true;
        return d;
    };
    Pane* list = panels_.tab_open(s.list) ? layout_.tab_split(s.list) : nullptr;
    if (!list) {
        list = pane(home, 0.36f);
        Doc* const d = tab(list);
        d->no_numbers = true;
        d->title = "Passes: " + leaf(s.path);
        s.list = d->id;
        docs_.show_doc(s.list);
        input_.keys_back(home);
    }
    if (!panels_.tab_open(s.ir)) {
        Doc* const d = tab(pane(list, 0.36f));
        d->title = "IR: " + leaf(s.path);
        d->asmv = std::make_shared<AsmTab>();
        d->asmv->source = s.source;
        d->asmv->path = s.path;
        d->asmv->kind = AsmKind::kIr;
        d->asmv->ir = ir_adapter(s.by->ir);
        d->asmv->remake = [this, id = s.list] {
            if (Stepper* const x = of(id)) record(*x);
        };
        s.ir = d->id;
        s.shown = ~0u;
        docs_.show_doc(s.ir);
        input_.keys_back(home);
    }
    layout_.tab_shown_there(s.ir);
    input_.keys_back(list);
    docs_.show_doc(s.list);
}

void PassesFeature::record(Stepper& s) {
    if (s.asking) return void(s.again = true);
    s.asking = true;
    s.again = false;
    status_.notify(recording(s.path));
    std::string host, there;
    const std::string file = split_remote(s.path, &host, &there) ? there : s.path, dir = file.substr(0, file.find_last_of('/'));
    const u64 id = s.list;
    if (s.compile) {
        return s.compile(s.path, [this, id, host, dir](FileCompile c) {
            Stepper* const x = of(id);
            if (!x) return;
            if (x->tool.empty()) return compiled(*x, std::move(c));
            std::vector<std::string> words = command_words(x->tool);
            if (words.empty()) return failed(*x, "No command to run the passes with.");
            // (Its tool by its name alone: the one in a build of your own, else the PATH's.)
            if (const std::string mine = words[0].find('/') == std::string::npos ? c.own.tool(words[0]) : std::string(); !mine.empty()) words[0] = mine;
            x->whose = c.own.called(words[0]) + (c.extra.empty() ? "" : " " + options_line(c.extra));
            words.insert(words.end(), c.extra.begin(), c.extra.end());
            run(*x, host, x->by->tool_command(std::move(words)), dir);
        });
    }
    s.whose = "recorded";
    run(s, host, s.by->gather && s.by->recorded(leaf(file), {}) ? s.by->gather(file) : std::vector<std::string>{"cat", file}, dir);
}

// Its compile command found: which compiler of the file's machine makes the
// recording, asked there, then the file compiled by that one.
void PassesFeature::compiled(Stepper& s, FileCompile c) {
    const IrAdapter* const ir = ir_adapter(s.by->ir);
    if (!c.found || !ir) return failed(s, "No compiler command for this file.");
    std::string host, there;
    split_remote(s.path, &host, &there);
    const bool hip = s.path.ends_with(".hip");  // (its driver is ROCm's, which may not be on the PATH)
    std::vector<std::string> look = ir_look_command(*ir, c.command, c.own);
    if (hip) look = with_rocm_path(std::move(look));
    const std::string dir = c.dir;
    tasks_.host_run(host, std::move(look), dir, [this, id = s.list, host, hip, ir, c = std::move(c)](int code, const std::string& out, const std::string& err) {
        Stepper* const x = of(id);
        if (!x) return;
        if (code < 0) return failed(*x, err.empty() ? "The compiler could not be run." : err);
        std::vector<std::string> compile = ir_compiler(*ir, c.command, out, c.own);
        if (compile.empty()) {
            const std::string target = compile_target(c.own.was.empty() ? c.command : c.own.was);
            return failed(*x, (target.empty() ? not_installed(ir->maker, host) : not_installed_quiet(ir->maker, host) + " for " + target) + ".\n" + x->by->name + " are recorded by it: with one there, saving the file shows them here.");
        }
        x->whose = c.own.called(compile[0]) + (c.from.empty() ? std::string() : ", " + leaf(c.from)) + (c.extra.empty() ? "" : ", " + options_line(c.extra));
        compile.insert(compile.end(), c.extra.begin(), c.extra.end());
        std::vector<std::string> make = x->by->command(std::move(compile));
        run(*x, host, hip ? with_rocm_path(std::move(make)) : std::move(make), c.dir);
    });
}

// The command run on the file's machine, and what it recorded read, on a worker.
void PassesFeature::run(Stepper& s, const std::string& host, std::vector<std::string> argv, std::string dir) {
    tasks_.host_run(host, std::move(argv), std::move(dir), [this, id = s.list](int code, const std::string& out, const std::string& err) {
        Stepper* const x = of(id);
        if (!x) return;
        if (code != 0) {  // (from its first error on: before that, it may say which of the options it had no use for)
            const std::string& said = err.empty() ? out : err;
            const size_t error = said.find("error:"), line = error == std::string::npos ? error : said.rfind('\n', error);
            return failed(*x, said.empty() ? code < 0 ? "The compiler could not be run." : "The compiler failed." : line == std::string::npos ? said : said.substr(line + 1));
        }
        std::string host_of, there;
        const std::string file = split_remote(x->path, &host_of, &there) ? there : x->path;
        tasks_.job([this, id, by = x->by, file, out](std::stop_token) -> std::function<void()> {
            auto r = std::make_shared<const PassRecord>(pass_read(*by, out, file));
            return [this, id, r = std::move(r)] {
                if (Stepper* const y = of(id)) made(*y, r);
            };
        });
    }, true);
}

void PassesFeature::failed(Stepper& s, const std::string& why) {
    s.asking = false;
    status_.unnotify(recording(s.path));
    if (s.record) s.had = std::exchange(s.record, nullptr);
    s.rows.clear();
    s.hunks.clear();
    s.shown = ~0u;
    panels_.view_fill(s.list, why, {0}, {4}, 0, 0);
    if (Doc* const d = docs_.find_doc(s.ir); d && d->asmv) {
        d->asmv->line.clear();
        d->line_signs.clear();
        panels_.view_fill(s.ir, "(no IR recorded)", {0}, {4}, 0, 0);
    }
    if (std::exchange(s.again, false)) record(s);
}

void PassesFeature::made(Stepper& s, std::shared_ptr<const PassRecord> r) {
    if (r->units.empty() || (r->steps.size() < 2 && r->stopped.empty())) return failed(s, "No pass was recorded: " + (s.whose.empty() ? std::string("the compiler") : s.whose) + " printed no IR.");
    s.asking = false;
    status_.unnotify(recording(s.path));
    // (Made again: the same function, and the same pass, by how many of its name came before it.)
    if (s.record) s.had = std::move(s.record);
    s.record = std::move(r);
    const std::shared_ptr<const PassRecord> had = std::exchange(s.had, nullptr);
    const PassRecord& now = *s.record;
    if (had) {
        const std::string name = s.unit == ~0u ? std::string() : had->units[s.unit].name;
        if (s.unit != ~0u) {
            const auto it = std::ranges::find(now.units, name, &PassUnit::name);
            s.unit = it == now.units.end() ? ~0u : static_cast<u32>(it - now.units.begin());
        }
        auto same = [&](u32 step) -> u32 {
            if (step == kBefore || !step) return step;
            const std::string& pass = had->steps[step].name;
            auto nth = std::ranges::count(had->steps.begin(), had->steps.begin() + step, pass, &PassStep::name);
            u32 last = pass_steps_of(now, s.unit).back();  // (no more there: where its passes end)
            for (u32 k = 1; k < now.steps.size(); ++k)
                if (now.steps[k].name == pass) {
                    last = k;
                    if (!nth--) break;
                }
            return last;
        };
        s.step = same(s.step);
        s.from = same(s.from);
    } else {
        s.unit = pass_unit_of_line(now, s.line);
        s.step = pass_next(now, 0, 1, s.unit);
        s.from = kBefore;
    }
    list_fill(s);
    show(s);
    if (!now.stopped.empty()) status_.notify("The compiler stopped in the middle of its passes: the list has those before", 1, now.stopped);
    if (std::exchange(s.again, false)) record(s);
}

// ---------------------------------------------------------------- shown

void PassesFeature::list_fill(Stepper& s) {
    const PassRecord& r = *s.record;
    s.rows = pass_steps_of(r, s.unit);
    size_t changed = 0;
    for (const u32 k : s.rows) {
        const PassCount c = pass_count(r, k, s.unit);
        changed += c.added || c.removed || !r.steps[k].note.empty();
    }
    Styled t;
    t.add(3, unit_name(s, s.unit) + "\n");
    t.add(4, s.whose + "\n");  // (a line of its own: a narrow split would cut it off after a function's name)
    t.add(4, counted(s.rows.size() - 1, "pass", "passes") + ", " + std::to_string(changed) + (s.unit == ~0u ? " changed something" : " changed it"));
    t.add(4, s.from == kBefore ? "\n" : "; compared with " + std::to_string(s.from) + "\n");
    t.add(0, "\n");
    i64 at = kHead;
    for (size_t row = 0; row < s.rows.size(); ++row) {
        const u32 k = s.rows[row];
        const PassStep& p = r.steps[k];
        if (k == s.step) at = static_cast<i64>(kHead + row);
        const PassCount c = pass_count(r, k, s.unit);
        const bool quiet = k && !c.added && !c.removed && p.note.empty();
        const std::string n = std::to_string(k);
        t.add(3, s.from == k ? "\xE2\x97\x8F" : " ");
        t.add(4, std::string(n.size() < 4 ? 4 - n.size() : 0, ' ') + n + "  ");
        t.add(quiet ? 4 : 0, p.name);
        // (Its lines right after its name, as its split may be narrow.)
        if (c.added) t.add(1, " +" + std::to_string(c.added));
        if (c.removed) t.add(2, " -" + std::to_string(c.removed));
        if (!p.note.empty()) t.add(4, "  " + p.note);
        // (What it ran on: its function, where all are listed, and the loop in it.)
        std::string on = p.on;
        if (s.unit == ~0u && p.units.size() == 1) on += (on.empty() ? "" : " in ") + unit_name(s, p.units[0]);
        if (!on.empty()) t.add(4, "  " + on);
        if (!p.detail.empty()) t.add(4, "  " + p.detail);
        if (row + 1 < s.rows.size()) t.add(0, "\n");
    }
    if (!r.stopped.empty()) t.add(2, "\n\nThe compiler stopped here:\n"), t.add(4, r.stopped);
    panels_.view_fill(s.list, std::move(t.text), std::move(t.off), std::move(t.style), at, 0);
}

// The IR tab filled with the step's: the changes marked, the cursor on the
// first of them (or on a line that was searched for).
void PassesFeature::show(Stepper& s, const PassHit* hit) {
    Doc* const d = docs_.find_doc(s.ir);
    s.shown = s.step;
    if (!d || !d->asmv || !s.record) return;
    const PassRecord& r = *s.record;
    const u32 from = s.from != kBefore ? s.from : s.step ? s.step - 1 : 0;
    PassDiff v = pass_diff(r, from, s.step, s.unit, s.with_removed);
    s.hunks = v.hunks;
    i64 line = v.hunks.empty() ? -1 : v.hunks[0];
    if (hit) {
        size_t k = 0;
        for (size_t at = 0; at < v.text.size() && k < v.sign.size(); ++k) {
            const size_t nl = std::min(v.text.find('\n', at), v.text.size());
            if ((!s.step || v.sign[k] == (hit->added ? 1 : 2)) && str_trim(std::string_view(v.text).substr(at, nl - at)) == hit->line) {
                line = static_cast<i64>(k);
                break;
            }
            at = nl + 1;
        }
    }
    if (line < 0) {  // (nothing changed: on the line it was on, the nearest with its text)
        const i64 was = static_cast<i64>(d->ed.buf.line_of(d->ed.cursor()));
        const std::string text = panels_.tab_cursor_text(s.ir);
        size_t at = 0;
        for (i64 k = 0; at <= v.text.size(); ++k) {
            const size_t nl = std::min(v.text.find('\n', at), v.text.size());
            if (std::string_view(v.text).substr(at, nl - at) == text && (line < 0 || std::abs(k - was) < std::abs(line - was))) line = k;
            at = nl + 1;
        }
    }
    d->title = (s.from == kBefore ? std::string() : std::to_string(from) + " \xE2\x86\x92 ") + (s.step ? std::to_string(s.step) + " " + r.steps[s.step].name : r.steps[0].name) + ": " + leaf(s.path);
    const bool none = v.text.empty();
    if (none) v.text = "(no code left in " + unit_name(s, s.unit) + " after this pass)";
    const IrAdapter* const ir = ir_adapter(v.lang);
    d->asmv->line = std::move(v.line);
    d->asmv->places = {};
    if (ir) d->asmv->ir = ir;
    panels_.view_fill(s.ir, std::move(v.text), {0}, {static_cast<u8>(none ? 4 : 0)}, line, 0);
    d->line_signs = std::move(v.sign);
    if (!none && ir) {  // (coloured as its language)
        d->marks.reset();
        code_.set_language(*d, ir->lang);
    }
    status_.redraw();
}

// A step gone to: the list's cursor on it, and its IR shown.
void PassesFeature::go(Stepper& s, u32 step, const PassHit* hit) {
    s.step = step;
    if (Doc* const d = docs_.find_doc(s.list))
        if (const auto it = std::ranges::find(s.rows, step); it != s.rows.end()) {
            d->ed.move_to(d->ed.buf.line_start(kHead + static_cast<u64>(it - s.rows.begin())), false);
            layout_.tab_cursor_shown(s.list);
        }
    show(s, hit);
}

void PassesFeature::sync() {
    std::erase_if(all_, [&](const Stepper& s) { return !panels_.tab_open(s.list) && !panels_.tab_open(s.ir); });
    for (Stepper& s : all_) {
        const Doc* const d = s.record ? docs_.find_doc(s.list) : nullptr;
        if (!d) continue;
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        if (line < kHead || line - kHead >= s.rows.size() || s.rows[line - kHead] == s.shown) continue;
        s.step = s.rows[line - kHead];
        show(s);
    }
}

// ---------------------------------------------------------------- commands

void PassesFeature::step(int by) {
    Stepper* const s = front_said();
    if (!s) return;
    const u32 to = pass_next(*s->record, s->step, by, s->unit);
    if (to == s->step) return status_.notify(by > 0 ? "No later pass changed anything" : "No earlier pass changed anything");
    go(*s, to);
}

void PassesFeature::against() {
    Stepper* const s = front_said();
    if (!s) return;
    std::vector<std::string> items{"The step before it"};
    std::vector<u32> steps{kBefore};
    size_t at = 0;
    for (const u32 k : s->rows) {
        const PassCount c = pass_count(*s->record, k, s->unit);
        if (k && !c.added && !c.removed && k != s->from) continue;  // (the same IR as after the one before)
        if (k == s->from) at = items.size();
        items.push_back(std::to_string(k) + "  " + s->record->steps[k].name);
        steps.push_back(k);
    }
    status_.find_preview_item("Compare the IR after " + std::to_string(s->step) + " " + s->record->steps[s->step].name + " with", std::move(items), at, nullptr, [this, id = s->list, steps](int i) {
        Stepper* const x = of(id);
        if (!x || !x->record || i < 0 || static_cast<size_t>(i) >= steps.size()) return;
        x->from = steps[static_cast<size_t>(i)];
        list_fill(*x);
        show(*x);
    }, nullptr);
}

void PassesFeature::find() {
    Stepper* const s = front_said();
    if (!s) return;
    const std::string line = panels_.tab_in_front(s->ir) ? std::string(str_trim(panels_.tab_cursor_text(s->ir))) : std::string();
    status_.ask("Which pass added or removed a line with", line, [this, id = s->list](const std::string& text) -> std::string {
        Stepper* const x = of(id);
        if (!x || !x->record || str_trim(text).empty()) return {};
        std::vector<PassHit> hits = pass_find(*x->record, text, x->unit);
        const bool all = hits.empty() && x->unit != ~0u;  // (not in this function: in any)
        if (all) hits = pass_find(*x->record, text);
        if (hits.empty()) return "No pass added or removed a line with " + text + ", and there was none before them";
        auto to = [this, id, all](const PassHit& h) {
            Stepper* const y = of(id);
            if (!y || !y->record || h.step >= y->record->steps.size()) return;
            y->from = kBefore;
            if (all) y->unit = h.unit;
            y->step = h.step;
            list_fill(*y);
            go(*y, h.step, &h);
        };
        if (hits.size() == 1) return to(hits[0]), std::string();
        std::vector<std::string> items;
        for (const PassHit& h : hits)
            items.push_back((h.step ? (h.added ? "+ " : "- ") + std::to_string(h.step) + " " + x->record->steps[h.step].name : "there before the passes") + (x->unit == ~0u || all ? " (" + unit_name(*x, h.unit) + ")" : "") + ": " + h.line);
        status_.choose(counted(hits.size(), "change", "changes") + " of a line with " + text, std::move(items), [hits, to](int i) {
            if (i >= 0 && static_cast<size_t>(i) < hits.size()) to(hits[static_cast<size_t>(i)]);
        });
        return {};
    });
}

void PassesFeature::function() {
    Stepper* const s = front_said();
    if (!s) return;
    std::vector<std::string> items{"The whole file"};
    std::vector<u32> units{~0u};
    size_t at = 0;
    for (u32 u = 0; u < s->record->units.size(); ++u) {
        const PassUnit& unit = s->record->units[u];
        if (unit.texts.empty()) continue;
        if (u == s->unit) at = items.size();
        items.push_back(unit_name(*s, u));
        units.push_back(u);
    }
    status_.find_preview_item("The passes of", std::move(items), at, nullptr, [this, id = s->list, units](int i) {
        Stepper* const x = of(id);
        if (!x || !x->record || i < 0 || static_cast<size_t>(i) >= units.size()) return;
        x->unit = units[static_cast<size_t>(i)];
        const std::vector<u32> rows = pass_steps_of(*x->record, x->unit);
        if (!std::ranges::contains(rows, x->step)) x->step = pass_next(*x->record, 0, 1, x->unit);
        list_fill(*x);
        show(*x);
    }, nullptr);
}

void PassesFeature::removed() {
    Stepper* const s = front_said();
    if (!s) return;
    s->with_removed = !s->with_removed;
    status_.notify(s->with_removed ? "The lines a pass removed, in their places" : "Only the lines there are after the pass");
    show(*s);
}

// The next change in the IR tab, or the one before.
void PassesFeature::hunk(Stepper& s, int by) {
    Doc* const d = docs_.find_doc(s.ir);
    if (!d) return;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    u64 to = ~0ull;
    for (const u32 h : s.hunks) {
        if (by > 0 && h > line) {
            to = h;
            break;
        }
        if (by < 0 && h < line) to = h;
    }
    if (to == ~0ull) return status_.notify(s.hunks.empty() ? "This pass changed nothing here" : by > 0 ? "The last change: ]p goes to the next pass" : "The first change: [p goes to the pass before");
    d->ed.move_to(d->ed.buf.line_start(to), false);
    docs_.cursor_shown();
    status_.redraw();
}

bool PassesFeature::key(const SDL_KeyboardEvent& k) {
    const Doc* const d = docs_.front_doc();
    if (!d || !d->read_only || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    Stepper* s = nullptr;
    for (Stepper& x : all_)
        if (x.record && (x.list == d->id || x.ir == d->id)) s = &x;
    if (!s || !panels_.view_keys()) return bracket_ = 0, false;
    const bool list = s->list == d->id;
    if (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) {
        bracket_ = k.key == SDLK_RIGHTBRACKET ? ']' : '[';
        return panels_.key_taken(), true;
    }
    const char bracket = std::exchange(bracket_, 0);
    if (bracket && (k.key == SDLK_C || k.key == SDLK_P)) {
        panels_.key_taken();
        if (k.key == SDLK_P || list) step(bracket == ']' ? 1 : -1);
        else hunk(*s, bracket == ']' ? 1 : -1);
        return true;
    }
    if (bracket || !list) return false;
    if (k.key == SDLK_M) {
        panels_.key_taken();
        sync();
        s->from = s->from == s->step ? kBefore : s->step;
        list_fill(*s);
        show(*s);
        return true;
    }
    if (k.key == SDLK_RETURN) {
        if (Pane* const p = layout_.tab_split(s->ir)) input_.keys_back(p), docs_.show_doc(s->ir);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- the tests

bool PassesFeature::busy() const {
    return std::ranges::any_of(all_, &Stepper::asking);
}

// The list's heading and the steps that changed something, the step it is on
// between > and <; "all", every step; "ir", the IR tab's changes, each with
// its sign and the source's line; "why", what the list says in place of steps.
std::string PassesFeature::dump(const std::string& arg) {
    Stepper* const s = front();
    if (!s) return "no passes";
    if (!s->record) return panels_.tab_text(s->list);
    const PassRecord& r = *s->record;
    std::string out;
    if (arg == "ir") {
        const Doc* const d = docs_.find_doc(s->ir);
        if (!d || !d->asmv) return "no IR";
        out = d->title;
        for (size_t k = 0; k < d->line_signs.size() && k < d->ed.buf.line_count(); ++k)
            if (d->line_signs[k]) {
                const std::string l = d->ed.buf.text(d->ed.buf.line_start(k), d->ed.line_end(k) - d->ed.buf.line_start(k));
                out += std::string("\n") + (d->line_signs[k] == 1 ? "+" : "-") + (d->asmv->line[k] ? std::to_string(d->asmv->line[k]) : "") + " " + std::string(str_trim(l));
            }
        return out;
    }
    out = unit_name(*s, s->unit) + " (" + s->whose + ") " + std::to_string(s->rows.size() - 1) + (s->from == kBefore ? "" : " from " + std::to_string(s->from)) + ":";
    for (const u32 k : s->rows) {
        const PassCount c = pass_count(r, k, s->unit);
        const bool changed = c.added || c.removed || !r.steps[k].note.empty();
        if (arg != "all" && !changed && k != s->step) continue;
        const std::string one = r.steps[k].name + (c.added || c.removed ? "+" + std::to_string(c.added) + "-" + std::to_string(c.removed) : changed ? "?" : "");
        out += k == s->step ? " >" + one + "<" : " " + one;
    }
    return out;
}

}  // namespace blit
