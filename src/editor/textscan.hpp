#pragma once
// What a file's text is like as it opens, found in one pass over its bytes
// (fed in pieces, as a piece tree gives them): its longest line, how many
// lines end in "\r\n" and how many in "\n" (mixed line ends), and the
// invisible characters in it: zero width spaces and joiners, the word
// joiner, a byte order mark past the start, the soft hyphen, and the bidi
// controls that can make code read other than it runs (Trojan Source).
// A zero width joiner or non-joiner counts only after ASCII (or at a line's
// start): after a letter of a script that joins with them, or an emoji,
// it is part of the text.
// Pure: bytes in, counts out (appbigfile.cpp says what it found).
#include <functional>
#include <string>
#include <string_view>
#include <utility>

#include "common.hpp"

namespace blit {

struct TextScan {
    u64 bytes = 0;          // bytes looked at
    u64 lines = 0;          // lines started (a last one without its end counts)
    u64 longest = 0;        // the longest line's bytes, without its end
    u64 longest_line = 0;   // which line that is (from 0)
    u64 crlf = 0, lf = 0;   // lines ended "\r\n", and "\n" alone
    u64 invisible = 0;      // invisible characters
    u64 first_line = 0;     // the first one's line (from 0)
    u64 first_at = 0;       // and its byte, from where the scan began
    u32 first_cp = 0;       // and what it is
    bool bidi = false;      // one of them is a bidi control
    bool mixed() const { return crlf && lf; }
};

// Whether cp is one of the invisible characters counted. A byte order mark
// (U+FEFF) counts only past the start of a file (start false).
bool invisible_char(u32 cp, bool start = false);
bool bidi_control(u32 cp);
u64 invisible_bytes(u32 cp);  // how many bytes one of them takes in UTF-8
// "zero width space (U+200B)", "right-to-left override (U+202E)".
std::string invisible_name(u32 cp);

class TextScanner {
public:
    // from_start: the bytes begin at the file's start (a U+FEFF first is its
    // byte order mark, not counted).
    // every: given each invisible character counted, by its byte (from where
    // the scan began) and what it is.
    explicit TextScanner(bool from_start = true, std::function<void(u64 at, u32 cp)> every = {}) : every_(std::move(every)), start_(from_start) {}
    void feed(std::string_view bytes);
    TextScan finish();  // (the last line, if it has no end, counted)

private:
    void hit(u32 cp, u64 at);
    TextScan s_;
    std::function<void(u64 at, u32 cp)> every_;
    u64 len_ = 0;      // bytes of the line so far
    u64 lead_at_ = 0;  // where the pending lead byte was
    u8 pend_[2] = {};  // a character's first bytes, while its last is to come
    u8 npend_ = 0;
    u64 line_ = 0;     // the line the bytes are on (from 0)
    bool cr_ = false;  // the byte before was '\r'
    bool ascii_ = true;       // the character before was ASCII (or none on the line)
    bool lead_ascii_ = true;  // and the one before the pending character
    bool start_;
};

// The whole text at once.
TextScan scan_text(std::string_view text, bool from_start = true);

}  // namespace blit
