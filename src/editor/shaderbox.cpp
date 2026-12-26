// blit's end of the program a shader runs in (shaderbox.hpp): a thread that
// reads its answers, and kills it when one is overdue.
#include "shaderbox.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <thread>

#include "process.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"

namespace blit {

std::string shader_field(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c != '\r') out += c;
    }
    return out;
}

std::string shader_unfield(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) ++i, out += s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' : s[i];
        else out += s[i];
    }
    return out;
}

namespace {
constexpr i64 kStartMs = 30'000;  // to find the GPU and say its name
}  // namespace

struct ShaderBox::Shared {
    Hooks hooks;
    std::mutex m;  // (hooks not called once stopped; the pipes not closed while written to)
    Process p;
    int wake[2] = {-1, -1};
    std::atomic<i64> until = 0;  // when an answer is overdue (process_now_ms's clock; 0: none is waited for)
    std::atomic<bool> stop = false;

    ~Shared() {
        for (const int fd : {p.in, p.out, wake[0], wake[1]})
            if (fd >= 0) ::close(fd);
    }
    void read();
};

void ShaderBox::Shared::read() {
    std::string held;
    bool hung = false;
    for (;;) {
        const i64 due = until;
        const int wait = due ? static_cast<int>(std::max<i64>(0, due - process_now_ms())) : -1;
        pollfd f[2] = {{p.out, POLLIN, 0}, {wake[0], POLLIN, 0}};
        const int n = ::poll(f, 2, wait);
        if (stop) break;
        if (n < 0 && errno != EINTR) break;
        if (n == 0 && until == due) {
            hung = true;
            break;
        }
        char b[4096];
        if (n > 0 && f[1].revents) (void)!::read(wake[0], b, sizeof b);
        if (n <= 0 || !f[0].revents) continue;
        const ssize_t got = ::read(p.out, b, sizeof b);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        held.append(b, static_cast<size_t>(got));
        for (size_t end; (end = held.find('\n')) != std::string::npos; held.erase(0, end + 1)) {
            std::vector<std::string> fields;
            for (const std::string_view part : str_split(std::string_view(held).substr(0, end), '\t')) fields.push_back(shader_unfield(part));
            if (const std::string& f0 = fields[0]; f0 == "device" || f0 == "loaded" || f0 == "refused" || f0 == "drew" || f0 == "failed") until = 0;
            const std::lock_guard lock(m);
            if (!stop) hooks.line(std::move(fields));
        }
    }
    // (Whatever it is doing. The driver stops its work on the GPU with it.)
    process_kill(p, SIGKILL);
    const int status = process_wait(p.pid);
    const std::lock_guard lock(m);
    if (stop) return;
    const std::string why = status > 128 && status != 128 + SIGKILL ? std::string("it ended with ") + strsignal(status - 128) : "it ended by itself";
    hooks.ended(hung ? End::kHung : End::kEnded, why);
}

ShaderBox::ShaderBox(std::vector<std::string> argv, Hooks hooks) : s_(std::make_shared<Shared>()) {
    s_->hooks = std::move(hooks);
    ProcessSpec spec;
    spec.argv = std::move(argv), spec.in = spec.out = Stdio::kPipe, spec.group = true;
    std::string why;
    if (!pipe_cloexec(s_->wake) || !process_start(spec, &s_->p, &why)) {
        s_->hooks.ended(End::kEnded, "it could not be started: " + why);
        s_->stop = true;
        return;
    }
    s_->until = process_now_ms() + kStartMs;
    thread_start([s = s_] { s->read(); }).detach();
}

ShaderBox::~ShaderBox() {
    const std::lock_guard lock(s_->m);
    s_->stop = true;
    if (s_->wake[1] >= 0) (void)!::write(s_->wake[1], "x", 1);
}

void ShaderBox::ask(const std::vector<std::string>& fields, int answer_ms) {
    std::string line;
    for (const std::string& f : fields) line += (line.empty() ? "" : "\t") + shader_field(f);
    line += '\n';
    if (s_->p.in < 0) return;
    if (answer_ms) {
        s_->until = process_now_ms() + answer_ms;
        (void)!::write(s_->wake[1], "x", 1);
    }
    for (size_t at = 0; at < line.size();) {
        const ssize_t n = ::write(s_->p.in, line.data() + at, line.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;  // (it has gone: its thread says so)
        at += static_cast<size_t>(n);
    }
}

i64 ShaderBox::pid() const { return s_->p.pid; }

}  // namespace blit
