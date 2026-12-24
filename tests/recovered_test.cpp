// Text brought back after a crash, looked over: a file's changes accepted
// or not one by one, what is still asked counted either way, the page they
// are shown in and the way through it (changepick.hpp); and the text
// discarded, kept for a while and read again (discarded.hpp).
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "changepick.hpp"
#include "discarded.hpp"
#include "fsio.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void picks() {
    const std::string disk = "a\nb\nc\nd\ne\nf\n", kept = "a\nB\nc\nd\ne\nnew\nf\n";
    PickFile f = pick_file("p.txt", &disk, &kept);
    check("two changes", std::to_string(f.changes.size()), "2");
    bool there = false;
    check("nothing decided: the file", pick_text(f, &there), disk);
    check("or the text kept, where it is in its tab", pick_text(f, &there, true), kept);
    f.changes[0].state = PickChange::kRejected;
    check("one discarded in its tab", pick_text(f, &there, true), "a\nb\nc\nd\ne\nnew\nf\n");
    f.changes[0].state = PickChange::kAccepted;
    check("one accepted into the file", pick_text(f, &there), "a\nB\nc\nd\ne\nf\n");
    check("one still asked", std::to_string(pick_asked(f)), "1");
    check("the same: none", std::to_string(pick_file("p", &disk, &disk).changes.size()), "0");
    const std::string snap = "exports[`x`] = 1;\nb\n", snap2 = "exports[`x`] = 2;\nB\n";
    check("no snapshots' names in a file of any kind", pick_file("p", &snap, &snap2).changes[0].label, "");

    const std::string bare = "a\nb", ended = "a\nB\n";
    check("the whole file as a diff", pick_diff(pick_file("p", &bare, &ended), "p on disk", "p kept"), "--- p on disk\n+++ p kept\n@@ -1,2 +1,2 @@\n a\n-b\n\\ No newline at end of file\n+B\n");
    PickFile fresh = pick_file("new.txt", nullptr, &kept);
    check("a file not on disk: one change", std::to_string(fresh.changes.size()), "1");
    (void)pick_text(fresh, &there);
    check("discarded, there is none", there ? "there" : "none", "none");
    fresh.note = "in its tab";
    const std::vector<PickFile> files{f, fresh};
    const PickPage p = pick_page(files, {"recovered file", "Discard", "discarded", "not on disk", "", "keys"}, [](const std::string& x) { return x; });
    check("the page", p.text.substr(0, p.text.find("   ")),
          "[Accept all]  [Discard all]  2 changes to look over in 2 recovered files  \xC2\xB7 1 accepted, 0 discarded\nkeys\n\n[Accept]  [Discard]  p.txt  1 of 2 changes left\n  line 2  \xE2\x9C\x93 accepted\n  [Accept]  [Discard]  line 6\n");
    check("a file's note", p.text.find("new.txt  not on disk  in its tab\n") != std::string::npos ? "said" : p.text, "said");
    const i64 first = pick_next(files, p.rows, 0);
    check("the first still asked", std::to_string(first), "5");
    const i64 next = pick_step(p.rows, first, true);
    check("the next change is the other file's", std::to_string(p.rows[static_cast<size_t>(next)].file) + " " + std::to_string(pick_step(p.rows, next, true)), "1 -1");
    check("and back", std::to_string(pick_step(p.rows, next, false)) + " " + std::to_string(pick_step(p.rows, 4, false)), "5 -1");
}

static void kept() {
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = std::string(tmp ? tmp : "/tmp") + "/discarded texts";
    std::filesystem::remove_all(dir);
    constexpr i64 kDay = 24 * 3600, kNow = 1'800'000'000;
    std::string a, b, c, why, text;
    check("kept", discarded_keep(dir, "/w/a\tb.txt", "one\ntwo", kNow - 31 * kDay, &a, &why) ? "yes" : why, "yes");
    check("another", discarded_keep(dir, "/w/c.txt", "", kNow - 2 * kDay, &b, &why) ? "yes" : why, "yes");
    auto said = [&](i64 now) {
        std::string out;
        for (const DiscardedText& t : discarded_list(dir, now)) out += (out.empty() ? "" : " | ") + t.path + " " + std::to_string(t.size);
        return out;
    };
    check("the newest first, each with its size", said(kNow - 2 * kDay), "/w/c.txt 0 | /w/a\tb.txt 7");
    check("read as it was", discarded_read(dir, a, &text, &why) ? text : why, "one\ntwo");
    check("too old: not listed", said(kNow), "/w/c.txt 0");
    check("and gone when the next is kept", discarded_keep(dir, "/w/d.txt", "12345678", kNow, &c, &why) && fs_kind(dir + "/" + a) == 0 ? "gone" : "there", "gone");
    check("too much: the oldest go, never the new one", discarded_keep(dir, "/w/e.txt", "123456789", kNow + 1, &a, &why, 4) ? said(kNow + 1) : why, "/w/e.txt 9");
    check("a name with a line in it", discarded_keep(dir, "/w/x\ny", "z", kNow, &b, &why) ? "kept" : "not kept", "not kept");
    if (!fs_write(dir + "/other", "not blit's\n", &why)) check("written", why, "");
    check("another file there is none of them", said(kNow + 1), "/w/e.txt 9");
    check("nor read as one", discarded_read(dir, "other", &text, &why) ? text : why, "it is not one of blit's");
    discarded_drop(dir, a);
    check("dropped", said(kNow + 1), "");
    std::filesystem::remove_all(dir);
}

int main() {
    picks();
    kept();
    if (!failed) std::puts("recovered: ok");
    return failed != 0;
}
