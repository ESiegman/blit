# Notes

A folder of Markdown files, for what you learn: classes, topics, research.
Each note is a plain `.md` file, so git, a sync program or any other editor
works with the same folder.

On this page:

- [The notes folder](#the-notes-folder)
- [What is written in a note](#what-is-written-in-a-note)
- [Finding in notes](#finding-in-notes)
- [The index](#the-index)

## The notes folder

Notes are in `~/Notes`, in any folders inside it, unless
`blit.opt.notes.folder` (Settings, or `init.lua`) names another. It is a
folder of this machine, and blit does not make it: until it is there, what
needs it says so. Files and folders whose names start with a dot (`.git`)
are left out.

```lua
blit.opt.notes.folder = "~/Documents/Notes"
```

A note opens, is edited and is saved like any other file, and has its
[preview](files.md#markdown-preview).

## What is written in a note

Markdown, and in it:

| Written | It is |
|---|---|
| `[[Compilers]]`, `[[Compilers#Parsing]]`, `[[Compilers\|the class]]` | A link to a note by its name, to a heading in it, and with other text shown |
| `[text](classes/Compilers.md)` | Markdown's own link does the same |
| `![[parse-tree.png]]`, `![[parse-tree.png\|480]]` | A picture, and one 480 wide |
| `#algebra`, `#math/algebra` | A tag, and one nested in `math` |
| `- [ ] Read chapter 4 due:2026-01-20` | A task, and the day it is due; `- [x]` is done |
| `$x^2$`, `$$ ... $$` | Math in a line, and on lines of its own |
| `> [!definition] Group` | A callout, up to where the quote ends; `[!definition]-` starts shut |
| ```` ```python ```` ... ```` ``` ```` | A cell: code, with its language after the fence |

At the very top a note can have front matter: its tags, the other names it
goes by, and its date.

```markdown
---
tags: [cs/pl, compilers]
aliases: [COP 4020]
date: 2026-12-18
---
```

What is in code, in a comment (`<!-- ... -->`) or after a backslash
(`\#not-a-tag`) is only text. A number alone (`#12`) is not a tag.

## Finding in notes

**Find in notes…** (`\sI`, or the command search) looks through every note
as you type, from any window. Each row is a line found (the first few of
each note), with its note and its line number; Enter opens the note there. With nothing typed, the notes
changed last come first.

| Typed | Finds |
|---|---|
| `parser tokens` | Notes with both words, anywhere in them. The last word can be the start of one, as it is still being typed |
| `"parse tree"` | The words together, in that order |
| `tag:math` | Notes with the tag `#math`, or one nested in it (`#math/algebra`) |
| `path:classes` | Notes with `classes` in their path from the notes folder |

They go together: `tag:math path:2026 "normal subgroup"`. Capitals and
accents make no difference. A note's name and its other names count as its
words.

What is searched is what is in the files: text not saved yet is found once
it is saved.

## The index

The first search in a run of blit starts the index: every note read into
one SQLite file in [blit's cache](install.md#where-blit-keeps-things) (its
`notes` folder), which the next run goes on from, reading again only the notes that changed. From then on it is
kept current as notes are saved in blit or changed by anything else (git, a
sync program, another editor), and the box shows how many notes it has. It
is a copy of what the files say: deleted or damaged, it is made again.

Ten thousand notes (32 MB) take about 2 seconds to read the first time, and
a changed note is found in under a tenth of a second.
A file over 8 MB is found by its name only.
