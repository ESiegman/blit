// Who holds a device or a port, read (holders.hpp).
#include "holders.hpp"

#include <arpa/inet.h>
#include <fnmatch.h>
#include <netinet/in.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

// Each line of `text`, without its ending.
template <class F>
void each_line(std::string_view text, F&& f) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        f(line);
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

bool all_digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); }

u64 hex(std::string_view s) {
    u64 v = 0;
    for (const char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return v;
        v = v * 16 + static_cast<u64>(d);
    }
    return v;
}

// A /proc/net address ("0100007F:0D05", IPv6's 32 digits): as lsof would
// say it ("127.0.0.1:3333", "[::1]:3333", "*:3333" for any), and its port.
std::string net_address(std::string_view a, u32* port) {
    const size_t colon = a.find(':');
    if (colon == std::string_view::npos) return std::string(a);
    *port = static_cast<u32>(hex(a.substr(colon + 1)));
    const std::string_view ip = a.substr(0, colon);
    const std::string p = ":" + std::to_string(*port);
    if (ip.size() == 8) {
        const u32 v = static_cast<u32>(hex(ip));
        if (v == 0) return "*" + p;
        char b[24];
        std::snprintf(b, sizeof b, "%u.%u.%u.%u", v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, v >> 24);
        return b + p;
    }
    if (ip.size() == 32) {
        unsigned char bytes[16];
        bool any = true;
        for (int w = 0; w < 4; ++w) {
            const u32 v = static_cast<u32>(hex(ip.substr(static_cast<size_t>(w) * 8, 8)));
            for (int k = 0; k < 4; ++k) bytes[w * 4 + k] = static_cast<unsigned char>((v >> (8 * k)) & 0xff);
            any = any && v == 0;
        }
        if (any) return "*" + p;
        char b[INET6_ADDRSTRLEN];
        if (!inet_ntop(AF_INET6, bytes, b, sizeof b)) return std::string(a);
        return "[" + std::string(b) + "]" + p;
    }
    return std::string(a);
}

const char* tcp_state(u64 st) {
    static const char* const k[] = {"", "ESTABLISHED", "SYN_SENT", "SYN_RECV", "FIN_WAIT1", "FIN_WAIT2", "TIME_WAIT", "CLOSE", "CLOSE_WAIT", "LAST_ACK", "LISTEN", "CLOSING"};
    return st < std::size(k) ? k[st] : "";
}

bool has_glob(std::string_view p) { return p.find_first_of("*?[") != std::string_view::npos; }

// The command's own name: the last part of its first word.
std::string command_of(std::string_view args) {
    const std::vector<std::string_view> w = str_words(args);
    if (w.empty()) return {};
    std::string_view first = w[0];
    if (const size_t slash = first.rfind('/'); slash != std::string_view::npos) first.remove_prefix(slash + 1);
    return std::string(first);
}

}  // namespace

std::string HoldQuery::said() const {
    if (!port) return path;
    return (proto.empty() ? "" : proto) + ":" + std::to_string(number);
}

bool hold_query(std::string_view typed, HoldQuery* q, std::string* why) {
    *q = {};
    std::string_view t = trim(typed);
    if (t.empty()) return *why = "Nothing asked", false;
    if (t.front() == '/') {
        q->path = std::string(t);
        return true;
    }
    std::string proto;
    for (const char* p : {"tcp", "udp", "TCP", "UDP"})
        if (t.starts_with(p) && t.size() > 3 && t[3] == ':') {
            proto = std::string(p);
            for (char& c : proto) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            t.remove_prefix(4);
            break;
        }
    if (proto.empty() && t.front() == ':') t.remove_prefix(1);
    if (!all_digits(t) || t.size() > 5 || std::atoi(std::string(t).c_str()) > 65535 || std::atoi(std::string(t).c_str()) == 0)
        return *why = "Not a port (:3333, udp:5353) nor a device's path (/dev/ttyACM0): " + std::string(trim(typed)), false;
    q->port = true, q->proto = proto, q->number = static_cast<u32>(std::atoi(std::string(t).c_str()));
    return true;
}

// A pattern as a word for sh, which expands it: its *, ? and [...] as they
// are, all else quoted.
static std::string glob_word(std::string_view pattern) {
    std::string out;
    size_t close = 0;  // (where the [...] it is in ends; before that, none)
    for (size_t i = 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        bool plain = std::isalnum(static_cast<unsigned char>(c)) || std::string_view("/._-:").contains(c);
        if (c == '\\' && i + 1 < pattern.size()) {  // (quoted already, as fnmatch has it)
            out += c;
            out += pattern[++i];
            continue;
        }
        if (i < close) {
            // (In one: as it is but for what sh would take as its own.)
        } else if (i == close && i) {
            plain = true;
        } else if (c == '*' || c == '?') {
            plain = true;
        } else if (c == '[') {
            // (Its first character, after ! or ^, is one of its own, a ] too.)
            const size_t first = i + 1 + (i + 1 < pattern.size() && (pattern[i + 1] == '!' || pattern[i + 1] == '^') ? 1 : 0);
            if (const size_t end = pattern.find(']', first + 1); end != std::string_view::npos) {
                out += pattern.substr(i, first - i);
                i = first - 1, close = end;
                continue;
            }
        }
        if (!plain) out += '\\';
        out += c;
    }
    return out;
}

std::string holders_script(const HoldQuery& q) {
    std::string lsof = "lsof -nP +c 0 ";
    if (q.port) {
        const std::string proto = q.proto == "tcp" ? "TCP" : q.proto == "udp" ? "UDP" : "";
        lsof += "-F pcLftPnT -i " + proto + ":" + std::to_string(q.number);
    } else {
        lsof += "-F pcLftn -- " + (has_glob(q.path) ? glob_word(q.path) : sh_quote(q.path));
    }
    // (What the path asked about is once its links are followed, as /proc
    // has it: a name in /dev/serial/by-id. In a sh of its own: zsh ends all
    // of its line at a pattern that nothing fits.)
    const std::string real = q.port ? std::string() : "echo blit-path; /bin/sh -c " + sh_quote("for p in " + (has_glob(q.path) ? glob_word(q.path) : sh_quote(q.path)) + "; do readlink -f -- \"$p\"; done") + " 2>/dev/null; ";
    return "if command -v lsof >/dev/null 2>&1; then echo blit-lsof; " + lsof +
           " 2>/dev/null; else echo blit-proc; " + real + "echo blit-tcp; cat /proc/net/tcp /proc/net/tcp6 2>/dev/null; echo blit-udp; "
           "cat /proc/net/udp /proc/net/udp6 2>/dev/null; echo blit-fd; find /proc/[0-9]*/fd -maxdepth 1 -type l -printf '%p %l\\n' 2>/dev/null; "
           "echo blit-ps; ps -eo pid=,user=,args= 2>/dev/null; fi; true";
}

std::vector<Holder> holders_read(std::string_view out, const HoldQuery& q, std::string* from) {
    const size_t nl = out.find('\n');
    const std::string_view first = trim(out.substr(0, nl));
    const std::string_view rest = nl == std::string_view::npos ? std::string_view{} : out.substr(nl + 1);
    if (first == "blit-lsof") {
        *from = "lsof";
        return holders_from_lsof(rest);
    }
    if (first == "blit-proc") {
        *from = "/proc";
        return holders_from_proc(rest, q);
    }
    from->clear();
    return {};
}

std::vector<Holder> holders_from_lsof(std::string_view text) {
    std::vector<Holder> out;
    Holder proc, file;
    bool have_file = false;
    std::string proto, name, state;
    auto flush = [&] {
        if (!have_file) return;
        file.what = proto.empty() ? name : proto + " " + name + (state.empty() ? "" : " (" + state + ")");
        out.push_back(file);
        have_file = false;
    };
    each_line(text, [&](std::string_view l) {
        if (l.empty()) return;
        const char k = l[0];
        const std::string_view v = l.substr(1);
        switch (k) {
            case 'p':
                flush();
                proc = {};
                proc.pid = std::atoi(std::string(v).c_str());
                break;
            case 'c': proc.command = std::string(v); break;
            case 'L': proc.user = std::string(v); break;
            case 'f':
                flush();
                file = proc, file.fd = std::string(v);
                have_file = true, proto.clear(), name.clear(), state.clear();
                break;
            case 'P': proto = std::string(v); break;
            case 'n': name = std::string(v); break;
            case 'T':
                if (v.starts_with("ST=")) state = std::string(v.substr(3));
                break;
            default: break;  // (t, the type: not shown)
        }
    });
    flush();
    return out;
}

std::vector<NetSocket> proc_net_read(std::string_view text, std::string_view proto) {
    std::vector<NetSocket> out;
    each_line(text, [&](std::string_view l) {
        const std::vector<std::string_view> w = str_words(l);
        if (w.size() < 10 || w[0] == "sl" || !w[0].ends_with(':')) return;
        NetSocket s;
        s.proto = std::string(proto);
        s.local = net_address(w[1], &s.local_port);
        s.remote = net_address(w[2], &s.remote_port);
        const u64 st = hex(w[3]);
        s.state = proto == "TCP" ? tcp_state(st) : st == 1 ? "ESTABLISHED" : "";
        s.inode = std::strtoull(std::string(w[9]).c_str(), nullptr, 10);
        out.push_back(std::move(s));
    });
    return out;
}

std::vector<Holder> holders_from_proc(std::string_view text, const HoldQuery& q) {
    // (Its sections, each after its marker line.)
    std::map<std::string, std::string> part;
    std::string at;
    each_line(text, [&](std::string_view l) {
        if (l == "blit-tcp" || l == "blit-udp" || l == "blit-fd" || l == "blit-ps" || l == "blit-path") at = std::string(l);
        else if (!at.empty()) part[at] += std::string(l) + "\n";
    });
    std::set<std::string, std::less<>> paths = {q.path};  // (the path asked about, and what it is a link to)
    each_line(part["blit-path"], [&](std::string_view l) {
        if (l.starts_with('/')) paths.emplace(l);
    });
    std::map<u64, NetSocket> sockets;  // (by inode: those of the port asked about)
    if (q.port) {
        for (const char* proto : {"TCP", "UDP"}) {
            if (!q.proto.empty() && q.proto != (proto[0] == 'T' ? "tcp" : "udp")) continue;
            for (NetSocket& s : proc_net_read(part[proto[0] == 'T' ? "blit-tcp" : "blit-udp"], proto))
                if (s.inode && (s.local_port == q.number || s.remote_port == q.number)) sockets[s.inode] = std::move(s);
        }
    }
    struct Who {
        std::string user, args;
    };
    std::map<i32, Who> ps;
    each_line(part["blit-ps"], [&](std::string_view l) {
        const std::vector<std::string_view> w = str_words(l);
        if (w.size() < 3 || !all_digits(w[0])) return;
        const size_t a = static_cast<size_t>(w[2].data() - l.data());
        ps[std::atoi(std::string(w[0]).c_str())] = {std::string(w[1]), std::string(trim(l.substr(a)))};
    });
    std::vector<Holder> out;
    each_line(part["blit-fd"], [&](std::string_view l) {
        // "/proc/123/fd/4 /dev/ttyACM0", "/proc/123/fd/5 socket:[4567]"
        if (!l.starts_with("/proc/")) return;
        const size_t sp = l.find(' ');
        if (sp == std::string_view::npos) return;
        const std::string_view link = l.substr(0, sp), target = l.substr(sp + 1);
        const size_t fd_at = link.find("/fd/");
        if (fd_at == std::string_view::npos) return;
        const std::string_view pid = link.substr(6, fd_at - 6), fd = link.substr(fd_at + 4);
        if (!all_digits(pid) || !all_digits(fd)) return;
        Holder h;
        if (q.port) {
            if (!target.starts_with("socket:[")) return;
            const auto it = sockets.find(std::strtoull(std::string(target.substr(8)).c_str(), nullptr, 10));
            if (it == sockets.end()) return;
            const NetSocket& s = it->second;
            h.what = s.proto + " " + s.local + (s.remote_port ? "->" + s.remote : "") + (s.state.empty() ? "" : " (" + s.state + ")");
        } else {
            const std::string t(target);
            if (!paths.contains(t) && (!has_glob(q.path) || fnmatch(q.path.c_str(), t.c_str(), FNM_PATHNAME) != 0)) return;
            h.what = t;
        }
        h.pid = std::atoi(std::string(pid).c_str());
        h.fd = std::string(fd);
        if (const auto it = ps.find(h.pid); it != ps.end()) h.user = it->second.user, h.command = command_of(it->second.args);
        out.push_back(std::move(h));
    });
    std::ranges::stable_sort(out, [](const Holder& a, const Holder& b) { return a.pid < b.pid; });
    return out;
}

std::string relaunch_script(i32 pid) {
    const std::string p = std::to_string(pid);
    return "ps -o args= -p " + p + " 2>/dev/null; echo blit-argv; od -An -v -tx1 /proc/" + p + "/cmdline 2>/dev/null; echo blit-cwd; readlink /proc/" + p +
           "/cwd 2>/dev/null || lsof -a -p " + p + " -d cwd -Fn 2>/dev/null; true";
}

bool relaunch_read(std::string_view out, Relaunch* r) {
    *r = {};
    enum { kPs, kArgv, kCwd } in = kPs;
    std::string raw;
    each_line(out, [&](std::string_view l) {
        if (l == "blit-argv") {
            in = kArgv;
        } else if (l == "blit-cwd") {
            in = kCwd;
        } else if (in == kPs) {
            if (r->ps.empty()) r->ps = std::string(trim(l));
        } else if (in == kArgv) {
            for (const std::string_view w : str_words(l)) {
                unsigned v = 0;
                const auto [end, err] = std::from_chars(w.data(), w.data() + w.size(), v, 16);
                if (err == std::errc{} && end == w.data() + w.size() && v < 256) raw += static_cast<char>(v);
            }
        } else if (r->cwd.empty()) {
            if (l.starts_with('/')) r->cwd = std::string(l);
            else if (l.starts_with("n/")) r->cwd = std::string(l.substr(1));
        }
    });
    for (size_t at = 0; at < raw.size();) {
        const size_t end = std::min(raw.find('\0', at), raw.size());
        r->argv.emplace_back(raw, at, end - at);
        at = end + 1;
    }
    if (!r->argv.empty()) {
        r->args = sh_join(r->argv);
    } else {
        std::vector<std::string> ws;
        for (const std::string_view w : str_words(r->ps)) ws.emplace_back(w);
        r->args = sh_join(ws);
    }
    return !r->args.empty();
}

void relaunch_exact(std::vector<std::string> argv, Relaunch* r) {
    if (argv.empty() || !r->argv.empty()) return;
    std::string joined;
    for (const std::string& a : argv) joined += (joined.empty() ? "" : " ") + a;
    if (trim(joined) != r->ps) return;
    r->args = sh_join(argv);
    r->argv = std::move(argv);
}

}  // namespace blit
