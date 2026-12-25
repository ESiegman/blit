// The binary inspector's Contents tab (bininspect.hpp): the filesystems,
// archives, packed streams, boot images and programs found among a file's
// bytes (nest.hpp), as a tree that opens in place down to their files, one
// in another; taken out to a folder, or each opened in its turn. And the
// files that are one themselves, as the inspector's model.
#include <algorithm>
#include <deque>
#include <set>

#include "amount.hpp"
#include "bininspect.hpp"
#include "nest.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// Whether the bytes start as one of a kind; one known by only two bytes
// needs a name that goes with it too.
bool starts_as(const NestKind& k, std::string_view name, std::string_view head) {
    static constexpr std::string_view kDisks[] = {".img", ".bin", ".raw", ".disk", ".wic", ".sdcard", ".rootfs", ".fat", ".vfat", ".ext2", ".ext3", ".ext4", ".fs"};
    for (const std::string_view m : k.magics)
        if (head.size() >= k.magic_at + m.size() && head.substr(k.magic_at, m.size()) == m) return m.size() > 2 || std::ranges::any_of(kDisks, [&](std::string_view e) { return name.ends_with(e); });
    return !*k.ending ? false : k.magics.empty() && name.ends_with(k.ending);
}

class Contents : public BinTab {
public:
    using BinTab::BinTab;

    std::string keys() const override {
        return "Enter opens and shuts \xC2\xB7 e takes its files out \xC2\xB7 w writes it as a file \xC2\xB7 c its checksums \xC2\xB7 x its bytes \xC2\xB7 i inspects it alone \xC2\xB7 / filters \xC2\xB7 T as a table";
    }

    void fill(BinPage& p) override {
        if (!asked_) find();
        if (!strip_.empty()) {
            p.strip.at = p.lines(), p.strip.rows = 3;
            for (const Piece& s : strip_) p.strip.blocks.push_back({s.label, s.size, &s.heat, s.node});
            p.strip.chosen = chosen_ == kNone ? kNone - 1 : chosen_;  // (kNone is what lies between them)
            for (int i = 0; i < 4; ++i) p.end();
        }
        if (busy_ && tops_.empty()) return p.line_of("Looking for filesystems, archives and images in it\xE2\x80\xA6", kBinMuted);
        if (tops_.empty()) return p.line_of("No filesystem, archive, packed stream, boot image or program was found inside " + v_.name + ".", kBinMuted);
        p.line_of(std::to_string(tops_.size()) + " found inside" + (filter_.empty() ? "" : " \xC2\xB7 \"" + filter_ + "\" in what is open") + (busy_ ? " \xC2\xB7 opening\xE2\x80\xA6" : ""), kBinMuted);
        p.line_of("  " + bin_pad("Name", kNameWide) + bin_right("Size", 10) + "  " + bin_pad("At", 12) + "What it is", kBinName);
        for (const u32 n : tops_) put(p, n);
    }

    bool key(const BinKey& k) override {
        if (k.key == '/') {
            v_.host.ask("Filter what is open by name (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
            return true;
        }
        if (k.key == 't' && k.shift) return table(), true;
        if (k.shift || std::string_view("ewcxi\r").find(static_cast<char>(k.key)) == std::string_view::npos) return false;
        if (k.ref >= nodes_.size()) return true;
        Node& n = nodes_[k.ref];
        chosen_ = k.ref;
        if (k.key == BinKey::kEnter) return enter(k.ref, k.line), true;
        if (k.key == 'e') return extract(k.ref), true;
        if (k.key == 'x' || (k.key == 'c' && n.is == Node::kFound && n.parent == kNone)) {
            if (n.is != Node::kFound || n.parent != kNone) return with_bytes(k.ref, [this](const std::string& name, std::shared_ptr<const std::string> b) { v_.host.open_bytes(name, std::move(b), "Hex"); }), true;
            if (k.key == 'c') v_.show("Checksums", {BinGoal::kPiece, n.piece, n.found.at, n.found.size});
            else if (v_.file->bytes && bin_pieces(*v_.file)[0].name.empty()) v_.show("Hex", {BinGoal::kWhole, 0, n.found.at, n.found.size});
            else v_.show("Hex", {BinGoal::kRange, 0, bin_pieces(*v_.file)[n.piece].addr + n.found.at, n.found.size});
            return true;
        }
        const char key = static_cast<char>(k.key);
        with_bytes(k.ref, [this, key](const std::string& name, std::shared_ptr<const std::string> b) {
            if (key == 'w') v_.host.save("Write " + name + " to", name, *b);
            else v_.host.open_bytes(name, std::move(b), key == 'c' ? "Checksums" : "");
        });
        return true;
    }

    void block(u32 ref) override {
        if (ref >= nodes_.size()) return;
        chosen_ = ref;
        v_.refresh(v_.page().of_ref(ref));
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Contents&>(tab);
        filter_ = was.filter_;
        for (u32 i = 0; i < was.nodes_.size(); ++i)
            if (was.nodes_[i].open) want_.insert(was.path(i));
    }

private:
    static constexpr u32 kNone = ~0u;
    static constexpr size_t kNameWide = 46;
    // What the tree has: something found in bytes, or a file, a folder or a
    // link of one that was opened.
    struct Node {
        enum Is : u8 { kFound, kFolder, kFile, kLink } is = kFound;
        std::string name, what;
        u64 size = 0;
        u32 parent = kNone, piece = 0;
        int deep = 0;
        bool open = false, read = false, plain = false;  // (read: its kids are here; plain: looked at, and nothing is in it)
        std::vector<u32> kids;
        NestFound found;                          // (of the bytes it is in)
        std::shared_ptr<const std::string> in;    // those bytes (null: the inspected file's)
        std::shared_ptr<const Archive> from;      // a file's: what it is taken out of
        const ArchiveEntry* entry = nullptr;
    };
    struct Piece {
        std::string label;
        u64 size;
        std::vector<u8> heat;
        u32 node;
    };
    // What a node opened to: an archive's files, or things found in a file.
    struct Opened {
        std::shared_ptr<const Archive> files;
        std::vector<NestFound> found;
        std::shared_ptr<const std::string> bytes;  // (what those are in)
        std::string why;
    };

    std::string path(u32 n) const {
        std::string out;
        for (; n != kNone; n = nodes_[n].parent) out = nodes_[n].name + (out.empty() ? "" : "/" + out);
        return out;
    }

    // A thing's name: what a table or its header calls it, else its kind.
    static std::string named(const NestFound& f) {
        if (!f.name.empty()) return f.name;
        return f.kind ? f.kind->name : "partition";
    }
    static std::string said(const NestFound& f) {
        if (!f.kind) return f.what;
        const std::string kind = f.name.empty() ? "" : std::string(f.kind->name) + (f.what.empty() ? "" : " \xC2\xB7 ");
        return kind + f.what + (f.name.empty() && f.what.empty() ? nest_is(f.kind->is) : "");
    }

    u32 add(Node n) {
        n.deep = n.parent == kNone ? 0 : nodes_[n.parent].deep + 1;
        nodes_.push_back(std::move(n));
        const u32 at = static_cast<u32>(nodes_.size() - 1);
        (nodes_[at].parent == kNone ? tops_ : nodes_[nodes_[at].parent].kids).push_back(at);
        return at;
    }
    u32 add_found(const NestFound& f, u32 parent, u32 piece, std::shared_ptr<const std::string> in) {
        Node n;
        n.name = named(f), n.what = said(f), n.size = f.size, n.parent = parent, n.piece = piece, n.found = f, n.in = std::move(in);
        n.plain = !f.kind || !f.kind->open;
        return add(std::move(n));
    }

    void find() {
        asked_ = busy_ = true;
        v_.host.work([this, file = v_.file](std::stop_token stop) -> std::function<void()> {
            std::vector<std::vector<NestFound>> found;
            std::vector<Piece> strip;
            const std::vector<BinPiece> pieces = bin_pieces(*file);
            u32 n = 0;
            for (const BinPiece& p : pieces) {
                found.push_back(nest_find(p.bytes, stop));
                u64 at = 0;
                const auto block = [&](std::string label, u64 from, u64 size, u32 node) {
                    if (size) strip.push_back({std::move(label), size, bin_heat(p.bytes.substr(static_cast<size_t>(from), static_cast<size_t>(size)), static_cast<size_t>(std::clamp<u64>(size / 1024, 1, 256))), node});
                };
                for (const NestFound& f : found.back()) {
                    if (f.at >= at && !(f.kind && f.kind->is == NestKind::kTable)) block("", at, f.at - at, kNone), block(named(f), f.at, f.size, n), at = f.at + f.size;
                    ++n;
                }
                block("", at, p.bytes.size() - at, kNone);
            }
            if (strip.size() < 2) strip.clear();
            return [this, found, strip] {
                busy_ = false, strip_ = strip;
                for (u32 i = 0; i < found.size(); ++i)
                    for (const NestFound& f : found[i]) add_found(f, kNone, i, nullptr);
                // (One alone, the file itself or all but: open.)
                std::vector<u32> wanted;
                for (const u32 t : tops_)
                    if (want_.contains(path(t)) || (tops_.size() == 1 && !nodes_[t].plain && nodes_[t].found.at == 0)) wanted.push_back(t);
                again();
                for (const u32 t : wanted) open(t, true);
            };
        });
    }

    // Opened where it is, its kids put under it; a file that has nothing in
    // it goes to a tab of its own, unless nobody asked for it (`quiet`).
    void open(u32 at, bool quiet) {
        Node& n = nodes_[at];
        if (n.read || n.is == Node::kFolder) return void((n.open = true, v_.refresh()));
        busy_ = true;
        v_.host.work([this, at, quiet, n, file = v_.file](std::stop_token stop) -> std::function<void()> {
            Opened o;
            auto files = std::make_shared<Archive>();
            if (n.is == Node::kFound) {
                const std::string_view all = n.in ? std::string_view(*n.in) : bin_pieces(*file)[n.piece].bytes;
                if (nest_open(n.found, all, n.in ? std::shared_ptr<const void>(n.in) : std::shared_ptr<const void>(file), n.parent == kNone ? v_name(*file, n) : n.name, files.get(), &o.why)) o.files = files;
            } else {
                auto bytes = std::make_shared<std::string>();
                if (archive_take(*n.from, *n.entry, bytes.get(), &o.why)) {
                    o.bytes = bytes;
                    if (NestFound f = nest_of(*bytes); f.kind && f.kind->open && nest_whole(f, *bytes)) {
                        if (nest_open(f, *bytes, o.bytes, n.name, files.get(), &o.why)) o.files = files;
                        // (What it is, once that is known.)
                        o.found = {f};
                    } else {
                        o.found = nest_find(*bytes, stop);
                        std::erase_if(o.found, [&](const NestFound& i) { return i.at == 0 && i.size == bytes->size() && !(i.kind && i.kind->open); });
                        // (A program with a picture packed in it is a program: only what holds files is worth going in for.)
                        if (std::ranges::none_of(o.found, [](const NestFound& i) { return i.kind && i.kind->is != NestKind::kProgram && i.kind->is != NestKind::kPacked; })) o.found.clear();
                    }
                }
            }
            if (o.files) nest_sort(files.get());
            return [this, at, quiet, o] { opened(at, o, quiet); };
        });
    }
    std::string v_name(const BinFile&, const Node& n) const { return tops_.size() == 1 ? v_.name : n.name; }

    void opened(u32 at, const Opened& o, bool quiet) {
        busy_ = false;
        if (!o.files && !o.found.size()) {
            nodes_[at].plain = nodes_[at].plain || o.bytes != nullptr;
            again();
            if (!o.bytes) return v_.host.say(nodes_[at].name + ": " + o.why, 1);
            if (!quiet) v_.host.open_bytes(nodes_[at].name, o.bytes, "");
            return;
        }
        nodes_[at].read = nodes_[at].open = true;
        u32 last = kNone;
        size_t files = 0;
        if (o.files) {
            if (nodes_[at].is == Node::kFile && !o.found.empty()) nodes_[at].what = named(o.found[0]) + (o.found[0].what.empty() ? "" : " \xC2\xB7 " + o.found[0].what);
            // (Sorted: a folder is before what is in it.)
            std::vector<std::pair<std::string, u32>> folders;
            for (const ArchiveEntry& e : o.files->entries) {
                while (!folders.empty() && !(e.path.size() > folders.back().first.size() && e.path.starts_with(folders.back().first) && e.path[folders.back().first.size()] == '/')) folders.pop_back();
                Node n;
                n.is = e.dir ? Node::kFolder : e.link.empty() ? Node::kFile : Node::kLink;
                n.parent = folders.empty() ? at : folders.back().second;
                n.name = folders.empty() ? e.path : e.path.substr(folders.back().first.size() + 1);
                n.what = e.link.empty() ? "" : "\xE2\x86\x92 " + e.link;
                n.size = e.size, n.from = o.files, n.entry = &e, n.read = e.dir;
                last = add(std::move(n));
                if (e.dir) folders.push_back({e.path, last});
                else ++files;
            }
        } else {
            for (const NestFound& f : o.found) last = add_found(f, at, 0, o.bytes), files += 2;
        }
        std::vector<u32> wanted;
        for (u32 i = 0; i < nodes_.size(); ++i)
            if (!nodes_[i].open && !want_.empty() && want_.contains(path(i))) wanted.push_back(i);
        // (A packed file's one file: straight on into it.)
        if (files == 1 && last != kNone && nodes_[last].is == Node::kFile && nodes_[last].parent == at) wanted.push_back(last);
        again();
        for (const u32 i : wanted) {
            want_.erase(path(i));
            open(i, true);
        }
    }

    void enter(u32 at, u32 line) {
        Node& n = nodes_[at];
        if (n.open) return n.open = false, v_.refresh(line);
        if (n.is == Node::kLink) return follow(at);
        if (n.is == Node::kFound && n.plain) {
            if (!n.found.kind) return v_.host.say(n.name + ": nothing blit reads is in it; x shows its bytes", 1);
            return with_bytes(at, [this](const std::string& name, std::shared_ptr<const std::string> b) { v_.host.open_bytes(name, std::move(b), ""); });
        }
        open(at, false);
    }

    // The file a link leads to, in the same archive.
    void follow(u32 at) {
        const Node& n = nodes_[at];
        std::vector<std::string_view> parts;
        const std::string& to = n.entry->link;
        if (!to.starts_with('/'))
            for (const std::string_view s : str_split(path_dir(n.entry->path), '/')) parts.push_back(s);
        for (const std::string_view s : str_split(to, '/')) {
            if (s == ".." && !parts.empty()) parts.pop_back();
            else if (!s.empty() && s != "." && s != "..") parts.push_back(s);
        }
        std::string want;
        for (const std::string_view s : parts)
            if (!s.empty()) want += (want.empty() ? "" : "/") + std::string(s);
        for (u32 i = 0; i < nodes_.size(); ++i)
            if (nodes_[i].from == n.from && nodes_[i].entry && nodes_[i].entry->path == want) {
                for (u32 up = nodes_[i].parent; up != kNone; up = nodes_[up].parent) nodes_[up].open = true;
                filter_.clear();
                v_.refresh();
                return v_.refresh(v_.page().of_ref(i));
            }
        v_.host.say(n.name + " leads to " + to + ", which is not in here", 1);
    }

    // A node's own bytes, taken out on a worker.
    void with_bytes(u32 at, std::function<void(const std::string&, std::shared_ptr<const std::string>)> then) {
        const Node& n = nodes_[at];
        if (n.is == Node::kFolder) return v_.host.say(n.name + " is a folder: e takes it out", 1);
        if (n.is == Node::kLink) return v_.host.say(n.name + " is a link to " + n.entry->link, 1);
        v_.host.work([this, n, file = v_.file, then = std::move(then)](std::stop_token) -> std::function<void()> {
            auto b = std::make_shared<std::string>();
            std::string why;
            bool ok = true;
            if (n.is == Node::kFound) {
                const std::string_view all = n.in ? std::string_view(*n.in) : bin_pieces(*file)[n.piece].bytes;
                *b = all.substr(static_cast<size_t>(n.found.at), static_cast<size_t>(n.found.size));
            } else {
                ok = archive_take(*n.from, *n.entry, b.get(), &why);
            }
            std::string name = n.name;
            if (n.is == Node::kFound && n.found.kind && !str_lower(name).ends_with(n.found.kind->ending)) name += n.found.kind->ending;
            std::ranges::replace(name, '/', '-');
            return [this, ok, why, name, b, then] { ok ? then(name, b) : v_.host.say(name + ": " + why, 1); };
        });
    }

    void extract(u32 at) {
        const Node& n = nodes_[at];
        if (n.is == Node::kLink) return v_.host.say(n.name + " is a link to " + n.entry->link + ": nothing to take out", 1);
        if (n.is != Node::kFound && !(n.is == Node::kFile && n.read)) return v_.host.extract(n.name, n.from, n.entry->path);
        if (n.is == Node::kFile) {  // (one that was opened: its own files)
            for (const u32 k : n.kids)
                if (nodes_[k].from && nodes_[k].from != n.from) return v_.host.extract(n.name, nodes_[k].from, "");
            return v_.host.extract(n.name, n.from, n.entry->path);
        }
        if (n.plain) return v_.host.say(n.name + " has no files in it: w writes it as a file", 1);
        v_.host.work([this, n, file = v_.file](std::stop_token) -> std::function<void()> {
            auto files = std::make_shared<Archive>();
            std::string why;
            const std::string_view all = n.in ? std::string_view(*n.in) : bin_pieces(*file)[n.piece].bytes;
            const bool ok = nest_open(n.found, all, n.in ? std::shared_ptr<const void>(n.in) : std::shared_ptr<const void>(file), n.name, files.get(), &why);
            return [this, ok, why, files, name = n.name] { ok ? v_.host.extract(name, files, "") : v_.host.say(name + ": " + why, 1); };
        });
    }

    void put(BinPage& p, u32 at) {
        const Node& n = nodes_[at];
        const bool flat = !filter_.empty();
        if (!flat || bin_has(n.name, filter_)) {
            const bool goes = n.is == Node::kFolder || (n.is == Node::kFound && !n.plain) || (n.is == Node::kFile && n.read);
            const std::string name = flat ? path(at) : std::string(static_cast<size_t>(n.deep) * 2, ' ') + (goes ? n.open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 " : "  ") + n.name;
            p.add("  " + bin_pad(name, kNameWide), n.is == Node::kFound ? kBinAccent : kBinPlain);
            p.add(bin_right(n.is == Node::kFolder || n.is == Node::kLink ? "" : size_text(n.size), 10) + "  ");
            p.add(bin_pad(n.is == Node::kFound ? bin_hex(n.found.at + (n.in ? 0 : base(n.piece))) : "", 12), kBinMuted);
            p.add(n.what, kBinMuted);
            p.end(at);
        }
        if (n.open)
            for (const u32 k : n.kids) put(p, k);
    }
    u64 base(u32 piece) const { return bin_pieces(*v_.file)[piece].addr; }

    void table() {
        std::string t = "Name\tKind\tSize\tAt\tWhat it is\n";
        static constexpr const char* kWords[] = {"found", "folder", "file", "link"};
        for (u32 i = 0; i < nodes_.size(); ++i) {
            const Node& n = nodes_[i];
            t += bin_cell(path(i)) + "\t" + (n.is == Node::kFound && n.found.kind ? n.found.kind->name : kWords[n.is]) + "\t" + std::to_string(n.size) + "\t" + (n.is == Node::kFound ? hex_u64(n.found.at) : "") + "\t" + bin_cell(n.what) + "\n";
        }
        v_.host.table(v_.name + " contents", std::move(t));
    }

    std::deque<Node> nodes_;
    std::vector<u32> tops_;
    std::vector<Piece> strip_;
    std::set<std::string> want_;  // (what was open in the file as it was read before)
    std::string filter_;
    u32 chosen_ = BinPage::kNoRef;
    bool asked_ = false, busy_ = false;
};

}  // namespace

bool nested_is(std::string_view name, std::string_view head) {
    for (const NestKind* k : {&kNestSquashfs, &kNestLittlefs, &kNestExt, &kNestFat, &kNestGpt, &kNestMbr, &kNestDeviceTree, &kNestUimage, &kNestCpio, &kNestSpiffs})
        if (starts_as(*k, name, head)) return true;
    return false;
}

bool packed_is(std::string_view name, std::string_view head) {
    for (const NestKind* k : nest_kinds())
        if ((k->is == NestKind::kPacked || k == &kNestZip || k == &kNestTar) && starts_as(*k, name, head)) return true;
    return false;
}

bool nested_read(const BinInput& in, BinFile* f, std::string* why) {
    NestFound found = nest_of(*in.bytes);
    if (!found.kind)  // (a disk's: its table)
        for (const NestFound& t : nest_find(std::string_view(*in.bytes).substr(0, 1u << 20), {}))
            if (t.kind && t.kind->is == NestKind::kTable) {
                found = t;
                break;
            }
    if (!found.kind) {
        // (It starts as one and is none: damaged, or only alike.)
        if (!in.any) return *why = "it starts as a filesystem, an archive or an image does, and is damaged or none", false;
        f->format = "bytes", f->kind = "damaged, or of no format blit reads";
    } else {
        f->format = found.kind->name, f->kind = found.kind->is == NestKind::kTable ? "disk image" : nest_is(found.kind->is);
        if (!found.what.empty()) f->facts.push_back(found.what);
        if (!found.name.empty()) f->notes.push_back({"name", found.name});
        f->holds = true;
    }
    f->ranges = true;
    BinSection s;
    s.name = "the file", s.type = "bytes", s.bytes = *in.bytes, s.size = s.bytes.size();
    f->sections.push_back(std::move(s));
    return true;
}

std::unique_ptr<BinTab> bin_tab_contents(BinView& v) { return std::make_unique<Contents>(v); }

}  // namespace blit
