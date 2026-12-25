#pragma once
// The encodings a text file may be in, besides UTF-8 (appencoding.cpp): a
// file's encoding guessed from its bytes, read into UTF-8 (the editor's),
// and written back in it.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

enum class Encoding : u8 { kUtf8, kUtf8Bom, kUtf16Le, kUtf16Be, kLatin1 };
inline constexpr Encoding kEncodings[] = {Encoding::kUtf8, Encoding::kUtf8Bom, Encoding::kUtf16Le, Encoding::kUtf16Be, Encoding::kLatin1};

// "UTF-8", "UTF-8 BOM", "UTF-16 LE", "UTF-16 BE", "Latin-1".
const char* encoding_name(Encoding e);
// From the start of a file's bytes (no more than this is looked at): a BOM
// says; text with NULs at every other byte is UTF-16 without one; bytes
// that are not UTF-8, with no UTF-8 past ASCII among them, are Latin-1;
// else UTF-8 (a file mostly UTF-8 with a stray byte or two too: the
// stray bytes are kept as they are, and written back so).
Encoding encoding_guess(std::string_view head, bool whole);
// How many bytes of them are not UTF-8 (each a byte of its own).
size_t utf8_stray_bytes(std::string_view s, bool whole);
// The bytes as UTF-8 (a BOM left out). False if they are not that
// encoding's (an odd number of bytes in UTF-16, a lone surrogate).
bool encoding_decode(std::string_view bytes, Encoding e, std::string* utf8);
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
// written as "?").
std::string encoding_encode(std::string_view utf8, Encoding e, size_t* lost = nullptr);

}  // namespace blit
