#include "irpasses.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <memory>
#include <utility>

#include "git.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool name_char(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.' || c == '$'; }

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        out.push_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}

// ---------------------------------------------------------------- values numbered again

// The names in a line that a compiler makes up as it prints it: a value's
// (%5, %arg3; s_16, _4), a block's (^bb2, or 5: where it starts; <bb 4>).
template <class Each>
void each_name(std::string_view l, PassNumbers how, Each&& each) {
    size_t i = 0;
    if (how == PassNumbers::kSuffix) {
        for (; i < l.size(); ++i) {
            if (l[i] == '"') {
                while (++i < l.size() && l[i] != '"')
                    if (l[i] == '\\') ++i;
            } else if (l.substr(i, 4) == "<bb " && i + 4 < l.size() && digit(l[i + 4])) {
                const size_t from = i += 4;
                while (i < l.size() && digit(l[i])) ++i;
                each(from, i--);
            } else if (name_char(l[i])) {
                const size_t from = i;
                while (i < l.size() && name_char(l[i])) ++i;
                size_t number = i;
                while (number > from && digit(l[number - 1])) --number;
                if (number < i && number > from && l[number - 1] == '_') each(from, i);
                --i;
            }
        }
        return;
    }
    while (i < l.size() && name_char(l[i])) ++i;
    if (i && i < l.size() && l[i] == ':') each(size_t{0}, i);
    else i = 0;
    for (; i < l.size(); ++i) {
        if (l[i] == '"') {
            while (++i < l.size() && l[i] != '"')
                if (l[i] == '\\') ++i;
        } else if (l[i] == '%' || l[i] == '^') {
            const size_t from = ++i;
            while (i < l.size() && name_char(l[i])) ++i;
            if (i > from) each(from, i);
            --i;
        }
    }
}
// Such a name without its number: %arg3's and %arg5's are the same.
std::string_view stem(std::string_view name) {
    for (size_t was = name.size() + 1; name.size() < was;) {
        was = name.size();
        while (!name.empty() && digit(name.back())) name.remove_suffix(1);
        if (name.ends_with('_')) name.remove_suffix(1);
    }
    return name;
}
std::string without_numbers(std::string_view l, PassNumbers how) {
    std::string out;
    size_t kept = 0;
    each_name(l, how, [&](size_t from, size_t to) {
        out += l.substr(kept, from - kept);
        out += stem(l.substr(from, to - from));
        kept = to;
    });
    return out += l.substr(kept);
}

// Which name of one text is which of the other's, as the lines that are the
// same but for their numbers have them.
class Renamed {
public:
    explicit Renamed(PassNumbers how) : how_(how) {}
    // What two such lines define: taken as the same.
    void define(std::string_view a, std::string_view b) {
        const size_t eq = a.find(" = ");
        const bool all = eq == std::string_view::npos && (a.ends_with('{') || (!a.empty() && a[0] != ' ') || str_trim(a).starts_with('^'));
        pairs(a, b, [&](std::string_view x, std::string_view y, size_t at) {
            if (all || (eq != std::string_view::npos && at < eq)) put(x, y);
            return true;
        });
    }
    // Whether the lines are the same, by the names they have.
    bool same(std::string_view a, std::string_view b) {
        return pairs(a, b, [&](std::string_view x, std::string_view y, size_t) { return put(x, y); });
    }

private:
    bool put(std::string_view x, std::string_view y) {
        const auto [to, made] = to_.emplace(x, y);
        if (!made) return to->second == y;
        if (from_.emplace(y, x).second) return true;
        to_.erase(to);
        return false;
    }
    template <class Each>
    bool pairs(std::string_view a, std::string_view b, Each&& each) const {
        std::vector<std::pair<size_t, size_t>> in;
        each_name(b, how_, [&](size_t from, size_t to) { in.emplace_back(from, to); });
        size_t k = 0;
        bool ok = true;
        each_name(a, how_, [&](size_t from, size_t to) {
            if (k >= in.size()) return void(ok = false);
            ok &= each(a.substr(from, to - from), b.substr(in[k].first, in[k].second - in[k].first), from);
            ++k;
        });
        return ok && k == in.size();
    }
    PassNumbers how_;
    std::unordered_map<std::string_view, std::string_view> to_, from_;
};

// ---------------------------------------------------------------- two texts compared

// A line of the comparison: in both, or in one of them.
struct Row {
    u32 a = 0, b = 0;
    u8 sign = 0;  // (as PassDiff::sign)
};

std::vector<Row> compare_as(const std::vector<std::string_view>& a, const std::vector<std::string_view>& b, PassNumbers numbered) {
    std::vector<u64> ha, hb;
    auto hash = [&](std::string_view l) { return numbered != PassNumbers::kStay ? std::hash<std::string>{}(without_numbers(l, numbered)) : std::hash<std::string_view>{}(l); };
    for (const std::string_view l : a) ha.push_back(hash(l));
    for (const std::string_view l : b) hb.push_back(hash(l));
    std::vector<Row> rows;
    u32 i = 0, j = 0;
    auto both = [&](u32 to) {
        for (; j < to; ++i, ++j) rows.push_back({i, j, 0});
    };
    for (const GitHunk& h : diff_lines(ha, hb)) {
        both(h.line);
        for (u32 k = 0; k < h.removed; ++k) rows.push_back({i++, j, 2});
        for (u32 k = 0; k < h.count; ++k) rows.push_back({i, j++, 1});
    }
    both(static_cast<u32>(b.size()));
    if (numbered == PassNumbers::kStay) return rows;
    Renamed names(numbered);
    for (const Row& r : rows)
        if (!r.sign) names.define(a[r.a], b[r.b]);
    std::vector<Row> out, added;
    auto flush = [&] { out.insert(out.end(), added.begin(), added.end()), added.clear(); };
    for (const Row& r : rows) {  // (in a run of changes, what went comes first)
        if (r.sign == 1) {
            added.push_back(r);
        } else if (r.sign == 2) {
            out.push_back(r);
        } else if (names.same(a[r.a], b[r.b])) {
            flush();
            out.push_back(r);
        } else {
            out.push_back({r.a, r.b, 2});
            added.push_back({r.a, r.b, 1});
        }
    }
    flush();
    return out;
}

// As they are written, or by all but the numbers: whichever finds less changed.
std::vector<Row> compare(const std::vector<std::string_view>& a, const std::vector<std::string_view>& b, PassNumbers numbered) {
    std::vector<Row> rows = compare_as(a, b, PassNumbers::kStay);
    auto changed = [](const std::vector<Row>& of) { return std::ranges::count_if(of, &Row::sign); };
    if (numbered == PassNumbers::kStay || !changed(rows)) return rows;
    std::vector<Row> other = compare_as(a, b, numbered);
    return changed(other) < changed(rows) ? other : rows;
}

}  // namespace

// ---------------------------------------------------------------- a recording

const PassText* PassUnit::at(u32 step) const {
    const auto it = std::ranges::upper_bound(texts, step, {}, &PassText::step);
    if (it == texts.begin() || std::prev(it)->gone) return nullptr;
    return &*std::prev(it);
}

const PassText* PassUnit::made_by(u32 step) const {
    const auto it = std::ranges::lower_bound(texts, step, {}, &PassText::step);
    return it != texts.end() && it->step == step ? &*it : nullptr;
}

bool PassStep::ran_on(u32 unit) const { return units.empty() || std::ranges::contains(units, unit); }

PassCount pass_count(const PassRecord& r, u32 step, u32 unit) {
    PassCount c;
    for (u32 u = 0; step && u < r.units.size(); ++u)
        if (const PassText* const t = unit == ~0u || unit == u ? r.units[u].made_by(step) : nullptr) c.added += t->added, c.removed += t->removed;
    return c;
}

std::vector<u32> pass_steps_of(const PassRecord& r, u32 unit) {
    std::vector<u32> out;
    for (u32 s = 0; s < r.steps.size(); ++s)
        if (!s || unit == ~0u || r.steps[s].ran_on(unit) || r.units[unit].made_by(s)) out.push_back(s);
    return out;
}

u32 pass_next(const PassRecord& r, u32 step, int by, u32 unit) {
    for (i64 s = i64{step} + by; s > 0 && s < static_cast<i64>(r.steps.size()); s += by) {
        const u32 at = static_cast<u32>(s);
        if (unit == ~0u) {
            if (r.steps[at].changed) return at;
            continue;
        }
        const PassCount c = pass_count(r, at, unit);
        if (c.added || c.removed || (!r.steps[at].note.empty() && r.steps[at].ran_on(unit))) return at;
    }
    return step;
}

u32 pass_unit_of_line(const PassRecord& r, u32 line) {
    u32 best = ~0u;
    std::ptrdiff_t most = 0;
    for (u32 u = 0; line && u < r.units.size(); ++u) {
        if (r.units[u].name.empty() || r.units[u].texts.empty()) continue;
        if (const std::ptrdiff_t n = std::ranges::count(r.units[u].texts.front().line, line); n > most) most = n, best = u;
    }
    return best;
}

PassDiff pass_diff(const PassRecord& r, u32 from, u32 to, u32 unit, bool with_removed) {
    PassDiff d;
    bool any = false, open = false;
    std::string was;
    auto row = [&](std::string_view l, u32 line, u8 sign) {
        if (sign) ++(sign == 1 ? d.count.added : d.count.removed);
        if (sign && !std::exchange(open, true)) d.hunks.push_back(static_cast<u32>(d.line.size()));
        if (!sign) open = false;
        if (sign == 2 && !with_removed) return;
        d.text += l;
        d.text += '\n';
        d.line.push_back(line);
        d.sign.push_back(sign);
    };
    for (u32 u = 0; u < r.units.size(); ++u) {
        if (unit != ~0u && unit != u) continue;
        const PassText *const a = r.units[u].at(from), *const b = r.units[u].at(to);
        if (!a && !b) continue;
        if (b && d.lang.empty()) d.lang = b->lang;
        if (a && was.empty()) was = a->lang;
        if (std::exchange(any, true) && (b || with_removed)) row({}, 0, 0);
        const std::vector<std::string_view> la = a ? lines_of(a->text) : std::vector<std::string_view>{}, lb = b ? lines_of(b->text) : std::vector<std::string_view>{};
        auto line = [](const PassText* t, u32 k) { return k < t->line.size() ? t->line[k] : 0; };
        if (a == b) {
            for (u32 k = 0; k < lb.size(); ++k) row(lb[k], line(b, k), 0);
            continue;
        }
        for (const Row& w : compare(la, lb, r.numbered)) w.sign == 2 ? row(la[w.a], line(a, w.a), 2) : row(lb[w.b], line(b, w.b), w.sign);
    }
    if (d.lang.empty()) d.lang = std::move(was);
    if (!d.text.empty()) d.text.pop_back();
    for (u32& h : d.hunks) h = std::min(h, d.line.empty() ? 0 : static_cast<u32>(d.line.size()) - 1);
    return d;
}

std::vector<PassHit> pass_find(const PassRecord& r, std::string_view text, u32 unit) {
    std::vector<PassHit> out;
    text = str_trim(text);
    if (text.empty()) return out;
    // (As it is written; where values are numbered again in each text, else by all but the numbers.)
    for (const bool numbers : {true, false}) {
        if (!numbers && (r.numbered == PassNumbers::kStay || !out.empty())) break;
        const std::string want = numbers ? std::string(text) : without_numbers(text, r.numbered);
        auto has = [&](std::string_view l) { return numbers ? l.find(want) != std::string_view::npos : without_numbers(l, r.numbered).find(want) != std::string::npos; };
        for (u32 u = 0; u < r.units.size(); ++u) {
            if (unit != ~0u && unit != u) continue;
            const PassText* before = nullptr;
            for (const PassText& t : r.units[u].texts) {
                const std::vector<std::string_view> a = before && !before->gone ? lines_of(before->text) : std::vector<std::string_view>{}, b = lines_of(t.text);
                before = &t;
                if (std::ranges::none_of(a, has) && std::ranges::none_of(b, has)) continue;
                std::vector<PassHit> hits;
                for (const Row& w : compare(a, b, r.numbered))
                    if (const std::string_view l = w.sign == 2 ? a[w.a] : b[w.b]; w.sign && has(l)) hits.push_back({t.step, u, w.sign == 1, std::string(str_trim(l))});
                for (const PassHit& h : hits)
                    if (std::ranges::count_if(hits, [&](const PassHit& o) { return o.line == h.line && o.added != h.added; }) < std::ranges::count_if(hits, [&](const PassHit& o) { return o.line == h.line && o.added == h.added; })) out.push_back(h);
            }
        }
    }
    std::ranges::stable_sort(out, {}, &PassHit::step);
    return out;
}

// ---------------------------------------------------------------- a recorder's reading

PassReader::PassReader(PassNumbers numbered) {
    out_.numbered = numbered;
    out_.steps.emplace_back();
}

u32 PassReader::find(std::string_view name) {
    const auto [it, made] = by_name_.emplace(std::string(name), static_cast<u32>(out_.units.size()));
    if (made) out_.units.push_back({std::string(name), {}});
    return it->second;
}

void PassReader::step(std::string name, std::string detail, std::string on, const std::vector<std::string>& units) {
    PassStep s;
    s.name = std::move(name);
    s.detail = std::move(detail);
    s.on = std::move(on);
    for (const std::string& u : units) s.units.push_back(find(u));
    out_.steps.push_back(std::move(s));
    given_.clear();
}

void PassReader::put(u32 unit, PassText t) {
    std::vector<PassText>& texts = out_.units[unit].texts;
    t.step = static_cast<u32>(out_.steps.size() - 1);
    const PassText* const was = texts.empty() || texts.back().gone ? nullptr : &texts.back();
    if (t.gone ? !was : was && was->text == t.text && was->lang == t.lang) return;
    if (t.step && !began_ && texts.empty()) {  // (a recording with no word of what the passes got: this is the first that is known)
        t.step = 0;
    } else if (t.step) {
        for (const Row& w : compare(was ? lines_of(was->text) : std::vector<std::string_view>{}, lines_of(t.text), out_.numbered)) t.added += w.sign == 1, t.removed += w.sign == 2;
        if (t.added || t.removed) out_.steps.back().changed = true;
    }
    began_ |= out_.steps.size() == 1;
    if (!texts.empty() && texts.back().step == t.step) texts.pop_back();  // (said twice of one step: the last)
    texts.push_back(std::move(t));
}

void PassReader::unit(std::string_view name, std::string lang, IrShown shown) {
    const u32 u = find(name);
    given_.push_back(u);
    while (shown.text.ends_with('\n')) shown.text.pop_back();
    PassText t;
    t.lang = std::move(lang);
    t.text = std::move(shown.text);
    t.line = std::move(shown.line);
    put(u, std::move(t));
}

void PassReader::gone(std::string_view name) {
    PassText t;
    t.gone = true;
    put(find(name), std::move(t));
}

void PassReader::ended(const std::vector<std::string>& names, char sign) {
    const u32 last = static_cast<u32>(out_.steps.size() - 1);
    for (u32 u = 0; last && u < out_.units.size(); ++u) {
        PassUnit& unit = out_.units[u];
        if (unit.name.empty() || unit.texts.empty() || unit.texts.back().gone || std::ranges::contains(names, unit.name)) continue;
        u32 at = unit.texts.back().step;  // (the last step it was in)
        for (u32 k = last; k > at; --k)
            if (std::ranges::contains(out_.steps[k].units, u)) at = k;
        const std::string name = sign + unit.name;
        auto names_it = [&](const PassText& t) {
            for (size_t i = t.text.find(name); !t.gone && i != std::string::npos; i = t.text.find(name, i + 1)) {
                const char after = i + name.size() < t.text.size() ? t.text[i + name.size()] : ' ';
                if (!std::isalnum(static_cast<unsigned char>(after)) && after != '_' && after != '.' && after != '$') return true;
            }
            return false;
        };
        u32 step = std::min(at + 1, last);
        for (const PassUnit& other : out_.units)
            for (size_t k = 1; &other != &unit && k < other.texts.size(); ++k)
                if (names_it(other.texts[k - 1]) && !names_it(other.texts[k])) step = std::max(step, other.texts[k].step);
        PassText gone;
        gone.step = step;
        gone.gone = true;
        gone.removed = 1 + static_cast<u32>(std::ranges::count(unit.texts.back().text, '\n'));
        if (unit.texts.back().step == step) unit.texts.pop_back();
        unit.texts.push_back(std::move(gone));
        PassStep& by = out_.steps[step];
        by.changed = true;
        if (!by.units.empty() && !std::ranges::contains(by.units, u)) by.units.push_back(u);
    }
}

void PassReader::whole() {
    for (u32 u = 0; u < out_.units.size(); ++u)
        if (!std::ranges::contains(given_, u)) gone(std::string(out_.units[u].name));
}

void PassReader::hidden(std::string note) {
    out_.steps.back().note = std::move(note);
    out_.steps.back().changed = true;
}

PassRecord PassReader::take() {
    return std::move(out_);
}

namespace {

struct Added {
    int order;
    std::unique_ptr<const PassRecorder> by;
};
std::vector<Added>& added() {
    static std::vector<Added> list;
    return list;
}

}  // namespace

PassesAdded::PassesAdded(int order, PassRecorder r) {
    std::vector<Added>& list = added();
    list.insert(std::ranges::upper_bound(list, order, {}, &Added::order), {order, std::make_unique<const PassRecorder>(std::move(r))});
}

const std::vector<const PassRecorder*>& pass_recorders() {
    static const std::vector<const PassRecorder*> list = [] {
        std::vector<const PassRecorder*> all;
        for (const Added& a : added()) all.push_back(a.by.get());
        return all;
    }();
    return list;
}

PassRecord pass_read(const PassRecorder& by, std::string_view output, std::string_view source) {
    PassReader reader(by.numbered);
    by.read(output, source, reader);
    PassRecord r = reader.take();
    r.steps.front().name = by.began;
    // (What was said last begins in the middle of an IR printed: from its end on.)
    if (const size_t end = r.stopped.rfind("\n}\n"); end != std::string::npos) r.stopped = std::string(str_trim(std::string_view(r.stopped).substr(end + 3)));
    return r;
}

std::string pass_run_line(const PassRecorder& by, std::string_view text, const std::string& file) {
    auto of_tool = [&](std::string_view program) {
        program = program.substr(program.find_last_of('/') + 1);
        return by.tool.starts_with('-') ? program.ends_with(by.tool) : program == by.tool;
    };
    const std::vector<std::string_view> lines = lines_of(text);
    for (size_t k = 0; k < lines.size(); ++k) {
        const size_t at = lines[k].find("RUN:");
        if (at == std::string_view::npos) continue;
        std::string run(str_trim(lines[k].substr(at + 4)));
        while (run.ends_with('\\') && k + 1 < lines.size()) {  // (goes on on the next RUN line)
            run.pop_back();
            const std::string_view l = lines[++k];
            const size_t more = l.find("RUN:");
            run += " " + std::string(str_trim(more == std::string_view::npos ? l : l.substr(more + 4)));
        }
        // Its words as written, quotes and all, and each command of it apart.
        std::vector<std::vector<std::string>> commands(1);
        std::string w;
        char quote = 0;
        auto word = [&] {
            if (!w.empty()) commands.back().push_back(std::exchange(w, {}));
        };
        for (const char c : run) {
            if (quote) {
                w += c;
                if (c == quote) quote = 0;
            } else if (c == '\'' || c == '"') {
                w += quote = c;
            } else if (c == ' ' || c == '\t') {
                word();
            } else if (c == '|' || c == ';' || (c == '&' && !w.ends_with('>'))) {
                word();
                if (!commands.back().empty()) commands.emplace_back();
            } else {
                w += c;
            }
        }
        word();
        for (const std::vector<std::string>& words : commands) {
            if (words.empty() || !of_tool(words[0])) continue;
            std::string out;
            for (size_t i = 0; i < words.size(); ++i) {
                std::string v = words[i];
                if (v == "-o" || v == ">" || v == "2>" || v == ">>") {
                    ++i;
                    continue;
                }
                if (v == "<" || v == "-S" || v.starts_with(">") || v.starts_with("2>") || v.starts_with("-o=")) continue;
                if (v.starts_with('<')) v.erase(0, 1);
                if (const size_t s = v.find("%s"); s != std::string::npos) v.replace(s, 2, sh_word(file));
                out += (out.empty() ? "" : " ") + v;
            }
            return out;
        }
    }
    return {};
}

std::vector<std::string> pass_from_errors(std::vector<std::string> command, const std::string& mark, const std::string& more, bool end) {
    std::vector<std::string> out{"sh", "-c",
                                 "mark=$1; more=$2; end=$3; shift 3\n"
                                 "d=$(mktemp -d \"${TMPDIR:-/tmp}/blit-passes.XXXXXX\") || exit 1\n"
                                 "trap 'rm -rf \"$d\"' EXIT\n"
                                 "\"$@\" $more >\"$d/end\" 2>\"$d/said\" </dev/null; s=$?\n"
                                 "if [ $s != 0 ] && [ -n \"$more\" ] && ! grep -q -e \"$mark\" \"$d/said\"; then \"$@\" >\"$d/end\" 2>\"$d/said\" </dev/null; s=$?; fi\n"
                                 "if [ $s = 0 ]; then cat \"$d/said\"; [ -z \"$end\" ] || { echo; echo \"$end\"; cat \"$d/end\"; }; exit 0; fi\n"
                                 "if grep -q -e \"$mark\" \"$d/said\"; then cat \"$d/said\"; echo; echo \"" + std::string(kPassStopped) + "\"; tail -n 40 \"$d/said\"; exit 0; fi\n"
                                 "cat \"$d/said\" >&2; exit $s",
                                 "sh", mark, more, end ? std::string(kPassEnd) : std::string()};
    out.insert(out.end(), std::make_move_iterator(command.begin()), std::make_move_iterator(command.end()));
    return out;
}

}  // namespace blit
