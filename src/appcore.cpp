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
#include "buildscan.hpp"

namespace blit {

struct App::Lent final : AppCore {
    App& app;
    explicit Lent(App& a) : app(a) {}

    void notify(const std::string& text, int level) override { app.notify(text, level); }
    void unnotify(const std::string& text) override { app.unnotify(text); }
    std::string work_root() override { return app.fs_root(); }
    std::string build_root() override { return app.build_root(); }
    void when_built(std::function<void()> then) override { app.build_when_ready(std::move(then)); }
    const BuildTask* run_config() override { return app.run_config(); }
    std::string front_path() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return d && !d->ed.path.empty() ? full_path(d->ed.path) : std::string();
    }
    bool front_save() override {
        const Doc* d = app.pane_ ? app.pane_->doc : nullptr;
        return !d || !d->ed.modified() || app.save();
    }
    void run_command(const std::string& dir, const std::string& cmd, const std::string& title, std::function<void(int)> ended) override {
        const u64 term = app.build_command(dir, cmd, title);
        if (ended) app.ended_then_[term] = std::move(ended);
    }
    void host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) override {
        app.host_run(host, std::move(argv), std::move(cwd), std::move(done));
    }
    void open_page(const std::string& title, std::string markdown) override { app.docs_open(title, std::move(markdown)); }
    void open_waves(const std::string& path) override { app.wave_open(path); }
    void open_picture(const std::string& path) override { app.image_open(path); }
    void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen) override {
        app.find_choose_item(prompt, std::move(items), std::move(chosen));
    }
    void problems(u64* set, const std::string& title, std::vector<BuildProblem> found) override {
        if (!*set) *set = app.next_doc_id_++;
        app.build_crashes(*set, title, std::move(found));
    }
    void watch_live(const std::vector<std::string>& exprs) override { app.debug_live_add_many(exprs); }
    MainQueue& main_queue() override { return app.main_; }
};

struct App::Features {
    Lent core;
    UlpFeature ulp{core};
    SpiceFeature spice{core};
    WokwiFeature wokwi{core};
    MutationFeature mutation{core};
    KicadFeature kicad{core};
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

std::vector<const char*> App::features_busy() const {
    std::vector<const char*> out;
    if (!features_) return out;
    if (features_->kicad.busy()) out.push_back("kicad");
    if (features_->mutation.busy()) out.push_back("mutation results");
    return out;
}

}  // namespace blit
