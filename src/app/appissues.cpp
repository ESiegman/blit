// Issues, through GitHub's own command, gh (as pull requests are,
// apppr.cpp): "Git: Issues…" lists the repository's open ones, "Git: Closed
// issues…" the closed; one chosen, or asked for by its number, opens its tab (what it is, its labels, who it is for, its description and
// its conversation, as Markdown made readable); from there it can be
// commented on, closed or opened again, each asked first, as is a new one.
#include <algorithm>

#include "appissues.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "forgeread.hpp"
#include "gitpanel.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string first_line(std::string_view s) {
    std::string out(s.substr(0, s.find('\n')));
    std::erase(out, '\r');
    return out;
}


// Its labels' names, joined ("bug, ui").
std::string labels_of(const json::Value v) {
    std::string out;
    for (const json::Value l : v) out += (out.empty() ? "" : ", ") + std::string(l["name"].str());
    return out;
}

}  // namespace

// Whether origin's server has the issues blit shows: GitHub's alone (where
// origin does not say, gh does). Said where it has not.
bool IssuesFeature::served() {
    const std::string on = forge_.git_forge();
    if (on.empty() || on == "github") return true;
    const std::string name = on == "gitlab" ? "GitLab" : on == "gitea" ? "Gitea or Forgejo" : on;
    status_.notify("Issues in blit are GitHub's only: origin is on a " + name + " server", 1);
    return false;
}

// "Git: Issues…": the open ones, the most lately changed first, then a row
// for the closed; "Git: Closed issues…": those.
void IssuesFeature::list(bool closed) {
    if (!served()) return;
    std::vector<std::string> args = {"issue", "list", "--limit", "50", "--search", "sort:updated-desc", "--json", "number,title,author,labels,comments,updatedAt"};
    if (closed) args.insert(args.begin() + 2, {"--state", "closed"}), args.back() += ",stateReason";
    forge_.pr_run(std::move(args), [this, closed](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        std::vector<std::string> rows;
        std::vector<i64> numbers;
        for (const IssueRow& i : issues_read(out)) {
            std::string row = "#" + std::to_string(i.number) + "  " + i.title + "  \xC2\xB7 " + i.author;
            if (!i.labels.empty()) row += "  \xC2\xB7 " + i.labels;
            if (i.comments) row += "  \xC2\xB7 " + std::to_string(i.comments) + (i.comments == 1 ? " comment" : " comments");
            if (i.unplanned) row += "  \xC2\xB7 not planned";
            rows.push_back(std::move(row));
            numbers.push_back(i.number);
        }
        if (numbers.empty() && closed) return status_.notify("No closed issues");
        if (numbers.empty()) return status_.notify_act("No open issues", 0, "Closed issues\xE2\x80\xA6", [this] { list(true); });
        if (!closed) rows.push_back("Closed issues\xE2\x80\xA6");
        status_.choose(closed ? "Closed issues" : "Issues", std::move(rows), [this, numbers](int k) {
            if (k < 0) return;
            if (static_cast<size_t>(k) < numbers.size()) tab(numbers[static_cast<size_t>(k)]);
            else list(true);
        });
    });
}

void IssuesFeature::open_number() {
    if (!served()) return;
    status_.ask("The issue's number", {}, [this](const std::string& typed) {
        if (typed.empty()) return;
        if (const i64 n = issue_number(typed)) return tab(n);
        status_.notify("Not an issue's number: " + typed, 1);
    });
}

// An issue's tab, made (or made again) from what gh says of it.
void IssuesFeature::tab(i64 n) {
    forge_.pr_run({"issue", "view", std::to_string(n), "--json", "number,title,body,author,state,stateReason,labels,assignees,milestone,comments,createdAt,url"},
           [this, n](int code, const std::string& out, const std::string& err) {
               if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
               json::Doc doc;
               if (!doc.parse(out)) return status_.notify("gh's answer could not be read", 1);
               const json::Value v = doc.root();
               std::string text;
               auto put = [&](std::string_view line) {
                   text += line;
                   text += '\n';
               };
               auto put_block = [&](std::string_view body) {
                   for (size_t at = 0; at <= body.size();) {
                       const size_t nl = std::min(body.find('\n', at), body.size());
                       std::string l(body.substr(at, nl - at));
                       std::erase(l, '\r');
                       put(l);
                       at = nl + 1;
                   }
               };
               put("# #" + std::to_string(n) + " " + std::string(v["title"].str()));
               put("");
               std::string state(v["state"].str());
               std::transform(state.begin(), state.end(), state.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
               if (const std::string why(v["stateReason"].str()); state == "closed" && why == "NOT_PLANNED") state = "closed, not planned";
               std::string said = std::string(v["author"]["login"].str()) + " \xC2\xB7 " + state + " \xC2\xB7 " + std::string(v["createdAt"].str()).substr(0, 10);
               if (const std::string l = labels_of(v["labels"]); !l.empty()) said += " \xC2\xB7 " + l;
               std::string who;
               for (const json::Value a : v["assignees"]) who += (who.empty() ? "" : ", ") + std::string(a["login"].str());
               if (!who.empty()) said += " \xC2\xB7 for " + who;
               if (v["milestone"].exists() && !v["milestone"]["title"].str().empty()) said += " \xC2\xB7 " + std::string(v["milestone"]["title"].str());
               put(said);
               const std::string url(v["url"].str());
               urls_[n] = url;
               if (!url.empty()) put(url);
               put("");
               put("## Description");
               put("");
               const std::string body(v["body"].str());
               if (body.find_first_not_of(" \n\r") == std::string::npos) put("(none)");
               else put_block(docs_markdown(body));
               put("");
               put("## Conversation");
               for (const json::Value c : v["comments"]) {
                   put("");
                   put("### " + std::string(c["author"]["login"].str()) + " \xC2\xB7 " + std::string(c["createdAt"].str()).substr(0, 10));
                   put("");
                   put_block(docs_markdown(c["body"].str()));
               }
               if (v["comments"].size() == 0) put(""), put("(none)");
               while (text.ends_with('\n')) text.pop_back();
               u64& id = issue_tabs_[n];
               Doc* d = panels_.view_open(&id, ("Issue #" + std::to_string(n)).c_str());
               d->issue = n;
               d->measurer = {};
               d->ed.open_bytes({}, text);
               d->ed.mark_saved();
               d->wrap_choice = 1;
               code_.set_language(*d, "markdown");
               status_.redraw();
           });
}

// The issue whose tab is in front (else the last one opened): 0 if none.
i64 IssuesFeature::here() {
    if (docs_.front_doc() && docs_.front_doc()->issue) return docs_.front_doc()->issue;
    for (auto it = issue_tabs_.rbegin(); it != issue_tabs_.rend(); ++it)
        if (panels_.tab_open(it->second)) return it->first;
    return 0;
}

// What is told to it from its tab: a comment, closed, opened again (each asked first).
void IssuesFeature::tell(const std::string& what) {
    const i64 n = here();
    if (!n) return status_.notify("No issue open in a tab", 1);
    const std::string tag = "#" + std::to_string(n);
    if (what == "browse") {
        if (const std::string& url = urls_[n]; !url.empty()) return panels_.open_link_outside(url);
        return status_.notify("No address known for issue " + tag, 1);
    }
    auto again = [this, n](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
        tab(n);
    };
    if (what == "comment") {
        status_.ask("Comment on issue " + tag, {}, [this, n, tag, again](const std::string& text) {
            if (text.empty() || !status_.confirm("Post this comment on issue " + tag + " on GitHub?\n\n" + text, "Post")) return;
            forge_.pr_run({"issue", "comment", std::to_string(n), "--body", text}, again);
        });
    } else if (what == "close") {
        status_.choose("Close issue " + tag, {"Completed", "Not planned"}, [this, n, tag, again](int k) {
            if (k < 0 || k > 1) return;
            if (!status_.confirm("Close issue " + tag + " on GitHub (" + std::string(k == 0 ? "completed" : "not planned") + ")?", "Close it")) return;
            forge_.pr_run({"issue", "close", std::to_string(n), "--reason", k == 0 ? "completed" : "not planned"}, again);
        });
    } else if (what == "reopen") {
        if (!status_.confirm("Open issue " + tag + " again on GitHub?", "Reopen")) return;
        forge_.pr_run({"issue", "reopen", std::to_string(n)}, again);
    }
}

// A new issue: its title and description asked for, then made (asked first), and its tab opened.
void IssuesFeature::create() {
    if (workspace_.git_root().empty()) return status_.notify("Not in a git repository");
    if (!served()) return;
    status_.ask("The issue's title", {}, [this](const std::string& title) {
        if (title.empty()) return;
        status_.ask("Its description", {}, [this, title](const std::string& body) {
            if (!status_.confirm("Make an issue on GitHub: \xE2\x80\x9C" + title + "\xE2\x80\x9D?", "Make it")) return;
            forge_.pr_run({"issue", "create", "--title", title, "--body", body}, [this](int code, const std::string& out, const std::string& err) {
                if (code != 0) return status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
                const std::string url = first_line(out);
                const size_t slash = url.rfind('/');
                const i64 made = slash == std::string::npos ? 0 : std::atoll(url.c_str() + slash + 1);
                status_.notify("Made issue " + (made ? "#" + std::to_string(made) : url));
                if (made) tab(made);
            });
        });
    });
}

}  // namespace blit
