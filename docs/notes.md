# Notes

A folder of Markdown files, for what you learn: classes, topics, research.
Each note is a plain `.md` file, so git, a sync program or any other editor
works with the same folder.

On this page:

- [The notes folder](#the-notes-folder)
- [Several folders of notes](#several-folders-of-notes)
- [The Notes window](#the-notes-window)
- [Writing notes](#writing-notes)
- [Live note editing](#live-note-editing)
- [Daily notes](#daily-notes)
- [Templates](#templates)
- [Tasks](#tasks)
- [The project board](#the-project-board)
- [Cards](#cards)
- [The time grid](#the-time-grid)
- [Moving and archiving](#moving-and-archiving)
- [Links between notes](#links-between-notes)
- [The notes about where you are](#the-notes-about-where-you-are)
- [Links to one block](#links-to-one-block)
- [Requirements, and the code that meets them](#requirements-and-the-code-that-meets-them)
- [Checking the notes](#checking-the-notes)
- [Pictures, files and embeds](#pictures-files-and-embeds)
- [Properties](#properties)
- [Queries](#queries)
- [Notes as a table](#notes-as-a-table)
- [Live results](#live-results)
- [Capturing a note from code](#capturing-a-note-from-code)
- [Comments put into notes](#comments-put-into-notes)
- [What is written in a note](#what-is-written-in-a-note)
- [Code in cells](#code-in-cells)
- [Running cells](#running-cells)
- [Jupyter notebooks as notes](#jupyter-notebooks-as-notes)
- [Finding in notes](#finding-in-notes)
- [The index](#the-index)

## The notes folder

Notes are in `~/Notes`, in any folders inside it, unless
`blit.opt.notes.folder` (Settings, or `init.lua`) names another. It is a
folder of this machine. The first time the Notes window opens, or a first
note is made, blit makes it, if the folder it is to be in is there. Files and
folders whose names start with a dot (`.git`) are left out.

```lua
blit.opt.notes.folder = "~/Documents/Notes"
```

A note opens, is edited and is saved like any other file, and has its
[preview](files.md#markdown-preview).

## Several folders of notes

Other folders can be open beside the notes folder: a folder of papers you
share, a course's, the notes of a project. Each is read, searched and
changed as the notes folder is, has an index of its own, and is allowed only
what you let it.

**Add a folder of notes…** (`\NA`) asks for the folder, then for its name,
which is how links to its notes say it. **Notes folders…** (`\NO`) lists
those open, with what each is allowed at the right. Choosing one lets its
notes run or link, stops them, or takes the folder out of the list, which
deletes nothing in it. The list is kept in
[blit's cache](install.md#where-blit-keeps-things), for every window on this
machine, never in the folders. A folder that is not there now (a drive that
is not mounted) stays in the list and comes back with it.

| Allowed | Until then |
|---|---|
| **Its notes may run**: language servers, formatters and notebook kernels for its files, and git, which looks for the code a [comment's note](#comments-put-into-notes) is about | None is started for a file in it. What needs one says so |
| **Its notes may link to the other folders** | They see nothing of the others: no name is offered after `[[`, no link or embed of theirs goes there, and the Links tab does not list what the others say of them. Nor do they show or keep the [results](#live-results) of your projects, only the copies saved in their folder |

A folder added may do neither, whatever its files say. The notes folder may
do both, until you say otherwise there. A folder opened by itself (`blit
--notes ~/Documents/Papers`) may run nothing either until it is let. To let
a folder run is not to trust what is set up in its `.blit` folder: that is
[asked for by itself](plugins.md#trusting-a-folder), as in any folder.

**A note's place.** Wherever notes of several folders are listed, each is
named with its folder: `Papers:math/Groups`. A link to one from another
folder says it the same way, `[[Papers:Groups]]`; `[[Groups]]` is always a
note of the folder the link is in. A Markdown link goes by the files' paths,
`[Groups](../Papers/Groups.md)`. Pictures and files follow the same rule
(`![[Papers:plot.png]]`).

**What is the user's own** covers them all: **Find in notes…**
([`folder:papers`](#finding-in-notes) for one of them), the Tasks and Tags
tabs, the time grid, the cards to review, the check for problems, the notes
about this place, and the Notes window's Files tab, which has every folder. New notes,
daily notes, captured lines and the list of templates are the notes
folder's; `Papers:Groups` typed as a new note's name makes it in Papers,
from that folder's own `templates/note.md` if it has one.

**Moving a note between them.** **Rename or move this note…** takes
`Papers:Groups` too, and a note can be moved in the Files tab. Its links go
on to the notes they named, now with their folder's name, and links to it
name the one it is in. **Move the task or section to another note…** lists the
notes of every folder, and does the same with the links in what it moves;
what is archived stays in its own folder. Where a folder may not link to the other, the moved
note's links are still written, and go nowhere until it may; a note that
stays in such a folder is not told where the other went. blit says how many
links wait. The pictures of a moved note stay where they are, and its links
to them follow.

## The Notes window

Notes have a window of their own, beside the code windows. It opens from
three places, and each of them brings the same window to the front if it is
open already:

- **Notes** on the start screen (`N` there), with the last few notes opened
  listed on the page. Choosing one opens it in the Notes window.
- **Open the notes** (`\NN`, or the command search) in any code window.
- `blit --notes` in a terminal. `blit --notes ~/Documents/Papers` opens a
  folder other than the one in the settings, which has a Notes window of its
  own, with that folder alone; `blit --notes note.md` opens a note too.

It keeps its own session: closed, it opens next time with the tabs, splits
and side panel it had. What was opened in it is not in the code windows'
list of recent files, nor theirs in its own.

It is blit as everywhere else, with Vim, themes, splits, spelling, git and
language servers, less what is for building: the Build, Debug, Tests,
Profile, Targets and Runs tabs, the Inspector, the run and debug buttons,
the minimap and the commands for all of these are not there.

The notes' commands are in the command menu (`\`) of every window, under
`N`. In the Notes window the ones used most are a key each:

| In the Notes window | In any window | |
|---|---|---|
| `\n` | `\Nn` | New note… |
| `\l` | `\Nl` | Insert a link to a note… |
| `\d` | `\Nd` | Open today's note |
| `\[` | `\N[` | Open the daily note before |
| `\]` | `\N]` | Open the daily note after |
| `\f` | `\Nf`, `\sI` | Find in notes… |
| `\a` | `\Na` | Show the open tasks in notes… |
| | `\NG` | Show the tasks on a time grid |
| | `\Ns` | Move the task or section to another note… |
| | `\Nz` | Archive the task or section |
| | `\NB` | Show the project board |
| | `\NT` | New note from a template… |
| | `\Ng` | Follow the link to a note |
| | `\Np` | Peek at the linked note |
| | `\NL` | Copy a link to this block |
| | `\Nb` | Show the links to this note |
| | `\Nt` | Show the notes' tags |
| | `\No` | Show the notes about this place |
| | `\Nr` | Rename or move this note… |
| | `\NE` | Edit this note's properties… |
| | `\NQ` | Insert a query of the notes… |
| | `\NR` | Embed a live result… |
| | `\NF` | Freeze a live result at a run… |
| | `\NSs` | Start or continue the runbook |
| | `\NSn` | Do the runbook's next step |
| | `\NSk`, `\NSf` | Skip the runbook's step…, or mark it as failed… |
| | `\Ne`, `\N5`, `\NW` | Export to PDF, to HTML, or with a profile… |
| | `\Nq` | Review the cards in notes |
| | `\NC` | Check the notes for problems |
| | `\Nc` | Capture a note… |
| | `\Nh`, `\NH` | Save the PDF passage to its note, or to a note… |
| | `\Nm` | Move this comment to a note… |
| | `\Ny` | Copy this comment to a note… |
| | `\NMw` | Write the note's code to its files |
| | `\NMb` | Bring edits back to the note |
| | `\NMg` | Go between the note and its source file |
| | `\NO` | Notes folders… |
| | `\NA` | Add a folder of notes… |
| | `\NN` | Open the notes |

What those keys are for in a code window is on other keys there: the file
commands under `\F`, Go to line on `\L`, the notebook's cells under `\J`.

## Writing notes

**New note…** asks for a name and makes the note, with its name as its
heading, in the Notes window. `classes/Compilers` puts it in the folder
`classes`, made if it is not there. A name that is there already opens that
note.

**Insert a link to a note…** lists the notes, and the other names they go
by; the one chosen is linked to at the cursor (typing `[[` does the same,
[below](#links-between-notes)). Text that is selected becomes
the link's text: `[[Compilers|the class]]`. A note is linked by its name,
and by its path where two have the same name. Where the note has headings
other than its name, or blocks with a name, a second list asks what to link
to: **The whole note** (Enter), a heading or a [block](#links-to-one-block).
A name typed that no note has is linked to all the same, for a note to come.

## Live note editing

A note is shown finished where you edit it: headings in their colours
without their `#`s, **bold** and *italic* as such, links as their text,
quotes and callouts with a bar, boxes for `- [ ]`, math as math, and tables,
diagrams, pictures, [live results](#live-results) and [queries](#queries)
drawn in the place of their text. The line the cursor is on shows as it is written; so does all of
a table, a diagram, a live result, a query, a `$$` formula or a picture's line while
the cursor is anywhere in it. Code blocks
keep their text and their colours, on a ground of their own.

Only the look changes. The text is as it is in the file, and so is all that
works on it: Vim's motions and operators, selection, search, undo, several
cursors, git's marks beside the lines. What is copied from a selection is the
Markdown. A click goes to the character that is under the mouse, one on a
task's box ticks it (as **Tick the task on this line** does), one in a
table goes to that cell, and one on a [property](#properties)'s name opens it
to be changed.

It is on for the notes in the [notes folder](#the-notes-folder).
**Live note editing (on or off)** turns it off, or on, for the file in front,
which can be any Markdown file; `blit.opt.notes.live = false` leaves notes as
they are written. A file whose [soft wrap](editing.md#soft-wrap) has been turned off
shows as it is written too. The preview beside a note (`Cmd+Shift+V`) works
as before.

In a list or a table some keys do more, as text is typed:

| In | Key | What it does |
|---|---|---|
| a list | `Tab`, `Shift+Tab` | the item, with what is under it, goes under the one before it, or out a level |
| | `Return` | a new item after this one (`- [ ]` after a task); in an empty item, the list ends ([in any Markdown file](editing.md#lists-and-quotes-in-markdown)) |
| | `Option+Up`, `Option+Down` | the item goes before the one above it, or after the one below, with what is under it |
| a table | `Tab`, `Shift+Tab` | the next cell, or the one before; past the last, a new row |
| | `Return` | the cell below; under the last row, a new row; in an empty last row, out of the table |

Numbered items are numbered again as they move, and a table's columns are
lined up again as you go from cell to cell. The same are commands, for any
Markdown file, with Vim's keys or without: `\N>` and `\N<` (**Indent** and
**Outdent the list item**), `\Nk` and `\Nj` (**Move the list item up** and
**down**), `\N.` and `\N,` (**Go to the next table cell** and **the table cell
before**). `\Nw` is **Live note editing**.

## Daily notes

**Open today's note** opens `daily/2026-12-22.md`, for the day it is, and
makes it the first time.

**Open the daily note before** and **Open the daily note after** go from the
daily note in front (from today's, in any other file) to the nearest one
there is. Days with no note are passed over, but not today: its note is made
if it is not there. After the last one comes the next day's, made, to plan
it.

## Templates

A note in the folder `templates` of the notes folder is a template, to edit
like any other note. A note made from it starts with its text, with these
filled in:

| In a template | In the note |
|---|---|
| `{{title}}` | The note's name |
| `{{date}}` | The day, `2026-12-22`: a daily note's own, else today |
| `{{weekday}}` | That day's name, `Tuesday` |
| `{{time}}` | The time now, `14:05` |
| `{{cursor}}` | Nothing: the cursor starts there (else at the end) |

Two templates are used by themselves, once they are there:
`templates/daily.md` for each daily note, and `templates/note.md` for
**New note…** and a note made by following a link to it. **New note from a template…** lists them all, then asks for
the new note's name. With no template, a note starts with its name as its
heading.

```markdown
# {{weekday}}, {{date}}

- [ ] {{cursor}}

## Log
```

Tasks in a template are not listed with the others, nor is a `- [ ]` with
nothing after it.

## Tasks

A line `- [ ] what to do` in any note is a task, and `due:2026-01-20` in it
says when. **Show the open tasks in notes…** shows those of every note.

In the Notes window that is the side panel's **Tasks** tab. They are under
Overdue, Today, Next 7 days, Later and No due date, in that order, each with
its note and its day.

| Key | |
|---|---|
| `Space` or `x` | Tick the task, or take its tick away (a click on its circle does too) |
| `Enter` | Open its note at the task (a double click does too) |
| `h` | Change the headings: by when tasks are due, one for each day, one for each note |
| `w` | List the tasks that wait for others too, or hide them again |
| `d` | List those done too, and those archived, or hide them again |
| `m`, `a` | [Move](#moving-and-archiving) the task to another note, or archive it |

Ticking a task changes its `[ ]` to `[x]` in its note and nothing else
there ([one that repeats](#tasks-that-repeat-and-habits) moves on instead). It stays in the tab, ticked, until the tab is shown again. If the
note is open with changes not saved, the tick is put in its tab, to be saved
with them, and the Tasks tab shows its tasks as they are there.

In a note, **Tick the task on this line** (`\Nx`) does the same to the task
the cursor is on, as one change to undo.

These words in a task's line say more of it, in any order. The lists leave
them out of its text.

| Written | It says |
|---|---|
| `due:2026-01-20` | The day it is due |
| `every:week`, `after:week` | [It repeats](#tasks-that-repeat-and-habits), from the day it was due or the day it was done |
| `streak:0` | It is a [habit](#tasks-that-repeat-and-habits): count how many times in a row it is done |
| `id:lexer`, `needs:lexer` | What other tasks call it, and [what has to be done first](#tasks-that-wait-for-others) |
| `effort:1h30m` | [How long it will take](#effort): `45m`, `2h`, `1.5h` |
| `at:2026-01-18T14:00` | [When you plan to work on it](#the-time-grid), which can be before it is due |
| `state:doing` | Its column on [the project board](#the-project-board) |

In a code window the command lists the open tasks to choose from, those due
first at the top, with what is overdue marked, and without those that wait
for others. Enter goes to the task.

### Tasks that repeat, and habits

```markdown
- [ ] Pay the rent every:month due:2026-01-31
- [ ] Water the plants after:10days
- [ ] Practise scales every:day streak:0
```

`every:` counts from the day the task was due, `after:` from the day it is
done. Either takes `day`, `week`, `month` or `year`, or a number of them
(`every:2weeks`). `every:` also takes days of the week (`every:mon,thu`) and
`every:weekday`, Monday to Friday.

Ticking one does not finish it: its line gets the next day it is due and the
day it was done, and its box stays empty.

```markdown
- [ ] Pay the rent every:month@31 due:2026-02-28 done:2026-01-31
```

In the Tasks tab it stays where it was, ticked, with the day it comes back.
`Space` again puts its line back as it was.

- **A short month** takes its last day. `@31`, which blit adds then, keeps the
  day that was meant, so the rent is due on March 31 after February 28. A
  yearly task on February 29 is on the 28th until the next leap year.
- **Done late**, an `every:` task goes on to its first day after today: the
  ones missed are passed over. **Done early**, it goes on to the one after.
- **With no** `due:`, it gets one the first time it is ticked.
- **To end one**, type the `x` in its box yourself, or take its `every:` out.

A task with `streak:` is a habit. Each tick on or before its day adds one,
and the tab shows it (`12 in a row`). Once its day has passed with it not done, the
next tick starts again from 1.

### Tasks that wait for others

```markdown
- [ ] Write the lexer id:lexer
- [ ] Write the parser id:parser needs:lexer
- [ ] Hand it in needs:lexer,parser
```

A task with `needs:` is not listed until every task it names is done. The
tab's first line says how many are waiting, and `w` lists them. What the
chosen one waits for is said above the keys.

An id is looked for in the same note first, then in all of them (of its
[folder of notes](#several-folders-of-notes)); if several
tasks elsewhere have it, all of them have to be done. Capitals make no
difference. A repeating task counts as done from the day it is done until it
is due again.

Tasks that need each other in a loop could never be listed. They are at the
top instead, under **In a loop**, with the loop written out for the chosen one
(`lexer needs parser needs lexer`). An id that no task has holds nothing
back: the task is listed, and marked, with the id that was not found.

### Effort

Each heading in the tab adds up the `effort:` of the open tasks under it, so
`h` gives the total for each day or for each note. The tab's first line has
the total of them all, without those that wait: they are in the totals of the
headings only while `w` lists them.

## The project board

**Show the project board** (`\NB`) opens a tab with what there is to do in
the open folder as cards in columns:

- its `TODO`, `FIXME`, `XXX`, `HACK` and `BUG` [comments](code.md#todos),
- the tasks (`- [ ]`) in its Markdown files, those in `.github` left out,
- the tasks in your notes that are about it.

Vendored code (`blit.opt.search.vendor`) and what `blit.opt.search.ignore` or `.gitignore` leaves out are
not read. A note is about the project if its name, a folder it is in or one
of its tags is the name of the project's folder: for `rover`, the notes
`rover.md` and `projects/rover/motors.md`, and any with the tag `#rover`. So
is a single task with that tag on its line, or with a link into the folder, as
[a captured line](#capturing-a-note-from-code) has. `n` shows every note's
tasks, then none, then these again. In the Notes window the board has the
tasks of all the notes.

| Key | |
|---|---|
| `h` `j` `k` `l`, arrows | Choose a card |
| `H` `L`, Shift and `←` `→` | Move the card to the column before or after |
| `m` | Move it to a column by name; a name no column has makes one |
| `Enter` | Open the file at the card (a double click does too) |
| `/` | Show only the cards with some words in them; `adr-7` shows those about that decision. `Esc` shows all again |
| `n` | Change which tasks of the notes are shown |
| `u` | Undo the last change to files, a move among them |
| `r` | Read everything again |

### Where a card's column is kept

The board has no file of its own. A card is in the column its own line
says, and moving it changes that line and nothing else:

```cpp
// TODO(ada): split this state:doing
```

```markdown
- [ ] Order the parts due:2026-01-20 state:review
- [x] Draw the schematic
```

A line with no `state:` is in **To do**. In a comment it has to be the last
word of the line. **Done** ticks a task, and
[one that repeats](#tasks-that-repeat-and-habits) goes on to its next day
instead; a comment gets `state:done`, and **Show the TODOs** leaves it out.
Any other word makes a column: `state:in-lab` is **In lab**.

So a team shares its board by sharing its code. Two people's moves are two
edits of the text, and git merges them as it does any others. It asks which
one to keep only where it would for any edits: when both moved the same
card, or cards on neighbouring lines.

A move in a file that is open with changes not saved is made in its tab, to
be saved with them. A card that someone else changed since the board was read
is not moved: the board is read again, and says so.

### Decisions beside the tasks

A project's decision records are the numbered Markdown files in `docs/adr`,
`doc/adr`, `adr`, `docs/decisions`, `docs/architecture/decisions` or
`decisions` (`docs/adr/0007-use-dma.md`). They are in a column at the right,
each with its status and how many open cards are about it. The status is
read from a `## Status` heading, a line `Status: accepted` or `status:` in
the front matter. It is green once accepted, yellow while it is proposed, and
red when it was rejected, deprecated or superseded.

A card is about a decision if its line names it (`ADR-7`) or links to its
file, if a heading over the task names it, or if the task is written in the
record. The card then shows the decision's status too, so work that
rests on something not decided yet, or no longer true, stands out. Choosing
a decision outlines its cards, and choosing a card outlines its decisions.

## Cards

A line that starts with `Q:` and the next that starts with `A:`, in any note,
are a card: a question to be asked again and again, less often the better you
know its answer.

````markdown
Q: What does a parser make of the tokens?
A: A tree.

- Q: What is the area of a circle?
  A: $\pi r^2$, for a radius $r$.

Q: What does this print?
```cpp
std::cout << 7 / 2;
```
A: `3`: it divides whole numbers.
````

Each part can be several lines, and goes on to the first empty line, but for
those in a code block or a `$$` formula, or right above one: a formula under an
answer is part of it. One empty line or more can be between the
question and its answer. Cards in the folder `templates` are not asked. blit
makes no cards by itself: they are the ones you write.

**Review the cards in notes** (`\Nq`) asks those due today, one at a time, in a
tab of their own, drawn as in the [preview](files.md#markdown-preview): math,
code, pictures and all.

| Key | |
|---|---|
| `Space` or `Enter` | Show the answer. Then: the same as `3` |
| `1` | Again: it was forgotten |
| `2` | Hard: remembered, with trouble |
| `3` | Good |
| `4` | Easy |
| `u` | Take the last grade back, and ask its card again |
| `e` | Open the card's note, at the card |
| `n` | At the end of a day: go on with more new cards |

Under the answer, each grade says when it would bring the card back. One that
is new, or was forgotten, comes back within minutes, in the same sitting. Those
due come first, then up to 20 a day that were never asked
(`blit.opt.notes.new_cards`). Stop when you like: the rest is there the next
time, and a card asked late is counted by how long it really was.

**When a card comes back** is worked out by
[FSRS-6](https://github.com/open-spaced-repetition/py-fsrs), a published method,
with the weights it comes with: on the day there is a 90% chance that you still
know it. Days change at midnight.

**What is written.** At its first grade a card gets a name at the end of its
question's first line:

```markdown
Q: What does a parser make of the tokens? id:k3f9ab
```

Its history goes by that name, so the card can be reworded, or moved to
another line or another note, by blit or by anything else, and keeps it.
Without the name it is a new card. Of two cards with one name (one was
copied), the first keeps the history, by the notes' paths, and the other gets
a name of its own when it is graded. If the note is open with changes not
saved, the name is put in its tab, to be saved with them.

The grades are in `cards.log` at the top of the notes folder, one to a line,
so git or a sync program takes them along. Those of the cards in
[another folder](#several-folders-of-notes) are there too, and never in a
folder you share:

```text
2026-12-24 09:15:03 k3f9ab good
```

Lines are only added to it. If two machines each added some, keep both: their
order makes no difference, nor does a line that is there twice.
## The time grid

**Show the tasks on a time grid** (`\NG`) opens a tab with the days of a
week side by side and their hours down it. A task is at the time it is
planned for, as tall as its `effort:` (half an hour, if it does not say). One
with a day but no time is above the hours. Open tasks with no day, and those
whose day has passed, are in the list **To plan** on the right.

| Key | |
|---|---|
| Arrows, or `h` `j` `k` `l` | Choose a task, up and down its day or in the day beside it |
| `Home`, `End` | The first day shown, or the last |
| Shift+arrows, or `H` `J` `K` `L` | Move it a quarter of an hour, or a day |
| `+`, `-` | Make it a quarter of an hour longer or shorter |
| `Tab` | Go to the list **To plan**, and back. There, Shift+arrows put the task on the day chosen, at its first free time from 9:00 (today: from now) |
| `Backspace` | Take its time away; again, its day |
| `Space` | Tick it |
| `Enter` | Open its note at the task |
| `[`, `]` | The week (or day) before and after |
| `t` | Today |
| `v` | One day, or the week |
| `d` | Hide those done, or show them again |
| `m`, `a` | [Move](#moving-and-archiving) it to another note, or archive it |
| `u` | Undo what was done here last |

With the mouse, drag a task to move it, its lower edge to make it longer, and
one of the list onto a day (or back, to take its day away). A click on its circle ticks
it, and a double click opens its note. Escape while dragging leaves it where it
was.

Each of these changes the task's line in its note, and nothing else:

```markdown
- [ ] Read chapter 4 due:2026-01-20 at:2026-01-18T14:00 effort:1h30m
```

`at:` is when you plan to work on it, and `due:` stays as it is. `at:14:00` is
at that time on the day it is due, and `at:2026-01-18` that day at no time in
particular. A task with only a `due:` is on the day it is due. One that
[repeats](#tasks-that-repeat-and-habits) keeps its time of day when it is
ticked, and moves on by as many days as its `due:`.

If the note is open with changes not saved, the change is made in its tab.
**Undo the last change to files** takes one back from anywhere, as `u` does.

## Moving and archiving

**Move the task or section to another note…** (`\Ns`) moves what the cursor is
in: on a task's line, the task with everything indented under it; anywhere
else, the section, from its heading to the next one as large. It asks for the
note, then for the heading to put it under, if the note has any. A name no
note has makes a new one.

**Archive the task or section** (`\Nz`) moves it to the note's archive without
asking: `archive/classes/Compilers archive.md` for `classes/Compilers.md`, made
the first time.

Links keep going where they went. Those to a heading that moved
(`[[Compilers#Parsing]]`) name its new note, in every note there is, and those
in the text that moved are written so that they still lead to the same place.

Either is one change, however many notes it is in: **Undo the last change to
files** puts them all back.

Archived tasks are not in the lists, nor on the time grid. `d` in the Tasks
tab lists them with those done, and **Find in notes…** finds them as it
does any line (`path:archive` finds only those).

## Links between notes

**Typing one.** After `[[` in a note, a list of the notes opens, those
changed last at the top, and narrows as you type: a name that starts with
what is typed first, then one with a word that does, then one with its
letters in order. The other names a note goes by (`aliases`) are found too,
and link as `[[Compilers|COP 4020]]`. Return or Tab takes one and closes its
`]]`. It opens by itself where completion does
([unless `blit.opt.lsp.completion` is false](code.md#completions-hover-and-documentation)); Ctrl+Space inside the brackets asks for it.
A name with a `#` in it, which `[[ ]]` cannot say, is put in as a Markdown
link.

After the note's name, `#` lists its headings, and `#^` its
[blocks with a name](#links-to-one-block), found by that name or by what they
say: `[[Compilers#Parsing]]`, `[[Receiver#^sampling]]`. `[[#` lists those of
the note you are in. They are the headings and blocks of the note as it is
now, with changes you have not saved, in any folder of notes that this one may
link to. A heading that `[[ ]]` cannot say is put in as on a web page,
`#c-basics` for "C# basics"; of two headings with the same text a link goes to the first, and
that one is listed.

**Following one.** With the cursor on a link, **Follow the link to a note**
(`\Ng`), F12, Cmd+click (Ctrl+click on Linux) and Vim's `gd`, `gf` and `gx`
open the note, at the heading if the link names one (`[[Compilers#Parsing]]`,
or `#parsing` as on a web page). A link to a note there is none of makes it,
in the folder the link names (else at the top), as **New note…** does. A link to another file opens the file, and one to a web page the
browser. **Peek at the linked note** (`\Np`, Alt+Shift+F12) shows it in a box
in the text instead, and makes nothing.

A `[[link]]` names a note by its path from the notes folder, the end of its
path (`[[math/Groups]]`), its name, or another name it goes by, in capitals
or not. Where several have the name, it is the one beside the note the link
is in, then the one nearest the top. A Markdown link is from the note's own
folder, else from the top. A note in another folder of notes is named with
that folder, `[[Papers:Groups]]`
([Several folders of notes](#several-folders-of-notes)).

**The Links tab** of the Notes window's side panel, **Show the links to this
note** (`\Nb`), is of the note in front, and has three parts, each shut and opened with Enter or a click:

- **Outline**: its headings.
- **Links here**: the notes with a link to it, and the lines with them.
- **Mentioned, not linked**: the lines of other notes that say its name, or
  another it goes by, as whole words, with no link there. `l` on one makes it
  a link, with the text as it was written. To link several, mark them: `Space`
  (or a click on the circle) marks a line, on a note's name all of its lines,
  and `a` marks them all, or none. `l` then opens
  [the changes as one diff](code.md#changes-looked-over-first),
  where `x` leaves one out and Cmd+Enter (Ctrl+Enter on Linux) makes them. All
  the mentions on a marked line become links. **Undo the last change to
  files** takes them all back. (Names under three characters are not
  looked for, and the first 200 are listed.)

Enter or a double click on a row goes there. In a code window, and with
Shift+F12 in any, the links to a note are a list of places, as a name's uses
are; on a link, they are those to the note it names.

**The Tags tab** of the same panel, **Show the notes' tags** (`\Nt`), has every tag as a tree, `algebra` under `math` for
`#math/algebra`, with how many notes have each. Opened, a tag lists its
notes; Enter on one goes to where the tag is. In a code window the tags are
a list to choose from, and the one chosen is put in **Find in notes…**.

**Renaming.** **Rename or move this note…** (`\Nr`) asks for its new name, or
`folder/name`, and rewrites every link to it: `[[links]]`, Markdown links
and embeds, by name or by path, and the moved note's own links to what is
beside it. A link's heading and its text stay as they are. The same happens
when a note, or a folder of them, is renamed or moved in the side panel's
Files tab or in the folder as text. Notes open with changes not saved keep them.
**Undo the last change to files** takes the move and every link back in one step.
A move made outside blit changes no links.

## The notes about where you are

**The Notes tab** of the side panel, **Show the notes about this place**
(`\No`), is in every window. It lists the notes about the file in front and
about what the cursor is in: a function or a class, a hardware module, a
PDF's page, a note's heading. It follows the cursor, a moment after it comes
to rest.

Each note is under the reason it is listed, the strongest one it has, with
the lines that say so. A line under them says what else it has:

| Under | Is a note that |
|---|---|
| Link to `next_token` | Links to a line of the function the cursor is in, as **Capture a note…** makes such a link, or to `#next_token` of the file; in a PDF, to the page on show |
| Link to `lexer.cpp` | Links to another place in the file, or to all of it |
| Name `next_token` | Says the word at the cursor, or what the cursor is in, in its text, its name or its other names |
| Name `lexer.cpp` | Says the file's name. A name such as `uart_rx` or `RM0090` counts without its ending |
| Share its tags | Has a tag of the file |

A name that could be any word (`count`, `data`) counts only where a note has
it as code: `` `count` ``. One with an underscore, a digit or a capital inside
it, and a class with a capital, counts anywhere. Capitals have to be the same,
but in a language where they make no difference (VHDL).

The tags of a file are those in its comments (`// #dma`) and those of the
notes that link to it, so a datasheet has tags too. A tag nested in one of
them counts (`#dma/burst`). A note's are its own.

| Key | |
|---|---|
| `Enter` | Open the note at the line (a double click does too); on a heading, open or shut it |
| `x` | Hide the note for this file |
| `Shift+X` | Hide it for all files |

What is hidden is under **Hidden**, at the end, where `x` shows a note again.
It stays hidden in the next run, and when the note or the file is renamed in
blit. There are no guesses in the list: a note with none of these reasons is
not in it.

A file on another machine works too. Up to 200 notes are looked into for the
names, those that say them most, and up to 50 are listed for a tag alone.
## Links to one block

A link can go to one paragraph, list item, table row or cell, not only to a
heading. The block has a name for that, `^` and a word, at its end:

```markdown
The receiver samples 16 times a bit. ^sampling

Why 16: [[Receiver#^sampling]].
```

**Copy a link to this block** (`\NL`) puts the link to the block the cursor
is in on the clipboard, and first gives the block a name, from its first
words, if it has none. You can write one yourself too: a letter, then
letters, digits, `-`, `_` and `.`, after a space.

| The name is at the end of | The link is to |
|---|---|
| A paragraph | That paragraph |
| A list's item | The item, with what is under it |
| A heading | The heading, with its section |
| A callout's first line | The callout |
| A table row's last cell, or in a cell alone | The row (an embed shows its table) |
| Nothing: it is on a line of its own, after a blank line | What is above it: a whole table, a cell, a quote, math |

These links are followed, peeked at and embedded (`![[Receiver#^sampling]]`)
as those to a heading are. The preview and the PDF leave the names out.

## Requirements, and the code that meets them

A block whose name is capitals and a number is a requirement: `^REQ-7`,
`^SYS-UART-12`, `^FR-2.1`. The part in front of the number is yours to
choose. The preview shows the name of these.

```markdown
---
code: ~/Dev/uart
---
# Receiver

- Samples 16 times a bit ^REQ-1
- Drops a start bit shorter than half a bit ^REQ-2
```

`code:` in the front matter says which project the note's requirements are
for: its folder, or that folder's name alone (`code: uart`), which is the same
on every machine. A list names several. Markdown files in the project
itself need no `code:`.

Code and tests cite a requirement by its name, in a comment or a string of
any language whose comments blit knows:

```cpp
// REQ-2: shorter than half a bit is noise
```

**Show the requirements and their tests** (`\cqs`) looks through the
project and shows them as a table: those **without a test** first, each with
the lines of code that cite it, then those with one, and with its tests. Each name
and place is a link. Below are the names found in the code that no note
has (a number mistyped, or a requirement taken out), and those written
twice. The table is made again as a file of the project or a note is saved.

**Go to the requirement named here** (`\cqR`) goes from a comment to its
note, and **Show the code that cites this requirement** (`\cqt`) lists the
tests and the code of the one at the cursor.

A citation counts as a test's when its file is one by its name or folder
(`tests/`, `test_rx.py`, `rx_test.cpp`, `rx_tb.sv`), or when it is in the part
of a Rust file after `#[cfg(test)]`. It says that a test is meant for the requirement, not
that the test passes. Folders that hold builds, packages or other people's
code (`build`, `node_modules`, `third_party`, and names that start with a dot) are
passed over, and so are files over 2 MB. The project has to be on this
machine. In the Notes window, the project is the one the note in front names
by its folder.
## Checking the notes

**Check the notes for problems** (`\NC`), from any window, reads the whole
notes folder, and the [others open](#several-folders-of-notes), and lists what is wrong in one tab, with a checkbox for each
problem and what would be done about it:

| It lists | Which are | It can |
|---|---|---|
| **Broken links** | Links and embeds that name no note, no heading of the note, or no file | Link to the nearest name there is, or to the note without its heading; keep the text and not the link; make the note |
| **Notes nothing links to** | Those no other note links to or embeds | Link the first place that says the note's name; put a link at the end of a note you choose; delete the note |
| **Unused pictures** | Pictures in the notes folder that no note shows, links to or says the name of | Delete them |
| **Nearly the same tags** | `#compiler` and `#compilers`, `#machine-learning` and `#machine_learning`, `#algorihtms`; with how many notes have each | Make them all one of them, with the tags nested in them |
| **Empty notes** | Those with no more than front matter (tags, aliases, a date, a title), one heading and empty list items | Delete them, and turn links to them into text |

| Key | |
|---|---|
| `x` or `Space` | Tick the problem, or take its tick away (a click on its checkbox does too) |
| `a` | Tick all of its kind, or none of them |
| `c` | Choose another way to put it right: `(1 of 3)` says there are more |
| `f` | Show what the fixes would change, for all that is ticked, else for the problem at the cursor |
| `Enter` | Go to it |
| `]`, `[` | The next kind, and the one before |
| `r` | Check again |

`f` changes nothing yet. It opens the [preview of a change to many
files](code.md#changes-looked-over-first), where every edit is a line taken away and
one put in its place, and every file to be deleted is listed, a note with its
first lines. Untick there what is to stay, and Cmd+Enter (Ctrl+Enter on
Linux) makes the rest. **Undo the last change to files** takes all of it back
in one step, deleted files too, until blit is closed.

The list follows the notes as they change, with those open and not saved yet
as their tabs have them. Some things are left out of it:

- Web addresses are not visited.
- Daily notes, templates, `Inbox.md`, `README.md` and `index.md` need no link
  to them. What is written in templates is not checked, and today's daily
  note can be empty.
- Tags with different numbers in them (`#week1`, `#week2`) are different, and
  so are names a broken link could mean. Capitals alone make no other tag.
- Overdue tasks are in the [Tasks tab](#tasks).
- A link into a [folder](#several-folders-of-notes) its own may not link to
  is listed with why, and nothing is offered for it but letting the folder.

A picture that is used only by something other than a note (a web page kept in
the folder, say) is listed as unused: the preview says what would go. A note
over 8 MB is not read, and is named at the top, as what it links to is not
known.

Ten thousand notes take about a second to check.

## Pictures, files and embeds

These are drawn in the note's [preview](files.md#markdown-preview) and in its
[PDF](files.md#export-to-pdf).

**Pictures.** Paste a picture into a note, or drop its file on the text: it
is saved in the folder `attachments` of the notes folder and put where the
cursor or the pointer is, as `![[Compilers-1.png]]`. It is drawn there, in
the middle of a sentence too (the text goes on under it), and a GIF moves.
`![[plot.png|480]]` is 480 wide, `![[plot.png|480x300]]` 300 high too, and
`![[plot.png|The plot]]` says what to show where it cannot be drawn. A
picture that is in the notes folder already is not copied.

**Other files.** A PDF, or any other file, dropped on a note's text or copied
and pasted there, is a link to it where it is, not a copy: from the note's
folder if it is in the notes folder, else by its whole path. A note dropped
is a `[[link]]`. (To open a file by dropping it, drop it anywhere but on the
text.)

**Embeds.** `![[Groups]]` shows all of the note Groups, and
`![[Groups#Order]]` the part under that heading, with what is under the
smaller headings in it. It is drawn with a line beside it under the note's
name, which is a link to it. What it embeds, its pictures, links and
footnotes are drawn as they are in it. `![[#Order]]` shows another part of
the same note. It is kept as the other note is, with what is typed there and
not saved yet.

A note that would show itself again, by itself or through another, is a link
there, and says so; so is one there is not, and one more than 8 embeds deep.
In a table or a heading an embed is a link too.

**Where a file is looked for.** `![[plot.png]]` is the one beside the note,
then the one at that path from the top of the notes folder, then the one in
`attachments`, then one of that name anywhere in the notes folder. When a
note is moved in blit, or a picture is moved or renamed there, the links
change where they have to, so that the note keeps its pictures.

## Properties

What a note's front matter says of it, a line each, are its properties:

```markdown
---
tags: [paper]
status: reading
rating: 4
printed: 1982-07-01
after: [[Byzantine generals]]
read: no
---
```

**Edit this note's properties…** (`\NE`) lists them as fields. Choose one to
change it, then it is back at the list, until `Esc`. What a field offers
depends on what the property is:

| Type | Its field |
|---|---|
| `text`, `list` | The values other notes have, or one typed. A list takes one more each time, and one it has, chosen, is taken away |
| `number`, `numbers` | A number, typed |
| `date`, `dates` | Today, tomorrow, in a week, or a day typed: `2026-01-20`, `fri`, `+3d`, `+2w`, `jan 20` |
| `yes/no` | Yes or no |
| `choice (to read, reading, done)`, `choices (…)` | One of those, or some of them |
| `link`, `links` | A note, chosen by its name |

**Add a property…**, at the end of the list, offers the names the other notes
use, or takes a new one. A field's last rows change what the property is and
take it out of the note. Each change is one of the note's text, and `u` or
Undo takes it back.

Where a note is [drawn as you edit it](#live-note-editing), a click on a
property's name opens its field, and a click on the box in front of a yes or
no turns it.

**What a property is** can be left out: a value is then what it looks like
(`4` a number, `2026-01-20` a date, `yes` or `true` a yes). To give it a type,
choose **Its type** in its field. The types are kept in the note
`Properties.md`, at the top of the notes folder, which is a list to edit as any
other:

```markdown
- status: choice (to read, reading, done)
- rating: number
- printed: date
```

A value that is not of its type is underlined in the note, and in the Problems
list, with what is wrong: "status: “finished” is not one to choose". Each of
[several folders](#several-folders-of-notes) has a `Properties.md` of its own.

A link in a property is one of the note's: it is followed, listed and renamed
as any [other](#links-between-notes).

**A heading has properties too**: the list right under it, if each of its lines
is a name and a value.

```markdown
## Method
- status: writing
- pages: 4

How it was measured...
```

Any other list is only a list, and a heading in a list, a quote or further in
than the start of its line has none. A [query](#queries) lists a note's headings
by them, and [a table](#a-notes-outline-as-a-table) changes them.

## Queries

A `query` block in a note lists the notes, or the tasks, that match, and keeps
the list current. It changes as soon as a note does, saved or not. It is drawn
where the note is [edited](#live-note-editing), in its
[preview](files.md#markdown-preview) and its [PDF](files.md#export-to-pdf).

````markdown
```query
notes: tag:paper
where: rating >= 4 and not read
sort: rating down, name
show: rating, authors
```

```query
tasks: path:classes
where: due <= today + 7d
group: note
```
````

**Insert a query of the notes…** (`\NQ`) puts one in at the cursor, from a few
to start with. A click on a row opens its note, at the task if it is one, and a
click on a task's box ticks it in its note.

| Line | |
|---|---|
| `notes:` or `tasks:` | The first line: what to list, and, after it, what [Find in notes](#finding-in-notes) takes: words, `tag:`, `path:`, `folder:`. With nothing after it, all of them |
| `outline: [[Thesis]]` | In place of those: that note's headings, with [their properties](#properties). With no note after it, those of the note the query is in |
| `where:` | What they must have. Several `where:` lines are all to be met |
| `sort:` | In the order of a property, or of several: `sort: status, rating down`. What has none comes last. Without it, notes are by name and tasks by due day |
| `show:` | A table, with a column for each |
| `group:` | In groups, one for each value of a property |
| `folded:` | The groups [a table](#notes-as-a-table) shows shut. In a note they are all open |
| `limit:` | How many rows at most (200 without it). It says how many there are in all |
| `title:` | Shown above it |

A line that starts with `#` is not read.

In `where:`, a property is held against a value, and `and`, `or`, `not` and
brackets put such tests together:

| | |
|---|---|
| `rating >= 4`, `year != 1998` | `=`, `!=`, `<`, `<=`, `>`, `>=`. `is` and `is not` are `=` and `!=` |
| `status in to read, reading` | One of several |
| `authors contains lamp` | Has it somewhere in its text |
| `read`, `not rating` | Has one, and not a no; has none |
| `due <= today + 7d` | A day: `today`, `tomorrow`, `yesterday`, with days, weeks (`2w`), months (`1m`) or years more or less |
| `after = [[Groups]]` | Links to that note |

Capital letters make no difference. Of a list, one value that matches is
enough. A choice is in the order its type gives: with the types above,
`status < done` is what is still to be read. A value with `and`, `or`, a comma
or a bracket in it goes in double quotes, as does one to be taken as text.

Beside the properties there is what blit knows of every note, and of every task:

| Name | |
|---|---|
| `name`, `path`, `folder` | The note's. `folder = classes` has those in the folders inside it too |
| `changed` | When its file was last written |
| `tags` | Its tags, in the text too. Of a task: those on its line and those of its note's front matter |
| `text` | (from here on, of tasks) What is to be done |
| `due`, `at`, `last` | The days it is due, is to be worked on, and was last done |
| `done` | Whether it is. Without this name in a query, it lists open tasks only |
| `effort`, `streak` | `effort > 1h30m`; a habit's days in a row |
| `repeat`, `id`, `waiting` | As it is written; whether it waits for another task |
| `text`, `level` | (of headings) What it says; 1 for `#`, 2 for `##` |

A task has its note's properties too, so `tasks:` with `where: status = reading`
is what is to be done in the notes being read. Where both have a name,
`note.due` is the note's. A heading has only its own: `note.status` is its
note's.

**A mistake** in a query is shown in its place: the line, what is wrong in it
marked, and why, with what was likely meant: "No note has a property “ratng”.
Did you mean rating?" As you write one, it is underlined there. A value that
cannot be compared (a rating of "high" where others are numbers) does not stop
a query. The note is passed over, and named under the list.

Not listed: templates, `Properties.md`, `Views.md`, and what is in the
[archive](#moving-and-archiving), unless the first line asks for it with
`path:archive`. A query sees the folders its note
[may link to](#several-folders-of-notes).

## Notes as a table

**Show notes as a table…** (`\NV`) opens a tab with a row for each note and a
column for each property. It asks what to start from: a table you kept, the
query at the cursor, this note's outline, the notes of its folder, all notes,
those with a tag, or the open tasks. The columns are at first the properties
most of those notes have. It follows the notes as they change, in blit or by
another program.

**A cell is changed there**, and that is written in its note at once: in the
line the property has, or in a new one. Nothing else in the note's text
changes, nor in any other note. What a property cannot be (a rating of "high",
where [its type](#properties) is a number) is refused, and the line above the
table says why. A value that is wrong already is amber.

| Key | |
|---|---|
| Arrows, or `h` `j` `k` `l` | Go to a cell. `Tab` too, and `Home`, `End`, `gg`, `G`, `Page Up`, `Page Down`, `Ctrl+D`, `Ctrl+U` |
| `Enter` | Change it: typed there, or, for a choice, a yes or no and a link, chosen or turned. On a note's name: open the note |
| `i`, `c` | Type in it whatever it is; type something else in its place |
| `x` | Empty it: the property's line goes |
| `Space` | Turn a yes or no; tick a task; fold a group |
| `u` | Undo the last cell changed here |
| `s`, `S` | Sort by the column: up, down, not. `S` sorts by it after those it is sorted by |
| `f`, `F` | Keep some rows, by the column: a value from the list, or typed: `> 3`, `!= done`, `~ part of it`, `reading, done`, `any`, `none`. `F` takes a filter away |
| `gb` | Group by the column, or not (on the names: by folder; a task's: by note) |
| `a`, `-` | Add a column after this one (a name no note has yet is a new property); hide this one |
| `H`, `L` | Move the column |
| `e` | Which notes: what [Find in notes](#finding-in-notes) takes |
| `o` | Open the note there |
| `y`, `Y` | Copy the cell, or the row |
| `/`, `n`, `N` | Find a text in the cells, the next, the one before |
| `w`, `E` | Keep the table under a name; open its query |

In a cell being typed in, `Enter` writes it, `Tab` writes it and goes on to the
next, and `Esc` leaves it as it was. Several values have commas between them,
and a day can be a word, as in [a property's field](#properties).

With the mouse, a click on a column's name sorts by it (with Shift, after the
others), a click on a group's heading folds it, a double click changes a cell,
and a click on a task's circle ticks it. The wheel with Shift goes sideways, and
the first column stays.

**A table is a [query](#queries)**, and each of these keys changes a line of it.
`w` keeps it under a name in the note `Views.md`, at the top of the notes folder,
as a `query` block with a `title:`. From then on what you change is written
there, so the table opens again as you left it: its columns, order, filters,
groups, and those folded. Change the block by hand and the table follows. To
drop a table, delete its block. The same block works in any other note, where it
is a [list that keeps itself current](#queries).

If a note is open with changes not saved, a cell is changed in its tab.

### A note's outline as a table

**Show this note's outline as a table** (`\NU`) has a row for each heading, with
[its properties](#properties) in columns: what is written, what is still to be
done, how many pages. A cell changed is written in the list under its heading,
which is made for the first one. `Enter` on a heading opens the note there. The
headings are indented while they are in the note's order.

### Tasks as a table

A table of tasks has what a task says of itself in columns (`due`, `at`,
`effort`, `repeat`, `done`), its text in the first and its note's properties
beside them. Each is changed in the task's line. `Space` ticks the task from
any column, as [anywhere else](#tasks).

## Live results

A note can show what a project last gave: a build with its program's size, a
test run, an FPGA build's timing, a plot of a data file, or a stretch of a
waveform. It is written as a `result` block, and drawn in the note
[where it is edited](#live-note-editing), in its
[preview](files.md#markdown-preview) and its [PDF](files.md#export-to-pdf):

````markdown
```result
build: ~/lab/cpu
task: firmware
```

```result
waves: ~/lab/cpu/tb.vcd
signal: tb.count (unsigned)
signal: tb.clk
from: 100 ns
to: 240 ns
```
````

Under each is where it came from: when the run ended, its commit and branch,
and its folder or file. A file also names the task that wrote it, where blit
[ran that task](build-and-test.md#where-a-file-came-from). When the project is built or
tested again, or the file is written again, the open note and its preview change too.

**Nothing is run by a note.** A result is what blit kept of a run you made,
so opening, showing or exporting a note never builds, tests or starts
anything, and nothing is asked of another machine.

**Embed a live result…** (`\NR`) puts one in at the cursor: it lists the
builds, tests and timing of the folder open and of the folders opened lately,
then a data file or picture and a waveform dump to choose. In a code window
it copies the block, to paste into a note. There the first row is what is in
front, if that is a dump (the signals on show, each as it is written there,
over the time on show or the stretch chosen with `v`), a table (its plot, if
one is on show) or a picture.

What a block can say, a line each, the first being what it shows and of what
(a whole path, or one from `~/`):

| Line | |
|---|---|
| `build: ~/lab/cpu` | The last build in that project: how it ended, how long it took, its program's size, and by how much that differs from the build before |
| `test: ~/lab/cpu` | The last test run: how many passed, failed and were skipped, and the names of those that failed (CTest, pytest, cargo, GoogleTest, Catch2, doctest, Vitest, Jest, unittest and `go test -v`; of any other runner, how it ended) |
| `timing: ~/lab/cpu` | The last FPGA build with its timing: the worst slack, or the fastest each clock can run |
| `task: firmware` | (these three) That task's runs, not whichever ran last |
| `plot: ~/lab/load.csv` | A CSV or TSV file plotted, or a picture's file as it is |
| `x: time`, `y: temp` | The columns along and up it, a `y:` for each. Without them, all those with numbers over the first one, if that never goes back; `x: row` counts the rows |
| `as: points` | Points, not lines |
| `waves: ~/lab/cpu/tb.vcd` | A dump: a VCD or an FST |
| `signal: tb.count (unsigned)` | A signal, one line each, and in brackets how it is written: `hex`, `unsigned`, `signed`, `binary`, `octal`, `ascii`, `float`, `Q8.8`; `curve` draws its numbers as a line. Without any, the first eight |
| `from: 100 ns`, `to: 240 ns` | The time shown; without them, all of it |
| `run: 2026-12-23 14:05:10 -0500` | Frozen at the run that ended then (a file: as it was written then) |

**Freezing.** The word **Freeze** under a result, clicked, writes the
`run:` line, and from then on the note shows that run, and says when there is
a newer one. **Follow the newest** in its place takes the line out again. **Freeze a
live result at a run…** (`\NF`, with the cursor in the block) lists every run
there is to choose from. A build or test run can be chosen for as long as blit
keeps it; once shown frozen, it is saved with the notes for good.

**On another machine.** What a note shows is saved in the notes folder, in
`attachments/results`, so it goes where the notes go. Where the project or
the file is not there, or has only an older run, the note shows that last
result, marked **Saved copy**, with why. A result never shown before
says what is missing. The saved files can be deleted: they are written again
the next time the project is there.

## Capturing a note from code

**Capture a note…** (`\Nc`) puts a line at the end of `Inbox.md`, without
leaving the code. It starts with the line the cursor is on (or what is
selected), to type over or add to, and what is captured links back to where
it came from:

```markdown
- this wants a test ([lexer.cpp:142](/home/me/lab/src/lexer.cpp#L142))
```

The link opens that file at that line. With the Notes window open and
changes in `Inbox.md` not saved yet, the line goes after them, in its tab.

A passage chosen in a PDF goes to a note as a quote with a link back to its
page, with `s` (`\Nh`): [Passages in notes](files.md#passages-in-notes).
## Comments put into notes

A comment that has grown into an explanation can live in a note, with a link
in the code to it. With the cursor on the comment, or on the line it is on:

- **Move this comment to a note…** (`\Nm`) puts its text at the end of a note
  and leaves only the link in the code.
- **Copy this comment to a note…** (`\Ny`) leaves the comment too, with the
  link under it (or at its end, where it is beside code).

Both ask which note, the one chosen last first; a name no note has makes a
new one. In the code, one step undoes it; the note keeps the text.

```cpp
// [[Lexer#^k3f9a2]]
void skip_blanks();
```

```markdown
[lexer.cpp](/home/me/lab/src/lexer.cpp#L142&note=k3f9a2)

Blanks are skipped here, not in the parser, because…
```

The link is a comment of the language's own (`//`, `#`, `--`, `%`, `/* */`).
Lines of comment under each other are one comment. Its text goes to the note
without its markers, the stars down its side and the lines that only draw.

**From the code to the note.** With the cursor on the link, **Follow the link to a note** (`\Ng`), F12,
Cmd+click (Ctrl+click on Linux) and Vim's `gd` and `gf` open the note at that
part, and **Peek at the linked note** (`\Np`, Alt+Shift+F12) shows it in a
box. A ¶ beside the line's number says that a note has it; a link whose
note is not here (someone else's, say) has none. A file over 4 MB shows no
signs.

**From the note to the code**, the same keys go to the line with the link.

Both are found by the letters after `^`, not by a line number or a name: the
code can be edited, the lines moved, the note renamed or its parts moved to
other notes. If the link has left its file, it is looked for in the files of
its git repository (without one, in the file's folder), so it is still found when the file is renamed or the function moves to
another. If it is nowhere, the file opens at the line it was on, and blit
says so.

## What is written in a note

Markdown, and in it:

| Written | It is |
|---|---|
| `[[Compilers]]`, `[[Compilers#Parsing]]`, `[[Compilers\|the class]]` | A link to a note by its name, to a heading in it, and with other text shown |
| `[text](classes/Compilers.md)` | Markdown's own link does the same |
| `![[parse-tree.png]]`, `![[parse-tree.png\|480]]` | [A picture](#pictures-files-and-embeds), and one 480 wide |
| `![[Compilers]]`, `![[Compilers#Parsing]]` | [That note shown here](#pictures-files-and-embeds), or a part of it |
| ```` ```query ```` | [A query](#queries): the notes or tasks that match, kept current |
| ```` ```result ```` | [A live result](#live-results): a build, a test run, a plot, waves |
| `... ^sampling`, `[[Receiver#^sampling]]` | [A block's name](#links-to-one-block), and a link to it |
| `... ^REQ-7` | [A requirement](#requirements-and-the-code-that-meets-them) |
| `#algebra`, `#math/algebra` | A tag, and one nested in `math` |
| `- [ ] Read chapter 4 due:2026-01-20` | A task, and the day it is due; `- [x]` is done ([more a task can say](#tasks)) |
| `Q: ...`, then `A: ...` | [A card](#cards): a question and its answer |
| `$x^2$`, `$$ ... $$` | [Math](files.md#markdown-preview) in a line, and on lines of its own: drawn in the preview, and in a box when the mouse rests on it (or `K`) |
| `> [!definition] Group` | A callout, up to where the quote ends; `[!definition]-` starts shut |
| ```` ```python ```` ... ```` ``` ```` | A cell: code, with its language after the fence. It [can be run](#running-cells) |
| ```` ```output ```` under a cell | [What the cell gave](#running-cells) when it ran |

At the very top a note can have front matter: its tags, the other names it
goes by, its date, and the project its
[requirements](#requirements-and-the-code-that-meets-them) are for (`code:`),
and any [property](#properties) of your own.

```markdown
---
tags: [cs/pl, compilers]
aliases: [COP 4020]
date: 2026-12-18
---
```

What is in code, in a comment (`<!-- ... -->`) or after a backslash
(`\#not-a-tag`) is only text. A number alone (`#12`) is not a tag.

Citations (`[@knuth84]`, from a `.bib` file in the notes folder) and a note
as a PDF (`\Ne`): [Citations](files.md#citations) and [Export to
PDF](files.md#export-to-pdf).

## Code in cells

The code in a note's cells has the tools a file of code has. All the cells
of one language in a note are one file to its language server, in the order
they are written, so a name from an earlier cell completes in a later one.
Nothing is run for it, and no cell has to [have been run](#running-cells).

| In a cell | It is |
|---|---|
| Completions, hover, signatures, definitions, references, errors | The cell's [language server's](code.md#language-servers), with the keys they have in a file of code. Each language in the note has a server of its own |
| Rename (`F2`) | Every use in the note's cells of that language, and in the project files the server knows |
| Format (`\cf`, Option+Shift+F) | That cell alone, by its language's [program](code.md#renaming-formatting-and-fixes) or its server. Outside a cell, the note, if Markdown has a program |
| Colours, folding, matching brackets | The cell's grammar's, where it is installed |
| [Snippets](code.md#snippets), [postfix templates](code.md#postfix-templates), comments, indentation | The cell's language's |
| Vim's text objects (`if`, `af`, `ac`, `in`, `aa`), `%`, moving an item, splitting a list | Of the cell's code: they stop at its ends |

The word after the fence names the language (`python` or `py`, `cpp` or
`c++`). A cell in a list or a quote is read without the spaces or the `>`
in front of its lines, and what is changed in it gets them back.
` ```output ` is what a cell printed, not code.

A language with no server installed is named, with what would install it,
and the other cells' servers go on. Language servers are for cells of notes in
[the notes folder](#the-notes-folder), and in the folders beside it that
[may run](#several-folders-of-notes); the rest works in any Markdown file.
A server started for a note works from the notes folder, or from the folder
nearest the note that has its project file (a `pyproject.toml`, say).

Some limits: saving a note does not format its cells or organize their
imports, the outline is the note's headings, and a note over 2 MB has none
of this but the colours.

## Running cells

A note's cells run where they are, and what each gives is saved in the note
under it. Every language in a note has a kernel of its own, which keeps what
its cells defined for as long as the note is open: Python, a shell and C++ can
go on side by side, each cell continuing from those of its language that ran
before it.

| Keys, in a cell | Command | |
|---|---|---|
| `Shift+Return` | **Run the cell (# %%)** | Runs it and goes to the next |
| `Ctrl+Return` (`Cmd+Return` on a Mac) | **Run the cell and stay** | Runs it, and the cursor stays |
| `\nN` | **Run all the cells** | In the order they are written, whatever their languages |
| `\na`, `\nb` | **Run the cells above**, **Run the cell and those below** | |
| `\nx` | **Run the stale cells** | Those that changed, or use something that did: [the rest are passed over](#out-of-date) |
| `\nB` | **Debug the cell** | A Python cell under the debugger, stopping at its [breakpoints](python.md#debugging-a-cell) |
| `\nA` | **Compare two live arrays…** | [Two arrays](python.md#arrays-seen-and-compared) the cell's kernel holds |
| `\ni` | **Interrupt the kernel** | Ctrl+C in the kernel of the cursor's cell; in no cell, in every one that runs |
| `\nq` | **Answer the cell's input()** | The keyboard to the [box under a cell](python.md#running-cells) that waits for a line |
| `\nR` | **Restart the kernel** | Likewise: ended and started again, with nothing defined |
| `\nV` | **Show the notebook's variables** | What that kernel holds, in a table that follows its runs |
| `\nv` | **Show the value at the cursor** | A data frame, an array or what you select, in a table; in a SQL cell, all of its rows |
| `\nE` | **Choose the notebook's kernel…** | Another for that language |
| `\nT` | **Show each cell's time and memory** | All of them, with the run before's, in a table |
| `\nL` | **Show the kernels kept running** | Those that go on without blit, to join or end |
| `\nc`, `\nC` | **Clear the cell's outputs**, **Clear all the outputs** | |
| `\nH`, `\nD`, `\nX` | **Pin the cell's output**, **Compare the cell's output with the pinned one**, **Unpin the cell's output** | What it gave [held against later runs](python.md#pinned-outputs) |
| `\nl` | **Make the number a slider** | A number in the code with [a slider that runs the cell again](python.md#sliders) |

The two keys are for the notes of [the folders open](#several-folders-of-notes);
the commands work in any Markdown file.

**Nothing runs by itself.** Opening a note, searching it, or showing it in
the preview starts no kernel and runs no code, whoever wrote it: only the
commands above do. In a folder of notes that [may not
run](#several-folders-of-notes) they say so and do nothing.

| Language after the fence | Its kernel |
|---|---|
| `python`, `py` | The Python of the note's folder (its `.venv`, else yours), as [a notebook's](python.md#running-cells) |
| `sh`, `bash`, `shell`, `zsh` | bash (`sh` where there is none), or zsh for `zsh`, in the note's folder with your environment. A `cd`, a variable or a function is there for the next cell |
| `c`, `cpp` (`c++`, `cxx`) | A compiler you have, no interpreter needed: [C and C++ cells](#c-and-c-cells) |
| `lua` | blit's own Lua, in a process of its own: [Lua cells](#lua-cells) |
| `matlab`, `octave` | The [MATLAB or Octave](matlab.md#which-matlab) blit keeps running: [MATLAB cells](#matlab-cells) |
| `sql`, `duckdb` | None of its own: DuckDB, in the Python or R that has the data, or the database it names ([below](#sql-cells)) |
| any other | [Jupyter's](python.md#a-jupyter-kernel) for that language, if it has one: R's IRkernel, Julia's IJulia. Of several versions, the latest |
| data, markup and diagrams (`json`, `yaml`, `html`, `mermaid`) | None: not code to run |

If there is no kernel for a language, the cell's first line says so and what
would give it one, and the others run. **Choose the notebook's kernel…**
offers Jupyter's kernels for C, C++, Lua and MATLAB too, where it has some.

### C and C++ cells

Each cell is compiled and run once, in one program that keeps what the cells
before it made. A cell may hold what a source file holds (`#include`s, types,
functions, templates, variables) and statements beside it, in any order. An
expression with no `;` at the end of a cell is shown, with its type's
elements for a container or a plain `struct` in C++.

```` text
```cpp
#include <vector>
std::vector<int> v{3, 1, 2};
```

```cpp
std::ranges::sort(v);
v
```
```output run:4be0721d
{1, 2, 3}
```
````

- A name defined again is another from there on. What was compiled with the
  one before keeps that, until its cell is run again. In C, a function that
  used a type now defined otherwise is gone until then.
- A cell that does not compile leaves everything as it was. The errors name
  the cell and its line. A warning is shown, and the cell runs.
- A cell that crashes ends the program and says how (`Segmentation fault`).
  The next cell starts from what there was before it, so nothing has to be run
  again. **Interrupt the kernel** stops a loop the same way.
- A cell with a `main` calls it, and shows what it returns if that is not 0.

The compiler is `$CXX` or `$CC` if set, else the first there is of `c++`,
`g++` and `clang++` (`cc`, `gcc` and `clang`). `$CXXFLAGS` or `$CFLAGS`,
`$LDFLAGS` and `$LDLIBS` are added to its command line: `-std=c++23 -O2`,
`-lfftw3`. All of these can come from the [project's
environment](code.md#the-projects-environment).

### Lua cells

What a cell sets is there in the next, its own `local`s too. An expression is
shown, a table with what is in it. The cells have Lua's libraries and nothing
of blit's: `blit` is not there, and a loop that never ends holds up nothing
but the cell. `$LUA`, if set (`luajit`), is run in place of blit's Lua. In a
note on another machine it is that machine's `lua`.

### MATLAB cells

These run in the session the [command window](matlab.md#the-command-window)
has, so the note, the scripts' sections and the console share one workspace,
and MATLAB starts once. A function a cell defines, with its `end`, is there for
the note's cells after it. With no MATLAB, or with Octave
[chosen](matlab.md#which-matlab), it is Octave's. Figures are saved as
pictures under the cell that drew them. The variables are in the
[workspace panel](matlab.md#the-workspace). **Restart the kernel** restarts
that session for all of them, and closing the note leaves it running.

A note's kernels end with its tab, and go on when blit quits, crashes or is
updated: the note opened again has them back, with what they defined and what
its cells gave meanwhile ([Kernels that keep
running](python.md#kernels-that-keep-running)). That starts no kernel: only
one you left running is joined. The rows a SQL cell gave are there too, under
their name. A SQL cell that still waited is not run without blit, nor are the
Python and R cells after it: run them again. MATLAB's session ends with blit.

### What a cell gives

After a cell's first line stands how it goes: `● running 4 s`, `○ waiting`,
then `✓ 0.3 s`, with [the memory it
took](python.md#time-and-memory-of-each-cell) and how the run before went if
that was different, or `✗` with the time or the reason it did not run. Its
outputs come under it as they are printed:

```` text
```python
totals.plot(); print(totals.sum())
```
```output run:9f3a01c2
1204
```
![[cell-9f3a01c2-51d0e7aa.png]]
````

Text is an `output` block. An error is one too, in red, and the places it
names are links: a click on one goes to that line of the note, or of the
file. A table or a formula is drawn as one. A picture
is a file in the note's `attachments` folder (beside the file, for one
outside the notes folders). So the note reads the same in any other program
that knows Markdown, and what is saved is there with no kernel running. More
than 30 lines show as their first and last; more than 1,000 are saved
without their middle.

A cell that runs again puts its new outputs in the place of the old ones,
and pictures nothing shows any more are deleted when the note is closed.
Undo passes over what a run writes: it takes back what you typed. An
`output` block without `run:` is
your own and stays as it is.

An error ends the run: the cells asked for with it do not run.

### Out of date

What is under a cell came from its code as it was, and from what the cells
of its language above it had defined (for SQL, of every language but a
shell). Once one of them has changed, it is
dimmed and the cell says `⟳ out of date`. That goes by the code alone, so a
note opened a year later says it too, and it is right again if the code is
put back.

**Run the stale cells** (`\nx`) runs those, and the cells that have not run
yet or ended in an error. A cell whose code, and everything it uses, is as
it was when it last ran is passed over, and the message says how many were.
In a kernel started since, it first runs the cells above that the others
need, for what they define is no longer there.

A cell can say what it uses, in place of all the cells above it:

```` text
```python name=load
data = read("runs.csv")
```

```python uses=load,limits.toml
fit(data, open("limits.toml").read())
```
````

`uses=` lists [named blocks](#named-blocks) of the note and files (from the
note's folder), with commas between. The second cell is out of date when its
own code, the block `load` or the file `limits.toml` changes, and a change
to any other cell leaves it alone. The files are watched while the note is
open. `uses=` with nothing after it says that the cell needs nothing else.
A folder can be named too: it changes when a file in it does. (The preview
and a PDF go by the code, and do not look at the files.)

## Literate code

A note can be where a program is written: the text explains it in the order
that reads best, and its code blocks are written out to the source files a
compiler wants.

```` text
```cpp file=src/lexer.cpp
int next(const char*& p) {
    <<skip-blanks>>
    return *p ? *p++ : 0;
}
```

Blanks mean nothing here.

```cpp name=skip-blanks
while (*p == ' ') ++p;
```
````

| Keys | Command | |
|---|---|---|
| `\NMw` | **Write the note's code to its files** | Each file the note names, made or brought up to date |
| `\NMb` | **Bring edits back to the note** | What was changed in the files, put in the blocks it is from. In a source file, for that file |
| `\NMg` | **Go between the note and its source file** | From a line of a block to that line of the file, and back |

`file=` after the language names the file a block goes to, from the note's
folder. Blocks that name the same file go one after another. For a project
somewhere else, put its folder in the note's front matter:

``` text
---
code: ~/Dev/uart
---
```

A name with blanks is quoted (`file="my notes/a.py"`). Pandoc's way,
as in ```` ```{.python file=a.py} ````, works too. The preview shows each
block's file or name beside its language.

### Named blocks

A block with `name=` is included by a line with that name alone in `<<` and
`>>`, in any other block: one of a file, or a cell that is run. Its lines go
in there, indented as far as that line is. Blocks of the same name go in one
after another, and an included block can include others. `F12`, `gd` or
`\Ng` on such a line goes to the block. A line of code that really is
`<<name>>` is written `@<<name>>`.

A block that is included by another, or goes to a file, is a part of
something else: **Run all the cells** leaves it out, and with the cursor in
it `Shift+Return` still runs it.

In a cell [under the debugger](python.md#debugging-a-cell), a breakpoint in
a block it includes stops there, and the stack names the block's own lines.
A [slider](python.md#sliders) in such a block runs the cells that include it.

### Edits in the files

The files can be edited like any others. After a block's first line, the
note says where the two differ: `○ not written yet`, `⟳ changed since it was
written`, `⟳ edited in the file`, `⟳ changed here and in the file`. In the
source file, the status bar names the note it is from, and a click there
goes to the line in the note.

**A file you edited is never written over unasked.** blit remembers each
file as it was when it and its note last agreed. If it is another now,
**Write the note's code to its files** asks what to do with it:

- bring its edits back to the note;
- look at what that would change first;
- write over it, or look at that first;
- leave both as they are.

If the note changed too, the changes of both are kept, and where they
changed the same line you choose whose is taken. A file that was there
before the note named it is asked about as well. What is written, and what
is brought back, is undone with **Undo the last change to files**.

Bringing back is exact: blit writes the note out again to check it, and if
the blocks cannot give the file you have, it changes nothing and says which
line is in the way. An edit to a block that is in several places is made in
each of them.

### Errors

A problem a [build](build-and-test.md#building) reports in such a file is listed for the note,
at the line and column it is from, so `F8` goes to the code you wrote. Its
place in the file is kept under it. Errors of cells that include blocks go
to the block's line in the same way. For a note on another machine, this
works while the note is open.

A note of a folder that [may not run](#several-folders-of-notes) writes no
files, and one that would make files outside its own folder asks first.

### SQL cells

A `sql` cell queries the data frames that the note's other cells made, by
their names, whatever language made them:

```` text
```python
sales = pd.read_parquet("sales.parquet")
```
```r
people <- read.csv("people.csv")
```
```sql
-- blit: as totals
SELECT city, sum(amount) AS total, any_value(size) AS size
FROM sales JOIN people USING (city) GROUP BY city
```
```python
totals.plot.bar(x="city", y="total")
```
````

DuckDB runs it, with DuckDB's SQL, which also reads files by their names
(`FROM 'sales.parquet'`, looked for in the note's folder). It runs inside
the kernel that holds the data, so that kernel needs it: Python's `duckdb`
and `pyarrow` packages, or R's `duckdb`, `DBI` and `arrow`. If they are
missing the cell says so, with the command that installs them. With no data
frames in the query, it runs in the note's Python. A cell can hold several
statements: the last one's rows are its output. A table you create stays
until that kernel ends.

The first 20 rows are shown under the cell, with how many there are.
**Show the value at the cursor** (`\nv`) opens them all in a table, to
scroll, sort and filter.

**A name for the rows.** With `-- blit: as NAME` as its first line, a cell's
rows become a data frame of that name in Python and in R, for the cells
below: pandas's where a cell has imported pandas, else Polars's, else a
pyarrow table; a data frame in R. Without a name, blit keeps up to 1,000,000
rows for the table.

**Nothing is copied that need not be.** A query reads the frames of its own
kernel where they are in memory. A frame of another kernel is written once,
as an Arrow file in memory (`/dev/shm`; the temporary folder where there is
none, as on a Mac, or it is full), and every kernel and blit's table read
that same memory. In a measurement, a 1 GB frame of Python's or R's was
queried and shown with less than 30 MB more memory in use. Numbers are
never converted; some other columns are when a language keeps them another
way, such as text in older versions of pandas. These files are yours alone to read, and are
deleted when the note's last kernel ends. `$BLIT_DATA` names their folder,
for a program of your own that reads Arrow files.

Data frames are pandas's, Polars's and pyarrow's in Python, and data frames,
tibbles and data.tables in R. An array has to be made one first
(`pd.DataFrame(a)`). A [notebook](python.md#sql-in-a-notebook) runs SQL too.

#### SQL on a database

A `sql` cell whose first line names a database, as
[a SQL file's](files.md#sql-files) does, runs there, with no kernel:

```` text
```sql
-- blit: query shop.db
SELECT city, sum(amount) AS total FROM orders GROUP BY city
```
````

A SQLite file's path is from the note's folder. The last statement's first
20 rows stay under the cell, and "Show the value at the cursor" opens them
all. What writes is asked about before it runs: if you cancel, nothing is
done and what the cell gave before stays. Completion offers the database's
tables and columns. Its rows are no data frame, so `-- blit: as NAME` is
refused. A cell on a database is out of date when one above it that writes to
the same database has changed.

## Jupyter notebooks as notes

**Import a Jupyter notebook as a note…** (`\NJ`) makes a note of the
notebook in front, or of an `.ipynb` file you choose, and opens it. Its text
cells are the note's text, its code cells are cells to run, and what they gave
is under them, with the pictures in the note's `attachments` folder. The
note goes into the notes folder, under the notebook's name. The notebook is
not changed.

**Export the note as a Jupyter notebook…** (`\NX`) writes any note or
Markdown file as an `.ipynb`: its text, its cells and what is saved under
them, pictures included. No cell is run for it. The notebook's language is that of
most of the note's cells. A shell cell among Python's starts with `%%bash`, so
Jupyter runs it, and a SQL cell with [`%%sql`](python.md#sql-in-a-notebook); cells in other languages say theirs as VS Code's do. A cell
that includes [named blocks](#named-blocks) has their code in it, and the
blocks themselves are text.

A notebook imported and exported again has the same cells, outputs and order.
For that a copy of the notebook is kept beside the note's pictures, and the
note's front matter names it (`notebook: Lab 3.ipynb`). A note cannot show
everything a notebook has (HTML, a widget, each cell's id and tags). What
belongs to a cell you did not change is taken from that copy. If the copy is
deleted, the export has what the note shows.

| In the note | In the notebook |
|---|---|
| Text | A Markdown cell, up to the next cell |
| `<!-- cell -->`, `<!-- /cell -->` | Where a Markdown cell starts and ends, if the text alone does not say. No preview shows them |
| ```` ```python ````, and what is under it | A code cell and its outputs |
| ```` ```yaml cell ```` | A code cell, though blit does not run that language |
| ```` ```raw ```` | A raw cell |

A block of data or markup without `cell` (```` ```json ````) stays in the text
around it.
## Runbooks

A runbook is a note (or any Markdown file) whose tasks are the steps of
something done again and again: a release, a board brought up, a server
restarted. A step can have code under it:

````
- [ ] Say that it starts
- [ ] Stop the service
  ```sh
  systemctl --user stop demo
  ```
- [ ] Look at the graphs
````

**Start or continue the runbook** (`\NSs`) begins a run of it: a copy, a
note of its own beside the runbook (`Deploy run 2026-12-24 18.30.md`), which
opens at its first step. The runbook stays as it is. **Do the runbook's next
step** (`\NSn`) does one step and stops:

- a step with code runs it, as [Running cells](#running-cells) does, in the
  kernel the run's other steps used, with what it prints saved under it
  ([a file's or another block's part](#literate-code) is not run);
- one without is yours to do: blit asks what came out (it may be empty).

Either way it is ticked, who did it, when, how long it took and what came out
go on a line under it, the note is saved, and `← step 3 of 7` marks the one
that is next:

```
- [x] Stop the service
  - done 2026-12-24 18:32 (3 s) by Test Person
- [ ] Copy the files
  - failed 2026-12-24 18:33 (120 ms) by Test Person: no space left on device
```

A step whose code fails stays the next one: put right what is wrong and do it
again, **Skip the runbook's step…** (`\NSk`, which asks why), or say yourself
that one went wrong with **Mark the runbook's step as failed…** (`\NSf`).
Every attempt keeps its line.

A run can be left at any step, for a minute or a week. **Start or continue
the runbook** on the runbook lists the runs that are not finished, each with
the step it is at, before it begins a new one; in the run itself it goes to
that step. The steps before it are not run again, and since the kernel is a
new one after blit was closed, a step should not count on a variable an
earlier one set. That a step has begun is in the note before its code
runs, so if blit or the machine goes down in the middle, the next time it says
that how the step ended is not known, and asks: run it again, it was done, or
skip it.

*Who* is git's `user.name` there, else the name of your account. A task with
tasks under it is their heading: they are the steps. The steps of a run are
not in the Tasks tab, and neither are a runbook's that says `runbook: yes` in
its front matter.

## Finding in notes

**Find in notes…** (`\sI`, or the command search) looks through every note
as you type, from any window. Each row is a line found (the first few of
each note), with its note and its line number; Enter opens the note there. With nothing typed, the notes
changed last come first.
[Search the documentation…](code.md#documentation-searched-all-at-once)
(`\sh`) finds them too, among the man pages, docsets, PDFs and the project's
documents.

| Typed | Finds |
|---|---|
| `parser tokens` | Notes with both words, anywhere in them. The last word can be the start of one, as it is still being typed |
| `"parse tree"` | The words together, in that order |
| `tag:math` | Notes with the tag `#math`, or one nested in it (`#math/algebra`) |
| `path:classes` | Notes with `classes` in their path from the notes folder |
| `folder:papers` | Notes of [the folders](#several-folders-of-notes) with `papers` in their name |

They go together: `tag:math path:2026 "normal subgroup"`. Capitals and
accents make no difference. A note's name and its other names count as its
words.

What is searched is what is in the files: text not saved yet is found once
it is saved.

## The index

The first search in a run of blit, or the first PDF opened (whose passages
in notes are shown on it), starts the index: every note read into
one SQLite file, one for each [folder](#several-folders-of-notes), in [blit's cache](install.md#where-blit-keeps-things) (its
`notes` folder), which the next run goes on from, reading again only the notes that changed. From then on it is
kept current as notes are saved in blit or changed by anything else (git, a
sync program, another editor), and the box shows how many notes it has. It
is a copy of what the files say: deleted or damaged, it is made again.

Ten thousand notes (32 MB) take about 2 seconds to read the first time, and
a changed note is found in under a tenth of a second. A name typed after
`[[` is looked up in them in a few milliseconds.
A file over 8 MB is found by its name only.
