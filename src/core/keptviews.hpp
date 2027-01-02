#pragma once
// A tab as you left it: what a tab made of the file it shows (the wave
// tab's rows and markers, a table's sort and filters, a trace's window and
// folds), kept by the file and the kind of tab in blit's state (state.db's
// tab_views table, blitstate.hpp) and there when the file is opened again.
// Each kind writes its own text (waveview.hpp, tablekept.hpp,
// tracekept.hpp: JSON by names, so that what still fits a changed file
// comes back), and this only keeps it.
//
// put() returns at once: a thread of its own writes, only the newest of
// each view. get() knows what is not written yet. Gone, it has written
// what it was given.
#include <condition_variable>
#include <map>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>

#include "common.hpp"

namespace blit {

enum class KeptTab : u8 { kWaves, kTable, kTrace };

class KeptViews {
public:
    explicit KeptViews(KeptTab kind);
    ~KeptViews();
    KeptViews(const KeptViews&) = delete;
    KeptViews& operator=(const KeptViews&) = delete;

    // The view kept of `file` (its full path; another machine's with its
    // prefix), or of a `part` of it (a database's table, a workbook's
    // sheet). False: there is none, or (*why set) it could not be read.
    bool get(const std::string& file, const std::string& part, std::string* text, std::string* why);
    // Kept in place of the one before; an empty text: none is any more.
    void put(const std::string& file, const std::string& part, std::string text);
    // Why one could not be written, said once ("": all were).
    std::string trouble();

private:
    using Key = std::pair<std::string, std::string>;  // file, part
    struct Write {
        std::string text;
        u64 turn = 0;
    };
    void run(std::stop_token stop);
    const KeptTab kind_;
    std::mutex mu_;
    std::condition_variable_any cv_;
    std::map<Key, Write> writes_;  // (until they are written)
    u64 turns_ = 0;
    std::string trouble_;
    bool told_ = false;
    std::jthread writer_;  // (last: it stops first)
};

}  // namespace blit
