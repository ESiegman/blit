// Installing what a feature found missing, on the machine it was missing
// from (install.hpp). Each program a warning names (missing.hpp) is offered
// once: a message with Install on it, and the command "Install a missing
// program…" lists every one offered. Choosing one asks that machine what it
// installs with and whether its package lists have it, then asks the owner
// with where it comes from and how big it is; the steps run there on a
// thread, sudo's password (where it needs one) typed into blit's box, and a
// Stop on the message that says so (and in that command's list) ends them.
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#include "appinstall.hpp"
#include "scripthooks.hpp"
#include "install.hpp"
#include "missing.hpp"
#include "remote.hpp"

namespace blit {

struct InstallFeature::InstallUi {
    u64 gen = ~0ull;
    std::map<std::string, u64> told;      // key \x1f host: how often it had been needed when last offered
    std::vector<MissingSeen> offers;      // those blit can install, in the order found
    std::set<std::string> installed;      // installed since
    std::set<std::string> busy;           // being planned or installed
    struct Running {
        std::string title, host;
        std::stop_source stop;
    };
    std::map<std::string, Running> running;  // the installs under way, each with what stops it
    int pending = 0;                         // plans being made and installs under way
    std::map<std::string, InstallHost> hosts;  // each machine, as asked once
};

namespace {

std::string install_key(const std::string& key, const std::string& host) { return key + '\x1f' + host; }

std::string missing_text(const std::string& key, const std::string& host) {
    const std::string title = install_title(key);
    return title + (title.ends_with("packages") || title.ends_with("tools") ? " are" : " is") + " not installed on " + machine_name(host);
}

std::string installing_text(const std::string& title, const std::string& host) { return "Installing " + title + " on " + machine_name(host) + "\xE2\x80\xA6"; }

std::string joined(const std::vector<std::string>& v, std::string_view sep) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : std::string(sep)) + x;
    return s;
}

}  // namespace

void InstallFeature::sync() {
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
        if (first) {  // (ESP-IDF for another chip: in the place of the one before)
            std::erase_if(u.offers, [&](const MissingSeen& o) { return o.host == m.host && install_title(o.key) == install_title(m.key); });
            u.offers.push_back(m);
        }
        if (u.busy.contains(k) || u.installed.contains(k)) continue;
        status_.install_toast(missing_text(m.key, m.host), install_title(m.key), m.host, [this, key = m.key, host = m.host] { offer(key, host); });
    }
}

void InstallFeature::offer(const std::string& key, const std::string& host) {
    if (!install_) install_ = std::make_shared<InstallUi>();
    InstallUi& u = *install_;
    const std::string title = install_title(key);
    if (u.running.contains(install_key(key, host))) return installing(install_key(key, host), title + " on " + machine_name(host) + ": already being installed");
    if (!u.busy.insert(install_key(key, host)).second) return status_.notify(title + " on " + machine_name(host) + ": already being installed");
    status_.notify("Finding how to install " + title + " on " + machine_name(host) + "\xE2\x80\xA6");
    ++u.pending;
    const auto asked = u.hosts.find(host);
    tasks_.job([this, key, host, h = asked == u.hosts.end() ? InstallHost{} : asked->second](std::stop_token) mutable -> std::function<void()> {
        InstallPlan plan;
        if (!h.os.empty() || install_probe(host, &h, &plan.why)) plan = install_plan(host, h, key);
        else plan.key = key, plan.host = host, plan.title = install_title(key);
        return [this, h, plan] {
            if (!h.os.empty()) install_->hosts[plan.host] = h;
            planned(plan, h);
        };
    });
}

// Said with a Stop on it.
void InstallFeature::installing(const std::string& k, const std::string& text) {
    status_.notify_act(text, 0, "Stop", [this, k] { stop(k); });
}

void InstallFeature::stop(const std::string& k) {
    const auto it = install_->running.find(k);
    if (it == install_->running.end()) return status_.notify("It has ended already");
    status_.notify("Stopping the install of " + it->second.title + " on " + machine_name(it->second.host) + "\xE2\x80\xA6");
    std::stop_source(it->second.stop).request_stop();
}

void InstallFeature::ran(const InstallPlan& p, const std::string& why, const std::string& log, bool stopped) {
    InstallUi& u = *install_;
    --u.pending;
    u.running.erase(install_key(p.key, p.host));
    status_.unnotify(installing_text(p.title, p.host));
    u.busy.erase(install_key(p.key, p.host));
    if (!log.empty()) status_.keep_message(log, 0);
    if (stopped && !why.empty()) return status_.notify("Stopped installing " + p.title + " on " + machine_name(p.host) + ": some of it may be there");
    if (!why.empty()) return status_.notify(why, kError, why + (log.empty() ? "" : "\n" + log));
    u.installed.insert(install_key(p.key, p.host));
    status_.notify(p.title + (p.title.ends_with("packages") || p.title.ends_with("tools") ? " are" : " is") + " installed on " + machine_name(p.host));
}

void InstallFeature::planned(const InstallPlan& p, const InstallHost& h) {
    InstallUi& u = *install_;
    --u.pending;
    const std::string where = machine_name(p.host);
    if (!p.ok()) {
        u.busy.erase(install_key(p.key, p.host));
        return status_.notify(p.why.empty() ? "blit found no way to install " + p.title + " on " + where : p.why, kWarn);
    }
    // Asked first, with where each part comes from.
    std::string footer = "From " + joined(p.froms, "; ");
    if (p.root() && !h.root) footer += h.sudo_free ? "; as root, with sudo" : h.sudo ? "; as root, with sudo (its password asked)" : "";
    auto plan = std::make_shared<InstallPlan>(p);
    auto host = std::make_shared<InstallHost>(h);
    status_.choose("Install " + p.title + " on " + where + "?", {"Install" + (p.total.empty() ? "" : " (it fetches " + p.total + ")"), "Not now"}, [this, plan, host](int i) {
        if (!install_) return;
        InstallUi& ui = *install_;
        if (i != 0) {
            ui.busy.erase(install_key(plan->key, plan->host));
            return;
        }
        ui.busy.insert(install_key(plan->key, plan->host));  // (let go of if this list was closed, and has been opened again)
        const std::string k = install_key(plan->key, plan->host);
        installing(k, installing_text(plan->title, plan->host));
        ++ui.pending;
        std::stop_source stopper = tasks_.job(JobFacts{.name = "Installing " + plan->title, .kind = "install", .machine = plan->host, .note = installing_text(plan->title, plan->host)}, [this, plan, host](std::stop_token stop) -> std::function<void()> {
            std::mutex log_mu;
            std::vector<std::string> lines;
            const std::string asked = "sudo's password on " + machine_name(plan->host) + ", to install " + plan->title;
            const std::string why = install_run(
                *plan, *host,
                [&](std::string_view line) {
                    std::lock_guard lock(log_mu);
                    lines.emplace_back(line);
                    if (lines.size() > 400) lines.erase(lines.begin());
                },
                [&]() { return Remote::ask(plan->host, asked, true, stop); }, stop);
            std::string log;
            for (size_t n = lines.size() > 30 ? lines.size() - 30 : 0; n < lines.size(); ++n) log += (log.empty() ? "" : "\n") + lines[n];
            return [this, plan, why, log, stopped = stop.stop_requested()] { ran(*plan, why, log, stopped); };
        });
        ui.running[k] = {plan->title, plan->host, std::move(stopper)};
    });
    status_.choose_dropped([this, plan] {
        if (install_) install_->busy.erase(install_key(plan->key, plan->host));
    });
    status_.find_ask_footer(footer);
    status_.redraw();
}

void InstallFeature::list() {
    sync();
    InstallUi& u = *install_;
    std::vector<std::string> under_way, items;  // (those being installed first: chosen, stopped)
    for (const auto& [k, r] : u.running) under_way.push_back(k), items.push_back("Stop installing " + r.title + " on " + machine_name(r.host));
    std::vector<MissingSeen> left;
    for (const MissingSeen& m : u.offers)
        if (const std::string k = install_key(m.key, m.host); !u.installed.contains(k) && !u.running.contains(k)) left.push_back(m);
    if (left.empty() && items.empty()) return status_.notify("Nothing blit can install has been found missing");
    for (const MissingSeen& m : left) items.push_back(install_title(m.key) + " on " + machine_name(m.host));
    status_.choose("Install a missing program", std::move(items), [this, left, under_way](int i) {
        if (i < 0) return;
        size_t at = static_cast<size_t>(i);
        if (at < under_way.size()) return stop(under_way[at]);
        if ((at -= under_way.size()) < left.size()) offer(left[at].key, left[at].host);
    });
}

bool InstallFeature::idle() const { return !install_ || install_->pending == 0 || status_.asking(); }  // (or waiting for sudo's password)

std::string InstallFeature::plan_dump(const std::string& key, const std::string& host) {
    InstallHost h;
    std::string why;
    if (!install_probe(host, &h, &why)) return "probe failed: " + why;
    const InstallPlan p = install_plan(host, h, key);
    if (!p.ok()) return "no way: " + p.why;
    std::string out = "from " + joined(p.froms, "; ");
    for (const InstallStep& st : p.steps) out += " | " + st.what + (st.root ? " (as root)" : "");
    return out;
}

std::string InstallFeature::dump() {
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
