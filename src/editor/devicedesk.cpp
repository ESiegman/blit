// Who is using each device, one owner at a time (devicedesk.hpp).
#include "devicedesk.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

#include "build.hpp"
#include "flash.hpp"
#include "remote.hpp"
#include "serial.hpp"

namespace blit {

namespace {

bool share(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    return std::ranges::any_of(a, [&](const std::string& x) { return std::ranges::find(b, x) != b.end(); });
}

// The same claim of the same holder.
bool same_claim(const DeviceClaim& a, const DeviceClaim& b) { return a.holder == b.holder && a.key == b.key && a.part == b.part; }

std::string joined(const std::vector<std::string>& w) {
    std::string out;
    for (size_t i = 0; i < w.size(); ++i) out += (i == 0 ? "" : i + 1 == w.size() ? " and " : ", ") + w[i];
    return out;
}

}  // namespace

bool same_device(const DeviceId& a, const DeviceId& b) {
    if (a.host != b.host) return false;
    if (share(a.ports, b.ports)) return true;
    if (!a.address.empty() || !b.address.empty()) return a.address == b.address;
    if (!a.serial.empty() && !b.serial.empty())
        return a.serial == b.serial || stlink_serial_bytes(a.serial) == stlink_serial_bytes(b.serial);
    // (One has no serial number: by its ids, else its kind. Ports that both
    // say, and that differ, are two devices of one kind.)
    if (!a.ports.empty() && !b.ports.empty()) return false;
    if (!a.usb.empty() && !b.usb.empty()) return a.usb == b.usb;
    return !a.kind.empty() && a.kind == b.kind;
}

DeviceId board_device(const Board& b, const std::string& host) {
    DeviceId d;
    d.host = host;
    d.usb = b.probe_usb;
    d.serial = b.probe;
    d.kind = b.probe_kind;
    if (!b.port.empty()) d.ports.push_back(b.port);
    if (host.empty() && !b.port.empty())  // (a link of /dev/serial/by-id: the port it is, too)
        if (std::string real = serial_device(b.port); !real.empty() && real != b.port) d.ports.push_back(std::move(real));
    if (!b.probe_gdb.empty()) d.ports.push_back(b.probe_gdb);
    if (d.kind.empty() && (d.usb.empty() || d.usb.starts_with("0403:")))
        if (const FlashTool* t = flash_tool(flash_tool_for(b)); t && t->kind == "program") d.kind = "ftdi";  // (an FPGA's cable)
    return d;
}

std::string device_host(const std::string& root) {
    std::string host, there;
    split_remote(root, &host, &there);
    return host;
}

DeviceClaim board_claim(const Board& b, const std::string& root, std::string what) {
    DeviceClaim c;
    c.device = board_device(b, device_host(root));
    c.what = std::move(what);
    return c;
}

bool device_clash(const DeviceClaim& a, const DeviceClaim& b) {
    if (a.part != DevicePart::kPort && b.part != DevicePart::kPort && a.device.host == b.device.host && (a.device.nothing() || b.device.nothing())) return true;
    if (!same_device(a.device, b.device)) return false;
    if (a.part == DevicePart::kWhole || b.part == DevicePart::kWhole) return true;
    if (a.part != b.part) return false;
    // (Two ports of one device are two; one not known yet may be either.)
    return a.part == DevicePart::kDebug || a.device.ports.empty() || b.device.ports.empty() || share(a.device.ports, b.device.ports);
}

void DeviceDesk::holder(DeviceHolder h) { holders_.push_back(std::move(h)); }

const DeviceHolder* DeviceDesk::named(std::string_view name) const {
    const auto it = std::ranges::find(holders_, name, &DeviceHolder::name);
    return it == holders_.end() ? nullptr : &*it;
}

std::vector<DeviceClaim> DeviceDesk::held(bool waiting_too) const {
    std::vector<DeviceClaim> out;
    for (const DeviceHolder& h : holders_)
        for (DeviceClaim& c : h.claims()) {
            if (c.waiting && !waiting_too) continue;
            c.holder = h.name;
            out.push_back(std::move(c));
        }
    return out;
}

std::vector<DeviceClaim> DeviceDesk::claims() const {
    std::vector<DeviceClaim> out;
    for (const Loan& l : loans_)
        if (!l.taken) out.push_back(l.want);
    for (DeviceClaim& c : held(false)) out.push_back(std::move(c));
    return out;
}

std::string DeviceDesk::in_the_way(const DeviceClaim& want, std::string_view but) const {
    std::vector<std::string> who;
    for (const DeviceClaim& c : claims())
        if ((but.empty() || c.holder != but) && device_clash(want, c)) who.push_back(c.what);
    return joined(who);
}

void DeviceDesk::borrow(const DeviceClaim& want, std::function<void(u64, std::string)> go) { lend(want, std::move(go), false); }

void DeviceDesk::take(const DeviceClaim& want, std::function<void(std::string)> go) {
    lend(want, [go = std::move(go)](u64, std::string why) { go(std::move(why)); }, true);
}

void DeviceDesk::lend(const DeviceClaim& want, std::function<void(u64, std::string)> go, bool taken) {
    for (const Loan& l : loans_)
        if (device_clash(want, l.want)) return go(0, "The device is in use: " + l.want.what);
    Loan l;
    l.id = next_++;
    l.want = want;
    l.go = std::move(go);
    l.taken = taken;
    for (DeviceClaim& c : held(false)) {
        if ((taken && c.holder == want.holder) || !device_clash(want, c)) continue;
        const DeviceHolder* h = named(c.holder);
        if (!c.busy.empty() || !h || !h->let_go) return l.go(0, "The device is in use: " + c.what + (c.busy.empty() ? std::string() : " (" + c.busy + ")"));
        l.from.push_back(std::move(c));
    }
    const u64 id = l.id;
    const std::vector<DeviceClaim> ask = l.from;
    l.asked = ask.size();
    loans_.push_back(std::move(l));
    if (ask.empty()) return begin(id);
    // (Each asked once all are counted: one may answer before this goes on.)
    for (const DeviceClaim& c : ask)
        if (const DeviceHolder* h = named(c.holder)) {
            const auto let_go = h->let_go;
            let_go(c, [this, id, c](std::string why) { answered(id, c, why); });
        }
}

void DeviceDesk::answered(u64 id, const DeviceClaim& c, const std::string& why) {
    const auto it = std::ranges::find(loans_, id, &Loan::id);
    if (it == loans_.end() || it->started || !it->asked) return;
    --it->asked;
    if (!why.empty()) {
        it->why = why;
        std::erase_if(it->from, [&](const DeviceClaim& x) { return same_claim(x, c); });  // (it still has it)
    }
    if (!it->asked) begin(id);
}

void DeviceDesk::begin(u64 id) {
    const auto it = std::ranges::find(loans_, id, &Loan::id);
    if (it == loans_.end()) return;
    it->started = true;
    const auto go = std::exchange(it->go, nullptr);
    if (!it->why.empty() || it->taken) {
        Loan l = std::move(*it);
        loans_.erase(it);
        go(0, l.why);
        // (Taken for good: whoever took it claims it by now, and the others
        // wait. Not to be had: given back at once.)
        return back(std::move(l.from), DeviceAfter::kAsWas);
    }
    go(id, {});
}

void DeviceDesk::give_back(u64 loan, const DeviceLeft& left) {
    const auto it = std::ranges::find(loans_, loan, &Loan::id);
    if (it == loans_.end()) return;
    std::vector<DeviceClaim> from = std::move(it->from);
    const DeviceClaim want = std::move(it->want);
    loans_.erase(it);
    // (Those that wait from an earlier loan of this device: it holds what this one left.)
    if (left.how != DeviceAfter::kAsWas)
        for (Parked& p : parked_)
            if (device_clash(p.claim, want)) p.left = left;
    back(std::move(from), left);
}

void DeviceDesk::back(std::vector<DeviceClaim> from, const DeviceLeft& left) {
    // (Before those that have waited longer: whoever had it last has it again,
    // and one that let go for that one goes on waiting for it.)
    std::vector<Parked> all;
    for (DeviceClaim& c : from) all.push_back({std::move(c), left});
    parked_.insert(parked_.begin(), std::make_move_iterator(all.begin()), std::make_move_iterator(all.end()));
    look();
}

void DeviceDesk::look() {
    if (looking_ || !waiting()) return;
    looking_ = true;
    for (size_t i = 0; i < parked_.size();) {
        const DeviceClaim c = parked_[i].claim;
        const std::vector<DeviceClaim> now = held(true);
        if (std::ranges::any_of(now, [&](const DeviceClaim& o) { return o.holder != c.holder && device_clash(o, c); }) || std::ranges::any_of(loans_, [&](const Loan& l) { return device_clash(l.want, c); })) {
            ++i;
            continue;
        }
        const DeviceLeft left = parked_[i].left;
        parked_.erase(parked_.begin() + static_cast<long>(i));
        if (const DeviceHolder* h = named(c.holder); h && h->take_back) {
            const auto take_back = h->take_back;
            take_back(c, left);
            i = 0;  // (what it did may have changed who holds what)
        }
    }
    looking_ = false;
}

void DeviceDesk::wait(DeviceClaim claim) {
    std::vector<DeviceClaim> one;
    one.push_back(std::move(claim));
    back(std::move(one), {});
}

void DeviceDesk::end(const DeviceClaim& c, std::function<void(std::string)> gone) {
    const DeviceHolder* h = named(c.holder);
    if (!h || !h->let_go) return gone(c.what + " cannot be stopped from here");
    const auto let_go = h->let_go;
    let_go(c, std::move(gone));
}

void DeviceDesk::forget(std::string_view holder, u64 key) {
    const auto its = [&](const DeviceClaim& c) { return c.holder == holder && (!key || c.key == key); };
    std::erase_if(parked_, [&](const Parked& p) { return its(p.claim); });
    for (Loan& l : loans_) std::erase_if(l.from, its);
}

std::string DeviceDesk::dump() const {
    static const char* const kPart[] = {"debug", "port", "whole"};
    std::string out;
    auto add = [&](const std::string& t) { out += (out.empty() ? "" : " | ") + t; };
    for (const DeviceClaim& c : claims()) add(std::string(kPart[static_cast<int>(c.part)]) + ": " + c.what);
    for (const Loan& l : loans_)
        if (!l.started) add("asking for: " + l.want.what);
        else
            for (const DeviceClaim& c : l.from) add("lent by: " + c.what);
    for (const Parked& p : parked_) add("waits: " + p.claim.what);
    return out.empty() ? "nothing held" : out;
}

}  // namespace blit
