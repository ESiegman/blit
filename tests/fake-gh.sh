#!/bin/sh
# A stand-in for GitHub's gh, for tests/drive/git.py: canned answers for the pull
# request, CI run and issue commands blit runs, each call written to $GH_LOG
# (its arguments; the token in its environment, if any, to $GH_ENV_LOG).
# With $GH_SERVER, the bare repository that GitHub has: a pull request made of
# the branch checked out, if it has been pushed there, is #13, and is listed
# and merged (kept in the files $GH_LOG.made and $GH_LOG.merged).
printf '%s\n' "$*" >>"${GH_LOG:-/dev/null}"
[ -z "$GH_TOKEN" ] || printf 'GH_TOKEN %s\n' "$GH_TOKEN" >>"${GH_ENV_LOG:-/dev/null}"  # (a token blit gave it, from the keychain)
made13() {  # #13 as JSON, with "$1" more in it
    state=OPEN
    [ ! -e "$GH_LOG.merged" ] || state=MERGED
    printf '{"number":13,"title":"%s","author":{"login":"ada"},"headRefName":"%s","baseRefName":"main","isDraft":false,"reviewDecision":"","state":"%s","url":"https://github.com/o/r/pull/13"%s}' "$(sed -n 1p "$GH_LOG.made")" "$(sed -n 2p "$GH_LOG.made")" "$state" "$1"
}
if [ -n "$GH_SERVER" ]; then
    case "$1 $2" in
        "pr create")
            branch=$(git symbolic-ref --short HEAD)
            head=$(git rev-parse HEAD)
            if [ "$(git rev-parse --verify --quiet "refs/remotes/origin/$branch")" != "$head" ] || [ "$(git --git-dir "$GH_SERVER" rev-parse --verify --quiet "refs/heads/$branch")" != "$head" ]; then
                echo "aborted: you must first push the current branch to a remote, or use the --head flag" >&2
                exit 1
            fi
            printf '%s\n' "$4" "$branch" >"$GH_LOG.made"
            git --git-dir "$GH_SERVER" update-ref refs/pull/13/head "$head"
            echo 'https://github.com/o/r/pull/13'
            exit ;;
        "pr merge")
            git --git-dir "$GH_SERVER" update-ref refs/heads/main refs/pull/13/head
            : >"$GH_LOG.merged"
            exit ;;
    esac
    if [ -e "$GH_LOG.made" ]; then
        case "$*" in
            "pr view 13 "*) made13 ',"body":"","additions":1,"deletions":1,"files":[{"path":"poem.txt","additions":1,"deletions":1}],"statusCheckRollup":[],"comments":[],"mergeable":"UNKNOWN"'; exit ;;
            "api repos/{owner}/{repo}/pulls/13/comments "*) echo '[]'; exit ;;
            "pr list --state closed "*) [ ! -e "$GH_LOG.merged" ] || { printf '['; made13; echo ']'; exit; } ;;
            "pr list "*) [ -e "$GH_LOG.merged" ] || { printf '['; made13; echo ']'; exit; } ;;
        esac
    fi
fi
case "$1 $2" in
    "pr list")
        case "$*" in *"--state closed"*)
            printf '%s\n' '[{"number":8,"title":"Softer poem","author":{"login":"ada"},"headRefName":"softer","baseRefName":"main","isDraft":false,"reviewDecision":"APPROVED","url":"https://github.com/o/r/pull/8","state":"MERGED"},{"number":6,"title":"In prose","author":{"login":"cy"},"headRefName":"prose","baseRefName":"main","isDraft":false,"reviewDecision":"","url":"https://github.com/o/r/pull/6","state":"CLOSED"}]'
            exit ;;
        esac
        printf '%s\n' '[{"number":12,"title":"Louder poem","author":{"login":"bo"},"headRefName":"loud","baseRefName":"main","isDraft":false,"reviewDecision":"REVIEW_REQUIRED","url":"https://github.com/o/r/pull/12"},{"number":9,"title":"Draft idea","author":{"login":"cy"},"headRefName":"idea","baseRefName":"main","isDraft":true,"reviewDecision":"","url":"https://github.com/o/r/pull/9"}]' ;;
    "pr checkout")
        git checkout -q -B "pr-$3" ;;
    "pr diff")
        printf '%s\n' 'diff --git a/poem.txt b/poem.txt' 'index 1111111..2222222 100644' '--- a/poem.txt' '+++ b/poem.txt' '@@ -1,3 +1,3 @@' ' one' '-two' '+TWO' ' three' ;;
    "pr review"|"pr comment"|"pr merge") ;;
    "pr view")
        case "$*" in
            *statusCheckRollup*body*|*body*statusCheckRollup*)
                printf '%s\n' '{"number":12,"title":"Louder poem","body":"Makes the **second** line\nlouder.","author":{"login":"bo"},"state":"OPEN","isDraft":false,"reviewDecision":"REVIEW_REQUIRED","headRefName":"loud","baseRefName":"main","additions":1,"deletions":1,"files":[{"path":"poem.txt","additions":1,"deletions":1}],"statusCheckRollup":[{"__typename":"CheckRun","name":"macos","workflowName":"tests","status":"COMPLETED","conclusion":"FAILURE","detailsUrl":"https://github.com/o/r/actions/runs/7001/job/8001"},{"__typename":"CheckRun","name":"lint","workflowName":"tests","status":"COMPLETED","conclusion":"SUCCESS","detailsUrl":"https://github.com/o/r/actions/runs/7001/job/8002"}],"comments":[{"author":{"login":"cy"},"body":"Looks good to me.","createdAt":"2026-11-30T09:00:00Z"}],"mergeable":"MERGEABLE","url":"https://github.com/o/r/pull/12"}' ;;
            *)
                printf '%s\n' '{"number":12,"statusCheckRollup":[{"status":"COMPLETED","conclusion":"FAILURE"},{"status":"COMPLETED","conclusion":"SUCCESS"},{"status":"IN_PROGRESS","conclusion":""}]}' ;;
        esac ;;
    "pr create")
        printf '%s\n' 'https://github.com/o/r/pull/12' ;;
    "api repos/{owner}/{repo}")
        printf '%s\n' '{"full_name":"o/r","default_branch":"main"}' ;;
    "api -X")
        printf '{}\n' ;;
    "api repos/{owner}/{repo}/pulls/12/comments")
        printf '%s\n' '[{"id":101,"path":"poem.txt","line":2,"body":"Why shout?\nIt is loud.","user":{"login":"ada"}},{"id":102,"in_reply_to_id":101,"path":"poem.txt","line":2,"body":"For effect.","user":{"login":"bo"}},{"id":103,"path":"poem.txt","line":4,"side":"RIGHT","body":"Nice.","user":{"login":"ada"}},{"id":104,"path":"poem.txt","line":3,"side":"LEFT","body":"Keep it.","user":{"login":"cy"}}]' ;;
    "run list")  # (main's two, and one of the branch loud; --branch and --status narrow them)
        run12='{"databaseId":7001,"number":12,"status":"completed","conclusion":"failure","workflowName":"tests","displayTitle":"Louder poem","headBranch":"main","event":"push","createdAt":"2026-11-30T10:00:00Z"}'
        run11='{"databaseId":7000,"number":11,"status":"completed","conclusion":"success","workflowName":"tests","displayTitle":"Quieter poem","headBranch":"main","event":"push","createdAt":"2026-11-29T10:00:00Z"}'
        run13='{"databaseId":7002,"number":13,"status":"completed","conclusion":"timed_out","workflowName":"tests","displayTitle":"Loudest poem","headBranch":"loud","event":"pull_request","createdAt":"2026-11-30T11:00:00Z"}'
        case "$* " in
            *"--branch main --status failure "*) echo "[$run12]" ;;
            *"--branch main --status "*) echo '[]' ;;
            *"--branch main "*) echo "[$run12,$run11]" ;;
            *"--branch "*) echo '[]' ;;
            *"--status failure "*) echo "[$run12]" ;;
            *"--status timed_out "*) echo "[$run13]" ;;
            *"--status "*) echo '[]' ;;
            *) echo "[$run13,$run12,$run11]" ;;
        esac ;;
    "run view")
        case "$*" in
            *"--job 8002 --log"*)  # (one whose lines' steps gh does not know)
                printf 'lint\tUNKNOWN STEP\t2026-11-30T10:00:01.0000000Z Waiting for a runner\n'
                printf 'lint\tUNKNOWN STEP\t2026-11-30T10:00:04.5000000Z ##[warning]a quiet word\n' ;;
            *--log*)  # (a job's log, as gh writes it: JOB, STEP, time, text; the runner's checkout's paths)
                printf 'build\tSet up job\t2026-11-30T10:00:01.0000000Z Current runner version\n'
                printf 'build\tBuild\t2026-11-30T10:00:02.0000000Z [1/2] Building CXX object poem.o\n'
                printf 'build\tBuild\t2026-11-30T10:00:03.0000000Z /home/runner/work/ada/ada/poem.txt:2:1: error: the poem is too loud\n'
                printf 'build\tBuild\t2026-11-30T10:00:04.0000000Z ninja: build stopped: subcommand failed.\n' ;;
            *)
                printf '%s\n' '{"displayTitle":"Louder poem","status":"completed","conclusion":"failure","headBranch":"main","headSha":"0123456789abcdef","event":"push","url":"https://github.com/o/r/actions/runs/7001","jobs":[{"databaseId":8001,"name":"build","status":"completed","conclusion":"failure","startedAt":"2026-11-30T10:00:00Z","completedAt":"2026-11-30T10:01:12Z","steps":[{"name":"Set up job","status":"completed","conclusion":"success","number":1,"startedAt":"2026-11-30T10:00:00Z","completedAt":"2026-11-30T10:00:02Z"},{"name":"Build","status":"completed","conclusion":"failure","number":2,"startedAt":"2026-11-30T10:00:02Z","completedAt":"2026-11-30T10:01:12Z"}]},{"databaseId":8002,"name":"lint","status":"completed","conclusion":"success","startedAt":"2026-11-30T10:00:00Z","completedAt":"2026-11-30T10:00:45Z","steps":[{"name":"Lint","status":"completed","conclusion":"success","number":1,"startedAt":"2026-11-30T10:00:03Z","completedAt":"2026-11-30T10:00:43Z"}]}]}' ;;
        esac ;;
    "run rerun"|"run cancel") ;;
    "api repos/{owner}/{repo}/actions/runs/7001/artifacts?per_page=100")  # (--paginate --jq .artifacts: each page's list, one after the other)
        printf '%s\n' '[{"id":9001,"name":"reports","size_in_bytes":2048,"expired":false}]' '[{"id":9000,"name":"old-logs","size_in_bytes":5000000,"expired":true}]' ;;
    "run download")  # (run download 7001 -n reports -D DIR: what gh takes out of the zip)
        dir=$7
        mkdir -p "$dir/sub"
        printf '%s\n' '{"version":"2.1.0","runs":[{"tool":{"driver":{"name":"lint"}},"results":[{"ruleId":"L1","level":"warning","message":{"text":"a quiet word"},"locations":[{"physicalLocation":{"artifactLocation":{"uri":"file:///home/runner/work/ada/ada/poem.txt"},"region":{"startLine":3,"startColumn":1}}}]}]}]}' >"$dir/lint.sarif"
        printf '%s\n' '<testsuites><testsuite name="t" tests="2"><testcase classname="poem" name="loud"><failure message="too loud"/></testcase><testcase classname="poem" name="soft"/></testsuite></testsuites>' >"$dir/sub/junit.xml"
        printf '%s\n' 'TN:' 'SF:/home/runner/work/ada/ada/poem.txt' 'DA:1,1' 'DA:2,0' 'DA:3,4' 'end_of_record' >"$dir/lcov.info"
        printf '%s\n' '<?xml version="1.0"?>' '<coverage line-rate="0.5"><sources><source>/home/runner/work/ada/ada</source></sources><packages><package name="."><classes><class name="other" filename="other.txt"><lines><line number="1" hits="1"/><line number="2" hits="0"/></lines></class></classes></package></packages></coverage>' >"$dir/sub/coverage.xml"
        printf '%s\n' '{"meta":{"format":3},"files":{"rhyme.py":{"executed_lines":[1],"missing_lines":[]}}}' >"$dir/sub/coverage.json"
        printf '%s\n' '{"name":"no coverage"}' >"$dir/sub/data.json"
        printf 'just notes\n' >"$dir/notes.txt" ;;
    "issue list")
        case "$*" in *"--state closed"*)
            printf '%s\n' '[{"number":4,"title":"No title","author":{"login":"cy"},"labels":[],"comments":[],"updatedAt":"2026-11-28T10:00:00Z","stateReason":"COMPLETED"},{"number":3,"title":"In prose","author":{"login":"bo"},"labels":[],"comments":[],"updatedAt":"2026-11-27T10:00:00Z","stateReason":"NOT_PLANNED"}]'
            exit ;;
        esac
        printf '%s\n' '[{"number":7,"title":"The poem is too quiet","author":{"login":"cy"},"labels":[{"name":"bug"},{"name":"poem"}],"comments":[{}],"updatedAt":"2026-11-30T10:00:00Z"},{"number":5,"title":"Rhymes","author":{"login":"bo"},"labels":[],"comments":[],"updatedAt":"2026-11-29T10:00:00Z"}]' ;;
    "issue view")
        [ "$3" = 5 ] && printf '%s\n' '{"number":5,"title":"Rhymes","body":"","author":{"login":"bo"},"state":"OPEN","comments":[],"createdAt":"2026-11-29T09:00:00Z"}' && exit
        printf '%s\n' '{"number":7,"title":"The poem is too quiet","body":"Line **two** cannot be heard.","author":{"login":"cy"},"state":"OPEN","stateReason":"","labels":[{"name":"bug"}],"assignees":[{"login":"ada"}],"milestone":{"title":"v1"},"comments":[{"author":{"login":"bo"},"body":"Agreed.","createdAt":"2026-11-30T11:00:00Z"}],"createdAt":"2026-11-30T09:00:00Z","url":"https://github.com/o/r/issues/7"}' ;;
    "issue comment"|"issue close"|"issue reopen") ;;
    "issue create")
        printf '%s\n' 'https://github.com/o/r/issues/7' ;;
    *) echo "fake gh: no answer for: $*" >&2; exit 1 ;;
esac
