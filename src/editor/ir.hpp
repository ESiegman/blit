#pragma once
// Compilers' intermediate representations, behind one interface: the IR
// tab (appasm.cpp), its names (appir.cpp) and what is built on them know
// only what is here, and each IR is an adapter in a file of its own (its
// name after ir: irllvm.cpp, irmlir.cpp, irgimple.cpp, irrtl.cpp), which
// alone knows its text and the compiler that writes it. A new IR is a new file that ends with
// BLIT_IR(...), and a line in CMakeLists.txt.
//
// A compiler's syntax tree is shown in the same way, by the same kind of
// adapter (syntaxtree.hpp has what those share).
//
// An adapter gives four things: whether a file is of it, by its name; its
// text read (colours, folds, functions, and every name with where it is
// defined); a compiler's output as the tab beside a file shows it, each
// line with the source line it is of; and the command that makes it out of
// the file's own build command.
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "lineplaces.hpp"
#include "syntax.hpp"

namespace blit {

// ---------------------------------------------------------------- an IR's text, read

// The colours an adapter gives its words, each a theme's capture (ir.cpp).
enum class IrInk : u8 { kPlain, kKeyword, kType, kNumber, kString, kConstant, kFunction, kGlobal, kValue, kLabel, kAttribute, kComment, kPunctuation };

// A name where it is written, and the thing it is the name of.
struct IrName {
    u32 at = 0, len = 0;  // bytes
    u32 of = 0;           // IrText::things
    bool def = false;     // it is defined here
};
// A value, a block, a function, a global, a type, a metadata node...
struct IrThing {
    std::string name;     // as the IR writes it
    u32 def = ~0u;        // where it is defined (a byte; ~0: nowhere in this text)
    u32 uses = 0;         // the names of it that do not define it
};
// A function's code as the graphs of it need it (irgraph.hpp): its blocks in
// the text's order, the ways from each to others, and the functions called.
struct IrWay {
    u32 to = 0;           // IrFunction::blocks
    std::string when;     // "true", a switch's "3, 7", "unwind" ("": always, or the IR does not say)
};
struct IrBlock {
    std::string name;     // as it is read ("for.body", "bb 4"), without the IR's marks
    u32 at = 0, end = 0;  // its text: from its label to past its last line with something in it
    std::vector<IrWay> ways;
};
struct IrCall {
    std::string name;     // as the IR writes it, without the IR's marks
    u32 at = 0;
    u32 callee = ~0u;     // IrText::functions (~0: its code is not here)
    u32 def = ~0u;        // where it is declared or defined (~0: nowhere)
};
struct IrFunction {
    std::string name;     // (a C++ one as its symbol, in an IR that writes those)
    u32 at = 0, end = 0, name_at = 0;
    std::vector<IrBlock> blocks;  // the first is where it starts; none: the IR has none, or they were not read
    std::vector<IrCall> calls;
    u32 indirect = 0;     // calls through a pointer
};
// What reading an IR's text gives besides its colours: the facts a Syntax
// keeps of it (Syntax::facts).
struct IrText {
    std::vector<IrName> names;    // by where they are
    std::vector<IrThing> things;
    std::vector<IrFunction> functions;  // those with their code here, by where they are
    // The function a byte is in (null: none).
    const IrFunction* function_at(u64 at) const;
    // The name at a byte (or that ends there); null: none.
    const IrName* name_at(u64 at) const;
};

// How an adapter says what it read: colours in the text's order, names in
// any, each in the scope it is written in. A name not defined in its scope
// is looked for in the one around it, whatever the order they are written
// in, so a branch to a later block and a global's use are one rule.
class IrReader {
public:
    explicit IrReader(std::string_view text);
    void ink(size_t from, size_t to, IrInk ink);
    void open();   // a scope in the one there is (a function's, a region's)
    void close();
    u32 depth() const { return static_cast<u32>(open_.size() - 1); }
    // `key`: the name as every use of it is written (the text there may be
    // longer: x_4(D) is a use of x). `out`: how many scopes out from the
    // innermost it belongs to (a label inside a nested block is its function's).
    void use(std::string_view key, size_t at, size_t len, u32 out = 0) { note(key, at, len, false, out); }
    void define(std::string_view key, size_t at, size_t len, u32 out = 0) { note(key, at, len, true, out); }
    // Defined at a place with no name written there (a block that is not labelled).
    void define_unwritten(std::string_view key, size_t at);
    void fold(size_t header_line, size_t last_line);  // lines from 0; the header stays on show
    // What the outline lists (`kind` a language server's SymbolKind: 12 a function, 13 a variable, 23 a struct).
    void symbol(std::string_view name, u8 kind, size_t start, size_t end, size_t name_at);
    // What the graphs of a function are drawn from, said in this order: the
    // function, each of its blocks with the ways on from it and the calls in
    // it, its end. `key`: the block as the ways to it name it, whether they
    // are written before it or after ("": none do); `from_above`: the block
    // before goes on into it. Its number is given back.
    void function(std::string_view name, size_t at, size_t name_at);
    u32 block(std::string_view key, std::string_view name, size_t at, bool from_above = false);
    void also(std::string_view key);  // the block being read goes by this name too
    void way(std::string_view key, std::string_view when = {});  // on from the block being read
    void link(u32 from, u32 to, std::string_view when = {});     // between two, by their numbers
    // A call, where its name is written (used there too: a name that turns
    // out to be a value of the function's is a call through a pointer; "" is one).
    void call(std::string_view name, size_t at);
    void function_end(size_t end);
    TextRead take();

private:
    struct Scope {
        std::unordered_map<std::string, u32> things;
    };
    void note(std::string_view key, size_t at, size_t len, bool def, u32 out);
    u32 thing(Scope& s, std::string_view key);
    std::string_view text_;
    std::vector<Scope> open_;
    std::shared_ptr<IrText> out_;
    std::vector<u32> into_;  // (a thing found to be one of an outer scope: which)
    struct Way {
        u32 from = 0, to = 0;  // (to ~0: by its key)
        std::string key, when;
    };
    std::vector<Way> ways_;  // of the function being read, as they were said
    std::unordered_map<std::string, u32> blocks_;
    bool in_function_ = false;
    TextRead read_;
};

// ---------------------------------------------------------------- a compiler's output, shown

// A compiler's output as the tab beside a file shows it: its text, and for
// each of its lines the source line it is of (from 1; 0: none, or another file's).
struct IrShown {
    std::string text;
    std::vector<u32> line;
    // Every place each line is of, headers' and the calls it was inlined at
    // too, where the adapter tells them (else `line` is all there is).
    LinePlaces places;
    // A syntax tree's: the piece of the source each line's node is of. More
    // exact than the line, and what the tab is linked by where there are any.
    std::vector<struct IrSpan> span;
};
// A place in the source as a compiler names it: a line from 1, and a column
// in bytes, here from 0. By these rather than by offsets, so that an edit
// not saved yet moves only what is on its own line.
struct IrPlace {
    u32 line = 0, col = 0;
    auto operator<=>(const IrPlace&) const = default;
};
struct IrSpan {
    IrPlace from, to;  // (`to` past its last byte)
    bool own = false;  // the node's own place, not its parent's for want of one
};
// The lines of a tree whose node is the smallest one at a place of the
// source (those of one that ends there, where none goes on), from 0, in order.
std::vector<u32> ir_nodes_at(const std::vector<IrSpan>& spans, IrPlace at);
// Those of the smallest node that has all of a piece of the source in it.
std::vector<u32> ir_nodes_around(const std::vector<IrSpan>& spans, const IrSpan& piece);

// ---------------------------------------------------------------- the command that makes it

// A compiler as a build names it: riscv32-unknown-elf-g++-14 is for the
// target "riscv32-unknown-elf", its kind "g++", its version "14".
struct CompilerName {
    std::string dir;      // its folder with the /, if it has one
    std::string target, kind, version;
    bool cxx = false;     // it is asked for C++ (its kind ends in ++)
};
CompilerName compiler_name(std::string_view program);
// The target a command's compiler builds for: by --target or -target, else
// by the compiler's name ("": this machine's).
std::string compile_target(const std::vector<std::string>& command);
// A compile command's words without its compiler that another compiler takes
// too: those that say what the code is (its folders, macros, language,
// optimization, machine) and the file, without its warnings and its
// compiler's own options.
std::vector<std::string> portable_options(const std::vector<std::string>& command);
// The command without what goes before its compiler (ccache and its like).
inline std::vector<std::string> without_launcher(std::vector<std::string> command) {
    auto launcher = [](std::string_view program) {
        program.remove_prefix(program.find_last_of('/') + 1);
        return program == "ccache" || program == "sccache" || program == "distcc" || program == "icecc";
    };
    while (command.size() > 1 && launcher(command[0])) command.erase(command.begin());
    return command;
}

// A compiler in a build of LLVM or GCC of your own (compiler.builds), for the target of a file's command.
struct OwnCompiler {
    std::vector<std::string> words;  // the program, and the options it takes to run where it was built
    std::string name;                // its build, as a heading calls it ("llvm")
    bool clang = false;              // (else GCC)
    bool first = false;              // the file is compiled by it, in place of the compiler its build names
};
struct OwnCompilers {
    std::vector<OwnCompiler> all;    // in the setting's order
    std::vector<std::string> bins;   // the folders with those builds' other programs (opt, llc, llvm-mca)
    std::vector<std::string> was;    // the file's command as its build has it, where one of `all` took its compiler's place
    // A program of theirs by its name, its whole path ("": none has it).
    std::string tool(const std::string& program) const;
    // A compiler or a program as a heading calls it: "llvm's clang++"; one that is not theirs, by its name alone.
    std::string called(const std::string& program) const;
    bool has(const std::string& program) const;
};
// Options as they are typed, a space between them.
std::string options_line(const std::vector<std::string>& options);
// How a file is compiled, as every view made of it is told (file_compile, appfilecompile.hpp).
struct FileCompile {
    bool found = false;
    std::vector<std::string> command;  // its compiler and the file's options, its outputs and what goes before its compiler left out
    std::vector<std::string> extra;    // the options set for the file, which go last so that they win
    std::string dir;                   // the folder it is run in
    std::string from;                  // the build whose database has the command ("": the plain compiler's)
    std::string source;                // the file it compiles, for a header's ("": the file itself)
    OwnCompilers own;
    // What a heading says of it, for a compiler made of `command`: whose it
    // is, if it is one of your own, and the options set ("": nothing to say).
    std::string note(const std::string& program) const;
};

struct IrAdapter {
    std::string lang;                // its language's id ("llvm-ir")
    std::string name;                // its name ("LLVM IR")
    std::vector<std::string> forms;  // what of it a compiler can be asked for, each as the list to choose from has it
    size_t last_form = 0;            // the one nearest the assembly, shown between it and the source
    std::string maker;               // the program that makes it, as one says it is not installed
    bool (*is_file)(std::string_view name);
    void (*read)(std::string_view text, IrReader& out);
    // (debug: the debug information's own lines too, as the compiler wrote them.)
    IrShown (*show)(std::string_view output, std::string_view source, bool debug) = nullptr;
    // In place of `show`, a syntax tree's: the compiler's output as a tree,
    // a node a line, each with its piece of `text`, the source's (syntaxtree.hpp).
    // Offered by a command of its own, apart from the IRs.
    IrShown (*tree)(std::string_view output, std::string_view source, std::string_view text, bool debug) = nullptr;
    // Whether a compiler makes it, by what its --version says.
    bool (*makes)(std::string_view version);
    // The compilers to look for where the file's own does not, for the same
    // target, the best first: each a program and the options it needs for that.
    std::vector<std::vector<std::string>> (*compilers)(const std::vector<std::string>& command);
    // A compile command (one of a compiler that makes it, its object and
    // dependency files left out) turned into one that writes a form of it to
    // its standard output.
    std::vector<std::string> (*command)(std::vector<std::string> command, size_t form);
};
const std::vector<const IrAdapter*>& ir_adapters();  // in the order of their BLIT_IR
const IrAdapter* ir_adapter(std::string_view lang);  // null: not an IR's

// A form of an IR to choose: the adapter, and which of its forms.
struct IrChoice {
    const IrAdapter* ir = nullptr;
    size_t form = 0;
    const std::string& name() const { return ir->forms[form]; }
};
std::vector<IrChoice> ir_choices(bool trees);  // every one of the IRs, or of the syntax trees, the adapters in order

// Which compilers there are is asked of the file's machine at once: a
// command for sh that prints the version of each that is there (the file's
// own first), its answer read, and the command that makes the IR with the
// first that can. Empty: none can. (own: those in builds of your own, looked
// for after the file's and before the rest.)
std::vector<std::string> ir_look_command(const IrAdapter& ir, const std::vector<std::string>& command, const OwnCompilers& own = {});
std::vector<std::string> ir_look_command(const std::vector<std::string>& command, const OwnCompilers& own = {});  // (for any of the IRs)
std::vector<std::string> ir_look_command(const std::vector<const IrAdapter*>& irs, const std::vector<std::string>& command, const OwnCompilers& own = {});  // (for these)
// The compiler that makes it, with the file's options (all of them, the
// file's own; another, those it takes), not asked for anything yet: what
// ir_make_command asks for the IR, and what makes the assembly beside it.
std::vector<std::string> ir_compiler(const IrAdapter& ir, const std::vector<std::string>& command, std::string_view looked, const OwnCompilers& own = {});
// The IR to show between a file and its assembly: the one its own compiler
// makes, in the form nearest the assembly; else one some compiler there makes.
IrChoice ir_between(const std::vector<std::string>& command, std::string_view looked, const OwnCompilers& own = {});
std::vector<std::string> ir_make_command(const IrChoice& what, const std::vector<std::string>& command, std::string_view looked, const std::vector<std::string>& extra, const OwnCompilers& own = {});

struct IrAdded {
    IrAdded(int order, IrAdapter ir);
};
// At the end of an adapter's file, in namespace blit: its place in the list,
// and its IrAdapter. (`name`_ir can be named from outside, so that a
// program linking the file from a library, a test, can ask for it.)
#define BLIT_IR(name, order, ...)    \
    extern const IrAdded name##_ir; \
    const IrAdded name##_ir{order, __VA_ARGS__};

}  // namespace blit
