// PlantUML's activity diagrams (plantuml.hpp) as flowcharts: what is done in
// turn, its choices, loops and forks followed to the edges they stand for;
// swimlanes and partitions as subgraphs.
#include <algorithm>
#include <initializer_list>
#include <utility>

#include "plantuml.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A part of a control line in brackets, and the word before it: "(sunny?)
// is (yes) then" as {"", "sunny?"}, {"is", "yes"}.
struct Bracket {
    std::string word, text;
};
// (false: a bracket is still open)
bool brackets(std::string_view s, std::vector<Bracket>* out) {
    std::string word;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '(') {
            word += s[i];
            continue;
        }
        int depth = 0;
        size_t j = i;
        for (; j < s.size(); ++j) {
            depth += s[j] == '(' ? 1 : s[j] == ')' ? -1 : 0;
            if (depth == 0) break;
        }
        if (j >= s.size()) return false;
        out->push_back({str_lower(say_trim(word)), puml_text(say_trim(s.substr(i + 1, j - i - 1)))});
        word.clear(), i = j;
    }
    return true;
}

class Activity {
public:
    explicit Activity(PumlSource& p) : p_(p), out_(*p.out) {}
    bool read(std::string* why, u32* at);

private:
    // Where the flow has got to: the ends that lead to what comes next.
    struct Tail {
        int node = 0;
        std::string label, css;
        char line = '-';
    };
    using Tails = std::vector<Tail>;
    enum FrameKind : u8 { kIf, kSwitch, kWhile, kRepeat, kFork, kSplit, kGroup };
    struct Frame {
        FrameKind kind = kIf;
        u32 line = 0;
        int node = -1;        // the choice, the loop's question or the fork's bar (a repeat: its first node)
        Tails ends{};         // the branches done with
        Tails before{};       // (a split: where it began)
        bool rest = false;    // an else was said
        int group = -1;       // (a partition: the one round it)
        int back = -1;        // (a repeat's backward step)
    };

    int group_now() const { return group_ >= 0 ? group_ : lane_; }
    int put(const std::string& label, const char* shape, u32 line) {
        const int n = flow_.node("\x01" + std::to_string(flow_.nodes.size()), line);
        SayFlow::Node& nd = flow_.nodes[static_cast<size_t>(n)];
        nd.label = label, nd.shape = shape, nd.group = group_now();
        for (Frame& f : frames_)
            if (std::string_view(shape) != "note" && f.kind == kRepeat && f.node < 0) f.node = n;
        return n;
    }
    void link(const Tail& t, int to, u32 line, bool back = false) {
        SayFlow::Edge e;
        e.from = t.node, e.to = to, e.label = t.label, e.css = t.css, e.line = t.line, e.at = line;
        // (a way back is laid out from what it goes back to)
        if (back) e.up = true;
        flow_.edge(std::move(e));
    }
    void lead(int to, u32 line) {
        for (const Tail& t : tails_) link(t, to, line);
        tails_ = {{to, {}, {}, '-'}};
        last_ = to;
    }
    Frame* innermost(std::initializer_list<FrameKind> kinds) {
        for (size_t k = frames_.size(); k-- > 0;)
            if (std::ranges::find(kinds, frames_[k].kind) != kinds.end()) return &frames_[k];
        return nullptr;
    }
    static void more(Tails* to, const Tails& from) { to->insert(to->end(), from.begin(), from.end()); }
    static Tail at(int node, std::string label = {}) { return {node, std::move(label), {}, '-'}; }
    bool line(size_t* k, std::string* why);
    bool action(std::string_view s, size_t* k, const std::string& css, std::string* why);

    PumlSource& p_;
    SaySource& out_;
    SayFlow flow_;
    Tails tails_;
    std::vector<Frame> frames_;
    int group_ = -1, lane_ = -1, last_ = -1;
};

// ":what is done;", on one line or more; another mark at its end, another shape.
bool Activity::action(std::string_view s, size_t* k, const std::string& css, std::string* why) {
    const u32 no = p_.lines[*k].no;
    std::string text(s.substr(1));
    auto ends = [&] {
        const std::string_view t = say_trim(text);
        if (t.ends_with(">>") && t.find("<<") != std::string_view::npos) return true;
        return !t.empty() && std::string_view(";|<>/\\]}").find(t.back()) != std::string_view::npos;
    };
    while (!ends() && *k + 1 < p_.lines.size()) text += "\n" + std::string(say_trim(p_.lines[++*k].text));
    if (!ends()) return *why = "a ; is wanted at the action's end", false;
    text = std::string(say_trim(text));
    std::string shape;
    if (text.ends_with(">>")) {  // :text; <<procedure>>
        const size_t st = text.rfind("<<");
        shape = str_lower(say_trim(std::string_view(text).substr(st + 2, text.size() - st - 4)));
        text = std::string(say_trim(std::string_view(text).substr(0, st)));
        if (text.empty()) return *why = "a ; is wanted at the action's end", false;
    }
    const char mark = text.back();
    if (std::string_view(";|<>/\\]}").find(mark) != std::string_view::npos) text.pop_back();
    const char* as = mark == '|' || shape == "procedure" || shape == "task" ? "fr-rect"
                     : mark == '<' || shape == "input"                        ? "lean-l"
                     : mark == '>' || shape == "output"                       ? "odd"
                     : mark == '/' || shape == "load"                         ? "lean-r"
                     : mark == '\\' || shape == "save"                        ? "lean-l"
                     : mark == ']' || shape == "continuous"                   ? "document"
                     : mark == '}'                                            ? "rect"
                                                                              : "rounded";
    const int n = put(puml_text(say_trim(text)), as, no);
    flow_.nodes[static_cast<size_t>(n)].css = css;
    lead(n, no);
    return true;
}

bool Activity::line(size_t* k, std::string* why) {
    const u32 no = p_.lines[*k].no;
    std::string joined(say_trim(p_.lines[*k].text));
    auto fail = [&](const std::string& w) { return *why = w, false; };
    // "#red:action;", "#red:if (...)": its colour first.
    std::string css;
    if (joined.starts_with('#'))
        if (const size_t c = joined.find(':'); c != std::string::npos) {
            css = puml_colours(std::string_view(joined).substr(0, c));
            joined.erase(0, c);
            const std::string_view after = say_trim(std::string_view(joined).substr(1));
            if (after.starts_with('(') || after.starts_with("if ") || after.starts_with("while ") || after.starts_with("repeat")) joined = std::string(after);
        }
    if (joined.starts_with(':')) return action(joined, k, css, why);

    std::string word;
    say_word(joined, &word);
    std::vector<Bracket> in;
    auto read_in = [&] {
        for (int most = 0; most < 40; ++most) {
            in.clear();
            if (brackets(joined, &in)) return true;
            if (*k + 1 >= p_.lines.size()) return false;
            joined += "\n" + std::string(say_trim(p_.lines[++*k].text));
        }
        return false;
    };
    const std::string low = str_lower(joined);
    std::string_view s = joined, rest = say_word(s, &word);
    auto is = [&](std::initializer_list<const char*> names) {
        for (const char* n : names)
            if (low == n || (low.starts_with(n) && std::string_view(" (;{").find(low[std::string_view(n).size()]) != std::string_view::npos)) return true;
        return false;
    };
    auto choice = [&](const std::string& label, u32 at_line) {
        const int n = put(label, "diamond", at_line);
        flow_.nodes[static_cast<size_t>(n)].css = css;
        lead(n, at_line);
        return n;
    };
    // What is said for one word of a control line ("then", "is", "not"), else empty.
    auto said = [&](std::initializer_list<const char*> words) {
        for (const char* w : words)
            for (size_t i = 0; i < in.size(); ++i)
                if (in[i].word == w || (in[i].word.size() > 2 && in[i].word.ends_with(std::string(" ") + w))) return in[i].text;
        return std::string();
    };

    if (low == "start") {
        lead(put({}, "start", no), no);
        return true;
    }
    if (low == "stop" || low == "end") {
        lead(put({}, "stop", no), no);
        tails_.clear();
        return true;
    }
    if (low == "kill" || low == "detach") return tails_.clear(), true;
    if (low == "break") {
        Frame* f = innermost({kRepeat, kWhile, kSwitch});
        if (!f) return fail("a break outside a loop");
        more(&f->ends, tails_);
        tails_.clear();
        return true;
    }

    if (is({"if"})) {
        if (!read_in()) return fail("a ) is wanted in the question");
        if (in.empty()) return fail("a question is wanted: if (what?) then (yes)");
        Frame f{.kind = kIf, .line = no};
        f.node = choice(in[0].text, no);
        std::string label = said({"then"});
        if (label.empty()) label = said({"is", "equals"});
        tails_ = {at(f.node, label)};
        frames_.push_back(std::move(f));
        return true;
    }
    const bool elseif = low.find("elseif") != std::string::npos || low.starts_with("else if");
    if (elseif && (low.starts_with("else") || low.starts_with('('))) {
        if (frames_.empty() || frames_.back().kind != kIf) return fail("an elseif with no if");
        if (!read_in()) return fail("a ) is wanted in the question");
        const std::string no_word = low.starts_with('(') ? in[0].text : std::string();
        if (low.starts_with('(')) in.erase(in.begin());
        if (in.empty()) return fail("a question is wanted: elseif (what?) then (yes)");
        Frame f = std::move(frames_.back());
        frames_.pop_back();
        more(&f.ends, tails_);
        tails_ = {at(f.node, no_word)};
        f.node = choice(in[0].text, no);
        std::string label = said({"then"});
        if (label.empty()) label = said({"is", "equals"});
        tails_ = {at(f.node, label)};
        frames_.push_back(std::move(f));
        return true;
    }
    if (is({"else"})) {
        if (frames_.empty() || frames_.back().kind != kIf) return fail("an else with no if");
        if (!read_in()) return fail("a ) is wanted");
        Frame& f = frames_.back();
        more(&f.ends, tails_);
        f.rest = true;
        tails_ = {at(f.node, in.empty() ? std::string() : in[0].text)};
        return true;
    }
    if (is({"endif", "end if"})) {
        if (frames_.empty() || frames_.back().kind != kIf) return fail("an endif with no if");
        Frame& f = frames_.back();
        more(&f.ends, tails_);
        if (!f.rest) f.ends.push_back(at(f.node));
        tails_ = std::move(f.ends);
        frames_.pop_back();
        return true;
    }

    if (is({"switch"})) {
        if (!read_in() || in.empty()) return fail("a question is wanted: switch (what?)");
        Frame f{.kind = kSwitch, .line = no};
        f.node = choice(in[0].text, no);
        tails_.clear();
        frames_.push_back(std::move(f));
        return true;
    }
    if (is({"case"})) {
        if (frames_.empty() || frames_.back().kind != kSwitch) return fail("a case with no switch");
        if (!read_in()) return fail("a ) is wanted");
        Frame& f = frames_.back();
        more(&f.ends, tails_);
        tails_ = {at(f.node, in.empty() ? std::string() : in[0].text)};
        return true;
    }
    if (is({"endswitch", "end switch"})) {
        if (frames_.empty() || frames_.back().kind != kSwitch) return fail("an endswitch with no switch");
        more(&frames_.back().ends, tails_);
        tails_ = std::move(frames_.back().ends);
        frames_.pop_back();
        return true;
    }

    if (is({"while"})) {
        if (!read_in() || in.empty()) return fail("a question is wanted: while (what?)");
        Frame f{.kind = kWhile, .line = no};
        f.node = choice(in[0].text, no);
        tails_ = {at(f.node, said({"is", "equals"}))};
        frames_.push_back(std::move(f));
        return true;
    }
    if (is({"endwhile", "end while"})) {
        if (frames_.empty() || frames_.back().kind != kWhile) return fail("an endwhile with no while");
        if (!read_in()) return fail("a ) is wanted");
        Frame f = std::move(frames_.back());
        frames_.pop_back();
        for (const Tail& t : tails_)
            if (t.node != f.node) link(t, f.node, no, true);
        tails_ = std::move(f.ends);
        tails_.insert(tails_.begin(), at(f.node, in.empty() ? std::string() : in[0].text));
        last_ = f.node;
        return true;
    }
    if (is({"repeat while", "repeatwhile"})) {
        if (frames_.empty() || frames_.back().kind != kRepeat) return fail("a repeat while with no repeat");
        if (!read_in()) return fail("a ) is wanted in the question");
        Frame f = std::move(frames_.back());
        frames_.pop_back();
        const int n = choice(in.empty() ? std::string() : in[0].text, no);
        const std::string yes = said({"is", "equals"}), nay = said({"not"});
        const int to = f.node < 0 ? n : f.node;
        if (f.back >= 0) {
            link(at(n, yes), f.back, no);
            link(at(f.back), to, no, true);
        } else if (to != n) {
            link(at(n, yes), to, no, true);
        }
        tails_ = std::move(f.ends);
        tails_.insert(tails_.begin(), at(n, nay));
        return true;
    }
    if (is({"repeat"})) {
        Frame f{.kind = kRepeat, .line = no};
        frames_.push_back(std::move(f));
        if (const size_t c = joined.find(':'); c != std::string::npos) return action(std::string_view(joined).substr(c), k, css, why);  // repeat :action;
        return true;
    }
    if (is({"backward"}) || low.starts_with("backward:")) {
        Frame* f = innermost({kRepeat, kWhile});
        const size_t c = joined.find(':');
        if (!f || c == std::string::npos) return fail("backward :what is done; is wanted in a loop");
        // (made with nothing before it: the loop's end leads to it)
        const Tails keep = std::exchange(tails_, {});
        const int before = last_;
        const size_t frame = static_cast<size_t>(f - frames_.data());
        if (!action(std::string_view(joined).substr(c), k, css, why)) return false;
        const int step = last_;
        if (frames_[frame].kind == kWhile) {
            tails_ = keep;
            lead(step, no);
        } else {
            tails_ = keep, last_ = before;
            frames_[frame].back = step;
        }
        return true;
    }

    if (is({"fork again", "forkagain"}) || is({"split again", "splitagain"})) {
        if (frames_.empty() || (frames_.back().kind != kFork && frames_.back().kind != kSplit)) return fail("\"" + word + " again\" with no " + word);
        Frame& f = frames_.back();
        more(&f.ends, tails_);
        tails_ = f.kind == kFork ? Tails{at(f.node)} : f.before;
        return true;
    }
    if (is({"end fork", "endfork", "fork end", "end merge", "endmerge", "end split", "endsplit"})) {
        if (frames_.empty() || (frames_.back().kind != kFork && frames_.back().kind != kSplit)) return fail("this ends no fork");
        Frame f = std::move(frames_.back());
        frames_.pop_back();
        more(&f.ends, tails_);
        tails_ = std::move(f.ends);
        if (f.kind == kSplit) return true;
        const bool merge = low.find("merge") != std::string::npos;
        const size_t b = joined.find('{');
        if (!tails_.empty()) lead(put({}, merge ? "diamond" : "fork", no), no);
        if (b != std::string::npos && joined.ends_with('}')) tails_ = {at(last_, puml_text(joined.substr(b + 1, joined.size() - b - 2)))};
        return true;
    }
    if (low == "fork") {
        Frame f{.kind = kFork, .line = no};
        f.node = put({}, "fork", no);
        lead(f.node, no);
        frames_.push_back(std::move(f));
        return true;
    }
    if (low == "split") {
        Frame f{.kind = kSplit, .line = no};
        f.before = tails_;
        frames_.push_back(std::move(f));
        return true;
    }

    if (low == "end group" || low == "endgroup" || low == "end partition" || low == "}") {
        if (frames_.empty() || frames_.back().kind != kGroup) return fail("this ends no partition");
        group_ = frames_.back().group;
        frames_.pop_back();
        return true;
    }
    if (word == "partition" || word == "package" || word == "rectangle" || word == "card" || word == "group") {
        std::string_view head = rest;
        if (head.ends_with('{')) head = say_trim(head.substr(0, head.size() - 1));
        std::string fill;
        if (head.starts_with('#')) {
            const size_t e = std::min(head.find(' '), head.size());
            fill = puml_colours(head.substr(0, e)), head = say_trim(head.substr(e));
        }
        if (head.starts_with('"'))
            if (const size_t e = head.find('"', 1); e != std::string_view::npos) {
                const std::string_view after = say_trim(head.substr(e + 1));
                if (after.starts_with('#')) fill = puml_colours(after);
                head = head.substr(1, e - 1);
            }
        Frame f{.kind = kGroup, .line = no};
        f.group = group_;
        group_ = flow_.group("\x01partition " + std::to_string(no), puml_text(head), group_now(), no);
        flow_.groups[static_cast<size_t>(group_)].css = fill;
        frames_.push_back(std::move(f));
        return true;
    }
    if (s.starts_with('|')) {  // |#red|a lane|, |short| its title
        std::string_view t = s.substr(1);
        std::string fill;
        size_t e = t.find('|');
        if (e == std::string_view::npos) return fail("a | is wanted after the lane's name");
        if (t.starts_with('#') || t.starts_with("[#")) {
            fill = puml_colours(t.starts_with('[') ? t.substr(1, std::min(t.find(']'), e) - 1) : t.substr(0, e));
            if (t.starts_with('[')) {
                t = t.substr(std::min(t.find(']') + 1, t.size()));
            } else {
                t = t.substr(e + 1);
            }
            e = t.find('|');
            if (e == std::string_view::npos) return fail("a | is wanted after the lane's name");
        }
        const std::string name(say_trim(t.substr(0, e))), title(say_trim(t.substr(e + 1)));
        lane_ = flow_.find_group("\x01lane " + name);
        if (lane_ < 0) lane_ = flow_.group("\x01lane " + name, puml_text(title.empty() ? name : title), -1, no);
        else if (!title.empty()) flow_.groups[static_cast<size_t>(lane_)].label = puml_text(title);
        if (!fill.empty()) flow_.groups[static_cast<size_t>(lane_)].css = fill;
        return true;
    }
    if (s.starts_with('-')) {  // -[#red,dashed]-> what it says;
        PumlArrow a;
        if (!puml_arrow(s, &a) || a.from != 0) return fail("an arrow is wanted: -> what it says;");
        std::string text(say_trim(s.substr(a.to)));
        while (!text.empty() && !text.ends_with(';') && *k + 1 < p_.lines.size()) {
            const std::string_view next = say_trim(p_.lines[*k + 1].text);
            if (next.starts_with(':') || next.starts_with('-') || next.starts_with('|') || next.find(';') == std::string_view::npos) break;
            text += "\n" + std::string(next), ++*k;
        }
        if (text.ends_with(';')) text.pop_back();
        char style = '-';
        const std::string line_css = puml_line_css(a.style, &style);
        for (Tail& t : tails_) {
            if (!text.empty()) t.label = t.label.empty() ? puml_text(text) : t.label + "\n" + puml_text(text);
            t.css = line_css, t.line = style;
        }
        return true;
    }
    if (s.starts_with('(') && s.ends_with(')') && s.size() > 2) {  // (A): a connector
        const int n = put(puml_text(s.substr(1, s.size() - 2)), "circle", no);
        flow_.nodes[static_cast<size_t>(n)].css = css;
        lead(n, no);
        return true;
    }
    if (word == "note" || (word == "floating" && say_starts(rest, "note"))) {
        const size_t colon = puml_colon(s);
        const std::string text = colon == std::string_view::npos ? puml_block(p_.lines, k, "end note") : std::string(say_trim(s.substr(colon + 1)));
        const int beside = last_, n = put(puml_text(text), "note", no);
        SayFlow::Node& nd = flow_.nodes[static_cast<size_t>(n)];
        nd.beside = beside, nd.left = low.substr(0, colon).find(" left") != std::string::npos;
        if (beside >= 0) nd.group = flow_.nodes[static_cast<size_t>(beside)].group;
        return true;
    }
    if (word == "goto" || word == "label") return out_.left_out(no, "label and goto are not followed"), true;
    if (s.starts_with("(*)") || s.starts_with('"') || s.starts_with("===")) return fail("PlantUML's old activity diagrams, (*) --> \"what is done\", are not drawn (write start, :what is done; and stop)");
    return fail("an action, or a word of an activity diagram's, is wanted at \"" + joined.substr(0, 24) + "\"");
}

bool Activity::read(std::string* why, u32* at) {
    for (size_t k = 0; k < p_.lines.size(); ++k) {
        const u32 no = p_.lines[k].no;
        if (!line(&k, why)) return *at = no, false;
    }
    if (!frames_.empty()) {
        static constexpr const char* kEnds[] = {"endif", "endswitch", "endwhile", "repeat while", "end fork", "end split", "}"};
        return *why = std::string("a \"") + kEnds[frames_.back().kind] + "\" is wanted for this", *at = frames_.back().line, false;
    }
    if (flow_.nodes.empty()) return *why = "nothing in it", *at = 0, false;
    flow_.write(&out_);
    return true;
}

}  // namespace

bool puml_activity(PumlSource& p, std::string* why, u32* at) { return Activity(p).read(why, at); }

}  // namespace blit
