// A TLS connection by libcurl (tlsline.hpp).
#include "tlsline.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <dlfcn.h>

namespace blit {

namespace {

// What is used of <curl/curl.h>, whose numbers never change (a build needs
// no headers of it).
constexpr int kOk = 0, kAgain = 81;
constexpr int kOptUrl = 10002, kOptErrorBuffer = 10010, kOptCaInfo = 10065, kOptNoSignal = 99, kOptConnectOnly = 141, kOptHttpVersion = 84, kOptConnectTimeoutMs = 156;
constexpr int kInfoActiveSocket = 0x500000 + 44;
constexpr long kHttp11 = 2, kGlobalAll = 3;

struct Lib {
    int (*global_init)(long) = nullptr;
    void* (*easy_init)() = nullptr;
    void (*easy_cleanup)(void*) = nullptr;
    int (*setopt)(void*, int, ...) = nullptr;
    int (*getinfo)(void*, int, ...) = nullptr;
    int (*perform)(void*) = nullptr;
    const char* (*strerror)(int) = nullptr;
    int (*send)(void*, const void*, size_t, size_t*) = nullptr;
    int (*recv)(void*, void*, size_t, size_t*) = nullptr;
    bool good = false;
};

const Lib& lib() {
    static const Lib made = [] {
        Lib l;
        void* h = nullptr;
#if defined(__APPLE__)
        for (const char* n : {"/usr/lib/libcurl.4.dylib", "libcurl.4.dylib"})
#else
        for (const char* n : {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"})
#endif
            if ((h = ::dlopen(n, RTLD_NOW | RTLD_LOCAL))) break;
        if (!h) return l;
        bool all = true;
        const auto get = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(::dlsym(h, name));
            all = all && fn;
        };
        get(l.global_init, "curl_global_init"), get(l.easy_init, "curl_easy_init"), get(l.easy_cleanup, "curl_easy_cleanup");
        get(l.setopt, "curl_easy_setopt"), get(l.getinfo, "curl_easy_getinfo"), get(l.perform, "curl_easy_perform");
        get(l.strerror, "curl_easy_strerror"), get(l.send, "curl_easy_send"), get(l.recv, "curl_easy_recv");
        l.good = all && l.global_init(kGlobalAll) == kOk;
        return l;
    }();
    return made;
}

}  // namespace

std::unique_ptr<TlsLine> TlsLine::open(const std::string& host, int port, int timeout_ms, std::string* why) {
    const Lib& l = lib();
    if (!l.good) return *why = "TLS needs curl's library (libcurl), which is not installed here", nullptr;
    std::unique_ptr<TlsLine> line(new TlsLine);
    if (!(line->curl_ = l.easy_init())) return *why = "curl's library did not start", nullptr;
    void* const c = line->curl_;
    const std::string url = "https://" + (host.find(':') == std::string::npos ? host : "[" + host + "]") + ":" + std::to_string(port) + "/";
    char said[256] = "";  // (CURL_ERROR_SIZE)
    l.setopt(c, kOptUrl, url.c_str());
    l.setopt(c, kOptErrorBuffer, said);
    l.setopt(c, kOptNoSignal, 1L);
    l.setopt(c, kOptConnectOnly, 1L);
    l.setopt(c, kOptHttpVersion, kHttp11);  // (what is asked for over it is not HTTP/2)
    l.setopt(c, kOptConnectTimeoutMs, static_cast<long>(timeout_ms));
    // (As the curl program does, and its library by itself does not.)
    for (const char* name : {"CURL_CA_BUNDLE", "SSL_CERT_FILE"})
        if (const char* file = std::getenv(name); file && *file) {
            l.setopt(c, kOptCaInfo, file);
            break;
        }
    const int code = l.perform(c);
    int fd = -1;
    if (code == kOk) l.getinfo(c, kInfoActiveSocket, &fd);
    if (code != kOk || fd < 0) *why = said[0] ? said : code != kOk ? l.strerror(code) : "no connection";
    l.setopt(c, kOptErrorBuffer, static_cast<char*>(nullptr));  // (it goes with this call)
    if (code != kOk || fd < 0) return nullptr;
    line->fd_ = fd;
    return line;
}

TlsLine::~TlsLine() {
    if (curl_) lib().easy_cleanup(curl_);
}

ssize_t TlsLine::gave(int code, size_t n) {
    if (code == kOk) return static_cast<ssize_t>(n);
    errno = code == kAgain ? EAGAIN : EIO;
    if (code != kAgain) why_ = lib().strerror(code);
    return -1;
}

ssize_t TlsLine::send(const char* data, size_t n) {
    size_t done = 0;
    const int code = lib().send(curl_, data, n, &done);  // (first: it fills in `done`)
    return gave(code, done);
}

ssize_t TlsLine::recv(char* data, size_t n) {
    size_t done = 0;
    const int code = lib().recv(curl_, data, n, &done);  // (first: it fills in `done`)
    return gave(code, done);
}

}  // namespace blit
