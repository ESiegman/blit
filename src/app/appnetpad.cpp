// Network requests written as text (appnetpad.hpp). Cmd+Enter (Ctrl+Enter
// off a Mac) in a .http or .rest file sends the request the cursor is in;
// what comes back goes to a tab beside the file, one for each file, and in
// short after the request's line. HTTP goes through curl, as all of blit's
// does, the rest over tcpclient.hpp's connections, which stay open: a
// message of an open one is then sent by itself.
//
// A {{secret:NAME}} is read from the keychain as the request is sent, by a
// key that has the server in it, so that a file from elsewhere cannot send
// one to a server it was not kept for. One that is not there is asked for.
// None is written to a file, put on a command line or shown: an answer that
// says one back has its name instead.
#include "appnetpad.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <random>
#include <utility>

#include "doc.hpp"
#include "fsio.hpp"
#include "hwtools.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "missing.hpp"
#include "netlog.hpp"
#include "process.hpp"
#include "render.hpp"
#include "secret.hpp"
#include "strutil.hpp"
#include "tcpclient.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kTextMost = 4u << 20;  // a file read as requests
constexpr int kConnectMs = 10'000;
constexpr i64 kShowEach = 60;     // ms between two writings of a conversation's tab
constexpr i64 kLeaveIn = 2'000;   // ms for a goodbye to go
constexpr u32 kViewsMost = 16;

i64 now_ms() { return static_cast<i64>(now_ns() / 1'000'000); }

std::string cut_at(std::string s, size_t most) {
    std::ranges::replace(s, '\n', ' ');
    if (s.size() <= most) return s;
    while (most > 0 && (static_cast<u8>(s[most]) & 0xC0) == 0x80) --most;
    return s.substr(0, most) + "\xE2\x80\xA6";
}

std::string text_of(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }

std::string line_at(std::string_view text, u64 at) {
    std::string_view s = text.substr(at, text.find('\n', at) - at);
    while (s.ends_with('\r') || s.ends_with(' ')) s.remove_suffix(1);
    return std::string(s);
}

void wipe(std::string* s) {
    std::ranges::fill(*s, '\0');
    s->clear();
}

std::string starter() {
    const std::string enter = kPrimaryMod == SDL_KMOD_GUI ? "Cmd+Enter" : "Ctrl+Enter";
    return "# Network requests as text. " + enter +
           " sends the one the cursor is in; the answer opens beside it.\n"
           "# {{name}} is what @name says, and {{secret:NAME}} is kept in the keychain, never here.\n\n"
           "@host = localhost:8080\n\n"
           "### HTTP: headers under the line, a body after an empty line\n"
           "POST http://{{host}}/items\n"
           "Content-Type: application/json\n\n"
           "{\"name\": \"one\"}\n\n"
           "### A WebSocket: each message after a line of ===\n"
           "WEBSOCKET ws://{{host}}/socket\n\n"
           "hello\n"
           "=== wait\n"
           "sent once something has come\n\n"
           "### TCP, its text as it is written, \\r\\n too\n"
           "TCP {{host}}\n\n"
           "PING\\r\\n\n\n"
           "### UDP, in hex\n"
           "UDP {{host}} hex\n\n"
           "01 02 ff\n";
}

}  // namespace

NetPadFeature::NetPadFeature(BufferAccess& docs, FrameAccess& frame, InputAccess& input, LayoutAccess& layout, PanelHost& panels, Status& status, TaskRunner& tasks, std::string agent)
    : docs_(docs), frame_(frame), input_(input), layout_(layout), panels_(panels), status_(status), tasks_(tasks), agent_(std::move(agent)) {}

NetPadFeature::~NetPadFeature() {
    for (auto& [doc, r] : runs_) r->stop.request_stop();
}

bool NetPadFeature::net_doc(const Doc* d) {
    return d && !d->table && !d->term && !d->loading && d->title.empty() && d->has_own_text() && (d->ed.path.ends_with(".http") || d->ed.path.ends_with(".rest"));
}

void NetPadFeature::open_scratchpad() {
    const char* own = std::getenv("BLIT_SCRATCH_DIR");
    const std::string dir = own && *own ? own : blit_data_dir(), path = dir + "/requests.http";
    std::string err;
    if (fs_kind(path) != 1 && (!fs_mkdirs(dir, &err) || !fs_write(path, starter(), &err))) return status_.notify("Could not make " + path + ": " + err, 1);
    docs_.open_file(path);
}

// ---------------------------------------------------------------- sending

bool NetPadFeature::key(const SDL_KeyboardEvent& k) {
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT)) || !(k.mod & kPrimaryMod)) return false;
    if (!net_doc(docs_.front_doc())) return false;
    panels_.key_taken();
    frame_.popups_close();
    send();
    status_.redraw();
    return true;
}

void NetPadFeature::send() {
    const Doc* d = docs_.front_doc();
    if (!net_doc(d)) return status_.notify("Requests are sent from a .http file: open one, or \"Open the request scratchpad\"");
    if (d->ed.buf.size() > kTextMost) return status_.notify("The file is too large to be read as requests", 1);
    const std::string text = text_of(*d);
    const NetPage page = net_page(text);
    const NetBlock* b = net_block_at(page, d->ed.cursor());
    if (!b || !b->asks) return status_.notify("No request at the cursor");
    NetPlan plan;
    if (const std::string why = net_plan(page, *b, &plan); !why.empty()) return status_.notify(why, 1);
    if (const std::string hw = hardware_port(plan.port); !hw.empty() && !status_.hardware_armed("connect to " + plan.shown + ", " + hw)) return;
    const u64 doc = d->id;
    const std::string head = line_at(text, b->line_at);
    // A message of the conversation that is open: that one, on it.
    const int piece = net_piece_at(*b, d->ed.cursor());
    const auto it = runs_.find(doc);
    if (piece >= 0 && b->kind != NetKind::kHttp && it != runs_.end() && it->second->talk && it->second->talk->state() == NetTalk::kOpen && it->second->head == head) {
        plan.block.pieces = {plan.block.pieces[static_cast<size_t>(piece)]};
        return secrets_then(doc, plan, [this, plan, r = it->second](const Values& v) {
            NetAsk more;
            if (const std::string why = net_fill(plan, v, &more); !why.empty()) return status_.notify(why, 1);
            if (more.sends.empty()) return status_.notify("Nothing to send at the cursor");
            if (!r->talk || !r->talk->send(more, now_ms())) return status_.notify("The connection has closed: send it again to open another", 1);
            talk_out(*r);
            show(*r, true);
        });
    }
    secrets_then(doc, plan, [this, doc, head, plan](const Values& v) {
        NetAsk ask;
        if (const std::string why = net_fill(plan, v, &ask); !why.empty()) return status_.notify(why, 1);
        start(doc, head, std::move(ask));
    });
}

// `then` given the secrets a request names, read from the keychain (off the
// main thread: the system may ask the person first), any that is not there
// asked for and kept.
void NetPadFeature::secrets_then(u64 doc, const NetPlan& plan, std::function<void(const Values&)> then) {
    if (plan.secrets.empty()) return then({});
    tasks_.job([this, doc, plan, then = std::move(then)](std::stop_token closing) -> std::function<void()> {
        auto got = std::make_shared<Values>();
        for (const NetSecret& s : plan.secrets) {
            std::string value, why;
            if (closing.stop_requested()) return {};
            if (secret_get(s.key(), &value, &why, closing) && !value.empty()) {
                (*got)[s.name] = std::move(value);
                continue;
            }
            return [this, doc, plan, then, s, why] {
                if (!why.empty()) return status_.notify("The secret \"" + s.name + "\" could not be read: " + why, 1);
                if (docs_.find_doc(doc)) secret_ask(s, [this, doc, plan, then] { secrets_then(doc, plan, then); });
            };
        }
        return [this, doc, then, got] {
            if (docs_.find_doc(doc)) then(*got);
            for (auto& [name, value] : *got) wipe(&value);
        };
    });
}

void NetPadFeature::secret_ask(const NetSecret& s, std::function<void()> then) {
    asked_ = s.name + " for " + s.origin;
    status_.ask_hidden("The secret \"" + s.name + "\"", [this, s, then = std::move(then)](const std::string& typed) -> std::string {
        if (typed.empty()) return status_.notify("Nothing given: no secret kept"), std::string();
        tasks_.job([this, s, then, value = typed](std::stop_token stop) mutable -> std::function<void()> {
            std::string why;
            const bool kept = secret_set(s.key(), value, &why, stop);
            wipe(&value);
            return [this, s, then, kept, why] {
                if (!kept) return status_.notify("Not kept in the keychain: " + why, 1);
                status_.notify("\"" + s.name + "\" kept in the keychain, for " + s.origin + " only");
                if (then) then();
            };
        });
        return {};
    });
    status_.find_ask_footer("For " + s.origin + " only, kept in the keychain");  // (the server first: a long line is cut at its end)
}

// One of the secrets the file in front names.
void NetPadFeature::secret_pick(const std::string& prompt, std::function<void(const NetSecret&)> then) {
    const Doc* d = docs_.front_doc();
    if (!net_doc(d)) return status_.notify("The secrets of a .http file: open one first");
    std::vector<NetSecret> all;
    const NetPage page = net_page(text_of(*d));
    for (const NetBlock& b : page.blocks) {
        NetPlan plan;
        if (!net_plan(page, b, &plan).empty()) continue;
        for (NetSecret& s : plan.secrets)
            if (std::ranges::find(all, s) == all.end()) all.push_back(std::move(s));
    }
    if (all.empty()) return status_.notify("No request in the file names a secret: write {{secret:NAME}} where it goes");
    std::vector<std::string> items;
    for (const NetSecret& s : all) items.push_back(s.name + "  for " + s.origin);
    status_.choose(prompt, std::move(items), [all, then = std::move(then)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size()) then(all[static_cast<size_t>(i)]);
    });
}

void NetPadFeature::secret_keep() {
    secret_pick("Keep which secret in the keychain", [this](const NetSecret& s) { secret_ask(s, {}); });
}

void NetPadFeature::secret_forget() {
    secret_pick("Forget which secret", [this](const NetSecret& s) {
        tasks_.job([this, s](std::stop_token stop) -> std::function<void()> {
            std::string why;
            const bool gone = secret_delete(s.key(), &why, stop);
            return [this, s, gone, why] {
                if (gone) status_.notify("\"" + s.name + "\" for " + s.origin + " is no longer in the keychain");
                else status_.notify("Not forgotten: " + why, 1);
            };
        });
    });
}

void NetPadFeature::start(u64 doc, const std::string& head, NetAsk ask) {
    auto r = std::make_shared<Run>();
    if (const auto it = runs_.find(doc); it != runs_.end()) {
        end(*it->second, "stopped");
        r->tab = it->second->tab;
    }
    r->doc = doc, r->head = head, r->going = true, r->said = "sending\xE2\x80\xA6";
    running_jobs().begin({.name = "Request " + head, .kind = "request", .key = "request " + std::to_string(doc), .live = [w = std::weak_ptr<Run>(r)] {
        const std::shared_ptr<Run> run = w.lock();
        return run && run->going;
    }, .stop = [this, w = std::weak_ptr<Run>(r)] {
        if (const std::shared_ptr<Run> run = w.lock()) end(*run, "stopped"), status_.redraw();
    }});
    r->ask = std::move(ask);
    runs_[doc] = r;
    tab_open(*r);
    net_log("a request sent from a file", r->ask.shown);
    if (r->ask.kind == NetKind::kHttp) return ask_http(r);
    r->talk = std::make_unique<NetTalk>(r->ask, now_ms(), [] { return static_cast<u32>(std::random_device{}()); });
    const TcpClient::Kind kind = r->ask.kind == NetKind::kUdp ? TcpClient::kUdp : r->ask.tls ? TcpClient::kTls : TcpClient::kTcp;
    r->line = std::make_unique<TcpClient>(r->ask.host, r->ask.port, kConnectMs, [this, queue = tasks_.main_queue().handle(), w = std::weak_ptr<Run>(r)] {
        queue.post([this, w] {
            if (const std::shared_ptr<Run> run = w.lock()) talk_news(run);
        });
    }, kind);
    show(*r, true);
}

void NetPadFeature::ask_http(const std::shared_ptr<Run>& r) {
    ViewText v;
    v.put(r->ask.http.method + " " + r->ask.shown, 4), v.end();
    v.put("Sending\xE2\x80\xA6", 4), v.end();
    fill(*r, v, false);
    tasks_.job([this, r, agent = agent_](std::stop_token closing) -> std::function<void()> {
        const std::stop_callback both(closing, [&] { r->stop.request_stop(); });
        HttpCurl curl = http_curl(r->ask.http, {}, agent);
        ProcessSpec spec;
        spec.argv = std::move(curl.argv);
        spec.in = spec.err = Stdio::kPipe;
        std::string out, err;
        const i64 from = now_ms();
        const int code = process_run(std::move(spec), &out, static_cast<int>(std::min<i64>(r->ask.http.timeout_ms, 86'400'000)) + 5000, r->stop.get_token(), curl.input, &err);
        const i64 took = now_ms() - from;
        wipe(&curl.input);
        if (closing.stop_requested()) return {};
        auto a = std::make_shared<HttpAnswer>();
        if (code == kProcessFailed) a->why = not_installed_quiet("curl", "");
        else *a = http_answer(r->ask.http, code, out, err);
        auto view = std::make_shared<ViewText>(net_reply_view(r->ask, *a, took));
        return [this, r, a, view, took, missing = code == kProcessFailed] {
            if (!r->going) return;  // (stopped, or another sent since)
            r->going = false, r->bad = !a->status || a->status >= 400;
            r->said = net_hidden(net_reply_said(*a, took), r->ask.hide, false);
            fill(*r, *view, false);
            if (missing) status_.install_offer("curl", "");
            status_.redraw();
        };
    });
}

// ---------------------------------------------------------------- a conversation

void NetPadFeature::talk_news(const std::shared_ptr<Run>& r) {
    if (!r->line) return;
    (void)r->line->news();
    const TcpClient::Look l = r->line->take();
    const i64 now = now_ms();
    if (!r->met && (l.state == TcpClient::kOpen || !l.data.empty() || !l.datagrams.empty())) {
        r->met = true;
        r->talk->connected(now);
    }
    if (!l.data.empty()) r->talk->came(l.data, now);
    for (const std::string& g : l.datagrams) r->talk->came(g, now);
    if (l.state == TcpClient::kClosed) r->talk->ended(l.why, now);
    const bool was = r->going, more = talk_out(*r);
    if (!r->going) {
        // (A goodbye goes before the line does: told again once it has.)
        if (l.state == TcpClient::kClosed || (!more && !l.unsent)) r->line.reset();
        else if (!r->leave_at) r->leave_at = now + kLeaveIn;
    }
    if (was) show(*r, !r->going);
}

// What the conversation has to say given to the line (false: nothing).
bool NetPadFeature::talk_out(Run& r) {
    const std::vector<std::string> out = r.talk->out();
    for (const std::string& bytes : out)
        if (r.line) r.line->send(bytes);
    r.said = r.talk->said(), r.bad = r.talk->failed();
    r.going = r.talk->state() != NetTalk::kEnded;
    status_.redraw();
    return !out.empty();
}

void NetPadFeature::end(Run& r, const std::string& why) {
    if (!r.going) return;
    r.stop.request_stop();
    if (r.talk) {
        r.talk->stop(why, now_ms());
        if (talk_out(r)) r.leave_at = now_ms() + kLeaveIn;
        else r.line.reset();
        show(r, true);
        return;
    }
    r.going = false, r.said = why;
    ViewText v;
    v.put(r.ask.http.method + " " + r.ask.shown, 4), v.end();
    v.put("Stopped before an answer came"), v.end();
    fill(r, v, false);
}

void NetPadFeature::stop() {
    const u64 front = docs_.front_id();
    for (auto& [doc, r] : runs_)
        if (r->going && (doc == front || r->tab == front)) return end(*r, "stopped"), status_.redraw();
    status_.notify("No request of this file is under way");
}

int NetPadFeature::wait_ms() const {
    i64 at = 0;
    const auto by = [&](i64 t) {
        if (t && (!at || t < at)) at = t;
    };
    for (const auto& [doc, r] : runs_) {
        by(r->show_at);
        if (r->line && r->leave_at) by(r->leave_at);
        if (r->going && r->talk) by(r->talk->quiet_at());
    }
    return at ? static_cast<int>(std::clamp<i64>(at - now_ms(), 0, 86'400'000)) : -1;
}

void NetPadFeature::tick() {
    if (runs_.empty()) return;
    const i64 now = now_ms();
    for (auto it = runs_.begin(); it != runs_.end();) {
        Run& r = *it->second;
        // (Its tab closed closes the connection; so does the file's.)
        const bool gone = !docs_.find_doc(it->first);
        if (r.going && (gone || (r.talk && !panels_.tab_open(r.tab)))) end(r, "stopped");
        if (r.going && r.talk && r.talk->quiet_at() && now >= r.talk->quiet_at()) {
            r.talk->quiet(now);
            if (talk_out(r)) r.leave_at = now + kLeaveIn;
            else r.line.reset();
            show(r, true);
        }
        if (r.line && r.leave_at && now >= r.leave_at) r.line.reset();
        if (r.show_at && now >= r.show_at) show(r, true);
        it = gone && !r.line ? runs_.erase(it) : std::next(it);
    }
}

// ---------------------------------------------------------------- its tab

// Beside the file, which keeps the keys.
void NetPadFeature::tab_open(Run& r) {
    const Doc* d = docs_.find_doc(r.doc);
    if (!d) return;
    if (panels_.tab_open(r.tab)) return layout_.tab_shown_there(r.tab);
    const std::string title = "Reply: " + std::string(path_base(d->ed.path));
    Pane* const editing = input_.keys_split();
    Pane* const from = layout_.tab_split(r.doc);
    Pane* const into = layout_.split_beside(from ? from : editing);
    layout_.split_lend(into ? into : editing);
    r.tab = 0;
    panels_.view_open(&r.tab, title.c_str());
    input_.keys_back(editing);
    if (Doc* const tab = docs_.find_doc(r.tab)) tab->no_numbers = true;
}

void NetPadFeature::show(Run& r, bool at_once) {
    if (!r.talk) return;
    const i64 now = now_ms();
    if (!at_once && now < r.shown_ms + kShowEach) {
        r.show_at = r.shown_ms + kShowEach;
        return;
    }
    r.shown_ms = now, r.show_at = 0;
    fill(r, r.talk->view(), true);
}

// follow: its end kept in view, unless the cursor was moved off it.
void NetPadFeature::fill(Run& r, const ViewText& v, bool follow) {
    Doc* const tab = docs_.find_doc(r.tab);
    if (!tab) return;
    tab->style_bits[5] = kInkDiagnostic << kCellInkShift;
    const u64 last = tab->ed.buf.line_count() - 1;
    const bool at_end = tab->ed.buf.line_of(tab->ed.cursor()) == last;
    const i64 lines = std::ranges::count(v.text, '\n');
    panels_.view_fill(r.tab, v.text, v.off, v.style, !follow ? 0 : at_end ? std::max<i64>(0, lines - 1) : -1, 0);
}

// ---------------------------------------------------------------- after its line

const NetPadFeature::Seen& NetPadFeature::seen(const Doc& d) {
    Seen& s = seen_[d.id];
    if (s.revision == d.ed.revision()) return s;
    s.revision = d.ed.revision();
    s.parts.clear();
    if (d.ed.buf.size() > kTextMost) return s;
    const std::string text = text_of(d);
    const NetPage page = net_page(text);
    for (const NetBlock& b : page.blocks) {
        Seen::Part p{.line_at = b.line_at, .head = b.asks ? line_at(text, b.line_at) : "", .fault_at = b.line_at};
        NetPlan plan;
        if (b.asks || !b.fault.empty()) p.fault = net_plan(page, b, &plan);
        if (!b.fault.empty()) p.fault_at = b.fault_at;
        if (b.asks || !p.fault.empty()) s.parts.push_back(std::move(p));
    }
    return s;
}

void NetPadFeature::marks(FrameDesc& fd) {
    if (!seen_.empty()) std::erase_if(seen_, [&](const auto& s) { return !docs_.find_doc(s.first); });
    if (notes_.size() > 200) notes_.clear();
    note_views_.resize(kViewsMost);
    deco_views_.resize(kViewsMost);
    for (u32 vi = 0; vi < fd.view_count && vi < kViewsMost; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* d = docs_.find_doc(g.doc);
        if (!net_doc(d)) continue;
        const Seen& s = seen(*d);
        const auto it = runs_.find(d->id);
        std::vector<GridNote>& notes = note_views_[vi];
        std::vector<GridDeco>& decos = deco_views_[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        decos.assign(g.decos.begin(), g.decos.end());
        const Buffer& b = d->ed.buf;
        const u64 typing = b.line_of(d->ed.cursor());
        const auto say = [&](u64 line, const std::string& text, u32 ink) {
            Note& n = notes_[std::to_string(ink) + text];
            if (n.font != frame_.font().generation() || n.cells.empty()) {
                TextBox box;
                box.resize(width_of(text), 1);
                box.put(frame_.font(), 0, 0, text, ink);
                n.cells = std::move(box.cells);
                n.font = frame_.font().generation();
            }
            u32 col = d->ed.col_between(b.line_start(line), d->ed.line_end(line)) + 2;
            for (const GridNote& x : notes)
                if (x.line == line && x.row < 0) col = std::max(col, x.col + x.count + 2);
            notes.push_back({line, col, n.cells.data(), static_cast<u32>(n.cells.size())});
        };
        const auto on_show = [&](u64 line) { return line >= g.top_line && line < g.bottom(); };
        bool said = false;
        for (const Seen::Part& p : s.parts) {
            const u64 line = b.line_of(p.line_at), bad = b.line_of(p.fault_at);
            // (Not on the line being typed: it is not done yet.)
            if (!p.fault.empty() && on_show(bad) && !(bad == typing && docs_.front_id() == d->id)) {
                const u64 start = b.line_start(bad), end = d->ed.line_end(bad);
                decos.push_back({bad, 0, d->ed.col_between(start, std::max(end, start + 1)), 1});
                say(bad, cut_at(p.fault, 200), kInkDiagnostic);
            }
            if (it != runs_.end() && !said && !p.head.empty() && p.head == it->second->head) {
                said = true;
                if (on_show(line) && !it->second->said.empty()) say(line, cut_at(it->second->said, 120), it->second->bad ? kInkDiagnostic : kInkMuted);
            }
        }
        g.notes = notes;
        g.decos = decos;
    }
}

std::string NetPadFeature::dump(const std::string& until) {
    if (until == "?") return tasks_.settle_until([&] { return !asked_.empty(); }, 15'000) ? "requests: asked: " + std::exchange(asked_, {}) : "requests: nothing asked";
    const u64 front = docs_.front_id();
    const auto text = [&]() -> std::string {
        for (const auto& [doc, r] : runs_)
            if (doc == front || r->tab == front) return panels_.tab_text(r->tab);
        return {};
    };
    const bool there = tasks_.settle_until([&] { return !until.empty() && text().find(until) != std::string::npos; }, until.empty() ? 1 : 15'000);
    if (!until.empty() && !there) return "requests: never \"" + until + "\" in:\n" + text();
    std::string out = "requests:\n" + text();
    if (const auto it = runs_.find(front); it != runs_.end()) out += "\nafter its line: " + it->second->said;
    return out;
}

}  // namespace blit
