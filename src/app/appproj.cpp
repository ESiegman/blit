// Projection boxes for Python (Lerner, CHI 2020; Babylonian programming's
// examples, Rauch et al. 2019): a function the cursor is in, and an example
// call kept with it ("# example: fit(xs, deg=3)" in or above it, or in
// .blit/examples.json), run on each pause in typing; beside each of its
// lines the values that line set, one column a pass through it, and what
// it returned. Arrays as their dtype, shape and range. It runs only on the
// function it is turned on for, the module's own code with it (its
// `if __name__ == "__main__":` part not), with a five-second limit.
#include <chrono>
#include <filesystem>
#include <memory>
#include <regex>
#include <unistd.h>

#include "appprojbox.hpp"
#include "doc.hpp"
#include "apppython.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr const char* kTracer = R"PY(import contextlib, io, json, os, signal, sys

path, source, func, example = sys.argv[1:5]
out = {"lines": {}, "more": {}, "error": None}
real = sys.stdout
MOST = 8


def late(*_):
    raise TimeoutError("took longer than 5 s")


signal.signal(signal.SIGALRM, late)
signal.alarm(5)


def fmt(v):
    try:
        if hasattr(v, "shape") and hasattr(v, "dtype") and not isinstance(v, (int, float, complex)):
            s = "%s%s" % (v.dtype, list(v.shape))
            try:
                if getattr(v, "size", 0) and v.dtype.kind in "biuf":
                    s += " %.4g..%.4g" % (v.min(), v.max())
            except Exception:
                pass
            return s
        r = repr(v)
    except Exception:
        r = "<%s>" % type(v).__name__
    r = " ".join(r.split())
    return r if len(r) <= 40 else r[:39] + "…"


def snap(frame):
    return {k: fmt(v) for k, v in frame.f_locals.items()}


def record(line, said):
    passes = out["lines"].setdefault(str(line), [])
    if len(passes) < MOST:
        passes.append(said)
    else:
        out["more"][str(line)] = out["more"].get(str(line), 0) + 1


state = {}


def local(frame, event, arg):
    was = state.get(id(frame))
    if event in ("line", "return"):
        now = snap(frame)
        if was is not None:
            changed = ["%s=%s" % (k, v) for k, v in now.items() if was[1].get(k) != v]
            if event == "return":
                changed.append("↦ " + fmt(arg))
            record(was[0], ", ".join(changed))
        if event == "line":
            state[id(frame)] = (frame.f_lineno, now)
        else:
            state.pop(id(frame), None)
    return local


def tracer(frame, event, arg):
    if frame.f_code.co_name != func or frame.f_code.co_filename != path:
        return None
    record(frame.f_code.co_firstlineno, ", ".join("%s=%s" % kv for kv in snap(frame).items()))
    return local


def failed(e):
    line = 0
    tb = e.__traceback__
    while tb:
        if tb.tb_frame.f_code.co_filename == path:
            line = tb.tb_lineno
        tb = tb.tb_next
    out["error"] = {"line": line, "message": "%s: %s" % (type(e).__name__, e)}


sys.path.insert(0, os.path.dirname(path) or ".")
os.chdir(os.path.dirname(path) or ".")
ns = {"__name__": "__blit_example__", "__file__": path, "__builtins__": __builtins__}
with open(source, encoding="utf-8") as f:
    text = f.read()
with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
    try:
        exec(compile(text, path, "exec"), ns)
        sys.settrace(tracer)
        try:
            eval(compile(example, "<example>", "eval"), ns)
        finally:
            sys.settrace(None)
    except BaseException as e:
        failed(e)
signal.alarm(0)
real.write(json.dumps(out))
)PY";

// The function the cursor is in (its def's line, from 0, its name, its
// last line), as its indentation says.
bool function_at(const Doc& d, u64 line, u64* def, std::string* name, u64* last) {
    static const std::regex kDef(R"(^(\s*)(?:async\s+)?def\s+([A-Za-z_]\w*)\s*\()");
    auto text_of = [&](u64 l) { return d.ed.buf.text(d.ed.buf.line_start(l), d.ed.line_end(l) - d.ed.buf.line_start(l)); };
    auto indent_of = [](const std::string& s) { return s.find_first_not_of(" \t") == std::string::npos ? ~size_t{0} : s.find_first_not_of(" \t"); };
    const u64 lines = d.ed.buf.line_count();
    size_t cur = ~size_t{0};
    for (u64 l = std::min(line, lines - 1) + 1; l-- > 0;) {
        const std::string t = text_of(l);
        const size_t in = indent_of(t);
        if (in == ~size_t{0}) continue;
        std::smatch m;
        if (std::regex_search(t, m, kDef) && (cur == ~size_t{0} || in < cur || l == line)) {
            *def = l;
            *name = m[2];
            u64 end = l;
            for (u64 k = l + 1; k < lines; ++k) {  // (its body: lines indented more, blank ones with them)
                const std::string b = text_of(k);
                const size_t bi = indent_of(b);
                if (bi == ~size_t{0}) continue;
                if (bi <= in) break;
                end = k;
            }
            *last = end;
            return true;
        }
        if (cur == ~size_t{0} || in < cur) cur = in;
    }
    return false;
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    const size_t a = s.find_first_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a);
}

}  // namespace

struct ProjFeature::ProjUi {
    u64 doc = 0;
    std::string func, example, path;
    u64 def = 0;
    u64 rev = ~0ull;          // (the text's revision last run on)
    u64 seen_rev = ~0ull;     // (and the last seen, with when: a pause after it runs it)
    u64 seen_ns = 0;
    bool running = false;
    std::map<u32, std::string> values;  // (line from 0: what it says)
    std::string error;
    u32 error_line = 0;
    u64 gen = 0, noted_gen = ~0ull;
    u32 noted_font = ~0u;
    std::vector<GridNote> notes;
    std::vector<std::vector<u32>> cells;
    std::vector<std::string> texts;
};

ProjFeature::ProjUi& ProjFeature::ui() {
    if (!proj_) proj_ = std::make_shared<ProjUi>();
    return *proj_;
}

// "Show the values beside the function (projection boxes)": on for the
// function at the cursor, off if it is on for it already.
void ProjFeature::toggle() {
    Doc& d = *docs_.front_doc();
    ProjUi& p = ui();
    if (d.ed.path.empty() || !d.ed.path.ends_with(".py") || d.nb) return status_.notify("Projection boxes: a function in a Python file");
    if (is_remote(d.ed.path)) return status_.notify("Projection boxes run a Python file on this machine");
    u64 def = 0, last = 0;
    std::string name;
    if (!function_at(d, d.ed.buf.line_of(d.ed.cursor()), &def, &name, &last)) return status_.notify("Put the cursor in a function (def)");
    if (p.doc == d.id && p.func == name) {
        proj_ = nullptr;
        status_.redraw();
        return status_.notify("Projection boxes off");
    }
    // Its example: "# example: CALL" in it or just above it, else the project's examples.json.
    std::string example;
    static const std::regex kEx(R"(^\s*#\s*example:\s*(.+)$)");
    for (u64 l = def >= 3 ? def - 3 : 0; l <= last && example.empty(); ++l) {
        const std::string t = d.ed.buf.text(d.ed.buf.line_start(l), d.ed.line_end(l) - d.ed.buf.line_start(l));
        std::smatch m;
        if (std::regex_search(t, m, kEx)) example = trim(m[1]);
    }
    const std::string full = full_path(d.ed.path);
    const std::string* root = workspace_.open_folder();
    const std::string top = root && full.starts_with(*root + "/") ? *root : full.substr(0, full.rfind('/'));
    const std::string store = top + "/.blit/examples.json", key = full.substr(top.size() + 1) + ":" + name;
    if (example.empty()) {
        std::string text;
        json::Doc j;
        if (fs_read(store, &text) && j.parse(text)) example = std::string(j.root()[key].str());
    }
    auto start = [this, id = d.id, name, def, full](const std::string& ex) {
        ProjUi& q = ui();
        q = ProjUi{};
        q.doc = id, q.func = name, q.def = def, q.example = ex, q.path = full;
        status_.notify("Projection boxes on for " + name + ": " + ex + " (run as you pause typing, five seconds at most)");
        run();
    };
    if (!example.empty()) return start(example);
    status_.ask("An example call of " + name + " (kept in .blit/examples.json)", name + "(", [start, store, key](const std::string& ex) {
        if (trim(ex).empty()) return;
        std::string text, err;
        fs_read(store, &text);
        json::Doc j;
        json::Writer w;
        w.begin_object();
        if (j.parse(text))
            for (const json::Value v : j.root())
                if (v.key() != key) w.key(v.key()), w.value(v.str());
        w.key(key), w.value(trim(ex));
        w.end_object();
        (void)fs_mkdirs(store.substr(0, store.rfind('/')), &err);  // (what is made in it says if this failed)
        (void)fs_write(store, w.out + "\n", &err);  // (remembered for the next time only)
        start(trim(ex));
    });
}

// The function's example run on the text as it is now, on a thread.
void ProjFeature::run() {
    if (!proj_) return;
    ProjUi& p = *proj_;
    Doc* d = docs_.find_doc(p.doc);
    if (!d) {
        proj_ = nullptr;
        return;
    }
    if (p.running) return;
    p.running = true;
    p.rev = d->ed.revision();
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    const std::string dir = p.path.substr(0, p.path.rfind('/'));
    std::string python = python_.python_for(dir);
    if (python.empty()) python = "python3";
    std::error_code ec;
    const std::string tmp = std::filesystem::temp_directory_path(ec).string() + "/blit-proj-" + std::to_string(::getpid());
    tasks_.job([this, text, dir, python, tmp, path = p.path, func = p.func, example = p.example](std::stop_token) -> std::function<void()> {
        std::string err, out;
        if (!fs_mkdirs(tmp, &err) || !fs_write(tmp + "/tracer.py", kTracer, &err) || !fs_write(tmp + "/source.py", text, &err))
            out = "{\"error\": " + json::quoted("cannot write in " + tmp + ": " + err) + "}";
        else fs_run(dir, python + " " + sh_word(tmp + "/tracer.py") + " " + sh_word(path) + " " + sh_word(tmp + "/source.py") + " " + sh_word(func) + " " + sh_word(example), &out, 8000);
        return [this, out, path, func] {
            if (!proj_ || proj_->path != path || proj_->func != func) return;
            ProjUi& q = *proj_;
            q.running = false;
            q.values.clear();
            q.error.clear();
            json::Doc j;
            if (!j.parse(out)) {
                q.error = "The example did not run (the project's Python, or more than five seconds)";
                q.error_line = static_cast<u32>(q.def);
            } else {
                for (const json::Value l : j.root()["lines"]) {
                    const u32 line = static_cast<u32>(std::atoi(std::string(l.key()).c_str()));
                    std::string said;
                    bool any = false;
                    for (const json::Value pass : l) {
                        const std::string s(pass.str());
                        any = any || !s.empty();
                        said += (said.empty() ? "" : " \xE2\x94\x82 ") + (s.empty() ? std::string("\xC2\xB7") : s);
                    }
                    if (const i64 more = j.root()["more"][l.key()].integer(); more) said += " \xE2\x94\x82 +" + std::to_string(more) + " more";
                    if (any && line) q.values[line - 1] = said;
                }
                if (const json::Value e = j.root()["error"]; e) {
                    q.error = std::string(e["message"].str());
                    const i64 line = e["line"].integer();
                    q.error_line = line > 0 ? static_cast<u32>(line - 1) : static_cast<u32>(q.def);
                }
            }
            ++q.gen;
            status_.redraw();
            if (Doc* now = docs_.find_doc(q.doc); now && now->ed.revision() != q.rev) q.seen_ns = 0;  // (changed while it ran: again after a pause)
        };
    });
}

// After each frame's events: the text changed, and typing paused a while since, run again.
void ProjFeature::tick() {
    if (!proj_) return;
    ProjUi& p = *proj_;
    Doc* d = docs_.find_doc(p.doc);
    if (!d) {
        proj_ = nullptr;
        return;
    }
    const u64 rev = d->ed.revision(), now = now_ns();
    if (rev == p.rev) return;
    if (rev != p.seen_rev) p.seen_rev = rev, p.seen_ns = now;
    if (!p.running && p.seen_ns && now - p.seen_ns >= 600'000'000ull) run();
}

int ProjFeature::wait_ms() const {
    if (!proj_ || proj_->running || proj_->seen_rev == proj_->rev || !proj_->seen_ns) return -1;
    const u64 due = proj_->seen_ns + 600'000'000ull, now = now_ns();
    return due <= now ? 0 : static_cast<int>((due - now) / 1'000'000 + 1);
}

// The values beside their lines, in the views of the file.
void ProjFeature::marks(FrameDesc& fd) {
    if (!proj_) return;
    ProjUi& p = *proj_;
    Doc* d = docs_.find_doc(p.doc);
    if (!d) return;
    if (p.noted_gen != p.gen || p.noted_font != frame_.font().generation()) {
        p.noted_gen = p.gen;
        p.noted_font = frame_.font().generation();
        p.notes.clear();
        p.cells.clear();
        p.texts.clear();
        Font& font = frame_.font();
        auto add = [&](u64 line, const std::string& said, Ink ink) {
            if (line >= d->ed.buf.line_count()) return;
            TextBox box;
            box.resize(std::min<u32>(width_of(said), 160), 1);
            put(box, font, 0, 0, said, ink);
            p.cells.push_back(std::move(box.cells));
            p.texts.push_back(std::to_string(line + 1) + ": " + said);
            const u64 start = d->ed.buf.line_start(line);
            p.notes.push_back({line, d->ed.col_between(start, d->ed.line_end(line)) + 3, nullptr, static_cast<u32>(p.cells.back().size())});
        };
        for (const auto& [line, said] : p.values)
            if (p.error.empty() || line != p.error_line) add(line, said, ink::kMuted);
        if (!p.error.empty()) add(p.error_line, "\xE2\x9C\x97 " + p.error, ink::kError);
        for (size_t k = 0; k < p.notes.size(); ++k) p.notes[k].cells = p.cells[k].data();
    }
    if (p.notes.empty()) return;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        if (g.doc != p.doc) continue;
        std::vector<GridNote>& notes = notes_[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        for (const GridNote& n : p.notes)
            if (std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.line == n.line; })) notes.push_back(n);
        g.notes = notes;
    }
}

// For the tests: the values shown, once the run under way has ended.
std::string ProjFeature::dump() {
    if (!proj_) return "off";
    tasks_.settle_until([&] { return !proj_ || (!proj_->running && proj_->seen_rev == proj_->rev) || wait_ms() == 0; }, 10'000);
    if (proj_ && wait_ms() == 0) tick();
    tasks_.settle_until([&] { return !proj_ || !proj_->running; }, 10'000);
    if (!proj_) return "off";
    std::string out;
    std::map<u64, std::string> by;
    for (const auto& [line, said] : proj_->values)
        if (proj_->error.empty() || line != proj_->error_line) by[line] = said;
    if (!proj_->error.empty()) by[proj_->error_line] = "x " + proj_->error;
    for (const auto& [line, said] : by) out += (out.empty() ? "" : " | ") + std::to_string(line + 1) + ": " + said;
    return out.empty() ? "none" : out;
}

}  // namespace blit
