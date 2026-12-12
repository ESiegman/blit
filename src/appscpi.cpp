// Bench instruments over SCPI (scpi.hpp). "Connect to an instrument
// (SCPI)…" opens a tab on one (a LAN instrument's socket, a USBTMC or
// serial device, or a VISA resource through PyVISA), asks its *IDN?, and
// keeps a transcript: `i` (or Enter) sends a command, a query's answer
// under it; "Send the lines to the instrument" sends the editor's lines, a
// script of them; `l` logs a query's number every so often into a wave tab
// beside it (a supply's current, a meter's voltage), `x` stops. Each
// instrument's link is on a thread of its own: a slow one never holds up
// the window.

#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "fsio.hpp"
#include "scpi.hpp"
#include "wake.hpp"

namespace blit {

struct App::ScpiUi {
    std::string name;  // (the address as typed)
    ScpiAddress addr;
    u64 tab = 0;
    std::vector<std::pair<std::string, u8>> lines;  // the transcript (style 3: a command; 4: what blit says)
    std::string vcd_path, logging;                  // (logging: the query logged, "" for none)
    double last_value = 0;
    u64 samples = 0;
    bool any_value = false;
    // Between the thread and the window:
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::string> queue;
    std::string log_query;
    double log_every = 0;
    bool stop = false, posted = false, connected = false, ended = false;
    std::vector<std::pair<std::string, u8>> said;
    std::vector<std::pair<double, double>> values;  // (seconds since the log began, value)
    std::thread th;
    ~ScpiUi() {
        {
            std::lock_guard l(mu);
            stop = true;
        }
        cv.notify_all();
        if (th.joinable()) th.get_id() == std::this_thread::get_id() ? th.detach() : th.join();  // (its own thread may hold it last, for a moment)
    }
};

namespace {

std::string vcd_name(const std::string& q) {
    std::string out;
    for (const char c : q) out += (std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out.empty() ? "reading" : out;
}

}  // namespace

void App::scpi_run(std::weak_ptr<ScpiUi> w, ScpiAddress addr) {
    auto say = [&w](std::string text, u8 style) {
        const std::shared_ptr<App::ScpiUi> u = w.lock();
        if (!u) return;
        bool post;
        {
            std::lock_guard l(u->mu);
            u->said.emplace_back(std::move(text), style);
            post = !u->posted;
            u->posted = true;
        }
        if (post) post_wake(Wake::kScpi);
    };
    std::string why;
    std::unique_ptr<ScpiLink> link = scpi_open(addr, 3000, &why);
    if (!link) {
        say("Could not open it: " + why, 4);
        if (const auto u = w.lock()) {
            std::lock_guard l(u->mu);
            u->ended = true;
        }
        post_wake(Wake::kScpi);
        return;
    }
    if (const auto u = w.lock()) {
        std::lock_guard l(u->mu);
        u->connected = true;
        u->posted = true;
    }
    post_wake(Wake::kScpi);
    using clock = std::chrono::steady_clock;
    clock::time_point next{}, began{};
    std::string logged;
    for (;;) {
        std::string cmd, query;
        double every = 0;
        bool log_due = false;
        {
            const std::shared_ptr<App::ScpiUi> u = w.lock();
            if (!u) return;
            std::unique_lock l(u->mu);
            if (u->log_query != logged) logged = u->log_query, began = next = clock::now();
            every = u->log_every;
            auto ready = [&] { return u->stop || !u->queue.empty() || (!logged.empty() && clock::now() >= next); };
            if (!logged.empty()) u->cv.wait_until(l, next, ready);
            else u->cv.wait_for(l, std::chrono::milliseconds(500), ready);
            if (u->stop) return;
            if (!u->queue.empty()) cmd = std::move(u->queue.front()), u->queue.pop_front();
            else if (!logged.empty() && clock::now() >= next) log_due = true, query = logged;
        }
        if (!cmd.empty()) {
            const bool q = scpi_is_query(cmd);
            std::string answer;
            if (!link->send(cmd, q ? &answer : nullptr, &why)) say(cmd + ": " + why, 4);
            else if (q) say(answer, 0);
            continue;
        }
        if (!log_due) continue;
        next += std::chrono::microseconds(static_cast<i64>(every * 1e6));
        if (next < clock::now()) next = clock::now();
        std::string answer;
        double v = 0;
        const double t = std::chrono::duration<double>(clock::now() - began).count();
        if (!link->send(query, &answer, &why)) {
            say(query + ": " + why, 4);
            continue;
        }
        if (!scpi_number(answer, &v)) {
            say(query + " answered " + answer + ": no number in it", 4);
            continue;
        }
        const std::shared_ptr<App::ScpiUi> u = w.lock();
        if (!u) return;
        bool post;
        {
            std::lock_guard l(u->mu);
            if (u->log_query != query) continue;  // (stopped, or another, meanwhile)
            u->values.emplace_back(t, v);
            post = !u->posted;
            u->posted = true;
        }
        if (post) post_wake(Wake::kScpi);
    }
}

App::ScpiUi* App::scpi_front() {
    if (pane_->doc)
        for (const auto& [id, u] : scpi_)
            if (u->tab == pane_->doc->id) return u.get();
    return nullptr;
}

void App::scpi_connect() {
    find_choose(kFindInput, "Instrument (192.168.1.50, host:port, /dev/usbtmc0, /dev/ttyUSB0@9600, USB0::...::INSTR)", scpi_last_, [this](const std::string& typed) {
        if (typed.empty()) return;
        std::string why;
        const ScpiAddress a = scpi_address(typed, &why);
        if (a.kind == ScpiAddress::kNone) return notify("Not an instrument's address: " + why, 1);
        scpi_last_ = typed;
        auto u = std::make_shared<ScpiUi>();
        u->name = typed, u->addr = a;
        u->lines.emplace_back("Connecting\xE2\x80\xA6", 4);
        u->queue.emplace_back("*IDN?");
        u->lines.emplace_back("> *IDN?", 3);
        Doc* d = debug_tab(u->tab, ("Instrument: " + typed).c_str());
        scpi_[d->id] = u;
        u->th = std::thread(&App::scpi_run, std::weak_ptr<ScpiUi>(u), a);
        scpi_fill(*u);
    });
}

void App::scpi_fill(ScpiUi& u) {
    Doc* d = find_doc(u.tab);
    if (!d) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& l, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += l + "\n";
    };
    char value[64] = "";
    if (u.any_value) std::snprintf(value, sizeof value, " = %.6g", u.last_value);
    put(u.name + "  \xC2\xB7 i sends a command, l logs a reading" + (u.logging.empty() ? std::string() : ", x stops logging"), 3);
    if (!u.logging.empty()) put("Logging " + u.logging + value + " (" + std::to_string(u.samples) + (u.samples == 1 ? " reading)" : " readings)"), 4);
    put("", 0);
    for (const auto& [l, st] : u.lines) put(l, st);
    const i64 last = static_cast<i64>(off.size()) - 1;
    debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), last, 0);
}

void App::scpi_done() {
    for (auto it = scpi_.begin(); it != scpi_.end();) {
        ScpiUi& u = *it->second;
        std::vector<std::pair<std::string, u8>> said;
        std::vector<std::pair<double, double>> values;
        bool ended, connected;
        {
            std::lock_guard l(u.mu);
            said.swap(u.said), values.swap(u.values);
            u.posted = false;
            ended = u.ended, connected = u.connected;
        }
        if (!u.lines.empty() && u.lines.front().first == "Connecting\xE2\x80\xA6" && (connected || ended)) {
            u.lines.front().first = connected ? "Connected" : "Not connected";
            ended = true;  // (the tab filled again)
        }
        if (!find_doc(u.tab)) {  // (its tab closed: the link too)
            it = scpi_.erase(it);
            continue;
        }
        for (auto& s : said) u.lines.push_back(std::move(s));
        scpi_log_values(u, values);
        if (!said.empty() || !values.empty() || ended) scpi_fill(u);
        ++it;
    }
}

bool App::scpi_busy() const {
    for (const auto& [id, u] : scpi_) {
        std::lock_guard l(u->mu);
        if (u->posted || (!u->queue.empty() && !u->ended)) return true;
    }
    return false;
}

void App::scpi_send(ScpiUi& u, std::vector<std::string> cmds) {
    {
        std::lock_guard l(u.mu);
        if (u.ended) return notify("The instrument's link has ended: connect to it again", 1);
        for (std::string& c : cmds) {
            u.lines.emplace_back("> " + c, 3);
            u.queue.push_back(std::move(c));
        }
    }
    u.cv.notify_all();
    scpi_fill(u);
}

void App::scpi_ask(ScpiUi& u) {
    find_choose(kFindInput, "Send to " + u.name + " (a query ends with ?)", {}, [this, tab = u.tab](const std::string& cmd) {
        if (cmd.empty()) return;
        for (auto& [id, x] : scpi_)
            if (x->tab == tab) return scpi_send(*x, {cmd});
    });
}

void App::scpi_log(ScpiUi& from) {
    find_choose(kFindInput, "Log (QUERY every SECONDS)", from.logging.empty() ? std::string("MEAS:VOLT? every 1") : from.logging, [this, tab = from.tab](const std::string& typed) {
        const size_t e = typed.rfind(" every ");
        const std::string q = e == std::string::npos ? typed : typed.substr(0, e);
        const double every = e == std::string::npos ? 1.0 : std::atof(typed.c_str() + e + 7);
        if (q.empty() || !scpi_is_query(q) || every < 0.01) return notify("Log what: a query and how often, as MEAS:VOLT? every 0.5", 1);
        for (auto& [id, x] : scpi_) {
            if (x->tab != tab) continue;
            ScpiUi& u = *x;
            const std::string dir = cache_dir() + "/numbers";
            std::string why;
            if (cache_dir().empty() || !fs_mkdirs(dir, &why)) return notify("Nowhere to keep the readings", 1);
            static u32 made = 0;
            u.vcd_path = dir + "/scpi-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
            if (!fs_write(u.vcd_path, "$timescale 1us $end\n$scope module " + vcd_name(u.name) + " $end\n$var real 64 ! " + vcd_name(q) + " $end\n$upscope $end\n$enddefinitions $end\n", &why)) return notify("Cannot write " + u.vcd_path + ": " + why, 1);
            u.logging = q + " every " + typed.substr(e == std::string::npos ? typed.size() : e + 7);
            if (e == std::string::npos) u.logging += "1";
            u.samples = 0, u.any_value = false;
            {
                std::lock_guard l(u.mu);
                u.log_query = q, u.log_every = every;
            }
            u.cv.notify_all();
            u.lines.emplace_back("Logging " + q + " every " + std::to_string(every).substr(0, std::to_string(every).find_last_not_of('0') + 1) + " s", 4);
            wave_show(u.vcd_path, false, false);
            Doc* d = debug_tab(u.tab, ("Instrument: " + u.name).c_str());
            (void)d;
            scpi_fill(u);
            return;
        }
    });
}

// Writes readings the link took into the log's wave file and counts them.
void App::scpi_log_values(ScpiUi& u, const std::vector<std::pair<double, double>>& values) {
    if (values.empty() || u.vcd_path.empty()) return;
    std::string vcd;
    char b[64];
    for (const auto& [t, v] : values) {
        std::snprintf(b, sizeof b, "#%lld\nr%.10g !\n", static_cast<long long>(t * 1e6), v);
        vcd += b;
    }
    if (FILE* f = std::fopen(u.vcd_path.c_str(), "ab")) {
        std::fwrite(vcd.data(), 1, vcd.size(), f);
        std::fclose(f);
    }
    u.last_value = values.back().second, u.any_value = true, u.samples += values.size();
    wave_changed(u.vcd_path);
}

void App::scpi_stop_log(ScpiUi& u) {
    std::vector<std::pair<double, double>> values;
    {
        std::lock_guard l(u.mu);
        u.log_query.clear();
        values.swap(u.values);  // (readings taken before the stop count too)
    }
    u.cv.notify_all();
    scpi_log_values(u, values);
    u.lines.emplace_back("Stopped logging " + u.logging.substr(0, u.logging.find(" every ")) + " (" + std::to_string(u.samples) + " readings)", 4);
    u.logging.clear();
    scpi_fill(u);
}

// The editor's lines (the selection, or the line the cursor is on, which
// then moves down one) to the instrument in front last.
void App::scpi_send_lines() {
    if (scpi_.empty()) return notify("No instrument is connected (Connect to an instrument (SCPI)…)", 1);
    ScpiUi* to = nullptr;
    for (auto& [id, u] : scpi_) to = u.get();  // (the one connected last: the largest tab id)
    Editor& ed = pane_->doc->ed;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    const bool chosen = cfg_.modal ? vim_selection(&lo, &hi) : ed.has_selection();
    if (!chosen) {
        const u64 line = ed.buf.line_of(ed.cursor());
        lo = ed.buf.line_start(line), hi = ed.line_end(line);
        if (line + 1 < ed.buf.line_count()) {
            ed.move_to(ed.buf.line_start(line + 1), false);
            scroll_to_cursor();
        }
    }
    const std::string code = ed.buf.text(lo, hi - lo);
    std::vector<std::string> cmds;
    for (size_t at = 0; at < code.size();) {
        size_t nl = code.find('\n', at);
        if (nl == std::string::npos) nl = code.size();
        std::string l = code.substr(at, nl - at);
        at = nl + 1;
        if (const size_t hash = l.find('#'); hash != std::string::npos && (hash == 0 || l[hash - 1] == ' ')) l.erase(hash);  // (a comment)
        while (!l.empty() && (l.back() == ' ' || l.back() == '\r' || l.back() == '\t')) l.pop_back();
        while (!l.empty() && (l.front() == ' ' || l.front() == '\t')) l.erase(0, 1);
        if (!l.empty()) cmds.push_back(std::move(l));
    }
    if (cmds.empty()) return;
    scpi_send(*to, std::move(cmds));
}

bool App::scpi_key(const SDL_KeyboardEvent& k) {
    ScpiUi* u = scpi_front();
    if (!u || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    switch (k.key) {
        case SDLK_I:
        case SDLK_RETURN:
        case SDLK_KP_ENTER: term_drop_text_ = true, scpi_ask(*u); return true;
        case SDLK_L: term_drop_text_ = true, scpi_log(*u); return true;
        case SDLK_X:
            if (u->logging.empty()) return false;
            term_drop_text_ = true, scpi_stop_log(*u);
            return true;
        default: return false;
    }
}

}  // namespace blit
