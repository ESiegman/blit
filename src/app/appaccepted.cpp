// The findings a project accepts (accepted.hpp) as a page and as every
// checker adds to them:
//   - "Show the accepted findings": a table of them all, blit's own entries
//     and the marks other tools read, each with its reason and whether it
//     still matches anything; Enter goes to where it is written;
//   - "Move the older waiver files into one": .blit/rule-waivers.txt,
//     cdc-waivers.txt and messages.txt taken over into .blit/accepted.txt;
//   - a finding accepted: the reason asked for, the line shown, and where it
//     is kept chosen.
#include "appaccepted.hpp"

#include <algorithm>

#include "acceptedmarks.hpp"
#include "apprulecheck.hpp"
#include "fsio.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "rowtable.hpp"
#include "strutil.hpp"

namespace blit {

void accepted_ask(Status& status, const std::string& question, std::function<void(const std::string&, const std::string&)> then, AskKeep keep,
                  std::function<std::string(const std::string&)> refused) {
    status.ask(question, "", [then = std::move(then), refused = std::move(refused)](const std::string& said) -> std::string {
        std::string until, why;
        const std::string reason = accepted_reason(said, &until, &why);
        if (reason.empty()) return "Not waived: " + why;
        if (std::string not_this = refused ? refused(reason) : std::string(); !not_this.empty()) return not_this;
        then(reason, until);
        return {};
    }, keep);
    status.find_ask_footer("The reason is kept with it. \"... until 2027-06-30\" ends it after that day");
}

void accepted_ask_until(Status& status, const std::string& until, std::function<void(const std::string&)> then) {
    const auto take = [then = std::move(then)](const std::string& said) -> std::string {
        const std::string day(str_trim(said));
        if (!accepted_day(day)) return "Not accepted: an end date is written 2027-06-30";
        if (day < accepted_today()) return "Not accepted: " + day + " is past";
        then(day);
        return {};
    };
    if (!until.empty()) {
        if (const std::string why = take(until); !why.empty()) status.notify(why, 1);
        return;
    }
    status.ask("Until which day?", accepted_in_days(90), take);
    status.find_ask_footer("After that day it is listed again");
}

void accepted_keep(Status& status, const std::string& root, const Accepted& a, u64 now, std::function<void(const std::string&)> then) {
    const std::string mine = accepted_mine(root);
    const std::string count = now == 0 ? "" : now == 1 ? ": 1 finding now" : ": " + std::to_string(now) + " findings now";
    std::vector<std::string> where = {"For the project, in .blit/accepted.txt" + count};
    if (!mine.empty()) where.push_back("For me alone, on this machine" + count);
    status.choose("Accept it for whom?", where, [&status, root, mine, a, then = std::move(then)](int i) {
        if (i != 0 && i != 1) return;
        const std::string file = i == 0 ? root + kAcceptedFile : mine;
        std::string had, err;
        // (One that is there and can't be read is not written over.)
        if (!fs_read(file, &had, 4u << 20) && fs_kind(file) != 0) return status.notify("Not waived: " + file + " cannot be read", 1);
        const std::string text = accepted_added(had, a, &err);
        if (text.empty()) return status.notify("Not waived: " + err, 1);
        if (!fs_mkdirs(parent_of(file), &err) || !fs_write(file, text, &err)) return status.notify("Could not write " + file + ": " + err, 1);
        then(i == 0 ? ".blit/accepted.txt" : "for you alone");
    });
    status.find_ask_footer("Adds: " + accepted_line(a));
}

void accepted_tell(PanelHost& panels) {
    AcceptedLooks& looks = accepted_looks();
    std::vector<BuildProblem> found;
    for (const std::string& root : looks.roots())
        for (BuildProblem& p : looks.problems(root, is_remote(root) ? AcceptedStore{{}, {}, accepted_today()} : accepted_load(root))) found.push_back(std::move(p));
    if (found.empty() && !looks.set) return;
    panels.problems(&looks.set, "Accepted findings", std::move(found));
}

// ---------------------------------------------------------------- the page

namespace {

std::string words_of(const Accepted& a, const std::string& root) {
    const auto lines = [&] { return a.first == a.last ? ":" + std::to_string(a.first) : ":" + std::to_string(a.first) + "-" + std::to_string(a.last); };
    switch (a.kind) {
        case Accepted::kCrossing: return a.what + " \xE2\x86\x92 " + a.where;
        case Accepted::kReset: return a.what + " in " + a.where;
        case Accepted::kMessage: return a.words.empty() ? "anywhere" : "with \"" + a.words + "\"";
        case Accepted::kSecret: return a.where + " (" + a.words.substr(0, 8) + "\xE2\x80\xA6)";
        default: break;
    }
    if (a.beside) return short_path(a.where, &root) + ":" + std::to_string(a.line);
    return (a.where.empty() ? std::string("anywhere") : a.where) + (a.first ? lines() : "") + (a.words.empty() ? "" : " with \"" + a.words + "\"");
}

std::string rule_of(const Accepted& a) {
    switch (a.kind) {
        case Accepted::kCrossing: return "crossing";
        case Accepted::kReset: return "reset";
        default: return a.what.empty() || a.what == "*" ? "every one" : a.what;
    }
}

// Whether it still matches, in the words of the Matches column.
std::string state_of(const Accepted& a, const AcceptedUse& u, const std::string& today) {
    if (accepted_ended(a, today)) return "Ended";
    if (u.count == 0) return "Nothing";
    if (u.count > 0) return std::to_string(u.count) + (u.count == 1 ? " finding" : " findings");
    // (No run tells: the comments their tools go by and say nothing of.)
    const bool told = a.kind <= Accepted::kAdvisory || (a.kind == Accepted::kVerilator && !a.beside) || a.kind == Accepted::kCppcheck;
    return told ? "Not checked" : "Unknown";
}

}  // namespace

// The folders whose entries the checks go by: the one open and the build's.
std::vector<std::string> RuleCheckFeature::accepted_roots() {
    std::vector<std::string> out;
    if (const std::string* open = workspace_.open_folder(); open && !open->empty() && !is_remote(*open)) out.push_back(*open);
    if (const std::string root = workspace_.work_root(); !root.empty() && !is_remote(root) && std::ranges::find(out, root) == out.end()) out.push_back(root);
    if (out.empty()) status_.notify("The accepted findings are a project's on this machine: open its folder", 1);
    return out;
}

void RuleCheckFeature::accepted_page() {
    const std::vector<std::string> roots = accepted_roots();
    if (roots.empty()) return;
    JobFacts facts;
    facts.name = "Reading the accepted findings";
    tasks_.job(std::move(facts), [this, roots](std::stop_token stop) -> std::function<void()> {
        std::vector<std::vector<Accepted>> marks;
        bool all = true;
        for (const std::string& root : roots) {
            bool whole = true;
            marks.push_back(accepted_marks_under(root, stop, &whole));
            all = all && whole;
            // (The build's folder inside the one open: its marks are the other's too.)
            if (&root != &roots.front()) std::erase_if(marks.back(), [&](const Accepted& a) { return a.file.starts_with(roots.front() + "/"); });
        }
        if (stop.stop_requested()) return {};
        return [this, roots, marks = std::move(marks), all]() mutable {
            AcceptedLooks& looks = accepted_looks();
            struct Place {
                std::string file;
                u32 line;
            };
            auto places = std::make_shared<std::vector<Place>>();
            TableRows t;
            t.title = "Accepted findings";
            t.columns = {{"Checker"}, {"Rule"}, {"Where"}, {"Reason"}, {"Matches"}, {"Until"}, {"Kept in"}};
            size_t bare = 0, idle = 0;
            // (The repository's, where neither folder is its own: what is kept there is of its secrets and packages.)
            std::vector<std::string> all_roots = roots;
            if (const std::string git = workspace_.git_root(); !git.empty() && !is_remote(git) && std::ranges::none_of(roots, [&](const std::string& r) { return accepted_same_root(r, git); })) all_roots.push_back(git);
            for (size_t i = 0; i < all_roots.size(); ++i) {
                const std::string& root = all_roots[i];
                if (i < roots.size()) looks.every_mark(root, std::move(marks[i]));
                const AcceptedStore store = accepted_load(root);
                std::vector<Accepted> list = store.list;
                for (Accepted& a : looks.marks(root)) list.push_back(std::move(a));
                for (const Accepted& a : list) {
                    const std::string state = state_of(a, looks.use(root, a), store.today);
                    bare += a.reason.empty(), idle += state == "Nothing" || state == "Ended";
                    t.rows.push_back({places->size(), {accepted_checker(a), rule_of(a), words_of(a, root), a.reason, state, a.until,
                                                       (a.mine ? std::string("for you alone") : short_path(a.file, &root)) + ":" + std::to_string(a.line)}});
                    places->push_back({a.file, a.line});
                }
            }
            accepted_tell(panels_);
            if (t.rows.empty()) return status_.notify("No finding is accepted in this project: no waiver, hidden message or suppression");
            const size_t n = t.rows.size();
            t.enter = [this, places](u64 id, u32, const std::vector<std::string>&) {
                if (id < places->size()) (void)docs_.open_place((*places)[id].file, (*places)[id].line, 1);
            };
            panels_.table_show_rows(std::move(t));
            status_.notify(std::to_string(n) + (n == 1 ? " accepted finding" : " accepted findings") + (bare ? ", " + std::to_string(bare) + " with no reason" : "") +
                               (idle ? ", " + std::to_string(idle) + (idle == 1 ? " that matches nothing or has ended" : " that match nothing or have ended") : "") +
                               (all ? "" : "; the project has more sources than were read"),
                           idle || !all ? 1 : 0);
        };
    });
}

// "Move the older waiver files into one": asked first, as the older files go.
void RuleCheckFeature::accepted_move_older() {
    for (const std::string& root : accepted_roots()) {
        std::string store, err;
        if (!fs_read(root + kAcceptedFile, &store, 4u << 20) && fs_kind(root + kAcceptedFile) != 0) return status_.notify(root + kAcceptedFile + " cannot be read", 1);
        if (accepted_read(store, AcceptedForm::kAll).newer) return status_.notify("A later blit wrote .blit/accepted.txt: move them with that one", 1);
        struct Left {
            std::string file, text;
        };
        std::vector<Left> left;
        size_t moved = 0, stay = 0;
        std::string names;
        for (const AcceptedOlder& o : kAcceptedOlder) {
            std::string text;
            if (!fs_read(root + o.file, &text, 4u << 20)) continue;
            AcceptedMove m = accepted_move(store, text, o.form);
            stay += m.stay;
            if (!m.moved) continue;
            store = std::move(m.store), moved += m.moved;
            names += (names.empty() ? "" : ", ") + std::string(o.file).substr(1);
            left.push_back({root + o.file, std::move(m.left)});
        }
        const std::string stays = stay == 0 ? "" : std::to_string(stay) + (stay == 1 ? " line stays where it is: it has no reason, or is no entry." : " lines stay where they are: they have no reason, or are no entries.");
        if (!moved) {
            status_.notify(stay ? "Nothing to move: " + stays : "No older waiver file here has an entry", stay ? 1 : 0);
            continue;
        }
        if (!status_.confirm("Move " + std::to_string(moved) + (moved == 1 ? " entry" : " entries") + " into .blit/accepted.txt?\n\nFrom " + names +
                                 ". A file with nothing left in it is removed. A blit before this one does not read .blit/accepted.txt." + (stays.empty() ? "" : "\n\n" + stays),
                             "Move"))
            return;
        // (The new file first: stopped between the two, an entry is in both, which changes nothing.)
        if (!fs_write(root + kAcceptedFile, store, &err)) return status_.notify("Could not write " + root + kAcceptedFile + ": " + err, 1);
        for (const Left& l : left) {
            if (l.text.empty()) fs_forget(l.file);
            else if (!fs_write(l.file, l.text, &err)) return status_.notify("Could not write " + l.file + ": " + err + ". Its entries are in .blit/accepted.txt too", 1);
        }
        session_.reload_changed();
        accepted_looks().changed(root);
        accepted_tell(panels_);
        status_.notify(std::to_string(moved) + (moved == 1 ? " entry" : " entries") + " moved to .blit/accepted.txt" + (stay ? "; " + stays : ""), stay ? 1 : 0);
    }
}

}  // namespace blit
