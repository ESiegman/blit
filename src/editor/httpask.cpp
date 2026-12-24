// An HTTP request as curl is asked to make it, and curl's answer (httpask.hpp).
#include "httpask.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

constexpr std::string_view kWhere = "blit-url:";  // (before the address in what curl writes to its errors at the end)

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

// A method's or a header's name: letters, digits and the marks HTTP lets one have.
bool token(std::string_view s) {
    if (s.empty()) return false;
    return std::ranges::all_of(s, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos; });
}

bool one_line(std::string_view s) { return s.find_first_of(std::string_view("\r\n\0", 3)) == std::string_view::npos; }

// An option with a value, as a line of curl's config file (whose quoted
// words have C's escapes for these).
void option(std::string& out, std::string_view name, std::string_view value) {
    out += name;
    out += " = \"";
    for (const char c : value) {
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    out += "\"\n";
}

std::string seconds(i64 ms) {
    char b[40];
    std::snprintf(b, sizeof b, "%.3f", static_cast<double>(std::max<i64>(1, ms)) / 1000.0);
    return b;
}

std::string size_words(u64 bytes) {
    if (bytes >= (1u << 20)) return std::to_string(bytes >> 20) + " MB";
    if (bytes >= (1u << 10)) return std::to_string(bytes >> 10) + " KB";
    return std::to_string(bytes) + " bytes";
}

// A block of headers at the start of `s`: its status and its fields; what
// is after its empty line left in `s`. False when none is there.
bool take_headers(std::string_view& s, int* status, std::vector<std::pair<std::string, std::string>>* fields) {
    if (!s.starts_with("HTTP/")) return false;
    fields->clear();
    bool first = true;
    while (true) {
        const size_t nl = s.find('\n');
        if (nl == std::string_view::npos) return false;
        const std::string_view line = s.substr(0, nl);
        s.remove_prefix(nl + 1);
        if (first) {
            const size_t sp = line.find(' ');
            *status = sp == std::string_view::npos ? 0 : std::atoi(std::string(line.substr(sp + 1, 3)).c_str());
            first = false;
            continue;
        }
        if (trim(line).empty()) return true;
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string name = lower(trim(line.substr(0, colon)));
        const std::string value(trim(line.substr(colon + 1)));
        const auto had = std::ranges::find_if(*fields, [&](const auto& f) { return f.first == name; });
        // (A cookie's own text has commas: those one to a line.)
        if (had != fields->end()) had->second += (name == "set-cookie" ? "\n" : ", ") + value;
        else fields->emplace_back(name, value);
    }
}

}  // namespace

std::string http_ask_wrong(const HttpAsk& ask) {
    const std::string start = lower(ask.url.substr(0, 8));
    const size_t host = start.starts_with("https://") ? 8 : start.starts_with("http://") ? 7 : 0;
    if (!host || ask.url.size() <= host) return "an address that starts with http:// or https:// is wanted";
    if (!one_line(ask.url) || ask.url.find(' ') != std::string::npos) return "the address has a space or a line break in it (write a space as %20)";
    if (!token(ask.method)) return "\"" + ask.method + "\" is not a method (GET, POST, PUT, ...)";
    for (const auto& [name, value] : ask.headers) {
        if (!token(name)) return "\"" + name + "\" is not a header's name";
        if (!one_line(value)) return "the header " + name + " has a line break in it";
    }
    if (ask.body.find('\0') != std::string::npos) return "the body has a zero byte in it";
    return {};
}

HttpCurl http_curl(const HttpAsk& ask, const std::string& body_file, const std::string& agent) {
    HttpCurl run;
    run.argv = {"curl", "--config", "-"};
    std::string& c = run.input;
    c = "silent\nshow-error\ngloboff\nsuppress-connect-headers\n";
    option(c, "proto", "=http,https");
    option(c, "url", ask.url);
    if (ask.method == "HEAD") c += "head\n";
    else {
        if (ask.out_file.empty()) c += "include\n";
        else option(c, "dump-header", "-"), option(c, "output", ask.out_file);
        // (A POST with a body is what curl makes of one unasked; asked by
        // name, it would stay a POST where a redirect turns it into a GET.)
        if (ask.method != "GET" && !(ask.method == "POST" && ask.has_body)) option(c, "request", ask.method);
        else if (ask.method == "GET" && ask.has_body) option(c, "request", "GET");
    }
    if (ask.has_body && ask.method != "HEAD") {
        if (body_file.empty()) option(c, "data-raw", ask.body);
        else option(c, "data-binary", "@" + body_file);
    }
    if (ask.follow) {
        c += "location\n";
        option(c, "max-redirs", "20");
        option(c, "proto-redir", "=http,https");
    }
    option(c, "max-time", seconds(ask.timeout_ms));
    option(c, "max-filesize", std::to_string(ask.most));
    option(c, "user-agent", agent);
    bool typed = false, expects = false;
    for (const auto& [name, value] : ask.headers) {
        const std::string low = lower(name);
        typed = typed || low == "content-type";
        expects = expects || low == "expect";
        option(c, "header", value.empty() ? name + ";" : name + ": " + value);  // (";": curl's way to send one with nothing in it)
    }
    // (Nothing said that was not asked for: curl would call any body a form's.)
    if (ask.has_body && !typed) option(c, "header", "Content-Type:");
    if (ask.has_body && !expects) option(c, "header", "Expect:");
    option(c, "write-out", "%{stderr}\\n" + std::string(kWhere) + "%{url_effective}\\n");
    return run;
}

HttpAnswer http_answer(const HttpAsk& ask, int code, std::string_view out, std::string_view err) {
    HttpAnswer a;
    // The address in the end, and what went wrong, in curl's words.
    std::string said;
    for (std::string_view rest = err; !rest.empty();) {
        const size_t nl = rest.find('\n');
        std::string_view line = trim(rest.substr(0, nl));
        rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
        if (line.starts_with(kWhere)) {
            a.url = std::string(line.substr(kWhere.size()));
            continue;
        }
        if (line.starts_with("curl: (")) {  // ("curl: (6) Could not resolve host: x")
            const size_t close = line.find(") ");
            if (close != std::string_view::npos) line.remove_prefix(close + 2);
        } else if (line.starts_with("curl: ")) {
            if (!said.empty()) continue;  // ("curl: try 'curl --help'": nothing more)
            line.remove_prefix(6);
        }
        if (line.empty()) continue;
        if (!said.empty()) said += "; ";
        said += line;
    }
    const auto large = [&] { return "the answer is larger than " + size_words(ask.most) + " (max_bytes)"; };
    if (code != 0) {
        a.why = code == 28 ? "timed out" : code == 63 ? large() : !said.empty() ? said : code > 128 ? "stopped" : "curl exited with code " + std::to_string(code);
        return a;
    }
    // Each answer on the way has its headers, those that lead to another
    // (100 Continue, a redirect followed) nothing after them: the first that
    // does not is the answer.
    std::vector<std::pair<std::string, std::string>> fields;
    int status = 0;
    while (true) {
        if (!take_headers(out, &status, &fields)) {
            a.why = "the answer is not HTTP";
            return a;
        }
        if (status >= 100 && status < 200 && status != 101) continue;
        const bool moved = status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
        if (ask.follow && moved && out.starts_with("HTTP/") && std::ranges::any_of(fields, [](const auto& f) { return f.first == "location"; })) continue;
        break;
    }
    if (out.size() > ask.most) {
        a.why = large();
        return a;
    }
    a.status = status;
    a.headers = std::move(fields);
    a.body = std::string(out);
    if (a.url.empty()) a.url = ask.url;
    return a;
}

std::string http_shown(std::string_view url) {
    const size_t scheme = url.find("://");
    const size_t at = scheme == std::string_view::npos ? 0 : scheme + 3;
    url = url.substr(0, std::min(url.find_first_of("?#", at), url.size()));
    const size_t slash = std::min(url.find('/', at), url.size());
    const size_t user = url.substr(at, slash - at).rfind('@');
    if (user == std::string_view::npos) return std::string(url);
    return std::string(url.substr(0, at)) + std::string(url.substr(at + user + 1));
}

}  // namespace blit
