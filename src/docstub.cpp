#include "docstub.hpp"

#include <cctype>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

// What is between the ( at `open` and its ), split at the commas outside
// brackets and strings; `close` where it ends (npos if it does not).
std::vector<std::string> args_of(std::string_view s, size_t open, size_t* close) {
    std::vector<std::string> out;
    int depth = 0;
    char quote = 0;
    size_t from = open + 1;
    for (size_t i = open; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
        else if (c == ')' || c == ']' || c == '}' || c == '>') {
            if (c == '>' && i > 0 && s[i - 1] == '-') continue;  // (->)
            if (--depth == 0) {
                if (const std::string a = trim(s.substr(from, i - from)); !a.empty()) out.push_back(a);
                if (close) *close = i;
                return out;
            }
        } else if (c == ',' && depth == 1) {
            out.push_back(trim(s.substr(from, i - from)));
            from = i + 1;
        }
    }
    if (close) *close = std::string_view::npos;
    return out;
}

// The last word of a C parameter's declaration, before its array brackets and default value.
std::string c_param_name(std::string p) {
    if (const size_t eq = p.find('='); eq != std::string::npos) p.resize(eq);
    while (!p.empty() && (p.back() == ' ' || p.back() == ']')) {
        if (p.back() == ']') p.resize(p.rfind('[') == std::string::npos ? 0 : p.rfind('['));
        else p.pop_back();
    }
    // (a function pointer: int (*cb)(int))
    if (const size_t star = p.find("(*"); star != std::string::npos) {
        size_t b = star + 2, e = b;
        while (e < p.size() && word_char(p[e])) ++e;
        return p.substr(b, e - b);
    }
    size_t e = p.size(), b = e;
    while (b > 0 && word_char(p[b - 1])) --b;
    if (b == e) return {};
    // (a type alone, `int` with no name: nothing to document by name)
    const std::string w = p.substr(b, e - b);
    if (b == 0 || trim(p.substr(0, b)).empty()) return {};
    if (w == "const" || w == "volatile") return {};
    return w;
}

}  // namespace

bool docstub_c(std::string_view decl, DocSig* out) {
    *out = {};
    // (to the parameters' parenthesis: the one after the name)
    size_t open = std::string_view::npos;
    for (size_t i = 0; i < decl.size(); ++i) {
        if (decl[i] == '{' || decl[i] == ';') break;
        if (decl[i] == '(' && i > 0) {
            size_t e = i;
            while (e > 0 && decl[e - 1] == ' ') --e;
            size_t b = e;
            while (b > 0 && (word_char(decl[b - 1]) || decl[b - 1] == ':' || decl[b - 1] == '~')) --b;
            if (b == e) continue;  // (an attribute's or a cast's)
            std::string name(decl.substr(b, e - b));
            if (name == "if" || name == "for" || name == "while" || name == "switch" || name == "return" || name == "sizeof" || name == "__attribute__" || name == "alignas" ||
                name == "decltype" || name == "noexcept")
                continue;
            open = i;
            out->name = name.substr(name.rfind(':') == std::string::npos ? 0 : name.rfind(':') + 1);
            // (what returns: the words before the name)
            std::string before = trim(decl.substr(0, b));
            for (const char* drop : {"static ", "inline ", "extern ", "constexpr ", "consteval ", "virtual ", "explicit ", "friend ", "[[nodiscard]] "})
                for (size_t at; (at = before.find(drop)) != std::string::npos;) before.erase(at, std::string_view(drop).size());
            if (before.starts_with("template")) {  // (its header gone past: to the > that closes its <)
                int depth = 0;
                for (size_t k = 0; k < before.size(); ++k) {
                    if (before[k] == '<') ++depth;
                    else if (before[k] == '>' && --depth == 0) {
                        before = trim(std::string_view(before).substr(k + 1));
                        break;
                    }
                }
            }
            before = trim(before);
            out->returns = !before.empty() && before != "void" && !before.ends_with("~") && out->name[0] != '~';
            break;
        }
    }
    if (open == std::string_view::npos) return false;
    size_t close = 0;
    for (const std::string& p : args_of(decl, open, &close)) {
        if (p == "void" || p == "..." ) continue;
        if (const std::string n = c_param_name(p); !n.empty()) out->params.push_back(n);
    }
    if (close == std::string_view::npos) return false;
    // (a trailing return type: auto f(int) -> int)
    if (const std::string_view rest = decl.substr(close + 1); rest.find("->") != std::string_view::npos) {
        const std::string t = trim(rest.substr(rest.find("->") + 2, rest.find_first_of("{;") - rest.find("->") - 2));
        out->returns = t != "void" && !t.empty();
    }
    return true;
}

bool docstub_python(std::string_view def, std::string_view body, DocSig* out) {
    *out = {};
    std::string d = trim(def);
    if (d.starts_with("async ")) d = trim(std::string_view(d).substr(6));
    if (!d.starts_with("def ")) return false;
    const size_t open = d.find('(');
    if (open == std::string::npos) return false;
    out->name = trim(std::string_view(d).substr(4, open - 4));
    size_t close = 0;
    for (std::string p : args_of(d, open, &close)) {
        if (const size_t c = p.find(':'); c != std::string::npos) p.resize(c);
        if (const size_t e = p.find('='); e != std::string::npos) p.resize(e);
        p = trim(p);
        if (p.empty() || p == "self" || p == "cls" || p == "/" || p == "*") continue;
        out->params.push_back(p);
    }
    if (close == std::string::npos) return false;
    const std::string rest = d.substr(close + 1);
    if (const size_t arrow = rest.find("->"); arrow != std::string::npos) {
        const std::string t = trim(std::string_view(rest).substr(arrow + 2, rest.rfind(':') - arrow - 2));
        out->returns = t != "None" && !t.empty();
    } else {  // (no annotation: whether its body returns a value)
        for (size_t at = body.find("return"); at != std::string_view::npos; at = body.find("return", at + 6)) {
            const bool word = (at == 0 || !word_char(body[at - 1])) && (at + 6 >= body.size() || !word_char(body[at + 6]));
            size_t v = at + 6;
            while (v < body.size() && body[v] == ' ') ++v;
            if (word && v < body.size() && body[v] != '\n' && body[v] != '#' && body.compare(v, 4, "None") != 0) out->returns = true;
        }
    }
    for (size_t at = body.find("raise "); at != std::string_view::npos; at = body.find("raise ", at + 6))
        if (at == 0 || !word_char(body[at - 1])) out->raises = true;
    return true;
}

bool docstub_matlab(std::string_view line, DocSig* out) {
    *out = {};
    std::string l = trim(line);
    if (!l.starts_with("function")) return false;
    l = trim(std::string_view(l).substr(8));
    if (const size_t eq = l.find('='); eq != std::string::npos && l.find('(') > eq) {
        std::string outs = trim(std::string_view(l).substr(0, eq));
        if (outs.starts_with('[')) outs = outs.substr(1, outs.rfind(']') == std::string::npos ? std::string::npos : outs.rfind(']') - 1);
        std::string w;
        for (const char c : outs + " ") {
            if (word_char(c) || c == '~') w += c;
            else if (!w.empty()) out->outputs.push_back(w), w.clear();
        }
        l = trim(std::string_view(l).substr(eq + 1));
    }
    const size_t open = l.find('(');
    out->name = trim(std::string_view(l).substr(0, open));
    if (out->name.empty()) return false;
    if (open != std::string::npos)
        for (const std::string& p : args_of(l, open, nullptr))
            if (!p.empty() && p != "~") out->params.push_back(p);
    out->returns = !out->outputs.empty();
    return true;
}

std::string docstub_text(std::string_view lang, const DocSig& s, std::string_view style) {
    int stop = 1;
    auto tab = [&](std::string_view hint) { return "${" + std::to_string(stop++) + ":" + std::string(hint) + "}"; };
    std::string t;
    if (lang == "python") {
        t = "\"\"\"" + tab("Summary.") + "\n";
        if (style == "sphinx") {
            if (!s.params.empty() || s.returns) t += "\n";
            for (const std::string& p : s.params) t += ":param " + p + ": " + tab("") + "\n";
            if (s.returns) t += ":return: " + tab("") + "\n";
            if (s.raises) {
                t += ":raises " + tab("Exception");
                t += ": " + tab("") + "\n";
            }
        } else if (style == "numpy") {
            if (!s.params.empty()) {
                t += "\nParameters\n----------\n";
                for (const std::string& p : s.params) {
                    t += p + " : " + tab("type");
                    t += "\n    " + tab("Description.") + "\n";
                }
            }
            if (s.returns) {
                t += "\nReturns\n-------\n" + tab("type");
                t += "\n    " + tab("Description.") + "\n";
            }
            if (s.raises) {
                t += "\nRaises\n------\n" + tab("Exception");
                t += "\n    " + tab("When.") + "\n";
            }
        } else {  // google
            if (!s.params.empty()) {
                t += "\nArgs:\n";
                for (const std::string& p : s.params) t += "    " + p + ": " + tab("Description.") + "\n";
            }
            if (s.returns) t += "\nReturns:\n    " + tab("Description.") + "\n";
            if (s.raises) {
                t += "\nRaises:\n    " + tab("Exception");
                t += ": " + tab("When.") + "\n";
            }
        }
        return t + "\"\"\"$0";
    }
    if (lang == "matlab") {
        std::string up = s.name;
        for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        std::string args;
        for (const std::string& p : s.params) {
            std::string u = p;
            for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            args += (args.empty() ? "" : ", ") + u;
        }
        t = "%" + up + " " + tab("One line: what it does.") + "\n";
        t += "%   " + (s.outputs.empty() ? std::string() : (s.outputs.size() == 1 ? s.outputs[0] : "[" + [&] {
                 std::string o;
                 for (const std::string& x : s.outputs) o += (o.empty() ? "" : ", ") + x;
                 return o;
             }() + "]") + " = ") + up + "(" + args + ") " + tab("More about it.") + "\n";
        if (!s.params.empty()) {
            t += "%\n%   Inputs:\n";
            for (const std::string& p : s.params) t += "%     " + p + " - " + tab("") + "\n";
        }
        if (!s.outputs.empty()) {
            t += "%\n%   Outputs:\n";
            for (const std::string& o : s.outputs) t += "%     " + o + " - " + tab("") + "\n";
        }
        t.pop_back();
        return t + "$0";
    }
    // Doxygen (C, C++ and the like)
    t = "/**\n * @brief " + tab("Summary.") + "\n";
    if (!s.params.empty() || s.returns) t += " *\n";
    for (const std::string& p : s.params) t += " * @param " + p + " " + tab("") + "\n";
    if (s.returns) t += " * @return " + tab("") + "\n";
    return t + " */$0";
}

}  // namespace blit
