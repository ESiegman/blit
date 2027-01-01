// A test's RUN lines read for the tools they run (runlines.hpp). The lines
// are written as LLVM's own tests write them.
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "runlines.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string join(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

constexpr std::string_view kTools[] = {"llc", "opt"};

// Each run: its lines, its words, and what it reads where that is not the file.
static std::string runs(std::string_view text) {
    std::string out;
    for (const ToolRun& r : tool_runs(text, kTools))
        out += (out.empty() ? "" : " | ") + std::to_string(r.line) + (r.last == r.line ? "" : "-" + std::to_string(r.last)) + ": " + join(r.words) + (r.before.empty() ? "" : " <" + r.before) + (r.itself ? "" : " (not the file)");
    return out;
}

int main() {
    check("one", runs("; RUN: llc -mtriple=msp430 < %s | FileCheck %s\n\ndefine void @f() {\n"), "1: llc -mtriple=msp430");
    check("two targets", runs("; RUN: llc -mtriple=riscv32 < %s | FileCheck %s --check-prefix=RV32\n; RUN: llc -mtriple=riscv64 -mattr=+v,+zba < %s | FileCheck %s --check-prefix=RV64\n"),
          "1: llc -mtriple=riscv32 | 2: llc -mtriple=riscv64 -mattr=+v,+zba");
    check("the file as a word, its output left out", runs("; RUN: llc %s -O0 -mcpu=znver4 -o - 2>&1 | FileCheck %s\n; RUN: llc -o %t.s %s\n; RUN: llc < %s > %t 2> /dev/null\n"), "1: llc -O0 -mcpu=znver4 | 2: llc | 3: llc");
    check("gone on with on the next lines", runs("; a test\n; RUN: llc -mtriple=x86_64-- \\\n; RUN:   -mattr=+avx2 \\\n; RUN:   < %s | FileCheck %s\n"), "2-4: llc -mtriple=x86_64-- -mattr=+avx2");
    check("options with their value after them, and two dashes", runs("# RUN: llc --mtriple riscv64 -mcpu sifive-u74 --mattr=+v %s\n"), "1: llc -mtriple=riscv64 -mcpu=sifive-u74 -mattr=+v");
    check("through opt first", runs("; RUN: opt -passes=slp-vectorizer -S < %s | llc -mtriple=aarch64 | FileCheck %s\n"), "1: opt -passes=slp-vectorizer -S | 1: llc -mtriple=aarch64 <opt (not the file)");
    check("another file", runs("; RUN: split-file %s %t && llc -mtriple=arm %t/a.ll -o -\n"), "1: llc -mtriple=arm (not the file)");
    check("not, a variable, a version, lit's name for it", runs("; RUN: not --crash llc -mtriple=bpf < %s\n; RUN: env A=1 B=2 llc-21 -O1 %s\n; RUN: %llc_dwarf -O2 %s\n; RUN: not llc -O3 < %s\n"),
          "1: llc -mtriple=bpf | 2: llc -O1 | 3: llc -O2 | 4: llc -O3");
    check("where lit asks first", runs("; RUN: %if x86-registered-target %{ llc -mtriple=x86_64 < %s | FileCheck %s %}\n"), "1: llc -mtriple=x86_64");
    check("words defined in the file, and again", runs("; DEFINE: %{triple} = riscv64\n; DEFINE: %{run} = llc -mtriple=%{triple} -mattr=%{more} < %s\n; DEFINE: %{more} = +m\n; RUN: %{run} | FileCheck %s\n; REDEFINE: %{more} = +v\n; RUN: %{run}\n"),
          "4: llc -mtriple=riscv64 -mattr=+m | 6: llc -mtriple=riscv64 -mattr=+v");
    check("defined as itself", runs("; DEFINE: %{a} = %{a} llc\n; RUN: %{a} %s\n; RUN: llc %s\n"), "3: llc");
    check("lit's own substitutions", runs("; RUN: llc -mtriple=%itanium_abi_triple -O1 -split-dwarf-file=%t.dwo %s\n"), "1: llc -O1");
    check("no file written, no library loaded", runs("; RUN: llc -load=./x.so --load-pass-plugin=x.so -O1 --o=/x/y -info-output-file=z -pass-remarks-output=r.yml @words %s\n"), "1: llc -O1");
    check("quotes", runs("; RUN: llc '-mattr=+a,+b' -mcpu=\"gfx900\" < %s\n"), "1: llc -mattr=+a,+b -mcpu=gfx900");
    check("windows' line ends", runs("; RUN: llc -O1 < %s\r\n; RUN: llc -O2 %s\r\n"), "1: llc -O1 | 2: llc -O2");
    check("another tool, and words about one", runs("; RUN: llc-wrapper %s\n; we RUN llc here\n; RUN: FileCheck llc\n; PRERUN: x\n"), "");
    check("nothing after END.", runs("; RUN: llc -O1 %s\n; END.\n; RUN: llc -O2 %s\n"), "1: llc -O1");
    check("a line that goes on past the end", runs("; RUN: llc -O1 %s \\"), "1: llc -O1");

    const std::string_view text = "; RUN: opt -mtriple=x86_64 -S %s\n; RUN: opt < %s | llc -O0\n; RUN: llc -O1 %s\n; RUN: llc -O3 \\\n; RUN:   %s\n";
    const std::vector<ToolRun> r = tool_runs(text, kTools);
    auto by = [&](u32 line) {
        const ToolRun* const x = tool_run_for(r, line);
        return x ? x->said() + ": " + join(x->words) : std::string("none");
    };
    check("the first llc that reads the file", by(0), "RUN line 3: llc -O1");
    check("the cursor's", by(5), "RUN line 4: llc -O3");
    check("the cursor's, of another tool", by(1), "RUN line 1: opt -mtriple=x86_64 -S");
    check("a line with both: the tool asked for first", by(2), "RUN line 2: llc -O0");
    check("none", tool_run_for({}, 1) ? "one" : "none", "none");

    auto with = [](std::vector<std::string> own, const std::vector<std::string>& more) {
        llvm_options_add(&own, more);
        return join(own);
    };
    check("one given already: the new one in its place", with({"-mtriple=riscv64", "-O2", "-mcpu=a"}, {"-O3", "--mcpu", "b"}), "-mtriple=riscv64 -O3 -mcpu=b");
    check("features add up", with({"-mattr=+m"}, {"-mattr=+v"}), "-mattr=+m -mattr=+v");
    check("one more", with({"-O2"}, {"-mcpu=x", "-verify-machineinstrs"}), "-O2 -mcpu=x -verify-machineinstrs");

    auto llc = [](std::string_view line) {
        const std::vector<ToolRun> got = tool_runs(line, kTools);
        return got.empty() ? std::string("none") : join(llc_options(got[0]));
    };
    check("what makes no assembly left out", llc("; RUN: llc -mtriple=arm -filetype=obj -stop-after=finalize-isel -debug-only=isel -print-after-all -relocation-model=pic %s"), "-mtriple=arm -relocation-model=pic");
    check("opt's: its target", llc("; RUN: opt -passes='loop-vectorize,dce' -mtriple=x86_64 -mcpu=znver4 -mattr=+avx2 -O3 -S %s"), "-mtriple=x86_64 -mcpu=znver4 -mattr=+avx2");

    if (failed) return 1;
    std::printf("runlines: all passed\n");
    return 0;
}
