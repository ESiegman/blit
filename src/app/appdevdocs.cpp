// DevDocs sets in the Docs tab: "Download a DevDocs set…" lists DevDocs'
// sets (its docs.json) and fetches the one chosen (its index.json and
// db.json) into blit's cache, on request only; from then on, with no
// network, its entries are among "Search the documentation"'s, K in C and
// C++ looks a name up in its C and C++ sets first, and a page is read from
// the set (its HTML through the reader, htmldoc.hpp), its links to the
// set's other pages (devdocs://SLUG/PATH) followed in it.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "amount.hpp"
#include "appdevdocs.hpp"
#include "config.hpp"
#include "netlog.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "docsearch.hpp"
#include "docsources.hpp"
#include "fsio.hpp"
#include "htmldoc.hpp"
#include "json.hpp"
#include "wake.hpp"

namespace blit {

struct DevDocs {
    struct Entry {
        std::string name, path, type;
    };
    struct Set {
        std::string slug, name;
        std::vector<Entry> entries;  // (from its index.json, read when first asked)
        std::shared_ptr<std::map<std::string, std::string>> pages;  // path -> HTML (db.json, read when first opened)
        bool read = false;
    };
    std::map<std::string, Set> sets;  // (by slug: those downloaded)
    bool listed = false;
    // (a fetch under way, on its thread: what it said, taken on the main thread)
    struct Fetch {
        std::mutex mu;
        bool done = false;
        std::string what, slug, out, why;  // what: "list" or "set"
        std::jthread th;
        ~Fetch() {  // (its own thread may hold it last, for a moment: then it is let go)
            if (th.joinable() && th.get_id() == std::this_thread::get_id()) th.detach();
        }
    };
    std::vector<std::shared_ptr<Fetch>> fetches;
};

namespace {

std::string devdocs_dir() { return cache_dir() + "/docs/devdocs"; }

// Where DevDocs is (docs.devdocs: another, a mirror or a test's stand-in;
// else BLIT_DEVDOCS_URL, which the tests set so that a command run from
// them never reaches the network; else DevDocs' own).
std::string devdocs_base(const std::string& base) {
    if (!base.empty()) return base;
    const char* e = std::getenv("BLIT_DEVDOCS_URL");
    return e && *e ? std::string(e) : std::string();
}
std::string list_url(const std::string& setting) {
    const std::string base = devdocs_base(setting);
    return base.empty() ? std::string("https://devdocs.io/docs.json") : base + "/docs.json";
}
std::string set_url(const std::string& setting, const std::string& slug, const char* file) {
    const std::string base = devdocs_base(setting);
    return (base.empty() ? std::string("https://documents.devdocs.io") : base) + "/" + slug + "/" + file;
}

std::string set_name(const std::string& slug) {
    std::string name;
    fs_read(devdocs_dir() + "/" + slug + "/name", &name);
    return name.empty() ? slug : name;
}

// A set's index (false: it has none that can be read).
bool read_index(const std::string& slug, std::vector<DevDocs::Entry>* out) {
    std::string text;
    json::Doc doc;
    if (!fs_read(devdocs_dir() + "/" + slug + "/index.json", &text, 64u << 20) || !doc.parse(text)) return false;
    for (const json::Value x : doc.root()["entries"]) out->push_back({std::string(x["name"].str()), std::string(x["path"].str()), std::string(x["type"].str())});
    return true;
}

const std::vector<DevDocs::Entry>& entries_of(DevDocs::Set& s) {
    if (!s.read) s.read = true, (void)read_index(s.slug, &s.entries);
    return s.entries;
}

}  // namespace

DevDocs& DevDocsFeature::sets() {
    if (!sets_) sets_ = std::make_shared<DevDocs>();
    DevDocs& dd = *sets_;
    if (!dd.listed) {  // (the sets downloaded before: their names)
        dd.listed = true;
        for (const FsEntry& e : fs_list(devdocs_dir())) {
            if (!e.dir || dd.sets.contains(e.name)) continue;
            if (fs_kind(devdocs_dir() + "/" + e.name + "/index.json") != 1) continue;
            DevDocs::Set s;
            s.slug = e.name;
            s.name = set_name(e.name);
            dd.sets.emplace(e.name, std::move(s));
        }
    }
    return dd;
}

// (On a thread: curl's output, or why not, then the main thread woken.)
void DevDocsFeature::fetch(const std::string& what, const std::string& slug, const std::string& script) {
    auto f = std::make_shared<DevDocs::Fetch>();
    f->what = what;
    f->slug = slug;
    sets().fetches.push_back(f);
    // (The thread has the Fetch by its address, not a share of it: the
    // main thread keeps it until it has joined the thread, in done() or
    // ~DevDocsFeature, so its jthread is never let go of, and joined, from
    // the thread itself, which ends in std::terminate.)
    DevDocs::Fetch* fp = f.get();
    f->th = std::jthread([fp, script](std::stop_token stop) {
        EngineSpec es;
        es.argv = {"/bin/sh", "-c", script};
        es.timeout_ms = 600'000;
        std::string out, err;
        std::mutex m;
        EngineExit ex;
        auto e = Engine::run(
            std::move(es),
            [&](std::string_view line, Engine::Stream st) {
                std::lock_guard l(m);
                (st == Engine::kErr ? err : out).append(line).push_back('\n');
            },
            [&](const EngineExit& x) {
                std::lock_guard l(m);
                ex = x;
            });
        while (!e->wait(100))
            if (stop.stop_requested()) e->cancel();  // (blit going: curl stopped)
        std::lock_guard l(fp->mu);
        fp->out = std::move(out);
        if (!ex.started || ex.code != 0) fp->why = !ex.started ? ex.error : err.empty() ? "curl failed" : err.substr(0, err.find('\n'));
        fp->done = true;
        post_wake(Wake::kDocs);
    });
}

// Fetches still going are stopped and waited for (their threads have them
// by address).
DevDocsFeature::~DevDocsFeature() {
    if (!sets_) return;
    for (const std::shared_ptr<DevDocs::Fetch>& f : sets_->fetches) f->th.request_stop();
    for (const std::shared_ptr<DevDocs::Fetch>& f : sets_->fetches)
        if (f->th.joinable()) f->th.join();
}

bool DevDocsFeature::busy() const { return sets_ && !sets_->fetches.empty(); }

// "Download a DevDocs set…": DevDocs' list of sets, one chosen fetched.
void DevDocsFeature::choose() {
    status_.notify("Asking DevDocs for its sets\xE2\x80\xA6");
    net_log("DevDocs list", list_url(workspace_.config().docs_devdocs));
    fetch("list", {}, "curl -fsSL --max-time 30 -A blit " + sh_word(list_url(workspace_.config().docs_devdocs)));
}

// (Wake::kDocs) a fetch of DevDocs' has ended.
void DevDocsFeature::done() {
    if (!sets_) return;
    DevDocs& dd = *sets_;
    for (auto it = dd.fetches.begin(); it != dd.fetches.end();) {
        std::shared_ptr<DevDocs::Fetch> f = *it;
        {
            std::lock_guard l(f->mu);
            if (!f->done) {
                ++it;
                continue;
            }
        }
        it = dd.fetches.erase(it);
        f->th.join();  // (it has said it is done: it ends at once)
        if (f->what == "list") {
            status_.unnotify("Asking DevDocs for its sets\xE2\x80\xA6");
            json::Doc doc;
            if (!f->why.empty() || !doc.parse(f->out)) {
                status_.notify("DevDocs' list of sets could not be read" + (f->why.empty() ? std::string() : ": " + f->why), 1);
                continue;
            }
            struct Choice {
                std::string slug, name;
            };
            std::vector<Choice> choices;
            std::vector<std::string> items;
            for (const json::Value s : doc.root()) {
                const std::string slug(s["slug"].str()), name(s["name"].str()), version(s["version"].str());
                if (slug.empty()) continue;
                const i64 bytes = s["db_size"].integer();
                choices.push_back({slug, name + (version.empty() ? "" : " " + version)});
                items.push_back(choices.back().name + (bytes > 0 ? "  \xC2\xB7 " + size_text(static_cast<u64>(bytes)) : std::string()) +
                                (sets().sets.contains(slug) ? "  \xC2\xB7 downloaded" : ""));
            }
            status_.choose("DevDocs set to download", std::move(items), [this, choices](int i) {
                if (i < 0 || static_cast<size_t>(i) >= choices.size()) return;
                const auto& c = choices[static_cast<size_t>(i)];
                const std::string dir = devdocs_dir() + "/" + c.slug;
                std::string err;
                if (!fs_mkdirs(dir, &err)) return status_.notify(err, 1);
                if (!fs_write(dir + "/name", c.name, &err)) return status_.notify(err, 1);
                status_.notify("Downloading DevDocs' " + c.name + "\xE2\x80\xA6");
                const std::string base = workspace_.config().docs_devdocs;
                net_log("DevDocs set", set_url(base, c.slug, "db.json"));
                fetch("set", c.slug,
                              "cd " + sh_word(dir) + " && curl -fsSL --max-time 600 -A blit -o index.json.part " + sh_word(set_url(base, c.slug, "index.json")) +
                                  " && curl -fsSL --max-time 600 -A blit -o db.json.part " + sh_word(set_url(base, c.slug, "db.json")) +
                                  " && mv index.json.part index.json && mv db.json.part db.json");
            });
            continue;
        }
        // A set downloaded: read again (its index), said.
        std::string name;
        fs_read(devdocs_dir() + "/" + f->slug + "/name", &name);
        status_.unnotify("Downloading DevDocs' " + name + "\xE2\x80\xA6");
        if (!f->why.empty()) {
            status_.notify("DevDocs' " + name + " could not be downloaded: " + f->why, 1);
            continue;
        }
        dd.sets.erase(f->slug);
        dd.listed = false;
        DevDocs& again = sets();
        const auto s = again.sets.find(f->slug);
        status_.notify("DevDocs' " + name + " downloaded: " + std::to_string(s == again.sets.end() ? 0 : entries_of(s->second).size()) + " entries");
    }
}

// A set's page by its path ("container/vector#x"): its HTML from the set's db.json, read.
bool DevDocsFeature::open(const std::string& slug, const std::string& path, const std::string& title) {
    DevDocs& dd = sets();
    const auto it = dd.sets.find(slug);
    if (it == dd.sets.end()) return false;
    DevDocs::Set& s = it->second;
    if (!s.pages) {
        std::string text;
        json::Doc doc;
        if (!fs_read(devdocs_dir() + "/" + slug + "/db.json", &text, 512u << 20) || !doc.parse(text)) return status_.notify("DevDocs' " + s.name + " cannot be read", 1), true;
        auto pages = std::make_shared<std::map<std::string, std::string>>();
        for (const json::Value p : doc.root()) pages->emplace(std::string(p.key()), std::string(p.str()));
        s.pages = std::move(pages);
    }
    const std::string page = path.substr(0, path.find('#'));
    const auto p = s.pages->find(page);
    if (p == s.pages->end()) return status_.notify("No page " + page + " in DevDocs' " + s.name, 1), true;
    const HtmlDoc h = html_read(p->second, "devdocs://" + slug + "/" + path);
    panels_.open_page(title.empty() ? (h.title.empty() ? page : h.title) : title, h.markdown, "devdocs://" + slug + "/" + path);
    return true;
}

// K's lookup in the sets of a language ("cpp", "c"): the name (with its
// scope: std::vector) as an entry; false if none has it.
bool DevDocsFeature::lookup(const std::vector<std::string>& slugs, const std::string& name) {
    DevDocs& dd = sets();
    for (const std::string& want : slugs)
        for (auto& [slug, s] : dd.sets) {
            if (slug != want && !slug.starts_with(want + "~")) continue;  // (cpp, or a version of it: cpp~20)
            for (const DevDocs::Entry& e : entries_of(s))
                if (e.name == name || e.name == name + "()" || (name.find("::") == std::string::npos && e.name == "std::" + name)) return open(slug, e.path, e.name);
        }
    return false;
}

std::string DevDocsFeature::names_stamp() {
    std::string out;
    for (const FsEntry& e : fs_list(devdocs_dir()))
        if (const std::string stamp = doc_file_stamp(devdocs_dir() + "/" + e.name + "/index.json"); !stamp.empty()) out += e.name + " " + stamp + "\n";
    return out;
}

void DevDocsFeature::names(DocNames* to) {
    for (const FsEntry& e : fs_list(devdocs_dir())) {
        std::vector<DevDocs::Entry> entries;
        if (!e.dir || !read_index(e.name, &entries)) continue;
        const u32 set = to->add_set(set_name(e.name) + " \xC2\xB7 DevDocs", "devdocs:" + e.name, doc_set_language(e.name));
        for (const DevDocs::Entry& x : entries) to->add(set, x.name, x.type, x.path);
    }
}

}  // namespace blit
