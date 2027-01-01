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
void accepted_ask(Status& status, const std::string& question, std::function<void(const std::string& reason, const std::string& until)> then);
// The entry shown as it will be written, and written where the user says
// (`now`: how many findings it accepts); `then` told the file's short name.
void accepted_keep(Status& status, const std::string& root, const Accepted& a, u64 now, std::function<void(const std::string& file)> then);
// What is wrong with the entries of every project something was checked in, in Problems.
void accepted_tell(PanelHost& panels);

}  // namespace blit
