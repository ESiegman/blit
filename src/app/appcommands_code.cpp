// The code's commands: the language servers', C and C++'s (clang, CMake,
// the compilers' assembly) and the architecture's.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app.hpp"
#include "appbinary.hpp"
#include "appexits.hpp"
#include "appsigsync.hpp"
#include "appspeed.hpp"
#include "appcommands.hpp"
#include "builds.hpp"
#include "lsp.hpp"
#include "apparch.hpp"
#include "appreqtrace.hpp"
#include "appasm.hpp"
#include "apppasses.hpp"
#include "appexpand.hpp"
#include "appconcept.hpp"
#include "appcontracts.hpp"
#include "appclang.hpp"
#include "appcmake.hpp"
#include "appbazel.hpp"
#include "appspack.hpp"
#include "appcompdefs.hpp"
#include "appcpp.hpp"
#include "appslowbuild.hpp"
#include "appincludecost.hpp"
#include "appcxxlayout.hpp"
#include "appdatalayout.hpp"
#include "appcxxmodules.hpp"
#include "appcxxtools.hpp"
#include "appdebug.hpp"
#include "appinstall.hpp"
#include "appirgraph.hpp"
#include "applsp.hpp"
#include "appmca.hpp"
#include "appmisra.hpp"
#include "apprulecheck.hpp"
#include "apprefactor.hpp"
#include "apprefactorsteps.hpp"
#include "apptodos.hpp"
#include "fsio.hpp"
#include "ir.hpp"
#include "remote.hpp"

namespace blit {

BLIT_COMMANDS(Code, 700) {
    cmds.sent("Show completions", {key(SDLK_SPACE, kC)});
    cmds.sent("Show the function's parameters", {key(SDLK_SPACE, kC | kS)});
    cmds.sent("Show what this is", also({key(SDLK_I, kP)}, {key(SDLK_I, kP | kS)}));
    cmds.sent("Go to the definition", {key(SDLK_F12)});
    cmds.sent("Find references", {key(SDLK_F12, kS)});
    cmds.own("Go to the implementation", {key(SDLK_F12, kP)}, [this] { lsp().lsp_places(Lsp::kImplementation); });
    cmds.own("Go to the type definition", {key(SDLK_F12, kP | kS)}, [this] { lsp().lsp_places(Lsp::kTypeDefinition); });
    cmds.own("Peek the definition", {key(SDLK_F12, kA | kS)}, [this] { lsp().peek_open(); });
    cmds.own("Go to the declaration", {}, [this] { lsp().lsp_places(Lsp::kDeclaration); });
    cmds.own("Switch between header and source", {key(SDLK_F12, kA)}, [this] { lsp().lsp_switch_header(); });
    cmds.own("Show the file's outline", {key(SDLK_O, kP | kA)}, [this] { lsp().lsp_outline(); });
    cmds.own("Filter the outline by kind and visibility\xE2\x80\xA6", {}, [this] { lsp().outline_filter_choose(); });
    cmds.own("Go to a symbol in the project", {key(SDLK_P, kP | kA)}, [this] { lsp().lsp_find_symbols(); });
    cmds.sent("Rename the symbol\xE2\x80\xA6", {key(SDLK_F2)});
    cmds.sent("Format the file, or the selected lines", {key(SDLK_F, kA | kS)});
    cmds.sent("Fixes and refactorings here (code actions)", {key(SDLK_RETURN, kA)});  // (Cmd+. stops the build)
    cmds.own("Show the calls to this function", {}, [this] { lsp().hier_show(Lsp::kCallsIn); });
    cmds.own("Show the calls from this function", {}, [this] { lsp().hier_show(Lsp::kCallsOut); });
    cmds.own("Show the supertypes of this type", {}, [this] { lsp().hier_show(Lsp::kSupertypes); });
    cmds.own("Show the subtypes of this type", {}, [this] { lsp().hier_show(Lsp::kSubtypes); });
    cmds.own("Show the type hierarchy", {}, [this] { lsp().hier_show(LspFeature::kTypesBothWays); });
    cmds.own("Go to the next read of this name", {}, [this] { lsp().use_go(false, 1); });
    cmds.own("Go to the previous read of this name", {}, [this] { lsp().use_go(false, -1); });
    cmds.own("Go to the next write of this name", {}, [this] { lsp().use_go(true, 1); });
    cmds.own("Go to the previous write of this name", {}, [this] { lsp().use_go(true, -1); });
    cmds.own("Light the function's exits (on or off)", {}, [this] { exits().toggle(); }).state = [this] { return exits().on() ? 1 : 0; };
    cmds.own("Match the other side's signature to this one\xE2\x80\xA6", {}, [this] { signatures().carry(); });
    cmds.own("Match this signature to the other side's\xE2\x80\xA6", {}, [this] { signatures().take(); });
    cmds.own("Create the missing declaration or definition\xE2\x80\xA6", {}, [this] { signatures().create(); });
    cmds.own("List the signatures that do not match\xE2\x80\xA6", {}, [this] { signatures().list(); });
    cmds.own("Generate getters and setters\xE2\x80\xA6", {}, [this] { signatures().accessors(); });
    cmds.own("Install a missing program\xE2\x80\xA6", {}, [this] { installs().list(); });
    cmds.own("Organize imports", {}, [this] { lsp().lsp_source_action("source.organizeImports"); });
    cmds.own("Fix all in file", {}, [this] { lsp().lsp_source_action("source.fixAll"); });
    cmds.own("Restart the language server", {}, [this] { lsp().lsp_restart(); });
    cmds.own("Restart this file's language server", {}, [this] { lsp().lsp_restart_one(); });
    cmds.own("Stop or start a language server\xE2\x80\xA6", {}, [this] { lsp().lsp_stop_choose(); });
    cmds.own("Show the language server's log", {}, [this] { lsp().lsp_log(); });
    cmds.own("Show the hover in the Docs tab", {}, [this] {
        if (!lsp().hover_to_docs()) notify("No hover open at the cursor", 1);
    });
    cmds.own("Run a language server command\xE2\x80\xA6", {}, [this] { lsp().lsp_run_command(); });
    cmds.own("Add the missing #include", {}, [this] { lsp().lsp_actions_only(2); });
    cmds.own("Refactor\xE2\x80\xA6", {}, [this] { lsp().lsp_actions_only(1); });
    cmds.own("Rename the symbol, showing each edit\xE2\x80\xA6", {}, [this] { lsp().lsp_rename_preview(); });
    cmds.own("Code actions, showing each edit first\xE2\x80\xA6", {}, [this] { lsp().lsp_actions_preview(); });
    cmds.own("Preview: make the changes ticked", {}, [this] { refactors().make(); });
    cmds.own("Preview: tick the change, or untick it", {}, [this] { refactors().toggle(); });
    cmds.own("Preview: tick every change, or none", {}, [this] { refactors().toggle_all(); });
    cmds.own("Show the TODOs", {}, [this] { todos().show(); });
}

BLIT_COMMANDS(Cpp, 710) {
    cmds.own("Show the C++ module graph", {}, [this] { cxx_modules().show(); });
    cmds.own("Go to the imported module", {}, [this] { cxx_modules().go(); });
    cmds.own("Go between a compiler definition and its generated code", {}, [this] { compiler_defs().go(); });
    cmds.own("Show what the compiler definition expands to", {}, [this] { compiler_defs().expand(); });
    cmds.own("Go to a compiler definition\xE2\x80\xA6", {}, [this] { compiler_defs().find(); });
    cmds.own("Choose the CMake configuration\xE2\x80\xA6", {}, [this] { cmake().choose(); });
    cmds.own("Choose the Spack environment\xE2\x80\xA6", {}, [this] { spack().choose(); });
    cmds.own("Write compile_commands.json from Bazel", {}, [this] { bazel().write(); });
    cmds.own("Show the assembly beside the file", {}, [this] { assembly().asm_open(); });
    cmds.own("Compile this file", {}, [this] { clang_tools().compile_this_file(); });
    cmds.own("Show CMake's cache", {}, [this] { cxx_tools().cmake_cache_show(); });
    cmds.own("Debug the CMake configure", {}, [this] { debug().cmake_configure(); });
    cmds.own("Show the CMake variable's value", {}, [this] { cxx_tools().cmake_variable_show(); });
    cmds.own("Work out the generator expression", {}, [this] { cxx_tools().genex_eval_here(); });
    cmds.own("Show the CMake targets and their sources", {}, [this] { cxx_tools().cmake_targets_show(); });
    cmds.own("Add this file to a CMake target\xE2\x80\xA6", {}, [this] { cxx_tools().cmake_add_to_target(); });
    cmds.own("Install the Conan dependencies", {}, [this] { cxx_tools().conan_install(); });
    cmds.own("Inspect a binary\xE2\x80\xA6", {}, [this] { binary().inspect(); });
    cmds.own("Show a tab of the binary inspector\xE2\x80\xA6", {}, [this] { binary().choose_tab(); });
    cmds.own("Work out checksums\xE2\x80\xA6", {}, [this] { binary().checksums(); });
    cmds.own("Look inside the file\xE2\x80\xA6", {}, [this] { binary().contents(); });
    cmds.own("Browse the files inside an image\xE2\x80\xA6", {}, [this] { binary().browse(); });
    cmds.own("List the parts (SBOM)\xE2\x80\xA6", {}, [this] { binary().parts(); });
    cmds.renamed("Inspect an ELF file", "Inspect a binary\xE2\x80\xA6");
    cmds.own("Compare two builds' sizes\xE2\x80\xA6", {}, [this] { builds().build_when_ready([this] { binary().compare_builds(); }); });
    cmds.own("Check the ABI against an earlier commit\xE2\x80\xA6", {}, [this] { builds().build_when_ready([this] { binary().abi_ask(true); }); });
    cmds.own("Check the ABI against another build\xE2\x80\xA6", {}, [this] { builds().build_when_ready([this] { binary().abi_ask(false); }); });
    cmds.own("Find the library that defines the undefined symbol", {}, [this] { cxx_tools().link_symbol_find(); });
    cmds.own("Compare compilers' assembly\xE2\x80\xA6", {}, [this] { assembly().compilers_compare(); });
    cmds.own("Add a compiler to the comparison\xE2\x80\xA6", {}, [this] { assembly().compilers_add(); });
    cmds.own("Remove the compiler from the comparison", {}, [this] { assembly().compilers_remove(); });
    cmds.own("Show this file's compile command", {}, [this] { clang_tools().compile_command_show(); });
    cmds.own("Choose the header's context\xE2\x80\xA6", {}, [this] { clang_tools().header_context_pick(); });
    cmds.own("Choose the preprocessor defines\xE2\x80\xA6", {}, [this] { clang_tools().define_set_pick(); });
    cmds.own("Expand the macro here", {}, [this] { clang_tools().macro_expand_here(); });
    cmds.own("Plan the struct's data layout", {}, [this] { data_layouts().show(); });
    cmds.own("Convert the struct to another layout\xE2\x80\xA6", {}, [this] { data_layouts().convert(); });
    cmds.own("Show the struct's layout", {}, [this] { clang_tools().struct_layout_show(); });
    // (A header is compiled through a source that includes it: its context.)
    const auto cxx_layout = [this](CxxLayout what) {
        cxx_layouts().show(what, [this](const std::string& path, auto then) {
            ClangFeature::CppCommand c;
            std::string why;
            if (!is_remote(path) && clang_tools().cpp_command(path, &c, &why, false) && c.header) {
                FileCompile f = assembly().compile_of(path, c.words, c.dir);
                f.source = c.source;
                return then(std::move(f));
            }
            assembly().compile_command(path, [this, path, then](FileCompile f) {
                // (A header no source is known to include: compiled by itself.)
                std::string host, there;
                if (!f.found) f = assembly().compile_of(path, {"c++", "-std=c++20", "-x", "c++"}, parent_of(split_remote(path, &host, &there) ? there : path));
                then(std::move(f));
            });
        });
    };
    cmds.own("Show the coroutine's frame", {}, [cxx_layout] { cxx_layout(CxxLayout::kFrames); });
    cmds.own("Show the class's virtual tables", {}, [cxx_layout] { cxx_layout(CxxLayout::kTables); });
    cmds.own("Show what exceptions add to each function", {}, [cxx_layout] { cxx_layout(CxxLayout::kExceptions); });
    cmds.own("Show who includes this file", {}, [this] { clang_tools().includers_show(); });
    cmds.own("Show what the new #includes cost", {}, [this] { include_costs().show(); });
    cmds.own("Show the file's include tree", {}, [this] { clang_tools().include_tree_show(); });
    cmds.own("Show the overload's candidates", {}, [this] { clang_tools().overload_table_show(); });
    cmds.own("Apply the compiler's fix", {}, [this] { clang_tools().build_fix_apply(); });
    cmds.own("Show the problem's line in the build output", {}, [this] { clang_tools().build_output_show(); });
    cmds.own("Remove the unused #includes", {}, [this] { clang_tools().include_unused_remove(); });
    cmds.own("Show the file preprocessed beside it", {}, [this] { assembly().asm_open(true); });
    cmds.own("Show the compiler's IR beside the file\xE2\x80\xA6", {}, [this] { assembly().ir_open(); });
    cmds.own("Show the source, its IR and its assembly side by side", {}, [this] { assembly().panes_open(); });
    cmds.own("Show the compiler's syntax tree beside the file\xE2\x80\xA6", {}, [this] { assembly().ir_open(true); });
    cmds.own("Show the C++ written out plainly beside the file", {}, [this] {
        expander().open([this](const std::string& path, auto then) { assembly().compile_command(path, std::move(then)); });
    });
    cmds.own("Write the C++ out as another compiler reads it", {}, [this] { expander().other(); });
    cmds.own("Show why a concept or requires failed", {}, [this] {
        concept_failures().open([this](const std::string& path, auto then) { assembly().compile_command(path, std::move(then)); });
    });
    cmds.own("Step through the compiler's passes\xE2\x80\xA6", {}, [this] {
        passes().open([this](const std::string& path, auto then) { assembly().compile_command(path, std::move(then)); });
    });
    cmds.own("Go to the next pass that changed something", {}, [this] { passes().step(1); });
    cmds.own("Go to the previous pass that changed something", {}, [this] { passes().step(-1); });
    cmds.own("Compare the IR with another pass's\xE2\x80\xA6", {}, [this] { passes().against(); });
    cmds.own("Find the pass that added or removed a line\xE2\x80\xA6", {}, [this] { passes().find(); });
    cmds.own("Choose the function whose passes are shown\xE2\x80\xA6", {}, [this] { passes().function(); });
    cmds.own("Show the lines a pass removed (on or off)", {}, [this] { passes().removed(); });
    cmds.own("Show the IR's debug information (on or off)", {}, [this] { assembly().ir_debug_info(); });
    auto ir_graph = [this](IrGraphKind kind) {  // (where the cursor is, first: the IR's tab may come to the front)
        IrGraphFeature::From from = ir_graphs().here();
        ir_graphs().open(kind, assembly().ir_tab(), std::move(from));
    };
    cmds.own("Show the function's control-flow graph", {}, [ir_graph] { ir_graph(IrGraphKind::kFlow); });
    cmds.own("Show the function's dominator tree", {}, [ir_graph] { ir_graph(IrGraphKind::kDominators); });
    cmds.own("Show the file's call graph", {}, [ir_graph] { ir_graph(IrGraphKind::kCalls); });
    cmds.own("Change the compiler's options for the assembly\xE2\x80\xA6", {}, [this] { assembly().asm_options(passes().file_in_front()); });
    cmds.own("Show the assembly's names mangled or demangled", {}, [this] { assembly().asm_mangled(); });
    cmds.own("Analyze the throughput of the selected instructions (llvm-mca)", {}, [this] {
        u64 lo = 0, hi = 0;  // (Vim's Visual mode's, which the editor's own selection is not)
        const bool visual = vim_selection(&lo, &hi);
        mca().analyze([this](const std::string& path, auto then) { assembly().compile_command(path, std::move(then)); }, visual ? std::optional(std::pair(lo, hi)) : std::nullopt);
    });
    cmds.own("Run the static analyzer on the file", {}, [this] { assembly().analyze(false); });
    cmds.own("Run the static analyzer on the project", {}, [this] { assembly().analyze(true); });
    cmds.own("Read the optimisation remarks\xE2\x80\xA6", {}, [this] { cpp_depth().remarks_pick(); });
    cmds.own("Explain the file's loops (on or off)", {}, [this] { speed().loops(); }).state = [this] { return speed().loops_on() ? 1 : 0; };
    cmds.own("Mark the fields threads share a cache line on (on or off)", {}, [this] { speed().sharing(); }).state = [this] { return speed().sharing_on() ? 1 : 0; };
    cmds.own("Check the code against MISRA C (cppcheck)", {}, [this] { misra().check(true); });
    cmds.own("Check this file against MISRA C (cppcheck)", {}, [this] { misra().check(false); });
    cmds.own("Check the code against its rules (semgrep, ast-grep)", {}, [this] { rule_checks().check_rules(true); });
    cmds.own("Check this file against the project's rules (semgrep, ast-grep)", {}, [this] { rule_checks().check_rules(false); });
    cmds.own("Check the code against CERT C and C++", {}, [this] { rule_checks().check_cert(true); });
    cmds.own("Check this file against CERT C and C++", {}, [this] { rule_checks().check_cert(false); });
    cmds.own("Show the contracts and thread rules", {}, [this] { contracts().show(false); });
    cmds.own("Show this file's contracts and thread rules", {}, [this] { contracts().show(true); });
    cmds.own("Waive the rule's finding\xE2\x80\xA6", {}, [this] { rule_checks().waive(); });
    cmds.own("Read the build's times\xE2\x80\xA6", {}, [this] { cpp_depth().build_times_pick(); });
    cmds.own("Find what makes the build slow", {}, [this] { slow_builds().show(); });
    cmds.own("Capture with Tracy\xE2\x80\xA6", {}, [this] { cpp_depth().tracy_capture_ask(); });
    cmds.own("Open a crash\xE2\x80\xA6", {}, [this] { cpp_depth().crash_pick(); });
    cmds.own("Show vcpkg's state", {}, [this] { cpp_depth().vcpkg_state_open(build_root()); });
    cmds.own("Chain-load a preset's toolchain through vcpkg\xE2\x80\xA6", {}, [this] { cpp_depth().vcpkg_chain_pick(); });
}

BLIT_COMMANDS(Architecture, 720) {
    cmds.own("Show the files that change together", {}, [this] { arch().coupling_show(); });
    cmds.own("Show the dependency structure matrix", {}, [this] { arch().dsm_show(); });
    cmds.own("Check the architecture against its sketch", {}, [this] { arch().reflexion_show(); });
    cmds.own("Show the architecture's rules", {}, [this] { arch().rules_show(); });
    cmds.own("Save the architecture's baseline", {}, [this] { arch().baseline_save(); });
    cmds.own("Show what to cut to break the cycles", {}, [this] { arch().cuts_show(); });
    cmds.own("Show what each module shows to the others", {}, [this] { arch().shown_show(); });
    cmds.own("Show the refactors", {}, [this] { refactor_steps().show(); });
    cmds.own("Plan a refactor\xE2\x80\xA6", {}, [this] { refactor_steps().start(); });
    cmds.own("Show the hotspot map", {}, [this] { arch().hotspots_show(); });
    cmds.own("Check the docs' code references", {}, [this] { arch().docs_check(); });
    cmds.own("Go to the decision record named here", {}, [this] { arch().adr_go(); });
    cmds.own("Show the code that cites this decision", {}, [this] { arch().adr_cited(); });
    cmds.own("Show the requirements and their tests", {}, [this] { requirements().show(); });
    cmds.own("Go to the requirement named here", {}, [this] { requirements().go(); });
    cmds.own("Show the code that cites this requirement", {}, [this] { requirements().cited(); });
}

}  // namespace blit
