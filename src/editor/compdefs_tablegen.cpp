// TableGen's definition files (.td: LLVM's, Clang's, MLIR's and those of
// projects built on them) as compdefs.hpp has them: their classes, defs,
// multiclasses and defms read; the names a defm makes of its multiclass;
// CMake's builds with the .inc files made from them; and llvm-tblgen's
// detailed records (--print-detailed-records) read, for what an entry
// expands to.
#include <algorithm>
#include <cctype>

#include "compdefs.hpp"
#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

struct Token {
    enum Kind : u8 { kEnd, kWord, kNumber, kString, kCode, kVar, kBang, kMark } kind = kEnd;
    std::string_view text;  // (a string's without its quotes)
    size_t at = 0;
};

bool word_char(char c) { return std::isalnum(static_cast<u8>(c)) || c == '_'; }

class Lexer {
public:
    explicit Lexer(std::string_view s) : s_(s) {}
    Token next() {
        skip();
        Token t;
        t.at = i_;
        if (i_ >= s_.size()) return t;
        const char c = s_[i_];
        size_t e = i_ + 1;
        if (word_char(c)) {
            while (e < s_.size() && word_char(s_[e])) ++e;
            t.text = s_.substr(i_, e - i_);
            t.kind = std::ranges::all_of(t.text, [](char x) { return std::isdigit(static_cast<u8>(x)) != 0; }) || t.text.starts_with("0x") || t.text.starts_with("0b") ? Token::kNumber : Token::kWord;
        } else if (c == '"') {
            while (e < s_.size() && s_[e] != '"' && s_[e] != '\n') e += s_[e] == '\\' ? 2 : 1;
            e = std::min(e, s_.size());
            t.text = s_.substr(i_ + 1, e - i_ - 1);
            t.kind = Token::kString;
            if (e < s_.size()) ++e;
        } else if (s_.substr(i_, 2) == "[{") {
            const size_t close = s_.find("}]", i_ + 2);
            e = close == std::string_view::npos ? s_.size() : close + 2;
            t.text = s_.substr(i_, e - i_);
            t.kind = Token::kCode;
        } else if ((c == '$' || c == '!') && e < s_.size() && word_char(s_[e])) {
            while (e < s_.size() && word_char(s_[e])) ++e;
            t.text = s_.substr(i_, e - i_);
            t.kind = c == '$' ? Token::kVar : Token::kBang;
        } else {
            t.text = s_.substr(i_, 1);
            t.kind = Token::kMark;
        }
        i_ = e;
        return t;
    }

private:
    void skip() {
        while (i_ < s_.size()) {
            const char c = s_[i_];
            if (std::isspace(static_cast<u8>(c))) {
                ++i_;
            } else if (s_.substr(i_, 2) == "//") {
                i_ = std::min(s_.find('\n', i_), s_.size());
            } else if (s_.substr(i_, 2) == "/*") {  // (they nest)
                int depth = 0;
                do {
                    if (s_.substr(i_, 2) == "/*") ++depth, i_ += 2;
                    else if (s_.substr(i_, 2) == "*/") --depth, i_ += 2;
                    else ++i_;
                } while (depth > 0 && i_ < s_.size());
            } else if (c == '#' && preprocessor()) {
                i_ = std::min(s_.find('\n', i_), s_.size());
            } else {
                break;
            }
        }
    }
    // (#ifdef and the like, at the start of a line; a # elsewhere pastes. Both sides of an #ifdef are read.)
    bool preprocessor() const {
        size_t b = i_;
        while (b > 0 && (s_[b - 1] == ' ' || s_[b - 1] == '\t')) --b;
        if (b > 0 && s_[b - 1] != '\n') return false;
        const std::string_view rest = s_.substr(i_ + 1, 6);
        return rest.starts_with("ifdef") || rest.starts_with("ifndef") || rest.starts_with("else") || rest.starts_with("endif") || rest.starts_with("define");
    }
    std::string_view s_;
    size_t i_ = 0;
};

class Reader {
public:
    explicit Reader(DefFile* f) : f_(f), lex_(f->text) { take(); }

    void read() {
        while (t_.kind != Token::kEnd) statement();
    }

private:
    void take() {
        end_ = t_.at + t_.text.size() + (t_.kind == Token::kString ? 2 : 0);
        if (t_.kind == Token::kWord) last_word_ = t_.text, last_at_ = t_.at;
        t_ = lex_.next();
    }
    bool is(std::string_view w) const { return (t_.kind == Token::kWord || t_.kind == Token::kMark) && t_.text == w; }

    // Tokens passed over to one of `stop` outside every bracket (left there).
    void skip_to(std::initializer_list<std::string_view> stop) {
        int depth = 0;
        while (t_.kind != Token::kEnd) {
            if (depth == 0 && std::ranges::any_of(stop, [&](std::string_view s) { return is(s); })) return;
            if (t_.kind == Token::kMark) {
                const char c = t_.text[0];
                if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
                else if ((c == ')' || c == ']' || c == '}' || c == '>') && depth-- == 0) return;  // (a bracket not opened here: whoever opened it has it)
            }
            take();
        }
    }

    void statement() {
        if (is("}")) {
            take();
            if (!open_.empty()) {
                const i64 of = open_.back();
                open_.pop_back();
                if (of >= 0) ended(static_cast<size_t>(of)), group_.clear(), known_ = file_known_;
            }
            return;
        }
        if (is("{")) return open_.push_back(-1), take();
        if (is("include")) {
            take();
            if (t_.kind == Token::kString) f_->includes.emplace_back(t_.text), take();
            return;
        }
        if (is("class")) return record(false);
        if (is("def") || is("defm")) return record(true);
        if (is("multiclass")) return multiclass();
        if (is("defset")) {
            const size_t at = t_.at;
            take();
            skip_to({"=", ";"});
            // (the name is the last word before the "=")
            named("defset", at, last_word_, last_at_);
            if (is("=")) take();
            return;
        }
        if (is("defvar")) {
            const size_t at = t_.at;
            take();
            if (t_.kind == Token::kWord) {
                known(t_.text);
                const size_t d = named("defvar", at, t_.text, t_.at);
                f_->defs[d].part = true;
                skip_to({";"});
                ended(d);
            }
            if (is(";")) take();
            return;
        }
        if (is("foreach")) {
            take();
            if (t_.kind == Token::kWord) known(t_.text);
            skip_to({"in", ";"});
            return take();
        }
        if (is("let")) {
            skip_to({"in", ";"});
            return take();
        }
        if (is("if")) {
            skip_to({"then", ";"});
            return take();
        }
        if (is("else")) return take();
        // (assert, dump, and anything a later TableGen has)
        const size_t was = t_.at;
        skip_to({";", "}"});
        if (is(";") || t_.at == was) take();
    }

    size_t named(std::string_view kind, size_t start, std::string_view name, size_t at) {
        CompilerDef d;
        d.kind = kind;
        d.name = d.pattern = name;
        d.inside = group_;
        d.start = start;
        d.end = start;
        d.name_at = at;
        f_->defs.push_back(std::move(d));
        return f_->defs.size() - 1;
    }
    void ended(size_t d) { f_->defs[d].end = std::max<u64>(end_, f_->defs[d].start); }
    void known(std::string_view v) {
        known_.insert(std::string(v));
        if (group_.empty()) file_known_ = known_;
    }

    // <int a, string b = "x">: each argument's name, a value of its own from here on.
    void arguments(const std::string& of) {
        if (!is("<")) return;
        take();
        while (t_.kind != Token::kEnd && !is(">")) {
            std::string_view name;
            size_t at = 0;
            int depth = 0;
            bool valued = false;
            while (t_.kind != Token::kEnd && !(depth == 0 && (is(",") || is(">")))) {
                if (t_.kind == Token::kMark) {
                    const char c = t_.text[0];
                    if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
                    else if (c == ')' || c == ']' || c == '}' || c == '>') --depth;
                    else if (c == '=' && depth == 0) valued = true;
                } else if (t_.kind == Token::kWord && depth == 0 && !valued) {
                    name = t_.text, at = t_.at;
                }
                take();
            }
            if (!name.empty()) {
                known_.insert(std::string(name));
                const size_t d = named("argument", at, name, at);
                f_->defs[d].inside = of, f_->defs[d].part = true, f_->defs[d].end = at + name.size();
            }
            if (is(",")) take();
        }
        take();
    }

    // ": A<1>, B": what it is made from.
    std::vector<std::string> bases() {
        std::vector<std::string> out;
        if (!is(":")) return out;
        do {
            take();
            if (t_.kind == Token::kWord) out.emplace_back(t_.text);
            skip_to({",", ";", "{"});
        } while (is(","));
        return out;
    }

    void record(bool value) {
        const std::string kind(t_.text);
        const size_t start = t_.at;
        take();
        const size_t name_at = t_.at;
        std::string pattern;
        std::string_view name;
        if (value) {
            pattern = name_value(&name);
        } else if (t_.kind == Token::kWord) {
            name = t_.text;
            pattern = name;
            take();
        }
        const size_t d = named(kind, start, name, name_at);
        // (In a multiclass a name that does not say NAME has it in front; one with no name at all, a defm's, is NAME alone.)
        if (value && !group_.empty() && (!name.empty() || kind == "defm") && pattern.find(kOwner) == std::string::npos) pattern.insert(0, 1, kOwner);
        f_->defs[d].pattern = std::move(pattern);
        const std::set<std::string, std::less<>> outer = known_;
        if (!value) arguments(std::string(name));
        std::vector<std::string> b = bases();
        f_->defs[d].bases = std::move(b);
        if (is("{")) body(kind == "class" ? std::string(name) : std::string());
        else if (is(";")) take();
        known_ = outer;
        ended(d);
    }

    // A def's name, a value: "X", X#"_"#Y, NAME#_VV, !cast<string>(...).
    std::string name_value(std::string_view* written) {
        std::string out;
        const size_t from = t_.at;
        size_t to = from;
        auto hole = [&] {
            if (out.empty() || out.back() != kHole) out += kHole;
        };
        while (t_.kind != Token::kEnd && !is(":") && !is(";") && !is("{") && !is("}")) {
            if (t_.kind == Token::kWord && t_.text == "NAME") {
                out += kOwner;
                take();
            } else if (t_.kind == Token::kWord && known_.contains(t_.text)) {
                hole();
                take();
                while (is(".")) take(), take();  // (m.MX)
            } else if (t_.kind == Token::kWord || t_.kind == Token::kNumber || t_.kind == Token::kString) {
                out += t_.text;
                take();
            } else if (t_.kind == Token::kBang) {
                hole();
                take();
                for (const char open : {'<', '('})
                    if (t_.kind == Token::kMark && t_.text[0] == open) take(), skip_to({}), take();
            } else {
                if (!is("#")) hole();
                const bool bracket = is("[") || is("(") || is("<");
                take();
                if (bracket) skip_to({}), take();
            }
            to = end_;
        }
        *written = std::string_view(f_->text).substr(from, to - from);
        if (*written == "\"\"") *written = {};
        else if (written->size() > 2 && written->front() == '"' && written->find('"', 1) == written->size() - 1) *written = written->substr(1, written->size() - 2);
        return out;
    }

    // { ... }: a class's fields ("bits<7> funct7;", "string Name = n;").
    void body(const std::string& of) {
        take();
        while (t_.kind != Token::kEnd && !is("}")) {
            const bool set = is("let") || is("assert") || is("defvar") || is("dump");
            std::string_view name;
            size_t at = 0, words = 0;
            int depth = 0;
            while (t_.kind != Token::kEnd && !(depth == 0 && (is(";") || is("}") || is("=")))) {
                if (t_.kind == Token::kMark) {
                    const char c = t_.text[0];
                    if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
                    else if (c == ')' || c == ']' || c == '}' || c == '>') --depth;
                } else if (t_.kind == Token::kWord && depth == 0) {
                    name = t_.text, at = t_.at, ++words;
                }
                take();
            }
            if (!set && !of.empty() && words > 1) {
                const size_t d = named("field", at, name, at);
                f_->defs[d].inside = of, f_->defs[d].part = true, f_->defs[d].end = at + name.size();
            }
            if (is("=")) skip_to({";", "}"});
            if (is(";")) take();
        }
        take();
    }

    void multiclass() {
        const size_t start = t_.at;
        take();
        const std::string_view name = t_.kind == Token::kWord ? t_.text : std::string_view();
        const size_t at = t_.at;
        if (!name.empty()) take();
        const size_t d = named("multiclass", start, name, at);
        f_->defs[d].group = true;
        file_known_ = known_;
        group_ = name;
        arguments(std::string(name));
        std::vector<std::string> b = bases();
        f_->defs[d].bases = std::move(b);
        if (is("{")) {
            open_.push_back(static_cast<i64>(d));
            take();
        } else {
            if (is(";")) take();
            ended(d);
            group_.clear();
            known_ = file_known_;
        }
    }

    DefFile* f_;
    Lexer lex_;
    Token t_;
    size_t end_ = 0;           // where the token before ended
    std::string group_;        // the multiclass being read
    std::vector<i64> open_;    // blocks open: a multiclass's definition, -1 a foreach's or a let's
    std::set<std::string, std::less<>> known_, file_known_;  // names that stand for a value: arguments, foreach's, defvar's
    std::string_view last_word_;  // the last word passed, and where
    size_t last_at_ = 0;
};

void read_tablegen(DefFile* f) { Reader(f).read(); }

// The names a definition comes to. In a multiclass that is one for each
// defm that uses it; a defm's are its multiclasses' definitions, each with
// the defm's name in the place of NAME, and so on down.
struct Names {
    const DefIndex& x;
    size_t most;
    std::vector<std::string> out;

    void add(std::string name) {
        if (out.size() < most && !name.empty() && std::ranges::find(out, name) == out.end()) out.push_back(std::move(name));
    }
    static std::string owned(std::string_view pattern, std::string_view owner) {
        std::string s;
        for (const char c : pattern)
            if (c == kOwner) s += owner;
            else s += c;
        return s;
    }
    // What a defm named `name` makes.
    void group(const CompilerDef& d, const std::string& name, int depth) {
        if (depth > 8 || out.size() >= most) return;
        for (const std::string& b : d.bases) {
            if (const auto of = x.by_group.find(b); of != x.by_group.end())
                for (const DefIndex::Ref r : of->second) {
                    const CompilerDef& in = x.at(r);
                    if (in.kind == "def" && !in.pattern.empty()) add(owned(in.pattern, name));
                    else if (in.kind == "defm") group(in, owned(in.pattern, name), depth + 1);
                }
            if (const auto of = x.by_name.find(b); of != x.by_name.end())
                for (const DefIndex::Ref r : of->second)
                    if (x.at(r).kind == "multiclass") group(x.at(r), name, depth + 1);  // (one made from others has theirs too)
        }
    }
    // The names what uses a multiclass has: its defms', and theirs' if they are in one.
    void users(const std::string& of, int depth, std::vector<std::string>* names) {
        const auto by = x.by_base.find(of);
        if (depth > 8 || by == x.by_base.end()) return;
        for (const DefIndex::Ref r : by->second) {
            if (names->size() >= most) return;
            const CompilerDef& u = x.at(r);
            if (u.kind == "multiclass") {
                users(u.name, depth + 1, names);
            } else if (u.kind == "defm" && u.inside.empty()) {
                names->push_back(u.pattern);
            } else if (u.kind == "defm") {
                std::vector<std::string> above;
                users(u.inside, depth + 1, &above);
                for (const std::string& a : above)
                    if (names->size() < most) names->push_back(owned(u.pattern, a));
            }
        }
    }
};

std::vector<std::string> tablegen_made(const DefIndex& x, DefIndex::Ref r, size_t most) {
    const CompilerDef& d = x.at(r);
    Names n{x, most, {}};
    if (d.part || d.kind == "class" || d.kind == "defset") return {};
    std::vector<std::string> owners;
    if (!d.inside.empty()) n.users(d.inside, 0, &owners);
    else if (d.kind == "multiclass") n.users(d.name, 0, &owners);
    else owners.emplace_back();
    if (owners.empty()) owners.emplace_back(1, kHole);  // (nothing here uses its multiclass: another project's may)
    for (const std::string& o : owners) {
        if (d.kind == "def") {
            n.add(Names::owned(d.pattern, o));
        } else if (d.kind == "defm") {
            n.group(d, Names::owned(d.pattern, o), 0);
        } else {
            CompilerDef use;
            use.bases = {d.name};
            n.group(use, o, 0);
        }
    }
    std::erase_if(n.out, [](const std::string& s) { return s.find_first_not_of(kHole) == std::string::npos; });
    return std::move(n.out);
}

// The project a CMake build is of ("": it is none).
std::string cmake_home(const std::string& build) {
    std::string cache;
    if (!fs_read(build + "/CMakeCache.txt", &cache, 4u << 20)) return {};
    cache.insert(0, 1, '\n');
    static constexpr std::string_view kKey = "\nCMAKE_HOME_DIRECTORY:INTERNAL=";
    const size_t at = cache.find(kKey);
    if (at == std::string::npos) return {};
    const size_t from = at + kKey.size();
    return std::string(str_trim(std::string_view(cache).substr(from, cache.find('\n', from) - from)));
}

bool tablegen_build_of(const std::string& dir, const std::string& source) {
    const std::string home = cmake_home(dir);
    if (home.empty()) return false;
    if (source.starts_with(home + "/")) return true;
    // (LLVM's is configured from its llvm folder, with the projects beside it.)
    std::string cache;
    return source.starts_with(parent_of(home) + "/") && fs_read(dir + "/CMakeCache.txt", &cache, 4u << 20) && cache.find("\nLLVM_ENABLE_PROJECTS:") != std::string::npos;
}

// A .inc is made in the build's folder that stands for its .td's in the
// project (build/lib/Target/X for lib/Target/X; build/tools/clang/... for
// clang/...).
std::string tablegen_source_of(const std::string& generated, std::string_view) {
    std::string build = parent_of(generated);
    while (build.size() > 1 && fs_kind(build + "/CMakeCache.txt") != 1) build = parent_of(build);
    const std::string home = build.size() > 1 ? cmake_home(build) : std::string();
    if (home.empty()) return {};
    std::string rel = parent_of(generated).substr(std::min(build.size() + 1, parent_of(generated).size()));
    while (!rel.empty()) {
        for (const std::string& top : {home, parent_of(home)}) {
            const std::string dir = top + "/" + rel;
            if (fs_kind(dir) != 2) continue;
            std::string first;
            for (const FsEntry& e : fs_list(dir)) {
                if (e.dir || !e.name.ends_with(".td")) continue;
                if (e.name == std::string(path_base(rel)) + ".td") return dir + "/" + e.name;
                if (first.empty()) first = dir + "/" + e.name;
            }
            if (!first.empty()) return first;
        }
        const size_t slash = rel.find('/');
        rel = slash == std::string::npos ? std::string() : rel.substr(slash + 1);
    }
    return {};
}

std::vector<std::string> tblgen_args(const std::string& root, const std::vector<std::string>& include_dirs) {
    std::vector<std::string> a = {"--print-detailed-records", "-I", parent_of(root)};
    for (const std::string& d : include_dirs) a.insert(a.end(), {"-I", d});
    a.push_back(root);
    return a;
}

// --print-detailed-records' output:
//     VADD_VV  |RISCVInstrInfoV.td:598|
//       Defm sequence: |RISCVInstrInfoV.td:1137| |RISCVInstrInfoV.td:598|
//       Superclasses: (Instruction) VALUVV
//       Fields:
//         int Size = 4  |RISCVInstrFormats.td:299|
// The records written in a definition's lines, or made by way of them, as TableGen again.
class TableGenRecords final : public DefRecords {
public:
    TableGenRecords(const DefIndex& x, DefIndex::Ref r, size_t most) : most_(most), file_(path_base(x.files[r.file].path)), first_(x.at(r).line + 1), last_(x.at(r).last + 1) {}

    void line(std::string_view text) override {
        if (text.starts_with("----")) {
            finish();
            section_ = text.find(" Records ") != std::string_view::npos ? 'r' : text.find(" Classes ") != std::string_view::npos ? 'c' : 0;
            return;
        }
        if (!section_) return;
        if (!text.empty() && text[0] != ' ' && text.ends_with('|') && text.find("  |") != std::string_view::npos) {
            finish();
            const size_t bar = text.find("  |");
            name_ = text.substr(0, bar);
            const std::string_view place = text.substr(bar + 2);
            mine_ = within(place);
            head_ = place.substr(1, place.size() - 2);
            return;
        }
        if (name_.empty()) return;
        if (text.starts_with("  Defm sequence:")) {
            mine_ = mine_ || within(text);
            if (mine_) add("  // by way of " + places(text.substr(16)));
        } else if (!mine_) {
            return;
        } else if (text.starts_with("  Superclasses:")) {
            add("  // from" + std::string(text.substr(15)));
        } else if (text == "  Fields:" || text == "  Template args:") {
            if (text == "  Template args:") add("  // arguments:");
        } else if (text.starts_with("    ") && text.ends_with('|') && text.rfind("  |") != std::string_view::npos) {
            const size_t bar = text.rfind("  |");
            add(std::string(text.substr(2, bar - 2)) + ";  // " + std::string(text.substr(bar + 3, text.size() - bar - 4)));
        } else {  // (a string of several lines)
            add(std::string(text));
        }
    }

    std::string text() override {
        finish();
        return out_;
    }

private:
    void add(std::string_view s) {
        if (count < most_) record_ += s, record_ += '\n';
    }
    void finish() {
        if (mine_ && !name_.empty()) {
            while (record_.ends_with("\n\n")) record_.pop_back();
            if (count < most_) out_ += (out_.empty() ? "" : "\n") + std::string(section_ == 'c' ? "class " : "def ") + name_ + " {  // " + head_ + "\n" + record_ + "}\n";
            ++count;
        }
        name_.clear();
        record_.clear();
        mine_ = false;
    }
    // Whether one of the places in it (|FILE:LINE|) is in the definition.
    bool within(std::string_view s) const {
        for (size_t at = s.find(file_); at != std::string_view::npos; at = s.find(file_, at + 1)) {
            if (at > 0 && s[at - 1] != '|' && s[at - 1] != '/') continue;
            const size_t e = at + file_.size();
            if (e >= s.size() || s[e] != ':') continue;
            u32 n = 0;
            for (size_t i = e + 1; i < s.size() && std::isdigit(static_cast<u8>(s[i])); ++i) n = n * 10 + static_cast<u32>(s[i] - '0');
            if (n >= first_ && n <= last_) return true;
        }
        return false;
    }
    static std::string places(std::string_view s) {
        std::string out;
        for (const std::string_view p : str_split(s, '|'))
            if (const std::string_view t = str_trim(p); !t.empty()) out += (out.empty() ? "" : ", ") + std::string(t);
        return out;
    }

    size_t most_;
    std::string file_;
    u32 first_, last_;
    char section_ = 0;
    bool mine_ = false;
    std::string name_, head_, record_, out_;
};

std::unique_ptr<DefRecords> tablegen_records(const DefIndex& x, DefIndex::Ref r, size_t most) { return std::make_unique<TableGenRecords>(x, r, most); }

const DefTool kTblgen = {.names = {"llvm-tblgen"}, .install = "LLVM's; a build of LLVM has it in its bin folder", .args = tblgen_args};

}  // namespace

const DefFormat kTableGenFormat = {
    .name = "TableGen",
    .language = "tablegen",
    .ending = ".td",
    .comment = "//",
    .read = read_tablegen,
    .made = tablegen_made,
    .prefixes = {""},
    .not_after = {"ISD::", "MVT::"},  // (SelectionDAG's own nodes and types, named as many instructions are)
    .include_in = {"", "include", "llvm/include", "mlir/include"},
    .always = {},
    .generated = {"*.inc", "*.h", "*.cpp"},
    .mark = "TableGen'erated",
    .place_above = false,
    .build_of = tablegen_build_of,
    .source_of = tablegen_source_of,
    .expand = nullptr,
    .tool = &kTblgen,
    .records = tablegen_records,
};

}  // namespace blit
