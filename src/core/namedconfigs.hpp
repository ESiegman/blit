#pragma once
// A project's named configurations: a JSON file in the project with a list
// of them ("configs": [ { "name": ... }, ... ]), one of which is in use.
// .blit/sim.json, .blit/cosim.json and .blit/hostlogic.json are read, chosen
// from and changed here, each file in one place; what one configuration says
// is its own reader's (svconfig.hpp, cosim.hpp, hostlogic.hpp).
//
// The one in use is the user's own choice, kept in the project's state
// (state.db's table chosen) and never in the file, which is the project's
// and often committed. Where the user has chosen none, or one that the file
// no longer has, it is the file's default: the one its "active" names, else
// its first.
//
// A change is written where it is in the file's text (jsonedit.hpp): its
// comments, its order, its spaces and the keys blit does not know stay. A
// file that cannot be read is never written over.
//
//   const NamedConfigs<SimConfigs> c = named_load(kSimConfigs, root);
//   if (c.state == FileIs::kRead) run(*sim_config_find(c.all));
//   named_edit(kSimConfigs, root, [&](SimConfigs& all) { all.active = named_put(all, mine); }, &why);
//
// Any thread, like what they call (fsio.hpp, statedb.hpp).
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "jsonedit.hpp"

namespace blit {

// One of the project's files: not there, there and not readable as what it is, or read.
enum class FileIs : u8 { kAbsent, kBroken, kRead };

// What a kind of such a file is called, and what in it.
struct NamedFile {
    std::string_view path;  // from the project's folder: ".blit/sim.json"
    std::string_view list = "configs";
    std::string_view chosen = "active";  // (the key that names its default)
};

// With how it is read and written: All has `configs`, each with a `name`, and `active`.
template <class All>
struct NamedKind {
    NamedFile file;
    bool (*read)(std::string_view json, All* out, std::string* why);
    std::string (*text)(const All& all);
};

template <class All>
struct NamedConfigs {
    FileIs state = FileIs::kAbsent;
    std::string why;         // (kAbsent, kBroken: in words, with the file's name)
    All all;                 // `active` is the one in use, always one of them ("" where there are none)
    std::string by_default;  // the file's own
    std::string chosen;      // the user's choice ("": none made)
    bool gone = false;       // (chosen, and the file no longer has it)
};

// ---- the user's choice ----

// The configuration chosen of that file ("": none).
std::string chosen_config(const std::string& root, std::string_view file);
// Chosen (name "": no longer, so the file's default). False, and why, when it
// could not be kept: it holds then until blit ends.
bool choose_config(const std::string& root, std::string_view file, const std::string& name, std::string* why);
// Counts the choices made here: another number, and what was loaded may be stale.
u64 chosen_changes();

// ---- without a type: what the templates below rest on ----

FileIs named_read(const NamedFile& file, const std::string& root, std::string* text, std::string* why);
bool named_write(const NamedFile& file, const std::string& root, std::string_view text, std::string* why);
// The one in use of `names`: the user's choice, else the default, which is
// made one of them (the first where the file names none there is).
std::string named_active(const std::vector<std::string>& names, std::string* by_default, const std::string& chosen, bool* gone);
// A file's text changed from what `was` says to what `now` does, both as the
// kind's own text() writes them: a configuration that is new put in last,
// one that is gone taken out, one that differs changed where it does. Its
// default is left alone. `again` reads the result back as text() writes it:
// a configuration that does not come out as meant (the file had a second
// name for a key) is written anew, whole. False, and why: text is as it was.
bool named_change(const NamedFile& file, std::string* text, const std::string& was, const std::string& now,
                  const std::function<bool(const std::string& text, std::string* out, std::string* why)>& again, std::string* why);

// ---- a file read, and changed ----

template <class All>
bool named_parse(const NamedKind<All>& kind, std::string_view text, All* out, std::string* why) {
    return kind.read(json::blanked(text), out, why);  // (comments and a last comma are allowed: people write these)
}

template <class All>
NamedConfigs<All> named_load(const NamedKind<All>& kind, const std::string& root) {
    NamedConfigs<All> out;
    std::string text, why;
    out.state = named_read(kind.file, root, &text, &out.why);
    if (out.state != FileIs::kRead) return out;
    if (!named_parse(kind, text, &out.all, &why)) {
        out.state = FileIs::kBroken, out.why = std::string(kind.file.path) + ": " + why, out.all = {};
        return out;
    }
    std::vector<std::string> names;
    for (const auto& c : out.all.configs) names.push_back(c.name);
    out.by_default = out.all.active;
    out.chosen = chosen_config(root, kind.file.path);
    out.all.active = named_active(names, &out.by_default, out.chosen, &out.gone);
    return out;
}

// The configurations changed by `change`, on the file as it is now. Another
// `active` is the user's choice: kept in the state, the file left alone (one
// made here has it as its default). False, and why: nothing is changed. True
// with *why set: done, and there is that to say (the choice could not be kept).
template <class All, class F>
bool named_edit(const NamedKind<All>& kind, const std::string& root, F&& change, std::string* why) {
    why->clear();
    const NamedConfigs<All> had = named_load(kind, root);
    if (had.state == FileIs::kBroken) return *why = had.why, false;
    All now = had.all;
    change(now);
    if (had.state == FileIs::kAbsent) {
        if (!named_write(kind.file, root, kind.text(now), why)) return false;
        (void)choose_config(root, kind.file.path, {}, why);  // (a choice of an older file's)
        return true;
    }
    const std::string active = now.active;
    now.active = had.all.active;
    if (const std::string was = kind.text(had.all), want = kind.text(now); was != want) {
        std::string text;
        if (named_read(kind.file, root, &text, why) != FileIs::kRead) return false;
        const auto again = [&](const std::string& made, std::string* out, std::string* bad) {
            All back;
            if (!named_parse(kind, made, &back, bad)) return false;
            back.active = now.active;
            return *out = kind.text(back), true;
        };
        if (!named_change(kind.file, &text, was, want, again, why) || !named_write(kind.file, root, text, why)) return false;
    }
    if (active != had.all.active) (void)choose_config(root, kind.file.path, active, why);
    return true;
}

// A configuration in place of the one of its name, or a new one; its name.
template <class All, class One>
std::string named_put(All& all, One one) {
    std::string name = one.name;
    for (auto& c : all.configs)
        if (c.name == name) return c = std::move(one), name;
    all.configs.push_back(std::move(one));
    return name;
}

// A name none of them has: that one, or with -2, -3 ... after it.
template <class All>
std::string named_free(const All& all, const std::string& name) {
    std::string out = name;
    for (int n = 2;; ++n) {
        bool taken = false;
        for (const auto& c : all.configs) taken = taken || c.name == out;
        if (!taken) return out;
        out = name + "-" + std::to_string(n);
    }
}

}  // namespace blit
