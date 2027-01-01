// Generated data (appdatagen.hpp). What a recipe means and the text it makes
// is datagen.hpp's; here: which file it goes in (the one in front where its
// language takes the form, else a new tab), the questions, and the changes
// made as one undo step.
#include "appdatagen.hpp"

#include <optional>
#include <random>

#include "datagen.hpp"
#include "doc.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A seed for a recipe that gives none; it is written into it.
u64 fresh_seed() {
    std::random_device device;
    return static_cast<u64>(device()) << 16 | (device() & 0xffff);
}

bool memory_file(const std::string& path) {
    const std::string name = str_lower(path_base(path));
    return name.ends_with(".mem") || name.ends_with(".hex") || name.ends_with(".vmem");
}

// The data the cursor is in.
std::optional<GenBlock> block_at(const std::string& text, GenAs slashes, u64 cursor) {
    for (GenBlock& b : gen_blocks(text, slashes))
        if (cursor >= b.at && cursor <= b.to) return std::move(b);
    return {};
}

std::string all_text(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }

}  // namespace

Doc* DatagenFeature::writable() {
    Doc* d = docs_.front_doc();
    return d && d->has_own_text() && !d->read_only ? d : nullptr;
}

GenAs DatagenFeature::form(const Doc& d) {
    const std::string lang = docs_.doc_language(d);
    if (lang == "c" || lang == "cpp" || lang == "cuda" || lang == "hip" || lang == "objc" || lang == "opencl") return GenAs::kC;
    if (lang == "verilog" || lang == "vhdl" || memory_file(d.ed.path)) return GenAs::kMem;
    return GenAs::kPlain;
}

void DatagenFeature::open(const std::string& recipe) {
    if (!recipe.empty()) {
        if (const std::string why = make(recipe); !why.empty()) ask(recipe), status_.find_ask_footer(why, true);
        return;
    }
    if (const Doc* d = writable())
        if (const std::optional<GenBlock> b = block_at(all_text(*d), form(*d), d->ed.cursor())) return ask(b->recipe);
    const std::vector<GenPreset> presets = gen_presets(fresh_seed());
    std::vector<std::string> rows, notes;
    for (const GenPreset& p : presets) {
        rows.push_back(p.title);
        notes.push_back(p.recipe.substr(0, p.recipe.find(" n=")));
    }
    status_.choose("Generate", std::move(rows), [this, presets](int i) {
        if (i >= 0 && static_cast<size_t>(i) < presets.size()) ask(presets[static_cast<size_t>(i)].recipe);
    });
    status_.find_notes(std::move(notes));
    status_.choose_typed([this](const std::string& typed) { return make(typed); });
}

void DatagenFeature::ask(const std::string& recipe) {
    status_.ask("Generate", recipe, [this](const std::string& typed) { return typed.empty() ? std::string() : make(typed); });
    status_.find_ask_footer("as=c, mem or plain; format=u8, i16, Q1.15, f32 ...; n values");
}

std::string DatagenFeature::make(const std::string& recipe) {
    Doc* d = writable();
    const GenAs file = d ? form(*d) : GenAs::kPlain;
    GenRecipe r;
    GenMade made;
    std::string why;
    if (!gen_parse(recipe, file, fresh_seed(), &r, &why) || !gen_make(r, &made, &why)) return why;

    const std::string lang = d ? docs_.doc_language(*d) : std::string();
    const bool loose = d && lang.empty() && !memory_file(d->ed.path);  // (a file of no language takes any form)
    const bool here = d && lang != "verilog" && lang != "vhdl" && (r.as == file || r.as == GenAs::kPlain || loose);
    if (!here) {
        if (!d || d->ed.buf.size() || !d->ed.path.empty()) d = docs_.new_tab();
        if (!d) return {};
        d->ed.insert(made.text);
        d->ed.move_to(0, false);
        docs_.vim_attach();
        if (r.as == GenAs::kMem) made.said += ". Save it as " + r.name + ".mem for " + (r.base == 2 ? "$readmemb" : "$readmemh");
    } else {
        const Editor& ed = d->ed;
        const std::string text = all_text(*d);
        std::string lines = made.text;
        TextChange change;
        if (const std::optional<GenBlock> b = block_at(text, file, ed.cursor())) {
            lines.pop_back();
            change = {b->at, b->to, gen_placed(lines, b->indent, ed.crlf())};
        } else {
            // On the cursor's line if it is blank, else above it.
            const u64 line = ed.buf.line_of(ed.cursor()), start = ed.buf.line_start(line), end = ed.line_end(line);
            const std::string was = text.substr(start, end - start);
            const size_t word = std::min(was.find_first_not_of(" \t"), was.size());
            const bool blank = word == was.size();
            if (blank && end < ed.buf.size()) lines.pop_back();  // (the line's own end is there)
            change = {start, blank ? end : start, gen_placed(lines, std::string_view(was).substr(0, word), ed.crlf())};
        }
        if (!docs_.front_changes({change}, {change.at})) return {};
    }
    status_.notify("Generated " + made.said, made.clipped ? 1 : 0);
    status_.redraw();
    return {};
}

void DatagenFeature::again() {
    const Doc* d = writable();
    if (!d) return status_.notify("This file cannot be changed");
    GenAgain all;
    std::string why;
    if (!gen_again(all_text(*d), form(*d), d->ed.crlf(), fresh_seed(), &all, &why)) return status_.notify("Nothing generated: " + why, 1);
    if (!all.blocks) return status_.notify("No generated data in this file (none has a comment with its recipe, \"blit: generate ...\")");
    u64 cursor = d->ed.cursor();
    i64 shift = 0;
    for (const TextChange& c : all.changes) {
        if (c.at > cursor) break;
        if (cursor <= c.to) {
            cursor = c.at;
            break;
        }
        shift += static_cast<i64>(c.with.size()) - static_cast<i64>(c.to - c.at);
    }
    if (!all.changes.empty() && !docs_.front_changes(all.changes, {static_cast<u64>(static_cast<i64>(cursor) + shift)})) return;
    std::string said = "Generated again: " + std::to_string(all.blocks) + (all.blocks == 1 ? " set of data, " : " sets of data, ");
    said += all.changes.empty() ? "the same as before" : std::to_string(all.changes.size()) + " changed";
    if (all.clipped) said += "; " + std::to_string(all.clipped) + (all.clipped == 1 ? " value did not fit" : " values did not fit");
    status_.notify(said, all.clipped ? 1 : 0);
}

}  // namespace blit
