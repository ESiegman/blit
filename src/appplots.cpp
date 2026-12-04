// The Plots tab: what the Python processes blit starts show (matplotlib's
// figures, PIL's Image.show, OpenCV's imshow) in a tab of its own to the
// right, instead of a window of their own (and MATLAB's figures, from the
// runs blit starts: blit_figures below). Every process blit starts here
// (a terminal and what runs in it: Run, the tasks, the tests, the console;
// F5's debugpy) inherits blit_mpl, a matplotlib backend written to blit's
// cache, as MPLBACKEND, with a sitecustomize beside it that hooks PIL and
// OpenCV; each figure is drawn by Agg at the size the Plots tab has (a file
// beside the figures says it, kept up to date as the window changes) and
// written to BLIT_PLOTS, the folder blit watches. Where that folder is not
// there (a process on another machine with the helper on its path), a
// figure goes to the terminal as a kitty picture instead. The tab keeps
// every figure: [ and ] step through them, x drops one, y copies its file's
// path.
#include <SDL3/SDL.h>
#include <unistd.h>

#include <algorithm>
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
import base64
import io
import itertools
import os
import sys
import time
import warnings

_count = itertools.count()


def _size():
    """The Plots tab's size, in pixels, and its pixels to a point (1, or 2 on a Retina display)."""
    try:
        with open(os.path.join(os.environ.get("BLIT_PLOTS", ""), "size")) as f:
            w, h, scale = f.read().split()
        return int(w), int(h), float(scale)
    except (OSError, ValueError):
        return None


def send_png(data, title):
    """A picture (PNG) to blit: the Plots tab, else the terminal."""
    folder = os.environ.get("BLIT_PLOTS", "")
    if folder and os.path.isdir(folder):
        name = "%d-%d-%d" % (int(time.time() * 1000), os.getpid(), next(_count))
        with open(os.path.join(folder, name + ".title"), "w", encoding="utf-8") as f:
            f.write(title)
        tmp = os.path.join(folder, name + ".part")
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, os.path.join(folder, name + ".png"))
        return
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
    buf = io.BytesIO()
    fig.savefig(buf, format="png", dpi=dpi)
    manager = fig.canvas.manager
    title = manager.get_window_title() if manager is not None else ""
    if not title or title.startswith("Figure "):  # (matplotlib's own name: the figure's, or its first plot's, title says more)
        named = fig._suptitle.get_text() if getattr(fig, "_suptitle", None) is not None else ""
        named = named or next((a.get_title() for a in fig.get_axes() if a.get_title()), "")
        title = named or title
    send_png(buf.getvalue(), title or "Figure")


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

// blit_figures: what a MATLAB run blit started ends with (matlab.hpp's
// matlab_statement): the figures it left open, each exported at the Plots
// tab's size into BLIT_PLOTS (through a folder beside the pictures, then
// renamed into place, so that a picture is never seen half written), its
// title the figure's name, else its first axes' title. Nothing where there
// is no Plots tab (BLIT_PLOTS not set, or not a folder). print, not
// exportgraphics, which crops to what is drawn: the whole figure, laid out
// at the tab's size. Named by the time in UTC, as blit_mpl names Python's (datetime's
// 'now' is the local time, and posixtime takes a time with no zone as UTC).
constexpr const char* kBlitFigures = R"M(function blit_figures()
%BLIT_FIGURES The open figures into blit's Plots tab (written by blit).
folder = getenv('BLIT_PLOTS');
if isempty(folder) || exist(folder, 'dir') ~= 7
    return
end
w = 800; h = 600; scale = 1;
try
    said = strsplit(strtrim(fileread(fullfile(folder, 'size'))));
    w = str2double(said{1}); h = str2double(said{2}); scale = str2double(said{3});
catch
end
figs = findall(groot, 'Type', 'figure');
numbers = zeros(1, numel(figs));
for k = 1:numel(figs)
    if ~isempty(figs(k).Number)
        numbers(k) = double(figs(k).Number);
    end
end
[~, order] = sort(numbers);
part = fullfile(folder, 'matlab-part');
if ~isempty(figs) && exist(part, 'dir') ~= 7
    mkdir(part);
end
stamp = sprintf('%d-%d', round(posixtime(datetime('now', 'TimeZone', 'UTC')) * 1000), feature('getpid'));
ppi = get(groot, 'ScreenPixelsPerInch');
for k = 1:numel(order)
    f = figs(order(k));
    % (Its size on paper, which print keeps to: its window's, set, is now and
    % then put back by MATLAB as it places the window on its screen, after
    % print has run or before.)
    f.PaperUnits = 'inches';
    f.PaperPositionMode = 'manual';
    f.PaperPosition = [0 0 w h] / scale / ppi;
    called = f.Name;
    if isempty(called)
        ax = findobj(f, 'Type', 'axes');
        if ~isempty(ax)
            said = ax(end).Title.String;  % (the first made: findobj lists the newest first)
            if iscell(said)
                said = strjoin(said, ' ');
            end
            called = strtrim(char(said));
        end
    end
    if isempty(called)
        called = sprintf('Figure %d', numbers(order(k)));
    end
    name = sprintf('%s-%d', stamp, k);
    fid = fopen(fullfile(folder, [name '.title']), 'w', 'n', 'UTF-8');
    fprintf(fid, '%s', called);
    fclose(fid);
    png = fullfile(part, [name '.png']);
    print(f, png, '-dpng', sprintf('-r%d', round(ppi * scale)));  % (w by h of the tab's pixels)
    movefile(png, fullfile(folder, [name '.png']));
end
if exist(part, 'dir') == 7
    [~] = rmdir(part);  % (only if empty: another run's may be in it)
end
end
)M";

}  // namespace

// MATLAB's runs: blit_figures (above) written to blit's cache and put on
// MATLABPATH for every process blit starts, whether or not there is a Plots
// tab, so that a run's statement can always end with it.
void App::matlab_helpers() {
    const std::string dir = cache_dir() + "/matlab";
    std::string err, had;
    if (!fs_mkdirs(dir, &err)) return;
    if (!fs_read(dir + "/blit_figures.m", &had) || had != kBlitFigures) fs_write(dir + "/blit_figures.m", kBlitFigures, &err);
    const char* path = SDL_getenv("MATLABPATH");
    const std::string want = dir + (path && *path ? ":" + std::string(path) : std::string());
    ::setenv("MATLABPATH", want.c_str(), 1);
}

struct App::Plots {
    std::string dir;                // BLIT_PLOTS
    DirWatch watch;
    struct Fig {
        std::string path, title;
    };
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

// (Wake::kPlots) new pictures in the folder: each into the Plots tab, the
// newest shown.
void App::plots_take() {
    if (!plots_) return;
    Plots& p = *plots_;
    (void)p.watch.take();
    std::vector<std::string> fresh;
    for (const FsEntry& e : fs_list(p.dir))
        if (!e.dir && e.name.ends_with(".png")) {
            const std::string path = p.dir + "/" + e.name;
            if (std::ranges::none_of(p.figs, [&](const Plots::Fig& f) { return f.path == path; })) fresh.push_back(e.name);
        }
    if (fresh.empty()) return;
    std::ranges::sort(fresh);  // (by when they were made: their names start with it)
    for (const std::string& name : fresh) {
        Plots::Fig f;
        f.path = p.dir + "/" + name;
        fs_read(p.dir + "/" + name.substr(0, name.size() - 4) + ".title", &f.title);
        p.figs.push_back(std::move(f));
    }
    p.at = p.figs.size() - 1;
    plots_show(true);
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
    d->image = picture_view(f.path);
    if (d->image) ImageTabs::name(*d->image, f.title.empty() ? "Figure" : f.title);
    d->title = "Plots " + std::to_string(p.at + 1) + "/" + std::to_string(p.figs.size()) + (f.title.empty() ? "" : ": " + f.title);
    dirty_ = true;
}

// The Plots tab's keys: [ and ] the figure before and after, x the one shown
// dropped, y its file's path copied.
bool App::plots_key(const SDL_KeyboardEvent& k) {
    if (!plots_ || !pane_->doc || pane_->doc->id != plots_->tab || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    Plots& p = *plots_;
    if (p.figs.empty()) return false;
    switch (k.key) {
        case SDLK_LEFTBRACKET: p.at = p.at ? p.at - 1 : 0; break;
        case SDLK_RIGHTBRACKET: p.at = std::min(p.at + 1, p.figs.size() - 1); break;
        case SDLK_X: {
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
    for (size_t i = 0; i < plots_->figs.size(); ++i) *out += std::string(i == plots_->at ? " >" : " ") + plots_->figs[i].title;
    return true;
}

}  // namespace blit
