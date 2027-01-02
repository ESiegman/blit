// One file written for the user (filewrite.hpp), on the real disk in a
// folder of the test's own: a text put there, a part put in its place and a
// writer of its own, each undone and done again from the change it leaves;
// a file changed or made since it was looked at left as it is; one too large
// to be kept as text brought back from a Trash; blit's sum in the line that
// says blit wrote a file, which tells an edited one; and the question.
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "filetx.hpp"
#include "filewrite.hpp"
#include "fsio.hpp"
#include "scratch.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.substr(0, 300).c_str(), got.substr(0, 300).c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

static std::string g_dir;

static std::string read(const std::string& path) {
    std::string s;
    return fs_read(path, &s, 64u << 20) ? s : "(none)";
}

static void write(const std::string& path, const std::string& text) {
    std::string why;
    check("the test's own file", fs_write(path, text, &why));
}

// What is in the test's folder, blit's own copies included.
static std::string listed() {
    std::string out;
    for (const FsEntry& e : fs_list(g_dir))
        if (!e.dir) out += (out.empty() ? "" : " ") + e.name;
    return out;
}

// A Trash of the test's own (the system's is the editor's).
static bool to_trash(const std::string& path, std::string* into, std::string* why) {
    *into = g_dir + "/trash/" + path.substr(path.rfind('/') + 1);
    return fs_mkdirs(g_dir + "/trash", why) && std::rename(path.c_str(), into->c_str()) == 0;
}

struct Disk final : FileDisk {
    bool trash(const std::string& path, std::string* into, std::string* why) override { return to_trash(path, into, why); }
};

static bool step(FileTx& tx, TxWay way, std::string* why = nullptr) {
    Disk d;
    std::vector<std::string> no;
    const bool ok = filetx_run(tx, way, d, &no);
    if (why) *why = no.empty() ? "" : no[0];
    return ok;
}

static void test_put() {
    std::string why;
    FileWrite made(g_dir + "/new/a.csv", "the numbers");
    check("a new one looked at", made.look(&why) && made.there == 0);
    check("put, its folder made", made.put("1,2\n", &why) && read(made.path) == "1,2\n");
    check("one file made", filetx_said(made.tx), "the numbers: 1 file made");
    check("undone: gone", step(made.tx, TxWay::kUndo) && read(made.path) == "(none)");
    check("done again", step(made.tx, TxWay::kRedo) && read(made.path) == "1,2\n");

    const std::string path = g_dir + "/b.csv";
    write(path, "mine\n");
    FileWrite over(path, "the numbers");
    check("one there looked at", over.look(&why) && over.there == 1);
    check("written over", over.put("blit's\n", &why) && read(path) == "blit's\n");
    check("undone: back as it was", step(over.tx, TxWay::kUndo) && read(path) == "mine\n");

    // Changed by another program between the question and the write.
    FileWrite late(path, "the numbers");
    check("looked at", late.look(&why));
    std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds(3));
    check("changed since: left, and nothing to undo", !late.put("lost\n", &why) && !why.empty() && read(path) == "mine\n" && late.tx.steps.empty());
    FileWrite came(g_dir + "/c.csv", "the numbers");
    check("none there", came.look(&why) && came.there == 0);
    write(came.path, "theirs\n");
    check("made since: left", !came.put("lost\n", &why) && read(came.path) == "theirs\n");
    FileWrite folder(g_dir + "/new", "the numbers");
    check("a folder is told", folder.look(&why) && folder.there == 2);
}

static void test_part() {
    std::string why;
    const std::string path = g_dir + "/wave.csv", was = listed();
    write(path, "old\n");
    FileWrite w(path, "the samples");
    check("looked at", w.look(&why));
    check("its part has its ending", w.part().ends_with(".csv") && w.part() != path);
    write(w.part(), "new\n");
    check("put in its place", w.put_part(&why) && read(path) == "new\n");
    check("undone", step(w.tx, TxWay::kUndo) && read(path) == "old\n");

    FileWrite late(path, "the samples");
    check("looked at again", late.look(&why));
    write(late.part(), "new\n");
    std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds(3));
    check("changed since: left", !late.put_part(&why) && read(path) == "old\n");
    FileWrite none(path, "the samples");
    check("given up", none.look(&why));
    write(none.part(), "half");
    none.drop_part();
    std::filesystem::remove(path);
    check("no part left beside it", listed(), was);
}

static void test_held() {
    std::string why;
    const std::string path = g_dir + "/fig.pdf";
    write(path, "old");
    FileWrite w(path, "the figure");
    check("held", w.look(&why) && w.hold(&why));
    write(path, "new");
    w.held(true);
    check("another's write undone", step(w.tx, TxWay::kUndo) && read(path) == "old");
    FileWrite no(path, "the figure");
    check("held again", no.look(&why) && no.hold(&why));
    no.held(false);
    check("one that failed leaves nothing to undo", no.tx.steps.empty());
}

static void test_large() {
    std::string why;
    const std::string path = g_dir + "/big.bin", was(FileWrite::kWhole + 5, 'a'), now(FileWrite::kWhole + 9, 'b');
    const auto run = [&](const char* what, const std::string& before, const std::string& after) {
        write(path, before);
        FileWrite w(path, "the memory");
        w.trash = to_trash;
        check(what, w.look(&why) && w.put(after, &why) && read(path) == after);
        check("nothing large in the change", filetx_encode(w.tx).size() < 4096);
        check("said as one file", filetx_said(w.tx), "the memory: 1 file changed");
        check(what, step(w.tx, TxWay::kUndo, &why) && read(path) == before);
        check("none left beside it", !listed().contains(".blit-"));
    };
    run("large over large", was, now);
    run("large over small", "few", now);
    run("small over large", was, "few");
    std::filesystem::remove(path);
    FileWrite made(path, "the memory");
    check("a large new one", made.look(&why) && made.put(now, &why) && read(path) == now);
    check("said as made", filetx_said(made.tx), "the memory: 1 file made");
}

static std::string origin(std::string_view text) {
    switch (file_seal_origin(text)) {
        case FileOrigin::kOurs: return "ours";
        case FileOrigin::kEdited: return "edited";
        case FileOrigin::kUnknown: return "unknown";
        case FileOrigin::kNotOurs: return "not ours";
    }
    return "?";
}

static void test_seal() {
    const std::vector<std::string> texts = {
        "/* Written by blit from uart's register map. */\n#define A 1\n",
        "#!/bin/sh\n# made for x, written by blit\necho hi\n",
        "/* A header.\n   Written by blit from a.json:\n   change that */\nint x;\n",
        "<!-- Generated by blit from a -->\n<p>\n",
    };
    for (const std::string& t : texts) {
        const std::string s = file_sealed(t);
        check("sealed as blit wrote it", origin(s), "ours");
        check("its sum taken out", file_unsealed(s), t);
        check("sealed again: the same", file_sealed(s), s);
        check("no sum yet", origin(t), "unknown");
        check("edited", origin(s + "// mine\n"), "edited");
        std::string crlf;
        for (const char c : s) crlf += c == '\n' ? "\r\n" : std::string(1, c);
        check("other line ends are no edit", origin(crlf), "ours");
    }
    const std::string in = file_sealed(texts[0]);
    check("the sum is inside the comment", in.starts_with("/* Written by blit from uart's register map. (sum ") && in.substr(58).starts_with(") */\n"));
    check("another's", origin("#define A 1\n"), "not ours");
    check("without the line, no sum", file_sealed("#define A 1\n"), "#define A 1\n");
    check("the line far down is not blit's mark", origin(std::string(700, 'x') + "\n// Written by blit\n"), "not ours");
}

static void test_question() {
    check("one of the user's", file_taken_question({"a.csv"}, FileOrigin::kUnknown), "a.csv is there already, and blit has no record of writing it. Write over it?");
    check("not blit's", file_taken_question({"a.h"}, FileOrigin::kNotOurs), "a.h is there already, and blit did not write it. Write over it?");
    check("edited", file_taken_question({"a.h"}, FileOrigin::kEdited), "a.h is there already, and has changed since blit wrote it. Write over it?");
    check("blit's", file_taken_question({"a.csv"}, FileOrigin::kOurs), "a.csv is there already, as blit wrote it. Write over it?");
    check("two", file_taken_question({"a.h", "a.ld"}, FileOrigin::kNotOurs), "a.h and a.ld are there already, and blit did not write all of them. Write over them?");
    check("many", file_taken_question({"1", "2", "3", "4", "5", "6", "7"}, FileOrigin::kEdited), "1, 2, 3, 4, 5 and 2 more are there already, and not as blit wrote them. Write over them?");
}

int main() {
    std::string dir = scratch_name("blit-filewrite-XXXXXX");
    if (!::mkdtemp(dir.data())) return std::puts("no folder to test in"), 1;
    g_dir = dir;
    test_put();
    test_part();
    test_held();
    test_large();
    test_seal();
    test_question();
    std::filesystem::remove_all(dir);
    if (!failed) std::puts("filewrite: all passed");
    return failed ? 1 : 0;
}
