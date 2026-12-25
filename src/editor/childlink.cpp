#include "childlink.hpp"

#if !defined(_WIN32)
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

namespace blit {

namespace {

constexpr size_t kErrorsKept = 4096;

void no_waiting(int fd) {
    if (fd >= 0) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
}

void close_fd(int& fd) {
    if (fd >= 0) ::close(fd);
    fd = -1;
}

bool for_now(int e) { return e == EINTR || would_block(e); }

}  // namespace

ChildLink::ChildLink() {
    ::signal(SIGPIPE, SIG_IGN);  // (a write to one that has gone fails, no more)
    if (!pipe_cloexec(wake_)) wake_[0] = wake_[1] = -1;  // (read() then looks around by itself)
    for (const int fd : wake_) no_waiting(fd);
}

ChildLink::~ChildLink() {
    shut();
    for (int& fd : wake_) close_fd(fd);
}

bool ChildLink::start(ProcessSpec spec, std::string* why) {
    spec.in = spec.out = spec.err = Stdio::kPipe;
    Process p;
    if (!process_start(spec, &p, why)) return false;
    {
        std::lock_guard lock(mu_);
        here_.pid = p.pid, here_.group = p.group;
        code_ = kProcessRunning;
    }
    begin(p.in, p.out, p.err);
    return true;
}

bool ChildLink::start(std::shared_ptr<Remote> conn, const std::vector<std::string>& argv, const std::string& cwd, RemoteProc how, std::string* why) {
    if (!conn->spawn(argv, cwd, {}, &how, why)) return false;
    {
        std::lock_guard lock(mu_);
        conn_ = std::move(conn);
        there_ = how.id;
        code_ = kProcessRunning;
    }
    begin(how.in, how.out, how.err);
    return true;
}

bool ChildLink::start_there(const std::string& dir, const std::vector<std::string>& argv, RemoteProc how, const std::string& what, const std::stop_token& stop) {
    std::string there, why;
    std::shared_ptr<Remote> c = remote_for(dir, &there, kRemoteWaitMs, stop);
    if (stop.stop_requested()) return false;
    if (!c) return add_error(remote_error(dir) + "\n"), false;
    if (!start(std::move(c), argv, there, std::move(how), &why)) return add_error("cannot start " + what + " there: " + why + "\n"), false;
    return true;
}

void ChildLink::join(int fd) { begin(fd, fd, -1); }

void ChildLink::begin(int in, int out, int err) {
    out_ = out, err_ = err;
    for (const int fd : {in, out, err}) no_waiting(fd);
    std::lock_guard lock(write_mu_);
    in_ = in;
    up_ = true, gone_ = false;
    write_waiting();  // (what is left, read()'s loop writes)
}

bool ChildLink::open() const {
    std::lock_guard lock(write_mu_);
    return up_;
}

// ---------------------------------------------------------------- what is written to it

void ChildLink::write_waiting() {
    while (!gone_ && in_ >= 0 && written_ < waiting_.size()) {
        const ssize_t k = ::write(in_, waiting_.data() + written_, waiting_.size() - written_);
        if (k > 0) written_ += static_cast<size_t>(k);
        else if (k < 0 && errno == EINTR) continue;
        else if (k < 0 && would_block(errno)) return;
        else gone_ = true;  // (it reads no more: what waits is dropped)
    }
    waiting_.clear();
    written_ = 0;
    if (closing_ && in_ != out_) close_fd(in_);
}

void ChildLink::write(std::string_view bytes) {
    std::lock_guard lock(write_mu_);
    if (closing_ || gone_) return;
    const bool behind = !up_ || !waiting_.empty();
    waiting_ += bytes;
    if (behind) return;  // (after what waits already)
    write_waiting();
    if (!waiting_.empty()) wake();
}

void ChildLink::close_in(bool now) {
    std::lock_guard lock(write_mu_);
    closing_ = true;
    if (now) waiting_.clear(), written_ = 0;
    if (up_) write_waiting();
}

void ChildLink::drain(int ms) {
    for (const i64 until = process_now_ms() + ms;;) {
        pollfd p{-1, POLLOUT, 0};
        {
            std::lock_guard lock(write_mu_);
            if (!up_) return;
            write_waiting();
            if (waiting_.empty()) return;
            p.fd = in_;
        }
        const i64 left = until - process_now_ms();
        if (left <= 0) return;
        ::poll(&p, 1, static_cast<int>(left));
    }
}

// ---------------------------------------------------------------- what it says

void ChildLink::wake() {
    const char byte = 1;
    if (wake_[1] >= 0) (void)!::write(wake_[1], &byte, 1);
}

void ChildLink::read(const std::stop_token& stop, const Ears& ears) {
    const std::stop_callback woken(stop, [this] { wake(); });
    char buf[65536];
    // (What it wrote as errors: false once there is no more.)
    const auto errs = [&] {
        const ssize_t k = ::read(err_, buf, sizeof buf);
        if (k <= 0) return k < 0 && for_now(errno);
        const std::string_view bytes{buf, static_cast<size_t>(k)};
        if (ears.err) ears.err(bytes);
        else add_error(bytes);
        return true;
    };
    // Its output, its errors, the wake, and its input while something waits
    // to be written (a descriptor of -1 is not looked at).
    pollfd fds[4] = {{out_, POLLIN, 0}, {err_, POLLIN, 0}, {wake_[0], POLLIN, 0}, {-1, POLLOUT, 0}};
    while (!stop.stop_requested()) {
        {
            std::lock_guard lock(write_mu_);
            fds[3].fd = waiting_.empty() ? -1 : in_;
        }
        int most = ears.due ? ears.due() : -1;
        if (wake_[0] < 0) most = most < 0 ? 100 : std::min(most, 100);
        const int r = ::poll(fds, 4, most);
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        if (fds[2].revents)
            while (::read(wake_[0], buf, sizeof buf) > 0) {}
        if (fds[3].revents) {
            std::lock_guard lock(write_mu_);
            write_waiting();
        }
        if (fds[1].revents && !errs()) fds[1].fd = -1;  // (its errors have ended: its output may not have)
        if (!fds[0].revents) continue;
        const ssize_t k = ::read(out_, buf, sizeof buf);
        if (k < 0 && for_now(errno)) continue;
        if (k <= 0) {
            // (Why it ended comes on another pipe, and may be a moment behind.)
            for (const i64 until = process_now_ms() + 100; fds[1].fd >= 0 && !stop.stop_requested();) {
                const i64 left = until - process_now_ms();
                if (left <= 0 || ::poll(&fds[1], 1, static_cast<int>(left)) <= 0 || !errs()) break;
            }
            break;
        }
        if (!ears.out({buf, static_cast<size_t>(k)})) break;
    }
}

std::string ChildLink::errors() const {
    std::lock_guard lock(mu_);
    return errors_;
}

void ChildLink::add_error(std::string_view text) {
    std::lock_guard lock(mu_);
    errors_ += text;
    if (errors_.size() > kErrorsKept) errors_.erase(0, errors_.size() - kErrorsKept);
}

void ChildLink::set_errors(std::string text) {
    std::lock_guard lock(mu_);
    errors_ = std::move(text);
}

// ---------------------------------------------------------------- its end

pid_t ChildLink::pid() const {
    std::lock_guard lock(mu_);
    return here_.pid;
}

void ChildLink::kill(int sig) {
    if (code_ != kProcessRunning) return;  // (its number may be another's by now)
    std::shared_ptr<Remote> c;
    u32 id;
    {
        std::lock_guard lock(mu_);
        process_kill(here_, sig);
        c = conn_, id = there_;
    }
    if (c && id) c->kill(id, sig);
}

void ChildLink::busy() {
    std::lock_guard lock(mu_);
    if (conn_ && there_) conn_->busy(there_);
}

int ChildLink::wait(int ms) {
    std::lock_guard one(wait_mu_);
    if (code_ != kProcessRunning) return code_;
    std::shared_ptr<Remote> c;
    Process p;
    u32 id;
    {
        std::lock_guard lock(mu_);
        p = here_, c = conn_, id = there_;
    }
    const int code = p.pid > 0 ? process_wait(p.pid, ms) : c && id ? c->wait(id, ms) : kProcessFailed;
    if (p.pid > 0 || id) code_ = code;
    return code;
}

bool ChildLink::lost() {
    {
        std::lock_guard lock(mu_);
        if (!conn_ || !there_) return false;
    }
    return wait(2000) == kProcessFailed;
}

int ChildLink::end(int asked_ms, int alone_ms) {
    return process_end_by([this](int ms) { return wait(ms); }, [this](int sig) { kill(sig); }, asked_ms, alone_ms);
}

void ChildLink::shut() {
    std::lock_guard lock(write_mu_);
    if (in_ != out_) close_fd(in_);
    in_ = -1;
    close_fd(out_), close_fd(err_);
    waiting_.clear(), written_ = 0;
    up_ = false;
}

}  // namespace blit

#endif
