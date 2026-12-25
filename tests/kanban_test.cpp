// The project board (kanban.hpp): comments and tasks as cards in their
// columns, moved by an edit of their own line that git merges as text, and
// the decision records beside them (decisions.hpp).
#include "kanban.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

constexpr const char* kToday = "2026-12-22";

std::string todo(std::string_view line) {
    const std::optional<TodoItem> t = todo_on(line);
    return t ? t->kind + "|" + t->who + "|" + t->text + "|" + t->state + (t->page ? "|page" : "") : "none";
}

// A text's only card (a comment's, else a task's) moved: the line as it is then.
std::string moved(const std::string& text, const char* to, const std::string& now = {}) {
    KanbanCard card;
    if (std::vector<TodoItem> items = todo_in("a.cpp", text); !items.empty()) card = kanban_comment("/p", items[0]);
    else if (std::vector<KanbanCard> cards = kanban_tasks({{"/p/a.md", "a.md", text, {}, {}}}, kToday); !cards.empty()) card = cards[0];
    else return "no card";
    std::string in = now.empty() ? text : now;
    const std::optional<KanbanMove> m = kanban_move(in, card, to, kToday);
    if (!m) return "none";
    size_t at = 0;
    for (u32 l = 0; l < m->line; ++l) at = in.find('\n', at) + 1;
    in.replace(at + m->from, m->to - m->from, m->put);
    return in + (m->again.empty() ? "" : " again " + m->again);
}

std::string laid(Kanban& b, const char* filter = "") {
    kanban_lay(&b, filter);
    std::string out;
    for (const KanbanColumn& c : b.columns) {
        out += (out.empty() ? "" : " | ") + kanban_name(c.state) + ":";
        for (const size_t i : c.cards) out += " " + b.cards[i].text;
    }
    return out;
}

std::string decided(const char* text, int n = 7) {
    const Decision d = decision_read(text, n);
    return d.title + "|" + d.status + "|" + std::to_string(d.state) + "|" + std::to_string(d.line);
}

void comments() {
    check("a state is its last word", todo("x(); // TODO(ada): split this state:doing"), "TODO|ada|split this|doing");
    check("before the comment's end", todo("/* FIXME: leaks state:in-lab */"), "FIXME||leaks|in-lab");
    check("not in the middle", todo("// TODO: check state:idle first"), "TODO||check state:idle first|");
    check("nor with a blank", todo("// TODO: check state: idle"), "TODO||check state: idle|");
    check("no words but it", todo("// TODO state:doing"), "TODO|||doing");
    check("Markdown's comments", todo("<!-- TODO: a picture here -->"), "TODO||a picture here||page");
    check("a heading there is none", todo("# TODO list"), "TODO||list|");
    check("nor code that shows one", todo("`<!-- TODO: x -->`"), "none");

    check("moved: its last word", moved("a;\n\tb(); // TODO(ada): split this\nc;\n", "doing"), "a;\n\tb(); // TODO(ada): split this state:doing\nc;\n");
    check("on again", moved("// TODO: split state:doing\n", "review"), "// TODO: split state:review\n");
    check("back: its line as it was", moved("// TODO: split state:doing\n", "todo"), "// TODO: split\n");
    check("done", moved("# FIXME: x", "done"), "# FIXME: x state:done");
    check("before the comment's end", moved("/* TODO: x */ y();", "doing"), "/* TODO: x state:doing */ y();");
    check("and off again", moved("/* TODO: x state:doing */", "todo"), "/* TODO: x */");
    check("close to its end", moved("/*TODO: x*/", "doing"), "/*TODO: x state:doing */");
    check("no words", moved("// TODO", "doing"), "// TODO state:doing");
    check("no words, a colon", moved("// TODO:  ", "doing"), "// TODO: state:doing  ");
    check("a line that ends as on Windows", moved("// TODO: x\r\ny\r\n", "doing"), "// TODO: x state:doing\r\ny\r\n");
    check("letters of any language", moved("// TODO: gr\xC3\xB6\xC3\x9F", "\xC3\xBC" "ber"), "// TODO: gr\xC3\xB6\xC3\x9F state:\xC3\xBC" "ber");
    check("lines come above it since", moved("// TODO: x\n", "doing", "a\nb\n// TODO: x\n"), "a\nb\n// TODO: x state:doing\n");
    check("the nearest that says so", moved("// TODO: x\n", "doing", "// TODO: x\nb\n// TODO: x\n"), "// TODO: x state:doing\nb\n// TODO: x\n");
    check("moved by someone else since: not moved over it", moved("// TODO: x\n", "doing", "// TODO: x state:review\n"), "none");
}

void tasks() {
    check("a task moved", moved("- [ ] Write it due:2026-12-30\n- a\n", "doing"), "- [ ] Write it due:2026-12-30 state:doing\n- a\n");
    check("on", moved("- [ ] Write state:doing it\n", "review"), "- [ ] Write state:review it\n");
    check("back", moved("- [ ] Write state:doing it\n", "todo"), "- [ ] Write it\n");
    check("done: ticked, and no state", moved("- [ ] Write it state:doing\n", "done"), "- [x] Write it\n");
    check("not done after all", moved("- [x] Write it\n", "doing"), "- [ ] Write it state:doing\n");
    check("only to do again", moved("- [x] Write it\n", "todo"), "- [ ] Write it\n");
    check("one that repeats is to do again", moved("- [ ] Scales every:day due:2026-12-22 state:doing\n", "done"), "- [ ] Scales every:day due:2026-12-23 done:2026-12-22\n again 2026-12-23");
    check("a block's name stays last", moved("- [ ] Write it ^a1b2\n", "doing"), "- [ ] Write it state:doing ^a1b2\n");
    check("in a quote", moved("> 1. [ ] Write it\r\n", "doing"), "> 1. [ ] Write it state:doing\r\n");
    check("changed since", moved("- [ ] Write it\n", "doing", "- [ ] Write them\n"), "none");
    check("ticked since", moved("- [ ] Write it\n", "doing", "- [x] Write it\n"), "none");
    check("a state typed in capitals", moved("- [ ] Write it state:Doing\n", "review"), "- [ ] Write it state:review\n");
}

void columns() {
    Kanban b;
    for (TodoItem& t : todo_in("src/a.cpp", "// TODO: one\n// FIXME: two ADR-7\n// TODO: three state:blocked\n// HACK: four state:done\n")) b.cards.push_back(kanban_comment("/p", std::move(t)));
    const std::vector<KanbanText> notes = {
        {"/p/plan.md", "plan.md", "# Plan\n- [ ] five due:2026-12-24\n- [x] six\n## Camera (ADR 7)\n- [ ] seven state:doing\n### Buffers\n- [ ] eight needs:lexer\n## Rest\n- [ ] nine [the record](docs/adr/0012-no-heap.md)\n```\n- [ ] not one\n```\n", {}, {}},
        {"/p/docs/adr/0012-no-heap.md", "docs/adr/0012-no-heap.md", "# 12. No heap\n- [ ] ten id:lexer\n", {}, {}},
    };
    for (KanbanCard& c : kanban_tasks(notes, kToday)) b.cards.push_back(std::move(c));
    b.decisions = {{"/p/docs/adr/0012-no-heap.md", decision_read("# 12. No heap\n", 12), 0}, {"/p/docs/adr/0007.md", decision_read("# 7. DMA\n", 7), 0}};
    check("the columns, what is due first, then what is broken", laid(b), "To do: five two ADR-7 ten eight nine the record one | Doing: seven | Review: | Blocked: three | Done: six four");
    std::string about;
    for (const KanbanCard& c : b.cards)
        for (const int n : c.named) about += c.text + ":" + std::to_string(n) + " ";
    check("what each is about: its line, the headings over it, the record it is in", about, "two ADR-7:7 seven:7 eight:7 nine the record:12 ten:12 ");
    check("the decisions by number, with their open cards", std::to_string(b.decisions[0].is.number) + ":" + std::to_string(b.decisions[0].open) + " " + std::to_string(b.decisions[1].is.number) + ":" + std::to_string(b.decisions[1].open), "7:3 12:2");
    const auto eight = std::ranges::find(b.cards, std::string("eight"), &KanbanCard::text);
    check("one that waits says for what", eight->todo.why, "Waits for: ten");
    check("filtered by a word of its file", laid(b, "A.CPP fixme"), "To do: two ADR-7 | Doing: | Review: | Blocked: | Done:");
    check("by a decision, whole", laid(b, "adr-1"), "To do: | Doing: | Review: | Blocked: | Done:");
    check("by a decision", laid(b, "adr-12"), "To do: ten nine the record | Doing: | Review: | Blocked: | Done:");
    check("a state's names", kanban_name("todo") + ", " + kanban_name("in-lab") + ", " + kanban_state(" In lab! ") + ", " + kanban_state("To do") + ", " + kanban_state("?"), "To do, In lab, in-lab, todo, ");
}

// Of the notes, only the tasks about the project.
void of_project() {
    const std::string root = "/home/x/blit";
    const std::vector<KanbanText> notes = {
        {"/n/projects/Blit.md", "projects/Blit.md", "- [ ] by its name\n", "blit", root},
        {"/n/ideas.md", "ideas.md", "#blit/ui\n- [ ] with a tag\n", "blit", root},
        {"/n/Inbox.md", "Inbox.md", "- [ ] tagged #blit\n- [ ] by a link ([a.cpp:3](/home/x/blit/a.cpp#L3))\n- [ ] a blitter\n- [x] done\n", "blit", root},
    };
    u32 others = 0;
    std::string out;
    for (const KanbanCard& c : kanban_tasks(notes, kToday, &others)) out += c.text.substr(0, 9) + ", ";
    check("only those about it", out + std::to_string(others), "by its na, with a ta, tagged #b, by a link, 1");
}

void decisions() {
    check("Nygard's", decided("# 7. Use DMA for the camera\n\nDate: 2026-01-02\n\n## Status\n\nAccepted\n\n## Context\n"), "Use DMA for the camera|Accepted|2|6");
    check("superseded, a link", decided("# ADR-0007: Use DMA\n## Status\nSuperseded by [ADR-9](0009-cache.md).\n"), "Use DMA|Superseded by ADR-9|3|2");
    check("MADR's front matter", decided("---\nstatus: \"proposed\"\ndate: 2026-01-02\n---\n# Use DMA\n\n## Status quo\nBad\n"), "Use DMA|proposed|1|1");
    check("a line of its own", decided("# Use DMA\n\n* **Status:** Rejected\n* Deciders: x\n"), "Use DMA|Rejected|3|2");
    check("under the heading, with its name", decided("# ADR 7 - DMA\n## Status\nStatus: approved\n"), "DMA|approved|2|2");
    check("it does not say", decided("# 2026 roadmap\n```\nStatus: accepted\n```\n"), "2026 roadmap||0|0");
    check("a word of its own", decided("# DMA\nStatus: Parked\n"), "DMA|Parked|0|1");
    std::string files;
    for (const char* f : {"0007-use-dma.md", "docs/adr/adr-12.md", "README.md", "0000-template.md", "0003.txt"}) files += std::to_string(decision_number(f)) + " ";
    check("the records' files", files, "7 12 -1 -1 -1 ");
    std::string named;
    for (const int n : decisions_named("see ADR-7, adr_12 (ADR 0003), quadr4 and ADRs")) named += std::to_string(n) + " ";
    check("named in a line", named, "7 12 3 ");
    check("at the cursor", std::to_string(decision_named("ADR-7 and ADR-12", 12)) + " " + std::to_string(decision_named("ADR-7 and ADR-12", 7)) + " " + std::to_string(decision_named("ADR-7 and ADR-12", std::string_view::npos)), "12 -1 7");
}

}  // namespace

int main() {
    comments();
    tasks();
    columns();
    of_project();
    decisions();
    if (!failures) std::printf("kanban: all as expected\n");
    return failures ? 1 : 0;
}
