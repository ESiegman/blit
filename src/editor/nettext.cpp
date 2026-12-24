// Network requests written as text (nettext.hpp).
#include "nettext.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <optional>

#include "base64.hpp"
#include "json.hpp"

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && (space(s.front()) || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (space(s.back()) || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && space(s[i])) ++i;
        const size_t from = i;
        while (i < s.size() && !space(s[i])) ++i;
        if (i > from) out.push_back(s.substr(from, i - from));
    }
    return out;
}

bool number(std::string_view s, i64* out) {
    const auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return err == std::errc() && end == s.data() + s.size();
}

// "5", "5s", "300ms", "2 m".
std::optional<i64> time_ms(std::string_view s) {
    s = trim(s);
    size_t n = 0;
    while (n < s.size() && std::isdigit(static_cast<unsigned char>(s[n]))) ++n;
    const std::string_view unit = trim(s.substr(n));
    const i64 each = unit.empty() || unit == "s" ? 1000 : unit == "ms" ? 1 : unit == "m" ? 60'000 : 0;
    i64 v = 0;
    if (!each || !number(s.substr(0, n), &v) || v <= 0 || v > 86'400) return {};
    return v * each;
}

// The next {{name}} or {{secret:name}} from `at` on: where it starts and
// ends, and what is in it. Braces around anything else are text.
bool next_name(std::string_view s, size_t at, size_t* from, size_t* to, std::string_view* name) {
    for (size_t p = s.find("{{", at); p != std::string_view::npos; p = s.find("{{", p + 1)) {
        const size_t end = s.find("}}", p + 2);
        if (end == std::string_view::npos) return false;
        const std::string_view in = s.substr(p + 2, end - p - 2);
        std::string_view bare = in;
        if (bare.starts_with("secret:")) bare.remove_prefix(7);
        if (bare.empty() || !std::ranges::all_of(bare, name_char)) continue;
        *from = p, *to = end + 2, *name = in;
        return true;
    }
    return false;
}

// The file's names put in, a name's own too; secrets left named. "" or why not.
std::string put_names(const NetPage& page, std::string* text, int depth = 0) {
    std::string out;
    size_t at = 0, from = 0, to = 0;
    for (std::string_view name; next_name(*text, at, &from, &to, &name); at = to) {
        out.append(*text, at, from - at);
        if (name.starts_with("secret:")) {
            out.append(*text, from, to - from);
            continue;
        }
        const auto it = page.names.find(name);
        if (it == page.names.end()) return "nothing in the file says what {{" + std::string(name) + "}} is (@" + std::string(name) + " = ...)";
        if (depth >= 8) return "{{" + std::string(name) + "}} is made of itself";
        std::string value = it->second;
        if (std::string why = put_names(page, &value, depth + 1); !why.empty()) return why;
        out += value;
    }
    out.append(*text, at);
    *text = std::move(out);
    return {};
}

void secrets_of(std::string_view text, const std::string& origin, std::vector<NetSecret>* out) {
    size_t at = 0, from = 0, to = 0;
    for (std::string_view name; next_name(text, at, &from, &to, &name); at = to) {
        if (!name.starts_with("secret:")) continue;
        NetSecret s{std::string(name.substr(7)), origin};
        if (std::ranges::find(*out, s) == out->end()) out->push_back(std::move(s));
    }
}

using Values = std::map<std::string, std::string, std::less<>>;

std::string percent(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.' || c == '_' || c == '~') {
            out += c;
            continue;
        }
        char b[4];
        std::snprintf(b, sizeof b, "%%%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
        out += b;
    }
    return out;
}

std::string put_secrets(std::string_view text, const Values& values, bool in_url) {
    std::string out;
    size_t at = 0, from = 0, to = 0;
    for (std::string_view name; next_name(text, at, &from, &to, &name); at = to) {
        out += text.substr(at, from - at);
        const auto it = name.starts_with("secret:") ? values.find(name.substr(7)) : values.end();
        if (it == values.end()) out += text.substr(from, to - from);
        else out += in_url ? percent(it->second) : it->second;
    }
    return out += text.substr(at);
}

// A host and a port ("h:1", "[::1]:1", "h" with `usual`).
bool host_port(std::string_view s, int usual, std::string* host, int* port) {
    std::string_view h = s, p;
    if (s.starts_with('[')) {
        const size_t end = s.find(']');
        if (end == std::string_view::npos) return false;
        h = s.substr(1, end - 1), p = s.substr(end + 1);
        if (!p.empty() && p.front() != ':') return false;
    } else if (const size_t colon = s.find(':'); colon != std::string_view::npos) {
        h = s.substr(0, colon), p = s.substr(colon);
    }
    i64 n = usual;
    if (!p.empty() && !number(p.substr(1), &n)) return false;
    if (h.empty() || n < 1 || n > 65535) return false;
    // (Nothing in it that one reader of addresses takes for its end and
    // another does not: a secret's server must be the one asked.)
    if (!std::ranges::all_of(h, [&](char c) { return name_char(c) || static_cast<unsigned char>(c) >= 0x80 || (s.starts_with('[') && (c == ':' || c == '%')); })) return false;
    *host = lower(h), *port = static_cast<int>(n);
    return true;
}

std::string ends_trimmed(std::string_view s) {  // (the empty lines after it left out)
    while (!s.empty() && (s.back() == '\n' || space(s.back()))) {
        const size_t nl = s.rfind('\n');
        if (nl == std::string_view::npos) break;
        if (!trim(s.substr(nl)).empty()) break;
        s = s.substr(0, nl);
    }
    std::string out(s);
    std::erase(out, '\r');  // (a file's own line ends are not what is sent)
    return trim(out).empty() ? std::string() : out;
}

struct Lines {
    std::string_view text;
    u64 at = 0;
    bool next(u64* from, std::string_view* line) {
        if (at >= text.size()) return false;
        *from = at;
        const size_t nl = text.find('\n', at);
        const size_t end = nl == std::string_view::npos ? text.size() : nl;
        *line = text.substr(at, end - at);
        at = nl == std::string_view::npos ? text.size() : nl + 1;
        return true;
    }
};

void fault(NetBlock* b, u64 at, std::string why) {
    if (b->fault.empty()) b->fault = std::move(why), b->fault_at = at;
}

void read_note(NetBlock* b, u64 at, std::string_view line) {  // "# @timeout 5"
    line.remove_prefix(line.starts_with("//") ? 2 : 1);
    line = trim(line);
    if (line == "@no-redirect") b->follow = false;
    if (!line.starts_with("@timeout")) return;
    if (const auto ms = time_ms(line.substr(8))) b->timeout_ms = *ms;
    else fault(b, at, "@timeout takes seconds (5), or 300 ms, or 2 m");
}

void read_line(NetBlock* b, u64 at, std::string_view line) {  // "GET http://a/b HTTP/1.1"
    b->asks = true, b->line_at = at;
    std::vector<std::string_view> w = words(line);
    b->method = "GET";
    if (std::ranges::all_of(w[0], [](char c) { return c >= 'A' && c <= 'Z'; })) b->method = std::string(w[0]), w.erase(w.begin());
    if (w.empty()) return fault(b, at, b->method + " what? An address goes after it");
    b->target = std::string(w[0]);
    w.erase(w.begin());
    const std::string start = lower(b->target.substr(0, 6));
    b->kind = b->method == "TCP" ? NetKind::kTcp : b->method == "UDP" ? NetKind::kUdp
              : b->method == "WEBSOCKET" || start.starts_with("ws://") || start.starts_with("wss://") ? NetKind::kWebSocket : NetKind::kHttp;
    bool hex = false;
    for (const std::string_view x : w) {
        const bool raw = b->kind == NetKind::kTcp || b->kind == NetKind::kUdp;
        if (b->kind == NetKind::kHttp && x.starts_with("HTTP/")) continue;
        if (b->kind != NetKind::kHttp && x == "hex") hex = true;
        else if (b->kind != NetKind::kHttp && x == "text") hex = false;
        else if (raw && x == "crlf") b->crlf = true;
        else
            return fault(b, at, "\"" + std::string(x) + "\" is not read here: " +
                                    (raw ? "after the address go hex, text or crlf" : b->kind == NetKind::kHttp ? "a space in an address is written %20" : "after the address goes hex or text"));
    }
    b->pieces.push_back({.hex = hex});
}

}  // namespace

const char* net_kind_name(NetKind k) { return k == NetKind::kHttp ? "HTTP" : k == NetKind::kWebSocket ? "WebSocket" : k == NetKind::kTcp ? "TCP" : "UDP"; }

NetPage net_page(std::string_view text) {
    NetPage page;
    page.blocks.push_back({});
    enum { kBefore, kHeaders, kBody } in = kBefore;
    u64 body = 0;
    auto piece_done = [&](u64 end) {
        NetBlock& b = page.blocks.back();
        if (in != kBody || b.pieces.empty()) return;
        NetPiece& p = b.pieces.back();
        p.text = body < end ? ends_trimmed(text.substr(body, end - body)) : std::string();
        p.to = end;
    };
    Lines lines{text};
    u64 at = 0;
    for (std::string_view line; lines.next(&at, &line);) {
        NetBlock* b = &page.blocks.back();
        const std::string_view t = trim(line);
        if (t.starts_with("###") && line.starts_with('#')) {
            piece_done(at);
            if (in == kHeaders) b->head_end = at;
            b->to = at;
            page.blocks.push_back({.name = std::string(trim(t.substr(std::min(t.find_first_not_of('#'), t.size())))), .from = at});
            in = kBefore;
            continue;
        }
        if (in == kBody) {
            if (b->kind == NetKind::kHttp || !(t == "===" || t.starts_with("=== "))) continue;
            piece_done(at);
            NetPiece next{.hex = b->pieces.front().hex, .from = at};
            for (const std::string_view x : words(t.substr(3))) {
                if (x == "wait" || x == "wait-for-server") next.wait = true;
                else if (x == "hex") next.hex = true;
                else if (x == "text") next.hex = false;
                else fault(b, at, "\"" + std::string(x) + "\" is not read here: after === go wait, hex or text");
            }
            b->pieces.push_back(std::move(next));
            body = lines.at;
            continue;
        }
        const bool comment = t.starts_with('#') || t.starts_with("//");
        if (comment) {
            read_note(b, at, t);
        } else if (in == kBefore) {
            if (t.empty()) continue;
            if (t.starts_with('@')) {
                const size_t eq = t.find('=');
                const std::string_view name = trim(t.substr(1, eq == std::string_view::npos ? eq : eq - 1));
                if (eq == std::string_view::npos || name.empty() || !std::ranges::all_of(name, name_char)) fault(b, at, "a name is given as @name = value");
                else page.names.insert_or_assign(std::string(name), std::string(trim(t.substr(eq + 1))));
                continue;
            }
            read_line(b, at, t);
            in = kHeaders;
        } else if (t.empty()) {
            b->head_end = at;
            in = kBody, body = lines.at;
            if (!b->pieces.empty()) b->pieces.back().from = body;
        } else if (b->kind == NetKind::kTcp || b->kind == NetKind::kUdp) {
            fault(b, at, "an empty line goes before what is sent");
        } else if (const size_t colon = t.find(':'); colon == std::string_view::npos) {
            fault(b, at, "a header is NAME: VALUE, and an empty line goes before what is sent");
        } else {
            b->headers.emplace_back(trim(t.substr(0, colon)), trim(t.substr(colon + 1)));
        }
    }
    piece_done(text.size());
    NetBlock& last = page.blocks.back();
    if (in == kHeaders) last.head_end = text.size();
    last.to = text.size();
    return page;
}

const NetBlock* net_block_at(const NetPage& page, u64 at) {
    for (const NetBlock& b : page.blocks)
        if (at >= b.from && (at < b.to || &b == &page.blocks.back())) return &b;
    return nullptr;
}

int net_piece_at(const NetBlock& b, u64 at) {
    if (!b.asks || at < b.head_end) return -1;
    for (size_t i = b.pieces.size(); i-- > 0;)
        if (at >= b.pieces[i].from && b.pieces[i].to) return static_cast<int>(i);
    return -1;
}

std::string net_plan(const NetPage& page, const NetBlock& block, NetPlan* plan) {
    *plan = {};
    if (!block.fault.empty()) return block.fault;
    if (!block.asks) return "no request here";
    NetBlock& b = plan->block = block;
    std::string why = put_names(page, &b.target);
    for (auto& [name, value] : b.headers) {
        if (why.empty()) why = put_names(page, &name);
        if (why.empty()) why = put_names(page, &value);
    }
    for (NetPiece& p : b.pieces)
        if (why.empty()) why = put_names(page, &p.text);
    if (!why.empty()) return why;

    const bool raw = b.kind == NetKind::kTcp || b.kind == NetKind::kUdp;
    std::string scheme = b.kind == NetKind::kTcp ? "tcp" : b.kind == NetKind::kUdp ? "udp" : b.kind == NetKind::kWebSocket ? "ws" : "http";
    std::string rest = b.target;
    if (const size_t s = rest.find("://"); s != std::string::npos && std::ranges::all_of(rest.substr(0, s), name_char)) {
        const std::string said = lower(rest.substr(0, s));
        if (said != scheme && (raw || said != scheme + "s")) return "an address of " + std::string(net_kind_name(b.kind)) + "'s starts with " + scheme + "://" + (raw ? "" : " or " + scheme + "s://") + ", not " + said + "://";
        scheme = said, rest = rest.substr(s + 3);
    }
    plan->tls = scheme == "https" || scheme == "wss";
    const size_t end = std::min(rest.find_first_of("/?#"), rest.size());
    std::string_view server = std::string_view(rest).substr(0, end);
    if (const size_t user = server.rfind('@'); user != std::string_view::npos) {
        if (raw) return "TCP and UDP take HOST:PORT";
        server.remove_prefix(user + 1);
    }
    if (server.find("{{") != std::string_view::npos) return "a secret cannot say which server is asked: it is kept for one";
    if (!host_port(server, raw ? 0 : plan->tls ? 443 : 80, &plan->host, &plan->port) || (raw && end != rest.size()))
        return raw ? "TCP and UDP take HOST:PORT" : "\"" + std::string(server) + "\" is not a server's name";
    const bool usual = !raw && plan->port == (plan->tls ? 443 : 80);
    const std::string host = plan->host.find(':') == std::string::npos ? plan->host : "[" + plan->host + "]";
    plan->origin = scheme + "://" + host + (usual ? "" : ":" + std::to_string(plan->port));
    plan->url = scheme + "://" + rest;
    plan->shown = raw ? plan->origin : http_shown(plan->url);
    secrets_of(b.target, plan->origin, &plan->secrets);
    for (const auto& [name, value] : b.headers) secrets_of(name, plan->origin, &plan->secrets), secrets_of(value, plan->origin, &plan->secrets);
    for (const NetPiece& p : b.pieces) secrets_of(p.text, plan->origin, &plan->secrets);
    return {};
}

std::string net_fill(const NetPlan& plan, const Values& values, NetAsk* ask) {
    const NetBlock& b = plan.block;
    *ask = {};
    ask->kind = b.kind, ask->shown = plan.shown, ask->host = plan.host, ask->port = plan.port, ask->tls = plan.tls;
    for (const NetSecret& s : plan.secrets) {
        const auto it = values.find(s.name);
        if (it == values.end() || it->second.empty()) return "no secret \"" + s.name + "\" is kept for " + s.origin;
        const std::string shown = "{{secret:" + s.name + "}}";
        ask->hide.emplace_back(it->second, shown);
        // (As an answer may say it back: in JSON, in an address.)
        std::string q = json::quoted(it->second);
        q = q.substr(1, q.size() - 2);
        for (std::string other : {q, percent(it->second)})
            if (other != it->second) ask->hide.emplace_back(std::move(other), shown);
    }
    HttpAsk& h = ask->http;
    h.url = put_secrets(plan.url, values, true);
    h.method = b.kind == NetKind::kHttp ? b.method : "GET";
    // (A header would go to wherever the server says: not with a secret in it.)
    h.follow = b.follow && plan.secrets.empty();
    if (b.timeout_ms) h.timeout_ms = b.timeout_ms;
    ask->timeout_ms = b.timeout_ms ? b.timeout_ms : b.kind == NetKind::kUdp ? 5000 : 0;
    for (const auto& [name, said] : b.headers) {
        std::string value;
        // "Basic USER PASSWORD", which is sent as Base64 of the two.
        const std::vector<std::string_view> w = words(said);
        if (lower(name) == "authorization" && w.size() == 3 && lower(w[0]) == "basic") {
            const std::string both = to_base64(put_secrets(w[1], values, false) + ":" + put_secrets(w[2], values, false));
            value = "Basic " + both;
            if (!plan.secrets.empty()) ask->hide.emplace_back(both, "{{" + std::string(w[1]) + " and the password}}");
        } else {
            value = put_secrets(said, values, false);
        }
        h.headers.emplace_back(put_secrets(name, values, false), std::move(value));
    }
    std::ranges::stable_sort(ask->hide, std::ranges::greater(), [](const auto& x) { return x.first.size(); });

    const bool raw = b.kind == NetKind::kTcp || b.kind == NetKind::kUdp;
    for (const NetPiece& p : b.pieces) {
        if (p.text.empty()) continue;
        NetSend s{.hex = p.hex, .wait = p.wait};
        std::string why;
        if (p.hex) {
            if (!net_unhex(put_secrets(p.text, values, false), &s.bytes, &why)) return why;
        } else if (raw) {
            if (!net_unescape(p.text, b.crlf, &s.bytes, &why)) return why;
            s.bytes = put_secrets(s.bytes, values, false);
        } else {
            s.bytes = put_secrets(p.text, values, false);
        }
        ask->hex = ask->hex || p.hex;
        ask->sends.push_back(std::move(s));
    }
    if (raw) return {};
    if (b.kind == NetKind::kHttp && !ask->sends.empty()) {
        h.has_body = true, h.body = std::move(ask->sends[0].bytes);
        ask->sends.clear();
    }
    if (b.kind == NetKind::kWebSocket) {
        const size_t at = h.url.find("://") + 3;
        const std::string_view rest = std::string_view(h.url).substr(0, h.url.find('#')).substr(at);
        const size_t path = std::min(rest.find_first_of("/?"), rest.size());
        ask->path = std::string(rest.substr(path));
        if (!ask->path.starts_with('/')) ask->path = "/" + ask->path;
        if (const size_t user = rest.substr(0, path).rfind('@'); user != std::string_view::npos) return "a WebSocket's user and password go in a header: Authorization: Basic USER PASSWORD";
        HttpAsk as = h;  // (the same rules for its address and headers)
        as.url = (plan.tls ? "https://" : "http://") + std::string(rest);
        return http_ask_wrong(as);
    }
    return http_ask_wrong(h);
}

bool net_unescape(std::string_view text, bool crlf, std::string* out, std::string* why) {
    out->clear();
    bool broken = false;  // (the line ends in a line break of its own)
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\n') {
            if (!broken) *out += crlf ? "\r\n" : "\n";
            broken = false;
            continue;
        }
        broken = false;
        if (c != '\\') {
            *out += c;
            continue;
        }
        const char e = i + 1 < text.size() ? text[++i] : '\n';
        if (e == 'n') *out += '\n', broken = true;
        else if (e == 'r') *out += '\r';
        else if (e == 't') *out += '\t';
        else if (e == '0') *out += '\0';
        else if (e == '\\') *out += '\\';
        else if (unsigned v = 0; e == 'x' && i + 2 < text.size() && std::from_chars(&text[i + 1], &text[i + 1] + 2, v, 16).ptr == &text[i + 1] + 2)
            *out += static_cast<char>(v), i += 2;
        else
            return *why = "a \\ in what is sent is one of \\r \\n \\t \\0 \\x41, and \\\\ for itself", false;
    }
    return true;
}

bool net_unhex(std::string_view text, std::string* out, std::string* why) {
    out->clear();
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (std::isspace(static_cast<unsigned char>(c)) || c == ',' || c == ':') {
            ++i;
            continue;
        }
        if (c == '0' && i + 1 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
            i += 2;
            continue;
        }
        unsigned v = 0;
        if (i + 1 >= text.size() || !std::isxdigit(static_cast<unsigned char>(c)) || !std::isxdigit(static_cast<unsigned char>(text[i + 1])))
            return *why = "hex is two digits a byte (01 02 ff)", false;  // (not what was read: it may be a secret's)
        (void)std::from_chars(&text[i], &text[i] + 2, v, 16);
        *out += static_cast<char>(v);
        i += 2;
    }
    return true;
}

std::string net_hidden(std::string text, const std::vector<std::pair<std::string, std::string>>& hide, bool binary) {
    for (const auto& [value, shown] : hide) {
        if (value.empty()) continue;
        const std::string with = binary ? std::string(value.size(), '*') : shown;
        std::string out;
        size_t at = 0;
        for (size_t p = text.find(value); p != std::string::npos; p = text.find(value, at)) {
            out.append(text, at, p - at);
            out += with;
            at = p + value.size();
        }
        if (at) text = out.append(text, at);
    }
    return text;
}

}  // namespace blit
