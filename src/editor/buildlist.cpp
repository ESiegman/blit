// An entry added to a list of a file of .blit's (build.hpp): run.json's
// configurations, tasks.json's tasks. The text is changed in that one place,
// so what someone wrote there, and how, stays. Pure: text in, text out.
#include "build.hpp"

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

}  // namespace blit
