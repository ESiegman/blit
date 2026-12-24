#!/bin/sh
# Stands in for Slurm's srun in the tests (BLIT_SRUN names it), as blit runs
# it: a step of a job that runs ("--jobid=ID": a file of that name in
# $BLIT_FAKE_JOBS, which holds the nodes it is on), its command run here with
# the variables a step has, in the home it was started in (a cluster's nodes
# share one). Each call's options are a line of $BLIT_FAKE_JOBS/log. As the
# real one does: a job that is not there is refused in its words, only the
# output of --unbuffered comes as it is written (else a line at a time), and
# whatever the step started, in whatever session, is killed once its command
# has ended (Linux: a job's processes are found by their environment).
jobs=${BLIT_FAKE_JOBS:?}
job= node= nodes=1 unbuffered=
said=
while [ $# -gt 0 ]; do
    case "$1" in
        --jobid=*) job=${1#*=} ;;
        --nodelist=*) node=${1#*=} ;;
        --unbuffered) unbuffered=1 ;;
        --*) ;;
        *) break ;;
    esac
    said="$said $1"
    shift
done
echo "srun$said" >>"$jobs/log"
if [ ! -f "$jobs/$job" ]; then
    echo "srun: error: Unable to confirm allocation for job $job: Invalid job id specified" >&2
    echo "srun: Check SLURM_JOB_ID environment variable. Expired or invalid job $job" >&2
    exit 1
fi
if [ -n "$node" ]; then
    grep -qw "$node" "$jobs/$job" || { echo "srun: error: Unable to create step for job $job: Requested node configuration is not available" >&2; exit 1; }
else
    node=$(sed 's/ .*//' "$jobs/$job")
fi
BLIT_FAKE_STEP=$job.$$ SLURM_JOB_ID=$job SLURMD_NODENAME=$node
export BLIT_FAKE_STEP SLURM_JOB_ID SLURMD_NODENAME
# (What an agent a step started starts in its turn is that step's, whatever
# variables it was given: the outermost process of a step's says whose.)
step() { tr '\0' '\n' 2>/dev/null <"/proc/$1/environ" | sed -n 's/^BLIT_FAKE_STEP=//p'; }
over() {
    [ -d /proc/self ] || return 0
    all=
    for e in $(grep -lzx "BLIT_FAKE_STEP=$BLIT_FAKE_STEP" /proc/[0-9]*/environ 2>/dev/null); do
        p=${e#/proc/} p=${p%/environ}
        q=$p whose=
        while [ -n "$q" ] && [ "$q" -gt 1 ]; do
            s=$(step "$q")
            whose=${s:-$whose}
            q=$(sed -n 's/^PPid:[^0-9]*//p' "/proc/$q/status" 2>/dev/null)
        done
        [ "$whose" = "$BLIT_FAKE_STEP" ] && all="$all $p"
    done
    [ -z "$all" ] || kill -9 $all 2>/dev/null
}
exec 3<&0
if [ -n "$unbuffered" ]; then "$@" <&3 & else "$@" <&3 | sed '' & fi
pid=$!
trap 'over; exit 143' TERM HUP INT
wait "$pid"
code=$?
over
exit "$code"
