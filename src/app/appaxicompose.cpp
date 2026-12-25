// A system of blocks made into HDL (axicompose.hpp). What is wrong with the
// system is in the Problems tab, each at its line, and then nothing is
// written; what is written is one change ("Undo the last change to files"
// takes it back), over a file blit did not write only when told to.
#include "appaxicompose.hpp"

#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "axicompose.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "sysblocks.hpp"
#include "tbgen.hpp"

namespace blit {

namespace {

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

std::string from(const std::string& path, const std::string& dir) {
    const std::string r = std::filesystem::path(path).lexically_relative(dir).generic_string();
    return r.empty() ? path : r;
}

// The step that makes a file's text this one (none: it is so already).
void write_step(const std::string& path, const std::string& text, FileTx* tx) {
    std::string was;
    if (fs_kind(path) != 1) return tx->steps.push_back({FileStep::kMake, path, {}, {}, text}), void();
    if (fs_read(path, &was, 16u << 20) && was == text) return;
    tx->steps.push_back({FileStep::kText, path, {}, was, text});
}

std::string count_of(size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

}  // namespace

// The .blocks file in front, or that whose canvas is.
Doc* AxiComposeFeature::text_here() {
    Doc* d = docs_.front_doc();
    std::string node;
    if (d && d->diagram) d = docs_.find_doc(panels_.diagram_follows(&node));
    return d && sys_file(d->ed.path) ? d : nullptr;
}

bool AxiComposeFeature::key(const SDL_KeyboardEvent& k) {
    const Doc* const front = docs_.front_doc();
    if (!front || !front->diagram || k.key != SDLK_G || !(k.mod & SDL_KMOD_SHIFT) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) || !text_here()) return false;
    generate();
    panels_.key_taken();
    return true;
}

void AxiComposeFeature::generate() {
    const Doc* const d = text_here();
    if (!d) return status_.notify("Open a system of blocks (.blocks) first, or draw one: Open the block canvas", 1);
    if (is_remote(d->ed.path)) return status_.notify("A system is made on the machine its project is on: this one is on another", 1);
    if (hdl_tools_.hdl_wait_far([this] { generate(); })) return;
    write(*d);
}

void AxiComposeFeature::write(const Doc& d) {
    const std::string path = full_path(d.ed.path), name = leaf(path), dir = compose_folder(path);
    const std::shared_ptr<const HdlIndex> index = hdl_tools_.hdl_index_now();
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    ComposeAsk ask;
    ask.text = text, ask.file = name, ask.index = index.get(), ask.made_in = dir;
    ask.read = [&](const std::string& file) -> std::optional<std::string> {
        std::string got;
        if (!fs_read(file.starts_with('/') ? file : parent_of(path) + "/" + file, &got, 16u << 20)) return std::nullopt;
        return got;
    };
    const Composed c = axi_compose(ask);
    std::vector<BuildProblem> found;
    for (const auto& [list, severity] : {std::pair{&c.mistakes, 1}, std::pair{&c.notes, 2}})
        for (const ComposeNote& n : *list) {
            BuildProblem b;
            b.path = path, b.line = n.line, b.severity = severity, b.message = n.text;
            found.push_back(std::move(b));
        }
    panels_.own_problems("System: " + name, "system of blocks", std::move(found));
    if (!c.mistakes.empty())
        return status_.notify("Not generated: line " + std::to_string(c.mistakes[0].line) + ": " + c.mistakes[0].text + (c.mistakes.size() > 1 ? " (and " + std::to_string(c.mistakes.size() - 1) + " more, in Problems)" : ""), 2);

    // The sources its modules need, of the project's.
    const std::shared_ptr<const FileList> list = hdl_tools_.hdl_project_list();
    const bool listed = list && !list->files.empty();
    std::vector<std::string> files;
    if (listed) files = list->files;
    else
        for (const auto& [n, m] : index->modules)
            if (std::ranges::find(files, m.at.file) == files.end()) files.push_back(m.at.file);
    std::vector<TbSource> sources;
    for (const std::string& f : files) {
        TbSource s;
        s.path = f;
        if (!f.starts_with(dir + "/") && hdl_tools_.hdl_text(f, &s.text)) sources.push_back(std::move(s));
    }
    std::vector<std::string> needed, incdirs;
    for (const std::string& m : c.modules)
        for (const std::string& f : tb_sources(sources, listed, m))
            if (const std::string own = from(f, dir); std::ranges::find(needed, own) == needed.end()) needed.push_back(own);
    if (listed)
        for (const std::string& i : list->incdirs) incdirs.push_back(from(i, dir));
    std::vector<ComposeFile> all = c.files;
    all.push_back({c.name + ".f", compose_list(c, name, incdirs, listed ? list->defines : std::vector<std::string>(), needed)});

    FileTx tx{"the system's HDL", 0, {}};
    if (fs_kind(dir) == 0) tx.steps.push_back({FileStep::kMakeDir, dir, {}, {}, {}});
    for (const ComposeFile& f : all) {
        const std::string to = dir + "/" + f.name;
        for (const Doc* o : docs_.open_docs())
            if (o->ed.path == to && o->ed.modified()) return status_.notify("Not generated: " + f.name + " has changes not saved", 1);
        std::string was;
        if (fs_kind(to) == 1 && !(fs_read(to, &was, 16u << 20) && compose_wrote(was)) && was != f.text &&
            !status_.confirm(f.name + " was not written from a system of blocks.", "Write over it", "Cancel", false))
            return;
        write_step(to, f.text, &tx);
    }
    const std::string where = leaf(dir) + "/";
    if (tx.empty()) return status_.notify(where + " is as the system says already");
    std::vector<std::string> failed;
    if (!session_.files_do(tx, &failed)) return status_.notify("Not generated: " + session_.files_said(failed), 2);
    session_.files_undo_keep(FilesUndo{std::move(tx), {}, {}});
    panels_.panel_refresh();
    std::string said = "Wrote " + where + ": " + count_of(c.modules.size(), "module");
    if (c.slaves) said += ", " + count_of(c.masters, "master") + " and " + count_of(c.slaves, "slave");
    said += ". Its file list is " + c.name + ".f";
    if (!c.notes.empty()) said += ". Line " + std::to_string(c.notes[0].line) + ": " + c.notes[0].text;
    status_.notify(said, c.notes.empty() ? 0 : 1);
}

}  // namespace blit
