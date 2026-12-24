// Conflicts read from a file's markers (conflictread.hpp): git's three
// styles, longer markers, an ancestor with a conflict in it, CRLF, markers
// that do not close, and a file edited since git wrote it.
#include <cstdio>
#include <string>

#include "conflictread.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string part(const std::vector<std::string>& ls, u32 a, u32 b) {
    std::string out;
    for (u32 i = a; i < b; ++i) out += ls[i];
    for (char& c : out)
        if (c == '\n') c = '/';
    return out;
}

// Each chunk: "=lines", or "!yours|base|theirs" ("?" for no base).
static std::string said(const GitMerge& m) {
    std::string out;
    for (const GitMerge::Chunk& c : m.chunks) {
        if (c.kind != GitMerge::Chunk::kConflict) out += "=" + part(m.lines_of(c), 0, static_cast<u32>(m.lines_of(c).size())) + " ";
        else
            out += std::string(c.simple ? "~" : "!") + part(m.yours, c.y0, c.y1) + "|" + (c.no_base ? "?" : part(m.base, c.b0, c.b1)) + "|" + part(m.theirs, c.t0, c.t1) + " ";
    }
    return out;
}

static std::string taken(GitMerge m, GitMerge::Chunk::Take take) {
    for (GitMerge::Chunk& c : m.chunks) c.take = take;
    return m.result();
}

int main() {
    using C = GitMerge::Chunk;
    const std::string plain = "one\n<<<<<<< HEAD\ntwo.\n=======\nTWO\n>>>>>>> feature\nthree\n";
    const std::string old = "one\n<<<<<<< HEAD\ntwo.\n||||||| 1a2b3c4\ntwo\n=======\nTWO\n>>>>>>> feature\nthree\n";
    check("without the ancestor", said(read_conflicts(plain)), "=one/ !two./|?|TWO/ =three/ ");
    check("with it (diff3, zdiff3)", said(read_conflicts(old)), "=one/ !two./|two/|TWO/ =three/ ");
    check("left open, written back as it was", read_conflicts(plain).result(), plain);
    check("and with its ancestor", read_conflicts(old).result(), old);
    check("theirs taken", taken(read_conflicts(old), C::kTakeTheirs), "one\nTWO\nthree\n");
    check("yours taken, no ancestor", taken(read_conflicts(plain), C::kTakeYours), "one\ntwo.\nthree\n");

    // The ancestor says which changes only touch: each side's can be taken.
    const std::string touch = "<<<<<<< a\nfour\nFIVE\n||||||| b\nfour\nfive\n=======\nfour!\nfive\n>>>>>>> c\n";
    check("a simple conflict, by its ancestor", said(read_conflicts(touch)), "~four/FIVE/|four/five/|four!/five/ ");
    check("each side's change taken", taken(read_conflicts(touch), C::kTakeEach), "four!\nFIVE\n");

    const std::string nested = "<<<<<<< a\nx\n||||||| merged common ancestors\n<<<<<<<<< T1\np\n=========\nq\n>>>>>>>>> T2\n=======\ny\n>>>>>>> b\n";
    check("an ancestor with a conflict in it", said(read_conflicts(nested)), "!x/|<<<<<<<<< T1/p/=========/q/>>>>>>>>> T2/|y/ ");
    check("longer markers", said(read_conflicts("<<<<<<<<<< a\n=======\n==========\nb\n>>>>>>>>>> c\n")), "!=======/|?|b/ ");
    check("a side of no lines", said(read_conflicts("<<<<<<< a\n||||||| b\nx\n=======\ny\n>>>>>>> c\n")), "!|x/|y/ ");
    const std::string crlf = "one\r\n<<<<<<< a\r\nx\r\n=======\r\ny\r\n>>>>>>> b\r\n";
    check("CRLF", read_conflicts(crlf).result(), crlf);
    check("CRLF, taken", taken(read_conflicts(crlf), C::kTakeYours), "one\r\nx\r\n");
    for (const char* text : {"", "a\n", "<<<<<<< a\nx\n=======\ny\n", "x\n=======\ny\n>>>>>>> b\n", "<<<<<<< a\nx\n>>>>>>> b\n", "<<<<<<<a\nx\n=======\ny\n>>>>>>> b\n", "Title\n=======\n\ntext"}) {
        const GitMerge m = read_conflicts(text);
        check("no whole conflict: text", std::to_string(m.open()) + m.result(), std::string("0") + text);
    }
    check("one that never closed, before one that does", said(read_conflicts("<<<<<<< a\nx\n<<<<<<< a\ny\n=======\nz\n>>>>>>> b")), "=<<<<<<< a/x/ !y/|?|z/ ");

    // With git's three versions.
    const std::string b = "one\ntwo\nthree\nfour\nfive\nsix\n", y = "one\ntwo.\nthree\nfour\nfive\nSIX\n", t = "one\nTWO\nthree\nfour!\nfive\nsix\n";
    const std::string file = "one\n<<<<<<< HEAD\ntwo.\n=======\nTWO\n>>>>>>> feature\nthree\nfour!\nfive\nSIX\n";
    check("as git wrote it: from the three versions, what each side changed said", said(merge_with_file(b, y, t, file)), "=one/ !two./|two/|TWO/ =three/ =four!/ =five/ =SIX/ ");
    check("its markers are blit's", merge_with_file(b, y, t, file).result().substr(0, 17), "one\n<<<<<<< yours");
    std::string hand = file;
    hand.replace(hand.find("five"), 4, "5");
    check("a line changed by hand since is kept, and the ancestor found", said(merge_with_file(b, y, t, hand)), "=one/ !two./|two/|TWO/ =three/ =four!/5/SIX/ ");
    check("and the file's own markers", merge_with_file(b, y, t, hand).result(), hand);
    check("nothing left in conflict there: merged afresh", said(merge_with_file(b, y, t, "one\n")).substr(0, 24), "=one/ !two./|two/|TWO/ =");
    auto left_out = [&](const std::string& f) { return merge_leaves_out(merge_with_file(b, y, t, f), y, t, f) ? "left out" : "in it"; };
    check("a file settled by hand is not in the merge", left_out("one\ntwo and TWO\nthree\nfour!\nfive\nSIX\n"), "left out");
    check("one with its markers is", left_out(hand), "in it");
    check("one of the sides' as git left it: nothing by hand", std::string(left_out(y)) + ", " + left_out(t), "in it, in it");
    const std::string zd = "one\n<<<<<<< HEAD\ntwo.\n||||||| 1a2b3c4\ntwo\n=======\nTWO\n>>>>>>> feature\nthree\nfour!\nfive\nSIX\n";
    check("the file's style kept: the ancestor between its markers", merge_with_file(b, y, t, zd).result(),
          "one\n<<<<<<< yours\ntwo.\n||||||| base\ntwo\n=======\nTWO\n>>>>>>> theirs\nthree\nfour!\nfive\nSIX\n");

    // The four columns.
    GitMergeView view;
    merge_view(read_conflicts(plain), 80, 4, &view, true);
    check("four columns, the ancestor's saying it is not known", view.text.substr(0, view.text.find('\n', view.text.find("(not"))),
          "Common ancestor   │ Theirs            │ Result            │ Yours\n"
          "one               │ one               │ one               │ one\n"
          "(not in markers)  │ TWO               │ <<<<<<< HEAD      │ two.");
    std::printf(failed ? "%d failed\n" : "conflictread: all passed\n", failed);
    return failed != 0;
}
