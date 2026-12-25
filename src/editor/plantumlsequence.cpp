// PlantUML's sequence and state diagrams, as Mermaid's (plantuml.hpp).
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

#include "plantuml.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// ---------------------------------------------------------------- sequence diagrams

class Sequence {
public:
    explicit Sequence(PumlSource& p) : p_(p), out_(*p.out) {}
    bool read(std::string* why, u32* at);

private:
    struct Who {
        std::string key, label, type;
        u32 line = 0;
        int box = -1;
        int order = 0;
        bool said = false;
    };
    struct Said {
        std::string text;
        u32 line;
    };
    int who(std::string_view name, u32 line) {
        std::string key = say_unquoted(name);
        for (size_t k = 0; k < who_.size(); ++k)
            if (who_[k].key == key) return static_cast<int>(k);
        who_.push_back({key, key, {}, line, box_, 0, false});
        return static_cast<int>(who_.size()) - 1;
    }
    // Whether a message is from or to participant w.
    static bool names(const std::string& message, int w) {
        const std::string who = id(w), ends = message.substr(0, message.find(':'));
        if (message.starts_with("note") || ends.find('>') == std::string::npos) return false;
        for (size_t at = 0; (at = ends.find(who, at)) != std::string::npos; at += who.size())
            if (at + who.size() >= ends.size() || !std::isdigit(static_cast<unsigned char>(ends[at + who.size()]))) return true;
        return false;
    }
    static std::string id(int k) { return k == -1 ? "from" : k == -2 ? "to" : "p" + std::to_string(k); }
    void add(const std::string& s, u32 line) { said_.push_back({s, line}); }
    bool declare(std::string_view word, std::string_view rest, size_t* k);
    bool message(std::string_view s, u32 line);
    // (Notes over everyone, and who a message makes: written once all are known.)
    void over_all(const std::string& text, u32 line) { add("\x01over " + text, line); }
    std::string declared(const Who& w, int k) const {
        const std::string type = w.type.empty() ? std::string() : "@{ \"type\": \"" + w.type + "\" }";
        return "participant p" + std::to_string(k) + type + " as " + say_bare(w.label);
    }

    PumlSource& p_;
    SaySource& out_;
    std::vector<Who> who_;
    std::vector<Said> said_;
    struct Box {
        std::string label, colour;
        u32 line;
    };
    std::vector<Box> boxes_;
    int box_ = -1;
    bool from_ = false, to_ = false;  // messages from no one, or to no one
    int last_from_ = -1, last_to_ = -1;
    std::vector<std::pair<int, int>> calls_;  // (who was activated by whom: for return)
    std::vector<u32> frames_;
};

bool Sequence::declare(std::string_view word, std::string_view rest, size_t* k) {
    const u32 no = p_.lines[*k].no;
    std::string_view s = rest;
    // Its tail: [ several lines ], <<stereotype>>, order 10, #colour.
    std::string more;
    if (s.ends_with('[')) {
        s = say_trim(s.substr(0, s.size() - 1));
        std::vector<SayLine> const& ls = p_.lines;
        for (++*k; *k < ls.size() && say_trim(ls[*k].text) != "]"; ++*k) {
            std::string_view t = say_trim(ls[*k].text);
            if (t.starts_with('=')) t = say_trim(t.substr(t.find_first_not_of('=') == std::string_view::npos ? t.size() : t.find_first_not_of('=')));
            if (t.find_first_not_of("-") != std::string_view::npos) more += (more.empty() ? "" : "\n") + puml_text(t);
        }
    }
    std::string stereotype;
    if (const size_t lt = s.find("<<"); lt != std::string_view::npos) {
        const size_t gt = s.find(">>", lt);
        std::string_view in = s.substr(lt + 2, gt == std::string_view::npos ? std::string_view::npos : gt - lt - 2);
        if (in.starts_with('(')) in = say_trim(in.substr(std::min(in.find(')') + 1, in.size())));
        stereotype = std::string(say_trim(in));
        s = say_trim(s.substr(0, lt));
    }
    if (const size_t hash = s.find(" #"); hash != std::string_view::npos && s.find('"', hash) == std::string_view::npos) {
        out_.left_out(no, "a participant's colour is not drawn");
        s = say_trim(s.substr(0, hash));
    }
    int order = 0;
    if (const size_t at = s.find(" order "); at != std::string_view::npos) {
        order = std::atoi(std::string(s.substr(at + 7)).c_str());
        s = say_trim(s.substr(0, at));
    }
    std::string name = std::string(s), alias;
    if (const size_t as = str_lower(s).find(" as "); as != std::string::npos) name = std::string(say_trim(s.substr(0, as))), alias = std::string(say_trim(s.substr(as + 4)));
    if (name.empty()) return false;
    if (alias.starts_with('"') && !name.starts_with('"')) std::swap(name, alias);  // (X as "a long name")
    const int w = who(alias.empty() ? name : alias, no);
    Who& p = who_[static_cast<size_t>(w)];
    p.label = more.empty() ? puml_text(say_unquoted(name)) : more;
    if (!stereotype.empty()) p.label = "«" + stereotype + "»\n" + p.label;
    if (!p.said) p.line = no;
    p.said = true, p.order = order, p.type = word == "participant" ? "" : std::string(word);
    if (box_ >= 0) p.box = box_;
    return true;
}

bool Sequence::message(std::string_view s, u32 line) {
    if (s.starts_with('&')) out_.left_out(line, "a message at the same time as another (&) is drawn after it"), s = say_trim(s.substr(1));
    // From or to the edge: [-> A, A ->], and ? for a short one.
    bool from_edge = false, to_edge = false;
    if (s.starts_with('[') || s.starts_with('?')) from_edge = true, s = s.substr(1);
    PumlArrow a;
    // (Its colon first: an arrow in the text is not one.)
    size_t colon = puml_colon(s);
    std::string_view head = s.substr(0, colon);
    std::string text = colon == std::string_view::npos ? std::string() : std::string(say_trim(s.substr(colon + 1)));
    if (!puml_arrow(head, &a) || a.body != '-') return false;
    std::string_view left = say_trim(head.substr(0, a.from)), right = say_trim(head.substr(a.to));
    if (from_edge && !left.empty()) return false;
    if (right.starts_with(']') || right.starts_with('?')) to_edge = true, right = say_trim(right.substr(1));
    if ((left.empty() && !from_edge) || (right.empty() && !to_edge)) return false;
    // After the name: ++ -- ** !! (and an activation's colour).
    std::string marks;
    auto shed = [&](std::string_view* t) {
        for (bool more = true; more;) {
            more = false;
            if (const size_t h = t->rfind('#'); h != std::string_view::npos && h > 0 && ((*t)[h - 1] == ' ' || (*t)[h - 1] == '+')) *t = say_trim(t->substr(0, h)), more = true;
            for (const char* m : {"++", "--", "**", "!!"})
                if (t->ends_with(m) && t->size() > 2) marks = m + marks, *t = say_trim(t->substr(0, t->size() - 2)), more = true;
        }
    };
    shed(&right);
    if (!a.style.empty()) {
        char kind = '-';
        if (!puml_line_css(a.style, &kind).empty()) out_.left_out(line, "a message's colour is not drawn");
        if (kind == '.') a.length = 2;
        if (kind == '~') return true;
    }
    // (->x and ->o: a mark after the head)
    const bool lost = right.starts_with("x "), ringed = right.starts_with("o ");
    if (lost || ringed) right = say_trim(right.substr(2));
    const bool points_left = a.left.starts_with('<') || (a.right.empty() && !a.left.empty());
    const bool both = a.left.starts_with('<') && a.right.starts_with('>');
    int from = from_edge ? -1 : who(left, line), to = to_edge ? -2 : who(right, line);
    from_ = from_ || from_edge, to_ = to_ || to_edge;
    std::string tip = points_left && !both ? a.left : a.right;
    if (points_left && !both) std::swap(from, to);
    const bool dotted = a.length > 1;
    const char* arrow = both ? (dotted ? "<<-->>" : "<<->>") : tip == ">>" || tip == "<<" ? (dotted ? "--)" : "-)") : tip == "x" ? (dotted ? "--x" : "-x")
                        : tip.empty() ? (dotted ? "-->" : "->") : (dotted ? "-->>" : "->>");
    if (ringed || tip == "o" || tip.starts_with('/') || tip.starts_with('\\')) out_.left_out(line, "an arrow's " + std::string(ringed || tip == "o" ? "circle" : "half head") + " is drawn as a plain head");
    if (lost) arrow = dotted ? "--x" : "-x";
    if (marks.find("**") != std::string::npos && to >= 0) {
        add("\x01made " + std::to_string(to), line);
    }
    if (marks.find("!!") != std::string::npos && to >= 0) add("destroy " + id(to), line);
    std::string m = id(from) + arrow + id(to) + ": " + say_bare(puml_text(text));
    add(m, line);
    if (marks.find("++") != std::string::npos && to >= 0) add("activate " + id(to), line), calls_.push_back({to, from});
    if (marks.find("--") != std::string::npos && from >= 0) {
        add("deactivate " + id(from), line);
        for (size_t i = calls_.size(); i-- > 0;)
            if (calls_[i].first == from) {
                calls_.erase(calls_.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
    }
    last_from_ = from, last_to_ = to;
    return true;
}


bool Sequence::read(std::string* why, u32* at) {
    const std::vector<SayLine>& ls = p_.lines;
    for (size_t k = 0; k < ls.size(); ++k) {
        const u32 no = ls[k].no;
        const std::string_view s = say_trim(ls[k].text);
        std::string word;
        const std::string_view rest = say_word(s, &word);
        const std::string low = str_lower(s);
        auto fail = [&](const std::string& w) { return *why = w, *at = no, false; };
        PumlArrow a;
        const size_t colon = puml_colon(s);
        // (a message before the keywords: a participant may be called "end" or "note")
        const bool arrow = puml_arrow(s.substr(0, colon), &a) && a.body == '-' && word != "note" && word != "ref" && word != "group";
        if (arrow && message(s, no)) continue;
        if (word == "participant" || word == "actor" || word == "boundary" || word == "control" || word == "entity" || word == "database" || word == "collections" || word == "queue") {
            if (!declare(word, rest, &k)) return fail("a participant needs a name");
            continue;
        }
        if (word == "create") {
            std::string kind;
            std::string_view name = say_word(rest, &kind);
            size_t j = k;
            if (kind == "participant" || kind == "actor" || kind == "boundary" || kind == "control" || kind == "entity" || kind == "database" || kind == "collections" || kind == "queue") (void)declare(kind, name, &j);
            else name = rest;
            if (const size_t as = str_lower(name).find(" as "); as != std::string::npos) name = say_trim(name.substr(0, as)).starts_with('"') ? say_trim(name.substr(as + 4)) : say_trim(name.substr(0, as));
            if (name.empty()) return fail("create whom?");
            add("\x01made " + std::to_string(who(name, no)), no);
            continue;
        }
        if (word == "box") {
            if (box_ >= 0) return fail("a box inside a box");
            std::string_view label = rest;
            std::string colour;
            if (const size_t h = label.rfind('#'); h != std::string_view::npos && label.find('"', h) == std::string_view::npos) {
                const std::string css = puml_colours(label.substr(h));
                if (css.starts_with("fill:")) colour = css.substr(5, css.find(',') == std::string::npos ? std::string::npos : css.find(',') - 5);
                label = say_trim(label.substr(0, h));
            }
            boxes_.push_back({puml_text(say_unquoted(label)), colour, no});
            box_ = static_cast<int>(boxes_.size()) - 1;
            continue;
        }
        if (low == "end box" || low == "endbox") {
            box_ = -1;
            continue;
        }
        if (word == "alt" || word == "opt" || word == "loop" || word == "par" || word == "break" || word == "critical" || word == "group" || word == "partition") {
            std::string label = puml_text(rest);
            std::string kind = word == "partition" ? "group" : word;
            if (kind == "group") {  // group what it is [and when]
                const size_t sq = label.find('[');
                if (sq != std::string::npos && label.ends_with(']')) label = std::string(say_trim(label.substr(0, sq))) + ": " + label.substr(sq + 1, label.size() - sq - 2);
            }
            if (label.starts_with('#')) label = label.find(' ') == std::string::npos ? std::string() : std::string(say_trim(label.substr(label.find(' ')))), out_.left_out(no, "a frame's colour is not drawn");
            add(kind + " " + say_bare(label), no);
            frames_.push_back(no);
            continue;
        }
        if (word == "else" || word == "also") {
            if (frames_.empty()) return fail("else outside a block");
            add("else " + say_bare(puml_text(rest)), no);
            continue;
        }
        if (low == "end") {
            if (frames_.empty()) return fail("an end with nothing to end");
            frames_.pop_back();
            add("end", no);
            continue;
        }
        if (word == "note" || word == "hnote" || word == "rnote") {
            std::string_view head = colon == std::string_view::npos ? rest : say_trim(s.substr(word.size(), colon - word.size()));
            std::string text = colon == std::string_view::npos ? puml_block(ls, &k, "end " + word) : std::string(say_trim(s.substr(colon + 1)));
            if (const size_t h = head.find('#'); h != std::string_view::npos) head = say_trim(head.substr(0, h)), out_.left_out(no, "a note's colour is not drawn");
            std::string side;
            std::string_view whom = say_word(head, &side);
            text = say_bare(puml_text(text));
            if (side == "across") {
                over_all(text, no);
                continue;
            }
            if (side != "left" && side != "right" && side != "over") return fail("a note goes left, right, over someone or across");
            if (say_starts(whom, "of")) whom = say_trim(whom.substr(2));
            std::string names;
            if (whom.empty()) {  // (beside the last message)
                const int w = side == "left" ? std::min(last_from_ < 0 ? last_to_ : last_from_, last_to_ < 0 ? last_from_ : last_to_) : std::max(last_from_, last_to_);
                if (w < 0) return fail("a note beside whom?");
                names = id(w);
            } else {
                std::vector<int> all;
                for (const std::string& n : say_split(whom)) all.push_back(who(n, no));
                std::sort(all.begin(), all.end());
                names = id(all.front()) + (all.size() > 1 ? "," + id(all.back()) : "");
                if (side != "over") names = id(all.front());
            }
            add("note " + (side == "over" ? "over " : side + " of ") + names + ": " + text, no);
            continue;
        }
        if (word == "ref") {
            std::string_view over = colon == std::string_view::npos ? rest : say_trim(s.substr(3, colon - 3));
            if (say_starts(over, "over")) over = say_trim(over.substr(4));
            const std::string text = colon == std::string_view::npos ? puml_block(ls, &k, "end ref") : std::string(say_trim(s.substr(colon + 1)));
            std::vector<int> all;
            for (const std::string& n : say_split(over)) all.push_back(who(n, no));
            if (all.empty()) return fail("a ref is over someone");
            std::sort(all.begin(), all.end());
            add("note over " + id(all.front()) + (all.size() > 1 ? "," + id(all.back()) : "") + ": " + say_bare("\x02ref\x02 " + puml_text(text)), no);
            continue;
        }
        if (word == "activate" || word == "deactivate" || word == "destroy") {
            std::string_view name = rest;
            if (const size_t h = name.find(" #"); h != std::string_view::npos) name = say_trim(name.substr(0, h)), out_.left_out(no, "an activation's colour is not drawn");
            if (name.empty()) return fail(word + " whom?");
            const int w = who(name, no);
            if (word == "destroy") {
                // (PlantUML's cross is where the last message was: Mermaid's ends with the next one)
                for (size_t i = said_.size(); i-- > 0;)
                    if (names(said_[i].text, w)) {
                        said_.insert(said_.begin() + static_cast<std::ptrdiff_t>(i), {"destroy " + id(w), no});
                        break;
                    }
            } else {
                add(word + " " + id(w), no);
            }
            if (word == "activate") calls_.push_back({w, last_to_ == w ? last_from_ : -3});
            else
                for (size_t i = calls_.size(); i-- > 0;)
                    if (calls_[i].first == w) {
                        calls_.erase(calls_.begin() + static_cast<std::ptrdiff_t>(i));
                        break;
                    }
            continue;
        }
        if (word == "return") {
            if (calls_.empty() || calls_.back().second == -3) return fail("a return with no one activated by a message");
            const auto [callee, caller] = calls_.back();
            calls_.pop_back();
            add(id(callee) + "-->>" + id(caller == -1 ? -1 : caller) + ": " + say_bare(puml_text(rest)), no);
            add("deactivate " + id(callee), no);
            continue;
        }
        if (word == "autonumber") {
            std::string second;
            const std::string_view more = say_word(rest, &second);
            if (second == "stop") add("autonumber off", no);
            else if (second == "resume") add("autonumber" + (more.empty() || more.starts_with('"') ? std::string() : " " + std::string(more)), no);
            else {
                std::string nums(rest.substr(0, rest.find('"')));
                if (nums.find('.') != std::string::npos || rest.find('"') != std::string_view::npos) out_.left_out(no, "autonumber's own format is not drawn (the numbers are)");
                std::replace(nums.begin(), nums.end(), '.', ' ');
                add("autonumber " + (say_trim(nums).empty() ? std::string("1") : std::string(say_trim(nums))), no);
            }
            continue;
        }
        if (word == "autoactivate") {
            if (low.ends_with("on")) out_.left_out(no, "autoactivate is not followed (++ and -- are)");
            continue;
        }
        if (s.starts_with("==") && s.size() > 4) {
            std::string_view t = s;
            while (t.starts_with('=')) t.remove_prefix(1);
            while (t.ends_with('=')) t.remove_suffix(1);
            over_all(say_bare("\x02" + puml_text(say_trim(t)) + "\x02"), no);
            continue;
        }
        if (s.starts_with("...")) {
            std::string_view t = s;
            while (t.starts_with('.')) t.remove_prefix(1);
            while (t.ends_with('.')) t.remove_suffix(1);
            t = say_trim(t);
            over_all(t.empty() ? "..." : say_bare("... " + puml_text(t) + " ..."), no);
            continue;
        }
        if (s.starts_with("||")) continue;  // (space: blit's own)
        if (word == "newpage") {
            out_.left_out(no, "newpage is not followed (one picture)");
            continue;
        }
        if (s.starts_with("{")) {
            out_.left_out(no, "a duration between messages is not drawn");
            continue;
        }
        return fail("not a message, a participant or a block: \"" + std::string(s.substr(0, 30)) + "\"");
    }
    if (!frames_.empty()) return *why = "a block is not ended (end)", *at = frames_.back(), false;
    if (who_.empty()) return *why = "nobody in it", *at = 0, false;
    // The participants in the order they go in, those of a box together.
    std::vector<int> order;
    for (size_t k = 0; k < who_.size(); ++k) order.push_back(static_cast<int>(k));
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return who_[static_cast<size_t>(a)].order < who_[static_cast<size_t>(b)].order; });
    if (from_) out_.add("participant from@{ \"type\": \"nobody\" }", 1);
    std::vector<bool> put(who_.size(), false);
    std::vector<int> across;
    for (const int k : order) {
        if (put[static_cast<size_t>(k)]) continue;
        const int box = who_[static_cast<size_t>(k)].box;
        if (box >= 0) out_.add("box " + (boxes_[static_cast<size_t>(box)].colour.empty() ? "" : boxes_[static_cast<size_t>(box)].colour + " ") + say_bare(boxes_[static_cast<size_t>(box)].label), boxes_[static_cast<size_t>(box)].line);
        for (const int j : order) {
            const Who& w = who_[static_cast<size_t>(j)];
            if (put[static_cast<size_t>(j)] || (j != k && (box < 0 || w.box != box))) continue;
            put[static_cast<size_t>(j)] = true;
            across.push_back(j);
            out_.add(declared(w, j), w.line);
            out_.node("head:p" + std::to_string(j), w.label, w.line);
        }
        if (box >= 0) out_.add("end", boxes_[static_cast<size_t>(box)].line);
    }
    if (to_) out_.add("participant to@{ \"type\": \"nobody\" }", 1);
    for (const Said& s : said_) {
        if (s.text.starts_with("\x01over ")) {
            out_.add("note over " + id(across.front()) + (across.size() > 1 ? "," + id(across.back()) : "") + ": " + s.text.substr(6), s.line);
        } else if (s.text.starts_with("\x01made ")) {
            const int k = std::atoi(s.text.c_str() + 6);
            out_.add("create " + declared(who_[static_cast<size_t>(k)], k), s.line);
        } else {
            out_.add(s.text, s.line);
        }
    }
    return true;
}

// ---------------------------------------------------------------- state diagrams

class States {
public:
    explicit States(PumlSource& p) : p_(p), out_(*p.out) {}
    bool read(std::string* why, u32* at);

private:
    struct State {
        std::string label, css;
        std::vector<std::string> about;
        std::string mark;  // choice, fork, join, history
        std::string in;    // (a history's: the state it is of)
        u32 line = 0;
    };
    std::string id(std::string_view name, u32 line) {
        std::string key = say_unquoted(name);
        if (key == "[*]") return key;
        const std::string low = str_lower(key);
        const bool history = low.ends_with("[h]") || low.ends_with("[h*]");
        const auto [it, fresh] = ids_.try_emplace(key, states_.size());
        if (fresh) {
            State s;
            s.label = history ? (low.ends_with("[h*]") ? "H*" : "H") : key, s.line = line;
            if (history) s.mark = "history";
            states_.push_back(std::move(s));
            // (Work[H]: within Work)
            if (const std::string of = key.substr(0, key.rfind('[')); history && !of.empty()) states_[it->second].in = id(of, line);
        }
        return "s" + std::to_string(it->second);
    }
    State& of(const std::string& id) { return states_[static_cast<size_t>(std::atoi(id.c_str() + 1))]; }

    PumlSource& p_;
    SaySource& out_;
    std::vector<State> states_;
    std::map<std::string, size_t> ids_;
};

bool States::read(std::string* why, u32* at) {
    if (!p_.dir.empty()) out_.add("direction " + p_.dir, 1);
    int edges = 0;
    std::vector<std::pair<std::string, u32>> css;
    std::vector<u32> open;
    std::string last;  // (a note with no "of" is beside it)
    for (size_t k = 0; k < p_.lines.size(); ++k) {
        const u32 no = p_.lines[k].no;
        std::string_view s = say_trim(p_.lines[k].text);
        std::string word;
        const std::string_view rest = say_word(s, &word);
        auto fail = [&](const std::string& w) { return *why = w, *at = no, false; };
        if (s == "}") {
            if (open.empty()) return fail("a } with nothing to end");
            open.pop_back();
            out_.add("}", no);
            continue;
        }
        if (s == "--" || s == "||") {
            out_.left_out(no, "regions side by side (" + std::string(s) + ") are laid out as one");
            continue;
        }
        const size_t colon = puml_colon(s);
        if (word == "note") {
            std::string_view head = colon == std::string_view::npos ? rest : say_trim(s.substr(4, colon - 4));
            if (const size_t h = head.find('#'); h != std::string_view::npos) head = say_trim(head.substr(0, h));
            std::string side;
            std::string_view whom = say_word(head, &side);
            if (head.starts_with('"')) {
                out_.left_out(no, "a note beside nothing is not drawn");
                continue;
            }
            const std::string text = colon == std::string_view::npos ? puml_block(p_.lines, &k, "end note") : std::string(say_trim(s.substr(colon + 1)));
            if (side == "on" || side == "as") {
                out_.left_out(no, side == "on" ? "a note on a transition is not drawn" : "a note beside nothing is not drawn");
                continue;
            }
            if (say_starts(whom, "of")) whom = say_trim(whom.substr(2));
            const std::string of = whom.empty() ? last : id(whom, no);
            if (of.empty() || of == "[*]") return fail("a note beside which state?");
            out_.add("note " + std::string(side == "left" ? "left" : "right") + " of " + of + ": " + say_bare(puml_text(text)), no);
            continue;
        }
        PumlArrow a;
        if (word != "state" && puml_arrow(s.substr(0, colon), &a)) {
            std::string_view head = s.substr(0, colon);
            const std::string_view l = say_trim(head.substr(0, a.from));
            std::string_view r = say_trim(head.substr(a.to));
            std::string colours;
            if (const size_t h = r.find(" #"); h != std::string_view::npos) colours = puml_colours(r.substr(h)), r = say_trim(r.substr(0, h));
            for (const std::string_view end : {l, r})
                if (end.empty()) return fail("a transition is between two states");
            auto shed = [&](std::string_view t) {  // (X <<stereotype>>)
                const size_t lt = t.find("<<");
                return lt == std::string_view::npos ? t : say_trim(t.substr(0, lt));
            };
            std::string from = id(shed(l), no), to = id(shed(r), no);
            if (!colours.empty() && to != "[*]") of(to).css = colours;
            last = to == "[*]" ? from : to;
            const bool back = a.right.empty() && a.left.starts_with('<');
            if (back) std::swap(from, to);
            const bool up = a.way == 'u' && from != "[*]" && to != "[*]";
            const std::string text = colon == std::string_view::npos ? std::string() : say_bare(puml_text(say_trim(s.substr(colon + 1))));
            out_.add((up ? to : from) + " --> " + (up ? from : to) + (text.empty() ? "" : " : " + text), no);
            char line = '-';
            std::string style = puml_line_css(a.style, &line);
            if (line == '.') style += (style.empty() ? "" : ",") + std::string("stroke-dasharray:4 4");
            if (line == '=') style += (style.empty() ? "" : ",") + std::string("stroke-width:3px");
            if (up) style += (style.empty() ? "" : ",") + std::string("arrow-start:arrow,arrow-end:none");
            if (!style.empty()) css.push_back({"linkStyle " + std::to_string(edges) + " " + style, no});
            ++edges;
            continue;
        }
        // state X, state "a name" as X <<choice>> #colour { ... , X : what it does
        const bool block = s.ends_with('{');
        if (word != "state" && !(colon != std::string_view::npos && !block)) return fail("a state or a transition is wanted at \"" + std::string(s.substr(0, 24)) + "\"");
        std::string_view head = word == "state" ? rest : s;
        if (block) head = say_trim(head.substr(0, head.size() - 1));
        std::string about;
        if (const size_t c = puml_colon(head); c != std::string_view::npos) about = puml_text(say_trim(head.substr(c + 1))), head = say_trim(head.substr(0, c));
        std::string colours, mark;
        if (const size_t h = head.find(" #"); h != std::string_view::npos) {
            std::string_view tail = head.substr(h);
            colours = puml_colours(tail.substr(0, tail.find("<<")));
            const size_t lt = tail.find("<<");
            if (lt != std::string_view::npos) mark = str_lower(say_trim(tail.substr(lt)));
            head = say_trim(head.substr(0, h));
        }
        if (const size_t lt = head.find("<<"); lt != std::string_view::npos) mark = str_lower(head.substr(lt)), head = say_trim(head.substr(0, lt));
        std::string name(head), label;
        if (const size_t as = str_lower(head).find(" as "); as != std::string::npos) {
            label = std::string(say_trim(head.substr(0, as))), name = std::string(say_trim(head.substr(as + 4)));
            if (name.starts_with('"')) std::swap(name, label);
        }
        if (name.empty()) return fail("a state's name is wanted");
        const std::string sid = id(name, no);
        if (sid == "[*]") return fail("[*] is where a machine starts and ends, not a state");
        State& st = of(sid);
        if (!label.empty()) st.label = puml_text(say_unquoted(label));
        if (!about.empty()) st.about.push_back(about);
        if (!colours.empty()) st.css = colours;
        for (const char* m : {"choice", "fork", "join", "history"})
            if (mark.find(m) != std::string::npos) st.mark = m;
        if (!mark.empty() && st.mark.empty()) {
            const std::string bare = mark.substr(2, mark.find(">>") == std::string::npos ? std::string::npos : mark.find(">>") - 2);
            st.label = "«" + bare + "»\n" + st.label;
        }
        last = sid;
        out_.add("state " + sid + (block ? " {" : ""), no);
        if (block) open.push_back(no);
    }
    if (!open.empty()) return *why = "a } is wanted for this", *at = open.back(), false;
    if (states_.empty()) return *why = "no states in it", *at = 0, false;
    for (size_t k = 0; k < states_.size(); ++k) {
        const State& st = states_[k];
        const std::string sid = "s" + std::to_string(k);
        std::string label = st.label;
        for (const std::string& a : st.about) label += "\n" + a;
        if (!st.in.empty()) out_.add("state " + st.in + " {", st.line);
        out_.add("state " + say_quoted(label) + " as " + sid + (st.mark.empty() ? "" : " <<" + st.mark + ">>"), st.line);
        if (!st.in.empty()) out_.add("}", st.line);
        if (!st.css.empty()) css.push_back({"style " + sid + " " + st.css, st.line});
        out_.node(sid, st.label, st.line);
    }
    for (const auto& [c, line] : css) out_.add(c, line);
    return true;
}

}  // namespace

bool puml_sequence(PumlSource& p, std::string* why, u32* at) { return Sequence(p).read(why, at); }
bool puml_state(PumlSource& p, std::string* why, u32* at) { return States(p).read(why, at); }

}  // namespace blit
