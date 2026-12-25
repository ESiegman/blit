// Bench instruments over SCPI: addresses and links (scpi.hpp).

#include "scpi.hpp"
#include "fsio.hpp"  // (errno_text)

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>

#include "base64.hpp"
#include "process.hpp"
#include "serial.hpp"

namespace blit {

namespace {

std::string upper(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    return out;
}

// A link over a pair of descriptors (the same one twice for a socket or a
// device): a line written, a line read with a timeout.
class FdLink : public ScpiLink {
public:
    FdLink(int in, int out, int timeout_ms, const std::atomic<bool>* quit, pid_t child = -1) : in_(in), out_(out), timeout_(timeout_ms), quit_(quit), child_(child) {}
    ~FdLink() override {
        if (out_ != in_ && out_ >= 0) ::close(out_);
        if (in_ >= 0) ::close(in_);
        if (child_ > 0) {
            ::kill(child_, SIGTERM);
            (void)process_wait(child_);  // (only reaped: it was told to go)
        }
    }
    bool send(const std::string& cmd, std::string* answer, std::string* why) override {
        const std::string line = cmd + "\n";
        for (size_t at = 0; at < line.size();) {
            const ssize_t n = ::write(out_, line.data() + at, line.size() - at);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
                if (quitting(why)) return false;
                pollfd p{out_, POLLOUT, 0};
                ::poll(&p, 1, 100);
                continue;
            }
            if (n <= 0) {
                *why = std::string("could not send: ") + errno_text(errno);
                closed_ = true;
                return false;
            }
            at += static_cast<size_t>(n);
        }
        if (!answer) return true;
        return read_line(answer, why);
    }
    bool read_block(const std::string& cmd, std::string* bytes, std::string* why) override {
        if (!send(cmd, nullptr, why)) return false;
        for (;;) {
            if (after_block_) got_.erase(0, got_.find_first_not_of("\r\n"));
            size_t begin = 0, size = 0;
            switch (scpi_block(got_, &begin, &size)) {
                case ScpiBlock::kNone: {
                    std::string text;
                    (void)read_line(&text, why);
                    *why = "it answered " + cmd + " with \"" + text.substr(0, 80) + "\", not a block of samples";
                    return false;
                }
                case ScpiBlock::kFound:
                    // (Each piece may take the timeout: a long record takes many times it.)
                    got_.reserve(begin + size);
                    while (got_.size() < begin + size)
                        if (!more(clock::now() + std::chrono::milliseconds(timeout_), why)) return false;
                    *bytes = got_.substr(begin, size);
                    got_.erase(0, begin + size);
                    after_block_ = true;
                    return true;
                case ScpiBlock::kMore:
                    if (!more(clock::now() + std::chrono::milliseconds(timeout_), why)) return false;
            }
        }
    }
    // A line read (its newline off), the timeout (or `ms`) at most.
    bool read_line(std::string* answer, std::string* why, int ms = 0) {
        const auto until = clock::now() + std::chrono::milliseconds(ms ? ms : timeout_);
        for (;;) {
            // (A block is followed by a newline, or two: they are not the next answer.)
            if (after_block_) got_.erase(0, got_.find_first_not_of("\r\n"));
            if (const size_t nl = got_.find('\n'); nl != std::string::npos) {
                *answer = got_.substr(0, nl);
                got_.erase(0, nl + 1);
                after_block_ = false;
                if (!answer->empty() && answer->back() == '\r') answer->pop_back();
                return true;
            }
            if (!more(until, why)) return false;
        }
    }
    bool closed() const override { return closed_; }

private:
    using clock = std::chrono::steady_clock;
    bool quitting(std::string* why) const {
        if (!quit_ || !quit_->load()) return false;
        *why = "stopped";
        return true;
    }
    // What has come added to got_, once something has.
    bool more(clock::time_point until, std::string* why) {
        for (;;) {
            if (quitting(why)) return false;
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - clock::now()).count();
            if (left <= 0) {
                *why = "no answer in " + std::to_string(timeout_ / 1000) + " s";
                return false;
            }
            pollfd p{in_, POLLIN, 0};
            if (::poll(&p, 1, static_cast<int>(quit_ ? std::min<i64>(left, 100) : left)) <= 0) continue;
            char buf[65536];
            const ssize_t n = ::read(in_, buf, sizeof buf);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (n <= 0) {
                *why = n == 0 ? "the instrument closed the connection" : std::string("could not read: ") + errno_text(errno);
                closed_ = true;
                return false;
            }
            got_.append(buf, static_cast<size_t>(n));
            return true;
        }
    }
    int in_, out_, timeout_;
    const std::atomic<bool>* quit_;
    pid_t child_;
    std::string got_;
    bool after_block_ = false;
    bool closed_ = false;
};

// PyVISA's helper: a line in, a line out ("!" and why when it failed; a
// block of bytes, asked with "#", in base64).
constexpr const char* kVisaHelper =
    "import sys, base64\n"
    "try:\n"
    "    import pyvisa\n"
    "except ImportError:\n"
    "    print('!PyVISA is not installed (pip install pyvisa pyvisa-py)', flush=True); sys.exit(3)\n"
    "try:\n"
    "    rm = pyvisa.ResourceManager(sys.argv[3] if len(sys.argv) > 3 else '')\n"
    "    inst = rm.open_resource(sys.argv[1]); inst.timeout = int(sys.argv[2])\n"
    "    inst.read_termination = '\\n'; inst.write_termination = '\\n'\n"
    "except Exception as e:\n"
    "    print('!' + str(e).replace('\\n', ' '), flush=True); sys.exit(2)\n"
    "def block(cmd):\n"
    "    inst.write(cmd); d = inst.read_raw()\n"
    "    while True:\n"
    "        at = d.find(b'#'); n = int(d[at + 1:at + 2] or b'0') if at >= 0 else 0\n"
    "        if at < 0 and d.endswith(b'\\n'): raise ValueError('it answered with text: ' + d.decode('latin-1').strip()[:80])\n"
    "        if n and len(d) >= at + 2 + n:\n"
    "            begin = at + 2 + n; size = int(d[at + 2:begin])\n"
    "            if len(d) >= begin + size: return d[begin:begin + size]\n"
    "        d += inst.read_raw()\n"
    "print('ready', flush=True)\n"
    "for line in sys.stdin:\n"
    "    q, cmd = line[0] == '?', line[1:].rstrip('\\n')\n"
    "    try:\n"
    "        if q: print('=' + inst.query(cmd).rstrip('\\r\\n'), flush=True)\n"
    "        elif line[0] == '#': print('=' + base64.b64encode(block(cmd)).decode(), flush=True)\n"
    "        else: inst.write(cmd); print('=', flush=True)\n"
    "    except Exception as e:\n"
    "        print('!' + str(e).replace('\\n', ' '), flush=True)\n";

class VisaLink : public ScpiLink {
public:
    explicit VisaLink(std::unique_ptr<FdLink> link) : link_(std::move(link)) {}
    bool send(const std::string& cmd, std::string* answer, std::string* why) override {
        std::string got;
        if (!told((answer ? "?" : "!") + cmd, &got, why)) return false;
        if (answer) *answer = got;
        return true;
    }
    bool read_block(const std::string& cmd, std::string* bytes, std::string* why) override {
        std::string got;
        if (!told("#" + cmd, &got, why)) return false;
        *bytes = from_base64(got);
        return true;
    }
    bool closed() const override { return link_->closed(); }  // (its helper gone)
    // Its first line: "ready", or why it could not open the instrument.
    bool ready(std::string* why) {
        std::string got;
        if (!link_->read_line(&got, why)) {
            if (why->starts_with("the instrument closed")) *why = "PyVISA's helper ended (is python3 there?)";
            return false;
        }
        if (got == "ready") return true;
        *why = !got.empty() && got[0] == '!' ? got.substr(1) : "PyVISA's helper said " + got;
        return false;
    }

private:
    // A line for the helper, and what it says after its "=".
    bool told(const std::string& line, std::string* got, std::string* why) {
        // (A block's samples come once PyVISA has them all: it has a timeout of its own for each piece.)
        if (!link_->send(line, nullptr, why) || !link_->read_line(got, why, line[0] == '#' ? 600'000 : 0)) return false;
        if (!got->empty() && got->front() == '!') {
            *why = got->substr(1);
            return false;
        }
        if (!got->empty()) got->erase(0, 1);
        return true;
    }
    std::unique_ptr<FdLink> link_;
};

}  // namespace

ScpiAddress scpi_address(std::string_view text, std::string* why) {
    ScpiAddress a;
    std::string t(text);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    if (t.empty()) {
        *why = "no address";
        return a;
    }
    if (t[0] == '/') {
        const size_t at = t.find('@');
        a.path = t.substr(0, at);
        if (at != std::string::npos) a.baud = std::atoi(t.c_str() + at + 1);
        a.kind = a.path.find("usbtmc") != std::string::npos ? ScpiAddress::kDevice : ScpiAddress::kSerial;
        if (a.baud <= 0) a.kind = ScpiAddress::kNone, *why = "not a speed after @";
        return a;
    }
    const std::string up = upper(t);
    if (up.find("::") != std::string::npos) {
        // TCPIP[n]::HOST::PORT::SOCKET: a socket, no VISA needed.
        if (up.starts_with("TCPIP") && up.ends_with("::SOCKET")) {
            const size_t h = t.find("::") + 2, p = t.find("::", h);
            const size_t s = p == std::string::npos ? std::string::npos : t.find("::", p + 2);
            if (p != std::string::npos && s != std::string::npos) {
                a.kind = ScpiAddress::kSocket, a.host = t.substr(h, p - h), a.port = std::atoi(t.c_str() + p + 2);
                return a;
            }
        }
        a.kind = ScpiAddress::kVisa, a.resource = t;
        return a;
    }
    // host or host:port
    const size_t colon = t.rfind(':');
    a.host = colon == std::string::npos ? t : t.substr(0, colon);
    if (colon != std::string::npos) a.port = std::atoi(t.c_str() + colon + 1);
    if (a.host.empty() || a.port <= 0 || a.port > 65535 || a.host.find_first_of(" /") != std::string::npos) {
        *why = "not an address: a host (and :port), /dev/usbtmc0, /dev/ttyUSB0@9600, or a VISA resource (USB0::...::INSTR)";
        return ScpiAddress{};
    }
    a.kind = ScpiAddress::kSocket;
    return a;
}

bool scpi_is_query(std::string_view cmd) {
    const size_t sp = cmd.find_first_of(" \t");
    const std::string_view head = cmd.substr(0, sp);
    return !head.empty() && head.back() == '?';
}

bool scpi_number(std::string_view answer, double* out) {
    std::string s(answer);
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (!(c == '+' || c == '-' || c == '.' || (c >= '0' && c <= '9'))) continue;
        if ((c == '+' || c == '-' || c == '.') && (i + 1 >= s.size() || (!(s[i + 1] >= '0' && s[i + 1] <= '9') && s[i + 1] != '.'))) continue;
        char* end = nullptr;
        const double v = std::strtod(s.c_str() + i, &end);
        if (end != s.c_str() + i) {
            *out = v;
            return true;
        }
    }
    return false;
}

ScpiBlock scpi_block(std::string_view got, size_t* begin, size_t* size) {
    const size_t hash = got.find('#');
    if (hash == std::string_view::npos || got.substr(0, hash).find('\n') != std::string_view::npos) return got.find('\n') == std::string_view::npos ? ScpiBlock::kMore : ScpiBlock::kNone;
    if (got.size() < hash + 2) return ScpiBlock::kMore;
    const char digits = got[hash + 1];
    if (digits < '1' || digits > '9') return ScpiBlock::kNone;  // (#0, its length not said: no scope here sends one)
    const size_t n = static_cast<size_t>(digits - '0');
    if (got.size() < hash + 2 + n) return ScpiBlock::kMore;
    size_t v = 0;
    for (const char c : got.substr(hash + 2, n)) {
        if (c < '0' || c > '9') return ScpiBlock::kNone;
        v = v * 10 + static_cast<size_t>(c - '0');
    }
    *begin = hash + 2 + n, *size = v;
    return ScpiBlock::kFound;
}

std::unique_ptr<ScpiLink> scpi_open(const ScpiAddress& a, int timeout_ms, std::string* why, const std::atomic<bool>* quit) {
    switch (a.kind) {
        case ScpiAddress::kSocket: {
            addrinfo hints{}, *found = nullptr;
            hints.ai_family = AF_UNSPEC, hints.ai_socktype = SOCK_STREAM;
            if (const int r = ::getaddrinfo(a.host.c_str(), std::to_string(a.port).c_str(), &hints, &found); r != 0) {
                *why = a.host + ": " + ::gai_strerror(r);
                return nullptr;
            }
            int fd = -1;
            std::string last;
            for (addrinfo* p = found; p && fd < 0; p = p->ai_next) {
                fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);  // (no SOCK_CLOEXEC on macOS: set after)
                if (fd < 0) continue;
                ::fcntl(fd, F_SETFD, FD_CLOEXEC);
                // (a connect that waits the timeout at most)
                ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
                const int one = 1;
                ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);  // (a command goes at once: a scope's stop is timed)
                int r = ::connect(fd, p->ai_addr, p->ai_addrlen);
                if (r != 0 && errno == EINPROGRESS) {
                    pollfd pf{fd, POLLOUT, 0};
                    int err = 0;
                    socklen_t len = sizeof err;
                    int ready = 0;
                    for (int left = timeout_ms; left > 0 && ready <= 0 && !(quit && quit->load()); left -= 100) ready = ::poll(&pf, 1, std::min(left, 100));
                    r = ready == 1 && ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0 ? 0 : -1;
                    if (r != 0) errno = err ? err : ETIMEDOUT;
                }
                if (r != 0) {
                    last = errno_text(errno);
                    ::close(fd);
                    fd = -1;
                }
            }
            ::freeaddrinfo(found);
            if (fd < 0) {
                *why = "could not connect to " + a.host + ":" + std::to_string(a.port) + (last.empty() ? std::string() : ": " + last);
                return nullptr;
            }
            return std::make_unique<FdLink>(fd, fd, timeout_ms, quit);
        }
        case ScpiAddress::kDevice: {
            const int fd = ::open(a.path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                *why = a.path + ": " + errno_text(errno);
                return nullptr;
            }
            return std::make_unique<FdLink>(fd, fd, timeout_ms, quit);
        }
        case ScpiAddress::kSerial: {
            SerialConfig c;
            c.baud = static_cast<u32>(a.baud);
            int fd = -1;
            if (!serial_open(a.path, c, &fd, why)) return nullptr;
            return std::make_unique<FdLink>(fd, fd, timeout_ms, quit);
        }
        case ScpiAddress::kVisa: {
            const char* python = std::getenv("BLIT_SCPI_PYTHON");
            const char* backend = std::getenv("BLIT_VISA_BACKEND");  // ("@py": pyvisa-py; empty: the system's VISA)
            ProcessSpec spec;
            spec.argv = {python && *python ? python : "python3", "-u", "-c", kVisaHelper, a.resource, std::to_string(timeout_ms)};
            if (backend && *backend) spec.argv.emplace_back(backend);
            spec.in = spec.out = Stdio::kPipe, spec.err = Stdio::kInherit;
            Process p;
            if (std::string e; !process_start(spec, &p, &e)) {
                *why = "python: " + e;
                return nullptr;
            }
            // (its first line: "ready", or why not; opening may take a while)
            auto link = std::make_unique<VisaLink>(std::make_unique<FdLink>(p.out, p.in, timeout_ms + 10000, quit, p.pid));
            if (!link->ready(why)) return nullptr;
            return link;
        }
        case ScpiAddress::kNone: break;
    }
    *why = "no address";
    return nullptr;
}

}  // namespace blit
