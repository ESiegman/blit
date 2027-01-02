#pragma once
// Monospace glyph atlas. The atlas is a grid of cell-sized slots in one
// 8-bit coverage image; slot N for N < 128 is ASCII character N, so plain
// text maps to slots with no lookup at all. Other characters get slots on
// first use.
//
// Styles: italic, bold and bold italic each get a block of 128 slots right
// after the regular one, so an ASCII character in style s is slot
// `character | s << 7` and a run of text is styled by or-ing bits into its
// cells. The glyphs come from the family's own italic and bold faces; where
// a family has none, from a weight axis or by slanting and thickening the
// regular outlines.
//
// Ligatures: programming fonts replace "->" with blank spacer glyphs followed
// by one wide glyph that reaches back over the spacers. A cell still holds
// exactly one slot, so such a glyph is cut into cell-wide slices, one slot
// each. ligate() rewrites a row of cells accordingly.
//
// Eviction: when the atlas fills, the rows of slots used least recently
// (in the fewest recent frames: frame_tick(), touch()) are let go, not the
// whole atlas, so a screen's glyphs stay where they are while new ones
// take the rows of glyphs not seen for a while.
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "common.hpp"
#include "shape.hpp"

typedef struct FT_LibraryRec_* FT_Library;
typedef struct FT_FaceRec_* FT_Face;

namespace blit {

// A font file (and the face in it), for those that read fonts on their own.
struct FontFile {
    std::string path;
    int index = 0;
    bool operator==(const FontFile&) const = default;
};
// The fonts tried, in order, for characters a font lacks: those of blit's
// list this system has. Then, for a character none of them has, the fonts
// fontconfig knows that have it, nearest to a monospace one first (not a
// colour one: its glyphs are pictures, not outlines; none where there is no
// fontconfig). Either may be asked from any thread.
const std::vector<FontFile>& font_fallbacks();
// fontconfig's sans-serif font, its file ("" with no fontconfig, or where
// it is one face of a collection): the UI's, where none of the faces it
// looks for first is installed (uipaint.cpp).
std::string system_sans_font();
std::vector<FontFile> font_fallbacks_for(u32 cp);
// The faces pages are set in (docpdf.hpp): a family's regular, bold, italic
// and bold italic, by its name, or of the file of one of them; "": the
// first of a few good text families this system has, all four of them where
// it can be. One it has not is "" (made from another by who draws it), and
// all are where the family is not found. Any thread may ask.
struct PrintFaces {
    FontFile regular, bold, italic, bold_italic;
};
PrintFaces print_faces(const std::string& family);

// The families installed that code can be set in, by name: scalable, and
// every letter as wide as the next (measured, not as the font says of
// itself: some good ones do not). Each can be FontSpec's family. It opens a
// face of each family, so call it off the main thread; any thread may.
std::vector<std::string> mono_families();
// Whether two names are one family's, as FontSpec's family is looked for:
// "Victor Mono" and "VictorMono".
bool same_family(std::string_view a, std::string_view b);

struct FontSpec {
    std::string family;             // family name or a font file path; empty = a system monospace font
    std::string style = "Regular";  // "Italic", "Medium", "Bold Italic", ...
    float px = 26;                  // em size in pixels
    float line_height = 1.0f;       // multiplies the font's own line spacing
    bool ligatures = false;
    std::vector<std::string> features;  // OpenType features, e.g. "ss01", "zero"
    u32 styles = 0;                 // bit s set: prepare style s right away (see Font::kItalic)
    // The cell a 26-pixel font has, whatever the font's own (other sizes in
    // proportion): the tests', so that a machine's fonts do not move their
    // mouse positions and rows (BLIT_CELL, Debug builds). 0: the font's.
    int cell_w26 = 0, cell_h26 = 0;
    // A font beside the window's (a split zoomed to another size: its page
    // of the renderer's atlas): at most this many slots (0: as many as a
    // cell's slot number can say), and no colour glyphs, whose atlas is the
    // window's font's alone (an emoji is drawn from an outline font, if one
    // has it).
    u32 max_slots = 0;
    bool colour = true;
};

class Font {
public:
    static constexpr u32 kTofu = 1;  // slot of the "missing glyph" box

    // A style number is kItalic, kBold, kUnderline and kStrike or-ed
    // together; 0 is regular. The first four (kFaces) are faces; a line
    // under or through is drawn over the face's glyph, in slots of its own,
    // so a cell still shows one slot and the shader does not know.
    static constexpr u32 kItalic = 1, kBold = 2, kUnderline = 4, kStrike = 8, kStyles = 16, kFaces = 4;
    static constexpr u32 kStyleShift = 7;  // where the style sits in an ASCII slot number
    static constexpr u32 kStyleMask = (kStyles - 1) << kStyleShift;
    static constexpr u32 kLineBits = (kUnderline | kStrike) << kStyleShift;  // (a face's ASCII block has no room for these: looked up)

    Font() = default;
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;
    ~Font();

    // Problems that are not fatal (font not found so a default was used, no
    // HarfBuzz) are appended to *warnings.
    bool init(const FontSpec& spec, std::string* err, std::string* warnings = nullptr);

    int cell_w() const { return cell_w_; }
    int cell_h() const { return cell_h_; }
    int baseline() const { return baseline_; }  // (from the top of the cell)
    int atlas_w() const { return atlas_w_; }
    int atlas_h() const { return atlas_h_; }
    u32 atlas_cols() const { return cols_; }
    u32 atlas_shift() const { return shift_; }  // log2(atlas_cols)
    const u8* pixels() const { return pixels_; }
    const std::string& path() const { return path_; }
    int index() const { return index_; }  // (the face's, in its file)
    const std::string& family() const { return family_; }
    const std::string& why() const { return why_; }  // why this font, when blit chose it ("" when set, or a built-in default)
    float px() const { return px_; }

    // Glyph for a code point: slot number in the low 13 bits, and bit 15 set
    // when the character is two cells wide (its right half is slot + 1).
    static constexpr u32 kWide = 0x8000;
    u32 glyph(u32 cp) { return cell_glyph(cp) & ~(kJoin | kPict); }
    // The same, with bit 14 set when the character may make one with the
    // one before it: it has no width of its own (a combining mark, a
    // joiner: see cp_width()), or, with bit 15, it is a regional indicator,
    // two of which are a flag; and bit 13 when it is an emoji (one that
    // joins the one before after a joiner). Its slot shows it on its own; in
    // the text a mark goes over the cell before it, by mark().
    static constexpr u32 kJoin = 0x4000, kPict = 0x2000;
    u32 cell_glyph(u32 cp) {
        if (cp < 128) return cp;
        if (cp < 0x10000)
            if (const u32 g = bmp_[cp]) {
                use(g);
                return g;
            }
        return lookup(cp);
    }
    // The slot of a cell showing `base` (a slot) with the character of no
    // width `cp` drawn over it: a combining mark in its place, lifted clear
    // of a capital; a joiner or a selector leaves it as it is. Over a
    // character two cells wide, `half` is 1 for its left cell and 2 for its
    // right one, and the mark is placed over the whole of it. Each pair is
    // drawn once and then served from a table.
    u32 mark(u32 base, u32 cp, u32 half = 0);
    // Not characters: for mark(), a cursor's shape drawn over the cell, a
    // bar down its left edge or a line along its bottom (a terminal's, as
    // its program asks: DECSCUSR).
    static constexpr u32 kMarkBar = 0x110000, kMarkUnderline = 0x110001;
    // The same in a style that ensure_style() said yes to. A character the
    // style's face lacks comes back in regular.
    u32 glyph(u32 cp, u32 style) {
        if (style == 0) return glyph(cp);
        if (cp < 128 && style < kFaces) return cp | (style << kStyleShift);
        return lookup_styled(cp, style);
    }

    // Makes a style usable: finds or makes its face and draws its ASCII
    // characters, once. False if this font cannot do styles (the atlas has
    // no room for them at enormous sizes); then everything stays regular.
    bool ensure_style(u32 style);
    bool has_style(u32 style) const { return style < kStyles && styles_[style].ready; }

    // True if the font itself (not a fallback) has this character. Used to
    // see whether it carries the icon glyphs of a "Nerd Font".
    bool has(u32 cp) const;
    // True if it can be drawn at all: by the font, or one of the fallbacks.
    bool can_draw(u32 cp);

    // Icons blit draws itself, for fonts that bring none. Each is two cells
    // wide: the slot of its left half comes back, the right half is the
    // next slot. (kIconBug is one cell: its left half alone, for a gutter.)
    enum Icon : u32 { kIconFolder, kIconFolderOpen, kIconFile, kIconText, kIconCode, kIconData, kIconImage, kIconArchive, kIconBinary, kIconBug, kIconCount };
    u32 icon(u32 id);
    // Where a style's glyphs come from, for diagnostics.
    std::string style_source(u32 style) const;

    // True when some ASCII sequences draw differently than their characters
    // one by one; then every row of cells should go through ligate().
    bool ligatures() const { return ligatures_; }
    // The ASCII characters that can take part in one, for diagnostics.
    std::string joining_characters() const {
        std::string s;
        for (int c = 33; c < 127; ++c)
            if (joins_[c]) s += static_cast<char>(c);
        return s;
    }

    // Rewrites cells[0, n) in place. On entry an ASCII character is its own
    // slot (in its style's block); runs of characters that can join are
    // shaped (through a cache) and replaced by the slots of the result.
    void ligate(u32* cells, u32 n) {
        // A run needs two neighbours, so one of them sits at an odd index:
        // looking at every other cell finds every run at half the work. A
        // ligature is one glyph, so a run also ends where the style changes.
        u32 done = 0;
        for (u32 i = 1; i < n; i += 2) {
            const u32 c = cells[i];
            if (!joins(c)) continue;
            auto same = [&](u32 other) { return joins(other) && ((other ^ c) & kStyleMask) == 0; };
            u32 s = i, e = i + 1;
            while (s > done && same(cells[s - 1])) --s;
            while (e < n && same(cells[e])) ++e;
            if (e - s >= 2) ligate_run(cells + s, e - s);
            done = e;
            i = (e | 1) - 2;  // resume at the first odd index at or after e
        }
    }

    // Colour emoji. A character only a colour font has (an emoji, mostly;
    // those past U+1F000 are asked of it first) gets slots that are empty
    // in the atlas, and a picture of it in colour, the size of its cells
    // together, which the renderer draws over them. colour_mark() says, of
    // a slot, 1: the first of such a glyph's cells, 2: its second; 0: none.
    struct Colour {
        int w = 0, h = 0;
        u32 cells = 1;
    };
    // The colour glyphs' own slots: from colour_base(), the atlas's last
    // rows (from colour_row0()); the colour atlas is those rows, RGBA
    // (premultiplied), colour_h() tall, the atlas's width.
    u32 colour_base() const { return colour_base_; }
    u32 colour_row0() const { return colour_row0_; }
    int colour_h() const { return colour_h_; }
    const u8* colour_atlas() const { return colour_px_.data(); }
    bool take_colour_dirty(int* y0, int* y1);
    bool has_colour() const { return colour_used_ > 0; }
    u32 colour_lowest() const { return colour_lowest_; }  // (no colour glyph's slot is below this)
    u8 colour_mark(u32 slot) const { return colour_marks_[slot & 0xFFFF]; }
    const Colour* colour(u32 slot) const {
        const auto it = colour_.find(slot);
        return it == colour_.end() ? nullptr : &it->second;
    }
    // An emoji sequence drawn as the one picture the colour font has of it
    // (a family joined by zero width joiners, an emoji with a skin tone, a
    // flag): the first of its two slots; 0 if there is none. Asked once a
    // sequence.
    u32 sequence_glyph(const u32* cps, size_t n);

    // What a slot shows, for a picture of it in another face (the chrome's
    // UI face over a popup's cells): the character, with its style in bits
    // 21 and up and, on the right half of a wide one, kRightHalf; 0 when it
    // is not one character (a ligature, a mark over another, an icon).
    static constexpr u32 kRightHalf = 1u << 28;
    u32 slot_char(u32 slot) const {
        slot &= 0xFFFF;
        if (slot < kAsciiSlots) return (slot & 127) | ((slot >> kStyleShift) << 21);
        return slot < slot_cp_.size() ? slot_cp_[slot] : 0;
    }

    // A cell made with another font (`from`) as it is in this one: the same
    // character in the same style (ASCII and the styles' blocks are the same
    // slots in every font), the marks over it too, the bits above the slot
    // kept. An emoji's picture is that emoji in this font (an outline, where
    // it has no pictures), and a ligature's slice a blank.
    u32 translate(const Font& from, u32 cell);

    // Changes whenever previously returned slots became invalid; never the
    // same as another font's (one that takes this one's place).
    u32 generation() const { return generation_; }
    // How heavy the glyphs' edges are: their coverage raised to this power
    // (1: as FreeType draws them; less: heavier), as the UI's text has it
    // (UiPaint), so that the code is not thinner than the chrome beside it.
    // A change starts the atlas over.
    void set_gamma(float g);
    float gamma() const { return gamma_; }
    // A frame's last try (render.cpp): the atlas may not start over while
    // held, and lets go only of rows no glyph of this frame is in (none at
    // all, unless it already did in this frame: cells kept from before
    // were made with slots it has not been asked for again). A glyph that
    // does not fit then is a box, never a slot another glyph had earlier in
    // the frame. full() says whether any did not fit.
    void hold_atlas(bool on);
    bool full() const { return full_; }

    // Least recently used rows first (see the top). A frame begins with
    // frame_tick(); each slot handed out or asked for is marked used in it,
    // and touch() marks the slots of the frame's cells (those kept from an
    // earlier frame without asking again). When the atlas is full, a
    // quarter of the rows (the oldest of those not used in this frame) are
    // let go, generation() changes and the frame is made again; where every
    // row has been used in this frame, the atlas starts over (with no
    // frame_tick() ever, as before: a font that no frame draws).
    void frame_tick() {
        ++tick_;
        tick_gen_ = generation_;
    }
    void touch(const u32* cells, size_t n) {
        u32* const used = used_.data();
        for (size_t i = 0; i < n; ++i) used[(cells[i] & (kPict - 1)) >> shift_] = tick_;
    }
    u32 evictions() const { return evictions_; }  // (rows let go so far: the tests', the HUD's)

    // Rows of atlas pixels changed since the last call: [y0, y1).
    bool take_dirty(int* y0, int* y1);

private:
    static constexpr u32 kMaxRun = 256;
    static constexpr u32 kMaxShortRuns = 1u << 16;  // entries the short-run cache may grow to

    static constexpr u32 kAsciiSlots = kFaces * 128;  // (the faces' ASCII blocks; a line under or through is looked up)

    // One of the four styles: the face its glyphs come from and how.
    struct Style {
        FT_Face face = nullptr;
        bool own = false;                      // the face is closed with this style
        bool slant = false, embolden = false;  // outlines are transformed after loading
        bool tried = false, ready = false;
        std::string path;                      // the font file, and the face in it
        int index = 0;
        std::string how;                       // "weight 700", "slanted", ...: what was done to the face
        Shaper shaper;                         // shaping for this face, if it has its own
        Shaper* sh = nullptr;                  // the shaper to use (maybe another style's); null = no shaping
        u32 base_gid[128] = {};                // glyph of each ASCII character on its own
    };

    // A cell's low 16 bits are its slot; higher bits (colour) ride along.
    bool joins(u32 cell) const { return (cell & 0xFFFF) < kAsciiSlots && joins_[cell & (kAsciiSlots - 1)]; }
    u32 lookup(u32 cp);
    void colour_glyph(u32 slot, u32 width, const std::vector<u8>& rgba);  // a colour picture, in those slots
    u32 alloc_colour(u32 width);
    void put_colour(u32 slot, u32 width, const std::vector<u8>& rgba);
    bool sequence_pixels(const u32* cps, size_t n, int w, int h, std::vector<u8>* out);  // a sequence's, if the colour font has one picture of it
    bool colour_glyph_pixels(u32 gi, int w, int h, std::vector<u8>* out);  // (elsewhere than a Mac: a glyph of the colour font's)
    bool colour_pixels(u32 cp, int w, int h, std::vector<u8>* out);  // (the system's: CoreText on a Mac, FreeType elsewhere)
    u32 lookup_styled(u32 cp, u32 style);
    u32 lookup_lined(u32 cp, u32 style);   // (a style with a line under or through)
    void draw_lines(u32 slot, u32 width, u32 lines);
    u32 compose_mark(u32 base, u32 cp, u32 half);
    u32 alloc_slots(u32 width);
    bool next_row();  // (alloc_slots: its run of slots used up)
    bool evict();     // the least recently used rows let go (see frame_tick)
    void use(u32 packed) { used_[(packed & (kPict - 1)) >> shift_] = tick_; }
    void reset_atlas();
    void reset_colour();  // the colour glyphs' rows alone started over (theirs full: the rest of the atlas kept)
    bool render(const Style& st, u32 gid);
    void put_glyph(FT_Face f, u32 slot, u32 width, bool centred);
    void blit_glyph(FT_Face f, u32 gid, u32 slot, u32 width, bool centred);
    void copy_slot(u32 from, u32 to);
    void clear_slot(u32 slot);
    void draw_tofu(u32 slot, u32 width);
    // Box-drawing lines, block elements and Powerline's separators, drawn
    // to fill the cell whatever the font (a weak font's leave gaps between
    // cells, FreeMono's do): false for a character not drawn so.
    static bool draws_box(u32 cp);
    bool draw_box(u32 cp, u32 slot);
    void draw_icon(u32 id, u32 slot);
    FT_Face face_for(u32 cp, u32* glyph_index);
#if BLIT_FONTCONFIG || defined(__APPLE__)
    FT_Face fallback_for(u32 cp);  // a font fontconfig (CoreText on a Mac) knows that has it (font.cpp)
#endif
    FT_Face open_face(const std::string& path, int index);
    void open_style(u32 style);
    void setup_ascii(u32 style);
    void draw_ascii(u32 style);
    void mark_dirty(u32 slot);
    u32 icon_at(u32 slot, bool* right) const;  // which icon a slot shows, and whether its right half (kIconCount: none)
    void ligate_run(u32* cells, u32 n);
    void shape_run(u32 style, const char* text, u32 n, u16* out);
    u32 slice_slot(u32 style, u32 gid, int k, int left, int top);

    struct Ent {
        u32 key;
        u32 slot;
    };
    struct MarkEnt {
        u64 key;  // the base slot, the half, the mark
        u32 slot;
    };
    struct ShortRun {
        u64 key = 0;  // the characters, packed; 0 = empty
        u16 slot[8];
    };
    struct StrHash {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };

    FT_Library lib_ = nullptr;
    FT_Face face_ = nullptr;
    std::vector<FT_Face> fallbacks_;
    bool fallbacks_loaded_ = false;
    bool nerd_tried_ = false;  // (a Nerd Font looked for, for the private use area's icons: once)
#if BLIT_FONTCONFIG || defined(__APPLE__)
    std::unordered_set<u32> asked_;  // characters fontconfig (CoreText) has been asked for a font for
#endif
#if defined(__APPLE__)
    std::vector<std::pair<std::string, FT_Face>> chosen_;  // the faces CoreText chose (by file and PostScript name), looked in first
#endif
    std::string path_, family_, why_;
    int index_ = 0;
    float px_ = 0;
    int load_flags_ = 0;
    float gamma_ = 1;
    u8 gamma_lut_[256] = {};  // (coverage through gamma_: set_gamma)
    bool gamma_set_ = false;

    int cell_w_ = 0, cell_h_ = 0, baseline_ = 0;
    int x_height_ = 0;  // how far above the baseline a lower-case letter reaches, in pixels
    int underline_y_ = 0, strike_y_ = 0, line_px_ = 1;  // where a line under and through the text goes (from the cell's top), and how thick
    int atlas_w_ = 0, atlas_h_ = 0;
    u32 cols_ = 0, shift_ = 0, slots_ = 0;
    u32 first_slot_ = 128, next_slot_ = 128;  // slots below first_slot_ are the ASCII blocks
    u32 tofu_wide_ = 0;  // a box two cells wide, for a wide character that did not fit while held
    bool hold_ = false, full_ = false;
    // Eviction (see frame_tick). Slots are handed out from a run: at first
    // all of them up to the colour glyphs', then one row let go at a time.
    u32 row_end_ = 0;                // (one past the run next_slot_ is in)
    u32 lru_row0_ = 0;               // the first row that can be let go: those above it hold the ASCII blocks and the boxes
    std::vector<u32> used_;          // each row: the frame (tick_) a slot of it was last used in
    std::vector<u32> free_rows_;     // rows let go, not yet taken again
    u32 tick_ = 0, tick_gen_ = 0;    // (the frame, and generation_ as it began)
    u32 evictions_ = 0;
    u8* pixels_ = nullptr;
    int dirty_y0_ = 0, dirty_y1_ = 0;
    u32 generation_ = 0;

    // Basic Multilingual Plane: direct table, one load per character.
    // Everything above it goes through the hash map.
    u16* bmp_ = nullptr;
    std::vector<Ent> map_;
    u32 map_used_ = 0;
    std::vector<MarkEnt> marks_;  // (base, mark) -> slot, see mark()
    u32 marks_used_ = 0;

    // Colour emoji (see Colour): each glyph's picture, by its first slot;
    // every slot's mark; and the colour font, looked for once.
    std::unordered_map<u32, Colour> colour_;
    u32 colour_rows_ = 1, colour_row0_ = 0, colour_base_ = 0, next_colour_ = 0;
    int colour_h_ = 0, colour_dirty0_ = 0, colour_dirty1_ = 0;
    std::vector<u8> colour_px_;
    std::unordered_map<std::u32string, u32> sequences_;  // (sequence_glyph's answers)
    std::string colour_path_;
    int colour_index_ = 0;
    std::unique_ptr<class Shaper> colour_shaper_;  // (elsewhere than a Mac: the colour font's sequences shaped)
    std::vector<u8> colour_marks_ = std::vector<u8>(0x10000, 0);
    std::vector<u32> slot_cp_ = std::vector<u32>(0x10000, 0);  // (slot_char's answers)
    void note_slot(u32 packed, u32 cp, u32 style) {
        const u32 slot = packed & 0x1FFF;
        if (slot < kAsciiSlots || slot + 1 >= slot_cp_.size()) return;
        slot_cp_[slot] = cp | (style << 21);
        if (packed & kWide) slot_cp_[slot + 1] = cp | (style << 21) | kRightHalf;
    }
    u32 colour_used_ = 0, colour_lowest_ = ~0u;
#if !defined(__APPLE__)
    bool colour_tried_ = false;
    FT_Face colour_face_ = nullptr;
#endif

    Style styles_[kStyles];
    std::vector<std::string> features_;
    bool want_ligatures_ = false;
    bool colour_ok_ = true;  // (FontSpec::colour)

    // Shaping state.
    bool ligatures_ = false;
    bool joins_[kAsciiSlots] = {};  // by ASCII slot: can it take part in a ligature
    std::vector<MarkEnt> slices_;   // (style, glyph, cell offset, where the shaper put it) -> slot
    u32 slices_used_ = 0;
    std::vector<ShortRun> short_runs_;  // runs of up to 8 characters
    u32 short_used_ = 0;
    std::unordered_map<std::string, std::vector<u16>, StrHash, std::equal_to<>> long_runs_;
};

}  // namespace blit
