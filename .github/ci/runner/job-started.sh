#!/bin/sh
# Run by GitHub's runner before each job it is given (its
# ACTIONS_RUNNER_HOOK_JOB_STARTED; .github/ci/runner.sh installs this copy,
# root's). A public repository's fork can send a pull request whose workflow
# names this machine's labels, whatever the repository's own workflows say.
# So the machine itself takes only jobs of the repository's own: a push, a
# run by hand, a schedule, or a pull request from one of its own branches.
#
# A refused job's worker is ended here, since a job whose hook only fails
# still runs its steps marked if: always().
own=no
case "${GITHUB_EVENT_NAME:-}" in
push|workflow_dispatch|schedule) own=yes ;;
pull_request)
    from=$(/usr/bin/env python3 -I -c 'import json, sys
print(json.load(open(sys.argv[1]))["pull_request"]["head"]["repo"]["full_name"])' "${GITHUB_EVENT_PATH:-}" 2>/dev/null)
    [ -n "$from" ] && [ "$from" = "${GITHUB_REPOSITORY:-}" ] && own=yes ;;
esac
[ "$own" = yes ] && exit 0
echo "::error title=Refused::this machine runs only its repository's own jobs, not ${GITHUB_EVENT_NAME:-an unknown event} from ${from:-elsewhere}"
p=$PPID
while [ "${p:-1}" -gt 1 ]; do
    case "$(ps -o comm= -p "$p" 2>/dev/null)" in *Runner.Worker*) kill -9 "$p"; break ;; esac
    p=$(ps -o ppid= -p "$p" 2>/dev/null | tr -d ' ')
done
exit 1
