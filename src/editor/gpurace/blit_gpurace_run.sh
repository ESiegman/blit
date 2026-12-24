#!/bin/sh
# "Find races between the CPU and the GPU" (gpurace.hpp): the program built
# again for the checker, in this folder, and run. plan.sh beside it (written
# by blit) says what is built and how; what went wrong, if anything did, is
# left in `why`, and what was found in races.jsonl (blit's own checker) or
# scabbard.txt.

D=$(cd "$(dirname "$0")" && pwd -P) || exit 1
. "$D/plan.sh"

fail() {
    printf '\nblit: %s\n' "$1" >&2
    printf '%s\n' "$1" > "$D/why"
    exit 1
}
say() { printf '\n== %s\n' "$1"; }

rm -f "$D/why" "$D/ended" "$D/races.jsonl" "$D/scabbard.txt" "$D"/tsan.*
mkdir -p "$D/code" "$D/bin" || exit 1
case $(uname -s) in
    Linux) ;;
    *) fail "the checker runs on Linux, where the GPU runtimes it watches are: this machine is $(uname -s)'s" ;;
esac
BLIT_GPURACE_DIR=$D BLIT_GPURACE_TOOL=$TOOL
export BLIT_GPURACE_DIR BLIT_GPURACE_TOOL

# (Some kernels place a program where ThreadSanitizer cannot follow it.)
still=
if command -v setarch > /dev/null && setarch "$(uname -m)" -R true 2> /dev/null; then still="setarch $(uname -m) -R"; fi

case $TOOL in
    scabbard)
        for s in "$SCABBARD" "${SCABBARD_PATH:-}" "${ROCM_PATH:-/opt/rocm}/scabbard"; do
            if [ -n "$s" ] && [ -f "$s/libinstr.so" ]; then break; fi
            s=
        done
        [ -n "$s" ] || fail "Scabbard (github.com/LLNL/Scabbard) was not found: name its folder, the one with libinstr.so, in blit.opt.gpu.scabbard_path, or use blit's own checker, which needs nothing installed"
        SCABBARD_PATH=$s
        export SCABBARD_PATH
        ;;
    *)
        cxx=${CXX_USED:-${CXX:-c++}}
        # shellcheck disable=SC2086
        command -v ${cxx%% *} > /dev/null || fail "no C++ compiler named $cxx was found on this machine"
        say "Making the recorder ($cxx)"
        made="$cxx $STDLIB $(cat "$D"/blit_gpurace.cpp "$D"/blit_gpurace_code.hpp "$D"/blit_gpurace_calls.inc | cksum) $($cxx --version 2> /dev/null | head -n 1)"
        if [ ! -f "$D/rec.o" ] || [ "$(cat "$D/rec.made" 2> /dev/null)" != "$made" ]; then
            printf 'int main() { return 0; }\n' > "$D/probe.cpp"
            $cxx $STDLIB -fsanitize=thread "$D/probe.cpp" -o "$D/probe" && $still "$D/probe" ||
                fail "$cxx has no ThreadSanitizer that works here, which the checker is made on: install it (GCC's libtsan, or Clang's compiler-rt)"
            rm -f "$D/rec.made"
            $cxx $STDLIB -std=c++17 -O1 -g -fPIC -fno-omit-frame-pointer -c "$D/blit_gpurace.cpp" -o "$D/rec.o" || fail "the recorder could not be compiled with $cxx: its messages are above"
            printf '%s\n' "$made" > "$D/rec.made"
        fi
        # What the linker is given: the runtime's functions that go through the
        # recorder, and for a program the recorder itself.
        nm "$D/rec.o" | sed -n 's/.* T __wrap_/--wrap=/p' > "$D/wraps"
        [ -s "$D/wraps" ] || fail "nm could not read the recorder (binutils' nm is needed)"
        cpp=-lstdc++
        case $STDLIB in *libc++*) cpp=-lc++ ;; esac
        { cat "$D/wraps"; printf '%s\n' "\"$D/rec.o\"" $cpp -ldl -lpthread --export-dynamic; } > "$D/link"
        ;;
esac

say "Building $PROGRAM for the checker"
case $KIND in
    cmake)
        command -v cmake > /dev/null || fail "cmake, which builds this project, was not found on this machine"
        made=$(cksum < "$D/init.cmake")
        if [ "$(cat "$D/build/blit-made" 2> /dev/null)" != "$made" ]; then rm -rf "$D/build" "$D/code" "$D/dirs"; fi
        mkdir -p "$D/build" "$D/code"
        printf '%s\n' "$made" > "$D/build/blit-made"
        cmake -S "$SOURCE" -B "$D/build" ${GENERATOR:+-G "$GENERATOR"} -C "$D/init.cmake" || fail "the project could not be configured for the checker: CMake's messages are above"
        # (The program's name is most often its target's; else everything is built.)
        if ! cmake --build "$D/build" --target help 2> /dev/null | tr -s ' .:' '\n' | grep -qxF -e "$TARGET"; then TARGET=; fi
        cmake --build "$D/build" ${TARGET:+--target "$TARGET"} ${CONFIG:+--config "$CONFIG"} --parallel "$(getconf _NPROCESSORS_ONLN 2> /dev/null || echo 2)" ||
            fail "the program could not be built for the checker: the messages are above"
        program=$D/build/$PROGRAM
        hint="the project sets its own CMAKE_EXE_LINKER_FLAGS over the ones it is given"
        ;;
    *)
        # A copy of the project is built, so that its own build stays as it is.
        rm -rf "$D/tree" "$D/bin" "$D/code" "$D/dirs"
        mkdir -p "$D/tree" "$D/bin" "$D/code"
        (cd "$ROOT" && tar -cf - --exclude=./.git --exclude=./.blit .) | (cd "$D/tree" && tar -xf -) || fail "the project could not be copied to $D/tree"
        shim() {  # NAME PROGRAM
            [ -e "$D/bin/$1" ] && return
            printf '#!/bin/sh\nexec sh "$BLIT_GPURACE_DIR/blit_gpurace_cc.sh" "%s" "$@"\n' "$2" > "$D/bin/$1" && chmod +x "$D/bin/$1"
        }
        for v in CC CXX HIPCC HIPCXX NVCC CUDACXX; do
            eval "x=\${$v:-}"
            case $x in
                /*' '* | '') ;;
                /*) shim "${x##*/}" "$x"; eval "$v=\$D/bin/\${x##*/}; export $v" ;;
            esac
        done
        ifs=$IFS
        IFS=:
        for d in $PATH; do
            for f in "$d"/*cc "$d"/*c++ "$d"/*g++ "$d"/*clang "$d"/*clang++ "$d"/gcc-[0-9]* "$d"/g++-[0-9]* "$d"/clang-[0-9]* "$d"/clang++-[0-9]*; do
                [ -x "$f" ] || continue
                case ${f##*/} in
                    cc | c++ | gcc | g++ | clang | clang++ | amdclang | amdclang++ | hipcc | nvcc | mpicc | mpicxx | mpic++ | gcc-[0-9]* | g++-[0-9]* | clang-[0-9]* | clang++-[0-9]*) shim "${f##*/}" "$f" ;;
                esac
            done
        done
        IFS=$ifs
        (
            BLIT_GPURACE_LINK=1 PATH=$D/bin:$PATH
            export BLIT_GPURACE_LINK PATH
            cd "$D/tree" && eval "$BUILD"
        ) || fail "the program could not be built for the checker: the messages are above"
        program=$D/tree/$PROGRAM
        hint="its build calls the compiler by a full path, or found the program built already (make -B builds it from the start)"
        ;;
esac
[ -x "$program" ] || fail "the build made no $PROGRAM"

sort -u "$D/dirs" -o "$D/dirs" 2> /dev/null

say "Running $PROGRAM"
cd "${CWD:-$(dirname "$program")}" || fail "$CWD, where the program runs, is not there"
case $TOOL in
    scabbard)
        SCABBARD_RTL_STDOUT=$D/scabbard.txt SCABBARD_INSTRUMENTED_EXE_NAME=$program
        export SCABBARD_RTL_STDOUT SCABBARD_INSTRUMENTED_EXE_NAME
        eval "\"\$program\" $ARGS"
        ended=$?
        [ -s "$D/scabbard.txt" ] || fail "Scabbard wrote no report (the program ended with $ended): it needs a build with -fgpu-rdc and the AMD runtime it was made for"
        ;;
    *)
        grep -q BLIT_GPURACE_DIR "$program" || fail "$PROGRAM was built without the checker: $hint"
        # (Clang's runtime finds the lines with llvm-symbolizer, which may not be on the PATH.)
        for n in ${CXX_USED:-c++} clang++ hipcc; do
            y=$($n -print-prog-name=llvm-symbolizer 2> /dev/null)
            case $y in /*) PATH=$PATH:${y%/*}; break ;; esac
        done
        TSAN_OPTIONS="${TSAN_OPTIONS:+$TSAN_OPTIONS:}exitcode=0:suppress_equal_addresses=0:ignore_noninstrumented_modules=1:history_size=7:log_path='$D/tsan'"
        export TSAN_OPTIONS PATH
        eval "$still \"\$program\" $ARGS"
        ended=$?
        [ -s "$D/races.jsonl" ] || fail "the program ended with $ended before it made a call to the GPU's runtime"
        ;;
esac
printf '%s\n' "$ended" > "$D/ended"
exit 0
