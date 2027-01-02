// What App lends the features that are classes of their own (appcore.hpp):
// App::Lent, the AppCore over the App, and the features themselves, made
// together the first time one is asked for.
#include <cmath>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "encoding.hpp"
#include "appvim.hpp"
#include "appsnippet.hpp"
#include "appplugins.hpp"
#include "appstudio.hpp"
#include "appcore.hpp"
#include "appleader.hpp"
#include "appdesktop.hpp"
#include "applsp.hpp"
#include "appdebug.hpp"
#include "appdebugdata.hpp"
#include "appprecision.hpp"
#include "appstepcheck.hpp"
#include "appterm.hpp"
#include "appfind.hpp"
#include "findbox.hpp"
#include "flash.hpp"
#include "apppcap.hpp"
#include "apptable.hpp"
#include "appdired.hpp"
#include "apprefactor.hpp"
#include "apphistory.hpp"
#include "appdocs.hpp"
#include "appdocsearch.hpp"
#include "appdiag.hpp"
#include "apppdf.hpp"
#include "appmachine.hpp"
#include "appdiskuse.hpp"
#include "appinstall.hpp"
#include "appupdate.hpp"
#include "appworkset.hpp"
#include "appgit.hpp"
#include "appgitabsorb.hpp"
#include "appgitmore.hpp"
#include "appgitclone.hpp"
#include "appgitmail.hpp"
#include "appgitremotes.hpp"
#include "appcomparerun.hpp"
#include "apprangediff.hpp"
#include "apppr.hpp"
#include "appmpi.hpp"
#include "appmpimap.hpp"
#include "appmpivalues.hpp"
#include "appnotebook.hpp"
#include "appmatlab.hpp"
#include "appmatlabcode.hpp"
#include "appplots.hpp"
#include "apparch.hpp"
#include "apprefactorsteps.hpp"
#include "apppytools.hpp"
#include "apppython.hpp"
#include "apphdl.hpp"
#include "appsv.hpp"
#include "apptcl.hpp"
#include "apppins.hpp"
#include "appfpgagen.hpp"
#include "appkicad.hpp"
#include "appkicadprobe.hpp"
#include "appboardsim.hpp"
#include "appdevicetree.hpp"
#include "apphostlogic.hpp"
#include "appsimcompare.hpp"
#include "appmutation.hpp"
#include "appspec.hpp"
#include "appspecrun.hpp"
#include "appspice.hpp"
#include "appulp.hpp"
#include "appwokwi.hpp"
#include "appirqshare.hpp"
#include "appsecrets.hpp"
#include "appconfigsync.hpp"
#include "appusbdesc.hpp"
#include "apphdlpkg.hpp"
#include "appmisra.hpp"
#include "apprulecheck.hpp"
#include "appmatlabcheck.hpp"
#include "apppyasync.hpp"
#include "apptodos.hpp"
#include "appcompdefs.hpp"
#include "appcxxmodules.hpp"
#include "apptrustzone.hpp"
#include "appghactions.hpp"
#include "apphls.hpp"
#include "apppgo.hpp"
#include "apparraycmp.hpp"
#include "appvulns.hpp"
#include "appcython.hpp"
#include "appslx.hpp"
#include "apppyconsole.hpp"
#include "appcallorder.hpp"
#include "appgpucheck.hpp"
#include "appgpurace.hpp"
#include "appomniprobe.hpp"
#include "appcmdbench.hpp"
#include "appcounters.hpp"
#include "appcoz.hpp"
#include "applibfuzz.hpp"
#include "appsyntaxdiff.hpp"
#include "apphandoff.hpp"
#include "appmemmap.hpp"
#include "appmatlabjobs.hpp"
#include "appmatlabcheckup.hpp"
#include "appmltbx.hpp"
#include "appcontainer.hpp"
#include "appesp.hpp"
#include "applfs.hpp"
#include "appprojects.hpp"
#include "appstack.hpp"
#include "appkconfig.hpp"
#include "appdiagramrun.hpp"
#include "appdiagramview.hpp"
#include "appaxicompose.hpp"
#include "appsyscanvas.hpp"
#include "appqueues.hpp"
#include "diagrampage.hpp"
#include "appimage.hpp"
#include "appmarkdown.hpp"
#include "appnotelive.hpp"
#include "appnoterun.hpp"
#include "apprunbook.hpp"
#include "appcellpins.hpp"
#include "appcellinput.hpp"
#include "appcellslider.hpp"
#include "appble.hpp"
#include "appcan.hpp"
#include "apppackets.hpp"
#include "appbustiming.hpp"
#include "appclocks.hpp"
#include "apppinouts.hpp"
#include "appscpi.hpp"
#include "apposcilloscope.hpp"
#include "apprails.hpp"
#include "appdevices.hpp"
#include "appfarm.hpp"
#include "appbundle.hpp"
#include "appdeviceupdate.hpp"
#include "apppower.hpp"
#include "appppk2.hpp"
#include "apppio.hpp"
#include "appbram.hpp"
#include "appartifacts.hpp"
#include "appflashlayout.hpp"
#include "appchip.hpp"
#include "appregs.hpp"
#include "appheapmap.hpp"
#include "apprtos.hpp"
#include "appstreamhealth.hpp"
#include "appcrash.hpp"
#include "appblitcrash.hpp"
#include "appdevdocs.hpp"
#include "apppyenv.hpp"
#include "apppyimports.hpp"
#include "appregexengines.hpp"
#include "appeditorconfig.hpp"
#include "appdoccomment.hpp"
#include "appexits.hpp"
#include "appscriptdocs.hpp"
#include "appscriptmarks.hpp"
#include "appir.hpp"
#include "appirgraph.hpp"
#include "apppasses.hpp"
#include "appexpand.hpp"
#include "appconcept.hpp"
#include "appsigsync.hpp"
#include "appspeed.hpp"
#include "appnetpad.hpp"
#include "appsql.hpp"
#include "apprecovery.hpp"
#include "appscratch.hpp"
#include "apppipeline.hpp"
#include "appbookmarks.hpp"
#include "appmacros.hpp"
#include "appscratchpad.hpp"
#include "appvariant.hpp"
#include "appfwimage.hpp"
#include "appaudio.hpp"
#include "appshader.hpp"
#include "appgraphics.hpp"
#include "appkanban.hpp"
#include "appbinary.hpp"
#include "appdoctor.hpp"
#include "appsysview.hpp"
#include "appfpgamsg.hpp"
#include "appencoding.hpp"
#include "appfuzz.hpp"
#include "apptestbench.hpp"
#include "appruns.hpp"
#include "appvalidusage.hpp"
#include "appcapture.hpp"
#include "apppacks.hpp"
#include "appcolour.hpp"
#include "appnumber.hpp"
#include "appfloats.hpp"
#include "apprvplay.hpp"
#include "appsymbols.hpp"
#include "appcolumns.hpp"
#include "appdatagen.hpp"
#include "appfilter.hpp"
#include "apptransform.hpp"
#include "appbitfields.hpp"
#include "appfwlibs.hpp"
#include "apparchive.hpp"
#include "appprobe.hpp"
#include "appissues.hpp"
#include "apphdlvhdl.hpp"
#include "appdocsets.hpp"
#include "applog.hpp"
#include "appsim.hpp"
#include "appmca.hpp"
#include "appmex.hpp"
#include "appqemu.hpp"
#include "appreport.hpp"
#include "appactions.hpp"
#include "appcompare.hpp"
#include "appci.hpp"
#include "appila.hpp"
#include "appbusregs.hpp"
#include "apptrig.hpp"
#include "appcustominsn.hpp"
#include "appwavesave.hpp"
#include "appwavescript.hpp"
#include "appdesigngraph.hpp"
#include "appcheckpoint.hpp"
#include "appcosim.hpp"
#include "appscriptdebug.hpp"
#include "appcelldebug.hpp"
#include "appsimdebug.hpp"
#include "appprojfiles.hpp"
#include "appjson.hpp"
#include "appmessages.hpp"
#include "appgpu.hpp"
#include "appgitea.hpp"
#include "appgithub.hpp"
#include "appgitlab.hpp"
#include "appslurm.hpp"
#include "appcontainers.hpp"
#include "appcontracts.hpp"
#include "appthrowaway.hpp"
#include "appioc.hpp"
#include "apppinlist.hpp"
#include "appitrace.hpp"
#include "appflashdump.hpp"
#include "appflashwear.hpp"
#include "appasicflow.hpp"
#include "appfloorplan.hpp"
#include "appnetlist.hpp"
#include "appfpgaresults.hpp"
#include "appfpgause.hpp"
#include "apppoweract.hpp"
#include "appforward.hpp"
#include "appkept.hpp"
#include "appkeptkernels.hpp"
#include "apphexdiff.hpp"
#include "apphighlight.hpp"
#include "applibrary.hpp"
#include "appcite.hpp"
#include "appexport.hpp"
#include "appnotenotebook.hpp"
#include "appcodenotes.hpp"
#include "appnotehealth.hpp"
#include "appnotelinks.hpp"
#include "appnoteprops.hpp"
#include "appnotequeries.hpp"
#include "appnoteresults.hpp"
#include "appnoteshere.hpp"
#include "appreqtrace.hpp"
#include "apprevision.hpp"
#include "appnotemove.hpp"
#include "appnoteplan.hpp"
#include "appnotetable.hpp"
#include "apppicturelink.hpp"
#include "appnotecards.hpp"
#include "appnotes.hpp"
#include "builds.hpp"
#include "appspell.hpp"
#include "appprojbox.hpp"
#include "appbazel.hpp"
#include "appcmake.hpp"
#include "appspack.hpp"
#include "appclang.hpp"
#include "apptest.hpp"
#include "appcpp.hpp"
#include "appslowbuild.hpp"
#include "appincludecost.hpp"
#include "appcxxlayout.hpp"
#include "appdatalayout.hpp"
#include "appcxxtools.hpp"
#include "appasm.hpp"
#include "appprofile.hpp"
#include "appinstance.hpp"
#include "appshare.hpp"
#include "appremote.hpp"
#include "appserial.hpp"
#include "appfirmware.hpp"
#include "appflash.hpp"
#include "apphwscripts.hpp"
#include "apprtt.hpp"
#include "appemb.hpp"
#include "appliterate.hpp"
#include "linktab.hpp"
#include "crashscan.hpp"
#include "threadstart.hpp"
#include "uipaint.hpp"
#include "buildscan.hpp"
#include "debugger.hpp"
#include "editor.hpp"
#include "hexdiff.hpp"
#include "hexrows.hpp"
#include "inspect.hpp"
#include "git.hpp"
#include "livewatch.hpp"
#include "logread.hpp"
#include "lsp.hpp"
#include "matlabui.hpp"
#include "missing.hpp"
#include "scripthooks.hpp"
#include "streamtab.hpp"
#include "rowtable.hpp"
#include "table.hpp"
#include "termtabs.hpp"
#include "tests.hpp"
#include "timingpaths.hpp"
#include "vim.hpp"
#include "wake.hpp"
#include "watch.hpp"
#include "remotewatch.hpp"
#include "mlx.hpp"
#include "notebook.hpp"
#include "serialtab.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#include "rowtable.hpp"
#endif

namespace blit {

// The jobs the C and C++ tools, and the features through AppCore, run on workers.
struct App::CppWork {
    struct Done {
        u64 id = 0;  // (0: told meanwhile, the job goes on)
        std::function<void(App&)> then;
    };
    std::mutex mu;
    std::vector<Done> done;               // (mu) what the jobs finished leave for the main thread
    u64 last = 0;                         // (the main thread's, as what follows) the last job's number
    std::map<u64, std::jthread> threads;  // each job's, until what it left is taken (last: they end before what they write to goes)
    ~CppWork() {
        for (auto& [id, t] : threads) t.request_stop();  // (all at once, not each as the one before has ended)
    }
};

// A job on a worker; what it gives back, and what it tells meanwhile, is run on the main thread.
std::stop_source App::cpp_job(std::function<std::function<void(App&)>(std::stop_token)> job) {
    return cpp_job_telling([job = std::move(job)](std::stop_token stop, const CppTell&) { return job(std::move(stop)); });
}

std::stop_source App::cpp_job_telling(std::function<std::function<void(App&)>(std::stop_token, const CppTell&)> job) {
    if (!cpp_) cpp_ = std::make_shared<CppWork>();
    CppWork* w = cpp_.get();
    const u64 id = ++w->last;
    std::jthread& t = w->threads[id];
    t = jthread_start([w, id, asked = user_asked_, job = std::move(job)](std::stop_token stop) {
        const auto leave = [&](u64 of, std::function<void(App&)> then) {
            if (then && asked)  // (what the user asked for: so is what is said of it)
                then = [then = std::move(then)](App& a) {
                    const AskedScope scope(a.user_asked_, true);
                    then(a);
                };
            {
                std::lock_guard lock(w->mu);
                w->done.push_back({of, std::move(then)});
            }
            post_wake(Wake::kCpp);
        };
        leave(id, job(stop, [&](std::function<void(App&)> then) { leave(0, std::move(then)); }));
    });
    return t.get_stop_source();
}

void App::cpp_take() {
    if (!cpp_) return;
    std::vector<CppWork::Done> done;
    {
        std::lock_guard lock(cpp_->mu);
        done.swap(cpp_->done);
    }
    for (const CppWork::Done& d : done) cpp_->threads.erase(d.id);  // (joined: it is at its end)
    for (const CppWork::Done& d : done)
        if (d.then) d.then(*this);
    dirty_ = true;
}

bool App::cpp_busy() const { return cpp_ && !cpp_->threads.empty(); }

struct App::Lent final : AppCore {
    App& app;
    DeviceDesk desk;  // (here, so that a feature can say in its constructor what it holds)
    explicit Lent(App& a) : app(a) {}

    const Config& config() override { return app.cfg_; }
    std::string version() override { return App::version(); }
    void notify(const std::string& text, int level, const std::string& detail) override { app.notify(text, level, detail); }
    void unnotify(const std::string& text) override { app.unnotify(text); }
    bool answering(bool yes) override { return std::exchange(app.user_asked_, yes); }
    void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> act) override {
        app.notify_act(text, level, action, std::move(act));
    }
    void install_offer(const std::string& key, const std::string& host) override { app.installs().offer(key, host); }
    std::string work_root() override {
        std::string root = app.build_root();
        if (root.empty() && app.panel_root()) root = *app.panel_root();
        return root;
    }
    std::string build_root() override { return app.build_root(); }
    const std::string* open_folder() override { return app.panel_root(); }
    std::string git_root() override { return app.git().root(); }
    GitSummary git_summary() override { return app.git().summary(); }
    void git_ask(std::vector<std::string> args, const std::string& label, std::function<void(bool, std::string)> then) override {
        app.git().ask(std::move(args), label, std::move(then));
    }
    void git_steps(GitSteps steps, const std::string& label, bool changes, std::function<void(bool, std::string)> then) override {
        app.git().steps(std::move(steps), label, changes, std::move(then));
    }
    std::string default_workdir() override { return app.default_workdir(); }
    std::vector<std::string> extra_folders() override { return app.panel_extras(); }
    std::string front_folder() override { return app.front_folder(); }
    void hear_folders(const std::vector<std::string>& folders) override {
        for (const std::string& f : folders)
            if (is_remote(f) && app.rwatch_) app.rwatch_->add(f);
            else if (!is_remote(f) && app.watch_ && f.starts_with(app.watch_->root() + "/")) app.watch_->add(f);
    }
    void set_extra_folders(const std::vector<std::string>& paths, bool show) override {
        app.panel_extras_set(paths);
        if (!show) return;
        if (!app.panel_is_open()) app.panel_toggle();
        app.panel_show_tab(0);
    }
    std::vector<std::string> recent_folders() override { return app.recent_folders(); }
    std::vector<std::string> recent_remote_folders() override { return app.recent_remote_folders(); }
    bool windowed() override { return app.win_ != nullptr; }
    const std::string& notes_window() override { return app.notes_dir_; }
    const NoteFolders& notes_folders() override { return app.notes().folders(); }
    bool may_run(const std::string& path, std::string* why) override { return app.notes().may_run(path, why); }
    void when_built(std::function<void()> then) override { app.builds().build_when_ready(std::move(then)); }
    bool built_for(const std::string& root) override { return app.builds().build_ready_for(root); }
    const BuildTask* run_config() override { return app.run_config(); }
    const BuildTask* board_config() override { return app.builds().board_config(); }
    const SyncRules& sync_rules() override { return app.builds().sync_rules(); }
    std::string boards_root() override { return app.builds().boards_root(); }
    std::vector<BuildTask> build_tasks() override { return app.builds().build_tasks(); }
    const std::string& lacks(const BuildTask& t) override { return app.builds().lacks(t); }
    const BuildTask* debug_board_config() override { return app.dbg().debug_board_config(); }
    void debug_target(std::string* program, std::string* args, std::string* cwd) override { app.debug().target(program, args, cwd); }
    std::string build_program() override { return app.build_program(); }
    std::string build_program_seen() override { return app.build_program_seen(); }
    void debug_once(const std::string& program, const std::string& args, const std::string& cwd) override {
        app.dbg().debug_take_once(program, args, cwd, {});
        app.debug().start();
    }
    bool board_stopped() override { return app.debug().board_stopped(); }
    std::string fault_title() override { return app.debug().fault_title(); }
    void read_memory(u64 addr, u64 len, std::function<void(std::string, u64)> then) override { app.dbg().debug_read_bytes(addr, len, std::move(then)); }
    void write_memory(u64 addr, const std::string& bytes, std::function<void(bool)> then) override { app.dbg().debug_write_bytes(addr, bytes, std::move(then)); }
    void debugger_line(const std::string& line, std::function<void(bool, std::string)> then) override { app.dbg().debug_repl(line, std::move(then)); }
    const Svd* svd() override { return app.debug().svd_now(); }
    void board_regs_want(LiveFor who, const std::vector<LiveSpan>& spans) override { app.dbg().debug_regs_want(who, spans); }
    void board_regs_on(LiveFor who, bool on) override { app.dbg().debug_regs_on(who, on); }
    void board_live_job(LiveJob job) override { app.dbg().debug_live_job(std::move(job)); }
    const LiveRegs& board_regs() override { return app.dbg().debug_regs(); }
    std::shared_ptr<const Svd> board_svd(std::string* why) override { return app.dbg().debug_board_svd(why); }
    std::shared_ptr<const Svd> project_svd(std::string* why) override {
        const BuildTask* c = app.builds().board_config();
        return app.dbg().debug_config_svd(app.build_root(), c ? &c->board : nullptr, why);
    }
    void chip_packs_changed() override { app.dbg().debug_packs_changed(); }
    std::vector<std::string> breakpoints_on() override { return app.dbg().debug_breaks_set(); }
    const FileCoverage* coverage_of(const std::string& path) override { return app.testing().coverage_file(path); }
    Doc* front_doc() override { return app.pane_ ? app.pane_->doc : nullptr; }
    std::string text_of_file(const Doc& d, const std::string& bytes) override {
        return d.mlx ? MatlabFeature::code_of(bytes, d.ed.path) : encoding_text(bytes, static_cast<Encoding>(d.encoding));
    }
    Doc* find_doc(u64 id) override { return id ? app.find_doc(id) : nullptr; }
    std::vector<Doc*> open_docs() override { return app.open_docs(); }
    std::string doc_language(const Doc& d) override { return app.doc_language(d); }
    const std::vector<LspCell>& doc_cells(Doc& d) override { return app.doc_cells(d); }
    const LspCell* front_cell() override { return app.front_cell(); }
    Doc* new_doc() override { return app.add_doc(app.pane_->tab + 1); }
    void show_doc(u64 id) override {
        Pane* p = nullptr;
        size_t i = 0;
        if (!id || !app.find_doc(id, &p, &i)) return;
        if (p != app.pane_) app.focus_pane(p);
        app.tab_show(i);
    }
    void cursor_shown() override {
        if (app.font_) app.scroll_to_cursor();  // (a script's test has no window: blit --lua-test)
    }
    Doc* new_tab() override {
        app.tab_new();
        return app.pane_->doc;
    }
    std::string front_language() override { return app.file_language(); }
    std::string code_language() override { return app.code_language(); }
    bool code_around(u64 at, u64* lo, u64* hi) override { return app.code_around(at, lo, hi); }
    bool inserting() override { return !app.cfg_.modal || app.vim_->mode() == Vim::kInsert; }
    void snippet(std::string_view body, u64 from, u64 to, const std::string& selected, u64 own) override { app.snippets().expand(body, from, to, selected, own); }
    std::string front_path() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return d && !d->file().empty() ? full_path(d->file()) : std::string();
    }
    std::string front_file() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return d && !d->ed.path.empty() && d->title.empty() ? full_path(d->ed.path) : std::string();
    }
    u64 front_id() override { return app.pane_ && app.pane_->doc ? app.pane_->doc->id : 0; }
    void close_tab(u64 id) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (size_t i = 0; i < p->docs.size(); ++i)
                if (p->docs[i]->id == id) {
                    // (The pane is taken before the tab closes: closing its
                    // last tab closes the pane too, erasing it from panes_,
                    // and p, an element of it, is gone. Read after, it gave
                    // a pane that was freed or another's, as the one to go
                    // back to, and the tabs drawn next were freed ones.)
                    Pane* const keep = app.pane_;
                    Pane* const in = p.get();
                    app.pane_ = in;
                    app.tab_close(i, true);
                    app.keys_back(keep);
                    return;
                }
    }
    bool front_save() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return !d || !d->ed.modified() || app.save();
    }
    std::string front_text() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return d ? d->ed.buf.text(0, d->ed.buf.size()) : std::string();
    }
    std::string front_line() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        if (!d) return {};
        const u64 line = d->ed.buf.line_of(d->ed.cursor());
        return d->ed.buf.text(d->ed.buf.line_start(line), d->ed.buf.line_start(line + 1) - d->ed.buf.line_start(line));
    }
    u64 front_cursor_line() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return d ? d->ed.buf.line_of(d->ed.cursor()) : 0;
    }
    bool front_modified() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return d && d->ed.modified();
    }
    std::string front_selection(bool step) override {
        if (!app.pane_ || !app.pane_->doc) return {};
        Editor& ed = app.pane_->doc->ed;
        u64 lo = ed.sel_min(), hi = ed.sel_max();
        const bool chosen = app.cfg_.modal ? app.vim_selection(&lo, &hi) : ed.has_selection();
        if (!chosen) {
            const u64 line = ed.buf.line_of(ed.cursor());
            lo = ed.buf.line_start(line), hi = ed.line_end(line);
            if (step && line + 1 < ed.buf.line_count()) {
                ed.move_to(ed.buf.line_start(line + 1), false);
                app.scroll_to_cursor();
            }
        }
        return ed.buf.text(lo, hi - lo);
    }
    void front_edit(u64 at, u64 to, const std::string& with) override {
        if (app.pane_ && app.pane_->doc) app.pane_->doc->ed.replace(at, to, with);
    }
    std::vector<std::pair<u64, u64>> front_chosen() override { return app.pane_ && app.pane_->doc ? app.carets_chosen() : std::vector<std::pair<u64, u64>>(); }
    bool front_changes(const std::vector<TextChange>& changes, const std::vector<u64>& carets) override { return app.pane_ && app.pane_->doc && app.text_changes(changes, carets); }
    bool vendor_refuse(Doc& d) override { return app.vendor_refuse(d); }
    bool is_open(const std::string& path) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& o : p->docs)
                if (!o->ed.path.empty() && full_path(o->ed.path) == path) return true;
        return false;
    }
    bool syntax_of(const std::string& path, std::string* lang, std::string* text) override {
        Doc* d = nullptr;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& o : p->docs)
                if (!d && !o->ed.path.empty() && full_path(o->ed.path) == path) d = o.get();
        if (!d) return false;
        const std::string first = d->ed.buf.text(0, d->ed.buf.line_start(1));
        *lang = d->lang.empty() ? Syntax::language_for(d->ed.path, first, app.cfg_.grammars) : d->lang;
        if (lang->empty() || !d->syntax.active()) return lang->clear(), false;
        *text = d->ed.buf.text(0, d->ed.buf.size());
        return true;
    }
    bool open_file(const std::string& path, bool must_exist) override { return app.open_path(path.c_str(), must_exist); }
    bool open_report(const std::string& path, const std::string* written) override {
        std::string now;
        if (!written) app.reload_changed();
        if (!written && fs_read(path, &now)) written = &now;  // (a report open from before is read only, which reload_changed leaves alone)
        if (written) app.reread_written(path, *written);
        if (!app.open_path(path.c_str())) return false;
        if (app.pane_->doc) app.pane_->doc->read_only = true;
        app.markdown().open();
        return true;
    }
    void report_written(const std::string& path, const std::string& text) override { app.reread_written(path, text); }
    std::string front_chosen(u64 most, u64* first_line, bool* selected) override {
        *first_line = 0, *selected = false;
        if (!app.pane_ || !app.pane_->doc) return {};
        const Editor& ed = app.pane_->doc->ed;
        u64 lo = ed.sel_min(), hi = ed.sel_max();
        *selected = app.cfg_.modal ? app.vim_selection(&lo, &hi) : ed.has_selection();  // (Visual mode's, not the editor's own)
        const u64 from = *selected ? lo : 0, n = std::min<u64>(*selected ? hi - lo : ed.buf.size(), most);
        *first_line = ed.buf.line_of(from);
        return ed.buf.text(from, n);
    }
    void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int)> ended) override {
        const u64 term = app.builds().build_command(dir, cmd, title);
        if (!ended) return;
        ended = app.carry_asked(std::move(ended));
        if (term) app.ended_then_[term] = std::move(ended);
        else app.main_.post([ended = std::move(ended)] { ended(kClosed); });  // (no terminal could be opened: told as one that closed)
    }
    void python_send(std::string code) override { app.py_send(std::move(code)); }
    std::string python_for(const std::string& dir) override {
        if (const auto f = app.python().known(dir); f && !f->command.empty() && f->missing.empty()) return f->command;
        return {};
    }
    void matlab_command(const std::string& line, bool shown, std::function<void(int)> ended) override { app.matlab().command(line, shown, std::move(ended)); }
    void restart_servers() override { app.lsp().lsp_restart(); }
    void run_task(const std::string& dir, const std::string& cmd, const BuildTask& task) override { app.builds().build_command(dir, cmd, task.name, {}, &task); }
    void matlab_question(const std::string& what, const std::vector<std::string>& args, std::function<void(const std::string&, const std::string&)> done) override {
        app.matlab().question(what, args, std::move(done));
    }
    bool open_project(const std::string& dir) override { return app.project_open(dir); }
    void forward_port(const std::string& host, const std::string& typed) override { app.forwards().forward_open(host, typed); }
    void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done, bool whole) override {
        app.host_run(host, std::move(argv), std::move(cwd), std::move(done), whole);
    }
    void open_page(const std::string& title, std::string markdown, const std::string& url) override { app.docs().open(title, std::move(markdown), url); }
    void open_page_tables(const std::string& title, std::string markdown, PageTables tables) override { app.docs().open(title, std::move(markdown), {}, std::move(tables)); }
    u64 open_diagram(DiagramPage page) override { return app.diagram_tabs().open(std::move(page)); }
    void diagram_again(u64 tab, DiagramPage page) override { app.diagram_tabs().again(tab, std::move(page)); }
    bool diagram_click(Doc& d, float px, float py, int clicks) override { return app.sys_canvas().down(d, px, py, clicks) || (!app.sys_canvas().canvas(d) && app.diagram_tabs().click(d, px, py)); }
    bool diagram_drag(float px, float py) override { return app.sys_canvas().motion(px, py); }
    bool diagram_drop() override { return app.sys_canvas().up(); }
    void diagram_beside() override { app.diagram_tabs().beside(); }
    u64 diagram_follows(std::string* node) override { return app.diagram_tabs().follows(node); }
    std::string diagram_chosen() override { return app.diagram_tabs().chosen_about(); }
    void open_waves(const std::string& path, Pane* in, size_t in_at) override { app.wave_open(path, in, in_at); }
    void open_trace(const std::string& path) override { app.profiling().trace_open(path); }
    void show_waves(const std::string& path, bool front, bool again) override { app.wave_show(path, front, again); }
    void waves_changed(const std::string& path) override { app.wave_changed(path); }
    Doc* view_open(u64* id, const char* title) override {
        if (app.preview_here()) *id = 0;  // (in place of its file: a view of its own, though there is one elsewhere; from here on it is the one filled)
        return app.view_tab(*id, title);
    }
    bool view_fill(u64 id, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line, u64 col) override {
        Doc* d = id ? app.find_doc(id) : nullptr;
        if (!d) return false;
        app.view_tab_fill(*d, std::move(text), std::move(off), std::move(style), line, col);
        return true;
    }
    bool view_tail(u64 id, u64 from, const std::string& text, const std::vector<u32>& off, const std::vector<u8>& style, i64 line, u64 col) override {
        Doc* d = id ? app.find_doc(id) : nullptr;
        if (!d || !d->marks || d->ed.buf.line_count() != from + 1) return false;
        app.view_tab_tail(*d, from, text, off, style, line, col);
        return true;
    }
    bool tab_open(u64 id) override { return id && app.find_doc(id); }
    bool tab_in_front(u64 id) override { return id && app.pane_ && app.pane_->doc && app.pane_->doc->id == id; }
    i64 tab_cursor_line(u64 id) override {
        const Doc* d = id ? app.find_doc(id) : nullptr;
        return d ? static_cast<i64>(d->ed.buf.line_of(d->ed.cursor())) : -1;
    }
    std::string tab_cursor_text(u64 id) override {
        const Doc* d = id ? app.find_doc(id) : nullptr;
        if (!d) return {};
        const u64 l = d->ed.buf.line_of(d->ed.cursor());
        return d->ed.buf.text(d->ed.buf.line_start(l), d->ed.line_end(l) - d->ed.buf.line_start(l));
    }
    void view_faults(u64 id) override {
        if (Doc* d = id ? app.find_doc(id) : nullptr) d->style_bits[5] = kInkDiagnostic << kCellInkShift;
    }
    std::string tab_text(u64 id) override {
        const Doc* d = id ? app.find_doc(id) : nullptr;
        return d ? d->ed.buf.text(0, d->ed.buf.size()) : std::string();
    }
    bool view_keys() override { return !(app.cfg_.modal && app.vim_->mode() != Vim::kNormal); }
    void key_taken() override { app.terms().drop_text(); }
    void open_at(const std::string& path, u64 line, u64 col) override {
        if (!app.open_path(path.c_str())) return;
        Doc& d = *app.pane_->doc;
        if (d.loading) {
            d.goto_line = line, d.goto_col = col, d.goto_utf16 = false;
        } else {
            const u64 to = std::min<u64>(line, d.ed.buf.line_count() - 1);
            d.ed.move_to(std::min<u64>(d.ed.buf.line_start(to) + col, d.ed.line_end(to)), false);
            app.scroll_to_cursor();
            app.jump_landed();
        }
    }
    bool go_to(const std::string& path, u32 line, u32 col) override { return app.go_to_place(path, line, col); }
    void open_table(const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) override {
        app.tables().open_source(name, std::move(make), std::move(enter));
    }
    void retitle_front(const std::string& title) override {
        if (!app.pane_ || !app.pane_->doc) return;
        app.pane_->doc->title = title;
        app.dirty_ = true;
    }
    void open_picture(const std::string& path) override { app.images().open(path); }
    void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen, const std::string& typed) override {
        app.find_choose_item(prompt, std::move(items), std::move(chosen), typed);
    }
    void choose_some(const std::string& prompt, std::vector<std::string> items, std::function<void(const std::vector<int>&)> chosen) override {
        app.find_choose_item(prompt, std::move(items), [chosen](int i) {
            if (i >= 0) chosen({i});
        });
        app.find_on_mark([chosen](std::vector<int> marked) {
            if (!marked.empty()) chosen(marked);
        });
    }
    void choose_dropped(std::function<void()> dropped) override { app.find_on_drop(std::move(dropped)); }
    void choose_typed(AskTake typed) override { app.find_take_typed(std::move(typed)); }
    void ask(const std::string& prompt, const std::string& typed, AskTake answered, AskKeep keep) override {
        app.find_choose(App::kFindInput, prompt, typed, std::move(answered), false, keep);
    }
    void ask_hidden(const std::string& prompt, AskTake answered) override { app.find_ask_hidden(prompt, std::move(answered)); }
    void ask_file(const std::string& prompt, const std::string& start, AskTake picked) override {
        app.find_choose(App::kFindOpen, prompt, start, std::move(picked));
    }
    void ask_folder(const std::string& prompt, const std::string& start, AskTake picked) override {
        app.find_choose(App::kFindFolder, prompt, start, std::move(picked));
    }
    AskRefuse ask_again() override { return app.find_ask_again(); }
    void quickfix(std::string title, std::vector<ResultHit> hits) override {
        app.qf_set(std::move(title), std::move(hits));
        app.qf_open();
    }
    void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) override {
        if (*set) app.build_forget(*set);
        else *set = app.next_doc_id_++;
        app.builds().build_crashes(*set, title, std::move(found));
    }
    void forget_problems(u64 set) override { app.build_forget(set); }
    void own_problems(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) override {
        app.builds().build_given(name, kind, std::move(found));
    }
    void watch_live(const std::vector<std::string>& exprs) override { app.dbg().debug_live_add_many(exprs); }
    bool term_lines(const Doc& d, TermLines* out, size_t most) override { return app.terms().lines(d, out, most); }
    void table_cell_inks(u64 doc, const std::vector<std::array<u64, 3>>& inks) override { app.tables().cell_inks(doc, inks); }
    bool open_place(const std::string& path, u64 line, u64 col) override { return app.open_place(OpenAsk{path, line, col}); }
    std::vector<std::pair<Doc*, std::shared_ptr<LinkTab>>> term_links() override { return app.terms().links(); }
    std::vector<std::pair<u64, std::string>> monitor_lines() override {
        std::vector<std::pair<u64, std::string>> out;
        for (const Doc* const d : app.terms().all())
            if (const std::shared_ptr<StreamTab> st = TermTabs::stream(*d->term)) std::ranges::move(st->timed_lines(), std::back_inserter(out));
        return out;
    }
    const std::vector<BuildProblem>& build_problems() override { return app.builds().build_problems(); }
    size_t panel_problem() override { return app.panel_problem(); }
    void reload_changed() override { app.reload_changed(); }
    bool tcl_vivado_running() override { return app.tcl().vivado_running(); }
    bool tcl_vivado_there() override { return app.tcl().vivado_there(); }
    u64 tcl_send(const std::string& cmd, std::function<void(const TclEvent&)> quiet) override { return app.tcl().send(cmd, quiet); }
    void design_registers(std::function<void(std::shared_ptr<const RegSpace>)> then) override { app.bus_regs().when_read(std::move(then)); }
    void hw_tcl(const std::string& tcl, std::function<void(bool ok, const std::string& text)> then) override { app.ila().hw_tcl(tcl, std::move(then)); }
    std::vector<TrigSignal> ila_probes() override { return app.ila().probes(); }
    void ila_run_program(const std::string& name, u32 minutes, std::function<bool(const std::vector<TrigSignal>&, std::string*, std::string*)> make, std::function<void(const std::string&)> done) override { app.ila().run_program(name, minutes, std::move(make), std::move(done)); }
    bool settle_until(const std::function<bool()>& done, u64 limit_ms) override { return app.settle_until(done, limit_ms); }
    bool confirm(const std::string& what, const char* yes, const char* no, bool enter_yes) override { return app.confirm(what, yes, no, enter_yes); }
    void build_changed() override { app.build_changed(); }
    bool trusted_for(const std::string& root, const BuildTask& t) override { return app.trusted_for(root, t); }
    bool trusted_to_run(const std::string& root, const std::string& name, const std::string& what, const std::string& whose) override { return app.trusted_to_run(root, name, what, whose); }
    bool run_config_trusted() override {
        const BuildTask* c = app.run_config();
        return !c || app.trusted_for(app.build_root(), *c);
    }
    void run_config_take() override { app.builds().run_config_take(); }
    const RunEnvironment* run_environment() override { return app.run_environment(); }
    i64 run_config_pid() override { return app.builds().run_config_pid(); }
    std::shared_ptr<const HdlIndex> hdl_index_now() override { return app.hdl().hdl_index_now(); }
    std::shared_ptr<const FileList> hdl_project_list(std::string* path, const std::string& folder) override { return app.hdl().hdl_project_list(path, folder); }
    void find_preview_item(const std::string& prompt, std::vector<std::string> items, size_t at, std::function<void(int)> moved, std::function<void(int)> chose, std::function<void()> cancelled) override { app.find_preview_item(prompt, std::move(items), at, std::move(moved), std::move(chose), std::move(cancelled)); }
    void set_language(Doc& d, const std::string& lang) override { app.set_language(d, lang); }
    void panel_show_problems() override { app.panel_show_problems(); }
    void panel_problem_seen(size_t i) override { app.panel_problem_seen(i); }
    void library_sync(bool again) override { app.doc_library().sync(again); }
    bool reread_text(u64 id, const std::string& text) override {
        Pane* where = nullptr;
        Doc* d = id ? app.find_doc(id, &where) : nullptr;
        if (!d || !where) return false;
        app.reread(*where, *d, &text);
        if (app.cfg_.modal && app.pane_->doc == d) app.vim_attach();
        return true;
    }
    void doc_arrived(u64 id) override {
        Pane* where = nullptr;
        if (Doc* d = app.find_doc(id, &where); d && where) app.remote_opened(*where, *d, false);
    }
    void vim_attach() override { app.vim_attach(); }
    void paste(const std::string& text) override {
        Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        if (!d) return;
        if (app.cfg_.modal) {
            app.vim_attach();
            app.vim_->set_register('"', text, false);
            app.vim_->keys(d->ed, app.vim_->mode() == Vim::kInsert || app.vim_->mode() == Vim::kReplace ? "<C-r>\"" : "p");
            app.vim_after(Vim::kHandled);
        } else {
            d->ed.insert(text);
            app.scroll_to_cursor();
        }
    }
    bool remote_errand(std::function<std::function<void()>(std::stop_token)> work) override { 
        if (!app.user_asked_) return app.remote().errand(std::move(work));
        return app.remote().errand([a = &app, work = std::move(work)](std::stop_token stop) -> std::function<void()> {
            std::function<void()> then = work(stop);
            if (!then) return {};
            return [a, then = std::move(then)] {
                const AskedScope scope(a->user_asked_, true);
                then();
            };
        });
    }
    void panel_focus(bool on) override { app.panel_focus(on); }
    void panel_refresh() override { app.panel_refresh(); }
    void tree_reveal(const std::string& path) override { app.panel_reveal_path(path); }
    void browse_tree(const std::string& address) override { app.browse_tree(address); }
    void pr_run(std::vector<std::string> args, std::function<void(int, const std::string&, const std::string&)> done) override { app.github().run(std::move(args), done); }
    const std::vector<std::pair<u32, std::string>>& hdl_benches(const Doc& d) override { return app.fpga_gen().hdl_benches(d); }
    void docs_url(const std::string& url, bool known_host) override { app.docs().url(url, known_host); }
    bool on_show(u64 id) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p->doc && p->doc->id == id) return true;
        return false;
    }
    size_t test_take_coverage(std::vector<std::pair<std::string, FileCoverage>> files, const std::string& root) override { return app.testing().take_coverage(std::move(files), root); }
    std::vector<WaveView*> wave_views(bool front) override { return app.wave_views(front); }
    void build_crashes(u64 doc, const std::string& title, std::vector<BuildProblem> found) override { app.builds().build_crashes(doc, title, std::move(found)); }
    bool build_live() override { return app.build_live(); }
    bool debug_running() override { return app.dbg().debug_running(); }
    void table_show_source(const std::string& title, std::unique_ptr<TableSource> src) override { app.tables().show_source(title, std::move(src)); }
    u64 table_show_rows(TableRows rows) override { return app.tables().show_rows(std::move(rows)); }
    bool table_add_rows(u64 tab, std::vector<TableRow> more) override { return app.tables().add_rows(tab, std::move(more)); }
    void table_feed(u64 tab, TableFeed feed) override { app.tables().feed(tab, std::move(feed)); }
    TableCursor table_cursor(u64 tab) override { return app.tables().cursor(tab); }
    Doc* log_show(u64* id, LogGiven log) override { return app.system_log().show(id, std::move(log)); }
    std::vector<u64> table_shown(u64 tab) override { return app.tables().shown_ids(tab); }
    Doc* asm_tab_of(Doc* d) override { return app.assembly().asm_tab_of(d); }
    void save_docs(const std::vector<u64>& ids) override { app.save_docs(ids); }
    void matlab_console() override { app.matlab().console(); }
    long matlab_pid() override { return app.matlab().ui().pid; }
    bool debug_attached_to(i64 pid) override { return app.dbg().debug_attached_to(pid); }
    void debug_attach_quiet(i64 pid, const std::string& name, const std::vector<std::string>& quiet) override {app.dbg().debug_attach(pid, {}, name);
        app.dbg().debug_quiet_signals(quiet);
    }
    void debug_qemu_replay(const std::string& dir) override { app.dbg().debug_qemu_replay(dir); }
    void debug_rr_replay(const std::string& dir) override { app.dbg().debug_rr_replay(dir); }
    void build_first(const std::string& what, std::function<void()> go, const BuildTask* config, std::function<void(const std::string&)> no) override { app.builds().build_first(what, std::move(go), config, std::move(no)); }
    std::vector<std::string> build_programs() override { return app.cmake().programs(); }
    bool run_config_choose(const std::string& name) override { return app.run_config_choose(name); }
    bool command_by_title(std::string_view title, RunBy by) override { return app.command_by_title(title, by); }
    void hdl_go_path(const std::string& path, const std::string& file, u32 line) override { app.hdl().hdl_go_path(path, file, line); }
    void outline_show(std::vector<LspSymbol> list, u64 pick) override { app.lsp().outline_show(std::move(list), pick); }
    bool outline_docked() override { return app.outline_dock_ask_; }
    void find_ask_footer(const std::string& question, bool warning) override { app.find_ask_footer(question, warning); }
    void flash_forget() override { app.flashing().forget(); }
    void hex_edit(const std::string& path, u64 offset, std::function<void(bool)> then) override { app.hex_open(path, static_cast<i64>(offset), std::move(then)); }
    u64 hex_tab(const std::string& path) override {
        const Doc* d = app.hex_doc(path);
        return d ? d->id : 0;
    }
    std::string hex_file(u64 tab) override { return app.hex_file(tab); }
    bool hex_bytes(u64 tab, std::string* bytes, std::string* why) override {
        const Doc* d = app.find_doc(tab);
        return d && d->hex ? hex_parse(d->ed.buf.text(0, d->ed.buf.size()), bytes, why) : (*why = "its hex view is closed", false);
    }
    u64 hex_cursor(u64 tab) override { return app.hex_cursor(tab); }
    void hex_light(u64 tab, const HexLit& lit, bool go) override { app.hex_light(tab, lit, go); }
    void struct_layout(const std::string& spec, const std::string& near, const StructAbi& abi, std::function<void(const StructLayout* s, const std::string& why)> then) override { app.struct_layout(spec, near, abi, std::move(then)); }
    u64 hexdiff_files(const std::string& a, const std::string& b, std::string name_a, std::string name_b) override { return app.hexdiffs().files(a, b, std::move(name_a), std::move(name_b)); }
    bool gitlab_origin() override { return app.gitlab().origin(); }
    void gitlab_pipelines(i64 mr) override { app.gitlab().pipelines(mr); }
    std::string git_forge() override { return app.git().forge(); }
    ForgeServer& forge_server() override {
        if (app.git().forge() == "gitea") return app.gitea();
        return app.github();
    }
    bool forge_served(const char* what) override {
        const std::string f = app.git().forge();
        if (f.empty() || f == "github" || f == "gitea") return true;
        app.notify(std::string(what) + " in blit are GitHub's, GitLab's (through glab), Gitea's and Forgejo's: origin is on a " + f + " server", 1);
        return false;
    }
    u32 test_take_outcomes(const std::vector<TestOutcome>& outcomes) override { return app.testing().take_outcomes(outcomes); }
    bool tcl_vivado() override { return app.tcl().vivado(); }
    void open_url(const std::string& url) override { app.open_url(url); }
    void open_link_outside(const std::string& url) override { app.open_link_outside(url); }
    std::string git_origin() override { return app.git().origin(); }
    void git_refresh() override { if (app.cfg_.git) app.git_->refresh(); }
    void build_tab_changed() override { ++app.build_counts_.gen; }
    void gpu_dump_open(const std::string& path) override { app.gpu_dumps().dump_open(path); }
    u64 term_open(const std::string& dir, const std::string& command, const std::string& title) override { return app.term_open(dir, command, title); }
    void json_tree_from(const std::string& key, const std::string& name, std::function<bool(std::stop_token, std::string*, std::string*)> read) override { app.json_trees().open_from(key, name, std::move(read)); }
    bool window_shown() override { return !app.win_ || !(SDL_GetWindowFlags(app.win_) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED)); }
    const PictureInfo* picture_made(const std::string& name, const u8* rgba, int w, int h, bool opaque) override { return app.images().made(name, rgba, w, h, opaque); }
    std::shared_ptr<ImageView> picture_view(const std::string& name) override { return app.images().view(name); }
    Doc* new_doc_behind(const std::function<void(Doc&)>& fill) override {
        Pane* keep = app.pane_;
        const size_t tab = app.pane_->tab;
        Doc* p = app.add_doc(app.pane_->tab + 1);
        fill(*p);
        app.pane_ = keep;
        app.tab_show(tab);
        return p;
    }
    TabLooks tab_looks() override { return app.tab_looks(); }
    std::string build_chosen() override { return app.build_chosen(); }
    void build_results(u64 doc, const std::string& words) override { app.builds().build_results(doc, words); }
    void docs_replace(const std::string& title, std::string markdown, PageTables tables) override { app.docs().replace(title, std::move(markdown), std::move(tables)); }
    void picture_tab(const std::string& title, const std::string& picture) override {
        for (const std::unique_ptr<Pane>& pane : app.panes_)
            for (size_t i = 0; i < pane->docs.size(); ++i)
                if (pane->docs[i]->image && pane->docs[i]->title == title) {
                    app.focus_pane(pane.get());
                    app.tab_show(i);
                    return;
                }
        Doc* d = app.add_doc(app.pane_->tab + 1);
        d->title = title;
        d->read_only = true;
        d->image = app.images().view(picture);
        app.tab_show(app.pane_->tab + 1);
        app.dirty_ = true;
    }
    bool hdl_wait_far(std::function<void()> then) override { return app.hdl().hdl_wait_far(std::move(then)); }
    void hdl_wave_add(const std::string& module, const std::string& name) override { app.hdl().hdl_wave_add(module, name); }
    void schematic_open(bool fsm, std::string cone) override { app.hdl().schematic_open(fsm, std::move(cone)); }
    bool state_machine_shown(const Doc& d, std::string* name, std::string* mermaid) override { return app.hdl().state_machine_shown(d, name, mermaid); }
    void find_live_rows(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) override { app.find_live_rows(prompt, typed, std::move(chose)); }
    void find_set_items(std::vector<std::string> items) override { app.find_set_items(std::move(items)); }
    bool find_open() override { return app.find_open_; }
    Doc* tab_titled(const std::string& title, const std::function<bool(const Doc&)>& kind) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (size_t i = 0; i < p->docs.size(); ++i)
                if (kind(*p->docs[i]) && p->docs[i]->title == title) {
                    app.focus_pane(p.get());
                    app.tab_show(i);
                    app.panel_focus(false);
                    return p->docs[i].get();
                }
        return nullptr;
    }
    void pdf_open_beside(const std::string& path, int page, const std::string& find) override {
        if (pdf_beside(path)) app.pdfs().show(page, find);
    }
    void pdf_open_passage(const std::string& path, const PdfPassage& passage) override {
        if (pdf_beside(path)) app.pdfs().show(passage);
    }
    bool pdf_beside(const std::string& path) {
        Pane* where = nullptr;
        size_t at = 0;
        if (!app.find_open(path, &where, &at) && !app.pane_->doc->pdf && !app.pane_->doc->docs) {
            Pane* into = nullptr;
            if (Doc* d = app.docs().tab(false)) app.find_doc(d->id, &into, nullptr);
            if (!into) into = app.split_pane(app.pane_, kEdgeRight);
            if (into) app.focus_pane(into);
            if (into && into->docs.empty()) {  // (a split just made: an empty file there, which the PDF takes the place of)
                app.add_doc(0);
                app.tab_show(0);
            }
        }
        return app.open_path(path.c_str(), true) && app.pane_->doc->pdf;
    }
    u32 front_view() override { return app.focus_view_; }
    void frame_now() override { app.frame(); }
    void popups_close() override { app.lsp().lsp_close(LspFeature::kPopAll); }
    bool redraw_due() override { return app.dirty_; }
    Font& font() override { return *app.font_; }
    void find_wait(const std::string& what) override { app.find_wait(what); }
    bool find_waiting(const std::string& prompt) override { return app.find_waiting(prompt); }
    std::string gpu_hip_pass(std::string* arch) override { return app.assembly().gpu_hip_pass(std::move(arch)); }
    void tests_find() override { app.testing().find(); }
    void lsp_notify(const std::string& server, const std::string& method, const std::string& params) override { app.lsp_->notify_named(server, method, params); }
    bool lsp_diagnostics(u64 doc, std::vector<Diagnostic>* out) override {
        if (app.lsp_->front() != doc) return false;
        *out = app.lsp_->diagnostics();
        return true;
    }
    bool lsp_apply(const LspWorkspaceEdit& e, std::string* said, const EditHow& how) override { return app.lsp().lsp_apply(e, said, how); }
    i64 problem_picked() override { return app.problem_picked(); }
    void float_box(std::string title, std::vector<std::string> lines, bool at_cursor) override {
        if (!at_cursor) return app.modal().float_box(std::move(title), std::move(lines));
        if (!app.script_ensure()) return;
        App::ScriptUi& s = *app.script_;
        ScriptUi::Float f;
        f.id = s.next_float++;
        f.lines = std::move(lines);
        f.title = std::move(title);
        f.at = kAtCursor;
        f.doc = app.pane_->doc->id;
        f.cursor = app.pane_->doc->ed.cursor();
        s.floats.push_back(std::move(f));
        app.dirty_ = true;
    }
    u64 build_problem_doc(size_t i) override { return app.builds().build_problem_doc(i); }
    std::string task_command(u64 doc) override { return app.build_run_command(doc); }
    bool run_task_key(const std::string& key) override {
        app.builds().build_choose(key);
        if (app.build_chosen() != key) return false;
        app.builds().build_run(-1);
        return true;
    }
    std::function<std::string(const std::string& dir, const std::string& top)> python_waiter() override {
        return [py = app.python().ui()](const std::string& dir, const std::string& top) { return PythonFeature::wait_for(py, dir, top); };
    }
    std::vector<TestRunner> test_runners() override { return app.test_runners(); }
    bool lab_hdl() override { return app.lab_hdl(); }
    void counterexample(const std::string& dump, const std::string& path, u32 line) override { app.sv().cex_property(dump, path, line); }
    bool hdl_bench_at(const Doc& d, u64 line, std::string* name) override { return app.fpga_gen().hdl_bench_at(d, line, name); }
    void hdl_run_testbench(const std::string& which) override { app.fpga_gen().hdl_run_testbench(which); }
    bool testbench_in_front(SimConfig* out, std::string* folder) override { return app.fpga_gen().testbench_in_front(out, folder); }
    bool gutter_line(float x, float y, u64* line, bool second) override {
        const int px = static_cast<int>(x * app.density_), py = static_cast<int>(y * app.density_), ch = app.text_ch();
        const Pane& p = *app.pane_;
        const int cw = app.text_cw();
        const bool two = p.doc->gutter_debug && app.gutter_px();
        const int x0 = p.x0 + (second ? cw : 0), x1 = second ? x0 + cw : p.x0 + cw + (two ? 0 : app.look().edge);
        if ((second && !two) || px < x0 || px >= x1 || py < p.text_y || py >= p.y1) return false;
        const i64 r = py - p.text_y + std::llround(p.scroll_y);
        if (r < 0 || static_cast<u64>(r / ch) >= app.view_line_count()) return false;
        *line = app.line_of_row(static_cast<u64>(r / ch));
        return true;
    }
    void debug_pytest(const std::string& root, const std::string& id, const std::vector<std::string>& args, const std::vector<std::string>& env, const std::string& module) override {
        app.dbg().debug_pytest(root, id, args, env, module);
    }
    void debug_once_in(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env) override {
        app.dbg().debug_take_once(program, args, cwd, env);
        app.debug().start();
    }
    void debug_call_at_stops(const std::string& program, const std::string& expression, std::function<void(const std::string&)> then) override {
        app.dbg().debug_call_at_stops(program, expression, std::move(then));
    }
    void debug_sim(const std::string& root, const std::string& arguments, std::function<void(u64, const std::string&, bool)> stopped) override { app.dbg().debug_sim(root, arguments, std::move(stopped)); }
    bool debug_simulation() override { return app.dbg().debug_simulation(); }
    bool debug_sim_here() override { return app.sim_debug().start_here(); }
    void debug_scripts(std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun) override { app.dbg().debug_scripts(std::move(serve), begun); }
    bool debugging_scripts() override { return app.debug().made() && app.dbg().debugging_scripts(); }
    bool debug_scripts_here() override { return app.script_debug().start_here(); }
    void debug_cell(const std::string& name, std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun, std::function<void()> again) override {
        app.dbg().debug_cell(name, std::move(serve), begun, std::move(again));
    }
    bool debug_cell_here() override { return app.cell_debug().start_here(); }
    void debug_python_listen(i64 port, int wait_s) override { app.dbg().debug_py_listen("127.0.0.1", port, wait_s); }
    void term_stop(u64 doc, bool hard) override { app.terms().stop(doc, hard); }
    void matlab_test_diff_show(const std::string& name, const std::string& message) override { app.matlab().test_diff_show(name, message); }
    bool build_first_busy() override { return app.build_first_busy(); }
    bool build_wait() override { return app.build_wait(); }
    void build_read(const std::string& path) override { app.build_read(path); }
    void open_table_file(const std::string& path, Pane* in, size_t in_at, std::string* bytes) override { app.tables().open(path, in, in_at, bytes); }
    void take_profile(std::shared_ptr<Profile> p) override { app.profiling().prof_take_profile(std::move(p)); }
    void debug_core(const std::string& program, const std::string& core) override { app.dbg().debug_core(program, core); }
    void debug_core_kept(const std::string& dir, const std::string& exe, i64 pid) override { app.dbg().debug_core_kept(dir, exe, pid); }
    void remarks_kept(std::shared_ptr<const std::vector<std::pair<std::string, Remark>>> kept) override { app.remarks_kept_ = std::move(kept); }
    i64 build_problem_here() override { return app.clang_tools().build_problem_here(); }
    std::stop_source telling_job(std::function<std::function<void()>(std::stop_token, const Tell&)> work) override {
        return app.cpp_job_telling([work = std::move(work)](std::stop_token stop, const App::CppTell& tell) -> std::function<void(App&)> {
            const auto here = [](std::function<void()> then) -> std::function<void(App&)> {
                if (!then) return {};
                return [then = std::move(then)](App&) { then(); };
            };
            return here(work(std::move(stop), [&](std::function<void()> then) { tell(here(std::move(then))); }));
        });
    }
    void redraw() override { app.dirty_ = true; }
    MainQueue& main_queue() override { return app.main_; }
    void vhdl_testbench_run(const std::string& which) override { app.vhdl_benches().run_vhdl_testbench(which); }
    const SimConfigs* sim_configs(const std::string& root) override { return app.sv().configs(root, nullptr); }
    bool hdl_text(const std::string& file, std::string* text) override { return app.hdl().hdl_text(file, text); }
    void jump_record() override { app.jump_record(); }
    void script_run(std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) override { app.script_run(std::move(argv), std::move(cwd), std::move(done)); }
    void find_preview_own() override { app.find_preview_own(); }
    void find_preview_given(ListPreview p) override { app.find_preview_given(std::move(p)); }
    void find_notes(std::vector<std::string> notes) override { app.find_notes(std::move(notes)); }
    void find_reasons(std::vector<std::string> why) override { app.find_reasons(std::move(why)); }
    void timing_show(std::vector<TimingPath> paths, const std::string& source, const std::string& dir) override { app.fpga_runs().timing_set(std::move(paths), source, dir, false); }
    void fpga_modules(const std::string& kind) override { app.fpga_use().modules(kind); }
    void floorplan_path(size_t which) override { app.floorplan().show_path(which); }
    void netlist_path(size_t which) override { app.netlist().show_path(which); }
    bool vim_idle() override { return app.vim_->mode() == Vim::kNormal && !app.vim_->pending() && app.vim_->showcmd().empty(); }
    Doc* dock_tab(u64* id, const std::string& title) override {
        Pane* const from = app.pane_;
        Pane* where = nullptr;
        size_t at = 0;
        Doc* d = *id ? app.find_doc(*id, &where, &at) : nullptr;
        Pane* dock = nullptr;
        if (!d) {
            dock = app.dock_show(from);
            d = *id ? app.find_doc(*id, &where, &at) : nullptr;  // (back with the terminals' split, if it was there)
        }
        if (!d) {
            where = dock ? dock : from;
            app.pane_ = where;
            at = where->docs.size();
            d = app.add_doc(at);
            d->read_only = true;
            d->no_numbers = true;
            *id = d->id;
            app.pane_ = from;
        }
        d->title = title;
        app.pane_ = where;
        app.tab_show(at);
        app.pane_ = from;
        app.place_panes(app.px_w_, app.px_h_);
        app.focus_pane(where);
        app.panel_focus(false);
        return d;
    }
    void tab_cursor_shown(u64 id) override {
        Pane* where = nullptr;
        if (Doc* d = app.find_doc(id, &where); !d || where->doc != d) return;
        Pane* const keep = app.pane_;
        app.pane_ = where;
        app.scroll_to_cursor();
        app.pane_ = keep;
    }
    void open_file_aside(const std::string& path, u64 away_from) override {
        Pane* const keep = app.pane_;
        Pane* where = nullptr;
        app.find_doc(away_from, &where);
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p.get() != where && p.get() != app.dock_pane() && !p->floating) {
                app.pane_ = p.get();
                break;
            }
        app.open_path(path.c_str());
        app.pane_ = keep;
    }
    void focus_kept(const std::function<void()>& work) override {
        Pane* const keep = app.pane_;
        work();
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p.get() == keep) app.focus_pane(keep);
    }
    u64 term_run(const std::string& dir, const std::string& cmd, const std::string& title) override { return app.builds().build_command(dir, cmd, title); }
    void sim_ended(u64 term, const std::string& dir, const std::string& waves, i64 started, std::function<void()> again) override { app.sim_runs().ended(term, dir, waves, started, std::move(again)); }
    void sim_again_by(std::function<void()> again, const std::string& waves) override { app.sim_runs().again_by(std::move(again), waves); }
    void script_event(const std::string& pattern, const std::string& file, std::vector<ScriptField> data) override {
        if (!app.script_ || !(app.script_->mask & script::bit(script::kEvUser))) return;
        ScriptUi::Queued q{script::kEvUser, app.pane_->doc->id, file, pattern, {}};
        for (ScriptField& f : data) q.data.push_back({std::move(f.key), std::move(f.text), f.num, f.kind});
        app.script_->queue.push_back(std::move(q));
    }
    void text_compare(const std::string& title, const std::string& path_a, const std::string& name_a, std::string a, const std::string& path_b, const std::string& name_b, std::string b) override {
        HexSide sa, sb;
        sa.path = path_a, sa.name = name_a, sa.bytes = std::move(a), sa.have = true;
        sb.path = path_b, sb.name = name_b, sb.bytes = std::move(b), sb.have = true;
        Doc& tab = app.hexdiffs().tab_for(title);
        app.hexdiffs().run(tab, std::move(sa), std::move(sb), kDiffText);
    }
    void markdown_view() override { app.markdown().open(); }  // (a Graphviz file's or a block design's: its diagram tab, appmarkdown.cpp)
    bool wave_go_time(const TextPlace& time) override { return app.wave_go_time(time); }
    WaveView* wave_in_use(u64* doc) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p->doc && p->doc->wave) {
                if (doc) *doc = p->doc->id;
                return p->doc->wave.get();
            }
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& d : p->docs)
                if (d->wave) {
                    if (doc) *doc = d->id;
                    return d->wave.get();
                }
        return nullptr;
    }
    void wave_add_var(WaveView& v, u32 var) override { app.wave_add_var(v, var); }
    void wave_first_decoder(WaveView& v, const std::string& line) override { app.wave_first_decoder(v, line); }
    void wave_first_rows(WaveView& v, std::function<WaveFirst(const Wave&)> first) override { app.wave_first_rows(v, std::move(first)); }
    void wave_timing_log(const std::string& dump, const std::string& text) override { app.wave_timing_log(dump, text); }
    void wave_read_if_changed(WaveView& v, bool known) override { app.wave_read_if_changed(v, known); }
    void wave_names_again() override { app.wave_names_again(); }
    void tab_to_front(u64 id) override {
        Pane* p = nullptr;
        size_t t = 0;
        if (!app.find_doc(id, &p, &t) || p->tab == t) return;
        Pane* const keys = app.pane_;
        app.focus_pane(p);
        app.tab_show(t);
        app.focus_pane(keys);
    }
    u64 new_id() override { return app.next_doc_id_++; }
    void pio_check(const std::string& path) override { app.pio().source_check(path); }
    void pins_saved(const std::string& path) override { app.pins().saved(path); }
    void sim_run() override { app.sv().run_once({}, {}); }
    std::shared_ptr<const FileList> sim_project_list(const std::string& root, std::string* list) override { return app.sv().project_list(root, list); }
    bool lsp_has_command(const std::string& name) override {
        for (const auto& [n, server] : app.lsp_->commands())
            if (n == name) return true;
        return false;
    }
    std::vector<LspWorkspaceEdit> lsp_files_moved(const std::vector<std::pair<std::string, std::string>>& moves) override { return app.lsp().lsp_files_moved(moves); }
    bool lsp_ask_command(const std::string& name, const std::string& args, std::function<void(const std::string& result, bool failed)> then) override { return app.lsp().lsp_ask_command(name, args, std::move(then)); }
    void find_on_side(std::function<bool(int, bool)> fn) override { app.find_on_side(std::move(fn)); }
    void find_set_rows(std::vector<std::string> items, size_t at) override { app.find_set_rows(std::move(items), at); }
    size_t pictures_unmade(const std::function<bool(const std::string&)>& named) override { return app.images().unmade(named); }
    float density() override { return app.density_; }
    std::vector<Doc*> front_docs() override {
        std::vector<Doc*> out;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p->doc) out.push_back(p->doc);
        return out;
    }
    void lsp_set_python(const std::string& dir, const std::string& exe) override { app.lsp_->set_python(dir, exe); }
    bool nb_script(const Doc& d) override { return NotebookFeature::script(d); }
    std::optional<PyFound> python_known(const std::string& dir) override { return app.python().known(dir); }
    void python_when(const std::string& dir, std::function<void()> then) override { app.python().when(dir, std::move(then)); }
    void python_exe_when(const std::string& dir, std::function<void(const std::string& exe)> then) override {
        if (dir.empty() || is_remote(dir)) return then({});
        app.python().when(dir, [this, dir, then] {
            const std::optional<PyFound> py = app.python().known(dir);
            then(py && py->missing.empty() ? py->exe : std::string());
        });
    }
    void python_again(bool full) override { app.python().again(full); }
    std::string python_named(const std::string& python, const std::string& root) override { return App::python_named(python, root); }
    void git_commit() override { app.git().command("commit", {}); }
    void git_checked(bool staged, const std::string& not_done, std::function<void()> go) override { app.git().checked(staged, not_done, std::move(go)); }
    void git_busy(bool more) override { app.git().busy(more); }
    u64 git_gen() override { return app.git().gen(); }
    void results_show(const std::string& title, std::vector<ResultHit> hits) override { app.results_show(title, std::move(hits), nullptr); }
    void pictures_recheck() override { app.images().recheck(); }
    void matlab_figure_asked(long pid) override { app.matlab().figure_asked(pid); }
    Doc* new_doc_beside() override {
        Pane* const editing = app.pane_;
        Pane* into = app.split_pane(editing, kEdgeRight);
        if (!into) into = editing;
        app.pane_ = into;
        Doc* d = app.add_doc(app.pane_->tab + 1);
        for (size_t i = 0; i < app.pane_->docs.size(); ++i)
            if (app.pane_->docs[i].get() == d) app.tab_show(i);
        app.pane_ = editing;
        return d;
    }
    void tab_shown_there(u64 id) override {
        Pane* where = nullptr;
        size_t at = 0;
        if (!app.find_doc(id, &where, &at) || !where || where->tab == at) return;
        Pane* const keys = app.pane_;
        app.pane_ = where;
        app.tab_show(at);
        app.pane_ = keys;
    }
    void tab_room(u64 id, int* w, int* h) override {
        Pane* in = nullptr;
        if (id) app.find_doc(id, &in);
        *w = 0, *h = 0;
        if (in) *w = in->x1 - in->x0, *h = in->y1 - in->text_y;
        else if (app.pane_) *w = (app.pane_->x1 - app.pane_->x0) / 2, *h = app.pane_->y1 - app.pane_->text_y;
    }
    long matlab_pid_here() override { return app.matlab().pid(); }
    Pane* keys_split() override { return app.pane_; }
    void keys_back(Pane* split) override { app.focus_pane(split); }
    Pane* tab_split(u64 id) override {
        Pane* where = nullptr;
        return id && app.find_doc(id, &where) ? where : nullptr;
    }
    void keys_to_main(bool anyway) override {
        if (!anyway && app.pane_ != app.dock_pane()) return;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p.get() != app.dock_pane() && !p->floating) {
                app.pane_ = p.get();
                return;
            }
    }
    bool vim_selected(u64* lo, u64* hi) override { return app.vim_selection(lo, hi); }
    bool build_has_matlab() override { return app.buildui_ && app.builds().build_has_matlab(); }
    void open_table_in(u64 doc, const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) override { app.tables().open_source(name, std::move(make), std::move(enter), doc); }
    bool plots_current(std::string* name, long* pid, std::string* path, std::string* title) override { return app.plots().current(name, pid, path, title); }
    void matlab_release_set(const std::string& release) override { app.cfg_.matlab_release = release; }
    void matlab_workspace() override { app.matlab().workspace(); }
    void matlab_value(const std::string& expr) override { app.matlab().value(expr); }
    std::string matlab_eval(const std::string& code, std::function<void(const MatlabSaid&)> each) override { return app.matlab().eval(code, std::move(each)); }
    void matlab_interrupt() override { app.matlab().interrupt(); }
    void matlab_restart() override { app.matlab().restart(); }
    std::string matlab_dump() override { return app.matlab().dump(); }
    void matlab_vars_stale() override { app.matlab().vars_stale(); }
    std::string matlab_running() override { return app.matlab().running(); }
    bool matlab_idle() override { return app.matlab().idle(); }
    u64 matlab_workspace_stamp() override { return app.matlab().workspace_stamp(); }
    bool matlab_workspace_copy(const std::string& file, const std::string& paths, const std::vector<std::string>& names, std::function<void(bool)> done) override {
        return app.matlab().workspace_copy(file, paths, names, std::move(done));
    }
    void md_view_beside(bool keep_keys) override {
        Pane* const keep = app.pane_;
        app.markdown().open();
        if (keep_keys) app.pane_ = keep;
    }
    bool picture_open_remote(const std::string& overview, InspectRemote remote) override { return app.images().open_remote(overview, std::move(remote)); }
    bool keys_taken_elsewhere() override { return app.find_open_ || app.panel_has_keyboard(); }
    bool nb_command_mode() override { return app.markdown().nb_command_mode(); }
    bool vim_command_line() override { return app.vim_->mode() == Vim::kCommand; }
    void comp_kernel(u64 anchor, std::vector<CompletionItem> items) override { app.lsp().comp_kernel(anchor, std::move(items)); }
    Doc* nb_of(Doc& d) override { return app.markdown().nb_of(d); }
    u32 nb_view_room(const Doc& src) override { return app.markdown().nb_view_room(src); }
    bool ran_there(const std::string& path) override { return app.ran_there(path); }
    bool build_run_named(const std::string& name) override { return app.builds().build_run_named(name); }
    const GitStatus* git_status_known() override { return app.git().status_known(); }
    const Vcs& git_vcs() override { return app.git().vcs(); }
    void git_choose(RevisionAsk ask) override { app.git().choose_revision(std::move(ask)); }
    const std::vector<GitCommit>* git_log_known() override { return app.git().log_known(); }
    const std::vector<GitBranch>* git_branches_known() override { return app.git().branches_known(); }
    const std::vector<GitStash>* git_stashes_known() override { return app.git().stashes_known(); }
    void git_act(std::vector<std::string> args, const std::string& label, std::string input) override { app.git().act(std::move(args), label, std::move(input)); }
    void git_run(std::vector<std::string> args, std::string label) override { app.git_->run(std::move(args), std::move(label)); }
    void git_text(u64 doc, std::vector<std::string> args, std::string label) override { app.git_->text(doc, std::move(args), std::move(label)); }
    void git_command(std::string_view name, const std::string& arg) override { app.git().command(name, arg); }
    void git_remote_add(const std::string& then) override { app.git_remotes().add(then); }
    void panel_show_git() override { app.panel_show_git(); }
    void git_switch_mark() override { app.git().switch_mark(); }
    void git_open_text(std::vector<std::string> args, const std::string& title) override { app.git().open_text(std::move(args), title); }
    void git_open_view(std::vector<std::string> args, const std::string& title, u8 kind, const std::string& path) override { app.git().open_view(std::move(args), title, kind, path); }
    void git_rebase_open(const std::string& base) override { app.git().rebase_open(base); }
    std::string pr_branch_state(const std::string& root, const std::string& branch) override { return app.prs().branch_state(root, branch); }
    void ci_show_run(i64 run, const std::string& title) override { app.ci().show_run(run, title); }
    void ci_log(i64 run, i64 job, const std::string& title) override { app.ci().log(run, job, title); }
    void gitlab_mrs() override { app.gitlab().mrs(); }
    void gitlab_branch_state(const std::string& root, const std::string& branch, std::function<void(const std::string&)> got) override {
        app.gitlab().branch_state(root, branch, std::move(got));
    }
    void theme_pick() override { app.pick_theme(); }
    void remember_place() override { app.lsp().remember_place(); }
    void panel_narrow(const std::vector<std::string>& files, bool on) override { app.panel_narrow(files, on); }
    bool panel_narrowed() override { return app.panel_narrowed(); }
    bool git_switched_here() override { return app.git().switched_here(); }
    void state_write(std::string file, std::string text) override { app.state_write(std::move(file), std::move(text)); }
    void state_merge(std::string file, std::function<std::string(std::string_view)> with) override { app.state_merge(std::move(file), std::move(with)); }
    void state_run(std::function<void()> f) override { app.state_run(std::move(f)); }
    void setting_write(const std::string& key, const ConfigValue& v) override { app.settings_write(key, &v); }
    std::string session_folder() override { return app.session_folder(); }
    void keep_message(const std::string& text, int level) override { app.keep_message(text, level); }
    bool hardware_armed(const std::string& what) override { return app.hardware_armed(what); }
    std::shared_ptr<const HwGate> hardware_gate() override { return app.hw_gate_; }
    std::shared_ptr<const HwGate> hardware_gate_here() override { return app.hardware_gate_here(); }
    bool asking() override { return app.find_ask_id() != 0; }
    void install_toast(const std::string& text, const std::string& program, const std::string& host, std::function<void()> act) override {
        if (!app.script_) return;
        std::erase_if(app.script_->toasts, [&](const ScriptUi::Toast& t) { return t.act && t.text == text; });  // (one offer of it at a time)
        // What needed it may have said so already, in fuller words ("No
        // language server for CMake: none of neocmakelsp or ... is
        // installed"): that one toast gets the button, not a second toast.
        ScriptUi::Toast* said = nullptr;
        for (ScriptUi::Toast& t : app.script_->toasts)
            if (!t.act && toast_says_missing(t.text, program, host)) said = &t;
        if (said) {
            said->action = "Install";
            said->act = std::move(act);
            said->level = std::max(said->level, static_cast<int>(kWarn));
            said->box = {};
            said->font = ~0u;
            app.dirty_ = true;
            return;
        }
        ScriptUi::Toast t;
        t.text = text;
        t.level = kWarn;
        t.action = "Install";
        t.act = std::move(act);
        app.keep_message(t.text, kWarn);
        if (app.message_hold(kWarn)) return app.offer_keep(t.text, t.action, std::move(t.act));  // (presenting: its button waits with it in the Messages list)
        app.a11y_say(t.text + " (Install: Press the message's button)", false);
        t.asked = app.user_asked_;
        app.script_->toasts.push_back(std::move(t));
        app.toast_room();
        app.dirty_ = true;
    }
    bool preview_here() override { return app.preview_here(); }
    void split_share(Pane* split, float first) override { app.split_share(split, first); }
    Pane* split_beside(Pane* split) override { return app.preview_here() ? split : app.split_pane(split, kEdgeRight); }
    void split_lend(Pane* split) override { app.pane_ = split; }
    void each_tab_split(const std::function<void(Pane* split, Doc& d, bool in_front)>& each) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) each(p.get(), *d, p->doc == d.get());
    }
    Doc* new_doc_after(u64 id) override {
        Pane* p = nullptr;
        size_t at = 0;
        if (!app.find_doc(id, &p, &at)) return nullptr;
        Pane* const keep = app.pane_;
        app.pane_ = p;
        Doc* d = app.add_doc(at + 1);
        app.pane_ = keep;
        return d;
    }
    bool trace_span_go(u64 tab, u32 span) override { return app.profiling().trace_span_go(tab, span) || app.graphics().event_go(tab, span); }
    TraceSeen trace_seen(u64 tab) override { return app.profiling().trace_seen(tab); }
    void trace_cursor_to(u64 tab, double ns) override { app.profiling().trace_cursor_to(tab, ns); }
    bool trace_time_go(u64 tab, u64 ns) override { return app.profiling().trace_time_go(tab, ns); }
    std::string trace_file(u64 tab) override { return app.profiling().trace_file(tab); }
    void line_shown_beside(u64 id, u64 line) override {
        for (const std::unique_ptr<Pane>& p : app.panes_) {
            if (!p->doc || p->doc->id != id || p.get() == app.pane_) continue;
            Pane* const keep = app.pane_;
            app.pane_ = p.get();
            const double ch = app.text_ch(), vh = app.view_h();
            app.pane_->target_y = std::clamp(static_cast<double>(app.row_of_line(line)) * ch - vh / 3, 0.0, std::max(0.0, app.max_scroll_y()));
            if (app.pane_->scroll_y != app.pane_->target_y) {
                app.animating_ = true;
            }
            app.pane_ = keep;
        }
    }
    std::vector<TraceOpen> traces_open() override {
        std::vector<TraceOpen> out;
        TraceOpen t;
        for (const Doc* d : open_docs())
            if (ProfileFeature::trace_opened(*d, &t)) out.push_back(t);
        return out;
    }
    const Profile* profile_shown() override { return app.profiling().prof_shown(); }
    bool vim_at_rest() override {const Vim::Mode m = app.vim_->mode();
        return !(m == Vim::kCommand || m == Vim::kInsert || m == Vim::kReplace || app.vim_->visual() || app.vim_->awaiting_char() || !app.vim_->showcmd().empty());
    }
    void run_problems(u64 doc, std::vector<BuildProblem> found) override { app.build_found(doc, std::move(found)); }
    void hipify_output(u64 term) override { app.gpu_dumps().hipify_output(term); }
    void gpu_dump_after(const std::string& dir, const std::string& dump, bool failed) override { app.gpu_dumps().dump_after(dir, dump, failed ? GpuDumpFeature::DumpOf::kFailed : GpuDumpFeature::DumpOf::kPassed); }
    void machine_tabs_fill() override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& d : p->docs)
                if (d->machine) app.machine().fill(*d);
    }
    std::string script_gpu_insn(const std::string& mnemonic) override { return app.script_gpu_insn(mnemonic); }
    void cmake_server_args(LspServer* s, const std::string& folder) override {
        app.cmake().server_args(s, folder);
        app.bazel().server_starts(*s, folder);
    }
    std::vector<LspServer> folder_lsp_servers(const std::string& folder) override { return app.folder_lsp_servers(folder); }
    std::string folder_of(const std::string& path) override { return app.panel_extras_top(full_path(path)); }
    void place_shown(u64 line, u64 col) override { app.show_place(line, col); }
    SplitBox split_box(Pane* split) override { return SplitBox{split->x0, split->text_y, split->x1, split->y1, split->text_x}; }
    std::vector<std::pair<Pane*, Doc*>> front_splits() override {
        std::vector<std::pair<Pane*, Doc*>> out;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p->doc) out.emplace_back(p.get(), p->doc);
        return out;
    }
    UiPaint* painter() override { return app.ui_; }
    void profile_changed() override { ++app.prof_gen_; }
    void views_stale() override {
        for (const std::unique_ptr<Pane>& p : app.panes_) p->cache_rev = ~0ull;
    }
    void debug_forget(const std::string& was, const std::string& now) override { app.dbg().debug_forget(was, now); }
    std::map<std::string, std::vector<std::string>> script_gpu_engines(const std::string& host) override { return app.script_gpu_engines(host); }
    void panel_show_profile() override {
        if (!app.panel_px()) app.panel_toggle();
        app.panel_show_profile();
    }
    void coz_open(const std::string& path) override { app.coz().open(path); }
    void tell(int level, const std::string& what) override { app.tell(level >= 2 ? SDL_MESSAGEBOX_ERROR : level == 1 ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION, what.c_str()); }
    void job_notify(const std::string& title, const std::string& body, u64 doc, u64 started_ns) override { app.job_notify(title, body, doc, started_ns); }
    void keys_to_open_target() override {
        if (Pane* to = app.open_target(); to != app.pane_) app.focus_pane(to);
    }
    void find_accept() override { app.find_accept(); }
    void scroll_line_third(u64 line) override {
        const double cell = app.text_ch();
        app.pane_->target_y = std::clamp(static_cast<double>(app.row_of_line(line)) * cell - (app.view_h() - cell) / 3, 0.0, std::max(app.max_scroll_y(), 0.0));
    }
    void each_tab(const std::function<void(Doc& d, bool in_front)>& each) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) each(*d, p->doc == d.get());
    }
    std::string gpu_choice_root() override { return app.assembly().gpu_choice_root(); }
    std::string gpu_devices_chosen() override { return app.assembly().gpu_devices_chosen(); }
    void gpu_devices_set(const std::string& root, std::string ids) override { app.assembly().gpu_devices_set(root, std::move(ids)); }
    Renderer& renderer() override { return *app.gpu_; }
    Doc* view_tab_open(const std::string& full, const std::function<void(Doc&)>& fill, Pane* in, size_t in_at) override {
        auto fresh = std::make_shared<Doc>();
        fresh->ed.path = full;
        fresh->read_only = true;
        fresh->id = app.next_doc_id_++;
        if (!is_remote(full)) app.recent_add(full, false);
        fill(*fresh);
        Doc* const made = fresh.get();
        if (in && in_at < in->docs.size()) return app.doc_in_place(in, in_at, std::move(fresh)) ? made : nullptr;
        Pane* const pane = app.pane_;
        const bool reuse = pane->doc && pane->doc->address().empty() && !pane->doc->ed.modified() && pane->doc->ed.buf.size() == 0 && !pane->doc->read_only;
        size_t at = pane->docs.empty() ? 0 : pane->tab + 1;  // (a new split, empty: its first)
        if (reuse) {
            app.lsp().stop_lsp();
            app.forget_doc(pane->doc);  // (the empty file it takes the place of: nothing may still point at it)
            at = pane->tab;
            pane->docs[pane->tab] = std::move(fresh);
            pane->doc = pane->docs[at].get();
            pane->tab = at;
            pane->scroll_x = pane->scroll_y = pane->target_x = pane->target_y = 0;
            pane->cache_rev = ~0ull;
        } else {
            pane->docs.insert(pane->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(fresh));
        }
        app.tab_show(at);
        app.pick_theme();
        app.dirty_ = true;
        return made;
    }
    void each_split(const std::function<void(Pane* split, Doc& front, int x, int y, int w, int h)>& each) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p->doc) each(p.get(), *p->doc, p->x0, p->text_y, p->x1 - p->x0, p->y1 - p->text_y);
    }
    void mouse_at(float* x, float* y) override { *x = app.mouse_x_ * app.density_, *y = app.mouse_y_ * app.density_; }
    void open_link(const std::string& url, bool beside) override { app.docs().open_link(url, beside); }
    void docs_link(const Doc& tab, const std::string& link, bool outside) override { app.docs().follow(tab, link, outside); }
    u64 open_id(const std::string& full) override {
        Pane* where = nullptr;
        size_t at = 0;
        return app.find_open(full, &where, &at) ? where->docs[at]->id : 0;
    }
    void in_other_split(const std::function<void()>& work) override {
        Pane* const editing = app.pane_;
        Pane* into = nullptr;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p.get() != editing && p.get() != app.dock_pane() && !p->floating && !into) into = p.get();
        if (!into) into = app.split_pane(editing, kEdgeRight);
        if (!into) into = editing;
        app.pane_ = into;
        work();
        app.focus_pane(editing);
    }
    void focus_split_where(const std::function<bool(const Doc& front)>& fits) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p->doc && fits(*p->doc) && p.get() != app.dock_pane() && !p->floating) {
                app.focus_pane(p.get());
                return;
            }
    }
    void front_go(u64 line, u64 col) override { app.show_place(line, col); }
    Doc* view_tab_add(const std::function<void(Doc&)>& fill) override {
        auto fresh = std::make_shared<Doc>();
        fresh->read_only = true;
        fresh->id = app.next_doc_id_++;
        fill(*fresh);
        Doc* const made = fresh.get();
        const size_t at = std::min(app.pane_->tab + 1, app.pane_->docs.size());
        app.pane_->docs.insert(app.pane_->docs.begin() + static_cast<std::ptrdiff_t>(at), std::move(fresh));
        app.tab_show(at);
        app.pick_theme();
        app.dirty_ = true;
        return made;
    }
    Doc* view_tab_below(const std::function<void(Doc&)>& fill) override {
        Pane* const editing = app.pane_;
        Pane* into = app.split_pane(editing, kEdgeBottom);
        if (!into) into = editing;
        app.pane_ = into;
        Doc* const tab = app.add_doc(app.pane_->tab + 1);
        fill(*tab);
        size_t at = 0;
        for (size_t i = 0; i < app.pane_->docs.size(); ++i)
            if (app.pane_->docs[i].get() == tab) at = i;
        app.pick_theme();
        app.tab_show(at);
        app.pane_ = editing;
        app.focus_pane(editing);
        return tab;
    }
    bool tab_where(const std::function<bool(const Doc&)>& fits, Pane** in, size_t* at) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            for (size_t i = 0; i < p->docs.size(); ++i)
                if (fits(*p->docs[i])) {
                    *in = p.get(), *at = i;
                    return true;
                }
        return false;
    }
    void tab_focus_at(Pane* in, size_t at) override {
        app.focus_pane(in);
        app.tab_show(at);
    }
    void open_as_text(const std::string& path) override {
        app.text_open_ = true;  // (open_path: this once, the file's text, though its table is open)
        app.open_path(path.c_str());
        app.text_open_ = false;
    }
    void keys_to_split_beside() override {
        Pane* const from = app.pane_;
        Pane* into = nullptr;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p.get() != from && p.get() != app.dock_pane() && !p->floating) into = p.get();
        if (!into && (into = app.split_pane(from, kEdgeRight))) {  // (a new split: an empty file in it, which what is opened takes the place of)
            app.pane_ = into;
            app.add_doc(0);
            app.tab_show(0);
            app.pane_ = from;
        }
        if (into) app.focus_pane(into);
    }
    void query_buffer(const std::string& db) override { app.sql().buffer_open(db); }
    bool report_cell_source(u64 doc, const std::string& cell) override { return app.fpga_reports().cell_source(doc, cell); }
    std::function<std::string()> python_for_reader(const std::string& dir) override {
        // (Waited for on the reader's thread: a first open before the
        // folder's Python is found asks the project's, not python3.)
        if (const std::optional<PyFound> py = app.python().known(dir))
            return [exe = !py->exe.empty() && py->from != "uv" ? py->exe : std::string("python3")] { return exe; };
        return [py = app.python().ui(), dir, top = app.python().top_of(dir)] {
            PyFound f;
            PythonFeature::wait_for(py, dir, top, &f);
            return !f.exe.empty() && f.from != "uv" ? f.exe : std::string("python3");
        };
    }
    void open_data_picture(const std::string& path) override { app.images().open(path, true); }
    std::string script_answer(const InstanceAsk& ask) override { return app.remote_answer(ask); }
    u64 compare_open(const std::string& how, const std::vector<std::string>& files) override { return app.compare_open(how, files); }
    void text_new(const std::string& text) override { app.text_new(text); }
    void window_raise() override {
        if (!app.win_) return;
        if (SDL_GetWindowFlags(app.win_) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(app.win_);
        SDL_RaiseWindow(app.win_);
#if defined(__APPLE__)
        blit_mac_activate();
#endif
    }
    bool tab_find(u64 id, Pane** in, size_t* at) override { return id && app.find_doc(id, in, at); }
    void tab_go(u64 id) override { app.tab_go(id); }
    void clip_set(const std::string& text) override { app.clip_set(text); }
    std::string clip_get() override { return app.clip_get(); }
    void clip_put(const std::string& text) override { app.clip_put(text); }
    bool primary_set(const std::string& text) override { return app.clip_primary_set(text); }
    bool primary_get(std::string* text) override { return app.clip_primary_get(text); }
    std::string clip_picture() override { return app.clip_picture(); }
    void clip_put_picture(std::string png) override { app.clip_put_picture(std::move(png)); }
    std::string clip_file() override { return app.clip_file(); }
    bool text_ready() override { return app.font_ != nullptr; }
    u64 front_top_line() override { return app.line_of_row(static_cast<u64>(std::max(0.0, app.pane_->target_y) / std::max(1, app.text_ch()))); }
    bool tab_at_line(u64 id, u64 top) override {
        Pane* where = nullptr;
        size_t at = 0;
        if (!id || !app.find_doc(id, &where, &at)) return false;
        if (where != app.pane_) app.focus_pane(where);
        if (app.pane_->tab != at) app.tab_show(at);
        const double y = static_cast<double>(app.row_of_line(top)) * app.text_ch();
        app.pane_->target_y = app.pane_->scroll_y = std::clamp(y, 0.0, std::max(0.0, app.max_scroll_y()));
        return true;
    }
    void encoding_detect(Doc& d) override {
        if (!d.nb && !d.mlx) app.encodings().detect(d);
    }
    bool reread_only(u64 id, const std::string& text, bool bytes) override {
        Pane* where = nullptr;
        Doc* d = id ? app.find_doc(id, &where) : nullptr;
        if (!d || !where) return false;
        app.reread(*where, *d, &text, bytes);
        return true;
    }
    Doc* new_doc_end() override { return app.add_doc(app.pane_->docs.size()); }
    void remote_news() override { ++app.remote_gen_; }
    void file_came(Pane* split, Doc& d, bool fresh) override { app.remote_opened(*split, d, fresh); }
    void cells_load(Doc& d, const std::string& path) override {
        if (is_notebook_path(path)) app.notebooks().load(d);
        if (is_mlx_path(path) || is_mlapp_path(path)) app.matlab().mlx_load(d);
    }
    void notebook_beside(Pane* split, Doc& d) override {
        if (!d.nb || split->doc != &d || app.restoring_) return;
        Pane* const focused = app.pane_;
        app.pane_ = split;
        app.markdown().open();
        app.focus_pane(focused);
    }
    void folder_shown(const std::string& path) override {
        if (!app.project_open(path) && !app.panel_px()) app.panel_toggle();
    }
    bool session_dropped(u64 doc, const std::string& why) override { return app.session_dropped(doc, why); }
    void disk_compare_show(u64 doc, std::string_view disk) override { app.disk_compare_show(doc, disk); }
    void disk_reverted(u64 doc, std::string_view disk, i64 stamp) override { app.disk_reverted(doc, disk, stamp); }
    void disk_changed_under(Doc& d) override { app.disk_changed_under(d); }
    std::string nb_json(Doc& d) override { return app.notebooks().json_of(d); }
    void tab_close_in(Pane* in, size_t at) override {
        Pane* const focused = app.pane_;
        app.pane_ = in;
        app.tab_close(at, true);
        app.keys_back(focused);  // (its last tab closed: the split went with it)
    }
    bool tab_close_at(Pane* in, size_t at, bool force) override {
        app.focus_pane(in);
        return app.tab_close(at, force);
    }
    void save_conflict(u64 doc, bool then_close, bool then_quit) override {
        if (then_close) {
            app.find_drop_script();
            app.close_after_ask_ = doc;
        } else if (then_quit) {
            app.quit_after_ask_ = true;
        } else if (Doc* const d = app.find_doc(doc); d && app.autosave_conflict(*d)) {
            return;  // (saved by itself: nothing asked)
        }
        app.save_ask(doc, true);
    }
    void saves_done(bool quit, bool asked, u64 doc) override {
        app.find_drop_script();
        if (app.quit_after_ask_) {
            app.save_ask_next();  // (a save found its file changed there: asked about first, and quitting goes on after)
        } else if (quit && !asked) {
            app.running_ = false;
        } else if (quit) {
            app.request_quit();
        } else {
            Pane* where = nullptr;
            size_t at = 0;
            if (!app.find_doc(doc, &where, &at)) return;
            app.focus_pane(where);
            app.tab_close(at);  // (asking about what was typed since, if anything was)
        }
    }
    void quit_now() override { app.running_ = false; }
    void quit_called_off() override { app.quit_after_ask_ = false; }
    void unwritten_back(const std::string& path, std::string text, i64 stamp) override { app.snap_unwritten(path, std::move(text), stamp); }
    void unwritten_alone(const std::string& path) override { app.snap_remote_refused(path); }
    void quit_stays() override {
        app.find_drop_script();
        app.quit_after_ask_ = false;
    }
    void doc_named_back(Doc& d, const std::string& path) override {
        if (app.lsp().followed() == &d) app.lsp().stop_lsp();
        d.ed.path = path;
        app.editorconfig().renamed(d);
        app.lsp_pending_ = true;
    }
    void doc_written(Doc& d, const std::string& path) override {
        if (app.lsp().followed() == &d && app.lsp_->attached()) app.lsp_->did_save();
        else if (&d == app.pane_->doc) app.lsp_pending_ = true;  // (a new file has a name now: a server can have it)
        if (app.cfg_.git) app.git_->refresh();  // git has something new to say about it
        if (!is_remote(path)) app.config_sync().look();
        if (app.script_) app.script_write(true, d.id);
        // (As a save here does: the run configurations read again, a build
        // file's tabs following, once it is written there.)
        if (path.ends_with(kRunConfigs)) app.build_changed();
        app.project_files_check(path);
        app.pdfs().tex_saved(path);  // (a LaTeX or Typst document built there)
    }
    u64 question_shown() override { return app.find_ask_id(); }
    void question_drop() override { app.find_drop_ask(); }
    void question_ask(const RemoteAsk& a) override { app.find_ask(a); }
    void find_listed() override { app.find_remote_ready(); }
    void ask_copy_to(const std::string& typed, const std::string& from, bool here) override {
        app.find_open(App::kFindSave, typed);
        app.find_copy_for(from, here);
    }
    std::vector<std::string> serial_hosts() override {
        std::vector<std::string> out;
        for (const auto& [d, s] : app.terms().serials()) out.push_back(s->id().host);
        return out;
    }
    void servers_forget_failed(const std::string& suffix) override { app.lsp().lsp_forget_failed(suffix); }
    void servers_due() override { app.lsp_pending_ = true; }
    void kernels_check() override { app.notebooks().connections(); }
    void ports_watch() override { app.forwards().ports_watch(); }
    std::string panel_folder_at(float x, float y) override { return app.panel_folder_at(x, y); }
    std::string panel_chosen() override { return app.panel_has_keyboard() ? app.panel_selected() : std::string(); }
    std::string kept_file(const char* name) override { return app.kept_file(name); }
    void copy_thread(std::function<void(std::stop_token)> work) override { app.copy_thread(std::move(work)); }
    void files_renamed(const std::vector<std::pair<std::string, std::string>>& moved) override {
        for (const auto& [from, to] : moved) app.renamed_on_disk(from, to);
        app.watch_files();  // (watched by their new names)
    }
    Doc* edit_doc(const std::string& path) override { return app.lsp().lsp_edit_doc(path); }
    void page_language(Doc& d, const std::string& lang) override {
        Pane* where = nullptr;
        size_t at = 0;
        if (!app.find_doc(d.id, &where, &at)) return;
        Pane* const keys = app.pane_;
        app.pane_ = where;
        if (where->doc == &d) where->scroll_y = 0;
        app.set_language(d, lang);
        app.pane_ = keys;
    }
    bool library_link(const std::string& url) override { return app.highlights().follow(url) || app.doc_library().link(url); }
    void results_link(const std::string& page, const std::string& link) override { app.fpga_runs().open_entry(page, link); }
    bool devdocs_open(const std::string& slug, const std::string& path) override { return app.dev_docs().open(slug, path); }
    bool devdocs_lookup(const std::vector<std::string>& slugs, const std::string& name) override { return app.dev_docs().lookup(slugs, name); }
    bool docset_lookup(const std::string& name) override { return app.docset_pages().lookup(name); }
    bool nb_help_value(Doc& d, const std::string& expr) override { return app.notebooks().help_value(d, expr); }
    void find_live_items(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) override {
        app.find_live_items(prompt, std::move(typed), std::move(chose));
    }
    void find_close(bool chosen) override { app.find_close(chosen); }
    void text_tab(const std::string& title, const std::string& text) override { app.text_tab(title, text); }
    std::vector<std::pair<std::string, bool>> jobs_working() override {
        std::vector<std::pair<std::string, bool>> out;
        for (const App::JobItem& j : app.jobs_list()) out.emplace_back(j.what, j.cancel != nullptr);
        return out;
    }
    bool lua_memory(u64* bytes) override {
        if (!app.script_ || !app.script_->L) return false;
        *bytes = lua_heap_bytes(app.script_->L);
        return true;
    }
    const Lsp& language_servers() override { return *app.lsp_; }
    std::vector<std::string> lsp_failed() override { return app.lsp().lsp_failed(); }
    void tab_revealed(u64 id) override {
        Pane* where = nullptr;
        size_t at = 0;
        if (!app.find_doc(id, &where, &at)) return;
        Pane* const keys = app.pane_;
        app.pane_ = where;
        app.tab_show(at);
        app.pane_ = keys;
    }
    bool vim_normal_bare() override { return app.vim_->mode() == Vim::kNormal && !app.vim_->awaiting_char() && app.vim_->showcmd().empty(); }
    std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> serial_tabs() override { return app.terms().serials(); }
    u64 serial_tab_open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash, bool lent) override {
        return app.term_open_serial(id, cfg, ret, crash, lent);
    }
    std::function<std::vector<std::string>()> crash_elfs() override { return app.crash_decode().elfs(); }
    CrashOptions crash_options(const BuildTask* config) override { return app.crash_decode().options_of(config); }
    const BuildTask* board_config_on(const SerialPortId& id) override { return app.builds().board_config_on(id); }
    void term_send(const Doc& d, std::string_view bytes) override { app.terms().send(d, bytes); }
    void term_send_file(const Doc& d, std::string_view bytes) override { app.terms().send_file(d, bytes); }
    bool term_send_paced(const Doc& d, const std::string& name, std::string_view text, const LineWait& wait) override { return app.terms().send_paced(d, name, text, wait); }
    size_t term_file_stop(const Doc& d) override { return app.terms().file_stop(d); }
    void term_sync() override { app.term_sync(); }
    void tab_show_docked(u64 id, bool keys) override {
        Pane* p = nullptr;
        size_t i = 0;
        if (!app.find_doc(id, &p, &i) && app.dock_show(app.pane_)) app.find_doc(id, &p, &i);
        if (!p) return;
        Pane* const was = app.pane_;
        app.pane_ = p;
        app.tab_show(i);
        app.pane_ = was;
        if (keys) app.focus_pane(p);
    }
    void firmware_monitor(const BuildTask& task) override { app.firmware().monitor(task); }
    bool frame_drawn() override { return app.studio_on() && app.chrome_here(); }
    UiChrome chrome() override { return app.chrome(); }
    int head_px() override { return app.head_px(); }
    int pt(float points) override { return app.pt(points); }
    SplitBox bottom_room(int w, int h) override {
        if (w <= 0 || h <= 0) w = app.px_w_, h = app.px_h_;
        SplitBox b;
        b.x0 = std::min(app.chrome_left(), w);
        b.x1 = w - app.right_px();
        b.y1 = h - app.vim_px() - app.status_px();
        return b;
    }
    void serial_open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const BuildTask* board) override { app.serial_mon().open(id, cfg, ret, board); }
    DeviceDesk& devices() override { return desk; }
    void probe_choose(std::function<void()> after) override { app.probe_picker().choose(std::move(after)); }
    void probe_match(const Board& board, std::function<void(const Board*)> go) override { app.probe_picker().match(board, std::move(go)); }
    bool probe_busy() override { return app.probe_picker().busy(); }
    void serial_monitor(const SerialPortId& id) override { app.serial_mon().monitor(id); }
    void probe_use(const ProbeRow& row) override { app.probe_picker().use(row); }
    void usb_descriptors_show(const UsbDevice& d) override { app.usb_desc().show(d); }
    void instrument_connect(const std::string& address) override { app.scpi().connect_to(address); }
    void scope_capture(const std::string& address) override { app.oscilloscope().capture(address); }
    void rails_show(const std::string& address) override { app.rails().show_for(address); }
    void device_images(const SerialPortId& id) override { app.device_updates().open_on(id); }
    BuildTask firmware_board(const BuildTask& task) override { return app.firmware().board(task); }
    u64 build_run_on(const std::string& row, const std::string& dir, const BuildTask& task) override { return app.builds().build_run_on(row, dir, task); }
    void build_note(const std::string& row, const std::string& words) override { app.builds().build_note(row, words); }
    std::string build_last_output() override { return app.builds().build_dump("text"); }
    void build_settle_waiting() override {
        if (app.build_waiting()) app.builds().build_settle();
    }
    void debug_under_reset() override { app.dbg().debug_board_under_reset(); }
    u64 link_tab_open(LinkSpec spec, const CrashOptions& crash, bool focus) override { return app.term_open_link(std::move(spec), crash, focus); }
    std::string debug_board_name() override { return app.dbg().debug_board_name(); }
    std::shared_ptr<SerialTab> serial_here(Doc** doc, bool say) override { return app.serial_mon().here(doc, say); }
    std::vector<std::string> serial_decoders() override { return app.script_serial_decoders(); }
    int serial_decode(const std::string& name, const std::string& bytes, std::vector<FrameRow>* rows, i64* used) override {
        return app.script_serial_decode(name, bytes, rows, used);
    }
    std::string chord_text(u32 key, u16 mod) override { return App::chord_text(static_cast<SDL_Keycode>(key), static_cast<SDL_Keymod>(mod)); }
    void cursor_shown_jump() override { app.scroll_to_cursor(true); }
    bool debug_temp_break(u32 line) override { return app.dbg().debug_temp_break(line); }
    void debug_temp_drop(const std::string& path, u32 line) override { app.dbg().debug_temp_drop(path, line); }
    void debug_temp_clear() override { app.dbg().debug_temp_clear(); }
    std::vector<u32> debug_temp_lines(const std::string& path) override { return app.debug().temp_lines(path); }
    bool debug_stop_place(std::string* path, u32* line) override { return app.debug().stop_place(path, line); }
    void debug_command(const std::string& what) override { app.dbg().debug_command(what); }
    Git& git_engine() override { return *app.git_; }
    void split_stale(Pane* split) override {
        if (split) split->cache_rev = ~0ull;
    }
    Doc* split_doc(Pane* split) override { return split->doc; }
    u32 split_cols(Pane* split) override { return static_cast<u32>(std::max(1, (split->x1 - split->text_x - app.minimap_px(*split)) / std::max(1, app.pane_font(*split).cell_w()) - 1)); }
    double split_scroll(Pane* split) override { return split->scroll_y; }
    void text_cell(int* cw, int* ch) override { *cw = app.text_cw(), *ch = app.text_ch(); }
    u64 front_row(u64 line) override { return line < app.pane_->doc->ed.buf.line_count() ? app.row_of_line(line) : app.view_line_count(); }
    u64 front_line_at(u64 row) override { return row < app.view_line_count() ? app.line_of_row(row) : app.pane_->doc->ed.buf.line_count(); }
    void front_laid_out(u64* line, bool* selected) override { *line = app.pane_->cur_line, *selected = app.pane_->has_sel; }
    int panel_px() override { return app.panel_px(); }
    u32 guide_inks() override { return app.guide_inks_; }
    bool panel_mouse(int* px, int* py) override {
        if (!app.win_ || SDL_GetMouseFocus() != app.win_ || app.mouse_x_ < 0) return false;
        *px = static_cast<int>(app.mouse_x_ * app.density_) - app.panel_x0(), *py = static_cast<int>(app.mouse_y_ * app.density_) - app.panel_y0();
        return *px >= 0;
    }
    bool panel_keys() override { return app.panel_has_keyboard(); }
    std::string folder_top(const std::string& path) override { return app.panel_extras_top(path); }
    void set_workdir(const std::string& dir) override { app.panel_set_workdir(dir); }
    std::string command_chord(std::string_view title) override {  // (as init.lua's blit.keys may have changed it)
        SDL_KeyboardEvent e{};
        return app.command_key_now(title, &e) ? App::chord_text(e.key, e.mod) : std::string();
    }
    void window_px(int* w, int* h) override { *w = app.px_w_, *h = app.px_h_; }
    void float_menu(Popup& p) override { app.fx_float(p, App::kFxMenu); }
    bool inspector_shown() override { return app.lab_inspector_on(); }
    void vim_visual_end() override {
        app.vim_attach();
        if (app.vim_->visual()) {
            app.vim_->keys(app.pane_->doc->ed, "<Esc>");
            app.vim_after(Vim::kHandled);
        }
    }
    bool vim_half_typed(bool or_inserting) override {
        app.vim_attach();
        const Vim::Mode m = app.vim_->mode();
        return m == Vim::kCommand || (or_inserting && (m == Vim::kInsert || m == Vim::kReplace)) || app.vim_->awaiting_char() || !app.vim_->showcmd().empty();
    }
    void worktree_open(const std::string& tree, const std::string& from) override { app.worktree_open(tree, from); }
    void workset_status() override { app.workset().status(); }
    void script_git_status(const std::string& root, const std::string& branch) override { app.script_git_status(root, branch); }
    void hook_failed(const std::string& said, const std::vector<std::string>& files, const std::string& root) override { app.py_tools().git_hook_failed(said, files, root); }
    bool hexdiff_git_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& path, const std::string& root) override {
        return app.hexdiffs().git_view(args, title, kind, path, root);
    }
    std::shared_ptr<ImageView> picture_compare(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b) override {
        return app.images().compare_view(a, b, name_a, name_b);
    }
    void keys_to_files() override {
        if (app.pane_ != app.dock_pane() && !app.pane_->floating) return;
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p.get() != app.dock_pane() && !p->floating) {
                app.focus_pane(p.get());
                return;
            }
    }
    bool tab_close_here(u64 id) override {
        Pane* where = nullptr;
        size_t at = 0;
        return app.find_doc(id, &where, &at) && where == app.pane_ && app.tab_close(at, true);
    }
    std::string with_build_vars(const std::string& cmd) override { return with_vars(cmd, app.build_vars()); }
    u64 frames() override { return app.frames_; }
    Doc* new_doc_in(Pane* split) override {
        Pane* const keys = app.pane_;
        app.pane_ = split;
        Doc* const d = app.add_doc(split->docs.empty() ? 0 : split->tab + 1);
        for (size_t i = 0; i < split->docs.size(); ++i)
            if (split->docs[i].get() == d) app.tab_show(i);
        app.pane_ = keys;
        app.dirty_ = true;
        return d;
    }
    bool split_floating(Pane* split) override { return split->floating; }
    void tabs_close(const std::vector<u64>& ids) override {
        Pane* const editing = app.pane_;
        for (const u64 id : ids) {
            Pane* where = nullptr;
            size_t at = 0;
            if (!app.find_doc(id, &where, &at)) continue;
            Pane* const was = app.pane_;
            app.pane_ = where;
            app.tab_close(at, true);
            if (app.pane_ == where && was != where) app.pane_ = was;  // (the split stayed: back to the one that had the keyboard)
        }
        if (std::ranges::any_of(app.panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == editing; })) app.focus_pane(editing);
        app.dirty_ = true;
    }
    const ThemeColors& theme_colors() override { return app.cfg_.theme(app.dark()); }
    const float* theme_bg() override { return app.theme_.bg; }
    void glyph_line(std::string_view text, int x0, int y, int cw, int ch) override { app.glyph_line(text, x0, y, cw, ch); }
    bool presenting() override { return app.focus_mode_ == App::kFocusShow; }
    const PictureInfo* picture(const std::string& path) override { return app.images().get(path); }
    u32 picture_gpu(const std::string& path, double w, double h) override { return app.images().gpu(path, w, h); }
    bool pictures_busy() override { return app.images().busy(); }
    u64 pictures_gen() override { return app.images().gen(); }
    bool plot_wheel(const Doc* doc, float y, float mx, float my) override { return app.plots().wheel(doc, y, mx, my); }
    bool plot_mouse_down(const Doc* doc, const SDL_MouseButtonEvent& b, float px, float py) override { return app.plots().mouse_down(doc, b, px, py); }
    bool plot_mouse_motion(float px, float py, bool held) override { return app.plots().mouse_motion(px, py, held); }
    bool plot_mouse_up() override { return app.plots().mouse_up(); }
    TimeBus& time_bus() override { return app.time_bus(); }
    bool schematic_click(Doc& d, float px, float py) override {
        app.floorplan().click(d, px, py);
        app.flash_wear().click(d, px, py);
        app.mpi_map().click(d, px, py);
        app.kicad_probe().click(d, px, py);
        return app.netlist().click(d, px, py) || app.hdl().schematic_click(d, px, py);
    }
    bool nb_model(const Doc& d, u64* gen, std::shared_ptr<const std::vector<NotebookCell>>* cells, std::string* lang, std::shared_ptr<const std::map<std::string, std::string>>* widgets) override {
        return app.notebooks().model(d, gen, cells, lang, widgets);
    }
    bool nb_run_cell() override { return app.notebooks().run_cell(); }
    bool nb_cell(CellOp op) override { return app.notebooks().cell(op); }
    bool nb_debug_cell(bool quiet) override { return app.note_run().here() ? app.note_run().debug_cell(quiet) : app.notebooks().debug_cell(quiet); }
    bool nb_python(u64 line, std::string_view code, const std::string& ask, std::function<void(bool ok, const std::string& text)> then) override {
        if (Kernel* const k = python_kernel(line)) return k->python(code, ask, std::move(then)), true;
        return app.debug().made() && app.dbg().debug_python(code, ask, std::move(then));
    }
    bool nb_python_up(u64 line) override { return python_kernel(line) || (app.debug().made() && app.dbg().debug_python_paused()); }
    Kernel* python_kernel(u64 line) { return app.note_run().here() ? app.note_run().idle_kernel(line) : app.notebooks().idle_kernel(); }
    void nb_debug(CellToDebug cell) override { app.cell_debug().begin(std::move(cell)); }
    void nb_trace_go(u64 source, const std::string& link, u32 line) override {
        const Doc* const d = find_doc(source);
        if (d && !d->nb) app.note_run().go(source, link, line);
        else app.notebooks().trace_go(source, link);
    }
    void arch_link(const std::string& link) override { app.arch().link(link); }

    bool keys_free() override { return !app.find_open_ && !app.panel_has_keyboard() && !app.start_shown(); }
    bool start_shown() override { return app.start_shown(); }
    bool vim_leader_ready() override {
        app.vim_attach();
        return app.vim_->idle() && app.vim_->showcmd().empty() && !app.vim_->awaiting_char();
    }
    std::string vim_showcmd() override {
        if (!app.pane_->doc->has_own_text() || app.vim_->mode() == Vim::kCommand) return {};
        return app.vim_->showcmd();
    }
    void vim_keys(const std::string& keys) override {
        app.vim_attach();
        app.vim_->keys(app.pane_->doc->ed, keys);
        app.vim_after(Vim::kHandled);
    }
    void context_close() override {
        app.plugins().context_close();
    }
    int chrome_left_px() override { return app.chrome_left(); }
    int right_px() override { return app.right_px(); }
    int status_px() override { return app.status_px(); }
    int toolbar_px() override { return app.toolbar_px(); }
    int vim_px() override { return app.vim_px(); }
    int window_px_w() override { return app.px_w_; }
    bool command_offered(std::string_view title) override { return app.command_offered(title); }
    bool command_exists(std::string_view title) override { return app.command_exists(title); }
    std::vector<ActionPlace> menu_places(const std::vector<ActionSeen>& items) override { return app.menu_places(items); }
    void menu_picked(const std::string& key) override { app.menu_picked(key); }
    size_t command_count() override { return app.command_count(); }
    std::string command_title(size_t id) override { return app.command_title(id); }
    std::string command_needs_check() override { return app.command_needs_check(); }
    std::vector<std::string> commands_with_key(const SDL_KeyboardEvent& k) override { return app.commands_with_key(k); }
    std::vector<ScriptMenuKey> script_menu_keys() override { return app.plugins().script_menu_keys(); }
    u64 script_menu_gen() override { return app.plugins().script_menu_gen(); }
    void script_menu_run(const std::string& keys) override { app.plugins().script_menu_run(keys); }
    std::vector<LedMap> maps_led_by(const std::string& key) override {
        std::vector<LedMap> out;
        std::vector<MapKey> lead;
        if (!app.script_ || !parse_keys(key == "\\" ? "<Bslash>" : key == " " ? "<Space>" : key, "\\", &lead) || lead.size() != 1) return out;
        for (const Keymaps::Map& m : app.script_->maps.all())
            if (m.context.empty() && (m.modes & (Keymaps::kNormal | Keymaps::kVisual)) && m.lhs.front() == lead.front()) out.push_back({key_notation(m.lhs), m.owner, m.where});
        return out;
    }

    bool text_to_save(Doc& d, std::string* out, std::string* err) override {
        if (MatlabFeature::app_file(d)) return app.matlab().app_bytes(d, out, err);
        if (MatlabFeature::live(d)) return app.matlab().mlx_bytes(d, out, err);
        if (!d.nb || NotebookFeature::script(d)) return app.encodings().bytes(d, out, err);
        return *out = app.notebooks().json_of(d), true;
    }
    bool sudo_goes_on(Doc& d, bool over) override { return app.disk_look(d, over, true) == App::DiskLook::kGo; }
    void history_before_save(Doc& d, bool over) override { app.history().before_save(d, over); }
    void history_saved_over(Doc& d, std::string was, std::string now) override { app.history().saved_over(d, std::move(was), std::move(now)); }
    bool save_denied(Doc& d, bool over, const std::string& why) override { return !app.autosave_sent(d) && app.desktop().save_denied(d, over, why); }
    void saved_as_root(Doc& d) override {
        app.history().saved(d);
        if (app.cfg_.git) app.git_->refresh();
        if (app.lsp().followed() == &d && app.lsp_->attached()) app.lsp_->did_save();
        if (app.script_) app.script_write(true, d.id);
    }
    void tab_focus(u64 id) override {
        Pane* where = nullptr;
        size_t at = 0;
        if (!app.find_doc(id, &where, &at)) return;
        app.focus_pane(where);
        app.tab_show(at);
    }
    SDL_Window* sdl_window() override { return app.win_; }
    void save_as_box() override { app.save_as_box(); }
    void find_box(int mode) override { app.find_open(mode); }
    void save_named(const std::string& path, u64 doc) override { app.save_named(path, doc); }
    bool keys_in_view() override { return !app.find_open_ && !app.panel_has_keyboard(); }
    const Theme& frame_theme() override { return app.theme_; }
    float text_scale() override { return app.scale_; }

    // For the language servers' part (applsp.hpp).
    Lsp& lsp_client() override { return *app.lsp_; }
    ScriptUi* script_ui() override { return app.script_.get(); }
    bool script_call(int nargs, int nres, const char* what, float budget_ms) override { return app.script_call(nargs, nres, what, budget_ms); }
    bool script_debug_view(int fn, const std::string& type, const DebugValue& v, ScriptDebugView* out) override { return app.debug_view_run(fn, type, v, out); }
    bool script_snippet(u64 id, i64 stop, const ScriptSnippetAsk& ask, std::string* body) override { return app.script_snippet(id, stop, ask, body); }
    bool script_lib(const char* table, const char* name) override { return app.script_lib(table, name); }
    bool script_call_text(const char* table, const char* name, const std::string& text) override { return app.script_call_text(table, name, text); }
    bool script_ensure() override { return app.script_ensure(); }
    void script_run_dir(const std::string& dir) override { app.script_run_dir(dir); }
    void script_tasks_cancel(const std::string& owner) override { app.script_tasks_cancel(&owner); }
    void script_hook(u32 event, u64 doc, const std::string& file, const std::string& match) override { app.script_event(event, doc, file, match); }
    void script_fire_hook(u32 event, u64 doc, const std::string& file, const std::string& match) override { app.script_fire(event, doc, file, match); }
    void script_mask() override { app.script_mask(); }
    bool script_idle() override { return app.script_ && app.script_->L && app.script_->depth == 0; }
    void script_ask(int fn, const std::function<void(lua_State*)>& push, u64* run, std::function<void(const ScriptAnswer&)> done) override { app.script_ask(fn, push, run, std::move(done)); }
    void script_ask_stop(u64 run) override { app.script_ask_stop(run); }
    bool script_strike(bool ok, u32& fails, std::string owner, const std::string& what) override { return app.script_strike(ok, fails, std::move(owner), what); }
    void script_keys_set(bool on) override { app.script_keys_ = on; }
    void script_status_clear() override { app.script_status_.clear(); }
    void script_settings_forget(const std::vector<std::string>& keys) override {
        if (std::erase_if(app.script_settings_, [&](const ConfigSetting& c) { return std::ranges::find(keys, c.key) != keys.end(); }))
            app.apply_config(make_config(app.all_settings()));
    }
    void find_drop_script() override { app.find_drop_script(); }
    std::string panel_script_id() override { return app.panel_script_id_; }
    void panel_open_script(const std::string& id, bool focus) override { app.panel_open_script(id, focus); }
    void panel_close_script(const std::string& id, bool hide) override { app.panel_close_script(id, hide); }
    bool panel_script_showing(const std::string& id) override { return app.panel_script_showing(id); }
    std::string right_script_id() override { return app.right_script_id_; }
    std::string right_script_shown() override { return app.right_tool() == App::kRightScript ? app.right_script_id_ : std::string(); }
    void right_show_script(const std::string& id) override { app.right_show_script(id); }
    void right_focus(bool on) override { app.right_focus(on); }
    void right_close() override { app.right_close(); }
    void right_script_close() override { app.right_close(), app.right_script_id_.clear(); }
    std::string panel_root_dir() override {
        const std::string* root = app.panel_root();
        return root ? *root : std::string();
    }
    u64 doc_open_where(const std::string& title, std::string_view text, bool read_only, std::string_view where, const std::string& lang, bool focus) override {
        return app.doc_open_where(title, text, read_only, where, lang, focus);
    }
    bool doc_show_tab(u64 id, bool focus) override { return app.doc_show_tab(id, focus); }
    void doc_close_forced(u64 id) override {
        Pane* p = nullptr;
        size_t at = 0;
        if (!app.find_doc(id, &p, &at)) return;
        Pane* const keys = app.pane_;
        app.pane_ = p;
        app.tab_close(at, true);
        if (std::ranges::any_of(app.panes_, [&](const std::unique_ptr<Pane>& q) { return q.get() == keys; })) app.pane_ = keys;
    }
    void build_forget(u64 id) override { app.build_forget(id); }
    void tests_changed() override { app.testing().tests_changed(); }
    void hardware_arm() override { app.hardware_arm(true); }
    bool font_ready() override { return app.font_ != nullptr; }
    std::string command_keys_shown(std::string_view title, size_t which) override { return app.command_keys(title, which); }
    void ui_painter_set(UiPaint* ui) override { app.ui_ = ui; }
    bool studio_on() override { return app.studio_on(); }
    int strip_px() override { return app.strip_px(); }
    int rstrip_px() override { return app.rstrip_px(); }
    int panel_x0() override { return app.panel_x0(); }
    u32 panel_tab() override { return app.panel_tab(); }
    std::string panel_tab_name(u32 tab) override { return app.panel_tab_name(tab); }
    void panel_show_tab(u32 tab) override { app.panel_show_tab(tab); }
    void panel_toggle() override { app.panel_toggle(); }
    void panel_begin_input(u8 kind) override { app.panel_begin_input(kind); }
    Pane* dock_pane() override { return app.dock_pane(); }
    bool dock_edges(int* x0, int* y0, int* x1) override {
        const Pane* d = app.dock_pane();
        if (!d) return false;
        *x0 = d->x0, *y0 = d->y0, *x1 = d->x1;
        return true;
    }
    int tabs_px() override { return app.tabs_px(); }
    int dock_tool() override { return app.dock_tool(); }
    void dock_hide() override { app.dock_hide(); }
    void dock_terminal() override { app.dock_terminal(); }
    void debug_console(bool toggle) override { app.debug().console(toggle); }
    int right_tool() override { return app.right_tool(); }
    void right_toggle(int tool) override { app.right_toggle(tool); }
    bool right_hover(int px, int py) override { return app.right_hover(px, py); }
    bool right_mouse_down(int px, int py, int clicks) override { return app.right_mouse_down(px, py, clicks); }
    std::vector<TargetChoice> lab_choices() override { return app.lab_choices(); }
    size_t lab_selected() override { return app.lab_selected(); }
    void lab_select(size_t i) override { app.lab_select(i); }
    std::vector<std::pair<std::string, std::string>> lab_menu(size_t i) override { return app.lab_menu(i); }
    RunPlace run_place() override { return app.run_place(); }
    std::string run_held(const std::string& what, RunWait wait) override { return app.builds().run_refused(what, wait != RunWait::kNone, wait == RunWait::kStarts); }
    void run_place_switch() override { app.run_place_switch(); }
    bool lab_allows(std::string_view command) override { return app.lab_allows(command); }
    bool lab_ready(int kind) override { return app.lab_ready(kind); }
    bool lab_run(const std::string& command) override { return app.lab_run(command); }
    void lab_rescan() override { app.lab_rescan(); }
    bool lab_built_ok() override { return app.lab_built_ok(); }
    std::string lab_failed_note() override { return app.lab_failed_note(); }
    bool lab_inspector_on() override { return app.lab_inspector_on(); }
    void lab_toggle_inspector() override { app.lab_toggle_inspector(); }
    bool lab_hover(int px, int py) override { return app.lab_hover(px, py); }
    bool lab_mouse_down(int px, int py) override { return app.lab_mouse_down(px, py); }
    std::pair<u32, u32> problem_counts() override { return app.problem_counts(); }
    std::string build_activity() override { return app.build_activity(); }
    std::string command_keys_now(std::string_view title) override { return app.command_keys_now(title); }
    bool leader_open() override { return app.leader().open(); }
    void leader_toggle() override { app.leader().toggle(); }
    bool serial_dock_on() override { return app.serial_mon().dock_on(); }
    void serial_dock_show(bool on) override { app.serial_mon().dock_show(on); }
    bool serial_dock_hover(int px, int py) override { return app.serial_mon().dock_hover(px, py); }
    bool serial_dock_mouse_down(int px, int py, int clicks) override { return app.serial_mon().dock_mouse_down(px, py, clicks); }
    void settings_open() override { app.settings_open(); }
    void window_new() override { app.window_new(); }
    bool mouse_in_window() override { return app.mouse_x_ >= 0; }
    void build_choose(const std::string& key) override { app.builds().build_choose(key); }
    void build_run(int index) override { app.builds().build_run(index); }
    void build_stop() override { app.builds().build_stop(); }
    std::vector<ScriptButton> script_buttons() override { return app.plugins().script_buttons(); }
    u32 script_panel_count(bool right) override { return app.plugins().script_panel_count(right); }
    std::string script_panel_id(bool right, u32 i) override { return app.plugins().script_panel_id(right, i); }
    std::string script_panel_title(const std::string& id) override { return app.plugins().script_panel_title(id); }
    std::string script_panel_icon(const std::string& id) override { return app.plugins().script_panel_icon(id); }
    std::string script_panel_badge(const std::string& id, u32* ink) override { return app.plugins().script_panel_badge(id, ink); }
    u32 script_panel_actions(const std::string& id, std::vector<std::pair<std::string, std::string>>* out) override { return app.plugins().script_panel_actions(id, out); }
    bool script_panel_shown(const std::string& id) override { return app.plugins().script_panel_shown(id); }
    bool script_panel_show(const std::string& id, bool focus) override { return app.plugins().script_panel_show(id, focus); }
    bool script_panel_hide(const std::string& id) override { return app.plugins().script_panel_hide(id); }
    void script_panel_act(const std::string& id, int action) override { app.plugins().script_panel_act(id, action); }
    void script_toolbar_click(u32 i) override { app.plugins().script_toolbar_click(i); }
    std::string comment_left() override {
        app.vim_attach(), app.vim_language();
        return app.vim_->comment_left;
    }
    bool comment_block(std::string* open, std::string* close) override {
        app.vim_attach(), app.vim_language();
        const Vim& v = *app.vim_;
        if (v.code && *v.code->open) *open = v.code->open, *close = v.code->close;
        else *open = str_trim(v.comment_left), *close = str_trim(v.comment_right);  // (a language of the settings': its own marks)
        return !open->empty() && !close->empty();
    }

    FrontSplit front_split() override {
        const Pane& p = *app.pane_;
        return {p.view, p.cur_line, p.x1, p.y1, p.text_x, p.text_y, app.pad_x_, p.scroll_x, p.scroll_y};
    }
    double front_target_y() override { return app.pane_->target_y; }
    void front_target_y_set(double y) override { app.pane_->target_y = y; }
    u32 focus_view() override { return app.focus_view_; }
    int window_w() override { return app.px_w_; }
    int window_h() override { return app.px_h_; }
    int text_cw() override { return app.text_cw(); }
    int text_ch() override { return app.text_ch(); }
    double view_h() override { return app.view_h(); }
    u64 row_of_line(u64 line) override { return app.row_of_line(line); }
    u64 line_of_row(u64 row) override { return app.line_of_row(row); }
    double max_scroll_y() override { return app.max_scroll_y(); }
    u64 offset_at_point(float x, float y) override { return app.offset_at_point(x, y); }
    void point_line_col(float x, float y, u64* line, u32* col) override { app.point_line_col(x, y, line, col); }
    u32 split_view(Pane* split) override { return split->view; }
    u64 split_cursor_line(Pane* split) override { return split->cur_line; }
    void cell_shows(u64 row, u32 cell, u64* line, u32* col) override {
        const Wrap* w = app.wrap_on();
        if (w && w->look() && app.note_live().point(app.pane_->id, *w, row, cell, false, line, col)) return;
        *line = app.line_of_row(row), *col = cell + (w ? w->start_col(row) : 0);
    }
    void shown_at(u64 line, u32 col, u64* row, u32* cell) override { app.shown_at(*app.pane_, line, col, row, cell); }
    void palette_set(u32 ink, const std::array<float, 4>& rgba) override { std::ranges::copy(rgba, app.theme_.palette[ink]); }
    void splits_relaid() override {
        for (const std::unique_ptr<Pane>& p : app.panes_) p->cache_rev = ~0ull;
    }
    void cursor_jumped() override { app.scroll_to_cursor(true), app.jump_landed(); }
    void show_place(u64 line, u64 col) override { app.show_place(line, col); }
    int vim_mode() override { return app.vim_->mode(); }
    bool dragging() override { return app.dragging_; }
    void term_drop_text() override { app.terms().drop_text(); }
    bool dark() override { return app.dark(); }
    Look look() override { return app.look(); }
    void float_popup(Popup& p, int kind) override { app.fx_float(p, kind); }
    std::string init_path() override { return app.init_path_; }
    void lsp_soon(bool on) override { app.lsp_pending_ = on; }
    bool lsp_soon_due() override { return app.lsp_pending_; }
    void find_headings(std::vector<bool> heads) override { app.find_headings(std::move(heads)); }
    void find_on_alt(std::function<bool(u32)> fn) override { app.find_on_alt(std::move(fn)); }
    void find_filter_by(std::function<std::string(const std::string&)> fn) override { app.find_filter_by(std::move(fn)); }
    bool find_typed(const char* text) override { return app.find_typed(text); }
    std::string find_typed_text() override { return app.find_typed(); }
    char find_sigil() override { return app.find_sigil(); }
    bool find_none(const std::string& why) override { return app.find_none(why); }
    bool find_everywhere_open() override { return app.find_everywhere_open(); }
    void find_everywhere_rebuild() override { app.find_everywhere_rebuild(); }
    void find_stale() override { app.find_stale(); }
    void find_in_files(const std::string& word) override { app.find_open(App::kFindText, word); }
    bool files_do(FileTx& tx, std::vector<std::string>* failed) override { return app.files_do(tx, failed); }
    void files_undo_keep(FilesUndo undo) override { app.files_keep(std::move(undo)); }
    bool files_apply(FilesChange& c) override { return app.files_apply(c); }
    bool write_ask(FileWrite& w, std::string* why) override { return app.write_ask(w, why); }
    void write_kept(FileWrite w) override { app.write_kept(std::move(w)); }
    Wrote write_files(const std::string& what, std::vector<FileWrite> files, std::string* why) override { return app.write_files(what, std::move(files), why); }
    void refactor_show(RefactorAsk ask, size_t file) override { app.refactors().show(std::move(ask), file); }
    void refactor_offer(const std::string& prompt, const std::string& head, RefactorAsk ask) override { app.refactors().offer(prompt, head, std::move(ask)); }
    void files_moving(const std::vector<std::pair<std::string, std::string>>& moves, std::function<void()> then) override { app.lsp().lsp_files_moving(moves, std::move(then)); }
    void files_moved(std::vector<std::pair<std::string, std::string>> moves) override { app.refactors().files_moved(std::move(moves)); }
    std::string files_said(const std::vector<std::string>& names) override { return App::files_said(names); }
    void right_outline_take(std::vector<LspSymbol> symbols, bool server) override { app.right_outline_take(std::move(symbols), server); }
    void lab_inspected() override { app.lab_inspected(); }
    void peek_show(LspLocation loc) override { app.peek_show(std::move(loc)); }
    void peek_wait() override { app.peek_pending_ = true; }
    bool peek_taken() override { return std::exchange(app.peek_pending_, false); }
    bool format_with_program() override { return app.format_with_program(); }
    bool format_soon(bool then_save, bool changed_only) override { return app.format_soon(then_save, changed_only); }
    bool format_only_changed(Doc& d, const std::string& formatted) override { return app.format_only_changed(d, formatted); }
    void line_edits_make(Doc& d, const std::vector<LineEdit>& edits) override { app.line_edits_make(d, edits); }
    void format_changed_set(bool on) override { app.format_changed_ = on; }
    bool format_changed_take() override { return std::exchange(app.format_changed_, false); }
    bool format_saving() override { return app.format_saving_; }
    std::pair<u32, bool> format_indent() override { return app.format_indent(); }
    void snippet_items(const std::string& lang, std::vector<CompletionItem>* out) override { app.snippets().items(lang, out); }
    void postfix_items(u64 at, std::vector<CompletionItem>* out, size_t* members) override { app.snippets().postfix(at, out, members); }
    std::vector<std::pair<u32, std::string>> code_captures(const std::string& lang, std::string_view code) override { return app.code_captures(lang, code); }
    void cdb_check(const std::string& path) override { app.cdb_check(path); }
    bool bindings_definition(const LspLocation* server) override { return app.bindings_definition(server); }
    bool compiler_definition(u64 at) override { return app.compiler_defs().definition(at); }
    bool note_follow(u64 at) override { return app.note_links().follow(at) || app.code_notes().follow(at, false) || app.literate().follow(at, false) || app.cites().follow(at); }
    bool note_peek(u64 at) override { return app.literate().follow(at, true) || app.note_links().peek(at) || app.code_notes().follow(at, true); }
    bool note_uses(u64 at) override { return app.note_links().uses(at); }
    bool note_names(bool begin, u64* from, u32* tail, std::vector<CompletionItem>* out) override { return app.note_links().complete(begin, from, tail, out) || app.cites().complete(begin, from, tail, out); }
    std::vector<std::string> cite_hover(u64 off) override { return app.cites().hover(off); }
    bool sql_names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out) override { return app.sql().names(asked, from, tail, out); }
    bool sql_cell() override { return app.sql().in_cell(); }
    bool matlab_names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out) override { return app.matlab_code().names(asked, from, tail, out); }
    bool matlab_signature(SignatureInfo* out) override { return app.matlab_code().signature(out); }
    std::vector<std::string> matlab_hover(u64 off) override { return app.matlab_code().hover(off); }
    bool math_at(u64 at, u32 cols, u32 rows, MathHover* out) override { return app.markdown().math_at(at, cols, rows, out); }
    u32 math_image(const std::string& picture) override { return app.markdown().math_image(picture); }
    void notes_moved(const std::vector<std::pair<std::string, std::string>>& moves) override {
        app.literate().moved(moves);
        app.note_links().moved(moves);
        app.cell_pins().files_moved(moves);
    }
    bool ir_definition(u64 off, bool clicked) override { return app.ir().definition(off, clicked); }
    bool ir_uses(u64 off) override { return app.ir().uses(off); }
    bool script_sources(bool hover) override { return app.plugins().script_sources(hover); }
    void script_complete_ask(u64 anchor) override { app.plugins().script_complete_ask(anchor); }
    void script_hover_ask(u64 off, u64 w0, u64 w1, bool mouse) override { app.plugins().script_hover_ask(off, w0, w1, mouse); }
    void script_lsp_answers() override { app.script_lsp_answers(); }
    bool script_can_hold(std::string* why) override { return app.script_can_hold(why); }
    void script_hold() override { app.script_hold(); }
    void script_let_go() override { app.script_let_go(); }
    void script_hooks() override { app.script_hooks(); }
    int script_pcall(lua_State* L, int nargs, int nres) override { return app.script_pcall(L, nargs, nres); }
    void script_again() override {
        if (app.script_) app.script_->reload = true;
        post_wake(Wake::kScript);
    }
    std::string script_file_named(const std::string& chunk) override { return app.script_file_named(chunk); }
    bool debug_stopped() override { return app.debug().stopped(); }
    bool debug_hover_value(const std::string& expr, std::function<void(std::string value, std::string type)> then) override {
        return app.dbg().debug_hover_value(expr, std::move(then));
    }
    bool register_at(const Doc& d, u64 line, size_t at, std::string* periph, std::string* reg) override { return app.regs().register_at(d, line, at, periph, reg); }
    bool debug_periph_hover(const std::string& periph, const std::string& reg, std::function<void(std::vector<std::string>)> then) override {
        return app.dbg().debug_periph_hover(periph, reg, std::move(then));
    }
    void servers_show() override { app.diag().servers_show(); }
    bool docs_lookup(u64 off) override { return app.docs().lookup(off); }
    void docs_from_hover(const std::string& word, const std::string& markdown) override { app.docs().from_hover(word, markdown); }
    bool markdown_outline() override { return app.docs().markdown_outline(); }
    bool doc_library_link(const std::string& word) override { return app.highlights().follow(word) || app.doc_library().link(word); }
    void open_named(std::string name) override { app.open_named(std::move(name)); }
    void ldscript_completions(std::vector<CompletionItem>* out) override { app.embedded().ldscript_completions(out); }
    std::vector<std::string> ldscript_hover(u64 off) override { return app.embedded().ldscript_hover(off); }
    bool ldscript_definition() override { return app.embedded().ldscript_definition(); }
    bool ldscript_outline() override { return app.embedded().ldscript_outline(); }
    void xdc_items(std::vector<CompletionItem>* out) override { app.pins().xdc_items(out); }
    bool hdl_bits_hover(u64 off, std::function<void(const std::vector<BitsLine>&)> then) override { return app.hdl().hdl_bits_hover(off, std::move(then)); }
    bool xdc_port_info(u64 off, std::vector<std::string>* lines, HdlPlace* at) override { return app.pins().xdc_port_info(off, lines, at); }
    bool xdc_goto_port(bool say) override { return app.pins().xdc_goto_port(say); }
    bool fpga_outline() override { return app.fpga_reports().outline(); }
    void lib_add(const std::string& header) override { app.fw_libs().add(header); }
    bool lib_add_here() override { return app.fw_libs().here(); }
    void py_add_dependency(const std::string& name) override { app.py_tools().py_add_dependency(name); }
    void notebook_complete_ask(u64 start) override { app.notebooks().complete_ask(start); }
    bool notebook_kernel_up() override { return app.notebooks().kernel_up(); }
    ValueHover value_hover(u64 off, bool mouse) override {
        // (A secret masked on screen is not read out by the mouse resting on it.)
        if (mouse && app.masked_at(off)) return {off, off, {{"Hidden on screen: decoded once the cursor is on its line", -2, true}}};
        if (ValueHover bytes{off, off, {}}; app.bytes_hover(off, mouse, &bytes)) return bytes;  // (a hex view's: what they are, not what their digits would be)
        if (ValueHover lane{off, off, {}}; app.debug_data().lane_hover(off, &lane)) return lane;  // (a vector register's: by its bits, not its digits)
        ValueHover h = app.number_tools().hover(off);
        if (h.rows.empty()) h.from = h.to = off;
        std::vector<ValueHover::Row> colour;  // (a colour's first: 0xFF8800 is both)
        for (std::string& l : app.colours().hover(off)) colour.push_back({std::move(l), -2, false});
        for (std::string& l : app.scratchpad().hover(off)) colour.push_back({std::move(l), -2, false});  // (a scratchpad's line: its answer)
        h.rows.insert_range(h.rows.begin(), std::move(colour));
        return h;
    }
    void value_edit(u64 off, int form) override { app.number_tools().edit(off, form); }
    bool spelling_fix() override { return app.spelling().fix(); }
    void hdl_server_args(LspServer* s, const std::string& folder) override { app.hdl().hdl_server_args(s, folder); }
    void clangd_overrides(LspServer* s, const std::string& folder) override { app.clang_tools().clangd_overrides(s, folder); }
    u64& debug_gen() override { return app.debug_gen_; }
    void ask_any_name() override { app.find_any_name(); }
    void find_on_tab(std::function<void(const std::string&)> tab) override { app.find_on_tab(std::move(tab)); }
    void find_set_typed(const std::string& text) override { app.find_set_typed(text); }
    bool panel_has_keyboard() override { return app.panel_has_keyboard(); }
    void panel_show_debug() override { app.panel_show_debug(); }
    std::string path_mapped(const std::string& path) override { return app.path_mapped(path); }
    std::vector<std::pair<std::string, std::string>> paths_learned() override { return app.path_learned_; }
    void path_choose(const std::string& from, const std::string& to) override { app.path_choose(from, to); }
    u32 tab_wrap_width(u64 doc) override {
        Pane* where = nullptr;
        const Doc* d = app.find_doc(doc, &where);
        return d && where && where->doc == d ? app.wrap_width(*where) : 0;
    }
    void debug_open_at(const std::string& path, u64 line, bool beside, bool when_read, u64 back) override {
        app.lsp().hover_quiet();  // (no problem's popup over the line it stopped on)
        Pane* const keep = app.pane_;
        if (beside && (app.pane_ == app.dock_pane() || (app.pane_->doc && app.debug().console_doc(*app.pane_->doc))))
            for (const std::unique_ptr<Pane>& p : app.panes_)
                if (p.get() != keep && p.get() != app.dock_pane() && !p->floating && (app.pane_ == keep || p->id == back)) app.pane_ = p.get();
        const bool moved = app.pane_ != keep;
        if (app.open_path(path.c_str())) {
            Doc& d = *app.pane_->doc;
            if (d.loading && when_read) {
                d.goto_line = line, d.goto_col = 0, d.goto_utf16 = false;
            } else if (!d.loading) {
                d.ed.move_to(d.ed.buf.line_start(std::min<u64>(line, d.ed.buf.line_count() - 1)), false);
                app.scroll_to_cursor(true);  // (a stop at the edge brought a third of the way down, what follows it in view)
            }
        }
        if (moved)
            for (const std::unique_ptr<Pane>& p : app.panes_)
                if (p.get() == keep) app.pane_ = keep;
    }
    u64 term_docked(const std::string& dir, const std::string& command, const std::string& title) override { return app.term_docked(dir, command, title); }
    u64 term_join(const KeptInfo& k, bool focus) override { return app.term_join(k, focus); }
    std::vector<std::pair<u64, std::string>> term_kept() override {
        std::vector<std::pair<u64, std::string>> out;
        for (Doc* d : app.terms().all())
            if (std::string id = TermTabs::kept_id(*d->term); !id.empty()) out.emplace_back(d->id, std::move(id));
        return out;
    }
    void term_ended(u64 doc, std::function<void(int)> then) override { app.term_ended_[doc] = std::move(then); }
    i64 term_pid(u64 doc) override { return app.terms().pid(doc); }
    std::string term_tty(u64 doc) override { return app.terms().tty(doc); }
    void term_let_go(u64 doc) override { app.terms().let_go(doc); }
    void build_first_settle() override { app.build_first_settle(); }
    bool build_ready_for(const std::string& root) override { return app.builds().build_ready_for(root); }
    void build_when_ready(std::function<void()> go) override { app.builds().build_when_ready(std::move(go)); }
    std::string build_dump_text() override { return app.builds().build_dump("text"); }
    void flash_board(std::function<void(bool)> then, bool under_reset) override { app.flashing().board(FlashMode::kFlash, false, std::move(then), nullptr, under_reset); }
    void fpga_load(const BuildTask& c, bool into_flash) override { app.flashing().board(into_flash ? FlashMode::kFpgaFlash : FlashMode::kSram, false, {}, &c); }
    bool flash_busy() override { return app.flashing().busy(); }
    void hw_tests_run(std::vector<HwTestRun> runs, std::function<void(const HwTestNews&)> heard) override { app.hw_scripts().tests_run(std::move(runs), std::move(heard)); }
    void hw_tests_stop() override { app.hw_scripts().tests_stop(); }
    BoardStreams rtt_streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool read_now) override { return app.rtt().streams(c, elf, preset, false, read_now); }
    void rtt_session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan) override { app.rtt().session(c, elf, attach, plan); }
    bool rtt_session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, u64 ask, std::function<void()> go) override { return app.rtt().session_ready(c, elf, preset, ask, std::move(go)); }
    std::string py_adapter(const std::string& dir, std::string* python) override { return app.python().adapter(dir, python); }
    bool py_debug_ready(const std::string& dir, std::function<void()> then) override { return app.python().debug_ready(dir, std::move(then)); }
    std::string py_debugpy_why(const std::string& remote) override { return app.python().debugpy_why(remote); }
    std::string py_debugpy_at(const std::string& dir) override { return app.python().debugpy_at(dir); }
    void board_stopped_tell(bool stopped) override {
        app.rtos().stopped(stopped);
        app.heap_map().stopped(stopped);
        app.embedded().stopped(stopped);
        app.pio().stopped(stopped);
        app.regs().stopped(stopped);
        app.itrace().stopped(stopped);
        app.chip().stopped(stopped);
        if (!stopped) app.flash_dump().look_again(true);  // (ended: a crash in it may have left a dump)
    }
    void unnotify_starting(const std::string& start) override { app.unnotify_starting(start); }
    void trust_folder(const std::string& root) override { app.trust_folder(root); }
    std::string trust_lets(const std::string& root) override { return app.trust_lets(root); }
    void packs_find() override { app.packs().find(); }
    bool test_gutter(const Doc& d, u64 line) override { return app.testing().gutter(d, line); }
    bool fold_header(u64 line) override {
        const Folds* f = app.folds_on();
        return f && f->header(line);
    }
    bool gutter_shown() override { return app.gutter_px() != 0; }
    std::string nb_expr_at_cursor() override { return app.notebooks().expr_at_cursor(); }
    void sql_cell_run(DatabaseAsk ask) override { app.sql().cell_run(std::move(ask)); }
    u64 sql_cell_rows(u64 tab, const std::string& title, std::shared_ptr<TableSource> rows) override { return app.sql().cell_rows(tab, title, std::move(rows)); }
    void nb_value_at_cursor(bool picture) override { app.note_run().here() ? app.note_run().value_at_cursor(picture) : app.notebooks().value_at_cursor(picture); }
    const std::vector<std::string>* messages_kept() override { return app.script_ ? &app.script_->messages : nullptr; }
    u64 front_split_id() override { return app.pane_ ? app.pane_->id : 0; }
    void split_focus_id(u64 id) override {
        for (const std::unique_ptr<Pane>& p : app.panes_)
            if (p->id == id && p.get() != app.pane_) app.focus_pane(p.get());
    }
    u64 find_term_key(u64 doc) override { return app.find_open_ ? app.finding().term_key(doc) : 0; }
    void find_term_lit(u64 doc, u64 first, u32 rows, u32 cols, bool alt, std::vector<TermLit>* out) override { app.finding().term_lit(doc, first, rows, cols, alt, out); }
    bool wave_any() override { return app.wave_any(); }
    void each_tab_any(const std::function<void(Doc& d)>& each) override { app.each_tab_any(each); }
    Doc* find_doc_any(u64 id) override { return app.find_doc_any(id); }
    void handle_event(const SDL_Event& e) override { app.handle(e); }
    void forward_browse(const std::string& host, u16 port, const std::string& url) override { app.forwards().forward_browse(host, port, url); }
    void build_given(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) override { app.builds().build_given(name, kind, std::move(found)); }
    bool command_sending() override { return app.command_sending_; }
    Doc* term_front_or_last() override { return app.term_front_or_last(); }
    FindBox& find_state() override { return app.find_state(); }
    void find_box_typed(int mode, const std::string& typed) override { app.find_open(mode, typed); }
    void find_query() override { app.find_query(); }
    bool find_current(int wait_ms) override { return app.find_current(wait_ms); }
    void find_say(const std::string& text) override { app.find_say(text); }
    void vim_mouse() override { app.vim_mouse(); }
    void term_view_line(const Doc& d, u64 line) override { app.terms().view_line(d, line); }
    Doc* tab_of_file(const std::string& full, Pane** in) override {
        Pane* where = nullptr;
        size_t at = 0;
        if (!app.find_open(full, &where, &at)) return nullptr;
        if (in) *in = where;
        return where->docs[at].get();
    }
    Vim& vim_engine() override { return *app.vim_; }
    void vim_after(u32 result) override { app.vim_after(result); }
    std::string indent_unit() override { return app.indent_unit(); }
    void lsp_pop(u32 which) override { app.lsp().lsp_close(which); }
    bool lsp_completing() override { return app.lsp().lsp_completing(); }
    std::vector<std::pair<std::string, std::string>> signature_actions() override {
        std::vector<std::pair<std::string, std::string>> all = app.signatures().actions();
        for (auto& [title, what] : app.matlab_code().actions()) all.emplace_back(std::move(title), "matlab " + what);  // (and what MATLAB's checker says)
        return all;
    }
    void signature_run(std::string_view what) override {
        if (what.starts_with("matlab ")) app.matlab_code().run(what.substr(7));
        else app.signatures().run(what);
    }
    void lsp_after_key(u32 key) override { app.lsp().lsp_after_key(static_cast<SDL_Keycode>(key)); }
    void lsp_typed(const std::string& typed) override { app.lsp().lsp_typed(typed); }
    int visible_rows() override { return app.visible_rows(); }
    u32 front_cur_col() override { return app.pane_->cur_col; }
    std::string jumps_text() override { return app.jumps_text(); }
    void jumps_take(std::string_view text) override { app.jumps_take(text); }
    void script_mode_note() override {
        if (app.script_modes_) app.script_mode_seen();
    }
    bool chrome_here() override { return app.chrome_here(); }
    std::string script_pending_keys() override { return app.script_pending_keys(); }
    std::string script_status() override { return app.script_status_; }
    const VimPattern* find_highlight() override { return app.finding().highlight(); }
    u64 split_id(Pane* split) override { return split ? split->id : 0; }
    std::vector<Doc*> split_tabs(Pane* split) override {
        std::vector<Doc*> out;
        if (split)
            for (const std::shared_ptr<Doc>& d : split->docs) out.push_back(d.get());
        return out;
    }
    Doc* split_under_new(float share) override {
        Pane* fresh = app.split_pane(app.pane_, kEdgeBottom);
        if (!fresh) return nullptr;
        app.split_share(fresh, share);
        app.focus_pane(fresh);
        return app.add_doc(0);
    }
};

struct App::Features {
    Lent core;
    ShareFeature sharing{core, core, core, core, core, core, core, core, core};  // (first, so it goes last: as it did when it was App's, after every feature)
    UlpFeature ulp{core, core, core, core};
    SpiceFeature spice{core, core, core, core};
    WokwiFeature wokwi{core, core, core, core};
    ProfileFeature profiling{core, core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    AsmFeature assembly{core, core, core, core, core, core, core, core, core, core, core, core, core};
    MutationFeature mutation{core, core, core, core, core, core, core};
    KicadFeature kicad{core, core, core, core, core};
    KicadProbeFeature kicad_probe{kicad, core, core, core, core, core, core, core};
    CxxLayoutFeature cxx_layouts{core, core, core, core};
    DevicetreeFeature devicetree{kicad, core, core, core, core, core, core};
    BoardSimFeature board_sim{core, core, core, core, core, core};
    HostLogicFeature host_logic{core, core, core, core, core, core, core, core, core, core};
    SimCompareFeature sim_compare{core, core, core, core, core, core, core, core, core, core};
    CxxToolsFeature cxx_tools{core, core, core, core, core, core, core, core, core, core};
    ClangFeature clang_tools{core, core, core, core, core, core, core, core, core};
    SpeedFeature speed{core, core, core, core, core, core, clang_tools};
    DataLayoutFeature data_layouts{core, core, core, core, core, core, core, clang_tools};
    CppDepthFeature cpp_depth{core, core, core, core, core, core, core, core, core, speed};
    SlowBuildFeature slow_builds{core, core, core, core, core};
    IncludeCostFeature include_costs{core, core, core, core, core};
    TestsFeature testing{core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    CmakeFeature cmake{core, core, core, core, core, core, core, core};
    BazelFeature bazel{core, core, core, core};
    SpackFeature spack{core, core, core, core, core};
    ProjFeature proj_boxes{core, core, core, core, core, core, core};
    SpellFeature spelling{core, core, core, core, core, core};
    LibraryFeature doc_library{core, core, core, core, core};
    NotesFeature notes{core, core, core, core, core};
    CiteFeature citing{core, core, core, core, core, core};
    PictureLinkFeature picture_linking{notes, core, core, core, core};
    NoteLinksFeature note_links{notes, core, core, core, core, core, core, core, core, core, core};
    NotePropsFeature note_props{notes, core, core, core};
    NoteQueriesFeature note_queries{notes, note_links, core, core, core, core};
    NoteResultsFeature note_results{notes, note_queries, core, core, core, core, core};
    CodeNotesFeature code_notes{notes, note_links, core, core, core, core, core};
    LiterateFeature literate_code{core, core, core, core, core, core, core, core};
    NotesHereFeature notes_here{notes, core, core, core, core, core, core, core};
    ReqTraceFeature requirements{notes, core, core, core, core, core, core};
    NoteHealthFeature note_health{notes, core, core, core, core, core, core, core};
    NoteMoveFeature note_moves{notes, core, core, core, core, core};
    NotePlanFeature note_plan{notes, note_moves, core, core, core, core, core};
    NoteTableFeature note_tables{notes, note_moves, core, core, core, core, core, core};
    HexDiffFeature hexdiffs{core, core, core, core, core, core, core};
    ForwardFeature forwards{core, core, core, core, core, core};
    KeptTermsFeature kept_terms{core, core, core, core, core, core};
    FpgaResultsFeature fpga_runs{core, core, core, core, core, core, core, core};
    IocFeature cubemx{core, core, core, core, core};
    FloorplanFeature floorplan{fpga_runs, core, core, core, core, core, core, core};
    AsicFlowFeature asic_flow{fpga_runs, floorplan, core, core, core, core};
    NetlistFeature netlist{fpga_runs, core, core, core, core, core, core, core};
    BinaryFeature binary{core, core, core, core, core, core, core, core, core, core};
    AudioFeature audio{core, core, core, core, core, core};
    ShaderFeature shaders{core, core, core, core, core, core, core};
    GraphicsFeature graphics{core, core, core, core, core, core, core, core, core};
    HeapMapFeature heap_map{core, core, core, core, core, core, core, core, core};
    FpgaUseFeature fpga_use{core, core, core, core, core, core, core};
    PowerActivityFeature power_activity{fpga_runs, core, core, core, core, core, core};
    ContainersFeature container_tabs{core, core, core, core, core, core, core, core};
    ThrowawayFeature throwaways{core, core, core, core, core, core};
    SlurmFeature slurm{core, core, core, core, core, core, core};
    GitLabFeature gitlab{core, core, core, core, core, core, core, core, core};
    GpuDumpFeature gpu_dumps{core, core, core, core, core, core, core};
    JsonTreeFeature json_trees{core, core, core, core, core};
    MessagesFeature messages{core, core, core, core, core, core, core, core};
    IlaFeature ila{core, core, core, core, core, core};
    BusRegsFeature bus_regs{core, core, core, core, core, core, core, core, core};
    TrigFeature triggers{core, core, core, core, core, core, core};
    InsnFeature custom_insns{core, core, core, core, core, core, core, core};
    PipelineFeature pipelines{core, core, core, core, core, core, core};
    WaveScriptFeature wave_scripts{core, core, core, core, core, core};
    DesignGraphFeature design_graphs{core, core, core, core, core, core, core};
    CheckpointFeature checkpoints{core, core, core, core, core, core};
    CosimFeature cosim{core, core, core, core, core, core, core, core, core, core};
    SimDebugFeature sim_debug{core, core, core, core, core, core, core, core};
    ProjectFilesFeature project_files{core, core, core, core, core};
    ScriptDebugFeature script_debug{core, core, core, core, core, core};
    CellDebugFeature cell_debug{core, core, core};
    GitHubServer github{core, core, core, core};
    GiteaServer gitea{core, core, core};
    CiFeature ci{core, core, core, core, core, core, core, core, core};
    FolderCompareFeature folder_cmp{core, core, core, core, core, core, core};
    BoardActionsFeature board_tools{core, core, core, core, core, core, core, core};
    ReportFeature fpga_reports{core, core, core, core, core};
    QemuFeature qemu{core, core, core, core, core, core};
    MexFeature mex{core, core, core, core, core, core};
    McaFeature mca{core, core, core, core};
    SimFeature sim_runs{core, core, core, core, core, core, core};
    LogFeature system_log{core, core, core, core};
    DocsetsFeature docset_pages{core, core, core, core};
    VhdlBenchFeature vhdl_benches{core, core, core, core, core};
    IssuesFeature issues{core, core, core, core, core, core};
    ProbesFeature probe_picker{core, core, core, core, core};
    ArchiveFeature archives{core, core, core, core};
    FwLibsFeature fw_libs{core, core, core, core, core, core, core, core};
    BitFieldsFeature bit_fields{core, core, core, core, core};
    NumberFeature number_tools{core, core};
    FloatsFeature floats{core, core, core};
    RvPlayFeature rv_play{core, core, core, core, core, core};
    ColourFeature colours{core, core, core, core, core};
    SymbolsFeature symbols{core, core, core, core};
    ColumnsFeature column_tools{core, core, core};
    DatagenFeature datagen{core, core};
    FilterFeature filters{core, core, core, core, core, core, core, core};
    TransformFeature transforms{core, core, core, core, core, core, core};
    PacksFeature packs{core, core, core, core, core, core};
    CaptureFeature frame_capture{core, core, core, core};
    ValidUsageFeature valid_usage{core, core, core, core};
    FuzzFeature fuzz{core, core, core, core, core};
    TestbenchFeature testbenches{core, core, core, core, core, core, core};
    RunsFeature recent_runs{core, core, core, core, core, core, core};
    EncodingFeature encodings{core, core, core};
    FpgaMsgFeature fpga_msgs{core, core, core, core, core, core, core, core};
    SysviewFeature sysview_rec{core, core, core, core};
    DoctorFeature doctor_tools{core, core, core, core, core, core};
    FwImageFeature fwimage{binary, core, core, core, core, core, core, core, core, core};
    VariantFeature variants{core, core, core, core, core};
    CmdBenchFeature cmd_bench{core, core, core, core, core};
    RecoveryFeature recovery{core, core, core, core, core, core, core, core, core};
    ScratchFeature scratch{core, core, core};
    BookmarksFeature bookmarks{core, core, core, core, core, core};
    MacrosFeature macros{core, core, core, core};
    ScratchpadFeature scratchpad{core, core, core, core, core};
    DocCommentFeature doc_comments{core, core, core};
    ExitsFeature exits{core, core, core};
    ScriptMarksFeature script_marks{core, core, core, core, core};
    ScriptDocsFeature script_docs{core, core, core, core, core, core};
    IrFeature ir{core, core, core, core, core};
    IrGraphFeature ir_graphs{core, core, core, core, core};
    MemmapFeature memory_maps{core, core, core, core, core};
    HandoffFeature handoffs{core, core, core, core, core, core, core, core};
    PassesFeature passes{core, core, core, core, core, core, core};
    ExpandFeature expander{core, core, core, core, core, core, core};
    ConceptFeature concept_failures{core, core, core, core, core, core};
    SigSyncFeature signatures{core, core, core, core, core, core, core, core};
    EditorConfigFeature editorconfig{core, core};
    PyEnvFeature py_env{core, core, core, core, core, core, core};
    PyImportsFeature py_imports{core, core, core, core, core, core};
    RegexEnginesFeature regex_engines{core, core, core, core, core, core, core};
    DevDocsFeature dev_docs{core, core, core, core};
    OwnCrashFeature own_crashes{core, core, core, core};
    CrashFeature crash_decode{core, core, core, core, core};
    RtosFeature rtos{core, core, core, core};
    StreamHealthFeature stream_health{core, core, core, core, core};
    PioFeature pio{core, core, core, core, core, core, core};
    RegsFeature regs{core, core, core, core, core, core, core};
    ItraceFeature itrace{core, core, core, core, core, core, core, core};
    ChipFeature chip{core, core, core, core};
    BramFeature bram{core, core, core, core, core, core, core};
    FlashLayoutFeature flash_layout{core, core, core, core, core, core};
    ArtifactsFeature artifacts{core, core, core, core, core};
    Ppk2Feature ppk2{core, core, core, core, core, core, core};
    PowerFeature power{core, core, core, core, core, core, core, core};
    ScpiFeature scpi{core, core, core, core, core, core, core};
    OscilloscopeFeature oscilloscope{core, core, core, core, core, core};
    RailsFeature rails{core, core, core, core, core, core, core};
    DevicesFeature device_list{core, core, core, core, core, core, core, core};
    FarmFeature board_farm{core, core, core, core, core, core};
    CanFeature can_bus{core, core, core, core, core, core};
    PacketsFeature packets{core, core, core, core, core, core, core, core};
    BusTimingFeature bus_timing{core, core, core, core};
    ClockFeature clocks{core, core, core, core, core, core, core};
    PinoutFeature pinouts{core, core, core, core, core};
    BleFeature ble{core, core, core, core, core};
    DeviceUpdateFeature device_updates{core, core, core, core, core, core};
    KconfigFeature kconfig{core, core, core, core, core};
    StackFeature stack_depth{core, core, core, core, core, core};
    FoldersFeature session_folders{core, core, core};
    LfsFeature lfs{core, core, core, core, core};
    EspFeature esp{core, core, core, core, core, core, core};
    FlashWearFeature flash_wear{esp, core, core, core, core, core, core, core, core};
    FlashDumpFeature flash_dump{esp, core, core, core, core, core, core, core};
    ContainerFeature dev_container{core, core, core, core};
    MatlabToolsFeature matlab_tools{core, core, core, core, core, core};
    MatlabCheckFeature matlab_checks{core, core, core, core};
    MatlabJobsFeature matlab_jobs{core, core, core, core, core, core, core};
    MatlabCheckupFeature matlab_checkup{core, core, core, core, core, core};
    SyntaxDiffFeature syntax_diff{core, core, core, core, core, core};
    LibFuzzFeature libfuzz{core, core, core, core, core};
    CozFeature coz{core, core, core, core};
    CountersFeature counters{core, core, core, core, core, core, profiling, speed};
    OmniprobeFeature omniprobe{core, core, core, core};
    GpuCheckFeature gpu_check{core, core, core, core};
    GpuRaceFeature gpu_races{core, core, core, core, core};
    CallOrderFeature call_order{core, core, core, core, core, core};
    PyConsoleFeature py_vars{core, core, core, core, core, core, core};
    SlxFeature slx{core, core, core, core, core, core};
    CythonFeature cython{core, core, core, core, core};
    VulnsFeature vulns{core, core, core, core, core};
    ArrayCmpFeature array_cmp{core, core, core, core, core, core};
    PgoFeature pgo{core, core, core, core, core};
    HlsFeature hls{core, core, core, core, core, core};
    GhActionsFeature gh_actions{core, core, core, core};
    TrustZoneFeature trustzone{core, core, core, core};
    CxxModulesFeature cxx_modules{core, core, core, core, core};
    CompDefsFeature compiler_defs{core, core, core, core};
    TodosFeature todos{core, core, core, core};
    KanbanFeature kanban{notes, core, core, core, core, core, core, core, core};
    PyAsyncFeature pyasync{core, core, core, core};
    MisraFeature misra{core, core, core, core, core};
    RuleCheckFeature rule_checks{core, core, core, core, core, core, core};
    ContractsFeature contracts{core, core, core, core, core, core};
    HdlPkgFeature hdl_pkg{core, core, core, core};
    UsbDescFeature usb_desc{core, core, core, core};
    SecretsFeature secrets{core, core, core, core, core};
    ConfigSyncFeature config_sync{core, core, core, core, core};
    IrqShareFeature irq_share{core, core, core, core};
    FpgaGenFeature fpga_gen{core, core, core, core, core, core};
    PinsFeature pins{core, core, core, core, core, core, core, core};
    TclFeature tcl{core, core, core, core, core, core, core, core};
    SvFeature sv{core, core, core, core, core, core, core, core, core, core, core, core, core};
    HdlFeature hdl{core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    PythonFeature python{core, core, core, core, core, core};
    PyToolsFeature py_tools{core, core, core, core, core, core, core, core, core};
    ArchFeature arch{core, core, core, core, core, core, core, core, core};
    RefactorStepsFeature refactor_steps{core, core, core, core, core, core, core, core};
    PlotsFeature plots{core, core, core, core, core, core, core, core, core};
    MatlabFeature matlab{core, core, core, core, core, core, core, core, core, core};
    MatlabCodeFeature matlab_code{core, core, core, core, core, core, core, core, matlab_checks};
    NotebookFeature notebooks{core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    PrFeature prs{core, core, core, core, core, core, core, core, core, core, core};
    GitFeature git{core, core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    GitMoreFeature git_more{core, core, core, core, core};
    GitAbsorbFeature git_absorb{core, core, core, core};
    GitCloneFeature git_clone{core, core, core, core, core};
    GitRemotesFeature git_remotes{core, core, core};
    GitMailFeature git_mail{core, core, core};
    RangeDiffFeature range_diff{core, core, core, core};
    CompareRunFeature comparison{core, core, core, core, core, core, core};
    WorksetFeature workset{core, core, core, core, core};
    UpdateFeature updates{core, core, core, core, core, core, core};
    InstallFeature installs{core, core};
    MachineFeature machine{core, core, core, core, core, core, core, core};
    DiskFeature disk_use{core, core, core, core, core, core, core};
    PdfFeature pdfs{core, core, core, core, core, core, core, core};
    TableFeature tables{core, core, core, core, core, core, core, core, core, core, core};
    PcapFeature captures{core, core, core, core, core, core, core};
    SqlFeature sql{tables, core, core, core, core, core, core, core};
    NetPadFeature requests{core, core, core, core, core, core, core, "blit/" + App::version()};
    InstanceFeature instances{core, core, core, core, core, core};
    RemoteFeature remote{core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core};  // (its files and connections go earlier, where App's remote_ did: RemoteGone)
    DiredFeature dired{core, core, core, core, core, core, core, core, core};
    RefactorFeature refactors{core, core, core, core, core, core, core, core, core, core};
    HistoryFeature local_history{core, core, core, core, core, core, core, core, core};
    DocsFeature docs_tab{core, core, core, core, core, core, core, core, core, core, core};
    DocSearchFeature doc_searches{docs_tab, dev_docs, docset_pages, doc_library, notes, core, core, core, core, core};
    DiagFeature self_diag{core, core, core, core, core, core, core};
    SerialFeature serial_mon{core, core, core, core, core, core, core, core, core, core, core, core, core};
    FirmwareFeature firmware{core, core, core, core, core, core, core};
    FlashFeature flashing{core, core, core, core, core, core, core};
    HwScriptsFeature hw_scripts{core, core, core, core, core, core, flashing};
    RttFeature rtt{core, core, core, core, core, core, core, core, core, core};
    PinListFeature pin_list{cubemx, devicetree, core, core, core, core, core, core, core};
    EmbFeature embedded{pin_list, core, core, core, core, core, core, core, core, core, core, core, core, core};
    ImagesFeature pictures{core, core, core, core, core, core, core, core, core, core};
    DiagramViewFeature diagram_tabs{core, core, core, core, core, core, core, core, core, core};
    WaveSaveFeature wave_saves{diagram_tabs, core, core, core, core, core, core};
    SysCanvasFeature sys_canvas{diagram_tabs, core, core, core, core, core};
    AxiComposeFeature axi_compose{core, core, core, core, core};
    QueuesFeature queue_models{diagram_tabs, core, core, core, core, core, core, core, core};
    DiagramRunFeature diagram_runs{core, core, core, core};
    MarkdownFeature md_preview{citing, note_links, note_results, core, core, core, core, core, core, core, core, core, core, core};
    HighlightFeature highlighting{notes, doc_library, pdfs, core, core, core, core};
    NoteLiveFeature note_live{md_preview, notes, note_props, core, core, core, core};
    NoteRunFeature note_run{core, core, core, core, core, core, core, core, core, notes, notebooks};
    RunbookFeature runbooks{notes, note_run, core, core, core, core, core};
    CellSliderFeature cell_sliders{core, core, core, notebooks, note_run};
    CellInputFeature cell_inputs{core, core, core, core, core, note_run};
    CellPinsFeature cell_pins{core, core, core, core, core, notebooks, note_run, md_preview};
    KeptKernelsFeature kept_kernels{core, core, core, core, notebooks, note_run};
    NoteCardsFeature note_cards{notes, md_preview, core, core, core, core};
    ExportFeature exporting{citing, notes, note_links, md_preview, notebooks, core, pdfs, core, core, core, core, core, core, core, core};
    NoteNotebookFeature note_notebooks{notes, core, core, core, core, core};
    LeaderFeature command_menu{core, core, core, core, core, core, core, core};
    DesktopFeature desktop{core, core, core, core, core, core, core, core};
    LspFeature language{core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    PluginsFeature plugin_ui{core, core, core, core, core, core, core, core, core, core, core};
    StudioFeature frame{core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    DebugFeature debugging{core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core, core};
    DebugDataFeature debug_data{debugging, tables, core, core, core, core, core, core, core};
    BundleFeature debug_bundles{debugging, core, core, core, core, core, core, core, core, core};
    PrecisionFeature precision_checks{core, core, core, core, core, core};
    StepCheckFeature step_check{core, core, core, core, core, core};
    MpiMapFeature mpi_waits{core, core, core, core, core};
    MpiFeature mpi_runs{mpi_waits, core, core, core, core, core, core, core};
    MpiValuesFeature mpi_compare{debugging, core, core, core, core, core, core};
    SpecFeature spec_checks{core, core, core, core, core};
    SpecRunFeature spec_runs{spec_checks, core, core, core, core, core, core, core, core};
    TermsFeature terminals{core, core, core, core, core, core, core, core, core, core, core, core, core};
    FindFeature finder{core, core, core, core, core, core, core, core, core, core, core, core};
    SnippetsFeature snippet_runs{core, core, core, core, core, core, core, core};
    VimFeature modal_keys{core, core, core, core, core, core, core, core};
    explicit Features(App& a) : core(a) {}
};

void App::FeaturesGone::operator()(Features* f) const { delete f; }

App::Features& App::features() {
    if (!features_) features_.reset(new Features(*this));
    return *features_;
}

UlpFeature& App::ulp() { return features().ulp; }
SpiceFeature& App::spice() { return features().spice; }
WokwiFeature& App::wokwi() { return features().wokwi; }
ProfileFeature& App::profiling() { return features().profiling; }
AsmFeature& App::assembly() { return features().assembly; }
MutationFeature& App::mutation() { return features().mutation; }
KicadFeature& App::kicad() { return features().kicad; }
KicadProbeFeature& App::kicad_probe() { return features().kicad_probe; }
CxxLayoutFeature& App::cxx_layouts() { return features().cxx_layouts; }
DevicetreeFeature& App::devicetree() { return features().devicetree; }
BoardSimFeature& App::board_sim() { return features().board_sim; }
HostLogicFeature& App::host_logic() { return features().host_logic; }
SimCompareFeature& App::sim_compare() { return features().sim_compare; }
CxxToolsFeature& App::cxx_tools() { return features().cxx_tools; }
CppDepthFeature& App::cpp_depth() { return features().cpp_depth; }
SlowBuildFeature& App::slow_builds() { return features().slow_builds; }
IncludeCostFeature& App::include_costs() { return features().include_costs; }
TestsFeature& App::testing() { return features().testing; }
ClangFeature& App::clang_tools() { return features().clang_tools; }
CmakeFeature& App::cmake() { return features().cmake; }
BazelFeature& App::bazel() { return features().bazel; }
SpackFeature& App::spack() { return features().spack; }
ProjFeature& App::proj_boxes() { return features().proj_boxes; }
SpellFeature& App::spelling() { return features().spelling; }
LibraryFeature& App::doc_library() { return features().doc_library; }
NoteLiveFeature& App::note_live() { return features().note_live; }
NoteRunFeature& App::note_run() { return features().note_run; }
RunbookFeature& App::runbooks() { return features().runbooks; }
CellSliderFeature& App::cell_sliders() { return features().cell_sliders; }
CellInputFeature& App::cell_inputs() { return features().cell_inputs; }
CellPinsFeature& App::cell_pins() { return features().cell_pins; }
const NoteLiveFeature& App::note_live() const { return const_cast<App*>(this)->features().note_live; }
NotesFeature& App::notes() { return features().notes; }
CiteFeature& App::cites() { return features().citing; }
HighlightFeature& App::highlights() { return features().highlighting; }
PictureLinkFeature& App::picture_links() { return features().picture_linking; }
NoteCardsFeature& App::note_cards() { return features().note_cards; }
ExportFeature& App::exports() { return features().exporting; }
NoteNotebookFeature& App::note_notebooks() { return features().note_notebooks; }
NoteHealthFeature& App::note_health() { return features().note_health; }
NoteLinksFeature& App::note_links() { return features().note_links; }
NotePropsFeature& App::note_props() { return features().note_props; }
NoteQueriesFeature& App::note_queries() { return features().note_queries; }
NoteResultsFeature& App::note_results() { return features().note_results; }
CodeNotesFeature& App::code_notes() { return features().code_notes; }
LiterateFeature& App::literate() { return features().literate_code; }
NotesHereFeature& App::notes_here() { return features().notes_here; }
ReqTraceFeature& App::requirements() { return features().requirements; }
NoteMoveFeature& App::note_moves() { return features().note_moves; }
NotePlanFeature& App::note_plan() { return features().note_plan; }
NoteTableFeature& App::note_tables() { return features().note_tables; }
HexDiffFeature& App::hexdiffs() { return features().hexdiffs; }
ForwardFeature& App::forwards() { return features().forwards; }
KeptTermsFeature& App::kept_terms() { return features().kept_terms; }
KeptKernelsFeature& App::kept_kernels() { return features().kept_kernels; }
FpgaResultsFeature& App::fpga_runs() { return features().fpga_runs; }
IocFeature& App::cubemx() { return features().cubemx; }
FpgaUseFeature& App::fpga_use() { return features().fpga_use; }
PowerActivityFeature& App::power_activity() { return features().power_activity; }
FloorplanFeature& App::floorplan() { return features().floorplan; }
AsicFlowFeature& App::asic_flow() { return features().asic_flow; }
NetlistFeature& App::netlist() { return features().netlist; }
BinaryFeature& App::binary() { return features().binary; }
AudioFeature& App::audio() { return features().audio; }
ShaderFeature& App::shaders() { return features().shaders; }
GraphicsFeature& App::graphics() { return features().graphics; }
HeapMapFeature& App::heap_map() { return features().heap_map; }
ContainersFeature& App::container_tabs() { return features().container_tabs; }
ThrowawayFeature& App::throwaways() { return features().throwaways; }
SlurmFeature& App::slurm() { return features().slurm; }
GiteaServer& App::gitea() { return features().gitea; }
GitHubServer& App::github() { return features().github; }
GitLabFeature& App::gitlab() { return features().gitlab; }
GpuDumpFeature& App::gpu_dumps() { return features().gpu_dumps; }
JsonTreeFeature& App::json_trees() { return features().json_trees; }
MessagesFeature& App::messages() { return features().messages; }
IlaFeature& App::ila() { return features().ila; }
BusRegsFeature& App::bus_regs() { return features().bus_regs; }
TrigFeature& App::triggers() { return features().triggers; }
InsnFeature& App::custom_insns() { return features().custom_insns; }
PipelineFeature& App::pipelines() { return features().pipelines; }
WaveSaveFeature& App::wave_saves() { return features().wave_saves; }
WaveScriptFeature& App::wave_scripts() { return features().wave_scripts; }
DesignGraphFeature& App::design_graphs() { return features().design_graphs; }
CheckpointFeature& App::checkpoints() { return features().checkpoints; }
CosimFeature& App::cosim() { return features().cosim; }
SimDebugFeature& App::sim_debug() { return features().sim_debug; }
ProjectFilesFeature& App::project_files() { return features().project_files; }
ScriptDebugFeature& App::script_debug() { return features().script_debug; }
CellDebugFeature& App::cell_debug() { return features().cell_debug; }
CiFeature& App::ci() { return features().ci; }
FolderCompareFeature& App::folder_cmp() { return features().folder_cmp; }
BoardActionsFeature& App::board_tools() { return features().board_tools; }
ReportFeature& App::fpga_reports() { return features().fpga_reports; }
QemuFeature& App::qemu() { return features().qemu; }
MexFeature& App::mex() { return features().mex; }
McaFeature& App::mca() { return features().mca; }
SimFeature& App::sim_runs() { return features().sim_runs; }
LogFeature& App::system_log() { return features().system_log; }
DocsetsFeature& App::docset_pages() { return features().docset_pages; }
VhdlBenchFeature& App::vhdl_benches() { return features().vhdl_benches; }
IssuesFeature& App::issues() { return features().issues; }
ProbesFeature& App::probe_picker() { return features().probe_picker; }
ArchiveFeature& App::archives() { return features().archives; }
FwLibsFeature& App::fw_libs() { return features().fw_libs; }
BitFieldsFeature& App::bit_fields() { return features().bit_fields; }
NumberFeature& App::number_tools() { return features().number_tools; }
FloatsFeature& App::floats() { return features().floats; }
RvPlayFeature& App::rv_play() { return features().rv_play; }
ColumnsFeature& App::column_tools() { return features().column_tools; }
DatagenFeature& App::datagen() { return features().datagen; }
FilterFeature& App::filters() { return features().filters; }
ColourFeature& App::colours() { return features().colours; }
SymbolsFeature& App::symbols() { return features().symbols; }
TransformFeature& App::transforms() { return features().transforms; }
PacksFeature& App::packs() { return features().packs; }
CaptureFeature& App::frame_capture() { return features().frame_capture; }
ValidUsageFeature& App::valid_usage() { return features().valid_usage; }
FuzzFeature& App::fuzz() { return features().fuzz; }
TestbenchFeature& App::testbenches() { return features().testbenches; }
RunsFeature& App::runs() { return features().recent_runs; }
EncodingFeature& App::encodings() { return features().encodings; }
FpgaMsgFeature& App::fpga_msgs() { return features().fpga_msgs; }
SysviewFeature& App::sysview_rec() { return features().sysview_rec; }
DoctorFeature& App::doctor_tools() { return features().doctor_tools; }
FwImageFeature& App::fwimage() { return features().fwimage; }
VariantFeature& App::variants() { return features().variants; }
CmdBenchFeature& App::cmd_bench() { return features().cmd_bench; }
RecoveryFeature& App::recovery() { return features().recovery; }
ScratchFeature& App::scratch() { return features().scratch; }
BookmarksFeature& App::bookmarks() { return features().bookmarks; }
MacrosFeature& App::macros() { return features().macros; }
ScratchpadFeature& App::scratchpad() { return features().scratchpad; }
DocCommentFeature& App::doc_comments() { return features().doc_comments; }
ExitsFeature& App::exits() { return features().exits; }
ScriptMarksFeature& App::script_marks() { return features().script_marks; }
ScriptDocsFeature& App::script_docs() { return features().script_docs; }
IrFeature& App::ir() { return features().ir; }
IrGraphFeature& App::ir_graphs() { return features().ir_graphs; }
MemmapFeature& App::memory_maps() { return features().memory_maps; }
HandoffFeature& App::handoffs() { return features().handoffs; }
PassesFeature& App::passes() { return features().passes; }
ExpandFeature& App::expander() { return features().expander; }
ConceptFeature& App::concept_failures() { return features().concept_failures; }
SqlFeature& App::sql() { return features().sql; }
NetPadFeature& App::requests() { return features().requests; }
SigSyncFeature& App::signatures() { return features().signatures; }
DataLayoutFeature& App::data_layouts() { return features().data_layouts; }
SpeedFeature& App::speed() { return features().speed; }
EditorConfigFeature& App::editorconfig() { return features().editorconfig; }
PyEnvFeature& App::py_env() { return features().py_env; }
PyImportsFeature& App::py_imports() { return features().py_imports; }
RegexEnginesFeature& App::regex_engines() { return features().regex_engines; }
DevDocsFeature& App::dev_docs() { return features().dev_docs; }
OwnCrashFeature& App::own_crashes() { return features().own_crashes; }
CrashFeature& App::crash_decode() { return features().crash_decode; }
RtosFeature& App::rtos() { return features().rtos; }
StreamHealthFeature& App::stream_health() { return features().stream_health; }
PioFeature& App::pio() { return features().pio; }
RegsFeature& App::regs() { return features().regs; }
ItraceFeature& App::itrace() { return features().itrace; }
ChipFeature& App::chip() { return features().chip; }
BramFeature& App::bram() { return features().bram; }
FlashLayoutFeature& App::flash_layout() { return features().flash_layout; }
PrecisionFeature& App::precision() { return features().precision_checks; }
ArtifactsFeature& App::artifacts() { return features().artifacts; }
StepCheckFeature& App::step_check() { return features().step_check; }
MpiFeature& App::mpi() { return features().mpi_runs; }
MpiMapFeature& App::mpi_map() { return features().mpi_waits; }
MpiValuesFeature& App::mpi_values() { return features().mpi_compare; }
SpecFeature& App::specs() { return features().spec_checks; }
SpecRunFeature& App::spec_runs() { return features().spec_runs; }
DebugDataFeature& App::debug_data() { return features().debug_data; }
BundleFeature& App::bundles() { return features().debug_bundles; }
Ppk2Feature& App::ppk2() { return features().ppk2; }
PowerFeature& App::power() { return features().power; }
ScpiFeature& App::scpi() { return features().scpi; }
OscilloscopeFeature& App::oscilloscope() { return features().oscilloscope; }
RailsFeature& App::rails() { return features().rails; }
DevicesFeature& App::device_list() { return features().device_list; }
FarmFeature& App::farm() { return features().board_farm; }
DeviceDesk& App::device_desk() { return features().core.desk; }
FlashWearFeature& App::flash_wear() { return features().flash_wear; }
FlashDumpFeature& App::flash_dump() { return features().flash_dump; }
DeviceUpdateFeature& App::device_updates() { return features().device_updates; }
PacketsFeature& App::packets() { return features().packets; }
BusTimingFeature& App::bus_timing() { return features().bus_timing; }
ClockFeature& App::clocks() { return features().clocks; }
PinoutFeature& App::pinouts() { return features().pinouts; }
CanFeature& App::can_bus() { return features().can_bus; }
BleFeature& App::ble() { return features().ble; }
KconfigFeature& App::kconfig() { return features().kconfig; }
StackFeature& App::stack_depth() { return features().stack_depth; }
FoldersFeature& App::session_folders() { return features().session_folders; }
LfsFeature& App::lfs() { return features().lfs; }
EspFeature& App::esp() { return features().esp; }
ContainerFeature& App::dev_container() { return features().dev_container; }
MatlabToolsFeature& App::matlab_tools() { return features().matlab_tools; }
MatlabCheckFeature& App::matlab_checks() { return features().matlab_checks; }
MatlabJobsFeature& App::matlab_jobs() { return features().matlab_jobs; }
MatlabCheckupFeature& App::matlab_checkup() { return features().matlab_checkup; }
SyntaxDiffFeature& App::syntax_diff() { return features().syntax_diff; }
LibFuzzFeature& App::libfuzz() { return features().libfuzz; }
CozFeature& App::coz() { return features().coz; }
CountersFeature& App::counters() { return features().counters; }
OmniprobeFeature& App::omniprobe() { return features().omniprobe; }
GpuCheckFeature& App::gpu_check() { return features().gpu_check; }
GpuRaceFeature& App::gpu_races() { return features().gpu_races; }
CallOrderFeature& App::call_order() { return features().call_order; }
PyConsoleFeature& App::py_vars() { return features().py_vars; }
SlxFeature& App::slx() { return features().slx; }
CythonFeature& App::cython() { return features().cython; }
VulnsFeature& App::vulns() { return features().vulns; }
ArrayCmpFeature& App::array_cmp() { return features().array_cmp; }
PgoFeature& App::pgo() { return features().pgo; }
HlsFeature& App::hls() { return features().hls; }
GhActionsFeature& App::gh_actions() { return features().gh_actions; }
TrustZoneFeature& App::trustzone() { return features().trustzone; }
CxxModulesFeature& App::cxx_modules() { return features().cxx_modules; }
CompDefsFeature& App::compiler_defs() { return features().compiler_defs; }
TodosFeature& App::todos() { return features().todos; }
KanbanFeature& App::kanban() { return features().kanban; }
PyAsyncFeature& App::pyasync() { return features().pyasync; }
MisraFeature& App::misra() { return features().misra; }
RuleCheckFeature& App::rule_checks() { return features().rule_checks; }
ContractsFeature& App::contracts() { return features().contracts; }
HdlPkgFeature& App::hdl_pkg() { return features().hdl_pkg; }
UsbDescFeature& App::usb_desc() { return features().usb_desc; }
SecretsFeature& App::secrets() { return features().secrets; }
ConfigSyncFeature& App::config_sync() { return features().config_sync; }
IrqShareFeature& App::irq_share() { return features().irq_share; }
FpgaGenFeature& App::fpga_gen() { return features().fpga_gen; }
PinsFeature& App::pins() { return features().pins; }
TclFeature& App::tcl() { return features().tcl; }
SvFeature& App::sv() { return features().sv; }
HdlFeature& App::hdl() { return features().hdl; }
PythonFeature& App::python() { return features().python; }
PyToolsFeature& App::py_tools() { return features().py_tools; }
ArchFeature& App::arch() { return features().arch; }
RefactorStepsFeature& App::refactor_steps() { return features().refactor_steps; }
PlotsFeature& App::plots() { return features().plots; }
MatlabFeature& App::matlab() { return features().matlab; }
MatlabCodeFeature& App::matlab_code() { return features().matlab_code; }
NotebookFeature& App::notebooks() { return features().notebooks; }
PrFeature& App::prs() { return features().prs; }
GitFeature& App::git() { return features().git; }
GitMoreFeature& App::git_more() { return features().git_more; }
GitAbsorbFeature& App::git_absorb() { return features().git_absorb; }
GitCloneFeature& App::git_clone() { return features().git_clone; }
GitRemotesFeature& App::git_remotes() { return features().git_remotes; }
GitMailFeature& App::git_mail() { return features().git_mail; }
RangeDiffFeature& App::range_diff() { return features().range_diff; }
CompareRunFeature& App::comparison() { return features().comparison; }
WorksetFeature& App::workset() { return features().workset; }
UpdateFeature& App::updates() { return features().updates; }
InstallFeature& App::installs() { return features().installs; }
MachineFeature& App::machine() { return features().machine; }
DiskFeature& App::disk_use() { return features().disk_use; }
PdfFeature& App::pdfs() { return features().pdfs; }
PcapFeature& App::captures() { return features().captures; }
TableFeature& App::tables() { return features().tables; }
InstanceFeature& App::instances() { return features().instances; }
ShareFeature& App::sharing() { return features().sharing; }
RemoteFeature& App::remote() { return features().remote; }
SerialFeature& App::serial_mon() { return features().serial_mon; }
FirmwareFeature& App::firmware() { return features().firmware; }
FlashFeature& App::flashing() { return features().flashing; }
HwScriptsFeature& App::hw_scripts() { return features().hw_scripts; }
RttFeature& App::rtt() { return features().rtt; }
EmbFeature& App::embedded() { return features().embedded; }
ImagesFeature& App::images() { return features().pictures; }
QueuesFeature& App::queue_models() { return features().queue_models; }
DiagramRunFeature& App::diagram_runs() { return features().diagram_runs; }
SysCanvasFeature& App::sys_canvas() { return features().sys_canvas; }
AxiComposeFeature& App::axi_compose() { return features().axi_compose; }
DiagramViewFeature& App::diagram_tabs() { return features().diagram_tabs; }
MarkdownFeature& App::markdown() { return features().md_preview; }
LeaderFeature& App::leader() { return features().command_menu; }
PluginsFeature& App::plugins() { return features().plugin_ui; }
StudioFeature& App::studio() {
    static_assert(int{kFindFolder} == int{StudioFeature::kBoxFolder} && int{kFindAll} == int{StudioFeature::kBoxAll});
    static_assert(int{kRightOutline} == int{StudioFeature::kRightOutline} && int{kRightHistory} == int{StudioFeature::kRightHistory} &&
                  int{kRightMessages} == int{StudioFeature::kRightMessages});
    return features().frame;
}
const PluginsFeature& App::plugins() const { return const_cast<App*>(this)->features().plugin_ui; }
LspFeature& App::lsp() {
    static_assert(int{kFxCompletion} == int{LspFeature::kFxCompletion} && int{kFxDoc} == int{LspFeature::kFxDoc} && int{kFxHover} == int{LspFeature::kFxHover} &&
                  int{kFxSignature} == int{LspFeature::kFxSignature});
    return features().language;
}
DesktopFeature& App::desktop() {
    static_assert(int{kFindOpen} == int{DesktopFeature::kOpen} && int{kFindSave} == int{DesktopFeature::kSave} && int{kFindFolder} == int{DesktopFeature::kFolder});
    return features().desktop;
}

App::RemoteGone::~RemoteGone() {
    if (app->features_) app->features_->remote.gone();
}
DiredFeature& App::dired() { return features().dired; }
RefactorFeature& App::refactors() { return features().refactors; }
DebugFeature& App::debug() { return features().debugging; }
const DebugFeature& App::debug() const { return const_cast<App*>(this)->features().debugging; }
Debugger& App::dbg() const { return const_cast<App*>(this)->features().debugging.dbg(); }

TermsFeature& App::terms() { return features().terminals; }
FindFeature& App::finding() {
    static_assert(int{kFindText} == int{FindBox::kFindText} && int{kFindFile} == int{FindBox::kFindFile} && int{kFindAll} == int{FindBox::kFindAll});
    static_assert(int{kToggleRegex} == int{FindBox::kToggleRegex} && int{kToggleKeepCase} == int{FindBox::kToggleKeepCase} && int{kToggleVendor} == int{FindBox::kToggleVendor} && int{kToggleSel} == int{FindBox::kToggleSel});
    static_assert(int{kScopeAll} == int{FindBox::kScopeAll} && int{kScopeOpen} == int{FindBox::kScopeOpen} && int{kScopeFolder} == int{FindBox::kScopeFolder});
    return features().finder;
}

SnippetsFeature& App::snippets() { return features().snippet_runs; }
VimFeature& App::modal() { return features().modal_keys; }

App::TermsGone::~TermsGone() {
    if (app->features_) app->features_->terminals.gone();
}
App::DebugGone::~DebugGone() {
    if (app->features_) app->features_->debugging.gone();
}
HistoryFeature& App::history() { return features().local_history; }
DocsFeature& App::docs() { return features().docs_tab; }
DocSearchFeature& App::doc_search() { return features().doc_searches; }
DiagFeature& App::diag() { return features().self_diag; }

App::ViewsGone::~ViewsGone() {
    if (app->features_) app->features_->pdfs.gone();
    if (app->features_) app->features_->tables.gone();
    if (app->features_) app->features_->pictures.gone();  // (last: the others' tabs may show its pictures)
}

bool App::motion_reduced() const {
    return cfg_.reduce_motion == "on" || (cfg_.reduce_motion == "system" && features_ && features_->desktop.system_motion() == 1);
}

bool App::feature_busy(std::string_view which) const {
    if (!features_) return false;
    if (which == "ppk2") return features_->ppk2.busy();
    if (which == "pictures") return features_->pictures.busy();
    if (which == "diagrams") return features_->diagram_tabs.busy();
    if (which == "markdown") return features_->md_preview.busy();
    if (which == "saving as root") return features_->desktop.sudo_busy();
    if (which == "captures") return features_->captures.busy();
    if (which == "architecture") return features_->arch.busy();
    if (which == "refactors") return features_->refactor_steps.busy();
    if (which == "packets") return features_->packets.busy();
    if (which == "can") return features_->can_bus.busy();
    if (which == "scpi") return features_->scpi.busy() || features_->oscilloscope.busy() || features_->rails.busy();
    if (which == "devices") return features_->device_list.busy();
    if (which == "board farm") return features_->board_farm.busy();
    if (which == "debug bundle") return features_->debug_bundles.busy();
    if (which == "hardware for scripts") return features_->hw_scripts.busy();
    if (which == "ble") return features_->ble.busy();
    if (which == "flash wear") return features_->flash_wear.busy();
    if (which == "crash dumps in flash") return features_->flash_dump.busy();
    if (which == "device updates") return features_->device_updates.busy();
    if (which == "capture") return features_->frame_capture.busy();
    if (which == "block RAM") return features_->bram.busy();
    if (which == "fwimage") return features_->fwimage.busy();
    if (which == "probes") return features_->probe_picker.busy();
    if (which == "markup") return features_->docset_pages.markup_busy();
    if (which == "simulations") return features_->sim_runs.busy();
    if (which == "json") return features_->json_trees.busy();
    if (which == "messages") return features_->messages.busy();
    if (which == "containers") return features_->container_tabs.busy();
    if (which == "binary") return features_->binary.busy();
    if (which == "audio") return features_->audio.busy();
    if (which == "shaders") return features_->shaders.busy();
    if (which == "graphics") return features_->graphics.busy();
    if (which == "heap") return features_->heap_map.busy();
    if (which == "kanban") return features_->kanban.busy();
    if (which == "fpga use") return features_->fpga_use.busy();
    if (which == "power activity") return features_->power_activity.busy();
    if (which == "floorplan") return features_->floorplan.busy();
    if (which == "ASIC flow") return features_->asic_flow.busy();
    if (which == "netlist") return features_->netlist.busy();
    if (which == "fpga") return features_->fpga_runs.busy();
    if (which == "hexdiff") return features_->hexdiffs.busy();
    if (which == "tcl") return features_->tcl.busy();
    if (which == "design there") return features_->hdl.hdl_far_busy() || features_->hdl.hdl_index_coming();
    if (which == "hdl nets") return features_->hdl.hdl_net_busy();
    if (which == "python") return features_->python.busy();
    if (which == "machine") return features_->machine.busy();
    if (which == "crash report") return features_->own_crashes.busy();
    if (which == "diskuse") return features_->disk_use.busy();
    if (which == "profile") return features_->profiling.prof_busy();
    if (which == "pdfs") return features_->pdfs.busy();
    if (which == "tables") return features_->tables.busy();
    if (which == "remote") return features_->remote.busy();
    if (which == "remote listing") return features_->remote.listing_busy();
    if (which == "dired") return features_->dired.busy();
    if (which == "refactor") return features_->refactors.busy();
    if (which == "signatures") return features_->signatures.busy();
    if (which == "documentation") return features_->doc_searches.busy();
    if (which == "man page") return features_->docs_tab.busy();
    if (which == "devdocs") return features_->dev_docs.busy() || features_->docset_pages.searching();
    if (which == "dialogs") return features_->desktop.dialogs_busy();
    if (which == "serial ports") return features_->serial_mon.busy();
    if (which == "firmware") return features_->firmware.busy();
    if (which == "flash") return features_->flashing.busy();
    if (which == "git due") return features_->git.due();
    return false;
}

std::vector<const char*> App::features_busy() const {
    std::vector<const char*> out;
    if (!features_) return out;
    if (features_->kicad.busy() || features_->kicad_probe.busy()) out.push_back("kicad");
    if (features_->cxx_layouts.busy()) out.push_back("C++ layouts");
    if (features_->data_layouts.busy()) out.push_back("data layouts");
    if (features_->devicetree.busy()) out.push_back("devicetree");
    if (features_->pipelines.busy()) out.push_back("a pipeline");
    if (features_->rule_checks.busy()) out.push_back("rule checks");
    if (features_->host_logic.busy()) out.push_back("logic run here");
    if (features_->sim_compare.busy()) out.push_back("a simulator compared with the board");
    if (features_->compiler_defs.busy()) out.push_back("compiler definitions");
    if (features_->mutation.busy()) out.push_back("mutation results");
    if (features_->step_check.busy()) out.push_back("results compared step by step");
    if (features_->array_cmp.busy()) out.push_back("runs in each number format");
    if (plugins().script_plots_busy()) out.push_back("plots in panels");
    return out;
}

}  // namespace blit
