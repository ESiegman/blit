// Vivado's messages in the app (vivadomsgs.hpp): the one picked in the
// Problems tab (or at the cursor's line) explained in a tab of its own,
// with the table of them all; and those the project hides (accepted.hpp's
// messages, each with its reason), which the build's problems are read
// through, the run's heading counting what they hid, written for Vivado
// itself as set_msg_config when asked.
#include <algorithm>
#include <memory>
#include <set>

#include "accepted.hpp"
#include "appaccepted.hpp"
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

AcceptedFinding said(const std::string& id, const std::string& message) { return {Accepted::kMessage, id, {}, message, 0}; }
std::string tool_of(const std::string& id) { return id.substr(0, id.find(' ')); }  // ("Synth")

}  // namespace

// What the runs of Vivado said, hidden or not: held against the entries
// once a run has ended.
struct FpgaMsgFeature::Said {
    std::string root;
    std::vector<AcceptedFinding> found;
    std::set<std::string> tools;  // the parts of Vivado that said anything
    bool over = false, well = false;
};

// The build's problems as the project's accepted findings leave them: those
// hidden taken out, and counted.
u32 FpgaMsgFeature::hide(std::vector<BuildProblem>* found) {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root) || std::ranges::none_of(*found, [](const BuildProblem& p) { return vivado_id(p.code); })) return 0;
    if (!said_ || said_->over || said_->root != *root) hear(*root);
    const AcceptedStore accepted = accepted_load(*root);
    const size_t had = found->size();
    std::erase_if(*found, [&](const BuildProblem& p) {
        if (!vivado_id(p.code)) return false;
        said_->found.push_back(said(p.code, p.message));
        said_->tools.insert(tool_of(p.code));
        return accepted.find(said_->found.back()) != nullptr;
    });
    return static_cast<u32>(had - found->size());
}

// A run begun: what it says from here on is its own.
void FpgaMsgFeature::hear(const std::string& root) {
    said_ = std::make_shared<Said>();
    said_->root = root;
    AcceptedLook look;
    look.root = root;
    look.use = [s = said_](const Accepted& a) -> AcceptedUse {
        if (a.kind != Accepted::kMessage) return {};
        const i64 n = std::ranges::count_if(s->found, [&](const AcceptedFinding& f) { return accepted_matches(a, f); });
        if (n) return {n, {}};
        // (Nothing is known of a part of Vivado that did not run, of a run that
        // failed on its way, or of what Vivado is told itself not to write.)
        if (!s->over || !s->well || !s->tools.contains(tool_of(a.what)) || fs_kind(s->root + "/.blit/msg_config.tcl") == 1) return {};
        return {0, "the last run of Vivado said no " + a.what + (a.words.empty() ? "" : " with \"" + a.words + "\"")};
    };
    look.over = [this, s = said_](bool well) {
        s->over = true, s->well = well;
        accepted_tell(panels_);
    };
    accepted_looks().put("Vivado", std::move(look));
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

// "Hide the picked Vivado message in the project": an entry of the accepted
// findings for its ID, with the reason asked for.
void FpgaMsgFeature::hide_picked() {
    const BuildProblem* p = problem_here(true);
    if (!p) return status_.notify("No Vivado message picked: pick one in the Problems tab", 1);
    const std::string* open = workspace_.open_folder();
    if (!open || is_remote(*open)) return status_.notify("Hiding messages needs a working folder on this machine", 1);
    const std::string root = *open;
    Accepted a;
    a.kind = Accepted::kMessage, a.what = p->code;
    const AcceptedStore accepted = accepted_load(root);
    if (std::ranges::any_of(accepted.list, [&](const Accepted& x) { return x.kind == a.kind && x.what == a.what && x.words.empty() && !accepted_ended(x, accepted.today); }))
        return status_.notify(a.what + " is hidden already, from the next run on");
    const u64 now = said_ ? static_cast<u64>(std::ranges::count_if(said_->found, [&](const AcceptedFinding& f) { return accepted_matches(a, f); })) : 0;
    accepted_ask(status_, "Why is " + a.what + " hidden?", [this, root, a, now](const std::string& reason, const std::string& until) mutable {
        a.reason = reason, a.until = until;
        accepted_keep(status_, root, a, now, [this, a](const std::string& file) {
            session_.reload_changed();
            accepted_tell(panels_);
            status_.notify("Hidden from the next run on: " + a.what + " (" + file + ")");
        });
    });
}

// "Write the hidden messages for Vivado": the entries as set_msg_config, in
// .blit/msg_config.tcl (for the build's script to source), and sent to the
// Tcl console's Vivado where one runs. (Not one person's own: the file is
// the project's.)
void FpgaMsgFeature::rules_tcl() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Needs a working folder on this machine", 1);
    const AcceptedStore accepted = accepted_load(*root);
    std::vector<MessageRule> rules;
    for (const Accepted& a : accepted.list)
        if (a.kind == Accepted::kMessage && !a.mine && !accepted_ended(a, accepted.today)) rules.push_back({a.what, a.words});
    if (rules.empty()) return status_.notify("The project hides no messages (.blit/accepted.txt)", 1);
    std::string err;
    const std::string tcl = message_rules_tcl(rules), out = *root + "/.blit/msg_config.tcl";
    if (const auto wrote = writes_.write_files("the message rules for Vivado", {FileWrite::generated(out, tcl)}, &err); wrote == WriteAccess::kLeft || wrote == WriteAccess::kFailed)
        return err.empty() ? void() : status_.notify("Could not write " + out + ": " + err, 1);
    if (hdl_tools_.tcl_vivado_running()) hdl_tools_.tcl_send(tcl, [](const TclEvent&) {});
    status_.notify("Written: .blit/msg_config.tcl (source it at the start of build.tcl)" + std::string(hdl_tools_.tcl_vivado_running() ? ", and sent to the Tcl console's Vivado" : ""));
}

}  // namespace blit
