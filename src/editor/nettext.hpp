#pragma once
// Network requests written as text (.http and .rest files): what the file
// says read into requests (HTTP, WebSocket, TCP, UDP), its names put in,
// and one of them made into the bytes to be sent. Pure functions, tested by
// tests/nettext_test.cpp; appnetpad.cpp sends them.
//
//     @host = http://localhost:8080        a name for the rest of the file
//     ### List the users                   a new request, and what it is called
//     # @timeout 5                         (seconds; @no-redirect too)
//     GET {{host}}/users
//     Authorization: Bearer {{secret:api}}
//
//     the body, after an empty line
//
//     ###
//     WEBSOCKET ws://localhost:8080/chat   TCP host:port, UDP host:port [hex] [crlf]
//
//     the first message
//     === wait                             the next, once something has come
//     the second message
//
// A secret is only ever named in the file: its value is the keychain's,
// kept for one server (NetSecret), and is put in as the request is sent.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "httpask.hpp"

namespace blit {

enum class NetKind : u8 { kHttp, kWebSocket, kTcp, kUdp };
const char* net_kind_name(NetKind k);  // "HTTP", "WebSocket" ...

// What is sent once, as it is written.
struct NetPiece {
    std::string text = {};
    bool hex = false;   // its bytes in hex, not its text
    bool wait = false;  // sent once something has come since the one before it
    u64 from = 0, to = 0;  // where it is in the file (its separator too)
};

struct NetBlock {
    std::string name = {};  // after its ###
    u64 from = 0, to = 0;   // its part of the file, the ### line too
    u64 line_at = 0;        // where its first line (GET ...) starts
    u64 head_end = 0;       // where its headers end
    bool asks = false;      // false: a part with no request in it (names, comments)
    NetKind kind = NetKind::kHttp;
    std::string method = {}, target = {};
    std::vector<std::pair<std::string, std::string>> headers = {};
    std::vector<NetPiece> pieces = {};  // an HTTP request's body is the only one
    bool crlf = false;             // lines of a text end in \r\n (TCP and UDP)
    bool follow = true;
    i64 timeout_ms = 0;            // (0: not said)
    std::string fault = {};        // what cannot be read, at `fault_at`
    u64 fault_at = 0;
};

struct NetPage {
    std::map<std::string, std::string, std::less<>> names;  // @name = value
    std::vector<NetBlock> blocks;
};
NetPage net_page(std::string_view text);
// The part of the file a place is in (null: none), and the piece of it (-1: in none).
const NetBlock* net_block_at(const NetPage& page, u64 at);
int net_piece_at(const NetBlock& b, u64 at);

// A secret a request names, and the one server it is kept for and sent to.
struct NetSecret {
    std::string name, origin;  // "api", "https://api.example.com"
    std::string key() const { return "request:" + origin + " " + name; }  // the keychain's
    bool operator==(const NetSecret&) const = default;
};

// A request with its names put in, its secrets still only named.
struct NetPlan {
    NetBlock block;      // target, headers and pieces filled in
    std::string url;     // whole, for HTTP and WebSocket
    std::string origin;  // "https://host:port", "tcp://host:port"
    std::string host;
    int port = 0;
    bool tls = false;
    std::vector<NetSecret> secrets;
    std::string shown;   // as it is said and logged: nothing after the path's end
};
// "" and *plan, or why it cannot be sent.
std::string net_plan(const NetPage& page, const NetBlock& block, NetPlan* plan);

struct NetSend {
    std::string bytes = {};
    bool hex = false;  // (a WebSocket's binary message; shown in hex)
    bool wait = false;
};
// A request ready to go: the secrets are in it.
struct NetAsk {
    NetKind kind = NetKind::kHttp;
    std::string shown, host, path;  // path: a WebSocket's, its query too
    int port = 0;
    bool tls = false, hex = false;
    HttpAsk http;  // (kHttp's; a WebSocket's url and headers)
    std::vector<NetSend> sends;
    i64 timeout_ms = 0;  // a conversation's: how long nothing may come before it ends (0: it stays open)
    std::vector<std::pair<std::string, std::string>> hide;  // what no answer may show, and what is shown for it
};
// `values`: each secret's by its name. "" and *ask, or why not.
std::string net_fill(const NetPlan& plan, const std::map<std::string, std::string, std::less<>>& values, NetAsk* ask);

// Text as TCP and UDP send it: \r \n \t \0 \\ and \x41 read; between lines a
// line break (\r\n if crlf), but none after one that ends in a written \n.
// False: a \ before anything else (*why).
bool net_unescape(std::string_view text, bool crlf, std::string* out, std::string* why);
// "01 02 ff", "0x01, 0x02", "0102ff".
bool net_unhex(std::string_view text, std::string* out, std::string* why);

// What no answer may show taken out of one: a text's replaced by its name,
// other bytes' by as many '*'.
std::string net_hidden(std::string text, const std::vector<std::pair<std::string, std::string>>& hide, bool binary);

}  // namespace blit
