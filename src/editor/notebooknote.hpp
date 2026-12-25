#pragma once
// A Jupyter notebook (.ipynb) as a note to go on with, and a note as a
// notebook to give away. Pure: text in, text and the pictures' files out.
//
// Its Markdown cells are the note's text, its code cells fenced blocks in
// their language, each with what it gave under it as a run in the note
// would leave it (noteoutput.hpp), its raw cells ```raw blocks:
//
//     ---
//     notebook: Lab 3.ipynb
//     ---
//
//     # Filters
//
//     ```python
//     print(6 * 7)
//     ```
//     ```output run:9f3a01c2
//     42
//     ```
//
// Where the text alone does not say where a Markdown cell starts and ends
// (one after another, one with code in it, an empty one) it is between
// "<!-- cell -->" and "<!-- /cell -->", which no Markdown shows. A code
// cell that is not in the notebook's language, and gave nothing, says
// "cell" after its language; any other such block is an example, and stays
// a part of the text around it.
//
// The notebook itself is kept beside the note's pictures, and the note's
// front matter names it. A note has less than a notebook does (HTML, a
// widget's state, each cell's id, metadata and count), so what is written
// back takes from it all of a cell that is as it was, its outputs too if
// they are, and the rest of what the notebook says of itself.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "noteoutput.hpp"

namespace blit {

// A picture's link in the note, by its file's name and the width it is to
// have (0: its own).
using NoteLinkFn = std::function<std::string(const std::string& name, u32 width)>;

struct NotebookNote {
    struct Picture {
        std::string name, bytes;
    };
    std::string text;
    std::vector<Picture> pictures;
    size_t cells = 0;
};
// `kept`: the name of the notebook's copy ("Lab 3.ipynb"), which its
// pictures' names start with. False: it is not a notebook.
bool note_of_notebook(std::string_view json, const std::string& kept, const NoteLinkFn& link, NotebookNote* out);

// A note's cells, as a notebook in `lang` ("python") has them.
struct NoteNotebookCell {
    std::string kind;    // "code", "markdown" or "raw"
    std::string source;
    std::string lang;    // a code cell's: its kernel (note_kernel)
    std::vector<NoteSaid> said;  // what is saved under it
    bool marked = false;         // "cell" after its language: in the notebook its metadata says which it is, not a word like %%sql
};
std::vector<NoteNotebookCell> note_notebook_cells(std::string_view note, std::string_view lang);

// The notebook a note was made of, as its front matter names it ("" none).
std::string note_notebook(std::string_view note);

// The note as a notebook. `original`: the notebook it was made of ("" none),
// `kept` its name. `picture`: a file of the note's ("img/plot.png", or a
// name) read. *lost: the pictures that could not be.
std::string notebook_of_note(std::string_view note, std::string_view original, const std::string& kept, const NoteLinkFn& link,
                             const std::function<bool(const std::string& name, std::string* bytes)>& picture, std::vector<std::string>* lost = nullptr);

}  // namespace blit
