// What the forges answer, read (forgeread.hpp): gh's pull requests and
// their line comments, runs, jobs and artefacts, issues; glab's merge
// requests, pipelines and jobs; a runner's paths, a GitLab project's path
// and a job's log tidied.
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "forgeread.hpp"
#include "logread.hpp"

#include "slowdown.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    std::string got;
    for (const PrInfo& p : pr_list_read(R"([{"number":7,"title":"Fix","author":{"login":"ada"},"headRefName":"fix","baseRefName":"main","isDraft":true,"reviewDecision":"APPROVED","url":"https://x/7"},{"number":5,"title":"Old","author":{"login":"bo"},"headRefName":"old","baseRefName":"main","isDraft":false,"reviewDecision":"","url":"","state":"MERGED"}])"))
        got += std::to_string(p.number) + " " + p.title + " " + p.author + " " + p.branch + ">" + p.base + (p.draft ? " draft " : " ") + p.decision + " " + p.url + p.state + (p.over() ? "!" : "") + "|";
    check("pull requests", got, "7 Fix ada fix>main draft APPROVED https://x/7|5 Old bo old>main  merged!|");
    got.clear();
    for (const PrComment& c :
         pr_comments_read(R"([{"id":1,"path":"a.c","user":{"login":"bo"},"body":"Why?","line":3,"side":"RIGHT"},{"id":2,"in_reply_to_id":1,"path":"a.c","user":{"login":"ada"},"body":"So.","line":null,"side":"LEFT"}])"))
        got += std::to_string(c.id) + "<" + std::to_string(c.reply_to) + " " + c.path + ":" + std::to_string(c.line) + " " + c.author + " " + c.body + (c.taken_out ? " out" : "") + "|";
    check("line comments", got, "1<0 a.c:3 bo Why?|2<1 a.c:0 ada So. out|");
    check("not JSON", std::to_string(pr_list_read("gh: not found").size()), "0");
    std::string branch, repo;
    check("where a pull request goes", std::string(pr_base_read(R"({"full_name":"ada/poem","default_branch":"trunk"})", &branch, &repo) ? "" : "no ") + branch + " " + repo, "trunk ada/poem");
    check("no branch said", pr_base_read(R"({"message":"Not Found"})", &branch, &repo) || pr_base_read("<html>", &branch, &repo) ? "yes" : "no", "no");
    check("a push refused: behind", push_refusal("To https://x/r.git\n ! [rejected]        soft -> soft (fetch first)\nerror: failed to push some refs to 'https://x/r.git'\nhint: Updates were rejected\n"), "the branch there has commits this one does not");
    check("by a hook, its word", push_refusal("remote: Resolving deltas: 100% (1/1)\rremote: Resolving deltas: 100% (1/1), done.        \nremote: -----\nremote: No loud poems.        \nTo x\n ! [remote rejected] soft -> soft (pre-receive hook declined)\nerror: failed to push some refs to 'x'\n"),
          "No loud poems. (pre-receive hook declined)");
    check("with no word of its own", push_refusal("To x\n ! [remote rejected] soft -> soft (permission denied)\nerror: failed to push some refs to 'x'\n"), "permission denied");
    check("not let in", push_refusal("git@x: Permission denied (publickey).\nfatal: Could not read from remote repository.\n"), "git@x: Permission denied (publickey).");
    check("no such remote", push_refusal("fatal: 'origin' does not appear to be a git repository\n"), "'origin' does not appear to be a git repository");
    check("nothing said", push_refusal(""), "git did not say why");
    got.clear();
    for (const CiRun& r : ci_runs_read(R"([{"databaseId":99,"number":12,"status":"completed","conclusion":"failure","workflowName":"CI","displayTitle":"Fix","headBranch":"main","event":"push","createdAt":"2026-01-02T03:04:05Z"}])"))
        got += std::to_string(r.id) + " " + r.workflow + " #" + std::to_string(r.number) + " " + r.status + "/" + r.conclusion + " " + r.title + " " + r.branch + " " + r.event + " " + r.created;
    check("runs", got, "99 CI #12 completed/failure Fix main push 2026-01-02T03:04:05Z");
    CiRunView v;
    const bool ok = ci_run_read(R"({"displayTitle":"Fix","status":"completed","conclusion":"success","headBranch":"main","headSha":"abc","event":"push","url":"https://x/r/99",)"
                                R"("jobs":[{"databaseId":5,"name":"build","status":"completed","conclusion":"success","steps":[{"name":"Set up","status":"completed","conclusion":"success"}]}]})",
                                &v);
    check("a run", std::string(ok ? "" : "no ") + v.title + " " + v.sha + " " + std::to_string(v.jobs.size()) + " " + (v.jobs.empty() ? "" : v.jobs[0].name + " " + std::to_string(v.jobs[0].id) + " " + v.jobs[0].steps.at(0).name) + " " + v.url,
          "Fix abc 1 build 5 Set up https://x/r/99");
    check("a run, not JSON", ci_run_read("<html>", &v) ? "yes" : "no", "no");
    got.clear();
    for (const CiArtefact& a : ci_artefacts_read(R"({"total_count":1,"artifacts":[{"name":"logs","size_in_bytes":2048,"expired":true}]})"))
        got += a.name + " " + std::to_string(a.size) + (a.expired ? " expired" : "");
    check("artefacts", got, "logs 2048 expired");
    got.clear();
    for (const CiArtefact& a : ci_artefacts_read("[{\"id\":1,\"name\":\"a\"}]\n[{\"id\":2,\"name\":\"b\"}]\n[]\n")) got += std::to_string(a.id) + a.name;
    check("artefacts of every page", got, "1a2b");
    check("a runner's path", ci_path_map("/home/runner/work/blit/blit/src/a.c:3: error", "/me/blit"), "/me/blit/src/a.c:3: error");
    check("the folder itself", ci_path_map("<source>/home/runner/work/blit/blit</source> D:\\a\\blit\\blit", "/me"), "<source>/me</source> /me");
    check("not one whose name goes on", ci_path_map("/home/runner/work/blit/blit-two/a.c", "/me"), "/home/runner/work/blit/blit-two/a.c");
    check("not twice its name", ci_path_map("/home/runner/work/blit/other/a.c", "/me"), "/home/runner/work/blit/other/a.c");
    check("each of a text's, whatever runner's, after one that is not", ci_path_map("/home/runner/work/a/b/x /home/runner/work/blit/blit/a.c /Users/runner/work/r/r/b.c\nD:/a/r/r/c.c /home/runner/work/blit/blit/d.c", "/me"),
          "/home/runner/work/a/b/x /me/a.c /me/b.c\n/me/c.c /me/d.c");
    check("a GitLab runner's", gitlab_path_map("/builds/g/p/a.c:1 /builds/g/other/b.c /builds/g/p/c.c", "g/p", "/me"), "/me/a.c:1 /builds/g/other/b.c /me/c.c");
    {
        // A report of many paths is read once, not once for each path (which
        // would be 100,000 times 6 MB here).
        std::string report, want;
        for (int i = 0; i < 100'000; ++i) report += "SF:/home/runner/work/r/r/src/file.c\nDA:1,1\nDA:2,0\n", want += "SF:/me/src/file.c\nDA:1,1\nDA:2,0\n";
        const auto from = std::chrono::steady_clock::now();
        const bool same = ci_path_map(report, "/me") == want;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - from).count();
        check("a report of many", same ? "as wanted" : "not", "as wanted");
        check("in one pass", ms < 2000 * kSlowdown ? "soon" : std::to_string(ms) + " ms", "soon");
    }
    got.clear();
    for (const IssueRow& i : issues_read(R"([{"number":3,"title":"Crash","author":{"login":"bo"},"labels":[{"name":"bug"},{"name":"ui"}],"comments":[{},{}]}])"))
        got += std::to_string(i.number) + " " + i.title + " " + i.author + " " + i.labels + " " + std::to_string(i.comments);
    check("issues", got, "3 Crash bo bug, ui 2");
    check("one closed as not planned", issues_read(R"([{"number":3,"stateReason":"NOT_PLANNED"}])").at(0).unplanned ? "yes" : "no", "yes");
    got.clear();
    for (const char* typed : {"12", " #12 ", "0", "", "#", "12a", "-3", "1.5", "9999999999999"}) got += std::to_string(issue_number(typed)) + " ";
    check("an issue's number as typed", got, "12 12 0 0 0 0 0 0 0 ");
    got.clear();
    for (const GitLabMr& m : gitlab_mrs_read(R"([{"iid":4,"title":"Add","author":{"username":"cy"},"source_branch":"add","target_branch":"main","web_url":"https://x/4","work_in_progress":true}])"))
        got += "!" + std::to_string(m.iid) + " " + m.title + " " + m.author + " " + m.source + ">" + m.target + " " + m.url + (m.draft ? " draft" : "");
    check("merge requests", got, "!4 Add cy add>main https://x/4 draft");
    got.clear();
    for (const GitLabMr& m : gitlab_mrs_read(R"([{"iid":4,"source_project_id":1,"target_project_id":1},{"iid":5,"source_project_id":2,"target_project_id":1}])")) got += m.fork ? "fork " : "own ";
    check("a fork's merge request", got, "own fork ");
    got.clear();
    for (const char* status : {"success", "failed", "running", "pending", "canceled", "skipped", "manual", ""}) got += gitlab_branch_said(7, status) + "|";
    check("a branch with a merge request, and its pipeline", got, "!7 ✓|!7 ✗|!7 ●|!7 ●|!7 ⊘|!7 ⊘|!7 ○|!7|");
    check("one with none", gitlab_branch_said(0, "failed") + "|" + gitlab_branch_said(0, "") + "|", "CI ✗||");
    got.clear();
    for (const GitLabPipelineRow& p : gitlab_pipelines_read(R"([{"id":8,"status":"failed","ref":"main","source":"push","created_at":"2026-01-01T00:00:00Z","web_url":"https://x/p/8"}])"))
        got += std::to_string(p.id) + " " + p.status + " " + p.ref + " " + p.source + " " + p.created + " " + p.url;
    check("pipelines", got, "8 failed main push 2026-01-01T00:00:00Z https://x/p/8");
    std::vector<GitLabJob> jobs;
    const bool jok = gitlab_jobs_read(R"([{"id":2,"name":"test","stage":"test","status":"failed","duration":12.5,"allow_failure":true},{"id":1,"name":"build","stage":"build","status":"success","duration":null}])", &jobs);
    got.clear();
    for (const GitLabJob& j : jobs) got += std::to_string(j.id) + " " + j.name + "/" + j.stage + " " + j.status + " " + std::to_string(static_cast<int>(j.seconds)) + (j.allow_failure ? " may" : "") + "|";
    check("jobs, oldest first", std::string(jok ? "" : "no ") + got, "1 build/build success 0|2 test/test failed 12 may|");
    check("a project's path", gitlab_project_path("git@gitlab.com:group/sub/p.git") + " " + gitlab_project_path("https://gitlab.example.org/g/p/"), "group/sub/p g/p");
    check("a job's log", gitlab_log_tidy("section_start:1700000000:build_script\r\x1b[0K\x1b[32;1m$ make\x1b[0;m\r\nok\n"), "$ make\nok\n");
    check("a marker after text with no line's end, after a time and with options",
          gitlab_log_tidy("done\x1b[0Ksection_end:1700000000:step_script\r\x1b[0K\n2026-01-02T03:04:05.123456Z 00O section_start:1700000001:a.b-c[collapsed=true]\r\x1b[0KHeader\n"),
          "done\n2026-01-02T03:04:05.123456Z 00O Header\n");
    const std::string words = "+    - echo -e \"\\e[0Ksection_start:`date +%s`:x\\r\\e[0KHi\"\nsection_end: the last\nsection_start:12:x\nsection_start:12:x[\nsection_start:12:x";
    check("only words that look like one: kept, and what follows", gitlab_log_tidy(words), words);
    check("with Windows's line ends", gitlab_log_tidy("section_start:12:x\r\nnext\r\n"), "section_start:12:x\nnext\n");
    check("pages", json_pages("[1,{\"a\":\"]\\\"[\"}][] [ ]\n[[2],3]\n"), "[1,{\"a\":\"]\\\"[\"},[2],3]");
    check("one page", json_pages("[]") + json_pages("[ 1 ]"), "[][1 ]");
    check("no pages", json_pages("{\"message\":\"404\"}") + json_pages("") + json_pages("[1") + json_pages("[1]x"), "{\"message\":\"404\"}[1[1]x");
    std::vector<GitLabNote> notes;
    const bool nok = gitlab_notes_read(R"([{"notes":[{"system":true,"body":"added 1 commit","author":{"username":"bo"}}]},{"notes":[{"body":"Why?","author":{"username":"ada"},"position":{"new_path":"a.c","new_line":2}},{"body":"So.","author":{"username":"bo"},"position":{"old_path":"b.c","old_line":5}}]}][{"notes":[{"body":"Good.","author":{"username":"cy"}}]}])", &notes);
    got.clear();
    for (const GitLabNote& n : notes) got += (n.first ? "*" : "") + n.author + " " + n.body + " " + n.path + ":" + std::to_string(n.line) + "|";
    check("a merge request's comments, of every page", std::string(nok ? "" : "no ") + got, "*ada Why? a.c:2|bo So. b.c:5|*cy Good. :0|");
    check("not JSON", gitlab_notes_read("404", &notes) ? "yes" : "no", "no");
    using enum CheckState;
    check("checks: those over with nothing to say left out", checks_said({{"a", kPassed}, {"b", kSkipped}, {"c", kFailed}, {"d", kRunning}, {"e", kWaiting}, {"f", kPassed}}), " \u2713" "2 \u2717" "1 \u25CF" "2");
    check("all skipped", checks_said({{"b", kSkipped}}), "");
    PrView pr;
    const bool pok = pr_view_read(R"({"number":7,"title":"Fix","body":"b","author":{"login":"ada"},"state":"OPEN","isDraft":false,"reviewDecision":"CHANGES_REQUESTED","headRefName":"fix","baseRefName":"main","additions":2,"deletions":1,"mergeable":"UNKNOWN",)"
                                  R"("files":[{"path":"a.c","additions":2,"deletions":1}],"comments":[{"author":{"login":"bo"},"body":"Hi","createdAt":"2026-01-02T03:04:05Z"}],)"
                                  R"("statusCheckRollup":[{"name":"mac","workflowName":"tests","status":"COMPLETED","conclusion":"FAILURE","detailsUrl":"https://github.com/o/r/actions/runs/99/job/5"},{"name":"l","status":"IN_PROGRESS","conclusion":""},{"context":"ext","state":"SUCCESS","targetUrl":"https://x"},{"name":"s","status":"COMPLETED","conclusion":"SKIPPED"}]})", &pr);
    got = std::string(pok ? "" : "no ") + pr.state + "/" + pr.decision + "/" + pr.merges + " " + pr.head + ">" + pr.base + " " + pr.files.at(0).path + " " + pr.conversation.at(0).author;
    for (const PrCheck& c : pr.checks) got += "|" + c.name + " " + std::to_string(static_cast<int>(c.state)) + " " + std::to_string(c.run);
    check("a pull request's tab", got, "open/changes requested/ fix>main a.c bo|tests / mac 3 99|l 1 0|ext 2 0|s 4 0");
    got.clear();
    for (const CiLogLine& l : ci_log_read("build\tMake\t\xEF\xBB\xBF" "2026-01-02T03:04:05.1234567Z cc a.c\r\nbuild\tUNKNOWN STEP\tplain\nno tabs\n")) got += l.step + ":" + l.text + "@" + l.time + "|";
    check("a job's log by its lines", got, "Make:cc a.c@2026-01-02T03:04:05.1234567Z|:plain@|:no tabs@|");
    got.clear();
    std::vector<CiLogLine> plain = ci_plain_log_read("2026-01-02T03:04:04.9Z before\n2026-01-02T03:04:05.1234567Z one two\r\nno time\n2026-01-02T03:04:07.0Z \n2026-01-02T03:04:08.5Z c\n2026-01-02T03:04:20Z after\n");
    for (const CiLogLine& l : plain) got += l.text + "@" + l.time + "|";
    check("a log of the server's own", got, "before@2026-01-02T03:04:04.9Z|one two@2026-01-02T03:04:05.1234567Z|no time@|@2026-01-02T03:04:07.0Z|c@2026-01-02T03:04:08.5Z|after@2026-01-02T03:04:20Z|");
    // Which step wrote a line, told by its time: the last that had started; none once it is over.
    const auto step = [](const char* name, const char* conclusion, const char* from, const char* to) { return CiStep{name, "completed", conclusion, ci_span_read(from, to)}; };
    const std::vector<CiStep> steps = {step("Set up", "success", "2026-01-02T03:04:05Z", "2026-01-02T03:04:07Z"), step("Make", "failure", "2026-01-02T04:04:07+01:00", "2026-01-02T04:04:10+01:00"),
                                       step("Upload", "skipped", "2026-01-02T03:04:08Z", "2026-01-02T03:04:08Z")};
    ci_log_steps(&plain, steps);
    got.clear();
    for (const CiLogLine& l : plain) got += l.step + "|";
    check("steps by their times", got, "|Set up|Set up|Make|Make||");
    plain = {{"Make", "said", "2026-01-02T03:04:05Z"}, {"", "a line under it", ""}};
    ci_log_steps(&plain, steps);
    check("one the server says stays", plain[0].step + "|" + plain[1].step, "Make|Make");
    got.clear();
    for (const LogEntry& e : ci_log_entries({{"Make", "\x1b[32mcc\x1b[0m a.c", "2026-01-02T03:04:05.1234567Z"}, {"Make", "a.c:1:2: error: no", "2026-01-02T03:04:06Z"}, {"Make", "    int x", ""}, {"", "##[warning]Node 20 is old", ""}, {"", "##[error]Process completed", ""}, {"", "end", ""}}))
        got += std::to_string(e.line) + " " + std::to_string(e.level) + " " + e.time + " " + e.message + (e.fields.empty() ? "" : " " + e.fields[0].key + "=" + e.fields[0].value) + "|";
    check("as the log view's entries", got, "1 4 2026-01-02T03:04:05.123Z cc a.c step=Make|2 1 2026-01-02T03:04:06Z a.c:1:2: error: no step=Make|3 1      int x step=Make|4 2  Node 20 is old|5 1  Process completed|6 4  end|");
    // A run's jobs and steps with how long each took: the lines under a job add up to it.
    check("lengths of time", ci_time_text(0) + ", " + ci_time_text(59) + ", " + ci_time_text(120) + ", " + ci_time_text(7205), "0 s, 59 s, 2 min 0 s, 2 h 0 min 5 s");
    check("no time yet", std::to_string(ci_span_read("2026-01-02T03:04:05Z", "0001-01-01T00:00:00Z").seconds()) + std::to_string(ci_span_read("1970-01-01T01:00:00+01:00", "").from), "00");
    CiRunView timed;
    ci_run_read(R"({"jobs":[{"databaseId":5,"name":"build","status":"completed","conclusion":"failure","startedAt":"2026-01-02T03:00:00Z","completedAt":"2026-01-02T03:02:10Z","steps":[)"
                R"({"name":"Set up","status":"completed","conclusion":"success","startedAt":"2026-01-02T03:00:01Z","completedAt":"2026-01-02T03:00:03Z"},)"
                R"({"name":"Make","status":"completed","conclusion":"failure","startedAt":"2026-01-02T03:00:03Z","completedAt":"2026-01-02T03:02:08Z"},)"
                R"({"name":"Upload","status":"completed","conclusion":"skipped","startedAt":"2026-01-02T03:02:08Z","completedAt":"2026-01-02T03:02:08Z"}]},)"
                R"({"databaseId":6,"name":"long","status":"in_progress","conclusion":"","startedAt":"2026-01-02T03:00:00Z","completedAt":"0001-01-01T00:00:00Z","steps":[{"name":"Run","status":"in_progress","conclusion":"","startedAt":"2026-01-02T03:00:05Z","completedAt":"0001-01-01T00:00:00Z"}]},)"
                R"({"databaseId":7,"name":"untimed","status":"completed","conclusion":"success","steps":[{"name":"Run","status":"completed","conclusion":"success"}]}]})", &timed);
    got.clear();
    for (const CiJobLine& l : ci_job_lines(timed.jobs, ci_span_read("2026-01-02T03:01:05Z", {}).from)) got += l.text + (l.failed ? "!" : "") + "|";
    check("a run's lines", got,
          "\u2717 build  2 min 10 s!|    \u2713 Set up  2 s|    \u2717 Make  2 min 5 s!|    \u2298 Upload|      outside its steps  3 s|\u25CF long  1 min 5 s so far|    \u25CF Run  1 min 0 s so far|\u2713 untimed|    \u2713 Run|");
    for (const char* s : {"GET https://gitlab.com/api/v4/user: 401 {message: 401 Unauthorized}", "glab: 401 Unauthorized (HTTP 401)", "failed with status code 401", "run `glab auth login`"})
        check(s, gitlab_not_signed_in(s) ? "not signed in" : "another reason", "not signed in");
    for (const char* s : {"GET https://gitlab.com/api/v4/projects/1/jobs/54017/trace: 404 {message: 404 Not Found}", "GET .../merge_requests/401: 500 {}", "!401 has conflicts", ""})
        check(s, gitlab_not_signed_in(s) ? "not signed in" : "another reason", "another reason");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("forgeread: all passed\n");
    return failed ? 1 : 0;
}
