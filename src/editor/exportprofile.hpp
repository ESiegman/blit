#pragma once
// A document's export profiles: named ways to export it, each with a format,
// the parts left out and a template, kept in the document's own front matter
// so that they go where it goes:
//
//     export:
//       handout:
//         format: pdf
//         leave out: [code, outputs, "# Draft notes"]
//         template: report.md
//         to: out/handout.pdf
//         paper: a4
//
// Pure: text in, text out. What makes the files is docpdf.hpp and
// dochtml.hpp; appexport.cpp reads and writes them.
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct ExportProfile {
    std::string name;
    std::string format = "pdf";          // "pdf" or "html"
    std::vector<std::string> leave_out;  // (export_leave_out)
    std::string from;                    // its template's file ("": none)
    std::string to;                      // the file it makes, from the document's folder ("": export_file's)
    std::string paper;                   // "letter", "a4" ("": the template's, or the setting's)
};

// Those of a document, in its order. In `wrong`: what of them could not be
// read, a line each; a profile with a mistake that would make another file
// than was asked for is left out.
std::vector<ExportProfile> export_profiles(std::string_view text, std::vector<std::string>* wrong);

// The document with this profile in its front matter: in the place of the
// one with its name, or after the others.
std::string export_profile_put(std::string_view text, const ExportProfile& p);

// Why a profile cannot have this name ("": it can).
std::string export_name_wrong(std::string_view name);

// The file it makes for the document at `path`: `to`, or "Report-handout.pdf"
// beside "Report.md".
std::string export_file(std::string_view path, const ExportProfile& p);

// The kinds of part that can be left out by a word.
struct ExportPart {
    const char* name;
    const char* what;
};
const std::vector<ExportPart>& export_parts();

// The text without the parts named: a word of export_parts(), "# Draft
// notes" (the section under that heading), "#private" (sections whose
// heading has the tag, and paragraphs and list items that have it),
// "[!solution]" (callouts of that kind). In `missing`: what named nothing
// there can be, or a heading that is not there.
std::string export_leave_out(std::string_view text, const std::vector<std::string>& parts, std::vector<std::string>* missing = nullptr);

// A template's text with each {{name}} that has a value filled in, once
// (what a value says is not looked into). The others stay as they are, and
// are named in `unknown`.
std::string export_fill(std::string_view text, const std::map<std::string, std::string, std::less<>>& values, std::vector<std::string>* unknown = nullptr);

// The document put into a Markdown template: the document's front matter,
// then the template's text (without its own) with {{body}} the document's,
// {{contents}} a list of links to the headings after it, and `values`. One
// with no {{body}} has the document after it.
std::string export_in_template(std::string_view text, std::string_view from, std::map<std::string, std::string, std::less<>> values, std::vector<std::string>* unknown = nullptr);

// Its headings, as export_leave_out takes them ("# Draft notes"), each once.
std::vector<std::string> export_headings(std::string_view text);
// The first heading of the first level ("" none), its text alone.
std::string export_first_heading(std::string_view text);

// A length: "2.5cm", "20 mm", "1in", "72pt", "72" (points), in points.
// False: none, or more than half a page could be.
bool export_length(std::string_view text, float* points);

}  // namespace blit
