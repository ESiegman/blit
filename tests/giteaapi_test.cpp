// Gitea's and Forgejo's API (giteaapi.hpp): where an origin's pages are,
// what is asked and signed, the answers of both (their shapes as their own
// API descriptions give them: Gitea 1.26's, Forgejo 17's) read into the
// same, threads, failures in words, runners' paths.
#include <cstdio>
#include <string>

#include "giteaapi.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string site(const char* origin, const char* address = "") {
    GiteaSite s;
    if (!gitea_site(origin, address, &s)) return "none";
    return s.web + " " + s.host + " " + s.owner + " " + s.repo;
}

static std::string mark(CheckState s) { return s == CheckState::kPassed ? "ok" : s == CheckState::kFailed ? "bad" : s == CheckState::kSkipped ? "skip" : "wait"; }

static void sites() {
    check("https", site("https://codeberg.org/ada/poem.git"), "https://codeberg.org codeberg.org ada poem");
    check("a user, a port, a folder", site("https://ada:pw@git.example.edu:3000/git/ada/poem"), "https://git.example.edu:3000/git git.example.edu:3000/git ada poem");
    check("http stays http", site("http://10.0.0.5:3000/ada/poem.git/"), "http://10.0.0.5:3000 10.0.0.5:3000 ada poem");
    check("scp's form", site("git@Codeberg.org:ada/poem.git"), "https://codeberg.org codeberg.org ada poem");
    check("ssh, its port left out", site("ssh://git@git.example.edu:2222/ada/poem.git"), "https://git.example.edu git.example.edu ada poem");
    check("ssh, the address said", site("ssh://git@git.example.edu:2222/ada/poem.git", "http://git.example.edu:3000/"), "http://git.example.edu:3000 git.example.edu:3000 ada poem");
    check("no owner", site("git@codeberg.org:poem.git"), "none");
    check("a folder here", site("/srv/git/ada/poem.git"), "none");
    check("nothing", site(""), "none");
    check("an address typed", gitea_address(" Codeberg.org/ "), "https://codeberg.org");
    check("the API's", gitea_address("http://git.example.edu:3000/sub/api/v1/"), "http://git.example.edu:3000/sub");
    check("not one", gitea_address("ftp://x") + gitea_address("https://") + gitea_address("a b") + gitea_address("x/?q"), "");
}

static void asking() {
    GiteaSite s;
    gitea_site("https://codeberg.org/ada/my poem.git", "", &s);
    const HttpAsk a = gitea_ask(s, "GET", "/pulls", {}, "t0ken");
    check("a request", a.method + " " + a.url + " " + a.headers.at(0).first + ": " + a.headers.at(0).second + (a.has_body ? " body" : ""), "GET https://codeberg.org/api/v1/repos/ada/my%20poem/pulls Authorization: token t0ken");
    check("a GET sent on is followed, a POST is not", std::to_string(a.follow) + std::to_string(gitea_ask(s, "POST", "/pulls", "{}", "").follow), "10");
    check("not signed in", std::to_string(gitea_ask(s, "GET", "", {}, "").headers.size()), "0");
    const HttpAsk p = gitea_ask(s, "POST", "/pulls", R"({"a":"b\n"})", "");
    check("a body goes through curl's input, on one line", http_ask_wrong(p) + (http_curl(p, {}, "blit").input.find("data-raw = \"{\\\"a\\\":\\\"b\\\\n\\\"}\"\n") != std::string::npos ? "there" : "not"), "there");
    HttpAnswer h;
    h.why = "timed out";
    check("no answer", gitea_failed(s, h, false, {}), "codeberg.org: timed out");
    h.status = 401;
    check("not signed in, said", gitea_failed(s, h, false, {}), "codeberg.org wants a token for this: make one in its settings, under Applications, and \"Keep a token in the keychain\xE2\x80\xA6\" keeps it");
    check("a token it does not take", gitea_failed(s, h, true, {}), "codeberg.org does not take the token kept for it: \"Keep a token in the keychain\xE2\x80\xA6\" keeps another");
    h.status = 404;
    check("an older server", gitea_failed(s, h, true, "runs"), "codeberg.org has no runs");
    check("nothing there", gitea_failed(s, h, true, {}), "codeberg.org has no such thing in ada/my poem, or the token cannot see it");
    h.status = 422, h.body = R"({"message":"approve your own pull is not allowed","url":"x"})";
    check("its own words", gitea_failed(s, h, true, {}), "codeberg.org: approve your own pull is not allowed");
    h.status = 502, h.body = "<html>";
    check("no words", gitea_failed(s, h, true, {}), "codeberg.org answered 502");
    h.status = 301;
    check("a post sent on", gitea_failed(s, h, true, {}), "codeberg.org sends this on to another address, so it was not posted: git.forge_urls[\"codeberg.org\"] in init.lua says where its pages are");
}

static void pulls() {
    std::string got;
    for (const PrInfo& p : gitea_prs_read(R"([{"number":12,"title":"Louder","user":{"login":"bo"},"head":{"ref":"loud"},"base":{"ref":"main"},"draft":true,"state":"open","html_url":"https://x/pulls/12"},)"
                                          R"({"number":8,"title":"Soft","user":{"login":"ada"},"head":{"ref":"s"},"base":{"ref":"main"},"state":"closed","merged":true},{"number":6,"title":"No","user":{"login":"cy"},"head":{"ref":"n"},"base":{"ref":"main"},"state":"closed","merged":false}])"))
        got += std::to_string(p.number) + " " + p.title + " " + p.author + " " + p.branch + ">" + p.base + (p.draft ? " draft " : " ") + p.url + " " + p.state + "|";
    check("pull requests", got, "12 Louder bo loud>main draft https://x/pulls/12 open|8 Soft ada s>main  merged|6 No cy n>main  closed|");
    check("not JSON", std::to_string(gitea_prs_read("<html>").size()), "0");

    PrView v;
    std::string sha;
    gitea_pr_read(R"({"number":12,"title":"Louder","body":"b","state":"open","draft":false,"merged":false,"mergeable":true,"additions":3,"deletions":1,)"
                  R"("user":{"login":"bo"},"head":{"ref":"loud","sha":"abc"},"base":{"ref":"main"},"requested_reviewers":[{"login":"ada"}],"requested_reviewers_teams":null})", &v, &sha);
    check("one", v.state + "/" + v.decision + "/" + v.merges + " " + v.head + ">" + v.base + " " + sha + " +" + std::to_string(v.additions), "open/review required/mergeable loud>main abc +3");
    gitea_reviews_read(R"([{"id":1,"state":"REQUEST_CHANGES","user":{"login":"ada"},"body":"No.","submitted_at":"2026-11-30T12:00:00+01:00","comments_count":2},)"
                       R"({"id":2,"state":"APPROVED","user":{"login":"cy"},"body":"","submitted_at":"2026-11-30T12:30:00+01:00"},)"
                       R"({"id":3,"state":"PENDING","user":{"login":"me"},"body":"not yet","comments_count":4}])", &v);
    check("one asks for changes", v.decision, "changes requested");
    PrView w;
    gitea_reviews_read(R"([{"state":"REQUEST_CHANGES","user":{"login":"ada"},"body":""},{"state":"APPROVED","user":{"login":"ada"},"body":""},{"state":"REQUEST_CHANGES","dismissed":true,"user":{"login":"cy"},"body":""}])", &w);
    check("then approves; another's dismissed", w.decision, "approved");
    gitea_conversation_read(R"([{"user":{"login":"bo"},"body":"Hi","created_at":"2026-11-30T10:30:00Z"},{"user":{"login":"bo"},"body":"Why?","created_at":"2026-11-30T11:30:00Z"}])", &v);
    got.clear();
    for (const PrView::Said& s : v.conversation) got += s.author + " " + s.when + " " + s.body + "|";
    check("the conversation, a review's words in their place", got, "bo 2026-11-30T10:30:00Z Hi|ada 2026-11-30T11:00:00Z No.|bo 2026-11-30T11:30:00Z Why?|");
    const auto files = gitea_files_read(R"([{"filename":"a.c","additions":2,"deletions":0},{"filename":"b.c","additions":1,"deletions":1}])", &v);
    check("files", std::to_string(files) + " " + v.files.at(1).path, "2 b.c");

    std::vector<PrCheck> checks;
    // (the page by the run's number, as Forgejo links it; the id is another)
    gitea_checks_read(R"({"state":"failure","statuses":[{"context":"t.yml / build","status":"failure","target_url":"/ada/poem/actions/runs/12/jobs/0"},{"context":"lint","status":"success","target_url":"https://lint.example/3"},{"context":"x","status":"pending","target_url":""},{"context":"y","status":"skipped"}]})",
                      R"({"workflow_runs":[{"id":7001,"html_url":"https://codeberg.org/ada/poem/actions/runs/12"}]})", &checks);
    got.clear();
    for (const PrCheck& c : checks) got += c.name + " " + mark(c.state) + " " + std::to_string(c.run) + "|";
    check("checks", got, "t.yml / build bad 7001|lint ok 0|x wait 0|y skip 0|");
}

static void comments() {
    const char* reviews = R"([{"id":1,"state":"COMMENT","comments_count":2},{"id":2,"state":"APPROVED","comments_count":0},{"id":3,"state":"PENDING","comments_count":1}])";
    std::string got;
    for (const i64 id : gitea_reviews_with_comments(reviews)) got += std::to_string(id) + " ";
    check("the reviews with comments on lines", got, "1 ");
    std::vector<PrComment> all;
    gitea_comments_read(R"([{"id":22,"path":"a.c","position":3,"original_position":0,"body":"So.","user":{"login":"bo"}},{"id":23,"path":"a.c","position":0,"original_position":3,"body":"Keep","user":{"login":"cy"}}])", &all);
    gitea_comments_read(R"([{"id":21,"path":"a.c","position":3,"original_position":0,"body":"Why?","user":{"login":"ada"}}])", &all);
    gitea_threads(&all);
    got.clear();
    for (const PrComment& c : all) got += std::to_string(c.id) + "<" + std::to_string(c.reply_to) + " " + c.path + ":" + std::to_string(c.line) + " " + c.author + (c.taken_out ? " out" : "") + "|";
    check("threads by line and side", got, "21<0 a.c:3 ada|22<21 a.c:3 bo|23<0 a.c:3 cy out|");
    check("a review", gitea_review_json("COMMENT", "a \"b\"", {all[0], all[2]}),
          R"({"event":"COMMENT","body":"a \"b\"","comments":[{"path":"a.c","body":"Why?","new_position":3,"old_position":0},{"path":"a.c","body":"Keep","new_position":0,"old_position":3}]})");
}

static void runs() {
    std::string got;
    const auto one = [&](const char* json) {
        for (const CiRun& r : gitea_runs_read(json))
            got += std::to_string(r.id) + " " + r.workflow + " #" + std::to_string(r.number) + " " + r.status + "/" + r.conclusion + " " + r.title + " [" + r.branch + "] " + r.event + " " + r.created + "|";
    };
    one(R"({"total_count":2,"workflow_runs":[{"id":7001,"run_number":12,"status":"completed","conclusion":"failure","path":"tests.yml@refs/heads/main","display_title":"Louder","head_branch":"main","event":"push","started_at":"2026-11-30T11:00:00+01:00"},)"
        R"({"id":7002,"run_number":13,"status":"queued","path":"tests.yml@refs/pull/4/head","display_title":"New","head_branch":"","event":"pull_request","started_at":"1970-01-01T01:00:00+01:00"}]})");
    check("Gitea's runs", got, "7001 tests.yml #12 completed/failure Louder [main] push 2026-11-30T10:00:00Z|7002 tests.yml #13 queued/ New [#4] pull_request |");
    got.clear();
    one(R"({"total_count":2,"workflow_runs":[{"id":901,"index_in_repo":12,"status":"failure","workflow_id":"tests.yml","title":"Louder","prettyref":"main","commit_sha":"abc","event":"push","created":"2026-11-30T10:00:00Z"},{"id":902,"index_in_repo":13,"status":"running","workflow_id":"t.yml","title":"B","prettyref":"#4","event":"pull_request","created":"0001-01-01T00:00:00Z"}]})");
    check("Forgejo's", got, "901 tests.yml #12 completed/failure Louder [main] push 2026-11-30T10:00:00Z|902 t.yml #13 in_progress/ B [#4] pull_request |");
    CiRunView v;
    check("a run", std::string(gitea_run_read(R"({"id":901,"status":"cancelled","workflow_id":"t.yml","title":"B","prettyref":"main","commit_sha":"abc","event":"push","html_url":"https://x/actions/runs/901"})", &v) ? "" : "no ") + v.title + " " + v.status + "/" + v.conclusion + " " + v.sha + " " + v.branch + " " + v.url, "B completed/cancelled abc main https://x/actions/runs/901");
    check("not a run", gitea_run_read(R"({"message":"no"})", &v) ? "read" : "not", "not");
    std::vector<CiJob> jobs;
    gitea_jobs_read(R"({"total_count":1,"jobs":[{"id":5,"name":"build","status":"completed","conclusion":"failure","started_at":"2026-11-30T11:00:00+01:00","completed_at":"2026-11-30T11:01:10+01:00","steps":[{"name":"Make","number":1,"status":"completed","conclusion":"failure","started_at":"2026-11-30T11:00:00+01:00","completed_at":"2026-11-30T11:01:05+01:00"}]}]})", &jobs);
    gitea_jobs_read(R"([{"id":6,"name":"lint","status":"success","task_id":3,"needs":null},{"id":7,"name":"later","status":"blocked"}])", &jobs);
    got.clear();
    for (const CiJob& j : jobs) got += std::to_string(j.id) + " " + j.name + " " + j.status + "/" + j.conclusion + " " + std::to_string(j.steps.size()) + "|";
    check("how long Gitea's took (Forgejo does not say)", std::to_string(jobs[0].span.seconds()) + " " + std::to_string(jobs[0].steps.at(0).span.seconds()) + " " + std::to_string(jobs[1].span.seconds()), "70 65 0");
    check("both's jobs", got, "5 build completed/failure 1|6 lint completed/success 0|7 later queued/ 0|");
    got.clear();
    for (const char* json : {R"({"total_count":1,"artifacts":[{"id":1,"name":"a","size_in_bytes":5,"expired":false}]})", R"([{"id":2,"name":"b","size_in_bytes":6,"expired":true}])"})
        for (const CiArtefact& a : gitea_artefacts_read(json)) got += std::to_string(a.id) + a.name + std::to_string(a.size) + (a.expired ? "x" : "") + "|";
    check("both's artefacts", got, "1a5|2b6x|");
}

static void logs() {
    GiteaSite s;
    gitea_site("https://codeberg.org/ada/poem.git", "", &s);
    check("in a container", gitea_path_map("/workspace/ada/poem/a.c:3: and /workspace/ada/other/b.c", s, "/r"), "/r/a.c:3: and /workspace/ada/other/b.c");
    check("on the machine", gitea_path_map("In file /home/act/.cache/act/0f9a/hostexecutor/src/a.c:3, from /home/act/.cache/act/0f9a/act/x", s, "/r"), "In file /r/src/a.c:3, from /home/act/.cache/act/0f9a/act/x");
    check("the folder itself, and one whose name goes on", gitea_path_map("<source>/workspace/ada/poem</source> /workspace/ada/poem2/a.c", s, "/r"), "<source>/r</source> /workspace/ada/poem2/a.c");
    check("neither", gitea_path_map("plain", s, "/r"), "plain");
    check("each of a text's", gitea_path_map("/workspace/ada/poem/a.c /home/act/.cache/act/0f9a/hostexecutor/b.c /workspace/ada/poem/c.c", s, "/r"), "/r/a.c /r/b.c /r/c.c");
}

int main() {
    sites();
    asking();
    pulls();
    comments();
    runs();
    logs();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
