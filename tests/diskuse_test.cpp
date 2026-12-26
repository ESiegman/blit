// The disk use (diskuse.hpp): a tree made from paths and summed, its
// treemap (nested, the rest lumped past a count), bytes in words, and a
// walk of a folder made here (a symbolic link not followed, a hard link
// counted once, a stop asked for).
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "diskuse.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string tree(const DiskTree& t, u32 n = 0, int depth = 0) {
    std::string out;
    for (const u32 k : t.nodes[n].kids) {
        const DiskNode& x = t.nodes[k];
        out += std::string(static_cast<size_t>(depth), ' ') + x.name + (x.dir ? "/" : "") + " " + std::to_string(x.size) + (x.dir ? " (" + std::to_string(x.files) + ")" : "") + "|";
        out += tree(t, k, depth + 1);
    }
    return out;
}

static void write(const std::string& path, size_t bytes) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    std::string data(bytes, 'x');
    if (fd < 0 || ::write(fd, data.data(), data.size()) != static_cast<ssize_t>(data.size())) std::printf("could not write %s\n", path.c_str());
    if (fd >= 0) ::close(fd);
}

int main() {
    // A tree from paths: folders made as the paths need them, each summed, largest first.
    const DiskTree t = disk_tree("/w", {{"", 4, true},
                                        {"src/app/app.cpp", 300},
                                        {"src/app", 2, true},
                                        {"src/main.cpp", 50},
                                        {"build/blit", 900},
                                        {"README.md", 10},
                                        {"src/app/app.hpp", 300},
                                        {"empty", 1, true}});
    check("summed", tree(t), "build/ 900 (1)| blit 900|src/ 652 (3)| app/ 602 (2)|  app.cpp 300|  app.hpp 300| main.cpp 50|README.md 10|empty/ 1 (0)|");
    check("the root's", std::to_string(t.nodes[0].size) + " " + std::to_string(t.nodes[0].files), "1567 5");
    u32 app = 0;
    for (u32 i = 0; i < t.nodes.size(); ++i)
        if (t.nodes[i].name == "app.hpp") app = i;
    check("a path", t.rel(app) + " " + t.path(app), "src/app/app.hpp /w/src/app/app.hpp");
    check("the root's path", t.rel(0) + "|" + t.path(0), "|/w");

    // One taken out (moved to the Trash): the folders above it smaller, in order again.
    {
        DiskTree less = t;
        u32 blit = 0, src = 0;
        for (u32 i = 0; i < less.nodes.size(); ++i) {
            if (less.nodes[i].name == "blit") blit = i;
            if (less.nodes[i].name == "src") src = i;
        }
        less.take_out(blit);
        check("a file out: its folder last but one to nothing", tree(less), "src/ 652 (3)| app/ 602 (2)|  app.cpp 300|  app.hpp 300| main.cpp 50|README.md 10|empty/ 1 (0)|build/ 0 (0)|");
        less.take_out(blit);
        less.take_out(0);
        less.take_out(src);
        check("a folder out, and out again: once", tree(less) + std::to_string(less.nodes[0].size) + " " + std::to_string(less.nodes[0].files), "README.md 10|empty/ 1 (0)|build/ 0 (0)|15 1");
    }

    // Its treemap: the root's children, and theirs inside each folder.
    std::string got;
    for (const DiskBox& b : disk_treemap(t, 0, 0, 0, 200, 100, 2, 2, 10)) {
        char s[96];
        std::snprintf(s, sizeof s, "%s%d %.0f,%.0f %.0fx%.0f|", b.node == DiskBox::kRest ? "rest" : t.nodes[b.node].name.c_str(), b.level, b.x, b.y, b.w, b.h);
        got += s;
    }
    check("the treemap", got.substr(0, got.find("blit")), "build1 0,0 115x100|");
    check("nested: the folder's own inside it", got.find("blit2 2,10 111x88|") != std::string::npos ? "yes" : got, "yes");
    check("all of the first level", std::to_string(disk_treemap(t, 0, 0, 0, 200, 100, 1, 2, 10).size()), "4");
    // (Past `most`: the rest as one box, its size theirs.)
    const std::vector<DiskBox> two = disk_treemap(t, 0, 0, 0, 200, 100, 1, 2, 10, 2);
    got.clear();
    for (const DiskBox& b : two) got += (b.node == DiskBox::kRest ? std::string("rest") : t.nodes[b.node].name) + " " + std::to_string(b.size) + "|";
    check("the rest lumped", got, "build 900|src 652|rest 11|");
    check("a file: no treemap", std::to_string(disk_treemap(t, app, 0, 0, 10, 10, 2, 1, 1).size()), "0");


    // A folder by its path, as another walk's tree has it; the nearest above one that is gone.
    check("the root", std::to_string(t.folder_at("")), "0");
    const u32 build = [&] {
        for (const u32 k : t.nodes[0].kids)
            if (t.nodes[k].name == "build") return k;
        return 0u;
    }();
    check("a folder by its path", build && t.folder_at("build") == build ? "found" : "not", "found");
    check("gone: the one above", std::to_string(t.folder_at("build/no/such")), std::to_string(build));
    check("a file is not a folder", t.nodes[t.folder_at(t.rel(app))].dir ? "a folder" : "a file", "a folder");

    // A folder walked: a symbolic link to a large file is not followed, a
    // hard link is counted once.
    std::string tmpl_name = scratch_name("blit-diskuse-XXXXXX");
    char* const tmpl = tmpl_name.data();
    const char* base = ::mkdtemp(tmpl);
    if (!base) {
        std::printf("FAIL: no temporary folder\n");
        return 1;
    }
    const std::string dir = base;
    ::mkdir((dir + "/sub").c_str(), 0755);
    ::mkdir((dir + "/sub/deeper").c_str(), 0755);
    write(dir + "/sub/deeper/big", 256 * 1024);
    write(dir + "/small", 100);
    if (::symlink((dir + "/sub/deeper/big").c_str(), (dir + "/link").c_str()) != 0) std::printf("no symlink\n");
    if (::link((dir + "/sub/deeper/big").c_str(), (dir + "/hard").c_str()) != 0) std::printf("no hard link\n");
    DiskTree w;
    std::string why;
    std::stop_source go;
    check("walked", disk_scan(dir, go.get_token(), &w, &why) ? "yes" : why, "yes");
    got.clear();
    for (const u32 k : w.nodes[0].kids) got += w.nodes[k].name + (w.nodes[k].dir ? "/" : "") + "|";
    // (The hard link and the file are one file: whichever name came first holds it.)
    const bool sub_first = got.starts_with("sub/");
    check("the largest first, the link and the small file after", sub_first || got.starts_with("hard|") ? "yes" : got, "yes");
    check("the link is not followed", [&] {
        for (const u32 k : w.nodes[0].kids)
            if (w.nodes[k].name == "link") return w.nodes[k].size < 64 * 1024 ? std::string("small") : std::to_string(w.nodes[k].size);
        return std::string("no link");
    }(), "small");
    check("counted once", std::to_string(w.nodes[0].files), "3");  // (small, link, big or hard)
    check("the big one in all", w.nodes[0].size >= 256 * 1024 && w.nodes[0].size < 2 * 256 * 1024 ? "yes" : std::to_string(w.nodes[0].size), "yes");
    {
        const std::string at = dir + "-link";
        check("a link to it made", ::symlink(dir.c_str(), at.c_str()) == 0 ? "yes" : "no", "yes");
        DiskTree l;
        check("a folder asked for through a link: walked", disk_scan(at, go.get_token(), &l, &why) ? "yes" : why, "yes");
        check("as large as it is", std::to_string(l.nodes[0].size), std::to_string(w.nodes[0].size));
        ::unlink(at.c_str());
    }
    std::stop_source stopped;
    stopped.request_stop();
    check("stopped", disk_scan(dir, stopped.get_token(), &w, &why) ? "walked" : why, "stopped");
    check("not a folder", disk_scan(dir + "/small", go.get_token(), &w, &why) ? "walked" : why, dir + "/small is not a folder that can be read");
    for (const char* f : {"/link", "/hard", "/small", "/sub/deeper/big"}) ::unlink((dir + f).c_str());
    for (const char* f : {"/sub/deeper", "/sub", ""}) ::rmdir((dir + f).c_str());

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("diskuse: all passed\n");
    return failed ? 1 : 0;
}
