#include "logpoints.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kMark = "[blit#";

std::string leaf_line(const LogBook::Point& p, const std::string& root) {
    const std::string shown = !root.empty() && p.path.starts_with(root + "/") ? p.path.substr(root.size() + 1) : p.path.substr(p.path.rfind('/') + 1);
    return shown + ":" + std::to_string(p.line);
}

}  // namespace

std::string log_mark(u32 id, std::string_view message) { return std::string(kMark) + std::to_string(id) + "]" + std::string(message); }

std::vector<LogSaid> log_take(std::string* output) {
    std::vector<LogSaid> out;
    if (output->find(kMark) == std::string::npos) return out;
    std::string plain;
    size_t p = 0;
    while (p < output->size()) {
        const size_t at = output->find(kMark, p);
        size_t d = at == std::string::npos ? at : at + kMark.size();
        u32 id = 0;
        while (d < output->size() && (*output)[d] >= '0' && (*output)[d] <= '9') id = id * 10 + static_cast<u32>((*output)[d++] - '0');
        const std::string before = output->substr(p, at == std::string::npos ? at : at - p);
        plain += before;
        if (!out.empty()) out.back().text += before;
        if (at == std::string::npos) break;
        if (d < output->size() && (*output)[d] == ']' && id) {
            out.push_back({id, {}});
            p = d + 1;
        } else {  // (a program's own words)
            plain += kMark;
            if (!out.empty()) out.back().text += kMark;
            p = at + kMark.size();
        }
    }
    for (LogSaid& s : out)
        while (!s.text.empty() && (s.text.back() == '\n' || s.text.back() == '\r')) s.text.pop_back();
    *output = std::move(plain);
    return out;
}

LogMessage log_message(std::string_view message) {
    LogMessage m;
    m.between.emplace_back();
    for (size_t i = 0; i < message.size(); ++i) {
        size_t end = i, depth = 0;
        if (message[i] == '{')
            for (; end < message.size(); ++end) {
                depth += message[end] == '{';
                if (message[end] == '}' && --depth == 0) break;
            }
        if (message[i] != '{' || end >= message.size()) {
            m.between.back() += message[i];
            continue;
        }
        m.exprs.emplace_back(str_trim(message.substr(i + 1, end - i - 1)));
        m.between.emplace_back();
        i = end;
    }
    return m;
}

bool log_values(const LogMessage& m, std::string_view said, std::vector<std::string>* out) {
    out->clear();
    if (!said.starts_with(m.between[0]) || !said.ends_with(m.between.back()) || said.size() < m.between[0].size() + (m.exprs.empty() ? 0 : m.between.back().size())) return false;
    if (m.exprs.empty()) return said.size() == m.between[0].size();
    std::string_view rest = said.substr(m.between[0].size());
    rest.remove_suffix(m.between.back().size());
    for (size_t i = 0; i + 1 < m.exprs.size(); ++i) {
        const size_t at = m.between[i + 1].empty() ? rest.size() : rest.find(m.between[i + 1]);
        if (at == std::string_view::npos) return false;
        out->emplace_back(rest.substr(0, at));
        rest.remove_prefix(at + m.between[i + 1].size());
    }
    out->emplace_back(rest);
    return true;
}

bool log_number(std::string_view value, double* out) {
    value = str_trim(value);
    if (value.starts_with("(")) {  // (its type first, as lldb's command line has it)
        const size_t close = value.find(") ");
        if (close == std::string_view::npos) return false;
        value = str_trim(value.substr(close + 2));
    }
    if (value == "true" || value == "True" || value == "YES") return *out = 1, true;
    if (value == "false" || value == "False" || value == "NO") return *out = 0, true;
    const std::string s(value);
    char* end = nullptr;
    *out = std::strtod(s.c_str(), &end);
    // (A character's code has the character after it; a pointer's address, what it points at.)
    return end != s.c_str() && (*end == 0 || *end == ' ') && !std::isspace(static_cast<unsigned char>(s[0]));
}

u32 LogBook::point(const std::string& path, u32 line, const std::string& message) {
    for (const auto& [id, p] : points_)
        if (p.line == line && p.path == path && p.message == message) return id;
    const u32 id = points_.empty() ? 1 : points_.rbegin()->first + 1;
    points_[id] = {id, path, message, line, log_message(message), 0};
    return id;
}

const LogBook::Point* LogBook::of(u32 id) const {
    const auto p = points_.find(id);
    return p == points_.end() ? nullptr : &p->second;
}

void LogBook::add(const LogSaid& said, u64 now_ns) {
    const auto p = points_.find(said.id);
    if (p == points_.end()) return;
    if (hits_.empty()) first_ns_ = now_ns;
    Hit h{said.id, hits_.empty() ? 1 : hits_.back().n + 1, static_cast<double>(now_ns - first_ns_) / 1e9, said.text, {}};
    std::vector<std::string> values;
    log_values(p->second.parts, said.text, &values);
    for (size_t i = 0; i < p->second.parts.exprs.size(); ++i) {
        double v = 0;
        h.numbers.push_back(i < values.size() && log_number(values[i], &v) ? v : std::nan(""));
    }
    for (char& c : h.text)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    hits_.push_back(std::move(h));
    if (hits_.size() > kMost) hits_.pop_front();
    ++p->second.hits, ++count_;
}

void LogBook::clear() {
    hits_.clear();
    for (auto& [id, p] : points_) p.hits = 0;
    ++count_;
}

std::vector<LogBook::Column> LogBook::columns() const {
    std::vector<Column> out(1);
    out[0].name = "hit";
    for (const Hit& h : hits_) out[0].values.push_back(static_cast<double>(h.n));
    for (const auto& [id, p] : points_)
        for (size_t e = 0; e < p.parts.exprs.size(); ++e) {
            Column c{p.parts.exprs[e], std::vector<double>(hits_.size(), std::nan(""))};
            size_t last = hits_.size();
            for (size_t r = 0; r < hits_.size(); ++r) {
                if (hits_[r].id != id || std::isnan(hits_[r].numbers[e])) continue;
                const double v = hits_[r].numbers[e];
                c.values[r] = v;
                for (size_t k = last + 1; last < hits_.size() && k < r; ++k)
                    if (hits_[k].id != id) c.values[k] = c.values[last] + (v - c.values[last]) * static_cast<double>(k - last) / static_cast<double>(r - last);
                last = r;
            }
            if (last == hits_.size()) continue;  // (never a number)
            if (std::ranges::any_of(points_, [&](const auto& o) { return o.first != id && o.second.hits && std::ranges::contains(o.second.parts.exprs, c.name); })) c.name += " (" + leaf_line(p, {}) + ")";
            out.push_back(std::move(c));
        }
    return out;
}

void log_text(ViewText* out, std::vector<i64>* line_hit, const LogBook& book, const std::string& root, u32 only, size_t rows) {
    line_hit->clear();
    const auto end = [&](i64 hit) { out->end(), line_hit->push_back(hit); };
    const std::deque<LogBook::Hit>& hits = book.hits();
    const LogBook::Point* const one = only ? book.of(only) : nullptr;
    const u64 all = one ? one->hits : hits.empty() ? 0 : hits.back().n;
    out->put("Log points", 3);
    out->put(" \xC2\xB7 " + std::to_string(all) + (all == 1 ? " hit" : " hits") + (one ? " at " + leaf_line(*one, root) + " alone" : ""));
    end(-1);
    out->put("Enter: its line \xC2\xB7 o: this log point alone, or all \xC2\xB7 p: plot the numbers \xC2\xB7 c: clear", 4);
    end(-1), end(-1);
    if (hits.empty()) {
        out->put("Nothing logged yet. \"Add a logpoint\xE2\x80\xA6\" on a line: its message is said here each time the line is reached, {x} for x's value", 4);
        return end(-1);
    }
    std::vector<size_t> shown;
    for (size_t i = hits.size(); i-- > 0 && shown.size() < rows;)
        if (!only || hits[i].id == only) shown.push_back(i);
    std::ranges::reverse(shown);
    if (shown.size() < all) {
        out->put("(the last " + std::to_string(shown.size()) + ")", 4);
        end(-1);
    }
    size_t place = 0;
    for (const size_t i : shown)
        if (const LogBook::Point* p = book.of(hits[i].id)) place = std::max(place, leaf_line(*p, root).size());
    for (const size_t i : shown) {
        const LogBook::Hit& h = hits[i];
        const LogBook::Point* p = book.of(h.id);
        char at[32];
        std::snprintf(at, sizeof at, "%.3f", h.at);
        out->right(at, 9, 4);
        out->put("  ");
        out->left(p ? leaf_line(*p, root) : std::string(), place + 2, 4);
        out->put(h.text);
        end(static_cast<i64>(i));
    }
}

}  // namespace blit
