// The fields of a C++ class and the getters and setters they lack
// (accessors.hpp): its members told apart by their words (signatures.hpp's),
// each field's type read, and where in the class the new ones go.
#include "accessors.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};

bool upper(char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; }
bool lower(char c) { return std::islower(static_cast<unsigned char>(c)) != 0; }
bool digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

template <size_t N>
bool among(std::string_view w, const std::string_view (&list)[N]) {
    return std::ranges::find(list, w) != std::end(list);
}

constexpr std::string_view kStorage[] = {"static", "inline", "constexpr", "constinit", "mutable", "thread_local", "register", "__extension__"};
constexpr std::string_view kSmall[] = {"void", "bool", "char", "wchar_t", "char8_t", "char16_t", "char32_t", "short", "int", "long", "signed", "unsigned", "float", "double", "__int128", "_Bool"};
// Types as cheap to copy as a number, by their last word (and any that ends in _t).
constexpr std::string_view kCheap[] = {"byte", "string_view", "wstring_view", "u8string_view", "span", "u8", "u16", "u32", "u64", "i8", "i16", "i32", "i64", "f32", "f64", "s8", "s16", "s32", "s64", "usize", "isize"};
// Types that are moved, not copied.
constexpr std::string_view kMoved[] = {"unique_ptr", "thread", "jthread", "future", "promise", "packaged_task", "unique_lock", "move_only_function", "ifstream", "ofstream", "fstream"};
// Types that are neither.
constexpr std::string_view kFixed[] = {"mutex", "recursive_mutex", "shared_mutex", "timed_mutex", "recursive_timed_mutex", "shared_timed_mutex", "condition_variable", "condition_variable_any", "once_flag", "latch", "barrier", "counting_semaphore", "binary_semaphore", "stop_callback"};

bool all_capitals(std::string_view w) {
    return w.size() > 1 && std::ranges::none_of(w, lower) && std::ranges::any_of(w, upper);
}

// How a class names its functions: item_count, itemCount, ItemCount.
enum class Style : u8 { kSnake, kCamel, kPascal };

// "itemCount", "item_count" and "HTTPPort" as words.
std::vector<std::string> words_of(std::string_view s) {
    std::vector<std::string> out;
    std::string w;
    const auto end = [&] {
        if (!w.empty()) out.push_back(std::exchange(w, {}));
    };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '_') {
            end();
            continue;
        }
        if (upper(s[i]) && i && (!upper(s[i - 1]) || (i + 1 < s.size() && lower(s[i + 1])))) end();
        w += s[i];
    }
    end();
    return out;
}

std::string lowered(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string in_style(const std::vector<std::string>& words, Style style) {
    std::string out;
    for (std::string w : words) {
        if (style == Style::kSnake) out += (out.empty() ? "" : "_") + lowered(std::move(w));
        else if (style == Style::kCamel && out.empty()) out = lowered(std::move(w));
        else w[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(w[0]))), out += w;
    }
    return out;
}

std::string named(std::string_view verb, const std::vector<std::string>& words, Style style) {
    std::vector<std::string> all{std::string(verb)};
    all.insert(all.end(), words.begin(), words.end());
    return in_style(all, style);
}

// A field's name without what marks it as one: "name_", "_name", "m_name", "mName".
std::string plain_name(std::string_view f) {
    while (f.ends_with('_')) f.remove_suffix(1);
    if (f.starts_with("m_") && f.size() > 2) f.remove_prefix(2);
    else if (f.size() > 2 && f[0] == 'm' && upper(f[1]) && lower(f[2])) f.remove_prefix(1);
    while (f.starts_with('_')) f.remove_prefix(1);
    std::string out(f);
    if (!out.empty() && std::ranges::any_of(out, lower)) out[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(out[0])));
    return out;
}

struct Member {
    enum Kind : u8 { kField, kFunction, kOther, kLabel };
    Kind kind = kOther;
    size_t a = 0, b = 0;     // its tokens
    std::string_view name;   // (a function's, a type's)
    int section = 0;
};

struct Section {
    bool open = false;     // public
    size_t label = kNone;  // the ":" that began it (none: the class's start)
};

struct FieldType {
    std::string text;       // as a getter's or a setter's value has it
    bool shared = false;    // static
    bool constant = false;  // no setter
    bool by_value = false;
    bool moved = false;
    std::set<std::string, std::less<>> words;
};

class ClassReader {
public:
    ClassReader(std::string_view text, const SigScope& s, std::string_view unit) : t_(text), s_(s), unit_(unit) {
        k_ = sig_tokens(text, s.inside);
        const size_t cut = s.name.rfind("::");
        own_ = s.name.substr(cut == std::string::npos ? 0 : cut + 2);
        own_ = own_.substr(0, own_.find('<'));
        without_attributes();
    }

    void run(AccessorClass* out) {
        sections_.push_back({!private_at_first(), kNone});
        for (size_t i = 0; i < k_.size();) i = std::max(member(i), i + 1);
        enums();
        manner();
        out->name = s_.name;
        for (const Member& m : members_)
            if (m.kind == Member::kField) fields(m, out);
        place(out);
    }

private:
    std::string_view w(size_t i) const { return i < k_.size() ? t_.substr(k_[i].a, k_[i].b - k_[i].a) : std::string_view(); }
    bool is(size_t i, std::string_view s) const { return i < k_.size() && k_[i].kind != SigToken::kString && w(i) == s; }
    bool word(size_t i) const { return i < k_.size() && k_[i].kind == SigToken::kName; }
    bool new_line(size_t i) const { return i > 0 && i < k_.size() && t_.substr(k_[i - 1].b, k_[i].a - k_[i - 1].b).contains('\n'); }

    // Past the bracket that shuts the one at i.
    size_t past(size_t i) const {
        int depth = 0;
        for (size_t j = i; j < k_.size(); ++j) {
            if (k_[j].kind != SigToken::kMark) continue;
            const char c = t_[k_[j].a];
            if (k_[j].b - k_[j].a != 1) continue;
            if (c == '(' || c == '[' || c == '{') ++depth;
            else if ((c == ')' || c == ']' || c == '}') && --depth == 0) return j + 1;
        }
        return k_.size();
    }
    // Past the ">" of the "<" at i (kNone: it is no bracket).
    size_t past_angle(size_t i) const {
        int depth = 0;
        for (size_t j = i; j < k_.size(); ++j) {
            if (is(j, "(") || is(j, "[") || is(j, "{")) {
                j = past(j) - 1;
            } else if (is(j, "<")) {
                ++depth;
            } else if (is(j, ">")) {
                if (--depth == 0) return j + 1;
            } else if (is(j, ";") || is(j, ")") || is(j, "}")) {
                return kNone;
            }
        }
        return kNone;
    }

    void without_attributes() {
        std::vector<SigToken> keep;
        for (size_t i = 0; i < k_.size();) {
            const bool attribute = is(i, "[") && is(i + 1, "[");
            if (attribute || ((is(i, "alignas") || is(i, "_Alignas") || is(i, "__attribute__") || is(i, "__declspec")) && is(i + 1, "("))) i = past(attribute ? i : i + 1);
            else keep.push_back(k_[i++]);
        }
        k_ = std::move(keep);
    }

    // Whether what comes before the first label is private: a class, not a struct or a union.
    bool private_at_first() {
        const u64 brace = s_.inside.a ? s_.inside.a - 1 : 0;
        const u64 far = brace > 4000 ? brace - 4000 : 0;
        u64 from = far;
        std::string_view kind;
        const std::vector<SigToken> head = sig_tokens(t_, {far, brace});
        int angles = 0;
        for (const SigToken& k : head) {
            const std::string_view x = t_.substr(k.a, k.b - k.a);
            if (x == ";" || x == "{" || x == "}") kind = {}, angles = 0, from = k.b;
            else if (x == "<") ++angles;
            else if (x == ">") --angles;
            else if (angles <= 0 && kind.empty() && (x == "class" || x == "struct" || x == "union")) kind = x, from = k.a;
        }
        head_ = from;
        return kind == "class";
    }

    size_t label(size_t i) {
        const bool access = is(i, "public") || is(i, "private") || is(i, "protected"), qt = is(i, "signals") || is(i, "Q_SIGNALS");
        if (!access && !qt) return kNone;
        const size_t colon = is(i + 1, ":") ? i + 1 : access && word(i + 1) && is(i + 2, ":") ? i + 2 : kNone;  // (public slots:)
        if (colon == kNone) return kNone;
        sections_.push_back({is(i, "public") && colon == i + 1, colon});
        members_.push_back({Member::kLabel, i, colon + 1, {}, static_cast<int>(sections_.size()) - 1});
        return colon + 1;
    }

    // The member at i, noted; past it.
    size_t member(size_t i) {
        if (is(i, ";")) return i + 1;
        if (const size_t to = label(i); to != kNone) return to;
        // A macro on a line of its own (Q_OBJECT, Q_PROPERTY(...)).
        if (word(i) && all_capitals(w(i))) {
            const size_t to = is(i + 1, "(") ? past(i + 1) : i + 1;
            if (new_line(to) && !is(to, "{")) return to;
        }
        Member m;
        m.a = i;
        m.section = static_cast<int>(sections_.size()) - 1;
        bool other = false;
        size_t j = i;
        while (is(j, "template") || is(j, "friend") || is(j, "typedef") || is(j, "using") || is(j, "static_assert")) {
            other = true;
            ++j;
            if (is(j, "<"))
                if (const size_t to = past_angle(j); to != kNone) j = to;
        }
        const bool type = is(j, "class") || is(j, "struct") || is(j, "union") || is(j, "enum");
        if (type) m.name = w(is(j + 1, "class") || is(j + 1, "struct") ? j + 2 : j + 1);
        bool function = false, valued = false, made = false;  // (made: a type written here)
        for (; j < k_.size(); ++j) {
            if (is(j, ";")) {
                ++j;
                break;
            }
            if (is(j, "operator") && !valued) {
                function = true;
                while (j + 1 < k_.size() && !is(j + 1, "(")) ++j;
                if (is(j + 1, "(") && is(j + 2, ")") && is(j + 3, "(")) j += 2;  // (operator())
            } else if (is(j, "=")) {
                valued = true;
            } else if (is(j, "<") && !function) {
                if (const size_t to = past_angle(j); to != kNone) j = to - 1;
            } else if (is(j, "(")) {
                if (!function && !valued) {
                    function = true;
                    if (j > i && word(j - 1)) m.name = w(j - 1);
                }
                j = past(j) - 1;
            } else if (is(j, "[")) {
                j = past(j) - 1;
            } else if (is(j, "{")) {
                const size_t to = past(j);
                j = to - 1;
                if (function && !valued && !is(to, ",") && !is(to, "{")) {  // (its body, not a value in a constructor's list)
                    j = to;
                    if (is(j, ";")) ++j;
                    break;
                }
                if (!function && !valued) (type ? made : valued) = true;
            }
        }
        m.b = std::min(j, k_.size());
        if (function) m.kind = Member::kFunction;
        else if (!other && !made && is(m.b - 1, ";") && !(type && m.b - m.a <= 3)) m.kind = Member::kField;
        members_.push_back(m);
        return m.b;
    }

    // The enums the file declares: passed by value.
    void enums() {
        const std::vector<SigToken> all = sig_tokens(t_, {0, t_.size()});
        const auto x = [&](size_t i) { return i < all.size() ? t_.substr(all[i].a, all[i].b - all[i].a) : std::string_view(); };
        for (size_t i = 0; i < all.size(); ++i)
            if (x(i) == "enum") enums_.insert(std::string(x(i + 1) == "class" || x(i + 1) == "struct" ? x(i + 2) : x(i + 1)));
    }

    // How the class names its functions, and whether its getters begin with "get".
    void manner() {
        size_t snake = 0, camel = 0, pascal = 0;
        for (const Member& m : members_) {
            if (!m.name.empty()) taken_.insert(std::string(m.name));
            if (m.kind != Member::kFunction || m.name.empty() || m.name == own_ || sig_keyword(m.name) || all_capitals(m.name)) continue;
            const std::string_view n = m.name;
            functions_.insert(std::string(n));
            if (upper(n[0])) ++pascal;
            else if (n.contains('_')) ++snake;
            else if (std::ranges::any_of(n, upper)) ++camel;
            for (const std::string_view v : {"get", "Get"})
                if (n.starts_with(v) && n.size() > 3 && (n[3] == '_' || upper(n[3]))) gets_ = true;
        }
        if (snake + camel + pascal == 0)
            for (const Member& m : members_)
                if (m.kind == Member::kField) {
                    size_t end = m.a;
                    while (end < m.b && !is(end, ";") && !is(end, "=") && !is(end, "{") && !is(end, ":") && !is(end, "[") && !is(end, ",")) ++end;
                    const std::string n = plain_name(w(end - 1));
                    if (n.contains('_')) ++snake;
                    else if (std::ranges::any_of(n, upper)) ++camel;
                }
        style_ = pascal > snake && pascal > camel ? Style::kPascal : camel > snake ? Style::kCamel : Style::kSnake;
        if (style_ == Style::kPascal) gets_ = true;  // (Color() would hide the type Color)
    }

    // A type before a name: "int n", "Node *next" where it is written so.
    static std::string spaced(const std::string& type) { return type.ends_with(" *") || type.ends_with(" &") ? type : type + " "; }

    std::string joined(const std::vector<size_t>& toks) const {
        std::string out;
        for (size_t n = 0; n < toks.size(); ++n) {
            if (n && k_[toks[n]].a > k_[toks[n - 1]].b) out += ' ';
            out += w(toks[n]);
        }
        return out;
    }

    // A field's type from its words; false: one with no getter.
    bool type_of(std::vector<size_t> toks, bool bits, FieldType* out) const {
        std::vector<size_t> top;
        for (size_t n = 0, depth = 0; n < toks.size(); ++n) {
            if (is(toks[n], "<")) ++depth;
            else if (is(toks[n], ">") && depth) --depth;
            else if (!depth) top.push_back(toks[n]);
        }
        const auto drop = [&](size_t tok) { std::erase(toks, tok), std::erase(top, tok); };
        for (const size_t i : std::vector<size_t>(top)) {
            if (is(i, "auto") || is(i, "decltype")) return false;
            if (!among(w(i), kStorage)) continue;
            out->shared = out->shared || is(i, "static");
            out->constant = out->constant || is(i, "constexpr");
            drop(i);
        }
        if (top.empty()) return false;
        while (!top.empty() && is(top.back(), "const") && top.size() > 1) out->constant = true, drop(top.back());
        const bool pointer = is(top.back(), "*"), refers = is(top.back(), "&");
        if (is(top.back(), "&&")) return false;
        if (!pointer && !refers)
            for (const size_t i : std::vector<size_t>(top)) {
                if (is(i, "const")) out->constant = true, drop(i);
                else if (is(i, "volatile")) drop(i);
            }
        if (refers) out->constant = true;
        if (toks.empty() || top.empty()) return false;
        out->text = joined(toks);
        for (const size_t i : toks) out->words.insert(std::string(w(i)));
        std::string_view last;  // (the type's own name: "unique_ptr")
        for (const size_t i : top)
            if (word(i)) last = w(i);
        if (!pointer && !refers && (among(last, kFixed) || last.starts_with("atomic"))) return false;
        out->moved = !pointer && !refers && among(last, kMoved);
        out->by_value = pointer || refers || bits || among(last, kSmall) || among(last, kCheap) || last.ends_with("_t") || enums_.contains(last);
        return true;
    }

    void fields(const Member& m, AccessorClass* out) {
        // Its declarators: "int *a = 0, b" is two.
        std::vector<std::pair<size_t, size_t>> parts;
        size_t from = m.a;
        const size_t end = m.b - 1;  // (its ";")
        for (size_t i = m.a; i < end; ++i) {
            if (is(i, "(") || is(i, "[") || is(i, "{")) i = past(i) - 1;
            else if (is(i, "<")) i = past_angle(i) == kNone ? i : past_angle(i) - 1;
            else if (is(i, ",")) parts.emplace_back(from, i), from = i + 1;
        }
        parts.emplace_back(from, end);
        std::vector<size_t> base;
        for (size_t n = 0; n < parts.size(); ++n) {
            const auto [a, b] = parts[n];
            size_t cut = b;
            for (size_t i = a; i < b && cut == b; ++i) {
                if (is(i, "<")) i = past_angle(i) == kNone ? i : past_angle(i) - 1;
                else if (is(i, "=") || is(i, "{") || is(i, ":") || is(i, "[")) cut = i;
            }
            if (cut == a || !word(cut - 1) || sig_keyword(w(cut - 1))) return;
            std::vector<size_t> type;
            for (size_t i = a; i + 1 < cut; ++i) type.push_back(i);
            if (n == 0) {
                if (type.empty()) return;
                base = type;
                while (!base.empty() && (is(base.back(), "*") || is(base.back(), "&") || (is(base.back(), "const") && base.size() > 1 && !word(base[base.size() - 2])))) base.pop_back();
            } else {
                type.insert(type.begin(), base.begin(), base.end());
            }
            one(w(cut - 1), type, is(cut, "["), is(cut, ":"), {k_[a].a, k_[b - 1].b}, out);
        }
    }

    void one(std::string_view field, const std::vector<size_t>& toks, bool array, bool bits, SigRange all, AccessorClass* out) {
        if (!seen_.insert(std::string(field)).second) return;  // (in an #if and its #else)
        FieldType type;
        const std::string plain = plain_name(field);
        const std::vector<std::string> words = words_of(plain);
        if (array || words.empty() || !type_of(toks, bits, &type)) return void(++out->had);
        const auto has = [&](std::string_view verb) {
            return std::ranges::any_of(std::initializer_list<Style>{Style::kSnake, Style::kCamel, Style::kPascal}, [&](Style s) {
                return functions_.contains(verb.empty() ? in_style(words, s) : named(verb, words, s));
            });
        };
        Accessor x;
        x.field = field;
        x.all = all;
        if (!functions_.contains(plain) && !has("") && !has("get") && !has("is") && !has("has")) {
            std::string name = in_style(words, style_);
            if (gets_ || name == field || digit(name[0]) || sig_keyword(name) || taken_.contains(name) || type.words.contains(name)) name = named("get", words, style_);
            const std::string gives = type.by_value ? type.text : "const " + type.text + "&";
            x.get = (type.shared ? "static " : "") + spaced(gives) + name + (type.shared ? "() { return " : "() const { return ") + std::string(field) + "; }";
        }
        if (!type.constant && !has("set")) {
            std::string value = plain;
            if (value == field || digit(value[0]) || sig_keyword(value)) value = field == "value" ? "new_value" : "value";
            const std::string takes = type.by_value || type.moved ? spaced(type.text) : "const " + type.text + "& ";
            x.set = std::string(type.shared ? "static " : "") + "void " + named("set", words, style_) + "(" + takes + value + ") { " + std::string(field) + " = " + (type.moved ? "std::move(" + value + ")" : value) + "; }";
        }
        if (x.get.empty() && x.set.empty()) return void(++out->had);
        out->fields.push_back(std::move(x));
    }

    // ---------------------------------------------------------------- where they go

    // The spaces that start the line of a place, when nothing else is before it there.
    std::string indent_at(u64 at, bool* first = nullptr) const {
        const size_t nl = at ? t_.rfind('\n', at - 1) : std::string_view::npos;
        const u64 from = nl == std::string_view::npos ? 0 : nl + 1;
        u64 to = from;
        while (to < t_.size() && (t_[to] == ' ' || t_[to] == '\t')) ++to;
        if (first) *first = to >= at;
        return std::string(t_.substr(from, to - from));
    }

    // Whether every #if of the class before a place is shut there.
    bool always(u64 at) const {
        int open = 0;
        for (u64 i = s_.inside.a; i < at;) {
            const u64 nl = std::min<u64>(t_.find('\n', i), at);
            std::string_view line = t_.substr(i, nl - i);
            i = nl + 1;
            const auto skip = [&] {
                while (!line.empty() && (line[0] == ' ' || line[0] == '\t')) line.remove_prefix(1);
            };
            skip();
            if (!line.starts_with('#')) continue;
            line.remove_prefix(1);
            skip();
            if (line.starts_with("if")) ++open;
            else if (line.starts_with("endif")) --open;
        }
        return open <= 0;
    }

    // After the token that ends at `end`: at its line's end, or right there
    // when more follows it on the line.
    void after(size_t next, u64 end, AccessorClass* out, const std::string& outer) const {
        const u64 following = next < k_.size() ? k_[next].a : s_.inside.b;
        const size_t nl = t_.find('\n', end);
        out->at = out->end = end;
        if (nl != std::string_view::npos && nl < following) {
            const std::string_view rest = t_.substr(end, nl - end);
            const size_t comment = rest.rfind("/*");
            if (comment == std::string_view::npos || rest.find("*/", comment) != std::string_view::npos || rest.substr(0, comment).contains("//")) {
                out->at = out->end = nl > end && t_[nl - 1] == '\r' ? nl - 1 : nl;
                return;
            }
        } else if (t_.substr(end, following - end).find_first_not_of(" \t") == std::string_view::npos) {
            out->end = following;
        }
        out->after += "\n" + (next < k_.size() ? out->indent : outer);
    }

    void place(AccessorClass* out) const {
        const std::string outer = indent_at(head_);
        std::string at_label = outer;
        out->indent = outer + std::string(unit_);
        for (const Member& m : members_) {
            bool first = false;
            const std::string here = indent_at(k_[m.a].a, &first);
            if (!first) continue;
            if (m.kind == Member::kLabel) at_label = here;
            else {
                out->indent = here;
                break;
            }
        }
        const Member* best = nullptr;
        for (const Member::Kind want : {Member::kFunction, Member::kField, Member::kLabel}) {
            for (const Member& m : members_)
                if (sections_[static_cast<size_t>(m.section)].open && (m.kind == want || (want == Member::kField && m.kind == Member::kOther)) && always(k_[m.b - 1].b)) best = &m;
            if (best) break;
        }
        if (best) {
            const u64 a = k_[best->a].a, b = k_[best->b - 1].b;
            bool first = false;
            if (const std::string here = indent_at(a, &first); first && best->kind != Member::kLabel) out->indent = here;
            const bool apart = best->kind == Member::kField || best->kind == Member::kOther || (best->kind == Member::kFunction && t_.substr(a, b - a).contains('\n'));
            out->before = apart ? "\n\n" : "\n";
            after(best->b, b, out, outer);
            return;
        }
        // A class with nothing public: before all it has.
        const bool labelled = !members_.empty() && members_[0].kind == Member::kLabel;
        const bool opened = sections_[0].open;  // (a struct with nothing in it)
        if (!opened) out->before = "\n" + at_label + "public:";
        out->before += "\n";
        if (!members_.empty() && !labelled && !opened) out->after = "\n\n" + at_label + "private:";
        else if (!members_.empty()) out->after = "\n";
        after(0, s_.inside.a, out, outer);
    }

    std::string_view t_;
    const SigScope& s_;
    std::string_view unit_;
    std::string own_;
    std::vector<SigToken> k_;
    std::vector<Member> members_;
    std::vector<Section> sections_;
    std::set<std::string, std::less<>> enums_, functions_, taken_, seen_;
    Style style_ = Style::kSnake;
    bool gets_ = false;
    u64 head_ = 0;  // where the class is declared
};

}  // namespace

bool accessors_read(std::string_view text, u64 off, std::string_view unit, AccessorClass* out) {
    *out = {};
    const SigFile f = sig_read(text);
    const SigScope* in = nullptr;
    for (const SigScope& s : f.scopes)
        if (s.is_class && s.inside.a <= off && off <= s.inside.b && (!in || s.inside.a > in->inside.a)) in = &s;
    // (On its first lines, before the brace: the class that opens next.)
    const SigScope* next = nullptr;
    for (const SigScope& s : f.scopes)
        if (s.is_class && s.inside.a > off && (!next || s.inside.a < next->inside.a)) next = &s;
    if (next) {
        const u64 brace = next->inside.a - 1;
        const std::vector<SigToken> between = sig_tokens(text, {off, brace});
        const u64 line = off ? text.rfind('\n', off - 1) + 1 : 0;  // (npos + 1: 0)
        const std::vector<SigToken> before = sig_tokens(text, {line, brace});
        const auto keyword = [&](const SigToken& k) {  // (its line, or one above)
            const std::string_view x = text.substr(k.a, k.b - k.a);
            return (x == "class" || x == "struct" || x == "union") && (k.a < off || !text.substr(off, k.a - off).contains('\n'));
        };
        const auto stops = [&](const SigToken& k) {
            const std::string_view x = text.substr(k.a, k.b - k.a);
            return x == ";" || x == "{" || x == "}";
        };
        if (std::ranges::none_of(between, stops) && std::ranges::any_of(before, keyword)) in = next;
    }
    if (!in) return false;
    ClassReader(text, *in, unit).run(out);
    return true;
}

size_t accessors_at(const AccessorClass& c, std::string_view text, u64 off) {
    for (size_t i = 0; i < c.fields.size(); ++i)
        if (c.fields[i].all.a <= off && off <= c.fields[i].all.b) return i;
    for (size_t i = 0; i < c.fields.size(); ++i) {
        const u64 a = std::min(off, c.fields[i].all.a), b = std::max(off, c.fields[i].all.a);
        if (b <= text.size() && !text.substr(a, b - a).contains('\n')) return i;
    }
    return kNone;
}

PlanEdit accessors_write(const AccessorClass& c, const std::vector<AccessorPick>& picks, std::string_view newline) {
    std::string all = c.before;
    bool any = false;
    for (const AccessorPick& p : picks) {
        if (p.field >= c.fields.size()) continue;
        const Accessor& x = c.fields[p.field];
        for (const std::string* const line : {p.get ? &x.get : nullptr, p.set ? &x.set : nullptr}) {
            if (!line || line->empty()) continue;
            all += (any ? "\n" : "") + c.indent + *line;
            any = true;
        }
    }
    if (!any) return {c.at, c.at, {}, 0};
    all += c.after;
    PlanEdit e{c.at, c.end, {}, 0};
    for (const char ch : all) ch == '\n' ? e.text += newline : e.text += ch;
    return e;
}

}  // namespace blit
