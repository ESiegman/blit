// Bench instruments over SCPI (scpi.hpp). "Connect to an instrument
// (SCPI)…" opens a tab on one (a LAN instrument's socket, a USBTMC or
// serial device, or a VISA resource through PyVISA), asks its *IDN?, and
// keeps a transcript: `i` (or Enter) sends a command, a query's answer
// under it; "Send the lines to the instrument" sends the editor's lines, a
// script of them; `l` logs a query's number every so often into a wave tab
// beside it (a supply's current, a meter's voltage), `x` stops. Each
// instrument's link is on a thread of its own: a slow one never holds up
// the window.

#include <memory>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

#include "appscpi.hpp"
#include "devicelist.hpp"
#include "fsio.hpp"
#include "plotcsv.hpp"
#include "scpi.hpp"
#include "streamplot.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

struct ScpiFeature::ScpiUi {
    std::string name;  // (the address as typed)
    ScpiAddress addr;
    u64 tab = 0;
    std::vector<std::pair<std::string, u8>> lines;  // the transcript (style 3: a command; 4: what blit says)
    std::string logging;                            // the query logged, "" for none
    std::shared_ptr<StreamPlot> plot;               // the last log's readings, in a file a wave tab follows
    std::string quantity;                           // what they are called there
    u64 origin = 0;                                 // when that log began (Unix ns)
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
    bool sending = false;  // (a command taken off the queue, its answer not yet said: what settle waits for too)
    std::vector<std::pair<std::string, u8>> said;
    std::vector<std::pair<double, double>> values;  // (seconds since the log began, value)
    // Its device, for the desk (devicedesk.hpp): the link's thread over; the
    // link closed for another tool, to be opened again after it; told once it is.
    DeviceId device;
    bool over = false;  // (mu)
    bool lent = false;
    std::vector<std::function<void(std::string)>> gone;
    std::thread th;
    // What its link waits for given up at once (the thread has it too: it may be the last to end).
    std::shared_ptr<std::atomic<bool>> quit = std::make_shared<std::atomic<bool>>(false);
    // The link told to end; `over` says when it has.
    void end() {
        {
            std::lock_guard l(mu);
            stop = true;
        }
        *quit = true;
        cv.notify_all();
    }
    ~ScpiUi() {
        end();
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

ScpiFeature::ScpiFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, DeviceAccess& devices, WriteAccess& writes, PythonAccess& python)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), devices_(devices), writes_(writes), python_(python) {
    devices_.devices().holder({
        .name = "scpi",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                for (const auto& [id, u] : tabs_) {
                    if (!panels_.tab_open(id)) u->end();  // (its tab closed: the link ends too)
                    std::lock_guard l(u->mu);
                    if (u->over) continue;
                    DeviceClaim& c = out.emplace_back();
                    c.device = u->device;
                    c.part = u->addr.kind == ScpiAddress::kSerial ? DevicePart::kPort : DevicePart::kWhole;
                    c.key = id;
                    c.what = u->logging.empty() ? "the instrument's tab" : "logging " + u->logging;
                }
                return out;
            },
        .let_go =
            [this](const DeviceClaim& c, std::function<void(std::string)> gone) {
                const auto it = tabs_.find(c.key);
                if (it == tabs_.end()) return gone({});
                ScpiUi& u = *it->second;
                if (!u.logging.empty()) stop_log(u);
                u.gone.push_back(std::move(gone));
                {
                    std::lock_guard l(u.mu);
                    u.lent = true;
                }
                u.end();
            },
        .take_back =
            [this](const DeviceClaim& c, const DeviceLeft&) {
                const auto it = tabs_.find(c.key);
                if (it == tabs_.end() || !it->second->lent) return;
                it->second->lines.emplace_back("Connecting again", 4);
                start(it->second);
                fill(*it->second);
            },
    });
}

void ScpiFeature::start(const std::shared_ptr<ScpiUi>& u) {
    if (u->th.joinable()) u->th.join();
    u->stop = u->over = u->lent = u->ended = false;
    u->quit = std::make_shared<std::atomic<bool>>(false);
    u->th = thread_start([w = std::weak_ptr<ScpiUi>(u), a = u->addr, quit = u->quit] {
        run(w, a, *quit);
        if (const std::shared_ptr<ScpiUi> x = w.lock()) {
            std::lock_guard l(x->mu);
            x->over = x->posted = true;
        }
        post_wake(Wake::kScpi);
    });
}

void ScpiFeature::run(std::weak_ptr<ScpiUi> w, ScpiAddress addr, const std::atomic<bool>& quit) {
    auto say = [&w](std::string text, u8 style) {
        const std::shared_ptr<ScpiFeature::ScpiUi> u = w.lock();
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
    std::unique_ptr<ScpiLink> link = scpi_open(addr, 3000, &why, &quit);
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
    // The link over (said why already): nothing more is sent, and a log on it
    // stops, not to fail at every reading for ever.
    auto over = [&w, &say] {
        say("The link has ended: connect to the instrument again", 4);
        if (const auto u = w.lock()) {
            std::lock_guard l(u->mu);
            u->ended = true, u->sending = false;
            u->queue.clear();
            u->log_query.clear();
        }
    };
    using clock = std::chrono::steady_clock;
    clock::time_point next{}, began{};
    std::string logged;
    for (;;) {
        std::string cmd, query;
        double every = 0;
        bool log_due = false;
        {
            const std::shared_ptr<ScpiFeature::ScpiUi> u = w.lock();
            if (!u) return;
            std::unique_lock l(u->mu);
            if (u->log_query != logged) logged = u->log_query, began = next = clock::now();
            every = u->log_every;
            auto ready = [&] { return u->stop || !u->queue.empty() || (!logged.empty() && clock::now() >= next); };
            if (!logged.empty()) u->cv.wait_until(l, next, ready);
            else u->cv.wait_for(l, std::chrono::milliseconds(500), ready);
            if (u->stop) return;
            if (!u->queue.empty()) cmd = std::move(u->queue.front()), u->queue.pop_front(), u->sending = true;
            else if (!logged.empty() && clock::now() >= next) log_due = true, query = logged;
        }
        if (!cmd.empty()) {
            const bool q = scpi_is_query(cmd);
            std::string answer;
            if (!link->send(cmd, q ? &answer : nullptr, &why)) say(cmd + ": " + why, 4);
            else if (q) say(answer, 0);
            if (link->closed()) return over();
            if (const auto u = w.lock()) {
                std::lock_guard l(u->mu);
                u->sending = false;
            }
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
            if (link->closed()) return over();
            continue;
        }
        if (!scpi_number(answer, &v)) {
            say(query + " answered " + answer + ": no number in it", 4);
            continue;
        }
        const std::shared_ptr<ScpiFeature::ScpiUi> u = w.lock();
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

ScpiFeature::ScpiUi* ScpiFeature::front() {
    for (const auto& [id, u] : tabs_)
        if (panels_.tab_in_front(u->tab)) return u.get();
    return nullptr;
}

void ScpiFeature::connect() {
    status_.ask("Instrument (192.168.1.50, host:port, /dev/usbtmc0, /dev/ttyUSB0@9600, USB0::...::INSTR)", last_, [this](const std::string& typed) { connect_to(typed); });
}

void ScpiFeature::connect_to(const std::string& typed) {
    if (typed.empty()) return;
    std::string why;
    const ScpiAddress a = scpi_address(typed, &why);
    if (a.kind == ScpiAddress::kNone) return status_.refuse("Not an instrument's address: " + why);
    last_ = typed;
    auto u = std::make_shared<ScpiUi>();
    u->name = typed, u->addr = a, u->device = scpi_device(a);
    DeviceClaim want;
    want.device = u->device;
    if (a.kind == ScpiAddress::kSerial) want.part = DevicePart::kPort;
    if (const std::string who = devices_.devices().in_the_way(want, "scpi"); !who.empty()) return status_.notify(typed + " is in use: " + who, 1);
    u->lines.emplace_back("Connecting\xE2\x80\xA6", 4);
    u->queue.emplace_back("*IDN?");
    u->lines.emplace_back("> *IDN?", 3);
    panels_.view_open(&u->tab, ("Instrument: " + typed).c_str());
    tabs_[u->tab] = u;
    fill(*u);
    if (a.kind != ScpiAddress::kVisa) return start(u);
    const std::string* const root = workspace_.open_folder();
    u->over = true;  // (not connecting yet)
    python_.python_exe_when(root ? *root : std::string(), [this, w = std::weak_ptr<ScpiUi>(u)](const std::string& python) {
        const std::shared_ptr<ScpiUi> x = w.lock();
        if (!x || !panels_.tab_open(x->tab)) return;
        x->addr.python = python;
        start(x);
    });
}

void ScpiFeature::fill(ScpiUi& u) {
    if (!panels_.tab_open(u.tab)) return;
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
    put(u.name + "  \xC2\xB7 i sends a command, l logs a reading" + (u.logging.empty() ? "" : ", x stops logging") + (u.samples ? ", s saves the log as CSV" : ""), 3);
    if (!u.logging.empty()) put("Logging " + u.logging + value + " (" + std::to_string(u.samples) + (u.samples == 1 ? " reading)" : " readings)"), 4);
    put("", 0);
    for (const auto& [l, st] : u.lines) put(l, st);
    const i64 last = static_cast<i64>(off.size()) - 1;
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), last, 0);
}

void ScpiFeature::closed(u64 tab) {
    if (const auto it = tabs_.find(tab); it != tabs_.end()) it->second->end();  // (forgotten in done, once its thread is over)
}

void ScpiFeature::done() {
    for (auto it = tabs_.begin(); it != tabs_.end();) {
        ScpiUi& u = *it->second;
        std::vector<std::pair<std::string, u8>> said;
        std::vector<std::pair<double, double>> values;
        bool ended, connected, over;
        {
            std::lock_guard l(u.mu);
            over = u.over;
            said.swap(u.said), values.swap(u.values);
            u.posted = false;
            ended = u.ended, connected = u.connected;
        }
        if (!u.lines.empty() && u.lines.front().first == "Connecting\xE2\x80\xA6" && (connected || ended)) {
            u.lines.front().first = connected ? "Connected" : "Not connected";
            ended = true;  // (the tab filled again)
        }
        if (over && !u.gone.empty()) {
            u.lines.emplace_back("Let go of", 4);
            ended = true;
            for (const auto& gone : std::exchange(u.gone, {})) gone({});
        }
        if (!panels_.tab_open(u.tab)) {  // (its tab closed: the link too, forgotten once its thread is over: the window never waits for it)
            u.end();
            if (over) it = tabs_.erase(it);
            else ++it;
            continue;
        }
        const bool any = !said.empty();
        for (auto& s : said) u.lines.push_back(std::move(s));
        log_values(u, values);
        if (u.ended && !u.logging.empty()) stop_log(u);  // (its link is over)
        if (any || !values.empty() || ended) fill(u);
        ++it;
    }
}

bool ScpiFeature::busy() const {
    for (const auto& [id, u] : tabs_) {
        std::lock_guard l(u->mu);
        if (u->posted || u->sending || (!u->queue.empty() && !u->ended)) return true;
    }
    return false;
}

u64 ScpiFeature::readings() const {
    u64 n = 0;
    for (const auto& [id, u] : tabs_) {
        std::lock_guard l(u->mu);
        n += u->samples + u->values.size();
    }
    return n;
}

void ScpiFeature::send(ScpiUi& u, std::vector<std::string> cmds) {
    if (!status_.hardware_armed("send to the instrument " + u.name)) return;
    {
        std::lock_guard l(u.mu);
        if (u.ended || u.over) return status_.notify(u.lent ? "The instrument is in use: its tab connects again after that" : "The instrument's link has ended: connect to it again", 1);
        for (std::string& c : cmds) {
            u.lines.emplace_back("> " + c, 3);
            u.queue.push_back(std::move(c));
        }
    }
    u.cv.notify_all();
    fill(u);
}

void ScpiFeature::ask(ScpiUi& u) {
    status_.ask("Send to " + u.name + " (a query ends with ?)", {}, [this, tab = u.tab](const std::string& cmd) {
        if (cmd.empty()) return;
        for (auto& [id, x] : tabs_)
            if (x->tab == tab) return send(*x, {cmd});
    });
}

void ScpiFeature::log(ScpiUi& from) {
    status_.ask("Log (QUERY every SECONDS)", from.logging.empty() ? std::string("MEAS:VOLT? every 1") : from.logging, [this, tab = from.tab](const std::string& typed) -> std::string {
        const size_t e = typed.rfind(" every ");
        const std::string q = e == std::string::npos ? typed : typed.substr(0, e);
        const double every = e == std::string::npos ? 1.0 : std::atof(typed.c_str() + e + 7);
        if (q.empty() || !scpi_is_query(q) || every < 0.01) return "Log what: a query and how often, as MEAS:VOLT? every 0.5";
        for (auto& [id, x] : tabs_) {
            if (x->tab != tab) continue;
            ScpiUi& u = *x;
            if (std::lock_guard l(u.mu); u.ended || u.over) return status_.notify("The instrument's link has ended: connect to it again", 1), std::string();
            const std::string dir = cache_dir() + "/numbers";
            std::string why;
            if (cache_dir().empty() || !fs_mkdirs(dir, &why)) return status_.notify("Nowhere to keep the readings", 1), std::string();
            static u32 made = 0;
            const std::string path = dir + "/scpi-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
            u.origin = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count());  // (for the shared time cursor)
            u.plot = std::make_shared<StreamPlot>(path, u.name, u.origin);
            if (!u.plot->error().empty()) return status_.notify(u.plot->error(), 1), std::string();
            u.quantity = vcd_name(q);
            u.logging = q + " every " + typed.substr(e == std::string::npos ? typed.size() : e + 7);
            if (e == std::string::npos) u.logging += "1";
            u.samples = 0, u.any_value = false;
            running_jobs().begin({.name = "Logging " + u.logging + " of " + u.name, .kind = "recording", .key = "scpi log " + std::to_string(id), .progress = [this, id] {
                const auto it = tabs_.find(id);
                return it == tabs_.end() || !it->second->samples ? std::string() : std::to_string(it->second->samples) + " readings";
            }, .live = [this, id] {
                const auto it = tabs_.find(id);
                return it != tabs_.end() && !it->second->logging.empty();
            }, .stop = [this, id] {
                if (const auto it = tabs_.find(id); it != tabs_.end()) stop_log(*it->second);
            }});
            {
                std::lock_guard l(u.mu);
                u.log_query = q, u.log_every = every;
            }
            u.cv.notify_all();
            u.lines.emplace_back("Logging " + q + " every " + std::to_string(every).substr(0, std::to_string(every).find_last_not_of('0') + 1) + " s", 4);
            panels_.show_waves(path, false, false);
            panels_.view_open(&u.tab, ("Instrument: " + u.name).c_str());
            fill(u);
            return {};
        }
        return {};
    });
}

// Writes readings the link took into the log's wave file and counts them.
void ScpiFeature::log_values(ScpiUi& u, const std::vector<std::pair<double, double>>& values) {
    if (values.empty() || !u.plot) return;
    for (const auto& [t, v] : values) u.plot->values({{u.quantity, v}}, u.origin + static_cast<u64>(t * 1e9));
    u.last_value = values.back().second, u.any_value = true, u.samples += values.size();
    if (u.plot->take_written()) panels_.waves_changed(u.plot->path());
}

void ScpiFeature::stop_log(ScpiUi& u) {
    std::vector<std::pair<double, double>> values;
    {
        std::lock_guard l(u.mu);
        u.log_query.clear();
        values.swap(u.values);  // (readings taken before the stop count too)
    }
    u.cv.notify_all();
    log_values(u, values);
    u.lines.emplace_back("Stopped logging " + u.logging.substr(0, u.logging.find(" every ")) + " (" + std::to_string(u.samples) + " readings)", 4);
    u.logging.clear();
    fill(u);
}

// The editor's lines (the selection, or the line the cursor is on, which
// then moves down one) to the instrument in front last.
void ScpiFeature::send_lines() {
    ScpiUi* to = nullptr;
    for (auto& [id, u] : tabs_)
        if (panels_.tab_open(id)) to = u.get();  // (the one connected last: the largest tab id)
    if (!to) return status_.notify("No instrument is connected (Connect to an instrument (SCPI)…)", 1);
    const std::string code = docs_.front_selection(true);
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
    send(*to, std::move(cmds));
}

bool ScpiFeature::key(const SDL_KeyboardEvent& k) {
    ScpiUi* u = front();
    if (!u || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    switch (k.key) {
        case SDLK_I:
        case SDLK_RETURN:
        case SDLK_KP_ENTER: panels_.key_taken(), ask(*u); return true;
        case SDLK_L: panels_.key_taken(), log(*u); return true;
        case SDLK_X:
            if (u->logging.empty()) return false;
            panels_.key_taken(), stop_log(*u);
            return true;
        case SDLK_S:
            if (!u->samples) return false;
            panels_.key_taken(), plot_csv_ask(workspace_, status_, writes_, u->name, u->plot);
            return true;
        default: return false;
    }
}

}  // namespace blit
