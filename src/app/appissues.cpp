// Issues, through GitHub's own command, gh (as pull requests are,
// apppr.cpp): "Git: Issues…" lists the repository's open ones, "Git: Closed
// issues…" the closed; one chosen, or asked for by its number, opens its tab (what it is, its labels, who it is for, its description and
// its conversation, as Markdown made readable); from there it can be
// commented on, closed or opened again, each asked first, as is a new one.
#include <algorithm>

#include "appissues.hpp"
#include "forgeread.hpp"
#include "forgetab.hpp"
#include "gitpanel.hpp"
#include "json.hpp"

namespace blit {

namespace {

// Its labels' names, joined ("bug, ui").
std::string labels_of(const json::Value v) {
    std::string out;
    for (const json::Value l : v) out += (out.empty() ? "" : ", ") + std::string(l["name"].str());
    return out;
}

}  // namespace

IssuesFeature::IssuesFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, ForgeAccess& forge, LspAccess& code)
    : panels_(panels), status_(status), workspace_(workspace), forge_(forge), tabs_(std::make_shared<ForgeTabs>(docs, panels, code, "Issue")) {}

// Why gh did not do it, said: whether it did not.
bool IssuesFeature::failed(int code, const std::string& out, const std::string& err) {
    if (code != 0) status_.notify(gh_failed(code, out, err), code < 0 ? 1 : 0);
    return code != 0;
}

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
        if (failed(code, out, err)) return;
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
    status_.ask("The issue's number", {}, [this](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        if (const i64 n = issue_number(typed)) return tab(n), std::string();
        return "Not an issue's number: " + typed;
    });
}

// An issue's tab, made (or made again) from what gh says of it.
void IssuesFeature::tab(i64 n) {
    forge_.pr_run({"issue", "view", std::to_string(n), "--json", "number,title,body,author,state,stateReason,labels,assignees,milestone,comments,createdAt,url"},
           [this, n, root = workspace_.git_root()](int code, const std::string& out, const std::string& err) {
               if (failed(code, out, err)) return;
               json::Doc doc;
               if (!doc.parse(out)) return status_.notify("gh's answer could not be read", 1);
               const json::Value v = doc.root();
               std::string state(v["state"].str());
               std::transform(state.begin(), state.end(), state.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
               if (const std::string why(v["stateReason"].str()); state == "closed" && why == "NOT_PLANNED") state = "closed, not planned";
               std::string said = std::string(v["author"]["login"].str()) + " \xC2\xB7 " + state + " \xC2\xB7 " + std::string(v["createdAt"].str()).substr(0, 10);
               if (const std::string l = labels_of(v["labels"]); !l.empty()) said += " \xC2\xB7 " + l;
               std::string who;
               for (const json::Value a : v["assignees"]) who += (who.empty() ? "" : ", ") + std::string(a["login"].str());
               if (!who.empty()) said += " \xC2\xB7 for " + who;
               if (v["milestone"].exists() && !v["milestone"]["title"].str().empty()) said += " \xC2\xB7 " + std::string(v["milestone"]["title"].str());
               const std::string url(v["url"].str());
               std::vector<PrView::Said> all;
               for (const json::Value c : v["comments"]) all.push_back({std::string(c["author"]["login"].str()), std::string(c["createdAt"].str()), std::string(c["body"].str())});
               ForgeText text;
               text.title(n, v["title"].str(), said, url);
               text.description(v["body"].str());
               text.conversation(all);
               tabs_->open(root, n, std::move(text.text), url);
               status_.redraw();
           });
}

// What is told to it from its tab: a comment, closed, opened again (each asked first).
void IssuesFeature::tell(const std::string& what) {
    const i64 n = tabs_->here(workspace_.git_root());
    if (!n) return status_.notify("No issue open in a tab", 1);
    const std::string tag = "#" + std::to_string(n);
    if (what == "browse") {
        if (const std::string url = tabs_->url(workspace_.git_root(), n); !url.empty()) return panels_.open_link_outside(url);
        return status_.notify("No address known for issue " + tag, 1);
    }
    auto again = [this, n](int code, const std::string& out, const std::string& err) {
        if (!failed(code, out, err)) tab(n);
    };
    if (what == "comment") {
        forge_comment(status_, "issue " + tag, "GitHub", [this, n, again](const std::string& text) {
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
                if (failed(code, out, err)) return;
                const std::string url = gitui::first_line(out);
                const size_t slash = url.rfind('/');
                const i64 made = slash == std::string::npos ? 0 : std::atoll(url.c_str() + slash + 1);
                status_.notify("Made issue " + (made ? "#" + std::to_string(made) : url));
                if (made) tab(made);
            });
        });
    });
}

}  // namespace blit
