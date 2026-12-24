#pragma once
// An HTTP request as curl is asked to make it, and curl's output as the
// answer: blit.http (luaapi_async.cpp). Pure functions, tested by
// tests/httpask_test.cpp. The address, the headers and the options go to
// curl through its standard input (--config -), never as its arguments,
// which every user of the machine can read: a header may hold a token.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct HttpAsk {
    std::string url, method = "GET";
    std::vector<std::pair<std::string, std::string>> headers;
    bool has_body = false;  // (the body itself is in a file: http_curl's; or, that "", here)
    std::string body;       // (text: no zero byte in it)
    std::string out_file;   // the answer's body written there, not given back ("": given back)
    bool follow = true;     // redirects followed (20 at most)
    i64 timeout_ms = 30'000;
    u64 most = 32u << 20;  // the most bytes an answer may have
};

// Why it cannot be asked ("" when it can): an address that is not http or
// https, a method or a header that would not be one line's.
std::string http_ask_wrong(const HttpAsk& ask);

// curl's arguments, and what it reads from its standard input. body_file:
// where the body is (used with has_body); agent: what blit calls itself.
struct HttpCurl {
    std::vector<std::string> argv;
    std::string input;
};
HttpCurl http_curl(const HttpAsk& ask, const std::string& body_file, const std::string& agent);

struct HttpAnswer {
    int status = 0;  // 0: there was no answer, and `why` says why
    std::string url;  // where it came from in the end (after redirects)
    std::vector<std::pair<std::string, std::string>> headers;  // names in small letters; one said twice, joined
    std::string body, why;
};
// What curl said: its exit code, its output (the headers of each answer on
// the way, then the body) and its errors.
HttpAnswer http_answer(const HttpAsk& ask, int code, std::string_view out, std::string_view err);

// An address as it may be shown and logged: no user, password, query or
// fragment, any of which may hold a secret.
std::string http_shown(std::string_view url);

}  // namespace blit
