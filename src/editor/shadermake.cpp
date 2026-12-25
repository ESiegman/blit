// A shader's compilers run (shadermake.hpp).
#include "shadermake.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "fsio.hpp"
#include "paths.hpp"
#include "process.hpp"
#include "pty.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kCompileMs = 60'000;

std::string program_of(const ShaderTool& t) {
    for (const char* p : t.programs)
        if (std::string full = program_on_path(p); !full.empty()) return full;
    return {};
}

bool write_file(const std::string& path, const std::string& text) {
    FILE* const f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    return std::fclose(f) == 0 && ok;
}

void replace_all(std::string& s, const std::string& from, const std::string& to) {
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
}

}  // namespace

ShaderMade shader_make(const std::string& path, const std::string& entry, ShaderLang want, const std::string& folder, std::stop_token stop) {
    ShaderMade m;
    m.metal = want == ShaderLang::kMetal;
    m.sources = {path};
    const auto read = [](const std::string& p, std::string* out) { return fs_kind(p) == 1 && fs_read(p, out); };
    const ShaderLang lang = shader_lang(path);
    std::string text, joined;
    if (!read(path, &text)) return m.why = "the file could not be read", m;
    m.sources = shader_sources(lang, path, text, read, &joined);
    m.text = joined;
    for (size_t i = 1; i < m.sources.size(); ++i)  // (Slang's modules: not joined)
        if (std::string more; lang == ShaderLang::kSlang && read(m.sources[i], &more)) m.text += "\n" + more;
    m.entries = shader_entries(lang, lang == ShaderLang::kMetal || lang == ShaderLang::kGlsl ? joined : text, path, &m.why);
    if (m.entries.empty()) return m;
    m.why.clear();
    m.entry = m.entries[0];
    for (const ShaderEntry& e : m.entries)
        if (e.name == entry) m.entry = e;
    m.toy = shader_toy(lang, joined);

    const ShaderTool* missing = nullptr;
    bool ready = false;
    const std::vector<const ShaderTool*> way = shader_way(lang, want, [](const ShaderTool& t) { return !program_of(t).empty(); }, &missing, &ready);
    if (way.empty() && !ready) {
        if (missing) m.missing = missing->install, m.why = std::string(shader_lang_name(lang)) + " needs " + missing->name + " (" + missing->programs[0] + "), which is not on the PATH";
        else m.why = std::string(shader_lang_name(lang)) + " shaders run only on a Mac: there is no compiler from Metal's language to Vulkan's SPIR-V";
        return m;
    }
    const std::string stem = folder + "/shader";
    if (ready) {
        // (Metal's own language: compiled by the system as it is loaded.)
        m.code = stem + ".metal", m.start = m.entry.name, m.by = "Metal";
        m.ok = write_file(m.code, "#line 1 \"" + path + "\"\n" + shader_whole(lang, joined, m.entry));
        if (!m.ok) m.why = "its text could not be written to " + folder;
        return m;
    }
    ShaderJob job{.from = lang, .in = path, .out = {}, .dir = std::string(path_dir(path)), .entry = m.entry};
    std::string given;
    if (lang == ShaderLang::kGlsl) {
        given = job.in = folder + "/" + std::string(path_base(path));
        if (!write_file(given, shader_whole(lang, text, m.entry))) return m.why = "its text could not be written to " + folder, m;
    }
    for (const ShaderTool* const t : way) {
        job.out = stem + (t->makes == ShaderLang::kSpirv ? ".spv" : ".metal");
        std::vector<std::string> argv = t->args(job);
        argv.insert(argv.begin(), program_of(*t));
        std::string out;
        ProcessSpec spec;
        spec.argv = std::move(argv), spec.cwd = job.dir, spec.err = Stdio::kOut, spec.group = true;
        const int status = process_run(std::move(spec), &out, kCompileMs, stop);
        if (!given.empty()) replace_all(out, given, path);
        m.said += out;
        m.by += (m.by.empty() ? "" : ", ") + std::string(t->name);
        if (status != 0) {
            m.why = status == kProcessKilled ? std::string(t->name) + " was still compiling it after a minute" : status == kProcessFailed ? std::string(t->name) + " could not be started" : "it does not compile";
            return m;
        }
        job.in = job.out, job.from = t->makes;
    }
    m.code = job.out;
    if (m.metal) {
        // (The function is named as each compiler likes, and has no vertex shader yet.)
        std::string msl, why;
        if (!fs_read(m.code, &msl)) return m.why = "what " + m.by + " made could not be read", m;
        for (const ShaderEntry& e : shader_entries(ShaderLang::kMetal, msl, m.code, &why))
            if (e.compute == m.entry.compute && m.start.empty()) m.start = e.name, msl = shader_whole(ShaderLang::kMetal, msl, e);
        if (m.start.empty()) return m.why = "what " + m.by + " made has no such function", m;
        if (!write_file(m.code, msl)) return m.why = "its text could not be written to " + folder, m;
    }
    m.ok = true;
    return m;
}

}  // namespace blit
