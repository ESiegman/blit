#pragma once
// What a cell gave (Jupyter's outputs, nbview.hpp) as it is saved in a note
// (noteoutput.hpp): plain text with no escapes, a long one without its
// middle, a table and a formula as Markdown, a picture by its file's name.
// Pure.
#include <functional>
#include <vector>

#include "nbview.hpp"
#include "noteoutput.hpp"

namespace blit {

// `nth`: which of the note's cells the kernel's count N was ("Cell In[7],
// line 2" says 7): said by its place in the note, where a click finds it;
// 0 if it is not known.
std::vector<NoteSaid> note_said(const std::vector<NbOutput>& outputs, const std::function<u32(i64 count)>& nth);

}  // namespace blit
