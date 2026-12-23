#include "apptestgolden.hpp"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <set>

#include "bufferaccess.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "panelhost.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "sessionaccess.hpp"
#include "shell.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

std::string shown_name(const std::string& path, const std::string* root);  // (applsp.cpp)

namespace {

constexpr u64 kFileMost = 64u << 20;
constexpr const char* kKeys = "y: accept   n: reject   Y N: all of them   u: undo\n] [: next, previous   Enter: go there   r: run the tests again";

// (A file is only ever added to those shown once: the first way it was found.)
void add_file(std::vector<GoldenFile>* files, GoldenFile f) {
    if (!f.changes.empty() && std::ranges::find(*files, f.path, &GoldenFile::path) == files->end()) files->push_back(std::move(f));
}

bool remove_file(const std::string& path, std::string* why) {
    std::string host, there, out;
    if (split_remote(path, &host, &there)) {
        if (fs_run(parent_of(path), "rm -f " + sh_word(there) + " && echo gone", &out) && out.starts_with("gone")) return true;
        return *why = "could not be deleted", false;
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return !ec || (*why = ec.message(), false);
}

}  // namespace

void TestGolden::look(const std::string& root, const std::string& help, bool code, std::function<void(GoldenTrial)> then) {
    ++reading_;
    const GoldenWords said = golden_words(workspace_.config().test_golden_update);
    auto work = [this, root, help, code, said, then = std::move(then)](std::stop_token stop) -> std::function<void()> {
        GoldenTrial t;
        t.root = root;
        std::string out;
        fs_run(root, golden_received_sh(), &out, 60'000, stop);
        std::set<std::string> seen;
        for (size_t at = 0; at < out.size() && !stop.stop_requested();) {
            const size_t nl = std::min(out.find('\n', at), out.size());
            const std::string rel = out.substr(at, nl - at);
            at = nl + 1;
            if (!rel.starts_with("./")) continue;
            const std::string received = root + rel.substr(1);
            int fresh = -1;
            const std::vector<std::string> names = golden_expected_of(received, &fresh);
            std::string expected, before, after;
            bool there = false;
            for (const std::string& n : names)
                if (n != received && fs_kind(n) == 1) {
                    expected = n, there = true;
                    break;
                }
            if (!there && fresh >= 0) expected = names[static_cast<size_t>(fresh)];
            if (expected.empty() || !seen.insert(expected).second || !fs_read(received, &after, kFileMost) || (there && !fs_read(expected, &before, kFileMost))) continue;
            after = golden_received_text(received, std::move(after));
            add_file(&t.found, golden_file(expected, received, there ? &before : nullptr, &after));
        }
        // How the tests are told to write them: as test.golden_update says,
        // else as pytest's options and the project's own code do.
        t.env = said.env, t.pytest = t.program = said.args;
        if (!help.empty() && said.args.empty() && !stop.stop_requested()) {
            out.clear();
            fs_run(root, help, &out, 60'000, stop);
            t.pytest = golden_options(out);
        }
        if (code && said.empty() && !stop.stop_requested()) {
            out.clear();
            fs_run(root, golden_variables_sh(), &out, 60'000, stop);
            for (const std::string& v : golden_variables(out)) t.env.push_back(v + "=1");
        }
        return [this, t = std::move(t), then]() mutable {
            --reading_;
            then(std::move(t));
        };
    };
    if (!is_remote(root) || !tasks_.remote_errand(work)) tasks_.job(std::move(work));
}

void TestGolden::took(const GoldenTrial& trial) {
    ++reading_;
    auto work = [this, trial](std::stop_token stop) -> std::function<void()> {
        std::vector<GoldenFile> files = trial.found;
        std::string changes, done;
        const bool whole = fs_read(trial.work + "/done", &done);
        fs_read(trial.work + "/changes", &changes, kFileMost);
        for (const GoldenTouched& c : golden_touched(changes)) {
            if (stop.stop_requested()) break;
            std::string before, after;
            if ((c.how != 'A' && !fs_read(trial.work + "/old/" + c.path, &before, kFileMost)) || (c.how != 'D' && !fs_read(trial.work + "/new/" + c.path, &after, kFileMost))) continue;
            add_file(&files, golden_file(trial.root + "/" + c.path, {}, c.how == 'A' ? nullptr : &before, c.how == 'D' ? nullptr : &after));
        }
        std::string host, there, out;
        const bool remote = split_remote(trial.work, &host, &there);
        // (One that did not end as it should: what it kept stays, as the files may not be back.)
        if (whole) fs_run(trial.root, "rm -rf " + sh_word(remote ? there : trial.work), &out);
        return [this, files = std::move(files), whole, kept = trial.work]() mutable {
            --reading_;
            session_.reload_changed();
            if (!whole) status_.notify("The run that was to write the expected files did not start, or was killed: its output says why. Anything it kept is in " + kept, 1);
            if (!files.empty()) show(std::move(files));
            else if (whole) status_.notify("The tests wrote every expected file as it is: what failed is something else");
            status_.redraw();
        };
    };
    if (!is_remote(trial.root) || !tasks_.remote_errand(work)) tasks_.job(std::move(work));
}

void TestGolden::show(std::vector<GoldenFile> files) {
    files_ = std::move(files);
    std::ranges::stable_sort(files_, {}, &GoldenFile::path);
    done_.clear();
    Doc* d = panels_.view_open(&page_, "Expected files");
    d->read_only = true;
    d->no_numbers = true;
    d->style_bits[1] = kInkAdded << kCellInkShift;
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    lay(0);
    lay(next_asked(0));
    size_t asked = 0;
    for (const GoldenFile& f : files_) asked += f.changes.size();
    status_.notify(std::to_string(asked) + (asked == 1 ? " change" : " changes") + " to look over in " + std::to_string(files_.size()) + (files_.size() == 1 ? " expected file" : " expected files"));
    if (workspace_.config().modal) docs_.vim_attach();
    status_.redraw();
}

// The first row at or after `row` of a change still asked about, else the
// first one of all (-1: none is).
i64 TestGolden::next_asked(size_t row) const {
    i64 first = -1;
    for (size_t r = 0; r < rows_.size(); ++r) {
        const GoldenRow& x = rows_[r];
        if (x.change < 0 || files_[static_cast<size_t>(x.file)].changes[static_cast<size_t>(x.change)].state != GoldenChange::kAsked) continue;
        if (r && rows_[r - 1].file == x.file && rows_[r - 1].change == x.change) continue;  // (its first row)
        if (first < 0) first = static_cast<i64>(r);
        if (r >= row) return static_cast<i64>(r);
    }
    return first;
}

// The tab's text made again, the cursor on `line` (-1: where it is).
void TestGolden::lay(i64 line) {
    const std::string* root = workspace_.open_folder();
    GoldenPage p = golden_page(files_, kKeys, [root](const std::string& path) { return shown_name(path, root); });
    rows_ = std::move(p.rows);
    buttons_ = std::move(p.buttons);
    panels_.view_fill(page_, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
}

bool TestGolden::here(bool say) {
    if (page_ && docs_.front_id() == page_) return true;
    if (say) status_.notify("No changed expected files in front: Review the changed expected files opens them");
    return false;
}

void TestGolden::decide(i32 file, i32 change, bool accept) {
    if (reading_) return;
    std::vector<Step> steps;
    for (size_t i = 0; i < files_.size(); ++i) {
        const GoldenFile& f = files_[i];
        if (file >= 0 && i != static_cast<size_t>(file)) continue;
        GoldenFile next = f;
        bool any = false;
        for (size_t c = 0; c < next.changes.size(); ++c) {
            if (change >= 0 && c != static_cast<size_t>(change)) continue;
            // (One already decided: only when it is asked for by itself.)
            GoldenChange& x = next.changes[c];
            const GoldenChange::State to = accept ? GoldenChange::kAccepted : GoldenChange::kRejected;
            if (x.state == to || (x.state != GoldenChange::kAsked && change < 0)) continue;
            x.state = to;
            any = true;
        }
        if (!any) continue;
        Step s;
        s.file = i, s.path = f.path, s.received = f.received;
        s.was = golden_text(f, &s.was_there);
        s.now = golden_text(next, &s.there);
        s.changes = std::move(next.changes);
        s.take = !f.received.empty() && golden_asked(f) && std::ranges::none_of(s.changes, [](const GoldenChange& c) { return c.state == GoldenChange::kAsked; });
        steps.push_back(std::move(s));
    }
    if (steps.empty()) return status_.notify(file < 0 ? "Every change is looked over" : "That is so already");
    make(std::move(steps), false);
}

void TestGolden::undo() {
    if (reading_) return;
    if (done_.empty()) return status_.notify("Nothing to undo here");
    std::vector<Step> steps;
    for (const Was& w : done_.back()) {
        GoldenFile next = files_[w.file];
        next.changes = w.changes;
        Step s;
        s.file = w.file, s.path = next.path, s.received = next.received;
        s.was = golden_text(files_[w.file], &s.was_there);
        s.now = golden_text(next, &s.there);
        s.changes = w.changes;
        s.give = w.gone, s.received_text = w.received;
        steps.push_back(std::move(s));
    }
    make(std::move(steps), true);
}

// The files written, each if it is still as this tab left it: here at
// once, another machine's on an errand there.
void TestGolden::make(std::vector<Step> steps, bool undoing) {
    for (Step& s : steps)
        if (const Doc* d = session_.edit_doc(s.path); d && d->ed.modified()) s.why = "has changes not saved";
    auto shared = std::make_shared<std::vector<Step>>(std::move(steps));
    auto work = [this, shared, undoing](std::stop_token) -> std::function<void()> {
        for (Step& s : *shared) {
            if (!s.why.empty()) continue;
            std::string now, why;
            const bool there = fs_kind(s.path) == 1;
            if (there != s.was_there || (there && (!fs_read(s.path, &now, kFileMost) || now != s.was))) {
                s.why = "changed since";
                continue;
            }
            if (s.there && (!there || s.now != s.was)) {
                if (!fs_mkdirs(parent_of(s.path), &why) || !fs_write(s.path, s.now, &why)) s.why = why;
            } else if (!s.there && there) {
                (void)remove_file(s.path, &s.why);
            }
            if (!s.why.empty()) continue;
            if (s.take) s.take = fs_read(s.received, &s.received_text, kFileMost) && remove_file(s.received, &why);
            if (s.give && !fs_write(s.received, s.received_text, &why)) s.why = why;
        }
        return [this, shared, undoing] {
            std::vector<Was> was;
            std::string cannot;
            i32 last = -1;
            for (Step& s : *shared) {
                if (!s.why.empty()) {
                    cannot += (cannot.empty() ? "" : ", ") + s.path.substr(s.path.rfind('/') + 1) + " (" + s.why + ")";
                    continue;
                }
                GoldenFile& f = files_[s.file];
                was.push_back({s.file, std::exchange(f.changes, std::move(s.changes)), std::move(s.received_text), s.take});
                last = static_cast<i32>(s.file);
            }
            if (undoing && (!was.empty() || cannot.empty())) done_.pop_back();
            else if (!undoing && !was.empty()) done_.push_back(std::move(was));
            const size_t row = static_cast<size_t>(std::max<i64>(0, panels_.tab_cursor_line(page_)));
            const GoldenRow at = row < rows_.size() ? rows_[row] : GoldenRow{};
            lay(-1);
            // (To the next change to look over: from the one decided.)
            size_t from = 0;
            for (size_t r = 0; r < rows_.size() && !undoing; ++r)
                if (rows_[r].file == (at.file >= 0 ? at.file : last) && (at.change < 0 || rows_[r].change == at.change)) {
                    from = r;
                    break;
                }
            const i64 next = next_asked(from);
            lay(next < 0 ? 0 : next);
            session_.reload_changed();
            panels_.panel_refresh();
            size_t asked = 0, accepted = 0, rejected = 0;
            for (const GoldenFile& f : files_)
                for (const GoldenChange& c : f.changes) (c.state == GoldenChange::kAsked ? asked : c.state == GoldenChange::kAccepted ? accepted : rejected) += 1;
            if (!cannot.empty()) status_.notify("Not written: " + cannot + (cannot.find("changed since") == std::string::npos ? "" : ". Review them again"), 1);
            else if (undoing) status_.notify("Undone");
            else if (!asked) status_.notify("Every change looked over: " + std::to_string(accepted) + " accepted, " + std::to_string(rejected) + " rejected. r runs the tests again");
            status_.redraw();
        };
    };
    if (is_remote((*shared)[0].path)) {
        ++reading_;
        auto far = [this, work](std::stop_token stop) -> std::function<void()> {
            return [this, then = work(stop)] {
                --reading_;
                then();
            };
        };
        if (tasks_.remote_errand(far)) return;
        --reading_;
    }
    work({})();
}

void TestGolden::decide_here(bool accept) {
    if (!here(true)) return;
    const i64 line = panels_.tab_cursor_line(page_);
    if (line < 0 || static_cast<size_t>(line) >= rows_.size() || rows_[static_cast<size_t>(line)].file < 0) return status_.notify("No change on this line");
    decide(rows_[static_cast<size_t>(line)].file, rows_[static_cast<size_t>(line)].change, accept);
}

bool TestGolden::click(u64 off) {
    if (!here(false)) return false;
    Doc* d = docs_.front_doc();
    const u64 row = d->ed.buf.line_of(std::min(off, d->ed.buf.size())), col = off - d->ed.buf.line_start(row);
    for (const GoldenButton& b : buttons_)
        if (b.row == row && col >= b.from && col < b.to) {
            d->ed.move_to(off, false);
            decide(b.file, b.change, b.accept);
            return true;
        }
    return false;
}

bool TestGolden::key(const SDL_KeyboardEvent& k) {
    if (!here(false) || !panels_.view_keys() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const i64 line = std::max<i64>(0, panels_.tab_cursor_line(page_));
    const GoldenRow at = static_cast<size_t>(line) < rows_.size() ? rows_[static_cast<size_t>(line)] : GoldenRow{};
    if (k.key == SDLK_Y || k.key == SDLK_N) {
        if (shift) decide(-1, -1, k.key == SDLK_Y);
        else decide_here(k.key == SDLK_Y);
    } else if (shift) {
        return false;
    } else if (k.key == SDLK_U) {
        undo();
    } else if (k.key == SDLK_R) {
        if (again) again();
    } else if (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) {
        // (A change's first row: the next, or the one before.)
        const bool on = k.key == SDLK_RIGHTBRACKET;
        auto starts = [&](i64 r) {
            const GoldenRow& x = rows_[static_cast<size_t>(r)];
            return x.change >= 0 && (rows_[static_cast<size_t>(r - 1)].file != x.file || rows_[static_cast<size_t>(r - 1)].change != x.change);
        };
        i64 to = line + (on ? 1 : -1);
        while (to > 0 && to < static_cast<i64>(rows_.size()) && !starts(to)) to += on ? 1 : -1;
        if (to <= 0 || to >= static_cast<i64>(rows_.size())) {
            status_.notify(on ? "The last change" : "The first change");
        } else {
            Doc* d = docs_.front_doc();
            d->ed.move_to(d->ed.buf.line_start(static_cast<u64>(to)), false);
            docs_.cursor_shown();
        }
    } else if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
        if (at.file < 0) return false;
        const GoldenFile& f = files_[static_cast<size_t>(at.file)];
        bool there = false;
        (void)golden_text(f, &there);
        const u32 to = at.line != ~0u ? at.line : f.changes.front().line;
        if (there) docs_.go_to(f.path, to + 1, 1);
        else if (!f.received.empty() && golden_asked(f)) docs_.go_to(f.received, to + 1, 1);
        else status_.notify("The file is not there yet");
    } else {
        return false;
    }
    panels_.key_taken();
    status_.redraw();
    return true;
}

// For the tests: the tab's lines, " | " between them.
std::string TestGolden::dump() {
    tasks_.settle_until([&] { return idle(); }, 60'000);
    if (!page_ || !panels_.tab_open(page_)) return "no expected files shown";
    std::string text = panels_.tab_text(page_), out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        out += (out.empty() ? "" : " | ") + text.substr(at, nl - at);
        at = nl + 1;
    }
    return out;
}

}  // namespace blit
