#pragma once

#include <signal.h>
#include <spawn.h>

#include <initializer_list>

// What every program blit starts is given, as a shell would give it: its
// signals as they are by default, none blocked. blit ignores SIGPIPE (a
// pipe to a program that has gone must not end blit), and a signal ignored
// stays ignored across exec: without this, a build's `yes | head -1` said
// "yes: stdout: Broken pipe" and ran on, where in a terminal it just ends.
//
// spawn_attr_init in place of posix_spawnattr_init, and spawn_attr_flags
// in place of posix_spawnattr_setflags (which would set the flags here
// aside).
inline void spawn_attr_flags(posix_spawnattr_t* a, short flags) {
    posix_spawnattr_setflags(a, static_cast<short>(flags | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK));
}

inline void spawn_attr_init(posix_spawnattr_t* a) {
    posix_spawnattr_init(a);
    sigset_t defaults, none;
    sigemptyset(&defaults);
    for (const int s : {SIGPIPE, SIGINT, SIGQUIT, SIGTERM, SIGHUP, SIGCHLD, SIGALRM, SIGUSR1, SIGUSR2}) sigaddset(&defaults, s);
    sigemptyset(&none);
    posix_spawnattr_setsigdefault(a, &defaults);
    posix_spawnattr_setsigmask(a, &none);
    spawn_attr_flags(a, 0);
}
