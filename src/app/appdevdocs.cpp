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

#include "amount.hpp"
#include "appdevdocs.hpp"
#include "config.hpp"
#include "build.hpp"
#include "docsearch.hpp"
#include "docsources.hpp"
#include "fsio.hpp"
#include "htmldoc.hpp"
#include "json.hpp"
#include "webget.hpp"

namespace blit {

struct DevDocs {
    struct Entry {
        std::string name, path, type;
    };
    struct Set {
        std::string slug, name;
        std::vector<Entry> entries;  // (from its index.json, read when first asked)
        std::map<std::string, std::pair<u64, u64>> pages;  // each page's place in db.json (looked through when one is first opened)
        std::string stamp;    // (the db.json they are places in: doc_file_stamp)
        bool looking = false;  // (it is being looked through, for the page wanted:)
        std::string want, want_title;
        bool read = false;
    };
    std::map<std::string, Set> sets;  // (by slug: those downloaded)
    bool listed = false;
    int fetching = 0;  // (fetches of DevDocs' under way)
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

// Something fetched on a worker (what it gives back: why it failed), then `then`.
void DevDocsFeature::fetch(std::function<std::string(std::stop_token)> get, std::function<void(const std::string& why)> then) {
    ++sets().fetching;
    tasks_.job([this, get = std::move(get), then = std::move(then)](std::stop_token stop) -> std::function<void()> {
        const std::string why = get(stop);  // (blit going: curl stopped)
        return [this, then, why] {
            --sets_->fetching;
            then(why);
        };
    });
}

bool DevDocsFeature::busy() const {
    return sets_ && (sets_->fetching || std::ranges::any_of(sets_->sets, [](const auto& s) { return s.second.looking; }));
}

// "Download a DevDocs set…": DevDocs' list of sets, one chosen fetched.
void DevDocsFeature::choose() {
    status_.notify("Asking DevDocs for its sets\xE2\x80\xA6");
    auto list = std::make_shared<std::string>();
    fetch(
        [url = list_url(workspace_.config().docs_devdocs), list](const std::stop_token& stop) {
            std::string why;
            web_text({.what = "DevDocs list", .url = url}, list.get(), &why, stop);
            return why;
        },
        [this, list](const std::string& why) { choose_of(*list, why); });
}

void DevDocsFeature::choose_of(const std::string& out, const std::string& why) {
    status_.unnotify("Asking DevDocs for its sets\xE2\x80\xA6");
    json::Doc doc;
    if (!why.empty() || !doc.parse(out)) return status_.notify("DevDocs' list of sets could not be read" + (why.empty() ? std::string() : ": " + why), 1);
    struct Choice {
        std::string slug, name;
    };
    std::vector<Choice> choices;
    std::vector<std::string> items;
    for (const json::Value s : doc.root()) {
        const std::string slug(s["slug"].str()), name(s["name"].str()), version(s["version"].str());
        if (slug.empty() || slug == "." || slug == ".." || slug.find('/') != std::string::npos) continue;  // (it names a folder of the cache)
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
        fetch(
            [dir, index = set_url(base, c.slug, "index.json"), db = set_url(base, c.slug, "db.json")](const std::stop_token& stop) {
                // (The index put in place last, so that it is never one of other pages than are there.)
                const std::string to = dir + "/index.json", next = dir + "/index.json.next";
                std::string said;
                if (web_get({.what = "DevDocs set", .url = index, .seconds = 600}, next, &said, stop) && web_get({.what = "DevDocs set", .url = db, .seconds = 600}, dir + "/db.json", &said, stop) &&
                    std::rename(next.c_str(), to.c_str()) != 0)
                    said = "cannot write " + to;
                std::remove(next.c_str());
                return said;
            },
            [this, slug = c.slug](const std::string& failed) { downloaded(slug, failed); });
    });
}

// A set downloaded: read again (its index), said.
void DevDocsFeature::downloaded(const std::string& slug, const std::string& why) {
    std::string name;
    fs_read(devdocs_dir() + "/" + slug + "/name", &name);
    status_.unnotify("Downloading DevDocs' " + name + "\xE2\x80\xA6");
    if (!why.empty()) return status_.notify("DevDocs' " + name + " could not be downloaded: " + why, 1);
    sets_->sets.erase(slug);
    sets_->listed = false;
    DevDocs& again = sets();
    const auto s = again.sets.find(slug);
    status_.notify("DevDocs' " + name + " downloaded: " + std::to_string(s == again.sets.end() ? 0 : entries_of(s->second).size()) + " entries");
}

// A set's page by its path ("container/vector#x"): its HTML from the set's
// db.json, which may be hundreds of MB: only where each page is in it is
// kept, found on a worker, and the page's own bytes read.
bool DevDocsFeature::open(const std::string& slug, const std::string& path, const std::string& title) {
    DevDocs& dd = sets();
    const auto it = dd.sets.find(slug);
    if (it == dd.sets.end()) return false;
    DevDocs::Set& s = it->second;
    const std::string file = devdocs_dir() + "/" + slug + "/db.json";
    if (!s.looking && !s.stamp.empty() && s.stamp == doc_file_stamp(file)) return show(slug, path, title), true;
    s.want = path, s.want_title = title;
    if (s.looking) return true;  // (this page then, in place of the one asked for before)
    s.looking = true;
    const std::string said = "Reading DevDocs' " + s.name + "\xE2\x80\xA6";
    status_.notify(said);
    tasks_.job([this, slug, file, said](std::stop_token) -> std::function<void()> {
        auto pages = std::make_shared<std::map<std::string, std::pair<u64, u64>>>();
        std::string text, stamp = doc_file_stamp(file);
        std::vector<DevDocsPage> found;
        if (!fs_read(file, &text, 512u << 20) || !devdocs_pages(text, &found)) stamp.clear();
        for (DevDocsPage& p : found) pages->emplace(std::move(p.path), std::pair{p.at, p.len});
        return [this, slug, said, pages, stamp] {
            status_.unnotify(said);
            const auto at = sets().sets.find(slug);
            if (at == sets().sets.end() || !at->second.looking) return;  // (downloaded again meanwhile)
            DevDocs::Set& now = at->second;
            now.looking = false;
            now.stamp = stamp;
            if (stamp.empty()) return status_.notify("DevDocs' " + now.name + " cannot be read", 1);
            now.pages = std::move(*pages);
            show(slug, now.want, now.want_title);
        };
    });
    return true;
}

// A page of a set whose pages' places are known.
void DevDocsFeature::show(const std::string& slug, const std::string& path, const std::string& title) {
    const DevDocs::Set& s = sets().sets.at(slug);
    const std::string page = path.substr(0, path.find('#'));
    const auto p = s.pages.find(page);
    if (p == s.pages.end()) return status_.notify("No page " + page + " in DevDocs' " + s.name, 1);
    std::string html, why;
    json::Doc doc;
    if (!fs_read_range(devdocs_dir() + "/" + slug + "/db.json", p->second.first, p->second.second, 512u << 20, &html, &why, {}) || !doc.parse("[" + html + "]"))
        return status_.notify("DevDocs' " + s.name + " cannot be read" + (why.empty() ? "" : ": " + why), 1);
    const HtmlDoc h = html_read(std::string(doc.root().at(0).str()), "devdocs://" + slug + "/" + path);
    panels_.open_page(title.empty() ? (h.title.empty() ? page : h.title) : title, h.markdown, "devdocs://" + slug + "/" + path);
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
