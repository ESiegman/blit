#!/bin/sh
# One Linux agent built inside its container (src/agent/build.sh starts
# it there): every source compiled at once, as many at a time as the
# container has processors (under QEMU each compile is another processor's
# and slow, so one at a time took a quarter of an hour), then linked
# statically. Its compilers are $CC and $CXX (gcc and g++ when not set:
# build.sh sets them to the cross compilers for armv7 and riscv64).
#
#   build-in.sh NAME HASH SOURCE...   the agent for Linux NAME, built from
#                                     these sources (HASH: check.sh's)
#   build-in.sh one HASH SOURCE       one source compiled (what xargs runs)
#
# The container sees the sources at /src, SQLite at /sql, libfst at /fst,
# its objects' folder at /obj and the agents' at /out.
set -eu
if [ "$1" = one ]; then
    hash=$2
    s=$3
    o=/obj/$(printf '%s' "$s" | tr '/' '_').o
    case $s in
        /fst/*) exec "${CC:-gcc}" -O2 -DFST_INCLUDE_CONFIG -I/fst -c "$s" -o "$o" ;;
        # (SQLite, for kQuery: as C, with blit_sqlite's flags, CMakeLists.txt.)
        /sql/*) exec "${CC:-gcc}" -O2 -w -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_THREADSAFE=2 -DSQLITE_OMIT_DEPRECATED \
            -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_LIKE_DOESNT_MATCH_BLOBS -c "$s" -o "$o" ;;
        *) exec "${CXX:-g++}" -std=c++26 -O2 -pthread -DBLIT_AGENT_SOURCE="\"$hash\"" -I/src/agent -I/src/base -I/src/agentcore -I/sql -isystem /fst -c "$s" -o "$o" ;;
    esac
fi
name=$1
hash=$2
shift 2
jobs=$(nproc 2>/dev/null || echo 2)
# (The largest first, SQLite and the agent's own file, so that the last to
# end is not one begun late.)
printf '%s\n' /sql/sqlite3.c "$@" /fst/fstapi.c /fst/lz4.c /fst/fastlz.c |
    xargs -P "$jobs" -n 1 sh /src/agent/build-in.sh one "$hash"
"${CXX:-g++}" -std=c++26 -O2 -static -s -pthread -o "/out/blit-agent-linux-$name" /obj/*.o -lz
