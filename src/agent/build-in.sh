#!/bin/sh
# One agent, Linux's or Windows's, built inside its container (src/agent/build.sh starts
# it there): every source compiled at once, as many at a time as the
# container has processors (under QEMU each compile is another processor's
# and slow, so one at a time took a quarter of an hour), then linked
# statically. Its compilers are $CC and $CXX (gcc and g++ when not set:
# build.sh sets them to the cross compilers for armv7 and riscv64).
#
#   build-in.sh NAME HASH SOURCE...   the agent NAME (linux-aarch64, say),
#                                     built from these sources (HASH:
#                                     check.sh's)
#   build-in.sh one HASH SOURCE       one source compiled (what xargs runs)
#
# The container sees the sources at /src, SQLite at /sql, libfst at /fst,
# its objects' folder at /obj and the agents' at /out.
#
# Windows's ($BLIT_WINDOWS set) is made of the same sources, compiled with
# agent/windows/posix.hpp ahead of each, which gives them what of POSIX they
# use, and of agent/windows/*.cpp, which call Windows itself.
set -eu
windows='-D_FILE_OFFSET_BITS=64 -D_WIN32_WINNT=0x0A00 -I/src/agent/windows'
shared="$windows -D_POSIX_THREAD_SAFE_FUNCTIONS -I/src/agent/windows/include -include posix.hpp"
if [ "$1" = one ]; then
    hash=$2
    s=$3
    o=/obj/$(printf '%s' "$s" | tr '/' '_').o
    case $s in
        /fst/*) exec "${CC:-gcc}" -O2 -DFST_INCLUDE_CONFIG -I/fst -c "$s" -o "$o" ;;
        # (SQLite, for kQuery: as C, with blit_sqlite's flags, CMakeLists.txt.)
        /sql/*) exec "${CC:-gcc}" -O2 -w -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_THREADSAFE=2 -DSQLITE_OMIT_DEPRECATED \
            -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_LIKE_DOESNT_MATCH_BLOBS -c "$s" -o "$o" ;;
        /src/agent/windows/*) more="$windows -DNTDDI_VERSION=0x0A00000B -DWIN32_LEAN_AND_MEAN -DNOMINMAX" ;;
        *) more=${BLIT_WINDOWS:+$shared} ;;
    esac
    # shellcheck disable=SC2086
    exec "${CXX:-g++}" -std=c++26 -O2 -pthread -DBLIT_AGENT_SOURCE="\"$hash\"" -I/src/agent -I/src/base -I/src/agentcore -I/sql -isystem /fst $more -c "$s" -o "$o"
fi
name=$1
hash=$2
shift 2
jobs=$(nproc 2>/dev/null || echo 2)
if [ -n "${BLIT_WINDOWS:-}" ]; then
    # (Its own pty.cpp is windows/programs.cpp, and mapguard.hpp does nothing there. A
    # kernel is not kept there: no keeper. Debian has its zlib with the
    # older C library's: only the archive is taken from there, and its header.)
    # shellcheck disable=SC2046
    set -- $(printf '%s\n' "$@" | grep -v -e /pty.cpp -e /serial_linux.cpp -e /mapguard.cpp -e /keepwire.cpp -e /kernelkeep.cpp -e /treemem.cpp) /src/agent/windows/*.cpp
    mkdir -p /tmp/zlib && cp /usr/x86_64-w64-mingw32/include/zlib.h /usr/x86_64-w64-mingw32/include/zconf.h /tmp/zlib
    export CPATH=/tmp/zlib
    (cd /src/agent/windows && "${WINDRES:-windres}" agent.rc -O coff -o /obj/agent.rc.o)
    libs='/usr/x86_64-w64-mingw32/lib/libz.a -lws2_32 -lole32 -loleaut32 -lwbemuuid -lshell32 -lshlwapi -ladvapi32 -lpsapi -lntdll -luuid'
fi
# (The largest first, SQLite and the agent's own file, so that the last to
# end is not one begun late.)
printf '%s\n' /sql/sqlite3.c "$@" /fst/fstapi.c /fst/lz4.c /fst/fastlz.c |
    xargs -P "$jobs" -n 1 sh /src/agent/build-in.sh one "$hash"
# shellcheck disable=SC2086
"${CXX:-g++}" -std=c++26 -O2 -static -s -pthread -o "/out/blit-agent-$name${BLIT_WINDOWS:+.exe}" /obj/*.o ${libs:--lz}
