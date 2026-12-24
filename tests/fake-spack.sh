#!/bin/sh
# A stand-in for Spack, for the driven tests: environments that activate and
# install as Spack 1.1's do (their words checked against it), with one
# "package" of a header and a program. What it was asked is a line each of
# $FAKE_LOG; the environments it has by name are folders of $FAKE_SPACK_ENVS.
echo "$*" >> "$FAKE_LOG"
[ "$1" = -D ] && { cd "$2" || exit 1; SPACK_ENV=$(pwd); shift 2; }
has_view() { ! grep -q 'view: false' "$1/spack.yaml"; }
case "$*" in
    --version) echo 1.1.2 ;;
    "env list")
        echo "==> $(ls "$FAKE_SPACK_ENVS" | wc -l) environments"
        for e in "$FAKE_SPACK_ENVS"/*; do echo "    ${e##*/}"; done ;;
    "env activate --sh "*)
        if [ "$4" = -d ]; then dir=$5; else dir=$FAKE_SPACK_ENVS/$4; fi
        [ -d "$dir" ] || { echo "==> Error: No such environment: '$4'" >&2; exit 1; }
        grep -q '^spack:' "$dir/spack.yaml" || { echo "==> Error: Invalid environment configuration detected: $dir/spack.yaml:1: not a mapping" >&2; exit 1; }
        echo "export SPACK_ENV=$dir;"
        echo "alias despacktivate='spack env deactivate';"
        has_view "$dir" || exit 0
        echo "export SPACK_ENV_VIEW=default;"
        echo "export CMAKE_PREFIX_PATH=$dir/.spack-env/view;"
        echo "export PATH=$dir/.spack-env/view/bin:$PATH;" ;;
    "find -x --format"*) [ -d "$SPACK_ENV/store" ] && echo /abc123 ;;
    "load --sh "*) echo "export CMAKE_PREFIX_PATH=$SPACK_ENV/store/greet;" ; echo "export PATH=$SPACK_ENV/store/greet/bin:$PATH;" ;;
    install)
        at=$SPACK_ENV/store/greet
        mkdir -p "$at/include" "$at/bin"
        echo '#define GREETING "hello from spack"' > "$at/include/greet.h"
        printf '#!/bin/sh\necho "greet of %s"\n' "${SPACK_ENV##*/}" > "$at/bin/greet"
        chmod +x "$at/bin/greet"
        echo '{}' > "$SPACK_ENV/spack.lock"
        has_view "$SPACK_ENV" && { mkdir -p "$SPACK_ENV/.spack-env"; ln -sfn "$at" "$SPACK_ENV/.spack-env/view"; }
        echo "==> Updating view at $SPACK_ENV/.spack-env/view" ;;
    *) exit 2 ;;
esac
