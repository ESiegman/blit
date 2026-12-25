#include "notebook.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <unordered_map>

#include "json.hpp"

namespace blit {

bool is_notebook_path(std::string_view path) { return path.ends_with(".ipynb"); }

namespace {

// A text as Jupyter keeps one: a string, or its lines.
std::string source_of_text(json::Value s) {
    if (s.is_string()) return std::string(s.str());
    std::string out;
    for (const json::Value line : s) out += line.str();
    return out;
}

// A cell's text: its "source".
std::string source_of(json::Value cell) { return source_of_text(cell["source"]); }

std::string_view chomp(std::string_view s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// The last line of a text with something in it.
std::string last_line(std::string_view s) {
    s = chomp(s);
    const size_t nl = s.find_last_of('\n');
    std::string line(nl == std::string_view::npos ? s : s.substr(nl + 1));
    std::erase(line, '\r');
    return line;
}

// A code cell's outputs in a line: what it printed last, or what it gave
// (without the escapes that colour a terminal's text).
std::string output_of(json::Value outputs) {
    std::string out;
    for (const json::Value o : outputs) {
        const std::string_view type = o["output_type"].str();
        if (type == "stream") {
            const json::Value t = o["text"];
            std::string text;
            if (t.is_string()) text = t.str();
            else
                for (const json::Value l : t) text += l.str();
            if (!chomp(text).empty()) out = last_line(text);
        } else if (type == "error") {
            out = std::string(o["ename"].str()) + ": " + std::string(o["evalue"].str());
        } else if (type == "execute_result" || type == "display_data") {
            const json::Value data = o["data"];
            std::string pic;
            for (const json::Value m : data)
                if (m.key().starts_with("image/")) pic = "[" + std::string(m.key()) + "]";
            if (!pic.empty()) {
                out = pic;
            } else if (const json::Value t = data["text/plain"]) {
                std::string text;
                if (t.is_string()) text = t.str();
                else
                    for (const json::Value l : t) text += l.str();
                out = last_line(text);
                // (A table's last line is its last row, which says little of it: unless
                // it says its size, as pandas does of a long one, it is said to be one.)
                if (source_of_text(data["text/html"]).find("<table") != std::string::npos && !out.starts_with('[')) out = "[table]";
            }
        }
    }
    for (size_t esc; (esc = out.find('\x1b')) != std::string::npos;) {
        size_t end = esc + 1;  // (its last byte)
        if (end < out.size() && out[end] == '[') {  // a colour (CSI): to its final byte
            for (++end; end < out.size() && !(out[end] >= '@' && out[end] <= '~');) ++end;
        } else if (end < out.size() && out[end] == ']') {  // a title or a link (OSC): to BEL, or ESC backslash
            for (++end; end < out.size() && out[end] != '\a' && !(out[end] == '\\' && out[end - 1] == '\x1b');) ++end;
        }
        out.erase(esc, std::min(end + 1, out.size()) - esc);
    }
    for (char& c : out)
        if (c == '\t') c = ' ';
    return out;
}

// A text's lines, each with what ends it, as Python's splitlines(True)
// makes them (a newline, a carriage return or both, and the rarer breaks
// it knows: \v, \f, \x1c-\x1e, NEL, U+2028, U+2029).
std::vector<std::string_view> split_lines(std::string_view s) {
    std::vector<std::string_view> out;
    size_t start = 0;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 0;
        if (c == '\r') len = i + 1 < s.size() && s[i + 1] == '\n' ? 2 : 1;
        else if (c == '\n' || c == '\v' || c == '\f' || (c >= 0x1c && c <= 0x1e)) len = 1;
        else if (c == 0xC2 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x85) len = 2;
        else if (c == 0xE2 && i + 2 < s.size() && s[i + 1] == '\x80' && (s[i + 2] == '\xA8' || s[i + 2] == '\xA9')) len = 3;
        if (!len) {
            ++i;
            continue;
        }
        out.push_back(s.substr(start, i + len - start));
        start = i += len;
    }
    if (start < s.size()) out.push_back(s.substr(start));
    return out;
}

// What of an output Jupyter writes as its lines (nbformat's split_lines):
// a stream's text, and the text/*, SVG and JavaScript in its data.
enum Split : u8 { kWhole, kOutputs, kOutput, kData };

// JSON as Jupyter writes it (Python's json.dumps with indent=1 and its keys
// sorted), so that a notebook written back differs only where it changed;
// `split`: the list of a cell's outputs, or part of one.
void pretty(std::string& out, json::Value v, int depth, Split split = kWhole) {
    auto line = [&](int d) {
        out += '\n';
        out.append(static_cast<size_t>(d), ' ');
    };
    switch (v.type()) {
        case json::Type::Number: out += v.number_text(); break;  // (as it was written: 1.0 is no 1 in Python, nor is a long integer a double)
        case json::Type::Array: {
            if (v.size() == 0) {
                out += "[]";
                break;
            }
            out += '[';
            bool first = true;
            for (const json::Value e : v) {
                if (!first) out += ',';
                first = false;
                line(depth + 1);
                pretty(out, e, depth + 1, split == kOutputs ? kOutput : kWhole);
            }
            line(depth);
            out += ']';
            break;
        }
        case json::Type::Object: {
            if (v.size() == 0) {
                out += "{}";
                break;
            }
            std::vector<json::Value> members;
            for (const json::Value m : v) members.push_back(m);
            std::stable_sort(members.begin(), members.end(), [](const json::Value& a, const json::Value& b) { return a.key() < b.key(); });
            out += '{';
            bool first = true;
            const bool stream = split == kOutput && v["output_type"].str() == "stream";
            for (const json::Value& m : members) {
                if (!first) out += ',';
                first = false;
                line(depth + 1);
                json::quote(out, m.key());
                out += ": ";
                const std::string_view k = m.key();
                const bool lines = m.is_string() && ((stream && k == "text") || (split == kData && (k.starts_with("text/") || k == "image/svg+xml" || k == "application/javascript")));
                if (!lines) {
                    pretty(out, m, depth + 1, split == kOutput && k == "data" ? kData : kWhole);
                    continue;
                }
                const std::vector<std::string_view> each = split_lines(m.str());
                if (each.empty()) {
                    out += "[]";
                    continue;
                }
                out += '[';
                for (size_t n = 0; n < each.size(); ++n) {
                    if (n) out += ',';
                    line(depth + 2);
                    json::quote(out, each[n]);
                }
                line(depth + 1);
                out += ']';
            }
            line(depth);
            out += '}';
            break;
        }
        default: json::dump(out, v); break;
    }
}

// A cell's text as Jupyter's "source": its lines, each but the last with its newline.
void source_lines(std::string& out, std::string_view text, int depth) {
    if (text.empty()) {
        out += "[]";
        return;
    }
    out += '[';
    size_t at = 0;
    bool first = true;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        const size_t end = nl == std::string_view::npos ? text.size() : nl + 1;
        if (!first) out += ',';
        first = false;
        out += '\n';
        out.append(static_cast<size_t>(depth + 1), ' ');
        json::quote(out, text.substr(at, end - at));
        at = end;
    }
    out += '\n';
    out.append(static_cast<size_t>(depth), ' ');
    out += ']';
}

bool head_line(std::string_view line) { return line.starts_with("# %%") || line == "#%%" || line.starts_with("#%% "); }
bool matlab_head(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
    return line == "%%" || line.starts_with("%% ") || line.starts_with("%%\t");
}

// A cell's own line that would read as a head (code's "# %% x", or
// Markdown's "%% x" once commented) is in the script with a backslash
// before its %% ("# \%% x"), and one that has backslashes there already with
// one more, so that each comes back as it was. Where that backslash goes or
// is, and whether the line has one; npos: an ordinary line.
size_t mark_at(std::string_view line, bool* marked) {
    size_t at = line.starts_with("# ") ? 2 : line.starts_with("#") ? 1 : std::string_view::npos;
    if (at == std::string_view::npos) return at;
    const size_t to = std::min(line.find_first_not_of('\\', at), line.size());
    *marked = to > at;
    return head_line(std::string(line.substr(0, at)) + std::string(line.substr(to))) ? at : std::string_view::npos;
}

// A cell's line, put in the script.
void script_line(std::string& script, std::string_view line) {
    bool marked = false;
    const size_t at = mark_at(line, &marked);
    if (at == std::string_view::npos) script += line;
    else script.append(line.substr(0, at)).append("\\").append(line.substr(at));
    script += '\n';
}

std::string kind_of_head(std::string_view line) {
    if (line.find("[markdown]") != std::string_view::npos || line.find("[md]") != std::string_view::npos) return "markdown";
    if (line.find("[raw]") != std::string_view::npos) return "raw";
    return "code";
}

}  // namespace

bool notebook_read(std::string_view text, std::vector<NotebookCell>* cells, std::string* script) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object() || !doc.root()["cells"].is_array()) return false;
    cells->clear();
    script->clear();
    for (const json::Value c : doc.root()["cells"]) {
        NotebookCell cell;
        cell.kind = std::string(c["cell_type"].str());
        if (cell.kind != "markdown" && cell.kind != "raw") cell.kind = "code";
        cell.source = std::string(chomp(source_of(c)));
        if (cell.kind == "code") {
            const json::Value outputs = c["outputs"];
            cell.output = output_of(outputs);
            if (outputs.is_array() && outputs.size()) {
                std::string s;
                pretty(s, outputs, 3);
                cell.outputs = std::make_shared<const std::string>(std::move(s));
            }
            if (c["execution_count"].is_number()) cell.count = c["execution_count"].integer();
        }
        if (!script->empty()) *script += "\n";
        *script += cell.kind == "code" ? "# %%\n" : cell.kind == "markdown" ? "# %% [markdown]\n" : "# %% [raw]\n";
        for (size_t at = 0; at <= cell.source.size() && !cell.source.empty();) {
            const size_t nl = std::min(cell.source.find('\n', at), cell.source.size());
            const std::string_view l(cell.source.data() + at, nl - at);
            if (cell.kind != "markdown") script_line(*script, l);
            else script_line(*script, (l.empty() ? "#" : "# ") + std::string(l));  // (each line commented: the script is still Python)
            at = nl + 1;
        }
        cells->push_back(std::move(cell));
    }
    return true;
}

std::string notebook_language(std::string_view text) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return "python";
    const json::Value meta = doc.root()["metadata"];
    std::string lang(meta["language_info"]["name"].str());
    if (lang.empty()) lang = meta["kernelspec"]["language"].str();
    for (char& c : lang) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lang.empty() ? "python" : lang;
}

namespace {

// An HTML widget's value as its text: no tags, its entities read.
std::string html_text(std::string_view h) {
    std::string out;
    for (size_t i = 0; i < h.size(); ++i) {
        if (h[i] == '<') {
            const size_t e = h.find('>', i);
            if (e == std::string_view::npos) break;
            i = e;
        } else if (h[i] == '&') {
            const size_t e = h.find(';', i);
            const std::string_view name = e == std::string_view::npos || e - i > 8 ? std::string_view() : h.substr(i + 1, e - i - 1);
            const char* as = name == "lt" ? "<" : name == "gt" ? ">" : name == "amp" ? "&" : name == "quot" ? "\"" : name == "#39" || name == "apos" ? "'" : name == "nbsp" ? " " : nullptr;
            if (as) out += as, i = e;
            else out += '&';
        } else {
            out += h[i];
        }
    }
    return out;
}

std::string scalar(json::Value v) {
    if (v.is_string()) return "'" + std::string(v.str()) + "'";
    if (v.is_number()) {
        const double d = v.number();
        if (d == std::floor(d) && std::abs(d) < 1e15) return std::to_string(static_cast<long long>(d));
        char b[32];
        std::snprintf(b, sizeof b, "%g", d);
        return b;
    }
    if (v.type() == json::Type::Bool) return v.boolean() ? "True" : "False";
    if (v.is_array()) {
        std::string out = "[";
        for (size_t k = 0; k < v.size(); ++k) out += (k ? ", " : "") + scalar(v.at(k));
        return out + "]";
    }
    return v.type() == json::Type::Null ? "None" : "\xE2\x80\xA6";
}

// A progress bar's value as tqdm draws it: ten cells, eighths in the last.
std::string bar(double value, double lo, double hi) {
    const double f = hi > lo ? std::clamp((value - lo) / (hi - lo), 0.0, 1.0) : 0.0;
    const int eighths = static_cast<int>(f * 80);
    static const char* const parts[] = {"", "\xE2\x96\x8F", "\xE2\x96\x8E", "\xE2\x96\x8D", "\xE2\x96\x8C", "\xE2\x96\x8B", "\xE2\x96\x8A", "\xE2\x96\x89"};
    std::string out;
    int cells = 0;
    for (; cells < eighths / 8; ++cells) out += "\xE2\x96\x88";
    if (cells < 10 && eighths % 8) out += parts[eighths % 8], ++cells;
    for (; cells < 10; ++cells) out += ' ';
    return out;
}

std::string widget_line(json::Value state, std::string_view id, int depth) {
    const json::Value m = state[id];
    if (!m.exists() || depth > 8) return "?";
    const json::Value st = m["state"];
    std::string name(m["model_name"].str());
    if (name.ends_with("Model")) name.resize(name.size() - 5);
    const std::string desc(st["description"].str());
    if (name.ends_with("Box")) {
        std::vector<std::string> kids, kinds;
        for (const json::Value c : st["children"]) {
            std::string_view k = c.str();
            if (k.starts_with("IPY_MODEL_")) k.remove_prefix(10);
            kids.push_back(widget_line(state, k, depth + 1));
            kinds.emplace_back(state[k]["model_name"].str());
        }
        // tqdm's bar: its text, the bar, and its numbers.
        if (kids.size() == 3 && kinds[0] == "HTMLModel" && kinds[1].ends_with("ProgressModel") && kinds[2] == "HTMLModel") return kids[0] + "|" + kids[1] + "|" + kids[2];
        std::string out;
        for (const std::string& k : kids) out += (out.empty() ? "" : "  ") + k;
        return out.empty() ? name : out;
    }
    if (name.ends_with("Progress")) return bar(st["value"].number(0), st["min"].number(0), st["max"].number(100));
    if (name == "HTML" || name == "HTMLMath" || name == "Label") return (desc.empty() ? "" : desc + " ") + html_text(st["value"].str());
    if (name == "Output") return "Output";
    std::string out = name;
    if (!desc.empty()) out += " " + desc;
    if (st["value"].exists()) {
        out += " = " + scalar(st["value"]);
        if (st["min"].exists() && st["max"].exists()) out += " (" + scalar(st["min"]) + " to " + scalar(st["max"]) + ")";
    }
    return out;
}

}  // namespace

std::map<std::string, std::string> notebook_widgets(std::string_view text) {
    std::map<std::string, std::string> out;
    if (text.find("widget-state+json") == std::string_view::npos) return out;  // (most keep none: not read again for nothing)
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    const json::Value state = doc.root()["metadata"]["widgets"]["application/vnd.jupyter.widget-state+json"]["state"];
    for (const json::Value m : state) out.emplace(std::string(m.key()), widget_line(state, m.key(), 0));
    return out;
}

bool notebook_set_outputs(NotebookCell* cell, std::string_view outputs, i64 count) {
    json::Doc doc;
    if (!doc.parse(std::string(outputs)) || !doc.root().is_array()) return false;
    cell->output = output_of(doc.root());
    cell->count = count;
    cell->outputs = nullptr;
    if (doc.root().size()) {
        std::string s;
        pretty(s, doc.root(), 3, kOutputs);  // (as Jupyter writes them in the file)
        cell->outputs = std::make_shared<const std::string>(std::move(s));
    }
    return true;
}

namespace {

// Text as a terminal leaves each of its lines: what is after its last
// carriage return (one at its end is kept, for what comes next to write over).
std::string overwritten(std::string_view text) {
    std::string kept;
    kept.reserve(text.size());
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        const bool ended = nl != std::string_view::npos;
        if (!ended) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        const bool back = line.ends_with('\r');
        while (line.ends_with('\r')) line.remove_suffix(1);
        if (const size_t cr = line.rfind('\r'); cr != std::string_view::npos) line.remove_prefix(cr + 1);
        kept += line;
        if (ended) kept += '\n';
        else if (back) kept += '\r';
        at = nl + 1;
    }
    return kept;
}

// Where a UTF-8 character starts, at or before `at`.
size_t char_start(std::string_view s, size_t at) {
    while (at > 0 && at < s.size() && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) --at;
    return at;
}

}  // namespace

bool NotebookOutputs::add(std::string_view output, std::string_view drawn) {
    json::Doc doc;
    if (!doc.parse(std::string(output)) || !doc.root().is_object()) return false;
    const json::Value o = doc.root();
    if (o["output_type"].str() != "stream") {
        if (!drawn.empty())
            for (Out& had : outs_)
                if (had.drawn == drawn) return had.json = output, true;
        outs_.emplace_back();
        outs_.back().json = output;
        outs_.back().drawn = drawn;
        return true;
    }
    const std::string_view name = o["name"].str();
    const std::string piece = source_of_text(o["text"]);
    if (outs_.empty() || !outs_.back().json.empty() || outs_.back().stream != name) {  // (after the same stream's text: one text)
        outs_.emplace_back();
        outs_.back().stream = name;
    }
    Out& s = outs_.back();
    // What the piece can write over: its text's last line, if it goes back
    // over it (a carriage return before its first newline, or one that line
    // ends with); else nothing before it.
    const size_t cr = piece.find('\r'), nl = piece.find('\n');
    const bool back = (cr != std::string::npos && (nl == std::string::npos || cr < nl)) || s.text.ends_with('\r');
    const size_t from = back ? s.line : s.text.size();
    const std::string kept = overwritten(back ? s.text.substr(from) + piece : piece);
    s.text.resize(from);
    for (size_t k = kept.find('\n'); k != std::string::npos; k = kept.find('\n', k + 1)) ++s.lines, s.line = from + k + 1;
    s.text += kept;
    return true;
}

std::string NotebookOutputs::list(size_t most) const {
    std::string out = "[";
    for (const Out& o : outs_) {
        if (out.size() > 1) out += ", ";
        if (o.stream.empty()) {
            out += o.json;
            continue;
        }
        out += "{\"name\": ";
        json::quote(out, o.stream);
        out += ", \"output_type\": \"stream\", \"text\": ";
        if (o.text.size() <= most) {
            json::quote(out, o.text);
            out += "}";
            continue;
        }
        // Its first lines (as many as a view shows, and some), and its last.
        const std::string_view text = o.text, body = chomp(text);
        size_t head = 0;
        for (int k = 0; k < 64 && head < text.size(); ++k) {
            const size_t nl = text.find('\n', head);
            head = nl == std::string_view::npos ? text.size() : nl + 1;
        }
        if (head > most / 2) {  // (too long: as many whole lines as fit, else as much of the first)
            const size_t nl = text.rfind('\n', most / 2 - 1);
            head = nl != std::string_view::npos ? nl + 1 : char_start(text, most / 2);
        }
        const size_t last = body.find_last_of('\n') == std::string_view::npos ? 0 : body.find_last_of('\n') + 1;
        std::string cut(text.substr(0, head));
        if (!cut.ends_with('\n')) cut += '\n';
        if (last >= head) cut += text.substr(char_start(text, std::max(last, text.size() - most / 2)));
        json::quote(out, cut);
        const u64 after = static_cast<u64>(std::count(text.begin() + static_cast<std::ptrdiff_t>(body.size()), text.end(), '\n'));  // (the newlines it ends with)
        out += ", \"blit_lines\": " + std::to_string(o.lines - after) + "}";
    }
    out += "]";
    return out;
}

std::vector<CellMatch> notebook_match(const std::vector<NotebookCell>& now, const std::vector<NotebookCell>& model) {
    std::vector<CellMatch> out(now.size());
    std::vector<bool> taken(model.size(), false);
    // The model's cells by their kind and text, each such list in order
    // (the first not taken is at `next`): found at once however many
    // cells there are, as notebook_match runs on each change.
    struct Same {
        std::vector<size_t> at;
        size_t next = 0;
    };
    std::map<std::string_view, std::unordered_map<std::string_view, Same>> by;
    for (size_t j = 0; j < model.size(); ++j) by[model[j].kind][model[j].source].at.push_back(j);
    for (size_t i = 0; i < now.size(); ++i) {
        const auto kind = by.find(now[i].kind);
        if (kind == by.end()) continue;
        const auto it = kind->second.find(now[i].source);
        if (it == kind->second.end() || it->second.next == it->second.at.size()) continue;
        const size_t j = it->second.at[it->second.next++];
        out[i] = {static_cast<int>(j), true};
        taken[j] = true;
    }
    for (size_t i = 0; i < now.size(); ++i)
        if (out[i].at < 0 && i < model.size() && !taken[i] && model[i].kind == now[i].kind) out[i].at = static_cast<int>(i), taken[i] = true;
    return out;
}

std::vector<CellLines> notebook_cell_lines(std::string_view script) {
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < script.size();) {
        size_t nl = script.find('\n', at);
        if (nl == std::string_view::npos) nl = script.size();
        lines.push_back(script.substr(at, nl - at));
        at = nl + 1;
    }
    // (MATLAB's sections, "%% Title", where the script has no "# %%": its
    // cells. MATLAB has no #, and Python no line that starts with %%.)
    const bool matlab = std::ranges::none_of(lines, [](std::string_view l) { return head_line(l); }) && std::ranges::any_of(lines, matlab_head);
    std::vector<CellLines> out;
    for (u64 n = 0; n < lines.size(); ++n) {
        if (matlab ? matlab_head(lines[n]) : head_line(lines[n])) {
            if (!out.empty()) out.back().end = n;
            out.push_back({n, n + 1, n + 1, matlab || kind_of_head(lines[n]) == "code"});
        } else if (out.empty() && !lines[n].empty()) {
            out.push_back({0, 0, 0, true});  // (text before the first: a code cell, without a "# %%")
        }
    }
    if (!out.empty()) out.back().end = lines.size();
    // (A cell's last lines, if blank, are the gap before the next: not its.)
    for (CellLines& c : out)
        while (c.end > c.first && lines[c.end - 1].find_first_not_of(" \t\r") == std::string_view::npos) --c.end;
    return out;
}

std::vector<NotebookCell> notebook_cells(std::string_view script) {
    std::vector<NotebookCell> out;
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < script.size();) {
        size_t nl = script.find('\n', at);
        if (nl == std::string_view::npos) nl = script.size();
        lines.push_back(script.substr(at, nl - at));
        at = nl + 1;
    }
    for (const CellLines& c : notebook_cell_lines(script)) {
        NotebookCell cell;
        cell.kind = c.head == c.first || matlab_head(lines[c.head]) ? "code" : kind_of_head(lines[c.head]);
        for (u64 l = c.first; l < c.end; ++l) {
            std::string_view line = lines[l];
            std::string own;
            bool marked = false;
            if (const size_t at = mark_at(line, &marked); at != std::string_view::npos && marked) {  // (script_line's backslash off)
                own.append(line.substr(0, at)).append(line.substr(at + 1));
                line = own;
            }
            if (cell.kind == "markdown") {  // (its comment marks off)
                if (line.starts_with("# ")) line.remove_prefix(2);
                else if (line.starts_with("#")) line.remove_prefix(1);
            }
            if (l > c.first) cell.source += '\n';
            cell.source += line;
        }
        out.push_back(std::move(cell));
    }
    return out;
}

std::string notebook_write(std::string_view original, std::string_view script, const std::vector<NotebookCell>* model) {
    json::Doc doc;
    const bool had = doc.parse(std::string(original)) && doc.root().is_object();
    // The notebook's cells, as they were; each of the script's matched to
    // one of them (its id and metadata), and to one of the model's (its
    // outputs and count).
    std::vector<NotebookCell> was;
    for (const json::Value c : had ? doc.root()["cells"] : json::Value()) {
        NotebookCell cell;
        cell.kind = c["cell_type"].str() == "markdown" || c["cell_type"].str() == "raw" ? std::string(c["cell_type"].str()) : std::string("code");
        cell.source = std::string(chomp(source_of(c)));
        was.push_back(std::move(cell));
    }
    std::vector<NotebookCell> own;
    if (!model) {
        std::string ignored;
        if (had) notebook_read(original, &own, &ignored);
        model = &own;
    }
    const std::vector<NotebookCell> cells = notebook_cells(script);
    const std::vector<CellMatch> match = notebook_match(cells, was), ran = notebook_match(cells, *model);
    std::vector<NotebookPut> put(cells.size());
    for (size_t i = 0; i < cells.size(); ++i) {
        put[i].kind = cells[i].kind, put[i].source = cells[i].source;
        put[i].of = match[i].at, put[i].same = match[i].same;
        if (cells[i].kind != "code" || ran[i].at < 0) continue;
        const NotebookCell& r = (*model)[static_cast<size_t>(ran[i].at)];  // (changed since: kept, as Jupyter keeps them)
        if (r.outputs) put[i].outputs = *r.outputs;
        put[i].count = r.count;
    }
    return notebook_write_cells(original, put);
}

std::string notebook_write_cells(std::string_view original, const std::vector<NotebookPut>& cells, std::string_view metadata) {
    json::Doc doc;
    const json::Value root = doc.parse(std::string(original)) && doc.root().is_object() ? doc.root() : json::Value();
    std::vector<json::Value> old;
    for (const json::Value c : root["cells"]) old.push_back(c);
    const auto pretty_of = [](std::string_view text, int depth) {
        json::Doc d;
        std::string s;
        if (d.parse(std::string(text))) pretty(s, d.root(), depth);
        return s.empty() ? std::string("{}") : s;
    };
    std::mt19937_64 rng(std::random_device{}());
    std::string out = "{\n \"cells\": [";
    for (size_t i = 0; i < cells.size(); ++i) {
        const NotebookPut& c = cells[i];
        const json::Value o = c.of >= 0 && static_cast<size_t>(c.of) < old.size() ? old[static_cast<size_t>(c.of)] : json::Value();
        out += i ? ",\n  {" : "\n  {";
        // Its members in order of name: what the notebook had, its kind,
        // its text, and its outputs and count.
        std::map<std::string, std::string> m;
        for (const json::Value v : o) {
            const std::string_view k = v.key();
            if (k == "cell_type" || k == "source" || k == "outputs" || k == "execution_count") continue;
            std::string s;
            pretty(s, v, 3);
            m[std::string(k)] = std::move(s);
        }
        m["cell_type"] = std::string();
        json::quote(m["cell_type"], c.kind);
        m["source"] = std::string();
        if (c.same) pretty(m["source"], o["source"], 3);  // (as it was written: a string, or its lines)
        else source_lines(m["source"], c.source, 3);
        if (c.attached) {
            if (c.attachments.empty()) m.erase("attachments");
            else m["attachments"] = pretty_of(c.attachments, 3);
        }
        if (!m.contains("metadata")) m["metadata"] = c.metadata.empty() ? "{}" : pretty_of(c.metadata, 3);
        if (c.kind == "code") {
            m["outputs"] = c.outputs.empty() ? "[]" : c.outputs;
            m["execution_count"] = c.count >= 0 ? std::to_string(c.count) : "null";
        }
        const bool ids = !root["nbformat"].exists() || root["nbformat"].integer() > 4 || (root["nbformat"].integer() == 4 && root["nbformat_minor"].integer() >= 5);
        if (ids && !m.contains("id")) {
            char id[17];
            std::snprintf(id, sizeof id, "%016llx", static_cast<unsigned long long>(rng()));
            m["id"] = std::string("\"") + std::string(id, 8) + "\"";
        }
        bool first = true;
        for (const auto& [k, v] : m) {
            out += first ? "\n   " : ",\n   ";
            first = false;
            json::quote(out, k);
            out += ": ";
            out += v;
        }
        out += "\n  }";
    }
    out += cells.empty() ? "]" : "\n ]";
    // The rest of the notebook as it was (or a new one's).
    std::map<std::string, std::string> top;
    for (const json::Value v : root) {
        if (v.key() == "cells") continue;
        std::string s;
        pretty(s, v, 1);
        top[std::string(v.key())] = std::move(s);
    }
    if (!metadata.empty()) top["metadata"] = pretty_of(metadata, 1);
    if (!top.contains("metadata")) top["metadata"] = "{}";
    if (!top.contains("nbformat")) top["nbformat"] = "4";
    if (!top.contains("nbformat_minor")) top["nbformat_minor"] = "5";
    for (const auto& [k, v] : top) {
        out += ",\n ";
        json::quote(out, k);
        out += ": ";
        out += v;
    }
    out += "\n}\n";
    return out;
}

namespace {

std::string html_escaped(std::string_view s) {
    std::string out;
    for (const char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// A terminal's text without the escapes that colour it.
std::string without_escapes(std::string s) {
    for (size_t esc; (esc = s.find('\x1b')) != std::string::npos;) {
        size_t end = esc + 1;
        if (end < s.size() && s[end] == '[') {
            for (++end; end < s.size() && !(s[end] >= '@' && s[end] <= '~');) ++end;
        } else if (end < s.size() && s[end] == ']') {
            for (++end; end < s.size() && s[end] != '\a' && !(s[end] == '\\' && s[end - 1] == '\x1b');) ++end;
        }
        s.erase(esc, std::min(end + 1, s.size()) - esc);
    }
    return s;
}

}  // namespace

std::string notebook_outputs_html(std::string_view outputs, std::string_view title) {
    json::Doc d;
    if (!d.parse(std::string(outputs))) return {};
    std::string body;
    for (const json::Value o : d.root()) {
        const std::string_view type = o["output_type"].str();
        if (type == "stream") {
            const bool err = o["name"].str() == "stderr";
            body += std::string("<pre class=\"") + (err ? "stderr" : "stdout") + "\">" + html_escaped(without_escapes(source_of_text(o["text"]))) + "</pre>\n";
        } else if (type == "error") {
            std::string tb;
            for (const json::Value l : o["traceback"]) tb += std::string(l.str()) + "\n";
            if (tb.empty()) tb = std::string(o["ename"].str()) + ": " + std::string(o["evalue"].str());
            body += "<pre class=\"error\">" + html_escaped(without_escapes(tb)) + "</pre>\n";
        } else if (type == "execute_result" || type == "display_data") {
            const json::Value data = o["data"];
            std::string one;
            if (const json::Value h = data["text/html"]; h.exists()) {
                one = source_of_text(h);
            } else if (const json::Value svg = data["image/svg+xml"]; svg.exists()) {
                one = source_of_text(svg);
            } else if (data["image/png"].exists() || data["image/jpeg"].exists() || data["image/gif"].exists()) {
                const char* mime = data["image/png"].exists() ? "image/png" : data["image/jpeg"].exists() ? "image/jpeg" : "image/gif";
                std::string b64 = source_of_text(data[mime]);
                std::erase(b64, '\n');
                one = std::string("<img src=\"data:") + mime + ";base64," + b64 + "\">";
            } else if (const json::Value md = data["text/markdown"]; md.exists()) {
                one = "<pre class=\"markdown\">" + html_escaped(source_of_text(md)) + "</pre>";
            } else if (const json::Value tex = data["text/latex"]; tex.exists()) {
                one = "<pre class=\"latex\">" + html_escaped(source_of_text(tex)) + "</pre>";
            } else if (const json::Value t = data["text/plain"]; t.exists()) {
                one = "<pre>" + html_escaped(without_escapes(source_of_text(t))) + "</pre>";
            } else {
                std::string kinds;
                for (const json::Value m : data) kinds += (kinds.empty() ? "" : ", ") + std::string(m.key());
                one = "<p class=\"none\">(" + html_escaped(kinds.empty() ? "nothing" : kinds) + ")</p>";
            }
            if (const json::Value js = data["application/javascript"]; js.exists()) one += "<script>" + source_of_text(js) + "</script>";
            body += "<div class=\"output\">" + one + "</div>\n";
        }
    }
    if (body.empty()) return {};
    return "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>" + html_escaped(title) +
           "</title>\n<style>body{font:14px system-ui,sans-serif;margin:1.5em;color:#222}pre{font:13px ui-monospace,Menlo,monospace;white-space:pre-wrap}"
           ".stderr{background:#fdd;padding:.3em}.error{color:#a00}.output{margin:.6em 0}table{border-collapse:collapse}"
           "th,td{padding:.2em .6em;border-bottom:1px solid #ddd;text-align:right}.none{color:#888}"
           "@media(prefers-color-scheme:dark){body{background:#1e1e1e;color:#ddd}.stderr{background:#422}.error{color:#f88}th,td{border-color:#444}}</style>\n"
           "</head><body>\n" + body + "</body></html>\n";
}

}  // namespace blit
