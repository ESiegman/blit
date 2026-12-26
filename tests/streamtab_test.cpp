// A device's tab (src/editor/streamtab.hpp) while its recogniser of lines
// takes its time, as the crash decoder does reading an ELF: the main thread
// has the tab's plot and frames at once, and each line is still told once.
#include <chrono>
#include <cstdio>
#include <future>
#include <memory>
#include <string>
#include <thread>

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
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("stream tab: ok\n");
    return 0;
}
