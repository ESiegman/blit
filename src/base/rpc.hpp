#pragma once
// The messages of language servers and debug adapters: JSON, each after a
// header that says how long it is ("Content-Length: n", a blank line), and
// the envelopes of the two protocols. One reader and one writer, for the
// client's side (lsp.cpp, dap.cpp) and that of the adapters that are blit
// itself (simdap.cpp, matlabdap.cpp, bundledap.cpp).
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// A message with its header; or put at the end of `to`.
std::string rpc_frame(std::string_view body);
void rpc_frame(std::string* to, std::string_view body);

// Messages cut out of what is read, which comes in pieces of any size.
class FrameReader {
public:
    // A message, or a text that is in none (a line a program printed where
    // its adapter writes: gdb lets it); none: more is to be read first.
    struct Got {
        enum Kind : u8 { kNone, kMessage, kText } kind = kNone;
        std::string_view text;  // (until the reader is next used)
    };
    // `most`: a message said to be longer is not believed: its header is a text.
    explicit FrameReader(size_t most = size_t{1} << 30) : most_(most) {}

    void feed(std::string_view bytes);
    Got next();
    // What was read last and is no message's: a line that had no end.
    std::string_view rest() const;

private:
    size_t most_;
    std::string in_;
    size_t at_ = 0;       // (what is before it has been given)
    size_t looked_ = 0;   // (no header begins before it)
    size_t length_ = 0;   // the message at at_, whose header has been read
    bool in_message_ = false;
};

// JSON-RPC 2.0: a question, and what is only told; `params` is JSON.
std::string rpc_request(u64 id, std::string_view method, std::string_view params);
std::string rpc_notice(std::string_view method, std::string_view params);
// Those up to their "params" (JSON and a "}" to follow), for one that is long.
std::string rpc_request_head(u64 id, std::string_view method);
std::string rpc_notice_head(std::string_view method);
// An answer to `id` (JSON, as it was asked with).
std::string rpc_answer(std::string_view id, std::string_view result);
std::string rpc_refusal(std::string_view id, int code, std::string_view message);

// The Debug Adapter Protocol's: `body` is JSON ("" none), `message` why it could not be done.
std::string dap_response(i64 seq, i64 to, std::string_view command, bool ok, std::string_view body = {}, std::string_view message = {});
std::string dap_request(i64 seq, std::string_view command, std::string_view arguments);
std::string dap_event(i64 seq, std::string_view name, std::string_view body);

}  // namespace blit
