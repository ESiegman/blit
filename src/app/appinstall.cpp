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
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "appinstall.hpp"
#include "scripthooks.hpp"
#include "install.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct InstallFeature::InstallUi {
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
        if (first) u.offers.push_back(m);
        if (u.busy.contains(k) || u.installed.contains(k)) continue;
        status_.install_toast(missing_text(m.key, m.host), install_title(m.key), m.host, [this, key = m.key, host = m.host] { offer(key, host); });
    }
}

void InstallFeature::offer(const std::string& key, const std::string& host) {
    if (!install_) install_ = std::make_shared<InstallUi>();
    InstallUi& u = *install_;
    const std::string title = install_title(key);
    if (!u.busy.insert(install_key(key, host)).second) return status_.notify(title + " on " + machine_name(host) + ": already being installed");
    status_.notify("Finding how to install " + title + " on " + machine_name(host) + "\xE2\x80\xA6");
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

void InstallFeature::done() {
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
            if (!d.log.empty()) status_.keep_message(d.log, 0);
            if (!d.why.empty()) {
                status_.notify(d.why, kError, d.why + (d.log.empty() ? "" : "\n" + d.log));
                continue;
            }
            u.installed.insert(install_key(p.key, p.host));
            status_.notify(p.title + (p.title.ends_with("packages") ? " are" : " is") + " installed on " + where);
            continue;
        }
        if (!p.ok()) {
            u.busy.erase(install_key(p.key, p.host));
            status_.notify(p.why.empty() ? "blit found no way to install " + p.title + " on " + where : p.why, kWarn);
            continue;
        }
        // Asked first, with where each part comes from.
        std::string footer = "From " + joined(p.froms, "; ");
        if (p.root() && !d.host.root) footer += d.host.sudo_free ? "; as root, with sudo" : d.host.sudo ? "; as root, with sudo (its password asked)" : "";
        auto plan = std::make_shared<InstallPlan>(p);
        auto host = std::make_shared<InstallHost>(d.host);
        status_.choose("Install " + p.title + " on " + where + "?", {"Install", "Not now"}, [this, plan, host](int i) {
            if (!install_) return;
            InstallUi& ui = *install_;
            if (i != 0) {
                ui.busy.erase(install_key(plan->key, plan->host));
                return;
            }
            ui.busy.insert(install_key(plan->key, plan->host));  // (let go of if this list was closed, and has been opened again)
            status_.notify("Installing " + plan->title + " on " + machine_name(plan->host) + "\xE2\x80\xA6");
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
        status_.choose_dropped([this, plan] {
            if (install_) install_->busy.erase(install_key(plan->key, plan->host));
        });
        status_.find_ask_footer(footer);
    }
    status_.redraw();
}

void InstallFeature::list() {
    sync();
    InstallUi& u = *install_;
    std::vector<MissingSeen> left;
    for (const MissingSeen& m : u.offers)
        if (!u.installed.contains(install_key(m.key, m.host))) left.push_back(m);
    if (left.empty()) return status_.notify("Nothing blit can install has been found missing");
    std::vector<std::string> items;
    for (const MissingSeen& m : left) items.push_back(install_title(m.key) + " on " + machine_name(m.host));
    status_.choose("Install a missing program", std::move(items), [this, left](int i) {
        if (i >= 0 && static_cast<size_t>(i) < left.size()) offer(left[static_cast<size_t>(i)].key, left[static_cast<size_t>(i)].host);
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
