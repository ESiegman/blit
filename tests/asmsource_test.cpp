// An assembly file read for llvm-mca (asmsource.hpp): its statements, its
// blocks, what it is for; and what llvm-mca is given for one (mca.hpp).
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "asmsource.hpp"
#include "mca.hpp"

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

// Written by hand for RISC-V: a loop with numbered labels, two instructions on a line.
constexpr std::string_view kRiscv = R"(# The dot product of two arrays of ints.
# a0, a1: the arrays; a2: how many
	.text
	.globl	dot
	.type	dot, @function
dot:				# int dot(const int*, const int*, long)
	li	a3, 0
	beqz	a2, 2f
1:	lw	t0, 0(a0)
	lw	t1, 0(a1)	# the other
	mul	t0, t0, t1
	addw	a3, a3, t0
	addi	a0, a0, 4; addi	a1, a1, 4
	addi	a2, a2, -1
	bnez	a2, 1b
2:	mv	a0, a3
	ret
	.size	dot, .-dot
)";

// And for x86: AT&T's syntax, a macro, a symbol, comments of each kind, data after it.
constexpr std::string_view kX86 = R"(/* The sum of an array,
   times two; mov nothing */
#include "sums.h"
	.equ	STEP, 4
	.macro	twice reg
	addl	\reg, \reg	# (a macro's own)
	.endm
	.globl	sum
sum:
	.cfi_startproc
	xorl	%eax, %eax
	testq	%rsi, %rsi ; jz .Ldone
.Lloop:	addl	(%rdi), %eax	// the next
	addq	$STEP, %rdi
	lock; incl (%rdx)
	decq	%rsi
	jnz	.Lloop
.Ldone:
	twice	%eax
	movb	$';', %cl	# a character
	ret
	.cfi_endproc
	.section .rodata
.Lname:	.asciz	"a; b # c"
)";

static std::string kinds(std::string_view text, std::string_view triple, bool nasm = false) {
    std::string out;
    for (const AsmStatement& s : asm_statements(text, triple, nasm)) out += std::to_string(s.line + 1) + "LIMAO"[s.kind] + " ";
    return out;
}

static std::string target(std::string_view text) {
    const AsmTarget t = asm_target(text);
    return t.triple + (t.cpu.empty() ? "" : " cpu=" + t.cpu) + (t.attrs.empty() ? "" : " " + t.attrs) + (t.intel ? " intel" : "") + (t.nasm ? " nasm" : "") + (t.name.empty() ? "" : " (" + t.name + ")");
}

static std::string block(std::string_view text, std::string_view triple, u32 line) {
    const auto [lo, hi] = asm_block(asm_statements(text, triple), line - 1);
    return std::to_string(lo + 1) + "-" + std::to_string(hi + 1);
}

static std::string piece(std::string_view text, std::string_view triple, u32 from, u32 to, bool nasm = false) {
    const AsmPiece p = asm_piece(asm_statements(text, triple, nasm), from - 1, to - 1);
    std::string out = std::to_string(p.count) + " in " + std::to_string(p.from + 1) + "-" + std::to_string(p.to + 1) + "\n" + p.input + "@";
    for (const u32 l : p.line) out += " " + std::to_string(l + 1);
    return out;
}

int main() {
    // What each statement is, and where.
    check("RISC-V's statements", kinds(kRiscv, "riscv64"), "3O 4O 5O 6L 7I 8I 9L 9I 10I 11I 12I 13I 13I 14I 15I 16L 16I 17I 18O ");
    check("x86's", kinds(kX86, "x86_64"), "4M 5M 6M 7M 8O 9L 10O 11I 12I 12I 13L 13I 14I 15I 15I 16I 17I 18L 19I 20I 21I 22O 23O 24L 24O ");

    // The block a line is in.
    check("a loop, from a numbered label to the next", block(kRiscv, "riscv64", 12), "9-15");
    check("the label's own line", block(kRiscv, "riscv64", 9), "9-15");
    check("before the first: that with instructions after it", block(kRiscv, "riscv64", 1), "6-8");
    check("the last", block(kRiscv, "riscv64", 17), "16-18");
    check("data: none after it", block(kX86, "x86_64", 24), "24-24");
    check("a file with no labels", block("# RUN: llvm-mca %s\n\naddl %eax, %ebx\naddl %ebx, %ecx\n# CHECK: x\n", "x86_64", 1), "1-4");

    // What an assembler is given of it.
    check("RISC-V's loop: one statement a line, its labels names", piece(kRiscv, "riscv64", 9, 15),
          "8 in 9-15\nlw\tt0, 0(a0)\nlw\tt1, 0(a1)\nmul\tt0, t0, t1\naddw\ta3, a3, t0\naddi\ta0, a0, 4\naddi\ta1, a1, 4\naddi\ta2, a2, -1\nbnez\ta2, .L1b\n@ 9 10 11 12 13 13 14 15");
    check("x86's: the symbol and the macro before it with it", piece(kX86, "x86_64", 13, 20),
          "8 in 13-20\n.equ\tSTEP, 4\n.macro\ttwice reg\naddl\t\\reg, \\reg\n.endm\naddl\t(%rdi), %eax\naddq\t$STEP, %rdi\nlock\nincl (%rdx)\ndecq\t%rsi\njnz\t.Lloop\ntwice\t%eax\nmovb\t$';', %cl\n@ 4 5 6 7 13 14 15 15 16 17 19 20");
    check("no instructions", piece(kX86, "x86_64", 22, 24), "0 in 1-1\n@");
    check("more lines than there are", piece("nop\n", "x86_64", 1, 90), "1 in 1-1\nnop\n@ 1");
    check("repeated, with its end", piece("\t.rept 4\n\tnop\n\t.endr\n\tret\n", "x86_64", 1, 3), "1 in 2-2\n.rept 4\nnop\n.endr\n@ 1 2 3");
    check("a symbol made with =", piece("N = 4\n\tcmp $N, %eax\n", "x86_64", 2, 2), "1 in 2-2\nN = 4\ncmp $N, %eax\n@ 1 2");
    check("an address of a numbered label; a number is none", piece("\tmov $1f, %eax\n\tmov $0x1f, %eax\n\tmov $0b1, %eax\n", "x86_64", 1, 3), "3 in 1-3\nmov $.L1f, %eax\nmov $0x1f, %eax\nmov $0b1, %eax\n@ 1 2 3");
    check("no .code32, which llvm-mca falls over", piece("\t.code32\n\tpushl %eax\n", "i386", 1, 2), "1 in 2-2\npushl %eax\n@ 2");

    // Each target's comments.
    check("Arm: # is a number, @ a comment", piece("# x\n\tadds r0, r0, #4 @ four\n\tldr r1, [r0, #N] // y\n", "thumbv7em-none-eabi", 1, 3), "2 in 2-3\nadds r0, r0, #4\nldr r1, [r0, #N]\n@ 2 3");
    check("AArch64 on Linux: ; ends a statement", piece("\tadd x0, x0, #1; ret\n", "aarch64-linux-gnu", 1, 1), "2 in 1-1\nadd x0, x0, #1\nret\n@ 1 1");
    check("on a Mac: a comment", piece("\tadd x0, x0, #1 ; ret soon\n", "arm64-apple-macosx", 1, 1), "1 in 1-1\nadd x0, x0, #1\n@ 1");
    check("NASM", piece("; adds\nsection .text\n\tglobal add2\nadd2:\n\tmov eax, dword [rdi] ; one\n\tadd eax, [rsi]\n\tret\nmsg db \"hi; \", 10\nlen equ $ - msg\n", "x86_64", 1, 9, true),
          "3 in 5-7\nmov eax, dword ptr [rdi]\nadd eax, [rsi]\nret\n@ 5 6 7");

    // What a file is for.
    check("by hand, RISC-V", target(kRiscv), "riscv64-unknown-linux-gnu +m,+a,+f,+d,+c,+v,+zba,+zbb,+zbs (RISC-V (RV64))");
    check("its extensions named", target("\t.attribute arch, \"rv32i2p1_m2p0_c2p0\"\n\tmul a0, a0, a1\n"), "riscv32-unknown-elf +m,+c (RISC-V (RV32))");
    check("by .option", target("\t.option arch, rv32imc\n\tmul a0, a0, a1\n"), "riscv32-unknown-elf +m,+c (RISC-V (RV32))");
    check("by hand, x86", target(kX86), "x86_64-unknown-linux-gnu (x86-64)");
    check("x86 of 32 bits", target("\tpushl %ebp\n\tmovl 8(%ebp), %eax\n"), "i386-unknown-linux-gnu (32-bit x86)");
    check("Intel's syntax, said", target("\t.intel_syntax noprefix\n\tmov rax, rdi\n"), "x86_64-unknown-linux-gnu (x86-64)");
    check("not said", target("\tmov rax, rdi\n\tadd eax, dword ptr [rsi]\n"), "x86_64-unknown-linux-gnu intel (x86-64)");
    check("NASM's", target("bits 64\nsection .text\nglobal f\nf:\tmov rax, rdi ; x\n\tret\n"), "x86_64-unknown-linux-gnu intel nasm (x86-64)");
    check("AArch64", target("f:\n\tldr w0, [x1, #4]\n\tfmla v0.4s, v1.4s, v2.4s\n\tret\n"), "aarch64-unknown-linux-gnu +all (AArch64)");
    check("a Mac's", target("\t.globl _f\n_f:\n\tadrp x0, msg@PAGE\n\tadd w1, w1, w2 ; a0, a1\n"), "arm64-apple-macosx +all (AArch64)");
    check("a microcontroller's Arm", target("\t.syntax unified\n\t.cpu cortex-m4\n\t.thumb\n\tpush {r4, lr}\n\tadds r0, r0, #1\n"), "thumbv7em-none-eabi cpu=cortex-m4 (Arm (Thumb))");
    check("Arm", target("\tldr r0, [r1]\n\tadd r0, r0, #1\n\tbx lr\n"), "armv7-unknown-linux-gnueabihf (Arm)");
    check("no telling", target("\tnop\n"), "");
    check("a GPU's is none of these", target("\tv_mov_b32_e32 v0, v1\n\ts_endpgm\n"), "");
    check("nor MIPS's or LoongArch's", target("\taddi.d $a0, $a0, 1\n\tld.d $t0, $a1, 0\n"), "");

    check("extensions", riscv_attrs("rv64gc_zba_zbb1p0"), "+m,+a,+f,+d,+zicsr,+zifencei,+c,+zba,+zbb");
    check("none", riscv_attrs("rv32i"), "");
    check("with versions, as .attribute has them", riscv_attrs("rv32i2p1_m2p0_zicsr2p0"), "+m,+zicsr");
    check("an x in the first word", riscv_attrs("rv32imc_xesppie"), "+m,+c,+xesppie");

    // What llvm-mca is given for a file: the target and the options of its
    // RUN line, else its compile command's, else what it is by itself.
    auto given = [](const McaSource& s) { return s.why.empty() ? join(s.flags) + " [" + s.by + "] " + std::to_string(s.piece.from + 1) + "-" + std::to_string(s.piece.to + 1) : "why: " + s.why; };
    const std::string run = "# RUN: llvm-mca -mtriple=riscv64 -mcpu=sifive-u74 -iterations=7 < %s | FileCheck %s\n# RUN: llvm-mc -triple=riscv32 -mattr=+m,+c %s\n";
    check("its RUN line", given(mca_source(run + std::string(kRiscv), {.from = 10, .to = 10})), "-mtriple=riscv64 -mcpu=sifive-u74 -iterations=7 [RUN line 1] 11-17");
    check("the one the cursor is on", given(mca_source(run + std::string(kRiscv), {.from = 1, .to = 1})), "-mtriple=riscv32 -mcpu=sifive-e76 -mattr=+m,+c [RUN line 2] 9-10");
    check("a RUN line with no target: what the file is", given(mca_source("# RUN: llvm-mca -mcpu=btver2 %s\n" + std::string(kX86), {.from = 14, .to = 14})), "-mtriple=x86_64-unknown-linux-gnu -mcpu=btver2 [RUN line 1] 14-18");
    check("its compile command", given(mca_source(kRiscv, {.from = 8, .to = 9, .chosen = true, .compile = {"riscv32-esp-elf-gcc", "-march=rv32imc_zicsr", "-c"}})), "-mtriple=riscv32-unknown-elf -mcpu=sifive-e76 -mattr=+m,+c,+zicsr [its compile command] 9-10");
    check("by itself: RISC-V", given(mca_source(kRiscv, {.from = 8, .to = 8})), "-mtriple=riscv64-unknown-linux-gnu -mcpu=sifive-u74 -mattr=+m,+a,+f,+d,+c,+v,+zba,+zbb,+zbs [read as RISC-V (RV64) for sifive-u74] 9-15");
#if defined(__x86_64__)
    check("x86, this machine's own", given(mca_source(kX86, {.from = 12, .to = 12})), "-mtriple=x86_64-unknown-linux-gnu -mcpu=native [read as x86-64 for this machine's CPU] 13-17");
#else
    check("x86, another machine's", given(mca_source(kX86, {.from = 12, .to = 12})), "-mtriple=x86_64-unknown-linux-gnu -mcpu=x86-64 [read as x86-64 for LLVM's plain model] 13-17");
#endif
    check("x86, in a file on another machine", given(mca_source(kX86, {.from = 12, .to = 12, .far = true})), "-mtriple=x86_64-unknown-linux-gnu -mcpu=x86-64 [read as x86-64 for LLVM's plain model] 13-17");
    check("the options set for the file, over each", given(mca_source(run + std::string(kRiscv), {.from = 10, .to = 10, .extra = {"-mcpu=sifive-x280", "-noalias=false"}})), "-mtriple=riscv64 -mcpu=sifive-x280 -iterations=7 -noalias=false [RUN line 1] 11-17");
    check("over what it is by itself, as GCC has them", given(mca_source(kRiscv, {.from = 8, .to = 8, .extra = {"-march=rv64gcv", "-mcpu=sifive-x280"}})), "-mtriple=riscv64-unknown-linux-gnu -mcpu=sifive-x280 -mattr=+m,+a,+f,+d,+zicsr,+zifencei,+c,+v [read as RISC-V (RV64) for sifive-x280] 9-15");
    check("one that does not tell", given(mca_source("\tnop\n", {})), "why: What CPU it is for is not told by its text: name it, as -mtriple=riscv64 -mcpu=sifive-u74, with \xE2\x80\x9C" "Change the compiler's options for the assembly\xE2\x80\xA6\xE2\x80\x9D");
    check("named", given(mca_source("\tnop\n", {.extra = {"-mtriple=powerpc64le-linux-gnu"}})), "-mtriple=powerpc64le-linux-gnu -mcpu=ppc64le [the options set for it] 1-1");
    check("no instructions", given(mca_source("# RUN: llvm-mca -mtriple=x86_64 %s\n\t.text\n", {})), "why: No instructions there: choose lines of the file that have some");
    check("Xtensa", given(mca_source("\tnop\n", {.compile = {"xtensa-esp32-elf-gcc", "-c"}})), "why: llvm-mca has no model of Xtensa (an ESP32's or ESP32-S3's core)");

    // The views blit asks for, but for those a RUN line asks for in its own way.
    check("the views", join(mca_views(std::vector<std::string>{"-mcpu=x"})), "-iterations=100 -bottleneck-analysis -timeline -timeline-max-iterations=3");
    check("the RUN line's own", join(mca_views(std::vector<std::string>{"-iterations=7", "-timeline"})), "-bottleneck-analysis -timeline-max-iterations=3");

    // What it says is wrong, on the file's own line.
    const McaSource s = mca_source(kRiscv, {.from = 8, .to = 8});
    check("an error's place", mca_error("'x' is not a recognized processor\n/c/mca/input.s:5:2: error: instruction requires the following: 'M'\n\tmul\n", s.piece.line), "line 13: instruction requires the following: 'M'");
    check("one with none", mca_error("note: x\nerror: unable to find instruction-level scheduling information for target triple 'a' and cpu 'b'.\n", s.piece.line),
          "unable to find instruction-level scheduling information for target triple 'a' and cpu 'b'. Name a CPU it has with -mcpu=, in the options set for the file.");
    check("its own way of saying it", mca_error("llvm-mca: unable to get target for 'z', see --version and --triple.\n", {}), "unable to get target for 'z', see --version and --triple.");
    check("nothing said", mca_error("", {}), "it failed");

    if (failed) return 1;
    std::printf("asmsource: all passed\n");
    return 0;
}
