#pragma once
// Diagrams written in other languages than Mermaid's (PlantUML, D2, C4's
// macros), said again as Mermaid sources, which blit lays out and draws
// itself (diagram.hpp): in a Markdown fence of that language, and in a
// diagram tab beside a file of it. No Java, no d2, no Graphviz: nothing is
// run. What a language has and blit does not draw is named at its line,
// with the rest drawn; a mistake, or a kind of diagram not drawn at all,
// is said with its line in the diagram's place.
//
// Each language is a row of the table in diagramlang.cpp: its name, the
// fences and files it is in, and the function that reads it. Adding one is
// a reader and a row.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A node of the Mermaid source: what it is, and the line it is first said on.
struct DiagramSaidNode {
    std::string id;     // (as the layout's geometry names it: DiagramGeometry)
    std::string about;  // its name, and what kind of thing it is
    u32 line = 0;
};

// One diagram of a source, as Mermaid.
struct DiagramSaid {
    std::string name;     // what it is called, if it says (a page of several is told apart by it)
    std::string mermaid;  // empty: not drawn, `why` said in its place
    std::string why;      // ("line 3: ...")
    std::vector<std::string> left_out;  // what is not drawn, each with its lines ("line 4: skinparam is not drawn")
    std::vector<u32> lines;             // the source's line each of its statements is from (the Kth: the K+1th)
    std::vector<DiagramSaidNode> nodes;
};

struct DiagramLanguage {
    const char* name;
    const char* fences;  // the words a Markdown fence names it by, apart by spaces
    const char* files;   // its files' endings, apart by spaces
    std::vector<DiagramSaid> (*read)(std::string_view source);  // (one at least)
};

// The language of a Markdown fence (its info string's first word), or of a
// file by its name; null: none that is drawn. (Mermaid and WaveDrom are in
// the table too: read as they are, but for Mermaid's C4 diagrams.)
const DiagramLanguage* diagram_fence(std::string_view word);
const DiagramLanguage* diagram_file_language(std::string_view path);
// A file whose preview is a diagram tab following it (Graphviz's .dot and
// .gv, a Vivado block design's .bd, and the diagram languages': .mmd,
// .puml, .d2..., a memory map's .memmap and .ld), not the Markdown preview.
inline bool diagram_file(std::string_view path) { return path.ends_with(".dot") || path.ends_with(".gv") || path.ends_with(".bd") || diagram_file_language(path); }
// A memory map (.memmap, or a linker script's .ld and .lds), and which of
// them are scripts, read into one.
inline bool memmap_file(std::string_view path) { return diagram_file_language(path) && diagram_file_language(path) == diagram_fence("memmap"); }
inline bool memmap_script(std::string_view path) { return memmap_file(path) && path.back() != 'p' && path.back() != 'P'; }
// Whether a Markdown text has a fence of one of them in it.
bool diagram_fences_in(std::string_view markdown);

// A mistake the layout found in the Mermaid source ("line 7: ..."), its
// line the one in the source it was read from (`lines`: DiagramSaid's;
// empty, as it is).
std::string diagram_mistake(const std::string& mermaid, const std::vector<u32>& lines, const std::string& err);

// The languages' readers (plantuml.cpp, d2.cpp, c4.cpp).
std::vector<DiagramSaid> plantuml_read(std::string_view source);
std::vector<DiagramSaid> d2_read(std::string_view source);
std::vector<DiagramSaid> c4_read(std::string_view source);
bool c4_mermaid(std::string_view source);  // a Mermaid source of a C4 diagram (C4Context, C4Container, ...)

}  // namespace blit
