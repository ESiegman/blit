// Static stack depth: see stackdepth.hpp.
#include "stackdepth.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>

#include "amount.hpp"

namespace blit {

namespace {

// The quoted text after `key:` in a VCG line ("" if none), its \n kept as such.
std::string field(std::string_view line, std::string_view key) {
    for (size_t at = 0; (at = line.find(key, at)) != std::string_view::npos; at += key.size()) {
        size_t i = at + key.size();
        while (i < line.size() && line[i] == ' ') ++i;
        if (i >= line.size() || line[i] != ':') continue;
        ++i;
        while (i < line.size() && line[i] == ' ') ++i;
        if (i >= line.size() || line[i] != '"') continue;
        std::string out;
        for (++i; i < line.size() && line[i] != '"'; ++i) {
            if (line[i] == '\\' && i + 1 < line.size()) {
                ++i;
                if (line[i] == 'n') out += '\n';
                else out += line[i];
            } else {
                out += line[i];
            }
        }
        return out;
    }
    return {};
}

// "file:line:col" taken apart (from its end: a Windows path's colon stays in the file).
bool where(std::string_view s, std::string* file, u32* line, u32* col) {
    const size_t c2 = s.rfind(':');
    if (c2 == std::string_view::npos || c2 == 0) return false;
    const size_t c1 = s.rfind(':', c2 - 1);
    if (c1 == std::string_view::npos) return false;
    *file = std::string(s.substr(0, c1));
    *line = static_cast<u32>(std::atoi(std::string(s.substr(c1 + 1, c2 - c1 - 1)).c_str()));
    *col = static_cast<u32>(std::atoi(std::string(s.substr(c2 + 1)).c_str()));
    return *line > 0;
}

// "16 bytes (static)", "64 bytes (dynamic)", "64 bytes (dynamic,bounded)".
void frame_of(std::string_view s, StackFn* f) {
    const size_t b = s.find(" bytes");
    if (b == std::string_view::npos) return;
    f->frame = std::strtoull(std::string(s.substr(0, b)).c_str(), nullptr, 10);
    f->known = true;
    f->dynamic = s.find("dynamic") != std::string_view::npos;
    f->bounded = !f->dynamic || s.find("bounded") != std::string_view::npos;
}

// A function by where it is, whatever folder its file is said to be in.
std::string place_of(const StackFn& f) {
    return f.file.substr(f.file.rfind('/') + 1) + ":" + std::to_string(f.line) + ":" + std::to_string(f.col) + ":" + f.name;  // (npos + 1: all of it)
}

}  // namespace

u32 StackGraph::fn(const std::string& title) {
    if (const auto it = by_title_.find(title); it != by_title_.end()) return it->second;
    const u32 i = static_cast<u32>(fns_.size());
    StackFn f;
    f.title = title;
    f.name = title.substr(title.rfind(':') == std::string::npos ? 0 : title.rfind(':') + 1);
    fns_.push_back(std::move(f));
    by_title_.emplace(title, i);
    return i;
}

bool StackGraph::add_ci(std::string_view text, const std::string& dir) {
    if (text.find("graph:") == std::string_view::npos) return false;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with("node:")) {
            const std::string title = field(line, "title");
            if (title.empty()) continue;
            const u32 i = fn(title);
            StackFn& f = fns_[i];
            // (label: name, then where, then its frame; a function with none: its name, then <built-in> or nothing.)
            const std::string label = field(line, "label");
            std::vector<std::string_view> parts;
            for (size_t p = 0; p <= label.size();) {
                const size_t e = std::min(label.find('\n', p), label.size());
                parts.push_back(std::string_view(label).substr(p, e - p));
                p = e + 1;
            }
            if (f.known || parts.size() < 3) continue;  // (known already from another file: kept)
            f.name = std::string(parts[0]);
            if (std::string file; where(parts[1], &file, &f.line, &f.col)) f.file = file, f.dir = dir;
            frame_of(parts[2], &f);
            by_place_.emplace(place_of(f), i);
        } else if (line.starts_with("edge:")) {
            const std::string from = field(line, "sourcename"), to = field(line, "targetname");
            if (from.empty() || to.empty()) continue;
            const u32 a = fn(from), b = fn(to);
            if (std::ranges::find(fns_[a].calls, b) == fns_[a].calls.end()) fns_[a].calls.push_back(b), ++edges_;
            fns_[b].called = true;
        }
    }
    return true;
}

void StackGraph::add_su(std::string_view text, const std::string& dir) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        const size_t t1 = line.find('\t');
        if (t1 == std::string_view::npos) continue;
        const size_t t2 = line.find('\t', t1 + 1);
        const std::string_view head = line.substr(0, t1);
        // (file:line:col:name: the file ends at the first colon followed by digits, a colon, digits and a colon;
        // the name may hold "::".)
        std::string file;
        u32 ln = 0, col = 0;
        size_t name_at = std::string_view::npos;
        for (size_t i = 0; i < head.size(); ++i) {
            if (head[i] != ':') continue;
            size_t j = i + 1, k;
            while (j < head.size() && std::isdigit(static_cast<unsigned char>(head[j]))) ++j;
            if (j == i + 1 || j >= head.size() || head[j] != ':') continue;
            k = j + 1;
            while (k < head.size() && std::isdigit(static_cast<unsigned char>(head[k]))) ++k;
            if (k == j + 1 || k >= head.size() || head[k] != ':') continue;
            file = std::string(head.substr(0, i));
            ln = static_cast<u32>(std::atoi(std::string(head.substr(i + 1, j - i - 1)).c_str()));
            col = static_cast<u32>(std::atoi(std::string(head.substr(j + 1, k - j - 1)).c_str()));
            name_at = k + 1;
            break;
        }
        if (name_at == std::string_view::npos) continue;
        const std::string name(head.substr(name_at));
        // (Its node: a call graph's, by name, a static one's by "file:name"; else one of its own.)
        // (GCC writes a .su's paths as -fdebug-prefix-map changes them, for a
        // build that can be made again elsewhere, and the .ci's as they are:
        // the function of that name at that place in a file of that name.)
        StackFn at_place;
        at_place.name = name, at_place.file = file, at_place.line = ln, at_place.col = col;
        if (by_place_.contains(place_of(at_place))) continue;
        u32 i = ~0u;
        for (const std::string& t : {file + ":" + name, name})
            if (const auto it = by_title_.find(t); it != by_title_.end() && (fns_[it->second].file.empty() || fns_[it->second].file == file || !fns_[it->second].known)) {
                i = it->second;
                break;
            }
        if (i == ~0u) i = fn(by_title_.contains(name) ? file + ":" + name : name);
        StackFn& f = fns_[i];
        if (f.known) continue;
        f.name = name;
        f.file = file;
        f.dir = dir;
        f.line = ln, f.col = col;
        const std::string_view rest = line.substr(t1 + 1);
        const std::string bytes(rest.substr(0, t2 == std::string_view::npos ? std::string_view::npos : t2 - t1 - 1));
        f.frame = std::strtoull(bytes.c_str(), nullptr, 10);
        f.known = true;
        const std::string_view qual = t2 == std::string_view::npos ? std::string_view() : line.substr(t2 + 1);
        f.dynamic = qual.find("dynamic") != std::string_view::npos;
        f.bounded = !f.dynamic || qual.find("bounded") != std::string_view::npos;
    }
}

void StackGraph::solve() {
    enum : u8 { kNew, kOn, kDone };
    std::vector<u8> state(fns_.size(), kNew);
    std::function<void(u32)> visit = [&](u32 i) {
        state[i] = kOn;
        StackFn& f = fns_[i];
        u64 best = 0;
        u32 worst = ~0u;
        u8 flags = 0;
        if (f.dynamic && !f.bounded) flags |= kDynamic;
        for (const u32 c : f.calls) {
            if (fns_[c].title == "__indirect_call") {
                flags |= kIndirect;
                continue;
            }
            if (state[c] == kOn) {  // (a call back into a function on the path: recursion, unbounded)
                flags |= kRecursive;
                continue;
            }
            if (state[c] == kNew) visit(c);
            const StackFn& g = fns_[c];
            if (!g.known) flags |= kUnknown;
            flags |= g.flags;
            if (worst == ~0u || g.depth > best) best = g.depth, worst = c;
        }
        f.depth = f.frame + best;
        f.worst = worst;
        f.flags = flags;
        state[i] = kDone;
    };
    for (u32 i = 0; i < fns_.size(); ++i)
        if (state[i] == kNew) visit(i);
}

std::vector<u32> StackGraph::entries() const {
    std::vector<u32> out;
    for (u32 i = 0; i < fns_.size(); ++i)
        if (fns_[i].known && !fns_[i].called) out.push_back(i);
    std::ranges::stable_sort(out, [&](u32 a, u32 b) { return fns_[a].depth != fns_[b].depth ? fns_[a].depth > fns_[b].depth : fns_[a].name < fns_[b].name; });
    return out;
}

std::vector<u32> StackGraph::callees(u32 f) const {
    std::vector<u32> out = fns_[f].calls;
    std::ranges::stable_sort(out, [&](u32 a, u32 b) { return fns_[a].depth != fns_[b].depth ? fns_[a].depth > fns_[b].depth : fns_[a].name < fns_[b].name; });
    return out;
}

std::vector<std::string> StackGraph::unbounded(u32 from) const {
    std::vector<std::string> why;
    if (from >= fns_.size()) return why;
    // (Nearest first: what it calls itself, then what those call.)
    std::vector<u32> reached{from};
    std::vector<bool> seen(fns_.size());
    seen[from] = true;
    bool recursion = false;
    for (size_t at = 0; at < reached.size() && why.size() < 3; ++at) {
        const StackFn& f = fns_[reached[at]];
        if (std::ranges::find(f.calls, reached[at]) != f.calls.end()) recursion = true, why.push_back("recursion in " + f.name);
        else if (f.dynamic && !f.bounded) why.push_back("a frame of no bound in " + f.name);
        for (const u32 c : f.calls)
            if (!seen[c]) seen[c] = true, reached.push_back(c);
    }
    // (Functions that call each other: none of them by itself.)
    if ((fns_[from].flags & kRecursive) && !recursion && why.size() < 3) why.emplace_back("recursion");
    return why;
}

std::string StackGraph::flag_words(u8 flags) const {
    std::string out;
    auto add = [&](const char* w) { out += (out.empty() ? "" : ", ") + std::string(w); };
    if (flags & kRecursive) add("recursive");
    if (flags & kDynamic) add("a frame of unbounded size");
    if (flags & kIndirect) add("calls through a pointer");
    if (flags & kUnknown) add("calls code with no stack data");
    return out;
}

StackBudget stack_budget(const StackGraph& g, u64 size, bool fpu) {
    StackBudget b;
    b.size = size;
    b.frame = fpu ? 104 : 32;
    auto handler = [](std::string_view n) { return n.ends_with("Handler") || n.ends_with("_isr") || n.starts_with("isr_") || n.ends_with("_IRQHandler"); };
    u64 all = 0;
    for (const u32 e : g.entries()) {  // (worst first)
        const StackFn& f = g.fns()[e];
        if (handler(f.name)) {
            ++b.handlers;
            all += f.depth + b.frame;
            if (b.isr.empty()) b.isr = f.name, b.isr_depth = f.depth;
        } else if (f.name == "main" || (b.main.empty() && f.name.ends_with("main"))) {
            b.main = f.name, b.main_depth = f.depth;
        }
    }
    if (b.main == "app_main") b.isr.clear(), b.isr_depth = 0, b.handlers = 0, all = 0;
    b.nested = b.main_depth + all;
    return b;
}

std::string stack_budget_words(const StackBudget& b) {
    if (b.main.empty()) return {};
    std::string s = b.main + " " + size_text(b.main_depth, 2);
    if (!b.isr.empty()) {
        s += " + interrupts " + size_text(b.isr_depth + b.frame, 2) + " (the deepest handler, " + b.isr + ", and a " + std::to_string(b.frame) + " B frame";
        if (b.handlers > 1) s += "; " + size_text(b.nested - b.main_depth, 2) + (b.handlers == 2 ? std::string(" if both nest") : " if all " + std::to_string(b.handlers) + " nest");
        s += ")";
    }
    if (b.size) {
        const u64 need = b.main_depth + (b.isr.empty() ? 0 : b.isr_depth + b.frame);
        s += " of " + size_text(b.size, 2);
        if (need > b.size) s += ": too small by " + size_text(need - b.size, 2);
        else if (b.nested > b.size && b.handlers > 1) s += ": enough unless interrupts nest";
    } else {
        s += b.main == "app_main" ? ", the main task's stack size not found (sdkconfig's CONFIG_ESP_MAIN_TASK_STACK_SIZE)"
                                  : ", the stack's size not found in the ELF (_Min_Stack_Size, or __StackTop and __StackLimit)";
    }
    return s;
}

}  // namespace blit
