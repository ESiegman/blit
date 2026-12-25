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

}  // namespace blit
