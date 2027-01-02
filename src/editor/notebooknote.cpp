#include "notebooknote.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "base64.hpp"
#include "json.hpp"
#include "nbview.hpp"
#include "notebook.hpp"
#include "notemd.hpp"
#include "notesaid.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kOpen = "<!-- cell -->", kShut = "<!-- /cell -->";
constexpr size_t kNone = std::string_view::npos;

std::vector<std::string_view> lines_of(std::string_view s) { return s.empty() ? std::vector<std::string_view>() : str_split(s, '\n'); }

std::string joined(const std::vector<std::string_view>& lines, size_t from, size_t to) {
    std::string out;
    for (size_t k = from; k < to; ++k) out.append(k > from ? "\n" : "").append(lines[k]);
    return out;
}

// A block of `text` between fences longer than any in it.
std::string fenced(std::string_view info, std::string_view text) {
    size_t most = 2, ticks = 0;
    for (const char c : text) ticks = c == '`' ? ticks + 1 : 0, most = std::max(most, ticks);
    const std::string fence(most + 1, '`');
    return fence + std::string(info) + "\n" + std::string(text) + (text.empty() ? "" : "\n") + fence;
}

bool second_word_cell(std::string_view info) {
    const size_t sp = info.find_first_of(" \t");
    return sp != kNone && str_trim(info.substr(sp)) == "cell";
}

std::string file_part(std::string_view name) {
    std::string out;
    for (const char c : name) out += c == '/' || c == '\\' || c == '|' || c == '#' || c == '[' || c == ']' || static_cast<unsigned char>(c) < 0x20 ? '-' : c;
    return out;
}

std::string stem_of(const std::string& kept) { return kept.ends_with(".ipynb") ? kept.substr(0, kept.size() - 6) : kept; }

std::string url_read(std::string_view s) {
    std::string out;
    for (size_t k = 0; k < s.size(); ++k) {
        const auto hex = [&](size_t at) { return at < s.size() && std::isxdigit(static_cast<unsigned char>(s[at])); };
        if (s[k] == '%' && hex(k + 1) && hex(k + 2)) out += static_cast<char>(std::stoi(std::string(s.substr(k + 1, 2)), nullptr, 16)), k += 2;
        else out += s[k];
    }
    return out;
}

std::string mime_of(std::string_view name) {
    const std::string l = str_lower(name);
    return l.ends_with(".png") ? "image/png" : l.ends_with(".jpg") || l.ends_with(".jpeg") ? "image/jpeg" : l.ends_with(".gif") ? "image/gif" : l.ends_with(".svg") ? "image/svg+xml" : l.ends_with(".webp") ? "image/webp" : "";
}

// A Markdown cell's own pictures (![x](attachment:x.png), <img src="attachment:x.png">) as links to files.
std::string with_files(std::string_view source, const json::Value& attachments, const std::string& stem, const NoteLinkFn& link, std::map<std::string, std::string>* files) {
    std::string out;
    size_t done = 0;
    for (size_t at = 0; (at = source.find("attachment:", at)) != kNone;) {
        const size_t name = at + 11;
        size_t from = kNone, to = kNone, name_end = kNone;
        u32 width = 0;
        if (at >= 2 && source.substr(at - 2, 2) == "](") {
            const size_t open = source.rfind("![", at);
            to = source.find(')', name);
            name_end = std::min(source.find_first_of(" \t)", name), to);
            if (open != kNone && open >= done && source.substr(open, at - open).find('\n') == kNone) from = open;
            if (to != kNone) ++to;
        } else if (at >= 5 && (source.substr(at - 5, 4) == "src=")) {
            const size_t open = source.rfind("<img", at);
            to = source.find('>', name);
            name_end = source.find(source[at - 1], name);
            if (open != kNone && open >= done && source.substr(open, at - open).find('>') == kNone) from = open;
            if (to != kNone) ++to;
            if (from != kNone && to != kNone)
                if (const size_t w = source.substr(from, to - from).find("width="); w != kNone)
                    for (size_t k = from + w + 6 + (source[from + w + 6] == '"' || source[from + w + 6] == '\''); k < to && std::isdigit(static_cast<unsigned char>(source[k])) && width < 100'000; ++k) width = width * 10 + static_cast<u32>(source[k] - '0');
        }
        at = name;
        if (from == kNone || to == kNone || name_end == kNone || name_end > to) continue;
        const std::string called = url_read(source.substr(name, name_end - name));
        const json::Value of = attachments[called];
        std::string bytes, mime;
        for (const json::Value v : of)
            if (v.key().starts_with("image/") && v.is_string()) mime = v.key(), bytes = mime == "image/svg+xml" && v.str().find('<') != kNone ? std::string(v.str()) : from_base64(v.str());
        if (bytes.empty()) continue;
        // (One that came out of a note is called so already.)
        const std::string own = file_part(called).starts_with(stem + "-") ? file_part(called).substr(stem.size() + 1) : file_part(called);
        std::string file = stem + "-" + own;
        if (mime_of(file).empty()) file += mime == "image/jpeg" ? ".jpg" : mime == "image/svg+xml" ? ".svg" : mime == "image/gif" ? ".gif" : mime == "image/webp" ? ".webp" : ".png";
        // (Two cells may each have an "image.png" of their own.)
        for (int n = 2; files->contains(file) && files->at(file) != bytes; ++n) file = stem + "-" + std::to_string(n) + "-" + own;
        (*files)[file] = std::move(bytes);
        out += source.substr(done, from - done);
        out += link(file, width);
        done = at = to;
    }
    return out + std::string(source.substr(done));
}

// What a code cell of a notebook is in: the notebook's language, or what
// the cell says (VS Code's notebooks of several languages; blit's own;
// IPython's word for the shell's).
struct Spoken {
    std::string word;   // after the fence
    std::string source;
    bool magic = false;  // (it says so in its first line)
};
// The words that start a cell of another language's in a Python notebook.
// (%%sql is blit's own there, but an extension's in a notebook that loads one.)
constexpr std::pair<std::string_view, std::string_view> kMagics[] = {{"%%bash\n", "bash"}, {"%%sh\n", "bash"}, {"%%sql\n", "sql"}};
std::string_view magic_of(std::string_view kernel) {
    const auto it = std::ranges::find(kMagics, kernel, [](const auto& m) { return m.second; });
    return it == std::end(kMagics) ? std::string_view() : it->first;
}

Spoken spoken(const json::Value& cell, const std::string& source, const std::string& lang, bool sql_magic) {
    Spoken s{lang, source};
    const json::Value meta = cell["metadata"];
    if (std::string own(meta["blit"]["language"].str()); !note_kernel(own).empty()) {
        s.word = own;
        if (const std::string magic = "%%" + own; source == magic || source.starts_with(magic + "\n")) s.source = source.substr(std::min(source.size(), magic.size() + 1)), s.magic = true;
    } else if (own = std::string(meta["vscode"]["languageId"].str()); !note_kernel(own).empty()) {
        s.word = own;
    } else if (note_kernel(lang) == "python") {
        for (const auto& [magic, word] : kMagics)
            if (source.starts_with(magic) && (word != "sql" || sql_magic)) s.word = word, s.source = source.substr(magic.size()), s.magic = true;
    }
    return s;
}

std::string code_word(std::string_view notebook) {
    const std::string lang = notebook_language(notebook);
    return note_kernel(lang).empty() ? "python" : lang;
}

struct Front {
    std::vector<std::string_view> lines;  // (between its ---s, the notebook's name left out)
    std::string notebook;
};
Front front_of(std::string_view note) {
    Front f;
    const u32 n = note_read(note.substr(0, std::min<size_t>(note.size(), 65536))).front.lines;
    const std::vector<std::string_view> lines = lines_of(note);
    for (size_t k = 1; k + 1 < n && k < lines.size(); ++k) {
        if (lines[k].starts_with("notebook:")) f.notebook = std::string(str_trim(str_trim(lines[k].substr(9)), "\"'"));
        else f.lines.push_back(lines[k]);
    }
    return f;
}

// A picture's name without the run it is of.
std::string_view picture_what(std::string_view name) { return note_said_picture(name) ? name.substr(14) : name; }

bool same_said(const std::vector<NoteSaid>& a, const std::vector<NoteSaid>& b) {
    return std::ranges::equal(a, b, [](const NoteSaid& x, const NoteSaid& y) {
        return x.kind == y.kind && (x.kind == NoteSaid::kPicture ? picture_what(x.text) == picture_what(y.text) : x.text == y.text);
    });
}

// A Markdown cell's links to pictures that are the note's files, as the cell's own.
std::string with_attachments(const std::string& source, const std::function<bool(const std::string&, std::string*)>& picture, std::string* attachments, std::vector<std::string>* lost) {
    std::string out;
    size_t done = 0;
    std::set<std::string> put;
    json::Writer w;
    w.begin_object();
    for (const NoteLink& l : note_read(source).links) {
        if (!l.embed || l.outside() || mime_of(l.target).empty() || l.from < done) continue;
        std::string bytes;
        const std::string at = l.wiki ? l.target : url_read(l.target);
        if (!picture(at, &bytes)) {
            if (lost) lost->push_back(at);
            continue;
        }
        const std::string name = at.substr(at.rfind('/') + 1), mime = mime_of(name);
        if (put.insert(name).second) w.key(name).begin_object().key(mime).value(to_base64(bytes)).end_object();
        std::string link = name;
        for (size_t k = 0; (k = link.find_first_of(" ()", k)) != std::string::npos; k += 3) link.replace(k, 1, link[k] == ' ' ? "%20" : link[k] == '(' ? "%28" : "%29");
        out += source.substr(done, l.from - done);
        const bool width = l.wiki && !l.text.empty() && std::ranges::all_of(l.text, [](char c) { return c >= '0' && c <= '9'; });
        if (width) out += "<img src=\"attachment:" + link + "\" width=\"" + l.text + "\">";
        else out += "![" + (l.text.empty() ? name : l.text) + "](attachment:" + link + ")";
        done = l.to;
    }
    w.end_object();
    if (!put.empty()) *attachments = std::move(w.out);
    return out + source.substr(done);
}

// What is saved under a cell as Jupyter's outputs.
std::string outputs_of(const std::vector<NoteSaid>& said, const std::function<bool(const std::string&, std::string*)>& picture, std::vector<std::string>* lost) {
    if (said.empty()) return {};
    json::Writer w;
    w.begin_array();
    for (const NoteSaid& s : said) {
        if (s.kind == NoteSaid::kText) {
            w.begin_object().member("name", "stdout").member("output_type", "stream").member("text", s.text + "\n").end_object();
        } else if (s.kind == NoteSaid::kError) {
            const std::string_view last = std::string_view(s.text).substr(s.text.rfind('\n') + 1);
            const size_t colon = last.find(": ");
            w.begin_object().member("ename", colon == kNone ? last : last.substr(0, colon)).member("evalue", colon == kNone ? std::string_view() : last.substr(colon + 2)).member("output_type", "error");
            w.key("traceback").begin_array();
            for (const std::string_view l : str_split(s.text, '\n')) w.value(l);
            w.end_array().end_object();
        } else {
            std::string bytes;
            const std::string mime = s.kind == NoteSaid::kPicture ? mime_of(s.text) : "text/markdown";
            if (s.kind == NoteSaid::kPicture && !picture(s.text, &bytes)) {
                if (lost) lost->push_back(s.text);
                continue;
            }
            w.begin_object().key("data").begin_object().member(mime, s.kind == NoteSaid::kMarkdown || mime == "image/svg+xml" ? (s.kind == NoteSaid::kMarkdown ? s.text : bytes) : to_base64(bytes));
            w.member("text/plain", s.kind == NoteSaid::kMarkdown ? s.text : std::string("<Figure>")).end_object().key("metadata").begin_object();
            if (s.width) w.key(mime).begin_object().member("width", s.width).end_object();
            w.end_object().member("output_type", "display_data").end_object();
        }
    }
    w.end_array();
    // (Written as a notebook has it.)
    NotebookCell c;
    c.kind = "code";
    return notebook_set_outputs(&c, w.out, -1) && c.outputs ? *c.outputs : std::string();
}

// A new notebook's metadata, by its language: the kernel Jupyter's installs call so.
std::string new_metadata(const std::string& lang) {
    static const std::map<std::string, std::pair<std::string, std::string>> kSpecs = {
        {"python", {"python3", "Python 3"}}, {"bash", {"bash", "Bash"}}, {"r", {"ir", "R"}}, {"julia", {"julia", "Julia"}}, {"cpp", {"xcpp17", "C++17"}}, {"c", {"c", "C"}},
        {"lua", {"lua", "Lua"}}, {"matlab", {"matlab", "MATLAB"}}, {"javascript", {"jslab", "JavaScript"}}, {"typescript", {"tslab", "TypeScript"}}, {"rust", {"rust", "Rust"}}};
    const auto it = kSpecs.find(lang);
    const auto& [name, title] = it == kSpecs.end() ? std::pair<std::string, std::string>{lang, lang} : it->second;
    const std::string said = lang == "cpp" ? "c++" : lang == "r" ? "R" : lang;
    json::Writer w;
    w.begin_object().key("kernelspec").begin_object().member("display_name", title).member("language", said).member("name", name).end_object();
    w.key("language_info").begin_object().member("name", said).end_object().end_object();
    return std::move(w.out);
}

// The kernel most of a note's cells are for (the first of those).
std::string most_used(std::string_view note) {
    std::vector<std::pair<std::string, int>> all;
    for (const NoteRunCell& c : note_run_cells(note)) {
        const std::string lang = note_cell_language(c.kernel);
        const auto it = std::ranges::find(all, lang, &std::pair<std::string, int>::first);
        if (it == all.end()) all.emplace_back(lang, 1);
        else ++it->second;
    }
    const auto it = std::ranges::max_element(all, {}, &std::pair<std::string, int>::second);
    return it == all.end() ? "python" : it->first;
}

}  // namespace

std::vector<NoteNotebookCell> note_notebook_cells(std::string_view note, std::string_view lang) {
    std::vector<NoteNotebookCell> out;
    const std::vector<std::string_view> lines = lines_of(note);
    const Note read = note_read(note);
    std::map<u32, const NoteCell*> blocks;
    for (const NoteCell& c : read.cells) blocks[c.line] = &c;
    const std::vector<NoteRunCell> runs = note_run_cells(note);
    std::map<u32, const NoteRunCell*> code;
    const std::string kernel = note_kernel(lang);
    for (const NoteRunCell& c : runs) {
        if (c.cell.quote || c.cell.indent || c.apart) continue;  // (a named block's code is in the cells that include it)
        const std::string of = note_cell_language(c.kernel);
        if (of == kernel || (kernel == "python" && !magic_of(of).empty()) || !c.said.empty() || second_word_cell(c.cell.info)) code[c.cell.line] = &c;
    }
    std::vector<std::string_view> text;  // (a Markdown cell's lines, so far)
    const auto flush = [&] {
        size_t from = 0, to = text.size();
        while (from < to && str_trim(text[from]).empty()) ++from;
        while (to > from && str_trim(text[to - 1]).empty()) --to;
        if (from < to) out.push_back({"markdown", joined(text, from, to), {}, {}});
        text.clear();
    };
    for (size_t k = read.front.lines; k < lines.size();) {
        const u32 at = static_cast<u32>(k);
        if (const auto c = code.find(at); c != code.end()) {
            flush();
            out.push_back({"code", c->second->code, note_cell_language(c->second->kernel), c->second->said, second_word_cell(c->second->cell.info)});
            k = std::max<size_t>(c->second->end, k + 1);
            continue;
        }
        if (const auto b = blocks.find(at); b != blocks.end()) {
            const NoteCell& c = *b->second;
            if (c.closed && !c.quote && !c.indent && (c.lang == "raw" || (c.lang == "markdown" && second_word_cell(c.info)))) {
                flush();
                std::string s = note_cell_code(note, c);
                if (s.ends_with('\n')) s.pop_back();
                out.push_back({c.lang == "raw" ? "raw" : "markdown", std::move(s), {}, {}});
            } else {
                text.insert(text.end(), lines.begin() + static_cast<std::ptrdiff_t>(k), lines.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(std::max<size_t>(c.end, k + 1), lines.size())));
            }
            k = std::max<size_t>(c.end, k + 1);
            continue;
        }
        if (lines[k] == kOpen) {
            size_t shut = k + 1;
            while (shut < lines.size() && lines[shut] != kShut) ++shut;
            if (shut < lines.size()) {
                flush();
                out.push_back({"markdown", joined(lines, k + 1, shut), {}, {}});
                k = shut + 1;
                continue;
            }
        }
        text.push_back(lines[k++]);
    }
    flush();
    return out;
}

std::string note_notebook(std::string_view note) { return front_of(note).notebook; }

bool note_of_notebook(std::string_view text, const std::string& kept, const NoteLinkFn& link, NotebookNote* out) {
    std::vector<NotebookCell> cells;
    std::string script;
    json::Doc doc;
    if (!notebook_read(text, &cells, &script) || !doc.parse(std::string(text))) return false;
    *out = {};
    out->cells = cells.size();
    const std::string lang = code_word(text), stem = file_part(stem_of(kept));
    std::string note = "---\n";
    if (const std::string_view had = doc.root()["metadata"]["blit"]["note"].str(); !had.empty()) note += std::string(had) + "\n";
    note += "notebook: " + kept + "\n---\n";
    std::map<std::string, std::string> files;
    std::map<size_t, size_t> of;  // (by the line a code cell is at: which)
    size_t line = static_cast<size_t>(std::ranges::count(note, '\n'));
    const auto add = [&](const std::string& block) {
        note += "\n" + block + "\n";
        line += 2 + static_cast<size_t>(std::ranges::count(block, '\n'));
    };
    const bool sql_magic = std::ranges::none_of(cells, [](const auto& c) { return c.source.find("load_ext sql") != std::string::npos; });
    bool bare = false;  // (the cell before is Markdown with nothing around it)
    size_t k = 0;
    for (const json::Value c : doc.root()["cells"]) {
        const NotebookCell& cell = cells[k];
        if (cell.kind == "raw") {
            add(fenced("raw", cell.source));
            bare = false;
        } else if (cell.kind == "code") {
            const Spoken s = spoken(c, cell.source, lang, sql_magic);
            const std::string kernel = note_kernel(s.word), own = note_kernel(lang);
            of[line + 1] = k;
            add(fenced(s.word + (kernel == own || s.magic || (own == "python" && kernel == "bash") ? "" : " cell"), s.source));
            bare = false;
        } else {
            const std::string source = with_files(cell.source, c["attachments"], stem, link, &files);
            // As it is, if it is read back as this one cell, and does not
            // hide what comes after it.
            const auto alone = [&](const std::string& as) {
                const std::vector<NoteNotebookCell> read = note_notebook_cells(as + "\n\n```raw\n```\n", lang);
                return read.size() == 2 && read[0].kind == "markdown" && read[0].source == source && read[1].kind == "raw";
            };
            const std::string marked = std::string(kOpen) + "\n" + source + "\n" + std::string(kShut);
            const std::string first(source.substr(0, source.find('\n')));
            const bool plain = !bare && alone(source) && !source.starts_with("```output") && !source.starts_with("~~~output") && first.find("cell-") == std::string::npos;
            add(plain ? source : alone(marked) ? marked : fenced("markdown cell", source));
            bare = plain;
        }
        ++k;
    }
    // What the code cells gave, from the last, so that the places before stay.
    const std::vector<NoteRunCell> runs = note_run_cells(note);
    std::map<i64, u32> nth;
    for (const NoteRunCell& r : runs)
        if (const auto it = of.find(r.cell.line); it != of.end() && cells[it->second].count >= 0) nth[cells[it->second].count] = r.nth;
    for (size_t r = runs.size(); r-- > 0;) {
        const auto it = of.find(runs[r].cell.line);
        if (it == of.end() || !cells[it->second].outputs) continue;
        const NbKeepFn keep = [&](std::string_view bytes, std::string_view kind) {
            const std::string name = note_said_picture(runs[r].now, bytes, kind);
            files[name] = std::string(bytes);
            return name;
        };
        const std::vector<NoteSaid> said = note_said(nb_outputs(*cells[it->second].outputs, keep), [&](i64 count) {
            const auto n = nth.find(count);
            return n == nth.end() ? 0u : n->second;
        });
        NoteEdit e;
        if (note_said_put(note, runs[r], said, runs[r].now, link, &e)) note.replace(e.from, e.to - e.from, e.text);
    }
    out->text = std::move(note);
    for (auto& [name, bytes] : files) out->pictures.push_back({name, std::move(bytes)});
    return true;
}

std::string notebook_of_note(std::string_view note, std::string_view original, const std::string& kept, const NoteLinkFn& link,
                             const std::function<bool(const std::string& name, std::string* bytes)>& picture, std::vector<std::string>* lost) {
    // The notebook it was made of, made a note again: what is as it was
    // then is taken from there.
    NotebookNote was;
    std::vector<NotebookCell> old;
    std::string script;
    json::Doc doc;
    const bool had = !original.empty() && note_of_notebook(original, kept, link, &was) && notebook_read(original, &old, &script) && doc.parse(std::string(original));
    const std::string lang = had ? code_word(original) : most_used(note), kernel = note_kernel(lang);
    const std::vector<NoteNotebookCell> now = note_notebook_cells(note, lang), then = had ? note_notebook_cells(was.text, lang) : std::vector<NoteNotebookCell>();
    const auto keyed = [](const std::vector<NoteNotebookCell>& cells) {
        std::vector<NotebookCell> out(cells.size());
        for (size_t k = 0; k < cells.size(); ++k) out[k].kind = cells[k].kind + cells[k].lang, out[k].source = cells[k].source;
        return out;
    };
    std::vector<CellMatch> match = notebook_match(keyed(now), keyed(then));
    if (then.size() != old.size()) match.assign(now.size(), {});
    std::vector<NotebookPut> put(now.size());
    const auto read_picture = [&](const std::string& name, std::string* bytes) {
        if (picture(name, bytes)) return true;
        for (const NotebookNote::Picture& p : was.pictures)  // (gone from its folder: the notebook still has it)
            if (picture_what(p.name) == picture_what(name.substr(name.rfind('/') + 1))) return *bytes = p.bytes, true;
        return false;
    };
    bool all = had && now.size() == old.size();
    for (size_t k = 0; k < now.size(); ++k) {
        const NoteNotebookCell& c = now[k];
        NotebookPut& p = put[k];
        p.kind = c.kind, p.source = c.source;
        p.of = match[k].at, p.same = match[k].same;
        all = all && p.same && p.of == static_cast<int>(k);
        if (c.kind == "markdown" && !p.same) {
            p.attached = true;
            p.source = with_attachments(c.source, read_picture, &p.attachments, lost);
        }
        if (c.kind != "code") continue;
        if (!p.same && !c.marked && kernel == "python") p.source = std::string(magic_of(c.lang)) + c.source;
        if (c.lang != kernel) {
            json::Writer w;
            w.begin_object().key("blit").begin_object().member("language", c.lang).end_object().key("vscode").begin_object().member("languageId", c.lang == "bash" ? "shellscript" : c.lang).end_object().end_object();
            p.metadata = std::move(w.out);
        }
        const size_t at = p.of < 0 ? 0 : static_cast<size_t>(p.of);
        if (p.of >= 0 && same_said(c.said, then[at].said)) {
            if (old[at].outputs) p.outputs = *old[at].outputs;
            p.count = old[at].count;
        } else {
            p.outputs = outputs_of(c.said, read_picture, lost);
            all = false;
        }
    }
    // The note's own front matter goes with it.
    const std::string front = [&] {
        const Front f = front_of(note);
        return joined(f.lines, 0, f.lines.size());
    }();
    const json::Value meta = had ? doc.root()["metadata"] : json::Value();
    const bool as_was = front == meta["blit"]["note"].str();
    if (all && as_was) return std::string(original);
    std::string metadata;
    if (!had || !as_was) {
        json::Doc fresh;
        (void)fresh.parse(had ? std::string("{}") : new_metadata(kernel));
        json::Writer w;
        w.begin_object();
        for (const json::Value v : had ? meta : fresh.root()) {
            if (v.key() == "blit") continue;
            std::string s;
            json::dump(s, v);
            w.key(v.key()).raw(s);
        }
        if (!front.empty()) w.key("blit").begin_object().member("note", front).end_object();
        w.end_object();
        metadata = std::move(w.out);
    }
    return notebook_write_cells(original, put, metadata);
}

}  // namespace blit
