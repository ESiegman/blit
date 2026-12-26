// The HDL path map between a design's sources and its waves (hdlindex.hpp
// maps a dump's names to the places that declare them): a signal in the
// source added to a wave tab (the instance chosen where the design has
// several), a signal's drivers and loads in its module's source (gD in a
// wave tab, or from the source), a schematic's net added to the waves
// (g w), and the values at the wave cursor drawn after each line of a
// module's source that names its signals, for the instance chosen in the
// waves (the one the row chosen there is of, else the first).
#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <set>
#include <tuple>

#include <SDL3/SDL.h>

#include "apphdl.hpp"
#include "cxxtext.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "hdlgen.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "wavetabs.hpp"

namespace blit {

// A wave tab's variables as the sources name them: by module, the
// instances' paths in the dump ("tb.u_top.u_rx"), and in each the signals'
// names and their variables.
struct HdlWaveMap {
    size_t vars = 0;
    std::shared_ptr<const HdlIndex> ix;
    std::map<std::string, std::map<std::string, std::map<std::string, u32>>> of;
    std::vector<std::pair<std::string, std::string>> var_at;  // (each variable's module and instance; "" none)
};

struct HdlFeature::HdlWaves {
    using Map = HdlWaveMap;
    std::map<u64, Map> maps;  // by the wave tab's doc
    struct Notes {
        u64 doc = 0;  // the source's
        u64 key[8] = {};
        std::vector<std::pair<u64, std::vector<u32>>> lines;
        std::vector<std::string> texts;
        // Whether each line, from the first, starts in a block comment (as far as has been shown), of this revision of the text.
        std::vector<bool> in_comment;
        u64 comments_of = 0;
        bool comment_open = false;  // (at the end of the last of them)
    };
    Notes notes[kMaxViews];  // (each split's own, as the frame points into them: one file can be in two, each at other lines)
    std::vector<GridNote> view_notes[kMaxViews];
    // (the index the values are drawn from, looked at again a second after
    // the last look: it stats each source file)
    std::shared_ptr<const HdlIndex> ix;
    std::shared_ptr<const HdlOrigins> from;  // (where it came from, for one other sources made)
    u64 ix_ns = 0;
};

namespace {

bool hdl_source(std::string_view path) { return path.ends_with(".sv") || path.ends_with(".v") || path.ends_with(".svh") || path.ends_with(".vh") || vhdl_source_name(path); }

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

// The module of the index a place in a file is in: the last that starts at or before its line.
const HdlModule* module_at(const HdlIndex& ix, const std::string& file, u32 line, u32* end_line) {
    const HdlModule* best = nullptr;
    u32 next = ~0u;
    for (const auto& [name, m] : ix.modules) {
        if (m.at.file != file) continue;
        if (m.at.line <= line && (!best || m.at.line > best->at.line)) best = &m;
    }
    if (!best) {  // (a VHDL architecture in a file of its own, its entity in another: the entity whose signals it declares there)
        u32 nearest = 0;
        for (const auto& [name, m] : ix.modules)
            if (m.vhdl)
                for (const auto& [sig, at] : m.signals)
                    if (at.file == file && at.line <= line && at.line >= nearest) best = &m, nearest = at.line;
        if (end_line) *end_line = ~0u;
        return best;
    }
    for (const auto& [name, m] : ix.modules)
        if (m.at.file == file && m.at.line > best->at.line) next = std::min(next, m.at.line);
    if (end_line) *end_line = next;
    return best;
}

// What a line of code ends with, its comment left out: up to its last
// character that is not a space ("" for a blank line, or a directive's).
std::string code_end(std::string_view line, bool vhdl) {
    bool in_string = false;
    size_t end = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (in_string) {
            if (c == '\\' && !vhdl) ++i;
            else if (c == '"') in_string = false;
        } else if (c == '"') {
            in_string = true;
        } else if (c == (vhdl ? '-' : '/') && i + 1 < line.size() && line[i + 1] == c) {
            break;
        }
        if (c != ' ' && c != '\t' && c != '\r') end = std::min(i + 1, line.size());
    }
    const std::string_view code = str_trim(line.substr(0, end));
    return code.starts_with('`') ? std::string() : std::string(code);
}

// Whether a line after one of code that ends so goes on with its expression
// (`if (a &&`, `y <= x when`), and does not start a statement.
bool goes_on(std::string_view end, bool vhdl) {
    if (end.empty() || end.ends_with("@*")) return false;
    if (vhdl) {
        if (end.ends_with("=>")) return false;  // (a case's choice: its statement comes next)
        size_t b = end.size();
        while (b > 0 && word_char(end[b - 1])) --b;
        const std::string word = str_lower(end.substr(b));
        for (const std::string_view w : {"and", "or", "xor", "nand", "nor", "xnor", "not", "if", "elsif", "when", "while", "until", "return", "assert", "mod", "rem", "sll", "srl"})
            if (word == w) return true;
    }
    return std::string_view(vhdl ? "(,=&+-*/<>" : "(,=&|^~!+-*/%<>?[").find(end.back()) != std::string_view::npos;
}

// The words of a line that are names (not in a comment or a string, not a
// number, not a part after a dot, as `.port(` is), each with its column.
std::vector<std::pair<size_t, std::string_view>> names_in(std::string_view text, bool vhdl) {
    std::vector<std::pair<size_t, std::string_view>> out;
    bool in_string = false;
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (in_string) {
            if (c == '\\' && !vhdl) ++i;
            else if (c == '"') in_string = false;
            ++i;
            continue;
        }
        if (c == '"') {
            in_string = true;
            ++i;
            continue;
        }
        if (c == (vhdl ? '-' : '/') && i + 1 < text.size() && text[i + 1] == c) break;
        if (vhdl && c == '\'' && i + 2 < text.size() && text[i + 2] == '\'') {  // (a character: '1', '"')
            i += 3;
            continue;
        }
        if (c == '\'' || std::isdigit(static_cast<unsigned char>(c))) {  // (a number: 8'hff, 3'd7, 12)
            ++i;
            while (i < text.size() && (word_char(text[i]) || text[i] == '\'')) ++i;
            continue;
        }
        if (!word_char(c) || c == '$') {
            ++i;
            if (c == '$' || c == '`')
                while (i < text.size() && word_char(text[i])) ++i;  // ($display, `define)
            continue;
        }
        size_t e = i;
        while (e < text.size() && word_char(text[e])) ++e;
        size_t b = i;
        while (b > 0 && text[b - 1] == ' ') --b;
        if (!(b > 0 && text[b - 1] == '.')) out.push_back({i, text.substr(i, e - i)});
        i = e;
    }
    return out;
}

// Whether a line only declares the name at a column of it, besides the
// place its declaration is taken to be: the port list of Verilog 1995,
// with no directions in it (`module m(clk, q);`), and `output [3:0] q;`
// beside `reg [3:0] q;`.
bool declares_again(std::string_view line, size_t col, bool header) {
    const size_t lead = line.find_first_not_of(" \t");
    const std::string_view t = line.substr(std::min(lead, line.size()));
    if (header) return t.starts_with("module") && t.find("put ") == std::string_view::npos && t.find("inout") == std::string_view::npos && col < line.find(';');
    static constexpr std::string_view kWords[] = {"input", "output", "inout", "wire", "reg", "logic"};
    return std::ranges::any_of(kWords, [&](std::string_view w) { return t.starts_with(w) && t.size() > w.size() && (t[w.size()] == ' ' || t[w.size()] == '['); }) &&
           line.substr(0, col).find('=') == std::string_view::npos && std::ranges::count(line.substr(0, col), '[') == std::ranges::count(line.substr(0, col), ']');
}

// What a line of an original says at the waves' cursor: each name of it
// that is a signal of a module made from the one it is in, and its value,
// in the instance of the row chosen in the waves where that is one of them.
std::string original_values(const HdlWaveMap& map, const HdlOrigins* from, WaveView& v, i64 chosen, const std::string& file, u32 line, const std::string& text, bool* partial) {
    if (!from || text.find_first_not_of(" \t") == std::string::npos) return {};
    const HdlModule* m = nullptr;
    const std::map<std::string, u32>* sigs = nullptr;
    const auto* row = chosen >= 0 && static_cast<size_t>(chosen) < map.var_at.size() ? &map.var_at[static_cast<size_t>(chosen)] : nullptr;
    for (const HdlModule* x : from->made_here(file, line)) {
        const auto of = map.of.find(x->name);
        if (of == map.of.end() || of->second.empty()) continue;
        const bool mine = row && row->first == x->name && of->second.contains(row->second);
        if (m && !mine) continue;
        m = x, sigs = mine ? &of->second.at(row->second) : &of->second.begin()->second;
    }
    if (!m) return {};
    std::string said;
    std::vector<std::string> seen;
    for (const HdlOrigins::Named& n : from->names(*m, file, line, text)) {
        const auto s = sigs->find(n.made);
        if (n.instance || s == sigs->end() || std::ranges::find(seen, n.made) != seen.end()) continue;
        seen.push_back(n.made);
        std::string value;
        if (!WaveTabs::value_at_cursor(v, s->second, &value)) {
            *partial = true;
            continue;
        }
        if (value.empty()) continue;
        if (width_of(value) > 24) value = value.substr(0, 23) + "\xE2\x80\xA6";
        said += (said.empty() ? "" : ", ") + n.written + " = " + value;
    }
    return said;
}

}  // namespace

// A wave tab's variables mapped to the sources (made again when the dump
// has more of them, or the sources changed).
const HdlWaveMap* HdlFeature::hdl_wave_map(WaveView& v, u64 doc, std::shared_ptr<const HdlIndex> ix) {
    if (!hdlw_) hdlw_ = std::make_shared<HdlWaves>();
    if (!ix) ix = hdl_view().ix;
    if (!ix) return nullptr;
    HdlWaveMap& m = hdlw_->maps[doc];
    if (m.ix == ix && m.vars == WaveTabs::var_count(v)) return &m;
    const std::vector<std::string> paths = WaveTabs::var_paths(v);
    m = {};
    m.ix = ix, m.vars = paths.size();
    m.var_at.resize(paths.size());
    // (A signal's own name first; else the one a tool made from it, where there is one alone: of
    // state_q_0 and state_q_1, neither is state_q.)
    std::map<std::tuple<std::string, std::string, std::string>, std::pair<u32, u32>> made;  // (module, instance, name: the first, how many)
    for (u32 i = 0; i < paths.size(); ++i) {
        const std::string& p = paths[i];
        HdlPlace at;
        HdlPathSignal sig;
        if (!hdl_path_place(*ix, p, &at, nullptr, &sig) || sig.name.empty()) continue;
        const size_t dot = p.rfind('.');
        std::string inst = dot == std::string::npos ? std::string() : p.substr(0, dot);
        if (inst == "TOP" && sig.module != "TOP") inst += "." + sig.module;  // (Verilator's scope around the top, its ports in it: the top's own)
        if (sig.made) ++made.try_emplace({sig.module, inst, sig.name}, i, 0).first->second.second;
        else m.of[sig.module][inst].try_emplace(sig.name, i);
        m.var_at[i] = {sig.module, inst};
    }
    for (const auto& [of, var] : made)
        if (var.second == 1) m.of[std::get<0>(of)][std::get<1>(of)].try_emplace(std::get<2>(of), var.first);
    return &m;
}

void HdlFeature::hdl_wave_add(const std::string& module, const std::string& name) { hdl_wave_add_any({{module, name}}); }

// A signal added to the waves, by its module and its name in it: the same
// one in several, where a class of an original made several modules.
void HdlFeature::hdl_wave_add_any(const std::vector<std::pair<std::string, std::string>>& which) {
    if (which.empty()) return;
    const auto& [module, name] = which.front();
    u64 doc = 0;
    WaveView* v = hdl_tools_.wave_in_use(&doc);
    if (!v) return status_.notify("No wave tab is open to add " + name + " to", 1);
    const HdlWaveMap* m = hdl_wave_map(*v, doc);
    if (!m) return status_.notify("No Verilog or VHDL sources found: no file list (files.f) in the working folder", 1);
    std::vector<std::pair<std::string, u32>> found;  // (each instance with the signal: its path, its variable)
    for (const auto& [in, sig] : which) {
        const HdlModule* hm = hdl_module_named(*m->ix, in);
        if (const auto mod = m->of.find(hm ? hm->name : in); mod != m->of.end())
            for (const auto& [inst, sigs] : mod->second)
                if (const auto s = sigs.find(sig); s != sigs.end()) found.push_back({inst, s->second});
    }
    if (found.empty()) return status_.notify("The waves have no " + name + " of " + module + " (" + WaveTabs::path(*v).substr(WaveTabs::path(*v).rfind('/') + 1) + ")", 1);
    auto add = [this, doc](u32 var) {
        u64 now = 0;
        WaveView* w = hdl_tools_.wave_in_use(&now);
        if (!w || now != doc) return;
        hdl_tools_.wave_add_var(*w, var);
        layout_.tab_to_front(doc);  // (brought to the front of its split, the keys left where they are)
        status_.redraw();
    };
    if (found.size() == 1) return add(found.front().second);
    std::vector<std::string> items;
    for (const auto& [inst, var] : found) items.push_back(inst + "." + name);
    status_.choose("Add to the waves: which instance", std::move(items), [found, add](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) add(found[static_cast<size_t>(i)].second);
    });
}

// The name at the cursor in a Verilog source, and the module it is in.
bool HdlFeature::hdl_name_here(std::string* module, std::string* name, bool instances) {
    Doc* d = docs_.front_doc();
    if (d && hdl_original(*d)) {  // (a source that Verilog is made from: the first module made from the one here)
        std::vector<std::pair<std::string, std::string>> all;
        if (!hdl_original_names(&all, instances)) return false;
        *module = all.front().first, *name = all.front().second;
        return true;
    }
    if (!d || d->wave || d->sch || !hdl_source(d->ed.path)) {
        status_.notify("Not in a Verilog, SystemVerilog or VHDL source", 1);
        return false;
    }
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    const std::string file = full_path(d->ed.path);
    const Buffer& buf = d->ed.buf;
    const u64 at = d->ed.cursor(), line = buf.line_of(at), start = buf.line_start(line);
    const std::string text = buf.text(start, d->ed.line_end(line) - start);
    size_t b = static_cast<size_t>(at - start), e = b;
    while (b > 0 && word_char(text[b - 1])) --b;
    while (e < text.size() && word_char(text[e])) ++e;
    if (e == b) {
        status_.notify("No name at the cursor", 1);
        return false;
    }
    *name = text.substr(b, e - b);
    const HdlModule* m = ix ? module_at(*ix, file, static_cast<u32>(line + 1), nullptr) : nullptr;
    if (!m) {
        // (A file the project's file list leaves out, a testbench beside it:
        // the design's index has none of it. Said, with the list put right
        // at a click: the file added at its end, relative to the list.)
        std::string list;
        const std::shared_ptr<const FileList> fl = hdl_project_list(&list);
        if (fl && !list.empty() && std::ranges::find(fl->files, file) == fl->files.end() && !is_remote(list)) {
            const std::string leaf = file.substr(file.rfind('/') + 1), list_leaf = list.substr(list.rfind('/') + 1);
            status_.notify_act(leaf + " isn't in " + list_leaf + ", so the design's index leaves it out", 1, "Add it to " + list_leaf, [this, list, file] {
                const std::string dir = list.substr(0, list.rfind('/') + 1);
                const std::string entry = file.starts_with(dir) ? file.substr(dir.size()) : file;
                std::string had, why;
                if (!fs_read(list, &had)) return status_.notify("Cannot read " + list, 1);
                if (!had.empty() && had.back() != '\n') had += '\n';
                had += entry + "\n";
                if (!fs_write(list, had, &why)) return status_.notify("Cannot write " + list + ": " + why, 1);
                status_.notify("Added " + entry + " to " + list.substr(list.rfind('/') + 1));
            });
            return false;
        }
        status_.notify("No module of the design here", 1);
        return false;
    }
    if (m->vhdl) *name = str_lower(*name);
    if (!m->signals.contains(*name) && !(instances && std::ranges::any_of(m->instances, [&](const HdlInstance& in) { return in.name == *name; }))) {
        if (m->types.contains(*name)) status_.notify(*name + " is a type in " + m->name + ", not a signal", 1);
        else if (const auto v = m->values.find(*name); v != m->values.end()) status_.notify(*name + " is a value of " + v->second + ", not a signal", 1);
        else status_.notify(*name + " is not a signal of " + m->name, 1);
        return false;
    }
    *module = m->name;
    return true;
}

void HdlFeature::hdl_wave_add_here() {
    if (hdl_wait_far([this] { hdl_wave_add_here(); })) return;
    if (const Doc* d = docs_.front_doc(); d && hdl_original(*d)) {
        std::vector<std::pair<std::string, std::string>> all;
        if (hdl_original_names(&all)) hdl_wave_add_any(all);
        return;
    }
    std::string module, name;
    if (hdl_name_here(&module, &name)) hdl_wave_add(module, name);
}

// A signal's drivers and loads in its module's source: each line that names
// it, a driver where it is assigned (`name <=`, `name =`, `assign name`, a
// part of it too) or an instance's output is wired to it, a load where else.
void HdlFeature::hdl_drivers_text(const std::string& module, const std::string& name, const std::string& note, const std::vector<HdlDriverRow>* more) {
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    const auto mit = ix ? ix->modules.find(module) : decltype(ix->modules.end()){};
    if (!ix || mit == ix->modules.end()) return status_.notify("No module " + module + " in the sources", 1);
    const HdlModule& m = mit->second;
    std::string text;
    if (!hdl_text(m.at.file, &text)) return status_.notify("Could not read " + m.at.file, 1);
    u32 end_line = ~0u;
    module_at(*ix, m.at.file, m.at.line, &end_line);
    const auto decl = m.signals.find(name);
    // (an instance's port: whether it is an output, from its module's declaration of it)
    auto port_out = [&](const std::string& mod, const std::string& port) {
        const auto pm = ix->modules.find(mod);
        if (pm == ix->modules.end()) return false;
        const auto p = std::ranges::find(pm->second.ports, port, &HdlPort::name);
        return p != pm->second.ports.end() && p->dir != "input";
    };
    struct Row {
        bool driver;
        u32 line, col;
        std::string text;
    };
    std::vector<Row> rows;
    // (the instance a line's `.port(name)` is in: the last instance started at or before it)
    std::vector<const HdlInstance*> insts;
    for (const HdlInstance& in : m.instances) insts.push_back(&in);
    std::ranges::sort(insts, [](const HdlInstance* a, const HdlInstance* b) { return a->at.line < b->at.line; });
    bool in_block_comment = false;
    std::string before;  // (what the last line of code before this one ends with)
    u32 ln = 1;
    for (size_t at = 0; at <= text.size() && ln < end_line; ++ln) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, nl - at);
        at = nl + 1;
        if (ln < m.at.line) continue;
        std::string as_written;
        if (m.vhdl) {  // (VHDL: -- comments blanked, its names in any case)
            if (const size_t c = line.find("--"); c != std::string::npos) line.resize(c);
            as_written = line;
            line = str_lower(line);
        }
        blank_block_comments(&line, &in_block_comment, m.vhdl);
        const bool continued = goes_on(before, m.vhdl);
        if (std::string end = code_end(line, m.vhdl); !end.empty()) before = std::move(end);
        for (const auto& [col, word] : names_in(line, m.vhdl)) {
            if (word != name) continue;
            if (decl != m.signals.end() && decl->second.line == ln && decl->second.col == col + 1) continue;  // (its declaration)
            if (!m.vhdl && declares_again(line, col, ln == m.at.line)) continue;
            bool driver = false;
            size_t e = col + word.size();
            while (e < line.size() && line[e] == ' ') ++e;
            while (e < line.size() && line[e] == '[') {  // (a part of it: q[3:0] <=)
                int depth = 0;
                for (; e < line.size(); ++e) {
                    if (line[e] == '[') ++depth;
                    else if (line[e] == ']' && --depth == 0) break;
                }
                ++e;
                while (e < line.size() && line[e] == ' ') ++e;
            }
            if (m.vhdl && e < line.size() && line[e] == '(') {  // (a part of it: q(3 downto 0) <=)
                int depth = 0;
                for (; e < line.size(); ++e) {
                    if (line[e] == '(') ++depth;
                    else if (line[e] == ')' && --depth == 0) break;
                }
                ++e;
                while (e < line.size() && line[e] == ' ') ++e;
            }
            if (m.vhdl) {
                // (`name <=` or `name :=` at a statement's start; else wired
                // to an instance's output in its port map, `q => name`)
                size_t s = col;
                while (s > 0 && (line[s - 1] == ' ' || line[s - 1] == '\t')) --s;
                const std::string_view head = std::string_view(line).substr(0, s);
                const bool start = (s == 0 && !continued) || head.ends_with(";") || head.ends_with("begin") || head.ends_with("then") || head.ends_with("else") || head.ends_with("=>") ||
                                   head.ends_with(":") || head.ends_with("generate") || head.ends_with("loop");
                if (start && e + 1 < line.size() && (line.compare(e, 2, "<=") == 0 || line.compare(e, 2, ":=") == 0)) driver = true;
                else if (head.ends_with("=>")) {
                    size_t q = s - 2;
                    while (q > 0 && line[q - 1] == ' ') --q;
                    size_t ps = q;
                    while (ps > 0 && word_char(line[ps - 1])) --ps;
                    const HdlInstance* in = nullptr;
                    for (const HdlInstance* i : insts)
                        if (i->at.line <= ln) in = i;
                    if (in && ps < q)
                        if (const auto pm = ix->modules.find(in->module); pm != ix->modules.end()) {
                            const std::string port = str_lower(line.substr(ps, q - ps));
                            for (const HdlPort& p : pm->second.ports)
                                if (str_lower(p.name) == port) driver = p.dir != "input";
                        }
                }
            } else if (e < line.size() && ((line[e] == '=' && (e + 1 >= line.size() || line[e + 1] != '=')) || line.compare(e, 2, "<=") == 0)) {
                // (`<=` after an `if (` or in a condition is a comparison: only at a statement's start)
                size_t s = col;
                while (s > 0 && (line[s - 1] == ' ' || line[s - 1] == '\t')) --s;
                const std::string_view head = std::string_view(line).substr(0, s);
                const bool start = (s == 0 && !continued) || head.ends_with(";") || head.ends_with("begin") || head.ends_with("else") || head.ends_with(")") || head.ends_with(":") ||
                                   head.ends_with("assign") || head.ends_with("{");
                driver = line[e] == '=' || start;
            }
            if (!driver && !m.vhdl) {  // (wired to an instance's output: .q(name))
                size_t p = col;
                while (p > 0 && line[p - 1] == ' ') --p;
                if (p > 0 && line[p - 1] == '(') {
                    size_t q = p - 1;
                    while (q > 0 && line[q - 1] == ' ') --q;
                    size_t ps = q;
                    while (ps > 0 && word_char(line[ps - 1])) --ps;
                    if (ps > 0 && line[ps - 1] == '.' && ps < q) {
                        const HdlInstance* in = nullptr;
                        for (const HdlInstance* i : insts)
                            if (i->at.line <= ln) in = i;
                        if (in) driver = port_out(in->module, line.substr(ps, q - ps));
                    }
                }
            }
            std::string shown = m.vhdl ? as_written : line;
            const size_t lead = shown.find_first_not_of(" \t");
            shown = lead == std::string::npos ? std::string() : shown.substr(lead);
            rows.push_back({driver, ln, static_cast<u32>(col + 1), shown});
            break;  // (a line once)
        }
    }
    if (rows.empty() && (!more || more->empty())) return status_.notify("Nothing in " + module + " names " + name, 1);
    std::ranges::stable_sort(rows, [](const Row& a, const Row& b) { return a.driver > b.driver; });
    // (Its own lines, each kind first; through the design, the rest of the design's after them.)
    std::vector<HdlDriverRow> all;
    const std::shared_ptr<const HdlOrigins> from = hdl_view().from;
    std::set<std::tuple<std::string, u32>> had;
    // (A line of generated Verilog: the one it was made from, once.)
    auto put = [&](HdlDriverRow r) {
        HdlPlace o;
        if (from && !r.file.empty() && from->place({r.file, r.line, r.col}, &o)) {
            if (!had.emplace(o.file, o.line).second) return;
            const std::string line = from->line_text(o);
            const size_t lead = r.item.find(r.own ? std::to_string(r.line) + ": " : r.file.substr(r.file.rfind('/') + 1) + ":");
            r.item = r.item.substr(0, lead == std::string::npos ? 8 : lead) + (r.own ? "" : o.file.substr(o.file.rfind('/') + 1) + ":") + std::to_string(o.line) + (line.empty() ? "" : ": " + line);
            r.file = o.file, r.line = o.line, r.col = o.col;
        }
        all.push_back(std::move(r));
    };
    for (const u8 kind : {u8{0}, u8{1}, u8{2}}) {
        for (const Row& r : rows)
            if ((r.driver ? 0 : 2) == kind) put({kind, std::string(r.driver ? "drives  " : "reads   ") + std::to_string(r.line) + ": " + r.text, m.at.file, r.line, r.col, true});
        if (more)
            for (const HdlDriverRow& r : *more)
                if (r.kind == kind) put(r);
    }
    std::vector<std::string> items;
    for (const HdlDriverRow& r : all) items.push_back(r.item);
    if (!note.empty()) status_.notify(note, 1);
    status_.choose(name + " in " + module.substr(module.starts_with('\\') ? 1 : 0) + ": drivers and loads" + (more ? " through the design" : ""), std::move(items), [this, all](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size() && !all[static_cast<size_t>(i)].file.empty())
            docs_.go_to(all[static_cast<size_t>(i)].file, all[static_cast<size_t>(i)].line, std::max<u32>(1, all[static_cast<size_t>(i)].col));
    });
}

void HdlFeature::hdl_drivers_here() {
    if (hdl_wait_far([this] { hdl_drivers_here(); })) return;
    if (const Doc* d = docs_.front_doc(); d && hdl_original(*d)) {
        std::vector<std::pair<std::string, std::string>> all;
        if (!hdl_original_names(&all)) return;
        if (all.size() == 1) return hdl_drivers(all[0].first, all[0].second);
        std::vector<std::string> items;  // (each module made from the class the cursor is in)
        for (const auto& [module, name] : all) items.push_back(module.substr(module.starts_with('\\') ? 1 : 0) + "." + name);
        return status_.choose("Drivers and loads: which module", std::move(items), [this, all](int i) {
            if (i >= 0 && static_cast<size_t>(i) < all.size()) hdl_drivers(all[static_cast<size_t>(i)].first, all[static_cast<size_t>(i)].second);
        });
    }
    std::string module, name;
    if (hdl_name_here(&module, &name)) hdl_drivers(module, name);
}

// gD in a wave tab: the signal's drivers and loads, by its path in the dump.
void HdlFeature::hdl_drivers_path(const std::string& path) {
    if (hdl_wait_far([this, path] { hdl_drivers_path(path); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_view().ix;
    HdlPlace at;
    HdlPathSignal sig;
    if (!ix || !hdl_path_place(*ix, path, &at, nullptr, &sig) || sig.name.empty()) return status_.notify("No source declares " + path, 1);
    hdl_drivers(sig.module, sig.name);
}

// After each line on show of a module's source that names its signals, their
// values at the wave cursor (the instance's the row chosen in the waves is
// of, else the first instance's). One note to a line: another's goes first.
void HdlFeature::hdl_wave_marks(FrameDesc& fd, Font& font) {
    if (!workspace_.config().wave_source_values) return;
    u64 wdoc = 0;
    WaveView* v = hdl_tools_.wave_in_use(&wdoc);
    if (!v) return;
    if (!hdlw_) hdlw_ = std::make_shared<HdlWaves>();
    bool looked = false;
    auto look = [&] {
        HdlView w = hdl_view();
        hdlw_->ix = std::move(w.ix), hdlw_->from = std::move(w.from), hdlw_->ix_ns = SDL_GetTicksNS();
    };
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || d->loading || d->wave || d->sch) continue;
        const bool original = hdl_original(*d);
        if (!original && !hdl_source(d->ed.path)) continue;
        if (!looked) {
            looked = true;
            hdl_tools_.wave_read_if_changed(*v, false);  // (a rerun's dump, its tab behind: the values are the new run's, not the last's)
            const u64 now = SDL_GetTicksNS();
            if (!hdlw_->ix || now - hdlw_->ix_ns > 1'000'000'000) look();
        }
        if (!hdlw_->ix) return;
        const HdlWaveMap* map = hdl_wave_map(*v, wdoc, hdlw_->ix);
        if (!map || map->of.empty()) return;
        HdlWaves::Notes& nt = hdlw_->notes[vi];
        if (nt.doc != d->id) nt = {}, nt.doc = d->id;
        const u64 key[8] = {WaveTabs::change_key(*v), wdoc, d->ed.revision(), g.top_line, g.bottom(), font.generation(), reinterpret_cast<u64>(map->ix.get()), map->vars};
        if (!std::equal(std::begin(key), std::end(key), std::begin(nt.key))) {
            nt.lines.clear();
            nt.texts.clear();
            bool partial = false;
            const std::string file = full_path(d->ed.path);
            const i64 chosen = WaveTabs::chosen_var(*v);
            const Buffer& buf = d->ed.buf;
            auto put = [&](u64 l, const std::string& said) {
                TextBox box;
                box.resize(std::min<u32>(width_of(said), 160), 1);
                box.put(font, 0, 0, said, kInkMuted);
                nt.lines.push_back({l, std::move(box.cells)});
                nt.texts.push_back(std::to_string(l + 1) + ": " + said);
            };
            // (Whether a line starts in a block comment: the lines before it looked through, once for each text.)
            auto comment_at = [&](u64 l, bool vhdl) {
                if (nt.comments_of != d->ed.revision()) nt.in_comment.clear(), nt.comment_open = false, nt.comments_of = d->ed.revision();
                while (nt.in_comment.size() <= l) {
                    const u64 at = nt.in_comment.size(), from = buf.line_start(at);
                    nt.in_comment.push_back(nt.comment_open);
                    std::string line = buf.text(from, d->ed.line_end(at) - from);
                    blank_block_comments(&line, &nt.comment_open, vhdl);
                }
                return static_cast<bool>(nt.in_comment[l]);
            };
            for (u64 l = g.top_line; l < g.bottom() && l < buf.line_count(); ++l) {
                if (original) {
                    const std::string said = original_values(*map, hdlw_->from.get(), *v, chosen, file, static_cast<u32>(l + 1), buf.text(buf.line_start(l), d->ed.line_end(l) - buf.line_start(l)), &partial);
                    if (!said.empty()) put(l, said);
                    continue;
                }
                u32 end_line = ~0u;
                const HdlModule* m = module_at(*map->ix, file, static_cast<u32>(l + 1), &end_line);
                if (!m) continue;
                const auto mod = map->of.find(m->name);
                if (mod == map->of.end() || mod->second.empty()) continue;
                // (the instance: the chosen row's, if it is of this module)
                const std::map<std::string, u32>* sigs = &mod->second.begin()->second;
                if (chosen >= 0 && static_cast<size_t>(chosen) < map->var_at.size() && map->var_at[static_cast<size_t>(chosen)].first == m->name)
                    if (const auto it = mod->second.find(map->var_at[static_cast<size_t>(chosen)].second); it != mod->second.end()) sigs = &it->second;
                const u64 start = buf.line_start(l);
                std::string text = buf.text(start, d->ed.line_end(l) - start);
                bool inside = comment_at(l, m->vhdl);
                blank_block_comments(&text, &inside, m->vhdl);
                std::string said;
                std::vector<std::string_view> seen;
                for (const auto& [col, word] : names_in(text, m->vhdl)) {
                    const auto s = sigs->find(m->vhdl ? str_lower(word) : std::string(word));
                    if (s == sigs->end() || std::ranges::find(seen, word) != seen.end()) continue;
                    seen.push_back(word);
                    std::string value;
                    if (!WaveTabs::value_at_cursor(*v, s->second, &value)) {
                        partial = true;
                        continue;
                    }
                    if (value.empty()) continue;
                    if (width_of(value) > 24) value = value.substr(0, 23) + "\xE2\x80\xA6";
                    said += (said.empty() ? "" : ", ") + std::string(word) + " = " + value;
                }
                if (!said.empty()) put(l, said);
            }
            if (partial) nt.key[0] = 0, status_.redraw();  // (the reading had the dump: again next frame)
            else std::copy(std::begin(key), std::end(key), std::begin(nt.key));
        }
        if (nt.lines.empty()) continue;
        std::vector<GridNote>& notes = hdlw_->view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        const size_t had = notes.size();
        for (const auto& [l, cells] : nt.lines) {
            if (l < g.top_line || l >= g.bottom() || l >= d->ed.buf.line_count()) continue;
            bool taken = false;
            for (size_t k = 0; k < had && !taken; ++k) taken = notes[k].line == l;
            if (taken) continue;
            const u64 start = d->ed.buf.line_start(l), end = d->ed.line_end(l);
            notes.push_back({l, d->ed.col_between(start, end) + 3, cells.data(), static_cast<u32>(cells.size())});
        }
        g.notes = notes;
    }
}

bool HdlFeature::hdl_wave_bits(const std::string& module, const std::string& signal, std::string* bits, u64* key) {
    u64 wdoc = 0;
    WaveView* v = hdl_tools_.wave_in_use(&wdoc);
    if (!v) return false;
    *key = WaveTabs::change_key(*v) * 31 + wdoc;
    if (!hdlw_) hdlw_ = std::make_shared<HdlWaves>();
    const u64 now = SDL_GetTicksNS();
    if (!hdlw_->ix || now - hdlw_->ix_ns > 1'000'000'000) {
        HdlView w = hdl_view();
        hdlw_->ix = std::move(w.ix), hdlw_->from = std::move(w.from), hdlw_->ix_ns = now;
    }
    if (!hdlw_->ix) return false;
    const HdlWaveMap* map = hdl_wave_map(*v, wdoc, hdlw_->ix);
    if (!map) return false;
    *key = *key * 31 + map->vars;
    const auto mod = map->of.find(module);
    if (mod == map->of.end() || mod->second.empty()) return false;
    const std::map<std::string, u32>* sigs = &mod->second.begin()->second;
    const i64 chosen = WaveTabs::chosen_var(*v);
    if (chosen >= 0 && static_cast<size_t>(chosen) < map->var_at.size() && map->var_at[static_cast<size_t>(chosen)].first == module)
        if (const auto it = mod->second.find(map->var_at[static_cast<size_t>(chosen)].second); it != mod->second.end()) sigs = &it->second;
    const auto s = sigs->find(signal);
    return s != sigs->end() && WaveTabs::bits_at_cursor(*v, s->second, bits);
}

// (The tests: the values after the lines of the file in front, as last drawn.)
std::string HdlFeature::hdl_wave_marks_dump() {
    if (!hdlw_ || !docs_.front_doc()) return "none";
    const auto it = std::ranges::find_if(hdlw_->notes, [id = docs_.front_doc()->id](const HdlWaves::Notes& n) { return n.doc == id && !n.texts.empty(); });
    if (it == std::end(hdlw_->notes)) return "none";
    std::string out;
    for (const std::string& t : it->texts) out += (out.empty() ? "" : " | ") + t;
    return out;
}

}  // namespace blit
