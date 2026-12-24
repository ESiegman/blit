// Conversations and answers as text (nettalk.hpp).
#include "nettalk.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "base64.hpp"
#include "json.hpp"

namespace blit {

namespace {

constexpr u8 kPlain = 0, kAccent = 3, kQuiet = 4, kFault = 5;  // (viewtext.hpp's styles)
constexpr i64 kOpening = 10'000;           // ms for a WebSocket's request to be answered
constexpr size_t kMostKept = 4u << 20;    // of a conversation
constexpr size_t kMostShown = 8u << 20;   // of an answer's body
constexpr size_t kMostHex = 256u << 10;   // of it in hex: 16 to a line

std::string size_said(u64 n) {
    char b[40];
    if (n < 1024) return std::to_string(n) + (n == 1 ? " byte" : " bytes");
    if (n < (1u << 20)) std::snprintf(b, sizeof b, "%.1f KB", static_cast<double>(n) / 1024.0);
    else std::snprintf(b, sizeof b, "%.1f MB", static_cast<double>(n) / 1048576.0);
    return b;
}

std::string time_said(i64 ms) {
    if (ms < 1000) return std::to_string(ms) + " ms";
    if (ms % 1000 == 0) return std::to_string(ms / 1000) + " s";
    char b[40];
    std::snprintf(b, sizeof b, "%.1f s", static_cast<double>(ms) / 1000.0);
    return b;
}

std::string_view reason(int status) {
    static constexpr std::pair<int, std::string_view> kReasons[] = {
        {200, "OK"}, {201, "Created"}, {202, "Accepted"}, {204, "No Content"}, {206, "Partial Content"}, {301, "Moved Permanently"}, {302, "Found"}, {303, "See Other"},
        {304, "Not Modified"}, {307, "Temporary Redirect"}, {308, "Permanent Redirect"}, {400, "Bad Request"}, {401, "Unauthorized"}, {403, "Forbidden"}, {404, "Not Found"},
        {405, "Method Not Allowed"}, {406, "Not Acceptable"}, {409, "Conflict"}, {410, "Gone"}, {413, "Content Too Large"}, {415, "Unsupported Media Type"},
        {422, "Unprocessable Content"}, {429, "Too Many Requests"}, {500, "Internal Server Error"}, {501, "Not Implemented"}, {502, "Bad Gateway"},
        {503, "Service Unavailable"}, {504, "Gateway Timeout"}};
    for (const auto& [code, said] : kReasons)
        if (code == status) return said;
    return {};
}

std::string status_said(int status) { return std::to_string(status) + (reason(status).empty() ? "" : " " + std::string(reason(status))); }

// 16 bytes to a line: their place, their hex, their text.
void put_hex(ViewText* v, std::string_view bytes, std::string_view indent) {
    char b[8];
    for (size_t at = 0; at < bytes.size(); at += 16) {
        const std::string_view row = bytes.substr(at, 16);
        std::string hex, text;
        for (size_t i = 0; i < 16; ++i) {
            if (i == 8) hex += ' ';
            if (i >= row.size()) {
                hex += "   ";
                continue;
            }
            const u8 c = static_cast<u8>(row[i]);
            std::snprintf(b, sizeof b, "%02x ", static_cast<unsigned>(c));
            hex += b;
            text += c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '.';
        }
        char place[24];
        std::snprintf(place, sizeof place, "%08zx  ", at);
        if (at) v->put(indent);
        v->put(place, kQuiet);
        v->put(hex);
        v->put(" " + text, kQuiet);
        v->end();
    }
}

// Lines of text, a \r before a line's end left out, others shown.
void put_lines(ViewText* v, std::string_view text, std::string_view indent, u8 style = kPlain) {
    if (text.ends_with('\n')) text.remove_suffix(1);
    bool first = true;
    while (true) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (!first) v->put(indent);
        first = false;
        v->put(line, style);
        v->end();
        if (nl == std::string_view::npos) return;
        text.remove_prefix(nl + 1);
    }
}

}  // namespace

bool net_is_text(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const u8 c = static_cast<u8>(s[i]);
        if (c < 0x20 && c != '\n' && c != '\r' && c != '\t' && c != 0x1B) return false;
        if (c == 0x7F) return false;
        const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        if (!n || i + n > s.size()) return false;
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<u8>(s[i + k]) & 0xC0) != 0x80) return false;
        i += n;
    }
    return true;
}

std::string json_spread(std::string_view text) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return {};
    std::string out;
    size_t depth = 0;
    const auto line = [&] { out += '\n', out.append(depth * 2, ' '); };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (std::isspace(static_cast<unsigned char>(c))) continue;
        if (c == '"') {
            const size_t from = i++;
            while (i < text.size() && text[i] != '"') i += text[i] == '\\' ? 2 : 1;
            out += text.substr(from, i + 1 - from);
        } else if (c == '{' || c == '[') {
            size_t next = i + 1;
            while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next]))) ++next;
            out += c;
            if (next < text.size() && (text[next] == '}' || text[next] == ']')) out += text[next], i = next;
            else ++depth, line();
        } else if (c == '}' || c == ']') {
            depth -= depth > 0;
            line();
            out += c;
        } else if (c == ',') {
            out += c;
            line();
        } else if (c == ':') {
            out += ": ";
        } else {
            out += c;
        }
    }
    return out;
}

// ---------------------------------------------------------------- an HTTP answer

std::string net_reply_said(const HttpAnswer& a, i64 ms) {
    if (!a.status) return a.why;
    return status_said(a.status) + ", " + size_said(a.body.size()) + ", " + time_said(ms);
}

ViewText net_reply_view(const NetAsk& ask, const HttpAnswer& a, i64 ms) {
    ViewText v;
    v.put(ask.http.method + " " + ask.shown, kQuiet);
    v.end();
    if (!a.status) {
        v.put("No answer: " + net_hidden(a.why, ask.hide, false), kFault);
        v.end();
        return v;
    }
    v.put(status_said(a.status), a.status >= 400 ? kFault : kAccent);
    v.put("   " + size_said(a.body.size()) + "   " + time_said(ms), kQuiet);
    if (const std::string from = http_shown(a.url); from != ask.shown && !from.empty() && from != ask.shown + "/") v.put("   from " + net_hidden(from, ask.hide, false), kQuiet);
    v.end();
    bool json = false;
    for (const auto& [name, value] : a.headers) {
        if (name == "content-type") json = value.find("json") != std::string::npos;
        v.put(name + ": ", kQuiet);
        put_lines(&v, net_hidden(value, ask.hide, false), "  ");
    }
    if (a.body.empty()) return v;
    v.end();
    const std::string_view all = a.body;
    if (!net_is_text(all)) {
        put_hex(&v, net_hidden(std::string(all.substr(0, kMostHex)), ask.hide, true), {});
        if (all.size() > kMostHex) v.put("The first " + size_said(kMostHex) + " of " + size_said(all.size()), kQuiet), v.end();
        return v;
    }
    if (all.size() > kMostShown) {
        put_lines(&v, net_hidden(std::string(all.substr(0, all.rfind('\n', kMostShown) == std::string_view::npos ? kMostShown : all.rfind('\n', kMostShown))), ask.hide, false), {});
        v.put("The first " + size_said(kMostShown) + " of " + size_said(all.size()), kQuiet), v.end();
        return v;
    }
    const std::string spread = json || all.starts_with('{') || all.starts_with('[') ? json_spread(all) : std::string();
    put_lines(&v, net_hidden(spread.empty() ? a.body : spread, ask.hide, false), {});
    return v;
}

// ---------------------------------------------------------------- a conversation

NetTalk::NetTalk(NetAsk ask, i64 now, std::function<u32()> random) : ask_(std::move(ask)), started_(now), last_(now), random_(std::move(random)) {
    if (ask_.kind != NetKind::kWebSocket) return;
    std::string bytes;
    for (int i = 0; i < 4; ++i)
        for (u32 r = random_(), k = 0; k < 4; ++k, r >>= 8) bytes += static_cast<char>(r & 0xFF);
    key_ = to_base64(bytes);
}

void NetTalk::add(Entry::Way way, bool hex, std::string bytes, i64 now) {
    kept_ += bytes.size();
    // (A stream has no messages: what comes with nothing sent between is one.)
    if (ask_.kind == NetKind::kTcp && way == Entry::kCame && !entries_.empty() && entries_.back().way == Entry::kCame && entries_.back().bytes.size() < 65536) entries_.back().bytes += bytes;
    else entries_.push_back({way, now - started_, hex, std::move(bytes)});
    while (kept_ > kMostKept && entries_.size() > 1) kept_ -= entries_.front().bytes.size(), entries_.pop_front(), ++dropped_;
}

void NetTalk::put(const NetSend& s, i64 now) {
    out_.push_back(ask_.kind == NetKind::kWebSocket ? ws_frame(s.hex ? WsOp::kBinary : WsOp::kText, s.bytes, random_()) : s.bytes);
    add(Entry::kSent, s.hex, s.bytes, now);
    ++sent_, heard_ = false, last_ = now;
}

void NetTalk::go_on(i64 now) {
    while (state_ == kOpen && next_ < ask_.sends.size() && (!ask_.sends[next_].wait || heard_)) put(ask_.sends[next_++], now);
}

void NetTalk::connected(i64 now) {
    if (state_ != kConnecting || line_up_) return;
    line_up_ = true, last_ = now;
    if (ask_.kind == NetKind::kWebSocket) {
        const std::string host = ask_.host.find(':') == std::string::npos ? ask_.host : "[" + ask_.host + "]";
        out_.push_back(ws_request(host + (ask_.port == (ask_.tls ? 443 : 80) ? "" : ":" + std::to_string(ask_.port)), ask_.path, key_, ask_.http.headers));
        return;
    }
    state_ = kOpen;
    go_on(now);
}

void NetTalk::came(std::string_view bytes, i64 now) {
    if (state_ == kEnded) return;
    last_ = now;
    if (ask_.kind == NetKind::kWebSocket) {
        if (state_ == kOpen) ws_.add(bytes);
        else {
            head_ += bytes;
            size_t used = 0;
            std::string why;
            if (!ws_answer(head_, key_, &used, &why)) return;
            if (!why.empty()) {
                if (const std::string rest = head_.substr(used); !rest.empty()) add(Entry::kCame, false, rest, now);
                return end(why, true, now);
            }
            state_ = kOpen;
            ws_.add(std::string_view(head_).substr(used));
            head_.clear();
            go_on(now);
        }
        return take_ws(now);
    }
    ++came_, heard_ = true;
    add(Entry::kCame, ask_.hex, std::string(bytes), now);
    go_on(now);
}

void NetTalk::take_ws(i64 now) {
    while (std::optional<WsMessage> m = ws_.next()) {
        if (m->op == WsOp::kPing) out_.push_back(ws_frame(WsOp::kPong, m->bytes, random_()));
        else if (m->op == WsOp::kClose) {
            out_.push_back(ws_frame(WsOp::kClose, std::string_view(m->bytes).substr(0, 2), random_()));
            const std::string said = ws_close_said(m->bytes);
            return end("closed by the server" + (said.empty() ? "" : " (" + said + ")"), false, now);
        } else if (m->op != WsOp::kPong) {
            ++came_, heard_ = true;
            add(Entry::kCame, m->op == WsOp::kBinary, std::move(m->bytes), now);
            go_on(now);
        }
    }
    if (!ws_.fault().empty()) end(ws_.fault(), true, now);
}

void NetTalk::end(const std::string& why, bool failed, i64 now) {
    if (state_ == kEnded) return;
    state_ = kEnded, failed_ = failed;
    why_ = net_hidden(why, ask_.hide, false);
    if (const size_t left = ask_.sends.size() - next_; left) why_ += ", " + std::to_string(left) + (left == 1 ? " message" : " messages") + " not sent";
    add(Entry::kNote, false, why_, now);
}

void NetTalk::ended(const std::string& why, i64 now) {
    const bool good = why == "closed" && state_ == kOpen;
    end(good ? "closed by the server" : why == "closed" ? "the server closed the connection" : why, !good, now);
}

bool NetTalk::send(const NetAsk& more, i64 now) {
    if (state_ != kOpen) return false;
    for (const auto& h : more.hide)
        if (std::ranges::find(ask_.hide, h) == ask_.hide.end()) ask_.hide.push_back(h);
    std::ranges::stable_sort(ask_.hide, std::ranges::greater(), [](const auto& x) { return x.first.size(); });
    for (const NetSend& s : more.sends) put(s, now);
    return true;
}

void NetTalk::stop(const std::string& why, i64 now) {
    if (state_ == kOpen && ask_.kind == NetKind::kWebSocket) out_.push_back(ws_frame(WsOp::kClose, std::string_view("\x03\xE8", 2), random_()));  // (1000)
    end(why, false, now);
}

std::vector<std::string> NetTalk::out() { return std::exchange(out_, {}); }

i64 NetTalk::quiet_at() const {
    if (state_ == kConnecting) return line_up_ ? last_ + kOpening : 0;  // (a server that never answers a WebSocket's request)
    return ask_.timeout_ms && state_ == kOpen ? last_ + ask_.timeout_ms : 0;
}

void NetTalk::quiet(i64 now) {
    const i64 at = quiet_at();
    if (!at || now < at) return;
    const std::string waited = time_said(state_ == kOpen ? ask_.timeout_ms : kOpening);
    if (state_ == kOpen && came_) stop("ended: nothing more in " + waited, now);
    else end("no answer in " + waited, true, now);
}

std::string NetTalk::said() const {
    if (state_ == kConnecting) return "connecting";
    if (state_ == kEnded) return why_;
    return "open, " + std::to_string(sent_) + " sent, " + std::to_string(came_) + " received";
}

ViewText NetTalk::view() const {
    ViewText v;
    v.put(ask_.shown, kQuiet);
    v.end();
    if (state_ != kEnded) v.put(said(), kAccent), v.end();
    if (dropped_) v.put("(" + std::to_string(dropped_) + " earlier left out)", kQuiet), v.end();
    if (!entries_.empty()) v.end();
    static constexpr std::string_view kIndent = "            ";
    for (const Entry& e : entries_) {
        char at[24];
        std::snprintf(at, sizeof at, "%7.3f  ", static_cast<double>(e.ms) / 1000.0);
        v.put(e.way == Entry::kSent ? "\xE2\x86\x92" : e.way == Entry::kCame ? "\xE2\x86\x90" : " ", kAccent);
        v.put("  " + std::string(at), kQuiet);
        if (e.way == Entry::kNote) v.put(e.bytes, failed_ ? kFault : kQuiet), v.end();
        else if (e.bytes.empty()) v.put("(empty)", kQuiet), v.end();
        else if (e.hex || !net_is_text(e.bytes)) put_hex(&v, net_hidden(e.bytes, ask_.hide, true), kIndent);
        else put_lines(&v, net_hidden(e.bytes, ask_.hide, false), kIndent);
    }
    return v;
}

}  // namespace blit
