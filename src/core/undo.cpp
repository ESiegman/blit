// The undo tree (editor.hpp): the branches an edit after undos leaves, the
// states the text has been in listed and gone back to, and the whole
// history written out as bytes and read back (App keeps it in a file for
// each file: persistent undo).
#include <algorithm>
#include <cstring>

#include "editor.hpp"

namespace blit {

void Editor::branch_path(i64 b, std::vector<std::pair<u64, u64>>* out, std::vector<i64>* when, std::vector<u64>* bytes) const {
    auto add = [&](const Edit& e) {
        out->push_back({e.id, e.group});
        if (when) when->push_back(e.when_ms);
        if (bytes) {
            u64 n = e.cur_len;
            for (const Piece& p : e.stash) n += p.len;
            bytes->push_back(n);
        }
    };
    if (b < 0) {
        for (const Edit& e : undo_) add(e);
        for (size_t i = redo_.size(); i-- > 0;) add(redo_[i]);
        return;
    }
    const Branch& br = branches_[static_cast<size_t>(b)];
    branch_path(br.parent, out, when, bytes);
    out->resize(std::min(out->size(), br.depth));
    if (when) when->resize(out->size());
    if (bytes) bytes->resize(out->size());
    for (size_t i = br.redo.size(); i-- > 0;) add(br.redo[i]);
}

std::vector<Editor::UndoState> Editor::undo_states() const {
    std::vector<UndoState> out;
    UndoState root;
    root.id = root.parent = base_id_;
    root.current = undo_.empty();
    root.saved = saved_id_ == base_id_;
    root.on_path = true;
    out.push_back(root);
    // Each path's steps (a group of edits is one), those past its fork only.
    auto walk = [&](i64 b) {
        std::vector<std::pair<u64, u64>> steps;
        std::vector<i64> when;
        std::vector<u64> bytes;
        branch_path(b, &steps, &when, &bytes);
        const size_t from = b < 0 ? 0 : branches_[static_cast<size_t>(b)].depth;
        u64 parent = base_id_;
        u32 step = 0;
        for (size_t i = 0; i < steps.size(); ++i) {
            const bool last = i + 1 == steps.size() || steps[i].second == 0 || steps[i + 1].second != steps[i].second;
            if (!last) continue;
            ++step;
            if (i >= from) {
                UndoState st;
                st.id = steps[i].first;
                st.parent = parent;
                st.step = step;
                st.when_ms = when[i];
                for (size_t k = i + 1; k-- > 0 && (k == i || (steps[k].second && steps[k].second == steps[i].second));) st.bytes += bytes[k];
                st.on_path = b < 0;
                st.current = b < 0 && !undo_.empty() && undo_.back().id == st.id;
                st.saved = saved_id_ == st.id;
                out.push_back(st);
            }
            parent = steps[i].first;
        }
    };
    walk(-1);
    for (size_t b = 0; b < branches_.size(); ++b) walk(static_cast<i64>(b));
    return out;
}

void Editor::branch_front(size_t b) {
    if (branches_[b].parent >= 0) branch_front(static_cast<size_t>(branches_[b].parent));
    Branch& br = branches_[b];
    while (undo_.size() > br.depth && undo()) {}
    while (undo_.size() < br.depth && redo()) {}
    std::swap(redo_, br.redo);
    // What hung off the steps now on the path hangs off it (the path's), and
    // what hung off the steps put by, off the branch that keeps them now.
    for (size_t i = 0; i < branches_.size(); ++i) {
        if (i == b) continue;
        Branch& o = branches_[i];
        if (o.parent == -1 && o.depth > br.depth) o.parent = static_cast<i64>(b);
        else if (o.parent == static_cast<i64>(b)) o.parent = -1;
    }
}

void Editor::branches_prune() {
    constexpr size_t kMostBranches = 64;
    auto erase = [&](size_t i) {
        const i64 gone = static_cast<i64>(i), up = branches_[i].parent;
        branches_.erase(branches_.begin() + static_cast<std::ptrdiff_t>(i));
        for (Branch& o : branches_) {
            if (o.parent == gone) o.parent = up;  // (an empty one has none; an old one's go with it below)
            else if (o.parent > gone) --o.parent;
        }
    };
    for (size_t i = branches_.size(); i-- > 0;)
        if (branches_[i].redo.empty()) erase(i);
    while (branches_.size() > kMostBranches) {
        // The oldest that nothing hangs off.
        size_t pick = branches_.size();
        for (size_t i = 0; i < branches_.size() && pick == branches_.size(); ++i)
            if (std::ranges::none_of(branches_, [&](const Branch& o) { return o.parent == static_cast<i64>(i); })) pick = i;
        if (pick == branches_.size()) break;
        erase(pick);
    }
}

bool Editor::undo_to(u64 id) {
    // Which path has it, and how many edits in.
    i64 where = -2;
    size_t depth = 0;
    if (id == base_id_) {
        where = -1;
    } else {
        for (i64 b = -1; b < static_cast<i64>(branches_.size()) && where == -2; ++b) {
            std::vector<std::pair<u64, u64>> steps;
            branch_path(b, &steps);
            const size_t from = b < 0 ? 0 : branches_[static_cast<size_t>(b)].depth;
            for (size_t i = from; i < steps.size(); ++i)
                if (steps[i].first == id) where = b, depth = i + 1;
        }
    }
    if (where == -2) return false;
    if (where >= 0) branch_front(static_cast<size_t>(where));
    while (undo_.size() > depth && undo()) {}
    while (undo_.size() < depth && redo()) {}
    branches_prune();
    return true;
}

namespace {

// [off, off + len) of a text in pieces made `put` (its pieces last to first:
// `reversed`), as an undo or a redo would. False: that is past its end.
bool splice_pieces(std::vector<Piece>& text, u64 off, u64 len, const std::vector<Piece>& put, bool reversed) {
    size_t i = 0;
    u64 at = 0;  // (where piece i starts)
    while (i < text.size() && at + text[i].len <= off) at += text[i++].len;
    if (i == text.size() && at != off) return false;
    std::vector<Piece> mid;
    auto add = [&](const char* p, u64 n) {
        if (!n) return;
        // (What was cut apart by an edit since taken out is one piece again.)
        if (!mid.empty() && mid.back().p + mid.back().len == p && mid.back().len + n <= 0x7FFFFFFF) mid.back().len += static_cast<u32>(n);
        else mid.push_back({p, static_cast<u32>(n), 0});
    };
    size_t from = i;
    if (off == at && from > 0) --from, add(text[from].p, text[from].len);
    else if (i < text.size()) add(text[i].p, off - at);
    if (reversed)
        for (size_t k = put.size(); k-- > 0;) add(put[k].p, put[k].len);
    else
        for (const Piece& p : put) add(p.p, p.len);
    const u64 end = off + len;
    while (i < text.size() && at + text[i].len <= end) at += text[i++].len;
    if (i == text.size() && at < end) return false;
    if (i < text.size()) add(text[i].p + (end - at), text[i].len - (end - at)), ++i;
    text.erase(text.begin() + static_cast<std::ptrdiff_t>(from), text.begin() + static_cast<std::ptrdiff_t>(i));
    text.insert(text.begin() + static_cast<std::ptrdiff_t>(from), mid.begin(), mid.end());
    return true;
}

}  // namespace

Editor::UndoTexts Editor::undo_texts() const {
    UndoTexts t;
    buf.snapshot(&t.now_);
    t.undo_ = undo_, t.redo_ = redo_, t.branches_ = branches_, t.base_ = base_id_;
    return t;
}

void Editor::UndoTexts::each(const std::function<bool(u64 id, std::span<const Piece> text)>& see) const {
    // Where each branch starts: the text at its fork, kept as the path it
    // leaves is gone along. (A fork at or before the one its path itself
    // starts from is on the path that one leaves.)
    std::vector<std::pair<i64, size_t>> leaves(branches_.size());
    std::vector<std::vector<Piece>> start(branches_.size());
    std::vector<char> ready(branches_.size(), 0);
    for (size_t b = 0; b < branches_.size(); ++b) {
        i64 on = branches_[b].parent;
        const size_t depth = branches_[b].depth;
        for (size_t turn = 0; turn < branches_.size() && on >= 0 && depth <= branches_[static_cast<size_t>(on)].depth; ++turn) on = branches_[static_cast<size_t>(on)].parent;
        leaves[b] = {on, depth};
    }
    std::vector<Piece> text = now_;
    auto forks = [&](i64 path, size_t depth) {
        for (size_t b = 0; b < leaves.size(); ++b)
            if (!ready[b] && leaves[b] == std::pair(path, depth)) start[b] = text, ready[b] = 1;
    };
    auto put = [&](const Edit& e) { return splice_pieces(text, e.off, e.cur_len, e.stash, e.reversed); };
    // (A group of edits is one step: no state between two of them.)
    auto within = [](const Edit& e, const Edit* next) { return next && e.group && e.group == next->group; };

    forks(-1, undo_.size());
    const Edit* next = redo_.empty() ? nullptr : &redo_.back();
    for (size_t d = undo_.size(); d-- > 0;) {
        const Edit& e = undo_[d];
        if (!within(e, next) && !see(e.id, text)) return;
        if (!put(e)) return;  // (a history read from a file that is not this text's)
        forks(-1, d);
        next = &e;
    }
    if (!see(base_, text)) return;
    text = now_;
    for (size_t i = redo_.size(); i-- > 0;) {
        if (!put(redo_[i])) return;
        forks(-1, undo_.size() + redo_.size() - i);
        if (!within(redo_[i], i ? &redo_[i - 1] : nullptr) && !see(redo_[i].id, text)) return;
    }
    std::vector<char> gone(branches_.size(), 0);
    for (bool more = true; more;) {
        more = false;
        for (size_t b = 0; b < branches_.size(); ++b) {
            if (!ready[b] || gone[b]) continue;
            gone[b] = 1, more = true;
            text = std::move(start[b]);
            const std::vector<Edit>& redo = branches_[b].redo;
            for (size_t i = redo.size(); i-- > 0;) {
                if (!put(redo[i])) break;
                forks(static_cast<i64>(b), branches_[b].depth + redo.size() - i);
                if (!within(redo[i], i ? &redo[i - 1] : nullptr) && !see(redo[i].id, text)) return;
            }
        }
    }
}

bool Editor::undo_text(u64 id, std::string* text) const {
    bool found = false;
    undo_texts().each([&](u64 state, std::span<const Piece> pieces) {
        if (state != id) return true;
        text->clear();
        for (const Piece& p : pieces) text->append(p.p, p.len);
        found = true;
        return false;
    });
    return found;
}

bool Editor::undo_time(i64 n, char unit) {
    if (n == 0) return false;
    std::vector<UndoState> all = undo_states();
    std::ranges::sort(all, [](const UndoState& a, const UndoState& b) { return a.id < b.id; });  // (ids are made in order: the order the states were)
    size_t cur = 0;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].current) cur = i;
    const size_t last = all.size() - 1;
    size_t to = cur;
    if (unit == 's') {
        const i64 when = all[cur].id == base_id_ ? (all.size() > 1 ? all[1].when_ms : 0) : all[cur].when_ms;
        const i64 want = when + n * 1000;
        if (n < 0) {
            to = 0;  // (as opened, if every state is newer)
            for (size_t i = cur; i-- > 1;)
                if (all[i].when_ms <= want) {
                    to = i;
                    break;
                }
        } else {
            for (size_t i = cur + 1; i <= last && all[i].when_ms <= want; ++i) to = i;
        }
    } else if (unit == 'f') {
        std::vector<size_t> saved;  // (the saved states, in order)
        for (const u64 id : saves_)
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].id == id) saved.push_back(i);
        std::ranges::sort(saved);
        saved.erase(std::unique(saved.begin(), saved.end()), saved.end());
        if (n < 0) {
            i64 left = -n;
            to = 0;
            for (size_t k = saved.size(); k-- > 0;)
                if (saved[k] < cur && --left == 0) {
                    to = saved[k];
                    break;
                }
        } else {
            i64 left = n;
            to = last;
            for (const size_t i : saved)
                if (i > cur && --left == 0) {
                    to = i;
                    break;
                }
        }
    } else {
        to = n < 0 ? (static_cast<u64>(-n) >= cur ? 0 : cur - static_cast<size_t>(-n)) : std::min(last, cur + static_cast<size_t>(n));
    }
    if (to == cur) return false;
    return undo_to(all[to].id);
}

// ---------------------------------------------------------------- kept in a file

namespace {

constexpr std::string_view kMagic = "blit-undo 1\n";

void put_num(std::string& out, u64 v) {
    out += std::to_string(v);
    out += ' ';
}

struct Reader {
    std::string_view s;
    size_t at = 0;
    bool ok = true;
    u64 num() {
        u64 v = 0;
        size_t k = at;
        while (k < s.size() && s[k] >= '0' && s[k] <= '9') v = v * 10 + static_cast<u64>(s[k++] - '0');
        if (k == at || k >= s.size() || s[k] != ' ') {
            ok = false;
            return 0;
        }
        at = k + 1;
        return v;
    }
    std::string_view bytes(u64 n) {
        if (!ok || n > s.size() - at) {
            ok = false;
            return {};
        }
        const std::string_view out = s.substr(at, n);
        at += n;
        return out;
    }
};

}  // namespace

std::string Editor::undo_save(size_t most) const {
    auto edit_out = [](std::string& out, const Edit& e) {
        std::string text;
        if (e.reversed)
            for (size_t i = e.stash.size(); i-- > 0;) text.append(e.stash[i].p, e.stash[i].len);
        else
            for (const Piece& p : e.stash) text.append(p.p, p.len);
        put_num(out, e.off), put_num(out, e.cur_len), put_num(out, e.cursor0), put_num(out, e.anchor0), put_num(out, e.cursor1);
        put_num(out, e.id), put_num(out, e.group), put_num(out, e.kind), put_num(out, e.sealed ? 1 : 0), put_num(out, static_cast<u64>(std::max<i64>(0, e.when_ms)));
        put_num(out, text.size());
        out += text;
    };
    // All of it; else without the branches; else the newest steps only (the
    // oldest dropped a group at a time), with nothing to redo.
    for (int round = 0; round < 3; ++round) {
        size_t first = 0;
        for (;;) {
            std::string out(kMagic);
            put_num(out, next_id_), put_num(out, next_group_), put_num(out, saved_id_ == state_id() ? 1 : 0);
            put_num(out, undo_.size() - first);
            for (size_t i = first; i < undo_.size(); ++i) edit_out(out, undo_[i]);
            const bool redo = round < 2;
            put_num(out, redo ? redo_.size() : 0);
            if (redo)
                for (const Edit& e : redo_) edit_out(out, e);
            const bool branches = round == 0;
            put_num(out, branches ? branches_.size() : 0);
            if (branches)
                for (const Branch& b : branches_) {
                    put_num(out, static_cast<u64>(b.parent + 1)), put_num(out, b.depth), put_num(out, b.redo.size());
                    for (const Edit& e : b.redo) edit_out(out, e);
                }
            if (out.size() <= most) return out;
            if (round < 2) break;
            if (first >= undo_.size()) return {};
            // (Half of what is left dropped, at a group's edge.)
            first += std::max<size_t>(1, (undo_.size() - first) / 2);
            while (first < undo_.size() && first > 0 && undo_[first].group && undo_[first].group == undo_[first - 1].group) ++first;
        }
    }
    return {};
}

bool Editor::undo_load(std::string_view blob) {
    if (!blob.starts_with(kMagic)) return false;
    Reader r{blob, kMagic.size()};
    const u64 next_id = r.num(), next_group = r.num(), saved = r.num();
    auto edit_in = [&](Edit* e) {
        e->off = r.num(), e->cur_len = r.num(), e->cursor0 = r.num(), e->anchor0 = r.num(), e->cursor1 = r.num();
        e->id = r.num(), e->group = r.num();
        const u64 kind = r.num();
        e->kind = kind <= kDelete ? static_cast<Kind>(kind) : kOther;
        e->sealed = r.num() != 0;
        e->when_ms = static_cast<i64>(r.num());
        const u64 n = r.num();
        const std::string_view text = r.bytes(n);
        if (r.ok && !text.empty()) e->stash = buf.keep(text);
    };
    std::vector<Edit> undo, redo;
    std::vector<Branch> branches;
    for (u64 n = r.num(); r.ok && n-- > 0;) edit_in(&undo.emplace_back());
    for (u64 n = r.num(); r.ok && n-- > 0;) edit_in(&redo.emplace_back());
    for (u64 n = r.num(); r.ok && n-- > 0;) {
        Branch& b = branches.emplace_back();
        b.parent = static_cast<i64>(r.num()) - 1;
        b.depth = r.num();
        for (u64 k = r.num(); r.ok && k-- > 0;) edit_in(&b.redo.emplace_back());
    }
    if (!r.ok || r.at != blob.size()) return false;
    for (const Branch& b : branches)
        if (b.parent >= static_cast<i64>(branches.size()) || b.parent < -1) return false;
    // (Each edit's numbers must fit the text the steps lead through: the
    // last one's, at least, this text.)
    for (const Edit& e : undo)
        if (e.off > buf.size() + e.cur_len + (1ull << 40)) return false;
    if (!undo.empty() && undo.back().off + undo.back().cur_len > buf.size()) return false;
    base_id_ = 0;
    undo_ = std::move(undo);
    redo_ = std::move(redo);
    branches_ = std::move(branches);
    for (Edit& e : undo_) e.sealed = true;
    next_id_ = std::max(next_id_, next_id);
    next_group_ = std::max(next_group_, next_group);
    (void)saved;
    saved_id_ = state_id();  // (it was read with the file's text, as saved)
    ++revision_;
    return true;
}

}  // namespace blit
