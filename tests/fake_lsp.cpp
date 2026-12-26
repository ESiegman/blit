// A language server with predictable answers, for the tests and benchmarks.
//
//   blit_fakelsp [--utf8] [--full] [--slow MS] [--late MS] [--die-after N] [--items N] [--quiet]
//                [--pull] [--workspace] [--no-prepare] [--default-rename] [--changes] [--noise]
//                [--close-input MS] [--hints-once] [--index MS] [--defs open|all] [--hold-defs] [--comments] [--name NAME]
//                [--opened FILE] [--section NAME] [--configured FILE] [--signed] [--no-format] [--no-range]
//
// --utf8        agree to count columns in bytes (the default is UTF-16)
// --full        ask for the whole document on every change
// --slow MS     wait that long before every answer
// --late MS     wait that long before answering with edits (a rename, code
//               actions, an action resolved), reading nothing meanwhile
// --die-after N exit without a word after N messages
// --crash-once FILE  the first time (FILE not there yet: it is made), crash
//               (abort) after the document opens; started again, a server
//               as any other
// --say         say an error to the user (twice), a note, and ask a question
//               with an action (window/showMessage, showMessageRequest),
//               then say what was chosen
// --items N     pad completion lists to N items
// --unasked     report no problems, and yet offer a fix wherever actions are asked for
// --no-answer   never answer a command it is asked to run
// --quiet       send diagnostics when a document opens, but not on changes
// --pull        send no diagnostics: they are asked for (textDocument/diagnostic)
// --checks      --pull, and what a build of its own finds is sent by itself, once,
//               as a document opens ("found BUILD" at each BUILD), and is in no
//               answer: as rust-analyzer and `cargo check`. The first time it is
//               asked it gives up, to be asked again (ServerCancelled)
// --workspace   and the whole project's too (workspace/diagnostic): its folder's
//               files that are not open
// --no-prepare  rename without saying first what would be renamed
// --default-rename  say first only that the word there is what would be renamed
//               ({"defaultBehavior": true})
// --changes     workspace edits as "changes" (by file) rather than "documentChanges"
// --rename-file a rename renames the document's file too, to the new name
//               (as a Java class's): a "rename" resource operation after the edits
// --moves FILE  ask to hear of *.cpp files renamed: before one is, the whole
//               word its name is (without the extension) becomes the new
//               name everywhere, as an import's; a line to FILE for each
//               ("will a.cpp b.cpp", "did a.cpp b.cpp"). Late with --late
// --many        two more actions on a word, whose edits are to every file that has
//               it: "Say it louder" (an exclamation mark after it) as an edit, and
//               "Say it louder, by command", asked for with workspace/applyEdit; the
//               answer to that is said back ("fake: applied true")
// --noise       print a line of its own on its output before every message (as
//               servers that log to stdout do)
// --close-input MS  once nothing has come for MS ms, close its input and keep
//               its output open for two seconds more, saying nothing
// --hints-once  answer inlay hints the first time, and with an error after
// --index MS    index the project as clangd does, saying so through $/progress:
//               begun ("indexing", "1/2") once initialized, ended MS ms later
// --defs open|all  find definitions as clangd does: the first line the word
//               is on that ends in "{", in the open documents (as clangd
//               with its index off) or in the project's files that are not
//               open too (as a partly built index); where there is none,
//               where it is declared (as a declaration answers)
// --hold-defs   where a word is defined is said only once a document is to be
//               formatted, just before the answer to that
// --postfix     offer templates of its own after a dot, as rust-analyzer does
//               (snippets if and return), and a method not()
// --words       complete the names in the document too, each "from NAME"
// --comments    send each // comment as a comment token too (as some servers do)
// --name NAME   what diagnostics give as their source (default "fake")
// --signed      its NAME after each code action's title ("Make it capitals
//               (lint)"), after each line it formats (" // lint"), in the
//               comment its command adds and after the word it makes
//               capitals ("SHARED_lint"), so a test can tell which of a
//               file's servers answered
// --commands FILE  add a line to FILE for each command it is asked to run:
//               its name and its arguments as JSON
// --no-format   no formatting (as basedpyright and slang-server)
// --no-range    formats whole documents only (as many servers)
// --no-navigation  no hover, definitions, references, other places, uses,
//               outline, project symbols or hierarchies (as Ruff); with
//               --signed, its hover ends "(NAME)"
// --functions   its hover says that a name is a function (as clangd: "### function `NAME`")
// --structs     its hover says that a name is a struct
// --no-types    no type hierarchy (as pyright)
// --use-kinds   the uses of a name with what each does, read or written (as
//               pyright)
// --opened FILE add a line to FILE for each document opened: the language
//               it was said to be in (languageId), and its file's name
// --section NAME  a setting it asks for (workspace/configuration) once
//               initialized, and again whenever it is told the settings
//               changed, as pyright does (more than one: each; none given:
//               "fake.level")
// --once        never asks again: its settings are those it started with (ty)
// --configured FILE  add a line to FILE for each answer: "NAME = value"
// --heard FILE add a line to FILE for each workspace/didChangeConfiguration:
//               its settings as JSON (clangd's compilationDatabaseChanges)
// --started FILE  write to FILE the arguments it was started with (one a
//               line), then its initializationOptions
// --log         once initialized, a line on its error output and a
//               window/logMessage, as servers log for people
// --watch FILE  once initialized, ask to hear of files changing
//               (client/registerCapability): *.toml and *.watched under its
//               folder, and keep.me anywhere only as it is made or taken
//               away; add a line to FILE for each one heard of: its type
//               (1 made, 2 changed, 3 taken away) and its path under the folder;
//               FILE.registered made once blit has answered the registration
//
// It keeps every document it is sent. What it does with one:
//   diagnostics  (NOTNEEDED: a hint tagged Unnecessary, with its rule's page;
//                OLDCALL: a warning tagged Deprecated)
//                one for every ERROR, WARN, INFO and HINT in the text, plus a
//                hint at the very start whose message is "text:" and a hash
//                of the server's copy of the document, so a test can tell
//                whether the copy is right; a WARN says it has a fix; a
//                NOVIABLE is clangd's call that matches no function, its
//                candidate (the first DECL) a related place, where the
//                client takes those
//   completion   a fixed vocabulary, replacing the word before the cursor
//                (and a closing quote after it, put back after the word)
//                (delta's documentation given only by completionItem/resolve;
//                vector's #include at the top, in a document with TWOLINES
//                in it as two edits of one place)
//   code lenses  on each line with LENS in it: "Comment above" (fake.comment,
//                its own command), "Show uses" (filled in by codeLens/resolve:
//                editor.action.showReferences) and "$(play) Client only"
//                (fake.client, a command it does not run); on each with PICK,
//                slang-server's client commands: "Pick one" (slang.quickPick
//                of alpha and beta, then fake.chosen with the value, which
//                puts "// chose VALUE" at the top) and "Where"
//                (slang.showLocation, the first line's fifth column)
//   commands     fake.places answers with the first two lines' places,
//                fake.echo with its arguments; fake.show asks the client to
//                show the document's second line, third column
//                (window/showDocument)
//   links        each "https://..." a link to itself; GO:NAME (up to a space)
//                to the file NAME beside the document, at line 2 column 3
//                ("#L2,3"); LATE to https://late.example/, its target filled
//                in only by documentLink/resolve
//   hover        a description of the word under the cursor (thirty rows of
//                it for "tall")
//   signature    one signature, for the call the cursor is in
//   definition   the first place the word appears ("twice": every place, a list)
//   references   every place the word appears, in the open documents and in
//                the files of the project's folder that are not open
//   implementation  every place after the first, as LocationLinks
//   type definition the last place the word appears, as one Location (not a list)
//   declaration  the first place in a header (a file ending .h or .hpp, open
//                or in the project's folder) the word appears, else the
//                first place in the document, as a list of one
//   highlight    every place the word appears in the document (of no kind
//                said, but with --use-kinds)
//   symbols      a line starting "struct NAME" or "class NAME", with the
//                functions inside it as its children; a line "TYPE NAME(...) {"
//                is a function (the outline nested, the project's flat, those
//                whose name has what was asked in it, ignoring case, in the
//                open documents and the files of the project's folder that
//                are not open)
//   switch       clangd's other half: .cpp and .hpp swapped, src/ and
//                include/ too (null when the file is neither)
//   rename       those places, renamed (not ERROR, which cannot be)
//   formatting   blanks at the ends of lines go, and runs of blanks in them
//                become one; a line with FMTOPTS in it says the options sent
//                (tabSize, spaces or tabs); one of FMTPLACE alone is three
//                edits at its start: "one " put in, "two " put in, and
//                "three" in its place
//   code actions (only source.organizeImports asked for: IMPORTS to SORTEDn,
//                n the triggerKind)
//                WARN to NOTE (a fix, with an edit), the word in capitals
//                (resolved on asking), and a comment above the line (a
//                command, whose edit the server asks for with applyEdit)
//   inlay hints  "first:", "second:", "third:" before call's arguments, and
//                ": int" after a name that follows "auto "
//   tokens       Widget a type, a word starting p_ a parameter, call a
//                function, a word all in capitals (not the four above) a
//                macro; whole or as a change to the last list. As clangd
//                does, each line the preprocessor would leave out (between
//                the directives) is a comment, whole: no macro is defined,
//                so #ifdef, #if defined(...) and #if 0 are not taken, and
//                #ifndef, #if 1 and #else (after none taken) are
#include <dirent.h>
#include <poll.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <tuple>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"

using namespace blit;
using json::Value;

namespace {

bool utf16 = true;
bool related = false;  // the client takes relatedInformation (else, as clangd, none is sent)
int sync_kind = 2;
int slow_ms = 0, late_ms = 0, close_input_ms = 0, index_ms = -1;
long long index_end = -1;  // when the indexing under way ends (ms of the steady clock; -1: none under way)
long die_after = -1;
std::string crash_once;  // --crash-once
bool say = false;        // --say
long pad_items = 0;
bool rename_file = false;
std::string moves_log;  // --moves
bool many = false;
bool unasked = false, no_answer = false;
bool quiet = false, pull = false, checks = false, workspace = false, prepare = true, by_changes = false, noise = false, default_rename = false, hints_once = false, log_lines = false;
bool comment_tokens = false;
bool postfix_items = false;
bool own_words = false;  // (--words: the names in its own document completed too)
bool signed_answers = false, no_format = false, no_range = false, no_navigation = false;
std::string hover_kind;  // (what its hover says a name is: --functions, --structs)
bool no_types = false, use_kinds = false;
std::string commands_log;
long hints_answered = 0;
long handled = 0;
std::string source = "fake";
std::string defs;  // --defs: "open" or "all"
bool hold_defs = false;  // --hold-defs
bool holding = false;    // (the answer being made now is held back)
std::string held;        // the answer held back
std::string opened_log;  // --opened
std::string watch_log;   // --watch
std::vector<std::string> sections;  // --section (none given: "fake.level")
std::string configured_log;        // --configured
std::string started_log;           // --started
std::string heard_log;             // --heard
bool settings_once = false;        // --once

struct Document {
    std::string text;
    long version = 0;
    std::vector<unsigned> tokens;  // the last semantic tokens sent
    long tokens_id = 0;
};
std::map<std::string, Document> docs;
std::string root_path, config_value = "unset";
long next_result = 1;

// The document a request is about; text and uri point at it.
std::string text, uri;
void select(const std::string& u) {
    uri = u;
    text = docs[u].text;
}

bool read_message(std::string* body) {
    size_t length = 0;
    char line[256];
    for (;;) {
        if (!std::fgets(line, sizeof line, stdin)) return false;
        if (!std::strcmp(line, "\r\n")) break;
        if (!strncasecmp(line, "Content-Length:", 15)) length = std::strtoull(line + 15, nullptr, 10);
    }
    body->resize(length);
    return std::fread(body->data(), 1, length, stdin) == length;
}

// False once its input has been closed (--close-input), two seconds after.
bool still_reading() {
    if (close_input_ms <= 0) return true;
    pollfd p{0, POLLIN, 0};
    if (poll(&p, 1, close_input_ms) != 0) return true;
    close(0);
    usleep(2'000'000);  // (deliberate: a server that has stopped reading lingers a while before it ends)
    return false;
}

void send(const std::string& body) {
    if (slow_ms > 0) usleep(static_cast<useconds_t>(slow_ms) * 1000);
    if (noise) std::printf("fake: a line that is not a message\n");
    std::printf("Content-Length: %zu\r\n\r\n", body.size());
    std::fwrite(body.data(), 1, body.size(), stdout);
    std::fflush(stdout);
}

long long now_ms() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1'000'000;
}

void progress(const std::string& value) {
    send(R"({"jsonrpc":"2.0","method":"$/progress","params":{"token":"backgroundIndexProgress","value":)" + value + "}}");
}

// The indexing under way (--index): ended once its time has come, a
// message being waited for no longer than that.
void index_tick() {
    while (index_end >= 0) {
        const long long left = index_end - now_ms();
        if (left <= 0) {
            progress(R"({"kind":"end"})");
            index_end = -1;
            break;
        }
        pollfd p{0, POLLIN, 0};
        if (poll(&p, 1, static_cast<int>(left)) != 0) break;
    }
}

bool word_char(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || u >= 0x80;
}

// Byte offset of a (line, character) position.
size_t offset_of(const std::string& t, long line, long ch) {
    size_t at = 0;
    for (long l = 0; l < line; ++l) {
        const size_t nl = t.find('\n', at);
        if (nl == std::string::npos) return t.size();
        at = nl + 1;
    }
    long units = 0;
    while (at < t.size() && t[at] != '\n') {
        const unsigned char b = static_cast<unsigned char>(t[at]);
        if (utf16) {
            if ((b & 0xC0) != 0x80) {
                if (units >= ch) break;
                units += b >= 0xF0 ? 2 : 1;
            }
        } else {
            if (units >= ch) break;
            ++units;
        }
        ++at;
    }
    return at;
}

size_t offset_of(Value pos) { return offset_of(text, static_cast<long>(pos["line"].integer()), static_cast<long>(pos["character"].integer())); }

void position_of(const std::string& t, size_t off, long* line, long* ch) {
    *line = 0;
    *ch = 0;
    size_t start = 0;
    for (size_t i = 0; i < off && i < t.size(); ++i)
        if (t[i] == '\n') {
            ++*line;
            start = i + 1;
        }
    for (size_t i = start; i < off && i < t.size(); ++i) {
        const unsigned char b = static_cast<unsigned char>(t[i]);
        if (utf16) *ch += ((b & 0xC0) != 0x80) + (b >= 0xF0);
        else ++*ch;
    }
}

void position_json(std::string& out, size_t off, const std::string& t = text) {
    long line, ch;
    position_of(t, off, &line, &ch);
    out += "{\"line\":" + std::to_string(line) + ",\"character\":" + std::to_string(ch) + "}";
}

void range_json(std::string& out, size_t a, size_t b, const std::string& t = text) {
    out += "{\"start\":";
    position_json(out, a, t);
    out += ",\"end\":";
    position_json(out, b, t);
    out += "}";
}

std::string hash_of(const std::string& t) {
    unsigned long long hash = 1469598103934665603ull;
    for (const char c : t) hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    char hex[32];
    std::snprintf(hex, sizeof hex, "%016llx", hash);
    return hex;
}

// The diagnostics of a text, as a JSON array.
std::string diagnostics_of(const std::string& t, const std::string& u) {
    if (unasked) return "[]";
    std::string m = R"([{"range":{"start":{"line":0,"character":0},"end":{"line":0,"character":0}},"severity":4,"source":)";
    json::quote(m, source);
    m += R"(,"message":"text:)" + hash_of(t) + "\"}";
    static const struct {
        const char* word;
        int severity;
    } kinds[] = {{"ERROR", 1}, {"WARN", 2}, {"INFO", 3}, {"HINT", 4}};
    for (const auto& k : kinds) {
        const size_t n = std::strlen(k.word);
        for (size_t at = t.find(k.word); at != std::string::npos; at = t.find(k.word, at + n)) {
            m += ",{\"range\":";
            std::string range;
            range_json(range, at, at + n, t);
            m += range;
            m += ",\"severity\":" + std::to_string(k.severity) + R"(,"source":)";
            json::quote(m, source);
            m += R"(,"code":"F)" + std::to_string(k.severity) + R"(","message":"found )" + k.word + "\\nsecond line\"";
            if (k.severity == 2) {  // (as clangd says it has a fix, with codeActionsInline)
                m += R"(,"codeActions":[{"title":"Replace WARN with NOTE","kind":"quickfix","edit":{"changes":{)";
                json::quote(m, u);
                m += R"(:[{"range":)" + range + R"(,"newText":"NOTE"}]}}}])";
            }
            m += "}";
        }
    }
    // A problem of a whole line, its end where the next one starts.
    for (size_t at = t.find("WHOLE"); at != std::string::npos; at = t.find("WHOLE", at + 5)) {
        m += ",{\"range\":";
        range_json(m, at, std::min(t.size(), t.find('\n', at) + 1), t);
        m += R"(,"severity":1,"source":)";
        json::quote(m, source);
        m += R"(,"message":"the whole line"})";
    }
    // A call no function matches, in clangd's words (as clangd 21 says it),
    // its candidate (the first DECL in the text) a related place.
    for (size_t at = t.find("NOVIABLE"); at != std::string::npos; at = t.find("NOVIABLE", at + 8)) {
        m += ",{\"range\":";
        range_json(m, at, at + 8, t);
        m += R"(,"severity":1,"source":"clang","code":"ovl_no_viable_function_in_call","message":"No matching function for call to 'g'")";
        if (related) {
            const size_t decl = t.find("DECL");
            m += R"(,"relatedInformation":[{"location":{"uri":)";
            json::quote(m, u);
            m += ",\"range\":";
            range_json(m, decl == std::string::npos ? 0 : decl, decl == std::string::npos ? 0 : decl + 4, t);
            m += R"(},"message":"Candidate function not viable: requires 0 arguments, but 1 was provided"}])";
        }
        m += "}";
    }
    // (An import not resolved, as pyright says it: "import nosuchmod".)
    for (size_t at = t.find("import nosuch"); at != std::string::npos; at = t.find("import nosuch", at + 13)) {
        size_t e = at + 7;
        while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_' || t[e] == '.')) ++e;
        m += ",{\"range\":";
        range_json(m, at + 7, e, t);
        m += R"(,"severity":1,"source":)";
        json::quote(m, source);
        m += R"(,"code":"reportMissingImports","message":"Import \")" + t.substr(at + 7, e - at - 7) + R"(\" could not be resolved"})";
    }
    // (A header not found, as clangd says it: "#include <nosuchlib/a.h>".)
    for (size_t at = t.find("<nosuch"); at != std::string::npos; at = t.find("<nosuch", at + 7)) {
        const size_t e = t.find('>', at);
        if (e == std::string::npos) break;
        m += ",{\"range\":";
        range_json(m, at, e + 1, t);
        m += R"(,"severity":1,"source":"clang","code":"pp_file_not_found","message":"')" + t.substr(at + 1, e - at - 1) + R"(' file not found"})";
    }
    // (And a value left unused, as basedpyright says of a bare name.)
    for (size_t at = t.find("UNUSED"); at != std::string::npos; at = t.find("UNUSED", at + 6)) {
        m += ",{\"range\":";
        range_json(m, at, at + 6, t);
        m += R"(,"severity":2,"source":)";
        json::quote(m, source);
        m += R"(,"code":"reportUnusedExpression","message":"Expression value is unused"})";
    }
    // (An array that grows, as MathWorks' server passes on its checker's message.)
    for (size_t at = t.find("(end+1)"); at != std::string::npos; at = t.find("(end+1)", at + 7)) {
        m += ",{\"range\":";
        range_json(m, at, at + 7, t);
        m += R"(,"severity":2,"source":"MATLAB","code":"AGROW","message":"Variable appears to change size on every loop iteration."})";
    }
    // (Code not needed, and a deprecated name, tagged so: a hint with its
    // rule's page, as Ruff says an unused import; a warning, as clangd.)
    for (size_t at = t.find("NOTNEEDED"); at != std::string::npos; at = t.find("NOTNEEDED", at + 9)) {
        m += ",{\"range\":";
        range_json(m, at, at + 9, t);
        m += R"(,"severity":4,"source":"Ruff","code":"F401","codeDescription":{"href":"https://docs.astral.sh/ruff/rules/unused-import"},"tags":[1],"message":"imported but unused"})";
    }
    for (size_t at = t.find("OLDCALL"); at != std::string::npos; at = t.find("OLDCALL", at + 7)) {
        m += ",{\"range\":";
        range_json(m, at, at + 7, t);
        m += R"(,"severity":2,"source":"clang","tags":[2],"message":"'OLDCALL' is deprecated"})";
    }
    m += "]";
    return m;
}

void publish(const std::string& u) {
    if (pull) return;
    const Document& d = docs[u];
    std::string m = R"({"jsonrpc":"2.0","method":"textDocument/publishDiagnostics","params":{"uri":)";
    json::quote(m, u);
    m += ",\"version\":" + std::to_string(d.version) + ",\"diagnostics\":" + diagnostics_of(d.text, u) + "}}";
    send(m);
}

std::string word_at(size_t off, size_t* start = nullptr) {
    size_t a = off, b = off;
    while (a > 0 && word_char(text[a - 1])) --a;
    while (b < text.size() && word_char(text[b])) ++b;
    if (start) *start = a;
    return text.substr(a, b - a);
}

void reply(Value id, const std::string& result) {
    std::string m = R"({"jsonrpc":"2.0","id":)";
    json::dump(m, id);
    m += ",\"result\":" + result + "}";
    if (holding) held = std::move(m);
    else send(m);
}

void reply_error(Value id, const std::string& message) {
    std::string m = R"({"jsonrpc":"2.0","id":)";
    json::dump(m, id);
    m += R"(,"error":{"code":-32602,"message":)";
    json::quote(m, message);
    m += "}}";
    send(m);
}

std::string path_of(const std::string& u) { return u.starts_with("file://") ? u.substr(7) : u; }

// The files in the project's folder (one level) that are not open, with their text.
std::vector<std::pair<std::string, std::string>> closed_files() {
    std::vector<std::pair<std::string, std::string>> out;
    if (root_path.empty()) return out;
    DIR* dir = opendir(root_path.c_str());
    if (!dir) return out;
    while (dirent* e = readdir(dir)) {
        if (e->d_name[0] == '.' || std::string_view(e->d_name).ends_with(".md")) continue;  // (a note's code comes in documents of its own)
        const std::string path = root_path + "/" + e->d_name;
        struct stat st;
        if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (1 << 20)) continue;
        const std::string u = "file://" + path;
        if (docs.count(u)) continue;
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) continue;
        std::string t(static_cast<size_t>(st.st_size), '\0');
        t.resize(std::fread(t.data(), 1, t.size(), f));
        std::fclose(f);
        out.push_back({u, std::move(t)});
    }
    closedir(dir);
    std::sort(out.begin(), out.end());
    return out;
}

// Every place a whole word appears in a text.
std::vector<size_t> places_of(const std::string& t, const std::string& w) {
    std::vector<size_t> out;
    if (w.empty()) return out;
    for (size_t at = t.find(w); at != std::string::npos; at = t.find(w, at + 1)) {
        const bool whole = (at == 0 || !word_char(t[at - 1])) && (at + w.size() >= t.size() || !word_char(t[at + w.size()]));
        if (whole) out.push_back(at);
    }
    return out;
}

// The word's places everywhere: the document asked about first, then the
// other open ones, then the files that are not open.
std::vector<std::pair<std::string, std::vector<std::pair<size_t, std::string>>>> everywhere(const std::string& w) {
    std::vector<std::pair<std::string, std::vector<std::pair<size_t, std::string>>>> out;
    auto add = [&](const std::string& u, const std::string& t) {
        const std::vector<size_t> at = places_of(t, w);
        if (at.empty()) return;
        out.push_back({u, {}});
        for (size_t a : at) out.back().second.push_back({a, t});
    };
    add(uri, text);
    for (const auto& [u, d] : docs)
        if (u != uri) add(u, d.text);
    for (const auto& [u, t] : closed_files()) add(u, t);
    return out;
}

void completion(Value id, Value params) {
    const size_t off = offset_of(params["position"]);
    size_t start = off;
    while (start > 0 && word_char(text[start - 1])) --start;
    static const struct {
        const char* label;
        int kind;
        const char* detail;
    } words[] = {{"alpha", 6, "int"},          {"alphabet", 6, "std::string"}, {"alpine", 21, "const int"},
                 {"beta", 3, "void beta()"},   {"betaMax", 3, "int betaMax(int)"}, {"delta", 5, "double"},
                 {"gamma_ray", 7, "class"},    {"getValue", 2, "int getValue() const"}, {"get_width", 2, "int get_width()"},
                 {"setValue", 2, "void setValue(int)"}, {"vector", 7, "std::vector"}, {"for_loop", 15, "snippet"},
                 {"r\xC3\xA9sum\xC3\xA9", 6, "text"}};
    std::string r = "{\"isIncomplete\":false,\"items\":[";
    std::string range;  // the same for every item: the word before the cursor
    // (Before a closing quote, as an #include's: the quote too, put back
    // after the name, as clangd's include completion does.)
    const bool quoted = off < text.size() && text[off] == '"';
    range_json(range, start, quoted ? off + 1 : off);
    bool first = true;
    auto item = [&](const std::string& label, int kind, const std::string& detail, int order) {
        if (!first) r += ',';
        first = false;
        r += "{\"label\":";
        json::quote(r, label);
        r += ",\"kind\":" + std::to_string(kind) + ",\"detail\":";
        json::quote(r, detail);
        char sort[16];
        std::snprintf(sort, sizeof sort, "%05d", order);
        r += ",\"sortText\":\"" + std::string(sort) + "\"";
        // (delta's documentation only when asked for: completionItem/resolve)
        if (label == "delta") r += R"(,"data":{"word":"delta"})";
        else r += ",\"documentation\":{\"kind\":\"markdown\",\"value\":\"About **" + label + "**.\"}";
        if (label == "for_loop") {
            r += R"(,"insertTextFormat":2,"insertText":"for (${1:i} = 0; ${1:i} < ${2:n}; ++${1:i}) {$0}")";
        } else {
            r += ",\"textEdit\":{\"range\":" + range + ",\"newText\":";
            json::quote(r, quoted ? label + "\"" : label);
            r += "}";
        }
        if (label == "vector" && text.find("TWOLINES") != std::string::npos)
            r += R"(,"additionalTextEdits":[{"range":{"start":{"line":0,"character":0},"end":{"line":0,"character":0}},"newText":"#include <vector>\n"},)"
                 R"({"range":{"start":{"line":0,"character":0},"end":{"line":0,"character":0}},"newText":"#include <array>\n"}])";
        else if (label == "vector")
            r += R"(,"additionalTextEdits":[{"range":{"start":{"line":0,"character":0},"end":{"line":0,"character":0}},"newText":"#include <vector>\n"}])";
        r += "}";
    };
    int order = 0;
    // Sent backwards: the client has to put them in sortText order.
    for (size_t i = std::size(words); i-- > 0;) item(words[i].label, words[i].kind, words[i].detail, static_cast<int>(i));
    order = static_cast<int>(std::size(words));
    // One name from two modules, as basedpyright offers to import it: the
    // same detail, the module in labelDetails.
    for (const char* module : {"orbit.kepler", "orbit.other"}) {
        item("kepler_dv", 3, "Auto-import", order++);
        r.pop_back();  // (its "}")
        r += ",\"labelDetails\":{\"description\":\"" + std::string(module) + "\"}}";
    }
    if (postfix_items && start > 0 && text[start - 1] == '.') {
        item("if", 15, "server's if", order++);
        item("return", 15, "server's return", order++);
        item("not", 2, "bool not()", order++);
    }
    if (own_words) {
        std::set<std::string> seen;
        for (size_t i = 0; i < text.size(); ++i) {
            if (!word_char(text[i])) continue;
            size_t was = i;
            const std::string w = word_at(i, &was);
            i = was + w.size();
            if (!(was <= off && off <= i) && !std::isdigit(static_cast<unsigned char>(w[0])) && seen.insert(w).second) item(w, 6, "from " + source, order++);
        }
    }
    for (long i = 0; i + static_cast<long>(std::size(words)) < pad_items; ++i)
        item("item_" + std::to_string(i) + (i % 3 ? "_value" : "Name"), 6, "int", order++);
    r += "]}";
    reply(id, r);
}

void hover(Value id, Value params) {
    const size_t off = offset_of(params["position"]);
    const std::string w = word_at(off);
    if (w.empty()) return reply(id, "null");
    std::string md = "```cpp\nint " + w + "\n```\n---\nAbout **" + w + "**: see [the docs](http://example.com).";
    if (!hover_kind.empty()) md = "### " + hover_kind + " `" + w + "`\n\n---\n" + md;
    if (signed_answers) md += " (" + source + ")";
    if (w == "config") md += "\n\nconfig=" + config_value;
    if (w == "tall") {  // (taller than a short window)
        md = "```cpp\nint tall\n";
        for (int i = 1; i <= 30; ++i) md += "row " + std::to_string(i) + "\n";
        md += "```";
    }
    std::string r = "{\"contents\":{\"kind\":\"markdown\",\"value\":";
    json::quote(r, md);
    r += "}}";
    reply(id, r);
}

void signature(Value id, Value params) {
    const size_t off = offset_of(params["position"]);
    // The call the cursor is in: the "(" not closed before it, inner calls
    // passed over, over lines (not past a statement's end).
    size_t open = off;
    int depth = 0;
    for (; open > 0; --open) {
        const char ch = text[open - 1];
        if (ch == ')') ++depth;
        else if (ch == '(' && depth-- == 0) break;
        else if (ch == ';' || ch == '{' || ch == '}') return reply(id, "null");
    }
    if (open == 0) return reply(id, "null");
    long commas = 0;
    depth = 0;
    for (size_t i = open; i < off; ++i) {
        depth += text[i] == '(' ? 1 : text[i] == ')' ? -1 : 0;
        commas += depth == 0 && text[i] == ',';
    }
    // (over(...) has two overloads, the second named back as active when
    // the client says which it shows: activeSignatureHelp.)
    size_t name = open - 1;
    while (name > 0 && word_char(text[name - 1])) --name;
    if (text.compare(name, open - 1 - name, "over") == 0) {
        const long shown = params["context"]["activeSignatureHelp"]["activeSignature"].integer(0);
        return reply(id, R"x({"signatures":[{"label":"void over(int a)","parameters":[{"label":"int a"}]},)x"
                         R"x({"label":"void over(int a, int b)","parameters":[{"label":"int a"},{"label":"int b"}]}],"activeSignature":)x" +
                             std::to_string(shown) + R"x(,"activeParameter":)x" + std::to_string(commas) + "}");
    }
    // The first two parameters are given by position, the third by its text.
    reply(id, R"x({"signatures":[{"label":"void call(int first, const char* second, double third)",)x"
              R"x("documentation":"Calls it.",)x"
              R"x("parameters":[{"label":[10,19]},{"label":[21,39]},{"label":"double third"}]}],)x"
              R"x("activeSignature":0,"activeParameter":)x" +
                  std::to_string(commas) + "}");
}

void places(Value id, Value params, std::string_view method);

void definition(Value id, Value params) {
    const size_t off = offset_of(params["position"]);
    if (!defs.empty()) {  // (as clangd: the first line the word is on that ends in "{", or else where it is declared)
        const std::string w = word_at(off);
        for (const auto& [u, found] : everywhere(w)) {
            if (defs == "open" && u != uri && !docs.count(u)) continue;
            for (const auto& [at, t] : found) {
                size_t end = std::min(t.find('\n', at), t.size());
                while (end > at && (t[end - 1] == ' ' || t[end - 1] == '\r')) --end;
                if (end == 0 || t[end - 1] != '{') continue;
                std::string r = "[{\"uri\":";
                json::quote(r, u);
                r += ",\"range\":";
                range_json(r, at, at + w.size(), t);
                r += "}]";
                return reply(id, r);
            }
        }
        return places(id, params, "textDocument/declaration");
    }
    const std::vector<size_t> at = places_of(text, word_at(off));
    if (at.empty()) return reply(id, "null");
    if (word_at(off) == "twice") {  // (an overloaded name: every place it is)
        std::string r = "[";
        for (const size_t a : at) {
            if (r.size() > 1) r += ',';
            r += "{\"uri\":";
            json::quote(r, uri);
            r += ",\"range\":";
            range_json(r, a, a + 5);
            r += "}";
        }
        return reply(id, r + "]");
    }
    std::string r = "[{\"uri\":";
    json::quote(r, uri);
    r += ",\"range\":";
    range_json(r, at[0], at[0] + word_at(off).size());
    r += "}]";
    reply(id, r);
}

void references(Value id, Value params) {
    const std::string w = word_at(offset_of(params["position"]));
    std::string r = "[";
    bool first = true;
    for (const auto& [u, places] : everywhere(w))
        for (const auto& [at, t] : places) {
            if (!first) r += ',';
            first = false;
            r += "{\"uri\":";
            json::quote(r, u);
            r += ",\"range\":";
            range_json(r, at, at + w.size(), t);
            r += "}";
        }
    r += "]";
    reply(id, r);
}

// Implementations, type definitions and declarations, each in another of
// the shapes a location answer can have.
void places(Value id, Value params, std::string_view method) {
    const std::string w = word_at(offset_of(params["position"]));
    const std::vector<size_t> at = places_of(text, w);
    if (at.empty()) return reply(id, "null");
    std::string r;
    auto location = [&](size_t a, bool link) {
        r += link ? "{\"targetUri\":" : "{\"uri\":";
        json::quote(r, uri);
        if (link) {
            r += ",\"targetRange\":";
            range_json(r, a, a + w.size());
            r += ",\"targetSelectionRange\":";
        } else {
            r += ",\"range\":";
        }
        range_json(r, a, a + w.size());
        r += "}";
    };
    if (method == "textDocument/typeDefinition") {
        location(at.back(), false);
    } else if (method == "textDocument/declaration") {
        for (const auto& [u, found] : everywhere(w))  // (in a header, as C++'s are, where there is one)
            if (u.ends_with(".h") || u.ends_with(".hpp")) {
                r = "[{\"uri\":";
                json::quote(r, u);
                r += ",\"range\":";
                range_json(r, found[0].first, found[0].first + w.size(), found[0].second);
                r += "}]";
                return reply(id, r);
            }
        r = "[";
        location(at.front(), false);
        r += "]";
    } else {
        r = "[";
        for (size_t i = 1; i < at.size(); ++i) {
            if (i > 1) r += ',';
            location(at[i], true);
        }
        r += "]";
    }
    reply(id, r);
}

// --use-kinds: written where an "=" comes after it (3), else read (2).
const char* use_kind_of(size_t end) {
    while (end < text.size() && text[end] == ' ') ++end;
    return end + 1 < text.size() && text[end] == '=' && text[end + 1] != '=' ? "3" : "2";
}

void highlight(Value id, Value params) {
    const std::string w = word_at(offset_of(params["position"]));
    std::string r = "[";
    bool first = true;
    // (The places come in order: the line and column carried along from
    // one to the next, not counted from the text's start for each, which
    // for a word on every line of a big file took seconds.)
    size_t at = 0;
    long at_line = 0, at_ch = 0;
    auto position = [&](size_t off) {
        for (; at < off && at < text.size(); ++at) {
            const unsigned char b = static_cast<unsigned char>(text[at]);
            if (b == '\n') ++at_line, at_ch = 0;
            else if (utf16) at_ch += ((b & 0xC0) != 0x80) + (b >= 0xF0);
            else ++at_ch;
        }
        return "{\"line\":" + std::to_string(at_line) + ",\"character\":" + std::to_string(at_ch) + "}";
    };
    for (const size_t a : places_of(text, w)) {
        if (!first) r += ',';
        first = false;
        if (use_kinds && a >= 6 && text.compare(a - 6, 6, "print(") == 0) {  // (what takes the value is marked with it, as gopls marks a result's type)
            const std::string taker = position(a - 6), taken = position(a - 1);
            r += "{\"range\":{\"start\":" + taker + ",\"end\":" + taken + "},\"kind\":2},";
        }
        const std::string from = position(a), to = position(a + w.size());  // (in this order: position goes forward; an expression's operands come in any order, GCC's last first)
        r += "{\"range\":{\"start\":" + from + ",\"end\":" + to + "},\"kind\":" + (use_kinds ? use_kind_of(a + w.size()) : "1") + "}";
    }
    r += "]";
    reply(id, r);
}

// A document's symbols: structs and classes (5, 23) with the functions
// (6 inside them, 12 outside) whose lines are indented under them.
struct FakeSymbol {
    std::string name, container;
    int kind = 12;
    size_t at = 0;
    std::vector<FakeSymbol> kids;
};
std::vector<FakeSymbol> symbols_of(const std::string& t) {
    std::vector<FakeSymbol> out;
    size_t ls = 0;
    while (ls < t.size()) {
        size_t le = t.find('\n', ls);
        if (le == std::string::npos) le = t.size();
        const std::string line = t.substr(ls, le - ls);
        size_t ind = 0;
        while (ind < line.size() && (line[ind] == ' ' || line[ind] == '\t')) ++ind;
        const std::string body = line.substr(ind);
        auto word_after = [&](size_t p) {
            size_t e = p;
            while (e < body.size() && (std::isalnum(static_cast<unsigned char>(body[e])) || body[e] == '_')) ++e;
            return body.substr(p, e - p);
        };
        if (body.rfind("struct ", 0) == 0 || body.rfind("class ", 0) == 0) {
            const size_t p = body.find(' ') + 1;
            FakeSymbol s;
            s.name = word_after(p);
            s.kind = body[0] == 's' ? 23 : 5;
            s.at = ls + ind + p;
            if (!s.name.empty()) out.push_back(s);
        } else if (const size_t open = body.find('('); open != std::string::npos && open > 0 && !body.empty() && body.back() == '{') {
            size_t b = open;
            while (b > 0 && (std::isalnum(static_cast<unsigned char>(body[b - 1])) || body[b - 1] == '_')) --b;
            const std::string name = body.substr(b, open - b);
            if (!name.empty() && b > 0 && body.find(' ') < b) {  // (a type before the name: not a call)
                FakeSymbol f;
                f.name = name;
                f.at = ls + ind + b;
                if (ind > 0 && !out.empty() && out.back().kind != 12) {
                    f.kind = 6;
                    f.container = out.back().name;
                    out.back().kids.push_back(f);
                } else {
                    out.push_back(f);
                }
            }
        }
        ls = le + 1;
    }
    return out;
}

// Where a symbol ends: its line, or, where that opens a block, the line with
// the brace that closes it as far in as the symbol starts (Python's: the
// last line further in).
size_t end_of(const FakeSymbol& s) {
    auto line_end = [&](size_t at) { return std::min(text.find('\n', at), text.size()); };
    const size_t ls = s.at ? text.rfind('\n', s.at - 1) + 1 : 0;
    auto indent = [&](size_t at) { return std::min(text.find_first_not_of(" \t", at), text.size()) - at; };
    const size_t in = indent(ls), first = line_end(ls);
    if (first == 0 || (text[first - 1] != '{' && text[first - 1] != ':')) return first;
    const bool braces = text[first - 1] == '{';
    size_t end = first;
    for (size_t at = first + 1; at < text.size(); at = line_end(at) + 1) {
        if (braces && indent(at) == in && text[at + in] == '}') return line_end(at);
        if (!braces && line_end(at) > at && indent(at) <= in) break;
        end = line_end(at);
    }
    return end;
}

void outline(Value id) {
    std::string r = "[";
    auto add = [&](auto&& self, const FakeSymbol& s, bool first) -> void {
        if (!first) r += ',';
        r += "{\"name\":";
        json::quote(r, s.name);
        r += ",\"detail\":\"" + std::string(s.kind == 12 || s.kind == 6 ? "()" : "") + "\",\"kind\":" + std::to_string(s.kind) + ",\"range\":";
        range_json(r, s.at, end_of(s));
        r += ",\"selectionRange\":";
        range_json(r, s.at, s.at + s.name.size());
        r += ",\"children\":[";
        for (size_t i = 0; i < s.kids.size(); ++i) self(self, s.kids[i], i == 0);
        r += "]}";
    };
    const std::vector<FakeSymbol> all = symbols_of(text);
    for (size_t i = 0; i < all.size(); ++i) add(add, all[i], i == 0);
    r += "]";
    reply(id, r);
}

void workspace_symbols(Value id, Value params) {
    std::string q(params["query"].str());
    for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    std::string r = "[";
    bool first = true;
    auto file = [&](const std::string& u, const std::string& t) {
        auto add = [&](const FakeSymbol& s) {
            std::string low = s.name;
            for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (low.find(q) == std::string::npos) return;
            if (!first) r += ',';
            first = false;
            r += "{\"name\":";
            json::quote(r, s.name);
            r += ",\"kind\":" + std::to_string(s.kind);
            if (!s.container.empty()) {
                r += ",\"containerName\":";
                json::quote(r, s.container);
            }
            r += ",\"location\":{\"uri\":";
            json::quote(r, u);
            r += ",\"range\":";
            range_json(r, s.at, s.at + s.name.size(), t);
            r += "}}";
        };
        for (const FakeSymbol& s : symbols_of(t)) {
            add(s);
            for (const FakeSymbol& k : s.kids) add(k);
        }
    };
    for (const auto& [u, d] : docs) file(u, d.text);
    for (const auto& [u, t] : closed_files()) file(u, t);
    r += "]";
    reply(id, r);
}

void switch_header(Value id, Value params) {
    std::string u(params["uri"].str());
    auto swap = [&](std::string_view from, std::string_view to) {
        const size_t at = u.rfind(from);
        if (at == std::string::npos) return false;
        u.replace(at, from.size(), to);
        return true;
    };
    if (u.ends_with(".cpp")) {
        swap("/src/", "/include/");
        u.replace(u.size() - 4, 4, ".hpp");
    } else if (u.ends_with(".hpp")) {
        swap("/include/", "/src/");
        u.replace(u.size() - 4, 4, ".cpp");
    } else {
        return reply(id, "null");
    }
    std::string r;
    json::quote(r, u);
    reply(id, r);
}

void prepare_rename(Value id, Value params) {
    size_t start = 0;
    const std::string w = word_at(offset_of(params["position"]), &start);
    if (w.empty()) return reply(id, "null");
    if (w == "ERROR") return reply_error(id, "ERROR cannot be renamed");
    if (default_rename) return reply(id, R"({"defaultBehavior":true})");
    std::string r = "{\"range\":";
    range_json(r, start, start + w.size());
    r += ",\"placeholder\":";
    json::quote(r, w);
    r += "}";
    reply(id, r);
}

void rename(Value id, Value params) {
    const std::string w = word_at(offset_of(params["position"]));
    if (w.empty() || w == "ERROR") return reply_error(id, "nothing to rename here");
    const std::string to(params["newName"].str());
    std::string r = by_changes ? "{\"changes\":{" : "{\"documentChanges\":[";
    bool first = true;
    for (const auto& [u, places] : everywhere(w)) {
        if (!first) r += ',';
        first = false;
        if (by_changes) {
            json::quote(r, u);
            r += ":[";
        } else {
            r += "{\"textDocument\":{\"uri\":";
            json::quote(r, u);
            r += ",\"version\":null},\"edits\":[";
        }
        bool first_edit = true;
        for (const auto& [at, t] : places) {
            if (!first_edit) r += ',';
            first_edit = false;
            r += "{\"range\":";
            range_json(r, at, at + w.size(), t);
            r += ",\"newText\":";
            json::quote(r, to);
            r += "}";
        }
        r += by_changes ? "]" : "]}";
    }
    if (rename_file && !by_changes) {  // (the document's file named after it, its extension kept)
        const std::string doc(params["textDocument"]["uri"].str());
        const size_t slash = doc.rfind('/'), dot = doc.rfind('.');
        std::string to_uri = doc.substr(0, slash + 1) + to + (dot != std::string::npos && dot > slash ? doc.substr(dot) : "");
        r += ",{\"kind\":\"rename\",\"oldUri\":";
        json::quote(r, doc);
        r += ",\"newUri\":";
        json::quote(r, to_uri);
        r += "}";
    }
    r += by_changes ? "}}" : "]}";
    reply(id, r);
}

// Files about to be renamed (workspace/willRenameFiles), or that were.
void note_moves(Value params, const char* what) {
    FILE* f = std::fopen(moves_log.c_str(), "a");
    if (!f) return;
    auto name = [](Value of) { return std::string(of.str().substr(of.str().rfind('/') + 1)); };
    for (Value m : params["files"]) std::fprintf(f, "%s %s %s\n", what, name(m["oldUri"]).c_str(), name(m["newUri"]).c_str());
    std::fclose(f);
}

void will_rename(Value id, Value params) {
    auto stem = [](std::string_view of) {
        const std::string_view name = of.substr(of.rfind('/') + 1);
        return std::string(name.substr(0, name.find('.')));
    };
    std::map<std::string, std::string> edits;  // by file
    for (Value m : params["files"]) {
        const std::string was = stem(m["oldUri"].str()), now = stem(m["newUri"].str());
        if (was == now) continue;
        for (const auto& [u, places] : everywhere(was))
            for (const auto& [at, t] : places) {
                std::string& e = edits[u];
                e += e.empty() ? "{\"range\":" : ",{\"range\":";
                range_json(e, at, at + was.size(), t);
                e += ",\"newText\":";
                json::quote(e, now);
                e += "}";
            }
    }
    if (edits.empty()) return reply(id, "null");
    std::string r = "{\"changes\":{";
    for (const auto& [u, e] : edits) {
        if (r.back() != '{') r += ',';
        json::quote(r, u);
        r += ":[" + e + "]";
    }
    reply(id, r + "}}");
}

// Lines whose ends lose their blanks and whose runs of blanks become one
// (all of them, or those from line l0 to l1).
void formatting(Value id, Value params, bool range) {
    long l0 = 0, l1 = 1L << 30;
    if (range) {
        l0 = static_cast<long>(params["range"]["start"]["line"].integer());
        l1 = static_cast<long>(params["range"]["end"]["line"].integer());
        if (params["range"]["end"]["character"].integer() == 0 && l1 > l0) --l1;
    }
    std::string r = "[";
    bool first = true;
    size_t at = 0;
    for (long line = 0; at <= text.size(); ++line) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        if (line >= l0 && line <= l1) {
            const std::string was = text.substr(at, end - at);
            std::string now;
            size_t lead = 0;
            while (lead < was.size() && (was[lead] == ' ' || was[lead] == '\t')) ++lead;
            now = was.substr(0, lead);
            for (size_t i = lead; i < was.size(); ++i) {
                const bool blank = was[i] == ' ' || was[i] == '\t';
                if (blank && (now.size() > lead && (now.back() == ' '))) continue;
                now += blank ? ' ' : was[i];
            }
            while (now.size() > lead && now.back() == ' ') now.pop_back();
            if (lead == was.size()) now.clear();  // (a line of blanks alone: they are all at its end)
            if (was.find("FMTOPTS") != std::string::npos)  // (the options it was sent, said in the line)
                now = was.substr(0, lead) + "FMTOPTS tabSize " + std::to_string(params["options"]["tabSize"].integer()) +
                      (params["options"]["insertSpaces"].boolean(true) ? " spaces" : " tabs");
            if (now != was && signed_answers) now += " // " + source;
            if (was == "FMTPLACE") {
                for (const auto& [a, b, put] : {std::tuple(at, at, "one "), std::tuple(at, at, "two "), std::tuple(at, end, "three")}) {
                    if (!first) r += ',';
                    first = false;
                    r += "{\"range\":";
                    range_json(r, a, b);
                    r += ",\"newText\":\"" + std::string(put) + "\"}";
                }
            } else if (now != was) {
                if (!first) r += ',';
                first = false;
                r += "{\"range\":";
                range_json(r, at, end);
                r += ",\"newText\":";
                json::quote(r, now);
                r += "}";
            }
        }
        if (end == text.size()) break;
        at = end + 1;
    }
    r += "]";
    reply(id, r);
}

// An action's title as JSON, signed with --signed.
std::string titled(const char* t) {
    std::string r = R"("title":)";
    json::quote(r, signed_answers ? std::string(t) + " (" + source + ")" : std::string(t));
    return r;
}

// Every place of a word, in every file, with "!" put after it: a workspace edit's "changes".
std::string louder(const std::string& w) {
    std::string r = R"({"changes":{)";
    bool first = true;
    for (const auto& [u, places] : everywhere(w)) {
        if (!std::exchange(first, false)) r += ',';
        json::quote(r, u);
        r += ":[";
        bool first_edit = true;
        for (const auto& [at, t] : places) {
            if (!std::exchange(first_edit, false)) r += ',';
            r += R"({"range":)";
            range_json(r, at + w.size(), at + w.size(), t);
            r += R"(,"newText":"!"})";
        }
        r += "]";
    }
    return r + "}}";
}

void code_actions(Value id, Value params) {
    // Asked for one kind (Organize imports): an edit that says so on each
    // line with IMPORTS in it, and the triggerKind it was asked with.
    if (params["context"]["only"].size() > 0) {
        const std::string kind(params["context"]["only"].at(0).str());
        std::string r = "[";
        if (kind == "source.organizeImports") {
            r += "{" + titled("Organize imports") + R"(,"kind":"source.organizeImports","edit":{"changes":{)";
            json::quote(r, uri);
            r += ":[";
            bool any = false;
            for (const size_t at : places_of(text, "IMPORTS")) {
                if (any) r += ',';
                any = true;
                r += R"({"range":)";
                range_json(r, at, at + 7);
                r += ",\"newText\":";
                json::quote(r, "SORTED" + std::to_string(params["context"]["triggerKind"].integer(1)));
                r += "}";
            }
            r += "]}}}";
        }
        return reply(id, r + "]");
    }
    const size_t a = offset_of(params["range"]["start"]);
    size_t start = 0;
    const std::string w = word_at(a, &start);
    std::string r = "[";
    bool first = true;
    for (Value d : params["context"]["diagnostics"]) {
        if (d["message"].str() != "found WARN\nsecond line") continue;
        if (!first) r += ',';
        first = false;
        r += "{" + titled("Replace WARN with NOTE") + R"(,"kind":"quickfix","isPreferred":true,"diagnostics":[)";
        json::dump(r, d);
        r += R"(],"edit":{"changes":{)";
        json::quote(r, uri);
        r += R"(:[{"range":)";
        json::dump(r, d["range"]);
        r += R"(,"newText":"NOTE"}]}}})";
    }
    if (unasked) {
        first = false;
        r += "{" + titled("Tidy it") + R"(,"kind":"quickfix"})";
    }
    if (!w.empty()) {
        if (!first) r += ',';
        first = false;
        r += "{" + titled("Make it capitals") + R"(,"kind":"refactor.rewrite","data":{"uri":)";
        json::quote(r, uri);
        r += R"(,"start":)" + std::to_string(start) + R"(,"word":)";
        json::quote(r, w);
        r += "}}";
    }
    if (many && !w.empty()) {
        r += ",{" + titled("Say it louder") + R"(,"kind":"refactor.rewrite","edit":)" + louder(w) + "}";
        r += ",{" + titled("Say it louder, by command") + R"(,"kind":"refactor","command":{"title":"Say it louder, by command","command":"fake.louder","arguments":[)";
        json::quote(r, w);
        r += "]}}";
    }
    if (!first) r += ',';
    long line, ch;
    position_of(text, a, &line, &ch);
    r += "{" + titled("Add a comment above") + R"(,"kind":"refactor","command":{"title":"Add a comment above","command":"fake.comment","arguments":[)";
    json::quote(r, uri);
    r += "," + std::to_string(line) + "]}}";
    r += ",{" + titled("Not now") + R"(,"kind":"refactor","disabled":{"reason":"it never is"}})";
    r += "]";
    reply(id, r);
}

void resolve(Value id, Value action) {
    const Value data = action["data"];
    select(std::string(data["uri"].str()));
    const size_t start = static_cast<size_t>(data["start"].integer());
    std::string word(data["word"].str()), upper = word;
    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (signed_answers) upper += "_" + source;  // (by the server that filled it in)
    std::string r = "{" + titled("Make it capitals") + R"(,"kind":"refactor.rewrite","edit":{"changes":{)";
    json::quote(r, uri);
    r += R"(:[{"range":)";
    range_json(r, start, start + word.size());
    r += ",\"newText\":";
    json::quote(r, upper);
    r += "}]}}}";
    reply(id, r);
}

// The command asks the editor for its edit, and answers once the editor has.
void execute(Value id, Value params) {
    if (!commands_log.empty())
        if (FILE* f = std::fopen(commands_log.c_str(), "a")) {
            std::string args;
            json::dump(args, params["arguments"]);
            std::fprintf(f, "%s %s\n", std::string(params["command"].str()).c_str(), args.c_str());
            std::fclose(f);
        }
    if (params["command"].str() == "fake.chosen") {  // (the choice, as a comment at the top)
        std::string chose;
        json::dump(chose, params["arguments"].at(0));
        std::string m = R"({"jsonrpc":"2.0","id":9101,"method":"workspace/applyEdit","params":{"label":"Chosen","edit":{"changes":{)";
        json::quote(m, uri);
        m += R"(:[{"range":{"start":{"line":0,"character":0},"end":{"line":0,"character":0}},"newText":)";
        json::quote(m, "// chose " + chose + "\n");
        m += "}]}}}}";
        send(m);
        return reply(id, "null");
    }
    if (params["command"].str() == "fake.louder") {
        send(R"({"jsonrpc":"2.0","id":9103,"method":"workspace/applyEdit","params":{"label":"Louder","edit":)" + louder(std::string(params["arguments"].at(0).str())) + "}}");
        return reply(id, "null");
    }
    if (params["command"].str() == "fake.places") {  // (its answer: the first two lines of the document)
        std::string r = "[";
        for (int l = 0; l < 2; ++l) {
            r += l ? "," : "";
            r += R"({"uri":)";
            json::quote(r, uri);
            r += R"(,"range":{"start":{"line":)" + std::to_string(l) + R"(,"character":0},"end":{"line":)" + std::to_string(l) + R"(,"character":1}}})";
        }
        return reply(id, r + "]");
    }
    if (params["command"].str() == "fake.show") {  // (the client asked to show the document's second line, third column)
        std::string m = R"({"jsonrpc":"2.0","id":9102,"method":"window/showDocument","params":{"uri":)";
        json::quote(m, uri);
        m += R"(,"takeFocus":true,"selection":{"start":{"line":1,"character":2},"end":{"line":1,"character":3}}}})";
        send(m);
        return reply(id, "true");
    }
    if (params["command"].str() == "fake.echo") {  // (its answer: its arguments)
        std::string r;
        json::dump(r, params["arguments"]);
        return reply(id, r);
    }
    if (params["command"].str() != "fake.comment") return reply_error(id, "no such command");
    const std::string u(params["arguments"].at(0).str());
    const long line = static_cast<long>(params["arguments"].at(1).integer());
    std::string m = R"({"jsonrpc":"2.0","id":9100,"method":"workspace/applyEdit","params":{"label":"Add a comment above","edit":{"changes":{)";
    json::quote(m, u);
    m += R"(:[{"range":{"start":{"line":)" + std::to_string(line) + R"(,"character":0},"end":{"line":)" + std::to_string(line) +
         R"(,"character":0}},"newText":)";
    json::quote(m, "// " + std::string(signed_answers ? source : "fake") + "\n");  // (signed: by the server that ran it)
    m += "}]}}}}";
    send(m);
    reply(id, "null");
}

void code_lenses(Value id) {
    std::string r = "[";
    long line = 0;
    for (size_t at = 0; at <= text.size(); ++line) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        if (text.substr(at, end - at).find("LENS") != std::string::npos) {
            const std::string range = R"({"start":{"line":)" + std::to_string(line) + R"(,"character":0},"end":{"line":)" + std::to_string(line) + R"(,"character":4}})";
            if (r.size() > 1) r += ',';
            r += R"({"range":)" + range + R"(,"command":{"title":"Comment above","command":"fake.comment","arguments":[)";
            json::quote(r, uri);
            r += "," + std::to_string(line) + "]}}";
            r += R"(,{"range":)" + range + R"(,"data":{"line":)" + std::to_string(line) + "}}";
            r += R"(,{"range":)" + range + R"(,"command":{"title":"$(play) Client only","command":"fake.client"}})";
        }
        if (text.substr(at, end - at).find("PICK") != std::string::npos) {  // (slang-server's: a list the client shows, then a command run with the choice)
            const std::string range = R"({"start":{"line":)" + std::to_string(line) + R"(,"character":0},"end":{"line":)" + std::to_string(line) + R"(,"character":4}})";
            if (r.size() > 1) r += ',';
            r += R"({"range":)" + range + R"(,"command":{"title":"Pick one","command":"slang.quickPick","arguments":[{"placeholder":"Which one",)"
                 R"("items":[{"label":"alpha","description":"the first","value":"a"},{"label":"beta","value":{"n":2}}],"onSelectCommand":"fake.chosen"}]}})";
            r += R"(,{"range":)" + range + R"(,"command":{"title":"Where","command":"slang.showLocation","arguments":[{"uri":)";
            json::quote(r, uri);
            r += R"(,"range":{"start":{"line":0,"character":4},"end":{"line":0,"character":5}}}]}})";
        }
        at = end + 1;
    }
    reply(id, r + "]");
}

void resolve_lens(Value id, Value lens) {
    const long line = static_cast<long>(lens["data"]["line"].integer());
    const std::string range = R"({"start":{"line":)" + std::to_string(line) + R"(,"character":0},"end":{"line":)" + std::to_string(line) + R"(,"character":4}})";
    std::string r = R"({"range":)" + range + R"(,"command":{"title":"Show uses","command":"editor.action.showReferences","arguments":[)";
    json::quote(r, uri);
    r += R"(,{"line":)" + std::to_string(line) + R"(,"character":0},[]]}})";
    reply(id, r);
}

void document_links(Value id) {
    std::string r = "[";
    auto add = [&](size_t a, size_t b, const std::string& target, bool late) {
        if (r.size() > 1) r += ',';
        r += R"({"range":)";
        range_json(r, a, b);
        if (late) {
            r += R"(,"data":7})";
        } else {
            r += R"(,"target":)";
            json::quote(r, target);
            r += "}";
        }
    };
    auto word_end = [&](size_t from) {
        size_t b = from;
        while (b < text.size() && text[b] != ' ' && text[b] != '\n' && text[b] != '"') ++b;
        return b;
    };
    for (size_t at = text.find("https://"); at != std::string::npos; at = text.find("https://", at + 1)) add(at, word_end(at), text.substr(at, word_end(at) - at), false);
    const std::string dir = uri.substr(0, uri.rfind('/') + 1);
    for (size_t at = text.find("GO:"); at != std::string::npos; at = text.find("GO:", at + 1)) add(at, word_end(at), dir + text.substr(at + 3, word_end(at) - at - 3) + "#L2,3", false);
    for (size_t at = text.find("LATE"); at != std::string::npos; at = text.find("LATE", at + 1)) add(at, at + 4, {}, true);
    reply(id, r + "]");
}

void inlay_hints(Value id, Value params) {
    const size_t a = offset_of(params["range"]["start"]), b = offset_of(params["range"]["end"]);
    std::string r = "[";
    bool first = true;
    auto hint = [&](size_t at, const std::string& label, int kind, bool left, bool right) {
        if (!first) r += ',';
        first = false;
        r += "{\"position\":";
        position_json(r, at);
        r += ",\"label\":";
        json::quote(r, label);
        r += ",\"kind\":" + std::to_string(kind) + (left ? ",\"paddingLeft\":true" : "") + (right ? ",\"paddingRight\":true" : "") + "}";
    };
    for (size_t at = text.find("call(", a); at != std::string::npos && at < b; at = text.find("call(", at + 1)) {
        static const char* const names[] = {"first:", "second:", "third:"};
        size_t i = at + 5;
        for (int arg = 0; arg < 3 && i < text.size() && text[i] != ')' && text[i] != '\n'; ++arg) {
            while (i < text.size() && text[i] == ' ') ++i;
            hint(i, names[arg], 2, false, true);
            while (i < text.size() && text[i] != ',' && text[i] != ')' && text[i] != '\n') ++i;
            if (i < text.size() && text[i] == ',') ++i;
        }
    }
    for (size_t at = text.find("auto ", a); at != std::string::npos && at < b; at = text.find("auto ", at + 1)) {
        size_t e = at + 5;
        while (e < text.size() && word_char(text[e])) ++e;
        if (e > at + 5) hint(e, ": int", 1, false, false);
    }
    r += "]";
    reply(id, r);
}

// The lines the preprocessor would leave out, as clangd sees them with no
// macro defined: those between the directives of a branch not taken.
std::vector<bool> left_out(const std::string& t) {
    std::vector<bool> out;
    struct Branch {
        bool outer_on, on, taken;  // (whether the lines around it are kept, this branch is, one was)
    };
    std::vector<Branch> stack;
    bool on = true, carried = false;  // (carried: the line is a directive's, carried on by a backslash)
    for (size_t at = 0; at <= t.size();) {
        size_t end = t.find('\n', at);
        if (end == std::string::npos) end = t.size();
        std::string_view line(t.data() + at, end - at);
        out.push_back(carried ? out.back() : !on);
        size_t i = line.find_first_not_of(" \t");
        const bool was_carried = std::exchange(carried, line.ends_with('\\'));
        if (!was_carried && i != std::string_view::npos && line[i] == '#') {
            std::string_view d = line.substr(i + 1);
            d.remove_prefix(std::min(d.find_first_not_of(" \t"), d.size()));
            auto taken = [&](std::string_view cond, bool ifndef) {
                if (ifndef) return true;
                cond.remove_prefix(std::min(cond.find_first_not_of(" \t"), cond.size()));
                return cond.starts_with("1");
            };
            if (d.starts_with("if")) {
                const bool yes = on && taken(d.substr(d.starts_with("ifdef") ? 5 : d.starts_with("ifndef") ? 6 : 2), d.starts_with("ifndef"));
                stack.push_back({on, yes, yes});
                on = yes;
                out.back() = !stack.back().outer_on;
            } else if (!stack.empty() && (d.starts_with("elif") || d.starts_with("else"))) {
                Branch& b = stack.back();
                const bool was_on = b.on;
                b.on = b.outer_on && !b.taken && (d.starts_with("else") || taken(d.substr(4), false));
                b.taken = b.taken || b.on;
                on = b.on;
                // (clangd's run of lines left out goes on through an #elif
                // or #else that takes no branch after one not taken: the
                // directive is in the run.)
                out.back() = !b.outer_on || (!was_on && !b.on);
            } else if (!stack.empty() && d.starts_with("endif")) {
                on = stack.back().outer_on;
                stack.pop_back();
                out.back() = !on;
            }
        }
        at = end + 1;
    }
    return out;
}

// Semantic tokens: the legend is type, parameter, function, macro, comment;
// the one modifier, readonly, is on the macros.
std::vector<unsigned> tokens_of(const std::string& t) {
    std::vector<unsigned> out;
    const std::vector<bool> out_lines = left_out(t);
    long last_line = 0, last_ch = 0;
    // (Where the walk is, as a line and column, so that a big text is gone
    // through once rather than from its start for every token.)
    size_t at = 0;
    long at_line = 0, at_ch = 0;
    auto position = [&](size_t off, long* line, long* ch) {
        for (; at < off && at < t.size(); ++at) {
            const unsigned char b = static_cast<unsigned char>(t[at]);
            if (b == '\n') ++at_line, at_ch = 0;
            else if (utf16) at_ch += ((b & 0xC0) != 0x80) + (b >= 0xF0);
            else ++at_ch;
        }
        *line = at_line;
        *ch = at_ch;
    };
    // (A line left out, the first time the walk comes to it: a comment, whole.)
    long left_line = -1;
    auto emit = [&](long line, long ch, long len, unsigned type, unsigned mods) {
        out.push_back(static_cast<unsigned>(line - last_line));
        out.push_back(static_cast<unsigned>(line == last_line ? ch - last_ch : ch));
        out.push_back(static_cast<unsigned>(len));
        out.push_back(type);
        out.push_back(mods);
        last_line = line;
        last_ch = ch;
    };
    for (size_t i = 0; i < t.size();) {
        if (t[i] != '\n' && (i == 0 || t[i - 1] == '\n')) {
            long line, ch;
            position(i, &line, &ch);
            if (line > left_line && static_cast<size_t>(line) < out_lines.size() && out_lines[static_cast<size_t>(line)]) {
                left_line = line;
                const size_t e = std::min(t.find('\n', i), t.size());
                long line_e, ch_e;
                position(e, &line_e, &ch_e);
                emit(line, 0, ch_e, 4, 0);
                i = e;
                continue;
            }
        }
        if (comment_tokens && t.compare(i, 2, "//") == 0) {
            const size_t e = std::min(t.find('\n', i), t.size());
            long line, ch, line_e, ch_e;
            position(i, &line, &ch);
            position(e, &line_e, &ch_e);
            emit(line, ch, ch_e - ch, 4, 0);
            i = e;
            continue;
        }
        if (!word_char(t[i]) || (i > 0 && word_char(t[i - 1]))) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < t.size() && word_char(t[e])) ++e;
        const std::string w = t.substr(i, e - i);
        int type = -1;
        bool caps = w.size() >= 2;
        for (const char c : w) caps = caps && ((c >= 'A' && c <= 'Z') || c == '_');
        if (w == "Widget") type = 0;
        else if (w.starts_with("p_")) type = 1;
        else if (w == "call") type = 2;
        else if (caps && w != "ERROR" && w != "WARN" && w != "INFO" && w != "HINT") type = 3;
        if (type >= 0) {
            long line, ch, line_e, ch_e;
            position(i, &line, &ch);
            position(e, &line_e, &ch_e);
            emit(line, ch, ch_e - ch, static_cast<unsigned>(type), type == 3 ? 1u : 0u);
        }
        i = e;
    }
    return out;
}

void tokens(Value id, Value params, bool delta) {
    Document& d = docs[uri];
    const std::vector<unsigned> now = tokens_of(text);
    const long result = next_result++;
    std::string r = "{\"resultId\":\"" + std::to_string(result) + "\",";
    auto list = [&](const std::vector<unsigned>& v, size_t from, size_t to) {
        std::string s = "[";
        for (size_t i = from; i < to; ++i) s += (i > from ? "," : "") + std::to_string(v[i]);
        return s + "]";
    };
    if (delta && params["previousResultId"].str() == std::to_string(d.tokens_id)) {
        // The change: what differs between the first and the last numbers that differ.
        size_t lead = 0;
        while (lead < now.size() && lead < d.tokens.size() && now[lead] == d.tokens[lead]) ++lead;
        size_t tail = 0;
        while (tail < now.size() - lead && tail < d.tokens.size() - lead && now[now.size() - 1 - tail] == d.tokens[d.tokens.size() - 1 - tail]) ++tail;
        r += "\"edits\":[{\"start\":" + std::to_string(lead) + ",\"deleteCount\":" + std::to_string(d.tokens.size() - lead - tail) +
             ",\"data\":" + list(now, lead, now.size() - tail) + "}]}";
    } else {
        r += "\"data\":" + list(now, 0, now.size()) + "}";
    }
    d.tokens = now;
    d.tokens_id = result;
    reply(id, r);
}

// What a build of the document found (--checks).
void publish_build(const std::string& u) {
    const Document& d = docs[u];
    std::string m = R"({"jsonrpc":"2.0","method":"textDocument/publishDiagnostics","params":{"uri":)", items;
    json::quote(m, u);
    for (size_t at = d.text.find("BUILD"); at != std::string::npos; at = d.text.find("BUILD", at + 5)) {
        items += items.empty() ? "{\"range\":" : ",{\"range\":";
        range_json(items, at, at + 5, d.text);
        items += R"(,"severity":1,"source":"build","message":"found BUILD"})";
    }
    send(m + ",\"version\":" + std::to_string(d.version) + ",\"diagnostics\":[" + items + "]}}");
}

void pull_document(Value id, Value params) {
    const std::string u(params["textDocument"]["uri"].str());
    if (static bool gave_up = false; checks && !std::exchange(gave_up, true)) {
        std::string m = R"({"jsonrpc":"2.0","id":)";
        json::dump(m, id);
        return send(m + R"(,"error":{"code":-32802,"message":"server cancelled the request","data":{"retriggerRequest":true}}})");
    }
    reply(id, R"({"kind":"full","items":)" + diagnostics_of(docs[u].text, u) + "}");
}

void pull_workspace(Value id) {
    std::string r = "{\"items\":[";
    bool first = true;
    for (const auto& [u, t] : closed_files()) {
        if (t.find("ERROR") == std::string::npos && t.find("WARN") == std::string::npos) continue;
        if (!first) r += ',';
        first = false;
        r += "{\"uri\":";
        json::quote(r, u);
        r += R"(,"version":null,"kind":"full","items":)" + diagnostics_of(t, u) + "}";
    }
    r += "]}";
    reply(id, r);
}

}  // namespace

// Call and type hierarchies, in the document: a function's calls are the
// names of functions followed by "(" in its lines (up to the next one); a
// type's supertype is what follows ":" in "struct B : A {". Each item
// says its name again in "data", read back from what blit sends (which
// is the item as it was given).
struct FakeFn {
    std::string name;
    size_t at = 0, end = 0;  // its name, and where its lines end
};
std::vector<FakeFn> functions_of(const std::string& t) {
    std::vector<FakeFn> out;
    auto add = [&](const FakeSymbol& f) { out.push_back({f.name, f.at, t.size()}); };
    for (const FakeSymbol& s : symbols_of(t)) {
        if (s.kind == 12) add(s);
        for (const FakeSymbol& k : s.kids) add(k);
    }
    std::sort(out.begin(), out.end(), [](const FakeFn& a, const FakeFn& b) { return a.at < b.at; });
    for (size_t i = 0; i + 1 < out.size(); ++i) out[i].end = out[i + 1].at;
    return out;
}

void hier_item(std::string& r, const std::string& name, int kind, size_t at, const char* key) {
    r += "{\"name\":";
    json::quote(r, name);
    r += ",\"kind\":" + std::to_string(kind) + ",\"detail\":\"" + (kind == 12 ? "()" : "") + "\",\"uri\":";
    json::quote(r, uri);
    r += ",\"range\":";
    range_json(r, at, at + name.size());
    r += ",\"selectionRange\":";
    range_json(r, at, at + name.size());
    r += ",\"data\":{\"" + std::string(key) + "\":";
    json::quote(r, name);
    r += "}}";
}

// The calls in a function's lines (after its name): each callee and where.
std::vector<std::pair<std::string, size_t>> calls_in(const FakeFn& f, const std::vector<FakeFn>& all) {
    std::vector<std::pair<std::string, size_t>> out;
    const size_t from = text.find('\n', f.at);
    for (size_t i = from == std::string::npos ? f.end : from; i < f.end && i < text.size(); ++i) {
        if (!word_char(text[i]) || (i > 0 && word_char(text[i - 1]))) continue;
        size_t e = i;
        while (e < text.size() && word_char(text[e])) ++e;
        if (e < text.size() && text[e] == '(') {
            const std::string w = text.substr(i, e - i);
            for (const FakeFn& g : all)
                if (g.name == w) out.emplace_back(w, i);
        }
        i = e;
    }
    return out;
}

void prepare_calls(Value id, Value params) {
    const std::string w = word_at(offset_of(params["position"]));
    for (const FakeFn& f : functions_of(text))
        if (f.name == w) {
            std::string r = "[";
            hier_item(r, f.name, 12, f.at, "fn");
            return reply(id, r + "]");
        }
    reply(id, "null");
}

void calls(Value id, Value params, bool incoming) {
    const std::string name(params["item"]["data"]["fn"].str());
    const std::vector<FakeFn> all = functions_of(text);
    std::string r = "[";
    bool first = true;
    auto item_of = [&](const std::string& n) {
        for (const FakeFn& g : all)
            if (g.name == n) return g;
        return FakeFn{};
    };
    for (const FakeFn& f : all) {
        if (incoming ? false : f.name != name) continue;
        // Coming in: each function that calls it, with where; going out: each it calls.
        std::vector<std::pair<std::string, size_t>> found = calls_in(f, all);
        if (!incoming) {
            for (const auto& [callee, at] : found) {
                r += first ? "{\"to\":" : ",{\"to\":";
                first = false;
                hier_item(r, callee, 12, item_of(callee).at, "fn");
                r += ",\"fromRanges\":[";
                range_json(r, at, at + callee.size());
                r += "]}";
            }
        }
    }
    if (incoming)
        for (const FakeFn& f : all) {
            std::string ranges;
            for (const auto& [callee, at] : calls_in(f, all))
                if (callee == name) {
                    if (!ranges.empty()) ranges += ',';
                    range_json(ranges, at, at + callee.size());
                }
            if (ranges.empty()) continue;
            r += first ? "{\"from\":" : ",{\"from\":";
            first = false;
            hier_item(r, f.name, 12, f.at, "fn");
            r += ",\"fromRanges\":[" + ranges + "]}";
        }
    reply(id, r + "]");
}

// Each struct or class, where its name is, and its supertype ("" none).
std::vector<std::tuple<std::string, size_t, std::string>> types_of(const std::string& t) {
    std::vector<std::tuple<std::string, size_t, std::string>> out;
    for (size_t ls = 0; ls < t.size();) {
        size_t le = t.find('\n', ls);
        if (le == std::string::npos) le = t.size();
        const std::string line = t.substr(ls, le - ls);
        for (const char* kw : {"struct ", "class "})
            if (line.rfind(kw, 0) == 0) {
                const size_t p = std::strlen(kw);
                size_t e = p;
                while (e < line.size() && word_char(line[e])) ++e;
                std::string base;
                if (e < line.size() && line[e] == '(') {  // (Python's: "class B(A):")
                    base = line.substr(e + 1, line.find_first_of(",)", e) - e - 1);
                } else if (const size_t colon = line.find(':', e); colon != std::string::npos) {
                    size_t b = colon + 1;
                    while (b < line.size() && line[b] == ' ') ++b;
                    if (line.compare(b, 7, "public ") == 0) b += 7;
                    size_t be = b;
                    while (be < line.size() && word_char(line[be])) ++be;
                    base = line.substr(b, be - b);
                }
                out.emplace_back(line.substr(p, e - p), ls + p, base);
            }
        ls = le + 1;
    }
    return out;
}

void prepare_types(Value id, Value params) {
    const std::string w = word_at(offset_of(params["position"]));
    for (const auto& [name, at, base] : types_of(text))
        if (name == w) {
            std::string r = "[";
            hier_item(r, name, 23, at, "type");
            return reply(id, r + "]");
        }
    reply(id, "null");
}

void types(Value id, Value params, bool super) {
    const std::string name(params["item"]["data"]["type"].str());
    const auto all = types_of(text);
    std::string r = "[";
    bool first = true;
    for (const auto& [n, at, base] : all) {
        const bool wanted = super ? false : base == name;
        bool is_base = false;
        if (super)
            for (const auto& [m, mat, mbase] : all) is_base = is_base || (m == name && mbase == n);
        if (!wanted && !is_base) continue;
        if (!first) r += ',';
        first = false;
        hier_item(r, n, 23, at, "type");
    }
    reply(id, r + "]");
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--utf8") utf16 = false;
        else if (a == "--full") sync_kind = 1;
        else if (a == "--slow" && i + 1 < argc) slow_ms = std::atoi(argv[++i]);
        else if (a == "--late" && i + 1 < argc) late_ms = std::atoi(argv[++i]);
        else if (a == "--die-after" && i + 1 < argc) die_after = std::atol(argv[++i]);
        else if (a == "--crash-once" && i + 1 < argc) crash_once = argv[++i];
        else if (a == "--say") say = true;
        else if (a == "--items" && i + 1 < argc) pad_items = std::atol(argv[++i]);
        else if (a == "--unasked") unasked = true;
        else if (a == "--no-answer") no_answer = true;
        else if (a == "--quiet") quiet = true;
        else if (a == "--pull") pull = true;
        else if (a == "--checks") pull = checks = true;
        else if (a == "--workspace") pull = workspace = true;
        else if (a == "--no-prepare") prepare = false;
        else if (a == "--changes") by_changes = true;
        else if (a == "--rename-file") rename_file = true;
        else if (a == "--moves" && i + 1 < argc) moves_log = argv[++i];
        else if (a == "--many") many = true;
        else if (a == "--noise") noise = true;
        else if (a == "--default-rename") default_rename = true;
        else if (a == "--close-input" && i + 1 < argc) close_input_ms = std::atoi(argv[++i]);
        else if (a == "--hints-once") hints_once = true;
        else if (a == "--index" && i + 1 < argc) index_ms = std::atoi(argv[++i]);
        else if (a == "--defs" && i + 1 < argc) defs = argv[++i];
        else if (a == "--hold-defs") hold_defs = true;
        else if (a == "--comments") comment_tokens = true;
        else if (a == "--postfix") postfix_items = true;
        else if (a == "--words") own_words = true;
        else if (a == "--name" && i + 1 < argc) source = argv[++i];
        else if (a == "--signed") signed_answers = true;
        else if (a == "--functions") hover_kind = "function";
        else if (a == "--structs") hover_kind = "struct";
        else if (a == "--no-format") no_format = true;
        else if (a == "--no-range") no_range = true;
        else if (a == "--commands" && i + 1 < argc) commands_log = argv[++i];
        else if (a == "--no-navigation") no_navigation = true;
        else if (a == "--no-types") no_types = true;
        else if (a == "--use-kinds") use_kinds = true;
        else if (a == "--log") log_lines = true;
        else if (a == "--opened" && i + 1 < argc) opened_log = argv[++i];
        else if (a == "--watch" && i + 1 < argc) watch_log = argv[++i];
        else if (a == "--section" && i + 1 < argc) sections.push_back(argv[++i]);
        else if (a == "--once") settings_once = true;
        else if (a == "--configured" && i + 1 < argc) configured_log = argv[++i];
        else if (a == "--started" && i + 1 < argc) started_log = argv[++i];
        else if (a == "--heard" && i + 1 < argc) heard_log = argv[++i];
    }
    if (close_input_ms > 0 || index_ms >= 0) setvbuf(stdin, nullptr, _IONBF, 0);  // (what has come is all read: poll() says when more has)
    const std::vector<std::string> rest_args(argv + 1, argv + argc);
    std::string body;
    while ((index_tick(), still_reading()) && read_message(&body)) {
        if (die_after >= 0 && handled++ >= die_after) return 3;
        json::Doc doc;
        if (!doc.parse(body)) continue;
        const Value v = doc.root();
        const std::string_view method = v["method"].str();
        const Value id = v["id"], params = v["params"];
        if (params["textDocument"]["uri"].is_string() && method != "textDocument/didOpen") select(std::string(params["textDocument"]["uri"].str()));
        if (!crash_once.empty() && method != "initialize" && method != "initialized" && method != "textDocument/didOpen" && access(crash_once.c_str(), F_OK) != 0) {
            if (FILE* f = std::fopen(crash_once.c_str(), "w")) std::fclose(f);
            std::abort();
        }
        if (method == "initialize" && !started_log.empty())
            if (FILE* f = std::fopen(started_log.c_str(), "w")) {
                for (const std::string& w : rest_args) std::fprintf(f, "%s\n", w.c_str());
                std::string o;
                json::dump(o, params["initializationOptions"]);
                std::fprintf(f, "%s\n", o.c_str());
                std::fclose(f);
            }
        if (method == "workspace/didChangeConfiguration" && !heard_log.empty())
            if (FILE* f = std::fopen(heard_log.c_str(), "a")) {
                std::string o;
                json::dump(o, params["settings"]);
                std::fprintf(f, "%s\n", o.c_str());
                std::fclose(f);
            }
        if (method == "initialize") {
            // Honour the encoding only if the client offered it.
            bool offered_utf8 = false;
            for (Value e : params["capabilities"]["general"]["positionEncodings"]) offered_utf8 |= e.str() == "utf-8";
            if (!offered_utf8) utf16 = true;
            related = params["capabilities"]["textDocument"]["publishDiagnostics"]["relatedInformation"].boolean(false);
            root_path = path_of(std::string(params["rootUri"].str()));
            std::string caps = std::string(R"({"capabilities":{"positionEncoding":")") + (utf16 ? "utf-16" : "utf-8") +
                               R"(","textDocumentSync":{"openClose":true,"change":)" + std::to_string(sync_kind) +
                               R"(,"save":true},"completionProvider":{"triggerCharacters":[".",">",":"],"resolveProvider":true},"hoverProvider":true,)"
                               R"("signatureHelpProvider":{"triggerCharacters":["(",","]},"definitionProvider":true,)"
                               R"("referencesProvider":true,"renameProvider":)" +
                               (prepare ? R"({"prepareProvider":true})" : "true") +
                               (no_format ? R"(,"documentFormattingProvider":false,"documentRangeFormattingProvider":false,)"
                                : no_range ? R"(,"documentFormattingProvider":true,"documentRangeFormattingProvider":false,)" : R"(,"documentFormattingProvider":true,"documentRangeFormattingProvider":true,)") +
                               R"("codeActionProvider":{"resolveProvider":true},"codeLensProvider":{"resolveProvider":true},"documentLinkProvider":{"resolveProvider":true},"executeCommandProvider":{"commands":["fake.comment","fake.chosen","fake.places","fake.echo","fake.show","fake.louder"]},)"
                               R"("inlayHintProvider":true,"implementationProvider":true,"typeDefinitionProvider":true,)"
                               R"("declarationProvider":true,"documentHighlightProvider":true,"documentSymbolProvider":true,)"
                               R"("workspaceSymbolProvider":true,"callHierarchyProvider":true,"typeHierarchyProvider":true,)"
                               R"("semanticTokensProvider":{"legend":{"tokenTypes":["type","parameter","function","macro","comment"],)"
                               R"("tokenModifiers":["readonly"]},"full":{"delta":true}})";
            if (no_navigation)
                for (const char* what : {"hover", "definition", "references", "implementation", "typeDefinition", "declaration", "documentHighlight", "documentSymbol",
                                         "workspaceSymbol", "callHierarchy", "typeHierarchy"}) {
                    const std::string on = std::string("\"") + what + "Provider\":true";
                    if (const size_t at = caps.find(on); at != std::string::npos) caps.replace(at, on.size(), std::string("\"") + what + "Provider\":false");
                }
            if (no_types)
                if (const std::string on = "\"typeHierarchyProvider\":true"; caps.find(on) != std::string::npos) caps.replace(caps.find(on), on.size(), "\"typeHierarchyProvider\":false");
            if (pull) caps += std::string(R"(,"diagnosticProvider":{"interFileDependencies":false,"workspaceDiagnostics":)") + (workspace ? "true" : "false") + "}";
            if (!moves_log.empty()) {
                const std::string of = R"({"filters":[{"scheme":"file","pattern":{"glob":"**/*.cpp","matches":"file"}}]})";
                caps += R"(,"workspace":{"fileOperations":{"willRename":)" + of + R"(,"didRename":)" + of + "}}";
            }
            caps += "}}";
            reply(id, caps);
        } else if (method == "initialized" && say) {  // (an error said twice, a note, and a question with an action)
            for (const char* m : {R"({"type":1,"message":"fake: cannot load the workspace"})", R"({"type":1,"message":"fake: cannot load the workspace"})",
                                  R"({"type":3,"message":"fake: a note for the log"})"})
                send(std::string(R"({"jsonrpc":"2.0","method":"window/showMessage","params":)") + m + "}");
            send(R"({"jsonrpc":"2.0","id":9300,"method":"window/showMessageRequest","params":{"type":2,"message":"fake: use the other settings?","actions":[{"title":"Use them"}]}})");
            continue;
        } else if (method.empty() && id.integer() == 9103) {
            send(std::string(R"({"jsonrpc":"2.0","method":"window/showMessage","params":{"type":2,"message":"fake: applied )") + (v["result"]["applied"].boolean() ? "true" : "false") + "\"}}");
            continue;
        } else if (method.empty() && id.integer() == 9300) {  // (its answer, said back)
            std::string m = R"({"jsonrpc":"2.0","method":"window/showMessage","params":{"type":2,"message":)";
            json::quote(m, "fake: chose " + std::string(v["result"].is_object() ? v["result"]["title"].str() : "nothing"));
            send(m + "}}");
            continue;
        } else if (method.empty() && id.integer() == 9002 && !watch_log.empty()) {  // (the registration answered: FILE.registered made, for the test to wait for)
            if (FILE* f = std::fopen((watch_log + ".registered").c_str(), "w")) std::fclose(f);
            continue;
        } else if (method == "initialized" && !watch_log.empty()) {
            std::string base;
            json::quote(base, "file://" + root_path);
            send(R"({"jsonrpc":"2.0","id":9002,"method":"client/registerCapability","params":{"registrations":[{"id":"w1","method":"workspace/didChangeWatchedFiles",)"
                 R"("registerOptions":{"watchers":[{"globPattern":{"baseUri":)" + base + R"(,"pattern":"**/*.{toml,watched}"}},)"
                 R"({"globPattern":"**/keep.me","kind":5}]}}]}})");
            continue;
        } else if (method == "workspace/didChangeWatchedFiles") {
            if (FILE* f = std::fopen(watch_log.c_str(), "a")) {
                for (Value ch : params["changes"]) {
                    std::string p = path_of(std::string(ch["uri"].str()));
                    if (p.starts_with(root_path + "/")) p = p.substr(root_path.size() + 1);
                    std::fprintf(f, "%d %s\n", static_cast<int>(ch["type"].integer()), p.c_str());
                }
                std::fclose(f);
            }
            continue;
        } else if (method == "initialized" && log_lines) {
            std::fprintf(stderr, "fake: indexing 3 files\n");
            std::fflush(stderr);
            send(R"({"jsonrpc":"2.0","method":"window/logMessage","params":{"type":3,"message":"fake: ready"}})");
            continue;
        } else if (method == "initialized" || (method == "workspace/didChangeConfiguration" && !settings_once)) {
            // (Asked again when told the settings changed, as pyright does.)
            if (sections.empty()) sections.push_back("fake.level");
            std::string ask = R"({"jsonrpc":"2.0","id":9000,"method":"workspace/configuration","params":{"items":[)";
            for (size_t k = 0; k < sections.size(); ++k) {
                ask += k ? R"(,{"section":)" : R"({"section":)";
                json::quote(ask, sections[k]);
                ask += "}";
            }
            send(ask + "]}}");
            if (method == "initialized" && index_ms >= 0) {  // (as clangd does: a progress to be shown asked for, begun, and how far it is)
                send(R"({"jsonrpc":"2.0","id":9001,"method":"window/workDoneProgress/create","params":{"token":"backgroundIndexProgress"}})");
                progress(R"({"kind":"begin","title":"indexing","percentage":0})");
                progress(R"({"kind":"report","message":"1/2","percentage":50})");
                index_end = now_ms() + index_ms;
            }
        } else if (method.empty() && id.integer() == 9000) {
            std::string value;
            json::dump(value, v["result"].at(0));
            config_value = value;
            if (FILE* f = configured_log.empty() ? nullptr : std::fopen(configured_log.c_str(), "a")) {
                for (size_t k = 0; k < sections.size(); ++k) {
                    std::string each;
                    json::dump(each, v["result"].at(k));
                    std::fprintf(f, "%s = %s\n", sections[k].c_str(), each.c_str());
                }
                std::fclose(f);
            }
        } else if (method.empty()) {
            // (The answer to workspace/applyEdit: nothing to do with it.)
        } else if (method == "textDocument/didOpen") {
            const std::string u(params["textDocument"]["uri"].str());
            Document& d = docs[u];
            d.text = params["textDocument"]["text"].str();
            d.version = static_cast<long>(params["textDocument"]["version"].integer());
            if (FILE* f = opened_log.empty() ? nullptr : std::fopen(opened_log.c_str(), "a")) {
                std::fprintf(f, "%s %s\n", std::string(params["textDocument"]["languageId"].str()).c_str(), u.substr(u.rfind('/') + 1).c_str());
                std::fclose(f);
            }
            publish(u);
            if (checks) publish_build(u);
        } else if (method == "textDocument/didChange") {
            Document& d = docs[uri];
            d.version = static_cast<long>(params["textDocument"]["version"].integer());
            for (Value c : params["contentChanges"]) {
                if (c["range"].exists()) {
                    const size_t a = offset_of(d.text, static_cast<long>(c["range"]["start"]["line"].integer()), static_cast<long>(c["range"]["start"]["character"].integer()));
                    const size_t b = offset_of(d.text, static_cast<long>(c["range"]["end"]["line"].integer()), static_cast<long>(c["range"]["end"]["character"].integer()));
                    d.text.replace(a, b >= a ? b - a : 0, c["text"].str());
                } else {
                    d.text = c["text"].str();
                }
            }
            text = d.text;
            if (!quiet) publish(uri);
        } else if (method == "textDocument/didClose") {
            docs.erase(uri);
            if (!pull) {  // (what it said about the file is withdrawn)
                std::string m = R"({"jsonrpc":"2.0","method":"textDocument/publishDiagnostics","params":{"uri":)";
                json::quote(m, uri);
                m += R"(,"diagnostics":[]}})";
                send(m);
            }
        } else if (method == "textDocument/didSave") {
        } else if (method == "textDocument/completion") {
            completion(id, params);
        } else if (method == "completionItem/resolve") {  // the item back, its documentation filled in
            std::string r = "{\"label\":";
            json::quote(r, params["label"].str());
            r += ",\"detail\":";
            json::quote(r, params["detail"].str());
            r += ",\"documentation\":{\"kind\":\"markdown\",\"value\":\"Asked for: **";
            r += std::string(params["data"]["word"].str()) + "**.\"}}";
            reply(id, r);
        } else if (method == "textDocument/hover") {
            hover(id, params);
        } else if (method == "textDocument/signatureHelp") {
            signature(id, params);
        } else if (method == "textDocument/definition") {
            holding = hold_defs;
            definition(id, params);
            holding = false;
        } else if (method == "textDocument/references") {
            references(id, params);
        } else if (method == "textDocument/implementation" || method == "textDocument/typeDefinition" || method == "textDocument/declaration") {
            places(id, params, method);
        } else if (method == "textDocument/documentHighlight") {
            highlight(id, params);
        } else if (method == "textDocument/documentSymbol") {
            outline(id);
        } else if (method == "workspace/symbol") {
            workspace_symbols(id, params);
        } else if (method == "textDocument/prepareCallHierarchy") {
            prepare_calls(id, params);
        } else if (method == "callHierarchy/incomingCalls" || method == "callHierarchy/outgoingCalls") {
            calls(id, params, method == "callHierarchy/incomingCalls");
        } else if (method == "textDocument/prepareTypeHierarchy") {
            prepare_types(id, params);
        } else if (method == "typeHierarchy/supertypes" || method == "typeHierarchy/subtypes") {
            types(id, params, method == "typeHierarchy/supertypes");
        } else if (method == "textDocument/switchSourceHeader") {
            switch_header(id, params);
        } else if (method == "textDocument/prepareRename") {
            prepare_rename(id, params);
        } else if (method == "textDocument/rename") {
            if (late_ms > 0) usleep(static_cast<useconds_t>(late_ms) * 1000);
            rename(id, params);
        } else if (method == "workspace/willRenameFiles") {
            note_moves(params, "will");
            if (late_ms > 0) usleep(static_cast<useconds_t>(late_ms) * 1000);
            will_rename(id, params);
        } else if (method == "workspace/didRenameFiles") {
            note_moves(params, "did");
        } else if (method == "textDocument/formatting" || method == "textDocument/rangeFormatting") {
            if (!held.empty()) send(std::exchange(held, {}));
            formatting(id, params, method == "textDocument/rangeFormatting");
        } else if (method == "textDocument/codeAction") {
            if (late_ms > 0) usleep(static_cast<useconds_t>(late_ms) * 1000);
            code_actions(id, params);
        } else if (method == "codeAction/resolve") {
            if (late_ms > 0) usleep(static_cast<useconds_t>(late_ms) * 1000);
            resolve(id, params);
        } else if (method == "workspace/executeCommand") {
            if (!no_answer) execute(id, params);
        } else if (method == "textDocument/documentLink") {
            document_links(id);
        } else if (method == "documentLink/resolve") {
            std::string r;
            json::dump(r, params);
            r.pop_back();  // (the link as sent, its target added)
            reply(id, r + R"(,"target":"https://late.example/"})");
        } else if (method == "textDocument/codeLens") {
            code_lenses(id);
        } else if (method == "codeLens/resolve") {
            resolve_lens(id, params);
        } else if (method == "textDocument/inlayHint") {
            if (hints_once && hints_answered++) reply_error(id, "no hints now");
            else inlay_hints(id, params);
        } else if (method == "textDocument/semanticTokens/full" || method == "textDocument/semanticTokens/full/delta") {
            tokens(id, params, method.ends_with("delta"));
        } else if (method == "textDocument/diagnostic") {
            pull_document(id, params);
        } else if (method == "workspace/diagnostic") {
            pull_workspace(id);
        } else if (method == "shutdown") {
            reply(id, "null");
        } else if (method == "exit") {
            return 0;
        } else if (id.exists() && !method.empty()) {
            std::string m = R"({"jsonrpc":"2.0","id":)";
            json::dump(m, id);
            m += R"(,"error":{"code":-32601,"message":"no such method"}})";
            send(m);
        }
    }
    return 0;
}
