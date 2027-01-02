// A board farm's boards (farm.hpp): what labgrid-client 26.1 printed for a
// farm made here (a coordinator and an exporter of its own, names made up),
// and what jmp 0.9 writes for boards made with its own classes, read; what
// each board can be asked for, and the commands that ask it.
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "farm.hpp"
#include "missing.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

constexpr const char* kLabgrid = R"x(== blit me
vm/dev
== blit places
Place 'linux-gw':
  matches:
    labhost/bench2/*
  acquired: None
  acquired resources:
  created: 2026-12-23 21:22:17.942034
  changed: 2026-12-23 21:22:18.666376
Place 'nucleo-1':
  aliases: left
  comment: on the left shelf
  tags: arch=arm, board=nucleo-h743zi
  matches:
    labhost/bench1/*
  acquired: vm/dev
  acquired resources:
    labhost/bench1/NetworkPowerPort/NetworkPowerPort
    labhost/bench1/NetworkSerialPort/NetworkSerialPort
  created: 2026-12-23 21:22:17.258370
  changed: 2026-12-23 21:40:55.025474
Place 'nucleo-2':
  tags: arch=arm, board=nucleo-h743zi
  matches:
  acquired: lab-pc/dana
  acquired resources:
  created: 2026-12-23 21:22:17.585976
  changed: 2026-12-23 21:22:20.294087
Place 'nucleo-3':
  matches:
  acquired: None
  acquired resources:
  created: 2026-12-23 21:22:17.585976
  changed: 2026-12-23 21:22:20.294087
  reservation: 5L2DJ5M6KS
== blit reservations
Reservation 'GSWD3HVHAP':
  owner: vm/dev
  id:    GSWD3HVHAP
  state: waiting
  filters:
    main: name=nucleo-2
  created: 2026-12-23 21:40:55.469790
  timeout: 2026-12-23 21:41:55.469790
Reservation '5L2DJ5M6KS':
  owner: lab-pc/dana
  id:    5L2DJ5M6KS
  state: allocated
  filters:
    main: name=nucleo-3
  allocations:
    main: nucleo-3
  created: 2026-12-23 21:40:55.469790
  timeout: 2026-12-23 21:41:55.469790
)x";
constexpr const char* kLabgridAway = R"x(== blit me
vm/dev
== blit places
ERROR     ClientSession: coordinator is unavailable: failed to connect to all addresses; last error: UNKNOWN: ipv4:127.0.0.1:1: Failed to connect to remote host: Connection refused
Server error: Error: Could not connect to coordinator
)x";
constexpr const char* kJumpstarter = R"x({
    "exporters": [
        {
            "namespace": "lab",
            "name": "imx8-01",
            "labels": {
                "board": "imx8mp",
                "rack": "3"
            },
            "online": true,
            "lease": {
                "namespace": "lab",
                "name": "0193-aa",
                "selector": "",
                "exporter_name": null,
                "tags": {},
                "duration": 7200.0,
                "effective_duration": null,
                "begin_time": "2026-12-23T14:00:00-05:00",
                "client": "dev-one",
                "exporter": "imx8-01",
                "conditions": [
                    {
                        "type": "Ready",
                        "status": "True",
                        "reason": "Ready"
                    }
                ],
                "effective_begin_time": "2026-12-23T14:00:00-05:00",
                "effective_end_time": null,
                "deprecated_labels": {}
            },
            "deprecated_labels": {}
        },
        {
            "namespace": "lab",
            "name": "rpi4-02",
            "labels": {
                "board": "rpi4"
            },
            "online": true,
            "lease": {
                "namespace": "lab",
                "name": "0193-bb",
                "selector": "",
                "exporter_name": null,
                "tags": {},
                "duration": 7200.0,
                "effective_duration": null,
                "begin_time": "2026-12-23T14:00:00-05:00",
                "client": "dana",
                "exporter": "rpi4-02",
                "conditions": [
                    {
                        "type": "Ready",
                        "status": "True",
                        "reason": "Ready"
                    }
                ],
                "effective_begin_time": "2026-12-23T14:00:00-05:00",
                "effective_end_time": null,
                "deprecated_labels": {}
            },
            "deprecated_labels": {}
        },
        {
            "namespace": "lab",
            "name": "rpi4-03",
            "labels": {
                "board": "rpi4"
            },
            "online": false,
            "lease": null,
            "deprecated_labels": {}
        },
        {
            "namespace": "lab",
            "name": "stm32-04",
            "labels": {
                "board": "nucleo-g474"
            },
            "online": true,
            "lease": null,
            "deprecated_labels": {}
        }
    ]
}
{
    "leases": [
        {
            "namespace": "lab",
            "name": "0193-aa",
            "selector": "",
            "exporter_name": null,
            "tags": {},
            "duration": 7200.0,
            "effective_duration": null,
            "begin_time": "2026-12-23T14:00:00-05:00",
            "client": "dev-one",
            "exporter": "imx8-01",
            "conditions": [
                {
                    "type": "Ready",
                    "status": "True",
                    "reason": "Ready"
                }
            ],
            "effective_begin_time": "2026-12-23T14:00:00-05:00",
            "effective_end_time": null,
            "deprecated_labels": {}
        },
        {
            "namespace": "lab",
            "name": "0193-cc",
            "selector": "",
            "exporter_name": "rpi4-02",
            "tags": {},
            "duration": 7200.0,
            "effective_duration": null,
            "begin_time": null,
            "client": "dev-one",
            "exporter": "",
            "conditions": [
                {
                    "type": "Ready",
                    "status": "False",
                    "reason": "Ready"
                }
            ],
            "effective_begin_time": null,
            "effective_end_time": null,
            "deprecated_labels": {}
        }
    ]
}
)x";
constexpr const char* kDrivers = R"x(Usage: j [OPTIONS] COMMAND [ARGS]...

  Generic composite device

Options:
  --log-level [DEBUG|INFO|WARNING|ERROR|CRITICAL]
                                  Set the log level
  --help                          Show this message and exit.

Commands:
  power    Generic power
  serial   Serial port client
  storage  Software-defined flasher interface
           (over the network)
  tftp     TFTP server
)x";

std::string said(const FarmKind& kind, const char* out) {
    std::vector<FarmBoard> boards;
    std::string why, s;
    if (!kind.read(out, &boards, &why)) return "why: " + why;
    for (const FarmBoard& b : boards) {
        s += b.name;
        for (const std::string& a : b.aliases) s += "/" + a;
        s += b.hold == FarmBoard::kFree ? " free" : b.hold == FarmBoard::kMine ? " mine" : b.hold == FarmBoard::kKept ? " kept " + b.who : " " + b.who;
        if (!b.lease.empty()) s += " lease " + b.lease;
        if (!b.queued.empty()) s += " queued " + b.queued;
        if (b.until) s += " until " + std::to_string(b.until);
        for (const std::string& p : b.parts) s += " " + p;
        s += (b.online ? "" : " away") + (b.tags.empty() ? std::string() : " [" + b.tags + "]") + (b.comment.empty() ? "" : " (" + b.comment + ")") + "\n";
    }
    return s;
}
FarmBoard board(const FarmKind& kind, const char* out, const char* name) {
    std::vector<FarmBoard> boards;
    std::string why;
    kind.read(out, &boards, &why);
    for (FarmBoard& b : boards)
        if (b.name == name) return b;
    return {};
}
std::string does(const FarmKind& kind, const FarmBoard& b) {
    std::string s;
    for (const FarmDo d : farm_does(kind, b, {})) s += (s.empty() ? "" : ", ") + std::string(farm_do_title(d));
    return s;
}

}  // namespace

int main() {
    ::setenv("TZ", "UTC", 1);
    ::tzset();
    const FarmKind &lab = kFarmLabgrid, &jmp = kFarmJumpstarter;
    check("Labgrid's places", said(lab, kLabgrid),
          "linux-gw free\nnucleo-1/left mine NetworkPowerPort NetworkSerialPort [arch=arm, board=nucleo-h743zi] (on the left shelf)\nnucleo-2 lab-pc/dana queued GSWD3HVHAP [arch=arm, board=nucleo-h743zi]\n"
          "nucleo-3 kept lab-pc/dana lease 5L2DJ5M6KS\n");
    check("no coordinator", said(lab, kLabgridAway), "why: Server error: Error: Could not connect to coordinator");
    check("nothing said", said(lab, ""), "why: labgrid-client said nothing");
    check("no places", said(lab, "== blit me\na/b\n== blit places\n== blit reservations\n"), "");
    check("Jumpstarter's exporters", said(jmp, kJumpstarter),
          "imx8-01 mine lease 0193-aa until 1798059600 [board=imx8mp, rack=3]\nrpi4-02 dana lease 0193-bb queued 0193-cc until 1798059600 [board=rpi4]\nrpi4-03 free away [board=rpi4]\nstm32-04 free [board=nucleo-g474]\n");
    check("no login", said(jmp, "Error: no client config\n"), "why: Error: no client config");

    const FarmBoard mine = board(lab, kLabgrid, "nucleo-1"), others = board(lab, kLabgrid, "nucleo-2"), free = board(lab, kLabgrid, "linux-gw"), kept = board(lab, kLabgrid, "nucleo-3");
    check("one that is mine", does(lab, mine), "Release it, Open its console, Open a shell on it, Switch its power on, Switch its power off, Switch its power off and on, Write firmware to it\xE2\x80\xA6");
    check("another's, in line for it", does(lab, others), "Leave the line for it");
    check("one kept for another", does(lab, kept), "Wait in line for it");
    check("a free one", does(lab, free), "Reserve it");
    FarmSettings at;
    at.coordinator = "lab.example:20408";
    check("its commands", lab.command(mine, FarmDo::kPowerCycle, at, {}, {}), "labgrid-client -x lab.example:20408 -p nucleo-1 power cycle");
    check("released", lab.command(mine, FarmDo::kRelease, {}, {}, {}), "labgrid-client -p nucleo-1 release");
    check("waited for", lab.command(kept, FarmDo::kWait, {}, {}, {}),
          "eval \"$(labgrid-client reserve --shell 'name=nucleo-3')\" && export LG_TOKEN && labgrid-client wait \"$LG_TOKEN\" && labgrid-client -p nucleo-3 acquire");
    check("the line left", lab.command(others, FarmDo::kUnwait, {}, {}, {}), "labgrid-client cancel-reservation GSWD3HVHAP");
    FarmBoard odd = mine;
    odd.name = "a b;c";
    check("a name for sh", lab.command(odd, FarmDo::kWrite, {}, {}, "/x/f w.elf"), "labgrid-client -p 'a b;c' bootstrap '/x/f w.elf'");

    const FarmBoard leased = board(jmp, kJumpstarter, "imx8-01"), idle = board(jmp, kJumpstarter, "stm32-04");
    check("a lease's commands", jmp.command(leased, FarmDo::kPowerCycle, {}, {}, {}), "jmp shell --lease 0193-aa -- j power cycle");
    check("a lease", jmp.command(idle, FarmDo::kReserve, {.coordinator = {}, .minutes = 45}, {}, {}), "jmp create lease --name stm32-04 --duration 45m -o name");
    check("firmware", jmp.command(leased, FarmDo::kWrite, {}, "storage", "fw.bin"), "jmp shell --lease 0193-aa -- j storage flash fw.bin");
    std::string parts;
    for (const std::string& p : jmp.parts_read(kDrivers)) parts += p + " ";
    check("what may write it", parts, "storage tftp ");

    check("until", farm_until(1798059600, 1798050000) + "; " + farm_until(1798059600, 1797950000) + "; " + farm_until(5, 9) + "; " + farm_until(0, 9), "until 21:00; until Dec 23, 21:00; ended; ");
    std::vector<FarmSeen> farms{{&lab, true, true, false, {}, {}}, {&jmp, false, true, false, {}, {}}};
    std::string why;
    lab.read(kLabgrid, &farms[0].boards, &why);
    const FarmPage p = farm_page(farms, 1798050000);
    check("the tab", p.text.substr(p.text.find('\n') + 1),
          "\nLabgrid\n  linux-gw         free\n  nucleo-1 (left)  yours                                arch=arm, board=nucleo-h743zi  on the left shelf\n"
          "  nucleo-2         lab-pc/dana has it, you are in line  arch=arm, board=nucleo-h743zi\n  nucleo-3         kept for lab-pc/dana\n\nJumpstarter: " + not_installed_quiet("jmp", "") + "\n");
    farms[0].boards.clear(), farms[0].why = "Could not connect";
    check("a farm that is away", farm_page(farms, 0).text.find("Labgrid\n  Could not connect\n") != std::string::npos ? "said" : "", "said");
    if (!failed) std::printf("farm: all good\n");
    return failed ? 1 : 0;
}
