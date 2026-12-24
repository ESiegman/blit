#pragma once
// The sockets blit asks a simulator over (boardsim.hpp): a Unix one by its
// path or a port of this machine's, never blocking, with what has come kept
// until it is taken.
#include <functional>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

class SimLink {
public:
    SimLink() = default;
    SimLink(const SimLink&) = delete;
    SimLink& operator=(const SimLink&) = delete;
    ~SimLink() { close(); }

    // Tried until someone listens there, `ms` passes, or `alive` says no.
    bool dial_unix(const std::string& path, int ms, const std::function<bool()>& alive);
    bool dial_port(u16 port, int ms, const std::function<bool()>& alive);
    void close();
    bool open() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    bool send(std::string_view bytes);
    // As much of it as the other end takes now, the rest at the next flush();
    // of more than kMost waiting, the newest are lost, as a serial port that
    // nobody reads loses them.
    void post(std::string_view bytes);
    void flush();
    bool pending() const { return !out_.empty(); }
    static constexpr size_t kMost = 64u << 10;
    // What is there now into `in`; false once the other end has closed.
    bool fill();
    // Waited for, `ms` at the most.
    bool wait(int ms);
    std::string in;

private:
    int fd_ = -1;
    std::string out_;
};

}  // namespace blit
