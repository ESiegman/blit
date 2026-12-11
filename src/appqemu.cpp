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

#include "app.hpp"
#include "boarddebug.hpp"
#include "debugger.hpp"
#include "fsio.hpp"

namespace blit {

namespace {
std::string recordings() { return cache_dir() + "/qemu-rr"; }
}  // namespace

void App::qemu_record() {
    if (!build_root().empty() && !build_ready_for(build_root())) return build_when_ready([this] { qemu_record(); });  // (the folder's run configurations read first)
    const BuildTask* c = run_config();
    if (!c || !c->board.set || board_preset(c->board) != "qemu") return notify("Recording under QEMU: a run configuration whose board debugs with the qemu preset (\"debug\": { \"preset\": \"qemu\" })");
    const std::string root = build_root();
    if (root.empty() || is_remote(root)) return notify("Recording under QEMU works in a folder on this machine");
    const Board& b = c->board;
    const std::string machine = !b.debug_machine.empty() ? b.debug_machine : b.chip;
    if (machine.empty()) return notify("QEMU needs the board's machine: debug.machine (as qemu-system-arm -M help names it), or the chip");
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
    if (const std::string w = qemu_map_check(machine, elf); !w.empty()) return notify(w, 1);
    build_first("the firmware", [this, root, cmd, dir] {
        const u64 doc = build_command(root, cmd, "Record under QEMU");
        ended_then_[doc] = [this, dir](int) {
            std::error_code ec;
            if (std::filesystem::file_size(dir + "/rec.bin", ec) == 0 || ec)
                return notify("Nothing was recorded (qemu-img and QEMU installed? its terminal says)", 1);
            notify("Recorded under QEMU: \"Replay a QEMU recording\xE2\x80\xA6\" steps back through it");
        };
    });
}

// "Replay a QEMU recording…": the newest first, chosen when there are more.
void App::qemu_replay_pick() {
    if (!build_root().empty() && !build_ready_for(build_root())) return build_when_ready([this] { qemu_replay_pick(); });
    std::vector<std::pair<std::string, i64>> found;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(recordings(), ec)) {
        std::error_code e2;
        if (!std::filesystem::exists(e.path() / "rec.bin", e2) || std::filesystem::file_size(e.path() / "rec.bin", e2) == 0) continue;
        found.emplace_back(e.path().string(), static_cast<i64>(std::filesystem::last_write_time(e.path() / "rec.bin", e2).time_since_epoch().count()));
    }
    if (found.empty()) return notify("No QEMU recording yet: \"Record the firmware under QEMU\" makes one");
    std::ranges::sort(found, [](const auto& a, const auto& b) { return a.second > b.second; });
    if (found.size() == 1) return dbg().debug_qemu_replay(found[0].first);
    std::vector<std::string> items;
    for (const auto& [p, t] : found) items.push_back(p.substr(p.rfind('/') + 1));
    find_choose_item("QEMU recording", std::move(items), [this, found](int k) {
        if (k >= 0 && static_cast<size_t>(k) < found.size()) dbg().debug_qemu_replay(found[static_cast<size_t>(k)].first);
    });
}

}  // namespace blit
