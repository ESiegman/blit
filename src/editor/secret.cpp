#include "secret.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

#include "process.hpp"

namespace blit {

namespace {

// A program run with `input` on its standard input; its output and errors
// collected. The exit status, or -1 if it could not be run.
int run(const std::vector<std::string>& argv, const std::string& input, std::string* out, std::string* err) {
    ProcessSpec spec;
    spec.argv = argv;
    spec.in = spec.err = Stdio::kPipe;
    std::string said, complaint;
    const int code = process_run(spec, &said, 0, {}, input, &complaint);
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

}  // namespace

const char* secret_program() {
#if defined(__APPLE__)
    return "security";
#else
    return "secret-tool";
#endif
}

bool secret_get(const std::string& key, std::string* value, std::string* why) {
    std::string out, err;
#if defined(__APPLE__)
    const int code = run({"security", "find-generic-password", "-s", "blit", "-a", key, "-w"}, {}, &out, &err);
#else
    const int code = run({"secret-tool", "lookup", "service", "blit", "account", key}, {}, &out, &err);
#endif
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) return *why = "", false;  // (none kept under that key)
#if defined(__APPLE__)
    if (!out.empty() && out.back() == '\n') out.pop_back();  // (security ends it with a newline: secret-tool does not)
#endif
    *value = std::move(out);
    return true;
}

bool secret_set(const std::string& key, const std::string& value, std::string* why) {
    std::string out, err;
#if defined(__APPLE__)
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
    int code = run({"security", "-i"}, "add-generic-password -U -s blit -a " + quoted(key) + " -w " + quoted(value) + "\n", &out, &err);
    if (code == 0 && !err.empty()) code = 1;  // (-i says what went wrong, and leaves 0)
#else
    const int code = run({"secret-tool", "store", "--label=blit: " + key, "service", "blit", "account", key}, value, &out, &err);
#endif
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) return *why = first_line(err.empty() ? out : err), false;
    return true;
}

bool secret_delete(const std::string& key, std::string* why) {
    std::string out, err;
#if defined(__APPLE__)
    const int code = run({"security", "delete-generic-password", "-s", "blit", "-a", key}, {}, &out, &err);
    if (code == 44) return true;  // (none to delete)
#else
    const int code = run({"secret-tool", "clear", "service", "blit", "account", key}, {}, &out, &err);
#endif
    if (code < 0) return *why = std::string(secret_program()) + " is not installed here", false;
    if (code != 0) return *why = first_line(err.empty() ? out : err), false;
    return true;
}

}  // namespace blit
