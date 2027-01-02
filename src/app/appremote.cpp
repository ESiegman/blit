// Files on other machines, in the editor (remote.hpp has the connections).
// Opening one makes its tab at once, read only and empty; a thread here
// waits for the connection, reads the file, and hands its bytes to the main
// thread, which fills the tab in. Saving one takes the text as it is (the
// pieces it is made of, which never change) and a thread of its own writes
// it there while typing goes on; the tab says "saving…" until it has been
// written. A folder there for the box that opens files is listed on a thread
// too. Nothing on the main thread waits for the network: the threads are
// RemoteFiles' (remotefiles.hpp); here, what they did put into the tabs,
// the box that waits for saves, and the connections followed.
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

#include <SDL3/SDL.h>

#include "appremote.hpp"
#include "doc.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "hops.hpp"
#include "fwtree.hpp"
#include "carry.hpp"
#include "git.hpp"
#include "gittree.hpp"
#include "mainqueue.hpp"
#include "mlx.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "treehost.hpp"
#include "remotefiles.hpp"
#include "scripthooks.hpp"
#include "secret.hpp"
#include "seqtrace.hpp"
#include "tabletabs.hpp"
#include "termtabs.hpp"
#include "wake.hpp"

namespace blit {

struct RemoteFeature::Ui {
    RemoteFiles files;
    std::map<std::string, Remote::State> seen;  // each connection as it was last time
    // What waits for saves under way, with the box that says so open: a tab
    // to close (doc), or quitting (asking again about what is not saved, or not).
    enum : u8 { kHoldNone, kHoldClose, kHoldQuit, kHoldQuitNow };
    u8 hold = kHoldNone;
    u64 hold_doc = 0;
    u64 unheld_doc = 0;  // "Close without waiting": its tab closes now (once)
    // A file or folder opened while its machine could not be reached: the
    // status bar names that machine (to connect again), and it is opened
    // once the connection is up.
    std::string unreached;
    // Saves that could not reach their machine (it was away, or went as the
    // file was written), by document: made again once it is back. The text
    // stays in its tab meanwhile, changed and not saved, to be typed into.
    std::set<u64> queued;
    // Those whose last save found its file there made read-only: to be asked
    // about (save_ask), once the box is free.
    std::set<u64> read_only;
    // Those of tabs closed since (Close without waiting): the saves
    // themselves, with their texts, one for each file.
    std::vector<RemoteFiles::Save> later;
    // The questions answered from the keychain since their machines last
    // connected ("ssh HOST PROMPT"): one asked again had a wrong answer kept.
    std::set<std::string> answered;
    // A program's question answered from the keychain, and when: asked again
    // within a few seconds (ssh asking once more), the answer was wrong.
    std::map<std::string, u64> program_answered;
    // The questions looked up in the keychain, by their numbers: true while
    // that is waited for, false once the person is to be asked.
    std::map<u64, bool> looks;
};

namespace {
// A program's question asked again this soon after the keychain answered it:
// what was kept was wrong.
constexpr u64 kAskedAgainNs = 15'000'000'000ull;
// How long the keychain may take before the person is asked as well.
constexpr int kKeychainWaitMs = 3000;
}  // namespace

namespace {

void wake() {
    post_wake(Wake::kRemote);
}

std::string name_of(const std::string& path) { return std::string(path_base(path)); }

// Why a file there was not read (Remote::read_file's status).
std::string unread_why(const RemoteFiles::Done& x) {
    const std::string name = tree_shown(x.path);
    switch (x.status) {
        case 1: return "there is no file " + name + " any more";
        case 2: return "not a file: " + name;
        case 3: return (tree_address(x.path) ? "too big to open: " : "too big to open from another machine: ") + name;
        case 5: return x.error;
        case 6: return "a folder is there now: " + name;
        default: return "cannot read " + name;
    }
}

}  // namespace

void RemoteFeature::start() {
#if defined(BLIT_NO_REMOTE)
    return;
#endif
    set_tree_maker([](const TreeAddress& a) -> std::shared_ptr<TreeHost> {
        if (a.scheme == "fw") return fw_tree(a.of);
        if (a.scheme != "git") return nullptr;
        return git_tree(a.of, a.rev, [repo = a.of](const std::vector<std::string>& args, std::string_view input, std::stop_token stop) { return git_ran(repo, args, input, stop); });
    });
    Remote::set_notify(wake);  // a connection is up, or has failed (or ssh has a question)
    Remote::set_askpass(program_path());  // (ssh's questions come here: see remote_asks)
    remote_ = std::make_shared<Ui>();
}

bool RemoteFeature::errand(RemoteErrand work) {
    if (!remote_) return false;
    const u64 id = running_jobs().work("work on another machine", {"remote"});
    remote_->files.errand([id, work = std::move(work)](std::stop_token stop) -> std::function<void()> {
        return [id, then = work(std::move(stop))] { running_jobs().work_over(id, then); };
    });
    return true;
}

// (As blit goes, before the documents: the threads that read and write their
// files there stopped, the connections closed for good.)
void RemoteFeature::gone() { remote_.reset(); }

void RemoteFeature::keep_working(bool keep) {
    if (remote_) remote_->files.keep_working(keep);
}

void RemoteFeature::load(const Doc& d, bool reload) {
    if (!remote_) return;
    if (reload && saving(d.id)) return;  // (being written there: what is there is what it is writing)
    remote_->files.load(d.id, d.ed.path, reload, d.disk_stamp, d.as_text);
}

// "Compare with disk" on a file there: read on the worker, and compared when it is here.
void RemoteFeature::compare(const Doc& d) {
    if (remote_) remote_->files.compare(d.id, d.ed.path);
}

void RemoteFeature::revert(const Doc& d) {
    if (remote_) remote_->files.compare(d.id, d.ed.path, true);
}

bool RemoteFeature::busy() const { return (remote_ && (remote_->files.busy() || std::ranges::any_of(remote_->looks, &std::pair<const u64, bool>::second))) || copies_.load() > 0; }

// ---------------------------------------------------------------- saving

// The text as it is now, written there on the saver's thread. A save of the
// same document still waiting its turn gives way to this one.
bool RemoteFeature::save(Doc& d, bool over, bool read_only) {
    if (!remote_) return false;
    RemoteFiles::Save s;
    // (What is written where it is not the text itself: in the encoding it was
    // read in; an App Designer app's or a live script's file, its text put
    // back into the one it was, which may change the tab's text.)
    const bool package = d.app || d.mlx_file || (!d.mlx && !d.nb && is_mlx_path(d.ed.path));
    if (package || (d.encoding && (!d.nb || python_.nb_script(d)))) {
        std::string bytes, err;
        if (!session_.text_to_save(d, &bytes, &err)) return session_.tell(2, err), false;
        s.bytes = std::make_shared<const std::string>(std::move(bytes));
    }
    s.doc = d.id;
    s.path = d.ed.path;
    s.point = d.ed.save_point();
    s.was = std::exchange(d.renamed_from, std::nullopt);
    s.over = over;
    s.force = read_only;
    remote_->read_only.erase(d.id);
    s.fresh = s.was && !over && std::exchange(d.save_fresh, false);
    s.known = over || s.was ? 0 : d.disk_stamp;  // (0 and not `keep`: a new file, there only once it is saved)
    s.stamp = s.was ? 0 : d.disk_stamp;
    if (d.nb && !python_.nb_script(d)) s.text = std::make_shared<const std::string>(notebooks_.nb_json(d));  // (a notebook: written as one)
    else d.ed.buf.snapshot(&s.pieces);
    s.revision = d.ed.revision();
    s.keep = over || s.was;  // (whatever is there, a Save as too: it has been asked about. The local history has what it is written over)
    remote_->files.save(std::move(s));
    session_.remote_news();  // (the status bar says "saving…")
    status_.redraw();
    return true;
}

bool RemoteFeature::saving(u64 doc) const { return remote_ && remote_->files.saving(doc); }

// Changed by nothing but saves under way: its text is the one the last of them is writing.
bool RemoteFeature::saving_all(const Doc& d) const { return remote_ && remote_->files.saving_all(d.id, d.ed.revision()); }

// A document's text is about to go (its tab closes, or it is read again):
// a save asked for is never lost (RemoteFiles::forget).
void RemoteFeature::forget(u64 doc) {
    if (!remote_) return;
    remote_->files.forget(doc);
    if (saving(doc) && unwritten_changed) unwritten_changed();
}

std::vector<RemoteFiles::Unwritten> RemoteFeature::unwritten(bool all) {
    if (!remote_) return {};
    std::vector<RemoteFiles::Unwritten> out = remote_->files.unwritten(all);
    for (const RemoteFiles::Save& s : remote_->later) out.push_back({s.id, s.doc, s.path, s.stamp, s.text});
    return out;
}

// Closing a tab, or quitting, while a save is under way waits for it: a box
// says so, and offers to go on without waiting (the save carries on, on its
// own copy of the text, for as long as blit runs). Esc, or any other box in
// its place, calls it off. True: it waits.
bool RemoteFeature::hold_close(const Doc& d) {
    if (!remote_) return false;
    Ui& u = *remote_;
    if (std::exchange(u.unheld_doc, 0) == d.id || !saving(d.id)) return false;
    hold_box(Ui::kHoldClose, d.id);
    return true;
}

bool RemoteFeature::closing(u64 doc) const { return remote_ && remote_->hold == Ui::kHoldClose && remote_->hold_doc == doc; }

// (asked: what is not saved has been saved, and once the saves are written
// whatever is still not saved is asked about again; else blit quits then.
// Either way all else there was to ask about has been: "Quit without
// waiting" quits.)
bool RemoteFeature::hold_quit(bool asked) {
    if (!remote_ || !remote_->files.saving_any()) return false;
    hold_box(asked ? Ui::kHoldQuit : Ui::kHoldQuitNow, 0);
    return true;
}

void RemoteFeature::hold_box(u8 what, u64 doc) {
    Ui& u = *remote_;
    // "Saving notes.txt on devbox…", or how many files.
    std::string names;
    size_t files = 0;
    for (const std::string& path : u.files.saving_paths(what == Ui::kHoldClose ? doc : 0)) {
        ++files;
        std::string host, there;
        split_remote(path, &host, &there);
        names = name_of(there) + " on " + hop_label(host);
    }
    const std::string prompt = (files > 1 ? "Saving " + std::to_string(files) + " files" : "Saving " + names) + "\xE2\x80\xA6";
    const bool closing = what == Ui::kHoldClose;
    status_.choose(prompt, {closing ? "Close without waiting" : "Quit without waiting"}, [this, what, doc](int) {
        Ui& v = *remote_;
        v.hold = Ui::kHoldNone;
        if (what == Ui::kHoldClose) {
            Pane* where = nullptr;
            size_t at = 0;
            if (!layout_.tab_find(doc, &where, &at)) return;
            const Doc* d = docs_.find_doc(doc);
            // Changed only by the save under way: it goes; else what was typed since is asked about.
            const bool force = saving_all(*d);
            v.unheld_doc = doc;
            layout_.tab_close_at(where, at, force);
            v.unheld_doc = 0;
        } else {
            session_.quit_now();
        }
    });
    u.hold = what;  // (once the box is open: see remote_asks)
    u.hold_doc = doc;
}

// Saves written (or not): the document is saved as it was when each was
// asked for (typing since leaves it changed), or the bottom line says why
// not; and what was waiting for them goes on.
void RemoteFeature::saved() {
    Ui& u = *remote_;
    std::vector<RemoteFiles::Saved> saved = u.files.take_saved();
    if (saved.empty()) return;
    session_.remote_news();
    status_.redraw();
    bool closed = false, stay = false;  // (one of a tab closed since; and quitting not to go on)
    for (RemoteFiles::Saved& x : saved) {
        Doc* d = docs_.find_doc(x.doc);
        const std::string failed = x.error.starts_with("cannot ") ? x.error : "cannot save " + name_of(x.path) + ": " + x.error;
        if (!d) {  // closed (it did not wait): its text is kept until it is written
            closed = true;
            if (x.ok) continue;
            stay = true;
            std::string host, there;
            split_remote(x.path, &host, &there);
            if (x.offline) {
                std::erase_if(u.later, [&](const RemoteFiles::Save& s) { return s.path == x.path; });
                RemoteFiles::Save s;
                s.id = x.id, s.doc = x.doc, s.path = x.path, s.text = std::move(x.text), s.bytes = std::move(x.bytes), s.point = x.point, s.known = x.known, s.stamp = x.stamp, s.keep = x.kept, s.fresh = x.fresh, s.force = x.force;
                u.later.push_back(std::move(s));
                status_.notify(host + " cannot be reached: " + name_of(x.path) + " is saved there once it is back (its text is kept meanwhile)", 1);
                continue;
            }
            status_.notify(x.gone ? name_of(x.path) + " was not saved: it is no longer on " + hop_label(host) + ". Its tab is opened again, with the text not saved"
                           : x.moved ? name_of(x.path) + " was not saved: it has changed on " + hop_label(host) + " since it was read. Its tab is opened again" : failed + ". Its tab is opened again, with the text not saved", 1);
            session_.unwritten_back(x.path, *x.text, x.gone ? 0 : x.stamp);  // (gone: put in its tab, a new file's now; nothing is there to hold it against)
            continue;
        }
        if (d->ed.path != x.path) {  // saved under another name since: its tab has the text, but that file does not
            if (!x.ok) status_.notify(x.gone ? name_of(x.path) + " was not saved: it is no longer there" : x.moved ? name_of(x.path) + " was not saved: it has changed there since it was read" : failed, 1);
            continue;
        }
        const bool locked = x.read_only && !x.was;
        if (x.moved || locked) {  // changed there since it was read, gone, or made read-only: whether to write it all the same is asked
            if (locked) u.read_only.insert(x.doc);
            else d->disk_stamp = x.modified, d->disk_moved = true, d->gone = x.gone;
            // (Closing it waited for this save: it waits for the answer now;
            // quitting with Save waited for it: it goes on once this is
            // answered. A box opened meanwhile is not taken from under the
            // typing.)
            const bool close = u.hold == Ui::kHoldClose && u.hold_doc == x.doc;
            if (close) u.hold = Ui::kHoldNone;
            session_.save_conflict(x.doc, close, !close && (u.hold == Ui::kHoldQuit || u.hold == Ui::kHoldQuitNow));
            continue;
        }
        if (!x.ok && u.hold == Ui::kHoldQuitNow) u.hold = Ui::kHoldQuit;  // (not saved after all: asked about before blit quits)
        if (!x.ok && x.offline && !x.was) {  // (its machine away: saved once it is back, the conflict looked for then)
            std::string host, there;
            split_remote(x.path, &host, &there);
            if (u.queued.insert(x.doc).second)
                status_.notify(host + " cannot be reached: " + name_of(x.path) + " is saved there once it is back (its changes stay here meanwhile)", 1);
            continue;
        }
        if (!x.ok) {
            // (Not permitted: saving as root there offered, but not over a box, nor as the tab closes or blit quits.)
            if (x.was || u.hold != Ui::kHoldNone || !session_.save_denied(*d, x.kept, x.error)) status_.notify(failed);
            if (x.was) session_.doc_named_back(*d, *x.was);  // (a Save as: the tab keeps the name it had, and its file)
            continue;
        }
        u.queued.erase(x.doc);
        d->ed.mark_saved_at(x.point);
        d->disk_stamp = x.modified;
        d->disk_moved = d->gone = false;
        if (x.kept) session_.history_saved_over(*d, std::move(x.there_was), x.text->size() <= RemoteFiles::kKeepMost ? *x.text : std::string());
        session_.doc_written(*d, x.path);  // (what a save here sets going: its server, git, the scripts, the run configurations)
    }
    if (closed && unwritten_changed) unwritten_changed();
    if (stay && (u.hold == Ui::kHoldQuit || u.hold == Ui::kHoldQuitNow)) {
        u.hold = Ui::kHoldNone;
        session_.quit_stays();
    }
    // What waited for them, once they are all written.
    const u8 hold = u.hold;
    const u64 doc = u.hold_doc;
    if (hold == Ui::kHoldNone || (hold == Ui::kHoldClose ? saving(doc) : u.files.saving_any())) return;
    u.hold = Ui::kHoldNone;
    session_.saves_done(hold != Ui::kHoldClose, hold == Ui::kHoldQuit, doc);  // (the box that said so closed)
}

// ---------------------------------------------------------------- listing

// A folder there, for the box that opens files: true with what is in it
// (nothing, if it could not be listed) once it has been listed; false while
// that is on its way, after which the box is told (find_listed) and asks again.
bool RemoteFeature::listing(const std::string& dir, std::vector<RemoteEntry>* out) { return remote_ && remote_->files.listing(dir, out); }

void RemoteFeature::browse(const std::string& address) {
    std::string top = address;
    while (top.ends_with('/')) top.pop_back();
    status_.notify("Reading " + tree_shown(top) + "\xE2\x80\xA6");
    const bool taken = errand([this, top](std::stop_token stop) -> std::function<void()> {
        std::string there;
        std::shared_ptr<Remote> r;
        for (int waited = 0; !r && waited < kRemoteWaitMs && !stop.stop_requested(); waited += 200) {
            r = remote_for(top, &there, 200);
            std::string host;
            split_remote(top, &host, &there);
            if (!r && Remote::get(host)->state() == Remote::kFailed) break;
        }
        RemoteStat st;
        const std::string why = !r ? remote_error(top) : !r->stat(there, &st) || st.kind != 2 ? "There is no folder " + tree_shown(top) : std::string();
        return [this, top, why] {
            if (!why.empty()) return status_.notify(why, 1);
            std::vector<std::string> extras = workspace_.extra_folders();
            if (std::ranges::find(extras, top) == extras.end()) extras.push_back(top);
            workspace_.set_extra_folders(extras, true);
            panels_.tree_reveal(top);
            status_.notify("Browsing " + tree_shown(top) + ", only to read");
        };
    });
    if (!taken) status_.notify("Commits and images are not browsed here", 1);
}

std::string RemoteFeature::unreached() const {
    std::string host, there;
    return remote_ && split_remote(remote_->unreached, &host, &there) ? host : std::string();
}

// Another file or folder opened since: the user has moved on, and what
// could not be reached is neither named in the status bar nor opened when
// its machine comes back.
void RemoteFeature::unreached_drop(const std::string& opened) {
    if (remote_ && opened != remote_->unreached) remote_->unreached.clear();
}

bool RemoteFeature::listing_busy() const { return remote_ && remote_->files.listing_busy(); }

// The agent on the machine of the tab in front (or the folder's, or the
// only one connected), told to end with everything it runs, for every blit.
void RemoteFeature::stop_agent() {
    std::string host, there;
    const Doc& d = *docs_.front_doc();
    const std::string* root = workspace_.open_folder();
    if (!split_remote(d.term ? TermTabs::folder(*d.term) : d.ed.path, &host, &there) && !(root && split_remote(*root, &host, &there))) {
        for (const std::shared_ptr<Remote>& r : Remote::all())
            if (r->state() == Remote::kReady) {
                if (!host.empty()) return status_.notify("Which server: open a file or folder on it first");
                host = r->host();
            }
    }
    std::shared_ptr<Remote> conn;
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->host() == host) conn = r;
    if (host.empty() || !conn) return status_.notify("Not connected to a server");
    if (conn->state() != Remote::kReady) return status_.notify("Not connected to " + host);
    const int n = conn->working();
    const std::string jobs = n == 0 ? "" : n == 1 ? " 1 job is working there." : " " + std::to_string(n) + " jobs are working there.";
    const std::string kept = workspace_.config().notebook_keep_kernels ? " Notebooks' kernels go on." : "";
    if (!status_.confirm("Stop blit's agent on " + host + "? Everything it runs there ends, for every blit." + kept + jobs, "Stop")) return;
    if (!conn->stop_agent()) return status_.notify("blit's agent on " + host + " ends with the connection already");
    status_.notify("blit's agent on " + host + " was stopped");
}

// blit's messages with its agent as a sequence diagram: the agent on the
// machine of the tab in front (or the folder's), else the only connection,
// else the one chosen.
void RemoteFeature::sequence() {
    auto show = [this](const std::shared_ptr<Remote>& r) {
        const std::vector<RemoteFrame> frames = r->frames();
        if (frames.empty()) return status_.notify("Nothing has passed between blit and its agent on " + r->host() + " yet", 1);
        panels_.open_diagram(seq_page("Agent: sequence",
                                   "blit and its agent on " + r->host(),
                                   seq_mermaid({"blit", "agent on " + r->host()}, agent_sequence(frames, r->host()))));
    };
    const std::vector<std::shared_ptr<Remote>> all = Remote::all();
    if (all.empty()) return status_.notify("Not connected to a server");
    const Doc* d = docs_.front_doc();
    std::string host = d ? doc_host(*d) : std::string();
    if (std::string there; host.empty() && workspace_.open_folder() && !split_remote(*workspace_.open_folder(), &host, &there)) host.clear();
    for (const std::shared_ptr<Remote>& r : all)
        if (!host.empty() && r->host() == host) return show(r);
    if (all.size() == 1) return show(all.front());
    std::vector<std::string> items;
    for (const std::shared_ptr<Remote>& r : all) items.push_back(r->host());
    status_.choose("Whose agent", std::move(items), [all, show](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size()) show(all[static_cast<size_t>(i)]);
    });
}

// The connections that failed are made again, and what was asked of them is asked again.
void RemoteFeature::reconnect() {
    std::vector<std::string> hosts;
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->state() == Remote::kFailed) hosts.push_back(r->host());
    for (const std::string& h : hosts) Remote::reconnect(h);
    sync();
}

// ssh's questions: the oldest one waiting is in the box; one that is no
// longer waiting (its connection went) leaves it. (Called too whenever the
// box shuts: a close or quit that was waiting for saves in it is called off.)
void RemoteFeature::asks() {
    if (remote_ && remote_->hold != Ui::kHoldNone && !status_.find_open()) {
        if (std::exchange(remote_->hold, Ui::kHoldNone) != Ui::kHoldClose) session_.quit_called_off();
    }
    const std::vector<RemoteAsk> asks = Remote::asks();
    if (remote_) std::erase_if(remote_->looks, [&](const auto& look) { return std::ranges::none_of(asks, [&](const RemoteAsk& a) { return a.id == look.first; }); });
    if (const u64 showing = session_.question_shown()) {
        for (const RemoteAsk& a : asks)
            if (a.id == showing) return;
        session_.question_drop();
        return;
    }
    if (asks.empty()) return;
    if (!ask_kept_answer(asks[0])) session_.question_ask(asks[0]);
}

// A password or passphrase kept by the system (remote.remember_passwords;
// a key's passphrase a program asked for, once kept from the box with
// Tab): answered from there, once; asked again (it was wrong), it is taken
// out of the keychain and the person asked. The keychain is asked on a
// thread: it may wait for the person to unlock it, and the box comes up
// meanwhile, answered by whichever is first.
bool RemoteFeature::ask_kept_answer(const RemoteAsk& a) {
    if (!remote_) return false;
    if (const auto it = remote_->looks.find(a.id); it != remote_->looks.end()) return it->second;
    const bool remember = workspace_.config().remember_passwords;
    const std::string key = ask_key(a.program, a.host, a.prompt);
    bool wrong = false;
    if (a.program) {
        if (!a.keep || !(remember || asks_kept().contains(key))) return false;
        const auto was = remote_->program_answered.find(key);
        wrong = was != remote_->program_answered.end() && now_ns() - was->second < kAskedAgainNs;
        if (wrong) remote_->program_answered.erase(was), ask_kept(key, false);
    } else {
        if (!remember || !a.secret || !remote_prompt_keepable(a.prompt)) return false;
        wrong = !remote_->answered.insert(key).second;
    }
    remote_->looks[a.id] = !wrong;
    MainQueue& main = tasks_.main_queue();
    if (wrong) {
        session_.copy_thread([key](std::stop_token stop) {
            std::string why;
            secret_delete(key, &why, stop);
        });
        return false;
    }
    session_.copy_thread([this, &main, key, id = a.id, program = a.program](std::stop_token stop) {
        std::string kept, why;
        const bool found = secret_get(key, &kept, &why, stop);
        main.post([this, key, id, program, found, kept = std::move(kept)] {
            if (!remote_ || !remote_->looks.contains(id) || std::ranges::none_of(Remote::asks(), [&](const RemoteAsk& x) { return x.id == id; })) return;
            remote_->looks[id] = false;
            if (found) {
                if (program) remote_->program_answered[key] = now_ns();
                Remote::answer(id, &kept);
            }
            asks();
        });
    });
    session_.copy_thread([this, &main, id = a.id](std::stop_token stop) {  // (not waited for longer than this with no box)
        std::mutex m;
        std::condition_variable_any cv;
        std::unique_lock lock(m);
        if (cv.wait_for(lock, stop, std::chrono::milliseconds(kKeychainWaitMs), [] { return false; }); stop.stop_requested()) return;
        main.post([this, id] {
            if (!remote_) return;
            const auto it = remote_->looks.find(id);
            if (it == remote_->looks.end() || !it->second) return;
            it->second = false;
            asks();
        });
    });
    return true;
}

// What a question's answer is kept by in the keychain: ssh's connecting,
// as it always was; a program's, apart.
std::string RemoteFeature::ask_key(bool program, const std::string& host, const std::string& prompt) {
    return (program ? "askpass " : "ssh ") + (host.empty() ? std::string("here") : host) + " " + prompt;
}

// The programs' questions whose answers were kept in the keychain from the
// box (Tab), by ask_key, in a file of blit's own (the keys only: what they
// ask, never the answer), so that the keychain is asked only for those.
const std::set<std::string>& RemoteFeature::asks_kept() {
    if (!asks_kept_read_) {
        asks_kept_read_ = true;
        size_t n = 0;
        const std::string file = session_.kept_file("asks-kept");
        if (char* text = file.empty() ? nullptr : static_cast<char*>(SDL_LoadFile(file.c_str(), &n))) {
            std::string_view all(text, n);
            while (!all.empty()) {
                const size_t nl = all.find('\n');
                if (const std::string_view line = all.substr(0, nl); !line.empty()) asks_kept_.emplace(line);
                all.remove_prefix(nl == std::string_view::npos ? all.size() : nl + 1);
            }
            SDL_free(text);
        }
    }
    return asks_kept_;
}

void RemoteFeature::ask_kept(const std::string& key, bool kept) {
    asks_kept();
    if (kept ? !asks_kept_.insert(key).second : asks_kept_.erase(key) == 0) return;
    if (const std::string file = session_.kept_file("asks-kept"); !file.empty()) {
        std::string out;
        for (const std::string& k : asks_kept_) out += k + "\n";
        if (const size_t slash = file.find_last_of('/'); slash != std::string::npos) SDL_CreateDirectory(file.substr(0, slash).c_str());
        std::string err;
        (void)fs_write(file, out, &err);  // (beside it, then in its place)
    }
}

void RemoteFeature::sync() {
    session_.remote_news();  // (the status bar says how the connections are)
    status_.redraw();
    copy_sync();
    asks();
    if (!remote_) return input_.find_listed();
    // The hosts something is open on (a file, a terminal, the folder): a
    // connection to one that goes is made again by itself.
    {
        std::vector<std::string> hosts;
        auto add = [&](const std::string& path) {
            std::string host, there;
            if (split_remote(path, &host, &there) && std::ranges::find(hosts, host) == hosts.end()) hosts.push_back(std::move(host));
        };
        if (const std::string* root = workspace_.open_folder()) add(*root);
        for (const std::string& top : workspace_.extra_folders())
            if (tree_address(top)) add(top);  // (a commit or an image being browsed: kept read)
        layout_.each_tab([&](Doc& d, bool) { add(d.term ? TermTabs::folder(*d.term) : d.ed.path); });
        for (const RemoteFiles::Save& s : remote_->later) add(s.path);
        for (const std::string& h : board_.serial_hosts())  // (a serial tab on a port there: its pump runs on the connection)
            if (!h.empty()) add(remote_prefix(h) + "/");
        Remote::set_wanted(hosts);
    }
    // A connection that has come up (again): the files, git and the language
    // server there are asked again for what they could not give without it.
    bool up = false;
    for (const std::shared_ptr<Remote>& r : Remote::all()) {
        const Remote::State st = r->state();
        Remote::State& was = remote_->seen[r->host()];
        if (st == Remote::kReady && was != Remote::kReady) {
            up = true;
            code_.servers_forget_failed("@" + r->host());
            if (!hop_host(r->host())) room_check(r->host());  // (the room left on its disk: said if low)
            std::erase_if(remote_->answered, [&](const std::string& k) { return k.starts_with("ssh " + r->host() + " "); });  // (what the keychain answered was right)
        }
        if (st == Remote::kFailed && was != Remote::kFailed) notebooks_.kernels_check();  // (a kernel there went with it)
        was = st;
    }
    if (up) {
        session_.ports_watch();  // (the project's machine's listening ports, a new one offered)
        panels_.panel_refresh();
        if (is_remote(workspace_.build_root())) build_.build_changed();  // (its tasks and run configurations, read with the connection)
        repo_.git_refresh();
        code_.servers_due();
        remote_->files.listing_again();
        // (What could not be opened for want of the connection, opened now.)
        std::string host, there;
        if (split_remote(remote_->unreached, &host, &there))
            for (const std::shared_ptr<Remote>& r : Remote::all())
                if (r->host() == host && r->state() == Remote::kReady) docs_.open_file(std::exchange(remote_->unreached, {}));
    }
    input_.find_listed();  // (a folder typed into the box, listed now)
    saved();
    // The saves that waited for a machine that is back: made now, each as
    // the tab is (typed into since, it may be), against the file as it was
    // read here: changed there meanwhile, it is asked about first (save over
    // it, or compare the two).
    for (auto it = remote_->queued.begin(); it != remote_->queued.end();) {
        Doc* d = docs_.find_doc(*it);
        std::string host, there;
        if (!d || !d->ed.modified() || !split_remote(d->ed.path, &host, &there)) {
            it = remote_->queued.erase(it);
            continue;
        }
        bool back = false;
        for (const std::shared_ptr<Remote>& r : Remote::all()) back |= r->host() == host && r->state() == Remote::kReady;
        if (back && !saving(d->id)) {
            it = remote_->queued.erase(it);
            status_.notify(host + " is back: saving " + name_of(d->ed.path));
            save(*d);
            continue;
        }
        ++it;
    }
    for (size_t i = 0; i < remote_->later.size();) {  // (those of tabs closed since)
        std::string host, there;
        split_remote(remote_->later[i].path, &host, &there);
        if (std::ranges::none_of(Remote::all(), [&](const std::shared_ptr<Remote>& r) { return r->host() == host && r->state() == Remote::kReady; })) {
            ++i;
            continue;
        }
        RemoteFiles::Save s = std::move(remote_->later[i]);
        remote_->later.erase(remote_->later.begin() + static_cast<std::ptrdiff_t>(i));
        status_.notify(host + " is back: saving " + name_of(s.path));
        remote_->files.save(std::move(s));
    }
    for (const std::function<void()>& then : remote_->files.take_errands()) then();
    for (RemoteFiles::Done& x : remote_->files.take_done()) {
        Pane* where = nullptr;
        size_t at = 0;
        Doc* d = layout_.tab_find(x.doc, &where, &at) ? docs_.find_doc(x.doc) : nullptr;
        if (!d || d->ed.path != x.path) continue;  // closed, or another file now
        if (x.compare) {  // "Compare with disk"
            if (x.revert && x.status == 0 && saving(x.doc)) continue;  // (saved since: that is what is there)
            if (x.revert && x.status == 0) session_.disk_reverted(x.doc, x.bytes, x.modified);
            else if (x.status == 0) session_.disk_compare_show(x.doc, x.bytes);
            else status_.notify((x.revert ? "Not reverted: " : "Not compared: ") + unread_why(x), 1);
            continue;
        }
        if (x.reload) {  // it changed there
            // (Not if it was written from here since it was asked about: what was read may be from before that.)
            if (x.status != 0 || d->loading || d->read_only || saving(d->id) || d->disk_stamp != x.known) continue;
            d->disk_stamp = x.modified;
            d->gone = false;
            if (!d->ed.modified()) session_.reread_only(x.doc, x.bytes, true);
            else session_.disk_changed_under(*d);  // (its changes are kept: saving asks first)
            continue;
        }
        if (!d->loading) continue;
        if (x.status == kFetchStopped) {  // stopped from the bottom row: its tab goes, quietly
            layout_.tab_close_in(where, at);
            status_.notify("Stopped reading " + x.path);
            continue;
        }
        if (x.status == RemoteFiles::kCapture) {  // an ILA capture: its wave tab in this one's place (appwave.cpp)
            session_.session_dropped(x.doc, {});  // (a session's place in its text, if it was one's, does not apply)
            panels_.open_waves(x.path, where, at);
            continue;
        }
        const bool there = x.status == RemoteFiles::kTable;  // (a large one: read there)
        if (there || (x.status == 0 && !d->as_text && TableTabs::is_table_path(x.path))) {  // a CSV or TSV that is not a capture: its table in this one's place (apptable.cpp)
            session_.session_dropped(x.doc, {});
            views_.open_table_file(x.path, where, at, there ? nullptr : &x.bytes);
            continue;
        }
        if (x.status != 0 && x.status != 1 && x.status != 5) session_.unwritten_alone(x.path);  // (nothing to put a text kept for it into; status 5: once its machine is back)
        if (x.status != 0 && session_.session_dropped(x.doc, x.status == 5 ? x.error : x.status == 1 || x.status == 6 ? std::string() : "cannot read " + x.path)) {
            layout_.tab_close_in(where, at);  // (a session's: it goes quietly if it is no longer there)
            continue;
        }
        if (x.status == 6 && tree_address(x.path)) {  // (a folder in a commit or an image)
            layout_.tab_close_in(where, at);
            panels_.browse_tree(x.path);
            continue;
        }
        if (d->must_exist && (x.status == 1 || x.status == 6)) {  // (asked for as a file that is there, by gf or a click: none is)
            layout_.tab_close_in(where, at);
            status_.notify("No file " + tree_shown(x.path), 1);
            continue;
        }
        switch (x.status) {
            case 0:
                d->ed.open_bytes(x.path, x.bytes);
                notebooks_.cells_load(*d, x.path);  // (a notebook: the script of its cells; a live script: its script)
                session_.encoding_detect(*d);  // (not UTF-8: read as what it is, and written back so)
                d->disk_stamp = x.modified;
                session_.file_came(where, *d, false);
                notebooks_.notebook_beside(where, *d);  // (and drawn beside it; the keyboard stays where it is now)
                break;
            case 1:  // not there: a new file, made when it is saved
                d->disk_stamp = 0;
                session_.file_came(where, *d, true);
                break;
            default: {
                // A folder is opened as one (blit ssh://host/folder); anything else that
                // cannot be read says why, and its tab goes.
                layout_.tab_close_in(where, at);
                if (x.status == 6) {
                    session_.folder_shown(x.path);  // (the folder, shown; its session, if it has one)
                    break;
                }
                if (x.status == 5 && !tree_address(x.path)) remote_->unreached = x.path;  // (the status bar names its machine, to connect again)
                session_.tell(2, unread_why(x));
                break;
            }
        }
    }
    frame_.theme_pick();
}

// "Show the remote log": each host's connection as it went (ssh started,
// the agent copied and started, up with what it is and how long hello
// took, gone and why) and what ssh said, in a tab of its own, as it is now
// (asked again: read again, in the same tab).
void RemoteFeature::settings() {
    Remote::set_agent_times(workspace_.config().agent_idle * 60, workspace_.config().agent_keep * 3600);
    Remote::set_askpass_options(workspace_.config().askpass, workspace_.config().askpass_terminals, workspace_.config().askpass_timeout);
    std::map<std::string, RemoteHost> hosts;
    for (const auto& [name, h] : workspace_.config().remote_hosts) hosts[name] = RemoteHost{h.env, h.wrap, h.agent_dir, h.via, {}, h.forward_agent, h.control_master};
    Remote::set_hosts(std::move(hosts));
}

// Each machine's colour, for telling its tabs from another's at a glance.
// One made from the name is the same every time and on every computer: a
// hash of it picks the hue, at a lightness that reads on a dark theme and
// a light one.
bool RemoteFeature::host_rgb(const std::string& host, float rgb[3]) const {
    if (host.empty() || !workspace_.config().host_colors) return false;
    std::string own;
    if (const auto it = workspace_.config().remote_hosts.find(host); it != workspace_.config().remote_hosts.end()) own = it->second.color;
    if (own == "none") return false;
    if (own.size() == 7 && own[0] == '#') {
        const unsigned long v = std::strtoul(own.c_str() + 1, nullptr, 16);
        rgb[0] = static_cast<float>((v >> 16) & 255) / 255.0f;
        rgb[1] = static_cast<float>((v >> 8) & 255) / 255.0f;
        rgb[2] = static_cast<float>(v & 255) / 255.0f;
        return true;
    }
    const u32 h = fnv1a32(host);
    // (Hue in twelfths and a half: neighbouring names land far apart.)
    const float hue = static_cast<float>((h % 24) * 15) / 60.0f, sat = 0.55f, light = 0.55f;
    const float chroma = (1 - std::fabs(2 * light - 1)) * sat;
    const float x = chroma * (1 - std::fabs(std::fmod(hue, 2.0f) - 1));
    float r = 0, g = 0, b = 0;
    switch (static_cast<int>(hue)) {
        case 0: r = chroma, g = x; break;
        case 1: r = x, g = chroma; break;
        case 2: g = chroma, b = x; break;
        case 3: g = x, b = chroma; break;
        case 4: r = x, b = chroma; break;
        default: r = chroma, b = x; break;
    }
    const float m = light - chroma / 2;
    rgb[0] = r + m, rgb[1] = g + m, rgb[2] = b + m;
    return true;
}

bool RemoteFeature::read_only_there(u64 doc) const { return remote_ && remote_->read_only.contains(doc); }

void RemoteFeature::read_only_asked(u64 doc) {
    if (remote_) remote_->read_only.erase(doc);
}

bool RemoteFeature::save_queued(u64 doc) const { return remote_ && remote_->queued.contains(doc); }

std::string RemoteFeature::queue_dump() {
    std::string out;
    if (remote_)
        for (const u64 id : remote_->queued)
            if (const Doc* d = docs_.find_doc(id)) out += (out.empty() ? "" : " ") + name_of(d->ed.path);
    if (remote_)
        for (const RemoteFiles::Save& s : remote_->later) out += (out.empty() ? "" : " ") + name_of(s.path) + " (closed)";
    return out.empty() ? "none waiting" : out;
}

std::string RemoteFeature::doc_host(const Doc& d) {
    std::string host, there;
    if (split_remote(d.term ? TermTabs::folder(*d.term) : d.ed.path, &host, &there)) return host;
    return {};
}

std::string RemoteFeature::host_colors_dump() {
    std::string out;
    std::vector<std::string> seen;
    layout_.each_tab([&](Doc& d, bool) {
            const std::string host = doc_host(d);
            if (host.empty() || std::ranges::find(seen, host) != seen.end()) return;
            seen.push_back(host);
            float rgb[3];
            char hex[8] = "none";
            if (host_rgb(host, rgb))
                std::snprintf(hex, sizeof hex, "#%02x%02x%02x", static_cast<int>(std::lround(rgb[0] * 255)), static_cast<int>(std::lround(rgb[1] * 255)), static_cast<int>(std::lround(rgb[2] * 255)));
            out += (out.empty() ? "" : " ") + host + "=" + hex;
    });
    return out.empty() ? "none" : out;
}

std::string RemoteFeature::log_text() const {
    std::string out;
    for (const std::string& h : Remote::log_hosts()) {
        if (!out.empty()) out += '\n';
        out += h + "\n";
        for (const std::string& l : Remote::log(h)) out += "  " + l + "\n";
    }
    return out;
}

void RemoteFeature::log() {
    const std::string text = log_text();
    if (text.empty()) return status_.notify("No connection to another machine yet", 1);
    u64 kept = 0;
    Pane* in = nullptr;
    size_t at = 0;
    if (layout_.tab_where([&](const Doc& d) { return d.read_only && d.title == "Remote log" && d.ed.path.empty() && (kept = d.id); }, &in, &at)) {
        Doc& d = *docs_.find_doc(kept);
        d.ed.open_bytes({}, text);
        d.ed.mark_saved();
        layout_.tab_focus_at(in, at);
        status_.redraw();
        return;
    }
    Doc* d = docs_.new_doc();
    d->title = "Remote log";
    d->read_only = true;
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    docs_.show_doc(d->id);
}

// ---------------------------------------------------------------- a copy on another machine

// "Save a copy on this machine…" (here: the tab's file is another machine's)
// and "Save a copy on another machine…": the file of the tab in front, as
// it is on disk, saved under the name chosen, the tab keeping its own.
void RemoteFeature::copy_pick(bool here) {
    const Doc& d = *docs_.front_doc();
    const std::string from = d.ed.path;
    if (from.empty() || d.term) return status_.notify("The tab has no file to copy");
    if (here && !is_remote(from)) return status_.notify(base_name(from) + " is on this machine already");
    std::string typed;
    if (here) {
        const std::string home = home_dir();
        const std::string h = !home.empty() ? home : "/tmp";
        typed = (fs_kind(h + "/Downloads") == 2 ? "~/Downloads/" : "~/") + base_name(from);
    } else {
        std::string host, there;
        typed = split_remote(from, &host, &there) ? remote_prefix(host) + "/~/" + base_name(from) : "ssh://";
    }
    session_.ask_copy_to(typed, from, here);
}

void RemoteFeature::copy_file(const std::string& from, std::shared_ptr<FileWrite> out, bool replace) {
    if (from == out->path) return status_.notify("A copy cannot be saved over its own file", kWarn);
    const Doc& front = *docs_.front_doc();
    const bool changed = front.ed.path == from && front.ed.modified();
    ++copies_;
    session_.copy_thread([this, from, out = std::move(out), changed, replace](std::stop_token stop) {
        const std::string& to = out->path;
        std::string why;
        // (The box may have named it before its folder was listed.)
        int kind = 0;
        bool ok = carry_there(to, &kind, &why, stop);
        if (ok && kind && !replace) ok = false, why = "there is one of that name already";
        if (ok && kind && is_remote(to)) ok = out->look(&why);  // (one here was looked at as it was asked about)
        // (A part at a time: a file of gigabytes is not held here whole. What
        // is there keeps its place until all of the new one is beside it.)
        if (ok && !kind) ok = fs_copy(from, to, &why, stop);
        else if (ok && !(ok = fs_copy(from, out->part(), &why, stop) && out->put_part(&why))) out->drop_part();
        {
            std::lock_guard lock(copy_mu_);
            if (ok && kind) copy_kept_.push_back(out);
            if (ok) copy_said_.emplace_back("Saved a copy of " + base_name(from) + " as " + tilde_path(to) + (changed ? " (as it was last saved)" : ""), kInfo);
            else if (!stop.stop_requested()) copy_said_.emplace_back("No copy of " + base_name(from) + " saved as " + tilde_path(to) + ": " + why, kError);
        }
        --copies_;
        post_wake(Wake::kRemote);
    });
}

void RemoteFeature::copy_sync() {
    std::vector<std::pair<std::string, int>> said;
    std::vector<std::shared_ptr<FileWrite>> kept;
    {
        std::lock_guard lock(copy_mu_);
        said.swap(copy_said_), kept.swap(copy_kept_);
    }
    for (const std::shared_ptr<FileWrite>& w : kept) writes_.write_kept(std::move(*w));
    for (const auto& [text, level] : said) status_.notify(text, level);
}

}  // namespace blit
