#include "secret.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "process.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

// A program run with `input` on its standard input; its output and errors
// collected. The exit status, or process.hpp's: kProcessFailed if it could
// not be run, kProcessKilled if it was stopped.
int run(const std::vector<std::string>& argv, const std::string& input, std::string* out, std::string* err, std::stop_token stop = {}) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.in = spec.err = Stdio::kPipe;
    std::string said, complaint;
    const int code = process_run(spec, &said, 0, std::move(stop), input, &complaint);
    if (code == kProcessFailed) {
        if (err) *err = std::strerror(errno);
        return kProcessFailed;
    }
    if (out) *out += said;
    if (err) *err += complaint;
    return code;
}

std::string first_line(std::string s) {
    s = s.substr(0, s.find('\n'));
    return s;
}

// A stand-in the tests give (tests/fake-secret-tool.sh): spoken to as
// secret-tool is, here on a Mac too, so that no test reads or writes the
// person's own keychain.
const char* stand_in() {
    const char* own = std::getenv("BLIT_SECRET_TOOL");
    return own && *own ? own : nullptr;
}

}  // namespace

const char* secret_program() {
    if (const char* own = stand_in()) return own;
#if defined(__APPLE__)
    return "security";
#else
    return "secret-tool";
#endif
}

namespace {

// Whether the program is spoken to as secret-tool is (not as security).
bool tool_like() {
#if defined(__APPLE__)
    return stand_in() != nullptr;
#else
    return true;
#endif
}

// Held as a secret is kept or taken out: one kept anew is not lost to the
// last one still being taken out on a thread.
std::mutex changing;

// Whether a keyring that gave nothing for the key has it all the same, in a
// collection that stayed locked (its question closed): `lookup` says no more
// of that than of none kept, `search` lists it, without its secret.
bool kept_locked(const std::string& key, const std::stop_token& stop) {
    std::string out, err;
    const int code = run({secret_program(), "search", "service", "blit", "account", key}, {}, &out, &err, stop);
    const bool listed = code == 0 && out.starts_with('[');  // ("[/org/freedesktop/secrets/collection/login/3]", then its label)
    std::ranges::fill(out, '\0');  // (unlocked meanwhile, it has the secret)
    return listed;
}

// A look-up waited for only so long (secret_get_soon), going on on a thread
// of its own; kept by its key until its answer is taken. (Never taken down:
// a thread may still be at one as blit ends.)
struct Look {
    std::mutex mu;
    std::condition_variable cv;
    bool done = false, found = false;
    std::string value, why;
    std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
};
struct Looks {
    std::mutex mu;
    std::map<std::string, std::shared_ptr<Look>> by_key;
};
Looks& looks() {
    static Looks* const all = new Looks;
    return *all;
}
// (The secret changes: what a look-up begun before found is not it.)
void look_dropped(const std::string& key) {
    Looks& all = looks();
    const std::lock_guard lock(all.mu);
    all.by_key.erase(key);
}

}  // namespace

bool secret_get(const std::string& key, std::string* value, std::string* why, std::stop_token stop) {
    std::string out, err;
    const bool tool = tool_like();
    const int code = tool ? run({secret_program(), "lookup", "service", "blit", "account", key}, {}, &out, &err, stop)
                          : run({"security", "find-generic-password", "-s", "blit", "-a", key, "-w"}, {}, &out, &err, stop);
    if (code == kProcessKilled) return *why = "it was stopped", false;
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) {
        // (None kept under that key: security has a status for it, and
        // secret-tool says nothing. Else it could not be read: locked,
        // turned down, no keyring running.)
        if (tool ? code == 1 && err.empty() : code == 44) return *why = tool && kept_locked(key, stop) ? "the keyring is locked" : "", false;
        *why = first_line(err);
        if (why->empty()) *why = std::string(secret_program()) + " ended with status " + std::to_string(code);
        return false;
    }
    if (!tool && !out.empty() && out.back() == '\n') out.pop_back();  // (security ends it with a newline: secret-tool does not)
    *value = std::move(out);
    return true;
}

bool secret_get_soon(const std::string& key, std::string* value, std::string* why) {
    Looks& all = looks();
    std::shared_ptr<Look> look;
    {
        const std::lock_guard lock(all.mu);
        std::shared_ptr<Look>& at = all.by_key[key];
        if (!at) {
            at = std::make_shared<Look>();
            thread_start([key, look = at] {
                std::string got, whynot;
                const bool found = secret_get(key, &got, &whynot);
                {
                    const std::lock_guard l(look->mu);
                    look->done = true, look->found = found;
                    look->value = std::move(got), look->why = std::move(whynot);
                }
                look->cv.notify_all();
            }).detach();
        }
        look = at;
    }
    {
        std::unique_lock lock(look->mu);
        if (!look->cv.wait_until(lock, look->began + std::chrono::milliseconds(kSecretSoonMs), [&] { return look->done; }))
            return *why = "the keychain has not answered yet (it may be asking you in a window of its own: answer there, then try again)", false;
        *value = look->value, *why = look->why;
    }
    const std::lock_guard lock(all.mu);
    if (const auto at = all.by_key.find(key); at != all.by_key.end() && at->second == look) all.by_key.erase(at);
    return look->found;
}

bool secret_looking(const std::string& key) {
    Looks& all = looks();
    const std::lock_guard lock(all.mu);
    return all.by_key.contains(key);
}

bool secret_set(const std::string& key, const std::string& value, std::string* why) {
    look_dropped(key);
    const std::lock_guard lock(changing);
    std::string out, err;
    int code;
    if (tool_like()) {
        code = run({secret_program(), "store", "--label=blit: " + key, "service", "blit", "account", key}, value, &out, &err);
    } else {
        // (-U: one there already is replaced. Said to `security -i` on its
        // standard input, not as an argument, which any program could see in
        // the list of processes while it runs; it takes a line, its words
        // quoted, a backslash before a quote or a backslash in one.)
        if (value.find_first_of("\n\r", 0) != std::string::npos || value.find('\0') != std::string::npos || key.find_first_of("\n\r") != std::string::npos)
            return *why = "a secret of more than one line cannot be kept in the keychain", false;
        auto quoted = [](const std::string& w) {
            std::string q = "\"";
            for (const char c : w) {
                if (c == '"' || c == '\\') q += '\\';
                q += c;
            }
            return q + "\"";
        };
        code = run({"security", "-i"}, "add-generic-password -U -s blit -a " + quoted(key) + " -w " + quoted(value) + "\n", &out, &err);
        if (code == 0 && !err.empty()) code = 1;  // (-i says what went wrong, and leaves 0)
    }
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) return *why = first_line(err.empty() ? out : err), false;
    return true;
}

bool secret_delete(const std::string& key, std::string* why, std::stop_token stop) {
    look_dropped(key);
    const std::lock_guard lock(changing);
    std::string out, err;
    int code;
    if (tool_like()) {
        code = run({secret_program(), "clear", "service", "blit", "account", key}, {}, &out, &err, stop);
    } else {
        code = run({"security", "delete-generic-password", "-s", "blit", "-a", key}, {}, &out, &err, stop);
        if (code == 44) return true;  // (none to delete)
    }
    if (code == kProcessKilled) return *why = "it was stopped", false;
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) return *why = first_line(err.empty() ? out : err), false;
    return true;
}

}  // namespace blit
