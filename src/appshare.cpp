// Two blits editing the same files (share.hpp has the parts that know
// nothing of windows): live sharing, with no account and no server in
// between.
//
// The host: "Share this session…" listens, on a port of this machine's
// loopback (one the system gives, or one asked for), on a Unix socket, on
// every address of this machine (asked for, and said to be so), or for a
// machine reached with ssh (its loopback, through blit's agent there:
// forward.hpp's Reverse). Nothing listens before that, and the listener
// goes when sharing stops. The join string it prints (and copies) holds
// the address and a token made for this sharing alone; five wrong tokens
// and it listens no more. The token is never sent: a guest proves it, and
// everything after is sealed with keys made from it (share.hpp).
//
// A guest: "Join a shared session…" with that string. The host's open
// files come over the connection as tabs ("main.c · ada"); typing in one
// goes to the host, which applies each edit, transformed over those it has
// applied since the guest last heard (share_transform), and sends it on to
// everyone. Saving a copy asks the host to save its file. When the
// connection goes, the copies stay, read only, with a note.
//
// Presence: each one's cursor and selection is drawn in the others' views
// of the same file, with their name after the line in their colour, and
// one can follow another: the view goes to the file they are in and keeps
// their scroll, until the follower types or stops following.
//
// The host can show the terminal in front to the guests, read only: its
// text, sent again whenever it changes.

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>

#include "app.hpp"
#include "strutil.hpp"
#include "base64.hpp"
#include "forward.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "json.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "share.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "wake.hpp"

namespace blit {

namespace {

void wake() { post_wake(Wake::kShare); }

// The inks the participants' names are drawn in, by their number (the host 0).
constexpr u32 kShareInks[] = {kInkAccent, kInkAdded, kInkChanged, kInkDiagnostic + 2, kInkDiagnostic + 1, kInkDiagnostic};
u32 share_ink(u64 id) { return kShareInks[id % (sizeof kShareInks / sizeof kShareInks[0])]; }

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// Operations as JSON: [[at, del, "base64"], ...].
void put_ops(json::Writer& w, const ShareOps& ops) {
    w.key("ops").begin_array();
    for (const ShareOp& o : ops) w.begin_array().value(o.at).value(o.del).value(to_base64(o.ins)).end_array();
    w.end_array();
}
ShareOps get_ops(json::Value v) {
    ShareOps out;
    for (const json::Value o : v) {
        ShareOp op;
        op.at = static_cast<u64>(std::max<i64>(0, o.at(0).integer()));
        op.del = static_cast<u64>(std::max<i64>(0, o.at(1).integer()));
        op.ins = from_base64(o.at(2).str());
        if (op.del && !op.ins.empty()) {  // (one of each, in order: as share_ops makes them)
            out.push_back({op.at, op.del, {}});
            op.del = 0;
        }
        out.push_back(std::move(op));
    }
    return out;
}

// Whether the operations fit a text of `size` bytes, one after another.
bool ops_fit(u64 size, const ShareOps& ops) {
    for (const ShareOp& o : ops) {
        if (o.at > size || o.del > size - o.at) return false;
        size = size - o.del + o.ins.size();
    }
    return true;
}

// A place moved past an edit, as the editor moves its cursor.
void shift(u64& p, const ShareOp& o) {
    if (p >= o.at + o.del) p = p - o.del + o.ins.size();
    else if (p > o.at) p = o.at;
}

std::string my_name(const std::string& set) {
    if (!set.empty()) return set;
    for (const char* k : {"BLIT_SHARE_NAME", "USER", "LOGNAME"})
        if (const char* v = std::getenv(k); v && *v) return v;
    return "someone";
}

}  // namespace

// Told of every edit to a file shared (or a copy of one).
struct App::ShareListen final : EditListener {
    App* app = nullptr;
    u64 doc = 0;
    void on_edit(const TextEdit& e) override { app->share_edited(doc, e); }
};

struct App::ShareUi {
    enum Role : u8 { kNone, kHost, kGuest };
    Role role = kNone;
    std::string me;
    bool applying = false;  // (an edit of someone else's being applied here: not ours to send)
    bool hold = false;      // (the tests': what comes is left waiting, to make edits concurrent)

    // Someone in the session: the host's guests (each with its link), or,
    // at a guest, the host (0) and the other guests.
    struct Peer {
        u64 id = 0;
        std::string name;
        std::unique_ptr<ShareLink> link;
        // Where they are: the file (its number at the host; 0: none shared),
        // the cursor and the other end of the selection, the top line of
        // their view.
        u64 doc = 0, cursor = 0, anchor = 0, top = 0;
        bool moved = false;  // (since a follower last went with them)
    };
    std::vector<Peer> peers;
    Peer* peer(u64 id) {
        for (Peer& p : peers)
            if (p.id == id) return &p;
        return nullptr;
    }
    Peer* peer_named(const std::string& name) {
        for (Peer& p : peers)
            if (p.name == name) return &p;
        return nullptr;
    }

    // The host's.
    std::unique_ptr<ShareListener> listener;
    std::string token, join, where;  // the join string, and where it listens in words
    std::shared_ptr<Reverse> reverse;   // (shared over ssh: the port on that machine)
    bool reverse_said = false;
    u64 next_peer = 1;
    struct Shared {
        u64 doc = 0;  // the document's own id, which is its number in the session
        std::string name;
        ShareServerDoc ot;
        std::unique_ptr<ShareListen> listen;
        u64 rev = 0;  // its text's revision as last seen here: a change past the listener (read again from disk) is sent whole
    };
    std::vector<Shared> shared;
    Shared* shared_of(u64 doc) {
        for (Shared& s : shared)
            if (s.doc == doc) return &s;
        return nullptr;
    }
    u64 term_doc = 0, term_gen = ~0ull;  // the terminal shown to the guests

    // A guest's.
    std::unique_ptr<ShareLink> link;
    std::shared_ptr<Forward> forward;  // (joined through ssh)
    std::string host_name, ended;      // (ended: why the session went, once it has)
    u64 my_id = 0;
    bool welcomed = false;
    struct Copy {
        u64 sid = 0;  // its number at the host
        u64 doc = 0;  // the tab here
        std::string name;
        bool term = false;
        ShareClientDoc ot;
        std::unique_ptr<ShareListen> listen;
        u64 rev = 0;
    };
    std::vector<Copy> copies;
    Copy* copy_of_sid(u64 sid) {
        for (Copy& c : copies)
            if (c.sid == sid) return &c;
        return nullptr;
    }
    Copy* copy_of_doc(u64 doc) {
        for (Copy& c : copies)
            if (c.doc == doc) return &c;
        return nullptr;
    }

    // Both.
    u64 follow = ~0ull;  // the one followed
    u64 sent_doc = ~0ull, sent_cursor = 0, sent_anchor = 0, sent_top = 0;
    // The marks drawn this frame, a list for each view.
    std::vector<GridDeco> decos[kMaxViews];
    std::vector<GridNote> notes[kMaxViews];
    std::vector<std::vector<u32>> cells[kMaxViews];
};

// ---------------------------------------------------------------- messages

namespace {

std::string msg_doc(u64 id, const std::string& name, u64 v, std::string_view text, bool term = false) {
    json::Writer w;
    w.begin_object().member("t", "doc").member("id", id).member("name", name).member("v", v).member("text", to_base64(text));
    if (term) w.member("term", true);
    return w.end_object().out;
}

std::string msg_op_down(u64 id, u64 v, u64 from, const ShareOps& ops) {
    json::Writer w;
    w.begin_object().member("t", "op").member("id", id).member("v", v).member("from", from);
    put_ops(w, ops);
    return w.end_object().out;
}

std::string msg_op_up(u64 id, u64 base, const ShareOps& ops) {
    json::Writer w;
    w.begin_object().member("t", "op").member("id", id).member("base", base);
    put_ops(w, ops);
    return w.end_object().out;
}

std::string msg_simple(const char* t, u64 id) {
    json::Writer w;
    return w.begin_object().member("t", t).member("id", id).end_object().out;
}

std::string msg_peer(u64 id, const std::string& name) {
    json::Writer w;
    return w.begin_object().member("t", "peer").member("id", id).member("name", name).end_object().out;
}

std::string msg_at(u64 from, u64 doc, u64 cursor, u64 anchor, u64 top) {
    json::Writer w;
    return w.begin_object().member("t", "at").member("from", from).member("id", doc).member("cursor", cursor).member("anchor", anchor).member("top", top).end_object().out;
}

std::string msg_bye(const std::string& why) {
    json::Writer w;
    return w.begin_object().member("t", "bye").member("why", why).end_object().out;
}

}  // namespace

// ---------------------------------------------------------------- starting and stopping

// "Share this session…": how it is reached, chosen.
void App::share_pick() {
    if (share_ && share_->role == ShareUi::kHost) return notify("This session is shared already: " + share_->join + " (\"Copy the join string\" copies it again)");
    if (share_ && share_->role == ShareUi::kGuest) return notify("This is a guest in a shared session: leave it first", 1);
    std::vector<std::string> items = {
        "On this machine: 127.0.0.1, a port the system gives",
        "On this machine: 127.0.0.1, a port of your choosing\xE2\x80\xA6",
        "On this machine: a Unix socket (only your user can reach it)",
        "Over ssh: a port on another machine's loopback\xE2\x80\xA6",
        "On the local network: every address of this machine\xE2\x80\xA6",
    };
    find_choose_item("Share this session", std::move(items), [this](int i) {
        ShareHow how;
        if (i == 0) {
            share_start(how);
        } else if (i == 1) {
            find_choose(kFindInput, "Port to listen on (127.0.0.1)", {}, [this](const std::string& typed) {
                const int p = std::atoi(typed.c_str());
                if (p <= 0 || p > 65535) return notify("Not a port: " + typed, 1);
                ShareHow h;
                h.port = static_cast<u16>(p);
                share_start(h);
            });
        } else if (i == 2) {
            how.unix_socket = true;
            share_start(how);
        } else if (i == 3) {
            find_choose(kFindInput, "Share over ssh to (a host ssh knows)", {}, [this](const std::string& typed) {
                std::string host = typed;
                while (!host.empty() && host.back() == ' ') host.pop_back();
                while (!host.empty() && host.front() == ' ') host.erase(0, 1);
                if (host.empty()) return;
                ShareHow h;
                h.ssh = host;
                share_start(h);
            });
        } else if (i == 4) {
            if (!confirm("Listen on every address of this machine?\n\nAnyone who can reach it on the network can try to join. The token keeps them out, and five wrong ones stop the listening; what goes over the connection is encrypted with keys made from the token.", "Listen"))
                return;
            how.lan = true;
            share_start(how);
        }
    });
}

bool App::share_start(const ShareHow& how) {
    if (!share_) share_ = std::make_shared<ShareUi>();
    ShareUi& u = *share_;
    if (u.role == ShareUi::kHost) return notify("This session is shared already: " + u.join), false;
    if (u.role == ShareUi::kGuest) return notify("This is a guest in a shared session: leave it first", 1), false;
    // (What a session that ended left behind goes with it.)
    const std::shared_ptr<ShareUi> old = share_;
    share_ = std::make_shared<ShareUi>();
    ShareUi& s = *share_;
    s.me = my_name(cfg_.share_name);
    s.token = share_token();
    ShareListener::Options o;
    o.token = s.token;
    o.port = how.port;
    o.lan = how.lan;
    if (how.unix_socket) o.path = "-";  // (the listener makes the socket in a folder of its own)
    std::string why;
    s.listener = ShareListener::open(o, [] { wake(); }, &why);
    if (!s.listener) {
        share_ = old;
        notify("Cannot share: " + why, 1);
        return false;
    }
    s.role = ShareUi::kHost;
    ShareAddr a;
    a.token = s.token;
    if (how.unix_socket) {
        a.path = s.listener->path();
        s.where = "on a Unix socket only your user can reach";
    } else if (how.lan) {
        a.host = share_lan_address();
        if (a.host.empty()) a.host = "127.0.0.1";
        a.port = s.listener->port();
        s.where = "on every address of this machine, port " + std::to_string(a.port);
    } else {
        a.host = "127.0.0.1";
        a.port = s.listener->port();
        s.where = "on 127.0.0.1:" + std::to_string(a.port) + " (this machine only)";
    }
    s.join = a.text();
    if (!how.ssh.empty()) {  // the join string is one for that machine, once its port listens
        if (how.unix_socket) return notify("Sharing over ssh needs a port here, not a socket", 1), share_stop(), false;
        s.join.clear();
        s.reverse = Reverse::open(how.ssh, 0, "127.0.0.1:" + std::to_string(s.listener->port()));
        s.reverse->told = [] { wake(); };
        s.where = "on " + how.ssh + "'s loopback (through ssh)";
        notify("Sharing: waiting for " + how.ssh + " to listen\xE2\x80\xA6");
    } else {
        clip_set(s.join);
        notify("Sharing " + s.where + ". Join string (copied): " + s.join);
    }
    share_tick();  // (the files open now are shared)
    dirty_ = true;
    return true;
}

void App::share_copy_join() {
    if (!share_ || share_->role != ShareUi::kHost) return notify("Nothing is shared");
    if (share_->join.empty()) return notify("The join string is not known yet: waiting for the other machine to listen");
    clip_set(share_->join);
    notify("Copied the join string: " + share_->join);
}

std::string App::share_join_string() const { return share_ && share_->role == ShareUi::kHost ? share_->join : std::string(); }

void App::share_join_pick() {
    if (share_ && share_->role != ShareUi::kNone) return notify(share_->role == ShareUi::kHost ? "This session is shared: stop sharing first" : "This is a guest in a shared session already", 1);
    std::string typed;
    const std::string clip = clip_get();
    ShareAddr a;
    std::string why;
    std::string_view c = clip;
    if (c.starts_with("ssh://")) c = c.substr(c.find('/', 6) == std::string_view::npos ? c.size() : c.find('/', 6) + 1);
    if (!clip.empty() && clip.size() < 300 && share_parse(c, &a, &why)) typed = clip;  // (the string just copied, offered)
    find_choose(kFindInput, "Join string (HOST:PORT#TOKEN, unix:/path#TOKEN, ssh://HOST/PORT#TOKEN)", typed, [this](const std::string& j) {
        if (!j.empty()) share_join(j);
    });
}

bool App::share_join(const std::string& join) {
    if (share_ && share_->role != ShareUi::kNone) return notify("Already in a shared session", 1), false;
    std::string rest = join;
    while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\n')) rest.pop_back();
    while (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
    std::string ssh;
    if (rest.starts_with("ssh://")) {  // ssh://HOST/PORT#TOKEN: the port on that machine's loopback, reached through ssh
        const size_t slash = rest.find('/', 6);
        if (slash == std::string::npos) return notify("Not a join string: " + join, 1), false;
        ssh = rest.substr(6, slash - 6);
        rest = rest.substr(slash + 1);
        if (!rest.empty() && rest.find(':') == std::string::npos) rest = "127.0.0.1:" + rest;
    }
    ShareAddr a;
    std::string why;
    if (!share_parse(rest, &a, &why)) return notify("Not a join string: " + why, 1), false;
    std::shared_ptr<Forward> fwd;
    if (!ssh.empty()) {
        if (!a.path.empty()) return notify("A Unix socket cannot be reached through ssh here", 1), false;
        fwd = Forward::open(ssh, a.host + ":" + std::to_string(a.port), 0, &why);
        if (!fwd) return notify("Cannot reach " + ssh + ": " + why, 1), false;
        a.host = "127.0.0.1";
        a.port = fwd->port();
    }
    const int fd = share_dial(a, &why);
    if (fd < 0) return notify("Cannot join " + (ssh.empty() ? a.text().substr(0, a.text().rfind('#')) : ssh) + ": " + why, 1), false;
    share_ = std::make_shared<ShareUi>();
    ShareUi& s = *share_;
    s.role = ShareUi::kGuest;
    s.me = my_name(cfg_.share_name);
    s.forward = std::move(fwd);
    s.link = std::make_unique<ShareLink>(fd, a.token, [] { wake(); });
    json::Writer w;
    w.begin_object().member("t", "hello").member("name", s.me).end_object();
    s.link->send(w.out);
    notify("Joining\xE2\x80\xA6");
    dirty_ = true;
    return true;
}

// Sharing stopped (the host: every guest told, the listener gone) or the
// session left (a guest: the copies stay, read only).
void App::share_stop() {
    if (!share_ || share_->role == ShareUi::kNone) return notify("Nothing is shared, and no session joined");
    ShareUi& s = *share_;
    if (s.role == ShareUi::kHost) {
        for (ShareUi::Peer& p : s.peers)
            if (p.link) {
                p.link->send(msg_bye("the host stopped sharing"));
                p.link->close();
            }
        for (ShareUi::Shared& sh : s.shared)
            if (Doc* d = find_doc(sh.doc)) d->ed.unlisten(sh.listen.get());
        const size_t n = s.peers.size();
        share_ = std::make_shared<ShareUi>();  // (the listener closed, the links ended)
        script_user_event("ShareEnded", "stopped");
        notify(n ? "Stopped sharing; " + std::to_string(n) + (n == 1 ? " guest was" : " guests were") + " told" : "Stopped sharing: nothing listens now");
    } else {
        if (s.link) {
            s.link->send(msg_bye("left"));
            s.link->close();
        }
        s.ended = "left";
        for (ShareUi::Copy& c : s.copies)
            if (Doc* d = find_doc(c.doc)) {
                d->ed.unlisten(c.listen.get());
                d->read_only = true;
                d->title += " (left)";
            }
        const std::string host = s.host_name;
        share_ = std::make_shared<ShareUi>();
        script_user_event("ShareEnded", "left");
        notify("Left the session" + (host.empty() ? std::string() : " shared by " + host) + ": its files are read only here");
    }
    dirty_ = true;
}

// ---------------------------------------------------------------- the host's files

namespace {

bool session_file(const Doc& d) {
    return !d.ed.path.empty() && d.title.empty() && !d.term && !d.prof && !d.md && !d.image && !d.pdf && !d.table && !d.wave && !d.hex && !d.nb && !d.sch && !d.trace &&
           !d.asmv && !d.dired && !d.merge && !d.rebase && !d.gitview && !d.loading && !d.settings;
}

}  // namespace

// Each turn: the host's files open now shared (and those closed taken
// away), a file read again sent whole, the terminal shown sent again if it
// changed; where this one is in the text sent if it moved; a follower's
// view taken along.
void App::share_tick() {
    if (!share_ || share_->role == ShareUi::kNone) return;
    ShareUi& s = *share_;
    auto broadcast = [&](const std::string& m) {
        for (ShareUi::Peer& p : s.peers)
            if (p.link) p.link->send(m);
    };
    if (s.role == ShareUi::kHost) {
        const std::string root = build_root();
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) {
                if (!session_file(*d)) continue;
                if (ShareUi::Shared* sh = s.shared_of(d->id)) {
                    if (sh->rev != d->ed.revision()) {  // (its text changed past the listener: read again from disk)
                        sh->ot.reset(sh->ot.version + 1);
                        sh->rev = d->ed.revision();
                        broadcast(msg_doc(sh->doc, sh->name, sh->ot.version, d->ed.buf.text(0, d->ed.buf.size())));
                    }
                    continue;
                }
                ShareUi::Shared sh;
                sh.doc = d->id;
                const std::string full = is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path);
                sh.name = !root.empty() && full.starts_with(root + "/") ? full.substr(root.size() + 1) : leaf(full);
                sh.listen = std::make_unique<ShareListen>();
                sh.listen->app = this;
                sh.listen->doc = d->id;
                d->ed.listen(sh.listen.get());
                sh.rev = d->ed.revision();
                broadcast(msg_doc(sh.doc, sh.name, 0, d->ed.buf.text(0, d->ed.buf.size())));
                s.shared.push_back(std::move(sh));
            }
        std::erase_if(s.shared, [&](ShareUi::Shared& sh) {
            Doc* d = find_doc(sh.doc);
            if (d && session_file(*d)) return false;
            if (d) d->ed.unlisten(sh.listen.get());
            broadcast(msg_simple("close", sh.doc));
            return true;
        });
        // The terminal shown: its text, when it has changed.
        if (s.term_doc) {
            Doc* t = find_doc(s.term_doc);
            if (!t || !t->term) {
                broadcast(msg_simple("close", s.term_doc));
                s.term_doc = 0;
            } else {
                TermLines tl;
                if (term_lines(*t, &tl) && tl.gen != s.term_gen) {
                    s.term_gen = tl.gen;
                    std::string text = std::move(tl.text);
                    constexpr size_t kMost = 256 * 1024;  // (the last of it: what a guest needs to see)
                    if (text.size() > kMost) {
                        const size_t cut = text.find('\n', text.size() - kMost);
                        text.erase(0, cut == std::string::npos ? text.size() - kMost : cut + 1);
                    }
                    broadcast(msg_doc(s.term_doc, t->title.empty() ? "Terminal" : t->title, 0, text, true));
                }
            }
        }
    } else {
        for (ShareUi::Copy& c : s.copies)
            if (Doc* d = find_doc(c.doc); d && !c.term && d->ed.modified()) d->ed.mark_clean();  // (its saving is the host's)
    }
    // Where this one is: the file in front, if it is one of the session's.
    if (pane_ && pane_->doc && font_) {
        const Doc& d = *pane_->doc;
        u64 sid = 0;
        if (s.role == ShareUi::kHost && s.shared_of(d.id)) sid = d.id;
        if (s.role == ShareUi::kGuest)
            if (const ShareUi::Copy* c = s.copy_of_doc(d.id); c && !c->term) sid = c->sid;
        const u64 top = line_of_row(static_cast<u64>(std::max(0.0, pane_->target_y) / std::max(1, text_ch())));
        const u64 cur = sid ? d.ed.cursor() : 0, anc = sid ? d.ed.anchor() : 0, tp = sid ? top : 0;
        if (sid != s.sent_doc || cur != s.sent_cursor || anc != s.sent_anchor || tp != s.sent_top) {
            s.sent_doc = sid, s.sent_cursor = cur, s.sent_anchor = anc, s.sent_top = tp;
            if (s.role == ShareUi::kHost) broadcast(msg_at(0, sid, cur, anc, tp));
            else if (s.link && s.welcomed) s.link->send(msg_at(s.my_id, sid, cur, anc, tp));
        }
    }
}

// Following someone: to the file they are in, at their scroll, each time
// they have moved (between frames, never while one is laid out).
void App::share_follow_step() {
    if (!share_ || share_->follow == ~0ull || !font_) return;
    ShareUi& s = *share_;
    ShareUi::Peer* p = s.peer(s.follow);
    if (!p) {
        s.follow = ~0ull;
        return;
    }
    if (!p->moved || !p->doc) return;
    p->moved = false;
    const ShareUi::Copy* c = s.role == ShareUi::kGuest ? s.copy_of_sid(p->doc) : nullptr;
    const u64 local = s.role == ShareUi::kHost ? p->doc : c ? c->doc : 0;
    Pane* where = nullptr;
    size_t at = 0;
    if (!local || !find_doc(local, &where, &at)) return;
    if (where != pane_) focus_pane(where);
    if (pane_->tab != at) tab_show(at);
    const double y = static_cast<double>(row_of_line(p->top)) * text_ch();
    pane_->target_y = pane_->scroll_y = std::clamp(y, 0.0, std::max(0.0, max_scroll_y()));
    dirty_ = true;
}

// An edit to a shared file (or a guest's copy of one): sent, unless it was
// one of someone else's being applied here.
void App::share_edited(u64 doc, const TextEdit& e) {
    if (!share_) return;
    ShareUi& s = *share_;
    Doc* d = find_doc(doc);
    if (!d) return;
    const ShareOps ops = share_ops(e.start, e.old_end - e.start, d->ed.buf.text(e.start, e.new_end - e.start));
    if (s.role == ShareUi::kHost) {
        ShareUi::Shared* sh = s.shared_of(doc);
        if (!sh) return;
        sh->rev = d->ed.revision() + 1;  // (the editor counts this edit once its listeners have heard)
        if (s.applying) return;
        const u64 v = sh->ot.version + 1;
        const std::string m = msg_op_down(doc, v, 0, ops);
        for (ShareUi::Peer& p : s.peers)
            if (p.link) p.link->send(m);
        sh->ot.commit(ops);
        for (ShareUi::Peer& p : s.peers)
            if (p.doc == doc)
                for (const ShareOp& o : ops) shift(p.cursor, o), shift(p.anchor, o);
    } else if (s.role == ShareUi::kGuest) {
        ShareUi::Copy* c = s.copy_of_doc(doc);
        if (!c || c->term) return;
        c->rev = d->ed.revision() + 1;
        if (s.applying) return;
        c->ot.local(ops);
        for (ShareUi::Peer& p : s.peers)
            if (p.doc == c->sid)
                for (const ShareOp& o : ops) shift(p.cursor, o), shift(p.anchor, o);
        s.follow = ~0ull;  // (typing here: no longer following)
        u64 base = 0;
        ShareOps out;
        if (s.link && c->ot.to_send(&base, &out)) s.link->send(msg_op_up(c->sid, base, out));
    }
}

// ---------------------------------------------------------------- messages taken in

void App::share_sync() {
    if (!share_) return;
    ShareUi& s = *share_;
    if (s.hold) return share_tick();
    auto apply = [&](Doc& d, u64 sid, const ShareOps& ops) {
        s.applying = true;
        for (const ShareOp& o : ops) d.ed.apply_remote(o.at, o.del, o.ins);
        s.applying = false;
        for (ShareUi::Peer& p : s.peers)
            if (p.doc == sid)
                for (const ShareOp& o : ops) shift(p.cursor, o), shift(p.anchor, o);
        dirty_ = true;
    };
    if (s.role == ShareUi::kHost) {
        if (s.listener) {
            for (ShareListener::Guest& g : s.listener->take()) {
                ShareUi::Peer p;
                p.id = s.next_peer++;
                p.name = g.name.empty() ? "guest " + std::to_string(p.id) : g.name;
                while (p.name == s.me || s.peer_named(p.name)) p.name += "'";  // (two of one name told apart)
                p.link = std::make_unique<ShareLink>(g.fd, g.keys, std::move(g.rest), [] { wake(); });
                json::Writer w;
                w.begin_object().member("t", "welcome").member("you", p.id).member("name", p.name).member("host", s.me).end_object();
                p.link->send(w.out);
                for (const ShareUi::Peer& o : s.peers) {
                    p.link->send(msg_peer(o.id, o.name));
                    if (o.doc) p.link->send(msg_at(o.id, o.doc, o.cursor, o.anchor, o.top));
                    if (o.link) o.link->send(msg_peer(p.id, p.name));
                }
                for (const ShareUi::Shared& sh : s.shared)
                    if (const Doc* d = find_doc(sh.doc)) p.link->send(msg_doc(sh.doc, sh.name, sh.ot.version, d->ed.buf.text(0, d->ed.buf.size())));
                if (s.sent_doc != ~0ull) p.link->send(msg_at(0, s.sent_doc, s.sent_cursor, s.sent_anchor, s.sent_top));
                s.term_gen = ~0ull;  // (the terminal shown sent again, to the new one too)
                notify(p.name + " joined");
                script_user_event("ShareJoined", p.name);
                s.peers.push_back(std::move(p));
            }
            if (s.listener->refused()) {
                s.listener.reset();
                notify("No longer listening: " + std::to_string(kShareMaxBad) + " connections gave a wrong token. Those joined stay; share again for a new token.", 1);
            }
        }
        if (s.reverse) {
            for (const std::string& e : s.reverse->take_errors()) notify(e, 1);
            if (s.reverse->state() == "listening" && !s.reverse_said && s.reverse->bound()) {
                s.reverse_said = true;
                ShareAddr a;
                a.host = "127.0.0.1";
                a.port = s.reverse->bound();
                a.token = s.token;
                s.join = a.text();
                clip_set(s.join);
                notify("Sharing " + s.where + ". Join string there (copied): " + s.join);
            } else if (s.reverse->state() == "failed") {
                s.reverse.reset();
                notify("Sharing over ssh failed: stopped sharing", 1);
                share_stop();
                return;
            }
        }
        for (ShareUi::Peer& p : s.peers) {
            if (!p.link) continue;
            for (const std::string& line : p.link->take()) {
                json::Doc j;
                if (!j.parse(line)) continue;
                const json::Value m = j.root();
                const std::string_view t = m["t"].str();
                const u64 sid = static_cast<u64>(m["id"].integer());
                ShareUi::Shared* sh = s.shared_of(sid);
                Doc* d = sh ? find_doc(sid) : nullptr;
                if (t == "op") {
                    if (!sh || !d) continue;
                    ShareOps ops = get_ops(m["ops"]);
                    const u64 base = static_cast<u64>(m["base"].integer());
                    if (!sh->ot.receive(base, ops) || !ops_fit(d->ed.buf.size(), ops)) {  // (too old to place, or not of this text: the file sent whole)
                        p.link->send(msg_doc(sid, sh->name, sh->ot.version, d->ed.buf.text(0, d->ed.buf.size())));
                        continue;
                    }
                    apply(*d, sid, ops);
                    const u64 v = sh->ot.version + 1;
                    json::Writer w;
                    p.link->send(w.begin_object().member("t", "ack").member("id", sid).member("v", v).end_object().out);
                    const std::string down = msg_op_down(sid, v, p.id, ops);
                    for (ShareUi::Peer& o : s.peers)
                        if (&o != &p && o.link) o.link->send(down);
                    sh->ot.commit(std::move(ops));
                } else if (t == "resync") {
                    if (sh && d) p.link->send(msg_doc(sid, sh->name, sh->ot.version, d->ed.buf.text(0, d->ed.buf.size())));
                } else if (t == "at") {
                    p.doc = s.shared_of(sid) ? sid : 0;
                    p.cursor = static_cast<u64>(m["cursor"].integer());
                    p.anchor = static_cast<u64>(m["anchor"].integer());
                    p.top = static_cast<u64>(m["top"].integer());
                    p.moved = true;
                    const std::string at = msg_at(p.id, p.doc, p.cursor, p.anchor, p.top);
                    for (ShareUi::Peer& o : s.peers)
                        if (&o != &p && o.link) o.link->send(at);
                    dirty_ = true;
                } else if (t == "save") {
                    if (!sh || !d) continue;
                    save_docs({sid});
                    if (Doc* after = find_doc(sid); after && !after->ed.modified()) {
                        notify(p.name + " saved " + sh->name);
                        p.link->send(msg_simple("saved", sid));
                    }
                } else if (t == "bye") {
                    p.link->close();
                }
            }
        }
        // Those gone: the others told.
        std::erase_if(s.peers, [&](ShareUi::Peer& p) {
            if (!p.link || !p.link->gone()) return false;
            const std::string why = p.link->why();
            notify(p.name + (why == "closed" || why == "closed by the other end" ? " left" : " left (" + why + ")"));
            script_user_event("ShareLeft", p.name);
            for (ShareUi::Peer& o : s.peers)
                if (&o != &p && o.link && !o.link->gone()) o.link->send(msg_simple("gone", p.id));
            if (s.follow == p.id) s.follow = ~0ull;
            dirty_ = true;
            return true;
        });
    } else if (s.role == ShareUi::kGuest && s.link) {
        for (const std::string& line : s.link->take()) {
            json::Doc j;
            if (!j.parse(line)) continue;
            const json::Value m = j.root();
            const std::string_view t = m["t"].str();
            const u64 sid = static_cast<u64>(m["id"].integer());
            ShareUi::Copy* c = s.copy_of_sid(sid);
            Doc* d = c ? find_doc(c->doc) : nullptr;
            if (t == "welcome") {
                s.welcomed = true;
                s.my_id = static_cast<u64>(m["you"].integer());
                s.host_name = std::string(m["host"].str());
                if (const std::string_view given = m["name"].str(); !given.empty()) s.me = std::string(given);
                ShareUi::Peer h;
                h.id = 0;
                h.name = s.host_name;
                s.peers.push_back(std::move(h));
                s.sent_doc = ~0ull;  // (where this one is: said again, now that it can be)
                notify("Joined the session shared by " + s.host_name);
                script_user_event("ShareJoined", s.me);
            } else if (t == "doc") {
                const std::string text = from_base64(m["text"].str());
                const u64 v = static_cast<u64>(m["v"].integer());
                const std::string name(m["name"].str());
                const bool term = m["term"].boolean();
                if (c && !d) {  // (its tab was closed here: taken again)
                    std::erase_if(s.copies, [&](const ShareUi::Copy& x) { return x.sid == sid; });
                    c = nullptr;
                }
                if (c) {  // sent whole again: what was typed here and not taken is lost
                    Pane* where = nullptr;
                    find_doc(d->id, &where);
                    s.applying = true;
                    if (term || !where) {  // (a terminal's text: kept at its end if it was there)
                        const Editor::Caret was = d->ed.caret();
                        const bool at_end = d->ed.cursor() == d->ed.buf.size();
                        d->ed.open_bytes({}, text);
                        if (at_end) d->ed.doc_end(false);
                        else d->ed.set_caret(was);
                    } else {
                        reread(*where, *d, &text);  // (its colours made again, the cursor kept on its line)
                    }
                    s.applying = false;
                    d->ed.mark_saved();
                    c->ot.reset(v);
                    c->rev = d->ed.revision();
                    dirty_ = true;
                    continue;
                }
                Pane* const back = pane_;
                const bool first = s.copies.empty();
                Doc* nd = add_doc(pane_->docs.size());
                nd->title = name + " \xC2\xB7 " + s.host_name;
                nd->ed.open_bytes({}, text);
                nd->ed.mark_saved();
                if (term) {
                    nd->read_only = true;
                    nd->no_numbers = true;
                    nd->ed.doc_end(false);
                } else {
                    nd->lang = Syntax::language_for(name, text.substr(0, std::min<size_t>(text.size(), text.find('\n'))), cfg_.grammars);
                }
                ShareUi::Copy cp;
                cp.sid = sid;
                cp.doc = nd->id;
                cp.name = name;
                cp.term = term;
                cp.ot.reset(v);
                if (!term) {
                    cp.listen = std::make_unique<ShareListen>();
                    cp.listen->app = this;
                    cp.listen->doc = nd->id;
                    nd->ed.listen(cp.listen.get());
                }
                cp.rev = nd->ed.revision();
                s.copies.push_back(std::move(cp));
                if (first || term) {
                    for (size_t i = 0; i < back->docs.size(); ++i)
                        if (back->docs[i].get() == nd) tab_show(i);
                }
                dirty_ = true;
            } else if (t == "op") {
                if (!c || !d) continue;
                const u64 v = static_cast<u64>(m["v"].integer());
                if (v != c->ot.version + 1) {
                    s.link->send(msg_simple("resync", sid));
                    continue;
                }
                const ShareOps ops = c->ot.remote(v, get_ops(m["ops"]));
                if (!ops_fit(d->ed.buf.size(), ops)) {
                    s.link->send(msg_simple("resync", sid));
                    continue;
                }
                apply(*d, sid, ops);
            } else if (t == "ack") {
                if (!c || !d) continue;
                c->ot.ack(static_cast<u64>(m["v"].integer()));
                u64 base = 0;
                ShareOps out;
                if (c->ot.to_send(&base, &out)) s.link->send(msg_op_up(sid, base, out));
            } else if (t == "close") {
                if (!c) continue;
                if (d) {
                    if (c->listen) d->ed.unlisten(c->listen.get());
                    d->read_only = true;
                    d->title += " (closed)";
                }
                std::erase_if(s.copies, [&](const ShareUi::Copy& x) { return x.sid == sid; });
                dirty_ = true;
            } else if (t == "peer") {
                ShareUi::Peer p;
                p.id = sid;
                p.name = std::string(m["name"].str());
                if (!s.peer(p.id)) {
                    if (s.welcomed) notify(p.name + " joined"), script_user_event("ShareJoined", p.name);
                    s.peers.push_back(std::move(p));
                }
            } else if (t == "gone") {
                if (ShareUi::Peer* p = s.peer(sid)) notify(p->name + " left"), script_user_event("ShareLeft", p->name);
                if (s.follow == sid) s.follow = ~0ull;
                std::erase_if(s.peers, [&](const ShareUi::Peer& p) { return p.id == sid; });
                dirty_ = true;
            } else if (t == "at") {
                ShareUi::Peer* p = s.peer(static_cast<u64>(m["from"].integer()));
                if (!p) continue;
                p->doc = sid;
                p->cursor = static_cast<u64>(m["cursor"].integer());
                p->anchor = static_cast<u64>(m["anchor"].integer());
                p->top = static_cast<u64>(m["top"].integer());
                p->moved = true;
                dirty_ = true;
            } else if (t == "saved") {
                if (c) notify(s.host_name + " saved " + c->name);
            } else if (t == "bye") {
                s.ended = std::string(m["why"].str());
            }
        }
        if (s.link->gone()) {  // the session is over here: the copies stay, read only
            std::string why = s.ended.empty() ? s.link->why() : s.ended;
            if (!s.welcomed && why.empty()) why = "refused";
            for (ShareUi::Copy& c : s.copies)
                if (Doc* d = find_doc(c.doc)) {
                    if (c.listen) d->ed.unlisten(c.listen.get());
                    d->read_only = true;
                    d->title += " (disconnected)";
                }
            const std::string host = s.host_name;
            const bool was = s.welcomed;
            share_ = std::make_shared<ShareUi>();
            share_->ended = why;
            if (was) notify("The session shared by " + host + " ended (" + why + "): its files are read only here, as they were", 1);
            else notify("Could not join: " + why, 1);
            script_user_event("ShareEnded", why);
            dirty_ = true;
            return;
        }
    }
    share_follow_step();
    share_tick();
}

// ---------------------------------------------------------------- following, the terminal, saving

void App::share_follow_pick() {
    if (!share_ || share_->role == ShareUi::kNone) return notify("Not in a shared session");
    std::vector<std::string> items;
    std::vector<std::string> names;
    for (const ShareUi::Peer& p : share_->peers) {
        items.push_back(p.name + (p.id == 0 && share_->role == ShareUi::kGuest ? "  (the host)" : "") + (share_->follow == p.id ? "  (followed now)" : ""));
        names.push_back(p.name);
    }
    if (share_->follow != ~0ull) {
        items.push_back("Stop following");
        names.push_back({});
    }
    if (items.empty()) return notify("No one else is in the session yet");
    find_choose_item("Follow", std::move(items), [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) share_follow(names[static_cast<size_t>(i)]);
    });
}

void App::share_follow(const std::string& name) {
    if (!share_ || share_->role == ShareUi::kNone) return notify("Not in a shared session");
    if (name.empty()) {
        share_->follow = ~0ull;
        return notify("No longer following");
    }
    ShareUi::Peer* p = share_->peer_named(name);
    if (!p) return notify("No one named " + name + " is in the session", 1);
    share_->follow = p->id;
    p->moved = true;
    notify("Following " + p->name + " (typing, or \"Follow someone in the session\xE2\x80\xA6\" again, stops it)");
    share_follow_step();
}

void App::share_term() {
    if (!share_ || share_->role != ShareUi::kHost) return notify("Share this session first: the terminal is shown to its guests");
    ShareUi& s = *share_;
    if (s.term_doc && (!pane_->doc->term || pane_->doc->id == s.term_doc)) {
        for (ShareUi::Peer& p : s.peers)
            if (p.link) p.link->send(msg_simple("close", s.term_doc));
        s.term_doc = 0;
        return notify("The terminal is no longer shown to the guests");
    }
    if (!pane_->doc->term) return notify("Show the terminal to share in front first", 1);
    if (s.term_doc)
        for (ShareUi::Peer& p : s.peers)
            if (p.link) p.link->send(msg_simple("close", s.term_doc));
    s.term_doc = pane_->doc->id;
    s.term_gen = ~0ull;
    notify("The terminal is shown to the guests, read only: what it prints, not what is typed");
    share_tick();
}

bool App::share_owned(const Doc& d) const {
    if (!share_ || share_->role != ShareUi::kGuest) return false;
    for (const ShareUi::Copy& c : share_->copies)
        if (c.doc == d.id) return true;
    return false;
}

bool App::share_save(Doc& d) {
    if (!share_owned(d)) return false;
    ShareUi::Copy* c = share_->copy_of_doc(d.id);
    if (!c || c->term || !share_->link) return true;
    share_->link->send(msg_simple("save", c->sid));
    notify("Asked " + share_->host_name + " to save " + c->name);
    return true;
}

// ---------------------------------------------------------------- the others, drawn

// In each view of a file of the session: the others there, each a caret
// with what they have selected, and their names after the line their
// cursor is on, each in their colour.
void App::share_marks(FrameDesc& fd) {
    if (!share_ || share_->role == ShareUi::kNone) return;
    share_tick();
    ShareUi& s = *share_;
    if (s.peers.empty() || !font_) return;
    Font& font = *font_;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* d = find_doc(g.doc);
        if (!d) continue;
        u64 sid = 0;
        if (s.role == ShareUi::kHost && s.shared_of(d->id)) sid = d->id;
        if (s.role == ShareUi::kGuest)
            if (const ShareUi::Copy* c = s.copy_of_doc(d->id); c && !c->term) sid = c->sid;
        if (!sid) continue;
        std::vector<GridDeco>& decos = s.decos[vi];
        std::vector<GridNote>& notes = s.notes[vi];
        std::vector<std::vector<u32>>& cells = s.cells[vi];
        decos.assign(g.decos.begin(), g.decos.end());
        notes.assign(g.notes.begin(), g.notes.end());
        cells.clear();
        const Editor& ed = d->ed;
        const Buffer& b = ed.buf;
        const u64 n = b.size();
        // The names on each line, in the order the others came.
        std::vector<std::pair<u64, std::vector<const ShareUi::Peer*>>> lines;
        bool any = false;
        for (const ShareUi::Peer& p : s.peers) {
            if (p.doc != sid) continue;
            const u64 cur = std::min(p.cursor, n), anc = std::min(p.anchor, n);
            const u64 lo = std::min(cur, anc), hi = std::max(cur, anc);
            if (hi > lo) {
                const u64 l0 = b.line_of(lo), l1 = b.line_of(hi);
                for (u64 l = std::max(l0, g.top_line); l <= l1 && l < g.bottom(); ++l) {
                    const u32 c0 = l == l0 ? ed.col_between(b.line_start(l), lo) : 0;
                    const u32 c1 = l == l1 ? ed.col_between(b.line_start(l), hi) : ed.col_between(b.line_start(l), ed.line_end(l)) + 1;
                    if (c1 > c0) decos.push_back({l, c0, c1, kDecoMatch});
                }
            }
            const u64 line = b.line_of(cur);
            if (line < g.top_line || line >= g.bottom()) continue;
            const u32 col = ed.col_between(b.line_start(line), cur);
            decos.push_back({line, col, col + 1, kDecoCaret});
            auto it = std::ranges::find_if(lines, [&](const auto& x) { return x.first == line; });
            if (it == lines.end()) lines.push_back({line, {&p}});
            else it->second.push_back(&p);
            any = true;
        }
        if (!any && decos.size() == g.decos.size()) continue;
        for (const auto& [line, who] : lines) {
            std::string all = "\xE2\x97\x82";  // ◂
            for (const ShareUi::Peer* p : who) all += " " + p->name;
            TextBox box;
            box.resize(std::min<u32>(width_of(all), 60), 1);
            u32 col = put(box, font, 0, 0, "\xE2\x97\x82", ink::kMuted);
            for (const ShareUi::Peer* p : who) col = put(box, font, 0, col + 1, p->name, Ink{share_ink(p->id), Font::kBold});
            cells.push_back(std::move(box.cells));
            u32 at = ed.col_between(b.line_start(line), ed.line_end(line)) + 2;
            for (const GridNote& o : g.notes)  // (after any other note on the line)
                if (o.line == line && o.row < 0) at = std::max(at, o.col + o.count + 2);
            notes.push_back({line, at, nullptr, static_cast<u32>(cells.back().size())});
        }
        for (size_t k = 0, m = 0; k < notes.size(); ++k)
            if (k >= g.notes.size()) notes[k].cells = cells[m++].data();
        std::ranges::stable_sort(notes, [](const GridNote& x, const GridNote& y) { return x.line < y.line; });
        g.decos = decos;
        g.notes = notes;
    }
}

// ---------------------------------------------------------------- words for the status bar and the tests

std::string App::share_word() const {
    if (!share_) return {};
    const ShareUi& s = *share_;
    if (s.role == ShareUi::kHost) {
        const size_t n = s.peers.size();
        return "Sharing" + (n ? " \xC2\xB7 " + std::to_string(n) + (n == 1 ? " guest" : " guests") : std::string());
    }
    if (s.role == ShareUi::kGuest) return s.welcomed ? "Joined " + s.host_name : "Joining\xE2\x80\xA6";
    return {};
}

std::string App::share_dump() {
    share_sync();
    if (!share_ || share_->role == ShareUi::kNone) return share_ && !share_->ended.empty() ? "ended: " + share_->ended : "none";
    ShareUi& s = *share_;
    std::string out;
    auto name_of = [&](u64 sid) -> std::string {
        if (s.role == ShareUi::kHost) {
            const ShareUi::Shared* sh = s.shared_of(sid);
            return sh ? sh->name : "?";
        }
        const ShareUi::Copy* c = s.copy_of_sid(sid);
        return c ? c->name : "?";
    };
    if (s.role == ShareUi::kHost) out = "host " + s.me + (s.listener ? "" : " (not listening)") + (s.reverse ? s.join.empty() ? " (over ssh: waiting)" : " (over ssh: " + s.join + ")" : "");
    else out = "guest " + s.me + " of " + (s.welcomed ? s.host_name : "(joining)");
    out += " | peers:";
    for (const ShareUi::Peer& p : s.peers) {
        out += " " + p.name;
        if (p.doc) out += "@" + name_of(p.doc) + ":" + std::to_string(p.cursor) + (p.anchor != p.cursor ? "-" + std::to_string(p.anchor) : "") + " top " + std::to_string(p.top);
    }
    out += " | files:";
    if (s.role == ShareUi::kHost) {
        for (const ShareUi::Shared& sh : s.shared) out += " " + sh.name + " v" + std::to_string(sh.ot.version);
        if (s.term_doc) out += " | terminal shown";
    } else {
        for (const ShareUi::Copy& c : s.copies) out += " " + c.name + (c.term ? " (terminal)" : " v" + std::to_string(c.ot.version) + (c.ot.awaiting || !c.ot.buffer.empty() ? " (sending)" : ""));
    }
    if (s.follow != ~0ull)
        if (const ShareUi::Peer* p = s.peer(s.follow)) out += " | following " + p->name;
    if (s.sent_doc && s.sent_doc != ~0ull) out += " | here: " + name_of(s.sent_doc) + ":" + std::to_string(s.sent_cursor) + " top " + std::to_string(s.sent_top);
    return out;
}

// A shared file's text here, its lines joined by "|" (the host's file, or a guest's copy).
std::string App::share_file_text(const std::string& name) {
    share_sync();
    if (!share_) return "no session";
    const Doc* d = nullptr;
    if (share_->role == ShareUi::kHost) {
        for (const ShareUi::Shared& sh : share_->shared)
            if (sh.name == name) d = find_doc(sh.doc);
    } else {
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& x : p->docs)
                if (x->title.starts_with(name + " \xC2\xB7 ")) d = x.get();
    }
    if (!d) return "no " + name;
    std::string t = d->ed.buf.text(0, d->ed.buf.size());
    std::ranges::replace(t, '\n', '|');
    return t + (d->read_only ? " (read only)" : "");
}

void App::share_state(std::string* role, std::string* join, std::string* host, std::vector<std::string>* peers, std::vector<std::string>* files) const {
    const ShareUi* s = share_.get();
    *role = !s || s->role == ShareUi::kNone ? "none" : s->role == ShareUi::kHost ? "host" : "guest";
    if (!s) return;
    *join = s->role == ShareUi::kHost ? s->join : std::string();
    *host = s->role == ShareUi::kHost ? s->me : s->host_name;
    for (const ShareUi::Peer& p : s->peers) peers->push_back(p.name);
    if (s->role == ShareUi::kHost)
        for (const ShareUi::Shared& sh : s->shared) files->push_back(sh.name);
    else
        for (const ShareUi::Copy& c : s->copies) files->push_back(c.name);
}

void App::share_hold(bool on) {
    if (share_) share_->hold = on;
    if (!on) share_sync();
}

// For the tests: the session's state says `want` (and nothing of ours is
// still on its way to the host).
bool App::share_settled(const std::string& want) {
    const std::string d = share_dump();
    if (share_ && share_->role == ShareUi::kGuest)
        for (const ShareUi::Copy& c : share_->copies)
            if (c.ot.awaiting || !c.ot.buffer.empty()) return false;
    if (want.starts_with("!")) return d.find(want.substr(1)) == std::string::npos;  // (!TEXT: no longer says it)
    return want.empty() || d.find(want) != std::string::npos;
}

}  // namespace blit
