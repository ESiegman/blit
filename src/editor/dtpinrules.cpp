// How each pin controller writes a pin in a devicetree (dtpins.hpp), as
// data, and the reading of its JSON, a project's .blit/pins.json too. In an
// expression c0, c1... are the cells of one pin (or of one GPIO), `bank`
// the number or the letter a GPIO controller's label ends with (gpio2: 2,
// gpioc: 2), and any other name one of "with", or a property of the pins'
// node or of the controller's.
#include <algorithm>
#include <cstdio>

#include "dtpins.hpp"
#include "json.hpp"

namespace blit {

namespace {

// The macros these undo are in Zephyr's include/zephyr/dt-bindings/pinctrl
// and the Linux kernel's include/dt-bindings/pinctrl and arch/*/boot/dts.
constexpr const char* kBuiltIn = R"json({
"pins": [
  { "name": "STM32F1 (Zephyr)", "controller": ["st,stm32f1-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0[9:6] * 16 + c0[5:2]", "gpio": "c0[1:0] == 1 || c0[1:0] == 3", "analog": "c0[1:0] == 2" } ],
    "named": "P{letter n / 16}{n % 16}",
    "gpio": [ { "controller": ["st,stm32-gpio"], "pin": "bank * 16 + c0" } ] },
  { "name": "STM32 (Zephyr)", "controller": ["st,stm32-pinctrl", "st,stm32h5-pinctrl", "st,stm32n6-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0[13:9] * 16 + c0[8:5]", "gpio": "c0[4:0] == 0x11", "analog": "c0[4:0] == 0x10", "af": "c0[4:0]" } ],
    "named": "P{letter n / 16}{n % 16}",
    "gpio": [ { "controller": ["st,stm32-gpio"], "pin": "bank * 16 + c0" } ] },
  { "name": "STM32 (Linux)", "controller": ["st,stm32*-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0 >> 8", "gpio": "c0[7:0] == 0", "analog": "c0[7:0] == 0x11", "af": "c0[7:0] - 1" } ],
    "named": "P{letter n / 16}{n % 16}" },
  { "name": "nRF (Zephyr)", "controller": ["nordic,nrf-pinctrl"],
    "read": [ { "property": "psels", "pin": "c0[8:0]", "none": "c0[8:0] == 0x1ff" } ],
    "named": "P{n / 32}.{n % 32 / 10}{n % 32 % 10}",
    "gpio": [ { "controller": ["nordic,nrf-gpio"], "pin": "port * 32 + c0" } ] },
  { "name": "ESP32 (Zephyr)", "controller": ["espressif,esp32*-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0[5:0]" } ],
    "named": "GPIO{n}",
    "gpio": [ { "controller": ["espressif,esp32-gpio"], "pin": "bank * 32 + c0" } ] },
  { "name": "RP2 (Zephyr)", "controller": ["raspberrypi,pico-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0[10:5]", "gpio": "c0[3:0] == 5" } ],
    "named": "GPIO{n}",
    "gpio": [ { "controller": ["raspberrypi,pico-gpio-port"], "pin": "reg * 32 + c0" } ] },
  { "name": "RA (Zephyr)", "controller": ["renesas,ra-pinctrl-pfs", "renesas,ra0-pinctrl-pfs"],
    "read": [ { "property": "psels", "pin": "c0[3:0] * 100 + c0[7:4]" } ],
    "named": "P{n / 100}{n / 10 % 10}{n % 10}",
    "gpio": [ { "controller": ["renesas,ra-gpio-ioport"], "pin": "port * 100 + c0" } ] },
  { "name": "EFM32 (Zephyr)", "controller": ["silabs,gecko-pinctrl"],
    "read": [ { "property": "psels", "pin": "c0[15:8] * 16 + c0[7:0]", "none": "c0[7:0] > 15" } ],
    "named": "P{letter n / 16}{n % 16}",
    "gpio": [ { "controller": ["silabs,gecko-gpio-port"], "pin": "bank * 16 + c0" } ] },
  { "name": "i.MX RT (Zephyr)", "controller": ["nxp,mcux-rt*-pinctrl", "nxp,imx*-pinctrl"],
    "read": [ { "property": "pinmux", "refs": true, "pin": "c0" } ],
    "said": ["IOMUXC_AON_", "IOMUXC_LPSR_", "IOMUXC_SNVS_", "IOMUXC1_", "IOMUXC_"],
    "gpio": [ { "controller": ["nxp,imx-gpio", "nxp,imx-rgpio"], "through": "pinmux" } ] },
  { "name": "CC13xx, CC26xx, CC23x0 (Zephyr)", "controller": ["ti,cc13xx-cc26xx-pinctrl", "ti,cc23x0-pinctrl"],
    "read": [ { "property": "pinmux", "cells": "2", "pin": "c0" } ],
    "named": "DIO{n}",
    "gpio": [ { "controller": ["ti,cc13xx-cc26xx-gpio", "ti,cc23x0-gpio"], "pin": "c0" } ] },
  { "name": "SiFive (Zephyr)", "controller": ["sifive,pinctrl"],
    "read": [ { "property": "pinmux", "cells": "2", "pin": "c0" } ],
    "named": "GPIO{n}",
    "gpio": [ { "controller": ["sifive,gpio0"], "pin": "c0" } ] },

  { "name": "i.MX (Linux)", "controller": ["fsl,imx*-iomuxc*", "fsl,vf610-iomuxc"],
    "read": [ { "property": "fsl,pins", "cells": "6", "pin": "c0 == 0xffffffff ? c1 / 4 : c0 / 4" } ],
    "said": ["_IOMUXC_", "_PAD_"] },
  { "name": "Rockchip", "controller": ["rockchip,*-pinctrl"],
    "read": [ { "property": "rockchip,pins", "cells": "4", "pin": "c0 * 32 + c1", "gpio": "c2 == 0" } ],
    "named": "GPIO{n / 32}_{letter n % 32 / 8}{n % 8}",
    "gpio": [ { "controller": ["rockchip,gpio-bank"], "pin": "bank * 32 + c0" } ] },
  { "name": "Broadcom BCM2835 and later", "controller": ["brcm,bcm2835-gpio", "brcm,bcm2711-gpio", "brcm,bcm7211-gpio"],
    "with": { "f": "brcm,function" },
    "read": [ { "property": "brcm,pins", "pin": "c0", "gpio": "f < 2" } ],
    "named": "GPIO{n}" },
  { "name": "MediaTek", "controller": ["mediatek,mt*-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0 >> 8", "gpio": "c0[7:0] == 0" } ],
    "named": "GPIO{n}" },
  { "name": "Registers of a pad each", "controller": ["pinctrl-single", "ti,*-padconf", "pinconf-single"],
    "with": { "more": "#pinctrl-cells", "width": "pinctrl-single,register-width" },
    "read": [ { "property": "pinctrl-single,pins", "cells": "1 + more", "pin": "c0 / (width / 8)", "gpio": "more == 2 ? c2 == 7 : c1[3:0] == 7" } ],
    "said": ["_PIN_", "_PADCONF_"] },
  { "name": "SAMA5D2 and later", "controller": ["atmel,sama5d2-pinctrl", "microchip,sama7g5-pinctrl"],
    "read": [ { "property": "pinmux", "pin": "c0[15:0]", "gpio": "c0[19:16] == 0" } ],
    "named": "P{letter n / 32}{n % 32}",
    "gpio": [ { "controller": ["atmel,sama5d2-pinctrl", "microchip,sama7g5-pinctrl"], "pin": "c0" } ] },
  { "name": "AT91", "controller": ["atmel,at91*-pinctrl", "atmel,sama5d3-pinctrl"],
    "read": [ { "property": "atmel,pins", "cells": "4", "pin": "c0 * 32 + c1", "gpio": "c2 == 0" } ],
    "named": "P{letter n / 32}{n % 32}",
    "gpio": [ { "controller": ["atmel,at91*-gpio"], "pin": "bank * 32 + c0" } ] },
  { "name": "Allwinner", "controller": ["allwinner,*-pinctrl"],
    "named": "P{letter n / 32}{n % 32}",
    "gpio": [ { "controller": ["allwinner,*-r-pinctrl"], "pin": "(c0 + 11) * 32 + c1" }, { "controller": ["allwinner,*-pinctrl"], "pin": "c0 * 32 + c1" } ] },
  { "name": "Qualcomm", "controller": ["qcom,*-pinctrl", "qcom,*-tlmm"],
    "named": "GPIO{n}" }
] })json";

struct RuleReader {
    std::string where, why;
    bool ok() const { return why.empty(); }
    void fail(const std::string& w) {
        if (why.empty()) why = where + ": " + w;
    }
    ChipExpr expr(json::Value v, const char* key, bool needed) {
        ChipExpr e;
        const json::Value at = v[key];
        // (A number says itself.)
        const std::string text = at.is_number() ? std::to_string(at.integer()) : std::string(at.str());
        if (text.empty()) {
            if (needed) fail(std::string("\"") + key + "\" is missing");
            return e;
        }
        if (std::string w; !e.parse(text, &w)) fail(std::string("\"") + key + "\": " + w);
        return e;
    }
    std::vector<std::string> list(json::Value v) {
        std::vector<std::string> out;
        for (const json::Value x : v)
            if (!x.str().empty()) out.emplace_back(x.str());
        return out;
    }
    DtPinRule rule(json::Value v) {
        DtPinRule r;
        r.name = std::string(v["name"].str());
        r.controllers = list(v["controller"]);
        if (r.controllers.empty()) fail("\"controller\" is missing: the pin controller's compatible");
        for (const json::Value x : v["with"]) r.with.emplace_back(x.key(), x.str());
        for (const json::Value x : v["read"]) {
            DtPinRule::Read d;
            d.property = std::string(x["property"].str());
            if (d.property.empty()) fail("a \"read\" has no \"property\"");
            d.pin = expr(x, "pin", true);
            d.cells = expr(x, "cells", false), d.none = expr(x, "none", false), d.gpio = expr(x, "gpio", false);
            d.analog = expr(x, "analog", false), d.function = expr(x, "af", false);
            d.refs = x["refs"].boolean();
            r.reads.push_back(std::move(d));
        }
        if (std::string w; !r.named.parse(v["named"].str(), &w)) fail("\"named\": " + w);
        r.said = list(v["said"]);
        for (const json::Value x : v["gpio"]) {
            DtPinRule::Gpio g;
            g.controllers = list(x["controller"]);
            g.through = std::string(x["through"].str());
            g.pin = expr(x, "pin", g.through.empty());
            if (g.controllers.empty()) fail("a \"gpio\" has no \"controller\"");
            r.gpios.push_back(std::move(g));
        }
        return r;
    }
};

}  // namespace

bool DtPinName::parse(std::string_view text, std::string* why) {
    parts.clear();
    while (!text.empty()) {
        const size_t open = std::min(text.find('{'), text.size());
        Part p;
        p.text = std::string(text.substr(0, open));
        text.remove_prefix(open);
        if (!text.empty()) {
            const size_t end = text.find('}');
            if (end == std::string_view::npos) return *why = "'}' is missing", false;
            std::string_view e = text.substr(1, end - 1);
            if (e.starts_with("letter ")) p.letter = true, e.remove_prefix(7);
            if (!p.value.parse(e, why)) return false;
            text.remove_prefix(end + 1);
        }
        parts.push_back(std::move(p));
    }
    return true;
}

bool dt_pin_rules_read(const std::string& text, std::vector<DtPinRule>* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(text)) return *why = "not JSON: " + doc.error_where(), false;
    std::vector<DtPinRule> got;
    for (const json::Value v : doc.root()["pins"]) {
        const std::string name(v["name"].str());
        RuleReader r{name.empty() ? "pins " + std::to_string(got.size() + 1) : "\"" + name + "\"", {}};
        DtPinRule rule = r.rule(v);
        if (!r.ok()) return *why = r.why, false;
        got.push_back(std::move(rule));
    }
    out->insert(out->end(), std::make_move_iterator(got.begin()), std::make_move_iterator(got.end()));
    return true;
}

const std::vector<DtPinRule>& dt_pin_rules() {
    static const std::vector<DtPinRule> rules = [] {
        std::vector<DtPinRule> r;
        std::string why;
        if (!dt_pin_rules_read(kBuiltIn, &r, &why)) std::fprintf(stderr, "blit: its pin controllers' descriptions: %s\n", why.c_str());
        return r;
    }();
    return rules;
}

}  // namespace blit
