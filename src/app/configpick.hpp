#pragma once
// The one way to choose, edit and change a project's named configurations
// (namedconfigs.hpp), for each file of them: the simulations', the
// co-simulations', the board logic's. The chooser shows them with the one in
// use marked, then a new one and the file itself; what is chosen is the
// user's own and leaves the file as it is. A feature says what its file is
// called and what a row of it says, and is told once one is chosen.
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "namedconfigs.hpp"

namespace blit {

class BufferAccess;
class Status;

// What a feature says of its file.
struct ConfigWords {
    std::string prompt;   // over the chooser: "Co-simulation"
    std::string none;     // where the project has none: how one is made
    std::string make;     // the button and the row that make one: "Set up"
    std::function<void()> fresh, edit;  // a new one made; the file opened
};

// The chooser without a type: each configuration's name and what it is.
struct ConfigRow {
    std::string name, what;  // (two spaces in `what`: what follows is under the other rows')
};
struct ConfigList {
    std::string root, file;  // (file: from the root, as NamedFile has it)
    std::vector<ConfigRow> rows;
    std::string active, by_default, chosen;
    bool gone = false;
};
// `then`: told the name of the one in use from now on.
void config_choose(Status& status, const ConfigWords& words, ConfigList list, std::function<void(const std::string&)> then);
// Says why there is none to use (with the button that makes one, where there is no file or nothing in it).
void config_missing(Status& status, const ConfigWords& words, const NamedFile& file, FileIs state, const std::string& why);
// The file opened; where there is none, made first of `first` ("": none is made, and it is said how one is).
void config_open(Status& status, BufferAccess& docs, const ConfigWords& words, const NamedFile& file, const std::string& root, const std::function<std::string()>& first);

// The project's configurations, where there are any to use; says why not otherwise.
template <class All>
bool config_load(Status& status, const ConfigWords& words, const NamedKind<All>& kind, const std::string& root, NamedConfigs<All>* out) {
    *out = named_load(kind, root);
    if (out->state == FileIs::kRead && !out->all.configs.empty()) return true;
    config_missing(status, words, kind.file, out->state, out->why);
    return false;
}

template <class All, class What>
void config_choose(Status& status, const ConfigWords& words, const NamedKind<All>& kind, const std::string& root, What&& what, std::function<void(const std::string&)> then) {
    NamedConfigs<All> c;
    if (!config_load(status, words, kind, root, &c)) return;
    ConfigList list{root, std::string(kind.file.path), {}, c.all.active, c.by_default, c.chosen, c.gone};
    for (const auto& one : c.all.configs) list.rows.push_back({one.name, what(one)});
    config_choose(status, words, std::move(list), std::move(then));
}

// Said of a change that could not be made (false), or not all of it kept.
bool config_changed(Status& status, bool done, const std::string& why);
template <class All, class F>
bool config_change(Status& status, const NamedKind<All>& kind, const std::string& root, F&& change) {
    std::string why;
    const bool done = named_edit(kind, root, std::forward<F>(change), &why);
    return config_changed(status, done, why);
}

}  // namespace blit
