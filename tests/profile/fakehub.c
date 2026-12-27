// A stand-in for DTServiceHub, which xctrace starts to write a recording's
// raw trace: it makes the file given and writes to it until it is killed
// (what stops or kills its xctrace does not reach it).
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

int main(int argc, char** argv)
{
    setpgid(0, 0);
    signal(SIGINT, SIG_IGN);
    signal(SIGTERM, SIG_IGN);
    const int fd = argc > 1 ? open(argv[1], O_CREAT | O_WRONLY, 0600) : -1;
    if (fd < 0)
        return 1;
    for (int i = 0; i < 1200; ++i) {
        if (write(fd, "trace\n", 6) < 0)
            return 1;
        usleep(100000);
    }
    return 0;
}
