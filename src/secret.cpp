#include "secret.hpp"

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

extern char** environ;

namespace blit {

namespace {

// A program run with `input` on its standard input; its output and errors
// collected. The exit status, or -1 if it could not be run.
int run(const std::vector<std::string>& argv, const std::string& input, std::string* out, std::string* err) {
    int in[2], o[2], e[2];
    if (pipe(in) != 0) return -1;
    if (pipe(o) != 0) {
        close(in[0]), close(in[1]);
        return -1;
    }
    if (pipe(e) != 0) {
        close(in[0]), close(in[1]), close(o[0]), close(o[1]);
        return -1;
    }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, o[1], 1);
    posix_spawn_file_actions_adddup2(&fa, e[1], 2);
    for (const int fd : {in[0], in[1], o[0], o[1], e[0], e[1]}) posix_spawn_file_actions_addclose(&fa, fd);
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    pid_t pid = 0;
    const int rc = posix_spawnp(&pid, args[0], &fa, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    close(in[0]), close(o[1]), close(e[1]);
    if (rc != 0) {
        close(in[1]), close(o[0]), close(e[0]);
        if (err) *err = std::strerror(rc);
        return -1;
    }
    // (What goes in is small: a secret. Written whole, then closed.)
    for (size_t at = 0; at < input.size();) {
        const ssize_t n = write(in[1], input.data() + at, input.size() - at);
        if (n <= 0 && errno != EINTR) break;
        if (n > 0) at += static_cast<size_t>(n);
    }
    close(in[1]);
    // (And what comes out is small too: read one, then the other.)
    char buf[4096];
    for (ssize_t n; (n = read(o[0], buf, sizeof buf)) > 0 || (n < 0 && errno == EINTR);)
        if (n > 0 && out) out->append(buf, static_cast<size_t>(n));
    for (ssize_t n; (n = read(e[0], buf, sizeof buf)) > 0 || (n < 0 && errno == EINTR);)
        if (n > 0 && err) err->append(buf, static_cast<size_t>(n));
    close(o[0]), close(e[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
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
