#include "covlines.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <memory>

#include "xmltree.hpp"

namespace blit {

namespace {

u32 number_at(std::string_view s, size_t* at) {
    u64 n = 0;
    while (*at < s.size() && s[*at] >= '0' && s[*at] <= '9' && n < 100'000'000) n = n * 10 + static_cast<u64>(s[(*at)++] - '0');
    return static_cast<u32>(n);
}
u64 count_of(const std::string& s) { return std::strtoull(s.c_str(), nullptr, 10); }

void put(std::map<u32, bool>& lines, u32 line, bool ran) {
    if (line) lines[line] = lines[line] || ran;
}

std::string_view line_at(std::string_view text, size_t* at) {
    size_t nl = text.find('\n', *at);
    if (nl == std::string_view::npos) nl = text.size();
    std::string_view l = text.substr(*at, nl - *at);
    *at = nl + 1;
    if (l.ends_with('\r')) l.remove_suffix(1);
    return l;
}

// "C '<\x01f\x02tb.sv\x01l\x0212\x01...\x01S\x0212-14,16>' 3": the lines of S are
// the point's (its own line, l, where there is no S).
bool read_verilator(std::string_view text, CovLines* into) {
    bool any = false;
    for (size_t at = 0; at < text.size();) {
        const std::string_view l = line_at(text, &at);
        const size_t close = l.rfind('\'');
        if (!l.starts_with("C '") || close <= 3) continue;
        const std::string_view body = l.substr(0, close);
        auto value = [&](std::string_view key) -> std::string_view {
            const size_t k = body.find("\x01" + std::string(key) + "\x02");
            if (k == std::string_view::npos) return {};
            const size_t v = k + key.size() + 2;
            return body.substr(v, body.find('\x01', v) - v);
        };
        const std::string_view page = value("page"), file = value("f");
        const bool line = page.starts_with("v_line");
        if ((!line && !page.starts_with("v_branch")) || file.empty() || file.ends_with("/verilated_std.sv")) continue;
        std::string_view which = value("S");
        if (which.empty() && line) which = value("l");
        const bool ran = l.substr(close + 1).find_first_of("123456789") != std::string_view::npos;
        for (size_t i = 0; i < which.size(); ++i) {
            const u32 a = number_at(which, &i);
            u32 b = a;
            if (i < which.size() && which[i] == '-') b = number_at(which, &++i);
            for (u32 n = a; n && n <= b && n - a < 100'000; ++n) put((*into)[std::string(file)], n, ran), any = true;
        }
    }
    return any;
}

// Questa's <stmt fn ln st hits>, its files by number in each scope's own <sourceTable>.
bool read_questa(const XmlNode& root, CovLines* into) {
    bool any = false;
    std::function<void(const XmlNode&, std::map<std::string, std::string>)> walk = [&](const XmlNode& n, std::map<std::string, std::string> files) {
        for (const auto& k : n.kids)
            if (k->name == "sourceTable")
                for (const auto& f : k->kids)
                    if (f->name == "fileMap") files[f->attr("fn")] = f->attr("path");
        for (const auto& k : n.kids) {
            if (k->name == "sourceTable") continue;
            if (k->name != "stmt") {
                if (!k->kids.empty()) walk(*k, files);
                continue;
            }
            const std::string fn = k->attr("fn");
            const auto f = fn.empty() && files.size() == 1 ? files.begin() : files.find(fn);
            if (f == files.end()) continue;
            put((*into)[f->second], static_cast<u32>(count_of(k->attr("ln"))), count_of(k->attr("hits")) > 0);
            any = true;
        }
    };
    walk(root, {});
    return any;
}

// UCIS XML: <blockCoverage>'s statements, each with its <id file line> and count.
bool read_ucis(const XmlNode& root, CovLines* into) {
    std::map<std::string, std::string> files;
    for (const auto& k : root.kids)
        if (k->name == "sourceFiles") files[k->attr("id")] = k->attr("fileName");
    bool any = false;
    std::function<void(const XmlNode&)> walk = [&](const XmlNode& n) {
        for (const auto& k : n.kids) {
            const XmlNode* id = k->name == "statement" ? k->kid("id") : nullptr;
            const XmlNode* bin = id ? k->kid("bin") : nullptr;
            const XmlNode* c = bin ? bin->kid("contents") : id ? k->kid("contents") : nullptr;
            if (!c) {
                if (k->name != "covergroupCoverage" && k->name != "toggleCoverage") walk(*k);
                continue;
            }
            const auto f = files.find(id->attr("file"));
            put((*into)[f == files.end() ? id->attr("file") : f->second], static_cast<u32>(count_of(id->attr("line"))), count_of(c->attr("coverageCount")) > 0);
            any = true;
        }
    };
    walk(root);
    return any;
}

// IMC's table of blocks: "Count  Block Line  Kind ...", a block by its first line.
bool read_imc(std::string_view text, CovLines* into) {
    std::string file;
    bool table = false, any = false;
    for (size_t at = 0; at < text.size();) {
        const std::string_view l = line_at(text, &at);
        if (l.starts_with("File name: ")) file = l.substr(11), table = false;
        else if (l.starts_with("Count ") && l.find(" Block ") != std::string_view::npos && l.find(" Line ") != std::string_view::npos) table = true;
        else if (l.empty()) table = false;
        else if (table && l[0] >= '0' && l[0] <= '9') {
            size_t i = 0;
            u32 n[3] = {};
            for (u32& x : n) {
                x = number_at(l, &i);
                while (i < l.size() && l[i] == ' ') ++i;
            }
            while (file.ends_with(' ')) file.pop_back();
            put((*into)[file], n[2], n[0] > 0);
            any = true;
        }
    }
    return any;
}

// urg's modinfo.txt: under "Line Coverage for Module : M" the source with
// "8   1/1   code" where a line has statements: how many of them ran. (The
// lines of an included file are said to be the module's own file's.)
bool read_urg(std::string_view text, CovLines* into) {
    std::string file;
    bool source = false, lines = false, any = false;
    for (size_t at = 0; at < text.size();) {
        const std::string_view l = line_at(text, &at);
        if (l.starts_with("Source File(s) :")) {
            source = true, file.clear();
        } else if (source && l.starts_with('/')) {
            if (file.empty()) file = l;
        } else if (l.starts_with("Line Coverage for ")) {
            lines = true, source = false;
        } else if (l.starts_with("-----") || l.starts_with("=====")) {
            lines = false;
        } else if (lines && !file.empty() && !l.empty() && l[0] >= '0' && l[0] <= '9') {
            size_t i = 0;
            const u32 n = number_at(l, &i);
            while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
            const size_t from = i;
            const u32 ran = number_at(l, &i);
            if (i == from || i >= l.size() || l[i] != '/') continue;
            const size_t slash = i++;
            const u32 of = number_at(l, &i);
            if (i == slash + 1 || !of || (i < l.size() && l[i] != ' ' && l[i] != '\t')) continue;
            put((*into)[file], n, ran > 0);
            any = true;
        }
    }
    return any;
}

}  // namespace

bool cov_lines_read(std::string_view text, CovLines* into) {
    if (text.starts_with("# SystemC::Coverage")) return read_verilator(text, into);
    if (text.find("Block Detail Report") != std::string_view::npos) return read_imc(text, into);
    if (text.find("Line Coverage for ") != std::string_view::npos) return read_urg(text, into);
    if (text.find("<stmt ") == std::string_view::npos && text.find("blockCoverage") == std::string_view::npos) return false;
    const std::unique_ptr<XmlNode> doc = xml_parse(text);
    if (!doc) return false;
    if (const XmlNode* u = doc->kid("UCIS")) return read_ucis(*u, into);
    return read_questa(*doc, into);
}

std::string cov_local_path(const std::string& path, const std::vector<std::string>& files) {
    if (std::ranges::contains(files, path)) return path;
    // How many folders and names the ends of two paths share.
    auto shared = [&](const std::string& f) {
        size_t n = 0, i = path.size(), j = f.size();
        while (i > 0 && j > 0 && path[i - 1] == f[j - 1]) {
            --i, --j;
            if ((i == 0 || path[i - 1] == '/') && (j == 0 || f[j - 1] == '/')) ++n;
        }
        return n;
    };
    size_t best = 0, many = 0;
    std::string found;
    for (const std::string& f : files) {
        const size_t n = shared(f);
        if (n > best) best = n, many = 1, found = f;
        else if (n == best && n) ++many;
    }
    return many == 1 ? found : std::string();
}

}  // namespace blit
