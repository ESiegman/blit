#pragma once
// Patches sent by mail with `git send-email` ("Git: Send patches by
// mail…", src/app/appgitmail.cpp): its words, what a run of it without
// sending says who the mails would go to, how many a run has sent, and
// what went wrong.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// (to, cc: as typed, a comma between two; files: the patches, in order;
// dry: nothing is sent. It never asks: blit has.)
std::vector<std::string> git_mail_words(const std::string& to, const std::string& cc, const std::vector<std::string>& files, bool dry);

// What it says it sent, or would: git adds to the ones typed whom the
// patches name (Cc: and Signed-off-by: lines), and whom its settings do.
struct GitMail {
    size_t count = 0;                  // the mails
    std::string through;               // the server, or the program that sends them
    std::string from;
    std::vector<std::string> to, cc;   // each once
    std::vector<std::string> hidden;   // those who get it and are named in neither (sendemail.bcc)
};
GitMail git_mail_read(std::string_view said);

// Why it failed, in a line.
std::string git_mail_failed(std::string_view said);

}  // namespace blit
