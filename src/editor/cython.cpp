#include "cython.hpp"
#include "shell.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace blit {

namespace {

// Text in HTML: its tags out, its entities read.
std::string plain(std::string_view h) {
    std::string out;
    for (size_t i = 0; i < h.size(); ++i) {
        if (h[i] == '<') {
            const size_t gt = h.find('>', i);
            if (gt == std::string_view::npos) break;
            i = gt;
            continue;
        }
        if (h[i] == '&') {
            const size_t semi = h.find(';', i);
            if (semi != std::string_view::npos && semi - i <= 8) {
                const std::string_view e = h.substr(i + 1, semi - i - 1);
                char c = 0;
                if (e == "lt") c = '<';
                else if (e == "gt") c = '>';
                else if (e == "amp") c = '&';
                else if (e == "quot" || e == "#34") c = '"';
                else if (e == "#39" || e == "apos" || e == "#x27") c = '\'';
                else if (e == "#xA0" || e == "nbsp" || e == "#160") c = ' ';
                if (c) {
                    out += c;
                    i = semi;
                    continue;
                }
            }
        }
        out += h[i];
    }
    return out;
}

}  // namespace

std::vector<CythonLine> cython_annotation(std::string_view html) {
    // <pre class="cython line score-19" onclick="...">+<span class="">0012</span>: code</pre>
    std::vector<CythonLine> out;
    size_t at = 0;
    while ((at = html.find("<pre class=\"cython line score-", at)) != std::string_view::npos) {
        const size_t num = at + 30;
        const size_t gt = html.find('>', num), end = html.find("</pre>", num);
        at = num;
        if (gt == std::string_view::npos || end == std::string_view::npos || gt > end) continue;
        CythonLine l;
        l.score = std::atoi(std::string(html.substr(num, 6)).c_str());
        std::string body = plain(html.substr(gt + 1, end - gt - 1));
        size_t k = 0;
        while (k < body.size() && (body[k] == '+' || body[k] == ' ')) ++k;
        size_t d = k;
        while (d < body.size() && std::isdigit(static_cast<unsigned char>(body[d]))) ++d;
        if (d == k) continue;
        l.line = static_cast<u32>(std::strtoul(body.substr(k, d - k).c_str(), nullptr, 10));
        if (d < body.size() && body[d] == ':') ++d;
        if (d < body.size() && body[d] == ' ') ++d;
        l.code = body.substr(d);
        while (!l.code.empty() && (l.code.back() == '\n' || l.code.back() == '\r')) l.code.pop_back();
        out.push_back(std::move(l));
        at = end;
    }
    return out;
}

std::string cython_command(const std::string& python, const std::string& source, std::string_view text, const std::string& out_c) {
    const bool cpp = text.find("# distutils: language = c++") != std::string_view::npos || text.find("# distutils: language=c++") != std::string_view::npos;
    std::string which;
    if (const size_t slash = python.rfind('/'); slash != std::string::npos) {
        const std::string beside = sh_quote(python.substr(0, slash) + "/cython"), py = sh_quote(python);
        which = "if [ -x " + beside + " ]; then set -- " + beside + "; elif " + py + " -c 'import Cython' 2>/dev/null; then set -- " + py + " -m cython; el";
    }
    return which + "if command -v cython >/dev/null 2>&1; then set -- cython; elif python3 -c 'import Cython' 2>/dev/null; then set -- python3 -m cython; "
           "else echo 'Cython is not installed (pip install cython)' >&2; exit 127; fi; "
           "\"$@\" -a" + std::string(cpp ? " --cplus" : "") + " -o " + sh_quote(out_c) + " " + sh_quote(source);
}

std::string cython_markdown(const std::vector<CythonLine>& lines, const std::string& name, const std::string& path) {
    std::vector<const CythonLine*> scored;
    for (const CythonLine& l : lines)
        if (l.score > 0) scored.push_back(&l);
    std::ranges::stable_sort(scored, [](const CythonLine* a, const CythonLine* b) { return a->score > b->score; });
    std::string md = "# Cython: " + name + "\n\n";
    md += std::to_string(scored.size()) + " of " + std::to_string(lines.size()) + " lines call into Python (cython -a), the most first. A line's score is how much of the C Cython made of it goes through Python's C API: typing its variables (cdef), its loop's index, and the functions it calls (cdef, cpdef, or nogil) brings it to 0.\n\n";
    if (!scored.empty()) {
        md += "| Line | Score | Code |\n|---:|---:|---|\n";
        for (size_t i = 0; i < scored.size() && i < 60; ++i) {
            std::string code = scored[i]->code;
            for (char& c : code)
                if (c == '|') c = '/';
            while (!code.empty() && code.front() == ' ') code.erase(code.begin());
            md += "| [" + std::to_string(scored[i]->line) + "](" + path + "#L" + std::to_string(scored[i]->line) + ") | " + std::to_string(scored[i]->score) + " | `" + code + "` |\n";
        }
        if (scored.size() > 60) md += "\nAnd " + std::to_string(scored.size() - 60) + " more, in the Problems tab.\n";
    }
    return md;
}

}  // namespace blit
