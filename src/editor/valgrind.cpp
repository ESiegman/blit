#include "valgrind.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <utility>

#include "shell.hpp"
#include "xmltree.hpp"

namespace blit {

std::string valgrind_command(const ValgrindTool& tool, const std::string& xml, const std::string& program, const std::string& args) {
    const std::string flags = tool.flags;
    return "if ! command -v valgrind >/dev/null 2>&1; then echo 'Valgrind is not installed (it runs on Linux; apt install valgrind, dnf install valgrind)' >&2; exit 127; fi; "
           "(umask 077; : >" + sh_word(xml) + "); valgrind --tool=" + tool.name + (flags.empty() ? "" : " " + flags) + " --xml=yes --xml-file=" + sh_word(xml) +
           " --child-silent-after-fork=yes -- " + sh_word(program) + (args.empty() ? std::string() : " " + args);
}

namespace {

// What DRD puts a stack in an element of its own for, by its name.
std::string about_of(const XmlNode& n) {
    const std::string what = n.get("what");
    if (n.name == "first_observed_at") return "The " + (what.empty() ? std::string("object") : what) + " was first seen at";
    if (n.name == "allocation_context") return "The memory was allocated at";
    if (n.name == "acquired_at") return "The lock was taken at";
    if (n.name == "confl_wait_call") return what.empty() ? "The other thread's wait" : what;
    if (n.name == "other_segment_start") return "The other thread's access is after";
    if (n.name == "other_segment_end") return "and before";
    return {};
}

}  // namespace

std::vector<BuildProblem> valgrind_problems(std::string_view xml, const std::string& root) {
    std::vector<BuildProblem> out;
    struct Frame {
        std::string path, fn;
        u32 line = 0;
    };
    struct Stack {
        std::string head;  // (what it is the stack of; empty for the error's own)
        std::vector<Frame> frames;
    };
    const auto frames_of = [](const XmlNode& stack) {
        std::vector<Frame> frames;
        for (const auto& fr : stack.kids) {
            if (fr->name != "frame") continue;
            Frame x;
            x.fn = fr->get("fn");
            const std::string dir = fr->get("dir"), file = fr->get("file");
            if (!file.empty()) x.path = dir.empty() || file.starts_with('/') ? file : dir + "/" + file;
            x.line = static_cast<u32>(std::atoi(fr->get("line").c_str()));
            frames.push_back(std::move(x));
        }
        return frames;
    };
    // What an error says: its <what>, or an <xwhat>'s <text>.
    const auto said = [](const XmlNode& n) { return n.name.starts_with('x') ? n.get("text") : n.text; };
    const std::unique_ptr<XmlNode> doc = xml_parse(xml);
    std::vector<const XmlNode*> errors;
    for (const auto& run : doc->kids)
        for (const auto& e : run->kids)
            if (e->name == "error") errors.push_back(e.get());
    for (const XmlNode* e : errors) {
        std::string what;
        // Its stacks: where it happened, then those of what it is about (where
        // the memory was freed and where it came from, a race's other access),
        // each after the text that says what it is.
        std::vector<Stack> stacks, inner;
        std::string head;
        for (const auto& k : e->kids) {
            if (k->name == "what" || k->name == "xwhat") {
                if (what.empty()) what = said(*k);
            } else if (k->name == "stack") {
                stacks.push_back({std::exchange(head, {}), frames_of(*k)});
            } else if (k->name == "auxwhat" || k->name == "xauxwhat") {
                if (!head.empty()) stacks.push_back({std::exchange(head, {}), {}});  // (one that no stack follows)
                head = said(*k);
            } else if (const std::string about = about_of(*k); !about.empty()) {
                for (const auto& in : k->kids)
                    if (in->name == "stack") inner.push_back({about, frames_of(*in)});
            }
        }
        if (!head.empty()) stacks.push_back({std::move(head), {}});
        for (Stack& s : inner) stacks.push_back(std::move(s));  // (one may come before the error's own)
        // (Its place: the first stack's, and a later one's only where the
        // first has no file at all.)
        const Frame* place = nullptr;
        for (size_t i = 0; i < stacks.size() && !place; ++i) {
            for (const Frame& f : stacks[i].frames)
                if (!place && !root.empty() && f.path.starts_with(root + "/")) place = &f;
            for (const Frame& f : stacks[i].frames)
                if (!place && !f.path.empty()) place = &f;
        }
        if (!place) continue;  // (no frame with a file: nowhere to put it)
        BuildProblem b;
        b.path = place->path;
        b.line = std::max(1u, place->line);
        b.severity = 1;
        b.message = what + (place->fn.empty() ? std::string() : " (in " + place->fn + ")");
        b.code = e->get("kind");
        for (const Stack& k : stacks) {
            if (!k.head.empty()) b.notes.push_back({{}, 0, 0, k.head});
            for (const Frame& f : k.frames)
                if (!f.path.empty()) b.notes.push_back({f.path, std::max(1u, f.line), 0, (f.fn.empty() ? std::string("?") : f.fn)});
        }
        out.push_back(std::move(b));
    }
    return out;
}

}  // namespace blit
