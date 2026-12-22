#include "apptestchecks.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>

#include "bufferaccess.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "layoutaccess.hpp"
#include "look.hpp"
#include "panelhost.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

namespace {
constexpr u64 kSourceMost = 8u << 20, kShownMost = 8u << 20;  // (a test's file, an output shown)
}

const std::vector<CheckFailure>& TestChecks::of(const TestCase& t) const {
    static const std::vector<CheckFailure> none;
    const auto at = all_.find(key(t));
    return at == all_.end() ? none : at->second;
}

void TestChecks::read(std::vector<TestCase> failed, std::function<void()> then) {
    if (failed.empty()) return then();
    const bool remote = is_remote(failed[0].source);
    ++reading_;
    auto work = [this, failed = std::move(failed), then = std::move(then)](std::stop_token stop) -> std::function<void()> {
        std::vector<std::pair<std::string, std::vector<CheckFailure>>> found;
        for (const TestCase& t : failed) {
            if (stop.stop_requested()) return [] {};
            std::string source;
            fs_read(t.source, &source, kSourceMost);
            std::vector<CheckFailure> of = t.adapter->suite->checks(t, source);
            for (CheckFailure& c : of) {
                if (c.path.empty()) c.path = t.source;
                std::string host, there;
                if (split_remote(t.source, &host, &there) && c.path.starts_with('/')) c.path = remote_path(host, c.path);
            }
            found.emplace_back(key(t), std::move(of));
        }
        return [this, found = std::move(found), then]() mutable {
            --reading_;
            for (auto& [k, of] : found) all_[k] = std::move(of);
            then();
        };
    };
    if (!remote || !tasks_.remote_errand(work)) tasks_.job(std::move(work));
}

void TestChecks::show(const TestCase& t, bool next) {
    const std::vector<CheckFailure>& of = this->of(t);
    if (of.empty()) return;
    size_t which = 0;
    if (next && page_ && key(shown_) == key(t) && panels_.tab_open(page_)) {
        which = (which_ + 1) % of.size();
    } else if (!next) {
        const u32 line = static_cast<u32>(docs_.front_cursor_line() + 1);
        auto away = [&](const CheckFailure& c) { return c.path != t.source ? ~0u : c.line > line ? c.line - line : line - c.line; };
        for (size_t i = 1; i < of.size(); ++i)
            if (away(of[i]) < away(of[which])) which = i;
    }
    shown_ = t;
    which_ = which;
    const CheckFailure& c = of[which];
    // The test's file at the check's line, here; the page in the other split.
    if (c.line) docs_.open_at(c.path, c.line - 1, 0);
    layout_.in_other_split([this] { panels_.view_open(&page_, "Failed check"); });
    fill();
    if (!c.partial || asking_) return;
    const std::string again = t.adapter->suite->again(t, c);
    if (again.empty()) return;
    // The whole of what it looked in, made again.
    asking_ = true;
    std::string host, there;
    const std::string dir = t.home.empty() ? t.dir : t.home;
    split_remote(dir, &host, &there);
    const std::string cmd = project_env_exports(project_env(t.dir).vars) + "cd " + sh_word(host.empty() ? dir : there) + " && { " + again + "\n} | head -c " + std::to_string(kShownMost);
    tasks_.host_run(host, {"sh", "-c", cmd}, host.empty() ? dir : std::string(), [this, t, c](int, const std::string& out, const std::string&) {
        asking_ = false;
        const auto at = all_.find(key(t));
        if (at == all_.end()) return;
        const auto same = std::ranges::find_if(at->second, [&](const CheckFailure& x) { return x.line == c.line && x.path == c.path && x.check == c.check && x.expected == c.expected; });
        if (same == at->second.end()) return;  // (another run's by now)
        t.adapter->suite->fill(t, out, &*same);
        if (key(shown_) == key(t)) fill();
    });
}

void TestChecks::fill() {
    const std::vector<CheckFailure>& of = this->of(shown_);
    Doc* d = page_ ? docs_.find_doc(page_) : nullptr;
    if (!d || which_ >= of.size()) return;
    const CheckFailure& c = of[which_];
    CheckPage p = check_page(shown_.name, c, which_, of.size());
    d->title = "Check: " + shown_.name;
    d->no_numbers = true;
    const u32 at = p.at;
    panels_.view_fill(d->id, std::move(p.text), std::move(p.off), std::move(p.style), at, 0);
    d->style_bits[5] = kInkAdded << kCellInkShift;
    d->style_bits[6] = kInkDiagnostic << kCellInkShift;
    status_.redraw();
}

}  // namespace blit
