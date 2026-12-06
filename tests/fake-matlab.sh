#!/bin/sh
# A stand-in for `matlab -batch STATEMENT` (tests/drive/matlab.py): no
# MATLAB runs. The statement's first word (a script's or a function's name,
# "main" of "main; if exist(...), blit_figures, end") is looked up in the folder it runs in:
# NAME.out is printed (as MATLAB's own output), NAME.status is how it ends
# (0 if none). When the statement goes on to blit_figures, as blit's runs
# do, and the run did not fail, what blit_figures would do is done with
# NAME.png, if there is one: put into the Plots tab's folder (BLIT_PLOTS)
# as MATLAB would leave it, its title NAME's, but only where blit put
# blit_figures.m on MATLABPATH. Every run is written down in
# $FAKE_MATLAB_LOG, if set: its folder, its arguments, MATLABPATH. Under
# MATLAB's profiler ("profile on; NAME; profile off; blit_profile('FILE')",
# as Record runs it), NAME.profile.json is what blit_profile writes, where
# blit put blit_profile.m on MATLABPATH.
#
# Kept running by blit (blit_session, src/appmatlab.cpp): ready once
# FAKE_MATLAB_START seconds have gone (0 if not set), then each run asked
# of it (FOLDER/NAME.job: its folder, BLIT_PLOTS, the statement) is run as
# above, written down with "kept " before its folder, what it prints into
# NAME.out and how it ended into NAME.done; until FOLDER/ready is taken
# away or blit has gone.
statement=
while [ $# -gt 0 ]; do
    case "$1" in
        -batch|-r) statement="$2"; shift 2 ;;  # (-r: started at its prompt, as blit's debugging does)
        *) shift ;;
    esac
done
case "$statement" in
    "blit_session('"*)
        d=$(printf '%s' "$statement" | sed "s/^blit_session('//; s/'.*//")
        owner=$(printf '%s' "$statement" | sed "s/^blit_session('[^']*', *//; s/[^0-9].*//")
        sleep "${FAKE_MATLAB_START:-0}"
        echo $$ >"$d/ready.part" && mv "$d/ready.part" "$d/ready"
        while [ -f "$d/ready" ] && kill -0 "$owner" 2>/dev/null; do
            for j in "$d"/*.job; do
                [ -f "$j" ] || continue
                b=${j%.job}
                folder=$(sed -n 1p "$j")
                plots=$(sed -n 2p "$j")
                run=$(sed -n '3,$p' "$j")
                rm -f "$j"
                (cd "$folder" && BLIT_PLOTS=$plots FAKE_MATLAB_KEPT=1 sh "$0" -batch "$run") >>"$b.out" 2>&1
                echo $? >"$b.part" && mv "$b.part" "$b.done"
            done
            sleep 0.05
        done
        exit 0
        ;;
esac
[ -n "$FAKE_MATLAB_LOG" ] && printf '%s%s|%s|%s\n' "${FAKE_MATLAB_KEPT:+kept }" "$(pwd -P)" "$statement" "$MATLABPATH" >>"$FAKE_MATLAB_LOG"
name=$(printf '%s' "$statement" | sed 's/^profile on; //; s/[^A-Za-z0-9_.>].*//')
status=0
[ -f "$name.status" ] && status=$(cat "$name.status")
[ -f "$name.out" ] && cat "$name.out"
case "$statement" in
    *blit_figures*)
        found=
        old_ifs=$IFS
        IFS=:
        for d in $MATLABPATH; do
            [ -f "$d/blit_figures.m" ] && found=1
        done
        IFS=$old_ifs
        if [ "$status" = 0 ] && [ -n "$found" ] && [ -f "$name.png" ] && [ -d "$BLIT_PLOTS" ]; then
            stamp=$(date +%s)000-$$-0
            printf 'Figure 1: %s' "$name" >"$BLIT_PLOTS/$stamp.title"
            cp "$name.png" "$BLIT_PLOTS/$stamp.part"
            mv "$BLIT_PLOTS/$stamp.part" "$BLIT_PLOTS/$stamp.png"
        fi
        ;;
esac
case "$statement" in
    *"blit_profile('"*)
        out=$(printf '%s' "$statement" | sed "s/.*blit_profile('//; s/').*//")
        found=
        old_ifs=$IFS
        IFS=:
        for d in $MATLABPATH; do
            [ -f "$d/blit_profile.m" ] && found=1
        done
        IFS=$old_ifs
        [ -n "$found" ] && [ -f "$name.profile.json" ] && cp "$name.profile.json" "$out"
        ;;
esac
exit "$status"
