// "Show the heap trace (ESP-IDF)" (heaptrace.hpp): the last dump
// heap_trace_dump() printed in the tab in front (the board's serial
// monitor), its callers found in the board's ELF, the records put
// together by call site on a page (what is still allocated first), and
// those call sites in the quickfix list.

#include <cstdio>
#include <map>
#include <memory>

#include "appfwimage.hpp"
#include "buffer.hpp"
#include "crashscan.hpp"
#include "doc.hpp"
#include "heaptrace.hpp"
#include "lsp.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string hexs(u64 v) { return hex_u64(v, 8); }

// The heap's own functions: their callers are the call site.
bool heap_own(std::string_view f) {
    static constexpr std::string_view kOwn[] = {"heap_caps_", "multi_heap", "trace_malloc", "trace_free", "malloc", "calloc", "realloc", "zalloc", "operator new",
                                                "__wrap_", "_malloc_r", "_calloc_r", "_realloc_r", "strdup", "strndup", "pvPortMalloc", "pvPortCalloc", "esp_heap_"};
    for (const std::string_view o : kOwn)
        if (f.starts_with(o)) return true;
    return false;
}

}  // namespace

void FwImageFeature::heap_trace_show() {
    HeapTrace t;
    if (const Doc* d = docs_.front_doc()) t = heap_trace_read(d->ed.buf.text(0, d->ed.buf.size()));
    if (!t.found) {  // (the serial monitor, whose text is not a buffer's)
        std::string heard;
        for (const auto& [at, line] : terms_.monitor_lines()) heard += line + "\n";
        t = heap_trace_read(heard);
    }
    if (!t.found)
        return status_.notify("No heap trace in this tab, nor in a serial monitor's: have the firmware call heap_trace_init_standalone(), heap_trace_start(), heap_trace_stop() and heap_trace_dump(), and show it in the "
                      "serial monitor",
                      1);
    std::string why;
    const std::string elf = board_image();
    std::shared_ptr<const AddrSource> src = elf.empty() ? nullptr : elf_source(elf, &why);
    if (elf.empty()) why = "no run configuration has a board";
    struct Place {
        std::string words, path;
        u32 line = 0;
        bool own = false;
    };
    std::map<u64, Place> places;
    auto place = [&](u64 a) -> const Place& {
        auto it = places.find(a);
        if (it != places.end()) return it->second;
        Place p;
        if (src) {
            const std::vector<SourceFrame> fs = src->lookup(a);
            if (!fs.empty()) {
                p.words = frame_words(fs.front(), false);
                p.path = fs.front().path, p.line = fs.front().line;
                p.own = heap_own(fs.front().function);
            }
        }
        return places.emplace(a, std::move(p)).first->second;
    };
    const std::vector<HeapSite> sites = heap_sites(
        t, [&](u64 a) { return place(a).words; }, [&](u64 a) { return place(a).own; });
    const bool leaks = t.mode.find("Leaks") != std::string::npos;
    std::string md = "# Heap trace\n\n";
    md += std::to_string(t.list.size()) + " records" + (t.capacity ? " of " + std::to_string(t.capacity) : std::string()) + (t.mode.empty() ? "" : " (" + t.mode + ")") + ". ";
    if (t.leaked_allocs || t.leaked_bytes) md += std::to_string(t.leaked_bytes) + " bytes in " + std::to_string(t.leaked_allocs) + " allocations not freed. ";
    if (t.total_allocs) md += std::to_string(t.total_allocs) + " allocations and " + std::to_string(t.total_frees) + " frees in all.";
    md += "\n\n";
    if (t.overflowed) md += "- **The records filled up:** allocations after that were not recorded (give heap_trace_init_standalone() more records).\n";
    if (!src) md += "- **Callers not found in the ELF:** " + why + "; addresses only.\n";
    if (t.overflowed || !src) md += "\n";
    md += std::string("| Call site | Allocations | Bytes | ") + (leaks ? "Leaked" : "Not freed") + " | Bytes |\n|---|---|---|---|---|\n";
    std::vector<ResultHit> hits;
    for (const HeapSite& s : sites) {
        md += "| `" + hexs(s.addr) + "` " + (s.where.empty() ? std::string() : s.where) + " | " + std::to_string(s.allocs) + " | " + std::to_string(s.bytes) + " | " +
              std::to_string(s.live) + " | " + std::to_string(s.live_bytes) + " |\n";
        const Place& p = place(s.addr);
        if (s.live && !p.path.empty() && p.line) {
            ResultHit h;
            h.path = p.path, h.line = p.line - 1;
            h.label = std::to_string(s.live) + (s.live == 1 ? " allocation, " : " allocations, ") + std::to_string(s.live_bytes) + " bytes not freed";
            h.severity = 2;
            hits.push_back(std::move(h));
        }
    }
    if (!sites.empty()) {
        md += "\nThe largest's callers, from the call site out:\n\n";
        for (const u64 a : sites.front().chain) {
            const Place& p = place(a);
            md += "- `" + hexs(a) + "` " + (p.words.empty() ? std::string("?") : p.words) + "\n";
        }
    }
    panels_.open_page("Heap trace", md);
    if (!hits.empty()) {
        const size_t n = hits.size();
        panels_.quickfix("Heap trace: " + std::to_string(n) + (n == 1 ? " call site" : " call sites") + " not freed", std::move(hits));
    }
}

}  // namespace blit
