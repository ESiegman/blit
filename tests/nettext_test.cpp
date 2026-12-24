// Network requests written as text (nettext.hpp): what a file says, its
// names put in, whose a secret is, and the bytes that are sent.
#include <cstdio>
#include <functional>
#include <map>
#include <string>

#include "nettext.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}

static const std::string kFile = R"(@host = localhost:8080
@base = http://{{host}}/v1
# a comment
### List the users
# @timeout 5
GET {{base}}/users?q=a%20b HTTP/1.1
Accept: application/json
# not a header
Authorization: Bearer {{secret:api}}

### Add one
// @no-redirect
POST {{base}}/users
Content-Type: application/json

{
  "host": "{{host}}",

  "t": "{{ not a name }}"
}


###
WEBSOCKET ws://{{host}}/chat?x=1
X-Key: {{secret:api}}

hello
two
=== wait
later
=== hex
01 02

### raw
TCP localhost:7 crlf

A\tB
C\r\n
D\x41\\
### bytes
UDP [::1]:9 hex

0x01, 0x02 ff
)";

static u64 at(const char* what) { return kFile.find(what); }

static std::string plan_of(const std::string& text, NetPlan* plan, u64 where = 0) {
    const NetPage page = net_page(text);
    const NetBlock* b = net_block_at(page, where);
    return b ? net_plan(page, *b, plan) : "none";
}
// The plan's fault, then the filling's, then what is asked of the request
// (a function: the terms of a sum are worked out in any order).
static std::string filled(const std::string& planned, const NetPlan& p, const std::map<std::string, std::string, std::less<>>& secrets, NetAsk* a, const std::function<std::string()>& more = nullptr) {
    const std::string why = planned + net_fill(p, secrets, a);
    return more ? why + more() : why;
}
static std::string fault(const std::string& text) {
    NetPlan p;
    return plan_of(text, &p, text.size());
}
static std::string origin(const std::string& target) {
    NetPlan p;
    const std::string why = plan_of("GET " + target, &p);
    return why.empty() ? p.origin : "no: " + why;
}

int main() {
    const NetPage page = net_page(kFile);
    check("the parts", std::to_string(page.blocks.size()), "6");
    check("their names", page.blocks[1].name + "|" + page.blocks[2].name + "|" + page.blocks[3].name + "|", "List the users|Add one||");
    check("names only", page.blocks[0].asks ? "asks" : "none", "none");
    check("the part a place is in", net_block_at(page, at("Accept"))->name, "List the users");

    NetPlan p;
    NetAsk a;
    check("a GET", net_plan(page, page.blocks[1], &p), "");
    check("its address, names in names", p.url, "http://localhost:8080/v1/users?q=a%20b");
    check("as it is shown", p.shown, "http://localhost:8080/v1/users");
    check("its secret, and whose it is", p.secrets.size() == 1 ? p.secrets[0].key() : "?", "request:http://localhost:8080 api");
    check("no secret, not sent", net_fill(p, {}, &a), "no secret \"api\" is kept for http://localhost:8080");
    check("sent", net_fill(p, {{"api", "k\"1"}}, &a), "");
    check("its headers", a.http.headers.size() == 2 ? a.http.headers[1].first + "=" + a.http.headers[1].second : "?", "Authorization=Bearer k\"1");
    check("its time", std::to_string(a.http.timeout_ms), "5000");
    check("a secret follows no redirect", a.http.follow ? "yes" : "no", "no");
    check("what says it back", net_hidden("x k\"1 {\"a\":\"k\\\"1\"} k%221", a.hide, false), "x {{secret:api}} {\"a\":\"{{secret:api}}\"} {{secret:api}}");
    check("in bytes", net_hidden(std::string("\0k\"1\1", 5), a.hide, true), std::string("\0***\1", 5));

    check("a POST", filled(net_plan(page, page.blocks[2], &p), p, {}, &a), "");
    check("its body, as it is", a.http.body, "{\n  \"host\": \"localhost:8080\",\n\n  \"t\": \"{{ not a name }}\"\n}");
    check("no redirects", a.http.follow ? "yes" : "no", "no");

    check("a WebSocket", filled(net_plan(page, page.blocks[3], &p), p, {{"api", "s"}}, &a), "");
    check("whose", p.origin + " " + a.path, "ws://localhost:8080 /chat?x=1");
    std::string sends;
    for (const NetSend& s : a.sends) sends += (s.wait ? "wait " : "") + std::string(s.hex ? "hex " : "") + std::to_string(s.bytes.size()) + ":" + (s.hex ? "" : s.bytes) + "|";
    check("its messages", sends, "9:hello\ntwo|wait 5:later|hex 2:|");
    check("the message at a place", std::to_string(net_piece_at(page.blocks[3], at("two"))) + std::to_string(net_piece_at(page.blocks[3], at("later"))) + std::to_string(net_piece_at(page.blocks[3], at("X-Key"))), "01-1");

    check("TCP", filled(net_plan(page, page.blocks[4], &p), p, {}, &a), "");
    check("its text", a.sends[0].bytes, "A\tB\r\nC\r\nDA\\");
    check("where", a.host + " " + std::to_string(a.port), "localhost 7");
    check("UDP", filled(net_plan(page, page.blocks[5], &p), p, {}, &a), "");
    check("its bytes", a.sends[0].bytes, "\x01\x02\xff");
    check("a v6 address", a.host + " " + p.origin, "::1 udp://[::1]:9");

    check("whose: a port that is the usual one", origin("https://User:pw@API.example.com:443/x"), "https://api.example.com");
    check("whose: no scheme", origin("example.com/x"), "http://example.com");
    check("a secret in the server's name", origin("https://good.com{{secret:a}}/"), "no: a secret cannot say which server is asked: it is kept for one");
    check("a secret as a user", origin("https://{{secret:a}}@other.com/"), "https://other.com");
    check("a backslash, which some read as the end", origin("https://good.com\\@other.com/"), "https://other.com");
    check("a backslash in the server", origin("https://other.com\\x/"), "no: \"other.com\\x\" is not a server's name");
    check("not HTTP's", origin("ftp://a/"), "no: an address of HTTP's starts with http:// or https://, not ftp://");

    check("a secret in an address", filled(plan_of("GET http://a/?k={{secret:k}}", &p), p, {{"k", "a/b&c"}}, &a, [&] { return a.http.url; }), "http://a/?k=a%2Fb%26c");
    check("a user and a password", filled(plan_of("GET http://a/\nAuthorization: Basic ada {{secret:k}}", &p), p, {{"k", "pw"}}, &a, [&] { return a.http.headers[0].second; }), "Basic YWRhOnB3");
    check("hidden in Base64 too", net_hidden("got YWRhOnB3", a.hide, false), "got {{ada and the password}}");
    check("a secret with a line break", filled(plan_of("GET http://a/\nX: {{secret:k}}", &p), p, {{"k", "a\nb"}}, &a), "the header X has a line break in it");

    check("no such name", fault("GET http://{{nope}}/"), "nothing in the file says what {{nope}} is (@nope = ...)");
    check("a name of itself", fault("@a = {{a}}\nGET http://{{a}}/"), "{{a}} is made of itself");
    check("a space in an address", fault("GET http://a/b c"), "\"c\" is not read here: a space in an address is written %20");
    check("no empty line", fault("TCP a:1\nhello"), "an empty line goes before what is sent");
    check("no port", fault("TCP a\n\nhello"), "TCP and UDP take HOST:PORT");
    check("no header", fault("GET http://a/\n{}"), "a header is NAME: VALUE, and an empty line goes before what is sent");
    check("a time", fault("# @timeout soon\nGET http://a/"), "@timeout takes seconds (5), or 300 ms, or 2 m");
    check("half a byte", filled(plan_of("UDP a:1 hex\n\n012", &p), p, {}, &a), "hex is two digits a byte (01 02 ff)");
    check("a stray backslash", filled(plan_of("TCP a:1\n\n\\q", &p), p, {}, &a), "a \\ in what is sent is one of \\r \\n \\t \\0 \\x41, and \\\\ for itself");
    check("Windows' line ends", filled(plan_of("POST http://a/\r\nA: b\r\n\r\nx\r\ny\r\n", &p), p, {}, &a, [&] { return a.http.headers[0].second + a.http.body; }), "bx\ny");
    check("an empty file", fault(""), "no request here");
    std::puts(failed ? "nettext: failed" : "nettext: all passed");
    return failed != 0;
}
