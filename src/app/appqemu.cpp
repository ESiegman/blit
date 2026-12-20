// Time-travel debugging for firmware under QEMU (its record/replay: the
// guest run deterministically with -icount, its inputs logged, a snapshot
// in a qcow2 of its own to start from). "Record the firmware under QEMU"
// runs the run configuration's board's ELF (its debug preset qemu) in
// record mode in a terminal until it is stopped, keeping the ELF it ran
// beside the log; "Replay a QEMU recording…" debugs that run again with
// gdb attached to QEMU in replay mode, where gdb's reverse commands (Step
// back, Continue backwards) go back through it, as with rr.
#include <ctime>
#include <filesystem>

#include "appqemu.hpp"
#include "boarddebug.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "remote.hpp"

namespace blit {

namespace {
std::string recordings() { return cache_dir() + "/qemu-rr"; }
}  // namespace

void QemuFeature::record() {
    if (!workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { record(); });  // (the folder's run configurations read first)
    const BuildTask* c = build_.run_config();
    if (!c || !c->board.set || board_preset(c->board) != "qemu") return status_.notify("Recording under QEMU: a run configuration whose board debugs with the qemu preset (\"debug\": { \"preset\": \"qemu\" })");
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("Recording under QEMU works in a folder on this machine");
    const Board& b = c->board;
    std::string why;
    const std::string machine = qemu_machine(b, &why);
    if (machine.empty()) return status_.notify(why, 1);
    const std::string elf = b.elf.empty() ? c->program : b.elf[0] == '/' ? b.elf : root + "/" + b.elf;
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    std::string name = c->name;
    for (char& ch : name)
        if (ch == '/' || ch == ' ' || ch == ',') ch = '-';
    const std::string dir = recordings() + "/" + name + "-" + stamp;
    const std::string d = sh_word(dir);
    // (QEMU by the ELF's machine, as the debug preset picks it; its options
    // with commas in them as -icount and -drive take them.)
    const std::string cmd = "mkdir -p " + d + " && cp " + sh_word(elf) + " " + d + "/firmware.elf && qemu-img create -f qcow2 " + d + "/snap.qcow2 1M >/dev/null && " +
                            "case $(od -An -tu2 -j18 -N2 " + d + "/firmware.elf 2>/dev/null | tr -d ' \\n') in 243) Q=qemu-system-riscv32 ;; 94) Q=qemu-system-xtensa ;; *) Q=qemu-system-arm ;; esac; " +
                            "echo \"blit: recording under QEMU into " + dir + ": stop it when the bug has happened\"; exec $Q -M " + sh_word(machine) +
                            " -nographic -monitor none -serial stdio -kernel " + d + "/firmware.elf -icount " + sh_word("shift=auto,rr=record,rrfile=" + dir + "/rec.bin,rrsnapshot=init") +
                            " -drive " + sh_word("file=" + dir + "/snap.qcow2,if=none,id=rr") + " -net none";
    // (An ELF linked for another chip's memory: said, as QEMU would only hang on it.)
    if (const std::string w = qemu_map_check(machine, elf); !w.empty()) return status_.notify(w, 1);
    build_.build_first("the firmware", [this, root, cmd, dir] {
        tasks_.run_command(root, cmd, "Record under QEMU", [this, dir](int) {
            std::error_code ec;
            if (std::filesystem::file_size(dir + "/rec.bin", ec) == 0 || ec)
                return status_.notify("Nothing was recorded (qemu-img and QEMU installed? its terminal says)", 1);
            status_.notify("Recorded under QEMU: \"Replay a QEMU recording\xE2\x80\xA6\" steps back through it");
        });
    });
}

// "Replay a QEMU recording…": the newest first, chosen when there are more.
void QemuFeature::replay_pick() {
    if (!workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { replay_pick(); });
    std::vector<std::pair<std::string, i64>> found;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(recordings(), ec)) {
        std::error_code e2;
        if (!std::filesystem::exists(e.path() / "rec.bin", e2) || std::filesystem::file_size(e.path() / "rec.bin", e2) == 0) continue;
        found.emplace_back(e.path().string(), static_cast<i64>(std::filesystem::last_write_time(e.path() / "rec.bin", e2).time_since_epoch().count()));
    }
    if (found.empty()) return status_.notify("No QEMU recording yet: \"Record the firmware under QEMU\" makes one");
    std::ranges::sort(found, [](const auto& a, const auto& b) { return a.second > b.second; });
    if (found.size() == 1) return debug_.debug_qemu_replay(found[0].first);
    std::vector<std::string> items;
    for (const auto& [p, t] : found) items.push_back(p.substr(p.rfind('/') + 1));
    status_.choose("QEMU recording", std::move(items), [this, found](int k) {
        if (k >= 0 && static_cast<size_t>(k) < found.size()) debug_.debug_qemu_replay(found[static_cast<size_t>(k)].first);
    });
}

// "Debug the firmware under QEMU…": with no run configuration for it, the
// ELF and QEMU's machine chosen, and a configuration with the qemu debug
// preset added to .blit/run.json, then debugged at once (F5 after that).
// (A run.json written by hand was the only way, and nothing said so.)
namespace {

// QEMU's Arm machines a Cortex-M firmware runs on (qemu-system-arm -M help).
constexpr const char* kQemuMachines[] = {"mps2-an385 (Cortex-M3)", "mps2-an386 (Cortex-M4)", "mps2-an500 (Cortex-M7)", "mps2-an505 (Cortex-M33)", "netduinoplus2 (STM32F405)",
                                         "olimex-stm32-h405 (STM32F405)", "stm32vldiscovery (STM32F100)", "lm3s6965evb (Cortex-M3)", "microbit (nRF51)"};

}  // namespace

bool run_json_add(const std::string& path, const std::string& config, std::string* why) {
    std::string text;
    if (!fs_read(path, &text, 4u << 20) || text.find_first_not_of(" \t\r\n") == std::string::npos)
        return fs_mkdirs(parent_of(path), why) && fs_write(path, "{ \"configurations\": [\n  " + config + "\n] }\n", why);
    const size_t key = text.find("\"configurations\"");
    const size_t open = key == std::string::npos ? std::string::npos : text.find('[', key);
    if (open == std::string::npos) return *why = "it has no \"configurations\" list", false;
    int depth = 0;
    bool str = false, any = false;
    for (size_t i = open; i < text.size(); ++i) {
        const char c = text[i];
        if (str) {
            if (c == '\\') ++i;
            else if (c == '"') str = false;
            continue;
        }
        if (c == '"') str = true;
        if (c == '[' || c == '{') ++depth;
        else if (c == ']' || c == '}') {
            if (--depth == 0) {
                text.insert(i, std::string(any ? "," : "") + "\n  " + config + "\n");
                return fs_write(path, text, why);
            }
        }
        if (depth >= 1 && i > open && c != ' ' && c != '\n' && c != '\t' && c != '\r') any = true;
    }
    return *why = "its \"configurations\" list does not end", false;
}

namespace {

}  // namespace

void QemuFeature::debug_pick() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open the firmware's folder first", 1);
    if (!build_.built_for(root)) return build_.when_built([this] { debug_pick(); });
    // (One there already: debugged.)
    if (const BuildTask* c = build_.run_config(); c && c->board.set && board_preset(c->board) == "qemu") {
        input_.command_by_title("Start or continue debugging");
        return;
    }
    std::vector<std::string> elfs;
    for (const std::string& p : build_.build_programs())
        if (p.ends_with(".elf") || p.ends_with(".axf") || p.find('.') == std::string::npos || p.rfind('/') > p.rfind('.')) elfs.push_back(p);
    auto with_elf = [this, root](const std::string& elf) {
        if (elf.empty()) return;
        std::vector<std::string> machines(std::begin(kQemuMachines), std::end(kQemuMachines));
        status_.choose("QEMU's machine for " + elf.substr(elf.rfind('/') + 1), machines, [this, root, elf, machines](int i) {
            if (i < 0 || static_cast<size_t>(i) >= machines.size()) return;
            const std::string machine = machines[static_cast<size_t>(i)].substr(0, machines[static_cast<size_t>(i)].find(' '));
            const std::string rel = elf.starts_with(root + "/") ? elf.substr(root.size() + 1) : elf;
            std::string name = rel.substr(rel.rfind('/') + 1);
            if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot > 0) name.resize(dot);
            name += " (QEMU " + machine + ")";
            auto q = [](const std::string& s) {
                std::string o = "\"";
                for (const char c : s) o += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
                return o + "\"";
            };
            const std::string config = "{ \"name\": " + q(name) + ", \"program\": " + q(rel) + ",\n    \"board\": { \"elf\": " + q(rel) + ", \"debug\": { \"preset\": \"qemu\", \"machine\": " + q(machine) + " } } }";
            const std::string path = root + "/" + kRunConfigs;
            std::string why;
            if (!run_json_add(path, config, &why)) return status_.notify("Cannot add the configuration to " + std::string(kRunConfigs) + ": " + why, 1);
            status_.notify("Added " + name + " to " + std::string(kRunConfigs) + ": F5 debugs it under QEMU from now on");
            build_.build_changed();
            build_.when_built([this, name] {
                build_.run_config_choose(name);
                input_.command_by_title("Start or continue debugging");
            });
        });
    };
    if (elfs.empty()) return status_.ask("The firmware's ELF (build it first)", root + "/", [with_elf](const std::string& typed) { with_elf(typed); });
    if (elfs.size() == 1) return with_elf(elfs[0]);
    std::vector<std::string> items;
    for (const std::string& e : elfs) items.push_back(e.starts_with(root + "/") ? e.substr(root.size() + 1) : e);
    status_.choose("The firmware to run under QEMU", items, [elfs, with_elf](int i) {
        if (i >= 0 && static_cast<size_t>(i) < elfs.size()) with_elf(elfs[static_cast<size_t>(i)]);
    });
}

}  // namespace blit
