#include "kernelsql.hpp"

#include <algorithm>

#include "json.hpp"
#include "sqltext.hpp"

namespace blit {

bool is_sql_magic(std::string_view code) {
    const size_t at = code.find_first_not_of(" \t\r\n");
    if (at == std::string_view::npos || !code.substr(at).starts_with("%%sql")) return false;
    const std::string_view rest = code.substr(at + 5);
    return rest.empty() || rest[0] == '\n' || rest[0] == '\r' || rest[0] == ' ' || rest[0] == '\t';
}

bool kernel_sql_read(std::string_view code, KernelSql* out, std::string* why) {
    *out = {};
    out->code = code;
    std::string_view body = code;
    if (is_sql_magic(code)) {
        body.remove_prefix(body.find("%%sql"));
        const size_t n = body.find('\n');
        body.remove_prefix(n == std::string_view::npos ? body.size() : n + 1);
    }
    if (!sql_result_name(body, &out->as, why)) return false;
    for (const SqlStatement& s : sql_statements(body)) {
        out->statements.emplace_back(body.substr(s.from, s.to - s.from));
        for (std::string& n : sql_tables_named(out->statements.back()))
            if (std::ranges::find(out->names, n) == out->names.end()) out->names.push_back(std::move(n));
    }
    if (out->statements.empty()) return *why = "no SQL in this cell", false;
    const std::string& last = out->statements.back();
    const std::string first = sql_first_word(last);
    const bool returns = std::ranges::any_of(sql_tokens(last), [&](const SqlToken& t) {
        static constexpr std::string_view kReturning = "returning";
        return t.kind == SqlToken::kWord && std::ranges::equal(std::string_view(last).substr(t.a, t.b - t.a), kReturning, {}, [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    });
    out->changes = sql_writes(last) && !returns && first != "explain" && first != "execute" && first != "call";
    out->counts = first == "insert" || first == "update" || first == "delete" || first == "merge" || first == "copy" || first == "with";
    return true;
}

std::string sql_rows_title(std::string_view name, std::string_view code) {
    if (!name.empty()) return "SQL: " + std::string(name);
    KernelSql q;
    std::string why;
    if (!kernel_sql_read(code, &q, &why)) return "SQL";
    std::string shown = sql_shown(q.statements.back());
    std::ranges::replace_if(shown, [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
    const auto [from, to] = std::ranges::unique(shown, [](char a, char b) { return a == ' ' && b == ' '; });
    shown.erase(from, to);
    constexpr size_t kMost = 40;
    if (shown.size() <= kMost) return "SQL: " + shown;
    const size_t space = shown.rfind(' ', kMost);
    size_t end = space == std::string::npos ? kMost : space;
    while (end > 0 && (static_cast<u8>(shown[end]) & 0xC0) == 0x80) --end;
    return "SQL: " + shown.substr(0, end) + "\xE2\x80\xA6";
}

SqlHolder sql_holder(std::string_view answer) {
    SqlHolder h;
    json::Doc d;
    if (!d.parse(std::string(answer)) || !d.root()["frames"].is_object()) return h;
    h.answered = true;
    for (const json::Value f : d.root()["frames"]) h.frames[std::string(f.key())] = {static_cast<u64>(std::max(0.0, f["bytes"].number())), f["bound"].boolean()};
    for (const json::Value t : d.root()["tables"]) h.tables.emplace_back(t.str());
    for (const json::Value m : d.root()["missing"]) h.missing.emplace_back(m.str());
    return h;
}

SqlPlan sql_plan(std::span<const SqlHolder> kernels, const std::vector<std::string>& names, i64 last, i64 otherwise) {
    SqlPlan p;
    const auto n = static_cast<i64>(kernels.size());
    auto at = [&](i64 k) -> const SqlHolder& { return kernels[static_cast<size_t>(k)]; };
    auto able = [&](i64 k) { return k >= 0 && k < n && at(k).answered && at(k).missing.empty(); };
    // Where its DuckDB's own tables are: they do not leave it.
    for (i64 k = 0; k < n && p.host < 0; ++k)
        if (able(k) && std::ranges::any_of(names, [&](const std::string& x) { return std::ranges::find(at(k).tables, x) != at(k).tables.end(); })) p.host = k;
    // Where most of what it reads is (a frame of a buffer is as near everywhere).
    double most = 0;
    if (p.host < 0) {
        for (i64 k = 0; k < n; ++k) {
            if (!able(k)) continue;
            double bytes = 0;
            for (const std::string& x : names)
                if (const auto f = at(k).frames.find(x); f != at(k).frames.end() && !f->second.bound) bytes += 1 + static_cast<double>(f->second.bytes);
            if (bytes > most) most = bytes, p.host = k;
        }
    }
    if (p.host < 0 && able(last)) p.host = last;
    if (p.host < 0 && able(otherwise)) p.host = otherwise;
    for (i64 k = 0; k < n && p.host < 0; ++k)
        if (able(k)) p.host = k;
    // What the others hold of what it names, each from the kernel whose own it is.
    for (const std::string& x : names) {
        const bool table = p.host >= 0 && std::ranges::find(at(p.host).tables, x) != at(p.host).tables.end();
        if (table) continue;
        i64 from = -1;
        bool bound = true;
        for (i64 k = 0; k < n; ++k) {
            const auto f = at(k).frames.find(x);
            if (f == at(k).frames.end()) continue;
            if (from < 0 || (bound && !f->second.bound) || (bound == f->second.bound && k == p.host)) from = k, bound = f->second.bound;
        }
        if (from >= 0 && from != p.host) p.shares.push_back({static_cast<size_t>(from), x});
    }
    return p;
}

}  // namespace blit
