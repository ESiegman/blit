#pragma once
// A structured log's rows as a table (logtable.hpp reads its lines): the
// time, the time since the row before, the level and the message first, then
// each field that lines have. Lines are put in on one thread (LogRows) and
// seen by others as a table that never changes (LogTable), the next one
// sharing all but the last rows of the one before it, so a log of a million
// lines is followed without being copied. The values are kept as text in
// parts of some thousands of rows: about what the lines take as a file.
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "logtable.hpp"
#include "table.hpp"

namespace blit {

// Some rows, one after another. Written by LogRows, then never changed.
struct LogPart {
    static constexpr u32 kNone = ~0u;  // (a name that is no column's)
    struct Text {
        u32 at = 0, size = 0;  // (in `text`)
    };
    struct Row {
        i64 at = 0;    // LogEntry's
        u64 line = 0;  // the same
        u32 first = 0;  // its first field
        Text time, message;
        u8 level = 0;
        LogClock clock = kLogNoClock;
        bool json = false;
    };
    struct Field {
        u32 name = 0;  // (of `names`)
        Text value;
        bool number = false, taken = false;
    };
    struct Name {
        std::string key;
        u32 col = kNone;
    };
    std::string text;
    std::vector<Row> rows;
    std::vector<Field> fields;
    std::vector<Name> names;

    std::string_view of(const Text& t) const { return std::string_view(text).substr(t.at, t.size); }
    std::pair<const Field*, const Field*> fields_of(size_t row) const {
        return {fields.data() + rows[row].first, fields.data() + (row + 1 < rows.size() ? rows[row + 1].first : fields.size())};
    }
    size_t bytes() const { return text.size() + rows.size() * sizeof(Row) + fields.size() * sizeof(Field); }
};

class LogTable final : public TableSource {
public:
    enum Column : u32 { kTime, kSince, kLevel, kMessage, kFields };

    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return count_; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;  // (since: in seconds)
    std::string kind() const override { return "log"; }
    u64 number(u64 r) const override;  // (its line in the file, from 0)
    u64 id(u64 r) const override { return gone_ + r; }
    u64 gone() const override { return gone_; }
    std::string shown(u64 r, u32 c) const override;
    CellTone tone(u64 r, u32 c) const override;
    bool keeps_width(u32 c) const override { return c < kFields && !(lines_ && c == kMessage); }
    bool keeps_indent(u32 c) const override { return lines_ && c == kMessage; }
    By by(u32 c) const override;
    bool number_of(u64 r, u32 c, CellNumber* out) const override;
    // The log's filter (log_filter_takes), of a row's every field, in a column or not.
    bool whole_rows() const override { return true; }
    std::string filter_hint() const override;
    bool filter_read(std::string_view typed, TableFilter* out, std::string* why) const override;
    void passing(const std::vector<TableFilter>& filters, u64 from, u64 to, std::vector<u32>* out, const std::stop_token& stop) const override;
    bool by_neighbours() const override { return !zero_; }
    std::shared_ptr<TableSource> among(std::shared_ptr<const std::vector<u32>> rows) const override;

    // A row as it was read.
    void entry(u64 r, LogEntry* e) const;
    // The time of each row counted from this one's, not from the row before it.
    std::shared_ptr<LogTable> from(const LogEntry& zero) const;
    // Only rows of these levels and more serious ones, as the tab's filter of its own.
    static TableFilter levels(u8 least);

    // The columns on show until others are asked for: the most common
    // fields, not those that say the same in every row (`same`) or too much
    // for a column. With `named`: those (by log_field's names).
    std::vector<bool> hidden(const std::vector<std::string>& named) const;
    const std::vector<LogField>& same() const { return same_; }
    bool has(std::string_view name) const;  // (a field of that name is a column)
    std::string column_names(const std::vector<bool>& hidden) const;  // the fields not hidden, by a space
    const std::string& day() const { return day_; }  // the day all the times are of, which those shown then leave out (empty: several, or none said)
    u64 json() const { return json_; }  // how many lines that are JSON there have been

private:
    friend class LogRows;
    struct Part {
        u64 first = 0;
        std::shared_ptr<const LogPart> rows;
    };
    const LogPart& part(u64 r, size_t* in) const;
    bool gap(u64 r, i64* ns) const;

    std::vector<TableColumn> cols_;
    std::vector<u64> times_, bytes_;  // (of each field's column: how many rows have it, their text)
    std::vector<LogField> same_;
    std::vector<Part> parts_;
    u64 count_ = 0, gone_ = 0, json_ = 0;
    bool timed_ = false;  // (a row with a time has come)
    bool lines_ = false;  // (LogRows::lines)
    std::string day_;
    std::shared_ptr<const std::vector<u32>> among_;
    std::shared_ptr<const LogEntry> zero_;
};

class LogRows {
public:
    // The most rows and bytes kept: past either the oldest go, some
    // thousands at a time.
    LogRows(u64 rows, u64 bytes) : most_rows_(rows), most_bytes_(bytes) {}
    void most(u64 rows, u64 bytes) { most_rows_ = rows, most_bytes_ = bytes; }
    // The messages are a program's lines as it wrote them: shown indented as
    // they were, and cut where the fields after them have no room.
    void lines() { lines_ = true; }
    void add(const LogEntry& e);
    u64 seen() const { return seen_; }  // all that ever came
    // The rows now.
    std::shared_ptr<LogTable> table();

private:
    static constexpr size_t kPartRows = 16384, kPartBytes = size_t{32} << 20, kSmallPart = 4096;
    static constexpr size_t kColumnsMost = 200;  // (fields past these are in the filter and in the entry whole, not in a column)
    struct Seen {
        std::string name;
        u8 kinds = 0;  // 1 whole numbers, 2 numbers, 4 text
        u64 times = 0, bytes = 0;
        LogField first;
        bool same = true;
    };
    u32 name_of(std::string_view key);
    u32 column_of(std::string_view key);
    void close();

    u64 most_rows_, most_bytes_;
    LogPart open_;
    std::unordered_map<std::string, u32> names_;  // (open_'s)
    std::unordered_map<std::string, u32> columns_;
    std::vector<Seen> seen_cols_;
    std::vector<LogTable::Part> parts_;
    u64 seen_ = 0, json_ = 0, gone_ = 0, bytes_ = 0;
    bool timed_ = false, lines_ = false;
    std::string day_;
};

}  // namespace blit
