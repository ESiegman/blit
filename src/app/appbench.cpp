// Benchmarks and screenshots that run inside the real app, on the real GPU
// path. Each scenario prints one JSON object on stdout.
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <semaphore>
#include <shared_mutex>
#include <thread>
#include <vector>

#include <unistd.h>

#include <SDL3/SDL.h>

#include "app.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif
#include "overrides.hpp"
#include "appspec.hpp"
#include "appvim.hpp"
#include "appruns.hpp"
#include "appsnippet.hpp"
#include "appterm.hpp"
#include "appbookmarks.hpp"
#include "appdebug.hpp"
#include "appstudio.hpp"
#include "appplugins.hpp"
#include "applsp.hpp"
#include "appconfigsync.hpp"
#include "appdesktop.hpp"
#include "appleader.hpp"
#include "appdiagramview.hpp"
#include "appimage.hpp"
#include "appmarkdown.hpp"
#include "appemb.hpp"
#include "apppio.hpp"
#include "appbram.hpp"
#include "appartifacts.hpp"
#include "appflashlayout.hpp"
#include "appchip.hpp"
#include "appdebugdata.hpp"
#include "appheapmap.hpp"
#include "appbundle.hpp"
#include "appfarm.hpp"
#include "appmatlabjobs.hpp"
#include "appprecision.hpp"
#include "apprecovery.hpp"
#include "appstepcheck.hpp"
#include "appregs.hpp"
#include "apprtt.hpp"
#include "apprails.hpp"
#include "appscpi.hpp"
#include "appflash.hpp"
#include "appfirmware.hpp"
#include "appserial.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appshare.hpp"
#include "appsoak.hpp"
#include "appinstance.hpp"
#include "appdiag.hpp"
#include "appcolour.hpp"
#include "appscratchpad.hpp"
#include "appexits.hpp"
#include "appscriptdocs.hpp"
#include "appscriptmarks.hpp"
#include "appir.hpp"
#include "appirgraph.hpp"
#include "apppasses.hpp"
#include "appconcept.hpp"
#include "appsigsync.hpp"
#include "appspeed.hpp"
#include "appnetpad.hpp"
#include "appsql.hpp"
#include "apphistory.hpp"
#include "appprofile.hpp"
#include "appqueues.hpp"
#include "appgpu.hpp"
#include "appasm.hpp"
#include "ir.hpp"
#include "apptable.hpp"
#include "apppcap.hpp"
#include "apphighlight.hpp"
#include "apppdf.hpp"
#include "appcxxlayout.hpp"
#include "appcxxtools.hpp"
#include "appcpp.hpp"
#include "appslowbuild.hpp"
#include "apptest.hpp"
#include "apptestgolden.hpp"
#include "appclang.hpp"
#include "appcmake.hpp"
#include "appbazel.hpp"
#include "bazel.hpp"
#include "appprojbox.hpp"
#include "appspell.hpp"
#include "appmachine.hpp"
#include "appdiskuse.hpp"
#include "appinstall.hpp"
#include "appworkset.hpp"
#include "apppr.hpp"
#include "appmpi.hpp"
#include "appmpimap.hpp"
#include "appmpivalues.hpp"
#include "appnotebook.hpp"
#include "appmatlab.hpp"
#include "appmatlabcode.hpp"
#include "appplots.hpp"
#include "apppytools.hpp"
#include "apppython.hpp"
#include "apphdl.hpp"
#include "appsv.hpp"
#include "apptcl.hpp"
#include "apppins.hpp"
#include "applibrary.hpp"
#include "appcite.hpp"
#include "appexport.hpp"
#include "appnotenotebook.hpp"
#include "appnotehealth.hpp"
#include "appnotelinks.hpp"
#include "appnotelive.hpp"
#include "appnoteprops.hpp"
#include "appnotequeries.hpp"
#include "appcellpins.hpp"
#include "appcellinput.hpp"
#include "appcellslider.hpp"
#include "appnoterun.hpp"
#include "apprunbook.hpp"
#include "appnoteresults.hpp"
#include "appnoteshere.hpp"
#include "appnotemove.hpp"
#include "appnoteplan.hpp"
#include "appnotetable.hpp"
#include "apppicturelink.hpp"
#include "appmessages.hpp"
#include "appnotecards.hpp"
#include "appnotes.hpp"
#include "appreqtrace.hpp"
#include "apphexdiff.hpp"
#include "appforward.hpp"
#include "appkept.hpp"
#include "appkeptkernels.hpp"
#include "appflashdump.hpp"
#include "appflashwear.hpp"
#include "appasicflow.hpp"
#include "appfloorplan.hpp"
#include "appkicadprobe.hpp"
#include "appdevicetree.hpp"
#include "apphostlogic.hpp"
#include "appsimcompare.hpp"
#include "appnetlist.hpp"
#include "appfpgaresults.hpp"
#include "appfpgause.hpp"
#include "appioc.hpp"
#include "appitrace.hpp"
#include "appcontainers.hpp"
#include "appthrowaway.hpp"
#include "appslurm.hpp"
#include "appslx.hpp"
#include "appgitlab.hpp"
#include "appjson.hpp"
#include "appbusregs.hpp"
#include "apphandoff.hpp"
#include "apphls.hpp"
#include "apptrig.hpp"
#include "appcustominsn.hpp"
#include "appdesigngraph.hpp"
#include "appcheckpoint.hpp"
#include "appcosim.hpp"
#include "appscriptdebug.hpp"
#include "appsimdebug.hpp"
#include "appila.hpp"
#include "appcompare.hpp"
#include "appactions.hpp"
#include "appsim.hpp"
#include "appdocsearch.hpp"
#include "appdocsets.hpp"
#include "applog.hpp"
#include "appprobe.hpp"
#include "apparchive.hpp"
#include "apppacks.hpp"
#include "apppipeline.hpp"
#include "appcapture.hpp"
#include "appcodenotes.hpp"
#include "appvalidusage.hpp"
#include "appaudio.hpp"
#include "appshader.hpp"
#include "appgraphics.hpp"
#include "appkanban.hpp"
#include "appbinary.hpp"
#include "appeditorconfig.hpp"
#include "appcrash.hpp"
#include "apprtos.hpp"
#include "appstreamhealth.hpp"
#include "appgitabsorb.hpp"
#include "apprangediff.hpp"
#include "appkconfig.hpp"
#include "appliterate.hpp"
#include "appstack.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "git.hpp"
#include "lsp.hpp"
#include "render.hpp"
#include "scripthooks.hpp"
#include "crash.hpp"
#include "imagetabs.hpp"
#include "inspect.hpp"
#include "projenv.hpp"
#include "missing.hpp"
#include "spell.hpp"
#include "termtabs.hpp"
#include "texdata.hpp"
#include "engine.hpp"
#include "forward.hpp"
#include "share.hpp"
#include "fsio.hpp"
#include "process.hpp"
#include "notify.hpp"
#include "profile.hpp"
#include "profread.hpp"
#include "remote.hpp"
#include "crashscan.hpp"
#include "linktab.hpp"
#include "serialtab.hpp"
#include "threadstart.hpp"
#include "tree.hpp"
#include "remotewatch.hpp"
#include "watch.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif
#include "vim.hpp"
#include "wake.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {
u64 bench_loan = 0;  // (serialrelease's, until serialreclaim)
float script_mouse_x = 0, script_mouse_y = 0;  // (where the scripted mouse last was)

// How many times longer the scripts' timed checks (within:, nbspent:) may
// take: 1, but 10 in a build that checks itself as it runs (a sanitizer's,
// unoptimized and 5 to 10 times slower: BLIT_SANITIZE, BLIT_TSAN) or when BLIT_SANITIZED
// says it is one (the nightly's), so that a check of speed there checks
// that it ends, not how fast. What is printed is the same either way.
u64 drive_slowdown() {
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    return 10;
#else
    static const u64 k = [] {
        const char* v = std::getenv("BLIT_SANITIZED");
        return v && *v ? 10 : 1;
    }();
    return k;
#endif
}
}  // namespace

namespace {

struct Series {
    std::vector<double> v;
    void add(double x) { v.push_back(x); }
    double pct(double p) {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        return v[std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size())))];
    }
    double mean() const {
        double s = 0;
        for (double x : v) s += x;
        return v.empty() ? 0 : s / static_cast<double>(v.size());
    }
    void print(const char* name) {
        std::printf(",\"%s\":{\"mean\":%.2f,\"p50\":%.2f,\"p99\":%.2f,\"max\":%.2f}", name, mean(), pct(0.5),
                    pct(0.99), pct(1.0));
    }
};

double wall_seconds() {
    timespec ts;
    std::timespec_get(&ts, TIME_UTC);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

}  // namespace

struct Bench {
    App& a;

    void header(const char* name) {
        const char* file = a.opt_.file ? a.opt_.file : "";
        if (const char* slash = std::strrchr(file, '/')) file = slash + 1;
        std::printf("{\"file\":\"%s\",\"bench\":\"%s\",\"driver\":\"%s\",\"target\":\"%s %dx%d\",\"bytes\":%llu,\"lines\":%llu",
                    file, name, a.gpu_->driver(), a.win_ ? "window" : "offscreen", a.px_w_, a.px_h_,
                    static_cast<unsigned long long>(a.pane_->doc->ed.buf.size()),
                    static_cast<unsigned long long>(a.pane_->doc->ed.buf.line_count()));
    }

    // Draws `n` frames; `step(i)` moves the view or edits before each one.
    template <class Step>
    void frames(const char* name, int n, Step&& step) {
        Series fill, lay, cpu, edit, begin, upload, pass, submit, whole, turn;
        a.frame();  // warm up: pipelines, atlas upload, buffers
        a.gpu_->wait_idle();
        const u64 t0 = now_ns();
        for (int i = 0; i < n; ++i) {
            const u64 e0 = now_ns();
            step(i);
            const u64 e1 = now_ns();
            FrameStats st;
            const u64 f0 = now_ns();
            a.frame(&st);
            whole.add(static_cast<double>(now_ns() - f0) * 1e-3);
            fill.add(static_cast<double>(st.fill_ns) * 1e-3);
            lay.add(static_cast<double>(st.layout_ns) * 1e-3);
            cpu.add(static_cast<double>(st.cpu_ns) * 1e-3);
            edit.add(static_cast<double>(e1 - e0) * 1e-3);
            begin.add(static_cast<double>(st.begin_ns) * 1e-3);
            upload.add(static_cast<double>(st.upload_ns) * 1e-3);
            pass.add(static_cast<double>(st.pass_ns) * 1e-3);
            submit.add(static_cast<double>(st.submit_ns) * 1e-3);
            if (a.win_ && (i & 63) == 0) SDL_PumpEvents();
        }
        const u64 t1 = now_ns();
        a.gpu_->wait_idle();
        const u64 t2 = now_ns();
        // Whole turns of the main loop that draw a frame (its events, what
        // it looks at between frames, App::frame and the renderer), the
        // steps again from the start: what a frame costs the main thread,
        // where frame_cpu_us is the renderer's part alone.
        for (int i = 0; i < std::min(n, 300); ++i) {
            step(i);
            a.dirty_ = true;
            const u64 l0 = now_ns();
            a.loop_once(0);
            turn.add(static_cast<double>(now_ns() - l0) * 1e-3);
        }
        a.gpu_->wait_idle();
        header(name);
        std::printf(",\"frames\":%d", n);
        edit.print("step_us");
        fill.print("fill_us");
        lay.print("layout_us");
        cpu.print("frame_cpu_us");
        whole.print("frame_app_us");
        turn.print("loop_us");
        std::printf(",\"parts_us\":{\"begin\":%.2f,\"upload\":%.2f,\"pass\":%.2f,\"submit\":%.2f}", begin.mean(),
                    upload.mean(), pass.mean(), submit.mean());
        std::printf(",\"fps_submit\":%.0f,\"fps_gpu_done\":%.0f}\n", n / (static_cast<double>(t1 - t0) * 1e-9),
                    n / (static_cast<double>(t2 - t0) * 1e-9));
    }

    void snap() {
        a.clamp_scroll();
        a.pane_->scroll_x = a.pane_->target_x;
        a.pane_->scroll_y = a.pane_->target_y;
        a.animating_ = false;
    }

    int startup() {
        const u64 t_before = now_ns();
        a.frame();
        const u64 t_submit = now_ns();
        const bool coloured = a.pane_->doc->syntax.active() && !a.pane_->doc->syntax.highlights().empty();
        a.gpu_->wait_idle();
        const u64 t_done = now_ns();
        const double wall = wall_seconds();
        a.settle_syntax();  // if the colours were not in yet, when do they arrive?
        const u64 t_colours = now_ns();
        auto ms = [&](u64 t) { return static_cast<double>(t - a.opt_.t_main) * 1e-6; };
        header("startup");
        std::printf(",\"ms\":{\"sdl_init\":%.2f,\"window\":%.2f,\"gpu\":%.2f,\"font\":%.2f,\"file\":%.2f,"
                    "\"first_frame_submit\":%.2f,\"first_frame_done\":%.2f}",
                    ms(a.t_sdl_), ms(a.t_window_), ms(a.t_gpu_), ms(a.t_font_), ms(a.t_file_), ms(t_submit), ms(t_done));
        std::printf(",\"first_frame_cpu_ms\":%.2f", static_cast<double>(t_submit - t_before) * 1e-6);
        if (a.pane_->doc->syntax.active()) {
            const SyntaxStats st = a.pane_->doc->syntax.stats();
            std::printf(",\"syntax\":{\"in_first_frame\":%d,\"colours_after_first_frame_ms\":%.2f,\"setup_ms\":%.2f,\"parse_ms\":%.2f}",
                        coloured ? 1 : 0, coloured ? 0.0 : static_cast<double>(t_colours - t_submit) * 1e-6, st.setup_ms, st.parse_ms);
        }
        if (a.opt_.launch_wall > 0) std::printf(",\"exec_to_first_frame_ms\":%.2f", (wall - a.opt_.launch_wall) * 1e3);
        if (a.t_script_ns_) std::printf(",\"scripts_ms\":%.3f", static_cast<double>(a.t_script_ns_) * 1e-6);
        {
            u64 lib = 0, pipes = 0;
            bool cached = false;
            a.gpu_->setup_times(&lib, &pipes, &cached);
            std::printf(",\"gpu_setup\":{\"shaders_ms\":%.2f,\"pipelines_ms\":%.2f,\"pipelines_cached\":%d}", static_cast<double>(lib) * 1e-6, static_cast<double>(pipes) * 1e-6,
                        cached ? 1 : 0);
        }
        std::printf("}\n");
        return 0;
    }

    int scroll(const char* name) {
        const double ch = a.text_ch();
        const double max = a.max_scroll_y();
        frames(name, a.opt_.frames > 0 ? a.opt_.frames : 3000, [&](int i) {
            a.pane_->target_y = max > 0 ? std::fmod(i * 3.37 * ch, max) : 0;
            snap();
            if (a.script_) a.script_tick();  // (as the loop does before each frame: a script's marks for the lines come into view)
        });
        return 0;
    }

    // The window divided into BLIT_BENCH_VIEWS splits (16, at most
    // kMaxViews), each showing the file (a document of its own with the
    // same text), all of them scrolling at once: what a frame costs with
    // that many views ("splits-16").
    int splits() {
        const char* env = SDL_getenv("BLIT_BENCH_VIEWS");
        const int want = std::clamp(env && *env ? std::atoi(env) : static_cast<int>(kMaxViews), 1, static_cast<int>(kMaxViews));
        for (int i = 1; i < want; ++i) {
            Pane* p = a.split_pane(a.pane_, i % 2 ? App::kEdgeRight : App::kEdgeBottom);
            if (!p) break;
            a.focus_pane(p);
            Doc* d = a.add_doc(0);
            std::string err;
            if (a.opt_.file) d->ed.open(a.opt_.file, &err);
            a.tab_show(0);
        }
        const double ch = a.text_ch();
        const std::string name = "splits-" + std::to_string(a.panes_.size());
        frames(name.c_str(), a.opt_.frames > 0 ? a.opt_.frames : 2000, [&](int i) {
            a.for_each_pane([&] {
                const double max = a.max_scroll_y();
                a.pane_->target_y = max > 0 ? std::fmod(i * 3.37 * ch, max) : 0;
                snap();
            });
        });
        return 0;
    }

    int jump() {
        const double ch = a.text_ch();
        const u64 lines = a.pane_->doc->ed.buf.line_count();
        u64 x = 0x9E3779B97F4A7C15ull;
        frames("jump", a.opt_.frames > 0 ? a.opt_.frames : 2000, [&](int) {
            x = x * 6364136223846793005ull + 1442695040888963407ull;
            a.pane_->target_y = static_cast<double>((x >> 20) % lines) * ch;
            snap();
        });
        return 0;
    }

    int hscroll() {
        // With --col the run starts far into the line, where every frame has
        // to find its way past everything to the left of the window.
        const double cw = a.text_cw();
        const double base = a.pane_->scroll_x;
        frames(base > 0 ? "hscroll_far" : "hscroll", a.opt_.frames > 0 ? a.opt_.frames : 2000, [&](int i) {
            a.pane_->target_x = base + i * 7.3 * cw;
            snap();
        });
        return 0;
    }

    // Typing as it arrives: a text event per frame through the real
    // handlers (with Vim, through Vim: start it with --script text:i to be
    // in Insert mode, or without for the keys to be Normal-mode commands;
    // BLIT_BENCH_KEYS says which characters, over and over).
    int keys() {
        const char* env = SDL_getenv("BLIT_BENCH_KEYS");
        const std::string text = env && *env ? env : "the quick brown fox jumps over the lazy dog ";
        frames("keys", a.opt_.frames > 0 ? a.opt_.frames : 3000, [&](int i) {
            const char one[2] = {text[static_cast<size_t>(i) % text.size()], 0};
            SDL_Event e{};
            e.type = SDL_EVENT_TEXT_INPUT;
            e.text.text = one;
            a.handle(e);
            if (a.script_) a.script_tick();  // (as the loop does after each batch of input: the scripts' events)
            a.pane_->scroll_x = a.pane_->target_x;
            a.pane_->scroll_y = a.pane_->target_y;
            a.animating_ = false;
        });
        return 0;
    }

    int type() {
        static const char text[] = "the quick brown fox jumps over the lazy dog; int x = 42;\n";
        if (a.opt_.goto_line == 0) a.pane_->doc->ed.move_to(a.pane_->doc->ed.buf.line_start(a.pane_->doc->ed.buf.line_count() / 2), false);
        a.scroll_to_cursor();
        snap();
        frames("type", a.opt_.frames > 0 ? a.opt_.frames : 3000, [&](int i) {
            a.pane_->doc->ed.insert(std::string_view(&text[static_cast<size_t>(i) % (sizeof text - 1)], 1));
            a.scroll_to_cursor();
            snap();
        });
        return 0;
    }

    // Typing with a language server attached, through the same path a real
    // key takes: the edit, the change message, asking for completions and
    // signatures, and frames that draw whatever popups are open.
    int assist() {
        const u64 until = now_ns() + 10'000'000'000ull;
        a.lsp().start_lsp();
        while (!a.lsp_->ready() && a.lsp_->attached() && now_ns() < until) {
            a.lsp().sync_lsp();
            SDL_Delay(1);
        }
        if (!a.lsp_->ready()) {
            std::fprintf(stderr, "assist needs a language server for this file\n");
            return 1;
        }
        static const char text[] = "alpha = getValue(beta, alphabet); gamma_ray.setValue(delta);\ncall(alpha, get_width(), 3);\n";
        if (a.opt_.goto_line == 0) a.pane_->doc->ed.move_to(a.pane_->doc->ed.buf.line_start(a.pane_->doc->ed.buf.line_count() / 2), false);
        a.scroll_to_cursor();
        snap();
        u64 popups = 0;
        frames("assist", a.opt_.frames > 0 ? a.opt_.frames : 3000, [&](int i) {
            const std::string_view ch(&text[static_cast<size_t>(i) % (sizeof text - 1)], 1);
            a.pane_->doc->ed.insert(ch);
            a.scroll_to_cursor();
            a.lsp().lsp_typed(ch);
            snap();
            popups += a.lsp().lsp_popups_open();
        });
        (void)popups;
        return 0;
    }

    // Frames with the completion list, its side panel and signature help
    // all open, the selection moving every frame: what popups cost to lay
    // out and to draw.
    int popups() {
        a.lsp().start_lsp();
        auto pump = [&](int ms, auto done) {
            const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000;
            while (!done() && now_ns() < until) {
                a.lsp().sync_lsp();
                SDL_Delay(1);
            }
            return done();
        };
        if (!pump(10000, [&] { return a.lsp_->ready() || !a.lsp_->attached(); }) || !a.lsp_->ready()) {
            std::fprintf(stderr, "popups needs a language server for this file\n");
            return 1;
        }
        if (a.opt_.goto_line == 0) a.pane_->doc->ed.move_to(a.pane_->doc->ed.buf.line_start(a.pane_->doc->ed.buf.line_count() / 2), false);
        a.scroll_to_cursor();
        snap();
        for (const char* ch : {"c", "a", "l", "l", "(", "1", ",", " ", "a"}) {
            a.pane_->doc->ed.insert(ch);
            a.scroll_to_cursor();
            a.lsp().lsp_typed(ch);
            pump(60, [] { return false; });
        }
        snap();
        a.frame();
        const u32 open = a.lsp().lsp_popups_open();
        frames("popups", a.opt_.frames > 0 ? a.opt_.frames : 3000, [&](int) {
            SDL_KeyboardEvent k{};
            k.key = SDLK_DOWN;
            a.lsp().lsp_key(k);
        });
        std::fprintf(stderr, "popups: %u open\n", open);
        return open ? 0 : 1;
    }

    // Real window, vsync on: how evenly do frames arrive during a smooth scroll?
    int pace() {
        if (!a.win_) {
            std::fprintf(stderr, "pace needs a window\n");
            return 1;
        }
        const double seconds = a.opt_.frames > 0 ? a.opt_.frames : 4;
        const double ch = a.text_ch();
        for (int i = 0; i < 90; ++i) {  // let the new window settle
            SDL_PumpEvents();
            a.frame();
        }
        Series gap, cpu, wait, p_fill, p_upload, p_pass, p_submit;
#if defined(__APPLE__)
        if (pace_try() & 1) blit_mac_display_run(SDL_GetPointerProperty(SDL_GetWindowProperties(a.win_), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr), 0);
#endif
        struct Why {
            u64 frame, turn, begun, got, drawn, noted;
        };
        std::vector<std::vector<Why>> scrolls;
        const u64 t0 = now_ns();
        u64 last = t0, moved = 0;
        a.pacer_.forget();
        pace_shown_log.clear();
        // Scrolls of 0.7 s with a rest after each, in which what still fades
        // is drawn: a scroll's start is as much a part of it as its middle.
        for (int n = 0; static_cast<double>(now_ns() - t0) * 1e-9 < seconds; ++n) {
            const u64 from = now_ns(), stop = from + 700'000'000, rest = stop + 700'000'000 + static_cast<u64>(n) * 3'700'000;
            u64 next_notch = from;
            bool first = true;
            scrolls.emplace_back();
            while (now_ns() < rest) {
                SDL_PumpEvents();
                if (now_ns() >= next_notch && now_ns() < stop) {  // a wheel notch every 60 ms
                    a.pane_->target_y += 3 * ch;
                    a.clamp_scroll();
                    a.animating_ = true;
                    next_notch += 60'000'000;
                }
                if (!a.animating_ && !a.fx_moving_) {
                    SDL_Delay(2);
                    continue;
                }
                const bool scroll = a.animating_;
                // (As a turn of the main loop: the wait, the motion, the frame.)
                Why y{};
                y.turn = now_ns();
                a.choose_images();
                a.pace();
                y.begun = now_ns();
                a.gpu_->acquire();
                y.got = now_ns();
                a.motion_step();
                FrameStats st;
                a.frame(&st);
                y.drawn = now_ns();
                a.motion_note();
                const u64 done = y.noted = now_ns();
                y.frame = a.gpu_->presented();
                if (scroll) scrolls.back().push_back(y);
                if (scroll && !first) {
                    gap.add(static_cast<double>(done - last) * 1e-6);
                    moved += done - last;
                    cpu.add(static_cast<double>(st.cpu_ns) * 1e-3);
                    wait.add(static_cast<double>(st.wait_ns) * 1e-6);
                    p_fill.add(static_cast<double>(st.fill_ns) * 1e-3);
                    p_upload.add(static_cast<double>(st.upload_ns) * 1e-3);
                    p_pass.add(static_cast<double>(st.pass_ns) * 1e-3);
                    p_submit.add(static_cast<double>(st.submit_ns) * 1e-3);
                }
                first = false;
                last = done;
            }
        }
        {
            auto shown_at = [&](u64 f) {
                for (const auto& x : pace_shown_log)
                    if (x[0] == f) return x[1];
                return u64{1};  // (never told of)
            };
            const double one = static_cast<double>(a.pacer_.fastest_ns()) * 1e-6;
            Series late_by, late_first, got_by, first_note, first_frame;
            int at_start = 0, later = 0, replaced = 0;
            std::string drops;
            for (size_t n = 0; n < scrolls.size(); ++n) {
                const auto& v = scrolls[n];
                if (v.empty()) continue;
                first_note.add(static_cast<double>(v[0].noted - v[0].drawn) * 1e-6);
                first_frame.add(static_cast<double>(v[0].drawn - v[0].got) * 1e-6);
                auto ms = [&](u64 t) { return (static_cast<double>(t) - static_cast<double>(v[0].turn)) * 1e-6; };
                u64 before = 0;
                bool bad = false;
                std::vector<size_t> missed_later;
                for (size_t f = 0; f < v.size(); ++f) {
                    const u64 at = shown_at(v[f].frame);
                    if (at == 1) continue;
                    int lost = 0;
                    if (!at) ++replaced, lost = -1;
                    else {
                        if (before) lost = std::max(0, static_cast<int>(std::lround(static_cast<double>(at - before) * 1e-6 / one)) - 1);
                        before = at;
                        if (f >= 10) late_by.add(static_cast<double>(at - v[f].begun) * 1e-6), got_by.add(static_cast<double>(v[f].got - v[f].begun) * 1e-6);
                        if (!f) late_first.add(static_cast<double>(at - v[f].begun) * 1e-6);
                    }
                    if (lost > 0) (f < 12 ? at_start : later) += lost;
                    if (lost > 0 && f >= 12) missed_later.push_back(f);
                    if (lost) drops += " " + std::to_string(n) + ":" + std::to_string(f) + (lost < 0 ? "r" : "x" + std::to_string(lost)), bad = bad || f < 12;
                }
                for (const size_t m : missed_later)
                    for (size_t f = m - 4; f <= m && missed_later.size() < 4; ++f) {
                        const u64 at = shown_at(v[f].frame);
                        std::fprintf(stderr, "TRY  later %zu:%zu turn %.2f begun %.2f got %.2f drawn %.2f noted %.2f shown %.2f\n", n, f, ms(v[f].turn), ms(v[f].begun), ms(v[f].got), ms(v[f].drawn), ms(v[f].noted),
                                     at > 1 ? ms(at) : at ? -1.0 : 0.0);
                    }
                if (!bad && n != 1) continue;
                std::fprintf(stderr, "TRY scroll %zu\n", n);
                for (size_t f = 0; f < v.size() && f < 13; ++f) {
                    const u64 at = shown_at(v[f].frame);
                    std::fprintf(stderr, "TRY  f%zu turn %.2f begun %.2f got %.2f drawn %.2f noted %.2f shown %.2f\n", f, ms(v[f].turn), ms(v[f].begun), ms(v[f].got), ms(v[f].drawn), ms(v[f].noted),
                                 at > 1 ? ms(at) : at ? -1.0 : 0.0);
                }
#if defined(__APPLE__)
                double t[4];
                for (int k = 0, said = 0; blit_mac_tick_log(k, t) && said < 14; ++k) {
                    const double base = static_cast<double>(v[0].turn) * 1e-6;
                    if (t[0] < base) continue;
                    ++said;
                    std::fprintf(stderr, "TRY  tick heard %.2f at %.2f next +%.2f duration %.2f\n", t[0] - base, t[1] - base, t[2] - t[1], t[3]);
                }
#endif
            }
            std::fprintf(stderr, "TRY bits %d scrolls %zu | refreshes missed: first 12 frames %d, later %d | replaced %d | begun to shown p50 %.2f p99 %.2f, first frame's %.2f | wait for an image p50 %.2f p99 %.2f | first frame p50 %.2f max %.2f | link start p50 %.2f max %.2f | drops (scroll:frame)%s\n",
                         pace_try(), scrolls.size(), at_start, later, replaced, late_by.pct(0.5), late_by.pct(0.99), late_first.pct(0.5), got_by.pct(0.5), got_by.pct(0.99), first_frame.pct(0.5), first_frame.pct(1.0), first_note.pct(0.5), first_note.pct(1.0), drops.c_str());
        }
        const std::vector<double> in_order = gap.v;
        const double median = gap.pct(0.5);
        int late = 0, early = 0;
        for (double g : gap.v) {
            late += g > median * 1.5;
            early += g < median * 0.5;
        }
        if (SDL_getenv("BLIT_PACE_TRACE")) {
            for (size_t i = 0; i < in_order.size(); ++i)
                std::fprintf(stderr, "%.1f%c", in_order[i] / median, (i % 40 == 39) ? '\n' : ' ');
            std::fputc('\n', stderr);
        }
        // (By when they reached the screen, where the GPU's driver tells: the
        // frames known of, and the refreshes that had none.)
        const FramePacer& p = a.pacer_;
        header("pace");
        std::printf(",\"frames\":%zu,\"seconds\":%.3f,\"late_frames\":%d,\"early_frames\":%d,\"hz\":%.1f", gap.v.size(), static_cast<double>(moved) * 1e-9, late, early,
                    1000.0 / median);
        std::printf(",\"display\":\"%s\",\"display_hz\":%.2f,\"shown\":%llu,\"dropped\":%llu", p.describe().c_str(), p.hz(), static_cast<unsigned long long>(p.judged()),
                    static_cast<unsigned long long>(p.dropped()));
        gap.print("frame_gap_ms");
        wait.print("swapchain_wait_ms");
        cpu.print("frame_cpu_us");
        std::printf(",\"parts_us\":{\"fill\":%.2f,\"upload\":%.2f,\"pass\":%.2f,\"submit\":%.2f}", p_fill.pct(0.5),
                    p_upload.pct(0.5), p_pass.pct(0.5), p_submit.pct(0.5));
        std::printf("}\n");
        return 0;
    }

    // Real window: one typed character after a pause, the way typing really
    // arrives. Times the path from the event to the frame being handed to the
    // GPU, and to the GPU finishing it. The pause lets the CPU and GPU drop
    // into their idle states first, which is what a real keypress meets.
    int keypress() {
        if (!a.win_) {
            std::fprintf(stderr, "keypress needs a window\n");
            return 1;
        }
        const u64 settle_until = now_ns() + 1'000'000'000;
        while (now_ns() < settle_until) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) a.handle(e);
            if (a.dirty_) a.frame();
            SDL_Delay(5);
        }
        a.pane_->doc->ed.move_to(a.pane_->doc->ed.buf.line_start(a.pane_->doc->ed.buf.line_count() / 2), false);
        a.scroll_to_cursor();
        snap();
        a.frame();
        Series to_submit, to_done, acquire, k_edit, k_begin, k_fill, k_upload, k_pass, k_submit;
        const int n = a.opt_.frames > 0 ? a.opt_.frames : 150;
        u64 x = 88172645463325252ull;
        for (int i = 0; i < n; ++i) {
            x ^= x << 13, x ^= x >> 7, x ^= x << 17;
            SDL_Delay(static_cast<Uint32>(20 + x % 40));
            SDL_PumpEvents();
            const u64 t0 = now_ns();
            SDL_Event e{};
            e.type = SDL_EVENT_TEXT_INPUT;
            e.text.text = (i % 60 == 59) ? "\n" : "k";
            a.handle(e);
            snap();
            const u64 t_edit = now_ns();
            FrameStats st;
            a.frame(&st);
            const u64 t1 = now_ns();
            k_edit.add(static_cast<double>(t_edit - t0) * 1e-3);
            k_begin.add(static_cast<double>(st.begin_ns) * 1e-3);
            k_fill.add(static_cast<double>(st.fill_ns) * 1e-3);
            k_upload.add(static_cast<double>(st.upload_ns) * 1e-3);
            k_pass.add(static_cast<double>(st.pass_ns) * 1e-3);
            k_submit.add(static_cast<double>(st.submit_ns) * 1e-3);
            a.gpu_->wait_idle();
            const u64 t2 = now_ns();
            to_submit.add(static_cast<double>(t1 - t0) * 1e-3);
            to_done.add(static_cast<double>(t2 - t0) * 1e-3);
            acquire.add(static_cast<double>(st.wait_ns) * 1e-3);
        }
        header("keypress");
        std::printf(",\"presses\":%d", n);
        to_submit.print("event_to_submit_us");
        acquire.print("of_which_swapchain_wait_us");
        to_done.print("event_to_gpu_done_us");
        std::printf(",\"parts_p50_us\":{\"edit\":%.1f,\"begin\":%.1f,\"swapchain\":%.1f,\"fill\":%.1f,\"upload\":%.1f,"
                    "\"pass\":%.1f,\"submit\":%.1f}",
                    k_edit.pct(0.5), k_begin.pct(0.5), acquire.pct(0.5), k_fill.pct(0.5), k_upload.pct(0.5), k_pass.pct(0.5),
                    k_submit.pct(0.5));
        std::printf("}\n");
        return 0;
    }

    // Real window, frames drawn one after another as while something moves,
    // and keys typed meanwhile by another thread at moments of their own.
    // Times each key from when it was typed to when the frame with it was
    // handed to the GPU: the input read before the wait for the display (as
    // it was), and read again after it (as the editor's loop does now),
    // in turns.
    int motionkeys() {
        if (!a.win_) {
            std::fprintf(stderr, "motionkeys needs a window\n");
            return 1;
        }
        a.pane_->doc->ed.move_to(a.pane_->doc->ed.buf.line_start(a.pane_->doc->ed.buf.line_count() / 4), false);
        a.scroll_to_cursor();
        a.frame();
        std::atomic<bool> stop{false};
        std::jthread typist = jthread_start([&] {
            u64 x = 88172645463325252ull;
            while (!stop.load()) {
                x ^= x << 13, x ^= x >> 7, x ^= x << 17;
                SDL_DelayNS(3'000'000 + x % 11'000'000);
                SDL_Event e{};
                e.type = SDL_EVENT_TEXT_INPUT;
                e.text.text = (x >> 20) % 2 ? "j" : "k";
                e.common.timestamp = SDL_GetTicksNS();
                SDL_PushEvent(&e);
            }
        });
        Series before, after, frame_ms;
        const int n = a.opt_.frames > 0 ? a.opt_.frames : 1200;
        std::vector<u64> typed;
        auto take = [&] {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_EVENT_TEXT_INPUT) typed.push_back(e.common.timestamp);
                a.handle(e);
            }
        };
        u64 last = SDL_GetTicksNS();
        for (int i = 0; i < n; ++i) {
            const bool late = (i / 50) % 2 == 1;  // turn about, 50 frames each
            take();
            a.dirty_ = true;  // (always something to draw, as while the view moves)
            if (late) {
                a.pace();
                if (a.gpu_->acquire() == Renderer::kDrawn) take();
            }
            a.frame();
            const u64 t = SDL_GetTicksNS();
            for (const u64 at : typed) (late ? after : before).add(static_cast<double>(t - at) * 1e-3);
            typed.clear();
            frame_ms.add(static_cast<double>(t - last) * 1e-6);
            last = t;
        }
        stop = true;
        header("motionkeys");
        std::printf(",\"frames\":%d", n);
        before.print("read_before_wait_us");
        after.print("read_after_wait_too_us");
        frame_ms.print("frame_ms");
        std::printf("}\n");
        return 0;
    }

    // An IDE's load all at once, the scene set by the script: the file in
    // front (a large C++ one) with its language server attached, and in
    // other splits a terminal a program pours output into and the wave tab
    // on a dump. Whole turns of the main loop, each scrolling the file a
    // step and every eighth typing a key where the view is (a change for
    // the server, its diagnostics back), with what the terminal, the server
    // and the waves' workers sent taken in as the loop takes it: what a
    // frame costs the main thread under that load, its p99 the latency held
    // to ("mixed").
    int mixed() {
        const int n = a.opt_.frames > 0 ? a.opt_.frames : 2000;
        const double ch = a.text_ch();
        const double max = a.max_scroll_y();
        Editor& ed = a.pane_->doc->ed;
        Series step, turn;
        u64 typed = 0;
        a.dirty_ = true;
        for (int i = 0; i < 30; ++i) a.loop_once(0);  // warm up: pipelines, atlas, every split drawn once
        a.gpu_->wait_idle();
        const u64 t0 = now_ns();
        for (int i = 0; i < n; ++i) {
            const u64 l0 = now_ns();
            a.pane_->target_y = max > 0 ? std::fmod(i * 3.37 * ch, max) : 0;
            snap();
            if (i % 8 == 7) {
                const u64 row = std::min<u64>(static_cast<u64>(a.pane_->scroll_y / ch) + 10, ed.buf.line_count() - 1);
                ed.move_to(ed.buf.line_start(row), false);
                SDL_Event e{};
                e.type = SDL_EVENT_TEXT_INPUT;
                e.text.text = "x";
                a.handle(e);
                snap();
                ++typed;
            }
            const u64 l1 = now_ns();
            a.dirty_ = true;
            a.loop_once(0);
            const u64 l2 = now_ns();
            step.add(static_cast<double>(l1 - l0) * 1e-3);
            turn.add(static_cast<double>(l2 - l0) * 1e-3);
        }
        const u64 t1 = now_ns();
        a.gpu_->wait_idle();
        header("mixed");
        std::printf(",\"frames\":%d,\"typed\":%llu", n, static_cast<unsigned long long>(typed));
        step.print("step_us");
        turn.print("loop_us");
        std::printf(",\"fps_submit\":%.0f}\n", n / (static_cast<double>(t1 - t0) * 1e-9));
        return 0;
    }

    // The wave tab in front (the file a dump): frames while it zooms (in,
    // then out, about the middle) or pans, a step a frame, tiles standing in
    // stretched while workers paint; then how long after one step until
    // every tile on show is sharp ("wavezoom", "wavepan").
    int wave(const char* name) {
        const bool zoom = !std::strcmp(name, "wavezoom");
        a.wave_wait();
        if (!zoom)  // (panning in close: about 1/1000 of the run on show)
            for (int i = 0; i < 60; ++i) a.wave_bench_step(true, 0);
        frames(name, a.opt_.frames > 0 ? a.opt_.frames : 400, [&](int i) {
            a.wave_bench_step(zoom, i);
            a.wave_sync();
        });
        Series sharp;
        for (int i = 0; i < 40; ++i) {
            a.wave_wait();
            a.wave_bench_step(zoom, i, true);
            const u64 t0 = now_ns();
            a.frame();
            while (!a.wave_sharp() && now_ns() - t0 < 5'000'000'000ull) {
                std::this_thread::sleep_for(std::chrono::microseconds(100));
                a.wave_sync();
                a.frame();
            }
            sharp.add(static_cast<double>(now_ns() - t0) * 1e-6);
        }
        std::fprintf(stderr, "%s: a step to every tile sharp, ms: p50 %.2f p99 %.2f max %.2f; %s\n", name, sharp.pct(0.5), sharp.pct(0.99), sharp.pct(1.0), a.wave_dump("tiles:time").c_str());
        return 0;
    }

    // The inspector (inspect.hpp) on the picture opened (a large one: a 6K
    // EXR, a .npy): fitted, then at its own size, the exposure changed each
    // frame, so that every tile on show is made again through the transform
    // and updated in place: the transform's time (its threads waited for),
    // the uploads' (image_update for each tile; the GPU's copy not waited
    // for) and the whole frame's.
    int inspect() {
        a.images().wait();
        a.frame();
        const Inspect* in = a.pane_->doc->image ? ImageTabs::inspect(*a.pane_->doc->image) : nullptr;
        if (!in || in->state() != Inspect::kReady) {
            std::fprintf(stderr, "inspect: the file in front is not open in the inspector\n");
            return 1;
        }
        const TextureData& t = in->data();
        for (const char* zoom : {"fit", "actual"}) {
            a.run_script(zoom[0] == 'f' ? "key:0" : "key:1");
            a.frame();
            Series tr, up, whole;
            Inspect::Timing last;
            const int n = a.opt_.frames > 0 ? a.opt_.frames : 60;
            for (int i = 0; i < n; ++i) {
                a.run_script(i % 2 ? "key:shift+e" : "key:e");
                const u64 t0 = now_ns();
                a.frame();
                whole.add(static_cast<double>(now_ns() - t0) * 1e-6);
                last = in->timing();
                tr.add(last.transform_ms), up.add(last.upload_ms);
            }
            a.gpu_->wait_idle();
            std::printf("{\"bench\":\"inspect\",\"case\":\"%s\",\"driver\":\"%s\",\"target\":\"%s %dx%d\",\"picture\":\"%s %dx%dx%d\",\"step\":%d,\"tiles\":%u,\"texels\":%llu,"
                        "\"threads\":%u,\"frames\":%d,\"transform_ms\":{\"mean\":%.2f,\"p50\":%.2f,\"max\":%.2f},\"upload_ms\":{\"mean\":%.2f,\"p50\":%.2f,\"max\":%.2f},"
                        "\"frame_ms\":{\"mean\":%.2f,\"p50\":%.2f,\"max\":%.2f},\"mtexels_per_s\":%.0f}\n",
                        zoom, a.gpu_->driver(), a.win_ ? "window" : "offscreen", a.px_w_, a.px_h_, t.format.c_str(), t.w, t.h, t.channels, in->step(), last.tiles,
                        static_cast<unsigned long long>(last.texels), std::clamp(std::thread::hardware_concurrency(), 1u, 16u), n, tr.mean(), tr.pct(0.5), tr.pct(1.0), up.mean(), up.pct(0.5),
                        up.pct(1.0), whole.mean(), whole.pct(0.5), whole.pct(1.0), static_cast<double>(last.texels) / std::max(1e-9, tr.pct(0.5) * 1e-3) * 1e-6);
            std::fflush(stdout);
        }
        return 0;
    }

    // Real window, no input: an idle editor should draw nothing and burn nothing.
    int idle() {
        if (!a.win_) {
            std::fprintf(stderr, "idle needs a window\n");
            return 1;
        }
        // A new window keeps getting events for a moment (the window manager
        // places and sizes it), and a scroll thumb fades away once it has
        // rested. Let all that pass (but for five seconds at most), then
        // measure true idle.
        const u64 settle_from = now_ns() + 1'500'000'000, give_up = now_ns() + 5'000'000'000;
        for (;;) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) a.handle(e);
            a.fx_tick();
            a.motion_step();
            if (a.dirty_) a.frame();
            a.motion_note();
            const u64 now = now_ns();
            if (now >= give_up || (now >= settle_from && !a.dirty_ && !a.animating_ && !a.fx_moving_ && a.fx_wait_ms() < 0)) break;
            SDL_Delay(5);
        }
        const double seconds = a.opt_.frames > 0 ? a.opt_.frames : 3;
        SDL_AddTimer(
            static_cast<Uint32>(seconds * 1000),
            [](void*, SDL_TimerID, Uint32) -> Uint32 {
                post_wake(Wake::kBench);
                return 0;
            },
            nullptr);
        const u64 frames0 = a.frames_;
        const std::clock_t c0 = std::clock();
        const u64 t0 = now_ns();
        a.loop();
        const double wall = static_cast<double>(now_ns() - t0) * 1e-9;
        const double cpu = static_cast<double>(std::clock() - c0) / CLOCKS_PER_SEC;
        header("idle");
        std::printf(",\"seconds\":%.2f,\"frames_drawn\":%llu,\"cpu_ms\":%.2f,\"cpu_percent\":%.3f}\n", wall,
                    static_cast<unsigned long long>(a.frames_ - frames0), cpu * 1e3, 100.0 * cpu / wall);
        return 0;
    }
};

int App::run_bench() {
    Bench b{*this};
    const char* name = opt_.bench;
    if (win_ && std::strcmp(name, "pace") != 0 && std::strcmp(name, "idle") != 0 && std::strcmp(name, "keypress") != 0 &&
        std::strcmp(name, "motionkeys") != 0 && std::strcmp(name, "startup") != 0)
        gpu_->set_present_mode(Renderer::kImmediate);
    if (!std::strcmp(name, "startup")) return b.startup();
    // A script sets the scene first: more tabs, splits, a side panel.
    if (opt_.script) {
        run_script(opt_.script);
        frame();
    }
    if (!std::strcmp(name, "scroll")) return b.scroll("scroll");
    if (!std::strcmp(name, "select")) {
        pane_->doc->ed.select_all();
        return b.scroll("select");
    }
    if (!std::strcmp(name, "jump")) return b.jump();
    if (!std::strcmp(name, "splits")) return b.splits();
    if (!std::strcmp(name, "hscroll")) return b.hscroll();
    if (!std::strcmp(name, "type")) return b.type();
    if (!std::strcmp(name, "keys")) return b.keys();
    if (!std::strcmp(name, "assist")) return b.assist();
    if (!std::strcmp(name, "popups")) return b.popups();
    if (!std::strcmp(name, "pace")) return b.pace();
    if (!std::strcmp(name, "keypress")) return b.keypress();
    if (!std::strcmp(name, "motionkeys")) return b.motionkeys();
    if (!std::strcmp(name, "idle")) return b.idle();
    // The terminal in front (its scene set by the script: a shell's cat, a
    // serial port's flood) drawn while what it is sent comes, taken in
    // before each frame as the main loop takes it.
    if (!std::strcmp(name, "term")) return b.frames("term", opt_.frames > 0 ? opt_.frames : 300, [&](int) { term_sync(); }), 0;
    if (!std::strcmp(name, "wavezoom") || !std::strcmp(name, "wavepan")) return b.wave(name);
    if (!std::strcmp(name, "mixed")) return b.mixed();
    if (!std::strcmp(name, "inspect")) return b.inspect();
    std::fprintf(stderr, "unknown benchmark: %s\n", name);
    return 1;
}

// Replays input through the same handlers real events use. Events are
// separated by ';':
//   text:STRING            typed text
//   key:[shift+][cmd+][word+]NAME   a key press, NAME as SDL names it (Left, Return, A, ...); cmd is the editor's key
//                          (Cmd on a Mac, Ctrl elsewhere), word the one that moves by words; ctrl, alt and gui are those keys
//   keyup:, keyrepeat:     the same key let go of, or still held
//   drawerdump, viewtop    the drawer (what it has, whose the keyboard is); the first line on show and the cursor's
//   keyof:COMMAND          the key that does a command now (as the command search names it): its first that Vim would not take
//   wheel:N                N mouse wheel notches (negative scrolls down)
//   click:X,Y[,COUNT][,alt]  left click at window coordinates (,alt: with Option held); drag:X,Y[,alt]; release
//   save                   write the file
//   frame                  draw a frame now (the script otherwise draws only at the end)
//   col:N / line:N         scroll so that column N / line N is at the window edge
//   mouse:X,Y              move the mouse there
//   rclick:X,Y             right click
//   panel                  wait for the side panel's file tree to finish reading folders
//   open:PATH              open a file (in a tab of its own)
//   workdir:PATH           make a folder the working directory (the one the side panel shows)
//   folder:PATH            open a folder to work in (its session comes back; see appsession.cpp)
//   quit                   what Cmd+Q does; the session is written as the run ends
//   sessiondump            print the session the project folder would be written with now
//   tokensdump             print the grammar's language the file in front is coloured with, and the kinds of token
//                          coloured in it (the query's capture names), once the colours are in
//   vim:KEYS               keys in Vim's notation (dw, <Esc>, <C-r>); vimdump prints the mode, the bottom line,
//                          the cursor's line:column and the text of its line
//   dump[:LABEL]           print how the window is split, and the tabs of each split
//   views                  print each split's view of the file in front: its document, its own cursor and that line
//   emojidump              print the colour emoji the last frame drew: how many, the cells of each, in the text or a box
//   rowsdump:N             draw a frame and print the first N rows of the split in front's text as drawn, each after
//                          a "|" (ASCII as it is, anything else #)
//   linemarks              draw a frame and print what it has over the lines of the split in front: its marks
//                          (line:column-column=kind, from 1; kind 1 an error's underline, 6 a match), the notes after
//                          lines (line:text), how many boxes are open, and the rows with a sign beside their number
//   usesdump               print the uses of the symbol at the cursor that are marked (line:column ranges, from 1)
//   rulerdump              print the marks along the scroll bar of the split in front: place (a third of a row):kind
//                          (> the cursor, e error, b breakpoint, w warning, f a match, c a change), or none
//   folddump               print what is folded in the file in front (header-last, from 1) and its first rows' lines
//   stickydump             print the lines pinned at the top of the split in front (from 1), or none
//   tabsdump               print what the tabs of the split in front say, " | " between them
//   share[:HOW]            share this session (port=N, unix, lan, ssh=HOST) and print the join string; sharejoin:JOIN
//                          joins one; sharestop; sharewait[:TEXT] waits for sharedump to say it; sharedump; sharetext:NAME;
//                          sharetextwait:NAME|TEXT; sharefollow[:NAME]; shareterm; shareguest:remove|read|edit:NAME; sharehold:1/0; sharejoinstr; shareot:N
//                          (the transforms checked at random)
//   crumbsdump             print the breadcrumbs under the split in front's tabs, " > " between them
//   crumbsclick:N          a click on the N-th of them (from 0)
//   jobswait               wait for the jobs on blit's own threads to end (a run being kept, a history read): 20 s at most
//   projdump               print the projection boxes' values, line: what it set, once the run under way has ended
//   locatedump             print the fault last located: its five most suspect lines, each with its score and the failing and passing tests that ran it
//   coveragedump           print the lines the last run with coverage ran and missed in the file in front, and each file's share
//   pipelinedump           print the pipeline's page, once its steps have run
//   fixturewait            wait for the tests' fixtures to be drawn
//   stressdump             print the stress test's tab, once its runs have ended
//   testdump               print the project's tests by group (+ passed, x failed, - skipped, . not run), once found and run
//   matlabwait             wait for the MATLAB kept running for runs to be ready (a minute at most)
//   matlabdump             print the MATLAB kept running for runs: matlab: none (wanted), starting or ready ((blit's) once
//                          blit's own features use it; K>> and where, stopped in its debugger; running)
//   mlappdump              print the parts of the App Designer app in front that can be edited: each one's function (own: the app's own) and lines
//   matlabcmd:LINE         run LINE in MATLAB's command window, as typed there
//   matlabanswered         wait for what was asked of MATLAB to be answered (or MATLAB stopped in its debugger; 30 s at most)
//   matlabconsole          print MATLAB's command window: its prompt, then each line (! an error, ~ MATLAB's own), > the line typed
//   pywait                 wait for the projects' Pythons being looked for (and debugpy being fetched), and what waits
//                          for them to go on (termwait, debugwait and nbwait wait for them first too)
//   pydump                 print each folder asked about: the root it takes, its Python (what chose it, the words that
//                          run it, its version); then blit's copies of debugpy, or why one could not be had
//   runconfdump            print the run configuration chosen, and what Debug and Profile would run with it
//   seldump                print what is selected in the file in front, in [ ], its lines joined by " / " (or none)
//   checkcodedump          print what MATLAB's checker says of the .m file in front, once it has: line, message's id, (fix) if it has one
//   syncdump               print the C and C++ signatures of the file in front that do not match their other side (line, name, where the other is, what differs)
//   exitsdump              print the exits lit of the function at the cursor (its lines; each line:column-column, from 1)
//   shapedump              print the brackets on show in the file in front (line:column=depth, "-" not the tree's)
//                          and the pair marked at the cursor
//   git:ACTION[:ARG]       a git action by name (stage:PATH, commit:MESSAGE, push, switch:BRANCH, ...)
//                          (menu:NAME opens that row's menu); gitnow:ACTION[:ARG] the same, git not waited for
//   askwait[:MS]           a question in the box (ssh's, or a program's through the askpass); askgone[:MS] it closed by itself
//   gitwait                wait for git to finish; gitdump[:LABEL] also prints what it has told the editor
//   gitview[:LABEL]        print the diff tab in front: its hunks, and its lines with what is coloured added or taken away
//   gitfield               print the rows of the commit message as its field shows them
//   codecolours            print the code colours of the diff or merge tab in front (its styles), and its gutter's bars
//   gitbefore              print the box of a change's old text: its heading, then its lines (- taken away, + added)
//   gutterclick:N          a click on the change's mark beside line N of the file in front
//   breakclick:N           a click in the gutter's first cell beside line N (where a breakpoint's dot goes)
//   bugclick:N             a click in its second cell beside line N (a test's debug button)
//   testbuttons            print the lines of the file in front that have a test's buttons beside them, and which
//   recoverdump            print the tab of the recovered text to look over
//   goldendump             print the tab of the changed expected files, once their tests have run
//   gutterdump             print the rows of the line numbers in front: each one's number (none on a wrapped line's
//                          later rows) and change mark (+ added, ~ changed, - lines taken out, . neither)
//   pan:DX,DY              a touchpad stroke; step:MS lets MS milliseconds of scrolling pass
//   ready                  wait for the language server to be up (10 s at most)
//   diagwait               wait for the file in front's diagnostics from its server, for its text as it is now (10 s at most)
//   diag                   wait for the server's next set of diagnostics (10 s at most)
//   wait:MS                let MS milliseconds pass, taking in whatever the server sends
//   lspsettle              wait until every tab that can have a server has one that is up, and the servers
//                          have gone quiet (10 s at most)
//   lspwait[:indexed]      wait until what was asked of the servers is answered, and what is due to be asked
//                          (the uses at the cursor, hints and colours) is asked and answered (:indexed, and
//                          what they say they are busy with, an index, has ended) (20 s at most)
//   lspdump               print the language servers (name, project, documents) and which tabs are on one
//   lspidle:MS             a server with no documents left stops after MS milliseconds
//   lsptext                print the text of the file in front, its lines joined by " / "
//   lspextras[:colours]    print the inlay hints on show in the file in front, and the servers' colours there
//                          (:colours, with the colour each is drawn in, #rrggbb)
//   compdump               print the completion list's rows (label and detail), joined by " | "
//   compwait:TEXT          wait until that list has TEXT in it (10 s at most once the servers have nothing to do)
//   asked                  print the last question a box would have asked (scripted runs answer yes, or Don't Save)
//   answer:no              what is asked is answered no from here on (answer:yes: back)
//   offerclick:N           a click on row N (from 0) of the box a change's mark offers
//   answer:save            closing a tab or quitting with changes is answered Save from here on (answer:dontsave: back; answer:cancel: closing a tab, Cancel)
//   clock; within:MS       start a stopwatch; print whether the main thread got here within MS milliseconds
//   lap:LABEL              print the milliseconds since the stopwatch started (or the last lap), and start it again
//   treewait               wait for the side panel's tree to finish reading folders and changing files (20 s at most)
//   alive                  print whether blit is still running, or has been told to quit
//   gitbusy                wait until git is running for the file in front (20 s at most)
//   remotelost             wait for a connection to another machine to have gone (10 s at most)
//   fetchwait:BYTES        wait for a large file on its way from another machine to have that many bytes come (10 s at most)
//   fetchdump              print the large files on their way from other machines (none: "nothing fetched")
//   remoteframes           print, for each connection, whether any frame its agent sent was larger than 1 MB (a kPart frame)
//   remotestream:BYTES     a program on the machine of the file in front writes that many bytes, read here only after a
//                          second; print how many came and whether no more than a few MB were held here meanwhile
// Scrolling is settled instantly, so the next event sees the final view.
// A script's point written as @ROW,COL: that row and column
// of the split in front's text as it is on screen (from 0: the first row
// under its tab bar and breadcrumbs, the first column right of its line
// numbers), wherever the frame puts the split; in window coordinates.
bool App::script_at(const std::string& arg, float* x, float* y) const {
    int row = 0, col = 0;
    if (arg.empty() || arg[0] != '@' || !pane_ || !font_ || std::sscanf(arg.c_str(), "@%d,%d", &row, &col) != 2) return false;
    const int cw = text_cw(), ch = text_ch();
    *x = static_cast<float>(pane_->text_x + pad_x_ + col * cw + cw / 4) / density_;  // (its left quarter: a click there puts the caret before it)
    *y = static_cast<float>(pane_->text_y + row * ch + ch / 2) / density_;
    return true;
}

void App::run_script(const char* script) {
    std::string_view rest = script;
    run_script_items(rest, false);
}

// The items of a script, each taken off `rest` as it is done. inside: one of
// blit's own Lua scripts is stopped by the debugger inside the item before,
// and those after it are done until it goes on (App::script_hold).
void App::run_script_items(std::string_view& rest, bool inside) {
    struct Under {
        App& a;
        std::string_view* was;
        ~Under() { a.run_rest_ = was; }
    } const under{*this, std::exchange(run_rest_, &rest)};
    // What the language servers bring, waited for: 10 s from when they last
    // had something to do (a first index or `cargo check` takes as long as
    // the machine has to spare), a minute at most.
    const auto servers_bring = [this](const std::function<bool()>& it) {
        u64 busy = now_ns();
        bool there = false;
        settle_until(
            [&] {
                if (lsp().lsp_asking() || lsp_->progressing()) busy = now_ns();
                return (there = it()) || now_ns() - busy > 10'000'000'000ull;
            },
            60'000);
        return there;
    };
    // An embedded tab's or view's text, by whose it is.
    const auto emb_dump = [this](const std::string& what) {
        if (what == "pio") return pio().dump();
        if (what == "itrace") return itrace().dump();
        if (what == "farm") return farm().dump();
        if (what == "matlabjobs") return matlab_jobs().dump();
        if (what == "bundle") return bundles().dump();
        if (what == "regs" || what == "reset" || what == "snap") return regs().dump(what);
        if (what == "vectors" || what == "logs" || what == "logplot" || what == "locks") return debug_data().dump(what);
        if (what == "mpi") return mpi().dump();
        if (what == "mpimap") return mpi_map().dump();
        if (what == "mpivalues") return mpi_values().dump();
        if (what == "spec" || what == "specerrors") return specs().dump(what);
        if (what == "precision" || what == "precisionnotes") return precision().dump(what);
        if (what == "steps") return step_check().dump();
        if (what == "scriptevents") return script_debug().dump();
        if (what == "irqs" || what == "protection" || what == "rings") return chip().dump(what);
        if (what == "memory") return bram().dump();
        if (what == "devicetree" || what == "dtpins" || what == "dtcursor") return devicetree().dump(what);
        if (what == "flashlayout") return flash_layout().dump();
        if (what == "flashdump") return flash_dump().dump();
        return embedded().dump(what);
    };
    if (!script_clock_ns_) script_clock_ns_ = now_ns();
    u64& clock_ns = script_clock_ns_;
    while (!rest.empty() && (!inside || !script_->going)) {
        const size_t semi = rest.find(';');
        std::string_view item = rest.substr(0, semi);
        rest = semi == std::string_view::npos ? std::string_view{} : rest.substr(semi + 1);
        const size_t colon = item.find(':');
        const std::string_view verb = item.substr(0, colon);
        const std::string arg(colon == std::string_view::npos ? std::string_view{} : item.substr(colon + 1));
        SDL_Event e{};
        if (verb == "text") {
            e.type = SDL_EVENT_TEXT_INPUT;
            e.text.text = arg.c_str();
            handle(e);
        } else if (verb == "key" || verb == "keyup" || verb == "keyrepeat") {
            std::string name = arg;
            Uint16 mod = 0;
            for (;;) {
                if (name.starts_with("shift+")) mod |= SDL_KMOD_LSHIFT, name.erase(0, 6);
                else if (name.starts_with("cmd+")) mod |= static_cast<Uint16>(kPrimaryMod), name.erase(0, 4);
                else if (name.starts_with("word+")) mod |= static_cast<Uint16>(kWordMod), name.erase(0, 5);
                else if (name.starts_with("ctrl+")) mod |= SDL_KMOD_LCTRL, name.erase(0, 5);
                else if (name.starts_with("alt+")) mod |= SDL_KMOD_LALT, name.erase(0, 4);
                else if (name.starts_with("gui+")) mod |= SDL_KMOD_LGUI, name.erase(0, 4);
                else break;
            }
            if (name == "semicolon") name = ";";  // (a script's items are split at semicolons)
            // (U+0441@c: a key that types that character, where c is on a US keyboard: another layout's)
            SDL_Scancode where = SDL_SCANCODE_UNKNOWN;
            if (const size_t at = name.find('@'); at != std::string::npos && at > 0) {
                where = SDL_GetScancodeFromName(name.substr(at + 1).c_str());
                name.resize(at);
            }
            e.type = verb == "keyup" ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN;
            e.key.key = name.starts_with("U+") ? static_cast<SDL_Keycode>(std::strtoul(name.c_str() + 2, nullptr, 16)) : SDL_GetKeyFromName(name.c_str());
            e.key.scancode = where;
            e.key.mod = mod;
            e.key.down = verb != "keyup";
            e.key.repeat = verb == "keyrepeat";
            if (e.key.key == SDLK_UNKNOWN) std::fprintf(stderr, "script: unknown key %s\n", name.c_str());
            handle(e);
        } else if (verb == "preedit") {  // preedit:TEXT[|START|LENGTH], what an input method is composing (empty: given up)
            const size_t bar = arg.find('|');
            const std::string text = arg.substr(0, bar);
            e.type = SDL_EVENT_TEXT_EDITING;
            e.edit.text = text.c_str();
            Sint32 chars = 0;  // (the cursor after it, by default: in characters, as an input method counts)
            for (const char c : text) chars += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
            e.edit.start = bar == std::string::npos ? chars : std::atoi(arg.c_str() + bar + 1);
            const size_t bar2 = bar == std::string::npos ? std::string::npos : arg.find('|', bar + 1);
            e.edit.length = bar2 == std::string::npos ? 0 : std::atoi(arg.c_str() + bar2 + 1);
            handle(e);
        } else if (verb == "imedump") {  // what is being composed, and where the system was told the cursor is
            std::fprintf(stderr, "%s\n", desktop().ime_dump().c_str());
        } else if (verb == "keyclashes") {  // each chord two commands have, or "no clashes"
            const std::string c = command_clashes();
            std::fprintf(stderr, "%s", c.empty() ? "no clashes\n" : c.c_str());
        } else if (verb == "openwhy") {  // what "Why did this open?" says
            std::fprintf(stderr, "%s", open_why_text().c_str());
        } else if (verb == "keyof") {
            if (command_key_now(arg, &e.key)) handle(e);
            else std::fprintf(stderr, "keyof: no \"%s\"\n", arg.c_str());
        } else if (verb == "wheel") {
            e.type = SDL_EVENT_MOUSE_WHEEL;
            e.wheel.y = static_cast<float>(std::atof(arg.c_str()));
            precise_until_ns_ = 0;
            handle(e);
        } else if (verb == "ready" || verb == "diag" || verb == "wait") {
            if (lsp_pending_) {
                lsp_pending_ = false;
                lsp().start_lsp();
            }
            const u64 gen = lsp_->diagnostics_generation();
            if (grammars_pending_) {
                grammars_pending_ = false;
                want_grammars();
            }
            if (verb == "wait")  // (wait:MS: time itself, the main loop run through it)
                settle_until([] { return false; }, static_cast<u64>(std::atof(arg.c_str())));
            else
                settle_until(
                    [&] {
                        if (lsp_pending_) {  // (a file that waited for its project's environment: on to its server)
                            lsp_pending_ = false;
                            lsp().start_lsp();
                        }
                        const bool none = !lsp_->attached() && !lsp().lsp_waiting();
                        if (verb == "ready") return lsp_->ready() || none;
                        return lsp_->diagnostics_generation() != gen || none;
                    },
                    10'000);
            lsp().sync_lsp();
        } else if (verb == "diagwait") {  // the file in front has its server's diagnostics for its text as it is now (10 s at most)
            // (diag waits for the next set after it starts: one that came
            // in already, while ready waited, is not waited for again.)
            if (lsp_pending_) {
                lsp_pending_ = false;
                lsp().start_lsp();
            }
            if (!settle_until(
                    [&] {
                        if (lsp_pending_) {
                            lsp_pending_ = false;
                            lsp().start_lsp();
                        }
                        return lsp_->diagnosed() || (!lsp_->attached() && !lsp().lsp_waiting());
                    },
                    10'000))
                std::fprintf(stderr, "diagwait: no diagnostics\n");
            lsp().sync_lsp();
        } else if (verb == "lspsettle") {
            // (The servers say nothing of being done: until they have started
            // and 150 ms have brought no new problems, the main loop run.)
            u64 quiet_since = now_ns(), gen = ~0ull;
            settle_until(
                [&] {
                    if (lsp_pending_) {
                        lsp_pending_ = false;
                        lsp().start_lsp();
                    }
                    const std::string d = lsp_->servers_dump();
                    const u64 g = lsp_->diagnostics_generation() + lsp_->problems_generation();
                    if (g != gen || d.find("starting") != std::string::npos || lsp_pending_ || lsp().lsp_waiting()) gen = g, quiet_since = now_ns();
                    return now_ns() - quiet_since > 150'000'000ull;
                },
                10'000);
        } else if (verb == "lspwait") {
            // lspwait: what was asked of the language servers answered, and
            // what is due to be asked (the uses at the cursor, the hints and
            // colours once typing has paused) asked and answered, twice in a
            // row with a turn between (an answer may ask for more);
            // lspwait:indexed, and what they say they are busy with (an
            // index being built) ended too. 20 s at most.
            int quiet = 0;
            const bool indexed = arg == "indexed";
            if (!settle_until(
                    [&] {
                        if (lsp_pending_) {
                            lsp_pending_ = false;
                            lsp().start_lsp();
                        }
                        quiet = lsp().lsp_asking() || (indexed && lsp_->progressing()) ? 0 : quiet + 1;
                        return quiet >= 2;
                    },
                    20'000))
                std::fprintf(stderr, "lspwait: still waiting for the servers\n");
        } else if (verb == "lspanswered") {  // the language server has answered what the box that finds things asked of it (references, the project's symbols), 10 s at most
            if (!settle_until([&] { return !lsp_->finding(); }, 10'000)) std::fprintf(stderr, "lspanswered: no answer\n");
        } else if (verb == "lspdumpwait") {  // lspdumpwait:TEXT, what lspdump prints has TEXT in it ("starting": a server being started, there too), 10 s at most
            if (!settle_until([&] { return lsp().lsp_dump().find(arg) != std::string::npos; }, 10'000)) std::fprintf(stderr, "lspdumpwait: no \"%s\" in %s\n", arg.c_str(), lsp().lsp_dump().c_str());
        } else if (verb == "lspdump") {
            std::fprintf(stderr, "%s\n", lsp().lsp_dump().c_str());
        } else if (verb == "hoverdump") {  // the hover box: its rows and where it is down the window (after a frame); hoverdump:text, what its rows say
            std::fprintf(stderr, "%s\n", lsp().hover_dump(arg == "text").c_str());
        } else if (verb == "hoverclick") {  // hoverclick:ROW, a click on that row (from 1) of the hover box
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.clicks = 1;
            if (lsp().hover_row(std::atoi(arg.c_str()) - 1, &e.button.x, &e.button.y)) handle(e);
            else std::fprintf(stderr, "hoverclick: no row %s\n", arg.c_str());
        } else if (verb == "hoverwait") {  // until the bits of an HDL slice, or an array of a running Python, asked for by a hover, are said
            settle_until([&] { return !lsp().hover_waits(); }, 20'000);
        } else if (verb == "lsptext") {
            std::string t = pane_->doc->ed.buf.text(0, pane_->doc->ed.buf.size());
            for (size_t at = t.find('\n'); at != std::string::npos; at = t.find('\n', at + 3)) t.replace(at, 1, " / ");
            std::fprintf(stderr, "%s\n", t.c_str());
        } else if (verb == "lspextras") {
            std::fprintf(stderr, "%s\n", lsp().lsp_extras_dump(arg == "colours").c_str());
        } else if (verb == "lensclick") {  // lensclick:I, the I-th piece of the notes after the lines, clicked
            lsp().lens_run(static_cast<size_t>(std::atoll(arg.c_str())));
        } else if (verb == "tagsdump") {  // the stretches on show faded (code not needed) or struck through (deprecated), as LINE:COL-COL
            std::fprintf(stderr, "%s\n", lsp().tags_dump().c_str());
        } else if (verb == "sigdump") {  // the signature shown: its label with the argument being typed in [], which overload of how many; or none; sigdump:rows, its rows as last drawn
            std::fprintf(stderr, "%s\n", lsp().signature_dump(arg == "rows").c_str());
        } else if (verb == "compdump") {  // the completion list's rows: label and detail
            std::fprintf(stderr, "%s\n", lsp().completion_dump().c_str());
        } else if (verb == "compwait") {  // compwait:TEXT, the completion list has TEXT in it (10 s at most once the servers have nothing to do)
            if (!servers_bring([&] { return lsp().completion_dump().find(arg) != std::string::npos; }))
                std::fprintf(stderr, "compwait: no \"%s\" in %s\n", arg.c_str(), lsp().completion_dump().c_str());
        } else if (verb == "ecdump") {  // the file in front's .editorconfig properties, and where each came from
            std::fprintf(stderr, "%s\n", editorconfig().dump().c_str());
        } else if (verb == "cmakedump") {  // the active CMake configuration: its folder, build type and targets (kind, an executable's program)
            std::fprintf(stderr, "%s\n", cmake().dump(arg).c_str());
        } else if (verb == "bazelwait") {  // Bazel, asked how the workspace's files are compiled, waited for: where the database is
            settle_until([&] { return !bazel().busy(); }, 120'000);
            const std::string made = panel_root() ? bazel_db_made(*panel_root()) : std::string();
            std::fprintf(stderr, "%s\n", made.empty() ? "no database" : (made + "/compile_commands.json").c_str());
        } else if (verb == "projenvdump") {  // projenvdump:DIR, what the project DIR is in sets (waited for): NAME=value, " | " between
            std::fprintf(stderr, "%s\n", project_env_dump(arg).c_str());
        } else if (verb == "texdump") {  // texdump:PATH[,X,Y]...: the file read as data (texdata.hpp): format, size, range, NaN and Inf, the finite values' sum, and at each X,Y its values and the display transform's colour
            std::vector<std::string> parts;
            for (size_t i = 0; i <= arg.size();) {
                const size_t c = std::min(arg.find(',', i), arg.size());
                parts.push_back(arg.substr(i, c - i));
                i = c + 1;
            }
            std::string bytes, why;
            TextureData t;
            if (!fs_read(parts[0], &bytes, 512u << 20)) std::fprintf(stderr, "tex cannot read %s\n", parts[0].c_str());
            else if (!texture_read(parts[0], bytes, &t, &why)) std::fprintf(stderr, "tex not read: %s\n", why.c_str());
            else {
                double sum = 0;
                for (const float v : t.px)
                    if (std::isfinite(v)) sum += static_cast<double>(v);
                std::fprintf(stderr, "tex %s %dx%dx%d lo %.9g hi %.9g nans %llu infs %llu sum %.17g\n", t.format.c_str(), t.w, t.h, t.channels, static_cast<double>(t.lo),
                             static_cast<double>(t.hi), static_cast<unsigned long long>(t.nans), static_cast<unsigned long long>(t.infs), sum);
                for (size_t i = 1; i + 1 < parts.size(); i += 2) {
                    const int x = std::atoi(parts[i].c_str()), y = std::atoi(parts[i + 1].c_str());
                    std::vector<u8> rgba;
                    TextureView view;
                    view.srgb = !t.encoded;  // (a PNG's values: shown as they are)
                    texture_transform(t, view, x, y, 1, 1, 1, &rgba);
                    std::fprintf(stderr, "tex at %s  rgba %d,%d,%d,%d\n", texture_value(t, x, y).c_str(), rgba[0], rgba[1], rgba[2], rgba[3]);
                }
            }
        } else if (verb == "popupsdump") {  // how many boxes (completion, hover, signature, problems) the last frame drew
            std::fprintf(stderr, "popups %u\n", lsp().lsp_popups_open());
        } else if (verb == "cpuquiet") {  // cpuquiet:MS, the CPU time every thread took while the main one slept MS ms: "quiet" under a quarter of it
            const std::clock_t c0 = std::clock();
            const u64 t0 = now_ns();
            SDL_Delay(static_cast<Uint32>(std::atoi(arg.c_str())));
            const double cpu = static_cast<double>(std::clock() - c0) / CLOCKS_PER_SEC, wall = static_cast<double>(now_ns() - t0) * 1e-9;
            if (cpu < wall / 4) std::fprintf(stderr, "quiet\n");
            else std::fprintf(stderr, "busy (%.0f%%)\n", 100.0 * cpu / wall);
        } else if (verb == "snapwait") {  // the unsaved snapshots written: none due, the session writer idle (20 s at most)
            if (!settle_until([&] { return snap_settled(); }, 20'000)) std::fprintf(stderr, "snapwait: still to be written\n");
        } else if (verb == "lspgone") {  // lspgone:NAME, no server of that name running (20 s at most)
            auto running = [&] {
                const std::string d = lsp().lsp_dump();
                const std::string servers = d.substr(0, d.find(" | "));
                for (size_t at = 0; at <= servers.size();) {
                    size_t end = servers.find("; ", at);
                    if (end == std::string::npos) end = servers.size();
                    if (const std::string one = servers.substr(at, end - at); one == arg || one.starts_with(arg + " ")) return true;
                    at = end + 2;
                }
                return false;
            };
            if (!settle_until([&] { return !running(); }, 20'000)) std::fprintf(stderr, "lspgone: %s still running\n", arg.c_str());
        } else if (verb == "lspidle") {
            lsp_->set_idle_stop_ms(static_cast<u64>(std::atoll(arg.c_str())));
        } else if (verb == "panel") {  // let the file tree finish reading folders (10 s at most)
            settle_until([&] { return !panel_busy(); }, 10'000);
            sync_panel();
        } else if (verb == "rclick" || verb == "mclick") {  // (the right button, and the middle one)
            float x = 0, y = 0;
            if (!script_at(arg, &x, &y)) std::sscanf(arg.c_str(), "%f,%f", &x, &y);
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.button = verb == "mclick" ? SDL_BUTTON_MIDDLE : SDL_BUTTON_RIGHT;
            e.button.x = x;
            e.button.y = y;
            e.button.clicks = 1;
            handle(e);
        } else if (verb == "click" || verb == "drag" || verb == "mouse") {
            float x = 0, y = 0;
            int clicks = 1;
            if (script_at(arg, &x, &y)) std::sscanf(arg.c_str(), "@%*d,%*d,%d", &clicks);
            else std::sscanf(arg.c_str(), "%f,%f,%d", &x, &y, &clicks);
            // (",alt", ",cmd" (Ctrl off a Mac) or ",shift" at its end: with
            // that held, as long as the event takes.)
            const SDL_Keymod with = arg.ends_with(",alt") ? SDL_KMOD_ALT : arg.ends_with(",cmd") ? kPrimaryMod : arg.ends_with(",shift") ? SDL_KMOD_SHIFT : SDL_KMOD_NONE;
            const bool alt = with != SDL_KMOD_NONE;
            const SDL_Keymod held = SDL_GetModState();
            if (alt) SDL_SetModState(static_cast<SDL_Keymod>(held | with));
            if (verb == "click") {
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.button = SDL_BUTTON_LEFT;
                e.button.x = x;
                e.button.y = y;
                e.button.clicks = static_cast<Uint8>(clicks);
            } else {
                e.type = SDL_EVENT_MOUSE_MOTION;
                e.motion.x = x;
                e.motion.y = y;
                if (verb == "drag") e.motion.state = SDL_BUTTON_LMASK;  // (as a real drag says: the button is held)
            }
            handle(e);
            if (alt) SDL_SetModState(held);
            script_mouse_x = x;
            script_mouse_y = y;
        } else if (verb == "clickat") {  // clickat:LINE,COL[,CLICKS], a click on that character (from 1) of the split in front, wherever the frame puts it
            int line = 1, col = 1, clicks = 1;
            std::sscanf(arg.c_str(), "%d,%d,%d", &line, &col, &clicks);
            const Pane& pn = *pane_;
            const int cw = text_cw(), ch = text_ch();
            const float px = static_cast<float>(pn.text_x + pad_x_ + (col - 1) * cw + cw / 2) - static_cast<float>(pn.scroll_x);
            const float py = static_cast<float>(pn.text_y + (line - 1) * ch + ch / 2) - static_cast<float>(pn.scroll_y);
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.x = px / density_;
            e.button.y = py / density_;
            e.button.clicks = static_cast<Uint8>(clicks);
            handle(e);
            script_mouse_x = e.button.x;
            script_mouse_y = e.button.y;
        } else if (verb == "release") {  // (where the mouse last was, as a real one says; release:alt, release:cmd: with that held)
            const SDL_Keymod held = SDL_GetModState();
            SDL_SetModState(static_cast<SDL_Keymod>(held | (arg == "alt" ? SDL_KMOD_ALT : arg == "cmd" ? kPrimaryMod : SDL_KMOD_NONE)));
            e.type = SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.x = script_mouse_x;
            e.button.y = script_mouse_y;
            handle(e);
            SDL_SetModState(held);
        } else if (verb == "save") {
            save();
        } else if (verb == "open") {
            if (find_open_) find_close(false);  // (as a click elsewhere would: a box with the keyboard has nothing to do with it)
            open_path(arg.c_str());
        } else if (verb == "vim") {  // keys in Vim's notation, straight to Vim
            vim_attach();
            vim_->keys(pane_->doc->ed, arg);
            vim_after(Vim::kHandled);
        } else if (verb == "vimdump") {
            std::fprintf(stderr, "%s\n", modal().dump().c_str());
        } else if (verb == "vimline") {  // the bottom line as the last frame drew it: left | right
            std::fprintf(stderr, "%s\n", modal().line_dump().c_str());
        } else if (verb == "startdump") {
            std::fprintf(stderr, "%s\n", start_dump().c_str());
        } else if (verb == "statusdump") {
            std::fprintf(stderr, "%s\n", status_dump().c_str());
        } else if (verb == "statustimingdump") {  // the status bar with its measures of time too (a connection's latency), which statusdump leaves out
            std::fprintf(stderr, "%s\n", status_dump(true).c_str());
        } else if (verb == "latencywait") {  // each connection up knows its latency (10 s at most)
            auto known = [] {
                for (const std::shared_ptr<Remote>& r : Remote::all())
                    if (r->state() == Remote::kReady && r->latency_ms() < 0) return false;
                return true;
            };
            if (!settle_until(known, 10'000)) std::fprintf(stderr, "latencywait: not known\n");
        } else if (verb == "tokensdump") {  // once the colours are in: the grammar's language, and the kinds of token coloured
            settle_syntax();
            const Syntax& sx = pane_->doc->syntax;
            std::vector<std::string> kinds;
            for (const u8 s : sx.highlights().style)
                if (s && s < sx.style_names().size() && std::ranges::find(kinds, sx.style_names()[s]) == kinds.end()) kinds.push_back(sx.style_names()[s]);
            std::ranges::sort(kinds);
            std::string out = sx.active() ? sx.language() + " |" : "no colours";
            for (const std::string& k : kinds) out += " " + k;
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "workdir") {  // what choosing a folder in the side panel does
            panel_set_workdir(arg);
        } else if (verb == "folder") {  // a folder opened to work in, as the start screen's Recent opens one
            project_open(arg);
        } else if (verb == "quit") {  // what Cmd+Q does (the session is written when the run ends)
            request_quit();
        } else if (verb == "sessiondump") {
            std::fprintf(stderr, "%s\n", session_dump().c_str());
        } else if (verb == "gitnow") {  // git:, with git not waited for
            const size_t c2 = arg.find(':');
            git().command(arg.substr(0, c2), c2 == std::string::npos ? std::string() : arg.substr(c2 + 1));
        } else if (verb == "git" || verb == "gitwait" || verb == "gitdump") {
            // git:ACTION[:ARGUMENT] does what the Git tab would do, by name.
            // Around it, and for gitwait and gitdump, git is waited for (20 s
            // at most): until what was asked for is done, the status has
            // been read again, and the changed lines and the blame of the
            // files on show are in.
            auto settle = [&] {
                git().follow();
                // (Idle twice in a row, a frame between: a frame may ask for more.)
                int quiet = 0;
                settle_until(
                    [&] {
                        if (!Remote::asks().empty()) {  // (git asks, through the askpass: the script answers it, askwait, unless the keychain does)
                            remote().sync();
                            return find_ask_id() != 0;
                        }
                        if (!git_->idle() || git().due() || git().scanning()) return quiet = 0, false;
                        frame();
                        git().sync();
                        quiet = git_->idle() && !git().due() && !git().scanning() ? quiet + 1 : 0;
                        return quiet >= 2;
                    },
                    20'000);
            };
            settle();
            if (verb == "git") {
                const size_t c2 = arg.find(':');
                git().command(arg.substr(0, c2), c2 == std::string::npos ? std::string() : arg.substr(c2 + 1));
                settle();
            }
            if (verb == "gitdump") std::fprintf(stderr, "%s%s\n", arg.empty() ? "" : (arg + ": ").c_str(), git().dump().c_str());
        } else if (verb == "menudump") {  // a menu of the menu bar (macOS): its items and their keys, " | " between (Menu/Submenu a submenu; a submenu's own item ends " >")
#if defined(__APPLE__)
            char* text = blit_mac_menu_text(arg.c_str());
            std::string out = text ? text : "";
            std::free(text);
            for (size_t i = 0; (i = out.find('\n', i)) != std::string::npos;) out.replace(i, 1, i + 1 == out.size() ? "" : " | ");
            for (size_t i = 0; (i = out.find('\t', i)) != std::string::npos;) out.replace(i, 1, " ");
            std::fprintf(stderr, "%s: %s\n", arg.c_str(), out.empty() ? "none" : out.c_str());
#else
            std::fprintf(stderr, "%s: none\n", arg.c_str());
#endif
        } else if (verb == "menu") {  // menu:Menu/Item: the item clicked (macOS), as a click would run it (Menu/Submenu/Item one in a submenu)
#if defined(__APPLE__)
            const size_t slash = arg.rfind('/');  // (menu:Code/C and C++/Item: a submenu's)
            if (slash == std::string::npos || !blit_mac_menu_press(arg.substr(0, slash).c_str(), arg.substr(slash + 1).c_str()))
                std::fprintf(stderr, "no menu item %s\n", arg.c_str());
            menu_take();  // (now, as the wake the click posted would)
            frame();
#endif
        } else if (verb == "gitgraph") {  // History as the Git tab draws it: lanes, what points at each commit, its subject
            std::fprintf(stderr, "%s\n", git().graph_dump().c_str());
        } else if (verb == "remotequeuedump") {  // the files whose saves wait for their machine to be back
            std::fprintf(stderr, "%s\n", remote().queue_dump().c_str());
        } else if (verb == "hostcolorsdump") {  // each machine the tabs are on, with its colour (remote.host_colors)
            std::fprintf(stderr, "%s\n", remote().host_colors_dump().c_str());
        } else if (verb == "rebasedump") {  // the rebase tab in front: each commit's action and subject
            std::fprintf(stderr, "%s\n", git().rebase_dump().c_str());
        } else if (verb == "gitlinenote") {  // what git says after a line of the text in front, as last drawn: a hunk's keys, who changed the line
            std::fprintf(stderr, "%s\n", git().line_note_dump().c_str());
        } else if (verb == "mergedump") {  // the merge tab in front: its changes, what is taken of each conflict, and how many are open
            std::fprintf(stderr, "%s\n", git().merge_dump().c_str());
        } else if (verb == "gitview") {
            std::fprintf(stderr, "%s%s\n", arg.empty() ? "" : (arg + ": ").c_str(), git().view_dump().c_str());
        } else if (verb == "codecolours") {  // a diff or a merge tab's code colours: its styles' names, and the lines its gutter marks added (+) and taken away (-)
            settle_until([&] { return git().colouring_idle(); }, 10'000);
            frame();
            git().sync();
            const Doc& d = *pane_->doc;
            std::string out = d.code_styles.empty() ? std::string("no code colours") : "code colours:";
            for (const std::string& n : d.code_styles) out += " " + n;
            if (!d.line_signs.empty()) {
                out += " | bars";
                for (size_t l = 0; l < d.line_signs.size(); ++l)
                    if (d.line_signs[l]) out += " " + std::to_string(l + 1) + (d.line_signs[l] == 1 ? "+" : "-");
            }
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "gitfield") {
            std::fprintf(stderr, "%s\n", git().field_dump().c_str());
        } else if (verb == "gitnote") {  // the Git tab's note's rows, as drawn; then Enter on it (all git said, where it said more)
            std::fprintf(stderr, "%s\n", git().note_dump().c_str());
        } else if (verb == "gitbefore") {
            std::fprintf(stderr, "%s\n", git().before_dump().c_str());
        } else if (verb == "gutterclick" || verb == "breakclick" || verb == "bugclick" || verb == "offerclick") {  // (where the gutter last drew that line's mark: its last cell; or its first; or the second, a test's debug button; N,alt: with Alt held)
            const double ch = text_ch(), cw = text_cw();
            double py = pane_->text_y + (std::atof(arg.c_str()) - 1) * ch - pane_->scroll_y + ch / 2,
                   px = verb == "breakclick" ? pane_->x0 + cw / 2 : verb == "bugclick" ? pane_->x0 + cw * 3 / 2 : pane_->text_x - cw / 2;
            if (verb == "offerclick" && !git().offer_row(std::atoi(arg.c_str()), &px, &py)) std::fprintf(stderr, "offerclick: nothing is offered\n");
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.x = static_cast<float>(px / density_);
            e.button.y = static_cast<float>(py / density_);
            e.button.clicks = 1;
            const SDL_Keymod held = SDL_GetModState();
            if (arg.ends_with(",alt")) SDL_SetModState(static_cast<SDL_Keymod>(held | SDL_KMOD_ALT));
            handle(e);
            SDL_SetModState(held);
            SDL_Event up{};
            up.type = SDL_EVENT_MOUSE_BUTTON_UP;
            up.button.button = SDL_BUTTON_LEFT;
            handle(up);
        } else if (verb == "gutterdump") {  // the rows of the line numbers in front: each one's number and change mark (and its time in brackets, where a profile timed lines)
            std::fprintf(stderr, "%s\n", gutter_dump().c_str());
        } else if (verb == "seldump") {  // what is selected (Vim's Visual mode, or the editor's), its lines joined by " / "
            const Editor& ed = pane_->doc->ed;
            u64 lo = 0, hi = 0;
            if (!vim_selection(&lo, &hi)) lo = ed.sel_min(), hi = ed.sel_max();
            std::string t = ed.buf.text(lo, std::min<u64>(hi - lo, 4000));
            for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos;) t.replace(at, 1, " / ");
            std::fprintf(stderr, "%s\n", hi > lo ? ("[" + t + "]").c_str() : "none");
        } else if (verb == "rulerdump") {  // the marks along the split in front's scroll bar
            std::fprintf(stderr, "%s\n", ruler_dump().c_str());
        } else if (verb == "folddump") {  // what is folded in the file in front, and the lines its first rows show
            std::fprintf(stderr, "%s\n", fold_dump().c_str());
        } else if (verb == "stickydump") {  // the lines sticky scroll pins in the split in front
            std::fprintf(stderr, "%s\n", sticky_dump().c_str());
        } else if (verb == "tabsdump") {  // what the tabs of the split in front say
            std::fprintf(stderr, "%s\n", tabs_dump().c_str());
        } else if (verb == "crumbsdump") {  // the breadcrumbs of the split in front
            std::fprintf(stderr, "%s\n", crumbs_dump().c_str());
        } else if (verb == "crumbsclick") {  // crumbsclick:N, a click on the N-th of them (from 0)
            crumbs_click(static_cast<size_t>(std::atoi(arg.c_str())));
        } else if (verb == "wordsdump") {  // the pairs of words the syntax tree found (SystemVerilog's begin and end), each line:col to line:col
            settle_syntax();
            const Editor& ed = pane_->doc->ed;
            std::string out;
            auto at = [&](u64 o) { const u64 l = ed.buf.line_of(o); return std::to_string(l + 1) + ":" + std::to_string(o - ed.buf.line_start(l) + 1); };
            for (const SyntaxWords& w : pane_->doc->syntax.structure().words) out += (out.empty() ? "" : " ") + at(w.open) + "-" + at(w.close);
            std::fprintf(stderr, "words %s\n", out.empty() ? "none" : out.c_str());
        } else if (verb == "sqldump") {  // the .sql file in front: its database, that one's tables, each mistake found (20 s at most)
            std::fprintf(stderr, "%s\n", sql().dump().c_str());
        } else if (verb == "netdump") {  // the answer's tab of the .http file in front; netdump:TEXT, once TEXT is in it (15 s at most); netdump:?, once a secret is asked for
            std::fprintf(stderr, "%s\n", requests().dump(arg).c_str());
        } else if (verb == "checkcodedump") {  // the MATLAB file in front: what its checker says, once it has (20 s at most)
            std::fprintf(stderr, "%s\n", matlab_code().dump().c_str());
        } else if (verb == "syncdump") {  // the signatures of the file in front that do not match their other side
            std::fprintf(stderr, "%s\n", signatures().dump().c_str());
        } else if (verb == "calcdump") {  // the answers of the page of calculations in front, LINE: ANSWER (LINE! what is wrong)
            std::fprintf(stderr, "%s\n", scratchpad().dump().c_str());
        } else if (verb == "colours") {  // the colours on show as they are underlined; colours:picker, what the picker shows; colours:places, where its parts are
            std::fprintf(stderr, "%s\n", arg == "picker" ? colours().dump().c_str() : arg == "places" ? colours().places().c_str() : colours().swatches().c_str());
        } else if (verb == "exitsdump") {  // the exits of the function at the cursor, as they are lit
            std::fprintf(stderr, "%s\n", exits().dump().c_str());
        } else if (verb == "shapedump") {  // the brackets on show by depth, and the pair at the cursor
            std::fprintf(stderr, "%s\n", shape_dump().c_str());
        } else if (verb == "crashnow") {  // crashnow:segv|abort|throw|overflow: blit crashes here, as asked (the crash reports' tests)
            std::fflush(stderr);
            crash_now(arg);
        } else if (verb == "usesdump") {  // the uses of the symbol at the cursor, as they are marked
            std::fprintf(stderr, "%s\n", lsp().lsp_uses_dump().c_str());
        } else if (verb == "emojidump") {
            // The colour emoji the last frame drew as pictures: how many, and
            // the cells each covers ("t" in the text, "b" in a box).
            std::string out = "emoji " + std::to_string(gpu_->emoji_drawn().size()) + ":";
            for (const PictureDraw& pd : gpu_->emoji_drawn())
                out += " " + std::to_string(static_cast<int>(std::lround((pd.rect[2] - pd.rect[0]) / font_->cell_w()))) + (pd.after ? "b" : "t");
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "rowsdump") {  // rowsdump:N, the first N rows of the split in front as drawn (ASCII; # anything else)
            gpu_->keep_view(static_cast<int>(pane_->view));
            settle_syntax();
            frame();
            gpu_->keep_view(-1);
            u32 cols = 0;
            const std::vector<u32>& cells = gpu_->kept_cells(&cols);
            std::string out = "rows";
            for (size_t r = 0; cols && r < cells.size() / cols && r < static_cast<size_t>(std::max(1, std::atoi(arg.c_str()))); ++r) {
                std::string row;
                for (u32 c = 0; c < cols; ++c) {
                    const u32 slot = cells[r * cols + c] & 0x1FFF;
                    row += slot == 0 ? ' ' : slot < Font::kFaces * 128 ? static_cast<char>(slot & 127) : '#';
                }
                while (!row.empty() && row.back() == ' ') row.pop_back();
                out += " |" + row;
            }
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "linemarks") {  // what a frame draws over the lines of the split in front: underlines, notes, how many boxes are open, signs
            settle_syntax();
            std::fprintf(stderr, "%s\n", line_marks_dump().c_str());
        } else if (verb == "views") {
            // Each split's view of the file in front, on one line, in the
            // order the splits were made: its name and document (the same
            // number: the same text), the split's own cursor (line:column
            // from 0) and that line's text; "<" marks the one with the keyboard.
            std::string out = "views:";
            for (const std::unique_ptr<Pane>& p : panes_) {
                if (!p->doc) continue;
                const Doc& d = *p->doc;
                const u64 cur = std::min(caret_in(*p, d).cursor, d.ed.buf.size());
                const u64 line = d.ed.buf.line_of(cur), start = d.ed.buf.line_start(line);
                const size_t slash = d.ed.path.find_last_of('/');
                const std::string name = d.ed.path.empty() ? "untitled" : d.ed.path.substr(slash == std::string::npos ? 0 : slash + 1);
                char head[96];
                std::snprintf(head, sizeof head, " [%s#%llu %llu:%llu ", name.c_str(), static_cast<unsigned long long>(d.id), static_cast<unsigned long long>(line),
                              static_cast<unsigned long long>(cur - start));
                out += head + d.ed.buf.text(start, d.ed.line_end(line) - start) + "]" + (p.get() == pane_ ? "<" : "");
            }
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "splitsizes") {  // each split on show, its size in the window's cells: "a.txt 60x20"; and the layout's steps
            place_panes(px_w_, px_h_);
            std::string out;
            for (const std::unique_ptr<Pane>& p : panes_) {
                if (!p->doc || put_away(*p) || p->win != drive_window_) continue;
                char cells[48];
                std::snprintf(cells, sizeof cells, " %.0fx%.0f", static_cast<double>(p->x1 - p->x0) / font_->cell_w(), static_cast<double>(p->y1 - p->y0) / font_->cell_h());
                out += (out.empty() ? "" : ", ") + (p->doc->ed.path.empty() ? std::string("untitled") : p->doc->ed.path.substr(p->doc->ed.path.find_last_of('/') + 1)) + cells;
            }
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "layoutsteps") {  // how many layout changes there are to undo, and to redo
            layout_tick();
            const auto [undos, redos] = layout_steps();
            std::fprintf(stderr, "undo %zu, redo %zu\n", undos, redos);
        } else if (verb == "pulsedump") {  // the last jump's pulse: how many so far, its line, how much of it is left
            std::fprintf(stderr, "%s\n", jump_pulse_dump().c_str());
        } else if (verb == "dump") {
            // How the window is split, on one line: a split is its tabs in
            // brackets, the one in front starred and the split with the
            // keyboard marked ">"; H(..|..) is two side by side, V(../..)
            // one above the other.
            auto show = [&](auto&& self, const SplitNode* n) -> std::string {
                if (!n) return "?";
                if (n->pane) {
                    std::string out = n->pane == pane_ ? ">[" : "[";
                    for (const std::shared_ptr<Doc>& d : n->pane->docs) {
                        const std::string& path = d->ed.path;
                        if (out.back() != '[') out += ' ';
                        out += !d->title.empty() ? d->title : path.empty() ? "untitled" : path.substr(path.find_last_of('/') + 1);
                        if (d.get() == n->pane->doc) out += '*';
                    }
                    // (and the line at the top of its view, when that is not the first)
                    const long top = std::lround(n->pane->target_y / pane_font(*n->pane).cell_h()) + 1;
                    // (and a size locked, "=w", "=h" or both; and "!" for the split maximized)
                    const SplitLock& lock = n->pane->lock;
                    const std::string kept = lock.any() ? std::string("=") + (lock.cols > 0 ? "w" : "") + (lock.rows > 0 ? "h" : "") : std::string();
                    return out + (top > 1 ? "]@" + std::to_string(top) : "]") + kept + (maximized_in(n->pane->win) == n->pane ? "!" : "");
                }
                char share[16];
                std::snprintf(share, sizeof share, ")%.2f", static_cast<double>(n->share));
                return std::string(n->side_by_side ? "H(" : "V(") + self(self, n->a.get()) + (n->side_by_side ? " | " : " / ") +
                       self(self, n->b.get()) + share;
            };
            std::fprintf(stderr, "%s%s\n", arg.empty() ? "" : (arg + ": ").c_str(), show(show, tree_of_window(drive_window_).get()).c_str());
        } else if (verb == "title") {  // what the window's title would be
            std::fprintf(stderr, "%s\n", window_title().c_str());
        } else if (verb == "statusclick") {  // statusclick:TEXT, a click on the part of the status bar that starts with it
            if (!status_click(arg)) std::fprintf(stderr, "statusclick: no \"%s\"\n", arg.c_str());
        } else if (verb == "jumpdump") {  // the places Ctrl+- goes back through, file:line, ">" at the one walked back to (at the end: none)
            std::fprintf(stderr, "%s\n", jump_dump().c_str());
        } else if (verb == "pan" || verb == "step") {
            // A touchpad stroke of so many wheel units (the view follows it
            // exactly and may be pulled past an end), or so many
            // milliseconds of the view easing back. Neither is settled
            // afterwards: what they leave is what the next event sees.
            if (verb == "pan") {
                float dx = 0, dy = 0;
                std::sscanf(arg.c_str(), "%f,%f", &dx, &dy);
                e.type = SDL_EVENT_MOUSE_WHEEL;
                e.wheel.x = dx + 0.001f;  // a fraction: this is no wheel notch
                e.wheel.y = dy + 0.001f;
                handle(e);
            } else {
                step_scroll(std::atof(arg.c_str()) * 1e-3);
                step_fx(std::atof(arg.c_str()) * 1e-3);
            }
            continue;
        } else if (verb == "find") {  // the box that finds things, for a purpose that has no key of its own
            find_open(arg == "folder" ? kFindFolder : arg == "save" ? kFindSave : arg == "open" ? kFindOpen : arg == "text" ? kFindText : kFindNames);
        } else if (verb == "remotewait") {  // files on their way from other machines are here (or have failed)
            settle_until(
                [&] {
                    if (!Remote::asks().empty()) {  // (ssh has a question: in the box for the script to answer, or answered here from the keychain, and the wait goes on)
                        remote().sync();
                        return find_ask_id() != 0 || !remote_busy();
                    }
                    bool loading = false;
                    for (const std::unique_ptr<Pane>& p : panes_)
                        for (const std::shared_ptr<Doc>& d : p->docs) loading |= d->loading;
                    bool connecting = false;
                    for (const std::shared_ptr<Remote>& r : Remote::all()) connecting |= r->state() == Remote::kConnecting;
                    return !loading && !connecting && !remote_busy();
                },
                60'000);
            remote().sync();
        } else if (verb == "askwait") {  // askwait[:MS], a program's (or ssh's) question in the box (20 s at most), else "askwait: none"
            remote().sync();
            if (!settle_until(
                    [&] {
                        if (!Remote::asks().empty()) remote().sync();
                        return find_ask_id() != 0;
                    },
                    arg.empty() ? 20'000 : static_cast<u64>(std::atoll(arg.c_str()))))
                std::fprintf(stderr, "askwait: none\n");
        } else if (verb == "askgone") {  // askgone[:MS], the question's box closed by itself (it was given up, or its program went): 20 s at most
            if (!settle_until([&] { return find_ask_id() == 0; }, arg.empty() ? 20'000 : static_cast<u64>(std::atoll(arg.c_str()))))
                std::fprintf(stderr, "askgone: still asking\n");
        } else if (verb == "profiledisplay") {  // profiledisplay:NAME, the focused window taken to be on a display of that name (the theme and font profiles asked again)
            profile_display_fake_ = arg;
            profile_display_faked_ = true;
            profiles_check();
        } else if (verb == "profileclock") {  // profileclock:D HH:MM, the local time taken to be that (D 0 Sunday .. 6 Saturday; the profiles asked again)
            const int m = arg.size() > 2 ? clock_parse(arg.substr(2)) : -1;
            if (m < 0 || arg[0] < '0' || arg[0] > '6') std::fprintf(stderr, "profileclock: D HH:MM\n");
            else profile_clock_fake_ = (arg[0] - '0') * 1440 + m % 1440, profiles_check();
        } else if (verb == "focus") {  // the window brought to the front (what that does, as the event does it)
            SDL_Event ev{};
            ev.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
            handle_event(ev);
        } else if (verb == "remoteback") {  // remoteback[:MS], every connection up again, made again by itself (30 s at most, or MS where how soon is what is tested)
            auto all = [] {
                for (const std::shared_ptr<Remote>& r : Remote::all())
                    if (r->state() != Remote::kReady) return false;
                return true;
            };
            if (!settle_until(all, arg.empty() ? 30'000 : static_cast<u64>(std::atoll(arg.c_str())))) std::fprintf(stderr, "remoteback: not back\n");
            remote().sync();
        } else if (verb == "remoteworking") {  // a program an agent there keeps is working (a job in front of a terminal's shell), as quitting would count it (10 s at most)
            auto working = [] {
                for (const std::shared_ptr<Remote>& r : Remote::all())
                    if (r->working() > 0) return true;
                return false;
            };
            if (!settle_until(working, 10'000)) std::fprintf(stderr, "remoteworking: nothing working there\n");
        } else if (verb == "remotelost") {  // a connection has been seen to go (10 s at most): what it went with is told
            // (Watched, not waited for with the main loop: the loop would ask
            // for the connection again as it saw it gone.)
            const u64 until = now_ns() + 10'000'000'000ull;
            for (bool lost = false; !lost && now_ns() < until; SDL_Delay(2))
                for (const std::shared_ptr<Remote>& r : Remote::all()) lost |= r->state() == Remote::kFailed;
            remote().sync();
        } else if (verb == "clock") {
            clock_ns = now_ns();
            notebooks().spent_ns = 0;
        } else if (verb == "lap") {  // (for measuring: not for tests, whose output must not change from run to run)
            const u64 now = now_ns();
            std::fprintf(stderr, "%s %.3f ms\n", arg.c_str(), static_cast<double>(now - clock_ns) / 1e6);
            clock_ns = now;
        } else if (verb == "within") {  // (the time the main thread took, since clock: what waits for the network does not count against it)
            const u64 ms = (now_ns() - clock_ns) / 1'000'000, most = static_cast<u64>(std::atoll(arg.c_str()));
            if (ms <= most * drive_slowdown()) std::fprintf(stderr, "within %llu ms\n", static_cast<unsigned long long>(most));
            else std::fprintf(stderr, "took %llu ms (over %llu)\n", static_cast<unsigned long long>(ms), static_cast<unsigned long long>(most));
        } else if (verb == "alive") {
            std::fprintf(stderr, "%s\n", running_ ? "running" : "quitting");
        } else if (verb == "settingsdump") {
            std::fprintf(stderr, "%s\n", settings_dump().c_str());
        } else if (verb == "settingsopen") {  // settingsopen:KEY, the cursor on that setting's line
            settings_open();
            const Doc& d = *pane_->doc;
            for (u64 l = 0; !arg.empty() && d.settings && l < d.ed.buf.line_count(); ++l) {
                const u64 a = d.ed.buf.line_start(l);
                if (d.ed.buf.text(a, std::min<u64>(d.ed.line_end(l) - a, 200)).starts_with("  " + arg + " ")) {
                    pane_->doc->ed.move_to(a, false);
                    break;
                }
            }
        } else if (verb == "panelopen") {  // panelopen:PATH, Enter on that row of the Files tab (from its folder)
            if (const std::string* root = panel_root()) panel_activate(*root + "/" + arg);
            settle_until([&] { return !panel_busy(); }, 10'000);
            sync_panel();
        } else if (verb == "archivewait") {  // what was asked of an archive (a file taken out, all of it extracted) is done (20 s at most)
            if (!settle_until([&] { return !archives().busy(); }, 20'000)) std::fprintf(stderr, "archivewait: still under way\n");
            settle_until([&] { return !panel_busy(); }, 10'000);
            sync_panel();
        } else if (verb == "extract") {  // extract:PATH (from the folder), "Extract to…" on its row: the box it opens
            if (const std::string* root = panel_root()) archives().extract_to(*root + "/" + arg);
        } else if (verb == "extractto") {  // extractto:PATH|FOLDER, and that folder chosen (FOLDER as given: a path, or ssh://)
            const size_t bar = arg.find('|');
            const std::string* root = panel_root();
            if (root && bar != std::string::npos) {
                std::string file, inner;
                const std::string p = *root + "/" + arg.substr(0, bar);
                if (!archive_split(p, &file, &inner)) file = p;
                archives().extract_run(file, inner, arg.substr(bar + 1));
            }
        } else if (verb == "worksetdump") {  // the branch's working set: its files, the latest first, and the places in each
            std::fprintf(stderr, "%s\n", workset().dump().c_str());
        } else if (verb == "treedump") {
            std::fprintf(stderr, "%s\n", tree_dump().c_str());
        } else if (verb == "treemarks") {  // the marks on the tree's rows (Git, problems, ignored), as last drawn
            std::fprintf(stderr, "%s\n", tree_marks_dump().c_str());
        } else if (verb == "watchheld") {  // watchheld:COMMAND, a shell command run while what is heard of the disk is held back
            if (watch_) watch_->held([&] {
                ProcessSpec sh;
                sh.argv = {"/bin/sh", "-c", arg};
                sh.out = sh.err = Stdio::kInherit;
                (void)process_run(sh, nullptr, 0);  // (a test's: what it did is looked at after)
            });
        } else if (verb == "remotelog") {  // each host's connection log, its times taken out
            std::string t = remote().log_text();
            for (size_t at = 0; (at = t.find("  ", at)) != std::string::npos;) {
                if (at + 16 <= t.size() && t[at + 4] == ':' && t[at + 7] == ':' && t[at + 10] == '.') t.erase(at + 2, 14);
                at += 2;
            }
            std::fprintf(stderr, "%s", t.c_str());
        } else if (verb == "watchhow") {  // how the working folder is watched when it is on another machine
            std::fprintf(stderr, "watch: %s\n", rwatch_ ? rwatch_->how().c_str() : "");
        } else if (verb == "watchwait") {  // something changed on disk: heard (10 s at most), settled and looked at (the tree read again, the open files looked at)
            const u64 seen = watch_events_;
            if (!settle_until([&] { return watch_events_ != seen; }, 10'000)) std::fprintf(stderr, "watchwait: nothing heard\n");
            settle_until([&] { return !watch_due_ns_; }, 10'000);  // (the loop's watch_tick, once it is due)
            settle_until([&] { return !panel_busy(); }, 10'000);
            sync_panel();
        } else if (verb == "ranwait") {  // what ran on another machine has ended: the tree, the open files and git there asked again (not waited for)
            // (Looked at again already, while an earlier verb let the loop
            // run on a slow machine, counts as ended.)
            if (!ran_due_ns_ && ran_looks_ == ran_looks_seen_) std::fprintf(stderr, "ranwait: nothing ended there\n");
            settle_until([&] { return !ran_due_ns_; }, 10'000);  // (the loop's watch_tick, once it is due)
            ran_looks_seen_ = ran_looks_;
        } else if (verb == "filewait") {  // filewait:PATH|TEXT, until the file PATH has TEXT in it (a fake program's log: what it has got to), the loop run (20 s at most)
            const size_t bar = arg.find('|');
            const std::string path = arg.substr(0, bar), want = bar == std::string::npos ? std::string() : arg.substr(bar + 1);
            std::string text;
            settle_until([&] { return fs_read(path, &text) && text.find(want) != std::string::npos; }, 20'000);
            if (text.find(want) == std::string::npos) std::fprintf(stderr, "filewait: %s has no %s\n", path.c_str(), want.c_str());
        } else if (verb == "gpuwait") {  // the status bar's GPU word looked for (a frame drawn first), its answer come (10 s at most)
            frame();
            settle_until([&] { return !gpu_dumps().asking(); }, 10'000);
        } else if (verb == "treewait") {
            settle_until([&] { return !panel_busy(); }, 20'000);
            sync_panel();
        } else if (verb == "gitbusy") {
            // (Watched, not waited for with the main loop: what is caught is
            // git under way, which the loop would let it finish.)
            const u64 until = now_ns() + 20'000'000'000ull;
            while (!git_->working_on(pane_->doc->id) && now_ns() < until) SDL_Delay(1);
            if (!git_->working_on(pane_->doc->id)) std::fprintf(stderr, "gitbusy: git is not running for it\n");
        } else if (verb == "remotestream") {
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(full_path(pane_->doc->ed.path), &there, kRemoteWaitMs);
            RemoteProc p;
            std::string err;
            if (!r || !r->spawn({"/bin/sh", "-c", "head -c \"$1\" /dev/zero", "sh", arg}, "/", {}, &p, &err)) {
                std::fprintf(stderr, "remotestream: %s\n", r ? err.c_str() : remote_error(pane_->doc->ed.path).c_str());
            } else {
                ::close(p.in);
                SDL_Delay(1000);  // (nobody reads it meanwhile)
                u64 got = 0;
                char buf[65536];
                for (ssize_t k; (k = ::read(p.out, buf, sizeof buf)) != 0;) {
                    if (k > 0) got += static_cast<u64>(k);
                    else if (errno != EINTR) break;
                }
                ::close(p.out);
                if (p.err >= 0) ::close(p.err);
                const int code = r->wait(p.id, 10'000);
                const u64 held = r->held_most();
                // (What was on its way when the agent was told to stop still
                // comes, more of it on a busy machine. One that is not told,
                // or does not stop, gets to 16 MB: remote.cpp's kHoldHard.)
                const std::string how = held < (16u << 20) ? "held a few MB at most" : "held " + std::to_string(held >> 20) + " MB";
                std::fprintf(stderr, "streamed %llu bytes (exit %d), %s\n", static_cast<unsigned long long>(got), code, how.c_str());
            }
        } else if (verb == "remotefeed") {  // remotefeed:N, N bytes written to a program there that takes none for a second
            std::string there;
            const std::shared_ptr<Remote> r = remote_for(full_path(pane_->doc->ed.path), &there, kRemoteWaitMs);
            RemoteProc p;
            std::string err;
            if (!r || !r->spawn({"/bin/sh", "-c", "sleep 1; wc -c"}, "/", {}, &p, &err)) {
                std::fprintf(stderr, "remotefeed: %s\n", r ? err.c_str() : remote_error(pane_->doc->ed.path).c_str());
            } else {
                const u64 want = std::strtoull(arg.c_str(), nullptr, 10);
                std::atomic<u64> fed{0};
                std::thread feeder = thread_start([&] {
                    std::string chunk(65536, 'x');
                    while (fed < want) {
                        const ssize_t k = ::write(p.in, chunk.data(), static_cast<size_t>(std::min<u64>(chunk.size(), want - fed)));
                        if (k > 0) fed += static_cast<u64>(k);
                        else if (errno != EINTR) break;
                    }
                    ::close(p.in);
                });
                SDL_Delay(700);  // (it takes none meanwhile: what it was fed waits, here or there)
                const u64 early = fed;
                feeder.join();
                std::string out;
                char buf[4096];
                for (ssize_t k; (k = ::read(p.out, buf, sizeof buf)) != 0;) {
                    if (k > 0) out.append(buf, static_cast<size_t>(k));
                    else if (errno != EINTR) break;
                }
                ::close(p.out);
                if (p.err >= 0) ::close(p.err);
                const int code = r->wait(p.id, 10'000);
                const std::string how = early <= (12u << 20) ? "a few MB taken before it read" : std::to_string(early >> 20) + " MB taken before it read";
                std::fprintf(stderr, "fed %llu bytes, it read %llu (exit %d), %s\n", static_cast<unsigned long long>(fed.load()), std::strtoull(out.c_str(), nullptr, 10), code,
                             how.c_str());
            }
        } else if (verb == "prof") {  // prof:what=value (program, args, input, cwd, dwarf, annotate, kind: time, memory, waiting, allocations, gputrace, gpusamples, gpucounters)
            const size_t eq = arg.find('=');
            profiling().prof_set(arg.substr(0, eq), eq == std::string::npos ? std::string() : arg.substr(eq + 1));
        } else if (verb == "profpanel") {  // the side panel's Profile tab
            if (!panel_px()) panel_toggle();
            panel_show_profile();
        } else if (verb == "missing") {  // missing:KEY[@HOST], a feature found KEY not installed there (as not_installed says it)
            const size_t at = arg.find('@');
            not_installed(arg.substr(0, at), at == std::string::npos ? std::string() : arg.substr(at + 1));
            installs().sync();
        } else if (verb == "install") {  // install:KEY[@HOST], as its offer's Install was clicked; then installwait
            const size_t at = arg.find('@');
            installs().offer(arg.substr(0, at), at == std::string::npos ? std::string() : arg.substr(at + 1));
        } else if (verb == "installwait") {  // what install asked of the machine, or ran there, has come back (60 s at most)
            if (!settle_until([&] { return installs().idle(); }, 60'000)) std::fprintf(stderr, "installwait: still at it\n");
        } else if (verb == "comparewait") {  // "Compare with a workload…": its listing, or rocprof-compute's comparison, come back and taken (60 s at most)
            if (!settle_until([&] { return tables().compare_idle(); }, 60'000)) std::fprintf(stderr, "comparewait: still at it\n");
        } else if (verb == "hdlpath") {  // hdlpath:PATH, a hierarchical name gone to as a wave's gd goes (the HDL path map)
            hdl().hdl_go_path(arg);
        } else if (verb == "hdlvalues") {  // the values at the wave cursor after the lines of the file in front, as last drawn
            std::fprintf(stderr, "%s\n", hdl().hdl_wave_marks_dump().c_str());
        } else if (verb == "signalnotes") {  // each signal's width and clock domain after the lines of the file in front, as last drawn (once the design is read)
            settle_until([&] { return !hdl().cdc_busy() && hdl().cdc_wait_ms() < 0; }, 20'000);
            frame();
            std::fprintf(stderr, "%s\n", hdl().cdc_marks_dump().c_str());
        } else if (verb == "schematicwait") {  // the schematic in front: its netlist made and its picture painted (60 s at most)
            if (!settle_until([&] { return hdl().schematic_idle(); }, 60'000)) std::fprintf(stderr, "schematicwait: still at it\n");
        } else if (verb == "schematicclick") {  // schematicclick:NAME, a click on that node of the schematic in front, where it is drawn
            float x = 0, y = 0;
            if (!hdl().schematic_node_at(arg, &x, &y)) {
                std::fprintf(stderr, "schematicclick: no node %s on show\n", arg.c_str());
            } else {
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.button = SDL_BUTTON_LEFT;
                e.button.x = x, e.button.y = y, e.button.clicks = 1;
                handle(e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                handle(e);
            }
        } else if (verb == "schematicdump") {  // the schematic in front: its nodes, wires and stubs, what is lit
            std::fprintf(stderr, "%s\n", hdl().schematic_dump().c_str());
        } else if (verb == "installplan") {  // installplan:KEY[@HOST], the way to install it there: where from, then each step
            const size_t at = arg.find('@');
            std::fprintf(stderr, "%s\n", installs().plan_dump(arg.substr(0, at), at == std::string::npos ? std::string() : arg.substr(at + 1)).c_str());
        } else if (verb == "installdump") {  // what has been offered, each one's state
            std::fprintf(stderr, "%s\n", installs().dump().c_str());
        } else if (verb == "memdump") {  // this process's memory, MB: its own (no file's pages), resident, resident at most (bench/scenarios.py's session_memory)
            size_t docs = 0;
            for (const std::unique_ptr<Pane>& p : panes_) docs += p->docs.size();
            std::fprintf(stderr, "memory: own %.1f MB, resident %.1f MB, peak %.1f MB, %zu tabs\n", static_cast<double>(own_memory_bytes()) / (1 << 20), static_cast<double>(resident_bytes()) / (1 << 20), static_cast<double>(peak_resident_bytes()) / (1 << 20), docs);
        } else if (verb == "usage") {  // usage[:FRAMES], the memory, open files, threads and a frame's CPU time (the median of FRAMES, 15) now, for a soak test (tests/drive/soaking.py)
            std::fprintf(stderr, "%s\n", soak_usage([this] { frame(); }, arg.empty() ? 15 : std::atoi(arg.c_str())).c_str());
        } else if (verb == "cputime") {  // the CPU time of the main thread so far, in ms (and nothing else: the scripts get no turn after it)
            std::fprintf(stderr, "cputime %.3f\n", thread_cpu_us() / 1000);
            continue;
        } else if (verb == "plant") {  // plant:heap|files|threads|frames N, a leak of that many more (appsoak.hpp), for a soak test to find
            if (!soak_plant(arg)) std::fprintf(stderr, "plant: not %s\n", arg.c_str());
        } else if (verb == "perfdump") {  // the performance HUD: on or not, its box, its lines; the last commands kept, oldest first
            std::fprintf(stderr, "%s", perf_dump().c_str());
        } else if (verb == "toastdump") {  // the messages on show, a button's word in brackets
            std::fprintf(stderr, "%s\n", toast_dump().c_str());
        } else if (verb == "toastclick") {  // the newest message with a button: its button
            toast_click_newest();
        } else if (verb == "a11ydump") {  // whether a screen reader is told, and what has the keyboard as it was told
            std::fprintf(stderr, "a11y: %s\n", a11y_dump().c_str());
        } else if (verb == "contrastdump") {  // the worst contrast of the frame's muted, faint, amber and red on its surfaces (WCAG's ratio)
            std::fprintf(stderr, "%s\n", contrast_dump().c_str());
        } else if (verb == "toastboxes") {  // each message's box, close button and button, in points, newest first (held: its time stands still)
            frame();
            std::fprintf(stderr, "%s\n", toast_boxes_dump().c_str());
        } else if (verb == "toastat") {  // toastat:close|button|body|off, the pointer on (and a click at) that part of the newest message; toastat:hover the pointer only, on its body; off: away
            frame();
            if (arg == "off") {
                toast_hover(-1, -1);
            } else if (!script_ || script_->toasts.empty()) {
                std::fprintf(stderr, "toastat: no message\n");
            } else {
                const ScriptUi::Toast& t = script_->toasts.back();
                const int* r = arg == "close" ? t.close_box : arg == "button" ? t.act_box : nullptr;
                int x = t.x + pt(8), y = t.y + t.h - pt(4);  // (its body: the bottom left, away from both buttons)
                if (r && r[2] <= 0) std::fprintf(stderr, "toastat: no %s\n", arg.c_str());
                else {
                    if (r) x = r[0] + r[2] / 2, y = r[1] + r[3] / 2;
                    toast_hover(x, y);
                    if (arg != "hover") {
                        SDL_MouseButtonEvent b{};
                        b.button = SDL_BUTTON_LEFT;
                        b.x = static_cast<float>(x) / density_;
                        b.y = static_cast<float>(y) / density_;
                        if (!toast_mouse_down(b)) std::fprintf(stderr, "toastat: the click was not the message's\n");
                    }
                }
            }
            frame();
        } else if (verb == "profkind") {  // profkind[:next], what the Record row records (next: it clicked first), once whether the program has the GPU's code is known
            profiling().prof_gpu_check();
            settle_until([&] { return profiling().prof_gpu_known(); }, 30'000);
            profiling().prof_kind_default();  // (as the tab takes it when it is drawn: a HIP program's kind, the GPU's trace)
            frame();
            if (arg == "next") profiling().prof_pick("kind", 1);
            std::fprintf(stderr, "profkind: %s\n", profiling().prof_kind_word().c_str());
        } else if (verb == "profrecord") {
            profiling().prof_record();
        } else if (verb == "profattach") {  // profattach:PID, that process of the user's recorded (as "Attach the profiler to a running program…" chose it)
            std::vector<std::pair<std::string, i64>> procs;
            std::string name;
            user_processes(default_workdir(), &procs);
            for (const auto& [text, pid] : procs)
                if (pid == std::atoll(arg.c_str())) name = text.substr(text.rfind("  ") + 2);
            if (name.empty()) std::fprintf(stderr, "profattach: no process %s\n", arg.c_str());
            else profiling().prof_attach(std::atoll(arg.c_str()), name);
        } else if (verb == "vcpkgstate") {  // vcpkgstate:ROOT, "Show vcpkg's state" for that folder (tablewait waits for it)
            cpp_depth().vcpkg_state_open(arg);
        } else if (verb == "vcpkgchain") {  // vcpkgchain:ROOT:PRESET, "Chain-load a preset's toolchain through vcpkg…" with that preset chosen
            const size_t c = arg.rfind(':');
            cpp_depth().vcpkg_chain(arg.substr(0, c), c == std::string::npos ? std::string() : arg.substr(c + 1));
        } else if (verb == "buildtimes") {  // buildtimes:DIR, as "Read the build's times…" chose that folder
            cpp_depth().build_times_open(arg);
        } else if (verb == "slowbuildwait") {  // "Find what makes the build slow" has timed all it will (two minutes at most)
            settle_until([&] { return !slow_builds().busy(); }, 120'000);
        } else if (verb == "profinsns") {  // the Profile tab's chosen function's instructions with their costs (settle waits for them)
            profiling().prof_insns();
        } else if (verb == "profstop") {
            profiling().prof_stop();
        } else if (verb == "profwait") {  // the recording has finished (five minutes at most: a fresh machine's first xctrace takes its time)
            build_first_settle();  // (and the build before it)
            settle_until([&] { return !profiling().prof_busy(); }, 300'000);
            profiling().prof_sync();
        } else if (verb == "profpick") {  // profpick:SECTION:N, Enter on the Nth row of a section of the Profile tab (profiles, threads)
            const size_t sep = arg.find(':');
            frame();  // (its rows as they are now)
            if (!profiling().prof_pick(arg.substr(0, sep), sep == std::string::npos ? 1 : static_cast<u32>(std::atoi(arg.c_str() + sep + 1))))
                std::fprintf(stderr, "profpick: no %s\n", arg.c_str());
        } else if (verb == "profopen") {  // profopen:FILE, a profile kept (.json), perf script's text, or what "Open a profile…" reads (profread.hpp), opened in a tab
            std::string why;
            auto p = std::make_shared<Profile>();
            const bool ok = read_profile_file(arg, std::stop_token(), p.get(), &why);
            if (!ok) std::fprintf(stderr, "profopen: %s\n", why.c_str());
            else {
                if (p->backend.empty()) p->backend = "perf", p->when = "00:00";
                profiling().prof_take_profile(p);
            }
        } else if (verb == "proftime") {  // proftime:T0,T1, the profile tab in front narrowed to that stretch of seconds (proftime: all of it)
            double t0 = -1, t1 = -1;
            if (std::sscanf(arg.c_str(), "%lf,%lf", &t0, &t1) != 2) t0 = t1 = -1;
            profiling().prof_set_stretch(t0, t1);
        } else if (verb == "profdump") {
            std::fprintf(stderr, "%s\n", profiling().prof_dump().c_str());
        } else if (verb == "proflevels") {  // the flame graph's levels in view, of how many
            std::fprintf(stderr, "%s\n", profiling().prof_levels().c_str());
        } else if (verb == "profnote") {  // the note in the heading of the profile in front; profnote:sum, the line above it (samples, seconds, threads) as last drawn
            std::fprintf(stderr, "%s\n", profiling().prof_note(arg == "sum").c_str());
        } else if (verb == "term") {  // a terminal (term:folder, or in the folder being worked in)
            term_open(arg);
        } else if (verb == "termpredict") {  // the terminal in front's predictive echo: what is guessed, not yet echoed, and the last echo's time
            frame();
            if (pane_->doc->term) std::fprintf(stderr, "%s\n", TermTabs::predict_dump(*pane_->doc->term).c_str());
        } else if (verb == "termunguessed") {  // the terminal in front's guesses (termpredict) all gone: echoed, or not in time (30 s at most)
            if (!terms().wait_unguessed()) std::fprintf(stderr, "termunguessed: guesses still there\n");
        } else if (verb == "termwait") {  // the terminal in front shows this text (10 s at most)
            python().settle();  // (the Python console starts once its Python is known)
            if (!terms().wait(arg)) std::fprintf(stderr, "termwait: no \"%s\" on the screen\n", arg.c_str());
            term_sync();
        } else if (verb == "debugattach") {  // debugattach:PID, the debugger attached to that process
            dbg().debug_attach(std::atoll(arg.c_str()));
        } else if (verb == "debugcore") {  // debugcore:PROGRAM:CORE, a core file opened
            const size_t sep = arg.find(':');
            dbg().debug_core(arg.substr(0, sep), sep == std::string::npos ? std::string() : arg.substr(sep + 1));
        } else if (verb == "debug") {  // debug:what=value (program, args, cwd)
            const size_t eq = arg.find('=');
            dbg().debug_set(arg.substr(0, eq), eq == std::string::npos ? std::string() : arg.substr(eq + 1));
        } else if (verb == "break") {  // break:N, a breakpoint on line N of the file in front (F9 there)
            Editor& ed = pane_->doc->ed;
            ed.move_to(ed.buf.line_start(std::min<u64>(static_cast<u64>(std::max(1, std::atoi(arg.c_str()))) - 1, ed.buf.line_count() - 1)), false);
            dbg().debug_toggle_break();
        } else if (verb == "breakif") {  // breakif:N, what Shift+F9 does on line N of the file in front (its boxes then take what is typed)
            Editor& ed = pane_->doc->ed;
            ed.move_to(ed.buf.line_start(std::min<u64>(static_cast<u64>(std::max(1, std::atoi(arg.c_str()))) - 1, ed.buf.line_count() - 1)), false);
            dbg().debug_edit_break();
        } else if (verb == "debugbreaks") {  // the breakpoints, where they are now and what they wait for
            std::fprintf(stderr, "%s\n", dbg().debug_breaks_dump().c_str());
        } else if (verb == "debugpanel") {  // the side panel's Debug tab
            if (!panel_px()) panel_toggle();
            panel_show_debug();
        } else if (verb == "rrreplay") {  // rrreplay:TRACE, "Replay an rr recording…" with that one chosen
            dbg().debug_rr_replay(arg);
        } else if (verb == "reverse") {  // reverse:next|step|finish|continue, a replay stepped back
            dbg().debug_reverse(arg);
        } else if (verb == "origin") {  // origin:EXPR, "Where did this value come from?" of that expression
            dbg().debug_origin(arg);
        } else if (verb == "sweep") {  // sweep:N, "Run the logpoint over the whole recording" on line N of the file in front
            if (!pane_->doc->ed.path.empty()) dbg().debug_sweep(full_path(pane_->doc->ed.path), static_cast<u32>(std::max(1, std::atoi(arg.c_str())) - 1));
        } else if (verb == "debugpick") {  // debugpick:SECTION:N, Enter on the Nth row of a section of the Debug tab (threads, stack, watch, add, breaks)
            const size_t sep = arg.find(':');
            frame();  // (its rows as they are now)
            const std::string which = sep == std::string::npos ? "1" : arg.substr(sep + 1);  // (a number, or a variable's name)
            const bool named = !which.empty() && !std::isdigit(static_cast<unsigned char>(which[0]));
            if (!dbg().debug_pick(arg.substr(0, sep), named ? 0 : static_cast<u32>(std::atoi(which.c_str())), named ? which : std::string()))
                std::fprintf(stderr, "debugpick: no %s\n", arg.c_str());
        } else if (verb == "debugwait") {  // debugwait:stopped, debugwait:idle, or debugwait:answers (every request answered)
            python().settle();  // (a Python program's session starts once its Python, and debugpy for it, are there)
            debug().wait(arg);
        } else if (verb == "debugoutwait") {  // debugoutwait:TEXT, what debugdump prints has TEXT in it: the program's output read to there, after its end (10 s at most)
            if (!settle_until([&] { return dbg().debug_dump().find(arg) != std::string::npos; }, 10'000)) std::fprintf(stderr, "debugoutwait: no \"%s\"\n", arg.c_str());
        } else if (verb == "debugstoppedwait") {  // debugstoppedwait:N, until N of the sessions (debugdump's "sessions: ..." before its first ;) say stopped (20 s at most)
            const size_t want = std::strtoull(arg.c_str(), nullptr, 10);
            auto stopped = [&] {
                const std::string d = dbg().debug_dump();
                if (!d.starts_with("sessions: ")) return size_t{0};
                const std::string s = d.substr(0, d.find(';'));
                size_t n = 0;
                for (size_t at = 0; (at = s.find(" stopped", at)) != std::string::npos; at += 8) ++n;
                return n;
            };
            if (!settle_until([&] { return stopped() >= want; }, 20'000)) std::fprintf(stderr, "debugstoppedwait: %zu stopped\n", stopped());
        } else if (verb == "debugdump") {
            std::fprintf(stderr, "%s\n", dbg().debug_dump().c_str());
        } else if (verb == "debugrows") {  // debugrows:HEADING:N, N rows of the Debug tab from that heading (after a frame); debugrows:controls:N, its controls and their keys
            frame();
            const size_t sep = arg.rfind(':');
            std::fprintf(stderr, "%s\n", dbg().debug_rows_dump(arg.substr(0, sep), sep == std::string::npos ? 1000 : static_cast<u32>(std::atoi(arg.c_str() + sep + 1))).c_str());
        } else if (verb == "pytools") {  // pytools:WHAT, apppytools.cpp's state for the tests (hook: the pre-commit hook's files and tab)
            std::fprintf(stderr, "%s\n", py_tools().pytools_dump(arg).c_str());
        } else if (verb == "testbuttons") {  // the lines of the file in front with a test's buttons beside them, as the gutter has them: "3 run debug, 9 run"
            std::string said;
            const Doc& d = *pane_->doc;
            for (u64 l = 0; l < d.ed.buf.line_count(); ++l)
                if (testing().gutter(d, l)) said += (said.empty() ? "" : ", ") + std::to_string(l + 1) + " run" + (testing().gutter_debug(d, l) ? " debug" : "");
            std::fprintf(stderr, "%s\n", said.empty() ? "no test buttons" : said.c_str());
        } else if (verb == "recoverdump") {  // the recovered text's tab, its lines with " | " between them
            std::fprintf(stderr, "%s\n", recovery().dump().c_str());
        } else if (verb == "goldendump") {  // the changed expected files' tab, its lines with " | " between them (waited for)
            testing().dump();
            std::fprintf(stderr, "%s\n", testing().golden().dump().c_str());
        } else if (verb == "testfailure") {  // the test failure tab's lines, " | " between them
            std::fprintf(stderr, "%s\n", testing().failure_dump().c_str());
        } else if (verb == "debugmixed") {  // the merged Python and native stack (10 s at most for the other side's), or why there is none
            settle_until([&] { const std::string d = dbg().debug_mixed_dump(); return d.starts_with("py:") || d.starts_with("c:") || d.starts_with("("); }, 10'000);
            std::fprintf(stderr, "%s\n", dbg().debug_mixed_dump().c_str());
        } else if (verb == "debugsignals") {  // the signals tab's SIGINT, SIGUSR1, SIGSEGV, SIGALRM, as last read (after every request is answered)
            settle_until([&] { return dbg().debug_signals_dump() != "none"; }, 5'000);
            std::fprintf(stderr, "%s\n", dbg().debug_signals_dump().c_str());
        } else if (verb == "debugchanged") {  // the variables and watches changed since the stop before, and the values in the code lit so (after a frame)
            std::fprintf(stderr, "%s\n", dbg().debug_changed_dump().c_str());
        } else if (verb == "debuginline") {  // the notes after the lines of the first view while stopped (where, the values), as last drawn
            std::fprintf(stderr, "%s\n", dbg().debug_inline_dump().c_str());
        } else if (verb == "debugfault") {  // a board's fault: the Debug tab's line (debugfault:report, the report's lines, " | " between them), or "no fault"
            std::fprintf(stderr, "%s\n", dbg().debug_fault_dump(arg == "report").c_str());
        } else if (verb == "debugfaultline") {  // debugfaultline:NAME, the fault report's cursor on the line of that register (PC, LR, mepc, EPC1)
            if (!dbg().debug_fault_line(arg)) std::fprintf(stderr, "debugfaultline: no %s\n", arg.c_str());
        } else if (verb == "debugdisasm") {  // the disassembly tab's line at its cursor, or "no disassembly"
            std::fprintf(stderr, "%s\n", dbg().debug_disasm_dump().c_str());
        } else if (verb == "snippetdump") {  // the snippet being filled in: each stop's places (line:column, from 1), the one the cursor is at in brackets
            std::fprintf(stderr, "%s\n", snippets().dump().c_str());
        } else if (verb == "isadump") {  // once an ISA tab is made: its title, then its first 400 lines
            for (const u64 until = now_ns() + 60'000'000'000ull; assembly().isa_dump() == "asking" && now_ns() < until;) loop_once(5);
            frame();
            std::fprintf(stderr, "%s", assembly().isa_dump().c_str());
        } else if (verb == "isacursor") {  // the front tab's line at its cursor, after an ISA tab's columns
            if (Doc* d = pane_->doc) {
                const u64 l = d->ed.buf.line_of(d->ed.cursor()), at = d->ed.buf.line_start(l);
                std::string text = d->ed.buf.text(at, d->ed.line_end(l) - at);
                if (const size_t bar = text.find("\xE2\x94\x82 "); bar != std::string::npos) text = text.substr(bar + 4);
                std::fprintf(stderr, "%s\n", text.c_str());
            }
        } else if (verb == "isanote") {  // the note beside the front ISA tab's cursor line (its instruction's doc), or "none"
            std::string note;
            if (Doc* d = pane_->doc; d && d->asmv) {
                const u64 l = d->ed.buf.line_of(d->ed.cursor()), at = d->ed.buf.line_start(l);
                note = assembly().isa_insn_note(*d, d->ed.buf.text(at, d->ed.line_end(l) - at));
            }
            std::fprintf(stderr, "%s\n", note.empty() ? "none" : note.c_str());
        } else if (verb == "gpukitdump") {  // gpukitdump:choices|clangd|sweep, the GPU tools' state (appgpukit.cpp)
            std::fprintf(stderr, "%s\n", assembly().gpukit_dump(arg).c_str());
        } else if (verb == "sweepwait") {  // until the sweep has ended (60 s at most)
            settle_until([&] { return assembly().gpukit_dump("sweep") != "running"; }, 60'000);
        } else if (verb == "isalabels") {  // the front file's kernels' resource labels, "line: label" each
            std::fprintf(stderr, "%s\n", assembly().isa_labels_dump().c_str());
        } else if (verb == "kernelsfound") {  // what was found in the front file's GPU kernels, after its lines: "line: label" each
            std::fprintf(stderr, "%s\n", assembly().kernels_dump().c_str());
        } else if (verb == "isaprogram") {  // isaprogram:PATH[@ARCH], "Show a program's GPU code" on it
            const size_t at = arg.rfind('@');
            assembly().isa_binary_open(full_path(at == std::string::npos ? arg : arg.substr(0, at)), at == std::string::npos ? std::string() : arg.substr(at + 1));
        } else if (verb == "hexoverlay") {  // the struct drawn over the hex view in front: each row's fields (ink@columns, * on a tint), and the note after it
            frame();
            std::fprintf(stderr, "%s\n", hex_overlay_dump().c_str());
        } else if (verb == "asmdump") {  // once a file's assembly is made: its lines (from 1) of the file's cursor line, as "line: lines"; asmdump:grep:TEXT, the tab's first line with TEXT in it; asmdump:columns, a comparison's columns; asmdump:panes, the place chosen and each tab's lines of it; asmdump:lit, what a syntax tree's link lights
            for (const u64 until = now_ns() + 60'000'000'000ull; assembly().asm_dump(arg == "columns" ? arg : std::string()) == "asking" && now_ns() < until;) {
                loop_once(5);
            }
            frame();
            std::fprintf(stderr, "%s\n", assembly().asm_dump(arg).c_str());
        } else if (verb == "irdump") {  // once a compiler's IR is made: the name at the cursor (in the IR in front), "NAME: defined LINE, used LINE LINE..., N lit"; irdump:open:FORM, the front file's opened beside it (or the tab in front made that form)
            if (arg.starts_with("open:")) {
                bool known = false;
                for (const bool trees : {false, true})
                    for (const IrChoice& c : ir_choices(trees))
                        if (c.name() == arg.substr(5)) known = true, assembly().ir_open(c);
                if (!known) std::fprintf(stderr, "irdump: no form %s\n", arg.substr(5).c_str());
            }
            for (const u64 until = now_ns() + 60'000'000'000ull; assembly().asm_dump() == "asking" && now_ns() < until;) loop_once(5);
            frame();
            if (!arg.starts_with("open:")) std::fprintf(stderr, "%s\n", ir().dump().c_str());
        } else if (verb == "passdump") {  // once the passes are recorded: the function, whose passes, how many, and those that changed something (the one shown in > <); passdump:all, every one; passdump:ir, the lines the one shown added and removed; passdump:open:NAME, those of the recorder whose name starts so asked for
            if (arg.starts_with("open:")) passes().open([this](const std::string& path, auto then) { assembly().compile_command(path, std::move(then)); }, arg.substr(5));
            for (const u64 until = now_ns() + 60'000'000'000ull; passes().busy() && now_ns() < until;) loop_once(5);
            frame();
            if (!arg.starts_with("open:")) std::fprintf(stderr, "%s\n", passes().dump(arg).c_str());
        } else if (verb == "cxxdump") {  // once a C++ layout asked for is made: its table's title, what was said of it, and its rows
            for (const u64 until = now_ns() + 60'000'000'000ull; cxx_layouts().busy() && now_ns() < until;) loop_once(5);
            frame();
            std::fprintf(stderr, "%s\n", cxx_layouts().dump().c_str());
        } else if (verb == "conceptwait") {  // until the compile that is to say why a constraint failed has been read
            settle_until([&] { return !concept_failures().busy(); }, 60'000);
            frame();
        } else if (verb == "nbdump") {  // the notebook in front's saved outputs on show, as "line: output"
            frame();
            std::fprintf(stderr, "%s\n", notebooks().dump().c_str());
        } else if (verb == "celldump") {  // the cells of the script in front, each its kind and first line, the cursor's starred
            std::printf("%s\n", notebooks().cell_dump().c_str());
        } else if (verb == "nbcells") {  // the notebook in front's cells: kind, count, same/changed/new, its outputs' kinds
            std::fputs(notebooks().cells_dump().c_str(), stderr);
        } else if (verb == "nbview") {  // its view, once drawn: the first row on show (@ its line), then each row as "line: text"
            std::fputs(markdown().nb_view_dump().c_str(), stderr);
        } else if (verb == "nbset") {  // nbset:CELL,COUNT,FILE, the cell (from 1) given the outputs in FILE (JSON) and that count, as a kernel would
            int cell = 0, count = -1;
            char file[1024] = "";
            std::string text;
            if (std::sscanf(arg.c_str(), "%d,%d,%1023[^\n]", &cell, &count, file) == 3 && fs_read(file, &text, 64u << 20) && cell > 0) {
                if (!notebooks().set_outputs(*pane_->doc, static_cast<size_t>(cell - 1), text, count)) std::fprintf(stderr, "nbset: no such code cell, or not outputs\n");
            }
        } else if (verb == "nbwait") {  // nbwait: until no notebook's kernel runs a cell or has one waiting (and each is ready); nbwait:started, until a cell is running and has given an output;
                                        // nbwait:ended, until no notebook has a kernel (one that ended heard of, and said)
            python().settle();  // (a kernel starts once its Python is known)
            if (!(arg == "ended" ? notebooks().kernel_end_wait() : notebooks().kernel_wait(arg == "started"))) std::fprintf(stderr, "nbwait: timed out\n");
        } else if (verb == "nbspent") {  // nbspent:MS, whether the main thread took in what kernels said (since clock) within that many ms
            const u64 ms = notebooks().spent_ns / 1'000'000, most = static_cast<u64>(std::atoll(arg.c_str()));
            if (ms <= most * drive_slowdown()) std::fprintf(stderr, "kernels taken in within %llu ms\n", static_cast<unsigned long long>(most));
            else std::fprintf(stderr, "kernels taken in in %llu ms (over %llu)\n", static_cast<unsigned long long>(ms), static_cast<unsigned long long>(most));
        } else if (verb == "nbkernel") {  // the kernel of the notebook in front: ipython or python, its pid, running or idle, how many cells wait
            std::fprintf(stderr, "%s\n", notebooks().kernel_dump().c_str());
        } else if (verb == "matlabwait" && arg == "none") {  // matlabwait:none, until the MATLAB kept running has gone (its idle time out: 10 s at most)
            settle_until([&] { return matlab().dump().starts_with("none"); }, 10'000);
            dirty_ = true;
        } else if (verb == "matlabwait") {  // the MATLAB kept running for runs is ready (or there is none starting; a minute at most)
            matlab().tick();
            matlab().settle(60000);
            dirty_ = true;
        } else if (verb == "matlabdump") {  // the MATLAB kept running for runs: none, starting or ready
            std::fprintf(stderr, "%s\n", matlab().dump().c_str());
        } else if (verb == "mlappdump") {  // the parts of the App Designer app in front that can be edited
            std::fprintf(stderr, "%s\n", MatlabFeature::app_dump(*pane_->doc).c_str());
        } else if (verb == "matlabcmd") {  // a line run in MATLAB's command window
            matlab().console_enter(arg);
            dirty_ = true;
        } else if (verb == "matlabanswered") {  // what was asked of MATLAB answered (or it has stopped in its debugger)
            matlab().answered(30000);
            dirty_ = true;
        } else if (verb == "matlabconsole") {  // MATLAB's command window
            std::fprintf(stderr, "%s\n", matlab().console_dump().c_str());
        } else if (verb == "pywait") {  // the projects' Pythons being looked for (and debugpy being fetched) have been, and what waited for them has gone on (a minute at most)
            python().settle();
            dirty_ = true;
        } else if (verb == "pydump") {  // each folder asked about: the root it takes and its Python; then blit's copies of debugpy
            std::fprintf(stderr, "%s\n", python().dump().c_str());
        } else if (verb == "nbclick") {  // nbclick:ROW, a click on that row of the notebook's view (as nbview counts them, from 0)
            markdown().wait();
            float x = 0, y = 0;
            if (markdown().nb_view_point(static_cast<u32>(std::atoi(arg.c_str())), &x, &y)) {
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.button = SDL_BUTTON_LEFT;
                e.button.x = x;
                e.button.y = y;
                e.button.clicks = 1;
                handle(e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                handle(e);
            } else {
                std::fprintf(stderr, "nbclick: that row is not on show\n");
            }
        } else if (verb == "hierdump") {  // the call or type hierarchy on show: its rows (once the server has answered)
            for (const u64 until = now_ns() + 10'000'000'000ull; lsp().hier_dump() == "waiting" && now_ns() < until;) {
                loop_once(2);
            }
            std::fprintf(stderr, "%s\n", lsp().hier_dump().c_str());
        } else if (verb == "viewtop") {  // the first line the split in front shows (from 1), and the cursor's
            std::fprintf(stderr, "top %llu, cursor %llu\n", static_cast<unsigned long long>(line_of_row(static_cast<u64>(std::max(0.0, pane_->target_y) / text_ch())) + 1),
                         static_cast<unsigned long long>(pane_->doc->ed.buf.line_of(pane_->doc->ed.cursor()) + 1));
        } else if (verb == "bookmarksdump") {  // the bookmarks listed: each file, then its lines with their notes
            std::fprintf(stderr, "bookmarks %s\n", bookmarks().dump().c_str());
        } else if (verb == "drawerdump") {  // the drawer: its tool, its tab, whether it has the keyboard and is inside the splits
            std::fprintf(stderr, "%s\n", drawer_dump().c_str());
        } else if (verb == "peekdump") {  // a peek's box: its file:line, that line, whether it has the keyboard and is inside its split, and the split's line it is under
            for (const u64 until = now_ns() + 10'000'000'000ull; peek_pending_ && now_ns() < until;) {
                lsp().sync_lsp();
                SDL_Delay(2);
            }
            frame();
            std::fprintf(stderr, "%s\n", peek_dump().c_str());
        } else if (verb == "lensdump") {  // the reference counts drawn in the split in front (once asked and answered: a second at most)
            frame();  // (the counts asked for as the split is drawn)
            settle_until([&] { return !lsp().lens_waiting(); }, 3'000);
            std::fprintf(stderr, "%s\n", lsp().lens_dump().c_str());
        } else if (verb == "historydump") {  // the versions kept of the file in front, newest first: s saved, t while typing
            std::fprintf(stderr, "%s\n", history().dump().c_str());
        } else if (verb == "minimapdump") {  // each split's minimap: where the file's lines on it start, and its tiles; or none
            frame();
            std::fprintf(stderr, "%s\n", minimap_dump().c_str());
        } else if (verb == "spellwords") {  // spellwords:TEXT, the words of TEXT that would be checked (whatever the checker)
            std::string words;
            for (const auto& [at, n] : spell_words(arg, spell_scripts(spell_languages(cfg_.spell_language)))) words += (words.empty() ? "" : " ") + arg.substr(at, n);
            std::fprintf(stderr, "%s\n", words.empty() ? "none" : words.c_str());
        } else if (verb == "spelldump") {  // the words underlined as wrong in the split in front, once checked
            std::fprintf(stderr, "%s\n", spelling().dump().c_str());
        } else if (verb == "wrapdump") {  // the split in front's soft wrap: its width and rows, and each row on show (line@column), or off
            frame();
            std::fprintf(stderr, "%s\n", wrap_dump().c_str());
        } else if (verb == "prdump") {  // a pull request's comments, once gh has answered (as "path:line author")
            for (const u64 until = now_ns() + 10'000'000'000ull; script_ && script_busy() && now_ns() < until;) {
                loop_once(5);
            }
            frame();
            std::fprintf(stderr, "%s\n", prs().dump().c_str());
        } else if (verb == "panelwdump") {  // the side panel's width as a share of the window's inside the frame's strips, in hundredths
            frame();
            const int room = px_w_ - strip_px() - rstrip_px();
            std::fprintf(stderr, "panel %d%%\n", room > 0 ? panel_px() * 100 / room : 0);
        } else if (verb == "focusdump") {  // distraction-free or presentation mode: which, the text's size, and what the chrome takes
            frame();
            std::fprintf(stderr, "%s\n", focus_dump().c_str());
        } else if (verb == "keysdump") {  // presenting: the keys on show, or "no keys"
            frame();
            std::fprintf(stderr, "%s\n", keys_line_.empty() ? "no keys" : keys_line_.c_str());
        } else if (verb == "configsync") {  // whether blit's configuration is committed, once looked at (20 s at most): the status bar's words, or "no config repository"
            config_sync().start();
            for (const u64 until = now_ns() + 20'000'000'000ull; config_sync().looking() && now_ns() < until;) loop_once(5);
            const std::string word = config_sync().word(true);
            std::fprintf(stderr, "%s\n", word.empty() ? "no config repository" : word.c_str());
        } else if (verb == "caretdump") {  // every caret of the file in front: line:column (from 1), a selection's other end after a dash, the primary starred
            std::fprintf(stderr, "%s\n", caret_dump().c_str());
        } else if (verb == "docdump") {  // docdump:N, the tab in front's title, then its lines from N before the cursor's to N after (the cursor's marked >, and in it the cursor |)
            const Editor& ed = pane_->doc->ed;
            const u64 n = static_cast<u64>(std::max(0, std::atoi(arg.c_str()))), at = ed.buf.line_of(ed.cursor());
            std::string out = pane_->doc->title;
            for (u64 l = at > n ? at - n : 0; l <= at + n && l < ed.buf.line_count(); ++l) {
                const u64 b = ed.buf.line_start(l);
                std::string text = ed.buf.text(b, ed.line_end(l) - b);
                if (l == at) text.insert(std::min<size_t>(text.size(), ed.cursor() - b), "|");
                out += "\n" + std::string(l == at ? "> " : "  ") + text;
            }
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "logwait") {  // logwait:N, until the system log's tab in front has kept N entries, or its program ended, and shows them (10 s at most)
            system_log().wait(std::strtoull(arg.c_str(), nullptr, 10));
        } else if (verb == "why") {  // why:PATH@TIME, "Why does the signal have this value…" of that signal at that time
            const size_t at = arg.rfind('@');
            sv().why_failed(arg.substr(0, at), at == std::string::npos ? -1 : std::atoll(arg.c_str() + at + 1));
        } else if (verb == "explain") {  // explain:FILE:LINE or explain:PROPERTY, "Explain the failed assertion in the waves" of it
            sv().explain(arg);
        } else if (verb == "svdump") {  // the SystemVerilog view in front (appsv.cpp): its title, then each line, runs of spaces as one
            std::fprintf(stderr, "%s\n", sv().dump_text().c_str());
        } else if (verb == "svwait") {  // until the regression and a constraint preview have ended (60 s at most), drawn after
            settle_until([&] { return !sv().busy(); }, 60'000);
            if (sv().started()) sv().regress_fill();
        } else if (verb == "logdump") {  // the system log's tab in front: entries kept, then each line shown (level, process, message)
            std::fprintf(stderr, "%s\n", system_log().dump().c_str());
        } else if (verb == "logfills") {  // how many times that tab's lines have been made from what is kept
            std::fprintf(stderr, "%llu\n", static_cast<unsigned long long>(system_log().fills()));
        } else if (verb == "containerswait") {  // containerswait:TEXT, until the containers tab's dump has TEXT in it; containerswait:!TEXT, until it has not (10 s at most)
            const bool gone = arg.starts_with('!');
            const std::string want = gone ? arg.substr(1) : arg;
            if (!settle_until([&] { return (container_tabs().dump().find(want) != std::string::npos) != gone; }, 10'000)) std::fprintf(stderr, "containerswait: %s %s\n", gone ? "still" : "no", want.c_str());
        } else if (verb == "containersdump") {  // the containers tab in front: each container (name, image, state, CPU and memory once asked), compose project and image
            std::fprintf(stderr, "%s\n", container_tabs().dump().c_str());
        } else if (verb == "throwawaywait") {  // throwawaywait:TEXT, until throwawaydump would have TEXT in it (30 s at most)
            if (!settle_until([&] { return throwaways().dump().find(arg) != std::string::npos; }, 30'000)) std::fprintf(stderr, "throwawaywait: %s not seen\n", arg.c_str());
        } else if (verb == "throwawaydump") {  // the throwaway containers there are: each its name and image
            std::fprintf(stderr, "%s\n", throwaways().dump().c_str());
        } else if (verb == "machinewait") {  // machinewait:N, until the Machine tab in front has looked N times, or failed (15 s at most); machinewait:+N, N more times than now
            machine().wait(std::strtoull(arg.c_str() + (arg.starts_with('+') ? 1 : 0), nullptr, 10), arg.starts_with('+'));
        } else if (verb == "machinedump") {  // the Machine tab in front, in figures; machinedump:go:PID puts its cursor on that process, machinedump:top on its first line; machinedump:killed, the last K; machinedump:relaunched, the last R; machinedump:holders, who holds what was asked
            std::fprintf(stderr, "%s\n", machine().dump(arg).c_str());
        } else if (verb == "holdwait") {  // until who holds what the Machine tab in front was asked has been asked (30 s at most)
            machine().hold_wait();
        } else if (verb == "diskwait") {  // until the disk use's walk is done (30 s at most)
            disk_use().wait();
        } else if (verb == "diskdump") {  // the disk use's lines; diskdump:boxes its treemap's boxes; diskdump:go:NAME, hover:NAME, click:NAME, reveal:NAME on a child; diskdump:up
            std::fprintf(stderr, "%s\n", disk_use().dump(arg).c_str());
        } else if (verb == "hexdiffwait") {  // until the hex diff in front has compared its files (20 s at most)
            if (!settle_until([&] { return hexdiffs().dump() != "comparing"; }, 20'000)) std::fprintf(stderr, "hexdiffwait: still comparing\n");
        } else if (verb == "gitlabdump") {  // the GitLab pipeline tab in front: each job's id and name
            std::fprintf(stderr, "%s\n", gitlab().dump().c_str());
        } else if (verb == "foldercmpwait") {  // until the folder compare in front has its rows (20 s at most)
            if (!settle_until([&] { return folder_cmp().dump() != "running"; }, 20'000)) std::fprintf(stderr, "foldercmpwait: still comparing\n");
        } else if (verb == "foldercmpdump") {  // the folder compare in front: each row's kind and path; foldercmpdump:go:PATH puts the cursor on that row
            std::fprintf(stderr, "%s\n", folder_cmp().dump(arg).c_str());
        } else if (verb == "hexdiffdump") {  // the hex diff in front: what it found, then the cursor's line
            std::fprintf(stderr, "%s\n", hexdiffs().dump().c_str());
        } else if (verb == "markupdump") {  // the program the last markup was read through (appdocsets.cpp)
            std::fprintf(stderr, "markup: %s\n", docset_pages().markup_engine().c_str());
        } else if (verb == "jsondump") {  // a JSON tree's: what yp or yy copied last, and the path of the line in front's cursor (appjson.cpp)
            std::fprintf(stderr, "copied: %s | at: %s\n", json_trees().clip().c_str(), pane_->doc && pane_->doc->jtree ? json_trees().at(*pane_->doc).c_str() : "(no JSON tree)");
        } else if (verb == "messagesdump") {  // a message's tree: the value its cursor is on, the one lit, what was copied last (appmessages.cpp)
            settle_until([&] { return !messages().busy() && messages().wait_ms() < 0; }, 60'000);
            frame();
            std::fprintf(stderr, "%s\n", messages().dump().c_str());
        } else if (verb == "resultsdump") {  // the tab in front's title, then its lines joined by "|" (the cursor's marked >), and "editing" if it is edited in place
            const Editor& ed = pane_->doc->ed;
            const u64 at = ed.buf.line_of(ed.cursor());
            std::string out = pane_->doc->title + (pane_->doc->read_only ? "" : " editing") + ":";
            for (u64 l = 0; l < ed.buf.line_count(); ++l) {
                const u64 b = ed.buf.line_start(l);
                out += (l ? "|" : " ") + std::string(l == at ? ">" : "") + ed.buf.text(b, ed.line_end(l) - b);
            }
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "newproject") {  // the start screen's New project tab
            project_page(true);
        } else if (verb == "project") {  // project:key=value (kind, name, where, git, or a field of the kind's)
            const size_t eq = arg.find('=');
            project_set(arg.substr(0, eq), eq == std::string::npos ? std::string() : arg.substr(eq + 1));
        } else if (verb == "projectcreate") {  // what Create does (the project is made on a thread: projectwait)
            project_create();
        } else if (verb == "projectwait") {  // what the New project tab waits for has come: the project made, the facts a search wants, or PyPI's list
            project_wait();
        } else if (verb == "projectfacts") {
            std::fprintf(stderr, "%s\n", project_facts_dump().c_str());
        } else if (verb == "projectdump") {
            std::fprintf(stderr, "%s\n", project_dump().c_str());
        } else if (verb == "projectnote") {  // the chosen row's note, as drawn under it (after a frame): "under Name: ..."
            std::fprintf(stderr, "%s\n", project_note().c_str());
        } else if (verb == "mdpreview") {  // the Markdown preview of the file in front
            markdown().open();
        } else if (verb == "mdwait") {  // every preview drawn as its text is now (they are drawn on a thread)
            markdown().wait();
        } else if (verb == "notelivedump") {  // the note in front as it is shown while it is edited, once all of it is drawn: each line "N+ROWS: text" ("= text": as it is written), then the cursor's row and column, and the rows of it all
            frame();
            markdown().wait();
            frame();
            const Wrap* const w = wrap_on();
            std::fprintf(stderr, "%s", w ? note_live().dump(pane_->id, *w).c_str() : "off\n");
            std::fprintf(stderr, "cursor %llu@%u of %llu\n", static_cast<unsigned long long>(pane_->cur_row + 1), pane_->cur_x, static_cast<unsigned long long>(view_line_count()));
        } else if (verb == "mddump") {  // the preview's rows, as text
            std::fputs(markdown().dump().c_str(), stderr);
        } else if (verb == "mdinks") {  // and each of their runs in its colour
            std::fputs(markdown().dump(1).c_str(), stderr);
        } else if (verb == "mdlooks") {  // and in its style (b, i, s, u), on its tone (t1...), with where it goes (>link) and a row's id (#id)
            std::fputs(markdown().dump(2).c_str(), stderr);
        } else if (verb == "mdtop") {  // the first row the preview shows: its number and its text
            std::fputs(markdown().top_dump().c_str(), stderr);
        } else if (verb == "mdclick") {  // mdclick:LINK, a click on the first link on show that goes there ("#fn-1")
            float x = 0, y = 0;
            if (markdown().link_point(arg, &x, &y)) {
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.button = SDL_BUTTON_LEFT;
                e.button.x = x;
                e.button.y = y;
                e.button.clicks = 1;
                handle(e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                handle(e);
            } else {
                std::fprintf(stderr, "mdclick: no such link on show\n");
            }
        } else if (verb == "primary") {  // primary:TEXT, another program has selected that (Linux's PRIMARY)
            clip_own_primary_ = arg;
        } else if (verb == "primarydump") {  // what the middle button would paste ("none": not here)
            std::string s;
            std::fprintf(stderr, "primary %s\n", clip_primary_get(&s) ? s.c_str() : "none");
        } else if (verb == "clippicture") {  // clippicture:PATH, a file's bytes on the clipboard as a picture, and no text
            clip_put("");
            clip_own_picture_.clear();
            fs_read(arg, &clip_own_picture_, 64u << 20);
        } else if (verb == "cliphtml") {  // cliphtml:PATH, the clipboard as a browser leaves it: a file's HTML, beside the text that is on it
            clip_own_html_.clear();
            fs_read(arg, &clip_own_html_, 64u << 20);
        } else if (verb == "shareguest") {  // shareguest:ACT:NAME, at the host: that guest removed ("remove"), made to read only ("read") or let edit ("edit")
            const size_t bar = arg.find(':');
            const std::string act = arg.substr(0, bar), name = bar == std::string::npos ? std::string() : arg.substr(bar + 1);
            if (act == "remove") sharing().guest_remove(name);
            else sharing().guest_read_only(name, act == "read");
        } else if (verb == "clippicturesave") {  // clippicturesave:PATH, the picture on the clipboard written to that file
            std::string why;
            if (const std::string png = clip_picture(); png.empty()) std::fprintf(stderr, "clippicturesave: no picture\n");
            else if (!fs_write(arg, png, &why)) std::fprintf(stderr, "clippicturesave: %s\n", why.c_str());
        } else if (verb == "clipfile") {  // clipfile:PATH, that file copied, as a file manager copies one
            clip_put(arg);
            clip_own_file_ = arg;
        } else if (verb == "dropfile") {  // dropfile:PATH|LINE|COL, that file dropped on the text in front, there (from 1)
            const size_t bar = arg.find('|'), bar2 = bar == std::string::npos ? bar : arg.find('|', bar + 1);
            const std::string file = arg.substr(0, bar);
            const int line = bar == std::string::npos ? 0 : std::max(1, std::atoi(arg.c_str() + bar + 1)) - 1;
            const int col = bar2 == std::string::npos ? 0 : std::max(1, std::atoi(arg.c_str() + bar2 + 1)) - 1;
            e.type = SDL_EVENT_DROP_FILE;
            e.drop.data = file.c_str();
            u64 row = 0;
            u32 cell = 0;
            shown_at(*pane_, static_cast<u64>(line), static_cast<u32>(col), &row, &cell);
            e.drop.x = static_cast<float>((pane_->text_x + (cell + 0.2) * text_cw()) / density_);
            e.drop.y = static_cast<float>((pane_->text_y + (static_cast<double>(row) + 0.5) * text_ch() - pane_->scroll_y) / density_);
            handle(e);
        } else if (verb == "droptext") {  // droptext:TEXT|LINE|COL, text of another program dropped there as SDL says it: a line at a time, no blank ones, then that it is whole
            const size_t bar2 = arg.rfind('|'), bar = bar2 == std::string::npos || !bar2 ? std::string::npos : arg.rfind('|', bar2 - 1);
            const int line = bar == std::string::npos ? 0 : std::max(1, std::atoi(arg.c_str() + bar + 1)) - 1;
            const int col = bar == std::string::npos ? 0 : std::max(1, std::atoi(arg.c_str() + bar2 + 1)) - 1;
            u64 row = 0;
            u32 cell = 0;
            if (pane_->doc->term) row = static_cast<u64>(line), cell = static_cast<u32>(col);
            else shown_at(*pane_, static_cast<u64>(line), static_cast<u32>(col), &row, &cell);
            const float x = static_cast<float>((pane_->text_x + (cell + 0.2) * text_cw()) / density_);
            const float y = static_cast<float>((pane_->text_y + (static_cast<double>(row) + 0.5) * text_ch() - pane_->scroll_y) / density_);
            const std::string text = arg.substr(0, bar);
            for (size_t at = 0; at < text.size();) {
                const size_t end = std::min(text.find('\n', at), text.size());
                const std::string piece = text.substr(at, end - at);
                at = end + 1;
                if (piece.empty()) continue;
                e.type = SDL_EVENT_DROP_TEXT;
                e.drop.data = piece.c_str(), e.drop.x = x, e.drop.y = y;
                handle(e);
            }
            e.type = SDL_EVENT_DROP_COMPLETE;
            e.drop.data = nullptr;
            handle(e);
        } else if (verb == "viewwait") {  // viewwait:TEXT, the tab in front has TEXT in it (10 s at most)
            if (!settle_until([&] { return pane_->doc->ed.buf.text(0, pane_->doc->ed.buf.size()).find(arg) != std::string::npos; }, 10'000)) std::fprintf(stderr, "viewwait: no \"%s\"\n", arg.c_str());
        } else if (verb == "docwait") {  // a document's citations read, its pictures saved, its PDF written (60 s at most)
            if (!settle_until([&] { return !cites().busy() && !picture_links().busy() && !exports().busy() && !note_notebooks().busy(); }, 60'000)) std::fprintf(stderr, "docwait: still at it\n");
        } else if (verb == "diagramdump") {  // the preview's diagrams as laid out: boxes of nodes, subgraphs and labels, points along edges
            std::fputs(markdown().diagram_dump().c_str(), stderr);
        } else if (verb == "diagramwait") {  // every diagram tab painted as it is now, and an IR's or a design's graph asked for drawn (they are painted on a thread; 20 s at most)
            if (!settle_until([&] { return !ir_graphs().busy() && !design_graphs().busy() && !hls().reading() && !slx().busy() && !queue_models().busy() && !diagram_tabs().busy(); }, 20'000)) std::fprintf(stderr, "diagramwait: still at it\n");
        } else if (verb == "diagramtab") {  // the diagram tab in front: its diagram, its nodes placed (the chosen one >), its picture
            std::fputs(diagram_tabs().dump().c_str(), stderr);
        } else if (verb == "mdtoday") {  // mdtoday:DAYS, the date diagrams are drawn for from now on (days from 1970)
            markdown().set_today(std::atoll(arg.c_str()));
        } else if (verb == "imagewait") {  // every picture asked for has been read (10 s at most)
            images().wait();
        } else if (verb == "comparepics") {  // comparepics:A|B, what "Compare the picture with another…" opens for A and B chosen
            const size_t bar = arg.find('|');
            const std::string a = arg.substr(0, bar), b = bar == std::string::npos ? std::string() : arg.substr(bar + 1);
            Doc* nd = add_doc(pane_->tab + 1);
            nd->title = "compare";
            nd->read_only = true;
            nd->image = images().compare_view(a, b, a.substr(a.find_last_of('/') + 1), b.substr(b.find_last_of('/') + 1));
            tab_show(pane_->tab + 1);
            dirty_ = true;
        } else if (verb == "imagedump") {  // the image tab in front: what it shows, and how
            std::fprintf(stderr, "%s\n", images().dump().c_str());
        } else if (verb == "imageframes") {  // imageframes:MS, MS milliseconds of the main loop: how many frames it drew (an animation's)
            std::fprintf(stderr, "%s\n", picture_frames(std::atoi(arg.c_str())).c_str());
        } else if (verb == "pdfwait") {  // the PDFs read, and their pages on show drawn (20 s at most)
            pdfs().wait();
        } else if (verb == "docsearchdump") {  // "Search the documentation": how long its first answers to what was typed took to be found, and listed
            std::fprintf(stderr, "%s\n", doc_search().dump().c_str());
        } else if (verb == "librarywait") {  // the document library's folders read into its index, and what is typed in its search looked for (60 s at most)
            if (!settle_until([&] { return !doc_library().busy() && !doc_library().searching() && !highlights().busy(); }, 60'000)) std::fprintf(stderr, "librarywait: %s\n", doc_library().dump("status").c_str());
        } else if (verb == "packwait") {  // a CMSIS-Pack's fetch done, and the library read again (120 s at most)
            if (!settle_until([&] { return !packs().busy() && !doc_library().busy(); }, 120'000)) std::fprintf(stderr, "packwait: still fetching\n");
        } else if (verb == "librarydump") {  // librarydump:status|docs|find:WORDS|name:WORD
            std::fprintf(stderr, "library %s\n", doc_library().dump(arg).c_str());
        } else if (verb == "noterunwait") {  // until no cell of a note runs, waits or has a picture still to be written (60 s at most); noterunwait:started, until one runs and has given something
            python().settle();
            if (!settle_until([&] { return arg == "started" ? note_run().started() : note_run().settled(); }, 60'000)) std::fprintf(stderr, "noterunwait: timed out\n%s", note_run().dump("kernels").c_str());
        } else if (verb == "noterundump") {  // noterundump:cells|kernels|marks of the note in front (appnoterun.cpp)
            frame();
            std::fprintf(stderr, "noterun %s:\n%s", arg.c_str(), note_run().dump(arg).c_str());
        } else if (verb == "runbookwait") {  // until no step of a runbook's run runs, begins or is written (60 s at most)
            if (!settle_until([&] { return !runbooks().busy() && note_run().settled(); }, 60'000)) std::fprintf(stderr, "runbookwait: timed out\n");
        } else if (verb == "cellswait") {  // until no cell of a notebook, a # %% file or a note runs or is to, a slider's included, and what they gave is read (60 s at most)
            python().settle();
            for (int i = 0; i < 2; ++i) {  // (a frame is what asks for the reading)
                if (!settle_until([&] {
                        cell_sliders().tick();
                        return cell_sliders().settled() && note_run().settled() && notebooks().kernels_idle() && cell_pins().settled();
                    }, 60'000))
                    std::fprintf(stderr, "cellswait: timed out\n");
                frame();
            }
        } else if (verb == "inputwait") {  // until a cell asks for a line to be typed (60 s at most), and what each asks; inputdump: as it is now (appcellinput.cpp)
            python().settle();
            if (!settle_until([&] { return cell_inputs().tick(), cell_inputs().any(); }, 60'000)) std::fprintf(stderr, "inputwait: timed out\n");
            frame();
            std::fprintf(stderr, "inputs:\n%s", cell_inputs().dump().c_str());
        } else if (verb == "inputdump") {
            cell_inputs().tick();
            frame();
            std::fprintf(stderr, "inputs:\n%s", cell_inputs().dump().c_str());
        } else if (verb == "slidersdump") {  // the sliders on show: LINE NAME=VALUE, and where in the window its ends are (appcellslider.cpp)
            frame();
            std::fprintf(stderr, "sliders:\n%s", cell_sliders().dump().c_str());
        } else if (verb == "slide") {  // slide:LINE,FROM,TO[,STEPS], the slider on that line (from 1) dragged from one part of its length (0 to 1) to another, and let go
            frame();
            cell_sliders().slide_for_test(arg, [&](u32 type, float x, float y) {
                SDL_Event m{};
                m.type = type;
                if (type == SDL_EVENT_MOUSE_MOTION) m.motion.x = x, m.motion.y = y, m.motion.state = SDL_BUTTON_LMASK;
                else m.button.button = SDL_BUTTON_LEFT, m.button.x = x, m.button.y = y, m.button.clicks = 1;
                handle(m);
            });
        } else if (verb == "cellpinsdump") {  // the pins of the file in front, each with its cell's line and whether it gives the same; the marks (appcellpins.cpp)
            frame();
            std::fprintf(stderr, "pins:\n%s", cell_pins().dump().c_str());
        } else if (verb == "noteswait") {  // the notes folder read into its index, and what was asked of it answered (60 s at most)
            if (!settle_until([&] { return !notes().busy() && !note_links().busy() && !highlights().busy() && !note_results().busy() && !note_queries().busy() && !note_props().busy() && !code_notes().busy() && !note_cards().busy() && !notes_here().busy() && !requirements().busy() && !note_health().busy() && !note_moves().busy() && !note_plan().busy() && !note_tables().busy() && !literate().busy(); }, 60'000)) std::fprintf(stderr, "noteswait: %s\n", notes().dump("status").c_str());
        } else if (verb == "plandump") {  // the notes' time grid; with an argument, where something of it is painted (appnoteplan.cpp)
            std::fprintf(stderr, "plan %s\n", note_plan().dump(arg).c_str());
        } else if (verb == "notetabledump") {  // the notes' table in front; with an argument, its query, its top lines, where something of it is painted (appnotetableview.cpp)
            std::fprintf(stderr, "table %s\n", note_tables().dump(arg).c_str());
        } else if (verb == "notesdump") {  // notesdump:status|start|find:TYPED, or links|tags|here: the rows of those tabs
            std::fprintf(stderr, "notes %s\n", arg == "links" ? note_links().dump(NoteLinksFeature::kLinks).c_str() : arg == "tags" ? note_links().dump(NoteLinksFeature::kTags).c_str() : arg == "here" ? notes_here().dump().c_str() : notes().dump(arg).c_str());
        } else if (verb == "literatedump") {  // where the note in front and the files it writes differ (LINE: HOW), or "from" the note that writes the file in front
            std::fprintf(stderr, "literate %s\n", literate().dump().c_str());
        } else if (verb == "codenotesdump") {  // the links to notes in the code in front: LINE NAME NOTE:LINE, or "no note"
            std::fprintf(stderr, "codenotes %s\n", code_notes().dump().c_str());
        } else if (verb == "plotswait") {  // plotswait:N, the Plots tab has N figures (20 s at most)
            const size_t n = static_cast<size_t>(std::atoll(arg.c_str()));
            std::string d;
            if (!settle_until([&] { return plots().dump(&d) && std::atoll(d.c_str()) >= static_cast<long long>(n); }, 20'000)) std::fprintf(stderr, "plotswait: %s\n", d.c_str());
        } else if (verb == "livedump") {  // the Live watch tab's lines, joined by |
            std::fprintf(stderr, "%s\n", dbg().debug_live_dump().c_str());
        } else if (verb == "paretodump") {  // the last sweep's FPGA trade-offs: what it counted, and its front's points
            std::fprintf(stderr, "pareto: %s\n", assembly().sweep_pareto_dump().c_str());
        } else if (verb == "livepdump") {  // the probes' notes in the first view, as last drawn
            std::fprintf(stderr, "probes: %s\n", dbg().debug_probe_dump().c_str());
        } else if (verb == "livepwait") {  // livepwait:TEXT, the probes' notes have TEXT in them; livepwait:ranged, one has a range of two values and a sparkline of two bars or more (10 s at most)
            // ("[LOW … HIGH]  ▁▃": LOW below HIGH, then two of U+2581..U+2588.)
            auto ranged = [](const std::string& d) {
                for (size_t at = d.find('['); at != std::string::npos; at = d.find('[', at + 1)) {
                    const char* p = d.c_str() + at + 1;
                    char* end = nullptr;
                    const unsigned long long lo = std::strtoull(p, &end, 10);
                    if (end == p || std::strncmp(end, " \xE2\x80\xA6 ", 5) != 0) continue;
                    p = end + 5;
                    const unsigned long long hi = std::strtoull(p, &end, 10);
                    if (end == p || std::strncmp(end, "]  ", 3) != 0 || lo >= hi) continue;
                    int bars = 0;
                    for (p = end + 3; p[0] == '\xE2' && p[1] == '\x96' && static_cast<unsigned char>(p[2]) >= 0x81 && static_cast<unsigned char>(p[2]) <= 0x88; p += 3) ++bars;
                    if (bars >= 2) return true;
                }
                return false;
            };
            if (!settle_until([&] { const std::string d = dbg().debug_probe_dump(); return arg == "ranged" ? ranged(d) : d.find(arg) != std::string::npos; }, 10'000))
                std::fprintf(stderr, "livepwait: %s\n", dbg().debug_probe_dump().c_str());
        } else if (verb == "livescopedump") {  // the live watch's plot: its trigger, samples, captures
            std::fprintf(stderr, "scope: %s\n", dbg().debug_live_scope_dump().c_str());
        } else if (verb == "livewait") {  // livewait:TEXT, the Live watch tab has TEXT in it; livewait:changed, it is other than it was (10 s at most)
            const std::string was = dbg().debug_live_dump();
            if (!settle_until([&] { const std::string now = dbg().debug_live_dump(); return arg == "changed" ? now != was : now.find(arg) != std::string::npos; }, 10'000))
                std::fprintf(stderr, "livewait: %s\n", dbg().debug_live_dump().c_str());
        } else if (verb == "fwdump") {  // the tab in front's lines, joined by |
            std::string lines = pane_->doc->ed.buf.text(0, pane_->doc->ed.buf.size());
            std::ranges::replace(lines, '\n', '|');
            std::fprintf(stderr, "%s\n", lines.c_str());
        } else if (verb == "boardtabledump") {  // the Option bytes or eFuses tab's lines, joined by | (appactions.cpp)
            std::fprintf(stderr, "%s\n", board_tools().table_dump().c_str());
        } else if (verb == "boardtablewait") {  // the board's table read (or written and read), 30 s at most
            if (!settle_until([&] { return !board_tools().table_busy(); }, 30'000)) std::fprintf(stderr, "boardtablewait: still reading\n");
        } else if (verb == "stackdump") {  // the Stack depth tab's lines, joined by | (appstack.cpp)
            std::fprintf(stderr, "%s\n", stack_depth().dump().c_str());
        } else if (verb == "stackwait") {  // the stack usage files read (30 s at most)
            if (!settle_until([&] { return !stack_depth().busy(); }, 30'000)) std::fprintf(stderr, "stackwait: still reading\n");
        } else if (verb == "embdump") {  // embdump:WHAT, appdevicetree.cpp's: devicetree, dtpins, dtcursor; appemb.cpp's: dma, cycles, gpio, clock, perms, frames, blocks, hover; appregs.cpp's: regs, reset, snap; appchip.cpp's: irqs, protection, rings; appbram.cpp's: memory; apppio.cpp's: pio; appitrace.cpp's: itrace; appdebugdata.cpp's: vectors, logs, logplot, locks; appfarm.cpp's: farm; appbundle.cpp's: bundle; appmatlabjobs.cpp's: matlabjobs; appscriptdebug.cpp's: scriptevents
            std::fprintf(stderr, "emb: %s\n", emb_dump(arg).c_str());
        } else if (verb == "embwait") {  // embwait:WHAT=TEXT, embdump:WHAT has TEXT in it (10 s at most)
            const size_t eq = arg.find('=');
            const std::string what = arg.substr(0, eq), want = eq == std::string::npos ? std::string() : arg.substr(eq + 1);
            auto dump = [&] { return emb_dump(what); };
            if (!settle_until([&] { return dump().find(want) != std::string::npos; }, 10'000)) std::fprintf(stderr, "embwait: %s\n", dump().c_str());
        } else if (verb == "rtosdump") {  // the Kernel tab's lines, joined by |; rtosdump:cursor, its cursor's line (apprtos.cpp)
            std::fprintf(stderr, "%s\n", rtos().dump(arg == "cursor").c_str());
        } else if (verb == "absorbdump") {  // the Absorb tab's lines, joined by | (appgitabsorb.cpp)
            std::fprintf(stderr, "%s\n", git_absorb().dump().c_str());
        } else if (verb == "rangedump") {  // the Versions compared tab's (apprangediff.cpp)
            std::fprintf(stderr, "%s\n", range_diff().dump().c_str());
        } else if (verb == "healthdump") {  // the Stream health tab's lines, joined by | (appstreamhealth.cpp)
            std::fprintf(stderr, "%s\n", stream_health().dump().c_str());
        } else if (verb == "healthwait") {  // healthwait:TEXT, the Stream health tab has TEXT in it (30 s at most)
            if (!settle_until([&] { return stream_health().dump().find(arg) != std::string::npos; }, 30'000)) std::fprintf(stderr, "healthwait: %s\n", stream_health().dump().c_str());
        } else if (verb == "rtoswait") {  // rtoswait:TEXT, the Kernel tab read, with TEXT in it (30 s at most)
            if (!settle_until([&] { return !rtos().busy() && rtos().dump().find(arg) != std::string::npos; }, 30'000)) std::fprintf(stderr, "rtoswait: %s\n", rtos().dump().c_str());
        } else if (verb == "iocdump") {  // iocdump: the Pins tab's lines, joined by |; iocdump:layout, its package's layout (appioc.cpp)
            std::fprintf(stderr, "%s\n", cubemx().dump(arg).c_str());
        } else if (verb == "iocwait") {  // iocwait:TEXT, the Pins tab has TEXT in it, and the package is painted (30 s at most)
            if (!settle_until([&] { return !cubemx().busy() && cubemx().dump({}).find(arg) != std::string::npos; }, 30'000)) std::fprintf(stderr, "iocwait: %s\n", cubemx().dump({}).c_str());
        } else if (verb == "kconfigdump") {  // the Kconfig tab's lines, joined by | (appkconfig.cpp)
            std::fprintf(stderr, "%s\n", kconfig().dump().c_str());
        } else if (verb == "kconfigwait") {  // kconfigwait:TEXT, the Kconfig tab has TEXT in it (30 s at most)
            if (!settle_until([&] { return kconfig().dump().find(arg) != std::string::npos; }, 30'000)) std::fprintf(stderr, "kconfigwait: %s\n", kconfig().dump().c_str());
        } else if (verb == "bindump") {  // the binary inspector in front's lines, joined by |; bindump:strip, its sections' strip; :boxes, its treemap; :click:NAME, one of them pressed (appbinary.cpp)
            std::fprintf(stderr, "%s\n", binary().dump(arg).c_str());
        } else if (verb == "binwait") {  // binwait:TEXT, nothing is being read and the binary inspector in front has TEXT in it (30 s at most)
            if (!settle_until([&] { return !binary().busy() && binary().dump({}).find(arg) != std::string::npos; }, 30'000)) std::fprintf(stderr, "binwait: %s\n", binary().dump({}).c_str());
        } else if (verb == "graphicsdump") {  // the graphics capture's tab in front: its cursor's line, its lines joined by |, each picture as [picture]; what was copied last. With :TEXT, its cursor on the first line with TEXT instead (appgraphics.cpp)
            if (!arg.empty()) {
                graphics().to(arg);
                continue;
            }
            std::fprintf(stderr, "%s\n", graphics().dump().c_str());
        } else if (verb == "graphicswait") {  // the graphics captures are read, and the state of the draw the cursor is on (30 s at most)
            if (!settle_until([&] { return graphics().tick(), !graphics().busy(); }, 30'000)) std::fprintf(stderr, "graphicswait: %s\n", graphics().dump().c_str());
        } else if (verb == "heapdump") {  // the heap map in front's lines, joined by |, without the map's own; heapdump:picture, what it shows; heapdump:click:TEXT, a press on the first block whose words have TEXT (hole: the largest hole) (appheapmap.cpp)
            std::string d;  // (one being drawn again is waited for)
            (void)settle_until([&] { return (d = heap_map().dump(arg)) != "not drawn"; }, 10'000);
            std::fprintf(stderr, "%s\n", d.c_str());
        } else if (verb == "heapwait") {  // heapwait:TEXT, the heap map in front read and drawn, with TEXT in its lines (30 s at most)
            if (!settle_until([&] { return heap_map().dump({}).find(arg) != std::string::npos && heap_map().dump("picture") != "not drawn"; }, 30'000)) std::fprintf(stderr, "heapwait: %s\n", heap_map().dump({}).c_str());
        } else if (verb == "kanbandump") {  // the project board's columns; kanbandump:text, the lines at its top; :at:COLUMN,CARD, where a card is; :drawn, how much was painted (appkanban.cpp)
            std::fprintf(stderr, "kanban %s\n", kanban().dump(arg).c_str());
        } else if (verb == "kanbanwait") {  // the project board is read (30 s at most)
            if (!settle_until([&] { return !kanban().busy(); }, 30'000)) std::fprintf(stderr, "kanbanwait: %s\n", kanban().dump({}).c_str());
        } else if (verb == "audiodump") {  // the sound in front's lines, joined by |; audiodump:picture, what its spectrogram has; :click:PART, a press so far across it (appaudio.cpp)
            std::fprintf(stderr, "%s\n", audio().dump(arg).c_str());
        } else if (verb == "shaderdump") {  // the live shader's lines, joined by |; shaderdump:at:X,Y, the colour there; :state, :clock, :cursor, :device, :pid, :slide:N,PART (appshader.cpp)
            std::fprintf(stderr, "%s\n", shaders().dump(arg).c_str());
        } else if (verb == "shaderwait") {  // the live shader is compiled and drawn, moving or stopped; shaderwait:STATE, in that state; shaderwait:TEXT, its lines have TEXT (60 s at most)
            const auto there = [&] {
                const std::string state = shaders().dump("state");
                if (arg.empty()) return !shaders().busy() && (state == "drawn" || state == "moving" || state == "stopped");
                return state == arg || shaders().dump({}).contains(arg);
            };
            if (!settle_until(there, 60'000)) std::fprintf(stderr, "shaderwait: %s: %s\n", shaders().dump("state").c_str(), shaders().dump({}).c_str());
        } else if (verb == "audiowait") {  // the sound in front is read and drawn (30 s at most)
            if (!settle_until([&] { return !audio().busy() && audio().dump("picture") != "not drawn"; }, 30'000)) std::fprintf(stderr, "audiowait: %s\n", audio().dump({}).c_str());
        } else if (verb == "periphdump") {  // the Peripherals tab's lines, joined by |
            std::fprintf(stderr, "%s\n", dbg().debug_periph_dump().c_str());
        } else if (verb == "plotsaxes") {  // the figure shown's axes: where each is drawn (in points) and its limits
            std::fprintf(stderr, "%s\n", plots().axes_dump().c_str());
        } else if (verb == "plotsdrawn") {  // plotsdrawn:N, the figure shown has been drawn again N times (20 s at most)
            const std::string want = "@" + arg;
            std::string d;
            if (!settle_until([&] { return plots().dump(&d) && d.find(want) != std::string::npos; }, 20'000)) std::fprintf(stderr, "plotsdrawn: %s\n", d.c_str());
        } else if (verb == "plotsdump") {  // the Plots tab's figures, the one shown marked
            std::string d;
            plots().dump(&d);
            std::fprintf(stderr, "%s\n", d.c_str());
        } else if (verb == "pdfdump") {  // the PDF tab in front: what it shows, and how
            std::fprintf(stderr, "%s\n", pdfs().dump().c_str());
        } else if (verb == "pdfpage") {  // pdfpage:N, where its page N is drawn
            std::fprintf(stderr, "page %s at %s\n", arg.c_str(), pdfs().page_rect(std::atoi(arg.c_str())).c_str());
        } else if (verb == "pdfclip" || verb == "pdfopened" || verb == "pdfoutline" || verb == "pdfpin") {  // what Cmd+C copied, the web address a link opened, the outline; pdfpin[:TEXT], where the page pinned (TEXT on it) is
            std::fprintf(stderr, "%s\n", pdfs().dump_more(verb == "pdfpin" ? "pin:" + arg : verb.substr(3)).c_str());
        } else if (verb == "tracewait") {  // the traces being read, read (20 s at most)
            settle_until([&] { return !profiling().trace_loading(); }, 20'000);
        } else if (verb == "systracewait") {  // the system call runs ended, bpftrace's output read, and the traces they opened read (20 s at most)
            settle_until([&] { return !profiling().systrace_busy() && !profiling().trace_loading(); }, 20'000);
        } else if (verb == "systracedump") {  // the last system call or bpftrace run: its command line, and bpftrace's plot's names and lines
            std::fprintf(stderr, "%s\n", profiling().systrace_dump().c_str());
        } else if (verb == "tracedump") {  // tracedump[:status|:tones], the trace tab in front: its title, then its rows as drawn (with :tones, each cell's colour under them)
            std::fprintf(stderr, "%s\n", profiling().trace_dump(arg).c_str());
        } else if (verb == "pcapwait") {  // the captures read, filtered, and what is followed in them (60 s at most: a large one)
            settle_until([&] { return !feature_busy("captures"); }, 60'000);
        } else if (verb == "pcapdump") {  // pcapdump[:rows|:tree|:bytes|:clip], the packet capture in front (pcaptabs.cpp says what each prints)
            std::fprintf(stderr, "%s\n", captures().dump(arg).c_str());
        } else if (verb == "tablewait") {  // the tables read, and their sorts, filters, finds and counts done (20 s at most)
            settle_until([&] { return !sql().busy() && !pipe_plotting_; }, 20'000);  // (a query buffer's statement, a selection's numbers first)
            tables().wait();
        } else if (verb == "tabledump") {  // tabledump[:clip|:info|:opened|:widths], the table tab in front (tabletabs.cpp says what each prints)
            std::fprintf(stderr, "%s\n", tables().dump(arg).c_str());
        } else if (verb == "wavewait") {  // the dumps read, their views read and their tiles on show painted (20 s at most); wavewait:rows, the tab's rows made
            wave_wait(arg == "rows");
        } else if (verb == "swodump") {  // what the SWO tab's DWT packets have said (itm.hpp's report, addresses unnamed)
            std::fprintf(stderr, "%s\n", rtt().swo_dump().c_str());
        } else if (verb == "wavedump") {  // wavedump[:tiles|:at:ROW,TIME|:clip|:load], the wave tab in front (wavetabs.cpp says what each prints)
            std::fprintf(stderr, "%s\n", wave_dump(arg).c_str());
        } else if (verb == "wavenamesagain") {  // wavenamesagain[:held], the design's names asked again of the open dumps (as when its index comes); held: with the wave tab in front's dump locked meanwhile, as its load locks it for each piece
            // (Locked by another thread, as the load's worker locks it: a
            // thread may not try again a lock it holds itself. Undefined,
            // and on macOS the rwlock says EDEADLK, which libstdc++'s
            // try_lock_shared asserts against in a build without -O.)
            const auto w = arg == "held" && pane_->doc && pane_->doc->wave ? WaveTabs::dump(*pane_->doc->wave) : nullptr;
            std::binary_semaphore locked{0}, done{0};
            std::jthread holder;
            if (w) {
                holder = jthread_start([&] {
                    std::unique_lock hold(w->mu);
                    locked.release();
                    done.acquire();
                });
                locked.acquire();
            }
            wave_names_again();
            if (w) done.release();
        } else if (verb == "waveframes") {  // waveframes:MS, MS milliseconds of the main loop: frames drawn, and bytes of the wave tab's dump read
            std::fprintf(stderr, "%s\n", wave_frames(std::atoi(arg.c_str())).c_str());
        } else if (verb == "waveuntil") {  // waveuntil:FILE, the main loop run until FILE is there (a writer done) and nothing more is drawn (20 s at most)
            if (!wave_until(arg)) std::fprintf(stderr, "waveuntil: %s never came\n", arg.c_str());
        } else if (verb == "tcldump") {  // the Tcl session's tool, whether it runs, and its tab's lines (an error's marked !, an object's @)
            std::fprintf(stderr, "%s\n", tcl().dump().c_str());
        } else if (verb == "tclwait") {  // tclwait[:TEXT], every command sent answered (and TEXT among its lines), 20 s at most
            settle_until([&] { return !tcl().busy() && (arg.empty() || tcl().dump().find(arg) != std::string::npos); }, 20'000);
        } else if (verb == "tclsays") {  // tclsays:TEXT, the Tcl console's lines (tcldump's) have TEXT, its command still running or not (20 s at most)
            if (!settle_until([&] { return tcl().dump().find(arg) != std::string::npos; }, 20'000)) std::fprintf(stderr, "tclsays: no \"%s\"\n", arg.c_str());
        } else if (verb == "timebusdump") {  // the time bus (apptimebus.cpp): the shared cursor, then each tab's clock, its numbers as they are
            std::fprintf(stderr, "%s\n", time_bus_dump().c_str());
        } else if (verb == "wavedromdump") {  // the wave tab in front's rows on show, as "Copy as WaveDrom" copies them
            size_t n = 0;
            std::fprintf(stderr, "%s\n", pane_->doc->wave ? WaveTabs::wavedrom(*pane_->doc->wave, &n).c_str() : "no waves");
        } else if (verb == "pintabdump") {  // the Pins tab: its title and its lines
            std::fprintf(stderr, "%s\n", pins().pintab_dump().c_str());
        } else if (verb == "pinswait") {  // the part's pins asked of Vivado, answered (3 minutes at most)
            settle_until([&] { return !pins().busy(); }, 180'000);
        } else if (verb == "iladump") {  // the ILA tab: its title and its lines
            std::fprintf(stderr, "%s\n", ila().dump().c_str());
        } else if (verb == "trigdump") {  // the trigger sequence's tab: its lines
            std::fprintf(stderr, "%s\n", triggers().dump().c_str());
        } else if (verb == "trigwait") {  // a sequence tried, or its analyser's capture come (60 s at most)
            settle_until([&] { return !triggers().busy(); }, 60'000);
        } else if (verb == "insndump") {  // the custom instructions' tab, or (insndump:latency) the interrupt latency's: its lines
            std::fprintf(stderr, "%s\n", custom_insns().dump(arg == "latency").c_str());
        } else if (verb == "insnwait") {  // the program and the simulations looked through (60 s at most)
            settle_until([&] { return !custom_insns().busy(); }, 60'000);
        } else if (verb == "busregsdump") {  // the registers over the bus: the tab's lines
            std::fprintf(stderr, "%s\n", bus_regs().dump().c_str());
        } else if (verb == "cosimdump") {  // the co-simulation: which is chosen, and where the design stopped
            std::fprintf(stderr, "%s\n", cosim().dump().c_str());
        } else if (verb == "simcomparedump") {  // a simulator and the board compared: their tab
            std::fprintf(stderr, "%s\n", sim_compare().dump().c_str());
        } else if (verb == "simcomparewait") {  // the comparison asked for made (120 s at most)
            settle_until([&] { return !sim_compare().busy(); }, 120'000);
        } else if (verb == "hostlogicdump") {  // the logic run here: the tab of its hardware calls
            std::fprintf(stderr, "%s\n", host_logic().dump().c_str());
        } else if (verb == "hostlogicwait") {  // what was asked of it done: a setup, a build, the program started (60 s at most); hostlogicwait:over, the program ended too
            settle_until([&] { return !host_logic().busy() && (arg != "over" || !host_logic().running()); }, 60'000);
        } else if (verb == "simdebugdump") {  // a simulation debugged line by line: its waves, and the time their cursor was put at
            settle_until([&] { return !sim_debug().busy(); }, 30'000);
            std::fprintf(stderr, "%s\n", sim_debug().dump().c_str());
        } else if (verb == "cosimwait") {  // what was asked of it done: a setup, a build started, the waves' cursor put (60 s at most); cosimwait:over, its simulator ended too
            settle_until([&] { return !cosim().busy() && (arg != "over" || !cosim().simulating()); }, 60'000);
        } else if (verb == "checkpointwait") {  // a simulation with checkpoints over, and its waves joined (60 s at most)
            settle_until([&] { return !checkpoints().busy(); }, 60'000);
        } else if (verb == "busregswait") {  // the register maps read, and what was asked of the bridge answered (30 s at most)
            settle_until([&] { return !bus_regs().busy(); }, 30'000);
        } else if (verb == "handoffwait") {  // a hardware handoff read, and the software made of it written (60 s at most)
            settle_until([&] { return !handoffs().busy(); }, 60'000);
        } else if (verb == "ilawait") {  // what was asked of Vivado for the ILA tab, answered (3 minutes at most)
            settle_until([&] { return !ila().busy(); }, 180'000);
        } else if (verb == "timingdump") {  // the Timing tab: its title and its lines
            std::fprintf(stderr, "%s\n", fpga_runs().timing_dump().c_str());
        } else if (verb == "flashweardump") {  // the Flash wear tab: each sector's erases and use, what is chosen
            std::fprintf(stderr, "%s\n", flash_wear().dump().c_str());
        } else if (verb == "netlistdump") {  // a vendor's schematic: what is drawn, what is chosen, the path
            std::fprintf(stderr, "%s\n", netlist().dump().c_str());
        } else if (verb == "netlistwait") {  // the netlist read (or written by Vivado) and drawn (60 s at most)
            if (!settle_until([&] { return !netlist().busy(); }, 60'000)) std::fprintf(stderr, "netlistwait: still at it\n");
        } else if (verb == "usedump") {  // the Utilization tab's lines, joined by | (appfpgause.cpp)
            std::fprintf(stderr, "%s\n", fpga_use().dump().c_str());
        } else if (verb == "usemapdump") {  // its treemap's boxes
            std::fprintf(stderr, "%s\n", fpga_use().map_dump().c_str());
        } else if (verb == "usetrenddump") {  // the Trend tab's lines
            std::fprintf(stderr, "%s\n", fpga_use().trend_dump().c_str());
        } else if (verb == "usewait") {  // the builds that ended read and kept, the modules or the trend read and painted (30 s at most)
            if (!settle_until([&] { return !fpga_runs().busy() && !fpga_use().busy(); }, 30'000)) std::fprintf(stderr, "usewait: still at it\n");
        } else if (verb == "floorplandump") {  // the Floorplan tab: the chip, what it shows, what is chosen, the path
            std::fprintf(stderr, "%s\n", floorplan().dump().c_str());
        } else if (verb == "asicflowdump") {  // the ASIC flow tab's lines, joined by |
            std::fprintf(stderr, "%s\n", asic_flow().dump().c_str());
        } else if (verb == "asicflowwait") {  // a run read, the builds that ended with it; asicflowwait:TEXT, and TEXT in the tab (30 s at most)
            if (!settle_until([&] { return !fpga_runs().busy() && !asic_flow().busy() && (arg.empty() || asic_flow().dump().find(arg) != std::string::npos); }, 30'000))
                std::fprintf(stderr, "asicflowwait: still at it: %s\n", asic_flow().dump().c_str());
        } else if (verb == "floorplanwait") {  // the floorplan read (or written by Vivado) and painted (60 s at most)
            if (!settle_until([&] { return !floorplan().busy(); }, 60'000)) std::fprintf(stderr, "floorplanwait: still at it\n");
        } else if (verb == "kicaddump") {  // the board's tab: its drawing, the sources' chips, what is chosen, the link with KiCad
            std::fprintf(stderr, "%s\n", kicad_probe().dump().c_str());
        } else if (verb == "kicadwait") {  // the project read and the drawing painted; kicadwait:TEXT, and TEXT in what kicaddump says (20 s at most)
            const auto kicad_busy = [&] { return std::ranges::any_of(features_busy(), [](const char* f) { return std::string_view(f) == "kicad"; }); };
            if (!settle_until([&] { return !kicad_busy() && (arg.empty() || kicad_probe().dump().find(arg) != std::string::npos); }, 20'000)) std::fprintf(stderr, "kicadwait: still at it: %s\n", kicad_probe().dump().c_str());
        } else if (verb == "floorplanclick" || verb == "netlistclick" || verb == "kicadclick") {  // floorplanclick:NAME, netlistclick:NAME, kicadclick:NET (or R1, or R1.2), a click on that cell of the floorplan or the vendor's schematic in front, or on that of the board, where it is drawn
            float x = 0, y = 0;
            if (!(verb == "netlistclick" ? netlist().window_at(arg, &x, &y) : verb == "kicadclick" ? kicad_probe().window_at(arg, &x, &y) : floorplan().window_at(arg, &x, &y))) {
                std::fprintf(stderr, "%s: no cell %s on show\n", std::string(verb).c_str(), arg.c_str());
            } else {
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.button = SDL_BUTTON_LEFT;
                e.button.x = x / density_, e.button.y = y / density_, e.button.clicks = 1;
                handle(e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                handle(e);
            }
        } else if (verb == "resultswait") {  // what the FPGA builds that ended came to read from their reports (20 s at most)
            settle_until([&] { return !fpga_runs().busy(); }, 20'000);
        } else if (verb == "simwait") {  // the dumps of the simulation runs that ended looked for (20 s at most), and opened
            settle_until([&] { return !sim_runs().busy(); }, 20'000);
        } else if (verb == "pdftextat") {  // pdftextat:N:TEXT, where TEXT is on page N (its text read): x0,y0,x1,y1 in pixels
            std::fprintf(stderr, "%s at %s\n", arg.c_str(), pdfs().dump_more(arg).c_str());
        } else if (verb == "pixel") {  // pixel:X,Y, the colour of the last frame there (pixels, not points)
            int x = 0, y = 0, w = 0, h = 0;
            std::sscanf(arg.c_str(), "%d,%d", &x, &y);
            std::vector<u8> rgba;
            if (gpu_->read_pixels(rgba, &w, &h) && x >= 0 && y >= 0 && x < w && y < h) {
                const u8* p = rgba.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
                std::fprintf(stderr, "pixel %d,%d: %d %d %d\n", x, y, p[0], p[1], p[2]);
            } else {
                std::fprintf(stderr, "pixel %d,%d: none\n", x, y);
            }
        } else if (verb == "gpulose") {  // the GPU's device taken as lost, as a GPU reset or a driver after suspend loses it: the next frame finds it so and makes it again
            gpu_->test_lose();
            dirty_ = true;
        } else if (verb == "gpudump") {  // how many times the GPU's device has been made again, and whether frames fail
            std::fprintf(stderr, "gpu: made again %u, failing %d, waiting %s\n", gpu_->device_generation(), frames_failed_, device_retry_ns_ ? "yes" : "no");
        } else if (verb == "shotnow") {  // shotnow:FILE.bmp, a frame drawn now and written as --shot writes the last (a flash under way, say)
            term_sync();
            dirty_ = true;  // (drawn now, though nothing has changed)
            std::vector<u8> rgba;
            int w = 0, h = 0;
            SDL_Surface* s = frame() == Renderer::kDrawn && gpu_->read_pixels(rgba, &w, &h) ? SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, rgba.data(), w * 4) : nullptr;
            if (!s || !SDL_SaveBMP(s, arg.c_str())) std::fprintf(stderr, "shotnow: cannot write %s\n", arg.c_str());
            SDL_DestroySurface(s);
        } else if (verb == "reload") {  // what coming back to the window does: files changed on disk read again
            reload_changed();
        } else if (verb == "pinch") {  // pinch:SCALE, a touchpad's pinch (over where the mouse was put)
            e.type = SDL_EVENT_PINCH_UPDATE;
            e.pinch.scale = static_cast<float>(std::atof(arg.c_str()));
            handle(e);
        } else if (verb == "buildpanel") {  // the side panel's Build tab
            if (!panel_px()) panel_toggle();
            panel_show_build();
        } else if (verb == "projdump") {  // the projection boxes' values beside their lines, once the run under way has ended
            std::fprintf(stderr, "%s\n", proj_boxes().dump().c_str());
        } else if (verb == "locatedump") {  // the fault last located: its five most suspect lines (file:line score (failing passing))
            testing().dump();
            std::fprintf(stderr, "%s\n", testing().located_dump().c_str());
        } else if (verb == "coveragedump") {  // the coverage of the file in front, and each file's share
            std::fprintf(stderr, "%s\n", testing().coverage_dump().c_str());
        } else if (verb == "testdump") {  // the tests found (finding and running them waited for), and how each went; testdump:rows, the Tests tab's rows; testdump:said, each with its failure's message; testdump:live:N, once N are marked while the run goes on; testdump:twice:N, after a double click on row N of the tab (from 0)
            if (arg == "rows") frame();
            std::fprintf(stderr, "%s\n", testing().dump(arg).c_str());
        } else if (verb == "pipelinedump") {  // the pipeline's page, once its steps have run
            pipelines().tick();  // (what was just typed seen)
            for (const u64 until = now_ns() + 30'000'000'000ull; pipelines().busy() && now_ns() < until;) loop_once(20);
            std::fprintf(stderr, "%s\n", pipelines().dump().c_str());
        } else if (verb == "fixturewait") {  // the tests' fixtures, asked for, drawn (pytest lists them where no tests have run)
            testing().fixtures_settle();
        } else if (verb == "stressdump") {  // the stress test's tab's text, once its runs have ended
            std::fprintf(stderr, "%s\n", testing().stress_dump().c_str());
        } else if (verb == "runconfchoose") {  // runconfchoose:NAME, the Run button set to that run configuration
            builds().build_settle();
            if (!run_config_choose(arg)) std::fprintf(stderr, "runconfchoose: no \"%s\"\n", arg.c_str());
        } else if (verb == "runconfdump") {  // the run configuration chosen, and what Debug and Profile would run
            builds().build_settle();
            const BuildTask* t = run_config();
            std::fprintf(stderr, "%s | debug: %s | profile: %s\n", t ? t->name.c_str() : "none", debug().target().c_str(), profiling().prof_target().c_str());
        } else if (verb == "builddump") {  // the tasks found (by system; > the Run button's), how the last run went, and the long tasks' runs
            std::fprintf(stderr, "%s\n", builds().build_dump(arg).c_str());  // (builddump:text, the last run's output; builddump:NAME, a long task's)
        } else if (verb == "runswait") {  // the Recent Runs feed's work done (a run kept, a page made: 10 s at most)
            settle_until([&] { return runs().idle(); }, 10'000);
        } else if (verb == "runsdump") {  // the Recent Runs feed's rows, once the runs that ended are kept (kind name summary | ...)
            settle_until([&] { return runs().idle(); }, 10'000);
            runs().refresh();
            settle_until([&] { return runs().idle(); }, 10'000);
            std::fprintf(stderr, "runs: %s\n", runs().dump().c_str());
        } else if (verb == "buildtextwait") {  // buildtextwait:TEXT, the last run's output (builddump:text's) has TEXT in it (10 s at most)
            if (!settle_until([&] { return builds().build_dump("text").find(arg) != std::string::npos; }, 10'000))
                std::fprintf(stderr, "buildtextwait: no \"%s\" in %s\n", arg.c_str(), builds().build_dump("text").c_str());
        } else if (verb == "servicewait") {  // servicewait:NAME, that service answers (30 s at most; as builddump:services has it)
            if (!settle_until([&] { return builds().build_dump("services").find("[" + arg + ": ready]") != std::string::npos; }, 30'000))
                std::fprintf(stderr, "servicewait: %s\n", builds().build_dump("services").c_str());
        } else if (verb == "rerunwait") {  // rerunwait:N, a task run again as files change was run again N times, and that has ended (0: its folder is watched; 30 s at most)
            if (!settle_until([&] { return builds().build_watch_ran(static_cast<u32>(std::atoi(arg.c_str()))); }, 30'000))
                std::fprintf(stderr, "rerunwait: %s\n", builds().build_dump("watches").c_str());
        } else if (verb == "buildolder") {  // buildolder:S, the long tasks running made S seconds older (as if they had run that long)
            builds().build_older(std::atoi(arg.c_str()));
        } else if (verb == "autosavewait") {  // editor.autosave has nothing left to save by itself (5 s at most)
            autosave_note();
            if (!settle_until([&] { return autosave_wait_ms() < 0; }, 5'000)) std::fprintf(stderr, "autosavewait: still waiting\n");
        } else if (verb == "blur") {  // the window behind another (what that does, as the event does it)
            SDL_Event ev{};
            ev.type = SDL_EVENT_WINDOW_FOCUS_LOST;
            handle_event(ev);
        } else if (verb == "notifywait") {  // the system's notifications on their way, handed over (5 s at most)
            system_notify_wait();
        } else if (verb == "tickdump") {  // how long blit would sleep before it draws again for a long task's time (-1: it would not); tickdump:inspector, before the Targets window or the Inspector has something to do
            std::fprintf(stderr, "%d\n", arg == "inspector" ? lab_wait_ms() : build_wait_ms());
        } else if (verb == "serial") {  // serial:PATH[,BAUD], a serial tab on that port (as "Open a serial port…" with a path typed: ssh://host/dev/... there)
            const size_t comma = arg.find(',');
            const SerialPortId id = serial_mon().port_at(arg.substr(0, comma));
            SerialConfig cfg;
            cfg.baud = comma == std::string::npos ? cfg_.serial_baud : static_cast<u32>(std::atol(arg.c_str() + comma + 1));
            SerialReturn ret = SerialReturn::kCR;
            serial_return_parse(cfg_.serial_line_end, &ret);
            serial_mon().open(id, cfg, ret, nullptr);
        } else if (verb == "link") {  // link:KIND,PORT[,listen][,defmt=ELF][,channel=N][,jlink=N][,file=PATH], a board stream's tab on a port here (or a file), opened by hand
            LinkSpec spec;
            size_t at = 0;
            for (int k = 0; at <= arg.size(); ++k) {
                const size_t comma = arg.find(',', at);
                const std::string w = arg.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
                if (k == 0) spec.plan.kind = w;
                else if (k == 1) spec.plan.port = static_cast<u16>(std::atoi(w.c_str()));
                else if (w == "listen") spec.plan.listen = true;
                else if (w.starts_with("defmt=")) spec.plan.defmt = true, spec.plan.input = false, spec.elf = w.substr(6);
                else if (w.starts_with("jlink=")) spec.plan.greeting = jlink_channel(std::atoi(w.c_str() + 6));  // (J-Link's string for that channel)
                else if (w.starts_with("file=")) spec.plan.file = w.substr(5);
                else if (w.starts_with("channel=")) spec.plan.channel = std::atoi(w.c_str() + 8);
                if (comma == std::string::npos) break;
                at = comma + 1;
            }
            spec.plan.name = spec.plan.kind == "rtt" ? "RTT " + std::to_string(std::max(0, spec.plan.channel)) : "Board output";
            spec.dir = build_root().empty() ? default_workdir() : build_root();
            term_open_link(std::move(spec), crash_decode().options_of(nullptr), true);
        } else if (verb == "rttdump") {  // the board streams' tabs (each "TITLE: state kind port kept gaps ..."), and OpenOCD's drivers' steps
            rtt().sync();
            std::fprintf(stderr, "%s\n", rtt().dump().c_str());
        } else if (verb == "rttwait") {  // rttwait:TEXT, what rttdump prints has TEXT in it (10 s at most)
            if (!settle_until([&] { return rtt().dump().find(arg) != std::string::npos; }, 10'000))
                std::fprintf(stderr, "rttwait: no \"%s\" in %s\n", arg.c_str(), rtt().dump().c_str());
        } else if (verb == "scpiwait") {  // scpiwait:N, the instruments' logs have taken N readings between them (10 s at most)
            const u64 n = static_cast<u64>(std::atoll(arg.c_str()));
            const auto got = [&] { return scpi().readings() + rails().readings(); };
            if (!settle_until([&] { return got() >= n; }, 10'000)) std::fprintf(stderr, "scpiwait: %llu readings, not %llu\n", static_cast<unsigned long long>(got()), static_cast<unsigned long long>(n));
        } else if (verb == "serialwait") {  // "Open a serial port…" has listed the ports (and opened the box with them)
            serial_mon().settle();
        } else if (verb == "serialdump") {  // the serial tab in front (else on show, else the only one): its title, state, settings, line changes done; then the picker's last rows
            std::fprintf(stderr, "%s\n", serial_mon().dump().c_str());
        } else if (verb == "serialstate") {  // serialstate:STATE, the serial tab (as serialdump's) is open, gone, released or opening (10 s at most)
            // (The main loop run meanwhile, as when one waits for it: a tab
            // asked for before the folder's tasks were read opens once they
            // are, as build_sync runs what waited for them.)
            const bool there = settle_until(
                [&] {
                    term_sync();  // (the tabs' titles from their state, as it is read just after)
                    const std::shared_ptr<SerialTab> s = serial_mon().here(nullptr, false);
                    return s && s->dump().starts_with(arg + " ");
                },
                10'000);
            term_sync();  // (and once more: the port may have opened between the title made and the state asked for)
            if (!there) std::fprintf(stderr, "serialstate: not %s: %s\n", arg.c_str(), serial_mon().dump().c_str());
        } else if (verb == "serialrelease") {  // serialrelease:SERIAL-OR-PORT, as a flash of a board with that probe or port lets go of it
            Board b;
            (arg.starts_with("/") ? b.port : b.probe) = arg;
            if (bench_loan) device_desk().give_back(std::exchange(bench_loan, 0), {});
            DeviceClaim c = board_claim(b, build_root(), "a flash of the tests'");
            device_desk().borrow(c, [](u64 loan, const std::string& why) {
                bench_loan = loan;
                if (!loan) std::fprintf(stderr, "serialrelease: %s\n", why.c_str());
            });
        } else if (verb == "serialreclaim") {  // and given back, as the flash's end does
            if (bench_loan) device_desk().give_back(std::exchange(bench_loan, 0), {});
        } else if (verb == "desk") {  // desk, who holds what, who lent it and who waits for it
            std::fprintf(stderr, "%s\n", device_desk().dump().c_str());
        } else if (verb == "serialrtt") {  // serialrtt:N, N keys typed one at a time to a board that echoes them, each waited for: the round trip's median and 90th percentile (for measuring)
            Doc* d = nullptr;
            const std::shared_ptr<SerialTab> s = serial_mon().here(&d, false);
            std::vector<double> ms;
            for (int i = 0; s && d && i < std::max(1, std::atoi(arg.c_str())); ++i) {
                const u64 had = s->came(), t0 = now_ns();
                terms().send(*d, "x");
                while (s->came() == had && now_ns() - t0 < 5'000'000'000ull) std::this_thread::sleep_for(std::chrono::microseconds(50));
                ms.push_back(static_cast<double>(now_ns() - t0) / 1e6);
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            std::ranges::sort(ms);
            if (ms.empty()) std::fprintf(stderr, "serialrtt: no serial tab\n");
            else std::fprintf(stderr, "serialrtt median %.2f ms, p90 %.2f ms, of %zu\n", ms[ms.size() / 2], ms[ms.size() * 9 / 10], ms.size());
        } else if (verb == "forward") {  // forward:TYPED, a port on the project's machine reached here (as "Reach a port on the project's machine…" with TYPED)
            std::string host, there;
            if (split_remote(build_root(), &host, &there)) forwards().forward_open(host, arg);
            else std::fprintf(stderr, "forward: the project is on this machine\n");
        } else if (verb == "jobswait") {  // jobswait[:TEXT], the batch jobs' asks answered (and their rows with TEXT in them)
            settle_until([&] { return !slurm().jobs_busy() && (arg.empty() || slurm().jobs_dump().find(arg) != std::string::npos); }, 30'000);
            slurm().jobs_sync();
        } else if (verb == "jobsdump") {  // the Jobs section's rows, and the status bar's word
            std::fprintf(stderr, "%s\n", slurm().jobs_dump().c_str());
        } else if (verb == "editwait") {  // files asked for by an EDITOR (blit -w, or blit-agent --edit there) opened, and waited on
            settle_until([&] { return instances().edits_opened(); }, 30'000);
        } else if (verb == "forwardwait") {  // each -R port listening there, or failed (and said)
            settle_until([&] { return forwards().forward_settled(); }, 30'000);
            forwards().forward_sync();
        } else if (verb == "listening") {  // listening:FILE, the ports `ss -ltnpH` or `lsof` printed in FILE, as the port picker reads them
            std::string text;
            fs_read(arg, &text);
            std::string out;
            for (const ListeningPort& p : listening_ports(text)) out += (out.empty() ? "" : " | ") + std::to_string(p.port) + " " + p.where + (p.program.empty() ? "" : " " + p.program);
            std::fprintf(stderr, "%s\n", out.empty() ? "none" : out.c_str());
        } else if (verb == "share") {  // share[:port=N|unix|lan|ssh=HOST], this session shared; print the join string
            ShareHow how;
            if (arg.starts_with("port=")) how.port = static_cast<u16>(std::atoi(arg.c_str() + 5));
            how.unix_socket = arg == "unix";
            how.lan = arg == "lan";
            if (arg.starts_with("ssh=")) how.ssh = arg.substr(4);
            if (sharing().start(how)) std::fprintf(stderr, "share: %s\n", sharing().join_string().c_str());
        } else if (verb == "sharejoin") {  // sharejoin:JOIN, a shared session joined (sharewait waits for the welcome)
            sharing().join(arg);
        } else if (verb == "sharestop") {  // sharing stopped, or the session left
            sharing().stop();
        } else if (verb == "sharewait") {  // sharewait[:TEXT], sharedump has TEXT in it (!TEXT: not) and no edit of ours waits for the host (10 s at most)
            if (!settle_until([&] { return sharing().settled(arg); }, 10'000)) std::fprintf(stderr, "sharewait: not \"%s\": %s\n", arg.c_str(), sharing().dump().c_str());
        } else if (verb == "sharedump") {  // the session: who this is, the others and where each is, the files and their versions, who is followed
            std::fprintf(stderr, "%s\n", sharing().dump().c_str());
        } else if (verb == "sharetext") {  // sharetext:NAME, that shared file's text here, its lines joined by "|"
            std::fprintf(stderr, "%s\n", sharing().file_text(arg).c_str());
        } else if (verb == "sharetextwait") {  // sharetextwait:NAME|TEXT, that shared file's text here (sharetext's) has TEXT in it (10 s at most)
            const size_t bar = arg.find('|');
            const std::string name = arg.substr(0, bar), want = bar == std::string::npos ? std::string() : arg.substr(bar + 1);
            if (!settle_until([&] { return sharing().file_text(name).find(want) != std::string::npos; }, 10'000)) std::fprintf(stderr, "sharetextwait: %s\n", sharing().file_text(name).c_str());
        } else if (verb == "sharefollow") {  // sharefollow[:NAME], that one followed (none: no longer)
            sharing().follow(arg);
        } else if (verb == "sharehold") {  // sharehold:1, what comes over the session left waiting (edits made meanwhile are concurrent); sharehold:0 takes it in
            sharing().hold(arg == "1");
        } else if (verb == "shareterm") {  // the terminal in front shown to the guests (or no longer)
            sharing().term();
        } else if (verb == "sharejoinstr") {  // the join string, as the host would give it
            std::fprintf(stderr, "%s\n", sharing().join_string().c_str());
        } else if (verb == "shareot") {  // shareot:N, N cases of concurrent edits transformed (share_selftest), seeds 1 to 5
            const int n = std::max(1, std::atoi(arg.c_str()));
            std::string bad;
            for (u32 seed = 1; seed <= 5 && bad.empty(); ++seed) bad = share_selftest(n, seed);
            std::fprintf(stderr, "%s\n", bad.empty() ? ("ot: " + std::to_string(5 * n) + " cases converged").c_str() : bad.c_str());
        } else if (verb == "portsprinted") {  // portsprinted:TEXT, the ports a terminal's line TEXT names (each "PORT URL"), "|" between, to stderr
            std::string said;
            for (const PrintedPort& p : blit::ports_printed(arg)) said += (said.empty() ? "" : " | ") + std::to_string(p.port) + (p.url.empty() ? "" : " " + p.url);
            std::fprintf(stderr, "%s\n", said.empty() ? "none" : said.c_str());
        } else if (verb == "keptwait") {  // the list of kept terminals as last asked for (10 s at most)
            settle_until([&] { return kept_terms().settled(); }, 10'000);
        } else if (verb == "kernelslooked") {  // the kernels kept running, of the files opened and for the list, have been looked for (10 s at most)
            settle_until([&] { return kept_kernels().tick(), kept_kernels().settled(); }, 10'000);
        } else if (verb == "forwarddump") {  // each port reached here: its address, what it reaches, and its connections now (what went wrong with one said first)
            forwards().forward_sync();
            std::fprintf(stderr, "%s\n", forwards().forward_dump().c_str());
        } else if (verb == "probedump") {  // the probe picker's last listing (waited for): each row's role, kind, ids and text
            std::fprintf(stderr, "%s\n", probe_picker().dump().c_str());
        } else if (verb == "probewait") {  // the probe picker has listed the devices (and opened the box with them), or written the board chosen
            probe_picker().settle();
        } else if (verb == "flashwait") {  // "Flash the board": its build first, and its image found (then buildwait waits for the tool)
            if (!flashing().settle()) std::fprintf(stderr, "flashwait: the flash still being got ready at its limit\n");
        } else if (verb == "bramwait") {  // the program put in a bitstream's block RAM (the build before it, and the tool), then the flash as flashwait has it
            if (!flashing().settle() || !settle_until([&] { return !build_first_busy() && !bram().busy(); }, 60'000) || !flashing().settle()) std::fprintf(stderr, "bramwait: still under way at its limit\n");
        } else if (verb == "syncwait") {  // what a build there made, on its way here
            if (!settle_until([&] { return !artifacts().busy(); }, 60'000)) std::fprintf(stderr, "syncwait: still fetching at its limit\n");
        } else if (verb == "layoutwait") {  // the flash's layout and the regions' use, read after a build or for "Show the flash layout"
            if (!settle_until([&] { return !flash_layout().busy(); }, 60'000)) std::fprintf(stderr, "layoutwait: still reading at its limit\n");
        } else if (verb == "firmwarewait") {  // an ESP-IDF or PlatformIO Monitor: the ports its board could be on, listed and taken
            firmware().settle();
        } else if (verb == "buildlook") {  // buildlook:N, the folder looked at for its tasks N times, waited for: the first look's time, and the rest's median
            const int n = std::max(1, std::atoi(arg.c_str()));
            std::vector<double> ms;
            for (int i = 0; i < n; ++i) {
                build_changed();
                const u64 t0 = now_ns();
                builds().build_settle();
                ms.push_back(static_cast<double>(now_ns() - t0) / 1e6);
            }
            const double first = ms.front();
            std::vector<double> later(ms.begin() + 1, ms.end());
            std::ranges::sort(later);
            std::fprintf(stderr, "buildlook: first %.3f ms, median %.3f ms of %d\n", first, later.empty() ? first : later[later.size() / 2], n);
        } else if (verb == "flashdump") {  // the flash object of the board flashed, as read back from run.json
            std::fprintf(stderr, "%s\n", flashing().dump().c_str());
        } else if (verb == "capturewait") {  // "Capture a frame": the capture waited for (60 s at most)
            frame_capture().settle();
        } else if (verb == "boardplan") {  // boardplan (F5's) or boardplan:attach, what the run configuration's board preset starts
            builds().build_settle();
            std::fprintf(stderr, "%s\n", dbg().debug_board_dump(arg == "attach").c_str());
        } else if (verb == "boarddump") {  // the board of the run configuration chosen, as read back from run.json
            builds().build_settle();
            const BuildTask* t = run_config();
            if (!t || !t->board.set) {
                std::fprintf(stderr, "no board\n");
            } else {
                const Board& b = t->board;
                std::fprintf(stderr, "%s: probe %s %s %s gdb=%s | port %s baud %d | chip %s elf %s svd %s flash %s debug %s\n", t->name.c_str(), b.probe_kind.c_str(), b.probe.c_str(), b.probe_usb.c_str(),
                             b.probe_gdb.c_str(), b.port.c_str(), b.baud, b.chip.c_str(), b.elf.c_str(), b.svd.c_str(), b.flash.c_str(), b.debug.c_str());
            }
        } else if (verb == "buildmarks") {  // the build's problems underlined in the split in front (line:columns and kind), and the cursor line's words
            std::fprintf(stderr, "%s\n", build_marks_dump().c_str());
        } else if (verb == "buildrun") {  // buildrun:name runs that task (buildrun alone: the Run button's)
            builds().build_settle();
            if (!builds().build_run_named(arg, true)) std::fprintf(stderr, "buildrun: no \"%s\"\n", arg.c_str());
        } else if (verb == "coverageread") {  // coverageread:PATH, "Load coverage from a file…" with that file chosen (then settle)
            cpp_depth().coverage_open(arg);
        } else if (verb == "speed") {  // speed, the loops' and the shared cache lines' marks in the file in front, once its compiler is done
            std::fprintf(stderr, "%s\n", speed().dump().c_str());
        } else if (verb == "remarksread") {  // remarksread:PATH, "Read the optimisation remarks…" with that file or folder chosen (buildwait, then settle)
            cpp_depth().remarks_open(arg);
        } else if (verb == "problemsread") {  // problemsread:PATH, "Read the problems from this file" with that file chosen (buildwait waits for it)
            build_read(arg);
        } else if (verb == "settle") {  // settle[:MS], the main loop run until nothing is working off it and nothing more comes (20 s at most), else what still is
            if (!settle(arg.empty() ? 20'000 : static_cast<u64>(std::atoll(arg.c_str())))) {
                std::string what;
                for (const std::string& b : busy_now()) what += (what.empty() ? "" : ", ") + b;
                std::fprintf(stderr, "settle: still busy: %s\n", what.empty() ? "nothing, but events still coming" : what.c_str());
            }
        } else if (verb == "buildsettle") {  // the folder looked at for its tasks and its targets, as blit does as it starts, and what it found taken
            builds().build_settle();
            // (Looked through, not only not being looked through: the first
            // look starts with the first frame, which may not have been yet.)
            settle_until([&] { return lab_scanned() && !lab_busy(); }, 10'000);
        } else if (verb == "buildwait") {  // buildwait[:MS], the task run has ended, and the targets being listed are (60 s at most, or MS)
            if (!build_wait(arg.empty() ? 60'000 : static_cast<u64>(std::atoll(arg.c_str())))) std::fprintf(stderr, "buildwait: still running at its limit (%s)\n", build_wait_left().c_str());
        } else if (verb == "progressdump") {  // the Run button's words and the last run's task row's (an engine's stage, then what it came to)
            std::fprintf(stderr, "%s\n", build_progress_dump().c_str());
        } else if (verb == "progresswait") {  // progresswait:TEXT, the Run button's words or the task row's have TEXT in them (10 s at most)
            if (!settle_until([&] { return build_progress_dump().find(arg) != std::string::npos; }, 10'000))
                std::fprintf(stderr, "progresswait: no \"%s\" in %s\n", arg.c_str(), build_progress_dump().c_str());
        } else if (verb == "enginerun") {  // enginerun:[host=H] [pty] [timeout=MS] [cancel=MS after its first line] [json] [raw] [input=TEXT] [inputlines=N, how many lines came said, not each] -- COMMAND, run by /bin/sh as an engine: its lines, then how it ended
            EngineSpec spec;
            u32 cancel_ms = 0;
            const size_t dashes = arg.starts_with("-- ") ? 0 : arg.find(" -- ");
            std::string opts = dashes == std::string::npos ? std::string() : arg.substr(0, dashes);
            for (size_t at = 0; at < opts.size();) {
                const size_t sp = std::min(opts.find(' ', at), opts.size());
                const std::string w = opts.substr(at, sp - at);
                if (w.starts_with("host=")) spec.host = w.substr(5);
                else if (w == "pty") spec.pty = true;
                else if (w == "json") spec.json = true;
                else if (w == "raw") spec.raw = true;
                else if (w.starts_with("timeout=")) spec.timeout_ms = static_cast<u32>(std::atoi(w.c_str() + 8));
                else if (w.starts_with("cancel=")) cancel_ms = static_cast<u32>(std::atoi(w.c_str() + 7));
                else if (w.starts_with("input=")) spec.input = w.substr(6) + "\n";
                else if (w.starts_with("inputlines="))
                    for (long k = std::atol(w.c_str() + 11); k > 0; --k) spec.input += "a line of the text given to it\n";
                at = sp + 1;
            }
            spec.argv = {"/bin/sh", "-c", dashes == std::string::npos ? arg : arg.substr(dashes + (dashes ? 4 : 3))};
            std::mutex mu;
            std::string out;
            std::atomic<u64> first_ns{0}, end_ns{0};
            const bool many = opts.find("inputlines=") != std::string::npos;
            size_t lines = 0;
            static constexpr const char* kStream[] = {"", "out", "err", "redrawn"};
            const std::shared_ptr<Engine> engine = Engine::run(
                spec,
                [&](std::string_view line, Engine::Stream s) {
                    std::lock_guard lock(mu);
                    if (!first_ns) first_ns = now_ns();
                    ++lines;
                    if (!many) out += std::string(kStream[s]) + ": " + std::string(line) + "\n";
                },
                [&](const EngineExit& x) {
                    std::lock_guard lock(mu);
                    end_ns = now_ns();
                    if (many) out += std::to_string(lines) + " lines\n";
                    out += "exit: " + std::to_string(x.code) + (x.started ? "" : " (not started: " + x.error + ")") + (x.timed_out ? " (timed out)" : "") +
                           (x.cancelled ? " (cancelled)" : "") + (x.started && !x.error.empty() ? " (" + x.error + ")" : "");
                },
                [&](const json::Value& v, Engine::Stream s) {
                    std::lock_guard lock(mu);
                    out += std::string(kStream[s]) + " json:";
                    for (const json::Value m : v) out += " " + std::string(m.key()) + "=" + (m.is_string() ? std::string(m.str()) : std::to_string(m.integer()));
                    out += "\n";
                });
            if (cancel_ms) {
                for (int k = 0; k < 3000 && !first_ns && engine->running(); ++k) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                std::this_thread::sleep_for(std::chrono::milliseconds(cancel_ms));
                engine->cancel();
            }
            if (!engine->wait(40'000)) std::fprintf(stderr, "enginerun: still running\n");
            std::lock_guard lock(mu);
            const bool soon = first_ns && end_ns - first_ns < 5'000'000'000ull;  // (its first line to its end)
            std::fprintf(stderr, "%s%s\n", out.c_str(), (spec.timeout_ms || cancel_ms) && soon ? " (ended within 5 s)" : "");
        } else if (verb == "enginewhich") {  // enginewhich:HOST PROGRAM (HOST "-": here), twice: the path, and how many times a machine was asked
            const size_t sp = arg.find(' ');
            const std::string host = arg.substr(0, sp) == "-" ? std::string() : arg.substr(0, sp), program = sp == std::string::npos ? std::string() : arg.substr(sp + 1);
            const u64 before = Engine::which_asked();
            const std::string a = Engine::which(host, program), b = Engine::which(host, program);
            std::fprintf(stderr, "which %s: %s%s (asked %llu)\n", program.c_str(), a.empty() ? "not there" : a.c_str(), a == b ? "" : (" then " + b).c_str(), static_cast<unsigned long long>(Engine::which_asked() - before));
        } else if (verb == "vuwait") {  // the statement of a VUID asked for has been read from validusage.json, and is shown
            valid_usage().wait();
        } else if (verb == "problemsdump") {  // the Run button's words and the Problems tab's rows (> the one picked)
            std::fprintf(stderr, "%s\n", problems_dump().c_str());
        } else if (verb == "problemswait") {  // problemswait:TEXT, what problemsdump prints has TEXT in it (10 s at most once the servers have nothing to do)
            if (!servers_bring([&] { return problems_dump().find(arg) != std::string::npos; }))
                std::fprintf(stderr, "problemswait: no \"%s\" in %s\n", arg.c_str(), problems_dump().c_str());
        } else if (verb == "scandump") {  // the build's problems in full after "problems: N", a line each (E or W, path:line:col, [code], message), its notes under it
            term_sync();
            const std::string* root = panel_root();
            auto shown = [&](const std::string& p, u32 line, u32 col) {
                const bool in = root && p.size() > root->size() + 1 && p.starts_with(*root) && p[root->size()] == '/';
                return (in ? p.substr(root->size() + 1) : p) + ":" + std::to_string(line) + (col ? ":" + std::to_string(col) : "");
            };
            std::string out = "problems: " + std::to_string(builds().build_problems().size());
            for (const BuildProblem& p : builds().build_problems()) {
                out += std::string("\n") + (p.severity == 1 ? "E " : "W ") + (p.path.empty() ? std::string("(no file)") : shown(p.path, p.line, p.col)) + (p.code.empty() ? "" : " [" + p.code + "]") + " " + p.message;
                for (const BuildNote& n : p.notes) out += "\n  note " + (n.path.empty() ? "" : shown(n.path, n.line, n.col) + " ") + n.message;
            }
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "buildproblemsdump") {  // the build's problems whole: each one's full path, place, code and notes (< each)
            term_sync();
            std::string out;
            auto place = [](const std::string& path, u32 line, u32 col) { return path + ":" + std::to_string(line) + (col ? ":" + std::to_string(col) : ""); };
            for (const BuildProblem& p : builds().build_problems()) {
                out += (out.empty() ? "" : " | ") + std::string(p.severity == 1 ? "E " : "W ") + place(p.path, p.line, p.col) + (p.code.empty() ? "" : " [" + p.code + "]") + " " + p.message;
                for (const BuildNote& n : p.notes) out += " < " + (n.path.empty() ? "" : place(n.path, n.line, n.col) + " ") + n.message;
            }
            std::fprintf(stderr, "%s\n", out.empty() ? "none" : out.c_str());
        } else if (verb == "termclick") {  // termclick:TEXT, Cmd+click on that text in a terminal on show
            term_sync();
            if (!terms().click_text(arg)) std::fprintf(stderr, "termclick: no \"%s\" on show\n", arg.c_str());
        } else if (verb == "leader") {  // leader:KEYS, the leader's menu opened and those keys typed into it ("" just opens it); leader:? its keys now, to stderr; leader:box where its card is
            if (arg == "?") std::fprintf(stderr, "%s\n", leader().dump().c_str());
            else if (arg == "box") std::fprintf(stderr, "%s\n", leader().dump(true).c_str());  // leader:box, where its card was last drawn, and the room beside the side panel
            else leader().press(arg == "SPC" ? std::string(" ") : arg);
        } else if (verb == "leaderclick") {  // leaderclick:KEY, a click on that key's row of the open menu where it was drawn (leaderclick: the heading's first cap, the top)
            frame();
            if (!leader().click(arg == "SPC" ? std::string(" ") : arg)) std::fprintf(stderr, "leaderclick: no row %s\n", arg.c_str());
            frame();
        } else if (verb == "leadercheck") {  // the leader's commands the command search does not have
            const std::string bad = leader().check();
            std::fprintf(stderr, "%s", bad.empty() ? "leader ok\n" : bad.c_str());
        } else if (verb == "targets") {  // the targets found in the project, a line each (the one picked starred), to stderr; targets:inspector, the Inspector's lines, once what it asked for has come; targets:at:TEXT, where the card, its button or the Inspector's row that starts with TEXT is on show ("X,Y")
            if (arg.starts_with("at:")) std::fprintf(stderr, "%s\n", lab_spot(std::string_view(arg).substr(3)).c_str());
            else std::fprintf(stderr, "%s", arg == "inspector" ? inspector_dump().c_str() : lab_dump().c_str());
        } else if (verb == "allows") {  // allows:TITLE, whether the project's targets offer that command (yes/no), to stderr
            std::fprintf(stderr, "%s\n", lab_allows(arg) ? "yes" : "no");
        } else if (verb == "zoomdump") {  // each split's own text size (+N points, its size, its cell) and the sizes kept (appzoom.cpp)
            std::fprintf(stderr, "%s\n", zoom_dump().c_str());
        } else if (verb == "uicut") {  // the chrome's text the last frame cut short with an ellipsis, as it was given (" | " between), or "none cut"
            std::fprintf(stderr, "%s\n", ui_cut_dump().c_str());
        } else if (verb == "layoutdump") {  // where the frame's parts are, in window coordinates, a line each
            WindowScope scope(*this, static_cast<int>(drive_window_));
            std::fprintf(stderr, "%s\n", layout_dump().c_str());
        } else if (verb == "window") {  // window:N, the script's events and frames are window N's from here on (0 the first, then in the order made)
            const int n = std::atoi(arg.c_str());
            if (n == 0) drive_window_ = 0;
            else if (n > 0 && static_cast<size_t>(n) <= windows_.size()) drive_window_ = windows_[static_cast<size_t>(n) - 1]->id;
            else std::fprintf(stderr, "window: no window %d\n", n);
        } else if (verb == "windowscale") {  // windowscale:S, the chosen window's display scale (off a display: the tests' window on a display of another scale; the first window's is 2, or --scale's)
            if (AppWindow* w = window_of(drive_window_)) w->scale = static_cast<float>(std::atof(arg.c_str()));
            else std::fprintf(stderr, "windowscale: the first window's scale is --scale's\n");
        } else if (verb == "windowlate") {  // windowlate:1, the window under the pointer known only with its next motion, as on Wayland
            pointer_late_ = arg == "1";
        } else if (verb == "windowclose" || verb == "windowfocus") {  // the chosen window's close button pressed, or it brought to the front
            e.type = verb == "windowclose" ? SDL_EVENT_WINDOW_CLOSE_REQUESTED : SDL_EVENT_WINDOW_FOCUS_GAINED;
            handle(e);
        } else if (verb == "windowdump") {  // each window, its splits and their tabs (* in front), > the one with the keyboard
            windows_tick();
            std::fprintf(stderr, "windows: %s\n", window_dump().c_str());
        } else if (verb == "studiodump") {  // what the toolbar shows, to stderr
            std::fprintf(stderr, "%s\n", studio().studio_dump().c_str());
        } else if (verb == "serialdock") {  // serialdock: the Serial button's docked picker shown or hidden; serialdock:? what it shows, to stderr
            if (arg == "?") std::fprintf(stderr, "%s\n", serial_mon().dock_dump().c_str());
            else serial_mon().dock_show(!serial_mon().dock_on());
        } else if (verb == "outlinewait") {  // the right strip's Outline has the file in front's symbols as its text is now, asked and answered, the cursor's marked (10 s at most)
            if (!settle_until([&] { return right_outline_ready(); }, 10'000)) std::fprintf(stderr, "outlinewait: still waiting\n");
        } else if (verb == "right") {  // right:outline|history|messages, the right strip's tool window shown or hidden; right:? what it shows, to stderr
            if (arg == "?") std::fprintf(stderr, "%s\n", right_dump().c_str());
            else if (arg.starts_with("fold:")) right_fold_named(arg.substr(5));  // right:fold:NAME, that symbol of the outline folded or opened
            else if (arg.starts_with("level:")) right_act(2, std::atoi(arg.c_str() + 6), 1);  // right:level:N, only the messages of that level (-1: every one)
            else if (arg == "focus") right_focus(true);  // as a click in it does
            else right_toggle(arg == "outline" ? kRightOutline : arg == "history" ? kRightHistory : kRightMessages);
        } else if (verb == "commands") {  // every command, a line each: its name, a tab, its keys
            for (const PaletteItem& it : palette_items()) std::fprintf(stderr, "%s\t%s\n", it.title.c_str(), it.keys.c_str());
        } else if (verb == "command") {  // command:name runs that command, as the command search would
            bool ran = false;
            const std::vector<PaletteItem> items = palette_items();
            for (int pass = 0; pass < 2 && !ran; ++pass)  // (the name whole, else the first that starts so: a script's can have a ; in it)
                for (const PaletteItem& it : items)
                    if (pass == 0 ? it.title == arg : it.title.starts_with(arg)) {
                        palette_run(it.id, RunBy::kSearch);
                        ran = true;
                        break;
                    }
            if (!ran) ran = command_by_title(arg, RunBy::kSearch);  // (one not offered here, by its whole name, or a name it had: run all the same)
            if (!ran) std::fprintf(stderr, "command: no \"%s\"\n", arg.c_str());
        } else if (verb == "termlast") {  // termlast:TEXT, the terminal in front's last row with anything on it is TEXT (a fresh prompt: 10 s at most)
            if (!terms().wait_last(arg)) std::fprintf(stderr, "termlast: the last row is not \"%s\"\n", arg.c_str());
            term_sync();
        } else if (verb == "termfront") {  // termfront:TEXT, the program in front of the terminal's shell is that one (10 s at most)
            if (!terms().wait_front(arg)) std::fprintf(stderr, "termfront: \"%s\" not in front\n", arg.c_str());
        } else if (verb == "termend") {  // the terminal's program has ended (10 s at most)
            term_end();
        } else if (verb == "answer") {  // (save or dontsave; keep or end, for jobs on other machines)
            if (arg == "keep" || arg == "end") answer_keep_ = arg == "keep";
            else if (arg == "no" || arg == "yes") answer_no_ = arg == "no";
            else answer_save_ = arg == "save", answer_cancel_ = arg == "cancel";
        } else if (verb == "clangwait") {  // clangwait:TEXT, what the last C and C++ command said (appclang.cpp, appcxxtools.cpp) has TEXT in it (20 s at most), then it
            const auto said = [&] { return clang_tools().dump() + " | " + cxx_tools().cxxtools_dump(); };
            if (!settle_until([&] { return said().find(arg) != std::string::npos; }, 20'000)) std::fprintf(stderr, "clangwait: nothing said with \"%s\" in it\n", arg.c_str());
            std::fprintf(stderr, "clang: %s\n", said().c_str());
        } else if (verb == "cppwait") {  // the jobs cpp_job ran (a C and C++ tool's, the Python console's asks) done and heard (25 s at most)
            if (!settle_until([&] { return !cpp_busy(); }, 25'000)) std::fprintf(stderr, "cppwait: still busy\n");
        } else if (verb == "messagewait") {  // messagewait:TEXT, blit has said something with TEXT in it, a line :messages lists (60 s at most: a benchmark says it at its end)
            if (!settle_until([&] { return message_said(arg); }, 60'000)) std::fprintf(stderr, "messagewait: nothing said with \"%s\" in it\n", arg.c_str());
        } else if (verb == "asked") {  // the last question there was nobody to ask (a box would have asked it)
            std::fprintf(stderr, "%s\n", asked_.empty() ? "nothing asked" : asked_.c_str());
            asked_.clear();
        } else if (verb == "askeddefault") {  // the button Return would have pressed on the last question asked (Cancel for one that loses something)
            std::fprintf(stderr, "%s\n", asked_default_.empty() ? "nothing asked" : asked_default_.c_str());
        } else if (verb == "termdump") {
            term_sync();
            std::fprintf(stderr, "%s\n", terms().dump().c_str());
        } else if (verb == "termtext") {  // the terminal in front's whole text, its history too, a line at a time joined by "|"
            term_sync();
            TermLines lines;
            if (!pane_->doc->term || !terms().lines(*pane_->doc, &lines)) {
                std::fprintf(stderr, "no terminal\n");
            } else {
                std::string text = lines.text;
                while (!text.empty() && text.back() == '\n') text.pop_back();
                std::replace(text.begin(), text.end(), '\n', '|');
                std::fprintf(stderr, "%s\n", text.c_str());
            }
        } else if (verb == "termmarks") {  // the terminal in front's commands as its shell marked them, its links, what is selected (TermTabs::marks_dump)
            term_sync();
            std::fprintf(stderr, "%s\n", terms().marks_dump().c_str());
        } else if (verb == "termblocks") {  // the terminal in front's folds, filters and times, as said beside its prompts (TermTabs::blocks_dump)
            term_sync();
            frame();
            std::fprintf(stderr, "%s\n", terms().blocks_dump().c_str());
        } else if (verb == "termmarkswait") {  // termmarkswait:TEXT, the terminal in front's marks (termmarks) have TEXT in them (10 s at most)
            if (!settle_until([&] { term_sync(); return terms().marks_dump().find(arg) != std::string::npos; }, 10'000))
                std::fprintf(stderr, "termmarkswait: no \"%s\" in %s\n", arg.c_str(), terms().marks_dump().c_str());
        } else if (verb == "follow") {  // follow:PATH, that file followed in a tab (follow: the file in front)
            term_follow(arg);
        } else if (verb == "termrowsdump") {  // the terminal in front's rows as last drawn (ASCII; # anything else: a secret's dots), joined by "|"
            term_sync();
            frame();
            std::fprintf(stderr, "%s\n", terms().drawn_dump().c_str());
        } else if (verb == "termdimdump") {  // the terminal in front's rows written dim (all of them: one part dim says so)
            term_sync();
            std::fprintf(stderr, "%s\n", terms().dim_dump().c_str());
        } else if (verb == "fetchwait") {
            const u64 want = std::strtoull(arg.c_str(), nullptr, 10);
            auto there = [&] {
                for (const RemoteFetch& f : Remote::fetches())
                    if (f.done >= want) return true;
                return false;
            };
            if (!settle_until(there, 10'000)) std::fprintf(stderr, "fetchwait: not %s bytes\n", arg.c_str());
            remote().sync();
        } else if (verb == "fetchdump") {
            std::string out;
            for (const RemoteFetch& f : Remote::fetches())
                out += (out.empty() ? "fetching " : "; fetching ") + f.path.substr(f.path.find_last_of('/') + 1) + " (" + std::to_string(f.total >> 20) + " MB)";
            std::fprintf(stderr, "%s\n", out.empty() ? "nothing fetched" : out.c_str());
        } else if (verb == "remoteframes") {
            for (const std::shared_ptr<Remote>& r : Remote::all()) {
                const u64 most = r->frame_most();
                const bool part = most <= (1u << 20) + 64;  // (a kPart frame: 1 MB, and its head)
                std::fprintf(stderr, "%s: %s\n", r->host().c_str(), part ? "no frame over 1 MB" : ("a frame of " + std::to_string(most >> 10) + " KB").c_str());
            }
        } else if (verb == "remotedump") {  // each connection, and how it is
            std::string out;
            for (const std::shared_ptr<Remote>& r : Remote::all()) {
                const Remote::State st = r->state();
                out += r->host() + (st == Remote::kReady ? ": ready " + r->system() : st == Remote::kFailed ? ": failed: " + r->error() : ": connecting") + "; ";
            }
            std::fprintf(stderr, "%s\n", out.empty() ? "no connections" : out.c_str());
        } else if (verb == "findwait") {  // findwait[:MS], the worker that finds files and text has finished, and a folder there has been listed (10 s at most, or MS: one waiting for a connection being made again)
            find_settle(true, arg.empty() ? 10'000 : static_cast<u64>(std::atoll(arg.c_str())));
        } else if (verb == "finddump") {
            find_settle();
            std::fprintf(stderr, "%s%s\n", arg.empty() ? "" : (arg + ": ").c_str(), find_dump().c_str());
        } else if (verb == "findprompt") {  // what the open box asks
            find_settle();
            std::fprintf(stderr, "%s\n", find_prompt().c_str());
        } else if (verb == "qfdump") {  // the quickfix list: its title, how many, the one gone to and the first entries
            settle(5'000);
            std::fprintf(stderr, "%s\n", qf_dump().c_str());
        } else if (verb == "bindings") {  // the pybind11 and nanobind index of the project, made again: each name bound and where its C++ is defined
            bindings_index(true);
            settle_until([&] { return !bindings_busy(); }, 20'000);
            std::fprintf(stderr, "%s\n", bindings_dump().c_str());
        } else if (verb == "findedge") {  // over the start screen: how far the box's lower edge is from the edge of a row there (0: on one), or "no start screen"
            find_settle();
            frame();
            std::fprintf(stderr, "%s\n", find_edge_dump().c_str());
        } else if (verb == "findscroll") {  // the box's list as it is turned: "top T sel S of N", rows counted from 0 (no settling: what is on show now)
            std::fprintf(stderr, "%s\n", find_scroll().c_str());
        } else if (verb == "findfoot") {  // the box drawn: what its footer says on the left (the rows marked, the filters, where it looks)
            find_settle();
            frame();
            std::fprintf(stderr, "%s\n", find_foot().c_str());
        } else if (verb == "findnotes") {  // what a list of blit's own says after its first six rows
            find_settle();
            std::fprintf(stderr, "%s\n", find_row_notes().c_str());
        } else if (verb == "findheading") {  // what the box says it lists ("References (4)"), or closed
            find_settle();
            std::fprintf(stderr, "%s\n", find_heading().c_str());
        } else if (verb == "findpreview") {  // the box drawn, and its preview read and coloured: where it is, its file and line, its first lines
            find_settle();
            frame();
            settle_until([&] { return !find_busy(); }, 10'000);
            find_sync();
            frame();
            std::fprintf(stderr, "%s\n", find_preview_dump().c_str());
        } else if (verb == "pinsdump") {  // the pinned files, by number
            std::fprintf(stderr, "%s\n", pins_dump().c_str());
        } else if (verb == "refdump") {  // the reference slot's tabs (* on show, @ a tool tab), "<" if it has the keyboard
            std::fprintf(stderr, "%s\n", ref_dump().c_str());
        } else if (verb == "tooldump") {  // the tool tab in front: its side panel tab, its size in cells, whether anything is drawn, whether it has the keyboard, the row chosen
            frame();
            std::fprintf(stderr, "%s\n", tool_dump().c_str());
        } else if (verb == "findinks") {  // the box drawn: the colour of a row's secondary text and of the chosen row's, and their contrast
            find_settle();
            frame();
            std::fprintf(stderr, "%s\n", find_inks_dump().c_str());
        } else if (verb == "motion") {  // from here on things move as they do in a window (see step)
            fx_live_ = true;
            continue;
        } else if (verb == "frame") {
            settle_syntax();
            frame();
        } else if (verb == "col") {
            pane_->target_x = std::atof(arg.c_str()) * text_cw();
        } else if (verb == "line") {
            pane_->target_y = (std::atof(arg.c_str()) - 1) * text_ch();
        } else if (verb == "lua") {  // Lua, run as :lua would (no ";" in it: that ends the event)
            script_string(arg, "=script");
        } else if (verb == "luafile") {
            script_file(arg);
        } else if (verb == "luawait") {  // the scripts' timers and programs: MS milliseconds of them, or until none is left (10 s at most)
            // (luawait:MS is time itself under test: the scripts' timers.)
            const bool timed = !arg.empty();
            const u64 ms = timed ? static_cast<u64>(std::atof(arg.c_str())) : 10'000;
            settle_until([&] { return !script_ || (!timed && !script_busy()); }, ms);
        } else if (verb == "floatdump") {  // the box on top (:ls, :reg, what :! printed): its title, then its lines, " / " between
            std::fprintf(stderr, "%s\n", modal().float_dump().c_str());
        } else if (verb == "luadump") {
            std::fprintf(stderr, "%s%s\n", arg.empty() ? "" : (arg + ": ").c_str(), script_dump().c_str());
        } else if (verb == "contextdump") {  // the right-click menu open: whose, its items ("-" a rule, ">" the one chosen); contextdump:keys, their keys too
            std::fprintf(stderr, "%s\n", plugins().context_dump(arg == "keys").c_str());
        } else if (verb == "contextpick") {  // contextpick:LABEL, that item of the menu open run, as a click would
            if (!plugins().context_pick(arg)) std::fprintf(stderr, "no item %s\n", arg.c_str());
        } else if (verb == "signdump") {  // the plugins' signs beside the lines of the file in front: line (from 1) and its ink's number
            std::string out = "signs";
            const Doc& d = *pane_->doc;
            for (u64 l = 0; l < d.ed.buf.line_count(); ++l)
                if (const u32 sg = script_gutter(d, l)) out += " " + std::to_string(l + 1) + ":" + std::to_string((sg >> kCellInkShift) & 0x1F);
            std::fprintf(stderr, "%s\n", out.c_str());
        } else if (verb == "marksdump") {  // the scripts' marks of the text in front, the lines last on show, how many lines the providers were asked about
            std::fprintf(stderr, "%s\n", script_marks().dump().c_str());
        } else if (verb == "scriptdocs") {  // the documents of lua:// open: each one's address, title and how it is
            std::fprintf(stderr, "%s\n", script_docs().dump().c_str());
        } else if (verb == "uidump") {  // the plugins' panels, toolbar buttons, status items, menu keys and plugins, one line
            std::fprintf(stderr, "%s\n", plugins().script_ui_dump().c_str());
        } else if (verb == "paneldump") {  // paneldump:ID, a plugin's panel: where, whether on show, its title, subtitle and rows (">" the chosen one)
            std::fprintf(stderr, "%s\n", plugins().script_panel_dump(arg).c_str());
        } else if (!verb.empty()) {
            std::fprintf(stderr, "script: unknown event %.*s\n", static_cast<int>(verb.size()), verb.data());
        }
        if (script_) script_tick();  // (what a real loop does after each batch of input)
        use_note();                     // (and the file in front counted as used)
        clamp_scroll();
        for (const std::unique_ptr<Pane>& p : panes_) {  // (each split where it is going: one beside the split in front scrolls too)
            p->scroll_x = p->target_x;
            p->scroll_y = p->target_y;
        }
        animating_ = false;
    }
}

int App::run_shot() {
    if (opt_.off_w == 0 && !gpu_->set_offscreen(px_w_, px_h_)) return 1;
    if (opt_.script) run_script(opt_.script);
    if (!running_) session_save(kSaveQuit);  // (it quit: as loop() ending does)
    settle_syntax();  // the picture should not depend on how fast the worker was
    if (frame() != Renderer::kDrawn) return 1;
    std::vector<u8> rgba;
    int w = 0, h = 0;
    if (!gpu_->read_pixels(rgba, &w, &h)) return 1;
    SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, rgba.data(), w * 4);
    const bool ok = s && SDL_SaveBMP(s, opt_.shot);
    SDL_DestroySurface(s);
    if (!ok) std::fprintf(stderr, "blit: cannot write %s: %s\n", opt_.shot, SDL_GetError());
    return ok ? 0 : 1;
}

// For the tests: `ms` milliseconds of what the main loop does (events
// taken in, a frame drawn whenever one is asked for), and how many frames
// were drawn in them, and how many times something woke it. An animation
// on show draws one for each of its frames, and nothing else draws any.
// (The display's own events, as the desktop settles about the window, are
// handled and not counted: the system's, not anything of blit's waking it.
// GitHub's runner, 2026-12-04: its usable bounds changed mid-measure.)
std::string App::picture_frames(int ms) {
    const u64 until = now_ns() + static_cast<u64>(std::max(0, ms)) * 1'000'000ull;
    const u64 before = frames_;
    u64 woken = 0;
    std::string what;  // (what woke it, when anything did: each event's type, and a user event's code, which says whose)
    auto note = [&](const SDL_Event& e) {
        char buf[32];
        if (e.type == SDL_EVENT_USER) std::snprintf(buf, sizeof buf, "user %d", e.user.code);
        else std::snprintf(buf, sizeof buf, "0x%x", static_cast<unsigned>(e.type));
        what += (what.empty() ? "" : ", ") + std::string(buf);
    };
    auto display = [](const SDL_Event& e) { return e.type >= SDL_EVENT_DISPLAY_FIRST && e.type < SDL_EVENT_WINDOW_FIRST; };
    while (now_ns() < until) {
        SDL_Event e;
        bool woke = false;
        while (SDL_PollEvent(&e)) {
            if (!display(e)) woke = true, note(e);
            handle(e);
        }
        woken += woke;
        if (dirty_) frame();
        SDL_Delay(1);
    }
    return std::to_string(frames_ - before) + " frames drawn, woken " + std::to_string(woken) + " times" + (what.empty() ? "" : " (" + what + ")");
}

}  // namespace blit
