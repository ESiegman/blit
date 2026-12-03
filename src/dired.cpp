// A folder as text: what an edit of its listing asks for (dired.hpp).
#include "dired.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <set>

#include "remote.hpp"
#include "tree.hpp"

namespace blit {

namespace {

// A line's name: what is around it taken off.
std::string trimmed(std::string line) {
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
    size_t lead = 0;
    while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t')) ++lead;
    return line.erase(0, lead);
}

// The text's lines, a name each ("" for an empty one).
std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        out.push_back(trimmed(text.substr(at, nl - at)));
        at = nl + 1;
    }
    return out;
}

bool is_folder(const std::string& name) { return name.ends_with('/'); }

// Whether a name is one in the folder (a "/" between folders: in one below it).
bool good_name(const std::string& name, std::string* why) {
    std::string plain = name;
    if (is_folder(plain)) plain.pop_back();
    if (plain.empty() || plain.starts_with('/')) return *why = "\"" + name + "\" is not a name in the folder", false;
    for (size_t at = 0; at <= plain.size();) {
        size_t slash = plain.find('/', at);
        if (slash == std::string::npos) slash = plain.size();
        const std::string part = plain.substr(at, slash - at);
        if (part.empty() || part == "." || part == "..") return *why = "\"" + name + "\" is not a name in the folder", false;
        at = slash + 1;
    }
    return true;
}

std::string bare(std::string name) {
    if (is_folder(name)) name.pop_back();
    return name;
}

}  // namespace

std::string dired_text(const std::vector<FsEntry>& entries) {
    std::string out;
    for (const bool folders : {true, false})
        for (const FsEntry& e : entries)
            if (e.dir == folders && e.name != "." && e.name != ".." && e.name.find('\n') == std::string::npos) out += e.name + (e.dir ? "/\n" : "\n");
    return out;
}

bool dired_plan(const std::vector<DirLine>& was, const std::string& now, std::vector<DirOp>* ops, std::string* why) {
    ops->clear();
    const std::vector<std::string> lines = lines_of(now);
    std::set<std::string> seen;
    for (const std::string& n : lines) {
        if (n.empty()) continue;
        if (!good_name(n, why)) return false;
        if (!seen.insert(bare(n)).second) return *why = "\"" + bare(n) + "\" is named twice", false;
    }
    // Each entry by its line: kept, renamed, or (its line emptied) trashed.
    std::vector<DirOp> trash, rename, create;
    std::vector<size_t> owner(lines.size(), ~size_t{0});
    for (size_t i = 0; i < was.size(); ++i) {
        const DirLine& w = was[i];
        if (w.line == kDirGone || w.line >= lines.size()) continue;
        if (owner[w.line] != ~size_t{0}) return *why = "\"" + lines[w.line] + "\" is " + was[owner[w.line]].name + " and " + w.name + " on one line: give each a line of its own", false;
        owner[w.line] = i;
        const std::string& to = lines[w.line];
        if (to.empty()) trash.push_back({DirOp::kTrash, w.name, {}});
        else if (to != w.name) {
            if (is_folder(w.name) != is_folder(to)) return *why = "\"" + bare(w.name) + "\" cannot be made a " + (is_folder(to) ? "folder" : "file") + " by renaming it", false;
            rename.push_back({DirOp::kRename, w.name, to});
        }
    }
    // The lines no entry's: one whose line went, put back (or moved), nothing;
    // the others, made. The entries whose lines went and did not come back, trashed.
    std::vector<bool> back(was.size(), false);
    for (size_t l = 0; l < lines.size(); ++l) {
        if (lines[l].empty() || owner[l] != ~size_t{0}) continue;
        bool found = false;
        for (size_t i = 0; i < was.size() && !found; ++i)
            if (was[i].line == kDirGone && !back[i] && was[i].name == lines[l]) back[i] = found = true;
        if (!found) create.push_back({DirOp::kCreate, {}, lines[l]});
    }
    for (size_t i = 0; i < was.size(); ++i)
        if (was[i].line == kDirGone && !back[i]) trash.push_back({DirOp::kTrash, was[i].name, {}});
    // A name taken: by what stays as it is, or what one of the others makes.
    std::set<std::string> taken;  // (the names there once those trashed and renamed are gone)
    for (const DirLine& w : was) taken.insert(bare(w.name));
    for (const DirOp& o : trash) taken.erase(bare(o.from));
    for (const DirOp& o : rename) taken.erase(bare(o.from));
    for (const DirOp& o : rename)
        if (taken.contains(bare(o.to))) return *why = "\"" + bare(o.to) + "\" is there already", false;
    for (const DirOp& o : create)
        if (taken.contains(bare(o.to))) return *why = "\"" + bare(o.to) + "\" is there already", false;
    // Renames in an order where each name is free when it is taken: one whose
    // new name is another's old one goes after that one (names that change
    // places are not done: there is no order for them).
    std::vector<DirOp> ordered;
    std::vector<bool> done(rename.size(), false);
    for (size_t left = rename.size(); left > 0;) {
        bool moved = false;
        for (size_t i = 0; i < rename.size(); ++i) {
            if (done[i]) continue;
            bool waits = false;
            for (size_t k = 0; k < rename.size(); ++k)
                if (!done[k] && k != i && bare(rename[k].from) == bare(rename[i].to)) waits = true;
            if (waits) continue;
            ordered.push_back(rename[i]);
            done[i] = true;
            --left;
            moved = true;
        }
        if (!moved) return *why = "names that change places are not done here: rename one to a name not in use first", false;
    }
    *ops = std::move(trash);
    ops->insert(ops->end(), ordered.begin(), ordered.end());
    ops->insert(ops->end(), create.begin(), create.end());
    return true;
}

void DirMarks::take(Editor* ed, const std::string& text) {
    let_go();
    marks_.clear();
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string name = trimmed(text.substr(at, nl - at));
        if (!name.empty()) marks_.push_back({std::move(name), at, false});
        at = nl + 1;
    }
    ed_ = ed;
    ed_->listen(this);
}

void DirMarks::let_go() {
    if (ed_) ed_->unlisten(this);
    ed_ = nullptr;
}

std::vector<DirLine> DirMarks::where() const {
    std::vector<DirLine> out;
    out.reserve(marks_.size());
    for (const Mark& m : marks_) out.push_back({m.name, m.gone || !ed_ ? kDirGone : ed_->buf.line_of(std::min(m.at, ed_->buf.size()))});
    return out;
}

// A line gone: all of what is on it taken, with the line break after it (or
// the one before it).
void DirMarks::before_edit(u64 off, u64 remove_len) {
    if (!ed_ || remove_len == 0) return;
    const u64 end = off + remove_len;
    for (Mark& m : marks_) {
        if (m.gone || m.at < off || m.at > end) continue;
        const u64 line = ed_->buf.line_of(std::min(m.at, ed_->buf.size()));
        const u64 start = ed_->buf.line_start(line), stop = ed_->line_end(line);
        if (off <= start && end >= stop && (end > stop || off < start)) m.gone = true;
    }
}

void DirMarks::on_edit(const TextEdit& e) {
    for (Mark& m : marks_) {
        if (m.gone) continue;
        if (e.old_end <= m.at) m.at = m.at - e.old_end + e.new_end;  // (before it: moved along)
        else if (e.start < m.at) m.at = e.start;                     // (some of its line taken)
    }
}

std::string dired_said(const DirOp& op) {
    switch (op.kind) {
        case DirOp::kRename: return "Rename " + op.from + " to " + op.to;
        case DirOp::kCreate: return std::string(is_folder(op.to) ? "Make the folder " : "Make ") + op.to;
        case DirOp::kTrash: return (FileTree::has_trash() ? "Move to the Trash " : "Delete ") + op.from;
    }
    return {};
}

bool dired_do(const std::string& dir, const DirOp& op, std::string* why) {
    const std::string from = dir + "/" + bare(op.from), to = dir + "/" + bare(op.to);
    auto parent = [](const std::string& p) { return p.substr(0, p.find_last_of('/')); };
    if (is_remote(dir)) {
        std::string there, there_to, host;
        const std::shared_ptr<Remote> r = remote_for(op.kind == DirOp::kCreate ? to : from, &there, kRemoteWaitMs);
        if (!r) return *why = remote_error(dir), false;
        RemoteStat st;
        switch (op.kind) {
            case DirOp::kTrash: return r->trash(there, why);
            case DirOp::kRename:
                split_remote(to, &host, &there_to);
                if (r->stat(there_to, &st) && st.kind != 0) return *why = "\"" + bare(op.to) + "\" is there already", false;
                if (!r->make_dir(parent(there_to), true, why)) return false;
                return r->rename(there, there_to, why);
            case DirOp::kCreate:
                if (r->stat(there, &st) && st.kind != 0) return *why = "\"" + bare(op.to) + "\" is there already", false;
                if (is_folder(op.to)) return r->make_dir(there, true, why);
                return r->make_dir(parent(there), true, why) && r->create(there, why);
        }
        return false;
    }
    switch (op.kind) {
        case DirOp::kTrash: return trash_here(from, is_folder(op.from), why);
        case DirOp::kRename:
            if (fs_kind(to) != 0) return *why = "\"" + bare(op.to) + "\" is there already", false;
            if (!fs_mkdirs(parent(to), why)) return false;
            if (!SDL_RenamePath(from.c_str(), to.c_str())) return *why = std::string("cannot rename it: ") + SDL_GetError(), false;
            return true;
        case DirOp::kCreate:
            if (fs_kind(to) != 0) return *why = "\"" + bare(op.to) + "\" is there already", false;
            if (is_folder(op.to)) return fs_mkdirs(to, why);
            if (!fs_mkdirs(parent(to), why)) return false;
            if (FILE* f = std::fopen(to.c_str(), "wbx")) {  // ("x": not over one there)
                std::fclose(f);
                return true;
            }
            return *why = "cannot make it: " + std::string(std::strerror(errno)), false;
    }
    return false;
}

}  // namespace blit
