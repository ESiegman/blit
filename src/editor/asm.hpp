#pragma once
// A file's assembly as its compiler makes it (-S -g), read for showing
// beside the source: the code and its labels, without the directives and
// the debug information's sections, each line with the source line it is
// of (from the .file and .loc directives GCC and Clang write).
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "lineplaces.hpp"

namespace blit {

struct AsmView {
    std::string text;           // a line each, the last without its end
    std::vector<u32> line;      // for each of its lines: the source line (from 1; 0: none, or another file's)
    std::vector<u32> off;       // its colours: from each offset on, a style (3 a label, 4 a comment)
    std::vector<u8> style;
    LinePlaces places;          // for each of its lines: every place it is of, headers' and the calls it was inlined at too (read_asm's)
};
// `source`: the file compiled, as a full path (its lines are the ones known).
// (demangle: C++'s mangled names, _Z..., shown as the source has them.)
AsmView read_asm(std::string_view text, std::string_view source, bool demangle = true);
// The file preprocessed (-E), read for showing beside the source: its line
// markers taken out, each line with the line of the file compiled it came
// from (0: a header's, or none), runs of blank lines made one. (`off` and
// `style` empty: the tab is coloured as the language.)
AsmView read_preprocessed(std::string_view text, std::string_view source);
// The options to compile a file again with when its assembly does not say
// which line each instruction is of (a compiler whose assembler lacks what
// it would say it with writes the table of lines itself, in the debug
// information); empty: it does say, or nothing makes this compiler.
std::vector<std::string> asm_lines_options(std::string_view text);
// C++'s mangled names in text (_Z..., and Mach-O's __Z...) demangled.
std::string demangle_names(std::string_view text);

// What a file's tab beside it shows: its assembly, its preprocessed text, or
// a compiler's IR of it (ir.hpp).
enum class AsmKind : u8 { kAssembly, kPreprocessed, kIr };

// Whether a command's program takes cl's options, not GCC's (cl, clang-cl), by its name.
bool msvc_driver(std::string_view program);

// A compile_commands.json's command for `file`: its words and the folder
// to run them in. False: no entry for it.
bool compile_entry(std::string_view compile_commands, std::string_view file, std::vector<std::string>* words, std::string* dir);
// Each of its commands: the file (its full path), its words and the folder to run them in.
struct CompileCommand {
    std::string file, dir;
    std::vector<std::string> words;
};
std::vector<CompileCommand> compile_commands_read(std::string_view compile_commands);
// The same, read once to be asked about many files: each file's command
// (its first, where it has several), in the database's order and by its path.
class CompileDatabase {
public:
    CompileDatabase() = default;
    explicit CompileDatabase(std::string_view compile_commands);
    const std::vector<CompileCommand>& commands() const { return commands_; }
    const CompileCommand* find(const std::string& file) const;  // (null: no command for it)

private:
    std::vector<CompileCommand> commands_;
    std::unordered_map<std::string, size_t> by_file_;  // (which of commands_)
};
// Every file a compile_commands.json has a command for (full paths), in its order.
std::vector<std::string> compile_files(std::string_view compile_commands);
// A compile command's words turned into one that writes the file's
// assembly with line information (or its preprocessed text, with its line
// markers) to its standard output, with more options (`extra`, last, so
// that they win) before the file. (An IR's: only its outputs left out, for
// its adapter to say the rest.)
std::vector<std::string> compile_view_command(std::vector<std::string> words, AsmKind kind, const std::vector<std::string>& extra = {});
// The two together: false, no entry for the file.
bool asm_command(std::string_view compile_commands, std::string_view file, std::vector<std::string>* argv, std::string* dir, AsmKind kind = AsmKind::kAssembly,
                 const std::vector<std::string>& extra = {});
// A compile command's words turned into the static analyzer's run on its
// file: Clang's (--analyze, each step of a path it finds a note under its
// warning, as a build's output has them) where the compiler is Clang (cc
// and c++ on a Mac: `apple`), else GCC's (-fanalyzer, a note an event).
std::vector<std::string> analyzer_command(std::vector<std::string> words, bool apple);

}  // namespace blit
