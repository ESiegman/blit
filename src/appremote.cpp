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
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "remotewatch.hpp"
#include "gitpanel.hpp"
#include "lsp.hpp"
#include "scripthooks.hpp"
#include "engine.hpp"
#include "tabletabs.hpp"
#include "termtabs.hpp"
#include "mlx.hpp"
#include "notebook.hpp"
#include "remote.hpp"
#include "remotefiles.hpp"
#include "secret.hpp"
#include "serialtab.hpp"
#include "wake.hpp"

namespace blit {

struct App::RemoteUi {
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
    // The questions answered from the keychain since their machines last
    // connected ("ssh HOST PROMPT"): one asked again had a wrong answer kept.
    std::set<std::string> answered;
    // A program's question answered from the keychain, and when: asked again
    // within a few seconds (ssh asking once more), the answer was wrong.
    std::map<std::string, u64> program_answered;
};

namespace {
// A program's question asked again this soon after the keychain answered it:
// what was kept was wrong.
constexpr u64 kAskedAgainNs = 15'000'000'000ull;
}  // namespace

namespace {

void wake() {
    post_wake(Wake::kRemote);
}

std::string name_of(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }

}  // namespace

void App::remote_start() {
#if defined(BLIT_NO_REMOTE)
    return;
#endif
    Remote::set_notify(wake);  // a connection is up, or has failed (or ssh has a question)
    Remote::set_askpass(program_path());  // (ssh's questions come here: see remote_asks)
    remote_ = std::make_shared<RemoteUi>();
}

void App::remote_errand(RemoteErrand work) {
    if (remote_) remote_->files.errand(std::move(work));
}

void App::remote_load(const Doc& d, bool reload) {
    if (!remote_) return;
    if (reload && remote_saving(d.id)) return;  // (being written there: what is there is what it is writing)
    remote_->files.load(d.id, d.ed.path, reload, d.disk_stamp);
}

// "Compare with disk" on a file there: read on the worker, and compared when it is here.
void App::remote_compare(const Doc& d) {
    if (remote_) remote_->files.compare(d.id, d.ed.path);
}

bool App::remote_busy() const { return (remote_ && remote_->files.busy()) || copies_.load() > 0 || !host_runs_.empty() || dired_busy_.load() > 0; }

// ---------------------------------------------------------------- saving

// The text as it is now, written there on the saver's thread. A save of the
// same document still waiting its turn gives way to this one.
void App::remote_save(Doc& d, bool over) {
    if (!remote_) return;
    RemoteFiles::Save s;
    s.doc = d.id;
    s.path = d.ed.path;
    s.point = d.ed.save_point();
    s.was = std::exchange(d.renamed_from, std::nullopt);
    s.known = over || s.was ? 0 : d.disk_stamp;  // (a Save as writes over what is there: it has been asked about)
    if (d.nb && !nb_script(d)) s.text = nb_json(d);  // (a notebook: written as one)
    else d.ed.buf.snapshot(&s.pieces);
    s.revision = d.ed.revision();
    remote_->files.save(std::move(s));
    ++remote_gen_;  // (the status bar says "saving…")
    dirty_ = true;
}

bool App::remote_saving(u64 doc) const { return remote_ && remote_->files.saving(doc); }

// Changed by nothing but saves under way: its text is the one the last of them is writing.
bool App::remote_saving_all(const Doc& d) const { return remote_ && remote_->files.saving_all(d.id, d.ed.revision()); }

// A document's text is about to go (its tab closes, or it is read again):
// a save asked for is never lost (RemoteFiles::forget).
void App::remote_forget(u64 doc) {
    if (remote_) remote_->files.forget(doc);
}

// Closing a tab, or quitting, while a save is under way waits for it: a box
// says so, and offers to go on without waiting (the save carries on, on its
// own copy of the text, for as long as blit runs). Esc, or any other box in
// its place, calls it off. True: it waits.
bool App::remote_hold_close(size_t i) {
    if (!remote_ || i >= pane_->docs.size()) return false;
    RemoteUi& u = *remote_;
    const Doc& d = *pane_->docs[i];
    if (std::exchange(u.unheld_doc, 0) == d.id || !remote_saving(d.id)) return false;
    remote_hold_box(RemoteUi::kHoldClose, d.id);
    return true;
}

// (asked: what is not saved has been saved, and once the saves are written
// whatever is still not saved is asked about again; else blit quits then.
// Either way all else there was to ask about has been: "Quit without
// waiting" quits.)
bool App::remote_hold_quit(bool asked) {
    if (!remote_ || !remote_->files.saving_any()) return false;
    remote_hold_box(asked ? RemoteUi::kHoldQuit : RemoteUi::kHoldQuitNow, 0);
    return true;
}

void App::remote_hold_box(u8 what, u64 doc) {
    RemoteUi& u = *remote_;
    // "Saving notes.txt on devbox…", or how many files.
    std::string names;
    size_t files = 0;
    for (const std::string& path : u.files.saving_paths(what == RemoteUi::kHoldClose ? doc : 0)) {
        ++files;
        std::string host, there;
        split_remote(path, &host, &there);
        names = name_of(there) + " on " + host;
    }
    const std::string prompt = (files > 1 ? "Saving " + std::to_string(files) + " files" : "Saving " + names) + "\xE2\x80\xA6";
    const bool closing = what == RemoteUi::kHoldClose;
    find_choose_item(prompt, {closing ? "Close without waiting" : "Quit without waiting"}, [this, what, doc](int) {
        RemoteUi& v = *remote_;
        v.hold = RemoteUi::kHoldNone;
        if (what == RemoteUi::kHoldClose) {
            Pane* where = nullptr;
            size_t at = 0;
            Doc* d = find_doc(doc, &where, &at);
            if (!d) return;
            // Changed only by the save under way: it goes; else what was typed since is asked about.
            const bool force = remote_saving_all(*d);
            v.unheld_doc = doc;
            focus_pane(where);
            tab_close(at, force);
            v.unheld_doc = 0;
        } else {
            running_ = false;
        }
    });
    u.hold = what;  // (once the box is open: see remote_asks)
    u.hold_doc = doc;
}

// Saves written (or not): the document is saved as it was when each was
// asked for (typing since leaves it changed), or the bottom line says why
// not; and what was waiting for them goes on.
void App::remote_saved() {
    RemoteUi& u = *remote_;
    std::vector<RemoteFiles::Saved> saved = u.files.take_saved();
    if (saved.empty()) return;
    ++remote_gen_;
    dirty_ = true;
    for (RemoteFiles::Saved& x : saved) {
        Doc* d = find_doc(x.doc);
        if (!d || d->ed.path != x.path) continue;  // closed, or saved under another name since
        if (x.moved) {  // changed there since it was read: whether to write over it is asked
            d->disk_stamp = x.modified;
            d->disk_moved = true;
            if (u.hold == RemoteUi::kHoldClose && u.hold_doc == x.doc) {  // (closing it waited for this save: it waits for the answer now)
                u.hold = RemoteUi::kHoldNone;
                find_drop_script();
                close_after_ask_ = x.doc;
            } else if (u.hold == RemoteUi::kHoldQuit) {
                quit_after_ask_ = true;  // (quitting with Save waited for it: it goes on once this is answered)
            }
            save_ask(x.doc, true);  // (a box opened meanwhile is not taken from under the typing)
            continue;
        }
        if (!x.ok && x.offline && !x.was) {  // (its machine away: saved once it is back, the conflict looked for then)
            std::string host, there;
            split_remote(x.path, &host, &there);
            if (u.queued.insert(x.doc).second)
                notify(host + " cannot be reached: " + name_of(x.path) + " is saved there once it is back (its changes stay here meanwhile)", 1);
            continue;
        }
        if (!x.ok) {
            const std::string why = x.error.starts_with("cannot ") ? x.error : "cannot save " + name_of(x.path) + ": " + x.error;
            notify(why);
            if (x.was) {  // (a Save as: the tab keeps the name it had, and its file)
                if (lsp_doc_ == d) stop_lsp();
                d->ed.path = *x.was;
                lsp_pending_ = true;
            }
            continue;
        }
        u.queued.erase(x.doc);
        d->ed.mark_saved_at(x.point);
        d->disk_stamp = x.modified;
        d->disk_moved = false;
        if (lsp_doc_ == d && lsp_->attached()) lsp_->did_save();
        else if (d == pane_->doc) lsp_pending_ = true;  // (a new file has a name now: a server can have it)
        if (cfg_.git) git_->refresh();  // git has something new to say about it
        if (script_) script_write(true, x.doc);
        // (As a save here does: the run configurations read again, a build
        // file's tabs following, once it is written there.)
        if (x.path.ends_with(kRunConfigs)) build_changed();
        project_files_check(x.path);
    }
    // What waited for them, once they are all written.
    const u8 hold = u.hold;
    const u64 doc = u.hold_doc;
    if (hold == RemoteUi::kHoldNone || (hold == RemoteUi::kHoldClose ? remote_saving(doc) : u.files.saving_any())) return;
    u.hold = RemoteUi::kHoldNone;
    find_drop_script();  // (the box that said so)
    if (quit_after_ask_) {
        save_ask_next();  // (a save found its file changed there: asked about first, and quitting goes on after)
    } else if (hold == RemoteUi::kHoldQuitNow) {
        running_ = false;
    } else if (hold == RemoteUi::kHoldQuit) {
        request_quit();
    } else {
        Pane* where = nullptr;
        size_t at = 0;
        if (!find_doc(doc, &where, &at)) return;
        focus_pane(where);
        tab_close(at);  // (asking about what was typed since, if anything was)
    }
}

// ---------------------------------------------------------------- listing

// A folder there, for the box that opens files: true with what is in it
// (nothing, if it could not be listed) once it has been listed; false while
// that is on its way, after which find_remote_ready() asks again.
bool App::remote_listing(const std::string& dir, std::vector<RemoteEntry>* out) { return remote_ && remote_->files.listing(dir, out); }

std::string App::remote_unreached() const {
    std::string host, there;
    return remote_ && split_remote(remote_->unreached, &host, &there) ? host : std::string();
}

// Another file or folder opened since: the user has moved on, and what
// could not be reached is neither named in the status bar nor opened when
// its machine comes back.
void App::remote_unreached_drop(const std::string& opened) {
    if (remote_ && opened != remote_->unreached) remote_->unreached.clear();
}

bool App::remote_listing_busy() const { return remote_ && remote_->files.listing_busy(); }

// A file from another machine is in its tab: what opening a file starts.
void App::remote_opened(Pane& p, Doc& d, bool fresh) {
    d.loading = d.read_only = false;
    Pane* const focused = pane_;
    Doc* const front = p.doc;
    pane_ = &p;
    p.doc = &d;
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
    if (!session_arrived(p, d) && !fresh) recent_add(d.ed.path, false);  // (one a session opened: its view as it was left, and not opened by hand)
    if (script_) script_opened(d.id, fresh);
    if (rwatch_ && !rwatch_->root().empty()) rwatch_->file(d.ed.path);  // (heard as it is written there)
    snap_remote_opened(d);  // (unsaved changes kept when blit last ran: put back)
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
    if (remote_) remote_->files.keep_working(false);
    if (!total) return true;
    std::string what;
    for (size_t i = 0; i < jobs.size(); ++i) {
        const auto& [host, n] = jobs[i];
        what += i == 0 ? "" : i + 1 == jobs.size() ? " and " : ", ";
        what += i == 0 ? std::to_string(n) + (n == 1 ? " job is" : " jobs are") + " running on " + host : std::to_string(n) + " on " + host;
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
    if (remote_) remote_->files.keep_working(hit == 1);
    return true;
}

// The agent on the machine of the tab in front (or the folder's, or the
// only one connected), told to end with everything it runs, for every blit.
void App::remote_stop_agent() {
    std::string host, there;
    const Doc& d = *pane_->doc;
    const std::string* root = panel_root();
    if (!split_remote(d.term ? TermTabs::folder(*d.term) : d.ed.path, &host, &there) && !(root && split_remote(*root, &host, &there))) {
        for (const std::shared_ptr<Remote>& r : Remote::all())
            if (r->state() == Remote::kReady) {
                if (!host.empty()) return notify("Which server: open a file or folder on it first");
                host = r->host();
            }
    }
    std::shared_ptr<Remote> conn;
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->host() == host) conn = r;
    if (host.empty() || !conn) return notify("Not connected to a server");
    if (conn->state() != Remote::kReady) return notify("Not connected to " + host);
    const int n = conn->working();
    const std::string jobs = n == 0 ? "" : n == 1 ? " 1 job is working there." : " " + std::to_string(n) + " jobs are working there.";
    if (!confirm("Stop blit's agent on " + host + "? Everything it runs there ends, for every blit." + jobs, "Stop")) return;
    if (!conn->stop_agent()) return notify("blit's agent on " + host + " ends with the connection already");
    notify("blit's agent on " + host + " was stopped");
}

// The connections that failed are made again, and what was asked of them is asked again.
void App::remote_reconnect() {
    std::vector<std::string> hosts;
    for (const std::shared_ptr<Remote>& r : Remote::all())
        if (r->state() == Remote::kFailed) hosts.push_back(r->host());
    for (const std::string& h : hosts) Remote::reconnect(h);
    remote_sync();
}

// ssh's questions: the oldest one waiting is in the box; one that is no
// longer waiting (its connection went) leaves it. (Called too whenever the
// box shuts: a close or quit that was waiting for saves in it is called off.)
void App::remote_asks() {
    if (remote_ && remote_->hold != RemoteUi::kHoldNone && !find_is_open()) {
        if (std::exchange(remote_->hold, RemoteUi::kHoldNone) != RemoteUi::kHoldClose) quit_after_ask_ = false;
    }
    const std::vector<RemoteAsk> asks = Remote::asks();
    if (const u64 showing = find_ask_id()) {
        for (const RemoteAsk& a : asks)
            if (a.id == showing) return;
        find_drop_ask();
        return;
    }
    if (asks.empty()) return;
    // A password or passphrase kept by the system (remote.remember_passwords;
    // a key's passphrase a program asked for, once kept from the box with
    // Tab): answered from there, once; asked again (it was wrong), it is
    // taken out of the keychain and the person asked.
    const RemoteAsk& a = asks[0];
    if (a.program && a.keep && remote_ && (cfg_.remember_passwords || asks_kept().contains(ask_key(true, a.host, a.prompt)))) {
        const std::string key = ask_key(true, a.host, a.prompt);
        std::string kept, why;
        const auto was = remote_->program_answered.find(key);
        if (was != remote_->program_answered.end() && now_ns() - was->second < kAskedAgainNs) {
            remote_->program_answered.erase(was);
            secret_delete(key, &why);
            ask_kept(key, false);
        } else if (secret_get(key, &kept, &why)) {
            remote_->program_answered[key] = now_ns();
            Remote::answer(a.id, &kept);
            return;
        }
    } else if (cfg_.remember_passwords && a.secret && !a.program && remote_ && remote_prompt_keepable(a.prompt)) {
        const std::string key = ask_key(false, a.host, a.prompt);
        std::string kept, why;
        if (remote_->answered.insert(key).second) {
            if (secret_get(key, &kept, &why)) {
                Remote::answer(a.id, &kept);
                return;
            }
        } else {
            secret_delete(key, &why);
        }
    }
    find_ask(a);
}

// What a question's answer is kept by in the keychain: ssh's connecting,
// as it always was; a program's, apart.
std::string App::ask_key(bool program, const std::string& host, const std::string& prompt) {
    return (program ? "askpass " : "ssh ") + (host.empty() ? std::string("here") : host) + " " + prompt;
}

// The programs' questions whose answers were kept in the keychain from the
// box (Tab), by ask_key, in a file of blit's own (the keys only: what they
// ask, never the answer), so that the keychain is asked only for those.
const std::set<std::string>& App::asks_kept() {
    if (!asks_kept_read_) {
        asks_kept_read_ = true;
        size_t n = 0;
        const std::string file = kept_file("asks-kept");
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

void App::ask_kept(const std::string& key, bool kept) {
    asks_kept();
    if (kept ? !asks_kept_.insert(key).second : asks_kept_.erase(key) == 0) return;
    if (const std::string file = kept_file("asks-kept"); !file.empty()) {
        std::string out;
        for (const std::string& k : asks_kept_) out += k + "\n";
        if (const size_t slash = file.find_last_of('/'); slash != std::string::npos) SDL_CreateDirectory(file.substr(0, slash).c_str());
        std::string err;
        (void)fs_write(file, out, &err);  // (beside it, then in its place)
    }
}

void App::remote_sync() {
    ++remote_gen_;  // (the status bar says how the connections are)
    dirty_ = true;
    copy_sync();
    remote_asks();
    if (!remote_) return find_remote_ready();
    // The hosts something is open on (a file, a terminal, the folder): a
    // connection to one that goes is made again by itself.
    {
        std::vector<std::string> hosts;
        auto add = [&](const std::string& path) {
            std::string host, there;
            if (split_remote(path, &host, &there) && std::ranges::find(hosts, host) == hosts.end()) hosts.push_back(std::move(host));
        };
        if (const std::string* root = panel_root()) add(*root);
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) add(d->term ? TermTabs::folder(*d->term) : d->ed.path);
        for (const auto& [d, s] : term_serials())  // (a serial tab on a port there: its pump runs on the connection)
            if (const std::string h = s->id().host; !h.empty()) add(remote_prefix(h) + "/");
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
            lsp_forget_failed("@" + r->host());
            if (!container_host(r->host())) remote_room_check(r->host());  // (the room left on its disk: said if low)
            std::erase_if(remote_->answered, [&](const std::string& k) { return k.starts_with("ssh " + r->host() + " "); });  // (what the keychain answered was right)
        }
        if (st == Remote::kFailed && was != Remote::kFailed) nb_connections();  // (a kernel there went with it)
        was = st;
    }
    if (up) {
        ports_watch();  // (the project's machine's listening ports, a new one offered)
        panel_refresh();
        if (is_remote(build_root())) build_changed();  // (its tasks and run configurations, read with the connection)
        if (cfg_.git) git_->refresh();
        lsp_pending_ = true;
        remote_->files.listing_again();
        // (What could not be opened for want of the connection, opened now.)
        std::string host, there;
        if (split_remote(remote_->unreached, &host, &there))
            for (const std::shared_ptr<Remote>& r : Remote::all())
                if (r->host() == host && r->state() == Remote::kReady) open_path(std::exchange(remote_->unreached, {}).c_str());
    }
    find_remote_ready();  // (a folder typed into the box, listed now)
    remote_saved();
    // The saves that waited for a machine that is back: made now, each as
    // the tab is (typed into since, it may be), against the file as it was
    // read here: changed there meanwhile, it is asked about first (save over
    // it, or compare the two).
    for (auto it = remote_->queued.begin(); it != remote_->queued.end();) {
        Doc* d = find_doc(*it);
        std::string host, there;
        if (!d || !d->ed.modified() || !split_remote(d->ed.path, &host, &there)) {
            it = remote_->queued.erase(it);
            continue;
        }
        bool back = false;
        for (const std::shared_ptr<Remote>& r : Remote::all()) back |= r->host() == host && r->state() == Remote::kReady;
        if (back && !remote_saving(d->id)) {
            it = remote_->queued.erase(it);
            notify(host + " is back: saving " + name_of(d->ed.path));
            remote_save(*d);
            continue;
        }
        ++it;
    }
    for (const std::function<void()>& then : remote_->files.take_errands()) then();
    for (RemoteFiles::Done& x : remote_->files.take_done()) {
        Pane* where = nullptr;
        size_t at = 0;
        Doc* d = find_doc(x.doc, &where, &at);
        if (!d || d->ed.path != x.path) continue;  // closed, or another file now
        if (x.compare) {  // "Compare with disk"
            if (x.status == 0) disk_compare_show(x.doc, x.bytes);
            else notify(x.status == 5 ? x.error : "cannot read " + x.path);
            continue;
        }
        if (x.reload) {  // it changed there
            // (Not if it was written from here since it was asked about: what was read may be from before that.)
            if (x.status != 0 || d->loading || d->read_only || remote_saving(d->id) || d->disk_stamp != x.known) continue;
            d->disk_stamp = x.modified;
            if (!d->ed.modified()) reread(*where, *d, &x.bytes);
            else disk_changed_under(*d);  // (its changes are kept: saving asks first)
            continue;
        }
        if (!d->loading) continue;
        if (x.status == kFetchStopped) {  // stopped from the bottom row: its tab goes, quietly
            Pane* const focused = pane_;
            pane_ = where;
            tab_close(at, true);
            pane_ = focused;
            notify("Stopped reading " + x.path);
            continue;
        }
        if (x.status == RemoteFiles::kCapture) {  // an ILA capture: its wave tab in this one's place (appwave.cpp)
            session_dropped(x.doc, {});  // (a session's place in its text, if it was one's, does not apply)
            wave_open(x.path, where, at);
            continue;
        }
        if (x.status == 0 && !d->as_text && TableTabs::is_table_path(x.path)) {  // a CSV or TSV that is not a capture: its table in this one's place (apptable.cpp)
            session_dropped(x.doc, {});
            table_open(x.path, where, at, &x.bytes);
            continue;
        }
        if (x.status != 0 && session_dropped(x.doc, x.status == 5 ? x.error : x.status == 1 || x.status == 6 ? std::string() : "cannot read " + x.path)) {
            Pane* const focused = pane_;  // (a session's: it goes quietly if it is no longer there)
            pane_ = where;
            tab_close(at, true);
            pane_ = focused;
            continue;
        }
        if (d->must_exist && (x.status == 1 || x.status == 6)) {  // (asked for as a file that is there, by gf or a click: none is)
            Pane* const focused = pane_;
            pane_ = where;
            tab_close(at, true);
            pane_ = focused;
            notify("No file " + x.path, 1);
            continue;
        }
        switch (x.status) {
            case 0:
                d->ed.open_bytes(x.path, x.bytes);
                if (is_notebook_path(x.path)) nb_load(*d);  // (a notebook: the script of its cells)
                if (is_mlx_path(x.path) || is_mlapp_path(x.path)) mlx_load(*d);      // (a live script: its script)
                d->disk_stamp = x.modified;
                remote_opened(*where, *d, false);
                if (d->nb && where->doc == d && !restoring_) {  // (and drawn beside it; the keyboard stays where it is now)
                    Pane* const focused = pane_;
                    pane_ = where;
                    md_open();
                    focus_pane(focused);
                }
                break;
            case 1:  // not there: a new file, made when it is saved
                d->disk_stamp = 0;
                remote_opened(*where, *d, true);
                break;
            default: {
                // A folder is opened as one (blit ssh://host/folder); anything else that
                // cannot be read says why, and its tab goes.
                Pane* const focused = pane_;
                pane_ = where;
                tab_close(at, true);
                pane_ = focused;
                if (x.status == 6) {
                    if (!project_open(x.path) && !panel_px()) panel_toggle();  // (the folder, shown; its session, if it has one)
                    break;
                }
                if (x.status == 5) remote_->unreached = x.path;  // (the status bar names its machine, to connect again)
                const std::string why = x.status == 5 ? x.error
                                        : x.status == 2 ? "not a file: " + x.path
                                        : x.status == 3 ? "too big to open from another machine: " + x.path
                                                        : "cannot read " + x.path;
                tell(SDL_MESSAGEBOX_ERROR, why.c_str());
                break;
            }
        }
    }
    pick_theme();
}

// "Show the remote log": each host's connection as it went (ssh started,
// the agent copied and started, up with what it is and how long hello
// took, gone and why) and what ssh said, in a tab of its own, as it is now
// (asked again: read again, in the same tab).
void App::remote_settings() {
    Remote::set_agent_times(cfg_.agent_idle * 60, cfg_.agent_keep * 3600);
    Remote::set_askpass_options(cfg_.askpass, cfg_.askpass_terminals, cfg_.askpass_timeout);
    std::map<std::string, RemoteHost> hosts;
    for (const auto& [name, h] : cfg_.remote_hosts) hosts[name] = RemoteHost{h.env, h.wrap, h.agent_dir, h.via, {}, h.forward_agent, h.control_master};
    Remote::set_hosts(std::move(hosts));
}

// Each machine's colour, for telling its tabs from another's at a glance.
// One made from the name is the same every time and on every computer: a
// hash of it picks the hue, at a lightness that reads on a dark theme and
// a light one.
bool App::host_rgb(const std::string& host, float rgb[3]) const {
    if (host.empty() || !cfg_.host_colors) return false;
    std::string own;
    if (const auto it = cfg_.remote_hosts.find(host); it != cfg_.remote_hosts.end()) own = it->second.color;
    if (own == "none") return false;
    if (own.size() == 7 && own[0] == '#') {
        const unsigned long v = std::strtoul(own.c_str() + 1, nullptr, 16);
        rgb[0] = static_cast<float>((v >> 16) & 255) / 255.0f;
        rgb[1] = static_cast<float>((v >> 8) & 255) / 255.0f;
        rgb[2] = static_cast<float>(v & 255) / 255.0f;
        return true;
    }
    u32 h = 2166136261u;
    for (const char c : host) h = (h ^ static_cast<u8>(c)) * 16777619u;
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

bool App::remote_save_queued(u64 doc) const { return remote_ && remote_->queued.contains(doc); }

std::string App::remote_queue_dump() const {
    std::string out;
    if (remote_)
        for (const u64 id : remote_->queued)
            if (const Doc* d = const_cast<App*>(this)->find_doc(id)) out += (out.empty() ? "" : " ") + name_of(d->ed.path);
    return out.empty() ? "none waiting" : out;
}

std::string App::doc_host(const Doc& d) {
    std::string host, there;
    if (split_remote(d.term ? TermTabs::folder(*d.term) : d.ed.path, &host, &there)) return host;
    return {};
}

std::string App::host_colors_dump() const {
    std::string out;
    std::vector<std::string> seen;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            const std::string host = doc_host(*d);
            if (host.empty() || std::ranges::find(seen, host) != seen.end()) continue;
            seen.push_back(host);
            float rgb[3];
            char hex[8] = "none";
            if (host_rgb(host, rgb))
                std::snprintf(hex, sizeof hex, "#%02x%02x%02x", static_cast<int>(std::lround(rgb[0] * 255)), static_cast<int>(std::lround(rgb[1] * 255)), static_cast<int>(std::lround(rgb[2] * 255)));
            out += (out.empty() ? "" : " ") + host + "=" + hex;
        }
    return out.empty() ? "none" : out;
}

std::string App::remote_log_text() const {
    std::string out;
    for (const std::string& h : Remote::log_hosts()) {
        if (!out.empty()) out += '\n';
        out += h + "\n";
        for (const std::string& l : Remote::log(h)) out += "  " + l + "\n";
    }
    return out;
}

void App::remote_log() {
    const std::string text = remote_log_text();
    if (text.empty()) return notify("No connection to another machine yet", 1);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->read_only && p->docs[i]->title == "Remote log" && p->docs[i]->ed.path.empty()) {
                Doc& d = *p->docs[i];
                d.ed.open_bytes({}, text);
                d.ed.mark_saved();
                focus_pane(p.get());
                tab_show(i);
                dirty_ = true;
                return;
            }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = "Remote log";
    d->read_only = true;
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    tab_show(pane_->tab + 1);
}

// ---------------------------------------------------------------- a copy on another machine

// A path as the box shows it: ~ for the home folder here.
static std::string shown(const std::string& path) {
    const char* home = SDL_getenv("HOME");
    if (is_remote(path) || !home || !*home) return path;
    const std::string h = home;
    return path == h || path.starts_with(h + "/") ? "~" + path.substr(h.size()) : path;
}

// "Save a copy on this machine…" (here: the tab's file is another machine's)
// and "Save a copy on another machine…": the file of the tab in front, as
// it is on disk, saved under the name chosen, the tab keeping its own.
void App::copy_pick(bool here) {
    const Doc& d = *pane_->doc;
    const std::string from = d.ed.path;
    if (from.empty() || d.term) return notify("The tab has no file to copy");
    if (here && !is_remote(from)) return notify(base_name(from) + " is on this machine already");
    std::string typed;
    if (here) {
        const char* home = SDL_getenv("HOME");
        const std::string h = home && *home ? home : "/tmp";
        typed = (fs_kind(h + "/Downloads") == 2 ? "~/Downloads/" : "~/") + base_name(from);
    } else {
        std::string host, there;
        typed = split_remote(from, &host, &there) ? "ssh://" + host + "/~/" + base_name(from) : "ssh://";
    }
    find_open(kFindSave, typed);
    find_copy_for(from, here);
}

void App::copy_thread(std::function<void(std::stop_token)> work) {
    std::erase_if(copy_threads_, [](const CopyThread& c) { return c.ended->load(); });  // (each at its end: joined at once)
    auto ended = std::make_shared<std::atomic<bool>>(false);
    copy_threads_.push_back({ended, std::jthread([ended, work = std::move(work)](std::stop_token stop) {
                                 work(stop);
                                 ended->store(true);
                             })});
}

void App::copy_threads_end() {
    for (CopyThread& c : copy_threads_) c.thread.request_stop();
    copy_threads_.clear();  // (each joined: a copy stops between its parts, a folder's listing as it ends)
}

void App::copy_file(const std::string& from, const std::string& to) {
    if (from == to) return notify("A copy cannot be saved over its own file", kWarn);
    const bool changed = pane_->doc->ed.path == from && pane_->doc->ed.modified();
    ++copies_;
    copy_thread([this, from, to, changed](std::stop_token stop) {
        std::string why;
        const bool ok = fs_copy(from, to, &why, stop);  // (a part at a time: a file of gigabytes is not held here whole)
        {
            std::lock_guard lock(copy_mu_);
            if (ok) copy_said_.emplace_back("Saved a copy of " + base_name(from) + " as " + shown(to) + (changed ? " (as it was last saved)" : ""), kInfo);
            else if (!stop.stop_requested()) copy_said_.emplace_back("No copy of " + base_name(from) + " saved as " + shown(to) + ": " + why, kError);
        }
        --copies_;
        post_wake(Wake::kRemote);
    });
}

void App::host_run(const std::string& host, std::vector<std::string> argv, std::string cwd, std::function<void(int, const std::string&, const std::string&)> done) {
    if (host.empty()) return script_run(std::move(argv), std::move(cwd), std::move(done));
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
    *self = Engine::run(
        std::move(spec), [out, err](std::string_view line, Engine::Stream st) { (st == Engine::kErr ? *err : *out).append(line).push_back('\n'); },
        [this, out, err, done = std::move(done), self](const EngineExit& x) {
            const int code = x.started ? x.code : -1;
            if (code < 0 && !x.error.empty()) err->append(x.error);
            {
                std::lock_guard lock(later_mu_);
                later_.push_back([this, code, out, err, done, self] {
                    std::erase(host_runs_, *self);
                    self->reset();  // (it held itself, through this)
                    done(code, *out, *err);
                });
            }
            post_wake(Wake::kRemote);
        });
    host_runs_.push_back(*self);
}

void App::copy_sync() {
    std::vector<std::function<void()>> later;
    {
        std::lock_guard lock(later_mu_);
        later.swap(later_);
    }
    for (std::function<void()>& f : later) f();
    std::vector<std::pair<std::string, int>> said;
    {
        std::lock_guard lock(copy_mu_);
        said.swap(copy_said_);
    }
    for (const auto& [text, level] : said) notify(text, level);
}

}  // namespace blit
