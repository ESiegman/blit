// An entry added to a list of a file of .blit's (build.hpp): run.json's
// configurations, tasks.json's tasks. The text is changed in that one place,
// so what someone wrote there, and how, stays. Pure: text in, text out.
#include "build.hpp"

#include "json.hpp"

namespace blit {

bool json_list_add(std::string* text, std::string_view list, const std::string& entry, std::string* why) {
    const std::string name = "\"" + std::string(list) + "\"";
    if (text->find_first_not_of(" \t\r\n") == std::string::npos) return *text = "{ " + name + ": [\n  " + entry + "\n] }\n", true;
    // (A list alone, as Zed writes its tasks.)
    const size_t key = text->find(name), first = text->find_first_not_of(" \t\r\n");
    const size_t open = key != std::string::npos ? text->find('[', key) : (*text)[first] == '[' ? first : std::string::npos;
    if (open == std::string::npos) return *why = "it has no " + name + " list", false;
    int depth = 0;
    bool str = false, any = false;
    for (size_t i = open; i < text->size(); ++i) {
        const char c = (*text)[i];
        if (str) {
            if (c == '\\') ++i;
            else if (c == '"') str = false;
            continue;
        }
        if (c == '"') str = true;
        if (c == '[' || c == '{') ++depth;
        else if ((c == ']' || c == '}') && --depth == 0) return text->insert(i, std::string(any ? "," : "") + "\n  " + entry + "\n"), true;
        if (i > open && c != ' ' && c != '\n' && c != '\t' && c != '\r') any = true;
    }
    return *why = "its " + name + " list does not end", false;
}

int json_list_add_new(std::string* text, std::string_view list, std::string_view key, const std::vector<std::pair<std::string, std::string>>& entries, std::string* why) {
    json::Doc d;
    const std::string was = *text;  // (what d reads)
    const bool read = d.parse(was);
    if (!read && was.find_first_not_of(" \t\r\n") != std::string::npos) return *why = "it is not JSON: " + d.error_where(), -1;
    const json::Value all = read && d.root().is_array() ? d.root() : d.root()[list];
    int added = 0;
    for (const auto& [name, entry] : entries) {
        bool there = false;
        for (const json::Value x : all) there = there || x[key].str() == name;
        if (there) continue;
        if (!json_list_add(text, list, entry, why)) return -1;
        ++added;
    }
    return added;
}

}  // namespace blit
