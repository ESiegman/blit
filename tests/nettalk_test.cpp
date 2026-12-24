// Conversations as text (nettalk.hpp): TCP, UDP and a WebSocket's, with no
// socket: what is sent and when, what is shown; and HTTP answers shown.
#include <cstdio>
#include <string>

#include "nettalk.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}
static NetAsk ask_of(const std::string& text) {
    const NetPage page = net_page(text);
    NetPlan plan;
    NetAsk ask;
    std::string why = net_plan(page, page.blocks[0], &plan);
    why += net_fill(plan, {{"k", "hush"}}, &ask);
    if (!why.empty()) check("it reads", why, "");
    return ask;
}
static std::string out_of(NetTalk& t) {
    std::string out;
    for (const std::string& s : t.out()) out += "<" + s + ">";
    return out;
}
static std::string frame(int first, const std::string& bytes) { return std::string(1, static_cast<char>(first)) + static_cast<char>(bytes.size()) + bytes; }
static u32 zero() { return 0; }

int main() {
    // RFC 6455's own examples.
    check("the key's answer", ws_accept("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
    check("a masked frame", ws_frame(WsOp::kText, "Hello", 0x37fa213d), "\x81\x85\x37\xfa\x21\x3d\x7f\x9f\x4d\x51\x58");
    check("a longer one's size", ws_frame(WsOp::kBinary, std::string(300, 'x'), 0).substr(0, 4), std::string("\x82\xFE\x01\x2C", 4));
    {
        WsReader r;
        const std::string all = std::string("\x01\x03Hel", 5) + std::string("\x89\x01p", 3) + std::string("\x80\x02lo", 4);
        std::string got;
        for (const char c : all) {  // (a byte at a time)
            r.add({&c, 1});
            while (auto m = r.next()) got += std::to_string(static_cast<int>(m->op)) + ":" + m->bytes + " ";
        }
        check("a message in parts, a ping between", got, "9:p 1:Hello ");
        r.add(std::string("\x80\x01x", 3));
        (void)r.next();
        check("more of nothing", r.fault(), "the server's message is out of order");
    }

    NetTalk tcp(ask_of("TCP localhost:7\n\none\n=== wait\ntwo {{secret:k}}\n"), 1000, zero);
    check("TCP: nothing yet", out_of(tcp), "");
    tcp.connected(1010);
    check("the first", out_of(tcp), "<one>");
    tcp.came("he", 1020);
    check("the second, now", out_of(tcp), "<two hush>");
    tcp.came("say hu", 1030), tcp.came("sh\r\nbye\r\n", 1031);
    check("said", tcp.said(), "open, 2 sent, 3 received");
    tcp.ended("closed", 1040);
    check("all of it", tcp.view().text,
          "tcp://localhost:7\n\n"
          "\xE2\x86\x92    0.010  one\n"
          "\xE2\x86\x90    0.020  he\n"
          "\xE2\x86\x92    0.020  two {{secret:k}}\n"
          "\xE2\x86\x90    0.030  say {{secret:k}}\n            bye\n"
          "     0.040  closed by the server\n");

    NetTalk udp(ask_of("UDP localhost:9 hex\n\n01 02\n"), 0, zero);
    udp.connected(0);
    check("UDP: in hex", out_of(udp), "<\x01\x02>");
    check("how long it waits", std::to_string(udp.quiet_at()), "5000");
    udp.quiet(5000);
    check("no answer", udp.said() + (udp.failed() ? " failed" : ""), "no answer in 5 s failed");

    NetTalk ws(ask_of("WEBSOCKET ws://h:81/c?d\nHost: other\n\nhi\n"), 0, zero);
    ws.connected(0);
    check("the request", out_of(ws),
          "<GET /c?d HTTP/1.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\nSec-WebSocket-Version: 13\r\nHost: other\r\n\r\n>");
    const std::string open = "HTTP/1.1 101 Switching\r\nsec-websocket-accept: " + ws_accept("AAAAAAAAAAAAAAAAAAAAAA==") + "\r\n\r\n";
    ws.came(open.substr(0, 30), 1);
    check("half an answer", out_of(ws), "");
    ws.came(open.substr(30) + frame(0x81, "yo"), 2);
    check("the message", out_of(ws), "<" + ws_frame(WsOp::kText, "hi", 0) + ">");
    ws.came(frame(0x89, "p"), 3);
    check("a ping answered, not shown", out_of(ws) + ws.said(), "<" + ws_frame(WsOp::kPong, "p", 0) + ">open, 1 sent, 1 received");
    ws.came(frame(0x88, std::string("\x03\xE9", 2) + "gone"), 4);
    check("closed", ws.said(), "closed by the server (1001: gone)");
    NetTalk no(ask_of("WEBSOCKET ws://h/\n\nhi\n"), 0, zero);
    no.connected(0);
    no.came("HTTP/1.1 404 Not Found\r\n\r\n", 1);
    check("not opened", no.said(), "the server opened no WebSocket: 404 Not Found, 1 message not sent");
    NetTalk liar(ask_of("WEBSOCKET ws://h/\n\nhi\n"), 0, zero);
    liar.connected(0);
    liar.came("HTTP/1.1 101 x\r\nSec-WebSocket-Accept: no\r\n\r\n", 1);
    check("another's answer", liar.said(), "the server's answer is not to this request (Sec-WebSocket-Accept), 1 message not sent");

    const NetAsk get = ask_of("GET http://h/x?k={{secret:k}}\n");
    HttpAnswer a{.status = 200, .url = "http://h/x?k=hush", .headers = {{"content-type", "application/json"}}, .body = R"({"a":[1.50,{}],"b":"x: {hush,","c":[]})", .why = {}};
    check("an answer", net_reply_view(get, a, 34).text,
          "GET http://h/x\n200 OK   38 bytes   34 ms\ncontent-type: application/json\n\n{\n  \"a\": [\n    1.50,\n    {}\n  ],\n  \"b\": \"x: {{{secret:k}},\",\n  \"c\": []\n}\n");
    check("in short", net_reply_said(a, 1500), "200 OK, 38 bytes, 1.5 s");
    a = {.status = 404, .url = "http://h/x", .headers = {}, .body = std::string("\0hush\xff", 6), .why = {}};
    check("bytes", net_reply_view(get, a, 1).text, "GET http://h/x\n404 Not Found   6 bytes   1 ms\n\n00000000  00 2a 2a 2a 2a ff                                 .****.\n");
    a = {.status = 0, .url = {}, .headers = {}, .body = {}, .why = "Could not resolve host: h"};
    check("none", net_reply_view(get, a, 1).text, "GET http://h/x\nNo answer: Could not resolve host: h\n");
    check("not JSON", json_spread("{a"), "");
    std::puts(failed ? "nettalk: failed" : "nettalk: all passed");
    return failed != 0;
}
