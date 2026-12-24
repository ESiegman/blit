// The design seen from the sources it was written in, where those are
// Veryl's, Amaranth's or SpinalHDL's (hdlgen.hpp): which of the project's
// files are theirs and which Verilog they made, kept up as they change;
// jumps into generated Verilog led on to the original; the name at the
// cursor of an original as its Verilog has it; problems found in generated
// Verilog put where it came from; and "Show the Verilog made from this line".
#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include <SDL3/SDL.h>

#include "apphdl.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hdlgen.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

struct HdlFeature::HdlGenUi {
    // The project's files of those languages, looked for again some seconds after the last time.
    std::string root;  // the folder looked through, and the one the file in front is in when that is outside it
    u64 at_ns = 0;
    std::vector<const HdlFrontend*> langs;
    HdlGenFiles files;
    // Whether a Verilog source is one of theirs, as of its change time.
    std::map<std::string, std::pair<i64, bool>> wrote;
    std::vector<std::string> made;  // those that are, the newest first
    // The design as last put together: its index, and each original's state then.
    std::shared_ptr<const HdlIndex> ix;
    std::vector<std::pair<std::string, u64>> state;
    std::shared_ptr<const HdlOrigins> from;
    // The same for a generated file that is no part of the design (a simulator's own copy), a problem's.
    std::string other;
    i64 other_stamp = 0;
    std::shared_ptr<const HdlOrigins> other_from;
};

namespace {

constexpr u64 kHead = 64 * 1024;  // (as much of a source as is looked at for what it imports)

i64 stamp_of(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) ? static_cast<i64>(info.modify_time) : 0;
}

std::string line_at(const std::string& text, u32 line) {
    size_t at = 0;
    for (u32 l = 1; l < line; ++l) {
        at = text.find('\n', at);
        if (at == std::string::npos) return {};
        ++at;
    }
    std::string s = text.substr(at, text.find('\n', at) - at);
    const size_t lead = s.find_first_not_of(" \t");
    return lead == std::string::npos ? std::string() : s.substr(lead);
}

std::string leaf_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }

}  // namespace

// The project's sources in those languages and the Verilog they made; null
// when it has none of them (its folder is no such project, nor is the file in front one of theirs).
HdlFeature::HdlGenUi* HdlFeature::hdl_gen() {
    if (!gen_) gen_ = std::make_shared<HdlGenUi>();
    HdlGenUi& g = *gen_;
    const std::string* open = workspace_.open_folder();
    if (open && is_remote(*open)) return nullptr;
    const Doc* d = docs_.front_doc();
    const std::string front = d && !d->ed.path.empty() && !is_remote(d->ed.path) ? full_path(d->ed.path) : std::string();
    std::string beside;  // (the folder of an original that is not in the folder worked in)
    const HdlFrontend* mine = nullptr;
    if (!front.empty() && hdl_frontend_of(front)) {
        const std::string head = d->ed.buf.text(0, std::min<u64>(d->ed.buf.size(), kHead));
        mine = hdl_frontend_of(front, &head);
        if (mine && !(open && front.starts_with(*open + "/"))) beside = front.substr(0, front.rfind('/'));
    }
    const std::string root = (open ? *open : std::string()) + "\n" + beside;
    const u64 now = SDL_GetTicksNS();
    if (root != g.root || !g.at_ns || now - g.at_ns > 2'000'000'000 || (mine && std::ranges::find(g.langs, mine) == g.langs.end())) {
        g.root = root, g.at_ns = now;
        g.langs.clear();
        auto list = [](const std::string& dir) {
            std::vector<std::pair<std::string, bool>> out;
            for (const FsEntry& e : fs_list(dir)) out.emplace_back(e.name, e.dir);
            return out;
        };
        if (open) {
            std::vector<std::string> names;
            for (const auto& [name, folder] : list(*open))
                if (!folder) names.push_back(name);
            g.langs = hdl_frontends_in(names, [&](const std::string& n) {
                std::string text;
                fs_read(*open + "/" + n, &text, 1u << 20);
                return text;
            });
        }
        if (mine && std::ranges::find(g.langs, mine) == g.langs.end()) g.langs.push_back(mine);
        g.files = {};
        g.made.clear();
        if (!g.langs.empty()) {
            for (const std::string& dir : {open ? *open : std::string(), beside}) {
                if (dir.empty()) continue;
                HdlGenFiles f = hdl_gen_files(dir, g.langs, list);
                g.files.originals.insert(g.files.originals.end(), f.originals.begin(), f.originals.end());
                g.files.verilog.insert(g.files.verilog.end(), f.verilog.begin(), f.verilog.end());
            }
            std::vector<std::pair<i64, std::string>> made;
            for (const std::string& f : g.files.verilog) {
                auto [it, fresh] = g.wrote.try_emplace(f, i64{-1}, false);
                const i64 at = stamp_of(f);
                if (it->second.first != at) {
                    std::string text;
                    it->second = {at, fs_read(f, &text, 16u << 20) && hdl_frontend_wrote(text)};
                }
                if (it->second.second) made.emplace_back(-at, f);
            }
            std::ranges::sort(made);
            for (auto& [at, f] : made) g.made.push_back(std::move(f));
        }
    }
    return g.langs.empty() ? nullptr : &g;
}

// The generated Verilog of a project with no file list, for the index: the newest first.
std::vector<std::string> HdlFeature::hdl_generated() {
    const HdlGenUi* g = hdl_gen();
    return g ? g->made : std::vector<std::string>();
}

// The design as its waves and its hierarchy look at it: its index, and
// where each part of it came from (null for a design written in Verilog or
// VHDL). A design not built yet has the modules its sources declare.
HdlFeature::HdlView HdlFeature::hdl_view() {
    HdlView v{hdl_index_now(), nullptr};
    if (hdl_far_view(&v)) return v;  // (another machine's: put together with its index, on the worker that read it)
    HdlGenUi* g = hdl_gen();
    if (!g) return v;
    std::vector<std::pair<std::string, u64>> state;
    std::map<std::string, u64> open;
    for (Doc* d : docs_.open_docs())
        if (!d->loading && !d->ed.path.empty()) open.try_emplace(full_path(d->ed.path), d->ed.revision());
    for (const std::string& f : g->files.originals) {
        const auto d = open.find(f);
        state.emplace_back(f, d != open.end() ? d->second * 2 + 1 : static_cast<u64>(stamp_of(f)) * 2);
    }
    if (!g->from || g->ix != v.ix || g->state != state) {
        auto texts = std::make_shared<HdlTexts>();
        for (const std::string& f : g->files.originals)
            if (std::string text; hdl_text(f, &text)) (*texts)[f] = std::move(text);
        std::vector<HdlMadeFile> made;
        std::set<std::string> seen;
        for (const auto& [f, part] : v.ix ? hdl_design_files() : decltype(hdl_design_files()){}) {
            HdlMadeFile m;
            m.path = f;
            if (!seen.insert(f).second || !hdl_text(f, &m.text) || !hdl_frontend_wrote(m.text)) continue;
            m.map_path = hdl_map_path(f, m.text);
            if (!m.map_path.empty()) fs_read(m.map_path, &m.map, 64u << 20);
            made.push_back(std::move(m));
        }
        g->from = std::make_shared<const HdlOrigins>(v.ix, made, std::move(texts));
        g->ix = v.ix, g->state = std::move(state);
    }
    v.from = g->from;
    v.ix = v.from->index();
    if (v.ix->modules.empty()) v.ix = nullptr;
    return v;
}

// A place of the design gone to: in the original of it, where it is in generated Verilog.
void HdlFeature::hdl_go(const std::string& file, u32 line, u32 col) {
    HdlPlace at{file, line, col};
    if (const HdlView v = hdl_view(); v.from) v.from->place(HdlPlace(at), &at);
    docs_.go_to(at.file, std::max<u32>(at.line, 1), std::max<u32>(at.col, 1));
}

// The same for a netlist's node: by its module and its name first (yosys
// puts wires together, and gives one the place of another).
void HdlFeature::hdl_go_name(const std::string& module, const std::string& name, const std::string& file, u32 line, u32 col) {
    HdlPlace at;
    if (const HdlView v = hdl_view(); !name.empty() && v.from && v.from->name_place(module, name, &at)) return void(docs_.go_to(at.file, at.line, std::max<u32>(at.col, 1)));
    hdl_go(file, line, col);
}

// Whether a tab is one of those languages' sources.
bool hdl_original(const Doc& d) {
    if (!hdl_frontend_of(d.ed.path)) return false;
    const std::string head = d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), kHead));
    return hdl_frontend_of(d.ed.path, &head) != nullptr;
}

// The name at the cursor of an original, in each module made from the one
// the cursor is in (a class is one for each set of its parameters).
bool HdlFeature::hdl_original_names(std::vector<std::pair<std::string, std::string>>* out, bool instances) {
    const Doc* d = docs_.front_doc();
    const HdlView v = hdl_view();
    const Buffer& buf = d->ed.buf;
    const u64 at = d->ed.cursor(), line = buf.line_of(at), start = buf.line_start(line);
    const std::string text = buf.text(start, d->ed.line_end(line) - start), file = full_path(d->ed.path);
    const std::vector<const HdlModule*> made = v.from ? v.from->made_here(file, static_cast<u32>(line + 1)) : std::vector<const HdlModule*>();
    if (made.empty()) return status_.notify("No module of the design here", 1), false;
    bool instance = false;
    std::string written;
    for (const HdlModule* m : made) {
        HdlOrigins::Named n;
        if (!v.from->name_at(*m, file, static_cast<u32>(line + 1), text, static_cast<size_t>(at - start), &n)) continue;
        if (n.instance && !instances) instance = true, written = n.written;
        else out->emplace_back(m->name, n.made);
    }
    if (!out->empty()) return true;
    const std::string here = v.from->original_here(file, static_cast<u32>(line + 1));
    if (instance) status_.notify(written + " is an instance in " + here + ", not a signal", 1);
    else status_.notify("No signal of " + here + " at the cursor", 1);
    return false;
}

// Problems a tool found in generated Verilog, each put at the line it was
// made from, the Verilog's own place a note of it.
void HdlFeature::hdl_problems_original(std::vector<BuildProblem>* found) {
    // (A test of the language's own, which its tool gives no line of: named by the language, in small letters.)
    auto own_test = [](const BuildProblem& p) -> const HdlFrontend* {
        if (p.code != "test") return nullptr;
        for (const HdlFrontend& l : hdl_frontends())
            if (l.test_at && str_lower(l.name) == leaf_of(p.path)) return &l;
        return nullptr;
    };
    if (std::ranges::none_of(*found, [&](const BuildProblem& p) { return hdl_source_name(p.path) || own_test(p); })) return;
    HdlView v;
    bool looked = false;
    for (BuildProblem& p : *found) {
        if (const HdlFrontend* lang = own_test(p)) {
            const HdlGenUi* g = hdl_gen();
            const size_t colon = p.message.find(": ");
            if (!g || colon == std::string::npos) continue;
            const std::string test = p.message.substr(0, colon), said = p.message.substr(colon + 2);
            for (const std::string& f : g->files.originals) {
                std::string text;
                HdlPlace at;
                if (hdl_frontend_of(f) != lang || !hdl_text(f, &text) || !lang->test_at(text, test, said, &at)) continue;
                p.path = f, p.line = at.line, p.col = at.col;
                break;
            }
            continue;
        }
        if (!hdl_source_name(p.path)) continue;
        if (!looked) v = hdl_view(), looked = true;
        if (!v.from) return;
        std::shared_ptr<const HdlOrigins> from = v.from;
        if (!from->wrote(p.path)) {
            if (is_remote(p.path) || !gen_) continue;
            HdlGenUi& g = *gen_;
            if (const i64 at = stamp_of(p.path); g.other != p.path || g.other_stamp != at || !g.other_from) {
                g.other = p.path, g.other_stamp = at;
                HdlMadeFile m;
                m.path = p.path;
                if (!fs_read(p.path, &m.text, 16u << 20)) continue;
                m.map_path = hdl_map_path(m.path, m.text);
                if (!m.map_path.empty()) fs_read(m.map_path, &m.map, 64u << 20);
                auto texts = std::make_shared<HdlTexts>();
                for (const std::string& f : g.files.originals)
                    if (std::string text; hdl_text(f, &text)) (*texts)[f] = std::move(text);
                g.other_from = std::make_shared<const HdlOrigins>(std::make_shared<const HdlIndex>(hdl_index({{m.path, m.text}})), std::vector<HdlMadeFile>{m}, std::move(texts));
            }
            from = g.other_from;
        }
        auto move = [&](std::string* path, u32* line, u32* col) {
            HdlPlace at;
            if (!from->place({*path, *line, *col}, &at)) return false;
            *path = at.file, *line = at.line, *col = at.col;
            return true;
        };
        const HdlFrontend* lang = from->wrote(p.path);
        BuildNote was;
        was.path = p.path, was.line = p.line, was.col = p.col;
        was.message = std::string("in the Verilog ") + (lang ? lang->name : "") + " made";
        if (!move(&p.path, &p.line, &p.col)) continue;
        for (BuildNote& n : p.notes) move(&n.path, &n.line, &n.col);
        p.notes.insert(p.notes.begin(), std::move(was));
        p.fixes.clear();  // (a fix of the generated text is no fix)
    }
}

// "Show the Verilog made from this line": from an original, the places its
// line made; from generated Verilog, the line it was made from.
void HdlFeature::hdl_made_here() {
    if (hdl_wait_far([this] { hdl_made_here(); })) return;
    const Doc* d = docs_.front_doc();
    if (!d) return;
    const HdlView v = hdl_view();
    const std::string file = is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path);
    const u64 at = d->ed.cursor(), l = d->ed.buf.line_of(at);
    const u32 line = static_cast<u32>(l + 1), col = static_cast<u32>(at - d->ed.buf.line_start(l)) + 1;
    if (!hdl_original(*d)) {
        HdlPlace from;
        if (!v.from || !v.from->wrote(file)) {
            std::string langs;
            for (const HdlFrontend& x : hdl_frontends()) langs += (langs.empty() ? "" : &x == &hdl_frontends().back() ? " or " : ", ") + std::string(x.name);
            return status_.notify("Not in a source in " + langs + ", nor in Verilog one of them made", 1);
        }
        if (!v.from->place({file, line, col}, &from)) return status_.notify("Nothing says what this line was made from", 1);
        return void(docs_.go_to(from.file, from.line, std::max<u32>(from.col, 1)));
    }
    std::vector<HdlPlace> made = v.from ? v.from->made_places(file, line) : std::vector<HdlPlace>();
    if (made.empty()) {
        const HdlFrontend* lang = hdl_frontend_of(file);
        const bool any = gen_ && !gen_->made.empty();
        return status_.notify(any ? std::string("No Verilog was made from this line") : std::string("No Verilog has been made yet: build the design (") + (lang ? lang->make : "") + ")", 1);
    }
    if (made.size() == 1) return void(docs_.go_to(made[0].file, made[0].line, std::max<u32>(made[0].col, 1)));
    std::vector<std::string> items;
    std::map<std::string, std::string> texts;
    for (const HdlPlace& p : made) {
        auto [it, fresh] = texts.try_emplace(p.file);
        if (fresh) hdl_text(p.file, &it->second);
        items.push_back(leaf_of(p.file) + ":" + std::to_string(p.line) + ": " + line_at(it->second, p.line));
    }
    status_.choose("The Verilog made from this line", std::move(items), [this, made](int i) {
        if (i >= 0 && static_cast<size_t>(i) < made.size()) docs_.go_to(made[static_cast<size_t>(i)].file, made[static_cast<size_t>(i)].line, std::max<u32>(made[static_cast<size_t>(i)].col, 1));
    });
}

}  // namespace blit
