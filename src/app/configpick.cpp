#include "configpick.hpp"

#include <algorithm>

#include "bufferaccess.hpp"
#include "fsio.hpp"
#include "status.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

// Each row's cells under each other (a cell ends at two spaces).
void lined_up(std::vector<std::string>& rows) {
    std::vector<std::vector<std::string>> cells;
    std::vector<size_t> wide;
    for (const std::string& r : rows) {
        std::vector<std::string>& c = cells.emplace_back();
        for (size_t at = 0; at <= r.size();) {
            const size_t end = std::min(r.find("  ", at), r.size());
            c.push_back(r.substr(at, end - at));
            at = std::max(r.find_first_not_of(' ', end), end + 1);
            if (at == std::string::npos) break;
        }
        if (wide.size() < c.size()) wide.resize(c.size());
        for (size_t i = 0; i < c.size(); ++i) wide[i] = std::max(wide[i], utf8_count(c[i]));
    }
    for (size_t n = 0; n < rows.size(); ++n) {
        rows[n].clear();
        for (size_t i = 0; i < cells[n].size(); ++i) {
            rows[n] += cells[n][i];
            if (i + 1 < cells[n].size()) rows[n].append(wide[i] - utf8_count(cells[n][i]) + 2, ' ');
        }
    }
}

}  // namespace

void config_choose(Status& status, const ConfigWords& words, ConfigList list, std::function<void(const std::string&)> then) {
    std::vector<std::string> items, notes;
    for (const ConfigRow& r : list.rows) items.push_back(r.name + (r.what.empty() ? std::string() : "  \xC2\xB7 " + r.what));
    lined_up(items);
    for (size_t i = 0; i < items.size(); ++i) {
        const ConfigRow& r = list.rows[i];
        items[i].insert(0, r.name == list.active ? "\xE2\x97\x8F " : "  ");
        notes.push_back(r.name == list.active ? r.name == list.chosen ? "chosen" : "the file's default" : r.name == list.by_default ? "the file's default" : "");
    }
    // (Chosen here, the default is another way back: also where the one chosen has gone from the file.)
    const size_t configs = items.size();
    const bool back = !list.chosen.empty();
    if (back) {
        items.push_back("  Use the file's default, " + list.by_default);
        notes.push_back(list.gone ? list.chosen + " was chosen, and is no longer there" : "");
    }
    items.push_back("  " + words.make + "\xE2\x80\xA6");
    items.push_back("  Edit " + list.file);
    notes.resize(items.size());
    status.choose(words.prompt, std::move(items), [&status, list, back, configs, fresh = words.fresh, edit = words.edit, then = std::move(then)](int i) {
        if (i < 0) return;
        const size_t at = static_cast<size_t>(i);
        if (at < configs || (back && at == configs)) {
            std::string why;
            const std::string name = at < configs ? list.rows[at].name : std::string();
            const bool kept = choose_config(list.root, list.file, name, &why);
            const std::string& now = name.empty() ? list.by_default : name;
            then(now);
            if (!kept) status.notify(now + ": " + why, 1);
        } else if (at == configs + back) {
            fresh();
        } else {
            edit();
        }
    });
    status.find_notes(std::move(notes));
}

void config_missing(Status& status, const ConfigWords& words, const NamedFile& file, FileIs state, const std::string& why) {
    if (state == FileIs::kBroken) return status.notify_act(why, 1, "Edit", words.edit);
    const std::string none = state == FileIs::kAbsent ? words.none : std::string(file.path) + " has no configuration in it";
    status.notify_act(none, 1, words.make, words.fresh);
}

void config_open(Status& status, BufferAccess& docs, const ConfigWords& words, const NamedFile& file, const std::string& root, const std::function<std::string()>& first) {
    const std::string path = root + "/" + std::string(file.path);
    std::string why;
    if (fs_kind(path, &why) == 0 && why.empty()) {
        if (!first) return config_missing(status, words, file, FileIs::kAbsent, {});
        if (!named_write(file, root, first(), &why)) return status.notify(why, 1);
    }
    docs.open_file(path);
}

bool config_changed(Status& status, bool done, const std::string& why) {
    if (!why.empty()) status.notify(done ? "The configuration is " + why : why, 1);
    return done;
}

}  // namespace blit
