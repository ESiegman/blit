#pragma once
// Vivado's messages explained (a table of the common ones, by their IDs:
// [Synth 8-327], [DRC NSTD-1], [Place 30-574], [Timing 38-282]) and a
// project's rules for the ones it hides (.blit/messages.txt): an ID, or an
// ID and words its message has, a line each.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct VivadoMessage {
    const char* id;    // "Synth 8-327"
    const char* says;  // what Vivado's message says, in short
    const char* why;   // what it means, plainly, and what to do about it
};
// The table, in the order of its IDs' tools.
const std::vector<VivadoMessage>& vivado_messages();
// The scripts' own (blit.vivado.explain), in place of those given last time:
// each added, or one of the table's said another way.
struct VivadoOwn {
    std::string id, says, why;
};
void vivado_messages_own(const std::vector<VivadoOwn>& own);
// The one with this ID (as a problem's code has it: "Synth 8-327"), or null.
const VivadoMessage* vivado_message(std::string_view id);
// Whether a problem's code is an ID as Vivado writes them, a tool and a
// number ("Synth 8-327", "DRC NSTD-1"): not GCC's -Wunused or Verilator's WIDTH.
bool vivado_id(std::string_view code);

// A project's rules for hiding messages: each an ID, and words its message
// must have ("" for any), as the file has them (`Synth 8-7080`, `Synth
// 8-3331: u_debug`; # starts a comment).
struct MessageRule {
    std::string id, words;
};
std::vector<MessageRule> message_rules(std::string_view text);
bool message_hidden(const std::vector<MessageRule>& rules, std::string_view id, std::string_view message);
// The rules as Vivado's own: set_msg_config -suppress, a line each (a rule
// with words as -string).
std::string message_rules_tcl(const std::vector<MessageRule>& rules);

}  // namespace blit
