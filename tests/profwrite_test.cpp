// A profile written for other viewers (profwrite.hpp): speedscope's JSON and
// collapsed stacks, each as its format has it.
#include <cstdio>
#include <string>
#include <vector>

#include "json.hpp"
#include "profile.hpp"
#include "profwrite.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

using Frame = Profile::Frame;

// Speedscope's, as "NAME unit end: outer>inner=weight ...", a profile a line.
static std::string shown(const std::string& text) {
    json::Doc doc;
    if (!doc.parse(text)) return "not JSON";
    const json::Value root = doc.root();
    std::vector<std::string> frames;
    for (const json::Value f : root["shared"]["frames"])
        frames.push_back(std::string(f["name"].str()) + (f["file"].exists() ? "@" + std::string(f["file"].str()) + ":" + std::to_string(f["line"].integer()) : std::string()));
    std::string out;
    for (const json::Value p : root["profiles"]) {
        out += std::string(p["type"].str()) + " " + std::string(p["name"].str()) + " " + std::string(p["unit"].str()) + " " + std::to_string(p["startValue"].integer()) + ".." + std::to_string(p["endValue"].integer()) + ":";
        if (p["samples"].size() != p["weights"].size()) out += " (counts differ)";
        for (size_t i = 0; i < p["samples"].size(); ++i) {
            out += " ";
            std::string stack;
            for (const json::Value f : p["samples"].at(i)) stack += (stack.empty() ? "" : ">") + frames.at(static_cast<size_t>(f.integer()));
            out += stack + "=" + std::to_string(p["weights"].at(i).integer());
        }
        out += "\n";
    }
    return out;
}

int main() {
    const Frame main_{"main", "app", "/p/a.c", 3}, work{"work", "app", "/p/a.c", 9}, odd{"get<[u8; 4]>", "libx", "", 0};
    const std::vector<Frame> in_work = {work, main_}, in_odd = {odd, work, main_}, in_main = {main_};

    Profile p;
    p.program = "/p/build/app", p.args = "4", p.unit = "ns";
    p.add(in_work, 10, 1, "one", 0.0);
    p.add(in_work, 5, 1, "one", 0.1);
    p.add(in_odd, 7, 1, "one", 0.2);
    p.add(in_work, 1, 1, "one", 0.3);
    p.add(in_main, 40, 2, "two", 0.3);
    p.finish();
    const std::string json = profile_speedscope(p);
    check("a thread each, the heaviest first; samples in the order they came, the same place in a row one", shown(json),
          "sampled two nanoseconds 0..40: main@/p/a.c:3=40\n"
          "sampled one nanoseconds 0..23: main@/p/a.c:3>work@/p/a.c:9=15 main@/p/a.c:3>work@/p/a.c:9>get<[u8; 4]>=7 main@/p/a.c:3>work@/p/a.c:9=1\n");
    json::Doc doc;
    doc.parse(json);
    check("the schema it says it is, and its name", std::string(doc.root()["$schema"].str()) + " " + std::string(doc.root()["name"].str()), "https://www.speedscope.app/file-format-schema.json app 4");
    check("collapsed: every thread's together, a ; in a name not one between frames", profile_collapsed(p), "main 40\nmain;work 16\nmain;work;get<[u8: 4]> 7\n");
    check("by the file's name", profile_exported(p, "/x/a.speedscope.json") == json ? "speedscope" : "?", "speedscope");
    check("and any other", profile_exported(p, "/x/a.folded"), profile_collapsed(p));

    // Samples with no times: the call tree's places.
    Profile q;
    q.unit = "bytes";
    q.add(in_odd, 7, 1, "one"), q.add(in_work, 10, 1, "one"), q.add(in_work, 5, 1, "one");
    q.finish();
    check("no times known: the tree, nothing lost", shown(profile_speedscope(q)),
          "sampled one bytes 0..22: main@/p/a.c:3>work@/p/a.c:9=15 main@/p/a.c:3>work@/p/a.c:9>get<[u8; 4]>=7\n");
    Profile none;
    none.finish();
    check("an empty one is still a file", shown(profile_speedscope(none)).starts_with("not") ? "bad" : "read", "read");
    if (!failed) std::printf("profwrite: all passed\n");
    return failed != 0;
}
