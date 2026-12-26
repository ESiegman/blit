// A board's stream as a tab (linktab.hpp): a file a tool writes, replaced as
// it starts again, whose last lines still come; SystemView's packets counted
// in the tab's one line, which is not what a log keeps, and kept with no
// hole in them; a channel found to be SystemView's only later; SWO's packets
// logged as they are, not the text made of them.
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

#include "fsio.hpp"
#include "linktab.hpp"
#include "scratch.hpp"
#include "term.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// What the tab's log has, once `last` is in it (10 s at most).
static std::string logged(const std::string& path, const std::string& last) {
    std::string text;
    for (int i = 0; i < 1000 && text.find(last) == std::string::npos; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        text.clear();
        (void)fs_read(path, &text);
    }
    return text;
}

int main() {
    std::string name = scratch_name("blit-linktab-XXXXXX");
    if (!::mkdtemp(name.data())) return std::printf("FAIL: no temporary folder\n"), 1;
    const std::string out = name + "/out.txt", fresh = name + "/fresh.txt", log = name + "/log.txt";
    std::string why;
    {
        std::ofstream(out) << "one\n";
        std::mutex mu;
        Term term(80, 24);
        LinkSpec spec;
        spec.plan.kind = "semihosting", spec.plan.name = "Board output", spec.plan.file = out;
        LinkTab tab(spec, SerialReturn{}, mu, term);
        check("a log", tab.log_to(log, &why) ? "yes" : why, "yes");
        tab.start();
        check("the file as it is", logged(log, "one").find("one") != std::string::npos ? "came" : "did not", "came");
        for (int i = 0; i < 5; ++i) {  // (its last line, and at once another file in its place)
            const std::string n = std::to_string(i);
            std::ofstream(fresh) << "first " << n << "\n";
            std::ofstream(out, std::ios::app) << "last " << n << "\n";
            ::rename(fresh.c_str(), out.c_str());
            const std::string text = logged(log, "first " + n);
            check("replaced: its last line, then the new one's", text.find("last " + n) < text.find("first " + n) ? "both" : text, "both");
        }
    }
    {
        std::mutex mu;
        Term term(80, 24);
        LinkSpec spec;
        spec.pushed = true;
        spec.plan.kind = "rtt", spec.plan.name = "RTT 1", spec.plan.channel = 1;
        LinkTab tab(spec, SerialReturn{}, mu, term);
        check("a log of it", tab.log_to(log + "2", &why) ? "yes" : why, "yes");
        tab.start();
        tab.push("words\n");
        StreamPlan later = spec.plan;
        later.sysview = true;
        tab.retarget(later);
        check("a channel found to be SystemView's later", tab.sysview() ? "is" : "is not", "is");
        const std::string packets(4096, '\0');
        for (int i = 0; i < 3; ++i) tab.push(packets);
        tab.log_stop();
        const std::string text = logged(log + "2", "words");
        check("what the tab says of its packets is not in the log", text.find("SystemView") == std::string::npos ? "no" : text, "no");
        check("they are kept", std::to_string(tab.sysview_bytes().size()), std::to_string(3 * packets.size()));
        const std::string much(200u << 20, '\0');
        tab.push(much);
        const size_t kept = tab.sysview_bytes().size();
        tab.push(much);  // (more than is kept)
        tab.push(packets);
        check("none kept after the first left out", std::to_string(tab.sysview_bytes().size() - kept), "0");
    }
    {
        std::mutex mu;
        Term term(80, 24);
        LinkSpec spec;
        spec.pushed = true;
        spec.plan.kind = "swo", spec.plan.name = "SWO";
        LinkTab tab(spec, SerialReturn{}, mu, term);
        check("a log of SWO's own bytes", tab.log_to(log + "3", &why, true) ? "yes" : why, "yes");
        tab.start();
        const std::string packets("\x01h\x01i\x01\n", 6);  // (stimulus port 0, a byte each)
        tab.push(packets);
        tab.log_stop();
        check("the text made of them is the tab's", term.row_text(0), "hi");
        check("the packets are the log's", logged(log + "3", packets) == packets ? "yes" : "no", "yes");
    }
    ::unlink(out.c_str()), ::unlink(log.c_str()), ::unlink((log + "2").c_str()), ::unlink((log + "3").c_str());
    ::rmdir(name.c_str());
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("link tab: ok\n");
    return 0;
}
