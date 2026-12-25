// The ISA tab's own (isa.hpp): a HIP file's GPU code made by appasm.cpp's
// device-only compile, or a built program's, taken out of its code objects
// on the machine it is on; each kernel's registers and memory after its
// heading there, and after its definition in the source (from that compile,
// a program's metadata, or the remarks a build printed); and, when the
// profile shown has GPU PC samples, each instruction's samples, how many
// issued and its top stall reason in columns before it.
//
// Keys in the tab: ]s and [s the next and previous hottest instruction, ]w
// and [w the next and previous thing found in the kernels' code
// (gpuflow.hpp, appkernelcheck.cpp), K an instruction's (or a line's) stalls, t each kind of instruction toned, a
// the next architecture its command names, d its ISA against that one's.
#include <SDL3/SDL.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "appasm.hpp"
#include "appgpu.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "mainqueue.hpp"
#include "strutil.hpp"
#include "asm.hpp"
#include "asmtab.hpp"
#include "buildscan.hpp"
#include "fsio.hpp"
#include "isa.hpp"
#include "missing.hpp"
#include "profile.hpp"
#include "remote.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct IsaUi {
    // Each source file's kernels' resources (full paths, another machine's
    // with its prefix): what the labels after their definitions say.
    std::map<std::string, std::vector<KernelResources>> by_file;
    // And what the open ISA tabs found in their code (gpuflow.hpp), by the
    // files' lines (from 1): what is said after them, a warning or not.
    struct Said {
        std::string text;
        bool warns = false;
    };
    std::map<std::string, std::map<u32, Said>> found;
    u64 found_of = 0;  // (the tabs and their codes that is from)
    u64 gen = 1;
    struct Notes {
        u64 rev = ~0ull, gen = 0, font = ~0ull;
        std::vector<std::pair<u64, std::vector<u32>>> lines;
    };
    std::map<u64, Notes> notes;
    std::vector<GridNote> view_notes[kMaxViews];
    const void* samples_seen = nullptr;  // (the profile whose samples the tabs were filled with)
    // Each view's note beside an ISA tab's cursor line (its instruction's doc), made when the line changes.
    struct Note {
        std::string line;
        u64 font = ~0ull;
        std::vector<u32> cells;
    };
    Note insn_note[kMaxViews];
    // 'd': the tab's ISA as it was, to compare with the next architecture's once it is made.
    u64 compare_id = 0;
    std::string compare_text, compare_arch;
};

namespace {

IsaUi& ui(std::shared_ptr<IsaUi>& p) {
    if (!p) p = std::make_shared<IsaUi>();
    return *p;
}

// The samples, of a profile shown, of one source line's instructions.
const std::map<std::string, InsnSamples>* line_samples(const IsaSamples* s, const std::string& file, u32 line) {
    if (!s || file.empty() || !line) return nullptr;
    auto f = s->find(file);
    if (f == s->end()) {
        // (A relative or differently rooted path: by its end.)
        for (auto it = s->begin(); it != s->end(); ++it)
            if (it->first.ends_with("/" + file.substr(file.find_last_of('/') + 1)) && (file.ends_with(it->first) || it->first.ends_with(file))) {
                f = it;
                break;
            }
        if (f == s->end()) return nullptr;
    }
    auto l = f->second.find(line);
    return l == f->second.end() ? nullptr : &l->second;
}

std::string bar(double frac, int cells) {
    static const char* kEighths[] = {"", "\xE2\x96\x8F", "\xE2\x96\x8E", "\xE2\x96\x8D", "\xE2\x96\x8C", "\xE2\x96\x8B", "\xE2\x96\x8A", "\xE2\x96\x89"};
    const int eighths = static_cast<int>(std::clamp(frac, 0.0, 1.0) * cells * 8 + 0.5);
    std::string s;
    int used = 0;
    for (int i = 0; i < eighths / 8; ++i, ++used) s += "\xE2\x96\x88";
    if (eighths % 8) s += kEighths[eighths % 8], ++used;
    s.append(static_cast<size_t>(std::max(0, cells - used)), ' ');
    return s;
}

std::string top_stall(const InsnSamples& s) {
    std::string best;
    u64 n = 0;
    for (const auto& [why, c] : s.stalls)
        if (c > n) best = why, n = c;
    std::string out;
    for (const char c : best) out += c == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string file_name(std::string_view path) { return std::string(path_base(path)); }

// What is found in the open tabs, by file and line. What only parts the
// lanes is said where nothing else is.
void findings_seen(IsaUi& u, const std::vector<Doc*>& open) {
    u64 of = 0;
    for (const Doc* const d : open)
        if (d->asmv && !d->asmv->checked.findings.empty()) of = (of ^ d->id ^ (d->asmv->checked_gen << 32)) * 0x9E3779B97F4A7C15ull;
    if (of == u.found_of) return;
    u.found_of = of, u.found.clear(), ++u.gen;
    const auto add = [&](const Doc* d, const GpuSource& at, const std::string& text, bool warns) {
        if (!at.line || text.empty()) return;
        IsaUi::Said& s = u.found[at.file.empty() ? d->asmv->path : at.file][at.line];
        if (s.text.empty() || (warns && !s.warns)) s = {text, warns};
        else if (warns == s.warns && s.text.find(text) == std::string::npos) s.text += " \xC2\xB7 " + text;
    };
    for (const Doc* const d : open) {
        if (!d->asmv) continue;
        for (const GpuFinding& g : d->asmv->checked.findings) add(d, g.place, g.label, g.kind != GpuFinding::kDivergent);
    }
    // (Where the values are made that are spilled for another line: what is found at the line itself says enough.)
    const std::map<std::string, std::map<u32, IsaUi::Said>> own = u.found;
    for (const Doc* const d : open) {
        if (!d->asmv) continue;
        for (const GpuFinding& g : d->asmv->checked.findings)
            for (const GpuFinding::Note& n : g.notes) {
                const std::string& file = n.place.file.empty() ? d->asmv->path : n.place.file;
                if (const auto f = own.find(file); f != own.end())
                    if (const auto l = f->second.find(n.place.line); l != f->second.end() && l->second.warns) continue;
                add(d, n.place, n.label, true);
            }
    }
}

constexpr int kColumns = 34;  // "  31.2% ███▍    80%  ALU dependency   │"

}  // namespace

// The kernels' resources found by a compile (or read from a program): the
// labels after their definitions.
void AsmFeature::isa_resources_seen(const std::vector<KernelResources>& res) {
    IsaUi& u = ui(isa_);
    std::map<std::string, std::vector<KernelResources>> fresh;
    for (const KernelResources& r : res)
        if (!r.file.empty() && r.line)
            if (std::vector<KernelResources>& of = fresh[full_path(r.file)]; !resource_label(r).empty()) of.push_back(r);
    for (auto& [file, list] : fresh) u.by_file[file] = std::move(list);
    ++u.gen;
    status_.redraw();
}

// The tab's text from what was made: each kernel's heading with its
// resources, and (with a GPU PC-sample profile shown) each instruction's
// samples before it; toned by kind when asked.
void AsmFeature::isa_fill(Doc& d, i64 to) {
    AsmTab& t = *d.asmv;
    const AsmView& v = t.made;
    const Profile* p = perf_.profile_shown();
    const IsaSamples* samples = p && p->isa ? p->isa.get() : nullptr;
    t.samples = samples;
    // Each line's start in what was made.
    std::vector<size_t> starts{0};
    for (size_t i = 0; i < v.text.size(); ++i)
        if (v.text[i] == '\n') starts.push_back(i + 1);
    const size_t lines = starts.size();
    // The style at each offset of what was made, run by run.
    auto style_at = [&](size_t off) -> u8 {
        auto it = std::upper_bound(v.off.begin(), v.off.end(), static_cast<u32>(off));
        if (it == v.off.begin()) return 0;
        return v.style[static_cast<size_t>(it - v.off.begin() - 1)];
    };
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto mark = [&](u8 st) {
        const u32 at = static_cast<u32>(text.size());
        if (!style.empty() && style.back() == st) return;
        if (!off.empty() && off.back() == at) style.back() = st;
        else off.push_back(at), style.push_back(st);
    };
    // The samples of each line, if any: the file it is of, and its line there.
    u64 total = 0;
    std::vector<const InsnSamples*> on(lines, nullptr);
    if (samples) {
        std::unordered_set<const InsnSamples*> counted;  // (an instruction that comes several times for a line has one count for them all)
        for (size_t k = 0; k < lines; ++k) {
            const u32 line = k < v.line.size() ? v.line[k] : 0;
            std::string file = t.path;
            if (!t.files.empty()) file = k < t.file_of.size() && t.file_of[k] >= 0 ? t.files[static_cast<size_t>(t.file_of[k])] : std::string();
            const auto* by_insn = line_samples(samples, file, line);
            if (!by_insn) continue;
            const size_t a = starts[k], b = k + 1 < lines ? starts[k + 1] - 1 : v.text.size();
            std::string_view l = std::string_view(v.text).substr(a, b - a);
            if (const size_t sc = l.find("  ;"); sc != std::string_view::npos) l = l.substr(0, sc);
            const auto it = by_insn->find(insn_key(l));
            if (it == by_insn->end()) continue;
            on[k] = &it->second;
            if (counted.insert(on[k]).second) total += on[k]->samples;
        }
        if (!total) samples = nullptr;
    }
    std::unordered_map<size_t, const GpuFinding*> found;  // (the surest of a line's: they come first)
    for (const GpuFinding& g : t.checked.findings) found.emplace(g.row, &g);
    t.weight.assign(lines, 0);
    t.line.assign(lines, 0);
    for (size_t k = 0; k < lines; ++k) {
        const size_t a = starts[k], b = k + 1 < lines ? starts[k + 1] - 1 : v.text.size();
        const std::string_view l = std::string_view(v.text).substr(a, b - a);
        if (k < v.line.size()) t.line[k] = v.line[k];
        const bool label = style_at(a) == 3;
        if (samples) {
            mark(4);
            if (on[k]) {
                const InsnSamples& s = *on[k];
                t.weight[k] = s.samples;
                const double frac = static_cast<double>(s.samples) / static_cast<double>(total);
                char head[32];
                std::snprintf(head, sizeof head, "%5.1f%% ", frac * 100);
                std::string col = head + bar(frac * 4, 4);  // (a quarter of all of them fills it)
                if (s.issued_known) {
                    char iss[16];
                    std::snprintf(iss, sizeof iss, " %3.0f%%", 100.0 * static_cast<double>(s.issued) / static_cast<double>(s.samples));
                    col += iss;
                } else {
                    col += "     ";
                }
                std::string why = top_stall(s);
                if (width_of(why) > 14) why = why.substr(0, 13) + "\xE2\x80\xA6";
                col += "  " + why;
                if (frac >= 0.05) mark(static_cast<u8>(6));
                text += col;
                text.append(static_cast<size_t>(std::max<i64>(1, kColumns - static_cast<i64>(width_of(col)))), ' ');
                mark(4);
            } else {
                text.append(kColumns, ' ');
            }
            text += "\xE2\x94\x82 ";
        }
        // The line as made, with its own colours (and, toned, an instruction's kind's).
        u8 tone = 0;
        if (t.tones && !label) {
            tone = static_cast<u8>(8 + static_cast<int>(t.vendor->kind(l)));
        }
        for (size_t i = 0; i < l.size(); ++i) {
            const u8 st = style_at(a + i);
            mark(tone && st == 0 ? tone : st);
            text += l[i];
        }
        // A kernel's heading: its resources after it.
        if (label && !t.res.empty()) {
            const std::string_view name = gpu_function(l);
            for (const KernelResources& r : t.res)
                if (!name.empty() && r.name == name) {
                    const std::string said = resource_label(r);
                    if (said.empty()) break;
                    mark(resource_warn(r) ? 7 : 4);
                    text += "   ; " + said;
                    break;
                }
        }
        if (const auto f = found.find(k); f != found.end()) {
            mark(f->second->kind == GpuFinding::kDivergent ? 4 : 7);
            text += "  ; " + f->second->label;
        }
        if (k + 1 < lines) text += '\n';
    }
    if (text.empty()) text = "(no code)", off = {0}, style = {4};
    // (The first time: at the file's own first function, a kernel say, not
    // at the libraries' code linked in before it: its name's line above
    // the first instruction from one of the file's lines.)
    if (to >= 0) t.placed = true;
    if (!t.placed && t.program.empty())
        for (size_t k = 0; k < lines && k < v.line.size(); ++k) {
            if (!v.line[k]) continue;
            t.placed = true;
            to = static_cast<i64>(k);
            for (size_t j = k; j-- > 0 && k - j < 400;) {
                const std::string_view l = std::string_view(v.text).substr(starts[j], (j + 1 < lines ? starts[j + 1] - 1 : v.text.size()) - starts[j]);
                if (!gpu_function(l).empty()) {
                    to = static_cast<i64>(j);
                    break;
                }
            }
            break;
        }
    panels_.view_fill(d.id, std::move(text), std::move(off), std::move(style), to, 0);
    d.style_bits[6] = (kInkDiagnostic + 1) << kCellInkShift;  // (a hot instruction's share)
    d.style_bits[7] = (kInkDiagnostic + 1) << kCellInkShift;  // (a kernel that spills or uses scratch)
    // The tones: memory in the warning's ink, waits in the error's, the matrix cores in the accent, ...
    const u32 tones[] = {0, 0, kInkAccent, kInkDiagnostic + 2, kInkDiagnostic + 1, kInkAdded, kInkChanged, kInkMuted, kInkDiagnostic};
    for (size_t i = 0; i < std::size(tones); ++i) d.style_bits[8 + i] = tones[i] << kCellInkShift;
    asm_seen_ = {};
    isa_made(d.id, t.made.text);  // (what it was before, for "Compare the ISA with its build before")
    // ('d': the ISA of the architecture before, against this one's, registers numbered afresh in each.)
    if (isa_ && isa_->compare_id == d.id) {
        IsaUi& u = *isa_;
        u.compare_id = 0;
        isa_diff_show(d.id, "ISA: " + file_name(t.program.empty() ? t.path : t.program) + " " + u.compare_arch + " against " + t.arch, u.compare_text, t.made.text);
    }
}

// Each view of a source file with kernels whose resources are known: the
// label after each one's definition (one note to a line: what was there
// first stays), and the ISA tabs refilled when the profile shown changes.
void AsmFeature::isa_marks(FrameDesc& fd) {
    // An ISA tab's cursor line: what its instruction does, beside it.
    Font& fnt = frame_.font();
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || !d->asmv || !d->asmv->vendor || d->asmv->asking) continue;
        IsaUi& u = ui(isa_);
        const u64 row = d->ed.buf.line_of(d->ed.cursor());
        if (row < g.top_line || row >= g.bottom()) continue;
        const u64 start = d->ed.buf.line_start(row), end = d->ed.line_end(row);
        const std::string line = d->ed.buf.text(start, end - start);
        IsaUi::Note& n = u.insn_note[vi];
        if (n.line != line || n.font != fnt.generation()) {
            n.line = line;
            n.font = fnt.generation();
            n.cells.clear();
            if (const std::string said = isa_insn_note(*d, line); !said.empty()) {
                TextBox box;
                box.resize(std::min<u32>(width_of(said) + 2, 160), 1);
                box.put(fnt, 0, 0, "\xE2\x80\xA2 " + said, kInkMuted);
                n.cells = std::move(box.cells);
            }
        }
        if (n.cells.empty()) continue;
        std::vector<GridNote>& notes = u.view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        if (std::ranges::any_of(notes, [&](const GridNote& x) { return x.line == row; })) continue;
        notes.push_back({row, d->ed.col_between(start, end) + 3, n.cells.data(), static_cast<u32>(n.cells.size())});
        g.notes = notes;
    }
    if (!isa_) return;
    IsaUi& u = *isa_;
    const Profile* p = perf_.profile_shown();
    const void* s = p && p->isa ? static_cast<const void*>(p->isa.get()) : nullptr;
    if (s != u.samples_seen) {
        u.samples_seen = s;
        layout_.each_tab([&](Doc& d, bool) {
            if (d.asmv && d.asmv->vendor && !d.asmv->asking && d.asmv->samples != s) isa_fill(d);
        });
    }
    findings_seen(u, docs_.open_docs());
    if (u.by_file.empty() && u.found.empty()) return;
    Font& font = frame_.font();
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || d->ed.path.empty() || d->loading || d->asmv) continue;
        const std::string path = full_path(d->ed.path);
        const auto f = u.by_file.find(path);
        const auto found = u.found.find(path);
        if (f == u.by_file.end() && found == u.found.end()) continue;
        IsaUi::Notes& nt = u.notes[d->id];
        if (nt.rev != d->ed.revision() || nt.gen != u.gen || nt.font != font.generation()) {
            nt.rev = d->ed.revision();
            nt.gen = u.gen;
            nt.font = font.generation();
            nt.lines.clear();
            std::map<u32, IsaUi::Said> on;  // (one note a line: two instances of a template are defined on the same one)
            const auto note = [&](u32 line, const std::string& said, bool warns) {
                IsaUi::Said& one = on[line];
                if (one.text.empty()) one.text = said;
                else if (one.text != said && !one.text.starts_with(said + " \xC2\xB7 ") && !one.text.ends_with(" \xC2\xB7 " + said)) one.text += " \xC2\xB7 " + said;
                one.warns = one.warns || warns;
            };
            if (f != u.by_file.end())
                for (const KernelResources& r : f->second)
                    if (const std::string said = resource_label(r); !said.empty() && r.line) note(r.line, said, resource_warn(r));
            if (found != u.found.end())
                for (const auto& [line, one] : found->second) note(line, one.text, one.warns);
            for (const auto& [line, label] : on) {
                TextBox box;
                box.resize(std::min<u32>(width_of(label.text) + 2, 160), 1);
                box.put(font, 0, 0, "\xE2\x96\xA0 " + label.text, label.warns ? kInkDiagnostic + 1 : kInkMuted);
                nt.lines.push_back({line - 1, std::move(box.cells)});
            }
        }
        if (nt.lines.empty()) continue;
        std::vector<GridNote>& notes = u.view_notes[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        const size_t had = notes.size();
        const u64 count = d->ed.buf.line_count();
        for (const auto& [l, cells] : nt.lines) {
            if (l < g.top_line || l >= g.bottom() || l >= count) continue;
            bool taken = false;
            for (size_t k = 0; k < had && !taken; ++k) taken = notes[k].line == l;
            if (taken) continue;
            const u64 start = d->ed.buf.line_start(l), end = d->ed.line_end(l);
            notes.push_back({l, d->ed.col_between(start, end) + 3, cells.data(), static_cast<u32>(cells.size())});
        }
        g.notes = notes;
    }
}

// The ISA tab's keys (in Vim's Normal mode, or any time without it).
bool AsmFeature::isa_key(const SDL_KeyboardEvent& k) {
    Doc* d = docs_.front_doc();
    if (!d || !d->asmv || !d->asmv->vendor) return false;
    AsmTab& t = *d->asmv;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) return false;
    if (workspace_.config().modal) {
        docs_.vim_attach();
        if (!input_.vim_at_rest()) return false;
    }
    // ]s and [s: the next and previous hottest instruction (the tab's own ] and [; Vim's would look for a misspelt word).
    const int bracket = std::exchange(isa_bracket_, 0);
    if ((k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) && !(k.mod & SDL_KMOD_SHIFT)) {
        isa_bracket_ = k.key == SDLK_RIGHTBRACKET ? 1 : -1;
        return panels_.key_taken(), true;
    }
    if (bracket && k.key == SDLK_S && !(k.mod & SDL_KMOD_SHIFT)) {
        const bool down = bracket > 0;
        const u64 row = d->ed.buf.line_of(d->ed.cursor());
        if (t.weight.empty() || std::all_of(t.weight.begin(), t.weight.end(), [](u64 w) { return w == 0; })) {
            status_.notify("No samples on these instructions: open a profile of GPU PC samples first");
            return panels_.key_taken(), true;
        }
        // The hottest first, then the next hottest, ...: the next of them that way from the cursor's.
        std::vector<size_t> order;
        for (size_t i = 0; i < t.weight.size(); ++i)
            if (t.weight[i]) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return t.weight[a] > t.weight[b]; });
        const auto at = std::find(order.begin(), order.end(), static_cast<size_t>(row));
        size_t to;
        if (at == order.end()) to = down ? order.front() : order.back();
        else if (down) to = at + 1 == order.end() ? order.front() : *(at + 1);
        else to = at == order.begin() ? order.back() : *(at - 1);
        input_.remember_place();
        d->ed.move_to(d->ed.buf.line_start(to), false);
        docs_.cursor_shown();
        status_.redraw();
        return panels_.key_taken(), true;
    }
    if (bracket && k.key == SDLK_W && !(k.mod & SDL_KMOD_SHIFT) && kernels_checked_key(bracket)) return panels_.key_taken(), true;
    if (bracket) return false;
    if (k.mod & SDL_KMOD_SHIFT) {
        if (k.key != SDLK_K) return false;
        // K: what the instruction at the cursor does, and its stalls (or
        // its line's instructions' together) where a profile has them.
        const u64 row = d->ed.buf.line_of(d->ed.cursor());
        std::string mnemonic;
        // (And what was found there first.)
        for (const GpuFinding& g : t.checked.findings)
            if (g.row == row) return status_.notify(g.text, 0, g.text), panels_.key_taken(), true;
        const std::string doc = isa_insn_doc(*d, d->ed.buf.text(d->ed.buf.line_start(row), d->ed.line_end(row) - d->ed.buf.line_start(row)), &mnemonic);
        const Profile* p = perf_.profile_shown();
        if (!p || !p->isa) {
            if (!doc.empty()) return status_.notify(mnemonic + ": " + doc), panels_.key_taken(), true;
            return status_.notify(mnemonic.empty() ? std::string("No instruction on this line") : mnemonic + ": not one blit has words for"), true;
        }
        const u32 line = row < t.line.size() ? t.line[row] : 0;
        std::string file = t.path;
        if (!t.files.empty()) file = row < t.file_of.size() && t.file_of[row] >= 0 ? t.files[static_cast<size_t>(t.file_of[row])] : std::string();
        const auto* by_insn = line_samples(p->isa.get(), file, line);
        if (!by_insn) return status_.notify(doc.empty() ? std::string("No samples on this line") : mnemonic + ": " + doc), true;
        std::string l = d->ed.buf.text(d->ed.buf.line_start(row), d->ed.line_end(row) - d->ed.buf.line_start(row));
        if (const size_t bar_at = l.find("\xE2\x94\x82 "); bar_at != std::string::npos) l = l.substr(bar_at + 4);
        if (const size_t sc = l.find("  ;"); sc != std::string::npos) l = l.substr(0, sc);
        InsnSamples sum;
        const auto one = by_insn->find(insn_key(l));
        std::string what = one != by_insn->end() ? insn_key(l) : file_name(file) + ":" + std::to_string(line);
        for (const auto& [text, s] : *by_insn) {
            if (one != by_insn->end() && text != one->first) continue;
            sum.samples += s.samples;
            sum.issued += s.issued;
            sum.issued_known = sum.issued_known || s.issued_known;
            for (const auto& [why, c] : s.stalls) sum.stalls[why] += c;
        }
        std::vector<std::pair<u64, std::string>> by;
        for (const auto& [why, c] : sum.stalls) by.emplace_back(c, why);
        std::sort(by.rbegin(), by.rend());
        std::string detail;
        for (const auto& [c, why] : by) detail += why + "  " + std::to_string(c) + " (" + std::to_string(c * 100 / std::max<u64>(1, sum.samples)) + "%)\n";
        if (sum.issued_known) detail += "issued  " + std::to_string(sum.issued) + " of " + std::to_string(sum.samples) + "\n";
        const bool cycles = p->unit == "cycles";  // (a thread trace's: each instruction's cycles)
        const std::string head = what + ": " + std::to_string(sum.samples) + (cycles ? " cycles" : sum.samples == 1 ? " sample" : " samples") + (by.empty() ? "" : cycles ? ", most of them " + top_stall(sum) : ", most stalled on " + top_stall(sum));
        if (!doc.empty()) detail += mnemonic + ": " + doc + "\n";
        if (!detail.empty() && detail.back() == '\n') detail.pop_back();
        status_.notify(head, 0, detail.empty() ? std::string() : head + "\n" + detail);
        return panels_.key_taken(), true;
    }
    if (k.key == SDLK_T) {
        t.tones = !t.tones;
        isa_fill(*d);
        status_.notify(t.tones ? "Toned by kind: " + t.vendor->kinds : "Tones off");
        return panels_.key_taken(), true;
    }
    if (k.key == SDLK_F) return isa_next_form(), panels_.key_taken(), true;
    if (k.key == SDLK_A || k.key == SDLK_D) {
        if (t.kernel) return status_.notify("Triton compiled this kernel for " + t.arch + "; another GPU's is a kernel of its own in its cache"), panels_.key_taken(), true;
        if (!t.vendor->arch) return status_.notify(t.vendor->name + "'s code is the same for every GPU"), panels_.key_taken(), true;
        if (!t.program.empty() && k.key == SDLK_A) {
            if (t.archs.size() < 2) return status_.notify("The program has code for " + (t.archs.empty() ? std::string("no other GPU") : t.archs.front() + " only")), true;
            const auto at = std::find(t.archs.begin(), t.archs.end(), t.arch);
            isa_binary_open(t.program, at == t.archs.end() || at + 1 == t.archs.end() ? t.archs.front() : *(at + 1));
            return panels_.key_taken(), true;
        }
        if (t.archs.size() < 2) return status_.notify("The file's compile command names " + (t.archs.empty() ? std::string("no architecture") : "only " + t.archs.front()) + ": blit.opt.gpu.arch names another"), true;
        const auto at = std::find(t.archs.begin(), t.archs.end(), t.arch);
        const std::string next = at == t.archs.end() || at + 1 == t.archs.end() ? t.archs.front() : *(at + 1);
        if (k.key == SDLK_A) {
            t.arch = next;
            asm_ask(*d);
            return panels_.key_taken(), true;
        }
        // d: this ISA against the next architecture's, in a comparison tab.
        if (t.asking) return status_.notify("The code for " + (t.arch.empty() ? std::string("this GPU") : t.arch) + " is still being read"), panels_.key_taken(), true;
        IsaUi& u = ui(isa_);
        u.compare_id = d->id;
        u.compare_text = t.made.text;
        u.compare_arch = t.arch;
        t.arch = next;
        asm_ask(*d);
        return panels_.key_taken(), true;
    }
    return false;
}

// "Show a program's GPU code (ISA)…": the architectures it has code for
// listed on its machine, then the first's (or blit.opt.gpu.arch's) code.
void AsmFeature::isa_binary_pick() {
    const std::string start = workspace_.build_root();
    status_.ask_file("Show a program's GPU code", start.empty() ? std::string() : start + "/", [this](const std::string& path) {
        if (!path.empty()) isa_binary_open(full_path(path), workspace_.config().gpu_arch);
    });
}

void AsmFeature::isa_binary_open(const std::string& program, const std::string& arch) {
    Pane* had_in = nullptr;
    Doc* had = nullptr;
    layout_.each_tab_split([&](Pane* p, Doc& x, bool) {
        if (!had && x.asmv && x.asmv->program == program) had_in = p, had = &x;
    });
    if (had) {
        Doc& d = *had;
        Pane* const keep = input_.keys_split();
        layout_.split_lend(had_in);
        docs_.show_doc(d.id);
        layout_.split_lend(keep);
        if (!arch.empty()) d.asmv->arch = arch;
        asm_ask(d);
        return;
    }
    Doc* d = docs_.new_doc();
    d->title = "ISA: " + file_name(program);  // (whose its code is, and so what it is called, is found out on its machine)
    d->read_only = true;
    d->asmv = std::make_shared<AsmTab>();
    d->asmv->program = program;
    d->asmv->vendor = gpu_vendors().front();
    d->asmv->arch = arch;
    docs_.show_doc(d->id);
    asm_ask(*d);
}

// Why a vendor's code could not be made or read: what its tools said, under
// the one that is not there.
std::string AsmFeature::gpu_failed(const GpuVendor& v, int code, const std::string& err, const std::string& why, const std::string& host) {
    const GpuSaid said = gpu_said(err);
    std::string out;
    if (const std::string& tool = !said.missing.empty() ? said.missing : code == 127 ? v.maker : std::string(); !tool.empty())
        out = not_installed(tool, host) + (tool == v.maker || v.path_said.starts_with("nor ") ? " (" + v.path_said + ")" : "") + "\n";
    // (Without what the scripts say to blit itself.)
    for (size_t at = 0; at < why.size();) {
        const size_t nl = std::min(why.find('\n', at), why.size() - 1);
        if (const std::string_view l = std::string_view(why).substr(at, nl + 1 - at); !l.starts_with("blit-gpu")) out += l;
        at = nl + 1;
    }
    return out;
}

// A program's code listed on its machine, by the tools of the vendor whose
// GPU it is for, which is found out there: the architecture asked for, else
// the first there is.
void AsmFeature::isa_binary_ask(Doc& d) {
    AsmTab& t = *d.asmv;
    std::string host, there;
    const bool far = split_remote(t.program, &host, &there);
    t.asking = true;
    tasks_.host_run(host, gpu_program_command(far ? there : t.program, t.arch, t.form), far ? parent_of(there) : parent_of(t.program), [this, id = d.id, host, far](int code, const std::string& out, const std::string& err) {
        Doc* const tab = docs_.find_doc(id);
        if (!tab || !tab->asmv) return;
        AsmTab& a = *tab->asmv;
        a.asking = false;
        if (std::exchange(a.again, false)) return asm_ask(*tab);  // (another architecture asked for since: that one's code, not this under its name)
        const GpuSaid said = gpu_said(err);
        if (said.vendor) a.vendor = said.vendor, a.form = std::min(said.form, said.vendor->forms.size() - 1);
        if (!said.archs.empty()) a.archs = said.archs;
        if (code != 0) {
            const std::string why = gpu_failed(*a.vendor, code, err, !said.why.empty() ? said.why : err.empty() ? out : err, host);
            a.line.clear();
            a.checked = {}, ++a.checked_gen;
            panels_.view_fill(tab->id, why.empty() ? "The program's GPU code could not be read." : why, {0}, {4}, 0, 0);
            return;
        }
        // (Read on a thread of its own: a library's code is tens of MB.)
        a.asking = true;
        tasks_.job([this, id, out, err, vendor = a.vendor, form = a.form, prefix = far ? remote_prefix(host) : std::string()](std::stop_token) -> std::function<void()> {
            auto l = std::make_shared<GpuListing>(vendor->program_read({out, err, {}, form}));
            auto checked = std::make_shared<GpuChecked>(gpu_check_code(*l, *vendor, form, {}));
            const auto placed = [&](std::string& f) {
                if (f.starts_with('/')) f = prefix + f;
            };
            for (std::string& f : l->code.files) placed(f);
            for (GpuFinding& g : checked->findings) {
                placed(g.place.file);
                for (GpuFinding::Note& n : g.notes) placed(n.place.file);
            }
            return [this, id, l, checked] {
                if (Doc* const now = docs_.find_doc(id); now && now->asmv) isa_binary_take(*now, std::move(*l), std::move(*checked));
            };
        });
    });
}

void AsmFeature::isa_binary_take(Doc& d, GpuListing l, GpuChecked checked) {
    AsmTab& a = *d.asmv;
    a.asking = false;
    if (std::exchange(a.again, false)) return asm_ask(d);  // (another architecture or form asked for since)
    if (!l.arch.empty()) a.arch = l.arch;
    else if (a.arch = gpu_arch_for(*a.vendor, {a.arch}); a.arch.empty() && !a.archs.empty()) a.arch = a.archs.front();
    d.title = a.vendor->forms[a.form] + ": " + file_name(a.program) + (a.arch.empty() ? "" : " (" + a.arch + ")");
    a.files = std::move(l.code.files);
    a.file_of = std::move(l.code.file);
    a.addr = std::move(l.code.addr);
    a.res = std::move(l.res);
    a.made = std::move(l.code.v);
    a.checked = std::move(checked), ++a.checked_gen;
    if (a.made.text.empty()) a.made.text = "(no code)", a.made.line = {0}, a.made.off = {0}, a.made.style = {4};
    a.samples = nullptr;
    isa_fill(d);
    if (a.check) kernels_said(d);
    status_.redraw();
}

// A build's run has ended: what it printed of its kernels' resources
// (clang's -Rpass-analysis=kernel-resource-usage, the HIP template's
// "resources" switch; nvcc's -res-usage) becomes the labels after their
// definitions. Where it did not say where those are, they are looked for in
// the open files that are the same vendor's.
void AsmFeature::isa_build_output(u64 term, const std::string& dir) {
    const Doc* d = docs_.find_doc(term);
    if (!d || !d->term) return;
    TermLines lines;
    if (!panels_.term_lines(*d, &lines)) return;
    std::string host, there;
    const bool far = split_remote(dir, &host, &there);
    std::vector<KernelResources> res;
    for (const GpuVendor* const v : gpu_vendors()) {
        std::vector<KernelResources> said = v->build_said ? v->build_said(lines.text) : std::vector<KernelResources>();
        if (std::ranges::any_of(said, [](const KernelResources& r) { return r.file.empty(); }))
            for (const Doc* const open : docs_.open_docs())
                if (!open->ed.path.empty() && !open->asmv && !open->term && gpu_vendor_of({}, open->ed.path) == v) place_kernels(&said, {}, open->ed.buf.text(0, open->ed.buf.size()), full_path(open->ed.path));
        res.insert(res.end(), std::make_move_iterator(said.begin()), std::make_move_iterator(said.end()));
    }
    if (res.empty()) return;
    for (KernelResources& r : res)
        if (!r.file.empty() && !r.file.starts_with('/') && !is_remote(r.file)) r.file = (far ? there : dir) + "/" + r.file;
    if (far)
        for (KernelResources& r : res)
            if (r.file.starts_with('/')) r.file = remote_prefix(host) + r.file;
    isa_resources_seen(res);
}

// A task's run has ended: what it printed looked at once its terminal can be
// read (on the loop's next turn).
// One that failed, with a GPU's failure in what it printed: the kernel's
// log too (gpu_kernel_log), and rocr-debug-agent's dump, where it ran
// with it ("capture": "rocm"), opened (gpu_dump_after).
void AsmFeature::gpu_run_ended(u64 term, const std::string& dir, const std::string& cmd, int status, bool stopped, i64 started_at) {
    const bool failed = status != 0 && !stopped;
    std::string dump = failed ? gpu_dump_of(cmd) : std::string();
    tasks_.main_queue().post([this, term, dir, failed, started_at, dump = std::move(dump)] {
        isa_build_output(term, dir);
        perf_.hipify_output(term);
        if (failed) gpu_kernel_log(term, dir, started_at);
        if (!dump.empty()) perf_.gpu_dump_after(dir, dump);
    });
}

// A GPU program's run failed: the GPU driver's lines of the kernel's log
// since it began (on its machine), as a problem of the run's, its telling
// line (a fault, a reset, a timeout) its message and every line a note
// under it. Where the log cannot be read, a warning that says why.
void AsmFeature::gpu_kernel_log(u64 term, const std::string& dir, i64 started_at) {
    const Doc* d = docs_.find_doc(term);
    if (!d || !d->term) return;
    TermLines lines;
    if (!panels_.term_lines(*d, &lines) || !gpu_failure_seen(lines.text)) return;
    std::string host, there;
    split_remote(dir, &host, &there);
    tasks_.host_run(host, {"sh", "-c", kernel_log_script(started_at)}, "/", [this, term, host, started_at](int, const std::string& out, const std::string&) {
        if (!panels_.tab_open(term)) return;
        const KernelLog k = read_kernel_log(out, started_at);
        if (k.read && k.lines.empty()) return;
        BuildProblem p;
        p.path.clear();
        p.code = "kernel log";
        if (!k.read) {
            p.severity = 2;
            p.message = "The kernel's log could not be read on " + machine_name(host) + ": " + k.why;
        } else {
            p.severity = k.telling >= 0 ? 1 : 2;
            const std::string& first = k.lines[static_cast<size_t>(k.telling >= 0 ? k.telling : 0)];
            const size_t two = first.find("  ");
            p.message = "GPU driver: " + (two == std::string::npos ? first : first.substr(two + 2));
            for (const std::string& l : k.lines) p.notes.push_back({std::string(), 0, 0, l});
        }
        build_.run_problems(term, {std::move(p)});
    });
}

const std::vector<KernelResources>* AsmFeature::isa_resources_of(const std::string& file) {
    if (!isa_) return nullptr;
    const auto f = isa_->by_file.find(file);
    return f == isa_->by_file.end() ? nullptr : &f->second;
}

// For the tests: the front file's kernel labels, "line: label" each ("none").
std::string AsmFeature::isa_labels_dump() {
    if (!isa_ || !docs_.front_doc() || docs_.front_doc()->ed.path.empty()) return "none";
    const auto f = isa_->by_file.find(full_path(docs_.front_doc()->ed.path));
    if (f == isa_->by_file.end()) return "none";
    std::string out;
    for (const KernelResources& r : f->second) out += (out.empty() ? "" : " | ") + std::to_string(r.line) + ": " + resource_label(r);
    return out;
}

// For the tests: what was found in the kernels of the front file, "line:
// label" each, those that are no warning in brackets ("none").
std::string AsmFeature::kernels_dump() {
    const Doc* const d = docs_.front_doc();
    if (!isa_ || !d || d->ed.path.empty()) return "none";
    findings_seen(*isa_, docs_.open_docs());
    const auto f = isa_->found.find(full_path(d->ed.path));
    if (f == isa_->found.end()) return "none";
    std::string out;
    for (const auto& [line, s] : f->second) out += (out.empty() ? "" : "\n") + std::to_string(line) + ": " + (s.warns ? s.text : "(" + s.text + ")");
    return out;
}

// For the tests: the ISA tab's title, then its lines (the first 400 of them).
std::string AsmFeature::isa_dump() {
    bool pending = false;  // (an assembly tab whose command is still being looked for, on a worker: whether it is the GPU's is not known yet)
    for (Doc* d : docs_.open_docs()) {
        if (d->asmv && !d->asmv->vendor && d->asmv->asking) pending = true;
        if (!d->asmv || !d->asmv->vendor) continue;
        if (d->asmv->asking) return "asking";
        std::string out = d->title + "\n";
        const u64 n = std::min<u64>(400, d->ed.buf.line_count());
        for (u64 l = 0; l < n; ++l) out += d->ed.buf.text(d->ed.buf.line_start(l), d->ed.line_end(l) - d->ed.buf.line_start(l)) + "\n";
        return out;
    }
    return pending ? "asking" : "no ISA";
}

}  // namespace blit
