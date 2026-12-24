#include "gpucode.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <memory>
#include <set>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// (One style: bytes under a KB, else KB to a tenth: 4.1 KB, 1 KB.)
std::string kb(i64 bytes) {
    if (bytes < 1024) return std::to_string(bytes) + " B";
    if (bytes % 1024 == 0) return std::to_string(bytes / 1024) + " KB";
    char b[32];
    std::snprintf(b, sizeof b, "%.1f KB", static_cast<double>(bytes) / 1024.0);
    return b;
}

template <typename F>
void each_line(std::string_view text, F f) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        f(text.substr(at, nl - at));
        at = nl + 1;
    }
}

struct Added {
    int order;
    std::unique_ptr<const GpuVendor> vendor;
};
std::vector<Added>& added() {
    static std::vector<Added> list;
    return list;
}

}  // namespace

// ---------------------------------------------------------------- a kernel's resources

std::vector<ResourceSaid> resources_said(const KernelResources& r) {
    std::vector<ResourceSaid> out;
    if (!r.shown) return out;
    for (const CountShown& c : *r.shown) {
        ResourceSaid s{c.name, {}, false};
        bool known = false, some = false;
        for (std::string_view v = c.value; !v.empty();) {
            const size_t open = v.find('{'), close = v.find('}', open);
            s.value += v.substr(0, open);
            if (open == std::string_view::npos || close == std::string_view::npos) break;
            const std::string_view in = v.substr(open + 1, close - open - 1);
            const size_t colon = in.find(':');
            const i64 n = r.count(in.substr(0, colon));
            known |= n >= 0, some |= n > 0;
            if (colon == std::string_view::npos) s.value += std::to_string(std::max<i64>(0, n));
            else if (in.substr(colon + 1) == "b") s.value += kb(std::max<i64>(0, n));
            v.remove_prefix(close + 1);
        }
        if (!known || (!some && (c.how & CountShown::kNotZero))) continue;
        s.warn = some && (c.how & CountShown::kWarn);
        out.push_back(std::move(s));
    }
    return out;
}

std::string resource_label(const KernelResources& r) {
    std::string out;
    for (const ResourceSaid& s : resources_said(r)) out += (out.empty() ? "" : " \xC2\xB7 ") + s.name + (s.value.empty() ? "" : " ") + s.value;
    return out;
}

bool resource_warn(const KernelResources& r) { return std::ranges::any_of(resources_said(r), &ResourceSaid::warn); }

void merge_resources(std::vector<KernelResources>* into, const std::vector<KernelResources>& more) {
    for (const KernelResources& m : more) {
        const auto it = std::ranges::find(*into, m.name, &KernelResources::name);
        if (it == into->end()) {
            into->push_back(m);
            continue;
        }
        for (const auto& [what, n] : m.counts)
            if (it->count(what) < 0) it->counts[what] = n;
        if (it->file.empty()) it->file = m.file, it->line = m.line;
        if (!it->shown) it->shown = m.shown;
    }
}

namespace {

// A function's own name out of one a compiler gave it: _Z5saxpyifPKfPf's, a::b<int>(float)'s.
std::string own_name(const std::string& name) {
    const std::string whole = demangle_names(name);
    std::string_view d = whole;
    d = d.substr(0, d.find('('));
    d = d.substr(0, d.find('<'));
    size_t from = d.size();
    while (from > 0 && word_char(d[from - 1])) --from;
    return std::string(d.substr(from));
}

// Whether a line of source has a name with a bracket after it.
bool has_function(std::string_view l, std::string_view name) {
    for (size_t at = 0; (at = l.find(name, at)) != std::string_view::npos; at += name.size()) {
        if (at > 0 && word_char(l[at - 1])) continue;
        const std::string_view after = trim(l.substr(at + name.size()));
        if (after.starts_with('(')) return true;
    }
    return false;
}

}  // namespace

void place_kernels(std::vector<KernelResources>* res, const AsmView& v, std::string_view source_text, const std::string& path) {
    std::vector<std::string_view> source;
    each_line(source_text, [&](std::string_view l) { source.push_back(l); });
    // Each function's first line that is of the file (where all of it was inlined into, not an inlined call's own).
    std::map<std::string, u32, std::less<>> first;
    std::string_view in;
    size_t row = 0;
    each_line(v.text, [&](std::string_view l) {
        if (const std::string_view f = gpu_function(l); !f.empty()) in = f;
        if (const auto places = v.places.of(row); !in.empty() && !places.empty() && same_source(v.places.files[places.back().file], path)) first.try_emplace(std::string(in), places.back().line);
        ++row;
    });
    for (KernelResources& r : *res) {
        if (r.line || !r.file.empty()) continue;
        const std::string name = own_name(r.name);
        if (name.empty()) continue;
        const auto it = first.find(r.name);
        size_t found = source.size();
        for (size_t k = it == first.end() ? 0 : std::min<size_t>(it->second, source.size()); k-- > 0 && found == source.size();)
            if (has_function(source[k], name)) found = k;
        for (size_t k = 0; k < source.size() && found == source.size(); ++k)
            if (has_function(source[k], name)) found = k;
        if (found < source.size()) r.file = path, r.line = static_cast<u32>(found + 1);
    }
}

i64 GpuShared::of(std::string_view function) const {
    i64 sum = 0;
    std::set<std::string_view> seen;
    std::vector<std::string_view> next{function};
    while (!next.empty()) {
        const std::string_view n = next.back();
        next.pop_back();
        if (!seen.insert(n).second) continue;
        if (const auto b = bytes.find(n); b != bytes.end()) sum += b->second;
        if (const auto f = names.find(n); f != names.end()) next.insert(next.end(), f->second.begin(), f->second.end());
    }
    return sum;
}

// ---------------------------------------------------------------- the code, written

std::string_view gpu_function(std::string_view line) {
    if (line.empty() || std::string_view(" \t.$%;(").find(line[0]) != std::string_view::npos) return {};
    const size_t colon = line.find(':');
    if (colon == std::string_view::npos || (colon + 1 < line.size() && line[colon + 1] != ' ' && line[colon + 1] != '\r')) return {};
    return line.substr(0, colon);
}

void GpuText::mark(u8 style) {
    AsmView& v = iv_.v;
    const u32 at = static_cast<u32>(v.text.size());
    if (!v.style.empty() && v.style.back() == style) return;
    if (!v.off.empty() && v.off.back() == at) v.style.back() = style;
    else v.off.push_back(at), v.style.push_back(style);
}

void GpuText::place(std::vector<Place> at) {
    at_ = std::move(at);
    std::erase_if(at_, [](const Place& p) { return p.file.empty() || !p.line; });
}

void GpuText::end(bool code, u64 addr) {
    AsmView& v = iv_.v;
    v.text += '\n';
    i32 file = -1;
    u32 line = 0;
    if (code && !at_.empty()) {
        for (const Place& p : at_) v.places.add(v.places.file(p.file), p.line);
        const Place& p = at_.front();
        if (source_.empty()) {
            const auto it = std::ranges::find(iv_.files, p.file);
            file = static_cast<i32>(it - iv_.files.begin());
            if (it == iv_.files.end()) iv_.files.push_back(p.file);
            line = p.line;
        } else if (same_source(p.file, source_)) {
            line = p.line;
        }
    }
    v.places.line_done();
    v.line.push_back(line);
    iv_.file.push_back(file);
    iv_.addr.push_back(addr);
}

void GpuText::function(std::string_view name, std::string_view note) {
    at_.clear();
    mark(3);
    iv_.v.text += std::string(name) + ":";
    if (!note.empty()) mark(4), iv_.v.text += "  ; " + std::string(note);
    end(false, 0);
}

void GpuText::label(std::string_view name) {
    mark(3);
    iv_.v.text += std::string(name) + ":";
    end(false, 0);
}

void GpuText::insn(std::string_view text, std::string_view note, u64 addr) {
    text = trim(text);
    if (text.empty()) return;
    std::string& out = iv_.v.text;
    mark(0);
    out += "    ";
    // (Its operands from the ninth column of its name on, but where it says first what it is assigned to.)
    const std::string_view name = columns_ ? insn_name(text) : std::string_view();
    const size_t end_at = name.empty() ? 0 : static_cast<size_t>(name.data() - text.data()) + name.size();
    std::string rest(trim(text.substr(end_at)));
    std::ranges::replace(rest, '\t', ' ');
    out += text.substr(0, end_at);
    if (end_at && !rest.empty()) out.append(text[0] != '%' && name.size() < 8 ? 8 - name.size() : 1, ' ');
    out += rest;
    if (!note.empty()) mark(4), out += "  ; " + std::string(note);
    end(true, addr);
}

IsaView GpuText::done() {
    if (!iv_.v.text.empty()) iv_.v.text.pop_back();
    return std::move(iv_);
}

// ---------------------------------------------------------------- instructions

std::string_view insn_family(std::string_view mnemonic, const InsnFamily* families, size_t count) {
    const InsnFamily* best = nullptr;
    size_t len = 0;
    for (size_t i = 0; i < count; ++i) {
        const std::string_view p = families[i].prefix;
        if (p.size() > len && mnemonic.starts_with(p)) best = &families[i], len = p.size();
    }
    return best ? std::string_view(best->text) : std::string_view();
}

std::string_view insn_name(std::string_view insn) {
    insn = trim(insn);
    auto word = [&]() {
        const std::string_view w = insn.substr(0, insn.find_first_of(" \t"));
        insn = trim(insn.substr(w.size()));
        return w;
    };
    std::string_view w = word();
    while (w.starts_with('@') && !insn.empty()) {
        if (insn.starts_with("= ")) return {};  // (LLVM's "@tile = ...": a variable)
        w = word();
    }
    if (insn.starts_with("= ")) word(), w = word();
    if (w.empty() || w.back() == ':' || w.front() == '.' || w.front() == ';') return {};
    return w;
}

// ---------------------------------------------------------------- the vendors

GpuAdded::GpuAdded(int order, GpuVendor v) {
    std::vector<Added>& list = added();
    list.insert(std::ranges::upper_bound(list, order, {}, &Added::order), {order, std::make_unique<const GpuVendor>(std::move(v))});
}

const std::vector<const GpuVendor*>& gpu_vendors() {
    static const std::vector<const GpuVendor*> list = [] {
        std::vector<const GpuVendor*> all;
        for (const Added& a : added()) all.push_back(a.vendor.get());
        return all;
    }();
    return list;
}

const GpuVendor* gpu_vendor(std::string_view name) {
    for (const GpuVendor* v : gpu_vendors())
        if (v->name == name) return v;
    return nullptr;
}

const GpuVendor* gpu_vendor_of(const std::vector<std::string>& argv, std::string_view file) {
    if (!argv.empty())
        for (const GpuVendor* v : gpu_vendors())
            if (v->command(argv)) return v;
    for (const GpuVendor* v : gpu_vendors())
        for (const std::string_view end : v->files)
            if (file.ends_with(end)) return v;
    return nullptr;
}

std::string gpu_arch_for(const GpuVendor& v, const std::vector<std::string>& named) {
    if (!v.arch) return {};
    for (std::string_view list : named)
        while (!list.empty()) {
            const std::string_view one = trim(list.substr(0, list.find_first_of(";, ")));
            if (!one.empty() && v.arch(one)) return std::string(one);
            list.remove_prefix(std::min(list.size(), list.find_first_of(";, ") == std::string_view::npos ? list.size() : list.find_first_of(";, ") + 1));
        }
    return {};
}

std::vector<std::string> with_tools(const std::string& path, std::vector<std::string> argv) {
    std::vector<std::string> out{"sh", "-c", "PATH=\"${PATH:-/usr/bin:/bin}" + path + "\"; export PATH; exec \"$@\"", "sh"};
    for (std::string& w : argv) out.push_back(std::move(w));
    return out;
}

std::vector<std::string> gpu_program_command(const std::string& program, const std::string& arch, size_t form) {
    std::string path, script = "p=" + sh_quote(program) + "\n", last;
    bool first = true;
    for (const GpuVendor* v : gpu_vendors()) {
        path += v->path;
        const size_t f = form < v->forms.size() ? form : 0;
        const std::string body = "a=" + sh_quote(arch == "native" ? std::string() : gpu_arch_for(*v, {arch})) + "; echo " + sh_quote("blit-gpu: " + v->name + " " + std::to_string(f)) + " >&2\n" + v->program(f) + "\n";
        if (v->program_is.empty()) {
            last = body;
            continue;
        }
        script += (first ? "if " : "elif ") + v->program_is + "; then\n" + body;
        first = false;
    }
    if (last.empty()) last = "echo 'blit-gpu-why: no GPU code blit can read' >&2; exit 4\n";
    script += first ? last : "else\n" + last + "fi\n";
    return with_tools(path, {"sh", "-c", script});
}

GpuSaid gpu_said(std::string_view err) {
    GpuSaid s;
    each_line(err, [&](std::string_view l) {
        l = trim(l);
        auto after = [&](std::string_view head) { return l.starts_with(head) ? trim(l.substr(head.size())) : std::string_view(); };
        if (const std::string_view v = after("blit-gpu: "); !v.empty()) {
            const size_t sp = v.rfind(' ');
            s.vendor = gpu_vendor(v.substr(0, sp));
            s.form = 0;
            if (sp != std::string_view::npos) std::from_chars(v.data() + sp + 1, v.data() + v.size(), s.form);
        } else if (const std::string_view a = after("blit-gpu-arch: "); !a.empty()) {
            if (std::ranges::find(s.archs, a) == s.archs.end()) s.archs.emplace_back(a);
        } else if (const std::string_view w = after("blit-gpu-why: "); !w.empty()) {
            s.why += (s.why.empty() ? "" : "\n") + std::string(w);
        } else if (const std::string_view m = after("blit-gpu-missing: "); !m.empty()) {
            s.missing = std::string(m);
        }
    });
    return s;
}

}  // namespace blit
