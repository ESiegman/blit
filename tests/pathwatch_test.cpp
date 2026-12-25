// A file or a folder watched for a script (pathwatch.hpp): a file that is
// not there yet, nor its folder; one written, put in another's place and
// taken away; one waited for until it is whole; a folder's files, its
// folders' too, and a folder made after the watch began. And the project's
// folders (watch.hpp), an open file of theirs moved away.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "pathwatch.hpp"
#include "watch.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;
static std::string top;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static void write(const std::string& name, const std::string& text, const char* how = "wb") {
    if (FILE* f = std::fopen((top + "/" + name).c_str(), how)) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}

// What the watch says until `want` changes have come and a moment more has
// passed (10 s at most): "+a.txt ~b.txt -c/", in the order of their names,
// a file made and then changed only made.
static std::string changes(PathWatch& w, size_t want) {
    std::vector<std::string> out;
    int quiet = 0;
    for (int i = 0; i < 1000 && quiet < (want ? 12 : 30); ++i) {
        for (const FileChange& c : w.take()) {
            const std::string name = (c.path.size() > top.size() ? c.path.substr(top.size() + 1) : std::string(".")) + (c.dir ? "/" : "");
            const std::string line = (c.type == FileChange::kCreated ? "+" : c.type == FileChange::kDeleted ? "-" : "~") + name;
            if (std::ranges::find(out, line) == out.end() && std::ranges::find(out, "+" + name) == out.end()) out.push_back(line);
            quiet = 0;
        }
        if (out.size() >= want) ++quiet;
        ::usleep(10'000);
    }
    std::ranges::sort(out, {}, [](const std::string& s) { return s.substr(1); });
    std::string all;
    for (const std::string& s : out) all += (all.empty() ? "" : " ") + s;
    return all;
}

static PathWatchSpec spec(const std::string& name, bool recursive = false, bool ready = false, u32 quiet = 50) {
    PathWatchSpec s;
    s.path = name.empty() ? top : top + "/" + name;
    s.recursive = recursive;
    s.ready = ready;
    s.quiet_ms = quiet;
    return s;
}

int main() {
    std::string dir = (fs::temp_directory_path() / "blit-pathwatch-XXXXXX").string();
    if (!::mkdtemp(dir.data())) return 1;
    top = fs::canonical(dir).string();
    const auto settle = [] { ::usleep(150'000); };  // (a watch is under way: it is made on a thread)

    {
        PathWatch w(spec("a.txt"));
        settle();
        check("a file that is not there: nothing", changes(w, 0), "");
        write("a.txt", "one");
        check("made", changes(w, 1), "+a.txt");
        write("a.txt", "more", "ab");
        check("written to", changes(w, 1), "~a.txt");
        write("a.new", "put in its place");
        fs::rename(top + "/a.new", top + "/a.txt");
        check("another put in its place", changes(w, 1), "~a.txt");
        write("b.txt", "beside it");
        check("the file beside it is not its", changes(w, 0), "");
        fs::remove(top + "/a.txt");
        check("taken away", changes(w, 1), "-a.txt");
    }
    {
        // (Told of each change, by one who only takes them.)
        std::atomic<int> told = 0;
        PathWatchSpec s = spec("t.txt");
        s.notify = [&told] { ++told; };
        PathWatch w(std::move(s));
        settle();
        std::string all;
        for (int k = 1; k <= 3; ++k) {
            write("t.txt", std::string(static_cast<size_t>(k), 'x'));
            for (int i = 0; i < 1000 && told < k; ++i) ::usleep(10'000);
            all += std::to_string(told) + " ";
            (void)w.take();
        }
        check("each change told of", all, "1 2 3 ");
        fs::remove(top + "/t.txt");
    }
    {
        PathWatch w(spec("deep/er/x.bin"));
        settle();
        fs::create_directories(top + "/deep/er");
        settle();
        write("deep/er/x.bin", "x");
        check("its folder made first", changes(w, 1), "+deep/er/x.bin");
        fs::remove_all(top + "/deep");
        check("and gone with it", changes(w, 1), "-deep/er/x.bin");
    }
    {
        fs::create_directories(top + "/saved");
        write("saved/a.txt", "one");
        PathWatch w(spec("saved"));
        settle();
        write("saved/.a.txt.blit-x9YzA1", "two");
        write("saved/b.txt.blit-tmp", "two");
        check("a save under way: nothing", changes(w, 0), "");
        fs::rename(top + "/saved/.a.txt.blit-x9YzA1", top + "/saved/a.txt");
        fs::rename(top + "/saved/b.txt.blit-tmp", top + "/saved/b.txt");
        check("and in place: the file, not what it was written in", changes(w, 2), "~saved/a.txt +saved/b.txt");
        write("saved/.a.blit-notes", "x");
        check("a name only like one", changes(w, 1), "+saved/.a.blit-notes");
        fs::remove_all(top + "/saved");
    }
    {
        PathWatch there(spec("b.txt", false, true));
        check("ready: there already", changes(there, 1), "+b.txt");
        PathWatch w(spec("slow.bin", false, true, 400));
        settle();
        for (int i = 0; i < 6; ++i) {
            write("slow.bin", "part", "ab");
            ::usleep(100'000);
        }
        check("ready: not while it is written", std::to_string(w.take().size()), "0");
        check("ready: once it is whole", changes(w, 1), "+slow.bin");
        check("its size then", std::to_string(fs::file_size(top + "/slow.bin")), "24");
        write("slow.bin", "again", "ab");
        check("and told once", changes(w, 0), "");
    }
    fs::create_directories(top + "/w/sub");
    write("w/one", "1");
    write("w/sub/two", "2");
    {
        PathWatch flat(spec("w")), deep(spec("w", true));
        settle();
        write("w/three", "3");
        write("w/one", "changed");
        write("w/sub/two", "changed");
        check("a folder's files", changes(flat, 2), "~w/one +w/three");
        check("and its folders'", changes(deep, 3), "~w/one ~w/sub/two +w/three");
        fs::create_directories(top + "/w/new/in");
        write("w/new/in/four", "4");
        check("a folder made: only it", changes(flat, 1), "+w/new/");
        check("and all in it", changes(deep, 3), "+w/new/ +w/new/in/ +w/new/in/four");
        write("w/new/in/five", "5");
        check("which is watched too", changes(deep, 1), "+w/new/in/five");
        fs::create_directories(top + "/w/.git/objects");
        write("w/.git/objects/x", "x");
        check("not what git keeps", changes(deep, 1), "+w/.git/");
        fs::remove_all(top + "/w/new");
        check("taken away", changes(deep, 4), "-w/new/ -w/new/in/ -w/new/in/five -w/new/in/four");
        fs::remove_all(top + "/w");
        const std::string gone = changes(flat, 5);
        check("the folder itself", gone.contains("-w/ ") && gone.contains("-w/one") ? "gone" : gone, "gone");
        fs::create_directories(top + "/w");
        write("w/back", "b");
        const std::string back = changes(flat, 2);
        check("and made again", back, "+w/ +w/back");
    }

    // ---- a file asked for by itself moved away: only its own watch goes
    {
        fs::create_directories(top + "/p/closed");
        write("p/open.txt", "o");
        DirWatch w;
        w.watch(top + "/p");
        w.add(top + "/p/closed");
        w.file(top + "/p/open.txt");
        settle();
        const auto heard = [&](const std::string& in) {  // (10 s at most)
            for (int i = 0; i < 1000; ++i, ::usleep(10'000))
                if (std::ranges::contains(w.take().dirs, in)) return true;
            return false;
        };
        fs::rename(top + "/p/open.txt", top + "/p/moved.txt");
        check("a file moved: its folder told", heard(top + "/p") ? "heard" : "not", "heard");
        settle();
        w.take();
        write("p/closed/new.txt", "n");
        check("a folder beside it, not read again: still watched", heard(top + "/p/closed") ? "heard" : "not", "heard");
        write("p/new.txt", "n");
        check("and its own", heard(top + "/p") ? "heard" : "not", "heard");
    }
    // ---- folders looked at now and then, as those on a network are, where
    // the system says nothing of what another machine writes
    {
        fs::create_directories(top + "/net/sub");
        write("net/open.txt", "o");
        DirWatch w;
        w.set_poll(DirWatch::kPollAlways, 100);
        w.watch(top + "/net");
        w.add(top + "/net/sub");
        w.file(top + "/net/open.txt");
        const auto heard = [&](const std::string& in) {  // (10 s at most)
            for (int i = 0; i < 1000; ++i, ::usleep(10'000))
                if (std::ranges::contains(w.take().dirs, in)) return true;
            return false;
        };
        ::usleep(500'000);  // (looked at once)
        w.take();
        write("net/sub/new.txt", "n");
        check("looked at: a file made", heard(top + "/net/sub") ? "heard" : "not", "heard");
        write("net/open.txt", "longer");
        check("looked at: an open file written", heard(top + "/net") ? "heard" : "not", "heard");
    }
    fs::remove_all(top);
    if (failed) return 1;
    std::puts("pathwatch: ok");
    return 0;
}
