// The programs that switch a USB port's power (usbpower.hpp).
#include "usbpower.hpp"

#include <algorithm>
#include <cctype>

namespace blit {

namespace {

struct Row {
    std::string_view tool;
    std::vector<std::string> (*argv)(const std::string& hub, const std::string& port, bool on);
    bool needs_hub;
    const char* how;  // how it is written
};

// Yepkit's boards, by ykushcmd: the first YKUSH is its default, the others a word of their own.
std::vector<std::string> ykush(const char* model, const std::string& hub, const std::string& port, bool on) {
    std::vector<std::string> a;
    a.reserve(6);
    for (const std::string& word : {std::string("ykushcmd"), std::string(model), std::string(hub.empty() ? "" : "-s"), hub, std::string(on ? "-u" : "-d"), std::string_view(model) == "ykushxs" ? std::string() : port})  // (it has the one)
        if (!word.empty()) a.push_back(word);
    return a;
}

constexpr Row kUsbSwitches[] = {
    // Any hub with switched ports (libusb): where it is plugged in, as uhubctl lists it.
    {"uhubctl", [](const std::string& hub, const std::string& port, bool on) { return std::vector<std::string>{"uhubctl", "-l", hub, "-p", port, "-a", on ? "on" : "off"}; }, true, "uhubctl:LOCATION:PORT"},
    {"ykush", [](const std::string& hub, const std::string& port, bool on) { return ykush("", hub, port, on); }, false, "ykush:SERIAL:PORT"},
    {"ykush3", [](const std::string& hub, const std::string& port, bool on) { return ykush("ykush3", hub, port, on); }, false, "ykush3:SERIAL:PORT"},
    {"ykushxs", [](const std::string& hub, const std::string& port, bool on) { return ykush("ykushxs", hub, port, on); }, false, "ykushxs:SERIAL:1"},
};

}  // namespace

bool usb_switch(std::string_view port, UsbSwitch* out, std::string* why) {
    const size_t a = port.find(':'), z = port.rfind(':');
    std::string forms;
    for (const Row& r : kUsbSwitches) {
        forms += (forms.empty() ? "" : ", ") + std::string(r.how);
        if (a == std::string_view::npos || port.substr(0, a) != r.tool) continue;
        const std::string hub(z > a ? port.substr(a + 1, z - a - 1) : std::string_view{}), n(port.substr(z + 1));
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.' || c == ',' || c == '_'; };
        if (n.empty() || !std::ranges::all_of(n, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }) || (r.needs_hub && hub.empty()) || hub.starts_with('-') || !std::ranges::all_of(hub, word)) {
            *why = "\"" + std::string(port) + "\" is not " + r.how;
            return false;
        }
        out->on = r.argv(hub, n, true), out->off = r.argv(hub, n, false);
        out->name = "port " + n + " of the hub " + (hub.empty() ? std::string(r.tool) : hub);
        return true;
    }
    *why = "\"" + std::string(port) + "\" is no switched USB port (" + forms + ")";
    return false;
}

}  // namespace blit
