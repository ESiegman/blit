// The Plots tab: what the Python processes blit starts show (matplotlib's
// figures, PIL's Image.show, OpenCV's imshow) in a tab of its own to the
// right, instead of a window of their own. Every process blit starts here
// (a terminal and what runs in it: Run, the tasks, the tests, the console;
// F5's debugpy) inherits blit_mpl, a matplotlib backend written to blit's
// cache, as MPLBACKEND, with a sitecustomize beside it that hooks PIL and
// OpenCV; each figure is drawn by Agg at the size the Plots tab has (a file
// beside the figures says it, kept up to date as the window changes) and
// written to BLIT_PLOTS, the folder blit watches. Where that folder is not
// there (a process on another machine with the helper on its path), a
// figure goes to the terminal as a kitty picture instead. The tab keeps
// every figure: [ and ] step through them, x drops one, y copies its file's
// path. A matplotlib figure is live while its process goes on: blit_mpl
// writes its axes beside it, and the mouse pans and zooms them here, asking
// the process (NAME.in) for the limits worked out, which it draws again.
#include <SDL3/SDL.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "app.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "picturestore.hpp"
#include "wake.hpp"
#include "watch.hpp"

namespace blit {

namespace {

// blit_mpl: matplotlib's backend, and what PIL and OpenCV are given to show with.
constexpr const char* kBlitMpl = R"PY(# blit_mpl: what a Python process blit started shows (matplotlib's figures,
# PIL's and OpenCV's pictures), in blit's Plots tab: written as PNG files to
# the folder BLIT_PLOTS names, at the size its file "size" says; where that
# folder is not there, to the terminal as a kitty picture. (Written by blit.)
#
# A matplotlib figure stays live while the process does: its axes are
# written beside its picture (NAME.axes: each one's box in the picture's
# pixels, its limits and scales), and blit asks for other limits by lines
# appended to NAME.in ("lim I X0 X1 Y0 Y1", "home", "close"), which a
# thread here applies, drawing the figure again as NAME+N.png. A script
# that showed figures waits for them at its end, as a window's would,
# until blit lets them go (q in the Plots tab) or Ctrl+C.
import atexit
import base64
import io
import itertools
import os
import sys
import threading
import time
import warnings

_count = itertools.count()
_live = {}  # NAME: [figure, its first limits, the version drawn, how far NAME.in has been read]
_lock = threading.Lock()
_thread = None
_wait_at_end = True  # (plt.show(block=False): not)


def _size():
    """The Plots tab's size, in pixels, and its pixels to a point (1, or 2 on a Retina display)."""
    try:
        with open(os.path.join(os.environ.get("BLIT_PLOTS", ""), "size")) as f:
            w, h, scale = f.read().split()
        return int(w), int(h), float(scale)
    except (OSError, ValueError):
        return None


def _write(folder, file, data):
    tmp = os.path.join(folder, file + ".part")
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, os.path.join(folder, file))


def send_png(data, title, axes=None, name=None, version=0):
    """A picture (PNG) to blit: the Plots tab, else the terminal. `axes`:
    a figure's, for it to be live (NAME.axes); `version`: it drawn again.
    The name it was given, or None."""
    folder = os.environ.get("BLIT_PLOTS", "")
    if folder and os.path.isdir(folder):
        name = name or "%d-%d-%d" % (int(time.time() * 1000), os.getpid(), next(_count))
        if not version:
            with open(os.path.join(folder, name + ".title"), "w", encoding="utf-8") as f:
                f.write(title)
        if axes is not None:
            _write(folder, name + ".axes", axes.encode())
        _write(folder, name + ("+%d" % version if version else "") + ".png", data)
        return name
    out = sys.stdout
    if not out.isatty():
        return
    b = base64.standard_b64encode(data).decode()
    parts = [b[i:i + 4096] for i in range(0, len(b), 4096)] or [""]
    for i, p in enumerate(parts):
        more = 1 if i + 1 < len(parts) else 0
        out.write("\x1b_G%s;%s\x1b\\" % ("a=T,f=100,m=%d" % more if i == 0 else "m=%d" % more, p))
    out.write("\n")
    out.flush()
    return None


def _axes_of(fig, height):
    """Each of the figure's axes, a line: its index, its box in the picture's
    pixels from the top left, its limits, and its scales."""
    lines = []
    for i, ax in enumerate(fig.get_axes()):
        if getattr(ax, "name", "rectilinear") != "rectilinear":
            continue  # (a polar plot, a 3-D one: not panned here)
        x0, y0, x1, y1 = ax.bbox.extents
        xl, yl = ax.get_xlim(), ax.get_ylim()
        lines.append("%d %.2f %.2f %.2f %.2f %r %r %r %r %s %s" % (i, x0, height - y1, x1, height - y0, float(xl[0]), float(xl[1]),
                                                                   float(yl[0]), float(yl[1]), ax.get_xscale(), ax.get_yscale()))
    return "\n".join(lines) + "\n"


def _draw(fig, dpi):
    """The figure as a PNG, and its axes (after it was drawn: as laid out)."""
    buf = io.BytesIO()
    fig.savefig(buf, format="png", dpi=dpi)
    height = fig.get_size_inches()[1] * dpi
    return buf.getvalue(), _axes_of(fig, round(height))


def _apply(name, line):
    """One of blit's asks of a live figure: True if it is to be drawn again."""
    entry = _live.get(name)
    if entry is None:
        return False
    fig, first = entry[0], entry[1]
    words = line.split()
    if not words:
        return False
    if words[0] == "close":
        del _live[name]
        return False
    axes = fig.get_axes()
    if words[0] == "home":
        for ax, (xl, yl) in zip(axes, first):
            ax.set_xlim(xl)
            ax.set_ylim(yl)
        return True
    if words[0] == "lim" and len(words) == 6:
        i = int(words[1])
        if 0 <= i < len(axes):
            a, b, c, d = (float(w) for w in words[2:])
            axes[i].set_xlim(a, b)
            axes[i].set_ylim(c, d)
            return True
    return False


def _serve():
    """(A thread) blit's asks of the live figures, as they come."""
    folder = os.environ.get("BLIT_PLOTS", "")
    while True:
        time.sleep(0.03)
        with _lock:
            if not os.path.isdir(folder):  # (blit has ended)
                _live.clear()
            for name in list(_live):
                entry = _live[name]
                try:
                    with open(os.path.join(folder, name + ".in"), "rb") as f:
                        f.seek(entry[3])
                        got = f.read()
                except OSError:
                    continue
                if not got.endswith(b"\n"):
                    got = got[:got.rfind(b"\n") + 1]
                if not got:
                    continue
                entry[3] += len(got)
                again = False
                for line in got.decode("utf-8", "replace").splitlines():
                    again = _apply(name, line) or again
                if again and name in _live:
                    entry[2] += 1
                    data, axes = _draw(entry[0], entry[4])
                    send_png(data, "", axes, name, entry[2])


def _wait():
    """(At the end of a script) its live figures waited for, as a window's
    would be: until blit lets them go, or Ctrl+C."""
    if not _live or not _wait_at_end or sys.flags.interactive or hasattr(sys, "ps1") or "pytest" in sys.modules:
        return
    try:
        import matplotlib
        if matplotlib.is_interactive():
            return
    except ImportError:
        return
    sys.stderr.write("blit: the figure is live in the Plots tab (q there lets it go, as Ctrl+C here does)\n")
    sys.stderr.flush()
    try:
        while _live:
            time.sleep(0.05)
    except KeyboardInterrupt:
        pass


def _keep(fig, name, dpi):
    """The figure live from now: blit's asks of it answered."""
    global _thread
    if os.environ.get("BLIT_PLOTS_LIVE", "1") == "0":
        return
    with _lock:
        _live[name] = [fig, [(ax.get_xlim(), ax.get_ylim()) for ax in fig.get_axes()], 0, 0, dpi]
        if _thread is None:
            _thread = threading.Thread(target=_serve, name="blit_mpl", daemon=True)
            _thread.start()
            atexit.register(_wait)


def show_figure(fig):
    size = _size()
    if size:
        w, h, scale = size
        dpi = 100.0 * scale
        fig.set_size_inches(w / dpi, h / dpi)
        # (at a size not its own: its plots laid out again, so that their labels are not cut off nor over each other,
        # unless it lays itself out already)
        if getattr(fig, "get_layout_engine", lambda: None)() is None:
            try:
                with warnings.catch_warnings():
                    warnings.simplefilter("ignore")
                    fig.tight_layout()
            except Exception:
                pass
    else:
        dpi = fig.dpi
    data, axes = _draw(fig, dpi)
    manager = fig.canvas.manager
    title = manager.get_window_title() if manager is not None else ""
    if not title or title.startswith("Figure "):  # (matplotlib's own name: the figure's, or its first plot's, title says more)
        named = fig._suptitle.get_text() if getattr(fig, "_suptitle", None) is not None else ""
        named = named or next((a.get_title() for a in fig.get_axes() if a.get_title()), "")
        title = named or title
    name = send_png(data, title or "Figure", axes if axes.strip() else None)
    if name and axes.strip():
        _keep(fig, name, dpi)


try:
    from matplotlib.backend_bases import FigureManagerBase, _Backend
    from matplotlib.backends.backend_agg import FigureCanvasAgg

    class FigureManagerBlit(FigureManagerBase):
        def show(self):
            show_figure(self.canvas.figure)

    @_Backend.export
    class _BackendBlit(_Backend):
        FigureCanvas = FigureCanvasAgg
        FigureManager = FigureManagerBlit

        @staticmethod
        def show(*args, **kwargs):
            global _wait_at_end
            if kwargs.get("block") is False:
                _wait_at_end = False
            from matplotlib._pylab_helpers import Gcf
            for m in Gcf.get_all_fig_managers():
                show_figure(m.canvas.figure)
            Gcf.destroy_all()
except ImportError:  # (no matplotlib: PIL's and OpenCV's pictures still come)
    pass


def pil_viewer():
    """PIL's Image.show(), into blit."""
    from PIL import ImageShow

    class BlitViewer(ImageShow.Viewer):
        def show(self, image, **options):
            buf = io.BytesIO()
            image.save(buf, format="PNG")
            send_png(buf.getvalue(), options.get("title") or "Image")
            return 1

    ImageShow.register(BlitViewer, 0)


def cv2_show(cv2):
    """OpenCV's imshow, into blit (no window of its own: waitKey does not wait)."""
    def imshow(name, image):
        ok, png = cv2.imencode(".png", image)
        if ok:
            send_png(png.tobytes(), str(name))

    cv2.imshow = imshow
    cv2.waitKey = lambda *a, **k: -1
    cv2.destroyAllWindows = lambda *a, **k: None
    cv2.destroyWindow = lambda *a, **k: None
    cv2.namedWindow = lambda *a, **k: None
)PY";

// sitecustomize: PIL and OpenCV hooked as they are imported; the
// sitecustomize the process would have had otherwise run after.
constexpr const char* kSiteCustomize = R"PY(# blit's: PIL's Image.show() and OpenCV's imshow() into blit's Plots tab,
# hooked as each is imported; then the sitecustomize this one stands in front
# of, if there is one. (Written by blit.)
import importlib.abc
import importlib.util
import os
import sys

_here = os.path.dirname(os.path.abspath(__file__))


class _Hook(importlib.abc.MetaPathFinder):
    names = {"PIL.ImageShow": "pil", "cv2": "cv2"}

    def find_spec(self, name, path, target=None):
        if name not in self.names:
            return None
        sys.meta_path.remove(self)
        try:
            spec = importlib.util.find_spec(name)
        finally:
            sys.meta_path.insert(0, self)
        if spec is None or spec.loader is None:
            return spec
        loader, kind = spec.loader, self.names[name]
        run = loader.exec_module

        def exec_module(module):
            run(module)
            try:
                import blit_mpl
                if kind == "pil":
                    blit_mpl.pil_viewer()
                else:
                    blit_mpl.cv2_show(module)
            except Exception:
                pass

        loader.exec_module = exec_module
        return spec


sys.meta_path.insert(0, _Hook())

# (the next sitecustomize on the path, as Python would have run it)
for _d in sys.path:
    if os.path.abspath(_d or ".") == _here:
        continue
    _f = os.path.join(_d or ".", "sitecustomize.py")
    if os.path.isfile(_f):
        _spec = importlib.util.spec_from_file_location("_blit_next_sitecustomize", _f)
        _spec.loader.exec_module(importlib.util.module_from_spec(_spec))
        break
)PY";

}  // namespace

struct App::Plots {
    std::string dir;                // BLIT_PLOTS
    DirWatch watch;
    // A live figure's axes (NAME.axes): its box in the picture's pixels (from
    // the top left), its limits, and whether each way is logarithmic.
    struct Axes {
        int index = 0;
        double box[4] = {};  // left, top, right, bottom
        double lim[4] = {};  // x0, x1, y0, y1
        bool log_x = false, log_y = false, pans = true;
    };
    struct Fig {
        std::string path, title;
        std::string name;          // its picture's name without .png (and without +N, a drawing again's)
        int version = 0;           // the drawing shown (+N)
        long pid = 0;              // the process that showed it
        std::vector<Axes> axes;    // (none: not a live figure, a picture)
        bool live = false;         // its process asked about it still (not let go)
    };
    // A drag panning an axes: which, its limits when it started, and where.
    struct Drag {
        bool on = false;
        size_t axes = 0;
        double lim[4] = {};
        double ix = 0, iy = 0;
    } drag;
    std::string where;              // the data at the mouse, on the picture's bottom row
    std::vector<Fig> figs;          // every one shown, the oldest first
    size_t at = 0;                  // the one the tab shows
    u64 tab = 0;                    // the Plots tab's doc
    std::string size_said;          // (what the size file says)
};

// Every process blit starts from here on gets blit_mpl (and the folder its
// pictures go to): written to blit's cache, and put in blit's own
// environment, which they inherit. (python.plots = false: none of it.)
void App::plots_start() {
    if (!cfg_.python_plots || plots_) return;
    auto p = std::make_shared<Plots>();
    const std::string py = cache_dir() + "/python";
    std::string err;
    if (!fs_mkdirs(py, &err)) return;
    for (const auto& [name, text] : {std::pair{"/blit_mpl.py", kBlitMpl}, std::pair{"/sitecustomize.py", kSiteCustomize}}) {
        std::string had;
        if (!fs_read(py + name, &had) || had != text) fs_write(py + name, text, &err);
    }
    p->dir = cache_dir() + "/plots/" + std::to_string(::getpid());
    if (!fs_mkdirs(p->dir, &err)) return;
    for (const FsEntry& e : fs_list(p->dir)) {  // (a pid used before: what it left)
        std::string gone = p->dir + "/" + e.name;
        std::remove(gone.c_str());
    }
    const char* had = SDL_getenv("PYTHONPATH");
    const std::string path = py + (had && *had ? ":" + std::string(had) : std::string());
    ::setenv("PYTHONPATH", path.c_str(), 1);
    ::setenv("MPLBACKEND", "module://blit_mpl", 1);
    ::setenv("BLIT_PLOTS", p->dir.c_str(), 1);
    p->watch.set_notify([] { post_wake(Wake::kPlots); });
    p->watch.watch(p->dir);
    plots_ = std::move(p);
}

namespace {

// A live figure's axes, as blit_mpl wrote them (NAME.axes): a line each,
// "I LEFT TOP RIGHT BOTTOM X0 X1 Y0 Y1 XSCALE YSCALE".
template <class Axes>
std::vector<Axes> read_axes(const std::string& file) {
    std::vector<Axes> out;
    std::string text;
    if (!fs_read(file, &text)) return out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = text.substr(at, nl - at);
        at = nl + 1;
        Axes a;
        char xs[16] = {}, ys[16] = {};
        if (std::sscanf(line.c_str(), "%d %lf %lf %lf %lf %lf %lf %lf %lf %15s %15s", &a.index, &a.box[0], &a.box[1], &a.box[2], &a.box[3], &a.lim[0], &a.lim[1], &a.lim[2],
                        &a.lim[3], xs, ys) != 11)
            continue;
        const std::string x = xs, y = ys;
        a.log_x = x == "log", a.log_y = y == "log";
        a.pans = (x == "linear" || a.log_x) && (y == "linear" || a.log_y);
        out.push_back(a);
    }
    return out;
}

bool alive(long pid) { return pid > 0 && (::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM); }

// Data to the scale it is drawn in (a logarithmic axis's: its log), and back.
double scaled(double v, bool log) { return log ? std::log10(std::max(v, 1e-300)) : v; }
double unscaled(double v, bool log) { return log ? std::pow(10.0, v) : v; }

}  // namespace

// (Wake::kPlots) new pictures in the folder: each into the Plots tab, the
// newest shown; a live figure drawn again (NAME+N.png) shown in its place.
void App::plots_take() {
    if (!plots_) return;
    Plots& p = *plots_;
    (void)p.watch.take();
    std::vector<std::string> fresh;
    bool again = false;
    for (const FsEntry& e : fs_list(p.dir)) {
        if (e.dir || !e.name.ends_with(".png")) continue;
        const std::string path = p.dir + "/" + e.name;
        const std::string stem = e.name.substr(0, e.name.size() - 4);
        const size_t plus = stem.find('+');
        if (plus != std::string::npos) {  // (a figure drawn again)
            const std::string name = stem.substr(0, plus);
            const int version = std::atoi(stem.c_str() + plus + 1);
            auto it = std::ranges::find(p.figs, name, &Plots::Fig::name);
            if (it == p.figs.end() || version <= it->version) {
                if (it == p.figs.end() || version < it->version) std::remove(path.c_str());  // (one dropped, or an older drawing)
                continue;
            }
            if (it->path != path) std::remove(it->path.c_str());
            it->path = path;
            it->version = version;
            it->axes = read_axes<Plots::Axes>(p.dir + "/" + name + ".axes");
            again = again || static_cast<size_t>(it - p.figs.begin()) == p.at;
            continue;
        }
        if (std::ranges::none_of(p.figs, [&](const Plots::Fig& f) { return f.name == stem; })) fresh.push_back(e.name);
    }
    if (fresh.empty()) {
        if (again) plots_show(false);
        return;
    }
    std::ranges::sort(fresh);  // (by when they were made: their names start with it)
    for (const std::string& file : fresh) {
        Plots::Fig f;
        f.path = p.dir + "/" + file;
        f.name = file.substr(0, file.size() - 4);
        fs_read(p.dir + "/" + f.name + ".title", &f.title);
        const size_t a = f.name.find('-'), b = a == std::string::npos ? a : f.name.find('-', a + 1);
        if (b != std::string::npos) f.pid = std::atol(f.name.c_str() + a + 1);
        f.axes = read_axes<Plots::Axes>(p.dir + "/" + f.name + ".axes");
        f.live = !f.axes.empty() && alive(f.pid);
        p.figs.push_back(std::move(f));
    }
    p.at = p.figs.size() - 1;
    p.drag.on = false;
    plots_show(true);
}

// What blit asks of a live figure's process (a line appended to NAME.in:
// "lim I X0 X1 Y0 Y1", "home", "close").
static void plots_ask(const std::string& dir, const std::string& name, const std::string& line) {
    if (FILE* f = std::fopen((dir + "/" + name + ".in").c_str(), "a")) {
        std::fputs((line + "\n").c_str(), f);
        std::fclose(f);
    }
}

// The Plots tab showing the figure at `at` (made to the right of the split in front when there is none).
void App::plots_show(bool make) {
    if (!plots_ || plots_->figs.empty()) return;
    Plots& p = *plots_;
    Pane* where = nullptr;
    size_t at = 0;
    Doc* d = p.tab ? find_doc(p.tab, &where, &at) : nullptr;
    if (!d) {
        if (!make) return;
        Pane* const editing = pane_;
        Pane* into = split_pane(editing, kEdgeRight);
        if (!into) into = editing;
        pane_ = into;
        d = add_doc(pane_->tab + 1);
        d->read_only = true;
        p.tab = d->id;
        for (size_t i = 0; i < pane_->docs.size(); ++i)
            if (pane_->docs[i].get() == d) tab_show(i);
        pane_ = editing;
        find_doc(p.tab, &where, &at);
    } else if (where && where->tab != at) {
        Pane* const keys = pane_;
        pane_ = where;
        tab_show(at);
        pane_ = keys;
    }
    const Plots::Fig& f = p.figs[p.at];
    const std::string stem = p.dir + "/" + f.name, was = d->image ? ImageTabs::path(*d->image) : std::string();
    if (d->image && f.version > 0 && (was == stem + ".png" || was.starts_with(stem + "+"))) ImageTabs::repoint(*d->image, f.path);  // (drawn again: its zoom kept)
    else d->image = picture_view(f.path);
    if (d->image) ImageTabs::name(*d->image, (f.title.empty() ? std::string("Figure") : f.title) + (f.live && !p.where.empty() ? "  \xC2\xB7 " + p.where : std::string()));
    d->title = "Plots " + std::to_string(p.at + 1) + "/" + std::to_string(p.figs.size()) + (f.title.empty() ? "" : ": " + f.title);
    dirty_ = true;
}

// The Plots tab's keys: [ and ] the figure before and after, x the one shown
// dropped, y its file's path copied; a live figure's: q lets it go (its
// script, waiting for it, ends), h goes back to its first limits.
bool App::plots_key(const SDL_KeyboardEvent& k) {
    if (!plots_ || !pane_->doc || pane_->doc->id != plots_->tab || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    Plots& p = *plots_;
    if (p.figs.empty()) return false;
    switch (k.key) {
        case SDLK_LEFTBRACKET: p.at = p.at ? p.at - 1 : 0; break;
        case SDLK_RIGHTBRACKET: p.at = std::min(p.at + 1, p.figs.size() - 1); break;
        case SDLK_Q:
        case SDLK_H: {
            Plots::Fig& f = p.figs[p.at];
            if (!f.live) return false;
            plots_ask(p.dir, f.name, k.key == SDLK_Q ? "close" : "home");
            if (k.key == SDLK_Q) {
                f.live = false;
                p.where.clear();
                notify("The figure is let go");
            }
            break;
        }
        case SDLK_X: {
            if (p.figs[p.at].live) plots_ask(p.dir, p.figs[p.at].name, "close");
            std::remove(p.figs[p.at].path.c_str());
            p.figs.erase(p.figs.begin() + static_cast<std::ptrdiff_t>(p.at));
            if (p.figs.empty()) {
                Pane* where = nullptr;
                size_t at = 0;
                if (find_doc(p.tab, &where, &at)) {
                    Pane* const keys = pane_;
                    pane_ = where;
                    tab_close(at, true);
                    if (keys != where) pane_ = keys;
                }
                p.tab = 0;
                term_drop_text_ = true;
                dirty_ = true;
                return true;
            }
            p.at = std::min(p.at, p.figs.size() - 1);
            break;
        }
        case SDLK_Y:
            SDL_SetClipboardText(p.figs[p.at].path.c_str());
            notify("Copied " + p.figs[p.at].path);
            term_drop_text_ = true;
            return true;
        default: return false;
    }
    plots_show(false);
    term_drop_text_ = true;
    return true;
}

// (Each frame) the size a figure is to be drawn at, said to blit_mpl: the
// Plots tab's, else half the split in front's.
void App::plots_size() {
    if (!plots_) return;
    Plots& p = *plots_;
    Pane* in = nullptr;
    if (p.tab) find_doc(p.tab, &in);
    int w = 0, h = 0;
    if (in) w = in->x1 - in->x0, h = in->y1 - in->text_y;
    else if (pane_) w = (pane_->x1 - pane_->x0) / 2, h = pane_->y1 - pane_->text_y;
    if (w < 64 || h < 64) return;
    char said[64];
    std::snprintf(said, sizeof said, "%d %d %g\n", w - 8, h - 8, std::max(1.0f, density_));
    if (p.size_said == said) return;
    p.size_said = said;
    std::string err;
    fs_write(p.dir + "/size", said, &err);
}

bool App::plots_dump(std::string* out) {
    if (!plots_) return *out = "no plots", false;
    *out = std::to_string(plots_->figs.size()) + " plots";
    for (size_t i = 0; i < plots_->figs.size(); ++i) {
        const Plots::Fig& f = plots_->figs[i];
        *out += std::string(i == plots_->at ? " >" : " ") + f.title + (f.version ? "@" + std::to_string(f.version) : std::string()) + (f.live ? "*" : "");
    }
    return true;
}

// The figure shown's axes, as the tests see them: each one's box in the
// window's points, and its limits; then what the mouse is over.
std::string App::plots_axes_dump() {
    if (!plots_ || plots_->figs.empty()) return "no figure";
    Plots& p = *plots_;
    Doc* d = p.tab ? find_doc(p.tab) : nullptr;
    if (!d || !d->image) return "no tab";
    std::string out;
    for (const Plots::Axes& a : p.figs[p.at].axes) {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        ImageTabs::window_at(*d->image, a.box[0], a.box[1], &x0, &y0);
        ImageTabs::window_at(*d->image, a.box[2], a.box[3], &x1, &y1);
        char b[200];
        std::snprintf(b, sizeof b, "%saxes %d at %d,%d,%d,%d x %.4g..%.4g y %.4g..%.4g", out.empty() ? "" : " ; ", a.index, static_cast<int>(x0 / density_), static_cast<int>(y0 / density_),
                      static_cast<int>(x1 / density_), static_cast<int>(y1 / density_), a.lim[0], a.lim[1], a.lim[2], a.lim[3]);
        out += b;
    }
    return (out.empty() ? std::string("no axes") : out) + (p.where.empty() ? "" : " ; at " + p.where);
}

// ---------------------------------------------------------------- the mouse

namespace {

// The axes of a figure at a point of its picture (none: -1).
template <class Axes>
int axes_at(const std::vector<Axes>& axes, double ix, double iy) {
    for (size_t i = axes.size(); i-- > 0;)  // (the last drawn on top)
        if (axes[i].pans && ix >= axes[i].box[0] && ix <= axes[i].box[2] && iy >= axes[i].box[1] && iy <= axes[i].box[3]) return static_cast<int>(i);
    return -1;
}

// The data at a point of the picture in an axes.
template <class Axes>
void data_at(const Axes& a, double ix, double iy, double* x, double* y) {
    const double fx = (ix - a.box[0]) / std::max(1e-9, a.box[2] - a.box[0]), fy = (a.box[3] - iy) / std::max(1e-9, a.box[3] - a.box[1]);
    *x = unscaled(scaled(a.lim[0], a.log_x) + fx * (scaled(a.lim[1], a.log_x) - scaled(a.lim[0], a.log_x)), a.log_x);
    *y = unscaled(scaled(a.lim[2], a.log_y) + fy * (scaled(a.lim[3], a.log_y) - scaled(a.lim[2], a.log_y)), a.log_y);
}

std::string lim_line(int index, const double* lim) {
    char b[160];
    std::snprintf(b, sizeof b, "lim %d %.17g %.17g %.17g %.17g", index, lim[0], lim[1], lim[2], lim[3]);
    return b;
}

}  // namespace

bool App::plots_mouse_down(Pane& pane, const SDL_MouseButtonEvent& b, float px, float py) {
    if (!plots_ || !pane.doc || pane.doc->id != plots_->tab || !pane.doc->image || b.button != SDL_BUTTON_LEFT) return false;
    Plots& p = *plots_;
    if (p.figs.empty()) return false;
    Plots::Fig& f = p.figs[p.at];
    double ix = 0, iy = 0;
    if (!f.live || !ImageTabs::picture_at(*pane.doc->image, px, py, &ix, &iy)) return false;
    const int i = axes_at(f.axes, ix, iy);
    if (i < 0) return false;
    if (!alive(f.pid)) {  // (its process has ended: a picture from now)
        f.live = false;
        return false;
    }
    if (b.clicks == 2) {
        plots_ask(p.dir, f.name, "home");
        p.drag.on = false;
        return true;
    }
    p.drag.on = true;
    p.drag.axes = static_cast<size_t>(i);
    std::copy(std::begin(f.axes[static_cast<size_t>(i)].lim), std::end(f.axes[static_cast<size_t>(i)].lim), p.drag.lim);
    p.drag.ix = ix, p.drag.iy = iy;
    return true;
}

bool App::plots_mouse_motion(float px, float py, bool held) {
    if (!plots_ || plots_->figs.empty()) return false;
    Plots& p = *plots_;
    Doc* d = p.tab ? find_doc(p.tab) : nullptr;
    if (!d || !d->image) return false;
    Plots::Fig& f = p.figs[p.at];
    double ix = 0, iy = 0;
    if (!f.live || !ImageTabs::picture_at(*d->image, px, py, &ix, &iy)) return false;
    if (p.drag.on && held && p.drag.axes < f.axes.size()) {
        Plots::Axes& a = f.axes[p.drag.axes];
        const double* l = p.drag.lim;
        const double wx = scaled(l[1], a.log_x) - scaled(l[0], a.log_x), wy = scaled(l[3], a.log_y) - scaled(l[2], a.log_y);
        const double dx = (ix - p.drag.ix) / std::max(1e-9, a.box[2] - a.box[0]) * wx, dy = (iy - p.drag.iy) / std::max(1e-9, a.box[3] - a.box[1]) * wy;
        double lim[4] = {unscaled(scaled(l[0], a.log_x) - dx, a.log_x), unscaled(scaled(l[1], a.log_x) - dx, a.log_x), unscaled(scaled(l[2], a.log_y) + dy, a.log_y),
                         unscaled(scaled(l[3], a.log_y) + dy, a.log_y)};
        std::copy(std::begin(lim), std::end(lim), a.lim);
        plots_ask(p.dir, f.name, lim_line(a.index, lim));
        return true;
    }
    // (Not held: the data under the mouse, on the picture's bottom row.)
    const int i = axes_at(f.axes, ix, iy);
    std::string where;
    if (i >= 0) {
        double x = 0, y = 0;
        data_at(f.axes[static_cast<size_t>(i)], ix, iy, &x, &y);
        char b[96];
        std::snprintf(b, sizeof b, "x=%.5g y=%.5g", x, y);
        where = b;
    }
    if (where == p.where) return false;
    p.where = where;
    plots_show(false);
    return false;
}

bool App::plots_mouse_up() {
    if (!plots_ || !plots_->drag.on) return false;
    plots_->drag.on = false;
    return true;
}

// The wheel over a live figure's axes zooms it about the mouse.
bool App::plots_wheel(Pane& pane, float y, float mx, float my) {
    if (!plots_ || !pane.doc || pane.doc->id != plots_->tab || !pane.doc->image || y == 0) return false;
    Plots& p = *plots_;
    if (p.figs.empty()) return false;
    Plots::Fig& f = p.figs[p.at];
    double ix = 0, iy = 0;
    if (!f.live || !ImageTabs::picture_at(*pane.doc->image, mx, my, &ix, &iy)) return false;
    const int i = axes_at(f.axes, ix, iy);
    if (i < 0) return false;
    Plots::Axes& a = f.axes[static_cast<size_t>(i)];
    double cx = 0, cy = 0;
    data_at(a, ix, iy, &cx, &cy);
    const double by = std::pow(1.1, -static_cast<double>(y));  // (up: closer)
    const double sx = scaled(cx, a.log_x), sy = scaled(cy, a.log_y);
    double lim[4] = {unscaled(sx - (sx - scaled(a.lim[0], a.log_x)) * by, a.log_x), unscaled(sx + (scaled(a.lim[1], a.log_x) - sx) * by, a.log_x),
                     unscaled(sy - (sy - scaled(a.lim[2], a.log_y)) * by, a.log_y), unscaled(sy + (scaled(a.lim[3], a.log_y) - sy) * by, a.log_y)};
    std::copy(std::begin(lim), std::end(lim), a.lim);  // (the next turn of the wheel from here, before the drawing comes)
    plots_ask(p.dir, f.name, lim_line(a.index, lim));
    return true;
}

}  // namespace blit
