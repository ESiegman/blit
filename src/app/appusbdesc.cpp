// "Show a USB device's descriptors…" (usbdesc.hpp): the devices plugged in
// (hubs left out) to pick from, the board's first when its run
// configuration names its serial port; the one picked read and checked, on
// a page: what was wrong first, then its tree.

#include <cstdio>

#include "appusbdesc.hpp"
#include "flash.hpp"
#include "usb.hpp"
#include "usbdesc.hpp"
#include "build.hpp"

namespace blit {

void UsbDescFeature::pick() {
    // (A list read here, not on a worker: sysfs's few files, or IOKit's
    // registry, take milliseconds.)
    std::vector<UsbDevice> all = usb_list();
    std::erase_if(all, [](const UsbDevice& d) { return d.cls == 9; });
    if (all.empty()) return status_.notify("No USB devices are plugged in (hubs aside)", 1);
    // The board's (its serial port's device) first.
    std::string port;
    std::string chip;
    if (const BuildTask* c = build_.board_config()) port = c->board.port, chip = c->board.chip;
    if (port.empty() && (chip.empty() || esp_chip(chip))) port = esp_port_here(chip, port);  // (else an ESP32's, the one plugged in)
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
                        (d.ports.empty() ? "" : "  \xC2\xB7 " + d.ports.front().path));
    }
    status_.choose("USB device", items, [this, all](int i) {
        if (i < 0 || static_cast<size_t>(i) >= all.size()) return;
        show(all[static_cast<size_t>(i)]);
    });
}

void UsbDescFeature::show(const UsbDevice& dev) {
    UsbDescriptors d;
    std::string why;
    char id[16];
    std::snprintf(id, sizeof id, "%04x:%04x", dev.vid, dev.pid);
    const std::string name = dev.product.empty() ? std::string(id) : dev.product;
    if (!usb_descriptors(dev.location, &d, &why)) return status_.notify("Cannot read the descriptors of " + name + ": " + why, 1);
    const UsbDescReport r = usb_desc_check(d);
    panels_.open_page("USB: " + name, usb_desc_markdown(r, name + " (" + id + ")"));
    if (!r.errors.empty()) status_.notify(name + ": " + std::to_string(r.errors.size()) + (r.errors.size() == 1 ? " error" : " errors") + " in its descriptors", 1);
}

}  // namespace blit
