// An ESP-IDF project's Kconfig: see kconfig.hpp.
#include "kconfig.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <functional>

#include "fuzzy.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

KcValue value_of(json::Value v) {
    KcValue out;
    switch (v.type()) {
        case json::Type::Bool: out.kind = KcValue::kBool, out.b = v.boolean(); break;
        case json::Type::String: out.kind = KcValue::kString, out.s = std::string(v.str()); break;
        case json::Type::Number: {
            const double d = v.number();
            if (d == static_cast<double>(static_cast<i64>(d))) out.kind = KcValue::kInt, out.i = static_cast<i64>(d);
            else out.kind = KcValue::kFloat, out.f = d;
            break;
        }
        default: break;
    }
    return out;
}

}  // namespace

bool Kconfig::read_menus(std::string_view text, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_array()) return *why = "not a list of menus (kconfig_menus.json)", false;
    items_.clear(), top_.clear();
    std::function<u32(json::Value, u32)> add = [&](json::Value v, u32 parent) -> u32 {
        const u32 at = static_cast<u32>(items_.size());
        items_.emplace_back();
        {
            KcItem& it = items_.back();
            it.id = std::string(v["id"].str());
            it.name = std::string(v["name"].str());
            it.title = std::string(v["title"].str());
            it.type = std::string(v["type"].str());
            it.help = std::string(v["help"].str());
            it.depends = std::string(v["depends_on"].str());
            it.parent = parent;
            if (const json::Value r = v["range"]; r.is_array() && r.size() == 2) it.has_range = true, it.lo = r.at(0).integer(), it.hi = r.at(1).integer();
            if (it.title.empty()) it.title = it.name.empty() ? it.id : it.name;
        }
        std::vector<u32> kids;
        for (const json::Value c : v["children"]) kids.push_back(add(c, at));
        items_[at].kids = std::move(kids);
        return at;
    };
    for (const json::Value v : doc.root()) top_.push_back(add(v, ~0u));
    return true;
}

bool Kconfig::take(std::string_view text, std::vector<std::string>* errors) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object()) return false;
    const json::Value r = doc.root();
    if (r["version"].is_number()) version_ = static_cast<int>(r["version"].integer());
    for (const json::Value m : r["values"]) values_[std::string(m.key())] = value_of(m);
    for (const json::Value m : r["visible"]) visible_[std::string(m.key())] = m.boolean();
    for (const json::Value m : r["defaults"]) defaults_[std::string(m.key())] = m.boolean();
    for (const json::Value m : r["ranges"])
        if (m.is_array() && m.size() == 2) ranges_[std::string(m.key())] = {m.at(0).integer(), m.at(1).integer()};
    if (errors)
        for (const json::Value e : r["error"]) errors->emplace_back(e.str());
    return true;
}

bool Kconfig::shown(u32 i) const {
    const auto it = visible_.find(key(i));
    return it == visible_.end() || it->second;
}

const KcValue* Kconfig::value(u32 i) const {
    const auto it = values_.find(key(i));
    return it == values_.end() ? nullptr : &it->second;
}

bool Kconfig::is_default(u32 i) const {
    const auto it = defaults_.find(key(i));
    return it == defaults_.end() || it->second;
}

u32 Kconfig::chosen(u32 choice) const {
    for (const u32 k : items_[choice].kids)
        if (const KcValue* v = value(k); v && v->kind == KcValue::kBool && v->b) return k;
    return ~0u;
}

std::string Kconfig::row_text(u32 i) const {
    const KcItem& it = items_[i];
    const KcValue* v = value(i);
    const bool option = it.parent != ~0u && items_[it.parent].type == "choice";
    if (it.type == "menu") return it.title;
    if (it.type == "choice") {
        const u32 c = chosen(i);
        return it.title + ": " + (c == ~0u ? std::string("(none)") : items_[c].title);
    }
    if (it.type == "bool") {
        const bool on = v && v->kind == KcValue::kBool && v->b;
        return (option ? (on ? "(\xE2\x80\xA2) " : "( ) ") : (on ? "[x] " : "[ ] ")) + it.title;
    }
    const std::string val = value_text(i);
    return it.title + ": " + (it.type == "string" && v ? "\"" + val + "\"" : val);
}

std::string Kconfig::value_text(u32 i) const {
    const KcValue* v = value(i);
    if (!v) return {};
    char b[32];
    switch (v->kind) {
        case KcValue::kInt:
            if (items_[i].type == "hex") std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v->i));
            else std::snprintf(b, sizeof b, "%lld", static_cast<long long>(v->i));
            return b;
        case KcValue::kFloat: std::snprintf(b, sizeof b, "%g", v->f); return b;
        case KcValue::kString:
            if (items_[i].type == "hex" && !v->s.starts_with("0x") && !v->s.starts_with("0X")) return "0x" + v->s;
            return v->s;
        case KcValue::kBool: return v->b ? "y" : "n";
        default: return {};
    }
}

bool Kconfig::parse(u32 i, std::string_view text, KcValue* out, std::string* why) const {
    const KcItem& it = items_[i];
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    if (it.type == "string") {
        out->kind = KcValue::kString, out->s = std::string(text);
        return true;
    }
    if (it.type == "int" || it.type == "hex") {
        int base = 10;
        if (it.type == "hex" || text.starts_with("0x") || text.starts_with("0X")) {
            base = 16;
            if (text.starts_with("0x") || text.starts_with("0X")) text.remove_prefix(2);
        }
        i64 n = 0;
        const auto r = std::from_chars(text.data(), text.data() + text.size(), n, base);
        if (text.empty() || r.ec != std::errc() || r.ptr != text.data() + text.size()) return *why = "not a number: " + std::string(text), false;
        i64 lo = it.lo, hi = it.hi;
        bool ranged = it.has_range;
        if (const auto rg = ranges_.find(key(i)); rg != ranges_.end()) lo = rg->second.first, hi = rg->second.second, ranged = true;
        if (ranged && (n < lo || n > hi)) return *why = it.title + " is " + std::to_string(lo) + " to " + std::to_string(hi), false;
        out->kind = KcValue::kInt, out->i = n;
        return true;
    }
    if (it.type == "float") {
        double d = 0;
        const auto r = std::from_chars(text.data(), text.data() + text.size(), d);
        if (text.empty() || r.ec != std::errc()) return *why = "not a number: " + std::string(text), false;
        out->kind = KcValue::kFloat, out->f = d;
        return true;
    }
    if (it.type == "bool") {
        const std::string l = lower(text);
        if (l == "y" || l == "yes" || l == "true" || l == "1" || l == "on") return out->kind = KcValue::kBool, out->b = true, true;
        if (l == "n" || l == "no" || l == "false" || l == "0" || l == "off") return out->kind = KcValue::kBool, out->b = false, true;
        return *why = "y or n", false;
    }
    return *why = it.title + " takes no value", false;
}

std::string Kconfig::set_request(u32 i, const KcValue& v) const {
    json::Writer w;
    w.begin_object();
    w.member("version", static_cast<i64>(version_));
    w.key("set").begin_object();
    w.key(key(i));
    switch (v.kind) {
        case KcValue::kBool: w.value(v.b); break;
        case KcValue::kInt: w.value(v.i); break;
        case KcValue::kFloat: w.value(v.f); break;
        case KcValue::kString: w.value(std::string_view(v.s)); break;
        default: w.null(); break;
    }
    w.end_object();
    w.end_object();
    return w.out;
}

std::string Kconfig::save_request() const { return "{\"version\":" + std::to_string(version_) + ",\"save\":null}"; }

std::vector<Kconfig::Row> Kconfig::rows(const std::set<u32>& open, std::string_view filter) const {
    std::vector<Row> out;
    const RowFilter f = row_filter(filter);
    std::vector<char> hit(items_.size(), f.empty() ? 1 : 0);
    if (!f.empty()) {
        // (What a "!word" leaves out goes with all that is in it.)
        auto let = [&](u32 i) {
            for (u32 k = i; k != ~0u; k = items_[k].parent)
                if (!f.lets({items_[k].title, items_[k].name})) return false;
            return true;
        };
        for (u32 i = 0; i < items_.size(); ++i)
            if (shown(i) && f.has_words({items_[i].title, items_[i].name}) && let(i))
                for (u32 k = i; k != ~0u && !hit[k]; k = items_[k].parent) hit[k] = 1;
    }
    std::function<void(const std::vector<u32>&, u8)> walk = [&](const std::vector<u32>& kids, u8 depth) {
        for (const u32 k : kids) {
            if (!hit[k] || !shown(k)) continue;
            out.push_back({k, depth});
            const bool is_open = f.words.empty() ? open.contains(k) : true;  // (words: opened to what has them)
            if (is_open && !items_[k].kids.empty()) walk(items_[k].kids, static_cast<u8>(depth + 1));
        }
    };
    walk(top_, 0);
    return out;
}

}  // namespace blit
