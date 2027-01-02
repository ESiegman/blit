#include "projectfiles.hpp"

#include <algorithm>
#include <lua.hpp>
#include <memory>

#include "accepted.hpp"
#include "archrules.hpp"
#include "artifactsync.hpp"
#include "build.hpp"
#include "bustiming.hpp"
#include "chipdesc.hpp"
#include "clockcalc.hpp"
#include "cosim.hpp"
#include "custominsn.hpp"
#include "dtpins.hpp"
#include "embcheck.hpp"
#include "fsio.hpp"
#include "hostlogic.hpp"
#include "instrument.hpp"
#include "irqlatency.hpp"
#include "itraceunit.hpp"
#include "json.hpp"
#include "packet.hpp"
#include "pinouts.hpp"
#include "powerlife.hpp"
#include "refactorsteps.hpp"
#include "regspace.hpp"
#include "remote.hpp"
#include "resetcause.hpp"
#include "simboard.hpp"
#include "simcompare.hpp"
#include "supplyrails.hpp"
#include "svconfig.hpp"
#include "trigseq.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 4u << 20;

// ---------------------------------------------------------------- whether each can be read

std::string not_json(const std::string& text, json::Doc* doc) { return doc->parse(text) ? std::string() : "not JSON (at " + doc->error_where() + ")"; }

std::string json_object(const std::string&, const std::string& text) {
    json::Doc d;
    const std::string why = not_json(text, &d);
    return !why.empty() || d.root().is_object() ? why : "not a JSON object";
}

// (A reader that answers whether, and why not.)
template <auto Read, class Out>
std::string wrong_by(const std::string&, const std::string& text) {
    Out out;
    std::string why;
    return Read(text, &out, &why) ? std::string() : why.empty() ? "it cannot be read" : why;
}
// (A table with no rail in it yet, as blit makes it, is not broken.)
std::string wrong_rails(const std::string&, const std::string& text) {
    RailTable out;
    std::string why;
    return rails_read(text, &out, &why) || !why.starts_with("line ") ? std::string() : why;
}
// (One that leaves out what is wrong, and says it in a list.)
template <auto Read>
std::string wrong_listed(const std::string&, const std::string& text) {
    std::vector<std::string> errors;
    (void)Read(text, &errors);
    return errors.empty() ? std::string() : errors.front();
}
template <const auto& Kind, class All>
std::string wrong_named(const std::string&, const std::string& text) {
    All all;
    std::string why;
    return named_parse(Kind, text, &all, &why) ? std::string() : why;
}

std::string wrong_run(const std::string& root, const std::string&) {
    std::string why;
    (void)read_run_configs(root, &why);
    return why;
}
std::string wrong_tasks(const std::string& root, const std::string&) {
    std::string why;
    (void)read_tasks(root, &why);
    return why;
}

// (Only parsed: nothing of it is run.)
std::string wrong_lua(const std::string&, const std::string& text) {
    const std::unique_ptr<lua_State, decltype(&lua_close)> L(luaL_newstate(), lua_close);
    if (!L || luaL_loadbufferx(L.get(), text.data(), text.size(), "=line", "t") == LUA_OK) return {};
    // ("line:12: '=' expected near 'x'")
    const char* const said = lua_tostring(L.get(), -1);
    const std::string why = said ? said : "it is not Lua";
    const size_t n = why.find_first_not_of("0123456789", 5);
    return why.starts_with("line:") && n != std::string::npos && n > 5 && why[n] == ':' ? "line " + why.substr(5, n - 5) + why.substr(n) : why;
}

std::string wrong_chip(const std::string&, const std::string& text) {
    std::string why;
    json::Doc d;
    if (why = not_json(text, &d); !why.empty()) return why;
    std::vector<ChipRule> rules;
    std::vector<ResetRule> resets;
    if (!chip_rules_read(text, &rules, &why) || !reset_rules_read(text, &resets, &why)) return why.empty() ? "it cannot be read" : why;
    (void)it_units(text, {}, &why);
    return why;
}

std::string wrong_serial(const std::string&, const std::string& text) {
    std::string why;
    json::Doc d;
    if (why = not_json(text, &d); !why.empty()) return why;
    for (const json::Value v : d.root()["decoders"]) {
        FrameSpec spec;
        if (!frame_spec_read(v, std::string(v.key()), &spec, &why)) return why;
    }
    for (const json::Value v : d.root()["macros"])
        if (v["send"].str().empty()) return "a macro without the bytes it sends (\"send\")";
    return {};
}

std::string wrong_insns(const std::string&, const std::string& text) {
    InsnBook book;
    (void)book.read(text);
    for (const InsnFault& f : book.faults())
        if (f.error) return (f.line ? "line " + std::to_string(f.line) + ": " : std::string()) + f.says;
    return {};
}

std::string wrong_sync(const std::string&, const std::string& text) { return sync_rules(text).problem; }

template <AcceptedForm Form>
std::string wrong_accepted(const std::string&, const std::string& text) {
    const AcceptedText t = accepted_read(text, Form);
    if (t.newer) return "a later blit wrote it: this one reads what it can, and does not write to it";
    return t.wrong.empty() ? std::string() : "line " + std::to_string(t.wrong.front().first) + ": " + t.wrong.front().second;
}

std::string wrong_layers(const std::string&, const std::string& text) {
    ArchRules rules;
    std::vector<ArchMistake> wrong;
    if (!arch_rules_read(text, &rules, &wrong)) return "it has no [[layer]] and no [[forbid]]";
    return wrong.empty() ? std::string() : (wrong.front().line ? "line " + std::to_string(wrong.front().line) + ": " : std::string()) + wrong.front().why;
}

std::string wrong_pipeline(const std::string&, const std::string& text) {
    // (The signals are the dump's to know: here, the words of each line.)
    u32 line = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        std::string_view l = std::string_view(text).substr(at, end - at);
        ++line, at = end + 1;
        l = l.substr(0, l.find('#'));
        std::vector<std::string_view> words;
        for (size_t i = 0; i < l.size();) {
            const size_t from = l.find_first_not_of(" \t\r", i);
            if (from == std::string_view::npos) break;
            const size_t to = std::min(l.find_first_of(" \t\r", from), l.size());
            words.push_back(l.substr(from, to - from)), i = to;
        }
        if (words.empty() || (words[0] == "stage" && words.size() >= 3) || (words[0] == "clock" && words.size() >= 2)) continue;
        return "line " + std::to_string(line) + ": a line is \"stage NAME VALID ID\" or \"clock PATH\"";
    }
    return {};
}

std::string wrong_instrument(const std::string&, const std::string& text) {
    std::vector<InstrumentDesc> all;
    std::string why;
    return instrument_read(text, "", &all, &why) ? std::string() : why;
}
std::string wrong_trigger(const std::string&, const std::string& text) {
    TrigSequence s;
    std::string why;
    return trig_read(text, &s, &why) ? std::string() : why;
}
std::string wrong_refactor(const std::string&, const std::string& text) {
    RefactorLongPlan p;
    if (!refactor_read(text, &p)) return "it has no [[step]]";
    return p.mistakes.empty() ? std::string() : "line " + std::to_string(p.mistakes.front().line) + ": " + p.mistakes.front().why;
}

// ---------------------------------------------------------------- what a new one has

std::string first_sim() {
    SimConfigs c;
    SimConfig s;
    s.name = "verilator", s.tool = "verilator", s.top = "tb", s.files = {"rtl/top.sv", "tb/tb.sv"}, s.options = {"--timing", "-Wno-fatal"};
    c.configs.push_back(std::move(s));
    c.active = "verilator";
    return sim_configs_text(c);
}

std::string first_cosim() {
    Cosims c;
    Cosim s;
    s.name = "timer", s.design.tool = "verilator", s.design.top = "timer_cosim", s.design.files = {"rtl/timer.sv", "cosim/timer_cosim.sv"};
    s.sources = {"fw/main.c", "fw/timer.c"}, s.incdirs = {"fw"};
    s.registers.push_back({0x40000000, 0x1000});
    c.configs.push_back(std::move(s));
    c.active = "timer";
    return cosims_text(c);
}

std::string first_hostlogic() {
    HostLogics c;
    HostLogic s;
    s.name = "app", s.sources = {"src/app.c"}, s.headers = {"src/board.h"}, s.incdirs = {"src"};
    c.configs.push_back(std::move(s));
    c.active = "app";
    return hostlogics_text(c);
}

template <const char* const& Text>
std::string first_of() { return Text; }

std::string first_run() {
    return R"({
  "configurations": [
    {
      "name": "app",
      "program": "build/app",
      "args": [],
      "cwd": "."
    }
  ]
}
)";
}
std::string first_tasks() {
    return R"({
  "tasks": [
    { "label": "Docs", "command": "make docs", "cwd": "." }
  ]
}
)";
}
std::string first_init() {
    return "-- This project's settings and commands, for everyone who works on it (run once you trust the folder).\n"
           "-- blit.opt.editor.tab_width = 4\n";
}
std::string first_local() {
    return "-- This project's settings for you alone (kept out of git: .blit/.gitignore). Read after .blit/init.lua, over it.\n"
           "-- blit.opt.editor.tab_width = 4\n";
}
std::string first_env() {
    return "# The project's environment: shell lines, read by sh before the builds, terminals and language servers\n"
           "# of this folder start (once you trust it).\n"
           "# module load gcc\n"
           "# export LICENSE_SERVER=27000@localhost\n";
}
std::string first_defines() {
    return "{\n  \"sets\": {\n    \"release\": [\"-DNDEBUG\"],\n    \"feature-x\": [\"-DFEATURE_X=1\", \"-DLOG_LEVEL=2\"]\n  }\n}\n";
}
std::string first_examples() {
    return "{\n  \"src/stats.py:mean\": \"mean([1, 2, 3])\"\n}\n";
}
std::string first_layers() {
    return "# What the project's parts may include of each other: the page of it is \"Show the architecture's rules\".\n\n"
           "[[layer]]\nname = \"app\"\nfiles = [\"src/app/**\"]\nuses = [\"base\"]\n\n"
           "[[layer]]\nname = \"base\"\nfiles = [\"src/base/**\"]\nuses = []\n";
}
std::string first_pipeline() {
    return "# The pipeline's stages for \"Show the pipeline diagram from the waves\", in order:\n"
           "# stage NAME VALID ID   (ID: the PC, or a tag, the stage holds)\n"
           "# clock PATH\n";
}
std::string first_accepted() { return accepted_begun(); }

std::string first_registers() { return reg_config_text({}); }
std::string first_compare() { return compare_config_text({}); }
std::string first_insns() { return insn_first_text(0); }
std::string first_interrupts() { return irq_spec_guess(nullptr, {}); }

std::string first_chip() {
    return R"({
  "resets": [
    {
      "name": "My SoC",
      "registers": ["SYS.RSTINFO@0xF0001000"],
      "flags": [
        { "field": "WDT", "bits": "2", "cause": "the watchdog ran out", "implies": ["PIN"] },
        { "field": "PIN", "bits": "0", "cause": "the reset pin was pulled low" }
      ],
      "none": "nothing is recorded: it was cleared since"
    }
  ]
}
)";
}
std::string first_serial() {
    return R"({
  "decoders": {
    "telemetry": {
      "start": "AA 55",
      "fields": [
        { "name": "id", "type": "u8" },
        { "name": "temp", "type": "i16le", "scale": 0.1 }
      ],
      "crc": { "type": "crc16-ccitt", "endian": "big" }
    }
  },
  "macros": [
    { "name": "status", "send": "AT+STATUS?\r\n" }
  ]
}
)";
}
std::string first_pins() {
    return R"({
  "pins": [
    {
      "name": "My SoC",
      "controller": ["acme,soc-pinctrl"],
      "read": [ { "property": "pinmux", "pin": "c0[15:8]", "gpio": "c0[3:0] == 0" } ],
      "named": "P{letter n / 16}{n % 16}",
      "gpio": [ { "controller": ["acme,soc-gpio"], "pin": "bank * 16 + c0" } ]
    }
  ]
}
)";
}
std::string first_pinouts() {
    return R"({
  "cards": [
    {
      "name": "Motor board J3",
      "words": "encoder pwm",
      "layout": "pairs",
      "pins": [["1", "3V3"], ["2", "GND"], ["3", "ENC_A", "PB4, TIM3_CH1"], ["4", "ENC_B", "PB5, TIM3_CH2"]]
    }
  ]
}
)";
}
std::string first_clocks() {
    return R"json({
  "plls": [
    {
      "name": "my SoC's PLL", "chips": ["mysoc"], "clock": "XTAL", "hz": 24000000, "usual": "200",
      "in": [10, 50], "d": { "from": 1, "to": 63 }, "m": { "from": 16, "to": 255 },
      "pfd": [2, 25], "vco": [400, 1000], "prefer": "high",
      "outputs": [ { "name": "CPU", "div": { "values": [1, 2, 4, 8] }, "hz": [1, 400] } ],
      "set": { "PLLCFG": "(d - 1) * 256 + m:x", "CPUDIV": "log2(cpu)" }
    }
  ]
}
)json";
}
std::string first_bus_timing() {
    return R"({
  "units": [
    {
      "name": "my SoC's UART", "bus": "uart", "chips": ["mysoc"],
      "clock": "sys_clk", "hz": 50000000,
      "modes": [ { "times": 1, "n": { "from": 1, "to": 65536 }, "set": { "DIV": "n - 1" } } ]
    }
  ]
}
)";
}
std::string first_simboard() {
    return R"({
  "parts": [
    { "device": ["acme,uart"], "kind": "uart", "renode": "UART.NS16550", "with": { "wideRegisters": true }, "irq": "IRQ" }
  ],
  "machines": [ { "board": ["acme,plank"], "qemu": "mps2-an385" } ]
}
)";
}

// ---------------------------------------------------------------- the table

const ProjectFileKind kKinds[] = {
    {kRunConfigs, "Run configurations: programs and boards", wrong_run, first_run, "Edit the run configurations"},
    {kTasks, "Tasks of the project's own", wrong_tasks, first_tasks},
    {".blit/init.lua", "The project's settings and commands, in Lua", wrong_lua, first_init, nullptr, true},
    {".blit/local.lua", "The same for you alone, kept out of git", wrong_lua, first_local, "Open the project's private settings (.blit/local.lua)", true},
    {".blit/env", "The project's environment, as shell lines", nullptr, first_env},
    {".blit/sync.toml", "What a remote build sends back", wrong_sync, sync_template},
    {".blit/defines.json", "Sets of preprocessor defines", json_object, first_defines},
    {".blit/accepted.txt", "Findings and messages accepted, with why", wrong_accepted<AcceptedForm::kAll>, first_accepted},
    {".blit/layers.toml", "Which folders may use which", wrong_layers, first_layers},
    {".blit/examples.json", "Example calls for live values", json_object, first_examples},
    {".blit/sim.json", "Simulation configurations", wrong_named<kSimConfigs, SimConfigs>, first_sim, "Edit the simulation configurations", true},
    {".blit/cosim.json", "Firmware run against the simulated design", wrong_named<kCosims, Cosims>, first_cosim, nullptr, true},
    {".blit/hostlogic.json", "The board's logic run on this machine", wrong_named<kHostLogics, HostLogics>, first_hostlogic, nullptr, true},
    {".blit/registers.json", "Register maps and the bridge to the bus", wrong_by<reg_config_read, RegConfig>, first_registers},
    {".blit/instructions.json", "Custom instructions", wrong_insns, first_insns},
    {".blit/interrupts.json", "Interrupts whose latency is measured", wrong_by<irq_spec_read, IrqSpec>, first_interrupts},
    {".blit/pipeline.txt", "A pipeline's stages, for its diagram", wrong_pipeline, first_pipeline},
    {".blit/chip.json", "What a chip's units are, for its views", wrong_chip, first_chip},
    {".blit/power.json", "The battery and the modes of its life", wrong_by<power_config_read, PowerConfig>, first_of<kPowerConfigExample>},
    {".blit/rails.csv", "The supply rails and their limits", wrong_rails, first_of<kRailsExample>},
    {".blit/serial.json", "Serial frames' layouts, and macros", wrong_serial, first_serial},
    {".blit/packets.json", "Packets' layouts", wrong_listed<packet_book_read>, packet_book_example},
    {".blit/pins.json", "How a pin controller writes its pins", wrong_by<dt_pin_rules_read, std::vector<DtPinRule>>, first_pins},
    {".blit/pinouts.json", "Pinout cards", wrong_listed<pinouts_read>, first_pinouts},
    {".blit/clocks.json", "PLLs that blit does not know", wrong_listed<clock_units_read>, first_clocks},
    {".blit/bus-timing.json", "Serial buses' clock dividers", wrong_listed<timing_units_read>, first_bus_timing},
    {".blit/simboard.json", "What stands in for a board's parts", wrong_by<sim_models_read, SimModels>, first_simboard},
    {".blit/simcompare.json", "How simulator and board are compared", wrong_by<compare_config_read, CompareConfig>, first_compare},
    // (Older ones, and one that is rarely here: read where they are.)
    {".blit/rule-waivers.txt", "Rules waived (older: now accepted.txt)", wrong_accepted<AcceptedForm::kRules>, nullptr},
    {".blit/cdc-waivers.txt", "Crossings waived (older: now accepted.txt)", wrong_accepted<AcceptedForm::kDomains>, nullptr},
    {".blit/messages.txt", "Messages hidden (older: now accepted.txt)", wrong_accepted<AcceptedForm::kMessages>, nullptr},
    {".blit/architecture.md", "The architecture's page", nullptr, nullptr},
};

// Folders whose every file is one blit reads.
struct FolderKind {
    const char* path;
    const char* what;
    std::initializer_list<std::string_view> ends;
    std::string (*wrong)(const std::string& root, const std::string& text);
};
const FolderKind kFolders[] = {
    {".blit/translators", "Names a wave's values", {".py"}, nullptr},
    {".blit/rules", "Rules of semgrep's or ast-grep's", {".yml", ".yaml"}, nullptr},
    {".blit/instruments", "An instrument's commands", {".json"}, wrong_instrument},
    {".blit/triggers", "A trigger sequence", {".trig"}, wrong_trigger},
    {".blit/refactors", "A refactor's steps", {".toml"}, wrong_refactor},
};

}  // namespace

std::span<const ProjectFileKind> project_file_kinds() { return kKinds; }

u32 line_said(std::string_view why) {
    for (size_t at = why.find("line "); at != std::string_view::npos; at = why.find("line ", at + 1)) {
        u32 n = 0;
        for (size_t i = at + 5; i < why.size() && why[i] >= '0' && why[i] <= '9' && n < 100'000'000; ++i) n = n * 10 + static_cast<u32>(why[i] - '0');
        if (n && (at == 0 || why[at - 1] == ' ' || why[at - 1] == '(')) return n;
    }
    return 0;
}

bool project_files(const std::string& root, std::stop_token stop, std::vector<ProjectFileRow>* out, std::string* why) {
    out->clear();
    // (The folder's own list first: where there is no .blit, nothing more is asked of another machine.)
    std::string bad;
    const int is = fs_kind(root + "/.blit", &bad);
    if (!bad.empty()) return *why = ".blit: " + bad, false;
    std::vector<FsEntry> there;
    if (is == 2) there = fs_list(root + "/.blit");
    const bool far = is_remote(root);
    const auto find = [&](std::string_view path) {
        const std::string_view name = path.substr(path.rfind('/') + 1);
        return std::ranges::find_if(there, [&](const FsEntry& e) { return e.name == name; });
    };
    const auto look = [&](ProjectFileRow row, std::string (*wrong)(const std::string&, const std::string&)) {
        std::string text;
        row.state = FileIs::kRead;
        if (!fs_read(root + "/" + row.path, &text, kMostText)) row.why = "it cannot be read";
        else if (wrong) row.why = wrong(root, text);
        if (!row.why.empty()) {
            row.state = FileIs::kBroken, row.line = line_said(row.why);
            // (Its name is the row's: a reader that says it too says it twice.)
            for (const std::string& twice : {row.path + ": ", row.path + " is ", row.path + " "})
                if (row.why.starts_with(twice)) row.why.erase(0, twice.size());
        }
        out->push_back(std::move(row));
    };
    for (const ProjectFileKind& k : kKinds) {
        if (stop.stop_requested()) return *why = {}, false;
        ProjectFileRow row{k.path, k.what, FileIs::kAbsent, {}, 0, &k};
        const auto e = find(k.path);
        if (e == there.end()) {
            // (The project's own layers.toml is looked at before .blit's.)
            if (k.first && !(k.here && far) && !(row.path == ".blit/layers.toml" && fs_kind(root + "/layers.toml") == 1)) out->push_back(std::move(row));
        } else if (e->dir) {
            row.state = FileIs::kBroken, row.why = "a folder, not a file";
            out->push_back(std::move(row));
        } else {
            look(std::move(row), k.wrong);
        }
    }
    for (const FolderKind& k : kFolders) {
        const auto e = find(k.path);
        if (e == there.end() || !e->dir) continue;
        std::vector<std::string> files = files_under(root + "/" + k.path, k.ends, 1, 200);
        std::ranges::sort(files);
        for (const std::string& f : files) {
            if (stop.stop_requested()) return *why = {}, false;
            look({std::string(k.path) + "/" + f.substr(f.rfind('/') + 1), k.what, FileIs::kRead, {}, 0, nullptr}, k.wrong);
        }
    }
    const auto order = [](const ProjectFileRow& r) { return r.state == FileIs::kBroken ? 0 : r.state == FileIs::kRead ? 1 : 2; };
    std::ranges::stable_sort(*out, {}, order);
    return true;
}

}  // namespace blit
