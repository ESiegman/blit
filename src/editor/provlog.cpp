#include "provlog.hpp"

#include <sys/stat.h>

#include <cstdio>
#include <format>

#include <algorithm>
#include <utility>

#include "fnv.hpp"
#include "json.hpp"
#include "shell.hpp"

namespace blit {

std::vector<ProvWord> prov_words(std::string_view cmd) {
    std::vector<ProvWord> words;
    bool to = false;  // (the word before says that this one is written)
    size_t digits = std::string_view::npos;  // (where a word of digits alone ended)
    for (ShWord& w : sh_line(cmd)) {
        if (w.op) {
            if (w.text.contains('>') && w.text != "<>") {
                if (digits == w.at) words.pop_back();  // (2>: which output, not a word)
                to = true;
            } else if (w.text != "&") {  // (&> and >&: still the output's name)
                to = false;
            }
            digits = std::string_view::npos;
            continue;
        }
        const bool number = w.end - w.at == w.text.size() && w.text.find_first_not_of("0123456789") == std::string::npos;
        digits = number ? w.end : std::string_view::npos;
        // (--output=x.csv, dd's of=disk.img)
        for (const std::string_view flag : {"--output=", "--out=", "--outfile=", "of="})
            if (w.text.starts_with(flag)) w.text.erase(0, flag.size()), to = true;
        const bool names = w.text == "-o" || w.text == "--output" || w.text == "--out" || w.text == "--outfile" || w.text == "-out";
        words.push_back({std::move(w.text), to});
        to = names;
    }
    return words;
}

bool prov_is_source(std::string_view path, std::string_view head) {
    if (head.starts_with("#!")) return true;
    const std::string_view leaf = path.substr(path.rfind('/') + 1);
    if (leaf == "Makefile" || leaf == "makefile" || leaf == "CMakeLists.txt") return true;
    const size_t dot = leaf.rfind('.');
    if (dot == std::string_view::npos) return false;
    static constexpr std::string_view kEnds[] = {"py", "m", "R", "r", "jl", "sh", "bash", "zsh", "lua", "tcl", "pl", "rb", "js", "mjs", "ts", "sql", "mk", "cmake", "c", "h", "cc", "hh",
                                                 "cpp", "hpp", "cxx", "hxx", "cu", "rs", "go", "java", "f90", "v", "sv", "svh", "vhd", "vhdl"};
    return std::ranges::contains(kEnds, leaf.substr(dot + 1));
}

std::string prov_hash(const std::string& path, u64* size, std::stop_token stop, u64 most) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    u64 h = kFnvShortStart, n = 0;
    std::vector<unsigned char> buf(size_t{1} << 18);
    bool read = true;
    while (n < most && read) {
        const size_t got = std::fread(buf.data(), 1, static_cast<size_t>(std::min<u64>(buf.size(), most - n)), f);
        if (!got) break;
        h = fnv1a(std::string_view(reinterpret_cast<const char*>(buf.data()), got), h);
        n += got;
        read = !stop.stop_requested();
    }
    read = read && !std::ferror(f);
    std::fclose(f);
    if (!read) return {};
    if (size) *size = n;
    return std::format("{:016x}", h);
}

std::string prov_now(const ProvFile& then, std::stop_token stop) {
    // (Older logs kept the hash of a file's first GiB, and that as its size.)
    constexpr u64 kOnce = 1ull << 30;
    struct stat st{};
    if (::stat(then.path.c_str(), &st) != 0) return "gone";
    if (then.hash.empty()) return "not known (it could not be read then)";
    const u64 size = static_cast<u64>(st.st_size);
    const bool part = then.size == kOnce && size > kOnce;
    if (!part && size != then.size) return "**changed**";
    const std::string hash = prov_hash(then.path, nullptr, stop, part ? kOnce : ~0ull);
    if (hash.empty()) return "not known (it cannot be read)";
    if (hash != then.hash) return "**changed**";
    return part ? "the same in its first GB (no more of it was kept)" : "the same";
}

std::string prov_line(const ProvRun& r) {
    json::Writer w;
    w.begin_object().member("name", r.name).member("cmd", r.cmd).member("dir", r.dir).member("commit", r.commit).member("dirty", r.dirty).member("variants", r.variants);
    w.member("status", r.status).member("started", r.started).member("ended", r.ended);
    for (const auto* list : {&r.inputs, &r.written}) {
        w.key(list == &r.inputs ? "inputs" : "written").begin_array();
        for (const ProvFile& f : *list) w.begin_array().value(f.path).value(f.hash).value(f.size).end_array();
        w.end_array();
    }
    w.end_object();
    return w.out;
}

std::vector<ProvRun> prov_runs_read(const std::string& text) {
    std::vector<ProvRun> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        json::Doc d;
        if (d.parse(text.substr(at, nl - at))) {
            const json::Value v = d.root();
            ProvRun r;
            r.name = v["name"].str(), r.cmd = v["cmd"].str(), r.dir = v["dir"].str(), r.commit = v["commit"].str(), r.variants = v["variants"].str();
            r.dirty = v["dirty"].boolean(), r.status = static_cast<int>(v["status"].integer()), r.started = v["started"].integer(), r.ended = v["ended"].integer();
            for (const json::Value f : v["inputs"]) r.inputs.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u64>(f.at(2).integer())});
            for (const json::Value f : v["written"]) r.written.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u64>(f.at(2).integer())});
            out.push_back(std::move(r));
        }
        at = nl + 1;
    }
    return out;
}

}  // namespace blit
