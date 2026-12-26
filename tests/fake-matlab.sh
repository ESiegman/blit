#!/bin/sh
# A stand-in for `matlab -batch STATEMENT` (tests/drive/matlab.py): no
# MATLAB runs. The statement's first word (a script's or a function's name,
# "main" of "main; if exist(...), blit_figures, end") is looked up in the folder it runs in:
# NAME.out is printed (as MATLAB's own output), NAME.status is how it ends
# (0 if none). When the statement goes on to blit_figures, as blit's runs
# do, and the run did not fail, what blit_figures would do is done with
# NAME.png, if there is one: put into the Plots tab's folder (BLIT_PLOTS)
# as MATLAB would leave it, its title NAME's (or NAME.title's), but only where blit put
# blit_figures.m on MATLABPATH. Every run is written down in
# $FAKE_MATLAB_LOG, if set: its folder, its arguments, MATLABPATH. Under
# MATLAB's profiler ("profile on; NAME; profile off; blit_profile('FILE')",
# as Record runs it), NAME.profile.json is what blit_profile writes, where
# blit put blit_profile.m on MATLABPATH. Under matlab.unittest's runner
# (XMLPlugin.producingJUnitFormat('FILE')), junit.xml is the report it
# writes.
#
# Kept running by blit (`-r "blit_session('start', 'FOLDER', OWNER)"`, as
# src/app/appmatlab.cpp starts it): $FAKE_MATLAB_PY (tests/fake-matlab-session.py)
# stands in for MATLAB at its prompt; each run of `matlab -batch` asked of
# it is run as above, written down with "kept " before its folder.
#
# "blit_figures start; " before the statement: NAME.live.png, if there is
# one, is drawn into the Plots tab while the program runs, which then waits
# for a file NAME.go. A start timed (-timing, blit_start('report')): start.json
# and start.timing of $FAKE_MATLAB_START_DIR are what it found and its steps.
statement=
timing=
while [ $# -gt 0 ]; do
    case "$1" in
        -timing) timing=1; shift ;;
        -batch|-r) statement="$2"; shift 2 ;;  # (-r: started at its prompt, as blit's debugging does)
        *) shift ;;
    esac
done
# (On another machine blit's helpers are put on its path first.)
case "$statement" in
    "addpath('"*"; blit_session('start'"*) statement="blit_session('start'${statement#*; blit_session\(\'start\'}" ;;
esac
case "$statement" in
    "addpath('"*"; blit_session('start'"*)
        # (Another machine's: blit_session.m's folder put on its path first, and no Plots tab's folder there.)
        unset BLIT_PLOTS
        exec python3 "${FAKE_MATLAB_PY:?}" "$statement" "$0"
        ;;
    "blit_session('"*)
        # (Started at its prompt, as blit keeps it: tests/fake-matlab-session.py.)
        exec python3 "${FAKE_MATLAB_PY:?}" "$statement" "$0"
        ;;
    "addpath('"*"blit_live('start'"*)
        # (The one blit's live values run in: tests/fake-matlab-live.py.)
        exec python3 "$(dirname "${FAKE_MATLAB_PY:?}")/fake-matlab-live.py" "$statement"
        ;;
esac
if [ "$statement" = "blit_start('report')" ]; then
    # (Its first folder's startup.m is the one MATLAB runs: blit's.)
    grep -q "blit_start('startup')" startup.m || exit 1
    # (R2026b's: its steps in a file of the home folder.)
    if [ -n "$timing" ]; then
        cp "$FAKE_MATLAB_START_DIR/start.timing" "$HOME/timing_log.$$"
        echo "Opening timing log $HOME/timing_log.$$ .."
    fi
    cp "$FAKE_MATLAB_START_DIR/start.json" "$BLIT_START_OUT"
    exit 0
fi
live=
drawn=
case "$statement" in
    "blit_figures start; "*) live=1; statement=${statement#blit_figures start; } ;;
esac
[ -n "$FAKE_MATLAB_LOG" ] && printf '%s%s|%s|%s\n' "${FAKE_MATLAB_KEPT:+kept }" "$(pwd -P)" "$statement" "$MATLABPATH" >>"$FAKE_MATLAB_LOG"
name=$(printf '%s' "$statement" | sed 's/^profile on; //; s/[^A-Za-z0-9_.>].*//')
status=0
[ -f "$name.status" ] && status=$(cat "$name.status")
[ -f "$name.out" ] && cat "$name.out"
if [ -n "$live" ] && [ -f "$name.live.png" ] && [ -d "$BLIT_PLOTS" ]; then
    drawn=$(date +%s)000-$$-0
    stamp=$drawn
    printf 'Figure 1: %s so far' "$name" >"$BLIT_PLOTS/$stamp.title"
    cp "$name.live.png" "$BLIT_PLOTS/$stamp.part"
    mv "$BLIT_PLOTS/$stamp.part" "$BLIT_PLOTS/$stamp.png"
    while [ ! -f "$name.go" ]; do sleep 0.02; done
fi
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
            stamp=${drawn:-$(date +%s)000-$$-0}
            if [ -f "$name.title" ]; then cat "$name.title"; else printf 'Figure 1: %s' "$name"; fi >"$BLIT_PLOTS/$stamp.title"
            cp "$name.png" "$BLIT_PLOTS/$stamp.part"
            mv "$BLIT_PLOTS/$stamp.part" "$BLIT_PLOTS/$stamp.png"
        fi
        ;;
esac
# (matlab.unittest's runner asked for a JUnit report: junit.xml of the folder it runs in, if there is one, as that report.)
case "$statement" in
    *"producingJUnitFormat('"*)
        report=$(printf '%s' "$statement" | sed "s/.*producingJUnitFormat('//; s/').*//")
        [ -f junit.xml ] && cp junit.xml "$report"
        ;;
esac
# (With matlab.unittest's coverage as Cobertura's XML: cobertura.xml of the folder it runs in, if there is one.)
case "$statement" in
    *"CoberturaFormat('"*)
        report=$(printf '%s' "$statement" | sed "s/.*CoberturaFormat('//; s/').*//")
        [ -f cobertura.xml ] && cp cobertura.xml "$report"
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
