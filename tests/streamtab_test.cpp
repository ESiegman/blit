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

int main() {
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
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("stream tab: ok\n");
    return 0;
}
