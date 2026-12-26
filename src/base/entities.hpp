#pragma once
// HTML's and XML's character references ("entities"): read as the
// characters they are, and text written with those it needs.
#include <string>
#include <string_view>

namespace blit {

// The one at the start of `s`, put after *out as UTF-8: &amp; and HTML's
// other names (its 252, and XML's &apos;), &#955; and &#x3BB;. How long it
// is; 0, and nothing put, for none (a name not known, no ";", or a number
// no character has). A no-break space is `nbsp` (" ", where text is wrapped
// or matched by its spaces).
size_t entity_at(std::string_view s, std::string* out, std::string_view nbsp = "\xC2\xA0");

// Text with each read. What is none stays as it is written.
std::string entities_read(std::string_view text, std::string_view nbsp = "\xC2\xA0");

// Text as HTML and XML hold it, in an attribute's quotes too: & < > " as
// entities.
std::string entities_written(std::string_view text);

// Whether the "<" at s[at] begins a tag, its end, a comment or a declaration,
// as HTML has it: before anything but a letter, /, ! or ?, it is text ("1 < 2").
inline bool html_tag_at(std::string_view s, size_t at) {
    if (at + 1 >= s.size() || s[at] != '<') return false;
    const char c = s[at + 1];
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '/' || c == '!' || c == '?';
}

}  // namespace blit
