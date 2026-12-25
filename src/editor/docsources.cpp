// The sources "Search the documentation" asks (docsources.hpp).
#include "docsources.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <charconv>
#include <map>

#include "datafile.hpp"
#include "doclib.hpp"
#include "findmore.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostDocs = 5000;       // a project's documents read,
constexpr u64 kLargestDoc = 1u << 20;    // each no larger than this,
constexpr u64 kMostText = 64u << 20;     // and this much of them in all
constexpr u64 kSayEvery = 150'000'000;   // (ns: how often what has been read so far is searched)

}  // namespace

std::string doc_file_stamp(const std::string& path, u64* size) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return {};
    if (size) *size = static_cast<u64>(st.st_size);
#if defined(__APPLE__)
    const timespec& t = st.st_mtimespec;
#else
    const timespec& t = st.st_mtim;
#endif
    return std::to_string(st.st_size) + " " + std::to_string(t.tv_sec) + "." + std::to_string(t.tv_nsec);
}

std::string DocFinder::wrong() const {
    std::lock_guard l(mu_);
    return wrong_;
}

void DocFinder::say(std::string wrong) {
    std::lock_guard l(mu_);
    wrong_ = std::move(wrong);
}

// ------------------------------------------------------------------ docsets

void DocSetFinder::look(std::stop_token, const std::function<void()>&) {
    std::string now = stamp_();
    {
        std::lock_guard l(mu_);
        if (names_ && now == at_) return;
    }
    auto names = std::make_shared<DocNames>();
    std::string wrong;
    read_(names.get(), &wrong);
    at_ = std::move(now);
    say(std::move(wrong));
    std::lock_guard l(mu_);
    names_ = std::move(names);
}

bool DocSetFinder::find(const DocAsk& ask, std::vector<DocHit>* out) {
    std::shared_ptr<const DocNames> names;
    {
        std::lock_guard l(mu_);
        names = names_;
    }
    if (!names) return false;
    *out = names->find(DocSource::kSets, ask.words, ask.lang, ask.most);
    return true;
}

// ---------------------------------------------------------------- man pages

void DocManFinder::look(std::stop_token stop, const std::function<void()>&) {
    std::string out, err, why;
    int code = 0;
    const bool ran = engine_capture(host_,
                                    {"/bin/sh", "-c",
                                     "p=$(manpath 2>/dev/null); [ -n \"$p\" ] || p=${MANPATH:-/usr/local/share/man:/usr/share/man}; "
                                     "for d in $(echo \"$p\" | tr ':' ' '); do for s in \"$d\"/man*; do [ -d \"$s\" ] && ls \"$s\"; done; done 2>/dev/null; exit 0"},
                                    {}, 30'000, stop, &out, &err, &code, &why);
    if (stop.stop_requested()) return;
    say(ran ? std::string() : "The man pages" + (host_.empty() ? std::string() : " on " + host_) + " could not be listed: " + why);
    auto pages = std::make_shared<const std::vector<std::string>>(man_page_names(out));
    std::lock_guard l(mu_);
    if ((!ran && pages_) || (pages_ && *pages_ == *pages)) return;  // (as they were)
    pages_ = std::move(pages);
}

bool DocManFinder::find(const DocAsk& ask, std::vector<DocHit>* out) {
    std::shared_ptr<const std::vector<std::string>> pages;
    {
        std::lock_guard l(mu_);
        pages = pages_;
    }
    if (!pages) return false;
    if (named_ != pages || lang_ != ask.lang) {
        names_ = {};
        const u32 set = names_.add_set("man page", {});
        for (const std::string& p : *pages) names_.add(set, p, {}, {}, man_page_less(p, ask.lang));
        named_ = pages;
        lang_ = ask.lang;
    }
    *out = names_.find(DocSource::kMan, ask.words, {}, ask.most);
    return true;
}

// ---------------------------------------------------------- the PDF library

DocPdfFinder::DocPdfFinder(std::string db_path) {
    if (!db_path.empty()) reader_ = std::make_unique<DocLibraryReader>(std::move(db_path));
}

DocPdfFinder::~DocPdfFinder() = default;

bool DocPdfFinder::find(const DocAsk& ask, std::vector<DocHit>* out) {
    if (!reader_) return true;
    const auto hit = [&](const std::string& path, const std::string& id, int page, std::string about, int score) {
        DocHit h;
        h.from = DocSource::kPdfs;
        h.score = score;
        h.title = id + (page < 0 ? "" : " p. " + std::to_string(page + 1));
        h.about = std::move(about);
        h.where = "PDF";
        h.path = path;
        h.line = static_cast<u32>(std::max(page, 0));
        out->push_back(std::move(h));
    };
    // (The documents that are named so, then the pages.)
    for (const DocLibrary::Doc& d : reader_->docs())
        if (ask.words.empty() || doc_name_score(str_lower(d.id), {}, ask.words) >= 600) hit(d.path, d.id, -1, std::to_string(d.pages) + (d.pages == 1 ? " page" : " pages"), ask.words.empty() ? 0 : kDocNamed);
    if (!ask.words.empty())
        for (DocLibrary::Hit& h : reader_->search(ask.typed, ask.most)) hit(h.path, h.id, h.page, std::move(h.snippet), kDocText);
    doc_best(out, ask.most);
    return true;
}

// ------------------------------------------------- the project's documents

void DocProjectFinder::set(Where at) {
    std::lock_guard l(mu_);
    want_ = std::move(at);
}

std::vector<std::pair<std::string, std::string>> doc_files_read(std::string_view said, std::string_view mark) {
    std::vector<std::pair<std::string, std::string>> out;
    while (said.starts_with(mark)) {
        const size_t nl = said.find('\n');
        if (nl == std::string_view::npos) break;
        std::string_view head = said.substr(mark.size(), nl - mark.size());
        said.remove_prefix(nl + 1);
        while (head.starts_with(' ')) head.remove_prefix(1);
        size_t bytes = 0;
        const auto [end, wrong] = std::from_chars(head.data(), head.data() + head.size(), bytes);
        if (wrong != std::errc{} || end == head.data() + head.size() || *end != ' ') break;
        const std::string path(head.substr(static_cast<size_t>(end - head.data()) + 1));
        if (said.size() < bytes) break;  // (cut short)
        out.emplace_back(path, said.substr(0, bytes));
        said.remove_prefix(bytes);
        if (said.starts_with('\n')) said.remove_prefix(1);
    }
    return out;
}

// Another machine's: their checksums asked in one go, then those that are
// not as they were fetched in one go too (a round trip for each file would
// take as long as the connection is slow).
bool DocProjectFinder::look_there(const std::string& root, std::vector<Kept>& docs, std::vector<int> less, std::stop_token stop, std::string* wrong) {
    std::string host, dir, out, err;
    if (!split_remote(root, &host, &dir)) return false;
    std::string asked;
    for (const Kept& k : docs) asked += k.doc->path + "\n";
    int code = 0;
    if (!engine_capture(host, {"/bin/sh", "-c", "cd \"$1\" || exit 3; while IFS= read -r f; do cksum \"./$f\"; done 2>/dev/null; exit 0", "sh", dir}, asked, 60'000, stop, &out, &err, &code, wrong)) return false;
    std::map<std::string, std::string, std::less<>> sums;  // (path: "sum bytes")
    for (std::string_view left = out; !left.empty();) {
        const size_t nl = left.find('\n');
        const std::string_view l = left.substr(0, nl);
        left = nl == std::string_view::npos ? std::string_view{} : left.substr(nl + 1);
        const size_t a = l.find(' '), b = a == std::string_view::npos ? a : l.find(' ', a + 1);
        if (b == std::string_view::npos || l.substr(b + 1, 2) != "./") continue;
        u64 bytes = 0;
        std::from_chars(l.data() + a + 1, l.data() + b, bytes);
        if (bytes <= kLargestDoc) sums.emplace(l.substr(b + 3), l.substr(0, b));
    }
    std::string changed;
    u64 total = 0;
    for (Kept& k : docs) {
        const auto s = sums.find(k.doc->path);
        if (s == sums.end()) {
            k.doc.reset();
            continue;
        }
        u64 bytes = 0;
        std::from_chars(s->second.data() + s->second.find(' ') + 1, s->second.data() + s->second.size(), bytes);
        if ((total += bytes) > kMostText) {
            *wrong = "Only the first 64 MB of the project's documents are searched";
            k.doc.reset();
            continue;
        }
        if (k.stamp != s->second) changed += k.doc->path + "\n", k.stamp = s->second;
    }
    std::map<std::string, std::string> texts;
    if (!changed.empty()) {
        const std::string mark = "blit-doc-" + std::to_string(now_ns());
        out.clear();
        if (!engine_capture(host,
                            {"/bin/sh", "-c", "cd \"$1\" || exit 3; while IFS= read -r f; do n=$(wc -c <\"./$f\") || continue; printf '%s %s %s\\n' \"$2\" $n \"$f\"; cat \"./$f\"; echo; done 2>/dev/null; exit 0", "sh", dir, mark},
                            changed, 120'000, stop, &out, &err, &code, wrong))
            return false;
        for (auto& [path, text] : doc_files_read(out, mark)) texts.insert_or_assign(path, std::move(text));
    }
    for (size_t i = 0; i < docs.size(); ++i) {
        Kept& k = docs[i];
        if (!k.doc) continue;
        if (const auto t = texts.find(k.doc->path); t != texts.end()) k.doc = doc_text(k.doc->path, std::move(t->second), less[i]);
        else if (k.doc->sections.empty()) k.doc.reset();  // (asked for, and it did not come)
    }
    std::erase_if(docs, [](const Kept& k) { return !k.doc; });
    return true;
}

void DocProjectFinder::look(std::stop_token stop, const std::function<void()>& more) {
    Where at;
    std::shared_ptr<const Docs> before;
    {
        std::lock_guard l(mu_);
        at = want_;
        if (at.root != root_) docs_.reset();  // (another project's)
        before = docs_;
    }
    root_ = at.root;
    std::string wrong;
    auto docs = std::make_shared<Docs>();
    const auto publish = [&](std::shared_ptr<const Docs> d) {
        std::lock_guard l(mu_);
        docs_ = std::move(d);
    };
    if (at.root.empty()) return publish(docs);
    std::map<std::string_view, const Kept*> had;
    if (before)
        for (const Kept& k : *before) had.emplace(k.full, &k);
    const std::shared_ptr<FileIndex> ix = Finder::walk(at.root, at.files, nullptr, 0, &finder_hooks());
    if (stop.stop_requested()) return;
    if (!ix->error.empty()) {
        say("The project's documents could not be listed: " + ix->error);
        if (!before) publish(docs);
        return;
    }
    const auto vendored = [&](std::string_view rel) { return std::ranges::any_of(at.vendor, [&](const std::string& g) { return FindScope::matches(g, rel); }) ? 200 : 0; };
    const bool far = is_remote(at.root);
    std::vector<int> less;
    u64 total = 0, said = now_ns();
    for (size_t i = 0; i < ix->sources() && !stop.stop_requested(); ++i) {
        const std::string_view rel = ix->path(i);
        if (!doc_file(rel) || rel.find('\n') != std::string_view::npos) continue;
        const std::string full = far ? at.root + "/" + std::string(rel) : index_path(*ix, rel);
        if (std::ranges::any_of(at.without, [&](const std::string& w) { return !w.empty() && full.starts_with(w + "/"); })) continue;
        if (docs->size() >= kMostDocs) {
            wrong = "Only the first 5,000 of the project's documents are searched";
            break;
        }
        const auto was = had.find(full);
        if (far) {  // (their texts below, all at once: until then, the name alone)
            if (was != had.end()) {
                docs->push_back(*was->second);
            } else {
                auto named = std::make_shared<DocText>();
                named->path = rel;
                docs->push_back({full, {}, std::move(named)});
            }
            less.push_back(vendored(rel));
            continue;
        }
        u64 size = 0;
        const std::string stamp = doc_file_stamp(full, &size);
        if (stamp.empty() || size > kLargestDoc) continue;
        if ((total += size) > kMostText) {
            wrong = "Only the first 64 MB of the project's documents are searched";
            break;
        }
        if (was != had.end() && was->second->stamp == stamp) {
            docs->push_back(*was->second);
            continue;
        }
        std::string text;
        if (!fs_read(full, &text, kLargestDoc)) continue;
        docs->push_back({full, stamp, doc_text(std::string(rel), std::move(text), vendored(rel))});
        if (!before && now_ns() - said > kSayEvery) {  // (the first time: what there is so far is searched)
            publish(std::make_shared<const Docs>(*docs));
            more();
            said = now_ns();
        }
    }
    if (stop.stop_requested()) return;
    if (far && !docs->empty()) {
        if (!before) publish(std::make_shared<const Docs>(*docs)), more();
        std::string why;
        if (!look_there(at.root, *docs, std::move(less), stop, &why)) {
            if (stop.stop_requested()) return;
            return say("The project's documents could not be read: " + why);
        }
        if (!why.empty()) wrong = why;
    }
    say(std::move(wrong));
    publish(std::move(docs));
}

bool DocProjectFinder::find(const DocAsk& ask, std::vector<DocHit>* out) {
    std::shared_ptr<const Docs> docs;
    {
        std::lock_guard l(mu_);
        docs = docs_;
    }
    if (!docs) return false;
    for (const Kept& k : *docs) {
        const size_t from = out->size();
        doc_text_find(*k.doc, ask.words, out);
        for (size_t i = from; i < out->size(); ++i) (*out)[i].path = k.full;
    }
    doc_best(out, ask.most);
    return true;
}

}  // namespace blit
