// Vivado's messages in the app (vivadomsgs.hpp): the one picked in the
// Problems tab (or at the cursor's line) explained in a tab of its own,
// with the table of them all; and the project's rules for those it hides
// (.blit/messages.txt in the working folder), which the build's problems
// are read through, the run's heading counting what they hid, written for
// Vivado itself as set_msg_config when asked.
#include <algorithm>

#include "appfpgamsg.hpp"
#include "buildscan.hpp"
#include "builds.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "lintwaive.hpp"
#include "remote.hpp"
#include "tclsession.hpp"
#include "vivadomsgs.hpp"

namespace blit {

namespace {

std::string rules_path(const std::string& root) { return root + "/.blit/messages.txt"; }

}  // namespace

// The build's problems as the project's rules leave them: those hidden
// taken out, and counted.
u32 FpgaMsgFeature::hide(std::vector<BuildProblem>* found) {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return 0;
    std::string text;
    if (!fs_read(rules_path(*root), &text, 1 << 20)) return 0;
    const std::vector<MessageRule> rules = message_rules(text);
    if (rules.empty()) return 0;
    const size_t had = found->size();
    std::erase_if(*found, [&](const BuildProblem& p) { return message_hidden(rules, p.code, p.message); });
    return static_cast<u32>(had - found->size());
}

// The problem picked in the Problems tab, else the build's first at the
// cursor's line in the file in front: its code. Of Vivado's alone, where
// `vivado` (another tool's is not in AMD's documentation, and no rule of
// Vivado's hides it), else of Verilator's, and a clock-domain problem (told
// how it is waived). Null for none.
const BuildProblem* FpgaMsgFeature::problem_here(bool vivado) {
    const auto taken = [&](const BuildProblem& p) { return !p.code.empty() && (vivado ? vivado_id(p.code) : p.code == "cdc" || lint_waivable(p.path, p.code)); };
    const std::vector<BuildProblem>& bp = build_.build_problems();
    const size_t i = panels_.panel_problem();
    if (i < bp.size() && !bp[i].code.empty()) return taken(bp[i]) ? &bp[i] : nullptr;
    if (!docs_.front_doc()) return nullptr;
    const std::string path = full_path(docs_.front_doc()->ed.path);
    const u32 line = static_cast<u32>(docs_.front_cursor_line()) + 1;
    for (const BuildProblem& p : bp)
        if (p.path == path && p.line == line && taken(p)) return &p;
    return nullptr;
}

// "Explain the Vivado message": the picked problem's ID, what it says and
// what it means; then every message the table has (all: those alone).
void FpgaMsgFeature::explain(bool all) {
    const BuildProblem* p = all ? nullptr : problem_here(true);
    if (!all && !p) return status_.notify("No Vivado message picked: pick one in the Problems tab, or put the cursor on its line", 1);
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](const std::string& s, u8 ink) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(ink);
        text += s;
    };
    auto wrap = [](const std::string& s) {  // (at 80 columns, on spaces)
        std::string out, line;
        size_t at = 0;
        while (at < s.size()) {
            size_t sp = s.find(' ', at);
            if (sp == std::string::npos) sp = s.size();
            const std::string w = s.substr(at, sp - at);
            if (!line.empty() && line.size() + 1 + w.size() > 80) out += line + "\n", line.clear();
            line += (line.empty() ? "" : " ") + w;
            at = sp + 1;
        }
        return out + line;
    };
    if (p) {
        const VivadoMessage* m = vivado_message(p->code);
        add("[" + p->code + "] " + p->message + "\n\n", 3);
        if (m) add(wrap(m->why) + "\n\n", 0);
        else add("This message is not among those blit explains: AMD's documentation and support site have it by its ID.\n\n", 4);
        add("\"Hide the picked Vivado message in the project\" hides it from the next run on.\n\n", 4);
    }
    add(p ? "Vivado's messages blit explains\n\n" : "Vivado's messages explained\n\n", 3);
    for (const VivadoMessage& m : vivado_messages()) {
        add(std::string("[") + m.id + "] " + m.says + "\n", 1);
        add(wrap(m.why) + "\n\n", 0);
    }
    Doc* d = panels_.view_open(&msg_tab_, "Vivado's messages");
    d->title = p ? "[" + p->code + "]" : std::string("Vivado's messages");
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
}

// "Hide the picked Vivado message in the project": its ID added to the
// project's rules (made, if there are none).
void FpgaMsgFeature::hide_picked() {
    const BuildProblem* p = problem_here(true);
    if (!p) return status_.notify("No Vivado message picked: pick one in the Problems tab", 1);
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Hiding messages needs a working folder on this machine", 1);
    const std::string path = rules_path(*root), code = p->code;
    std::string text, err;
    fs_read(path, &text, 1 << 20);
    if (std::ranges::any_of(message_rules(text), [&](const MessageRule& r) { return r.id == code && r.words.empty(); })) return status_.notify(code + " is hidden already");
    if (text.empty()) text = "# Messages hidden from this project's builds' problems: an ID a line, or an ID: words its message has.\n";
    if (!text.ends_with('\n')) text += '\n';
    text += code + "\n";
    if (!fs_mkdirs(*root + "/.blit", &err) || !fs_write(path, text, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    status_.notify("Hidden from the next run on: " + code + " (.blit/messages.txt)");
}

// "Write the hidden messages for Vivado": the rules as set_msg_config, in
// .blit/msg_config.tcl (for the build's script to source), and sent to the
// Tcl console's Vivado where one runs.
void FpgaMsgFeature::rules_tcl() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Needs a working folder on this machine", 1);
    std::string text, err;
    fs_read(rules_path(*root), &text, 1 << 20);
    const std::vector<MessageRule> rules = message_rules(text);
    if (rules.empty()) return status_.notify("The project hides no messages (.blit/messages.txt)", 1);
    const std::string tcl = message_rules_tcl(rules), out = *root + "/.blit/msg_config.tcl";
    if (!fs_mkdirs(*root + "/.blit", &err) || !fs_write(out, tcl, &err)) return status_.notify("Could not write " + out + ": " + err, 1);
    if (hdl_tools_.tcl_vivado_running()) hdl_tools_.tcl_send(tcl, [](const TclEvent&) {});
    status_.notify("Written: .blit/msg_config.tcl (source it at the start of build.tcl)" + std::string(hdl_tools_.tcl_vivado_running() ? ", and sent to the Tcl console's Vivado" : ""));
}

}  // namespace blit
