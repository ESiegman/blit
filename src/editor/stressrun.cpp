#include "stressrun.hpp"

#include "cpptests.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>

#include "escapes.hpp"
#include "failurecause.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

bool has(std::string_view in, std::string_view what) { return in.find(what) != std::string_view::npos; }

std::string many(u64 n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

// The numbers in a line separated by blanks, after its first `skip` words.
template <typename T>
bool number(std::string_view s, T* out) {
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return ec == std::errc{} && end == s.data() + s.size();
}

}  // namespace

// ---------------------------------------------------------------- what is asked for

std::string stress_ask_text(const StressAsk& a) {
    const std::string at = a.at_once == 1 && !a.per_core ? std::string("one at a time, ") : std::to_string(a.at_once) + (a.per_core ? " a core, " : " at once, ");
    return many(a.runs, "run") + ", " + at + (a.rr ? "under rr, " : "") + (a.busy ? std::to_string(a.busy) + " busy, " : std::string()) + std::to_string(a.seconds) + " s each, " +
           (a.first ? "stop at first failure" : "count every failure");
}

bool stress_ask_read(std::string_view text, StressAsk* out, std::string* why) {
    StressAsk a = *out;
    a.busy = 0;  // (the line names none where there are none)
    bool any = false, rr = false, at_once = false;
    for (size_t at = 0; at <= text.size();) {
        const size_t comma = std::min(text.find(',', at), text.size());
        const std::string part(trim(text.substr(at, comma - at)));
        at = comma + 1;
        if (part.empty()) continue;
        any = true;
        size_t digits = 0;
        while (digits < part.size() && std::isdigit(static_cast<unsigned char>(part[digits]))) ++digits;
        const std::string_view what = trim(std::string_view(part).substr(digits));
        if (!digits) {
            if (what.starts_with("stop")) a.first = true;
            else if (what.starts_with("count")) a.first = false;
            else if (what == "one at a time" || what == "one at once") a.at_once = 1, a.per_core = false, at_once = true;
            else if (what == "rr" || what.starts_with("under rr")) rr = true;
            else return *why = "\"" + part + "\" is not a part of it", false;
            continue;
        }
        u32 n = 0;
        if (!number(std::string_view(part).substr(0, digits), &n)) return *why = part.substr(0, digits) + " is too large", false;
        const auto take = [&](u32* to, u32 least, u32 most) {
            if (n < least || n > most) return *why = "\"" + part + "\": " + std::to_string(least) + " to " + std::to_string(most), false;
            *to = n;
            return true;
        };
        if (what.empty() || what.starts_with("run")) {
            if (!take(&a.runs, 1, 1'000'000)) return false;
        } else if (what.starts_with("at") || what.starts_with("once") || has(what, "core")) {
            if (!take(&a.at_once, 1, 1024)) return false;
            a.per_core = has(what, "core");
            at_once = true;
        } else if (what.starts_with("busy")) {
            if (!take(&a.busy, 0, 1024)) return false;
        } else if (what.starts_with("min")) {
            if (!take(&a.seconds, 1, 1440)) return false;
            a.seconds *= 60;
        } else if (what == "s" || what.starts_with("s ") || what.starts_with("sec")) {
            if (!take(&a.seconds, 1, 86'400)) return false;
        } else {
            return *why = "\"" + part + "\" is not a part of it", false;
        }
    }
    if (!any) return *why = "nothing was asked for", false;
    if (rr || at_once) a.rr = rr;  // (a line that says how many at once says rr too, where it is meant)
    *out = a;
    return true;
}

StressWay stress_way(const StressAsk& a) { return a.rr ? StressWay::kRr : a.per_core || a.at_once > 1 ? StressWay::kMany : StressWay::kOne; }

bool stress_answer_read(std::string_view text, const std::vector<StressAsk>& offered, StressAsk* out, std::string* why) {
    const StressAsk plain = offered.empty() ? StressAsk{} : offered.front();
    StressAsk a = plain;
    if (!stress_ask_read(text, &a, why)) return false;
    // (It names another way than the first: read again, onto that one.)
    if (const auto named = std::ranges::find(offered, stress_way(a), stress_way); stress_way(a) != stress_way(plain) && named != offered.end()) {
        a = *named;
        if (!stress_ask_read(text, &a, why)) return false;
    }
    *out = a;
    return true;
}

// ---------------------------------------------------------------- seeds

std::vector<std::string> stress_seed_args(std::string_view framework, const std::string& seed) {
    if (const CppTests* f = cpp_tests(framework)) return {std::string(f->seed) + seed};
    static constexpr std::pair<std::string_view, std::string_view> kArgs[] = {{"Vitest", "--sequence.seed="}, {"Jest", "--seed="}};
    for (const auto& [name, arg] : kArgs)
        if (name == framework) return {std::string(arg) + seed};
    return {};
}

std::vector<std::string> stress_seed_env(const std::string& seed) {
    // (BLIT_TEST_SEED: for a test that draws its numbers itself; a set's order in Python; proptest's.)
    std::vector<std::string> out;
    for (const char* name : {"BLIT_TEST_SEED", "GTEST_RANDOM_SEED", "PYTHONHASHSEED", "PROPTEST_RNG_SEED"}) out.push_back(std::string(name) + "=" + seed);
    return out;
}

constexpr std::string_view kStressPytest = R"PY("""blit's: pytest's tests given the seed in BLIT_TEST_SEED, for "Run the test many times"."""
import os
import random
import sys

import pytest

_seed = int(os.environ.get("BLIT_TEST_SEED") or 0)


@pytest.hookimpl(tryfirst=True)
def pytest_configure(config):
    if not _seed:
        return
    if hasattr(config.option, "hypothesis_seed"):  # (Hypothesis's own plugin)
        config.option.hypothesis_seed = str(_seed)
    if hasattr(config.option, "randomly_seed"):  # (pytest-randomly's)
        config.option.randomly_seed = _seed


def _start():
    if not _seed:
        return
    random.seed(_seed)
    numpy = sys.modules.get("numpy")
    if numpy is not None and hasattr(numpy, "random"):
        numpy.random.seed(_seed)


@pytest.hookimpl(tryfirst=True)
def pytest_collectstart(collector):
    _start()


@pytest.hookimpl(tryfirst=True)
def pytest_runtest_setup(item):
    _start()


@pytest.hookimpl(tryfirst=True)
def pytest_runtest_call(item):
    _start()
)PY";

// ---------------------------------------------------------------- CTest's

namespace {

// Text as a CMake bracket argument, in which nothing is special. (Where it
// begins with a newline, CMake drops that one.)
std::string cmake_bracket(std::string_view s) {
    std::string eq;
    while (has(s, "]" + eq + "]") || s.ends_with("]" + eq)) eq += '=';
    return "[" + eq + "[" + (s.starts_with('\n') ? "\n" : "") + std::string(s) + "]" + eq + "]";
}

std::string cmake_list(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& i : items) {
        if (!out.empty()) out += ';';
        for (const char c : i) out += c == ';' ? std::string("\\;") : std::string(1, c);
    }
    return out;
}

}  // namespace

std::string stress_ctest_file(const std::vector<const TestCase*>& tests, const std::vector<std::string>& args) {
    std::string out = "# Written by blit (\"Run the test many times\"): these tests of a build folder's, run alone\n";
    for (const TestCase* t : tests) {
        const std::string name = cmake_bracket(t->id);
        out += "add_test(" + name;
        for (size_t i = 0; i < t->command.size(); ++i) out += " " + cmake_bracket(t->command[i]);
        for (const std::string& a : args) out += " \"" + a + "\"";  // (blit's own, whose seed is CMake's to put in)
        out += ")\n";
        std::string props;
        if (!t->cwd.empty()) props += " WORKING_DIRECTORY " + cmake_bracket(t->cwd);
        if (!t->env.empty()) props += " ENVIRONMENT " + cmake_bracket(cmake_list(t->env));
        if (!t->env_changes.empty()) props += " ENVIRONMENT_MODIFICATION " + cmake_bracket(cmake_list(t->env_changes));
        for (const auto& [prop, value] : t->ctest_judged) props += " " + prop + " " + cmake_bracket(cmake_list(value));
        if (!props.empty()) out += "set_tests_properties(" + name + " PROPERTIES" + props + ")\n";
    }
    return out;
}

// ---------------------------------------------------------------- the scripts

namespace {

// What the scripts share: a program started in a session (or a process
// group) of its own, and all the processes of a run found and ended.
//
// A program sh starts with & has SIGINT and SIGQUIT ignored, and what it
// starts too: a test that raises one would go another way than it does
// alone. env --default-signal puts them back; bash's job control never
// ignores them (a Mac's sh is bash, or dash where it was told so, and there
// is no setsid: its bash is used either way).
constexpr std::string_view kLib = R"SH(
if [ -z "$BASH_VERSION" ] && [ -x /bin/bash ] && ! command -v setsid >/dev/null 2>&1; then exec /bin/bash "$0" "$@"; fi
seed_most=99999
if command -v setsid >/dev/null 2>&1 && env --default-signal=INT,QUIT true 2>/dev/null; then how=session
elif [ -n "$BASH_VERSION" ]; then how=jobs
elif command -v setsid >/dev/null 2>&1; then how=setsid
else how=plain
fi
apart() {
    case $how in
        session) setsid env --default-signal=INT,QUIT "$@" & ;;
        jobs) set -m; "$@" & set +m ;;
        setsid) setsid "$@" & ;;
        *) "$@" & ;;
    esac
}
# The processes with this mark in their environment.
marked() {
    if [ -r /proc/self/environ ]; then
        grep -lsF "BLIT_STRESS=$1" /proc/[0-9]*/environ | sed 's|^/proc/||; s|/environ$||'
    else
        # (The two halves apart: awk's own command line, which ps lists too, is not to match.)
        ps -axEww -o pid= -o command= | awk -v m="$1" 'index($0, "BLIT_STRESS" "=" m) { print $1 }'
    fi 2>/dev/null
}
# Of the processes given, those there are, those in the groups they lead, and all that these started.
under() {
    [ $# -gt 0 ] || return 0
    ps -A -o pid= -o ppid= -o pgid= -o stat= 2>/dev/null | awk -v from="$*" '
        BEGIN { n = split(from, a, " "); for (i = 1; i <= n; i++) root[a[i]] = 1 }
        $4 !~ /^Z/ { up[$1] = $2; if (($1 in root) || ($3 in root)) got[$1] = 1 }
        END {
            do { more = 0; for (p in up) if (!(p in got) && (up[p] in got)) { got[p] = 1; more = 1 } } while (more)
            for (p in got) print p
        }'
}
# Ends the marked processes and those under the ones given: asked first, then killed, until none is left.
ending() {
    m=$1; shift
    known="$*"
    round=0
    while [ $round -lt 60 ]; do
        known=$( { marked "$m"; under $known; } | sort -un)
        [ -n "$known" ] || return 0
        if [ $round = 0 ]; then kill -TERM $known; elif [ $round -gt 3 ]; then kill -KILL $known; fi 2>/dev/null
        sleep 0.1
        round=$((round + 1))
    done
}
# All the runs ended. A run just starting has yet to write its pid down, and
# on a Mac ps shows no environment of the system's own programs: it sees by
# "over" (or run.sh gone) that it is to end itself, so none is missed.
over() { [ -f "$d/over" ] || [ ! -f "$d/run.sh" ]; }
sweep() {
    { echo >"$d/over"; } 2>/dev/null
    ending "$mark-" $(cat "$d/busy.pids" "$d"/[0-9]*/pid 2>/dev/null)
    [ -z "$rr" ] || rm -rf "${rr:?}"
}
)SH";

// One run: its folder made, the command in it, how it ended said to run.sh.
constexpr std::string_view kOne = R"SH(
i=$1 s=$2
r=$d/$i
! over || exit
mkdir -p "$r/tmp"
apart env BLIT_STRESS="$mark-$i." BLIT_RUN_DIR="$r" TMPDIR="$r/tmp" TMP="$r/tmp" TEMP="$r/tmp" TEST_TMPDIR="$r/tmp" BLIT_RR_TRACE="$rr/$i" @SEEDS@ sh "$d/cmd.sh" </dev/null >"$r/out" 2>&1 3>&-
p=$!
echo $p >"$r/pid"
if over; then
    ending "$mark-$i." $p
    rm -rf "$r"
    [ -z "$rr" ] || rm -rf "${rr:?}/${i:?}"
    rmdir "$d" 2>/dev/null
    exit
fi
wait $p
code=$?
[ $how = plain ] || kill -KILL -- -$p 2>/dev/null
[ $code != 0 ] || [ $show = 1 ] || rm -rf "$r"
[ $code != 0 ] || [ -z "$rr" ] || rm -rf "${rr:?}/${i:?}"
echo "$i $s $code" >&3
)SH";

// The clock run.sh is woken by; where run.sh is gone (killed), what it left is ended here.
constexpr std::string_view kTick = R"SH(
trap '' HUP
while sleep 1; do
    if ! kill -0 "$1" 2>/dev/null; then
        sweep
        sleep 10
        cd / && rm -rf "$d"
        exit
    fi
    echo "tick 0 0" >&3
done
)SH";

constexpr std::string_view kRun = R"SH(
cd "$d" || exit 1
rm -f over
if [ $per_core = 1 ]; then
    at=$((at * $(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)))
fi
[ $at -le $runs ] || at=$runs
now=$(date +%s) begun=$now started=0 ended=0 failed=0 recorded=0 stopping=0 active=" "
sum() { echo "$1 $ended $failed $at $((now - begun))"; }
say() { printf '\033]1337;blit-stress;%s\007' "$(sum "$1")"; }
# (Whether rr can record there: not installed, or not let to, is no failure of the test's.)
if [ -n "$rr" ]; then
    if ! { mkdir -p "$rr" && rr record --chaos -o "$rr/0" true; } </dev/null >why 2>&1; then
        rm -rf "${rr:?}"
        sum n >sum
        say n
        cat why
        echo "blit: rr cannot record here, so the test was not run"
        exit 1
    fi
    rm -rf "${rr:?}/0"
    rm -f why
fi
if [ -f before.sh ] && ! sh before.sh; then
    sum b >sum
    say b
    echo "blit: what the test needs set up first failed"
    exit 1
fi
mkfifo wake && exec 3<>wake || exit 1
apart sh tick.sh $$ </dev/null >/dev/null 2>&1
tick=$!
echo $tick >tick.pid
: >busy.pids
i=0
while [ $i -lt $busy ]; do
    # (Ends by itself once run.sh is gone, should the watch be killed too.)
    apart env BLIT_STRESS="$mark-busy." sh -c 'while kill -0 "$1" 2>/dev/null; do n=0; while [ $n -lt 9999 ]; do n=$((n + 1)); done; done' blit-busy $$ "$d" </dev/null >/dev/null 2>&1 3>&-
    echo $! >>busy.pids
    i=$((i + 1))
done
finish() {
    trap '' INT TERM HUP
    sweep
    # (The watch last: a closing tab may kill this script part way, and the rest is the watch's then.)
    kill -KILL -- -$tick 2>/dev/null
    kill -KILL $tick 2>/dev/null
    wait $tick 2>/dev/null  # (or bash says in the terminal that it was killed)
    rm -f "$d/tick.pid"
    [ ! -f after.sh ] || sh after.sh
}
trap 'stopping=2' INT TERM
trap 'finish; cd /; rm -rf "$d"; exit 129' HUP
go() {
    started=$((started + 1))
    s=$seed
    [ $same = 1 ] || s=$(((seed + started - 2) % seed_most + 1))
    active="$active$started "
    eval "since_$started=$now"
    [ $how != jobs ] || set -m  # (else it ignores SIGINT, and so does the test)
    sh one.sh $started $s </dev/null >/dev/null 2>&1 &
    [ $how != jobs ] || set +m
}
# A failing run's recording put where it stays (the first ones': rr_most), its name in $rec.
record() {
    rec=
    [ -n "$rr" ] && [ -d "$rr/$1" ] || return 0
    name=$rr_name-run$1-seed$2-$(date +%Y%m%d-%H%M%S)
    if [ $recorded -lt $rr_most ] && [ ! -e "$rr_dir/$name" ] && mv "$rr/$1" "$rr_dir/$name"; then
        recorded=$((recorded + 1)) rec=$name
    else
        rm -rf "${rr:?}/${1:?}"
    fi
}
# A file, its start and its end where it is long.
some_of() {
    if [ $(wc -c <"$1") -gt $((first_part + last_part)) ]; then
        head -c $first_part "$1"
        printf '\n[...]\n'
        tail -c $last_part "$1"
    else
        cat "$1"
    fi
}
# A failure written down: its output (less of the later ones'). That of the
# one it stops at is shown in the terminal too, the places it names problems.
keep() {
    first_part=16384 last_part=49152
    [ $failed -le 100 ] || first_part=2048 last_part=6144
    {
        echo "run $1 seed $2 code $3${rec:+ rr $rec}"
        if [ $failed -le 5000 ] && [ -f "$1/out" ]; then
            {
                some_of "$1/out"
                echo
            } | LC_ALL=C tr -d '\000' | LC_ALL=C sed 's/^/ /'
        fi
        echo end
    } >>report
}
took() {
    case $active in *" $1 "*) ;; *) return ;; esac
    left=" "
    for x in $active; do [ $x = $1 ] || left="$left$x "; done
    active=$left
    ended=$((ended + 1))
    if [ $3 != 0 ]; then
        failed=$((failed + 1))
        [ $3 != -1 ] || ending "$mark-$1." $(cat "$1/pid" 2>/dev/null)
        record $1 $2
        keep $1 $2 $3
        if [ $3 = -1 ]; then why="still going after $limit s"; else why="exit status $3"; fi
        printf '\r\033[Kblit: run %s failed, seed %s (%s)\n' $1 $2 "$why"
        say r
        if [ $first = 1 ]; then
            stopping=1
            [ $show = 1 ] || [ ! -f "$1/out" ] || some_of "$1/out"
        fi
    fi
    [ $show = 0 ] || [ ! -f "$1/out" ] || cat "$1/out"
    if [ -d "$1" ]; then rm -rf "./$1" || { chmod -R u+rwx "./$1"; rm -rf "./$1"; }; fi 2>/dev/null
}
say r
while :; do
    while [ $stopping = 0 ] && [ $started -lt $runs ] && [ $((started - ended)) -lt $at ]; do go; done
    [ $stopping = 0 ] && [ $ended -lt $runs ] || break
    read -r i s code <&3 || continue
    if [ "$i" != tick ]; then
        took $i $s $code
        continue
    fi
    now=$(date +%s)
    for i in $active; do
        eval "since=\$since_$i"
        [ $((now - since)) -lt $limit ] || {
            s=$seed
            [ $same = 1 ] || s=$(((seed + i - 2) % seed_most + 1))
            took $i $s -1
            [ $stopping = 0 ] || break
        }
    done
    say r
    printf '\r\033[Kblit: %s of %s runs, %s failed' $ended $runs $failed
done
now=$(date +%s)
finish
state=d
[ $stopping != 2 ] || state=s
sum $state >sum
say $state
printf '\r\033[Kblit: %s of %s runs, %s failed\n' $ended $runs $failed
[ $show = 0 ] || [ $failed = 0 ]
)SH";

std::string put_in(std::string text, std::string_view what, const std::string& with) {
    if (const size_t at = text.find(what); at != std::string::npos) text.replace(at, what.size(), with);
    return text;
}

}  // namespace

std::vector<std::pair<std::string, std::string>> stress_files(const StressPlan& p) {
    const auto flag = [](bool b) { return std::string(b ? "1" : "0"); };
    const std::string head = "# Written by blit (\"Run the test many times\")\nd=" + sh_quote(p.dir) + " mark=" + sh_word(p.mark) + " show=" + flag(p.show) +
                             (p.ask.rr ? " rr=" + sh_quote(p.rr_dir + "/." + p.mark) + " rr_dir=" + sh_quote(p.rr_dir) + " rr_name=" + sh_word(p.rr_name) + " rr_most=" + std::to_string(p.show ? 0 : kRrMost) : std::string(" rr=")) + "\n";
    const std::string with = head + std::string(kLib.substr(1));
    std::string seeds;
    for (const std::string& e : stress_seed_env("$s")) seeds += (seeds.empty() ? "" : " ") + e;
    std::vector<std::pair<std::string, std::string>> out = {
        {"run.sh", with + "runs=" + std::to_string(p.ask.runs) + " at=" + std::to_string(p.ask.at_once) + " per_core=" + flag(p.ask.per_core) + " busy=" + std::to_string(p.ask.busy) +
                       " limit=" + std::to_string(p.ask.seconds) + " first=" + flag(p.ask.first) + " seed=" + std::to_string(p.seed) + " same=" + flag(p.same) + std::string(kRun)},
        {"one.sh", with + put_in(std::string(kOne.substr(1)), "@SEEDS@", seeds)},
        {"tick.sh", with + std::string(kTick.substr(1))},
        {"sweep.sh", with + "sweep\nt=$(cat \"$d/tick.pid\" 2>/dev/null) && { kill -KILL -- -$t || kill -KILL $t; } 2>/dev/null\n:\n"},
        {"cmd.sh", p.command + "\n"},
    };
    if (!p.before.empty()) out.emplace_back("before.sh", p.before + "\n");
    if (!p.after.empty()) out.emplace_back("after.sh", p.after + "\n");
    return out;
}

// ---------------------------------------------------------------- what they wrote

bool stress_count_read(std::string_view text, StressCount* out) {
    const std::vector<std::string_view> w = str_words(text);
    StressCount c;
    if (w.size() != 5 || w[0].size() != 1 || !has("rdsbn", w[0])) return false;
    c.how = w[0][0];
    if (!number(w[1], &c.ended) || !number(w[2], &c.failed) || !number(w[3], &c.at_once) || !number(w[4], &c.seconds)) return false;
    *out = c;
    return true;
}

std::vector<StressFailure> stress_report_read(std::string_view text) {
    std::vector<StressFailure> out;
    StressFailure f;
    bool in = false;
    for (const std::string_view l : str_lines(text)) {
        if (!in) {
            const std::vector<std::string_view> w = str_words(l);
            f = {};
            const bool recorded = w.size() == 8 && w[6] == "rr";
            in = (w.size() == 6 || recorded) && w[0] == "run" && number(w[1], &f.run) && number(w[3], &f.seed) && number(w[5], &f.code);
            if (in && recorded) f.recording = std::string(w[7]);
        } else if (l == "end") {
            while (f.output.ends_with('\n')) f.output.pop_back();
            stress_message(f.output, f.code, &f.message, &f.where);
            out.push_back(std::move(f));
            in = false;
        } else {
            f.output += std::string(l.substr(l.starts_with(' ') ? 1 : 0)) + "\n";
        }
    }
    return out;
}

namespace {

// The first "file.ext:12" in a line, from `at` on (empty: none).
std::string place_in(std::string_view l) {
    for (size_t colon = l.find(':'); colon != std::string_view::npos; colon = l.find(':', colon + 1)) {
        size_t end = colon + 1;
        while (end < l.size() && std::isdigit(static_cast<unsigned char>(l[end]))) ++end;
        size_t from = colon;
        while (from > 0 && !std::isspace(static_cast<unsigned char>(l[from - 1])) && !has("()'\"`:", l.substr(from - 1, 1))) --from;
        const std::string_view file = l.substr(from, colon - from);
        const size_t dot = file.rfind('.');
        if (end > colon + 1 && dot != std::string_view::npos && dot + 1 < file.size() && std::isalpha(static_cast<unsigned char>(file[dot + 1]))) return std::string(l.substr(from, end - from));
    }
    return {};
}

std::string signal_name(int code) {
    switch (code) {
        case 128 + 4: return "SIGILL";
        case 128 + 5: return "SIGTRAP";
        case 128 + 6: return "SIGABRT";
        case 128 + 8: return "SIGFPE";
        case 128 + 9: return "SIGKILL";
        case 128 + 11: return "SIGSEGV";
        case 128 + 15: return "SIGTERM";
        default: return code > 128 && code < 128 + 32 ? "signal " + std::to_string(code - 128) : std::string();
    }
}

struct Said {
    std::string message, where;
};

// The lines from `at` on as one, up to an empty one, a bracketed one
// (GoogleTest's own) or `most` of them.
std::string joined(const std::vector<std::string>& l, size_t at, size_t most) {
    std::string out;
    for (size_t i = at; i < l.size() && i < at + most; ++i) {
        const std::string_view s = trim(l[i]);
        if (s.empty() || s.starts_with('[') || s.starts_with("====")) break;
        out += (out.empty() ? "" : " ") + std::string(s);
    }
    return out;
}

// Each framework's way to say a failure, in the order they are looked for:
// what a sanitizer found says more than the assertion that came of it.
Said sanitizer(const std::vector<std::string>& l) {
    for (const std::string& s : l)
        if (const size_t at = s.find("SUMMARY: "); at != std::string::npos && has(s, "Sanitizer: ")) {  // "SUMMARY: ThreadSanitizer: data race /a/b.cpp:12 in f()"
            Said out{s.substr(at + 9), place_in(s)};
            if (const size_t w = out.where.empty() ? std::string::npos : out.message.find(" " + out.where); w != std::string::npos) out.message.erase(w, out.message.find(' ', w + 1) == std::string::npos ? std::string::npos : out.message.find(' ', w + 1) - w);
            return out;
        }
    for (const std::string& s : l)
        if (const size_t at = s.find(": runtime error: "); at != std::string::npos) return {s.substr(at + 2), place_in(s)};
    return {};
}
// GoogleTest's lines after "Failure": "Expected equality of these values: n (1), 2".
std::string gtest_words(const std::vector<std::string>& l, size_t from) {
    std::string out;
    for (size_t i = from; i < std::min(from + 8, l.size()) && !trim(l[i]).empty() && !l[i].starts_with("[  "); ++i) {
        const std::string_view s = trim(l[i]);
        if (s.starts_with("Which is: ")) out += " (" + std::string(s.substr(10)) + ")";
        else out += (out.empty() ? "" : out.ends_with(':') ? " " : ", ") + std::string(s);
    }
    return out;
}
Said assertion_macros(const std::vector<std::string>& l) {
    for (size_t i = 0; i < l.size(); ++i) {
        const std::string_view s = trim(l[i]);
        if (s.ends_with(": Failure")) return {gtest_words(l, i + 1), place_in(s)};                                    // GoogleTest's
        if (s.ends_with(": FAILED:")) return {joined(l, i + 1, 3), place_in(s)};                                     // Catch2's
        if (const size_t e = s.find(": ERROR: "); e != std::string_view::npos && !place_in(s).empty() && has(s, "CHECK") + has(s, "REQUIRE") > 0)
            return {std::string(s.substr(e + 9)) + (i + 1 < l.size() ? " " + std::string(trim(l[i + 1])) : std::string()), place_in(s)};  // doctest's
    }
    return {};
}
Said pytest_said(const std::vector<std::string>& l) {
    for (size_t i = 0; i < l.size(); ++i)
        if (l[i].starts_with("E   ") && !trim(std::string_view(l[i]).substr(1)).empty()) {
            Said out{std::string(trim(std::string_view(l[i]).substr(1))), {}};
            for (size_t k = i + 1; k < l.size() && out.where.empty(); ++k)
                if (!l[k].empty() && !std::isspace(static_cast<unsigned char>(l[k][0])) && l[k][0] != 'E' && l[k][0] != '>') out.where = place_in(l[k]);
            return out;
        }
    return {};
}
Said panic(const std::vector<std::string>& l) {
    for (size_t i = 0; i < l.size(); ++i)
        if (const size_t at = l[i].find("' panicked at "); at != std::string::npos || (l[i].starts_with("thread ") && has(l[i], " panicked at "))) return {joined(l, i + 1, 3), place_in(l[i])};
    return {};
}
Said libc_assert(const std::vector<std::string>& l) {
    for (const std::string& s : l)
        if (const size_t at = s.find("Assertion "); at != std::string::npos && has(s, "failed")) return {s.substr(at), place_in(s)};
    return {};
}
Said thrown(const std::vector<std::string>& l) {
    for (size_t i = 0; i < l.size(); ++i) {
        const std::string_view s = trim(l[i]);
        const size_t colon = s.find(": ");
        const std::string_view word = s.substr(0, std::min(colon, s.size()));
        if (!(colon != std::string_view::npos && word.ends_with("Error") && !has(word, " ")) && !s.starts_with("expect(")) continue;  // ("AssertionError: ...", Jest's "expect(received).toBe(expected)")
        Said out{std::string(s), {}};
        if (s.starts_with("expect("))
            for (size_t k = i + 1; k < std::min(l.size(), i + 6); ++k)
                if (const std::string_view v = trim(l[k]); v.starts_with("Expected") || v.starts_with("Received")) out.message += " " + std::string(v);
        for (size_t k = i + 1; k < l.size() && out.where.empty(); ++k)
            if (const std::string_view v = trim(l[k]); v.starts_with("at ") || v.starts_with("\xE2\x9D\xAF ")) out.where = place_in(v);
        return out;
    }
    return {};
}

}  // namespace

void stress_message(std::string_view output, int code, std::string* message, std::string* where) {
    message->clear(), where->clear();
    std::vector<std::string> l;
    for (const std::string_view s : str_lines(output)) l.push_back(without_escapes(s, true));
    // CTest's own words around a test's output: what it says went wrong is
    // told apart, and the rest left out.
    std::string judged;
    for (size_t i = 0; i < l.size(); ++i) {
        const size_t stars = l[i].find("***");
        if (stars == std::string::npos || !has(l[i], "Test ") || !has(l[i], "#")) continue;
        judged = std::string(trim(std::string_view(l[i]).substr(stars + 3)));
        if (judged.ends_with(" sec")) judged.erase(judged.find_last_not_of(" .0123456789", judged.size() - 5) + 1);
        size_t end = i + 1;
        while (end < l.size() && !has(l[end], "% tests passed")) ++end;
        l = std::vector<std::string>(l.begin() + static_cast<std::ptrdiff_t>(i) + 1, l.begin() + static_cast<std::ptrdiff_t>(end));
        break;
    }
    Said s;
    for (Said (*const form)(const std::vector<std::string>&) : {sanitizer, assertion_macros, pytest_said, panic, libc_assert, thrown})
        if (s = form(l); !s.message.empty()) break;
    if (code == -1) s.message = "Did not end in its time" + (s.message.empty() ? std::string() : ": " + s.message);
    if (s.message.empty() && !judged.empty() && judged != "Failed") s.message = judged;
    if (const std::string sig = signal_name(code); s.message.empty() && !sig.empty()) s.message = "Ended by " + sig;
    for (size_t i = l.size(); i-- > 0 && s.message.empty();) s.message = std::string(trim(l[i]));
    if (s.message.empty()) s.message = "Exit status " + std::to_string(code);
    if (s.message.size() > 300) {
        size_t cut = 300;
        while (cut > 0 && (static_cast<unsigned char>(s.message[cut]) & 0xC0) == 0x80) --cut;
        s.message.resize(cut);
    }
    *message = std::move(s.message);
    *where = std::move(s.where);
}

// ---------------------------------------------------------------- the page

std::pair<double, double> stress_rate(u32 failed, u32 ended) {
    if (!ended) return {0, 1};
    const double n = ended, p = failed / n, z = 1.959964, z2 = z * z;
    const double mid = (p + z2 / (2 * n)) / (1 + z2 / n), half = z * std::sqrt(p * (1 - p) / n + z2 / (4 * n * n)) / (1 + z2 / n);
    return {failed ? std::max(0.0, mid - half) : 0.0, failed == ended ? 1.0 : std::min(1.0, mid + half)};
}

namespace {

std::string percent(double share) {
    char b[32];
    const double p = share * 100;
    std::snprintf(b, sizeof b, p >= 10 || p == 0 ? "%.0f%%" : p >= 0.1 ? "%.1f%%" : "%.2g%%", p);
    return b;
}

constexpr size_t kRowsShown = 100;  // (of one kind of failure)

}  // namespace

std::vector<std::vector<size_t>> stress_groups(const std::vector<StressFailure>& failures) {
    std::map<std::string, std::vector<size_t>> by;
    for (size_t i = 0; i < failures.size(); ++i) {
        const StressFailure& f = failures[i];
        by[f.where.substr(f.where.rfind('/') + 1) + "\n" + failure_cause(f.message)].push_back(i);
    }
    std::vector<std::vector<size_t>> out;
    for (auto& [cause, of] : by) out.push_back(std::move(of));
    std::ranges::stable_sort(out, [](const auto& a, const auto& b) { return a.size() != b.size() ? a.size() > b.size() : a.front() < b.front(); });
    return out;
}

std::string stress_sum(const StressCount& c) {
    if (!c.failed) return many(c.ended, "run") + " passed";
    return std::to_string(c.failed) + " of " + many(c.ended, "run") + " failed (" + percent(static_cast<double>(c.failed) / std::max(1u, c.ended)) + ")";
}

namespace {

StressPage page_of(const StressState& s, bool keys) {
    StressPage page;
    const auto put = [&](std::string_view t, u8 style) {
        page.off.push_back(static_cast<u32>(page.text.size())), page.style.push_back(style);
        page.text += t;
    };
    const auto end = [&](int failure = -1) {
        page.text += '\n';
        page.rows.push_back({failure});
    };
    constexpr u8 kText = 0, kHead = 3, kQuiet = 4, kGood = 5, kBad = 6;
    const StressCount& c = s.count;
    put("Stress: " + s.name, kHead);
    end();
    StressAsk ask = s.ask;
    if (c.at_once) ask.at_once = c.at_once, ask.per_core = false;
    put(stress_ask_text(ask) + (s.seed ? ", each with seed " + std::to_string(s.seed) : std::string()), kQuiet);
    end();
    end();
    if (c.how == 'b') {
        put("What the test needs set up first (its CTest fixtures) failed, so it was not run", kBad);
        end();
    } else if (c.how == 'n') {
        put("rr cannot record here, so the test was not run" + (s.why.empty() ? std::string() : ": " + s.why), kBad);
        end();
    } else {
        const std::string took = c.seconds ? " in " + many(c.seconds, "second") : std::string();
        put(c.how == 'r' ? "Running: " + std::to_string(c.ended) + " of " + many(s.ask.runs, "run") + took : (c.how == 's' ? "Stopped after " : "") + many(c.ended, "run") + took, kText);
        if (c.ended) {
            put(" \xC2\xB7 ", kQuiet);
            const auto [low, high] = stress_rate(c.failed, c.ended);
            if (c.failed) {
                put(std::to_string(c.failed) + " failed, " + percent(static_cast<double>(c.failed) / c.ended), kBad);
                put(" (95% sure: " + percent(low) + " to " + percent(high) + ")", kQuiet);
            } else {
                put("none failed", kGood);
                put(" (95% sure: fewer than " + percent(high) + " do)", kQuiet);
            }
        }
        end();
    }
    end();
    for (const std::vector<size_t>& of : stress_groups(s.failures)) {
        const StressFailure& f = s.failures[of.front()];
        put(std::to_string(of.size()) + (of.size() == 1 ? " time   " : " times  "), kText);
        if (!f.where.empty()) put(f.where.substr(f.where.rfind('/') + 1) + ": ", kQuiet);
        put(f.message, kBad);
        end(static_cast<int>(of.front()));
        for (size_t k = 0; k < std::min(of.size(), kRowsShown); ++k) {
            const StressFailure& r = s.failures[of[k]];
            char b[96];
            std::snprintf(b, sizeof b, "    seed %-7u run %-7u ", r.seed, r.run);
            put(b, kText);
            const std::string sig = signal_name(r.code);
            put(r.code == -1 ? "stopped after " + std::to_string(s.ask.seconds) + " s" : !sig.empty() ? sig : "exit status " + std::to_string(r.code), kQuiet);
            if (!r.recording.empty()) put("   recorded", kQuiet);
            if (const auto a = std::ranges::find(s.again, r.run, &std::pair<u32, std::string>::first); a != s.again.end()) put("   run again: " + a->second, kHead);
            end(static_cast<int>(of[k]));
        }
        if (of.size() > kRowsShown) {
            put("    and " + std::to_string(of.size() - kRowsShown) + " more", kQuiet);
            end();
        }
        end();
    }
    if (!keys) return page;
    if (!s.failures.empty()) {
        put("Enter runs a seed again, x runs it as many times, d debugs it, v shows what it said", kQuiet);
        if (std::ranges::any_of(s.failures, [](const StressFailure& f) { return !f.recording.empty(); })) put(", r replays its recording", kQuiet);
        end();
    }
    put(c.how == 'r' ? "s stops the runs" : "a runs it all again, e asks how first", kQuiet);
    end();
    return page;
}

constexpr size_t kLogEach = 8u << 10, kLogAll = 40u << 10;  // (of what the failures said, in the log)
constexpr size_t kKeptOutput = 4u << 20;                     // (and in what is kept)
constexpr int kKeptVersion = 1;

}  // namespace

StressPage stress_page(const StressState& s) { return page_of(s, true); }

std::string stress_log(const StressState& s) {
    std::string out = page_of(s, false).text;
    size_t said = 0;
    for (const std::vector<size_t>& of : stress_groups(s.failures)) {
        const StressFailure& f = s.failures[of.front()];
        if (f.output.empty() || said > kLogAll) continue;
        std::string what = f.output;
        if (what.size() > kLogEach) what = "[...]\n" + what.substr(what.find('\n', what.size() - kLogEach) + 1);
        said += what.size();
        out += "---- run " + std::to_string(f.run) + ", seed " + std::to_string(f.seed) + "\n" + what + "\n\n";
    }
    return out;
}

// ---------------------------------------------------------------- as it is kept

std::string stress_kept_json(const StressKept& k, bool failures) {
    const StressState& s = k.state;
    json::Writer w;
    const auto words = [&](const char* name, const std::vector<std::string>& of) {
        w.key(name).begin_array();
        for (const std::string& x : of) w.value(x);
        w.end_array();
    };
    w.begin_object().key("v").value(kKeptVersion).key("name").value(s.name);
    w.key("runs").value(s.ask.runs).key("at_once").value(s.ask.at_once).key("per_core").value(s.ask.per_core).key("busy").value(s.ask.busy).key("seconds").value(s.ask.seconds);
    w.key("first").value(s.ask.first).key("rr").value(s.ask.rr).key("seed").value(k.seed).key("same").value(k.same).key("framework").value(k.framework);
    words("tests", k.tests);
    if (!k.program.empty()) words("program", k.program), w.key("cwd").value(k.cwd);
    if (failures) {
        w.key("ended").value(s.count.ended).key("failed").value(s.count.failed).key("beside").value(s.count.at_once).key("took").value(s.count.seconds).key("how").value(std::string(1, s.count.how));
        if (!s.why.empty()) w.key("why").value(s.why);
        size_t said = 0;
        w.key("failures").begin_array();
        for (const StressFailure& f : s.failures) {
            w.begin_object().key("run").value(f.run).key("seed").value(f.seed).key("code").value(f.code).key("message").value(f.message).key("where").value(f.where);
            if (!f.recording.empty()) w.key("recording").value(f.recording);
            if (said += f.output.size(); said <= kKeptOutput) w.key("output").value(f.output);
            w.end_object();
        }
        w.end_array();
    }
    w.end_object();
    return w.out + "\n";
}

bool stress_kept_read(std::string_view text, StressKept* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return *why = "it is not whole", false;
    const json::Value r = doc.root();
    if (r["v"].integer() != kKeptVersion) return *why = "another version of blit kept it", false;
    const auto num = [](json::Value v, i64 least, i64 most) { return static_cast<u32>(std::clamp<i64>(v.integer(), least, most)); };
    StressKept k;
    StressState& s = k.state;
    s.name = std::string(r["name"].str());
    s.ask.runs = num(r["runs"], 1, 1'000'000), s.ask.at_once = num(r["at_once"], 1, 1024), s.ask.per_core = r["per_core"].boolean(), s.ask.busy = num(r["busy"], 0, 1024);
    s.ask.seconds = num(r["seconds"], 1, 86'400), s.ask.first = r["first"].boolean(), s.ask.rr = r["rr"].boolean();
    k.seed = num(r["seed"], 1, kStressSeeds), k.same = r["same"].boolean();
    s.seed = k.same ? k.seed : 0;
    k.framework = std::string(r["framework"].str()), k.cwd = std::string(r["cwd"].str());
    for (const json::Value v : r["tests"]) k.tests.emplace_back(v.str());
    for (const json::Value v : r["program"]) k.program.emplace_back(v.str());
    if (k.tests.empty() && k.program.empty()) return *why = "it does not say which test it was", false;
    s.count.ended = num(r["ended"], 0, 1'000'000), s.count.failed = num(r["failed"], 0, 1'000'000), s.count.at_once = num(r["beside"], 0, 1 << 20), s.count.seconds = num(r["took"], 0, 1 << 30);
    const std::string_view how = r["how"].str();
    s.count.how = how.size() == 1 && has("dsbn", how) ? how[0] : 's';
    s.why = std::string(r["why"].str());
    for (const json::Value v : r["failures"]) {
        StressFailure f;
        f.run = num(v["run"], 0, 1'000'000), f.seed = num(v["seed"], 1, kStressSeeds), f.code = static_cast<int>(std::clamp<i64>(v["code"].integer(), -1, 255));
        f.message = std::string(v["message"].str()), f.where = std::string(v["where"].str()), f.output = std::string(v["output"].str()), f.recording = std::string(v["recording"].str());
        // (A name in a folder: where the project's own files have its state, anyone wrote this.)
        if (has(f.recording, "/") || f.recording.starts_with('.')) f.recording.clear();
        s.failures.push_back(std::move(f));
    }
    *out = std::move(k);
    return true;
}

}  // namespace blit
