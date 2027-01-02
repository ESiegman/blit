// The hardware on the desk as one list (devicelist.hpp).
#include "devicelist.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>

#include "fsio.hpp"
#include "missing.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using enum DeviceKind;

// Bench equipment, by the ids and words the tools that drive it know it by:
// - the PPK2: ppk2-api's list_devices (its product string; the second of its
//   two ports is the one that measures, "location ends with 1");
// - instruments that speak USBTMC: libsigrok's contrib/60-libsigrok.rules
//   (Agilent 0957, Keysight 2a8d, Rigol 1ab1, Rohde & Schwarz 0aad, Siglent
//   f4ec and f4ed), and Tektronix's and Keithley's vendor ids (usb.ids);
// - logic analyzers: the same file (DreamSourceLab 2a0e, Saleae 21a9 and
//   0925:3881);
// - CAN adapters: Linux v6.12 drivers/net/can/usb: gs_usb.c (lines 31-44),
//   peak_usb/pcan_usb_core.h (line 15), kvaser_usb/kvaser_usb_core.c (line 34).
const BenchKind kBench[] = {
    {0, 0, "PPK2", "Power Profiler Kit II", "ppk2", kMeter},
    {0, 0, "Joulescope", "", "joulescope", kMeter},
    {0x0957, 0, "", "", "usbtmc", kInstrument},
    {0x2a8d, 0, "", "", "usbtmc", kInstrument},
    {0x1ab1, 0, "", "", "usbtmc", kInstrument},
    {0x0aad, 0, "", "", "usbtmc", kInstrument},
    {0xf4ec, 0, "", "", "usbtmc", kInstrument},
    {0xf4ed, 0, "", "", "usbtmc", kInstrument},
    {0x0699, 0, "", "", "usbtmc", kInstrument},
    {0x05e6, 0, "", "", "usbtmc", kInstrument},
    {0x2a0e, 0, "", "", "logic", kAnalyzer},
    {0x21a9, 0, "", "", "logic", kAnalyzer},
    {0x0925, 0x3881, "", "", "logic", kAnalyzer},
    {0x1d50, 0x606f, "", "", "can", kCan},
    {0x1209, 0x2323, "", "", "can", kCan},
    {0x1cd2, 0x606f, "", "", "can", kCan},
    {0x16d0, 0x10b8, "", "", "can", kCan},
    {0x16d0, 0x0f30, "", "", "can", kCan},
    {0x0c72, 0, "", "", "can", kCan},
    {0x0bfd, 0, "", "", "can", kCan},
};

DeviceKind kind_of(ProbeRole r) {
    switch (r) {
        case ProbeRole::kProbe: return kProbe;
        case ProbeRole::kFpga: return kFpga;
        case ProbeRole::kBoot: return kBoot;
        case ProbeRole::kSerial: return kSerial;
        case ProbeRole::kOther: break;
    }
    return kOther;
}

// The columns a string takes, near enough for names: a UTF-8 character each.
size_t columns(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xc0) != 0x80; }));
}
std::string padded(std::string s, size_t w) {
    if (const size_t n = columns(s); n < w) s.append(w - n, ' ');
    return s;
}

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// A line of `text` at a time.
template <class F>
void each_line(std::string_view text, F&& f) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        f(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

const std::string kPermissions = "\"Check the probe and serial port permissions\" says how";
// Whether its group is one a user joins to open it.
bool to_join(const DeviceShut& s) { return !s.port.empty() && !s.group.empty() && s.group != "root" && s.group != "wheel"; }

// The value of `"NAME" = "VALUE"` in a line of ioreg's.
std::string_view ioreg_text(std::string_view line, std::string_view name) {
    const std::string key = "\"" + std::string(name) + "\" = ";
    const size_t at = line.find(key);
    if (at == std::string_view::npos) return {};
    line.remove_prefix(at + key.size());
    if (!line.empty() && line.front() == '"') {
        line.remove_prefix(1);
        return line.substr(0, line.find('"'));
    }
    return line;
}

}  // namespace

const char* device_kind_text(DeviceKind k) {
    switch (k) {
        case kProbe: return "Probe";
        case kFpga: return "FPGA cable";
        case kBoot: return "Boot ROM";
        case kMeter: return "Meter";
        case kInstrument: return "Instrument";
        case kAnalyzer: return "Analyzer";
        case kCan: return "CAN";
        case kSerial: return "Serial port";
        case kBoard: return "Board";
        case kOther: break;
    }
    return "Device";
}

const BenchKind* bench_kind(const UsbDevice& d) {
    for (const BenchKind& k : kBench)
        if ((!k.vid || k.vid == d.vid) && (!k.pid || k.pid == d.pid) && (!*k.says || d.product.find(k.says) != std::string::npos)) return &k;
    return nullptr;
}

DeviceId scpi_device(const ScpiAddress& a) {
    DeviceId d;
    char ids[16];
    if (a.kind == ScpiAddress::kSerial) {
        d.ports.push_back(a.path);
    } else if (a.kind == ScpiAddress::kSocket) {
        d.address = scpi_host_port(a);
    } else if (a.kind == ScpiAddress::kDevice) {
        // (/sys/class/usbmisc/usbtmc0/device: the interface; the device is above it.)
        const std::string at = "/sys/class/usbmisc/" + leaf(a.path) + "/device/../";
        std::string vid, pid, serial;
        if (fs_read(at + "idVendor", &vid) && fs_read(at + "idProduct", &pid)) {
            d.usb = std::string(str_trim(vid)) + ":" + std::string(str_trim(pid));
            d.kind = "usbtmc";
            if (fs_read(at + "serial", &serial)) d.serial = str_trim(serial);
        } else {
            d.address = a.path;
        }
    } else {  // "USB0::0x1AB1::0x04CE::DS1ZA1::INSTR", "GPIB0::5"
        std::vector<std::string> w;
        for (size_t at = 0; at <= a.resource.size();) {
            const size_t end = std::min(a.resource.find("::", at), a.resource.size());
            w.push_back(a.resource.substr(at, end - at));
            at = end + 2;
        }
        if (w.size() >= 4 && w[0].starts_with("USB")) {
            std::snprintf(ids, sizeof ids, "%04lx:%04lx", std::strtoul(w[1].c_str(), nullptr, 0) & 0xffff, std::strtoul(w[2].c_str(), nullptr, 0) & 0xffff);
            d.usb = ids, d.serial = w[3], d.kind = "usbtmc";
        } else {
            d.address = a.resource;
        }
    }
    return d;
}

std::string DeviceRow::users() const {
    std::string out;
    for (const bool port : {false, true})  // (a debugger before a serial monitor: a narrow list shows the first)
        for (const DeviceClaim& c : used)
            if ((c.part == DevicePart::kPort) == port) out += (out.empty() ? "" : " \xC2\xB7 ") + c.what;
    std::vector<i32> said;
    for (const DeviceOutside& o : outside) {
        if (std::ranges::find(said, o.who.pid) != said.end()) continue;  // (both of its ports)
        said.push_back(o.who.pid);
        out += (out.empty() ? "" : " \xC2\xB7 ") + (o.who.command.empty() ? std::string("a program") : o.who.command) + " (pid " + std::to_string(o.who.pid) + ")";
    }
    return out;
}

std::string DeviceRow::shut_text() const {
    std::string ports;
    for (const DeviceShut& s : shut) {
        if (s.port.empty()) return "not yours to open";
        ports += (ports.empty() ? "" : ", ") + leaf(s.port);
    }
    if (ports.empty()) return {};
    return (kind == kSerial && shut.size() == id.ports.size() ? "" : ports + " ") + "not yours to open";
}

std::string device_shut_why(const DeviceRow& r) {
    if (r.shut.empty()) return {};
    const DeviceShut& s = r.shut.front();
    const std::string is = (s.port.empty() ? s.node : s.port) + (s.group.empty() ? "" : ", group " + s.group);
    if (r.id.host.empty()) return "Not yours to open (" + is + "): " + kPermissions;
    // (That command is about this machine. There: the group of a port, where
    // it is one to join; else udev's rule for the device.)
    std::string out = "Not yours to open on " + machine_name(r.id.host) + " (" + is + "). There, ";
    if (to_join(s)) return out + "run sudo usermod -aG " + s.group + " $USER, then log in again";
    return out + "a udev rule gives it to you: SUBSYSTEMS==\"usb\", ATTRS{idVendor}==\"" + r.id.usb.substr(0, r.id.usb.find(':')) + "\", TAG+=\"uaccess\", MODE=\"0660\"";
}

DeviceSays device_says(const DeviceRow& r) {
    constexpr size_t kMost = 48;  // (a list leaves out a note it has no room for)
    DeviceSays s;
    s.note = r.shut_text();
    if (!r.shut.empty()) {
        const DeviceShut& x = r.shut.front();
        s.why = r.id.host.empty() ? kPermissions
                : to_join(x)      ? "There: sudo usermod -aG " + x.group + " $USER, then log in again"
                                  : "Enter on its row in \"Show the devices\" says how";
    }
    const std::string users = r.users();
    if (users.empty()) return s;
    s.note += (s.note.empty() ? "in use: " : " \xC2\xB7 in use: ") + users;
    if (columns(s.note) > kMost) {
        size_t end = 0;
        for (size_t n = 0; end < s.note.size(); ++end)
            if ((static_cast<unsigned char>(s.note[end]) & 0xc0) != 0x80 && ++n == kMost) break;
        s.note = s.note.substr(0, end) + "\xE2\x80\xA6";
    }
    if (!s.why.empty()) return s;  // (what is to be done first)
    const auto busy = std::ranges::find_if(r.used, [](const DeviceClaim& c) { return !c.busy.empty(); });
    if (busy != r.used.end()) s.why = "Not lent now: " + busy->busy;
    else if (!r.outside.empty()) s.why = "Another program has it open: close it there first";
    else s.why = "Lent to a flash or a debug session that needs it";
    return s;
}

DeviceSays device_says(const std::vector<DeviceRow>& rows, const ProbeRow& p) {
    for (const DeviceRow& r : rows)
        if (r.there && r.id.host == p.host && r.id.usb == p.usb && (p.serial.empty() || p.serial == r.id.serial) && (p.port.empty() || std::ranges::find(r.id.ports, p.port) != r.id.ports.end())) return device_says(r);
    return {};
}

std::vector<DeviceRow> device_rows(const std::vector<DeviceHost>& hosts, const std::vector<DeviceBoard>& boards, const std::vector<DeviceClaim>& claims) {
    std::vector<DeviceRow> out;
    std::vector<bool> claimed(claims.size()), placed(boards.size());
    for (const DeviceHost& h : hosts) {
        std::vector<DeviceRow> rows;
        for (const UsbDevice& d : h.usb) {
            if (d.cls == 9) continue;  // (a hub)
            DeviceRow r;
            const std::vector<ProbeRow> as = probe_rows({d}, h.host);
            if (as.empty()) continue;
            const ProbeRow& p = as.front();
            if (const BenchKind* b = p.role == ProbeRole::kOther || p.kind == "serial" ? bench_kind(d) : nullptr) {
                r.kind = b->role;
                r.id.kind = b->kind;
                r.name = *b->name ? b->name : p.name;
            } else if (p.role == ProbeRole::kOther) {
                continue;  // (a keyboard, a camera)
            } else {
                r.kind = kind_of(p.role);
                r.id.kind = p.kind;
                r.name = p.name;
                r.probe = p;
            }
            r.id.host = h.host;
            r.id.usb = p.usb;
            r.id.serial = p.serial;
            for (const UsbPort& port : d.ports) r.id.ports.push_back(port.path);
            r.location = d.location;
            for (const ProbeRow& f : h.fpga)
                if (f.usb == p.usb && (f.serial.empty() || f.serial == p.serial)) r.fpga.push_back(f);
            for (const DeviceOutside& o : h.outside)
                if (o.port.empty() ? o.location == d.location : std::ranges::find(r.id.ports, o.port) != r.id.ports.end())
                    r.outside.push_back(o);
            // (A serial bridge and a CAN adapter are the system's own
            // drivers' to open, and a meter with ports is used by those:
            // whether their USB node is shut is nothing to anyone.)
            const bool by_usb = r.kind != kSerial && r.kind != kCan && !(r.kind == kMeter && !r.id.ports.empty());
            for (const DeviceShut& s : h.shut)
                if (s.port.empty() ? by_usb && s.location == d.location : std::ranges::find(r.id.ports, s.port) != r.id.ports.end()) r.shut.push_back(s);
            rows.push_back(std::move(r));
        }
        // (A cable openFPGALoader knows and the table does not.)
        for (const ProbeRow& f : h.fpga)
            if (std::ranges::none_of(rows, [&](const DeviceRow& r) { return r.id.usb == f.usb && (f.serial.empty() || f.serial == r.id.serial); })) {
                DeviceRow r;
                r.kind = kFpga;
                r.name = f.name;
                r.probe = f;
                r.fpga = {f};
                r.id = {.host = h.host, .usb = f.usb, .serial = f.serial, .kind = f.kind, .ports = {}, .address = {}};
                rows.push_back(std::move(r));
            }
        std::ranges::stable_sort(rows, [](const DeviceRow& a, const DeviceRow& b) { return std::pair(a.kind, std::string_view(a.name)) < std::pair(b.kind, std::string_view(b.name)); });
        for (DeviceRow& r : rows) out.push_back(std::move(r));
    }
    // Who is what: a claim or a board goes to the device that says it is it
    // (its serial number, its port), else to the first it may be.
    auto place = [&](const DeviceId& id) -> DeviceRow* {
        DeviceRow* may = nullptr;
        for (DeviceRow& r : out) {
            if (!same_device(r.id, id)) continue;
            const bool sure = (!id.serial.empty() && !r.id.serial.empty()) || std::ranges::any_of(id.ports, [&](const std::string& p) { return std::ranges::find(r.id.ports, p) != r.id.ports.end(); });
            if (sure) return &r;
            if (!may) may = &r;
        }
        return may;
    };
    for (size_t i = 0; i < boards.size(); ++i)
        if (DeviceRow* r = place(boards[i].device)) r->boards.push_back(boards[i]), placed[i] = true;
    for (size_t i = 0; i < claims.size(); ++i)
        if (DeviceRow* r = place(claims[i].device)) r->used.push_back(claims[i]), claimed[i] = true;
    for (DeviceRow& r : out)
        std::erase_if(r.outside, [&](const DeviceOutside& o) {
            return std::ranges::any_of(r.used, [&](const DeviceClaim& c) {
                if (c.waiting) return false;
                if (c.part == DevicePart::kPort) return !o.port.empty() && (r.id.ports.size() == 1 || std::ranges::find(c.device.ports, o.port) != c.device.ports.end());
                return c.part == DevicePart::kWhole || o.port.empty();
            });
        });
    for (size_t i = 0; i < boards.size(); ++i) {
        if (placed[i] || boards[i].device.nothing()) continue;
        // (Its machine was asked, and does not have it.)
        const auto h = std::ranges::find(hosts, boards[i].device.host, &DeviceHost::host);
        if (h == hosts.end() || !h->why.empty()) continue;
        if (const auto same = std::ranges::find_if(out, [&](const DeviceRow& r) { return !r.there && same_device(r.id, boards[i].device); }); same != out.end()) {
            same->boards.push_back(boards[i]);
            continue;
        }
        DeviceRow r;
        r.kind = kBoard;
        r.there = false;
        r.id = boards[i].device;
        Board b;
        b.probe_kind = r.id.kind, b.probe_usb = r.id.usb;
        r.name = board_probe_text(b);
        if (r.name.empty()) r.name = r.id.ports.empty() ? r.id.kind : r.id.ports.front();
        r.boards.push_back(boards[i]);
        out.push_back(std::move(r));
    }
    for (size_t i = 0; i < claims.size(); ++i) {
        if (claimed[i] || claims[i].device.nothing()) continue;
        const DeviceId& id = claims[i].device;
        if (const auto same = std::ranges::find_if(out, [&](const DeviceRow& r) { return same_device(r.id, id); }); same != out.end()) {
            same->used.push_back(claims[i]);
            continue;
        }
        DeviceRow r;
        r.id = id;
        r.kind = id.kind == "ppk2" ? kMeter : id.kind == "can" ? kCan : !id.address.empty() ? kInstrument : !id.ports.empty() && id.usb.empty() ? kSerial : kOther;
        r.name = !id.address.empty() ? id.address : !id.ports.empty() ? leaf(id.ports.front()) : !id.serial.empty() ? id.serial : r.kind == kMeter ? "Power Profiler Kit II" : id.kind;
        r.used.push_back(claims[i]);
        out.push_back(std::move(r));
    }
    return out;
}

DevicePage device_page(const std::vector<DeviceRow>& rows, const std::vector<DeviceHost>& hosts, const std::vector<std::string>& looking, std::string (*machine)(const std::string& host)) {
    DevicePage p;
    auto line = [&](int row, std::initializer_list<std::pair<std::string_view, u8>> runs) {
        for (const auto& [t, st] : runs) {
            if (t.empty()) continue;
            p.off.push_back(static_cast<u32>(p.text.size()));
            p.style.push_back(st);
            p.text += t;
        }
        p.text += "\n";
        p.row_of.push_back(row);
    };
    // (The columns, the same for every machine. A name longer than most moves
    // only its own row; whose board it is, the longest of them, is last.)
    constexpr size_t kNameMost = 44;
    std::vector<std::string> kinds, names, ports, who, of;
    size_t kw = 0, nw = 0, pw = 0, uw = 0;
    for (const DeviceRow& r : rows) {
        kinds.push_back(device_kind_text(r.kind));
        std::string n = r.name;
        if (!r.id.serial.empty() && n.find(r.id.serial) == std::string::npos) n += "  " + r.id.serial;
        names.push_back(std::move(n));
        std::string at;
        for (const std::string& x : r.id.ports) at += (at.empty() ? "" : " ") + leaf(x);
        ports.push_back(std::move(at));
        std::string b;
        for (const DeviceBoard& d : r.boards) b += (b.empty() ? "" : ", ") + d.config + (d.chip.empty() ? "" : " (" + d.chip + ")");
        if (b.empty())
            for (const ProbeRow& f : r.fpga) b += (b.empty() ? "" : " or ") + f.name;
        of.push_back(std::move(b));
        std::string u = r.users();
        if (const std::string shut = r.shut_text(); !shut.empty()) u += (u.empty() ? "" : " \xC2\xB7 ") + shut;
        who.push_back(!u.empty() ? std::move(u) : r.there ? "free" : "not plugged in");
        kw = std::max(kw, columns(kinds.back()));
        if (const size_t w = columns(names.back()); w <= kNameMost) nw = std::max(nw, w);
        pw = std::max(pw, columns(ports.back()));
        uw = std::max(uw, columns(who.back()));
    }
    std::vector<std::string> all;  // (the machines asked, then those only something in use names)
    for (const DeviceHost& h : hosts) all.push_back(h.host);
    for (const auto& more : {looking})
        for (const std::string& h : more)
            if (std::ranges::find(all, h) == all.end()) all.push_back(h);
    for (const DeviceRow& r : rows)
        if (std::ranges::find(all, r.id.host) == all.end()) all.push_back(r.id.host);
    line(-1, {{"Enter: what a device can do   x: its user lets go of it   r: look again   a: another machine's", 4}});
    for (const std::string& host : all) {
        const auto h = std::ranges::find(hosts, host, &DeviceHost::host);
        const bool asking = std::ranges::find(looking, host) != looking.end();
        line(-1, {});
        line(-1, {{machine(host), 3}, {asking ? "  looking\xE2\x80\xA6" : "", 4}});
        if (h != hosts.end() && !h->why.empty()) line(-1, {{"  " + h->why, 5}});
        bool any = false;
        for (size_t i = 0; i < rows.size(); ++i) {
            const DeviceRow& r = rows[i];
            if (r.id.host != host) continue;
            any = true;
            line(static_cast<int>(i), {{"  " + padded(kinds[i], kw) + "  ", 4},
                                       {padded(names[i], nw) + "  ", static_cast<u8>(r.there ? 0 : 4)},
                                       {pw ? padded(ports[i], pw) + "  " : std::string(), 0},
                                       {of[i].empty() ? who[i] : padded(who[i], uw) + "  ", static_cast<u8>(!r.shut.empty() ? 5 : r.users().empty() ? 4 : 3)},
                                       {of[i], 0}});
        }
        if (!any && !asking && h != hosts.end() && h->why.empty()) line(-1, {{"  Nothing plugged in that blit knows", 4}});
    }
    p.text.pop_back();
    return p;
}

// ---------------------------------------------------------------- programs outside blit

std::string device_outside_script(const std::vector<UsbDevice>& devices) {
    // "blit-node PATH REAL" for each port (a by-id link, a stand-in's), and
    // "blit-usb LOCATION NODE" for each device Linux has a node of, each
    // with a "blit-shut port GROUP PATH" or "blit-shut usb GROUP LOCATION
    // NODE" where this user may not open it; then all
    // of them asked of lsof, else /proc/PID/fd listed whole.
    std::string ports, places;
    bool mac = false;  // (a location as macOS writes it, "0x02144000")
    for (const UsbDevice& d : devices) {
        if (d.cls == 9) continue;
        for (const UsbPort& p : d.ports) ports += " " + sh_word(p.path);
        if (!d.location.empty() && d.location[0] >= '1' && d.location[0] <= '9') places += " " + sh_word(d.location);
        mac |= d.location.starts_with("0x");
    }
    if (ports.empty() && places.empty() && !mac) return {};  // (a Mac's ST-LINK/V2 has no port, and ioreg says who has it)
    return "shut() { [ ! -e \"$1\" ] || { [ -r \"$1\" ] && [ -w \"$1\" ]; } || echo \"blit-shut $2 $(ls -ld \"$1\" 2>/dev/null | awk '{print $4}') $3\"; }; "
           "set --; for p in" + ports + "; do r=$(readlink -f \"$p\" 2>/dev/null || echo \"$p\"); echo \"blit-node $p $r\"; shut \"$r\" port \"$p\"; set -- \"$@\" \"$r\"; done; "
           "s=${BLIT_USB_ROOT:-/sys/bus/usb/devices}; "
           "for l in" + places + "; do b=$(cat \"$s/$l/busnum\" 2>/dev/null) && d=$(cat \"$s/$l/devnum\" 2>/dev/null) && "
           "n=$(printf '%s/bus/usb/%03d/%03d' \"${BLIT_USB_DEV:-/dev}\" \"$b\" \"$d\") && echo \"blit-usb $l $n\" && { shut \"$n\" usb \"$l $n\"; set -- \"$@\" \"$n\"; }; done; "
           "if command -v ioreg >/dev/null 2>&1; then echo blit-ioreg; ioreg -p IOUSB -l -w 0 2>/dev/null | grep -E '[+]-o |locationID|UsbExclusiveOwner'; fi; "
           "[ $# -gt 0 ] || exit 0; "
           "if command -v lsof >/dev/null 2>&1; then echo blit-lsof; lsof -nP +c 0 -F pcLftn -- \"$@\" 2>/dev/null; else echo blit-proc; echo blit-fd; "
           "find /proc/[0-9]*/fd -maxdepth 1 -type l -printf '%p %l\\n' 2>/dev/null; echo blit-ps; ps -eo pid=,user=,args= 2>/dev/null; fi; true";
}

std::vector<DeviceOutside> device_outside_read(std::string_view out, const std::vector<UsbDevice>& devices, const std::vector<i32>& own) {
    std::vector<DeviceOutside> got;
    std::multimap<std::string, DeviceOutside> nodes;  // (by the path a program has open)
    auto keep = [&](DeviceOutside o) {
        if (std::ranges::find(own, o.who.pid) == own.end()) got.push_back(std::move(o));
    };
    enum : u8 { kNodes, kIoreg, kLsof, kProc } at = kNodes;
    std::string location, owner;  // (ioreg's device, as far as read)
    size_t rest = out.size();
    size_t pos = 0;
    each_line(out, [&](std::string_view l) {
        const size_t here = pos;
        pos += l.size() + 1;
        if (at == kLsof || at == kProc) return;
        if (l == "blit-lsof" || l == "blit-proc") {
            at = l == "blit-lsof" ? kLsof : kProc;
            rest = std::min(out.size(), here + l.size() + 1);
        } else if (l == "blit-ioreg") {
            at = kIoreg;
        } else if (at == kIoreg) {
            // (A device's name, "+-o STM32 STLink@02144000 ...", then its lines: its
            // place and who has it for itself, "pid 412, openocd", in either order,
            // as macOS 27 lists some devices the one way and some the other.)
            if (l.find("+-o ") != std::string_view::npos) {
                location.clear();
                owner.clear();
                return;
            }
            if (const std::string_view v = ioreg_text(l, "locationID"); !v.empty()) {
                char b[16];
                std::snprintf(b, sizeof b, "0x%08llx", std::strtoull(std::string(v).c_str(), nullptr, 0));
                location = b;
            } else if (const std::string_view w = ioreg_text(l, "UsbExclusiveOwner"); w.starts_with("pid ")) {
                owner = w.substr(4);
            } else {
                return;
            }
            if (location.empty() || owner.empty()) return;
            DeviceOutside o;
            o.location = location;
            o.who.pid = std::atoi(owner.c_str());
            if (const size_t comma = owner.find(", "); comma != std::string::npos) o.who.command = owner.substr(comma + 2);
            owner.clear();
            if (o.who.pid && std::ranges::any_of(devices, [&](const UsbDevice& d) { return d.location == o.location; })) keep(std::move(o));
        } else if (l.starts_with("blit-node ")) {
            const std::string_view v = l.substr(10);
            const size_t sp = v.rfind(' ');
            if (sp == std::string_view::npos) return;
            DeviceOutside o;
            o.port = std::string(v.substr(0, sp));
            nodes.emplace(std::string(v.substr(sp + 1)), std::move(o));
        } else if (l.starts_with("blit-usb ")) {
            const std::string_view v = l.substr(9);
            const size_t sp = v.rfind(' ');
            if (sp == std::string_view::npos) return;
            DeviceOutside o;
            o.location = std::string(v.substr(0, sp));
            nodes.emplace(std::string(v.substr(sp + 1)), std::move(o));
        }
    });
    const std::string_view text = out.substr(rest);
    auto take = [&](const std::string& path, const Holder& h) {
        const auto [a, b] = nodes.equal_range(path);
        for (auto it = a; it != b; ++it) {
            DeviceOutside o = it->second;
            o.who = h;
            keep(std::move(o));
        }
    };
    if (at == kLsof)
        for (const Holder& h : holders_from_lsof(text)) take(h.what, h);
    else if (at == kProc)
        for (auto it = nodes.begin(); it != nodes.end(); it = nodes.upper_bound(it->first)) {
            HoldQuery q;
            q.path = it->first;
            for (const Holder& h : holders_from_proc(text, q)) take(it->first, h);
        }
    return got;
}

std::vector<DeviceShut> device_shut_read(std::string_view out) {
    std::vector<DeviceShut> got;
    bool over = false;  // (past the nodes: what other programs are called is next)
    each_line(out, [&](std::string_view l) {
        over |= l == "blit-ioreg" || l == "blit-lsof" || l == "blit-proc";
        constexpr std::string_view kShut = "blit-shut ";
        if (over || !l.starts_with(kShut)) return;
        l.remove_prefix(kShut.size());
        const auto word = [&] {
            const size_t sp = std::min(l.find(' '), l.size());
            std::string w(l.substr(0, sp));
            l.remove_prefix(std::min(sp + 1, l.size()));
            return w;
        };
        const std::string what = word();
        DeviceShut s;
        s.group = word();
        if (what == "port") s.port = l;
        else if (what == "usb") s.location = word(), s.node = l;
        if (!s.port.empty() || !s.location.empty()) got.push_back(std::move(s));
    });
    return got;
}

DeviceClaim can_bus_claim(const std::string& bus) {
    DeviceClaim c;
    const size_t colon = bus.find(':');
    if (colon != std::string::npos && bus.substr(colon + 1).starts_with("/")) c.device.ports.push_back(bus.substr(colon + 1)), c.part = DevicePart::kPort;
    else c.device.address = bus, c.device.kind = "can";
    return c;
}

}  // namespace blit
