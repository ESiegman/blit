// Triton's kernels in the assembly tabs (part of AsmFeature): one that
// Triton's cache keeps shown beside the Python it is written in, as its GPU
// code or as every stage of its compile, one after another in the same tab
// (]p and [p), each linked to the Python's lines and to the tabs beside it
// as any IR and assembly are (asm_marks). What the stages are and how each
// is written out is triton.hpp's; who reads them, the IR adapters (ir.hpp)
// and the GPUs' makers (gpucode.hpp).
#include <algorithm>
#include <memory>
#include <utility>

#include "appasm.hpp"
#include "asmtab.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "triton.hpp"

namespace blit {

namespace {

constexpr const char* kLooking = "Looking in Triton's cache\xE2\x80\xA6";

std::string stage_name(const TritonKernel& k, size_t stage) { return std::string(triton_stages()[k.kept[stage].stage].name); }

}  // namespace

// Whether a file is Python that uses Triton: what a compiler makes of it is in Triton's cache.
bool AsmFeature::triton_source(const Doc& d) {
    if (d.asmv || !d.ed.path.ends_with(".py")) return false;
    const std::string head = d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 16384));
    return head.find("import triton") != std::string::npos || head.find("from triton") != std::string::npos;
}

// The kernels in the cache of the front file's machine (else the project's),
// newest first, but the one the cursor is in before them all, then its file's.
void AsmFeature::triton_pick(bool follow) {
    Doc* const front = docs_.front_doc();
    const Doc* const src = front && front->asmv ? docs_.find_doc(front->asmv->source) : front;
    const std::string path = src && !src->ed.path.empty() ? full_path(src->ed.path) : std::string();
    const u32 line = src ? static_cast<u32>(src->ed.buf.line_of(src->ed.cursor()) + 1) : 0;
    std::string host, there;
    if (!split_remote(path, &host, &there)) split_remote(workspace_.build_root(), &host, &there);
    status_.notify(kLooking);
    tasks_.host_run(host, {"sh", "-c", triton_list_script()}, "/", [this, host, path, line, follow](int code, const std::string& out, const std::string& err) {
        if (code != 0) return status_.unnotify(kLooking), status_.notify("Triton's cache could not be read: " + (err.empty() ? "sh failed" : err), 1);
        tasks_.job([this, host, path, line, follow, out](std::stop_token) -> std::function<void()> {
            auto cache = std::make_shared<TritonCache>(triton_list_read(out));
            const std::string prefix = host.empty() ? std::string() : remote_prefix(host);
            u32 in = 0;  // (the line of the kernel the cursor is in: the last defined at or above it)
            for (TritonKernel& k : cache->kernels) {
                if (!k.source.empty()) k.source = prefix + k.source;
                if (k.source == path && k.line <= line) in = std::max(in, k.line);
            }
            auto away = [&](const TritonKernel& k) { return k.source.empty() || k.source != path ? 2 : k.line && k.line == in ? 0 : 1; };
            std::ranges::stable_sort(cache->kernels, {}, away);
            return [this, host, path, in, follow, cache] {
                status_.unnotify(kLooking);
                const std::string where = cache->dir + (host.empty() ? "" : " on " + host);
                if (cache->kernels.empty()) return status_.notify("No Triton kernels in " + where + ": Triton compiles a kernel on its first call, so run the program once", 1);
                std::vector<std::string> items;
                for (const TritonKernel& k : cache->kernels) items.push_back(triton_label(k));
                status_.choose("Triton kernels (" + where + ")", items, [this, path, in, follow, cache](int i) {
                    if (i < 0 || static_cast<size_t>(i) >= cache->kernels.size()) return;
                    const auto k = std::shared_ptr<const TritonKernel>(cache, &cache->kernels[static_cast<size_t>(i)]);
                    triton_open(k, follow, in && k->source == path && k->line == in);
                });
            };
        });
    });
}

// A kernel's Python, with its GPU code in the split to its right, and
// (`follow`) the first stage of its compile between the two. `stay`: the
// cursor is in it already. The tabs of the kernel shown there before are its.
void AsmFeature::triton_open(std::shared_ptr<const TritonKernel> k, bool follow, bool stay) {
    std::vector<int> show;
    if (follow) show.push_back(k->first_ir());
    show.push_back(k->code());
    std::erase(show, -1);
    if (show.empty()) return status_.notify("Triton kept nothing of " + k->name + "'s compile", 1);
    u64 source = 0;
    if (!k->source.empty() && docs_.open_file(k->source, true) && docs_.front_doc() && full_path(docs_.front_doc()->ed.path) == k->source) {
        source = docs_.front_doc()->id;
        if (k->line && !stay) perf_.place_shown(k->line - 1, 0);
        // (The cache has it as it was compiled.)
        std::string host, there = k->source;
        split_remote(k->source, &host, &there);
        tasks_.host_run(host, {"sh", "-c", "[ ! \"$1\" -nt \"$2\" ] || echo newer", "sh", there, k->json}, "/", [this, k](int, const std::string& out, const std::string&) {
            if (out.starts_with("newer")) status_.notify(std::string(path_base(k->source)) + " has changed since Triton compiled " + k->name + ": its lines may have moved (run the program, and choose the kernel again)");
        });
    } else {
        status_.notify(k->source.empty() ? "Triton did not say where " + k->name + " is written" : k->source + " is not there: " + k->name + "'s stages without it");
    }
    Pane* const home = input_.keys_split();
    const u64 with = source ? source : layout_.new_id();  // (what its tabs know each other by)
    Pane* last = source ? home : nullptr;
    std::vector<u64> taken;
    for (size_t i = 0; i < show.size(); ++i) {
        const size_t stage = static_cast<size_t>(show[i]);
        const bool ir = !triton_stages()[k->kept[stage].stage].ir.empty();
        u64 had = 0;
        layout_.each_tab([&](const Doc& x, bool) {
            if (!had && x.asmv && x.asmv->kernel && x.asmv->source == with && (x.asmv->ir != nullptr) == ir && !std::ranges::contains(taken, x.id)) had = x.id;
        });
        Doc* d = had ? docs_.find_doc(had) : nullptr;
        if (d) {
            layout_.tab_shown_there(had);
            last = layout_.tab_split(had);
            d->asmv->places = {}, d->asmv->at = {};  // (another kernel's, maybe)
        } else {
            Pane* into = last ? layout_.split_beside(last) : home;
            if (into && last && show.size() > 1) layout_.split_share(into, 1.0f / static_cast<float>(show.size() - i + 1));
            if (!into) into = last;  // (no room: a tab more in that split)
            layout_.split_lend(into);
            d = docs_.new_doc();
            d->read_only = true;
            d->asmv = std::make_shared<AsmTab>();
            d->asmv->source = with;
            docs_.show_doc(d->id);
            last = into;
        }
        taken.push_back(d->id);
        d->asmv->kernel = k;
        std::string host, there;
        d->asmv->path = !k->source.empty() ? k->source : split_remote(workspace_.build_root(), &host, &there) ? remote_prefix(host) + k->kept[stage].path : k->kept[stage].path;
        triton_stage_set(*d, stage);
        input_.keys_back(home);
    }
}

// A tab made one of another stage of its kernel, its cursor to go where the
// code of the line it was at has gone.
void AsmFeature::triton_stage_set(Doc& d, size_t stage) {
    AsmTab& t = *d.asmv;
    const TritonKernel& k = *t.kernel;
    const Doc* const src = docs_.find_doc(t.source);
    const u64 row = d.ed.buf.line_of(d.ed.cursor()), source_row = src ? src->ed.buf.line_of(src->ed.cursor()) : 0;
    if (!t.places.ends.empty()) {
        // The cursor moved here since the last one was read: its line's
        // place (of a line with none, a brace say, the nearest above that
        // has one). The Python's moved: that. Neither: the place as before.
        const bool moved = row != t.at.row;
        if (moved || source_row != t.at.source_row || !t.at.line) t.at.file.clear(), t.at.line = src ? static_cast<u32>(source_row + 1) : 0;
        if (moved || !t.at.line)
            for (u64 up = 0; up <= row && up < 200; ++up)
                if (const auto at = t.places.of(row - up); !at.empty()) {
                    t.at.file = t.places.files[at.front().file], t.at.line = at.front().line;
                    break;
                }
        t.at.now = true;
    }
    const TritonStage& s = triton_stages()[k.kept[stage].stage];
    t.stage = stage;
    t.listing = k.kept[stage].path;
    t.ir = s.ir.empty() ? nullptr : ir_adapter(s.ir);
    t.vendor = s.gpu.empty() ? nullptr : gpu_vendor(s.gpu);
    t.kind = t.ir ? AsmKind::kIr : AsmKind::kAssembly;
    t.form = s.form;
    t.arch = k.arch;
    t.res.clear(), t.line.clear(), t.weight.clear();
    t.places = {}, t.made = {};
    t.samples = nullptr;
    t.placed = false;
    isa_forget(d.id);
    d.title = triton_stage_title(k, stage);
    code_.set_language(d, t.ir ? t.ir->lang : std::string());
    status_.redraw();
    asm_ask(d);
}

// The tab whose stage the commands change: the one in front, else one on show
// beside the front file (its IR's before its GPU code's), else any on show.
Doc* AsmFeature::triton_tab() {
    Doc* const front = docs_.front_doc();
    if (front && front->asmv && front->asmv->kernel) return front;
    Doc* best = nullptr;
    int most = 0;
    for (Doc* const d : layout_.front_docs()) {
        if (!d->asmv || !d->asmv->kernel) continue;
        const int fits = 1 + (d->asmv->ir ? 1 : 0) + (front && d->asmv->source == front->id ? 2 : 0);
        if (fits > most) best = d, most = fits;
    }
    if (!best) status_.notify("No stage of a Triton kernel on show: Follow a Triton kernel through its compile first");
    return best;
}

void AsmFeature::triton_stage_pick() {
    const Doc* const d = triton_tab();
    if (!d) return;
    const auto k = d->asmv->kernel;
    std::vector<std::string> items;
    for (size_t i = 0; i < k->kept.size(); ++i) items.push_back(stage_name(*k, i) + " (" + std::string(path_base(k->kept[i].path)) + ")");
    status_.find_preview_item("The compile of " + k->name + ", stage by stage", std::move(items), d->asmv->stage, nullptr, [this, id = d->id, k](int i) {
        Doc* const tab = docs_.find_doc(id);
        if (tab && tab->asmv && tab->asmv->kernel == k && i >= 0 && static_cast<size_t>(i) < k->kept.size()) triton_stage_set(*tab, static_cast<size_t>(i));
    }, nullptr);
}

void AsmFeature::triton_stage_step(int by) {
    Doc* const d = triton_tab();
    if (!d) return;
    const AsmTab& t = *d->asmv;
    const i64 to = static_cast<i64>(t.stage) + by;
    if (to < 0) return status_.notify("The " + stage_name(*t.kernel, t.stage) + " is the first that Triton kept of " + t.kernel->name);
    if (to >= static_cast<i64>(t.kernel->kept.size())) return status_.notify("The " + stage_name(*t.kernel, t.stage) + " is the last stage of " + t.kernel->name);
    triton_stage_set(*d, static_cast<size_t>(to));
}

// ]p and [p in a stage's tab: the stage after, the one before. (The GPU
// code's tabs have ]s and [s too: isa_key's.)
bool AsmFeature::triton_key(const SDL_KeyboardEvent& k) {
    const Doc* const d = docs_.front_doc();
    if (!d || !d->asmv || !d->asmv->kernel || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    if (!panels_.view_keys()) return stage_bracket_ = 0, false;
    if (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET) {
        stage_bracket_ = k.key == SDLK_RIGHTBRACKET ? 1 : -1;
        if (d->asmv->vendor) return false;
        return panels_.key_taken(), true;
    }
    const int by = std::exchange(stage_bracket_, 0);
    if (!by || k.key != SDLK_P) return false;
    isa_bracket_ = 0;
    panels_.key_taken();
    triton_stage_step(by);
    return true;
}

}  // namespace blit
