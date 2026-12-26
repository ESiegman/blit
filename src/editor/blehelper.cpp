// blit's BLE helper (blehelper.hpp): the script, and its process.
#include "blehelper.hpp"

#include <csignal>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <utility>

#include <sys/wait.h>
#include <unistd.h>

#include "fsio.hpp"
#include "paths.hpp"
#include "process.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

constexpr const char* kHelper = R"PY(# blit_ble: a BLE device scanned for, or connected to, through bleak (blit's
# blehelper.cpp starts it). Out: a JSON object a line. In (when connected):
# "read H", "write H HEX", "writenr H HEX", "notify H", "stop H", "quit",
# a line each (H: a characteristic's handle).
import asyncio
import json
import sys
import time


def say(**kw):
    sys.stdout.write(json.dumps(kw) + "\n")
    sys.stdout.flush()


try:
    from bleak import BleakClient, BleakScanner
except ImportError as e:
    say(error="bleak is not installed: " + str(e))
    sys.exit(3)


async def scan(seconds):
    found = await BleakScanner.discover(timeout=seconds, return_adv=True)
    for addr, (dev, adv) in found.items():
        say(device=addr, name=adv.local_name or dev.name or "", rssi=adv.rssi,
            services=list(adv.service_uuids or []),
            manufacturer={str(k): v.hex() for k, v in (adv.manufacturer_data or {}).items()})
    say(done=True)


async def lines():
    loop = asyncio.get_running_loop()
    reader = asyncio.StreamReader()
    await loop.connect_read_pipe(lambda: asyncio.StreamReaderProtocol(reader), sys.stdin)
    while True:
        line = await reader.readline()
        if not line:
            return
        yield line.decode().strip()


# How many bytes a write without a response takes. The link's own size is
# agreed on just after it is up: SMP's characteristic, a whole firmware sent
# through it, waits for that a moment (20 is what it has before).
async def room(c):
    n = getattr(c, "max_write_without_response_size", 0)
    if c.uuid.startswith("da2e7828"):
        for _ in range(20):
            if n > 20:
                break
            await asyncio.sleep(0.05)
            n = getattr(c, "max_write_without_response_size", 0)
    return n


async def connect(addr):
    gone = asyncio.Event()
    async with BleakClient(addr, disconnected_callback=lambda c: gone.set()) as client:
        services = []
        chars = {}
        for s in client.services:
            cs = []
            for c in s.characteristics:
                chars[c.handle] = c
                cs.append({"uuid": c.uuid, "handle": c.handle, "description": c.description, "properties": list(c.properties), "room": await room(c)})
            services.append({"uuid": s.uuid, "handle": s.handle, "description": s.description, "chars": cs})
        say(connected=addr, mtu=client.mtu_size, services=services)

        def notified(h):
            return lambda _c, data: say(value=h, hex=bytes(data).hex(), t=time.time())

        async def commands():
            async for line in lines():
                words = line.split()
                if not words:
                    continue
                if words[0] == "quit":
                    return
                try:
                    h = int(words[1])
                    c = chars[h]
                    if words[0] == "read":
                        say(read=h, hex=bytes(await client.read_gatt_char(c)).hex())
                    elif words[0] in ("write", "writenr"):
                        await client.write_gatt_char(c, bytes.fromhex(words[2] if len(words) > 2 else ""), response=words[0] == "write")
                        say(wrote=h)
                    elif words[0] == "notify":
                        await client.start_notify(c, notified(h))
                        say(notifying=h)
                    elif words[0] == "stop":
                        await client.stop_notify(c)
                        say(stopped=h)
                except Exception as e:
                    say(error=str(e) or type(e).__name__, handle=int(words[1]) if len(words) > 1 and words[1].isdigit() else None)

        done, _ = await asyncio.wait([asyncio.create_task(commands()), asyncio.create_task(gone.wait())], return_when=asyncio.FIRST_COMPLETED)
        if gone.is_set():
            say(disconnected=True)


def main():
    try:
        if sys.argv[1] == "scan":
            asyncio.run(scan(float(sys.argv[2]) if len(sys.argv) > 2 else 5.0))
        else:
            asyncio.run(connect(sys.argv[2]))
    except Exception as e:
        say(error=str(e) or type(e).__name__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
)PY";

constexpr const char* kRequirements = "bleak==3.1.0\n";

// The Python with bleak: blit's venv's (BLIT_BLE_PYTHON, for the tests: another).
std::string helper_python(const std::string& home) {
    if (const char* p = std::getenv("BLIT_BLE_PYTHON"); p && *p) return p;
    return home + "/.local/share/blit/venvs/blit-ble/bin/python3";
}

}  // namespace

std::string ble_helper(BleHelperAt* at, bool* missing) {
    *missing = false;
    const char* home = std::getenv("HOME");
    if (!home || !*home) return "Cannot write the BLE helper: no HOME";
    at->dir = std::string(home) + "/.local/share/blit/ble";
    at->script = at->dir + "/blit_ble.py";
    at->python = helper_python(home);
    std::string why;
    if (!fs_mkdirs(at->dir, &why) || !fs_write(at->script, kHelper, &why) || !fs_write(at->dir + "/requirements.txt", kRequirements, &why)) return "Cannot write the BLE helper: " + why;
    if (!is_program(at->python)) {
        *missing = true;
        return "The BLE helper's Python package is not installed (bleak: blit offers to install it)";
    }
    return {};
}

struct BleHelper::Shared {
    std::mutex mu;
    pid_t pid = -1;
    std::deque<std::string> got;  // (its lines, not yet taken)
    bool posted = false, ended = false;
    int code = 0;
    std::function<void()> notify;
};

std::unique_ptr<BleHelper> BleHelper::connect(const BleHelperAt& at, const std::string& addr, std::function<void()> notify, std::string* why) {
    ProcessSpec spec;
    spec.argv = {at.python, "-u", at.script, "connect", addr};
    spec.in = spec.out = Stdio::kPipe, spec.err = Stdio::kInherit;
    Process p;
    if (!process_start(spec, &p, why)) return nullptr;
    std::unique_ptr<BleHelper> h(new BleHelper);
    h->s_ = std::make_shared<Shared>();
    h->s_->pid = p.pid, h->s_->notify = std::move(notify);
    h->to_ = p.in;
    h->reader_ = thread_start([s = h->s_, fd = p.out] {
        std::string buf;
        char chunk[4096];
        for (;;) {
            const ssize_t n = ::read(fd, chunk, sizeof chunk);
            if (n < 0 && errno == EINTR) continue;
            int status = 0;
            pid_t pid = -1;
            if (n <= 0) {  // (it has closed its output: about to end)
                {
                    std::lock_guard l(s->mu);
                    pid = s->pid;
                }
                if (::waitpid(pid, &status, 0) != pid) pid = -1;
            }
            bool post = false;
            {
                std::lock_guard l(s->mu);
                if (n > 0) {
                    buf.append(chunk, static_cast<size_t>(n));
                    for (size_t nl; (nl = buf.find('\n')) != std::string::npos;) s->got.push_back(buf.substr(0, nl)), buf.erase(0, nl + 1);
                } else {
                    if (pid > 0) s->code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
                    s->pid = -1, s->ended = true;
                }
                post = !s->posted;
                s->posted = true;
            }
            if (post) s->notify();
            if (n <= 0) break;
        }
        ::close(fd);
    });
    return h;
}

BleHelper::~BleHelper() { end(); }

void BleHelper::end() {
    if (to_ >= 0) {
        (void)!::write(to_, "quit\n", 5);
        ::close(to_);
        to_ = -1;
    }
    if (!reader_.joinable()) return;
    for (const int sig : {SIGTERM, SIGKILL}) {
        for (int i = 0; i < 20 && !ended(); ++i) ::usleep(50000);
        std::lock_guard l(s_->mu);
        if (s_->pid > 0) ::kill(s_->pid, sig);
    }
    reader_.join();
}

bool BleHelper::send(const std::string& line) {
    const std::string l = line + "\n";
    return to_ >= 0 && ::write(to_, l.data(), l.size()) == static_cast<ssize_t>(l.size());
}

BleHelper::Look BleHelper::take() {
    std::lock_guard l(s_->mu);
    s_->posted = false;
    return {std::exchange(s_->got, {}), s_->ended, s_->code};
}

bool BleHelper::waiting() const {
    std::lock_guard l(s_->mu);
    return s_->posted;
}

bool BleHelper::ended() const {
    std::lock_guard l(s_->mu);
    return s_->ended;
}

}  // namespace blit
