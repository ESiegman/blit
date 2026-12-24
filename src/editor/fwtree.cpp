#include "fwtree.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <mutex>
#include <set>

#include "binfile.hpp"
#include "fsio.hpp"
#include "nest.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kImageMost = u64{4} << 30;
constexpr u64 kUnpackedMost = u64{1} << 30;  // (all that is unpacked to be looked in, held as long as the tree is)
constexpr int kDepth = 6;                    // (one in another in another)
constexpr size_t kEntriesMost = 1'000'000;

// When a file here was last changed (0: it is not there).
i64 changed_ns(const std::string& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return 0;
#if defined(__APPLE__)
    return static_cast<i64>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#elif defined(_WIN32)
    return static_cast<i64>(st.st_mtime) * 1'000'000'000;
#else
    return static_cast<i64>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
}

// Whether a path in an archive can be one here: no part of it leads elsewhere.
bool sound(std::string_view path) {
    for (size_t at = 0; at <= path.size();) {
        const size_t slash = std::min(path.find('/', at), path.size());
        if (!nest_name_ok(path.substr(at, slash - at))) return false;
        at = slash + 1;
    }
    return true;
}

class FwTree final : public TreeHost {
public:
    explicit FwTree(std::string image) : image_(std::move(image)) {}

    bool open(std::stop_token stop, std::string* why) override {
        const std::string name(path_base(image_));
        stamp_ = stamp();
        auto bytes = std::make_shared<std::string>();
        i64 modified = 0;
        if (!fs_read_whole(image_, bytes.get(), why, kImageMost, stop, &modified)) return false;
        modified_ns_ = std::max<i64>(modified ? modified : stamp_, 1);
        // (Intel HEX and its like: what they put in the device, not their text.)
        BinInput in;
        in.path = image_, in.name = name, in.any = true, in.bytes = bytes;
        const std::shared_ptr<const BinFile> file = bin_read(std::move(in), why);
        if (!file) return false;
        const std::vector<BinPiece> pieces = bin_pieces(*file);
        std::string first;  // (why the first that would not open did not)
        if (pieces.size() == 1) {
            const std::string_view all = pieces[0].bytes;
            const NestFound whole = nest_of(all);
            if (whole.kind && whole.kind->open && nest_whole(whole, all) && inside("", whole, all, file, name, 0, stop, &first)) return done(stop);
        }
        for (const BinPiece& p : pieces) {
            // (An image of several ranges: the parts of each in a folder of its own.)
            const std::string under = pieces.size() < 2 ? std::string() : (p.name.empty() || !nest_name_ok(p.name) ? hex_u64(p.addr) : p.name) + "/";
            parts(under, p.bytes, p.addr, file, 0, stop, &first);
        }
        if (stop.stop_requested()) return *why = "stopped", false;
        if (entries_.empty()) return *why = "No filesystem, archive or image was found inside " + name + (first.empty() ? "" : ": " + first), false;
        return done(stop);
    }

    bool stale() override {
        const i64 now = stamp();
        return now && now != stamp_;
    }

protected:
    bool take(const Entry& e, std::string* out, std::string* why, std::stop_token stop) override {
        (void)stop;
        const Source& s = sources_[e.id];
        if (!s.from) return out->assign(s.bytes), true;
        std::lock_guard lock(mu_);  // (a filesystem's reader may keep what it last unpacked)
        if (kept_id_ == e.id) return *out = kept_, true;
        if (!archive_take(*s.from, s.from->entries[s.entry], out, why)) return false;
        if (out->size() <= (64u << 20)) kept_id_ = e.id, kept_ = *out;
        return true;
    }
    u64 size(const Entry& e) override {
        const Source& s = sources_[e.id];
        return s.from ? s.from->entries[s.entry].size : s.bytes.size();
    }

private:
    // Where a file's bytes are: a part's own, or an archive's.
    struct Source {
        std::shared_ptr<const Archive> from;
        size_t entry = 0;
        std::string_view bytes;
        std::shared_ptr<const void> held;
    };

    i64 stamp() const { return is_remote(image_) ? fs_remote_stamp(image_) : changed_ns(image_); }

    bool done(const std::stop_token& stop) {
        ready();
        return !stop.stop_requested();
    }

    Entry* add(const std::string& path, Kind kind) {
        if (entries_.size() >= kEntriesMost || !names_.insert(path).second) return nullptr;
        Entry e;
        e.path = path, e.kind = kind;
        return &entries_.emplace_back(std::move(e));
    }

    // The parts found among bytes, each its bytes as a file, and a folder where it holds files.
    void parts(const std::string& under, std::string_view all, u64 addr, const std::shared_ptr<const void>& held, int depth, const std::stop_token& stop, std::string* first) {
        for (const NestFound& f : nest_find(all, stop)) {
            if (stop.stop_requested()) return;
            std::string name = f.name;
            std::ranges::replace(name, '/', '_');
            if (!nest_name_ok(name)) name = std::string(f.kind ? f.kind->name : "Part") + "@" + hex_u64(addr + f.at);
            std::ranges::replace(name, '/', '_');
            const std::string ending = f.kind && *f.kind->ending ? f.kind->ending : ".bin";
            const auto taken = [&] { return names_.contains(under + name) || names_.contains(under + name + ending); };
            if (taken()) name += "@" + hex_u64(addr + f.at);
            if (taken()) continue;
            if (f.kind && f.kind->open && f.kind->is != NestKind::kTable) {
                std::string why;
                if (!inside(under + name + "/", f, all, held, name, depth, stop, &why) && first->empty()) *first = why;
            }
            if (Entry* e = add(under + (name.ends_with(ending) ? name : name + ending), kFile)) {
                e->id = sources_.size();
                sources_.push_back({nullptr, 0, all.substr(static_cast<size_t>(f.at), static_cast<size_t>(f.size)), held});
            }
        }
    }

    // One that holds files, opened: they go under `under` ("" or with its slash).
    bool inside(const std::string& under, const NestFound& f, std::string_view all, const std::shared_ptr<const void>& held, const std::string& name, int depth, const std::stop_token& stop, std::string* why) {
        auto a = std::make_shared<Archive>();
        if (!nest_open(f, all, held, name, a.get(), why)) return false;
        if (!under.empty()) add(under.substr(0, under.size() - 1), kFolder);
        const std::shared_ptr<const Archive> from = a;
        const size_t count = from->entries.size();
        for (size_t i = 0; i < count && !stop.stop_requested(); ++i) {
            const ArchiveEntry& x = from->entries[i];
            if (!sound(x.path)) continue;
            Entry* e = add(under + x.path, x.dir ? kFolder : !x.link.empty() ? kLink : kFile);
            if (!e || e->kind == kFolder) continue;
            if (e->kind == kLink) {
                e->link = x.link, e->top = static_cast<u32>(under.size());
                continue;
            }
            e->id = sources_.size();
            sources_.push_back({from, i, {}, nullptr});
        }
        // (A filesystem's own files are what a person looks for. A stream
        // or a boot image is only wrapped around what they do.)
        if (f.kind->is != NestKind::kPacked && f.kind->is != NestKind::kImage) return true;
        for (size_t i = 0; i < count && depth < kDepth && !stop.stop_requested(); ++i) {
            const ArchiveEntry& x = from->entries[i];
            if (x.dir || !x.link.empty() || !sound(x.path) || x.size > kUnpackedMost - unpacked_) continue;
            auto bytes = std::make_shared<std::string>();
            std::string no;
            if (!archive_take(*from, x, bytes.get(), &no)) continue;
            unpacked_ += std::min<u64>(bytes->size(), kUnpackedMost - unpacked_);
            const std::string in = under + x.path + ".d/";
            if (const NestFound g = nest_of(*bytes); g.kind && g.kind->open && nest_whole(g, *bytes)) inside(in, g, *bytes, bytes, std::string(path_base(x.path)), depth + 1, stop, &no);
            else if (holds_files(*bytes, stop)) parts(in, *bytes, 0, bytes, depth + 1, stop, &no);
        }
        return true;
    }

    // (A program with a picture packed in it is a program: only what holds files is worth going in for.)
    static bool holds_files(std::string_view all, const std::stop_token& stop) {
        return std::ranges::any_of(nest_find(all, stop), [](const NestFound& f) { return f.kind && f.kind->open && (f.kind->is == NestKind::kFilesystem || f.kind->is == NestKind::kArchive || f.kind->is == NestKind::kImage); });
    }

    const std::string image_;
    i64 stamp_ = 0;
    std::set<std::string, std::less<>> names_;  // (each path once)
    std::vector<Source> sources_;               // by an entry's id
    u64 unpacked_ = 0;
    std::mutex mu_;
    u64 kept_id_ = ~0ull;
    std::string kept_;
};

}  // namespace

std::shared_ptr<TreeHost> fw_tree(const std::string& image) { return std::make_shared<FwTree>(image); }

}  // namespace blit
