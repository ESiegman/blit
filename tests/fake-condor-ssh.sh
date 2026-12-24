#!/bin/sh
# Stands in for HTCondor's condor_ssh_to_job in the tests (BLIT_CONDOR_SSH
# names it): "ID COMMAND...", the command's words joined and handed to a shell
# in the job, as ssh does. A job runs while there is a file of its name in
# $BLIT_FAKE_JOBS. Each call is a line of $BLIT_FAKE_JOBS/log.
job=$1
shift
echo "condor_ssh_to_job $job ($# more)" >>"${BLIT_FAKE_JOBS:?}/log"
[ -f "$BLIT_FAKE_JOBS/$job" ] || { echo "Unable to fetch job ad; is it still in the queue?" >&2; exit 1; }
BATCH_SYSTEM=HTCondor
export BATCH_SYSTEM
exec /bin/sh -c "$*"
