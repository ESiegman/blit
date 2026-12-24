#pragma once
// The marks scripts put in a text (signs in the gutter, notes after a line,
// text between its characters, underlines; appscriptmarks.cpp): those put on
// a line once (blit.mark), and those a provider works out for the lines on
// show, asked for as they come into view (blit.marks.add). A feature of its
// own, through the parts of AppCore it takes.
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "layoutaccess.hpp"
#include "linecache.hpp"
#include "scriptaccess.hpp"
#include "scripthooks.hpp"
#include "status.hpp"

namespace blit {

struct FrameDesc;

class ScriptMarksFeature {
public:
    ScriptMarksFeature(BufferAccess& docs, FrameAccess& frame, LayoutAccess& layout, ScriptAccess& scripts, Status& status);
    ~ScriptMarksFeature();

    void draw(FrameDesc& fd);  // the marks on the lines of each view, and which lines those are
    void tick();               // the lines on show not known yet asked about, a little at a time; what came back put in place
    int wait_ms();             // until there is something to ask (-1: nothing)
    void refresh(const std::string& id, u64 doc);  // asked again ("": every provider; 0: every document)
    void closed(Doc& d);  // (before it goes)

    // The gutter: a line's sign as a cell (0: none), a number that changes
    // with them, and whose a line's sign is (false: it has none).
    u32 sign(const Doc& d, u64 line);
    u64 signs_gen();
    bool sign_of(const Doc& d, u64 line, std::string* name, i64* ns);

    // The texts between characters, for the soft wrap: where each is and its
    // columns; a number that changes with them (0: there are none).
    std::vector<std::pair<u64, u32>> puts(const Doc& d);
    u64 puts_key(const Doc& d);

    std::string dump();  // (the tests: what the lines on show have, and how many lines have been asked about)

private:
    struct Set;   // a provider's marks in a document
    struct Of;    // a document that is on show
    struct View;  // a split, as it was last drawn
    struct Said;  // an answer

    Of* of(Doc& d);
    void follow(Of& o, Doc& d);
    std::vector<LineSpan> shown(u64 doc);
    void take();
    bool due(Of& o, const Set& s, const ScriptUi::MarkSource& m, const std::vector<LineSpan>& lines, u64 now, u64* when, LineSpan* run);
    void ask(Of& o, Set& s, const ScriptUi::MarkSource& m, Doc& d, LineSpan run);
    ScriptUi* ui();

    BufferAccess& docs_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    ScriptAccess& scripts_;
    Status& status_;
    std::map<u64, std::unique_ptr<Of>> of_;  // by document
    std::map<Pane*, View> views_;
    std::vector<Said> said_;
    std::vector<u64> stops_;  // (runs nobody waits for any more)
    u64 gen_ = 0, puts_gen_ = 0;
    u64 asked_lines_ = 0, asked_runs_ = 0;
    u64 signs_doc_ = 0, signs_made_ = ~0ull;    // (what signs_ was made from)
    std::vector<std::pair<u64, u32>> signs_;    // a document's fixed signs: line, gutter cell, by line
};

}  // namespace blit
