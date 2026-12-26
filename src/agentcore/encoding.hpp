#pragma once
// The encodings a text file may be in, besides UTF-8 (appencoding.cpp): a
// file's encoding guessed from its bytes, read into UTF-8 (the editor's),
// and written back in it.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// (kUtf16LePlain, kUtf16BePlain: UTF-16 with no BOM, read and written so.
// kWindows1252: Latin-1 with curly quotes, dashes and the euro sign where
// that has control characters, 0x80 to 0x9F.) kEncodings: as they are listed.
enum class Encoding : u8 { kUtf8, kUtf8Bom, kUtf16Le, kUtf16Be, kLatin1, kUtf16LePlain, kUtf16BePlain, kWindows1252 };
inline constexpr Encoding kEncodings[] = {Encoding::kUtf8, Encoding::kUtf8Bom, Encoding::kUtf16Le, Encoding::kUtf16Be, Encoding::kLatin1, Encoding::kWindows1252, Encoding::kUtf16LePlain, Encoding::kUtf16BePlain};
inline constexpr bool encoding_one_byte(Encoding e) { return e == Encoding::kLatin1 || e == Encoding::kWindows1252; }
inline constexpr bool encoding_utf16(Encoding e) { return e == Encoding::kUtf16Le || e == Encoding::kUtf16Be || e == Encoding::kUtf16LePlain || e == Encoding::kUtf16BePlain; }

// "UTF-8", "UTF-8 BOM", "UTF-16 LE", "UTF-16 BE", "Latin-1",
// "Windows-1252", "UTF-16 LE without BOM", "UTF-16 BE without BOM".
const char* encoding_name(Encoding e);
// From the start of a file's bytes (no more than this is looked at): a BOM
// says; text with NULs at every other byte is UTF-16 without one; bytes
// that are not UTF-8, with no UTF-8 past ASCII among them, are Latin-1, or
// Windows-1252 where one of them is a character only there;
// else UTF-8 (a file mostly UTF-8 with a stray byte or two too: the
// stray bytes are kept as they are, and written back so).
Encoding encoding_guess(std::string_view head, bool whole);
// All of a file's bytes: guessed from their start, and which of Latin-1 and
// Windows-1252 from every one (a long file's only curly quote may be at its end).
Encoding encoding_of(std::string_view bytes);
// How many bytes of them are not UTF-8 (each a byte of its own).
size_t utf8_stray_bytes(std::string_view s, bool whole);
// The bytes as UTF-8 (a BOM left out). False if they are not that
// encoding's (an odd number of bytes in UTF-16, a lone surrogate).
bool encoding_decode(std::string_view bytes, Encoding e, std::string* utf8);
// The encoding bytes read as `e` are written back in: that one, with a BOM or
// without as they had one.
Encoding encoding_as_read(std::string_view bytes, Encoding e);
// A file's bytes as UTF-8 text, in whatever encoding they are found to be
// (like: the one the file was read in before, for what the bytes alone do
// not say). Bytes that are none of them come as they are.
std::string encoding_text(std::string_view bytes, Encoding like = Encoding::kUtf8);
// A file's bytes made the text Search in files looks through and its hits
// are places in: UTF-16 with a BOM as UTF-8, any other as it is (kUtf8).
// encoding_encode writes that text back in the encoding returned.
Encoding encoding_searched(std::string* bytes);
// The bytes encoding_searched was given, from the text it made and what it returned.
std::string encoding_before(std::string text, Encoding e);
// UTF-8 text in the encoding (its BOM first, for those that have one).
// *lost: how many characters it has no way to write (Latin-1's past U+00FF,
// written as "?"; a byte that is not UTF-8, in UTF-16, written as U+FFFD).
std::string encoding_encode(std::string_view utf8, Encoding e, size_t* lost = nullptr);

}  // namespace blit
