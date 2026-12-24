// An STM32CubeMX project (.ioc, milestone 18): opened, or "Show the CubeMX
// project's pins and clocks", it is a tab of its pins (each package pin in
// its place, what CubeMX assigned it and its label), its peripherals and
// the clocks CubeMX stored (no clock tree is solved here), and beside it
// the package drawn from ST's pin data (an mcu/NAME.xml of
// STM32_open_pin_data, found where CubeMX keeps its own, else fetched once
// asked). A pin is assigned, labelled or freed in the tab (the .ioc
// written at once, the rest of it as it was), and g runs CubeMX's code
// generator in script mode (STM32CubeMX -q: config load, project generate).
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "appioc.hpp"
#include "doc.hpp"
#include "strutil.hpp"
#include "netlog.hpp"
#include "build.hpp"
#include "diagram.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "imagetabs.hpp"
#include "ioc.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

struct IocFeature::IocUi {
    std::string path;
    Ioc ioc;
    McuPins mcu;
    bool have_mcu = false;
    std::string mcu_why;  // (no pin data: why, as the tab says it)
    u64 doc = 0, pic_doc = 0, gen = 0;
    std::string picture;
    std::vector<std::string> lines;  // (each line's pin; "" none)
    bool fetching = false;
    // Workers' results.
    std::mutex mu;
    struct Done {
        bool painted = false;
        std::vector<u8> rgba;
        int w = 0, h = 0;
        u64 gen = 0;
        std::string why;  // (a fetch: why it failed)
    };
    std::vector<Done> done;
    std::vector<std::jthread> threads;
    int busy = 0;
};

namespace {

constexpr const char* kPinsUrl = "https://raw.githubusercontent.com/STMicroelectronics/STM32_open_pin_data/master/mcu/";

std::string home() {
    const char* h = std::getenv("HOME");
    return h && *h ? h : "";
}

std::string file_name(const std::string& p) { return std::string(path_base(p)); }

bool is_file(const std::string& p) {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

// Where blit keeps the pin data it fetched.
std::string fetched_dir() { return home().empty() ? std::string() : home() + "/.local/share/blit/stm32-pins"; }

// The folders ST's pin data may be in: BLIT_STM32_PIN_DATA's (a clone of
// STM32_open_pin_data, or its mcu/), what blit fetched, CubeMX's own db/mcu
// (as its installers put it on Linux, macOS and Windows' WSL-less layout).
std::vector<std::string> pin_data_dirs() {
    std::vector<std::string> out;
    if (const char* e = std::getenv("BLIT_STM32_PIN_DATA"); e && *e) out.push_back(std::string(e) + "/mcu"), out.emplace_back(e);
    if (!fetched_dir().empty()) out.push_back(fetched_dir());
    if (!home().empty()) out.push_back(home() + "/STM32CubeMX/db/mcu");
    out.emplace_back("/Applications/STMicroelectronics/STM32CubeMX.app/Contents/Resources/db/mcu");
    out.emplace_back("/opt/st/stm32cubemx/db/mcu");
    out.emplace_back("/usr/local/STMicroelectronics/STM32Cube/STM32CubeMX/db/mcu");
    return out;
}

// CubeMX itself: BLIT_CUBEMX, the PATH's, where its installers put it.
std::string cubemx_program() {
    if (const char* e = std::getenv("BLIT_CUBEMX"); e && *e) return e;
    if (const char* path = std::getenv("PATH"))
        for (std::string_view p = path; !p.empty();) {
            const size_t c = std::min(p.find(':'), p.size());
            const std::string dir(p.substr(0, c));
            if (!dir.empty() && ::access((dir + "/STM32CubeMX").c_str(), X_OK) == 0) return dir + "/STM32CubeMX";
            p.remove_prefix(std::min(c + 1, p.size()));
        }
    const std::string h = home();
    for (const std::string& p : {h + "/STM32CubeMX/STM32CubeMX", std::string("/Applications/STMicroelectronics/STM32CubeMX.app/Contents/MacOs/STM32CubeMX"),
                                 std::string("/opt/st/stm32cubemx/STM32CubeMX"), std::string("/usr/local/STMicroelectronics/STM32Cube/STM32CubeMX/STM32CubeMX")})
        if (::access(p.c_str(), X_OK) == 0) return p;
    return {};
}

// What a pin's assignment is, for its colour: 0 free, 1 GPIO, 2 a peripheral's, 3 the system's (debug, clocks), 4 power, 5 reset or boot.
int pin_kind(const McuPin* m, const std::string& signal) {
    if (m && m->type == "Power") return 4;
    if (m && (m->type == "Reset" || m->type == "Boot")) return 5;
    if (signal.empty()) return 0;
    if (signal.starts_with("GPIO") || signal.starts_with("GPXTI")) return 1;
    if (signal.starts_with("SYS_") || signal.starts_with("RCC_")) return 3;
    return 2;
}

}  // namespace

// "Show the CubeMX project's pins and clocks": the .ioc in front, else the
// folder's (the one there is; several: chosen).
void IocFeature::show() {
    if (docs_.front_doc() && docs_.front_doc()->ed.path.ends_with(".ioc")) {
        open(docs_.front_doc()->ed.path);
        return;
    }
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("No CubeMX project (.ioc) in front, nor in the folder", 1);
    std::vector<std::string> found;
    for (const FsEntry& e : fs_list(root))
        if (!e.dir && e.name.ends_with(".ioc")) found.push_back(root + "/" + e.name);
    if (found.empty()) return status_.notify("No CubeMX project (.ioc) in front, nor in the folder", 1);
    if (found.size() == 1) {
        open(found[0]);
        return;
    }
    std::vector<std::string> names;
    for (const std::string& f : found) names.push_back(file_name(f));
    status_.choose("CubeMX project", names, [this, found](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) open(found[static_cast<size_t>(i)]);
    });
}

bool IocFeature::open(const std::string& path) {
    std::string text, why;
    if (!fs_read(path, &text, 16u << 20)) return status_.notify("Cannot read " + path, 1), false;
    Ioc ioc;
    if (!ioc.read(text, &why)) return status_.notify(file_name(path) + ": " + why, 1), false;
    if (!iocui_) iocui_ = std::make_shared<IocUi>();
    IocUi& ui = *iocui_;
    ui.path = path;
    ui.ioc = std::move(ioc);
    find_mcu();
    panels_.view_open(&ui.doc, "Pins");
    if (Doc* d = docs_.find_doc(ui.doc)) d->title = "Pins \xC2\xB7 " + file_name(path), d->no_numbers = true;
    fill(0);
    if (ui.have_mcu) {
        // (The package: a picture tab after it.)
        if (!ui.pic_doc || !panels_.tab_open(ui.pic_doc)) {
            panels_.new_doc_behind([&](Doc& p) {
                p.title = "Package";
                p.read_only = true;
                ui.pic_doc = p.id;
                ui.picture = "pins:" + std::to_string(p.id) + ":0";
                static const u8 kClear[4] = {0, 0, 0, 0};
                panels_.picture_made(ui.picture, kClear, 1, 1);
                p.image = panels_.picture_view(ui.picture);
            });
        }
        paint();
    }
    return true;
}

// The MCU's pin data, where it is.
void IocFeature::find_mcu() {
    IocUi& ui = *iocui_;
    ui.have_mcu = false;
    const std::string name = ui.ioc.mcu();
    if (name.empty()) return void(ui.mcu_why = "The project names no MCU (Mcu.Name)");
    for (const std::string& dir : pin_data_dirs()) {
        const std::string f = dir + "/" + name + ".xml";
        std::string xml, why;
        if (!is_file(f) || !fs_read(f, &xml, 32u << 20)) continue;
        if (!ui.mcu.read(xml, &why)) {
            ui.mcu_why = f + ": " + why;
            return;
        }
        ui.have_mcu = true;
        ui.mcu_why.clear();
        return;
    }
    ui.mcu_why = "ST's pin data for " + name + " is not here (CubeMX's db/mcu, or one fetched): f fetches " + name + ".xml (15 to 150 KB) from github.com/STMicroelectronics/STM32_open_pin_data (BSD-3-Clause)";
}

// The tab's lines: the MCU, its package and how many pins are assigned;
// each pin (the package's in their places, else those assigned), what it
// is assigned and its label; the modes with no pin; the peripherals; the
// clocks as CubeMX stored them, then RCC's settings.
void IocFeature::fill(i64 at) {
    IocUi& ui = *iocui_;
    if (!panels_.tab_open(ui.doc)) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    auto line = [&](const std::string& pin) { ui.lines.push_back(pin), add("\n", 0); };
    const std::vector<IocPin> pins = ui.ioc.pins();
    std::map<std::string, const IocPin*> by_name;
    for (const IocPin& p : pins) by_name[p.name] = &p;
    size_t io = 0, assigned = 0;
    if (ui.have_mcu)
        for (const McuPin& m : ui.mcu.pins)
            if (m.type == "I/O" || m.type == "MonoIO") {
                ++io;
                if (const auto it = by_name.find(m.name); it != by_name.end() && !it->second->signal.empty()) ++assigned;
            }
    if (!ui.have_mcu)
        for (const IocPin& p : pins) assigned += !p.virt && !p.signal.empty();
    std::string head = ui.ioc.part() + " \xC2\xB7 " + ui.ioc.package() + " \xC2\xB7 " + std::to_string(assigned) + (ui.have_mcu ? " of " + std::to_string(io) + " I/O pins" : std::string(" pins")) + " assigned \xC2\xB7 " + file_name(ui.path);
    add(head, 0), line({});
    add("Enter assigns a pin \xC2\xB7 l labels it \xC2\xB7 g generates the code with CubeMX", 4), line({});
    if (!ui.mcu_why.empty()) add(ui.fetching ? "Fetching ST's pin data for " + ui.ioc.mcu() + "\xE2\x80\xA6" : ui.mcu_why, 3), line({});
    add("", 0), line({});
    add("Pins", 3), line({});
    size_t wide = 4;
    if (ui.have_mcu)
        for (const McuPin& m : ui.mcu.pins) wide = std::max(wide, m.name.size());
    for (const IocPin& p : pins) wide = std::max(wide, p.name.size());
    auto row = [&](const std::string& pos, const std::string& name, const McuPin* m, const IocPin* p) {
        std::string r = "  " + std::string(pos.size() < 4 ? 4 - pos.size() : 0, ' ') + pos + "  " + name + std::string(wide - std::min(wide, name.size()), ' ');
        const std::string signal = p ? p->signal : std::string();
        const int kind = pin_kind(m, signal);
        if (kind == 4 || kind == 5) {
            add(r, 4), add("  " + std::string(kind == 4 ? "power" : m->type == "Reset" ? "reset" : "boot"), 4);
        } else if (signal.empty()) {
            add(r, 4);
        } else {
            add(r, 0);
            add("  " + signal, kind == 1 ? 3 : 0);
            if (p && !p->label.empty()) add("  " + p->label, 3);
            if (p && !p->mode.empty()) add("  (" + p->mode + ")", 4);
        }
        line(name);
    };
    if (ui.have_mcu) {
        std::vector<const McuPin*> order;
        for (const McuPin& m : ui.mcu.pins) order.push_back(&m);
        // (In their places: numbers in order, balls by row then column.)
        auto key = [](const std::string& pos) {
            size_t n = 0;
            while (n < pos.size() && std::isalpha(static_cast<unsigned char>(pos[n]))) ++n;
            return std::pair(pos.substr(0, n).size() * 100 + (n ? static_cast<size_t>(pos[0]) : 0), std::atoi(pos.c_str() + n));
        };
        std::ranges::stable_sort(order, [&](const McuPin* a, const McuPin* b) { return key(a->position) < key(b->position); });
        for (const McuPin* m : order) {
            const auto it = by_name.find(m->name);
            row(m->position, m->name, m, it == by_name.end() ? nullptr : it->second);
        }
        for (const IocPin& p : pins)  // (a pin the .ioc has that the pin data does not)
            if (!p.virt && !ui.mcu.find(p.name)) row("?", p.name, nullptr, &p);
    } else {
        for (const IocPin& p : pins)
            if (!p.virt) row("", p.name, nullptr, &p);
    }
    bool modes = false;
    for (const IocPin& p : pins) {
        if (!p.virt) continue;
        if (!modes) add("Modes with no pin", 3), line({}), modes = true;
        add("        " + p.signal + (p.mode.empty() ? std::string() : "  (" + p.mode + ")"), 0), line({});
    }
    if (const std::vector<std::string> ips = ui.ioc.peripherals(); !ips.empty()) {
        std::string s;
        for (const std::string& ip : ips) s += (s.empty() ? "" : " \xC2\xB7 ") + ip;
        add("Peripherals  ", 3), add(s, 0), line({});
    }
    const std::vector<IocClock> clocks = ui.ioc.clocks();
    if (!clocks.empty()) {
        add("Clocks, as CubeMX stored them", 3), line({});
        size_t w = 0;
        for (const IocClock& c : clocks) w = std::max(w, c.name.size());
        for (const IocClock& c : clocks) add("  " + c.name + std::string(w - c.name.size(), ' ') + "  " + hz_words(c.hz), 0), line({});
        for (const auto& [k, v] : ui.ioc.clock_settings()) add("  " + k + "  ", 4), add(v, 0), line({});
    }
    if (!text.empty() && text.back() == '\n') text.pop_back(), ui.lines.pop_back();
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), at, 0);
}

// The package drawn on a worker: its body, each pin in its place coloured
// by what it is assigned, its name and assignment beside it (a BGA's balls
// with their positions in them).
void IocFeature::paint() {
    IocUi& ui = *iocui_;
    if (!ui.have_mcu || !ui.pic_doc || !panels_.tab_open(ui.pic_doc)) return;
    const TabLooks lk = panels_.tab_looks();
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    const std::string font_path = lk.font->path();
    const int font_index = lk.font->index();
    const float size = lk.font->px() / std::max(1.0f, lk.density);
    const float density = std::max(1.0f, lk.density);
    const std::vector<FontFile> fallbacks = font_fallbacks();
    // (What each pin says: its name, and what it is assigned.)
    struct Pin {
        std::string name, says;
        int kind;
    };
    std::vector<Pin> pins;
    std::map<std::string, const IocPin*> by_name;
    const std::vector<IocPin> ioc_pins = ui.ioc.pins();
    for (const IocPin& p : ioc_pins) by_name[p.name] = &p;
    for (const McuPin& m : ui.mcu.pins) {
        const auto it = by_name.find(m.name);
        const IocPin* p = it == by_name.end() ? nullptr : it->second;
        Pin x;
        // (A pin's name to its first '-': PC14, not PC14-OSC32_IN.)
        x.name = m.name.substr(0, m.name.find('-'));
        x.kind = pin_kind(&m, p ? p->signal : std::string());
        if (p && !p->signal.empty()) x.says = p->label.empty() ? p->signal : p->label;
        pins.push_back(std::move(x));
    }
    const PackageLayout L = package_layout(ui.mcu);
    const std::string title = ui.ioc.part() + "  " + ui.ioc.package();
    const u64 gen = ++ui.gen;
    std::shared_ptr<IocUi> keep = iocui_;
    ++ui.busy;
    ui.threads.emplace_back([keep, pins, L, title, gen, pal, font_path, font_index, size, density, fallbacks](std::stop_token) {
        IocUi::Done r;
        r.painted = true, r.gen = gen;
        DiagramFont font;
        font.open(font_path, font_index, fallbacks);
        const float P = L.kind == PackageLayout::kGrid ? size * 2.4f : size * 1.3f;  // (one pin's pitch)
        const float fs = L.kind == PackageLayout::kGrid ? size * 0.7f : size * 0.78f;
        auto text_of = [](const Pin& p) { return p.says.empty() ? p.name : p.name + "  " + p.says; };
        float longest = 0;
        if (L.kind != PackageLayout::kGrid)
            for (const Pin& p : pins) longest = std::max(longest, font.width(text_of(p), fs, false));
        const float gap = size * 0.4f, margin = L.kind == PackageLayout::kGrid ? size : 1.5f * P + gap + longest + size;
        const float top = size * 2.4f;
        Drawing dr;
        dr.w = margin * 2 + L.w * P, dr.h = top + margin * 2 + L.h * P;
        const float ox = margin, oy = top + margin;  // (the body's top left)
        dr.text(title, 4, size * 1.4f, size, pal.of(kMdText), font, 0, true);
        auto fill_of = [&](int kind) {
            switch (kind) {
                case 1: return pal.tone(kMdAnsiGreen, 0.55f);
                case 2: return pal.tone(kMdAnsiBlue, 0.55f);
                case 3: return pal.tone(kMdAnsiMagenta, 0.5f);
                case 4: return pal.tone(kMdMuted, 0.35f);
                case 5: return pal.tone(kMdAnsiYellow, 0.4f);
                default: return pal.tone(kMdMuted, 0.08f);
            }
        };
        RasterPath body;
        body.rect(ox, oy, L.w * P, L.h * P, L.kind == PackageLayout::kGrid ? size * 0.4f : size * 0.25f);
        dr.shape(std::move(body), pal.tone(kMdMuted, 0.15f), pal.of(kMdBorder), 1.5f);
        if (L.kind != PackageLayout::kGrid) {  // (pin 1's dot)
            RasterPath dot;
            dot.ellipse(ox + P * 0.9f, oy + P * 0.9f, P * 0.25f, P * 0.25f);
            dr.shape(std::move(dot), pal.of(kMdMuted), {});
        }
        // (Labels of the top and bottom sides: drawn in a strip, a row each, and turned.)
        struct Turned {
            float cx, end;  // (its middle across, and the edge it starts from: the body's side of it)
            bool up;        // (top side: starts at its bottom; bottom side: ends at its top)
        };
        std::vector<Turned> turned;
        Drawing strip;
        // (A row a whole number of pixels high, at the scale it is painted at: rows taken apart again exactly.)
        const float scale = std::min({density, 4096 / std::max(1.0f, margin * 2 + L.w * P), 4096 / std::max(1.0f, top + margin * 2 + L.h * P)});
        const float row_h = std::max(1.0f, std::round(fs * 1.35f * scale)) / scale;
        strip.w = longest + 4;
        for (const PinPlace& pl : L.places) {
            const Pin& p = pins[pl.pin];
            const float x = ox + pl.x * P, y = oy + pl.y * P, w = pl.w * P, h = pl.h * P;
            RasterPath box;
            if (L.kind == PackageLayout::kGrid) box.ellipse(x + w / 2, y + h / 2, w / 2, h / 2);
            else box.rect(x, y, w, h, 1);
            dr.shape(std::move(box), fill_of(p.kind), pal.of(kMdBorder), 0.8f);
            if (L.kind == PackageLayout::kGrid) {
                if (pl.side == 4) dr.text(p.says.empty() ? p.name : p.says.substr(0, 6), x + w / 2, y + h / 2 + fs * 0.35f, fs, pal.of(p.kind == 0 ? kMdMuted : kMdText), font, 1);
                continue;
            }
            if (pl.side == 4) continue;  // (a pad under the body)
            const std::string t = text_of(p);
            const DiagramColour c = pal.of(p.kind == 0 || p.kind == 4 ? kMdMuted : kMdText);
            if (pl.side == 0) dr.text(t, x - gap, y + h / 2 + fs * 0.35f, fs, c, font, 2);
            else if (pl.side == 2) dr.text(t, x + w + gap, y + h / 2 + fs * 0.35f, fs, c, font, 0);
            else {
                const float sy = static_cast<float>(turned.size()) * row_h;
                strip.text(t, pl.side == 3 ? 0 : strip.w, sy + row_h * 0.72f, fs, c, font, pl.side == 3 ? 0 : 2);
                turned.push_back({x + w / 2, pl.side == 3 ? y - gap : y + h + gap, pl.side == 3});
            }
        }
        strip.h = std::max(1.0f, static_cast<float>(turned.size()) * row_h);
        RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
        diagram_paint(dr, scale, font, &img);
        std::vector<u8>& px = img.pixels();
        if (!turned.empty()) {
            RasterImage s(std::max(1, static_cast<int>(std::ceil(strip.w * scale))), std::max(1, static_cast<int>(std::ceil(strip.h * scale))));
            diagram_paint(strip, scale, font, &s);
            const std::vector<u8>& sp = s.pixels();
            const int rh = static_cast<int>(std::lround(row_h * scale)), sw = s.w();
            for (size_t i = 0; i < turned.size(); ++i) {
                const Turned& t = turned[i];
                // (Turned a quarter anticlockwise: the strip's x up the picture, its y across.)
                const int left = static_cast<int>(std::lround((t.cx - row_h / 2) * scale));
                const int bottom = t.up ? static_cast<int>(std::lround(t.end * scale)) : static_cast<int>(std::lround(t.end * scale)) + sw;
                for (int ly = 0; ly < rh; ++ly) {
                    const int sy = static_cast<int>(i) * rh + ly;
                    if (sy >= s.h()) break;
                    for (int sx = 0; sx < sw; ++sx) {
                        const int dx = left + ly, dy = bottom - sx;
                        if (dx < 0 || dy < 0 || dx >= img.w() || dy >= img.h()) continue;
                        const u8* a = &sp[(static_cast<size_t>(sy) * static_cast<size_t>(sw) + static_cast<size_t>(sx)) * 4];
                        if (!a[3]) continue;
                        u8* b = &px[(static_cast<size_t>(dy) * static_cast<size_t>(img.w()) + static_cast<size_t>(dx)) * 4];
                        const float k = 1 - a[3] / 255.f;
                        for (int c = 0; c < 4; ++c) b[c] = static_cast<u8>(std::min(255.f, a[c] + b[c] * k));
                    }
                }
            }
        }
        const float bg[3] = {pal.bg[0] * 255, pal.bg[1] * 255, pal.bg[2] * 255};
        for (size_t i = 0; i + 3 < px.size(); i += 4) {
            const float a = px[i + 3] / 255.f;
            for (int c = 0; c < 3; ++c) px[i + static_cast<size_t>(c)] = static_cast<u8>(std::min(255.f, px[i + static_cast<size_t>(c)] + bg[c] * (1 - a)));
            px[i + 3] = 255;
        }
        r.w = img.w(), r.h = img.h();
        r.rgba = std::move(px);
        std::lock_guard l(keep->mu);
        keep->done.push_back(std::move(r));
        post_wake(Wake::kIoc);
    });
}

void IocFeature::done() {
    if (!iocui_) return;
    IocUi& ui = *iocui_;
    std::vector<IocUi::Done> done;
    {
        std::lock_guard l(ui.mu);
        done.swap(ui.done);
    }
    for (IocUi::Done& r : done) {
        --ui.busy;
        if (r.painted) {
            if (r.gen != ui.gen || !ui.pic_doc || !panels_.tab_open(ui.pic_doc)) continue;
            Doc* d = docs_.find_doc(ui.pic_doc);
            ui.picture = "pins:" + std::to_string(ui.pic_doc) + ":" + std::to_string(r.gen) + "/" + d->title;
            panels_.picture_made(ui.picture, r.rgba.data(), r.w, r.h, true);
            if (d->image) {
                ImageTabs::repoint(*d->image, ui.picture);
                size_t used = 0;
                for (const IocPin& p : ui.ioc.pins()) used += !p.signal.empty();
                ImageTabs::footer(*d->image, ui.mcu.ref + (ui.mcu.package.empty() ? std::string() : " " + ui.mcu.package) + " \xC2\xB7 " + std::to_string(used) + " of " + std::to_string(ui.mcu.pins.size()) + " pins assigned",
                                  {{"+ - 0", "zoom"}, {"1", "actual size"}});
            }
            status_.redraw();
            continue;
        }
        // (A fetch of the pin data.)
        ui.fetching = false;
        if (!r.why.empty()) {
            status_.notify("Cannot fetch ST's pin data: " + r.why, 1);
            fill(-1);
            continue;
        }
        if (Doc* d = ui.doc ? docs_.find_doc(ui.doc) : nullptr; d && !ui.path.empty()) {
            (void)d;
            open(ui.path);
        }
    }
    std::erase_if(ui.threads, [&](std::jthread& t) { return ui.busy == 0 && (t.join(), true); });
}

bool IocFeature::busy() const { return iocui_ && iocui_->busy > 0; }

// The .ioc written with the change made, and shown again.
void IocFeature::save() {
    IocUi& ui = *iocui_;
    std::string why;
    if (!fs_write(ui.path, ui.ioc.write(), &why)) return status_.notify("Cannot write " + ui.path + ": " + why, 1);
    fill(-1);
    paint();
}

void IocFeature::fetch() {
    IocUi& ui = *iocui_;
    if (ui.fetching) return;
    const std::string name = ui.ioc.mcu(), dir = fetched_dir();
    if (name.empty() || dir.empty()) return;
    const char* base = std::getenv("BLIT_STM32_PINS_URL");
    const std::string url = (base && *base ? std::string(base) : std::string(kPinsUrl)) + name + ".xml";
    ui.fetching = true;
    fill(-1);
    std::shared_ptr<IocUi> keep = iocui_;
    ++ui.busy;
    ui.threads.emplace_back([keep, url, dir, name](std::stop_token) {
        IocUi::Done r;
        std::string why, out;
        (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
        const std::string to = dir + "/" + name + ".xml";
        net_log("CubeMX pin data", url);
        if (!fs_run(dir, "curl -fsSL --proto '=https,file' --max-time 120 -A blit -o " + sh_word(to + ".part") + " " + sh_word(url) + " 2>&1 && mv -f " + sh_word(to + ".part") + " " + sh_word(to), &out, 150'000)) {
            while (!out.empty() && out.back() == '\n') out.pop_back();
            r.why = url + ": " + (out.empty() ? std::string("curl failed") : out.substr(out.rfind('\n') == std::string::npos ? 0 : out.rfind('\n') + 1));
            ::remove((to + ".part").c_str());
        }
        std::lock_guard l(keep->mu);
        keep->done.push_back(std::move(r));
        post_wake(Wake::kIoc);
    });
}

// CubeMX's code generator, in script mode, on the project as it is saved.
// It rewrites the project's code outside its USER CODE blocks (Core/,
// Drivers/, the Makefile whole for that toolchain): asked first, with the
// project's tabs that are not saved (refused: saved first) and the files
// git has uncommitted under it named.
void IocFeature::generate() {
    IocUi& ui = *iocui_;
    const std::string exe = cubemx_program();
    if (exe.empty())
        return status_.notify("STM32CubeMX is not installed (not on the PATH, in ~/STM32CubeMX, /Applications/STMicroelectronics or /opt/st; BLIT_CUBEMX names it): ST's installer is at st.com/stm32cubemx", 1);
    const std::string project = parent_of(ui.path);
    std::vector<std::string> unsaved;
    for (Doc* d : docs_.open_docs())
        if (d->ed.modified() && d->ed.path.starts_with(project + "/") && std::ranges::find(unsaved, d->ed.path) == unsaved.end()) unsaved.push_back(d->ed.path);
    if (!unsaved.empty()) {
        std::string names;
        for (size_t i = 0; i < unsaved.size() && i < 3; ++i) names += (i ? ", " : "") + unsaved[i].substr(project.size() + 1);
        if (unsaved.size() > 3) names += " and " + std::to_string(unsaved.size() - 3) + " more";
        return status_.notify("Not generated: save " + names + " first (CubeMX rewrites the files under the project, and the tabs would then differ from them)", 1);
    }
    // (git's word on what is not committed, here only: a moment's look.)
    std::string changed;
    if (!is_remote(project)) {
        std::string out;
        if (fs_run(project, git_guard_sh(project) + "git status --porcelain -- . 2>/dev/null | head -50", &out, 3000)) {
            const auto n = static_cast<size_t>(std::ranges::count(out, '\n'));
            if (n) changed = std::to_string(n) + (n >= 50 ? "+" : "") + (n == 1 ? " file" : " files") + " not committed under it";
        }
    }
    auto go = [this, exe, path = ui.path, project] {
        const std::string dir = cache_dir().empty() ? std::string("/tmp") : cache_dir() + "/cubemx";
        std::string why;
        (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
        const std::string script = dir + "/generate-" + std::to_string(::getpid()) + ".txt";
        // (A path with spaces quoted, for CubeMX's script reader.)
        const std::string at = path.find(' ') != std::string::npos ? "\"" + path + "\"" : path;
        if (!fs_write(script, "config load " + at + "\nproject generate\nexit\n", &why)) return status_.notify("Cannot write CubeMX's script: " + why, 1);
        tasks_.run_command(project, sh_word(exe) + " -q " + sh_word(script), "CubeMX: generate code");
    };
    status_.choose("Generate code with CubeMX: it rewrites Core/, Drivers/ and the Makefile outside the USER CODE blocks" + (changed.empty() ? std::string() : " (" + changed + ")"),
                     {"Don't", "Generate it"}, [go](int i) {
                         if (i == 1) go();
                     });
}

bool IocFeature::key(const SDL_KeyboardEvent& k) {
    if (!iocui_ || !iocui_->doc || !panels_.tab_in_front(iocui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (!panels_.view_keys()) return false;
    IocUi& ui = *iocui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 line = docs_.front_cursor_line();
    const std::string pin = line < ui.lines.size() ? ui.lines[line] : std::string();
    const McuPin* m = ui.have_mcu && !pin.empty() ? ui.mcu.find(pin) : nullptr;
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        panels_.key_taken();
        if (pin.empty()) return true;
        if (m && m->type != "I/O" && m->type != "MonoIO") return status_.notify(pin + " is a " + (m->type == "Power" ? std::string("power") : m->type) + " pin: nothing to assign"), true;
        std::vector<std::string> items = {"GPIO_Output", "GPIO_Input", "GPIO_Analog"};
        if (m)
            for (const std::string& s : m->signals)
                if (s != "GPIO" && std::ranges::find(items, s) == items.end()) items.push_back(s);
        items.push_back("Reset_State (the pin freed)");
        const std::string now = ui.ioc.value(pin + ".Signal");
        status_.choose(pin + (now.empty() ? std::string(" (free)") : " (" + now + ")"), items, [this, pin, items](int i) {
            if (!iocui_ || i < 0 || static_cast<size_t>(i) >= items.size()) return;
            const std::string& s = items[static_cast<size_t>(i)];
            const std::string off = iocui_->ioc.assign(pin, s.starts_with("Reset_State") ? std::string() : s);
            save();
            if (!off.empty()) status_.notify(off + " is not enabled in the project: open the .ioc in CubeMX to set its mode, or CubeMX drops " + pin + " and generates no code for it", 1);
        });
        return true;
    }
    if (k.key == SDLK_L && !shift) {
        panels_.key_taken();
        if (pin.empty()) return true;
        if (ui.ioc.value(pin + ".Signal").empty()) return status_.notify(pin + " is free: assign it first (Enter)"), true;
        status_.ask("Label for " + pin + " (nothing: none)", ui.ioc.value(pin + ".GPIO_Label"), [this, pin](const std::string& typed) {
            if (!iocui_) return;
            iocui_->ioc.label(pin, typed);
            save();
        });
        return true;
    }
    if (k.key == SDLK_G && !shift) {
        panels_.key_taken();
        generate();
        return true;
    }
    if (k.key == SDLK_F && !shift) {
        panels_.key_taken();
        if (ui.have_mcu || ui.fetching) return true;
        const std::string name = ui.ioc.mcu();
        std::vector<std::string> items = {"Fetch " + name + ".xml (15 to 150 KB) from github.com/STMicroelectronics/STM32_open_pin_data (BSD-3-Clause) into ~/.local/share/blit/stm32-pins",
                                          "Not now"};
        status_.choose("ST's pin data for " + name, items, [this](int i) {
            if (i == 0 && iocui_) fetch();
        });
        return true;
    }
    return false;
}

std::string IocFeature::dump(const std::string& what) {
    if (!iocui_ || !iocui_->doc) return "no pins";
    if (what == "layout") {
        if (!iocui_->have_mcu) return "no pin data";
        const PackageLayout L = package_layout(iocui_->mcu);
        std::string out = std::to_string(L.kind) + " " + std::to_string(static_cast<int>(L.w)) + "x" + std::to_string(static_cast<int>(L.h)) + " " + std::to_string(L.places.size()) +
                          " gen " + std::to_string(iocui_->gen) + (iocui_->busy ? " busy" : "");
        return out;
    }
    if (!panels_.tab_open(iocui_->doc)) return "no pins";
    std::string out = panels_.tab_text(iocui_->doc);
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

}  // namespace blit
