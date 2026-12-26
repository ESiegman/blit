// Terminals that outlive blit (termkeep.hpp, keptoutput.hpp): what a kept
// terminal's program wrote gives a new terminal the same screen, history
// and modes, also once the oldest of it has been let go of; and a keeper
// itself, this test started again as one: its program goes on with no blit,
// is joined again with what it wrote meanwhile and its exit status, by one
// blit at a time, and ends when it is told to or has been idle.
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>

#include "keptoutput.hpp"
#include "term.hpp"
#include "termkeep.hpp"

using namespace blit;

namespace {

int failed = 0, passed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) {
        ++passed;
        return;
    }
    std::printf("FAIL: %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
void check(const std::string& what, bool got) { check(what, got ? "yes" : "no", "yes"); }

// All that is on a terminal's screen, and its modes.
std::string seen(const Term& t) {
    std::string s;
    for (u32 r = 0; r < t.rows(); ++r) {
        for (u32 c = 0; c < t.cols(); ++c) {
            const TermCell& x = t.at(r, c);
            s += "[";
            if (x.attr & TermCell::kWideTail) s += "tail";
            else if (!(x.attr & TermCell::kPad)) term_append_utf8(&s, x.cp);
            char more[64];
            std::snprintf(more, sizeof more, " %x %x %x", x.fg, x.bg, x.attr);
            if (x.cp != ' ' || x.fg || x.bg || x.attr) s += more;
            if (x.link) s += " " + t.link(x.link);
            s += "]";
        }
        s += "\n";
    }
    s += "cursor " + std::to_string(t.cursor_row()) + "," + std::to_string(t.cursor_col()) + (t.cursor_visible() ? "" : " hidden") + " shape " + std::to_string(t.cursor_shape());
    s += " alt " + std::to_string(t.alt_screen()) + " keys " + std::to_string(t.app_cursor_keys()) + " " + std::to_string(t.kitty_keys()) + " " + std::to_string(t.modify_other_keys());
    for (const bool alt : {false, true})
        for (const u32 flags : t.kitty_keys_stack(alt)) s += (alt ? " alt+" : " main+") + std::to_string(flags);
    s += " paste " + std::to_string(t.bracketed_paste()) + " mouse " + std::to_string(t.mouse_mode()) + " " + std::to_string(t.mouse_sgr()) + " focus " + std::to_string(t.focus_events());
    s += " title " + t.title() + " cwd " + t.cwd();
    char pen[64];
    std::snprintf(pen, sizeof pen, " pen %x %x %x", t.pen().fg, t.pen().bg, t.pen().attr);
    return s + pen;
}

std::string history(const Term& t) {
    std::string s;
    for (size_t i = 0; i < t.history(); ++i) s += Term::line_text(t.history_line(i).data(), static_cast<u32>(t.history_line(i).size())) + "\n";
    return s;
}

Term made(const std::vector<KeptPiece>& pieces, size_t scrollback = 10000) {
    Term t(80, 24, scrollback);
    for (const KeptPiece& p : pieces) {
        if (p.cols) t.resize(p.cols, p.rows);
        t.feed(p.bytes);
    }
    return t;
}

void screens() {
    const struct {
        const char* what;
        std::string fed;
    } cases[] = {
        {"nothing", ""},
        {"lines", "one\r\ntwo\r\n  three"},
        {"colours", "\x1b[31mred\x1b[1;4;48;5;200m on pink\x1b[0m \x1b[38;2;1;2;3mrgb\x1b[7mback\x1b[0;2mdim"},
        {"a blank row in a colour", "\x1b[44m\x1b[2K\r\n\x1b[Kx\x1b[0m\r\ny"},
        {"a line that wraps, and one as wide as the screen", "abcdefghijklmnopqrstuvwxyz0123456789\r\n01234567890123456789\r\nz"},
        {"wide characters, one that does not fit", "\xE4\xBD\xA0\xE5\xA5\xBD abcdefghijklmn\xE4\xBD\xA0\xE5\xA5\xBD\r\ne\xCC\x81!"},
        {"links", "\x1b]8;;http://a.b/c\x1b\\here\x1b]8;;\x1b\\ and \x1b]8;;file:///x\x1b\\there\r\n!"},
        {"a full-screen program's", "shell\r\n\x1b[?1049h\x1b[?25l\x1b[?1h\x1b[?1002h\x1b[?1006h\x1b[2;3Hmenu\x1b[5 q\x1b[>1u"},
        {"keys asked for twice, on each screen", "\x1b[>1u\x1b[>5u$ vi\r\n\x1b[?1049h\x1b[>3u\x1b[>31uvi"},
        {"modes, title and folder", "\x1b[?2004h\x1b[?1004h\x1b[>4;2m\x1b]2;a title\x07\x1b]7;file:///tmp/a%20b%25\x07$ "},
        {"the pen", "x\x1b[3;33m"},
        {"scrolled", "1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n7\r\n8\r\n9"},
    };
    for (const auto& c : cases) {
        Term a(20, 6, 0);
        a.feed(c.fed);
        Term b(20, 6, 0);
        b.feed(term_screen_bytes(a));
        check(std::string("a screen written again: ") + c.what, seen(b), seen(a));
    }
}

void outputs() {
    // As it came, and in one go: the same terminal, sizes and all.
    KeptOutput o(20, 6);
    Term t(20, 6);
    auto fed = [&](const std::string& s, u64 at) { o.wrote(s, at), t.feed(s); };
    fed("$ make\r\n", 1);
    for (int i = 0; i < 40; ++i) fed("[" + std::to_string(i) + "/40] a line of a build that wraps\r\n", 1000 + static_cast<u64>(i));
    o.resized(31, 8, 5000), t.resize(31, 8);
    o.resized(30, 8, 6000), t.resize(30, 8);
    fed("\x1b[32mdone\x1b[0m\r\n$ ", 1'000'000'000);
    const Term again = made(o.all());
    check("what was kept: the screen", seen(again), seen(t));
    check("the history", history(again), history(t));
    const std::vector<KeptPiece> all = o.all();
    check("the last piece came when it came", std::to_string(all.back().at_ns), "1000000000");

    // Its commands' times are when they ran, not when it is fed what they wrote.
    KeptOutput timed(20, 6);
    timed.wrote("\x1b]133;A\x07$ \x1b]133;B\x07make\r\n\x1b]133;C\x07", 7'000'000'000);
    timed.wrote("built\r\n\x1b]133;D;0\x07", 12'000'000'000);
    Term later(20, 6);
    for (const KeptPiece& p : timed.all()) {
        later.set_clock(p.at_ns);
        later.feed(p.bytes);
    }
    check("a command's time as it was", later.commands().empty() ? "none" : std::to_string(later.commands().front().took_ns()), "5000000000");

    // The oldest let go of: the screen right all the same, the latest lines there.
    KeptOutput few(20, 6, 200'000);
    Term whole(20, 6);
    auto both = [&](const std::string& s) { few.wrote(s, 1), whole.feed(s); };
    both("\x1b[?2004h\x1b]2;long\x07");
    for (int i = 0; i < 40'000; ++i) both("\x1b[3" + std::to_string(i % 8) + "mline " + std::to_string(i) + " \xE4\xBD\xA0\x1b[0m\r\n");
    check("no more is kept than asked", few.bytes() <= 200'000 + 65'536 && few.bytes() > 100'000);
    const Term late = made(few.all());
    check("with the oldest gone: the screen and modes", seen(late), seen(whole));
    const std::string h = history(late), w = history(whole);
    check("and the latest of the history", h.size() > 20'000 && w.ends_with(h.substr(h.find('\n') + 1)) );

    // A full-screen program's screen, drawn once long ago and changed in one place since.
    KeptOutput full(20, 6, 100'000);
    Term menu(20, 6);
    auto drawn = [&](const std::string& s) { full.wrote(s, 1), menu.feed(s); };
    drawn("\x1b[?1049h\x1b[1;1Hthe menu\x1b[6;1Hits foot\r\n");
    for (int i = 0; i < 40'000; ++i) drawn("\x1b[3;5H" + std::to_string(i) + "\x1b[4;1H\n");
    check("a full-screen program's screen, though its start has gone", seen(made(full.all())), seen(menu));
}

std::string self;

// What a joined terminal's program writes until `want` has come (10 s at most), onto t.
bool read_until(KeptLink& l, Term& t, const std::string& want) {
    for (int i = 0; i < 200; ++i) {
        std::string all = history(t);
        for (u32 r = 0; r < t.rows(); ++r) all += t.row_text(r) + "\n";
        if (all.find(want) != std::string::npos) return true;
        pollfd p{l.out(), POLLIN, 0};
        if (::poll(&p, 1, 50) <= 0) continue;
        char buf[4096];
        const ssize_t k = ::read(l.out(), buf, sizeof buf);
        if (k <= 0) return false;
        t.feed(std::string_view(buf, static_cast<size_t>(k)));
    }
    return false;
}
Term past(KeptLink& l) {
    Term t;
    for (KeptPiece p; l.past(&p);) {
        if (p.cols) t.resize(p.cols, p.rows);
        t.feed(p.bytes);
    }
    return t;
}
void let_go(std::shared_ptr<KeptLink>& l) {
    ::close(l->tty()), ::close(l->out());
    l.reset();
}
bool in_time(const std::function<bool()>& so) {
    for (int i = 0; i < 200; ++i) {
        if (so()) return true;
        ::usleep(50'000);
    }
    return false;
}
const KeptInfo* one(const std::vector<KeptInfo>& all, const std::string& id) {
    for (const KeptInfo& i : all)
        if (i.id == id) return &i;
    return nullptr;
}
bool gone(const std::string& id) {
    return in_time([&] { return !one(kept_list(), id); });
}

void keepers(const std::string& dir) {
    std::string why;
    // A build: it waits for a file, blit goes, the file comes.
    KeepSpec s;
    s.argv = {"/bin/sh", "-c", "echo started in ${PWD##*/} as $WHO; while [ ! -e go ]; do sleep 0.05; done; echo built; read x; echo got $x; exit 3"};
    s.env = {"WHO=me"};
    s.cwd = dir;
    s.cols = 60, s.rows = 10;
    s.command = "make all", s.title = "Build", s.root = "/a/b", s.idle_s = 3600;
    const std::string id = kept_start(self, s, &why);
    check("a keeper started", id.empty() ? why : "yes", "yes");
    std::shared_ptr<KeptLink> l = KeptLink::join(id, &why);
    check("joined", l != nullptr);
    if (!l) return;
    Term t = past(*l);
    check("its size", std::to_string(t.cols()) + "x" + std::to_string(t.rows()), "60x10");
    check("its program's output, in its folder with its environment", read_until(*l, t, "started in " + dir.substr(dir.rfind('/') + 1) + " as me"));  // (the folder's name alone: its whole path may wrap)
    check("another cannot join it meanwhile", KeptLink::join(id, &why) ? "joined" : why, "another blit window has it");
    l->resize(50, 12, 500, 240);
    l->belongs("/c", 60);
    std::vector<KeptInfo> all;
    check("listed", in_time([&] {
              all = kept_list();
              const KeptInfo* i = one(all, id);
              return i && i->root == "/c";
          }));
    if (const KeptInfo* i = one(all, id)) {
        check("as it is", i->title + "|" + i->command + "|" + i->cwd + "|" + std::to_string(i->idle_s) + (i->joined ? "|joined" : "") + (i->working() ? "|working" : ""),
              "Build|make all|" + dir + "|60|joined|working");
        check("its keeper is not its program", i->keeper > 0 && i->pid > 0 && i->keeper != i->pid);
    }
    let_go(l);
    check("let go of", in_time([&] {
              all = kept_list();
              const KeptInfo* i = one(all, id);
              return i && !i->joined;
          }));
    if (FILE* f = std::fopen((dir + "/go").c_str(), "w")) std::fclose(f);
    // (Not joined until it has written: what it does with no blit there.)
    ::usleep(500'000);
    l = KeptLink::join(id, &why);
    check("joined again", l != nullptr);
    if (!l) return;
    t = past(*l);
    check("with what it wrote before and since", t.row_text(0).starts_with("started in") && read_until(*l, t, "built"));
    check("and the size it was given", std::to_string(t.cols()) + "x" + std::to_string(t.rows()), "50x12");
    check("typed into", ::write(l->tty(), "hello\n", 6) == 6 && read_until(*l, t, "got hello"));
    char c;
    check("its output's end", in_time([&] { return ::read(l->out(), &c, 1) == 0; }));
    check("how it went", std::to_string(l->wait_end({})), "3");
    let_go(l);
    check("seen to have ended: gone", gone(id));

    // One that ends with no blit there: a command's end is kept to be seen, a shell's is not.
    s.argv = {"/bin/sh", "-c", "echo bye; exit 4"};
    const std::string ends = kept_start(self, s, &why);
    check("a command's end waits to be seen", in_time([&] {
              all = kept_list();
              const KeptInfo* i = one(all, ends);
              return i && i->ended && i->status == 4;
          }));
    l = KeptLink::join(ends, &why);
    check("and is", l && past(*l).row_text(0) == "bye" && l->wait_end({}) == 4);
    if (l) let_go(l);
    check("then it has gone", gone(ends));
    s.command.clear();
    s.argv = {"/bin/sh", "-c", "exit 0"};
    check("a shell that left by itself keeps nothing", gone(kept_start(self, s, &why)));

    // Idle, with no blit: a shell at its prompt ends, a command at work does not.
    s.idle_s = 1;
    s.argv = {"/bin/sh", "-c", "read x"};
    const std::string idle = kept_start(self, s, &why);
    s.command = "sleep";
    s.argv = {"/bin/sh", "-c", "sleep 60"};
    const std::string works = kept_start(self, s, &why);
    check("an idle shell ends after its time", gone(idle));
    ::usleep(700'000);
    all = kept_list();
    const KeptInfo* w = one(all, works);
    check("a command at work does not", w && !w->ended);
    // Ended from the list, though it takes no notice of a hangup.
    const i64 pid = w ? w->pid : 0;
    check("ended when told to", kept_end(works) && gone(works));
    check("with its program", pid > 0 && in_time([&] { return ::kill(static_cast<pid_t>(pid), 0) != 0; }));
    s.argv = {"/bin/sh", "-c", "trap '' HUP TERM; echo deaf; while :; do sleep 0.1; done"};
    const std::string deaf = kept_start(self, s, &why);
    l = KeptLink::join(deaf, &why);
    if (l) {
        t = past(*l);
        check("one deaf to a hangup", read_until(*l, t, "deaf"));
        l->end(false);
        check("is killed", std::to_string(l->wait_end({})), "137");
        let_go(l);
    }
    check("and goes", gone(deaf));

    // A lot, faster than it is read, and all of the end of it there.
    s.argv = {"/bin/sh", "-c", "i=0; while [ $i -lt 30000 ]; do echo line $i; i=$((i+1)); done; echo the end"};
    const std::string lots = kept_start(self, s, &why);
    l = KeptLink::join(lots, &why);
    if (l) {
        t = past(*l);
        ::usleep(200'000);
        check("a lot of output", read_until(*l, t, "the end"));
        let_go(l);
    }
    (void)kept_end(lots);
    check("tidied up", gone(lots));

    // A keeper killed: its name is tidied up, and what it held is let go of.
    s.argv = {"/bin/sh", "-c", "sleep 60"};
    const std::string dies = kept_start(self, s, &why);
    l = KeptLink::join(dies, &why);
    if (l) {
        ::kill(static_cast<pid_t>(l->info().keeper), SIGKILL);
        (void)past(*l);
        check("a keeper that has gone cannot say how it went", std::to_string(l->wait_end({})), "-1");
        ::kill(-static_cast<pid_t>(l->info().pid), SIGKILL);
        let_go(l);
    }
    check("and is not listed", gone(dies));
    s.argv = {"/bin/sh", "-c", "true"};
    s.cwd = dir;
    check("no keeper: said", kept_start("/no/such/blit", s, &why).empty() && !why.empty());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && !std::strcmp(argv[1], "--keep-terminal")) return keep_terminal_main();
    self = argv[0];
    screens();
    outputs();
    std::string dir = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp";
    dir += "/keepXXXXXX";
    if (!::mkdtemp(dir.data())) return std::perror("mkdtemp"), 1;
    ::setenv("BLIT_STATE_DIR", (dir + "/state").c_str(), 1);
    char real[4096];
    if (::realpath(dir.c_str(), real)) dir = real;
    keepers(dir);
    if (failed) std::printf("termkeep: %d failed, %d passed\n", failed, passed);
    else std::printf("termkeep: all %d passed\n", passed);
    return failed != 0;
}
