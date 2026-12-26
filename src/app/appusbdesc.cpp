// "Show a USB device's descriptors…" (usbdesc.hpp): the devices plugged in
// (hubs left out) to pick from, the board's first when its run
// configuration names its serial port; the one picked read and checked, on
// a page: what was wrong first, then its tree.

#include <cstdio>

#include "appusbdesc.hpp"
#include "flash.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "usb.hpp"
#include "usbdesc.hpp"
#include "build.hpp"

namespace blit {

void UsbDescFeature::pick() {
    // (Where the boards are plugged in, as the probe picker lists them:
    // another machine's agent is asked, which waits for its connection.)
    tasks_.job([this, root = build_.boards_root()](std::stop_token) -> std::function<void()> {
        std::vector<UsbDevice> all;
        std::string why;
        if (!usb_list_at(root, &all, &why)) return [this, why] { status_.notify(why, 1); };
        return [this, root, all = std::move(all)] { listed(root, all); };
    });
}

void UsbDescFeature::listed(const std::string& root, std::vector<UsbDevice> all) {
    std::string host, there;
    const bool far = split_remote(root, &host, &there);
    const std::string on = far ? " on " + host : std::string();
    std::erase_if(all, [](const UsbDevice& d) { return d.cls == 9; });
    if (all.empty()) return status_.notify("No USB devices are plugged in" + on + " (hubs aside)", 1);
    // The board's (its serial port's device) first.
    std::string port;
    std::string chip;
    if (const BuildTask* c = build_.board_config()) port = c->board.port, chip = c->board.chip;
    if (port.empty() && (chip.empty() || esp_chip(chip))) port = esp_port_among(chip, all);  // (else an ESP32's, the one plugged in)
    if (!port.empty())
        std::stable_partition(all.begin(), all.end(), [&](const UsbDevice& d) {
            for (const UsbPort& p : d.ports)
                if (p.path == port) return true;
            return false;
        });
    std::vector<std::string> items;
    for (const UsbDevice& d : all) {
        char id[16];
        std::snprintf(id, sizeof id, "%04x:%04x", d.vid, d.pid);
        items.push_back(std::string(id) + "  " + (d.product.empty() ? std::string("(no product string)") : d.product) + (d.manufacturer.empty() ? "" : "  \xC2\xB7 " + d.manufacturer) +
                        (d.ports.empty() ? "" : "  \xC2\xB7 " + d.ports.front().path) + (far ? "  \xC2\xB7" + on : ""));
    }
    status_.choose("USB device", items, [this, root, all](int i) {
        if (i < 0 || static_cast<size_t>(i) >= all.size()) return;
        show(all[static_cast<size_t>(i)], root);
    });
}

void UsbDescFeature::show(const UsbDevice& dev, const std::string& root) {
    char id[16];
    std::snprintf(id, sizeof id, "%04x:%04x", dev.vid, dev.pid);
    const std::string name = dev.product.empty() ? std::string(id) : dev.product;
    tasks_.job([this, root, name, title = name + " (" + id + ")", location = dev.location](std::stop_token) -> std::function<void()> {
        UsbDescriptors d;
        std::string why;
        if (!usb_descriptors_at(root, location, &d, &why)) return [this, name, why] { status_.notify("Cannot read the descriptors of " + name + ": " + why, 1); };
        return [this, name, title, r = usb_desc_check(d)] {
            panels_.open_page("USB: " + name, usb_desc_markdown(r, title));
            if (!r.errors.empty()) status_.notify(name + ": " + std::to_string(r.errors.size()) + (r.errors.size() == 1 ? " error" : " errors") + " in its descriptors", 1);
        };
    });
}

}  // namespace blit
