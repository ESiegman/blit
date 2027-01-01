#pragma once
// Setups: what a file of the user's or of a project's sets up in Lua, kept
// as one thing that can go again. This machine's own file, another
// machine's while the working folder is on it, a project's .blit/init.lua
// and .blit/local.lua, and a temporary session are each one (ScriptUi::Setup,
// scripthooks.hpp); src/app/appsetups.cpp runs them and takes them out.
//
// What a setup adds where something of the same name is already (a key, a
// command, a panel's id) covers it: that one waits under it and is there
// again once the setup goes. The setups have ranks: a project's is over the
// user's init.lua, and what init.lua or a plugin adds meanwhile to what it
// covers goes under it. The lists that keep such things are Layered; the
// rules are here, for any list; the keys' are keymap.hpp's own.
#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// The ranks: init.lua and the plugins 0.
enum SetupRank : int { kRankOwn = 0, kRankMachine = 1, kRankProject = 2, kRankPrivate = 3, kRankSession = 8 };

// A list of what scripts registered (T has `owner`, same(T): whether they
// are the same thing's, and refs(f): f called with each function it holds),
// with what is covered by another's.
template <class T>
struct Layered : std::vector<T> {
    struct Under {
        T item;
        std::string by;  // the setup that covers it
        size_t at = 0;   // where it was
    };
    std::vector<Under> under;
    void clear() {
        std::vector<T>::clear();
        under.clear();
    }
};

// Who adds or takes out something, what the owners rank, and how a function
// a list holds is let go of (unref) or held once more (again).
struct SetupWho {
    std::string owner;
    int rank = 0;
    bool typed = false;  // the user's own, just now: over whatever there is
    std::string via;     // a plugin's function did it, asked by `owner`: what is the plugin's is its to change
    std::function<int(std::string_view owner)> rank_of;
    std::function<void(int&)> unref, again;
    bool own(const std::string& o) const { return o == owner || (!via.empty() && o == via); }
};

namespace setups {

// Those `which` says taken out for `w`: its own let go of, a lower owner's
// covered (a setup's `w`) or let go of, a higher one's left (*over says whose).
// `removing`: nothing takes their place; then what it has itself under a
// higher one's is what goes, and with none there, that one. *at: where the
// first was. Whether anything went.
template <class T, class Which>
bool take_out(Layered<T>& list, const SetupWho& w, Which which, bool removing, size_t* at = nullptr, std::string* over = nullptr) {
    bool any = false;
    std::erase_if(list.under, [&](auto& u) {
        if (!which(u.item) || u.by == w.owner || (!w.own(u.item.owner) && (w.rank > 0 || w.rank_of(u.item.owner) > 0))) return false;
        u.item.refs(w.unref);
        return any = true;
    });
    const bool under = any;
    for (size_t i = 0; i < list.size();) {
        T& x = list[i];
        if (!which(x)) {
            ++i;
            continue;
        }
        const bool own = w.own(x.owner);
        if (!own && !w.typed && w.rank_of(x.owner) > w.rank && (!removing || under)) {
            if (over) *over = x.owner;
            ++i;
            continue;
        }
        any = true;
        if (at && *at == std::string::npos) *at = i;
        if (!own && w.rank > 0) list.under.push_back({std::move(x), w.owner, i});
        else x.refs(w.unref);
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return any;
}

// An item (its owner w's) put in, in place of the same thing's (`last`: at
// the end all the same); under a higher owner's.
template <class T>
T* put(Layered<T>& list, const SetupWho& w, T item, bool last = false) {
    size_t at = std::string::npos;
    std::string over;
    // (A plugin's own, made again by its function, whoever called that.)
    const auto same = [&](const T& x) { return x.same(item); };
    item.owner = w.owner;
    if (!w.via.empty() && w.via != w.owner) {
        const bool its = std::ranges::any_of(list, [&](const T& x) { return same(x) && x.owner == w.via; }) ||
                         std::ranges::any_of(list.under, [&](const auto& u) { return same(u.item) && u.item.owner == w.via; });
        if (its) item.owner = w.via;
    }
    SetupWho as = w;
    if (item.owner != w.owner) as.owner = item.owner, as.rank = w.rank_of(item.owner), as.via.clear();
    take_out(list, as, same, false, &at, &over);
    if (!over.empty()) {
        list.under.push_back({std::move(item), over, list.size()});
        return &list.under.back().item;
    }
    if (last || at == std::string::npos) at = list.size();
    return &*list.insert(list.begin() + static_cast<std::ptrdiff_t>(at), std::move(item));
}

// The item `which` says, for `w` to change in place: its own, also where a
// higher owner's covers it; a setup's own copy of a lower owner's. Null: none.
template <class T, class Which>
T* edit(Layered<T>& list, const SetupWho& w, Which which) {
    for (T& x : list)
        if (which(x) && w.own(x.owner)) return &x;
    for (auto& u : list.under)
        if (which(u.item) && w.own(u.item.owner) && u.by != w.owner) return &u.item;
    for (size_t i = 0; i < list.size(); ++i) {
        if (!which(list[i])) continue;
        const int theirs = w.rank_of(list[i].owner);
        if (w.own(list[i].owner) || w.typed || theirs == w.rank) return &list[i];
        if (theirs > w.rank) {
            for (auto& u : list.under)
                if (which(u.item) && w.rank_of(u.item.owner) <= w.rank) return &u.item;
            return &list[i];
        }
        T mine = list[i];
        mine.refs(w.again);
        mine.owner = w.owner;
        list.under.push_back({std::move(list[i]), w.owner, i});
        list[i] = std::move(mine);
        return &list[i];
    }
    return nullptr;
}

// The item `which` says for `w` to fill in as its own: the one of its rank
// there is, else `fresh`, over or under another's.
template <class T, class Which>
T* add(Layered<T>& list, const SetupWho& w, Which which, T fresh) {
    const auto its = [&](const T& x) { return which(x) && (w.own(x.owner) || (w.rank == 0 && w.rank_of(x.owner) == 0)); };
    T* x = nullptr;
    if (const auto there = std::ranges::find_if(list, its); there != list.end()) x = &*there;
    else if (const auto u = std::ranges::find_if(list.under, [&](const auto& c) { return its(c.item) && c.by != w.owner; }); !w.typed && u != list.under.end()) x = &u->item;
    if (!x) return put(list, w, std::move(fresh));
    if (!w.own(x->owner)) x->owner = w.owner;
    return x;
}

// Everything of w.owner's goes, and what it covered is there again. Whether
// anything of the list changed.
template <class T>
bool drop_owner(Layered<T>& list, const SetupWho& w) {
    std::vector<typename Layered<T>::Under> back;
    std::erase_if(list.under, [&](auto& u) {
        if (u.item.owner == w.owner) return u.item.refs(w.unref), true;
        if (u.by != w.owner) return false;
        back.push_back(std::move(u));
        return true;
    });
    bool any = std::erase_if(static_cast<std::vector<T>&>(list), [&](T& x) { return x.owner == w.owner && (x.refs(w.unref), true); }) > 0;
    std::ranges::stable_sort(back, [&](const auto& a, const auto& b) { return w.rank_of(a.item.owner) < w.rank_of(b.item.owner); });
    for (auto& u : back) {
        const auto there = std::ranges::find_if(list, [&](const T& x) { return x.same(u.item); });
        if (there == list.end()) {
            list.insert(list.begin() + static_cast<std::ptrdiff_t>(std::min(u.at, list.size())), std::move(u.item));
            any = true;
            continue;
        }
        const int has = w.rank_of(there->owner), was = w.rank_of(u.item.owner);
        if (has > was) {
            std::string by = there->owner;
            list.under.push_back({std::move(u.item), std::move(by), u.at});
        } else if (has == was) {  // (made again since: that one is what there is)
            u.item.refs(w.unref);
        } else {
            std::swap(*there, u.item);
            std::string by = there->owner;
            list.under.push_back({std::move(u.item), std::move(by), static_cast<size_t>(there - list.begin())});
            any = true;
        }
    }
    return any;
}

}  // namespace setups

}  // namespace blit
