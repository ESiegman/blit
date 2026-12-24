// A throwaway container, to try a problem in: "Open a throwaway container…"
// asks for an image, makes a container of it with a copy of the folder open
// (what git tracks and what is new, not what it ignores), and opens the copy
// as any container is opened (docker://NAME/work), with a terminal, builds
// and a debugger there. Nothing here is mounted in it, so the folder stays
// as it is. "Close the throwaway container" goes back to the folder, and the
// container goes, with its volumes, and its image where that was fetched for
// it. So it does when blit ends, however it ends (throwaway.hpp says how).
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <format>
#include <utility>

#include "appthrowaway.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "missing.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "termtabs.hpp"
#include "throwaway.hpp"

namespace blit {

struct ThrowawayFeature::Container {
    std::string name, engine, image;
    std::string from;  // the folder it has a copy of, gone back to
    Process script;    // its input held open for as long as the container is to be there
    std::string where() const { return engine + "://" + name; }
    void end() {
        for (int* fd : {&script.in, &script.out})
            if (*fd >= 0) ::close(std::exchange(*fd, -1));
    }
    Container() = default;
    Container(const Container&) = delete;
    Container& operator=(const Container&) = delete;
    ~Container() { end(); }
};

namespace {

// More of what the script says, onto *out: false once it says no more, or
// `stop`.
bool read_more(int fd, std::string* out, std::stop_token stop) {
    while (!stop.stop_requested()) {
        pollfd p{fd, POLLIN, 0};
        const int n = ::poll(&p, 1, 200);
        if (n == 0 || (n < 0 && errno == EINTR)) continue;
        char buf[4096];
        const ssize_t k = n < 0 ? -1 : ::read(fd, buf, sizeof buf);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        out->append(buf, static_cast<size_t>(k));
        return true;
    }
    return false;
}

bool file_there(const std::string& path) {
    struct stat st;
    return ::lstat(path.c_str(), &st) == 0;
}

// The folder's files put in the container's (false: why not).
bool copy_in(const std::string& engine, const std::string& name, const std::string& root, std::stop_token stop, std::string* why) {
    ProcessSpec git;
    git.argv = {"git", "ls-files", "-z", "-co", "--exclude-standard"};
    git.cwd = root;
    std::string listed;
    const bool tracked = process_run(std::move(git), &listed, 60'000, stop) == 0;
    struct stat st;
    const bool git_folder = tracked && ::stat((root + "/.git").c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    ProcessSpec copy;
    copy.argv = throwaway_copy(engine, name);
    copy.cwd = root;
    copy.in = copy.err = Stdio::kPipe;
    std::string out, err;
    if (process_run(std::move(copy), &out, 0, stop, throwaway_files(tracked, listed, git_folder, file_there, root), &err) == 0) return true;
    *why = throwaway_why(err);
    return false;
}

}  // namespace

// "Open a throwaway container…": the image asked for, from those here.
void ThrowawayFeature::open() {
    std::string host, there;
    if (const std::string* root = workspace_.open_folder(); root && split_remote(*root, &host, &there)) {
        if (throwaway_path(*root)) return status_.notify("The folder is in a throwaway container already", 1);
        return status_.notify("A throwaway container has a copy of a folder on this machine: this one is on " + machine_name(host), 1);
    }
    if (starting_) return status_.notify("A throwaway container is being made already", 1);
    tasks_.host_run({}, throwaway_images_script(), {}, [this](int, const std::string& out, const std::string&) {
        const ThrowawayImages has = throwaway_images_read(out);
        if (has.engine.empty()) return status_.notify(not_installed("docker", {}) + " (nor podman)", 2);
        if (!has.why.empty()) return status_.notify(has.why, 2);
        auto chosen = [this, engine = has.engine](const std::string& image) {
            if (!image.empty()) start(engine, image);
        };
        const char* const prompt = "Throwaway container of the image";
        if (has.images.empty()) {
            status_.ask(prompt, "", chosen);
        } else {
            status_.choose(prompt, has.images, [images = has.images, chosen](int i) {
                if (i >= 0 && static_cast<size_t>(i) < images.size()) chosen(images[static_cast<size_t>(i)]);
            });
            status_.choose_typed(chosen);
        }
        status_.find_ask_footer("Another's name can be typed: it is fetched, and removed with the container");
    });
}

void ThrowawayFeature::start(const std::string& engine, const std::string& image) {
    if (image.starts_with('-') || image.find_first_of(" \t'\"") != std::string::npos) return status_.notify(image + " is not an image's name", 1);
    auto c = std::make_shared<Container>();
    c->name = std::format("{}{:06x}", kThrowawayName, static_cast<u32>((now_ns() / 1000) ^ static_cast<u64>(::getpid())) & 0xFFFFFF);
    c->engine = engine, c->image = image;
    const std::string* const root = workspace_.open_folder();
    const std::string copied = root ? *root : std::string();
    c->from = root ? *root : workspace_.default_workdir();
    starting_ = true;
    const std::string making = "Making a throwaway container of " + image + "\xE2\x80\xA6";
    status_.notify(making);
    tasks_.job([this, c, copied, making, queue = tasks_.main_queue().handle()](std::stop_token stop) -> std::function<void()> {
        std::string why;
        ProcessSpec spec;
        spec.argv = throwaway_script(c->engine, c->image, c->name);
        spec.in = spec.out = Stdio::kPipe;
        spec.session = true;
        bool up = false;
        if (!process_start(spec, &c->script, &why)) {
            why = "sh: " + why;
        } else {
            std::string said;
            bool fetching = false;
            for (;;) {
                up = said.find("BLIT-UP\n") != std::string::npos;
                if (up || !read_more(c->script.out, &said, stop)) break;
                if (!fetching && said.find("BLIT-FETCH\n") != std::string::npos) {
                    fetching = true;
                    (void)queue.post([this, image = c->image] { status_.notify("Fetching " + image + "\xE2\x80\xA6"); });
                }
            }
            const size_t failed = said.find("BLIT-FAILED\n");
            if (!up) why = throwaway_why(failed == std::string::npos ? std::string_view() : std::string_view(said).substr(failed + 12));
            if (up && !copied.empty() && !copy_in(c->engine, c->name, copied, stop, &why)) why = "the folder could not be copied into it: " + why, up = false;
        }
        if (!up) c->end();
        return [this, c, up, why, making, copied] {
            starting_ = false;
            status_.unnotify(making);
            if (!up) return status_.notify("No throwaway container of " + c->image + ": " + why, 2);
            open_.push_back(c);
            session_.open_project(c->where() + throwaway_folder());
            status_.notify((copied.empty() ? std::string("In") : "On a copy of " + copied.substr(copied.rfind('/') + 1) + ", in") + " a throwaway container of " + c->image +
                           ": it goes, with what is changed in it, when it is closed or blit quits");
        };
    });
}

// "Close the throwaway container": the one the folder is in, else the last
// made; the folder it was a copy of opened again.
void ThrowawayFeature::close() {
    if (open_.empty()) return status_.notify("There is no throwaway container");
    const std::string* const root = workspace_.open_folder();
    auto at = std::ranges::find_if(open_, [&](const auto& c) { return root && root->starts_with(c->where() + "/"); });
    const bool here = at != open_.end();
    if (!here) at = open_.end() - 1;
    const std::shared_ptr<Container> c = *at;
    if (!status_.confirm("Close the throwaway container of " + c->image + "? What was changed in it goes with it.", "Close")) return;
    std::erase(open_, c);
    // (Its tabs and terminals first: nothing in it is to be kept.)
    std::vector<u64> tabs;
    for (Doc* d : docs_.open_docs())
        if ((d->term ? TermTabs::folder(*d->term) : d->ed.path).starts_with(c->where() + "/")) tabs.push_back(d->id);
    for (const u64 id : tabs) layout_.doc_close_forced(id);
    if (here && !c->from.empty()) session_.open_project(c->from);
    status_.notify("Closing the throwaway container\xE2\x80\xA6");
    tasks_.job([this, c](std::stop_token) -> std::function<void()> {
        c->end();
        const bool gone = process_wait(c->script.pid, 30'000) != kProcessRunning;
        return [this, c, gone] {
            if (gone) status_.notify("The throwaway container of " + c->image + " is gone");
            else status_.notify(c->engine + " has not removed " + c->name + " yet", 1);
        };
    });
}

std::string ThrowawayFeature::dump() const {
    std::string out;
    for (const auto& c : open_) out += (out.empty() ? "" : " | ") + c->name + " " + c->image;
    return out.empty() ? "no throwaway container" : out;
}

}  // namespace blit
