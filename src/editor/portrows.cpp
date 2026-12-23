// Serial ports as a picker lists them (portrows.hpp).
#include "portrows.hpp"

#include <algorithm>
#include <utility>

#include "probes.hpp"
#include "strutil.hpp"

namespace blit {

std::vector<PortRow> port_rows(const std::vector<UsbDevice>& devices, const std::string& host) {
    std::vector<PortRow> rows;
    for (const UsbDevice& d : devices) {
        if (d.ports.empty() || d.cls == 9) continue;
        const std::vector<ProbeRow> named = probe_rows({d});
        const std::string name = !named.empty() ? named.front().name : !d.product.empty() ? d.product : "USB serial port";
        for (size_t i = 0; i < d.ports.size(); ++i) {
            const UsbPort& p = d.ports[i];
            PortRow r;
            const std::string by_id = host.empty() ? serial_by_id(p.path) : std::string();
            r.id.path = !by_id.empty() ? by_id : p.path;
            r.id.serial = d.serial;
            r.id.vid = d.vid, r.id.pid = d.pid;
            r.id.iface = p.iface;
            r.id.name = name;
            r.id.host = host;
            r.text = std::string(path_base(p.path)) + "  " + name;
            if (!d.serial.empty()) r.text += "  " + d.serial;
            if (d.ports.size() > 1) {  // (which of them: by its interface's name, else its number, as an FT2232's two say the same)
                const bool own = !p.name.empty() && std::ranges::count(d.ports, p.name, &UsbPort::name) == 1;
                r.text += own ? "  " + p.name : "  interface " + std::to_string(p.iface);
            }
            if (!by_id.empty()) r.text += "  " + by_id;
            if (!host.empty()) r.text += "  on " + host;
            rows.push_back(std::move(r));
        }
    }
    std::ranges::stable_sort(rows, {}, &PortRow::text);
    return rows;
}

}  // namespace blit
