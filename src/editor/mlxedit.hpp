#pragma once
// A MATLAB live script (.mlx) edited as text and written back: shown as
// MATLAB's own plain-text live code (R2025a's: "%[text] # Title", "%%" for a
// section break, code as written), and what was typed put into the file's
// document.xml. A paragraph whose lines were not changed is written with the
// bytes it had, so what the text cannot say (a picture's size, a control on a
// line of code, a table) outlives an edit beside it, and a script saved with
// nothing changed is the same document. The other parts of the package are
// kept as they were; the saved outputs go only where the code changed (they
// are of code that is no longer there; MATLAB makes them again).
// Nothing here knows about windows: bytes and text.
#include <string>
#include <string_view>

namespace blit {

// A live script's document.xml as the text to edit. What the text has no
// words for is a mark that stands for it, ![image](blit:3), which can be
// moved, or deleted with what it stands for.
std::string mlx_edit_text(std::string_view document_xml);
// The document with `text` (that text, edited) in it.
std::string mlx_edit_xml(std::string_view document_xml, std::string_view text);

// The same of the whole file: the text of a .mlx; the .mlx with the text in
// it ("" for `was`: a new live script). False, and why.
bool mlx_edit_open(std::string bytes, std::string* text, std::string* why);
bool mlx_edit_save(const std::string& was, std::string_view text, std::string* out, std::string* why);

// A plain script (.m) as that text: a "%% Title" a section and its heading,
// the comments right under it its text, all else code; one that is
// plain-text live code already, without its appendix and its marks for outputs.
std::string mlx_text_of_script(std::string_view script);
// That text as a .m MATLAB opens in the Live Editor: without blit's marks,
// a list's last item said, the appendix at its end.
std::string mlx_live_of_text(std::string_view text);

}  // namespace blit
