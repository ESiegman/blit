// Hardware for scripts: the board a script names, the devices it holds, and
// the runs of hardware tests (apphwscripts.hpp).
#include "apphwscripts.hpp"

#include <algorithm>
#include <memory>

#include "appactions.hpp"
#include "appdevices.hpp"
#include "appflash.hpp"
#include "boardactions.hpp"
#include "boardcmd.hpp"
#include "build.hpp"
#include "config.hpp"
#include "devicelist.hpp"
#include "elf.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "mainqueue.hpp"
#include "missing.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr const char* kNotArmed = "hardware is not armed for scripts";

void member(std::string& out, std::string_view key, std::string_view json) {
    if (json.empty()) return;
    out += (out.size() > 1 ? "," : "") + json::quoted(key) + ":" + std::string(json);
}
void member_text(std::string& out, std::string_view key, std::string_view text) {
    if (!text.empty()) member(out, key, json::quoted(text));
}

// What a tool that failed said of it: its last line.
std::string last_line(const std::string& out, const std::string& err) {
    std::string_view s = err.find_first_not_of(" \r\n") != std::string::npos ? err : out;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.remove_suffix(1);
    if (const size_t nl = s.rfind('\n'); nl != std::string_view::npos) s.remove_prefix(nl + 1);
    return std::string(s);
}

std::string full(const std::string& root, const std::string& path) { return path.empty() || path.starts_with('/') || is_remote(path) ? path : root + "/" + path; }

}  // namespace

struct HwScriptsFeature::Ui {
    struct Held {
        u64 key = 0;
        std::shared_ptr<HwLink> link;
        DeviceClaim claim;
    };
    std::vector<Held> held;
    u64 next = 1;
    std::shared_ptr<const HwGate> gate;
    int asked = 0;  // (not answered yet)
    std::function<void(const HwTestNews&)> heard;  // (while tests run)
    bool running = false;
};

// The devices scripts hold: each let go of for whoever needs it (the flash
// a script itself asked for), and opened again after; but for a meter that
// is measuring (its claim's `busy`).
HwScriptsFeature::HwScriptsFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, ScriptAccess& scripts, FlashFeature& flash)
    : tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices), scripts_(scripts), flash_(flash), ui_(std::make_shared<Ui>()) {
    ui_->gate = status_.hardware_gate();
    devices_.devices().holder({
        .name = "scripts",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                std::erase_if(ui_->held, [](const Ui::Held& h) { return h.link.use_count() == 1 && !h.link->held(); });  // (its script closed it)
                for (const Ui::Held& h : ui_->held)
                    if (h.link->held()) out.push_back(h.claim);
                return out;
            },
        .let_go =
            [this](const DeviceClaim& c, std::function<void(std::string)> gone) {
                for (const Ui::Held& h : ui_->held)
                    if (h.key == c.key)
                        return h.link->let_go([main = tasks_.main_queue().handle(), gone = std::move(gone)] { main.post([gone] { gone({}); }); });
                gone({});
            },
        .take_back =
            [this](const DeviceClaim& c, const DeviceLeft&) {
                for (const Ui::Held& h : ui_->held)
                    if (h.key == c.key) h.link->open();  // (which does not, if hardware is not armed any more)
            },
    });
}

HwScriptsFeature::~HwScriptsFeature() {
    for (const Ui::Held& h : ui_->held) h.link->close();
    HwLink::settle(3000);
}

bool HwScriptsFeature::busy() const { return ui_->asked > 0; }

std::shared_ptr<HwLink> HwScriptsFeature::open(HwLinkSpec spec, DeviceClaim claim, std::string* why) {
    DeviceDesk& desk = devices_.devices();
    claim.holder = "scripts";
    claim.key = ui_->next++;
    std::shared_ptr<HwLink> going;  // (one just closed, whose thread still has the device)
    for (const Ui::Held& h : ui_->held) {
        if (!h.link->held() || !device_clash(h.claim, claim)) continue;
        if (!h.link->closed()) {
            *why = h.claim.what + " has it already: close that first";
            return nullptr;
        }
        going = h.link;
    }
    spec.gate = ui_->gate;
    spec.notify = [] { post_wake(Wake::kScript); };
    const auto link = std::make_shared<HwLink>(std::move(spec));
    ui_->held.push_back({claim.key, link, claim});
    const auto take = [&desk, link, claim] {
        desk.take(claim, [link](const std::string& no) {
            if (no.empty()) link->open();
            else link->close(no);
        });
    };
    if (going) going->let_go([main = tasks_.main_queue().handle(), take] { main.post(take); });
    else take();
    return link;
}

// ---------------------------------------------------------------- the boards

void HwScriptsFeature::boards(Answer done) {
    const std::string root = workspace_.build_root();
    if (root.empty()) return done("no folder is open", {});
    ++ui_->asked;
    build_.when_built([this, root, done = std::move(done)] {
        std::vector<BuildTask> all;
        for (BuildTask& t : build_.build_tasks())
            if (t.config && t.board.set) all.push_back(std::move(t));
        const BuildTask* c = build_.board_config();
        const std::string chosen = c ? c->name : std::string();
        // (A board that says no port: the one here that its chip could be on.)
        tasks_.job([this, root, all = std::move(all), chosen, baud = workspace_.config().serial_baud, done](std::stop_token) -> std::function<void()> {
            std::vector<UsbDevice> usb;
            std::string why;
            if (std::ranges::any_of(all, [](const BuildTask& t) { return t.board.port.empty(); })) usb_list_at(root, &usb, &why);
            std::string out = "[";
            for (const BuildTask& t : all) {
                const Board& b = t.board;
                std::string port = b.port;
                if (port.empty())
                    if (const std::vector<ProbeRow> ports = board_ports(b, usb); ports.size() == 1) port = ports.front().port;
                std::string o = "{";
                member_text(o, "name", t.name);
                member_text(o, "chip", b.chip);
                member_text(o, "port", port);
                member(o, "baud", std::to_string(b.baud > 0 ? static_cast<u32>(b.baud) : baud));
                member_text(o, "probe", b.probe);
                member_text(o, "elf", full(root, b.elf.empty() ? t.program : b.elf));
                member_text(o, "tool", flash_tool_for(b));
                if (t.name == chosen) member(o, "chosen", "true");
                member(o, "bench", b.bench.empty() ? "{}" : b.bench);
                out += (out.size() > 1 ? "," : "") + o + "}";
            }
            return [this, out = out + "]", done] {
                --ui_->asked;
                done({}, out);
            };
        });
    });
}

const BuildTask* HwScriptsFeature::config(const std::string& board, std::string* why) {
    static BuildTask found;  // (the caller's until it asks again)
    if (!build_.built_for(workspace_.build_root())) {
        *why = "the run configurations are not read yet";
        return nullptr;
    }
    for (BuildTask& t : build_.build_tasks())
        if (t.config && t.board.set && t.name == board) {
            found = std::move(t);
            return &found;
        }
    *why = "no run configuration with a board is called " + board;
    return nullptr;
}

void HwScriptsFeature::devices(Answer done) {
    const std::string host = device_host(workspace_.build_root());
    ++ui_->asked;
    tasks_.job([this, host, done = std::move(done)](std::stop_token) -> std::function<void()> {
        return [this, done, h = DevicesFeature::look_at(host)] {
            --ui_->asked;
            if (!h.why.empty()) return done(h.why, {});
            std::vector<DeviceBoard> boards;
            const std::string root = workspace_.build_root();
            if (build_.built_for(root))
                for (const BuildTask& t : build_.build_tasks())
                    if (t.board.set) boards.push_back({t.name, t.board.chip, board_device(t.board, h.host)});
            std::string out = "[";
            for (const DeviceRow& r : device_rows({h}, boards, devices_.devices().claims())) {
                std::string o = "{";
                member_text(o, "kind", device_kind_text(r.kind));
                member_text(o, "name", r.name);
                member_text(o, "usb", r.id.usb);
                member_text(o, "serial", r.id.serial);
                member_text(o, "address", r.id.address);
                const auto list = [&](const char* key, const auto& items, auto text) {
                    std::string l = "[";
                    for (const auto& i : items) l += (l.size() > 1 ? "," : "") + json::quoted(text(i));
                    member(o, key, l + "]");
                };
                list("ports", r.id.ports, [](const std::string& p) { return p; });
                list("boards", r.boards, [](const DeviceBoard& b) { return b.config; });
                member(o, "there", r.there ? "true" : "false");
                member_text(o, "used", r.users());
                out += (out.size() > 1 ? "," : "") + o + "}";
            }
            done({}, out + "]");
        };
    });
}

void HwScriptsFeature::flash(const std::string& board, bool force, Answer done) {
    std::string why;
    const BuildTask* c = config(board, &why);
    if (!c) return done(why, {});
    ++ui_->asked;
    flash_.script(*c, force, [gate = ui_->gate] { return gate->open(); }, [this, done = std::move(done)](const std::string& no) {
        --ui_->asked;
        done(no, {});
    });
}

void HwScriptsFeature::command(const BuildTask& c, DevicePart part, const std::string& what, const std::string& cmd, const std::string& tool, DeviceAfter after,
                               std::function<void(std::string, std::string)> done) {
    const std::string root = workspace_.build_root();
    DeviceClaim want = board_claim(c.board, root, what + " " + c.name);
    want.part = part;
    ++ui_->asked;
    devices_.devices().borrow(want, [this, root, cmd, tool, after, done = std::move(done)](u64 loan, const std::string& why) {
        const auto over = [this, loan, done](const std::string& no, const std::string& out, DeviceAfter how) {
            --ui_->asked;
            if (loan) devices_.devices().give_back(loan, how);
            done(no, out);
        };
        if (!loan) return over(why, {}, DeviceAfter::kAsWas);
        if (!ui_->gate->open()) return over(kNotArmed, {}, DeviceAfter::kAsWas);
        std::string host, there = root;
        split_remote(root, &host, &there);
        tasks_.host_run(host, {"/bin/sh", "-c", cmd}, there, [over, tool, host, after](int code, const std::string& out, const std::string& err) {
            if (code == 0) return over({}, out, after);
            if (code == 127) missing_note(tool, host);
            const std::string said = last_line(out, err);
            over(said.empty() ? tool + " failed (status " + std::to_string(code) + ")" : said, {}, after == DeviceAfter::kAsWas ? after : DeviceAfter::kUnknown);
        });
    });
}

void HwScriptsFeature::action(const std::string& board, const std::string& id, Answer done) {
    std::string why;
    const BuildTask* c = config(board, &why);
    if (!c) return done(why, {});
    const BoardAction a = BoardActionsFeature::named(c->board, id);
    if (a.command.empty()) return done("no way to " + id + " it is known for " + board + "'s board (its flash tool: " + (flash_tool_for(c->board).empty() ? "none" : flash_tool_for(c->board)) + ")", {});
    // (esptool has the board's serial port; the others its probe, beside which a script's port stays open.)
    command(*c, a.tool == "esptool" ? DevicePart::kPort : DevicePart::kDebug, id == "reset" ? "resetting" : id == "halt" ? "halting" : "resuming", a.command, a.tool, DeviceAfter::kAsWas,
            [done = std::move(done)](const std::string& no, const std::string&) { done(no, {}); });
}

void HwScriptsFeature::read(const std::string& board, u64 at, u32 count, int bits, Answer done) {
    std::string why;
    const BuildTask* c = config(board, &why);
    if (!c) return done(why, {});
    const BoardMemory m = board_memory_read(c->board, at, count, bits);
    if (m.command.empty()) return done(m.why, {});
    command(*c, DevicePart::kDebug, "reading the memory of", m.command, m.tool, DeviceAfter::kAsWas, [at, count, bits, tool = m.tool, done = std::move(done)](const std::string& no, const std::string& out) {
        if (!no.empty()) return done(no, {});
        std::vector<u32> values;
        if (!board_memory_values(out, at, count, bits, &values)) return done(tool + " did not give the memory asked for: " + last_line(out, {}), {});
        std::string json = "[";
        for (const u32 v : values) json += (json.size() > 1 ? "," : "") + std::to_string(v);
        done({}, json + "]");
    });
}

void HwScriptsFeature::write(const std::string& board, u64 at, const std::vector<u32>& values, int bits, Answer done) {
    std::string why;
    const BuildTask* c = config(board, &why);
    if (!c) return done(why, {});
    const BoardMemory m = board_memory_write(c->board, at, values, bits);
    if (m.command.empty()) return done(m.why, {});
    command(*c, DevicePart::kDebug, "writing the memory of", m.command, m.tool, DeviceAfter::kAsWas, [done = std::move(done)](const std::string& no, const std::string&) { done(no, {}); });
}

void HwScriptsFeature::symbol(const std::string& board, const std::string& name, Answer done) {
    std::string why;
    const BuildTask* c = config(board, &why);
    if (!c) return done(why, {});
    const std::string path = full(workspace_.build_root(), c->board.elf.empty() ? c->program : c->board.elf);
    if (path.empty()) return done("the board says no ELF to find " + name + " in", {});
    ++ui_->asked;
    tasks_.job([this, path, name, done = std::move(done)](std::stop_token) -> std::function<void()> {
        std::string no, bytes, json;
        std::shared_ptr<const Elf> elf;
        if (!fs_read(path, &bytes, 512u << 20)) no = "cannot read " + path;
        else elf = Elf::read(std::move(bytes), &no);
        if (elf) {
            no = "no symbol called " + name + " in " + path;
            for (const ElfSymbol& s : elf->symbols())
                if (s.name == name) {
                    no.clear();
                    json = "{\"address\":" + std::to_string(s.value) + ",\"size\":" + std::to_string(s.size) + "}";
                    break;
                }
        } else if (!no.starts_with("cannot")) {
            no = path + ": " + no;
        }
        return [this, no, json, done] {
            --ui_->asked;
            done(no, json);
        };
    });
}

// ---------------------------------------------------------------- hardware tests

void HwScriptsFeature::tests_run(std::vector<HwTestRun> runs, std::function<void(const HwTestNews&)> heard) {
    const auto off = [&](const std::string& why) {
        HwTestNews n;
        n.kind = HwTestNews::kOver;
        n.text = why;
        heard(n);
    };
    if (ui_->running) return off("hardware tests are running already");
    std::string json = "[";
    for (const HwTestRun& r : runs) {
        std::string text, o = "{";
        const bool there = fs_read(r.path, &text, 16u << 20);
        member_text(o, "path", r.path);
        member_text(o, "board", r.board);
        if (there) member(o, "text", json::quoted(text));
        std::string names = "[";
        for (const std::string& n : r.names) names += (names.size() > 1 ? "," : "") + json::quoted(n);
        if (!r.names.empty()) member(o, "names", names + "]");
        json += (json.size() > 1 ? "," : "") + o + "}";
    }
    if (!scripts_.script_ensure()) return off("Lua could not be started");
    ui_->heard = std::move(heard);
    ui_->running = true;
    if (!scripts_.script_call_text("hardware", "_run", json + "]") && ui_->running) tests_heard("{\"kind\":\"over\",\"text\":\"the tests could not be started\"}");
}

void HwScriptsFeature::tests_stop() {
    if (ui_->running) scripts_.script_call_text("hardware", "_stop", {});
}

void HwScriptsFeature::scripts_gone() { tests_heard("{\"kind\":\"over\",\"text\":\"init.lua was run again\"}"); }

void HwScriptsFeature::tests_heard(const std::string& json) {
    HwTestNews n;
    if (!ui_->running || !hw_test_news(json, &n)) return;
    if (n.kind == HwTestNews::kOver) ui_->running = false;
    // (Told on the loop's next turn, not inside the script's call: it may ask for anything.)
    tasks_.main_queue().post([ui = ui_, n] {
        const auto heard = ui->heard;
        if (heard) heard(n);
    });
}

}  // namespace blit
