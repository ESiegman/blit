// A serial port whose new speed the system refuses (src/agentcore/serial.cpp):
// it keeps the speed and framing it had. The port is a pseudo-terminal, and
// this program's own ioctl refuses the speed, as a USB bridge's driver does
// one it cannot make. Linux's way of setting it (a Mac's is another call).
#include <fcntl.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <termios.h>
#include <unistd.h>

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <string>

#include "serial.hpp"

namespace blit {
u32 serial_linux_speed_now(int fd);  // (serial_linux.cpp)
}
using namespace blit;

namespace {
int refuse = 0;  // (how many of the next speeds are refused)
int failed = 0;

void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// The speed, and how many stop bits (a pseudo-terminal keeps no other framing).
std::string now(int fd) {
    termios t{};
    if (::tcgetattr(fd, &t) != 0) return "none";
    const speed_t s = ::cfgetospeed(&t);
    const u32 other = serial_linux_speed_now(fd);
    return (other ? std::to_string(other) : s == B115200 ? "115200" : s == B9600 ? "9600" : "another") + (t.c_cflag & CSTOPB ? " 2" : " 1");
}
}  // namespace

extern "C" int ioctl(int fd, unsigned long request, ...);
extern "C" int ioctl(int fd, unsigned long request, ...) {
    va_list ap;
    va_start(ap, request);
    void* const arg = va_arg(ap, void*);
    va_end(ap);
    constexpr unsigned long kSetSpeed = 0x402C542B;  // (TCSETS2, whose header cannot be had with termios.h)
    if (request == kSetSpeed && refuse > 0) return --refuse, errno = EINVAL, -1;
    return static_cast<int>(::syscall(SYS_ioctl, fd, request, arg));
}

int main() {
    const int far = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (far < 0 || ::grantpt(far) != 0 || ::unlockpt(far) != 0) return std::printf("no pseudo-terminal\n"), 1;
    const int fd = ::open(::ptsname(far), O_RDWR | O_NOCTTY);
    std::string err;
    const auto set = [&](const char* text) {
        SerialConfig c;
        serial_parse(text, &c);
        err.clear();
        const bool taken = serial_configure(fd, c, &err);
        return (taken ? "set " : "refused ") + now(fd);
    };
    check("a speed with a name", set("115200 8N1"), "set 115200 1");
    refuse = 1;
    check("refused: as it was", set("74880 8N2"), "refused 115200 1");
    check("and why", err, "Cannot set the speed 74880: Invalid argument");
    check("a speed without one", set("74880 8N2"), "set 74880 2");
    refuse = 1;
    check("refused: as it was, a speed without a name", set("250000 8N1"), "refused 74880 2");
    check("another after it", set("9600 8N1"), "set 9600 1");

    // A port asked for by its path before it is there.
    const char* const tmp = std::getenv("TMPDIR");
    SerialPortId id;
    id.path = std::string(tmp ? tmp : "/tmp") + "/blit-serialspeed-" + std::to_string(::getpid());
    ::setenv("BLIT_USB_ROOT", (id.path + ".usb").c_str(), 1);
    check("not there yet: to be asked again", serial_learn(&id) ? "known" : "not yet", "not yet");
    if (FILE* f = std::fopen(id.path.c_str(), "w")) std::fclose(f);
    check("there", serial_learn(&id) ? "known" : "not yet", "known");
    ::unlink(id.path.c_str());
    id.serial = "FAKE0001";
    check("known by its serial number: nothing to learn", serial_learn(&id) ? "known" : "not yet", "known");
    ::close(fd), ::close(far);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("serialspeed: all passed\n");
    return failed ? 1 : 0;
}
