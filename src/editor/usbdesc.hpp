#pragma once

// A USB device's descriptors (appusbdesc.cpp): its device and configuration
// descriptors as the host read them (sysfs's descriptors file on Linux, the
// device's own through IOKit on macOS), read into a tree (configuration,
// interface associations, interfaces with their class-specific descriptors,
// endpoints) and checked for what goes wrong in device firmware (TinyUSB,
// STM32's USB library, ESP-IDF's): lengths that do not add up, counts that
// do not match, endpoints used twice, packet sizes and intervals the speed
// does not allow, a composite device without its interface associations.

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct UsbDescriptors {
    std::string device;  // (18 bytes)
    std::vector<std::string> configs;
    int speed_mbps = 0;  // 1 (low), 12 (full), 480 (high), 5000...; 0 if not known
    std::vector<std::pair<u8, std::string>> strings;  // (index, text) of those known
};

// Linux: those of the device sysfs names `location` under `root`
// (/sys/bus/usb/devices, or BLIT_USB_ROOT's): its descriptors file split
// into the device's and each configuration's, its speed and its strings.
bool usb_descriptors_sysfs(const std::string& root, const std::string& location, UsbDescriptors* out, std::string* why);
// This machine's (sysfs on Linux, IOKit on macOS).
bool usb_descriptors(const std::string& location, UsbDescriptors* out, std::string* why);
// Those of a device plugged in where the folder is: another machine's from
// its sysfs, where it runs Linux (why says so where it has none).
bool usb_descriptors_at(const std::string& root, const std::string& location, UsbDescriptors* out, std::string* why);

struct UsbDescReport {
    std::string tree;                  // (Markdown: the tree, a line each)
    std::vector<std::string> errors;   // what breaks it on some host
    std::vector<std::string> warnings; // what one host or another minds
    std::string summary;               // "USB 2.0 full speed, 1 configuration, 3 interfaces (CDC ACM, HID)"
};
UsbDescReport usb_desc_check(const UsbDescriptors& d);
std::string usb_desc_markdown(const UsbDescReport& r, const std::string& title);

std::string usb_class_name(u8 cls, u8 sub, u8 proto);

}  // namespace blit
