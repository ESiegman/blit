#pragma once
// A TLS connection, its server's certificate checked against the system's:
// made by libcurl (the curl program's own library, opened when it is first
// wanted), which then only carries bytes. blit links no TLS of its own.
#include <sys/types.h>

#include <memory>
#include <string>

#include "common.hpp"

namespace blit {

class TlsLine {
public:
    ~TlsLine();
    TlsLine(const TlsLine&) = delete;
    TlsLine& operator=(const TlsLine&) = delete;

    // Connected (waits for up to timeout_ms), or null and why.
    static std::unique_ptr<TlsLine> open(const std::string& host, int port, int timeout_ms, std::string* why);
    int fd() const { return fd_; }  // to wait on; the line's own
    // As the system's send and recv give: -1 and errno (EAGAIN: wait on fd).
    ssize_t send(const char* data, size_t n);
    ssize_t recv(char* data, size_t n);
    const std::string& why() const { return why_; }  // (after a failure that errno has no words for)

private:
    TlsLine() = default;
    ssize_t gave(int code, size_t n);
    void* curl_ = nullptr;
    int fd_ = -1;
    std::string why_;
};

}  // namespace blit
