// JSON as a tree (docs/research/blit/native-general.md 6.6): "Show as a tree"
// (or the preview key, Cmd+Shift+V) on a JSON file opens a tab of its
// values, a line each, read from the file's text on a worker (values are
// read only as they are shown: a node's line is made when its parent is
// open). Keys in that tab:
//
//   Enter, za     open or close the object or array on the line
//   zo zc         open, close
//   zR zM         open all (to a limit), close all
//   yp            copy the line's path ($.modules.top.cells[3])
//   f             a filter: a jq expression where jq is installed (on the
//                 file's machine), else blit's own paths (.a.b[3], .a[].name,
//                 .[]); F, the whole file again
//   t             an array of objects as a table (the table view)
//
// The status bar's place for the line and column says the line's path.
#include <SDL3/SDL.h>

#include <algorithm>
#include <memory>
#include <set>

#include "appjson.hpp"
#include "datafile.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "sql.hpp"

namespace blit {

namespace {

constexpr size_t kChildrenShown = 5000;  // (an open array's or object's lines, at most)
constexpr size_t kOpenAllMost = 20000;   // (zR: lines made, at most)

bool ident(std::string_view k) {
    if (k.empty() || std::isdigit(static_cast<unsigned char>(k[0]))) return false;
    return std::ranges::all_of(k, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

std::string member_path(const std::string& parent, std::string_view key) {
    if (ident(key)) return parent + "." + std::string(key);
    std::string q;
    json::quote(q, key);
    return parent + "[" + q + "]";
}

std::string short_value(json::Value v) {
    switch (v.type()) {
        case json::Type::Null: return "null";
        case json::Type::Bool: return v.boolean() ? "true" : "false";
        case json::Type::Number: {
            std::string s;
            json::dump(s, v);
            return s;
        }
        case json::Type::String: {
            std::string q;
            std::string_view s = v.str();
            const bool cut = s.size() > 300;
            json::quote(q, cut ? s.substr(0, 300) : s);
            if (cut) q.insert(q.size() - 1, "\xE2\x80\xA6");
            return q;
        }
        case json::Type::Object: return "{\xE2\x80\xA6} " + std::to_string(v.size()) + (v.size() == 1 ? " key" : " keys");
        case json::Type::Array: return "[\xE2\x80\xA6] " + std::to_string(v.size()) + (v.size() == 1 ? " item" : " items");
        default: return "?";
    }
}

bool container(json::Value v) { return v.is_object() || v.is_array(); }

// blit's own filter: `.`, `.a.b`, `.a[3]`, `.a[]`, `.a[].name`, `.["a b"]`,
// `.[]` (a leading $ allowed): the values it reaches.
bool path_filter(json::Value root, std::string_view e, std::vector<json::Value>* out, std::string* why) {
    std::vector<json::Value> now{root};
    size_t i = 0;
    while (i < e.size() && e[i] == ' ') ++i;
    if (i < e.size() && e[i] == '$') ++i;
    while (i < e.size()) {
        const char c = e[i];
        if (c == ' ') {
            ++i;
            continue;
        }
        std::vector<json::Value> next;
        if (c == '.' && i + 1 < e.size() && e[i + 1] != '[' && e[i + 1] != '.') {
            size_t j = i + 1;
            while (j < e.size() && (std::isalnum(static_cast<unsigned char>(e[j])) || e[j] == '_' || e[j] == '-')) ++j;
            if (j == i + 1) return *why = "a name was expected after . at " + std::to_string(i + 1), false;
            const std::string_view key = e.substr(i + 1, j - i - 1);
            for (const json::Value v : now)
                if (json::Value m = v[key]; m.exists()) next.push_back(m);
            i = j;
        } else if (c == '.') {
            ++i;  // (. before [ or alone)
            continue;
        } else if (c == '[') {
            const size_t close = e.find(']', i);
            if (close == std::string_view::npos) return *why = "a [ that is not closed", false;
            std::string_view in = e.substr(i + 1, close - i - 1);
            if (in.empty()) {  // (every item, or every member's value)
                for (const json::Value v : now)
                    if (container(v))
                        for (const json::Value m : v) next.push_back(m);
            } else if (in.front() == '"') {
                json::Doc k;
                if (!k.parse(std::string(in)) || !k.root().is_string()) return *why = "a quoted name was expected in []", false;
                for (const json::Value v : now)
                    if (json::Value m = v[k.root().str()]; m.exists()) next.push_back(m);
            } else {
                char* end = nullptr;
                const std::string n(in);
                const long k = std::strtol(n.c_str(), &end, 10);
                if (!end || *end) return *why = "a number or a quoted name was expected in [" + n + "]", false;
                for (const json::Value v : now)
                    if (v.is_array()) {
                        const long at = k < 0 ? static_cast<long>(v.size()) + k : k;
                        if (at >= 0 && static_cast<size_t>(at) < v.size()) next.push_back(v.at(static_cast<size_t>(at)));
                    }
            }
            i = close + 1;
        } else {
            return *why = "not one of blit's paths (.a.b[3], .a[].name; jq is not installed)", false;
        }
        now = std::move(next);
    }
    *out = std::move(now);
    return true;
}

}  // namespace

struct JsonTab {
    std::string path, name;
    std::string filter, engine;  // (a filter's expression, and what ran it: "jq", "blit"; "": the whole file)
    u64 results = 0;
    std::shared_ptr<json::Doc> whole, doc;  // (the file's, and what is shown: the filter's answer, or the file's)
    std::set<std::string> open;
    struct Row {
        std::string path;
        json::Value v;
        bool more = false;   // ("… N more": an open container's lines past the limit)
        size_t parent = 0;   // (its container's row; the root's: its own)
    };
    std::vector<Row> rows;
    bool z = false, y = false;
    u64 asked = 0;             // (counts the filters asked for and taken off: an answer to an older one is dropped)
    std::stop_source running;  // (the last filter's: stopped once another is asked for)
};

// What a worker read: a file, or a filter's answer.
struct JsonTreeFeature::Read {
    u64 doc = 0;  // (the tab's: 0 for a file's first read)
    u64 asked = 0;  // (a filter's: the tab's count as it was asked for)
    std::string path, name, filter, engine, why;
    std::shared_ptr<json::Doc> doc_read;
    u64 results = 0;
};

namespace {

void render(JsonTab& t, std::string* text, std::vector<u32>* off, std::vector<u8>* style) {
    t.rows.clear();
    auto put = [&](u32 depth, std::string_view key, json::Value v, const std::string& path, size_t parent, bool more, u64 more_n) {
        std::string line(depth * 2, ' ');
        off->push_back(static_cast<u32>(text->size()));
        style->push_back(4);
        if (more) {
            line += "  \xE2\x80\xA6 " + std::to_string(more_n) + " more (f, a filter, to reach them)";
            *text += line + "\n";
            t.rows.push_back({path, v, true, parent});
            return;
        }
        const bool c = container(v);
        line += c ? (t.open.contains(path) ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ") : "  ";
        *text += line;
        off->push_back(static_cast<u32>(text->size()));
        style->push_back(3);
        *text += std::string(key) + ": ";
        off->push_back(static_cast<u32>(text->size()));
        style->push_back(c ? 4 : 0);
        *text += short_value(v) + "\n";
        t.rows.push_back({path, v, false, parent});
    };
    size_t made = 0;
    auto walk = [&](auto&& self, json::Value v, const std::string& path, u32 depth) -> void {
        if (!container(v) || !t.open.contains(path)) return;
        const size_t parent = t.rows.size() - 1;  // (its own row, just put)
        size_t i = 0;
        for (const json::Value m : v) {
            if (i == kChildrenShown || made > kOpenAllMost * 4) {
                put(depth, {}, v, path, parent, true, v.size() - i);
                return;
            }
            const std::string p = v.is_array() ? path + "[" + std::to_string(i) + "]" : member_path(path, m.key());
            put(depth, v.is_array() ? "[" + std::to_string(i) + "]" : std::string(m.key()), m, p, parent, false, 0);
            ++made;
            self(self, m, p, depth + 1);
            ++i;
        }
    };
    const json::Value root = t.doc->root();
    const std::string head = t.filter.empty() ? t.name : t.filter + "  \xC2\xB7 " + std::to_string(t.results) + (t.results == 1 ? " result" : " results") + " (" + t.engine + ")";
    put(0, head, root, "$", 0, false, 0);
    walk(walk, root, "$", 1);
}

}  // namespace

// "Show as a tree": the JSON file in front (its text as it is now).
void JsonTreeFeature::tree_open() {
    Doc* d = docs_.front_doc();
    if (!d || d->drawn_over() || d->jtree) return status_.notify(d && d->jtree ? "Already a JSON tree" : "No JSON file in front", d && d->jtree ? 0 : 1);
    const std::string path = d->ed.path;
    if (!path.ends_with(".json") && !path.ends_with(".geojson") && !path.ends_with(".ipynb") && docs_.front_language() != "json") return status_.notify("Not a JSON file", 1);
    std::string text = d->ed.buf.text(0, d->ed.buf.size());
    const std::string name = path.empty() ? std::string("untitled") : path.substr(path.find_last_of('/') + 1);
    ++working_;
    status_.notify("Reading " + name + "\xE2\x80\xA6");
    tasks_.job([this, path, name, text = std::move(text)](std::stop_token) mutable -> std::function<void()> {
        Read done;
        done.path = path, done.name = name;
        auto doc = std::make_shared<json::Doc>();
        if (doc->parse(std::move(text))) done.doc_read = std::move(doc);
        else done.why = name + " is not JSON (or not all of it)";
        return [this, done = std::move(done)]() mutable { taken(done); };
    });
}

// A JSON tree of what `read` gives (on a worker): docker inspect's answer, say.
void JsonTreeFeature::open_from(const std::string& key, const std::string& name, std::function<bool(std::stop_token, std::string*, std::string*)> read) {
    ++working_;
    tasks_.job([this, key, name, read = std::move(read)](std::stop_token stop) -> std::function<void()> {
        Read done;
        done.path = key, done.name = name;
        std::string text;
        if (read(stop, &text, &done.why)) {
            auto doc = std::make_shared<json::Doc>();
            if (doc->parse(std::move(text))) done.doc_read = std::move(doc);
            else done.why = name + ": not JSON";
        } else if (done.why.empty()) {
            done.why = name + ": stopped";
        }
        return [this, done = std::move(done)]() mutable { taken(done); };
    });
}

// It has been read: its tab opened, or the one it is for filled again.
void JsonTreeFeature::taken(Read& x) {
    --working_;
    if (x.doc == 0) status_.unnotify("Reading " + x.name + "\xE2\x80\xA6");
    if (x.doc) {  // (another filter asked for since, or this one taken off: its answer, or why it has none, is not wanted)
        const Doc* d = docs_.find_doc(x.doc);
        if (!d || !d->jtree || d->jtree->asked != x.asked) return;
    }
    if (!x.why.empty()) {
        status_.notify(x.why, 1);
        return;
    }
    if (x.doc) {  // (a filter's answer for a tab that is open)
        Doc* d = docs_.find_doc(x.doc);
        JsonTab& t = *d->jtree;
        t.doc = std::move(x.doc_read), t.filter = x.filter, t.engine = x.engine, t.results = x.results;
        t.open = {"$"};
        fill(*d, "$");
        return;
    }
    auto t = std::make_shared<JsonTab>();
    t->path = x.path, t->name = x.name;
    t->whole = t->doc = std::move(x.doc_read);
    t->open = {"$"};
    u64& id = tabs_[x.path.empty() ? x.name : x.path];
    Doc* d = panels_.view_open(&id, ("JSON: " + x.name).c_str());
    d->jtree = t;
    fill(*d, "$");
}

// The tab's lines made again from what is open, the cursor on `keep`'s line
// (a path; else as near it as there is: its nearest parent shown).
void JsonTreeFeature::fill(Doc& d, const std::string& keep) {
    JsonTab& t = *d.jtree;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<std::string> near = {keep};  // (the line's path, then its parents', as the tab's lines are still)
    if (const auto it = std::ranges::find(t.rows, keep, &JsonTab::Row::path); it != t.rows.end())
        for (size_t r = static_cast<size_t>(it - t.rows.begin()); r != t.rows[r].parent;) r = t.rows[r].parent, near.push_back(t.rows[r].path);
    render(t, &text, &off, &style);
    i64 at = 0;
    for (const std::string& p : near) {
        const auto it = std::ranges::find_if(t.rows, [&](const JsonTab::Row& r) { return !r.more && r.path == p; });
        if (it == t.rows.end()) continue;
        at = it - t.rows.begin();
        break;
    }
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), at, 0);
}

// The path of the line the cursor is on (the status bar's).
std::string JsonTreeFeature::at(const Doc& d) const {
    const JsonTab& t = *d.jtree;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    if (line >= t.rows.size()) return {};
    return t.rows[line].path;
}

bool JsonTreeFeature::key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->jtree || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    JsonTab& t = *d->jtree;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    const JsonTab::Row* row = line < t.rows.size() ? &t.rows[line] : nullptr;
    auto took = [&] {
        panels_.key_taken();
        status_.redraw();
        return true;
    };
    auto toggle = [&](int how) {  // (1 open, 0 close, -1 the other way)
        if (!row || row->more) return;
        std::string p = row->path;
        if (!container(row->v) || (how == 0 && !t.open.contains(p))) {
            // (a value, or a closed container closed: its parent closed)
            if (how == 1) return;
            if (row->parent == 0) return;  // (the whole file's stays open)
            p = t.rows[row->parent].path;
        }
        const bool now = t.open.contains(p);
        const bool want = how < 0 ? !now : how == 1;
        if (want) t.open.insert(p);
        else
            for (auto it = t.open.begin(); it != t.open.end();) {  // (what is under it closes too)
                const bool under = *it == p || (it->size() > p.size() && it->starts_with(p) && ((*it)[p.size()] == '.' || (*it)[p.size()] == '['));
                it = under ? t.open.erase(it) : std::next(it);
            }
        fill(*d, p);
    };
    if (t.z) {
        t.z = false;
        if (shift && k.key == SDLK_R) {  // zR: open all (to a limit)
            size_t n = 0;
            auto all = [&](auto&& self, json::Value v, const std::string& p) -> void {
                if (!container(v) || n > kOpenAllMost) return;
                t.open.insert(p);
                size_t i = 0;
                for (const json::Value m : v) {
                    if (i++ >= kChildrenShown) break;
                    ++n;
                    self(self, m, v.is_array() ? p + "[" + std::to_string(i - 1) + "]" : member_path(p, m.key()));
                }
            };
            all(all, t.doc->root(), "$");
            fill(*d, row ? row->path : "$");
            if (n > kOpenAllMost) status_.notify("Opened as far as " + std::to_string(kOpenAllMost) + " values");
        } else if (shift && k.key == SDLK_M) {  // zM: all closed
            t.open = {"$"};
            fill(*d, row ? row->path : "$");
        } else if (!shift && k.key == SDLK_A) {
            toggle(-1);
        } else if (!shift && k.key == SDLK_O) {
            toggle(1);
        } else if (!shift && k.key == SDLK_C) {
            toggle(0);
        }
        return took();
    }
    if (t.y) {  // yp: the line's path; yy: its value, as JSON
        t.y = false;
        if (!shift && (k.key == SDLK_P || k.key == SDLK_Y) && row && !row->more) {
            std::string s = row->path;
            if (k.key == SDLK_Y) s.clear(), json::dump(s, row->v);
            input_.clip_set(s);
            clip_ = s;
            status_.notify(k.key == SDLK_P ? "Copied " + s : std::string("Copied the value"));
        }
        return took();
    }
    if (!shift && k.key == SDLK_Z) return t.z = true, took();
    if (!shift && k.key == SDLK_Y) return t.y = true, took();
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) return toggle(-1), took();
    if (!shift && k.key == SDLK_F) {
        const u64 id = d->id;
        std::string jq;
        const bool known = Engine::which_known(host_of(t.path), "jq", &jq);
        status_.ask("Filter (" + std::string(known && !jq.empty() ? "a jq expression" : "jq, or .a.b[3], .a[].name") + ")", t.filter,
                    [this, id](const std::string& e) { filter(id, e); });
        return took();
    }
    if (shift && k.key == SDLK_F) {
        ++t.asked;  // (one still being worked out is taken off too)
        t.running.request_stop();
        if (t.filter.empty()) return status_.notify("No filter"), took();
        t.doc = t.whole, t.filter.clear(), t.engine.clear(), t.results = 0;
        t.open = {"$"};
        fill(*d, "$");
        return took();
    }
    if (!shift && k.key == SDLK_T && row) {
        table(*d, row->v, row->path);
        return took();
    }
    return false;
}

std::string JsonTreeFeature::host_of(const std::string& path) {
    std::string host, there;
    if (is_remote(path) && split_remote(path, &host, &there)) return host;
    return {};
}

// A filter on a tab's file: jq where it is installed (on the file's
// machine: the file's text given it), else blit's own paths.
void JsonTreeFeature::filter(u64 doc, const std::string& expr) {
    Doc* d = docs_.find_doc(doc);
    if (!d || !d->jtree) return;
    JsonTab& t = *d->jtree;
    if (expr.find_first_not_of(' ') == std::string::npos) return;
    const std::string host = host_of(t.path);
    std::shared_ptr<json::Doc> whole = t.whole;
    // (the whole file's text, as jq's input: written back from what was read)
    t.running.request_stop();
    const u64 asked = ++t.asked;
    ++working_;
    t.running = tasks_.job([this, doc, asked, host, whole, expr](std::stop_token stop) -> std::function<void()> {
        Read done;
        done.doc = doc, done.asked = asked, done.filter = expr;
        std::vector<std::string> results;
        if (!Engine::which(host, "jq").empty()) {
            std::string input, out, err, why;
            json::dump(input, whole->root());
            int code = 0;
            done.engine = "jq";
            if (!engine_capture(host, {"jq", "-c", expr}, input, 60'000, stop, &out, &err, &code, &why)) done.why = "jq: " + why;
            else if (code != 0) done.why = "jq: " + err.substr(0, err.find('\n'));
            else
                for (size_t at = 0; at < out.size();) {
                    size_t nl = out.find('\n', at);
                    if (nl == std::string::npos) nl = out.size();
                    if (nl > at) results.push_back(out.substr(at, nl - at));
                    at = nl + 1;
                }
        } else {
            std::vector<json::Value> got;
            done.engine = "blit";
            if (!path_filter(whole->root(), expr, &got, &done.why)) done.why = "Filter: " + done.why;
            for (const json::Value v : got) {
                std::string s;
                json::dump(s, v);
                results.push_back(std::move(s));
            }
        }
        if (done.why.empty()) {
            std::string text;
            if (results.size() == 1) text = results.front();
            else {
                text = "[";
                for (size_t i = 0; i < results.size(); ++i) text += (i ? "," : "") + results[i];
                text += "]";
            }
            done.results = results.size();
            auto r = std::make_shared<json::Doc>();
            if (r->parse(std::move(text))) done.doc_read = std::move(r);
            else done.why = "The filter's answer is not JSON";
        }
        return [this, done = std::move(done)]() mutable { taken(done); };
    });
}

namespace {

constexpr u64 kTableRowsMost = 1'000'000;  // (an array's items as a table's rows, at most)

// An array's items (of objects: their keys the columns; of values: one
// column), or an object's members, as a table; null when stopped. (On a worker.)
std::unique_ptr<SqlTable> table_of(json::Value v, const std::stop_token& stop) {
    std::vector<std::string> names;
    std::unordered_map<std::string, size_t> col;
    bool objects = false;
    size_t looked = 0;
    for (const json::Value m : v) {
        if (looked++ > 1000) break;
        if (!m.is_object()) continue;
        objects = true;
        for (const json::Value f : m)
            if (col.emplace(std::string(f.key()), names.size()).second) names.emplace_back(f.key());
    }
    const bool members = v.is_object() && !objects;
    if (!objects) names = members ? std::vector<std::string>{"key", "value"} : std::vector<std::string>{"value"};
    auto t = std::make_unique<SqlTable>(names, "json");
    auto text = [](json::Value x) {
        if (!x.exists() || x.type() == json::Type::Null) return std::string();
        if (x.is_string()) return std::string(x.str());
        std::string s;
        json::dump(s, x);
        return s;
    };
    // (each value's kind, for the columns' types: numbers are numbers, the rest text)
    SqlTable* raw = t.get();
    auto kind = [raw](size_t c, json::Value x) {
        if (!x.exists() || x.type() == json::Type::Null) return;
        if (x.is_number()) {
            std::string s;
            json::dump(s, x);
            raw->saw(c, s.find_first_of(".eE") == std::string::npos ? 1 : 2);
        } else {
            raw->saw(c, 4);
        }
    };
    std::vector<std::string> cells(names.size());
    u64 at = 0;
    for (const json::Value m : v) {
        if (at == kTableRowsMost) break;
        if (at++ % 1024 == 0 && stop.stop_requested()) return nullptr;
        std::ranges::fill(cells, std::string());
        if (objects && m.is_object()) {
            for (const json::Value f : m)
                if (const auto it = col.find(std::string(f.key())); it != col.end()) cells[it->second] = text(f), kind(it->second, f);
        } else if (members) {
            cells[0] = std::string(m.key()), cells[1] = text(m);
            raw->saw(0, 4), kind(1, m);
        } else if (!objects) {
            cells[0] = text(m), kind(0, m);
        } else {
            continue;
        }
        t->add(cells);
    }
    t->done();
    return t;
}

}  // namespace

// t: an array or an object as a table, in a tab of its own.
void JsonTreeFeature::table(Doc& d, json::Value v, const std::string& path) {
    if (!v.is_array() && !v.is_object()) return status_.notify("Not an array: no table");
    ++working_;
    tasks_.job([this, v, keep = d.jtree->doc, title = d.jtree->name + " " + path](std::stop_token stop) -> std::function<void()> {
        auto made = std::make_shared<std::unique_ptr<SqlTable>>(table_of(v, stop));
        return [this, made, title, all = static_cast<u64>(v.size()), keep] {  // (keep: what the values are in, till the table is made)
            --working_;
            if (!*made) return;
            panels_.table_show_source(title, std::move(*made));
            if (all > kTableRowsMost) status_.notify("The first " + std::to_string(kTableRowsMost) + " of " + std::to_string(all) + " items");
        };
    });
}

}  // namespace blit
