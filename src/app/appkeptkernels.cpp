// The kernels that go on without blit: a file opened has its own back
// (tick, found); "Show the kernels kept running" lists every one, here and
// on the machines connected to: those no window has, which Enter opens the
// file of and joins, and which end by themselves once they have been idle
// for notebook.keep_idle hours; those open here; and those another blit has.
#include "appkeptkernels.hpp"

#include <algorithm>
#include <map>
#include <utility>

#include "appnotebook.hpp"
#include "appnoterun.hpp"
#include "cellcost.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "keptlist.hpp"
#include "kernel.hpp"
#include "notebook.hpp"
#include "notemd.hpp"
#include "paths.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr u64 kScriptMost = 4u << 20;  // (a larger file is not looked at for "# %%" cells)

// The machine a file is on ("ssh://host", "": here), and its path there.
std::string machine_of(const std::string& path, std::string* there) {
    std::string host;
    *there = path;
    if (!split_remote(path, &host, there)) return {};
    return path.substr(0, path.size() - there->size());
}

std::string how(const KernelKept& k) {
    std::string s;
    if (k.ended) s = "ended with code " + std::to_string(k.status);
    else if (k.busy) s = "running a cell" + (k.waiting ? ", " + std::to_string(k.waiting) + " to come" : std::string());
    else s = "idle for " + for_text(k.quiet_s);
    if (k.memory) s += ", " + size_text(k.memory);
    if (!k.joined && !k.busy && k.idle_s) s += (k.ended ? ", listed for " : ", ends in ") + for_text(k.idle_s > k.quiet_s ? k.idle_s - k.quiet_s : 0) + (k.ended ? " more" : "");
    return s;
}

std::string language_of(const KernelKept& k) {
    const std::string jupyter = k.label("jupyter");
    return k.label("lang") + (jupyter.empty() ? "" : jupyter == "server" ? ", on a Jupyter server" : ", Jupyter's " + jupyter);
}

}  // namespace

struct KeptKernelsFeature::Row {
    KernelKept k;
    std::string machine;  // "ssh://host" ("": here)
    std::string path() const { return machine + k.label("path"); }
};

struct KeptKernelsFeature::Ui {
    u64 tab = 0;
    std::vector<Row> rows, coming;    // (those shown; those the machines asked have said so far)
    std::vector<std::string> failed;  // the machines that could not be asked, and why
    std::vector<size_t> lines;        // each line's row (SIZE_MAX: none)
    size_t asking = 0, ending = 0;    // (how many machines have not answered, and kernels told to end have not)
    bool again = false, asked = false;
};

KeptKernelsFeature::Ui& KeptKernelsFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

bool KeptKernelsFeature::settled() const { return (!ui_ || (!ui_->asking && !ui_->ending)) && notebooks_.keeping.looking.empty(); }

// ---------------------------------------------------------------- a file opened

// Each file opened since that may have a kernel (a notebook, a script of
// "# %%" cells, a Markdown file): whether one goes on for it is asked, on
// its machine. Its cells wait till that is known.
void KeptKernelsFeature::tick() {
    if (!notebooks_.keeping.on) return;
    std::map<std::string, std::vector<u64>> asked;  // (by their machine)
    for (const Doc* d : docs_.open_docs()) {
        if (seen_.contains(d->id) || d->loading || d->ed.path.empty()) continue;
        seen_.insert(d->id);
        const bool notebook = d->nb != nullptr, own = d->has_own_text();
        if (!notebook && (!own || d->read_only)) continue;
        const std::string lang = docs_.doc_language(*d);
        const bool script = lang == "python" && d->ed.buf.size() <= kScriptMost && d->ed.buf.text(0, d->ed.buf.size()).find("# %%") != std::string::npos;
        if (!notebook && !script && lang != "markdown" && !note_file(d->ed.path)) continue;
        std::string there;
        asked[machine_of(full_path(d->ed.path), &there)].push_back(d->id);
    }
    for (auto& [machine, files] : asked) {
        notebooks_.keeping.looking.insert(files.begin(), files.end());
        auto work = [this, machine, files](std::stop_token) -> std::function<void()> {
            std::vector<KernelKept> all;
            std::string why;
            (void)Kernel::kept(machine.empty() ? machine : machine + "/", &all, &why);  // (not to be asked: a kernel starts, as with none there)
            return [this, files, all = std::move(all)] { found(files, all); };
        };
        if (machine.empty()) tasks_.job(std::move(work));
        else if (!tasks_.remote_errand(std::move(work))) found(files, {});
    }
}

void KeptKernelsFeature::found(const std::vector<u64>& files, const std::vector<KernelKept>& all) {
    for (const u64 id : files) {
        notebooks_.keeping.looking.erase(id);
        Doc* const d = docs_.find_doc(id);
        if (!d) continue;
        std::string there;
        machine_of(full_path(d->ed.path), &there);
        const bool note = !d->nb && docs_.doc_language(*d) != "python";
        for (const KernelKept& k : all) {
            if (k.joined || k.label("path") != there || (k.label("kind") == "note") != note) continue;
            if (note) notes_.rejoin(*d, k);
            else notebooks_.rejoin(*d, k);
        }
        if (note) notes_.looked_for(*d);
        else notebooks_.looked_for(*d);
    }
    status_.redraw();
}

void KeptKernelsFeature::stay() {
    for (const Doc* d : docs_.open_docs()) notebooks_.leave(*d), notes_.leave(d->id);
}

// ---------------------------------------------------------------- the list

void KeptKernelsFeature::open() {
    panels_.view_open(&ui().tab, "Kept kernels");
    fill();
    look();
}

std::vector<std::string> KeptKernelsFeature::hosts() const {
    std::vector<std::string> all = {{}};
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->state() == Remote::kReady && !r->tree()) all.push_back(remote_path(r->host(), "/"));
    return all;
}

void KeptKernelsFeature::look() {
    Ui& u = ui();
    if (u.asking) {
        u.again = true;
        return;
    }
    u.coming.clear(), u.failed.clear();
    const std::vector<std::string> all = hosts();
    u.asking = all.size();
    for (const std::string& host : all) {
        auto work = [this, host](std::stop_token) -> std::function<void()> {
            std::vector<KernelKept> kernels;
            std::string why;
            if (Kernel::kept(host, &kernels, &why)) why.clear();
            return [this, host, kernels = std::move(kernels), why]() {
                Ui& ui = *ui_;
                std::string there;
                for (const KernelKept& k : kernels) ui.coming.push_back({k, host.empty() ? host : host.substr(0, host.size() - 1)});
                if (!why.empty()) ui.failed.push_back(why);
                if (--ui.asking) return;
                ui.asked = true;
                ui.rows = std::move(ui.coming);
                std::ranges::stable_sort(ui.rows, {}, &Row::machine);
                fill();
                if (std::exchange(ui.again, false)) look();
            };
        };
        if (host.empty()) tasks_.job(std::move(work));
        else if (!tasks_.remote_errand(std::move(work))) --u.asking;
    }
}

// The tab here that has a kernel's file open (0: none).
u64 KeptKernelsFeature::tab_of(const KernelKept& k, const std::string& machine) const {
    const std::string path = machine + k.label("path");
    for (const Doc* d : docs_.open_docs())
        if (!d->ed.path.empty() && full_path(d->ed.path) == path) return d->id;
    return 0;
}

void KeptKernelsFeature::fill() {
    Ui& u = ui();
    const Doc* const d = docs_.find_doc(u.tab);
    if (!d) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    u.lines.clear();
    auto line = [&](const std::string& t, u8 st, size_t row = SIZE_MAX) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += t + "\n";
        u.lines.push_back(row);
    };
    const auto file = [](const Row& r) { return one_line(r.machine.empty() ? tilde_path(r.path()) : r.path()); };
    size_t names = 0, langs = 0;  // (a column each, as wide as the widest)
    for (const Row& r : u.rows) names = std::max(names, std::min<size_t>(columns_of(file(r)), 64)), langs = std::max(langs, columns_of(language_of(r.k)));
    const auto pad = [](std::string s, size_t to) { return s + std::string(to + 2 - std::min(to, columns_of(s)), ' '); };
    auto group = [&](const char* head, auto&& in, const char* none) {
        bool any = false;
        for (size_t i = 0; i < u.rows.size(); ++i) {
            const Row& r = u.rows[i];
            if (!in(r)) continue;
            if (!any) line(head, 3);
            any = true;
            line("  " + pad(file(r), names) + pad(one_line(language_of(r.k)), langs) + how(r.k), 0, i);
        }
        if (!any && *none) line(head, 3), line(none, 4);
        if (any || *none) line("", 0);
    };
    const auto here = [&](const Row& r) { return r.k.joined && tab_of(r.k, r.machine); };
    group("Not open in any window", [](const Row& r) { return !r.k.joined; }, u.asked ? "  none" : "  looking\xE2\x80\xA6");
    group("Open in this window", here, "");
    group("Open in another blit", [&](const Row& r) { return r.k.joined && !here(r); }, "");
    for (const std::string& why : u.failed) line(why, 4);
    line("Enter: open its file, with the kernel   Delete: end it   r: look again", 4);
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), -1, 0);
}

void KeptKernelsFeature::go(const Row& r) {
    if (r.k.joined && !tab_of(r.k, r.machine)) return status_.notify("Another blit has that kernel: its window has it");
    // (Open already, with no kernel of its own: looked for again.)
    if (const u64 tab = tab_of(r.k, r.machine)) seen_.erase(tab);
    docs_.open_file(r.path(), true);
}

bool KeptKernelsFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    Ui& u = *ui_;
    const u64 at = docs_.front_cursor_line();
    const size_t row = at < u.lines.size() ? u.lines[at] : SIZE_MAX;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (row != SIZE_MAX) go(Row(u.rows[row]));
            return true;
        case SDLK_DELETE:
        case SDLK_BACKSPACE: {
            if (row == SIZE_MAX) return true;
            const Row r = u.rows[row];
            const std::string name = r.path().substr(r.path().rfind('/') + 1);
            if (r.k.busy && !status_.confirm("The kernel of \"" + name + "\" is running a cell. End it?", "End it", "Cancel", false)) return true;
            ++u.ending;
            tasks_.job([this, r](std::stop_token) -> std::function<void()> {
                const bool ended = Kernel::end_kept(r.machine.empty() ? r.machine : r.machine + "/", r.k.id);
                return [this, ended] {
                    --ui_->ending;
                    if (!ended) status_.notify("It had ended already");
                    look();
                };
            });
            std::erase_if(u.rows, [&](const Row& o) { return o.k.id == r.k.id && o.machine == r.machine; });
            fill();
            return true;
        }
        case SDLK_R:
            look();
            panels_.key_taken();
            return true;
        default: return false;
    }
}

// Blit has started: kernels here still at work (or ended since) for files
// that are not open are said, once.
void KeptKernelsFeature::started() {
    if (!notebooks_.keeping.on) return;
    tasks_.job([this](std::stop_token) -> std::function<void()> {
        std::vector<KernelKept> all = kernel_kept_list();
        std::erase_if(all, [](const KernelKept& k) { return k.joined || !(k.busy || k.waiting || k.ended); });
        if (all.empty()) return {};
        return [this, all]() mutable {
            std::erase_if(all, [&](const KernelKept& k) { return tab_of(k, {}) != 0; });
            if (all.empty()) return;
            const std::string path = all[0].label("path"), name = one_line(path.substr(path.rfind('/') + 1));
            const std::string text = all.size() > 1 ? std::to_string(all.size()) + " kernels left running have no window"
                                     : all[0].ended ? "The kernel of " + name + ", left running, has ended"
                                                    : "The kernel of " + name + " is still running cells, and has no window";
            status_.notify_act(text, 0, "Show the kernels kept running", [this] { open(); });
        };
    });
}

}  // namespace blit
