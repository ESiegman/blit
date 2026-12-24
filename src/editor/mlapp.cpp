#include "mlapp.hpp"

#include <algorithm>
#include <optional>
#include <set>

#include "archive.hpp"
#include "matedit.hpp"
#include "strutil.hpp"
#include "utf8.hpp"
#include "zipedit.hpp"

namespace blit {

namespace {

constexpr const char* kDocument = "matlab/document.xml";
constexpr const char* kModel = "appdesigner/appModel.mat";
constexpr std::string_view kOpen = "<![CDATA[", kClose = "]]>";
// What the model's `code` is known to have. (A field not known here may be a
// copy of the code, or something worked out from it.)
constexpr std::string_view kCodeFields[] = {"ClassName", "EditableSectionCode", "Callbacks", "StartupCallback", "InputParameters", "SingletonMode", "AppTypeData"};
// The functions App Designer writes itself, beside the class's own name.
constexpr std::string_view kWritten[] = {"createComponents", "delete", "updateAppLayout"};

struct Zip {
    std::string document, model;
    std::string release;
};

// The text between <NAME> and </NAME>.
std::string between(std::string_view xml, const std::string& name) {
    const size_t a = xml.find("<" + name + ">");
    if (a == std::string_view::npos) return {};
    const size_t from = a + name.size() + 2, b = xml.find('<', from);
    return b == std::string_view::npos ? std::string() : std::string(str_trim(xml.substr(from, b - from)));
}

bool open_zip(const std::string& bytes, Zip* z, std::string* why) {
    Archive a;
    if (!archive_read(bytes, "app.zip", &a, why)) return *why = "not an App Designer app (" + *why + ")", false;
    std::string saved, core;
    bool document = false;
    for (const ArchiveEntry& e : a.entries) {
        if (e.dir) continue;
        std::string* const to = e.path == kDocument ? &z->document : e.path == kModel ? &z->model : e.path == "metadata/mwcorePropertiesReleaseInfo.xml" ? &saved : e.path == "metadata/mwcoreProperties.xml" ? &core : nullptr;
        if (to && !archive_take(a, e, to, why)) return false;
        document = document || to == &z->document;
    }
    if (!document) return *why = std::string("not an App Designer app (no ") + kDocument + " in it)", false;
    z->release = between(saved, "release");
    if (z->release.empty()) z->release = between(core, "matlabRelease");
    return true;
}

bool release_known(std::string_view r) {
    if (r.size() != 6 || r[0] != 'R' || (r[5] != 'a' && r[5] != 'b')) return false;
    return std::ranges::all_of(r.substr(1, 4), [](char c) { return c >= '0' && c <= '9'; });
}

std::string_view word_of(std::string_view line) {
    line = str_trim(line);
    size_t n = 0;
    while (n < line.size() && ((line[n] >= 'a' && line[n] <= 'z') || (line[n] >= 'A' && line[n] <= 'Z') || (line[n] >= '0' && line[n] <= '9') || line[n] == '_')) ++n;
    return line.substr(0, n);
}

// The function a line begins: "function [a, b] = name(...)".
std::string_view function_of(std::string_view line) {
    if (word_of(line) != "function") return {};
    line = str_trim(line);
    line.remove_prefix(8);
    const size_t paren = line.find('('), eq = line.find('=');
    if (eq != std::string_view::npos && (paren == std::string_view::npos || eq < paren)) line.remove_prefix(eq + 1);
    return word_of(line);
}

bool blank(std::string_view line) { return str_trim(line).empty(); }

// What the model has of the code, and where.
struct Model {
    MatVar var;
    struct Text {
        std::string name;
        std::vector<std::string> lines;
        const MatNode* node = nullptr;  // (null: the model has no such field yet)
        bool used = false;
    };
    Text own;                      // EditableSectionCode
    std::vector<Text> functions;   // the callbacks', the startup function's
    bool row = false;              // its lines are kept as a row of cells, not a column
};

bool open_model(const std::string& mat, Model* m, std::string* why) {
    if (mat.empty()) return *why = std::string("it has no ") + kModel, false;
    if (!mat_var(mat, "code", &m->var, why)) return false;
    const MatNode& code = m->var.root;
    if (code.cls != 2 || code.count() != 1) return *why = "its model's code is not of a kind known here", false;
    for (const std::string& f : code.fields)
        if (std::ranges::find(kCodeFields, f) == std::end(kCodeFields)) return *why = "its model has a \"" + f + "\", which blit does not know", false;
    bool told = false;
    auto text = [&](const MatNode* n, Model::Text* t) {
        t->node = n;
        if (!n->lines(&t->lines)) return *why = "its model keeps " + (t->name.empty() ? std::string("the app's own functions") : t->name) + " in a way blit does not know", false;
        if (n->cls == 1 && n->count() > 1 && !told) m->row = n->dims[0] == 1, told = true;
        return true;
    };
    if (const MatNode* n = code.field("EditableSectionCode"); n && !text(n, &m->own)) return false;
    for (const char* of : {"StartupCallback", "Callbacks"}) {
        const MatNode* const n = code.field(of);
        if (!n || n->cls != 2) {
            if (n && n->cls != 0 && n->count()) return *why = std::string("its model's ") + of + " are not of a kind known here", false;
            continue;
        }
        for (u64 i = 0; i < n->count(); ++i) {
            const MatNode *const name = n->field("Name", i), *const body = n->field("Code", i);
            if (!name || !body || name->cls != 4 || name->text.empty()) return *why = std::string("its model's ") + of + " are not of a kind known here", false;
            Model::Text t;
            t.name = name->text;
            if (!text(body, &t)) return false;
            if (std::ranges::find(m->functions, t.name, &Model::Text::name) != m->functions.end()) return *why = "its model has " + t.name + " twice", false;
            m->functions.push_back(std::move(t));
        }
    }
    return true;
}

// The lines of a model's text found at `from` on, blank lines and spaces at
// a line's ends aside (App Designer looks past those too): the line after
// them, and after the blank ones that follow. ~0: they are not there.
size_t follow(const std::vector<std::string_view>& lines, size_t from, const std::vector<std::string>& want) {
    size_t at = from;
    for (const std::string& w : want) {
        if (blank(w)) continue;
        while (at < lines.size() && blank(lines[at])) ++at;
        if (at == lines.size() || str_trim(lines[at]) != str_trim(w)) return ~size_t{0};
        ++at;
    }
    while (at < lines.size() && blank(lines[at])) ++at;
    return at;
}

// Where the block that a line begins ends: the line of its "end". (For
// blocks App Designer writes, which hold only declarations.)
size_t block_end(const std::vector<std::string_view>& lines, size_t at) {
    while (++at < lines.size())
        if (word_of(lines[at]) == "end") return at;
    return ~size_t{0};
}

// The code's one CDATA section: where it is in the document.
bool find_code(std::string_view xml, size_t* a, size_t* b) {
    const size_t open = xml.find(kOpen);
    if (open == std::string_view::npos) return false;
    *a = open + kOpen.size();
    *b = xml.find(kClose, *a);
    return *b != std::string_view::npos && xml.find(kOpen, *b) == std::string_view::npos;
}

bool valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        if (d.cp == 0xFFFD && d.len == 1) return false;
        i += d.len;
    }
    return true;
}

// The text's line ends made \n: false if it has both kinds, or a \r alone.
bool unix_lines(std::string* s, bool* crlf) {
    *crlf = false;
    if (s->find('\r') == std::string::npos) return true;
    std::string out;
    for (size_t i = 0; i < s->size(); ++i) {
        const char c = (*s)[i];
        if (c == '\r' && i + 1 < s->size() && (*s)[i + 1] == '\n') continue;
        if (c == '\r' || (c == '\n' && (i == 0 || (*s)[i - 1] != '\r'))) return false;
        out += c;
    }
    *s = std::move(out);
    return *crlf = true;
}

// The class taken apart into the person's parts, by what the model says they
// are. False, and why: they are not all where App Designer puts them.
bool take_apart(MlappCode* app, Model* m, std::string* why) {
    const std::string code = app->text;
    const std::vector<std::string_view> lines = str_split(code, '\n');
    struct Run {
        size_t from, to;
        std::string name;
    };
    std::vector<Run> runs;
    const std::string differ = "its two copies of the code differ (";
    size_t at = 0;
    while (at < lines.size() && word_of(lines[at]) != "classdef") ++at;
    while (at < lines.size() && word_of(lines[at]) != "properties") ++at;
    if (at == lines.size() || (at = block_end(lines, at)) == ~size_t{0}) return *why = "its class is not laid out as App Designer's are", false;
    ++at;
    // (An app that follows its window's width has a second block of App Designer's own.)
    for (;;) {
        size_t next = at;
        while (next < lines.size() && blank(lines[next])) ++next;
        if (next + 1 >= lines.size() || !str_trim(lines[next]).starts_with("% Properties that correspond to ") || word_of(lines[next + 1]) != "properties") break;
        if ((next = block_end(lines, next + 1)) == ~size_t{0}) return *why = "its class is not laid out as App Designer's are", false;
        at = next + 1;
    }
    const size_t own = follow(lines, at, m->own.lines);
    if (own == ~size_t{0}) return *why = differ + "the app's own properties and functions)", false;
    runs.push_back({at, own, ""});
    for (at = own; at < lines.size(); ++at) {
        const std::string_view word = word_of(lines[at]);
        if (word == "properties" || word == "events" || word == "enumeration") return *why = differ + "the app's own properties and functions)", false;
        const std::string_view name = function_of(lines[at]);
        if (word != "function") continue;
        const auto f = std::ranges::find(m->functions, name, &Model::Text::name);
        if (f == m->functions.end()) {
            if (name != app->class_name && std::ranges::find(kWritten, name) == std::end(kWritten))
                return *why = differ + std::string(name) + " is in only one of them)", false;
            continue;
        }
        const size_t end = f->used ? ~size_t{0} : follow(lines, at + 1, f->lines);
        if (end == ~size_t{0} || end == lines.size() || word_of(lines[end]) != "end") return *why = differ + f->name + ")", false;
        f->used = true;
        runs.push_back({at + 1, end, f->name});
        at = end;
    }
    for (const Model::Text& f : m->functions)
        if (!f.used) return *why = differ + f.name + " is in only one of them)", false;

    std::string text;
    size_t line = 0;
    auto lines_to = [&](size_t to) {
        for (; line < to; ++line) {
            text += lines[line];
            if (line + 1 < lines.size()) text += '\n';
        }
    };
    for (const Run& r : runs) {
        lines_to(r.from);
        MlappPart p;
        p.name = r.name;
        p.a = text.size();
        p.made = r.from == r.to;
        if (p.made) text += '\n';
        else lines_to(r.to);
        p.b = text.size() - 1;
        app->parts.push_back(std::move(p));
    }
    lines_to(lines.size());
    app->text = std::move(text);
    return true;
}

std::vector<std::string> lines_of(std::string_view text) {
    std::vector<std::string> out;
    for (const std::string_view l : str_split(text, '\n')) out.emplace_back(l);
    return out;
}

std::string said(const MlappPart& p) { return p.name.empty() ? "The app's own properties and functions" : p.name; }

}  // namespace

bool mlapp_read(std::string bytes, MlappCode* out, std::string* why) {
    *out = {};
    Zip z;
    if (!open_zip(bytes, &z, why)) return false;
    out->bytes = std::move(bytes);
    out->release = z.release;
    size_t a = 0, b = 0;
    if (!find_code(z.document, &a, &b)) return *why = "its code is not kept in a way blit knows", false;
    out->text = z.document.substr(a, b - a);
    bool crlf = false;
    auto lock = [&](std::string reason) {
        out->parts.clear();
        out->locked = std::move(reason);
        return true;
    };
    const bool ends = unix_lines(&out->text, &crlf);
    for (const std::string_view l : str_split(out->text, '\n'))
        if (word_of(l) == "classdef") {
            std::string_view rest = str_trim(l).substr(8);
            if (const size_t close = str_trim(rest).starts_with('(') ? rest.find(')') : std::string_view::npos; close != std::string_view::npos) rest.remove_prefix(close + 1);
            out->class_name = word_of(rest);
            break;
        }
    if (!release_known(out->release)) return lock("it does not say which MATLAB saved it");
    if (std::string_view(out->release) > kMlappNewest) return lock("MATLAB " + out->release + " saved it, and blit knows apps up to " + std::string(kMlappNewest));
    if (!ends || !valid_utf8(out->text)) return lock("its code has mixed line ends, or is not UTF-8");
    if (out->class_name.empty()) return lock("its code is not a class");
    Model m;
    if (!open_model(z.model, &m, why)) return lock(*why);
    const std::string text = out->text;
    if (!take_apart(out, &m, why)) {
        out->text = text;
        return lock(*why);
    }
    return true;
}

bool mlapp_write(const MlappCode& app, const std::vector<std::string>& parts, std::string* out, std::string* why) {
    out->clear();
    if (!app.locked.empty()) return *why = app.locked, false;
    if (parts.size() != app.parts.size()) return *why = "the app's parts are not as they were read", false;
    std::vector<size_t> changed;
    std::string code;
    u64 at = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const MlappPart& p = app.parts[i];
        code.append(app.text, at, p.a - at);
        code += parts[i];
        at = p.b + (p.made && parts[i].empty() ? 1 : 0);  // (a line put in to type on, not typed on: not written)
        if (std::string_view(app.text).substr(p.a, p.b - p.a) != parts[i]) changed.push_back(i);
    }
    code.append(app.text, at);
    if (changed.empty()) return *out = app.bytes, true;
    for (const size_t i : changed) {
        const std::string& t = parts[i];
        const std::string what = said(app.parts[i]);
        if (!valid_utf8(t)) return *why = what + ": not UTF-8", false;
        if (std::ranges::any_of(t, [](char c) { return static_cast<u8>(c) < 0x20 && c != '\t' && c != '\n'; })) return *why = what + ": a control character, which an app's file cannot hold", false;
        if (t.find(kClose) != std::string::npos) return *why = what + ": \"]]>\" ends the code in an app's file. Put a space before the >", false;
        const std::string_view first = str_trim(t);
        if (!app.parts[i].name.empty() && word_of(first) == "function") return *why = what + ": it begins with a function. New functions go with the app's own, above the callbacks", false;
    }

    Zip z;
    if (!open_zip(app.bytes, &z, why)) return false;
    size_t a = 0, b = 0;
    if (!find_code(z.document, &a, &b)) return *why = "its code is not kept in a way blit knows", false;
    std::string was = z.document.substr(a, b - a);
    bool crlf = false;
    if (!unix_lines(&was, &crlf)) return *why = "its code has mixed line ends", false;
    if (crlf) {
        std::string ends;
        for (const char c : code) {
            if (c == '\n') ends += '\r';
            ends += c;
        }
        code = std::move(ends);
    }
    const std::string document = z.document.substr(0, a) + code + z.document.substr(b);

    Model m;
    if (!open_model(z.model, &m, why)) return false;
    std::vector<MatPut> puts;
    for (const size_t i : changed) {
        const std::string& name = app.parts[i].name;
        const Model::Text* t = &m.own;
        if (!name.empty()) {
            const auto f = std::ranges::find(m.functions, name, &Model::Text::name);
            if (f == m.functions.end()) return *why = name + " is not in the app's model", false;
            t = &*f;
        }
        std::vector<std::string> lines = lines_of(parts[i]);
        if (name.empty()) {
            // (The model keeps this one without the blank lines around it,
            // or with some of its own: those it has stay.)
            while (!lines.empty() && blank(lines.back())) lines.pop_back();
            while (!lines.empty() && blank(lines.front())) lines.erase(lines.begin());
            const std::vector<std::string>& had = t->lines;
            const auto first = std::ranges::find_if_not(had, blank);
            if (first != had.end() && !lines.empty()) {
                lines.insert(lines.begin(), had.begin(), first);
                size_t tail = had.size();
                while (blank(had[tail - 1])) --tail;
                lines.insert(lines.end(), had.begin() + static_cast<std::ptrdiff_t>(tail), had.end());
            }
            if (lines.empty()) lines.emplace_back();
        }
        const MatNode* const n = t->node;
        const bool row = n && n->cls == 1 && n->count() > 1 ? n->dims[0] == 1 : m.row;
        puts.push_back({n ? n : &m.var.root, mat_lines_element(lines, row), n ? "" : "EditableSectionCode"});
    }
    std::string model;
    if (!mat_put(z.model, m.var, puts, &model, why)) return false;
    std::string made;
    if (!zip_put(app.bytes, {{kDocument, document}, {kModel, model}}, &made, why)) return false;

    // Read again, as it will be when it is opened next: every part as it was
    // given, and the rest as it was.
    MlappCode back;
    if (!mlapp_read(made, &back, why)) return false;
    if (!back.locked.empty()) return *why = "written like that, it could not be read again: " + back.locked, false;
    bool same = back.parts.size() == parts.size();
    for (size_t i = 0; same && i < parts.size(); ++i) same = back.parts[i].name == app.parts[i].name && back.text.substr(back.parts[i].a, back.parts[i].b - back.parts[i].a) == parts[i];
    if (!same) return *why = "written like that, it would not be read back as it is here", false;
    *out = std::move(made);
    return true;
}

void MlappPlaces::reset(const MlappCode& app) {
    parts_.clear();
    between_.clear();
    u64 at = 0;
    for (const MlappPart& p : app.parts) {
        between_.push_back(app.text.substr(at, p.a - at));
        parts_.emplace_back(p.a, p.b);
        at = p.b;
    }
    between_.push_back(app.text.substr(at));
}

int MlappPlaces::part_at(u64 at) const {
    for (size_t i = 0; i < parts_.size(); ++i)
        if (at >= parts_[i].first && at <= parts_[i].second) return static_cast<int>(i);
    return -1;
}

bool MlappPlaces::moved(u64 start, u64 old_end, u64 new_end, u64 size, const Read& read, std::vector<std::pair<u64, u64>>* out) const {
    std::vector<std::pair<u64, u64>> now = parts_;
    auto shifted = [&](u64 at) { return at - old_end + new_end; };
    for (size_t i = 0; i < now.size(); ++i)
        if (start >= now[i].first && old_end <= now[i].second) {  // (inside a part: what an edit nearly always is)
            now[i].second = shifted(now[i].second);
            for (size_t k = i + 1; k < now.size(); ++k) now[k] = {shifted(now[k].first), shifted(now[k].second)};
            *out = std::move(now);
            return true;
        }
    // Else each stretch between them that the edit touched is to be there
    // still, whole and in its order: a line taken out next to one, all of
    // the text replaced by a version of itself.
    const size_t n = parts_.size();
    if (between_.size() != n + 1) return false;
    const u64 was_size = size - new_end + old_end;
    std::vector<std::optional<u64>> at(n + 1);
    auto from = [&](size_t k) { return k ? parts_[k - 1].second : 0; };
    auto to = [&](size_t k) { return k < n ? parts_[k].first : was_size; };
    for (size_t k = 0; k <= n; ++k) {
        if (to(k) <= start && k < n) at[k] = from(k);
        else if (from(k) >= old_end && k > 0) at[k] = shifted(from(k));
    }
    u64 low = 0;
    for (size_t k = 0; k <= n; ++k) {
        const std::string& want = between_[k];
        if (!at[k]) {
            u64 high = size;
            for (size_t j = k + 1; j <= n; ++j)
                if (at[j]) {
                    high = *at[j];
                    break;
                }
            auto here = [&](u64 p) { return p >= low && p + want.size() <= high && read(p, want.size()) == want; };
            if (k == 0) {
                if (here(0)) at[k] = 0;
            } else if (k == n) {
                if (size >= want.size() && here(size - want.size())) at[k] = size - want.size();
            } else {
                if (old_end <= to(k) && shifted(to(k)) >= want.size() && here(shifted(to(k)) - want.size())) at[k] = shifted(to(k)) - want.size();
                else if (start >= from(k) && here(from(k))) at[k] = from(k);
                else if (high >= low)
                    if (const size_t f = read(low, high - low).find(want); f != std::string::npos) at[k] = low + f;
            }
            if (!at[k]) return false;
        }
        low = *at[k] + want.size();
    }
    for (size_t k = 0; k < n; ++k) now[k] = {*at[k] + between_[k].size(), *at[k + 1]};
    *out = std::move(now);
    return true;
}

}  // namespace blit
