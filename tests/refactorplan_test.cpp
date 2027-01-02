// A change to many files looked over before it is made (refactorplan.hpp):
// edits as bytes and back (UTF-16 columns, overlaps, line ends), those on
// the same lines as one change, what is ticked as a workspace edit (a file
// left out, one change of several, a file made, moved or deleted, or not),
// and the diff with its checkboxes.
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "lsp.hpp"
#include "refactorplan.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

using Files = std::map<std::string, std::string>;

static PlanReader reader(const Files& files) {
    return [&files](const std::string& path, std::string* text, std::string* why) {
        const auto it = files.find(path);
        if (it == files.end()) return *why = "not there", false;
        if (it->second == "locked") return *why = "read only", false;
        *text = it->second;
        return true;
    };
}

// The files after a workspace edit, in its order, as the app makes it.
static std::string after(Files files, const LspWorkspaceEdit& e) {
    size_t op = 0;
    for (size_t k = 0; k <= e.files.size(); ++k) {
        for (; op < e.ops.size() && e.ops[op].at <= k; ++op) {
            const LspFileOp& o = e.ops[op];
            if (o.kind == LspFileOp::kCreate) files[o.path] = "";
            else if (o.kind == LspFileOp::kDelete) files.erase(o.path);
            else files[o.to] = files[o.path], files.erase(o.path);
        }
        if (k == e.files.size()) break;
        std::string& text = files.at(e.files[k].path);
        text = plan_made(text, plan_edits(text, e.files[k].edits, e.utf16));
    }
    std::string out;
    for (const auto& [path, text] : files) out += path + "=" + text + ";";
    return out;
}

static void test_bytes() {
    const std::string text = "a\xF0\x9F\x98\x80z = 1;\nsecond\n";
    check("UTF-16 columns", plan_made(text, plan_edits(text, {{0, 3, 0, 4, "y"}}, true)), "a\xF0\x9F\x98\x80y = 1;\nsecond\n");
    check("byte columns", plan_made(text, plan_edits(text, {{0, 5, 0, 6, "y"}}, false)), "a\xF0\x9F\x98\x80y = 1;\nsecond\n");
    check("out of order, two at one place, one overlapping, one past the end",
          plan_made("abcdef", plan_edits("abcdef", {{0, 4, 0, 5, "E"}, {0, 1, 0, 1, "1"}, {0, 1, 0, 3, "2"}, {0, 2, 0, 5, "no"}, {9, 0, 9, 0, "!"}}, false)), "a12dEf!");
    const std::vector<PlanEdit> bytes = {{2, 4, "X", 0}, {6, 6, "Y", 1}};
    const std::string lines = "ab\ncd\nef";
    // (What the protocol says of several at one place: put in as given, and before a replace from there.)
    check("two put in at one place, in their order", plan_made("abc", plan_edits("abc", {{0, 1, 0, 1, "1"}, {0, 1, 0, 1, "2"}}, false)), "a12bc");
    check("a replace at the place of those put in, given before them", plan_made("abc", plan_edits("abc", {{0, 1, 0, 2, "B"}, {0, 1, 0, 1, "1"}, {0, 1, 0, 1, "2"}}, false)), "a12Bc");
    check("put in where a replace ends", plan_made("abc", plan_edits("abc", {{0, 2, 0, 2, "+"}, {0, 1, 0, 2, "B"}}, false)), "aB+c");
    check("there and back", plan_edits(lines, plan_places(lines, bytes), false) == bytes ? "same" : "not", "same");
}

static std::string changes(const RefactorPlan& p) {
    std::string out;
    for (const PlanFile& f : p.files) {
        out += f.path + (f.cannot.empty() ? "" : "!" + f.cannot) + ":";
        for (const PlanChange& c : f.changes) {
            out += " " + std::to_string(c.line + 1);
            for (const std::string& s : c.was) out += "-" + s;
            for (const std::string& s : c.now) out += "+" + s;
        }
        out += ";";
    }
    return out;
}

static void test_changes() {
    const Files files = {{"/a", "one two one\nx\ny\nlast"}, {"/b", "locked"}, {"/c", "same\n"}};
    LspWorkspaceEdit e;
    e.utf16 = false;
    e.files = {{"/a", {{0, 0, 0, 3, "ONE"}, {0, 8, 0, 11, "ONE"}, {1, 0, 1, 0, "new\n"}, {2, 0, 3, 0, ""}, {3, 4, 3, 4, "!"}}}, {"/b", {{0, 0, 0, 0, "x"}}}, {"/c", {{0, 0, 0, 4, "same"}}}, {"/gone", {{0, 0, 0, 0, "x"}}}};
    check("one change per place", changes(refactor_plan(e, "t", reader(files))), "/a: 1-one two one+ONE two ONE 2+new 3-y 4-last+last!;/b!read only:;/gone!not there:;");
    // An edit of a whole function that changes one line of it shows that line.
    LspWorkspaceEdit whole;
    whole.files = {{"/a", {{0, 0, 3, 0, "one two one\nX\ny\n"}}}};
    check("lines that stay are not part of it", changes(refactor_plan(whole, "t", reader(files))), "/a: 2-x+X;");
}

static void test_ticked() {
    const Files files = {{"/a", "1\n2\n3\n"}, {"/b", "1\n"}};
    LspWorkspaceEdit e;
    e.utf16 = false;
    e.files = {{"/a", {{2, 0, 2, 1, "C"}, {0, 0, 0, 1, "A"}}}, {"/b", {{0, 0, 0, 1, "B"}}}};
    RefactorPlan p = refactor_plan(e, "t", reader(files));
    check("all of it", after(files, refactor_ticked(e, p)), "/a=A\n2\nC\n;/b=B\n;");
    refactor_toggle(p, 0, -1);
    check("a file unticked is left as it is", after(files, refactor_ticked(e, p)), "/a=1\n2\n3\n;/b=B\n;");
    check("and is not in the edit", std::to_string(refactor_ticked(e, p).files.size()), "1");
    refactor_toggle(p, 0, 1);
    check("one change of it", after(files, refactor_ticked(e, p)), "/a=1\n2\nC\n;/b=B\n;");
    check("part of a file", std::to_string(plan_file_state(p.files[0])), "2");
    const PlanCount n = refactor_count(p);
    check("the count", std::to_string(n.changes) + "/" + std::to_string(n.of_changes) + " " + std::to_string(n.files) + "/" + std::to_string(n.of_files), "2/3 2/2");
    refactor_toggle(p, 0, -1);
    check("a file partly ticked is ticked whole", std::to_string(plan_file_state(p.files[0])), "1");
    refactor_toggle(p, -1, -1);
    check("none", std::to_string(refactor_count(p).changes) + (refactor_ticked(e, p).empty() ? " empty" : ""), "0 empty");
    refactor_toggle(p, -1, -1);
    refactor_toggle(p, 7, 0), refactor_toggle(p, 1, 9);  // (none there: nothing)
    check("all again", std::to_string(refactor_count(p).changes), "3");
}

static void test_files() {
    const Files files = {{"/old", "x\n"}, {"/z", "bye\n"}, {"/u", "use old\n"}};
    LspWorkspaceEdit e;
    e.utf16 = false;
    e.ops = {{LspFileOp::kCreate, "/made", "", false, false, false, 0}, {LspFileOp::kRename, "/old", "/new", false, false, false, 1}, {LspFileOp::kDelete, "/z", "", false, false, false, 3}};
    e.files = {{"/made", {{0, 0, 0, 0, "a\nb\n"}}}, {"/new", {{0, 0, 0, 1, "y"}}}, {"/u", {{0, 4, 0, 7, "new"}}}};
    RefactorPlan p = refactor_plan(e, "t", reader(files));
    check("made, moved, deleted", changes(p), "/made: 1+a+b;/old:;/new: 1-x+y;/u: 1-use old+use new;/z:;");
    check("all of it", after(files, refactor_ticked(e, p)), "/made=a\nb\n;/new=y\n;/u=use new\n;");
    refactor_toggle(p, 0, 0);  // (a file made has the one box)
    check("not made", after(files, refactor_ticked(e, p)), "/new=y\n;/u=use new\n;");
    refactor_toggle(p, 1, -1);
    check("not moved: changed where it is", after(files, refactor_ticked(e, p)), "/old=y\n;/u=use new\n;");
    refactor_toggle(p, 4, -1);
    check("not deleted", after(files, refactor_ticked(e, p)), "/old=y\n;/u=use new\n;/z=bye\n;");
}

// A text file to be deleted is shown with what is in it, the start of a long one.
static void test_deleted() {
    std::string many;
    for (int i = 1; i <= 25; ++i) many += "l" + std::to_string(i) + "\n";
    LspWorkspaceEdit e;
    e.utf16 = false;
    e.ops = {{LspFileOp::kDelete, "/z", "", false, false, false, 0}, {LspFileOp::kDelete, "/m", "", false, false, false, 0}, {LspFileOp::kDelete, "/gone", "", false, false, false, 0}};
    const std::string text = refactor_lay(refactor_plan(e, "t", reader({{"/z", "bye\n"}, {"/m", many}})), "keys", [](const std::string& path) { return path.substr(1); }).text;
    check("a deleted file's text", text.substr(text.find("[x] z  (deleted)")), "[x] z  (deleted)\n      1 - bye\n\n[x] m  (deleted)\n" + [] {
        std::string s;
        for (int i = 1; i <= 20; ++i) s += (i < 10 ? "       " : "      ") + std::to_string(i) + " - l" + std::to_string(i) + "\n";
        return s;
    }() + "           \xE2\x8B\xAF 5 more lines\n\n[x] gone  (deleted)");
}

static void test_lay() {
    const Files files = {{"/a", "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n"}, {"/b", "locked"}};
    LspWorkspaceEdit e;
    e.utf16 = false;
    e.files = {{"/a", {{0, 0, 0, 1, "A"}, {8, 0, 8, 1, "B\nC"}}}, {"/b", {{0, 0, 0, 0, "x"}}}};
    RefactorPlan p = refactor_plan(e, "Rename q", reader(files));
    refactor_toggle(p, 0, 1);
    const RefactorText t = refactor_lay(p, "keys", [](const std::string& path) { return path.substr(1); });
    check("the diff", t.text,
          "Rename q  \xC2\xB7 1 of 2 changes in 1 of 2 files\nkeys\n\n[-] a  2 changes, 1 ticked\n    b  left out: read only\n\n[-] a  (2 changes)\n"
          "  [x]  1 - 1\n         + A\n       2   2\n       3   3\n           \xE2\x8B\xAF\n       7   7\n       8   8\n"
          "  [ ]  9 - 9\n         + B\n         + C\n      10   10\n\n    b  (left out: read only)");
    size_t lines = 1;
    for (const char c : t.text) lines += c == '\n';
    check("a row for each line", std::to_string(t.rows.size()), std::to_string(lines));
    std::string boxes;
    for (const RefactorRow& r : t.rows)
        if (r.box != ~0u) boxes += std::to_string(r.file) + "." + std::to_string(r.change) + "@" + std::to_string(r.box) + "/" + std::to_string(r.line == ~0u ? 0 : r.line + 1) + " ";
    check("its checkboxes", boxes, "0.-1@0/0 0.-1@0/0 0.0@2/1 0.1@2/9 ");
}

// Of more than one file: a list of them first, with how many changes each
// has, lined up; and where each file's own part starts.
static void test_list() {
    Files files;
    LspWorkspaceEdit e;
    e.utf16 = false;
    for (int i = 0; i < 40; ++i) {
        const std::string path = "/src/f" + std::to_string(i) + ".c";
        files[path] = "old\nx\nold\n";
        e.files.push_back({path, {{0, 0, 0, 3, "new"}}});
        if (i == 7) e.files.back().edits.push_back({2, 0, 2, 3, "new"});
    }
    files["/gone"] = "x\n", files["/locked"] = "locked";
    e.files.push_back({"/locked", {{0, 0, 0, 0, "x"}}});
    e.ops = {{LspFileOp::kDelete, "/gone", "", false, false, false, 41}};
    RefactorPlan p = refactor_plan(e, "Rename old", reader(files));
    refactor_toggle(p, 7, 1);
    refactor_toggle(p, 3, -1);
    const RefactorText t = refactor_lay(p, "keys", [](const std::string& path) { return path.substr(1); });
    std::vector<std::string> lines(1);
    for (const char c : t.text)
        if (c == '\n') lines.emplace_back();
        else lines.back() += c;
    check("its head", lines[0] + "|" + lines[1] + "|" + lines[2], "Rename old  \xC2\xB7 40 of 42 changes in 40 of 42 files|keys|");
    check("a file", lines[3], "[x] src/f0.c   1 change");
    check("one unticked", lines[6], "[ ] src/f3.c   1 change");
    check("one ticked in part", lines[10], "[-] src/f7.c   2 changes, 1 ticked");
    check("a longer name", lines[13], "[x] src/f10.c  1 change");
    check("one that cannot be changed, and one deleted", lines[43] + "|" + lines[44] + "|" + lines[45], "    locked     left out: read only|[x] gone       deleted|");
    check("then the files' own parts", lines[46], "[x] src/f0.c  (1 change)");
    std::string what;
    for (size_t r = 0; r < t.rows.size(); ++r)
        if (t.rows[r].listed != (r >= 3 && r <= 44)) what += std::to_string(r) + " ";
    check("which rows are the list's", what, "");
    check("a row of it", std::to_string(t.rows[10].file) + "/" + std::to_string(t.rows[10].change) + "@" + std::to_string(t.rows[10].box), "7/-1@0");
    auto at = [&](i64 r) { return r < 0 ? std::string("none") : r < static_cast<i64>(lines.size()) ? lines[static_cast<size_t>(r)] : std::string("past"); };
    check("from the list, its file's part", at(refactor_file_row(t.rows, 10, true)), "[-] src/f7.c  (2 changes)");
    check("from above it, the first file's", at(refactor_file_row(t.rows, 0, true)), "[x] src/f0.c  (1 change)");
    const i64 first = refactor_file_row(t.rows, 0, true);
    i64 r = first;
    size_t steps = 0;
    for (i64 n = r; n >= 0; n = refactor_file_row(t.rows, static_cast<size_t>(n), true)) r = n, ++steps;
    check("every file in turn", std::to_string(steps) + " " + at(r), "42 [x] gone  (deleted)");
    check("the one before", at(refactor_file_row(t.rows, static_cast<size_t>(r), false)), "    locked  (left out: read only)");
    check("from inside a file, its own start", at(refactor_file_row(t.rows, static_cast<size_t>(first) + 2, false)), at(first));
    check("before the first, the list", at(refactor_file_row(t.rows, static_cast<size_t>(first), false)), lines[3]);
    check("nothing before the list", at(refactor_file_row(t.rows, 5, false)), "none");
    // One file: no list, its part at once.
    e.files.resize(1), e.ops.clear();
    const RefactorText one = refactor_lay(refactor_plan(e, "Rename old", reader(files)), "keys", [](const std::string& path) { return path.substr(1); });
    check("one file needs none", one.text.substr(0, one.text.find("  [x] 1")), "Rename old  \xC2\xB7 1 change in 1 file\nkeys\n\n[x] src/f0.c  (1 change)\n");
    check("and has no other", at(refactor_file_row(one.rows, 3, true)) + at(refactor_file_row(one.rows, 3, false)), "nonenone");
}

int main() {
    test_bytes();
    test_changes();
    test_ticked();
    test_files();
    test_deleted();
    test_lay();
    test_list();
    if (failed == 0) std::printf("refactorplan: all passed\n");
    return failed ? 1 : 0;
}
