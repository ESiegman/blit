// "Search the documentation": what is typed scored against names and
// passages, and the sources' answers made one list (docsearch.hpp).
#include "docsearch.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <utility>

#include "json.hpp"

namespace blit {

namespace {

constexpr const char* kNames[kDocSources] = {"docsets", "man pages", "PDFs", "project", "notes"};
constexpr const char* kUnder = " \xE2\x80\xBA ";  // (›)

bool alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) || (c & 0x80); }
bool digit(char c) { return c >= '0' && c <= '9'; }
char low(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Where a word starts in a text as a word does (no letter or digit just
// before it, where it starts with one), from `at` on.
size_t word_at(std::string_view text, std::string_view w, size_t at = 0) {
    for (at = text.find(w, at); at != std::string_view::npos; at = text.find(w, at + 1))
        if (at == 0 || !alnum(w[0]) || !alnum(text[at - 1])) return at;
    return at;
}
bool has_all(std::string_view text, const DocWords& w) {
    return std::ranges::all_of(w.words, [&](const std::string& x) { return word_at(text, x) != std::string_view::npos; });
}

// One word in a name: how well (-1: not in it).
int word_score(std::string_view name, std::string_view w) {
    // (Without what stands in brackets at its end: printf(3), main().)
    std::string_view base = name;
    if (base.ends_with(')'))
        if (const size_t open = base.rfind('('); open != std::string_view::npos && open > 0) base = base.substr(0, open);
    const int longer = static_cast<int>(std::min<size_t>(30, (base.size() > w.size() ? base.size() - w.size() : 0) / 2));
    if (w == name || w == base) return 1000;
    size_t last = 0;  // (its last part: after a "::", a ".", a "/" or a space)
    for (size_t i = 0; i + 1 < base.size(); ++i)
        if (base[i] == ':' || base[i] == '.' || base[i] == '/' || base[i] == ' ' || base[i] == '#') last = i + 1;
    if (w == base.substr(last)) return 950 - longer;
    int best = -1;
    for (size_t at = name.find(w); at != std::string_view::npos; at = name.find(w, at + 1)) {
        const bool starts = at == 0 || !alnum(w[0]) || !alnum(name[at - 1]);
        const bool ends = at + w.size() >= name.size() || !alnum(name[at + w.size()]);
        const bool joined = (at > 0 && name[at - 1] == '_') || (at + w.size() < name.size() && name[at + w.size()] == '_');
        best = std::max(best, (starts && ends && !joined ? 860 : at == last ? 800 : starts ? (joined && at > 0 ? 600 : 700) : 400) - longer);
    }
    return best;
}

}  // namespace

const char* doc_source_name(DocSource s) { return kNames[static_cast<size_t>(s)]; }

bool doc_source_of(std::string_view name, DocSource* s) {
    const std::string n = doc_lower(name);
    for (size_t i = 0; i < kDocSources; ++i)
        if (n == doc_lower(kNames[i])) return *s = static_cast<DocSource>(i), true;
    return false;
}

const std::string& DocWords::longest() const {
    static const std::string none;
    const auto it = std::ranges::max_element(words, {}, &std::string::size);
    return it == words.end() ? none : *it;
}

std::string doc_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = low(c);
    return out;
}

DocWords doc_words(std::string_view typed) {
    DocWords w;
    std::string one;
    const auto take = [&] {
        if (one.empty()) return;
        w.all += (w.all.empty() ? "" : " ") + one;
        if (std::ranges::find(w.words, one) == w.words.end()) w.words.push_back(one);
        one.clear();
    };
    for (const char c : typed) {
        if (c == ' ' || c == '\t' || c == '"') take();
        else one += low(c);
    }
    take();
    return w;
}

int doc_name_score(std::string_view name, std::string_view beside, const DocWords& w) {
    if (w.empty()) return 0;
    if (w.words.size() > 1 && name == w.all) return 1000;
    int worst = 1000, less = 0;
    bool named = false;
    for (const std::string& x : w.words) {
        if (const int s = word_score(name, x); s >= 0) worst = std::min(worst, s), named = true;
        else if (word_at(beside, x) != std::string_view::npos) less += 40;
        else return -1;
    }
    return named ? std::max(1, worst - less) : kDocBeside;
}

// -------------------------------------------------------------------- names

u32 DocNames::add_set(std::string where, std::string path, std::string lang) {
    Set s{std::move(where), std::move(path), std::move(lang), {}};
    s.lower = doc_lower(s.where);
    sets_.push_back(std::move(s));
    return static_cast<u32>(sets_.size() - 1);
}

void DocNames::add(u32 set, std::string_view name, std::string_view kind, std::string_view page, int less) {
    if (name.empty() || text_.size() + name.size() + kind.size() + page.size() > ~u32{0}) return;
    entries_.push_back({static_cast<u32>(text_.size()), static_cast<u32>(lower_.size()), static_cast<u32>(name.size()), static_cast<u32>(kind.size()), static_cast<u32>(page.size()), set, less});
    text_.append(name).append(kind).append(page);
    for (const char c : name) lower_ += low(c);
}

std::vector<DocHit> DocNames::find(DocSource from, const DocWords& w, std::string_view lang, size_t most) const {
    std::vector<std::pair<int, u32>> found;  // (the score, the entry)
    for (u32 i = 0; i < entries_.size(); ++i) {
        const Entry& e = entries_[i];
        const Set& s = sets_[e.set];
        int score = doc_name_score(std::string_view(lower_).substr(e.low, e.name), {}, w);
        if (score < 0) {  // (seldom: a word of its kind or its set, "vector c++")
            std::string beside = s.lower + " ";
            for (const char c : std::string_view(text_).substr(e.at + e.name, e.kind)) beside += low(c);
            score = doc_name_score(std::string_view(lower_).substr(e.low, e.name), beside, w);
            if (score < 0) continue;
        }
        // (A set of another language than the front file's: after its own.)
        found.emplace_back(score - e.less - (!lang.empty() && !s.lang.empty() && s.lang != lang ? 25 : 0), i);
    }
    const auto better = [&](const std::pair<int, u32>& a, const std::pair<int, u32>& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; };
    if (found.size() > most) std::ranges::nth_element(found, found.begin() + static_cast<std::ptrdiff_t>(most), better), found.resize(most);
    std::ranges::sort(found, better);
    std::vector<DocHit> out;
    out.reserve(found.size());
    for (const auto& [score, i] : found) {
        const Entry& e = entries_[i];
        const std::string_view all = std::string_view(text_).substr(e.at);
        DocHit h;
        h.from = from;
        h.score = score;
        h.title = all.substr(0, e.name);
        h.about = all.substr(e.name, e.kind);
        h.page = all.substr(size_t{e.name} + e.kind, e.page);
        h.where = sets_[e.set].where;
        h.path = sets_[e.set].path;
        out.push_back(std::move(h));
    }
    return out;
}

std::string doc_set_language(std::string_view name) {
    // (A set's first word, without its version: "cpp~20", "Python 3".)
    std::string n = doc_lower(name.substr(0, name.find_first_of(" ~_-")));
    while (!n.empty() && (digit(n.back()) || n.back() == '.')) n.pop_back();
    static constexpr std::pair<std::string_view, std::string_view> kSets[] = {
        {"c", "c"}, {"c++", "cpp"}, {"cpp", "cpp"}, {"cppreference", "cpp"}, {"python", "python"}, {"javascript", "javascript"}, {"typescript", "typescript"},
        {"rust", "rust"}, {"go", "go"}, {"lua", "lua"}, {"bash", "bash"}, {"perl", "perl"}, {"ruby", "ruby"}, {"java", "java"}, {"openjdk", "java"},
        {"html", "html"}, {"css", "css"}, {"sqlite", "sql"}, {"postgresql", "sql"}, {"cmake", "cmake"}, {"zig", "zig"}, {"julia", "julia"},
    };
    for (const auto& [set, lang] : kSets)
        if (n == set) return std::string(lang);
    return {};
}

std::vector<std::string> man_page_names(std::string_view listed) {
    std::vector<std::string> names;
    while (!listed.empty()) {
        const size_t nl = listed.find('\n');
        std::string_view f = listed.substr(0, nl);
        listed = nl == std::string_view::npos ? std::string_view{} : listed.substr(nl + 1);
        for (const std::string_view ext : {".gz", ".bz2", ".xz", ".zst"})
            if (f.ends_with(ext)) f.remove_suffix(ext.size());
        const size_t dot = f.rfind('.');
        if (dot == std::string_view::npos || dot == 0 || dot + 1 >= f.size()) continue;
        names.push_back(std::string(f.substr(0, dot)) + "(" + std::string(f.substr(dot + 1)) + ")");
    }
    std::ranges::sort(names);
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

int man_page_less(std::string_view page, std::string_view lang) {
    const bool c = lang == "c" || lang == "cpp" || lang == "cuda" || lang == "objc" || lang == "objcpp" || lang == "hip";
    const std::string_view order = c ? "321" : "18";
    const size_t open = page.rfind('(');
    if (page.empty() || open == std::string_view::npos || open + 1 >= page.size()) return 200;
    const size_t at = order.find(page[open + 1]);
    const bool own = open + 3 < page.size();
    // (Small letters before capitals: abort(3) before AllPlanes(3).)
    const unsigned char first = static_cast<unsigned char>(page[0]);
    return (std::isalpha(first) ? 0 : 200) + (own ? 25 : 0) + 6 * static_cast<int>(at == std::string_view::npos ? order.size() : at) + (std::islower(first) ? 0 : 1);
}

// ------------------------------------------------------ a project's documents

namespace {

enum class Markup : u8 { kPlain, kMarkdown, kRst, kAdoc, kOrg, kWiki, kTextile };

std::string_view ending(std::string_view path) {
    const std::string_view leaf = path.substr(path.rfind('/') + 1);
    const size_t dot = leaf.rfind('.');
    return dot == std::string_view::npos || dot == 0 ? std::string_view{} : leaf.substr(dot);
}

Markup markup_of(std::string_view path) {
    const std::string e = doc_lower(ending(path));
    if (e == ".md" || e == ".markdown" || e == ".mdx" || e == ".mkd") return Markup::kMarkdown;
    if (e == ".rst" || e == ".rest") return Markup::kRst;
    if (e == ".adoc" || e == ".asciidoc") return Markup::kAdoc;
    if (e == ".org") return Markup::kOrg;
    if (e == ".wiki" || e == ".mediawiki") return Markup::kWiki;
    if (e == ".textile") return Markup::kTextile;
    return Markup::kPlain;
}

// A heading's depth where `line` is one marked at its start (0: none), and its words.
int marked_heading(Markup m, std::string_view line, std::string_view* words) {
    const auto run = [&](char c, size_t most) {
        size_t n = 0;
        while (n < line.size() && line[n] == c) ++n;
        return n && n <= most && n < line.size() && (line[n] == ' ' || line[n] == '\t') ? n : 0;
    };
    size_t n = 0;
    switch (m) {
    case Markup::kMarkdown: n = run('#', 6); break;
    case Markup::kAdoc: n = run('=', 6); break;
    case Markup::kOrg: n = run('*', 8); break;
    case Markup::kWiki: {
        size_t k = 0;
        while (k < line.size() && line[k] == '=') ++k;
        const std::string_view t = trimmed(line);
        if (!k || k > 6 || t.size() <= 2 * k || t.substr(t.size() - k).find_first_not_of('=') != std::string_view::npos) return 0;
        *words = trimmed(t.substr(k, t.size() - 2 * k));
        return static_cast<int>(k);
    }
    case Markup::kTextile:
        if (line.size() < 5 || line[0] != 'h' || line[1] < '1' || line[1] > '6' || line[2] != '.' || line[3] != ' ') return 0;
        *words = trimmed(line.substr(4));
        return line[1] - '0';
    case Markup::kPlain:
    case Markup::kRst: return 0;
    }
    if (!n) return 0;
    std::string_view t = trimmed(line.substr(n));
    if (m == Markup::kMarkdown)  // ("## Title ##")
        while (t.ends_with('#')) t.remove_suffix(1);
    *words = trimmed(t);
    return static_cast<int>(n);
}

// The character a line is made of alone, as a heading is underlined ('\0': it is not).
char underline(std::string_view line) {
    line = trimmed(line);
    if (line.size() < 2 || std::string_view("=-~^\"'`#*+.:_").find(line[0]) == std::string_view::npos || line.find_first_not_of(line[0]) != std::string_view::npos) return '\0';
    return line[0];
}

}  // namespace

bool doc_file(std::string_view path) {
    if (markup_of(path) != Markup::kPlain) return true;
    const std::string_view leaf = path.substr(path.rfind('/') + 1);
    const std::string name = doc_lower(leaf.substr(0, leaf.size() - ending(leaf).size())), e = doc_lower(ending(leaf));
    if (e == ".txt") return name != "cmakelists" && name.find("requirements") == std::string::npos;
    static constexpr std::string_view kNamed[] = {"readme", "install", "changelog", "changes", "news", "contributing", "hacking", "todo", "authors", "history", "building", "usage"};
    return e.empty() && std::ranges::find(kNamed, std::string_view(name)) != std::end(kNamed);
}

std::shared_ptr<const DocText> doc_text(std::string path, std::string text, int less) {
    auto d = std::make_shared<DocText>();
    const Markup m = markup_of(path);
    d->path = std::move(path);
    d->text = std::move(text);
    d->lower = doc_lower(d->text);
    d->less = less;
    const std::string_view t = d->text;
    d->sections.push_back({0, 0, t.size(), {}, 0});
    if (m == Markup::kPlain) return d;
    std::vector<std::pair<int, std::string>> under;  // (the headings it is in: depth, words)
    std::string levels;                              // (reStructuredText: its underlines, in the order they come)
    char fence = '\0';
    std::string_view before;
    size_t before_at = 0;
    const auto heading = [&](int depth, std::string_view words, u32 line, size_t at) {
        if (words.empty()) return;
        while (!under.empty() && under.back().first >= depth) under.pop_back();
        DocText::Section s{line, at, t.size(), {}, 0};
        for (const auto& [_, w] : under) s.heading += w + kUnder;
        s.own = s.heading.size();
        s.heading += words;
        under.emplace_back(depth, std::string(words));
        d->sections.back().to = at;
        d->sections.push_back(std::move(s));
    };
    u32 n = 0;
    for (size_t at = 0; at < t.size(); ++n) {
        const size_t nl = std::min(t.find('\n', at), t.size());
        const std::string_view line = t.substr(at, nl - at);
        const std::string_view lead = trimmed(line);
        // (A block of code has no headings: "# a comment" in it is one.)
        const bool org_block = m == Markup::kOrg && (doc_lower(lead).starts_with("#+begin") || doc_lower(lead).starts_with("#+end"));
        const bool md_fence = m == Markup::kMarkdown && (lead.starts_with("```") || lead.starts_with("~~~"));
        const bool adoc_fence = m == Markup::kAdoc && (lead == "----" || lead == "....");
        if (org_block || md_fence || adoc_fence) {
            const char c = org_block ? 'o' : lead[0];
            fence = !fence ? c : fence == c ? '\0' : fence;
        } else if (!fence) {
            std::string_view words;
            if (const int depth = marked_heading(m, line, &words)) {
                heading(depth, words, n, at);
            } else if (const char c = m == Markup::kMarkdown || m == Markup::kRst ? underline(line) : '\0'; c && n && !trimmed(before).empty() && !underline(before)) {
                const std::string_view title = trimmed(before);
                if (m == Markup::kRst) {
                    if (lead.size() + 1 >= title.size() && before[0] != ' ') {
                        if (levels.find(c) == std::string::npos) levels += c;
                        heading(static_cast<int>(levels.find(c)) + 1, title, n - 1, before_at);
                    }
                } else if ((c == '=' || (c == '-' && title.find('|') == std::string_view::npos && !title.starts_with("- "))) && line[0] != ' ' && (d->sections.size() == 1 || d->sections.back().line + 1 != n)) {
                    heading(c == '=' ? 1 : 2, title, n - 1, before_at);
                }
            }
        }
        before = line;
        before_at = at;
        at = nl + 1;
    }
    return d;
}

std::string doc_line_shown(std::string_view line, size_t at, size_t most) {
    size_t from = 0, to = line.size();
    while (from < to && (line[from] == ' ' || line[from] == '\t')) ++from;
    while (to > from && (line[to - 1] == ' ' || line[to - 1] == '\t' || line[to - 1] == '\r')) --to;
    at = std::clamp(at, from, to);
    const auto edge = [&](size_t i) {  // (not in the middle of a letter)
        while (i < line.size() && i > 0 && (line[i] & 0xC0) == 0x80) ++i;
        return i;
    };
    bool cut = false;
    if (to - from > most && at - from > 40) {  // (what was found near the start, a few words before it)
        size_t back = at - 40;
        if (const size_t sp = line.find(' ', back); sp != std::string_view::npos && sp < at) back = sp + 1;
        from = edge(back);
        cut = true;
    }
    std::string out = cut ? "\xE2\x80\xA6" : "";
    if (to - from > most) out += std::string(line.substr(from, edge(from + most) - from)) + "\xE2\x80\xA6";
    else out += line.substr(from, to - from);
    for (char& c : out)
        if (static_cast<unsigned char>(c) < ' ') c = ' ';
    return out;
}

void doc_text_find(const DocText& d, const DocWords& w, std::vector<DocHit>* out) {
    const std::string name = doc_lower(d.path);
    const auto hit = [&](int score) {
        DocHit h;
        h.from = DocSource::kProject;
        h.score = score - d.less;
        h.title = h.path = d.path;
        h.where = "project";
        return h;
    };
    if (w.empty()) {
        DocHit h = hit(0);
        if (d.sections.size() > 1) h.about = d.sections[1].heading.substr(d.sections[1].own);
        out->push_back(std::move(h));
        return;
    }
    const size_t slash = name.rfind('/') + 1;  // (0: none)
    if (doc_name_score(std::string_view(name).substr(slash, name.size() - slash - ending(name).size()), std::string_view(name).substr(0, slash), w) >= 700) {
        DocHit h = hit(kDocNamed);
        if (d.sections.size() > 1) h.about = d.sections[1].heading.substr(d.sections[1].own);
        out->push_back(std::move(h));
    }
    if (!has_all(d.lower, w)) return;
    // The line with the most of the words between two places (the first of equals).
    const auto best_line = [&](size_t from, size_t to, DocHit* h) {
        size_t most = 0, line_at = from, col = 0;
        for (size_t at = from; at < to;) {
            // (Straight to the next line that has one: a long text is mostly lines with none.)
            size_t next = std::string::npos;
            for (const std::string& x : w.words) next = std::min(next, word_at(std::string_view(d.lower).substr(0, to), x, at));
            if (next == std::string::npos) break;
            const size_t start = next == 0 ? 0 : d.lower.rfind('\n', next - 1) + 1;  // (npos + 1: 0)
            const size_t end = std::min(d.lower.find('\n', next), d.lower.size());
            const std::string_view l = std::string_view(d.lower).substr(start, end - start);
            const size_t n = static_cast<size_t>(std::ranges::count_if(w.words, [&](const std::string& x) { return word_at(l, x) != std::string_view::npos; }));
            if (n > most) most = n, line_at = start, col = next - start;
            if (most == w.words.size()) break;
            at = end + 1;
        }
        const size_t end = std::min(d.text.find('\n', line_at), d.text.size());
        h->col = static_cast<u32>(col);
        h->about = doc_line_shown(std::string_view(d.text).substr(line_at, end - line_at), col);
        return line_at;
    };
    const auto placed = [&](DocHit h, u32 line) {
        h.line = line;
        h.title += ":" + std::to_string(line + 1);
        out->push_back(std::move(h));
    };
    std::vector<std::pair<int, const DocText::Section*>> found;
    for (const DocText::Section& s : d.sections) {
        const std::string head = doc_lower(s.heading);
        const std::string_view own = std::string_view(head).substr(s.own);
        int score = -1;
        if (!own.empty() && own == w.all) score = kDocHeadingIs;
        else if (!own.empty() && has_all(own, w)) score = kDocHeading - static_cast<int>(std::min<size_t>(30, own.size() / 4));
        else {
            const std::string_view body = std::string_view(d.lower).substr(s.from, s.to - s.from);
            bool all = true, any = false;
            for (const std::string& x : w.words) {
                const bool in = word_at(body, x) != std::string_view::npos;
                any |= in;
                all &= in || word_at(head, x) != std::string_view::npos;
            }
            if (all && any) {
                size_t times = 0;  // (a section that says it again and again is about it)
                for (size_t at = 0; times < 10 && (at = word_at(body, w.longest(), at)) != std::string_view::npos; ++at) ++times;
                score = kDocText + static_cast<int>(times);
            }
        }
        if (score >= 0) found.emplace_back(score, &s);
    }
    std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return a.first > b.first; });
    if (found.size() > 3) found.resize(3);
    for (const auto& [score, s] : found) {
        DocHit h = hit(score);
        // (Its text's line rather than its heading's, which the row says anyway.)
        const size_t body = s->heading.empty() ? s->from : std::min(d.lower.find('\n', s->from), s->to);
        const bool in_body = std::ranges::any_of(w.words, [&](const std::string& x) { return word_at(std::string_view(d.lower).substr(0, s->to), x, body) != std::string_view::npos; });
        const size_t at = best_line(in_body ? body : s->from, s->to, &h);
        const u32 line = s->line + static_cast<u32>(std::count(d.text.begin() + static_cast<std::ptrdiff_t>(s->from), d.text.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
        if (score > kDocNamed - 100) h.about = s->heading, h.col = 0;
        else if (!s->heading.empty() && line != s->line) h.about = s->heading.substr(s->own) + kUnder + h.about;
        placed(std::move(h), score > kDocNamed - 100 ? s->line : line);
    }
    if (found.empty()) {  // (the words are in it, though not together)
        DocHit h = hit(kDocSpread);
        const size_t at = best_line(0, d.text.size(), &h);
        placed(std::move(h), static_cast<u32>(std::count(d.text.begin(), d.text.begin() + static_cast<std::ptrdiff_t>(at), '\n')));
    }
}

// ------------------------------------------------------------------ the list

void doc_best(std::vector<DocHit>* hits, size_t most) {
    std::ranges::stable_sort(*hits, [](const DocHit& a, const DocHit& b) { return a.score > b.score; });
    if (hits->size() > most) hits->resize(most);
}

std::vector<DocHit> doc_merged(const std::array<std::vector<DocHit>, kDocSources>& from, size_t most) {
    struct At {
        int score;
        const DocHit* hit;
    };
    std::vector<At> all;
    for (const std::vector<DocHit>& hits : from)
        for (size_t i = 0; i < hits.size(); ++i) all.push_back({hits[i].score - 12 * static_cast<int>(std::min<size_t>(i, 40)), &hits[i]});
    std::ranges::stable_sort(all, [](const At& a, const At& b) { return a.score > b.score; });
    std::vector<DocHit> out;
    for (size_t i = 0; i < all.size() && i < most; ++i) out.push_back(*all[i].hit);
    return out;
}

std::string doc_row(const DocHit& h) { return h.title + (h.about.empty() ? "" : (h.from == DocSource::kSets ? "  \xC2\xB7 " : "   ") + h.about); }

bool devdocs_pages(std::string_view db, std::vector<DevDocsPage>* out) {
    out->clear();
    size_t i = 0;
    auto space = [&] {
        while (i < db.size() && (db[i] == ' ' || db[i] == '\n' || db[i] == '\r' || db[i] == '\t')) ++i;
        return i < db.size();
    };
    auto next = [&](char c) { return space() && db[i] == c && ++i; };
    // A string, from its quote to its quote (false: it has no end).
    auto string = [&](size_t* from) {
        *from = i;
        if (!space() || db[i] != '"') return false;
        *from = i++;
        for (; i < db.size(); ++i) {
            if (db[i] == '\\') ++i;
            else if (db[i] == '"') return ++i, true;
        }
        return false;
    };
    if (!next('{')) return false;
    if (next('}')) return !space();
    for (;;) {
        size_t key = 0, value = 0;
        if (!string(&key)) return false;
        const std::string_view name = db.substr(key, i - key);
        if (!next(':') || !string(&value)) return false;
        DevDocsPage p;
        if (name.find('\\') == std::string_view::npos) {
            p.path = name.substr(1, name.size() - 2);
        } else {
            json::Doc doc;
            if (!doc.parse("[" + std::string(name) + "]")) return false;
            p.path = doc.root().at(0).str();
        }
        p.at = value, p.len = i - value;
        out->push_back(std::move(p));
        if (next('}')) return !space();
        if (!next(',')) return false;
    }
}

}  // namespace blit
