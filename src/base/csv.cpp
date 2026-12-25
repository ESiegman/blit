#include "csv.hpp"

namespace blit {

std::vector<std::string> csv_fields(std::string_view line) {
    std::vector<std::string> out;
    std::string f;
    bool q = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (q) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') f += '"', ++i;
            else if (c == '"') q = false;
            else f += c;
        } else if (c == '"') {
            q = true;
        } else if (c == ',') {
            out.push_back(std::move(f));
            f.clear();
        } else if (c != '\r') {
            f += c;
        }
    }
    out.push_back(std::move(f));
    return out;
}

std::string csv_field(std::string_view s) {
    if (s.find_first_of(",\"\r\n") == std::string_view::npos) return std::string(s);
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + '"';
}

}  // namespace blit
