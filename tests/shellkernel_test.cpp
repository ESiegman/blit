// A shell that runs a note's cells (src/editor/shellkernel.hpp): what is
// written to it, what it says cut anywhere, its variables; and each shell
// there is here (bash, zsh, sh) run with cells that fail, are left open,
// read, and are interrupted.
#include <signal.h>
#include <unistd.h>

#include <cstdio>
#include <string>

#include "process.hpp"
#include "shellkernel.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// What was said, in a line: each cell's text joined.
static std::string said(const std::vector<ShellTalk::Said>& all) {
    std::string out;
    bool text = false;
    for (const ShellTalk::Said& s : all) {
        if (s.kind != ShellTalk::Said::kText) text = false;
        switch (s.kind) {
            case ShellTalk::Said::kReady: out += "ready(" + s.text + "," + std::to_string(s.pid) + ")"; break;
            case ShellTalk::Said::kStart: out += "start" + std::to_string(s.cell) + " "; break;
            case ShellTalk::Said::kText: out += text ? s.text : "text:" + s.text; text = true; break;
            case ShellTalk::Said::kDone: out += " done" + std::to_string(s.cell) + "=" + std::to_string(s.status) + " "; break;
            case ShellTalk::Said::kVariables: out += "vars" + std::to_string(s.cell) + " " + std::to_string(s.count) + ":" + s.text; break;
        }
    }
    return out;
}

static std::string mark(int n, int status) { return "\x1e" "T0 " + std::to_string(n) + " " + std::to_string(status) + "\x1e"; }

// The same words, whole and cut after every byte.
static void talk(const char* what, const std::string& bytes, const std::string& want) {
    for (const size_t piece : {bytes.size(), size_t{1}, size_t{7}}) {
        ShellTalk t("T0");
        t.hello();
        t.run(41, "a");
        t.run(42, "b");
        t.variables(9);
        std::vector<ShellTalk::Said> all;
        for (size_t at = 0; at < bytes.size(); at += piece)
            for (ShellTalk::Said& s : t.heard(std::string_view(bytes).substr(at, piece))) all.push_back(std::move(s));
        check(std::string(what) + ", " + std::to_string(piece) + " bytes at a time", said(all), want);
    }
}

// A shell's words read again by another, from the notes kept beside them
// (kernelkeep.hpp): as the first would have, and what is asked next has a
// number no cell left for later has.
static void again() {
    ShellTalk first("T0");
    std::string notes;
    first.hello(), notes += first.note();
    first.run(41, "a"), notes += first.note();
    std::vector<CellTalk::Later> later = {{43, "c", {}, {}}, {44, "e", {}, {}}};
    first.later(&later);
    check("a line for later", std::to_string(later[0].bytes.starts_with(first.ask()) && later[0].bytes.find("'c'") != std::string::npos), "1");
    const int n = std::atoi(later[0].note.c_str());
    check("  has its own number, as the next has", std::to_string(std::atoi(later[1].note.c_str()) - n), "1");
    ShellTalk second("T0");
    second.recall(notes + later[0].note);
    const auto hear = [&](const std::string& bytes) {
        const std::vector<ShellTalk::Said> all = second.heard(bytes);
        return said(all);
    };
    check("what came before, read again", hear("\nbash 5.2.21(1)-release\n77\n" + mark(1, 0) + "HOME=/root\n" + mark(2, 0) + "one\n" + mark(3, 0) + "later\n" + mark(n, 0)),
          "ready(bash 5.2.21(1)-release,77)start41 text:one\n done41=0 start43 text:later\n done43=0 ");
    second.recalled();
    const std::string next = second.run(7, "d");
    const int own = std::atoi(next.substr(second.ask().size()).c_str());
    check("then a cell of its own, numbered past those", std::to_string(own > n), "1");
    check("  read as its own", hear("two" + mark(own, 4)), "start7 text:two done7=4 ");
    check("notes that make no sense", (second.recall("x;;9 9 9;12"), hear("three" + mark(own, 4))), "");
}

static std::string value(std::string_view quoted) {
    int words = 0;
    const std::string v = shell_value_read(quoted, &words);
    return v + "/" + std::to_string(words);
}

static void words() {
    const std::string start = "bash: no job control in this shell\nbash 5.2.21(1)-release\n77\n" + mark(1, 0) + "HOME=/root\nPATH=/bin\n" + mark(2, 0);
    talk("two cells and the variables",
         start + "one\ntwo" + mark(3, 0) + "h\xC3\xA9 \x1eT not a mark\n" + mark(4, 3) + "HOME=/root\nPATH=/usr/bin\nLINENO=4\nn=12\nwords=([0]=\"a b\" [1]=\"c\")\nx=$'it\\'s\\ntwo'\n" + mark(5, 0),
         "ready(bash 5.2.21(1)-release,77)start41 text:one\ntwo done41=0 start42 text:h\xC3\xA9 \x1eT not a mark\n done42=3 "
         "vars9 4:name,type,shape,value\nPATH,text,\"\",\"/usr/bin\"\nn,number,\"\",\"12\"\nwords,list,\"(2)\",\"'a b' c\"\nx,text,\"\",\"it's\xE2\x8F\x8Etwo\"\n");
    talk("a cell that prints nothing, and a prompt with nothing asked", start + mark(3, 0) + mark(3, 130) + mark(4, 130), "ready(bash 5.2.21(1)-release,77)start41  done41=0 start42  done42=130 ");
    const std::string grumble = "bash: [3880: 2 (255)] tcsetattr: Inappropriate ioctl for device\n";
    talk("bash's words of a program ended by a signal", start + "one\nba" + grumble + "sh: [1] bash: [2: 3" + mark(3, 0) + grumble + "bash" + mark(4, 0),
         "ready(bash 5.2.21(1)-release,77)start41 text:one\nbash: [1] bash: [2: 3 done41=0 start42 text:bash done42=0 ");
    talk("  a Mac's bash 3.2 too", start + "one\nsh: [25704: 4] tcsetattr: Inappropriate ioctl for device\n" + mark(3, 0), "ready(bash 5.2.21(1)-release,77)start41 text:one\n done41=0 start42 ");
    talk("a shell that does not say what it is", "$ $ \n9\n" + mark(1, 0), "ready(sh,9)");

    check("dash's quotes", value("'it'\"'\"'s'"), "it's/-1");
    check("zsh's list", value("( 'a b' c )"), "'a b' c/2");
    check("an empty list", value("()"), "/0");
    const auto set = shell_set_read("a='x\ny=2\n'\nf () \n{ \n}\nb=\nc=$'q\\'\\n'\n");
    std::string all;
    for (const auto& [k, v] : set) all += k + "=[" + v + "]";
    check("values over several lines", all, "a=['x\ny=2\n']b=[]c=[$'q\\'\\n']");
}

struct Shell {
    Process p;
    ShellTalk t{"Tq7"};
    bool ok = false;
    explicit Shell(const std::string& name) {
        ProcessSpec s;
        s.argv = {"/bin/sh", "-c", ShellTalk::command(name)};
        s.in = s.out = s.err = Stdio::kPipe;
        s.session = true;
        ok = process_start(s, &p);
        if (ok) write(t.hello());
    }
    ~Shell() {
        if (!ok) return;
        process_kill(p, SIGKILL);
        process_wait(p.pid);
        ::close(p.in), ::close(p.out), ::close(p.err);
    }
    void write(const std::string& line) const {
        for (size_t at = 0; at < line.size();) {
            const ssize_t k = ::write(p.in, line.data() + at, line.size() - at);
            if (k <= 0) return;
            at += static_cast<size_t>(k);
        }
    }
    // What it says until what `kind` is of comes.
    std::vector<ShellTalk::Said> until(ShellTalk::Said::Kind kind) {
        std::vector<ShellTalk::Said> all;
        char buf[4096];
        for (ssize_t k; (k = ::read(p.out, buf, sizeof buf)) > 0;) {
            for (ShellTalk::Said& s : t.heard({buf, static_cast<size_t>(k)})) all.push_back(std::move(s));
            if (!all.empty() && all.back().kind == kind) return all;
        }
        return all;
    }
    // A cell run: what it printed and its status.
    std::string cell(const std::string& code, bool interrupted = false) {
        write(t.run(5, code));
        if (interrupted) {
            ::usleep(400'000);
            ::kill(-p.pid, SIGINT);
        }
        std::string out;
        int status = -1;
        for (const ShellTalk::Said& s : until(ShellTalk::Said::kDone)) {
            if (s.kind == ShellTalk::Said::kText) out += s.text;
            if (s.kind == ShellTalk::Said::kDone) status = s.status;
        }
        return out + "=" + std::to_string(status);
    }
};

static bool there(const std::string& name) {
    ProcessSpec s;
    s.argv = {"/bin/sh", "-c", "command -v " + name};
    std::string out;
    return process_run(s, &out) == 0;
}

static void live(const std::string& name) {
    if (!there(name)) {
        std::printf("%s: not here\n", name.c_str());
        return;
    }
    ::alarm(60);
    Shell s(name);
    const std::vector<ShellTalk::Said> began = s.until(ShellTalk::Said::kReady);
    check(name + ": it says what it is", std::to_string(!began.empty() && began.back().pid == s.p.pid && (name == "sh" || began.back().text.starts_with(name + " "))), "1");
    check(name + ": what a cell sets", s.cell("x=5; list='a b'\nf() { echo \"f $1 it's\"; }\ncd /; echo hi; false"), "hi\n=1");
    check(name + ": is there in the next", s.cell("f $x\npwd"), "f 5 it's\n/\n=0");
    check(name + ": no newline at its end, and !", s.cell("printf 'wow! !x'"), "wow! !x=0");
    const std::string open = s.cell("if then");
    check(name + ": a syntax error is that cell's", std::to_string(!open.empty() && !open.ends_with("=0") && open.size() > 5), "1");
    const std::string quote = s.cell("echo 'open\n\necho more");
    check(name + ": a quote left open is that cell's", std::to_string(!quote.ends_with("=0") && !quote.ends_with("=-1")), "1");
    check(name + ": the shell is as it was", s.cell("echo \"$x\""), "5\n=0");
    check(name + ": a program of a pipe ended by its closing", s.cell("seq 1 200000 | sort -rn | head -2"), "200000\n199999\n=0");
    check(name + ": its input is empty", s.cell("cat; echo read"), "read\n=0");
    check(name + ": errors in their place", s.cell("echo a; echo b >&2; echo c"), "a\nb\nc\n=0");
    check(name + ": the last line a comment", s.cell("echo a # and no more"), "a\n=0");
    const std::string unset = s.cell("echo ${nothing:?is not set}; echo never");
    check(name + ": an unset name ends the cell only", std::to_string(unset.find("is not set") != std::string::npos && unset.find("never") == std::string::npos), "1");
    const std::string sleeping = s.cell("echo on; sleep 30; echo never", true);
    check(name + ": a program interrupted", std::to_string(sleeping.starts_with("on\n") && sleeping.find("never") == std::string::npos && !sleeping.ends_with("=0")), "1");  // (130; bash 3.2: 1)
    const std::string turning = s.cell("while :; do :; done; echo never", true);
    check(name + ": a loop interrupted", std::to_string(turning.find("never") == std::string::npos && !turning.ends_with("=0")), "1");  // (zsh: 2 or 130)
    check(name + ": its own prompt is not its cells'", s.cell("PS1='$ '; echo $x"), "5\n=0");
    s.write(s.t.variables(3));
    const std::string vars = said(s.until(ShellTalk::Said::kVariables));
    check(name + ": what the cells set, and nothing else", vars, "vars3 2:name,type,shape,value\nlist,text,\"\",\"a b\"\nx,number,\"\",\"5\"\n");
    check(name + ": set -x says nothing of blit", std::to_string(s.cell("set -x").find("__blit") == std::string::npos && s.cell("echo q").find("__blit") == std::string::npos), "1");
    s.cell("set +x");
    s.write(s.t.run(5, "set -e; false; echo never"));
    const std::vector<ShellTalk::Said> ended = s.until(ShellTalk::Said::kReady);  // (the shell ends: its pipe closes)
    check(name + ": set -e ends the shell", std::to_string(said(ended).find("never") == std::string::npos), "1");
    ::alarm(0);
}

int main() {
    words();
    again();
    for (const char* name : {"bash", "zsh", "sh"}) live(name);
    std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
