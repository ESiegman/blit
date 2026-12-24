// The Recent Runs feed (appruns.hpp): runs kept as they end, listed in the
// side panel's Runs tab, opened, and "what changed" from commit to commit.
#include "appruns.hpp"

#include <SDL3/SDL.h>
#include <sys/stat.h>

#include <algorithm>
#include <ctime>

#include "blitstate.hpp"
#include "buildkeep.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "statedb.hpp"

namespace blit {

namespace {

constexpr size_t kListed = 300;  // the runs the tab lists at most
constexpr const char* kKinds[] = {"", "build", "flash", "sim", "bench", "test", "run"};

std::string took_text(double s) {
    char b[32];
    if (s < 60) std::snprintf(b, sizeof b, "%.1f s", s);
    else if (s < 3600) std::snprintf(b, sizeof b, "%d m %02d s", static_cast<int>(s) / 60, static_cast<int>(s) % 60);
    else std::snprintf(b, sizeof b, "%d h %02d m", static_cast<int>(s) / 3600, static_cast<int>(s) / 60 % 60);
    return b;
}

std::string ago_text(i64 when) {
    const i64 d = std::max<i64>(0, static_cast<i64>(std::time(nullptr)) - when);
    if (d < 60) return std::to_string(d) + " s ago";
    if (d < 3600) return std::to_string(d / 60) + " m ago";
    if (d < 86400) return std::to_string(d / 3600) + " h ago";
    return std::to_string(d / 86400) + " d ago";
}

std::string when_text(i64 t) {
    char b[32];
    const std::time_t tt = t;
    std::tm tm{};
    ::localtime_r(&tt, &tm);
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

const char* mark_of(const FeedRun& r) { return r.stopped ? "\xE2\x96\xA0" : r.status == 0 ? "\xE2\x9C\x93" : "\xE2\x9C\x97"; }

}  // namespace

RunsFeature::RunsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, FrameAccess& frame)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), frame_(frame), runs_(std::make_shared<std::vector<FeedRun>>()) {}

RunsFeature::~RunsFeature() = default;

// The project the feed is of: the folder open, else where builds run.
std::string RunsFeature::root() {
    if (const std::string* top = workspace_.open_folder()) return *top;
    return workspace_.build_root();
}

void RunsFeature::over(const BuildRunOver& o) {
    if (o.dir.empty() || is_remote(o.dir)) return;  // (kept on this machine only: a project's state.db is)
    const std::string proj = feed_root(o.dir, workspace_.open_folder());
    FeedRun r;
    r.kind = feed_kind(o.kind, o.name, o.cmd);
    r.name = o.name.empty() ? o.cmd.substr(0, 80) : o.name;
    r.cmd = o.cmd, r.dir = o.dir, r.status = o.status, r.stopped = o.stopped, r.errors = o.errors, r.warnings = o.warnings, r.seconds = o.seconds, r.log = o.log;
    r.ended = static_cast<i64>(std::time(nullptr));
    r.started = o.started_at > 0 ? o.started_at : r.ended - static_cast<i64>(o.seconds);
    // (A build that went well: the program it made, its size kept with its numbers.)
    std::string program;
    if (r.kind == "build" && o.status == 0 && !o.stopped) {
        program = build_.build_program();
        // (Firmware is none of this machine's programs: the one the run configuration names, the chosen one's or the only one's.)
        if (program.empty()) {
            const auto names_one = [](const BuildTask& t) { return t.config && t.matlab.empty() && t.python.empty() && !t.program.empty(); };
            const std::vector<BuildTask> tasks = build_.build_tasks();
            const BuildTask* c = build_.run_config();
            if (!c && std::ranges::count_if(tasks, names_one) == 1) c = &*std::ranges::find_if(tasks, names_one);
            if (c && names_one(*c)) program = c->program;
        }
    }
    const u64 doc = o.doc;
    ++pending_;
    tasks_.job([this, r = std::move(r), proj, program, doc](std::stop_token) mutable -> std::function<void()> {
        const GitHead h = git_head_read(proj);
        r.commit = h.commit, r.branch = h.branch;
        const std::shared_ptr<StateDb> db = project_state_db(proj);
        if (!db || !feed_add(*db, r)) return [this] { --pending_; };
        struct stat st{};
        if (!program.empty() && !is_remote(program) && ::stat(program.c_str(), &st) == 0 && S_ISREG(st.st_mode))
            (void)feed_metrics_add(*db, r.commit, r.branch, r.id, r.ended, {{"program size: " + program.substr(program.rfind('/') + 1), static_cast<double>(st.st_size), "B"}});
        db->trim();
        // (A build Ninja ran: how long each file took to compile, for "Find what makes the build slow".)
        if (r.kind == "build")
            for (const std::string& build : ninja_build_dirs(proj, r.started)) compile_times_keep(proj, build);
        const i64 id = r.id;
        return [this, id, doc, proj] {
            --pending_;
            std::erase_if(tabs_, [this](const auto& t) { return !docs_.find_doc(t.second); });  // (the tabs closed since)
            if (doc) tabs_[id] = doc;
            if (proj == root()) refresh();
        };
    });
}

void RunsFeature::refresh() {
    const std::string proj = root();
    if (proj.empty() || is_remote(proj)) {
        runs_ = std::make_shared<std::vector<FeedRun>>();
        listed_ = proj;
        ++gen_;
        return;
    }
    loading_ = true;
    ++pending_;
    tasks_.job([this, proj](std::stop_token) -> std::function<void()> {
        auto got = std::make_shared<std::vector<FeedRun>>();
        if (const std::shared_ptr<StateDb> db = project_state_db(proj)) *got = feed_recent(*db, kListed);
        return [this, got, proj] {
            --pending_;
            loading_ = false;
            runs_ = got;
            listed_ = proj;
            ++gen_;
            status_.redraw();
        };
    });
}

std::vector<size_t> RunsFeature::shown() {
    std::vector<size_t> out;
    for (size_t i = 0; i < runs_->size(); ++i)
        if (kind_.empty() || (*runs_)[i].kind == kind_) out.push_back(i);
    return out;
}

void RunsFeature::open(size_t i) {
    const std::vector<size_t> rows = shown();
    if (i >= rows.size()) return;
    const FeedRun& r = (*runs_)[rows[i]];
    // (Its tab, while it is open: the output as it is, its problems marked.)
    if (const auto it = tabs_.find(r.id); it != tabs_.end()) {
        if (const Doc* d = docs_.find_doc(it->second); d && d->term) return docs_.show_doc(it->second);
        tabs_.erase(it);
    }
    const std::string proj = listed_;
    const i64 id = r.id;
    ++pending_;
    tasks_.job([this, proj, id](std::stop_token) -> std::function<void()> {
        std::optional<FeedRun> got;
        if (const std::shared_ptr<StateDb> db = project_state_db(proj)) got = feed_get(*db, id);
        return [this, got = std::move(got)] {
            --pending_;
            if (!got) return status_.notify("That run is no longer kept");
            const FeedRun& k = *got;
            std::string head = k.kind + ": " + k.name + "\n$ " + k.cmd + "\nin " + k.dir + ", " + when_text(k.started) + ", " + took_text(k.seconds) + ", " + k.summary;
            if (!k.commit.empty()) head += "\nat " + k.commit.substr(0, 10) + (k.branch.empty() ? std::string() : " (" + k.branch + ")");
            head += "\n\n";
            const u32 body = static_cast<u32>(head.size());
            std::string text = head + (k.log.empty() ? std::string("(no output was kept)") : k.log);
            if (!panels_.view_open(&log_view_, "Run output")) return;
            panels_.view_fill(log_view_, std::move(text), {0, body}, {3, 0}, -1, 0);
        };
    });
}

void RunsFeature::digest(const std::string& base) {
    const std::string proj = root();
    if (proj.empty()) return status_.notify("What changed: open a project folder first");
    if (is_remote(proj)) return status_.notify("Runs are kept on this machine only");
    ++pending_;
    tasks_.job([this, proj, base](std::stop_token) -> std::function<void()> {
        const GitHead h = git_head_read(proj);
        const std::shared_ptr<StateDb> db = project_state_db(proj);
        if (!db) return [this] {
            --pending_;
            status_.notify("The project's state could not be opened", 1);
        };
        const std::string was = base.empty() ? feed_commit_before(feed_commits(*db), h.commit) : base;
        const FeedDigest d = feed_digest(h.commit, feed_metrics_of(*db, h.commit), feed_runs_of(*db, h.commit), was, was.empty() ? std::vector<FeedMetric>{} : feed_metrics_of(*db, was),
                                         was.empty() ? std::vector<FeedRun>{} : feed_runs_of(*db, was));
        std::string md = feed_digest_markdown(d);
        return [this, md = std::move(md)]() mutable {
            --pending_;
            panels_.open_page("What changed", std::move(md));
        };
    });
}

void RunsFeature::digest_pick() {
    const std::string proj = root();
    if (proj.empty() || is_remote(proj)) return status_.notify("What changed: open a project folder on this machine first");
    tasks_.job([this, proj](std::stop_token) -> std::function<void()> {
        std::vector<std::string> commits;
        std::vector<std::string> items;
        const std::string now = git_head_read(proj).commit;
        if (const std::shared_ptr<StateDb> db = project_state_db(proj)) {
            for (const std::string& c : feed_commits(*db)) {
                if (c == now) continue;
                const std::vector<FeedRun> runs = feed_runs_of(*db, c);
                std::string item = c.substr(0, 10);
                if (!runs.empty()) item += "  " + (runs.back().branch.empty() ? std::string() : runs.back().branch + ", ") + std::to_string(runs.size()) + (runs.size() == 1 ? " run, " : " runs, ") + ago_text(runs.back().ended);
                commits.push_back(c);
                items.push_back(item);
            }
        }
        return [this, commits = std::move(commits), items = std::move(items)]() mutable {
            if (commits.empty()) return status_.notify("No other commit has runs or numbers kept yet");
            status_.choose("What changed since which commit?", std::move(items), [this, commits](int i) {
                if (i >= 0 && static_cast<size_t>(i) < commits.size()) digest(commits[static_cast<size_t>(i)]);
            });
        };
    });
}

void RunsFeature::panel_draw(TextBox& box, bool focused) {
    Font& font = frame_.font();
    const u32 cols = box.cols, rows = box.rows;
    if (listed_ != root() && !loading_) refresh();
    const std::vector<size_t> list = shown();
    {
        const u32 c = put(box, font, 1, 0, kind_.empty() ? "Recent runs" : "Recent runs: " + kind_, ink::kHeading);
        if (c + 2 < cols) put(box, font, 1, c + 1, std::to_string(list.size()), ink::kMuted);
    }
    list_y_ = 2;
    body_ = rows > list_y_ + 1 ? rows - list_y_ - 1 : 0;
    if (list.empty()) {
        if (rows > 3)
            for (std::string& line : wrap_words(loading_ ? std::string("Reading\xE2\x80\xA6") : "No runs kept yet: builds, flashes, simulations, benchmarks and tests run from blit are listed here as they end.", cols))
                if (list_y_ < rows - 1) put(box, font, list_y_++, 0, line, ink::kMuted);
        list_y_ = 2;
    }
    if (sel_ >= list.size()) sel_ = list.empty() ? 0 : static_cast<u32>(list.size() - 1);
    if (sel_ < top_) top_ = sel_;
    if (body_ && sel_ >= top_ + body_) top_ = sel_ - body_ + 1;
    for (u32 r = 0; r < body_ && top_ + r < list.size(); ++r) {
        const FeedRun& f = (*runs_)[list[top_ + r]];
        const u32 y = list_y_ + r;
        put(box, font, y, 0, mark_of(f), f.stopped ? ink::kMuted : f.status == 0 ? ink::kAdded : ink::kError);
        put(box, font, y, 2, f.kind, ink::kMuted);
        // (On the right, as much as leaves the name 12 columns: how long, its commit, when.)
        constexpr u32 x = 9;  // (two columns after the longest kind: the UI typeface sets words one space apart as one run)
        const std::string took = took_text(f.seconds), ago = ago_text(f.ended), dot = " \xC2\xB7 ";
        std::string right = took + (f.commit.empty() ? std::string() : dot + f.commit.substr(0, 7)) + dot + ago;
        if (cols < x + 12 + width_of(right) + 2) right = took + dot + ago;
        if (cols < x + 12 + width_of(right) + 2) right = ago;
        if (cols < x + 12 + width_of(right) + 2) right.clear();
        const u32 rw = width_of(right);
        const u32 room = cols > x + rw + (rw ? 2 : 0) ? cols - x - rw - (rw ? 2 : 0) : 1;
        put(box, font, y, x, fit_text(f.name, room), f.status != 0 && !f.stopped ? ink::kError : ink::kText);
        if (rw) put(box, font, y, cols - rw, right, ink::kMuted);
        if (top_ + r == sel_) {
            if (focused) box.select_row(y);
            else
                for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
        }
    }
    static constexpr Hint kKeys[] = {{"Enter", "open"}, {"d", "what changed"}, {"D", "since\xE2\x80\xA6"}, {"k", "kind"}, {"r", "again"}};
    static constexpr Hint kFewer[] = {{"Enter", "open"}, {"d", "what changed"}};
    if (rows > 3 && hints_width(kKeys, font) <= cols) put_hints(box, font, rows - 1, 0, kKeys);
    else if (rows > 3 && hints_width(kFewer, font) <= cols) put_hints(box, font, rows - 1, 0, kFewer);
}

bool RunsFeature::panel_key(const SDL_KeyboardEvent& k) {
    if (k.mod & kPrimaryMod) return false;
    const u32 n = static_cast<u32>(shown().size());
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    switch (k.key) {
        case SDLK_UP: sel_ = n ? (sel_ + n - 1) % n : 0; break;
        case SDLK_DOWN: sel_ = n ? (sel_ + 1) % n : 0; break;
        case SDLK_PAGEUP: sel_ = sel_ > std::max(1u, body_) ? sel_ - std::max(1u, body_) : 0; break;
        case SDLK_PAGEDOWN: sel_ = n ? std::min(n - 1, sel_ + std::max(1u, body_)) : 0; break;
        case SDLK_HOME: sel_ = 0; break;
        case SDLK_END: sel_ = n ? n - 1 : 0; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: open(sel_); break;
        case SDLK_D:
            if (shift) digest_pick();
            else digest();
            break;
        case SDLK_K: {  // the kinds in turn: all, build, flash, sim, bench, test, run
            size_t at = 0;
            while (at < std::size(kKinds) && kind_ != kKinds[at]) ++at;
            kind_ = kKinds[(at + 1) % std::size(kKinds)];
            sel_ = top_ = 0;
            break;
        }
        case SDLK_R: refresh(); break;
        default: return false;
    }
    ++gen_;
    status_.redraw();
    return true;
}

void RunsFeature::panel_click(int row, int col, const SDL_MouseButtonEvent& b) {
    (void)col;
    if (b.button != SDL_BUTTON_LEFT || row < static_cast<int>(list_y_) || static_cast<u32>(row) - list_y_ >= body_) return;
    const u32 i = top_ + (static_cast<u32>(row) - list_y_);
    if (i >= shown().size()) return;
    sel_ = i;
    if (b.clicks >= 2) open(i);  // (twice: it opens)
    ++gen_;
    status_.redraw();
}

std::string RunsFeature::dump() {
    std::string out;
    for (size_t i : shown()) {
        const FeedRun& r = (*runs_)[i];
        out += (out.empty() ? "" : " | ") + r.kind + " " + r.name + " " + r.summary;
    }
    return out.empty() ? (loading_ ? std::string("reading") : std::string("none")) : out;
}

}  // namespace blit
