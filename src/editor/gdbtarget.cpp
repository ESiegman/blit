#include "gdbtarget.hpp"

#include <poll.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "gdbpacket.hpp"
#include "strutil.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

constexpr int kArm = 40, kRiscv = 243;
constexpr u32 kMost = 512;  // bytes an access (a small server's packets are of a few hundred)
constexpr const char* kRiscvNames[] = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
                                       "a6",   "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};

// (Servers do not agree on them: OpenOCD's "xPSR", Renode's "x10" and "R0".)
std::string one_name(std::string_view said) {
    std::string n = str_lower(said);
    if (n == "r13") return "sp";
    if (n == "r14") return "lr";
    if (n == "r15") return "pc";
    if (n == "fp") return "s0";
    if (n.size() > 1 && n.size() < 4 && n[0] == 'x' && n.find_first_not_of("0123456789", 1) == std::string::npos)
        if (const int i = std::atoi(n.c_str() + 1); i < 32) return kRiscvNames[i];
    return n;
}

struct Describe {
    const std::function<bool(const std::string&, std::string*)>& file;
    std::vector<GdbReg> out;
    u32 next = 0;
    int files = 0;

    void read(const std::string& name) {
        std::string text;
        if (++files > 32 || !file(name, &text)) return;
        walk(*xml_parse(text), false);
    }
    void walk(const XmlNode& at, bool system) {
        for (const auto& k : at.kids) {
            if (k->name == "include") {
                read(k->attr("href"));
            } else if (k->name == "reg") {
                GdbReg r;
                const std::string number = k->attr("regnum"), bits = k->attr("bitsize");
                if (!number.empty()) next = static_cast<u32>(std::strtoul(number.c_str(), nullptr, 0));
                r.number = next++, r.bits = static_cast<u32>(std::atoi(bits.c_str())), r.name = one_name(k->attr("name"));
                r.system = system || k->attr("group") == "csr";
                if (!r.name.empty() && r.bits) out.push_back(std::move(r));
            } else {
                walk(*k, system || k->attr("name").ends_with(".csr") || k->attr("name").ends_with(".virtual"));
            }
        }
    }
};

}  // namespace

std::vector<GdbReg> gdb_registers(const std::function<bool(const std::string& name, std::string* text)>& file) {
    Describe d{file, {}, 0, 0};
    d.read("target.xml");
    return std::move(d.out);
}

std::vector<GdbReg> gdb_registers_known(int elf_machine, bool wide) {
    std::vector<GdbReg> out;
    const u32 bits = wide ? 64 : 32;
    if (elf_machine == kArm) {
        for (u32 i = 0; i < 16; ++i) out.push_back({one_name("r" + std::to_string(i)), i, 32, false});
        out.push_back({"xpsr", 25, 32, false});  // (after the eight registers of a floating-point unit no chip has had for long)
    } else if (elf_machine == kRiscv) {
        for (u32 i = 0; i < 32; ++i) out.push_back({kRiscvNames[i], i, bits, false});
        out.push_back({"pc", 32, bits, false});
    }
    return out;
}

const GdbReg* GdbTarget::named(std::string_view name) const {
    const auto it = std::ranges::find(registers_, name, &GdbReg::name);
    return it == registers_.end() ? nullptr : &*it;
}

bool GdbTarget::packet(std::string* body, std::string* why, int ms) {
    for (const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000;;) {
        const GdbLink::Got got = link_.next(body, why, 50);
        if (got != GdbLink::kNone) return got == GdbLink::kPacket;
        const bool end = stop_ && *stop_;
        if (!end && now_ns() < until) continue;
        *why = end ? "stopped" : "the gdb server took too long to answer";
        return false;
    }
}

bool GdbTarget::ask(std::string_view body, std::string* answer, std::string* why, int ms) {
    if (!link_.send(gdb_packet(body), why)) return false;
    // What the program or the server prints, and a stop said unasked (Renode
    // greets with one, "S05"), are no answer to this.
    const auto other = [&] {
        if (answer->empty() || *answer == "OK") return false;
        const char c = (*answer)[0];
        return (c == 'O' && body[0] != 'q') || (body[0] != '?' && (c == 'T' || (c == 'S' && answer->size() == 3)));
    };
    do {
        if (!packet(answer, why, ms)) return false;
    } while (other());
    return true;
}

bool GdbTarget::connect(const std::function<bool()>& go_on, std::string* why) {
    for (;;) {
        std::string answer;
        // (A server that has not found its chip yet takes the connection and closes it.)
        if (link_.dial(why) && ask("qSupported:swbreak+;hwbreak+", &answer, why, 10000) && ask("?", &answer, why, 10000)) break;
        for (int i = 0; i < 5; ++i) {
            if (!go_on()) return false;
            ::poll(nullptr, 0, 40);
        }
    }
    why->clear();
    runs_ = false;
    return describe(why);
}

bool GdbTarget::describe(std::string* why) {
    bool alive = true;
    registers_ = gdb_registers([&](const std::string& name, std::string* text) {
        for (std::string answer; alive;) {
            char part[40];
            std::snprintf(part, sizeof part, ":%zx,3f0", text->size());
            if (!(alive = ask("qXfer:features:read:" + name + part, &answer, why))) return false;
            if (answer.empty() || (answer[0] != 'm' && answer[0] != 'l')) return false;
            text->append(answer, 1);
            if (answer[0] == 'l' || answer.size() == 1) return true;
            if (text->size() > (4u << 20)) return false;
        }
        return false;
    });
    if (!alive) return false;
    if (registers_.empty()) registers_ = gdb_registers_known(machine_, wide_);
    if (!named("pc")) return *why = "the gdb server does not say which of the processor's registers is its pc", false;
    // (Registers one by one, or, from a server that has no such packet, all of them.)
    std::string answer;
    char one[24];
    std::snprintf(one, sizeof one, "p%x", named("pc")->number);
    if (!ask(one, &answer, why)) return false;
    whole_ = answer.empty();
    return true;
}

bool GdbTarget::reg(const GdbReg& r, std::optional<u64>* value, std::string* why) {
    value->reset();
    std::string answer, bytes;
    if (whole_) {
        if (!ask("g", &answer, why)) return false;
        size_t at = 0;
        std::vector<const GdbReg*> all;
        for (const GdbReg& k : registers_) all.push_back(&k);
        std::ranges::sort(all, {}, &GdbReg::number);
        for (const GdbReg* k : all) {
            if (k->number == r.number) break;
            at += k->bits / 4;
        }
        // (Arm's xpsr as gdb takes it to be, behind eight registers of 12 bytes and a word.)
        if (machine_ == kArm && r.number == 25) at = 2 * (16 * 4 + 8 * 12 + 4);
        if (at + r.bits / 4 > answer.size()) return true;
        answer = answer.substr(at, r.bits / 4);
    } else {
        char one[24];
        std::snprintf(one, sizeof one, "p%x", r.number);
        if (!ask(one, &answer, why)) return false;
    }
    if (answer.size() < 2 || answer.size() > 16 || !gdb_unhex(answer, &bytes)) return true;  // ("E14", "xxxxxxxx")
    u64 v = 0;
    for (size_t i = 0; i < bytes.size(); ++i) v |= static_cast<u64>(static_cast<u8>(bytes[big_ ? bytes.size() - 1 - i : i])) << (8 * i);
    *value = v;
    return true;
}

bool GdbTarget::read(u64 at, u32 n, std::optional<std::string>* bytes, std::string* why) {
    bytes->reset();
    std::string all;
    while (all.size() < n) {
        const u32 k = std::min<u32>(n - static_cast<u32>(all.size()), kMost);
        char req[64];
        std::snprintf(req, sizeof req, "m%llx,%x", static_cast<unsigned long long>(at + all.size()), k);
        std::string answer, part;
        if (!ask(req, &answer, why)) return false;
        if (!gdb_unhex(answer, &part) || part.size() != k) return true;
        all += part;
    }
    *bytes = std::move(all);
    return true;
}

bool GdbTarget::monitor(const std::string& command, std::string* said, std::string* why) {
    said->clear();
    if (!link_.send(gdb_packet("qRcmd," + gdb_hex(command)), why)) return false;
    for (std::string answer, text;;) {
        if (!packet(&answer, why, 20000)) return false;  // (a reset may wait for the chip)
        if (answer == "OK") return true;
        if (answer.empty()) return *said = "the gdb server has no commands of its own", true;
        if (answer[0] == 'E') return *said = "\"" + command + "\" failed (" + answer + ")" + (said->empty() ? "" : ": " + *said), true;
        if (gdb_unhex(answer[0] == 'O' ? std::string_view(answer).substr(1) : std::string_view(answer), &text)) *said += text;
        if (answer[0] != 'O' && answer[0] != 'T' && answer[0] != 'S') return true;
    }
}

bool GdbTarget::breakpoint(u64 at, bool on, bool* set, std::string* why) {
    const auto it = std::ranges::find(breaks_, at, &std::pair<u64, char>::first);
    *set = it != breaks_.end();
    if (*set == on) return true;
    const auto told = [&](char kind, bool* ok) {
        char req[64];
        std::snprintf(req, sizeof req, "%c%c,%llx,%d", on ? 'Z' : 'z', kind, static_cast<unsigned long long>(at), code_);
        std::string answer;
        if (!ask(req, &answer, why, 5000)) return false;
        *ok = answer == "OK";
        return true;
    };
    bool ok = false;
    if (!on) {
        if (!told(it->second, &ok)) return false;
        breaks_.erase(it), *set = false;
        return true;
    }
    for (const char kind : {'1', '0'}) {
        if (!told(kind, &ok)) return false;
        if (ok) return breaks_.emplace_back(at, kind), *set = true;
    }
    return true;
}

GdbTarget::Ran GdbTarget::stopped(int ms, std::string* why) {
    for (const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000; runs_;) {
        const u64 now = now_ns();
        if (now >= until || (stop_ && *stop_)) return kRunning;
        std::string body;
        const GdbLink::Got got = link_.next(&body, why, static_cast<int>(std::min<u64>((until - now) / 1'000'000 + 1, 50)));
        if (got == GdbLink::kLost) return runs_ = false, kLost;
        if (got == GdbLink::kNone || body.empty()) continue;
        if (body[0] == 'T' || body[0] == 'S') signal_ = static_cast<int>(std::strtol(body.substr(1, 2).c_str(), nullptr, 16)), runs_ = false;
        else if (body[0] == 'W' || body[0] == 'X') return runs_ = false, kEnded;
        else if (body[0] == 'E') return *why = "the gdb server does not let the program run (" + body + ")", runs_ = false, kLost;
    }
    return kStopped;
}

GdbTarget::Ran GdbTarget::run(int ms, std::string* why) {
    if (!runs_ && !link_.send(gdb_packet("c"), why)) return kLost;
    runs_ = true;
    return stopped(ms, why);
}

GdbTarget::Ran GdbTarget::interrupt(std::string* why) {
    if (!runs_) return kStopped;
    if (!link_.send("\x03", why)) return kLost;
    const Ran r = stopped(5000, why);
    if (r == kRunning) *why = "the program does not stop";
    return r;
}

GdbTarget::Ran GdbTarget::step(std::string* why) {
    if (!link_.send(gdb_packet("s"), why)) return kLost;
    runs_ = true;
    const Ran r = stopped(5000, why);
    if (r == kRunning) *why = "the program does not take one step";
    return r;
}

void GdbTarget::let_go() {
    std::string no, answer;
    if (!link_.open()) return;
    stop_ = nullptr;  // (it is left as it was found, though all else has stopped)
    if (interrupt(&no) == kStopped) {
        bool set = false;
        while (!breaks_.empty() && breakpoint(breaks_.back().first, false, &set, &no)) {}
        if (link_.open() && link_.send(gdb_packet("D"), &no)) (void)link_.packet(&answer, &no, 1000);
    }
    breaks_.clear();
    link_.drop();
}

}  // namespace blit
