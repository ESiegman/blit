#pragma once
// Who painted what, in Debug builds: the source line that took a place in
// the frame's lists (frame.hpp: PaintSlots) and that wrote each cell of a box
// (textbox.hpp: PaintSites), for the inspector of blit's own interface
// (paintindex.hpp). A painter says nothing of it: a place taken is known by
// the call's own line, and a helper that paints for others takes a last
// argument `PaintSite at = PaintSite::current()` and hands it on, so that
// the line kept is its caller's.
//
// In a Release build all of it is nothing: PaintSite is an empty type,
// PaintSlots a plain array, PaintSites holds nothing (tests/paintrelease_test.cpp).
#include <cstddef>
#include <iterator>
#include <source_location>
#include <vector>

#include "common.hpp"

namespace blit {

#if BLIT_DEV

using PaintSite = std::source_location;  // (a default one, line 0: not known)

// A list of the frame's things, `n` places. Each remembers who took it: the
// first line to ask for it since paint_forget().
template <class T, u32 N>
class PaintSlots {
public:
    template <class I>
    T& operator[](I i, PaintSite at = PaintSite::current()) {
        const size_t k = static_cast<size_t>(i);
        if (!sites_[k].line()) sites_[k] = at;
        return all_[k];
    }
    template <class I>
    const T& operator[](I i) const {
        return all_[static_cast<size_t>(i)];
    }
    T* begin() { return all_; }
    T* end() { return all_ + N; }
    const T* begin() const { return all_; }
    const T* end() const { return all_ + N; }
    static constexpr size_t size() { return N; }
    const PaintSite& site(u32 i) const { return sites_[i]; }
    void forget(u32 n) {
        for (u32 i = 0; i < n && i < N; ++i) sites_[i] = {};
    }

private:
    T all_[N];
    PaintSite sites_[N];
};
// A place, taken for the line `at`.
template <class T, u32 N>
T& paint_slot(PaintSlots<T, N>& list, u32 i, PaintSite at) {
    return list[i, at];
}
template <class T, u32 N>
void paint_forget(PaintSlots<T, N>& list, u32 n) {
    list.forget(n);
}

// Which line wrote each cell of a box.
class PaintSites {
public:
    void assign(size_t cells) { at_.assign(cells, {}); }
    void set(size_t cell, const PaintSite& at) {
        if (cell < at_.size()) at_[cell] = at;
    }
    // (As many as the box has cells; else null: it was filled another way.)
    const PaintSite* of(size_t cells) const { return at_.size() == cells && cells ? at_.data() : nullptr; }

private:
    std::vector<PaintSite> at_;
};
// A popup whose cells are a box's: its cells' lines too.
template <class P, class B>
void paint_sites(P& popup, const B& box) {
    popup.sites = box.sites.of(static_cast<size_t>(popup.cols) * popup.rows);
}

#else

struct PaintSite {
    static constexpr PaintSite current() { return {}; }
};
template <class T, u32 N>
using PaintSlots = T[N];
template <class T, size_t N>
T& paint_slot(T (&list)[N], u32 i, PaintSite) {
    return list[i];
}
template <class T, size_t N>
void paint_forget(T (&)[N], u32) {}

struct PaintSites {
    void assign(size_t) {}
    void set(size_t, PaintSite) {}
};
template <class P, class B>
void paint_sites(P&, const B&) {}

#endif

}  // namespace blit
