// Projection boxes (Lerner, CHI 2020; Babylonian programming's examples,
// Rauch et al. 2019): a function the cursor is in, and an example call kept
// with it ("# example: fit(xs, deg=3)" in or above it, or in
// .blit/examples.json), run on each pause in typing; beside each of its
// lines the values that line set, one column a pass through it, and what
// it returned. Arrays as their type, shape and range. A language is a
// ProjLanguage (appprojlang.hpp): MATLAB's and Octave's, which shows whole
// scripts too, is in appprojmatlab.cpp; Python's is here. It runs only the
// function it is turned on for, the module's own code with it (its
// `if __name__ == "__main__":` part not), with a five-second limit.
#include <chrono>
#include <memory>
#include <regex>
#include <unistd.h>

#include "appprojbox.hpp"
#include "appprojlang.hpp"
#include "editor.hpp"
#include "doc.hpp"
#include "apppython.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr const char* kTracer = R"PY(import ast, contextlib, dataclasses, io, itertools, json, os, reprlib, signal, sys

path, source, func, at, example = sys.argv[1:6]
at = first = int(at)  # the function's def line, and the line its code begins at
out = {"lines": {}, "more": {}, "error": None}
real = sys.stdout
MOST = 8


def late(*_):
    raise TimeoutError("took longer than 5 s")


signal.signal(signal.SIGALRM, late)
signal.alarm(5)


class Short(reprlib.Repr):
    """A value's start, made without writing out all of a large one."""

    def __init__(self):
        super().__init__()
        self.maxlist = self.maxtuple = self.maxdeque = self.maxarray = self.maxdict = self.maxset = self.maxfrozenset = 20
        self.maxstring = self.maxother = self.maxlong = 100

    def repr_dict(self, x, level):  # (in its own order, not sorted)
        if level <= 0:
            return "{…}"
        some = ["%s: %s" % (self.repr1(k, level - 1), self.repr1(w, level - 1)) for k, w in itertools.islice(x.items(), self.maxdict)]
        return "{%s}" % ", ".join(some + ["…"] * (len(x) > self.maxdict))

    def repr_set(self, x, level):
        if not x or level <= 0:
            return "set()" if not x else "{…}"
        some = [self.repr1(w, level - 1) for w in itertools.islice(x, self.maxset)]
        return "{%s}" % ", ".join(some + ["…"] * (len(x) > self.maxset))

    def repr_frozenset(self, x, level):
        return "frozenset(%s)" % (self.repr_set(x, level) if x else "")

    def repr_instance(self, x, level):
        kind = type(x)
        if isinstance(x, (str, bytes, bytearray)) and len(x) > 100:
            return repr(x[:100])
        if isinstance(x, (list, tuple, dict, set, frozenset)) and len(x) > 100:
            return "<%s of %d>" % (kind.__name__, len(x))
        if dataclasses.is_dataclass(x) and hasattr(kind.__repr__, "__wrapped__"):  # (its own __repr__, not one written for it)
            some = ["%s=%s" % (f.name, self.repr1(getattr(x, f.name), level - 1)) for f in dataclasses.fields(x) if f.repr and level > 0]
            return "%s(%s)" % (kind.__qualname__, ", ".join(some))
        return repr(x)


short = Short()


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
        r = short.repr(v)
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


def begins(text):
    """The line the function's code begins at, as Python counts it: its first decorator's."""
    for node in ast.walk(ast.parse(text)):
        if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)) and node.name == func:
            lines = [node.lineno] + [d.lineno for d in node.decorator_list]
            if min(lines) <= at <= max(lines):
                return min(lines)
    return at


def tracer(frame, event, arg):
    code = frame.f_code
    if code.co_name != func or code.co_filename != path or code.co_firstlineno != first:  # (another class's of that name is another)
        return None
    record(at, ", ".join("%s=%s" % kv for kv in snap(frame).items()))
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
        first = begins(text)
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

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    const size_t a = s.find_first_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a);
}

class ProjPython final : public ProjLanguage {
public:
    ProjPython(TaskRunner& tasks, PythonAccess& python) : tasks_(tasks), python_(python) {}

    // The function the line is in, as its indentation says.
    bool target(const std::string& text, u64 line, ProjTarget* t, std::string* why) override {
        static const std::regex kDef(R"(^(\s*)(?:async\s+)?def\s+([A-Za-z_]\w*)\s*\()");
        const std::vector<std::string_view> lines = str_split(text, '\n');
        constexpr size_t kBlank = ~size_t{0};
        auto indent_of = [](std::string_view s) { return s.find_first_not_of(" \t\r"); };
        // (A comment may be indented as it likes: it ends no function.)
        auto comment = [&](std::string_view s) { return indent_of(s) != kBlank && s[indent_of(s)] == '#'; };
        size_t cur = kBlank;
        for (u64 l = std::min<u64>(line, lines.size() - 1) + 1; l-- > 0;) {
            const std::string said(lines[l]);
            const size_t in = indent_of(said);
            if (in == kBlank || comment(said)) continue;
            std::smatch m;
            if (std::regex_search(said, m, kDef) && (cur == kBlank || in < cur || l == line)) {
                *t = {m[2], l, l, {}};
                for (u64 k = l + 1; k < lines.size(); ++k) {  // (its body: lines indented more, blank ones with them)
                    const size_t bi = indent_of(lines[k]);
                    if (bi == kBlank || (bi <= in && comment(lines[k]))) continue;
                    if (bi <= in) break;
                    t->last = k;
                }
                const size_t here = line < lines.size() ? indent_of(lines[line]) : kBlank;
                if (line <= t->last || here == kBlank || here > in) return true;  // (else a comment after its end)
            }
            if (cur == kBlank || in < cur) cur = in;
        }
        return *why = "Put the cursor in a function (def)", false;
    }

    void run(ProjAsk ask, std::function<void(ProjValues)> done) override {
        const std::string dir = ask.path.substr(0, ask.path.rfind('/'));
        std::string python = python_.python_for(dir);
        if (python.empty()) python = "python3";
        tasks_.job([ask = std::move(ask), done = std::move(done), dir, python](std::stop_token) -> std::function<void()> {
            std::string err, out, tmp = private_tmp(&err);
            if (!tmp.empty()) tmp += "/proj";
            if (tmp.empty() || !fs_mkdirs(tmp, &err) || !fs_write(tmp + "/tracer.py", kTracer, &err) || !fs_write(tmp + "/source.py", ask.text, &err))
                out = "{\"error\": {\"message\": " + json::quoted("cannot write the example's files: " + err) + "}}";
            else
                fs_run(dir, python + " " + sh_word(tmp + "/tracer.py") + " " + sh_word(ask.path) + " " + sh_word(tmp + "/source.py") + " " + sh_word(ask.name) + " " + std::to_string(ask.line + 1) + " " + sh_word(ask.example), &out, 8000);
            return [done, v = values(out, static_cast<u32>(ask.line))] { done(v); };
        });
    }

    u64 pause_ns() const override { return 600'000'000ull; }
    std::string limit() const override { return "run as you pause typing, five seconds at most"; }

private:
    static ProjValues values(const std::string& out, u32 def) {
        ProjValues v;
        json::Doc j;
        if (!j.parse(out)) {
            v.error = "The example did not run (the project's Python, or more than five seconds)";
            v.error_line = def;
            return v;
        }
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
            if (any && line) v.values[line - 1] = said;
        }
        if (const json::Value e = j.root()["error"]; e) {
            v.error = std::string(e["message"].str());
            const i64 line = e["line"].integer();
            v.error_line = line > 0 ? static_cast<u32>(line - 1) : def;
        }
        return v;
    }

    TaskRunner& tasks_;
    PythonAccess& python_;
};

// The example a comment gives in a function or just above it ("# example:
// CALL", "% example: CALL").
std::string example_of(const std::string& text, const ProjTarget& t) {
    static const std::regex kEx(R"(^\s*[#%]+\s*example:\s*(.+)$)");
    const std::vector<std::string_view> lines = str_split(text, '\n');
    for (u64 l = t.line >= 3 ? t.line - 3 : 0; l <= t.last && l < lines.size(); ++l) {
        const std::string said(lines[l]);
        std::smatch m;
        if (std::regex_search(said, m, kEx)) return trim(m[1]);
    }
    return {};
}

constexpr u32 kMostCells = 160;  // of a line's values

}  // namespace

// What is on: heard of each edit, so that the values stay beside their
// lines until they are worked out again.
struct ProjFeature::ProjUi final : EditListener {
    u64 doc = 0;
    Editor* ed = nullptr;     // (listened to while the file is open)
    std::unique_ptr<ProjLanguage> lang;
    std::string func, example, path;
    u64 def = 0;
    u64 run = 0;              // (which run is under way, or was last)
    u64 rev = ~0ull;          // (the text's revision last run on)
    u64 stamp = 0;            // (and the language's word of what it ran with)
    u64 seen_rev = ~0ull;     // (and the last seen, with when: a pause after it runs it)
    u64 seen_ns = 0;
    bool running = false;
    bool commented = false;   // (its example is a comment's, read again at each run)
    ProjValues now;
    std::string waiting;      // said on its first line until there are values
    std::vector<TextEdit> since;  // the edits since the run under way was started
    u64 gen = 0, noted_gen = ~0ull;
    u32 noted_font = ~0u;
    std::vector<GridNote> notes;
    std::vector<std::vector<u32>> cells;

    // A line's place after an edit: false, it has gone.
    static bool moved(const TextEdit& e, u64* line) {
        const u64 down = static_cast<u64>(e.new_end_row) - e.old_end_row;
        if (*line > e.old_end_row || (*line == e.old_end_row && e.start_col == 0 && e.old_end_col == 0 && (e.start_row < e.old_end_row || e.new_end_col == 0))) *line += down;
        else if (*line > e.start_row) return false;
        return true;
    }
    static void move(const TextEdit& e, ProjValues* v) {
        std::map<u32, std::string> to;
        for (auto& [line, said] : v->values)
            if (u64 l = line; moved(e, &l)) to[static_cast<u32>(l)] = std::move(said);
        v->values = std::move(to);
        if (u64 l = v->error_line; moved(e, &l)) v->error_line = static_cast<u32>(l);
    }
    void on_edit(const TextEdit& e) override {
        if (running) since.push_back(e);
        if (e.old_end_row == e.start_row && e.new_end_row == e.start_row) {
            ++gen;  // (the line's length: its values are after its end)
            return;
        }
        move(e, &now);
        (void)moved(e, &def);
        ++gen;
    }
};

ProjFeature::~ProjFeature() = default;

ProjFeature::ProjUi& ProjFeature::ui() {
    if (!proj_) proj_ = std::make_shared<ProjUi>();
    return *proj_;
}

void ProjFeature::off() {
    if (proj_ && proj_->ed && docs_.find_doc(proj_->doc)) proj_->ed->unlisten(proj_.get());
    if (proj_ && proj_->lang) proj_->lang->off();
    proj_ = nullptr;
    status_.redraw();
}

// "Show the values beside the function (projection boxes)": on for the
// function at the cursor (or the script), off if it is on for it already.
void ProjFeature::toggle() {
    Doc& d = *docs_.front_doc();
    const bool matlab = d.has_own_text() && !d.read_only && docs_.doc_language(d) == "matlab";
    if (d.ed.path.empty() || (!matlab && (!d.ed.path.ends_with(".py") || d.nb))) return status_.notify("Projection boxes: a function in a Python, MATLAB or Octave file, or a MATLAB script");
    if (is_remote(d.ed.path)) return status_.notify("Projection boxes run a file on this machine");
    std::unique_ptr<ProjLanguage> lang = matlab ? proj_matlab(tasks_, matlab_, workspace_) : std::make_unique<ProjPython>(tasks_, python_);
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    ProjTarget t;
    std::string why;
    if (!lang->target(text, d.ed.buf.line_of(d.ed.cursor()), &t, &why)) return status_.notify(why);
    if (proj_ && proj_->doc == d.id && proj_->func == t.name) {
        off();
        return status_.notify(matlab ? "Live values off" : "Projection boxes off");
    }
    const std::string full = full_path(d.ed.path);
    auto start = [this, id = d.id, t, full, matlab, lang = std::make_shared<std::unique_ptr<ProjLanguage>>(std::move(lang))](const std::string& ex, bool commented) {
        Doc* now = docs_.find_doc(id);
        if (!now) return;
        off();
        ProjUi& q = ui();
        q.doc = id, q.func = t.name, q.def = t.line, q.example = ex, q.path = full, q.commented = commented;
        q.lang = std::move(*lang);
        q.waiting = q.lang->waiting();
        q.ed = &now->ed;
        now->ed.listen(&q);
        status_.notify((matlab ? "Live values on for " : "Projection boxes on for ") + (t.name.empty() ? full.substr(full.rfind('/') + 1) : t.name + ": " + ex) + " (" + q.lang->limit() + ")");
        run();
    };
    if (t.name.empty()) return start({}, false);
    // Its example: "# example: CALL" in it or just above it, else the project's examples.json.
    if (const std::string said = example_of(text, t); !said.empty()) return start(said, true);
    if (!t.example.empty()) return start(t.example, false);
    const std::string* root = workspace_.open_folder();
    const std::string top = root && full.starts_with(*root + "/") ? *root : full.substr(0, full.rfind('/'));
    const std::string store = top + "/.blit/examples.json", key = full.substr(top.size() + 1) + ":" + t.name;
    std::string kept;
    json::Doc j;
    if (fs_read(store, &kept) && j.parse(kept))
        if (const std::string example(j.root()[key].str()); !example.empty()) return start(example, false);
    status_.ask("An example call of " + t.name + " (kept in .blit/examples.json)", t.name + "(", [start, store, key](const std::string& ex) {
        if (trim(ex).empty()) return;
        std::string had, err;
        fs_read(store, &had);
        json::Doc was;
        json::Writer w;
        w.begin_object();
        if (was.parse(had))
            for (const json::Value v : was.root())
                if (v.key() != key) w.key(v.key()), w.value(v.str());
        w.key(key), w.value(trim(ex));
        w.end_object();
        (void)fs_mkdirs(store.substr(0, store.rfind('/')), &err);  // (what is made in it says if this failed)
        (void)fs_write(store, w.out + "\n", &err);  // (remembered for the next time only)
        start(trim(ex), false);
    });
}

// The function's example (or the script) run on the text as it is now, on a thread.
void ProjFeature::run() {
    if (!proj_) return;
    ProjUi& p = *proj_;
    Doc* d = docs_.find_doc(p.doc);
    if (!d) return off();
    if (p.running) return;
    p.running = true;
    p.rev = d->ed.revision();
    p.stamp = p.lang->stamp();
    p.since.clear();
    std::string text = d->ed.buf.text(0, d->ed.buf.size()), why;
    if (ProjTarget t; p.commented && p.lang->target(text, p.def, &t, &why) && t.name == p.func)  // (its comment may have been edited)
        if (const std::string said = example_of(text, t); !said.empty()) p.example = said;
    // (Turned off, or on for another, while it runs: what it gives is dropped.)
    p.lang->run({p.path, std::move(text), p.func, p.example, p.def}, [this, of = std::weak_ptr<ProjUi>(proj_), run = ++p.run](ProjValues v) {
        const std::shared_ptr<ProjUi> on = of.lock();
        if (!on || on != proj_ || on->run != run) return;
        ProjUi& q = *on;
        q.running = false;
        q.waiting.clear();
        for (const TextEdit& e : q.since) ProjUi::move(e, &v);
        q.since.clear();
        if (v.unfinished) v.values = std::move(q.now.values);  // (typed half way: what the lines gave last stays)
        q.now = std::move(v);
        ++q.gen;
        status_.redraw();
    });
}

// After each frame's events: the text changed, and typing paused a while since, run again.
void ProjFeature::tick() {
    if (!proj_) return;
    ProjUi& p = *proj_;
    Doc* d = docs_.find_doc(p.doc);
    if (!d) return off();
    const u64 rev = d->ed.revision(), now = now_ns();
    if (rev == p.rev) {
        if (!p.running && p.lang->stamp() != p.stamp) run();  // (what it ran with has changed)
        return;
    }
    if (rev != p.seen_rev) p.seen_rev = rev, p.seen_ns = now;
    if (!p.running && p.seen_ns && now - p.seen_ns >= p.lang->pause_ns()) run();
}

int ProjFeature::wait_ms() const {
    if (!proj_ || proj_->running || proj_->seen_rev == proj_->rev || !proj_->seen_ns) return -1;
    const u64 due = proj_->seen_ns + proj_->lang->pause_ns(), now = now_ns();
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
        Font& font = frame_.font();
        auto add = [&](u64 line, const std::string& said, Ink ink) {
            if (line >= d->ed.buf.line_count()) return;
            TextBox box;
            const u32 width = width_of(said);
            box.resize(std::min(width, kMostCells), 1);
            put(box, font, 0, 0, said, ink);
            if (width > kMostCells) put(box, font, kMostCells - 1, 0, "\xE2\x80\xA6", ink);
            p.cells.push_back(std::move(box.cells));
            const u64 start = d->ed.buf.line_start(line);
            p.notes.push_back({line, d->ed.col_between(start, d->ed.line_end(line)) + 3, nullptr, static_cast<u32>(p.cells.back().size())});
        };
        for (const auto& [line, said] : p.now.values)
            if (p.now.error.empty() || line != p.now.error_line) add(line, said, ink::kMuted);
        if (!p.now.error.empty()) add(p.now.error_line, "\xE2\x9C\x97 " + p.now.error, ink::kError);
        if (!p.waiting.empty()) add(p.def, p.waiting, ink::kMuted);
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
    tasks_.settle_until([&] {
        tick();
        const Doc* d = proj_ ? docs_.find_doc(proj_->doc) : nullptr;
        return !d || (!proj_->running && proj_->rev == d->ed.revision() && proj_->stamp == proj_->lang->stamp());
    }, 30'000);
    if (!proj_) return "off";
    std::string out;
    std::map<u64, std::string> by;
    const ProjValues& v = proj_->now;
    for (const auto& [line, said] : v.values)
        if (v.error.empty() || line != v.error_line) by[line] = said;
    if (!v.error.empty()) by[v.error_line] = "x " + v.error;
    for (const auto& [line, said] : by) out += (out.empty() ? "" : " | ") + std::to_string(line + 1) + ": " + said;
    return out.empty() ? "none" : out;
}

}  // namespace blit
