#include "gitmail.hpp"

#include <algorithm>

#include "strutil.hpp"

namespace blit {

namespace {

void add_once(std::vector<std::string>& to, std::string_view who) {
    who = str_trim(who);
    if (who.ends_with(',')) who.remove_suffix(1);
    if (!who.empty() && !std::ranges::contains(to, who)) to.emplace_back(who);
}

// "Ada L <ada@x>" -> "ada@x"
std::string address_of(std::string_view who) {
    const size_t open = who.rfind('<'), close = who.rfind('>');
    if (open != std::string_view::npos && close != std::string_view::npos && close > open) who = who.substr(open + 1, close - open - 1);
    return str_lower(str_trim(who));
}

}  // namespace

std::vector<std::string> git_mail_words(const std::string& to, const std::string& cc, const std::vector<std::string>& files, bool dry) {
    std::vector<std::string> words = {"send-email", "--confirm=never", "--8bit-encoding=UTF-8", "--to=" + to};
    if (!cc.empty()) words.push_back("--cc=" + cc);
    if (dry) words.push_back("--dry-run");
    words.insert(words.end(), files.begin(), files.end());
    return words;
}

GitMail git_mail_read(std::string_view said) {
    GitMail out;
    std::vector<std::string> gets;  // (every address a mail goes to)
    std::vector<std::string>* list = nullptr;  // (the header a line that starts with a tab goes on with)
    bool in = false;                // (in a mail's log: how it is sent, then its headers up to an empty line)
    for (std::string_view line : str_lines(said)) {
        if (line == "OK. Log says:" || line == "Dry-OK. Log says:") {
            ++out.count, in = true, list = nullptr;
            continue;
        }
        if (!in) continue;
        if (line.empty()) {
            in = false;
            continue;
        }
        if (line.starts_with('\t') || line.starts_with(' ')) {
            if (list) add_once(*list, line);
            continue;
        }
        list = nullptr;
        if (line.starts_with("Server: ")) out.through = std::string(str_trim(line.substr(8)));
        else if (line.starts_with("RCPT TO:")) add_once(gets, address_of(line.substr(8)));
        else if (line.starts_with("Sendmail: ")) {  // (PROGRAM -i ADDRESS ADDRESS)
            const size_t at = line.rfind(" -i ");
            if (at == std::string_view::npos) continue;
            out.through = std::string(line.substr(10, at - 10));
            for (const std::string_view who : str_words(line.substr(at + 4))) add_once(gets, address_of(who));
        } else if (line.starts_with("From: ")) out.from = std::string(str_trim(line.substr(6)));
        else if (line.starts_with("To: ")) add_once(*(list = &out.to), line.substr(4));
        else if (line.starts_with("Cc: ")) add_once(*(list = &out.cc), line.substr(4));
    }
    const auto named = [&](const std::string& who) {
        const auto is = [&](const std::string& x) { return address_of(x) == who; };
        return std::ranges::any_of(out.to, is) || std::ranges::any_of(out.cc, is);
    };
    for (const std::string& who : gets)
        if (!named(who)) out.hidden.push_back(who);
    return out;
}

std::string git_mail_failed(std::string_view said) {
    if (said.find("'send-email' is not a git command") != std::string_view::npos) return "git send-email is not installed there: most systems have it in a package of its own, git-email";
    if (said.find("tell me who you are") != std::string_view::npos) return "git does not know who you are: set user.name and user.email (git config)";
    std::string_view why;
    for (std::string_view line : str_lines(said)) {
        line = str_trim(line);
        if (line.empty()) continue;
        why = line;
        if (line.starts_with("fatal: ") || line.starts_with("error: ")) break;
    }
    // (Perl's own: "... at /usr/lib/git-core/git-send-email line 1823.")
    if (const size_t at = why.rfind(" at /"); at != std::string_view::npos && why.find(" line ", at) != std::string_view::npos) why = why.substr(0, at);
    return why.empty() ? "it said nothing" : std::string(why);
}

}  // namespace blit
