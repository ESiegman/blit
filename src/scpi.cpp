// Bench instruments over SCPI: addresses and links (scpi.hpp).

#include "scpi.hpp"
#include "fsio.hpp"  // (errno_text)

#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>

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
    FdLink(int in, int out, int timeout_ms, pid_t child = -1) : in_(in), out_(out), timeout_(timeout_ms), child_(child) {}
    ~FdLink() override {
        if (out_ != in_ && out_ >= 0) ::close(out_);
        if (in_ >= 0) ::close(in_);
        if (child_ > 0) {
            ::kill(child_, SIGTERM);
            ::waitpid(child_, nullptr, 0);
        }
    }
    bool send(const std::string& cmd, std::string* answer, std::string* why) override {
        const std::string line = cmd + "\n";
        for (size_t at = 0; at < line.size();) {
            const ssize_t n = ::write(out_, line.data() + at, line.size() - at);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
                pollfd p{out_, POLLOUT, 0};
                ::poll(&p, 1, 100);
                continue;
            }
            if (n <= 0) {
                *why = std::string("could not send: ") + errno_text(errno);
                return false;
            }
            at += static_cast<size_t>(n);
        }
        if (!answer) return true;
        return read_line(answer, why);
    }
    // A line read (its newline off), the timeout at most.
    bool read_line(std::string* answer, std::string* why) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_);
        for (;;) {
            if (const size_t nl = got_.find('\n'); nl != std::string::npos) {
                *answer = got_.substr(0, nl);
                got_.erase(0, nl + 1);
                if (!answer->empty() && answer->back() == '\r') answer->pop_back();
                return true;
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
            if (left <= 0) {
                *why = "no answer in " + std::to_string(timeout_ / 1000) + " s";
                return false;
            }
            pollfd p{in_, POLLIN, 0};
            if (::poll(&p, 1, static_cast<int>(left)) <= 0) continue;
            char buf[4096];
            const ssize_t n = ::read(in_, buf, sizeof buf);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (n <= 0) {
                *why = n == 0 ? "the instrument closed the connection" : std::string("could not read: ") + errno_text(errno);
                return false;
            }
            got_.append(buf, static_cast<size_t>(n));
        }
    }

private:
    int in_, out_, timeout_;
    pid_t child_;
    std::string got_;
};

// PyVISA's helper: a line in, a line out ("!" and why when it failed).
constexpr const char* kVisaHelper =
    "import sys\n"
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
    "print('ready', flush=True)\n"
    "for line in sys.stdin:\n"
    "    q, cmd = line[0] == '?', line[1:].rstrip('\\n')\n"
    "    try:\n"
    "        if q: print('=' + inst.query(cmd).rstrip('\\r\\n'), flush=True)\n"
    "        else: inst.write(cmd); print('=', flush=True)\n"
    "    except Exception as e:\n"
    "        print('!' + str(e).replace('\\n', ' '), flush=True)\n";

class VisaLink : public ScpiLink {
public:
    explicit VisaLink(std::unique_ptr<FdLink> link) : link_(std::move(link)) {}
    bool send(const std::string& cmd, std::string* answer, std::string* why) override {
        std::string got;
        if (!link_->send((answer ? "?" : "!") + cmd, &got, why)) return false;
        if (!got.empty() && got[0] == '!') {
            *why = got.substr(1);
            return false;
        }
        if (answer) *answer = got.empty() ? got : got.substr(1);
        return true;
    }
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

std::unique_ptr<ScpiLink> scpi_open(const ScpiAddress& a, int timeout_ms, std::string* why) {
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
                int r = ::connect(fd, p->ai_addr, p->ai_addrlen);
                if (r != 0 && errno == EINPROGRESS) {
                    pollfd pf{fd, POLLOUT, 0};
                    int err = 0;
                    socklen_t len = sizeof err;
                    r = ::poll(&pf, 1, timeout_ms) == 1 && ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0 ? 0 : -1;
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
            return std::make_unique<FdLink>(fd, fd, timeout_ms);
        }
        case ScpiAddress::kDevice: {
            const int fd = ::open(a.path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                *why = a.path + ": " + errno_text(errno);
                return nullptr;
            }
            return std::make_unique<FdLink>(fd, fd, timeout_ms);
        }
        case ScpiAddress::kSerial: {
            SerialConfig c;
            c.baud = static_cast<u32>(a.baud);
            int fd = -1;
            if (!serial_open(a.path, c, &fd, why)) return nullptr;
            return std::make_unique<FdLink>(fd, fd, timeout_ms);
        }
        case ScpiAddress::kVisa: {
            int to[2], from[2];
            if (::pipe(to) != 0 || ::pipe(from) != 0) {
                *why = std::string("pipe: ") + errno_text(errno);
                return nullptr;
            }
            const char* python = std::getenv("BLIT_SCPI_PYTHON");
            const std::string py = python && *python ? python : "python3";
            const std::string timeout = std::to_string(timeout_ms);
            const char* backend = std::getenv("BLIT_VISA_BACKEND");  // ("@py": pyvisa-py; empty: the system's VISA)
            const pid_t pid = ::fork();
            if (pid == 0) {
                ::dup2(to[0], 0), ::dup2(from[1], 1);
                ::close(to[0]), ::close(to[1]), ::close(from[0]), ::close(from[1]);
                if (backend && *backend)
                    ::execlp(py.c_str(), py.c_str(), "-u", "-c", kVisaHelper, a.resource.c_str(), timeout.c_str(), backend, static_cast<char*>(nullptr));
                else
                    ::execlp(py.c_str(), py.c_str(), "-u", "-c", kVisaHelper, a.resource.c_str(), timeout.c_str(), static_cast<char*>(nullptr));
                ::_exit(127);
            }
            ::close(to[0]), ::close(from[1]);
            if (pid < 0) {
                ::close(to[1]), ::close(from[0]);
                *why = std::string("fork: ") + errno_text(errno);
                return nullptr;
            }
            // (its first line: "ready", or why not; opening may take a while)
            auto link = std::make_unique<VisaLink>(std::make_unique<FdLink>(from[0], to[1], timeout_ms + 10000, pid));
            if (!link->ready(why)) return nullptr;
            return link;
        }
        case ScpiAddress::kNone: break;
    }
    *why = "no address";
    return nullptr;
}

}  // namespace blit
