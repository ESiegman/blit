// A device's tab (src/editor/streamtab.hpp) while its recogniser of lines
// takes its time, as the crash decoder does reading an ELF: the main thread
// has the tab's plot and frames at once, and each line is still told once;
// lines watched for, lit and said; a log of the bytes as they came.
#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <string>
#include <thread>

#include <unistd.h>

#include "scratch.hpp"
#include "streamplot.hpp"
#include "streamtab.hpp"
#include "term.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

struct Tab : StreamTab {
    using StreamTab::StreamTab;
    using StreamTab::gap_begin;
    using StreamTab::gap_end;
    using StreamTab::gap_open;
    using StreamTab::note;
    using StreamTab::watch_sum;
    std::string title() override { return "t"; }
    std::string name() override { return "t"; }
    std::string dump() override { return {}; }
};

// Waits in its first line until it is let go on.
struct Slow : StreamScan {
    std::promise<void> in;
    std::shared_future<void> go;
    std::string* told;
    bool first = true;
    Slow(std::shared_future<void> g, std::string* t) : go(std::move(g)), told(t) {}
    void line(std::string_view text, u64, std::vector<std::string>*) override {
        *told += std::string(text) + "|";
        if (std::exchange(first, false)) in.set_value(), go.wait();
    }
};

// The Term's rows with something on them, joined by |, a gap's times left out.
static std::string shown(const Term& t) {
    std::string out;
    for (u32 r = 0; r < t.rows(); ++r) {
        std::string s = t.row_text(r);
        while (!s.empty() && s.back() == ' ') s.pop_back();
        if (s.starts_with("[gone")) s = s.starts_with("[gone at") ? "[gone at" + s.substr(s.find(" (")) : "[gone from .. to";
        if (!s.empty()) out += (out.empty() ? "" : "|") + s;
    }
    return out;
}

// How the Term's rows are lit: each row's marks, from its first cell to the last that is not blank, one digit for all of it.
static std::string lit(const Term& t) {
    std::string out;
    for (u32 r = 0; r < t.rows(); ++r) {
        std::string row;
        for (u32 c = 0; c < t.cols(); ++c)
            if (const TermCell& at = t.at(r, c); at.cp != ' ')
                if (const char m = static_cast<char>('0' + at.mark()); row.empty() || row.back() != m) row += m;
        if (!row.empty()) out += (out.empty() ? "" : "|") + row;
    }
    return out;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : "|") + s;
    return out;
}

static void take(StreamTab& tab, std::string_view s, u64 ns) { tab.take(s.data(), s.size(), ns); }

// Lines watched for: lit as they come and those already there, however they
// are cut up and drawn, and said, no more than one in 5 s.
static void watched() {
    constexpr u64 kS = 1'000'000'000;
    std::mutex m;
    Term t(40, 12);
    Tab tab(SerialReturn{}, m, t);
    std::string why;
    take(tab, "boot\r\nerror: old\r\n", kS);
    check("a pattern", tab.watch("error", &why) ? "yes" : why, "yes");
    check("a line there already is lit", lit(t), "0|1");
    check("but not said", joined(tab.take_matches()), "");
    check("the same again", tab.watch("error", &why) ? "yes" : why, "Watched for already: error");
    check("one that is none", tab.watch("a\\(", &why) ? "yes" : "no", "no");
    check("one that could hold the stream up", tab.watch("\\(a\\)\\1", &why) ? "yes" : why, "Look-around and back-references are not looked for in a stream (they can hold it up)");
    check("a second", tab.watch("^temp \\d\\+", &why) ? "yes" : why, "yes");
    take(tab, "ok\r\nan ER", 10 * kS);
    check("part of a line: not yet", lit(t), "0|1|0|0");
    take(tab, "ROR here\r\ntemp 41\r\nthe temp 42\r\n", 11 * kS);
    check("the line it ends, in that pattern's colour", lit(t), "0|1|0|1|2|0");
    check("each said, any case", joined(tab.take_matches()), "an ERROR here|temp 41");
    check("once", joined(tab.take_matches()), "");
    take(tab, "error 2\r\nerror 3\r\n", 12 * kS);
    check("more within 5 s: lit alone", joined(tab.take_matches()) + lit(t), "0|1|0|1|2|0|1|1");
    take(tab, "\x1b[31mer\x1b[1mror\x1b[0m 4\r\n", 17 * kS);
    check("then said again, colours within it looked past", joined(tab.take_matches()), "error 4 (2 more since the last said)");
    check("counted from when it was asked for", tab.watch_sum(), " watches error(4), ^temp \\d\\+(1)");
    tab.set_stamps(true);
    check("times before the lines: lit the same", lit(t), "0|1|0|1|2|0|1|1|1");
    tab.set_stamps(false);
    check("none of it said twice", joined(tab.take_matches()), "");
    tab.watch_stop("error");
    check("stopped: its lines as they were", lit(t), "0|0|0|0|2|0|0|0|0");
    for (const char* p : {"a1", "a2", "a3", "a4", "a5"}) (void)tab.watch(p, &why);
    check("six at most", tab.watch("a6", &why) ? "yes" : why, "The tab watches for 6 patterns already: stop one first");
    check("each in a colour of its own", joined(tab.watched()), "^temp \\d\\+|a1|a2|a3|a4|a5");
    // A line longer than the screen is wide, and one past what is looked at.
    take(tab, "a1 " + std::string(60, 'x') + "\r\n", 30 * kS);
    check("a wrapped line: every row of it", lit(t).ends_with("|1|1") ? "yes" : lit(t), "yes");
    tab.take_matches();
    take(tab, std::string(100'000, 'y') + "a2\r\nplain\r\n", 31 * kS);
    check("a very long line: its start alone is looked at", joined(tab.take_matches()), "");
}

// A log of the raw bytes: what came, and nothing else.
static void raw_log(const std::string& dir) {
    std::mutex m;
    Term t(40, 12);
    Tab tab(SerialReturn{}, m, t);
    std::string why, all;
    for (int i = 0; i < 256; ++i) all += static_cast<char>(i);
    const std::string path = dir + "/raw.bin";
    take(tab, "before", 1);
    check("a raw log", tab.log_to(path, &why, true) ? "yes" : why, "yes");
    take(tab, all.substr(0, 100), 2);
    tab.gap_begin("hung up", 3, "");
    tab.gap_end(4);
    tab.note("a note", 5);
    tab.set_hex(true);
    take(tab, all.substr(100), 6);
    tab.log_stop();
    take(tab, "after", 7);
    std::ifstream f(path, std::ios::binary);
    const std::string got((std::istreambuf_iterator<char>(f)), {});
    check("the device's bytes, all of them, and nothing else", got == all ? "yes" : std::to_string(got.size()) + " bytes", "yes");
}

// A note while the stream is gone goes above the waiting line, and the gap still ends.
static void note_in_a_gap() {
    std::mutex mu;
    Term term(80, 24);
    Tab tab(SerialReturn{}, mu, term);
    tab.take("one\n", 4, 1'000'000'000);
    {
        std::lock_guard lock(mu);
        tab.gap_begin("unplugged", 2'000'000'000, "waiting for X");
    }
    tab.add_note("stopped sending ping");
    check("the waiting line stays", shown(term), "one|stopped sending ping|[gone at (unplugged); waiting for X]");
    tab.set_stamps(true), tab.set_stamps(false);
    check("drawn again, the same", shown(term), "one|stopped sending ping|[gone at (unplugged)]");
    {
        std::lock_guard lock(mu);
        check("still open", tab.gap_open() ? "yes" : "no", "yes");
        check("closed as it comes back", tab.gap_end(3'000'000'000) ? "yes" : "no", "yes");
    }
    tab.take("two\n", 4, 4'000'000'000);
    check("its end is said", shown(term), "one|stopped sending ping|[gone from .. to|two");
}

// The device draws earlier rows again (from the middle of a line, so the first
// has no beginning of its own): each line after it has its new time.
static void rows_drawn_again() {
    std::mutex mu;
    Term term(80, 24);
    Tab tab(SerialReturn{}, mu, term);
    const auto take = [&](const std::string& s, u64 ns) { tab.take(s.data(), s.size(), ns); };
    take("a\n", 1), take("b\n", 2), take("c\n", 3);
    take("\x1b[3A", 4);
    take("A\n", 5), take("B\n", 6);
    u64 at = 0;
    tab.line_time(1, &at);
    check("a line drawn again", std::to_string(at), "6");
    take("C\n", 7), take("d\n", 8);
    std::string got;
    for (u64 line = 0; line < 4; ++line) {
        u64 ns = 0;
        tab.line_time(line, &ns);
        got += std::to_string(ns) + " ";
    }
    check("each line's time", got, "1 6 7 8 ");
}

int main() {
    note_in_a_gap();
    rows_drawn_again();
    check("a text's line ends as Return is sent", stream_lines("a\nb\r\nc\rd\r\n", "\r"), "a\rb\rc\rd\r");
    std::mutex mu;
    Term term(80, 24);
    Tab tab(SerialReturn{}, mu, term);
    std::promise<void> go;
    std::string told;
    auto scan = std::make_unique<Slow>(go.get_future().share(), &told);
    std::future<void> busy = scan->in.get_future();
    tab.set_scan(std::move(scan));
    tab.set_plot(std::make_shared<StreamPlot>("/dev/null", "t"));
    std::jthread reader([&] {
        const std::string came = "Guru Meditation\nx=1\nhalf";
        tab.take(came.data(), came.size(), 1);
        tab.take(" a line\n", 8, 2);
    });
    busy.wait();
    {
        std::future<bool> asked = std::async(std::launch::async, [&] {
            const bool has = tab.plot() != nullptr && tab.frames() == nullptr;
            tab.set_frames(nullptr);
            return has;
        });
        const bool at_once = asked.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
        go.set_value();  // (else the future's end waits for good)
        check("the plot, while the recogniser is busy", at_once ? asked.get() ? "had" : "another" : "waited", "had");
    }
    reader.join();
    check("each line told once, one that came in two whole", told, "Guru Meditation|x=1|half a line|");
    // One gap at a time: gone, a note, then let go of for a flash while it is
    // gone, what the port still had sent told of late, and back.
    struct Gaps : Tab {
        using Tab::Tab;
        using StreamTab::gap_begin;
        using StreamTab::gap_count;
        using StreamTab::gap_end;
        using StreamTab::gap_open;
        using StreamTab::last_gap_text;
        using StreamTab::note;
    };
    {
        std::mutex m;
        Term t(100, 24);
        Gaps g(SerialReturn{}, m, t);
        const auto shown = [&] {
            std::string out;
            for (int r = 0; r < 8; ++r)
                if (std::string l = t.row_text(r); !l.empty()) out += l.substr(0, l.find(" at ")).substr(0, l.find(" from ")) + "|";
            return out;
        };
        g.take("boot\r\n", 6, 1'000'000'000);
        g.gap_begin("hung up", 2'000'000'000, "waiting for X");
        g.note("[a macro was sent]", 2'100'000'000);
        check("a note while it is gone: above the waiting line", shown(), "boot|[a macro was sent]|[gone|");
        check("still gone after a note", g.gap_open() && g.last_gap_text("").starts_with("[gone") ? "yes" : "no", "yes");
        g.gap_begin(StreamTab::kReleasedWhy, 3'000'000'000, "");
        check("let go of while it is gone: one gap", std::to_string(g.gap_count()) + " " + shown(), "1 boot|[a macro was sent]|[released for flashing|");
        g.take("late\r\n", 6, 3'100'000'000);
        check("what comes late: before the gap", shown(), "boot|[a macro was sent]|late|[released for flashing|");
        const bool closed = g.gap_end(4'000'000'000);
        check("back: the gap closed", std::string(closed ? "yes " : "no ") + (g.gap_open() ? "open " : "") + std::to_string(g.gap_count()) + " " + shown(),
              "yes 1 boot|[a macro was sent]|late|[released for flashing|");
        check("for the whole time it was gone", t.row_text(3).find(", 2") != std::string::npos ? "yes" : t.row_text(3), "yes");
        g.set_hex(true), g.set_hex(false);
        check("drawn again the same", shown(), "boot|[a macro was sent]|late|[released for flashing|");
        g.gap_begin("hung up", 5'000'000'000, "");
        check("gone again: another gap", std::to_string(g.gap_count()), "2");
    }
    watched();
    std::string dir = scratch_name("blit-streamtab-XXXXXX");
    if (!::mkdtemp(dir.data())) return std::printf("FAIL: no temporary folder\n"), 1;
    raw_log(dir);
    ::unlink((dir + "/raw.bin").c_str()), ::rmdir(dir.c_str());
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("stream tab: ok\n");
    return 0;
}
