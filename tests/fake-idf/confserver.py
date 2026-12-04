"""A stand-in for ESP-IDF's `idf.py confserver` (esp-idf-kconfig's
kconfserver, protocol 3): CMake's words first, then build/config/
kconfig_menus.json written and one JSON line with every value,
visibility, range and default; then one reply per request on stdin with
what it changed. LOG_TAG is shown only while LOG_COLORS is on; the
console's choice has one option on; save writes sdkconfig."""

import json
import os
import shutil
import sys

here = os.path.dirname(os.path.abspath(__file__))
print("Executing action: confserver")
print("-- Configuring done")
sys.stdout.flush()
os.makedirs("build/config", exist_ok=True)
shutil.copy(os.path.join(here, "kconfig_menus.json"), "build/config/kconfig_menus.json")

DEFAULTS = {
    "ESP_CONSOLE_UART_BAUDRATE": 115200,
    "ESP_CONSOLE_UART_DEFAULT": True,
    "ESP_CONSOLE_USB_CDC": False,
    "LOG_COLORS": False,
    "LOG_TAG": "app",
    "LOG_ADDR": 4096,
}
values = dict(DEFAULTS)
for line in open("sdkconfig") if os.path.exists("sdkconfig") else []:
    if line.startswith("CONFIG_") and "=" in line:
        k, v = line[7:].rstrip("\n").split("=", 1)
        if k in DEFAULTS:
            d = DEFAULTS[k]
            values[k] = (v == "y") if isinstance(d, bool) else int(v, 0) if isinstance(d, int) else v.strip('"')
RANGES = {"ESP_CONSOLE_UART_BAUDRATE": [1200, 4000000]}
MENUS = ["component-config-esp-system-settings", "ESP_CONSOLE_UART"]


def visible():
    v = {k: True for k in values}
    v.update({m: True for m in MENUS})
    v["LOG_TAG"] = values["LOG_COLORS"]
    return v


def defaults():
    return {k: values[k] == DEFAULTS[k] for k in values}


def changed(before, after):
    return {k: after[k] for k in after if before.get(k) != after[k]}


print("Server running, waiting for requests on stdin...", file=sys.stderr)
print(json.dumps({"version": 3, "values": values, "ranges": RANGES, "visible": visible(), "defaults": defaults()}))
sys.stdout.flush()
for line in sys.stdin:
    req = json.loads(line)
    errors = []
    v0, vis0, d0 = dict(values), visible(), defaults()
    for k, v in (req.get("set") or {}).items():
        if k not in values:
            errors.append("The following config symbol(s) were not found: %s" % k)
        elif k in RANGES and not RANGES[k][0] <= v <= RANGES[k][1]:
            errors.append("%s is out of range" % k)
        elif k in ("ESP_CONSOLE_UART_DEFAULT", "ESP_CONSOLE_USB_CDC"):
            if v:
                values["ESP_CONSOLE_UART_DEFAULT"] = k == "ESP_CONSOLE_UART_DEFAULT"
                values["ESP_CONSOLE_USB_CDC"] = k == "ESP_CONSOLE_USB_CDC"
        else:
            values[k] = v
    for k in req.get("reset") or []:
        if k in DEFAULTS:
            values[k] = DEFAULTS[k]
    if "save" in req:
        keep = [l for l in open("sdkconfig")] if os.path.exists("sdkconfig") else []
        keep = [l for l in keep if not (l.startswith("CONFIG_") and l[7:].split("=")[0] in values)]
        with open("sdkconfig", "w") as f:
            f.writelines(keep)
            for k, v in values.items():
                f.write("CONFIG_%s=%s\n" % (k, ("y" if v else "n") if isinstance(v, bool) else hex(v) if k == "LOG_ADDR" else json.dumps(v) if isinstance(v, str) else v))
    out = {"version": 3, "values": changed(v0, values), "visible": changed(vis0, visible()), "defaults": changed(d0, defaults())}
    if errors:
        out["error"] = errors
    print(json.dumps(out))
    sys.stdout.flush()
