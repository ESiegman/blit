#pragma once
// A whole notebook as one HTML file (over dochtml.hpp): each cell under the
// one before, a Markdown cell's text laid out, a code cell's in its colours
// with its "In [n]:", and all it gave: tables and scripts as the outputs
// have them, pictures and formulas in the file itself.
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "dochtml.hpp"
#include "notebook.hpp"

namespace blit {

struct NotebookPage {
    std::string lang = "python";           // its code's
    std::vector<NotebookCell> cells;       // as the text is now, each with what it gave
    std::vector<std::string> attachments;  // the pictures a Markdown cell keeps (notebook_attachments), by cell
    std::shared_ptr<const std::map<std::string, std::string>> widgets;  // (notebook_widgets)
};

// `look`: as a document's (its title: the first heading, else look.name).
// False: stopped.
bool notebook_html(const NotebookPage& page, const DocHtmlLook& look, DocHtmlMade* out);

// All its cells' outputs as one list, for what makes the plots in one live
// (webplots.hpp: a library that several need is then put in once), and that
// list put back in the cells. False: it is not one made of these cells.
std::string notebook_outputs_joined(const std::vector<NotebookCell>& cells);
bool notebook_outputs_parted(std::string_view joined, std::vector<NotebookCell>* cells);

}  // namespace blit
