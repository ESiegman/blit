// A shader run live (appshader.hpp): a document for each, its lines what is
// run, what is wrong and the inputs, with a slider painted beside each, and
// under them (or beside them, where they would take too much of it) the
// picture. Compiling is a job (shadermake.hpp). Drawing is asked of the
// shader's own program one frame at a time (shaderbox.hpp), the next as the
// last is put on show, so that it goes as fast as the window does and no
// faster, and stands still in a tab nobody sees.
#include "appshader.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <utility>

#include "buildscan.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "font.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "mainqueue.hpp"
#include "pathwatch.hpp"
#include "picture.h"
#include "remote.hpp"
#include "render.hpp"
#include "shaderbox.hpp"
#include "shaderinputs.hpp"
#include "shadermake.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

// Times shader.timeout_ms: for the driver to take a shader (a minute, as it
// comes), and for its first frame, which some drivers finish compiling it in.
constexpr int kLoadTimes = 15, kFirstTimes = 5;
constexpr size_t kScrolled = 40;      // empty lines after the last, so that those behind the picture can be scrolled to
constexpr size_t kMostErrors = 8;     // errors listed in the tab (Problems has them all)
constexpr size_t kPictureStep = 4u << 20;
constexpr int kMostSide = 8192;
constexpr u8 kAccentStyle = 3, kMutedStyle = 4;
constexpr const char* kDot = " \xC2\xB7 ";
#ifdef __APPLE__
constexpr ShaderLang kWant = ShaderLang::kMetal;
#else
constexpr ShaderLang kWant = ShaderLang::kSpirv;
#endif

double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string number(double v, int places) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    return b;
}

std::string seconds_text(int ms) { return number(ms / 1000.0, ms % 1000 ? 1 : 0) + " s"; }

// Text drawn as so many columns.
size_t columns(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (c & 0xC0) != 0x80; }));
}
std::string padded(std::string s, size_t to) {
    if (const size_t n = columns(s); n < to) s.append(to - n, ' ');
    return s;
}

std::string hex(const std::string& bytes) {
    std::string out;
    for (const char c : bytes) out += "0123456789abcdef"[static_cast<u8>(c) >> 4], out += "0123456789abcdef"[static_cast<u8>(c) & 15];
    return out;
}

// One compiled shader: what is run, and its files, gone with it.
struct Code {
    ShaderMade made;
    std::string folder;
    Code() = default;
    Code(const Code&) = delete;
    Code& operator=(const Code&) = delete;
    ~Code() {
        std::error_code no;
        if (!folder.empty()) std::filesystem::remove_all(folder, no);
    }
};

// The pixels, a file the shader's program draws into.
struct Pixels {
    std::string path;
    u8* at = nullptr;
    size_t size = 0;
    Pixels() = default;
    Pixels(const Pixels&) = delete;
    Pixels& operator=(const Pixels&) = delete;
    ~Pixels() { close(); }
    void close() {
        if (at) ::munmap(at, size);
        at = nullptr, size = 0;
    }
    bool room(size_t bytes) {
        if (at && size >= bytes) return true;
        close();
        const size_t want = (bytes / kPictureStep + 1) * kPictureStep;
        ::unlink(path.c_str());  // (one of its own: the program may have the last mapped)
        const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        // (Written, so that a full disk is found out here, not as it is drawn into.)
        const std::string zeros(kPictureStep, '\0');
        bool ok = true;
        for (size_t done = 0; ok && done < want; done += kPictureStep) ok = ::write(fd, zeros.data(), zeros.size()) == static_cast<ssize_t>(zeros.size());
        void* const p = ok ? ::mmap(nullptr, want, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
        ::close(fd);
        if (p == MAP_FAILED) return ::unlink(path.c_str()), false;
        at = static_cast<u8*>(p), size = want;
        return true;
    }
};

struct Given {  // a picture for an input, as the program reads it
    std::string path;
    int w = 0, h = 0;
};

enum class Waits : u8 { kNothing, kStart, kLoad, kDraw };

}  // namespace

struct ShaderFeature::Tab {
    u64 doc = 0;
    std::string path, name, entry;
    std::string folder;  // blit's own, for its files
    u64 made = 0;        // (codes made: their folders' names)
    std::stop_source stop;  // (the compiler at work: saved again, it is let go)
    bool compiling = false;
    std::vector<std::string> sources;
    std::map<std::string, std::unique_ptr<PathWatch>> watches;  // (by path)

    std::shared_ptr<Code> next, loading, now, last;  // compiled and to be loaded; asked for; drawn; and the last that drew
    std::string text;                                // (the lines on show)
    std::string why;                                 // what is wrong, in a line
    std::vector<BuildProblem> errors;
    bool fell_back = false;  // what is loading is the last that worked, after a newer one failed
    bool stopped = false;    // nothing is drawn until it is saved, or asked again
    bool placed = false;     // (the cursor put on its first input)
    std::vector<std::string> listed;  // (the inputs' names, as their lines are)
    u64 set = 0;             // (its problems, in Problems)
    bool offered = false;    // (a compiler's install)

    std::unique_ptr<ShaderBox> box;
    u64 box_number = 0;
    std::string device, lost;
    Waits waits = Waits::kNothing;
    std::vector<ShaderInput> told, inputs;
    std::vector<std::pair<int, std::string>> blocks;
    std::map<std::string, Given> pictures;  // by their inputs' names
    bool pictures_due = false;

    Pixels pixels;
    int ask_w = 0, ask_h = 0;       // the size asked for,
    int drawn_w = 0, drawn_h = 0;   // of the frame there,
    int image_w = 0, image_h = 0;   // and of the one on the GPU
    bool fresh = false;             // a frame has come that is not on show yet
    bool due = false;               // something has changed since the last was asked for
    bool first = false;             // (the frame asked for is a shader's first)
    u32 image = 0, device_gen = 0;
    int part = 1;                   // 1: a pixel each; 2: half of them each way; 4

    bool paused = false;
    double time = 0, asked_at = 0, delta = 0, rate = 0, shown_at = 0, took_ms = 0;
    i64 frame = 0;
    double mouse[4] = {0, 0, 0, 0};
    bool held = false;   // the mouse is down on the picture
    int sliding = -1;    // and on this input's slider

    // Where things were painted (pixels), and which line each is.
    int x = 0, y = 0, w = 0, h = 0;
    int slider_x = 0, slider_w = 0, slider_y = 0, row_h = 0;
    size_t first_input = 0, first_error = 0, lines = 0, value_col = 0, slider_col = 0;

    ~Tab() {
        stop.request_stop();
        box.reset();
        pixels.close();
        next.reset(), loading.reset(), now.reset(), last.reset();
        std::error_code no;
        if (!folder.empty()) std::filesystem::remove_all(folder, no);
    }
    bool toy() const { return now && now->made.toy; }
    bool uses(ShaderAuto a) const {
        return std::ranges::any_of(inputs, [&](const ShaderInput& i) { return i.automatic && i.is == a; });
    }
    bool moves() const {
        return !paused && (uses(ShaderAuto::kTime) || uses(ShaderAuto::kDelta) || uses(ShaderAuto::kFrame) || uses(ShaderAuto::kDate) || (now && now->made.entry.compute));
    }
    bool on_picture(float px, float py) const { return w > 0 && px >= static_cast<float>(x) && px < static_cast<float>(x + w) && py >= static_cast<float>(y) && py < static_cast<float>(y + h); }
    int slider_at(float px, float py) const {
        if (slider_w <= 0 || px < static_cast<float>(slider_x) || px > static_cast<float>(slider_x + slider_w) || py < static_cast<float>(slider_y)) return -1;
        const int i = static_cast<int>(py - static_cast<float>(slider_y)) / std::max(row_h, 1);
        return i < static_cast<int>(inputs.size()) && !inputs[static_cast<size_t>(i)].picture && !on_picture(px, py) ? i : -1;
    }
    // Where the mouse is, in the picture's own pixels (Shadertoy's go up).
    void mouse_to(float px, float py, bool pressed) {
        const double mx = std::clamp((static_cast<double>(px) - x) / std::max(w, 1), 0.0, 1.0) * ask_w;
        double my = std::clamp((static_cast<double>(py) - y) / std::max(h, 1), 0.0, 1.0) * ask_h;
        if (toy()) {
            my = ask_h - my;
            mouse[0] = mx, mouse[1] = my;
            if (pressed) mouse[2] = mx, mouse[3] = my;
        } else {
            mouse[0] = mx, mouse[1] = my, mouse[2] = held ? 1 : 0;
        }
        if (uses(ShaderAuto::kMouse)) due = true;
    }
};

ShaderFeature::ShaderFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame, LayoutAccess& layout)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), frame_(frame), layout_(layout) {}
ShaderFeature::~ShaderFeature() = default;

// ---------------------------------------------------------------- opening

void ShaderFeature::tidy() {
    std::erase_if(tabs_, [&](const auto& t) {
        if (panels_.tab_open(t.first)) return false;
        if (t.second->image && t.second->device_gen == frame_.renderer().device_generation()) frame_.renderer().image_drop(t.second->image);
        if (t.second->set) panels_.problems(&t.second->set, {}, {});
        return true;
    });
}

ShaderFeature::TabPtr ShaderFeature::front() {
    const auto it = docs_.front_doc() ? tabs_.find(docs_.front_doc()->id) : tabs_.end();
    return it == tabs_.end() ? nullptr : it->second;
}

void ShaderFeature::run() {
    tidy();
    if (const TabPtr t = front()) return again(t);
    const std::string path = docs_.front_path();
    if (path.empty() || shader_lang(path) == ShaderLang::kNone)
        return status_.notify("Open a shader first: GLSL (.frag, .comp, .glsl), HLSL (.hlsl), Slang (.slang) or Metal (.metal)", 1);
    if (is_remote(path)) return status_.notify("A shader runs on this machine's GPU: copy the file here first", 1);
    for (const auto& [id, t] : tabs_)
        if (t->path == path) return layout_.tab_shown_there(id), again(t);
    const char* const tmp = std::getenv("TMPDIR");
    std::string folder = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-shader-XXXXXX";
    if (!::mkdtemp(folder.data())) return status_.notify("No folder for the shader's files could be made in " + parent_of(folder), 2);
    Doc* const d = layout_.new_doc_beside();
    auto t = std::make_shared<Tab>();
    t->folder = folder, t->pixels.path = folder + "/pixels";
    t->path = path, t->name = std::string(path_base(path));
    d->title = t->name + " (live)";
    d->read_only = d->no_numbers = d->no_minimap = true;
    d->ed.path.clear();
    d->page_of = path;
    t->doc = d->id;
    tabs_[d->id] = t;
    layout_.tab_shown_there(t->doc);
    t->sources = {path};
    watch(t);  // (from before it is read)
    compile(t);
}

// ---------------------------------------------------------------- compiling

// What the compilers said, in Problems and in the tab.
void ShaderFeature::problems(Tab& t, const std::string& output) {
    BuildScan scan(std::string(path_dir(t.path)));
    scan.feed(output);
    scan.finish();
    t.errors.clear();
    for (const BuildProblem& p : scan.found())
        if (p.severity == 1) t.errors.push_back(p);
    // (Listed without a word: the tab says it, each time it is saved.)
    panels_.problems(&t.set, "Shader: " + t.name, std::move(scan.found()));
}

void ShaderFeature::compile(const TabPtr& t) {
    t->stop.request_stop();
    t->stop = std::stop_source();
    t->compiling = true;
    auto code = std::make_shared<Code>();
    code->folder = t->folder + "/" + std::to_string(++t->made);
    std::error_code no;
    std::filesystem::create_directory(code->folder, no);
    ++busy_;
    fill(*t);
    tasks_.job([this, w = std::weak_ptr<Tab>(t), code, mine = t->stop, path = t->path, entry = t->entry](std::stop_token closing) mutable -> std::function<void()> {
        const std::stop_callback both(closing, [&] { mine.request_stop(); });
        code->made = shader_make(path, entry, kWant, code->folder, mine.get_token());
        return [this, w, code, mine] {
            --busy_;
            const TabPtr tab = w.lock();
            if (!tab || mine.stop_requested() || !panels_.tab_open(tab->doc)) return;
            const ShaderMade& m = code->made;
            tab->compiling = false;
            if (m.sources != tab->sources) tab->sources = m.sources, watch(tab);
            problems(*tab, m.said);
            if (m.ok) {
                tab->next = code, tab->fell_back = false, tab->stopped = false;
                if (!tab->box) start(tab);
                pump(tab);
            } else {
                tab->why = m.why;
                if (m.missing && !tab->offered) tab->offered = true, status_.install_offer(m.missing, "");
            }
            fill(*tab);
        };
    });
}

// Its files watched: saved in blit or by anything else, it is compiled again.
void ShaderFeature::watch(const TabPtr& t) {
    std::erase_if(t->watches, [&](const auto& w) { return std::ranges::find(t->sources, w.first) == t->sources.end(); });
    for (const std::string& path : t->sources) {
        if (t->watches.contains(path)) continue;
        PathWatchSpec spec;
        spec.path = path;
        spec.notify = [this, w = std::weak_ptr<Tab>(t), main = tasks_.main_queue().handle()] {
            (void)main.post([this, w] {
                const TabPtr tab = w.lock();
                if (!tab) return;
                bool changed = false;
                for (const auto& [_, p] : tab->watches) {
                    changed = p->news() || changed;
                    (void)p->take();
                }
                if (changed) compile(tab);
            });
        };
        t->watches[path] = std::make_unique<PathWatch>(std::move(spec));
    }
}

// ---------------------------------------------------------------- the program that draws

void ShaderFeature::start(const TabPtr& t) {
    t->device.clear(), t->lost.clear();
    t->waits = Waits::kStart;
    t->now.reset(), t->loading.reset();
    const auto post = [w = std::weak_ptr<Tab>(t), n = ++t->box_number, main = tasks_.main_queue().handle()](std::function<void(const TabPtr&)> then) {
        (void)main.post([w, n, then = std::move(then)] {
            if (const TabPtr tab = w.lock(); tab && tab->box_number == n && tab->box) then(tab);
        });
    };
    t->box = std::make_unique<ShaderBox>(std::vector<std::string>{program_path(), "--shader-run"},
                                         ShaderBox::Hooks{.line = [this, post](std::vector<std::string> line) { post([this, line = std::move(line)](const TabPtr& tab) { said(tab, line); }); },
                                                          .ended = [this, post](ShaderBox::End how, const std::string& why) { post([this, how, why](const TabPtr& tab) { ended(tab, how == ShaderBox::End::kHung, why); }); }});
}

void ShaderFeature::said(const TabPtr& t, const std::vector<std::string>& f) {
    const std::string& what = f[0];
    const auto num = [&](size_t i) { return i < f.size() ? std::atoi(f[i].c_str()) : 0; };
    const auto word = [&](size_t i) { return i < f.size() ? f[i] : std::string(); };
    if (what == "block") return void(t->blocks.emplace_back(num(1), word(2)));
    if (what == "value" || what == "picture") {
        ShaderInput in;
        in.picture = what == "picture";
        in.slot = num(1);
        if (!in.picture) in.offset = static_cast<u32>(num(2)), in.type = word(3).empty() ? 'f' : word(3)[0], in.count = std::clamp(num(4), 1, 4);
        in.name = word(in.picture ? 2 : 5);
        return void(t->told.push_back(std::move(in)));
    }
    if (what == "none" || what == "lost") return void(t->lost = word(1));
    t->waits = Waits::kNothing;
    if (what == "device") {
        t->device = word(1);
    } else if (what == "loaded") {
        loaded(*t);
    } else if (what == "refused") {
        // (Metal's compiler is the system's, and speaks here.)
        if (t->loading && !t->fell_back) {
            const std::string why = word(2);
            problems(*t, why);
            t->why = !t->errors.empty() ? "it does not compile" : "the GPU's driver refused it: " + std::string(str_trim(std::string_view(why).substr(0, why.find('\n'))));
        }
        t->loading.reset(), t->fell_back = false;
    } else if (what == "drew") {
        const double at = seconds();
        if (t->first) t->rate = 0, t->first = false;
        else if (const double d = at - t->shown_at; d > 0 && d < 1) t->rate = t->rate > 0 ? std::lerp(t->rate, 1 / d, 0.1) : 1 / d;
        t->shown_at = at;
        t->took_ms = std::atof(word(2).c_str()) / 1000;
        t->last = t->now, t->fresh = true;
        pump(t);
        return status_.redraw();
    } else if (what == "failed") {
        t->why = word(2), t->stopped = true;
    }
    pump(t);
    fill(*t);
    status_.redraw();
}

void ShaderFeature::loaded(Tab& t) {
    t.now = std::exchange(t.loading, nullptr);
    if (!t.now) return;
    const ShaderMade& m = t.now->made;
    std::vector<ShaderInput> now = std::exchange(t.told, {});
    for (auto& [slot, name] : t.blocks) name = shader_own_name(name, m.text);
    for (ShaderInput& in : now) in.name = shader_own_name(in.name, m.text);
    shader_inputs_named(now, t.blocks);
    for (ShaderInput& in : now) shader_input_read(in, m.text);
    shader_inputs_keep(now, t.inputs);
    t.inputs = std::move(now);
    t.entry = m.entry.name;
    if (!t.fell_back) t.why.clear();
    t.fell_back = false;
    t.due = t.pictures_due = t.first = true;
}

// It is gone: hung (and ended for it), or by itself. What did it is not run
// again, the last that worked is.
void ShaderFeature::ended(const TabPtr& t, bool hung, const std::string& why) {
    const std::shared_ptr<Code> did = t->loading ? t->loading : t->now;
    const bool loading = t->waits == Waits::kLoad, starting = t->waits == Waits::kStart;
    const int limit = static_cast<int>(workspace_.config().shader_timeout_ms);
    t->box.reset();
    t->waits = Waits::kNothing;
    t->loading.reset(), t->now.reset(), t->told.clear();
    t->held = false;
    if (starting) {
        t->why = !t->lost.empty() ? t->lost : hung ? "the GPU's driver did not answer" : "the program it is drawn in: " + why;
        t->stopped = true, t->next.reset();
    } else {
        t->why = hung ? (loading ? "the GPU's driver did not finish compiling it: stopped" : "it drew no frame in " + seconds_text(t->first ? limit * kFirstTimes : limit) + ": stopped")
                 : !t->lost.empty() ? "the GPU gave up on it: " + t->lost
                                    : "the GPU's driver failed on it: " + why;
        if (t->last && t->last == did) t->last.reset();  // (it worked, and does no more)
        if (!t->next && t->last) t->next = t->last, t->fell_back = true;
        if (t->next) start(t);
        else t->stopped = true;
    }
    fill(*t);
    status_.redraw();
}

void ShaderFeature::pump(const TabPtr& t) {
    if (!t->box || t->waits != Waits::kNothing || !t->next) return;
    t->loading = std::exchange(t->next, nullptr);
    t->told.clear(), t->blocks.clear();
    const ShaderMade& m = t->loading->made;
    const ShaderEntry& e = m.entry;
    t->waits = Waits::kLoad;
    t->box->ask({"load", std::to_string(t->made), m.metal ? "msl" : "spirv", e.compute ? "c" : "f", std::to_string(e.group[0]), std::to_string(e.group[1]), std::to_string(e.group[2]), m.start, m.code},
                static_cast<int>(workspace_.config().shader_timeout_ms) * kLoadTimes);
}

// The next frame asked for (marks() knows its size).
void ShaderFeature::draw(const TabPtr& t) {
    if (!t->box || !t->now || t->waits != Waits::kNothing || t->stopped || t->ask_w <= 0) return;
    if (!t->pixels.room(static_cast<size_t>(t->ask_w) * static_cast<size_t>(t->ask_h) * 4)) {
        t->why = "there is no room for its picture in " + t->folder, t->stopped = true;
        return fill(*t);
    }
    const double at = seconds();
    // (A tab come back to goes on from where it was.)
    t->delta = t->moves() && t->asked_at > 0 ? std::min(at - t->asked_at, 0.25) : 0;
    t->asked_at = at;
    t->time += t->delta;
    ShaderMoment now{.time = t->time, .delta = t->delta, .rate = t->rate, .frame = t->frame, .w = t->ask_w, .h = t->ask_h};
    std::copy(std::begin(t->mouse), std::end(t->mouse), now.mouse);
    if (t->toy() && !t->held) now.mouse[2] = -std::fabs(now.mouse[2]), now.mouse[3] = -std::fabs(now.mouse[3]);
    const std::time_t day = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&day, &tm);
    now.date[0] = tm.tm_year + 1900, now.date[1] = tm.tm_mon, now.date[2] = tm.tm_mday, now.date[3] = tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec;
    if (t->drawn_w != t->ask_w || t->drawn_h != t->ask_h || t->first) t->box->ask({"size", std::to_string(t->ask_w), std::to_string(t->ask_h), t->pixels.path});
    t->drawn_w = t->ask_w, t->drawn_h = t->ask_h;
    for (const ShaderInput& in : t->inputs) {
        if (!in.picture) {
            t->box->ask({"set", std::to_string(in.slot), std::to_string(in.offset), hex(shader_input_bytes(in, now))});
        } else if (const auto p = t->pictures.find(in.name); t->pictures_due && p != t->pictures.end()) {
            t->box->ask({"image", std::to_string(in.slot), std::to_string(p->second.w), std::to_string(p->second.h), p->second.path});
        }
    }
    t->pictures_due = t->due = false;
    if (t->moves()) ++t->frame;
    if (t->toy() && t->held) t->mouse[3] = -std::fabs(t->mouse[3]);  // (Shadertoy's: over 0 for the press's one frame)
    t->waits = Waits::kDraw;
    const int limit = static_cast<int>(workspace_.config().shader_timeout_ms);
    t->box->ask({"draw", std::to_string(t->frame)}, t->first ? limit * kFirstTimes : limit);
}

// From its start: its clock, and one that was stopped run again.
void ShaderFeature::again(const TabPtr& t) {
    t->time = 0, t->frame = 0, t->asked_at = 0;
    t->due = true;
    if (t->stopped || !t->now) t->offered = false, compile(t);
    fill(*t);
    status_.redraw();
}

bool ShaderFeature::busy() const {
    return busy_ > 0 || std::ranges::any_of(tabs_, [](const auto& p) {
        const Tab& t = *p.second;
        return t.waits == Waits::kStart || t.waits == Waits::kLoad || (t.w > 0 && !t.stopped && t.now && (t.due || t.fresh || t.first || (t.waits == Waits::kDraw && !t.moves())));
    });
}

// ---------------------------------------------------------------- the inputs

void ShaderFeature::picture(const TabPtr& t, const std::string& input, const std::string& file) {
    ++busy_;
    const std::string out = t->folder + "/picture-" + std::to_string(++t->made);
    tasks_.job([this, w = std::weak_ptr<Tab>(t), input, file, out, flip = t->toy()](std::stop_token) -> std::function<void()> {
        std::string bytes, why;
        Given g{.path = out};
        BlitPicture p{};
        char err[256] = "";
        if (!fs_read(file, &bytes, 256u << 20)) why = "it could not be read";
        else if (!blit_picture_read(bytes.data(), bytes.size(), kMostSide, &p, err, sizeof err)) why = err[0] ? err : "it is no picture this system can read";
        else {
            g.w = p.w, g.h = p.h;
            FILE* const f = std::fopen(out.c_str(), "wb");
            const size_t row = static_cast<size_t>(p.w) * 4, rows = static_cast<size_t>(p.h);
            bool ok = f != nullptr;
            for (size_t i = 0; ok && i < rows; ++i) ok = std::fwrite(p.rgba + (flip ? rows - 1 - i : i) * row, 1, row, f) == row;  // (Shadertoy's go up)
            if (!f || std::fclose(f) != 0 || !ok) why = "there is no room for it in " + parent_of(out);
            blit_picture_free(&p);
        }
        return [this, w, input, file, g, why] {
            --busy_;
            const TabPtr tab = w.lock();
            if (!tab) return;
            if (!why.empty()) return status_.notify(std::string(path_base(file)) + ": " + why, 2);
            if (const auto was = tab->pictures.find(input); was != tab->pictures.end()) ::unlink(was->second.path.c_str());
            tab->pictures[input] = g;
            for (ShaderInput& in : tab->inputs)
                if (in.picture && in.name == input) in.file = file;
            tab->pictures_due = tab->due = true;
            fill(*tab);
            status_.redraw();
        };
    });
}

// A value typed, or a picture chosen.
void ShaderFeature::change(const TabPtr& t, size_t i) {
    const ShaderInput& in = t->inputs[i];
    const auto still = [w = std::weak_ptr<Tab>(t), name = in.name](TabPtr* tab) -> ShaderInput* {
        *tab = w.lock();
        if (!*tab) return nullptr;
        const auto it = std::ranges::find((*tab)->inputs, name, &ShaderInput::name);
        return it == (*tab)->inputs.end() ? nullptr : &*it;
    };
    if (in.picture) {
        return status_.ask_file("A picture for " + in.name, in.file.empty() ? parent_of(t->path) + "/" : in.file, [this, still](const std::string& file) {
            TabPtr tab;
            if (const ShaderInput* const it = still(&tab); it && !file.empty()) picture(tab, it->name, file);
        });
    }
    status_.ask("Value of " + in.name, shader_input_text(in), [this, still](const std::string& typed) -> std::string {
        TabPtr tab;
        ShaderInput* const it = still(&tab);
        if (!it) return {};
        if (!shader_input_parse(typed, *it))
            return typed + (it->on_off ? " is neither on nor off" : it->count == 1 ? " is not a number" : " is not " + std::to_string(it->count) + " numbers" + (it->colour ? " or a colour like #ff8000" : ""));
        tab->due = true;
        fill(*tab);
        status_.redraw();
        return {};
    });
}

// ---------------------------------------------------------------- the lines

void ShaderFeature::fill(Tab& t) {
    // (The input the cursor is on, which it stays on as the lines above it come and go.)
    const i64 was = panels_.tab_cursor_line(t.doc) - static_cast<i64>(t.first_input);
    const std::string on = t.placed && was >= 0 && static_cast<size_t>(was) < t.listed.size() ? t.listed[static_cast<size_t>(was)] : std::string();
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    size_t lines = 0;
    const auto run = [&](const std::string& s, u8 as) { off.push_back(static_cast<u32>(text.size())), style.push_back(as), text += s; };
    const auto end = [&] { run("\n", 0), ++lines; };
    const ShaderMade* const m = t.now ? &t.now->made : t.loading ? &t.loading->made : t.last ? &t.last->made : nullptr;
    run(t.name, kAccentStyle);
    run(kDot + std::string(shader_lang_name(shader_lang(t.path))) + (m ? (m->entry.compute ? " compute shader " : " fragment shader ") + m->entry.name + kDot + m->by : ""), 0);
    end();
    run((t.paused ? "space goes on" : "space pauses") + std::string(kDot) + "r from its start" + kDot + "z resolution" + (m && m->entries.size() > 1 ? kDot + std::string("e next shader") : ""),
        kMutedStyle);
    end();
    if (!t.inputs.empty()) run("\xE2\x86\x90 \xE2\x86\x92 change" + std::string(kDot) + "enter types it" + kDot + "a automatic" + kDot + "x its start", kMutedStyle), end();
    if (!t.why.empty()) {
        const bool still = t.now || t.next || t.loading;
        run("\xE2\x9C\x97 " + t.why, 0);
        end();
        if (still || t.stopped) run(still ? "  the last one that worked is shown" : "  r runs it again", kMutedStyle), end();
    }
    t.first_error = lines;
    for (size_t i = 0; i < std::min(t.errors.size(), kMostErrors); ++i) {
        const BuildProblem& p = t.errors[i];
        run("  " + (p.path == t.path ? "" : std::string(path_base(p.path)) + ":") + std::to_string(p.line) + (p.col ? ":" + std::to_string(p.col) : "") + "  ", kMutedStyle);
        run(p.message.substr(0, p.message.find('\n')), 0);
        end();
    }
    if (t.errors.size() > kMostErrors) run("  " + std::to_string(t.errors.size() - kMostErrors) + " more in Problems", kMutedStyle), end();
    if (t.why.empty() && !t.now) run(t.waits == Waits::kStart || t.next || t.loading ? "Starting it\xE2\x80\xA6" : t.compiling ? "Compiling\xE2\x80\xA6" : "", kMutedStyle), end();
    size_t names = 0, values = 9;
    for (const ShaderInput& in : t.inputs) {
        names = std::max(names, columns(in.name));
        if (!in.picture) values = std::max(values, columns(shader_input_text(in)));
    }
    t.first_input = lines;
    t.value_col = 2 + names + 2, t.slider_col = t.value_col + std::min<size_t>(values, 32) + 2;
    for (const ShaderInput& in : t.inputs) {
        run("  " + padded(in.name, names + 2), 0);
        if (in.picture) run(in.file.empty() ? "a checkerboard" : std::string(path_base(in.file)), in.file.empty() ? kMutedStyle : 0);
        else if (in.automatic) run("automatic", kMutedStyle);
        else run(shader_input_text(in), 0);
        end();
    }
    t.lines = lines + 1;
    run(std::string(kScrolled, '\n'), 0);
    if (text == t.text) return;
    i64 line = !t.placed && !t.inputs.empty() ? static_cast<i64>(t.first_input) : -1;
    t.placed = t.placed || line >= 0;
    t.listed.clear();
    for (const ShaderInput& in : t.inputs) {
        if (in.name == on) line = static_cast<i64>(t.first_input + t.listed.size());
        t.listed.push_back(in.name);
    }
    if (line >= 0 && line == panels_.tab_cursor_line(t.doc)) line = -1;
    t.text = text;
    panels_.view_fill(t.doc, std::move(text), std::move(off), std::move(style), line, 0);
    status_.redraw();
}

// ---------------------------------------------------------------- keys and the mouse

bool ShaderFeature::key(const SDL_KeyboardEvent& k) {
    const TabPtr t = tabs_.empty() ? nullptr : front();
    if (!t || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    const i64 line = panels_.tab_cursor_line(t->doc);
    const size_t at = line >= static_cast<i64>(t->first_input) ? static_cast<size_t>(line) - t->first_input : t->inputs.size();
    ShaderInput* const in = at < t->inputs.size() ? &t->inputs[at] : nullptr;
    const size_t err = line >= static_cast<i64>(t->first_error) ? static_cast<size_t>(line) - t->first_error : t->errors.size();
    switch (k.key) {
        case SDLK_SPACE:
            t->paused = !t->paused, t->asked_at = 0, t->due = true;
            break;
        case SDLK_R:
            again(t);
            break;
        case SDLK_Z:
            t->part = t->part == 4 ? 1 : t->part * 2, t->due = true;
            break;
        case SDLK_E: {
            const std::vector<ShaderEntry>* const all = t->now ? &t->now->made.entries : nullptr;
            if (!all || all->size() < 2) return false;
            const auto it = std::ranges::find(*all, t->entry, &ShaderEntry::name);
            t->entry = (*all)[it == all->end() ? 0 : static_cast<size_t>(it - all->begin() + 1) % all->size()].name;
            compile(t);
            break;
        }
        case SDLK_LEFT: case SDLK_RIGHT:
            if (!in || in->picture) return false;
            shader_input_step(*in, (k.key == SDLK_LEFT ? -1 : 1) * (k.mod & SDL_KMOD_SHIFT ? 10 : 1)), t->due = true;
            break;
        case SDLK_A:
            if (!in || in->is == ShaderAuto::kNone) return false;
            in->automatic = true, t->due = true;
            break;
        case SDLK_X:
            if (!in) return false;
            if (in->picture) in->file.clear(), t->pictures.erase(in->name), t->next = t->now;  // (loaded again, its checkerboard is back)
            else std::copy(std::begin(in->start), std::end(in->start), in->v), in->automatic = in->is != ShaderAuto::kNone;
            t->due = true;
            pump(t);
            break;
        case SDLK_RETURN: case SDLK_KP_ENTER:
            if (in) change(t, at);
            else if (err < std::min(t->errors.size(), kMostErrors)) docs_.open_at(t->errors[err].path, t->errors[err].line ? t->errors[err].line - 1 : 0, t->errors[err].col ? t->errors[err].col - 1 : 0);
            else return false;
            break;
        default: return false;
    }
    panels_.key_taken();
    fill(*t);
    status_.redraw();
    return true;
}

bool ShaderFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (b.button != SDL_BUTTON_LEFT) return false;
    const float x = b.x * frame_.density(), y = b.y * frame_.density();
    for (const auto& [id, t] : tabs_) {
        if (!panels_.on_show(id)) continue;
        if (t->on_picture(x, y)) {
            docs_.show_doc(id);
            t->held = true;
            t->mouse_to(x, y, true);
        } else if (t->sliding = t->slider_at(x, y); t->sliding >= 0) {
            docs_.show_doc(id);
            ShaderInput& in = t->inputs[static_cast<size_t>(t->sliding)];
            if (in.on_off) in.automatic = false, in.v[0] = in.v[0] == 0, t->sliding = -1;
            else shader_input_set_part(in, static_cast<double>((x - static_cast<float>(t->slider_x)) / static_cast<float>(t->slider_w)));
            t->due = true;
            fill(*t);
        } else {
            continue;
        }
        status_.redraw();
        return true;
    }
    return false;
}

void ShaderFeature::mouse_up(const SDL_MouseButtonEvent& b) {
    for (const auto& [id, t] : tabs_) {
        if (!t->held && t->sliding < 0) continue;
        t->sliding = -1;
        if (t->held) t->held = false, t->mouse_to(b.x * frame_.density(), b.y * frame_.density(), false);
        status_.redraw();
    }
}

void ShaderFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    const float x = m.x * frame_.density(), y = m.y * frame_.density();
    for (const auto& [id, t] : tabs_) {
        if (t->sliding >= 0 && static_cast<size_t>(t->sliding) < t->inputs.size()) {
            shader_input_set_part(t->inputs[static_cast<size_t>(t->sliding)], static_cast<double>((x - static_cast<float>(t->slider_x)) / static_cast<float>(t->slider_w)));
            t->due = true;
            fill(*t);
        } else if (t->held || (!t->toy() && t->on_picture(x, y) && panels_.on_show(id))) {
            t->mouse_to(x, y, false);
        } else {
            continue;
        }
        if (t->due) status_.redraw();
    }
}

// ---------------------------------------------------------------- painting

void ShaderFeature::marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale) {
    if (tabs_.empty()) return;
    tidy();
    Renderer& gpu = frame_.renderer();
    for (const auto& [_, t] : tabs_) t->w = 0, t->slider_w = 0;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        const auto it = tabs_.find(v.grid.doc);
        if (it == tabs_.end() || it->second->w) continue;
        const TabPtr t = it->second;
        const Font& f = v.font ? *v.font : font;
        const int cw = f.cell_w(), ch = f.cell_h(), px = std::max(1, static_cast<int>(std::lround(scale)));
        const float pt = std::clamp(f.px() / std::max(scale, 0.5f) * 0.82f, 9.0f, 14.0f);
        const int row = static_cast<int>(std::lround(pt * scale * 1.5f));
        const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw;
        const auto line_y = [&](size_t line) {
            const i64 r = v.grid.row_of(line);
            return r < 0 ? i64{-1} : v.y - static_cast<i64>(v.origin[1]) + r * ch;
        };
        // Under the lines, or beside them where they are many and there is room.
        const bool many = static_cast<int>(t->lines + 1) * ch > v.h * 45 / 100, beside = many && v.w >= 100 * cw;
        const i64 under = line_y(t->lines - 1);
        // (Over the last of them where it would be left too little: they are scrolled.)
        const int left = beside ? v.x + v.w / 2 : x0, top = beside || under < 0 ? v.y + 4 * px : std::min(static_cast<int>(under), v.y + v.h * 55 / 100);
        const int w = v.x + v.w - cw - left, h = v.y + v.h - top - row - 6 * px;
        const float *const fg = theme.fg, *const muted = theme.palette[kInkMuted], *const accent = theme.palette[kInkAccent];
        ui.after(fd.popup_count);
        ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);

        // The sliders, a colour's square after its own.
        const int sx = x0 + static_cast<int>(t->slider_col) * cw, sw = std::min(24 * cw, (beside ? left : v.x + v.w) - sx - 3 * cw);
        const i64 sy = line_y(t->first_input);
        if (sw >= 6 * cw && !t->inputs.empty() && sy >= 0) {
            t->slider_x = sx, t->slider_w = sw, t->slider_y = static_cast<int>(sy), t->row_h = ch;
            for (size_t i = 0; i < t->inputs.size(); ++i) {
                const ShaderInput& in = t->inputs[i];
                const i64 y64 = line_y(t->first_input + i);
                if (in.picture || in.automatic || y64 < 0) continue;
                const int y = static_cast<int>(y64);
                if (in.on_off) {
                    const int s = ch * 6 / 10, bx = sx, by = y + (ch - s) / 2;
                    ui.frame(bx, by, s, s, muted, in.v[0] != 0 ? accent : theme.bg, 2 * scale, px);
                    continue;
                }
                const int bar = std::max(2, ch / 8), at = static_cast<int>(std::lround(shader_input_part(in) * sw));
                ui.rect(sx, y + (ch - bar) / 2, sw, bar, muted, static_cast<float>(bar) / 2, 0.45f);
                ui.rect(sx, y + (ch - bar) / 2, at, bar, accent, static_cast<float>(bar) / 2);
                const int knob = ch / 2;
                ui.rect(sx + std::clamp(at - knob / 2, 0, sw - knob), y + (ch - knob) / 2, knob, knob, accent, static_cast<float>(knob) / 2);
                if (in.colour) {
                    const float c[4] = {static_cast<float>(std::clamp(in.v[0], 0.0, 1.0)), static_cast<float>(std::clamp(in.v[1], 0.0, 1.0)), static_cast<float>(std::clamp(in.v[2], 0.0, 1.0)), 1};
                    ui.frame(sx + sw + cw, y + ch / 6, ch * 2 / 3, ch * 2 / 3, muted, c, 2 * scale, px);
                }
            }
        }

        if (w >= 40 * px && h >= 40 * px) {
            t->x = left, t->y = top + row, t->w = w, t->h = h;
            const int aw = std::clamp(w / t->part, 1, kMostSide), ah = std::clamp(h / t->part, 1, kMostSide);
            if (aw != t->ask_w || ah != t->ask_h) t->ask_w = aw, t->ask_h = ah, t->due = true;
            // The frame that has come put on show, and the next asked for.
            if (t->image && t->device_gen != gpu.device_generation()) t->image = 0, t->fresh = t->pixels.at && t->waits != Waits::kDraw, t->due = true;  // (of a device gone)
            if (t->fresh && t->pixels.at) {
                if (t->image && (t->image_w != t->drawn_w || t->image_h != t->drawn_h || !gpu.image_update(t->image, 0, 0, t->drawn_w, t->drawn_h, t->pixels.at))) gpu.image_drop(t->image), t->image = 0;
                if (!t->image) t->image = gpu.image_add(t->pixels.at, t->drawn_w, t->drawn_h, false), t->image_w = t->drawn_w, t->image_h = t->drawn_h, t->device_gen = gpu.device_generation();
                t->fresh = false;
            }
            if (t->due || t->moves()) draw(t);
            if (beside) ui.rect(left - cw, v.y, v.x + v.w - left + cw, v.h, theme.bg);
            else ui.rect(v.x + 2 * px, top, v.w - 2 * px, v.y + v.h - top, theme.bg);
            if (t->image && fd.picture_count < std::size(fd.pictures)) {
                PictureDraw& d = fd.pictures[fd.picture_count++];
                d = PictureDraw{};
                d.image = t->image;
                d.rect[0] = static_cast<float>(t->x), d.rect[1] = static_cast<float>(t->y), d.rect[2] = static_cast<float>(t->x + w), d.rect[3] = static_cast<float>(t->y + h);
                d.clip[0] = std::max(t->x, v.x), d.clip[1] = std::max(t->y, v.y), d.clip[2] = std::min(t->x + w, v.x + v.w), d.clip[3] = std::min(t->y + h, v.y + v.h);
                d.after = fd.popup_count;
                d.sharp = t->part > 1;
            }
            if (t->last || t->now) {
                std::string line = (t->moves() || t->time > 0 ? number(t->time, 1) + " s" + kDot + "frame " + std::to_string(t->frame) + kDot : "") + (t->moves() && t->rate > 0 ? number(t->rate, 0) + " a second" + kDot : "") + number(t->took_ms, 1) + " ms" + kDot +
                                   std::to_string(t->ask_w) + " \xC3\x97 " + std::to_string(t->ask_h) + (t->paused ? std::string(kDot) + "paused" : t->stopped ? std::string(kDot) + "stopped" : "") + (t->device.empty() ? "" : kDot + t->device);
                ui.text(t->x, top, row, line, pt, t->paused || t->stopped ? fg : muted, false, w);
            }
        }
        ui.unclip();
    }
}

// (The tests, of the one in front, else the last run that is on show: its
// lines, joined by |; "pid": the program it is drawn in;
// "at:X,Y": the colour there, parts of the picture from its top left;
// "state": "drawn", "stopped", ...; "slide:N,PART": the Nth input's slider
// pressed there.)
std::string ShaderFeature::dump(const std::string& arg) {
    TabPtr t = front();
    for (auto it = tabs_.rbegin(); !t && it != tabs_.rend(); ++it)
        if (panels_.on_show(it->first)) t = it->second;
    if (!t) return "no shader";
    if (arg == "cursor") return std::to_string(panels_.tab_cursor_line(t->doc));
    if (arg == "pid") return std::to_string(t->box ? t->box->pid() : 0);
    if (arg == "device") return t->device;
    if (arg == "clock") return number(t->time, 3) + " " + std::to_string(t->frame);
    if (arg == "state") return t->compiling ? "compiling" : t->stopped ? "stopped" : t->waits == Waits::kStart ? "starting" : t->loading || t->next ? "loading" : !t->now ? "nothing" : t->last != t->now ? "drawing" : t->moves() ? "moving" : "drawn";
    if (arg.starts_with("at:")) {
        double fx = 0, fy = 0;
        if (std::sscanf(arg.c_str(), "at:%lf,%lf", &fx, &fy) != 2 || !t->pixels.at || !t->drawn_w) return "no picture";
        const size_t x = static_cast<size_t>(std::clamp(static_cast<int>(fx * t->drawn_w), 0, t->drawn_w - 1)), y = static_cast<size_t>(std::clamp(static_cast<int>(fy * t->drawn_h), 0, t->drawn_h - 1));
        const u8* const p = t->pixels.at + (y * static_cast<size_t>(t->drawn_w) + x) * 4;
        char b[16];
        std::snprintf(b, sizeof b, "#%02x%02x%02x", p[0], p[1], p[2]);
        return b;
    }
    if (arg.starts_with("slide:")) {
        int n = 0;
        double part = 0;
        if (std::sscanf(arg.c_str(), "slide:%d,%lf", &n, &part) != 2 || !t->slider_w) return "no slider";
        SDL_MouseButtonEvent b{};
        b.button = SDL_BUTTON_LEFT;
        b.x = static_cast<float>(t->slider_x + part * t->slider_w) / frame_.density();
        b.y = (static_cast<float>(t->slider_y + n * t->row_h) + static_cast<float>(t->row_h) / 2) / frame_.density();
        const bool took = mouse_down(b);
        mouse_up(b);
        return took ? "slid" : "nothing there";
    }
    std::string out;
    for (const char c : std::string(str_trim_right(t->text))) out += c == '\n' ? '|' : c;
    return out;
}

}  // namespace blit
