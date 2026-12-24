#include "protofile.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr const char* kTypes[] = {"double", "float", "int32", "int64", "uint32", "uint64", "sint32", "sint64", "fixed32", "fixed64", "sfixed32", "sfixed64", "bool", "string", "bytes"};

constexpr size_t kFilesMost = 500;
constexpr int kDeepest = 100;

// Google's well-known types, as much of them as a message is read by.
struct Known {
    std::string_view path, text;
};
constexpr Known kKnown[] = {
    {"google/protobuf/any.proto", "package google.protobuf; message Any { string type_url = 1; bytes value = 2; }"},
    {"google/protobuf/duration.proto", "package google.protobuf; message Duration { int64 seconds = 1; int32 nanos = 2; }"},
    {"google/protobuf/empty.proto", "package google.protobuf; message Empty {}"},
    {"google/protobuf/field_mask.proto", "package google.protobuf; message FieldMask { repeated string paths = 1; }"},
    {"google/protobuf/struct.proto",
     "package google.protobuf; message Struct { map<string, Value> fields = 1; } message Value { oneof kind { NullValue null_value = 1; double number_value = 2; string string_value = 3; bool bool_value = 4;"
     " Struct struct_value = 5; ListValue list_value = 6; } } enum NullValue { NULL_VALUE = 0; } message ListValue { repeated Value values = 1; }"},
    {"google/protobuf/timestamp.proto", "package google.protobuf; message Timestamp { int64 seconds = 1; int32 nanos = 2; }"},
    {"google/protobuf/wrappers.proto",
     "package google.protobuf; message DoubleValue { double value = 1; } message FloatValue { float value = 1; } message Int64Value { int64 value = 1; } message UInt64Value { uint64 value = 1; }"
     " message Int32Value { int32 value = 1; } message UInt32Value { uint32 value = 1; } message BoolValue { bool value = 1; } message StringValue { string value = 1; } message BytesValue { bytes value = 1; }"},
};

struct Token {
    enum Kind : u8 { kEnd, kWord, kNumber, kString, kMark } kind = kEnd;
    std::string text;  // (a string's: unquoted)
    u32 line = 0;
};

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// False: a quote or a comment that is not closed, at the last token's line.
bool tokens(std::string_view s, std::vector<Token>* out) {
    u32 line = 1;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\n') ++line;
        if (static_cast<unsigned char>(c) <= ' ') {
            ++i;
        } else if (s.substr(i).starts_with("//")) {
            i = std::min(s.find('\n', i), s.size());
        } else if (s.substr(i).starts_with("/*")) {
            const size_t end = s.find("*/", i + 2);
            if (end == std::string_view::npos) return out->push_back({Token::kEnd, "a comment that is not closed", line}), false;
            line += static_cast<u32>(std::ranges::count(s.substr(i, end - i), '\n'));
            i = end + 2;
        } else if (c == '"' || c == '\'') {
            Token t{Token::kString, {}, line};
            size_t j = i + 1;
            for (; j < s.size() && s[j] != c && s[j] != '\n'; ++j) {
                if (s[j] == '\\' && j + 1 < s.size()) ++j;
                t.text += s[j];
            }
            if (j >= s.size() || s[j] != c) return out->push_back({Token::kEnd, "a quote that is not closed", line}), false;
            out->push_back(std::move(t));
            i = j + 1;
        } else if (word_char(c) || (c == '.' && i + 1 < s.size() && word_char(s[i + 1]))) {
            // (a name with its dots, a number with its point)
            const bool number = std::isdigit(static_cast<unsigned char>(c)) != 0;
            size_t j = i + 1;
            while (j < s.size() && (word_char(s[j]) || s[j] == '.')) ++j;
            out->push_back({number ? Token::kNumber : Token::kWord, std::string(s.substr(i, j - i)), line});
            i = j;
        } else {
            out->push_back({Token::kMark, std::string(1, c), line});
            ++i;
        }
    }
    out->push_back({Token::kEnd, "the file's end", line});
    return true;
}

struct Reader {
    ProtoFile& out;
    std::vector<Token> t;
    size_t i = 0;
    u32 file = 0;
    std::string package, why;
    std::vector<std::string> imports;
    struct Extend {
        std::string of, scope;
        ProtoField field;
    };
    std::vector<Extend> extends;

    const Token& now() const { return t[i]; }
    bool is(std::string_view s) const { return now().kind != Token::kString && now().kind != Token::kEnd && now().text == s; }
    bool take(std::string_view s) { return is(s) && (++i, true); }
    bool fail(std::string what) {
        if (why.empty()) why = std::to_string(now().line) + ": " + std::move(what);
        return false;
    }
    bool want(std::string_view s) { return take(s) || fail(std::string(s) + " expected, not " + now().text); }
    bool word(std::string* s) {
        if (now().kind != Token::kWord) return fail("a name expected, not " + now().text);
        *s = t[i++].text;
        return true;
    }
    bool number(i64* n) {
        const bool minus = take("-");
        if (now().kind != Token::kNumber) return fail("a number expected, not " + now().text);
        char* end = nullptr;
        const u64 v = std::strtoull(now().text.c_str(), &end, 0);
        if (*end) return fail(now().text + " is no whole number");
        ++i;
        *n = static_cast<i64>(minus ? 0 - v : v);
        return true;
    }
    // A statement passed over: to its ;, or past its { }.
    bool pass() {
        int deep = 0;
        for (; now().kind != Token::kEnd; ++i) {
            if (is("{") || is("[") || is("(")) ++deep;
            else if (is("}") || is("]") || is(")")) {
                if (--deep < 0) return fail("a bracket closed that was not opened");
                if (!deep && is("}")) return ++i, take(";"), true;
            } else if (!deep && is(";")) {
                return ++i, true;
            }
        }
        return fail("; expected, not the file's end");
    }

    bool number_and_options(ProtoField* f) {
        i64 n = 0;
        if (!want("=") || !number(&n)) return false;
        if (n < 1 || n > 536'870'911) return fail(std::to_string(n) + " is no field's number");
        f->number = static_cast<u32>(n);
        if (is("[")) {  // (its options)
            int deep = 0;
            do {
                if (is("[") || is("{")) ++deep;
                if (is("]") || is("}")) --deep;
                if (now().kind == Token::kEnd) return fail("] expected, not the file's end");
                ++i;
            } while (deep);
        }
        return true;
    }

    static bool scalar(std::string_view name, ProtoField::Type* type) {
        const auto at = std::ranges::find(kTypes, name, [](const char* s) { return std::string_view(s); });
        if (at == std::end(kTypes)) return false;
        *type = static_cast<ProtoField::Type>(at - std::begin(kTypes));
        return true;
    }

    // A field, to its end; a group's message too. `scope`: the message's name in full.
    bool field(const std::string& scope, ProtoField* f, int deep) {
        f->file = file;
        f->line = now().line;
        while (is("repeated") || is("optional") || is("required")) f->repeated |= t[i++].text == "repeated";
        if (is("map") && t[i + 1].text == "<") {
            i += 2;
            std::string key, value;
            if (!word(&key) || !want(",") || !word(&value) || !want(">")) return false;
            if (!scalar(key, &f->key)) return fail(key + " can't be a map's key");
            f->map = true;
            if (!scalar(value, &f->type)) f->of = value;
        } else if (is("group")) {
            ++i;
            if (!word(&f->name)) return false;
            f->of = f->name;
            const std::string message = f->name;
            f->name = str_lower(f->name);
            return number_and_options(f) && body(scope.empty() ? message : scope + "." + message, f->line, deep);
        } else {
            std::string type;
            if (!word(&type)) return false;
            if (!scalar(type, &f->type)) f->of = type;
        }
        return word(&f->name) && number_and_options(f) && want(";");
    }

    // A message's { }.
    bool body(const std::string& name, u32 line, int deep) {
        if (deep > kDeepest) return fail("nested too deep");
        if (!want("{")) return false;
        ProtoMessage m;
        m.name = name;
        m.file = file;
        m.line = line;
        if (file == 0) out.own.push_back(name);
        int oneof = 0;
        for (;;) {
            if (now().kind == Token::kEnd) return fail("} expected, not the file's end");
            if (take(";")) continue;
            if (take("}")) {
                if (!oneof) break;
                --oneof;
                continue;
            }
            const std::string next = t[i + 1].text;
            // (These words are names of types and fields too: "message" of one is followed by its name and a {.)
            const bool opens = i + 2 < t.size() && t[i + 2].text == "{";
            if (is("message") && opens) {
                const u32 at = now().line;
                i += 2;
                if (!body(name + "." + next, at, deep + 1)) return false;
            } else if (is("enum") && opens) {
                i += 2;
                if (!enumeration(name + "." + next)) return false;
            } else if (is("oneof") && opens) {
                i += 3;
                ++oneof;
            } else if (is("extend") && opens) {
                if (!extend(name, deep)) return false;
            } else if (is("option") || is("reserved") || is("extensions")) {
                if (!pass()) return false;
            } else {
                ProtoField f;
                if (!field(name, &f, deep + 1)) return false;
                m.fields.push_back(std::move(f));
            }
        }
        take(";");
        out.messages.insert_or_assign(name, std::move(m));
        return true;
    }

    bool enumeration(const std::string& name) {
        ProtoEnum e;
        e.name = name;
        if (!want("{")) return false;
        while (!take("}")) {
            if (now().kind == Token::kEnd) return fail("} expected, not the file's end");
            if (take(";")) continue;
            if ((is("option") || is("reserved")) && t[i + 1].text != "=") {
                if (!pass()) return false;
                continue;
            }
            std::string value;
            i64 n = 0;
            if (!word(&value) || !want("=") || !number(&n) || !pass()) return false;
            e.values.emplace(n, value);  // (the first of an alias's)
        }
        take(";");
        out.enums.insert_or_assign(name, std::move(e));
        return true;
    }

    bool extend(const std::string& scope, int deep) {
        ++i;
        std::string of;
        if (!word(&of) || !want("{")) return false;
        while (!take("}")) {
            if (now().kind == Token::kEnd) return fail("} expected, not the file's end");
            if (take(";")) continue;
            ProtoField f;
            if (!field(scope, &f, deep + 1)) return false;
            f.name = "[" + (scope.empty() ? "" : scope + ".") + f.name + "]";
            extends.push_back({of, scope, std::move(f)});
        }
        take(";");
        return true;
    }

    bool file_read() {
        while (now().kind != Token::kEnd) {
            const u32 line = now().line;
            const std::string in = package.empty() ? "" : package + ".";
            std::string name;
            if (take(";")) continue;
            if (is("package")) {
                ++i;
                if (!word(&package) || !want(";")) return false;
            } else if (take("import")) {
                if (now().kind == Token::kWord) ++i;  // (public, weak, option)
                if (now().kind != Token::kString) return fail("a file's name in quotes expected, not " + now().text);
                imports.push_back(t[i++].text);
                if (!want(";")) return false;
            } else if (is("message") || is("export") || is("local")) {
                if (!is("message")) {  // (an edition's say on who may use it)
                    ++i;
                    continue;
                }
                ++i;
                if (!word(&name) || !body(in + name, line, 0)) return false;
            } else if (is("enum")) {
                ++i;
                if (!word(&name) || !enumeration(in + name)) return false;
            } else if (is("extend")) {
                if (!extend(package, 0)) return false;
            } else if (is("syntax") || is("edition") || is("option") || is("service")) {
                if (!pass()) return false;
            } else {
                return fail("message, enum or import expected, not " + now().text);
            }
        }
        return true;
    }

    // A name as written in a scope, in full: looked for from the scope outwards ("": none).
    std::string full(std::string scope, std::string_view name) const {
        if (name.starts_with('.')) {
            const std::string s(name.substr(1));
            return out.messages.contains(s) || out.enums.contains(s) ? s : "";
        }
        for (;;) {
            const std::string s = (scope.empty() ? "" : scope + ".") + std::string(name);
            if (out.messages.contains(s) || out.enums.contains(s)) return s;
            if (scope.empty()) return {};
            const size_t dot = scope.rfind('.');
            scope.resize(dot == std::string::npos ? 0 : dot);
        }
    }
};

}  // namespace

const char* proto_type_name(ProtoField::Type t) { return t == ProtoField::kNamed ? "message" : kTypes[t]; }

const ProtoField* ProtoMessage::find(u32 number) const {
    const auto it = std::ranges::find(fields, number, &ProtoField::number);
    return it == fields.end() ? nullptr : &*it;
}

const ProtoMessage* ProtoFile::message(std::string_view name) const {
    const auto it = messages.find(name);
    return it == messages.end() ? nullptr : &it->second;
}

bool proto_file(const std::string& path, const std::vector<std::string>& roots, const std::function<bool(const std::string&, std::string*)>& read, ProtoFile* out, std::string* why) {
    // (Where its imports are looked for: a project's import folder is most
    // often one the file is under.)
    std::vector<std::string> folders = roots;
    for (std::string_view d = path_dir(path); !d.empty(); d = d == "/" ? std::string_view() : path_dir(d)) folders.emplace_back(d);
    if (path_dir(path).empty()) folders.emplace_back();
    std::vector<std::string> todo{path};
    std::vector<Reader::Extend> extends;
    for (size_t k = 0; k < todo.size() && k < kFilesMost; ++k) {
        std::string text;
        std::string_view known;
        for (const Known& w : kKnown)
            if (k && todo[k] == w.path) known = w.text;
        std::string at = todo[k];
        if (!known.empty()) {
            text = known;
        } else {
            bool there = k == 0 && read(at, &text);
            for (size_t r = 0; k && r < folders.size() && !there; ++r) {
                at = folders[r].empty() ? todo[k] : (folders[r] == "/" ? "" : folders[r]) + "/" + todo[k];
                there = read(at, &text);
            }
            if (!there && k == 0) return *why = "Cannot read " + path, false;
            if (!there) continue;  // (a field of a type of its is said to be of one that is not there)
        }
        Reader r{*out, {}, 0, 0, {}, {}, {}, {}};
        r.file = static_cast<u32>(out->files.size());
        out->files.push_back(at);
        if (!tokens(text, &r.t)) return *why = std::string(path_base(at)) + ":" + std::to_string(r.t.back().line) + ": " + r.t.back().text, false;
        if (!r.file_read()) return *why = std::string(path_base(at)) + ":" + r.why, false;
        for (std::string& f : r.imports)
            if (std::ranges::find(todo, f) == todo.end()) todo.push_back(std::move(f));
        std::ranges::move(r.extends, std::back_inserter(extends));
    }
    // Every name made full, now that all are known.
    const Reader names{*out, {}, 0, 0, {}, {}, {}, {}};
    for (Reader::Extend& e : extends)
        if (const auto it = out->messages.find(names.full(e.scope, e.of)); it != out->messages.end()) {
            if (!e.field.of.empty()) e.field.of = "." + names.full(e.scope, e.field.of);  // (as written where it is extended, not in the message)
            it->second.fields.push_back(std::move(e.field));
        }
    for (auto& [name, m] : out->messages)
        for (ProtoField& f : m.fields)
            if (!f.of.empty()) f.of = names.full(name, f.of);
    std::erase_if(out->own, [&](const std::string& n) { return !out->messages.contains(n); });
    if (out->own.empty()) return *why = std::string(path_base(path)) + " has no message in it", false;
    return true;
}

}  // namespace blit
