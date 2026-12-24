// An App Designer app (.mlapp) in the editor (mlapp.hpp): its class shown,
// what a person writes in it changed as any code is, what App Designer
// writes itself kept as it is (an edit that would change it is not made,
// and it is drawn faint), and the app written back with only the change.
#include <algorithm>

#include "appmatlab.hpp"
#include "common.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "mlapp.hpp"
#include "mlx.hpp"
#include "mlxedit.hpp"
#include "remote.hpp"

namespace blit {

// A .mlapp's tab, one that can be edited.
struct MlappTab final : EditGuard, EditListener {
    MlappTab(MatlabFeature& feature, Editor& editor) : matlab(feature), ed(editor) {}
    MatlabFeature& matlab;
    Editor& ed;
    MlappCode code;
    MlappPlaces places;
    std::string stem;   // its file's name with no ending, as it was opened
    bool lost = false;  // (an edit got past the guard: the parts are no longer known)

    std::vector<std::string> parts() const {
        std::vector<std::string> out;
        for (const auto& [a, b] : places.parts()) out.push_back(ed.buf.text(a, b - a));
        return out;
    }
    bool allow(u64 off, u64* remove_len, std::string_view text) override {
        const u64 size = ed.buf.size();
        std::vector<std::pair<u64, u64>> now;
        auto fits = [&](u64 n) {
            // (The text as it would be: what is before the edit, what is put in, what is after.)
            const u64 end = off + n, made = off + text.size();
            return places.moved(off, end, made, size - n + text.size(),
                                [&](u64 at, u64 len) {
                                    std::string out;
                                    if (at < off) out = ed.buf.text(at, std::min(len, off - at));
                                    if (out.size() < len && at + out.size() < made) out += text.substr(at + out.size() - off, len - out.size());
                                    if (out.size() < len) out += ed.buf.text(at + out.size() - made + end, len - out.size());
                                    return out;
                                },
                                &now);
        };
        if (fits(*remove_len)) return true;
        // A part's last line taken out whole, its line break with it, where
        // that one is App Designer's (dd on the only line of a callback):
        // the line emptied.
        if (text.empty() && *remove_len > 1 && ed.buf.text(off + *remove_len - 1, 1) == "\n" && places.part_at(off) >= 0 && places.part_at(off) == places.part_at(off + *remove_len - 1)) {
            --*remove_len;
            return true;
        }
        matlab.app_refused();
        return false;
    }
    void on_edit(const TextEdit& e) override {
        std::vector<std::pair<u64, u64>> now;
        if (places.moved(e.start, e.old_end, e.new_end, ed.buf.size(), [&](u64 at, u64 len) { return ed.buf.text(at, len); }, &now)) places.set(std::move(now));
        else lost = true;
    }
};

namespace {

std::string stem_of(const std::string& path) {
    const std::string name = path.substr(path.rfind('/') + 1);
    return name.substr(0, name.rfind('.'));
}

}  // namespace

// (Any thread, as mlx_load: what is to be said waits for a frame.)
void MatlabFeature::app_load(Doc& d) {
    app_drop(d);
    MlappCode code;
    std::string why;
    const std::string path = d.ed.path, name = path.substr(path.rfind('/') + 1);
    if (!mlapp_read(d.ed.buf.text(0, d.ed.buf.size()), &code, &why)) {
        code.text = "% This app could not be read: " + why + "\n";
        code.locked = why;
    }
    d.ed.open_bytes(path, code.text);
    d.ed.mark_saved();
    d.mlx = true;
    d.read_only = !code.locked.empty();
    if (d.read_only) {
        app_said_ = name + " is read only here: " + code.locked + ". App Designer can change it";
        return;
    }
    d.app = std::make_shared<MlappTab>(*this, d.ed);
    d.app->places.reset(code);
    d.app->stem = stem_of(path);
    d.app->code = std::move(code);
    d.ed.keeper = d.app.get();
    d.ed.listen(d.app.get());
}

void MatlabFeature::app_drop(Doc& d) {
    if (!d.app) return;
    d.ed.keeper = nullptr;
    d.ed.unlisten(d.app.get());
    d.app.reset();
}

// The app as it is to be written, and from now on what it was. False, and
// why: it would not be the same app with the edit in it.
bool MatlabFeature::app_bytes(Doc& d, std::string* bytes, std::string* why) {
    MlappTab& a = *d.app;
    const std::string name = d.ed.path.substr(d.ed.path.rfind('/') + 1);
    auto no = [&](const std::string& reason) {
        *why = name + " is not saved, and its file is as it was. " + reason;
        return false;
    };
    if (stem_of(d.ed.path) != a.stem) return no("An app's class is named as its file (" + a.code.class_name + "): Save As in App Designer makes one of another name");
    if (a.lost) return no("Its parts can no longer be told apart: copy your change, and open it again");
    std::string reason;
    if (!mlapp_write(a.code, a.parts(), bytes, &reason)) return no(reason);
    MlappCode now;
    if (!mlapp_read(*bytes, &now, &reason)) return no(reason);
    a.code = std::move(now);
    return true;
}

bool MatlabFeature::app_save(Doc& d, std::string* err, unsigned flags) {
    std::string bytes;
    if (!app_bytes(d, &bytes, err)) return false;
    if (!fs_write(d.ed.path, bytes, err, flags)) {
        *err = "cannot save: " + d.ed.path + " (" + *err + ")";
        return false;
    }
    d.ed.mark_saved();
    return true;
}

// Whether a tab is an app still: not one saved as a plain .m.
bool MatlabFeature::app_file(const Doc& d) { return d.app && is_mlapp_path(d.ed.path); }

void MatlabFeature::app_refused() {
    const u64 now = now_ns();
    if (now - app_refused_ns_ < 1'000'000'000ull) return;
    app_refused_ns_ = now;
    status_.notify("App Designer writes that part of the app: not changed here. The callbacks' code and the app's own properties and functions can be", 1);
    status_.redraw();
}

void MatlabFeature::app_tick() {
    if (!app_said_.empty()) status_.notify(std::exchange(app_said_, {}), 1);
}

// Whether the cursor is in what App Designer writes.
bool MatlabFeature::app_fixed(const Doc& d) { return d.app && d.app->places.part_at(d.ed.cursor()) < 0; }

// What App Designer writes, faint: the text's background laid over it.
void MatlabFeature::app_layout(const Doc& d, const Theme& theme, int cell_h, FrameDesc& fd, const TextView& v) {
    static constexpr u32 kNoCell = 0;
    constexpr u32 kMost = kMaxPopups - 40;  // (the boxes over the text need the rest)
    if (!d.app) return;
    const Buffer& buf = d.ed.buf;
    const u64 lines = buf.line_count();
    const int top = v.y - static_cast<int>(v.origin[1]) + static_cast<int>(v.blank_rows) * cell_h;
    auto fixed = [&](u32 r) {
        const u64 line = v.grid.line_at(r);
        return line < lines && d.app->places.part_at(buf.line_start(line)) < 0;
    };
    for (u32 r = 0; r < v.grid.rows; ++r) {
        if (!fixed(r)) continue;
        const u32 from = r;
        while (r + 1 < v.grid.rows && fixed(r + 1)) ++r;
        const int y0 = std::max(v.y, top + static_cast<int>(from) * cell_h), y1 = std::min(v.y + v.h, top + static_cast<int>(r + 1) * cell_h);
        if (y1 <= y0 || fd.popup_count >= kMost) continue;
        Popup& p = fd.popups[fd.popup_count++];
        p.x = v.x;
        p.y = y0;
        p.w = v.w;
        p.h = y1 - y0;
        p.cols = p.rows = 1;
        p.pad_x = p.w;  // (no cell shows: all margin)
        p.cells = &kNoCell;
        p.border_px = 0;
        p.bg = theme.bg;
        p.opacity = 0.5f;
    }
}

// For the tests: the lines of each part, and its function.
std::string MatlabFeature::app_dump(const Doc& d) {
    if (!d.app) return d.mlx && d.read_only ? "read only" : "no app";
    std::string out;
    for (size_t i = 0; i < d.app->code.parts.size(); ++i) {
        const auto [a, b] = d.app->places.parts()[i];
        const std::string& name = d.app->code.parts[i].name;
        out += (out.empty() ? "" : " ") + (name.empty() ? std::string("own") : name) + ":" + std::to_string(d.ed.buf.line_of(a) + 1) + "-" + std::to_string(d.ed.buf.line_of(b) + 1);
    }
    return out;
}

// A file's bytes as its tab's text, for what compares it with the disk's or
// keeps its history (a live script saved as a .m: the text it is).
std::string MatlabFeature::code_of(std::string_view bytes, const std::string& path) {
    std::string out, why;
    if (is_mlapp_path(path)) {
        MlappCode code;
        return mlapp_read(std::string(bytes), &code, &why) ? code.text : std::string();
    }
    if (!is_mlx_path(path)) return std::string(bytes);
    return mlx_edit_open(std::string(bytes), &out, &why) ? out : std::string();
}

}  // namespace blit
