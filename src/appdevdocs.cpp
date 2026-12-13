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
#include <mutex>
#include <thread>

#include "app.hpp"
#include "netlog.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "htmldoc.hpp"
#include "json.hpp"
#include "wake.hpp"

namespace blit {

struct DevDocs {
    struct Set {
        std::string slug, name;
        std::vector<std::pair<std::string, std::string>> entries;  // (name, path) from its index.json
        std::shared_ptr<std::map<std::string, std::string>> pages;  // path -> HTML (db.json, read when first opened)
        bool read = false;
    };
    std::map<std::string, Set> sets;  // (by slug: those downloaded, read from the cache when first asked)
    bool listed = false;
    // (a fetch under way, on its thread: what it said, taken on the main thread)
    struct Fetch {
        std::mutex mu;
        bool done = false;
        std::string what, slug, out, why;  // what: "list" or "set"
        std::jthread th;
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

}  // namespace

DevDocs& App::devdocs() {
    if (!devdocs_) devdocs_ = std::make_shared<DevDocs>();
    DevDocs& dd = *devdocs_;
    if (!dd.listed) {  // (the sets downloaded before: their indexes, read once)
        dd.listed = true;
        for (const FsEntry& e : fs_list(devdocs_dir())) {
            if (!e.dir || dd.sets.contains(e.name)) continue;
            std::string text;
            json::Doc doc;
            if (!fs_read(devdocs_dir() + "/" + e.name + "/index.json", &text, 64u << 20) || !doc.parse(text)) continue;
            DevDocs::Set s;
            s.slug = e.name;
            std::string name;
            fs_read(devdocs_dir() + "/" + e.name + "/name", &name);
            s.name = name.empty() ? e.name : name;
            for (const json::Value x : doc.root()["entries"]) s.entries.emplace_back(x["name"].str(), x["path"].str());
            dd.sets.emplace(e.name, std::move(s));
        }
    }
    return dd;
}

// (On a thread: curl's output, or why not, then the main thread woken.)
void App::devdocs_fetch(const std::string& what, const std::string& slug, const std::string& script) {
    auto f = std::make_shared<DevDocs::Fetch>();
    f->what = what;
    f->slug = slug;
    devdocs().fetches.push_back(f);
    f->th = std::jthread([f, script](std::stop_token) {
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
        while (!e->wait(100)) {}
        std::lock_guard l(f->mu);
        f->out = std::move(out);
        if (!ex.started || ex.code != 0) f->why = !ex.started ? ex.error : err.empty() ? "curl failed" : err.substr(0, err.find('\n'));
        f->done = true;
        post_wake(Wake::kDocs);
    });
}

// "Download a DevDocs set…": DevDocs' list of sets, one chosen fetched.
void App::devdocs_choose() {
    notify("Asking DevDocs for its sets\xE2\x80\xA6");
    net_log("DevDocs list", list_url(cfg_.docs_devdocs));
    devdocs_fetch("list", {}, "curl -fsSL --max-time 30 -A blit " + sh_word(list_url(cfg_.docs_devdocs)));
}

// (Wake::kDocs) a fetch of DevDocs' has ended.
void App::devdocs_done() {
    if (!devdocs_) return;
    DevDocs& dd = *devdocs_;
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
        if (f->what == "list") {
            unnotify("Asking DevDocs for its sets\xE2\x80\xA6");
            json::Doc doc;
            if (!f->why.empty() || !doc.parse(f->out)) {
                notify("DevDocs' list of sets could not be read" + (f->why.empty() ? std::string() : ": " + f->why), 1);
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
                items.push_back(choices.back().name + (bytes > 0 ? "  \xC2\xB7 " + std::to_string((bytes + (1 << 19)) >> 20) + " MB" : std::string()) +
                                (devdocs().sets.contains(slug) ? "  \xC2\xB7 downloaded" : ""));
            }
            find_choose_item("DevDocs set to download", std::move(items), [this, choices](int i) {
                if (i < 0 || static_cast<size_t>(i) >= choices.size()) return;
                const auto& c = choices[static_cast<size_t>(i)];
                const std::string dir = devdocs_dir() + "/" + c.slug;
                std::string err;
                if (!fs_mkdirs(dir, &err)) return notify(err, 1);
                if (!fs_write(dir + "/name", c.name, &err)) return notify(err, 1);
                notify("Downloading DevDocs' " + c.name + "\xE2\x80\xA6");
                const std::string base = cfg_.docs_devdocs;
                net_log("DevDocs set", set_url(base, c.slug, "db.json"));
                devdocs_fetch("set", c.slug,
                              "cd " + sh_word(dir) + " && curl -fsSL --max-time 600 -A blit -o index.json.part " + sh_word(set_url(base, c.slug, "index.json")) +
                                  " && curl -fsSL --max-time 600 -A blit -o db.json.part " + sh_word(set_url(base, c.slug, "db.json")) +
                                  " && mv index.json.part index.json && mv db.json.part db.json");
            });
            continue;
        }
        // A set downloaded: read again (its index), said.
        std::string name;
        fs_read(devdocs_dir() + "/" + f->slug + "/name", &name);
        unnotify("Downloading DevDocs' " + name + "\xE2\x80\xA6");
        if (!f->why.empty()) {
            notify("DevDocs' " + name + " could not be downloaded: " + f->why, 1);
            continue;
        }
        dd.sets.erase(f->slug);
        dd.listed = false;
        const DevDocs& again = devdocs();
        const auto s = again.sets.find(f->slug);
        notify("DevDocs' " + name + " downloaded: " + std::to_string(s == again.sets.end() ? 0 : s->second.entries.size()) + " entries");
    }
}

// A set's page by its path ("container/vector#x"): its HTML from the set's db.json, read.
bool App::devdocs_open(const std::string& slug, const std::string& path, const std::string& title) {
    DevDocs& dd = devdocs();
    const auto it = dd.sets.find(slug);
    if (it == dd.sets.end()) return false;
    DevDocs::Set& s = it->second;
    if (!s.pages) {
        std::string text;
        json::Doc doc;
        if (!fs_read(devdocs_dir() + "/" + slug + "/db.json", &text, 512u << 20) || !doc.parse(text)) return notify("DevDocs' " + s.name + " cannot be read", 1), true;
        auto pages = std::make_shared<std::map<std::string, std::string>>();
        for (const json::Value p : doc.root()) pages->emplace(std::string(p.key()), std::string(p.str()));
        s.pages = std::move(pages);
    }
    const std::string page = path.substr(0, path.find('#'));
    const auto p = s.pages->find(page);
    if (p == s.pages->end()) return notify("No page " + page + " in DevDocs' " + s.name, 1), true;
    const HtmlDoc h = html_read(p->second, "devdocs://" + slug + "/" + path);
    docs_open(title.empty() ? (h.title.empty() ? page : h.title) : title, h.markdown, "devdocs://" + slug + "/" + path);
    return true;
}

// K's lookup in the sets of a language ("cpp", "c"): the name (with its
// scope: std::vector) as an entry; false if none has it.
bool App::devdocs_lookup(const std::vector<std::string>& slugs, const std::string& name) {
    DevDocs& dd = devdocs();
    for (const std::string& want : slugs)
        for (const auto& [slug, s] : dd.sets) {
            if (slug != want && !slug.starts_with(want + "~")) continue;  // (cpp, or a version of it: cpp~20)
            for (const auto& [entry, path] : s.entries)
                if (entry == name || entry == name + "()" || (name.find("::") == std::string::npos && entry == "std::" + name))
                    return devdocs_open(slug, path, entry);
        }
    return false;
}

// Every set's entries, for "Search the documentation": "entry  · Set" and how to open it.
void App::devdocs_entries(std::vector<std::string>* items, std::vector<std::pair<std::string, std::string>>* where) {
    for (const auto& [slug, s] : devdocs().sets)
        for (const auto& [entry, path] : s.entries) {
            items->push_back(entry + "  \xC2\xB7 " + s.name);
            where->emplace_back(slug, path);
        }
}

}  // namespace blit
