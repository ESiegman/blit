#!/bin/sh
# The pictures (*.png) and videos (*.webp) of the README and the docs, made
# by a Debug build with no window, on the projects beside this file:
#
#   docs/media/make.sh build-debug/blit [NAME...]
#   docs/media/publish.sh
#
# They are not committed on main (.gitignore): publish.sh puts them on the
# gh-pages branch, which README.md and docs/*.md show them from. With names,
# only those are made again.
#
# Runs on Linux and on a Mac (these were made on Linux). Needs ffmpeg and
# img2webp (libwebp), and for each shot the tools it shows, or it is skipped:
# clangd; lldb-dap; cmake; uv (with the network the first time) for the Python
# and MATLAB shots; yosys; Icarus Verilog; tclsh; Arm's GNU toolchain, QEMU
# and arm-none-eabi-gdb; defmt-print; vhdl_ls; perf or xctrace for the
# profile. On Linux, JetBrains Mono and Inter make the text look as it does in
# the published ones. Where no real tool or board is at hand (MATLAB, hipcc,
# rocprof, Vivado, sby, ssh, docker, a probe, a PPK2, a serial port) the
# stand-ins in tests/ are used, as the tests use them. Nothing outside a
# scratch folder is touched: HOME, the settings, the caches and the demo's git
# repository all live in it.
set -eu
blit=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
shift
here=$(cd "$(dirname "$0")" && pwd)
# Each is made by a run of its own, JOBS at a time (4), so that none shows what
# another left: a theme chosen, a tab restored, a file changed.
if [ $# -ne 1 ]; then
    [ $# -gt 0 ] || set -- $(sed -nE 's/^(if )?want ([a-z0-9]+).*/\2/p' "$here/make.sh" | sort -u)
    printf '%s\n' "$@" | xargs -n 1 -P "${JOBS:-4}" sh "$here/make.sh" "$blit"
    exit
fi
# (In /tmp, not the user's own temporary folder, whose name would show
# wherever a tool prints a whole path; resolved, as macOS reaches /tmp
# through /private.)
work=$(cd "$(mktemp -d /tmp/blit-media.XXXXXX)" && pwd -P)
[ -n "${KEEP:-}" ] || trap 'rm -rf "$work"' EXIT
real=$HOME  # (this machine's own, for the grammars and toolchains there)
WANT=$1
want() { [ "$WANT" = "$1" ]; }

export HOME="$work/home" BLIT_APPEARANCE=dark BLIT_RECENT_FILE="$work/recent" BLIT_CACHE_DIR="$work/cache" BLIT_HISTORY_DIR="$work/history"
cxx=$(command -v g++-16 || echo c++)
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME
mkdir -p "$HOME/.config/blit" "$HOME/.config/fontconfig" "$HOME/.local/share"
# (On Linux the same faces wherever it runs: JetBrains Mono where it is installed.)
printf '<?xml version="1.0"?>\n<!DOCTYPE fontconfig SYSTEM "fonts.dtd">\n<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><match target="pattern"><test name="family"><string>monospace</string></test><edit name="family" mode="prepend" binding="strong"><string>JetBrains Mono</string></edit></match></fontconfig>\n' >"$HOME/.config/fontconfig/fonts.conf"
# A terminal's shell with a plain prompt (no user or machine name in a picture).
printf "PROMPT='%%F{blue}%%1~%%f %%# '\n" >"$HOME/.zshrc"
# The grammars this machine has, for the colours (only those: not its
# plugins, sessions or history, which are this machine's own).
mkdir -p "$HOME/.local/share/blit"
for d in parsers queries debugpy; do
    [ -d "$real/.local/share/blit/$d" ] && ln -s "$real/.local/share/blit/$d" "$HOME/.local/share/blit/$d"
done
for d in /opt/homebrew/opt/llvm/bin /Library/Developer/CommandLineTools/usr/bin; do [ -x "$d/clangd" ] && PATH="$d:$PATH" && break; done
export PATH
# The settings: Vim's modes, and the language servers only where a shot
# is about them (lsp.lua). (A shell keeps a variable set before a function
# call after it, so BLIT_INIT is set and taken away around that shot.)
look='blit.opt.editor.modal = true\nblit.opt.editor.relative_numbers = false\nblit.opt.editor.spell_check = false\n'
printf "${look}blit.opt.lsp.enabled = false\n" >"$HOME/.config/blit/init.lua"
printf "${look}blit.opt.lsp.inlay_hints = true\n" >"$HOME/.config/blit/lsp.lua"
unset BLIT_INIT

# edit SED... FILE: the file changed in place (sed -i is not the same on a Mac and on Linux).
edit() {
    for f in "$@"; do :; done
    sed "$@" >"$work/edited" && cat "$work/edited" >"$f"
}

# The demo project, as a git repository with a commit and changes since
# (in the scratch home, so that it shows as ~/orbits).
demo="$HOME/orbits"
cp -R "$here/demo" "$demo"
(
    cd "$demo"
    git init -q -b main
    git add -A
    git -c user.name=blit -c user.email=blit@example.invalid commit -qm "Orbits: the sun, the earth and the moon"
    edit 's/const double r = std::max(d.length(), 1e-3);/const double r = std::max(d.length(), 1e-6);  \/\/ closer before it is cut off/' src/body.cpp
    edit 's/        {"moon", {1.05, 0}, {0, 36.1}, 0.01},/        {"moon", {1.05, 0}, {0, 36.1}, 0.01},\n        {"mars", {1.52, 0}, {0, 25.6}, 0.1},/' src/main.cpp
)

# Every picture and video is one window: 1120 x 700 points, two pixels each.
W=2240 H=1400
# small FILE.png: a picture over 600 KB in 256 colours (a window's flat
# colours and text lose nothing a reader would see; a third of the bytes).
small() {
    [ "$(wc -c <"$1")" -le 600000 ] && return 0
    ffmpeg -loglevel error -y -i "$1" -vf "split[a][b];[a]palettegen=max_colors=256:stats_mode=full[p];[b][p]paletteuse=dither=none" "$work/small.png" &&
        mv "$work/small.png" "$1"
}
# shot NAME SCRIPT [FILE]: one frame of the window after SCRIPT, as NAME.png.
shot() {
    name=$1 script=$2
    shift 2
    "$blit" --offscreen ${W}x$H --scale 2 --shot "$work/$name.bmp" --script "$script" "$@" >"$work/$name.out" 2>"$work/$name.log" || true
    if [ -f "$work/$name.bmp" ]; then
        ffmpeg -loglevel error -y -i "$work/$name.bmp" -pix_fmt rgb24 "$here/$name.png"
        small "$here/$name.png"
        echo "$name.png"
    else
        echo "$name: no frame (see its log)" >&2
        cat "$work/$name.log" >&2
    fi
}
# film NAME STEP...: a video of one run, as NAME.webp. A step is
# "SECONDS|SCRIPT": the script is done, and the window as it is then stays
# for that long. "type|TEXT" types the text a letter at a time. (An animated
# WebP: GitHub plays it in a page as it does a GIF, in all its colours and a
# fraction of the size.) FILM_FILE is a file to open it on.
film() {
    name=$1
    shift
    frames="$work/$name.frames"
    rm -rf "$frames" && mkdir -p "$frames"
    script="" n=100
    : >"$frames/times"
    for s in "$@"; do
        secs=${s%%|*} what=${s#*|}
        if [ "$secs" = type ]; then
            while [ -n "$what" ]; do
                rest=${what#?}
                script="$script;text:${what%"$rest"};shotnow:$frames/$n.bmp"
                echo "$n 70" >>"$frames/times"
                what=$rest n=$((n + 1))
            done
        else
            script="$script;$what;shotnow:$frames/$n.bmp"
            echo "$n $(awk "BEGIN { print int($secs * 1000) }")" >>"$frames/times"
            n=$((n + 1))
        fi
    done
    "$blit" --offscreen ${W}x$H --scale 2 --shot "$frames/end.bmp" --script "${script#;}" ${FILM_FILE:+"$FILM_FILE"} >"$work/$name.out" 2>"$work/$name.log" || true
    set --
    while read -r n ms; do
        [ -f "$frames/$n.bmp" ] || { echo "$name: no frame $n" >&2; cat "$work/$name.log" >&2; return 0; }
        ffmpeg -nostdin -loglevel error -y -i "$frames/$n.bmp" -vf "scale=$((W * 3 / 4)):-1:flags=lanczos" -pix_fmt rgb24 "$frames/$n.png"
        set -- "$@" -d "$ms" "$frames/$n.png"
    done <"$frames/times"
    img2webp -loop 0 -mixed -q 82 -m 4 "$@" -o "$here/$name.webp" >/dev/null
    echo "$name.webp"
}

cd "$demo"

# The editor on the demo project: the side panel's tree, a file with its
# colours, and the README's preview beside it.
want hero && shot hero "folder:$demo;command:Show Files;panel;open:$demo/README.md;frame;mdpreview;mdwait;imagewait;frame;mdwait;open:$demo/src/body.cpp;frame;frame"

# The README's: a weather station, as a project of its own (station/ beside
# this file), with a program for this computer, a board's firmware, an FPGA's
# design and a GPU kernel.
station="$HOME/station"
station_repo() {
    rm -rf "$station"
    cp -R "$here/station" "$station"
    git -C "$station" init -q -b main
    printf 'build/\n.cache/\n*.vcd\n*.vvp\n' >"$station/.gitignore"
    git -C "$station" add -A
    git -C "$station" -c user.name=blit -c user.email=blit@example.invalid commit -qm "The station's reader, firmware, FPGA and kernels"
}

# station_built: with this computer's program built, as a day's work leaves it.
station_built() {
    station_repo
    cmake -S "$station" -B "$station/build" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER="$cxx" >/dev/null && cmake --build "$station/build" >/dev/null
}

# The tour: a file found, a line written with clangd's help, the build, and
# the program stopped at a breakpoint with its values beside the code. (A
# script can't type its own separator: the line's end is the one above's.)
if want tour && command -v clangd >/dev/null; then
    station_built
    export BLIT_INIT="$HOME/.config/blit/lsp.lua"
    film tour "1.5|folder:$station;command:Show Files;panel;open:$station/src/summary.cpp;ready;lspsettle;clickat:1,1;wait:2500;frame" \
        "0.6|key:cmd+p;findwait" "type|main.cpp" "0.8|findwait" "1|key:Return;ready;lspsettle;wait:1500;frame" \
        "0.8|clickat:19,5;text:\$;text:y;text:l;text:o;frame" "type|std::println(\"dew point {:.1f}\", s." "1.8|wait:1200;frame" "type|dew" "0.8|wait:600;frame" "0.8|key:End;key:ctrl+r;text:0;frame" \
        "0.8|key:Escape;key:cmd+s;ready;lspsettle;wait:800;frame" "2|key:cmd+shift+b;buildwait;frame" \
        "0.8|break:17;frame" "2|key:F5;debugwait:stopped;debugwait:answers;frame" "1.5|key:F10;debugwait:stopped;debugwait:answers;frame" "2.5|key:F10;debugwait:stopped;debugwait:answers;frame"
    unset BLIT_INIT
fi

# One project for four machines, each with its own card in the Targets tab,
# and the Inspector on the FPGA's top: its ports and the pins they are on.
# (The vendors' tools are looked for, not run: empty ones will do.)
if want targets; then
    station_built
    mkdir -p "$work/tools"
    for t in vivado openFPGALoader hipcc arm-none-eabi-gcc; do printf '#!/bin/sh\n' >"$work/tools/$t" && chmod +x "$work/tools/$t"; done
    (PATH="$work/tools:$PATH" && shot targets "folder:$station;open:$station/rtl/station_top.sv;frame;buildsettle;command:Show Targets;command:Show or hide the Inspector;frame;wait:1500;frame;frame")
fi

# Why a signal has its value: the UART's bench run, its waves, and the lines
# that gave the state its value at the cursor.
if want why && command -v iverilog >/dev/null; then
    station_repo
    (cd "$station/rtl" && printf 'uart_rx.sv\ntb_uart_rx.sv\n' >files.f && iverilog -g2012 -o tb.vvp uart_rx.sv tb_uart_rx.sv && vvp -n tb.vvp >/dev/null &&
        shot why "workdir:$station/rtl;open:$station/rtl/uart.vcd;wavewait;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:j;frame;key:n;key:n;key:n;frame;key:w;frame;wait:500;command:Move the tab to the split below;frame;frame")
fi

# A note whose code runs where it is, its figure under it.
if want cells && command -v uv >/dev/null; then
    station_repo
    uv venv -q "$station/notes/.venv" && VIRTUAL_ENV="$station/notes/.venv" uv pip install -q matplotlib numpy ipykernel
    # (Only the settings' own notes folder may run code unasked.)
    printf "${look}blit.opt.lsp.enabled = false\nblit.opt.notes.folder = \"$station/notes\"\n" >"$HOME/.config/blit/notes.lua"
    export BLIT_INIT="$HOME/.config/blit/notes.lua"
    shot cells "frame;mdwait;command:Run all the cells;nbwait:started;nbwait;settle:800;imagewait;text:gg;text:9G;key:ctrl+e;key:ctrl+e;key:ctrl+e;frame;mdwait;frame" --notes "$station/notes" "$station/notes/Dew point.md"
    unset BLIT_INIT
fi

# Language servers: clangd's completions, a problem underlined with its
# message, parameter names as inlay hints, and colours from the server.
if want lsp && command -v clangd >/dev/null; then
    export BLIT_INIT="$HOME/.config/blit/lsp.lua"
    cp src/main.cpp "$work/main.cpp"
    edit 's|    std::printf("energy drift: %.2e\\n", (after - before) / before);|    const double drift = (after - before) / befor;\n    std::printf("energy drift: %.2e\\n", drift);|' src/main.cpp
    shot lsp "open:$demo/src/main.cpp;ready;lspsettle;wait:1500;frame;wait:800;text::22;key:Return;text:o;frame;text:bodies.front().;wait:1500;frame;key:ctrl+space;wait:1500;frame;wait:300;frame"
    cp "$work/main.cpp" src/main.cpp
    unset BLIT_INIT
fi


# Go to file, narrowing as letters are typed.
want find && film find "1|folder:$demo;open:$demo/src/main.cpp;frame" "0.8|key:cmd+p;findwait" "type|body" "1.5|findwait" "2|key:Return;frame"

# Search in files.
want search && shot search "folder:$demo;open:$demo/src/body.cpp;frame;key:cmd+shift+f;text:bodies position;findwait;frame;frame"

# Splits, and a terminal along the bottom.
want splits && shot splits "folder:$demo;open:$demo/src/main.cpp;frame;key:cmd+\\;text:body.hpp;findwait;key:Return;frame;key:cmd+\\;text:body.cpp;findwait;key:Return;frame;command:Show or hide the terminal;termwait:%;text:git --no-pager log --stat -1;key:Return;termwait:insertions;frame;frame"

# Git: the Git tab, and a diff in two columns.
want git && shot git "folder:$demo;open:$demo/src/body.cpp;command:Show Files;panel;command:Show Git;gitwait;git:diff:src/body.cpp;gitwait;git:columns;gitwait;frame;frame"

# The debugger, stopped at a breakpoint: the stack, the variables, a watch.
if want debug; then
    $cxx -g -O0 -std=c++23 -Isrc src/main.cpp src/body.cpp -o "$work/orbits-debug" 2>/dev/null &&
        shot debug "debug:program=$work/orbits-debug;debug:args=50;open:$demo/src/body.cpp;break:17;key:F5;debugwait:stopped;debugpanel;frame;frame"
fi

# A profile of the program: its flame graph.
if want profile; then
    # (The folder's build the debugger's shot left is built first, and the
    # program named here, with its arguments, is still what is recorded.)
    $cxx -g -O2 -fno-omit-frame-pointer -std=c++23 -Isrc src/main.cpp src/body.cpp -o "$work/orbits" &&
        shot profile "prof:program=$work/orbits;prof:args=40000000;profrecord;profwait;frame;command:Show or hide the terminal;command:Show or hide the terminal;frame;frame"
    rm -rf "$HOME/.local/share/blit/sessions" "$demo/build"  # (the shots after start without them)
fi

# The Markdown preview: a sequence diagram, a table, coloured code, a pie.
want markdown && shot markdown "open:$demo/notes.md;frame;mdpreview;mdwait;frame;mdwait;frame"

# A PDF, with what Cmd+F found on its pages.
if want pdf; then
    python3 "$here/tools/pdf.py" "$demo/notes.md" "$demo/src/body.cpp" "$demo/orbits.pdf" &&
        shot pdf "open:$demo/orbits.pdf;pdfwait;frame;key:cmd+f;text:bodies;pdfwait;frame;frame"
    rm -f "$demo/orbits.pdf"
fi

# The start screen, with what was opened lately.
if want start; then
    printf 'd\t%s\nf\t%s/src/main.cpp\nf\t%s/README.md\nf\t%s/notes.md\n' "$demo" "$demo" "$demo" "$demo" >"$BLIT_RECENT_FILE"
    shot start "frame;frame"
fi

# Choosing a theme: each put on as the list comes to it.
want theme && film theme "1|folder:$demo;open:$demo/src/body.cpp;frame" "1|command:Choose a theme;frame" "1|key:Down;frame" "1|key:Down;frame" "1|key:Down;frame" "1|key:Down;frame" "1|key:Down;frame" "2|key:Down;frame"

# The command search: every command, with its keys.
want commands && shot commands "open:$demo/src/main.cpp;frame;key:cmd+shift+p;text:split;frame;frame"

# A new project, from a form.
# (projectwait: the machine's libraries looked up first, so the form shows
# them and not "Looking…".)
want newproject && shot newproject "newproject;project:name=gravity;project:where=$HOME/projects;projectwait;frame;frame"

# Peek: the definition of step() in a box under the line that calls it.
if want peek && command -v clangd >/dev/null; then
    export BLIT_INIT="$HOME/.config/blit/lsp.lua"
    shot peek "open:$demo/src/main.cpp;ready;lspsettle;wait:1500;text:/step(;key:Return;command:Peek the definition;wait:1500;frame;wait:500;frame"
    unset BLIT_INIT
fi

# The calls to step(), in the side panel.
if want calls && command -v clangd >/dev/null; then
    export BLIT_INIT="$HOME/.config/blit/lsp.lua"
    shot calls "folder:$demo;open:$demo/src/main.cpp;ready;lspsettle;wait:1500;open:$demo/src/body.cpp;ready;lspsettle;wait:1500;text:/step(;key:Return;command:Show the calls to this function;wait:2000;frame;key:Right;wait:1500;frame;frame"
    unset BLIT_INIT
fi

# Local history: the file as it was at each save, the one chosen against now.
if want history; then
    cp src/body.cpp "$work/body.cpp"
    # (Saved in one run, listed in the next, as the history is kept when it goes.)
    "$blit" --offscreen ${W}x$H --shot "$work/saves.bmp" --script "open:$demo/src/body.cpp;frame;text:G;text:o;key:Return;text:// The step's cost grows as the square of the bodies.;key:Escape;text::w;key:Return;wait:1100;text::12;key:Return;text:A  // never zero;key:Escape;text::w;key:Return;frame" >/dev/null 2>&1
    shot history "open:$demo/src/body.cpp;frame;command:Show the file's local history;frame;key:Down;frame;frame"
    cp "$work/body.cpp" src/body.cpp
fi

# The assembly of the file, beside it, each line's instructions lit with it.
want asm && shot asm "open:$demo/src/body.cpp;frame;text:/pull\\[i\\] = ;key:Return;command:Show the assembly beside the file;asmdump;text:jk;frame;wait:4000;frame;frame"

# A notebook: its cells, their outputs.
want notebook && shot notebook "open:$demo/orbits.ipynb;frame;wait:300;frame"


# Vim: a word changed, then the change repeated at the next ones with n and .
want vimdot && film vimdot "0.8|open:$demo/src/main.cpp;frame" "type|/gravity" "0.8|key:Return;text::noh;key:Return;frame" "0.4|text:c;frame" "0.4|text:iw;frame" "0.4|text:g;frame" "0.8|key:Escape;frame" \
    "0.6|text:n;frame" "0.6|text:.;frame" "0.6|text:n;frame" "0.6|text:.;frame" "0.6|text:n;frame" "2|text:.;frame"

# Vim's Visual Block mode: a block chosen across four lines (the bodies' names).
want vim && shot vim "open:$demo/src/main.cpp;frame;vim:11G;text:^;text:l;key:ctrl+V;text:3j;text:6l;frame;frame"

# Several carets: the next match added to them, each taking the change.
want carets && film carets "0.8|open:$demo/src/body.cpp;frame" "type|/bodies" "0.8|key:Return;frame" "0.5|command:Add the next match to the carets;frame" \
    "0.5|command:Add the next match to the carets;frame" "0.5|command:Add the next match to the carets;frame" "0.8|command:Add the next match to the carets;frame" "0.6|text:c;frame" "type|planets" "2|key:Escape;frame"

# The settings screen: a switch flipped, a theme picked, each written into init.lua.
if want settings; then
    cp "$HOME/.config/blit/init.lua" "$work/init.lua"
    film settings "0.8|open:$demo/src/body.cpp;frame" "1|key:cmd+,;frame" "1|text:/editor.relative_numbers;key:Return;text::noh;key:Return;frame" "1.2|key:Return;frame" \
        "1|text:/theme.dark;key:Return;text::noh;key:Return;frame" "0.8|key:Return;frame" "0.8|key:Down;frame" "0.8|key:Down;frame" "2|key:Return;frame"
    cp "$work/init.lua" "$HOME/.config/blit/init.lua"
fi

# Distraction-free, then presentation mode.
# (What the shots before left in the folder, and the session they kept, gone first.)
want focus && rm -rf "$demo/.cache" "$demo/build" "$HOME/.local/share/blit/sessions"
want focus && film focus "1.5|folder:$demo;command:Show Files;panel;open:$demo/src/body.cpp;frame" "2|command:Distraction-free mode (on or off);frame" \
    "2|command:Distraction-free mode (on or off);command:Presentation mode (on or off);frame" "1|command:Presentation mode (on or off);frame"

# The tree keeps up with the disk: a file made and one removed by another
# program, then a file dragged into a folder.
if want tree; then
    # (What the shots before left in the folder, and the session they kept, gone first.)
    rm -rf "$demo/.cache" "$demo/build" "$HOME/.local/share/blit/sessions"
    film tree "1.2|folder:$demo;command:Show Files;panel;open:$demo/README.md;frame" "1|lua:os.execute('echo import math > $demo/plot.py');watchwait;frame" \
        "1|lua:os.execute('mkdir $demo/data');watchwait;frame" "1|lua:os.execute('rm $demo/logo.png');watchwait;frame" \
        "0.3|click:112,157;drag:122,149;frame" "0.3|drag:117,128;frame" "0.6|drag:112,110;frame" "1|release;panel;frame" "2|click:112,110;release;panel;frame"
    rm -rf "$demo/plot.py" "$demo/data"
    git -C "$demo" checkout -q -- logo.png
    [ ! -f "$demo/src/notes.md" ] || mv "$demo/src/notes.md" "$demo/notes.md"
fi

# A tab dragged to the right edge: a split of its own.
want splitdrag && film splitdrag "1|open:$demo/src/main.cpp;open:$demo/src/body.cpp;frame" "0.25|click:230,52;drag:247,80;frame" \
    "0.25|drag:450,220;frame" "0.25|drag:720,320;frame" "0.8|drag:960,360;frame" "2|release;frame"

# The welcome screen: the projects opened lately, the templates to start one from.
if want welcome; then
    for p in blinky kernels thermo; do mkdir -p "$HOME/$p/src"; done
    printf 'int main() {\n    for (;;) {}\n}\n' >"$HOME/blinky/src/main.c"
    printf '__global__ void saxpy(float a, const float* x, float* y) {}\n' >"$HOME/kernels/src/saxpy.hip"
    printf 'def heat(t):\n    return t\n' >"$HOME/thermo/src/heat.py"
    printf 'd\t%s\nd\t%s/blinky\nd\t%s/kernels\nd\t%s/thermo\nf\t%s/src/body.cpp\nf\t%s/README.md\n' "$demo" "$HOME" "$HOME" "$HOME" "$demo" "$demo" >"$BLIT_RECENT_FILE"
    shot welcome "frame;frame"
fi

# The command menu: \ in Vim's Normal mode, its groups, then the keys of one.
want menu && film menu "1|folder:$demo;open:$demo/src/body.cpp;wait:500;frame" "2|text:\\;frame;wait:600;frame" "3|text:g;frame;wait:600;frame"

# The command menu opened with Cmd+; while typing (Insert mode): its groups.
want cmdmenu && shot cmdmenu "folder:$demo;open:$demo/src/body.cpp;wait:500;vim:14G;text:A;frame;key:cmd+semicolon;frame;wait:600;frame;frame"

# Search everywhere (Cmd+K): the files, the language server's symbols and
# the commands that have what is typed, each under its heading.
if want everywhere && command -v clangd >/dev/null; then
    export BLIT_INIT="$HOME/.config/blit/lsp.lua"
    mkdir -p "$demo/tests"
    printf '#include "body.hpp"\n#include <cassert>\n\n// A body alone does not move faster: no force on it.\nint main() {\n    std::vector<Body> one{{"sun", {0, 0}, {1, 0}, 1}};\n    step(one, 0.5, 1.0);\n    assert(one[0].position.x == 0.5);\n}\n' >"$demo/tests/step_test.cpp"
    shot everywhere "folder:$demo;open:$demo/src/body.cpp;ready;lspsettle;wait:1500;command:Search everywhere;text:step;findwait;wait:1500;frame;wait:300;frame"
    rm "$demo/tests/step_test.cpp" && rmdir "$demo/tests"
    unset BLIT_INIT
fi

# The key conflicts: what each mapping in init.lua takes from another,
# beside the init.lua that made them.
if want keys; then
    cp "$HOME/.config/blit/init.lua" "$work/init-keys.lua"
    cat >>"$HOME/.config/blit/init.lua" <<'LUA'
blit.opt.keys.leader = " "

blit.map("n", "s", function() blit.run("Jump to a label") end, { desc = "jump labels" })
blit.map("n", "<C-p>", function() blit.run("Go to file") end, { desc = "go to file" })
blit.map("n", "<C-w>", function() blit.run("Close the tab") end, { desc = "close the tab" })
blit.map("n", "<D-b>", function() blit.run("Build") end, { desc = "build" })
blit.map("n", "<leader>f", function() blit.run("Format the file") end, { desc = "format" })
blit.map("n", "<leader>ff", function() blit.run("Go to file") end, { desc = "find file" })
blit.map("n", "\\g", function() blit.run("Show Git") end, { desc = "git" })
blit.map("i", "jk", "<Esc>")
LUA
    shot keys "folder:$demo;open:$HOME/.config/blit/init.lua;frame;command:Show the key conflicts;frame;command:Move the tab to the split below;wait:500;frame;frame"
    cp "$work/init-keys.lua" "$HOME/.config/blit/init.lua"
fi

# A plugin made again as its file is saved: a line added to a side panel
# tab's rows (the droplets doctl lists), and the tab has it at once.
if want plugin; then
    mkdir -p "$work/bin" "$HOME/.local/share/blit/plugins/droplets/plugin"
    printf '#!/bin/sh\nprintf "%%s\\n" "412345601  train-1  203.0.113.10  active" "412345602  eval-2  203.0.113.24  off"\n' >"$work/bin/doctl"
    chmod +x "$work/bin/doctl"
    plug="$HOME/.local/share/blit/plugins/droplets/plugin/droplets.lua"
    cat >"$work/droplets.lua" <<'LUA'
-- The droplets doctl lists, in a tab of the side panel.
local st = blit.plugin.state({ droplets = {} })   -- kept across reloads

local function refresh()
  blit.system({ "doctl", "compute", "droplet", "list", "--no-header",
                "--format", "ID,Name,PublicIPv4,Status" }, {}, function(r)
    if r.code ~= 0 then return blit.notify("doctl: " .. r.stderr, "error") end
    st.droplets = {}
    for line in r.stdout:gmatch("[^\n]+") do
      local id, name, ip, status = line:match("^(%S+)%s+(%S+)%s+(%S+)%s+(%S+)")
      if id then
        table.insert(st.droplets, { name = name, ip = ip, status = status })
      end
    end
    blit.panel.refresh("droplets")
  end)
end

blit.panel.add("droplets", {
  title = "Droplets", icon = "server", empty = "No droplets",
  render = function()
    local rows = {}
    for _, d in ipairs(st.droplets) do
      rows[#rows + 1] = {
        text = d.name, detail = d.status, icon = "server",
        detail_ink = d.status == "active" and "added" or "warning",
      }
    end
    return rows
  end,
  keys = { { "r", refresh, "refresh" } },
  on_show = refresh,
})
LUA
    cp "$work/droplets.lua" "$plug"
    oldpath=$PATH
    export PATH="$work/bin:$PATH"
    film plugin "1.5|folder:$demo;open:$plug;lua:blit.panel.show('droplets');luawait;wait:500;frame" "0.8|text::27;key:Return;text:o;wait:500;frame" \
        "type|rows[#rows + 1] = { text = d.ip, indent = 1 }" "0.6|key:Escape;frame" "3|text::w;key:Return;luawait;frame"
    export PATH="$oldpath"
    rm "$plug" && rmdir "$HOME/.local/share/blit/plugins/droplets/plugin" "$HOME/.local/share/blit/plugins/droplets" "$HOME/.local/share/blit/plugins"
fi

# A CMake build that failed: its output, the problems in the side panel,
# and the error under its word in the file.
if want build; then
    cp src/body.cpp "$work/body.cpp"
    edit '16s/size_t i/int i/; s/    return kinetic + potential;/    return kinetic + potentail;/' src/body.cpp
    # (The compiler through a stand-in that writes the project's files from
    # its folder, as src/body.cpp, not by the scratch folder's whole path.)
    printf '#!/bin/sh\n"$@" 2>"%s/cc.err"; s=$?\nsed "s|%s/||g" "%s/cc.err" >&2\nexit $s\n' "$work" "$demo" "$work" >"$work/cc"
    chmod +x "$work/cc"
    cmake -S "$demo" -B "$demo/build" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="-Wall -Wextra" -DCMAKE_CXX_COMPILER_LAUNCHER="$work/cc" >/dev/null
    shot build "folder:$demo;open:$demo/src/body.cpp;buildsettle;buildrun:Build;buildwait;frame;text::30;key:Return;text:zz;frame;frame"
    cp "$work/body.cpp" src/body.cpp
    rm -rf "$demo/build"
fi

# A small Python project beside the demo, with its own .venv (pytest and
# matplotlib, by uv), for the Tests and the Python shots.
kepler="$HOME/kepler"
if want tests || want python; then
    mkdir -p "$kepler/tests"
    cat >"$kepler/kepler.py" <<'PY'
"""Kepler's laws for a body going round the sun, in astronomical units and years."""
import math


def period(a):
    """The time an orbit of semi-major axis a takes, in years."""
    return a ** 1.5


def speed(a, r):
    """How fast it goes at r from the sun (vis-viva), in AU a year."""
    return 2 * math.pi * math.sqrt(2 / r - 1 / a)


def escape_speed(r):
    """How fast it has to go at r to leave for good, in AU a year."""
    return 2 * math.pi * math.sqrt(2) / r


def position(a, e, t):
    """Where it is t years after it was closest to the sun."""
    mean = 2 * math.pi * t / period(a)
    E = mean if e < 0.8 else math.pi
    for _ in range(20):  # (Kepler's equation, by Newton's method)
        E -= (E - e * math.sin(E) - mean) / (1 - e * math.cos(E))
    return a * (math.cos(E) - e), a * math.sqrt(1 - e * e) * math.sin(E)
PY
    cat >"$kepler/tests/test_kepler.py" <<'PY'
import math

import pytest

from kepler import escape_speed, period, position, speed


def test_a_year_at_one_au():
    assert period(1) == 1


def test_escape_speed():
    for r in (1, 4, 9):
        assert escape_speed(r) == pytest.approx(math.sqrt(2) * speed(r, r))


@pytest.mark.parametrize("a, years", [(0.387, 0.2408), (1.524, 1.881), (5.203, 11.86), (30.07, 164.8)])
def test_the_planets_years(a, years):
    assert period(a) == pytest.approx(years, rel=1e-3)


def test_a_circle_at_one_au():
    assert speed(1, 1) == pytest.approx(2 * math.pi)


def test_fastest_when_closest():
    a, e = 17.8, 0.967  # (Halley's comet)
    assert speed(a, a * (1 - e)) > speed(a, a * (1 + e))


def test_half_way_round():
    x, y = position(1, 0.5, 0.5)
    assert (x, y) == pytest.approx((-1.5, 0), abs=1e-9)
PY
    cat >"$kepler/orbits.py" <<'PY'
"""The inner planets and Encke's comet, each once round the sun."""
import matplotlib.pyplot as plt
import numpy as np

from kepler import period, position

bodies = {
    "Mercury": (0.387, 0.206),
    "Venus": (0.723, 0.007),
    "Earth": (1.000, 0.017),
    "Mars": (1.524, 0.093),
    "Encke": (2.215, 0.848),
}

fig, ax = plt.subplots()
for name, (a, e) in bodies.items():
    x, y = zip(*(position(a, e, t) for t in np.linspace(0, period(a), 500)))
    ax.plot(x, y, label=name)
ax.plot(0, 0, "o", color="gold", markersize=12, label="Sun")
ax.set_aspect("equal")
ax.set_xlabel("AU")
ax.set_ylabel("AU")
ax.set_title("Once round the sun")
ax.legend(loc="upper right")
plt.show()
PY
    printf '[project]\nname = "kepler"\nversion = "0.1.0"\nrequires-python = ">=3.10"\n\n[tool.pytest.ini_options]\npythonpath = ["."]\n' >"$kepler/pyproject.toml"
    uv venv -q "$kepler/.venv" && VIRTUAL_ENV="$kepler/.venv" uv pip install -q pytest matplotlib
    "$kepler/.venv/bin/python" -c "import matplotlib.pyplot" 2>/dev/null  # (its font cache made now, not said in the console)
    # (Each shot of it from nothing: not what the one before left open.)
    printf "${look}blit.opt.lsp.enabled = false\nblit.opt.editor.restore = false\n" >"$HOME/.config/blit/fresh.lua"
fi

# The Tests tab: the project's tests run, one failing, with what it said.
if want tests; then
    export BLIT_INIT="$HOME/.config/blit/fresh.lua"
    shot tests "folder:$kepler;open:$kepler/tests/test_kepler.py;frame;text::14;key:Return;command:Run the tests;testdump;command:Show Tests;frame;key:Down;wait:6000;frame;frame"
    unset BLIT_INIT
fi

# Python: a script sent to the Python console (the project's .venv's), and
# its figure in the Plots tab.
if want python; then
    export BLIT_INIT="$HOME/.config/blit/fresh.lua"
    shot python "folder:$kepler;open:$kepler/orbits.py;frame;text:ggVG;command:Send the lines to the Python console;plotswait:1;termwait:>>>;key:Escape;text:gg;frame;imagewait;frame;frame"
    unset BLIT_INIT
fi

# MATLAB: a script run from the Build tab's MATLAB tasks, what it printed,
# and its figure in the Plots tab. (No MATLAB runs: tests/fake-matlab.sh
# stands in for it, as the tests have it, printing pendulum.out and leaving
# pendulum.png as the figure: both made here, by matplotlib, from the
# script's own sums.)
if want matlab; then
    p="$HOME/pendulum"
    mkdir -p "$p" "$work/MATLAB/R2026b/bin" "$work/bin"
    cp "$here/../../tests/fake-matlab.sh" "$work/MATLAB/R2026b/bin/matlab"
    chmod +x "$work/MATLAB/R2026b/bin/matlab"
    ln -s "$work/MATLAB/R2026b/bin/matlab" "$work/bin/matlab"
    cat >"$p/pendulum.m" <<'M'
% A damped pendulum, let go at 60 degrees.
g = 9.81;     % m/s^2
L = 1;        % m
c = 0.4;      % damping, 1/s

f = @(t, y) [y(2); -g / L * sin(y(1)) - c * y(2)];
[t, y] = ode45(f, [0 10], [pi / 3; 0]);

swings = sum(diff(sign(y(:, 1))) ~= 0);
fprintf("Swings through the bottom: %d\n", swings);
fprintf("Angle after 10 s: %.3f rad\n", y(end, 1));

plot(t, y(:, 1), "LineWidth", 1.5)
hold on
plot(t, pi / 3 * exp(-c / 2 * t), "--")
hold off
grid on
xlabel("t (s)")
ylabel("\theta (rad)")
legend("\theta", "envelope")
title("A damped pendulum")
M
    printf 'function plan = buildfile\nplan = buildplan(localfunctions);\nplan("test") = matlab.buildtool.tasks.TestTask;\nplan.DefaultTasks = "test";\nend\n' >"$p/buildfile.m"
    uv run -q --no-project --with matplotlib python - "$p" <<'PY'
import math, sys
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
p = sys.argv[1]
g, L, c, h = 9.81, 1.0, 0.4, 0.001
f = lambda y: (y[1], -g / L * math.sin(y[0]) - c * y[1])
t, y, ts, th = 0.0, (math.pi / 3, 0.0), [0.0], [math.pi / 3]
while t < 10 - 1e-9:  # (Runge-Kutta, as ode45 would come to)
    k1 = f(y); k2 = f((y[0] + h / 2 * k1[0], y[1] + h / 2 * k1[1])); k3 = f((y[0] + h / 2 * k2[0], y[1] + h / 2 * k2[1])); k4 = f((y[0] + h * k3[0], y[1] + h * k3[1]))
    y = (y[0] + h / 6 * (k1[0] + 2 * k2[0] + 2 * k3[0] + k4[0]), y[1] + h / 6 * (k1[1] + 2 * k2[1] + 2 * k3[1] + k4[1]))
    t += h
    ts.append(t); th.append(y[0])
swings = sum(1 for a, b in zip(th, th[1:]) if (a > 0) != (b > 0))
open(p + "/pendulum.out", "w").write("Swings through the bottom: %d\nAngle after 10 s: %.3f rad\n" % (swings, th[-1]))
plt.rcParams.update({"font.size": 11, "axes.edgecolor": "#262626", "axes.linewidth": 0.6, "xtick.color": "#262626", "ytick.color": "#262626"})
fig, ax = plt.subplots(figsize=(7, 5.25), dpi=240)  # (MATLAB's own look: its colours, its grid, a box)
ax.plot(ts, th, color="#0072BD", linewidth=1.5, label=r"$\theta$")
ax.plot(ts, [math.pi / 3 * math.exp(-c / 2 * s) for s in ts], "--", color="#D95319", linewidth=0.8, label="envelope")
ax.grid(True, color="#262626", alpha=0.15, linewidth=0.5)
ax.set_xlim(0, 10)
ax.set_xlabel("t (s)")
ax.set_ylabel(r"$\theta$ (rad)")
ax.set_title("A damped pendulum", fontweight="bold")
ax.legend(loc="upper right", edgecolor="#262626", fancybox=False)
fig.savefig(p + "/pendulum.png")
PY
    PATH="$work/bin:$PATH" BLIT_MATLAB_SESSION=0
    export PATH BLIT_MATLAB_SESSION
    shot matlab "folder:$p;open:$p/pendulum.m;buildpanel;buildsettle;frame;buildrun:Run the file;buildwait;plotswait:1;frame;imagewait;frame;frame"
    PATH=${PATH#"$work/bin:"}
    unset BLIT_MATLAB_SESSION
fi

# The GPU code of a HIP file, beside it: each kernel's registers and memory
# after its heading, and where its PC samples fell, by instruction.
if want isa; then
    k="$HOME/kernels"
    mkdir -p "$k/build" "$work/bin"
    sed -n 9,21p "$here/../../tests/gpu/isa/kernels.hip" | sed -e 's/__builtin_amdgcn_workitem_id_x() + __builtin_amdgcn_workgroup_id_x() \* 256/blockIdx.x * blockDim.x + threadIdx.x/' \
        -e 's/__builtin_amdgcn_workitem_id_x()/threadIdx.x/' -e 's/__builtin_amdgcn_s_barrier()/__syncthreads()/' >"$work/body.hip"
    printf '%s\n' "// saxpy, and a sum through shared memory." "#include <hip/hip_runtime.h>" "" \
        "// saxpy<<<(n + 255) / 256, 256>>>(n, a, x, y)" "// One thread per element, the grid over all n." "" "" "" >"$k/kernels.hip"
    cat "$work/body.hip" >>"$k/kernels.hip"
    # (A stand-in hipcc: the assembly clang 18 made of these kernels, and its remarks.)
    printf '#!/bin/sh\nexec python3 %s "$@"\n' "$here/../../tests/gpu/fake-hipcc.py" >"$work/bin/hipcc"
    chmod +x "$work/bin/hipcc"
    printf '[{"directory": "%s", "command": "hipcc -x hip --offload-arch=gfx942 -O2 -c kernels.hip -o build/kernels.o", "file": "kernels.hip"}]\n' "$k" >"$k/build/compile_commands.json"
    sed "s|@DIR@|$k|g" "$here/../../tests/gpu/isa/samples.csv" >"$k/run_pc_sampling_stochastic.csv"
    path=$PATH
    export PATH="$work/bin:$PATH"
    shot isa "workdir:$k;profopen:$k/run_pc_sampling_stochastic.csv;open:$k/kernels.hip;command:Show the assembly beside the file;isadump;settle;click:556,400;drag:430,400;release;command:Go to the split on the right;vim:gg;key:];key:s;wait:4000;frame;frame" "$k/kernels.hip"
    export PATH=$path
fi

# rocprof-compute's analysis of a run (an MI300X's), as its report: the
# kernels with each one's share of the time, and its roofline.
if want compute; then
    mkdir -p "$HOME/kernels"
    python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import compute; compute.make_analysis(sys.argv[2])' \
        "$here/../../tests/drive" "$HOME/kernels/rocprof_compute_vadd.db"
    shot compute "tablewait;frame;key:j;tablewait;key:4;frame;tablewait;frame;tablewait;frame;frame" "$HOME/kernels/rocprof_compute_vadd.db"
fi

# A folder on another machine (ssh://lab/...): its files in the side panel,
# one open, and a terminal there along the bottom. (tests/fake-ssh.sh stands
# in for ssh: what blit asks of "lab" is run here, in a home of its own.)
if want remote; then
    lab="$work/lab"
    mkdir -p "$lab/kernels/src" "$HOME/.ssh"
    printf 'Host lab\n    HostName gpu.example.com\n' >"$HOME/.ssh/config"
    printf '%s\n' '#include <hip/hip_runtime.h>' '' '__global__ void saxpy(int n, float a, const float* x, float* y) {' \
        '    int i = blockIdx.x * blockDim.x + threadIdx.x;' '    if (i < n) y[i] = a * x[i] + y[i];' '}' >"$lab/kernels/src/saxpy.hip"
    printf '%s\n' '#include <hip/hip_runtime.h>' '' '__global__ void reduce_sum(const float* x, float* out, int n) {' \
        '    __shared__ float part[256];' '    int i = blockIdx.x * blockDim.x + threadIdx.x;' '    part[threadIdx.x] = i < n ? x[i] : 0.0f;' \
        '    __syncthreads();' '    for (int s = blockDim.x / 2; s > 0; s /= 2) {' '        if (threadIdx.x < s) part[threadIdx.x] += part[threadIdx.x + s];' \
        '        __syncthreads();' '    }' '    if (threadIdx.x == 0) atomicAdd(out, part[0]);' '}' >"$lab/kernels/src/reduce.hip"
    printf '%s\n' '"""Times the kernels over sizes from 1 K to 64 M elements."""' 'import subprocess' 'import sys' '' \
        'SIZES = [1 << k for k in range(10, 27, 2)]' '' '' 'def run(kernel, n):' \
        '    out = subprocess.run(["./build/bench", kernel, str(n)], capture_output=True, text=True, check=True)' \
        '    return float(out.stdout.split()[-1])' '' '' 'if __name__ == "__main__":' \
        '    for kernel in sys.argv[1:] or ["saxpy", "reduce_sum"]:' '        for n in SIZES:' \
        '            print(f"{kernel:12} {n:>10} {run(kernel, n):8.3f} ms")' >"$lab/kernels/bench.py"
    printf '%s\n' '// Runs one kernel over n elements and prints its time in ms.' '#include <hip/hip_runtime.h>' '' 'int main(int argc, char** argv);' >"$lab/kernels/src/bench.cpp"
    printf 'build/\n__pycache__/\n' >"$lab/kernels/.gitignore"
    printf '# kernels\n\nHIP kernels and their benchmarks, for an MI300X.\n' >"$lab/kernels/README.md"
    printf 'cmake_minimum_required(VERSION 3.21)\nproject(kernels LANGUAGES CXX HIP)\nadd_executable(bench src/bench.cpp src/saxpy.hip src/reduce.hip)\n' >"$lab/kernels/CMakeLists.txt"
    export BLIT_SSH="$here/../../tests/fake-ssh.sh" BLIT_FAKE_HOME="$lab" BLIT_TERM_SHELL="exec env BASH_SILENCE_DEPRECATION_WARNING=1 PS1='lab:\\w \$ ' /bin/sh -i"
    shot remote "remotewait;frame;panel;open:ssh://lab$lab/kernels/src/reduce.hip;remotewait;frame;command:Show or hide the terminal;termwait:kernels \$;wait:800;text:grep -n __global__ src/*.hip && wc -l bench.py;key:Return;termwait:bench.py;click:540,214;release;wait:500;frame;frame" "ssh://lab$lab/kernels"
    unset BLIT_SSH BLIT_FAKE_HOME BLIT_TERM_SHELL
fi

# rocprofv3's trace of a run (its rocpd database) in the Trace tab: the
# HIP calls, the steps' markers, the kernels on the GPU's queue and the
# copies, a dispatch chosen and its fields read out under them.
if want gputrace; then
    mkdir -p "$HOME/kernels"
    # (A run's trace as rocprofv3 writes one, made here: six steps of saxpy
    # and reduce_sum on an MI300X, the next batch copied in meanwhile.)
    python3 - "$HOME/kernels/bench_results.db" "$HOME/kernels/bench.cpp" <<'PY'
import sqlite3, sys, json, random
random.seed(7)
db = sqlite3.connect(sys.argv[1])
for q in (
    "CREATE TABLE rocpd_metadata (id INTEGER PRIMARY KEY, tag TEXT, value TEXT)",
    "INSERT INTO rocpd_metadata VALUES (1, 'schema_version', '3.0.4')",
    "CREATE TABLE processes (pid INTEGER, command TEXT, hostname TEXT, start INTEGER)",
    "CREATE TABLE rocpd_info_agent (type TEXT, absolute_index INTEGER, name TEXT, product_name TEXT)",
    "INSERT INTO rocpd_info_agent VALUES ('GPU', 1, 'gfx942', 'AMD Instinct MI300X')",
    "CREATE TABLE regions (category TEXT, name TEXT, pid INTEGER, tid INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, line_info JSON)",
    "CREATE TABLE kernels (name TEXT, agent_abs_index INTEGER, queue TEXT, queue_id INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, grid_x INTEGER, grid_y INTEGER, grid_z INTEGER, workgroup_x INTEGER, workgroup_y INTEGER, workgroup_z INTEGER, lds_size INTEGER, scratch_size INTEGER, dispatch_id INTEGER)",
    "CREATE TABLE memory_copies (name TEXT, start INTEGER, \"end\" INTEGER, stack_id INTEGER, size INTEGER, src_device TEXT, dst_device TEXT)",
):
    db.execute(q)
pid, tid = 41207, 41207
db.execute("INSERT INTO processes VALUES (?, ?, 'lab', 0)", (pid, "./build/bench saxpy reduce_sum 16777216"))
t = 1_000_000
stack = [0]
def region(cat, name, t0, t1, th=tid, line=None):
    stack[0] += 1
    where = json.dumps({"file": sys.argv[2], "line": line}) if line else None
    db.execute("INSERT INTO regions VALUES (?, ?, ?, ?, ?, ?, ?, ?)", (cat, name, pid, th, t0, t1, stack[0], where))
    return stack[0]
disp = [0]
def kernel(name, t0, dur, grid, wg=256, lds=0, sid=0, q="Queue 1"):
    disp[0] += 1
    db.execute("INSERT INTO kernels VALUES (?, 1, ?, 1, ?, ?, ?, ?, 1, 1, ?, 1, 1, ?, 0, ?)", (name, q, t0, t0 + dur, sid, grid, wg, lds, disp[0]))
def copy(name, t0, dur, size, sid, src, dst):
    db.execute("INSERT INTO memory_copies VALUES (?, ?, ?, ?, ?, ?, ?)", (name, t0, t0 + dur, sid, size, src, dst))
n = 16777216
# Set up: malloc, copies in.
region("HIP_RUNTIME_API", "hipMalloc", t, t + 40_000); t += 45_000
region("HIP_RUNTIME_API", "hipMalloc", t, t + 30_000); t += 35_000
region("HIP_RUNTIME_API", "hipMalloc", t, t + 6_000); t += 10_000
for _ in range(2):
    s = region("HIP_RUNTIME_API", "hipMemcpy", t, t + 180_000)
    copy("MEMORY_COPY_HOST_TO_DEVICE", t + 8_000, 165_000, n * 4, s, "CPU 0", "GPU 1")
    t += 190_000
gpu_free = t
for step in range(6):
    m0 = t
    if step < 5:  # (the next batch in, on a thread of its own, while this one runs)
        s = region("HIP_RUNTIME_API", "hipMemcpyAsync", t + 3_000, t + 24_000, th=41213, line=31)
        copy("MEMORY_COPY_HOST_TO_DEVICE", t + 20_000, 95_000, n * 2, s, "CPU 0", "GPU 1")
    for kname, dur, lds, line in (("saxpy(int, float, float const*, float*)", 52_000, 0, 24), ("reduce_sum(float const*, float*, int)", 88_000, 1024, 25)):
        s = region("HIP_RUNTIME_API", "hipLaunchKernel", t, t + 7_000 + random.randint(0, 3000), line=line)
        start = max(gpu_free, t + 12_000)
        kernel(kname, start, dur + random.randint(-4000, 4000), n, lds=lds, sid=s)
        gpu_free = start + dur + 4_000
        t += 14_000
    s = region("HIP_RUNTIME_API", "hipMemcpyAsync", t, t + 5_000)
    copy("MEMORY_COPY_DEVICE_TO_HOST", gpu_free + 2_000, 6_000, 4, s, "GPU 1", "CPU 0")
    gpu_free += 10_000
    t += 7_000
    w0 = t
    region("HIP_RUNTIME_API", "hipStreamSynchronize", t, max(gpu_free, t + 2_000))
    t = max(gpu_free, t + 2_000) + 6_000
    region("MARKER_CORE_RANGE_API", "step %d" % step, m0, t)
s = region("HIP_RUNTIME_API", "hipMemcpy", t, t + 175_000)
copy("MEMORY_COPY_DEVICE_TO_HOST", t + 6_000, 160_000, n * 4, s, "GPU 1", "CPU 0")
t += 185_000
for _ in range(3):
    region("HIP_RUNTIME_API", "hipFree", t, t + 12_000); t += 14_000
db.commit()
PY
    shot gputrace "workdir:$HOME/kernels;frame;command:Open a trace…;key:ctrl+U;text:$HOME/kernels/bench_results.db;key:Return;tracewait;frame;key:w;key:w;key:w;key:w;key:w;key:w;key:w;key:w;key:w;key:f;key:z;key:-;key:-;key:-;key:shift+K;frame;wait:500;frame;frame"
fi


# Waves: a simulation's dump of a counter, its bus opened into its bits and
# given a colour, two markers and the time from each to the cursor.
if want waves; then
    mkdir -p "$HOME/counter"
    cp "$here/../../tests/wave/icarus.vcd" "$here/../../tests/wave/make/counter.sv" "$HOME/counter/"
    (cd "$HOME/counter" && shot waves "workdir:$HOME/counter;open:$HOME/counter/icarus.vcd;frame;wavewait;key:=;key:=;key:=;key:j;key:j;key:j;key:j;key:c;text:keyword;findwait;key:Return;key:Return;key:n;key:n;key:m;key:a;key:n;key:n;key:n;key:n;key:n;key:m;key:b;key:n;key:n;frame;wavewait;frame;frame")
fi

# A protocol decoder: a UART line in a simulation's dump decoded into its
# bytes, a row under the signal, a box a byte.
if want decoder; then
    mkdir -p "$HOME/uart"
    python3 - "$HOME/uart/uart.vcd" <<'EOF'
import sys
out = ["$timescale 1ns $end", "$scope module tb $end", "$var wire 1 ! tx $end", "$var wire 1 \" busy $end",
       "$var wire 8 # data [7:0] $end", "$upscope $end", "$enddefinitions $end", "#0", "1!", "0\"", "b0 #"]
t = 2000
for ch in b"Hi, blit!\n":
    out += ["#%d" % (t - 500), "b{:b} #".format(ch), "1\""]
    for b in [0] + [(ch >> k) & 1 for k in range(8)] + [1]:
        out += ["#%d" % t, "%d!" % b]
        t += 1000
    out += ["#%d" % t, "0\""]
    t += 2000
out += ["#%d" % t, "1!"]
open(sys.argv[1], "w").write("\n".join(out) + "\n")
EOF
    (cd "$HOME/uart" && shot decoder "workdir:$HOME/uart;open:$HOME/uart/uart.vcd;frame;wavewait;command:Waves: decode a protocol…;findwait;text:UART;findwait;key:Return;text:uart rx=tb.tx baud=1M;key:Return;settle;frame;wavewait;frame;frame")
fi

# A UART receiver's schematic, made by yosys: its registers, muxes and the
# logic between them, one of them chosen.
if want schematic && command -v yosys >/dev/null; then
    mkdir -p "$HOME/uart"
    cat >"$HOME/uart/uart_rx.sv" <<'EOF'
module uart_rx (input logic clk, input logic rst, input logic rx, output logic [7:0] data, output logic valid);
    typedef enum logic [1:0] {IDLE, START, BITS, STOP} state_t;
    state_t state, next;
    logic [2:0] n;
    logic [7:0] shift;
    always_ff @(posedge clk) begin
        if (rst) state <= IDLE;
        else state <= next;
    end
    always_comb begin
        next = state;
        case (state)
            IDLE:  if (!rx) next = START;
            START: next = BITS;
            BITS:  if (n == 3'd7) next = STOP;
            STOP:  next = IDLE;
        endcase
    end
    always_ff @(posedge clk) begin
        if (state == BITS) begin
            shift <= {rx, shift[7:1]};
            n <= n + 1'b1;
        end else n <= '0;
    end
    assign data = shift;
    assign valid = state == STOP;
endmodule
EOF
    echo uart_rx.sv >"$HOME/uart/files.f"
    (cd "$HOME/uart" && shot schematic "workdir:$HOME/uart;command:Show the schematic;schematicwait;frame;schematicwait;key:l;key:l;key:l;schematicwait;frame;wait:6500;frame;frame" "$HOME/uart/uart_rx.sv")
fi

# VHDL: a UART transmitter, coloured by its grammar, and its outline (the
# entity, the architecture, its signals and processes) from vhdl_ls.
# (Needs the grammar: blit --install-grammar vhdl.)
if want vhdl && [ -f "$HOME/.local/share/blit/parsers/vhdl.so" ]; then
    mkdir -p "$HOME/uartv"
    cat >"$HOME/uartv/uart_tx.vhd" <<'EOF'
-- A UART transmitter: 8N1, a bit each CLKS_PER_BIT clocks.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity uart_tx is
    generic (CLKS_PER_BIT : positive := 868);  -- 100 MHz / 115200
    port (
        clk   : in  std_logic;
        rst   : in  std_logic;
        start : in  std_logic;
        data  : in  std_logic_vector(7 downto 0);
        tx    : out std_logic;
        busy  : out std_logic
    );
end entity uart_tx;

architecture rtl of uart_tx is
    type state_t is (IDLE, START_BIT, DATA_BITS, STOP_BIT);
    signal state : state_t := IDLE;
    signal ticks : natural range 0 to CLKS_PER_BIT - 1 := 0;
    signal index : natural range 0 to 7 := 0;
    signal shift : std_logic_vector(7 downto 0) := (others => '0');

    function bit_done(n : natural) return boolean is
    begin
        return n = CLKS_PER_BIT - 1;
    end function;
begin
    fsm : process (clk)
    begin
        if rising_edge(clk) then
            if rst = '1' then
                state <= IDLE;
                ticks <= 0;
            else
                case state is
                    when IDLE =>
                        if start = '1' then
                            shift <= data;
                            state <= START_BIT;
                        end if;
                    when START_BIT =>
                        if bit_done(ticks) then
                            ticks <= 0;
                            index <= 0;
                            state <= DATA_BITS;
                        else
                            ticks <= ticks + 1;
                        end if;
                    when DATA_BITS =>
                        if bit_done(ticks) then
                            ticks <= 0;
                            if index = 7 then
                                state <= STOP_BIT;
                            else
                                index <= index + 1;
                            end if;
                        else
                            ticks <= ticks + 1;
                        end if;
                    when STOP_BIT =>
                        if bit_done(ticks) then
                            ticks <= 0;
                            state <= IDLE;
                        else
                            ticks <= ticks + 1;
                        end if;
                end case;
            end if;
        end if;
    end process fsm;

    with state select tx <=
        '0'          when START_BIT,
        shift(index) when DATA_BITS,
        '1'          when others;
    busy <= '0' when state = IDLE else '1';
end architecture rtl;
EOF
    # (With vhdl_ls, rust_hdl's server, the outline beside it; without, the colours alone.)
    if command -v vhdl_ls >/dev/null; then
        export BLIT_INIT="$HOME/.config/blit/lsp.lua"
        printf '[libraries]\nuart.files = ["*.vhd"]\n' >"$HOME/uartv/vhdl_ls.toml"
        (cd "$HOME/uartv" && shot vhdl "workdir:$HOME/uartv;open:$HOME/uartv/uart_tx.vhd;ready;lspsettle;wait:1500;vim:32G;command:Dismiss the messages;command:Show the file's outline;wait:1500;frame;frame")
        unset BLIT_INIT
    else
        (cd "$HOME/uartv" && shot vhdl "workdir:$HOME/uartv;open:$HOME/uartv/uart_tx.vhd;frame;vim:32G;frame;frame")
    fi
fi

# FPGA: the worst paths of Vivado's timing report, one opened into its
# hops; the Pins tab: each port's pin, I/O standard and bank from the .xdc,
# what is wrong with them, and the package's balls.
if want fpga; then
    t="$here/../../tests"
    mkdir -p "$HOME/blink" "$BLIT_CACHE_DIR/parts"
    cat >"$HOME/blink/top.sv" <<'EOF'
module top (input wire clk, input wire btn, input wire [1:0] sw, output wire [3:0] led);
    reg [25:0] n = 0;
    always @(posedge clk) n <= n + 26'd1;
    assign led = {sw, btn, n[25]};
endmodule
EOF
    cat >"$HOME/blink/top.xdc" <<'EOF'
## Basys 3
set_property PACKAGE_PIN W5 [get_ports clk]
set_property IOSTANDARD LVCMOS33 [get_ports clk]
set_property -dict { PACKAGE_PIN U16   IOSTANDARD LVCMOS33 } [get_ports {led[0]}]
set_property -dict { PACKAGE_PIN E19   IOSTANDARD LVCMOS18 } [get_ports {led[1]}]
set_property PACKAGE_PIN U16 [get_ports {led[2]}]
set_property IOSTANDARD LVCMOS33 [get_ports {sw[*]}]
set_property PACKAGE_PIN V17 [get_ports {sw[0]}]
set_property PACKAGE_PIN W4 [get_ports btn]
create_clock -period 10.000 -name sys_clk [get_ports clk]
EOF
    sed -e 's/archlinux running/lab running/' -e 's/: blink$/: top/' "$t/reports/timing.rpt" >"$HOME/blink/timing.rpt"
    echo top.sv >"$HOME/blink/files.f"
    printf 'read_xdc top.xdc\nsynth_design -top top -part xc7a35tcpg236-1\n' >"$HOME/blink/build.tcl"
    printf 'pin,bank,site,tile,pin_function\nA1,,,,GND\nA2,15,IOB_X0Y1,LIOB33_X0Y1,IO_L1P_T0_15\nE19,14,,,IO_L3N_T0_DQS_EMCCLK_14\nU16,14,,,IO_L23N_T3_A02_D18_14\nV17,14,,,IO_L19N_T3_A09_D25_VREF_14\nW4,34,,,VCCO_34\nW5,34,,,IO_L12P_T1_MRCC_34\n' >"$BLIT_CACHE_DIR/parts/xc7a35tcpg236-1.csv"
    (cd "$HOME/blink" && shot fpga "workdir:$HOME/blink;frame;key:cmd+\\;text:top.sv;findwait;key:Return;frame;command:Show the pins;frame;command:Go to the split on the left;open:$HOME/blink/timing.rpt;frame;command:Show the timing paths;frame;vim:2G;key:Return;frame;frame;frame" "$HOME/blink/top.xdc")
fi

# An STM32CubeMX project: its pins in the package's order, what each is
# assigned and its label (PA5 just made an output, LD2), the package drawn.
if want ioc; then
    mkdir -p "$HOME/blinky"
    cp "$here/../../tests/stm32/blinky.ioc" "$HOME/blinky/"
    export BLIT_STM32_PIN_DATA="$here/../../tests/stm32"
    (cd "$HOME/blinky" && shot ioc "workdir:$HOME/blinky;open:$HOME/blinky/blinky.ioc;iocwait:Pins;command:Go to the next tab;command:Move the tab to the split on the right;frame;iocwait:Pins;command:Go to the split on the left;command:Go to the previous tab;command:Close the tab;frame;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;key:Return;iocwait:8 of 37;key:l;findwait;text:LD2;key:Return;iocwait:LD2;frame;frame")
    unset BLIT_STM32_PIN_DATA
fi

# A KiCad schematic checked against the CubeMX project's pins: each pin the
# .ioc assigns or the schematic wires, and those that disagree (tests/kicad's
# project: two sheets, an STM32F103C8; read from its files, no kicad-cli).
if want kicad; then
    mkdir -p "$HOME/sensor"
    for f in board.kicad_pro board.kicad_sch sensor.kicad_sch board.ioc; do cp "$here/../../tests/kicad/$f" "$HOME/sensor/"; done
    (cd "$HOME/sensor" && shot kicad "workdir:$HOME/sensor;frame;command:Check the schematic against the CubeMX pins (KiCad);settle;command:Close the other splits;frame;mdpreview;mdwait;frame;command:Go to the split on the right;command:Close the other splits;command:Go to the previous tab;wait:6000;frame;frame")
fi

# Where the bytes are: a Cortex-M firmware's ELF and its linker map as a
# tree (region, section, object, symbol) and a treemap of what is open.
gcc_arm=$(command -v arm-none-eabi-gcc || ls -d "$real"/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc 2>/dev/null | tail -1 || true)
if want sizes && [ -n "$gcc_arm" ]; then
    m="$HOME/motor"
    mkdir -p "$m/.blit"
    cp "$here/../../tests/elf/motor.c" "$here/../../tests/elf/motor.h" "$here/../../tests/elf/ring.c" "$m/"
    cat >"$m/main.c" <<'EOF'
// A motor controller's firmware: a PID loop, a log line over the UART.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "motor.h"

void ring_put(volatile int *slot, int v);

const unsigned char font[96 * 8] = {0x3c, 0x66, 0x6e, 0x76, 0x66, 0x3c};
const short sine[512] = {0, 402, 804, 1205, 1606, 2006, 2404, 2801};
static char line[160];
static int log_ring[128];
static float samples[256];
int speed = 1200;

int main(void)
{
    for (int i = 0; i < 256; ++i)
        samples[i] = sqrtf((float)i) * sine[i * 2];
    motor_run(speed / 100);
    snprintf(line, sizeof line, "speed %d rpm, %d samples, %s", speed, 256, "ok");
    ring_put(&log_ring[strlen(line) & 127], font[speed & 767]);
    return (int)samples[speed & 255];
}

void Reset_Handler(void) { main(); for (;;) {} }
void _exit(int c) { for (;;) (void)c; }
void *_sbrk(int n) { (void)n; return (void *)-1; }
EOF
    cat >"$m/motor.ld" <<'EOF'
MEMORY {
  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 1024K
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
ENTRY(Reset_Handler)
SECTIONS {
  .text : { *(.text*) *(.rodata*) } > FLASH
  .data : { *(.data*) } > RAM AT > FLASH
  .bss (NOLOAD) : { *(.bss*) *(COMMON) end = .; } > RAM
}
EOF
    printf '{ "configurations": [ { "name": "motor", "program": "motor.elf", "board": { "chip": "STM32F407VG" } } ] }\n' >"$m/.blit/run.json"
    f="-mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -g -ffunction-sections -fdata-sections --specs=nano.specs"
    (cd "$m" && for c in main motor ring; do "$gcc_arm" $f -Os -c -o $c.o $c.c || exit 1; done &&
        "$gcc_arm" $f -nostartfiles -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-Map=motor.map -T motor.ld -o motor.elf main.o motor.o ring.o -lm) &&
        (cd "$m" && shot sizes "workdir:$m;command:Show where the bytes are;buildsettle;settle;frame;key:ctrl+Home;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;settle;frame;frame" "$m/main.c")
fi

# A board stopped in a fault handler (QEMU's Cortex-M3): the Debug tab's
# Fault section, and the fault report: the status registers decoded, the
# stacked frame and the line that faulted.
if want fault && [ -n "$gcc_arm" ] && command -v qemu-system-arm >/dev/null && command -v arm-none-eabi-gdb >/dev/null; then
    m="$HOME/fault"
    mkdir -p "$m/.blit"
    cp "$here/../../tests/faults/cm.c" "$m/"
    printf '{ "configurations": [ { "name": "fault", "program": "fault.elf", "board": { "chip": "mps2-an385", "debug": { "preset": "qemu", "gdb": "arm-none-eabi-gdb" } } } ] }\n' >"$m/.blit/run.json"
    (cd "$m" && "$gcc_arm" -mcpu=cortex-m3 -mthumb -g -O0 -nostdlib -Wl,--no-warn-rwx-segments -T "$here/../../tests/boards/cm.ld" -DMODE=3 -o fault.elf cm.c) &&
        (cd "$m" && shot fault "workdir:$m;buildsettle;key:F5;debugwait:stopped;key:F5;debugwait:answers;wait:1500;key:F6;debugwait:stopped;debugpanel;debugpick:fault;frame;debugfaultline:PC;key:Return;debugwait:answers;frame;command:Go to the next tab;command:Move the tab to the split below;frame;command:Go to the split above;command:Go to the previous tab;vim:zz;frame;frame;frame" "$m/cm.c")
    pkill -f "$m/" || true
fi

# HDL: a SystemVerilog design and its test bench, the simulation run from the
# Build tab (Icarus Verilog), its dump opening as waves beside the run.
if want hdlsim && command -v iverilog >/dev/null; then
    p="$HOME/pwm"
    mkdir -p "$p/.blit"
    cat >"$p/pwm.sv" <<'SV'
// A PWM with a duty cycle out of 256, for an LED's brightness.
module pwm #(parameter int W = 8) (
    input  logic         clk,
    input  logic         rst,
    input  logic [W-1:0] duty,
    output logic         out,
    output logic         wrap
);
    logic [W-1:0] count;
    always_ff @(posedge clk)
        if (rst) count <= '0;
        else count <= count + 1'b1;
    assign out = count < duty;
    assign wrap = &count;
endmodule
SV
    cat >"$p/tb_pwm.sv" <<'SV'
`timescale 1ns/1ps
module tb_pwm;
    logic clk = 0, rst = 1;
    logic [7:0] duty = 8'd64;
    logic out, wrap;

    pwm #(.W(8)) dut (.clk(clk), .rst(rst), .duty(duty), .out(out), .wrap(wrap));

    always #5 clk = ~clk;  // 100 MHz

    initial begin
        $dumpfile("pwm.vcd");
        $dumpvars(0, tb_pwm);
        #20 rst = 0;
        repeat (2) @(posedge wrap);
        duty = 8'd192;
        repeat (2) @(posedge wrap);
        $finish;
    end
endmodule
SV
    printf '{ "tasks": [\n  { "label": "Simulate", "command": "iverilog -g2012 -o tb.vvp pwm.sv tb_pwm.sv && vvp -n tb.vvp" }\n] }\n' >"$p/.blit/tasks.json"
    (cd "$p" && film hdlsim "1|workdir:$p;open:$p/pwm.sv;frame" "1|open:$p/tb_pwm.sv;frame" "1|buildpanel;frame" "0.5|buildrun:Simulate;frame" \
        "1.5|buildwait;simwait;wavewait;frame" "1|command:Show or hide the side panel;wavewait;frame" \
        "0.3|key:j;key:j;key:n;wavewait;frame" "0.3|key:n;key:n;wavewait;frame" "0.8|key:n;key:n;wavewait;frame" \
        "2.5|key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:a;wavewait;frame")
fi

# The Inspector beside an FPGA design's top: its ports, each with the pin
# the constraints put it on and what the Basys 3 board wires there.
if want inspector; then
    p="$HOME/echo"
    mkdir -p "$p"
    cat >"$p/echo_top.sv" <<'SV'
// A UART echo for the Basys 3: what comes in on RsRx goes back out on
// RsTx, a LED lit for each byte each way.
module echo_top #(parameter int BAUD = 115_200) (
    input  logic clk,
    input  logic btnC,
    input  logic RsRx,
    output logic RsTx,
    output logic led_rx,
    output logic led_tx,
    output logic dp
);
    logic [7:0] data;
    logic valid, busy;

    uart_rx #(.CLK_HZ(100_000_000), .BAUD(BAUD)) u_rx (.clk, .rst(btnC), .rx(RsRx), .data, .valid);
    uart_tx #(.CLK_HZ(100_000_000), .BAUD(BAUD)) u_tx (.clk, .rst(btnC), .start(valid), .data, .tx(RsTx), .busy);

    assign led_rx = valid;
    assign led_tx = busy;
    assign dp = 1'b1;
endmodule
SV
    cat >"$p/basys3.xdc" <<'XDC'
## Basys 3: the clock, the centre button, the USB-UART and two LEDs
set_property -dict { PACKAGE_PIN W5  IOSTANDARD LVCMOS33 } [get_ports clk]
create_clock -period 10.000 -name sys_clk [get_ports clk]
set_property -dict { PACKAGE_PIN U18 IOSTANDARD LVCMOS33 } [get_ports btnC]
set_property -dict { PACKAGE_PIN B18 IOSTANDARD LVCMOS33 } [get_ports RsRx]
set_property -dict { PACKAGE_PIN A18 IOSTANDARD LVCMOS33 } [get_ports RsTx]
set_property -dict { PACKAGE_PIN U16 IOSTANDARD LVCMOS33 } [get_ports led_rx]
set_property -dict { PACKAGE_PIN E19 IOSTANDARD LVCMOS33 } [get_ports led_tx]
XDC
    echo echo_top.sv >"$p/files.f"
    (cd "$p" && shot inspector "workdir:$p;frame;buildsettle;key:cmd+\;text:echo_top.sv;findwait;key:Return;frame;command:Show or hide the Inspector;text:/logic RsTx;key:Return;text::noh;key:Return;text:w;frame;wait:500;frame;frame" "$p/basys3.xdc")
fi

# Formal: the .sby file's tasks in the Tests tab, run by SymbiYosys (a
# stand-in writing a real run's output, logs and traces): an assertion
# failed, under its line in the source, its counterexample in the waves.
if want formal; then
    t="$here/../../tests"
    p="$HOME/formal"
    mkdir -p "$p" "$work/bin"
    cp "$t/wave/make/formal/counter.v" "$t/wave/make/formal/counter.sby" "$p/"
    # (The sample without the lines naming the folder it was made in.)
    grep -v -e "Removing directory" -e "] Copy '" "$t/sim/sby.txt" >"$work/sby.txt"
    cat >"$work/bin/sby" <<SH
#!/bin/sh
sh "$t/replay.sh" "$work/sby.txt"
for task in bmc cover; do
    mkdir -p counter_\$task/engine_0
    grep "^SBY .* \\[counter_\$task\\]" "$work/sby.txt" >counter_\$task/logfile.txt
done
echo FAIL >counter_bmc/status
echo PASS >counter_cover/status
cp "$t/wave/sby-bmc.vcd" counter_bmc/engine_0/trace.vcd
cp "$t/wave/sby-cover.vcd" counter_cover/engine_0/trace0.vcd
exit 2
SH
    chmod +x "$work/bin/sby"
    (cd "$p" && export PATH="$work/bin:$PATH" &&
        shot formal "workdir:$p;frame;command:Show Tests;frame;testdump;command:Run the tests;testdump;frame;command:Show Tests;frame;key:Down;key:Down;frame;testdump:rows;command:Show the test's waves;wavewait;frame;command:Move the tab to the split below;wavewait;frame;command:Go to the split above;text::14;key:Return;text:w;frame;wait:4000;frame;frame" "$p/counter.v")
fi

# The ILA: its probes and their triggers, set from the tab and sent to
# Vivado's Tcl session (a stand-in answering as Vivado did, with a Basys 3
# on its cable), then a capture armed, taken and opened at its trigger.
if want ila && command -v tclsh >/dev/null; then
    t="$here/../../tests"
    p="$HOME/ila"
    mkdir -p "$p/rtl" "$p/build" "$work/bin"
    cp "$t/wave/make/ila_top.v" "$p/rtl/"
    echo '{}' >"$p/build/ila_top.ltx"
    echo bits >"$p/build/ila_top.bit"
    python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import hdl; print(hdl.FAKE_VIVADO, end="")' "$t/drive" >"$work/bin/vivado"
    chmod +x "$work/bin/vivado"
    (cd "$p" && export PATH="$work/bin:$PATH" ILA_LOG="$work/ila.log" ILA_CSV="$t/wave/ila_one.csv" &&
        shot ila "workdir:$p;frame;command:Show the ILA;frame;ilawait;frame;key:Right;ilawait;frame;key:Return;frame;text:0x40;key:Return;frame;ilawait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;frame;text:100;key:Return;frame;ilawait;key:r;ilawait;frame;wavewait;command:Move the tab to the split on the right;wavewait;key:=;key:=;key:=;key:=;key:=;key:=;frame;command:Show or hide the terminal;frame;command:Show or hide the terminal;frame;command:Show the ILA;ilawait;wavewait;frame;wavewait;frame;frame" "$p/rtl/ila_top.v")
fi

# An FPGA report: Vivado's utilization read into its sections (the outline)
# and its tables, one opened below it to sort (here by Util%) and filter.
if want fpgareport; then
    p="$HOME/report"
    mkdir -p "$p"
    sed 's/archlinux running/lab running/' "$here/../../tests/reports/util.rpt" >"$p/util.rpt"
    (cd "$p" && shot fpgareport "workdir:$p;frame;right:outline;wait:600;frame;text:/Slice LUTs;key:Return;text::noh;key:Return;key:Return;tablewait;frame;command:Move the tab to the split below;tablewait;frame;key:l;key:l;key:l;key:l;key:l;key:s;key:s;tablewait;key:0;tablewait;frame;command:Go to the split above;text::29;key:Return;text:zt;frame;wait:300;frame;frame" "$p/util.rpt")
fi

# Vivado's Tcl console (a stand-in answering as Vivado's shell, with a
# Basys 3 on its cable): commands typed and their results, a get_ command's
# objects a line each, an error, and a report_ command's tables opened as a
# report above it.
if want tcl && command -v tclsh >/dev/null; then
    t="$here/../../tests"
    p="$HOME/uart-echo"
    mkdir -p "$p" "$work/bin"
    printf 'read_verilog -sv echo_top.sv\nread_xdc basys3.xdc\nsynth_design -top echo_top -part xc7a35tcpg236-1\n' >"$p/build.tcl"
    sed 's/archlinux running/lab running/' "$t/reports/util.rpt" >"$work/util.rpt"
    python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import hdl; print(hdl.FAKE_VIVADO.replace("fconfigure stdout", sys.stdin.read() + "fconfigure stdout"), end="")' "$t/drive" >"$work/bin/vivado" <<'TCL'
proc version {} { return "Vivado v2026.2 (64-bit)\nSW Build 6713330 on Sat Nov 07 07:29:37 UTC 2026" }
proc get_ports {args} { return {RsRx RsTx btnC clk led_rx led_tx} }
proc report_utilization {args} { set f [open $::env(UTIL_RPT)]; puts -nonewline [read $f]; close $f }
TCL
    chmod +x "$work/bin/vivado"
    (cd "$p" && export PATH="$work/bin:$PATH" ILA_LOG="$work/ila.log" UTIL_RPT="$work/util.rpt" &&
        shot tcl "workdir:$p;frame;command:Open the Tcl console…;text:Vivado;key:Return;frame;tclwait;command:Make the split taller;command:Make the split taller;command:Make the split taller;command:Make the split taller;command:Make the split taller;command:Make the split taller;frame;text:version;key:Return;tclwait;text:report_utilization;key:Return;tclwait;frame;text:get_hw_devices;key:Return;tclwait;text:get_property PART [get_hw_devices];key:Return;tclwait;text:get_ports;key:Return;tclwait;text:get_property SPEED [get_hw_devices];key:Return;tclwait;frame;command:Go to the split above;text::28;key:Return;text:zt;key:cmd+alt+Down;frame;wait:500;frame;frame" "$p/build.tcl")
fi


# The Serial monitor: a board on its USB serial port printing its readings,
# and the numbers in its lines plotted as they come.
if want serial; then
    # (The board: tests/fake-serial.py on a pseudo-terminal where a Pico's
    # port would be, its USB device in a stand-in sysfs; told what to print
    # through a fifo, by a feeder started from the script.)
    mkdir -p "$work/dev" "$work/usb/1-3" "$work/usb/1-3:1.0"
    for kv in idVendor=2e8a idProduct=000a bDeviceClass=00 "manufacturer=Raspberry Pi" product=Pico serial=E6614103E7452D2F; do
        echo "${kv#*=}" >"$work/usb/1-3/${kv%%=*}"
    done
    echo 00 >"$work/usb/1-3:1.0/bInterfaceNumber"
    echo "Board CDC" >"$work/usb/1-3:1.0/interface"
    mkfifo "$work/serial.ctl"
    python3 "$here/../../tests/fake-serial.py" "$work/dev" ttyACM0 "$work/serial.heard" "$work/serial.ctl" "$work/usb/1-3:1.0" &
    board=$!
    while [ ! -e "$work/dev/ttyACM0" ]; do sleep 0.1; done
    cat >"$work/feed.py" <<'PY'
import math, sys, time
with open(sys.argv[1], "w") as ctl:
    ctl.write("say \\r\\nboot: weather station v1.2, sensors ok\\r\\n\n")
    ctl.flush()
    for i in range(120):
        t = i / 10
        temp = 21.5 + 1.8 * math.sin(t / 1.7) + 0.15 * math.sin(t * 3.1)
        hum = 41 - 4 * math.sin(t / 1.7 + 0.6) + 0.4 * math.cos(t * 2.3)
        light = 300 + 120 * math.sin(t / 0.9) ** 2
        ctl.write("say temp:%.2f hum:%.1f light:%d\\r\\n\n" % (temp, hum, light))
        ctl.flush()
        time.sleep(0.04)
PY
    export BLIT_USB_ROOT="$work/usb" BLIT_USB_DEV="$work/dev"
    shot serial "serial:$work/dev/ttyACM0;frame;serialstate:open;command:Plot the numbers in the tab's lines;frame;wavewait;frame;click:640,541;drag:640,420;drag:640,330;release;command:Show or hide the serial port's times;frame;lua:os.execute('python3 $work/feed.py $work/serial.ctl &');wait:6000;termwait:light;frame;wavewait;frame;wavewait;frame;frame"
    unset BLIT_USB_ROOT BLIT_USB_DEV
    kill $board
fi

# RTT: a board's channels read through its probe while it runs, its defmt
# logs decoded with the firmware's ELF, a record a line, each at its level.
defmt=$(command -v defmt-print || echo ""$real"/.cargo/bin/defmt-print")
if want rtt && [ -x "$defmt" ]; then
    # (OpenOCD a stand-in that serves the channels as it would, tests/fake-rtt.py,
    # channel 1's bytes the defmt frames tests/rtt/defmt-qemu.elf wrote; defmt-print
    # this machine's, where cargo puts it.)
    motor="$HOME/motor"
    mkdir -p "$motor/.blit" "$motor/src" "$work/rttbin" "$HOME/.cargo/bin"
    cp "$here/../../tests/rtt/defmt-qemu.elf" "$motor/motor.elf"
    # (Its source as it would be for RTT: its own words at the top, defmt-rtt, no
    # semihosting exit; the lines the records name where they were.)
    sed -e '1,4d' -e 's/defmt_semihosting/defmt_rtt/' -e 's/^    cortex_m_semihosting::.*/    cortex_m::asm::wfi();/' "$here/../../tests/rtt/defmt-qemu/src/main.rs" >"$work/main.rs"
    { printf '%s\n' "// The motor controller's start: a log at each level, over RTT, each with" "// a timestamp from a counter (125 us a log)." "// (defmt keeps the strings in the ELF: the board sends only their" "// indexes and the numbers, and the host puts them together.)"; cat "$work/main.rs"; } >"$motor/src/main.rs"
    ln -sf "$defmt" "$HOME/.cargo/bin/defmt-print"
    printf '#!/bin/sh\nexec python3 "%s/../../tests/fake-rtt.py" openocd "$@"\n' "$here" >"$work/rttbin/openocd"
    chmod +x "$work/rttbin/openocd"
    cat >"$motor/.blit/run.json" <<'JSON'
{ "configurations": [ { "name": "motor", "program": "motor.elf", "board": {
    "probe": { "kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e" }, "chip": "STM32F411CEUx",
    "elf": "motor.elf", "debug": "openocd", "rtt": { "port": 19021, "address": "0x20000100" } } } ] }
JSON
    oldpath=$PATH
    export PATH="$work/rttbin:$PATH" FAKE_RTT_FRAMES="$here/../../tests/rtt/defmt-qemu.frames" FAKE_RTT_LINES=8
    shot rtt "folder:$motor;open:$motor/src/main.rs;frame;text::24;key:Return;command:Open the board's RTT;rttwait:records 6;rttwait:RTT 0: Terminal: open;frame;command:Go to the next tab;frame;command:Dismiss the messages;frame;frame"
    export PATH=$oldpath
    unset FAKE_RTT_FRAMES FAKE_RTT_LINES
fi

# SystemView: a FreeRTOS board's recording (.SVDat) as an RTOS timeline:
# each task's runs inside the times it was ready, the interrupts by name,
# idle, the marks and the CPU's load. (The recording tests/drive/trace.py
# codes as SEGGER's target code does: three tasks on an STM32H743.)
if want systemview; then
    mkdir -p "$HOME/h743"
    python3 -c 'import importlib.util, sys; s = importlib.util.spec_from_file_location("trace_fixture", sys.argv[1]); m = importlib.util.module_from_spec(s); s.loader.exec_module(m); open(sys.argv[2], "wb").write(m.sysview_bytes())' \
        "$here/../../tests/drive/trace.py" "$HOME/h743/blinky.SVDat" &&
        (cd "$HOME/h743" && shot systemview "workdir:$HOME/h743;frame;open:$HOME/h743/blinky.SVDat;tracewait;frame;key:j;key:w;key:=;key:=;frame;wait:500;frame;frame")
fi

# ESP-IDF's Kconfig, as menuconfig has it but in a tab: menus opened, a
# choice's options, numbers with their symbols, what was changed marked.
if want kconfig; then
    # (ESP-IDF a stand-in in ~/esp as its installer leaves it; idf.py confserver
    # a stand-in too, as tests/fake-idf/confserver.py is, serving a few of ESP-IDF's
    # own menus, written here with each symbol's default.)
    idf="$HOME/esp/esp-idf" pyenv="$HOME/.espressif/python_env/idf6.1_py3.14_env" hello="$HOME/hello_world"
    mkdir -p "$idf/tools/cmake" "$idf/tools/idf_py_actions" "$pyenv/bin" "$hello/main"
    echo 'set(IDF_VERSION_MAJOR 6)
set(IDF_VERSION_MINOR 1)
set(IDF_VERSION_PATCH 1)' >"$idf/tools/cmake/version.cmake"
    printf "SUPPORTED_TARGETS = ['esp32', 'esp32s3']\nPREVIEW_TARGETS = []\n" >"$idf/tools/idf_py_actions/constants.py"
    printf '[ "$1" = export ] || exit 2\nprintf '"'"'export IDF_PYTHON_ENV_PATH="%s";export PATH="%s/tools:$PATH"\\n'"'"'\n' "$pyenv" "$idf" >"$idf/tools/idf_tools.py"
    printf '#!/bin/sh\nexec sh "$@"\n' >"$pyenv/bin/python"
    printf '#!/bin/sh\n[ "$1" = confserver ] && exec python3 "%s/confserver.py"\necho "idf.py $*"\n' "$work" >"$idf/tools/idf.py"
    chmod +x "$pyenv/bin/python" "$idf/tools/idf.py"
    printf 'cmake_minimum_required(VERSION 3.22)\n\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(hello_world)\n' >"$hello/CMakeLists.txt"
    printf 'CONFIG_IDF_TARGET="esp32s3"\n' >"$hello/sdkconfig"
    printf '#include <stdio.h>\n\nvoid app_main(void) { printf("Hello world!\\n"); }\n' >"$hello/main/hello_world_main.c"
    cat >"$work/kconfig_menus.json" <<'JSON'
[
 {"type": "menu", "id": "serial-flasher-config", "title": "Serial flasher config", "children": [
   {"type": "choice", "id": "serial-flasher-config-flash-spi-mode", "name": "ESPTOOLPY_FLASHMODE", "title": "Flash SPI mode", "help": "Mode the flash chip is flashed in, and the default mode for the bootloader.", "children": [
     {"type": "bool", "id": "ESPTOOLPY_FLASHMODE_QIO", "name": "ESPTOOLPY_FLASHMODE_QIO", "title": "QIO", "default": false, "children": []},
     {"type": "bool", "id": "ESPTOOLPY_FLASHMODE_QOUT", "name": "ESPTOOLPY_FLASHMODE_QOUT", "title": "QOUT", "default": false, "children": []},
     {"type": "bool", "id": "ESPTOOLPY_FLASHMODE_DIO", "name": "ESPTOOLPY_FLASHMODE_DIO", "title": "DIO", "default": true, "children": []},
     {"type": "bool", "id": "ESPTOOLPY_FLASHMODE_DOUT", "name": "ESPTOOLPY_FLASHMODE_DOUT", "title": "DOUT", "default": false, "children": []}]},
   {"type": "choice", "id": "serial-flasher-config-flash-size", "name": "ESPTOOLPY_FLASHSIZE", "title": "Flash size", "help": "SPI flash size, in megabytes.", "children": [
     {"type": "bool", "id": "ESPTOOLPY_FLASHSIZE_2MB", "name": "ESPTOOLPY_FLASHSIZE_2MB", "title": "2 MB", "default": true, "children": []},
     {"type": "bool", "id": "ESPTOOLPY_FLASHSIZE_4MB", "name": "ESPTOOLPY_FLASHSIZE_4MB", "title": "4 MB", "default": false, "children": []},
     {"type": "bool", "id": "ESPTOOLPY_FLASHSIZE_8MB", "name": "ESPTOOLPY_FLASHSIZE_8MB", "title": "8 MB", "default": false, "children": []},
     {"type": "bool", "id": "ESPTOOLPY_FLASHSIZE_16MB", "name": "ESPTOOLPY_FLASHSIZE_16MB", "title": "16 MB", "default": false, "children": []}]},
   {"type": "bool", "id": "ESPTOOLPY_HEADER_FLASHSIZE_UPDATE", "name": "ESPTOOLPY_HEADER_FLASHSIZE_UPDATE", "title": "Detect flash size when flashing bootloader", "default": false, "children": []}]},
 {"type": "menu", "id": "partition-table", "title": "Partition Table", "children": [
   {"type": "choice", "id": "partition-table-partition-table", "name": "PARTITION_TABLE_TYPE", "title": "Partition Table", "help": "The partition table to flash.", "children": [
     {"type": "bool", "id": "PARTITION_TABLE_SINGLE_APP", "name": "PARTITION_TABLE_SINGLE_APP", "title": "Single factory app, no OTA", "default": true, "children": []},
     {"type": "bool", "id": "PARTITION_TABLE_TWO_OTA", "name": "PARTITION_TABLE_TWO_OTA", "title": "Factory app, two OTA definitions", "default": false, "children": []},
     {"type": "bool", "id": "PARTITION_TABLE_CUSTOM", "name": "PARTITION_TABLE_CUSTOM", "title": "Custom partition table CSV", "default": false, "children": []}]},
   {"type": "hex", "id": "PARTITION_TABLE_OFFSET", "name": "PARTITION_TABLE_OFFSET", "title": "Offset of partition table", "default": 32768, "children": []}]},
 {"type": "menu", "id": "component-config", "title": "Component config", "children": [
   {"type": "menu", "id": "component-config-esp-system-settings", "title": "ESP System Settings", "children": [
     {"type": "choice", "id": "component-config-esp-system-settings-cpu-frequency", "name": "ESP_DEFAULT_CPU_FREQ", "title": "CPU frequency", "help": "The CPU's clock at start.", "children": [
       {"type": "bool", "id": "ESP_DEFAULT_CPU_FREQ_MHZ_80", "name": "ESP_DEFAULT_CPU_FREQ_MHZ_80", "title": "80 MHz", "default": false, "children": []},
       {"type": "bool", "id": "ESP_DEFAULT_CPU_FREQ_MHZ_160", "name": "ESP_DEFAULT_CPU_FREQ_MHZ_160", "title": "160 MHz", "default": true, "children": []},
       {"type": "bool", "id": "ESP_DEFAULT_CPU_FREQ_MHZ_240", "name": "ESP_DEFAULT_CPU_FREQ_MHZ_240", "title": "240 MHz", "default": false, "children": []}]},
     {"type": "int", "id": "ESP_CONSOLE_UART_BAUDRATE", "name": "ESP_CONSOLE_UART_BAUDRATE", "title": "UART console baud rate", "range": [1200, 4000000], "default": 115200, "help": "Baud rate of the console.", "children": []},
     {"type": "bool", "id": "ESP_TASK_WDT_EN", "name": "ESP_TASK_WDT_EN", "title": "Enable Task Watchdog Timer", "default": true, "children": [
       {"type": "int", "id": "ESP_TASK_WDT_TIMEOUT_S", "name": "ESP_TASK_WDT_TIMEOUT_S", "title": "Task Watchdog timeout period (seconds)", "range": [1, 60], "default": 5, "depends_on": "ESP_TASK_WDT_EN", "children": []},
       {"type": "bool", "id": "ESP_TASK_WDT_PANIC", "name": "ESP_TASK_WDT_PANIC", "title": "Invoke panic handler on Task Watchdog timeout", "default": false, "depends_on": "ESP_TASK_WDT_EN", "children": []}]}]},
   {"type": "menu", "id": "component-config-freertos", "title": "FreeRTOS", "children": [
     {"type": "int", "id": "FREERTOS_HZ", "name": "FREERTOS_HZ", "title": "configTICK_RATE_HZ", "range": [1, 1000], "default": 100, "children": []},
     {"type": "int", "id": "FREERTOS_IDLE_TASK_STACKSIZE", "name": "FREERTOS_IDLE_TASK_STACKSIZE", "title": "configMINIMAL_STACK_SIZE (Idle task stack size)", "range": [768, 32768], "default": 1536, "children": []},
     {"type": "bool", "id": "FREERTOS_USE_TRACE_FACILITY", "name": "FREERTOS_USE_TRACE_FACILITY", "title": "configUSE_TRACE_FACILITY", "default": false, "children": []}]},
   {"type": "menu", "id": "component-config-log", "title": "Log", "children": [
     {"type": "choice", "id": "component-config-log-default-log-verbosity", "name": "LOG_DEFAULT_LEVEL", "title": "Default log verbosity", "children": [
       {"type": "bool", "id": "LOG_DEFAULT_LEVEL_ERROR", "name": "LOG_DEFAULT_LEVEL_ERROR", "title": "Error", "default": false, "children": []},
       {"type": "bool", "id": "LOG_DEFAULT_LEVEL_WARN", "name": "LOG_DEFAULT_LEVEL_WARN", "title": "Warning", "default": false, "children": []},
       {"type": "bool", "id": "LOG_DEFAULT_LEVEL_INFO", "name": "LOG_DEFAULT_LEVEL_INFO", "title": "Info", "default": true, "children": []},
       {"type": "bool", "id": "LOG_DEFAULT_LEVEL_DEBUG", "name": "LOG_DEFAULT_LEVEL_DEBUG", "title": "Debug", "default": false, "children": []}]},
     {"type": "bool", "id": "LOG_COLORS", "name": "LOG_COLORS", "title": "Use ANSI terminal colors in log output", "default": true, "children": []}]},
   {"type": "menu", "id": "component-config-wi-fi", "title": "Wi-Fi", "children": [
     {"type": "int", "id": "ESP_WIFI_STATIC_RX_BUFFER_NUM", "name": "ESP_WIFI_STATIC_RX_BUFFER_NUM", "title": "Max number of WiFi static RX buffers", "range": [2, 25], "default": 10, "children": []},
     {"type": "bool", "id": "ESP_WIFI_AMPDU_TX_ENABLED", "name": "ESP_WIFI_AMPDU_TX_ENABLED", "title": "WiFi AMPDU TX", "default": true, "children": []}]}]}
]
JSON
    cat >"$work/confserver.py" <<'PY'
# idf.py confserver's stand-in: the menus above, each symbol at its default
# (or sdkconfig's value), a choice's options one on; protocol 3.
import json, os, shutil, sys
menus = os.path.join(os.path.dirname(os.path.abspath(__file__)), "kconfig_menus.json")
print("Executing action: confserver")
os.makedirs("build/config", exist_ok=True)
shutil.copy(menus, "build/config/kconfig_menus.json")
DEFAULTS, RANGES, CHOICE, KEYS = {}, {}, {}, []
def walk(items, choice=None):
    for it in items:
        key = it.get("name") or it["id"]
        KEYS.append(key)
        if "default" in it:
            DEFAULTS[key] = it["default"]
        if it.get("range"):
            RANGES[key] = it["range"]
        if choice:
            CHOICE[key] = choice
        walk(it["children"], [c["name"] for c in it["children"]] if it["type"] == "choice" else None)
walk(json.load(open(menus)))
values = dict(DEFAULTS)
for line in open("sdkconfig"):
    k, _, v = line.strip()[7:].partition("=")
    if k in DEFAULTS:
        d = DEFAULTS[k]
        values[k] = v == "y" if isinstance(d, bool) else int(v, 0) if isinstance(d, int) else v.strip('"')
def state():
    return dict(values), {k: True for k in KEYS}, {k: values[k] == DEFAULTS[k] for k in values}
v, vis, d = state()
print(json.dumps({"version": 3, "values": v, "ranges": RANGES, "visible": vis, "defaults": d}), flush=True)
for line in sys.stdin:
    req = json.loads(line)
    v0, vis0, d0 = state()
    for k, x in (req.get("set") or {}).items():
        if k in CHOICE and x:
            for o in CHOICE[k]:
                values[o] = o == k
        elif k in values:
            values[k] = x
    for k in req.get("reset") or []:
        values[k] = DEFAULTS.get(k, values.get(k))
    v, vis, d = state()
    ch = lambda a, b: {k: b[k] for k in b if a.get(k) != b[k]}
    print(json.dumps({"version": 3, "values": ch(v0, v), "visible": ch(vis0, vis), "defaults": ch(d0, d)}), flush=True)
PY
    shot kconfig "folder:$hello;open:$hello/main/hello_world_main.c;frame;command:Configure the project (Kconfig);kconfigwait:Settings;key:Down;key:Down;key:Return;key:Down;key:Down;key:Tab;key:Down;key:Down;key:Return;kconfigwait:(•) 4 MB;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;key:Down;key:Return;key:Down;key:Tab;key:Down;key:Down;key:Down;key:Return;kconfigwait:(•) 240;key:Down;key:Return;findwait;key:ctrl+u;text:921600;key:Return;kconfigwait:921600;key:Down;key:Tab;key:Down;key:Down;key:Down;key:Return;key:Down;key:Down;key:Down;key:Down;key:Return;key:Down;key:Down;key:Down;key:Return;key:Down;key:Down;frame;frame"
fi

# A PPK2's power trace: the board's current as it sleeps and wakes, with
# the lowest and highest in each sample, and its logic pins under it.
if want power; then
    # (The PPK2 a stand-in for ppk2-api, tests/fake-ppk2's with another board:
    # one that sleeps at a few microamps and wakes every 400 ms to read a
    # sensor and send three packets, D0 high while it is awake, D1 while it
    # sends, D2 while it reads; its port named as a Mac names one.)
    mkdir -p "$work/ppk2/ppk2_api" "$HOME/sensor"
    cp "$here/../../tests/fake-ppk2/ppk2_api/__init__.py" "$work/ppk2/ppk2_api/"
    sed -e '/^    def get_samples/,$d' -e 's/^import time$/import math, time/' -e 's|"/dev/fakeppk2"|"/dev/cu.usbmodemE1A2B3C4D5E62"|' \
        "$here/../../tests/fake-ppk2/ppk2_api/ppk2_api.py" >"$work/ppk2/ppk2_api/ppk2_api.py"
    cat >>"$work/ppk2/ppk2_api/ppk2_api.py" <<'PY'
    def get_samples(self, buf):
        start, k = int.from_bytes(buf[:8], "little"), int.from_bytes(buf[8:16], "little")
        samples, bits = [], []
        for i in range(start, start + k):
            t, n = (i + 30000) % 40000 / 100.0, i // 100  # (ms into each 400 ms; its noise a millisecond's)
            if t < 40:
                uA, b = 2100 + n * 7919 % 300, 5
            elif t < 76 and (t - 40) % 12 < 6:
                uA, b = 8600 + n * 104729 % 900, 3
            elif t < 76:
                uA, b = 1400 + n * 7919 % 200, 1
            else:
                uA, b = 4 + n * 7919 % 5, 0
            samples.append(uA + i * 31 % 7 * (40 if b & 2 else 4 if b else 1))  # (and each sample's own)
            bits.append(b)
        return samples, bits
PY
    printf '#!/bin/sh\nPYTHONPATH="%s/ppk2${PYTHONPATH:+:$PYTHONPATH}" exec python3 "$@"\n' "$work" >"$work/python-ppk2"
    chmod +x "$work/python-ppk2"
    # (The trace kept under ~, as the status bar names it.)
    export BLIT_PPK2_PYTHON="$work/python-ppk2" BLIT_CACHE_DIR="$HOME/.cache/blit"
    shot power "folder:$HOME/sensor;frame;command:Record the board's current with a PPK2…;findwait;key:Return;wait:2200;frame;wavewait;command:Stop recording the PPK2;settle;wait:7000;frame;wavewait;click:645,300;release;frame;wavewait;frame;frame"
    export BLIT_CACHE_DIR="$work/cache"
    unset BLIT_PPK2_PYTHON
fi

# Arm's GNU toolchain, for the firmware shots: on the PATH, else where Arm's
# installer leaves it (unpacked in ~/.local/opt).
armgcc=$(command -v arm-none-eabi-gcc || ls "$real"/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc 2>/dev/null | tail -1)

# FreeRTOS's tasks and queues, read from the board where it stopped: each
# task's state, what it waits on and its stack, and who holds the mutex.
if want rtos && [ -n "$armgcc" ] && command -v qemu-system-arm >/dev/null && command -v arm-none-eabi-gdb >/dev/null; then
    # (The board QEMU's mps2-an385, through gdb; the kernel's lists laid out
    # as FreeRTOS's are by tests/boards/rtos.c, its own words at the top.)
    kern="$HOME/kernel"
    mkdir -p "$kern/.blit"
    { printf '%s\n' "// The kernel's objects as a board left them, for the Kernel tab: four" "// tasks (blink running, uart waiting on rx, logger suspended, IDLE ready)," \
        "// a queue and a mutex blink holds, in FreeRTOS 10's own structures." "//" "// (No scheduler here: main fills the lists in as a running kernel" "// would have, then spins.)"
      sed 1,6d "$here/../../tests/boards/rtos.c"; } >"$kern/rtos.c"
    cp "$here/../../tests/boards/cm.ld" "$kern/"
    (cd "$kern" && "$armgcc" -mcpu=cortex-m3 -mthumb -g -O0 -nostdlib -T cm.ld -o rtos.elf rtos.c)
    printf '{ "configurations": [ { "name": "kernel", "program": "rtos.elf", "board": { "chip": "mps2-an385", "debug": { "preset": "qemu", "gdb": "%s" } } } ] }\n' "$(command -v arm-none-eabi-gdb)" >"$kern/.blit/run.json"
    at=$(grep -n "break here" "$kern/rtos.c" | cut -d: -f1)
    shot rtos "folder:$kern;open:$kern/rtos.c;break:$at;command:Show the RTOS's tasks and queues;frame;key:F5;debugwait:stopped;key:F5;debugwait:stopped;rtoswait:lock;command:Show the RTOS's tasks and queues;frame;command:Move the tab to the split below;frame;click:780,398;drag:780,500;drag:780,568;release;frame;command:Go to the split above;text:zb;frame;rtoswait:lock;frame;frame"
fi

# A firmware in the binary inspector: its sections, in the strip coloured by
# how random their bytes are and listed under it.
if want fwimage && [ -n "$armgcc" ]; then
    # (A motor controller's firmware for an STM32F411, built here by Arm's
    # GNU toolchain.)
    mc="$HOME/controller"
    mkdir -p "$mc"
    cat >"$mc/controller.c" <<'C'
// A motor controller for an STM32F411: SysTick at 1 kHz runs the PID loop,
// USART2 takes commands into a ring buffer, a sine table drives the PWM.
#include <stdint.h>

#define REG(a) (*(volatile uint32_t *)(a))
#define TIM1_CCR1 REG(0x40010034)
#define USART2_SR REG(0x40004400)
#define USART2_DR REG(0x40004404)

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;

static const int16_t sine[256] = {
#define S(i) (int16_t)(32767 * __builtin_sinf(6.2831853f * (i) / 256))
#define S4(i) S(i), S(i + 1), S(i + 2), S(i + 3)
#define S16(i) S4(i), S4(i + 4), S4(i + 8), S4(i + 12)
    S16(0), S16(16), S16(32), S16(48), S16(64), S16(80), S16(96), S16(112),
    S16(128), S16(144), S16(160), S16(176), S16(192), S16(208), S16(224), S16(240)};
static const char banner[] = "motor controller v1.4 ready\r\n";

struct pid { float kp, ki, kd, sum, last; };
struct pid speed_pid = {0.8f, 0.05f, 0.01f, 0, 0};
volatile uint32_t ticks;
static uint8_t rx_ring[256], tx_ring[512];
static volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;
static volatile int32_t target_rpm = 1200, measured_rpm;

float pid_update(struct pid *p, float error) {
    p->sum += error * p->ki;
    float d = (error - p->last) * p->kd;
    p->last = error;
    return error * p->kp + p->sum + d;
}

static void uart_write(const char *s) {
    while (*s) { tx_ring[tx_head++ & 511] = (uint8_t)*s++; }
}

void SysTick_Handler(void) {
    ++ticks;
    float out = pid_update(&speed_pid, (float)(target_rpm - measured_rpm));
    TIM1_CCR1 = (uint32_t)(sine[ticks & 255] * out) >> 16;
}

void USART2_IRQHandler(void) {
    if (USART2_SR & 0x20) rx_ring[rx_head++ & 255] = (uint8_t)USART2_DR;
    if ((USART2_SR & 0x80) && tx_tail != tx_head) USART2_DR = tx_ring[tx_tail++ & 511];
}

int main(void) {
    uart_write(banner);
    for (;;) {
        while (rx_tail != rx_head) {
            uint8_t c = rx_ring[rx_tail++ & 255];
            if (c >= '0' && c <= '9') target_rpm = target_rpm * 10 + (c - '0');
            else if (c == '\r') uart_write("ok\r\n");
        }
        __asm__ volatile("wfi");
    }
}

void Reset_Handler(void) {
    for (uint32_t *s = &_sidata, *d = &_sdata; d < &_edata;) *d++ = *s++;
    for (uint32_t *d = &_sbss; d < &_ebss;) *d++ = 0;
    main();
}

void Default_Handler(void) { for (;;) {} }

__attribute__((section(".isr_vector"), used)) void (*const vectors[])(void) = {
    (void (*)(void))&_estack, Reset_Handler, Default_Handler, Default_Handler,
    [15] = SysTick_Handler, [16 + 38] = USART2_IRQHandler};
C
    cat >"$mc/stm32f411.ld" <<'LD'
MEMORY {
  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 512K
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
ENTRY(Reset_Handler)
_estack = ORIGIN(RAM) + LENGTH(RAM);
SECTIONS {
  .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
  .text : { *(.text*) } > FLASH
  .rodata : { *(.rodata*) } > FLASH
  _sidata = LOADADDR(.data);
  .data : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
  .bss (NOLOAD) : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
}
LD
    (cd "$mc" && "$armgcc" -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O2 -g -ffreestanding -fno-tree-loop-distribute-patterns -nostdlib \
        -Wl,--no-warn-rwx-segments -T stm32f411.ld -o controller.elf controller.c)
    (cd "$mc" && shot fwimage "frame;open:$mc/controller.elf;settle;frame;key:2;settle;frame;frame" "$mc/controller.c")
fi

# F5 on a board: the firmware built, flashed through its ST-LINK with the
# flash's progress, then the board reset and run to main, the debugger
# stopped there.
if want flash && [ -n "$armgcc" ] && command -v qemu-system-arm >/dev/null && command -v arm-none-eabi-gdb >/dev/null; then
    # (probe-rs a stand-in where cargo puts it, as tests/drive/boards.py has it: its download
    # replays probe-rs 0.32's bars (tests/progress/probe-rs.txt, held where
    # the sample holds until a step lets it go), its gdb server QEMU running
    # the ELF; the build Arm's own toolchain, by make.)
    blinky="$HOME/blinky"
    mkdir -p "$blinky/.blit" "$HOME/.cargo/bin" "$work/hold"
    cat >"$blinky/blinky.c" <<'C'
// Blinky for a Nucleo-F411RE: the green LED on PA5, toggled every 500 ms,
// the time kept by SysTick at 1 kHz.
#include <stdint.h>

#define RCC_AHB1ENR (*(volatile uint32_t *)0x40023830)
#define GPIOA_MODER (*(volatile uint32_t *)0x40020000)
#define GPIOA_ODR (*(volatile uint32_t *)0x40020014)
#define SYST_CSR (*(volatile uint32_t *)0xE000E010)
#define SYST_RVR (*(volatile uint32_t *)0xE000E014)

extern uint32_t _estack, _sbss, _ebss;
void Reset_Handler(void);
void SysTick_Handler(void);

__attribute__((section(".vectors"), used)) void (*const vectors[16])(void) = {
    (void (*)(void))&_estack, Reset_Handler, [15] = SysTick_Handler};

static volatile uint32_t ticks;

void SysTick_Handler(void) { ++ticks; }

static void delay_ms(uint32_t ms) {
    uint32_t start = ticks;
    while (ticks - start < ms) __asm__ volatile("wfi");
}

int main(void) {
    RCC_AHB1ENR |= 1u << 0;                                 // GPIOA's clock on
    GPIOA_MODER = (GPIOA_MODER & ~(3u << 10)) | (1u << 10);  // PA5 an output
    SYST_RVR = 16000 - 1;                                   // 1 kHz from the 16 MHz HSI
    SYST_CSR = 7;
    for (;;) {
        GPIOA_ODR ^= 1u << 5;
        delay_ms(500);
    }
}

void Reset_Handler(void) {
    for (uint32_t *p = &_sbss; p < &_ebss; ++p) *p = 0;
    main();
}
C
    sed 1d "$here/../../tests/boards/cm.ld" >"$blinky/link.ld"
    printf 'blinky.elf: blinky.c link.ld\n\tarm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -g -O0 -nostdlib -T link.ld -o $@ blinky.c\n\tarm-none-eabi-size $@\n' >"$blinky/Makefile"
    cat >"$HOME/.cargo/bin/probe-rs" <<SH
#!/bin/sh
case \$1 in
    download) exec sh "$here/../../tests/replay.sh" "$here/../../tests/progress/probe-rs.txt" ;;
    gdb) while [ \$# -gt 1 ]; do [ "\$1" = --gdb-connection-string ] && a=\$2; shift; done
         exec qemu-system-arm -M mps2-an385 -nographic -monitor none -serial none -kernel "$blinky/blinky.elf" -S -gdb tcp:\$a ;;
esac
SH
    chmod +x "$HOME/.cargo/bin/probe-rs"
    printf '{ "tasks": [ { "label": "Build", "command": "make" } ] }\n' >"$blinky/.blit/tasks.json"
    printf '{ "configurations": [ { "name": "blinky", "program": "blinky.elf", "build": "Build", "board": {
    "probe": { "kind": "stlink", "serial": "0670FF3637504D4B87150123", "usb": "0483:374b" }, "chip": "STM32F411RETx",
    "debug": { "port": 3334, "gdb": "%s" } } } ] }\n' "$(command -v arm-none-eabi-gdb)" >"$blinky/.blit/run.json"
    oldpath=$PATH
    export PATH="$HOME/.cargo/bin:$(dirname "$armgcc"):$PATH" REPLAY_HOLD="$work/hold"
    rm -f "$blinky/blinky.elf" "$work/hold/a"
    # (The side panel put away while it flashes: probe-rs's bars are 80 columns.)
    FILM_FILE="$blinky/blinky.c"
    film flash "1.2|folder:$blinky;buildsettle;frame" "0.8|key:F5;termwait:filename;frame" "1|wait:1800;frame" \
        "0.8|lua:os.execute('touch $work/hold/a');termwait:Finished;wait:200;frame" "3|debugwait:stopped;debugpanel;frame"
    FILM_FILE=
    pkill -f "qemu-system-arm.*$blinky" || true
    export PATH=$oldpath
    unset REPLAY_HOLD
fi


# (A copy of the demo with a history of its own, for the Git shots: DIR
# made from the demo's files, its first commit; each commit a minute after
# the one before, so that the graph's order is the same each time.)
commits=0
gitat() {
    commits=$((commits + 1))
    d=$(printf '2026-11-02T10:%02d:00+0000' "$commits")
    GIT_AUTHOR_DATE=$d GIT_COMMITTER_DATE=$d git -c user.name=blit -c user.email=blit@example.invalid -c commit.gpgsign=false "$@"
}
demo_repo() {
    commits=0
    rm -rf "$1"
    cp -R "$here/demo" "$1"
    git -C "$1" init -q -b main
    git -C "$1" config user.name blit
    git -C "$1" config user.email blit@example.invalid
    git -C "$1" add -A
    gitat -C "$1" commit -qm "Orbits: the sun, the earth and the moon"
}

# A merge that stopped for conflicts, in three columns: what the other
# branch has, the file as it will be, and what this branch has.
if want merge; then
    m="$HOME/nbody"
    demo_repo "$m"
    (
        cd "$m"
        gitat switch -qc collisions
        edit 's|^    double mass = 1;|    double mass = 1;\
    double radius = 0.01;  // they touch|; s|^double energy(const std::vector<Body>\& bodies, double gravity);|&\
\
// Bodies that touch, made one: their mass and momentum kept.\
void merge_touching(std::vector<Body>\& bodies);|' src/body.hpp
        gitat commit -qam "Merge bodies that touch"
        gitat switch -q main
        edit 's|^    double mass = 1;|    double mass = 1;\
    bool fixed = false;  // stays put|; s|^    double length() const;|    double dot(Vec2 o) const { return x * o.x + y * o.y; }\
&|; s|^// A body in the plane:.*|// A body in the plane: where, how fast, how heavy.|' src/body.hpp
        gitat commit -qam "Bodies pinned in place"
        gitat merge -q collisions >/dev/null 2>&1 || true
    )
    shot merge "folder:$m;open:$m/src/body.hpp;gitwait;command:Git: Merge the file's conflicts;gitwait;frame;frame"
fi

# History as a graph: branches worked on side by side, merged back, tagged,
# and one not merged yet; a commit open beside it, and the history about
# to be searched.
if want gitgraph; then
    g="$HOME/nbody"
    demo_repo "$g"
    (
        cd "$g"
        gitat switch -qc softening
        edit 's/const double r = std::max(d.length(), 1e-3);/const double r = std::hypot(d.x, d.y, 0.01);/' src/body.cpp
        gitat commit -qam "Soften the pull at short range"
        gitat switch -q main
        edit 's/        {"moon", {1.05, 0}, {0, 36.1}, 0.01},/&\n        {"mars", {1.52, 0}, {0, 25.6}, 0.1},/' src/main.cpp
        gitat commit -qam "Add mars"
        gitat switch -qc leapfrog
        edit 's/        bodies\[i\].velocity = bodies\[i\].velocity + pull\[i\] \* dt;/        bodies[i].velocity = bodies[i].velocity + pull[i] * (dt \/ 2);/' src/body.cpp
        gitat commit -qam "Leapfrog: half a kick, a drift, half a kick"
        gitat switch -q softening
        edit 's/0\.01);/soft);/; s/^void step(std::vector<Body>\& bodies, double dt, double gravity) {/&\n    const double soft = 0.01;/' src/body.cpp
        gitat commit -qam "Name the softening length"
        gitat switch -q main
        gitat merge -q --no-ff -m "Merge branch 'softening'" softening
        edit 's/A few bodies pulling on one another, stepped with semi-implicit Euler./A few bodies pulling on one another, stepped with leapfrog./' README.md
        gitat commit -qam "README: leapfrog, not Euler"
        gitat switch -q leapfrog
        printf '\n// The energy after each hundred steps, to watch it drift.\n' >>src/body.hpp
        gitat commit -qam "Note how the energy is watched"
        gitat switch -q main
        gitat merge -q --no-ff -m "Merge branch 'leapfrog'" leapfrog
        gitat tag v0.2
        gitat switch -qc collisions
        edit 's/^    double mass = 1;/&\n    double radius = 0.01;/' src/body.hpp
        gitat commit -qam "Bodies with a radius, for collisions"
        gitat switch -q main
        edit 's/^- \[ \] a picture of the orbits/- [x] a picture of the orbits/' README.md
        gitat commit -qam "README: the picture is done"
    ) >/dev/null
    shot gitgraph "folder:$g;open:$g/src/body.cpp;lua:blit.opt.panel.width = 58;command:Show Files;panel;command:Show Git;gitwait;git:allbranches;gitwait;git:show:$(git -C "$g" rev-parse ":/Leapfrog: half");gitwait;frame;command:Git: Search the history…;text:soft;frame;frame"
fi

# A commit: one change of a file staged from its diff, the message typed,
# committed; the history and the branch moved on.
commit_repo() {
    demo_repo "$1"
    (
        cd "$1"
        edit 's/        {"moon", {1.05, 0}, {0, 36.1}, 0.01},/&\n        {"mars", {1.52, 0}, {0, 25.6}, 0.1},/' src/main.cpp
        gitat commit -qam "Add mars"
        gitat switch -qc leapfrog
        edit 's/        bodies\[i\].velocity = bodies\[i\].velocity + pull\[i\] \* dt;/        bodies[i].velocity = bodies[i].velocity + pull[i] * (dt \/ 2);/' src/body.cpp
        gitat commit -qam "Leapfrog: half a kick, a drift, half a kick"
        gitat switch -q main
        edit 's/const double r = std::max(d.length(), 1e-3);/const double r = std::max(d.length(), 1e-6);/; s/    return kinetic + potential;/    return kinetic + potential;  \/\/ below zero: bound/' src/body.cpp
        edit 's/const double gravity = 1.0, dt = 0.001;/const double gravity = 1.0, dt = 0.0005;/' src/main.cpp
    ) >/dev/null
}
if want commit; then
    c="$HOME/nbody"
    commit_repo "$c"
    # (The commit made at a time of its own, the same in each frame.)
    export GIT_AUTHOR_DATE=2026-11-02T11:00:00+0000 GIT_COMMITTER_DATE=2026-11-02T11:00:00+0000
    film commit "1.2|folder:$c;lua:blit.opt.panel.width = 36;open:$c/src/body.cpp;command:Show Files;panel;command:Show Git;gitwait;git:allbranches;gitwait;frame" \
        "1.5|git:diff:src/body.cpp;gitwait;frame" "1.2|key:Return;gitwait;frame" "0.6|key:ctrl+shift+G;frame" "type|Cut the pull off closer in" \
        "2.5|key:cmd+Return;gitwait;frame"
    unset GIT_AUTHOR_DATE GIT_COMMITTER_DATE
fi

# Rename: step() named advance() where it is declared, with clangd: what
# it changes file by file, then the call above it changed too.
if want rename && command -v clangd >/dev/null; then
    r="$HOME/nbody"
    rm -rf "$r"
    cp -R "$here/demo" "$r"
    # (A compilation database, for clangd's index of the files not open.)
    printf '[{"directory": "%s", "file": "src/%s.cpp", "command": "c++ -std=c++23 -Isrc -c src/%s.cpp"},\n {"directory": "%s", "file": "src/%s.cpp", "command": "c++ -std=c++23 -Isrc -c src/%s.cpp"}]\n' \
        "$r" main main "$r" body body >"$r/compile_commands.json"
    printf "$look" >"$work/rename.lua"
    export BLIT_INIT="$work/rename.lua"
    film rename "1.2|folder:$r;open:$r/src/main.cpp;ready;key:cmd+shift+\;text:body.hpp;findwait;key:Return;ready;frame;command:Go to the split above;text:/step(;key:Return;text:zz;frame;key:cmd+alt+Down;lspsettle;lspwait:indexed;text:/step(;key:Return;text::noh;key:Return;lspwait;frame" \
        "0.8|key:F2;lspwait;frame" "0.3|key:ctrl+U;frame" "type|advance" "0.3|frame" "2|key:Return;lspwait;frame" "2.5|key:Return;lspwait;wait:500;frame"
    unset BLIT_INIT
fi

# The Problems tab: clangd's errors and warnings in each file, one with the
# places it relates to under it.
if want problems && command -v clangd >/dev/null; then
    p="$HOME/nbody"
    rm -rf "$p"
    cp -R "$here/demo" "$p"
    printf -- '-std=c++23\n-Isrc\n-Wall\n-Wextra\n' >"$p/compile_flags.txt"
    edit 's/const double r = std::max(d.length(), 1e-3);/const double r = std::max(d.length(), 1e-3f);/; s/    double kinetic = 0, potential = 0;/    double kinetic = 0, potential = 0, total = 0;/' "$p/src/body.cpp"
    edit 's/    for (int i = 0; i < steps; ++i) step(bodies, dt, gravity);/    for (size_t i = 0; i < steps; ++i) step(bodies, dt);/' "$p/src/main.cpp"
    export BLIT_INIT="$HOME/.config/blit/lsp.lua"
    shot problems "folder:$p;lua:blit.opt.panel.width = 50;open:$p/src/main.cpp;open:$p/src/body.cpp;ready;lspsettle;problemswait:file main.cpp;problemswait:file body.cpp;command:Show Files;panel;key:cmd+shift+m;frame;key:Right;frame;key:Return;frame;frame"
    unset BLIT_INIT
fi

# A language server not installed: said, with Install on the message.
# (Homebrew a stand-in that installs nothing, and a PATH without the
# servers this machine has.)
if want install; then
    i="$HOME/nbody"
    rm -rf "$i"
    cp -R "$here/demo" "$i"
    mkdir -p "$work/fakebrew"
    printf '#!/bin/sh\n[ "$1" = info ] && exit 0\nexit 1\n' >"$work/fakebrew/brew"
    chmod +x "$work/fakebrew/brew"
    old_path=$PATH
    export PATH="$work/fakebrew:/usr/bin:/bin" BLIT_INSTALL_MANAGERS=brew BLIT_PROGRAM_DIRS= BLIT_INIT="$HOME/.config/blit/lsp.lua"
    shot install "folder:$i;command:Show Files;panel;open:$i/CMakeLists.txt;frame;wait:1500;frame;frame"
    export PATH=$old_path
    unset BLIT_INSTALL_MANAGERS BLIT_PROGRAM_DIRS BLIT_INIT
fi

# A dev container: the folder opened inside the container its
# devcontainer.json makes (docker here a stand-in, tests/fake-docker.sh).
if want container; then
    k="$HOME/nbody"
    rm -rf "$k" "$work/docker"
    cp -R "$here/demo" "$k"
    mkdir -p "$k/.devcontainer" "$work/docker"
    cat >"$k/.devcontainer/devcontainer.json" <<JSON
{
  "name": "orbits",
  "image": "mcr.microsoft.com/devcontainers/cpp:ubuntu-24.04",
  "workspaceFolder": "$k",
  "runArgs": ["--cap-add=SYS_PTRACE"],
  "postCreateCommand": "cmake -S . -B build"
}
JSON
    export BLIT_DOCKER="$here/../../tests/fake-docker.sh" BLIT_FAKE_DOCKER_STATE="$work/docker" BLIT_FAKE_HOME="$HOME"
    shot container "folder:$k;command:Open in the dev container;luawait;remotewait;treewait;frame;command:Show Files;panel;key:cmd+p;text:body.cpp;findwait;key:Return;remotewait;frame;frame"
    unset BLIT_DOCKER BLIT_FAKE_DOCKER_STATE BLIT_FAKE_HOME
fi

# A CSV in a table: each column's kind, sorted by one, filtered, and a
# number column's figures (how they spread).
if want table; then
    tb="$HOME/nbody"
    rm -rf "$tb"
    cp -R "$here/demo" "$tb"
    awk 'BEGIN {
        pi = 3.141592653589793
        print "step,t,body,x,y,speed,r,energy"
        split("mercury venus earth mars", name, " "); split("0.387 0.723 1 1.524", a, " "); split("0.206 0.007 0.017 0.093", e, " ")
        for (s = 0; s <= 600; s++) {
            t = s * 0.005
            for (k = 1; k <= 4; k++) {
                m = 2 * pi * t / a[k] ^ 1.5; E = m
                for (n = 0; n < 8; n++) E = m + e[k] * sin(E)
                x = a[k] * (cos(E) - e[k]); y = a[k] * sqrt(1 - e[k] * e[k]) * sin(E)
                r = sqrt(x * x + y * y); v = 2 * pi * sqrt(2 / r - 1 / a[k])
                printf "%d,%.3f,%s,%.4f,%.4f,%.4f,%.4f,%.6e\n", s, t, name[k], x, y, v, r, -952.381 * (1 + s * 1e-7 + 1e-6 * sin(m))
            }
        }
    }' >"$tb/orbits.csv"
    shot table "folder:$tb;open:$tb/orbits.csv;tablewait;frame;key:l;key:l;key:f;text:~ ^m;key:Return;tablewait;key:l;key:l;key:l;key:s;tablewait;key:s;tablewait;key:i;tablewait;frame;frame"
fi

# A picture as data: the pull's potential around three bodies, as floats
# (a NumPy array), in the inspector: a colour map over its range, and the
# value under the mouse.
if want image; then
    im="$HOME/nbody"
    rm -rf "$im"
    cp -R "$here/demo" "$im"
    python3 -I - "$im/potential.npy" <<'PY'
import math, struct, sys
W, H = 960, 600
bodies = [(-0.55, -0.1, 1.0), (0.6, 0.25, 0.6), (0.15, -0.55, 0.3)]
rows = []
for j in range(H):
    y = (j - H / 2) / (H / 2) * 1.0
    row = []
    for i in range(W):
        x = (i - W / 2) / (W / 2) * 1.6
        row.append(-sum(m / math.sqrt((x - bx) ** 2 + (y - by) ** 2 + 0.004) for bx, by, m in bodies))
    rows.append(struct.pack("<%df" % W, *row))
head = "{'descr': '<f4', 'fortran_order': False, 'shape': (%d, %d), }" % (H, W)
head += " " * (63 - (10 + len(head)) % 64) + "\n"
with open(sys.argv[1], "wb") as f:
    f.write(b"\x93NUMPY\x01\x00" + struct.pack("<H", len(head)) + head.encode() + b"".join(rows))
PY
    shot image "folder:$im;command:Show Files;panel;open:$im/potential.npy;imagewait;frame;mouse:820,330;frame;frame"
fi


# F5 on the project: a breakpoint set, the program built as F5 asks, then
# stopped there; three steps over (the variables and the values after the
# lines follow them), and on to the breakpoint's next time. (A copy of its
# own, configured as Debug so that F5 has nothing to say of the build type;
# a larger window than the other animations', for the Debug tab beside the file.)
if want f5; then
    f5="$HOME/dbg/orbits"
    rm -rf "$f5" && mkdir -p "$HOME/dbg" && cp -R "$here/demo" "$f5"
    cmake -S "$f5" -B "$f5/build" -DCMAKE_BUILD_TYPE=Debug >/dev/null
    (cd "$f5" && film f5 "1|debug:program=$f5/build/orbits;open:$f5/src/body.cpp;text::17;key:Return;frame" "0.8|break:17;frame" "1|key:F5;buildtextwait:Building CXX;frame" \
        "1.5|debugwait:stopped;debugpanel;frame" "1|key:F10;debugwait:stopped;frame" "1|key:F10;debugwait:stopped;frame" "1|key:F10;debugwait:stopped;frame" \
        "2|key:F5;debugwait:stopped;frame")
    rm -rf "$HOME/dbg"
fi

# The debugger a level down: the disassembly, stepped an instruction at a
# time from the line it stopped at, and the bodies' memory below it (their
# names in the bytes' text). (A folder of its own, with no build for F5 to run.)
if want memory; then
    m="$HOME/mem/orbits"
    rm -rf "$m" && mkdir -p "$m" && cp -R "$here/demo/src" "$m/"
    (cd "$m" && $cxx -g -O0 -std=c++23 -Isrc src/main.cpp src/body.cpp -o orbits) &&
        (cd "$m" && shot memory "folder:$m;debug:program=$m/orbits;debug:args=50;open:$m/src/body.cpp;break:17;key:F5;debugwait:stopped;debugpanel;command:Show the disassembly;debugwait:answers;key:F10;debugwait:stopped;debugwait:answers;key:F10;debugwait:stopped;debugwait:answers;command:Show memory at…;text:&bodies[0], 288;key:Return;debugwait:answers;command:Move the tab to the split below;frame;command:Go to the split above;vim:zz;frame;frame")
    rm -rf "$HOME/mem"
fi

# Two profiles compared: the later's flame graph coloured by what changed
# (red took longer, blue less), each function's time before and after. (Two
# kept beside the project, written by tools/orbits-profile.py rather than
# recorded: the second with mars added and the pull's vector kept between steps.)
if want profcompare; then
    kept="$demo/.blit/profiles"
    mkdir -p "$kept"
    python3 "$here/tools/orbits-profile.py" "$kept/orbits-2026-12-06-140211.blitprofile" "$HOME" 14:02:11 3 1 &&
        python3 "$here/tools/orbits-profile.py" "$kept/orbits-2026-12-06-143147.blitprofile" "$HOME" 14:31:47 4 0.35 &&
        shot profcompare "folder:$demo;prof:program=$demo/build/orbits;prof:args=40000000;profpanel;frame;profwait;frame;profpick:profiles:2;profwait;frame;profpick:profiles:2;profwait;frame;command:Compare with a profile…;frame;key:Return;frame;frame"
    rm -rf "$kept"
    rmdir "$demo/.blit" 2>/dev/null || true
fi

# A causal profile (Coz's): the lines of step() ranked by how much faster the
# program goes if each is made faster, each with its curve. (Written here in
# Coz's own lines rather than recorded: Coz runs on Linux.)
if want causal; then
    python3 - "$demo/profile.coz" "$demo/src" <<'EOF'
import sys
src = sys.argv[2]
curves = {"body.cpp:14": lambda s: min(0.62 * s, 0.38), "body.cpp:13": lambda s: 0.21 * s, "body.cpp:5": lambda s: min(0.15 * s, 0.07),
          "body.cpp:8": lambda s: 0.03 * s, "body.cpp:18": lambda s: 0.0}
samples = {"body.cpp:14": 412, "body.cpp:13": 268, "body.cpp:5": 151, "body.cpp:8": 37, "body.cpp:18": 64}
out = ["startup\ttime=1000"]
for rnd in range(3):
    for line, f in curves.items():
        for s in range(0, 101, 10):
            out.append("experiment\tselected=%s/%s\tspeedup=%.2f\tduration=500000000\tselected-samples=%d" % (src, line, s / 100, samples[line] // 10))
            out.append("throughput-point\tname=step\tdelta=%d" % round(5000 * (1 + f(s / 100))))
out += ["runtime\ttime=30000000000"] + ["samples\tlocation=%s/%s\tcount=%d" % (src, l, n) for l, n in samples.items()]
open(sys.argv[1], "w").write("\n".join(out) + "\n")
EOF
    shot causal "folder:$demo;panel;frame;command:Open a Coz profile…;key:ctrl+U;text:$demo/profile.coz;key:Return;messagewait:Causal profile;mdwait;command:Go to the split on the right;command:Move the tab to the split on the left;frame;mdwait;wait:6000;frame;frame"
    rm -f "$demo/profile.coz"
fi

# The Python demo (pyorbits/ beside this file: the same orbits in Python,
# with pytest's tests, one of which fails), as ~/pyorbits with a .venv that
# has pytest and coverage.py; made once, for the Python pictures after it.
pyorbits() {
    py="$HOME/pyorbits"
    "$py/.venv/bin/python" -c 'import pytest, coverage' 2>/dev/null && return 0
    rm -rf "$py" && cp -R "$here/pyorbits" "$py" &&
        uv venv -q "$py/.venv" && uv pip install -q --python "$py/.venv/bin/python" pytest coverage
}

# A Python program stopped at a breakpoint under debugpy: its stack, its
# variables, the values after the lines above.
if want pydebug && pyorbits; then
    (cd "$py" && shot pydebug "folder:$py;debug:program=$py/orbits.py;debug:args=100;open:$py/orbits.py;break:29;key:F5;debugwait:stopped;debugpanel;key:F5;debugwait:stopped;key:F5;debugwait:stopped;key:F5;debugwait:stopped;key:F5;debugwait:stopped;key:F5;debugwait:stopped;frame;frame")
fi

# A Python program's profile (cProfile's, as a Mac's Python is recorded
# without root): its flame graph, the functions by their own time.
if want pyprofile && pyorbits; then
    (cd "$py" && shot pyprofile "folder:$py;prof:program=$py/orbits.py;prof:args=20000;profpanel;profrecord;profwait;frame;frame")
    rm -rf "$py/.blit"
fi

# pytest's coverage: the lines the tests ran (green) and those they did not
# (red) by their numbers, and each file's share in the Tests tab. (Line
# numbers as they are, not counted from the cursor, for this one.)
if want coverage && pyorbits; then
    printf 'blit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\nblit.opt.editor.relative_numbers = false\n' >"$HOME/.config/blit/numbers.lua"
    export BLIT_INIT="$HOME/.config/blit/numbers.lua"
    (cd "$py" && shot coverage "folder:$py;open:$py/orbits.py;command:Show Tests;settle;command:Run the tests with coverage;testdump;command:Show Tests;open:$py/orbits.py;key:cmd+alt+Down;command:Close the tab;open:$py/orbits.py;frame;vim:64G;vim:zz;frame;frame")
    unset BLIT_INIT
    rm -f "$py/.coverage"
fi

# The tests run from the Tests tab (a), the one that failed in Problems,
# and Enter on it: the line where it failed, with what pytest said.
if want testrun && pyorbits; then
    (cd "$py" && film testrun "1|folder:$py;open:$py/tests/test_orbits.py;frame" "1|command:Show Tests;testdump;frame" "1.5|key:a;testdump;frame" \
        "1.5|key:cmd+shift+m;frame" "3|key:Return;settle;frame")
fi
