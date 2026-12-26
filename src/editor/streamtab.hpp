#pragma once
// What a monitor tab keeps and draws of a stream of bytes from a device: a
// terminal tab whose program is a serial port (serialtab.hpp), an RTT
// channel, a board's semihosting output (linktab.hpp). What came is kept
// as it came (the bytes, when each part of them came, and when the stream
// went and came back), and drawn from that onto the tab's Term: as text,
// each line a line whether it ends with CR LF or LF alone; with the host's
// time before each line (a column turned on and off, the times stored as
// the lines came); or as hex beside the text, the same bytes. Turning
// either on or off draws the tab again from what is kept. A log to a file,
// and a recogniser of whole lines (the crash decoder's place), go with it.
//
// Threads: the stream's reader hands bytes over (take), says when the
// stream goes (gone) and is back (back), and what it is waiting for
// (waiting); the main thread asks. All that is shared is under the tab's
// mutex, which the Term's drawing holds too, but the recogniser of lines
// (StreamScan), which has a mutex of its own and is told the lines before
// the tab's is taken.
#include <atomic>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "seqtrace.hpp"

namespace blit {

// "14:02:03.120", by the clock here; with the date first, "2026-11-23 14:02:03.120".
std::string clock_text(u64 ns, bool date);

class Term;
class StreamPlot;  // (streamplot.hpp)
class VimRegex;    // (regex.hpp)
class FrameDecoder;  // (embcheck.hpp)
struct FrameRow;

// A port's binary frames (appemb.cpp): the decoder the reader feeds what
// comes, each frame a dim line in the tab and a row kept; or, for a Lua
// decoder (blit.serial.decoder), the bytes kept for the main thread, which
// gives them to it.
struct StreamFrames {
    std::mutex mu;
    std::string name;
    std::unique_ptr<FrameDecoder> decoder;  // (null: Lua's)
    std::string pending;                    // (Lua's: what came, not yet given to it)
    std::deque<FrameRow> rows;              // the frames found, the last kKept
    u64 total = 0;                          // (every frame found since the decoder was chosen)
    static constexpr size_t kKept = 20000;
    ~StreamFrames();
};

// What Return sends: CR (a terminal's own), LF, or both.
enum class SerialReturn : u8 { kCR, kLF, kCRLF };
const char* serial_return_name(SerialReturn r);  // "CR", "LF", "CR LF"
// Text as it goes to a device: each of its line ends (LF, CR LF, CR) as Return is sent.
std::string stream_lines(std::string_view text, std::string_view ret);
bool serial_return_parse(std::string_view s, SerialReturn* r);  // "cr", "lf", "crlf", "cr lf" (any case)

// A recogniser of lines (the crash decoder's place, E7: appterm.cpp's
// StreamCrash): told each whole line the device sends (without its line
// end, escapes and all), on the reader's thread as it comes, before the
// tab's mutex is taken (so that it may take its time: read an ELF); the
// lines it adds, plain text, go after that line, dim, in the tab, what is
// kept of it, and its log. Told when the stream goes, too (a reset): what
// it was in the middle of is over. Attached with StreamTab::set_scan; with
// none, lines are not put together at all.
struct StreamScan {
    virtual ~StreamScan() = default;
    virtual void line(std::string_view text, u64 wall_ns, std::vector<std::string>* add) = 0;
    virtual void gone() {}
};
using SerialScan = StreamScan;

class StreamTab {
public:
    // A tab drawing onto `term`, whose mutex is `mu` (the TermView's).
    StreamTab(SerialReturn ret, std::mutex& mu, Term& term);
    virtual ~StreamTab();
    StreamTab(const StreamTab&) = delete;
    StreamTab& operator=(const StreamTab&) = delete;

    // ---- the main thread (each takes the mutex)

    virtual std::string title() = 0;  // the tab's name, with what it is waiting for
    virtual std::string name() = 0;   // what it is called, for a log's name: "cu.usbmodem1101", "RTT 0 Terminal"
    virtual std::string dump() = 0;   // (the tests: state, settings)
    SerialReturn return_mode();
    void set_return(SerialReturn r);
    std::string return_bytes();
    bool stamps();
    void set_stamps(bool on);  // (the tab drawn again)
    bool hex();
    void set_hex(bool on);
    // Everything that comes written to a file as well, from now: each line
    // after its date and time, or (raw) the device's own bytes and nothing
    // else, for a binary protocol; false (why) when it cannot be written.
    bool log_to(const std::string& path, std::string* why, bool raw = false);
    void log_stop();
    std::string log_path();
    // Patterns watched for: a line of the device's that one matches is lit in
    // that one's colour (those kept too), and said as it comes: at once, then
    // at most once in kWatchQuiet, with how many came meanwhile. False (why)
    // for a pattern that is none, is there already, or is one too many.
    static constexpr size_t kWatchMost = 6;
    static constexpr u64 kWatchQuiet = 5'000'000'000;  // ns
    bool watch(const std::string& pattern, std::string* why);
    void watch_stop(const std::string& pattern);
    std::vector<std::string> watched();
    std::vector<std::string> take_matches();  // the lines to say, taken once
    // What the reader has to say (a line that could not be set, a reset
    // done), each with its level for notify; taken once.
    std::vector<std::pair<std::string, int>> take_news();
    void set_scan(std::unique_ptr<StreamScan> scan);
    // The numbers in its lines plotted, from now (null: no longer); and the plot.
    void set_plot(std::shared_ptr<StreamPlot> plot);
    std::shared_ptr<StreamPlot> plot();
    // Its binary frames decoded, from now (null: no longer); and the decoder.
    void set_frames(std::shared_ptr<StreamFrames> frames);
    std::shared_ptr<StreamFrames> frames();
    // A dim line of blit's own, now (a Lua decoder's frame, a macro sent).
    void add_note(const std::string& text);
    void clear();  // what is kept and shown goes (Cmd+K), but a gap still open
    // Bytes sent to the device, at this wall-clock time (TermView::send):
    // kept with what came, for exchange.
    void sent(std::string_view bytes, u64 wall_ns);
    // The last 64 KB or so each way, as it came and went, oldest first (the
    // port as a sequence diagram).
    std::vector<SeqBytes> exchange();
    // The time bus's (timebus.hpp): the wall-clock time of the device's
    // line on the Term's line `line` (counted as copy mode counts them, from
    // the first the terminal ever had: the last line that came starting at or
    // before it), and the Term's line of the last that came at or before
    // `ns`. False when there is none on the Term.
    bool line_time(u64 line, u64* ns);
    bool time_line(u64 ns, u64* line);
    // The whole lines kept of what came, without their ends, each with the
    // wall-clock time (ns) its first byte came at.
    std::vector<std::pair<u64, std::string>> timed_lines();

    // ---- the reader's thread

    // Called when something changed that the main thread should see (the
    // TermView's wake), set before the reader starts.
    std::function<void()> told;
    int wake_fd() const { return wake_r_; }
    void poke();   // (the reader looks around: something was asked of it, or it is to stop)
    void drain();  // (the wake pipe emptied)
    // What came, at this wall-clock time: kept, logged, drawn. What the
    // Term answers the device is returned, to be sent.
    std::string take(const char* p, size_t n, u64 wall_ns);

    static u64 wall_ns();  // (now, by the wall clock: what the times are)
    static constexpr const char* kReleasedWhy = "released for flashing";  // (a gap's why, for a port let go of for a flash)

protected:
    struct Event {
        u64 at = 0;              // the place in what came: after the bytes before it
        u64 ns = 0, back = 0;    // a gap: when the stream went, and came back (0: not yet)
        u8 kind = 0;             // kGap, kNote
        std::string text;        // a gap: why; a note: its line
    };
    enum : u8 { kGap, kNote };
    struct Chunk {
        u64 at = 0, ns = 0;  // the bytes from `at` came at ns
    };

    // (Each with the mutex held.)
    // The stream went, at ns, for `why` (one dim line says so, rewritten as
    // what is waited for changes); `waiting` what the tab waits for.
    void gap_begin(const std::string& why, u64 ns, const std::string& waiting);
    // Gone while it is gone already (let go of for a flash, or its host lost
    // with it): the same gap, for that reason now.
    // And it is back: the gap's line says how long it was (true), or
    // there was no gap open and only the waiting line goes (false).
    bool gap_end(u64 ns);
    // (One gap at a time, always the last event: what is noted while it is
    // open, or comes late, goes before it.)
    bool gap_open() const { return !events_.empty() && events_.back().kind == kGap && !events_.back().back; }
    // The last event's line, a gap's, with what is waited for ("" when the
    // last is no gap).
    std::string last_gap_text(const std::string& waiting) const;
    void status(const std::string& text);  // (the last line, rewritten as what is waited for changes)
    void status_end(const std::string& last);  // (and that line made `last`, or taken away: "")
    std::string gap_text(const Event& e, const std::string& waiting = {}) const;
    // A dim line of blit's own among what came (above a waiting line, or a
    // gap still open, which stays the last), kept with it and logged: drawn
    // again with it.
    void note(const std::string& text, u64 ns);
    // What the reader has to say, for notify.
    void say(std::string text, int level) { news_.emplace_back(std::move(text), level); }
    // Bytes kept and drawn as take()'s are, but neither looked at by the
    // recogniser nor logged (a stream drawn again from records of its own:
    // defmt's, with a level filter).
    void take_quiet(const char* p, size_t n, u64 ns);
    // The kept bytes and events dropped, and the Term emptied (a filter
    // changed: what is kept is made again by the caller).
    void forget();
    // (The tests' dumps: how much is kept, the gaps among it, the log's path.)
    size_t kept_bytes() const { return bytes_.size(); }
    u64 taken_total() const { return base_ + bytes_.size(); }  // (all that has come since the tab opened: the benchmarks')
    size_t gap_count() const;
    const std::string& log_file() const { return log_path_; }
    bool log_is_raw() const { return log_raw_; }
    std::string watch_sum() const;  // " watches ERROR(2)", or ""
    // A stream whose text is not what came from the device (decoded here):
    // it gives the raw log what did itself, as it comes.
    bool raw_apart_ = false;
    void log_raw(const char* p, size_t n);
    bool stamps_on() const { return stamps_; }
    bool hex_on() const { return hex_; }
    SerialReturn ret_now() const { return ret_; }

    std::mutex& mu_;
    Term& term_;
    std::vector<std::pair<std::string, int>> news_;

private:
    void keep(const char* p, size_t n, u64 ns);
    void trim();
    void render(const char* p, size_t n, u64 ns);
    void draw(const char* p, size_t n, u64 ns);
    void watch_line(u64 ns);  // (a line ended: matched, lit, and said if it is new)
    void render_text(const char* p, size_t n, u64 ns);
    void render_hex(const char* p, size_t n, u64 ns);
    void hex_end_row();
    void end_line();  // (the drawing at the start of a line)
    void line_begins(u64 ns);  // (a device's line starts here: its Term line kept, for the time bus)
    void stamp(u64 ns);
    void dim_line(const std::string& text, bool open);
    void rebuild();
    void log_bytes(const char* p, size_t n, u64 ns);
    void log_line(const std::string& text, u64 ns);
    void scan_lines(const char* p, size_t n, u64 ns, StreamPlot* plot);  // (scan_mu_: into notes_)

    int wake_r_ = -1, wake_w_ = -1;
    SerialReturn ret_ = SerialReturn::kCR;
    bool stamps_ = false, hex_ = false;

    // What came, kept: the bytes (`base_` is the place of the first, in all
    // that came since the tab opened), when each part came, and the gaps
    // and notes, all in order of place.
    std::string bytes_;
    u64 base_ = 0;
    std::deque<Chunk> chunks_;
    std::deque<Event> events_;
    // Both ways, for exchange(): the last kExchangeMost bytes.
    static constexpr size_t kExchangeMost = 64u << 10;
    std::deque<SeqBytes> exchange_;
    size_t exchange_bytes_ = 0;
    void exchange_add(bool out, std::string_view bytes, u64 ns);

    // Drawing: at the start of a line; the last byte drawn a CR; the hex
    // row being filled (its place, its time, its bytes so far).
    bool line_start_ = true, after_cr_ = false;
    std::string utf8_open_;  // (text mode: a character's first bytes, the rest to come)
    u64 render_at_ = 0;
    std::deque<std::pair<u64, u64>> line_rows_;  // each device line's first Term line (as copy mode counts), and when it came
    bool hex_open_ = false;
    std::string hex_row_;
    size_t hex_n_ = 16;  // (the bytes in the row being filled: 16, or 8 where the tab is too narrow for 16)
    std::string scratch_;
    // The status line on the tab's last row while the stream is down: the
    // row it starts on, counted as the Term counts lines (~0: none).
    // The open gap and the waiting line taken away while something is drawn
    // before them, and put back after it.
    struct Aside {
        std::optional<Event> gap;
        std::string line;
    };
    Aside set_aside();
    void put_back(Aside a);
    std::string status_text_;  // (the waiting line's, while there is one)
    u64 status_row_ = ~0ull;

    FILE* log_ = nullptr;
    std::string log_path_;
    bool log_line_start_ = true;
    bool log_raw_ = false;

    struct Watch {
        std::string pattern;
        std::shared_ptr<const VimRegex> re;
        u32 mark = 1;            // (its colour: TermCell::mark)
        u64 lines = 0;           // (matched since it was asked for)
        u64 said = 0, more = 0;  // when it was last said, and the lines since that were not
    };
    std::vector<Watch> watches_;
    std::string watch_line_;      // what has come of the line being drawn (its first kWatchLine)
    static constexpr size_t kWatchLine = 16u << 10;
    bool watch_begins_ = true;    // (the next line drawn is its first)
    u64 watch_row_ = 0;           // the Term's line it starts on
    bool watch_new_ = false;      // (what is drawn has just come: it is said)
    std::vector<std::string> matches_;

    // The recogniser, and the line it is to be told once it ends: the
    // reader's, under their own mutex (set from the main thread), never
    // under the tab's. The lines it added to a piece of what came, each
    // after which byte of it (the reader's).
    std::mutex scan_mu_;
    std::unique_ptr<StreamScan> scan_;
    // The plot and the frames' decoder, under a mutex held only to take or
    // change them: the main thread asks for them at every wake, and the
    // recogniser may be reading a crash dump's ELF meanwhile, for seconds
    // over ssh, with its own held.
    std::mutex kept_mu_;
    std::shared_ptr<StreamPlot> plot_;
    std::shared_ptr<StreamFrames> frames_;
    std::string scan_line_;
    std::vector<std::string> scan_add_;
    std::vector<std::pair<size_t, std::string>> notes_;

protected:
    // A gone stream's: the recogniser told (a line cut short by it is none,
    // a dump it was in is over). Without the tab's mutex.
    void scan_gone();
};

}  // namespace blit
