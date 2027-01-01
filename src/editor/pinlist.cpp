#include "pinlist.hpp"

#include <algorithm>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr u8 kPlain = 0, kAccent = 3, kQuiet = 4, kFault = 5;
constexpr const char* kDot = " \xC2\xB7 ";

size_t cells_of(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

struct Cells {
    std::string pin, name, signal, live, wrong, place;
};

Cells cells_for(const ChipPin& p) {
    Cells c;
    c.pin = p.name, c.name = p.names(), c.signal = p.signals();
    if (p.live) c.live = gpio_words(*p.live);
    if (p.disagrees()) c.wrong = "\xE2\x9C\x97 set to be " + p.wanted();
    if (const PinUse* u = p.set(); u && !u->file.empty()) c.place = std::string(path_base(u->file)) + ":" + std::to_string(u->line);
    return c;
}

}  // namespace

void pin_list_text(ChipText* out, std::vector<PinListRow>* rows, const PinList& pins, const PinListHead& head) {
    const auto end = [&](PinListRow row = {}) { out->end(), rows->push_back(std::move(row)); };
    const auto line = [&](std::string_view s, u8 st) { out->put(s, st), end(); };

    const size_t named = pins.named(), wrong = pins.disagreeing();
    std::string title = "GPIO pins";
    for (const std::string& f : head.from) title += kDot + f;
    title += kDot + std::to_string(named) + (named == 1 ? " pin is used" : " pins are used");
    if (head.live) title += std::string(kDot) + "modes at the last stop";
    line(title, kAccent);
    if (wrong) line(std::to_string(wrong) + (wrong == 1 ? " pin is not in the mode it is set to" : " pins are not in the mode they are set to"), kFault);
    line("Enter goes to the line that sets a pin" + std::string(kDot) + "a assigns it" + kDot + "r reads it all again", kQuiet);
    if (head.reading) line("Reading what the project says of its pins\xE2\x80\xA6", kQuiet);
    else if (!named) line("Nothing here says what a pin is for: no CubeMX project (.ioc), no devicetree, no pin named in the sources", kQuiet);
    for (const std::string& n : head.notes) line(n, kQuiet);

    std::vector<Cells> table;
    for (const ChipPin& p : pins.pins) table.push_back(cells_for(p));
    const auto wide = [&](std::string Cells::* what, size_t most) {
        size_t w = 0;
        for (const Cells& c : table) w = std::max(w, std::min(cells_of(c.*what), most));
        return w ? w + 2 : 0;
    };
    const size_t pin = 2, name = pin + wide(&Cells::pin, 12), signal = name + wide(&Cells::name, 28), live = signal + wide(&Cells::signal, 32);
    const size_t mark = live + wide(&Cells::live, 64), place = mark + wide(&Cells::wrong, 40);
    std::string port;
    for (size_t i = 0; i < table.size(); ++i) {
        const ChipPin& p = pins.pins[i];
        if (std::string of = pin_port(p); of != port) {
            port = std::move(of);
            end();
            out->put(port, kAccent);
            if (const auto said = pins.ports.find(port); said != pins.ports.end()) out->put("  " + said->second, kQuiet);
            end();
        }
        const Cells& c = table[i];
        const bool used = !p.uses.empty(), fault = !c.wrong.empty();
        const auto cell = [&](size_t at, const std::string& s, u8 st) {
            if (s.empty()) return;
            if (out->cells() + 2 > at && out->cells()) out->put("  ");  // (one before it was wider than its column)
            out->to(at), out->put(s, st);
        };
        const u8 plain = fault ? kFault : used ? kPlain : kQuiet;
        cell(pin, c.pin, plain), cell(name, c.name, fault ? kFault : kAccent), cell(signal, c.signal, plain);
        cell(live, c.live, plain), cell(mark, c.wrong, kFault), cell(place, c.place, kQuiet);
        end({p.key, p.fpga});
    }
    // (A port that could not be read, and that no pin of the project is of.)
    for (const auto& [of, why] : pins.ports)
        if (std::ranges::none_of(pins.pins, [&](const ChipPin& p) { return pin_port(p) == of; })) end(), out->put(of, kAccent), out->put("  " + why, kQuiet), end();
}

}  // namespace blit
