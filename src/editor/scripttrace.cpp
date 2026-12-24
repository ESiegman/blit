#include "scripttrace.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace blit {

ScriptTrace::Row* ScriptTrace::find(u64 id) {
    for (size_t i = rows_.size(); i-- > 0 && rows_[i].id >= id;)
        if (rows_[i].id == id) return &rows_[i];
    return nullptr;
}

ScriptTrace::Row& ScriptTrace::add(std::string_view event, std::string_view about, i64 at) {
    Row r;
    r.id = next_++, r.at = at;
    r.event = event, r.about = about;
    r.depth = static_cast<u32>(std::ranges::count_if(open_, [](const Open& o) { return o.id != 0; }));
    rows_.push_back(std::move(r));
    if (rows_.size() > kMost) rows_.pop_front(), ++let_go_;
    ++gen_;
    return rows_.back();
}

void ScriptTrace::begin(std::string_view event, std::string_view about, i64 at, u64 doc) {
    const u64 id = paused || (doc && doc == tab) ? 0 : add(event, about, at).id;
    open_.push_back({id, calls_});
}

void ScriptTrace::end() {
    if (open_.empty()) return;
    const Open o = open_.back();
    open_.pop_back();
    Row* const r = o.id ? find(o.id) : nullptr;
    if (!r) return;
    r->handled = !r->hooks.empty();
    ++gen_;
    if (r == &rows_.back()) fold();
}

void ScriptTrace::call(Hook hook, std::string_view what, i64 at) {
    if (calls_) --calls_;
    if (!open_.empty() && open_.back().calls == calls_) {  // (called for the event itself)
        if (Row* const r = open_.back().id ? find(open_.back().id) : nullptr) r->hooks.push_back(std::move(hook)), ++gen_;
        return;
    }
    if (paused || calls_) return;  // (a function another one called through blit: in that one's time)
    add(what, {}, at).hooks.push_back(std::move(hook));
    fold();
}

void ScriptTrace::fold() {
    if (rows_.size() < 2) return;
    Row& b = rows_.back();
    Row& a = rows_[rows_.size() - 2];
    if (a.event != b.event || a.about != b.about || a.depth != b.depth || a.hooks.size() != b.hooks.size()) return;
    for (const Open& o : open_)
        if (o.id == a.id) return;
    for (size_t i = 0; i < a.hooks.size(); ++i)
        if (a.hooks[i].path != b.hooks[i].path || a.hooks[i].line != b.hooks[i].line) return;
    for (size_t i = 0; i < a.hooks.size(); ++i) a.hooks[i].ns += b.hooks[i].ns, a.hooks[i].failed += b.hooks[i].failed;
    a.times += b.times, a.at = b.at;
    rows_.pop_back();
    ++gen_;
}

void ScriptTrace::clear() {
    rows_.clear();
    let_go_ = 0;
    for (Open& o : open_) o.id = 0;
    ++gen_;
}

std::string trace_time(u64 ns) {
    char b[32];
    const auto n = static_cast<double>(ns);
    if (ns < 1000) std::snprintf(b, sizeof b, "%u ns", static_cast<unsigned>(ns));
    else if (ns < 9'950) std::snprintf(b, sizeof b, "%.1f \xC2\xB5s", n / 1e3);
    else if (ns < 999'500) std::snprintf(b, sizeof b, "%.0f \xC2\xB5s", n / 1e3);
    else if (ns < 999'500'000) std::snprintf(b, sizeof b, "%.*f ms", ns < 99'950'000 ? 2 : 0, n / 1e6);
    else std::snprintf(b, sizeof b, "%.2f s", n / 1e9);
    return b;
}

void scripttrace_text(ViewText* out, std::vector<ScriptTraceLine>* lines, const ScriptTrace& trace, bool handled_only) {
    lines->clear();
    const auto end = [&](ScriptTraceLine l = {}) { out->end(), lines->push_back(l); };
    const std::deque<ScriptTrace::Row>& rows = trace.rows();
    u64 all = 0;
    for (const ScriptTrace::Row& r : rows) all += r.depth ? 0 : r.ns();
    out->put("Script events", 3);
    out->put(" \xC2\xB7 " + std::to_string(rows.size()) + (rows.size() == 1 ? " row" : " rows") + (trace.let_go() ? " (" + std::to_string(trace.let_go()) + " before them let go)" : std::string()) +
             " \xC2\xB7 " + trace_time(all) + " in scripts" + (trace.paused ? " \xC2\xB7 paused" : ""));
    end();
    out->put("Enter: the function \xC2\xB7 h: hide what ran nothing, or show it \xC2\xB7 p: pause \xC2\xB7 c: clear", 4);
    end(), end();
    bool any = false;
    size_t place = 0;
    for (const ScriptTrace::Row& r : rows)
        for (const ScriptTrace::Hook& h : r.hooks) place = std::max(place, h.place.size() + (h.line ? 1 + std::to_string(h.line).size() : 0));
    place = std::min<size_t>(place, 48);
    for (size_t i = 0; i < rows.size(); ++i) {
        const ScriptTrace::Row& r = rows[i];
        if (handled_only && r.hooks.empty()) continue;
        any = true;
        const auto row = static_cast<i64>(i);
        const std::time_t s = static_cast<std::time_t>(r.at / 1000);
        std::tm tm{};
        ::localtime_r(&s, &tm);
        char at[40];
        std::snprintf(at, sizeof at, "%02d:%02d:%02d.%03d  ", tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(r.at % 1000));
        out->put(at, 4);
        out->put(std::string(r.depth * 2, ' '));
        out->put(r.event, r.hooks.empty() ? 4 : 0);
        if (!r.about.empty()) out->put("  " + r.about, 4);
        if (r.times > 1) out->put("  \xC3\x97" + std::to_string(r.times), 3);
        if (r.hooks.empty()) out->put("  nothing ran", 4);
        else if (r.hooks.size() > 1) out->put("  " + trace_time(r.ns()));
        end({row, -1});
        for (size_t k = 0; k < r.hooks.size(); ++k) {
            const ScriptTrace::Hook& h = r.hooks[k];
            out->put(std::string(16 + r.depth * 2, ' '));
            out->right(trace_time(h.ns), 9);
            out->put("  ");
            out->left(h.place + (h.line ? ":" + std::to_string(h.line) : std::string()), h.owner.empty() ? 0 : place + 2, 3);
            if (!h.owner.empty()) out->put(h.owner, 4);
            if (h.failed) out->put(h.failed == r.times ? "  failed" : "  failed " + std::to_string(h.failed) + " of " + std::to_string(r.times) + " times", 5);
            end({row, static_cast<i64>(k)});
        }
    }
    if (!any) {
        out->put(handled_only && !rows.empty() ? "No script ran for any of them" : "Nothing yet: what happens in the window from here on is written here, with the scripts' functions that ran for it", 4);
        end();
    }
}

}  // namespace blit
