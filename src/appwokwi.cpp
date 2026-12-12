// Wokwi (wokwi.hpp): "Simulate in Wokwi" runs the project's wokwi.toml in
// a terminal, its serial port shown and typed into; "Run a Wokwi
// scenario…" runs one of the project's scenarios, says whether it passed,
// and opens the logic analyser's capture as waves. F5 on a board whose
// debug preset is "wokwi" debugs the simulation (boarddebug.cpp).

#include <cstdlib>

#include "app.hpp"
#include "fsio.hpp"
#include "wokwi.hpp"

namespace blit {

bool App::wokwi_ready(std::string* root) {
    *root = fs_root();
    std::string text;
    if (root->empty() || !fs_read(*root + "/wokwi.toml", &text, 1 << 20)) {
        notify("No wokwi.toml here: run wokwi-cli init in a terminal in the project's folder (it writes wokwi.toml and diagram.json)", 1);
        return false;
    }
    if (!wokwi_toml(text).ok) {
        notify("wokwi.toml names no firmware or elf in its [wokwi] section", 1);
        return false;
    }
    if (const char* t = std::getenv("WOKWI_CLI_TOKEN"); !t || !*t) {
        notify("WOKWI_CLI_TOKEN is not set: wokwi-cli runs the simulation on Wokwi's servers with a token from its CI dashboard (wokwi.com/dashboard/ci)", 1);
        return false;
    }
    return true;
}

void App::wokwi_run() {
    std::string root;
    if (!wokwi_ready(&root)) return;
    build_command(root, wokwi_command({}), "Wokwi");
}

void App::wokwi_scenario() {
    std::string root;
    if (!wokwi_ready(&root)) return;
    auto found = std::make_shared<std::vector<std::string>>();
    std::vector<std::string> shown;
    for (const std::string& f : files_under(root, {".yaml", ".yml"}, 4, 2000)) {
        if (f.find("/build/") != std::string::npos) continue;
        std::string text;
        if (fs_read(f, &text, 1 << 20) && wokwi_is_scenario(text)) {
            found->push_back(f.substr(root.size() + 1));
            shown.push_back(found->back());
        }
    }
    if (found->empty()) return notify("No Wokwi scenario in the project: a YAML file of its name, version and steps", 1);
    find_choose_item("Run a Wokwi scenario", std::move(shown), [this, found, root](int i) {
        if (i < 0 || static_cast<size_t>(i) >= found->size()) return;
        std::string err;
        WokwiRun r;
        r.scenario = (*found)[static_cast<size_t>(i)];
        r.vcd = "build/wokwi.vcd";
        r.timeout_ms = 120000;
        const std::string vcd = root + "/" + r.vcd;
        if (!fs_mkdirs(root + "/build", &err) || !fs_write(vcd, "", &err)) return notify("Wokwi: cannot write " + vcd + ": " + err, 1);
        const u64 term = build_command(root, wokwi_command(r), "Wokwi: " + r.scenario);
        ended_then_[term] = [this, vcd, name = r.scenario](int status) {
            if (status == 0) notify("Wokwi: " + name + " passed");
            else if (status == 42) notify("Wokwi: " + name + " timed out (2 minutes of simulated time) before its steps were done", 1);
            else notify("Wokwi: " + name + " failed (exit " + std::to_string(status) + ")", 1);
            if (fs_kind(vcd) == 1) {
                std::string head;
                if (fs_read(vcd, &head, 4096) && !head.empty()) wave_open(vcd);
            }
        };
    });
}

}  // namespace blit
