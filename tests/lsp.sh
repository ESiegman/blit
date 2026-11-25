#!/bin/sh
# Language servers through the editor, against the predictable test server
# (tests/fake_lsp.cpp): several at once, every tab's file open on one, the
# Problems tab across files, references, the other places a name leads to
# (implementations, type definitions, declarations, the header or source,
# the file's outline, the project's symbols, its other uses in the file),
# rename, formatting, code actions, inlay hints and the servers' colours,
# by their keys and Vim's.
#
#   tests/lsp.sh path/to/blit            run the cases
#   tests/lsp.sh path/to/blit --print    show what each case gives
set -u
blit=${1:?usage: tests/lsp.sh path/to/blit [--print]}
print=${2:-}
fake="$(cd "$(dirname "$blit")" && pwd)/blit_fakelsp"
[ -x "$fake" ] || { echo "lsp.sh: no $fake"; exit 1; }
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
dir=$(cd "$dir" && pwd -P)
P="$dir/proj"
servers="blit.opt.lsp.servers.fakec = { command = { \"$fake\", \"--name\", \"c\" }, languages = { \"cpp\" }, roots = { \".root\" } }
blit.opt.lsp.servers.fakepy = { command = { \"$fake\", \"--utf8\", \"--name\", \"py\" }, languages = { \"python\" }, roots = { \".root\" } }
blit.opt.git.enabled = false
blit.opt.editor.restore = false"
printf '%s\nblit.opt.editor.modal = false\n' "$servers" >"$dir/init.lua"
printf '%s\nblit.opt.editor.modal = true\n' "$servers" >"$dir/vim.lua"
printf '%s\nblit.opt.editor.modal = false\nblit.opt.lsp.format_on_save = true\n' "$servers" >"$dir/save.lua"
printf '%s\nblit.opt.editor.modal = false\nblit.opt.lsp.inlay_hints = true\n' "$servers" >"$dir/hints.lua"
printf '%s\nblit.opt.editor.modal = false\nblit.opt.lsp.semantic_colors = false\n' "$servers" >"$dir/plain.lua"
printf '%s\nblit.opt.editor.modal = false\nblit.opt.syntax.styles["lsp.parameter"] = "#ff0000 italic"\n' "$servers" >"$dir/themed.lua"
printf 'blit.opt.lsp.servers.clangd = { command = { "%s", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/clangd.lua"
printf '%s\nblit.opt.editor.modal = false\nblit.opt.lsp.highlight_uses = false\n' "$servers" >"$dir/nouses.lua"
printf '%s\nblit.opt.editor.modal = false\nblit.opt.lsp.reference_counts = false\n' "$servers" >"$dir/nolens.lua"
printf 'blit.opt.lsp.servers.fakec = { command = { "%s", "--workspace", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/pull.lua"
printf 'blit.opt.lsp.servers.fakec = { command = { "%s", "--late", "300", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/late.lua"
printf 'blit.opt.lsp.servers.fakec = { command = { "%s", "--hints-once", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\nblit.opt.lsp.inlay_hints = true\n' "$fake" >"$dir/hintsonce.lua"
printf 'blit.opt.lsp.servers.fakec = { command = { "%s", "--close-input", "200", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/closing.lua"
# clangd (the test server under its name) indexing the project: for long,
# or done at once.
for ms in 5000 0; do
    printf 'blit.opt.lsp.servers.clangd = { command = { "%s", "--index", "%s", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" "$ms" >"$dir/index$ms.lua"
done
# and with its index turned off.
printf 'blit.opt.lsp.servers.clangd = { command = { "%s", "--background-index=false", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/indexoff.lua"
# Finding definitions as clangd does: with its index off (in the open
# files only), and while it is built (in files that are not open too).
printf 'blit.opt.lsp.servers.clangd = { command = { "%s", "--background-index=false", "--defs", "open", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/defsoff.lua"
printf 'blit.opt.lsp.servers.clangd = { command = { "%s", "--index", "5000", "--defs", "all", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/defsindex.lua"
printf 'blit.opt.lsp.servers.fakec = { command = { "%s", "--comments", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n' "$fake" >"$dir/comments.lua"
export BLIT_RECENT_FILE="$dir/recent"
init=
fresh() {
    rm -rf "$P"
    mkdir -p "$P"
    : >"$P/.root"
    printf 'int shared = 1; // ERROR\ncall(1,   2, 3);   \nWARN shared  \n' >"$P/a.cpp"
    printf 'shared = 2  # HINT\n' >"$P/b.py"
    printf 'int c; // WARN\n' >"$P/c.cpp"
    printf 'shared in d, not open\n' >"$P/d.cpp"
    printf 'int x;\ncall(1, 2, 3);\nauto width = p_size;\nWidget w; MAX_SIZE\n' >"$P/h.cpp"
    printf 'int one = 1;\nint two = one;\nint three = one + two;\n' >"$P/e.cpp"
    mkdir -p "$P/src" "$P/include"
    printf 'struct Widget {\n    int size;\n    void draw() {\n    }\n};\nint total(int n) {\n    return n;\n}\n' >"$P/src/app.cpp"
    printf 'struct Widget;\n' >"$P/include/app.hpp"
    printf 'int util() {\n    return 1;\n}\n' >"$P/src/util.cpp"
    printf '// beside\n' >"$P/src/util.hpp"
    printf '// included\n' >"$P/include/util.hpp"
    printf '/* \303\251\303\251 */ int wide(int n) {\n}\n' >"$P/w.cpp"
    awk 'BEGIN { for (i = 1; i < 300; i++) print (i == 150 ? "int zeta = 1;" : "int l" i " = " i ";"); print "int last = zeta;" }' >"$P/long.cpp"
    printf '#if 0\nint off = 1;\n#elif 0\nint neither;\n#endif\n#ifdef __HIP_DEVICE_COMPILE__\nint device;\n#if 0\nint inner;\n#endif\n#else\nint host;\n#endif\n#ifndef __CUDA_ARCH__\nint host_too;\n#else\nint device_too;\n#endif\n#if defined(FOO) || \\\n    defined(__HIP_DEVICE_COMPILE__)\nint either;\n#endif\n' >"$P/k.hip"
    printf '#if defined(__HIP_PLATFORM_NVIDIA__)\nint nv_side;\n#elif defined(__HIP_DEVICE_COMPILE__)\nint device_side;\n#else\nint host_side;\n#endif\n#if 0\n#elif defined(__CUDA_ARCH__)\nint arch_side;\n#endif\n#ifdef NOPE\n#ifdef __CUDA_ARCH__\nint deep;\n#else\nint deeper;\n#endif\n#elif defined(__CUDA_ARCH__)\nint arch_too;\n#endif\n' >"$P/n.hip"
    printf 'struct Shape {\n};\nstruct Circle : public Shape {\n};\nstruct Square : Shape {\n};\nint leaf(int n) {\n    return n;\n}\nint middle(int n) {\n    return leaf(n) + leaf(1);\n}\nint top() {\n    return middle(2);\n}\n' >"$P/calls.cpp"
    printf 'struct Ring {\n    void push(int v);\n    int pop();\n};\nvoid Ring::push(int v) {\n}\nint Ring::pop() {\n    return 0;\n}\nint drain(Ring& r) {\n    return r.pop();\n}\n' >"$P/ring.cpp"
    printf 'plain words\n' >"$P/notes.txt"
    printf 'void DECL();\nint main() { NOVIABLE(1); }\n' >"$P/r.cpp"
    printf 'int format_record(int n);\n' >"$P/fmt.hpp"
    printf 'int format_record(int n) {\n    return n;\n}\n' >"$P/fmt.cpp"
    mkdir -p "$P/lib"
    printf 'int n = format_record(2);\n' >"$P/lib/sink.cpp"
    printf 'twice:\n\t@echo "a.cpp:1:17: error: the same one, found by the build"\n\t@echo "a.cpp:2:1: error: one only the build found"\n\t@exit 2\n' >"$P/Makefile"
}

failed=0
check() {
    if [ -n "$print" ]; then
        printf '%s\n    %s\n' "$1" "$got"
    elif [ "$got" != "$2" ]; then
        printf 'FAIL: %s\n    expected %s\n    got      %s\n' "$1" "$2" "$got"
        failed=1
    fi
}
# run SCRIPT [FILE]: the last line the script prints; lines that say what
# was done (blit: ...) are kept apart, the last of them in $said. with
# SETTINGS SCRIPT [FILE]: the same with other settings.
# (Each run waits for the folder's task look blit makes as it starts, as a
# person would see it done: the Run button names the Makefile's first task.)
run() {
    fresh
    out=$(BLIT_INIT="${init:-$dir/init.lua}" "$blit" --offscreen 1400x800 --shot "$dir/shot.bmp" --script "workdir:$P;buildsettle;frame;lspsettle;$1" "${2:-$P/a.cpp}" 2>&1 >/dev/null)
    got=$(printf '%s\n' "$out" | grep -v '^blit: ' | tail -1)
    said=$(printf '%s\n' "$out" | grep '^blit: ' | tail -1)
}
with() {
    init="$dir/$1.lua"
    shift
    run "$@"
    init=
}

# Several servers at once: each language's, each tab's file open on it.
run "lspdump"
check "a server for the file in front" 'fakec proj 1 | a.cpp+ | front followed 3'
run "open:$P/b.py;open:$P/c.cpp;lspsettle;lspdump"
check "C++ and Python together: two servers, every tab's file open" 'fakec proj 2; fakepy proj 1 | a.cpp+ b.py+ c.cpp+ | front followed 2'
run "lspidle:150;open:$P/b.py;open:$P/c.cpp;lspsettle;open:$P/b.py;key:cmd+W;lspdump;wait:400;lspdump"
check "the last Python tab closed: its server stops a while after" 'fakec proj 2 | a.cpp+ c.cpp+ | front followed 2'
run "open:$P/b.py;open:$P/c.cpp;lspsettle;open:$P/a.cpp;key:cmd+W;wait:100;lspdump"
check "a tab closed: its file is closed on its server, which stays for the others" 'fakec proj 1; fakepy proj 1 | b.py+ c.cpp+ | front followed 2'

# The status bar: the server of the tab in front, and its problems.
run "frame;statusdump"
check "the status bar names the tab's server, and counts its problems" 'a.cpp | × 1 ▲ 1 Ln 1, Col 1 Tabs LF C++ · fakec'
run "open:$P/notes.txt;lspsettle;frame;statusdump"
check "a tab on no server: none named" 'notes.txt | Ln 1, Col 1 Tabs LF Plain text'
run "open:$P/notes.txt;lspsettle;open:$P/a.cpp;frame;statusdump"
check "and back: its server and its problems at once" 'a.cpp | × 1 ▲ 1 Ln 1, Col 1 Tabs LF C++ · fakec'
run "buildrun:make twice;buildwait;lspsettle;frame;statusdump"
check "a problem both the build and the server found: counted once" 'a.cpp | × 2 ▲ 1 Ln 1, Col 1 Tabs LF C++ · fakec'
with index5000 "frame;statusdump"
check "clangd indexing: how far it has got, beside its name" 'a.cpp | × 1 ▲ 1 Ln 1, Col 1 Tabs LF C++ · clangd (indexing 1/2)'
with index0 "wait:300;frame;statusdump"
check "and nothing once it has finished" 'a.cpp | × 1 ▲ 1 Ln 1, Col 1 Tabs LF C++ · clangd'

# Problems for the whole project, by file; F8 walks them across files.
run "open:$P/b.py;open:$P/c.cpp;lspsettle;problemsdump"
check "the Problems tab: every open file's problems, by file" 'button: ▶ make | file 7 | file a.cpp | >H 1 text:46aa6896d35a2ff7 | E 1 found ERROR | W 3 found WARN | file b.py | H 1 text:3c0b00648b72acf9 | H 1 found HINT | file c.cpp | H 1 text:23d998acb00f2736 | W 1 found WARN'
run "open:$P/b.py;open:$P/c.cpp;lspsettle;open:$P/a.cpp;key:F8;key:F8;problemsdump"
check "F8 goes to the next problem in the file" 'button: ▶ make | file 7 | file a.cpp | H 1 text:46aa6896d35a2ff7 | E 1 found ERROR | >W 3 found WARN | file b.py | H 1 text:3c0b00648b72acf9 | H 1 found HINT | file c.cpp | H 1 text:23d998acb00f2736 | W 1 found WARN'
run "open:$P/b.py;open:$P/c.cpp;lspsettle;open:$P/a.cpp;key:F8;key:F8;key:F8;dump"
check "and on into the next file's" '>[a.cpp b.py* c.cpp]'
run "open:$P/b.py;open:$P/c.cpp;lspsettle;open:$P/a.cpp;key:shift+F8;dump"
check "Shift+F8 goes back, round the start into the last file" '>[a.cpp b.py c.cpp*]'
with pull "problemsdump"
check "a server that reports the whole project's problems: files that are not open too" 'button: ▶ make | file 5 | file a.cpp | >H 1 text:46aa6896d35a2ff7 | E 1 found ERROR | W 3 found WARN | file c.cpp (not open) | H 1 text:23d998acb00f2736 | W 1 found WARN'
with pull "key:F8;key:F8;key:F8;key:F8;dump"
check "F8 opens a file that is not open, at its problem" '>[a.cpp c.cpp*]'
# What a server relates to a problem (clangd's relatedInformation: the
# candidate a call did not match): under it, as a build problem's notes.
run "key:cmd+shift+m;key:Down;problemsdump" "$P/r.cpp"
check "a problem with related places: a triangle, shut" 'button: ▶ make | file 2 | file r.cpp | H 1 text:4406ec36b4e58055 | >▸E 2 No matching function for call to '"'"'g'"'"''
run "key:cmd+shift+m;key:Down;key:Right;key:Down;problemsdump" "$P/r.cpp"
check "opened: its related place, further in" 'button: ▶ make | file 2 | file r.cpp | H 1 text:4406ec36b4e58055 | ▾E 2 No matching function for call to '"'"'g'"'"' | >  1:6 Candidate function not viable: requires 0 arguments, but 1 was provided'
run "key:cmd+shift+m;key:Down;key:Right;key:Down;key:Return;frame;statusdump" "$P/r.cpp"
check "Enter on it: there" 'r.cpp | × 1 ▲ 0 Ln 1, Col 6 Tabs LF C++ · fakec'
run "key:Down;key:Home;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:cmd+I;wait:300;frame;hoverdump:text" "$P/r.cpp"
got=${got%% /  / int NOVIABLE*}
check "and in the hover, under its message (as clangd puts it in the message to a client that does not take them)" 'error: No matching function for call to '"'"'g'"'"' / r.cpp:1:6: Candidate function not viable: requires 0 arguments, but 1 was provided / clang ovl_no_viable_function_in_call'

# Find references: a list like Search in files; Enter goes there; F4 steps on.
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;finddump"
check "Shift+F12 lists the references: file, line, text" 'pick [] 4 : >a.cpp:1  int shared = 1; // ERROR a.cpp:3  WARN shared   b.py:1  shared = 2  # HINT d.cpp:1  shared in d, not open'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;key:Down;key:Return;vimdump"
check "Enter goes to the one chosen" 'NORMAL |  | 3:6 | WARN shared  '
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;key:Return;key:F4;vimdump"
check "F4 goes to the next" 'NORMAL |  | 3:6 | WARN shared  '
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;key:Return;key:F4;key:F4;key:F4;dump"
got="$got / $said"
check "on into other files, open or not" '>[a.cpp b.py d.cpp*] / blit: Reference 4 of 4'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;key:Return;key:F4;key:F4;key:F4;key:F4;key:shift+F4;dump"
got="$got / $said"
check "round the end, and Shift+F4 back" '>[a.cpp b.py d.cpp*] / blit: Reference 4 of 4'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;key:Return;key:cmd+P;frame;key:Escape;key:F4;dump"
got="$got / $said"
search_keys='Ctrl+Shift+F'  # (as the bottom line writes Search in files' keys: symbols on a Mac)
[ "$(uname -s)" = Darwin ] && search_keys='⇧⌘F'
check "another list made since: F4 is Search in files' again" ">[a.cpp*] / blit: No search in files yet: $search_keys"
with vim "text:w;text:g;text:r;wait:200;finddump"
check "Vim's gr lists them too" 'pick [] 4 : >a.cpp:1  int shared = 1; // ERROR a.cpp:3  WARN shared   b.py:1  shared = 2  # HINT d.cpp:1  shared in d, not open'
with clangd "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;findheading"
check "clangd before its index is built: its answer said to be the open files' only" 'References (4, open files only)'
with indexoff "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;findheading"
check "and with its index off" 'References (4, open files only)'
with index0 "key:Right;key:Right;key:Right;key:Right;key:Right;key:shift+F12;wait:200;findheading"
check "once it is built, not" 'References (4)'
run "key:Down;key:End;key:shift+F12;wait:200;finddump"
got="$got / $said"
check "nothing there: it says so" 'closed / blit: No references found'

# Where else a name leads: one answer is gone to, several are listed.
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:cmd+F12;wait:200;vimdump"
check "Cmd+F12 goes to the one implementation" 'NORMAL |  | 3:6 | WARN shared  '
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:cmd+F12;wait:200;finddump" "$P/e.cpp"
check "several are listed: file, line, text" 'pick [] 2 : >e.cpp:2  int two = one; e.cpp:3  int three = one + two;'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:cmd+F12;wait:200;key:Down;key:Return;vimdump" "$P/e.cpp"
check "Enter goes to the one chosen" 'NORMAL |  | 3:13 | int three = one + two;'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:cmd+shift+F12;wait:200;vimdump" "$P/e.cpp"
check "Cmd+Shift+F12, the type definition (a Location, not a list)" 'NORMAL |  | 3:13 | int three = one + two;'
with vim "text:G;text:w;text:w;text:w;text:gD;wait:200;vimdump" "$P/e.cpp"
check "Vim's gD, the declaration" 'NORMAL |  | 1:5 | int one = 1;'
with vim "text:w;text:gy;wait:200;vimdump" "$P/e.cpp"
check "gy, the type definition" 'NORMAL |  | 3:13 | int three = one + two;'
with vim "text:G;text:w;text:w;text:w;text:gd;wait:200;vimdump" "$P/e.cpp"
check "gd is still the definition" 'NORMAL |  | 1:5 | int one = 1;'
with vim "text:G;text:w;text:w;text:w;text:gd;wait:200;vimdump;rowsdump:1" "$P/long.cpp"
check "a definition out of view is shown a third of the way down, not on the last row" 'rows | int l144 = 144;'
run "key:Down;key:End;key:cmd+F12;wait:200;finddump"
got="$got / $said"
check "nothing there: it says so" 'closed / blit: No implementation found'

# The header for a source and the other way round: beside it, then up the
# folders; clangd, which knows from what includes what, asked first.
run "key:alt+F12;wait:100;dump" "$P/src/app.cpp"
check "Option+F12 finds the header up the folders" '>[app.cpp app.hpp*]'
run "key:alt+F12;wait:100;key:alt+F12;wait:100;dump" "$P/src/app.cpp"
check "and back, to the tab it came from" '>[app.cpp* app.hpp]'
run "key:alt+F12;wait:100;vimdump" "$P/src/util.cpp"
check "one beside it first" 'NORMAL |  | 1:1 | // beside'
with clangd "key:alt+F12;wait:200;vimdump" "$P/src/util.cpp"
check "clangd's answer where there is one" 'NORMAL |  | 1:1 | // included'
run "key:alt+F12;wait:100;dump" "$P/e.cpp"
got="$got / $said"
check "none: it says so" '>[e.cpp*] / blit: No header or source found for e.cpp'

# The file's outline, and the project's symbols as they are typed.
run "key:cmd+alt+O;wait:200;finddump" "$P/src/app.cpp"
check "Cmd+Option+O lists the file's symbols, nested" 'pick [] 3 : >Widget  · struct   draw()  · method total()  · function'
run "key:cmd+alt+O;wait:200;text:dr;key:Return;vimdump" "$P/src/app.cpp"
check "typing narrows them; Enter goes there" 'NORMAL |  | 3:10 |     void draw() {'
run "key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:cmd+alt+O;wait:200;key:Up;key:Up;frame;key:Escape;vimdump" "$P/src/app.cpp"
check "Escape leaves the cursor where it was" 'NORMAL |  | 7:1 |     return n;'
with vim "text:gO;wait:200;finddump" "$P/src/app.cpp"
check "Vim's gO" 'pick [] 3 : >Widget  · struct   draw()  · method total()  · function'
run "key:cmd+alt+P;frame;text:tot;frame;wait:200;frame;finddump" "$P/src/app.cpp"
check "Cmd+Option+P asks the server as it is typed" 'pick [tot] 1 : >total  · function  · src/app.cpp:6'
run "key:cmd+alt+P;frame;text:tot;frame;wait:200;frame;key:Return;vimdump" "$P/src/app.cpp"
check "Enter goes there" 'NORMAL |  | 6:5 | int total(int n) {'
run "key:cmd+alt+P;frame;text:wide;frame;wait:200;frame;key:Return;vimdump" "$P/src/app.cpp"
check "in a file not open, past letters UTF-16 counts otherwise: to its name" 'NORMAL |  | 1:16 | /* éé */ int wide(int n) {'
run "key:cmd+K;frame;text:draw;frame;wait:200;frame;finddump" "$P/src/app.cpp"
check "Search everywhere has them too" 'everywhere [draw] 1 : Symbols: >draw (method in Widget  · src/app.cpp:3)'
run "key:cmd+K;frame;text:draw;frame;wait:200;frame;key:Return;vimdump" "$P/src/app.cpp"
check "and goes to one" 'NORMAL |  | 3:10 |     void draw() {'

# Call and type hierarchies, a level at a time: the first level opened,
# Right opens a row's, Left closes it (or goes up), Enter goes there.
on_middle="key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Right;key:Right;key:Right;key:Right;key:Right"
run "$on_middle;command:Show the calls to this function;hierdump" "$P/calls.cpp"
check "the calls to a function" '▾ middle()  · function  · calls.cpp:10 |   ▸ top()  · function  · calls.cpp:14'
run "$on_middle;command:Show the calls to this function;hierdump;key:Down;key:Right;hierdump" "$P/calls.cpp"
check "Right: the calls to a caller (none)" '▾ middle()  · function  · calls.cpp:10 |   ▾ top()  · function  · calls.cpp:14'
run "$on_middle;command:Show the calls from this function;hierdump" "$P/calls.cpp"
check "the calls from it, each where it is" '▾ middle()  · function  · calls.cpp:10 |   ▸ leaf()  · function  · calls.cpp:7 |   ▸ leaf()  · function  · calls.cpp:7'
run "$on_middle;command:Show the calls from this function;hierdump;key:Left;frame;hierdump" "$P/calls.cpp"
check "Left: a level closed" '▸ middle()  · function  · calls.cpp:10'
run "$on_middle;command:Show the calls to this function;hierdump;key:Down;key:Return;vimdump" "$P/calls.cpp"
check "Enter: to where it calls" 'NORMAL |  | 14:12 |     return middle(2);'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;command:Show the subtypes of this type;hierdump" "$P/calls.cpp"
check "a type's subtypes" '▾ Shape  · struct  · calls.cpp:1 |   ▸ Circle  · struct  · calls.cpp:3 |   ▸ Square  · struct  · calls.cpp:5'
run "key:Down;key:Down;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;command:Show the supertypes of this type;hierdump" "$P/calls.cpp"
check "and supertypes" '▾ Circle  · struct  · calls.cpp:3 |   ▸ Shape  · struct  · calls.cpp:1'

# Peek: the definition in a box under the line, with the keyboard; Esc
# closes it and gives the keyboard back; what is typed there is the file's.
run "vim:3G;vim:fw;command:Peek the definition;peekdump" "$P/e.cpp"
check "a peek: the definition, in a box inside the split, with the keyboard" 'e.cpp:2 | int two = one; | keyboard | inside'
run "vim:3G;vim:fw;command:Peek the definition;peekdump;key:Escape;peekdump;vimdump" "$P/e.cpp"
check "Esc: gone, the keyboard back where it was" 'NORMAL |  | 3:20 | int three = one + two;'
run "vim:3G;vim:fw;command:Peek the definition;peekdump;vim:A // seen<Esc>;key:Escape;vim:2G;vimdump" "$P/e.cpp"
check "typed in the box: the file's" 'NORMAL |  | 2:22 | int two = one; // seen'

# How many references each definition on show has, after its line; a
# click on one lists them.
run "lensdump" "$P/src/app.cpp"
check "each definition's references, counted" '1: 2 references | 3: 1 reference | 6: 1 reference'
run "lensdump" "$P/ring.cpp"
check "a member defined outside its class: its own count, not the class's" '1: 4 references | 5: 2 references | 7: 3 references | 10: 1 reference'
with nolens "lensdump" "$P/src/app.cpp"
check "lsp.reference_counts = false: none" 'no counts'
with index5000 "lensdump" "$P/src/app.cpp"
check "clangd before its index is built: none (they would count the open files only)" 'no counts'
with index0 "lensdump" "$P/src/app.cpp"
check "once it is built: counted" '1: 2 references | 3: 1 reference | 6: 1 reference'

# The other uses of the name under the cursor, a moment after it stops.
uses="key:Right;key:Right;key:Right;key:Right;key:Right;frame;wait:250;frame;wait:100;frame"
run "$uses;usesdump" "$P/e.cpp"
check "the name's uses in the file, marked" 'uses: 1:5-8 2:11-14 3:13-16'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;frame;wait:250;frame;wait:100;frame;usesdump" "$P/e.cpp"
check "with the cursor just after it too" 'uses: 1:5-8 2:11-14 3:13-16'
run "$uses;key:Right;key:Right;key:Right;frame;usesdump" "$P/e.cpp"
check "gone when the cursor leaves the name" 'uses: none'
run "$uses;key:shift+Right;frame;usesdump" "$P/e.cpp"
check "and with a selection" 'uses: none'
run "key:Down;key:Down;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;frame;wait:250;frame;wait:100;frame;usesdump" "$P/h.cpp"
check "none for a name used once" 'uses: none'
with nouses "$uses;usesdump" "$P/e.cpp"
check "none with lsp.highlight_uses off" 'uses: none'

# Rename: where the name is, the new name in the box, what it changes, then the change.
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;finddump"
check "F2 asks for the new name, starting from the old" 'input [shared] 0 :'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;wait:200;finddump"
check "then shows what it would change, file by file" 'pick [] 4 : >Rename to common: 4 edits in 3 files a.cpp  2 edits b.py  1 edit d.cpp  1 edit'
with clangd "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;wait:200;finddump"
check "clangd before its index is built: said to be the open files' only" 'pick [] 4 : >Rename to common: 4 edits in 3 files (open files only) a.cpp  2 edits b.py  1 edit d.cpp  1 edit'
on_fmt="key:Right;key:Right;key:Right;key:Right;key:Right"
with clangd "$on_fmt;key:F2;wait:200;finddump" "$P/fmt.cpp"
got="$got / $said"
check "and a name declared in a file that is not open: not renamed, and why" "closed / blit: Cannot rename: it is declared in fmt.hpp, which is not open, and clangd's index is not built yet"
with indexoff "$on_fmt;key:F2;wait:200;finddump" "$P/fmt.cpp"
got="$got / $said"
check "the same with the index off" "closed / blit: Cannot rename: it is declared in fmt.hpp, which is not open, and clangd's background index is off"
with clangd "open:$P/fmt.hpp;open:$P/fmt.cpp;lspsettle;$on_fmt;key:F2;wait:200;finddump" "$P/fmt.cpp"
got="$got / $said"
check "with that file open: declared in a header, which files not open may use, not renamed" "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's index is not built yet"
with index0 "$on_fmt;key:F2;wait:200;key:ctrl+U;text:fmt_record;key:Return;wait:200;finddump" "$P/fmt.cpp"
check "and with the index built, renamed everywhere" 'pick [] 3 : >Rename to fmt_record: 2 edits in 2 files fmt.cpp  1 edit fmt.hpp  1 edit'
# Declared in an open header, called in an open file, defined in one that
# is not open: clangd with its index off gives the header's declaration as
# the definition (it cannot see the other); while it indexes, the file
# that defines it.
on_sink="$on_fmt;key:Right;key:Right;key:Right"
with defsoff "open:$P/fmt.hpp;open:$P/lib/sink.cpp;lspsettle;$on_sink;key:F2;wait:200;finddump" "$P/lib/sink.cpp"
got="$got / $said"
check "defined in a file that is not open, and only a header's declaration known: not renamed" "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's background index is off"
with defsoff "$on_fmt;key:F2;wait:200;finddump" "$P/fmt.hpp"
got="$got / $said"
check "the same from the header's declaration, with the header alone open" "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's background index is off"
with defsindex "open:$P/fmt.hpp;open:$P/lib/sink.cpp;lspsettle;$on_sink;key:F2;wait:200;finddump" "$P/lib/sink.cpp"
got="$got / $said"
check "the index part built: still a header's name, not renamed" "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's index is not built yet"
with defsoff "open:$P/fmt.hpp;open:$P/fmt.cpp;open:$P/lib/sink.cpp;lspsettle;$on_sink;key:F2;wait:200;finddump" "$P/lib/sink.cpp"
got="$got / $said / $(cat "$P/fmt.cpp" "$P/lib/sink.cpp" | tr '\n' '|')"
check "with every file that uses it open too: still a header's name, not renamed" "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's background index is off / int format_record(int n) {|    return n;|}|int n = format_record(2);|"
with clangd "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;wait:200;key:Return;wait:100"
got="$said / $(head -1 "$P/a.cpp")"
check "a name no header has, renamed, and said to be the open files' only" 'blit: Renamed: 4 edits in 3 files (open files only) / int common = 1; // ERROR'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;wait:200;key:Return;lsptext"
got="$got / $said / $(cat "$P/d.cpp") / $(head -1 "$P/a.cpp")"
check "Enter renames: the open file through its tab (and saves it), the other on disk" 'int common = 1; // ERROR / call(1,   2, 3);    / WARN common   /  / blit: Renamed: 4 edits in 3 files / common in d, not open / int common = 1; // ERROR'
run "key:Down;key:Down;key:End;text:z;key:Up;key:Up;key:Home;key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;wait:200;key:Return;lsptext"
got="$got / $said / $(head -1 "$P/a.cpp")"
check "an open file with changes of its own: changed, not saved, and said" 'int common = 1; // ERROR / call(1,   2, 3);    / WARN common  z /  / blit: Renamed: 4 edits in 3 files; a.cpp changed, not saved (it has changes of its own) / int shared = 1; // ERROR'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;wait:200;key:Return;key:cmd+Z;lsptext"
check "one undo takes it back in the open file" 'int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / '
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;wait:200;lua:blit.insert('x');key:Return;lsptext"
got="$got / $said / $(cat "$P/d.cpp")"
check "typed in while what it changes is on show: Enter makes none of it" 'int sxhared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: Cannot rename: the text changed meanwhile / shared in d, not open'
run "key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;finddump"
got="$got / $said"
check "a name the server will not rename: it says why" 'closed / blit: Cannot rename: ERROR cannot be renamed'
with late "key:Right;key:Right;key:Right;key:Right;key:Right;key:F2;wait:200;key:ctrl+U;text:common;key:Return;key:Home;text:xx;wait:700;lsptext"
got="$got / $said"
check "typed in while a slow server renames: its edits, about the old text, are not made" 'xxint shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: Cannot rename: the text changed meanwhile'

# Formatting: the file, the lines selected, Vim's gq, and before a save.
# A completion that is a snippet: put in with its tab stops, the first
# (in three places) filled in at once, then the next, then where it ends.
# (The text's end: Cmd+Down on a Mac, Ctrl+End elsewhere.)
case $(uname -s) in Darwin) text_end=cmd+Down ;; *) text_end=ctrl+End ;; esac
run "key:$text_end;text:for_l;key:ctrl+space;wait:200;key:Return;snippetdump"
check "a snippet completed: its stops, the first in three places" '[4:6-4:7,4:13-4:14,4:22-4:23] 4:17-4:18 4:26-4:26'
run "key:$text_end;text:for_l;key:ctrl+space;wait:200;key:Return;text:j;key:Tab;text:10;key:Tab;text:go();lsptext"
check "filled in at each stop" 'int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / for (j = 0; j < 10; ++j) {go()}'
# One name offered from two modules to import: each row says which.
run "key:$text_end;text:kepler;key:ctrl+space;wait:200;compdump"
check "completions alike but for their module: the module beside each" 'kepler_dv  orbit.kepler · Auto-import | kepler_dv  orbit.other · Auto-import'
run "key:alt+shift+F;wait:200;lsptext"
got="$got / $said"
check "Option+Shift+F formats the file" 'int shared = 1; // ERROR / call(1, 2, 3); / WARN shared /  / blit: Formatted'
run "key:alt+shift+F;wait:200;key:cmd+Z;lsptext"
check "one undo takes it back" 'int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / '
run "key:Down;key:Down;key:shift+End;key:alt+shift+F;wait:200;lsptext"
check "with a selection, its lines alone" 'int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared / '
with vim "text:j;text:g;text:q;text:q;wait:200;lsptext"
check "Vim's gqq formats the line" 'int shared = 1; // ERROR / call(1, 2, 3); / WARN shared   / '
with vim "text:g;text:q;text:G;wait:200;lsptext"
check "and gq with a motion, the lines it covers" 'int shared = 1; // ERROR / call(1, 2, 3); / WARN shared / '
with save "text:x;key:cmd+S;wait:100;lsptext"
got="$got / $(tr '\n' '|' <"$P/a.cpp")"
check "with lsp.format_on_save, a save formats first" 'xint shared = 1; // ERROR / call(1, 2, 3); / WARN shared /  / xint shared = 1; // ERROR|call(1, 2, 3);|WARN shared|'

# Code actions: a menu of what the server offers at the cursor.
run "key:Down;key:Down;key:alt+Return;wait:200;finddump"
check "Option+Enter lists the actions here, a fix first" 'pick [] 4 : >Replace WARN with NOTE Make it capitals Add a comment above Not now (it never is)'
run "key:Down;key:Down;key:alt+Return;wait:200;key:Return;lsptext"
check "a fix makes its edit" 'int shared = 1; // ERROR / call(1,   2, 3);    / NOTE shared   / '
run "key:Down;key:Down;key:End;key:Left;key:Left;key:Left;key:Left;key:alt+Return;wait:200;finddump"
check "on a name, without a problem: what can be done to it" 'pick [] 3 : >Make it capitals Add a comment above Not now (it never is)'
run "key:Down;key:Down;key:End;key:Left;key:Left;key:Left;key:Left;key:alt+Return;wait:200;key:Return;wait:200;lsptext"
check "one the server fills in when chosen" 'int shared = 1; // ERROR / call(1,   2, 3);    / WARN SHARED   / '
run "key:Down;key:Down;key:alt+Return;wait:200;key:Down;key:Down;key:Return;wait:300;lsptext"
got="$got / $said"
check "a command, whose edit the server asks for" 'int shared = 1; // ERROR / call(1,   2, 3);    / // fake / WARN shared   /  / blit: Add a comment above'
run "key:Down;key:Down;key:alt+Return;wait:200;key:Down;key:Down;key:Down;key:Return;wait:100;lsptext"
got="$got / $said"
check "one that cannot be used says why" 'int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: Not now: it never is'
with late "key:Down;key:Down;key:alt+Return;key:End;text:z;wait:700;finddump"
check "typed in while a slow server finds them: none can be used, and each says why" 'pick [] 4 : >Replace WARN with NOTE (the text changed meanwhile) Make it capitals (the text changed meanwhile) Add a comment above (the text changed meanwhile) Not now (it never is)'
with late "key:Down;key:Down;key:End;key:Left;key:Left;key:Left;key:Left;key:alt+Return;wait:700;key:Return;key:Home;text:z;wait:700;lsptext"
got="$got / $said"
check "or while one is filled in: it is not made" 'int shared = 1; // ERROR / call(1,   2, 3);    / zWARN shared   /  / blit: Make it capitals: the text changed meanwhile'

# Inlay hints between the characters (off unless asked for), and the
# servers' colours over tree-sitter's.
with hints "frame;wait:100;frame;lspextras" "$P/h.cpp"
check "inlay hints where the server puts them, and its colours" 'hints: 2:6[first: ] 2:9[second: ] 2:12[third: ] 3:11[: int] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro'
with hints "frame;wait:100;frame;key:Down;key:Down;col:7;rowsdump:3" "$P/h.cpp"
check "scrolled sideways into a hint: what is right of the edge of it, the text after it" 'rows | |irst: 1, second: 2, third: 3); |idth = p_size;'
with hints "frame;wait:100;frame;key:Down;key:Down;col:12;rowsdump:3" "$P/h.cpp"
check "and past it: the text moves on a column at a time, the hint's room kept" 'rows | | 1, second: 2, third: 3); |= p_size;'
with hints "key:Down;frame;wait:100;frame;lspextras" "$P/h.cpp"
check "none on the cursor's line" 'hints: 3:11[: int] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro'
with hints "frame;wait:100;frame;key:Down;key:Down;key:End;text: + 1;frame;lspextras" "$P/h.cpp"
check "kept in step with an edit until asked again" 'hints: 2:6[first: ] 2:9[second: ] 2:12[third: ] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro'
with hintsonce "frame;wait:100;frame;key:Down;key:Down;key:End;text: + 1;frame;wait:400;frame;wait:100;frame;lspextras" "$P/h.cpp"
check "asked again, and answered with an error: the hints there stay" 'hints: 2:6[first: ] 2:9[second: ] 2:12[third: ] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro'
with hints "frame;wait:100;frame;key:Up;text:auto p_size = 1;key:Return;frame;wait:400;frame;wait:100;frame;lspextras" "$P/h.cpp"
check "and asked again once the text stands still" 'hints: 1:12[: int] 3:6[first: ] 3:9[second: ] 3:12[third: ] 4:11[: int] | colours: p_size=variable.parameter call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro'
# With soft wrap: each hint on the row its column is on, and the rows make
# room for them, so that no text is lost. wrapped SCRIPT [LINE]: a long
# line with hints, wrapped in a narrow window; got is that line's rows as
# drawn (the padding before each left out) joined by a space, "too wide"
# after them if any row holds more than the wrap's width, and then the
# wrap's rows (line@column).
long='int y = 0; call(alpha, beta, gamma); then some more words to make this line long enough that it wraps a couple of times in a narrow view; call(1, 2, 3);'
drawn='int y = 0; call(first: alpha, second: beta, third: gamma); then some more words to make this line long enough that it wraps a couple of times in a narrow view; call(first: 1, second: 2, third: 3);'
wrapped() {
    fresh
    printf 'int x;\n%s\nauto width = p_size;\n' "$long" >"$P/wrap.cpp"
    got=$(BLIT_INIT="$dir/hints.lua" "$blit" --offscreen 700x800 --shot "$dir/shot.bmp" --script "workdir:$P;frame;lspsettle;frame;wait:100;frame;command:Toggle soft wrap;frame;$1;wrapdump;rowsdump:16" "$P/wrap.cpp" 2>&1 >/dev/null |
        grep -v '^blit: ' | tail -2 | awk -v want="${2:-2}" '
            /^width / { width = $2 + 0; at = substr($0, index($0, "rows: ") + 6); n = split(at, w, " "); for (i = 1; i <= n; i++) { split(w[i], p, "@"); line[i] = p[1] } }
            /^rows / { m = split($0, r, / [|]/); for (i = 2; i <= m; i++) if (line[i - 1] == want) { s = r[i]; sub(/^ +/, "", s); out = out (out == "" ? "" : " ") s; if (length(s) > width) over = 1 } }
            END { print out (over ? " too wide" : "") " / " at }')
}
wrapped "frame"
rows=${got##* / }
got=${got% / *}
check "soft wrap: each hint on its row, the rows making room (no text lost)" "$drawn"
case $rows in *"2@0 2@"*) ;; *) echo "FAIL: soft wrap with hints: the line does not wrap: $rows"; failed=1 ;; esac
wrapped "key:Down;frame"
check "the cursor's line: no hints drawn, its rows as they were" "$long / $rows"
wrapped "key:End;key:Return;text:int z;frame" 3
below=$(printf '%s' "$rows" | awk '{ for (i = 1; i <= NF; i++) { split($i, p, "@"); n = p[1] + (p[1] >= 2); out = out (i > 1 ? " " : "") n "@" p[2] (i == 1 ? " 2@0" : "") } print out }')
check "a line put in above: the hints move with their text, before they are asked for again" "$drawn / $below"
# Hints come for the lines near the view only, so they give rows to some
# lines and take them from others above it: the view stays on its line.
# Many hinted lines, wrapped: the hints at the top come, the view goes far
# down, and the row at its top (line@column) is the same before and after
# the hints there come (and those at the top go).
printf '%s\nblit.opt.look.animations = false\n' "$(cat "$dir/hints.lua")" >"$dir/hintsnow.lua"
fresh
i=0
while [ $i -lt 400 ]; do echo 'int r = call(alpha, beta, gamma); and some words after it to wrap'; i=$((i + 1)); done >"$P/many.cpp"
got=$(BLIT_INIT="$dir/hintsnow.lua" "$blit" --offscreen 400x400 --shot "$dir/shot.bmp" --script "workdir:$P;frame;command:Toggle soft wrap;frame;lspsettle;frame;wait:100;frame;line:1000;frame;wrapdump;lspsettle;frame;wait:100;frame;wait:100;frame;wrapdump" "$P/many.cpp" 2>&1 >/dev/null |
    grep '^width ' | sed 's/.*rows: \([0-9]*@[0-9]*\).*/\1/' | tr '\n' ' ')
case $got in "199@0 199@0 ") got=kept ;; esac
check "soft wrap: the hints near the view come after a scroll, and the view stays where it was" "kept"
run "frame;wait:100;frame;lspextras" "$P/h.cpp"
check "no hints unless lsp.inlay_hints is on" 'hints: | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro'
with themed "frame;wait:100;frame;lspextras" "$P/h.cpp"
check "a theme's own colour for a kind of token" 'hints: | colours: call=function p_size=lsp.parameter Widget=type MAX_SIZE=function.macro'
with plain "frame;wait:100;frame;lspextras" "$P/h.cpp"
check "no colours of the server's with lsp.semantic_colors off" 'hints: | colours:'
# The lines the preprocessor leaves out (clangd's comment tokens) are drawn
# as comments, but for a HIP device branch's: clangd sees the host's side.
run "frame;wait:100;frame;lspextras" "$P/k.hip"
check "lines left out drawn as comments, a HIP device branch's not" 'hints: | colours: int off = 1;=comment #elif 0=comment int neither;=comment __HIP_DEVICE_COMPILE__=function.macro __CUDA_ARCH__=function.macro FOO=function.macro __HIP_DEVICE_COMPILE__=function.macro'
# clangd's run of lines left out goes on through an #elif or #else that
# follows a branch not taken: each branch in the run is judged by its own
# chain, so a device #elif after a skipped #if keeps its colours (but a
# device conditional nested in a run is left out on either side).
run "frame;wait:100;frame;lspextras" "$P/n.hip"
check "a HIP device #elif in the run of a branch not taken" 'hints: | colours: __HIP_PLATFORM_NVIDIA__=function.macro int nv_side;=comment NOPE=function.macro #ifdef __CUDA_ARCH__=comment int deep;=comment #else=comment int deeper;=comment #endif=comment'
# A server that sends real comments as comment tokens: none of them is
# under a directive, so none is walked back from to find one (which took
# 16 s for this file's 10000 comments).
mkdir -p "$dir/many"
: >"$dir/many/.root"
awk 'BEGIN { for (i = 0; i < 10000; ++i) printf "int a;\n// c\n" }' >"$dir/many/comments.cpp"
with comments "clock;frame;wait:400;frame;wait:100;frame;within:3000" "$dir/many/comments.cpp"
check "comment tokens for 10000 comments: taken in at once" 'within 3000 ms'
# The servers' colours are the theme's of the appearance the window has,
# whichever the system is in (a test build's BLIT_APPEARANCE pins it).
export BLIT_APPEARANCE=light
run "frame;wait:100;frame;lspextras:colours" "$P/h.cpp"
check "the servers' colours in a light appearance: the light theme's" 'hints: | colours: call=function#325cc0 p_size=variable.parameter#1a1a1c Widget=type#a87b00 MAX_SIZE=function.macro#325cc0'
BLIT_APPEARANCE=dark
run "frame;wait:100;frame;lspextras:colours" "$P/h.cpp"
check "the servers' colours in a dark appearance: the dark theme's" 'hints: | colours: call=function#61afef p_size=variable.parameter#dbdedb Widget=type#e5c07b MAX_SIZE=function.macro#61afef'
unset BLIT_APPEARANCE

# The hover is no taller than the room on the roomier side of its line: in
# a short window the test server's thirty rows about "tall" are cut short
# ("…"), and all of the box is on the window.
fresh
i=1
while [ $i -le 40 ]; do echo "int tall_$i;"; i=$((i + 1)); done | sed 's/^int tall_12;$/int tall;/' >"$P/tall.cpp"
downs=$(i=1; while [ $i -lt 12 ]; do printf 'key:Down;'; i=$((i + 1)); done)
got=$(BLIT_INIT="$dir/init.lua" "$blit" --offscreen 1200x500 --shot "$dir/shot.bmp" --script "workdir:$P;frame;lspsettle;${downs}key:Home;key:Right;key:Right;key:Right;key:Right;key:Right;key:cmd+I;wait:300;frame;hoverdump" "$P/tall.cpp" 2>&1 >/dev/null |
    tail -1 | awk '$1 == "hover" && $2 < 31 && $4 >= 0 && $6 <= $8 { print "cut, on the window"; next } { print }')
check "a tall hover in a short window: cut to the room there is" 'cut, on the window'

# A server that closes its input and keeps its output open: its output is
# waited for, with nothing spinning meanwhile.
with closing "wait:500;cpuquiet:1000"
check "a server's input closed, its output open: nothing spins" 'quiet'

# A notebook: a cell's last expression is its value shown, not unused,
# whatever the server (which sees the script of its cells) says.
fresh
printf '{"cells": [{"cell_type": "code", "source": ["x = 1\\n", "UNUSED"], "metadata": {}, "outputs": [], "execution_count": null},
 {"cell_type": "code", "source": ["UNUSED\\n", "y = 2"], "metadata": {}, "outputs": [], "execution_count": null},
 {"cell_type": "code", "source": ["UNUSED  # shown\\n", "# a note"], "metadata": {}, "outputs": [], "execution_count": null}],
 "metadata": {}, "nbformat": 4, "nbformat_minor": 5}\n' >"$P/n.ipynb"
got=$(BLIT_INIT="$dir/init.lua" "$blit" --offscreen 1400x800 --shot "$dir/shot.bmp" --script "workdir:$P;buildsettle;frame;lspsettle;problemsdump" "$P/n.ipynb" 2>&1 >/dev/null | tail -1 | sed -e 's/ | >H 1 text:[0-9a-f]*//')
check "a notebook: no unused value at a cell's end, but before it" 'button: ▶ make | file 2 | file n.ipynb | W 6 Expression value is unused'

# A file whose language's servers are none of them installed: said, once,
# when it is opened (not only when a key asks the server for something),
# naming them and this machine; one server named alone.
case $(uname -s) in Darwin) this="this Mac" ;; *) this="this machine" ;; esac
none="blit.opt.git.enabled = false
blit.opt.editor.modal = false
blit.opt.lsp.servers.clangd = { enabled = false }"
for n in 1 2 3; do none="$none
blit.opt.lsp.servers.none$n = { command = { \"blit-no-such-server-$n\" }, languages = { \"cpp\" } }"; done
printf '%s\n' "$none" >"$dir/none.lua"
printf '%s\n' "$none" | grep -v 'none[23]' >"$dir/none1.lua"
out=$(BLIT_INIT="$dir/none.lua" "$blit" --offscreen 1400x800 --shot "$dir/shot.bmp" --script "workdir:$P;frame;lspsettle;open:$P/c.cpp;frame;lspsettle" "$P/a.cpp" 2>&1 >/dev/null)
got=$(printf '%s\n' "$out" | grep -c 'No language server')
check "none installed: said once for the language" "1"
got=$(printf '%s\n' "$out" | grep 'No language server')
# (Each by the program it is run as, which is what is missing: not the entry's name.)
check "and what" "blit: No language server for C++: none of blit-no-such-server-1, blit-no-such-server-2 or blit-no-such-server-3 is installed on $this (lsp.servers in Settings)"
got=$(BLIT_INIT="$dir/none1.lua" "$blit" --offscreen 1400x800 --shot "$dir/shot.bmp" --script "workdir:$P;frame;lspsettle" "$P/a.cpp" 2>&1 >/dev/null | grep 'No language server')
check "one: named" "blit: No language server for C++: blit-no-such-server-1 is not installed on $this (lsp.servers in Settings)"

[ "$failed" = 0 ] && echo "lsp: all passed"
exit "$failed"
