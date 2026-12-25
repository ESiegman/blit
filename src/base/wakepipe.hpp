#pragma once
// What ends a thread's wait in poll() from another thread: a pipe whose
// reading end it polls beside its own descriptors (POLLIN), and that any
// thread writes a byte to. With it a thread that waits for a program or a
// socket need not look around a few times a second for what it was asked
// meanwhile, or for a stop (a std::stop_callback that pokes it). POSIX only.
#include <fcntl.h>
#include <unistd.h>

#include "process.hpp"

namespace blit {

class WakePipe {
public:
    WakePipe() {
        if (!pipe_cloexec(fds_)) fds_[0] = fds_[1] = -1;
        for (const int fd : fds_)
            if (fd >= 0) ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    }
    ~WakePipe() {
        for (const int fd : fds_)
            if (fd >= 0) ::close(fd);
    }
    WakePipe(const WakePipe&) = delete;
    WakePipe& operator=(const WakePipe&) = delete;

    int fd() const { return fds_[0]; }  // to be polled (-1: there was no pipe to be had)
    void poke() {
        const char byte = 1;
        if (fds_[1] >= 0) [[maybe_unused]] const ssize_t n = ::write(fds_[1], &byte, 1);  // (full: it is awake already)
    }
    void drain() {
        char buf[64];
        while (fds_[0] >= 0 && ::read(fds_[0], buf, sizeof buf) > 0) {}
    }
    // How long to wait (poll's: -1 for ever) with `fd` as what would end it:
    // where there is no pipe, it is looked around as often as before.
    static int most(int fd, int ms) { return fd >= 0 ? ms : ms < 0 || ms > 100 ? 100 : ms; }

private:
    int fds_[2] = {-1, -1};
};

}  // namespace blit
