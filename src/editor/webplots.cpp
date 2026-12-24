#include "webplots.hpp"

#include <unistd.h>

#include <algorithm>

namespace blit {

namespace {

// clang-format off
constexpr std::string_view kModule = R"PY(# blit_web: Plotly's, Bokeh's and Altair's plots in blit. Each is shown as a
# still picture (in the Plots tab for a script, in the cell's output for a
# notebook) and kept live as a page the browser opens from this machine.
# Nothing is fetched from the network for either. (Written by blit.)
#
# Altair's pictures are drawn by vl-convert. Plotly's and Bokeh's are drawn
# by the plot's own JavaScript in a browser of Chrome's family with no
# window and no network, asked over a pipe (the Chrome DevTools Protocol);
# Plotly's by kaleido 0.x, which brings its own, where there is no such
# browser. BLIT_PLOT_BROWSER names the browser's program, if it is not
# found by itself.
import atexit
import base64
import hashlib
import html
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import zlib

BROWSERS = "Chrome, Chromium, Edge or Brave"
publish = None  # (a notebook's kernel: what takes an output's data and metadata)
_browser_dirs = set()


class NoPicture(Exception):
    """Why there is no still picture of a plot, in words for who made it."""


# ------------------------------------------------------------ the browser

def _browser():
    """The program of a browser of Chrome's family here, or None."""
    named = os.environ.get("BLIT_PLOT_BROWSER")
    if named:
        return shutil.which(named)
    for name in ("google-chrome", "google-chrome-stable", "chromium", "chromium-browser", "microsoft-edge", "microsoft-edge-stable",
                 "brave-browser", "chrome"):
        found = shutil.which(name)
        if found:
            return found
    if sys.platform == "darwin":
        for folder in ("/Applications", os.path.expanduser("~/Applications")):
            for app in ("Google Chrome", "Chromium", "Microsoft Edge", "Brave Browser"):
                path = "%s/%s.app/Contents/MacOS/%s" % (folder, app, app)
                if os.access(path, os.X_OK):
                    return path
    try:  # (the one plotly_get_chrome fetched when asked to)
        from choreographer.browsers.chromium import Chromium
        path = Chromium.find_browser(skip_local=False)
        return str(path) if path and os.access(str(path), os.X_OK) else None
    except Exception:
        return None


@atexit.register
def _forget_browsers():
    for d in list(_browser_dirs):
        shutil.rmtree(d, ignore_errors=True)


class _Chrome:
    """A browser with no window and no network, asked over a pipe; ended with `with`."""

    def __init__(self, program, sandbox=True):
        self.dir = tempfile.mkdtemp(prefix="blit-plot-")
        _browser_dirs.add(self.dir)
        self.errors = tempfile.TemporaryFile()
        self.count, self.buf, self.late = 0, bytearray(), False
        args = [program, "--headless=new", "--remote-debugging-pipe", "--user-data-dir=" + self.dir, "--no-first-run", "--no-default-browser-check",
                "--disable-extensions", "--disable-background-networking", "--disable-component-update", "--disable-sync", "--hide-scrollbars",
                "--mute-audio", "--enable-unsafe-swiftshader", "--no-proxy-server", "--host-resolver-rules=MAP * ~NOTFOUND"]
        if not sandbox:
            args.append("--no-sandbox")
        # (it reads what it is asked from descriptor 3 and answers on 4)
        self.p = subprocess.Popen(["/bin/sh", "-c", 'exec "$@" 3<&0 4>&1 </dev/null >/dev/null', "sh"] + args + ["about:blank"],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.errors, start_new_session=True)
        self.timer = threading.Timer(60, self._too_long)
        self.timer.daemon = True
        self.timer.start()

    def _too_long(self):
        self.late = True
        self._kill()

    def _kill(self):
        try:
            os.killpg(self.p.pid, signal.SIGKILL)
        except OSError:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *why):
        self.timer.cancel()
        self._kill()
        for f in (self.p.stdin, self.p.stdout, self.errors):
            try:
                f.close()
            except OSError:
                pass
        self.p.wait()
        shutil.rmtree(self.dir, ignore_errors=True)
        _browser_dirs.discard(self.dir)

    def _gone(self):
        if self.late:
            return RuntimeError("the browser took longer than a minute")
        self.errors.seek(0)
        said = [l for l in self.errors.read().decode("utf-8", "replace").splitlines() if l.strip()]
        return EOFError("the browser ended" + (": " + said[0].strip() if said else ""))

    def call(self, method, session=None, **params):
        self.count += 1
        ask = {"id": self.count, "method": method, "params": params}
        if session:
            ask["sessionId"] = session
        try:
            self.p.stdin.write(json.dumps(ask).encode() + b"\0")
            self.p.stdin.flush()
        except OSError:
            raise self._gone()
        while True:
            end = self.buf.find(b"\0")
            if end < 0:
                got = os.read(self.p.stdout.fileno(), 1 << 20)
                if not got:
                    raise self._gone()
                self.buf += got
                continue
            answer = json.loads(bytes(self.buf[:end]).decode())
            del self.buf[:end + 1]
            if answer.get("id") == self.count:
                if "error" in answer:
                    raise RuntimeError(answer["error"].get("message", "the browser would not"))
                return answer["result"]


def _shoot(chrome, page, ready, w, h, scale):
    tab = chrome.call("Target.createTarget", url="about:blank")["targetId"]
    s = chrome.call("Target.attachToTarget", targetId=tab, flatten=True)["sessionId"]
    chrome.call("Emulation.setDeviceMetricsOverride", s, width=int(w), height=int(h), deviceScaleFactor=scale, mobile=False)
    chrome.call("Runtime.evaluate", s, expression="document.open();document.write(%s);document.close()" % json.dumps(page))
    got = chrome.call("Runtime.evaluate", s, expression=ready, awaitPromise=True, returnByValue=True)
    if "exceptionDetails" in got:
        e = got["exceptionDetails"]
        said = (e.get("exception") or {}).get("description") or e.get("text") or "an error in the page"
        raise RuntimeError(said.splitlines()[0])
    value = got["result"].get("value")
    if isinstance(value, str):  # (a data: URL the plot's own JavaScript made)
        return base64.b64decode(value.split(",", 1)[1])
    box = {"x": value[0], "y": value[1], "width": value[2], "height": value[3], "scale": 1}
    shot = chrome.call("Page.captureScreenshot", s, format="png", captureBeyondViewport=True, clip=box)
    return base64.b64decode(shot["data"])


def _photograph(program, page, ready, w, h, scale):
    """The page's plot as a PNG: `ready` is JavaScript that waits for it to
    be drawn, then gives its picture (a data: URL) or its box."""
    sandbox = not (hasattr(os, "geteuid") and os.geteuid() == 0)
    try:
        with _Chrome(program, sandbox) as c:
            return _shoot(c, page, ready, w, h, scale)
    except EOFError:
        if not sandbox:
            raise
        # (a system that lets no program make a sandbox of its own: the
        # page is the user's own plot, and reaches no network)
        with _Chrome(program, False) as c:
            return _shoot(c, page, ready, w, h, scale)


# ------------------------------------------------------------ the libraries

class Plotly:
    """A Plotly figure, as its dict."""
    name = "Plotly"
    mime = "application/vnd.plotly.v1+json"
    READY = """(async () => {
  for (;;) {
    const g = document.querySelector('.js-plotly-plot');
    if (window.Plotly && g && g._fullLayout) {
      await Promise.all(g._promises || []);
      return Plotly.toImage(g, {format: 'png', width: %d, height: %d, scale: %g});
    }
    await new Promise(r => setTimeout(r, 10));
  }
})()"""

    def __init__(self, fig, config=None):
        self.fig, self.config = fig, config
        layout = fig.get("layout") or {}
        self.own = (layout.get("width"), layout.get("height"))
        title = layout.get("title") or ""
        self.title = re.sub(r"<[^>]*>", "", str((title.get("text") if isinstance(title, dict) else title) or ""))
        self.kept = None

    def page(self):
        if self.kept is None:
            import plotly.io
            # (validate=False: it was, as it was made; one a notebook kept may be of another version)
            self.kept = plotly.io.to_html({k: v for k, v in self.fig.items() if k in ("data", "layout", "frames")}, config=self.config,
                                          include_plotlyjs=True, full_html=True, validate=False)
        return self.kept

    def picture(self, w, h, scale):
        w, h = int(self.own[0] or w), int(self.own[1] or h)
        program = _browser()
        if program:
            return _photograph(program, self.page(), self.READY % (w, h, scale), w, h, scale), w, h
        try:
            from kaleido.scopes.plotly import PlotlyScope  # (kaleido 0.x; 1.x draws with the same browsers)
        except ImportError:
            raise NoPicture("Plotly's pictures need %s, and none is installed (pip install kaleido, then plotly_get_chrome, fetches one)" % BROWSERS)
        import plotly
        scope = PlotlyScope(plotlyjs=os.path.join(os.path.dirname(plotly.__file__), "package_data", "plotly.min.js"))
        fig = json.loads(json.dumps(self.data()[self.mime]))
        return scope.transform({k: fig[k] for k in ("data", "layout") if k in fig}, format="png", width=w, height=h, scale=scale), w, h

    def data(self):
        import plotly.io
        fig = json.loads(plotly.io.to_json(self.fig, validate=False))
        if self.config:
            fig["config"] = self.config
        return {self.mime: fig}

    @property
    def fixed(self):  # (its picture is the same whatever room there is)
        return bool(self.own[0] and self.own[1])


class Bokeh:
    """A Bokeh plot, widget or layout (or a list of them)."""
    name = "Bokeh"
    mime = "application/vnd.bokehjs_exec.v0+json"
    READY = """(async () => {
  for (;;) {
    const d = document.readyState === 'complete' && window.Bokeh && Bokeh.documents && Bokeh.documents[0];
    if (d && d.is_idle && d.roots().length) {
      await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
      let b = null;
      for (const e of document.querySelectorAll('[data-root-id], [data-root-id] > *')) {
        const r = e.getBoundingClientRect();
        if (!r.width || !r.height) continue;
        b = b ? [Math.min(b[0], r.left), Math.min(b[1], r.top), Math.max(b[2], r.right), Math.max(b[3], r.bottom)] : [r.left, r.top, r.right, r.bottom];
      }
      if (b) return [b[0], b[1], b[2] - b[0], b[3] - b[1]];
    }
    await new Promise(r => setTimeout(r, 10));
  }
})()"""

    def __init__(self, obj):
        self.obj = obj
        several = obj if isinstance(obj, (list, tuple)) else [obj]
        title = getattr(several[0], "title", None) if several else None
        self.title = str(getattr(title, "text", title) or "")
        self.fixed = all(getattr(o, "sizing_mode", None) in (None, "fixed") for o in several)
        self.kept = None

    def page(self):
        if self.kept is None:
            from bokeh.embed import file_html
            from bokeh.resources import INLINE
            self.kept = file_html(self.obj, INLINE, self.title or "Bokeh plot")
        return self.kept

    def picture(self, w, h, scale):
        program = _browser()
        if not program:
            raise NoPicture("Bokeh's pictures need %s, and none is installed" % BROWSERS)
        scale = max(scale, 2) if self.fixed else scale  # (one of a size of its own is scaled to the room it is shown in)
        png = _photograph(program, self.page(), self.READY, w, h, scale)
        pw, ph = struct.unpack(">II", png[16:24])
        return png, round(pw / scale), round(ph / scale)

    def data(self):
        from bokeh.embed.notebook import notebook_content
        obj = self.obj
        if isinstance(obj, (list, tuple)):
            from bokeh.layouts import column
            obj = column(*obj)
        script, div = notebook_content(obj)[:2]
        return {"text/html": div, "application/javascript": script, self.mime: ""}


class Altair:
    """An Altair chart, as its Vega-Lite specification (a dict)."""
    name = "Altair"
    fixed = True

    def __init__(self, spec):
        self.spec = spec
        found = re.search(r"/vega-lite/v(\d+)(\.\d+)?", str(spec.get("$schema", "")))
        self.version = found.group(1) if found else "5"
        self.minor = found.group(2) or "" if found else ""
        self.mime = "application/vnd.vegalite.v%s+json" % self.version
        title = spec.get("title") or ""
        title = title.get("text") if isinstance(title, dict) else title
        self.title = " ".join(title) if isinstance(title, list) else str(title or "")

    def _convert(self, what, **options):
        try:
            import vl_convert
        except ImportError:
            raise NoPicture("Altair's plots need vl-convert, which is not installed (pip install vl-convert-python)")
        # (the version of Vega-Lite it was made for, else the newest there is)
        try:
            return getattr(vl_convert, what)(self.spec, vl_version="v" + self.version + self.minor, **options)
        except ValueError as e:
            if "ersion" not in str(e):
                raise
        return getattr(vl_convert, what)(self.spec, **options)

    def page(self):
        return self._convert("vegalite_to_html", bundle=True)

    def picture(self, w, h, scale):
        away = _data_away(self.spec)
        if away:
            raise NoPicture("Its data is on the network (%s), which is not fetched for a picture" % away)
        scale = max(scale, 2)
        png = self._convert("vegalite_to_png", scale=scale)
        pw, ph = struct.unpack(">II", png[16:24])
        return png, round(pw / scale), round(ph / scale)

    def data(self):
        return {self.mime: self.spec}


def _data_away(spec):
    """The first address on the network a specification reads (its data's), or None."""
    if isinstance(spec, dict):
        url = spec.get("url")
        if isinstance(url, str) and re.match(r"(?i)([a-z][a-z0-9+.-]*:)?//", url) and not url.lower().startswith("file:"):
            return url
        spec = list(spec.values())
    if isinstance(spec, list):
        for v in spec:
            found = _data_away(v)
            if found:
                return found
    return None


# ------------------------------------------------------------ shown

def _blank():
    """A PNG of two bare axes: what stands for a plot there is no picture of."""
    def part(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    w, h, left, top, right, bottom = 560, 380, 60, 40, 520, 330
    clear = b"\xff" * w
    beside = b"\xff" * left + b"\xb0\xb0" + b"\xff" * (w - left - 2)
    under = b"\xff" * left + b"\xb0" * (right - left) + b"\xff" * (w - right)
    rows = b"".join(b"\0" + (under if bottom - 2 <= y < bottom else beside if top <= y < bottom else clear) for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows)) +
            part(b"IEND", b""))


def _why(e, what="No picture could be drawn of it"):
    if isinstance(e, NoPicture):
        return str(e)
    said = str(e).strip().splitlines()
    return what + ": " + (said[0] if said else type(e).__name__)


def _apart(page):
    """The page with its large scripts (its library's) in files of their own,
    ../lib/HASH.js from it; and those files, by that name."""
    files = {}

    def out(m):
        kind = m.group(1).strip()
        if len(m.group(2)) < 100000 or kind not in ("", 'type="text/javascript"'):
            return m.group(0)
        data = m.group(2).encode("utf-8")
        name = "lib/" + hashlib.sha256(data).hexdigest()[:24] + ".js"
        files[name] = data
        return '<script charset="utf-8" src="../%s"></script>' % name
    return re.sub(r"<script([^>]*)>(.*?)</script>", out, page, flags=re.S), files


def in_notebook():
    if publish:
        return True
    ip = sys.modules.get("IPython")
    shell = ip.get_ipython() if ip is not None and hasattr(ip, "get_ipython") else None
    return shell is not None and type(shell).__module__.startswith("ipykernel.")


def _output(plot):
    """A plot as a notebook keeps it: its data as Jupyter has it (live where
    Jupyter draws it), and its still picture."""
    data, meta = plot.data(), {}
    words = "%s plot%s" % (plot.name, ": " + plot.title if plot.title else "")
    try:
        png, w, h = plot.picture(700, 450, 2)
        data["image/png"] = base64.b64encode(png).decode("ascii")
        meta["image/png"] = {"width": w, "height": h}
    except Exception as e:
        words += "\n" + _why(e)
    data["text/plain"] = words
    return data, meta


def show(plot):
    """A plot shown: in the cell's output, or the Plots tab. False: there is
    neither here (the library is to show it as it does)."""
    if in_notebook():
        data, meta = _output(plot)
        if publish:
            publish(data, meta)
        else:
            from IPython.display import display
            display(data, metadata=meta, raw=True)
        return True
    import blit_mpl
    folder = os.environ.get("BLIT_PLOTS", "")
    there = bool(folder) and os.path.isdir(folder)
    if not there and not sys.stdout.isatty():
        return False
    beside = {}
    if there:
        try:
            page, scripts = _apart(plot.page())
            os.makedirs(os.path.join(os.path.dirname(folder), "lib"), exist_ok=True)
            for name, data in scripts.items():
                if not os.path.exists(os.path.join(os.path.dirname(folder), name)):
                    blit_mpl._write(os.path.dirname(folder), name, data)
            beside[".html"] = page.encode("utf-8")
        except Exception as e:
            beside[".note"] = _why(e, "It cannot be opened live").encode("utf-8")
    drawn = []

    def draw(w, h, scale):
        if drawn and (plot.fixed or draw.note):
            return drawn[0]
        try:
            if w and h:  # (never smaller than a plot can be read at, as blit_mpl's)
                grow = max(1.0, 560.0 * scale / w, 380.0 * scale / h)
                png = plot.picture(w * grow / scale, h * grow / scale, scale)[0]
            else:
                png = plot.picture(700, 450, 2)[0]
        except Exception as e:
            if drawn:
                raise  # (the picture there is stays)
            draw.note = True
            beside.setdefault(".note", _why(e).encode("utf-8"))
            sys.stderr.write("blit: %s\n" % beside[".note"].decode("utf-8"))
            png = _blank()
        drawn[:] = [png]
        return png

    draw.note = False
    draw.beside = beside
    blit_mpl.send_drawn(plot.title or plot.name + " plot", draw)
    return True


# ------------------------------------------------------------ hooked as each is imported

def _hook_plotly(module):  # (plotly.io._renderers)
    from plotly.io._base_renderers import ExternalRenderer

    class BlitRenderer(ExternalRenderer):
        def render(self, fig_dict):
            if not show(Plotly(fig_dict)):
                module.renderers["browser"].render(fig_dict)

    module.renderers["blit"] = BlitRenderer()
    if not os.environ.get("PLOTLY_RENDERER"):
        module.renderers.default = "blit"


def _hook_bokeh(module):  # (bokeh.io.showing)
    import functools
    first = module.show

    @functools.wraps(first)
    def blit_show(obj, browser=None, new="tab", notebook_handle=False, *args, **kwargs):
        from bokeh.model import Model
        plain = isinstance(obj, Model) or (isinstance(obj, (list, tuple)) and obj and all(isinstance(o, Model) for o in obj))
        if not plain or browser or notebook_handle:  # (an application, or asked for elsewhere)
            return first(obj, browser, new, notebook_handle, *args, **kwargs)
        if not show(Bokeh(obj)):
            return first(obj, browser, new, notebook_handle, *args, **kwargs)
        if module.curstate().file and not in_notebook():  # (output_file: the file asked for is written all the same)
            module.save(obj, state=module.curstate())
        return None

    module.show = blit_show


def _hook_altair(module):  # (altair)
    def render(spec, **options):
        plot = Altair(spec)
        if in_notebook():
            return _output(plot)
        show(plot)
        return {"text/plain": ""}

    module.renderers.register("blit", render)
    module.renderers.enable("blit")
    mixin = next(c for c in module.Chart.__mro__ if "show" in vars(c))
    first = mixin.show

    def blit_show(self, *args, **kwargs):
        if module.renderers.active == "blit" and show(Altair(self.to_dict(context={"pre_transform": False}))):
            return None
        return first(self, *args, **kwargs)

    mixin.show = blit_show


HOOKS = {"plotly.io._renderers": _hook_plotly, "bokeh.io.showing": _hook_bokeh, "altair": _hook_altair}


# ------------------------------------------------------------ a notebook's outputs, live

def _frame(page, height=None):
    """A page inside another, as tall as it says, else as what is in it."""
    grow = "" if height else (" onload=\"const f=this,d=f.contentDocument;"
                              "new ResizeObserver(()=>{f.style.height=(d.body.scrollHeight+20)+'px'}).observe(d.body)\"")
    return '<iframe style="width:100%%;height:%dpx;border:0;background:#fff"%s srcdoc="%s"></iframe>' % (height or 400, grow, html.escape(page, quote=True))


def live_outputs(outputs):
    """A cell's outputs with each plot in them as HTML that is live on its
    own; and why, for each that could not be."""
    done, notes, bokeh = [], [], False
    for o in outputs:
        data = o.get("data") if isinstance(o, dict) else None
        if not isinstance(data, dict):
            done.append(o)
            continue
        try:
            plotly = data.get(Plotly.mime)
            vega = next((data[k] for k in data if re.match(r"application/vnd\.vegalite\.v\d.*json$", k)), None)
            live = None
            if isinstance(plotly, dict):
                tall = (plotly.get("layout") or {}).get("height")
                live = _frame(Plotly(plotly, plotly.get("config")).page(), int(tall) + 20 if tall else 520)
            elif isinstance(vega, dict):
                live = _frame(Altair(vega).page())
            elif Bokeh.mime in data and not bokeh:  # (its outputs draw themselves once its library is on the page)
                from bokeh.resources import INLINE
                done.append({"output_type": "display_data", "metadata": {}, "data": {"text/html": INLINE.render()}})
                bokeh = True
            if live:
                o = dict(o, data={"text/html": live})
        except ImportError as e:
            notes.append("%s is not installed in the project's Python" % (e.name or e))
        except Exception as e:
            notes.append(_why(e, "It cannot be opened live"))
        done.append(o)
    return {"outputs": done, "notes": notes}


if __name__ == "__main__":  # (blit_web.py FILE: a cell's outputs, live)
    with open(sys.argv[1], encoding="utf-8") as f:
        given = json.load(f)
    os.remove(sys.argv[1])
    got = json.dumps(live_outputs(given))
    sys.stdout.write("\x1eblit_web " + got)
)PY";
// clang-format on

}  // namespace

std::string_view web_plots_module() { return kModule; }

std::vector<std::string> web_page_scripts(std::string_view page) {
    static constexpr std::string_view kSrc = "<script charset=\"utf-8\" src=\"../lib/";
    std::vector<std::string> out;
    for (size_t at = 0; (at = page.find(kSrc, at)) != std::string_view::npos;) {
        at += kSrc.size();
        const size_t end = page.find('"', at);
        if (end == std::string_view::npos) break;
        const std::string_view name = page.substr(at, end - at);
        // (as blit_web names them, and nothing else: a page fetched from another machine names files here)
        const bool plain = name.size() > 3 && name.ends_with(".js") && std::ranges::all_of(name.substr(0, name.size() - 3), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
        if (std::string file = "lib/" + std::string(name); plain && std::ranges::find(out, file) == out.end()) out.push_back(std::move(file));
        at = end;
    }
    return out;
}

bool web_plots_in(std::string_view outputs) {
    return std::ranges::any_of(std::initializer_list<std::string_view>{"\"application/vnd.plotly.v", "\"application/vnd.vegalite.v", "\"application/vnd.bokehjs_exec.v"},
                               [&](std::string_view kind) { return outputs.find(kind) != std::string_view::npos; });
}

}  // namespace blit
