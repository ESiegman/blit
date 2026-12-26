// What `git send-email` is told, and what it says of the mails it sends
// (src/editor/gitmail.hpp): its words are git 2.55's.
#include <cstdio>
#include <string>

#include "gitmail.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string joined(const std::vector<std::string>& all, const char* between = " | ") {
    std::string out;
    for (const std::string& s : all) out += (out.empty() ? "" : between) + s;
    return out;
}

static std::string said(const GitMail& m) {
    return std::to_string(m.count) + " by " + m.through + " from " + m.from + "; to " + joined(m.to) + "; cc " + joined(m.cc) + "; hidden " + joined(m.hidden);
}

int main() {
    check("looked at first", joined(git_mail_words("a@example.invalid, b@example.invalid", "", {"p/1.patch", "p/2.patch"}, true), " "),
          "send-email --confirm=never --8bit-encoding=UTF-8 --to=a@example.invalid, b@example.invalid --dry-run p/1.patch p/2.patch");
    check("sent", joined(git_mail_words("a@example.invalid", "c@example.invalid", {"1.patch"}, false), " "),
          "send-email --confirm=never --8bit-encoding=UTF-8 --to=a@example.invalid --cc=c@example.invalid 1.patch");

    // By a program: whom the patches name is added, and who gets them unnamed is told.
    const std::string one = R"(p/0001-Change-1.patch
p/0002-Change-2.patch
(mbox) Adding cc: Ada L <ada@example.invalid> from line 'From: Ada L <ada@example.invalid>'
(body) Adding cc: Rev One <rev@example.invalid> from line 'Cc: Rev One <rev@example.invalid>'
Dry-OK. Log says:
Sendmail: /usr/bin/my mailer -i a@example.invalid b@example.invalid ada@example.invalid rev@example.invalid hid@example.invalid
From: Ada L <ada@example.invalid>
To: a@example.invalid,
	B <b@example.invalid>
Cc: Ada L <ada@example.invalid>,
	Rev One <rev@example.invalid>
Subject: [PATCH 1/2] To: nobody@example.invalid
Message-ID: <20261226071141.2048-1-ada@example.invalid>

Result: OK
)";
    check("by a program", said(git_mail_read(one)),
          "1 by /usr/bin/my mailer from Ada L <ada@example.invalid>; to a@example.invalid | B <b@example.invalid>; cc Ada L <ada@example.invalid> | Rev One <rev@example.invalid>; hidden hid@example.invalid");
    // By a server; the second mail has someone the first has not.
    const std::string two = R"(OK. Log says:
Server: smtp.example.invalid
MAIL FROM:<ada@example.invalid>
RCPT TO:<A@example.invalid>
From: Ada L <ada@example.invalid>
To: a@example.invalid
Subject: [PATCH 1/2] One

Result: 250
OK. Log says:
Server: smtp.example.invalid
MAIL FROM:<ada@example.invalid>
RCPT TO:<a@example.invalid>
RCPT TO:<cy@example.invalid>
From: Ada L <ada@example.invalid>
To: a@example.invalid
Cc: cy@example.invalid
Subject: [PATCH 2/2] Two

Result: 250
)";
    check("by a server", said(git_mail_read(two)), "2 by smtp.example.invalid from Ada L <ada@example.invalid>; to a@example.invalid; cc cy@example.invalid; hidden ");
    check("nothing sent", said(git_mail_read("p/0001-Change-1.patch\n")), "0 by  from ; to ; cc ; hidden ");

    check("not installed", git_mail_failed("git: 'send-email' is not a git command. See 'git --help'.\n"), "git send-email is not installed there: most systems have it in a package of its own, git-email");
    check("no name", git_mail_failed("\n*** Please tell me who you are.\n\nRun\n\n  git config --global user.email \"you@example.com\"\n"), "git does not know who you are: set user.name and user.email (git config)");
    check("no server", git_mail_failed("Unable to initialize SMTP properly. Check config and use --smtp-debug. VALUES: server=localhost port=1 at /usr/lib/git-core/git-send-email line 1823.\n"),
          "Unable to initialize SMTP properly. Check config and use --smtp-debug. VALUES: server=localhost port=1");
    check("a patch it does not send", git_mail_failed("fatal: p/1.patch:35 is longer than 998 characters\nwarning: no patches were sent\n"), "fatal: p/1.patch:35 is longer than 998 characters");
    check("no word of why", git_mail_failed("\n"), "it said nothing");
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
