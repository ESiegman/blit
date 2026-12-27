#include "zephyrproj.hpp"

#include <algorithm>
#include <cctype>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

std::string_view unquoted(std::string_view v) {
    v = trim(v);
    if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
    return v;
}

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

size_t indent_of(std::string_view line) { return std::min(line.find_first_not_of(' '), line.size()); }

bool has_word(std::string_view list, std::string_view word) {
    for (const std::string_view w : str_split(list, ' '))
        if (!w.empty() && w == word) return true;
    return false;
}

}  // namespace

bool zephyr_app(std::string_view text) {
    bool app = false;
    each_line(text, [&](std::string_view line) {
        line = trim(line);
        constexpr std::string_view kFind = "find_package";
        if (app || line.size() <= kFind.size() || str_lower(line.substr(0, kFind.size())) != kFind) return;
        line = trim(line.substr(kFind.size()));
        if (!line.starts_with('(')) return;
        line = trim(line.substr(1));
        app = line.starts_with("Zephyr") && (line.size() == 6 || line[6] == ')' || line[6] == ' ' || line[6] == '\t');
    });
    return app;
}

std::string zephyr_board_set(std::string_view text) {
    std::string board;
    each_line(text, [&](std::string_view line) {
        line = trim(line);
        if (!board.empty() || line.size() < 4 || str_lower(line.substr(0, 3)) != "set") return;
        line = trim(line.substr(3));
        if (!line.starts_with('(')) return;
        line = trim(line.substr(1, line.find(')') - 1));
        const size_t gap = line.find_first_of(" \t");
        if (gap == std::string_view::npos || line.substr(0, gap) != "BOARD") return;
        line = trim(line.substr(gap));
        line = line.starts_with('"') ? line.substr(1, line.find('"', 1) - 1) : line.substr(0, line.find_first_of(" \t"));
        if (!line.contains('$')) board = std::string(line);
    });
    return board;
}

std::map<std::string, std::string> west_config(std::string_view text) {
    std::map<std::string, std::string> out;
    std::string section;
    each_line(text, [&](std::string_view line) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') return;
        if (line[0] == '[') {
            section = std::string(trim(line.substr(1, line.find(']') - 1)));
            return;
        }
        const size_t eq = line.find_first_of("=:");
        if (eq == std::string_view::npos) return;
        out[section + "." + str_lower(trim(line.substr(0, eq)))] = std::string(trim(line.substr(eq + 1)));
    });
    return out;
}

ZephyrCache zephyr_cache(std::string_view text) {
    ZephyrCache c;
    std::string app_dir, source, compiler;
    each_line(text, [&](std::string_view line) {
        if (line.empty() || line[0] == '#' || line[0] == '/') return;
        const size_t colon = line.find(':'), eq = line.find('=');
        if (colon == std::string_view::npos || eq == std::string_view::npos || colon > eq) return;
        const std::string_view key = line.substr(0, colon), value = trim(line.substr(eq + 1));
        if (key == "BOARD") c.board = std::string(value);
        else if (key == "CACHED_BOARD" && c.board.empty()) c.board = std::string(value);
        else if (key == "ZEPHYR_BASE") c.base = std::string(value);
        else if (key == "APP_DIR") app_dir = std::string(value);
        else if (key == "APPLICATION_SOURCE_DIR") source = std::string(value);
        else if (key == "QEMU") c.qemu = !value.empty();
        else if (key == "CMAKE_PROJECT_NAME") c.sysbuild = value == "sysbuild_toplevel";
        else if (key == "CMAKE_DTS_PREPROCESSOR") c.preprocessor = std::string(value);
        else if (key == "CMAKE_C_COMPILER") compiler = std::string(value);
        else if (key == "DTS_EXTRA_CPPFLAGS")
            for (const std::string_view f : str_split(value, ';'))
                if (!f.empty()) c.dts_flags.emplace_back(f);
    });
    if (c.preprocessor.empty()) c.preprocessor = compiler;
    c.app = c.sysbuild && !app_dir.empty() ? app_dir : source;
    return c;
}

ZephyrTree zephyr_tree(std::string_view text) {
    ZephyrTree t;
    std::vector<std::string>* list = nullptr;
    size_t in = 0;  // (how far "devicetree:" is indented, and 1; 0: not in it)
    each_line(text, [&](std::string_view line) {
        const size_t indent = indent_of(line);
        line = trim(line);
        if (line.empty() || line[0] == '#') return;
        if (line.starts_with("- ")) {
            if (list) list->emplace_back(unquoted(line.substr(2)));
            return;
        }
        if (in && indent < in) in = 0;
        list = nullptr;
        if (line == "devicetree:") in = indent + 1;
        else if (in) list = line == "files:" ? &t.files : line == "user-files:" || line == "extra-user-files:" ? &t.own : line == "include-dirs:" ? &t.includes : nullptr;
    });
    return t;
}

std::string ZephyrDomains::dir() const {
    for (const auto& [name, at] : images)
        if (name == first) return at;
    return images.empty() ? std::string() : images.front().second;
}

ZephyrDomains zephyr_domains(std::string_view text) {
    ZephyrDomains d;
    std::vector<std::string> order;
    std::string section;
    each_line(text, [&](std::string_view line) {
        if (trim(line).empty() || trim(line)[0] == '#') return;
        const bool top = line[0] != ' ' && line[0] != '-';
        std::string_view l = trim(line);
        if (top) {
            const size_t colon = l.find(':');
            section = std::string(l.substr(0, colon));
            if (section == "default" && colon != std::string_view::npos) d.first = std::string(unquoted(l.substr(colon + 1)));
            return;
        }
        if (l.starts_with("- ")) l = trim(l.substr(2));
        if (section == "flash_order") {
            order.emplace_back(unquoted(l));
        } else if (section == "domains") {
            if (l.starts_with("name:")) d.images.emplace_back(std::string(unquoted(l.substr(5))), std::string());
            else if (l.starts_with("build_dir:") && !d.images.empty()) d.images.back().second = std::string(unquoted(l.substr(10)));
        }
    });
    std::ranges::stable_sort(d.images, {}, [&](const auto& i) { return std::ranges::find(order, i.first) - order.begin(); });
    return d;
}

std::string ZephyrRunners::arg(std::string_view runner, std::string_view name) const {
    const auto it = args.find(std::string(runner));
    if (it == args.end()) return {};
    for (size_t i = 0; i < it->second.size(); ++i) {
        const std::string_view a = it->second[i];
        if (!a.starts_with(name)) continue;
        if (a.size() > name.size() && a[name.size()] == '=') return std::string(a.substr(name.size() + 1));
        if (a.size() == name.size() && i + 1 < it->second.size()) return it->second[i + 1];
    }
    return {};
}

// (The file is CMake's own writing of it, cmake/flash/CMakeLists.txt: its
// lists one item a line, its values on the key's line.)
ZephyrRunners zephyr_runners(std::string_view yaml) {
    ZephyrRunners r;
    std::string section, runner;
    each_line(yaml, [&](std::string_view line) {
        std::string_view l = trim(line);
        if (l.empty() || l[0] == '#') return;
        const size_t in = indent_of(line);
        const bool item = l.starts_with("- ");
        if (in == 0 && !item) {
            const size_t colon = l.find(':');
            if (colon == std::string_view::npos) return;
            section = std::string(l.substr(0, colon));
            const std::string value(unquoted(l.substr(colon + 1)));
            if (section == "flash-runner") r.flash = value;
            else if (section == "debug-runner") r.debug = value;
            else if (section == "sim-runner") r.simulate = value;
            return;
        }
        if (item) l = trim(l.substr(2));
        if (section == "runners") {
            r.all.emplace_back(unquoted(l));
        } else if (section == "config") {
            if (const size_t colon = l.find(':'); colon != std::string_view::npos && !item) r.config[std::string(l.substr(0, colon))] = std::string(unquoted(l.substr(colon + 1)));
        } else if (section == "args") {
            if (item) {
                if (!runner.empty()) r.args[runner].emplace_back(unquoted(l));
            } else if (l.ends_with(':')) {
                runner = std::string(l.substr(0, l.size() - 1));
                r.args[runner];
            }
        }
    });
    return r;
}

const std::vector<ZephyrRunner>& zephyr_runners_known() {
    using R = ZephyrRunner;
    static const std::vector<ZephyrRunner> k = {
        {"jlink", "jlink", R::kDevId, "", true, "monitor reset"},
        {"pyocd", "cmsis-dap stlink jlink", R::kDevId, "", true, "monitor reset halt"},
        {"probe-rs", "cmsis-dap stlink jlink esp-usb-jtag", R::kUsbSerial, "", true, "monitor reset halt"},
        {"linkserver", "cmsis-dap", R::kDevId, "", true, "monitor reset"},
        // (OpenOCD's probe is its configuration's, the board's own file: any of these.)
        {"openocd", "cmsis-dap stlink jlink ftdi esp-usb-jtag", R::kSerial, "", true, "monitor reset halt"},
        {"stlink_gdbserver", "stlink", R::kDevId, "", true, "monitor reset"},
        {"stm32cubeprogrammer", "stlink", R::kDevId, "", false, ""},
        {"nrfutil", "jlink", R::kDevId, "", false, ""},
        {"nrfjprog", "jlink", R::kDevId, "", false, ""},
        {"silabs_commander", "jlink", R::kDevId, "", false, ""},
        {"blackmagicprobe", "blackmagic", R::kPort, "--gdb-serial", false, ""},
        {"esp32", "esp-usb-jtag esp-usb-bridge", R::kPort, "--esp-device", false, ""},
        {"bossac", "", R::kPort, "--bossac-port", false, ""},
        // (In v4.4 too, runners/rfp.py, teensy.py, wlink.py and minichlink.py: Renesas's, PJRC's and WCH's programs.)
        {"rfp", "", R::kPort, "--port", false, ""},
        {"teensy", "halfkay", R::kNone, "", false, ""},
        {"wlink", "wch-link", R::kNone, "", false, ""},
        {"minichlink", "wch-link", R::kNone, "", false, ""},
        {"uf2", "rp-boot", R::kNone, "", false, ""},
        {"dfu-util", "dfu", R::kNone, "", false, ""},
        {"hifive1", "jlink", R::kNone, "", false, ""},
        // (Not west's: a QEMU board's debugger is the build's own target, debugserver_qemu.)
        {"qemu", "", R::kNone, "", true, ""},
    };
    return k;
}

const ZephyrRunner* zephyr_runner(std::string_view name) {
    for (const ZephyrRunner& r : zephyr_runners_known())
        if (r.name == name) return &r;
    return nullptr;
}

std::string zephyr_runner_for(const Board& b, bool debug) {
    const std::string& named = debug ? b.west.debug : b.west.flash;
    if (!named.empty()) return named;
    const std::string& usual = debug ? b.west.usual_debug : b.west.usual_flash;
    auto fits = [&](const std::string& name) {
        const ZephyrRunner* r = zephyr_runner(name);
        // (One blit does not know is still the board's own to flash with.)
        if (!r) return !debug && b.probe_kind.empty();
        if (debug && !r->server) return false;
        return b.probe_kind.empty() || has_word(r->probes, b.probe_kind);
    };
    if (!usual.empty() && fits(usual)) return usual;
    if (!b.probe_kind.empty() || debug)
        for (const std::string& r : b.west.runners)
            if (fits(r)) return r;
    if (!debug) return usual;
    // (None drives the probe there is: any that serves gdb, which then says so itself.)
    if (!b.probe_kind.empty())
        for (const std::string& r : b.west.runners)
            if (const ZephyrRunner* k = zephyr_runner(r); k && k->server) return r;
    return {};
}

std::string zephyr_probe_words(std::string_view runner, const Board& b) {
    const ZephyrRunner* r = zephyr_runner(runner);
    if (!r) return {};
    switch (r->id) {
        case ZephyrRunner::kDevId: return b.probe.empty() ? std::string() : "--dev-id " + sh_word(b.probe);
        case ZephyrRunner::kSerial: return b.probe.empty() ? std::string() : "--serial " + sh_word(b.probe);
        case ZephyrRunner::kUsbSerial: {
            const std::string probe = probe_rs_probe(b);
            return probe.empty() ? probe : "--dev-id " + sh_word(probe);
        }
        case ZephyrRunner::kPort: {
            const std::string& port = runner == "blackmagicprobe" ? b.probe_gdb : b.port;
            return port.empty() ? std::string() : std::string(r->option) + " " + sh_word(port);
        }
        case ZephyrRunner::kNone: break;
    }
    return {};
}

std::string zephyr_chip(const ZephyrRunners& r, std::string_view board) {
    for (const auto& [runner, name] : {std::pair<std::string_view, std::string_view>{"probe-rs", "--chip"}, {"jlink", "--device"}, {"pyocd", "--target"}})
        if (std::string v = r.arg(runner, name); !v.empty()) return v;
    // "BOARD[@REVISION]/SOC[/CLUSTER][/VARIANT]".
    const std::vector<std::string_view> parts = str_split(board, '/');
    return parts.size() > 1 ? std::string(parts[1]) : std::string();
}

}  // namespace blit
