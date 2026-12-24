// An HTTP request as curl is asked to make it, and curl's output as the
// answer (httpask.hpp): what may be asked, what goes where, redirects and
// 100 Continue on the way, headers said twice, errors in words.
#include <cstdio>
#include <string>

#include "httpask.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static HttpAsk ask(const char* url, const char* method = "GET") {
    HttpAsk a;
    a.url = url;
    a.method = method;
    return a;
}

static std::string config(const HttpAsk& a) { return http_curl(a, "/tmp/body", "blit/1").input; }
static std::string has(const std::string& text, const char* line) { return ("\n" + text).find("\n" + std::string(line) + "\n") != std::string::npos ? "yes" : "no"; }

static std::string said(const HttpAnswer& a) {
    if (!a.status) return "none: " + a.why;
    std::string out = std::to_string(a.status) + " " + a.url;
    for (const auto& [name, value] : a.headers) out += " [" + name + "=" + value + "]";
    return out + " " + a.body;
}

int main() {
    check("https", http_ask_wrong(ask("https://a.example/x")), "");
    check("HTTP, in capitals", http_ask_wrong(ask("HTTP://a.example")), "");
    check("a file", http_ask_wrong(ask("file:///etc/passwd")), "an address that starts with http:// or https:// is wanted");
    check("no host", http_ask_wrong(ask("https://")), "an address that starts with http:// or https:// is wanted");
    check("an option in the address", http_ask_wrong(ask("http://a\noutput = x")), "the address has a space or a line break in it (write a space as %20)");
    check("a method that is none", http_ask_wrong(ask("http://a", "GET /")), "\"GET /\" is not a method (GET, POST, PUT, ...)");
    HttpAsk bad = ask("http://a");
    bad.headers = {{"X-A", "1\r\nX-B: 2"}};
    check("a header in a header", http_ask_wrong(bad), "the header X-A has a line break in it");
    bad.headers = {{"X A", "1"}};
    check("a header's name", http_ask_wrong(bad), "\"X A\" is not a header's name");

    // Nothing of the request is among the arguments.
    HttpAsk a = ask("https://a.example/q?key=s3cret");
    a.headers = {{"Authorization", "Bearer \"t\\k\""}, {"X-Empty", ""}};
    std::string args;
    for (const std::string& w : http_curl(a, "", "blit/1").argv) args += w + " ";
    check("the arguments", args, "curl --config - ");
    check("a header, quoted", has(config(a), "header = \"Authorization: Bearer \\\"t\\\\k\\\"\""), "yes");
    check("a header with nothing in it", has(config(a), "header = \"X-Empty;\""), "yes");
    check("a GET names no method", has(config(a), "request = \"GET\""), "no");
    check("redirects", has(config(a), "location"), "yes");
    check("only to the web", has(config(a), "proto-redir = \"=http,https\""), "yes");
    check("no body", config(a).find("data-binary") == std::string::npos ? "none" : "one", "none");
    a.follow = false;
    a.timeout_ms = 1500;
    check("not followed", has(config(a), "location"), "no");
    check("its time", has(config(a), "max-time = \"1.500\""), "yes");
    HttpAsk p = ask("http://a", "POST");
    p.has_body = true;
    check("a body, from its file", has(config(p), "data-binary = \"@/tmp/body\""), "yes");
    check("a POST with one is left to curl (a redirect may make it a GET)", has(config(p), "request = \"POST\""), "no");
    check("its type not made up", has(config(p), "header = \"Content-Type:\""), "yes");
    p.headers = {{"content-type", "text/csv"}};
    check("its type as given", has(config(p), "header = \"Content-Type:\""), "no");
    p.method = "PUT";
    check("a PUT", has(config(p), "request = \"PUT\""), "yes");
    HttpAsk line = ask("http://a", "POST");
    line.has_body = true, line.body = "{\"a\":1}";
    check("a body of one line, in curl's own input", http_curl(line, "", "blit/1").input.find("data-raw = \"{\\\"a\\\":1}\"\n") != std::string::npos ? "yes" : "no", "yes");
    line.body = "a\nb";
    check("of two", http_curl(line, "", "blit/1").input.find("data-raw = \"a\\nb\"\n") != std::string::npos ? http_ask_wrong(line) : "no", "");
    line.body = std::string("a\0b", 3);
    check("not with a zero byte", http_ask_wrong(line), "the body has a zero byte in it");
    HttpAsk down = ask("http://a/x.zip");
    down.out_file = "/tmp/x.zip";
    check("an answer into a file, its headers read", has(config(down), "output = \"/tmp/x.zip\"") + has(config(down), "dump-header = \"-\"") + has(config(down), "include"), "yesyesno");
    check("a POST with nothing", has(config(ask("http://a", "POST")), "request = \"POST\""), "yes");
    check("a HEAD", has(config(ask("http://a", "HEAD")), "head"), "yes");

    const HttpAsk g = ask("http://a/x");
    const std::string at = "\nblit-url:http://a/x\n";
    check("an answer", said(http_answer(g, 0, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\nhello\r\n\r\nthere", at)), "200 http://a/x [content-type=text/plain] hello\r\n\r\nthere");
    check("HTTP/2, no words after the status", said(http_answer(g, 0, "HTTP/2 404 \r\nx-a: 1\r\n\r\n", at)), "404 http://a/x [x-a=1] ");
    check("said twice", said(http_answer(g, 0, "HTTP/1.1 200 OK\r\nVary: a\r\nSet-Cookie: x=1, 2\r\nvary: b\r\nSet-Cookie: y=2\r\n\r\n", at)),
          "200 http://a/x [vary=a, b] [set-cookie=x=1, 2\ny=2] ");
    check("continue, a redirect, then the answer",
          said(http_answer(g, 0, "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 302 Found\r\nLocation: /y\r\n\r\nHTTP/1.1 200 OK\r\nX: 1\r\n\r\nbody", "\nblit-url:http://a/y\n")),
          "200 http://a/y [x=1] body");
    check("a body that looks like an answer is the body", said(http_answer(g, 0, "HTTP/1.1 200 OK\r\n\r\nHTTP/1.1 500 No\r\n\r\n", at)), "200 http://a/x HTTP/1.1 500 No\r\n\r\n");
    HttpAsk stay = g;
    stay.follow = false;
    check("a redirect not followed", said(http_answer(stay, 0, "HTTP/1.1 302 Found\r\nLocation: /y\r\n\r\nHTTP/ is here", at)), "302 http://a/x [location=/y] HTTP/ is here");
    check("bytes that are not text", std::to_string(http_answer(g, 0, std::string("HTTP/1.1 200 OK\r\n\r\n\0\1\0", 22), at).body.size()), "3");
    check("no host of that name", said(http_answer(g, 6, "", "curl: (6) Could not resolve host: a\n" + at)), "none: Could not resolve host: a");
    check("out of time", said(http_answer(g, 28, "", "curl: (28) Operation timed out after 100 ms\n")), "none: timed out");
    check("too large", said(http_answer(g, 63, "", "curl: (63) Maximum file size exceeded\n")), "none: the answer is larger than 32 MB (max_bytes)");
    HttpAsk small = g;
    small.most = 4;
    check("too large, its size not said before", said(http_answer(small, 0, "HTTP/1.1 200 OK\r\n\r\nhello", at)), "none: the answer is larger than 4 bytes (max_bytes)");
    check("stopped", said(http_answer(g, 143, "", "")), "none: stopped");
    check("no curl", said(http_answer(g, -1, "", "curl is not installed on this machine")), "none: curl is not installed on this machine");
    check("not HTTP", said(http_answer(g, 0, "220 ftp ready\r\n", at)), "none: the answer is not HTTP");

    check("shown: no secrets", http_shown("https://me:pw@a.example:8080/x/y?token=1#z"), "https://a.example:8080/x/y");
    check("shown: as it is", http_shown("http://a.example/x@y"), "http://a.example/x@y");
    if (failed) return 1;
    std::puts("httpask: ok");
    return 0;
}
