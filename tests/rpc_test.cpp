// The messages of language servers and debug adapters (rpc.hpp): cut out of
// what is read however it is cut, a program's own lines among them, lengths
// that are wrong, and the envelopes.
#include <cstdio>
#include <string>
#include <string_view>

#include "json.hpp"
#include "rpc.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view got, std::string_view want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%.*s]\n", what, static_cast<int>(want.size()), want.data(), static_cast<int>(got.size()), got.data());
    ++failed;
}

// What a reader gives of bytes that come `piece` at a time: messages in <>, the texts between them as they are.
static std::string read(std::string_view bytes, size_t piece, size_t most = size_t{1} << 30) {
    FrameReader in(most);
    std::string out;
    for (size_t at = 0; at < bytes.size(); at += piece) {
        in.feed(bytes.substr(at, piece));
        for (FrameReader::Got m; (m = in.next()).kind != FrameReader::Got::kNone;)
            out += m.kind == FrameReader::Got::kMessage ? "<" + std::string(m.text) + ">" : std::string(m.text);
    }
    return out + "|" + std::string(in.rest());
}

int main() {
    const struct {
        const char* what;
        std::string bytes, want;
        size_t most = size_t{1} << 30;
    } kCases[] = {
        {"two messages", rpc_frame("{}") + rpc_frame("[1,2]"), "<{}><[1,2]>|"},
        {"an empty one", rpc_frame("") + rpc_frame("a"), "<><a>|"},
        {"another header before it, another after it", "Content-Type: x\r\nContent-Length: 1\r\nContent-Type: y\r\n\r\na" + rpc_frame("b"), "<a><b>|"},
        {"the header's name in small letters, no space", "content-length:1\r\n\r\na", "<a>|"},
        {"a program's lines before, between and after", "hello\n" + rpc_frame("a") + "one\ntwo\n" + rpc_frame("b") + "bye", "hello\n<a>one\ntwo\n<b>|bye"},
        {"a text with no line's end before a header", "hello" + rpc_frame("a"), "hello<a>|"},
        {"a message that has a header in it", rpc_frame(rpc_frame("a")), "<" + rpc_frame("a") + ">|"},
        {"the last of two lengths counts", "Content-Length: 9\r\nContent-Length: 1\r\n\r\na", "<a>|"},
        {"no number", "Content-Length: x\r\n\r\n" + rpc_frame("a"), "Content-Length: x\r\n\r\n<a>|"},
        {"longer than is believed", "Content-Length: 101\r\n\r\n" + rpc_frame("a"), "Content-Length: 101\r\n\r\n<a>|", 100},
        {"a length that no number holds", "Content-Length: 99999999999999999999999\r\n\r\n" + rpc_frame("a"), "Content-Length: 99999999999999999999999\r\n\r\n<a>|"},
        {"a message cut short is no text", "Content-Length: 5\r\n\r\nab", "|"},
        {"a header cut short is none either", "Content-Length: 5\r\n", "|"},
    };
    for (const auto& c : kCases)
        for (const size_t piece : {size_t{1}, size_t{2}, size_t{3}, size_t{7}, c.bytes.size()}) check(c.what, read(c.bytes, piece, c.most), c.want);

    // Thousands of small messages in one read (it does not take the square of their number).
    std::string many;
    for (int i = 0; i < 200'000; ++i) rpc_frame(&many, "{}");
    FrameReader in;
    in.feed(many);
    size_t n = 0;
    while (in.next().kind == FrameReader::Got::kMessage) ++n;
    check("many", std::to_string(n), "200000");

    check("a request", rpc_request(7, "a/b", R"({"x":1})"), R"({"jsonrpc":"2.0","id":7,"method":"a/b","params":{"x":1}})");
    check("its head", rpc_request_head(7, "a/b") + "null}", rpc_request(7, "a/b", "null"));
    check("a notice", rpc_notice("a/b", "{}"), R"({"jsonrpc":"2.0","method":"a/b","params":{}})");
    check("an answer", rpc_answer("\"q\"", "null"), R"({"jsonrpc":"2.0","id":"q","result":null})");
    check("a refusal", rpc_refusal("3", -32601, "not \"that\""), R"({"jsonrpc":"2.0","id":3,"error":{"code":-32601,"message":"not \"that\""}})");
    check("a debugger asked", dap_request(2, "next", "{}"), R"({"seq":2,"type":"request","command":"next","arguments":{}})");
    check("it answers", dap_response(3, 2, "next", true), R"({"seq":3,"type":"response","request_seq":2,"success":true,"command":"next"})");
    check("it cannot", dap_response(3, 2, "next", false, "{}", "no\nway"), R"({"seq":3,"type":"response","request_seq":2,"success":false,"command":"next","message":"no\nway","body":{}})");
    check("it tells", dap_event(4, "stopped", R"({"reason":"step"})"), R"({"seq":4,"type":"event","event":"stopped","body":{"reason":"step"}})");

    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
