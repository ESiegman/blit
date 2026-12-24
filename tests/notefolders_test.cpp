// Several folders of notes open at once (src/editor/notefolders.hpp): a
// note's place and its file, what a link names and which folder it is in,
// which of them may see which, the list as it is kept, damaged too, and the
// folders made of it.
#include "notefolders.hpp"

#include <stdlib.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <string>

#include "fsio.hpp"
#include "notefiles.hpp"
#include "scratch.hpp"

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

NoteFolders three() {
    return NoteFolders(std::vector<NoteFolder>{{"/n", "Notes", true, true, false, "/real/n"}, {"/shared/Papers", "Papers", false, false, true, {}}, {"/w", "Work", true, true, true, {}}});
}

std::string said(const NoteFolders& all) {
    std::string out;
    for (const NoteFolder& f : all.all()) out += (out.empty() ? "" : " | ") + f.path + " " + f.name + (f.runs ? " runs" : "") + (f.links ? " links" : "");
    return out;
}

void test_places() {
    const NoteFolders all = three();
    check("one of the first", all.place("/n/math/Groups.md"), "math/Groups.md");
    check("by its real path", all.place("/real/n/a.md"), "a.md");
    check("of another", all.place("/shared/Papers/a/b.md"), "Papers:a/b.md");
    check("of none", all.place("/shared/Papers2/a.md") + all.place("/x.md") + all.place("/n"), "");
    for (const char* place : {"math/Groups.md", "Papers:a/b.md", "Work:x.md"}) check("back again", all.place(all.whole(place)), place);
    check("its file", all.whole("Papers:a/b.md"), "/shared/Papers/a/b.md");
    check("shown", all.shown("a.md") + " " + all.shown("Papers:a/b.md"), "Notes:a Papers:a/b");
    check("with one folder, as ever", NoteFolders("/n/").shown("math/a.md") + " " + NoteFolders("/n/").whole("a:b.md"), "math/a /n/a:b.md");
    check("said in its own folder", all.from("Papers:a.md", "Papers:b.md"), "a.md");
    check("said in another", all.from("Papers:a.md", "b.md") + " " + all.from("a.md", "Papers:b.md"), "Papers:a.md Notes:a.md");
    check("a folder at the top", NoteFolders("/").whole("a.md"), "/a.md");
}

void test_seen() {
    const NoteFolders all = three();
    const auto target = [&](const char* t, const char* in) {
        const NoteFolders::Target to = all.target(t, in);
        return std::to_string(to.folder) + " " + std::string(to.rest) + (to.named ? " named" : "");
    };
    check("its own folder's", target("Groups", "Papers:a.md"), "1 Groups");
    check("another's, capitals or not", target("papers: Groups", "a.md"), "1 Groups named");
    check("home by its name", target("Notes:Groups", "Papers:a.md"), "0 Groups named");
    check("no such folder", target("Nobody:Groups", "a.md"), "0 Nobody:Groups");
    std::string sees;
    for (size_t a = 0; a < 3; ++a)
        for (size_t b = 0; b < 3; ++b) sees += all.sees(a, b) ? "y" : "-";
    check("who sees whom", sees, "yyy-y-yyy");
    check("all of them let", all.all_linked().sees(1, 0) ? "y" : "-", "y");
    std::string why;
    check("a new note's place", note_new_place("classes/Compilers", "", all, &why) + " " + note_new_place("papers:x/New", "", all, &why) + " " + note_new_place("New", "Papers:b.md", all, &why), "classes/Compilers.md Papers:x/New.md Papers:New.md");
    (void)note_new_place("nobody:x", "", all, &why);
    check("in no folder there is: said", why.empty() ? "nothing" : "why", "why");
}

void test_kept() {
    const std::string text = "/n\tNotes\truns links\n/p q\tPapers\tbeside\n/w\tWork\tbeside links\n";
    check("read and written again", note_folders_text(note_folders_read(text)), text);
    const std::vector<NoteFolder> odd = note_folders_read("nothing\n/a\n/b\tB\n\n/c\tC\tbeside runs-not later\n/c\tTwice\truns\nrel\tX\truns\n/d\tc\tbeside\n/e\t[x]\tbeside runs");
    check("damaged: what can be read", said(NoteFolders(odd)), "/c C | /d d | /e e runs");
    check("a name of its own", note_folder_name("/x/My Papers/", {}), "My Papers");
    check("less what a link cannot say", note_folder_name("/x/a:[b]#", {}), "ab");
    check("not another's", note_folder_name("/x/papers", three().all()), "papers 2");
    check("the top's", note_folder_name("/", {}), "Notes");
    for (const char* bad : {"", " ", "a:b", "a/b", "a]", "work", " a", "a\n"}) check("a name that will not do: " + std::string(bad), note_folder_name_wrong(bad, three().all()).empty() ? "taken" : "said", "said");
    check("one that will", note_folder_name_wrong("Papers 2", three().all()), "");
}

void test_made() {
    std::string top = scratch_name("blit-notefolders-XXXXXX");
    if (!::mkdtemp(top.data())) return check("a scratch folder", "none", "one");
    top = std::filesystem::canonical(top).string();
    for (const char* d : {"/notes/in", "/papers", "/work"}) std::filesystem::create_directories(top + d);
    std::filesystem::create_directory_symlink(top + "/papers", top + "/link");
    const auto made = [&](const std::string& first, bool main, bool alone, const std::string& kept) {
        std::string out = said(note_folders_made(top + first, main, alone, note_folders_read(kept)));
        for (size_t at = out.find(top); at != std::string::npos; at = out.find(top)) out.erase(at, top.size());
        return out;
    };
    const std::string papers = top + "/papers\tPapers\tbeside\n";
    check("the notes folder by itself: it may do both", made("/notes", true, false, ""), "/notes notes runs links");
    check("another's window: neither", made("/work", false, true, ""), "/work work");
    check("until it is said to", made("/work", false, true, top + "/work\tW\truns\n"), "/work W runs");
    check("one beside it", made("/notes", true, false, papers), "/notes notes runs links | /papers Papers");
    check("not beside another's window", made("/work", false, true, papers), "/work work");
    check("the notes folder said not to run", made("/notes", true, false, top + "/notes\tHome\tlinks\n"), "/notes Home links");
    check("by a link to it", made("/link", true, false, papers), "/link Papers");
    check("one gone, one in it, one not beside", made("/notes", true, false, top + "/none\tGone\tbeside\n" + top + "/notes/in\tIn\tbeside\n" + top + "/work\tWork\truns\n"), "/notes notes runs links");
    check("two of one name", made("/notes", true, false, top + "/work\tNOTES\tbeside runs\n"), "/notes notes runs links | /work NOTES 2 runs");
    check("no notes folder", said(note_folders_made("", true, false, note_folders_read(papers))), "");
    std::filesystem::remove_all(top);
}

}  // namespace

int main() {
    test_places();
    test_seen();
    test_kept();
    test_made();
    if (!failures) std::printf("notefolders ok\n");
    return failures ? 1 : 0;
}
