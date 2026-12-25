#pragma once
// The preview's inks as a document made of a text has them (docpdf.cpp,
// dochtml.cpp): dark on white, whatever the theme.
#include <algorithm>

#include "common.hpp"
#include "diagram.hpp"
#include "markdown.hpp"

namespace blit {

inline constexpr u32 kPaperTone = 0xF3F4F6, kPaperLine = 0xCBD0D6, kPaperMark = 0xFFF1A8, kPaperHead = 0xEBEEF2;

inline constexpr u32 paper_ink(u8 ink) {
    switch (ink) {
        case kMdText: case kMdCodePlain: case kMdQuote: return 0x1F2328;
        case kMdHeading1: case kMdHeading2: case kMdHeading3: case kMdHeading: return 0x0F1720;
        case kMdCode: return 0x24292F;
        case kMdLink: return 0x0B57A4;
        case kMdMuted: case kMdEdge: case kMdCodeComment: return 0x636C76;
        case kMdAccent: return 0x0B57A4;
        case kMdBorder: return 0x3A6EA5;
        case kMdLabel: return 0x47525D;
        case kMdError: return 0xB3261E;
        case kMdSlice0: return 0x4C78A8;
        case kMdSlice1: return 0xD98032;
        case kMdSlice2: return 0x4E9A58;
        case kMdSlice3: return 0xA45AA8;
        case kMdCodeKeyword: return 0xA6266E;
        case kMdCodeString: return 0x0A5C36;
        case kMdCodeFunction: return 0x5B3BA8;
        case kMdCodeType: return 0x0F5E8C;
        case kMdCodeConstant: return 0x8A4B08;
        case kMdCodeOperator: return 0x47525D;
        case kMdAnsiGreen: case kMdAdded: return 0x1A7F37;
        case kMdAnsiYellow: return 0x8F5F00;
        case kMdAnsiBlue: return 0x0B57A4;
        case kMdAnsiMagenta: return 0x7D3BA8;
        case kMdAnsiCyan: return 0x0E7490;
        default: return 0x1F2328;
    }
}

inline void paper_rgb(u32 rgb, float out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = static_cast<float>((rgb >> (16 - 8 * k)) & 255) / 255;
}

inline void paper_palette(DiagramPalette* out) {
    for (u32 k = 0; k < kMdInkCount; ++k) paper_rgb(paper_ink(static_cast<u8>(k)), out->ink[k]);
    std::fill_n(out->bg, 3, 1.0f);
}

}  // namespace blit
