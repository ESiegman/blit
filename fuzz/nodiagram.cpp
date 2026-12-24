// What the Markdown reader (src/editor/markdown.cpp) asks about diagrams,
// for its fuzzers: which languages of code blocks draw one (three stand in
// for all), and what a mistake in one says. The diagrams themselves need
// fonts, and have tests of their own.
#include "diagramlang.hpp"

namespace blit {

const DiagramLanguage* diagram_fence(std::string_view word) {
    static const DiagramLanguage one{"one", "", "", [](std::string_view s) { DiagramSaid said; said.mermaid = s; return std::vector<DiagramSaid>{said}; }};
    return word == "mermaid" || word == "plantuml" || word == "d2" ? &one : nullptr;
}

std::string diagram_mistake(const std::string&, const std::vector<u32>&, const std::string& err) { return err; }

}  // namespace blit
