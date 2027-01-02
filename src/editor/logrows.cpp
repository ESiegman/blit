#include "logrows.hpp"

#include <algorithm>
#include <functional>
#include <iterator>
#include <utility>

#include "fieldfilter.hpp"

namespace blit {

namespace {

constexpr i64 kSecond = 1'000'000'000;

// Nanoseconds as seconds, to the last digit: "0.25", "-1.000000001".
std::string seconds(i64 ns) {
    const u64 n = ns < 0 ? 0 - static_cast<u64>(ns) : static_cast<u64>(ns);
    std::string s = (ns < 0 ? "-" : "") + std::to_string(n / kSecond);
    if (const u64 rest = n % kSecond) {
        std::string f = std::to_string(rest);
        f.insert(0, 9 - f.size(), '0');
        while (f.back() == '0') f.pop_back();
        s += "." + f;
    }
    return s;
}

// Whether a name means a field, as log_field has it.
bool names(std::string_view name, std::string_view key) {
    return key == name || (key.size() > name.size() && key.ends_with(name) && key[key.size() - name.size() - 1] == '.');
}

}  // namespace

// ---------------------------------------------------------------- the table

const LogPart& LogTable::part(u64 r, size_t* in) const {
    const auto at = std::ranges::upper_bound(parts_, r, {}, &Part::first) - 1;
    *in = static_cast<size_t>(r - at->first);
    return *at->rows;
}

u64 LogTable::number(u64 r) const {
    size_t i = 0;
    const u64 line = part(r, &i).rows[i].line;
    return line ? line - 1 : r;
}

// The time from the row before (or the one counted from) to this one.
bool LogTable::gap(u64 r, i64* ns) const {
    size_t i = 0;
    const LogPart::Row& to = part(r, &i).rows[i];
    if (to.clock == kLogNoClock) return false;
    if (zero_) return log_between(zero_->at, zero_->clock, to.at, to.clock, ns);
    // (a row with no time is passed over)
    size_t at = among_ ? static_cast<size_t>(std::ranges::lower_bound(*among_, static_cast<u32>(r)) - among_->begin()) : static_cast<size_t>(r);
    while (at-- > 0) {
        const LogPart& p = part(among_ ? (*among_)[at] : at, &i);
        if (const LogPart::Row& from = p.rows[i]; from.clock != kLogNoClock) return log_between(from.at, from.clock, to.at, to.clock, ns);
    }
    return false;
}

std::string LogTable::cell(u64 r, u32 c) const {
    size_t i = 0;
    const LogPart& p = part(r, &i);
    const LogPart::Row& row = p.rows[i];
    switch (c) {
        case kTime: return std::string(p.of(row.time));
        case kSince: {
            i64 ns = 0;
            return gap(r, &ns) ? seconds(ns) : std::string();
        }
        case kLevel: return log_level_name(row.level);
        case kMessage: return std::string(p.of(row.message));
        default: break;
    }
    for (auto [f, end] = p.fields_of(i); f != end; ++f)
        if (!f->taken && p.names[f->name].col == c) return std::string(p.of(f->value));
    return {};
}

void LogTable::row(u64 r, std::vector<std::string>& out) const {
    out.resize(cols_.size());
    for (u32 c = 0; c < std::min<size_t>(kFields, out.size()); ++c) out[c] = cell(r, c);
    for (size_t c = kFields; c < out.size(); ++c) out[c].clear();
    size_t i = 0;
    const LogPart& p = part(r, &i);
    for (auto [f, end] = p.fields_of(i); f != end; ++f)
        if (const u32 c = p.names[f->name].col; !f->taken && c < out.size() && out[c].empty()) out[c] = p.of(f->value);
}

std::string LogTable::shown(u64 r, u32 c) const {
    i64 ns = 0;
    if (c == kSince) return gap(r, &ns) ? log_gap_text(ns) : std::string();
    std::string s = cell(r, c);
    if (c == kTime && !day_.empty() && s.starts_with(day_)) s.erase(0, day_.size() + 1);
    return s;
}

CellTone LogTable::tone(u64 r, u32 c) const {
    size_t i = 0;
    const u8 level = part(r, &i).rows[i].level;
    if (level == kLogDebug) return CellTone::kQuiet;
    if (c == kTime) return CellTone::kQuiet;
    if (c != kLevel && c != kMessage) return CellTone::kPlain;
    return level <= kLogError ? CellTone::kBad : level == kLogWarning ? CellTone::kWarning : c == kLevel ? CellTone::kQuiet : CellTone::kPlain;
}

TableSource::By LogTable::by(u32 c) const { return c == kTime ? By::kTime : c == kLevel ? By::kNumber : TableSource::by(c); }

bool LogTable::number_of(u64 r, u32 c, CellNumber* out) const {
    size_t i = 0;
    if (c == kTime || c == kLevel) {  // (a level by how serious it is, whatever its word)
        const LogPart::Row& row = part(r, &i).rows[i];
        if (c == kTime && row.clock == kLogNoClock) return false;
        const i64 n = c == kTime ? row.at : kLogDebug - static_cast<i64>(row.level);
        out->v = static_cast<double>(n), out->rest = n - static_cast<i64>(out->v);
        return true;
    }
    return TableSource::number_of(r, c, out);
}

std::string LogTable::filter_hint() const { return "a text, or fields: status>=500 and not path~^/api, level>=warning"; }

bool LogTable::filter_read(std::string_view typed, TableFilter* out, std::string* why) const {
    LogFilter f;
    if (!log_filter_read(typed, &f, why)) return false;
    *out = {};
    out->col = TableFilter::kRows;
    out->text = std::string(typed);
    out->tree = std::make_shared<const FieldFilter>(std::move(f));
    return true;
}

TableFilter LogTable::levels(u8 least) {
    const std::string text = std::string(">= ") + log_level_name(least);
    LogFilter f;
    std::string why;
    TableFilter t;
    if (log_filter_read("level " + text, &f, &why)) t.tree = std::make_shared<const FieldFilter>(std::move(f));
    t.col = kLevel, t.text = text, t.kept = true;
    return t;
}

void LogTable::passing(const std::vector<TableFilter>& filters, u64 from, u64 to, std::vector<u32>* out, const std::stop_token& stop) const {
    LogEntry e;
    for (u64 r = from; r < to; ++r) {
        if ((r & 0x3FFF) == 0 && stop.stop_requested()) return;
        entry(r, &e);
        // (one of a column alone, as another table's are: of its cell)
        if (std::ranges::all_of(filters, [&](const TableFilter& f) { return f.col == TableFilter::kRows || f.kept ? f.tree && log_filter_takes(*f.tree, e) : f.pass(cell(r, f.col)); })) out->push_back(static_cast<u32>(r));
    }
}

std::shared_ptr<TableSource> LogTable::among(std::shared_ptr<const std::vector<u32>> rows) const {
    auto t = std::make_shared<LogTable>(*this);
    t->among_ = std::move(rows);
    return t;
}

std::shared_ptr<LogTable> LogTable::from(const LogEntry& zero) const {
    auto t = std::make_shared<LogTable>(*this);
    t->zero_ = std::make_shared<const LogEntry>(zero);
    return t;
}

// (Into an entry used before, whose texts then need no room of their own.)
void LogTable::entry(u64 r, LogEntry* e) const {
    size_t i = 0;
    const LogPart& p = part(r, &i);
    const LogPart::Row& row = p.rows[i];
    e->time = p.of(row.time), e->message = p.of(row.message);
    e->level = row.level, e->line = row.line, e->at = row.at, e->clock = row.clock, e->json = row.json;
    const auto [first, end] = p.fields_of(i);
    e->fields.resize(static_cast<size_t>(end - first));
    for (size_t k = 0; k < e->fields.size(); ++k) {
        LogField& f = e->fields[k];
        f.key = p.names[first[k].name].key, f.value = p.of(first[k].value);
        f.number = first[k].number, f.taken = first[k].taken;
    }
}

std::vector<bool> LogTable::hidden(const std::vector<std::string>& named) const {
    constexpr size_t kMost = 6, kWide = 32;
    std::vector<bool> out(cols_.size(), true);
    out[kLevel] = out[kMessage] = false;
    out[kTime] = out[kSince] = !timed_;
    if (!named.empty()) {
        for (const std::string& n : named) {  // (the field of that very name, else the first that ends with it)
            size_t at = cols_.size();
            for (size_t c = kFields; c < cols_.size() && (at == cols_.size() || cols_[at].name != n); ++c)
                if (cols_[c].name == n || (at == cols_.size() && names(n, cols_[c].name))) at = c;
            if (at < cols_.size()) out[at] = false;
        }
        return out;
    }
    std::vector<size_t> fit;
    for (size_t k = 0; k < times_.size(); ++k)
        if (times_[k] && times_[k] * 10 >= json_ && bytes_[k] <= times_[k] * kWide && !std::ranges::contains(same_, cols_[kFields + k].name, &LogField::key)) fit.push_back(k);
    std::ranges::stable_sort(fit, std::greater<>(), [&](size_t k) { return times_[k]; });
    if (fit.size() > kMost) fit.resize(kMost);
    for (const size_t k : fit) out[kFields + k] = false;
    return out;
}

bool LogTable::has(std::string_view name) const {
    return std::ranges::any_of(cols_.begin() + kFields, cols_.end(), [&](const TableColumn& c) { return names(name, c.name); });
}

std::string LogTable::column_names(const std::vector<bool>& hidden) const {
    std::string s;
    for (size_t c = kFields; c < cols_.size() && c < hidden.size(); ++c)
        if (!hidden[c]) s += (s.empty() ? "" : " ") + cols_[c].name;
    return s;
}

// ---------------------------------------------------------------- put in

u32 LogRows::column_of(std::string_view key) {
    const auto it = columns_.find(std::string(key));
    if (it != columns_.end()) return it->second;
    if (seen_cols_.size() >= kColumnsMost) return LogPart::kNone;
    const u32 col = LogTable::kFields + static_cast<u32>(seen_cols_.size());
    seen_cols_.push_back({.name = std::string(key), .first = {}});
    columns_.emplace(std::string(key), col);
    return col;
}

u32 LogRows::name_of(std::string_view key) {
    const auto [it, fresh] = names_.try_emplace(std::string(key), static_cast<u32>(open_.names.size()));
    if (fresh) open_.names.push_back({std::string(key), LogPart::kNone});
    return it->second;
}

void LogRows::add(const LogEntry& e) {
    if (open_.rows.size() >= kPartRows || open_.text.size() >= kPartBytes) close();
    LogPart& p = open_;
    const auto put = [&p](std::string_view s) {
        const LogPart::Text t{static_cast<u32>(p.text.size()), static_cast<u32>(s.size())};
        p.text += s;
        return t;
    };
    LogPart::Row row{.at = e.at, .line = e.line, .first = static_cast<u32>(p.fields.size()), .time = {}, .message = {}, .level = e.level, .clock = e.clock, .json = e.json};
    bool time = false, message = false;
    for (const LogField& f : e.fields) {
        LogPart::Field to{.name = name_of(f.key), .value = put(f.value), .number = f.number, .taken = f.taken};
        // (The time and message are fields already: not kept twice.)
        if (f.taken && !time && f.value == e.time) row.time = to.value, time = true;
        else if (f.taken && !message && f.value == e.message) row.message = to.value, message = true;
        if (!f.taken) {
            LogPart::Name& n = p.names[to.name];
            if (n.col == LogPart::kNone) n.col = column_of(f.key);
            if (n.col != LogPart::kNone) {
                Seen& s = seen_cols_[n.col - LogTable::kFields];
                if (!s.times++) s.first = f;
                s.bytes += f.value.size();
                s.same = s.same && f.value == s.first.value;
                if (f.number) s.kinds |= f.value.find_first_of(".eE") == std::string::npos ? 1 : 2;
                else if (f.value != "null") s.kinds |= 4;
            }
        }
        p.fields.push_back(to);
    }
    if (!time) row.time = put(e.time);
    if (!message) row.message = put(e.message);
    p.rows.push_back(row);
    if (e.clock != kLogNoClock) {
        const std::string_view day = e.clock == kLogEpoch && e.time.size() > 11 ? std::string_view(e.time).substr(0, 10) : std::string_view();
        if (!timed_) day_ = day;
        else if (day != day_) day_.clear();
        timed_ = true;
    }
    json_ += e.json, ++seen_;
}

// The rows put in since the last part was closed, made one; with the last
// one's where it is small, so that rows that come a few at a time make few
// parts. Then the oldest let go of, where there are as many without them
// (or too much text).
void LogRows::close() {
    if (open_.rows.empty()) return;
    LogPart made = std::exchange(open_, {});
    names_.clear();
    if (!parts_.empty() && parts_.back().rows->rows.size() < kSmallPart && parts_.back().rows->rows.size() + made.rows.size() <= kPartRows && parts_.back().rows->text.size() + made.text.size() <= kPartBytes) {
        LogPart both = *parts_.back().rows;
        const u32 text = static_cast<u32>(both.text.size()), fields = static_cast<u32>(both.fields.size());
        std::unordered_map<std::string_view, u32> had;
        for (u32 i = 0; i < both.names.size(); ++i) had.emplace(both.names[i].key, i);
        std::vector<u32> name;
        std::vector<LogPart::Name> fresh;
        for (const LogPart::Name& n : made.names) {
            const auto it = had.find(n.key);
            if (it == had.end()) name.push_back(static_cast<u32>(both.names.size() + fresh.size())), fresh.push_back(n);
            else name.push_back(it->second);
        }
        for (size_t i = 0; i < made.names.size(); ++i)  // (one that was only ever taken, and is a column by now)
            if (name[i] < both.names.size() && both.names[name[i]].col == LogPart::kNone) both.names[name[i]].col = made.names[i].col;
        both.names.insert(both.names.end(), std::make_move_iterator(fresh.begin()), std::make_move_iterator(fresh.end()));
        both.text += made.text;
        for (LogPart::Row r : made.rows) r.first += fields, r.time.at += text, r.message.at += text, both.rows.push_back(r);
        for (LogPart::Field f : made.fields) f.name = name[f.name], f.value.at += text, both.fields.push_back(f);
        bytes_ -= parts_.back().rows->bytes();
        made = std::move(both);
        const u64 first = parts_.back().first;
        parts_.pop_back();
        bytes_ += made.bytes();
        parts_.push_back({first, std::make_shared<const LogPart>(std::move(made))});
    } else {
        const u64 first = parts_.empty() ? 0 : parts_.back().first + parts_.back().rows->rows.size();
        bytes_ += made.bytes();
        parts_.push_back({first, std::make_shared<const LogPart>(std::move(made))});
    }
    size_t drop = 0;
    u64 rows = parts_.back().first + parts_.back().rows->rows.size(), went = 0;
    while (drop + 1 < parts_.size() && (rows - went - parts_[drop].rows->rows.size() >= most_rows_ || bytes_ > most_bytes_)) {
        bytes_ -= parts_[drop].rows->bytes();
        went += parts_[drop].rows->rows.size();
        ++drop;
    }
    if (!drop) return;
    parts_.erase(parts_.begin(), parts_.begin() + static_cast<std::ptrdiff_t>(drop));
    for (LogTable::Part& p : parts_) p.first -= went;
    gone_ += went;
}

std::shared_ptr<LogTable> LogRows::table() {
    close();
    auto t = std::make_shared<LogTable>();
    t->parts_ = parts_;
    t->count_ = parts_.empty() ? 0 : parts_.back().first + parts_.back().rows->rows.size();
    t->gone_ = gone_, t->json_ = json_, t->timed_ = timed_, t->lines_ = lines_, t->day_ = day_;
    t->cols_ = {{"time", ColType::kText, 0}, {"since", ColType::kFloat, 0}, {"level", ColType::kText, 0}, {"message", ColType::kText, 0}};
    for (const Seen& s : seen_cols_) {
        t->cols_.push_back({s.name, s.kinds == 1 ? ColType::kInt : s.kinds && s.kinds < 4 ? ColType::kFloat : ColType::kText, 0});
        t->times_.push_back(s.times), t->bytes_.push_back(s.bytes);
        if (s.same && s.times == json_ && json_ > 2) t->same_.push_back(s.first);
    }
    return t;
}

}  // namespace blit
