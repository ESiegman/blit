#pragma once
// PlantUML's readers (diagramlang.hpp's plantuml_read): a file's diagrams
// are found, their preprocessor lines and what is said of a whole diagram
// (its title, skinparam, legend) taken out (plantuml.cpp), and each is read
// by its kind: sequence and state diagrams in plantumlsequence.cpp;
// mindmaps, work breakdowns and Gantt charts in plantumlplan.cpp; class, object and
// entity relationship diagrams, and use case, component and deployment
// ones, in plantumlgraph.cpp; activity diagrams in plantumlactivity.cpp.
#include <string>
#include <string_view>
#include <vector>

#include "diagramsay.hpp"

namespace blit {

// What is read of a diagram's lines before its kind is: its title and name,
// and what was left out.
struct PumlSource {
    std::vector<SayLine> lines;
    SaySource* out = nullptr;
    std::string dir;  // LR where it says "left to right direction"
};

// Creole's marks (**bold**, //italic//, <color:red>...) as a diagram's
// text has them: bold and italic kept, others taken off.
std::string puml_text(std::string_view s);
// "#red", "#LightBlue/White;line:blue": CSS for a node's fill and outline
// (empty: none in it).
std::string puml_colours(std::string_view s);

// A relation's arrow: where it is, its ends' marks, its line.
struct PumlArrow {
    size_t from = 0, to = 0;
    std::string left, right;  // the marks at its ends ("<|", "*", "")
    char body = '-';          // - . = ~
    int length = 1;           // how many
    char way = 0;             // u d l r, if it says
    std::string style;        // what is in its [...]: "#red,dashed"
};
// The first arrow in a statement, outside names in quotes and brackets.
bool puml_arrow(std::string_view s, PumlArrow* out);
// An arrow's [...] as CSS for a flowchart's edge, and its line ('.', '=', '~' or '-').
std::string puml_line_css(const std::string& style, char* line);
// A flowchart's head for an end's marks (null: not one blit draws).
const char* puml_head(std::string_view marks);
// Where a statement's label starts: its colon (npos: none).
size_t puml_colon(std::string_view s);
// A note's lines, to its "end note": the text; `k` moved to that line.
std::string puml_block(const std::vector<SayLine>& lines, size_t* k, std::string_view end);

// Each kind, false with its mistake and line.
bool puml_sequence(PumlSource& p, std::string* why, u32* at);
bool puml_state(PumlSource& p, std::string* why, u32* at);
bool puml_class(PumlSource& p, std::string* why, u32* at);
bool puml_parts(PumlSource& p, std::string* why, u32* at);     // use cases, components, deployments
bool puml_activity(PumlSource& p, std::string* why, u32* at);
bool puml_mindmap(PumlSource& p, std::string* why, u32* at);
bool puml_wbs(PumlSource& p, std::string* why, u32* at);
bool puml_gantt(PumlSource& p, std::string* why, u32* at);

}  // namespace blit
