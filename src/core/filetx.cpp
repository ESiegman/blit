// A change to many files as one transaction (filetx.hpp).
#include "filetx.hpp"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>

#include "carry.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "safewrite.hpp"
#include "strutil.hpp"

namespace blit {

u64 FileTx::bytes() const {
    u64 n = what.size();
    for (const FileStep& s : steps) n += s.path.size() + s.to.size() + s.before.size() + s.after.size() + 16;
    return n;
}

// ---------------------------------------------------------------- the files themselves

namespace {

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

}  // namespace

int FileDisk::kind(const std::string& path) { return fs_kind(path); }

bool FileDisk::same(const std::string& from, const std::string& to) { return fs_same_but_case(from, to); }

bool FileDisk::read(const std::string& path, std::string* text, std::string* why) {
    if (fs_read(path, text, 256u << 20)) return true;
    *why = "cannot be read";
    return false;
}

bool FileDisk::write(const std::string& path, const std::string& text, std::string* why) {
    // (Made with its folder if need be: a file made, or one put back where
    // its folder was taken away with it.)
    if (const std::string dir = parent_of(path); !dir.empty() && fs_kind(dir) == 0 && !fs_mkdirs(dir, why)) return false;
    return fs_write(path, text, why);
}

bool FileDisk::move(const std::string& from, const std::string& to, std::string* why) {
    if (is_remote(from) != is_remote(to)) return *why = "cannot move it between machines", false;
    if (is_remote(from)) {
        std::string there, there_to, host;
        const std::shared_ptr<Remote> r = remote_for(from, &there, kRemoteWaitMs);
        if (!r) return *why = remote_error(from), false;
        split_remote(to, &host, &there_to);
        return r->make_dir(parent_of(there_to), true, why) && r->rename(there, there_to, why);
    }
    if (const std::string dir = parent_of(to); !dir.empty() && fs_kind(dir) == 0 && !fs_mkdirs(dir, why)) return false;
    bool far = false;
    return rename_here(from, to, &far, why) || (far && move_across(from, to, why, {}));  // (another disk's: copied there, then deleted here)
}

bool FileDisk::copy(const std::string& from, const std::string& to, std::string* why) {
    if (const std::string dir = parent_of(to); !dir.empty() && fs_kind(dir) == 0 && !fs_mkdirs(dir, why)) return false;
    size_t left_out = 0;
    Carried done;
    return is_remote(from) || is_remote(to) ? carry(from, to, &done, why, {}) : copy_here(from, to, &left_out, why, {});
}

bool FileDisk::make_dir(const std::string& path, std::string* why) { return fs_mkdirs(path, why); }

bool FileDisk::remove(const std::string& path, std::string* why) {
    if (is_remote(path)) {
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
        if (!r) return *why = remote_error(path), false;
        return r->trash(there, why);  // (the agent deletes nothing outright: it goes to that machine's Trash)
    }
    if (::rmdir(path.c_str()) == 0 || (errno == ENOTDIR && ::unlink(path.c_str()) == 0)) return true;
    return *why = errno == ENOTEMPTY || errno == EEXIST ? std::string("has files in it") : std::string(std::strerror(errno)), false;
}

bool FileDisk::trash(const std::string& path, std::string* into, std::string* why) {
    std::string there, host, where;
    if (!is_remote(path) || !split_remote(path, &host, &there)) return TxDisk::trash(path, into, why);
    const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
    if (!r) return *why = remote_error(path), false;
    if (!r->trash(there, why, &where)) return false;
    if (!where.empty()) *into = remote_path(host, where);  // (else an older agent: not known, not taken back)
    return true;
}

bool FileDisk::untrash(const std::string& into, const std::string& path, std::string* why) {
    if (!is_remote(path)) return TxDisk::untrash(into, path, why);
    std::string there, host, from_host, from;
    if (!split_remote(path, &host, &there) || !split_remote(into, &from_host, &from) || from_host != host) return *why = "not in that machine's Trash", false;
    const std::shared_ptr<Remote> r = remote_for(path, &there, kRemoteWaitMs);
    if (!r) return *why = remote_error(path), false;
    return r->untrash(from, there, why);
}

bool FileDisk::writable(const std::string& path, std::string* why) {
    if (is_remote(path)) return true;
    if (file_read_only(path)) return *why = "read-only", false;
    if (::access(path.c_str(), W_OK) != 0 && errno != ENOENT) return *why = std::strerror(errno), false;
    return true;
}

// ---------------------------------------------------------------- doing the steps

namespace {

// A step as `way` takes it: what it does to the disk, checked first.
// (Undoing a step is doing its opposite: a text back, a move the other
// way, what was made deleted.)
struct Act {
    enum Op : u8 { kNone, kWrite, kMove, kCopy, kMakeDir, kRemove, kTrash, kUntrash };
    Op op = kNone;
    std::string path, to, text;  // (kWrite's text; kMove, kCopy from path to `to`; kUntrash: kMove out of the Trash)
};

// The disk as the steps before would leave it, without changing it: what
// filetx_check reads.
struct Sim {
    TxDisk& disk;
    struct V {
        int kind = 0;
        std::string text;
        bool known = false;  // (text: its own, else read where it came from)
    };
    std::map<std::string, V> over;
    std::vector<std::pair<std::string, std::string>> moved;  // (from, to): what is at `to` came from `from`

    std::string real(const std::string& p) const {
        std::string q = p;
        for (auto it = moved.rbegin(); it != moved.rend(); ++it) {
            if (q == it->second) q = it->first;
            else if (q.starts_with(it->second + "/")) q = it->first + q.substr(it->second.size());
        }
        return q;
    }
    const V* own(const std::string& p) const {
        if (auto it = over.find(p); it != over.end()) return &it->second;
        for (const auto& [k, v] : over)  // (under a folder moved away or deleted: gone with it)
            if (v.kind == 0 && p.starts_with(k + "/")) return &v;
        return nullptr;
    }
    int kind(const std::string& p) {
        if (const V* v = own(p)) return v->kind;
        return disk.kind(real(p));
    }
    bool same(const std::string& from, const std::string& to) { return !own(to) && disk.same(real(from), to); }
    bool read(const std::string& p, std::string* text, std::string* why) {
        if (const V* v = own(p)) {
            if (v->kind != 1) return *why = "not there", false;
            if (v->known) return *text = v->text, true;
        }
        return disk.read(real(p), text, why);
    }
    void apply(const Act& a) {
        switch (a.op) {
            case Act::kWrite: over[a.path] = {1, a.text, true}; break;
            case Act::kMakeDir: over[a.path] = {2, {}, false}; break;
            case Act::kRemove:
            case Act::kTrash: over[a.path] = {0, {}, false}; break;
            case Act::kCopy: {
                V v;
                if (const V* o = own(a.path)) v = *o;
                else v.kind = disk.kind(real(a.path));
                moved.emplace_back(real(a.path), a.to);  // (its text read where it came from)
                over[a.to] = v;
                break;
            }
            case Act::kMove:
            case Act::kUntrash: {
                V v;
                if (const V* o = own(a.path)) v = *o;
                else v.kind = disk.kind(real(a.path));
                moved.emplace_back(real(a.path), a.to);
                if (v.known) over[a.to] = v;  // (else read where it came from)
                else over.erase(a.to);
                over[a.path] = {0, {}, false};
                break;
            }
            case Act::kNone: break;
        }
    }
};

// The step `s` taken `way`: whether it is as it should be first (read
// through `see`), and what is then done (*act). False, and why, when it is
// not as it should be.
template <class See>
bool step_act(const FileStep& s, TxWay way, See& see, Act* act, std::string* why) {
    const bool back = way == TxWay::kUndo;
    std::string now;
    auto text_is = [&](const std::string& path, const std::string& want) {
        if (see.kind(path) != 1) return *why = "not there", false;
        if (!see.read(path, &now, why)) return false;
        if (now != want) return *why = "changed since", false;
        return true;
    };
    *act = {};
    switch (s.kind) {
        case FileStep::kText:
            if (!text_is(s.path, back ? s.after : s.before)) return false;
            *act = {Act::kWrite, s.path, {}, back ? s.before : s.after};
            return true;
        case FileStep::kMove: {
            const std::string& from = back ? s.to : s.path;
            const std::string& to = back ? s.path : s.to;
            if (see.kind(from) == 0) return *why = "not there", false;
            if (see.kind(to) != 0 && !see.same(from, to)) return *why = "\"" + leaf(to) + "\" is there already", false;
            *act = {Act::kMove, from, to, {}};
            return true;
        }
        case FileStep::kCopy:
            if (see.kind(back ? s.to : s.path) == 0) return *why = "not there", false;
            if (!back && see.kind(s.to) != 0) return *why = "\"" + leaf(s.to) + "\" is there already", false;
            *act = back ? Act{Act::kTrash, s.to, {}, {}} : Act{Act::kCopy, s.path, s.to, {}};
            return true;
        case FileStep::kMake:
            if (back) {
                if (!text_is(s.path, s.after)) return false;
                *act = {Act::kRemove, s.path, {}, {}};
            } else {
                if (see.kind(s.path) != 0) return *why = "is there already", false;
                *act = {Act::kWrite, s.path, {}, s.after};
            }
            return true;
        case FileStep::kMakeDir:
            if (back) {
                if (see.kind(s.path) != 2) return *why = "not there", false;
                *act = {Act::kRemove, s.path, {}, {}};
            } else {
                if (see.kind(s.path) != 0) return *why = "is there already", false;
                *act = {Act::kMakeDir, s.path, {}, {}};
            }
            return true;
        case FileStep::kDelete:
            if (back) {
                if (see.kind(s.path) != 0) return *why = "is there again", false;
                *act = {Act::kWrite, s.path, {}, s.before};
            } else {
                if (!text_is(s.path, s.before)) return false;
                *act = {Act::kRemove, s.path, {}, {}};
            }
            return true;
        case FileStep::kTrash:
            if (back) {
                if (s.to.empty()) return true;  // (where it went not known: it stays in the Trash)
                if (see.kind(s.to) == 0) return *why = "no longer in the Trash", false;
                if (see.kind(s.path) != 0) return *why = "is there again", false;
                *act = {Act::kUntrash, s.to, s.path, {}};
                return true;
            }
            if (way == TxWay::kRedo && s.to.empty()) return true;  // (never taken back: still in the Trash)
            if (see.kind(s.path) == 0) return *why = "not there", false;
            *act = {Act::kTrash, s.path, {}, {}};
            return true;
    }
    return true;
}

// What a step that cannot be done is said to be about.
const std::string& named(const FileStep& s, TxWay way) { return way == TxWay::kUndo && (s.kind == FileStep::kMove || s.kind == FileStep::kCopy) ? s.to : s.path; }

bool act_do(TxDisk& disk, const Act& a, std::string* why, std::string* into = nullptr) {
    switch (a.op) {
        case Act::kWrite: return disk.write(a.path, a.text, why);
        case Act::kMove: return disk.move(a.path, a.to, why);
        case Act::kCopy: return disk.copy(a.path, a.to, why);
        case Act::kUntrash: return disk.untrash(a.path, a.to, why);
        case Act::kMakeDir: return disk.make_dir(a.path, why);
        case Act::kRemove: return disk.remove(a.path, why);
        case Act::kTrash: {
            std::string where;
            return disk.trash(a.path, into ? into : &where, why);
        }
        case Act::kNone: return true;
    }
    return true;
}

// What puts an act back, read before it is done (a text's, a file's removed).
Act act_back(TxDisk& disk, const Act& a) {
    switch (a.op) {
        case Act::kWrite: {
            std::string was, why;
            if (disk.kind(a.path) != 1) return {Act::kRemove, a.path, {}, {}};
            (void)disk.read(a.path, &was, &why);
            return {Act::kWrite, a.path, {}, was};
        }
        case Act::kMove: return {Act::kMove, a.to, a.path, {}};
        case Act::kCopy: return {Act::kTrash, a.to, {}, {}};
        case Act::kUntrash: return {Act::kTrash, a.to, {}, {}};  // (sent to the Trash again)
        case Act::kMakeDir: return {Act::kRemove, a.path, {}, {}};
        case Act::kRemove: {
            if (disk.kind(a.path) == 2) return {Act::kMakeDir, a.path, {}, {}};
            std::string was, why;
            (void)disk.read(a.path, &was, &why);
            return {Act::kWrite, a.path, {}, was};
        }
        case Act::kTrash:
        case Act::kNone: return {};
    }
    return {};
}

// The steps in the order `way` takes them (their places in tx): doing
// them, those to the Trash last; undoing them, backwards, those to the
// Trash first.
std::vector<size_t> in_order(const FileTx& tx, TxWay way) {
    std::vector<size_t> out;
    const size_t n = tx.steps.size();
    auto trash = [&](size_t i) { return tx.steps[i].kind == FileStep::kTrash; };
    if (way == TxWay::kUndo) {
        for (size_t i = n; i-- > 0;)
            if (trash(i)) out.push_back(i);
        for (size_t i = n; i-- > 0;)
            if (!trash(i)) out.push_back(i);
        return out;
    }
    for (size_t i = 0; i < n; ++i)
        if (!trash(i)) out.push_back(i);
    for (size_t i = 0; i < n; ++i)
        if (trash(i)) out.push_back(i);
    return out;
}

// A desktop Trash's note of where a thing in it came from (freedesktop's
// info/NAME.trashinfo, beside files/NAME), if it has one.
std::string trash_note(const std::string& in_trash) {
    const size_t slash = in_trash.rfind('/');
    if (slash == std::string::npos) return {};
    const std::string dir = in_trash.substr(0, slash);
    if (leaf(dir) != "files") return {};
    return dir.substr(0, dir.size() - 5) + "info/" + in_trash.substr(slash + 1) + ".trashinfo";
}

}  // namespace

bool TxDisk::untrash(const std::string& into, const std::string& path, std::string* why) {
    if (kind(path) != 0) return *why = "is there again", false;
    if (!move(into, path, why)) return false;
    if (const std::string note = trash_note(into); !note.empty() && kind(note) == 1) {
        std::string ignored;
        (void)remove(note, &ignored);
    }
    return true;
}

bool filetx_check(const FileTx& tx, TxWay way, TxDisk& disk, std::vector<std::string>* failed) {
    const size_t before = failed->size();
    Sim sim{disk, {}, {}};
    for (const size_t i : in_order(tx, way)) {
        const FileStep* s = &tx.steps[i];
        Act a;
        std::string why;
        if (!step_act(*s, way, sim, &a, &why)) {
            failed->push_back(leaf(named(*s, way)) + " (" + why + ")");
            continue;
        }
        if (a.op == Act::kWrite && sim.kind(a.path) == 1 && !disk.writable(sim.real(a.path), &why)) failed->push_back(leaf(a.path) + " (" + why + ")");
        sim.apply(a);
    }
    return failed->size() == before;
}

bool filetx_run(FileTx& tx, TxWay way, TxDisk& disk, std::vector<std::string>* failed) {
    if (!filetx_check(tx, way, disk, failed)) return false;
    std::vector<Act> undo;  // (what puts back each act done, in the order done)
    std::vector<std::pair<size_t, std::string>> trashed;  // (each step sent to the Trash: where it went)
    for (const size_t i : in_order(tx, way)) {
        const FileStep* s = &tx.steps[i];
        Act a;
        std::string why, into;
        bool ok = step_act(*s, way, disk, &a, &why);
        if (ok && a.op != Act::kNone) {
            Act back = act_back(disk, a);
            ok = act_do(disk, a, &why, &into);
            if (ok && a.op == Act::kTrash) {
                if (s->kind == FileStep::kTrash) trashed.emplace_back(i, into);  // (a copy taken back is made again, not taken out of there)
                if (!into.empty()) back = {Act::kUntrash, into, a.path, {}};  // (a later one to the Trash failing: this taken back out)
            }
            if (ok) undo.push_back(std::move(back));
        }
        if (ok) continue;
        failed->push_back(leaf(named(*s, way)) + " (" + why + ")");
        for (auto it = undo.rbegin(); it != undo.rend(); ++it)  // (those done put back, the last first)
            if (it->op != Act::kNone)
                if (std::string back_why; !act_do(disk, *it, &back_why)) failed->push_back(leaf(it->path) + " not put back (" + back_why + ")");
        return false;
    }
    for (auto& [i, into] : trashed) tx.steps[i].to = std::move(into);
    return true;
}

FileTx filetx_trash_last(const FileTx& tx) {
    FileTx out{tx.what, tx.when, {}};
    std::vector<FileStep> trash;
    auto needed = [&](const std::string& p) {
        for (const FileStep& s : tx.steps) {
            if (s.kind == FileStep::kTrash) continue;
            const std::string& made = s.kind == FileStep::kMove || s.kind == FileStep::kCopy ? s.to : s.path;
            if (s.kind == FileStep::kText || s.kind == FileStep::kDelete) continue;
            if (made == p || made.starts_with(p + "/")) return true;
        }
        return false;
    };
    u32 n = 0;
    for (const FileStep& s : tx.steps) {
        if (s.kind != FileStep::kTrash) continue;
        if (!needed(s.path)) {
            trash.push_back(s);
            continue;
        }
        // (Moved aside, beside itself, under a name nothing else has.)
        const size_t slash = s.path.find_last_of('/');
        const std::string dir = slash == std::string::npos ? std::string() : s.path.substr(0, slash + 1);
        const std::string aside = dir + ".blit-trash-" + std::to_string(++n) + "-" + leaf(s.path);
        out.steps.push_back({FileStep::kMove, s.path, aside, {}, {}});
        trash.push_back({FileStep::kTrash, aside, {}, {}, {}});
    }
    for (const FileStep& s : tx.steps)
        if (s.kind != FileStep::kTrash) out.steps.push_back(s);
    for (FileStep& s : trash) out.steps.push_back(std::move(s));
    return out;
}

// ---------------------------------------------------------------- kept as bytes

namespace {

constexpr std::string_view kMagic = "blit-filetx 1\n";

void put(std::string& out, std::string_view s) {
    const u64 n = s.size();
    for (int k = 0; k < 8; ++k) out.push_back(static_cast<char>((n >> (8 * k)) & 0xff));
    out.append(s);
}

bool get(std::string_view& in, std::string* s) {
    if (in.size() < 8) return false;
    u64 n = 0;
    for (int k = 0; k < 8; ++k) n |= static_cast<u64>(static_cast<u8>(in[static_cast<size_t>(k)])) << (8 * k);
    in.remove_prefix(8);
    if (n > in.size()) return false;
    s->assign(in.substr(0, n));
    in.remove_prefix(n);
    return true;
}

}  // namespace

std::string filetx_encode(const FileTx& tx) {
    std::string out(kMagic);
    put(out, tx.what);
    put(out, std::to_string(tx.when));
    put(out, std::to_string(tx.steps.size()));
    for (const FileStep& s : tx.steps) {
        out.push_back(static_cast<char>(s.kind));
        put(out, s.path);
        put(out, s.to);
        put(out, s.before);
        put(out, s.after);
    }
    return out;
}

bool filetx_decode(std::string_view in, FileTx* tx) {
    if (!in.starts_with(kMagic)) return false;
    in.remove_prefix(kMagic.size());
    FileTx t;
    std::string when, count;
    if (!get(in, &t.what) || !get(in, &when) || !get(in, &count)) return false;
    char* end = nullptr;
    t.when = std::strtoll(when.c_str(), &end, 10);
    const unsigned long long n = std::strtoull(count.c_str(), &end, 10);
    if (n > in.size()) return false;  // (each takes at least a byte)
    for (unsigned long long i = 0; i < n; ++i) {
        if (in.empty()) return false;
        FileStep s;
        const u8 k = static_cast<u8>(in[0]);
        if (k > FileStep::kCopy) return false;
        s.kind = static_cast<FileStep::Kind>(k);
        in.remove_prefix(1);
        if (!get(in, &s.path) || !get(in, &s.to) || !get(in, &s.before) || !get(in, &s.after)) return false;
        t.steps.push_back(std::move(s));
    }
    if (!in.empty()) return false;
    *tx = std::move(t);
    return true;
}

std::string filetx_said(const FileTx& tx) {
    size_t texts = 0, moves = 0, made = 0, gone = 0, trashed = 0, copied = 0;
    // (A large file written, filewrite.hpp: what was there, if anything, moved aside for the Trash, then the new one put there.)
    const auto put = [](const FileStep& s) { return s.kind == FileStep::kCopy && leaf(s.path).starts_with(".blit-part-"); };
    if (const auto at = std::ranges::find_if(tx.steps, put); at != tx.steps.end())
        return (tx.what.empty() ? std::string("a change to files") : tx.what) + (at == tx.steps.begin() ? ": 1 file made" : ": 1 file changed");
    for (const FileStep& s : tx.steps) {
        switch (s.kind) {
            case FileStep::kText: ++texts; break;
            case FileStep::kMove:
                if (!leaf(s.to).starts_with(".blit-trash-")) ++moves;  // (one moved aside on its way to the Trash: filetx_trash_last's)
                break;
            case FileStep::kMake:
            case FileStep::kMakeDir: ++made; break;
            case FileStep::kDelete: ++gone; break;
            case FileStep::kTrash: ++trashed; break;
            case FileStep::kCopy: ++copied; break;
        }
    }
    std::vector<std::string> parts;
    auto n = [](size_t k, const char* one, const char* many, const char* done) { return std::to_string(k) + " " + (k == 1 ? one : many) + " " + done; };
    if (texts) parts.push_back(n(texts, "file", "files", "changed"));
    if (moves) parts.push_back(n(moves, "file", "files", "moved"));
    if (copied) parts.push_back(n(copied, "file", "files", "copied"));
    if (made) parts.push_back(n(made, "file", "files", "made"));
    if (gone) parts.push_back(n(gone, "file", "files", "deleted"));
    if (trashed) parts.push_back(n(trashed, "file", "files", "sent to the Trash"));
    std::string out = tx.what.empty() ? std::string("a change to files") : tx.what;
    for (size_t i = 0; i < parts.size(); ++i) out += (i == 0 ? ": " : i + 1 == parts.size() ? " and " : ", ") + parts[i];
    return out;
}

}  // namespace blit
