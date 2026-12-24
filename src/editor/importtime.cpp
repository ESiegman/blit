#include "importtime.hpp"

#include <cstdlib>
#include <map>
#include <vector>

#include "profile.hpp"

namespace blit {

namespace {

constexpr std::string_view kLead = "import time:";
constexpr std::string_view kStart = "Python's own start";

struct Row {
    size_t depth = 0;
    u64 self_us = 0;
    std::string_view name;
};

// "import time:       110 |        220 |   os": its own microseconds, those
// with what it imported, its name, two spaces in for each importer.
bool row_of(std::string_view line, Row* out) {
    if (!line.starts_with(kLead)) return false;
    line.remove_prefix(kLead.size());
    const size_t a = line.find('|'), b = a == std::string_view::npos ? a : line.find('|', a + 1);
    if (b == std::string_view::npos) return false;
    const std::string own(line.substr(0, a));
    char* end = nullptr;
    out->self_us = std::strtoull(own.c_str(), &end, 10);
    while (*end == ' ') ++end;
    if (*end || own.find_first_of("0123456789") == std::string::npos) return false;  // (the heading; a module "cached", which took no time)
    std::string_view name = line.substr(b + 1);
    const size_t in = name.find_first_not_of(' ');
    if (in == std::string_view::npos) return false;
    out->depth = in ? (in - 1) / 2 : 0;
    name.remove_prefix(in);
    while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.remove_suffix(1);
    out->name = name;
    return !name.empty();
}

}  // namespace

const char* importtime_script() {
    return R"PY(import sys
target, sys.path[:0] = sys.argv[1], sys.argv[2:]
sys.argv[1:] = []
error = ""
try:
    if target.endswith(".py"):
        with open(target, "rb") as f:
            code = f.read()
        exec(compile(code, target, "exec"), {"__name__": "__blit_import__", "__file__": target})
    else:
        __import__(target)
except BaseException as e:
    error = type(e).__name__ + ": " + str(e)
sys.stdout.write("\n")
for name, m in list(sys.modules.items()):
    file = getattr(m, "__file__", None)
    if isinstance(file, str):
        sys.stdout.write("blit-module\t%s\t%s\n" % (name, file))
if error:
    sys.stdout.write("blit-error\t" + error.replace("\n", " ") + "\n")
sys.stdout.flush()
)PY";
}

bool is_importtime(std::string_view text) {
    // (Its first line, but for what the program or a .pth file printed before it.)
    const size_t at = text.substr(0, 4096).find(kLead);
    return at != std::string_view::npos && (at == 0 || text[at - 1] == '\n') && text.substr(at, 80).find('|') != std::string_view::npos;
}

bool parse_importtime(std::string_view text, Profile* out, std::string* failed, std::string* why) {
    std::vector<Row> rows;
    std::map<std::string_view, std::string_view> files;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (Row r; row_of(line, &r)) {
            rows.push_back(r);
        } else if (line.starts_with("blit-")) {
            const size_t a = line.find('\t'), b = a == std::string_view::npos ? a : line.find('\t', a + 1);
            if (line.starts_with("blit-module\t") && b != std::string_view::npos) files.emplace(line.substr(a + 1, b - a - 1), line.substr(b + 1));
            else if (line.starts_with("blit-error\t") && failed) *failed = std::string(line.substr(a + 1));
        }
    }
    if (rows.empty()) return *why = "no line of python -X importtime's in it", false;
    // Python's own: the modules of its start, which "site" ends.
    size_t started = 0;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].depth == 0 && rows[i].name == "site") {
            started = i + 1;
            break;
        }
    // A module's line comes after those of what it imported: read from the
    // end, each is under the last one seen that is less far in.
    std::vector<const Row*> path;
    std::vector<Profile::Frame> frames;
    for (size_t i = rows.size(); i-- > 0;) {
        const Row& r = rows[i];
        while (!path.empty() && path.back()->depth >= r.depth) path.pop_back();
        path.push_back(&r);
        if (!r.self_us) continue;
        frames.clear();
        for (size_t k = path.size(); k-- > 0;) {
            Profile::Frame f;
            f.name = path[k]->name;
            if (const auto it = files.find(f.name); it != files.end()) f.file = it->second, f.line = 1;
            frames.push_back(f);
        }
        if (i < started) {
            Profile::Frame f;
            f.name = kStart;
            frames.push_back(f);
        }
        out->add(frames, r.self_us * 1000);
    }
    out->unit = "ns";
    out->kind = "imports";
    out->backend = "python -X importtime";
    out->seconds = static_cast<double>(out->weight) / 1e9;
    out->note = "each module under the first that imported it";
    return true;
}

}  // namespace blit
