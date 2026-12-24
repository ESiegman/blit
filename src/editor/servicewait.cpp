// A service waited for until it answers (servicewait.hpp).
#include "servicewait.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "engine.hpp"
#include "missing.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr int kEveryMs = 150;       // how often it is asked
constexpr int kEverySlowMs = 1000;  // and once it has been a while
constexpr u32 kAskMs = 5000;        // the longest one question takes

bool connects(int family, const sockaddr* to, socklen_t len, int ms) {
    const int fd = ::socket(family, SOCK_STREAM, 0);
    if (fd < 0) return false;
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(fd, F_SETFL, O_NONBLOCK);
    bool ok = ::connect(fd, to, len) == 0;
    if (!ok && errno == EINPROGRESS) {
        pollfd p{fd, POLLOUT, 0};
        int why = 0;
        socklen_t n = sizeof why;
        ok = ::poll(&p, 1, ms) == 1 && ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &why, &n) == 0 && why == 0;
    }
    ::close(fd);
    return ok;
}

// On another machine: with what it has (netcat, bash, else curl, which
// says 7 when nothing listens).
std::string port_question(int port) {
    const std::string p = std::to_string(port);
    return "if command -v nc >/dev/null 2>&1; then nc -z 127.0.0.1 " + p + " || nc -z ::1 " + p + "; elif command -v bash >/dev/null 2>&1; then bash -c '(: </dev/tcp/127.0.0.1/" + p + ") || (: </dev/tcp/::1/" + p +
           ")'; else curl -s -o /dev/null --max-time 2 http://localhost:" + p + "/; [ $? -ne 7 ]; fi";
}

}  // namespace

bool port_answers(int port, int ms) {
    if (port <= 0 || port > 65535) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<u16>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connects(AF_INET, reinterpret_cast<const sockaddr*>(&a), sizeof a, ms)) return true;
    sockaddr_in6 b{};
    b.sin6_family = AF_INET6;
    b.sin6_port = htons(static_cast<u16>(port));
    b.sin6_addr = in6addr_loopback;
    return connects(AF_INET6, reinterpret_cast<const sockaddr*>(&b), sizeof b, ms);
}

struct ServiceWait::Shared {
    ServiceReady ready;
    std::string root, host, there;
    std::vector<std::string> vars;
    std::function<void()> notify;  // (mu)
    mutable std::mutex mu;
    std::condition_variable cv;
    bool leave = false, answered = false;  // (mu)
    std::string problem;                   // (mu)

    bool pause(int ms) {
        std::unique_lock lock(mu);
        return !cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return leave; });
    }
    bool run_ok(std::vector<std::string> argv) {
        EngineSpec es;
        es.host = host;
        const std::string program = argv.front();
        es.argv = std::move(argv);
        es.cwd = there;
        es.env = vars;
        es.timeout_ms = kAskMs;
        std::mutex m;
        EngineExit ex;
        const std::shared_ptr<Engine> e = Engine::run(std::move(es), [](std::string_view, Engine::Stream) {}, [&](const EngineExit& x) {
            std::lock_guard l(m);
            ex = x;
        });
        while (!e->wait(50)) {
            std::lock_guard lock(mu);
            if (leave) e->cancel();
        }
        std::lock_guard l(m);
        if (!ex.started && ex.error.empty()) {
            std::lock_guard lock(mu);
            problem = not_installed(program, host);
        }
        return ex.started && ex.code == 0;
    }
    bool asked() {
        if (ready.port && !(host.empty() ? port_answers(ready.port) : run_ok({"/bin/sh", "-c", port_question(ready.port)}))) return false;
        if (!ready.file.empty()) {
            const std::string path = ready.file.starts_with('/') ? ready.file : there + "/" + ready.file;
            if (host.empty() ? ::access(path.c_str(), F_OK) != 0 : !run_ok({"/bin/sh", "-c", "[ -e \"$1\" ]", "sh", path})) return false;
        }
        if (!ready.url.empty()) {
            if (Engine::which(host, "curl").empty()) {
                std::lock_guard lock(mu);
                problem = not_installed("curl", host);
                return false;
            }
            // (Its certificate is its own while it is developed: not looked at.)
            if (!run_ok({"curl", "-fsSk", "-o", "/dev/null", "--max-time", "4", "--url", ready.url})) return false;
        }
        return ready.command.empty() || run_ok({"/bin/sh", "-c", ready.command});
    }
    void run() {
        bool yes = false;
        for (u32 waited = 0, told = 0;; waited += kEveryMs) {
            if (!yes) yes = asked();
            {
                std::lock_guard lock(mu);
                if (leave) return;
                const bool fresh = yes && !answered;
                answered = yes;
                // (Told about once a second even so: whoever waits gives up after a while.)
                const bool still = waited - told >= 1000 || waited >= 60'000;
                if (still) told = waited;
                if (notify && (fresh || still || !ready.output.empty() || !problem.empty())) notify();
                if (yes && ready.output.empty()) return;
            }
            if (!pause(waited < 60'000 ? kEveryMs : kEverySlowMs)) return;
        }
    }
};

ServiceWait::ServiceWait(ServiceReady ready, std::string root, std::vector<std::string> vars, std::function<void()> notify) : s_(std::make_shared<Shared>()) {
    s_->ready = std::move(ready);
    if (!split_remote(root, &s_->host, &s_->there)) s_->there = root;
    s_->root = std::move(root);
    s_->vars = std::move(vars);
    s_->notify = std::move(notify);
    std::thread([s = s_] { s->run(); }).detach();
}

ServiceWait::~ServiceWait() {
    {
        std::lock_guard lock(s_->mu);
        s_->leave = true;
        s_->notify = nullptr;
    }
    s_->cv.notify_all();
}

bool ServiceWait::answers() const {
    std::lock_guard lock(s_->mu);
    return s_->answered;
}

std::string ServiceWait::problem() const {
    std::lock_guard lock(s_->mu);
    return s_->problem;
}

std::string ready_words(const ServiceReady& r) {
    std::string out;
    const auto add = [&](const std::string& s) { out += (out.empty() ? "" : ", ") + s; };
    if (r.port) add("port " + std::to_string(r.port));
    if (!r.url.empty()) add(r.url);
    if (!r.file.empty()) add(r.file);
    if (!r.command.empty()) add(r.command);
    if (!r.output.empty()) add("\"" + r.output + "\" in its output");
    return out;
}

}  // namespace blit
