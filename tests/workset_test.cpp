// The working sets of two blits on one repository (workset.hpp): each writes
// what it has with what the other wrote meanwhile.
#include <cstdio>
#include <string>

#include "workset.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// One blit: what it has, and what it last wrote, as appworkset.cpp keeps them.
struct One {
    WorkSets sets, was_ours, was_file;
    explicit One(const WorkSets& file) : sets(file), was_ours(file), was_file(file) {}
    void save(WorkSets* file) {
        *file = was_file = workset_merge(was_ours, was_file, sets, *file);
        was_ours = sets;
    }
};

static std::string said(const WorkSets& sets) {
    std::string out;
    for (const auto& [branch, files] : sets) {
        out += branch + ":";
        for (const WorkFile& f : files) {
            out += " " + f.path;
            for (size_t i = 0; i < f.lines.size(); ++i) out += (i ? "," : "@") + std::to_string(f.lines[i]);
        }
        out += ";";
    }
    return out;
}

int main() {
    WorkSets file;
    workset_visit(file["main"], "old.c", 3, 10);
    One a(file), b(file);
    workset_visit(a.sets["main"], "a.c", 5, 20);
    a.save(&file);
    workset_visit(b.sets["main"], "b.c", 7, 30);
    workset_visit(b.sets["side"], "s.c", 1, 31);
    b.save(&file);
    check("both blits' visits kept", said(file), "main: b.c@7 a.c@5 old.c@3;side: s.c@1;");
    workset_visit(a.sets["main"], "a.c", 100, 40);
    a.save(&file);
    check("and again, the latest first", said(file), "main: a.c@100,5 b.c@7 old.c@3;side: s.c@1;");
    workset_visit(b.sets["main"], "a.c", 300, 50);
    b.save(&file);
    check("one file in both: its places of both", said(file), "main: a.c@300,100,5 b.c@7 old.c@3;side: s.c@1;");
    a.sets.erase("main");
    a.save(&file);
    check("forgotten in one: what the other added stays", said(file), "main: a.c@300,100,5 b.c@7;side: s.c@1;");
    b.save(&file);
    check("and what was forgotten does not come back", said(file), "main: a.c@300,100,5 b.c@7;side: s.c@1;");
    workset_visit(b.sets["main"], "old.c", 9, 60);
    b.save(&file);
    check("unless it is visited again", said(file), "main: old.c@9 a.c@300,100,5 b.c@7;side: s.c@1;");
    for (int i = 0; i < 60; ++i) workset_visit((i % 2 ? a : b).sets["many"], "f" + std::to_string(i), 1, 100 + i);
    a.save(&file), b.save(&file);
    check("at most as many as for one", std::to_string(file["many"].size()) + " " + file["many"].front().path + " " + file["many"].back().path, "40 f59 f20");
    check("as text and back", workset_text(workset_parse(workset_text(file))), workset_text(file));

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("workset: ok\n");
    return 0;
}
