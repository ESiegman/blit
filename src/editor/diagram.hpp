#pragma once
// Mermaid diagrams drawn as pictures, for the Markdown preview. A diagram
// is laid out here, in points, into a drawing (shapes and text, in the
// preview's colours and the editor's font), and the drawing is drawn into
// pixels by blit itself: shapes by its rasterizer (raster.hpp), text from
// the font's own outlines (FreeType reads them; they are filled like any
// shape). No browser, no JavaScript, no SVG library: the same pixels on
// every system.
//
// Each kind of diagram lays itself out in a file of its own (flowcharts
// and state diagrams: flowchart.cpp; class and entity relationship
// diagrams, in the same layers: classdiagram.cpp), with what is here: the
// drawing, the text measurer, shapes, arrowheads and curves, and the
// statements of a Mermaid source. diagram_make() picks the kind;
// diagram_paint() draws.
#include <map>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "font.hpp"
#include "luma.hpp"
#include "markdown.hpp"
#include "raster.hpp"

typedef struct FT_LibraryRec_* FT_Library;
typedef struct FT_FaceRec_* FT_Face;

namespace blit {

struct DiagramColour {
    float r = 0, g = 0, b = 0, a = 0;  // a = 0: none
    bool none() const { return a <= 0; }
};

// The colours a diagram is drawn in: the preview's palette (MdInk), and the
// background it is drawn over (the picture itself is clear around them).
struct DiagramPalette {
    float ink[kMdInkCount][3] = {};
    float bg[3] = {};
    DiagramColour of(u8 which, float alpha = 1) const;
    // The background, k of the way to an ink: a tone that is the same in a
    // dark theme and a light one.
    DiagramColour tone(u8 which, float k) const;
    bool dark() const { return is_dark(bg); }
};

// The ink that reads on a colour: near black or near white, whichever has
// more contrast with it (WCAG's ratio).
DiagramColour diagram_ink_on(DiagramColour fill);
// The same on a fill a style says: the text's own colour where it is clear.
DiagramColour diagram_ink_on(DiagramColour fill, const DiagramPalette& p);

// The tones boxes, lines and notes are drawn in, the same in every kind of diagram.
struct DiagramTones {
    DiagramColour bg, text, quiet;      // (quiet: the words that matter less)
    DiagramColour fill, head, stroke;   // a box, its name's band, its outline
    DiagramColour rule, edge, label_fill;  // a line in a box, one between boxes, what is behind its words
    DiagramColour cluster_fill, cluster_stroke, note_fill, note_stroke;
    DiagramTones() = default;
    explicit DiagramTones(const DiagramPalette& p);
};

// How much (0 to 1), as one hue from near the background to far from it.
DiagramColour diagram_heat(double k, bool dark);

// In a line of text, marks that start and end bold and italic (from a
// Markdown string's ** and *).
constexpr u32 kDiagramBold = 2, kDiagramItalic = 3;

// The font text is measured and drawn in: a face of its own (FreeType's
// faces are not to be used by two threads, and this one is used by the
// preview's), and for characters it lacks, the editor's fallbacks (each
// opened the first time it is needed), then those fontconfig names; a
// character none has is a box. Without a face (it could not be opened)
// text is measured as a monospace font would be, and drawn as boxes.
class DiagramFont {
public:
    DiagramFont() = default;
    DiagramFont(const DiagramFont&) = delete;
    DiagramFont& operator=(const DiagramFont&) = delete;
    ~DiagramFont();
    bool open(const std::string& path, int index, const std::vector<FontFile>& fallbacks = {});
    const std::string& path() const { return path_; }
    int index() const { return index_; }
    bool same(const std::string& path, int index, const std::vector<FontFile>& fallbacks) const { return path == path_ && index == index_ && fallbacks == fallback_files_; }
    bool ok() const { return face_ != nullptr; }
    // In points at `size` points (an em): how wide text is, and how far
    // above and below its baseline a line reaches.
    float width(std::string_view text, float size, bool bold = false) const;
    float ascent(float size) const { return ascent_ * size; }
    float descent(float size) const { return descent_ * size; }
    float line(float size) const { return (ascent_ + descent_) * size * 1.18f; }
    // The outlines of text whose baseline starts at (x, y).
    void outline(std::string_view text, float x, float y, float size, bool bold, RasterPath* out) const;

private:
    struct Glyph {
        float advance = 0;  // in ems
        RasterPath shape;   // in ems, y down
        bool done = false;
    };
    struct Fallback {
        FontFile file;
        FT_Face face = nullptr;
        float units = 1000;
        bool tried = false;
    };
    const Glyph& glyph(u32 cp) const;
    FT_Face face_for(u32 cp, unsigned* gi, float* units) const;
    FT_Library lib_ = nullptr;
    FT_Face face_ = nullptr;
    std::string path_;
    int index_ = -1;
    float ascent_ = 0.8f, descent_ = 0.2f, units_ = 1000;
    std::vector<FontFile> fallback_files_;
    mutable std::vector<Fallback> fallbacks_;
    mutable std::map<u32, Glyph> glyphs_;
};

// What is drawn: shapes (filled, outlined or both) and lines of text, in
// order, in points.
struct DiagramItem {
    enum Kind : u8 { kShape, kText };
    u8 kind = kShape;
    RasterPath path;
    DiagramColour fill, stroke;
    float width = 0;          // the outline's (points)
    std::vector<float> dash;  // on, off, ... (points)
    u8 cap = RasterStroke::kButt, join = RasterStroke::kRoundJoin;
    // Text: its line, its baseline's left end, its size.
    std::string text;
    float x = 0, y = 0, size = 0;
    bool bold = false;
    bool italic = false;  // (slanted: the font's own letters, leaning)
};

struct Drawing {
    float w = 0, h = 0;  // its size (points), from 0, 0
    std::vector<DiagramItem> items;
    void shape(RasterPath p, DiagramColour fill, DiagramColour stroke = {}, float width = 0, std::vector<float> dash = {}, u8 cap = RasterStroke::kButt);
    // A line of text, `align` 0: from x, 1: centred on it, 2: ending at it.
    void text(std::string_view s, float x, float baseline, float size, DiagramColour c, const DiagramFont& font, int align = 0, bool bold = false);
};

// Where things were put, for the tests: boxes by name, and each edge's
// ends and the points along it.
struct DiagramGeometry {
    struct Box {
        std::string kind, name;  // "node", "cluster", "label"
        float x = 0, y = 0, w = 0, h = 0;
    };
    struct Line {
        std::string from, to;
        std::vector<RasterPoint> pts;  // along the line as drawn, its first and last at its ends
    };
    std::vector<Box> boxes;
    std::vector<Line> lines;
    // A canvas's grid (sysblocksdraw.cpp): a cell's size (0: there is none),
    // where 0, 0 is, and the cells shown; and how far a tab moved the whole
    // (its heading over it, diagramtab.hpp).
    float cell = 0, at_x = 0, at_y = 0, off_x = 0, off_y = 0;
    int grid[4] = {0, 0, 0, 0};
    int edges = -1;  // how many edges the source has that are drawn (each should have a line)
    std::string dump() const;
};

// No day (a Gantt chart's todayMarker then marks nothing).
constexpr i64 kDiagramNoDay = INT64_MIN;

// The last graphs laid out, kept from one drawing of a tab's diagram to the
// next: one that differs only in its colours and its lines' widths (another
// node lit) is drawn again where its nodes and lines were put. On any thread.
class DiagramKept {
public:
    std::shared_ptr<const void> find(const std::string& key) const;
    void keep(std::string key, std::shared_ptr<const void> laid);
    u32 found() const;  // how often one was there (the tests)

private:
    static constexpr size_t kMost = 4;
    mutable std::mutex mu_;
    mutable u32 found_ = 0;
    std::vector<std::pair<std::string, std::shared_ptr<const void>>> laid_;  // the oldest first
};

// What a diagram is laid out for: the font and its size, the colours, the
// room it has across (points), and the date (a picture is the same however
// often it is drawn on one day: the clock is not read while laying out).
struct DiagramStyle {
    const DiagramFont* font = nullptr;
    float size = 13;      // the text's size, points
    float room = 600;     // how wide it may be (it is made smaller to fit, if it is wider)
    DiagramPalette palette;
    std::stop_token stop;  // (asked to stop: it gives up, "stopped")
    bool canvas = false;  // (a system of blocks: with its grid and room around it, to be edited)
    std::shared_ptr<DiagramKept> kept;  // (a tab's: see DiagramKept)
    i64 today = kDiagramNoDay;  // the local date, in days from 1 January 1970
    float unit() const { return size / 16; }  // (Mermaid's sizes are for 16 pixel text: in proportion)
};

// A source laid out as a drawing. kDiagramNone: not a kind drawn as a
// picture (why in `err`: not drawn yet); kDiagramError: a mistake in it
// (why in `err`).
enum DiagramMade : u8 { kDiagramNone, kDiagramDrawn, kDiagramError };
u8 diagram_make(std::string_view source, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo = nullptr);

// The drawing in pixels: `scale` pixels to a point, RGBA (colours
// multiplied by alpha), clear where nothing is drawn.
void diagram_paint(const Drawing& d, float scale, const DiagramFont& font, RasterImage* out);
// A picture painted clear around what is drawn, put over the palette's
// background (a picture tab would show a checkerboard through it).
void diagram_opaque(RasterImage& img, const DiagramPalette& pal);
// The drawing as a picture of its own size, over a palette's background (null: clear around it).
RasterImage diagram_raster(const Drawing& d, float scale, const DiagramFont& font, const DiagramPalette* over = nullptr);
// The scale a drawing is painted at: the display's density, or less so that no side is more than `side` pixels.
float diagram_scale(const Drawing& d, float density, float side = 4096);

// ---------------------------------------------------------------- for each kind

struct DiagramVec {
    float x = 0, y = 0;
};

// How deep subgraphs (composite states, namespaces) may be nested: each is
// laid out by recursion, on the preview's worker, whose stack is small
// (the system's 512 KB on a Mac). Deeper than any diagram a person draws,
// and a mistake, said with its line.
constexpr int kDiagramDeepest = 32;

// Mermaid's statements: its lines (and what ; separates, outside quotes),
// without comments, front matter (its title in `title`) or directives.
std::vector<std::string> diagram_statements(std::string_view src, bool split_semicolons, std::string* title = nullptr);
// The same of a line at a time, for a reader of its own: the statements ;
// separates, onto `out`. A ; that ends an entity (#59;, #quot;) is part of
// the text, and a state diagram's note of several lines is left as it is
// (`in_note`: inside one, kept from line to line).
void diagram_split(std::string_view line, bool* in_note, std::vector<std::string>* out);
std::string_view diagram_trim(std::string_view s);
// A label as it is shown: its quotes and Markdown's backticks off, <br>
// and \n new lines, a few entities and #codes; its lines.
std::vector<std::string> diagram_label(std::string_view s);
// Lines of text no wider than `most` points (broken at spaces, a word too
// long broken where it must be).
std::vector<std::string> diagram_wrap(const std::vector<std::string>& lines, float most, float size, const DiagramFont& font);
// A CSS colour (#rgb, #rrggbb, #rrggbbaa, rgb(), rgba(), CSS's names).
bool diagram_colour(std::string_view s, DiagramColour* out);

// What a style says, in CSS as Mermaid takes it: fill:#f9f,stroke:#333,
// stroke-width:4px,color:#fff,stroke-dasharray:5 5.
struct DiagramCss {
    DiagramColour fill, stroke, text;
    float width = -1;  // Mermaid's pixels (at 16 pixel text)
    std::vector<float> dash;
    float opacity = 1;  // (of a line)
    bool bold = false;
    // A line's, for what other languages say of its ends (a DiagramHead
    // each, 255 none said; the words beside them): linkStyle 0
    // arrow-start:diamond,arrow-end:triangle,text-end:"0..*".
    u8 head_from = 255, head_to = 255;
    std::string word_from, word_to;
    void over(const DiagramCss& o);
};
DiagramCss diagram_css(std::string_view css);
// The names of a list, split at its commas (not those in quotes).
std::vector<std::string> diagram_names(std::string_view list);
// What follows classDef or style: the names it is for (A or A,B, one of them
// in quotes with its spaces), then its CSS. False: there is no CSS.
bool diagram_css_line(std::string_view rest, std::vector<std::string>* names, DiagramCss* css);

// Shapes of nodes, in a box (x, y its top left), as outlines.
enum DiagramShape : u8 {
    kShapeRect,
    kShapeRound,
    kShapeStadium,
    kShapeSubroutine,
    kShapeCylinder,
    kShapeCircle,
    kShapeDoubleCircle,
    kShapeDiamond,
    kShapeHexagon,
    kShapeLeanRight,
    kShapeLeanLeft,
    kShapeTrapezoid,     // wide at the bottom
    kShapeTrapezoidAlt,  // wide at the top
    kShapeAsymmetric,
    kShapeState,  // a state's box (rounder)
    kShapeStart,  // [*], where a state machine begins (a dot)
    kShapeEnd,    // and ends (a dot in a ring)
    kShapeBar,    // a fork or a join
    kShapeNote,
    // PlantUML's, D2's and C4's (and Mermaid's newer ones by name):
    kShapeEllipse,
    kShapeComponent,  // a box with UML's component mark
    kShapeFolder,     // a package: a tab at its top left
    kShapeCloud,
    kShapeQueue,      // a cylinder on its side
    kShapeDocument,   // a wavy foot
    kShapePage,       // a corner folded
    kShapeCube,       // a node something is deployed on
    kShapePerson,     // a head over a box that holds the words
    kShapeStored,
    kShapeStep,
    kShapeCallout,
    kShapeStack,      // several of a thing
    kShapeText,       // words alone
    kShapeTable,      // a class or a table: lines of cells apart by tabs, "---" a rule, what is before the first its name
    // A mark with its words under it.
    kShapeActor,
    kShapeInterface,
    kShapeBoundary,
    kShapeControl,
    kShapeEntity,
    kShapeCount
};
// The middle of the words in a shape (not the box's, in one with a tab, a
// rim or a mark over them).
bool diagram_marked(u8 shape);  // a mark, its words under it (not in it)
DiagramVec diagram_shape_middle(u8 shape, float x, float y, float w, float h, float unit);
void diagram_shape(u8 shape, float x, float y, float w, float h, float unit, RasterPath* out);
// The lines drawn over a shape besides its outline (a subroutine's sides, a
// cylinder's rim), or nothing.
bool diagram_shape_extra(u8 shape, float x, float y, float w, float h, float unit, RasterPath* out);
// The size a shape takes around text tw by th, padded by px and py.
DiagramVec diagram_shape_size(u8 shape, float tw, float th, float px, float py);
// Where a line from `from` (outside the shape) towards `to` (inside it)
// first meets its outline; `to` if it never does.
DiagramVec diagram_shape_hit(u8 shape, float x, float y, float w, float h, float unit, DiagramVec from, DiagramVec to);

// Ends of lines.
enum DiagramHead : u8 {
    kHeadNone,
    kHeadArrow,
    kHeadCircle,
    kHeadCross,
    kHeadOpen,
    kHeadTriangle,     // hollow: a generalization
    kHeadDiamond,      // a composition
    kHeadHollowDiamond,
    kHeadRing,         // a circle, hollow
    kHeadBox,
    kHeadHollowBox,
    kHeadOne,          // crow's feet: ||
    kHeadZeroOrOne,    // |o
    kHeadOneOrMore,    // }|
    kHeadZeroOrMore,   // }o
};
// A head at `tip` pointing along (dx, dy) (a unit vector): drawn, and how
// far back from the tip the line should stop.
float diagram_head(Drawing& d, u8 head, DiagramVec tip, DiagramVec dir, float size, DiagramColour c, float width);
float diagram_head_length(u8 head, float size);
// A smooth curve through points, leaving the first and reaching the last
// along their axes (unit vectors; 0, 0: along the line), the points between
// kept from doubling back along `axis` (0, 0: the first's).
void diagram_curve(const std::vector<DiagramVec>& pts, DiagramVec axis_start, DiagramVec axis_end, RasterPath* out, DiagramVec axis = {});
// A curve's points (for the tests' geometry): `n` of them along it.
std::vector<RasterPoint> diagram_sample(const RasterPath& p, int n);

// Flowcharts (graph, flowchart) and state diagrams (flowchart.cpp).
bool flowchart_layout(const std::vector<std::string>& st, bool state, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
// Systems of blocks wired on a canvas (sysblocks.hpp, sysblocksdraw.cpp).
bool sysblocks_layout(std::string_view source, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
// Sequence diagrams (sequence.cpp).
bool sequence_layout(const std::vector<std::string>& st, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
// Pie charts (pie.cpp).
bool pie_layout(const std::vector<std::string>& st, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);

// A graph laid out in layers as flowcharts are (flowchart.cpp), for the
// kinds that draw their own nodes and lines: each node's size in, its
// place out; each edge's points out, its ends on its nodes' borders.
// False if it gave up (why in `err`: too large to draw, or asked to stop).
struct LayeredGraph {
    struct Node {
        std::string id;
        float w = 0, h = 0;
        u8 shape = kShapeRect;  // (where its edges meet it)
        int cluster = -1;       // the innermost cluster it is in
        int note_of = -1;       // a note: the node it is beside
        bool note_left = false;
        float end_room = 0;  // how far out of it along the ranks its edges' ends (and words beside them) reach
        float x = 0, y = 0;  // laid out: its middle
    };
    struct Edge {
        int from = 0, to = 0;
        std::vector<std::string> label;  // its lines (wrapped, once laid out)
        int minlen = 1;
        // A loop (from a node to itself): how far its ends run straight out
        // of the node, how wide they are across (half), and how much more
        // the words beside them take. (Several loops on a node go each round
        // the one before.)
        float end_reach = 0, end_half = 0, end_word = 0;
        // Laid out: its points from `from` to `to` (a loop: where it leaves,
        // where its straight part ends, two control points, where its
        // straight part back begins, where it comes back), the way the
        // ranks go along it at both ends, and its label's middle and size.
        std::vector<DiagramVec> pts;
        DiagramVec axis;
        bool loop = false;
        DiagramVec out;  // a loop: the way out of its node
        DiagramVec label_at;
        float label_w = 0, label_h = 0;
    };
    struct Cluster {
        std::string id;
        std::vector<std::string> title;  // drawn at its top, a line (and a little) each
        int parent = -1;
        float x = 0, y = 0, w = 0, h = 0;  // laid out
        float title_x = 0;  // laid out: the middle of its title (edges that come in at its top pass beside it there)
    };
    std::vector<Node> nodes;
    std::vector<Edge> edges;
    std::vector<Cluster> clusters;
    char dir = 'D';  // D (top to bottom), U, R (left to right), L
    float sep = 1;   // the gaps between nodes and between ranks, times this
    float w = 0, h = 0;  // laid out: the whole, from 0, 0
};
bool diagram_layered(LayeredGraph* g, const DiagramStyle& style, std::string* err);

// Class diagrams and entity relationship diagrams (classdiagram.cpp).
bool classdiagram_layout(const std::vector<std::string>& st, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
bool erdiagram_layout(const std::vector<std::string>& st, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);

// A source's lines as they are (their indentation kept, for the kinds that
// nest by it), each with its line in the source (from 1), without comments,
// blank lines, front matter (its title in `title`) or directives.
struct DiagramLine {
    int no = 0;
    std::string text;
};
std::vector<DiagramLine> diagram_lines(std::string_view src, std::string* title = nullptr);
// The palette's inks that tell one series from another (a mindmap's
// branches, a timeline's sections, a Gantt chart's): its slices first, then
// other inks unlike them, each different enough from the rest (and from
// `avoid`, an ink that means something else where they are drawn).
std::vector<u8> diagram_series(const DiagramPalette& p, u8 avoid = kMdInkCount);

// Gantt charts and timelines (gantt.cpp), mindmaps (mindmap.cpp).
// Whether a source is a Gantt chart that marks today (so its picture is
// another one each day); and today's local date, in days from 1970.
bool diagram_dated(std::string_view source);
i64 diagram_today();
bool gantt_layout(const std::vector<DiagramLine>& lines, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
bool timeline_layout(const std::vector<DiagramLine>& lines, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
bool mindmap_layout(const std::vector<DiagramLine>& lines, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
// WaveDrom's timing diagrams (wavedrom.cpp): a source that is WaveJSON (an object with a "signal" list), and its layout.
bool wavedrom_source(std::string_view src);
bool wavedrom_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
// A chip's memory map (memmap.hpp's text; memmapdraw.cpp): a source whose first line is "memmap"
// or one of its others, and its layout. A last line "lit ID" lights that box (diagram_lit adds it).
bool memmap_source(std::string_view src);
bool memmap_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
// An HLS schedule (hlsscheddraw.cpp has its text): a source whose first line is "hlsschedule", and its layout; "lit ID" as a memory map's.
bool hls_schedule_source(std::string_view src);
bool hls_schedule_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);
// A note's live result: waves or a plot (noteresultdraw.hpp has its text).
bool note_result_source(std::string_view src);
bool note_result_layout(std::string_view src, const DiagramStyle& style, Drawing* out, std::string* err, DiagramGeometry* geo);

}  // namespace blit
