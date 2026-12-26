#include "forwardspec.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "strutil.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The port at `at` (digits, 1 to 65535; 0: none there).
u16 port_at(std::string_view s, size_t at, size_t* end) {
    size_t e = at;
    while (e < s.size() && e - at < 6 && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
    if (e == at || e - at > 5 || (e < s.size() && word_char(s[e]))) return 0;
    const long n = std::strtol(std::string(s.substr(at, e - at)).c_str(), nullptr, 10);
    if (end) *end = e;
    return n > 0 && n < 65536 ? static_cast<u16>(n) : 0;
}

}  // namespace

std::vector<PrintedPort> ports_printed(std::string_view line) {
    std::vector<PrintedPort> out;
    auto add = [&](u16 port, std::string url) {
        if (!port) return;
        for (PrintedPort& p : out)
            if (p.port == port) {
                if (p.url.empty()) p.url = std::move(url);
                return;
            }
        out.push_back({port, std::move(url)});
    };
    static constexpr std::string_view kHosts[] = {"localhost:", "127.0.0.1:", "0.0.0.0:", "[::1]:", "[::]:"};
    // Whole addresses, and bare host:port, in the order the line has them.
    struct Hit {
        size_t at;
        std::string_view host;
    };
    std::vector<Hit> hits;
    for (const std::string_view h : kHosts)
        for (size_t at = line.find(h); at != std::string_view::npos; at = line.find(h, at + 1)) hits.push_back({at, h});
    std::ranges::sort(hits, {}, &Hit::at);
    for (const auto& [at, h] : hits) {
        if (at > 0 && (word_char(line[at - 1]) || line[at - 1] == '.')) continue;  // (not my.localhost:, 10.0.0.0:)
        size_t end = 0;
        const u16 port = port_at(line, at + h.size(), &end);
        if (!port) continue;
        std::string url;
        for (const std::string_view scheme : {std::string_view("http://"), std::string_view("https://")})
            if (at >= scheme.size() && line.substr(at - scheme.size(), scheme.size()) == scheme) {
                size_t stop = end;
                while (stop < line.size() && !std::isspace(static_cast<unsigned char>(line[stop])) && line[stop] != '"' && line[stop] != '\'' && line[stop] != '>' && line[stop] != ')') ++stop;
                url = std::string(line.substr(at - scheme.size(), stop - (at - scheme.size())));
                while (!url.empty() && (url.back() == '.' || url.back() == ',')) url.pop_back();
            }
        add(port, std::move(url));
    }
    // "listening on port 8000", "Serving on port 5000", "running on port: 3000".
    std::string low(line);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const std::string_view w : {std::string_view("listening"), std::string_view("serving"), std::string_view("running"), std::string_view("started"), std::string_view("listens")})
        for (size_t at = low.find(w); at != std::string::npos; at = low.find(w, at + 1)) {
            const size_t p = low.find("port", at + w.size());
            if (p == std::string::npos || p - at > 24) continue;
            size_t n = p + 4;
            while (n < low.size() && (low[n] == ' ' || low[n] == ':' || low[n] == '=' || low[n] == '#')) ++n;
            add(port_at(low, n, nullptr), {});
        }
    return out;
}

std::string url_reached(const std::string& url, u16 port) {
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return "http://localhost:" + std::to_string(port) + "/";
    const size_t host = scheme + 3;
    size_t colon = url[host] == '[' ? url.find("]:", host) : url.find(':', host);
    if (colon == std::string::npos) return url;
    if (url[host] == '[') ++colon;
    size_t end = colon + 1;
    while (end < url.size() && std::isdigit(static_cast<unsigned char>(url[end]))) ++end;
    return url.substr(0, host) + "localhost:" + std::to_string(port) + url.substr(end);
}

namespace {

bool all_digits(std::string_view s) { return !s.empty() && s.size() <= 5 && s.find_first_not_of("0123456789") == std::string_view::npos; }

int port_number(std::string_view s) { return all_digits(s) ? std::atoi(std::string(s).c_str()) : 0; }

std::string trimmed(std::string t) { return std::string(str_trim(t, " ")); }

}  // namespace

bool forward_spec_local(std::string t, std::string* target, u16* local) {
    t = trimmed(std::move(t));
    *local = 0;
    if (all_digits(t)) {
        *target = "localhost:" + t;
        return std::atoi(t.c_str()) > 0 && std::atoi(t.c_str()) < 65536;
    }
    // A port here first: "9000:host:8000" (but "host:8000" and "[::1]:8000" are a target alone).
    if (const size_t colon = t.find(':'); colon != std::string::npos && all_digits(std::string_view(t).substr(0, colon)) &&
                                         t.find(':', colon + 1) != std::string::npos) {
        const int l = std::atoi(t.substr(0, colon).c_str());
        if (l <= 0 || l > 65535) return false;
        *local = static_cast<u16>(l);
        t.erase(0, colon + 1);
    }
    const size_t last = t.rfind(':');
    if (last == std::string::npos || last == 0 || !all_digits(std::string_view(t).substr(last + 1))) return false;
    const int port = std::atoi(t.c_str() + last + 1);
    if (port <= 0 || port > 65535) return false;
    *target = t;
    return true;
}

bool forward_spec_remote(std::string t, u16* there, std::string* target) {
    t = trimmed(std::move(t));
    const size_t colon = t.find(':');
    const std::string_view first = std::string_view(t).substr(0, colon);
    const int p = port_number(first);
    if (!all_digits(first) || p > 65535) return false;  // (0: one that machine gives)
    *there = static_cast<u16>(p);
    if (colon == std::string::npos) return p > 0 && (*target = "localhost:" + t, true);
    const std::string rest = t.substr(colon + 1);
    if (const int q = port_number(rest); q > 0 && q < 65536) return *target = "localhost:" + rest, true;
    const size_t last = rest.rfind(':');
    const int q = last == std::string::npos || last == 0 ? 0 : port_number(std::string_view(rest).substr(last + 1));
    if (q <= 0 || q > 65535) return false;
    *target = rest;
    return true;
}

bool forward_spec_reverse(std::string* t) {
    std::string s = trimmed(*t);
    for (const char* pre : {"-R ", "R ", "-r ", "r "})
        if (s.starts_with(pre)) return *t = s.substr(std::strlen(pre)), true;
    for (const char* pre : {"-L ", "L ", "-l ", "l "})
        if (s.starts_with(pre)) return *t = s.substr(std::strlen(pre)), false;
    *t = s;
    return false;
}

std::string forward_spec_text(bool reverse, u16 port, const std::string& target) {
    const std::string own = std::to_string(port), host = "localhost:";
    const bool here = target.starts_with(host);
    if (here && target.substr(host.size()) == own) return reverse ? "-R " + own : own;
    return (reverse ? "-R " : "") + own + ":" + (reverse && here ? target.substr(host.size()) : target);
}

bool forward_spec_parses(std::string t) {
    std::string target;
    u16 n;
    return forward_spec_reverse(&t) ? forward_spec_remote(t, &n, &target) : forward_spec_local(t, &target, &n);
}

std::vector<ListeningPort> listening_ports(std::string_view text) {
    std::vector<ListeningPort> out;
    auto add = [&](const std::string& addr, const std::string& program) {
        const size_t colon = addr.rfind(':');
        if (colon == std::string::npos) return;
        const int port = port_number(std::string_view(addr).substr(colon + 1));
        if (port <= 0 || port > 65535) return;
        std::string a = addr.substr(0, colon);
        if (a.size() > 1 && a.front() == '[') a = a.substr(1, a.size() - 2);
        if (a == "*" || a == "0.0.0.0" || a == "::") a = "all";
        else if (a == "127.0.0.1" || a == "::1" || a == "localhost") a = "loopback";
        for (ListeningPort& p : out)
            if (p.port == port) {
                if (p.program.empty()) p.program = program;
                if (p.where != a && a == "all") p.where = a;
                return;
            }
        out.push_back({static_cast<u16>(port), a, program});
    };
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string line(text.substr(at, nl - at));
        at = nl + 1;
        std::vector<std::string> w;
        for (size_t i = 0; i < line.size();) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            const size_t j = line.find_first_of(" \t", i);
            if (i < line.size()) w.push_back(line.substr(i, j == std::string::npos ? std::string::npos : j - i));
            i = j == std::string::npos ? line.size() : j;
        }
        if (w.size() >= 4 && w[0] == "LISTEN") {  // ss: LISTEN 0 4096 127.0.0.1:8888 0.0.0.0:* users:(("jupyter-lab",pid=12,fd=5))
            std::string program;
            if (w.size() >= 6) {
                const size_t q = w[5].find("((\"");
                if (q != std::string::npos) program = w[5].substr(q + 3, w[5].find('"', q + 3) - q - 3);
            }
            add(w[3], program);
        } else if (w.size() >= 10 && w.back() == "(LISTEN)" && w[0] != "COMMAND") {  // lsof: COMMAND PID USER FD TYPE DEVICE SIZE/OFF NODE NAME (LISTEN)
            std::string program = w[0];
            for (size_t k = 0; k + 2 < program.size(); ++k)  // (lsof's \x20 for a space)
                if (program.compare(k, 4, "\\x20") == 0) program.replace(k, 4, " ");
            add(w[w.size() - 2], program);
        } else if (w.size() >= 5 && w[0] == "TCP" && w[2].ends_with(":0")) {  // Windows's netstat: TCP 127.0.0.1:8000 0.0.0.0:0 LISTENING 4242 (the state in its own language)
            std::string pid = w.back();
            if (pid.ends_with('\r')) pid.pop_back();
            add(w[1], "process " + pid);
        }
    }
    std::ranges::sort(out, {}, &ListeningPort::port);
    return out;
}

}  // namespace blit
