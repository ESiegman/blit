// Renode as a board script's simulator (boardsim.hpp): started with its
// monitor on a port of this machine's, given the board made from the
// devicetree, and run a step at a time (`emulation RunFor`), so that what
// is done to the board comes at the same place of its time in every run.
#include <poll.h>

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>

#include "boardsim.hpp"
#include "compat.hpp"
#include "fsio.hpp"
#include "loopback.hpp"
#include "process.hpp"
#include "simlink.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr char kBoard[] = {
#if BLIT_HAS_EMBED
#embed "boardsim/blit_board.cs" suffix(, )
#else
#include "embed/blit_board.cs.inc"
#endif
    0};

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}
std::string number(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}
std::string seconds(u64 ns) {
    char b[40];
    std::snprintf(b, sizeof b, "%llu.%09llu", static_cast<unsigned long long>(ns / 1'000'000'000), static_cast<unsigned long long>(ns % 1'000'000'000));
    return b;
}

// How far the board runs before what it said is looked at: what a device on
// a serial port answers comes this late at the most.
constexpr u64 kStep = 10'000'000, kStepDevices = 1'000'000;

class RenodeDriver final : public BoardDriver {
public:
    ~RenodeDriver() override {
        if (process_.pid <= 0) return;
        if (link_.open()) link_.send("quit\n");
        if (process_wait(process_.pid, 1500) == kProcessRunning) {
            process_kill(process_, SIGKILL);
            process_wait(process_.pid, 2000);
        }
    }

    bool start(const SimSetup& s, std::vector<std::string>* notes, std::string* why) override {
        setup_ = &s;
        const u16 port = loopback_free_port();
        ProcessSpec spec;
        spec.argv = {"renode", "--disable-gui", "--hide-log", "-p", "-P", std::to_string(port)};
        spec.cwd = s.dir;
        spec.out = Stdio::kNull, spec.err = Stdio::kAppend, spec.log = s.dir + "/renode.log", spec.session = true;
        if (!process_start(spec, &process_)) return *why = "renode is not here: https://github.com/renode/renode/releases has it, and it goes on the PATH", false;
        if (!port || !link_.dial_port(port, 30000, [this] { return alive(); }) || !read(30000)) return *why = "Renode did not start" + last_words(), false;
        version_ = renode_version(raw_);
        const std::string helper = s.dir + "/blit_board.cs";
        if (!fs_write(helper, renode_board_source(), why)) return false;
        if (!ask("include @" + helper, why)) return false;
        if (!load(notes, why)) return false;

        if (!ask("emulation CreateBlitBoard \"blit\"", why)) return false;
        for (size_t i = 0; i < s.plan->uarts.size(); ++i) {
            const std::string at = path_of(s.plan->uarts[i]);
            if (at.empty()) return *why = s.plan->uart_names[i] + " has no model in Renode " + version_, false;
            if (!ask("blit Listen " + at + " " + std::to_string(i), why)) return false;
        }
        for (const int n : s.plan->sensors) {
            const SimPart* p = board_.of(n);
            if (!p) return *why = s.tree->title(n) + " is not on Renode's board", false;
            const SimPart* bus = board_.of(p->bus);
            const bool own = !p->model || p->model->type.empty();
            if (bus && bus->model && bus->model->kind == SimModel::kSpi) {
                if (!ask("blit Watch " + p->path + " \"" + p->name + "\"", why)) return false;
            } else if (!bus || !ask("blit Tap " + bus->path + " " + hex(static_cast<u64>(p->address)) + " \"" + p->name + "\" " + (own ? "true" : "false"), why)) {
                return false;
            }
        }
        // (As fast as the chip, at an instruction a clock: a program that
        // looks at a register over and over then takes no longer than it has to.)
        ask("cpu PerformanceInMips " + std::to_string(std::clamp<u64>(board_.clock / 1'000'000, 1, 100)), why);
        why->clear();
        step_ = s.plan->devices.empty() ? kStep : kStepDevices;
        return program(why);
    }

    bool act(const SimAction& a, std::string* said, std::string* why) override {
        if (a.kind == SimAction::kPowerOff) {
            off_ = true;
            return true;
        }
        if (a.kind == SimAction::kPowerOn) {
            off_ = false;
            return power_on(why);
        }
        const auto uart = [this](int node) {
            const auto it = std::ranges::find(setup_->plan->uarts, node);
            return it == setup_->plan->uarts.end() ? -1 : static_cast<int>(it - setup_->plan->uarts.begin());
        };
        for (const std::string& c : renode_commands(a, board_, uart))
            if (!ask(c, why)) return false;
        if (a.kind == SimAction::kMonitor) *said = answer_;
        return true;
    }

    bool run(u64 until, SimHeard* heard, std::string* why) override {
        const u64 span = std::min(until - std::min(until, now_), step_);
        if (off_ || !span) {
            now_ += span;
            return true;
        }
        if (!ask("emulation RunFor \"" + seconds(span) + "\"", why)) return false;
        now_ += span;
        if (!ask("blit Take", why)) return false;
        *heard = renode_heard(answer_);
        return true;
    }
    u64 now() const override { return now_; }
    // (Its machine starts as gdb comes, stopped.)
    bool serve_gdb(u16 port, std::string* why) override { return ask("machine StartGdbServer " + std::to_string(port), why); }
    bool alive() const override { return process_.pid > 0 && process_wait(process_.pid, 0) == kProcessRunning; }
    std::string title() const override { return "Renode " + version_; }

private:
    std::string path_of(int node) const {
        const SimPart* p = board_.of(node);
        return p && std::ranges::find(lost_, p->name) == lost_.end() ? p->path : std::string();
    }

    // Its answer, up to the next prompt, into raw_.
    // What it said as it died: an exception of one of its models', mostly.
    std::string last_words() const {
        std::string log;
        fs_read(setup_->dir + "/renode.log", &log, 1u << 20);
        for (const std::string_view line : str_split(log, '\n'))
            if (const std::string_view w = str_trim(line); !w.empty() && !w.starts_with("at ")) return ": " + std::string(w.substr(0, 400));
        return {};
    }

    bool read(int ms) {
        raw_.clear();
        for (const i64 until = process_now_ms() + ms;;) {
            const bool open = link_.fill();
            raw_ += std::exchange(link_.in, {});
            if (renode_ready(raw_)) return true;
            if (!open || process_now_ms() > until) return false;
            if (setup_->stop && *setup_->stop) return false;
            link_.wait(100);
        }
    }
    bool ask(const std::string& command, std::string* why) {
        // (A step of a busy board can take a while; one that never ends is a stop away.)
        if (!link_.send(command + "\n") || !read(600'000)) {
            if (setup_->stop && *setup_->stop) return *why = "stopped", false;
            return *why = "Renode ended at \"" + command.substr(0, 200) + "\"" + last_words(), false;
        }
        answer_ = renode_answer(raw_, command);
        if (const std::string e = renode_error(answer_); !e.empty()) return *why = e, false;
        return true;
    }

    // The board, as this version of Renode has it: what it lacks is left out
    // and said, and the rest still runs.
    bool load(std::vector<std::string>* notes, std::string* why) {
        if (const std::string& own = setup_->platform; !own.empty())
            return own.ends_with(".resc") ? ask("include @" + own, why) : ask("mach create \"blit\"", why) && ask("machine LoadPlatformDescription @" + own, why);
        board_ = sim_board(*setup_->tree, setup_->rows, version_);
        if (!board_.why.empty()) return *why = board_.why, false;
        const std::string path = setup_->dir + "/board.repl";
        for (int tries = 0;; ++tries) {
            if (!fs_write(path, board_.repl, why) || !ask("mach create \"blit\"", why)) return false;
            if (ask("machine LoadPlatformDescription @" + path, why)) break;
            std::string lost;
            const u32 line = sim_error_line(*why);
            if (tries >= 60 || !link_.open() || !line || !sim_leave_out(&board_.repl, line, &lost)) return *why = "Renode " + version_ + " does not take the board: " + *why, false;
            notes->push_back("not in Renode " + version_ + ", left out: " + lost);
            if (const size_t space = lost.find(' '); space != std::string::npos && lost[space - 1] != ':') lost_.push_back(lost.substr(0, space));
            if (!ask("Clear", why)) return false;
        }
        why->clear();
        return true;
    }
    bool program(std::string* why) { return setup_->platform.ends_with(".resc") || ask("sysbus LoadELF @" + setup_->elf, why); }

    // The supply is back: what the memories held is gone, every device as it
    // starts, and the chip says why it was reset.
    bool power_on(std::string* why) {
        for (const SimMemory& m : board_.memories)
            if (!m.keeps && !ask("blit Scribble sysbus " + hex(m.base) + " " + hex(std::min<u64>(m.size, 64u << 20)), why)) return false;
        if (!ask("machine Reset", why) || !program(why)) return false;
        for (const SimPart& p : board_.parts) {
            if (!p.model || std::ranges::find(lost_, p.name) != lost_.end()) continue;
            for (const auto& [reg, v] : p.model->stub.brownout)
                if (!ask("sysbus WriteDoubleWord " + hex(p.base + reg) + " " + hex(v), why)) return false;
        }
        return true;
    }

    const SimSetup* setup_ = nullptr;
    Process process_;
    SimLink link_;
    SimBoard board_;
    std::vector<std::string> lost_;
    std::string version_, raw_, answer_;
    u64 now_ = 0, step_ = kStep;
    bool off_ = false;
};

}  // namespace

std::unique_ptr<BoardDriver> sim_renode() { return std::make_unique<RenodeDriver>(); }

std::string_view renode_board_source() { return std::string_view(kBoard, sizeof kBoard - 1); }

std::string sim_hex(std::string_view bytes) {
    std::string out;
    char b[4];
    for (const char c : bytes) {
        std::snprintf(b, sizeof b, "%02x", static_cast<unsigned char>(c));
        out += b;
    }
    return out;
}

std::vector<std::string> renode_commands(const SimAction& a, const SimBoard& b, const std::function<int(int node)>& uart) {
    const SimPart* p = a.node >= 0 ? b.of(a.node) : nullptr;
    const std::string name = p ? " \"" + p->name + "\"" : std::string();
    switch (a.kind) {
        case SimAction::kPin: return p ? std::vector{"blit Level " + p->path + " " + std::to_string(a.pin) + (a.high ? " true " : " false ") + (p->model && !p->model->pins_drive.empty() ? p->model->pins_drive : "-1")} : std::vector<std::string>();
        case SimAction::kSend: return {"blit Put " + std::to_string(uart(a.node)) + " \"" + sim_hex(a.text) + "\""};
        case SimAction::kChannel: return {"blit Channel" + name + " \"" + a.text + "\" \"" + number(a.value) + "\""};
        case SimAction::kRegister: return {"blit Registers" + name + " " + hex(a.at) + " \"" + sim_hex(a.text) + "\""};
        case SimAction::kWrite: return {"sysbus WriteDoubleWord " + hex(a.at) + " " + hex(static_cast<u64>(a.value))};
        case SimAction::kDrop: return {"blit Drop" + name + " " + std::to_string(a.count)};
        case SimAction::kPlug: return {"blit Plug" + name + (a.high ? " true" : " false")};
        case SimAction::kStick: return {"blit Stick sysbus " + hex(a.at) + " " + std::to_string(a.bit) + (a.high ? " true" : " false")};
        case SimAction::kFree: return {"blit Free sysbus " + hex(a.at) + " " + std::to_string(a.bit)};
        case SimAction::kMonitor: return {a.text};
        case SimAction::kPowerOff: case SimAction::kPowerOn: break;
    }
    return {};
}

bool renode_ready(std::string_view raw) {
    // "(monitor) ", "(blit) ", the name a script gave its machine: the prompt, and nothing after it.
    if (!raw.ends_with(") ")) return false;
    const size_t open = raw.rfind('(');
    if (open == std::string_view::npos || (open && raw[open - 1] != '\n' && raw[open - 1] != '\r')) return false;
    const std::string_view name = raw.substr(open + 1, raw.size() - open - 3);
    return !name.empty() && std::ranges::all_of(name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.'; });
}

std::string renode_answer(std::string_view raw, std::string_view command) {
    std::string s;
    for (const char c : raw)
        if (c != '\r') s += c;
    if (const size_t open = s.rfind('('); renode_ready(raw) && open != std::string::npos) s.resize(open);
    if (const size_t echo = command.empty() ? std::string::npos : s.find(command); echo != std::string::npos) s.erase(0, echo + command.size());
    return std::string(str_trim(s));
}

std::string renode_error(std::string_view answer) {
    static constexpr std::string_view kError = "There was an error executing command";
    const size_t at = answer.find(kError);
    if (at == std::string_view::npos) {
        for (const std::string_view w : {"No such command or device", "Could not tokenize", "Bad parameters", "Parameters did not match"})
            if (const size_t bad = answer.find(w); bad != std::string_view::npos) return std::string(str_trim(answer.substr(bad)));
        return {};
    }
    // (What follows the line that quotes the command.)
    const size_t line = answer.find('\n', at);
    return line == std::string_view::npos ? std::string(answer.substr(at)) : std::string(str_trim(answer.substr(line)));
}

SimHeard renode_heard(std::string_view answer) {
    SimHeard out;
    const size_t open = answer.find('<'), close = answer.rfind('>');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) return out;
    for (const std::string_view one : str_split(answer.substr(open + 1, close - open - 1), ' ')) {
        const size_t colon = one.find(':');
        if (colon == std::string_view::npos) continue;
        const size_t port = static_cast<size_t>(std::atoi(std::string(one.substr(0, colon)).c_str()));
        const char c = static_cast<char>(std::strtoul(std::string(one.substr(colon + 1)).c_str(), nullptr, 16));
        if (out.empty() || out.back().first != port) out.emplace_back(port, std::string());
        out.back().second += c;
    }
    return out;
}

std::string renode_version(std::string_view banner) {
    static constexpr std::string_view kWord = "version ";
    const size_t at = banner.find(kWord);
    if (at == std::string_view::npos) return {};
    std::string_view v = banner.substr(at + kWord.size());
    return std::string(v.substr(0, std::min(v.find_first_not_of("0123456789."), v.size())));
}

}  // namespace blit
