#include "jsonedit.hpp"

#include <algorithm>
#include <utility>

namespace blit::json {

namespace {

constexpr size_t kNone = std::string_view::npos;

// The text with what strict JSON has not made spaces, and where that was.
struct Strict {
    std::string text;
    std::vector<std::pair<size_t, size_t>> comments;  // each from, to
    std::vector<size_t> commas;                       // those before a closing bracket

    bool in_comment(size_t at) const {
        return std::ranges::any_of(comments, [&](const auto& c) { return c.first < at && at < c.second; });
    }
    bool any_comment(size_t from, size_t to) const {
        return std::ranges::any_of(comments, [&](const auto& c) { return c.first < to && from < c.second; });
    }
};

Strict strict(std::string_view raw) {
    Strict s;
    s.text = raw;
    std::string& t = s.text;
    if (t.starts_with("\xEF\xBB\xBF")) t.replace(0, 3, "   ");
    size_t comma = kNone;  // (the last one, while nothing but spaces has come after it)
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (c == '"') {
            for (++i; i < t.size() && t[i] != '"'; ++i)
                if (t[i] == '\\') ++i;
            comma = kNone;
        } else if (c == '/' && i + 1 < t.size() && (t[i + 1] == '/' || t[i + 1] == '*')) {
            const bool line = t[i + 1] == '/';
            size_t end = line ? t.find('\n', i) : t.find("*/", i + 2);
            end = end == kNone ? t.size() : line ? end : end + 2;
            if (line && t[end - 1] == '\r') --end;  // (Windows' line end is not the comment's)
            s.comments.emplace_back(i, end);
            for (size_t k = i; k < end; ++k)
                if (t[k] != '\n' && t[k] != '\r') t[k] = ' ';
            i = end - 1;
        } else if (c == ',') {
            comma = i;
        } else if ((c == '}' || c == ']') && comma != kNone) {
            t[comma] = ' ';
            s.commas.push_back(comma);
            comma = kNone;
        } else if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            comma = kNone;
        }
    }
    return s;
}

// (These read strict JSON: Strict::text.)

size_t skip_space(std::string_view t, size_t i) {
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
    return i;
}

// The end of the value at i (after it), or none.
size_t skip_value(std::string_view t, size_t i) {
    if (i >= t.size()) return kNone;
    if (t[i] == '"') {
        for (++i; i < t.size(); ++i) {
            if (t[i] == '\\') ++i;
            else if (t[i] == '"') return i + 1;
        }
        return kNone;
    }
    if (t[i] == '{' || t[i] == '[') {
        int depth = 0;
        for (; i < t.size(); ++i) {
            const char c = t[i];
            if (c == '"') {
                const size_t e = skip_value(t, i);
                if (e == kNone) return e;
                i = e - 1;
            } else if (c == '{' || c == '[') {
                ++depth;
            } else if (c == '}' || c == ']') {
                if (--depth == 0) return i + 1;
            }
        }
        return kNone;
    }
    while (i < t.size() && t[i] != ',' && t[i] != '}' && t[i] != ']' && t[i] != ' ' && t[i] != '\n' && t[i] != '\r' && t[i] != '\t') ++i;
    return i;
}

std::string string_at(std::string_view t, size_t from, size_t to) {
    Doc d;
    return d.parse(std::string(t.substr(from, to - from))) ? std::string(d.root().str()) : std::string();
}

bool items(std::string_view t, size_t open, std::vector<Item>* out, size_t* close) {
    out->clear();
    if (open >= t.size() || (t[open] != '{' && t[open] != '[')) return false;
    const bool object = t[open] == '{';
    size_t i = skip_space(t, open + 1);
    if (i < t.size() && t[i] == (object ? '}' : ']')) return *close = i, true;
    for (;;) {
        Item it;
        it.key = i;
        if (object) {
            const size_t ke = skip_value(t, i);
            if (ke == kNone || t[i] != '"') return false;
            it.name = string_at(t, i, ke);
            i = skip_space(t, ke);
            if (i >= t.size() || t[i] != ':') return false;
            i = skip_space(t, i + 1);
        }
        it.value = i;
        it.end = skip_value(t, i);
        if (it.end == kNone || it.end == it.value) return false;
        out->push_back(std::move(it));
        i = skip_space(t, out->back().end);
        if (i < t.size() && t[i] == ',') {
            i = skip_space(t, i + 1);
            continue;
        }
        if (i < t.size() && t[i] == (object ? '}' : ']')) return *close = i, true;
        return false;
    }
}

// Text in which each line after the first is moved in by `by`.
std::string moved_in(std::string_view v, const std::string& by) {
    std::string out;
    for (const char c : v) {
        out += c;
        if (c == '\n') out += by;
    }
    return out;
}

// Lines that go into `t`, with the line ends it has.
std::string as_lines_of(const std::string& t, std::string lines) {
    if (t.find("\r\n") == kNone) return lines;
    for (size_t at = 0; (at = lines.find('\n', at)) != kNone; at += 2) lines.insert(at, "\r");
    return lines;
}

// `what` ("KEY: VALUE", or a value) put in last in the brackets at `open`.
bool put_last(std::string& t, size_t open, std::string_view what) {
    const Strict s = strict(t);
    std::vector<Item> all;
    size_t close = 0;
    if (!items(s.text, open, &all, &close)) return false;
    if (all.empty()) {
        // (None yet: a step further in than the bracket's own line, after any comment there.)
        size_t line = open;
        while (line > 0 && t[line - 1] != '\n') --line;
        std::string outer;
        while (line < t.size() && (t[line] == ' ' || t[line] == '\t')) outer += t[line++];
        const std::string ind = outer + "  ";
        size_t from = open + 1;
        for (const auto& [a, b] : s.comments)
            if (a > open && b <= close) from = std::max(from, b);
        t.replace(from, close - from, as_lines_of(t, "\n" + ind + moved_in(what, ind) + "\n" + outer));
        return true;
    }
    const size_t end = all.back().end;
    const auto after = std::ranges::find_if(s.commas, [&](size_t c) { return c >= end && c < close; });
    const bool comma = after != s.commas.end();  // (one there already)
    const size_t past = comma ? *after + 1 : end;
    bool alone = false;
    const std::string ind = indent_at(t, all.front().key, &alone);
    if (!alone) {
        t.insert(past, as_lines_of(t, (comma ? " " : ", ") + std::string(what)));
        return true;
    }
    // (On a line of its own, past a comment at the end of the last one's line.)
    size_t at = t.find('\n', past);
    if (at != kNone && at > past && t[at - 1] == '\r') --at;
    if (at == kNone || at > close || s.in_comment(at) || !s.any_comment(past, at)) at = past;
    t.insert(at, as_lines_of(t, "\n" + ind + moved_in(what, ind)));
    if (!comma) t.insert(end, ",");
    return true;
}

// The item `n` of them taken out, with its comma.
void take_out(std::string& t, const Strict& s, const std::vector<Item>& all, size_t n, size_t open, size_t close) {
    const Item& it = all[n];
    const bool last = n + 1 == all.size();
    size_t from = n > 0 ? all[n - 1].end : last ? open + 1 : it.key;
    size_t to = n > 0 ? it.end : last ? close : all[n + 1].key;
    if (!s.any_comment(from, to)) return void(t.erase(from, to - from));
    // (Comments about: itself alone, the spaces before it on its line, and one comma.)
    size_t comma = kNone;
    if (!last) comma = s.text.find(',', it.end);
    else if (const auto c = std::ranges::find_if(s.commas, [&](size_t x) { return x >= it.end && x < close; }); c != s.commas.end()) comma = *c;
    else if (n > 0) comma = s.text.find(',', all[n - 1].end);
    from = it.key, to = it.end;
    if (comma != kNone && comma >= to) t.erase(comma, 1);
    while (from > 0 && (t[from - 1] == ' ' || t[from - 1] == '\t')) --from;
    if (from > 0 && t[from - 1] == '\n') {
        --from;
        if (from > 0 && t[from - 1] == '\r') --from;
    }
    t.erase(from, to - from);
    if (comma != kNone && comma < from) t.erase(comma, 1);
}

}  // namespace

std::string blanked(std::string_view text) { return strict(text).text; }

bool items_of(std::string_view text, size_t open, std::vector<Item>* out, size_t* close) { return items(strict(text).text, open, out, close); }

size_t root_at(std::string_view text) {
    const std::string t = blanked(text);
    const size_t at = skip_space(t, 0);
    return at < t.size() ? at : kNone;
}

size_t member_at(std::string_view text, size_t open, std::string_view key) {
    std::vector<Item> all;
    size_t close = 0;
    if (open >= text.size() || text[open] != '{' || !items_of(text, open, &all, &close)) return kNone;
    for (const Item& it : all)
        if (it.name == key) return it.value;
    return kNone;
}

size_t element_at(std::string_view text, size_t open, std::string_view key, std::string_view is) {
    const std::string t = blanked(text);
    std::vector<Item> all, members;
    size_t close = 0;
    if (open >= t.size() || t[open] != '[' || !items(t, open, &all, &close)) return kNone;
    for (const Item& it : all) {
        if (t[it.value] != '{' || !items(t, it.value, &members, &close)) continue;
        for (const Item& m : members)
            if (m.name == key && t[m.value] == '"' && string_at(t, m.value, m.end) == is) return it.value;
    }
    return kNone;
}

std::string indent_at(std::string_view t, size_t i, bool* alone) {
    size_t s = i;
    while (s > 0 && (t[s - 1] == ' ' || t[s - 1] == '\t')) --s;
    if (alone) *alone = s == 0 || t[s - 1] == '\n';
    return std::string(t.substr(s, i - s));
}

bool set_member(std::string& t, size_t open, std::string_view key, std::string_view value) {
    std::vector<Item> all;
    size_t close = 0;
    if (open >= t.size() || t[open] != '{' || !items_of(t, open, &all, &close)) return false;
    for (const Item& it : all)
        if (it.name == key) {
            t.replace(it.value, it.end - it.value, as_lines_of(t, moved_in(value, indent_at(t, it.key))));
            return true;
        }
    return put_last(t, open, quoted(key) + ": " + std::string(value));
}

bool remove_member(std::string& t, size_t open, std::string_view key) {
    const Strict s = strict(t);
    std::vector<Item> all;
    size_t close = 0;
    if (open >= t.size() || t[open] != '{' || !items(s.text, open, &all, &close)) return false;
    for (size_t n = 0; n < all.size(); ++n)
        if (all[n].name == key) return take_out(t, s, all, n, open, close), true;
    return true;
}

bool add_element(std::string& t, size_t open, std::string_view value) { return open < t.size() && t[open] == '[' && put_last(t, open, value); }

bool remove_element(std::string& t, size_t open, size_t at) {
    const Strict s = strict(t);
    std::vector<Item> all;
    size_t close = 0;
    if (open >= t.size() || t[open] != '[' || !items(s.text, open, &all, &close)) return false;
    for (size_t n = 0; n < all.size(); ++n)
        if (all[n].value == at) return take_out(t, s, all, n, open, close), true;
    return false;
}

std::string one_line(Value v) {
    std::string out;
    if (v.is_object() && v.size()) {
        for (const Value m : v) out += (out.empty() ? "{ " : ", ") + quoted(m.key()) + ": " + one_line(m);
        return out + " }";
    }
    if (v.is_array() && v.size()) {
        for (const Value m : v) out += (out.empty() ? "[" : ", ") + one_line(m);
        return out + "]";
    }
    dump(out, v);
    return out;
}

bool change_object(std::string& t, size_t open, Value was, Value now) {
    for (const Value m : was)
        if (!now[m.key()].exists() && !remove_member(t, open, m.key())) return false;
    for (const Value m : now) {
        const Value old = was[m.key()];
        const std::string value = one_line(m);
        if (old.exists() && one_line(old) == value) continue;
        const size_t at = member_at(t, open, m.key());
        if (old.is_object() && m.is_object() && at != kNone && t[at] == '{') {
            if (!change_object(t, at, old, m)) return false;
        } else if (!set_member(t, open, m.key(), value)) {
            return false;
        }
    }
    return true;
}

}  // namespace blit::json
