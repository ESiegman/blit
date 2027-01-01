#pragma once
// A finding accepted into the project's one store (accepted.hpp), the same
// way from every checker: its reason asked for, the line shown before it is
// written, for the project or for one person alone; and what is wrong with
// the entries told in Problems. (The page of them all is RuleCheckFeature's.)
#include <functional>
#include <string>

#include "accepted.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

// Why it is accepted asked for; `then` is not called without a reason.
// (`keep`: kNever where what is typed may have a secret in it. `refused`:
// why a reason will not do, and the line stays open.)
void accepted_ask(Status& status, const std::string& question, std::function<void(const std::string& reason, const std::string& until)> then, AskKeep keep = AskKeep::kKeep,
                  std::function<std::string(const std::string& reason)> refused = {});
// Until which day asked for, where an entry needs one and the reason gave
// none (`until`: what it gave); `then` is not called without a day to come.
void accepted_ask_until(Status& status, const std::string& until, std::function<void(const std::string& until)> then);
// The entry shown as it will be written, and written where the user says
// (`now`: how many findings it accepts); `then` told the file's short name.
void accepted_keep(Status& status, const std::string& root, const Accepted& a, u64 now, std::function<void(const std::string& file)> then);
// What is wrong with the entries of every project something was checked in, in Problems.
void accepted_tell(PanelHost& panels);

}  // namespace blit
