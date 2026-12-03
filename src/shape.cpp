#include "shape.hpp"

#include <cmath>
#include <cstring>

#include <hb-ot.h>
#include <hb.h>

namespace blit {

namespace {

// Features that replace one glyph with another whatever is around it. They
// are applied when a character is shaped alone, so they never make a
// character depend on its neighbours.
bool is_single_substitution(hb_tag_t t) {
    const char c[4] = {static_cast<char>(t >> 24), static_cast<char>(t >> 16), static_cast<char>(t >> 8),
                       static_cast<char>(t)};
    if ((c[0] == 's' && c[1] == 's') || (c[0] == 'c' && c[1] == 'v')) return true;
    static const char* const single[] = {"zero", "onum", "lnum", "pnum", "tnum", "case", "salt",
                                         "smcp", "c2sc", "sups", "subs", "sinf", "numr", "dnom"};
    for (const char* s : single)
        if (!std::memcmp(c, s, 4)) return true;
    return false;
}

}  // namespace

Shaper::~Shaper() {
    if (buffer_) hb_buffer_destroy(static_cast<hb_buffer_t*>(buffer_));
    if (font_) hb_font_destroy(static_cast<hb_font_t*>(font_));
    if (face_) hb_face_destroy(static_cast<hb_face_t*>(face_));
    if (blob_) hb_blob_destroy(static_cast<hb_blob_t*>(blob_));
}

bool Shaper::open(const std::string& font_path, unsigned face_index, float px, const std::vector<std::string>& features,
                  bool ligatures, std::string* err) {
    hb_blob_t* blob = hb_blob_create_from_file(font_path.c_str());
    hb_face_t* face = hb_face_create(blob, face_index);
    hb_font_t* font = hb_font_create(face);
    const int scale = static_cast<int>(std::lround(px * 64));  // positions come back in 1/64 pixel
    hb_font_set_scale(font, scale, scale);
    blob_ = blob;
    face_ = face;
    font_ = font;
    buffer_ = hb_buffer_create();

    static const hb_tag_t joining[] = {HB_TAG('c', 'a', 'l', 't'), HB_TAG('l', 'i', 'g', 'a'),
                                       HB_TAG('c', 'l', 'i', 'g'), HB_TAG('r', 'l', 'i', 'g')};
    std::vector<hb_feature_t> fs;
    if (ligatures) {
        context_tags_.assign(std::begin(joining), std::end(joining));
    } else {
        for (hb_tag_t t : joining) fs.push_back({t, 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END});
    }
    for (const std::string& s : features) {
        hb_feature_t f;
        if (!hb_feature_from_string(s.c_str(), static_cast<int>(s.size()), &f)) {
            if (err) *err = "unknown font feature: " + s;
            continue;
        }
        fs.push_back(f);
        std::erase(context_tags_, f.tag);
        if (f.value && ligatures && !is_single_substitution(f.tag)) context_tags_.push_back(f.tag);
    }
    features_.resize(fs.size() * sizeof(hb_feature_t));
    if (!fs.empty()) std::memcpy(features_.data(), fs.data(), features_.size());
    return true;
}

std::span<const ShapedGlyph> Shaper::shape(const char* text, u32 len) {
    out_.clear();
    if (!font_) return out_;
    hb_buffer_t* buf = static_cast<hb_buffer_t*>(buffer_);
    hb_buffer_clear_contents(buf);
    hb_buffer_add_utf8(buf, text, static_cast<int>(len), 0, static_cast<int>(len));
    hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
    hb_buffer_set_script(buf, HB_SCRIPT_LATIN);
    hb_buffer_set_language(buf, hb_language_from_string("en", 2));
    hb_shape(static_cast<hb_font_t*>(font_), buf, reinterpret_cast<const hb_feature_t*>(features_.data()),
                static_cast<unsigned>(features_.size() / sizeof(hb_feature_t)));
    unsigned n = 0;
    const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buf, &n);
    const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &n);
    for (unsigned i = 0; i < n; ++i)
        out_.push_back({info[i].codepoint, info[i].cluster, (pos[i].x_offset + 32) >> 6, (pos[i].y_offset + 32) >> 6});
    return out_;
}

void Shaper::contextual_ascii(bool out[128]) {
    std::memset(out, 0, 128);
    if (!font_ || context_tags_.empty()) return;
    hb_face_t* face = static_cast<hb_face_t*>(face_);
    std::vector<hb_tag_t> tags(context_tags_.begin(), context_tags_.end());
    tags.push_back(HB_TAG_NONE);
    hb_set_t* lookups = hb_set_create();
    hb_set_t* glyphs = hb_set_create();
    hb_ot_layout_collect_lookups(face, HB_OT_TAG_GSUB, nullptr, nullptr, tags.data(), lookups);
    // Every glyph a lookup reads, as input or as surrounding context.
    for (hb_codepoint_t l = HB_SET_VALUE_INVALID; hb_set_next(lookups, &l);)
        hb_ot_layout_lookup_collect_glyphs(face, HB_OT_TAG_GSUB, l, glyphs, glyphs, glyphs, nullptr);
    for (u32 c = 33; c < 127; ++c) {
        hb_codepoint_t nominal = 0;
        hb_font_get_nominal_glyph(static_cast<hb_font_t*>(font_), c, &nominal);
        const char ch = static_cast<char>(c);
        auto alone = shape(&ch, 1);
        out[c] = hb_set_has(glyphs, nominal) || (alone.size() == 1 && hb_set_has(glyphs, alone[0].gid));
    }
    hb_set_destroy(glyphs);
    hb_set_destroy(lookups);
}

}  // namespace blit
