// C and C++ text read and written for the build and the code insight (cxxtext.hpp).
#include "cxxtext.hpp"
#include "shell.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <set>

#include "json.hpp"
#include "strutil.hpp"
#include "windowshost.hpp"

namespace blit {

namespace {

bool ident_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string_view trim(std::string_view s) { return str_trim(s, kSpace); }

void replace_all(std::string* s, std::string_view from, std::string_view to) {
    for (size_t at = 0; (at = s->find(from, at)) != std::string::npos; at += to.size()) s->replace(at, from.size(), to);
}

u64 number(std::string_view s, size_t* used = nullptr) {
    u64 n = 0;
    size_t i = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') n = n * 10 + static_cast<u64>(s[i++] - '0');
    if (used) *used = i;
    return n;
}

// The '>' that closes the '<' at `open` in a type (nested ones, and the
// parentheses of a function type, inside); npos where it is not a type's:
// a quote, a semicolon or the line's end comes first.
size_t closing_angle(std::string_view s, size_t open) {
    int depth = 0, paren = 0;
    for (size_t i = open; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\'' || c == '"' || c == '\n' || c == ';' || static_cast<unsigned char>(c) == 0xE2) return std::string_view::npos;  // (‘ and ’ are E2 80 98/99)
        if (c == '(') ++paren;
        else if (c == ')') {
            if (!paren) return std::string_view::npos;
            --paren;
        } else if (c == '<') {
            ++depth;
        } else if (c == '>') {
            if (i > open && s[i - 1] == '-') continue;  // (->)
            if (--depth == 0) return i;
        }
    }
    return std::string_view::npos;
}

// The arguments between '<' and '>', split at their own commas.
std::vector<std::string_view> template_args(std::string_view inner) {
    std::vector<std::string_view> out;
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < inner.size(); ++i) {
        const char c = inner[i];
        if (c == '<' || c == '(' || c == '[') ++depth;
        else if ((c == '>' && !(i > 0 && inner[i - 1] == '-')) || c == ')' || c == ']') --depth;
        else if (c == ',' && depth == 0) {
            out.push_back(trim(inner.substr(from, i - from)));
            from = i + 1;
        }
    }
    out.push_back(trim(inner.substr(from)));
    return out;
}

// A standard template's name and its arguments, those that are its
// defaults dropped and the character types' own names used.
std::string standard_template(const std::string& name, std::vector<std::string> args) {
    if (name.starts_with("std::")) {
        static const char* const kDefaults[] = {"std::allocator<", "std::char_traits<", "std::less<", "std::hash<", "std::equal_to<", "std::default_delete<"};
        while (args.size() > 1 && std::ranges::any_of(kDefaults, [&](const char* d) { return args.back().starts_with(d); })) args.pop_back();
        if ((name == "std::stack" || name == "std::queue") && args.size() == 2 && args[1] == "std::deque<" + args[0] + ">") args.pop_back();
        if (name == "std::priority_queue" && args.size() == 2 && args[1] == "std::vector<" + args[0] + ">") args.pop_back();
        if (args.size() == 1) {
            static const std::pair<const char*, const char*> kChars[] = {{"char", ""}, {"wchar_t", "w"}, {"char8_t", "u8"}, {"char16_t", "u16"}, {"char32_t", "u32"}};
            static const std::pair<const char*, const char*> kNamed[] = {
                {"std::basic_string", "string"},           {"std::basic_string_view", "string_view"}, {"std::basic_ostream", "ostream"},
                {"std::basic_istream", "istream"},         {"std::basic_iostream", "iostream"},       {"std::basic_ostringstream", "ostringstream"},
                {"std::basic_istringstream", "istringstream"}, {"std::basic_stringstream", "stringstream"}, {"std::basic_ofstream", "ofstream"},
                {"std::basic_ifstream", "ifstream"},       {"std::basic_fstream", "fstream"},         {"std::basic_regex", "regex"},
                {"std::basic_streambuf", "streambuf"},     {"std::basic_filebuf", "filebuf"},         {"std::basic_stringbuf", "stringbuf"},
                {"std::basic_ios", "ios"}};
            for (const auto& [n, shown] : kNamed) {
                if (name != n) continue;
                for (const auto& [ch, prefix] : kChars) {
                    if (args[0] != ch) continue;
                    const bool streamy = !std::string_view(shown).starts_with("string");  // (wostream; but u16string)
                    if (streamy && std::strlen(prefix) > 1) break;
                    return std::string("std::") + prefix + shown;
                }
            }
        }
    }
    std::string out = name + "<";
    for (size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + args[i];
    return out + ">";
}

std::string shorten(std::string_view s) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '<' && i > 0 && ident_char(s[i - 1]) && !out.ends_with("operator")) {
            const size_t close = closing_angle(s, i);
            if (close != std::string_view::npos) {
                std::vector<std::string> args;
                for (std::string_view a : template_args(s.substr(i + 1, close - i - 1))) args.push_back(shorten(a));
                size_t ns = out.size();
                while (ns > 0 && (ident_char(out[ns - 1]) || out[ns - 1] == ':')) --ns;
                const std::string name = out.substr(ns);
                out.resize(ns);
                out += standard_template(name, std::move(args));
                i = close + 1;
                continue;
            }
        }
        out += c;
        ++i;
    }
    return out;
}

// A string in C's escapes, from just after its opening quote: what it says,
// and where it ended (after its closing quote).
bool c_string(std::string_view s, size_t* at, std::string* out) {
    size_t i = *at;
    while (i < s.size()) {
        const char c = s[i++];
        if (c == '"') {
            *at = i;
            return true;
        }
        if (c != '\\' || i >= s.size()) {
            *out += c;
            continue;
        }
        const char e = s[i++];
        switch (e) {
            case 'n': *out += '\n'; break;
            case 't': *out += '\t'; break;
            case 'r': *out += '\r'; break;
            case '\\': *out += '\\'; break;
            case '"': *out += '"'; break;
            case '\'': *out += '\''; break;
            default:
                if (e >= '0' && e <= '7') {  // (octal, up to three digits)
                    int v = e - '0';
                    for (int k = 0; k < 2 && i < s.size() && s[i] >= '0' && s[i] <= '7'; ++k) v = v * 8 + (s[i++] - '0');
                    *out += static_cast<char>(v);
                } else {
                    *out += e;
                }
        }
    }
    return false;
}

}  // namespace

// ---------------------------------------------------------------- messages

std::string short_type_names(std::string_view text) {
    std::string s(text);
    for (const char* ns : {"std::__cxx11::", "std::__1::", "std::__ndk1::", "std::__debug::"}) replace_all(&s, ns, "std::");
    replace_all(&s, "::__cxx11::", "::");
    replace_all(&s, "chrono::_V2::", "chrono::");
    if (s.find('<') == std::string::npos) return s;
    return shorten(s);
}

std::string short_symbol_name(std::string_view name) { return short_type_names(without_abi_tags(name)); }

std::string without_abi_tags(std::string_view name) {
    std::string s(name);
    for (size_t at = 0; (at = s.find("[abi:", at)) != std::string::npos;) {
        const size_t end = s.find(']', at);
        if (end == std::string::npos) break;
        s.erase(at, end + 1 - at);
    }
    return s;
}

bool instantiation_note(std::string_view m) {
    return m.find("required from") != std::string_view::npos || m.starts_with("In instantiation of") || m.starts_with("in instantiation of") ||
           m.starts_with("In substitution of") || m.find("required by substitution") != std::string_view::npos || m.ends_with("requested here") ||
           m.starts_with("while substituting") || m.find("required by the constraints") != std::string_view::npos;
}

std::vector<OverloadCandidate> overload_candidates(const std::vector<BuildNote>& notes, const std::function<std::string(const std::string&, u32)>& line_at) {
    std::vector<OverloadCandidate> out;
    auto unquote = [](std::string_view s) {
        s = trim(s);
        if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') s = s.substr(1, s.size() - 2);
        if (s.size() >= 6 && s.starts_with("\xE2\x80\x98") && s.ends_with("\xE2\x80\x99")) s = s.substr(3, s.size() - 6);
        return std::string(s);
    };
    bool open = false;  // (the notes after a candidate are why it was not taken)
    for (const BuildNote& n : notes) {
        std::string_view m = trim(n.message);
        // GCC: "candidate: 'void f(int)'", "candidate 2: '...'"; Clang: "candidate function not viable: why".
        std::string_view rest = m.starts_with("candidate") ? m.substr(9) : std::string_view();
        size_t digits = 0;
        if (rest.starts_with(' ')) number(rest.substr(1), &digits), digits = digits ? digits + 1 : 0;
        const bool gcc = m.starts_with("candidate") && rest.substr(digits).starts_with(':');
        const bool clang = m.starts_with("candidate ") && !gcc && !m.starts_with("candidate expects") &&
                           (m.find("not viable") != std::string_view::npos || m.find("ignored") != std::string_view::npos || m.find(": ") != std::string_view::npos);
        if (gcc || clang) {
            OverloadCandidate c;
            c.path = n.path, c.line = n.line, c.col = n.col;
            if (gcc) {
                c.signature = short_type_names(unquote(rest.substr(digits + 1)));
            } else {
                const size_t colon = m.find(": ");
                c.why = short_type_names(colon == std::string_view::npos ? m : m.substr(colon + 2));
                if (line_at && !n.path.empty() && n.line) c.signature = std::string(trim(line_at(n.path, n.line)));
                if (c.signature.ends_with('{') || c.signature.ends_with(';')) c.signature = std::string(trim(std::string_view(c.signature).substr(0, c.signature.size() - 1)));
                if (c.signature.empty()) c.signature = std::string(m.substr(0, colon == std::string_view::npos ? m.size() : colon));
            }
            out.push_back(std::move(c));
            open = true;
            continue;
        }
        if (!open || m.starts_with("there are ") || m.starts_with("there is ")) continue;
        if (m.ends_with(':')) m.remove_suffix(1);
        std::string& why = out.back().why;
        why += (why.empty() ? "" : "; ") + short_type_names(m);
    }
    return out;
}

bool parse_fixit(std::string_view line, BuildFix* out) {
    if (!line.starts_with("fix-it:\"")) return false;
    size_t at = 8;
    BuildFix f;
    if (!c_string(line, &at, &f.path)) return false;
    if (line.substr(at, 2) != ":{") return false;
    at += 2;
    size_t used = 0;
    auto num = [&](u32* v, char after) {
        *v = static_cast<u32>(number(line.substr(at), &used));
        if (!used || at + used >= line.size() || line[at + used] != after) return false;
        at += used + 1;
        return true;
    };
    if (!num(&f.l0, ':') || !num(&f.c0, '-') || !num(&f.l1, ':') || !num(&f.c1, '}')) return false;
    if (line.substr(at, 2) != ":\"") return false;
    at += 2;
    if (!c_string(line, &at, &f.text)) return false;
    *out = std::move(f);
    return true;
}

// ---------------------------------------------------------------- commands

std::vector<std::string> db_entry_words(const json::Value& entry) {
    if (!entry["arguments"].is_array()) return command_words(entry["command"].str(), windows_folder(windows_path(entry["directory"].str())));
    std::vector<std::string> words;
    for (const json::Value a : entry["arguments"]) words.emplace_back(a.str());
    return words;
}

u32 dependency_option(const std::vector<std::string>& words, size_t i) {
    const std::string& w = words[i];
    static constexpr std::string_view kTwo[] = {"-MF", "-MT", "-MQ", "-MJ"}, kOne[] = {"-MD", "-MMD", "-MP", "-MG", "-M", "-MM"};
    if (std::ranges::contains(kTwo, w)) return 2;
    return std::ranges::contains(kOne, w) || std::ranges::any_of(kTwo, [&](std::string_view o) { return w.starts_with(o); }) || w.starts_with("-Wp,-M");
}

u32 output_option(const std::vector<std::string>& words, size_t i) {
    if (const u32 n = dependency_option(words, i)) return n;
    const std::string& w = words[i];
    if (w == "-o") return 2;
    return w == "-c" || w == "-S" || w == "-E" || w.starts_with("-o") || w.starts_with("--output=") || w.starts_with("-fdiagnostics-color") || w.starts_with("-fcolor-diagnostics");
}

std::vector<std::string> without_outputs(const std::vector<std::string>& words) {
    std::vector<std::string> out;
    out.reserve(words.size());
    for (size_t i = 0; i < words.size(); ++i) {
        if (const u32 n = output_option(words, i)) i += n - 1;
        else out.push_back(words[i]);
    }
    return out;
}

std::vector<std::string> compile_only_command(std::vector<std::string> words, const std::vector<std::string>& extra) {
    std::vector<std::string> out;
    for (size_t i = 0; i < words.size(); ++i) {
        const u32 n = words[i] == "-c" ? 0 : output_option(words, i);  // (-c stays where it is)
        if (n) i += n - 1;
        else out.push_back(words[i]);
    }
    if (out.empty()) return out;
    if (!std::ranges::contains(out, std::string_view("-c"))) out.insert(out.begin() + 1, "-c");
    return with_flags(with_flags(std::move(out), extra), {"-o", "/dev/null"});
}

std::vector<std::string> with_flags(std::vector<std::string> words, const std::vector<std::string>& flags) {
    words.insert(std::ranges::find(words, std::string_view("--")), flags.begin(), flags.end());
    return words;
}

std::vector<std::string> header_command(std::vector<std::string> words, const std::string& source, const std::string& header) {
    const auto ext = [](const std::string& p) { return p.substr(std::min(p.size(), p.find_last_of('.') + 1)); };
    const std::string se = ext(source);
    const bool c = se == "c" || se == "m";
    std::vector<std::string> out;
    bool placed = false;
    const std::string leaf = source.substr(source.find_last_of('/') + 1);
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (const u32 n = output_option(words, i)) {
            i += n - 1;
            continue;
        }
        if (!placed && (w == source || (w.ends_with("/" + leaf) || w == leaf))) {
            out.push_back("-x");
            out.push_back(c ? "c-header" : se == "mm" ? "objective-c++-header" : "c++-header");
            out.push_back(header);
            placed = true;
            continue;
        }
        out.push_back(w);
    }
    if (!placed) {
        out.push_back("-x");
        out.push_back(c ? "c-header" : "c++-header");
        out.push_back(header);
    }
    return out;
}

std::vector<std::string> include_dirs(const std::vector<std::string>& words, const std::string& dir) {
    std::vector<std::string> quote, normal, system, after;
    auto whole = [&](const std::string& d) { return d.starts_with('/') || dir.empty() ? d : dir + "/" + d; };
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        auto take = [&](std::string_view flag, std::vector<std::string>* into) {
            if (!std::string_view(w).starts_with(flag)) return false;
            if (w.size() > flag.size()) into->push_back(whole(w.substr(flag.size())));
            else if (i + 1 < words.size()) into->push_back(whole(words[++i]));
            return true;
        };
        if (take("-iquote", &quote) || take("-isystem", &system) || take("-idirafter", &after) || take("-I", &normal)) continue;
    }
    std::vector<std::string> out = std::move(quote);
    out.insert(out.end(), normal.begin(), normal.end());
    out.insert(out.end(), system.begin(), system.end());
    out.insert(out.end(), after.begin(), after.end());
    return out;
}

std::string command_line(const std::vector<std::string>& words) { return sh_join(words, "=+,@%"); }

// ---------------------------------------------------------------- includes

void blank_block_comments(std::string* line, bool* inside, bool vhdl) {
    std::string& l = *line;
    char quote = 0;  // (in a string)
    for (size_t i = 0; i < l.size(); ++i) {
        const char c = l[i], next = i + 1 < l.size() ? l[i + 1] : '\0';
        if (*inside) {
            const bool end = c == '*' && next == '/';
            l[i] = ' ';
            if (end) l[++i] = ' ', *inside = false;
        } else if (quote) {
            if (c == '\\' && !vhdl) ++i;
            else if (c == quote) quote = 0;
        } else if (c == '"') {
            quote = c;
        } else if (c == '\'') {  // (a character, '"' or '\"'; not a number's: 8'hff, 1'000)
            const size_t end = i + (next == '\\' && !vhdl ? 3 : 2);
            if (end < l.size() && l[end] == '\'') i = end;
        } else if (c == next && c == (vhdl ? '-' : '/')) {
            return;
        } else if (c == '/' && next == '*') {
            l[i] = l[i + 1] = ' ', ++i, *inside = true;
        }
    }
}

std::vector<IncludeLine> include_lines(std::string_view text) {
    std::vector<IncludeLine> out;
    u32 line = 0;
    bool in_comment = false;
    for (size_t at = 0; at <= text.size(); ++line) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        std::string plain;  // (only where there may be a comment)
        if (in_comment || l.find("/*") != std::string_view::npos) {
            plain = l;
            blank_block_comments(&plain, &in_comment);
            l = plain;
        }
        l = trim(l);
        if (!l.starts_with('#')) continue;
        l = trim(l.substr(1));
        if (!l.starts_with("include") && !l.starts_with("import")) continue;
        l = trim(l.substr(l.starts_with("include_next") ? 12 : l.starts_with("include") ? 7 : 6));
        if (l.empty()) continue;
        const char open = l[0], close = open == '<' ? '>' : open == '"' ? '"' : 0;
        if (!close) continue;
        const size_t end = l.find(close, 1);
        if (end == std::string_view::npos) continue;
        out.push_back({std::string(l.substr(1, end - 1)), open == '<', line});
        if (nl >= text.size()) break;
    }
    return out;
}

// ---------------------------------------------------------------- macros

std::map<std::string, MacroDef> read_defines(std::string_view text) {
    std::map<std::string, MacroDef> out;
    std::string joined;  // (a definition continued over lines: one)
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (l.ends_with('\\')) {
            joined.append(l.substr(0, l.size() - 1)).push_back(' ');
            continue;
        }
        joined.append(l);
        std::string_view d = trim(joined);
        if (d.starts_with('#')) {
            d = trim(d.substr(1));
            if (d.starts_with("define ") || d.starts_with("define\t")) {
                d = trim(d.substr(7));
                MacroDef m;
                size_t i = 0;
                while (i < d.size() && ident_char(d[i])) ++i;
                m.name = std::string(d.substr(0, i));
                if (i < d.size() && d[i] == '(') {
                    m.function = true;
                    const size_t close = d.find(')', i);
                    if (close != std::string_view::npos) {
                        for (std::string_view p : template_args(d.substr(i + 1, close - i - 1))) {
                            if (p.empty()) continue;
                            if (p.ends_with("...")) {
                                m.variadic = true;
                                p = trim(p.substr(0, p.size() - 3));
                                if (p.empty()) continue;  // (__VA_ARGS__ its name)
                            }
                            m.params.emplace_back(p);
                        }
                        i = close + 1;
                    }
                }
                m.body = std::string(trim(d.substr(std::min(i, d.size()))));
                if (!m.name.empty()) out[m.name] = std::move(m);
            }
        }
        joined.clear();
    }
    return out;
}

bool macro_call_at(std::string_view text, size_t at, std::string* name, size_t* begin, size_t* end) {
    if (at > text.size()) return false;
    size_t b = at, e = at;
    while (b > 0 && ident_char(text[b - 1])) --b;
    while (e < text.size() && ident_char(text[e])) ++e;
    if (b == e || std::isdigit(static_cast<unsigned char>(text[b]))) return false;
    *name = std::string(text.substr(b, e - b));
    *begin = b;
    *end = e;
    size_t k = e;
    while (k < text.size() && (text[k] == ' ' || text[k] == '\t')) ++k;
    if (k < text.size() && text[k] == '(') {
        int depth = 0;
        char quote = 0;
        for (size_t i = k; i < text.size(); ++i) {
            const char c = text[i];
            if (quote) {
                if (c == '\\') ++i;
                else if (c == quote) quote = 0;
                continue;
            }
            if (c == '"' || (c == '\'' && !digit_separator(text, i))) quote = c;
            else if (c == '(') ++depth;
            else if (c == ')' && --depth == 0) {
                *end = i + 1;
                break;
            }
        }
    }
    return true;
}

namespace {

// A function-like macro's arguments, from the '(' at `open`: their text,
// and where they end (after the ')'). False: none closes.
bool call_args(std::string_view text, size_t open, std::vector<std::string>* args, size_t* end) {
    int depth = 0;
    char quote = 0;
    size_t from = open + 1;
    for (size_t i = open; i < text.size(); ++i) {
        const char c = text[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || (c == '\'' && !digit_separator(text, i))) quote = c;
        else if (c == '(' || c == '[' || c == '{') ++depth;
        else if ((c == ')' || c == ']' || c == '}') && --depth == 0) {
            args->emplace_back(trim(text.substr(from, i - from)));
            *end = i + 1;
            return true;
        } else if (c == ',' && depth == 1) {
            args->emplace_back(trim(text.substr(from, i - from)));
            from = i + 1;
        }
    }
    return false;
}

std::string stringified(std::string_view arg) {
    std::string out = "\"";
    for (const char c : arg) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// A function-like macro's body with its arguments put in.
std::string substituted(const MacroDef& m, const std::vector<std::string>& args) {
    auto arg_of = [&](std::string_view word, bool* is) -> std::string {
        *is = true;
        for (size_t p = 0; p < m.params.size(); ++p)
            if (word == m.params[p]) return p < args.size() ? args[p] : std::string();
        if (m.variadic && word == "__VA_ARGS__") {
            std::string rest;
            for (size_t p = m.params.size(); p < args.size(); ++p) rest += (p > m.params.size() ? ", " : "") + args[p];
            return rest;
        }
        *is = false;
        return {};
    };
    const std::string_view b = m.body;
    std::string out;
    size_t i = 0;
    while (i < b.size()) {
        const char c = b[i];
        if (c == '#' && i + 1 < b.size() && b[i + 1] == '#') {  // a paste: no space on either side
            while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
            i += 2;
            while (i < b.size() && (b[i] == ' ' || b[i] == '\t')) ++i;
            continue;
        }
        if (c == '#') {  // # param: its argument as a string
            size_t k = i + 1;
            while (k < b.size() && (b[k] == ' ' || b[k] == '\t')) ++k;
            size_t e = k;
            while (e < b.size() && ident_char(b[e])) ++e;
            bool is = false;
            const std::string a = arg_of(b.substr(k, e - k), &is);
            if (is) {
                out += stringified(a);
                i = e;
                continue;
            }
        }
        if (c == '"' || (c == '\'' && !digit_separator(b, i))) {
            size_t e = i + 1;
            while (e < b.size() && b[e] != c) e += b[e] == '\\' ? 2 : 1;
            out.append(b.substr(i, std::min(e + 1, b.size()) - i));
            i = e + 1;
            continue;
        }
        if (ident_char(c) && !(i > 0 && ident_char(b[i - 1]))) {
            size_t e = i;
            while (e < b.size() && ident_char(b[e])) ++e;
            bool is = false;
            const std::string a = arg_of(b.substr(i, e - i), &is);
            out += is ? a : std::string(b.substr(i, e - i));
            i = e;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

}  // namespace

std::string expand_once(std::string_view text, const std::map<std::string, MacroDef>& defs, bool* changed) {
    *changed = false;
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (c == '"' || c == '\'') {
            size_t e = i + 1;
            while (e < text.size() && text[e] != c) e += text[e] == '\\' ? 2 : 1;
            out.append(text.substr(i, std::min(e + 1, text.size()) - i));
            i = e + 1;
            continue;
        }
        if (!ident_char(c) || std::isdigit(static_cast<unsigned char>(c))) {
            if (std::isdigit(static_cast<unsigned char>(c)))  // (a number's letters are not a name: 10UL)
                while (i < text.size() && (ident_char(text[i]) || text[i] == '.' || (text[i] == '\'' && digit_separator(text, i)))) out += text[i++];
            else
                out += text[i++];
            continue;
        }
        size_t e = i;
        while (e < text.size() && ident_char(text[e])) ++e;
        const std::string word(text.substr(i, e - i));
        const auto it = defs.find(word);
        if (it == defs.end()) {
            out += word;
            i = e;
            continue;
        }
        const MacroDef& m = it->second;
        if (!m.function) {
            out += m.body;
            *changed = true;
            i = e;
            continue;
        }
        size_t k = e;
        while (k < text.size() && (text[k] == ' ' || text[k] == '\t' || text[k] == '\n')) ++k;
        std::vector<std::string> args;
        size_t end = 0;
        if (k >= text.size() || text[k] != '(' || !call_args(text, k, &args, &end)) {  // (a function-like name not called: itself)
            out += word;
            i = e;
            continue;
        }
        if (args.size() == 1 && args[0].empty() && m.params.empty()) args.clear();
        out += substituted(m, args);
        *changed = true;
        i = end;
    }
    return out;
}

// ---------------------------------------------------------------- layouts

u64 RecordLayout::padding() const {
    u64 n = 0;
    for (const LayoutRow& r : rows)
        if (r.padding && r.depth == 0) n += r.size;
    return n;
}

namespace {

// The sizes of the scalar types, as the dump names them; `pointer` and
// `long_size` the target's (from its own records: none there, 8).
u64 scalar_size(std::string t, u64 pointer, u64 long_size) {
    for (const char* q : {"const ", "volatile ", "struct ", "enum ", "union ", "class "})
        while (t.starts_with(q)) t.erase(0, std::strlen(q));
    for (const char* q : {" const", " volatile"})
        if (t.ends_with(q)) t.resize(t.size() - std::strlen(q));
    if (t.starts_with("std::")) t.erase(0, 5);
    if (t.find('*') != std::string::npos || t.find('&') != std::string::npos) return pointer;
    static const std::pair<const char*, u64> kFixed[] = {
        {"char", 1}, {"signed char", 1}, {"unsigned char", 1}, {"bool", 1}, {"_Bool", 1}, {"char8_t", 1}, {"int8_t", 1}, {"uint8_t", 1}, {"std::byte", 1}, {"byte", 1},
        {"short", 2}, {"unsigned short", 2}, {"short int", 2}, {"char16_t", 2}, {"int16_t", 2}, {"uint16_t", 2}, {"_Float16", 2}, {"__fp16", 2},
        {"int", 4}, {"unsigned int", 4}, {"unsigned", 4}, {"float", 4}, {"char32_t", 4}, {"int32_t", 4}, {"uint32_t", 4}, {"wchar_t", 4},
        {"long long", 8}, {"unsigned long long", 8}, {"double", 8}, {"int64_t", 8}, {"uint64_t", 8}, {"__int128", 16}, {"unsigned __int128", 16},
    };
    for (const auto& [n, s] : kFixed)
        if (t == n) return s;
    if (t == "long" || t == "unsigned long" || t == "long int" || t == "unsigned long int") return long_size;
    if (t == "size_t" || t == "ssize_t" || t == "ptrdiff_t" || t == "intptr_t" || t == "uintptr_t" || t == "nullptr_t") return pointer;
    return 0;
}

}  // namespace

namespace {

// The name a record's head gives ("template <class T> struct alignas(8) Vec
// final : Base"): that of the first struct, class or union that is followed
// by what may come after a record's name, and not by what follows a
// template's parameter or a function's type; "" none.
std::string record_name(std::string head) {
    for (size_t i = 0; (i = head.find('/', i)) != std::string::npos; ++i) {  // (its comments left out)
        const bool line = head.compare(i, 2, "//") == 0;
        if (!line && head.compare(i, 2, "/*") != 0) continue;
        const size_t end = line ? head.find('\n', i) : head.find("*/", i + 2);
        head.replace(i, end == std::string::npos ? std::string::npos : end + (line ? 0 : 2) - i, " ");
    }
    const auto word_at = [&](size_t i) {
        size_t e = i;
        while (e < head.size() && ident_char(head[e])) ++e;
        return std::string_view(head).substr(i, e - i);
    };
    const auto blanks = [&](size_t i) {
        while (i < head.size() && std::isspace(static_cast<unsigned char>(head[i]))) ++i;
        return i;
    };
    for (size_t i = 0; i < head.size();) {
        const std::string_view key = word_at(i);
        i += std::max<size_t>(key.size(), 1);
        if (key != "struct" && key != "class" && key != "union") continue;
        std::string_view name;
        for (size_t n = blanks(i); n < head.size();) {
            const std::string_view word = word_at(n);
            if (std::string_view(head).substr(n).starts_with("[[")) {  // (attributes)
                n = blanks(std::min(head.find("]]", n), head.size() - 2) + 2);
            } else if (word == "alignas" || word == "__attribute__" || word == "__declspec") {
                n = blanks(n + word.size());
                int open = 0;
                do {
                    open += head[n] == '(' ? 1 : head[n] == ')' ? -1 : 0;
                } while (++n < head.size() && open > 0);
                n = blanks(n);
            } else if (std::string_view(head).substr(n).starts_with("::")) {  // (a nested one, defined outside: its own name comes last)
                n = blanks(n + 2);
            } else if (!word.empty()) {
                if (word != "final" || name.empty()) name = word;  // (a word before the name: an export macro)
                n = blanks(n + word.size());
            } else {
                if (head[n] != ':' && head[n] != '<') name = {};  // (its bases, a specialization's arguments; else no record's)
                break;
            }
        }
        if (!name.empty()) return std::string(name);
    }
    return {};
}

}  // namespace

std::string enclosing_record(std::string_view text, size_t at) {
    int depth = 0;
    for (size_t i = std::min(at, text.size()); i-- > 0;) {
        if (text[i] == '}') {
            ++depth;
        } else if (text[i] == '{' && depth > 0) {
            --depth;
        } else if (text[i] == '{') {
            // (What heads this brace: back to the statement before it.)
            size_t s = i == 0 ? std::string_view::npos : text.find_last_of(";{}", i - 1);
            s = s == std::string_view::npos ? 0 : s + 1;
            if (std::string name = record_name(std::string(text.substr(s, i - s))); !name.empty()) return name;
        }
    }
    return {};
}

namespace {

// How many pointers (or references) a type that says so in brackets is: 1
// for char (*)[4] and void (*)(int), 3 for void (*[3])(int); 0 for any
// other. What a template's arguments say is not the type's own.
u64 pointers_of(std::string_view type) {
    int angle = 0;
    for (size_t i = 0; i + 1 < type.size(); ++i) {
        if (type[i] == '<') ++angle;
        else if (type[i] == '>') --angle;
        if (angle > 0 || type[i] != '(' || (type[i + 1] != '*' && type[i + 1] != '&')) continue;
        for (++i; i < type.size() && (type[i] == '*' || type[i] == '&' || type[i] == ' ' || ident_char(type[i])); ++i) {}  // (*const)
        if (i + 1 < type.size() && type[i] == '(') {  // (a pointer to an array of pointers to ...: what is innermost is the type)
            --i;
            continue;
        }
        u64 n = 1;
        for (; i < type.size() && type[i] == '['; i = std::min(type.find(']', i), type.size() - 1) + 1) n *= number(type.substr(i + 1));
        return n;
    }
    return 0;
}

}  // namespace

std::vector<RecordLayout> read_record_layouts(std::string_view dump) {
    std::vector<RecordLayout> out;
    RecordLayout* cur = nullptr;
    bool in_sizes = false;
    for (size_t at = 0; at < dump.size();) {
        size_t nl = dump.find('\n', at);
        if (nl == std::string_view::npos) nl = dump.size();
        const std::string_view l = dump.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with("*** Dumping AST Record Layout")) {
            out.emplace_back();
            cur = &out.back();
            in_sizes = false;
            continue;
        }
        if (l.starts_with("*** ")) {
            cur = nullptr;
            continue;
        }
        const size_t bar = l.find(" | ");
        if (!cur || bar == std::string_view::npos) {
            if (cur && !l.empty() && l.find('|') == std::string_view::npos) cur = nullptr;
            continue;
        }
        const std::string_view where = trim(l.substr(0, bar));
        std::string_view what = l.substr(bar + 3);
        if (what.starts_with('[') || in_sizes) {  // [sizeof=12, dsize=12, align=4, ...]
            in_sizes = !what.ends_with(']');
            for (const char* key : {"sizeof=", "dsize=", "align="}) {
                const size_t k = what.find(key);
                if (k == std::string_view::npos || (k > 0 && what[k - 1] != ' ' && what[k - 1] != '[')) continue;  // (not nvalign's)
                const u64 v = number(what.substr(k + std::strlen(key)));
                if (key[0] == 's') cur->size = v;
                else if (key[0] == 'd') cur->dsize = v;
                else if (!cur->align) cur->align = v;
            }
            continue;
        }
        size_t spaces = 0;
        while (spaces < what.size() && what[spaces] == ' ') ++spaces;
        what = trim(what);
        if (cur->name.empty() && spaces == 0) {  // its heading: "struct S", "class ns::T<int>"
            if (what.ends_with(" (empty)")) what.remove_suffix(8);
            const size_t sp = what.find(' ');
            cur->kind = std::string(what.substr(0, sp));
            cur->name = sp == std::string_view::npos ? std::string(what) : std::string(what.substr(sp + 1));
            continue;
        }
        LayoutRow r;
        r.depth = static_cast<u32>(spaces / 2);
        if (r.depth > 0) --r.depth;
        size_t used = 0;
        r.offset = number(where, &used);
        if (used < where.size() && where[used] == ':') {  // a bit-field: "20:0-2"
            size_t u2 = 0;
            r.bit_from = static_cast<i32>(number(where.substr(used + 1), &u2));
            const size_t dash = where.find('-', used);
            r.bit_to = dash == std::string_view::npos ? r.bit_from : static_cast<i32>(number(where.substr(dash + 1)));
        }
        if (what.starts_with('(') && what.ends_with(')')) {  // "(S vtable pointer)"
            r.base = true;
            r.type = std::string(what.substr(1, what.size() - 2));
        } else if (what.ends_with("(base)") || what.ends_with("(primary base)") || what.ends_with("(virtual base)") || what.find(" (base)") != std::string_view::npos ||
                   what.find("(primary base)") != std::string_view::npos || what.find("(virtual base)") != std::string_view::npos) {
            r.base = true;
            r.type = std::string(what.substr(0, what.find(" (")));
            if (what.ends_with("(empty)")) r.type += " (empty)";
        } else {
            const size_t sp = what.find_last_of(' ');
            if (sp == std::string_view::npos) r.type = std::string(what);
            else r.type = std::string(trim(what.substr(0, sp))), r.name = std::string(what.substr(sp + 1));
        }
        cur->rows.push_back(std::move(r));
    }
    // Each field's size: a record's from its own dump, a scalar's by its
    // type, a pointer the target's (8, unless a record of the dump says
    // otherwise); an array's, its element's times its count. Then the holes,
    // at each record's own level.
    std::map<std::string, u64> sizes, data_sizes;  // (a base takes its data size: a field may go in its tail)
    for (const RecordLayout& r : out) {
        sizes[r.name] = r.size;
        sizes[r.kind + " " + r.name] = r.size;
        data_sizes[r.name] = r.dsize ? r.dsize : r.size;
    }
    u64 pointer = 8, long_size = 8;
    for (const RecordLayout& r : out)  // (a record of one pointer: the target's pointer size)
        if (r.rows.size() == 1 && r.rows[0].type.ends_with("*")) pointer = r.size;
    if (pointer == 4) long_size = 4;
    std::function<u64(const std::string&)> size_of = [&](const std::string& type) -> u64 {
        for (const char* wrap : {"typeof(", "__typeof__(", "const typeof(", "const __typeof__("})  // (a probe's type as written: typeof(const double))
            if (type.starts_with(wrap) && type.ends_with(")")) return size_of(std::string(trim(std::string_view(type).substr(std::strlen(wrap), type.size() - std::strlen(wrap) - 1))));
        if (const u64 n = pointers_of(type)) return n * pointer;
        if (type.ends_with(']')) {
            const size_t open = type.rfind('[');
            const u64 n = number(std::string_view(type).substr(open + 1));
            return n * size_of(std::string(trim(std::string_view(type).substr(0, open))));
        }
        if (const auto it = sizes.find(type); it != sizes.end()) return it->second;
        if (type.find("vtable pointer") != std::string::npos || type.find("vbtable pointer") != std::string::npos || type.find("vftable pointer") != std::string::npos) return pointer;
        return scalar_size(type, pointer, long_size);
    };
    for (RecordLayout& rec : out) {
        std::vector<LayoutRow> rows;
        u64 at = 0;
        bool known = true;
        for (size_t i = 0; i < rec.rows.size(); ++i) {
            LayoutRow r = rec.rows[i];
            const bool empty_base = r.base && rec.rows[i].type.ends_with("(empty)");
            if (r.bit_from >= 0 || empty_base) {
                r.size = 0;
            } else if (r.base && r.type.find(" pointer") == std::string::npos) {
                std::string t = r.type;
                const size_t sp = t.find(' ');
                if (sp != std::string::npos && (t.starts_with("struct ") || t.starts_with("class ") || t.starts_with("union "))) t = t.substr(sp + 1);
                const auto it = data_sizes.find(t);
                r.size = it == data_sizes.end() ? 0 : it->second;
            } else {
                r.size = size_of(r.type);
            }
            if (r.depth == 0) {
                if (known && r.offset > at) {
                    LayoutRow hole;
                    hole.padding = true;
                    hole.offset = at;
                    hole.size = r.offset - at;
                    rows.push_back(hole);
                }
                const u64 end = r.bit_from >= 0 ? r.offset + static_cast<u64>(r.bit_to) / 8 + 1 : r.offset + r.size;
                if (r.bit_from < 0 && !r.size && !r.base) {
                    // (A size not known: the holes after it cannot be told from it.)
                    known = false;
                    // (Its end taken as where the next of its level starts.)
                    u64 next = rec.size;
                    for (size_t k = i + 1; k < rec.rows.size(); ++k)
                        if (rec.rows[k].depth == 0) {
                            next = rec.rows[k].offset;
                            break;
                        }
                    at = std::max(at, next);
                } else {
                    known = true;
                    at = std::max(at, end);
                }
            }
            rows.push_back(std::move(r));
        }
        if (known && rec.size > at) {
            LayoutRow hole;
            hole.padding = true;
            hole.offset = at;
            hole.size = rec.size - at;
            rows.push_back(hole);
        }
        rec.rows = std::move(rows);
    }
    return out;
}

// ---------------------------------------------------------------- CMake

std::vector<CacheEntry> read_cmake_cache(std::string_view text) {
    std::vector<CacheEntry> out;
    std::string help;
    std::map<std::string, bool> advanced;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (l.starts_with("//")) {
            help += (help.empty() ? "" : " ") + std::string(trim(l.substr(2)));
            continue;
        }
        if (l.empty() || l.starts_with('#')) {
            help.clear();
            continue;
        }
        std::string_view key = l;
        std::string name;
        if (key.starts_with('"')) {
            const size_t q = key.find('"', 1);
            if (q == std::string_view::npos) continue;
            name = std::string(key.substr(1, q - 1));
            key = key.substr(q + 1);
        } else {
            const size_t c = key.find(':');
            if (c == std::string_view::npos) continue;
            name = std::string(key.substr(0, c));
            key = key.substr(c);
        }
        if (!key.starts_with(':')) continue;
        const size_t eq = key.find('=');
        if (eq == std::string_view::npos) continue;
        CacheEntry e;
        e.name = std::move(name);
        e.type = std::string(key.substr(1, eq - 1));
        e.value = std::string(key.substr(eq + 1));
        e.help = std::move(help);
        help.clear();
        if (e.name.ends_with("-ADVANCED") && e.type == "INTERNAL") {
            advanced[e.name.substr(0, e.name.size() - 9)] = e.value == "1";
            continue;
        }
        e.internal = e.type == "INTERNAL" || e.type == "STATIC";
        out.push_back(std::move(e));
    }
    for (CacheEntry& e : out)
        if (const auto it = advanced.find(e.name); it != advanced.end()) e.advanced = it->second;
    return out;
}

bool cmake_cache_set(std::string* text, std::string_view name, std::string_view value) {
    for (size_t at = 0; at < text->size();) {
        size_t nl = text->find('\n', at);
        if (nl == std::string::npos) nl = text->size();
        const std::string_view l = std::string_view(*text).substr(at, nl - at);
        if (l.starts_with(name) && l.size() > name.size() && l[name.size()] == ':') {
            const size_t eq = l.find('=');
            if (eq == std::string_view::npos) return false;
            size_t end = nl;
            if (end > at && (*text)[end - 1] == '\r') --end;
            text->replace(at + eq + 1, end - at - eq - 1, value);
            return true;
        }
        at = nl + 1;
    }
    return false;
}

namespace {

bool cmake_false(std::string_view v) {
    const std::string l = str_lower(trim(v));
    return l.empty() || l == "0" || l == "false" || l == "off" || l == "n" || l == "no" || l == "ignore" || l == "notfound" || l.ends_with("-notfound");
}

// The '>' that ends the $< at `open` (others inside it nested).
size_t genex_end(std::string_view s, size_t open) {
    int depth = 0;
    for (size_t i = open; i < s.size(); ++i) {
        if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '<') {
            ++depth;
            ++i;
        } else if (s[i] == '>' && --depth == 0) {
            return i;
        }
    }
    return std::string_view::npos;
}

std::vector<std::string_view> genex_split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '<') ++depth, ++i;
        else if (s[i] == '>' && depth) --depth;
        else if (s[i] == sep && !depth) out.push_back(s.substr(from, i - from)), from = i + 1;
    }
    out.push_back(s.substr(from));
    return out;
}

std::string genex_one(std::string_view inner, const GenexContext& c, bool* complete) {
    const size_t colon = genex_split(inner, ':')[0].size();
    const std::string name = eval_genex(inner.substr(0, colon), c, complete);
    const bool has_args = colon < inner.size();
    const std::string_view arg_text = has_args ? inner.substr(colon + 1) : std::string_view();
    auto args = [&](bool split = true) {
        std::vector<std::string> out;
        if (!split) {
            out.push_back(eval_genex(arg_text, c, complete));
            return out;
        }
        for (std::string_view a : genex_split(arg_text, ',')) out.push_back(eval_genex(a, c, complete));
        return out;
    };
    auto unknown = [&] {
        *complete = false;
        return "$<" + std::string(inner) + ">";
    };
    if (name == "0") return {};
    if (name == "1") return args(false)[0];
    if (name == "COMMA") return ",";
    if (name == "SEMICOLON") return ";";
    if (name == "ANGLE-R") return ">";
    if (name == "CONFIG") {
        if (c.config.empty()) return unknown();
        if (!has_args) return c.config;
        for (const std::string& a : args())
            if (str_lower(a) == str_lower(c.config)) return "1";
        return "0";
    }
    if (name == "PLATFORM_ID") {
        if (c.platform.empty()) return unknown();
        if (!has_args) return c.platform;
        for (const std::string& a : args())
            if (a == c.platform) return "1";
        return "0";
    }
    if (name == "COMPILE_LANGUAGE" && has_args) {
        if (c.language.empty()) return unknown();
        for (const std::string& a : args())
            if (a == c.language) return "1";
        return "0";
    }
    if (name == "BOOL") return cmake_false(args(false)[0]) ? "0" : "1";
    if (name == "NOT") {
        const std::string a = args(false)[0];
        return a == "0" ? "1" : a == "1" ? "0" : unknown();
    }
    if (name == "AND" || name == "OR") {
        const bool all = name == "AND";
        bool v = all;
        for (const std::string& a : args()) {
            if (a != "0" && a != "1") return unknown();
            v = all ? v && a == "1" : v || a == "1";
        }
        return v ? "1" : "0";
    }
    if (name == "IF") {
        const std::vector<std::string> a = args();
        if (a.size() != 3 || (a[0] != "0" && a[0] != "1")) return unknown();
        return a[0] == "1" ? a[1] : a[2];
    }
    if (name == "STREQUAL") {
        const std::vector<std::string> a = args();
        return a.size() == 2 && a[0] == a[1] ? "1" : a.size() == 2 ? "0" : unknown();
    }
    if (name == "EQUAL") {
        const std::vector<std::string> a = args();
        if (a.size() != 2) return unknown();
        return std::strtoll(a[0].c_str(), nullptr, 0) == std::strtoll(a[1].c_str(), nullptr, 0) ? "1" : "0";
    }
    if (name == "LOWER_CASE") return str_lower(args(false)[0]);
    if (name == "UPPER_CASE") {
        std::string a = args(false)[0];
        for (char& ch : a) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return a;
    }
    if (name == "TARGET_PROPERTY" && c.property) {
        const std::vector<std::string> a = args();
        if (a.size() == 2)
            if (std::optional<std::string> v = c.property(a[0], a[1])) return *v;
        return unknown();
    }
    return unknown();
}

}  // namespace

std::string eval_genex(std::string_view expr, const GenexContext& c, bool* complete) {
    std::string out;
    for (size_t i = 0; i < expr.size();) {
        if (expr[i] == '$' && i + 1 < expr.size() && expr[i + 1] == '<') {
            const size_t e = genex_end(expr, i);
            if (e == std::string_view::npos) {
                *complete = false;
                out.append(expr.substr(i));
                break;
            }
            out += genex_one(expr.substr(i + 2, e - i - 2), c, complete);
            i = e + 1;
            continue;
        }
        out += expr[i++];
    }
    return out;
}

std::string cmake_variable_at(std::string_view line, size_t at) {
    at = std::min(at, line.size());
    // Inside ${...}: its name.
    const size_t open = line.rfind("${", at);
    if (open != std::string_view::npos) {
        const size_t close = line.find('}', open);
        if (close != std::string_view::npos && close + 1 >= at && line.substr(open + 2, close - open - 2).find("${") == std::string_view::npos && at >= open)
            return std::string(line.substr(open + 2, close - open - 2));
    }
    size_t b = at, e = at;
    while (b > 0 && (ident_char(line[b - 1]) || line[b - 1] == '-' || line[b - 1] == '.')) --b;
    while (e < line.size() && (ident_char(line[e]) || line[e] == '-' || line[e] == '.')) ++e;
    return std::string(line.substr(b, e - b));
}

namespace {

// Each call of a CMakeLists.txt: its command (lower case), where its '('
// and ')' are, its words.
struct CmakeCall {
    std::string command;
    size_t open = 0, close = 0;
    bool closed = false;  // (no ')': close is the text's end)
    std::vector<std::pair<size_t, std::string>> words;  // where each starts, and it
};

// Where a bracket argument ([[ ]], [=[ ]=]; a comment's after its #) that
// starts at `at` ends, past its last ], and where its text does; npos if none starts there.
size_t cmake_bracket_end(std::string_view s, size_t at, size_t* text, size_t* text_end) {
    if (at >= s.size() || s[at] != '[') return std::string_view::npos;
    size_t k = at + 1;
    while (k < s.size() && s[k] == '=') ++k;
    if (k >= s.size() || s[k] != '[') return std::string_view::npos;
    const std::string close = "]" + std::string(k - at - 1, '=') + "]";
    const size_t end = s.find(close, k + 1);
    *text = k + 1;
    *text_end = std::min(end, s.size());
    return end == std::string_view::npos ? s.size() : end + close.size();
}

// Past the comment whose # is at `at`: a bracket one's end, or its line's.
size_t cmake_comment_end(std::string_view s, size_t at) {
    size_t a = 0, b = 0;
    if (const size_t end = cmake_bracket_end(s, at + 1, &a, &b); end != std::string_view::npos) return end;
    return std::min(s.find('\n', at), s.size());
}

std::vector<CmakeCall> cmake_calls(std::string_view s) {
    std::vector<CmakeCall> calls;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '#') {
            i = cmake_comment_end(s, i);
            continue;
        }
        if (!ident_char(s[i])) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && ident_char(s[e])) ++e;
        size_t k = e;
        while (k < s.size() && (s[k] == ' ' || s[k] == '\t')) ++k;
        if (k >= s.size() || s[k] != '(') {
            i = e;
            continue;
        }
        CmakeCall c;
        c.command = str_lower(s.substr(i, e - i));
        c.open = k;
        int depth = 0;
        size_t j = k;
        std::string word;
        size_t word_at = 0;
        auto flush = [&] {
            if (!word.empty()) c.words.emplace_back(word_at, std::move(word));
            word.clear();
        };
        for (; j < s.size(); ++j) {
            const char ch = s[j];
            if (ch == '#' && word.empty()) {
                j = cmake_comment_end(s, j) - 1;
                continue;
            }
            size_t a = 0, b = 0;
            if (const size_t end = word.empty() ? cmake_bracket_end(s, j, &a, &b) : std::string_view::npos; end != std::string_view::npos) {
                word_at = j;
                word = s.substr(a, b - a);
                flush();
                j = end - 1;
                continue;
            }
            if (ch == '"') {
                if (word.empty()) word_at = j;
                size_t q = j + 1;
                while (q < s.size() && s[q] != '"') q += s[q] == '\\' ? 2 : 1;
                word.append(s.substr(j + 1, std::min(q, s.size()) - j - 1));
                j = q;
                continue;
            }
            if (ch == '(') {
                if (depth++ > 0) word += ch;
                continue;
            }
            if (ch == ')') {
                if (--depth == 0) break;
                word += ch;
                continue;
            }
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
                flush();
                continue;
            }
            if (word.empty()) word_at = j;
            word += ch;
        }
        flush();
        c.closed = j < s.size();
        c.close = std::min(j, s.size());
        i = c.close + 1;
        calls.push_back(std::move(c));
    }
    return calls;
}

bool names_no_sources(const CmakeCall& c) {
    return std::ranges::any_of(c.words, [](const auto& w) { return w.second == "IMPORTED" || w.second == "ALIAS" || w.second == "INTERFACE"; });
}

}  // namespace

std::vector<std::string> cmake_targets(std::string_view text) {
    std::vector<std::string> programs, others;
    std::set<std::string> known = {"CMAKE_PROJECT_NAME", "PROJECT_NAME"};
    int in = 0;  // (functions, macros and loops: their names are their own)
    for (const CmakeCall& c : cmake_calls(text)) {
        if (c.command == "function" || c.command == "macro" || c.command == "foreach" || c.command == "while") ++in;
        else if (c.command == "endfunction" || c.command == "endmacro" || c.command == "endforeach" || c.command == "endwhile") --in;
        if (in > 0) continue;
        std::string name;
        std::vector<std::string>* to = &others;
        if (c.command == "idf_component_register") {  // (ESP-IDF's component: its library, which that names)
            name = "${COMPONENT_LIB}";
        } else if (c.words.empty()) {
            continue;
        } else if (c.command == "set") {
            known.insert(c.words[0].second);
            continue;
        } else if (c.command == "add_executable" || c.command == "add_library") {
            if (names_no_sources(c)) continue;
            name = c.words[0].second;
            if (c.command == "add_executable") to = &programs;
        } else if (c.command == "target_sources") {  // (made elsewhere: Zephyr's app)
            name = c.words[0].second;
        } else {
            continue;
        }
        // (A variable that is not one here would name nothing at the file's end.)
        bool said = !name.empty();
        if (name != "${COMPONENT_LIB}")
            for (size_t at = name.find("${"); at != std::string::npos; at = name.find("${", at + 2)) {
                const size_t end = name.find('}', at);
                said = said && end != std::string::npos && known.contains(name.substr(at + 2, end - at - 2));
            }
        if (said && std::ranges::find(programs, name) == programs.end() && std::ranges::find(others, name) == others.end()) to->push_back(name);
    }
    programs.insert(programs.end(), others.begin(), others.end());
    return programs;
}

std::string cmake_program(std::string_view text, std::string* project) {
    std::map<std::string, std::string> vars;
    // (A word with its variables' values in it; nothing if one is not known here.)
    const auto valued = [&](std::string word) -> std::optional<std::string> {
        for (size_t at = word.find("${"); at != std::string::npos; at = word.find("${", at)) {
            const size_t end = word.find('}', at);
            if (end == std::string::npos) return std::nullopt;
            const auto v = vars.find(word.substr(at + 2, end - at - 2));
            if (v == vars.end()) return std::nullopt;
            word.replace(at, end + 1 - at, v->second);
            at += v->second.size();
        }
        if (word.empty() || word.find("$<") != std::string::npos || word.find("$ENV{") != std::string::npos) return std::nullopt;
        return word;
    };
    std::string program;
    int in = 0;  // (functions, macros and loops: their names are their own)
    for (const CmakeCall& c : cmake_calls(text)) {
        if (c.command == "function" || c.command == "macro" || c.command == "foreach" || c.command == "while") ++in;
        else if (c.command == "endfunction" || c.command == "endmacro" || c.command == "endforeach" || c.command == "endwhile") --in;
        if (in > 0 || c.words.empty()) continue;
        const std::string& first = c.words[0].second;
        if (c.command == "project") {
            if (const auto name = valued(first)) {
                vars["PROJECT_NAME"] = *name;
                if (vars.emplace("CMAKE_PROJECT_NAME", *name).second && project) *project = *name;
            }
        } else if (c.command == "set") {
            const auto value = c.words.size() > 1 ? valued(c.words[1].second) : std::nullopt;
            if (value) vars[first] = *value;
            else vars.erase(first);
        } else if (c.command == "add_executable" && program.empty() && !names_no_sources(c)) {
            program = valued(first).value_or("");
        }
    }
    return program;
}

bool cmake_add_source(std::string* text, std::string_view target, std::string_view rel, std::string* why) {
    const std::string_view s = *text;
    const std::vector<CmakeCall> calls = cmake_calls(s);
    const CmakeCall* pick = nullptr;
    for (const CmakeCall& c : calls)  // (a target_sources of it first, else what makes it)
        if (c.command == "target_sources" && !c.words.empty() && c.words[0].second == target) pick = &c;
    for (const CmakeCall& c : calls) {
        if (pick) break;
        if ((c.command == "add_executable" || c.command == "add_library") && !c.words.empty() && c.words[0].second == target) {
            for (const auto& [_, w] : c.words)
                if (w == "IMPORTED" || w == "ALIAS") {
                    *why = std::string(target) + " is an " + (w == "ALIAS" ? "alias" : "imported target") + ": it has no sources of its own";
                    return false;
                }
            pick = &c;
        }
    }
    if (!pick) {
        *why = "No add_executable, add_library or target_sources for " + std::string(target) + " in this CMakeLists.txt";
        return false;
    }
    if (!pick->closed) {
        *why = "The " + pick->command + " of " + std::string(target) + " in this CMakeLists.txt has no closing parenthesis";
        return false;
    }
    for (const auto& [_, w] : pick->words)
        if (w == rel) {
            *why = std::string(rel) + " is already one of " + std::string(target) + "'s sources";
            return false;
        }
    // On a line of its own, indented as the last word is, where the last
    // word is on a line after the call's first; else after it on its line.
    const size_t last_at = pick->words.size() > 1 ? pick->words.back().first : pick->open;
    const size_t line_start = s.rfind('\n', last_at) == std::string_view::npos ? 0 : s.rfind('\n', last_at) + 1;
    const bool own_lines = pick->words.size() > 1 && s.substr(pick->open, last_at - pick->open).find('\n') != std::string_view::npos;
    const std::string quoted = rel.find(' ') != std::string_view::npos ? "\"" + std::string(rel) + "\"" : std::string(rel);
    if (own_lines) {
        size_t ind = line_start;
        while (ind < s.size() && (s[ind] == ' ' || s[ind] == '\t')) ++ind;
        const std::string indent(s.substr(line_start, ind - line_start));
        size_t end = s.find('\n', last_at);
        if (end == std::string_view::npos || end > pick->close) {  // (the ')' on the last word's line: before it)
            text->insert(pick->close, "\n" + indent + quoted + "\n");
            return true;
        }
        text->insert(end, "\n" + indent + quoted);
        return true;
    }
    text->insert(pick->close, " " + quoted);
    return true;
}

// ---------------------------------------------------------------- tools' output

CompilerCacheStats read_cache_stats(std::string_view text) {
    CompilerCacheStats st;
    u64 direct = 0, pre = 0, miss = 0;
    bool machine = false;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        // ccache --print-stats: "direct_cache_hit\t4"
        if (const size_t tab = l.find('\t'); tab != std::string_view::npos) {
            const std::string_view k = l.substr(0, tab);
            const u64 v = number(trim(l.substr(tab + 1)));
            if (k == "direct_cache_hit") direct = v, machine = true;
            else if (k == "preprocessed_cache_hit") pre = v, machine = true;
            else if (k == "cache_miss") miss = v, machine = true;
            continue;
        }
        const std::string_view t = trim(l);
        auto after = [&](std::string_view key) -> std::optional<u64> {
            if (!t.starts_with(key)) return std::nullopt;
            std::string_view rest = trim(t.substr(key.size()));
            if (rest.starts_with(':')) rest = trim(rest.substr(1));
            if (rest.empty() || !std::isdigit(static_cast<unsigned char>(rest[0]))) return std::nullopt;
            return number(rest);
        };
        if (machine) continue;
        if (auto v = after("Hits:")) st.hits = *v, st.known = true;              // ccache 4 -s
        else if (auto m = after("Misses:")) st.misses = *m, st.known = true;
        else if (auto h3 = after("cache hit (direct)")) direct += *h3, st.known = true;  // ccache 3
        else if (auto p3 = after("cache hit (preprocessed)")) pre += *p3, st.known = true;
        else if (auto m3 = after("cache miss")) st.misses = *m3, st.known = true;
        else if (auto sh = after("Cache hits")) st.hits = *sh, st.known = true;  // sccache
        else if (auto sm = after("Cache misses")) st.misses = *sm, st.known = true;
        if (st.known && t.starts_with("Local storage")) break;  // (ccache 4: the same counts again under it)
    }
    if (machine) {
        st.known = true;
        st.hits = direct + pre;
        st.misses = miss;
    } else if (direct || pre) {
        st.hits = direct + pre;
    }
    return st;
}

std::vector<NmSymbol> read_nm_defined(std::string_view text) {
    std::vector<NmSymbol> out;
    auto hex = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)); }); };
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        // "[file:]ADDR [SIZE ]K name": the first run of hex digits followed by a kind letter.
        for (size_t i = 0; i < l.size(); ++i) {
            if (i > 0 && l[i - 1] != ':' && l[i - 1] != ' ') continue;
            size_t e = i;
            while (e < l.size() && std::isxdigit(static_cast<unsigned char>(l[e]))) ++e;
            if (e - i < 8 || e >= l.size() || l[e] != ' ') continue;
            size_t k = e + 1;
            u64 size = 0;
            size_t e2 = k;
            while (e2 < l.size() && std::isxdigit(static_cast<unsigned char>(l[e2]))) ++e2;
            if (e2 - k >= 8 && e2 < l.size() && l[e2] == ' ' && hex(l.substr(k, e2 - k))) {
                size = std::strtoull(std::string(l.substr(k, e2 - k)).c_str(), nullptr, 16);
                k = e2 + 1;
            }
            if (k + 2 > l.size() || l[k + 1] != ' ' || !std::isalpha(static_cast<unsigned char>(l[k]))) continue;
            const char kind = l[k];
            if (kind == 'U' || kind == 'w' || kind == 'v') break;
            NmSymbol s;
            std::string_view file = l.substr(0, i);
            while (!file.empty() && (file.back() == ':' || file.back() == ' ')) file.remove_suffix(1);
            s.file = std::string(file);
            s.name = std::string(l.substr(k + 2));
            s.kind = kind;
            s.size = size;
            out.push_back(std::move(s));
            break;
        }
    }
    return out;
}

std::string undefined_symbol(std::string_view m) {
    for (const std::string_view key : {std::string_view("undefined reference to `"), std::string_view("undefined reference to '")}) {
        const size_t at = m.find(key);
        if (at == std::string_view::npos) continue;
        const std::string_view rest = m.substr(at + key.size());
        return std::string(rest.substr(0, rest.find('\'')));
    }
    for (const std::string_view key : {std::string_view("undefined symbol: "), std::string_view("Undefined symbol: ")}) {
        const size_t at = m.find(key);
        if (at == std::string_view::npos) continue;
        std::string_view rest = trim(m.substr(at + key.size()));
        if (const size_t paren = rest.find(" (referenced"); paren != std::string_view::npos) rest = rest.substr(0, paren);
        if (rest.starts_with('"') && rest.ends_with('"')) rest = rest.substr(1, rest.size() - 2);
        // (Apple's C names have a leading underscore: _helper is helper.)
        if (rest.starts_with('_') && rest.find('(') == std::string_view::npos && !rest.starts_with("__")) rest.remove_prefix(1);
        return std::string(rest);
    }
    return {};
}

}  // namespace blit
