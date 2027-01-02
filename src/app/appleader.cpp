// The command menu: \ in Normal mode (editor.leader: another key, or none;
// Space stays Vim's, and <leader> in mappings is Space) opens a menu of keys, grouped by
// mnemonic (f files, b buffers, g git, c code, r run and build, d debug,
// h hardware, s search, w windows, t terminals ...). Each key either runs a
// command or opens a group of more keys, and the menu always shows what the
// next key does, so the keys are learnt by using them. Every command blit
// has is one key away besides: \ : is the command search. (Set to the same
// key as keys.leader, the menu does not open: that key is the mappings'.)
//
// Vim's own prefixes (g, z, [, ], Ctrl-W, gr, and the operators) show the
// same kind of menu once they have waited a moment: what can follow them.
// That one only shows: the keys still go to Vim as they always did.
#include <algorithm>
#include <cstring>
#include <cctype>
#include <cmath>
#include <functional>
#include <set>
#include <span>
#include <tuple>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "addrsrc.hpp"
#include "appleader.hpp"
#include "commandcheck.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "render.hpp"
#include "scripthooks.hpp"
#include "look.hpp"
#include "paintnote.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

// One key of the menu: the keys after the leader that reach it ("gc": \\ g c,
// as typed after the menu's key), what it is called, and what it does: a group of more keys (none of
// the rest set), one of blit's commands by its name, keys for Vim, or a
// function of the menu's own.
struct Leaf {
    std::string keys;
    std::string label;
    std::string command;                // a command's name, as the command search lists it
    std::string vim;                    // or Vim keys, in Vim's notation
    std::function<void(ScriptAccess&, LeaderFeature&)> run;  // or this
    bool group() const { return command.empty() && vim.empty() && !run; }
};

// What Vim's prefixes can be followed by: a key and what it does.
struct Hint2 {
    const char* key;
    const char* what;
};

constexpr Hint2 kHintsG[] = {
    {"g", "first line"},       {"e", "end of word back"}, {"E", "end of WORD back"}, {"_", "last non-blank"},
    {"0", "row start"},        {"$", "row end"},          {"j", "down a row"},       {"k", "up a row"},
    {"d", "definition"},       {"D", "declaration"},      {"y", "type definition"},  {"r", "+language server"},
    {"O", "outline"},          {"f", "open file at cursor"}, {"x", "open link"},     {"i", "insert where left"},
    {"v", "last selection"},   {"u", "lowercase"},        {"U", "uppercase"},        {"~", "swap case"},
    {"c", "+comment"},         {"q", "format"},           {"J", "join, no spaces"},  {"p", "paste, after it"},
    {"t", "next tab"},         {"T", "previous tab"},     {";", "older change"},     {"*", "word, partial"},
    {"n", "select next match"}, {"N", "select prev match"}, {"s", "jump labels"},    {"&", ":s on every line"},
    {"S", "git: stage change"}, {"L", "git: file history"}, {"X", "run the tests"},  {"B", "flash the board"},
    {"W", "last run's waves"}, {"C", "reconnect servers"}, {"1", "pinned file 1"},   {"2", "pinned file 2"},
    {"3", "pinned file 3"},    {"4", "pinned file 4"},    {")", "swap with next item"}, {"(", "swap with previous"},
    {"|", "split / join list"},
};
constexpr Hint2 kHintsGr[] = {
    {"r", "references"}, {"n", "rename"}, {"a", "code actions"}, {"i", "implementation"}, {"t", "type definition"},
};
constexpr Hint2 kHintsZ[] = {
    {"z", "line to middle"}, {"t", "line to top"}, {"b", "line to bottom"}, {"c", "close fold"},
    {"o", "open fold"},      {"a", "toggle fold"}, {"M", "close all folds"}, {"R", "open all folds"},
    {"q", "carets by motion"},
};
constexpr Hint2 kHintsBracket[] = {
    {"d", "diagnostic"}, {"D", "first/last diagnostic"}, {"c", "git change"}, {"b", "buffer"},
    {"B", "first/last buffer"}, {"m", "function start"}, {"M", "function end"}, {"(", "unmatched ("},
    {"{", "unmatched {"}, {"[", "section"}, {"]", "section end"}, {"C", "caret"},
};
constexpr Hint2 kHintsWindow[] = {
    {"h", "go left"}, {"j", "go down"}, {"k", "go up"}, {"l", "go right"}, {"w", "next window"},
    {"v", "split right"}, {"s", "split below"}, {"n", "new, below"}, {"c", "close"}, {"q", "close"},
    {">", "wider"}, {"<", "narrower"}, {"+", "taller"}, {"-", "shorter"},
    {"=", "same size"}, {"o", "close the others"}, {"u", "undo layout"}, {"U", "redo layout"}, {"m", "maximize / back"}, {"a", "lock size"},
};
constexpr Hint2 kHintsOperator[] = {
    {"w", "word"}, {"e", "end of word"}, {"b", "word back"}, {"$", "to line end"}, {"0", "to line start"},
    {"iw", "inner word"}, {"aw", "a word"}, {"i(", "inside ( )"}, {"i{", "inside { }"}, {"i\"", "inside quotes"},
    {"ip", "inner paragraph"}, {"if", "function (inner)"}, {"af", "a function"}, {"ic", "class (inner)"},
    {"t", "till char"}, {"f", "to char"}, {"G", "to last line"}, {"gg", "to first line"}, {"j", "this and next line"},
};

bool g_notes = false;  // (LeaderFeature::for_notes)

// The Notes window's: what is done most with notes a key each at the top,
// the groups and the item that had those keys on their capitals (none is
// taken there), and without the groups it has nothing of.
void tree_for_notes(std::vector<Leaf>& t) {
    std::erase_if(t, [](const Leaf& l) { return LeaderFeature::kNotInNotes.contains(l.keys[0]); });
    static constexpr std::pair<char, char> moved[] = {{'f', 'F'}, {'l', 'L'}, {'d', 'D'}, {'n', 'J'}};
    for (Leaf& l : t)
        for (const auto& [from, to] : moved)
            if (l.keys[0] == from) {
                l.keys[0] = to;
                break;
            }
    const Leaf top[] = {{"n", "new note\xE2\x80\xA6", "New note\xE2\x80\xA6", {}, nullptr},
                        {"l", "link to a note\xE2\x80\xA6", "Insert a link to a note\xE2\x80\xA6", {}, nullptr},
                        {"d", "today's note", "Open today's note", {}, nullptr},
                        {"[", "daily note before", "Open the daily note before", {}, nullptr},
                        {"]", "daily note after", "Open the daily note after", {}, nullptr},
                        {"f", "find in notes\xE2\x80\xA6", "Find in notes\xE2\x80\xA6", {}, nullptr},
                        {"a", "open tasks\xE2\x80\xA6", "Show the open tasks in notes\xE2\x80\xA6", {}, nullptr}};
    t.insert(t.begin(), std::begin(top), std::end(top));
}

// The whole menu. (Names are the command search's: \\ : finds the rest.)
std::vector<Leaf> leader_tree() {
    std::vector<Leaf> t;
    auto group = [&](std::string keys, std::string label) { t.push_back({std::move(keys), std::move(label), {}, {}, nullptr}); };
    auto cmd = [&](std::string keys, std::string label, std::string command) { t.push_back({std::move(keys), std::move(label), std::move(command), {}, nullptr}); };
    auto vim = [&](std::string keys, std::string label, std::string v) { t.push_back({std::move(keys), std::move(label), {}, std::move(v), nullptr}); };
    auto fn = [&](std::string keys, std::string label, std::function<void(ScriptAccess&, LeaderFeature&)> run) { t.push_back({std::move(keys), std::move(label), {}, {}, std::move(run)}); };

    // The top: what is done most, a key each.
    cmd(" ", "find file", "Go to file");
    fn(",", "tabs", [](ScriptAccess&, LeaderFeature& f) { f.buffers(); });
    cmd("/", "grep project", "Search in files");
    cmd(":", "all commands", "Command search");
    cmd("?", "keys \xE2\x86\x92 command", "Command search: find by keys");
    cmd(".", "new file", "New file");
    cmd("e", "files", "Show Files");
    cmd("-", "split below", "Split below");
    cmd("|", "split right", "Split to the right");
    for (char n = '1'; n <= '4'; ++n) cmd(std::string(1, n), std::string("pinned file ") + n, std::string("Go to pinned file ") + n);
    cmd("l", "go to line\xE2\x80\xA6", "Go to line\xE2\x80\xA6");

    group("f", "file");
    cmd("fn", "new file", "New file");
    cmd("fo", "open file\xE2\x80\xA6", "Open a file\xE2\x80\xA6");
    cmd("fO", "open folder\xE2\x80\xA6", "Open a folder\xE2\x80\xA6");
    cmd("fA", "add folder to session\xE2\x80\xA6", "Add a folder beside the project\xE2\x80\xA6");
    cmd("fD", "remove folder from session\xE2\x80\xA6", "Remove a folder added beside the project\xE2\x80\xA6");
    cmd("fW", "folder in new window\xE2\x80\xA6", "Open a folder in a new window\xE2\x80\xA6");
    cmd("fm", "folder on this machine\xE2\x80\xA6", "Open a folder on this machine\xE2\x80\xA6");
    cmd("ff", "find file", "Go to file");
    cmd("fs", "save", "Save");
    cmd("fS", "save as\xE2\x80\xA6", "Save as\xE2\x80\xA6");
    cmd("fR", "save as root", "Save with sudo");
    cmd("fw", "save all", "Save all");
    cmd("fp", "new project\xE2\x80\xA6", "New project\xE2\x80\xA6");
    cmd("f+", "clone repository\xE2\x80\xA6", "Git: Clone a repository\xE2\x80\xA6");
    cmd("fP", "pin / unpin", "Pin this file (or unpin it)");
    cmd("fb", "edit pinned files", "Edit the pinned files");
    cmd("fh", "local history", "Show the file's local history");
    cmd("fu", "undo tree", "Show the undo tree");
    cmd("fX", "open as hex", "Open the file as hex");
    cmd("fG", "open as audio\xE2\x80\xA6", "Open a file as audio\xE2\x80\xA6");
    cmd("fE", "encoding\xE2\x80\xA6", "Change the encoding\xE2\x80\xA6");
    cmd("fl", "line endings\xE2\x80\xA6", "Change the line endings\xE2\x80\xA6");
    cmd("f-", "line ends all LF", "Make the line ends LF");
    cmd("f=", "line ends all CRLF", "Make the line ends CRLF");
    cmd("f.", "scratch tab", "New scratch tab");
    cmd("fd", "diff with disk", "Compare with disk");
    cmd("f!", "revert to disk", "Revert to disk");
    group("f'", "recovered text");
    cmd("f'r", "review it", "Review the recovered text");
    cmd("f'y", "accept this change", "Accept this recovered change");
    cmd("f'n", "discard this change", "Discard this recovered change");
    cmd("f'a", "accept every change", "Accept every recovered change");
    cmd("f'd", "discard every change", "Discard every recovered change");
    cmd("f'u", "undo the last", "Undo the last recovered change");
    cmd("f'b", "bring back discarded\xE2\x80\xA6", "Bring back discarded text\xE2\x80\xA6");
    cmd("fZ", "refresh script's document", "Refresh the document a script provides");
    cmd("fe", "edit folder (dired)", "Edit the folder as text");
    cmd("fc", "init.lua", "Open init.lua");
    cmd("f,", "settings", "Settings");
    cmd("ft", "theme\xE2\x80\xA6", "Choose a theme\xE2\x80\xA6");
    group("fY", "settings' overrides / profiles");
    cmd("fYo", "overrides.conf", "Open the settings screen's overrides (overrides.conf)");
    cmd("fYp", "active profiles", "Show active profiles");
    cmd("fYs", "save look as profile\xE2\x80\xA6", "Save this look as a profile\xE2\x80\xA6");
    cmd("fYm", "this machine's settings", "Open this machine's own settings (machines/NAME.lua)");
    cmd("fYt", "start temporary session", "Start a temporary session");
    cmd("fYe", "end temporary session", "End the temporary session");
    cmd("fYw", "what each file set up", "Show what each file set up");
    cmd("fx", "hex compare\xE2\x80\xA6", "Compare the bytes with another file\xE2\x80\xA6");
    cmd("fF", "compare folders\xE2\x80\xA6", "Compare two folders\xE2\x80\xA6");
    cmd("fr", "reveal in file manager", "Reveal in the file manager");
    cmd("f>", "open with system's app", "Open with the system's app");
    group("f:", "path and name");
    cmd("f:p", "copy path", "Copy the file's path");
    cmd("f:r", "copy path in project", "Copy the file's path in the project");
    cmd("f:l", "copy path:line", "Copy the file's path and line");
    cmd("f:d", "duplicate", "Duplicate the file");
    cmd("f:n", "rename\xE2\x80\xA6", "Rename the file\xE2\x80\xA6");
    cmd("fL", "private settings", "Open the project's private settings (.blit/local.lua)");
    cmd("f*", "project's settings files\xE2\x80\xA6", "Open a project settings file\xE2\x80\xA6");
    cmd("fT", "trust folder", "Trust this folder");
    cmd("fy", "stop trusting folder", "Stop trusting this folder");
    cmd("fa", "extract archive to\xE2\x80\xA6", "Extract the archive chosen in Files to\xE2\x80\xA6");
    group("fU", "updates of blit");
    cmd("fUu", "check for updates", "Check for updates");
    cmd("fUs", "skip this update", "Skip this update");
    cmd("fUb", "go back to the one before", "Go back to the blit before");
    cmd("fv", "allow editing vendored", "Allow editing this vendored file");
    cmd("fg", "install grammar", "Install the grammar for this file's language");
    cmd("fi", "install a program\xE2\x80\xA6", "Install a missing program\xE2\x80\xA6");
    cmd("fN", "PDF: go to page\xE2\x80\xA6", "Go to page\xE2\x80\xA6");
    cmd("fq", "query database", "Query this database in a buffer");
    group("fQ", "SQL");
    cmd("fQd", "query a database\xE2\x80\xA6", "Query a database\xE2\x80\xA6");
    cmd("fQs", "run statement", "Run the SQL statement");
    cmd("fQf", "run file", "Run the SQL file");
    cmd("fQx", "stop", "Stop the SQL that runs");
    cmd("fj", "JSON as a tree", "Show as a tree");
    cmd("fJ", "bytes as messages\xE2\x80\xA6", "Read the bytes as messages\xE2\x80\xA6");
    cmd("fC", "compare with file\xE2\x80\xA6", "Compare with another file\xE2\x80\xA6");
    cmd("fH", "hex: go to offset\xE2\x80\xA6", "Go to an offset in the hex view\xE2\x80\xA6");
    group("f/", "bytes in the hex view");
    cmd("f//", "find bytes\xE2\x80\xA6", "Find bytes in the hex view\xE2\x80\xA6");
    cmd("f/n", "the next", "Find the next bytes in the hex view");
    cmd("f/p", "the one before", "Find the previous bytes in the hex view");
    cmd("f/s", "swap byte order", "Swap the byte order the bytes are read in");
    cmd("fV", "CSV as table / text", "Show the CSV or TSV file as a table, or as text");
    cmd("f;", "copy picture", "Copy the picture");
    cmd("fI", "compare picture\xE2\x80\xA6", "Compare the picture with another\xE2\x80\xA6");
    cmd("fM", "compare image\xE2\x80\xA6", "Compare the firmware image with another build\xE2\x80\xA6");
    cmd("fB", "blit on the PATH", "Put the blit command on the PATH");
    cmd("fk", "copy here\xE2\x80\xA6", "Save a copy on this machine\xE2\x80\xA6");
    cmd("fK", "copy elsewhere\xE2\x80\xA6", "Save a copy on another machine\xE2\x80\xA6");
    cmd("fz", "TODOs", "Show the TODOs");

    group("E", "edit");
    cmd("Et", "comment / uncomment", "Comment or uncomment the lines");
    cmd("Eu", "undo", "Undo");
    cmd("Er", "redo", "Redo");
    cmd("EU", "undo here only", "Undo in the selection only (later edits elsewhere kept)");
    cmd("EF", "undo change to files", "Undo the last change to files");
    cmd("Ed", "redo change to files", "Redo the last change to files");
    cmd("El", "changes to files", "Show the changes to files");
    cmd("Ex", "cut", "Cut");
    cmd("Ec", "copy", "Copy");
    cmd("Ep", "paste", "Paste");
    cmd("Em", "paste as Markdown", "Paste as Markdown");
    cmd("EP", "paste copy before", "Paste the copy before, in its place");
    cmd("EV", "paste copy after", "Paste the copy after, in its place");
    cmd("E@", "edit a macro\xE2\x80\xA6", "Edit a macro\xE2\x80\xA6");
    cmd("Ea", "select all", "Select all");
    cmd("Ee", "expand selection", "Expand the selection");
    cmd("EE", "shrink selection", "Shrink the selection");
    cmd("Ek", "move lines up", "Move the lines up");
    cmd("Ej", "move lines down", "Move the lines down");
    cmd("ED", "delete lines", "Delete the lines");
    cmd("EK", "copy lines up", "Copy the lines up");
    cmd("EJ", "copy lines down", "Copy the lines down");
    cmd("En", "caret on next match", "Add the next match to the carets");
    cmd("EN", "skip this match", "Skip this match for the next");
    cmd("EA", "carets on every match", "Add carets to every match");
    cmd("Eb", "take back last caret", "Take back the last caret added");
    cmd("E$", "caret at each line end", "Add a caret at the end of each line selected");
    cmd("EO", "caret on line above", "Add a caret on the line above");
    cmd("Eo", "caret on line below", "Add a caret on the line below");
    cmd("E/", "select pattern matches\xE2\x80\xA6", "Select each match of a pattern\xE2\x80\xA6");
    cmd("ES", "split selection\xE2\x80\xA6", "Split the selection by a pattern\xE2\x80\xA6");
    cmd("E=", "line carets up", "Line the carets up");
    cmd("E:", "align lines on\xE2\x80\xA6", "Align the lines on\xE2\x80\xA6");
    cmd("E;", "align on every\xE2\x80\xA6", "Align the lines on every match of\xE2\x80\xA6");
    cmd("ET", "transform text\xE2\x80\xA6", "Transform the text\xE2\x80\xA6");
    cmd("E~", "name's case", "Change the name's case (snake, camel, Pascal, kebab, upper)");
    cmd("E1", "leave one caret", "Leave one caret");
    cmd("E[", "fold block", "Fold the block at the cursor");
    cmd("E]", "unfold block", "Unfold the block at the cursor");
    cmd("EM", "fold every block", "Fold every block");
    cmd("ER", "unfold every block", "Unfold every block");
    cmd("EI", "fold #ifdef branches", "Fold or unfold every #ifdef branch");
    cmd("EC", "fold comments", "Fold or unfold every comment");
    cmd("EB", "fold function bodies", "Fold or unfold every function body");
    cmd("E)", "swap with next", "Swap with the next argument, item or statement");
    cmd("E(", "swap with previous", "Swap with the previous argument, item or statement");
    cmd("E,", "split / join list", "Split the list onto a line each, or join it");
    cmd("E{", "surround with block", "Surround the lines with a block (begin and end, braces)");
    cmd("E}", "remove block", "Remove the block around the cursor, keeping its lines");
    cmd("E\"", "make f-string", "Make an f-string of the string or word");

    group("E#", "numbers");
    cmd("E#f", "fill carets with sequence\xE2\x80\xA6", "Fill the carets with a sequence\xE2\x80\xA6");
    cmd("E#+", "add to each\xE2\x80\xA6", "Add to the numbers selected\xE2\x80\xA6");
    cmd("E#*", "multiply each\xE2\x80\xA6", "Multiply the numbers selected\xE2\x80\xA6");
    cmd("E#s", "sum", "Sum the numbers selected");
    cmd("E#g", "generate table / data\xE2\x80\xA6", "Generate a table or test data\xE2\x80\xA6");
    cmd("E#r", "generate again", "Generate the file's data again");

    group("Es", "symbols and colours");
    cmd("Ess", "any\xE2\x80\xA6", "Insert a symbol by name\xE2\x80\xA6");
    cmd("Esm", "math\xE2\x80\xA6", "Insert a math symbol by name\xE2\x80\xA6");
    cmd("Esi", "Nerd Font icon\xE2\x80\xA6", "Insert a Nerd Font icon by name\xE2\x80\xA6");
    cmd("Esc", "pick a colour\xE2\x80\xA6", "Pick a colour\xE2\x80\xA6");

    group("E|", "table / matrix");
    cmd("E|h", "column left", "Move the table's column left");
    cmd("E|l", "column right", "Move the table's column right");
    cmd("E|k", "row up", "Move the table's row up");
    cmd("E|j", "row down", "Move the table's row down");
    cmd("E|H", "new column left", "Insert a table column on the left");
    cmd("E|L", "new column right", "Insert a table column on the right");
    cmd("E|K", "new row above", "Insert a table row above");
    cmd("E|J", "new row below", "Insert a table row below");
    cmd("E|c", "delete column", "Delete the table's column");
    cmd("E|r", "delete row", "Delete the table's row");

    group("E>", "pipe selection to");
    cmd("E>>", "pick\xE2\x80\xA6", "Pipe the selection to\xE2\x80\xA6");
    cmd("E>|", "pipeline, step by step", "Build a pipeline step by step");
    cmd("E>r", "run pipeline's step", "Run the pipeline's next step");
    cmd("E>a", "run pipeline again", "Run the pipeline again from its start");
    cmd("E>o", "step's whole output", "Show the pipeline step's whole output");
    cmd("E>x", "stop pipeline", "Stop the pipeline's step");
    cmd("E>t", "terminal", "Send the lines to the terminal");
    cmd("E>p", "plot numbers", "Plot the selected numbers");
    cmd("E>s", "struct decoder\xE2\x80\xA6", "Decode the selected bytes as a C struct\xE2\x80\xA6");
    cmd("E>y", "python scratch", "Send the selection to a Python scratch tab");
    cmd("E>m", "matlab scratch", "Send the selection to a MATLAB scratch tab");
    cmd("E>c", "diff with clipboard", "Compare the selection with the clipboard");
    cmd("E>f", "file vs clipboard", "Compare the file with the clipboard");
    cmd("E>v", "mark for diff", "Mark the selection to compare");
    cmd("E>d", "diff with marked", "Compare the selection with the one marked");

    group("b", "tab");
    fn("bb", "pick tab", [](ScriptAccess&, LeaderFeature& f) { f.buffers(); });
    cmd("bd", "close tab", "Close the tab");
    cmd("bc", "close the others", "Close the other tabs");
    cmd("bx", "close all", "Close all tabs");
    cmd("bu", "reopen closed", "Reopen the closed tab");
    cmd("bn", "next", "Go to the next tab");
    cmd("bp", "previous", "Go to the previous tab");
    cmd("bl", "last", "Go to the last tab");
    for (char n = '1'; n <= '8'; ++n) cmd(std::string("b") + n, std::string("tab ") + n, std::string("Go to tab ") + n);
    vim("ba", "alternate", "<C-^>");
    cmd("bH", "move left", "Move the tab left");
    cmd("bL", "move right", "Move the tab right");
    cmd("bw", "wrap on/off", "Soft wrap (on or off)");
    cmd("bo", "go back", "Go back");
    cmd("bi", "go forward", "Go forward");
    group("bW", "branch's working set");
    cmd("bWg", "go to a place\xE2\x80\xA6", "Git: Go to a place in this branch's working set\xE2\x80\xA6");
    cmd("bWn", "narrow the tree", "Git: Narrow the tree to this branch's working set (on or off)");
    cmd("bWf", "forget", "Git: Forget this branch's working set");

    group("g", "git");
    cmd("gg", "status", "Show Git");
    cmd("gc", "commit", "Git: Commit");
    cmd("gC", "amend", "Git: Amend the last commit");
    cmd("gp", "push", "Git: Push");
    cmd("gP", "pull", "Git: Pull");
    cmd("gf", "fetch", "Git: Fetch");
    cmd("gs", "stage hunk", "Git: Stage the change at the cursor");
    cmd("gu", "unstage hunk", "Git: Unstage the change at the cursor");
    cmd("gr", "revert hunk", "Git: Revert the change at the cursor");
    cmd("gA", "stage all", "Git: Stage all");
    cmd("go", "hunk's old text", "Git: Show the old text of the change at the cursor");
    cmd("g]", "next hunk", "Git: Go to the next change");
    cmd("g[", "previous hunk", "Git: Go to the change before");
    cmd("gb", "blame", "Show or hide who changed each line (git blame)");
    cmd("gB", "switch branch\xE2\x80\xA6", "Git: Switch branch\xE2\x80\xA6");
    cmd("gn", "new branch\xE2\x80\xA6", "Git: New branch\xE2\x80\xA6");
    cmd("gl", "log, all branches", "Git: History of all branches");
    cmd("gh", "file history", "Git: The file's history");
    cmd("gH", "lines' history", "Git: The history of the lines chosen");
    cmd("gy", "copy link to lines", "Git: Copy a link to the lines on the server");
    cmd("gL", "reflog\xE2\x80\xA6", "Git: Where HEAD has been (reflog)\xE2\x80\xA6");
    cmd("gU", "undo last git action", "Git: Undo the last git action");
    cmd("gF", "fixup commit\xE2\x80\xA6", "Git: Fix up a commit with what is staged\xE2\x80\xA6");
    cmd("ga", "autosquash", "Git: Squash the fixups into their commits (autosquash)");
    cmd("g+", "absorb staged into commits\xE2\x80\xA6", "Git: Absorb staged fixes into their commits\xE2\x80\xA6");
    cmd("g=", "compare branch versions\xE2\x80\xA6", "Git: Compare two versions of the branch, commit by commit\xE2\x80\xA6");
    group("g2", "two versions, built");
    cmd("g2b", "build and test\xE2\x80\xA6", "Git: Build and test two versions in copies\xE2\x80\xA6");
    cmd("g2s", "show kept\xE2\x80\xA6", "Git: Show the versions built in copies\xE2\x80\xA6");
    cmd("gO", "patches out\xE2\x80\xA6", "Git: Save commits as patches\xE2\x80\xA6");
    cmd("gI", "apply patch\xE2\x80\xA6", "Git: Apply a patch or a mailbox\xE2\x80\xA6");
    cmd("gd", "diff project", "Git: Show all the changes");
    cmd("gD", "diff file with\xE2\x80\xA6", "Git: Compare the file with\xE2\x80\xA6");
    cmd("gm", "merge conflicts", "Git: Merge the file's conflicts");
    cmd("gM", "merge branch\xE2\x80\xA6", "Git: Merge another branch\xE2\x80\xA6");
    cmd("gz", "stash", "Git: Stash");
    cmd("gZ", "pop stash", "Git: Pop the latest stash");
    group("g$", "stashes");
    cmd("g$u", "stash with new files", "Git: Stash including new files");
    cmd("g$k", "stash, keep staged", "Git: Stash, keeping what is staged");
    cmd("g$a", "apply\xE2\x80\xA6", "Git: Apply a stash\xE2\x80\xA6");
    cmd("g$p", "pop\xE2\x80\xA6", "Git: Pop a stash\xE2\x80\xA6");
    cmd("g$d", "drop\xE2\x80\xA6", "Git: Drop a stash\xE2\x80\xA6");
    cmd("g$s", "show\xE2\x80\xA6", "Git: Show a stash\xE2\x80\xA6");
    group("g-", "force / undo");
    cmd("g-p", "force push (with lease)", "Git: Force push (with lease)");
    cmd("g-u", "unstage all", "Git: Unstage all");
    cmd("g-x", "discard the file's changes", "Git: Discard the file's changes");
    cmd("g-a", "abort merge / rebase / pick", "Git: Abort the merge, rebase or cherry-pick");
    cmd("g-r", "revert a commit\xE2\x80\xA6", "Git: Revert a commit\xE2\x80\xA6");
    cmd("g-s", "skip the stopped commit", "Git: Skip the commit the rebase stopped at");
    cmd("g-b", "delete a branch\xE2\x80\xA6", "Git: Delete a branch\xE2\x80\xA6");
    cmd("gR", "rebase -i onto\xE2\x80\xA6", "Git: Rebase interactively onto\xE2\x80\xA6");
    cmd("g/", "search history\xE2\x80\xA6", "Git: Search the history\xE2\x80\xA6");
    cmd("g!", "scan for secrets", "Git: Scan the changes for secrets");
    cmd("g.", "blit's configuration", "Git: Is blit's configuration committed and pushed?");
    cmd("gS", "pickaxe (added / removed)\xE2\x80\xA6", "Git: Commits that added or removed text\xE2\x80\xA6");
    cmd("gX", "pickaxe (regex)\xE2\x80\xA6", "Git: Commits whose changes match a regular expression\xE2\x80\xA6");
    cmd("gx", "grep at revision\xE2\x80\xA6", "Git: Search in files at a revision\xE2\x80\xA6");
    cmd("gt", "tag\xE2\x80\xA6", "Git: New tag\xE2\x80\xA6");
    cmd("gw", "worktree\xE2\x80\xA6", "Git: New worktree\xE2\x80\xA6");
    cmd("gk", "hook's fixes, commit", "Git: Re-stage the hook's fixes and commit again");
    group("gG", "github / gitlab");
    cmd("gi", "cherry-pick\xE2\x80\xA6", "Git: Cherry-pick a commit\xE2\x80\xA6");
    cmd("gE", "rebase onto branch\xE2\x80\xA6", "Git: Rebase onto branch\xE2\x80\xA6");
    cmd("ge", "continue rebase / pick", "Git: Continue the rebase or cherry-pick");
    cmd("gT", "update submodules", "Git: Update the submodules");
    cmd("gj", "compare project with\xE2\x80\xA6", "Git: Compare the project with\xE2\x80\xA6");
    cmd("g^", "browse a commit\xE2\x80\xA6", "Git: Browse the files of a commit\xE2\x80\xA6");
    cmd("gJ", "compare branch with\xE2\x80\xA6", "Git: Compare the branch with\xE2\x80\xA6");
    cmd("gW", "line's commit", "Git: Show the commit of the line");
    cmd("gN", "blame line's parent", "Git: Blame the line's commit's parent");
    cmd("gV", "diffs: two columns / one", "Git: Diffs in two columns or one");
    cmd("g~", "edit hunk, then stage", "Git: Edit the hunk, then stage it");
    cmd("g|", "merge's common ancestor", "Git: Show or hide the merge's common ancestor");
    cmd("gQ", "resolve simple conflicts", "Git: Resolve the simple conflicts");
    cmd("g<", "merge: all theirs", "Git: Take all theirs in the merge");
    cmd("g>", "merge: all yours", "Git: Take all yours in the merge");
    cmd("gY", "stop applying mailbox", "Git: Stop applying the mailbox (am --abort)");
    group("gK", "git lfs");
    cmd("gKs", "files and locks", "Show the Git LFS files and locks");
    cmd("gKf", "fetch the file", "Fetch the Git LFS file");
    cmd("gKF", "fetch all files", "Fetch the Git LFS files");
    cmd("gKl", "lock the file", "Lock the file (Git LFS)");
    cmd("gKu", "unlock the file", "Unlock the file (Git LFS)");
    cmd("gGg", "GitLab merge requests", "Show the merge requests (GitLab)");
    cmd("gGP", "GitLab pipelines", "Show the pipelines (GitLab)");
    group("gv", "bisect");
    cmd("gvs", "start", "Git: Bisect: start");
    cmd("gvg", "good", "Git: Bisect: the commit checked out is good");
    cmd("gvb", "bad", "Git: Bisect: the commit checked out is bad");
    cmd("gvk", "skip", "Git: Bisect: skip the commit checked out");
    cmd("gvr", "run\xE2\x80\xA6", "Git: Bisect: run a task or a command\xE2\x80\xA6");
    cmd("gve", "end", "Git: Bisect: end");
    group("g@", "jujutsu");
    cmd("g@d", "describe the change", "Jujutsu: Describe the change");
    cmd("g@n", "new change", "Jujutsu: New change");
    cmd("g@N", "new change on\xE2\x80\xA6", "Jujutsu: New change on\xE2\x80\xA6");
    cmd("g@e", "edit a change\xE2\x80\xA6", "Jujutsu: Edit a change\xE2\x80\xA6");
    cmd("g@s", "squash into the parent", "Jujutsu: Squash the change into its parent");
    cmd("g@r", "rebase onto\xE2\x80\xA6", "Jujutsu: Rebase the change onto\xE2\x80\xA6");
    cmd("g@x", "abandon a change\xE2\x80\xA6", "Jujutsu: Abandon a change\xE2\x80\xA6");
    cmd("g@u", "undo", "Jujutsu: Undo");
    cmd("g@U", "redo", "Jujutsu: Redo");
    cmd("g@b", "move the bookmark here", "Jujutsu: Move the bookmark here");
    cmd("g@p", "push as a new bookmark", "Jujutsu: Push the change as a new bookmark");
    cmd("g@P", "push deleted bookmarks", "Jujutsu: Push the bookmarks deleted here");
    cmd("gq", "compare by syntax\xE2\x80\xA6", "Git: Compare the file by its syntax with a commit\xE2\x80\xA6");
    cmd("gGv", "review in call order\xE2\x80\xA6", "Git: Review the changes in call order\xE2\x80\xA6");
    cmd("gGV", "mark reviewed\xE2\x80\xA6", "Git: Mark a function of the review as reviewed (on or off)\xE2\x80\xA6");
    cmd("gGi", "issues", "Git: Issues\xE2\x80\xA6");
    cmd("gGn", "new issue", "Git: New issue\xE2\x80\xA6");
    cmd("gGp", "pull requests", "Git: Pull requests\xE2\x80\xA6");
    cmd("gGN", "PR by number\xE2\x80\xA6", "Git: Open a pull request by number\xE2\x80\xA6");
    cmd("gGc", "create PR", "Git: Make a pull request of this branch\xE2\x80\xA6");
    cmd("gGr", "CI runs", "CI: Show the runs");
    cmd("gGw", "check workflows (actionlint)", "CI: Check the workflows (actionlint)");
    cmd("gGj", "run a job here (act)\xE2\x80\xA6", "CI: Run a workflow's job here (act)\xE2\x80\xA6");
    cmd("gGf", "failed CI logs", "Git: Read the failed CI jobs' logs into Problems");
    cmd("gGC", "comment on issue\xE2\x80\xA6", "Git: Comment on the issue\xE2\x80\xA6");
    cmd("gGx", "close issue\xE2\x80\xA6", "Git: Close the issue\xE2\x80\xA6");
    cmd("gGo", "reopen issue", "Git: Open the issue again");
    cmd("gGm", "comment on PR\xE2\x80\xA6", "Git: Comment on the pull request\xE2\x80\xA6");
    cmd("gGa", "approve PR", "Git: Approve the pull request");
    cmd("gGq", "ask for changes\xE2\x80\xA6", "Git: Ask for changes to the pull request\xE2\x80\xA6");
    cmd("gGM", "merge PR\xE2\x80\xA6", "Git: Merge the pull request\xE2\x80\xA6");
    cmd("gGl", "line comment (review)\xE2\x80\xA6", "Git: Add a line comment to the pending review\xE2\x80\xA6");
    cmd("gGs", "send review\xE2\x80\xA6", "Git: Send the pending review\xE2\x80\xA6");
    cmd("gGR", "re-run failed CI jobs", "Run the CI run's failed jobs again");
    cmd("gGX", "cancel CI run", "CI: Cancel the run");
    cmd("gGI", "closed issues", "Git: Closed issues\xE2\x80\xA6");
    cmd("gG#", "issue by number\xE2\x80\xA6", "Git: Open an issue by number\xE2\x80\xA6");
    cmd("gGb", "PR in the browser", "Git: Open the pull request in the browser");
    cmd("gGB", "issue in the browser", "Git: Open the issue in the browser");
    cmd("gGu", "CI run in the browser", "CI: Open the run in the browser");
    cmd("gGO", "remotes", "Git: Remotes\xE2\x80\xA6");
    cmd("gGA", "add a remote\xE2\x80\xA6", "Git: Add a remote\xE2\x80\xA6");
    cmd("gGe", "send patches by mail\xE2\x80\xA6", "Git: Send patches by mail\xE2\x80\xA6");

    group("c", "code");
    cmd("ca", "code action", "Fixes and refactorings here (code actions)");
    cmd("cr", "rename", "Rename the symbol\xE2\x80\xA6");
    cmd("cf", "format", "Format the file, or the selected lines");
    cmd("cF", "format changed", "Format the lines changed since the last commit");
    cmd("cd", "definition", "Go to the definition");
    cmd("cD", "declaration", "Go to the declaration");
    cmd("ci", "implementation", "Go to the implementation");
    cmd("ct", "type definition", "Go to the type definition");
    cmd("cR", "references", "Find references");
    cmd("cp", "peek definition", "Peek the definition");
    cmd("ch", "header \xE2\x86\x94 source", "Switch between header and source");
    cmd("cT", "test / binding file\xE2\x80\xA6", "Go to the test, header or binding file\xE2\x80\xA6");
    cmd("cP", "Python name (bindings)", "Find the Python name of this C++");
    cmd("ck", "hover", "Show what this is");
    cmd("co", "outline", "Show the file's outline");
    cmd("cs", "project symbols", "Go to a symbol in the project");
    cmd("cc", "calls in", "Show the calls to this function");
    cmd("cC", "calls out", "Show the calls from this function");
    cmd("cm", "assembly", "Show the assembly beside the file");
    cmd("cE", "preprocessed", "Show the file preprocessed beside it");
    cmd("cI", "compiler's IR\xE2\x80\xA6", "Show the compiler's IR beside the file\xE2\x80\xA6");
    cmd("c3", "source, IR, assembly", "Show the source, its IR and its assembly side by side");
    cmd("cY", "syntax tree\xE2\x80\xA6", "Show the compiler's syntax tree beside the file\xE2\x80\xA6");
    group("cZ", "graphs of the IR");
    cmd("cZf", "control flow", "Show the function's control-flow graph");
    cmd("cZd", "dominator tree", "Show the function's dominator tree");
    cmd("cZc", "call graph", "Show the file's call graph");
    cmd("cA", "static analyzer", "Run the static analyzer on the file");
    cmd("cn", "snippet\xE2\x80\xA6", "Insert a snippet\xE2\x80\xA6");
    cmd("cM", "doc comment", "Document the function (Doxygen, docstring or help block)");
    cmd("c=", "calculator\xE2\x80\xA6", "Calculator\xE2\x80\xA6");
    cmd("c+", "add a calculation\xE2\x80\xA6", "Add a calculation (divider, filter, trace, power)\xE2\x80\xA6");
    cmd("c.", "answer into the code\xE2\x80\xA6", "Put the scratchpad line's answer in the code\xE2\x80\xA6");
    cmd("cb", "number base", "Change the number's base (hex, decimal, binary, octal)");
    cmd("c#", "value, any form\xE2\x80\xA6", "Change the value here in any form\xE2\x80\xA6");
    cmd("c%", "float, bit by bit", "Show the floating-point value here bit by bit");
    cmd("cz", "fold / unfold", "Fold or unfold the block at the cursor");
    cmd("cL", "restart LSP", "Restart the language server");
    cmd("cS", "restart this file's server", "Restart this file's language server");
    cmd("cO", "organize imports", "Organize imports");
    cmd("cu", "fix all in file", "Fix all in file");
    cmd("cl", "LSP log", "Show the language server's log");
    cmd("cv", "rename, each edit shown", "Rename the symbol, showing each edit\xE2\x80\xA6");
    cmd("cV", "code action, each edit shown", "Code actions, showing each edit first\xE2\x80\xA6");
    group("cH", "header and source sync");
    cmd("cHm", "match the other side\xE2\x80\xA6", "Match the other side's signature to this one\xE2\x80\xA6");
    cmd("cHt", "match this side\xE2\x80\xA6", "Match this signature to the other side's\xE2\x80\xA6");
    cmd("cHc", "create what is missing\xE2\x80\xA6", "Create the missing declaration or definition\xE2\x80\xA6");
    cmd("cHl", "list what does not match\xE2\x80\xA6", "List the signatures that do not match\xE2\x80\xA6");
    cmd("cHg", "getters and setters\xE2\x80\xA6", "Generate getters and setters\xE2\x80\xA6");
    group("cN", "changes shown first");
    cmd("cNm", "make those ticked", "Preview: make the changes ticked");
    cmd("cNt", "tick / untick", "Preview: tick the change, or untick it");
    cmd("cNa", "tick all / none", "Preview: tick every change, or none");
    cmd("cx", "refactor\xE2\x80\xA6", "Refactor\xE2\x80\xA6");
    cmd("cw", "completions", "Show completions");
    cmd("cW", "parameters", "Show the function's parameters");
    cmd("cU", "supertypes", "Show the supertypes of this type");
    cmd("cJ", "subtypes", "Show the subtypes of this type");
    cmd("cy", "type hierarchy", "Show the type hierarchy");
    cmd("ce", "exits of the function", "Light the function's exits (on or off)");
    cmd("cg", "filter the outline\xE2\x80\xA6", "Filter the outline by kind and visibility\xE2\x80\xA6");
    group("cj", "next read, write");
    cmd("cjr", "next read", "Go to the next read of this name");
    cmd("cjR", "previous read", "Go to the previous read of this name");
    cmd("cjw", "next write", "Go to the next write of this name");
    cmd("cjW", "previous write", "Go to the previous write of this name");
    cmd("cG", "a server's log\xE2\x80\xA6", "Show a language server's log\xE2\x80\xA6");
    cmd("cK", "hover in Docs tab", "Show the hover in the Docs tab");
    cmd("cX", "server command\xE2\x80\xA6", "Run a language server command\xE2\x80\xA6");
    cmd("cB", "bit fields of the number", "Show the bit fields of the number at the cursor");
    group("c>", "compiler's passes");
    cmd("c>s", "step through them\xE2\x80\xA6", "Step through the compiler's passes\xE2\x80\xA6");
    cmd("c>n", "next that changed it", "Go to the next pass that changed something");
    cmd("c>p", "previous that changed it", "Go to the previous pass that changed something");
    cmd("c>c", "compare with\xE2\x80\xA6", "Compare the IR with another pass's\xE2\x80\xA6");
    cmd("c>/", "find a line's pass\xE2\x80\xA6", "Find the pass that added or removed a line\xE2\x80\xA6");
    cmd("c>f", "function\xE2\x80\xA6", "Choose the function whose passes are shown\xE2\x80\xA6");
    cmd("c>r", "removed lines", "Show the lines a pass removed (on or off)");
    group("cQ", "compiler definitions");
    cmd("cQg", "generated code, or back", "Go between a compiler definition and its generated code");
    cmd("cQe", "what it expands to", "Show what the compiler definition expands to");
    cmd("cQf", "find one\xE2\x80\xA6", "Go to a compiler definition\xE2\x80\xA6");
    group("c!", "specification");
    cmd("c!c", "check it", "Check the specification");
    cmd("c!w", "check with\xE2\x80\xA6", "Check the specification with\xE2\x80\xA6");
    cmd("c!s", "what was found", "Show what the specification's check found");
    cmd("c!d", "counterexample drawn", "Draw the specification's counterexample");
    cmd("c!t", "write a TLC configuration", "Write a TLC configuration for this module");
    cmd("c!r", "check a log, trace or waves", "Check a log, trace or waves against the specification");
    cmd("c!R", "choose a run to check\xE2\x80\xA6", "Choose a log, trace or waves to check against the specification\xE2\x80\xA6");
    cmd("c!m", "write a steps file", "Write a steps file for this specification");
    cmd("c!x", "stop the check", "Stop the specification's check");
    group("cq", "project shape");
    cmd("cqc", "change together", "Show the files that change together");
    cmd("cqm", "dependency matrix", "Show the dependency structure matrix");
    cmd("cqa", "check architecture", "Check the architecture against its sketch");
    cmd("cqr", "architecture rules", "Show the architecture's rules");
    cmd("cqb", "save the baseline", "Save the architecture's baseline");
    cmd("cqx", "cut the cycles", "Show what to cut to break the cycles");
    cmd("cqp", "what modules show", "Show what each module shows to the others");
    cmd("cqf", "refactors' steps", "Show the refactors");
    cmd("cqn", "plan a refactor\xE2\x80\xA6", "Plan a refactor\xE2\x80\xA6");
    cmd("cqh", "hotspot map", "Show the hotspot map");
    cmd("cqd", "check docs' references", "Check the docs' code references");
    cmd("cqg", "go to decision", "Go to the decision record named here");
    cmd("cqC", "code citing decision", "Show the code that cites this decision");
    cmd("cqs", "requirements", "Show the requirements and their tests");
    cmd("cqR", "go to requirement", "Go to the requirement named here");
    cmd("cqt", "code citing requirement", "Show the code that cites this requirement");

    group("C", "c / c++");
    cmd("Cc", "compile this file", "Compile this file");
    cmd("Cm", "compile command", "Show this file's compile command");
    cmd("Ch", "header's context\xE2\x80\xA6", "Choose the header's context\xE2\x80\xA6");
    cmd("Cd", "defines\xE2\x80\xA6", "Choose the preprocessor defines\xE2\x80\xA6");
    cmd("Ce", "expand macro", "Expand the macro here");
    cmd("Cl", "struct layout", "Show the struct's layout");
    group("Cy", "what the compiler lays out");
    cmd("Cyc", "coroutine's frame", "Show the coroutine's frame");
    cmd("Cyv", "virtual tables", "Show the class's virtual tables");
    cmd("Cye", "what exceptions add", "Show what exceptions add to each function");
    cmd("Cyd", "data layouts compared", "Plan the struct's data layout");
    cmd("Cya", "another layout\xE2\x80\xA6", "Convert the struct to another layout\xE2\x80\xA6");
    cmd("Cw", "who includes this", "Show who includes this file");
    cmd("Ct", "include tree", "Show the file's include tree");
    cmd("C#", "new #includes' cost", "Show what the new #includes cost");
    cmd("Ca", "add #include", "Add the missing #include");
    cmd("Cu", "remove unused #includes", "Remove the unused #includes");
    cmd("Co", "overload candidates", "Show the overload's candidates");
    cmd("Cf", "compiler's fix", "Apply the compiler's fix");
    cmd("Cr", "raw output line", "Show the problem's line in the build output");
    cmd("Cx", "compilers' asm\xE2\x80\xA6", "Compare compilers' assembly\xE2\x80\xA6");
    cmd("CX", "add a compiler\xE2\x80\xA6", "Add a compiler to the comparison\xE2\x80\xA6");
    cmd("CR", "remove the compiler", "Remove the compiler from the comparison");
    cmd("Cs", "undefined symbol's library", "Find the library that defines the undefined symbol");
    cmd("Ci", "inspect a binary\xE2\x80\xA6", "Inspect a binary\xE2\x80\xA6");
    cmd("C,", "inspector's tabs\xE2\x80\xA6", "Show a tab of the binary inspector\xE2\x80\xA6");
    cmd("CK", "checksums\xE2\x80\xA6", "Work out checksums\xE2\x80\xA6");
    cmd("CN", "look inside\xE2\x80\xA6", "Look inside the file\xE2\x80\xA6");
    cmd("CQ", "browse files inside\xE2\x80\xA6", "Browse the files inside an image\xE2\x80\xA6");
    cmd("CW", "parts list (SBOM)\xE2\x80\xA6", "List the parts (SBOM)\xE2\x80\xA6");
    cmd("CI", "compare sizes\xE2\x80\xA6", "Compare two builds' sizes\xE2\x80\xA6");
    cmd("CE", "ABI vs a commit\xE2\x80\xA6", "Check the ABI against an earlier commit\xE2\x80\xA6");
    cmd("CY", "ABI vs a build\xE2\x80\xA6", "Check the ABI against another build\xE2\x80\xA6");
    cmd("Ck", "CMake cache", "Show CMake's cache");
    cmd("Cv", "CMake variable", "Show the CMake variable's value");
    cmd("Cg", "generator expression", "Work out the generator expression");
    cmd("CT", "CMake targets", "Show the CMake targets and their sources");
    cmd("CD", "debug configure", "Debug the CMake configure");
    cmd("CM", "throughput (llvm-mca)", "Analyze the throughput of the selected instructions (llvm-mca)");
    cmd("CA", "add to target\xE2\x80\xA6", "Add this file to a CMake target\xE2\x80\xA6");
    cmd("rZ", "flags from Bazel", "Write compile_commands.json from Bazel");
    cmd("Cn", "Conan install", "Install the Conan dependencies");
    cmd("Cb", "struct over bytes\xE2\x80\xA6", "Lay a C struct over the bytes\xE2\x80\xA6");
    cmd("CB", "take struct off", "Take the struct off the bytes");
    cmd("Cq", "assembly options\xE2\x80\xA6", "Change the compiler's options for the assembly\xE2\x80\xA6");
    cmd("Cz", "mangled / demangled", "Show the assembly's names mangled or demangled");
    cmd("CZ", "IR's debug info", "Show the IR's debug information (on or off)");
    cmd("CS", "analyzer, project", "Run the static analyzer on the project");
    cmd("CC", "sizes vs earlier build\xE2\x80\xA6", "Compare the sizes with an earlier build\xE2\x80\xA6");
    cmd("CV", "vcpkg state", "Show vcpkg's state");
    cmd("CU", "module graph", "Show the C++ module graph");
    cmd("CO", "go to imported module", "Go to the imported module");
    cmd("CP", "PGO and BOLT", "Build with profile-guided optimization (PGO, BOLT)");
    cmd("CL", "vcpkg toolchain\xE2\x80\xA6", "Chain-load a preset's toolchain through vcpkg\xE2\x80\xA6");
    cmd("Cp", "optimisation remarks\xE2\x80\xA6", "Read the optimisation remarks\xE2\x80\xA6");
    cmd("Cj", "loops explained", "Explain the file's loops (on or off)");
    cmd("CJ", "shared cache lines", "Mark the fields threads share a cache line on (on or off)");
    cmd("CF", "fuzz a target\xE2\x80\xA6", "Fuzz a target\xE2\x80\xA6");
    cmd("CG", "debug a fuzz crash\xE2\x80\xA6", "Debug a fuzzing crash\xE2\x80\xA6");
    group("CH", "what C++ leaves unsaid");
    cmd("CHw", "written out plainly", "Show the C++ written out plainly beside the file");
    cmd("CHo", "by another compiler", "Write the C++ out as another compiler reads it");
    cmd("CHc", "why a concept failed", "Show why a concept or requires failed");

    group("r", "run / build");
    cmd("rb", "build", "Build the project");
    cmd("rH", "build the target of this file", "Build the target of the file in front");
    cmd("rB", "run the chosen task (Run button)", "Run the chosen task");
    cmd("rs", "stop", "Stop the build");
    cmd("rq", "stop a running task\xE2\x80\xA6", "Stop a running task\xE2\x80\xA6");
    cmd("rl", "build log", "Show Build");
    cmd("rA", "rerun when files change\xE2\x80\xA6", "Rerun a task when files change\xE2\x80\xA6");
    cmd("rX", "stop rerunning\xE2\x80\xA6", "Stop rerunning a task when files change\xE2\x80\xA6");
    cmd("rk", "build in a clean environment", "Build in a clean environment");
    cmd("rK", "task in a clean environment\xE2\x80\xA6", "Run a task in a clean environment\xE2\x80\xA6");
    cmd("rc", "CMake config\xE2\x80\xA6", "Choose the CMake configuration\xE2\x80\xA6");
    cmd("rY", "Spack environment\xE2\x80\xA6", "Choose the Spack environment\xE2\x80\xA6");
    cmd("re", "run configs", "Edit the run configurations");
    cmd("ra", "run with arguments\xE2\x80\xA6", "Run with arguments\xE2\x80\xA6");
    cmd("rt", "tests", "Run the tests");
    cmd("rT", "test at cursor", "Run the test at the cursor");
    cmd("rI", "tests in this file", "Run the tests in this file");
    cmd("rQ", "tests in this class", "Run the tests in this class");
    cmd("rf", "failed tests again", "Run the failed tests again");
    cmd("rg", "tests the change touches", "Run the tests the change touches");
    cmd("rm", "mutation testing", "Run mutation testing (mutmut, mull)");
    cmd("rM", "mutation report", "Show a mutation report (Stryker, mull)");
    cmd("ru", "test many times\xE2\x80\xA6", "Run the test many times\xE2\x80\xA6");
    cmd("rO", "line the test failed at", "Go to the line where the test failed");
    cmd("rF", "test failure diff", "Show the test's failure");
    group("rE", "expected files");
    cmd("rEe", "review the changed ones", "Review the changed expected files");
    cmd("rEy", "accept this change", "Accept this expected change");
    cmd("rEn", "reject this change", "Reject this expected change");
    cmd("rEa", "accept every change", "Accept every expected change");
    cmd("rEr", "reject every change", "Reject every expected change");
    cmd("rEu", "undo the last", "Undo the last expected change");
    cmd("rv", "tests + coverage", "Run the tests with coverage");
    cmd("rV", "show coverage", "Show or hide coverage");
    cmd("rx", "tests panel", "Show Tests");
    cmd("rw", "last run's waves", "Open the last run's waves");
    cmd("rr", "rescan builds", "Look for build systems again");
    cmd("rj", "submit Slurm job", "Slurm: Submit the file as a job");
    cmd("rn", "run cell (# %%)", "Run the cell (# %%)");
    cmd("rN", "run all cells", "Run all the cells");
    cmd("rJ", "JUnit report\xE2\x80\xA6", "Read test results from a JUnit report\xE2\x80\xA6");
    cmd("rS", "test on each save", "Test on each save");
    cmd("rC", "coverage from file\xE2\x80\xA6", "Load coverage from a file\xE2\x80\xA6");
    cmd("rR", "look for tests again", "Look for the tests again");
    cmd("rW", "test's waves", "Show the test's waves");
    cmd("rL", "locate the fault", "Locate the fault (each test alone, with coverage)");
    cmd("ro", "lines only this test runs\xE2\x80\xA6", "Show the lines only this test runs\xE2\x80\xA6");
    cmd("rh", "property test stats", "Show the property-based tests' statistics");
    group("rp", "property's failing case");
    cmd("rpr", "replay", "Replay the property's failing case");
    cmd("rpd", "debug", "Debug the property's failing case");
    cmd("rpe", "save as an example", "Save the failing case as an example");
    cmd("ry", "tests' fixtures", "Show the tests' fixtures");
    cmd("rz", "reduce failure\xE2\x80\xA6", "Reduce this failure\xE2\x80\xA6");
    cmd("rd", "build document (LaTeX, Typst)", "Build the document (LaTeX or Typst)");
    cmd("rP", "place in the PDF (SyncTeX)", "Show the place in the PDF (SyncTeX)");
    cmd("ri", "recent runs", "Show the recent runs");
    cmd("r/", "filter recent runs\xE2\x80\xA6", "Filter the recent runs\xE2\x80\xA6");
    cmd("r-", "clean up runs' files\xE2\x80\xA6", "Clean up the files of finished runs\xE2\x80\xA6");
    cmd("rD", "what changed", "What changed since the last commit");
    cmd("rG", "what changed since\xE2\x80\xA6", "What changed since a commit\xE2\x80\xA6");

    group("y", "python");
    cmd("yp", "packages", "Show the Python packages");
    cmd("ya", "add import's package", "Add the import's package to the project");
    cmd("yx", "remove package", "Remove the Python package");
    cmd("yu", "install as locked", "Install the locked Python packages");
    cmd("yb", "build wheel", "Build the Python package");
    cmd("yw", "wheel contents", "Show what is in the wheel");
    cmd("yf", "pytest fixture", "Go to the pytest fixture");
    cmd("ys", "strip nb outputs in git", "Strip notebook outputs in commits");
    cmd("yc", "console", "Open the Python console");
    cmd("yv", "console variables", "Show the Python console's variables");
    cmd("yo", "plot in browser", "Open the plot in the browser");
    cmd("yi", "interpreter\xE2\x80\xA6", "Choose the project's Python\xE2\x80\xA6");
    cmd("yr", "find Python again", "Find the project's Python again");
    cmd("yC", "cython annotate", "Annotate the Cython file (cython -a)");
    cmd("yA", "asyncio tasks\xE2\x80\xA6", "Show a Python program's asyncio tasks\xE2\x80\xA6");
    cmd("ye", "check environment", "Check the Python environment");
    cmd("ym", "time an import\xE2\x80\xA6", "Time a Python import\xE2\x80\xA6");
    cmd("yy", "check types", "Check the project's types");
    cmd("yI", "import graph", "Show the Python import graph");
    cmd("yt", "time each line", "Time each line of a Python program (line_profiler)");
    cmd("yT", "trace calls", "Trace a Python program's calls (VizTracer)");
    cmd("yl", "threads, interpreter lock", "Show what a Python program's threads wait for (the interpreter lock)");
    cmd("yk", "objects kept, cycles", "Show what a Python program keeps, and its reference cycles");
    cmd("yR", "regex tester\xE2\x80\xA6", "Try a regular expression (Python's re)\xE2\x80\xA6");
    cmd("yq", "quantize filter\xE2\x80\xA6", "Quantize a filter from SciPy\xE2\x80\xA6");

    group("N", "notes, documents");
    cmd("NN", "open the notes", "Open the notes");
    cmd("NO", "notes folders\xE2\x80\xA6", "Notes folders\xE2\x80\xA6");
    cmd("NA", "add a folder\xE2\x80\xA6", "Add a folder of notes\xE2\x80\xA6");
    cmd("Nn", "new note\xE2\x80\xA6", "New note\xE2\x80\xA6");
    cmd("Nf", "find in notes\xE2\x80\xA6", "Find in notes\xE2\x80\xA6");
    cmd("Nl", "link to a note\xE2\x80\xA6", "Insert a link to a note\xE2\x80\xA6");
    cmd("NT", "note from template\xE2\x80\xA6", "New note from a template\xE2\x80\xA6");
    cmd("Nd", "today's note", "Open today's note");
    cmd("N[", "daily note before", "Open the daily note before");
    cmd("N]", "daily note after", "Open the daily note after");
    cmd("Na", "open tasks\xE2\x80\xA6", "Show the open tasks in notes\xE2\x80\xA6");
    cmd("NV", "notes as a table\xE2\x80\xA6", "Show notes as a table\xE2\x80\xA6");
    cmd("NU", "outline as a table", "Show this note's outline as a table");
    cmd("NG", "tasks on a time grid", "Show the tasks on a time grid");
    cmd("Ns", "move task or section\xE2\x80\xA6", "Move the task or section to another note\xE2\x80\xA6");
    cmd("Nz", "archive task or section", "Archive the task or section");
    cmd("NB", "project board", "Show the project board");
    cmd("Nx", "tick the task", "Tick the task on this line");
    cmd("Nw", "live note editing", "Live note editing (on or off)");
    cmd("N>", "indent the list item", "Indent the list item");
    cmd("N<", "outdent the list item", "Outdent the list item");
    cmd("Nk", "move the list item up", "Move the list item up");
    cmd("Nj", "move the list item down", "Move the list item down");
    cmd("N.", "next table cell", "Go to the next table cell");
    cmd("N,", "table cell before", "Go to the table cell before");
    cmd("Nq", "review the cards", "Review the cards in notes");
    cmd("Nc", "capture a note\xE2\x80\xA6", "Capture a note\xE2\x80\xA6");
    cmd("Nm", "move comment to note\xE2\x80\xA6", "Move this comment to a note\xE2\x80\xA6");
    cmd("Ny", "copy comment to note\xE2\x80\xA6", "Copy this comment to a note\xE2\x80\xA6");
    group("NM", "note's code in files");
    cmd("NMw", "write the files", "Write the note's code to its files");
    cmd("NMb", "bring edits back", "Bring edits back to the note");
    cmd("NMg", "go to the other", "Go between the note and its source file");
    cmd("Ng", "follow the link", "Follow the link to a note");
    cmd("Np", "peek at the linked note", "Peek at the linked note");
    cmd("NL", "copy a link to the block", "Copy a link to this block");
    cmd("Nb", "links to this note", "Show the links to this note");
    cmd("No", "notes on this place", "Show the notes about this place");
    cmd("Nt", "the notes' tags", "Show the notes' tags");
    cmd("NC", "check the notes", "Check the notes for problems");
    cmd("Nu", "table of contents", "Insert or update the table of contents");
    cmd("NY", "copy a link to the heading", "Copy a link to this heading");
    cmd("Ni", "cite\xE2\x80\xA6", "Insert a citation\xE2\x80\xA6");
    cmd("Nv", "paste a picture", "Paste the picture and link it");
    cmd("NR", "embed a live result\xE2\x80\xA6", "Embed a live result\xE2\x80\xA6");
    cmd("NF", "freeze a result\xE2\x80\xA6", "Freeze a live result at a run\xE2\x80\xA6");
    cmd("NE", "edit the properties\xE2\x80\xA6", "Edit this note's properties\xE2\x80\xA6");
    cmd("NQ", "query of the notes\xE2\x80\xA6", "Insert a query of the notes\xE2\x80\xA6");
    cmd("Ne", "export to PDF", "Export to PDF");
    cmd("N5", "export to HTML", "Export to HTML");
    cmd("NX", "export as a notebook\xE2\x80\xA6", "Export the note as a Jupyter notebook\xE2\x80\xA6");
    cmd("NJ", "import a notebook\xE2\x80\xA6", "Import a Jupyter notebook as a note\xE2\x80\xA6");
    cmd("NW", "export with a profile\xE2\x80\xA6", "Export with a profile\xE2\x80\xA6");
    group("NS", "runbook's steps");
    cmd("NSs", "start or continue", "Start or continue the runbook");
    cmd("NSn", "do the next step", "Do the runbook's next step");
    cmd("NSk", "skip the step\xE2\x80\xA6", "Skip the runbook's step\xE2\x80\xA6");
    cmd("NSf", "step failed\xE2\x80\xA6", "Mark the runbook's step as failed\xE2\x80\xA6");
    cmd("Nh", "PDF passage to its note", "Save the PDF passage to its note");
    cmd("NH", "PDF passage to a note\xE2\x80\xA6", "Save the PDF passage to a note\xE2\x80\xA6");
    cmd("N2", "two PDF pages side by side", "Show two PDF pages side by side");
    cmd("NP", "pin the PDF page", "Pin the PDF page beside the others");
    cmd("Nr", "rename or move this note\xE2\x80\xA6", "Rename or move this note\xE2\x80\xA6");

    group("n", "notebook / cells");
    cmd("nn", "run cell", "Run the cell (# %%)");
    cmd("nN", "run all cells", "Run all the cells");
    cmd("ns", "run, stay", "Run the cell and stay");
    cmd("nI", "run, insert below", "Run the cell and insert one below");
    cmd("na", "run cells above", "Run the cells above");
    cmd("nb", "run cell and below", "Run the cell and those below");
    cmd("nr", "run in a kernel", "Run the cell in a kernel (# %%)");
    cmd("nB", "debug cell", "Debug the cell");
    cmd("nO", "insert above", "Insert a cell above");
    cmd("no", "insert below", "Insert a cell below");
    cmd("nd", "delete cell", "Delete the cell");
    cmd("nK", "move cell up", "Move the cell up");
    cmd("nJ", "move cell down", "Move the cell down");
    cmd("nS", "split cell", "Split the cell at the cursor");
    cmd("nm", "merge with next", "Merge the cell with the next");
    cmd("ny", "make it code", "Make the cell code");
    cmd("nM", "make it Markdown", "Make the cell Markdown");
    cmd("nj", "next cell", "Go to the next cell");
    cmd("nk", "previous cell", "Go to the previous cell");
    cmd("nG", "go to a cell\xE2\x80\xA6", "Go to a cell\xE2\x80\xA6");
    cmd("nc", "clear outputs", "Clear the cell's outputs");
    cmd("nC", "clear all outputs", "Clear all the outputs");
    cmd("nw", "outputs in browser", "Open the cell's outputs in the browser");
    cmd("nh", "save as HTML", "Save the notebook as an HTML page");
    cmd("nH", "pin output", "Pin the cell's output");
    cmd("nD", "compare with pinned", "Compare the cell's output with the pinned one");
    cmd("nX", "unpin output", "Unpin the cell's output");
    cmd("nl", "make a slider", "Make the number a slider");
    cmd("n>", "slider up", "Move the slider up");
    cmd("n<", "slider down", "Move the slider down");
    cmd("ni", "interrupt kernel", "Interrupt the kernel");
    cmd("nq", "answer input()", "Answer the cell's input()");
    cmd("nR", "restart kernel", "Restart the kernel");
    cmd("nT", "cells' time and memory", "Show each cell's time and memory");
    cmd("nL", "kernels kept running", "Show the kernels kept running");
    cmd("nv", "value at cursor", "Show the value at the cursor");
    cmd("nV", "variables", "Show the notebook's variables");
    cmd("nx", "run stale cells", "Run the stale cells");
    cmd("ng", "gather code for output", "Gather the code for this output");
    cmd("np", "projection boxes", "Show the values beside the function (projection boxes)");
    cmd("nu", "wrap in variants", "Wrap the lines in variants");
    cmd("nU", "switch variant\xE2\x80\xA6", "Switch the variant\xE2\x80\xA6");
    cmd("nW", "where file came from", "Where did this file come from?");
    cmd("nP", "plot array at cursor", "Plot the array at the cursor");
    cmd("nA", "compare live arrays\xE2\x80\xA6", "Compare two live arrays\xE2\x80\xA6");
    cmd("nE", "choose kernel\xE2\x80\xA6", "Choose the notebook's kernel\xE2\x80\xA6");
    cmd("nz", "folder of arrays (Zarr)\xE2\x80\xA6", "Open a folder of arrays (Zarr)\xE2\x80\xA6");
    cmd("nZ", "array's chunks, compression", "Show the array's chunks and compression");
    cmd("nf", "table's rows as CSV\xE2\x80\xA6", "Save the rows shown as CSV\xE2\x80\xA6");
    cmd("nF", "group table by column", "Group the table's rows by this column");
    cmd("nt", "TensorBoard logs\xE2\x80\xA6", "Open TensorBoard's logs\xE2\x80\xA6");

    group("d", "debug");
    cmd("dd", "start / continue", "Start or continue debugging");
    cmd("dq", "stop", "Stop debugging");
    cmd("dr", "restart", "Restart debugging");
    cmd("dp", "pause", "Pause the program being debugged");
    cmd("db", "breakpoint", "Add or remove a breakpoint");
    cmd("dB", "condition\xE2\x80\xA6", "Set a breakpoint's condition and hit count\xE2\x80\xA6");
    cmd("dE", "enable / disable bp", "Enable or disable the breakpoint");
    cmd("dh", "conditional bp\xE2\x80\xA6", "Add a conditional breakpoint\xE2\x80\xA6");
    cmd("de", "logpoint\xE2\x80\xA6", "Add a logpoint\xE2\x80\xA6");
    cmd("d]", "next breakpoint", "Go to the next breakpoint");
    cmd("d[", "previous breakpoint", "Go to the previous breakpoint");
    cmd("dQ", "disable / enable all", "Disable every breakpoint (or enable them)");
    cmd("dZ", "remove all bps", "Remove every breakpoint");
    cmd("df", "break at function", "Break at a function\xE2\x80\xA6");
    cmd("dn", "step over", "Step over");
    cmd("di", "step into", "Step into");
    cmd("do", "step out", "Step out");
    cmd("d>", "step a clock (RTL)", "Step to the next clock edge");
    cmd("dc", "run to cursor", "Run to the cursor");
    cmd("dj", "jump to cursor", "Jump to the cursor's line");
    cmd("dx", "evaluate\xE2\x80\xA6", "Evaluate an expression while stopped\xE2\x80\xA6");
    cmd("dC", "console", "Show the debug console");
    cmd("dv", "debug panel", "Show Debug");
    cmd("da", "disassembly", "Show the disassembly");
    cmd("dm", "memory at\xE2\x80\xA6", "Show memory at\xE2\x80\xA6");
    cmd("dw", "watch live\xE2\x80\xA6", "Watch live\xE2\x80\xA6");
    cmd("dl", "probe this (live)", "Probe this (its value beside the code while the board runs)");
    cmd("du", "remove the probes", "Remove the probes");
    cmd("dA", "attach to process", "Attach the debugger to a process\xE2\x80\xA6");
    cmd("dk", "core file\xE2\x80\xA6", "Debug a core file\xE2\x80\xA6");
    cmd("dt", "test at cursor", "Debug the test at the cursor");
    cmd("dT", "threads by stack, locks", "Show the threads by stack and their locks");
    cmd("dN", "python + native", "Debug Python and native together");
    cmd("ds", "signals", "Show the signals the debugger stops at");
    cmd("dS", "sanitizer stops", "Stop at sanitizer reports (on or off)");
    cmd("dz", "hold other threads", "Hold the other threads while stepping (on or off)");
    cmd("dV", "valgrind memcheck", "Run the program under Valgrind's memcheck");
    cmd("d*", "valgrind tool\xE2\x80\xA6", "Run the program under a Valgrind tool\xE2\x80\xA6");
    cmd("dX", "share state\xE2\x80\xA6", "Save the debug state as a bundle to share\xE2\x80\xA6");
    cmd("d<", "open a bundle\xE2\x80\xA6", "Open a debug bundle\xE2\x80\xA6");
    cmd("dF", "stop at first NaN", "Stop at the first NaN (on or off)");
    group("dR", "rr");
    cmd("dRr", "record", "Record the program with rr");
    cmd("dRp", "replay\xE2\x80\xA6", "Replay an rr recording\xE2\x80\xA6");
    cmd("dRq", "record firmware (QEMU)", "Record the firmware under QEMU");
    cmd("dRQ", "replay QEMU recording\xE2\x80\xA6", "Replay a QEMU recording\xE2\x80\xA6");
    cmd("dRd", "debug firmware (QEMU)\xE2\x80\xA6", "Debug the firmware under QEMU\xE2\x80\xA6");
    cmd("dRn", "step back", "Step back (rr)");
    cmd("dRi", "step back into", "Step back into (rr)");
    cmd("dRo", "step back out", "Step back out of the function (rr)");
    cmd("dRc", "continue back", "Continue backwards (rr)");
    cmd("dRh", "record from here (gdb)", "Record the run from here, to step back (on or off)");
    cmd("dRw", "where did it come from?", "Where did this value come from?");
    cmd("dRl", "logpoint over the run", "Run the logpoint over the whole recording");
    cmd("dRt", "logpoint hits as a table", "Open the logpoint's hits as a table");
    group("dg", "gpu");
    cmd("dy", "attach debugpy\xE2\x80\xA6", "Attach debugpy to a Python process\xE2\x80\xA6");
    cmd("dY", "debugpy listening\xE2\x80\xA6", "Attach to debugpy listening\xE2\x80\xA6");
    cmd("dP", "native, Python program", "Attach the native debugger to the Python program");
    cmd("dD", "disassembly at\xE2\x80\xA6", "Show the disassembly at\xE2\x80\xA6");
    cmd("dK", "open a crash\xE2\x80\xA6", "Open a crash\xE2\x80\xA6");
    cmd("dI", "array as picture", "Show the array at the cursor as a picture");
    cmd("dJ", "value in its view", "Show the value at the cursor in its own view");
    cmd("dG", "value as a graph", "Show the value at the cursor as a graph of its links");
    cmd("dW", "what is it doing\xE2\x80\xA6", "Show what this process is doing\xE2\x80\xA6");
    cmd("dU", "each MPI rank", "Debug each MPI rank");
    cmd("dH", "debug under reset", "Debug the board, connecting under reset");
    cmd("dO", "another session", "Start another debugging session");
    cmd("dL", "debugger's log", "Show the debugger's log");
    group("d,", "data");
    cmd("d,v", "vector registers", "Show the vector registers");
    cmd("d,l", "log points", "Show what the log points say");
    cmd("d,p", "plot log points", "Plot the log points' numbers");
    cmd("d,h", "board's heap map", "Show the board's heap as a map");
    cmd("d,o", "lock order", "Show the order threads take locks");
    cmd("d,s", "blit's scripts (Lua)", "Debug init.lua and the plugins");
    cmd("d,e", "scripts' events", "Show the scripts' events as they happen");
    cmd("d,r", "record lock order", "Record the order threads take locks (on or off)");
    group("d%", "precision");
    cmd("d%p", "find lines that lose it", "Find the lines that lose precision");
    cmd("d%w", "with the checker\xE2\x80\xA6", "Find the lines that lose precision with\xE2\x80\xA6");
    cmd("d%s", "what was found", "Show the lines that lose precision");
    cmd("d%f", "follow a bad result", "Follow a bad result to its cause");
    cmd("d%x", "stop the check", "Stop the precision check");
    cmd("d%n", "array in lower ones\xE2\x80\xA6", "Compare an array in lower precisions\xE2\x80\xA6");
    cmd("d%r", "run in each format\xE2\x80\xA6", "Run a command in each number format\xE2\x80\xA6");
    cmd("d%R", "stop those runs", "Stop the runs in each number format");
    cmd("d%c", "first step that changes\xE2\x80\xA6", "Find the first step whose result changes\xE2\x80\xA6");
    cmd("d%C", "show that step", "Show the first step whose result changes");
    cmd("d%X", "stop looking for it", "Stop looking for the step that changes");
    group("d@", "mpi ranks");
    cmd("d@r", "run, output by rank\xE2\x80\xA6", "Run an MPI program, its output by rank\xE2\x80\xA6");
    cmd("d@o", "the output", "Show the MPI ranks' output");
    cmd("d@s", "split this output", "Split this output by MPI rank");
    cmd("d@w", "record where they wait\xE2\x80\xA6", "Record where the MPI ranks wait\xE2\x80\xA6");
    cmd("d@m", "map of the waiting", "Show where the MPI ranks wait");
    cmd("d@x", "stop the run", "Stop the MPI run");
    cmd("d@d", "debug each rank", "Debug each MPI rank");
    cmd("d@v", "compare a variable\xE2\x80\xA6", "Compare a variable across the MPI ranks\xE2\x80\xA6");
    cmd("d@p", "pause every rank", "Pause every MPI rank");
    cmd("d@c", "continue every rank", "Continue every MPI rank");
    group("dM", "memory");
    cmd("dMn", "next page", "Next page of memory");
    cmd("dMp", "previous page", "Previous page of memory");
    cmd("dMw", "write at cursor\xE2\x80\xA6", "Write to memory at the cursor\xE2\x80\xA6");
    cmd("dMa", "show as\xE2\x80\xA6", "Show the memory as\xE2\x80\xA6");
    cmd("dMi", "as a picture\xE2\x80\xA6", "Show memory as a picture\xE2\x80\xA6");
    cmd("dMt", "as a table\xE2\x80\xA6", "Show memory as a table\xE2\x80\xA6");
    cmd("dMb", "bytes or words\xE2\x80\xA6", "Show memory as bytes or words\xE2\x80\xA6");
    cmd("dMs", "save shown\xE2\x80\xA6", "Save the memory shown\xE2\x80\xA6");
    cmd("dgw", "waves", "Show the GPU's waves");
    cmd("dgr", "vector registers", "Show the GPU's vector registers");
    cmd("dgd", "dispatches", "Show the GPU's dispatches");
    cmd("dgh", "stop on GPU API error", "Stop when a HIP or CUDA call fails (on or off)");
    cmd("dgi", "kernel ISA\xE2\x80\xA6", "Show a program's GPU code (ISA)\xE2\x80\xA6");
    cmd("dgn", "next form of the ISA", "Show another form of the GPU code");
    cmd("dgT", "Triton kernel\xE2\x80\xA6", "Show a Triton kernel's GPU code\xE2\x80\xA6");
    cmd("dgP", "follow Triton kernel\xE2\x80\xA6", "Follow a Triton kernel through its compile\xE2\x80\xA6");
    cmd("dgt", "Triton stage\xE2\x80\xA6", "Show another stage of the Triton kernel's compile\xE2\x80\xA6");
    cmd("dg]", "Triton stage after", "Show the next stage of the Triton kernel's compile");
    cmd("dg[", "Triton stage before", "Show the stage before of the Triton kernel's compile");
    cmd("dgm", "machine report", "Show the GPU machine's report");
    cmd("dgD", "dump waves", "Dump the GPU's waves");
    cmd("dgl", "lane values\xE2\x80\xA6", "Show a value in each GPU lane\xE2\x80\xA6");
    cmd("dgo", "occupancy\xE2\x80\xA6", "Work out a kernel's occupancy\xE2\x80\xA6");
    cmd("dgB", "memory access\xE2\x80\xA6", "Work out a GPU memory access\xE2\x80\xA6");
    cmd("dgs", "architectures", "Show the GPU architectures' figures");
    cmd("dgc", "ISA before / now", "Compare the ISA with its build before");
    cmd("dgX", "barriers, spills, divergence", "Check the file's GPU kernels (divergence, barriers, spills)");
    cmd("dgk", "two kernels\xE2\x80\xA6", "Compare two kernels of the ISA\xE2\x80\xA6");
    cmd("dgR", "ROCm\xE2\x80\xA6", "Choose the project's ROCm\xE2\x80\xA6");
    cmd("dga", "build for\xE2\x80\xA6", "Choose the GPU architectures to build for\xE2\x80\xA6");
    cmd("dgg", "GPUs for runs\xE2\x80\xA6", "Choose the GPUs the runs see\xE2\x80\xA6");
    cmd("dgp", "clangd host / GPU", "Switch clangd between the host's and the GPU's view of HIP files");
    cmd("dgH", "hipify, shown first", "Port the file from CUDA (hipify, shown first)");
    cmd("dgL", "porting lint", "Look for CUDA's assumptions in the file (porting lint)");
    cmd("dge", "memory errors, races\xE2\x80\xA6", "Check a GPU program for memory errors and races\xE2\x80\xA6");
    cmd("dgM", "memory accesses\xE2\x80\xA6", "Check the GPU kernels' memory accesses (Omniprobe)\xE2\x80\xA6");
    cmd("dgO", "open Omniprobe report\xE2\x80\xA6", "Open an Omniprobe report of the GPU's memory accesses\xE2\x80\xA6");
    cmd("dgC", "CPU / GPU races", "Find races between the CPU and the GPU");
    cmd("dgW", "races, with\xE2\x80\xA6", "Find races between the CPU and the GPU with\xE2\x80\xA6");
    cmd("dgV", "races found", "Show the races between the CPU and the GPU");
    cmd("dgE", "open race report\xE2\x80\xA6", "Open a report of races between the CPU and the GPU\xE2\x80\xA6");
    cmd("dgS", "sweep\xE2\x80\xA6", "Sweep a command over parameters\xE2\x80\xA6");
    cmd("dgK", "kernel sweep\xE2\x80\xA6", "Sweep a GPU kernel over parameters\xE2\x80\xA6");
    cmd("dgA", "compare arrays\xE2\x80\xA6", "Compare two arrays\xE2\x80\xA6");
    cmd("dgv", "VUID statement", "Show the Vulkan spec's statement of the picked problem's VUID");
    cmd("dgG", "run shader live", "Run the shader live");
    cmd("dgx", "stop sweep", "Stop the sweep");
    cmd("dgf", "capture a frame", "Capture a frame");
    cmd("dgj", "graph or commands\xE2\x80\xA6", "Show a GPU graph or a frame's commands as a diagram\xE2\x80\xA6");
    cmd("dgF", "open a graphics capture\xE2\x80\xA6", "Open a graphics capture\xE2\x80\xA6");
    cmd("dgu", "open GPU dump\xE2\x80\xA6", "Open a GPU dump\xE2\x80\xA6");
    cmd("dgb", "batch job's waves", "Dump a batch job's GPU waves");

    group("m", "matlab");
    cmd("mc", "command window", "Open the MATLAB command window");
    cmd("mv", "check file (checkcode)", "Check the MATLAB file (checkcode)");
    cmd("mV", "fix all it can", "Make every fix MATLAB's checker has for the file");
    cmd("ml", "run lines", "Run the lines in MATLAB");
    cmd("ms", "run section", "Run the MATLAB section");
    cmd("mS", "run all sections", "Run all the MATLAB sections");
    cmd("m=", "live values", "Show live values beside the MATLAB code");
    cmd("mi", "interrupt", "Interrupt MATLAB");
    cmd("mR", "restart", "Restart MATLAB");
    cmd("mw", "workspace", "Show MATLAB's workspace");
    cmd("mp", "path", "Show MATLAB's path");
    cmd("ma", "add to path\xE2\x80\xA6", "Add a folder to MATLAB's path\xE2\x80\xA6");
    cmd("mP", "save path", "Save MATLAB's path in the project's startup.m");
    cmd("mh", "shadowed functions", "Find the project's functions that shadow MATLAB's");
    cmd("me", "stop on error", "MATLAB: stop on errors (on or off)");
    cmd("mW", "stop on warning", "MATLAB: stop on warnings (on or off)");
    cmd("mn", "stop on NaN/Inf", "MATLAB: stop on NaN or Inf (on or off)");
    cmd("mr", "release\xE2\x80\xA6", "Choose the project's MATLAB\xE2\x80\xA6");
    cmd("mx", "export figure\xE2\x80\xA6", "Export the figure\xE2\x80\xA6");
    cmd("mH", "publish HTML", "Publish the MATLAB script as HTML");
    cmd("mD", "publish PDF", "Publish the MATLAB script as PDF");
    cmd("mm", "import .mlx", "Import the live script as a .m");
    cmd("mL", "save .mlx as plain text\xE2\x80\xA6", "Save the live script as plain text (.m)\xE2\x80\xA6");
    cmd("mX", "save as .mlx\xE2\x80\xA6", "Save the script as a live script (.mlx)\xE2\x80\xA6");
    cmd("mo", "run in Octave too", "Run the MATLAB file in Octave too (what it lacks)");
    cmd("mu", "what slows startup", "Show what slows MATLAB's startup");
    cmd("mN", "project's toolboxes, licences", "Show the toolboxes and licences the project needs");
    cmd("mT", "package toolbox (.mltbx)", "Package the MATLAB toolbox (.mltbx)");
    cmd("md", "what it needs", "Show what the MATLAB function needs (files and toolboxes)");
    cmd("mg", "generate C (Coder)\xE2\x80\xA6", "Generate C from the MATLAB function (MATLAB Coder)\xE2\x80\xA6");
    cmd("mI", "install toolbox\xE2\x80\xA6", "Install a MATLAB toolbox\xE2\x80\xA6");
    cmd("mj", "pool and batch jobs", "Show MATLAB's parallel pool and batch jobs");
    cmd("mJ", "start / stop pool\xE2\x80\xA6", "Start or stop MATLAB's parallel pool\xE2\x80\xA6");
    cmd("mb", "send batch job\xE2\x80\xA6", "Send the MATLAB file as a batch job\xE2\x80\xA6");
    cmd("mk", "simulink model", "Show the Simulink model");
    cmd("mK", "simulink run (sim)", "Run the Simulink model (sim)");
    cmd("mq", "fixed against floating\xE2\x80\xA6", "Compare fixed point with floating point\xE2\x80\xA6");
    cmd("mG", "generated code / back", "Go to the generated code, or back to its source");
    cmd("mt", "system plots\xE2\x80\xA6", "Plot a system's step, Bode and pole-zero\xE2\x80\xA6");
    cmd("mf", "filter / spectrum\xE2\x80\xA6", "Plot a filter's response or a signal's spectrum\xE2\x80\xA6");
    cmd("mQ", "quantize filter\xE2\x80\xA6", "Quantize a filter from MATLAB\xE2\x80\xA6");
    cmd("mM", "debug MEX", "Debug the MEX file in MATLAB");

    group("h", "hardware");
    cmd("hf", "flash board", "Flash the board");
    cmd("h+", "add library\xE2\x80\xA6", "Add a library to the project\xE2\x80\xA6");
    cmd("hF", "flash anyway", "Flash anyway");
    cmd("hp", "probe\xE2\x80\xA6", "Choose the probe\xE2\x80\xA6");
    cmd("h.", "devices", "Show the devices");
    group("h:", "board farm");
    cmd("h:f", "boards", "Show the board farm");
    cmd("h:p", "my board's power off and on", "Switch my farm board's power off and on");
    cmd("h:c", "my board's console", "Open my farm board's console");
    cmd("hb", "board actions\xE2\x80\xA6", "Board actions\xE2\x80\xA6");
    cmd("ha", "attach to board", "Attach to the running board");
    cmd("hs", "serial monitor", "Open the board's serial monitor");
    cmd("hS", "serial port\xE2\x80\xA6", "Open a serial port\xE2\x80\xA6");
    cmd("hB", "baud / framing\xE2\x80\xA6", "Change the port's speed and framing\xE2\x80\xA6");
    cmd("hl", "plot the numbers", "Plot the numbers in the tab's lines");
    cmd("hw", "plot live watch", "Plot the live watch (or stop plotting it)");
    cmd("hW", "live trigger\xE2\x80\xA6", "Set the live watch's trigger\xE2\x80\xA6");
    cmd("hr", "RTT", "Open the board's RTT");
    cmd("hL", "RTOS timeline", "Show the RTOS timeline (SystemView)");
    cmd("hQ", "restart SystemView", "Restart the SystemView recording");
    group("h;", "instruction trace");
    cmd("h;r", "record (or end)", "Record an instruction trace (or end it)");
    cmd("h;l", "lines that ran", "Show the instruction trace");
    cmd("h;t", "timeline", "Show the instruction trace's timeline");
    cmd("h;c", "coverage", "Show the instruction trace's coverage");
    cmd("ht", "SWO trace", "Show the SWO trace's exceptions and PC samples");
    cmd("hx", "peripherals", "Show the peripherals");
    cmd("hk", "fault report", "Show the fault report");
    cmd("hz", "sizes", "Show where the bytes are");
    cmd("hd", "stack depth", "Show the stack depth");
    cmd("hU", "flash under reset", "Flash the board, connecting under reset");
    cmd("hj", "decode frames\xE2\x80\xA6", "Decode the port's frames\xE2\x80\xA6");
    cmd("hD", "frames table", "Show the port's frames");
    cmd("hM", "send macro\xE2\x80\xA6", "Send a macro to the port\xE2\x80\xA6");
    cmd("hy", "count cycles", "Count cycles between stops (DWT), or stop counting");
    cmd("hY", "measure cycles over lines", "Measure cycles over the selected lines (DWT)");
    cmd("hA", "measure cycles from here", "Measure cycles from this line (DWT)");
    cmd("hE", "measure cycles to here", "Measure cycles to this line (DWT)");
    cmd("hC", "check DMA buffers", "Check the DMA buffers, caches and MPU (STM32H7)");
    cmd("hc", "clock tree", "Show the clock tree");
    cmd("hg", "GPIO pins", "Show the GPIO pins");
    cmd("hI", "PIO state machines", "Show the PIO state machines");
    cmd("hn", "permissions", "Check the probe and serial port permissions");
    cmd("hG", "preview CubeMX generation", "Preview CubeMX's generation");
    group("h,", "registers / memory");
    cmd("h,s", "in the source", "Show registers in the source (or hide them)");
    cmd("h,r", "why it last reset", "Show why the chip last reset");
    cmd("h,i", "interrupt priorities", "Show the interrupt priorities");
    cmd("h,p", "memory protection", "Show the memory protection map");
    cmd("h,d", "DMA rings", "Show the DMA rings");
    cmd("h,m", "memory snapshot\xE2\x80\xA6", "Take a memory snapshot\xE2\x80\xA6");
    cmd("h,c", "compare snapshots\xE2\x80\xA6", "Compare two memory snapshots\xE2\x80\xA6");
    group("ho", "rtos");
    cmd("hoo", "tasks and queues", "Show the RTOS's tasks and queues");
    cmd("hoh", "streams' health", "Show the streams' health");
    cmd("hog", "shared globals (irq, tasks)", "Show which interrupts and tasks share which globals");
    cmd("hK", "Kconfig", "Configure the project (Kconfig)");
    cmd("hm", "CubeMX pins", "Show the CubeMX project's pins and clocks");
    group("hP", "power (current, battery)");
    cmd("hPr", "record current\xE2\x80\xA6", "Record the board's current with a PPK2\xE2\x80\xA6");
    cmd("hPs", "stop recording", "Stop recording the PPK2");
    cmd("hPe", "energy per region", "Show the energy per region (the PPK2's logic inputs)");
    cmd("hPc", "recording as CSV\xE2\x80\xA6", "Save the PPK2 recording as CSV\xE2\x80\xA6");
    cmd("hPw", "sleep, wakes, battery life", "Show sleep, wakes and battery life");
    cmd("hPo", "open a recording\xE2\x80\xA6", "Open a current recording\xE2\x80\xA6");
    cmd("hPb", "sleep states, battery", "Edit the sleep states and the battery");
    cmd("hR", "read back & compare", "Read the flash back and compare");
    group("he", "esp32");
    cmd("hep", "partition table", "Show the partition table (ESP-IDF)");
    cmd("hen", "NVS from the board", "Read the NVS from the board (ESP-IDF)");
    cmd("heN", "NVS image\xE2\x80\xA6", "Show an NVS image\xE2\x80\xA6");
    cmd("heh", "heap trace", "Show the heap trace (ESP-IDF)");
    cmd("heu", "ulp programs", "Show the ULP programs (ESP-IDF)");
    cmd("heU", "watch ulp variables", "Watch the ULP's variables live (ESP-IDF)");
    cmd("hes", "secure boot & encryption", "Check secure boot and flash encryption (ESP-IDF)");
    cmd("heK", "make signing key\xE2\x80\xA6", "Make a secure boot signing key (espsecure)");
    group("hh", "bench / usb / ble / simulate");
    cmd("hhw", "simulate in wokwi", "Simulate the board in Wokwi");
    cmd("hhW", "wokwi scenario\xE2\x80\xA6", "Run a Wokwi scenario\xE2\x80\xA6");
    cmd("hhx", "run a board script\xE2\x80\xA6", "Run a board script\xE2\x80\xA6");
    cmd("hhR", "Renode board", "Make a Renode board from the devicetree");
    cmd("hhb", "BLE devices\xE2\x80\xA6", "Scan for BLE devices\xE2\x80\xA6");
    cmd("hhB", "BLE as a sequence", "Show the BLE exchange as a sequence diagram");
    cmd("hhu", "USB descriptors\xE2\x80\xA6", "Show a USB device's descriptors\xE2\x80\xA6");
    cmd("hhc", "connect (SCPI)\xE2\x80\xA6", "Connect to an instrument (SCPI)\xE2\x80\xA6");
    cmd("hhs", "send the lines", "Send the lines to the instrument");
    cmd("hho", "oscilloscope's traces\xE2\x80\xA6", "Capture an oscilloscope's traces\xE2\x80\xA6");
    cmd("hhO", "stop the capture", "Stop the oscilloscope's capture");
    cmd("hhr", "supply rails", "Show the supply rails");
    cmd("hh0", "every rail off", "Turn every supply rail off");
    cmd("hhk", "KiCad schematic", "Show the schematic (KiCad)");
    cmd("hhK", "schematic vs CubeMX pins", "Check the schematic against the CubeMX pins (KiCad)");
    cmd("hhn", "follow signal to the board", "Follow the signal to the board (KiCad)");
    cmd("hhp", "KiCad board", "Show the board (KiCad)");
    cmd("hhl", "link with KiCad", "Link with KiCad");
    cmd("hht", "devicetree", "Show the devicetree");
    cmd("hhT", "devicetree's pins", "Show the devicetree's pins");
    cmd("hhv", "devicetree vs schematic", "Check the devicetree against the schematic (KiCad)");
    group("hhh", "logic here, hardware on the board");
    cmd("hhhr", "run", "Run the logic here, its hardware calls on the board");
    cmd("hhhp", "replay\xE2\x80\xA6", "Replay the recorded hardware calls\xE2\x80\xA6");
    cmd("hhhh", "the calls", "Show the hardware calls");
    cmd("hhhk", "keep the recording\xE2\x80\xA6", "Keep the recording of the hardware calls\xE2\x80\xA6");
    cmd("hhhs", "set up\xE2\x80\xA6", "Set up logic to run here, its hardware on the board\xE2\x80\xA6");
    cmd("hhhc", "choose\xE2\x80\xA6", "Choose the logic that runs here\xE2\x80\xA6");
    cmd("hhhe", "edit", "Edit the logic that runs here");
    cmd("hhhx", "stop", "Stop the logic and let go of the board");
    group("hh=", "simulator against the board");
    cmd("hh==", "compare", "Compare the simulator with the board");
    cmd("hh=b", "board as it was", "Compare the simulator with the board as it was");
    cmd("hh=h", "what differed", "Show what differed between the simulator and the board");
    cmd("hh=e", "edit", "Edit how the simulator and the board are compared");
    cmd("hha", "arm hardware for scripts", "Arm hardware for scripts");
    cmd("hhm", "hardware test figures", "Show what the hardware tests measured");
    cmd("hhd", "disarm hardware for scripts", "Disarm hardware for scripts");
    group("hH", "files / wear / crash dump");
    cmd("hHb", "build\xE2\x80\xA6", "Build the filesystem image\xE2\x80\xA6");
    cmd("hHf", "flash", "Flash the filesystem image");
    cmd("hHs", "show an image\xE2\x80\xA6", "Show a filesystem image\xE2\x80\xA6");
    cmd("hHr", "read from the board", "Read the filesystem from the board (ESP-IDF)");
    cmd("hHc", "crash dump, from the board", "Read the crash dump from the board");
    cmd("hHw", "flash wear, from the board", "Show the flash wear from the board");
    cmd("hHi", "flash wear of an image\xE2\x80\xA6", "Show the flash wear of an image\xE2\x80\xA6");
    group("hV", "device update / mcuboot / trustzone");
    cmd("hVd", "device images\xE2\x80\xA6", "Device images and updates\xE2\x80\xA6");
    cmd("hVu", "update the device\xE2\x80\xA6", "Update the device\xE2\x80\xA6");
    cmd("hVc", "confirm what runs", "Confirm the device's running image");
    cmd("hVb", "roll back", "Roll the device back to its other image");
    cmd("hVs", "sign the image\xE2\x80\xA6", "Sign the image (MCUboot)\xE2\x80\xA6");
    cmd("hVi", "show an image\xE2\x80\xA6", "Show an MCUboot image\xE2\x80\xA6");
    cmd("hVr", "read the slots\xE2\x80\xA6", "Read the MCUboot slots from the board\xE2\x80\xA6");
    cmd("hVt", "trustzone images\xE2\x80\xA6", "Check the TrustZone images (secure and non-secure)\xE2\x80\xA6");
    group("h=", "memory map");
    cmd("h=f", "flash layout", "Show the flash layout");
    cmd("h=n", "new\xE2\x80\xA6", "New memory map\xE2\x80\xA6");
    cmd("h=d", "draw", "Draw the memory map");
    cmd("h=i", "from a linker script\xE2\x80\xA6", "Read a linker script into a memory map\xE2\x80\xA6");
    cmd("h=w", "write .ld and .h", "Write the memory map's linker script and C header");
    cmd("h=r", "add a region\xE2\x80\xA6", "Add a region to the memory map\xE2\x80\xA6");
    cmd("h=s", "add a section\xE2\x80\xA6", "Add a section to the memory map\xE2\x80\xA6");
    cmd("h=c", "change the line\xE2\x80\xA6", "Change the memory map's line\xE2\x80\xA6");
    group("h@", "system on an fpga");
    cmd("h@n", "new, from a handoff\xE2\x80\xA6", "Make software for a hardware handoff\xE2\x80\xA6");
    cmd("h@u", "update from the handoff", "Update the software from its hardware handoff");
    cmd("h@s", "show the handoff", "Show the hardware handoff");
    cmd("h@g", "hdl from its blocks", "Generate the system's HDL from its blocks");
    cmd("h@d", "program, load, debug", "Program the FPGA, load the program and debug it");
    group("hq", "can bus");
    cmd("hqw", "watch the bus\xE2\x80\xA6", "Watch the CAN bus\xE2\x80\xA6");
    cmd("hqo", "open a log\xE2\x80\xA6", "Open a CAN log\xE2\x80\xA6");
    cmd("hqs", "send a frame\xE2\x80\xA6", "Send a CAN frame\xE2\x80\xA6");
    cmd("hqx", "stop watching", "Stop watching the CAN bus");
    cmd("hqd", "as a sequence", "Show the CAN bus as a sequence diagram");
    cmd("hqb", "bits, those that change lit", "Show the bits of the CAN messages (on or off)");
    cmd("hqc", "forget what changed", "Forget which CAN bits have changed");
    cmd("hqj", "as J1939", "Read the CAN bus as J1939 (on or off)");
    cmd("hqr", "replay a log\xE2\x80\xA6", "Replay a CAN log\xE2\x80\xA6");
    cmd("hqp", "pause the replay", "Pause the CAN replay, or go on");
    cmd("hqn", "replay's next frame", "Send the CAN replay's next frame");
    cmd("hqX", "stop the replay", "Stop the CAN replay");
    group("h*", "packets, timing, pinouts");
    cmd("h*b", "build and send", "Build and send packets");
    cmd("h*s", "send a packet\xE2\x80\xA6", "Send a packet\xE2\x80\xA6");
    cmd("h*r", "run a sequence\xE2\x80\xA6", "Run a packet sequence\xE2\x80\xA6");
    cmd("h*x", "stop the sequence", "Stop the packet sequence");
    cmd("h*t", "a bus's timing\xE2\x80\xA6", "Work out a bus's timing\xE2\x80\xA6");
    cmd("h*k", "a clock (PLL)\xE2\x80\xA6", "Work out a clock\xE2\x80\xA6");
    cmd("h*p", "a pinout\xE2\x80\xA6", "Look up a pinout\xE2\x80\xA6");
    group("h#", "block RAM");
    cmd("h#l", "program in & load", "Put the program in the bitstream's block RAM and load it");
    cmd("h#f", "program in & write flash", "Put the program in the bitstream's block RAM and write the FPGA's flash");
    cmd("h#b", "program in the bitstream", "Put the program in the bitstream's block RAM");
    cmd("h#r", "memory file as rows", "Show the memory file as rows (.mem, .coe, $readmemh)");
    cmd("h#n", "new file to place with\xE2\x80\xA6", "Write a memory file to place a design with\xE2\x80\xA6");
    group("h%", "utilization and power");
    cmd("h%m", "by module", "Show utilization by module");
    cmd("h%=", "by module, against\xE2\x80\xA6", "Compare utilization by module with\xE2\x80\xA6");
    cmd("h%c", "and timing by commit", "Show utilization and timing by commit");
    cmd("h%p", "power from activity", "Estimate power from activity");
    group("hv", "fpga / vivado");
    cmd("hvp", "program (SRAM)", "Program the FPGA (SRAM)");
    cmd("hvP", "program flash", "Program the FPGA's flash");
    cmd("hvr", "run results", "Show the run's results");
    cmd("hvt", "timing paths", "Show the timing paths");
    cmd("hvn", "pins", "Show the pins");
    cmd("hvi", "ILA", "Show the ILA");
    cmd("hvv", "VIO", "Show the VIO probes");
    cmd("hv<", "what the build reads", "Show what the build reads");
    cmd("hv>", "what constraints cover", "Show what the constraints cover");
    cmd("hv+", "constrain a clock\xE2\x80\xA6", "Constrain a clock\xE2\x80\xA6");
    cmd("hvS", "trigger sequence\xE2\x80\xA6", "Trigger on one event after another\xE2\x80\xA6");
    cmd("hvj", "HLS C simulation", "Run the HLS C simulation");
    cmd("hvy", "HLS synthesis", "Run HLS synthesis");
    cmd("hvz", "HLS co-simulation", "Run the HLS C/RTL co-simulation");
    cmd("hvx", "HLS report", "Show the HLS report");
    cmd("hvJ", "HLS schedule", "Show the HLS schedule");
    cmd("hvq", "clangd for HLS headers", "Point clangd at Vitis HLS's headers");
    cmd("hvc", "schematic", "Show the schematic");
    cmd("hvm", "state machines", "Show the state machines");
    cmd("hvh", "hierarchy", "Show the design hierarchy");
    cmd("hvf", "block diagram", "Show the block diagram (instances and the bundles between them)");
    cmd("hvK", "clock domain crossings", "Show the clock domains and their crossings");
    cmd("hvU", "waive a crossing\xE2\x80\xA6", "Waive the clock-domain problem\xE2\x80\xA6");
    cmd("hvu", "block design", "Show the block design\xE2\x80\xA6");
    cmd("hvw", "waves", "Open the last run's waves");
    cmd("hva", "signal \xE2\x86\x92 waves", "Add the signal at the cursor to the waves");
    cmd("hvd", "drivers & loads", "Show the drivers and loads of the signal at the cursor");
    cmd("hv=", "source \xE2\x86\x94 Verilog", "Show the Verilog made from this line, or its source");
    cmd("hvI", "insert instance\xE2\x80\xA6", "Insert an instance of a module\xE2\x80\xA6");
    cmd("hvC", "connect same-named", "Connect the instance's ports to same-named signals");
    cmd("hvM", "missing ports", "Add the instance's missing ports");
    cmd("hvg", "XDC port \xE2\x86\x92 RTL", "Go to the port's declaration in the RTL");
    cmd("hvX", "import .xpr\xE2\x80\xA6", "Import a Vivado project (.xpr)\xE2\x80\xA6");
    cmd("hvk", "clock (PLL, MMCM)\xE2\x80\xA6", "Make a clock (PLL or MMCM)\xE2\x80\xA6");
    cmd("hvG", "regenerate IP", "Regenerate the IP (.xci)");
    cmd("hvD", "mark for debug", "Mark the signal for debug");
    cmd("hvL", "ILA from marks\xE2\x80\xA6", "Set up an ILA for the signals marked for debug\xE2\x80\xA6");
    cmd("hvb", "run testbench", "Run this testbench");
    cmd("hvB", "write testbench\xE2\x80\xA6", "Write a testbench for a module\xE2\x80\xA6");
    cmd("hve", "explain message", "Explain the Vivado message");
    cmd("hvH", "hide message", "Hide the picked Vivado message in the project");
    cmd("hvT", "Tcl console\xE2\x80\xA6", "Open the Tcl console\xE2\x80\xA6");
    cmd("hvs", "send to Tcl", "Send the lines to the Tcl console");
    cmd("hvl", "placed design", "Show the placed design");
    cmd("hvR", "routed design", "Show the routed design");
    cmd("hvF", "floorplan", "Show the floorplan");
    cmd("hvZ", "routing congestion", "Show the routing congestion");
    cmd("hv.", "ASIC flow", "Show the ASIC flow");
    cmd("hv,", "why the ASIC flow failed", "Go to why the ASIC flow failed");
    cmd("hvY", "floorplan from Vivado", "Read the floorplan from Vivado");
    cmd("hvN", "name in schematic", "Show the name at the cursor in the schematic");
    cmd("hvW", "copy as WaveDrom", "Copy as WaveDrom");
    cmd("hvo", "report's tables", "Show the report's tables");
    cmd("hvV", "pins from Vivado", "Read the part's pins from Vivado");
    cmd("hvO", "routed checkpoint in Tcl", "Open the routed checkpoint in the Tcl console");
    cmd("hv!", "interrupt Tcl command", "Interrupt the Tcl command");
    cmd("hvE", "end Tcl session", "End the Tcl session");
    cmd("hvA", "messages explained", "Show Vivado's messages explained");
    cmd("hvQ", "hidden msgs for Vivado", "Write the hidden messages for Vivado (set_msg_config)");
    group("h$", "vendor's schematic");
    cmd("h$s", "show it", "Show the vendor's schematic");
    cmd("h$t", "worst timing path", "Draw the worst timing path from the vendor's netlist");
    cmd("h$p", "save as picture\xE2\x80\xA6", "Save the schematic as a picture\xE2\x80\xA6");
    cmd("h$v", "read it from Vivado", "Read the schematic from Vivado");
    group("hu", "simulation / uvm");
    group("h&", "firmware + design");
    cmd("hT", "targets panel", "Show Targets");
    cmd("hN", "look for targets again", "Look for targets again");
    cmd("h>", "switch to the file's target", "Switch to the open file's target");
    cmd("hX", "stop plotting", "Stop plotting the tab's numbers");
    cmd("hZ", "plot as CSV\xE2\x80\xA6", "Save the plot's numbers as CSV\xE2\x80\xA6");
    cmd("hJ", "stop RTT server", "Stop the board's RTT server");
    cmd("hO", "live watch", "Show the live watch");
    group("hi", "serial port");
    cmd("hir", "Return sends\xE2\x80\xA6", "Change what Return sends to the port\xE2\x80\xA6");
    cmd("hit", "times on / off", "Show or hide the serial port's times");
    cmd("hix", "hex / text", "Show the serial port's bytes as hex, or as text");
    cmd("hil", "log to file\xE2\x80\xA6", "Log the serial port to a file\xE2\x80\xA6");
    cmd("hiB", "log raw bytes\xE2\x80\xA6", "Log the serial port's raw bytes to a file\xE2\x80\xA6");
    cmd("hiw", "watch for\xE2\x80\xA6", "Watch the serial port for a pattern\xE2\x80\xA6");
    cmd("hiW", "stop watching for", "Stop watching the serial port for a pattern");
    cmd("hiL", "stop logging", "Stop logging the serial port");
    cmd("his", "send the lines", "Send the lines to the serial port");
    cmd("hif", "send a file\xE2\x80\xA6", "Send a file to the serial port\xE2\x80\xA6");
    cmd("hip", "send a file by lines\xE2\x80\xA6", "Send a file to the serial port a line at a time\xE2\x80\xA6");
    cmd("hiF", "stop sending", "Stop sending the file to the serial port");
    cmd("hid", "DTR on / off", "Turn the port's DTR on or off");
    cmd("hiR", "RTS on / off", "Turn the port's RTS on or off");
    cmd("hie", "reset (ESP32)", "Reset the board through DTR/RTS (ESP32)");
    cmd("hia", "reset (Arduino)", "Reset the board through DTR (Arduino)");
    cmd("hib", "send break", "Send a break to the serial port");
    cmd("hiq", "as a sequence", "Show the serial port as a sequence diagram");
    cmd("huc", "configuration\xE2\x80\xA6", "Choose the simulation configuration\xE2\x80\xA6");
    cmd("huC", "edit configurations", "Edit the simulation configurations");
    cmd("huN", "new configuration\xE2\x80\xA6", "New simulation configuration\xE2\x80\xA6");
    cmd("hur", "run\xE2\x80\xA6", "Run the simulation\xE2\x80\xA6");
    cmd("huL", "debug line by line\xE2\x80\xA6", "Debug the simulation line by line\xE2\x80\xA6");
    cmd("huo", "profile (Verilator)", "Profile the simulation (Verilator)");
    cmd("huF", "HDL cores (FuseSoC, Bender)", "Show the HDL cores (FuseSoC, Bender)");
    cmd("huj", "configuration from a core\xE2\x80\xA6", "Make a simulation configuration from a core\xE2\x80\xA6");
    cmd("huD", "fetch core dependencies", "Fetch the HDL dependencies (bender, fusesoc)");
    cmd("hug", "SPICE netlist (ngspice)", "Run the SPICE netlist (ngspice)");
    cmd("huR", "regression\xE2\x80\xA6", "Run a regression\xE2\x80\xA6");
    cmd("huS", "stop regression", "Stop the regression");
    cmd("huk", "kept runs\xE2\x80\xA6", "Show a kept regression run\xE2\x80\xA6");
    cmd("hul", "log\xE2\x80\xA6", "Open a simulation log\xE2\x80\xA6");
    cmd("hua", "assertions", "Show the assertions");
    cmd("huG", "assertions by seed", "Show the assertions across seeds");
    cmd("huO", "folder of results\xE2\x80\xA6", "Open a folder of assertion results\xE2\x80\xA6");
    cmd("huv", "coverage\xE2\x80\xA6", "Load functional coverage\xE2\x80\xA6");
    cmd("huh", "class hierarchy", "Show the UVM class hierarchy");
    cmd("huf", "factory overrides", "Show the UVM factory overrides");
    cmd("hud", "config_db", "Trace uvm_config_db's sets and gets");
    cmd("hut", "TLM connections", "Show the UVM TLM connections");
    cmd("hun", "constraints", "Show the constraints of the class at the cursor");
    cmd("hum", "register map\xE2\x80\xA6", "Open a register map\xE2\x80\xA6");
    cmd("hux", "X back", "Trace the X at the waves' cursor back");
    cmd("huH", "hardware register", "Go to the hardware register");
    cmd("huu", "firmware using register", "Go to the firmware that uses the register");
    cmd("hub", "registers over the bus", "Read and write registers over the bus");
    cmd("huA", "registers agree", "Check the registers against the RTL and the firmware");
    cmd("huM", "register maps, bridge", "Edit the register maps and the bus bridge");
    cmd("h&r", "run", "Co-simulate the firmware and the design");
    cmd("h&d", "debug", "Debug the firmware against the simulated design");
    cmd("h&n", "new, for a module", "Set up a co-simulation for a module\xE2\x80\xA6");
    cmd("h&c", "choose", "Choose the co-simulation\xE2\x80\xA6");
    cmd("h&e", "edit", "Edit the co-simulations");
    cmd("h&s", "stop when the design does", "Stop the firmware when the design does\xE2\x80\xA6");
    cmd("hup", "regs as UVM package", "Write the register map as a UVM package");
    cmd("huP", "regs as C header", "Write the register map as a C header");
    cmd("huw", "why this value", "Why does the signal have this value at the waves' cursor?");
    cmd("huy", "valid/ready throughput", "Show the valid/ready throughput of the handshakes in the waves");
    cmd("hui", "pipeline diagram", "Show the pipeline diagram from the waves");
    cmd("huI", "custom instructions", "Show the custom instructions");
    cmd("huE", "step RISC-V on a model", "Step through RISC-V assembly on a model core");
    cmd("huq", "interrupt latency", "Show the interrupt latency");
    cmd("hue", "explain failed assertion", "Explain the failed assertion in the waves");
    cmd("hus", "rerun on save", "Rerun the simulation on each save (on or off)");
    group("huK", "checkpoints");
    cmd("huKr", "run, saving them\xE2\x80\xA6", "Run the simulation with checkpoints\xE2\x80\xA6");
    cmd("huKb", "back to before the cursor", "Restart the simulation from the checkpoint before the cursor");
    cmd("huKp", "pick one\xE2\x80\xA6", "Restart the simulation from a checkpoint\xE2\x80\xA6");
    cmd("huKf", "check with a full run", "Check the restarted simulation against a full run");
    cmd("huKs", "show", "Show the simulation's checkpoints");
    cmd("huz", "fuzz (coverage)\xE2\x80\xA6", "Fuzz the design with coverage (Verilator)\xE2\x80\xA6");
    cmd("huB", "write cocotb testbench\xE2\x80\xA6", "Write a cocotb testbench for a module\xE2\x80\xA6");
    cmd("huU", "write UVM testbench\xE2\x80\xA6", "Write a UVM testbench for a module\xE2\x80\xA6");
    cmd("huY", "testbench from the waves\xE2\x80\xA6", "Write a testbench that replays the waves\xE2\x80\xA6");
    cmd("huW", "waive verilator warning\xE2\x80\xA6", "Waive the Verilator warning\xE2\x80\xA6");

    group("s", "search");
    cmd("sf", "files", "Go to file");
    cmd("sg", "grep", "Search in files");
    cmd("sb", "in buffer", "Find in this file");
    cmd("sr", "replace in files", "Replace in files");
    cmd("sY", "replace in files, shown first", "Replace in files, showing each change first");
    cmd("sR", "replace in buffer", "Replace in this file");
    cmd("ss", "symbols (buffer)", "Show the file's outline");
    cmd("sS", "symbols (project)", "Go to a symbol in the project");
    cmd("se", "everything", "Search everywhere");
    cmd("sV", "mark the row", "Find: mark the row (or unmark it), to take several");
    cmd("su", "resume last finder", "Reopen the last finder");
    cmd("sc", "commands", "Command search");
    cmd("sk", "keymaps", "Command search: find by keys");
    cmd("sK", "key conflicts", "Show the key conflicts");
    cmd("sz", "repeat the last command", "Repeat the last command");
    cmd("sZ", "repeat, asking again", "Repeat the last command, asking again");
    cmd("sw", "why did this open", "Why did this open?");
    cmd("sx", "commands used most", "Show the commands you use most");
    cmd("sD", "forget counts, answers", "Forget the command counts and answers");
    cmd("sh", "documentation\xE2\x80\xA6", "Search the documentation\xE2\x80\xA6");
    cmd("sd", "docsets\xE2\x80\xA6", "Search the docsets\xE2\x80\xA6");
    cmd("sl", "document library\xE2\x80\xA6", "Search the document library\xE2\x80\xA6");
    cmd("sI", "in notes\xE2\x80\xA6", "Find in notes\xE2\x80\xA6");
    cmd("sm", "man page\xE2\x80\xA6", "Open a man page\xE2\x80\xA6");
    cmd("sp", "chip pack\xE2\x80\xA6", "Find the pack for this chip\xE2\x80\xA6");
    cmd("st", "hits as a buffer", "Open Search in files' hits as a tab");
    cmd("si", "in some files (globs)", "Search in files: only some files (globs)");
    cmd("so", "in open files", "Search in files: in the open files");
    cmd("sC", "in changed files", "Search in files: in the changed files");
    cmd("sF", "in a folder\xE2\x80\xA6", "Search in files: in a folder\xE2\x80\xA6");
    cmd("sa", "structural (ast-grep)\xE2\x80\xA6", "Structural search\xE2\x80\xA6");
    cmd("sA", "structural replace\xE2\x80\xA6", "Structural replace\xE2\x80\xA6");
    cmd("sq", "quickfix list", "Quickfix: open the list");
    cmd("sy", "clipboard history", "Show the clipboard history");
    cmd("sn", "next match", "Find the next match");
    cmd("sN", "previous match", "Find the previous match");
    cmd("sj", "next hit", "Go to the next hit of Search in files");
    cmd("sJ", "previous hit", "Go to the previous hit of Search in files");
    cmd("sX", "regex on / off", "Find: regular expressions on or off");
    cmd("sU", "match case on / off", "Find: match case on or off");
    cmd("sW", "whole words on / off", "Find: whole words on or off");
    cmd("sB", "in the selection on / off", "Find: only in the selection (on or off)");
    cmd("sP", "replace keeps case", "Replace: keep each match's case (on or off)");
    cmd("sv", "vendored code in / out", "Search in files: leave vendored code out (on or off)");
    cmd("sL", "in every file", "Search in files: in every file");
    cmd("sT", "references as a buffer", "Open the references as a tab");
    cmd("sH", "call hierarchy as buffer", "Open the call hierarchy as a tab");
    cmd("sM", "replace in hits left", "Replace in the hits left");
    cmd("sE", "edit results in place", "Edit the results in place");
    cmd("sO", "docs at an address\xE2\x80\xA6", "Open documentation at an address\xE2\x80\xA6");
    cmd("sG", "get a DevDocs set\xE2\x80\xA6", "Download a DevDocs set\xE2\x80\xA6");
    group("sQ", "quickfix");
    cmd("sQo", "open", "Quickfix: open the list");
    cmd("sQn", "next", "Quickfix: next entry");
    cmd("sQp", "previous", "Quickfix: previous entry");
    cmd("sQf", "first", "Quickfix: first entry");
    cmd("sQl", "last", "Quickfix: last entry");
    cmd("sQc", "close", "Quickfix: close the list");

    group("w", "window");
    cmd("wv", "split right", "Split to the right");
    cmd("ws", "split below", "Split below");
    cmd("wh", "go left", "Go to the split on the left");
    cmd("wj", "go down", "Go to the split below");
    cmd("wk", "go up", "Go to the split above");
    cmd("wl", "go right", "Go to the split on the right");
    vim("ww", "next window", "<C-w>w");
    cmd("wc", "close", "Close the split");
    cmd("wq", "close", "Close the split");
    cmd("wH", "buffer \xE2\x86\x90 split", "Move the tab to the split on the left");
    cmd("wL", "buffer \xE2\x86\x92 split", "Move the tab to the split on the right");
    cmd("wK", "buffer \xE2\x86\x91 split", "Move the tab to the split above");
    cmd("wJ", "buffer \xE2\x86\x93 split", "Move the tab to the split below");
    cmd("w>", "wider", "Make the split wider");
    cmd("w<", "narrower", "Make the split narrower");
    cmd("w+", "taller", "Make the split taller");
    cmd("w-", "shorter", "Make the split shorter");
    cmd("we", "explorer on/off", "Show or hide the side panel");
    cmd("wS", "save perspective as\xE2\x80\xA6", "Save perspective as\xE2\x80\xA6");
    cmd("wr", "switch perspective\xE2\x80\xA6", "Switch perspective\xE2\x80\xA6");
    cmd("wD", "delete perspective\xE2\x80\xA6", "Delete perspective\xE2\x80\xA6");
    group("wW", "workspace");
    cmd("wWs", "save as\xE2\x80\xA6", "Save workspace as\xE2\x80\xA6");
    cmd("wWo", "open\xE2\x80\xA6", "Open workspace\xE2\x80\xA6");
    cmd("wWd", "delete\xE2\x80\xA6", "Delete workspace\xE2\x80\xA6");
    cmd("wWe", "set a setting\xE2\x80\xA6", "Set a setting for this workspace\xE2\x80\xA6");
    cmd("wWx", "remove a setting\xE2\x80\xA6", "Remove a setting of this workspace\xE2\x80\xA6");
    cmd("w=", "same size", "Make the splits the same size");
    cmd("wm", "maximize / back", "Maximize the split (on or off)");
    cmd("wf", "maximize / back", "Maximize the split (on or off)");
    cmd("wz", "undo layout change", "Undo the layout change");
    cmd("wZ", "redo layout change", "Redo the layout change");
    cmd("wa", "lock size / unlock", "Lock the split's size (on or off)");
    cmd("w|", "lock width / unlock", "Lock the split's width (on or off)");
    cmd("w_", "lock height / unlock", "Lock the split's height (on or off)");
    cmd("wo", "close the others", "Close the other splits");
    cmd("wn", "tab to new window", "Move the tab to a new window");
    cmd("wb", "tab to first window", "Move the tab to the first window");
    cmd("wT", "panel tab to new window", "Move the side panel tab to a new window");
    cmd("wd", "tool tab \xE2\x86\x92 panel", "Dock the tool tab in the side panel");
    cmd("wp", "pin as reference", "Pin to the reference slot");
    cmd("wu", "unpin reference", "Unpin the reference");
    cmd("wN", "next reference", "Show the next reference");
    cmd("wB", "reference before", "Show the reference before");
    cmd("wg", "to reference / back", "Go to the reference slot (or back)");
    cmd("wX", "close reference slot", "Close the reference slot");

    group("k", "bookmarks");
    cmd("ka", "bookmark line, note\xE2\x80\xA6", "Bookmark this line\xE2\x80\xA6");
    cmd("kd", "remove this line's", "Remove the bookmark on this line");
    cmd("kn", "next", "Go to the next bookmark");
    cmd("kp", "previous", "Go to the previous bookmark");
    cmd("kk", "in the drawer", "Bookmarks in the drawer");
    cmd("kK", "in the side panel", "Show Bookmarks");

    group("t", "terminal");
    cmd("tt", "toggle", "Show or hide the terminal");
    cmd("td", "drawer", "Show or hide the drawer");
    cmd("tD", "tool in the drawer\xE2\x80\xA6", "Open a tool in the drawer\xE2\x80\xA6");
    cmd("tU", "in the drawer", "Terminal in the drawer");
    cmd("tO", "problems, drawer", "Problems in the drawer");
    cmd("tK", "bookmarks, drawer", "Bookmarks in the drawer");
    cmd("tR", "recent runs, drawer", "Recent runs in the drawer");
    cmd("tn", "new", "New terminal");
    cmd("th", "new, this machine", "New terminal on this machine");
    cmd("tN", "rename\xE2\x80\xA6", "Rename the terminal\xE2\x80\xA6");
    cmd("tp", "python console", "Open the Python console");
    cmd("ts", "send lines \xE2\x86\x92 python", "Send the lines to the Python console");
    cmd("tr", "send lines \xE2\x86\x92 terminal", "Send the lines to the terminal");
    cmd("tc", "copy mode", "Copy mode in the terminal (Vim's keys over its lines)");
    cmd("tb", "broadcast on/off", "Broadcast typing to this terminal (on or off)");
    cmd("tB", "broadcast to all", "Broadcast typing to every terminal");
    cmd("tx", "stop broadcasting", "Stop broadcasting typing");
    cmd("ty", "choose python\xE2\x80\xA6", "Choose the project's Python\xE2\x80\xA6");
    cmd("tl", "lines as text", "Open the terminal's lines as text");
    cmd("tP", "report as problems", "Read the terminal's report as problems");
    cmd("tf", "follow file", "Follow the file as it grows");
    cmd("ta", "all kept running", "Show the kept terminals");
    cmd("tT", "Tcl console\xE2\x80\xA6", "Open the Tcl console\xE2\x80\xA6");
    cmd("tk", "previous prompt", "Go to the previous prompt");
    cmd("tj", "next prompt", "Go to the next prompt");
    cmd("to", "select output", "Select the command's output");
    cmd("tz", "fold output", "Fold the command's output (or show it again)");
    cmd("tZ", "fold long outputs", "Fold the terminal's long outputs");
    cmd("tu", "show folded outputs", "Show the terminal's folded outputs");
    cmd("t/", "filter output\xE2\x80\xA6", "Filter the command's output\xE2\x80\xA6");
    cmd("ti", "pin output", "Pin the command's output");
    cmd("t=", "compare with pinned", "Compare the command's output with the pinned one");

    group("x", "diagnostics");
    cmd("xx", "problems", "Show Problems");
    cmd("xn", "next problem", "Go to the next problem");
    cmd("xp", "previous problem", "Go to the previous problem");
    cmd("xt", "as a buffer", "Open the problems as a tab");
    cmd("xr", "read from file\xE2\x80\xA6", "Read the problems from this file\xE2\x80\xA6");
    cmd("xC", "MISRA C (cppcheck)", "Check the code against MISRA C (cppcheck)");
    cmd("xR", "the project's rules", "Check the code against its rules (semgrep, ast-grep)");
    cmd("xX", "MISRA C, this file", "Check this file against MISRA C (cppcheck)");
    cmd("xP", "the rules, this file", "Check this file against the project's rules (semgrep, ast-grep)");
    cmd("xE", "CERT C and C++", "Check the code against CERT C and C++");
    cmd("xe", "CERT, this file", "Check this file against CERT C and C++");
    cmd("xK", "contracts, thread rules", "Show the contracts and thread rules");
    cmd("xi", "contracts, this file", "Show this file's contracts and thread rules");
    cmd("xW", "waive finding\xE2\x80\xA6", "Waive the rule's finding\xE2\x80\xA6");
    cmd("xA", "accepted findings", "Show the accepted findings");
    cmd("xa", "accept secret, advisory\xE2\x80\xA6", "Accept the secret or the advisory\xE2\x80\xA6");
    cmd("xO", "older waivers into one", "Move the older waiver files into one");
    cmd("xv", "vulnerable packages", "Check the packages for known vulnerabilities");
    cmd("xq", "as quickfix list", "Quickfix: the build's problems");
    cmd("xm", "messages", "Show the messages");
    cmd("xM", "mute messages like\xE2\x80\xA6", "Mute messages like\xE2\x80\xA6");
    cmd("xs", "blit's own state", "Show blit's own state");
    cmd("xh", "performance HUD", "Performance HUD (on or off)");
#if BLIT_DEV
    cmd("xI", "inspect blit's interface", "Inspect blit's interface (on or off)");
#endif
    cmd("xj", "stop a job\xE2\x80\xA6", "Stop a background job\xE2\x80\xA6");
    cmd("xN", "network log", "Show the network log");
    cmd("xl", "language servers", "Show the language servers");
    cmd("xS", "stop a server\xE2\x80\xA6", "Stop or start a language server\xE2\x80\xA6");
    cmd("xf", "files not read", "Show the files the language servers could not read");
    cmd("xT", "toolchains and PATH", "Show the toolchains and PATH");
    cmd("xy", "copy problem", "Copy the problem's message");
    cmd("xV", "errors / + warnings / all", "Show fewer kinds of problems");
    cmd("xF", "this file's / every file's", "Show only this file's problems, or every file's");
    cmd("xH", "hide problem's rule", "Hide the problem's rule");
    cmd("xU", "show every problem", "Show every problem again");
    cmd("xb", "merge build + LSP", "Merge the build's and the language servers' problems, or keep them apart");
    cmd("xg", "system log", "Show the system log");
    cmd("xL", "file as a log", "Read the file as a log");
    cmd("xG", "regex, each engine\xE2\x80\xA6", "Try a regular expression in each engine\xE2\x80\xA6");
    cmd("xu", "unmute messages\xE2\x80\xA6", "Unmute messages\xE2\x80\xA6");
    cmd("xc", "dismiss messages", "Dismiss the messages");
    cmd("xo", "press message's button", "Press the message's button");
    cmd("xw", "work under way", "Show the work under way");
    group("xk", "packet capture");
    cmd("xko", "open\xE2\x80\xA6", "Open a packet capture\xE2\x80\xA6");
    cmd("xkf", "filter\xE2\x80\xA6", "Filter the packets\xE2\x80\xA6");
    cmd("xka", "every packet", "Show every packet");
    cmd("xks", "follow conversation", "Follow the packet's conversation");
    cmd("xkS", "follow as bytes", "Follow the packet's conversation as bytes");
    cmd("xkg", "go to packet\xE2\x80\xA6", "Go to a packet\xE2\x80\xA6");
    cmd("xkt", "times another way", "Show the packets' times another way");
    cmd("xkr", "read again", "Read the capture again");

    group("p", "profile");
    cmd("pr", "record", "Record a profile of the Profile tab's program");
    cmd("pm", "memory", "Record a memory profile of the Profile tab's program");
    cmd("ph", "live heap map\xE2\x80\xA6", "Run the program with a live heap map\xE2\x80\xA6");
    cmd("pd", "compare heap maps\xE2\x80\xA6", "Compare with another heap map\xE2\x80\xA6");
    cmd("pw", "waiting", "Record a profile of the Profile tab's program's waiting");
    cmd("pa", "attach\xE2\x80\xA6", "Attach the profiler to a running program\xE2\x80\xA6");
    cmd("pC", "causal (Coz)\xE2\x80\xA6", "Profile with Coz: which lines would speed the program up (causal profiling)\xE2\x80\xA6");
    cmd("pQ", "open Coz profile\xE2\x80\xA6", "Open a Coz profile\xE2\x80\xA6");
    cmd("ps", "perf stat", "Count the Profile tab's program's events (perf stat)");
    cmd("pe", "energy (RAPL)", "Measure the Profile tab's program's energy (RAPL)");
    cmd("pT", "top-down", "Show where the Profile tab's program's pipeline slots go (top-down)");
    cmd("pg", "counter group\xE2\x80\xA6", "Count the Profile tab's program by a group of CPU counters (LIKWID, perf)\xE2\x80\xA6");
    cmd("pR", "roofline", "Place the Profile tab's program on the CPU's roofline");
    cmd("pH", "roofline ceilings again", "Measure the CPU's roofline ceilings again");
    cmd("pF", "contended lines", "Show the cache lines the Profile tab's program's threads contend for (perf c2c)");
    cmd("pj", "hide contended marks", "Hide the contended cache lines' marks");
    cmd("pP", "memory nodes", "Show which memory node each allocation of the Profile tab's program lands on");
    cmd("pO", "OpenMP", "Show the profile's OpenMP regions");
    cmd("pU", "CPU topology", "Show the CPU topology");
    cmd("px", "stop recording", "Stop recording");
    cmd("po", "open profile\xE2\x80\xA6", "Open a profile\xE2\x80\xA6");
    cmd("pc", "compare\xE2\x80\xA6", "Compare with a profile\xE2\x80\xA6");
    cmd("pE", "export profile\xE2\x80\xA6", "Export the profile\xE2\x80\xA6");
    cmd("pv", "profile panel", "Show Profile");
    cmd("pi", "hot instructions", "Show the profiled function's instructions by cost");
    cmd("pl", "inline labels", "Show or hide inline performance labels");
    cmd("pt", "trace\xE2\x80\xA6", "Open a trace\xE2\x80\xA6");
    cmd("pq", "calls between modules\xE2\x80\xA6", "Show the trace's calls between modules\xE2\x80\xA6");
    cmd("pW", "where GPU waves waited", "Show where the GPU's waves waited");
    cmd("pM", "trace's GPU memory", "Show the trace's GPU memory");
    cmd("pG", "GPU memory map", "Show the GPU's memory at the trace's cursor as a map");
    cmd("pV", "copies to overlap", "Show the trace's copies that could overlap with work");
    cmd("pD", "between GPUs", "Show what the trace's GPUs sent each other");
    cmd("pS", "system calls\xE2\x80\xA6", "Trace a command's system calls\xE2\x80\xA6");
    cmd("pA", "attach: system calls\xE2\x80\xA6", "Trace a running program's system calls\xE2\x80\xA6");
    cmd("pB", "bpftrace plot\xE2\x80\xA6", "Plot a bpftrace program's numbers\xE2\x80\xA6");
    cmd("py", "Tracy\xE2\x80\xA6", "Capture with Tracy\xE2\x80\xA6");
    cmd("pb", "build times\xE2\x80\xA6", "Read the build's times\xE2\x80\xA6");
    cmd("pf", "find slow build", "Find what makes the build slow");
    cmd("pn", "benchmark commands\xE2\x80\xA6", "Benchmark commands\xE2\x80\xA6");
    cmd("pN", "benchmark again", "Benchmark the same commands again");
    cmd("pL", "last benchmark", "Show the last benchmark of commands");
    cmd("pk", "keep bench results\xE2\x80\xA6", "Keep the benchmark results\xE2\x80\xA6");
    cmd("pK", "compare bench results\xE2\x80\xA6", "Compare benchmark results\xE2\x80\xA6");
    cmd("pz", "flame: zoom in", "Zoom the flame graph into the chosen function");
    cmd("pZ", "flame: zoom out", "Zoom the flame graph out");

    group("W", "waves");
    cmd("Wh", "pan left", "Waves: pan left");
    cmd("Wl", "pan right", "Waves: pan right");
    cmd("WH", "pan left a screen", "Waves: pan left a screen");
    cmd("WL", "pan right a screen", "Waves: pan right a screen");
    cmd("W=", "zoom in", "Waves: zoom in about the cursor");
    cmd("W-", "zoom out", "Waves: zoom out about the cursor");
    cmd("W0", "whole run", "Waves: show the whole run");
    cmd("Wj", "next row", "Waves: next row");
    cmd("Wk", "previous row", "Waves: previous row");
    cmd("WJ", "move row down", "Waves: move the row down");
    cmd("WK", "move row up", "Waves: move the row up");
    cmd("Wn", "next change", "Waves: next change of the row");
    cmd("WN", "previous change", "Waves: previous change of the row");
    cmd("W*", "next same value", "Waves: next time the row has the value at the cursor");
    cmd("W#", "previous same value", "Waves: previous time the row had the value at the cursor");
    cmd("W/", "add signal\xE2\x80\xA6", "Waves: add a signal\xE2\x80\xA6");
    cmd("Wm", "set marker\xE2\x80\xA6", "Waves: set a marker at the cursor\xE2\x80\xA6");
    cmd("W'", "go to marker\xE2\x80\xA6", "Waves: go to a marker\xE2\x80\xA6");
    cmd("Wv", "choose a stretch", "Waves: choose a stretch of time from the cursor");
    cmd("Wz", "zoom to stretch", "Waves: zoom to the stretch chosen, or from the cursor to the last marker");
    cmd("Wr", "next radix", "Waves: the row's next radix");
    cmd("Wa", "plot / values", "Waves: the row as a plot, or as its values");
    cmd("Wo", "open / close bus", "Waves: open or close the bus or the group");
    cmd("WV", "choose rows", "Waves: choose rows");
    cmd("Wg", "group rows", "Waves: group the rows chosen");
    cmd("Wd", "remove row", "Waves: remove the row");
    cmd("Wu", "undo rows", "Waves: undo the last change to the rows");
    cmd("Wy", "copy signal path", "Waves: copy the signal's path");
    cmd("WY", "copy value", "Waves: copy the value at the cursor");
    cmd("Ws", "declaration", "Waves: go to the signal's declaration");
    cmd("WD", "drivers & loads", "Waves: the signal's drivers and loads in the source");
    cmd("We", "name values\xE2\x80\xA6", "Waves: name the row's values\xE2\x80\xA6");
    cmd("Wx", "fixed point\xE2\x80\xA6", "Waves: the row in fixed point\xE2\x80\xA6");
    cmd("WR", "rename group\xE2\x80\xA6", "Waves: rename the group\xE2\x80\xA6");
    cmd("Wc", "colour rows\xE2\x80\xA6", "Waves: colour the rows\xE2\x80\xA6");
    cmd("Wp", "keep run to compare", "Waves: keep this run to compare");
    cmd("WP", "stop comparing", "Waves: stop comparing");
    cmd("WW", "save CSV / picture\xE2\x80\xA6", "Save the waves as CSV or a picture\xE2\x80\xA6");
    cmd("WB", "copy as a table", "Copy the waves as a table");
    cmd("WC", "compare with tab\xE2\x80\xA6", "Waves: compare with another wave tab\xE2\x80\xA6");
    cmd("W]", "next difference", "Waves: next difference from the run kept");
    cmd("W[", "previous difference", "Waves: previous difference from the run kept");
    cmd("Wf", "find next time\xE2\x80\xA6", "Waves: find the next time where\xE2\x80\xA6");
    cmd("WF", "find previous time\xE2\x80\xA6", "Waves: find the previous time where\xE2\x80\xA6");
    cmd("W;", "holds again", "Waves: the next time where it holds again");
    cmd("W,", "held before", "Waves: the previous time where it held");
    cmd("Wt", "next failed assertion", "Waves: next failed assertion");
    cmd("WT", "previous failed assertion", "Waves: previous failed assertion");
    cmd("WS", "spectrum", "Waves: spectrum of the row");
    cmd("Wb", "decode a protocol\xE2\x80\xA6", "Waves: decode a protocol\xE2\x80\xA6");
    cmd("WE", "signal from expression\xE2\x80\xA6", "Waves: add a signal from an expression\xE2\x80\xA6");
    cmd("Ww", "why this value", "Waves: why the signal has its value at the cursor");
    cmd("WI", "translate with script\xE2\x80\xA6", "Waves: translate with a script\xE2\x80\xA6");
    cmd("WM", "compare with model\xE2\x80\xA6", "Waves: compare with a model\xE2\x80\xA6");
    cmd("WX", "timing violations\xE2\x80\xA6", "Waves: mark timing violations from a log\xE2\x80\xA6");
    cmd("W)", "next violation", "Waves: next timing violation");
    cmd("W(", "previous violation", "Waves: previous timing violation");
    cmd("W!", "run scripts again", "Waves: run the tab's scripts and models again");
    cmd("W<", "narrower names", "Waves: narrow the names column");
    cmd("W>", "wider names", "Waves: widen the names column");

    group("T", "time (shared cursor)");
    cmd("Ta", "align with the cursor", "Align this tab's time with the shared cursor");
    cmd("Tl", "link (on / off)", "Link this tab's time cursor (on or off)");
    cmd("Ts", "shift\xE2\x80\xA6", "Shift this tab's time by\xE2\x80\xA6");
    cmd("Tc", "clear alignment", "Clear this tab's time alignment");
    cmd("Tt", "the time bus", "Show the time bus");

    group("R", "remote");
    cmd("Rc", "connect\xE2\x80\xA6", "Connect to a server\xE2\x80\xA6");
    cmd("Re", "any machine\xE2\x80\xA6", "Open a machine\xE2\x80\xA6");
    cmd("Rr", "reconnect", "Reconnect to the servers that dropped");
    cmd("Rl", "remote log", "Show the remote log");
    cmd("Rs", "stop agent", "Stop the agent on the server");
    cmd("RA", "agent's messages", "Show the agent's messages as a sequence diagram");
    cmd("Rd", "dev container", "Open in the dev container");
    cmd("RD", "rebuild container", "Rebuild the dev container");
    cmd("Rp", "forward port\xE2\x80\xA6", "Reach a port on the project's machine\xE2\x80\xA6");
    cmd("RP", "stop forwarding\xE2\x80\xA6", "Stop reaching a port on another machine\xE2\x80\xA6");
    cmd("Rm", "machine", "Show the machine");
    cmd("Rh", "who holds\xE2\x80\xA6", "Who holds a port or device\xE2\x80\xA6");
    cmd("Rz", "disk use", "Show the disk use");
    cmd("Rk", "containers", "Show the containers");
    cmd("RK", "open a container\xE2\x80\xA6", "Open a container\xE2\x80\xA6");
    cmd("Rw", "throwaway container\xE2\x80\xA6", "Open a throwaway container\xE2\x80\xA6");
    cmd("RW", "close throwaway", "Close the throwaway container");
    cmd("Ro", "ports", "Show the ports");
    cmd("Ru", "download\xE2\x80\xA6", "Download from another machine\xE2\x80\xA6");
    cmd("Rf", "fetch build", "Fetch the build's files from the project's machine");
    cmd("RF", "what is fetched", "Choose which files a remote build sends back");
    cmd("Ra", "salloc\xE2\x80\xA6", "Slurm: An interactive allocation\xE2\x80\xA6");
    cmd("RJ", "submit HTCondor job", "HTCondor: Submit the file as a job");
    cmd("Rj", "batch jobs", "Show the batch jobs");
    cmd("Rn", "job's node\xE2\x80\xA6", "Open a job's node\xE2\x80\xA6");
    cmd("RL", "WSL\xE2\x80\xA6", "Open a WSL distribution\xE2\x80\xA6");
    cmd("Rt", "keep a token\xE2\x80\xA6", "Keep a token in the keychain\xE2\x80\xA6");
    cmd("RT", "forget a token\xE2\x80\xA6", "Forget a token kept in the keychain\xE2\x80\xA6");
    cmd("Rv", "secrets shown / hidden", "Show or hide the secrets on screen");
    group("Rq", "requests (.http)");
    cmd("Rqo", "scratchpad", "Open the request scratchpad");
    cmd("Rqs", "send", "Send the request");
    cmd("Rqx", "stop", "Stop the request");
    cmd("Rqk", "keep a secret\xE2\x80\xA6", "Keep a secret for requests\xE2\x80\xA6");
    cmd("Rqf", "forget a secret\xE2\x80\xA6", "Forget a secret for requests\xE2\x80\xA6");
    group("RS", "share / pair");
    cmd("RSs", "share\xE2\x80\xA6", "Share this session\xE2\x80\xA6");
    cmd("RSj", "join\xE2\x80\xA6", "Join a shared session\xE2\x80\xA6");
    cmd("RSf", "follow\xE2\x80\xA6", "Follow someone in the session\xE2\x80\xA6");
    cmd("RSt", "show terminal", "Show the terminal to the session's guests, or stop");
    cmd("RSo", "guest reads only\xE2\x80\xA6", "Make a guest of the session read only, or let them edit\xE2\x80\xA6");
    cmd("RSr", "remove a guest\xE2\x80\xA6", "Remove a guest from the session\xE2\x80\xA6");
    cmd("RSc", "copy join string", "Copy the join string");
    cmd("RSx", "stop / leave", "Stop sharing, or leave the shared session");

    group("u", "ui");
    cmd("uw", "wrap", "Soft wrap (on or off)");
    cmd("uz", "zen", "Distraction-free mode (on or off)");
    cmd("up", "presentation", "Presentation mode (on or off)");
    cmd("ub", "blame", "Show or hide who changed each line (git blame)");
    cmd("ut", "theme\xE2\x80\xA6", "Choose a theme\xE2\x80\xA6");
    cmd("uY", "font\xE2\x80\xA6", "Choose a font\xE2\x80\xA6");
    cmd("ue", "side panel", "Show or hide the side panel");
    cmd("uv", "preview", "Preview beside the file (Markdown, a notebook, or an SVG's picture)");
    cmd("uV", "preview in place", "Preview in place of the file (on or off)");
    cmd("um", "run state machine", "Run the state machine");
    cmd("uT", "check timing diagram", "Check the timing diagram");
    cmd("uB", "block canvas", "Open the block canvas");
    cmd("uQ", "queue model", "Open the queue model");
    cmd("uM", "queue model: run\xE2\x80\xA6", "Set a measured run beside the queue model\xE2\x80\xA6");
    cmd("uP", "save diagram\xE2\x80\xA6", "Save the diagram as a picture or text\xE2\x80\xA6");
    cmd("u+", "bigger text", "Make the text bigger");
    cmd("u-", "smaller text", "Make the text smaller");
    cmd("u0", "reset text size", "Reset text size");
    cmd("u>", "split's text bigger", "Make this split's text bigger");
    cmd("u<", "split's text smaller", "Make this split's text smaller");
    cmd("u=", "split's text size reset", "Reset this split's text size");
    cmd("uL", "bigger interface", "Make the interface bigger");
    cmd("uS", "smaller interface", "Make the interface smaller");
    cmd("uR", "reset interface size", "Reset the interface size");
    cmd("uh", "highlight large file", "Highlight this large file anyway");
    cmd("uH", "large file: server and wrap", "Use the language server and soft wrap in this large file");
    cmd("uI", "next invisible character", "Go to the next invisible character");
    cmd("uX", "remove invisible characters", "Remove the invisible characters");
    cmd("ui", "inspector", "Show or hide the Inspector");

    group("H", "help");
    cmd("Hm", "the manual", "Open the manual");
    cmd("Hk", "the keys", "Show the keys");
    cmd("Ha", "about blit", "About blit");

    group("q", "quit / session");
    cmd("qq", "quit", "Quit");
    cmd("qw", "save all", "Save all");
    cmd("qc", "close tab", "Close the tab");
    return t;
}

// The menu's own in this window, before the plugins' keys.
std::vector<Leaf> own_tree() {
    std::vector<Leaf> t = leader_tree();
    if (g_notes) tree_for_notes(t);
    return t;
}

// The menu as shown: blit's own, with the plugins' keys (blit.menu.add)
// over it; made again when those change.
std::vector<Leaf> g_tree;
u64 g_tree_gen = ~u64{0};

const std::vector<Leaf>& tree() {
    if (g_tree.empty()) g_tree = own_tree();
    return g_tree;
}

void tree_sync(ScriptAccess& a) {
    const u64 gen = a.script_menu_gen();
    if (gen == g_tree_gen && !g_tree.empty()) return;
    g_tree_gen = gen;
    g_tree = own_tree();
    for (const ScriptMenuKey& m : a.script_menu_keys()) {
        if (m.keys.empty()) continue;
        std::erase_if(g_tree, [&](const Leaf& l) { return l.keys == m.keys; });  // (a plugin's key is over blit's own)
        Leaf l{m.keys, m.label, m.command, m.vim, nullptr};
        if (m.fn) l.run = [keys = m.keys](ScriptAccess& scripts, LeaderFeature&) { scripts.script_menu_run(keys); };
        else if (!m.group && m.command.empty() && m.vim.empty()) continue;
        // (Its groups, where blit has none: named for what is under them.)
        for (size_t n = 1; n < m.keys.size(); ++n) {
            if (is_cont(static_cast<u8>(m.keys[n]))) continue;  // (inside a character)
            const std::string pre = m.keys.substr(0, n);
            if (std::ranges::none_of(g_tree, [&](const Leaf& x) { return x.keys == pre; })) g_tree.push_back({pre, "more", {}, {}, nullptr});
        }
        g_tree.push_back(std::move(l));
    }
}

const Leaf* find_leaf(std::string_view keys) {
    for (const Leaf& l : tree())
        if (l.keys == keys) return &l;
    return nullptr;
}

// A command whose keys start a plugin's own: it runs before the rest of
// them is typed, so the plugin's never does. Null for keys that can be typed.
const Leaf* command_before(const ScriptMenuKey& m) {
    for (size_t n = 1; n < m.keys.size(); ++n)
        if (const Leaf* l = find_leaf(std::string_view(m.keys).substr(0, n)); l && !l->group()) return l;
    return nullptr;
}

// Whether keys are a path and one key more (a character, which may be several bytes).
bool one_under(std::string_view keys, std::string_view path) {
    if (keys.size() <= path.size() || !keys.starts_with(path)) return false;
    const std::string_view rest = keys.substr(path.size());
    return utf8_head(rest, 1).size() == rest.size();
}

// A path's keys, each by itself.
std::vector<std::string> keys_of(std::string_view path) {
    std::vector<std::string> out;
    while (!path.empty()) {
        out.emplace_back(utf8_head(path, 1));
        path.remove_prefix(out.back().size());
    }
    return out;
}

// A key as the menu shows it: Space as SPC.
std::string key_name(std::string_view k) {
    if (k == " ") return "SPC";
    return std::string(k);
}

// The keys under a prefix, in which-key's order: by the key, a letter's
// lower case before its upper, signs last.
struct Row {
    std::string key, label;
    bool group = false;
    std::string raw;  // the key as typed (the menu's own rows: a click takes it)
};
bool row_before(const Row& a, const Row& b) {
    auto rank = [](const std::string& k) {
        const unsigned char c = k.empty() ? 0 : static_cast<unsigned char>(k[0]);
        const int kind = k == "SPC" ? 0 : std::isalpha(c) ? 1 : std::isdigit(c) ? 2 : 3;
        return std::tuple(kind, std::tolower(c), std::isupper(c) ? 1 : 0, k);
    };
    return rank(a.key) < rank(b.key);
}

}  // namespace

struct LeaderFeature::Ui {
    bool open = false;
    std::string path;  // the keys typed after the leader
    // A prefix of Vim's waiting (what showcmd said), since when, and whether its menu shows.
    std::string prefix;
    u64 prefix_ns = 0;
    bool prefix_shown = false;
    int box[4] = {};  // (the tests: where the card was last drawn, x y w h in px)
    // Where each key's row and the heading's caps were drawn (px), for a
    // click: a row takes its key, a cap goes back up to it.
    struct Spot {
        int x, y, w, h;
        std::string keys;  // a row's key, or the path a cap stands for
    };
    std::vector<Spot> rows, caps;
    std::string hover;  // the row's key under the pointer
    // A group with more keys than the window has room for: shown a page
    // at a time (PageDown or Tab the next, PageUp or Shift+Tab the one
    // before), which page of how many, and the keys it was for.
    int page = 0, pages = 1;
    std::string paged;
    int win_h = 0;  // (the tests: the window's height then, px)
    std::set<std::string> told;  // the plugins' keys already said to be under a command
};

namespace {
constexpr u64 kPrefixDelayNs = 450'000'000;  // Vim's prefixes wait this long before their menu shows

// The leader key as typed text: "space" is " ", "none" or "" none.
std::string leader_char(const std::string& set) {
    std::string s = set;
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s.empty() || s == "none" || s == "off" || s == "false") return {};
    if (s == "space" || s == "spc" || s == " " || s == "<space>") return " ";
    if (s == "<leader>" || s == "backslash") return "\\";
    if (s == "comma") return ",";
    return std::string(utf8_head(set, 1));
}
}  // namespace

LeaderFeature::LeaderFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, ScriptAccess& scripts, FrameAccess& frame,
                             LayoutAccess& layout, InputAccess& input)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), scripts_(scripts), frame_(frame), layout_(layout), input_(input) {}
LeaderFeature::~LeaderFeature() = default;

LeaderFeature::Ui& LeaderFeature::menu() {
    if (!menu_) menu_ = std::make_unique<Ui>();
    return *menu_;
}

bool LeaderFeature::open() const { return menu_ && menu_->open; }

// Whether a leaf is offered here: its command one of the project's kinds of
// target has (an FPGA's only with an FPGA project...) and one for where the
// keyboard is (the wave tab's with one in front); Vim's keys with modes on;
// a group, while anything under it is.
static bool leaf_offered(InputAccess& a, const Leaf& l, bool modal) {
    if (!l.command.empty()) return a.command_offered(l.command);
    if (!l.vim.empty()) return modal;
    return true;
}
static bool offered(InputAccess& a, const Leaf& l, bool modal) {
    if (!l.group()) return leaf_offered(a, l, modal);
    for (const Leaf& x : tree())
        if (x.keys.size() > l.keys.size() && x.keys.starts_with(l.keys) && !x.group() && leaf_offered(a, x, modal)) return true;
    return false;
}
// The same for every leaf of the tree at once (by its place in it): each
// asked once, a group offered when anything under it is.
static std::vector<char> offered_all(InputAccess& a, bool modal) {
    const std::vector<Leaf>& t = tree();
    std::vector<char> ok(t.size(), 0);
    std::unordered_map<std::string_view, size_t> groups;
    for (size_t i = 0; i < t.size(); ++i)
        if (t[i].group()) groups.emplace(t[i].keys, i);
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i].group() || !leaf_offered(a, t[i], modal)) continue;
        ok[i] = 1;
        for (size_t n = 1; n < t[i].keys.size(); ++n)
            if (const auto g = groups.find(std::string_view(t[i].keys).substr(0, n)); g != groups.end()) ok[g->second] = 1;
    }
    return ok;
}

// Whether the leader key would open the menu now: modes on, nothing
// waiting on a key (a find box, a menu, a field), and the keyboard on the
// text in Normal mode with nothing typed toward a command.
bool LeaderFeature::ready() {
    if (!workspace_.config().modal || !input_.keys_free()) return false;
    const Doc* d = docs_.front_doc();
    if (!d || d->drawn_over()) return false;
    return input_.vim_leader_ready();
}

void LeaderFeature::begin() {
    tree_sync(scripts_);
    menu().open = true;
    menu_->path.clear();
    for (const ScriptMenuKey& m : scripts_.script_menu_keys())
        if (const Leaf* l = command_before(m); l && !m.group && menu_->told.insert(m.keys).second)
            status_.notify("The command menu's " + m.keys + ", a plugin's \"" + m.label + "\", can never run: " + l->keys + " is already \"" + l->label + "\"", 1);
    status_.redraw();
}

void LeaderFeature::end() {
    if (menu_) menu_->open = false;
    status_.redraw();
}

// The command menu's chord, the toolbar's button and the menu bar's item:
// it opens in any mode (and from anywhere), or shuts.
void LeaderFeature::toggle() {
    if (open()) return end();
    frame_.context_close();
    begin();
}

void LeaderFeature::for_notes() { g_notes = true; }

// Every command that has a key in the menu: its name and the keys after
// the menu's own, with its groups (blit's own tree, the plugins' left out; a code window's keys, in the Notes window too).
std::vector<LeaderFeature::CommandLeaf> LeaderFeature::command_tree() {
    std::vector<CommandLeaf> out;
    for (const Leaf& l : leader_tree()) {
        if (l.group()) out.push_back({l.keys, l.label, {}, true});
        else if (!l.command.empty()) out.push_back({l.keys, l.label, l.command, false});
    }
    return out;
}

void LeaderFeature::buffers() {
    // Every split's buffers (not a floating one's), the keyboard's first: its file's name.
    struct Spot {
        Pane* pane;
        size_t tab;
    };
    std::vector<Spot> spots;
    std::vector<std::string> items;
    Pane* const keys = input_.keys_split();
    for (int pass = 0; pass < 2; ++pass) {
        Pane* last = nullptr;
        size_t at = 0;
        layout_.each_tab_split([&](Pane* p, Doc& d, bool) {
            at = p == last ? at + 1 : 0;
            last = p;
            if (layout_.split_floating(p) || (pass == 0) != (p == keys)) return;
            std::string name = d.ed.path.empty() ? (d.title.empty() ? std::string("[No Name]") : d.title) : d.ed.path.substr(d.ed.path.rfind('/') + 1);
            if (d.ed.modified()) name += " [+]";
            spots.push_back({p, at});
            items.push_back(std::to_string(items.size() + 1) + "  " + name);
        });
    }
    status_.choose("Buffers", items, [this, spots](int i) {
        if (i < 0 || static_cast<size_t>(i) >= spots.size()) return;
        const Spot& s = spots[static_cast<size_t>(i)];
        bool there = false;
        layout_.each_tab_split([&](Pane* p, Doc&, bool) { there = there || p == s.pane; });
        if (!there) return;
        layout_.tab_focus_at(s.pane, s.tab);
        panels_.panel_focus(false);
        status_.redraw();
    });
}

// A key typed while the menu is open: deeper into a group, or what the key
// does; any other closes it (and says so).
void LeaderFeature::take(const std::string& key) {
    Ui& u = menu();
    const std::string keys = u.path + key;
    const Leaf* l = find_leaf(keys);
    if (l && !offered(input_, *l, workspace_.config().modal)) l = nullptr;
    if (!l) {
        end();
        std::string s;
        for (const std::string& k : keys_of(keys)) s += (s.empty() ? "" : " ") + key_name(k);
        status_.notify("Nothing under " + key_name(leader_char(workspace_.config().leader)) + " " + s);
        return;
    }
    if (l->group()) {
        u.path = keys;
        status_.redraw();
        return;
    }
    end();
    if (l->run) {
        l->run(scripts_, *this);
    } else if (!l->command.empty()) {
        if (!input_.command_by_title(l->command, RunBy::kMenu)) status_.notify("No command \"" + l->command + "\"", 1);
    } else if (!l->vim.empty() && workspace_.config().modal && !layout_.start_shown()) {
        input_.vim_keys(l->vim);
    }
    status_.redraw();
}

// For the keys' conflict report: each key of the plugins' (blit.menu.add)
// that is over one of blit's own, and what the menu's key itself shadows.
std::vector<KeyConflict> LeaderFeature::conflicts() {
    std::vector<KeyConflict> out;
    tree_sync(scripts_);
    const std::vector<Leaf> own = own_tree();
    const std::string key = leader_char(workspace_.config().leader);
    const std::string shown = key.empty() ? std::string("(none)") : key_name(key);
    for (const ScriptMenuKey& m : scripts_.script_menu_keys())
        for (const Leaf& l : own)
            if (l.keys == m.keys) out.push_back({{}, shown + " " + m.keys + "  a plugin's \"" + m.label + "\" is over blit's \"" + l.label + "\"", m.where, true, {}, {}});
    for (const ScriptMenuKey& m : scripts_.script_menu_keys())
        if (const Leaf* l = command_before(m); l && !m.group)
            out.push_back({{}, shown + " " + m.keys + "  a plugin's \"" + m.label + "\" can never run: " + shown + " " + l->keys + " is already \"" + l->label + "\"", m.where, false, {}, {}});
    // (A mapping that starts with the menu's key never runs: the menu opens first.)
    if (!key.empty() && workspace_.config().key_leader != key)
        for (const LedMap& m : input_.maps_led_by(key))
            out.push_back({{}, m.lhs + " (" + (ScriptUi::is_setup(m.owner) ? ScriptUi::owner_said(m.owner) : m.owner.empty() ? std::string("init.lua") : "plugin " + m.owner) + "): the menu opens on " + shown +
                                   " first, so this mapping never runs (editor.leader sets the menu's key)", m.where, false, {}, {}});
    return out;
}

bool LeaderFeature::text(const char* text) {
    const std::string_view t(text);
    if (open()) {
        take(std::string(t));
        return true;
    }
    const std::string key = leader_char(workspace_.config().leader);
    // (A key the mappings' <leader> stands for is theirs.)
    if (!key.empty() && t == key && workspace_.config().key_leader != key && ready()) {
        begin();
        return true;
    }
    return false;
}

bool LeaderFeature::key(const SDL_KeyboardEvent& k) {
    if (!open()) return false;
    Ui& u = menu();
    const bool mods = k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT);
    if (k.key == SDLK_ESCAPE || (k.key == SDLK_C && (k.mod & SDL_KMOD_CTRL)) || (k.key == SDLK_LEFTBRACKET && (k.mod & SDL_KMOD_CTRL))) {
        end();
        return true;
    }
    if (k.key == SDLK_BACKSPACE && !mods) {  // up a level, or out
        if (u.path.empty()) end();
        else u.path.resize(u.path.size() - keys_of(u.path).back().size());
        status_.redraw();
        return true;
    }
    if (k.key == SDLK_RETURN && !mods) return true;
    if (!mods && (k.key == SDLK_PAGEDOWN || k.key == SDLK_PAGEUP || k.key == SDLK_TAB)) {  // (another page of a long group)
        const bool back = k.key == SDLK_PAGEUP || (k.key == SDLK_TAB && (k.mod & SDL_KMOD_SHIFT));
        if (u.pages > 1) u.page = (u.page + (back ? u.pages - 1 : 1)) % u.pages;
        status_.redraw();
        return true;
    }
    // Keys with text come as text; chords close it, and go where they would
    // have (but the menu's own chord only closes it).
    if (mods) {
        end();
        return std::ranges::contains(input_.commands_with_key(k), std::string("Open the command menu"));
    }
    return true;
}

// For the tests and the screenshots: the leader opened, and keys after it.
void LeaderFeature::press(const std::string& keys) {
    if (!open()) begin();
    for (const std::string& k : keys_of(keys)) {
        if (!open()) break;
        take(k);
    }
}

std::string LeaderFeature::dump(bool want_box) {
    std::string out;
    if (!open()) return "closed";
    if (want_box) {  // (where the card was drawn, beside what: in points)
        auto p = [&](int px) { return std::to_string(static_cast<int>(std::lround(px / frame_.density()))); };
        const int* b = menu_->box;
        return "card " + p(b[0]) + "-" + p(b[0] + b[2]) + " | room " + p(frame_.chrome_left_px()) + "-" + p(frame_.window_px_w() - frame_.right_px()) + " | window " + p(frame_.window_px_w()) + " | height " + p(b[1]) +
               "-" + p(b[1] + b[3]) + " of " + p(menu_->win_h) + " | page " + std::to_string(menu_->page + 1) + " of " + std::to_string(menu_->pages);
    }
    tree_sync(scripts_);
    const std::string lc = leader_char(workspace_.config().leader);
    out = key_name(lc.empty() ? std::string("\\") : lc) + menu_->path + ":";
    const std::vector<char> ok = offered_all(input_, workspace_.config().modal);
    for (size_t i = 0; i < tree().size(); ++i) {
        const Leaf& l = tree()[i];
        if (ok[i] && one_under(l.keys, menu_->path))
            out += " " + l.keys.substr(menu_->path.size()) + "=" + (l.group() ? "+" : "") + l.label;
    }
    return out;
}

// Every command the menu names that the command search does not have: none.
std::string LeaderFeature::check() {
    std::string out;
    tree_sync(scripts_);
    for (const Leaf& l : tree())
        if (!l.command.empty() && !input_.command_exists(l.command)) out += l.keys + ": " + l.command + "\n";
    // Every key in it once (a second entry with the same keys could never be
    // reached: the first one found is the one run), and every key's shorter
    // keys a group (a command there would run before the rest is typed).
    {
        std::unordered_map<std::string_view, const Leaf*> seen;
        for (const Leaf& l : tree())
            if (const auto [it, fresh] = seen.emplace(l.keys, &l); !fresh)
                out += "twice: " + key_name(l.keys) + " is \"" + it->second->label + "\" and \"" + l.label + "\"\n";
        for (const Leaf& l : tree())
            for (size_t n = 1; n < l.keys.size(); ++n) {
                if (is_cont(static_cast<u8>(l.keys[n]))) continue;
                const auto g = seen.find(std::string_view(l.keys).substr(0, n));
                if (g == seen.end()) out += "no group: " + l.keys.substr(0, n) + " (over " + l.keys + ")\n";
                else if (!g->second->group()) out += "under a command: " + l.keys + " is under \"" + g->second->label + "\" (" + l.keys.substr(0, n) + ")\n";
            }
    }
    // ...and every command that the menu leaves out: none (the menu's own
    // chord and the menu bar open it, so it needs no key in it).
    std::unordered_set<std::string_view> have;
    for (const Leaf& l : tree())
        if (!l.command.empty()) have.insert(l.command);
    for (size_t i = 0; i < input_.command_count(); ++i) {
        const std::string& t = input_.command_title(i);
        if (t != "Open the command menu" && !have.contains(t)) out += "not in the menu: " + t + "\n";
    }
    out += input_.command_needs_check();  // (and every name an area says something of, or a name a command had, is a command)
    return out;
}

// What Vim waits on, with its count and register left out: "g", "z", "[",
// "]", "^W", "gr", or an operator; "" for none we have keys to show for.
static std::string vim_prefix(const std::string& shown) {
    size_t i = 0;
    if (i < shown.size() && shown[i] == '"') i = std::min(shown.size(), i + 2);
    while (i < shown.size() && std::isdigit(static_cast<unsigned char>(shown[i]))) ++i;
    std::string p = shown.substr(i);
    if (p == "g" || p == "z" || p == "[" || p == "]" || p == "^W" || p == "gr" || p == "d" || p == "c" || p == "y" || p == ">" || p == "<" || p == "=") return p;
    return {};
}

int LeaderFeature::wait_ms() const {
    if (!menu_ || menu_->open || menu_->prefix.empty() || menu_->prefix_shown) return -1;
    const u64 now = now_ns(), due = menu_->prefix_ns + kPrefixDelayNs;
    return now >= due ? 0 : static_cast<int>((due - now) / 1'000'000) + 1;
}

// The menu: a card along the bottom, in the UI face. Its heading (the
// keys typed so far on key caps, and where they lead), the keys under
// them in columns, a group's name in the accent with a chevron, and its
// own keys at the foot.
void LeaderFeature::layout(int w, int h, FrameDesc& fd) {
    if (!frame_.painter() || fd.popup_count >= std::size(fd.popups)) return;
    Ui& u = menu();
    tree_sync(scripts_);
    // Vim's prefix, noticed as the frames go: its menu after a moment.
    std::string prefix;
    if (workspace_.config().modal && !u.open && input_.keys_free()) prefix = vim_prefix(input_.vim_showcmd());
    if (prefix != u.prefix) {
        u.prefix = prefix;
        u.prefix_ns = now_ns();
        u.prefix_shown = false;
    }
    const bool hints = !u.prefix.empty() && now_ns() >= u.prefix_ns + kPrefixDelayNs;
    if (!u.open && !hints) return;
    u.prefix_shown = hints;
    UiPaint* painter = frame_.painter();
    if (!painter || !painter->ok()) return;
    UiPaint& ui = *painter;
    const UiChrome c = frame_.chrome();

    std::vector<Row> rows;
    std::vector<std::string> trail;
    std::string title;
    const std::string lead = key_name(leader_char(workspace_.config().leader).empty() ? std::string("\\") : leader_char(workspace_.config().leader));
    if (u.open) {
        const std::vector<char> ok = offered_all(input_, workspace_.config().modal);
        for (size_t i = 0; i < tree().size(); ++i) {
            const Leaf& lf = tree()[i];
            if (ok[i] && one_under(lf.keys, u.path))
                rows.push_back({key_name(lf.keys.substr(u.path.size())), lf.label, lf.group(), lf.keys.substr(u.path.size())});
        }
        trail.push_back(lead);
        for (const std::string& k : keys_of(u.path)) trail.push_back(key_name(k));
        const Leaf* here = u.path.empty() ? nullptr : find_leaf(u.path);
        title = here ? here->label : "Commands";
        if (!title.empty()) title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
    } else {
        std::span<const Hint2> list;
        if (u.prefix == "g") list = kHintsG, title = "Go to, and g's";
        else if (u.prefix == "gr") list = kHintsGr, title = "Language server";
        else if (u.prefix == "z") list = kHintsZ, title = "Folds and the view";
        else if (u.prefix == "[") list = kHintsBracket, title = "Previous";
        else if (u.prefix == "]") list = kHintsBracket, title = "Next";
        else if (u.prefix == "^W") list = kHintsWindow, title = "Window";
        else list = kHintsOperator, title = "Motions and text objects";
        for (const Hint2& hnt : list) rows.push_back({hnt.key, hnt.what, std::string_view(hnt.what).starts_with("+"), {}});
        for (Row& r : rows)
            if (r.group) r.label.erase(0, 1);
        trail.push_back(u.prefix == "^W" ? "C-w" : u.prefix);
    }
    std::ranges::stable_sort(rows, row_before);

    const float key_pt = 11.5f, label_pt = 12.5f;
    const int cap_h = frame_.pt(20), row_h = frame_.pt(25), pad = frame_.pt(18);
    int key_w = 0, label_w = frame_.pt(60);
    for (const Row& r : rows) {
        key_w = std::max(key_w, ui.text_w(r.key, key_pt, true));
        label_w = std::max(label_w, ui.text_w(r.label, label_pt) + (r.group ? frame_.pt(16) : 0));
    }
    label_w = std::min(label_w, frame_.pt(190));
    const int cap_w = std::max(frame_.pt(22), key_w + frame_.pt(12));
    const int col_w = cap_w + frame_.pt(10) + label_w + frame_.pt(22);
    // (As many columns as the room beside the side panel and the right
    // strip takes, not the window's: the card is centred in that room and
    // never runs past either side of it, nor past the window.)
    const int left = frame_.chrome_left_px(), right = w - frame_.right_px();
    const int room = std::max(right - left, frame_.pt(200));
    const int most = std::min(room - frame_.pt(80), frame_.pt(1180)) - 2 * pad;
    const int ncol = std::clamp(most / std::max(1, col_w), 1, 6);
    const int head_h = frame_.pt(30), foot_h = frame_.pt(26);
    // (Rows as many as the window has room for under the toolbar; more
    // than that go to further pages.)
    const int chrome_h = pad + head_h + frame_.pt(12) + frame_.pt(10) + foot_h + frame_.pt(12);
    const int fit = std::max(3, (h - frame_.status_px() - frame_.vim_px() - frame_.toolbar_px() - frame_.pt(28) - chrome_h) / std::max(1, row_h));
    const size_t per_page = static_cast<size_t>(ncol) * static_cast<size_t>(fit);
    const std::string page_of = (u.open ? u.path : u.prefix) + "/" + std::to_string(rows.size());
    if (u.paged != page_of) u.paged = page_of, u.page = 0;
    u.pages = std::max<int>(1, static_cast<int>((rows.size() + per_page - 1) / per_page));
    u.page = std::clamp(u.page, 0, u.pages - 1);
    const size_t total = rows.size();
    if (u.pages > 1) {
        const size_t from = static_cast<size_t>(u.page) * per_page;
        rows.erase(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(std::min(from, rows.size())));
        if (rows.size() > per_page) rows.resize(per_page);
    }
    const int nrow = std::max(1, static_cast<int>((rows.size() + static_cast<size_t>(ncol) - 1) / static_cast<size_t>(ncol)));
    const int card_w = std::min(std::max(frame_.pt(420), ncol * col_w - frame_.pt(22) + 2 * pad), std::max(room - frame_.pt(16), frame_.pt(200)));
    const int card_h = chrome_h + (u.pages > 1 ? fit : nrow) * row_h;
    u.win_h = h;
    const int x0 = std::clamp(left + (right - left - card_w) / 2, 0, std::max(0, w - card_w)), y0 = std::max(frame_.toolbar_px(), h - frame_.status_px() - frame_.vim_px() - card_h - frame_.pt(14));
    u.box[0] = x0, u.box[1] = y0, u.box[2] = card_w, u.box[3] = card_h;
    u.rows.clear();
    u.caps.clear();
    if (u.open) paint_ground(fd, PaintPart::kLeader, {0, 0, w, h}, "shuts it");
    if (u.open) paint_hit(fd, PaintPart::kLeader, {x0, y0, x0 + card_w, y0 + card_h}, "card");

    static constexpr u32 kNone = 0;
    Popup& p = fd.popups[fd.popup_count++];
    p = Popup{};
    p.x = x0, p.y = y0, p.w = card_w, p.h = card_h;
    p.cols = p.rows = 1;
    p.cells = &kNone;
    p.pad_x = p.w;
    p.border_px = static_cast<float>(std::max(1, frame_.pt(1)));
    p.radius = frame_.look().pill;
    p.shadow = frame_.look().shadow > 0 ? static_cast<float>(frame_.pt(6)) : 0;
    p.shadow_dy = static_cast<float>(frame_.pt(2));
    ui.over_popups();
    ui.clip(x0, y0, x0 + card_w, y0 + card_h);
    auto cap = [&](int x, int y, const std::string& k, bool lit) {
        const int cw2 = std::max(frame_.pt(22), ui.text_w(k, key_pt, true) + frame_.pt(12));
        // (A key: the accent on its faint wash; the one just pressed filled with it.)
        ui.rect(x, y + (row_h - cap_h) / 2, cw2, cap_h, lit ? c.accent : c.wash, static_cast<float>(frame_.pt(3)));
        ui.text_mid(x + cw2 / 2, y + (row_h - cap_h) / 2, cap_h, k, key_pt, lit ? c.on_accent : c.accent, true);
        return cw2;
    };
    // The heading.
    {
        int x = x0 + pad;
        const int y = y0 + pad;
        ui.icon(UiIcon::kKeyboard, x, y + (head_h - frame_.pt(18)) / 2, frame_.pt(18), c.accent);
        x += frame_.pt(28);
        const std::vector<std::string> typed = u.open ? keys_of(u.path) : std::vector<std::string>();
        std::string to;  // (the path a cap goes back to)
        for (size_t i = 0; i < trail.size(); ++i) {
            if (i > 0 && i <= typed.size()) to += typed[i - 1];
            const int cw2 = cap(x, y + (head_h - row_h) / 2, trail[i], i + 1 == trail.size());
            if (u.open) u.caps.push_back({x, y + (head_h - row_h) / 2, cw2, row_h, to});
            if (u.open) paint_hit(fd, PaintPart::kLeader, {x, y + (head_h - row_h) / 2, x + cw2, y + (head_h - row_h) / 2 + row_h}, "key", trail[i]);
            x += cw2 + frame_.pt(5);
        }
        ui.text(x + frame_.pt(6), y, head_h, title, 15, c.text, true, card_w / 2);
        const std::string n = std::to_string(total) + (total == 1 ? " key" : " keys") +
                              (u.pages > 1 ? " \xC2\xB7 page " + std::to_string(u.page + 1) + " of " + std::to_string(u.pages) : std::string());
        ui.text_end(x0 + card_w - pad, y, head_h, n, 11.5f, c.muted);
        ui.rect(x0 + pad, y + head_h + frame_.pt(5), card_w - 2 * pad, std::max(1, frame_.pt(1)), c.line);
    }
    // The keys, in columns down then across.
    const int top = y0 + pad + head_h + frame_.pt(12);
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        const int col = static_cast<int>(i) / nrow, rr = static_cast<int>(i) % nrow;
        const int x = x0 + pad + col * col_w, y = top + rr * row_h;
        if (u.open) {
            u.rows.push_back({x - frame_.pt(6), y, col_w - frame_.pt(10), row_h, r.raw});
            paint_hit(fd, PaintPart::kLeader, {x - frame_.pt(6), y, x + col_w - frame_.pt(16), y + row_h}, "command", r.label);
            if (r.raw == u.hover) ui.rect(x - frame_.pt(6), y, col_w - frame_.pt(10), row_h, c.active, static_cast<float>(frame_.pt(4)));
        }
        const int kw = std::max(frame_.pt(22), ui.text_w(r.key, key_pt, true) + frame_.pt(12));
        cap(x + cap_w - kw, y, r.key, false);
        const int lx = x + cap_w + frame_.pt(10);
        if (r.group) {
            const int tw = ui.text(lx, y, row_h, r.label, label_pt, c.purple, true, label_w - frame_.pt(16));
            ui.icon(UiIcon::kChevronRight, lx + tw + frame_.pt(3), y + (row_h - frame_.pt(11)) / 2, frame_.pt(11), c.purple);
        } else {
            ui.text(lx, y, row_h, r.label, label_pt, c.text, false, label_w);
        }
    }
    // The foot: what this is, and its own keys.
    {
        const int y = y0 + card_h - frame_.pt(12) - foot_h;
        ui.rect(x0 + pad, y - frame_.pt(5), card_w - 2 * pad, std::max(1, frame_.pt(1)), c.line);
        const std::string say = u.open ? (u.path.empty() ? "Every command, by its first letter: type it or click it" : "Backspace or the key above goes up a level") : "Vim is waiting for the next key";
        int x = x0 + card_w - pad;
        std::vector<std::pair<std::string, std::string>> keys =
            u.open ? std::vector<std::pair<std::string, std::string>>{{lead + " :", "every command"}, {"Esc", "close"}, {"\xE2\x8C\xAB", "back"}}
                   : std::vector<std::pair<std::string, std::string>>{{"Esc", "cancel"}};
        if (u.open && u.pages > 1) keys.insert(keys.begin(), {"Tab", "more"});
        for (const auto& [k, what] : keys) {
            const int ww = ui.text_w(what, 11.5f);
            x -= ww;
            ui.text(x, y, foot_h, what, 11.5f, c.muted);
            const int kw = std::max(frame_.pt(20), ui.text_w(k, 10.5f, true) + frame_.pt(10));
            x -= frame_.pt(5) + kw;
            ui.rect(x, y + (foot_h - frame_.pt(18)) / 2, kw, frame_.pt(18), c.active, static_cast<float>(frame_.pt(4)));
            ui.text_mid(x + kw / 2, y + (foot_h - frame_.pt(18)) / 2, frame_.pt(18), k, 10.5f, c.text, true);
            x -= frame_.pt(16);
        }
        // (A narrow card has room for its keys alone: they say as much.)
        if (x0 + pad + ui.text_w(say, 11.5f) <= x) ui.text(x0 + pad, y, foot_h, say, 11.5f, c.muted);
    }
    ui.unclip();
}

// A click on the open menu: a row takes its key (deeper, or what it does),
// a cap of the heading goes back up to it; one outside the card shuts it
// (and is the menu's: the click that shut it does nothing else).
bool LeaderFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (!open()) return false;
    Ui& u = menu();
    const int wx = static_cast<int>(b.x * frame_.density()), wy = static_cast<int>(b.y * frame_.density());
    auto in = [&](const Ui::Spot& s) { return wx >= s.x && wx < s.x + s.w && wy >= s.y && wy < s.y + s.h; };
    if (wx < u.box[0] || wx >= u.box[0] + u.box[2] || wy < u.box[1] || wy >= u.box[1] + u.box[3]) {
        end();
        return true;
    }
    if (b.button != SDL_BUTTON_LEFT) return true;
    for (const Ui::Spot& s : u.caps)
        if (in(s)) {
            u.path = s.keys;
            u.hover.clear();
            status_.redraw();
            return true;
        }
    for (const Ui::Spot& s : u.rows)
        if (in(s)) {
            const std::string key = s.keys;
            u.hover.clear();
            take(key);
            return true;
        }
    return true;
}

bool LeaderFeature::mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!open()) return false;
    Ui& u = menu();
    const int wx = static_cast<int>(m.x * frame_.density()), wy = static_cast<int>(m.y * frame_.density());
    std::string hover;
    for (const Ui::Spot& s : u.rows)
        if (wx >= s.x && wx < s.x + s.w && wy >= s.y && wy < s.y + s.h) hover = s.keys;
    if (hover != u.hover) {
        u.hover = hover;
        status_.redraw();
    }
    return wx >= u.box[0] && wx < u.box[0] + u.box[2] && wy >= u.box[1] && wy < u.box[1] + u.box[3];
}

// For the tests: a click on the row of a key of the open menu ("" for the
// heading's first cap, the top), as the pointer would make it where it was
// drawn. False if no row (or cap) is there.
bool LeaderFeature::click(const std::string& key) {
    if (!open()) return false;
    const Ui& u = menu();
    const std::vector<Ui::Spot>& list = key.empty() ? u.caps : u.rows;
    for (const Ui::Spot& s : list)
        if (s.keys == key) {
            SDL_MouseButtonEvent b{};
            b.button = SDL_BUTTON_LEFT;
            b.x = static_cast<float>(s.x + s.w / 2) / frame_.density();
            b.y = static_cast<float>(s.y + s.h / 2) / frame_.density();
            mouse_down(b);
            return true;
        }
    return false;
}

}  // namespace blit
