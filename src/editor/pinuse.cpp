#include "pinuse.hpp"

#include <algorithm>
#include <array>
#include <cstdio>

#include "devicetree.hpp"
#include "dtpins.hpp"
#include "fwpins.hpp"
#include "ioc.hpp"
#include "pins.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

void add(ChipPin* p, PinUse u) {
    const auto after = std::ranges::find_if(p->uses, [&](const PinUse& x) { return x.from > u.from; });
    p->uses.insert(after, std::move(u));
}

std::string joined(const ChipPin& p, std::string PinUse::* what) {
    std::string out;
    std::vector<std::string> had;
    for (const PinUse& u : p.uses) {
        const std::string& s = u.*what;
        if (s.empty() || std::ranges::any_of(had, [&](const std::string& h) { return str_lower(h) == str_lower(s); })) continue;
        had.push_back(s);
        out += (out.empty() ? "" : ", ") + s;
    }
    return out;
}

// The uses that say a mode, without those that say only "a GPIO" where another says which way.
std::vector<const PinUse*> asking(const ChipPin& p) {
    std::vector<const PinUse*> out;
    for (const PinUse& u : p.uses)
        if (u.mode != PinMode::kUnsaid) out.push_back(&u);
    if (std::ranges::any_of(out, [](const PinUse* u) { return u->mode == PinMode::kInput || u->mode == PinMode::kOutput; }))
        std::erase_if(out, [](const PinUse* u) { return u->mode == PinMode::kEither; });
    return out;
}

// Which way a device of a devicetree uses a GPIO, by what it is and what it calls it.
PinMode gpio_way(const DtTree& t, const DtPinUse& u) {
    if (u.by.starts_with("interrupt")) return PinMode::kInput;
    const int parent = t.nodes[static_cast<size_t>(u.node)].parent;
    if (parent >= 0 && t.is(parent, "gpio-leds")) return PinMode::kOutput;
    if (parent >= 0 && t.is(parent, "gpio-keys*")) return PinMode::kInput;
    const DtNode& n = t.nodes[static_cast<size_t>(u.node)];
    if (n.prop("gpio-hog")) return n.prop("input") ? PinMode::kInput : PinMode::kOutput;
    static constexpr std::array<std::string_view, 7> kOut{"RESET", "ENABLE", "EN", "CS", "POWER", "WAKE", "BACKLIGHT"}, kIn{"INT", "IRQ", "INTERRUPT", "ALERT", "BUSY", "DRDY", "READY"};
    for (const std::string& w : dt_words(u.signal)) {
        if (std::ranges::find(kOut, w) != kOut.end()) return PinMode::kOutput;
        if (std::ranges::find(kIn, w) != kIn.end()) return PinMode::kInput;
    }
    return PinMode::kEither;
}

}  // namespace

// ---------------------------------------------------------------- one pin

const PinUse* ChipPin::set() const { return uses.empty() ? nullptr : &uses.front(); }
std::string ChipPin::names() const { return joined(*this, &PinUse::name); }
std::string ChipPin::signals() const { return joined(*this, &PinUse::signal); }

std::string ChipPin::wanted() const {
    std::string out;
    for (const PinUse* u : asking(*this)) {
        std::string s;
        switch (u->mode) {
            case PinMode::kInput: s = "an input"; break;
            case PinMode::kOutput: s = "an output"; break;
            case PinMode::kEither: s = "a GPIO"; break;
            case PinMode::kAlternate: s = u->function >= 0 ? "AF" + std::to_string(u->function) : std::string("an alternate function"); break;
            case PinMode::kAnalog: s = "analog"; break;
            case PinMode::kUnsaid: continue;
        }
        if (!out.contains(s)) out += (out.empty() ? "" : " or ") + s;
    }
    return out;
}

bool ChipPin::disagrees() const {
    if (!live) return false;
    const std::vector<const PinUse*> all = asking(*this);
    return !all.empty() && std::ranges::none_of(all, [&](const PinUse* u) { return pin_agrees(*u, *live); });
}

bool pin_agrees(const PinUse& u, const GpioPin& p) {
    switch (u.mode) {
        case PinMode::kUnsaid: return true;
        case PinMode::kInput: return p.mode == GpioPin::kInput;
        case PinMode::kOutput: return p.mode == GpioPin::kOutput;
        case PinMode::kEither: return p.mode == GpioPin::kInput || p.mode == GpioPin::kOutput;
        case PinMode::kAlternate: return p.mode == GpioPin::kAlternate && (u.function < 0 || u.function == p.function);
        case PinMode::kAnalog: return p.mode == GpioPin::kAnalog;
    }
    return true;
}

PinMode pin_signal_mode(std::string_view s) {
    if (s.starts_with("S_")) s.remove_prefix(2);  // (one several pins could share)
    if (s.empty()) return PinMode::kUnsaid;
    if (s.starts_with("GPIO_Output")) return PinMode::kOutput;
    if (s.starts_with("GPIO_Input") || s.starts_with("GPXTI") || s.contains("EXTI")) return PinMode::kInput;
    if (s.starts_with("GPIO_Analog") || s.starts_with("SharedAnalog") || s.starts_with("OPAMP") || s.starts_with("COMP_DAC") || (s.starts_with("UCPD") && s.contains("_CC"))) return PinMode::kAnalog;
    if (s.starts_with("GPIO")) return PinMode::kEither;
    if (s.starts_with("ADC") || (s.starts_with("COMP") && s.contains("_IN"))) return s.contains("_IN") ? PinMode::kAnalog : PinMode::kUnsaid;
    if (s.starts_with("DAC")) return s.contains("_OUT") ? PinMode::kAnalog : PinMode::kUnsaid;
    // (Those the pin gives to a part of the chip whatever its mode is set to, or not on every chip by an alternate function.)
    if (s.starts_with("RCC_OSC") || s.starts_with("RTC_") || s.starts_with("TAMP_") || s.starts_with("PWR_") || s.starts_with("USB_D") || s.contains("WKUP")) return PinMode::kUnsaid;
    if (s.starts_with("SYS_") && !s.starts_with("SYS_J") && !s.starts_with("SYS_SW") && !s.starts_with("SYS_TRACE")) return PinMode::kUnsaid;
    return PinMode::kAlternate;
}

// ---------------------------------------------------------------- the list

ChipPin& PinList::at(std::string_view name, bool fpga) {
    const std::string key = fpga ? std::string(name) : dt_pin_key(name);
    if (const auto it = std::ranges::find_if(pins, [&](const ChipPin& p) { return p.fpga == fpga && p.key == key; }); it != pins.end()) return *it;
    ChipPin& p = pins.emplace_back();
    p.key = key, p.name = std::string(name), p.fpga = fpga;
    p.spellings = fpga ? std::vector<std::string>{p.name} : dt_pin_spellings(p.key, p.name);
    return p;
}

const ChipPin* PinList::find(std::string_view name, bool fpga) const {
    const std::string key = fpga ? std::string(name) : dt_pin_key(name);
    const auto it = std::ranges::find_if(pins, [&](const ChipPin& p) { return p.fpga == fpga && p.key == key; });
    return it == pins.end() ? nullptr : &*it;
}

void PinList::sort() {
    std::ranges::stable_sort(pins, [](const ChipPin& a, const ChipPin& b) { return a.fpga != b.fpga ? b.fpga : dt_name_less(a.name, b.name); });
}

size_t PinList::named() const {
    return static_cast<size_t>(std::ranges::count_if(pins, [](const ChipPin& p) { return !p.uses.empty(); }));
}
size_t PinList::disagreeing() const {
    return static_cast<size_t>(std::ranges::count_if(pins, [](const ChipPin& p) { return p.disagrees(); }));
}

std::string pin_port(const ChipPin& p) {
    if (p.fpga) return "The FPGA's";
    const std::string& k = p.key;
    if (k.size() > 2 && k[0] == 'P') {
        if (const size_t dot = k.find('.'); dot != std::string::npos) return "Port " + k.substr(1, dot - 1);
        if (k.find_first_not_of("0123456789", 2) == std::string::npos && k[1] >= 'A' && k[1] <= 'Z') return std::string("Port ") + k[1];
    }
    return k.starts_with("IO") ? "GPIO" : "Other pins";
}

// ---------------------------------------------------------------- what fills it in

void pins_of_ioc(PinList* out, const Ioc& ioc, const std::string& file) {
    const std::vector<IocPin> pins = ioc.pins();
    for (size_t i = 0; i < pins.size(); ++i) {
        const std::string pin = ioc_port_pin(pins[i].name);
        if (pins[i].virt || pins[i].signal.empty() || pin.empty()) continue;
        PinUse u;
        u.from = PinUse::kCubeMx, u.name = pins[i].label, u.signal = pins[i].signal, u.mode = pin_signal_mode(u.signal);
        u.file = file, u.line = std::max(1u, ioc.line_of(pins[i].name + ".Signal")), u.index = i;
        add(&out->at(pin), std::move(u));
    }
}

void pins_of_devicetree(PinList* out, const DtTree& t, const DtPins& pins) {
    for (size_t i = 0; i < pins.uses.size(); ++i) {
        const DtPinUse& d = pins.uses[i];
        PinUse u;
        u.from = PinUse::kDevicetree, u.name = t.title(d.node), u.index = i;
        u.signal = d.signal.empty() || d.signal == u.name || d.signal == d.name ? d.by : d.signal;
        if (!d.mux) u.mode = gpio_way(t, d);
        else if (d.gpio) u.mode = PinMode::kEither;
        else if (d.analog) u.mode = PinMode::kAnalog;
        else if (d.function >= 0) u.mode = PinMode::kAlternate, u.function = d.function;
        else u.mode = pin_signal_mode(d.signal);
        if (d.pin.there() && static_cast<size_t>(d.pin.file) < t.files.size()) u.file = t.files[static_cast<size_t>(d.pin.file)], u.line = std::max(1u, d.pin.line);
        ChipPin& p = out->at(d.name);
        add(&p, std::move(u));
    }
}

void pins_of_firmware(PinList* out, const std::vector<FwPin>& pins) {
    for (size_t i = 0; i < pins.size(); ++i) {
        const FwPin& f = pins[i];
        if (f.pins.empty()) continue;
        PinUse u;
        u.from = PinUse::kFirmware, u.name = f.name, u.words = f.words, u.file = f.file, u.line = f.line, u.index = i;
        ChipPin& p = out->at(f.pins.front());
        for (const std::string& s : f.pins)
            if (std::ranges::find(p.spellings, s) == p.spellings.end()) p.spellings.push_back(s);
        add(&p, std::move(u));
    }
}

void pins_of_constraints(PinList* out, const std::vector<PinSetting>& settings) {
    for (size_t i = 0; i < settings.size(); ++i) {
        const PinSetting& s = settings[i];
        if (s.prop != "pin" || s.value.empty()) continue;
        PinUse u;
        u.from = PinUse::kConstraints, u.name = s.name, u.words = {s.name}, u.file = s.file, u.line = s.line, u.index = i;
        // (An I/O standard is the port's, on a line of its own or on this one.)
        for (const PinSetting& o : settings)
            if (o.prop == "iostd" && pins_match(o.name, s.name)) u.signal = o.value;
        add(&out->at(s.value, true), std::move(u));
    }
}

void pins_live(PinList* out, char port, const GpioRegs& r) {
    const std::string name = std::string("P") + port;
    if (gpio_unclocked(r)) {
        char all[16];
        std::snprintf(all, sizeof all, "0x%08x", r.idr);
        out->ports[std::string("Port ") + port] = std::string("its clock is off, so its registers cannot be read (they answer ") + all + "): the program turns it on in RCC";
        return;
    }
    for (u32 i = 0; i < 16; ++i) out->at(name + std::to_string(i)).live = gpio_pin(r, i);
}

}  // namespace blit
