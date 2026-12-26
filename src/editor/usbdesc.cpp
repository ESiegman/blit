// A USB device's descriptors, read and checked (usbdesc.hpp).

#include "usbdesc.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"


#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#endif

namespace blit {

namespace {

u16 le16(std::string_view b, size_t at) { return at + 1 < b.size() ? static_cast<u16>(static_cast<u8>(b[at]) | static_cast<u8>(b[at + 1]) << 8) : 0; }
u8 byte(std::string_view b, size_t at) { return at < b.size() ? static_cast<u8>(b[at]) : 0; }

std::string hex2(unsigned v) {
    char b[8];
    std::snprintf(b, sizeof b, "0x%02x", v);
    return b;
}
std::string hex4(unsigned v) {
    char b[8];
    std::snprintf(b, sizeof b, "%04x", v);
    return b;
}
std::string bcd(u16 v) {
    char b[40];
    // (As USB writes them: 0x0201 is 2.01, 0x0110 is 1.1, 0x0200 is 2.0.)
    if (v & 0xF) std::snprintf(b, sizeof b, "%x.%x%x", v >> 8, (v >> 4) & 0xF, v & 0xF);
    else std::snprintf(b, sizeof b, "%x.%x", v >> 8, (v >> 4) & 0xF);
    return b;
}

std::string speed_name(int mbps) {
    switch (mbps) {
        case 1: return "low speed";
        case 12: return "full speed";
        case 480: return "high speed";
        case 0: return "";
        default: return mbps >= 5000 ? "SuperSpeed" : std::to_string(mbps) + " Mb/s";
    }
}

std::string cdc_subtype(u8 s) {
    switch (s) {
        case 0x00: return "header";
        case 0x01: return "call management";
        case 0x02: return "ACM";
        case 0x06: return "union";
        case 0x0F: return "Ethernet networking";
        case 0x1B: return "NCM";
        default: return "functional " + hex2(s);
    }
}

}  // namespace

std::string usb_class_name(u8 cls, u8 sub, u8 proto) {
    switch (cls) {
        case 0x00: return "per interface";
        case 0x01: return sub == 1 ? "audio control" : sub == 2 ? "audio streaming" : sub == 3 ? "MIDI streaming" : "audio";
        case 0x02: return sub == 2 ? "CDC ACM (serial) control" : sub == 0x0D ? "CDC NCM control" : sub == 6 ? "CDC ECM control" : "CDC control";
        case 0x03: return sub == 1 ? (proto == 1 ? "HID boot keyboard" : proto == 2 ? "HID boot mouse" : "HID boot") : "HID";
        case 0x05: return "physical";
        case 0x06: return "image";
        case 0x07: return "printer";
        case 0x08: return sub == 6 && proto == 0x50 ? "mass storage (SCSI, bulk-only)" : "mass storage";
        case 0x09: return "hub";
        case 0x0A: return "CDC data";
        case 0x0B: return "smart card";
        case 0x0E: return "video";
        case 0x0F: return "personal healthcare";
        case 0x10: return "audio/video";
        case 0x11: return "billboard";
        case 0xDC: return "diagnostic";
        case 0xE0: return sub == 1 && proto == 1 ? "Bluetooth" : "wireless";
        case 0xEF: return sub == 2 && proto == 1 ? "miscellaneous (interface associations)" : "miscellaneous";
        case 0xFE: return sub == 1 ? "DFU" : sub == 2 ? "IrDA bridge" : sub == 3 ? "USBTMC (test and measurement)" : "application specific";
        case 0xFF: return "vendor specific";
        default: return "class " + hex2(cls);
    }
}

namespace {

// What sysfs has of a device: its descriptors file, and its speed and strings, each a line ("" with none).
struct SysfsDevice {
    std::string raw, speed, manufacturer, product, serial;
};

bool sysfs_read(const SysfsDevice& f, UsbDescriptors* out, std::string* why) {
    const std::string& raw = f.raw;
    if (raw.size() < 18) {
        *why = "its descriptors are shorter than a device descriptor";
        return false;
    }
    *out = UsbDescriptors{};
    out->device = raw.substr(0, 18);
    for (size_t p = 18; p + 4 <= raw.size();) {
        const size_t total = le16(raw, p + 2);
        if (byte(raw, p + 1) != 2 || total < 9) {  // (not a configuration: what is left, kept as one, to be said wrong)
            out->configs.push_back(raw.substr(p));
            break;
        }
        out->configs.push_back(raw.substr(p, total));
        p += total;
    }
    out->speed_mbps = std::atoi(f.speed.c_str());
    auto str = [&](std::string t, size_t idx_at) {
        while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
        if (const u8 idx = byte(out->device, idx_at); idx && !t.empty()) out->strings.emplace_back(idx, t);
    };
    str(f.manufacturer, 14), str(f.product, 15), str(f.serial, 16);
    return true;
}

}  // namespace

bool usb_descriptors_sysfs(const std::string& root, const std::string& location, UsbDescriptors* out, std::string* why) {
    const std::string at = root + "/" + location + "/";
    SysfsDevice f;
    if (!fs_read(at + "descriptors", &f.raw, 1u << 20)) {
        *why = "cannot read " + at + "descriptors";
        return false;
    }
    fs_read(at + "speed", &f.speed), fs_read(at + "manufacturer", &f.manufacturer), fs_read(at + "product", &f.product), fs_read(at + "serial", &f.serial);
    return sysfs_read(f, out, why);
}

#if defined(__APPLE__)
namespace {
long long reg_number(io_registry_entry_t e, const char* key, long long fallback = 0) {
    const CFStringRef k = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingUTF8);
    const CFTypeRef v = IORegistryEntryCreateCFProperty(e, k, kCFAllocatorDefault, 0);
    CFRelease(k);
    long long out = fallback;
    if (v && CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(static_cast<CFNumberRef>(v), kCFNumberLongLongType, &out);
    if (v) CFRelease(v);
    return out;
}
std::string reg_text(io_registry_entry_t e, const char* key) {
    const CFStringRef k = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingUTF8);
    const CFTypeRef v = IORegistryEntryCreateCFProperty(e, k, kCFAllocatorDefault, 0);
    CFRelease(k);
    std::string out;
    if (v && CFGetTypeID(v) == CFStringGetTypeID()) {
        char buf[512];
        if (CFStringGetCString(static_cast<CFStringRef>(v), buf, sizeof buf, kCFStringEncodingUTF8)) out = buf;
    }
    if (v) CFRelease(v);
    return out;
}

// The device's registry entry for a location ("0x14200000"): its device
// descriptor from the entry's properties (IOUSBHostDevice has each field),
// its configurations through its user client (GetConfigurationDescriptorPtr,
// which needs the device not opened).
bool iokit_descriptors(const std::string& location, UsbDescriptors* out, std::string* why) {
    io_iterator_t devices = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &devices) != KERN_SUCCESS) {
        *why = "IOKit could not list the USB devices";
        return false;
    }
    bool found = false;
    while (const io_object_t dev = IOIteratorNext(devices)) {
        char at[24];
        std::snprintf(at, sizeof at, "0x%08llx", static_cast<unsigned long long>(reg_number(dev, "locationID")) & 0xffffffffull);
        if (found || location != at) {
            IOObjectRelease(dev);
            continue;
        }
        found = true;
        *out = UsbDescriptors{};
        std::string d(18, '\0');
        auto put16 = [&d](size_t i, long long v) { d[i] = static_cast<char>(v & 0xFF), d[i + 1] = static_cast<char>((v >> 8) & 0xFF); };
        d[0] = 18, d[1] = 1;
        put16(2, reg_number(dev, "bcdUSB"));
        d[4] = static_cast<char>(reg_number(dev, "bDeviceClass")), d[5] = static_cast<char>(reg_number(dev, "bDeviceSubClass")), d[6] = static_cast<char>(reg_number(dev, "bDeviceProtocol"));
        d[7] = static_cast<char>(reg_number(dev, "bMaxPacketSize0"));
        put16(8, reg_number(dev, "idVendor")), put16(10, reg_number(dev, "idProduct")), put16(12, reg_number(dev, "bcdDevice"));
        d[14] = static_cast<char>(reg_number(dev, "iManufacturer")), d[15] = static_cast<char>(reg_number(dev, "iProduct")), d[16] = static_cast<char>(reg_number(dev, "iSerialNumber"));
        d[17] = static_cast<char>(reg_number(dev, "bNumConfigurations", 1));
        out->device = d;
        auto str = [&](size_t idx_at, const char* key, const char* other) {
            std::string t = reg_text(dev, key);
            if (t.empty()) t = reg_text(dev, other);
            if (const u8 idx = static_cast<u8>(d[idx_at]); idx && !t.empty()) out->strings.emplace_back(idx, t);
        };
        str(14, "kUSBVendorString", "USB Vendor Name"), str(15, "kUSBProductString", "USB Product Name"), str(16, "kUSBSerialNumberString", "USB Serial Number");
        IOCFPlugInInterface** plugin = nullptr;
        SInt32 score = 0;
        if (IOCreatePlugInInterfaceForService(dev, kIOUSBDeviceUserClientTypeID, kIOCFPlugInInterfaceID, &plugin, &score) == KERN_SUCCESS && plugin) {
            IOUSBDeviceInterface** di = nullptr;
            (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID), reinterpret_cast<LPVOID*>(&di));
            IODestroyPlugInInterface(plugin);
            if (di) {
                UInt8 n = 0, speed = 0;
                (*di)->GetNumberOfConfigurations(di, &n);
                for (UInt8 i = 0; i < n; ++i) {
                    IOUSBConfigurationDescriptorPtr c = nullptr;
                    if ((*di)->GetConfigurationDescriptorPtr(di, i, &c) == kIOReturnSuccess && c)
                        out->configs.emplace_back(reinterpret_cast<const char*>(c), USBToHostWord(c->wTotalLength));
                }
                if ((*di)->GetDeviceSpeed(di, &speed) == kIOReturnSuccess)
                    out->speed_mbps = speed == kUSBDeviceSpeedLow ? 1 : speed == kUSBDeviceSpeedFull ? 12 : speed == kUSBDeviceSpeedHigh ? 480 : 5000;
                (*di)->Release(di);
            }
        }
        if (out->configs.empty()) *why = "macOS would not give its configuration descriptors";
        IOObjectRelease(dev);
    }
    IOObjectRelease(devices);
    if (!found) *why = "it is not plugged in any more";
    return found && !out->configs.empty();
}
}  // namespace
#endif

bool usb_descriptors_at(const std::string& root, const std::string& location, UsbDescriptors* out, std::string* why) {
    std::string host, there;
    if (!split_remote(root, &host, &there)) return usb_descriptors(location, out, why);
    // (In one question; in hex, as a command's output is text.)
    const char* r = std::getenv("BLIT_USB_ROOT");
    const std::string at = std::string(r && *r ? r : "/sys/bus/usb/devices") + "/" + location;
    std::string said;
    if (!fs_run(root, "cd " + sh_word(at) + " && od -An -v -tx1 descriptors && for f in speed manufacturer product serial; do echo \"=$(cat $f 2>/dev/null | head -n 1)\"; done", &said, 20'000)) {
        *why = "it is plugged in on " + host + ", and another machine's are read from Linux's /sys/bus/usb alone";
        return false;
    }
    SysfsDevice f;
    std::string* const lines[] = {&f.speed, &f.manufacturer, &f.product, &f.serial};
    size_t line = 0;
    for (size_t p = 0; p < said.size();) {
        const size_t nl = std::min(said.find('\n', p), said.size());
        const std::string l = said.substr(p, nl - p);
        p = nl + 1;
        if (l.starts_with('=')) {
            if (line < std::size(lines)) *lines[line++] = l.substr(1);
            continue;
        }
        for (size_t i = 0; line == 0 && i + 1 < l.size(); ++i)
            if (std::isxdigit(static_cast<unsigned char>(l[i])) && std::isxdigit(static_cast<unsigned char>(l[i + 1]))) f.raw += static_cast<char>(std::strtoul(l.substr(i, 2).c_str(), nullptr, 16)), ++i;
    }
    return sysfs_read(f, out, why);
}

bool usb_descriptors(const std::string& location, UsbDescriptors* out, std::string* why) {
    if (const char* r = std::getenv("BLIT_USB_ROOT"); r && *r) return usb_descriptors_sysfs(r, location, out, why);
#if defined(__APPLE__)
    return iokit_descriptors(location, out, why);
#else
    return usb_descriptors_sysfs("/sys/bus/usb/devices", location, out, why);
#endif
}

UsbDescReport usb_desc_check(const UsbDescriptors& u) {
    UsbDescReport r;
    auto err = [&](std::string s) { r.errors.push_back(std::move(s)); };
    auto warn = [&](std::string s) { r.warnings.push_back(std::move(s)); };
    auto line = [&](int depth, const std::string& s) { r.tree += std::string(static_cast<size_t>(depth) * 2, ' ') + "- " + s + "\n"; };
    std::map<u8, std::string> strings(u.strings.begin(), u.strings.end());
    auto str = [&](u8 idx) { return idx && strings.contains(idx) ? " \"" + strings[idx] + "\"" : idx ? " (string " + std::to_string(idx) + ")" : std::string(); };
    const std::string& d = u.device;
    if (d.size() < 18 || byte(d, 0) != 18 || byte(d, 1) != 1) {
        err("the device descriptor is not 18 bytes of type 1 (bLength " + std::to_string(byte(d, 0)) + ", type " + std::to_string(byte(d, 1)) + ")");
        if (d.size() < 18) return r;
    }
    const u16 usb = le16(d, 2), vid = le16(d, 8), pid = le16(d, 10);
    const u8 cls = byte(d, 4), sub = byte(d, 5), proto = byte(d, 6), ep0 = byte(d, 7);
    const bool hs = u.speed_mbps == 480, fs = u.speed_mbps == 12 || u.speed_mbps == 1, ss = u.speed_mbps >= 5000;
    line(0, "**Device** " + hex4(vid) + ":" + hex4(pid) + str(byte(d, 15)) + " by" + (byte(d, 14) ? str(byte(d, 14)) : std::string(" (no manufacturer string)")) + ", USB " + bcd(usb) +
                (u.speed_mbps ? " at " + speed_name(u.speed_mbps) : std::string()) + ", class " + usb_class_name(cls, sub, proto) + ", release " + bcd(le16(d, 12)) +
                ", EP0 " + std::to_string(ss ? 1u << ep0 : ep0) + " bytes" + (byte(d, 16) ? ", serial" + str(byte(d, 16)) : std::string()));
    if (ss ? ep0 != 9 : !(ep0 == 8 || ep0 == 16 || ep0 == 32 || ep0 == 64)) err("bMaxPacketSize0 " + std::to_string(ep0) + " is not 8, 16, 32 or 64 (9 at SuperSpeed)");
    else if (hs && ep0 != 64) err("bMaxPacketSize0 " + std::to_string(ep0) + ": a high-speed device's must be 64");
    if (u.speed_mbps == 1 && ep0 != 8) err("bMaxPacketSize0 " + std::to_string(ep0) + ": a low-speed device's must be 8");
    if (byte(d, 17) != u.configs.size()) err("bNumConfigurations says " + std::to_string(byte(d, 17)) + ", " + std::to_string(u.configs.size()) + " read");
    if (usb < 0x0200 && hs) warn("bcdUSB " + bcd(usb) + " on a high-speed device (2.0 at least)");
    if (cls == 0xEF && !(sub == 2 && proto == 1)) warn("class 0xEF (miscellaneous) wants subclass 2, protocol 1 for interface associations");
    if (!byte(d, 16)) warn("no serial number string: two of these boards plugged in look alike (and Windows makes a new COM port for each USB port it meets)");
    std::vector<std::string> functions;
    for (size_t ci = 0; ci < u.configs.size(); ++ci) {
        const std::string& c = u.configs[ci];
        if (c.size() < 9 || byte(c, 1) != 2) {
            err("configuration " + std::to_string(ci + 1) + " does not start with a configuration descriptor");
            continue;
        }
        const u16 total = le16(c, 2);
        const u8 nif = byte(c, 4), attr = byte(c, 7), power = byte(c, 8);
        line(0, "**Configuration " + std::to_string(byte(c, 5)) + "**" + str(byte(c, 6)) + ": " + std::to_string(total) + " bytes, " + std::to_string(nif) +
                    (nif == 1 ? " interface, " : " interfaces, ") + (attr & 0x40 ? "self-powered" : "bus-powered") + (attr & 0x20 ? ", remote wakeup" : "") + ", " +
                    std::to_string(power * (ss ? 8 : 2)) + " mA");
        if (total != c.size()) err("wTotalLength says " + std::to_string(total) + " bytes, the descriptors come to " + std::to_string(c.size()));
        if (!(attr & 0x80)) err("bmAttributes " + hex2(attr) + ": bit 7 must be set");
        if (!(attr & 0x40) && power == 0) warn("bus-powered and bMaxPower 0: says it draws nothing");
        if (power * 2 > 500 && !ss) warn("bMaxPower asks " + std::to_string(power * 2) + " mA, more than a USB 2 port gives (500)");
        std::set<u8> numbers, eps;
        const size_t before = functions.size();  // (the configurations' before it: one of them is in use at a time)
        std::set<u8> in_iad;
        int iads = 0, cur_if = -1, cur_alt = 0, eps_left = 0, ep_count = 0;
        u8 cur_cls = 0;
        std::map<u8, u8> if_class;  // (interface 0's alt 0 class by number)
        std::vector<std::pair<u8, u8>> unions;  // (control, data)
        auto end_interface = [&] {
            if (cur_if >= 0 && eps_left != ep_count)
                err("interface " + std::to_string(cur_if) + " (alt " + std::to_string(cur_alt) + ") says " + std::to_string(eps_left) + (eps_left == 1 ? " endpoint, " : " endpoints, ") +
                    std::to_string(ep_count) + " follow");
        };
        for (size_t p = 9; p < c.size();) {
            const u8 len = byte(c, p), type = byte(c, p + 1);
            if (len < 2 || p + len > c.size()) {
                err("a descriptor at byte " + std::to_string(p) + " has bLength " + std::to_string(len) + (len < 2 ? "" : ", past the configuration's end"));
                break;
            }
            const std::string_view x = std::string_view(c).substr(p, len);
            p += len;
            if (type == 0x0B && len >= 8) {  // interface association
                ++iads;
                const int first = byte(x, 2), count = byte(x, 3);
                if (first + count > 256) err("an interface association names interfaces " + std::to_string(first) + " to " + std::to_string(first + count - 1) + ": their numbers end at 255");
                for (int i = first; i < std::min(first + count, 256); ++i) in_iad.insert(static_cast<u8>(i));
                line(1, "Interface association: interfaces " + std::to_string(first) + " to " + std::to_string(first + count - 1) + ", " +
                            usb_class_name(byte(x, 4), byte(x, 5), byte(x, 6)) + str(byte(x, 7)));
            } else if (type == 0x04 && len >= 9) {  // interface
                end_interface();
                cur_if = byte(x, 2), cur_alt = byte(x, 3), eps_left = byte(x, 4), ep_count = 0, cur_cls = byte(x, 5);
                if (cur_alt == 0) {
                    if (numbers.contains(static_cast<u8>(cur_if))) err("interface " + std::to_string(cur_if) + " alt 0 comes twice");
                    numbers.insert(static_cast<u8>(cur_if));
                    if_class[static_cast<u8>(cur_if)] = cur_cls;
                    if (cur_cls == 0x02 || cur_cls == 0x03 || cur_cls == 0x08 || cur_cls == 0x01 || cur_cls == 0xFE || cur_cls == 0xFF || cur_cls == 0x0E)
                        if (cur_cls != 0x01 || byte(x, 6) == 1) functions.push_back(usb_class_name(cur_cls, byte(x, 6), byte(x, 7)));
                }
                line(1, "Interface " + std::to_string(cur_if) + (cur_alt ? " alt " + std::to_string(cur_alt) : std::string()) + ": " + usb_class_name(cur_cls, byte(x, 6), byte(x, 7)) +
                            str(byte(x, 8)) + ", " + std::to_string(eps_left) + (eps_left == 1 ? " endpoint" : " endpoints"));
            } else if (type == 0x05 && len >= 7) {  // endpoint
                ++ep_count;
                const u8 addr = byte(x, 2), at = byte(x, 3) & 3, interval = byte(x, 6);
                const u16 mps = le16(x, 4) & 0x7FF, extra = (le16(x, 4) >> 11) & 3;
                static const char* kType[] = {"control", "isochronous", "bulk", "interrupt"};
                line(2, std::string("Endpoint ") + hex2(addr) + " " + (addr & 0x80 ? "IN" : "OUT") + " " + std::to_string(addr & 0x0F) + ": " + kType[at] + ", " +
                            std::to_string(mps) + " bytes" + (extra ? " \xC3\x97" + std::to_string(extra + 1) : std::string()) + (at == 3 || at == 1 ? ", interval " + std::to_string(interval) : std::string()));
                if ((addr & 0x0F) == 0) err("endpoint " + hex2(addr) + " in interface " + std::to_string(cur_if) + ": endpoint 0 is the control pipe's");
                if (addr & 0x70) err("endpoint address " + hex2(addr) + " has reserved bits set");
                if (cur_alt == 0) {
                    if (eps.contains(addr)) err("endpoint " + hex2(addr) + " is used by two interfaces");
                    eps.insert(addr);
                }
                const std::string ep = "endpoint " + hex2(addr) + " (" + kType[at] + ")";
                if (at == 2) {
                    if (hs && mps != 512) err(ep + ": " + std::to_string(mps) + " bytes; at high speed a bulk endpoint's must be 512");
                    if (fs && !(mps == 8 || mps == 16 || mps == 32 || mps == 64)) err(ep + ": " + std::to_string(mps) + " bytes; at full speed a bulk endpoint's must be 8, 16, 32 or 64");
                    if (u.speed_mbps == 1) err(ep + ": low-speed devices have no bulk endpoints");
                } else if (at == 3) {
                    if (fs && mps > (u.speed_mbps == 1 ? 8 : 64)) err(ep + ": " + std::to_string(mps) + " bytes; at " + speed_name(u.speed_mbps) + " an interrupt endpoint's are " + (u.speed_mbps == 1 ? "8" : "64") + " at most");
                    if (hs && mps > 1024) err(ep + ": " + std::to_string(mps) + " bytes; 1024 at most");
                    if (interval == 0) err(ep + ": bInterval 0 (1 at least)");
                    if (hs && interval > 16) err(ep + ": bInterval " + std::to_string(interval) + "; at high speed it is an exponent, 1 to 16");
                } else if (at == 1) {
                    if (fs && mps > 1023) err(ep + ": " + std::to_string(mps) + " bytes; 1023 at most at full speed");
                    if ((fs || hs) && (interval < 1 || interval > 16)) err(ep + ": bInterval " + std::to_string(interval) + " (1 to 16)");
                } else {
                    err(ep + ": a control endpoint other than 0 (no host driver uses one)");
                }
            } else if (type == 0x24 && cur_cls == 0x02 && len >= 3) {  // CDC functional
                const u8 st = byte(x, 2);
                std::string more;
                if (st == 0x06 && len >= 5) {
                    unions.emplace_back(byte(x, 3), byte(x, 4));
                    more = ": control " + std::to_string(byte(x, 3)) + ", data " + std::to_string(byte(x, 4));
                } else if (st == 0x01 && len >= 5) {
                    more = ": data interface " + std::to_string(byte(x, 4));
                } else if (st == 0x00 && len >= 5) {
                    more = ": CDC " + bcd(le16(x, 3));
                }
                line(2, "CDC " + cdc_subtype(st) + more);
            } else if (type == 0x21 && cur_cls == 0x03 && len >= 9) {  // HID
                line(2, "HID " + bcd(le16(x, 2)) + ", report descriptor " + std::to_string(le16(x, 7)) + " bytes");
            } else if (type == 0x21 && cur_cls == 0xFE && len >= 7) {  // DFU functional
                line(2, "DFU: transfer size " + std::to_string(le16(x, 5)) + ", " + (byte(x, 2) & 1 ? "download" : "") + (byte(x, 2) & 2 ? " upload" : "") +
                            (byte(x, 2) & 8 ? ", detaches itself" : ""));
            } else {
                line(cur_if >= 0 ? 2 : 1, "Descriptor type " + hex2(type) + ", " + std::to_string(len) + " bytes");
            }
        }
        end_interface();
        if (numbers.size() != nif) err("bNumInterfaces says " + std::to_string(nif) + ", " + std::to_string(numbers.size()) + " are there");
        for (int i = 0; i < static_cast<int>(numbers.size()); ++i)
            if (!numbers.contains(static_cast<u8>(i))) {
                err("interface numbers skip " + std::to_string(i) + " (they must run 0, 1, 2...)");
                break;
            }
        for (const auto& [ctl, data] : unions) {
            if (!if_class.contains(data)) err("a CDC union names data interface " + std::to_string(data) + ", which is not there");
            else if (if_class[data] != 0x0A) warn("a CDC union's data interface " + std::to_string(data) + " is not of class CDC data (0x0a)");
            if (!if_class.contains(ctl)) err("a CDC union names control interface " + std::to_string(ctl) + ", which is not there");
        }
        // A composite device: each function of more than one interface (CDC's
        // two) inside an interface association, and the device's class 0xEF.
        const bool composite = numbers.size() > 1 && functions.size() - before > 1;
        for (const auto& [ctl, data] : unions)
            if (composite && !(in_iad.contains(ctl) && in_iad.contains(data)))
                err("CDC interfaces " + std::to_string(ctl) + " and " + std::to_string(data) + " are not in an interface association: Windows binds them as two devices, and the serial port does not appear");
        if (iads && !(cls == 0xEF && sub == 2 && proto == 1)) warn("interface associations, but the device's class is not 0xEF/2/1: Windows may not read them");
    }
    std::string fn;
    for (const std::string& f : functions) fn += (fn.empty() ? "" : ", ") + f;
    r.summary = "USB " + bcd(usb) + (u.speed_mbps ? " " + speed_name(u.speed_mbps) : std::string()) + ", " + std::to_string(u.configs.size()) +
                (u.configs.size() == 1 ? " configuration" : " configurations") + (fn.empty() ? std::string() : " (" + fn + ")");
    return r;
}

std::string usb_desc_markdown(const UsbDescReport& r, const std::string& title) {
    std::string md = "# " + title + "\n\n" + r.summary + ". ";
    if (r.errors.empty() && r.warnings.empty()) md += "Nothing wrong found in its descriptors.\n\n";
    else
        md += std::to_string(r.errors.size()) + (r.errors.size() == 1 ? " error, " : " errors, ") + std::to_string(r.warnings.size()) + (r.warnings.size() == 1 ? " warning.\n\n" : " warnings.\n\n");
    for (const std::string& e : r.errors) md += "- **Error:** " + e + "\n";
    for (const std::string& w : r.warnings) md += "- **Warning:** " + w + "\n";
    if (!r.errors.empty() || !r.warnings.empty()) md += "\n";
    return md + r.tree;
}

}  // namespace blit
