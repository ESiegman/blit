// The Plots tab: what the Python processes blit starts show (matplotlib's
// figures, PIL's Image.show, OpenCV's imshow) in a tab of its own to the
// right, instead of a window of their own (and MATLAB's figures, from the
// runs blit starts: blit_figures below). Every process blit starts here
// (a terminal and what runs in it: Run, the tasks, the tests, the console;
// F5's debugpy) inherits blit_mpl, a matplotlib backend written to blit's
// cache, as MPLBACKEND, with a sitecustomize beside it that hooks PIL and
// OpenCV; each figure is drawn by Agg at the size the Plots tab has (a file
// beside the figures says it, kept up to date as the window changes) and
// written to BLIT_PLOTS, the folder blit watches. A figure is drawn again
// at the tab's new size as that changes, by the process that showed it,
// while it lives (a thread of blit_mpl's watching the size file); else its
// picture is scaled. The processes blit starts on another machine get the
// same: blit_mpl written to blit's folder there, the variables given to
// every program blit starts there (Remote::set_spawn_env), a folder there
// watched (RemoteWatch) and each figure fetched into the folder here, its
// axes and data with it, the size and what is asked of it written there. Where the folder is not there (a process on
// another machine blit did not start, with the helper on its path), a
// figure goes to the terminal as a kitty picture instead. The tab keeps
// every figure: [ and ] step through them, x drops one, y copies its file's
// path. A matplotlib figure is live while its process goes on: blit_mpl
// writes its axes beside it, and the mouse pans and zooms them here, asking
// the process (NAME.in) for the limits worked out, which it draws again in
// place. Plotly's, Bokeh's and Altair's plots are blit_web's
// (webplots.cpp), written beside blit_mpl: a still picture here, and a page
// (NAME.html) that o opens in the browser.
#include <SDL3/SDL.h>
#include <memory>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <thread>

#include "appplots.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "imagetabs.hpp"
#include "matlabsession.hpp"
#include "picturestore.hpp"
#include "remote.hpp"
#include "remotewatch.hpp"
#include "threadstart.hpp"
#include "uri.hpp"
#include "wake.hpp"
#include "watch.hpp"
#include "webplots.hpp"

namespace blit {

namespace {

// blit_mpl: matplotlib's backend, and what PIL and OpenCV are given to show with.
constexpr const char* kBlitMpl = R"PY(# blit_mpl: what a Python process blit started shows (matplotlib's figures,
# PIL's and OpenCV's pictures), in blit's Plots tab: written as PNG files to
# the folder BLIT_PLOTS names, at the size its file "size" says, a figure
# drawn again as that size changes while the process lives; where that
# folder is not there, to the terminal as a kitty picture. (Written by blit.)
#
# A matplotlib figure stays live while the process does: its axes are
# written beside its picture (NAME.axes: each one's box in the picture's
# pixels, its limits and scales), and blit asks for other limits by lines
# appended to NAME.in ("lim I X0 X1 Y0 Y1", "home", "close"), which the
# thread here applies, drawing the figure again in place. A script that
# showed figures waits for them at its end, as a window's would, until
# blit lets them go (q in the Plots tab) or Ctrl+C.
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
_kept = {}  # (what is drawn again at a new size: name -> [draw, title, the size it was drawn at])
_kept_lock = threading.Lock()
_watching = False
_drew = {}  # (what each figure's NAME.data says, as its hash: written again only when it says something else)
_live = {}  # (live figures: name -> [figure, its first limits, how far NAME.in has been read, draw, title])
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
    tmp = os.path.join(folder, "%s.%d.part" % (file, os.getpid()))
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, os.path.join(folder, file))


def send_png(data, title, name=None, axes=None, series=None, beside=None):
    """A picture (PNG) to blit: the Plots tab (its name there; given, in
    place of the one it has), else the terminal (None). `axes`: a
    figure's, for it to be live (NAME.axes, written first); `series`, what
    its axes draw (NAME.data), for blit's data tips and brushing; `beside`,
    other files written before it, by what follows NAME (blit_web's page)."""
    folder = os.environ.get("BLIT_PLOTS", "")
    if folder and os.path.isdir(folder):
        name = name or "%d-%d-%d" % (int(time.time() * 1000), os.getpid(), next(_count))
        with open(os.path.join(folder, name + ".title"), "w", encoding="utf-8") as f:
            f.write(title)
        if axes:
            _write(folder, name + ".axes", axes.encode())
        if series and _drew.get(name) != hash(series):
            _write(folder, name + ".data", series.encode())
            _drew[name] = hash(series)
        for end, what in (beside or {}).items():
            _write(folder, name + end, what)
        _write(folder, name + ".png", data)
        return name
    out = sys.stdout
    if not out.isatty():
        return None
    b = base64.standard_b64encode(data).decode()
    parts = [b[i:i + 4096] for i in range(0, len(b), 4096)] or [""]
    for i, p in enumerate(parts):
        more = 1 if i + 1 < len(parts) else 0
        out.write("\x1b_G%s;%s\x1b\\" % ("a=T,f=100,m=%d" % more if i == 0 else "m=%d" % more, p))
    out.write("\n")
    out.flush()
    return None


def send_drawn(title, draw):
    """A picture drawn by draw(w, h, scale) (its PNG; w and h 0: at a size
    of its own) at the Plots tab's size, and drawn again at the tab's new
    size each time that changes while this process lives (8 at most, the
    newest; one dropped in blit is let go of)."""
    size = _size()
    data = draw(*size) if size else draw(0, 0, 1.0)
    name = send_png(data, title, None, getattr(draw, "axes", None), getattr(draw, "series", None), getattr(draw, "beside", None))
    if name and size:
        with _kept_lock:
            _kept[name] = [draw, title, size]
            while len(_kept) > 8:
                _kept.pop(next(iter(_kept)))
        _watch()
    return name


def _watch():
    global _watching
    if not _watching:
        _watching = True
        threading.Thread(target=_redraw, name="blit_mpl", daemon=True).start()


def _redraw():
    folder = os.environ.get("BLIT_PLOTS", "")
    seen = None
    turn = 0
    while os.path.isdir(folder):
        time.sleep(0.04)
        _serve(folder)
        turn += 1
        if turn % 5:
            continue
        size = _size()
        if size != seen:  # (still changing, as a window is dragged: drawn once it holds)
            seen = size
            continue
        if not size:
            continue
        with _kept_lock:
            todo = [(n, k) for n, k in _kept.items() if k[2] != size]
        for name, k in todo:
            data = None
            if os.path.exists(os.path.join(folder, name + ".png")):
                try:
                    data = k[0](*size)
                except Exception:
                    pass
            if data is None:  # (dropped in blit, or it cannot be drawn now)
                with _kept_lock:
                    _kept.pop(name, None)
                continue
            try:
                send_png(data, k[1], name, getattr(k[0], "axes", None), getattr(k[0], "series", None))
            except OSError:  # (the disk full, say: tried again at the next size)
                pass
            k[2] = size
    _live.clear()  # (blit has ended)


def _axes_of(fig, dpi):
    """Each of the figure's axes, a line: its index, its box in the
    picture's pixels from the top left (drawn at `dpi`), its limits, and
    its scales."""
    by = dpi / fig.dpi
    height = fig.bbox.height * by
    lines = []
    for i, ax in enumerate(fig.get_axes()):
        if getattr(ax, "name", "rectilinear") != "rectilinear":
            continue  # (a polar plot, a 3-D one: not panned here)
        x0, y0, x1, y1 = (v * by for v in ax.bbox.extents)
        xl, yl = ax.get_xlim(), ax.get_ylim()
        lines.append("%d %.2f %.2f %.2f %.2f %r %r %r %r %s %s" % (i, x0, height - y1, x1, height - y0, float(xl[0]), float(xl[1]),
                                                                   float(yl[0]), float(yl[1]), ax.get_xscale(), ax.get_yscale()))
    return "\n".join(lines) + "\n" if lines else None


def _series_of(fig):
    """What each axes draws, a line each: its index, a name (the label, else
    "Line 1"), its x and its y, comma-separated: lines' data and scatters'
    points (200,000 at most each)."""
    out = []
    for i, ax in enumerate(fig.get_axes()):
        if getattr(ax, "name", "rectilinear") != "rectilinear":
            continue
        k = 0
        # (A scatter's points are at offsets in the data. fill_between's area
        # and error bars' lines have none, and say one at 0, 0.)
        at_points = [c for c in ax.collections if c.get_offset_transform().contains_branch(ax.transData)]
        for kind, things in (("Line", ax.get_lines()), ("Scatter", at_points)):
            for t in things:
                k += 1
                try:
                    xy = t.get_xydata() if kind == "Line" else t.get_offsets()
                    xs = [float(v) for v in xy[:, 0]]
                    ys = [float(v) for v in xy[:, 1]]
                except Exception:
                    continue
                if not xs or len(xs) > 200000:
                    continue
                label = str(t.get_label() or "")
                if not label or label.startswith("_"):
                    label = "%s %d" % (kind, k)
                label = label.replace("\t", " ").replace("\n", " ")
                out.append("%d\t%s\t%s\t%s" % (i, label, ",".join(repr(v) for v in xs), ",".join(repr(v) for v in ys)))
    return "\n".join(out) + "\n" if out else None


def _apply(entry, line):
    """One of blit's asks of a live figure: True if it is to be drawn again."""
    fig, first = entry[0], entry[1]
    words = line.split()
    if not words:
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


def _serve(folder):
    """(The thread's) blit's asks of the live figures, as they come: each
    drawn again in place at the size it was last drawn."""
    for name in list(_live):
        entry = _live[name]
        try:
            with open(os.path.join(folder, name + ".in"), "rb") as f:
                f.seek(entry[2])
                got = f.read()
        except OSError:
            continue
        got = got[:got.rfind(b"\n") + 1]
        if not got:
            continue
        entry[2] += len(got)
        again = False
        for line in got.decode("utf-8", "replace").splitlines():
            if line.strip() == "close":
                _live.pop(name, None)
                again = False
                break
            try:
                again = _apply(entry, line) or again
            except Exception:  # (limits matplotlib does not take: the figure as it was, and still answered)
                pass
        if again:
            draw, size = entry[3], _size()
            with _kept_lock:
                k = _kept.get(name)
                if k and size:
                    k[2] = size
            try:
                data = draw(*size) if size else draw(0, 0, 1.0)
                send_png(data, entry[4], name, getattr(draw, "axes", None), getattr(draw, "series", None))
            except Exception:
                continue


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
    folder = os.environ.get("BLIT_PLOTS", "")
    sys.stderr.write("blit: the figure is live in the Plots tab (q there lets it go, as Ctrl+C here does)\n")
    sys.stderr.flush()
    try:
        while _live and os.path.isdir(folder):
            time.sleep(0.05)
    except KeyboardInterrupt:
        pass


def _keep(fig, name, draw, title):
    """The figure live from now: blit's asks of it answered."""
    if os.environ.get("BLIT_PLOTS_LIVE", "1") == "0" or not getattr(draw, "axes", None):
        return
    first = not _live
    _live[name] = [fig, [(ax.get_xlim(), ax.get_ylim()) for ax in fig.get_axes()], 0, draw, title]
    _watch()
    if first:
        atexit.register(_wait)


def _draw_figure(fig):
    def draw(w, h, scale):
        if w and h:
            # (never smaller than a figure can be read at, 560 by 380 points: a
            # short tab's picture drawn larger, of the tab's shape, and shown smaller)
            grow = max(1.0, 560.0 * scale / w, 380.0 * scale / h)
            w, h = w * grow, h * grow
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
        try:
            draw.axes = _axes_of(fig, dpi)
        except Exception:
            draw.axes = None
        try:
            draw.series = _series_of(fig)
        except Exception:
            draw.series = None
        return buf.getvalue()
    draw.axes = None
    return draw


def show_figure(fig):
    manager = fig.canvas.manager
    title = manager.get_window_title() if manager is not None else ""
    if not title or title.startswith("Figure "):  # (matplotlib's own name: the figure's, or its first plot's, title says more)
        named = fig._suptitle.get_text() if getattr(fig, "_suptitle", None) is not None else ""
        named = named or next((a.get_title() for a in fig.get_axes() if a.get_title()), "")
        title = named or title
    draw = _draw_figure(fig)
    name = send_drawn(title or "Figure", draw)
    if name:
        _keep(fig, name, draw, title or "Figure")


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
            _wait_at_end = kwargs.get("block", args[0] if args else None) is not False  # (as the last one asks)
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
            if image.mode not in ("1", "L", "LA", "I", "I;16", "P", "RGB", "RGBA"):  # (what a PNG holds)
                from PIL.Image import getmodebase
                to = {"La": "LA", "PA": "RGBA", "RGBa": "RGBA"}.get(image.mode)
                image = image.convert(to or ("L" if getmodebase(image.mode) == "L" else "RGB"))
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

// sitecustomize: PIL and OpenCV, and what blit_web shows (Plotly, Bokeh,
// Altair: webplots.cpp), hooked as they are imported; the
// sitecustomize the process would have had otherwise run after.
constexpr const char* kSiteCustomize = R"PY(# blit's: PIL's Image.show() and OpenCV's imshow() into blit's Plots tab, and
# Plotly's, Bokeh's and Altair's plots (blit_web), hooked as each is imported; then the sitecustomize this one stands in front
# of, if there is one. (Written by blit.)
import importlib.abc
import importlib.util
import os
import sys

_here = os.path.dirname(os.path.abspath(__file__))


class _Hook(importlib.abc.MetaPathFinder):
    names = {"PIL.ImageShow": "pil", "cv2": "cv2", "plotly.io._renderers": "web", "bokeh.io.showing": "web", "altair": "web"}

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
                if kind == "web":
                    import blit_web
                    blit_web.HOOKS[name](module)
                    return
                import blit_mpl
                if kind == "pil":
                    blit_mpl.pil_viewer()
                else:
                    blit_mpl.cv2_show(module)
            except Exception:
                pass

        loader.exec_module = exec_module
        return spec


# (Another blit's folder may be on the path too, a login's or that of the
# blit this one was started in: hooked once, by the first.)
if not any(type(_f).__name__ == "_Hook" and "PIL.ImageShow" in getattr(_f, "names", ()) for _f in sys.meta_path):
    sys.meta_path.insert(0, _Hook())

# (the next sitecustomize on the path, as Python would have run it: after
# this one, never one before it, which has run)
_dirs = [os.path.abspath(_d or ".") for _d in sys.path]
for _d in _dirs[_dirs.index(_here) + 1 if _here in _dirs else 0:]:
    if _d == _here:
        continue
    _f = os.path.join(_d, "sitecustomize.py")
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
constexpr const char* kBlitFigures = R"M(function blit_figures(mode)
%BLIT_FIGURES The open figures into blit's Plots tab (written by blit).
% blit_figures('live'), from a timer while a run goes on: each figure's
% picture drawn again in place as the run changes it, so that an animation
% (a drawnow or pause loop) plays in the tab; the run's end draws the last.
if nargin < 1
    mode = '';
end
live = strcmp(mode, 'live');
folder = getenv('BLIT_PLOTS');
if isempty(folder) || exist(folder, 'dir') ~= 7
    return
end
% blit_figures('start'), before the run's code: that timer (none where the
% MATLAB blit keeps running has one going for the run).
if strcmp(mode, 'start')
    try
        if isempty(timerfindall('Name', 'blit_live'))
            start(timer('Name', 'blit_live', 'ExecutionMode', 'fixedSpacing', 'Period', 0.25, 'StartDelay', 0.25, 'BusyMode', 'drop', ...
                'TimerFcn', @(~, ~) blit_figures('live')));
        end
    catch
    end
    return
end
if ~live
    try
        delete(timerfindall('Name', 'blit_live'));
    catch
    end
end
w = 800; h = 600; scale = 1;
try
    said = strsplit(strtrim(fileread(fullfile(folder, 'size'))));
    w = str2double(said{1}); h = str2double(said{2}); scale = str2double(said{3});
catch
end
% (A tall tab's figure drawn landscape, 4:3, not at the tab's shape: drawn
% 748 by 1507, a plot was squeezed flat.)
h = min(h, round(w * 3 / 4));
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
    if isempty(called)  % (a whole figure's title: sgtitle's, a tiled layout's)
        try
            sup = [findall(f, 'Type', 'subplottext'); findall(f, 'Type', 'tiledlayout')];
            for i = 1:numel(sup)
                if isprop(sup(i), 'String')
                    said = sup(i).String;
                else
                    said = sup(i).Title.String;
                end
                if iscell(said)
                    said = strjoin(said, ' ');
                end
                if ~isempty(strtrim(char(said)))
                    called = strtrim(char(said));
                    break
                end
            end
        catch
        end
    end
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
    % (A figure drawn live keeps its name: the same picture, drawn again.)
    name = getappdata(f, 'blit_live');
    if isempty(name)
        name = sprintf('%s-%d', stamp, k);
        if live
            setappdata(f, 'blit_live', name);
        end
    end
    fid = fopen(fullfile(folder, [name '.title']), 'w', 'n', 'UTF-8');
    fprintf(fid, '%s', called);
    fclose(fid);
    png = fullfile(part, [name '.png']);
    picture(f, png, w, h, scale, ppi);
    movefile(png, fullfile(folder, [name '.png']));
end
if exist(part, 'dir') == 7
    [~] = rmdir(part);  % (only if empty: another run's may be in it)
end
end
)M";

// blit_profile: what Record runs after a MATLAB run configuration's
// statement, under MATLAB's profiler (profile.cpp): profile('info')'s
// table of functions written as JSON for blit (profread.cpp's
// parse_matlab_profile): each function's name, file, total time and calls,
// its children (index from 1, time), its callers, and its lines (line,
// calls, time). Cells, so that one of each is still a list in the JSON.
constexpr const char* kBlitProfile = R"M(function blit_profile(out)
%BLIT_PROFILE What MATLAB's profiler timed, into a file blit reads (written by blit).
info = profile('info');
ft = info.FunctionTable;
fns = cell(1, numel(ft));
for k = 1:numel(ft)
    f = ft(k);
    kids = {};
    if ~isempty(f.Children)
        kids = num2cell([[f.Children.Index]' [f.Children.TotalTime]'], 2);
    end
    parents = {};
    if ~isempty(f.Parents)
        parents = num2cell([f.Parents.Index]);
    end
    lines = {};
    if ~isempty(f.ExecutedLines)
        lines = num2cell(f.ExecutedLines(:, 1:3), 2);
    end
    fns{k} = struct('name', f.FunctionName, 'file', f.FileName, 'type', f.Type, 'total', f.TotalTime, ...
        'calls', f.NumCalls, 'children', {kids}, 'parents', {parents}, 'lines', {lines});
end
fid = fopen(out, 'w', 'n', 'UTF-8');
fprintf(fid, '%s', jsonencode(struct('blit_matlab_profile', 1, 'functions', {fns})));
fclose(fid);
end
)M";

}  // namespace

// MATLAB's runs: blit_figures (above) written to blit's cache and put on
// MATLABPATH for every process blit starts, whether or not there is a Plots
// tab, so that a run's statement can always end with it.
void PlotsFeature::matlab_helpers() {
    const std::string dir = cache_dir() + "/matlab";
    std::string err, had;
    if (!fs_mkdirs(dir, &err)) return;
    const std::string figures = kBlitFigures + std::string(matlab_picture_function());
    if ((!fs_read(dir + "/blit_figures.m", &had) || had != figures) && !fs_write(dir + "/blit_figures.m", figures, &err)) status_.notify("Cannot write " + dir + "/blit_figures.m: " + err, 1);
    if ((!fs_read(dir + "/blit_profile.m", &had) || had != kBlitProfile) && !fs_write(dir + "/blit_profile.m", kBlitProfile, &err)) status_.notify("Cannot write " + dir + "/blit_profile.m: " + err, 1);  // (Record's: profile.cpp)
    if ((!fs_read(dir + "/blit_session.m", &had) || had != matlab_session_helper()) && !fs_write(dir + "/blit_session.m", matlab_session_helper(), &err))
        status_.notify("Cannot write " + dir + "/blit_session.m: " + err, 1);  // (the MATLAB kept at its prompt, and the debug adapter's)
    const char* path = SDL_getenv("MATLABPATH");
    const std::string want = dir + (path && *path ? ":" + std::string(path) : std::string());
    ::setenv("MATLABPATH", want.c_str(), 1);
}

namespace {

// What is written for Python to find (on PYTHONPATH), here and on another machine.
std::array<std::pair<std::string_view, std::string>, 3> python_files() {
    return {{{"/blit_mpl.py", kBlitMpl}, {"/blit_web.py", std::string(web_plots_module())}, {"/sitecustomize.py", kSiteCustomize}}};
}

// What the processes blit starts on another machine are given (Remote's
// spawn_env, asked on the thread starting one): the first time on a
// connection, blit_mpl and sitecustomize written to blit's folder there and
// a folder made for their figures, with the size written in it, before the
// program starts, so that it finds them; then the variables naming them.
// Kept apart from the Plots tab (shared with the connections' threads).
struct FarSetup {
    std::string token;  // (this blit's, in its folders' names there)
    std::mutex mu;
    std::condition_variable cv;
    struct Made {
        u32 connection = 0;
        std::string dir, path;  // the figures' folder, and the login's PYTHONPATH
    };
    std::map<std::string, Made> done;                          // (mu) by host
    std::set<std::string> busy;                                // (mu) hosts being set up
    std::string size;                                          // (mu) what the size file says here

    // PYTHONPATH as a login there has it: blit's folder goes before it, not in its place.
    static std::string login_path(Remote& r) {
        RemoteProc p;
        p.errors = false, p.bare = true;
        std::string err, out;
        const bool windows = r.windows();
        if (!r.spawn(windows ? std::vector<std::string>{"cmd", "/c", "echo", "%PYTHONPATH%"} : std::vector<std::string>{"/bin/sh", "-c", "printf '%s' \"$PYTHONPATH\""}, "/", {}, &p, &err)) return {};
        ::close(p.in);
        const u64 until = now_ns() + 10'000'000'000;
        for (char b[4096]; now_ns() < until;) {
            pollfd f{p.out, POLLIN, 0};
            if (::poll(&f, 1, 200) <= 0) continue;
            const ssize_t n = ::read(p.out, b, sizeof b);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            out.append(b, static_cast<size_t>(n));
        }
        ::close(p.out);
        r.end(p.id, 0, 1000);
        while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
        return windows && out == "%PYTHONPATH%" ? std::string() : out;
    }

    std::vector<std::string> env(Remote& r) {
        thread_local bool asking = false;  // (login_path's own program is given nothing)
        if (asking) return {};
        const std::string cache = r.cache(), host = r.host();
        const u32 conn = r.connection();
        if (cache.empty() || !conn) return {};
        const std::string py = cache + "/python", dir = cache + "/plots/" + token;
        std::unique_lock lock(mu);
        cv.wait(lock, [&] { return !busy.contains(host); });
        if (const auto it = done.find(host); it == done.end() || it->second.connection != conn) {
            busy.insert(host);
            const std::string said = size;
            lock.unlock();
            std::string err;
            bool ok = true;
            r.make_dir(py, true, &err);
            for (const auto& [name, text] : python_files()) {
                std::string had;
                if (r.read(py + std::string(name), 1u << 20, &had) != 0 || had != text) ok &= r.write(py + std::string(name), text, &err);
            }
            ok = ok && r.make_dir(dir, true, &err);
            if (ok && !said.empty()) r.write(dir + "/size", said, &err);
            asking = true;
            const std::string path = ok ? login_path(r) : std::string();
            asking = false;
            lock.lock();
            busy.erase(host);
            if (ok) done[host] = {conn, dir, path};
            cv.notify_all();
            if (!ok) return {};  // (none: a backend it cannot find would fail matplotlib)
            post_wake(Wake::kPlots);
        }
        std::vector<std::string> vars = {"PYTHONPATH+=" + py, "MPLBACKEND=module://blit_mpl", "BLIT_PLOTS=" + dir};
        if (const std::string& path = done[host].path; !path.empty()) vars.push_back("PYTHONPATH=" + path);
        return vars;
    }
};

}  // namespace

struct PlotsFeature::Plots {
    std::string dir;                // BLIT_PLOTS
    DirWatch watch;
    // A live figure's axes (NAME.axes): its box in the picture's pixels (from
    // the top left), its limits, and whether each way is logarithmic.
    using Axes = PlotAxes;  // (plotfiles.hpp)
    struct Fig {
        std::string path, title;
        i64 stamp = 0;              // (its file's time: drawn again at a new size when it changes)
        std::string name;           // its picture's name without .png
        int version = 0;            // how many times it has been drawn again
        long pid = 0;               // the process that showed it (0: one on another machine, `there`)
        long there = 0;
        std::vector<Axes> axes;     // (none: not a live figure, a picture)
        bool live = false;          // its process asked about it still (not let go)
        bool page = false;          // it has a live page (NAME.html: blit_web's), here or where it was made
        std::string note;           // why there is no picture of it (NAME.note)
        // What its axes draw (NAME.data), for data tips and brushing: read
        // when first asked, again once it is drawn again.
        std::vector<PlotSeries> series;
        int series_of = -1;         // (the version it was read for)
    };
    // A drag panning an axes: which, its limits when it started, and where.
    struct Drag {
        bool on = false;
        std::string fig;            // (its figure's picture: another shown since ends the drag)
        size_t axes = 0;
        double lim[4] = {};
        double ix = 0, iy = 0;
        double at_x = 0, at_y = 0;  // (where it is now)
        bool moved = false;         // (not yet: a click, a data tip)
        bool brush = false;         // (with Shift: the points in its rectangle chosen)
        bool pans = false;          // (the figure's process lives: it pans)
        double scale = 1;           // (the picture's pixels to the screen's, as it is shown)
    } drag;
    std::string tip;                // the point clicked's data tip, after the figure's title
    std::string where;              // the data at the mouse, on the picture's bottom row
    std::vector<Fig> figs;          // every one shown, the oldest first
    size_t at = 0;                  // the one the tab shows
    u64 tab = 0;                    // the Plots tab's doc
    std::string size_said;          // (what the size file says)

    // Another machine's processes: its folder there (blit's cache there,
    // plots/ and this blit's token), watched once made (FarSetup).
    struct Far {
        std::string dir;
        std::unique_ptr<RemoteWatch> watch;
        std::string size_said;
    };
    std::map<std::string, Far> far;  // by host
    std::shared_ptr<FarSetup> setup = std::make_shared<FarSetup>();

    // What is asked of other machines (sizes written, figures fetched), on
    // a thread of its own, a job at a time.
    std::mutex mu;
    std::condition_variable_any cv;
    std::deque<std::function<void(std::stop_token)>> jobs;
    std::map<std::string, std::string> size_due;  // (mu) the size to write there, by host
    struct There {
        std::string host, path;  // its host and its picture's path there
        bool page = false;       // (it has a page there, fetched when it is asked for)
    };
    std::map<std::string, There> from;            // (mu) a fetched figure, by its name here
    struct Page {
        std::string path, err;  // the file here (""), or why there is none
    };
    std::vector<Page> pages;                      // (mu) pages fetched, for the main thread to open
    std::map<std::string, i64> fetched;           // (the thread's) each file there as fetched: its time and size
    std::set<std::string> fetch_due;              // (mu) hosts whose folder is to be looked at
    std::set<std::string> asks_due;               // (mu) figures (their names) with asks to be written there
    std::vector<std::string> gone;                // (mu) figures whose process there has ended
    std::map<std::string, u64> seen_alive;        // (the thread's) when each figure's process there was last looked for
    std::jthread worker;                          // (last: stopped first)

    void ask(std::function<void(std::stop_token)> job) {
        {
            std::lock_guard lock(mu);
            jobs.push_back(std::move(job));
        }
        cv.notify_all();
    }
    void run(std::stop_token st) {
        while (!st.stop_requested()) {
            std::function<void(std::stop_token)> job;
            {
                std::unique_lock lock(mu);
                if (!cv.wait(lock, st, [&] { return !jobs.empty(); })) return;
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            job(st);
        }
    }
    // (the thread's) The size a figure is to be drawn at, written to the folder there.
    void write_size(const std::string& host, const std::string& there) {
        std::string said;
        {
            std::lock_guard lock(mu);
            const auto it = size_due.find(host);
            if (it == size_due.end()) return;
            said = std::move(it->second);
            size_due.erase(it);
        }
        const std::shared_ptr<Remote> r = Remote::get(host);
        std::string err;
        if (r && r->state() == Remote::kReady) r->write(there + "/size", said, &err);
    }
    // The figures of a host fetched (once for several changes there, while the thread is busy).
    void fetch_soon(const std::string& host, const std::string& there) {
        {
            std::lock_guard lock(mu);
            if (!fetch_due.insert(host).second) return;
        }
        ask([this, host, there](std::stop_token st) { fetch(host, there, st); });
    }
    // What was asked of a figure (its NAME.in here) written there, and
    // whether its process is still there to read it: once for all that is
    // asked while the thread is busy.
    void asks_soon(const std::string& name) {
        There there;
        {
            std::lock_guard lock(mu);
            const auto it = from.find(name + ".png");
            if (it == from.end() || !asks_due.insert(name).second) return;
            there = it->second;
        }
        ask([this, name, there](std::stop_token) { send_asks(name, there.host, there.path); });
    }
    void send_asks(const std::string& name, const std::string& host, const std::string& picture) {
        {
            std::lock_guard lock(mu);
            asks_due.erase(name);
        }
        const std::shared_ptr<Remote> r = Remote::get(host);
        if (!r || r->state() != Remote::kReady) return;
        std::string asked, err;
        if (fs_read(dir + "/" + name + ".in", &asked) && !asked.empty()) r->write(picture.substr(0, picture.size() - 4) + ".in", asked, &err);
        look_alive(name, *r);
    }
    // (the thread's) Whether the process that drew a figure there goes on,
    // looked at every 2 seconds at most.
    void look_alive(const std::string& name, Remote& r) {
        u64& last = seen_alive[name];
        if ((last && now_ns() - last < 2'000'000'000) || r.windows()) return;
        last = now_ns();
        RemoteProc p;
        p.errors = false, p.bare = true;
        std::string err;
        if (!r.spawn({"/bin/sh", "-c", "kill -0 \"$1\"", "sh", std::to_string(pid_of(name))}, "/", {}, &p, &err)) return;
        ::close(p.in);
        ::close(p.out);
        const int code = r.end(p.id, 0, 10'000);
        if (code <= 0 || code > 128) return;  // (it goes on, or could not be asked)
        {
            std::lock_guard lock(mu);
            gone.push_back(name);
        }
        post_wake(Wake::kPlots);
    }
    // A figure's name is TIME-PID-N (blit_mpl's, blit_figures'): its process.
    static long pid_of(const std::string& name) {
        const size_t a = name.find('-');
        return a != std::string::npos && name.find('-', a + 1) != std::string::npos ? std::atol(name.c_str() + a + 1) : 0;
    }
    // (the thread's) The figures there not fetched yet, or drawn again since,
    // into the folder here, each with its axes and what they draw (NAME.axes,
    // NAME.data), which are put here first.
    void fetch(const std::string& host, const std::string& there, std::stop_token st) {
        {
            std::lock_guard lock(mu);
            fetch_due.erase(host);
        }
        const std::shared_ptr<Remote> r = Remote::get(host);
        std::vector<RemoteEntry> list;
        if (!r || r->state() != Remote::kReady || !r->list(there, &list)) return;
        std::ranges::sort(list, {}, &RemoteEntry::name);  // (by when they were made: their names start with it)
        std::set<std::string> names;
        for (const RemoteEntry& e : list) names.insert(e.name);
        // (one file beside a figure, if it is there and has changed since)
        auto bring = [&](const std::string& name, u64 most) {
            RemoteStat s;
            std::string data, err;
            if (!names.contains(name) || !r->stat(there + "/" + name, &s) || s.kind != 1) return;
            const i64 stamp = s.modified_ns ^ static_cast<i64>(s.size) << 1;
            i64& had = fetched[host + ":" + there + "/" + name];
            if (had == stamp || r->read(there + "/" + name, most, &data) != 0 || !fs_write(dir + "/" + name + ".part", data, &err)) return;
            if (std::rename((dir + "/" + name + ".part").c_str(), (dir + "/" + name).c_str()) == 0) had = stamp;
        };
        for (const RemoteEntry& e : list) {
            if (st.stop_requested()) return;
            if (e.dir || !e.name.ends_with(".png")) continue;
            const std::string path = there + "/" + e.name, stem = e.name.substr(0, e.name.size() - 4);
            RemoteStat s;
            if (!r->stat(path, &s) || s.kind != 1) continue;
            const i64 stamp = s.modified_ns ^ static_cast<i64>(s.size) << 1;
            const std::string key = host + ":" + path;
            if (const auto it = fetched.find(key); it != fetched.end() && it->second == stamp) continue;
            bring(stem + ".data", 256u << 20);
            bring(stem + ".axes", 1u << 20);
            std::string png, title, err;
            if (r->read(path, 64u << 20, &png) != 0) continue;
            r->read(there + "/" + stem + ".title", 4096, &title);
            if (std::string note; std::ranges::any_of(list, [&](const RemoteEntry& o) { return o.name == stem + ".note"; }) && r->read(there + "/" + stem + ".note", 4096, &note) == 0)
                (void)fs_write(dir + "/" + stem + ".note", note, &err);
            (void)fs_write(dir + "/" + stem + ".title", title, &err);  // (none: the figure is shown untitled)
            if (!fs_write(dir + "/" + stem + ".part", png, &err)) continue;
            {
                std::lock_guard lock(mu);
                from[e.name] = {host, path, std::ranges::any_of(list, [&](const RemoteEntry& o) { return o.name == stem + ".html"; })};
            }
            std::rename((dir + "/" + stem + ".part").c_str(), (dir + "/" + e.name).c_str());
            fetched[key] = stamp;
        }
    }
    // (the thread's) A figure's live page, and the scripts it reads from
    // beside it, brought here: the browser opens it from this machine.
    void fetch_page(const There& t) {
        const std::string stem = t.path.substr(0, t.path.size() - 4), name = stem.substr(stem.rfind('/') + 1);
        const std::string plots_there = stem.substr(0, stem.rfind('/', stem.rfind('/') - 1) + 1), plots_here = dir.substr(0, dir.rfind('/') + 1);
        const std::shared_ptr<Remote> r = Remote::get(t.host);
        Page got;
        std::string page;
        if (!r || r->state() != Remote::kReady) got.err = "not connected to " + t.host;
        else if (r->read(stem + ".html", 64u << 20, &page) != 0) got.err = "its page cannot be read on " + t.host;
        if (got.err.empty()) (void)fs_mkdirs(plots_here + "lib", &got.err);
        for (const std::string& s : got.err.empty() ? web_page_scripts(page) : std::vector<std::string>{}) {
            std::string script;
            if (fs_kind(plots_here + s) == 1) continue;
            if (r->read(plots_there + s, 64u << 20, &script) != 0) got.err = "its scripts cannot be read on " + t.host;
            else if (fs_write(plots_here + s + ".part", script, &got.err)) std::rename((plots_here + s + ".part").c_str(), (plots_here + s).c_str());
            if (!got.err.empty()) break;
        }
        if (got.err.empty() && fs_write(dir + "/" + name + ".html", page, &got.err)) got.path = dir + "/" + name + ".html";
        {
            std::lock_guard lock(mu);
            pages.push_back(std::move(got));
        }
        post_wake(Wake::kPlots);
    }
};

// Every process blit starts from here on gets blit_mpl (and the folder its
// pictures go to): written to blit's cache, and put in blit's own
// environment, which they inherit. (python.plots = false: none of it.)
void PlotsFeature::start() {
    if (!workspace_.config().python_plots || plots_) return;
    auto p = std::make_shared<Plots>();
    const std::string py = cache_dir() + "/python";
    std::string err;
    if (!fs_mkdirs(py, &err)) return;
    for (const auto& [name, text] : python_files()) {
        std::string had;
        if ((!fs_read(py + std::string(name), &had) || had != text) && !fs_write(py + std::string(name), text, &err)) status_.notify("Cannot write " + py + std::string(name) + ": " + err, 1);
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
    p->watch.set_notify([] { post_wake(Wake::kPlots); });  // (watched from the first frame: plots_size)
    char token[32];
    std::snprintf(token, sizeof token, "%d-%08x", static_cast<int>(::getpid()), static_cast<unsigned>(std::random_device{}()));
    p->setup->token = token;
    Remote::set_spawn_env([s = p->setup](Remote& r) { return s->env(r); });
    p->worker = jthread_start([q = p.get()](std::stop_token st) { q->run(st); });
    plots_ = std::move(p);
}

namespace {

// A live figure's axes (NAME.axes), read.
std::vector<PlotAxes> read_axes(const std::string& file) {
    std::string text;
    return fs_read(file, &text) ? plot_axes_read(text) : std::vector<PlotAxes>{};
}

bool alive(long pid) { return pid > 0 && (::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM); }

// Data to the scale it is drawn in (a logarithmic axis's: its log), and back.
double scaled(double v, bool log) { return log ? std::log10(std::max(v, 1e-300)) : v; }
double unscaled(double v, bool log) { return log ? std::pow(10.0, v) : v; }

}  // namespace

// What blit asks of a live figure's process (a line appended to NAME.in:
// "lim I X0 X1 Y0 Y1", "home", "close").
static void plots_ask(const std::string& dir, const std::string& name, const std::string& line) {
    if (FILE* f = std::fopen((dir + "/" + name + ".in").c_str(), "a")) {
        std::fputs((line + "\n").c_str(), f);
        std::fclose(f);
    }
}

// (Of a figure's process here or there: one there reads them once they are written there.)
void PlotsFeature::ask_figure(size_t fig, const std::string& line) {
    const Plots::Fig& f = plots_->figs[fig];
    plots_ask(plots_->dir, f.name, line);
    if (f.there) plots_->asks_soon(f.name);
    else matlab_.matlab_figure_asked(f.pid);
}

// (Wake::kPlots) new pictures in the folder: each into the Plots tab, the
// newest shown.
void PlotsFeature::take() {
    if (!plots_) return;
    Plots& p = *plots_;
    (void)p.watch.take();
    // Another machine's folders: watched once made, and what changed in them fetched.
    {
        std::lock_guard lock(p.setup->mu);
        for (const auto& [host, made] : p.setup->done)
            if (Plots::Far& f = p.far[host]; !f.watch) {
                f.dir = made.dir;
                f.watch = std::make_unique<RemoteWatch>();
                f.watch->set_poll_ms(500);
                f.watch->set_notify([] { post_wake(Wake::kPlots); });
                f.watch->watch(remote_prefix(host) + f.dir);
                f.size_said = p.setup->size;  // (written there as it was made)
                p.fetch_soon(host, f.dir);
            }
    }
    for (auto& [host, f] : p.far) {
        if (!f.watch) continue;
        const DirWatch::Changed c = f.watch->take();
        if (c.dirs.empty() && c.trees.empty()) continue;
        p.fetch_soon(host, f.dir);
    }
    // Those whose process there has ended: pictures from now, their data still.
    std::vector<std::string> gone;
    {
        std::lock_guard lock(p.mu);
        gone.swap(p.gone);
    }
    for (Plots::Fig& f : p.figs)
        if (f.live && std::ranges::contains(gone, f.name)) {
            f.live = false;
            f.axes = read_axes(p.dir + "/" + f.name + ".axes");  // (as drawn: not the limits asked for since)
            if (&f == &p.figs[p.at]) p.where.clear(), show(false);
        }
    std::vector<Plots::Page> pages;
    {
        std::lock_guard lock(p.mu);
        pages.swap(p.pages);
    }
    for (const Plots::Page& g : pages) {
        if (!g.path.empty()) open_page(g.path);
        else status_.notify("Cannot open it live: " + g.err, 1);
    }
    size();
    // Each figure here: one drawn again at a new size read again.
    bool redrawn = false, retitled = false;
    for (Plots::Fig& f : p.figs)
        if (const i64 st = file_stamp(f.path); st != f.stamp) {
            redrawn |= f.stamp != 0 && st != 0;
            if (f.stamp != 0 && st != 0 && !f.name.empty()) {  // (drawn again: at a new size, or a live one's new limits)
                ++f.version;
                if (!f.axes.empty()) f.axes = read_axes(p.dir + "/" + f.name + ".axes");
                std::string title;  // ("Step 40 of 60")
                if (fs_read(p.dir + "/" + f.name + ".title", &title)) retitled |= title != f.title, f.title = std::move(title);
            }
            f.stamp = st;
        }
    if (redrawn) views_.pictures_recheck(), status_.redraw();
    if (retitled) show(false);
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
        f.stamp = file_stamp(f.path);
        fs_read(p.dir + "/" + name.substr(0, name.size() - 4) + ".title", &f.title);
        f.name = name.substr(0, name.size() - 4);
        bool far;  // (one fetched from another machine: a picture)
        {
            std::lock_guard lock(p.mu);
            const auto it = p.from.find(name);
            far = it != p.from.end();
            f.page = far && it->second.page;
        }
        (far ? f.there : f.pid) = Plots::pid_of(f.name);
        if (f.pid || f.there) f.axes = read_axes(p.dir + "/" + f.name + ".axes");
        f.live = !f.axes.empty() && (far || alive(f.pid));  // (one there: until it is looked for and not found)
        if (far && f.live) p.asks_soon(f.name);
        f.page = f.page || fs_kind(p.dir + "/" + f.name + ".html") == 1;
        if (fs_kind(p.dir + "/" + f.name + ".note") == 1 && fs_read(p.dir + "/" + f.name + ".note", &f.note) && !f.note.empty()) status_.notify(f.note, 1);
        p.figs.push_back(std::move(f));
    }
    p.at = p.figs.size() - 1;
    (void)dragging();
    show(true);
}

// The Plots tab showing the figure at `at` (made to the right of the split in front when there is none).
void PlotsFeature::show(bool make) {
    if (!plots_ || plots_->figs.empty()) return;
    Plots& p = *plots_;
    Doc* d = p.tab ? docs_.find_doc(p.tab) : nullptr;
    if (!d) {
        if (!make) return;
        d = layout_.new_doc_beside();
        d->read_only = true;
        p.tab = d->id;
    } else {
        layout_.tab_shown_there(p.tab);
    }
    const Plots::Fig& f = p.figs[p.at];
    if (!d->image || ImageTabs::path(*d->image) != f.path) d->image = panels_.picture_view(f.path);  // (the same figure: its view, zoom and all, kept)
    if (d->image) ImageTabs::name(*d->image, (f.title.empty() ? std::string("Figure") : f.title) + ((f.live || p.drag.on) && !p.where.empty() ? "  \xC2\xB7 " + p.where : std::string()) +
                                                (p.tip.empty() ? std::string() : "  \xC2\xB7 " + p.tip));
    if (d->image && (f.page || !f.note.empty())) ImageTabs::footer(*d->image, f.note.empty() ? "" : "no picture", {{"o", f.page ? "open live" : "why"}, {"[ ]", "step"}, {"x", "drop"}});
    d->title = "Plots " + std::to_string(p.at + 1) + "/" + std::to_string(p.figs.size()) + (f.title.empty() ? "" : ": " + f.title);
    status_.redraw();
}

void PlotsFeature::open_page(const std::string& path) {
    panels_.open_url(file_uri(path));
    status_.notify("The plot, live in the browser: " + path);
}

// The figure the Plots tab shows, live in the browser: its page (blit_web's,
// made as it was shown), from a file here, brought from the machine that
// made it if that is another.
void PlotsFeature::browse() {
    if (!plots_ || plots_->figs.empty()) return status_.notify("There are no plots yet");
    Plots& p = *plots_;
    const Plots::Fig& f = p.figs[p.at];
    const std::string page = p.dir + "/" + f.name + ".html";
    if (!f.page) return status_.notify(f.note.empty() ? "This figure has no live page: Plotly's, Bokeh's and Altair's do" : f.note, 1);
    if (fs_kind(page) == 1) return open_page(page);
    std::optional<Plots::There> there;
    {
        std::lock_guard lock(p.mu);
        if (const auto it = p.from.find(f.name + ".png"); it != p.from.end()) there = it->second;
    }
    if (!there) return status_.notify("The plot's page is gone: " + page, 1);
    status_.notify("Bringing the plot from " + there->host + "\xE2\x80\xA6");
    p.ask([&p, t = *there](std::stop_token) { p.fetch_page(t); });
}

// The Plots tab's keys: [ and ] the figure before and after, x the one shown
// dropped, y its file's path copied, o its live page in the browser; a live figure's: q lets it go (its
// script, waiting for it, ends), h goes back to its first limits.
bool PlotsFeature::key(const SDL_KeyboardEvent& k) {
    if (!plots_ || !docs_.front_doc() || !panels_.tab_in_front(plots_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    Plots& p = *plots_;
    if (p.figs.empty()) return false;
    switch (k.key) {
        case SDLK_LEFTBRACKET: p.at = p.at ? p.at - 1 : 0; break;
        case SDLK_RIGHTBRACKET: p.at = std::min(p.at + 1, p.figs.size() - 1); break;
        case SDLK_Q:
        case SDLK_H: {
            Plots::Fig& f = p.figs[p.at];
            if (!f.live) return false;
            ask_figure(p.at, k.key == SDLK_Q ? "close" : "home");
            if (k.key == SDLK_Q) {
                f.live = false;
                p.where.clear();
                status_.notify("The figure is let go");
            }
            break;
        }
        case SDLK_O:
            browse();
            panels_.key_taken();
            return true;
        case SDLK_X: {
            if (p.figs[p.at].live) ask_figure(p.at, "close");
            std::remove(p.figs[p.at].path.c_str());
            for (const char* end : {".html", ".note"}) std::remove((p.dir + "/" + p.figs[p.at].name + end).c_str());
            {  // (one fetched from another machine: its file there put aside, so that its process draws it no more)
                const std::string name = p.figs[p.at].path.substr(p.figs[p.at].path.rfind('/') + 1);
                std::lock_guard lock(p.mu);
                if (const auto it = p.from.find(name); it != p.from.end()) {
                    p.jobs.push_back([host = it->second.host, there = it->second.path](std::stop_token) {
                        const std::shared_ptr<Remote> r = Remote::get(host);
                        std::string err;
                        if (r && r->state() == Remote::kReady) r->rename(there, there.substr(0, there.size() - 4) + ".dropped", &err);
                    });
                    p.from.erase(it);
                    p.cv.notify_all();
                }
            }
            p.figs.erase(p.figs.begin() + static_cast<std::ptrdiff_t>(p.at));
            if (p.figs.empty()) {
                docs_.close_tab(p.tab);
                p.tab = 0;
                panels_.key_taken();
                status_.redraw();
                return true;
            }
            p.at = std::min(p.at, p.figs.size() - 1);
            break;
        }
        case SDLK_Y:
            input_.clip_put(p.figs[p.at].path);
            status_.notify("Copied " + p.figs[p.at].path);
            panels_.key_taken();
            return true;
        default: return false;
    }
    show(false);
    panels_.key_taken();
    return true;
}

// (Each frame) the size a figure is to be drawn at, said to blit_mpl: the
// Plots tab's, else half the split in front's.
void PlotsFeature::size() {
    if (!plots_) return;
    Plots& p = *plots_;
    // (The folder watched from the first frame on, not as blit starts: what
    // it hears wakes the main loop, which cannot be woken before the window
    // system is up, and a wake lost then would leave it deaf for good.)
    if (p.watch.root().empty()) {
        p.watch.watch(p.dir);
        post_wake(Wake::kPlots);  // (and what is there already taken)
    }
    int w = 0, h = 0;
    layout_.tab_room(p.tab, &w, &h);
    if (w < 64 || h < 64) return;
    char said[64];
    std::snprintf(said, sizeof said, "%d %d %g\n", w - 8, h - 8, std::max(1.0f, frame_.density()));
    for (auto& [host, f] : p.far)
        if (f.watch && f.size_said != said) {  // (there too: written by the thread, only the last of several)
            f.size_said = said;
            bool due;
            {
                std::lock_guard lock(p.mu);
                due = p.size_due.contains(host);
                p.size_due[host] = said;
            }
            if (!due) p.ask([&p, host, dir = f.dir](std::stop_token) { p.write_size(host, dir); });
        }
    if (p.size_said == said) return;
    p.size_said = said;
    {
        std::lock_guard lock(p.setup->mu);
        p.setup->size = said;
    }
    std::string err;
    (void)fs_write(p.dir + "/size", said, &err);  // (the figures' size, for the next ones: they are drawn either way)
}

bool PlotsFeature::dump(std::string* out) {
    if (!plots_) return *out = "no plots", false;
    *out = std::to_string(plots_->figs.size()) + " plots";
    for (size_t i = 0; i < plots_->figs.size(); ++i) {
        const Plots::Fig& f = plots_->figs[i];
        *out += std::string(i == plots_->at ? " >" : " ") + f.title + (f.version && !f.axes.empty() ? "@" + std::to_string(f.version) : std::string()) + (f.live ? "*" : "");
    }
    return true;
}

// The figure shown's axes, as the tests see them: each one's box in the
// window's points, and its limits; then what the mouse is over.
std::string PlotsFeature::axes_dump() {
    if (!plots_ || plots_->figs.empty()) return "no figure";
    Plots& p = *plots_;
    Doc* d = p.tab ? docs_.find_doc(p.tab) : nullptr;
    if (!d || !d->image) return "no tab";
    std::string out;
    for (const Plots::Axes& a : p.figs[p.at].axes) {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        ImageTabs::window_at(*d->image, a.box[0], a.box[1], &x0, &y0);
        ImageTabs::window_at(*d->image, a.box[2], a.box[3], &x1, &y1);
        char b[200];
        std::snprintf(b, sizeof b, "%saxes %d at %d,%d,%d,%d x %.4g..%.4g y %.4g..%.4g", out.empty() ? "" : " ; ", a.index, static_cast<int>(x0 / frame_.density()), static_cast<int>(y0 / frame_.density()),
                      static_cast<int>(x1 / frame_.density()), static_cast<int>(y1 / frame_.density()), a.lim[0], a.lim[1], a.lim[2], a.lim[3]);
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

namespace {

// A figure's series (NAME.data), read.
std::vector<PlotSeries> read_series(const std::string& file) {
    std::string text;
    return fs_read(file, &text, 256u << 20) ? plot_series_read(text) : std::vector<PlotSeries>{};
}

// A point of the data where it is drawn in the picture.
template <class Axes>
void picture_of(const Axes& a, double x, double y, double* ix, double* iy) {
    const double sx0 = scaled(a.lim[0], a.log_x), sx1 = scaled(a.lim[1], a.log_x), sy0 = scaled(a.lim[2], a.log_y), sy1 = scaled(a.lim[3], a.log_y);
    *ix = a.box[0] + (scaled(x, a.log_x) - sx0) / (sx1 - sx0 == 0 ? 1e-300 : sx1 - sx0) * (a.box[2] - a.box[0]);
    *iy = a.box[3] - (scaled(y, a.log_y) - sy0) / (sy1 - sy0 == 0 ? 1e-300 : sy1 - sy0) * (a.box[3] - a.box[1]);
}

std::string number(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}
std::string number_full(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.17g", v);
    return b;
}

}  // namespace

const std::vector<PlotSeries>& PlotsFeature::series(size_t fig) {
    Plots::Fig& f = plots_->figs[fig];
    if (f.series_of != f.version) {
        f.series = read_series(plots_->dir + "/" + f.name + ".data");
        f.series_of = f.version;
    }
    return f.series;
}

// Whether a drag is on, of the figure shown: one begun on a figure that is
// not shown any more (a new one came, or it was dropped) is over.
bool PlotsFeature::dragging() {
    Plots& p = *plots_;
    if (p.drag.on && (p.figs.empty() || p.figs[p.at].path != p.drag.fig)) p.drag.on = false, p.where.clear();
    return p.drag.on;
}

bool PlotsFeature::mouse_down(const Doc* doc, const SDL_MouseButtonEvent& b, float px, float py) {
    if (!plots_ || !doc || doc->id != plots_->tab || !doc->image || b.button != SDL_BUTTON_LEFT) return false;
    Plots& p = *plots_;
    if (p.figs.empty()) return false;
    Plots::Fig& f = p.figs[p.at];
    double ix = 0, iy = 0;
    if (f.axes.empty() || !ImageTabs::picture_at(*doc->image, px, py, &ix, &iy)) return false;
    const int i = axes_at(f.axes, ix, iy);
    if (i < 0) return false;
    if (f.live && f.there) p.asks_soon(f.name);  // (looked for there: take says if it has ended)
    if (f.live && f.pid && !alive(f.pid)) f.live = false;  // (its process has ended: a picture from now, its data still)
    if (b.clicks == 2 && f.live) {
        ask_figure(p.at, "home");
        p.drag.on = false;
        return true;
    }
    p.drag = {};
    p.drag.on = true;
    p.drag.fig = f.path;
    p.drag.axes = static_cast<size_t>(i);
    std::copy(std::begin(f.axes[static_cast<size_t>(i)].lim), std::end(f.axes[static_cast<size_t>(i)].lim), p.drag.lim);
    p.drag.ix = p.drag.at_x = ix, p.drag.iy = p.drag.at_y = iy;
    p.drag.brush = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
    if (double jx = 0, jy = 0; ImageTabs::picture_at(*doc->image, px + 10, py, &jx, &jy) && std::abs(jx - ix) > 1e-6) p.drag.scale = std::abs(jx - ix) / 10;
    p.drag.pans = f.live;
    return true;
}

bool PlotsFeature::mouse_motion(float px, float py, bool held) {
    if (!plots_ || plots_->figs.empty()) return false;
    Plots& p = *plots_;
    Doc* d = p.tab ? docs_.find_doc(p.tab) : nullptr;
    if (!d || !d->image) return false;
    Plots::Fig& f = p.figs[p.at];
    double ix = 0, iy = 0;
    if (f.axes.empty() || !ImageTabs::picture_at(*d->image, px, py, &ix, &iy)) return false;
    if (dragging() && held && p.drag.axes < f.axes.size()) {
        p.drag.at_x = ix, p.drag.at_y = iy;
        if (!p.drag.moved && std::hypot(ix - p.drag.ix, iy - p.drag.iy) < 3 * p.drag.scale) return true;  // (a click yet)
        p.drag.moved = true;
        Plots::Axes& a = f.axes[p.drag.axes];
        if (p.drag.brush) {  // (the points in the rectangle, counted as it is drawn out)
            const size_t n = brushed(nullptr, nullptr);
            const std::string where = "brushing " + std::to_string(n) + (n == 1 ? " point" : " points");
            if (where != p.where) p.where = where, show(false);
            return true;
        }
        if (!p.drag.pans) return true;
        const double* l = p.drag.lim;
        const double wx = scaled(l[1], a.log_x) - scaled(l[0], a.log_x), wy = scaled(l[3], a.log_y) - scaled(l[2], a.log_y);
        const double dx = (ix - p.drag.ix) / std::max(1e-9, a.box[2] - a.box[0]) * wx, dy = (iy - p.drag.iy) / std::max(1e-9, a.box[3] - a.box[1]) * wy;
        double lim[4] = {unscaled(scaled(l[0], a.log_x) - dx, a.log_x), unscaled(scaled(l[1], a.log_x) - dx, a.log_x), unscaled(scaled(l[2], a.log_y) + dy, a.log_y),
                         unscaled(scaled(l[3], a.log_y) + dy, a.log_y)};
        if (!plot_limits_drawn(a, lim)) return true;
        std::copy(std::begin(lim), std::end(lim), a.lim);
        ask_figure(p.at, lim_line(a.index, lim));
        return true;
    }
    if (!f.live) return false;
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
    show(false);
    return false;
}

// The points of the drag's axes in its rectangle: how many, and (where
// asked) their x and y.
size_t PlotsFeature::brushed(std::vector<double>* xs, std::vector<double>* ys) {
    Plots& p = *plots_;
    const Plots::Fig& f = p.figs[p.at];
    if (p.drag.axes >= f.axes.size()) return 0;
    const Plots::Axes& a = f.axes[p.drag.axes];
    const double x0 = std::min(p.drag.ix, p.drag.at_x), x1 = std::max(p.drag.ix, p.drag.at_x), y0 = std::min(p.drag.iy, p.drag.at_y), y1 = std::max(p.drag.iy, p.drag.at_y);
    size_t n = 0;
    for (const PlotSeries& s : series(p.at)) {
        if (s.axes != a.index) continue;
        for (size_t k = 0; k < s.x.size(); ++k) {
            double ix = 0, iy = 0;
            picture_of(a, s.x[k], s.y[k], &ix, &iy);
            if (!std::isfinite(ix) || !std::isfinite(iy)) continue;  // (a gap in the line)
            if (ix < x0 || ix > x1 || iy < y0 || iy > y1) continue;
            ++n;
            if (xs) xs->push_back(s.x[k]), ys->push_back(s.y[k]);
        }
    }
    return n;
}

bool PlotsFeature::mouse_up() {
    if (!plots_ || !dragging()) return false;
    Plots& p = *plots_;
    p.drag.on = false;
    if (p.figs.empty() || p.drag.axes >= p.figs[p.at].axes.size()) return true;
    const Plots::Fig& f = p.figs[p.at];
    const Plots::Axes& a = f.axes[p.drag.axes];
    if (!p.drag.moved) {  // a click: the nearest point drawn (within 12 pixels of the screen's), its data tip
        const PlotSeries* best = nullptr;
        size_t at = 0;
        double d2 = 12.0 * p.drag.scale * 12.0 * p.drag.scale;
        for (const PlotSeries& s : series(p.at)) {
            if (s.axes != a.index) continue;
            for (size_t k = 0; k < s.x.size(); ++k) {
                double ix = 0, iy = 0;
                picture_of(a, s.x[k], s.y[k], &ix, &iy);
                if (const double e = (ix - p.drag.ix) * (ix - p.drag.ix) + (iy - p.drag.iy) * (iy - p.drag.iy); e <= d2) d2 = e, best = &s, at = k;
            }
        }
        p.tip = best ? best->name + ": x=" + number(best->x[at]) + ", y=" + number(best->y[at]) + " (point " + std::to_string(at + 1) + ")" : std::string();
        if (best) status_.notify(p.tip);
        show(false);
        return true;
    }
    if (!p.drag.brush) return true;
    // Brushed: into the workspace of the MATLAB that drew it (the command
    // window's) as `brushed`, its rows the points, x then y; else copied, a
    // line each.
    std::vector<double> xs, ys;
    const size_t n = brushed(&xs, &ys);
    p.where.clear();
    show(false);
    if (!n) return status_.notify("No points in the rectangle"), true;
    const std::string said = std::to_string(n) + (n == 1 ? " point" : " points") + " brushed";
    if (f.pid > 0 && matlab_.matlab_pid_here() == f.pid) {
        std::string m = "brushed = [";
        for (size_t k = 0; k < n; ++k) m += (k ? "; " : "") + number_full(xs[k]) + " " + number_full(ys[k]);
        matlab_.matlab_command(m + "];", false, {});
        status_.notify(said + ": in MATLAB's workspace as brushed (x and y a row each)");
    } else {
        std::string text;
        for (size_t k = 0; k < n; ++k) text += number_full(xs[k]) + "\t" + number_full(ys[k]) + "\n";
        input_.clip_put(text);
        panels_.key_taken();
        status_.notify(said + ": copied, x and y a line each");
    }
    return true;
}

// The wheel over a live figure's axes zooms it about the mouse.
bool PlotsFeature::wheel(const Doc* doc, float y, float mx, float my) {
    if (!plots_ || !doc || doc->id != plots_->tab || !doc->image || y == 0) return false;
    Plots& p = *plots_;
    if (p.figs.empty()) return false;
    Plots::Fig& f = p.figs[p.at];
    double ix = 0, iy = 0;
    if (!f.live || !ImageTabs::picture_at(*doc->image, mx, my, &ix, &iy)) return false;
    const int i = axes_at(f.axes, ix, iy);
    if (i < 0) return false;
    Plots::Axes& a = f.axes[static_cast<size_t>(i)];
    double cx = 0, cy = 0;
    data_at(a, ix, iy, &cx, &cy);
    const double by = std::pow(1.1, -static_cast<double>(y));  // (up: closer)
    const double sx = scaled(cx, a.log_x), sy = scaled(cy, a.log_y);
    double lim[4] = {unscaled(sx - (sx - scaled(a.lim[0], a.log_x)) * by, a.log_x), unscaled(sx + (scaled(a.lim[1], a.log_x) - sx) * by, a.log_x),
                     unscaled(sy - (sy - scaled(a.lim[2], a.log_y)) * by, a.log_y), unscaled(sy + (scaled(a.lim[3], a.log_y) - sy) * by, a.log_y)};
    if (!plot_limits_drawn(a, lim)) return true;  // (as far as it goes)
    std::copy(std::begin(lim), std::end(lim), a.lim);  // (the next turn of the wheel from here, before the drawing comes)
    ask_figure(p.at, lim_line(a.index, lim));
    return true;
}

// The figure the Plots tab shows: its picture's name and path, the process
// that drew it, its title. False: none.
bool PlotsFeature::current(std::string* name, long* pid, std::string* path, std::string* title) {
    if (!plots_ || plots_->figs.empty()) return false;
    const Plots::Fig& f = plots_->figs[std::min(plots_->at, plots_->figs.size() - 1)];
    *name = f.name, *pid = f.pid, *path = f.path, *title = f.title;
    return true;
}

}  // namespace blit
