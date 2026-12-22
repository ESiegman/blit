#pragma once
// Text in columns: lines aligned on a sign or a pattern, the carets filled
// with a sequence of numbers, a column of numbers added to, multiplied or
// summed, and Markdown tables and matrix literals edited by rows and
// columns (appcolumns.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "status.hpp"
#include "tableedit.hpp"

namespace blit {

struct ColumnNumber;

class ColumnsFeature {
public:
    ColumnsFeature(BufferAccess& docs, Status& status, InputAccess& input) : docs_(docs), status_(status), input_(input) {}
    void align(bool every);  // (every: on each match in a line, not the first alone)
    void sequence();
    void arithmetic(bool multiply);
    void sum();
    void table(const TableEdit& edit);

private:
    // The numbers chosen, with where each is in the text: those in what is
    // selected; with nothing selected, those of the table's or matrix's
    // column the cursor is in, or the one at each caret.
    struct Numbers;
    Numbers numbers_chosen();
    void align_on(const std::string& typed, bool every);
    void sequence_put(const std::string& typed);
    Doc* writable();  // the document in front if it has text to change (else null, and the user told)
    BufferAccess& docs_;
    Status& status_;
    InputAccess& input_;
};

}  // namespace blit
