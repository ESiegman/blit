#include "secret.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "process.hpp"

namespace blit {

namespace {

// A program run with `input` on its standard input; its output and errors
// collected. The exit status, or -1 if it could not be run.
int run(const std::vector<std::string>& argv, const std::string& input, std::string* out, std::string* err, std::stop_token stop = {}) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.in = spec.err = Stdio::kPipe;
    std::string said, complaint;
    const int code = process_run(spec, &said, 0, std::move(stop), input, &complaint);
    if (code == kProcessFailed) {
        if (err) *err = std::strerror(errno);
        return -1;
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

}  // namespace

bool secret_get(const std::string& key, std::string* value, std::string* why, std::stop_token stop) {
    std::string out, err;
    const bool tool = tool_like();
    const int code = tool ? run({secret_program(), "lookup", "service", "blit", "account", key}, {}, &out, &err, stop)
                          : run({"security", "find-generic-password", "-s", "blit", "-a", key, "-w"}, {}, &out, &err, stop);
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) return *why = "", false;  // (none kept under that key)
    if (!tool && !out.empty() && out.back() == '\n') out.pop_back();  // (security ends it with a newline: secret-tool does not)
    *value = std::move(out);
    return true;
}

bool secret_set(const std::string& key, const std::string& value, std::string* why) {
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
    const std::lock_guard lock(changing);
    std::string out, err;
    int code;
    if (tool_like()) {
        code = run({secret_program(), "clear", "service", "blit", "account", key}, {}, &out, &err, stop);
    } else {
        code = run({"security", "delete-generic-password", "-s", "blit", "-a", key}, {}, &out, &err, stop);
        if (code == 44) return true;  // (none to delete)
    }
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) return *why = first_line(err.empty() ? out : err), false;
    return true;
}

}  // namespace blit
