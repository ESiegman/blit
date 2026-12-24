// The performance HUD (perf.hud, "Performance HUD (on or off)", \ xh): a
// box over the window's top right with the frames a second, the frame
// times (the last, the average, the 99th percentile and the most, over the
// last 240 frames) and a graph of them against the display's budget, each
// subsystem's share of a frame (perfhud.hpp's Scopes, timed only while it
// is on), and the memory: resident, its peak and its own, and the parts
// blit knows the size of (the text, Lua, the glyph atlas, the terminals,
// the pictures). And the commands run, and chords pressed, kept for a
// crash report of blit's own (perfhud.hpp's ring, crash.cpp).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "app.hpp"
#include "appcommands.hpp"
#include "appdiag.hpp"
#include "appimage.hpp"
#include "doc.hpp"
#include "look.hpp"
#include "perfhud.hpp"
#include "scripthooks.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

std::string mb(u64 bytes) {
    char b[32];
    if (bytes < (1u << 20)) std::snprintf(b, sizeof b, "%.0f KB", static_cast<double>(bytes) / 1024);
    else std::snprintf(b, sizeof b, bytes >= (10u << 20) ? "%.0f MB" : "%.1f MB", static_cast<double>(bytes) / (1 << 20));
    return b;
}

std::string ms(double v) {
    char b[32];
    std::snprintf(b, sizeof b, v >= 100 ? "%.0f" : "%.1f", v);
    return b;
}

// A key's name without asking SDL (whose names are made in memory): its
// letter, F1 to F24, or the few others a chord is made with.
size_t key_name(SDL_Keycode k, char* out, size_t room) {
    auto put = [&](const char* s) {
        size_t n = 0;
        while (s[n] && n + 1 < room) out[n] = s[n], ++n;
        return n;
    };
    if (k >= SDLK_F1 && k <= SDLK_F12) return static_cast<size_t>(std::snprintf(out, room, "F%u", static_cast<unsigned>(k - SDLK_F1 + 1)));
    if (k >= SDLK_F13 && k <= SDLK_F24) return static_cast<size_t>(std::snprintf(out, room, "F%u", static_cast<unsigned>(k - SDLK_F13 + 13)));
    switch (k) {
    case SDLK_ESCAPE: return put("Esc");
    case SDLK_RETURN: return put("Enter");
    case SDLK_TAB: return put("Tab");
    case SDLK_SPACE: return put("Space");
    case SDLK_BACKSPACE: return put("Backspace");
    case SDLK_DELETE: return put("Delete");
    case SDLK_LEFT: return put("Left");
    case SDLK_RIGHT: return put("Right");
    case SDLK_UP: return put("Up");
    case SDLK_DOWN: return put("Down");
    case SDLK_HOME: return put("Home");
    case SDLK_END: return put("End");
    case SDLK_PAGEUP: return put("PageUp");
    case SDLK_PAGEDOWN: return put("PageDown");
    default: break;
    }
    if (k > 0x20 && k < 0x7F && room > 1) {
        out[0] = static_cast<char>(k >= 'a' && k <= 'z' ? k - 'a' + 'A' : k);
        return 1;
    }
    return static_cast<size_t>(std::snprintf(out, room, "0x%x", static_cast<unsigned>(k)));
}

}  // namespace

// A chord (one with Cmd, Ctrl or Alt, a function key, Esc) into the ring of
// the last commands, as "key Cmd+Shift+P": nothing allocated.
void App::perf_note_key(const SDL_KeyboardEvent& k) {
    const bool gui = k.mod & SDL_KMOD_GUI, ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    const bool fkey = (k.key >= SDLK_F1 && k.key <= SDLK_F12) || (k.key >= SDLK_F13 && k.key <= SDLK_F24) || k.key == SDLK_ESCAPE;
    if (!gui && !ctrl && !alt && !fkey) return;
    char b[perf::kWords];
    size_t n = 0;
    auto add = [&](const char* s) {
        while (*s && n + 1 < sizeof b) b[n++] = *s++;
    };
    add("key ");
    if (ctrl) add("Ctrl+");
    if (alt) add(kMac ? "Option+" : "Alt+");
    if (shift) add("Shift+");
    if (gui) add(kMac ? "Cmd+" : "Super+");
    n += key_name(k.key, b + n, sizeof b - n);
    perf::note_command(std::string_view(b, std::min(n, sizeof b - 1)));
}

// What the memory is now, read at most twice a second (each frame while
// the HUD is on; every few seconds without, for a crash report).
void App::perf_memory(bool hud) {
    const u64 now = now_ns();
    if (perf_mem_ns_ && (perf_mem_full_ || !hud) && now - perf_mem_ns_ < (hud ? 500'000'000ull : 5'000'000'000ull)) return;
    perf_mem_ns_ = now;
    perf_mem_full_ = hud;
    perf_mem_.resident = resident_bytes();
    perf_mem_.peak = peak_resident_bytes();
    perf::note_memory(perf_mem_.resident, perf_mem_.peak);
    if (!hud) return;
    perf_mem_.own = own_memory_bytes();
    perf_mem_.text = perf_mem_.terms = 0;
    std::set<const Doc*> seen;
    each_tab_any([&](Doc& d) {
        if (!seen.insert(&d).second) return;
        perf_mem_.text += d.ed.buf.size() + d.ed.buf.index_bytes();
        if (d.term) perf_mem_.terms += TermTabs::memory_bytes(*d.term);
    });
    perf_mem_.lua = script_ && script_->L ? lua_heap_bytes(script_->L) : 0;
    perf_mem_.atlas = font_ ? static_cast<u64>(font_->atlas_w()) * static_cast<u64>(font_->atlas_h()) : 0;
    perf_mem_.pictures = images().gpu_bytes();
}

int App::perf_wait_ms() const {
    if (!cfg_.perf_hud) return -1;
    const u64 due = perf_mem_ns_ + 500'000'000ull, now = now_ns();
    return due <= now ? 0 : static_cast<int>((due - now) / 1'000'000 + 1);
}

// The HUD's lines, as the box shows them (and perfdump says them).
std::vector<App::PerfLine> App::perf_lines() {
    std::vector<PerfLine> out;
    const perf::Stats st = perf::frame_stats();
    const double budget = pacer_.period_ns() ? static_cast<double>(pacer_.period_ns()) * 1e-6 : 1000.0 / 60;
    auto row = [&](std::string text, u32 ink = 0, u32 style = 0) { out.push_back({std::move(text), ink, style}); };
    char b[160];
    std::snprintf(b, sizeof b, "Performance %6u fps   budget %s ms (%.0f Hz)", perf::fps(), ms(budget).c_str(), 1000.0 / budget);
    row(b, 0, Font::kBold);
    std::snprintf(b, sizeof b, "frame  last %s  avg %s  p99 %s  max %s ms", ms(st.last).c_str(), ms(st.avg).c_str(), ms(st.p99).c_str(), ms(st.max).c_str());
    row(b, st.p99 > budget ? ink::kWarning.ink : 0);
    for (u32 i = 0; i < kPerfGraphRows; ++i) row("", 0);  // (the graph, drawn over these)
    if (const std::string display = pacer_.describe(); !display.empty()) {  // (none without a window)
        const u32 missed = pacer_.recent_dropped();
        row("display  " + display + (pacer_.recent() ? "   dropped " + std::to_string(missed) + " of " + std::to_string(pacer_.recent()) + " moving" : ""), missed ? ink::kWarning.ink : 0);
    }
    std::snprintf(b, sizeof b, "%-18s%8s%8s%8s", "per frame, ms", "last", "avg", "share");
    row(b, kInkMuted);
    double total = 0;
    for (int s = 0; s < perf::kWork; ++s) total += perf::sys_avg(static_cast<perf::Sys>(s));
    for (int s = 0; s < perf::kWork; ++s) {
        const auto sys = static_cast<perf::Sys>(s);
        const double avg = perf::sys_avg(sys);
        std::snprintf(b, sizeof b, "  %-16s%8s%8s%7.0f%%", perf::sys_name(sys), ms(perf::sys_last(sys)).c_str(), ms(avg).c_str(), total > 0 ? avg * 100 / total : 0.0);
        row(b, avg >= budget / 2 ? ink::kWarning.ink : 0);
    }
    std::snprintf(b, sizeof b, "  %-16s%8s%8s", perf::sys_name(perf::kWait), ms(perf::sys_last(perf::kWait)).c_str(), ms(perf::sys_avg(perf::kWait)).c_str());
    row(b, kInkMuted);
    const PerfMemory& m = perf_mem_;
    row("memory  resident " + (m.resident ? mb(m.resident) : std::string("?")) + "  peak " + (m.peak ? mb(m.peak) : std::string("?")) +
        (m.own ? "  own " + mb(m.own) : std::string()));
    row("  text " + mb(m.text) + "   Lua " + mb(m.lua) + "   glyph atlas " + mb(m.atlas), kInkMuted);
    row("  terminals " + mb(m.terms) + "   pictures " + mb(m.pictures), kInkMuted);
    return out;
}

void App::perf_layout(int w, int h, FrameDesc& fd) {
    std::fill(std::begin(perf_box_), std::end(perf_box_), 0);
    if (!cfg_.perf_hud || !font_ || fd.popup_count >= std::size(fd.popups)) return;
    perf_memory(true);
    const std::vector<PerfLine> lines = perf_lines();
    u32 cols = 0;
    for (const PerfLine& l : lines) cols = std::max(cols, width_of(l.text));
    const u32 rows = static_cast<u32>(lines.size());
    TextBox box;
    box.resize(cols, rows);
    for (u32 r = 0; r < rows; ++r) box.put(*font_, r, 0, lines[r].text, lines[r].ink, lines[r].style);
    perf_cells_ = std::move(box.cells);
    const int cw = font_->cell_w(), ch = font_->cell_h(), pad = std::max(cw, pt(8));
    const int bw = static_cast<int>(cols) * cw + 2 * pad, bh = static_cast<int>(rows) * ch + 2 * pad;
    const int bx = std::max(0, w - bw - pt(12) - right_px()), by = std::max(0, std::min(h - status_px() - bh - pt(8), toolbar_px() + pt(44)));
    Popup& q = fd.popups[fd.popup_count++];
    q = Popup{};
    q.x = bx, q.y = by, q.w = bw, q.h = bh;
    q.pad_x = q.pad_y = pad;
    q.cols = cols, q.rows = rows;
    q.cells = perf_cells_.data();
    q.border_px = static_cast<float>(std::max(1, pt(1)));
    q.radius = static_cast<float>(pt(6));
    q.shadow = static_cast<float>(pt(8));
    q.shadow_dy = static_cast<float>(pt(2));
    q.opacity = 0.94f;
    perf_box_[0] = bx, perf_box_[1] = by, perf_box_[2] = bw, perf_box_[3] = bh;
    // The graph: a bar a frame, newest at the right, against the budget (a
    // line); a frame over it amber, over twice it red.
    if (!ui_ || !ui_->ok()) return;
    const Chrome c = chrome();
    const int gx = bx + pad, gy = by + pad + 2 * ch, gw = static_cast<int>(cols) * cw, gh = static_cast<int>(kPerfGraphRows) * ch - pt(2);
    const int bar = std::max(1, pt(2)), step = bar + std::max(1, pt(1));
    const double budget = pacer_.period_ns() ? static_cast<double>(pacer_.period_ns()) * 1e-6 : 1000.0 / 60;
    const u32 n = std::min<u32>(perf::frame_count(), static_cast<u32>(std::max(1, gw / step)));
    double top = budget * 1.25;
    for (u32 i = perf::frame_count() - n; i < perf::frame_count(); ++i) top = std::max(top, perf::frame_ms(i));
    ui_->over_popups();
    ui_->rect(gx, gy, gw, gh, c.field, static_cast<float>(pt(2)), 0.6f);
    for (u32 k = 0; k < n; ++k) {
        const double v = perf::frame_ms(perf::frame_count() - n + k);
        const int bh_px = std::max(1, static_cast<int>(std::lround(v / top * gh)));
        const float* col = v > budget * 2 ? c.red : v > budget ? c.amber : c.accent;
        ui_->rect(gx + gw - static_cast<int>(n - k) * step, gy + gh - bh_px, bar, bh_px, col);
    }
    const int line = gy + gh - static_cast<int>(std::lround(budget / top * gh));
    ui_->rect(gx, line, gw, std::max(1, pt(1)), c.muted, 0, 0.7f);
}

// For the tests: whether the HUD is on and timing, its box (px), the frames
// kept, its lines, and the commands kept, oldest first.
std::string App::perf_dump() {
    std::string out = std::string("hud ") + (cfg_.perf_hud ? "on" : "off") + " timing " + (perf::on() ? "on" : "off");
    out += " box " + std::to_string(perf_box_[0]) + "," + std::to_string(perf_box_[1]) + " " + std::to_string(perf_box_[2]) + "x" + std::to_string(perf_box_[3]);
    out += " frames " + std::to_string(perf::frame_count()) + "\n";
    if (cfg_.perf_hud)
        for (const PerfLine& l : perf_lines()) out += "| " + l.text + "\n";
    for (u32 i = 0; i < perf::ring_kept(); ++i) {
        std::string_view t;
        perf::ring_at(i, nullptr, &t);
        out += "cmd " + std::string(t) + "\n";
    }
    return out;
}

BLIT_COMMANDS(PerfHud, 1910) {
    // (As blit.opt.perf.hud = true does, for this run: init.lua keeps it.)
    cmds.own("Performance HUD (on or off)", {}, [this] {
        if (const std::string wrong = script_set("perf.hud", cfg_.perf_hud ? "false" : "true", "command"); !wrong.empty()) return notify(wrong, kError);
        dirty_ = true;
    }).state = [this] { return cfg_.perf_hud ? 1 : 0; };
}

}  // namespace blit
