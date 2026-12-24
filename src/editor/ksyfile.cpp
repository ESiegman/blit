#include "ksyfile.hpp"

#include <algorithm>
#include <cctype>

#include "json.hpp"
#include "strutil.hpp"
#include "yaml.hpp"

namespace blit {

namespace {

constexpr size_t kFilesMost = 200;

std::string text_of(json::Value v) {
    if (v.is_string()) return std::string(v.str());
    if (v.type() == json::Type::Bool) return v.boolean() ? "true" : "false";
    if (!v.is_number()) return {};
    std::string s;
    json::dump(s, v);
    return s;
}

// A whole number written in any base.
bool whole(std::string_view text, i64* n) {
    KsExpr e;
    std::string why;
    if (!ks_expr(text, &e, &why)) return false;
    const bool minus = e.op == KsExpr::kMinus;
    const KsExpr& k = minus ? e.args[0] : e;
    if (k.op != KsExpr::kInt && k.op != KsExpr::kBool) return false;
    *n = minus ? -k.number : k.number;
    return true;
}

struct Loader {
    std::string_view text;
    std::string why;
    std::vector<std::string_view> lines;
    std::vector<u32> indents;

    bool fail(const std::string& in, std::string what) {
        if (why.empty()) why = (in.empty() ? "" : in + ": ") + std::move(what);
        return false;
    }

    // The line, from 1, that begins with `what` under the one at `of` (0:
    // the whole file), the least indented of them (0: there is none).
    u32 line_of(const std::string& what, u32 of) const {
        const i64 in = of ? static_cast<i64>(indents[of - 1]) : -1;
        u32 best = 0;
        for (u32 i = of; i < lines.size(); ++i) {
            if (lines[i].empty()) continue;
            if (static_cast<i64>(indents[i]) <= in) break;
            std::string_view l = lines[i].substr(indents[i]);
            if (l.starts_with("- ") && !what.ends_with(':')) l = str_trim_left(l.substr(2), " ");
            if (!l.starts_with(what) || (l.size() > what.size() && l[what.size()] != ' ' && l[what.size()] != '\r')) continue;
            if (!best || indents[i] < indents[best - 1]) best = i + 1;
        }
        return best;
    }

    bool expr(json::Value v, const std::string& in, std::unique_ptr<KsExpr>* out) {
        if (!v) return true;
        std::string e;
        *out = std::make_unique<KsExpr>();
        return ks_expr(text_of(v), out->get(), &e) || fail(in + "." + std::string(v.key()), e);
    }

    // "name(a, b)" in two.
    bool called(std::string_view s, const std::string& in, std::string* name, std::vector<KsExpr>* args) {
        const size_t open = s.find('(');
        *name = str_trim(s.substr(0, open));
        if (open == std::string_view::npos) return true;
        // (Read as an array: the same but for its brackets.)
        const size_t close = s.rfind(')');
        if (close == std::string_view::npos || close < open) return fail(in, ") expected in \"" + std::string(s) + "\"");
        KsExpr all;
        std::string e;
        if (!ks_expr("[" + std::string(s.substr(open + 1, close - open - 1)) + "]", &all, &e)) return fail(in, e);
        *args = std::move(all.args);
        return true;
    }

    bool type_ref(std::string_view s, const std::string& in, KsTypeRef* t) {
        if (!called(s, in, &t->name, &t->args)) return false;
        std::string_view n = t->name;
        if (n.empty()) return true;
        if (n == "str") return t->kind = KsTypeRef::kStr, true;
        if (n == "strz") return t->kind = KsTypeRef::kStrz, true;
        KsTypeRef::Order order = KsTypeRef::kOwn;
        if (n.size() > 2 && (n.ends_with("le") || n.ends_with("be"))) order = n.ends_with("le") ? KsTypeRef::kLittle : KsTypeRef::kBig, n.remove_suffix(2);
        const std::string_view digits = n.substr(1);
        const bool number = !digits.empty() && digits.size() < 4 && std::ranges::all_of(digits, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
        const int k = number ? std::stoi(std::string(digits)) : 0;
        if (number && (n[0] == 'u' || n[0] == 's') && (k == 1 || k == 2 || k == 4 || k == 8)) t->kind = n[0] == 'u' ? KsTypeRef::kUnsigned : KsTypeRef::kSigned;
        else if (number && n[0] == 'f' && (k == 4 || k == 8)) t->kind = KsTypeRef::kFloat;
        else if (number && n[0] == 'b' && k >= 1 && k <= 64) t->kind = KsTypeRef::kBits;
        else return t->kind = KsTypeRef::kUser, true;
        t->size = static_cast<u8>(k);
        t->order = order;
        return true;
    }

    bool bytes(json::Value v, const std::string& in, std::string* out) {
        if (v.is_array()) {
            for (const json::Value x : v)
                if (!bytes(x, in, out)) return false;
            return true;
        }
        const std::string s = text_of(v);
        // (In a list, a number is a byte; alone too where it is written as one.)
        i64 n = 0;
        if (v.is_number() || (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'b' || s[1] == 'o') && whole(s, &n))) {
            if (v.is_number()) n = v.integer(-1);
            if (n < 0 || n > 255) return fail(in, s + " is no byte");
            *out += static_cast<char>(n);
            return true;
        }
        *out += s;
        return true;
    }

    bool attr(json::Value v, std::string id, const std::string& in_type, KsAttr* a) {
        a->id = std::move(id);
        const std::string in = in_type + (in_type.empty() ? "" : ".") + (a->id.empty() ? "a field" : a->id);
        const json::Value type = v["type"];
        if (type.is_object()) {
            if (!expr(type["switch-on"], in, &a->on) || !a->on) return fail(in, "a type to switch on needs switch-on");
            for (const json::Value c : type["cases"]) {
                KsTypeRef t;
                if (!type_ref(text_of(c), in, &t)) return false;
                if (c.key() == "_") {
                    a->otherwise = std::make_unique<KsTypeRef>(std::move(t));
                    continue;
                }
                KsExpr e;
                std::string bad;
                if (!ks_expr(c.key(), &e, &bad)) return fail(in, bad);
                a->cases.emplace_back(std::move(e), std::move(t));
            }
        } else if (!type_ref(text_of(type), in, &a->type)) {
            return false;
        }
        if (!expr(v["size"], in, &a->size) || !expr(v["if"], in, &a->only_if) || !expr(v["repeat-expr"], in, &a->times) || !expr(v["repeat-until"], in, &a->until) || !expr(v["pos"], in, &a->pos) ||
            !expr(v["io"], in, &a->io) || !expr(v["value"], in, &a->value))
            return false;
        if (const json::Value p = v["parent"]; p.type() == json::Type::Bool && !p.boolean()) a->parent_none = true;
        else if (!expr(p, in, &a->parent)) return false;
        const std::string_view repeat = v["repeat"].str();
        if (repeat == "eos") a->repeat = KsAttr::kToEnd;
        else if (repeat == "expr") a->repeat = KsAttr::kTimes;
        else if (repeat == "until") a->repeat = KsAttr::kUntil;
        else if (!repeat.empty()) return fail(in, "repeat: eos, expr or until expected, not " + std::string(repeat));
        if ((a->repeat == KsAttr::kTimes && !a->times) || (a->repeat == KsAttr::kUntil && !a->until)) return fail(in, "repeat: " + std::string(repeat) + " needs repeat-" + std::string(repeat));
        a->size_eos = v["size-eos"].boolean();
        a->consume = v["consume"].boolean(true);
        a->include = v["include"].boolean();
        a->eos_error = v["eos-error"].boolean(true);
        a->enumeration = text_of(v["enum"]);
        a->encoding = text_of(v["encoding"]);
        a->doc = text_of(v["doc"]);
        if (const json::Value c = v["contents"]; c) a->has_contents = true;
        if (a->has_contents && !bytes(v["contents"], in, &a->contents)) return false;
        if (const json::Value t = v["terminator"]; t) {
            i64 n = 0;
            a->has_terminator = true;
            if (t.is_array()) {
                if (!bytes(t, in, &a->terminator)) return false;
            } else if (whole(text_of(t), &n) && n >= 0 && n < 256) {
                a->terminator = std::string(1, static_cast<char>(n));
            } else {
                return fail(in, "terminator: " + text_of(t) + " is no byte");
            }
        } else if (a->type.kind == KsTypeRef::kStrz) {
            // (UTF-16 and UTF-32 end in a whole character of zeros.)
            a->has_terminator = true;
        }
        if (const json::Value p = v["pad-right"]; p) {
            i64 n = 0;
            if (!whole(text_of(p), &n) || n < 0 || n > 255) return fail(in, "pad-right: " + text_of(p) + " is no byte");
            a->pad_right = static_cast<int>(n);
        }
        if (const std::string p = text_of(v["process"]); !p.empty()) {
            if (!called(p, in, &a->process.name, &a->process.args)) return false;
            const std::string& n = a->process.name;
            a->process.kind = n == "xor" ? KsProcess::kXor : n == "rol" ? KsProcess::kRotateLeft : n == "ror" ? KsProcess::kRotateRight : n == "zlib" ? KsProcess::kZlib : KsProcess::kOther;
            if (a->process.kind != KsProcess::kOther && a->process.kind != KsProcess::kZlib && a->process.args.size() != 1) return fail(in, "process: " + n + " takes one value");
        }
        if (const json::Value k = v["valid"]; k.is_object()) {
            if (!expr(k["min"], in, &a->least) || !expr(k["max"], in, &a->most) || !expr(k["expr"], in, &a->valid)) return false;
            a->in_enum = k["in-enum"].boolean();
            std::vector<json::Value> may;
            if (k["eq"]) may.push_back(k["eq"]);
            for (const json::Value x : k["any-of"]) may.push_back(x);
            for (const json::Value x : may) {
                std::string bad;
                if (!ks_expr(text_of(x), &a->any_of.emplace_back(), &bad)) return fail(in, bad);
            }
        } else if (k) {
            std::string bad;
            if (!ks_expr(text_of(k), &a->any_of.emplace_back(), &bad)) return fail(in, bad);
        }
        return true;
    }

    // A type, from the map that says it. `t` is where it stays.
    bool type(json::Value v, KsType* t, const std::string& in) {
        const json::Value meta = v["meta"];
        if (t->outer) t->encoding = t->outer->encoding, t->bits_little = t->outer->bits_little;
        if (meta["encoding"]) t->encoding = text_of(meta["encoding"]);
        if (meta["bit-endian"]) t->bits_little = meta["bit-endian"].str() == "le";
        if (const json::Value e = meta["endian"]; e.is_object()) {
            t->order = KsType::kPicked;
            if (!expr(e["switch-on"], in, &t->order_on) || !t->order_on) return fail(in, "endian needs switch-on");
            for (const json::Value c : e["cases"]) {
                const bool big = c.str() == "be";
                if (c.key() == "_") {
                    t->order_otherwise = big;
                    continue;
                }
                KsExpr k;
                std::string bad;
                if (!ks_expr(c.key(), &k, &bad)) return fail(in, bad);
                t->order_cases.emplace_back(std::move(k), big);
            }
        } else if (e) {
            if (e.str() != "le" && e.str() != "be") return fail(in, "endian: le or be expected, not " + text_of(e));
            t->order = e.str() == "be" ? KsType::kBig : KsType::kLittle;
        }
        if (!expr(v["to-string"], in, &t->words)) return false;
        for (const json::Value p : v["params"]) {
            KsTypeRef r;
            if (!type_ref(text_of(p["type"]), in, &r)) return false;
            t->params.emplace_back(text_of(p["id"]), std::move(r));
        }
        for (const json::Value e : v["enums"]) {
            auto& values = t->enums[std::string(e.key())];
            for (const json::Value x : e) {
                i64 n = 0;
                if (!whole(x.key(), &n)) return fail(in, "enum " + std::string(e.key()) + ": " + std::string(x.key()) + " is no whole number");
                values[n] = x.is_object() ? text_of(x["id"]) : text_of(x);
            }
        }
        for (const json::Value a : v["seq"]) {
            KsAttr& x = t->seq.emplace_back();
            if (!attr(a, text_of(a["id"]), in, &x)) return false;
            if (!x.id.empty()) x.line = line_of("id: " + x.id, t->line);
        }
        for (const json::Value a : v["instances"]) {
            KsAttr& x = t->instances.emplace_back();
            if (!attr(a, std::string(a.key()), in, &x)) return false;
            const u32 under = line_of("instances:", t->line);
            x.line = line_of(x.id + ":", under ? under : t->line);
        }
        const u32 under = line_of("types:", t->line);
        for (const json::Value a : v["types"]) {
            const std::string id(a.key());
            std::unique_ptr<KsType>& x = t->types[id];
            x = std::make_unique<KsType>();
            x->id = id, x->file = t->file, x->outer = t;
            x->line = line_of(id + ":", under ? under : t->line);
            if (!type(a, x.get(), in + (in.empty() ? "" : "::") + id)) return false;
        }
        return true;
    }

    bool file(KsFile* f) {
        std::string js;
        json::Doc doc;
        if (!yaml_json(text, &js, &why)) return false;
        if (!doc.parse(std::move(js)) || !doc.root().is_object()) return fail({}, "no Kaitai Struct description");
        const json::Value v = doc.root(), meta = v["meta"];
        if (!v["seq"] && !v["instances"] && !v["types"] && !v["enums"]) return fail({}, "no Kaitai Struct description: it has no seq, instances or types");
        lines = str_split(text, '\n');
        for (const std::string_view l : lines) indents.push_back(static_cast<u32>(std::min(l.find_first_not_of(' '), l.size())));
        f->title = text_of(meta["title"]);
        for (const json::Value i : meta["imports"]) f->imports.push_back(text_of(i));
        const json::Value e = meta["file-extension"];
        if (e.is_string()) f->endings.push_back(text_of(e));
        for (const json::Value i : e) f->endings.push_back(text_of(i));
        f->root.id = text_of(meta["id"]);
        f->root.file = f;
        return type(v, &f->root, {});
    }
};

}  // namespace

std::shared_ptr<const KsFile> ks_file(const std::string& path, const std::vector<std::string>& roots, const std::function<bool(const std::string&, std::string*)>& read, std::string* why) {
    auto load = [&](const std::string& at, KsFile* f) {
        std::string text;
        if (!read(at, &text)) return *why = "Cannot read " + at, false;
        Loader l;
        l.text = text;
        f->path = at;
        if (l.file(f)) return true;
        *why = std::string(path_base(at)) + ": " + l.why;
        return false;
    };
    auto main = std::make_shared<KsFile>();
    if (!load(path, main.get())) return nullptr;
    main->files.push_back(path);
    // Its imports, and theirs, all kept by the first.
    std::vector<std::pair<std::string, std::string>> todo;  // (the folder of the file that imports it, its name)
    auto wants = [&](const KsFile& f) {
        for (const std::string& i : f.imports) todo.emplace_back(path_dir(f.path), i);
    };
    wants(*main);
    for (size_t k = 0; k < todo.size() && main->files.size() < kFilesMost; ++k) {
        const auto [dir, name] = todo[k];
        const std::string id(path_base(name));
        if (main->imported.contains(id)) continue;
        std::vector<std::string> places;
        if (!name.starts_with('/')) places.push_back(dir.empty() ? name : dir + "/" + name);
        const std::string rooted = (name.starts_with('/') ? "" : "/") + name;
        for (const std::string& r : roots) places.push_back(r + rooted);
        for (std::string_view d = dir; !d.empty() && d != "/"; d = path_dir(d)) places.push_back(std::string(d) + rooted);
        if (!dir.starts_with('/')) places.push_back(rooted.substr(1));
        std::string text;
        for (const std::string& p : places) {
            if (!read(p + ".ksy", &text)) continue;
            auto f = std::make_unique<KsFile>();
            if (!load(p + ".ksy", f.get())) return nullptr;
            f->number = static_cast<u32>(main->files.size());
            main->files.push_back(p + ".ksy");
            wants(*f);
            main->imported[id] = std::move(f);
            break;
        }
    }
    return main;
}

bool ks_about(std::string_view text, std::string* title, std::vector<std::string>* endings) {
    // (Its meta alone, which is quick to find: these files run to thousands of lines.)
    size_t at = text.starts_with("meta:") ? 0 : text.find("\nmeta:");
    if (at == std::string_view::npos) return false;
    if (at) ++at;
    size_t end = at;
    do {
        end = text.find('\n', end);
        end = end == std::string_view::npos ? text.size() : end + 1;
    } while (end < text.size() && (text[end] == ' ' || text[end] == '#' || text[end] == '\n' || text[end] == '\r'));
    std::string js, why;
    json::Doc doc;
    if (!yaml_json(text.substr(at, end - at), &js, &why) || !doc.parse(std::move(js))) return false;
    const json::Value meta = doc.root()["meta"];
    if (!meta["id"]) return false;
    *title = text_of(meta["title"]);
    const json::Value e = meta["file-extension"];
    if (e.is_string()) endings->push_back(text_of(e));
    for (const json::Value i : e) endings->push_back(text_of(i));
    return true;
}

}  // namespace blit
