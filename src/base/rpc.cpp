#include "rpc.hpp"

#include <algorithm>
#include <charconv>

#include "json.hpp"

namespace blit {

namespace {

constexpr std::string_view kLength = "content-length:", kOther = "content-", kBlank = "\r\n\r\n";

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

bool begins(std::string_view s, std::string_view lowered) {
    return s.size() >= lowered.size() && std::equal(lowered.begin(), lowered.end(), s.begin(), [](char a, char b) { return a == lower(b); });
}

// Where the length's header first is in s from `at` on.
size_t length_at(std::string_view s, size_t at = 0) {
    for (; at + kLength.size() <= s.size(); ++at)
        if (lower(s[at]) == 'c' && begins(s.substr(at), kLength)) return at;
    return std::string_view::npos;
}

// Of s, which ends where a line does, what is before the protocol's other
// headers at its end (Content-Type's): they are no one's text.
size_t before_headers(std::string_view s) {
    size_t keep = s.size();
    while (keep > 0) {
        const size_t prev = keep >= 2 ? s.rfind('\n', keep - 2) : std::string_view::npos;
        const size_t from = prev == std::string_view::npos ? 0 : prev + 1;
        const std::string_view line = s.substr(from, keep - from);
        if (!begins(line, kOther) || !line.ends_with("\r\n")) break;
        keep = from;
    }
    return keep;
}

}  // namespace

std::string rpc_frame(std::string_view body) {
    std::string out;
    rpc_frame(&out, body);
    return out;
}

void rpc_frame(std::string* to, std::string_view body) {
    to->append("Content-Length: ").append(std::to_string(body.size())).append(kBlank).append(body);
}

void FrameReader::feed(std::string_view bytes) {
    if (at_ && at_ >= in_.size() / 2) {  // (not at each message: what is left would be moved each time)
        in_.erase(0, at_);
        looked_ -= std::min(looked_, at_);
        at_ = 0;
    }
    in_.append(bytes);
}

FrameReader::Got FrameReader::next() {
    const std::string_view all = in_;
    const auto text = [&](size_t end) {
        const Got got{Got::kText, all.substr(at_, end - at_)};
        at_ = looked_ = end;
        return got;
    };
    for (;;) {
        if (in_message_) {
            if (all.size() - at_ < length_) return {};
            const Got got{Got::kMessage, all.substr(at_, length_)};
            at_ += length_;
            looked_ = at_;
            in_message_ = false;
            return got;
        }
        const std::string_view rest = all.substr(at_);
        size_t header = length_at(all, std::max(looked_, at_));
        if (header == std::string_view::npos) {
            // Whole lines are a text, but for those that may be headers of
            // the message to come; what follows the last may begin one.
            looked_ = std::max(at_, all.size() - std::min(all.size(), kLength.size() - 1));
            const size_t nl = rest.rfind('\n');
            const size_t end = nl == std::string_view::npos ? 0 : before_headers(rest.substr(0, nl + 1));
            if (end) return text(at_ + end);
            return {};
        }
        const size_t blank = all.find(kBlank, header);
        // (Of several before the blank line, the last is the message's.)
        for (size_t more = header; blank != std::string_view::npos && more != std::string_view::npos;) {
            header = more;
            more = length_at(all.substr(0, blank), more + 1);
        }
        if (header > at_) {
            const size_t end = at_ + before_headers(all.substr(at_, header - at_));
            if (end > at_) return text(end);
        }
        if (blank == std::string_view::npos) {
            looked_ = header;
            return {};
        }
        size_t num = header + kLength.size();
        while (num < blank && all[num] == ' ') ++num;
        size_t length = 0;
        const auto [p, bad] = std::from_chars(all.data() + num, all.data() + blank, length);
        if (bad != std::errc() || length > most_) return text(blank + kBlank.size());
        at_ = blank + kBlank.size();
        length_ = length;
        in_message_ = true;
    }
}

std::string_view FrameReader::rest() const {
    const std::string_view all = std::string_view(in_).substr(at_);
    return in_message_ || length_at(all) != std::string_view::npos ? std::string_view() : all;
}

std::string rpc_request_head(u64 id, std::string_view method) {
    std::string m = R"({"jsonrpc":"2.0","id":)" + std::to_string(id) + R"(,"method":)";
    json::quote(m, method);
    return m + R"(,"params":)";
}

std::string rpc_request(u64 id, std::string_view method, std::string_view params) { return rpc_request_head(id, method).append(params) + "}"; }

std::string rpc_notice_head(std::string_view method) {
    std::string m = R"({"jsonrpc":"2.0","method":)";
    json::quote(m, method);
    return m + R"(,"params":)";
}

std::string rpc_notice(std::string_view method, std::string_view params) { return rpc_notice_head(method).append(params) + "}"; }

std::string rpc_answer(std::string_view id, std::string_view result) {
    return std::string(R"({"jsonrpc":"2.0","id":)").append(id).append(R"(,"result":)").append(result) + "}";
}

std::string rpc_refusal(std::string_view id, int code, std::string_view message) {
    std::string m = std::string(R"({"jsonrpc":"2.0","id":)").append(id) + R"(,"error":{"code":)" + std::to_string(code) + R"(,"message":)";
    json::quote(m, message);
    return m + "}}";
}

std::string dap_response(i64 seq, i64 to, std::string_view command, bool ok, std::string_view body, std::string_view message) {
    std::string m = R"({"seq":)" + std::to_string(seq) + R"(,"type":"response","request_seq":)" + std::to_string(to) + R"(,"success":)" + (ok ? "true" : "false") + R"(,"command":)";
    json::quote(m, command);
    if (!message.empty()) m += R"(,"message":)", json::quote(m, message);
    if (!body.empty()) m.append(R"(,"body":)").append(body);
    return m + "}";
}

std::string dap_request(i64 seq, std::string_view command, std::string_view arguments) {
    std::string m = R"({"seq":)" + std::to_string(seq) + R"(,"type":"request","command":)";
    json::quote(m, command);
    return m.append(R"(,"arguments":)").append(arguments) + "}";
}

std::string dap_event(i64 seq, std::string_view name, std::string_view body) {
    std::string m = R"({"seq":)" + std::to_string(seq) + R"(,"type":"event","event":)";
    json::quote(m, name);
    return m.append(R"(,"body":)").append(body) + "}";
}

}  // namespace blit
