#include <SDL3/SDL.h>

#include "builds.hpp"
#include "appspec.hpp"
#include "appspecrun.hpp"
#include "appstudio.hpp"
#include "artifactsync.hpp"
#include "appplugins.hpp"
#include "compat.hpp"  // (BLIT_HAS_EMBED)
#include "app.hpp"
#include "blitstate.hpp"
#include "fpgaboards.hpp"
#include "hops.hpp"
#include "perfhud.hpp"
#include "appvim.hpp"
#include "appsnippet.hpp"
#include "appterm.hpp"
#include "appbookmarks.hpp"
#include "appmacros.hpp"
#include "appdebug.hpp"
#include "appscriptdebug.hpp"
#include "appdebugdata.hpp"
#include "appfloats.hpp"
#include "apprvplay.hpp"
#include "appprecision.hpp"
#include "appstepcheck.hpp"
#include "applsp.hpp"
#include "appnoteshere.hpp"
#include "appconfigsync.hpp"
#include "appdesktop.hpp"
#include "appleader.hpp"
#include "appdiagramrun.hpp"
#include "appdiagramview.hpp"
#include "appaxicompose.hpp"
#include "appsyscanvas.hpp"
#include "appqueues.hpp"
#include "appimage.hpp"
#include "appmarkdown.hpp"
#include "appnotelive.hpp"
#include "appcellpins.hpp"
#include "appcellinput.hpp"
#include "appcellslider.hpp"
#include "appnoterun.hpp"
#include "apprunbook.hpp"
#include "appgit.hpp"
#include "json.hpp"
#include "notecells.hpp"
#include "jsproject.hpp"
#include "appemb.hpp"
#include "apprtt.hpp"
#include "appfind.hpp"
#include "appflash.hpp"
#include "appfirmware.hpp"
#include "appserial.hpp"
#include "appremote.hpp"
#include "appshare.hpp"
#include "appdiag.hpp"
#include "notify.hpp"
#include "appdocs.hpp"
#include "appdoctor.hpp"
#include "apphistory.hpp"
#include "appdired.hpp"
#include "apprefactor.hpp"
#include "appprofile.hpp"
#include "apparch.hpp"
#include "apprefactorsteps.hpp"
#include "appasm.hpp"
#include "apppcap.hpp"
#include "apptable.hpp"
#include "apphighlight.hpp"
#include "apppdf.hpp"
#include "apptest.hpp"
#include "apptestgolden.hpp"
#include "appprojbox.hpp"
#include "appspell.hpp"
#include "appmachine.hpp"
#include "appdiskuse.hpp"
#include "appinstall.hpp"
#include "appupdate.hpp"
#include "appworkset.hpp"
#include "apppr.hpp"
#include "appmpi.hpp"
#include "appmpimap.hpp"
#include "appmpivalues.hpp"
#include "appnotebook.hpp"
#include "appmatlab.hpp"
#include "appmatlabcheck.hpp"
#include "appmatlabcode.hpp"
#include "appplots.hpp"
#include "apppython.hpp"
#include "apppytools.hpp"
#include "apphdl.hpp"
#include "appsv.hpp"
#include "apptcl.hpp"
#include "appinstance.hpp"
#include "apppins.hpp"
#include "applibrary.hpp"
#include "apphexdiff.hpp"
#include "appforward.hpp"
#include "appkept.hpp"
#include "appkeptkernels.hpp"
#include "appflashdump.hpp"
#include "appflashwear.hpp"
#include "appasicflow.hpp"
#include "appfloorplan.hpp"
#include "appkicadprobe.hpp"
#include "appboardsim.hpp"
#include "appdevicetree.hpp"
#include "appnetlist.hpp"
#include "appfpgaresults.hpp"
#include "appcounters.hpp"
#include "appfpgause.hpp"
#include "appioc.hpp"
#include "appitrace.hpp"
#include "appcontainers.hpp"
#include "appslurm.hpp"
#include "appgitlab.hpp"
#include "appgpu.hpp"
#include "appjson.hpp"
#include "appmessages.hpp"
#include "appbusregs.hpp"
#include "apptrig.hpp"
#include "appcustominsn.hpp"
#include "appdesigngraph.hpp"
#include "appila.hpp"
#include "appci.hpp"
#include "appcompare.hpp"
#include "appactions.hpp"
#include "appreport.hpp"
#include "appsim.hpp"
#include "applog.hpp"
#include "appprobe.hpp"
#include "apppacks.hpp"
#include "appcapture.hpp"
#include "appcodenotes.hpp"
#include "appvalidusage.hpp"
#include "appencoding.hpp"
#include "appaudio.hpp"
#include "appshader.hpp"
#include "appgraphics.hpp"
#include "appkanban.hpp"
#include "appbinary.hpp"
#include "apprecovery.hpp"
#include "appscratch.hpp"
#include "appscratchpad.hpp"
#include "apppipeline.hpp"
#include "appdoccomment.hpp"
#include "appcolour.hpp"
#include "appexits.hpp"
#include "appscriptdocs.hpp"
#include "appscriptmarks.hpp"
#include "scriptdoc.hpp"
#include "appir.hpp"
#include "appirgraph.hpp"
#include "appmemmap.hpp"
#include "apppasses.hpp"
#include "appconcept.hpp"
#include "appsigsync.hpp"
#include "appspeed.hpp"
#include "appnetpad.hpp"
#include "appsql.hpp"
#include "appeditorconfig.hpp"
#include "editorconfig.hpp"
#include "appdevdocs.hpp"
#include "appblitcrash.hpp"
#include "appheapmap.hpp"
#include "apprtos.hpp"
#include "appstreamhealth.hpp"
#include "appgitabsorb.hpp"
#include "appnotehealth.hpp"
#include "appcomparerun.hpp"
#include "apprangediff.hpp"
#include "apppio.hpp"
#include "appbram.hpp"
#include "appflashlayout.hpp"
#include "appchip.hpp"
#include "appregs.hpp"
#include "appppk2.hpp"
#include "apprails.hpp"
#include "appscpi.hpp"
#include "appdevices.hpp"
#include "appfarm.hpp"
#include "appmatlabjobs.hpp"
#include "appbundle.hpp"
#include "devicedesk.hpp"
#include "appcan.hpp"
#include "apppackets.hpp"
#include "appbustiming.hpp"
#include "appclocks.hpp"
#include "apppinouts.hpp"
#include "appble.hpp"
#include "appdeviceupdate.hpp"
#include "apphostlogic.hpp"
#include "appsimcompare.hpp"
#include "appkconfig.hpp"
#include "appstack.hpp"
#include "debugger.hpp"
#include "process.hpp"
#include "engine.hpp"
#include "gitpanel.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "loginpath.hpp"
#include "lfs.hpp"
#include "lsp.hpp"
#include "render.hpp"
#include "settingdocs.hpp"
#include "scripthooks.hpp"
#include "fsio.hpp"

#include "amount.hpp"
#include "doclib.hpp"
#include "appcite.hpp"
#include "appliterate.hpp"
#include "appnoteplan.hpp"
#include "appnotetable.hpp"
#include "appnotequeries.hpp"
#include "appnotes.hpp"
#include "appreqtrace.hpp"
#include "apppicturelink.hpp"
#include "luma.hpp"
#include "paths.hpp"
#include "projenv.hpp"
#include "appspack.hpp"
#include "imagetabs.hpp"
#include "mlx.hpp"
#include "netlog.hpp"
#include "notebook.hpp"
#include "paintnote.hpp"
#include "pdftabs.hpp"
#include "tabletabs.hpp"
#include "threadstart.hpp"
#include "tracereaders.hpp"
#include "datafile.hpp"
#include "tracecpu.hpp"
#include "uipaint.hpp"
#include "vim.hpp"
#include "watch.hpp"
#include "wavetabs.hpp"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <thread>

#if !defined(_WIN32)
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include "picture.h"
#include "qos.hpp"
#include "remote.hpp"
#include "treehost.hpp"
#include "remotewatch.hpp"
#include "safewrite.hpp"
#include "trust.hpp"
#include <future>
#include "wake.hpp"
#include "windowmake.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif
#endif

namespace blit {

Doc::~Doc() {
    if (git) git->forget(id);
}

namespace {

constexpr u64 kPreciseWindowNs = 200'000'000;

constexpr float kThumbOpacity = 0.55f;

constexpr SDL_Keymod kCmd = kPrimaryMod;
constexpr SDL_Keymod kWord = kWordMod;
#if defined(__APPLE__)
constexpr bool kMac = true;
#else
constexpr bool kMac = false;
#endif

Theme make_theme(const ThemeColors& c) {
    auto v = [](const Rgb& x, float a) { return std::array<float, 4>{x.r, x.g, x.b, a}; };
    Theme t{};
    std::ranges::copy(v(c.background, 1), t.bg);
    std::ranges::copy(v(c.foreground, 1), t.fg);
    std::ranges::copy(v(c.selection, 1), t.sel);
    std::ranges::copy(v(c.cursor, 1), t.cursor);
    std::ranges::copy(v(c.scrollbar, kThumbOpacity), t.thumb);
    std::ranges::copy(v(c.foreground, 1), t.palette[0]);
    std::ranges::copy(v(c.popup, 1), t.popup_bg);
    std::ranges::copy(v(c.popup_border, 1), t.popup_border);
    std::ranges::copy(v(c.error, 1), t.palette[kInkDiagnostic]);
    std::ranges::copy(v(c.warning, 1), t.palette[kInkDiagnostic + 1]);
    std::ranges::copy(v(c.info, 1), t.palette[kInkDiagnostic + 2]);
    std::ranges::copy(v(c.hint, 1), t.palette[kInkDiagnostic + 3]);
    std::ranges::copy(v(c.muted, 1), t.palette[kInkMuted]);
    std::ranges::copy(v(c.accent, 1), t.palette[kInkAccent]);
    std::ranges::copy(v(c.accent, 0.22f), t.tint);
    // Under the mouse in a popup: a little of the way from its background to the text's colour.
    const Rgb& pb = c.popup;
    std::ranges::copy(std::array<float, 4>{pb.r + (c.foreground.r - pb.r) * 0.09f, pb.g + (c.foreground.g - pb.g) * 0.09f, pb.b + (c.foreground.b - pb.b) * 0.09f, 1}, t.hover);
    // A shadow has to be darker to show on a dark background than on a light one.
    t.shadow = is_dark(c.background.r, c.background.g, c.background.b) ? 0.6f : 0.24f;
    // Lines added and changed since the last commit are in the theme's
    // colours for diffs where it has them.
    auto same = [](const Rgb& a, const Rgb& b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    const Rgb plus = c.syntax_color("diff.plus"), delta = c.syntax_color("diff.delta");
    std::ranges::copy(v(same(plus, c.foreground) ? c.info : plus, 1), t.palette[kInkAdded]);
    std::ranges::copy(v(same(delta, c.foreground) ? c.warning : delta, 1), t.palette[kInkChanged]);
    for (u32 i = 0; i < kInkGuides && !c.guides.empty(); ++i)
        std::ranges::copy(v(c.guides[i % c.guides.size()], 1), t.palette[kInkGuide + i]);
    return t;
}

void print_warnings(const char* about, const std::string& warnings) {
    size_t at = 0;
    while (at < warnings.size()) {
        const size_t nl = warnings.find('\n', at);
        const std::string line = warnings.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        if (!line.empty()) std::fprintf(stderr, "blit: %s: %s\n", about, line.c_str());
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
}

#if !defined(_WIN32)
// Ctrl-C, `kill` and the end of the terminal blit was started from (SIGHUP)
// should close the editor like the window's close button does, including the
// "save changes?" question. The idle loop is blocked in
// the OS, so a signal has to wake it: the handler writes a byte to a pipe
// (all a signal handler may safely do) and a small thread turns that into a
// quit event.
int g_signal_pipe[2] = {-1, -1};

void on_quit_signal(int) {
    const char byte = 1;
    [[maybe_unused]] ssize_t n = write(g_signal_pipe[1], &byte, 1);
}

void watch_quit_signals() {
    if (!pipe_cloexec(g_signal_pipe)) return;
    thread_start([] {
        char byte;
        while (read(g_signal_pipe[0], &byte, 1) == 1) {
            SDL_Event e{};
            e.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&e);
        }
    }).detach();
    struct sigaction sa{};
    sa.sa_handler = on_quit_signal;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    // (Ignored already, as nohup has it: blit is to outlive its terminal.)
    struct sigaction was{};
    if (sigaction(SIGHUP, nullptr, &was) == 0 && was.sa_handler != SIG_IGN) sigaction(SIGHUP, &sa, nullptr);
}
#else
void watch_quit_signals() {}
#endif

}  // namespace

// Words written with a Mac's keys (Cmd+Option+B): elsewhere they are Ctrl's
// and Alt's (Ctrl+Alt+B).
std::string keys_as_here(std::string_view words) {
    std::string t(words);
    if constexpr (kPrimaryMod == SDL_KMOD_GUI) return t;
    for (const auto& [mac, here] : {std::pair<std::string_view, std::string_view>{"Cmd+", "Ctrl+"}, {"Option+", "Alt+"}})
        for (size_t at = t.find(mac); at != std::string::npos; at = t.find(mac, at + here.size())) t.replace(at, mac.size(), here);
    return t;
}

std::string_view init_template() {
    static const std::string text = keys_as_here(settings_template());
    return text;
}

// ---------------------------------------------------------------- setup

int App::run(const Options& opt) {
    opt_ = opt;
    // SDL's clock, which its first use sets up with no lock: here, before a
    // thread's first post_wake asks it for the time. (SDL_Init does it too,
    // but comes after threads have started, or, headless, never.)
    (void)SDL_GetTicksNS();
#if BLIT_DEV
    if (opt_.drive && !drive_begin()) return 1;  // (before init.lua: what it prints is the driver's too)
#endif
    if (opt_.list_grammars || !opt_.install.empty()) {
        // No window for these: the settings (init.lua may say where a
        // grammar comes from), then the job, in the terminal.
        cfg_ = make_config();
        init_path_ = default_init_path();
        script_start();
        const std::vector<GrammarSource> list = grammar_list(cfg_.grammars);
        if (!opt_.install.empty()) return install_grammars_command(list, opt_.install);
        print_grammars(list);
        return 0;
    }
    if (opt_.headless) return run_headless();  // (no window, no GPU: appheadless.cpp)
    std::string err;
    if (!init(&err)) {
        if (handed_over_) return 0;
#if BLIT_DEV
        if (opt_.drive) return drive_failed(err);  // (stderr is in the driver's pipe already, which nobody reads now)
#endif
        std::fprintf(stderr, "blit: %s\n", err.c_str());
        if (win_) tell(SDL_MESSAGEBOX_ERROR, err.c_str());
        return 1;
    }
    if (opt_.info) {
        const bool dark = App::dark();
        std::printf("version     %s\n", build_line().c_str());
        std::printf("init.lua    %s%s\n", init_path_.c_str(), file_stamp(init_path_) ? "" : "  (not there: the defaults)");
        std::printf("theme       %s  (dark: %s, light: %s)\n", (dark ? cfg_.theme_dark : cfg_.theme_light).c_str(),
                    cfg_.theme_dark.c_str(), cfg_.theme_light.c_str());
        std::printf("font        %s\n            %s\n", font_->family().c_str(), font_->path().c_str());
        if (!font_->why().empty()) std::printf("            chosen as %s\n", font_->why().c_str());
        std::printf("size        %g pt = %g px at scale %g, cell %d x %d px\n", pt_, font_->px(), scale_, font_->cell_w(),
                    font_->cell_h());
        std::printf("ligatures   %s", font_->ligatures() ? "on, between: " : cfg_.ligatures ? "asked for, but unavailable" : "off");
        std::printf("%s\n", font_->joining_characters().c_str());
        static const char* const style_names[] = {"", "italic", "bold", "bold italic"};
        for (u32 fs = 1; fs < Font::kFaces; ++fs)
            if (font_->has_style(fs)) std::printf("%-11s %s\n", style_names[fs], font_->style_source(fs).c_str());
        settle_syntax();
        const std::string lang = Syntax::language_for(pane_->doc->ed.path, "", cfg_.grammars);
        std::printf("syntax      %s\n", pane_->doc->syntax.active() ? (pane_->doc->syntax.language() + ", " + std::to_string(pane_->doc->syntax.style_names().size() - 1) + " kinds of token").c_str()
                                        : !cfg_.syntax       ? "off"
                                        : pane_->doc->ed.path.empty()   ? "no file"
                                        : lang.empty()       ? "unknown file type"
                                        : find_grammar(grammar_list(cfg_.grammars), lang)
                                              ? ("no grammar installed for " + lang + "; `blit --install-grammar " + lang + "` gets it").c_str()
                                              : ("no grammar installed for " + lang).c_str());
        std::string program;
        std::vector<LspServer> servers = lsp_server_list(cfg_.lsp_servers);
        // (A JavaScript project's own programs before the PATH's, as the editor looks for them: applsp.cpp.)
        const std::string& file = pane_->doc->ed.path;
        std::string path = file.empty() || is_remote(file) ? std::string() : js_bin_path(file.substr(0, file.rfind('/') == std::string::npos ? 0 : file.rfind('/')));
        if (const char* rest = std::getenv("PATH"); !path.empty() && rest) path += std::string(":") + rest;
        if (!file.empty() && !is_remote(file)) Lsp::configured_first(&servers, lsp_language(lang), parent_of(full_path(file)));
        const LspServer* server = cfg_.lsp && !file.empty() ? Lsp::pick(servers, lsp_language(lang), &program, path) : nullptr;
        std::printf("lsp         %s\n", server             ? (server->name + "  (" + program + ")").c_str()
                                        : !cfg_.lsp          ? "off"
                                        : pane_->doc->ed.path.empty()   ? "no file"
                                        : lang.empty()       ? "unknown file type"
                                                             : ("no language server installed for " + lang).c_str());
        std::printf("gpu         %s\n", gpu_->driver());
        const char* readers = blit_picture_readers();
        std::printf("pictures    %s\n", *readers ? readers : "none on this system yet");
        if (opt_.doctor) doctor();
        return 0;
    }
#if BLIT_DEV
    if (opt_.drive) return run_drive();
    if (opt_.shot) return run_shot();
    if (opt_.bench) return run_bench();
#endif
    watch_quit_signals();
    loop();
    clip_handoff();  // (Linux: the clipboard to wl-copy or xclip, to outlive blit)
    if (opt_.notes) {  // (its session written before its socket goes: a Notes window opened the moment this one closes reads it)
        session_save(kSaveQuit);
        std::promise<void> written;
        state_run([&] { written.set_value(); });
        written.get_future().wait();
    }
    instances().stop();  // (those waiting on their tabs are told)
    if (!opt_.notes) session_save(kSaveQuit);  // (written on its own thread, which is waited for as blit goes)
    script_stop();  // (VimLeavePre for the scripts' handlers)
    return 0;
}

bool App::init(std::string* err) {
    cfg_ = make_config();  // the defaults; init.lua sets the rest
    init_path_ = default_init_path();
    // The user's own FPGA boards, beside init.lua: before anything asks for the table.
    if (std::string own, why; !opt_.clean && !init_path_.empty() && fs_read(std::string(path_dir(init_path_)) + "/fpga-boards.txt", &own)) {
        fpga_boards_own(own, &why);
        if (!why.empty()) notify("fpga-boards.txt: " + why);
    }
    const u64 t_script = now_ns();
    // (A mark left while they load, with blit's process number in it: still
    // there at the next start, left by a blit no longer running, blit
    // stopped while they loaded, and blit --clean, which runs none of them,
    // is offered. Not another blit's that is loading them as this one
    // starts, nor one with another state folder's: BLIT_STATE_DIR's.)
    const std::string state = opt_.clean || opt_.info ? std::string() : blit_state_dir();
    const std::string loading = state.empty() ? std::string() : state + "/scripts-loading";
    bool stopped_loading = false;
    if (std::string was; !loading.empty() && fs_read(loading, &was)) {
        const long pid = std::atol(was.c_str());
#if defined(_WIN32)
        stopped_loading = true;
#else
        stopped_loading = pid <= 0 || pid == static_cast<long>(::getpid()) || (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH);
#endif
    }
#if defined(_WIN32)
    const std::string mine = "0";
#else
    const std::string mine = std::to_string(::getpid());
#endif
    if (std::string ignored; !loading.empty() && fs_mkdirs(state, &ignored))
        (void)fs_write(loading, mine, &ignored);  // (not marked: a stop while loading goes unnoticed next time, nothing worse)
    script_start();  // init.lua and the plugins, if there are any: settings, keys, commands (applua.cpp)
    if (std::string now; !loading.empty() && fs_read(loading, &now) && now == mine) std::remove(loading.c_str());  // (not another blit's, started since)
    if (stopped_loading)
        notify("blit stopped while init.lua or a plugin was loading, the last time it started: if it does again, blit --clean starts it without them (no init.lua, plugins or project scripts)", 1);
    if (opt_.clean) notify("Started with --clean: no init.lua, plugins or project scripts ran");
    if (script_) t_script_ns_ = now_ns() - t_script;
    if (opt_.notes && !notes_begin(err)) return false;
    own_crashes().start();  // (crash.reports on: blit's own crashes written down, from now: appblitcrash.cpp)
#if !defined(_WIN32)
    adopt_login_path_finish();  // (the first launch from the Dock: the login shell's environment, asked as blit started)
#endif
    plots().start();  // (blit_mpl for the Python processes started from here on: appplots.cpp)
    plots().matlab_helpers();  // (blit_figures for MATLAB's: appplots.cpp)
    {  // blit's own state (blitstate.hpp): kept as sessions are, by a blit with a window of its own
        const bool keeps = keeps_state();
        blit_state_use(keeps ? blit_state_dir() + "/state.db" : std::string(), keeps && !cache_dir().empty() ? cache_dir() + "/undo" : std::string(),
                       command_uses_old_file(keeps));
        if (keeps || std::getenv("BLIT_STATE_DB")) (void)blit_state();
        if (const std::string said = blit_state_note(); !said.empty()) notify(said, 1);
    }
    session_create();  // (the start screen's Recent: how many tabs each folder brings back, read meanwhile)
    pane_->doc->ed.tab_width = cfg_.tab_width;
    pt_ = opt_.pt > 0 ? opt_.pt : cfg_.font_size;

    // The file loads on its own thread while the window system starts up.
    std::string file_err;
    bool file_ok = true;
    std::jthread loader;
    Kernel::set_keeper(program_path());  // (what keeps a kernel running without this blit: blit again)
    remote().start();  // (a file on another machine is opened once the window is up)
    profiling().prof_start();
    debug().create();
    build_create();
    testing().create();
    commands_create();
    jumps_create();
    // (A file on another machine, or one that is no text of its own (a picture, a table, a binary ...), is opened once the window is up.)
    const bool later_file = opt_.file && (is_remote(opt_.file) || opens_as(full_path(opt_.file)) != OpensAs::kText);
    bool folder = false;  // blit DIR: a folder to work in, and its session (see appsession.cpp)
    if (opt_.file && !later_file)
        loader = jthread_start([&] {
            if (struct stat st; ::stat(opt_.file, &st) == 0 && S_ISDIR(st.st_mode)) {  // (a folder reads as an empty file)
                folder = true;
                return;
            }
            file_ok = pane_->doc->ed.open(opt_.file, &file_err);
            if (file_ok && is_notebook_path(opt_.file)) notebooks().load(*pane_->doc);  // (a notebook: the script of its cells)
            if (file_ok && (is_mlx_path(opt_.file) || is_mlapp_path(opt_.file))) matlab().mlx_load(*pane_->doc);       // (a live script: its text)
            // Parsing starts right away, so colours are usually ready before
            // the window is.
            if (file_ok) start_syntax(opt_.goto_line > 0 ? opt_.goto_line - 1 : 0, true);
        });

    // A flick on a touchpad should glide to a stop, as it does everywhere
    // else on a Mac. SDL turns that off unless asked.
    SDL_SetHint(SDL_HINT_MAC_SCROLL_MOMENTUM, cfg_.scroll_momentum ? "1" : "0");
    const bool offscreen = opt_.off_w > 0 && opt_.off_h > 0;
    // A run with no window (the tests, a benchmark) needs no display, and
    // may be where there is none (over ssh): SDL's driver without one. On a
    // Mac it so stays off the WindowServer, which draws the user's screen
    // and which every application, seen or not, is connected to.
    // (--doctor: the display's own driver, to say what it is, else none.)
    if (offscreen && !opt_.doctor) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    // Its name for the desktop: Wayland's app_id and X11's WM_CLASS are
    // "blit" (blit.desktop's: a tiling window manager's rules, the dock's
    // icon), and its frame is the window manager's own (server-side
    // decorations, which SDL asks for through xdg-decoration unless it is
    // told to prefer drawing them itself with libdecor).
    {  // (what blit asks of the network, kept across runs: Show the network log)
        std::string ignored;
        if (fs_mkdirs(cache_dir(), &ignored)) net_log_file(cache_dir() + "/network.log");
        // (Traces, plots' numbers and RTOS recordings kept there, a day old: dropped.)
        if (!cache_dir().empty())
            thread_start([cache = cache_dir()] {
                for (const char* kept : {"/systrace", "/numbers", "/sysview"}) fs_drop_old(cache + kept, 86400);
            }).detach();
    }
    SDL_SetAppMetadata("blit", nullptr, "blit");
    SDL_SetHint(SDL_HINT_APP_ID, "blit");
    SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_PREFER_LIBDECOR, "0");
    if (!offscreen) wayland_frames_check();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        if (opt_.doctor) doctor_display_ = SDL_GetError();
        if (!opt_.doctor || !SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy") || !SDL_Init(SDL_INIT_VIDEO)) {
            *err = std::string("SDL failed to start: ") + SDL_GetError();
            return false;
        }
    }
    t_sdl_ = now_ns();
    // What the Plots folder's watch heard before now (FSEvents tells of the
    // folder made and emptied, just after it starts) woke nothing: there was
    // no SDL to wake. Taken, so the next figure wakes blit, as each one does
    // (a watch wakes only for the first change since the last taken).
    plots().take();

    // The font is found, loaded and rasterized on another thread while the
    // window is being created. That needs the display scale before there is
    // a window, so it is guessed from the main display and checked later.
    float guess = 2.0f;
    if (!offscreen) {
        // What SDL_GetWindowDisplayScale will report for a window there.
        const SDL_DisplayID display = SDL_GetPrimaryDisplay();
        guess = SDL_GetDisplayContentScale(display);
        if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display)) guess *= mode->pixel_density;
    }
    if (opt_.scale > 0) guess = opt_.scale;
    if (guess <= 0) guess = 1;
    std::unique_ptr<Font> early;
    std::string early_warnings;
    std::jthread font_thread = jthread_start([&] {
        auto f = std::make_unique<Font>();
        std::string ignored;
        if (f->init(font_spec(guess), &ignored, &early_warnings)) early = std::move(f);
    });

    fx_live_ = !offscreen;  // (a scripted run draws things where they end up)
    if (!offscreen) {
        win_ = window_make("blit", cfg_.window_width, cfg_.window_height);
        if (!win_) {
            *err = std::string("cannot create window: ") + SDL_GetError();
            return false;
        }
        const char* const driver = SDL_GetCurrentVideoDriver();
        pointer_late_ = driver && std::strcmp(driver, "wayland") == 0;
    }
    t_window_ = now_ns();
    menu_create();  // (offscreen too: the tests' menudump)
    // (window.gpu: the GPU built in, or one of its own; BLIT_GPU_PREFER over it, for a run of its own: the tests')
    const char* prefer = std::getenv("BLIT_GPU_PREFER");
    blit_gpu_prefer(prefer && *prefer ? prefer : cfg_.window_gpu.c_str());
    if (!gpu_->init(win_, opt_.frames_in_flight, opt_.debug, err)) return false;
    // blit's own environment is set (setenv: the login shell's, the plots'
    // and MATLAB's helpers', above, and the Vulkan driver chosen by the
    // GPU's start): no thread of blit's may read it or spawn with it as that
    // happens, so the programs init.lua and the plugins started meanwhile
    // start only now. (blit sets nothing in it after this.)
    env_settled_ = true;
    if (script_ && script_->jobs) script_->jobs->release();
    if (gpu_->software() && !gpu_->gpu_failed().empty()) notify("The GPU could not be used (" + gpu_->gpu_failed() + "): drawing with the CPU, which is slower. blit --doctor says more", 1);
    t_gpu_ = now_ns();
    update_refresh();
    apply_present_mode();
    if (win_) {
        density_ = SDL_GetWindowPixelDensity(win_);
        scale_ = SDL_GetWindowDisplayScale(win_);
        SDL_GetWindowSizeInPixels(win_, &px_w_, &px_h_);
    } else {
        px_w_ = opt_.off_w;
        px_h_ = opt_.off_h;
        scale_ = density_ = 2;
        if (!gpu_->set_offscreen(px_w_, px_h_)) {
            *err = "cannot create offscreen target";
            return false;
        }
    }
    if (density_ <= 0) density_ = 1;
    if (scale_ <= 0) scale_ = 1;
    if (opt_.scale > 0) scale_ = opt_.scale;
    font_thread.join();
    if (early && early->px() == pt_ * scale_) {
        print_warnings("font", early_warnings);
        if (!adopt_font(std::move(early), err)) return false;
    } else if (!load_font(err)) {  // the guess was wrong, or loading failed: do it here
        return false;
    }
    t_font_ = now_ns();

    if (loader.joinable()) loader.join();
    if (!file_ok && !folder) {
        SDL_PathInfo info;
        if (SDL_GetPathInfo(opt_.file, &info)) {
            *err = file_err;
            return false;
        }
        pane_->doc->ed.path = opt_.file;  // new file: created on first save
        start_syntax(0);
    }
    t_file_ = now_ns();
    if (!pane_->doc->ed.path.empty()) pane_->doc->disk_stamp = file_stamp(pane_->doc->ed.path);
    lsp_pending_ = !pane_->doc->ed.path.empty();  // a language server starts once the first frame is out
    grammars_pending_ = true;

    pick_theme();
    panel_apply_config(true);
    // (The tests' harness sets BLIT_FRAME_ROOM: an offscreen size is the
    // room inside the frame, the texture made larger by the toolbar and the
    // strips, so that what a test sees in the text is the same in either
    // frame. Its points are still the window's.)
    if (!win_ && studio_on() && std::getenv("BLIT_FRAME_ROOM") && *std::getenv("BLIT_FRAME_ROOM") == '1') {
        const int ch = font_->cell_h();
        px_w_ += strip_px() + rstrip_px();
        px_h_ += toolbar_px() + (status_px() ? status_px() - (ch + ch / 4) : 0);  // (and its taller status bar)
        if (!gpu_->set_offscreen(px_w_, px_h_)) {
            *err = "cannot create offscreen target";
            return false;
        }
    }
    place_panes(px_w_, px_h_);  // so that the view has a size before its first frame
    if (opt_.goto_line > 0) {
        Editor& ed = pane_->doc->ed;
        const u64 start = ed.buf.line_start(opt_.goto_line - 1), line = ed.buf.line_of(start);
        ed.move_to(std::min(start + (opt_.goto_at ? opt_.goto_at - 1 : 0), ed.line_end(line)), false);
        pane_->target_y = pane_->scroll_y = static_cast<double>(opt_.goto_line - 1) * text_ch();
    }
    pane_->target_x = pane_->scroll_x = static_cast<double>(opt_.goto_col) * text_cw();
    if (opt_.goto_at > 0) scroll_to_cursor();  // (file:LINE:COL: a column far along its line in view)
    if (opt_.select_all) pane_->doc->ed.select_all();
    if (pane_->doc->nb) markdown().open();  // (a notebook: drawn beside its script)
    if (win_) {
        SDL_StartTextInput(win_);
        SDL_AddEventWatch(event_watch, this);
    }
    desktop_sync();
    desktop().probe();  // (whether the desktop asks for less motion: appdesktop.cpp)
    if (opt_.goto_line > 0) jump_landed();
    start_init();  // (shown if no file was given)
    if (file_ok && !pane_->doc->nb && !pane_->doc->mlx) {
        const u8 was = pane_->doc->encoding;
        encodings().detect(*pane_->doc);  // (not UTF-8: read as what it is)
        if (pane_->doc->encoding != was) {  // (its colours again, for the text as read)
            stop_syntax();
            start_syntax(0);
        }
        vendor_note(*pane_->doc);  // (vendored, generated or binary: not typed in until allowed, and a binary's bytes kept as they are, as open_path has it)
        binary_note(*pane_->doc);
        text_note(*pane_->doc);  // (a large file, invisible characters, mixed line ends: said)
        undo_restore(*pane_->doc);  // (and its undo history)
    }
    if (file_ok && !pane_->doc->ed.path.empty()) recent_add(pane_->doc->ed.path, false);
    if (file_ok && !pane_->doc->ed.path.empty() && !is_remote(pane_->doc->ed.path)) watch_files();  // (heard of if another program writes it, as a file opened later is: not only once the window is focused)
    if (file_ok) hdl().hdl_list_check(pane_->doc->ed.path);  // (a Verilog file list given: its problems; a source: its checks)
    if (file_ok) matlab_checks().look(pane_->doc->ed.path);  // (a MATLAB file: its checks)
    if (file_ok) bus_regs().agree_file(pane_->doc->ed.path, false);  // (a design's source or register map: the registers held against each other)
    notebooks().keeping.on = !opt_.clean && (win_ || std::getenv("BLIT_KERNEL_KEEP"));  // (a scripted run leaves none, and joins none)
    script_started(!file_ok && !folder);
    if (later_file) open_place({opt_.file, opt_.goto_line, opt_.goto_at});
    if (folder && !project_open(opt_.file) && !panel_px()) panel_toggle();  // (the folder, shown)
    for (const OpenAsk& f : opt_.more) open_place(f);
    if (opt_.has_stdin) text_new(opt_.stdin_text);  // (`cmd | blit -`: what came on stdin, in a tab of its own)
    if (!opt_.compare.empty()) compare_open(opt_.compare, opt_.compare_files);  // (blit --diff, --merge with none running to hand them to)
    scratch().restore();  // (the scratch tabs kept at the last quit)
    snap_restore_loose();  // (and what a crash left of them, and of windows with no folder)
    instances().remote_edits();  // (and those of EDITOR in a terminal on another machine)
    note_live().on_place = [this](u64 doc, const std::string& link, u64 line) { note_run().go(doc, link, line); };
    notes().on_folders = [this](bool stops) {  // (what may run is another now: servers for what they may read)
        if (stops) lsp().lsp_restart();  // (those of the folder that may not run now go with the others, which start again)
        lsp_pending_ = true;
    };
    instances().on_capture = [this](const std::string& line, const std::string& note) { return notes().captured(line, note); };
    if (!opt_.notes) instances().start();  // (files from a later `blit` come here; the Notes window has been listening since notes_begin)
    else post_wake(Wake::kInstance);  // (what came while it started)
    updates().check(UpdateFeature::Ask::kItself);  // (a newer release, once a day: appupdate.cpp)
    own_crashes().offer();  // (and a crash of the last run's, said)
    if (terms_keep()) kept_terms().started(cfg_.restore);  // (and programs left running)
    kept_kernels().started();  // (and kernels)
    return true;
}

// How finished frames reach the screen. Vsync is the safe default. On macOS
// a window is always composited in step with the display, and what is best
// there goes by the display's rate (measured on an M5 Pro, a frame's time from
// beginning to being on the screen, and what a scroll's start leaves out):
//   60 Hz    "immediate" 46 to 65 ms, a refresh; vsync 29 ms, hardly any
//   160 Hz   "immediate" 17 ms, a refresh; vsync 30 to 48 ms, for which
//            three images are too few: every second refresh goes without
// So a window on a slow display has vsync, its frames begun at the refreshes
// and not ahead of them (which would queue them up: 48 ms again).
void App::apply_present_mode() {
    if (!win_) return;
    int mode = Renderer::kVsync;
    bool window = false;  // (a Mac's, whose display link says when a frame begins)
    if (opt_.present) {
        const std::string_view pm = opt_.present;
        if (pm == "immediate") mode = Renderer::kImmediate;
        if (pm == "mailbox") mode = Renderer::kMailbox;
    } else {
#if defined(__APPLE__)
        window = !(SDL_GetWindowFlags(win_) & SDL_WINDOW_FULLSCREEN);
        if (window && !FramePacer::slow(pacer_.fastest_ns())) mode = Renderer::kImmediate;
#endif
    }
    if (!gpu_->set_present_mode(mode)) gpu_->set_present_mode(mode = Renderer::kVsync);
    pacer_.queued(mode == Renderer::kVsync && !window);
}

// The font the settings ask for, at a given display scale. --font and --size
// on the command line win over the config file.
FontSpec App::font_spec(float scale) const {
    FontSpec s;
    s.family = font_tried_ ? *font_tried_ : opt_.font ? opt_.font : cfg_.font_family;
    s.style = cfg_.font_style;
    s.px = pt_ * scale;
    s.line_height = cfg_.line_height;
    s.ligatures = cfg_.ligatures;
    s.features = cfg_.font_features;
    s.styles = cfg_.font_styles();  // the italic and bold faces the themes use
#if BLIT_DEV
    // The tests' cell, whatever fonts the machine has (CMakeLists.txt sets it
    // where macOS's own font does not give it).
    if (const char* cell = std::getenv("BLIT_CELL"); cell && std::sscanf(cell, "%dx%d", &s.cell_w26, &s.cell_h26) != 2) s.cell_w26 = s.cell_h26 = 0;
#endif
    return s;
}

bool App::adopt_font(std::unique_ptr<Font> f, std::string* err) {
    if (!gpu_->set_font(*f, err)) return false;
    const auto zoomed = zoom_cells();  // (the zoomed splits' cells, before their fonts are made again from this one)
    font_ = std::move(f);
    pad_x_ = std::min(font_->cell_w(), font_->cell_w() / 2 + 2);  // at most one cell, see layout()
    zoom_refont(zoomed);
    for (const std::unique_ptr<AppWindow>& w : windows_) w->no_font_px = 0;  // (another font: tried again)
    return true;
}

bool App::load_font(std::string* err) {
    // (From a window on a display of another scale, a key there: the first
    // window's font made again at the first window's scale, with that
    // window's own put back in its place meanwhile. Its own is made again
    // at the new size as it is next drawn: window_font.)
    AppWindow* const on = scoped_ && scope_ && scope_->swapped ? window_of(win_on_) : nullptr;
    auto unswap = [&] {
        std::swap(font_, on->font);
        std::swap(scale_, on->scale);
        scope_->swapped = !scope_->swapped;
    };
    if (on) unswap();
    auto f = std::make_unique<Font>();
    std::string warnings;
    f->set_gamma(text_gamma_);  // (before its letters are drawn)
    bool ok = f->init(font_spec(scale_), err, &warnings);
    if (ok) {
        print_warnings("font", warnings);
        ok = adopt_font(std::move(f), err);
    }
    if (on) unswap();
    return ok;
}

// Sets the colours from the current theme, including the ink palette and
// which palette entry and which italic or bold face each syntax style uses.
// A cell can pick one of 32 inks, of which 24 are for syntax; themes use far
// fewer distinct colours than that. Must run again after the font changes: the faces belong to it.
void App::pick_theme() {
    ThemeColors shown = cfg_.theme(dark());
    if (cfg_.look_colour_blind) colour_blind_safe(&shown, dark());  // (look.colour_blind: blue and orange for green and red)
    const ThemeColors& tc = shown;
    theme_ = make_theme(tc);
    ++theme_gen_;
    // The code's glyph edges as heavy as the UI's text (UiPaint: light text
    // on a dark ground a little heavier, as the system draws it), as much as
    // font.contrast says.
    {
        text_gamma_ = 1.0f - cfg_.font_contrast * (1.0f - (is_dark(tc.foreground.r, tc.foreground.g, tc.foreground.b) ? 0.92f : 0.78f));
        if (font_) font_->set_gamma(text_gamma_);
        for (const ZoomFont& z : zoom_fonts_) z.font->set_gamma(text_gamma_);
        for (const std::unique_ptr<AppWindow>& w : windows_)
            if (w->font) w->font->set_gamma(text_gamma_);
    }
    plugins().script_theme_seen();
    guide_inks_ = static_cast<u32>(std::min<size_t>(tc.guides.size(), kInkGuides));
    // The documents on show (the one in front in each split) share the
    // palette: each colour any of them uses gets one ink.
    u32 inks = 1;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (!p->doc) continue;
        Doc& d = *p->doc;
        // Each syntax style's ink (a colour the palette has, or one more) and face.
        auto bits_of = [&](const std::string& name) {
            // A bracket by its depth (the worker's "bracket.N"): the theme's
            // colour for that depth, else what punctuation is.
            TokenStyle style;
            if (name.starts_with("bracket.") && cfg_.syntax_brackets && !tc.brackets.empty()) style.color = tc.brackets[static_cast<size_t>(std::atoi(name.c_str() + 8)) % tc.brackets.size()];
            else style = tc.syntax_style(name.starts_with("bracket.") ? std::string_view("punctuation.bracket") : std::string_view(name));
            const Rgb c = style.color;
            u32 face = cfg_.font_style_of(style);
            if (!font_->ensure_style(face)) face = 0;
            for (const ZoomFont& z : zoom_fonts_) z.font->ensure_style(face);  // (and the zoomed splits' fonts)
            u32 ink = 0;
            while (ink < inks && (theme_.palette[ink][0] != c.r || theme_.palette[ink][1] != c.g || theme_.palette[ink][2] != c.b)) ++ink;
            if (ink == inks) {
                if (inks == kInkSyntaxEnd) ink = 0;  // out of inks: plain text
                else std::ranges::copy(std::array<float, 4>{c.r, c.g, c.b, 1}, theme_.palette[inks++]);
            }
            return (ink << kCellInkShift) | (face << Font::kStyleShift);
        };
        if (d.marks) {  // a diff: added, removed, a hunk's heading, the rest of the headings (and its code's colours, from 5 on)
            d.style_bits[1] = kInkAdded << kCellInkShift;
            d.style_bits[2] = kInkDiagnostic << kCellInkShift;
            d.style_bits[3] = kInkAccent << kCellInkShift;
            d.style_bits[4] = kInkMuted << kCellInkShift;
            for (size_t s = 0; s < d.code_styles.size() && s + 5 < 256; ++s) d.style_bits[s + 5] = bits_of(d.code_styles[s]);
            continue;
        }
        const std::vector<std::string>& names = d.syntax.style_names();
        d.styles_known = d.syntax.names_version();
        std::fill(std::begin(d.style_bits), std::end(d.style_bits), 0u);
        for (size_t s = 1; s < names.size() && s < 256; ++s) {
            d.style_bits[s] = bits_of(names[s]);
        }
    }
    live_inks(inks);
    dirty_ = true;
}

// The palette's entries for what a note shown live is drawn in
// (markdown.hpp's inks): one of the theme's that is that colour, a new one
// after the syntax's while there is room, or the nearest there is.
void App::live_inks(u32 inks) {
    float md[kMdInkCount][3];
    md_ink_colours(cfg_.theme(dark()), theme_.bg, md);
    live_inks_[kMdText] = 0;
    for (u32 i = 1; i < kMdInkCount; ++i) {
        const auto far = [&](u32 ink) {
            float sum = 0;
            for (int c = 0; c < 3; ++c) sum += (theme_.palette[ink][c] - md[i][c]) * (theme_.palette[ink][c] - md[i][c]);
            return sum;
        };
        u32 best = 0;
        for (u32 ink = 0; ink < 32; ++ink)
            if ((ink < inks || ink >= kInkDiagnostic) && far(ink) < far(best)) best = ink;
        if (far(best) > 1e-4f && inks < kInkSyntaxEnd) {
            best = inks++;
            std::copy(md[i], md[i] + 3, theme_.palette[best]), theme_.palette[best][3] = 1;
        }
        live_inks_[i] = best;
    }
}

// ---------------------------------------------------------------- syntax

// Begins highlighting the open file, if a grammar for it is installed.
// Nothing here waits: loading the grammar, parsing and querying all happen
// on the syntax worker.
void App::start_syntax(u64 first_line, bool at_launch) {
    if (!cfg_.syntax || (pane_->doc->ed.path.empty() && pane_->doc->lang.empty())) return;
    char head[128];
    const u64 n = pane_->doc->ed.buf.read(0, head, sizeof head);
    const std::string_view first(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
    SyntaxOptions so = syntax_options(cfg_);
    so.max_bytes = pane_->doc->syntax_forced ? ~0ull : static_cast<u64>(cfg_.syntax_max_mb * 1048576.0f);
    so.hold_full_parse = at_launch;  // released by the first frame
#if BLIT_DEV
    if (const char* mode = SDL_getenv("BLIT_SYNTAX_COMPILE"))  // tests: "whole" or "parts"
        so.compile = *mode == 'p' ? SyntaxOptions::kPartsOnly : SyntaxOptions::kWholeOnly;
#endif
    pane_->doc->syntax.set_notify([] {  // on the worker thread: wake the event loop
        post_wake(Wake::kSyntax);
    });
    const std::string& chosen = pane_->doc->lang;  // (one chosen from the status bar, over the file's name)
    // Too large to highlight: said once, with how to have it all the same
    // (and only for a file whose language has a grammar).
    if (const u64 size = pane_->doc->ed.buf.size(); size > so.max_bytes && !pane_->doc->big_noted && !(chosen.empty() ? Syntax::language_for(pane_->doc->ed.path, first, cfg_.grammars) : chosen == "-" ? std::string() : chosen).empty()) {
        pane_->doc->big_noted = true;
        notify(std::string(base_name(pane_->doc->ed.path)) + " is not highlighted: it is " + size_text(size) + ", over syntax.max_file_mb (" + std::to_string(static_cast<int>(cfg_.syntax_max_mb)) + " MB). "
               "\"Highlight this large file anyway\" turns it on for it.", 1);
    }
    if (!pane_->doc->syntax.attach(pane_->doc->ed.buf, chosen.empty() ? Syntax::language_for(pane_->doc->ed.path, first, cfg_.grammars) : chosen == "-" ? std::string() : chosen, so)) return;
    pane_->doc->ed.listen(&pane_->doc->syntax);
    pane_->doc->syntax.want(pane_->doc->ed.buf, first_line, first_line + 200);
}

// "Highlight this large file anyway": the file in front, past
// syntax.max_file_mb, highlighted all the same (as far as tree-sitter
// goes: 2 GB).
void App::syntax_force() {
    Doc& d = *pane_->doc;
    if (d.syntax_forced) return notify("It is highlighted already, as far as its grammar goes");
    d.syntax_forced = true;
    stop_syntax();
    start_syntax(static_cast<u64>(std::max(0.0, pane_->target_y)) / static_cast<u64>(text_ch()));
    dirty_ = true;
}

// The language of the open file, by its name or first line; "" if unknown.
std::string App::file_language() const {
    if (!pane_->doc->lang.empty()) return pane_->doc->lang == "-" ? std::string() : pane_->doc->lang;  // (chosen from the status bar)
    if (pane_->doc->ed.path.empty()) return {};
    char head[128];
    const u64 n = pane_->doc->ed.buf.read(0, head, sizeof head);
    const std::string_view first(head, static_cast<size_t>(std::min<u64>(n, std::string_view(head, n).find('\n'))));
    return Syntax::language_for(pane_->doc->ed.path, first, cfg_.grammars);
}

const std::vector<LspCell>& App::doc_cells(Doc& d) const {
    if (d.cells_rev == d.ed.revision()) return d.cells;
    d.cells_rev = d.ed.revision();
    d.cells.clear();
    if (d.ed.buf.size() > kCellsMost || !d.has_own_text() || doc_language(d) != "markdown") return d.cells;
    // (A language blit has no grammar for may still have a server: by its
    // name, as one blit does not know at all is, "text".)
    d.cells = note_code_cells(d.ed.buf.text(0, d.ed.buf.size()), [&](const std::string& name) {
        std::string lang = Syntax::language_called(name, cfg_.grammars);
        const auto served = [&](const LspServer& s) { return s.enabled && std::ranges::find(s.languages, name) != s.languages.end(); };
        if (lang.empty() && (std::ranges::any_of(builtin_lsp_servers(), served) || std::ranges::any_of(cfg_.lsp_servers, served))) lang = name;
        return lang.empty() ? std::string("text") : lang;
    });
    return d.cells;
}

const LspCell* App::front_cell() const {
    Doc* d = pane_ ? pane_->doc : nullptr;
    if (!d) return nullptr;
    const std::vector<LspCell>& cells = doc_cells(*d);
    return cells.empty() ? nullptr : cell_at(cells, static_cast<u32>(d->ed.buf.line_of(d->ed.cursor())));
}

std::string App::code_language() const {
    const LspCell* cell = front_cell();
    return cell ? cell->language : file_language();
}

bool App::code_around(u64 at, u64* lo, u64* hi) const {
    Doc* d = pane_ ? pane_->doc : nullptr;
    *lo = 0, *hi = d ? d->ed.buf.size() : 0;
    if (!d) return false;
    const Buffer& b = d->ed.buf;
    const std::vector<LspCell>& cells = doc_cells(*d);
    const LspCell* cell = cells.empty() ? nullptr : cell_at(cells, static_cast<u32>(b.line_of(std::min(at, b.size()))));
    if (!cell) return false;
    *lo = b.line_start(cell->line);
    *hi = cell->end() < b.line_count() ? b.line_start(cell->end()) : b.size();
    return true;
}

// Asks for the grammars the settings want installed and that are not: the
// ones listed under [syntax] install and, with auto_install, the open
// file's. Fetching and building happen on the installer's thread;
// sync_grammars() hears when one is done.
void App::want_grammars() {
    if (!cfg_.syntax || (cfg_.syntax_install.empty() && !cfg_.syntax_auto_install)) return;
    const std::vector<GrammarSource> list = grammar_list(cfg_.grammars);
    std::vector<std::string> wanted = cfg_.syntax_install;
    if (cfg_.syntax_auto_install) {
        const std::string lang = file_language();
        if (!lang.empty() && find_grammar(list, lang)) wanted.push_back(lang);
        if (pane_ && pane_->doc)
            for (const LspCell& c : doc_cells(*pane_->doc))  // (a note's cells')
                if (find_grammar(list, c.language)) wanted.push_back(c.language);
    }
    // (And what each is installed along with, which one installed before it was may lack.)
    for (size_t i = 0, n = wanted.size(); i < n; ++i)
        if (const GrammarSource* g = find_grammar(list, grammar_parser(list, wanted[i])))
            for (const std::string& w : g->with) wanted.push_back(w);
    bool asked = false;
    for (std::string& name : wanted) {
        name = grammar_parser(list, name);  // (an alias: the grammar it uses)
        const GrammarSource* g = find_grammar(list, name);
        if (g && grammar_state(*g) == GrammarState::kInstalled) continue;
        if (!asked) {
            grammars_->set_notify([] {  // on the installer's thread: wake the event loop
                post_wake(Wake::kGrammar);
            });
            asked = true;
        }
        grammars_->request(list, name);
    }
}

void App::sync_grammars() {
    for (const GrammarInstaller::Done& d : grammars_->poll()) {
        if (!d.ok) {
            notify("The " + language_name(d.name, cfg_.grammars) + " grammar was not installed: " + d.message, 2);
            continue;
        }
        notify("Installed the " + language_name(d.name, cfg_.grammars) + " grammar");
        ++grammars_gen_;
        // An open file may have been waiting for it (an alias's file too).
        const std::vector<GrammarSource> list = grammar_list(cfg_.grammars);
        for_each_doc([&] {
            const std::string own = grammar_parser(list, file_language());
            const GrammarSource* g = find_grammar(list, own);
            const bool along = pane_->doc->syntax.active() &&  // (what it is installed along with, or a note's cell is in: painted again, with it)
                               ((g && std::ranges::find(g->with, d.name) != g->with.end()) ||
                                std::ranges::any_of(doc_cells(*pane_->doc), [&](const LspCell& c) { return grammar_parser(list, c.language) == d.name; }));
            if (!along && (d.name != own || (pane_->doc->syntax.active() && pane_->doc->syntax.language() == d.name))) return;
            stop_syntax();
            start_syntax(static_cast<u64>(std::max(0.0, pane_->doc->scroll_y)) / static_cast<u64>(text_ch()));
        });
        pick_theme();
    }
}

// Whether the file in front's language has no grammar installed (its text
// is plain for want of one). Looks at the disk: asked when the status bar
// is made again, not at every frame.
bool App::grammar_missing() {
    const Doc& d = *pane_->doc;
    if (!cfg_.syntax || d.syntax.active() || !d.syntax_wanted()) return false;
    const std::string lang = file_language();
    if (lang.empty()) return false;
    const SyntaxOptions so = syntax_options(cfg_);
    return !Syntax::installed(lang, so);
}

std::vector<std::pair<u32, std::string>> App::code_captures(const std::string& lang, std::string_view code) {
    static std::unordered_map<std::string, std::vector<std::pair<u32, std::string>>> kept;
    if (lang.empty() || code.empty() || code.size() > 4096 || !cfg_.syntax) return {};
    std::string key = lang + '\n';
    key += code;
    if (const auto it = kept.find(key); it != kept.end()) return it->second;
    const SyntaxOptions so = syntax_options(cfg_);
    std::vector<std::pair<u32, std::string>> runs;
    std::vector<u8> styles;
    std::vector<std::string> names;
    if (Syntax::highlight_text(lang, code, so, &styles, &names))
        for (size_t k = 0; k < styles.size();) {
            size_t e = k;
            while (e < styles.size() && styles[e] == styles[k]) ++e;
            runs.push_back({static_cast<u32>(e), styles[k] < names.size() && styles[k] ? names[styles[k]] : std::string()});
            k = e;
        }
    if (kept.size() > 512) kept.clear();
    kept.emplace(std::move(key), runs);
    return runs;
}

// The grammar of the file in front's language, fetched and built by the
// installer on its thread, as the settings' syntax.install would have it;
// the bottom line says when it is in (sync_grammars), and the file is
// coloured then.
void App::grammar_install() {
    // (At a note's cell, its language's, once the note has its own.)
    const std::string lang = grammar_missing() ? file_language() : code_language();
    if (lang.empty()) return notify("This file has no language");
    const std::string name = language_name(lang, cfg_.grammars);
    const std::vector<GrammarSource> list = grammar_list(cfg_.grammars);
    const GrammarSource* g = find_grammar(list, grammar_parser(list, lang));  // (an alias: the grammar it uses)
    if (!g || g->repo.empty()) return notify("No grammar is known for " + name, 1);
    if (!grammar_missing() && grammar_state(*g) == GrammarState::kInstalled) return notify("The " + name + " grammar is installed");
    grammars_->set_notify([] {  // on the installer's thread: wake the event loop
        post_wake(Wake::kGrammar);
    });
    grammars_->forgive();  // (one that failed before may be tried again)
    grammars_->request(list, g->name);
    notify("Installing the " + name + " grammar\xE2\x80\xA6");
}

// Must run before the buffer is replaced: the worker reads its memory.
void App::stop_syntax() {
    pane_->doc->ed.unlisten(&pane_->doc->syntax);
    pane_->doc->syntax.detach();
    pane_->doc->styles_known = 0;
}

// Once per frame: tell the worker what is on screen and take what it has
// finished. Both are a few comparisons when nothing changed.
void App::sync_syntax() {
    if (!pane_->doc->syntax.active()) return;
    const u64 top_row = static_cast<u64>(std::max(0.0, pane_->scroll_y)) / static_cast<u64>(text_ch());
    const u64 top = line_of_row(top_row), bottom = line_of_row(top_row + static_cast<u64>(visible_rows()) + 1);
    pane_->doc->syntax.want(pane_->doc->ed.buf, top, bottom);
    if (pane_->doc->syntax.poll()) {
        const std::string msg = pane_->doc->syntax.take_message();
        if (!msg.empty()) std::fprintf(stderr, "blit: %s\n", msg.c_str());
        if (!pane_->doc->syntax.active()) pane_->doc->ed.unlisten(&pane_->doc->syntax);
        if (pane_->doc->syntax.names_version() != pane_->doc->styles_known) pick_theme();
        ++pane_->doc->hl_gen;
        dirty_ = true;
    }
}

// For screenshots, tests and benchmarks: wait until the colours for the
// current view are in.
void App::settle_syntax() {
    for_each_pane([this] {  // every split on show
        pane_->doc->syntax.release();
        for (int i = 0; i < 3 && pane_->doc->syntax.active(); ++i) {
            sync_syntax();
            pane_->doc->syntax.wait_idle();
        }
        sync_syntax();
    });
}

// The settings kept outside cfg_, by what edits a text: at startup, and
// when the settings change.
void App::editing_settings() {
    Editor::undo_levels = cfg_.undo_levels;  // (each text's oldest steps let go of past it, at its next edit)
    vim_->clipboard = 0;  // (editor.clipboard: "unnamed", "unnamedplus", or both, a comma between)
    for (size_t at = 0; at <= cfg_.clipboard.size();) {
        const size_t comma = std::min(cfg_.clipboard.find(',', at), cfg_.clipboard.size());
        const std::string_view one = std::string_view(cfg_.clipboard).substr(at, comma - at);
        vim_->clipboard |= one == "unnamed" ? 1 : one == "unnamedplus" ? 2 : 0;
        at = comma + 1;
    }
}

// Re-reads the config file if it changed on disk and applies what differs.
// New settings: whatever they change is made again (the font, colours,
// language servers, grammars, the side panel).
void App::apply_config(Config next) {
    const bool font_changed = next.font_family != cfg_.font_family || next.font_style != cfg_.font_style ||
                              next.font_size != cfg_.font_size || next.line_height != cfg_.line_height ||
                              next.ligatures != cfg_.ligatures || next.font_features != cfg_.font_features;
    const float old_size = cfg_.font_size;
    // Which file endings the settings give to which language: a change can
    // make an open file another language, for its colours and its server.
    auto endings = [](const Config& c) {
        std::vector<std::pair<std::string, std::vector<std::string>>> out;
        for (const GrammarSource& g : c.grammars)
            if (!g.extensions.empty()) out.emplace_back(g.name, g.extensions);
        return out;
    };
    const bool types_changed = endings(next) != endings(cfg_);
    const bool syntax_changed = next.syntax != cfg_.syntax || next.syntax_max_mb != cfg_.syntax_max_mb ||
                                next.parser_dirs != cfg_.parser_dirs || next.query_dirs != cfg_.query_dirs || types_changed;
    const bool grammars_changed = next.syntax_install != cfg_.syntax_install || next.syntax_auto_install != cfg_.syntax_auto_install ||
                                  next.grammars != cfg_.grammars;
    const bool lsp_changed =
        next.lsp != cfg_.lsp || next.lsp_max_mb != cfg_.lsp_max_mb || next.lsp_servers != cfg_.lsp_servers || types_changed;
    const bool python_changed = next.python_interpreter != cfg_.python_interpreter;
    const bool crash_changed = next.crash_reports != cfg_.crash_reports;
    cfg_ = std::move(next);
    trust_projects_set(cfg_.trust_projects);  // (trust.hpp: for the threads that ask, too)
    if (crash_changed) own_crashes().start();
    if (python_changed) python().pin();  // (every folder's Python looked for again)
    remote().settings();  // (the next connection's hello says the times)
    forwards().ports_watch();  // (remote.ports_detect)
    editing_settings();
    for (const std::unique_ptr<Pane>& p : panes_) {
        for (const std::shared_ptr<Doc>& d : p->docs) d->ed.tab_width = d->ec && d->ec->tab_width > 0 ? static_cast<u32>(d->ec->tab_width) : cfg_.tab_width;  // (.editorconfig's still wins)
        p->cache_rev = ~0ull;  // columns depend on the tab width
    }
    if (syntax_changed)
        for_each_doc([this] {
            stop_syntax();
            start_syntax(0);
        });
    if (lsp_changed) {
        lsp().stop_lsp();
        lsp().lsp_forgive();
        lsp_pending_ = true;
    }
    if (grammars_changed) {
        grammars_->forgive();
        grammars_pending_ = true;
    }
    config_sync().look();  // (a setting written: init.lua or overrides.conf is another)
    panel_apply_config(false);
    if (font_changed) {
        if (cfg_.font_size != old_size && opt_.pt <= 0) pt_ = cfg_.font_size;
        const int old_cw = font_->cell_w(), old_ch = font_->cell_h();
        std::string err;
        if (load_font(&err)) rescale_scroll(old_cw, old_ch);
        else std::fprintf(stderr, "blit: %s\n", err.c_str());
    }
    pick_theme();
    doc_library().sync();
    dirty_ = true;
}

void App::zoom(float dpt) {
    const float old_pt = pt_;
    const int old_cw = font_->cell_w(), old_ch = font_->cell_h();
    pt_ = std::clamp(dpt == 0 ? (opt_.pt > 0 ? opt_.pt : cfg_.font_size) : pt_ + dpt, 6.0f, 96.0f);
    std::string err;
    if (!load_font(&err)) {
        pt_ = old_pt;
        return;
    }
    rescale_scroll(old_cw, old_ch);
    pick_theme();
    dirty_ = true;
}

// Scroll positions are in pixels: when the cells change size, every view
// keeps its place in the text (the rows stay whole).
void App::rescale_scroll(int old_cw, int old_ch) {
    if (old_cw <= 0 || old_ch <= 0) return;
    const double kx = static_cast<double>(font_->cell_w()) / old_cw;
    const int ch = font_->cell_h();
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (p->zoom) continue;  // (zoom_refont has kept its place, in its own cells)
        p->scroll_y = p->target_y = std::floor(p->scroll_y / old_ch) * ch;
        p->scroll_x *= kx;
        p->target_x *= kx;
        for (auto& [id, at] : p->places) {
            at.scroll_y = std::floor(at.scroll_y / old_ch) * ch;
            at.scroll_x *= kx;
        }
    }
    for (Doc* d : open_docs()) {  // (once each, however many splits show it)
        d->scroll_y = std::floor(d->scroll_y / old_ch) * ch;
        d->scroll_x *= kx;
    }
}

// ---------------------------------------------------------------- files

namespace {

// An .npy here whose shape is not a picture's (one dimension, more than
// three, or values that are not numbers): shown as a table, not in the
// inspector (whose own message says why a file that is no .npy is not read).
bool npy_as_table(const std::string& full) {
    if (is_remote(full)) return false;
    if (full.substr(full.find_last_of('/') + 1).starts_with("blit-picture-")) return false;  // (an array asked for as a picture: debugger.cpp, kernel.cpp)
    std::string head, why;
    if (!fs_read_range(full, 0, 4096, 4096, &head, &why, {})) return false;
    NpyHeader h;
    if (!npy_header(head, &h, &why, NpyCheck::kHeader)) return head.starts_with("\x93NUMPY");  // (an .npy that is not read: its table says why)
    if (h.kind != 'f' && h.kind != 'i' && h.kind != 'u' && h.kind != 'b') return true;
    // (A picture's: bytes or bits, or both sides 64 or more and not far from
    // square; or a third dimension of 1 to 4 channels. A table of numbers,
    // 500 rows of 13, is a table: P shows it as a picture.)
    if (h.shape.size() == 2) {
        if (h.kind == 'b' || (h.kind == 'u' && h.size == 1)) return false;
        const u64 a = h.shape[0], b = h.shape[1];
        return !(a >= 64 && b >= 64 && std::max(a, b) <= 8 * std::min(a, b));
    }
    if (h.shape.size() == 3 && h.shape[2] >= 1 && h.shape[2] <= 4) return false;
    return true;
}

}  // namespace

// A file at a line (and column), or a folder to work in. False when it could
// not be opened.
bool App::open_place(const OpenAsk& f) {
    if (f.path.empty()) return false;
    if (!is_remote(f.path)) {
        if (struct stat st; ::stat(f.path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            if (is_array_folder(full_path(f.path))) return tables().open(full_path(f.path));  // (a Zarr store: its arrays)
            if (is_uftrace_folder(full_path(f.path))) return profiling().trace_open(full_path(f.path)), true;  // (a uftrace recording: its calls)
            if (!project_open(full_path(f.path)) && !panel_px()) panel_toggle();  // (the folder, shown)
            dirty_ = true;
            return true;
        }
    }
    // (A line of a CubeMX project is one of its text, not of its pins.)
    const bool as_text = std::exchange(text_open_, text_open_ || (f.line > 0 && opens_as(full_path(f.path)) == OpensAs::kCubeMx));
    const bool opened = open_path(f.path.c_str());
    text_open_ = as_text;
    if (!opened) return false;
    if (f.line > 0) show_place(f.line - 1, f.col > 0 ? f.col - 1 : 0);
    return true;
}

// A file from another machine, or a script's document, is in its tab: what
// opening a file starts.
void App::remote_opened(Pane& p, Doc& d, bool fresh) {
    d.loading = false;
    d.read_only = tree_address(d.ed.path) || (d.mlx && !d.app && !d.mlx_file);  // (a commit's, or an image's; an app that cannot be edited, a live script that could not be read: as on this machine)
    text_note(d);  // (a large file, invisible characters, mixed line ends: said)
    Pane* const focused = pane_;
    Doc* const front = p.doc;
    pane_ = &p;
    p.doc = &d;
    const bool jumped = d.goto_line != ~0ull;
    if (d.goto_line != ~0ull) {  // a line it was opened to go to (a search's)
        Editor& ed = d.ed;
        const u64 line = std::min<u64>(d.goto_line, ed.buf.line_count() - 1), start = ed.buf.line_start(line);
        // (A language server's column may count UTF-16 units: a byte for each would fall short past
        // letters outside ASCII, even inside one.)
        ed.move_to(d.goto_utf16 ? Lsp::offset_at(ed.buf, static_cast<u32>(line), d.goto_col, true) : std::min(start + d.goto_col, ed.line_end(line)), false);
        d.goto_line = ~0ull;
        d.goto_utf16 = false;
        if (&d == front) {
            if (pane_ == focused) vim_mouse();
            const double ch = text_ch();
            p.target_y = std::clamp(static_cast<double>(line) * ch - (view_h() - ch) / 2, 0.0, std::max(max_scroll_y(), 0.0));
        } else {
            d.scroll_y = std::max(0.0, static_cast<double>(line) * text_ch() - view_h() / 2);
        }
    }
    start_syntax(static_cast<u64>(std::max(0.0, &d == front ? p.target_y : d.scroll_y)) / static_cast<u64>(text_ch()));
    p.doc = front;
    pane_ = focused;
    p.cache_rev = ~0ull;
    if (&d == pane_->doc) {
        lsp_pending_ = true;
        grammars_pending_ = true;
    }
    if (!session_arrived(p, d)) {  // (one a session opened: its view as it was left, and not opened by hand)
        if (!fresh && !tree_address(d.ed.path)) recent_add(d.ed.path, false);
        if (jumped && &d == pane_->doc) jump_landed();
    }
    if (script_) script_opened(d.id, fresh);
    matlab_checks().look(d.ed.path);  // (a MATLAB file: its checks)
    testing().arrived();
    if (rwatch_ && !rwatch_->root().empty() && d.given.empty()) rwatch_->file(d.ed.path);  // (heard as it is written there)
    snap_remote_opened(d);  // (unsaved changes kept when blit last ran: put back)
}

// What a file opens as, by its name (and for some, what it starts with):
// the one place that says so, for a file named on the command line too.
App::OpensAs App::opens_as(const std::string& full) {
    const bool here = !is_remote(full);
    LfsPointer lfs;
    if (here && lfs_pointer_here(full, &lfs)) return OpensAs::kLfsPointer;
    if (here && is_array_folder(full)) return OpensAs::kTable;  // a Zarr store, a folder: its arrays (arraystore.hpp)
    if (here && is_uftrace_folder(full)) return OpensAs::kRecording;  // a uftrace recording, a folder: its calls on a timeline (tracecpu.hpp)
    if (!text_open_ && TableTabs::is_data_path(full) && !array_name_only(full)) return OpensAs::kTable;  // an .npz, Parquet, a workbook, a file of arrays: the table view (datafile.hpp)
    if (data_kind(full) == DataKind::kNpy && npy_as_table(full)) return OpensAs::kTable;  // an array that is not a picture's shape: its table
    if (ImageTabs::is_data_path(full)) return OpensAs::kInspector;
    if (ImageTabs::is_picture_path(full)) return OpensAs::kPicture;
    if (PdfTabs::is_pdf_path(full)) return OpensAs::kPdf;
    if (WaveTabs::is_wave_path(full)) return OpensAs::kWave;
    if (!text_open_ && is_trace_path(full)) return OpensAs::kRecording;  // a SystemView recording, an OTF2 archive, an Nsight Systems report, an AMD GPU profile (tracereaders.hpp)
    if (!text_open_ && is_fxt_path(full)) return OpensAs::kRecording;  // a Fuchsia trace, magic-trace's (tracecpu.hpp; here or there)
    if (!text_open_ && here && full.substr(full.find_last_of('/') + 1).starts_with("events.out.tfevents.")) return OpensAs::kTensorBoard;
    if (!text_open_ && TableTabs::is_report_path(full)) return OpensAs::kTable;  // an Nsight Compute report: the Compute tab (ncureport.hpp)
    if (TableTabs::is_db_path(full)) return OpensAs::kTable;   // a SQLite database: its tables (here or there)
    if (TableTabs::is_mat_path(full)) return OpensAs::kTable;  // a MAT-file: its variables (here or there)
    if (!text_open_ && PcapFeature::opens(full)) return OpensAs::kCapture;
    if (!text_open_ && GraphicsFeature::opens(full)) return OpensAs::kGraphics;
    if (!text_open_ && AudioFeature::opens(full)) return OpensAs::kSound;
    if (!text_open_ && full.ends_with(".blitbundle")) return OpensAs::kBundle;
    if (!text_open_ && (here || tree_here(full)) && binary().opens(full)) return OpensAs::kBinary;  // (a commit's or an image's too)
    if (!text_open_ && here && full.ends_with(".itrace")) return OpensAs::kInstructions;
    if (!text_open_ && here && full.ends_with(".ioc")) return OpensAs::kCubeMx;
    if (!text_open_ && here && TableTabs::is_table_path(full)) return OpensAs::kTable;  // a CSV or TSV as a table (apptable.cpp; another machine's once it comes)
    return OpensAs::kText;
}

// Shows a file in the focused split: in the tab there that has it; else,
// if another split shows it, as a second view of the same text (a picture,
// a PDF or the like is gone to where it is instead); else in a new tab next
// to the one in front (or in that one, if it is a new file nobody has
// typed in). False if it could not be opened; nothing has changed then.
// `must_exist`: a file that is not there is not a new one to make; it is
// said so (another machine's, when its answer comes), and no tab is left.
bool App::open_path(const char* p, bool must_exist) {
    ScriptAddress given;  // (a document a script provides, lua://NAME/...: appscriptdocs.cpp)
    std::string why;
    const bool scripted = script_address(p);
    if (scripted && !script_address_read(p, &given, &why)) return notify(why, 1), false;
    const std::string plain = scripted ? std::string() : plain_path(p);  // (one name for one file: "./x" is "x")
    if (!scripted) p = plain.c_str();
    const std::string full = scripted ? given.text() : full_path(plain);
    remote().unreached_drop(full);
    // (The keyboard in the reference slot: what is pinned there stays, the file opens where the keyboard came from.)
    if (Pane* r = ref_pane(); r && pane_ == r && !ref_filling_)
        if (Pane* to = open_target(); to && to != r) focus_pane(to);
    Pane* where = nullptr;
    size_t have = 0;
    if (!text_open_ && find_open(full, &where, &have)) {
        if (where != pane_ && shareable(*where->docs[have])) {
            show_also(where, have);
            return true;
        }
        focus_pane(where);
        tab_show(have);
        return true;
    }
    if (!scripted && !is_remote(full) && is_array_folder(full)) return tables().open(full);  // a Zarr store, a folder: its arrays (arraystore.hpp)
    if (!scripted && !is_remote(full) && is_uftrace_folder(full)) return profiling().trace_open(full), true;  // a uftrace recording, a folder: its calls on a timeline (tracecpu.hpp)
    if (SDL_PathInfo info; must_exist && !scripted && !is_remote(full) && (!SDL_GetPathInfo(p, &info) || info.type != SDL_PATHTYPE_FILE)) {
        notify("No file " + full, 1);
        return false;
    }
    // (The keyboard in the terminals' split, its few rows: a file opens in
    // the split it came from, where it is read and edited.)
    if (Pane* to = open_target(); to != pane_) focus_pane(to);
    switch (scripted ? OpensAs::kText : opens_as(full)) {
        case OpensAs::kText: break;
        case OpensAs::kLfsPointer: {  // (the file not fetched: as text, whatever its name says it is, and said so)
            LfsPointer lfs;
            if (lfs_pointer_here(full, &lfs)) notify("A Git LFS pointer: " + full.substr(full.find_last_of('/') + 1) + " (" + size_text(lfs.size) + ") is not fetched. \"Fetch the Git LFS file\" gets it", 1);
            break;
        }
        case OpensAs::kTable: return tables().open(full);
        case OpensAs::kInspector: return images().open(full, true);  // a picture read as data (inspect.hpp)
        case OpensAs::kPicture: return images().open(full);          // in a tab of its own (appimage.cpp)
        case OpensAs::kPdf: return pdfs().open(full);                // a PDF too (apppdf.cpp)
        case OpensAs::kWave: return wave_open(full);                 // and a dump's waves (appwave.cpp)
        case OpensAs::kRecording: return profiling().trace_open(full), true;                    // a SystemView recording, a CPU's calls, a cluster's ranks: on a timeline (tracereaders.hpp)
        case OpensAs::kTensorBoard: return tables().tensorboard_open(parent_of(full)), true;  // its run's scalars, as a table
        case OpensAs::kBinary: return binary().open(full);        // a program, a library, an object file, a firmware image: the inspector (appbinary.cpp)
        case OpensAs::kInstructions: return itrace().open(full);  // an instruction trace: the lines that ran (appitrace.cpp)
        case OpensAs::kCapture: return captures().open(full);     // a packet capture: its packets (apppcap.cpp; here or there)
        case OpensAs::kGraphics: return graphics().open(full);    // a graphics capture: its draws and their state (appgraphics.cpp)
        case OpensAs::kSound: return audio().open(full);          // its waveform and spectrogram (appaudio.cpp)
        case OpensAs::kBundle: return bundles().open(full);       // a debug bundle: its page, and its stop to look around in (appbundle.cpp)
        case OpensAs::kCubeMx:                                    // a CubeMX project: its pins and clocks (appioc.cpp; one it cannot read, as text)
            if (cubemx().open(full)) return true;
            break;
    }
    auto fresh = std::make_shared<Doc>();
    fresh->ed.tab_width = cfg_.tab_width;
    std::string err;
    const bool remote = !scripted && is_remote(full);
    if (scripted) {  // a script's: its tab now, and its text when the script gives it
        fresh->given = full;
        fresh->title = given.title();
        fresh->loading = fresh->read_only = true;
    } else if (remote) {  // another machine's: its tab now, and the file when it comes (appremote.cpp)
        fresh->ed.path = full;
        fresh->loading = fresh->read_only = true;
        fresh->must_exist = must_exist || tree_address(full);  // (nothing is made in a commit or an image)
        fresh->as_text = text_open_;  // (a CSV or TSV: its text, not its table, when it comes)
    } else if (fresh->ed.open(p, &err)) {
        if (is_notebook_path(full)) notebooks().load(*fresh);  // (a notebook: the script of its cells)
        if (is_mlx_path(full) || is_mlapp_path(full)) matlab().mlx_load(*fresh);      // (a live script: its text)
        if (!fresh->nb && !fresh->mlx) encodings().detect(*fresh);  // (not UTF-8: read as what it is, and written back so)
        vendor_note(*fresh);  // (vendored or generated code: not typed in until allowed)
        binary_note(*fresh);  // (a binary file: the same, until allowed, and its bytes kept as they are)
        text_note(*fresh);  // (a large file, invisible characters, mixed line ends: said)
        // (Its undo history, kept when it was last closed with this text:
        // a session's tabs' read once the window is up, a few a frame, not
        // all before the first; each reads its file through to hash it.)
        if (!fresh->nb && !fresh->mlx) {
            if (restoring_) undo_later_.push_back(fresh->id);
            else undo_restore(*fresh);
        }
    } else {
        SDL_PathInfo info;
        if (SDL_GetPathInfo(p, &info)) {  // it is there, and cannot be read
            tell(SDL_MESSAGEBOX_ERROR, err.c_str());
            return false;
        }
        fresh->ed.path = p;  // a new file: created on first save
    }
    if (!remote && !scripted && SDL_GetPathInfo(p, nullptr)) recent_add(p, false);  // (one that is there: a new one is not, yet)
    if (!remote && !scripted) fresh->disk_stamp = file_stamp(p);
    // (A text report blit wrote in its cache, OpenMP's, a topology's ...: read as one.)
    static const std::string cache = cache_dir() + "/";
    if (!remote && !scripted && full.starts_with(cache) && full.ends_with(".txt")) fresh->report = fresh->read_only = fresh->no_numbers = true;
    fresh->id = next_doc_id_++;
    const bool reuse = pane_->doc->address().empty() && !pane_->doc->ed.modified() && pane_->doc->ed.buf.size() == 0 && !pane_->doc->read_only;  // (not a profile's tab)
    size_t at = pane_->tab + 1;
    if (reuse) {
        lsp().stop_lsp();
        forget_doc(pane_->doc);  // (before it goes: nothing may still point at it)
        at = pane_->tab;
        pane_->docs[pane_->tab] = std::move(fresh);
        pane_->doc = nullptr;
    } else {
        pane_->docs.insert(pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(fresh));
    }
    if (!pane_->doc) {  // the tab in front was replaced: bring its new contents up
        pane_->doc = pane_->docs[at].get();
        pane_->tab = at;
        pane_->scroll_x = pane_->scroll_y = pane_->target_x = pane_->target_y = 0;
        pane_->cache_rev = ~0ull;
        lsp_pending_ = true;
        grammars_pending_ = true;
    }
    if (!remote && !scripted) {
        // Colours start for it now, wherever it is.
        Doc* front = pane_->doc;
        pane_->doc = pane_->docs[at].get();
        start_syntax(0);
        pane_->doc = front;
    }
    tab_show(at);
    pick_theme();
    dirty_ = true;
    if (scripted) return script_docs().opened(*pane_->docs[at]), true;  // (the scripts hear of it when its text is here)
    if (!remote) watch_files();  // (heard of if another program writes it, wherever it is)
    if (remote) this->remote().load(*pane_->docs[at], false);  // (the scripts hear of it when it is here)
    else if (script_) script_opened(pane_->doc->id, pane_->doc->disk_stamp == 0);  // (BufReadPost or BufNewFile, and FileType, at the next tick)
    if (pane_->doc->nb && !restoring_) markdown().open();  // (a notebook: drawn beside its script)
    hdl().hdl_list_check(p);  // (a Verilog file list: what it names that is not there, as problems, another machine's read there; a source: its checks)
    matlab_checks().look(p);  // (a MATLAB file: its checks)
    bus_regs().agree_file(p, false);  // (and the registers held against each other)
    return true;
}

// Whether the system is in its dark appearance. A Debug build's tests pin
// it with BLIT_APPEARANCE=dark or light, so that what they see does not
// depend on the machine's setting.
bool App::dark() const {
    if (theme_slot_tried_ >= 0) return theme_slot_tried_ == 1;  // (a theme for the other mode being tried: theme_choose)
#if BLIT_DEV
    if (const char* a = std::getenv("BLIT_APPEARANCE"); a && *a) return std::strcmp(a, "light") != 0;
#endif
    return SDL_GetSystemTheme() != SDL_SYSTEM_THEME_LIGHT;
}

// A dialog with one thing to say.
void App::tell(SDL_MessageBoxFlags kind, const char* what) {
#if BLIT_DEV
    // (A scripted run, which draws into a texture, and a benchmark, whose
    // window nobody looks at: nobody to show a dialog to, which would wait
    // for a click for ever. It did where SDL shows one on X, through zenity.)
    if (!win_ || opt_.drive || opt_.shot || opt_.bench) {
        std::fprintf(stderr, "blit: %s\n", what);
        return;
    }
#endif
    SDL_ShowSimpleMessageBox(kind, "blit", what, win_);
}

// Opens init.lua in the editor, making it from the commented template the
// first time (which changes nothing: every line of it is a comment). Saving
// it runs it again (see script_saved()).
void App::open_config() {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(init_path_.c_str(), &info)) {
        const size_t slash = init_path_.find_last_of("/\\");
        if (slash != std::string::npos) SDL_CreateDirectory(init_path_.substr(0, slash).c_str());
        if (std::string err; !fs_write(init_path_, init_template(), &err)) {
            tell(SDL_MESSAGEBOX_ERROR, ("cannot save: " + init_path_ + " (" + err + ")").c_str());
            return;
        }
    }
    open_path(init_path_.c_str());
}

void App::open_setting(const std::string& key) {
    lsp().remember_place();  // (Ctrl-O comes back from it)
    open_config();
    Editor& ed = pane_->doc->ed;
    if (pane_->doc->loading || full_path(ed.path) != full_path(init_path_)) return;
    // The last line that sets it (the one that counts), else the first
    // that is a comment of it, as the template has them.
    const std::string want = "blit.opt." + key;
    u64 live = ~0ull, commented = ~0ull;
    size_t live_at = 0, comment_at = 0, comment_name = 0;
    for (u64 line = 0; line < ed.buf.line_count(); ++line) {
        const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
        if (end - start > 4096) continue;
        const std::string t = ed.buf.text(start, end - start);
        size_t i = t.find_first_not_of(" \t");
        const size_t dashes = i;
        const bool comment = i != std::string::npos && t.compare(i, 2, "--") == 0;
        if (comment) i = t.find_first_not_of(" \t", i + 2);
        if (i == std::string::npos || t.compare(i, want.size(), want) != 0) continue;
        size_t eq = i + want.size();
        while (eq < t.size() && (t[eq] == ' ' || t[eq] == '\t')) ++eq;
        if (eq >= t.size() || t[eq] != '=' || (eq + 1 < t.size() && t[eq + 1] == '=')) continue;  // ("editor.tab_width_x", or a comparison)
        if (!comment) live = line, live_at = eq + 1;
        else if (commented == ~0ull) commented = line, comment_at = dashes, comment_name = i;
    }
    u64 line = live;
    if (line == ~0ull && commented != ~0ull) {  // the template's comment made a setting
        const u64 start = ed.buf.line_start(commented);
        ed.replace(start + comment_at, start + comment_name, "");
        line = commented;
    } else if (line == ~0ull) {  // a line of its own at the end, as it is now
        const u64 size = ed.buf.size();
        char last = '\n';
        if (size) ed.buf.read(size - 1, &last, 1);
        ed.replace(size, size, std::string(last == '\n' ? "" : "\n") + want + " = " + config_lua(config_get(cfg_, key)) + "\n");
        line = ed.buf.line_of(size + (last == '\n' ? 0 : 1));
    }
    // The value, from after the "=" to a comment or the end of the line.
    const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
    const std::string t = ed.buf.text(start, end - start);
    if (live == ~0ull) live_at = t.find('=') + 1;
    size_t v0 = t.find_first_not_of(" \t", live_at), v1 = t.size();
    if (v0 == std::string::npos) v0 = t.size();
    char quote = 0;
    for (size_t k = v0; k + 1 < t.size(); ++k) {
        if (quote) {
            if (t[k] == '\\') ++k;
            else if (t[k] == quote) quote = 0;
        } else if (t[k] == '"' || t[k] == '\'') {
            quote = t[k];
        } else if (t[k] == '-' && t[k + 1] == '-') {
            v1 = k;
            break;
        }
    }
    while (v1 > v0 && (t[v1 - 1] == ' ' || t[v1 - 1] == '\t')) --v1;
    show_place(line, v0);
    if (!cfg_.modal && v1 > v0) ed.move_to(start + v1, true);  // (selected: typing replaces it)
    dirty_ = true;
}

// The file of the document in front looked at as it is about to be written:
// one that changed on disk under its changes here is asked about first
// (over: it has been), one with none here is read again. Looked at now,
// whether the watcher heard of it or not: a file in a folder the tree has
// not read, one outside the project, the panel closed. (Not for a Save as,
// which asked about the file it writes over; another machine's is looked at
// there, by its saver.) sudo: "Save over it" goes on as root.
App::DiskLook App::disk_look(Doc& d, bool over, bool sudo) {
    if (over) return DiskLook::kGo;
    const std::string& path = file_of(d);
    if (!d.disk_moved && (d.hex || !is_remote(path)) && (!d.renamed_from || *d.renamed_from == path)) {
        if (const i64 now = d.hex ? fs_stamp(path) : file_stamp(path); now && now != d.disk_stamp) {
            d.disk_stamp = now;
            d.gone = false;
            if (!d.ed.modified()) {  // (nothing here to write: what is there now is read instead)
                if (d.hex) hex_reread(d);
                else reread(*pane_, d, nullptr);
                notify(base_name(path) + " changed on disk: read again (it had no changes here to save)", 1);
                return DiskLook::kRead;
            }
            disk_changed_under(d);
        }
    }
    if (!d.disk_moved) return DiskLook::kGo;
    save_ask(d.id, saving_all_, sudo);
    return DiskLook::kAsked;
}

bool App::save() {
    if (sharing().save(*pane_->doc)) return true;  // a shared file's copy: the host saves it (appshare.cpp)
    if (pane_->doc->dired) return dired().apply(*pane_->doc);  // (a folder's tab: what its edit asks, done)
    if (pane_->doc->pins_list) return pins_apply(*pane_->doc);  // (the pinned files' tab: its lines the pins)
    if (pane_->doc->macro) return macros().apply(*pane_->doc);  // (a macro's keys as text: the macro)
    if (pane_->doc->results && !pane_->doc->read_only) return results_save(*pane_->doc);  // a results tab edited in place: its lines to their files (appresults.cpp)
    if (pane_->doc->diagram)
        if (const Doc* text = find_doc(diagram_tabs().follows(*pane_->doc)); text && !text->ed.path.empty() && !text->read_only) return save_docs({text->id}), !text->ed.modified();  // (a file's diagram: the file)
    if (pane_->doc->read_only) return false;  // a diff is not a file
    if (!pane_->doc->given.empty()) {  // a script's document: the script saves it (appscriptdocs.cpp)
        const u64 id = pane_->doc->id;
        if (script_ && !script_write(false, id)) return false;  // (BufWritePre, and the "save" pipe)
        Doc* const d = find_doc(id);
        return d && script_docs().save(*d);
    }
    if (pane_->doc->hex) {  // a hex view: its rows as the file's bytes (apphex.cpp)
        Doc& d = *pane_->doc;
        if (const DiskLook look = disk_look(d, std::exchange(d.save_over, false)); look != DiskLook::kGo) return look == DiskLook::kRead;
        std::string err;
        if (!hex_save(d, &err)) return tell(SDL_MESSAGEBOX_ERROR, err.c_str()), false;
        dirty_ = true;
        return true;
    }
    if (pane_->doc->ed.path.empty()) {  // a new file: a name for it is asked for (appfind.cpp), and it is saved when there is one
        find_open(kFindSave);
        find_save_for(pane_->doc->id);
        return false;
    }
    if (is_mlapp_path(pane_->doc->ed.path) && !pane_->doc->app) {
        notify("Not saved: an App Designer app (.mlapp) is a package App Designer makes, not a text", 1);
        return false;
    }
    const u64 id = pane_->doc->id;
    // (Its file changed on disk under its changes here: asked about first, once.)
    const bool over = std::exchange(pane_->doc->save_over, false);
    if (const DiskLook look = disk_look(*pane_->doc, over); look != DiskLook::kGo) return look == DiskLook::kRead;
    // (A file made read-only on purpose: asked first, as Vim's E45 is; :w!
    // and "Save anyway" write it, keeping its mode. One this user cannot
    // write even so, in a folder it cannot write in either: saving fails,
    // and saving as root is offered, save_denied.)
    const unsigned force = std::exchange(pane_->doc->save_read_only, false) ? static_cast<unsigned>(SafeWrite::kForce) : 0u;
    if (const std::string full = full_path(pane_->doc->ed.path); !force && !is_remote(pane_->doc->ed.path) && file_read_only(full) && read_only_writable(full)) {
        save_ask_read_only(id);
        return false;
    }
    if (script_ && !script_write(false, id)) return false;  // (BufWritePre: a handler may change it first, or close it)
    // (The file asked for in front again, where what was waited for has
    // brought up another; false: it was closed.)
    auto in_front = [this, id] {
        if (find_doc(id) == pane_->doc) return pane_->doc != nullptr;
        size_t at = 0;
        Pane* where = nullptr;
        if (!find_doc(id, &where, &at)) return false;
        focus_pane(where);
        tab_show(at);
        return true;
    };
    if (!in_front()) return false;
    const bool designed = MatlabFeature::app_file(*pane_->doc);  // (an App Designer app: its code put back in its package)
    if (!autosaving_) {
        lsp().lsp_format_on_save();  // (lsp.format_on_save: its server formats it first)
        if (!in_front()) return false;  // (what else a server answered meanwhile was taken in: a definition gone to)
    }
    if (!autosaving_ && !designed && (!pane_->doc->nb || NotebookFeature::script(*pane_->doc))) editorconfig().on_save(*pane_->doc);  // (and its .editorconfig's trimming and last newline)
    git().patch_saving(*pane_->doc);  // (a patch file's headings, counted again)
    std::string err;
    // (Saved by itself, editor.autosave: no box over what is being typed.)
    auto say = [this](const std::string& why) {
        if (autosaving_) notify("Not saved by itself: " + why, 1);
        else tell(SDL_MESSAGEBOX_ERROR, why.c_str());
    };
    if (std::string bytes; designed && !matlab().app_bytes(*pane_->doc, &bytes, &err)) return say(err), false;
    if (is_remote(pane_->doc->ed.path)) {  // to another machine: written on a thread, and saved once it has been (appremote.cpp)
        // (Its local history, kept here from the text here: the text as read
        // from there, then this. One written over a text there that was
        // never read here: once it is written, with that text before it.)
        history().before_save(*pane_->doc, over);
        const bool known = !over && !pane_->doc->renamed_from;
        if (!autosaving_) (void)autosave_sent(*pane_->doc);  // (asked for: what comes of it is this save's)
        if (!remote().save(*pane_->doc, over, force != 0)) return false;
        if (known) history().saved(*pane_->doc, autosaving_);
        return true;
    }
    history().before_save(*pane_->doc, over);  // (the first save this session, or over what another program wrote: the text on disk kept first)
    // (A new file in a folder not made yet, :e newdir/x.py's: the folders made, and said.)
    if (const std::string dir = parent_of(full_path(pane_->doc->ed.path)); !dir.empty() && fs_kind(dir) == 0) {
        if (!fs_mkdirs(dir, &err)) return say("cannot make the folder " + dir + ": " + err), false;
        notify("Made the folder " + dir + " for it", 1);
    }
    const bool notebook = (pane_->doc->nb && !NotebookFeature::script(*pane_->doc)) || (is_notebook_path(pane_->doc->ed.path) && !pane_->doc->nb && notebooks().made_new(*pane_->doc));  // (a script run in a kernel: its text)
    const bool saved = notebook ? notebooks().save(*pane_->doc, &err, force)  // (a notebook: written as one)
                       : designed ? matlab().app_save(*pane_->doc, &err, force)
                       : MatlabFeature::live(*pane_->doc) ? matlab().mlx_save(*pane_->doc, &err, force)  // (a live script: its text back into it)
                       : pane_->doc->encoding ? encodings().write(*pane_->doc, &err, force)  // (in the encoding it was read in)
                       : pane_->doc->ed.save(&err, nullptr, force);
    if (!saved) {
        if (autosaving_ || !desktop().save_denied(*pane_->doc, over)) say(err);  // (no permission to: saving as root offered)
    } else if (lsp_->attached()) {
        lsp_->did_save();
    } else {
        lsp_pending_ = true;  // a new file has a name now: a server can have it
    }
    if (saved && pane_->doc->app && !designed) matlab().app_drop(*pane_->doc), pane_->doc->mlx = false;  // (an app's code saved as a .m: a text from here on)
    if (saved) lsp().lsp_saved_new(*pane_->doc);  // (one none took when it was opened, its folder not made yet: tried again)
    if (saved) {
        pane_->doc->disk_stamp = file_stamp(pane_->doc->ed.path);
        pane_->doc->disk_moved = pane_->doc->gone = false;
        watch_files();  // (a new file in its place: watched again)
    }
    if (cfg_.git) git_->refresh();  // git has something new to say about it
    if (saved) config_sync().look();
    const std::string path = pane_->doc->ed.path;
    if (saved) {
        if (path.ends_with(kRunConfigs) || path.ends_with(kSyncRules)) build_changed();  // (the run configurations, what builds send back: the Build tab reads them again)
        project_files_check(path);  // (a build file, a task file made or changed: the tabs that read them follow)
        script_saved(path);  // or one of the scripts (they run again)
        bookmarks().saved(path);  // (its bookmarks kept where they are now)
        assembly().asm_saved(path);     // (its assembly made again)
        messages().saved(path);         // (the messages read by it: read again)
        hdl().hdl_list_check(path);  // (a Verilog file list: checked again)
        matlab_checks().look(path);  // (a MATLAB file: checked again)
        bus_regs().agree_file(path, true);  // (a source, a header, a register map: the registers held against each other again)
        custom_insns().saved(path);  // (the custom instructions' description: its faults said, its header written again)
        kicad_probe().saved(path);    // (a board's drawing, a signal's way across it: read again)
        arch().saved(path);           // (a source, the architecture's rules: checked again)
        refactor_steps().saved(path);  // (what is left of the refactors' steps: counted again)
        board_sim().saved(path);      // (a board script: what is wrong in it said)
        devicetree().saved(path);     // (the devicetree it is a part of: read again)
        cubemx().saved(path);         // (a CubeMX project's text: its pins again)
        embedded().saved(path);       // (what a pin's name is from: the GPIO pins again)
        host_logic().saved(path);     // (the logic that runs here with its hardware on a board: built, and started again)
        sim_compare().saved(path);    // (what a simulator and the board are compared by)
        design_graphs().saved(path);  // (what the build reads, what the constraints cover: drawn again)
        lsp().lens_saved();        // (and what refers to what counted again)
        testing().saved(path);    // (the tests run again, when that is on)
        pdfs().tex_saved(path);     // (a LaTeX or Typst document built again, once it has been)
        specs().saved(path);        // (a specification read for errors again)
        cites().saved(path);        // (a .bib file: the citations of it follow)
        sim_runs().saved(path);     // (and the simulation, when that is on)
        notes().saved(path);        // (a note: read into the notes' index again)
        requirements().saved(path);  // (code, a test or a note: the requirements' report made again)
        kanban().changed();         // (a TODO, a task, a decision record: the project board read again)
        history().saved(*pane_->doc, autosaving_);  // (a version kept in its local history)
        if (!autosaving_) undo_keep(*pane_->doc);  // (and its undo history, for when it is opened again)
        if (script_) script_write(true, id);
    }
    dirty_ = true;
    return saved;
}

// Cmd+Shift+S: the file in front, under a name asked for in the box that
// finds things, which starts at the name it has (save_named() saves it).
void App::save_as() {
    const Doc& d = *pane_->doc;
    if (d.read_only || d.drawn_over()) return;  // (no text of its own to write)
    if (!is_remote(d.ed.path) && desktop().native_dialog(kFindSave)) return;  // (files.native_dialogs: the system's own dialog asks: appdesktop.cpp)
    save_as_box();
}

void App::save_as_box() {
    const Doc& d = *pane_->doc;
    find_open(kFindSave, tilde_path(d.ed.path));  // (shown as the box shows paths: ~ for the home folder)
    find_save_for(d.id);
}

// Cmd+Option+S: every file with changes that has a name, in every window (a
// new one is left alone: each would ask for its own). The tab in front of
// each split stays in front.
void App::save_all() {
    std::vector<u64> wanted;
    for (const Doc* d : open_docs())
        if (d->ed.modified() && has_file(*d) && !d->read_only) wanted.push_back(d->id);
    save_docs(wanted);
}

// A change made across files (a rename, Replace in files) changes an open
// file in its tab: saved with it, so that what is on disk agrees (a build
// straight after sees all of it), unless the tab had changes of its own
// before, which are not written for it.
std::string App::save_changed(const std::vector<u64>& clean, const std::vector<u64>& dirty) {
    save_docs(clean);
    std::vector<std::string> names;
    for (const u64 id : dirty)
        if (const Doc* d = find_doc(id)) names.push_back(d->ed.path.substr(d->ed.path.rfind('/') + 1));
    if (names.empty()) return {};
    std::string list;
    for (size_t i = 0; i < names.size(); ++i) list += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    return "; " + list + " changed, not saved (" + (names.size() == 1 ? "it has" : "they have") + " changes of " +
           (names.size() == 1 ? "its" : "their") + " own)";
}

// Each of those documents saved (by id), the tab in front of each split
// staying in front.
void App::save_docs(const std::vector<u64>& wanted) {
    if (wanted.empty()) return;
    // (One in another window than the one the key was pressed in.)
    if (scope_ && std::ranges::any_of(wanted, [&](u64 id) { return !find_doc(id) && std::ranges::any_of(open_docs(), [id](const Doc* d) { return d->id == id; }); })) scope_->end();
    std::vector<u64> fronts;
    for (const std::unique_ptr<Pane>& p : panes_) fronts.push_back(p->doc ? p->doc->id : 0);
    const u64 focused = pane_->doc->id;
    std::vector<u64> maximized;  // (a split over the others stays so, though one behind it is saved)
    for (const std::unique_ptr<Pane>& p : panes_)
        if (maximized_in(p->win) == p.get()) maximized.push_back(p->id);
    Pane* where = nullptr;
    size_t at = 0;
    // (By id, not by place: a script's handler may close a tab or open one
    // while a file is saved. Files changed on disk are asked about in turn.)
    saving_all_ = true;
    for (const u64 id : wanted)
        if (find_doc(id, &where, &at)) {
            focus_pane(where);
            tab_show(at);
            save();
        }
    saving_all_ = false;
    for (const u64 id : fronts)
        if (find_doc(id, &where, &at)) {
            focus_pane(where);
            tab_show(at);
        }
    if (find_doc(focused, &where, &at)) {
        focus_pane(where);
        tab_show(at);
    }
    for (const std::unique_ptr<Pane>& p : panes_)
        if (std::ranges::find(maximized, p->id) != maximized.end() && p.get() == pane_) split_maximize(1);
}

// Quitting: programs the agents there keep working (a build, a profiling
// run, a cell, a program in front of a terminal's shell) are kept running
// or ended, as asked. (Those not working end anyway, and an agent with
// nothing working ends with blit.)
bool App::remote_quit_jobs() {
    std::vector<std::pair<std::string, int>> jobs;
    int total = 0;
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (const int n = r->working(); n > 0) jobs.emplace_back(r->host(), n), total += n;
    remote().keep_working(false);
    if (!total) return true;
    std::string what;
    for (size_t i = 0; i < jobs.size(); ++i) {
        const auto& [host, n] = jobs[i];
        what += i == 0 ? "" : i + 1 == jobs.size() ? " and " : ", ";
        what += i == 0 ? std::to_string(n) + (n == 1 ? " job is" : " jobs are") + " running on " + hop_label(host) : std::to_string(n) + " on " + hop_label(host);
    }
    what += total == 1 ? ": keep it running, or end it?" : ": keep them running, or end them?";
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Keep Running"},
        {0, 2, total == 1 ? "End It" : "End Them"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    SDL_MessageBoxData box{};
    box.flags = SDL_MESSAGEBOX_WARNING;
    box.window = win_;
    box.title = "blit";
    box.message = what.c_str();
    box.numbuttons = 3;
    box.buttons = buttons;
    int hit = 0;
#if BLIT_DEV
    if (!win_) hit = answer_keep_ ? 1 : 2, asked_ = what;  // scripted runs have nobody to ask (the tests read what was asked)
    else
#endif
    SDL_ShowMessageBox(&box, &hit);
    if (hit == 0) return false;
    remote().keep_working(hit == 1);
    return true;
}

bool App::remote_busy() const { return feature_busy("remote") || !host_runs_.empty() || feature_busy("dired") || feature_busy("refactor") || feature_busy("signatures"); }

void App::copy_thread(std::function<void(std::stop_token)> work) {
    std::erase_if(copy_threads_, [](const CopyThread& c) { return c.ended->load(); });  // (each at its end: joined at once)
    auto ended = std::make_shared<std::atomic<bool>>(false);
    copy_threads_.push_back({ended, jthread_start([ended, work = std::move(work)](std::stop_token stop) {
                                 work(stop);
                                 ended->store(true);
                             })});
}

void App::copy_threads_end() {
    for (CopyThread& c : copy_threads_) c.thread.request_stop();
    copy_threads_.clear();  // (each joined: a copy stops between its parts, a folder's listing as it ends)
}

// A program as the list of running jobs names it: its name and what it is
// asked to do ("git fetch"), none of its options, which may hold a secret.
std::string App::program_words(const std::vector<std::string>& argv) {
    if (argv.empty()) return {};
    std::string out(path_base(argv[0]));
    if (argv.size() > 1 && !argv[1].starts_with('-') && argv[1].find("://") == std::string::npos) out += " " + fit_text(std::string(path_base(argv[1])), 40);
    return out;
}

void App::host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done, bool whole) {
    if (host.empty() && !whole) return script_run(std::move(argv), std::move(cwd), std::move(done));
    if (!argv.empty() && argv[0] == "git" && !cwd.empty()) {  // (in a folder not trusted: git.hpp)
        const std::vector<std::string> guard = git_guard("git", remote_prefix(host) + cwd);
        argv.insert(argv.begin() + 1, guard.begin(), guard.end());
    }
    EngineSpec spec;
    spec.host = host;
    spec.argv = std::move(argv);
    spec.cwd = std::move(cwd);
    auto out = std::make_shared<std::string>(), err = std::make_shared<std::string>();
    auto self = std::make_shared<std::shared_ptr<Engine>>();
    const u64 job = running_jobs().work(program_words(spec.argv) + (host.empty() ? "" : " on " + host), {"programs", "remote"}, [run = std::weak_ptr(self)] {
        if (const auto r = run.lock(); r && *r) (*r)->cancel();
    });
    *self = Engine::run(
        std::move(spec), [out, err](std::string_view line, Engine::Stream st) { (st == Engine::kErr ? *err : *out).append(line).push_back('\n'); },
        // (Through the handle: it holds itself, and may end once the App has gone.)
        [this, handle = main_.handle(), out, err, done = carry_asked(std::move(done)), self, job](const EngineExit& x) {
            const int code = x.started ? x.code : -1;
            if (code < 0 && !x.error.empty()) err->append(x.error);
            handle.post([this, code, out, err, done, self, job] {
                std::erase(host_runs_, *self);
                self->reset();  // (it held itself, through this)
                running_jobs().work_over(job, [&] { done(code, *out, *err); });
            });
        });
    host_runs_.push_back(*self);
}

// The tab in front, which has no file of its own, saved on the way to
// closing it or quitting. True: it is saved (the pinned files, a macro's
// keys, a folder nothing changed in). Else it is being named (naming_file),
// its folder is being changed (`then` runs once that is done), or it would
// not save.
bool App::save_unnamed(std::function<void()> then) {
    const u64 id = pane_->doc->id;
    if (!dired().applying(*pane_->doc)) save();
    const Doc* d = find_doc(id);
    if (!d || !d->ed.modified()) return true;
    if (dired().applying(*d)) dired().when_applied(*d, std::move(then));
    return false;
}

// (Files being saved to another machine, and changed by nothing else, are
// not asked about: quitting waits for them, in a box that says so.)
void App::request_quit() {
    if (scope_) scope_->end();  // (every window's files, not only those of the one the key was pressed in)
    if (!remote_quit_jobs() || finding().hold_quit()) return;
    scratchpad().save();  // (typed in a moment ago: not asked about)
    size_t unsaved = 0, unnamed = 0;
    std::vector<std::string> names;  // of the files with changes, in the order of their tabs
    Pane* first_pane = nullptr;
    size_t first = 0;
    auto unsaved_doc = [&](const Doc& d) { return d.ed.modified() && !remote().saving_all(d) && !script_docs().saving_all(d) && !scratch().kept(d) && !d.for_git() && !sharing().owned(d); };  // (a scratch tab is kept, a rebase's to-do or a hunk not saved: nothing to ask)
    for (size_t k = panes_.size(); k-- > 0;)
        for (size_t i = panes_[k]->docs.size(); i-- > 0;)
            if (unsaved_doc(*panes_[k]->docs[i])) ++unsaved, first_pane = panes_[k].get(), first = i;
    // Programs still running in terminals end with blit: the question counts them.
    const size_t busy = terms().busy_count();
    const std::string running = busy == 1 ? "1 program is still running in a terminal."
                                          : std::to_string(busy) + " programs are still running in terminals.";
    if (!unsaved) {
        if (busy && !confirm(running + (busy == 1 ? " Quit and end it?" : " Quit and end them?"), "Quit")) return;
        if (remote().hold_quit(true) || script_docs().hold_quit(true)) return;
        running_ = false;
        return;
    }
    for (Doc* d : open_docs()) {
            if (!unsaved_doc(*d)) continue;
            if (!has_file(*d) && d->title.empty()) {
                ++unnamed;
                continue;
            }
            names.push_back(asked_name(*d));
        }
    focus_pane(first_pane);
    tab_show(first);  // what the question is about
    // The question names the files, as closing a tab does ("a.txt, b.cpp
    // and 3 more files"); new files are counted.
    constexpr size_t kNamed = 3;
    std::vector<std::string> parts(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(std::min(names.size(), kNamed)));
    if (names.size() > kNamed) parts.push_back(std::to_string(names.size() - kNamed) + " more file" + (names.size() - kNamed == 1 ? "" : "s"));
    if (unnamed) parts.push_back(unnamed == 1 ? std::string("a new file") : std::to_string(unnamed) + " new files");
    std::string list;
    for (size_t i = 0; i < parts.size(); ++i) list += (i == 0 ? "" : i + 1 == parts.size() ? " and " : ", ") + parts[i];
    const std::string what = "Save the changes to " + list + " before quitting?" + (busy ? " " + running : "");
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, unsaved == 1 ? "Save" : "Save All"},
        {0, 2, "Don't Save"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    SDL_MessageBoxData box{};
    box.flags = SDL_MESSAGEBOX_WARNING;
    box.window = win_;
    box.title = "blit";
    box.message = what.c_str();
    box.numbuttons = 3;
    box.buttons = buttons;
    int hit = 0;
#if BLIT_DEV
    if (!win_) hit = answer_save_ ? 1 : 2, asked_ = what;  // scripted runs have nobody to ask (the tests read what was asked)
    else
#endif
    SDL_ShowMessageBox(&box, &hit);
    if (hit == 2) {
        if (remote().hold_quit(false)) return;  // (saves already under way are still waited for)
        if (script_docs().hold_quit(false)) return void(quit_discard_ = true);
        quit_discard_ = true;  // (no snapshot of what was not saved)
        running_ = false;
    } else if (hit == 1) {
        // Files with names are saved here and now (one on another machine
        // has its save started). One without a name needs the save dialog,
        // which answers later: quitting carries on from there (see the
        // handling of user event 1). One changed on disk asks first (the
        // next such waits its turn), and quitting goes on once each has
        // been answered (save_ask).
        quit_after_ask_ = false;
        for (size_t k = 0; k < panes_.size(); ++k)
            for (size_t i = 0; i < panes_[k]->docs.size(); ++i) {
                if (!unsaved_doc(*panes_[k]->docs[i]) || !has_file(*panes_[k]->docs[i])) continue;
                focus_pane(panes_[k].get());
                tab_show(i);
                saving_all_ = quit_after_ask_;
                const bool saved = save();
                saving_all_ = false;
                if (!saved && pane_->doc->disk_moved && pane_->doc->ed.modified()) {
                    quit_after_ask_ = true;
                    continue;
                }
                if (pane_->doc->ed.modified() && !remote().saving(pane_->doc->id) && !script_docs().saving(pane_->doc->id)) {  // it would not save: stay
                    quit_after_ask_ = false;
                    return;
                }
            }
        if (quit_after_ask_) return;
        for (size_t k = 0; k < panes_.size(); ++k)
            for (size_t i = 0; i < panes_[k]->docs.size(); ++i) {
                const u64 id = panes_[k]->docs[i]->id;
                if (!unsaved_doc(*panes_[k]->docs[i]) || remote().saving(id) || script_docs().saving(id)) continue;
                focus_pane(panes_[k].get());
                tab_show(i);
                if (save_unnamed([this] { request_quit(); })) continue;
                quit_after_save_ = naming_file();
                return;
            }
        if (remote().hold_quit(true) || script_docs().hold_quit(true)) return;  // (once they are written, what is still not saved is asked about again)
        running_ = false;
    }
}

// The window's title: the file in front and the project folder
// ("render.cpp — blit (~/Dev/blit)"), with a dot first while the file has
// unsaved changes. The folder is the side panel's, or before it has one,
// the one it would open at for the file. Set only when it changes: a frame
// that changes nothing compares a flag and two strings.
void App::update_title() {
    if (!win_) return;
    // (The first window's own file in front, when the keyboard is in another window's split.)
    WindowScope first(*this, pane_ && pane_->win != 0 ? 0 : -1);
    const std::string& shown = pane_->doc->title.empty() ? pane_->doc->ed.path : pane_->doc->title;
    const std::string* root = panel_root();
    if (pane_->doc->ed.modified() == title_modified_ && shown == title_path_ && (root ? *root : std::string_view()) == title_root_) return;
    std::string title = window_title();
#if defined(__APPLE__)
    // A Mac shows unsaved changes as the dot in the close button, and the
    // file in the title's menu (Cmd-click), not as a "●" in the title.
    if (title.starts_with("\xE2\x97\x8F ")) title.erase(0, 4);
    if (void* w = SDL_GetPointerProperty(SDL_GetWindowProperties(win_), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr)) {
        const std::string& path = pane_->doc->ed.path;
        blit_mac_window_edited(w, title_modified_, !is_remote(path) && path.starts_with('/') ? path.c_str() : "");
    }
#endif
    SDL_SetWindowTitle(win_, title.c_str());
}

std::string App::window_title() {
    const std::string& shown = pane_->doc->title.empty() ? pane_->doc->ed.path : pane_->doc->title;
    const std::string* root = panel_root();
    if (shown != title_path_ && !root) title_base_ = !pane_->doc->ed.path.empty() && pane_->doc->title.empty() ? default_workdir() : std::string();  // (looks at the disk: once a file)
    title_modified_ = pane_->doc->ed.modified();
    title_path_ = shown;
    title_root_ = root ? *root : std::string();
    std::string folder = root ? *root : title_base_;
    folder = tilde_path(folder);
    const size_t cut = shown.find_last_of("/\\");
    const std::string name = shown.empty() ? std::string(start_shown() ? "" : "untitled") : shown.substr(cut == std::string::npos ? 0 : cut + 1);
    return (title_modified_ ? "\xE2\x97\x8F " : "") + (name.empty() ? "" : name + " \xE2\x80\x94 ") + (opt_.notes ? "Notes" : "blit") + (folder.empty() ? "" : " (" + folder + ")");
}

// ---------------------------------------------------------------- jumps

// One list of the places jumps started from, across files: Go to file,
// Search in files and its F4, a problem, a definition, and Vim's own long
// moves (G, a search, a mark, %) all go into it. Ctrl+- walks back through
// it and Ctrl+Shift+- forward again (Alt+Left and Alt+Right elsewhere), as
// do Vim's Ctrl-O and Ctrl-I, with or without a language server. As in
// Vim, a line is in the list once, and setting out back from the end
// first notes where the cursor is, for forward to come back to.
struct App::Jumps {
    struct Place {
        std::string path;  // the file; empty: a new one, known by its document
        u64 doc = 0;
        u64 line = 0, col = 0;  // (a byte in the line: a place survives the lines around it being edited better than an offset)
    };
    std::vector<Place> list;
    size_t at = 0;         // the place walked back to; list.size() while not walking
    bool going = false;    // the cursor is being put at one of them: no jump of its own
};

void App::jumps_create() {
    jumps_ = std::make_shared<Jumps>();
    vim_->on_jump = [this](u64 off) { jump_note(*pane_->doc, off); };  // (Vim's long moves; Ctrl-O and Ctrl-I come back as requests)
}

void App::jump_record() { jump_note(*pane_->doc, pane_->doc->ed.cursor()); }

bool App::jump_note(const Doc& d, u64 off) {
    if (!jumps_ || jumps_->going) return false;
    if (!d.restorable()) return false;  // (no text to come back to)
    Jumps& j = *jumps_;
    const Buffer& b = d.ed.buf;
    Jumps::Place p;
    p.path = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    p.doc = d.id;
    p.line = b.line_of(std::min(off, b.size()));
    p.col = std::min(off, b.size()) - b.line_start(p.line);
    std::erase_if(j.list, [&](const Jumps::Place& q) { return q.line == p.line && (p.path.empty() ? q.path.empty() && q.doc == p.doc : q.path == p.path); });
    j.list.push_back(std::move(p));
    if (j.list.size() > 100) j.list.erase(j.list.begin());
    j.at = j.list.size();
    return true;
}

// The cursor to place i: its file brought to the front (opened again if it
// was closed), at its line. False if the file is gone.
bool App::jump_go(size_t i) {
    Jumps& j = *jumps_;
    const Jumps::Place p = j.list[i];
    j.going = true;
    struct Done {
        Jumps& j;
        ~Done() { j.going = false; }
    } done{j};
    Pane* where = nullptr;
    size_t index = 0;
    if (!p.path.empty()) {
        if (!find_open(p.path, &where, &index)) {
            if (!is_remote(p.path) && !SDL_GetPathInfo(p.path.c_str(), nullptr)) return false;  // (opening it would make a new, empty one)
            if (!open_path(p.path.c_str())) return false;
        } else {
            focus_pane(where);
            tab_show(index);
        }
    } else {
        if (!find_doc(p.doc, &where, &index)) return false;
        focus_pane(where);
        tab_show(index);
    }
    panel_focus(false);
    Doc& d = *pane_->doc;
    if (d.loading) {  // (on its way from another machine: there when it comes)
        d.goto_line = p.line;
        d.goto_col = static_cast<u32>(std::min<u64>(p.col, ~0u));
        d.goto_utf16 = false;
        return true;
    }
    Editor& ed = d.ed;
    const u64 line = std::min<u64>(p.line, ed.buf.line_count() - 1), start = ed.buf.line_start(line);
    ed.move_to(std::min(start + p.col, ed.line_end(line)), false);
    vim_mouse();  // (Vim takes the cursor's new place as it would a click's)
    scroll_to_cursor(true);
    jump_landed();
    dirty_ = true;
    return true;
}

void App::jump_walk(i64 by) {
    if (!jumps_ || by == 0) return;
    Jumps& j = *jumps_;
    if (j.at >= j.list.size()) {
        if (by > 0) return;  // (not walking back: there is nothing ahead)
        // Setting out: here is where forward comes back to (if here is a place).
        if (jump_note(*pane_->doc, pane_->doc->ed.cursor())) j.at = j.list.size() - 1;
    }
    if (j.list.empty()) return;
    const i64 n = static_cast<i64>(j.list.size());
    i64 to = std::clamp<i64>(static_cast<i64>(j.at) + by, 0, n - 1);
    if (to == static_cast<i64>(j.at)) return;
    // A place whose file has gone is passed over, and goes from the list.
    while (to >= 0 && to < static_cast<i64>(j.list.size()) && to != static_cast<i64>(j.at)) {
        if (jump_go(static_cast<size_t>(to))) {
            j.at = static_cast<size_t>(to);
            return;
        }
        j.list.erase(j.list.begin() + to);
        if (to < static_cast<i64>(j.at)) --j.at;
        if (by < 0) --to;
    }
}

// The places, oldest first, as "jump", the line, the byte in it, the file
// (a new file's, known only by its document, are left out).
std::string App::jumps_text() const {
    std::string out;
    if (!jumps_) return out;
    for (const Jumps::Place& p : jumps_->list)
        if (!p.path.empty() && p.path.find('\n') == std::string::npos) out += "jump\t" + std::to_string(p.line) + "\t" + std::to_string(p.col) + "\t" + p.path + "\n";
    return out;
}

void App::jumps_take(std::string_view text) {
    if (!jumps_) return;
    Jumps& j = *jumps_;
    j.list.clear();
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (!line.starts_with("jump\t")) continue;
        line.remove_prefix(5);
        Jumps::Place p;
        const size_t a = line.find('\t'), b = a == std::string_view::npos ? a : line.find('\t', a + 1);
        if (b == std::string_view::npos || b + 1 >= line.size()) continue;
        p.line = std::strtoull(std::string(line.substr(0, a)).c_str(), nullptr, 10);
        p.col = std::strtoull(std::string(line.substr(a + 1, b - a - 1)).c_str(), nullptr, 10);
        p.path = line.substr(b + 1);
        j.list.push_back(std::move(p));
        if (j.list.size() > 100) j.list.erase(j.list.begin());
    }
    j.at = j.list.size();
}

// :jumps: the places, the one walked back to marked ">", each with its line's text where its file is open.
std::vector<std::string> App::jump_lines() const {
    std::vector<std::string> out{" jump line  col file/text"};
    if (!jumps_) return out;
    const Jumps& j = *jumps_;
    for (size_t i = 0; i < j.list.size(); ++i) {
        const Jumps::Place& p = j.list[i];
        const size_t away = j.at >= j.list.size() ? j.list.size() - i : (i > j.at ? i - j.at : j.at - i);
        std::string what = p.path.empty() ? std::string("untitled") : p.path;
        for (const std::unique_ptr<Pane>& pane : panes_)
            for (const std::shared_ptr<Doc>& d : pane->docs)
                if (d->id == p.doc && p.line < d->ed.buf.line_count()) {
                    const u64 s0 = d->ed.buf.line_start(p.line);
                    if (d.get() == pane_->doc) what = d->ed.buf.text(s0, std::min<u64>(d->ed.line_end(p.line) - s0, 200));
                }
        char head[48];
        std::snprintf(head, sizeof head, "%s%4zu %5llu %4llu ", i == j.at ? ">" : " ", away, static_cast<unsigned long long>(p.line + 1), static_cast<unsigned long long>(p.col));
        out.push_back(head + what);
    }
    if (j.at >= j.list.size()) out.push_back(">");
    return out;
}

// (Two numbers at every key: the lines are looked up only when the cursor has moved.)
App::JumpFrom App::jump_from() const { return {pane_->doc->id, pane_->doc->ed.cursor()}; }

void App::jump_if_moved(const JumpFrom& from) {
    const Editor& ed = pane_->doc->ed;
    if (pane_->doc->id == from.doc && (ed.cursor() == from.off || ed.buf.line_of(ed.cursor()) == ed.buf.line_of(std::min(from.off, ed.buf.size())))) return;
    if (const Doc* d = find_doc(from.doc)) jump_note(*d, from.off);
}

// Ctrl+- and Ctrl+Shift+- (by where the key is: with Shift a Mac reports
// "_"), or Alt+Left and Alt+Right where Ctrl is the shortcut key.
bool App::jump_key(const SDL_KeyboardEvent& k) {
    const bool ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT, gui = k.mod & SDL_KMOD_GUI;
    if (kMac) {
        const bool minus = k.scancode == SDL_SCANCODE_MINUS || k.key == SDLK_MINUS || k.key == SDLK_UNDERSCORE;
        if (!minus || !ctrl || alt || gui) return false;
        jump_walk(shift ? 1 : -1);
        return true;
    }
    if (!alt || ctrl || gui || shift || (k.key != SDLK_LEFT && k.key != SDLK_RIGHT)) return false;
    jump_walk(k.key == SDLK_LEFT ? -1 : 1);
    return true;
}

// The list, for the tests: each place as file:line, ">" before the one walked back to.
std::string App::jump_dump() const {
    if (!jumps_) return "no jumps";
    std::string out;
    for (size_t i = 0; i < jumps_->list.size(); ++i) {
        const Jumps::Place& p = jumps_->list[i];
        const size_t slash = p.path.rfind('/');
        out += (out.empty() ? "" : " ") + std::string(i == jumps_->at ? ">" : "") + (p.path.empty() ? "untitled" : p.path.substr(slash + 1)) + ":" + std::to_string(p.line + 1);
    }
    return (out.empty() ? std::string("none") : out) + (jumps_->at >= jumps_->list.size() ? " >" : "");
}

// ---------------------------------------------------------------- view

double App::max_scroll_y() const {
    const double ch = text_ch();
    const double content = static_cast<double>(view_line_count()) * ch;
    return content <= view_h() ? 0 : std::max(0.0, content - 3 * ch);
}

// How far right the view may go: until the end of the widest line is a few
// cells inside the right edge (and always far enough to show the cursor).
// The widest line is measured the first time the view is scrolled sideways
// by hand; until then there is no limit to give.
double App::max_scroll_x() const {
    if (wrap_on()) return 0;  // (lines wrapped: nothing goes past the right edge)
    const Doc& d = *pane_->doc;
    if (d.widest_rev == ~0ull) return 1e300;
    const double cw = text_cw(), view_w = pane_->x1 - pane_->text_x - pad_x_ - minimap_px(*pane_);  // (not under the minimap)
    return std::max(0.0, static_cast<double>(std::max<u64>(d.widest_cols, pane_->cur_col)) * cw + 4 * cw - view_w);
}

// Finds the widest line of the document in front, unless that is known for
// the text as it is now. A small file is measured here (30 microseconds for
// 100 KB of code); a bigger one on a thread of its own (20 ms for 100 MB),
// and until that reports back the old answer stands.
void App::measure_widest() {
    Doc& d = *pane_->doc;
    if (d.measured) take_measured();  // an answer that is in, whose wake-up has not come round yet
    const u64 rev = d.ed.revision();
    const u32 tab = d.ed.tab_width;
    if (d.widest_rev == rev && d.widest_tab == tab) return;
    if (d.measurer.joinable()) {
        if (d.measuring_rev == rev && d.measuring_tab == tab && !d.measured) return;  // at it already
        d.measurer = {};
        d.measured = false;
    }
    std::vector<Piece> pieces;
    d.ed.buf.snapshot(&pieces);
    constexpr u64 kMeasureHere = 256u << 10;
    if (d.ed.buf.size() <= kMeasureHere) {
        d.widest_cols = Editor::widest_columns(pieces, tab);
        d.widest_rev = rev;
        d.widest_tab = tab;
        return;
    }
    d.measuring_rev = rev;
    d.measuring_tab = tab;
    Doc* doc = &d;  // documents do not move while they are open
    d.measurer = jthread_start([doc, tab, pieces = std::move(pieces), held = d.ed.piece_readers.hold()](std::stop_token stop) {
        thread_soon(Soon::kBackground);
        const u64 cols = Editor::widest_columns(pieces, tab, stop);
        if (stop.stop_requested()) return;
        doc->measured_cols = cols;
        doc->measured = true;
        post_wake(Wake::kWidest);
    });
}

// Takes in what a measuring thread has found.
void App::take_measured() {
    for (const std::unique_ptr<Pane>& p : panes_)
      for (const std::shared_ptr<Doc>& d : p->docs) {
        if (!d->measured) continue;
        d->measurer = {};
        d->measured = false;
        d->widest_cols = d->measured_cols;
        d->widest_rev = d->measuring_rev;
        d->widest_tab = d->measuring_tab;
        dirty_ = true;
    }
}

// Columns per level of indentation in the document in front, for the indent
// lines: the setting, or a guess from the text. The guess is made when a
// file is first shown; a short file is looked at again when it gains or
// loses lines (it may have started empty), a long one is not. (Not at every
// key: typing along a line seldom changes the answer.)
u32 App::indent_step() {
    Doc& d = *pane_->doc;
    if (!d.ec_read) editorconfig().load(d);  // (its .editorconfig's, over the setting and the guess)
    if (d.indent_chosen) return d.indent_step ? d.indent_step : std::max<u32>(1, d.ed.tab_width);  // (this file's, from the status bar, over the setting)
    if (cfg_.indent_width && !d.indent_width) return cfg_.indent_width;
    const u64 lines = d.ed.buf.line_count();
    if (d.indent_rev == ~0ull || (lines <= 256 && lines != d.indent_lines)) {
        d.indent_rev = d.ed.revision();
        d.indent_lines = lines;
        bool known = false;
        d.indent_step = d.ed.guess_indent(&d.indent_tabs, &known);
        if (d.indent_tabs) d.indent_step = 0;  // (indented with tabs: a level is a tab, however wide tabs are made later)
        // (Nothing indented yet: four spaces, as an untitled file has, but
        // tabs where the language wants them, a Makefile's or Go's.)
        if (const std::string lang = file_language(); !known) d.indent_tabs = lang == "make" || lang == "go", d.indent_step = d.indent_tabs ? 0 : 4;
        if (d.indent_width && !d.indent_tabs) d.indent_step = d.indent_width;  // (.editorconfig says how wide, the text whether it is of tabs or spaces)
    }
    return d.indent_step ? d.indent_step : std::max<u32>(1, d.ed.tab_width);
}

// Keeps the view, and where it is headed, inside the text (it never goes
// past an end), and sets it on its way there if it is not there yet.
void App::clamp_scroll() {
    const double my = max_scroll_y(), mx = max_scroll_x();
    pane_->target_y = std::clamp(pane_->target_y, 0.0, my);
    pane_->target_x = std::clamp(pane_->target_x, 0.0, mx);
    pane_->scroll_y = std::clamp(pane_->scroll_y, 0.0, my);
    pane_->scroll_x = std::clamp(pane_->scroll_x, 0.0, mx);
    if ((pane_->scroll_x != pane_->target_x || pane_->scroll_y != pane_->target_y) && !animating_) {
        animating_ = true;
    }
}

// Eases the scroll position toward its target. Returns true while moving.
bool App::step_scroll(double dt) {
    bool moving = false;
    auto ease = [&](double& pos, double target) {
        const double d = target - pos;
        if (d == 0) return;
        const double tau = motion_reduced() ? 0.0 : cfg_.scroll_ease_ms * 1e-3;  // (look.reduce_motion: it jumps)
        const double k = tau > 0 ? 1.0 - std::exp(-dt / tau) : 1.0;
        if (std::fabs(d) < 0.5) {
            pos = target;
        } else {
            pos += d * k;
            moving = true;
        }
        dirty_ = true;
    };
    for_each_pane([&] {
        ease(pane_->scroll_x, pane_->target_x);
        ease(pane_->scroll_y, pane_->target_y);
    });
    animating_ = moving;
    return moving;
}

void App::refresh_cursor_cache() {
    Pane& p = *pane_;
    live_sync(p);  // (a note shown live: the cursor's line as it is written)
    const Editor& ed = p.doc->ed;
    // What is selected: Visual mode's selection if that is on in this
    // document, else the editor's own (a drag of the mouse, Shift and arrows).
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    const bool visual = vim_selection(&lo, &hi);
    const u64 anchor = visual ? (lo * 0x9E3779B97F4A7C15ull) ^ hi : ed.anchor();
    const u64 folds = p.doc->folds.generation();
    if (p.cache_rev == ed.revision() && p.cache_cursor == ed.cursor() && p.cache_anchor == anchor && p.cache_visual == visual && p.cache_folds == folds) return;
    p.cache_folds = folds;
    p.cache_rev = ed.revision();
    p.cache_cursor = ed.cursor();
    p.cache_anchor = anchor;
    p.cache_visual = visual;
    const Buffer& b = ed.buf;
    p.cur_line = b.line_of(ed.cursor());
    p.cur_col = ed.col_between(b.line_start(p.cur_line), ed.cursor());
    shown_at(p, p.cur_line, p.cur_col, &p.cur_row, &p.cur_x);
    p.has_sel = visual || ed.has_selection();
    if (p.has_sel) {
        p.sel_line0 = b.line_of(lo);
        p.sel_col0 = ed.col_between(b.line_start(p.sel_line0), lo);
        p.sel_line1 = b.line_of(hi);
        p.sel_col1 = ed.col_between(b.line_start(p.sel_line1), hi);
    }
}

void App::scroll_to_cursor(bool jump) {
    refresh_cursor_cache();
    const double cw = text_cw(), ch = text_ch(), vh = view_h();
    const double y0 = static_cast<double>(pane_->cur_row) * ch;
    // A jump's place out of view (a search's match, a definition) is put a
    // third of the way down, with what follows it in view, rather than at
    // the edge it came in at. Otherwise the view moves only as far as it
    // must, keeping editor.scrolloff rows round the cursor.
    const double rows = std::max(1.0, std::floor(vh / ch));
    const double off = std::min<double>(cfg_.scrolloff, std::floor((rows - 1) / 2)) * ch;
    // (A jump's place at the very edge counts as out of view too: a stop on
    // the last row, with nothing after it to read.)
    const double edge = jump ? std::min(3.0, std::floor(rows / 4)) * ch : 0.0;
    if (jump && (y0 < pane_->target_y + (pane_->target_y > 0 ? edge : 0.0) || y0 + ch > pane_->target_y + vh - edge)) {
        const double content = static_cast<double>(view_line_count()) * ch;  // (and not past the text's end: after G the last line is at the bottom)
        pane_->target_y = std::max(0.0, std::min(y0 - std::floor(rows / 3) * ch, content - vh));
    } else if (y0 - off < pane_->target_y) {
        pane_->target_y = y0 - off;
    } else if (y0 + ch + off > pane_->target_y + vh) {
        pane_->target_y = y0 + ch + off - vh;
    }
    // (Not under the lines pinned over the view, sticky scroll's: the place
    // where the debugger stopped, a jump's, kept below them with the margin.
    // Their count depends on where the view is: a few turns to settle.)
    for (int turn = 0; turn < 4 && pane_->target_y > 0; ++turn) {
        const double pinned = static_cast<double>(sticky_rows(pane_->target_y)) * ch;
        if (!pinned || y0 - off >= pane_->target_y + pinned) break;
        pane_->target_y = std::max(0.0, y0 - off - pinned);
    }
    const double x = pane_->cur_x * cw, margin = 4 * cw, view_w = pane_->x1 - pane_->text_x - pad_x_ - minimap_px(*pane_);  // (the minimap is over the text's right end)
    if (x - margin < pane_->target_x) {
        pane_->target_x = std::max(0.0, x - margin);
    } else if (x + margin > pane_->target_x + view_w) {
        pane_->target_x = x + margin - view_w;
    }
    pane_->target_y = std::clamp(pane_->target_y, 0.0, std::max(max_scroll_y(), y0));
    // A long jump starts close to its target so the ease stays short.
    if (std::fabs(pane_->target_y - pane_->scroll_y) > 2.0 * vh)
        pane_->scroll_y = std::max(0.0, pane_->target_y + (pane_->scroll_y < pane_->target_y ? -vh : vh));
    if (std::fabs(pane_->target_x - pane_->scroll_x) > 2.0 * view_w)
        pane_->scroll_x = std::max(0.0, pane_->target_x + (pane_->scroll_x < pane_->target_x ? -view_w : view_w));
    if (pane_->scroll_x != pane_->target_x || pane_->scroll_y != pane_->target_y) {
        animating_ = true;
    }
    dirty_ = true;
}

u64 App::offset_at_point(float x, float y) const {
    u64 line = 0;
    u32 col = 0;
    point_line_col(x, y, &line, &col);
    return pane_->doc->ed.off_at(line, col);
}

// The line and the display column under a point (past a line's end: the
// column there would be).
void App::point_line_col(float x, float y, u64* line_out, u32* col_out) const {
    const int cw = text_cw(), ch = text_ch();
    const i64 doc_y = std::llround(pane_->scroll_y) + static_cast<i64>(y * density_) - pane_->text_y;
    const u64 last = pane_->doc->ed.buf.line_count() - 1;
    const u64 row = doc_y <= 0 ? 0 : static_cast<u64>(doc_y) / static_cast<u64>(ch);
    const u64 line = doc_y <= 0 ? 0 : std::min<u64>(last, line_of_row(row));
    const double tx = x * density_ - pane_->text_x + static_cast<double>(std::llround(pane_->scroll_x)) - pad_x_;
    u32 col = tx <= 0 ? 0 : static_cast<u32>(tx / cw + 0.5);
    if (const Wrap* w = wrap_on(); w && w->look() && doc_y > 0 && note_live().point(pane_->id, *w, row, tx / cw, true, line_out, col_out)) return;
    if (const Wrap* w = wrap_on(); w && row < w->rows()) {  // (a wrapped line's row: from where it starts, and not past its end)
        const u32 start = w->start_col(row), end = w->end_col(row);
        col += start;
        if (end != ~0u && col >= end) col = end > start ? end - 1 : start;
    }
    *line_out = line;
    *col_out = col;
}

// Lays out a frame: where each split is, then each split's text, tab bar
// and line numbers, then what lies over them.
void App::layout(int w, int h, FrameDesc& fd) {
    px_w_ = w;
    px_h_ = h;
    // (Another window, appwindows.cpp: its splits alone, without the first
    // window's side panel, toolbar, strips and status bar; and what
    // follows the cursor, only where the keyboard is.)
    const bool first = chrome_here(), keys = !keys_;
    const perf::Scope layout_time(perf::kLayout);
    studio().studio_begin(w, h, fd);  // (the frame's painter, for this frame: appstudio.cpp)
    if (first) {
        lab_follow();   // (the project's targets, looked for again when the folder changes: apptargets.cpp)
        events_tick();  // (a build that failed, the debugger stopping: the tool windows brought forward)
    }
    time_bus_sync();  // (the tabs' time cursors: one moved by hand moves the linked others, apptimebus.cpp)
    // (Before the splits are laid out: what they show of a tab whose text these
    // fill again, a diagram's tables, would be gone by the time it is drawn.)
    bookmarks().sync();  // (a file opened, edited or read again: its bookmarks follow)
    code_notes().sync();  // (and its links to notes)
    ir_graphs().sync();  // (an IR asked for its graphs that is there now, or one drawn that changed)
    specs().sync();         // (a specification come to the front: its errors looked for)
    spec_runs().sync();     // (a dump or a trace gone to from one: at its moment once it is read)
    diagram_runs().sync();  // (a state machine's run or a timing diagram whose text was edited)
    sys_canvas().sync();    // (a block the mouse holds, where it is now)
    host_logic().sync();    // (the board let go of, once the calls' tab is closed)
    counters().sync();      // (the CPU's roofline, for a new theme)
    sim_compare().sync();   // (a comparison stopped, once its tab is closed)
    fpga_use().sync();      // (the treemap of a design's modules and its trend's graphs, for a new theme)
    queue_models().sync();  // (a model of queues whose text was edited: worked out again)
    diagram_tabs().sync();  // (a diagram tab whose file was edited, or a new look: painted again)
    system_log().shown();   // (a log's tab come back to: the lines it was written meanwhile)
    place_panes(w, h);
    preview_claim();  // (a preview asked for in place of its file, come: apppreview.cpp)
    peek_layout();  // (a peek's box: placed over its split, laid out last)
    drawer_layout();  // (and the drawer's, over them all)
    for (const std::unique_ptr<Pane>& p : panes_) wrap_sync(*p);  // (each split's soft wrap, for its width now)
    note_live().only([this](u64 split) { return std::ranges::any_of(all_panes(), [split](const Pane* p) { return p->id == split; }); });
    dbg().debug_fault_relayout();  // (the fault report's rows, for its split's width now: appdebug.cpp)
    if (first) build_measure();  // (the Run button: the tab bar under it ends before it)
    desktop().ime_cursor(-1, -1, 0);  // (the cursor's place, for an input method: layout_pane's)
    Pane* const focused = pane_;
    for (const std::unique_ptr<Pane>& p : panes_) {
        if (fd.view_count >= kMaxViews) break;
        if (!p->doc || p->id == drawer_) continue;  // (the drawer after everything under it: drawer_draw)
        if (put_away(*p)) {  // (behind a maximized split)
            p->view = ~0u;
            continue;
        }
        pane_ = p.get();
        place_view(pane_);  // (a file two splits show: this one's cursor and selection)
        pane_->view = fd.view_count;
        if (pane_ == focused && keys) focus_view_ = fd.view_count;
        layout_pane(fd, pane_ == focused && keys);
    }
    pane_ = focused;
    place_view(pane_);
    fd.theme = theme_;
    fd.scale = scale_;
    if (cfg_.indent_guides && guide_inks_) fd.guide_px = static_cast<float>(std::max<long>(1, std::lround(scale_)));
    // Later ones are drawn over earlier ones (and a shadow falls on what
    // was drawn before the box that casts it: the side panel's on the
    // bottom line, a menu's on everything).
    if (first) fx_begin_layout();
    if (keys) fold_reveal();  // (the cursor gone into folded lines: they open)
    if (first) passes().sync();  // (the pass the cursor went to in its list: its IR in the tab beside it)
    splits_layout(w, h, fd);
    jump_pulse_layout(fd);
    if (first) start_layout(fd);
    profiling().prof_layout(fd);  // (a profile's tab, over its pane's text area)
    profiling().trace_layout(fd);  // (a trace's, likewise: apptrace.cpp)
    term_layout(fd);  // (and a terminal's)
    markdown().layout(fd);    // (and a Markdown preview's)
    images().layout(fd);  // (and an image file's)
    pdfs().layout(fd);    // (and a PDF's)
    tables().layout(fd);  // (and a table's)
    captures().layout(fd);  // (and a packet capture's)
    if (ui_ && ui_->ok()) machine().marks(fd, *ui_, theme_, *font_, scale_);  // (and a Machine tab's meters)
    if (ui_ && ui_->ok()) disk_use().marks(fd, *ui_, theme_, *font_, scale_);  // (and the disk use's treemap)
    if (ui_ && ui_->ok()) binary().marks(fd, *ui_, theme_, *font_, scale_);    // (the binary inspector's sections and treemap)
    if (ui_ && ui_->ok()) note_plan().marks(fd, *ui_, theme_, *font_, scale_);  // (the notes' tasks on their time grid)
    if (ui_ && ui_->ok()) note_tables().marks(fd, *ui_, theme_, *font_, scale_);  // (the notes as a table)
    if (ui_ && ui_->ok()) graphics().marks(fd, *ui_, theme_, *font_);          // (a graphics capture's pictures)
    if (ui_ && ui_->ok()) audio().marks(fd, *ui_, theme_, *font_, scale_);     // (a sound's waveform and spectrogram)
    if (ui_ && ui_->ok()) shaders().marks(fd, *ui_, theme_, *font_, scale_);   // (a shader run live: its picture and sliders)
    if (ui_ && ui_->ok()) heap_map().marks(fd, *ui_, theme_, *font_, scale_);  // (a heap's map)
    if (ui_ && ui_->ok()) kanban().marks(fd, *ui_, theme_, *font_, scale_);    // (the project board's columns)
    glyph_marks(fd);    // (and the block-character bars in blit's own reports)
    if (first) workbench_layout();  // (the live tabs on show: containers, machines)
    wave_layout(fd);   // (and a dump's waves')
    tool_layout(fd);   // (and a side panel tab shown as a tab: appreference.cpp)
    minimap_layout(fd);  // (and each split's minimap, down its right)
    drawer_draw(fd, keys && pane_ == drawer_pane());  // (and the drawer over all of those: appdrawer.cpp)
    if (keys) desktop().ime_layout(fd);      // (what an input method is composing, at the cursor)
    if (first) {
        build_layout(w, fd);  // the Run button, over the top right tab bar's end
        modal().layout(w, h, fd);
        panel_layout(w, std::max(1, h - status_px()), fd);  // (above the status bar)
        lab_inspector_layout(w, h, fd);  // the Inspector, docked left of the right strip
        right_layout(w, h, fd);          // or the Outline, History or Messages there (appright.cpp)
        serial_mon().dock_layout(w, h, fd);    // the serial picker docked along the bottom (appserial.cpp)
        status_layout(w, h, fd);
        studio().studio_layout(w, h, fd);  // the toolbar, the strips, the tool windows' headers
    }
    if (keys) lsp().lsp_layout(w, std::max(1, h - status_px()), fd);  // (its boxes above the status bar: one near the bottom opens upward)
    build_marks(fd);  // (the build's problems, after the server's)
    shape_marks(fd);  // (the bracket that pairs with the cursor's)
    exits().marks(fd);  // (and the exits of its function, asked for)
    ir().marks(fd);     // (and in a compiler's IR, the name's definition and uses)
    diagram_tabs().marks(fd);  // (the lines of the node chosen in the diagram in front)
    fold_notes(fd);   // (how many lines each folded one has under it)
    ruler_notes(fd);  // (the marks along the scroll bar)
    git().note(fd);
    modal().marks(fd);
    caret_marks(fd);  // the other carets, and what each has selected
    sharing().marks(fd);  // the others in a shared session: their cursors, selections and names
    snippets().marks(fd);  // a snippet's stops still to come
    assembly().asm_marks(fd);      // the lines of a file and of its assembly that go together
    hex_marks(fd);      // a struct's fields over a hex view's bytes
    embedded().cycles_marks(fd);   // the cycles a measurement between two lines came to, after the second
    cell_sliders().marks(fd);            // room for the sliders of the cells' numbers
    notebooks().marks(fd, *font_);       // a notebook's saved outputs
    literate().marks(fd, *font_);       // where a note and the files it writes differ
    note_run().marks(fd, *font_);        // what a note's cells do, those out of date
    runbooks().marks(fd, *font_);        // a runbook's run: which step is next
    cell_pins().marks(fd, *font_);       // whether pinned cells give the same
    proj_boxes().marks(fd);     // a Python function's values as its example ran
    lsp().lens_marks(fd);     // how many references each definition on show has
    requests().marks(fd);    // what a .http file's requests got, and what is wrong with them
    sql().marks(fd);         // the mistakes its database finds in a .sql file
    matlab_code().marks(fd);  // what MATLAB's checker says of a .m file
    signatures().marks(fd);   // the declarations and definitions that no longer match
    speed().marks(fd);        // what became of the loops, the fields that share a cache line
    doctor_tools().marks(fd, *font_);    // the toolchains' report: an Install after an absent program
    prs().marks(fd, *font_);       // a pull request's comments, after their lines
    if (first) {
        history().tick();     // (typed in for a while: a version of it kept)
        snap_note();        // (and its unsaved text, a while from now)
        autosave_note();    // (and saved by itself, editor.autosave)
    }
    spelling().marks(fd);    // words not known, underlined
    if (script_) script_marks().draw(fd);  // the scripts' marks
    if (script_ && first) script_layout(w, h, fd);  // and their boxes and messages
    profiling().prof_marks(fd);  // inline performance labels (after a server's and the scripts' notes)
    assembly().isa_marks(fd);   // GPU kernels' registers and memory after their definitions
    hdl().hdl_wave_marks(fd, *font_);  // the values at a wave tab's cursor, after the design's lines that name them
    hdl().cdc_marks(fd, *font_);       // each signal's width and clock domain, after the line that declares it
    precision().marks(fd, *font_);     // the lines that lose precision (appprecision.cpp)
    sv().cov_marks(fd, *font_);    // a coverpoint's functional coverage after its line (appsv.cpp)
    if (first) {
        hdl().schematic_wave_follow();
        plots().size();  // (the size a figure is drawn at: the Plots tab's)
    }
    debug().marks(fd);  // and where the program being debugged has stopped
    regs().marks(fd, win_on_);  // and a board's registers, after the lines that name them
    scratchpad().marks(fd);  // (the answers of a page of calculations, after its lines)
    colours().marks(fd);  // (the colours in the text, underlined in themselves)
    cell_sliders().paint(fd);
    cell_inputs().paint(fd);  // (the line a cell asks for)
    if (keys) {
        plugins().context_layout(w, h, fd);
        colours().layout(w, h, fd);  // the colour picker
        leader().layout(w, h, fd);  // the leader's menu, or what can follow a prefix of Vim's
        if (find_open_) find_layout(w, h, fd);
    }
    if (first) keys_layout(w, h, fd);  // presenting: the keys pressed (appfocus.cpp)
    splits_carry_layout(w, h, fd);
    if (first) perf_layout(w, h, fd);  // the performance HUD (perf.hud: appperfhud.cpp)
    if (first) studio().studio_end_layout(w, h, fd);  // the run chooser and a tooltip, over everything
    studio().studio_end(w, h, fd);
    if (first) fx_end_layout();
#if BLIT_DEV
    ui_inspect_layout(w, h, fd);  // (the inspector of all of this, over it: appuiinspect.cpp)
#endif
    if (keys && line_marks_to_) line_marks_read(fd);
}

bool App::masked_at(u64 off) const {
    const Pane& p = *pane_;
    if (p.masks.empty() || !p.doc || off > p.doc->ed.buf.size()) return false;
    const u64 line = p.doc->ed.buf.line_of(off), col = off - p.doc->ed.buf.line_start(line);
    return std::ranges::any_of(p.masks, [&](const GridDeco& m) { return m.line == line && m.col0 <= col && col < m.col1; });
}

// One split (the one pane_ points at for now): its text view, and its tab
// bar and line numbers over that.
void App::layout_pane(FrameDesc& fd, bool focused) {
    Pane& p = *pane_;
    if (p.doc->settings) settings_fit(p);  // (laid out again for the split's width, as it changes)
    else if (focused && !p.doc->ed.path.empty()) file_front_ = p.doc->id;
    TextView& v = fd.views[fd.view_count++];
    const int tw = std::max(1, p.x1 - p.text_x), th = std::max(1, p.y1 - p.text_y);
    refresh_cursor_cache();
    clamp_scroll();
    const i64 cw = text_cw(), ch = text_ch();
    const i64 sx = std::llround(p.scroll_x), sy = std::llround(p.scroll_y);
    const i64 tx = sx - pad_x_;  // text-space x of the text area's left edge

    v.buf = &p.doc->ed.buf;
    v.x = p.text_x;
    v.y = p.text_y;
    v.w = tw;
    v.h = th;
    v.anchors = &p.anchors;
    v.guides = &p.guides;
    v.font = p.font;  // (a split zoomed to a size of its own: that font's cells)
    if (!p.doc->drawn_over()) paint_hit(fd, part_in(PaintPart::kText), {v.x, v.y, v.x + v.w, v.y + v.h}, "text");
    else paint_ground(fd, part_in(PaintPart::kContent), {v.x, v.y, v.x + v.w, v.y + v.h}, "the tab's own view");
    GridSpec& g = v.grid;
    // Left of the text there is padding, and more than that while the view
    // is pulled past the left end: blank grid columns stand in for it, which
    // keeps the grid origin non-negative. The same goes for rows above the
    // first line while the view is pulled down past the top.
    g.lead = tx < 0 ? static_cast<u32>((-tx + cw - 1) / cw) : 0;
    g.first_col = tx > 0 ? static_cast<u32>(tx / cw) : 0;
    g.cols = static_cast<u32>(tw / cw + 2) + g.lead;
    g.rows = static_cast<u32>(th / ch + 2);
    const i64 blank = sy < 0 ? std::min<i64>((-sy + ch - 1) / ch, g.rows) : 0;
    g.top_line = sy < 0 ? 0 : static_cast<u64>(sy / ch);
    if (const Wrap* w = wrap_on()) {  // (lines wrapped: each row's line, and where in it the row starts and its part ends)
        const u64 top_row = g.top_line, lines = p.doc->ed.buf.line_count(), rows = w->rows();
        p.row_lines.resize(g.rows);
        p.row_cols.resize(g.rows);
        p.row_ends.resize(g.rows);
        w->walk(top_row, g.rows, p.row_lines.data(), p.row_cols.data(), p.row_ends.data());  // (once down the rows on show)
        (void)rows;
        g.top_line = p.row_lines[0] == ~0ull ? lines : p.row_lines[0];
        g.row_lines = p.row_lines.data();
        g.row_cols = p.row_cols.data();
        g.row_ends = p.row_ends.data();
        g.wrap_cols = w->width();
        g.first_col = 0;
        g.rows_key = ((w->rows() * 1000003 + w->width()) * 1000003 + top_row) * 1000003 + p.doc->ed.revision() + 7;
    } else if (const Folds* f = folds_on()) {  // (lines folded away: each row's line from the map)
        const u64 top_row = g.top_line, lines = p.doc->ed.buf.line_count();
        p.row_lines.resize(g.rows);
        for (u32 r = 0; r < g.rows; ++r) {
            const u64 line = f->line_at(top_row + r);
            p.row_lines[r] = line < lines ? line : ~0ull;
        }
        g.top_line = p.row_lines[0] == ~0ull ? lines : p.row_lines[0];
        g.row_lines = p.row_lines.data();
        g.rows_key = (f->generation() * 1000003 + top_row) * 1000003 + p.doc->ed.revision() + 1;
    }
    v.blank_rows = static_cast<u32>(blank);
    v.origin[0] = static_cast<float>(tx < 0 ? tx + static_cast<i64>(g.lead) * cw : tx - static_cast<i64>(g.first_col) * cw);
    v.origin[1] = static_cast<float>(sy < 0 ? sy + blank * ch : sy % ch);

    g.doc = p.doc->id;
    g.revision = p.doc->ed.revision();
    g.edits = &p.doc->ed.edit_log();
    g.tab_width = p.doc->ed.tab_width;
    live_layout(fd, v);  // (a note shown finished as it is edited: its rows, and what is painted over them)
    if (p.doc->syntax.active()) {
        g.highlights = &p.doc->syntax.highlights();
        g.style_bits = p.doc->style_bits;
    } else if (p.doc->marks) {  // a diff, coloured by its own marks
        g.highlights = p.doc->marks.get();
        g.style_bits = p.doc->style_bits;
    }
    if (frames_ > 1) git().want(*p.doc);  // (not before the first frame is out)
    if (cfg_.indent_guides && guide_inks_ && !p.doc->marks) {  // (not in a diff: its first column is +, - or a space)
        g.guide_step = indent_step();
        g.guide_inks = guide_inks_;
    }
    g.whitespace = cfg_.whitespace;
    // Secrets drawn masked (editor.redact_secrets), but on the cursor's
    // line, where they are edited. Each line looked at once until the text
    // changes (RedactLines), not each frame.
    p.masks.clear();
    if (cfg_.redact_secrets && !secrets_shown_ && p.doc->has_own_text()) {
        const Buffer& buf = p.doc->ed.buf;
        const RedactKind kind = redact_kind(p.doc->ed.path);
        const u64 lines = buf.line_count();
        u64 last = ~0ull;
        for (u32 r = 0; r < g.rows; ++r) {
            const u64 line = g.line_at(r);
            if (line >= lines || line == last) continue;  // (a wrapped line's later rows: done with its first)
            last = line;
            if (focused && line == p.cur_line) continue;
            const std::vector<SecretSpan>& spans = p.redact.of(p.doc->id, g.revision, kind, line, [&] {
                const u64 from = buf.line_start(line), to = line + 1 < lines ? buf.line_start(line + 1) : buf.size();
                std::string t = buf.text(from, std::min(to - from, RedactLines::kMost));
                while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
                return t;
            });
            for (const SecretSpan& sp : spans) p.masks.push_back({line, sp.begin, sp.end, 0});
        }
    }
    g.masks = p.masks;
    // How round things are. (A radius for what is selected only while
    // something is: the shader that rounds it costs a little more.)
    const Look lk = look();
    v.sel_radius = p.has_sel ? lk.sel : 0;
    v.cursor_radius = lk.cursor;
    v.match_radius = lk.match;
    v.tint_radius = lk.box;
    v.dim = focused || panes_.size() < 2 ? 0.0f : std::min(cfg_.look_dim_inactive, 0.6f);
    if (Pane* peek = peek_pane(); peek && peek->host == p.id) v.dim = std::max(v.dim, 0.35f);  // (under a peek's box: the box stands out)
    g.has_sel = p.has_sel;
    g.sel_line0 = p.sel_line0;
    g.sel_line1 = p.sel_line1;
    g.sel_col0 = p.sel_col0;
    g.sel_col1 = p.sel_col1;

    // The cursor shows in the split that has the keyboard: a bar between
    // characters; with Vim outside Insert mode a block on one, or a line
    // under it while an operator waits or in Replace mode. Where it belongs
    // is worked out in the text's own pixels (so that scrolling does not
    // come into it); it is drawn where it has got to on its way there.
    if (focused && !panel_has_keyboard()) {
        const i64 bar = std::max<i64>(1, std::lround(scale_));
        const bool on_char = cfg_.modal && vim_->mode() != Vim::kInsert;
        const bool under = on_char && (vim_->mode() == Vim::kReplace || vim_->pending());
        const double x = static_cast<double>(static_cast<i64>(p.cur_x) * cw), y = static_cast<double>(static_cast<i64>(p.cur_row) * ch);
        const double want[4] = {x, under ? y + static_cast<double>(ch - std::max<i64>(2, ch / 6)) : y, on_char ? x + static_cast<double>(cw) : x + static_cast<double>(bar),
                                y + static_cast<double>(ch)};
        double at[4];
        fx_cursor(want, at);
        const double left = static_cast<double>(p.text_x + pad_x_ - sx), top = static_cast<double>(p.text_y - sy);
        const double cx = left + at[0], cy = top + at[1];
        if (cy > p.text_y - ch && cy < p.y1 && cx >= p.text_x && cx < p.x1) {
            desktop().ime_cursor(static_cast<int>(left + x), static_cast<int>(top + y), static_cast<int>(ch));  // (where it belongs, not where it has got to)
            v.cursor_block = on_char && !under;
            v.cursor[0] = static_cast<float>(cx);
            v.cursor[1] = static_cast<float>(cy);
            v.cursor[2] = static_cast<float>(std::min(left + at[2], static_cast<double>(p.x1)));
            v.cursor[3] = static_cast<float>(top + at[3]);
        }
    }

    const double my = max_scroll_y();
    if (my > 0 && (v.thumb_alpha = fx_thumb(p, sx, sy)) > 0) {
        const double content = my + th;
        const double bar = std::max(24.0 * scale_, th * (static_cast<double>(th) / content));
        const double ty = p.text_y + std::clamp(static_cast<double>(sy) / my, 0.0, 1.0) * (th - bar);
        v.thumb[0] = static_cast<float>(p.x1 - std::lround(6 * scale_));
        v.thumb[1] = static_cast<float>(std::floor(ty));
        v.thumb[2] = static_cast<float>(p.x1 - std::lround(2 * scale_));
        v.thumb[3] = static_cast<float>(std::floor(ty + bar));
    }
    p.has_thumb = my > 0;
    if (p.has_thumb && !p.doc->drawn_over()) paint_hit(fd, part_in(PaintPart::kScrollBar), {p.x1 - static_cast<int>(12 * scale_), p.text_y, p.x1, p.y1}, "scroll bar");
    if (!p.has_thumb) {  // (nothing to fade: no frames are spent on it; it starts again when there is something to scroll)
        p.thumb_alpha = 0;
        p.thumb_x = p.thumb_y = -1;
    }
    MatlabFeature::app_layout(*p.doc, theme_, static_cast<int>(ch), fd, v);  // (what App Designer writes in an app: faint)
    // A line down the text after the file's longest line by its .editorconfig,
    // else column editor.ruler (Vim's colorcolumn), under what is laid over
    // the text later (a sticky header, a box).
    if (const u32 ruler = editorconfig().ruler(*p.doc); ruler > 0 && !p.doc->marks && fd.popup_count < std::size(fd.popups)) {
        static constexpr u32 kNoCell = 0;
        const i64 x = p.text_x + pad_x_ - sx + static_cast<i64>(ruler) * cw;
        if (x > p.text_x && x < p.x1) {
            Popup& r = fd.popups[fd.popup_count++];
            r.x = static_cast<int>(x);
            r.y = p.text_y;
            r.w = std::max(1, look().hair);
            r.h = th;
            r.cols = r.rows = 1;
            r.pad_x = r.w;  // (no cell shows: the box is all margin, in the outline's colour)
            r.cells = &kNoCell;
            r.border_px = 0;
            r.bg = theme_.popup_border;
            r.opacity = 0.6f;
        }
    }
    gutter_layout(px_w_, px_h_, fd);
    tabs_layout(px_w_, px_h_, fd, focused);
    crumbs_layout(fd, focused);
    sticky_layout(fd, v);
    if (p.doc->ui_face) studio().ui_view_layout(fd, v);
    ruler_layout(v);
}

// The display's refresh rate decides how often a frame may be drawn.
void App::update_refresh() {
    u64 fastest = opt_.fps_cap > 0 ? static_cast<u64>(1e9 / static_cast<double>(opt_.fps_cap)) : 0, slowest = 0;
    // (Without a window nothing is shown, and the benchmarks that draw
    // into a texture are there to find out how fast drawing can go.)
    if (!fastest && win_) {
#if defined(__APPLE__)
        if (void* w = SDL_GetPointerProperty(SDL_GetWindowProperties(win_), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr)) {
            unsigned long long f = 0, s = 0;
            if (blit_mac_display_rates(w, &f, &s)) fastest = f, slowest = s;
        }
#endif
        if (!fastest) {
            const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win_));
            fastest = static_cast<u64>(1e9 / (mode && mode->refresh_rate > 0 ? static_cast<double>(mode->refresh_rate) : 60.0));
        }
    }
    const bool slow = FramePacer::slow(pacer_.fastest_ns());
    pacer_.display(fastest, slowest);
    if (slow != FramePacer::slow(pacer_.fastest_ns())) apply_present_mode();
}

// Never more frames than the display can show. Normally the window system
// sees to that: asking for the next image to draw into waits for the
// display. Where it does not (some present modes, some systems), or where
// fewer frames than it shows will do (a fade), the wait happens here.
void App::pace() {
#if defined(__APPLE__)
    // The refreshes as the window's display link tells of them, which also
    // keeps a display whose rate varies at the rate asked for.
    if (win_ && pacer_.moving() != Motion::kNone) {
        unsigned long long at = 0, period = 0;
        if (blit_mac_display_refresh(&at, &period)) pacer_.refresh(at, period);
    }
#endif
    for (u64 now = now_ns(), due = pacer_.due(now); due > now + 50'000; now = now_ns(), due = pacer_.due(now)) {
        // One sleep, or for a fade's longer waits one that input ends (a key
        // typed as something fades shows as soon as it would without it).
        // (Not SDL_DelayPrecise, which wakes every millisecond and spins the
        // end: a busy CPU for nothing that shows.)
        const u64 left = due - now;
        if (pacer_.moving() != Motion::kFade || left < 2'000'000) {
            SDL_DelayNS(left);
            break;
        }
        if (SDL_WaitEventTimeout(nullptr, static_cast<Sint32>(left / 1'000'000))) {
            const u64 at = now_ns(), soon = pacer_.due(at, true);
            if (soon > at) SDL_DelayNS(soon - at);
            break;
        }
    }
    pacer_.begin(now_ns());
}

void App::motion_step() {
    if (!animating_ && !fx_moving_) return;
    const double dt = pacer_.advance(now_ns());
    if (animating_) step_scroll(dt);
    if (fx_moving_) step_fx(dt);
}

void App::motion_note() {
    const Motion was = pacer_.moving(), now = animating_ || (fx_moving_ && !fx_fading_) ? Motion::kMove : fx_moving_ ? Motion::kFade : Motion::kNone;
    pacer_.motion(now);
#if defined(__APPLE__)
    // (And once at rest, for the link to be there before the first scroll,
    // whose first frame it would hold up.)
    const bool make = now == Motion::kNone && frames_ > 1 && !link_made_;
    if (win_ && (now != was || make)) {
        link_made_ = true;
        if (was == Motion::kNone) update_refresh();  // (the display may have been set to another rate)
        const u64 one = pacer_.fastest_ns();
        const double fastest = one ? 1e9 / static_cast<double>(one) : 60;
        const double want = now == Motion::kNone ? 0 : now == Motion::kFade ? fastest / FramePacer::fade_refreshes(one) : fastest;
        blit_mac_display_run(SDL_GetPointerProperty(SDL_GetWindowProperties(win_), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr), want);
    }
#else
    (void)was;
#endif
}

// Two images of the window under way, or three. With two, a frame drawn
// after a pause (a key typed, the cursor moved) is on the screen about 24 ms
// sooner than with three (16 against 40 ms from being handed over, at the
// p50, measured); but frames drawn one after another, as when the view
// scrolls, then miss the display's pace now and then (up to a third of them
// late in some runs). So: three while the view scrolls, two otherwise.
void App::choose_images() {
    if (win_ && !opt_.present) gpu_->set_images(animating_ ? 3 : 2);
}

bool App::on_screen() const {
    return !win_ || !(SDL_GetWindowFlags(win_) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED));
}

void App::device_recover() {
    // (The unsaved text kept first, should no device start again.)
    if (snap_due_ns_) {
        snap_due_ns_ = now_ns();
        snap_tick();
    }
    const bool was_software = gpu_->software();
    std::string err;
    if (!gpu_->recover(&err)) {
        device_retry_ns_ = now_ns() + 2'000'000'000ull;
        std::fprintf(stderr, "blit: the GPU could not be started again: %s\n", err.c_str());
        if (!device_box_said_ && win_) {
            device_box_said_ = true;
            const std::string what = "The GPU stopped working, and blit could not start it again (" + err + "). It tries again every two seconds. Your unsaved text has been kept.";
            tell(SDL_MESSAGEBOX_ERROR, what.c_str());
        }
        return;
    }
    device_retry_ns_ = 0;
    device_box_said_ = false;
    frames_failed_ = 0;
    window_lost_ = false;
    images().sync();  // (the pictures made again on the new device: PictureStore::sync)
    std::fprintf(stderr, "blit: the GPU stopped working; started again on %s\n", gpu_->driver());
    notify(std::string("The GPU stopped working (a reset, a suspend or its driver restarted): blit started it again") +
               (gpu_->software() && !was_software ? ", drawing with the CPU now, which is slower" : ""),
           1);
    dirty_ = true;
}

int App::device_wait_ms() const {
    const u64 at = device_retry_ns_ ? device_retry_ns_ : redraw_ns_;
    if (!at) return -1;
    const u64 now = now_ns();
    return at <= now ? 0 : static_cast<int>((at - now) / 1'000'000 + 1);
}

void App::device_tick() {
    const u64 now = now_ns();
    if (device_retry_ns_ && now >= device_retry_ns_) device_recover();
    if (redraw_ns_ && now >= redraw_ns_) redraw_ns_ = 0, dirty_ = true;
}

Renderer::Result App::frame(FrameStats* st) {
    const ScriptThrough through(*this);  // (a script asked what to draw cannot be stopped at: the next frame would be drawn in the middle of this one)
    const u64 began = now_ns();
    if (perf::on() != cfg_.perf_hud) perf::set_on(cfg_.perf_hud);  // (the subsystems timed while the HUD is on: perf.hud)
    workset().note();  // (the file and place in front: a visit, for the branch's working set)
    if (scoped_ && win_on_ != (win_ ? 0 : drive_window_)) {  // (asked for while another window's event is handled: drawn after it)
        dirty_ = true;
        return Renderer::kSkipped;
    }
    if (!gpu_->acquired()) {
        choose_images();
        pace();  // (else these were done before the frame was acquired)
    }
    FrameStats own;
    if (!st) st = &own;

    for_each_pane([this] { sync_syntax(); });
    desktop_sync();
    {
        const perf::Scope lsp_time(perf::kLsp);
        lsp().sync_lsp();
    }
    matlab().tick();  // (a MATLAB file or project opened or closed since: MATLAB kept running, or not)
    vim_attach();  // Vim is with whichever document is in front
    zoom_tick();   // (a text size no split has had for a while let go: before the frame, which its atlas page is in)
    windows_tick();  // (windows asked to close, tabs asked to move to one: appwindows.cpp)
    layout_tick();   // (and what changed in the arrangement of the splits, a step to undo: applayout.cpp)
    dirty_ = false;
    ++frames_;
    // (Not drawn: while the window cannot be seen, when loop_once had no
    // image of it, and while there is no device, device_tick trying again.)
    Renderer::Result r = no_image_ != Renderer::kDrawn ? no_image_ : Renderer::kSkipped;
    const bool draw = on_screen() && no_image_ == Renderer::kDrawn && !device_retry_ns_;
    no_image_ = Renderer::kDrawn;
    if (draw) {
        // The first window with its own splits alone (if there are others:
        // appwindows.cpp); off a display, the window a script has chosen.
        if (!win_ && drive_window_)  // (off a display, the chosen window's own font, at the scale a script gave it: windowscale)
            if (AppWindow* w = window_of(drive_window_)) window_font(*w);
        WindowScope scope(*this, win_ ? 0 : static_cast<int>(drive_window_));
        {
#if BLIT_DEV
            ui_inspect_frame();
#endif
            const perf::Scope render_time(perf::kRender);
            r = gpu_->draw(*font_, [this](int w, int h, FrameDesc& fd) { layout(w, h, fd); }, st);
        }
#if BLIT_DEV
        ui_inspect_drawn();
#endif
        // (The renderer's own figures: of drawing's time, what went on the
        // text's cells, the glyphs put in the atlas, and waiting.)
        perf::move(perf::kRender, perf::kText, st->fill_ns);
        perf::move(perf::kRender, perf::kGlyphs, st->upload_ns);
        perf::move(perf::kRender, perf::kWait, st->wait_ns + st->begin_ns);
    }
    if (win_ && !windows_.empty() && !scoped_ && !device_retry_ns_) windows_draw();
    if (r == Renderer::kDrawn) images().drawn();
    if (r == Renderer::kLost || window_lost_) {
        device_recover();
    } else if (r == Renderer::kFailed) {
        // Failed, the device not lost: tried again shortly; said once, and
        // the device made again if it goes on.
        ++frames_failed_;
        if (frames_failed_ == 3) {
            std::fprintf(stderr, "blit: the GPU has failed to draw 3 frames in a row\n");
            notify("The GPU failed to draw the window 3 times in a row: blit is trying again. blit --doctor says more", 1);
        }
        if (frames_failed_ >= 30) device_recover();
        else if (!redraw_ns_) redraw_ns_ = now_ns() + 100'000'000ull;
    } else if (r == Renderer::kDrawn) {
        frames_failed_ = 0;
    } else if (r == Renderer::kSkipped && win_ && on_screen() && !device_retry_ns_ && !redraw_ns_) {
        // (On show, and no image of it to be had: a window being resized,
        // a compositor that is slow to give one back. Tried again shortly,
        // not at once, which would wait as long again.)
        redraw_ns_ = now_ns() + 100'000'000ull;
    }
    if (win_) {
        pacer_.held(st->wait_ns);
        if (r == Renderer::kDrawn) pacer_.drawn(gpu_->presented());
        for (const BlitGpuShown& s : gpu_->shown()) pacer_.shown(s.frame, s.at_ns);
    }
    pane_->doc->syntax.release();  // the window is up: a big file's full parse may start
    if (lsp_pending_) {  // and so may a language server
        lsp_pending_ = false;
        lsp().start_lsp();
    }
    if (grammars_pending_) {
        grammars_pending_ = false;
        want_grammars();
    }
    undo_later_take();  // (and the undo histories a session's tabs came back without)
    {
        const perf::Scope files_time(perf::kFiles);
        git().follow();  // and git, about the file in front
        note_health().follow();  // (its tab come back to the front: the notes that have changed since are checked)
    }
    builds().build_follow();  // and what the working folder builds with
    config_sync().start();    // and whether blit's configuration is committed
    if (r != Renderer::kDrawn) {
        // Nothing to present to (minimized, covered, no image of the
        // window to be had): settle instead of spinning.
        for (const std::unique_ptr<Pane>& p : panes_) {
            p->scroll_x = p->target_x;
            p->scroll_y = p->target_y;
        }
        animating_ = false;
        fx_settle();
    }
    update_title();
    perf::note_frame(now_ns() - began);  // (for a crash report: the last frame's time, and the memory now and then)
    perf_memory(cfg_.perf_hud);
    perf::frame_end();  // (the time since the frame before, closed: the performance HUD's)
    return r;
}

// ---------------------------------------------------------------- input

bool App::event_watch(void* self, SDL_Event* e) {
    // The OS runs its own loop while a window is being resized; this keeps
    // the contents drawn during it.
    App* a = static_cast<App*>(self);
    if (e->type == SDL_EVENT_WINDOW_EXPOSED && a->running_) a->frame();
    return true;
}

void App::handle(const SDL_Event& e) {
    if (!windows_.empty()) {  // (the windows an event may change drawn again: its own; any, for a worker's news but a terminal's)
        if (e.type == SDL_EVENT_USER && e.user.code != static_cast<Sint32>(Wake::kTerm)) windows_touch();
        else if (const int win = event_window(e); win > 0)
            if (AppWindow* w = window_of(static_cast<u32>(win))) w->dirty = true;
    }
    if (landing_ && e.type == SDL_EVENT_MOUSE_MOTION) window_landed(&e);
    if (!window_event(e)) {  // (another window's own, closed or focused: appwindows.cpp)
        WindowScope scope(*this, event_window(e));  // (an event in a window: with its splits alone)
        if (e.type == SDL_EVENT_TEXT_INPUT && e.text.text) {  // (SDL keeps the text only until the next event is taken, as one is while a script it calls is stopped by the debugger)
            const std::string typed = e.text.text;
            SDL_Event own = e;
            own.text.text = typed.c_str();
            handle_event(own);
        } else {
            handle_event(e);
        }
    }
    command_replay();  // (a command being repeated: its next question answered)
    open_event_over();  // (what this event opened, and why: appcmduse.cpp)
    windows_tick();
    layout_tick();
    if (!save_waiting_.empty()) save_ask_next();  // (a save's question waiting for the box: asked once it is free)
    if (!closing_.empty()) tabs_close_on();  // (several tabs closing, one of which waited)
}

void App::handle_event(const SDL_Event& e) {
    const AskedScope asked(user_asked_, event_asked(e));
#if BLIT_DEV
    if (ui_inspect_event(e)) return;
#endif
    running_jobs().turn();  // (what this starts is no part of what the last event did)
    switch (e.type) {
        case SDL_EVENT_QUIT:
            request_quit();
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_EXPOSED:
        case SDL_EVENT_WINDOW_SHOWN:
        case SDL_EVENT_WINDOW_RESTORED:  // (not drawn while it could not be seen: drawn now)
            dirty_ = true;
            break;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
            apply_present_mode();
            dirty_ = true;
            break;
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            update_refresh();  // another monitor, maybe another refresh rate
            profiles_check();  // (and maybe other theme and font profiles: appprofiles.cpp)
            dirty_ = true;
            break;
        case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:  // (the same one, set to another rate)
            update_refresh();
            break;
        case SDL_EVENT_DISPLAY_ADDED:
        case SDL_EVENT_DISPLAY_REMOVED:
            profiles_check();  // (the window may be on another display now)
            break;
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
            update_refresh();
            density_ = std::max(1.0f, SDL_GetWindowPixelDensity(win_));
            float s = SDL_GetWindowDisplayScale(win_);
            if (s > 0 && s != scale_ && opt_.scale == 0) {
                scale_ = s;
                std::string err;
                const int old_cw = font_->cell_w(), old_ch = font_->cell_h();
                if (load_font(&err)) {
                    rescale_scroll(old_cw, old_ch);
                    pick_theme();
                }
            }
            dirty_ = true;
            break;
        }
        case SDL_EVENT_SYSTEM_THEME_CHANGED:
            pick_theme();
            desktop().probe();
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            front_ = true;
            desktop().probe();  // (its reduced motion, changed while blit was behind)
            Remote::nudge();  // (a connection being made again by itself: tried now, the network may be back)
            panel_refresh();  // files that came or went
            find_stale();
            reload_changed(); // and open files that were written
            python().again(false);  // and the projects' Pythons (a venv made or taken away)
            if (cfg_.git) git_->refresh();
            config_sync().look();  // (a commit or a push made elsewhere)
            script_focus(true);  // and init.lua, if it was changed in another program
            flash_dump().look_again();  // (a board plugged in meanwhile: a crash dump in its flash)
            profiles_check();    // (and the profiles for the display it is on)
            dirty_ = true;       // (a terminal's cursor, and its program told: focus events)
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            front_ = false;  // (a task that ends now says so in a notification: appbuild.cpp)
            behind_due_ns_ = now_ns() + 2'000'000'000ull;  // (and open files changed meanwhile read again: reload_behind)
            desktop().ime_clear();
            drag_cancel();
            text_press_ = false;
            if (script_) script_focus(false);
            autosave_blur();  // (editor.autosave: what has changes saved)
            dirty_ = true;
            break;
        case SDL_EVENT_KEY_DOWN:
            perf_note_key(e.key);  // (a chord, for a crash report: appperfhud.cpp)
            keys_note(e.key);      // (and shown while presenting: appfocus.cpp)
            on_key(latin_key(e.key));  // (a chord on a Russian or Greek layout as the key in its place on a US one: appdesktop.cpp)
            break;
        case SDL_EVENT_KEY_UP: terms().key_up(latin_key(e.key)); break;  // (for a terminal's program that asked)
        case SDL_EVENT_TEXT_EDITING:
            desktop().ime_edit(e.edit);  // an input method's text being composed: shown at the cursor (appdesktop.cpp)
            break;
        case SDL_EVENT_TEXT_INPUT:
            desktop().ime_clear();  // (what was composed, committed)
            keys_note_text(e.text);
            typed_text(e.text.text);  // the finder box, the side panel, a mapping, or the text (applua.cpp)
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            on_wheel(e.wheel);
            break;
        case SDL_EVENT_PINCH_UPDATE:
            if (!images().pinch(e.pinch.scale) && !pdfs().pinch(e.pinch.scale) && !audio().pinch(e.pinch.scale) && !heap_map().pinch(e.pinch.scale)) wave_pinch(e.pinch.scale);  // (a picture, a PDF, a sound, a heap or waves are zoomed)
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            command_input(OpenBy::kClick, {});
            if (e.button.button == SDL_BUTTON_LEFT) text_press_ = false;
            mouse_x_ = e.button.x;
            mouse_y_ = e.button.y;
            if (plugins().context_mouse_down(e.button)) break;  // a right click's menu (a click elsewhere shuts it, and goes on)
            if (!find_open_ && colours().mouse_down(e.button)) break;  // the colour picker (a click elsewhere shuts it)
            if (leader().mouse_down(e.button)) break;  // the command menu (a click elsewhere shuts it) (appleader.cpp)
            if (find_open_ && find_mouse_down(e.button)) break;  // on the box that finds things, or beside it (which shuts it)
            if (chrome_here()) {  // (the first window's own: appwindows.cpp)
                if (toast_menu(e.button)) break;  // a right click on a message: mute its kind (applua.cpp)
                if (toast_mouse_down(e.button)) break;  // a message's button (Install), its close button (appinstall.cpp)
                if (status_mouse_down(e.button)) break;
                if (studio().studio_mouse_down(e.button)) break;  // the toolbar, the strips, a tool window's header (appstudio.cpp)
                if (const JumpFrom from = jump_from(); panel_mouse_down(e.button)) {  // (a problem, a file: Ctrl+- comes back from it)
                    jump_if_moved(from);
                    break;
                }
                if (drawer_mouse_down(e.button)) break;  // the drawer, over the splits (a click beside it shuts it, and goes on)
                if (start_mouse_down(e.button)) break;
                if (build_mouse_down(e.button)) break;  // the Run button
            }
            if (drawer_mouse_down(e.button)) break;  // (and in another window)
            if (profiling().prof_mouse_down(e.button)) break;  // a profile's tab
            if (profiling().trace_mouse_down(e.button)) break;  // a trace's
            if (markdown().mouse_down(e.button)) break;    // a Markdown preview
            if (disk_use().mouse_down(e.button)) break;  // the disk use's treemap
            if (binary().mouse_down(e.button)) break;    // the binary inspector's sections and treemap
            if (note_plan().mouse_down(e.button)) break;  // the notes' time grid
            if (note_tables().mouse_down(e.button)) break;  // the notes' table
            if (audio().mouse_down(e.button)) break;     // a sound's waveform and spectrogram
            if (shaders().mouse_down(e.button)) break;   // a live shader's picture and sliders
            if (heap_map().mouse_down(e.button)) break;  // a heap's map
            if (kanban().mouse_down(e.button)) break;    // the project board's cards
            if (images().mouse_down(e.button)) break;  // an image file's tab
            if (pdfs().mouse_down(e.button)) break;    // a PDF's
            if (tables().mouse_down(e.button)) break;  // a table's
            if (captures().mouse_down(e.button)) break;  // a packet capture's
            if (wave_mouse_down(e.button)) break;   // a dump's waves'
            if (tool_mouse_down(e.button)) break;   // a side panel tab shown as a tab (appreference.cpp)
            if (term_mouse_down(e.button)) break;  // a terminal's
            if (splits_mouse_down(e.button)) break;  // a divider
            // The split under the mouse gets the click, and with it the keyboard.
            if (Pane* over = pane_at(static_cast<int>(e.button.x * density_), static_cast<int>(e.button.y * density_))) focus_pane(over);
            if (tabs_mouse_down(e.button)) break;
            if (crumbs_mouse_down(e.button)) break;
            if (sticky_mouse_down(e.button)) break;
            if (fold_mouse_down(e.button)) break;
            if (cell_inputs().mouse_down(e.button)) break;   // the line a cell asks for
            if (cell_sliders().mouse_down(e.button)) break;  // a cell's slider
            on_mouse_down(e.button);
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.button == SDL_BUTTON_LEFT) dirty_ |= std::exchange(dragging_, false), dragging_thumb_ = column_drag_ = false, minimap_drag_ = 0;
            colours().mouse_up();
            cell_sliders().mouse_up();
            splits_mouse_up(e.button);  // lets go of whatever was being carried
            profiling().prof_mouse_up();  // a stretch of a profile's timeline
            panel_mouse_up();
            term_mouse_up();
            note_plan().mouse_up();
            shaders().mouse_up(e.button);
            images().mouse_up();
            pdfs().mouse_up();
            wave_mouse_up();
            profiling().trace_mouse_up();
            if (e.button.button == SDL_BUTTON_LEFT) {
                if (text_press_ && pins().mouse_up()) text_press_ = false;  // a port dragged onto a pin in the Pins tab (apppins.cpp)
                if (text_press_) vim_mouse();  // a click or a drag in the text, as Vim sees it
                if (text_press_) clip_primary_note();  // (what was selected: Linux's PRIMARY)
                text_press_ = false;
            }
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            hover_update(-1, -1);
            toast_hover(-1, -1);
            lsp().lsp_mouse_away(-1, -1);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            mouse_x_ = e.motion.x;
            mouse_y_ = e.motion.y;
            if (chrome_here()) toast_hover(static_cast<int>(e.motion.x * density_), static_cast<int>(e.motion.y * density_));  // (the messages' time stands still under it)
            if (plugins().context_mouse_motion(e.motion)) break;
            if (leader().mouse_motion(e.motion)) break;
            if (!find_open_ && colours().mouse_motion(e.motion.x, e.motion.y)) break;
            if (find_open_ && find_mouse_motion(e.motion)) break;
            if (cell_sliders().mouse_motion(e.motion)) break;  // a cell's slider dragged
            if (note_plan().mouse_motion(e.motion)) break;  // a task dragged on the time grid
            if (term_mouse_motion(e.motion)) break;  // choosing text in a terminal
            if (images().mouse_motion(e.motion) || pdfs().mouse_motion(e.motion)) break;  // a picture or a PDF's pages being dragged
            if (profiling().trace_mouse_motion(e.motion)) break;  // a range of a trace
            if (wave_mouse_motion(e.motion)) break;  // the waves' cursor, or a stretch of their ruler
            if (over_drawer(static_cast<int>(e.motion.x * density_), static_cast<int>(e.motion.y * density_))) {  // (what is under it does not hear of it)
                hover_update(static_cast<int>(e.motion.x * density_), static_cast<int>(e.motion.y * density_));
                if (splits_mouse_motion(e.motion) || tabs_mouse_motion(e.motion)) lsp().lsp_mouse_away(e.motion.x, e.motion.y);
                else on_mouse_motion(e.motion);
                break;
            }
            if (!dragging_ && !dragging_thumb_) tables().mouse_motion(e.motion);  // a plot's point under the pointer, read out
            if (!dragging_ && !dragging_thumb_) disk_use().mouse_motion(e.motion), binary().mouse_motion(e.motion), audio().mouse_motion(e.motion), shaders().mouse_motion(e.motion), heap_map().mouse_motion(e.motion);  // the disk use's box under the pointer, said; the binary inspector's; what is under it in a sound, in a heap; a live shader's mouse and sliders
            hover_update(static_cast<int>(e.motion.x * density_), static_cast<int>(e.motion.y * density_));
            if (!dragging_ && !dragging_thumb_ && chrome_here() && studio().studio_mouse_motion(e.motion)) {
                lsp().lsp_mouse_away(e.motion.x, e.motion.y);
                break;
            }
            if (!dragging_ && !dragging_thumb_ &&
                (splits_mouse_motion(e.motion) || tabs_mouse_motion(e.motion) || (chrome_here() && (panel_mouse_motion(e.motion) || start_mouse_motion(e.motion))) ||
                 profiling().prof_mouse_motion(e.motion))) {
                lsp().lsp_mouse_away(e.motion.x, e.motion.y);
                break;
            }
            on_mouse_motion(e.motion);
            break;
        case SDL_EVENT_DROP_TEXT:  // (a line of it: App::TextDrop)
            if (!e.drop.data) break;
            if (text_drop_.any) text_drop_.text += '\n';
            text_drop_.any = true, text_drop_.text += e.drop.data, text_drop_.x = e.drop.x, text_drop_.y = e.drop.y;
            break;
        case SDL_EVENT_DROP_COMPLETE:
            if (const TextDrop drop = std::exchange(text_drop_, {}); !drop.text.empty()) text_dropped(drop);
            break;
        case SDL_EVENT_DROP_FILE:  // (and a file opened from the Finder, or with "Open With")
            open_event(-1);
            if (e.drop.data && remote().drop(e.drop.data, e.drop.x, e.drop.y)) break;  // (onto another machine's folder in the tree: copied there)
            if (e.drop.data && picture_dropped(e.drop.data, e.drop.x, e.drop.y)) break;       // (a picture onto a Markdown file's text, any file onto a note's: linked there)
            if (e.drop.data && (e.drop.windowID || !win_) && term_dropped(e.drop.data, e.drop.x, e.drop.y)) break;  // (onto a terminal: its path typed there; one opened from the Finder has no window)
            if (e.drop.data) open_place({e.drop.data, 0, 0});
            break;
        case SDL_EVENT_USER: {
            open_event(e.user.code);
#if BLIT_DEV
            if (e.user.code == static_cast<Sint32>(Wake::kBench)) {  // benchmark timer
                running_ = false;
                break;
            }
#endif
            if (e.user.code == static_cast<Sint32>(Wake::kSyntax)) {  // the syntax worker has new colours
                dirty_ = true;
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kLsp)) {  // the language server has sent something
                lsp().sync_lsp();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kCpp)) {  // a C or C++ tool's results read on a worker
                cpp_take();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kLspFiles)) {  // files the servers watch changed
                lsp().lsp_files_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPlots)) {  // a figure shown by a Python process
                plots().take();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kProjectEnv)) {  // a project's environment: the files waiting for it go on to their servers
                lsp().env_came();  // (and the servers started without it start again)
                lsp_pending_ = true;
                dirty_ = true;
                spack().env_came();  // (what its Spack had to say)
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kWorkbench)) {  // the workbench's tabs (milestone 24)
                workbench_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kShell)) {  // a command from Vim's command line ended
                modal().shell_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kDocs)) {  // the document library has been read
                highlights().library_read();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kHdl)) {  // another machine's design read, or this one's index made again
                hdl().hdl_far_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kKconfig)) {  // idf.py confserver replied, or ended
                kconfig().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kBle)) {  // the BLE helper said something, or ended
                ble().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kDeviceUpdate)) {  // a device's images: its link brought something, or time has passed
                device_updates().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kHostLogic)) {  // the logic run here made a hardware call, or its link changed
                host_logic().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPackets)) {  // a packet's link brought something, or time has passed
                packets().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kScpi)) {  // an instrument answered, logged a reading, or its link ended
                scpi().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kCan)) {  // a CAN bus watched wrote more, or the watch ended
                can_bus().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPower)) {  // the PPK2's helper wrote more, said something, or ended
                ppk2().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPanelPlots)) {  // a plot in a plugin's panel made
                plugins().script_plots_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kSchematic)) {  // a netlist made, or a schematic painted
                hdl().schematic_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kCompare)) {  // workloads listed to compare with, or two compared
                tables().compute_compare_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kDesktop)) {  // a system dialog answered
                desktop().dialogs_done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kGrammar)) {  // a grammar has finished installing, or failed to
                sync_grammars();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kTree)) {  // the file tree has read a folder
                sync_panel();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kFind)) {  // the worker that finds files and text has something
                find_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kScript)) {  // a program a script started has said something, or ended
                script_jobs();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kGit)) {  // git has finished something
                git().sync();
                config_sync().git_news();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kWidest)) {  // a file's widest line has been found
                take_measured();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kMain)) {  // work posted to the main thread
                if (main_.run()) dirty_ = true;
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kRemote)) {  // a connection to another machine, or a file from one, has news
                remote().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kProfile)) {  // a recording of a program has news (or has run a while longer)
                profiling().prof_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kTerm)) {  // a terminal's program has written something, or ended
                term_sync();
                sharing().tick();  // (a terminal shown to a shared session's guests: sent again)
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kDebug)) {  // the debugger has said something
                dbg().debug_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kBuild)) {  // what the working folder builds with has been found
                builds().build_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kMenu)) {  // an item of the menu bar has been clicked
                menu_take();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kWatch)) {  // something changed on disk in the folder worked in
                watch_take();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kSpell)) {  // the spelling of the words on show has been checked
                spelling().take();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPicture)) {  // a picture has been read
                images().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPdf)) {  // a PDF has been read, or a page of one drawn
                pdfs().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kTable)) {  // a table has been read, or its rows ordered, found in or counted
                tables().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPcap)) {  // a capture has been read further, filtered, or a conversation of it followed
                captures().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kWave)) {  // a dump has been read further, a tile of its waves painted, or its view read
                wave_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kFpgaUse)) {  // an FPGA design's modules or trend read, or painted
                fpga_use().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kResults)) {  // what an FPGA build came to has been read
                fpga_runs().sync();
                fpga_use().runs_kept(fpga_runs().runs_kept());
                asic_flow().done();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kTcl)) {  // a Tcl session has said something
                tcl().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kStart)) {  // the tabs each recent folder brings back have been counted
                start_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kJobs)) {  // a batch job submitted, or the queue looked at
                slurm().jobs_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kUpdate)) {  // an hour has passed: a newer release, if a day has
                updates().tick();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kGpuLook)) {  // the status bar's GPU word, looked at again
                gpu_dumps().tick();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kInstance)) {  // a later `blit` has handed files over
                instances().take();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kMarkdown)) {  // a Markdown preview has been drawn
                markdown().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kNotebook)) {  // a notebook's kernel has said something
                notebooks().sync();
                note_run().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kPython)) {  // a project's Python has been found, or debugpy fetched
                python().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kShare)) {  // a shared session has news (appshare.cpp)
                sharing().sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kForward)) {  // a port on another machine reached here has something to say (appforward.cpp)
                forwards().forward_sync();
                break;
            }
            if (e.user.code == static_cast<Sint32>(Wake::kRtt)) {  // a board's RTT: channels found, a server ended, probe-rs's events (apprtt.cpp)
                rtt().sync();
                break;
            }
            break;
        }
        default:
            break;
    }
}

// Typed text into the document: Vim's, or typed as it is.
void App::on_text(const char* text) {
    if (terms().text(text)) return;  // (to a terminal in front)
    if (tool_text(text)) return;     // (to a side panel tab shown as a tab: appreference.cpp)
    if (pdfs().text(text)) return;   // (a PDF's password, or what to find in it: apppdf.cpp)
    if (dbg().debug_console_text(text)) return;  // (the debug console's line: appdebug.cpp)
    if (tcl().text(text)) return;  // (the Tcl console's line: apptcl.cpp)
    if (matlab().console_text(text)) return;  // (MATLAB's command window's line: appmatlabui.cpp)
    const Editor& ed = pane_->doc->ed;
    const u64 cursor = ed.cursor(), size = ed.buf.size(), rev = ed.revision();
    if (cfg_.modal) {  // text, or commands: Vim knows which
        if (vim_->mode() == Vim::kInsert && !ed.multi()) {
            const bool closer = closer_coming(text);
            const u64 line = ed.buf.line_of(ed.sel_min());
            if (pair_text(text)) {  // ("{}" under a bare if, as without Vim: out to it; a closer stepped over: as the cursor moving on, the signature asked again)
                if (closer && ed.buf.size() != size) closer_out(line);
                return lsp().lsp_after_key(SDLK_RIGHT);
            }
        }
        modal().text(text);
        pairs_follow(cursor, size, rev);
        return;
    }
    if (pane_->doc->read_only) return;  // a diff is for reading
    if (vendor_refuse(*pane_->doc)) return;  // (vendored code: said why)
    // (A closer typed at the start of a line takes it a level out, in the same undo step: appedit.cpp.)
    if (ed.multi()) {  // (at every caret; brackets are not closed for them)
        pane_->doc->ed.each_caret([&] {
            const bool closer = closer_coming(text);
            const u64 at = ed.sel_min();
            pane_->doc->ed.insert(text);
            if (closer) closer_out(ed.buf.line_of(at));
        });
        scroll_to_cursor();
        lsp().lsp_typed(text);
        return;
    }
    const bool closer = closer_coming(text);
    if (closer) pane_->doc->ed.begin_group();
    if (const u64 line = ed.buf.line_of(ed.sel_min()); pair_text(text)) {  // (a closer stepped over: nothing typed, the cursor moved on: the signature asked again; or a pair put in)
        if (closer) {
            if (ed.buf.size() != size) closer_out(line);  // ("{}" under a bare if: the brace goes out to it)
            pane_->doc->ed.end_group();
        }
        return lsp().lsp_after_key(SDLK_RIGHT);
    }
    const u64 at = ed.sel_min();
    pane_->doc->ed.insert(text);
    if (closer) {
        closer_out(ed.buf.line_of(at));
        pane_->doc->ed.end_group();
    }
    pairs_follow(cursor, size, rev);
    scroll_to_cursor();
    lsp().lsp_typed(text);
}

void App::on_key(const SDL_KeyboardEvent& k) {
    const bool lone_mod = k.key == SDLK_LSHIFT || k.key == SDLK_RSHIFT || k.key == SDLK_LCTRL || k.key == SDLK_RCTRL || k.key == SDLK_LALT || k.key == SDLK_RALT || k.key == SDLK_LGUI || k.key == SDLK_RGUI;
    if (!command_sending_ && !(script_ && script_->feeding) && !lone_mod) command_input(OpenBy::kKey, chord_text(k.key, k.mod));  // (what opens from here is its doing: appcmduse.cpp)
    script_drop_text_ = false;
    terms().keep_text();  // (only the text a key itself brings is dropped)
    plugins().context_text_clear();
    if (plugins().context_key(k)) return;  // a right click's menu is open (appplugin.cpp)
    if (leader().key(k)) return;  // the leader's menu is open (appleader.cpp)
    if (!find_open_ && colours().key(k)) return;  // the colour picker is open (appcolour.cpp)
    if (!find_open_ && note_tables().typing_key(k)) return;  // a cell of the notes' table is typed in (appnotetable.cpp)
    if (!find_open_ && cell_inputs().key(k)) return;  // the line a cell asks for is typed (appcellinput.cpp)
    if (right_key(k)) return;   // the Outline, History or Messages has the keyboard (appright.cpp)
    if (studio().studio_key(k)) return;  // the run chooser is open (appstudio.cpp)
    if (start_key(k)) return;  // the start screen is showing (appstart.cpp)
    if (script_keys_ && script_context_key(k)) return;  // a mapping of a context's: the panel's, the terminal's ... (applua.cpp)
    const bool boxed = find_open_ || panel_has_keyboard();  // the finder box or the side panel has the keyboard: a tab in front does not
    if (drawer_key(k)) return;  // the drawer's key, a terminal's or not, and Esc in it (appdrawer.cpp)
    if (!boxed) {
        if (preview_key(k)) return;  // Esc in a preview in place of its file (apppreview.cpp)
        if (layout_key(k)) return;  // layout undo, a split maximized or locked: whatever tab is in front (applayout.cpp)
        if (profiling().prof_key(k)) return;   // a profile's tab is in front (appprofile.cpp)
        if (profiling().trace_key(k)) return;  // a trace's (apptrace.cpp)
        if (diagram_tabs().tables_key(k)) return;  // a diagram's tables: Enter, the place a line names (appdiagramview.cpp)
        if (docs().key(k)) return;   // the Docs tab's pages, back and forth (appdocs.cpp)
        if (plots().key(k)) return;  // the Plots tab: [ and ], x, y (appplots.cpp)
        if (pins().key(k)) return;   // the Pins tab: Enter, a, h j k l over the balls (apppins.cpp)
        if (py_tools().key(k)) return;  // the Packages tab: x, i, r (apppytools.cpp)
        if (folder_cmp().key(k)) return;  // a folder compare's: Enter, b, a, r (appcompare.cpp)
        if (device_updates().key(k)) return;  // a device's images: u, l, t, c, b, x, e, r, o (appdeviceupdate.cpp)
        if (ble().key(k)) return;    // a BLE device's tab: Enter, r, w, n (appble.cpp)
        if (farm().key(k)) return;         // the Board farm tab's: Enter, s, c, p, r (appfarm.cpp)
        if (matlab_jobs().key(k)) return;  // MATLAB's pool and batch jobs: Enter, c, o, x, d, b, s, p, r (appmatlabjobs.cpp)
        if (bundles().key(k)) return;      // a debug bundle's: Enter, d (appbundle.cpp)
        if (device_list().key(k)) return;  // the Devices tab's: Enter, x, r, a (appdevices.cpp)
        if (rails().key(k)) return;  // the supply rails: o, v, a, t, 0, l, x, m, e (apprails.cpp)
        if (scpi().key(k)) return;   // an instrument's tab: i, l, x (appscpi.cpp)
        if (packets().key(k)) return;    // the packets' tab: Enter, s, r, x, d, e (apppackets.cpp)
        if (pipelines().key(k)) return;  // a pipeline's steps: Enter, r, s, o (apppipeline.cpp)
        if (bus_timing().key(k)) return; // the bus timing's: Enter, r, o (appbustiming.cpp)
        if (clocks().key(k)) return; // a clock's: Enter, r, o, w, y (appclocks.cpp)
        if (pinouts().key(k)) return; // a pinout card's: o, y (apppinouts.cpp)
        if (can_bus().key(k)) return;    // the CAN bus tab: s sends a frame, x stops watching (appcan.cpp)
        if (gitlab().key(k)) return;  // a GitLab pipeline's: Enter, r, x (appgitlab.cpp)
        if (triggers().key(k)) return;  // a trigger sequence: its rows, t, w, r (apptrig.cpp)
        if (custom_insns().key(k)) return;  // custom instructions, interrupt latency: Enter, e, t, w, r (appcustominsn.cpp, appirqlatency.cpp)
        if (bus_regs().key(k)) return;  // the registers over the bus: Enter, w, r, R, b, s, o, u (appbusregs.cpp)
        if (ila().key(k)) return;    // the ILA tab: a probe's trigger, r, t, p, R (appila.cpp)
        if (fpga_use().key(k)) return;  // the Utilization and Trend tabs: Enter, o, r, c, t (appfpgause.cpp)
        if (fpga_runs().timing_key(k)) return;  // the Timing tab: Enter, gd, g w, g s (apptiming.cpp)
        if (mpi_map().key(k)) return;    // where the MPI ranks wait: h j k l, Enter, b, s, t, c, i (appmpimap.cpp)
        if (flash_wear().key(k)) return; // a flash's wear: h j k l, w, c, t, r (appflashwear.cpp)
        if (kicad_probe().key(k)) return;  // a board's drawing: Tab, /, Enter, t, z, L (appkicadprobe.cpp)
        if (host_logic().key(k)) return;   // the hardware calls' tab: Enter, f, r, k, p, s (apphostlogic.cpp)
        if (sim_compare().key(k)) return;  // a simulator and the board compared: Enter, x, X, l, a, r, b, k, s (appsimcompare.cpp)
        if (devicetree().key(k)) return;   // the devicetree's tabs: Enter, b, a, o, e, p, t, s (appdevicetree.cpp)
        if (asic_flow().key(k)) return;  // the ASIC flow: Enter, f, c, t, o, [ ], F8, r (appasicflow.cpp)
        if (floorplan().key(k)) return;  // the floorplan: h j k l, Enter, c, [ ], m, n, b, / (appfloorplan.cpp)
        if (netlist().key(k)) return;  // a vendor's schematic: h j k l, Enter, a, < >, m, n, t, / (appnetlist.cpp)
        if (fpga_reports().key(k)) return; // a report: Enter, a table, or the word's place in the design (appreport.cpp)
        if (ci().key(k)) return;     // a CI run's tab: Enter, a job's log (appci.cpp)
        if (requests().key(k)) return;  // Cmd+Enter in a .http file: its request sent (appnetpad.cpp)
        if (sql().key(k)) return;    // Cmd+Enter in a .sql file: its statement run on its database (appsql.cpp)
        if (json_trees().key(k)) return;   // a JSON tree's: Enter, za zo zc zR zM, yp, f, F, t (appjson.cpp)
        if (graphics().key(k)) return;     // a graphics capture's tabs: Enter, za zo zc zR zM, ] [, Backspace, p, m, f, s, a, yy (appgraphics.cpp)
        if (messages().key(k)) return;     // a message's tree: Enter, za zo zc zR zM, t, x, d, e, r, yp, yy (appmessages.cpp)
        if (system_log().key(k)) return;    // the system log's: v, f, F, Space, Enter (applog.cpp)
        if (sv().key(k)) return;     // a SystemVerilog view's: a regression, a log, assertions, coverage, registers (appsv.cpp)
        if (container_tabs().key(k)) return;  // the containers tab's: Enter, x, o, s, r, D, i, R (appcontainers.cpp)
        if (forwards().ports_key(k)) return;       // the Ports tab's: Enter, Delete, a (appforward.cpp)
        if (kept_terms().key(k)) return;  // the kept terminals': Enter, Delete, r (appkept.cpp)
        if (refactor_steps().key(k)) return;  // the refactors': Enter, l, e, x, w, n (apprefactorsteps.cpp)
        if (kept_kernels().key(k)) return;  // and the kept kernels' (appkeptkernels.cpp)
        if (machine().key(k)) return;     // the Machine tab's: K, 9K, H, R (appmachine.cpp)
        if (disk_use().key(k)) return;    // the disk use's: Enter, Backspace, r, g, Escape (appdiskuse.cpp)
        if (concept_failures().key(k)) return;  // why a constraint failed: Enter (appconcept.cpp)
        if (passes().key(k)) return;       // the steps of a compiler's passes: ]p, [p, ]c, [c, m, Enter (apppasses.cpp)
        if (hexdiffs().key(k)) return;     // a hex diff's: ]c, [c (apphexdiff.cpp)
        if (refactors().key(k)) return;    // a preview of changes: x, a, ] and [, Enter, Cmd+Enter (apprefactor.cpp)
        if (recovery().key(k)) return;     // recovered text looked over: y, n, Y, N, u, ] and [, Enter, c (apprecovery.cpp)
        if (note_health().key(k)) return;  // the notes' problems: x, a, c, f, r, ] and [, Enter (appnotehealth.cpp)
        if (testing().golden().key(k)) return;  // the tests' changed expected files: y, n, Y, N, u, ] and [, Enter, r (apptestgolden.cpp)
        if (results_key(k)) return;  // a results tab's: ] and [, Enter, dd (appresults.cpp)
        if (assembly().triton_key(k)) return;  // a stage of a Triton kernel's compile: ]p [p (apptriton.cpp)
        if (assembly().isa_key(k)) return;  // an ISA tab's: ]s [s K t a d (appisa.cpp)
        if (assembly().gpukit_key(k)) return;  // hipify's preview: a, w (appgpukit.cpp)
        if (prs().tab_key(k)) return; // a pull request's tab: Enter, a check's run, a file's diff, a comment (apppr.cpp)
        if (markdown().key(k)) return;     // a Markdown preview's (appmarkdown.cpp)
        if (hdl().schematic_key(k)) return;  // a schematic's (appschematic.cpp), before its picture's own keys
        if (sys_canvas().key(k)) return;    // a system of blocks' canvas (appsyscanvas.cpp), before its tab's own keys
        if (axi_compose().key(k)) return;   // G there: its HDL (appaxicompose.cpp)
        if (queue_models().key(k)) return;  // a model of queues' picture: m (appqueues.cpp)
        if (memory_maps().key(k)) return;  // a memory map's picture: a r c x J K w (appmemmap.cpp)
        if (diagram_runs().key(k)) return;  // a state machine's run (appdiagramrun.cpp), before its tab's own keys
        if (diagram_tabs().key(k)) return;  // a diagram tab's (appdiagramview.cpp), before its picture's own keys
        if (images().key(k)) return;  // an image file's (appimage.cpp)
        if (pdfs().key(k)) return;    // a PDF's (apppdf.cpp)
        if (tables().key(k)) return;  // a table's (apptable.cpp)
        if (captures().key(k)) return;  // a packet capture's, and a conversation's of one: x, Enter (apppcap.cpp)
        if (wave_key(k)) return;   // a dump's waves' (appwave.cpp)
        if (tool_key(k)) return;   // a side panel tab shown as a tab (appreference.cpp)
        // Ctrl+` and Ctrl+Shift+`, the terminals' split (appterm.cpp's commands), are never a terminal's own keys.
        if (k.key == SDLK_GRAVE && (k.mod & SDL_KMOD_CTRL) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) && command_key(k)) {
            terms().drop_text();
            return;
        }
        // Ctrl+Shift+G, the Git tab, is not the terminal's either (apppanel.cpp's commands).
        if (kMac && k.key == SDLK_G && (k.mod & SDL_KMOD_CTRL) && (k.mod & SDL_KMOD_SHIFT) && !(k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) && pane_->doc->term &&
            command_key(k))
            return;
        // While a debug session is under way, the keys of the debugger's
        // steps (F5 to F7, F10, F11, with Shift or Cmd, or those init.lua
        // gives them) are its, in a terminal too: a build's output tab often
        // has the keyboard when a breakpoint is met.
        if (pane_->doc->term && dbg().debug_running() && debug_step_key(k) && command_key(k))
            return;
        if (embedded().macro_key(k)) return;  // a serial tab's macro's key (appemb.cpp)
        if (terms().key(k)) return;   // a terminal's tab is in front (appterm.cpp)
        if (dbg().debug_console_key(k)) return;  // the debug console's (appdebug.cpp)
        if (tcl().key(k)) return;            // the Tcl console's (apptcl.cpp)
        if (matlab().console_key(k)) return; // MATLAB's command window's (appmatlabui.cpp)
        if (dbg().debug_fault_key(k)) return;    // the fault report's (appdebug.cpp)
        if (dbg().debug_waves_key(k)) return;    // the GPU's waves' (appdebug.cpp)
        if (gpu_dumps().dump_key(k)) return;       // a GPU dump's (appgpu.cpp)
        if (debug().periph_key(k)) return;   // the peripherals' (appdebug.cpp)
        if (debug().live_key(k)) return;     // the live watch's (debugger.cpp)
        if (kconfig().key(k)) return;        // the Kconfig view (appkconfig.cpp)
        if (cubemx().key(k)) return;       // a CubeMX project's pins (appioc.cpp)
        if (stack_depth().key(k)) return;          // the stack depth (appstack.cpp)
        if (rtos().key(k)) return;           // the RTOS's kernel objects (apprtos.cpp)
        if (testing().stress_key(k)) return;  // a test stressed: its failures' seeds (appteststress.cpp)
        if (git_absorb().key(k)) return;     // staged changes and the commits they go into (appgitabsorb.cpp)
        if (range_diff().key(k)) return;     // two versions of a branch compared (apprangediff.cpp)
        if (comparison().key(k)) return;     // two versions built and tested in copies (appcomparerun.cpp)
        if (stream_health().key(k)) return;  // what the board's streams lost (appstreamhealth.cpp)
        if (embedded().key(k)) return;            // the GPIO and clock tree tabs (appemb.cpp)
        if (pio().key(k)) return;            // the PIO tab (apppio.cpp)
        if (bram().key(k)) return;           // a memory file's rows (appbram.cpp)
        if (chip().key(k)) return;           // a chip's interrupts and DMA rings (appchip.cpp)
        if (mpi().key(k)) return;            // the MPI ranks' output: f, Enter, a, s, o, r, w, m (appmpi.cpp)
        if (mpi_values().key(k)) return;     // a variable across them: e, Enter, p, c (appmpivalues.cpp)
        if (precision().key(k)) return;      // a line of the precision report (appprecision.cpp)
        if (step_check().key(k)) return;     // the first step whose result changes (appstepcheck.cpp)
        if (specs().key(k)) return;          // a specification's report (appspec.cpp)
        if (script_debug().key(k)) return;   // the scripts' events: a function's line, a pause (appscriptdebug.cpp)
        if (debug_data().key(k)) return;     // the vector registers' lanes, a log point's line (appdebugdata.cpp)
        if (rv_play().key(k)) return;        // the model core's: s, b, c, t, e, m, p, r, Enter (apprvplay.cpp)
        if (floats().key(k)) return;         // a floating-point value's bits: t, r, d, ~ (appfloats.cpp)
        if (regs().key(k)) return;           // two memory snapshots compared (appregs.cpp)
        if (itrace().key(k)) return;         // an instruction trace (appitrace.cpp)
        if (board_tools().table_key(k)) return;    // a board's option bytes or eFuses (appactions.cpp)
        if (hex_key(k)) return;              // the hex view's n and N, after "Find bytes" (apphex.cpp)
        if (binary().key(k)) return;         // the binary inspector's (appbinary.cpp)
        if (note_plan().key(k)) return;      // the notes' time grid's (appnoteplan.cpp)
        if (note_tables().key(k)) return;    // the notes' table's (appnotetable.cpp)
        if (audio().key(k)) return;          // a sound's (appaudio.cpp)
        if (shaders().key(k)) return;        // a live shader's (appshader.cpp)
        if (heap_map().key(k)) return;       // a heap's map (appheapmap.cpp)
        if (kanban().key(k)) return;         // the project board's (appkanban.cpp)
    }
    if (script_keys_ && script_key(k)) return;  // a mapping of a script's has it (applua.cpp)
    if (!find_open_ && !panel_has_keyboard() && ctrl_x_key(k)) return;  // Ctrl-X Ctrl-F in Vim's Insert mode: a path completed
    if (!find_open_ && !panel_has_keyboard() && doc_comments().key(k)) return;  // Enter after /** or """: a documentation comment (appdoccomment.cpp)
    if (!find_open_ && !panel_has_keyboard() && pair_key(k)) return;  // Backspace or Enter between a pair
    if (!boxed && drawer_text_key(k)) return;  // and in a text in the drawer (appdrawer.cpp)
    if (!boxed && peek_key(k)) return;  // Esc in a peek's box: it closes (apppeek.cpp)
    if (modal().owns_key(k)) {  // (Ctrl+W, Ctrl+V, Ctrl+O ... in the text, with modes on: Vim's before the editor's, where Ctrl is both)
        modal().key(k);
        return;
    }
    if (!find_open_ && lsp().lsp_overload_key(k)) return;  // (Option+Up/Down while a signature with overloads shows: before Move the line)
    if (!find_open_ && note_live().move_key(k)) return;  // Option+Up and Down in a note's list: the item (appnotelive.cpp)
    if (const JumpFrom from = jump_from(); !find_open_ && !panel_owns_key(k) && command_key(k)) {  // the keys of the commands the areas add (BLIT_COMMANDS)
        if (k.key == SDLK_F8) jump_if_moved(from);  // (a problem gone to: Ctrl+- comes back from it)
        return;
    }
    // (Ctrl++ is Ctrl+Shift+= on most keyboards: the zoom's, below.)
    if (!boxed && pane_->doc->term && k.key != SDLK_EQUALS && !command_has_key(k) && terms().spare_key(k)) return;
    command_key_elsewhere(k);  // (one of the commands' keys that is handled below: counted as that command)
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const bool cmd = k.mod & kCmd;
    const i64 page = std::max(1, visible_rows() - 1);
    if (k.key == SDLK_ESCAPE && script_) script_close_floats();
    // Esc with nothing else to stop (Normal mode with nothing typed, or no
    // modes): the messages' boxes shut too (an offer on one stays in the
    // Messages list). It still goes on to do what it does.
    if (k.key == SDLK_ESCAPE && script_ && !find_open_ && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) &&
        (!cfg_.modal || (vim_->mode() == Vim::kNormal && !vim_->pending() && vim_->showcmd().empty())))
        toasts_dismiss();

    if ((find_open_ || cmd || (kCtrlShared && (k.mod & SDL_KMOD_ALT))) && find_key(k)) return;  // the box that finds things is open, or this opens it
    if (const JumpFrom from = jump_from(); panel_key(k)) {  // the side panel had the keyboard, or it was one of its shortcuts
        jump_if_moved(from);
        return;
    }
    if (splits_key(k)) return; // a new split, or the keyboard to another one
    if (tabs_key(k)) return;   // a new tab, another tab, this tab closed
    if (k.key == SDLK_ESCAPE && snippets().active()) snippets().end();  // (Esc ends a snippet, and does what it does)
    // Esc with more carets than one leaves the primary alone (with Vim, in Normal mode).
    if (k.key == SDLK_ESCAPE && (pane_->doc->ed.multi() || (cfg_.modal && vim_->placed() != ~0ull)) && (!cfg_.modal || (vim_->mode() == Vim::kNormal && !vim_->pending() && vim_->showcmd().empty()))) {
        if (cfg_.modal) vim_->end_carets(pane_->doc->ed);  // (kept for gQ and ]C)
        else pane_->doc->ed.clear_carets();
        dirty_ = true;
        return;
    }
    // With Vim, Esc is Vim's whatever else is open: it shuts the popups too.
    if (cfg_.modal && k.key == SDLK_ESCAPE) {
        lsp().lsp_close(LspFeature::kPopAll);
        if (modal().key(k)) return;
    }
    if (jump_key(k)) return;   // back or forward through the jumps, in any mode
    if (lsp().lsp_key(k)) return;    // a popup, or a language-server command, took it
    if (snippets().key(k)) return;  // Tab: a snippet's next stop, or one's own put in (appsnippet.cpp)
    if (note_live().key(k)) return;  // Tab and Return in a note's list or table (appnotelive.cpp)
    if (notebooks().key(k)) return;       // Shift+Return in a notebook: its cell run (appnotebook.cpp)
    if (note_run().key(k)) return;        // and in a note's cell (appnoterun.cpp)
    if (cmd && (k.mod & SDL_KMOD_ALT) && k.key == SDLK_B) return git().command("blame", {});
    if (cfg_.modal) {
        // Tab on a ":set" line completes the setting's name, then its value (applua.cpp).
        if (k.key == SDLK_TAB && vim_->mode() == Vim::kCommand && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && (set_complete(shift ? -1 : 1) || modal().complete(shift ? -1 : 1))) return;
        // The application's shortcuts for the clipboard, undo and select
        // all are Vim commands when Vim is not in Insert mode, so that they
        // act on what Visual mode has selected and leave the cursor where
        // Vim would.
        vim_attach();
        const bool typing = vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace;
        if (cmd && !typing && vim_->mode() != Vim::kCommand) {
            const char* keys = nullptr;
            switch (k.key) {
                case SDLK_C: keys = vim_->visual() ? "\"+y" : "\"+yy"; break;
                case SDLK_X: keys = vim_->visual() ? "\"+d" : "\"+dd"; break;
                case SDLK_V: keys = vim_->visual() ? "\"+p" : "\"+P"; break;
                case SDLK_Z: keys = shift ? "<C-r>" : "u"; break;
                case SDLK_Y: keys = "<C-r>"; break;
                case SDLK_A: keys = "ggVG"; break;
                default: break;
            }
            if (keys) {
                vim_->keys(pane_->doc->ed, keys);
                return vim_after(Vim::kHandled);
            }
        }
        // On the : or / line they are that line's: the clipboard's first line
        // is put on it (as Ctrl-R + does), and no other of them changes the
        // file behind it.
        const bool on_line = vim_->mode() == Vim::kCommand && !(k.mod & SDL_KMOD_ALT);
        if (cmd && !shift && on_line && k.key == SDLK_V) {
            vim_->keys(pane_->doc->ed, "<C-r>+");
            return vim_after(Vim::kHandled);
        }
        // Outside Insert mode the text is Vim's to change: the application's
        // chord on a key that edits (Cmd+Return, Cmd+Backspace, Cmd+Delete;
        // Ctrl's off a Mac) changes nothing, the same on every system.
        if (cmd && !typing && vim_->mode() != Vim::kCommand &&
            (k.key == SDLK_BACKSPACE || k.key == SDLK_DELETE || k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER))
            return;
        if (modal().key(k)) return;
        if (cmd && on_line && (k.key == SDLK_X || k.key == SDLK_Z || k.key == SDLK_Y || k.key == SDLK_A)) return;
        if (!typing && (k.mod & (SDL_KMOD_GUI | SDL_KMOD_CTRL | SDL_KMOD_ALT)) &&
            (k.key == SDLK_BACKSPACE || k.key == SDLK_DELETE || k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER || k.key == SDLK_TAB))
            return;  // (a chord Vim did not take: not the plain editor's either)
    }
    // A tab that shows a diff can be read, searched with the eyes and copied from.
    // (Vendored code too, until allowed: the key is refused, and why said.)
    const bool fixed = pane_->doc->read_only || pane_->doc->vendor_locked();
    if (fixed && cmd && (k.key == SDLK_V || k.key == SDLK_X || k.key == SDLK_Z || k.key == SDLK_Y)) return (void)vendor_refuse(*pane_->doc);
    if (fixed && (k.key == SDLK_BACKSPACE || k.key == SDLK_DELETE || k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER || k.key == SDLK_TAB)) return (void)vendor_refuse(*pane_->doc);
    if (cmd) {
        // Whatever these do, the popups were about the text as it was.
        if (k.key == SDLK_V || k.key == SDLK_X || k.key == SDLK_Z || k.key == SDLK_Y || k.key == SDLK_A) lsp().lsp_close(LspFeature::kPopAll);
        switch (k.key) {
            case SDLK_A:
                pane_->doc->ed.clear_carets();
                pane_->doc->ed.select_all();
                dirty_ = true;
                return;
            case SDLK_C:
            case SDLK_X:
                if (pane_->doc->ed.multi()) {  // what each caret has selected, a line each
                    std::string text;
                    std::vector<std::string> pieces;
                    if (!carets_text(&text, &pieces)) {
                        if (!carets_lines_text(&text, &pieces)) return;
                        clip_set(text, std::move(pieces), true);
                        if (k.key == SDLK_X) lines_delete();
                        return;
                    }
                    clip_set(text, std::move(pieces));
                    if (k.key == SDLK_X) pane_->doc->ed.each_caret([&] {
                        if (pane_->doc->ed.has_selection()) pane_->doc->ed.backspace();
                    });
                    scroll_to_cursor();
                } else if (pane_->doc->ed.has_selection()) {
                    clip_set(pane_->doc->ed.selection_text());
                    if (k.key == SDLK_X) {
                        pane_->doc->ed.backspace();
                        scroll_to_cursor();
                    }
                } else {  // (nothing selected: the cursor's line)
                    std::string text;
                    std::vector<std::string> pieces;
                    if (!carets_lines_text(&text, &pieces)) return;
                    clip_set(text, {}, true);
                    if (k.key == SDLK_X) lines_delete();
                }
                return;
            case SDLK_V: {
                if (picture_links().paste()) return;  // (a picture, into Markdown: its file made beside it, and linked)
                if (const std::string t = clip_get(); !t.empty()) paste_text(*pane_->doc, t);  // (prompts off; lines to the cursor's indentation, if asked)
                scroll_to_cursor();
                return;
            }
            case SDLK_Z:
                if (shift ? pane_->doc->ed.redo() : pane_->doc->ed.undo()) scroll_to_cursor();
                return;
            case SDLK_Y:
                if (pane_->doc->ed.redo()) scroll_to_cursor();
                return;
            case SDLK_S: save_key(); return;  // (formatted first off the main thread, with format.on_save)
            case SDLK_N:  // a new file (the file tree, with the keyboard, has had Cmd+N first: a new file there)
                if (shift || (k.mod & SDL_KMOD_ALT)) break;
                tab_new();
                return;
            case SDLK_Q: request_quit(); return;
            case SDLK_COMMA: settings_open(); return;
            case SDLK_EQUALS: zoom(1); return;
            case SDLK_MINUS: zoom(-1); return;
            case SDLK_0: zoom(0); return;
            default: break;
        }
    }

    switch (k.key) {  // (the keys below, at every caret)
        case SDLK_LEFT: case SDLK_RIGHT: case SDLK_UP: case SDLK_DOWN: case SDLK_HOME: case SDLK_END: case SDLK_PAGEUP: case SDLK_PAGEDOWN:
        case SDLK_BACKSPACE: case SDLK_DELETE: case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_TAB: break;
        default: return;
    }
    // (Cmd+Up and Cmd+Down, the text's ends, leave one caret there.)
    if (kMac && cmd && (k.key == SDLK_UP || k.key == SDLK_DOWN)) pane_->doc->ed.clear_carets();
    pane_->doc->ed.each_caret([&] { edit_key(k, page); });
    scroll_to_cursor();
    lsp().lsp_after_key(k.key);
}

// A key that moves or edits, at the caret (on_key runs it at each).
void App::edit_key(const SDL_KeyboardEvent& k, i64 page) {
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const bool cmd = k.mod & kCmd;
    const bool word = k.mod & kWord;
    if (pane_->doc->ed.multi() == false && pair_key(k)) return;
    switch (k.key) {
        case SDLK_LEFT:
            if (kMac && cmd) pane_->doc->ed.home(shift);
            else if (word) pane_->doc->ed.word_left(shift);
            else pane_->doc->ed.left(shift);
            break;
        case SDLK_RIGHT:
            if (kMac && cmd) pane_->doc->ed.end(shift);
            else if (word) pane_->doc->ed.word_right(shift);
            else pane_->doc->ed.right(shift);
            break;
        case SDLK_UP:
            if (kMac && cmd) pane_->doc->ed.doc_start(shift);
            else pane_->doc->ed.up(shift);
            break;
        case SDLK_DOWN:
            if (kMac && cmd) pane_->doc->ed.doc_end(shift);
            else pane_->doc->ed.down(shift);
            break;
        case SDLK_HOME:
            if (!kMac && cmd) pane_->doc->ed.doc_start(shift);
            else pane_->doc->ed.home(shift);
            break;
        case SDLK_END:
            if (!kMac && cmd) pane_->doc->ed.doc_end(shift);
            else pane_->doc->ed.end(shift);
            break;
        case SDLK_PAGEUP: pane_->doc->ed.vertical(-page, shift); break;
        case SDLK_PAGEDOWN: pane_->doc->ed.vertical(page, shift); break;
        case SDLK_BACKSPACE:
            if (kMac && cmd) {
                pane_->doc->ed.home(true);
                pane_->doc->ed.backspace();
            } else if (word) {
                pane_->doc->ed.backspace_word();
            } else if (const u32 step = indent_step(); !pane_->doc->indent_tabs) {
                pane_->doc->ed.backspace_indent(step);  // (in an indent of spaces: a level)
            } else {
                pane_->doc->ed.backspace();
            }
            break;
        case SDLK_DELETE:
            if (word) pane_->doc->ed.delete_word();
            else pane_->doc->ed.del();
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: enter_indent(); break;
        case SDLK_TAB: {  // the file's indentation: a tab, or spaces to the next level
            Editor& ed = pane_->doc->ed;
            const u32 step = indent_step();
            if (pane_->doc->indent_tabs) {
                ed.insert("\t");
                break;
            }
            const u64 at = ed.sel_min();
            ed.insert(std::string(step - ed.col_between(ed.buf.line_start(ed.buf.line_of(at)), at) % step, ' '));
            break;
        }
        default: break;
    }
}

// The wheel scrolls what the mouse is over, whichever split has the keyboard.
void App::on_wheel(const SDL_MouseWheelEvent& w) {
    if (find_open_ && find_wheel(w)) return;   // the box that finds things is open: its list turns
    if (chrome_here() && panel_wheel(w)) return;  // the mouse is over the side panel
    if (chrome_here() && right_wheel(w)) return;  // or the right strip's tool window
    if (chrome_here() && lab_wheel(w)) return;   // or the Inspector
    if (drawer_wheel(w)) return;             // or the drawer
    if (profiling().prof_wheel(w)) return;   // or over a profile's tab
    if (profiling().trace_wheel(w)) return;  // or a trace's
    if (markdown().wheel(w)) return;     // or a Markdown preview
    if (images().wheel(w)) return;  // or an image file's tab
    if (pdfs().wheel(w)) return;    // or a PDF's
    if (tables().wheel(w)) return;  // or a table's
    if (captures().wheel(w)) return;  // or a packet capture's
    if (note_plan().wheel(w)) return;  // or the notes' time grid
    if (note_tables().wheel(w)) return;  // or their table
    if (audio().wheel(w)) return;   // or a sound's
    if (heap_map().wheel(w)) return;  // or a heap's map
    if (kanban().wheel(w)) return;  // or the project board's
    if (wave_wheel(w)) return;   // or a dump's waves'
    if (tool_wheel(w)) return;   // or a side panel tab shown as a tab
    if (term_wheel(w)) return;   // or a terminal's
    Pane* const focused = pane_;
    if (mouse_x_ >= 0)
        if (Pane* over = pane_at(static_cast<int>(mouse_x_ * density_), static_cast<int>(mouse_y_ * density_))) pane_ = over;
    wheel_pane(w);
    pane_ = focused;
}

void App::wheel_pane(const SDL_MouseWheelEvent& w) {
    if (tabs_wheel(w)) return;   // over the tab bar
    lsp().lsp_close(LspFeature::kPopHover);        // a hover popup belongs to where the mouse was
    if (w.x != 0) measure_widest();  // sideways: how far is there to go?
    // SDL reports whole notches for wheels and fractions for touchpads.
    // A fraction puts us in 1:1 pixel mode for a moment, so the odd whole
    // value inside a touchpad gesture is not mistaken for a notch.
    const u64 now = now_ns();
    if (w.x != std::floor(w.x) || w.y != std::floor(w.y)) precise_until_ns_ = now + kPreciseWindowNs;
    if (now < precise_until_ns_) {
        // The view follows the fingers exactly (and, on a Mac, the glide
        // the system adds after they lift), and stops at the text's edges.
        const double unit = 10.0 * scale_;
        auto move = [&](double& pos, double& target, double delta, double limit) {
            if (delta != 0) pos = target = std::clamp(target + delta, 0.0, limit);
        };
        move(pane_->scroll_y, pane_->target_y, -w.y * unit, max_scroll_y());
        move(pane_->scroll_x, pane_->target_x, w.x * unit, max_scroll_x());
        if (pane_->scroll_x != pane_->target_x || pane_->scroll_y != pane_->target_y) animating_ = true;  // (never cleared here: another split may be on its way)
    } else {
        pane_->target_y -= w.y * cfg_.scroll_lines * text_ch();
        pane_->target_x += w.x * cfg_.scroll_lines * text_cw();
        clamp_scroll();
        animating_ = true;
    }
    dirty_ = true;
}

// Puts the middle of the scroll thumb at window y (window coordinates).
void App::drag_thumb(float y) {
    const double my = max_scroll_y();
    if (my <= 0) return;
    const double h = view_h();
    const double th = std::max(24.0 * scale_, h * (h / (my + h)));
    const double frac = std::clamp((y * density_ - pane_->text_y - th / 2) / std::max(1.0, h - th), 0.0, 1.0);
    pane_->scroll_y = pane_->target_y = frac * my;  // (animating_ left as it is: another split may be on its way)
    dirty_ = true;
}

void App::on_mouse_down(const SDL_MouseButtonEvent& b) {
    if (b.button == SDL_BUTTON_RIGHT && b.y * density_ >= pane_->text_y) return plugins().editor_context(b.x, b.y);  // its menu (appplugin.cpp)
    if (b.button == SDL_BUTTON_MIDDLE && b.x * density_ >= pane_->text_x && b.y * density_ >= pane_->text_y && clip_primary_paste(offset_at_point(b.x, b.y))) return;  // (Linux: PRIMARY pasted there)
    if (b.button != SDL_BUTTON_LEFT) return;
    if (lsp().lsp_click(b.x, b.y, SDL_GetModState() & kCmd)) return;
    if (minimap_mouse(b.x, b.y, true)) return;  // the minimap: the view goes there (appminimap.cpp)
    // The strip along the right edge is the scroll bar.
    if (max_scroll_y() > 0 && b.x * density_ >= pane_->x1 - 12 * scale_) {
        dragging_thumb_ = true;
        drag_thumb(b.y);
        return;
    }
    text_press_ = true;
    // (A note shown live: a click's second press is where the first was,
    // though its line is as it is written by then. A task's box is ticked.)
    const Wrap* const wrap = wrap_on();
    const bool live = wrap && wrap->look() && b.x * density_ >= pane_->text_x;
    if (live && b.clicks == 1) {
        const i64 y = std::llround(pane_->scroll_y) + static_cast<i64>(b.y * density_) - pane_->text_y;
        if (y >= 0 && note_live().click(pane_->id, *wrap, static_cast<u64>(y / text_ch()), (b.x * density_ - pane_->text_x - pad_x_) / text_cw())) return;
    }
    const u64 off = live && b.clicks > 1 ? pane_->doc->ed.cursor() : offset_at_point(b.x, b.y);
    const SDL_Keymod mods = SDL_GetModState();
    if ((mods & SDL_KMOD_ALT) && !(mods & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) && b.clicks == 1 && b.x * density_ >= pane_->text_x) {
        caret_click(b.x, b.y, false);  // a caret more (or one fewer); a drag from here, a column of them
        column_drag_ = true;
        return;
    }
    if (pane_->doc->refactor && b.x * density_ >= pane_->text_x && refactors().click(off)) return;  // (a checkbox of a preview's)
    if (b.button == SDL_BUTTON_LEFT && b.x * density_ >= pane_->text_x && binary().click(off, b.clicks)) return;  // (a tab of the binary inspector's)
    if (b.x * density_ >= pane_->text_x && recovery().click(off)) return;  // (a button of the recovered text's)
    if (b.button == SDL_BUTTON_LEFT && b.x * density_ >= pane_->text_x && note_health().click(off)) return;  // (a checkbox of the notes' problems')
    if (b.x * density_ >= pane_->text_x && testing().golden().click(off)) return;  // (a button of the changed expected files')
    if (!(mods & SDL_KMOD_SHIFT)) pane_->doc->ed.clear_carets();
    if (b.x * density_ < pane_->text_x) {  // on a line's number: the whole line
        pane_->doc->ed.select_line(off);
    } else if (b.clicks == 2) {
        pane_->doc->ed.select_word(off);
    } else if (b.clicks >= 3) {
        pane_->doc->ed.select_line(off);
    } else {
        pane_->doc->ed.move_to(off, SDL_GetModState() & SDL_KMOD_SHIFT);
        dragging_ = true;
    }
    dirty_ = true;
}

void App::on_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (dragging_thumb_) return drag_thumb(m.y);
    if (minimap_drag_) {
        minimap_mouse(m.x, m.y, false);
        return;
    }
    if (column_drag_) {
        caret_click(m.x, m.y, true);
        scroll_to_cursor();
        return;
    }
    if (!dragging_) {
        // Hover text is for the split the language server is in.
        const int px = static_cast<int>(m.x * density_), py = static_cast<int>(m.y * density_);
        if (pane_at(px, py) == pane_ && py >= pane_->text_y) lsp().lsp_mouse(m.x, m.y);
        else lsp().lsp_close(LspFeature::kPopHover);
        return;
    }
    pane_->doc->ed.move_to(offset_at_point(m.x, m.y), true);
    scroll_to_cursor();
}

// The theme's palette with the inks values are shown in (look.hpp's
// kInkValue*) in place of the syntax colours: the theme's own colours for
// numbers, strings, constants and types, so a value reads as it would in
// the code; a pointer and what is quiet a step toward the background.
void App::value_palette(float out[32][4]) const {
    std::memcpy(out, theme_.palette, sizeof theme_.palette);
    const ThemeColors& tc = cfg_.theme(dark());
    auto set = [&](u32 ink, const Rgb& c) { out[ink][0] = c.r, out[ink][1] = c.g, out[ink][2] = c.b, out[ink][3] = 1; };
    auto mix = [&](u32 ink, const float* a, const float* b, float k) {
        for (int i = 0; i < 3; ++i) out[ink][i] = a[i] + (b[i] - a[i]) * k;
        out[ink][3] = 1;
    };
    auto same = [](const Rgb& a, const Rgb& b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    const Rgb fg = tc.foreground;
    const Rgb num = tc.syntax_color("number"), str = tc.syntax_color("string"), con = tc.syntax_color("boolean"), typ = tc.syntax_color("type");
    set(kInkValueNumber, same(num, fg) ? tc.info : num);
    set(kInkValueString, same(str, fg) ? tc.hint : str);
    set(kInkValueConst, same(con, fg) ? (same(num, fg) ? tc.warning : num) : con);
    set(kInkValueType, same(typ, fg) ? tc.muted : typ);
    mix(kInkValueType, out[kInkValueType], theme_.popup_bg, 0.3f);  // (a type is quieter than a value)
    set(kInkValuePlain, fg);
    mix(kInkValueAddress, theme_.palette[kInkMuted], theme_.fg, 0.25f);
    std::memcpy(out[kInkValueChanged], theme_.palette[kInkChanged], sizeof out[0]);
    std::memcpy(out[kInkValueQuiet], theme_.palette[kInkMuted], sizeof out[0]);
}

void App::loop() {
    while (running_) loop_once(-1);
}

// One turn of the main loop: what has happened taken in (waited for, when
// nothing is due, up to block_ms: -1 as long as it takes, 0 not at all),
// the timers and the workers' news, the scroll and effects stepped, and a
// frame drawn if one is due. Whether anything happened: an event, or a
// frame. (The tests' waits run it too, so that waiting for one thing lets
// everything else go on as it does for a person: App::settle_until.)
bool App::loop_once(int block_ms) {
    SDL_Event e;
    bool happened = false;
    if (dirty_ || animating_ || fx_moving_) {
        while (SDL_PollEvent(&e)) handle_timed(e), happened = true;
        // (While frames follow one another, a cursor gliding, a box fading,
        // a spinner: the mouse's hover and the Inspector's question still
        // come when they are due, not once everything has stopped moving.)
        {
            const perf::Scope lsp_time(perf::kLsp);
            lsp().lsp_tick();
        }
        lab_tick();
    } else {
        // Idle: block here, using no CPU, until something happens, or
        // until the mouse has rested long enough for a hover popup, or a
        // scroll thumb has been left alone long enough to fade.
        int wait = -1;
        for (const int ms : {device_wait_ms(), landing_wait_ms(), lsp().lsp_wait_ms(), git().wait_ms(), fx_wait_ms(), minimap_wait_ms(), spelling().wait_ms(), watch_wait_ms(), notebooks().wait_ms(), note_run().wait_ms(), proj_boxes().wait_ms(), profiles_wait_ms(), build_wait_ms(), tcl().wait_ms(), snap_wait_ms(), autosave_wait_ms(), terms().guess_wait_ms(), ila().wait_ms(), lab_wait_ms(), leader().wait_ms(), right_wait_ms(), exits().wait_ms(), signatures().wait_ms(), notes_here().wait_ms(), note_queries().wait_ms(), sql().wait_ms(), requests().wait_ms(), pipelines().wait_ms(), scratchpad().wait_ms(), matlab().wait_ms(), matlab_code().wait_ms(), embedded().wait_ms(), device_list().wait_ms(), farm().wait_ms(), matlab_jobs().wait_ms(), perf_wait_ms(), hardware_wait_ms(), keys_wait_ms(), script_ ? script_wait_ms() : -1, script_ ? script_marks().wait_ms() : -1, script_docs().wait_ms(), hdl().cdc_wait_ms(), arch().wait_ms(), debug_data().wait_ms(), mpi().wait_ms(), mpi_values().wait_ms(), script_debug().wait_ms(), refactor_steps().wait_ms(), messages().wait_ms(), system_log().wait_ms(), jobs_wait_ms()})
            if (ms >= 0 && (wait < 0 || ms < wait)) wait = ms;
        if (block_ms >= 0 && (wait < 0 || block_ms < wait)) wait = block_ms;
        bool got = false;
        {
            const perf::Scope idle(perf::kIdle);
            got = wait < 0 ? SDL_WaitEvent(&e) : SDL_WaitEventTimeout(&e, wait);
        }
        if (got) {
            handle_timed(e);
            happened = true;
            while (SDL_PollEvent(&e)) handle_timed(e);
        }
        device_tick();  // (no device: tried again; no image of the window had: a frame tried again)
        {
            const perf::Scope lsp_time(perf::kLsp);
            lsp().lsp_tick();
        }
        {
            const perf::Scope files_time(perf::kFiles);
            git().tick();
        }
        notes().folders_check();
        fx_tick();
        if (minimap_due_ns_ && now_ns() >= minimap_due_ns_) dirty_ = true;
        if (terms().guesses_due(now_ns())) dirty_ = true;  // (guesses whose echo has not come: gone)  // (typing has paused: the minimap made again)
        if (landing_wait_ms() == 0) windows_tick();
        if (spelling().wait_ms() == 0) dirty_ = true;  // (and the words on show checked)
        {
            const perf::Scope files_time(perf::kFiles);
            watch_tick();  // (what changed on disk has settled: the open files and git looked at)
            snap_tick();   // (typed into a while ago: the unsaved text kept)
        }
        kept_kernels().tick();  // (the files opened since: a kernel of theirs that went on without blit)
        notebooks().tick();     // (a running cell's outputs since the model was last given them)
        note_run().tick();      // (and a note's)
        cell_inputs().tick();   // (a cell that asks for a line: its box)
        cell_sliders().tick();  // (a cell whose slider was moved while its kernel was busy)
        proj_boxes().tick();   // (typing paused in a function with projection boxes: its example run again)
        profiles_tick();       // (a profile's time begun or ended)
        if (build_wait_ms() == 0) dirty_ = true;  // (a long task's time on show: drawn with its next second)
        if (const u64 s = now_ns() / 1'000'000'000ull; jobs_wait_ms() >= 0 && std::exchange(jobs_drawn_s_, s) != s) dirty_ = true;  // (a running job's)
        triggers().tick();  // (a place in the waves gone to, once they are read)
        custom_insns().tick();  // (the same)
        ila().tick();    // (the wait for an ILA's trigger: its next second on show)
        if (tcl().wait_ms() == 0) tcl().fill(false);  // (a Tcl command's time running: its next second on show)
        lab_tick();    // (the USB devices looked at again; the cursor's symbol asked about)
        right_tick();  // (the docked Outline asked again after an edit; History read again)
        matlab().tick();  // (the MATLAB kept running: ready, or not wanted for a while)
        scratchpad().tick();  // (typing paused in the scratchpad: saved)
        requests().tick();  // (a conversation's silence, its tab written again)
        pipelines().tick();  // (the pipeline followed: typed in, or its page closed)
        if (matlab_code().wait_ms() == 0) dirty_ = true;  // (a MATLAB file typed in: checked again)
        if (sql().wait_ms() == 0) dirty_ = true;  // (and the .sql file typed in)
        if (system_log().wait_ms() == 0) dirty_ = true;  // (a log's lines that came just after it was drawn)
        if (hdl().cdc_wait_ms() == 0) dirty_ = true;  // (and the HDL source typed in: its signals' domains)
        if (signatures().wait_ms() == 0) dirty_ = true;  // (and the declarations that go with this file's definitions)
        notes_here().tick();  // (the cursor at rest: the notes about where it is)
        if (exits().wait_ms() == 0) dirty_ = true;   // (typing paused: the function's exits found again)
        if (leader().wait_ms() == 0) dirty_ = true;  // (a prefix of Vim's has waited: what can follow it shown)
        if (perf_wait_ms() == 0) dirty_ = true;  // (the performance HUD: its figures drawn again, twice a second)
    }
    autosave_tick();  // (editor.autosave: a file left, or not typed in for a while, saved)
    use_note();      // (a file come to the front since: counted for Go to file's ranking)
    installs().sync();  // (a program found missing since: offered)
    a11y_sync();     // (a screen reader told what has the keyboard now: appdesktop.cpp)
    embedded().tick();  // (a Lua decoder's bytes given to it, macros sent every so often, the DMA check's worker done: appemb.cpp)
    packets().sync(); // (the packets' file read again, their devices let go of with their tab)
    device_updates().sync(); // (a device let go of, its tab closed)
    flash_wear().sync(); // (and a flash's wear)
    mpi_map().sync();   // (and where the MPI ranks wait)
    flash_dump().tick(); // (a connected board looked at for a crash dump in its flash)
    netlist().sync();   // (a vendor's schematic, for a new theme or font)
    kicad_probe().sync();  // (a board's drawing, for a new theme, or KiCad's files saved)
    floorplan().sync(); // (the floorplan, for a new theme, or a build that wrote its design anew)
    bram().tick();      // (a memory file's rows, as its text changes: appbram.cpp)
    graphics().tick();  // (a graphics capture: the state of the draw the cursor is on, beside it: appgraphics.cpp)
    messages().tick();  // (a message's tree and its bytes: the value chosen lit, bytes edited read again: appmessages.cpp)
    rtos().tick();      // (the Kernel tab, read live while the board runs: apprtos.cpp)
    heap_map().tick();  // (a heap's map, read as its program or its board runs: appheapmap.cpp)
    stream_health().tick();  // (the Stream health tab, as the streams go on: appstreamhealth.cpp)
    chip().tick();      // (a chip's units' tabs, as what they show is read: appchip.cpp)
    script_debug().tick();  // (the scripts' events, as they come)
    mpi().tick();       // (the MPI ranks' output, as it comes)
    mpi_values().tick();  // (a variable across them, at each stop)
    debug_data().tick();  // (the vector registers at each stop, what the log points say, the locks' order)
    note_queries().tick();  // (the queries in notes on show, and what is wrong in an open note: appnotequeries.cpp)
    note_tables().tick();   // (the notes' tables on show, read again as the notes change: appnotetable.cpp)
    arch().tick();      // (the architecture's rules, for what was typed or written since: apparchrules.cpp)
    refactor_steps().tick();  // (what is left of the refactors' steps, as the code changes: apprefactorsteps.cpp)
    if (refactor_steps().folders_new()) watch_follow();
    regs().tick();      // (the reset cause's tab, as its registers are read anew: appregs.cpp)
    device_desk().look();   // (a probe or port free again: given back to those waiting for it)
    farm().tick();          // (the Board farm tab on show: its farms asked again)
    matlab_jobs().tick();   // (MATLAB's pool and batch jobs: asked again while one goes on)
    device_list().tick();   // (the Devices tab on show: its machines looked at again)
    keys_tick();      // (presenting: the keys on show fade)
    hardware_tick();  // (hardware armed for scripts: its minutes left drawn, said once it lapses)
    if (running_jobs().changed()) dirty_ = true;  // (a job begun or ended: the status bar's progress)
    if (script_) {
        const u64 t0 = now_ns(), held = script_held_ns_;
        const perf::Scope lua_time(perf::kLua);
        script_tick();  // timers, events, keys of a mapping that waited long enough
        diag().slow_note("plugins' timers and events", now_ns() - t0 - (script_held_ns_ - held));
    }
    command_replay();
    open_see();
    layout_debug_follow();  // (a debug session begun or ended: its layout in, or the one before back: appsession.cpp)
    if ((dirty_ || animating_ || fx_moving_) && running_ && win_ && on_screen() && !device_retry_ns_) {
        // The wait for the display comes first, and then whatever input
        // came in during it is taken in, so that it is in this frame
        // and not the next one (a key typed while the view glides or
        // scrolls shows a frame sooner). No image had: the frame draws
        // nothing (asking again would wait as long again).
        choose_images();
        Renderer::Result got;
        {
            const perf::Scope wait_time(perf::kWait);
            pace();
            got = gpu_->acquire();
        }
        if (got == Renderer::kDrawn)
            while (running_ && SDL_PollEvent(&e)) {
                const perf::Scope input_time(perf::kInput);
                handle(e);
            }
        else no_image_ = got;  // (frame() says what is done about it)
        if (!running_) gpu_->release();
    }
    // (After the wait: what moves is where it should be in this frame, and
    // a wheel turned meanwhile has it moving in this one already.)
    motion_step();
    if (dirty_ && running_) {
        const u64 t0 = now_ns();
        frame();
        diag().slow_note("drawing a frame", now_ns() - t0);
        happened = true;
    } else {
        no_image_ = Renderer::kDrawn;  // (nothing to draw after all)
        gpu_->release();
    }
    motion_note();
    if (instances().waiting()) instances().check_waits();
    return happened;
}

// How many times longer the tests' waits and timed checks (within:,
// nbspent:) may take: 1, but 10 in a build that checks itself as it runs (a
// sanitizer's, unoptimized and 5 to 10 times slower: BLIT_SANITIZE,
// BLIT_TSAN) or when BLIT_SANITIZED says it is one (the nightly's), and 20
// in one that counts its lines (BLIT_COVERAGE, up to 16 times slower), so
// that a check of speed there checks that it ends, not how fast. What is printed is the same either way.
u64 App::drive_slowdown() {
#if !BLIT_DEV
    return 1;
#elif defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    return 10;
#elif defined(BLIT_COVERAGE)
    return 20;
#else
    static const u64 k = [] {
        const char* v = std::getenv("BLIT_SANITIZED");
        return v && *v ? 10 : 1;
    }();
    return k;
#endif
}

// Turns of the main loop until done says so (true), or limit_ms has gone
// by (false), the first taking in what has come already. Every wait of
// the tests' is one: what is waited for is synced by its own wake as the
// loop takes it, with everything else. (The limit, as settle's: longer in a
// slow build, drive_slowdown.)
bool App::settle_until(const std::function<bool()>& done, u64 limit_ms) { return turns_until(done, limit_ms * drive_slowdown()); }

// The same with the limit as it is said, in any build: for time itself
// (the tests' wait:MS), which is as long however slow the build is.
bool App::turns_until(const std::function<bool()>& done, u64 limit_ms) {
    const u64 until = now_ns() + limit_ms * 1'000'000ull;
    // (What has come already taken in first: a worker's news waiting in
    // the queue is not yet what it says, and nothing would look busy.)
    loop_once(0);
    while (!done()) {
        if (now_ns() >= until) return false;
        loop_once(1);
    }
    return true;
}

// Turns of the main loop until nothing is working (busy_now is empty) and
// two turns in a row have taken in nothing and drawn nothing: what a
// worker finishes is heard by the next turn after it. False at the limit.
bool App::settle(u64 limit_ms) {
    const u64 until = now_ns() + limit_ms * drive_slowdown() * 1'000'000ull;
    for (int quiet = 0; quiet < 2;) {
        if (now_ns() >= until) return false;
        const bool happened = loop_once(1);
        quiet = !happened && busy_now().empty() ? quiet + 1 : 0;
    }
    return true;
}

// What is working off the main thread now, a word each, for what will
// come back to it: what settle waits for, and says at its limit. (Not what
// runs as long as it is let: terminals, serial and RTT tabs, a task the
// user started, language servers indexing; but what a serial tab was asked
// to do to its port's lines, which ends.) The list of running jobs has them
// (runningjobs.hpp), beside those that said what they are where they started.
std::vector<std::string> App::busy_now() const {
    jobs_follow();
    return running_jobs().waits();
}

void App::jobs_follow() const {
    std::vector<std::string> out;
    auto add = [&](bool busy, const char* what) {
        if (busy) out.emplace_back(what);
    };
    add(build_busy(), "build");
    add(grammars_->busy(), "grammars");
    add(build_first_busy(), "build first");
    add(feature_busy("pictures"), "pictures");
    add(feature_busy("diagrams"), "diagrams");
    add(feature_busy("pdfs"), "pdfs");
    add(feature_busy("tables"), "tables");
    add(waves_busy(), "waves");
    add(feature_busy("simulations"), "simulations");
    add(feature_busy("fpga"), "fpga results");
    add(feature_busy("tcl"), "tcl");
    add(feature_busy("markdown"), "markdown");
    add(panel_busy(), "tree");
    add(find_busy(), "find");
    add(remote_busy() || feature_busy("remote listing"), "remote");
    add(!git_->idle() || feature_busy("git due"), "git");
    add(feature_busy("python"), "python");
    add(project_busy(), "project");
    add(feature_busy("profile"), "profile");
    add(feature_busy("design there"), "design there");
    add(feature_busy("man page"), "man page");
    add(feature_busy("documentation"), "documentation");
    add(feature_busy("devdocs"), "devdocs");
    add(feature_busy("dialogs"), "system dialogs");
    add(feature_busy("diskuse"), "disk use");
    add(feature_busy("crash report"), "crash report");
    add(feature_busy("probes"), "probes");
    add(feature_busy("flash"), "flash");
    add(feature_busy("firmware"), "firmware");
    add(feature_busy("serial ports"), "serial ports");
    add(serial_lines_busy(), "serial lines");
    add(feature_busy("capture"), "capture");
    add(feature_busy("saving as root"), "saving as root");
    add(!formatting_.empty(), "formatting");
    add(feature_busy("binary"), "binaries");
    add(feature_busy("audio"), "audio");
    add(feature_busy("shaders"), "shaders");
    add(feature_busy("graphics"), "graphics");
    add(feature_busy("heap"), "heap map");
    add(feature_busy("kanban"), "project board");
    add(feature_busy("floorplan"), "floorplan");
    add(feature_busy("ASIC flow"), "ASIC flow");
    add(feature_busy("netlist"), "netlist");
    add(feature_busy("fwimage"), "images");
    add(feature_busy("block RAM"), "block RAM");
    add(feature_busy("fpga use"), "utilization");
    add(feature_busy("power activity"), "power from activity");
    add(feature_busy("ppk2"), "ppk2");
    add(feature_busy("can"), "can bus");
    add(feature_busy("packets"), "packets");
    add(feature_busy("captures"), "packet captures");
    add(feature_busy("architecture"), "architecture");
    add(feature_busy("refactors"), "refactors");
    add(feature_busy("scpi"), "instruments");
    add(feature_busy("devices"), "devices");
    add(feature_busy("hardware for scripts"), "hardware for scripts");
    add(feature_busy("ble"), "ble");
    add(feature_busy("device updates"), "device updates");
    add(feature_busy("board farm"), "board farm");
    add(feature_busy("debug bundle"), "debug bundle");
    add(feature_busy("flash wear"), "flash wear");
    add(feature_busy("messages"), "messages");
    add(feature_busy("crash dumps in flash"), "crash dumps in flash");
    add(debug().board_ending(), "board debugger");
    add(const_cast<App*>(this)->modal().shell_busy(), "shell");
    add(workbench_busy(), "workbench");
    add(minimap_due_ns_ != 0, "minimap");  // (its tiles made again once typing or the colours pause)
    add(cpp_busy(), "c and c++ tools");
    add(feature_busy("hdl nets"), "the design's nets");
    add(programs_busy(), "programs");  // (a scan, a tool asked a question: host_run's, which end)
    for (const char* f : features_busy()) add(true, f);
    RunningJobs& jobs = running_jobs();
    jobs.follow(out);
    // (A debug session and an MPI run are asked after: each begins and ends in many places.)
    if (App* const a = const_cast<App*>(this); features_ && a->debug().made() && a->dbg().debug_running() && !jobs.has("debug"))
        jobs.begin({.name = "Debug session", .kind = "debug", .key = "debug", .live = [a] { return a->debug().made() && a->dbg().debug_running(); }, .stop = [a] { a->dbg().debug_command("stop"); }, .quiet = true});
    if (App* const a = const_cast<App*>(this); features_ && a->mpi().busy() && !jobs.has("mpi")) {
        const std::string head = a->mpi().dump();  // ("mpirun -np 4 ./app · running|Ranks 0-3|...", its tab's text)
        const size_t dot = head.find(" \xC2\xB7 ");
        jobs.begin({.name = "MPI run" + (dot == std::string::npos || dot > head.find('|') ? std::string() : " of " + head.substr(0, dot)),
                    .kind = "run",
                    .key = "mpi",
                    .live = [a] { return a->mpi().busy(); },
                    .stop = [a] { a->mpi().stop(); },
                    .waits = {TaskRunner::kThreads}});
    }
}

void App::listed_job(JobFacts facts, std::function<std::function<void(App&)>(std::stop_token)> job) {
    facts.waits.emplace_back(TaskRunner::kThreads);
    const std::string name = facts.name;
    const u64 id = running_jobs().begin(std::move(facts));
    std::stop_source source = cpp_job([id, name, job = std::move(job)](std::stop_token stop) -> std::function<void(App&)> {
        std::function<void(App&)> then = job(stop);
        return [id, name, then = std::move(then), stopped = stop.stop_requested()](App& a) {
            running_jobs().end(id);
            if (stopped) a.notify(name + ": stopped");
            else if (then) then(a);
        };
    });
    running_jobs().set_stop(id, [source]() mutable { source.request_stop(); });
}

int App::jobs_wait_ms() const { return cfg_.quiet_progress ? running_jobs().tick_ms() : -1; }

// What this blit is (appupdate.cpp, where the version is known).
std::string App::version() { return UpdateFeature::version(); }
std::string App::build_line() { return UpdateFeature::build_line(); }

// Bars and sparklines written in block characters, in a text blit wrote
// itself (a tab of the debugger's or the timing report's, read only; a report
// written to the cache and opened: the top-down shares, OpenMP's threads):
// drawn over their cells as the Machine tab's meters are. A bar is █ cells and
// an eighth (▏ to ▉) at its end, then its track (·), or what is stacked after
// it (░: the rest of a whole, as an OpenMP thread's waiting); a sparkline is
// three or more of ▁ to █ with heights that differ.
void App::glyph_marks(FrameDesc& fd) {
    if (!ui_ || !ui_->ok()) return;
    UiPaint& ui = *ui_;
    static const std::string cache = cache_dir();
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        const TextView& v = fd.views[vi];
        Doc* d = find_doc(v.grid.doc);
        if (!d || d->machine || d->drawn_over() || d->loading) continue;
        // (A live probe's note after its line, with its last values as a sparkline: that drawn.)
        for (const Debugger::ProbeNote& n : debug().probe_notes(vi)) {
            if (std::ranges::none_of(v.grid.notes, [&](const GridNote& o) { return o.row < 0 && o.line == n.line && o.col == n.col; })) continue;
            const i64 r0 = v.grid.row_of(n.line);
            if (r0 < 0) continue;
            u32 r = static_cast<u32>(r0);
            while (v.grid.row_cols && r + 1 < v.grid.rows && v.grid.line_at(r + 1) == n.line) ++r;
            const u32 at = v.grid.col_at(r);
            const u32 width = width_of(n.text);
            if (n.col < at || n.col + width > at + v.grid.cols) continue;  // (moved back to be read, or cut: left as it is)
            const Font& f = v.font ? *v.font : *font_;
            const int cw = f.cell_w(), ch = f.cell_h();
            ui.after(fd.popup_count), ui.clip(v.x, v.y, v.x + v.w, v.y + v.h);
            glyph_line(n.text, v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead + n.col - at) * cw, v.y - static_cast<int>(v.origin[1]) + static_cast<int>(r) * ch, cw, ch);
            ui.unclip();
        }
        if (!d->read_only && (cache.empty() || !d->ed.path.starts_with(cache))) continue;
        const Font& f = v.font ? *v.font : *font_;
        const int cw = f.cell_w(), ch = f.cell_h();
        const int x0 = v.x - static_cast<int>(v.origin[0]) + static_cast<int>(v.grid.lead) * cw - static_cast<int>(v.grid.first_col) * cw;
        const int y0 = v.y - static_cast<int>(v.origin[1]);
        const Buffer& buf = d->ed.buf;
        bool clipped = false;
        for (u32 r = 0; r < v.grid.rows; ++r) {
            const u64 line = v.grid.line_at(r);
            if (line == ~0ull || line >= buf.line_count()) continue;
            const LaneLine* const lanes = d->lanes.line == line ? &d->lanes : nullptr;
            if (v.grid.row_cols && v.grid.row_cols[r] != v.grid.first_col) continue;  // (a wrapped line's later rows: left as they are)
            const u64 a = buf.line_start(line), e = d->ed.line_end(line);
            if (e - a > 4096) continue;
            const std::string text = buf.text(a, e - a);
            if (text.find("\xE2\x96") == std::string::npos) continue;
            if (!clipped) ui.after(fd.popup_count), ui.clip(v.x, v.y, v.x + v.w, v.y + v.h), clipped = true;
            glyph_line(text, x0, y0 + static_cast<int>(r) * ch, cw, ch, lanes);
        }
        if (clipped) ui.unclip();
    }
}

// A line's bars and sparklines of block characters, drawn over its cells
// (glyph_marks; a Markdown preview's rows too): x0 the left of its column 0.
void App::glyph_line(std::string_view text, int x0, int y, int cw, int ch, const LaneLine* lanes) {
    if (!ui_ || !ui_->ok() || text.find("\xE2\x96") == std::string_view::npos) return;
    UiPaint& ui = *ui_;
    const float* bg = theme_.bg;
    const float* muted = theme_.palette[kInkMuted];
    const float* accent = theme_.palette[kInkAccent];
    const int px = std::max(1, static_cast<int>(std::lround(scale_)));
    // Its characters, each with its column.
    struct C {
        u32 cp, col;
    };
    std::vector<C> cs;
    u32 col = 0;
    for (size_t k = 0; k < text.size();) {
        const Decoded dc = decode_utf8(reinterpret_cast<const u8*>(text.data()) + k, text.size() - k);
        cs.push_back({dc.cp, col});
        col += dc.cp == '\t' ? 4 : std::max<u32>(1, cp_width(dc.cp));
        k += std::max<size_t>(1, dc.len);
    }
    auto lower = [](u32 c) { return c >= 0x2581 && c <= 0x2588; };
    auto left = [](u32 c) { return c >= 0x2588 && c <= 0x258F; };  // (█, then ▉ 7/8 down to ▏ 1/8)
    auto eighths_left = [](u32 c) { return c == 0x2588 ? 8u : 8u - (c - 0x2588); };
    // A GPU wave's lanes (`lanes`: "████··██ ████████" is on this line): a
    // cell a lane, lit or not, eight to a group; a square each, the current
    // lane ringed. A run that goes from · back to █ is lanes too, not a bar.
    const int lane_cur = lanes ? lanes->current : -1;
    auto mask_end = [&](size_t k) {  // (the end of a run of █ and ·, groups a space apart; k itself if it is no mask)
        size_t e = k;
        bool off = false, back = false;
        while (e < cs.size()) {
            const u32 cp = cs[e].cp;
            if (cp == 0x2588) back |= off, ++e;
            else if (cp == 0xB7) off = true, ++e;
            else if (cp == ' ' && e + 1 < cs.size() && (cs[e + 1].cp == 0x2588 || cs[e + 1].cp == 0xB7) && e > k) ++e;
            else break;
        }
        while (e > k && cs[e - 1].cp == ' ') --e;
        return lanes || back ? e : k;
    };
    int lane = 0;
    for (size_t k = 0; k < cs.size();) {
        const u32 c = cs[k].cp;
        if (const size_t m = (c == 0x2588 || c == 0xB7) ? mask_end(k) : k; m > k + 1) {
            const int x = x0 + static_cast<int>(cs[k].col) * cw, w = static_cast<int>(cs[m - 1].col + 1 - cs[k].col) * cw;
            ui.rect(x, y, w, ch, bg);
            const int side = std::max(3 * px, std::min(cw - 4 * px, ch / 2)), sy = y + (ch - side) / 2;
            for (size_t q = k; q < m; ++q) {
                if (cs[q].cp == ' ') continue;
                const int sx = x0 + static_cast<int>(cs[q].col) * cw + (cw - side) / 2;
                if (cs[q].cp == 0x2588) ui.rect(sx, sy, side, side, accent, static_cast<float>(px));
                else ui.rect(sx, sy, side, side, muted, static_cast<float>(px), 0.28f);
                if (lane == lane_cur) ui.frame(sx - 2 * px, sy - 2 * px, side + 4 * px, side + 4 * px, theme_.fg, bg, static_cast<float>(2 * px), px), ui.rect(sx, sy, side, side, cs[q].cp == 0x2588 ? accent : muted, static_cast<float>(px), cs[q].cp == 0x2588 ? 1.0f : 0.28f);
                ++lane;
            }
            k = m;
            continue;
        }
        // A sparkline: lower blocks, some not full.
        size_t s = k;
        bool part = false;
        while (s < cs.size() && lower(cs[s].cp)) part |= cs[s].cp != 0x2588, ++s;
        if (s - k >= 3 && part) {
            const int x = x0 + static_cast<int>(cs[k].col) * cw, w = static_cast<int>(cs[s - 1].col + 1 - cs[k].col) * cw;
            ui.rect(x, y, w, ch, bg);
            const int base = y + ch - 2 * px, most = ch - 4 * px;
            ui.rect(x, base, w, px, muted, 0, 0.3f);
            int prev = -1;
            for (size_t q = k; q < s; ++q) {
                const int cx = x0 + static_cast<int>(cs[q].col) * cw;
                const int hgt = std::max(px, static_cast<int>(std::lround(static_cast<float>(cs[q].cp - 0x2580) / 8.0f * static_cast<float>(most))));
                ui.rect(cx, base - hgt, cw, hgt, accent, 0, 0.25f);
                ui.rect(cx, base - hgt, cw, 2 * px, accent);
                if (prev >= 0 && prev != hgt) ui.rect(cx, base - std::max(prev, hgt), 2 * px, std::abs(prev - hgt) + 2 * px, accent);
                prev = hgt;
            }
            k = s;
            continue;
        }
        // A bar: full blocks and an eighth, then its track or what is stacked after it.
        if (!left(c)) {
            ++k;
            continue;
        }
        size_t b = k;
        u32 eighths = 0;
        while (b < cs.size() && cs[b].cp == 0x2588) eighths += 8, ++b;
        if (b < cs.size() && left(cs[b].cp) && cs[b].cp != 0x2588) eighths += eighths_left(cs[b].cp), ++b;
        size_t t = b, shade = 0;
        while (t < cs.size() && cs[t].cp == 0x2591) ++t, ++shade;
        while (t < cs.size() && cs[t].cp == 0xB7) ++t;
        // (A progress bar between bars, tqdm's "|████      |": the spaces up to the closing one its track.)
        if (t == b && k > 0 && cs[k - 1].cp == '|') {
            size_t q = t;
            while (q < cs.size() && cs[q].cp == ' ') ++q;
            if (q < cs.size() && cs[q].cp == '|') t = q;
        }
        if (t - k < 2) {  // (one block alone: a glyph in words, not a bar)
            k = t;
            continue;
        }
        const int x = x0 + static_cast<int>(cs[k].col) * cw, w = static_cast<int>(cs[t - 1].col + 1 - cs[k].col) * cw;
        ui.rect(x, y, w, ch, bg);
        const int bh = std::max(4 * px, ch * 2 / 5), by = y + (ch - bh) / 2;
        const float rad = bh / 2.0f;
        ui.rect(x, by, w, bh, muted, rad, 0.16f);
        const int fill = static_cast<int>(std::lround(static_cast<float>(eighths) / 8.0f * static_cast<float>(cw)));
        const int stacked = static_cast<int>(shade) * cw;
        if (fill + stacked > 0) ui.rect(x, by, std::max(fill + stacked, bh), bh, muted, rad, 0.55f);  // (the stacked part, under the bar's own)
        if (fill > 0) ui.rect(x, by, std::max(fill, bh), bh, accent, rad);
        k = t;
    }

}

// ---------------------------------------------------------------- jobs, and the system's notifications of them

void App::job_notify(const std::string& title, const std::string& body, u64 doc, u64 started_ns) {
    if (front_ || cfg_.notify_job_seconds <= 0) return;
    if (started_ns && static_cast<double>(now_ns() - started_ns) * 1e-9 < static_cast<double>(cfg_.notify_job_seconds)) return;
    if (notify_missing().empty()) system_say(title, body, doc);
}

// Everything that runs in the background, the newest first: the list of
// running jobs (runningjobs.hpp), each in words, with its stop if it has one.
std::vector<App::JobItem> App::jobs_list() {
    jobs_follow();
    std::vector<JobItem> out;
    for (const RunningJob& j : running_jobs().list()) {
        std::function<void()> cancel;
        if (j.can_stop) cancel = [this, id = j.id, name = j.name] {
            if (!running_jobs().stop(id)) notify(name + " has ended already");
        };
        out.push_back({running_line(j, now_ns()), std::move(cancel)});
    }
    return out;
}

void App::jobs_cancel_choose() {
    std::vector<JobItem> all = jobs_list();
    std::erase_if(all, [](const JobItem& j) { return !j.cancel; });
    if (all.empty()) return notify("Nothing in the background that can be stopped");
    std::vector<std::string> names;
    for (const JobItem& j : all) names.push_back("Stop: " + j.what);
    find_choose_items("Stop a background job", names, [all](const std::vector<int>& some) {
        for (const int i : some)
            if (static_cast<size_t>(i) < all.size()) all[static_cast<size_t>(i)].cancel();
    });
}

// ---------------------------------------------------------------- the slow operations, timed (the log is DiagFeature's)

// An event taken in, timed: one that held the main thread past diag.slow_ms
// goes in the log, by what it was.
void App::handle_timed(const SDL_Event& e) {
    const u64 t0 = now_ns(), held = script_held_ns_;
    const std::string typed = e.type == SDL_EVENT_TEXT_INPUT && e.text.text ? e.text.text : "";
    {
        const perf::Scope input_time(e.type == SDL_EVENT_USER && e.user.code == static_cast<Sint32>(Wake::kTerm) ? perf::kTerminals : perf::kInput);
        handle(e);
    }
    const u64 took = now_ns() - t0 - (script_held_ns_ - held);  // (but while a script was stopped by the debugger)
    if (static_cast<double>(took) * 1e-6 < static_cast<double>(cfg_.slow_ms)) return;
    std::string what;
    switch (e.type) {
        case SDL_EVENT_KEY_DOWN: what = "the key " + chord_text(e.key.key, e.key.mod); break;
        case SDL_EVENT_TEXT_INPUT: what = "typing \"" + typed + "\""; break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: what = "a click"; break;
        case SDL_EVENT_MOUSE_WHEEL: what = "scrolling"; break;
        case SDL_EVENT_MOUSE_MOTION: what = "the mouse moving"; break;
        case SDL_EVENT_DROP_FILE: what = "a file dropped"; break;
        default:
            if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) what = "the window changing";
            else if (e.type >= SDL_EVENT_USER) what = "a worker's news (wake " + std::to_string(e.user.code) + ")";
            else what = "an event (" + std::to_string(e.type) + ")";
            break;
    }
    diag().slow_note(what, took);
}

// ---------------------------------------------------------------- stdin's text, and scripts' asks (instance.hpp)

// A new tab with the text in it, never saved: closing it asks, as an
// untitled file's does.
void App::text_new(const std::string& text) {
    if (Pane* to = open_target(); to && to != pane_) focus_pane(to);
    Doc* d = add_doc(pane_->tab + 1);
    tab_show(pane_->tab + 1);
    if (!text.empty()) {
        d->ed.replace(0, 0, text);
        d->ed.move_to(0, false);
    }
    pane_->target_y = pane_->scroll_y = 0;
    dirty_ = true;
}

// What blit is like now, for a script: the folder, the files open (each
// split's), the one in front and its cursor, what is working.
std::string App::remote_state_json() {
    json::Writer w;
    w.begin_object();
    w.member("ok", true);
    const std::string* root = panel_root();
    w.member("folder", root ? *root : std::string());
    w.key("files").begin_array();
    for (size_t pi = 0; pi < panes_.size(); ++pi) {
        const Pane& p = *panes_[pi];
        for (size_t i = 0; i < p.docs.size(); ++i) {
            const Doc& d = *p.docs[i];
            w.begin_object();
            w.member("path", d.ed.path);
            if (!d.title.empty()) w.member("title", d.title);
            w.member("split", static_cast<u64>(pi));
            w.member("front", &p == pane_ && i == p.tab);
            w.member("modified", d.ed.modified());
            w.member("terminal", d.term != nullptr);
            w.end_object();
        }
    }
    w.end_array();
    const Doc& d = *pane_->doc;
    const u64 cur = std::min(d.ed.cursor(), d.ed.buf.size());
    const u64 line = d.ed.buf.line_of(cur);
    w.key("cursor").begin_object();
    w.member("path", d.ed.path);
    w.member("line", line + 1);
    w.member("col", cur - d.ed.buf.line_start(line) + 1);
    w.end_object();
    w.key("busy").begin_array();
    for (const std::string& b : busy_now()) w.value(b);
    w.end_array();
    w.key("jobs").begin_array();
    for (const JobItem& j : jobs_list()) w.value(j.what);
    w.end_array();
    w.end_object();
    return w.out;
}

// A script's ask through the instance socket (blit --remote-*), answered
// as a line of JSON: {"ok": true, ...} or {"ok": false, "error": why}.
std::string App::remote_answer(const InstanceAsk& ask) {
    auto failed = [](const std::string& why) {
        json::Writer w;
        w.begin_object().member("ok", false).member("error", why).end_object();
        return w.out;
    };
    if (!ask.query.empty()) {
        if (ask.query == "state") return remote_state_json();
        if (ask.query == "network") {
            json::Writer w;
            w.begin_object().member("ok", true).key("requests").begin_array();
            for (const NetRequest& r : net_log_entries()) w.begin_object().member("when_ms", r.when_ms).member("what", r.what).member("where", r.where).end_object();
            w.end_array().end_object();
            return w.out;
        }
        return failed("unknown query \"" + ask.query + "\" (state, network)");
    }
    if (!ask.command.empty()) {
        if (ask.command.starts_with(":")) {  // an Ex command, as typed after ":"
            if (!cfg_.modal) return failed("Ex commands need Vim's modes (editor.modal)");
            vim_attach();
            vim_->ex(pane_->doc->ed, ask.command.substr(1));
            vim_after(Vim::kHandled);
        } else if (!command_run_named(ask.command)) {
            return failed("no command called \"" + ask.command + "\"");
        }
        json::Writer w;
        w.begin_object().member("ok", true).member("command", ask.command).end_object();
        dirty_ = true;
        return w.out;
    }
    if (!ask.eval.empty()) return remote_eval(ask.eval);  // (Lua: applua.cpp)
    return failed("nothing asked");
}

App::App()
    : gpu_(std::make_unique<Renderer>()),
      lsp_(std::make_unique<Lsp>()),
      git_(std::make_unique<Git>()),
      vim_(std::make_unique<Vim>()),
      grammars_(std::make_unique<GrammarInstaller>()) {
    splits_create();
    layouts_create();
    // (Git in a folder not trusted runs none of what its own .git/config and hooks name: git.hpp.)
    git_trust_check([](const std::string& root) { return folder_held_back(root); });
    vim_create();
    fx_create();
    find_create();
    tabs_create();
    panel_create();
}
// (Git goes before the documents do, and by then its worker has stopped: no
// document needs to tell it anything on the way out.)
App::~App() {
    if (features_) updates().timer_stop();  // (appupdate.cpp: the hourly look for a release)
    // (The wave views changed by hand since the last frame drew them: kept
    // all the same, by the views' thread before it stops.)
    waves_keep();
    // (The threads that hand their news to the main thread through main_,
    // capturing this: stopped and joined while all they touch is here.)
    copy_threads_end();
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) d->git = nullptr;
}

}  // namespace blit
