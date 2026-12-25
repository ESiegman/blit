// The Debug tab's messages and a kernel's, each made the other's
// (celldebug.hpp).
#include "celldebug.hpp"

#include <algorithm>
#include <set>
#include <utility>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string response(i64 seq, std::string_view command, bool ok, std::string_view body, std::string_view why = {}) {
    return "{\"type\":\"response\",\"seq\":0,\"request_seq\":" + std::to_string(seq) + ",\"command\":" + json::quoted(command) + ",\"success\":" + (ok ? "true" : "false") +
           ",\"message\":" + json::quoted(why) + ",\"body\":" + std::string(body) + "}";
}

std::string request(i64 seq, std::string_view command, std::string_view arguments) {
    return "{\"type\":\"request\",\"seq\":" + std::to_string(seq) + ",\"command\":" + json::quoted(command) + ",\"arguments\":" + std::string(arguments) + "}";
}

std::string unverified(i64 line, std::string_view why) {
    return "{\"verified\":false,\"line\":" + std::to_string(line) + ",\"message\":" + json::quoted(why) + "}";
}

u64 lines_in(std::string_view code) { return static_cast<u64>(std::ranges::count(code, '\n')) + (code.empty() || code.back() == '\n' ? 0 : 1); }

// An object's text with some of its members in place of its own, or added.
std::string with(const json::Value& v, const std::vector<std::pair<std::string_view, std::string>>& members) {
    std::string out = "{";
    for (const json::Value m : v) {
        if (std::ranges::any_of(members, [&](const auto& x) { return x.first == m.key(); })) continue;
        if (out.size() > 1) out += ',';
        json::quote(out, m.key());
        out += ':';
        json::dump(out, m);
    }
    for (const auto& [key, text] : members) {
        if (out.size() > 1) out += ',';
        json::quote(out, key);
        out += ':' + text;
    }
    return out + "}";
}

}  // namespace

u64 cell_first_line(std::string_view code) {
    u64 line = 0;
    for (size_t at = 0; at < code.size(); ++line) {
        const size_t nl = std::min(code.find('\n', at), code.size());
        const std::string_view l = str_trim(code.substr(at, nl - at));
        if (!l.empty() && l[0] != '#' && l[0] != '%' && l[0] != '!') return line;
        at = nl + 1;
    }
    return 0;
}

u64 DebugCell::line_of(i64 there) const {
    if (lines.empty()) return line + static_cast<u64>(std::max<i64>(there, 0));
    return u64{lines[static_cast<size_t>(std::clamp<i64>(there - 1, 0, static_cast<i64>(lines.size()) - 1))]} + 1;
}

std::string CellDap::file_of(const std::string& code) const {
    const auto it = files_.find(code);
    return it == files_.end() ? std::string() : it->second;
}

std::vector<DebugCell> CellDap::look() {
    std::vector<DebugCell> now = cells_();
    // (Two with the same text have one file: a place in it is said of the one being debugged, else of the first.)
    std::set<std::string> taken;
    for (const bool ours : {true, false})
        for (const DebugCell& c : now)
            if (const std::string file = file_of(c.code); c.debugged == ours && !file.empty() && taken.insert(file).second) lines_[file] = c;
    return now;
}

void CellDap::name(const std::vector<DebugCell>& cells, Out* out) {
    for (const DebugCell& c : cells) {
        if (!files_.try_emplace(c.code).second) continue;
        naming_[++seq_] = c.code;
        out->kernel.push_back(request(seq_, "dumpCell", "{\"code\":" + json::quoted(c.code) + "}"));
    }
}

// ---------------------------------------------------------------- the tab's

void CellDap::asked(const json::Value& r, Out* out) {
    const std::string_view command = r["command"].str();
    const json::Value args = r["arguments"];
    std::string text;
    if (command == "initialize") {
        json::dump(text, r);
        if (!debugpy_.empty()) text = with(r, {{"arguments", with(args, {{"debugpy", json::quoted(debugpy_)}})}});
        out->kernel.push_back(std::move(text));
        return;
    }
    if (command == "setBreakpoints" && args["source"]["path"].str() == path_) {
        name(look(), out);  // (a cell written since)
        json::dump(text, r);
        held_.push_back(std::move(text));
        return set_held(out);
    }
    if (command == "configurationDone") {
        json::dump(text, r);
        held_.push_back(std::move(text));
        return set_held(out);
    }
    if (command == "gotoTargets" && args["source"]["path"].str() == path_) {
        const std::vector<DebugCell> cells = look();
        const std::vector<There> there = at_line(cells, args["line"].integer());
        if (there.empty()) return out->tab.push_back(response(r["seq"].integer(), command, false, "{}", "that line is in no cell of this kernel"));
        const auto& [file, line, cell] = there[0];
        targets_[r["seq"].integer()] = file;
        out->kernel.push_back(with(r, {{"arguments", with(args, {{"source", "{\"path\":" + json::quoted(file) + "}"}, {"line", std::to_string(line)}})}}));
        return;
    }
    json::dump(text, r);
    out->kernel.push_back(std::move(text));
}

std::vector<CellDap::There> CellDap::at_line(const std::vector<DebugCell>& cells, i64 line) const {
    std::vector<There> out;
    for (const bool ours : {true, false})
        for (const DebugCell& c : cells) {
            if (c.debugged != ours) continue;
            const std::string file = file_of(c.code);
            if (file.empty()) continue;
            const auto add = [&](i64 there) {
                if (std::ranges::none_of(out, [&](const There& t) { return t.file == file && t.line == there; })) out.push_back({file, there, &c});
            };
            const i64 there = line - static_cast<i64>(c.line);
            if (c.lines.empty() && there >= 1 && there <= static_cast<i64>(lines_in(c.code))) add(there);
            for (size_t k = 0; k < c.lines.size(); ++k)
                if (static_cast<i64>(c.lines[k]) + 1 == line) add(static_cast<i64>(k) + 1);
        }
    return out;
}

// What waited for the cells' files, sent once each is known.
void CellDap::set_held(Out* out) {
    if (!naming_.empty()) return;
    for (const std::string& text : std::exchange(held_, {})) {
        json::Doc doc;
        if (!doc.parse(text)) continue;
        if (doc.root()["command"].str() == "setBreakpoints") {
            set(doc.root(), out);
            continue;
        }
        if (set_in_.empty()) stop_at_first(out);
        out->kernel.push_back(text);
    }
}

// The cell stopped at its first line of code.
void CellDap::stop_at_first(Out* out) {
    for (const DebugCell& c : look()) {
        if (!c.debugged || file_of(c.code).empty()) continue;
        first_file_ = file_of(c.code), first_line_ = static_cast<i64>(cell_first_line(c.code)) + 1;
        return send_set(nullptr, first_file_, "{\"line\":" + std::to_string(first_line_) + "}", {}, out);
    }
}

// A file's breakpoints (their JSON, in a row), for what the tab asked or for none.
void CellDap::send_set(std::shared_ptr<Setting> of, const std::string& file, std::string_view breakpoints, std::vector<Asked> asked, Out* out) {
    const i64 seq = ++seq_;
    out->kernel.push_back(request(seq, "setBreakpoints", "{\"source\":{\"path\":" + json::quoted(file) + "},\"breakpoints\":[" + std::string(breakpoints) + "]}"));
    parts_[seq] = {std::move(of), std::move(asked)};
}

// The document's breakpoints, to the files of the cells they are in; and
// none, to a file that had some.
void CellDap::set(const json::Value& r, Out* out) {
    const std::vector<DebugCell> cells = look();
    auto of = std::make_shared<Setting>();
    of->seq = r["seq"].integer();
    struct File {
        std::string breakpoints;
        std::vector<Asked> asked;
    };
    std::map<std::string, File> to;
    for (const auto& [file, was] : set_in_) to[file];
    if (!first_file_.empty()) to[first_file_].breakpoints = "{\"line\":" + std::to_string(first_line_) + "}";
    set_in_.clear();
    for (const json::Value b : r["arguments"]["breakpoints"]) {
        const i64 line = b["line"].integer();
        const size_t at = of->answers.size();
        of->answers.push_back(unverified(line, "not in a cell that this kernel runs"));
        for (const There& t : at_line(cells, line)) {
            const std::string text = with(b, {{"line", std::to_string(t.line)}});
            File& f = to[t.file];
            f.asked.push_back({at, line, t.line, *t.cell});
            for (std::string* list : {&f.breakpoints, &set_in_[t.file]}) *list += (list->empty() ? "" : ",") + text;
        }
    }
    of->to_come = to.size();
    for (auto& [file, f] : to) send_set(of, file, f.breakpoints, std::move(f.asked), out);
    if (!of->to_come) answer(*of, out);
}

// ---------------------------------------------------------------- the kernel's

CellDap::Place CellDap::place(std::string_view file, i64 line) const {
    const auto it = lines_.find(file);
    if (it == lines_.end()) return {};
    return {it->second.line_of(line), true};
}

// `File "/tmp/.../ab12.py", line 3`, in a traceback the debugger gives, said of the document.
std::string CellDap::retold(std::string_view text) const {
    std::string out(text);
    for (const auto& [file, cell] : lines_) {
        for (size_t at = 0; (at = out.find(file, at)) != std::string::npos; at += path_.size()) {
            const std::string_view after = std::string_view(out).substr(at + file.size());
            constexpr std::string_view kLine = "\", line ";
            std::string line;
            size_t gone = 0;
            if (after.starts_with(kLine)) {
                const size_t digits = std::min(after.find_first_not_of("0123456789", kLine.size()), after.size());
                line = std::string(kLine) + std::to_string(cell.line_of(std::atoll(std::string(after.substr(kLine.size(), digits - kLine.size())).c_str())));
                gone = digits;
            }
            out.replace(at, file.size() + gone, path_ + line);
        }
    }
    return out;
}

// A value of the kernel's as the tab is to have it: each place in a cell's
// file, the document's.
void CellDap::rewrite(std::string& out, const json::Value& v) const {
    if (v.is_array()) {
        out += '[';
        bool first = true;
        for (const json::Value e : v) {
            if (!std::exchange(first, false)) out += ',';
            rewrite(out, e);
        }
        out += ']';
        return;
    }
    if (v.is_string()) return json::quote(out, retold(v.str()));
    if (!v.is_object()) return json::dump(out, v);
    const std::string_view file = v["source"]["path"].str();
    const bool ours = !file.empty() && place(file, 1).ours;
    out += '{';
    bool first = true;
    for (const json::Value m : v) {
        if (!std::exchange(first, false)) out += ',';
        json::quote(out, m.key());
        out += ':';
        if (ours && m.key() == "source") {
            out += "{\"name\":" + json::quoted(path_base(path_)) + ",\"path\":" + json::quoted(path_) + "}";
        } else if (ours && (m.key() == "line" || m.key() == "endLine") && m.is_number()) {
            out += std::to_string(place(file, m.integer()).line);
        } else {
            rewrite(out, m);
        }
    }
    out += '}';
}

void CellDap::take_set(const Part& part, const json::Value& m, Out* out) {
    if (!part.of) return;
    Setting& of = *part.of;
    const json::Value got = m["body"]["breakpoints"];
    // (A cell being stopped at its first line has that one before the others.)
    const size_t own = got.size() > part.asked.size() ? got.size() - part.asked.size() : 0;
    for (size_t k = 0; k < part.asked.size(); ++k) {
        const Asked& one = part.asked[k];
        const json::Value b = got.at(k + own);
        if (of.taken.contains(one.at)) continue;  // (a block's, that another cell has too)
        if (!m["success"].boolean() || !b.is_object()) {
            of.answers[one.at] = unverified(one.line, m["message"].str().empty() ? std::string_view("the kernel's debugger did not take it") : m["message"].str());
            continue;
        }
        const i64 line = b["line"].is_number() ? static_cast<i64>(one.cell.line_of(b["line"].integer())) : one.line;
        of.answers[one.at] = with(b, {{"line", std::to_string(line)}, {"source", "{\"path\":" + json::quoted(path_) + "}"}});
        if (b["verified"].boolean()) of.taken.insert(one.at);
    }
    if (!--of.to_come) answer(of, out);
}

void CellDap::answer(const Setting& of, Out* out) const {
    std::string all;
    for (const std::string& a : of.answers) all += (all.empty() ? "" : ",") + a;
    out->tab.push_back(response(of.seq, "setBreakpoints", true, "{\"breakpoints\":[" + all + "]}"));
}

// The names IPython keeps among a cell's (its history, `exit`), which are not the person's.
static bool ipythons_own(std::string_view name) {
    if (name == "In" || name == "Out" || name == "exit" || name == "quit" || name == "get_ipython") return true;
    if (!name.starts_with('_')) return false;
    name.remove_prefix(1);
    if (name.empty() || name == "_" || name == "__" || name == "i" || name == "ii" || name == "iii" || name == "ih" || name == "oh" || name == "dh") return true;  // (_i, _oh, ...)
    if (name.starts_with('i')) name.remove_prefix(1);  // (_i12, _12)
    return name.find_first_not_of("0123456789") == std::string_view::npos;
}

static bool ipythons(const json::Value& variables) {  // (whether these are a cell's own scope's, in IPython)
    int found = 0;
    for (const json::Value v : variables) found += v["name"].str() == "In" || v["name"].str() == "Out" || v["name"].str() == "_dh";
    return found == 3;
}

void CellDap::said(const json::Value& m, Out* out) {
    const std::string_view type = m["type"].str(), command = m["command"].str();
    const i64 to = m["request_seq"].integer();
    if (type == "response") {
        if (const auto it = naming_.find(to); it != naming_.end()) {
            const std::string file(m["body"]["sourcePath"].str());
            if (file.empty()) files_.erase(it->second);  // (asked again when it is next wanted)
            else files_[it->second] = file;
            naming_.erase(it);
            look();
            return set_held(out);
        }
        if (const auto it = parts_.find(to); it != parts_.end()) {
            const Part part = std::move(it->second);
            parts_.erase(it);
            return take_set(part, m, out);
        }
        if (to >= i64{1} << 30) return;
        if (command == "initialize" && m["success"].boolean()) name(look(), out);
        if (command == "configurationDone") configured_ = m["success"].boolean();
        if (command == "attach") attached_ = m["success"].boolean();
    }
    // (No cell runs before the session is ready: a stop or an end told until
    // then is of the session before, which this kernel had too.)
    if (const std::string_view of = m["event"].str(); type == "event" && !ready() && (of == "terminated" || of == "exited" || of == "stopped" || of == "continued")) return;
    std::string text;
    look();
    if (type == "event" && m["event"].str() == "stopped" && !first_file_.empty()) {
        // (There: that breakpoint is taken away again, or a loop would stop at it each time.)
        out->tab.push_back(with(m, {{"body", with(m["body"], {{"reason", "\"entry\""}, {"description", "\"the cell's first line\""}, {"hitBreakpointIds", "[]"}})}}));
        const std::string file = std::exchange(first_file_, {});
        const auto theirs = set_in_.find(file);  // (set since)
        send_set(nullptr, file, theirs == set_in_.end() ? std::string_view() : theirs->second, {}, out);
        return;
    }
    if (command == "stackTrace" && m["success"].boolean()) {
        // The frames as far as the outermost cell: what is outside it is the kernel running it.
        const json::Value frames = m["body"]["stackFrames"];
        size_t keep = 0, k = 0;
        for (const json::Value f : frames) {
            ++k;
            if (place(f["source"]["path"].str(), 1).ours) keep = k;
        }
        std::string list = "[";
        k = 0;
        for (const json::Value f : frames) {
            if (keep && k++ == keep) break;
            if (list.size() > 1) list += ',';
            rewrite(list, f);
        }
        const std::string body = keep ? with(m["body"], {{"stackFrames", list + "]"}, {"totalFrames", std::to_string(keep)}}) : with(m["body"], {{"stackFrames", list + "]"}});
        out->tab.push_back(with(m, {{"body", body}}));
        return;
    }
    if (const json::Value all = m["body"]["variables"]; command == "variables" && ipythons(all)) {
        std::string list = "[";
        for (const json::Value v : all)
            if (!ipythons_own(v["name"].str())) {
                if (list.size() > 1) list += ',';
                rewrite(list, v);
            }
        out->tab.push_back(with(m, {{"body", with(m["body"], {{"variables", list + "]"}})}}));
        return;
    }
    if (const auto it = targets_.find(to); type == "response" && it != targets_.end()) {
        std::string list = "[";
        for (const json::Value t : m["body"]["targets"]) list += (list.size() > 1 ? "," : "") + with(t, {{"line", std::to_string(place(it->second, t["line"].integer()).line)}});
        targets_.erase(it);
        out->tab.push_back(with(m, {{"body", "{\"targets\":" + list + "]}"}}));
        return;
    }
    rewrite(text, m);
    out->tab.push_back(std::move(text));
}

}  // namespace blit
