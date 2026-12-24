// The adapter between generated Verilog and the sources it was made from
// (hdlgen.hpp): the table of languages, and the links both ways.
#include "hdlgen.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <tuple>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

std::vector<std::string> lines_of(std::string_view s) {
    std::vector<std::string> out;
    for (size_t at = 0; at <= s.size();) {
        size_t nl = s.find('\n', at);
        if (nl == std::string_view::npos) nl = s.size();
        std::string_view l = s.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        out.emplace_back(l);
        at = nl + 1;
    }
    return out;
}

// A path with its . and .. parts worked out (another machine's: after its host).
std::string tidy(const std::string& path) {
    std::vector<std::string_view> parts;
    const std::string_view p = path;
    for (size_t at = 0; at < p.size();) {
        size_t s = p.find('/', at);
        if (s == std::string_view::npos) s = p.size();
        const std::string_view part = p.substr(at, s - at);
        if (part == ".." && !parts.empty() && !parts.back().empty() && parts.back() != "..") parts.pop_back();
        else if (part != ".") parts.push_back(part);
        at = s + 1;
    }
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + std::string(parts[i]);
    return out;
}

// Where `word` is in a line as a word of its own, from 1 (0: it is not).
u32 word_in(std::string_view line, std::string_view word) {
    if (word.empty()) return 0;
    for (size_t p = line.find(word); p != std::string_view::npos; p = line.find(word, p + 1)) {
        const size_t e = p + word.size();
        if ((p == 0 || !word_char(line[p - 1])) && (e >= line.size() || !word_char(line[e]))) return static_cast<u32>(p + 1);
    }
    return 0;
}

u32 lead_of(std::string_view line) {
    const size_t p = line.find_first_not_of(" \t");
    return p == std::string_view::npos ? 1 : static_cast<u32>(p + 1);
}

std::string_view last_part(std::string_view chain) {
    const size_t dot = chain.rfind('.');
    return dot == std::string_view::npos ? chain : chain.substr(dot + 1);
}

// A name without the number its tool put after it to tell it from another
// of that name (Counter_1, count$2); the name itself if it has none.
std::string_view undoubled(std::string_view s) {
    size_t e = s.size();
    while (e > 0 && std::isdigit(static_cast<unsigned char>(s[e - 1]))) --e;
    return e < s.size() && e > 1 && (s[e - 1] == '_' || s[e - 1] == '$') ? s.substr(0, e - 1) : s;
}

// The Verilog word at a column (from 1), an escaped name's whole.
std::string made_word(std::string_view line, u32 col) {
    if (col == 0 || col > line.size()) return {};
    size_t b = col - 1, e = b;
    if (line[b] == '\\') {
        while (e < line.size() && !std::isspace(static_cast<unsigned char>(line[e]))) ++e;
        return std::string(line.substr(b, e - b));
    }
    while (b > 0 && word_char(line[b - 1])) --b;
    while (e < line.size() && word_char(line[e])) ++e;
    return std::string(line.substr(b, e - b));
}

// Every name of a line of Verilog, in order (a port's after its dot too).
std::vector<std::string> made_words(std::string_view line) {
    std::vector<std::string> out;
    for (size_t i = 0; i < line.size();) {
        if (line.substr(i).starts_with("//")) break;
        if (line[i] == '\'' || std::isdigit(static_cast<unsigned char>(line[i]))) {
            ++i;
            while (i < line.size() && (word_char(line[i]) || line[i] == '\'')) ++i;
            continue;
        }
        if (!word_char(line[i]) && line[i] != '\\') {
            ++i;
            continue;
        }
        size_t e = i + 1;
        if (line[i] == '\\')
            while (e < line.size() && !std::isspace(static_cast<unsigned char>(line[e]))) ++e;
        else
            while (e < line.size() && word_char(line[e])) ++e;
        out.emplace_back(line.substr(i, e - i));
        i = e;
    }
    return out;
}

}  // namespace

std::vector<GenTok> gen_tokens(std::string_view s, const GenStyle& style) {
    std::vector<GenTok> out;
    u32 line = 1, col = 1, indent = 0;
    bool first = true;
    size_t i = 0;
    auto step = [&](size_t n) {
        for (; n > 0 && i < s.size(); --n, ++i) {
            if (s[i] == '\n') ++line, col = 1, indent = 0, first = true;
            else ++col;
        }
    };
    auto put = [&](GenTok::Kind kind, std::string_view text, size_t whole) {
        if (first) indent = col - 1;
        out.push_back({kind, std::string(text), line, col, indent, first});
        const u32 was = line;
        const u32 ind = indent;
        step(whole);
        if (line == was) first = false;
        else indent = ind, first = false;  // (a string of several lines: what follows it is no line's first)
    };
    while (i < s.size()) {
        const char c = s[i];
        const std::string_view rest = s.substr(i);
        if (std::isspace(static_cast<unsigned char>(c))) {
            step(1);
        } else if (!style.comment.empty() && rest.starts_with(style.comment)) {
            step(std::min(rest.find('\n'), rest.size()));
        } else if (style.blocks && rest.starts_with("/*")) {
            int deep = 0;
            do {
                if (s.substr(i).starts_with("/*")) ++deep, step(2);
                else if (s.substr(i).starts_with("*/")) --deep, step(2);
                else step(1);
            } while (deep > 0 && i < s.size());
        } else if (style.embedded && rest.starts_with("{{{")) {
            const size_t e = rest.find("}}}");
            put(GenTok::kString, {}, e == std::string_view::npos ? rest.size() : e + 3);
        } else if (style.triple && (rest.starts_with("\"\"\"") || (style.single && rest.starts_with("'''")))) {
            const size_t e = rest.find(rest.substr(0, 3), 3);
            const size_t n = e == std::string_view::npos ? rest.size() : e + 3;
            put(GenTok::kString, rest.substr(3, n < 6 ? 0 : n - 6), n);
        } else if (c == '"' || (style.single && c == '\'')) {
            size_t e = 1;
            while (e < rest.size() && rest[e] != c && rest[e] != '\n') e += rest[e] == '\\' ? 2 : 1;
            e = std::min(e, rest.size());
            put(GenTok::kString, rest.substr(1, e - 1), e < rest.size() && rest[e] == c ? e + 1 : e);
        } else if (c == '\'' && rest.size() > 3 && (rest[2] == '\'' || (rest[1] == '\\' && rest[3] == '\''))) {  // (a character: '"')
            put(GenTok::kNumber, rest.substr(0, rest[2] == '\'' ? 3 : 4), rest[2] == '\'' ? 3 : 4);
        } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            size_t e = 1;
            while (e < rest.size() && word_char(rest[e])) ++e;
            put(GenTok::kIdent, rest.substr(0, e), e);
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t e = 1;
            while (e < rest.size() && (word_char(rest[e]) || rest[e] == '\'')) ++e;
            put(GenTok::kNumber, rest.substr(0, e), e);
        } else {
            put(GenTok::kMark, rest.substr(0, 1), 1);
        }
    }
    out.push_back({GenTok::kEnd, "", line, col, 0, true});
    return out;
}

const std::vector<HdlFrontend>& hdl_frontends() {
    static const std::vector<HdlFrontend> all = {hdl_veryl(), hdl_amaranth(), hdl_spinal()};
    return all;
}

const HdlFrontend* hdl_frontend_of(std::string_view path, const std::string* text) {
    for (const HdlFrontend& f : hdl_frontends())
        for (const std::string_view end : f.endings)
            if (path.ends_with(end) && (!f.own || !text || f.own(*text))) return &f;
    return nullptr;
}

const HdlFrontend* hdl_frontend_wrote(std::string_view verilog) {
    for (const HdlFrontend& f : hdl_frontends())
        if (f.wrote(verilog)) return &f;
    return nullptr;
}

std::vector<const HdlFrontend*> hdl_frontends_in(const std::vector<std::string>& names, const std::function<std::string(const std::string&)>& read) {
    std::vector<const HdlFrontend*> out;
    for (const HdlFrontend& f : hdl_frontends())
        if (f.project(names, read)) out.push_back(&f);
    return out;
}

std::string hdl_map_path(const std::string& path, std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    const size_t nl = text.rfind('\n');
    std::string_view last = nl == std::string_view::npos ? text : text.substr(nl + 1);
    static constexpr std::string_view kSaid = "//# sourceMappingURL=";
    if (!last.starts_with(kSaid)) return {};
    last.remove_prefix(kSaid.size());
    if (last.empty() || last.starts_with("data:")) return {};
    return last[0] == '/' ? std::string(last) : tidy(path.substr(0, path.rfind('/') + 1) + std::string(last));
}

HdlGenFiles hdl_gen_files(const std::string& root, const std::vector<const HdlFrontend*>& langs, const HdlLister& list) {
    static constexpr std::string_view kSkip[] = {"node_modules", "site-packages", "dist-packages", "__pycache__", "venv"};
    HdlGenFiles out;
    std::vector<std::pair<std::string, int>> todo = {{root, 0}};
    for (size_t i = 0; i < todo.size() && i < 3000; ++i) {
        const auto [dir, depth] = todo[i];
        for (const auto& [name, folder] : list(dir)) {
            if (name.starts_with('.') || std::ranges::find(kSkip, std::string_view(name)) != std::end(kSkip)) continue;
            const std::string path = dir + "/" + name;
            if (folder) {
                if (depth < 8) todo.emplace_back(path, depth + 1);
            } else if (hdl_source_name(name)) {
                if (out.verilog.size() < 1000) out.verilog.push_back(path);
            } else if (out.originals.size() < 2000 && std::ranges::any_of(langs, [&](const HdlFrontend* f) {
                           return std::ranges::any_of(f->endings, [&](std::string_view e) { return name.ends_with(e); });
                       })) {
                out.originals.push_back(path);
            }
        }
    }
    return out;
}

const HdlModule* hdl_module_named(const HdlIndex& ix, const std::string& name) {
    auto it = ix.modules.find(name);
    if (it == ix.modules.end()) it = ix.modules.find("\\" + name);
    return it == ix.modules.end() ? nullptr : &it->second;
}

HdlOrigins::HdlOrigins(std::shared_ptr<const HdlIndex> ix, const std::vector<HdlMadeFile>& made, std::shared_ptr<const HdlTexts> originals) : ix_(std::move(ix)) {
    if (originals)
        for (const auto& [path, text] : *originals) {
            const HdlFrontend* lang = hdl_frontend_of(path, &text);
            if (!lang) continue;
            lines_[path] = lines_of(text);
            for (HdlOriginal& o : lang->read(path, text)) {
                by_name_[o.name].push_back(all_.size());
                by_file_[path].push_back(all_.size());
                all_.push_back({lang, std::move(o)});
            }
        }
    for (const HdlMadeFile& m : made) {
        const HdlFrontend* lang = hdl_frontend_wrote(m.text);
        if (!lang) continue;
        File& f = files_[m.path];
        f.lang = lang;
        f.lines = lines_of(m.text);
        f.marks = lang->marks(m.text, m.map);
        std::ranges::stable_sort(f.marks, [](const HdlMark& a, const HdlMark& b) { return a.line != b.line ? a.line < b.line : a.col < b.col; });
        const std::string& at = m.map_path.empty() ? m.path : m.map_path;
        for (const HdlMark& k : f.marks)
            if (!f.source.contains(k.from.file)) f.source[k.from.file] = resolved(k.from.file, at.substr(0, at.rfind('/') + 1));
    }
    if (!ix_) ix_ = std::make_shared<HdlIndex>();
    link_all();
    add_originals();
}

void HdlOrigins::link_all() {
    of_.clear();
    for (auto& [path, f] : files_) f.modules.clear();
    for (const auto& [name, m] : ix_->modules)
        if (const auto f = files_.find(m.at.file); f != files_.end()) f->second.modules.push_back(&m);
    for (auto& [path, f] : files_) {
        if (f.modules.empty() && !f.lines.empty()) {
            if (!f.own) {
                std::string text;
                for (const std::string& l : f.lines) text += l + "\n";
                f.own = std::make_shared<const HdlIndex>(hdl_index({{path, std::move(text)}}));
            }
            for (const auto& [name, m] : f.own->modules) f.modules.push_back(&m);
        }
        std::ranges::sort(f.modules, [](const HdlModule* a, const HdlModule* b) { return a->at.line < b->at.line; });
        for (const HdlModule* m : f.modules) link(f, *m);
    }
    for (const auto& [name, m] : ix_->modules) {
        if (files_.contains(m.at.file)) continue;
        if (lines_.contains(m.at.file)) {  // (the originals' own index)
            for (const size_t i : by_file_[m.at.file])
                if (all_[i].o.at.line == m.at.line) of_[&m] = i;
            continue;
        }
        // (Verilog that does not say who wrote it, a Veryl bundle's with no
        // map: an original of that name, its project's before it or not,
        // that declares most of the module's names)
        const size_t cut = m.name.find('_');
        const Original* o = by_name(m, m.name);
        for (size_t p = cut; !o && p != std::string::npos; p = m.name.find('_', p + 1)) o = by_name(m, std::string_view(m.name).substr(p + 1));
        if (!o || m.signals.empty()) continue;
        size_t both = 0;
        for (const auto& [sig, at] : m.signals) both += named(*o, sig, true) != nullptr;
        if (both * 2 > m.signals.size()) of_[&m] = static_cast<size_t>(o - all_.data());
    }
}

// The original of a module of a generated file: the one its own mark is in,
// else the one of its name, else the one most of its lines' marks are in.
void HdlOrigins::link(const File& f, const HdlModule& m) {
    const Original* o = nullptr;
    HdlPlace at;
    if (const HdlMark* k = mark_at(f, m.at.line, m.at.col); k && marked(f, *k, m.at.line, true, &at)) o = original_at(at.file, at.line);
    if (!o) o = by_name(m, m.name);
    if (!o) {
        const auto next = std::ranges::find_if(f.modules, [&](const HdlModule* x) { return x->at.line > m.at.line; });
        const u32 end = next == f.modules.end() ? ~0u : (*next)->at.line;
        std::map<const Original*, size_t> votes;
        for (const HdlMark& k : f.marks)
            if (k.line > m.at.line && k.line < end && marked(f, k, k.line, true, &at))
                if (const Original* in = original_at(at.file, at.line)) ++votes[in];
        size_t most = 0;
        for (const auto& [in, n] : votes)
            if (n > most) most = n, o = in;
    }
    if (o) of_[&m] = static_cast<size_t>(o - all_.data());
}

const HdlOrigins::Original* HdlOrigins::original_of(const HdlModule& m) const {
    const auto it = of_.find(&m);
    return it == of_.end() ? nullptr : &all_[it->second];
}

// The original a module of this name was made from (its number for a second
// one of the name off): the one that shares the most names, where several have it.
const HdlOrigins::Original* HdlOrigins::by_name(const HdlModule& m, std::string_view name) const {
    auto it = by_name_.find(std::string(name));
    if (it == by_name_.end()) it = by_name_.find(std::string(undoubled(name)));
    if (it == by_name_.end()) return nullptr;
    const Original* best = nullptr;
    size_t most = 0;
    for (const size_t i : it->second) {
        size_t n = all_[i].o.hardware ? 1 : 0;
        if (it->second.size() > 1)
            for (const auto& [sig, at] : m.signals) n += named(all_[i], sig, true) ? 2 : 0;
        if (!best || n > most) best = &all_[i], most = n;
    }
    return best;
}

// A file as a mark names it, as one of the originals: that path, from the
// generated file's folder where it is not whole; else the one original whose
// path ends with it (a tool run on another machine, or that says only
// `Counter.scala`). What is none of them: its path, for a library's.
std::string HdlOrigins::resolved(const std::string& written, const std::string& base) const {
    const std::string whole = written.starts_with('/') ? written : tidy(base + written);
    if (lines_.contains(whole)) return whole;
    std::string_view tail = written;
    while (tail.starts_with("../") || tail.starts_with("./")) tail.remove_prefix(tail.find('/') + 1);
    std::string found;
    for (const auto& [path, l] : lines_) {
        if (!path.ends_with(tail) || path.size() <= tail.size() || (!tail.starts_with('/') && path[path.size() - tail.size() - 1] != '/')) continue;
        if (!found.empty()) return whole;  // (two of that name: not to be told apart)
        found = path;
    }
    return found.empty() ? whole : found;
}

// The mark a place is under: the last on its line that starts at or before
// its column (the first there is with none), else one of an earlier line
// that covers it.
const HdlMark* HdlOrigins::mark_at(const File& f, u32 line, u32 col) const {
    auto it = std::ranges::upper_bound(f.marks, line, {}, &HdlMark::line);
    const HdlMark* first = nullptr;
    for (size_t left = 64; it != f.marks.begin() && left > 0;) {
        --it;
        if (it->line == line) {
            if (it->col == 0 || (col && it->col <= col)) return &*it;
            first = &*it;
            continue;
        }
        if (first) return first;
        if (it->last >= line) return &*it;
        --left;
    }
    return first;
}

// A mark's place for a line it covers. `project`: only one in the originals.
bool HdlOrigins::marked(const File& f, const HdlMark& k, u32 line, bool project, HdlPlace* out) const {
    const auto file = f.source.find(k.from.file);
    if (file == f.source.end() || (project && !lines_.contains(file->second))) return false;
    *out = {file->second, k.from.line, k.from.col};
    if (k.copied && line > k.line) out->line += line - k.line, out->col = 0;
    return true;
}

// What an original (or one it extends) declares under a generated name. Not
// `whole`: else the longest part of it that is one's (io_bus_valid: io.bus).
const HdlOriginal::Name* HdlOrigins::named(const Original& o, std::string_view made, bool whole, int deep) const {
    auto find = [&](std::string_view name) -> const HdlOriginal::Name* {
        for (const HdlOriginal::Name& n : o.o.names)
            if (n.made == name) return &n;
        if (deep < 8)
            for (const std::string& b : o.o.bases)
                if (const auto it = by_name_.find(b); it != by_name_.end())
                    for (const size_t i : it->second)
                        if (&all_[i] != &o)
                            if (const HdlOriginal::Name* n = named(all_[i], name, true, deep + 1)) return n;
        return nullptr;
    };
    if (const HdlOriginal::Name* n = find(made)) return n;
    if (const std::string_view one = undoubled(made); one != made)
        if (const HdlOriginal::Name* n = find(one)) return n;
    if (whole) return nullptr;
    const std::string_view join = o.lang->join;
    for (size_t p = made.rfind(join); p != std::string_view::npos && p > 0; p = made.rfind(join, p - 1))
        if (const HdlOriginal::Name* n = find(made.substr(0, p))) return n;
    return nullptr;
}

// What a dotted name in the source stands for, on a line: declared whole as
// that, or in the scope the line is in, the innermost first.
const HdlOriginal::Name* HdlOrigins::written(const Original& o, std::string_view chain, u32 line, int deep) const {
    const HdlOriginal::Name* best = nullptr;
    for (const HdlOriginal::Name& n : o.o.names) {
        const std::string_view w = n.written;
        const bool scoped = w.size() > chain.size() && w.ends_with(chain) && w[w.size() - chain.size() - 1] == '.' && line >= n.from && line <= n.to;
        if (scoped && (!best || best->written == chain || n.from > best->from)) best = &n;
        if (w == chain && !best) best = &n;
    }
    if (best || deep >= 8) return best;
    for (const std::string& b : o.o.bases)
        if (const auto it = by_name_.find(b); it != by_name_.end())
            for (const size_t i : it->second)
                if (&all_[i] != &o)
                    if (const HdlOriginal::Name* n = written(all_[i], chain, 0, deep + 1)) return n;
    return nullptr;
}

const HdlOrigins::Original* HdlOrigins::original_at(const std::string& file, u32 line) const {
    const auto it = by_file_.find(file);
    if (it == by_file_.end()) return nullptr;
    const Original* best = nullptr;
    for (const size_t i : it->second)
        if (const HdlOriginal& o = all_[i].o; o.at.line <= line && line <= o.last && (!best || o.at.line >= best->o.at.line)) best = &all_[i];
    return best;
}

const std::string* HdlOrigins::line_of(const std::string& file, u32 line) const {
    const auto it = lines_.find(file);
    return it == lines_.end() || line == 0 || line > it->second.size() ? nullptr : &it->second[line - 1];
}

std::string HdlOrigins::line_text(const HdlPlace& from) const {
    const std::string* l = line_of(from.file, from.line);
    return l ? l->substr(std::min<size_t>(lead_of(*l) - 1, l->size())) : std::string();
}

bool HdlOrigins::derived(const Original& o, const Original& base, int deep) const {
    if (&o == &base) return true;
    if (deep >= 8) return false;
    return std::ranges::any_of(o.o.bases, [&](const std::string& b) {
        const auto it = by_name_.find(b);
        return it != by_name_.end() && std::ranges::any_of(it->second, [&](size_t i) { return &all_[i] != &o && derived(all_[i], base, deep + 1); });
    });
}

// Where an original assigns a name, for a generated assignment nothing is
// said of: only where it does so on one line, or it is a guess.
// The one line of a module that assigns a name, as its source writes it (or, from a dot, any name that ends so).
bool HdlOrigins::assigned(const Original& o, std::string_view name, HdlPlace* at) const {
    const std::string_view mark = o.lang->assign;
    const auto it = lines_.find(o.o.at.file);
    if (mark.empty() || it == lines_.end()) return false;
    u32 found = 0;
    for (u32 l = o.o.at.line; l <= o.o.last && l <= it->second.size(); ++l) {
        const std::string_view text = it->second[l - 1];
        const size_t dot = name.starts_with('.') ? 1 : 0;
        u32 col = word_in(text, name.substr(dot));
        while (dot && col && (col < 2 || text[col - 2] != '.')) {
            const u32 next = word_in(text.substr(col), name.substr(dot));
            col = next ? col + next : 0;
        }
        if (!col) continue;
        size_t e = text.find_first_not_of(" \t", col - 1 + name.size() - dot);
        if (e == std::string_view::npos || !text.substr(e).starts_with(mark)) continue;
        if (found) return false;
        found = l, *at = {o.o.at.file, l, col};
    }
    return found != 0;
}

bool HdlOrigins::place(const HdlPlace& made, HdlPlace* from) const {
    *from = made;
    const auto fit = files_.find(made.file);
    const File* f = fit == files_.end() ? nullptr : &fit->second;
    const HdlModule* m = nullptr;
    if (f) {
        for (const HdlModule* x : f->modules)
            if (x->at.line <= made.line) m = x;
    } else {  // (one that does not say who wrote it, tied to an original by its names)
        for (const auto& [x, i] : of_)
            if (x->at.file == made.file && x->at.line <= made.line && (!m || x->at.line > m->at.line)) m = x;
        if (!m || lines_.contains(made.file)) return false;
    }
    const Original* o = m ? original_of(*m) : nullptr;
    const bool header = m && m->at.line == made.line && (made.col == 0 || made.col == m->at.col);
    const std::string_view line = f && made.line > 0 && made.line <= f->lines.size() ? std::string_view(f->lines[made.line - 1]) : std::string_view();
    std::string word = made_word(line, made.col);
    bool declared = false;
    if (m && !header) {
        auto is = [&](const HdlPlace& p) { return p.file == made.file && p.line == made.line && (made.col == 0 || p.col == made.col); };
        for (const HdlInstance& in : m->instances)
            if (is(in.at) || is(in.start)) declared = true, word = in.name;
        if (!declared) {
            if (const auto s = m->signals.find(word); s != m->signals.end() && is(s->second)) declared = true;
            else if (word.empty())
                for (const auto& [sig, at] : m->signals)
                    if (is(at)) declared = true, word = sig;
        }
    }
    const HdlOriginal::Name* n = o && !word.empty() ? named(*o, word, false) : nullptr;
    auto aim = [&](std::string_view w) {
        const std::string* l = line_of(from->file, from->line);
        if (!l || from->col) return;
        from->col = word_in(*l, w);
        if (!from->col && n) from->col = word_in(*l, last_part(n->written));
        if (!from->col) from->col = lead_of(*l);
    };
    const HdlMark* k = f ? mark_at(*f, made.line, made.col) : nullptr;
    HdlPlace at;
    // (the source edited since: its line no longer has the name, so it is looked up)
    auto moved = [&] {
        const std::string* l = line_of(at.file, at.line);
        return declared && n && l && !word_in(*l, last_part(n->written));
    };
    if (f && f->lang->exact && k && marked(*f, *k, made.line, false, &at) && !moved()) {
        *from = at;
        aim(word);
        return true;
    }
    if (header && o) return *from = o->o.at, true;
    if (declared && n) return *from = n->at, true;
    if (k && marked(*f, *k, made.line, true, &at)) {
        // (a process, said to be from where the register it writes is declared: where that is assigned)
        if (HdlPlace a; !declared && o && n && at.file == n->at.file && at.line == n->at.line && assigned(*o, n->written, &a)) return *from = a, true;
        *from = at;
        aim(n ? last_part(n->written) : std::string_view(word));
        return true;
    }
    if (o) {  // (nothing said of it: where the name it assigns is assigned, else the first name of it that is known)
        const bool assigns = !declared && line.find('=') != std::string_view::npos;
        for (const std::string& w : made_words(line)) {
            const HdlOriginal::Name* x = named(*o, w, false);
            if (assigns && assigned(*o, x ? x->written : "." + w, &at)) return *from = at, true;
            if (x) return *from = x->at, true;
        }
        return *from = o->o.at, true;
    }
    if (k && marked(*f, *k, made.line, false, &at) && at.file.find('/') != std::string::npos) return *from = at, true;  // (a library's module)
    return false;
}

bool HdlOrigins::name_place(const std::string& module, const std::string& name, HdlPlace* from) const {
    const HdlModule* m = hdl_module_named(*ix_, module);
    if (!m) return false;
    if (name.empty()) return place(m->at, from);
    auto s = m->signals.find(name);
    if (s == m->signals.end()) s = m->signals.find("\\" + name);
    if (s != m->signals.end()) return place(s->second, from);
    for (const HdlInstance& in : m->instances)
        if (in.name == name || in.name == "\\" + name) return place(in.at, from);
    return false;
}

HdlPlace HdlOrigins::said(const HdlPlace& made) const {
    const auto f = files_.find(made.file);
    const HdlMark* k = f == files_.end() || f->second.lang->exact ? nullptr : mark_at(f->second, made.line, made.col);
    return k ? k->from : HdlPlace{};
}

std::string HdlOrigins::original_here(const std::string& file, u32 line) const {
    const Original* o = original_at(file, line);
    return o ? o->o.name : std::string();
}

std::vector<const HdlModule*> HdlOrigins::made_here(const std::string& file, u32 line) const {
    std::vector<const HdlModule*> out;
    const auto it = by_file_.find(file);
    if (it == by_file_.end() || !ix_) return out;
    // (the innermost that anything was made from: a Bundle's or a helper class's lines are its module's)
    std::vector<const Original*> in;
    for (const size_t i : it->second)
        if (const HdlOriginal& o = all_[i].o; o.at.line <= line && line <= o.last) in.push_back(&all_[i]);
    std::ranges::sort(in, [](const Original* a, const Original* b) { return a->o.at.line > b->o.at.line; });
    for (const Original* o : in) {
        for (const auto& [name, m] : ix_->modules)
            if (const Original* x = original_of(m); x && derived(*x, *o)) out.push_back(&m);
        if (!out.empty()) break;
    }
    return out;
}

// The generated name of the first `upto` parts of a dotted name, or of as
// many of them as have one.
bool HdlOrigins::chain_name(const HdlModule& m, const Original& o, const std::vector<Part>& parts, size_t upto, u32 line, Named* out) const {
    const std::string join = o.lang->join;
    size_t skip = !parts.empty() && parts.size() > 1 && (parts[0].text == "self" || parts[0].text == "this") ? 1 : 0;
    for (size_t n = upto; n > skip; --n) {
        for (size_t head = n; head > skip; --head) {  // (what is declared, then the parts of it: uCounter.io.count)
            std::string chain;
            for (size_t i = skip; i < head; ++i) chain += (i > skip ? "." : "") + parts[i].text;
            const HdlOriginal::Name* d = written(o, chain, line);
            if (!d && head > skip + 1) continue;
            std::string made = d ? d->made : parts[skip].text;
            for (size_t i = head; i < n; ++i) made += join + parts[i].text;
            const bool signal = m.signals.contains(made);
            const bool instance = !signal && std::ranges::any_of(m.instances, [&](const HdlInstance& in) { return in.name == made; });
            if (!signal && !instance) continue;
            out->col = parts[skip].col, out->end = parts[n - 1].col + parts[n - 1].text.size();
            out->written.clear();
            for (size_t i = skip; i < n; ++i) out->written += (i > skip ? "." : "") + parts[i].text;
            out->made = std::move(made), out->instance = instance;
            return true;
        }
    }
    return false;
}

namespace {

// The dotted names of a line of source: each its parts' texts and columns
// (from 0). A string that is a name alone is one ("en": In(1)).
struct ChainPart {
    std::string text;
    size_t col = 0;
};
std::vector<std::vector<ChainPart>> chains_of(std::string_view text, std::string_view comment) {
    std::vector<std::vector<ChainPart>> out;
    for (size_t i = 0; i < text.size();) {
        if (!comment.empty() && text.substr(i).starts_with(comment)) break;
        const char c = text[i];
        if (c == '"' || c == '\'') {
            size_t e = i + 1;
            while (e < text.size() && text[e] != c) e += text[e] == '\\' ? 2 : 1;
            const std::string_view in = text.substr(i + 1, e > i + 1 && e <= text.size() ? e - i - 1 : 0);
            if (!in.empty() && !std::isdigit(static_cast<unsigned char>(in[0])) && std::ranges::all_of(in, word_char)) out.push_back({{std::string(in), i + 1}});
            i = std::min(e, text.size()) + 1;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            while (i < text.size() && (word_char(text[i]) || text[i] == '\'')) ++i;
            continue;
        }
        if (!word_char(c)) {
            ++i;
            continue;
        }
        std::vector<ChainPart> parts;
        for (;;) {
            size_t e = i;
            while (e < text.size() && word_char(text[e])) ++e;
            parts.push_back({std::string(text.substr(i, e - i)), i});
            i = e;
            if (i + 1 < text.size() && text[i] == '.' && word_char(text[i + 1]) && !std::isdigit(static_cast<unsigned char>(text[i + 1]))) ++i;
            else break;
        }
        out.push_back(std::move(parts));
    }
    return out;
}

}  // namespace

std::vector<HdlOrigins::Named> HdlOrigins::names(const HdlModule& m, const std::string& file, u32 line, std::string_view text) const {
    std::vector<Named> out;
    const Original* o = original_at(file, line);
    if (!o) return out;
    if (const Original* made = original_of(m); made && !derived(*made, *o)) o = made;  // (in a Bundle's or a helper's lines inside it)
    for (const std::vector<ChainPart>& c : chains_of(text, o->lang->comment)) {
        std::vector<Part> parts;
        for (const ChainPart& p : c) parts.push_back({p.text, p.col});
        Named n;
        if (chain_name(m, *o, parts, parts.size(), line, &n)) out.push_back(std::move(n));
    }
    return out;
}

bool HdlOrigins::name_at(const HdlModule& m, const std::string& file, u32 line, std::string_view text, size_t col, Named* out) const {
    const Original* o = original_at(file, line);
    if (!o) return false;
    if (const Original* made = original_of(m); made && !derived(*made, *o)) o = made;
    for (const std::vector<ChainPart>& c : chains_of(text, o->lang->comment)) {
        if (c.empty() || col < c.front().col || col > c.back().col + c.back().text.size()) continue;
        std::vector<Part> parts;
        size_t upto = 0;
        for (const ChainPart& p : c) {
            parts.push_back({p.text, p.col});
            if (p.col <= col) upto = parts.size();
        }
        const size_t self = parts.size() > 1 && (parts[0].text == "self" || parts[0].text == "this") ? 1 : 0;
        if (upto > self && chain_name(m, *o, parts, upto, line, out)) return true;
        return chain_name(m, *o, parts, parts.size(), line, out);
    }
    return false;
}

std::vector<HdlPlace> HdlOrigins::made_places(const std::string& file, u32 line) const {
    std::vector<HdlPlace> out;
    for (const auto& [path, f] : files_)
        for (const HdlMark& k : f.marks) {
            const auto src = f.source.find(k.from.file);
            if (src == f.source.end() || src->second != file) continue;
            if (k.from.line == line) out.push_back({path, k.line, k.col});
            else if (k.copied && line > k.from.line && line - k.from.line <= k.last - k.line) out.push_back({path, k.line + (line - k.from.line), 0});
        }
    const std::string* text = line_of(file, line);
    const std::vector<const HdlModule*> here = made_here(file, line);
    if (out.empty())  // (nothing said to be from it: the assignments traced back to it)
        for (const auto& [path, f] : files_)
            for (size_t i = 0; i < f.lines.size() && !f.lang->exact; ++i) {
                std::string_view l = f.lines[i];
                l.remove_prefix(std::min(l.find_first_not_of(" \t"), l.size()));
                if (l.starts_with("assign ")) l.remove_prefix(7);
                else if (l.find(" <= ") == std::string_view::npos || l.starts_with("if") || l.starts_with("always")) continue;
                const u32 col = static_cast<u32>(l.data() - f.lines[i].data()) + 1;
                if (HdlPlace at; place({path, static_cast<u32>(i + 1), col}, &at) && at.file == file && at.line == line) out.push_back({path, static_cast<u32>(i + 1), col});
            }
    for (const HdlModule* m : here) {
        if (lines_.contains(m->at.file)) continue;  // (nothing generated yet)
        const Original* o = original_of(*m);
        if (o && o->o.at.file == file && o->o.at.line == line) out.push_back(m->at);
        if (!text) continue;
        for (const Named& n : names(*m, file, line, *text)) {
            const HdlOriginal::Name* d = o ? named(*o, n.made, true) : nullptr;
            if (!d || d->at.file != file || d->at.line != line) continue;
            if (const auto s = m->signals.find(n.made); s != m->signals.end()) out.push_back(s->second);
            for (const HdlInstance& in : m->instances)
                if (in.name == n.made) out.push_back(in.start.line ? in.start : in.at);
        }
    }
    if (out.empty())
        for (const HdlModule* m : here)
            if (!lines_.contains(m->at.file)) out.push_back(m->at);
    std::ranges::sort(out, [](const HdlPlace& a, const HdlPlace& b) { return std::tie(a.file, a.line, a.col) < std::tie(b.file, b.line, b.col); });
    out.erase(std::unique(out.begin(), out.end(), [](const HdlPlace& a, const HdlPlace& b) { return a.file == b.file && a.line == b.line; }), out.end());
    return out;
}

// The hardware modules of the originals that nothing in the index was made
// from, put in it: each with its own names, then those it takes from what it
// extends, an instance's module the one made from it where there is one.
void HdlOrigins::add_originals() {
    std::set<size_t> made;
    std::map<std::string, std::string> called;  // (an original's name: its module's)
    for (const auto& [m, i] : of_) made.insert(i), called.try_emplace(all_[i].o.name, m->name);
    std::map<std::string, size_t> add;
    for (size_t i = 0; i < all_.size(); ++i)
        if (all_[i].o.hardware && !made.contains(i) && !called.contains(all_[i].o.name) && !ix_->modules.contains(all_[i].o.name)) add.try_emplace(all_[i].o.name, i);
    // (a module of the tool's own, which its marks say came from nowhere, is no top of the design)
    auto own = [&](const std::string& top) {
        const auto m = ix_->modules.find(top);
        const auto f = m == ix_->modules.end() ? files_.end() : files_.find(m->second.at.file);
        return f != files_.end() && f->second.lang->exact && std::ranges::none_of(f->second.marks, [&](const HdlMark& k) { return k.line == m->second.at.line; });
    };
    if (add.empty() && std::ranges::none_of(ix_->tops, own)) return;
    auto whole = std::make_shared<HdlIndex>(*ix_);
    std::erase_if(whole->tops, own);
    std::map<std::string, const HdlFrontend*> tops;  // (those nothing instantiates)
    for (const auto& [name, i] : add) tops[name] = all_[i].lang;
    for (const auto& [name, i] : add) {
        HdlModule m;
        m.name = name, m.at = all_[i].o.at;
        std::vector<size_t> from = {i};
        for (size_t k = 0; k < from.size() && k < 16; ++k)
            for (const std::string& b : all_[from[k]].o.bases)
                if (const auto it = by_name_.find(b); it != by_name_.end() && std::ranges::find(from, it->second.front()) == from.end()) from.push_back(it->second.front());
        for (const size_t k : from)
            for (const HdlOriginal::Name& n : all_[k].o.names) {
                const auto had = called.find(n.of);
                const std::string of = had != called.end() ? had->second : add.contains(n.of) ? n.of : std::string();
                if (of.empty()) {
                    m.signals.try_emplace(n.made, n.at);
                } else if (std::ranges::none_of(m.instances, [&](const HdlInstance& in) { return in.name == n.made; })) {
                    HdlInstance in;
                    in.name = n.made, in.module = of, in.at = in.start = n.at;
                    m.instances.push_back(std::move(in));
                    tops.erase(of);
                    std::erase(whole->tops, of);
                }
            }
        whole->modules.emplace(name, std::move(m));
    }
    // (a language that calls every design's top one name, where only one can be it)
    std::string named, as;
    size_t several = 0;
    for (const auto& [name, lang] : tops)
        if (*lang->top) named = name, as = lang->top, ++several;
    if (several == 1 && !whole->modules.contains(as)) {
        auto node = whole->modules.extract(named);
        node.key() = as, node.mapped().name = as;
        whole->modules.insert(std::move(node));
        tops.erase(named), tops.emplace(as, nullptr);
    }
    for (const auto& [name, lang] : tops) whole->tops.push_back(name);
    ix_ = std::move(whole);
    link_all();
}

}  // namespace blit
