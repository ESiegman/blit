#pragma once
// Numbers of one type kept as their bytes, one after another, for a script
// and for blit at once (blit.buffer): what a script fills and works on is
// what a plot reads, with no copy between them. A reader (a plot's thread)
// takes a NumSpan, which holds the numbers as they are then; a script that
// writes after that writes to numbers of its own, copied at that first
// write and not before, so neither ever waits for the other or sees half a
// change. A NumTable shows buffers as a table's columns (table.hpp).
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "table.hpp"

namespace blit {

enum class NumType : u8 { kF64, kF32, kI8, kI16, kI32, kI64, kU8, kU16, kU32, kU64 };
size_t num_size(NumType t);  // a number's bytes
const char* num_name(NumType t);  // "f64", "i16"
bool num_type(std::string_view name, NumType* out);
constexpr bool num_whole(NumType t) { return t != NumType::kF64 && t != NumType::kF32; }

// The i-th number at `bytes` (this machine's byte order), as a double.
double num_at(const char* bytes, NumType t, size_t i);
// As a whole number (kU64's past the largest i64 wrap round, as Lua's do).
i64 num_whole_at(const char* bytes, NumType t, size_t i);
// Put there: false when the type cannot hold it (300 in a u8, 1.5 in any whole one).
bool num_put(char* bytes, NumType t, size_t i, double v);
bool num_put(char* bytes, NumType t, size_t i, i64 v);
// As text: a whole number's digits, or the shortest that reads back the same.
std::string num_text(const char* bytes, NumType t, size_t i);

// Numbers as a reader holds them: some of a buffer's, unchanged for as long
// as this is kept. For any thread.
class NumSpan {
public:
    NumSpan() = default;
    size_t size() const { return n_; }
    NumType type() const { return type_; }
    const char* data() const { return at_; }
    double number(size_t i) const { return type_ == NumType::kF64 ? f64(i) : num_at(at_, type_, i); }
    std::string text(size_t i) const { return num_text(at_, type_, i); }
    NumSpan part(size_t from, size_t n) const;  // (cut to what there is)

private:
    friend class NumBuf;
    double f64(size_t i) const {
        double v;
        __builtin_memcpy(&v, at_ + i * sizeof v, sizeof v);
        return v;
    }
    std::shared_ptr<const void> held_;  // (the bytes, and that they are being read)
    const char* at_ = nullptr;
    size_t n_ = 0;
    NumType type_ = NumType::kF64;
};

class NumBuf {
public:
    explicit NumBuf(NumType t, size_t n = 0);  // n zeros
    NumBuf(NumType t, std::string bytes);      // these bytes (taken, not copied; a part of a number at the end left out)
    NumBuf(const NumBuf&) = delete;
    NumBuf& operator=(const NumBuf&) = delete;

    NumType type() const { return type_; }
    size_t size() const { return data_->bytes.size() / num_size(type_); }
    const char* data() const { return data_->bytes.data(); }
    // To be written: a copy is made first if a span reads them. (All of
    // these are for the one thread the buffer is worked on from.)
    char* write();
    void resize(size_t n);  // (zeros at the end, if it grows)
    void reserve(size_t n);
    size_t room() const { return data_->bytes.capacity() / num_size(type_); }
    NumSpan span(size_t from = 0, size_t n = ~size_t{0}) const;
    bool read_now() const { return data_->readers.load(std::memory_order_acquire) > 0; }  // whether a span holds them

    // The bytes every buffer holds now, those only a span still reads too.
    static u64 held() { return held_.load(std::memory_order_relaxed); }

private:
    struct Data {
        std::string bytes;
        std::atomic<u32> readers{0};
        u64 counted = 0;
        void count();  // (after its room changed)
        ~Data();
    };
    void own();
    std::shared_ptr<Data> data_;
    NumType type_;
    static std::atomic<u64> held_;
};

// Figures of a run of numbers; those that are not numbers (NaN) left out.
struct NumFigures {
    u64 count = 0;
    double min = 0, max = 0, mean = 0, sd = 0, sum = 0;
};
NumFigures num_figures(const char* bytes, NumType t, size_t from, size_t n);

// Buffers as a table: each column a span, or evenly spaced numbers. As many
// rows as the longest; a shorter one's last rows are empty.
struct NumColumn {
    std::string name;
    NumSpan span;
    bool even = false;  // start, start + step, ... in place of the span
    double start = 0, step = 1;
};

class NumTable final : public TableSource {
public:
    explicit NumTable(std::vector<NumColumn> cols);
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return rows_; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    static constexpr std::string_view kKind = "buffers";  // (no other source's: what tells one)
    std::string kind() const override { return std::string(kKind); }
    const NumColumn& column(size_t c) const { return from_[c]; }

private:
    std::vector<NumColumn> from_;
    std::vector<TableColumn> cols_;
    u64 rows_ = 0;
};

}  // namespace blit
