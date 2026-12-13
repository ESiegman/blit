// Installing what a feature found missing, on the machine it was missing
// from (install.hpp). Each program a warning names (missing.hpp) is offered
// once: a message with Install on it, and the command "Install a missing
// program…" lists every one offered. Choosing one asks that machine what it
// installs with and whether its package lists have it, then asks the owner
// with where it comes from and how big it is; the steps run there on a
// thread, sudo's password (where it needs one) typed into blit's box.
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "scripthooks.hpp"
#include "install.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct App::InstallUi {
    u64 gen = ~0ull;
    std::map<std::string, u64> told;      // key \x1f host: how often it had been needed when last offered
    std::vector<MissingSeen> offers;      // those blit can install, in the order found
    std::set<std::string> installed;      // installed since
    std::set<std::string> busy;           // being planned or installed
    int pending = 0;                      // threads whose answer has not been taken
    struct Done {
        bool ran = false;  // (else a plan)
        InstallPlan plan;
        InstallHost host;
        std::string why;   // a run's: "" it worked
        std::string log;
    };
    std::mutex mu;
    std::map<std::string, InstallHost> hosts;  // (under mu) each machine, as asked once
    std::vector<Done> done;                    // (under mu) for the main thread
    std::vector<std::jthread> threads;
};

namespace {

std::string install_key(const std::string& key, const std::string& host) { return key + '\x1f' + host; }

std::string missing_text(const std::string& key, const std::string& host) {
    const std::string title = install_title(key);
    return title + (title.ends_with("packages") ? " are" : " is") + " not installed on " + machine_name(host);
}

std::string joined(const std::vector<std::string>& v, std::string_view sep) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : std::string(sep)) + x;
    return s;
}

}  // namespace

void App::install_sync() {
    if (!install_) install_ = std::make_shared<InstallUi>();
    InstallUi& u = *install_;
    const u64 gen = missing_generation();
    if (gen == u.gen) return;
    u.gen = gen;
    for (const MissingSeen& m : missing_seen()) {
        // (Offered each time a feature needs it again, unless it is being installed.)
        const std::string k = install_key(m.key, m.host);
        u64& told = u.told[k];
        if (m.times <= told || !install_known(m.key)) {
            told = std::max(told, m.times);
            continue;
        }
        const bool first = told == 0;
        told = m.times;
        if (first) u.offers.push_back(m);
        if (!script_ || u.busy.contains(k) || u.installed.contains(k)) continue;
        std::erase_if(script_->toasts, [&](const ScriptUi::Toast& t) { return t.act && t.text == missing_text(m.key, m.host); });  // (one offer of it at a time)
        // What needed it may have said so already, in fuller words ("No
        // language server for CMake: none of neocmakelsp or ... is
        // installed"): that one toast gets the button, not a second toast.
        ScriptUi::Toast* said = nullptr;
        for (ScriptUi::Toast& t : script_->toasts)
            if (!t.act && toast_says_missing(t.text, install_title(m.key), m.host)) said = &t;
        if (said) {
            said->action = "Install";
            said->act = [this, key = m.key, host = m.host] { install_offer(key, host); };
            said->level = std::max(said->level, static_cast<int>(kWarn));
            said->box = {};
            said->font = ~0u;
            dirty_ = true;
            continue;
        }
        ScriptUi::Toast t;
        t.text = missing_text(m.key, m.host);
        t.level = kWarn;
        t.action = "Install";
        t.act = [this, key = m.key, host = m.host] { install_offer(key, host); };
        keep_message(t.text, kWarn);
        a11y_say(t.text + " (Install: Press the message's button)", false);
        script_->toasts.push_back(std::move(t));
        toast_room();
        dirty_ = true;
    }
}

// A click on a message: its close button shuts it; its button (only the
// button: a click to get rid of a message must never do what it offers)
// does what it says; anywhere else on it, nothing (the click is the
// message's, not the text's under it).
bool App::toast_mouse_down(const SDL_MouseButtonEvent& b) {
    if (!script_ || b.button != SDL_BUTTON_LEFT) return false;
    const int x = static_cast<int>(b.x * density_), y = static_cast<int>(b.y * density_);
    auto in = [&](const int* r) { return r[2] > 0 && x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3]; };
    auto& ts = script_->toasts;
    for (size_t i = ts.size(); i-- > 0;) {
        const ScriptUi::Toast& t = ts[i];
        if (t.w <= 0 || x < t.x || x >= t.x + t.w || y < t.y || y >= t.y + t.h) continue;
        if (in(t.close_box)) {
            toast_drop(i, false);
        } else if (t.act && in(t.act_box)) {
            auto act = t.act;
            ts.erase(ts.begin() + static_cast<std::ptrdiff_t>(i));
            toast_hover(-1, -1);
            act();
        }
        dirty_ = true;
        return true;
    }
    return false;
}

// A message gone from the boxes: closed, pushed out by others, or its time
// up. An offer on it not taken (Install, Trust, Debug the core) stays with
// the message in the Messages list, where its button still works.
void App::toast_drop(size_t i, bool taken) {
    if (!script_ || i >= script_->toasts.size()) return;
    ScriptUi& s = *script_;
    ScriptUi::Toast t = std::move(s.toasts[i]);
    s.toasts.erase(s.toasts.begin() + static_cast<std::ptrdiff_t>(i));
    if (!taken && t.act && t.action != "All of it") {
        std::erase_if(s.offers, [&](const ScriptUi::Offer& o) { return o.text == t.text; });
        s.offers.push_back({t.text, t.action, t.act});
        if (s.offers.size() > 20) s.offers.erase(s.offers.begin());
    }
    if (s.toasts.empty()) toast_hover(-1, -1);
    dirty_ = true;
}

// Room for the message just added: three on show at most. The one just
// added always shows; of the others a plain note goes first, then a
// warning, then an error, and a message with a button last (its offer
// kept: toast_drop), the oldest first of each.
void App::toast_room() {
    if (!script_) return;
    auto& ts = script_->toasts;
    while (ts.size() > 3) {
        size_t victim = 0;
        int low = 99;
        for (size_t i = 0; i + 1 < ts.size(); ++i) {
            const int rank = ts[i].act && ts[i].action != "All of it" ? 9 : ts[i].level;
            if (rank < low) low = rank, victim = i;
        }
        toast_drop(victim, false);
    }
}

// The pointer over the messages (px; -1 -1 for nowhere): their time stands
// still while it is, and starts again (with a moment more) once it leaves.
void App::toast_hover(int px, int py) {
    if (!script_) return;
    bool over = false;
    for (const ScriptUi::Toast& t : script_->toasts)
        if (t.w > 0 && px >= t.x && px < t.x + t.w && py >= t.y && py < t.y + t.h) over = true;
    const u64 now = now_ns();
    for (ScriptUi::Toast& t : script_->toasts) {
        if (over && !t.held) {
            t.held = true;
            t.left = t.until > now ? t.until - now : 0;
        } else if (!over && t.held) {
            t.held = false;
            if (t.until) t.until = now + std::max<u64>(t.left, 2'000'000'000ull);
        }
    }
}

// Esc, or "Dismiss the messages": every box shut (their offers kept).
bool App::toasts_dismiss() {
    if (!script_ || script_->toasts.empty()) return false;
    while (!script_->toasts.empty()) toast_drop(script_->toasts.size() - 1, false);
    return true;
}

// "Do what the message offers": the newest message with a button, its
// button; else the newest offer kept from one that went.
bool App::toast_act_newest() {
    if (!script_) return false;
    auto& ts = script_->toasts;
    for (size_t i = ts.size(); i-- > 0;)
        if (ts[i].act) {
            auto act = ts[i].act;
            ts.erase(ts.begin() + static_cast<std::ptrdiff_t>(i));
            toast_hover(-1, -1);
            dirty_ = true;
            act();
            return true;
        }
    if (!script_->offers.empty()) {
        auto act = std::move(script_->offers.back().act);
        script_->offers.pop_back();
        dirty_ = true;
        if (act) act();
        return true;
    }
    return false;
}

// The word of the offer kept with a message (by its text), or "".
std::string App::toast_offer(const std::string& text) const {
    if (!script_) return {};
    for (size_t i = script_->offers.size(); i-- > 0;)
        if (script_->offers[i].text == text) return script_->offers[i].action;
    return {};
}

// The kept offer of a message (by its text) taken: done, and kept no more.
bool App::toast_offer_take(const std::string& text) {
    if (!script_) return false;
    for (size_t i = script_->offers.size(); i-- > 0;)
        if (script_->offers[i].text == text) {
            auto act = std::move(script_->offers[i].act);
            script_->offers.erase(script_->offers.begin() + static_cast<std::ptrdiff_t>(i));
            dirty_ = true;
            if (act) act();
            return true;
        }
    return false;
}

void App::install_offer(const std::string& key, const std::string& host) {
    if (!install_) install_ = std::make_shared<InstallUi>();
    InstallUi& u = *install_;
    const std::string title = install_title(key);
    if (!u.busy.insert(install_key(key, host)).second) return notify(title + " on " + machine_name(host) + ": already being installed");
    notify("Finding how to install " + title + " on " + machine_name(host) + "\xE2\x80\xA6");
    ++u.pending;
    std::shared_ptr<InstallUi> keep = install_;
    u.threads.emplace_back([keep, key, host](std::stop_token) {
        InstallUi::Done d;
        {
            std::unique_lock lock(keep->mu);
            auto it = keep->hosts.find(host);
            if (it != keep->hosts.end()) d.host = it->second;
        }
        bool known = !d.host.os.empty();
        if (!known) {
            known = install_probe(host, &d.host, &d.plan.why);
            if (known) {
                std::lock_guard lock(keep->mu);
                keep->hosts[host] = d.host;
            }
        }
        if (known) {
            d.plan = install_plan(host, d.host, key);
        } else {
            d.plan.key = key, d.plan.host = host, d.plan.title = install_title(key);
        }
        {
            std::lock_guard lock(keep->mu);
            keep->done.push_back(std::move(d));
        }
        post_wake(Wake::kInstall);
    });
}

void App::install_done() {
    if (!install_) return;
    InstallUi& u = *install_;
    std::vector<InstallUi::Done> done;
    {
        std::lock_guard lock(u.mu);
        done.swap(u.done);
    }
    for (InstallUi::Done& d : done) {
        --u.pending;
        const InstallPlan& p = d.plan;
        const std::string where = machine_name(p.host);
        if (d.ran) {
            u.busy.erase(install_key(p.key, p.host));
            if (!d.log.empty()) keep_message(d.log);
            if (!d.why.empty()) {
                notify(d.why, kError, d.why + (d.log.empty() ? "" : "\n" + d.log));
                continue;
            }
            u.installed.insert(install_key(p.key, p.host));
            notify(p.title + (p.title.ends_with("packages") ? " are" : " is") + " installed on " + where);
            continue;
        }
        if (!p.ok()) {
            u.busy.erase(install_key(p.key, p.host));
            notify(p.why.empty() ? "blit found no way to install " + p.title + " on " + where : p.why, kWarn);
            continue;
        }
        // Asked first, with where each part comes from.
        std::string footer = "From " + joined(p.froms, "; ");
        if (p.root() && !d.host.root) footer += d.host.sudo_free ? "; as root, with sudo" : d.host.sudo ? "; as root, with sudo (its password asked)" : "";
        auto plan = std::make_shared<InstallPlan>(p);
        auto host = std::make_shared<InstallHost>(d.host);
        find_choose_item("Install " + p.title + " on " + where + "?", {"Install", "Not now"}, [this, plan, host](int i) {
            if (!install_) return;
            InstallUi& ui = *install_;
            if (i != 0) {
                ui.busy.erase(install_key(plan->key, plan->host));
                return;
            }
            notify("Installing " + plan->title + " on " + machine_name(plan->host) + "\xE2\x80\xA6");
            ++ui.pending;
            std::shared_ptr<InstallUi> keep = install_;
            ui.threads.emplace_back([keep, plan, host](std::stop_token stop) {
                InstallUi::Done r;
                r.ran = true;
                r.plan = *plan;
                r.host = *host;
                std::mutex log_mu;
                std::vector<std::string> lines;
                const std::string asked = "sudo's password on " + machine_name(plan->host) + ", to install " + plan->title;
                r.why = install_run(
                    *plan, *host,
                    [&](std::string_view line) {
                        std::lock_guard lock(log_mu);
                        lines.emplace_back(line);
                        if (lines.size() > 400) lines.erase(lines.begin());
                    },
                    [&]() { return Remote::ask(plan->host, asked, true, stop); }, stop);
                for (size_t n = lines.size() > 30 ? lines.size() - 30 : 0; n < lines.size(); ++n) r.log += (r.log.empty() ? "" : "\n") + lines[n];
                {
                    std::lock_guard lock(keep->mu);
                    keep->done.push_back(std::move(r));
                }
                post_wake(Wake::kInstall);
            });
        });
        find_ask_footer(footer);
    }
    dirty_ = true;
}

void App::install_list() {
    install_sync();
    InstallUi& u = *install_;
    std::vector<MissingSeen> left;
    for (const MissingSeen& m : u.offers)
        if (!u.installed.contains(install_key(m.key, m.host))) left.push_back(m);
    if (left.empty()) return notify("Nothing blit can install has been found missing");
    std::vector<std::string> items;
    for (const MissingSeen& m : left) items.push_back(install_title(m.key) + " on " + machine_name(m.host));
    find_choose_item("Install a missing program", std::move(items), [this, left](int i) {
        if (i >= 0 && static_cast<size_t>(i) < left.size()) install_offer(left[static_cast<size_t>(i)].key, left[static_cast<size_t>(i)].host);
    });
}

std::string App::toast_dump() {
    std::string out;
    if (script_)
        for (const ScriptUi::Toast& t : script_->toasts) out += (out.empty() ? "" : " | ") + t.text + (t.action.empty() ? "" : " [" + t.action + "]");
    return out.empty() ? "no messages" : out;
}

void App::toast_click_newest() {
    if (!script_) return;
    auto& ts = script_->toasts;
    for (size_t i = ts.size(); i-- > 0;)
        if (ts[i].act) {
            auto act = ts[i].act;
            ts.erase(ts.begin() + static_cast<std::ptrdiff_t>(i));
            act();
            return;
        }
}

// For the tests: each message on show, newest first: where its box, its
// close button and its button were drawn (points), and whether its time
// stands still.
std::string App::toast_boxes_dump() {
    if (!script_ || script_->toasts.empty()) return "no messages";
    auto p = [&](int px) { return std::to_string(static_cast<int>(std::lround(px / density_))); };
    auto box = [&](const int* r) { return r[2] > 0 ? p(r[0]) + "," + p(r[1]) + " " + p(r[2]) + "x" + p(r[3]) : std::string("none"); };
    std::string out;
    for (size_t i = script_->toasts.size(); i-- > 0;) {
        const ScriptUi::Toast& t = script_->toasts[i];
        const int whole[4] = {t.x, t.y, t.w, t.h};
        out += (out.empty() ? "" : " | ") + t.text.substr(0, t.text.find('\n')) + ": box " + box(whole) + " close " + box(t.close_box) + " button " + box(t.act_box) +
               (t.held ? " held" : "");
    }
    return out;
}

bool App::install_idle() const { return !install_ || install_->pending == 0 || find_ask_id() != 0; }  // (or waiting for sudo's password)

std::string App::install_plan_dump(const std::string& key, const std::string& host) {
    InstallHost h;
    std::string why;
    if (!install_probe(host, &h, &why)) return "probe failed: " + why;
    const InstallPlan p = install_plan(host, h, key);
    if (!p.ok()) return "no way: " + p.why;
    std::string out = "from " + joined(p.froms, "; ");
    for (const InstallStep& st : p.steps) out += " | " + st.what + (st.root ? " (as root)" : "");
    return out;
}

std::string App::install_dump() {
    if (!install_) return "no installs";
    InstallUi& u = *install_;
    std::string out;
    for (const MissingSeen& m : u.offers) {
        const std::string k = install_key(m.key, m.host);
        out += (out.empty() ? "" : " | ") + install_title(m.key) + " on " + machine_name(m.host) +
               (u.installed.contains(k) ? " (installed)" : u.busy.contains(k) ? " (busy)" : "");
    }
    return out.empty() ? "nothing offered" : out;
}

}  // namespace blit
