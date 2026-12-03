#pragma once
// MATLAB's live scripts (.mlx), shown read-only as a script: a zip (Open
// Packaging Conventions) whose matlab/document.xml holds the paragraphs,
// each code or text by its style. Code is as written; a title and a
// heading are "%% " section lines, text is "% " comment lines; equations
// and pictures are left out, and so is what a run put beside the code.
// Nothing here knows about windows: a live script is its bytes.
#include <string>
#include <string_view>

namespace blit {

bool is_mlx_path(std::string_view path);  // .mlx, any case

// The script a live script's bytes hold; false, and why, if they are not one.
bool mlx_script(std::string bytes, std::string* out, std::string* why);

// The script in a live script's document.xml (the part above, alone).
std::string mlx_document_script(std::string_view xml);

}  // namespace blit
