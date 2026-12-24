#pragma once
// Gitea's and Forgejo's API (/api/v1), the same but for the runs of their
// actions, where each has its own names: which server and repository an
// origin is on, a request of it, and its answers read into what the
// forges' answers are read into (forgeread.hpp). Pure functions, tested by
// tests/giteaapi_test.cpp; appgitea.cpp asks and passes on.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "forgeread.hpp"
#include "httpask.hpp"

namespace blit {

// A repository on such a server.
struct GiteaSite {
    std::string web;   // the server's address: "https://codeberg.org", no '/' at its end
    std::string host;  // as it is named to the user: "codeberg.org"
    std::string owner, repo;
};

// From origin's URL, whatever form it takes. An ssh origin does not say
// where the server's pages are: https://HOST, unless `address` (git.forge_urls')
// says. False where the URL names no owner and repository.
bool gitea_site(std::string_view origin, std::string_view address, GiteaSite* out);

// A server's address as it was typed ("codeberg.org/", "https://Git.Example.edu:3000/api/v1"),
// as GiteaSite::web has it ("": not an address).
std::string gitea_address(std::string_view typed);

// A name as a part of an address ("a/b" is "a%2Fb").
std::string gitea_url_part(std::string_view s);

// A request of the repository's: `what` after /api/v1/repos/OWNER/REPO
// ("/pulls?state=open"), `json` its body ("": none), signed in by `token`
// ("": not).
HttpAsk gitea_ask(const GiteaSite& site, std::string_view method, std::string_view what, std::string json, std::string_view token);

// Why a request did not do what it was for, for the user. `needs`: what an
// older server's API lacks, where that may be why ("" where it cannot).
std::string gitea_failed(const GiteaSite& site, const HttpAnswer& answer, bool signed_in, std::string_view needs);

// GET /pulls.
std::vector<PrInfo> gitea_prs_read(std::string_view json);

// GET /pulls/N, then what a pull request's tab shows of the rest: its
// reviews (/pulls/N/reviews: the verdict, their words), its conversation
// (/issues/N/comments), its files (/pulls/N/files, a page at a time) and
// its head's checks (/commits/SHA/status; the runs of that commit, for
// which run each is of). Each adds to the view.
bool gitea_pr_read(std::string_view json, PrView* out, std::string* head_sha);
void gitea_reviews_read(std::string_view json, PrView* out);
void gitea_conversation_read(std::string_view json, PrView* out);
size_t gitea_files_read(std::string_view json, PrView* out);  // (how many there were)
void gitea_checks_read(std::string_view status_json, std::string_view runs_json, std::vector<PrCheck>* out);

// The reviews of /pulls/N/reviews that have comments on lines, by id (not
// one still being written); one's comments added; and once all are there,
// those on the same line made a thread, as the server's page shows them.
std::vector<i64> gitea_reviews_with_comments(std::string_view json);
void gitea_comments_read(std::string_view json, std::vector<PrComment>* out);
void gitea_threads(std::vector<PrComment>* comments);

// A review to POST to /pulls/N/reviews: `event` is "APPROVED",
// "REQUEST_CHANGES" or "COMMENT", its comments on lines of the pull
// request's version (or, taken_out, of the base's).
std::string gitea_review_json(std::string_view event, std::string_view body, const std::vector<PrComment>& lines);

// GET /actions/runs, /actions/runs/N, its /jobs and its /artifacts, as
// Gitea says them and as Forgejo does, the states in GitHub's words
// ("completed", "failure"), which CiFeature shows.
std::vector<CiRun> gitea_runs_read(std::string_view json);
bool gitea_run_read(std::string_view json, CiRunView* out);
bool gitea_jobs_read(std::string_view json, std::vector<CiJob>* out);
std::vector<CiArtefact> gitea_artefacts_read(std::string_view json);

// A job's log: its lines, without the times before them.
std::vector<CiLogLine> gitea_log_read(std::string_view log);

// Text of a runner's, its checkout's paths the repository's here: in a
// container /workspace/OWNER/REPO/, on the machine itself
// ~/.cache/act/HASH/hostexecutor/.
std::string gitea_path_map(std::string_view text, const GiteaSite& site, const std::string& root);

}  // namespace blit
