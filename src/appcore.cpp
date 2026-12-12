// What App lends the features that are classes of their own (appcore.hpp):
// App::Lent, the AppCore over the App, and the features themselves, made
// together the first time one is asked for.
#include "app.hpp"
#include "appcore.hpp"
#include "appkicad.hpp"
#include "appmutation.hpp"
#include "appspice.hpp"
#include "appulp.hpp"
#include "appwokwi.hpp"
#include "appirqshare.hpp"
#include "appsecrets.hpp"
#include "appusbdesc.hpp"
#include "apphdlpkg.hpp"
#include "appmisra.hpp"
#include "apppyasync.hpp"
#include "apptodos.hpp"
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
#include "buildscan.hpp"

namespace blit {

struct App::Lent final : AppCore {
    App& app;
    explicit Lent(App& a) : app(a) {}

    void notify(const std::string& text, int level) override { app.notify(text, level); }
    void unnotify(const std::string& text) override { app.unnotify(text); }
    std::string work_root() override { return app.fs_root(); }
    std::string build_root() override { return app.build_root(); }
    const std::string* open_folder() override { return app.panel_root(); }
    std::string git_root() override { return app.git_root(); }
    std::string default_workdir() override { return app.default_workdir(); }
    void when_built(std::function<void()> then) override { app.build_when_ready(std::move(then)); }
    const BuildTask* run_config() override { return app.run_config(); }
    const BuildTask* board_config() override { return app.board_config(); }
    std::string front_path() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return d && !d->ed.path.empty() ? full_path(d->ed.path) : std::string();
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
    bool open_file(const std::string& path) override { return app.open_path(path.c_str()); }
    void open_report(const std::string& path) override {
        app.reload_changed();
        if (!app.open_path(path.c_str())) return;
        if (app.pane_->doc) app.pane_->doc->read_only = true;
        app.md_open();
    }
    void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int)> ended) override {
        const u64 term = app.build_command(dir, cmd, title);
        if (ended && term) app.ended_then_[term] = std::move(ended);
    }
    void python_send(std::string code) override { app.py_send(std::move(code)); }
    void matlab_command(const std::string& line, bool shown, std::function<void(int)> ended) override { app.matlab_command(line, shown, std::move(ended)); }
    void restart_servers() override { app.lsp_restart(); }
    void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) override {
        app.host_run(host, std::move(argv), std::move(cwd), std::move(done));
    }
    void open_page(const std::string& title, std::string markdown) override { app.docs_open(title, std::move(markdown)); }
    void open_waves(const std::string& path) override { app.wave_open(path); }
    void open_trace(const std::string& path) override { app.trace_open(path); }
    void open_table(const std::string& name, TableMaker make, std::function<void(const std::string&)> enter) override {
        app.table_open_source(name, std::move(make), std::move(enter));
    }
    void retitle_front(const std::string& title) override {
        if (!app.pane_ || !app.pane_->doc) return;
        app.pane_->doc->title = title;
        app.dirty_ = true;
    }
    void open_picture(const std::string& path) override { app.image_open(path); }
    void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen) override {
        app.find_choose_item(prompt, std::move(items), std::move(chosen));
    }
    void ask(const std::string& prompt, const std::string& typed, std::function<void(const std::string&)> answered) override {
        app.find_choose(App::kFindInput, prompt, typed, std::move(answered));
    }
    void ask_file(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) override {
        app.find_choose(App::kFindOpen, prompt, start, std::move(picked));
    }
    void ask_folder(const std::string& prompt, const std::string& start, std::function<void(const std::string&)> picked) override {
        app.find_choose(App::kFindFolder, prompt, start, std::move(picked));
    }
    void quickfix(std::string title, std::vector<ResultHit> hits) override {
        app.qf_set(std::move(title), std::move(hits));
        app.qf_open();
    }
    void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) override {
        if (!*set) *set = app.next_doc_id_++;
        app.build_crashes(*set, title, std::move(found));
    }
    void watch_live(const std::vector<std::string>& exprs) override { app.debug_live_add_many(exprs); }
    void job(std::function<std::function<void()>(std::stop_token)> work) override {
        app.cpp_job([work = std::move(work)](std::stop_token stop) -> std::function<void(App&)> {
            std::function<void()> then = work(stop);
            if (!then) return {};
            return [then = std::move(then)](App&) { then(); };
        });
    }
    MainQueue& main_queue() override { return app.main_; }
};

struct App::Features {
    Lent core;
    UlpFeature ulp{core};
    SpiceFeature spice{core};
    WokwiFeature wokwi{core};
    MutationFeature mutation{core};
    KicadFeature kicad{core};
    PyConsoleFeature py_vars{core};
    SlxFeature slx{core};
    CythonFeature cython{core};
    VulnsFeature vulns{core};
    ArrayCmpFeature array_cmp{core};
    PgoFeature pgo{core};
    HlsFeature hls{core};
    GhActionsFeature gh_actions{core};
    TrustZoneFeature trustzone{core};
    CxxModulesFeature cxx_modules{core};
    TodosFeature todos{core};
    PyAsyncFeature pyasync{core};
    MisraFeature misra{core};
    HdlPkgFeature hdl_pkg{core};
    UsbDescFeature usb_desc{core};
    SecretsFeature secrets{core};
    IrqShareFeature irq_share{core};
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
MutationFeature& App::mutation() { return features().mutation; }
KicadFeature& App::kicad() { return features().kicad; }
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
TodosFeature& App::todos() { return features().todos; }
PyAsyncFeature& App::pyasync() { return features().pyasync; }
MisraFeature& App::misra() { return features().misra; }
HdlPkgFeature& App::hdl_pkg() { return features().hdl_pkg; }
UsbDescFeature& App::usb_desc() { return features().usb_desc; }
SecretsFeature& App::secrets() { return features().secrets; }
IrqShareFeature& App::irq_share() { return features().irq_share; }

std::vector<const char*> App::features_busy() const {
    std::vector<const char*> out;
    if (!features_) return out;
    if (features_->kicad.busy()) out.push_back("kicad");
    if (features_->mutation.busy()) out.push_back("mutation results");
    return out;
}

}  // namespace blit
