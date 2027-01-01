#include "bundle.hpp"

#include <algorithm>

#include "amount.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string padded(std::string s, size_t n) {
    size_t cells = 0;
    for (const char c : s) cells += (static_cast<u8>(c) & 0xC0) != 0x80;
    if (cells < n) s.append(n - cells, ' ');
    return s;
}

std::string place_words(const StopFrame& f) {
    const std::string& p = f.file.empty() ? f.path : f.file;
    std::string_view s = p;
    if (s.starts_with("sources/")) s.remove_prefix(8);
    return s.empty() ? std::string() : std::string(s) + (f.line ? ":" + std::to_string(f.line) : std::string());
}

}  // namespace

bool bundle_path_ok(std::string_view p) {
    if (p.empty() || p.front() == '/' || p.find('\\') != std::string_view::npos || p.find(':') != std::string_view::npos || p.find('\0') != std::string_view::npos) return false;
    for (size_t at = 0; at <= p.size();) {
        const size_t e = std::min(p.find('/', at), p.size());
        if (p.substr(at, e - at) == "..") return false;
        at = e + 1;
    }
    return true;
}

std::string bundle_json(const Bundle& b) {
    json::Writer w;
    w.begin_object().member("blit_bundle", b.version).member("name", b.name).member("when", b.when).member("stopped", b.stopped).member("program", b.program);
    w.key("steps").begin_array();
    for (const std::string& s : b.steps) w.value(s);
    w.end_array().key("versions").begin_array();
    for (const auto& [what, v] : b.versions) w.begin_object().member("what", what).member("version", v).end_object();
    w.end_array().key("files").begin_array();
    for (const BundleFile& f : b.files) w.begin_object().member("path", f.path).member("what", f.what).member("size", f.size).end_object();
    w.end_array().key("left_out").begin_array();
    for (const auto& [what, n] : b.left_out) w.begin_object().member("what", what).member("times", n).end_object();
    w.end_array().key("not_in").begin_array();
    for (const std::string& s : b.not_in) w.value(s);
    w.end_array().end_object();
    return std::move(w.out);
}

bool bundle_parse(std::string_view text, Bundle* b) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || doc.root()["blit_bundle"].integer() < 1) return false;
    const json::Value j = doc.root();
    b->version = static_cast<int>(j["blit_bundle"].integer());
    b->name = j["name"].str(), b->when = j["when"].str(), b->stopped = j["stopped"].str(), b->program = j["program"].str();
    if (!bundle_path_ok(b->program)) b->program.clear();
    for (const json::Value s : j["steps"]) b->steps.emplace_back(s.str());
    for (const json::Value v : j["versions"]) b->versions.emplace_back(v["what"].str(), v["version"].str());
    for (const json::Value f : j["files"])
        if (bundle_path_ok(f["path"].str())) b->files.push_back({std::string(f["path"].str()), std::string(f["what"].str()), static_cast<u64>(f["size"].integer())});
    for (const json::Value l : j["left_out"]) b->left_out.emplace_back(l["what"].str(), static_cast<u32>(l["times"].integer()));
    for (const json::Value s : j["not_in"]) b->not_in.emplace_back(s.str());
    return true;
}

std::vector<std::string> bundle_steps(std::string_view typed) {
    std::vector<std::string> out;
    for (size_t at = 0; at <= typed.size();) {
        const size_t e = std::min(typed.find(';', at), typed.size());
        std::string_view s = typed.substr(at, e - at);
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        if (!s.empty()) out.emplace_back(s);
        at = e + 1;
    }
    return out;
}

std::string bundle_readme(const Bundle& b) {
    std::string s = "A debug bundle of " + b.name + ", saved by blit on " + b.when + ".\n\n"
                    "Open it in blit (blit FILE" + std::string(kBundleEnd) + ") to look around the stop as in a\n"
                    "debugger, without the program running or its board. It is a .tar.gz: any tar\n"
                    "unpacks it, and its files are plain ones.\n";
    if (!b.stopped.empty()) s += "\nStopped: " + b.stopped + "\n";
    if (!b.steps.empty()) {
        s += "\nSteps:\n";
        for (size_t i = 0; i < b.steps.size(); ++i) s += "  " + std::to_string(i + 1) + ". " + b.steps[i] + "\n";
    }
    s += "\nFiles:\n";
    for (const BundleFile& f : b.files) s += "  " + padded(f.path, 34) + "  " + f.what + "\n";
    s += "\nVersions:\n";
    for (const auto& [what, v] : b.versions) s += "  " + padded(what, 14) + "  " + v + "\n";
    if (!b.left_out.empty()) {
        s += "\nTaken out before it was written:\n";
        for (const auto& [what, n] : b.left_out) s += "  " + what + " (" + std::to_string(n) + ")\n";
    }
    for (size_t i = 0; i < b.not_in.size(); ++i) s += (i ? "  " : "\nNot in it:\n  ") + b.not_in[i] + "\n";
    return s;
}

std::string stop_words(const StopRecord& r) {
    if (r.threads.empty()) return {};
    std::string s = r.exception.empty() ? r.reason.empty() ? std::string("stopped") : r.reason : r.exception;
    const auto t = std::ranges::find(r.threads, r.thread, &StopThread::id);
    const StopThread& th = t == r.threads.end() ? r.threads.front() : *t;
    // (Where in the project it is, past a library's frames.)
    const auto own = std::ranges::find_if(th.frames, [](const StopFrame& f) { return !f.file.empty(); });
    if (!th.frames.empty()) {
        const StopFrame& f = own == th.frames.end() ? th.frames.front() : *own;
        const std::string at = place_words(f);
        s += " in " + f.name + (at.empty() ? "" : " (" + at + ")");
    }
    return s;
}

std::vector<std::string> elf_compilers(std::string_view b) {
    std::vector<std::string> out;
    if (b.size() < 64 || !b.starts_with("\177ELF")) return out;
    const bool wide = b[4] == 2, big = b[5] == 2;
    const auto word = [&](u64 at, int n) {
        u64 v = 0;
        for (int i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>(b[at + static_cast<u64>(big ? n - 1 - i : i)])) << (8 * i);
        return v;
    };
    const int n = wide ? 8 : 4;
    const u64 table = word(wide ? 0x28 : 0x20, n), each = word(wide ? 0x3A : 0x2E, 2), count = word(wide ? 0x3C : 0x30, 2), names = word(wide ? 0x3E : 0x32, 2);
    if (each < (wide ? 64u : 40u) || table > b.size() || each * count > b.size() - table || names >= count) return out;
    const auto bytes_of = [&](u64 i) -> std::string_view {
        const u64 h = table + i * each, off = word(h + (wide ? 0x18 : 0x10), n), size = word(h + (wide ? 0x20 : 0x14), n);
        return off > b.size() || size > b.size() - off ? std::string_view() : b.substr(off, size);
    };
    const std::string_view strings = bytes_of(names);
    for (u64 i = 0; i < count; ++i) {
        const u64 name = word(table + i * each, 4);
        if (name >= strings.size() || !strings.substr(name).starts_with(std::string_view(".comment\0", 9)) || word(table + i * each + 4, 4) == 8) continue;
        const std::string_view text = bytes_of(i);
        for (size_t at = 0; at < text.size() && out.size() < 6;) {
            const size_t e = std::min(text.find('\0', at), text.size());
            if (std::string one(text.substr(at, e - at)); !one.empty() && std::ranges::find(out, one) == out.end()) out.push_back(std::move(one));
            at = e + 1;
        }
    }
    return out;
}

BundlePage bundle_page(const Bundle& b, const StopRecord* stop, const std::vector<BundleLook>& look) {
    BundlePage p;
    const auto put = [&p](std::string_view text, u8 style) {
        if (text.empty()) return;
        p.off.push_back(static_cast<u32>(p.text.size()));
        p.style.push_back(style);
        p.text += text;
    };
    const auto end = [&](BundlePage::Row row = {}) {
        p.text += '\n';
        p.rows.push_back(std::move(row));
    };
    const auto heading = [&](std::string_view s) {
        end();
        put(s, 3);
        end();
    };
    put(b.name, 3), put("  a debug bundle, saved " + b.when + ", to read only", 4), end();
    if (!b.stopped.empty()) put("Stopped: ", 4), put(b.stopped, 0), end();
    if (b.version > kBundleVersion) put("Made by a later blit: what this one does not know of it is not shown", 5), end();
    if (!look.empty()) {
        heading("Look at these before you share it");
        size_t wide = 0;
        const auto place = [](const BundleLook& l) { return l.file + (l.line ? ":" + std::to_string(l.line) : std::string()); };
        for (const BundleLook& l : look) wide = std::max(wide, std::min<size_t>(place(l).size(), 44));
        for (const BundleLook& l : look) put("  " + padded(place(l), wide) + "  ", 0), put(l.what, 5), end({l.file, l.line});
    }
    if (!b.steps.empty()) {
        heading("Steps");
        for (size_t i = 0; i < b.steps.size(); ++i) put("  " + std::to_string(i + 1) + "  ", 4), put(b.steps[i], 0), end();
    }
    if (stop && !stop->details.empty()) {
        heading("What the debugger said");
        for (const std::string& l : stop->details) put("  " + l, 0), end();
    }
    if (stop)
        for (const StopThread& t : stop->threads) {
            if (t.id != stop->thread) continue;
            heading("Call stack");
            size_t wide = 0;
            for (const StopFrame& f : t.frames) wide = std::max(wide, std::min<size_t>(f.name.size(), 40));
            for (size_t i = 0; i < t.frames.size(); ++i) {
                const StopFrame& f = t.frames[i];
                put("  " + padded(std::to_string(i), 3), 4), put(padded(f.name, wide) + "  ", f.file.empty() ? 4 : 0), put(place_words(f), 4);
                end({f.file, f.file.empty() ? 0 : f.line});
            }
            if (t.more) put("  and more, not written down", 4), end();
            if (stop->threads.size() > 1) put("  " + std::to_string(stop->threads.size()) + " threads in all: the Debug tab has them", 4), end();
        }
    heading("Files");
    size_t wide = 0;
    for (const BundleFile& f : b.files) wide = std::max(wide, std::min<size_t>(f.path.size(), 44));
    for (const BundleFile& f : b.files) put("  " + padded(f.path, wide) + "  ", 0), put(padded(size_text(f.size), 10) + "  " + f.what, 4), end({f.path, 0});
    heading("Versions");
    wide = 0;
    for (const auto& [what, v] : b.versions) wide = std::max(wide, what.size());
    for (const auto& [what, v] : b.versions) put("  " + padded(what, wide) + "  ", 4), put(v, 0), end();
    if (!b.left_out.empty()) {
        heading("Taken out before it was saved");
        for (const auto& [what, n] : b.left_out) put("  " + what, 0), put("  " + std::to_string(n), 4), end();
    }
    if (!b.not_in.empty()) {
        heading("Not in it");
        for (const std::string& s : b.not_in) put("  " + s, 0), end();
    }
    end();
    put("Enter opens a file or a frame's source. d shows the stop in the Debug tab.", 4), end();
    return p;
}

}  // namespace blit
