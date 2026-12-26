#!/bin/sh
# A stand-in for GitLab's glab, for tests/drive/git.py: canned answers for
# the merge request and pipeline commands blit runs, in the shapes GitLab's
# REST API (v4) and glab's JSON give, each call written to $GLAB_LOG.
printf '%s\n' "$*" >>"${GLAB_LOG:-/dev/null}"
case "$*" in
    "mr list -F json --per-page 50")
        printf '%s\n' '[{"iid":7,"title":"Louder poem","author":{"username":"bo"},"source_branch":"loud","target_branch":"main","draft":false,"web_url":"https://gitlab.example/group/ada/-/merge_requests/7"},{"iid":5,"title":"Draft idea","author":{"username":"cy"},"source_branch":"idea","target_branch":"main","draft":true,"web_url":"https://gitlab.example/group/ada/-/merge_requests/5"}]' ;;
    "mr checkout 7")
        git checkout -q -B loud ;;
    "mr diff 7 --color never")
        printf '%s\n' 'diff --git a/poem.txt b/poem.txt' '--- a/poem.txt' '+++ b/poem.txt' '@@ -1,3 +1,3 @@' ' one' '-two' '+TWO' ' three section_start: is a word here' ' four' ;;
    "mr approve 7"|"mr note 7 -m"*) ;;
    "api projects/:id/merge_requests/7/discussions?per_page=100 --paginate")  # (two pages, one array after the other, as glab prints them)
        printf '%s\n' '[{"id":"a1","notes":[{"system":true,"body":"added 1 commit","author":{"username":"bo"}}]},{"id":"a2","notes":[{"system":false,"body":"Why shout?","author":{"username":"ada"},"position":{"new_path":"poem.txt","new_line":2,"old_path":"poem.txt","old_line":null}},{"system":false,"body":"For effect.","author":{"username":"bo"},"position":{"new_path":"poem.txt","new_line":2}}]}][{"id":"a3","notes":[{"system":false,"body":"Looks good overall.","author":{"username":"cy"}}]}]' ;;
    "api projects/:id/pipelines?per_page=30")
        printf '%s\n' '[{"id":901,"status":"failed","ref":"main","source":"push","created_at":"2026-11-30T10:00:00Z","web_url":"https://gitlab.example/group/ada/-/pipelines/901"},{"id":900,"status":"success","ref":"main","source":"push","created_at":"2026-11-29T10:00:00Z"}]' ;;
    "api projects/:id/merge_requests?state=opened&source_branch=main&per_page=20")  # (asked for the status bar: the branch checked out has none but a fork's)
        printf '%s\n' '[{"iid":8,"title":"From a fork","source_branch":"main","target_branch":"main","source_project_id":2,"target_project_id":1}]' ;;
    "api projects/:id/merge_requests?state=opened&source_branch=quiet%2F1&per_page=20")
        printf '%s\n' '[{"iid":7,"title":"Louder poem","source_branch":"quiet/1","target_branch":"main","source_project_id":1,"target_project_id":1}]' ;;
    "api projects/:id/pipelines?ref=main&per_page=1")
        printf '%s\n' '[{"id":901,"status":"failed","ref":"main","source":"push","created_at":"2026-11-30T10:00:00Z","web_url":"https://gitlab.example/group/ada/-/pipelines/901"}]' ;;
    "api projects/:id/merge_requests/7/pipelines?per_page=1")
        printf '%s\n' '[{"id":902,"status":"running","ref":"quiet/1","source":"merge_request_event","created_at":"2026-11-30T11:00:00Z"}]' ;;
    "api projects/:id/pipelines/901/jobs?per_page=100 --paginate")  # (newest first, as GitLab lists them)
        printf '%s\n' '[{"id":5003,"name":"deploy","stage":"deploy","status":"skipped","duration":null,"allow_failure":false},{"id":5002,"name":"build","stage":"build","status":"failed","duration":41.2,"allow_failure":false},{"id":5001,"name":"lint","stage":"build","status":"success","duration":7.9,"allow_failure":false}]' ;;
    "api projects/:id/jobs/5002/trace")
        printf 'section_start:1764496800:build_script\r\033[0K\033[32;1m$ make\033[0;m\n/builds/group/ada/poem.txt:2:1: error: the poem is too loud\nsection_end:1764496841:build_script\r\033[0K\nERROR: Job failed: exit code 1\n' ;;
    "api -X POST"*)
        printf '{}\n' ;;
    *)
        echo "glab: not a command the stand-in knows: $*" >&2
        exit 1 ;;
esac
