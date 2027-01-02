# Files that aren't code

Files blit shows as more than text: Markdown, pictures, shaders run live, sound, PDFs, LaTeX and Typst, tables and data files (CSV, SQLite, Parquet, NetCDF, HDF5, Zarr, MAT-files), packet captures, network requests written as text, and the workbench's other tools.

On this page:

- [Markdown preview](#markdown-preview): [Diagram tabs](#diagram-tabs) · [A canvas for systems of blocks](#a-canvas-for-systems-of-blocks) · [Queues: throughput and latency](#queues-throughput-and-latency)
- [Pictures](#pictures): [Pictures as data: the inspector](#pictures-as-data-the-inspector)
- [Shaders, run live](#shaders-run-live): [A shader's inputs](#a-shaders-inputs) · [A shader that hangs](#a-shader-that-hangs)
- [Sound](#sound)
- [PDFs](#pdfs): [Passages in notes](#passages-in-notes) · [The document library](#the-document-library) · [LaTeX and Typst](#latex-and-typst)
- [Tables](#tables): [Plots](#plots) · [TensorBoard's logs](#tensorboards-logs) · [Benchmark results](#benchmark-results) · [Databases](#databases) · [Arrays and data files](#arrays-and-data-files) · [Files of arrays: NetCDF, HDF5, Zarr](#files-of-arrays-netcdf-hdf5-zarr) · [MAT-files](#mat-files)
- [Filters](#filters)
- [Packet captures](#packet-captures): [Filtering packets](#filtering-packets) · [Following a conversation](#following-a-conversation) · [The project's own packets](#the-projects-own-packets) · [Large captures, and times](#large-captures-and-times)
- [Network requests](#network-requests): [What a file says](#what-a-file-says) · [Conversations](#conversations) · [Secrets in requests](#secrets-in-requests)
- [The workbench](#the-workbench): [JSON as a tree](#json-as-a-tree) · [The system log](#the-system-log) · [Log files](#log-files) · [A regular expression in each engine](#a-regular-expression-in-each-engine) · [Containers](#containers) · [The machine](#the-machine) · [Who holds a port or device](#who-holds-a-port-or-device) · [Disk use](#disk-use) · [Comparing files](#comparing-files) · [The hex view](#the-hex-view) · [Binary messages as a tree](#binary-messages-as-a-tree) · [Numbers and the calculator](#numbers-and-the-calculator) · [The scratchpad](#the-scratchpad) · [Scratch tabs](#scratch-tabs) · [Docsets](#docsets) · [Other markups](#other-markups)

## Markdown preview

**Cmd+Shift+V** in a Markdown file opens its preview in a split to the
right: the file drawn, in the theme's colours. It is drawn again as the
file is typed in, and scrolls to where the file's cursor is. Cmd+Shift+V
again brings it to the front; from the preview, it (or Esc) goes back to
the file. In the preview the arrows, `j` and `k`, Page Up and Page Down
(or Space and `b`), Home and End (or `g` and `G`) and the wheel scroll it;
a click on a link opens a web address in the browser, another file beside
this one in a tab, and `#heading` goes to that heading; an address that is
neither the web's nor a `mailto:` (an app's own scheme, `smb:`) asks
first, showing the whole of it. In a file that is
not Markdown (by its name, or the language chosen in the status bar), a
notebook or an SVG, it draws nothing and says so on the bottom line; a new
file of no language yet is taken as Markdown.

**Insert or update the table of contents** (`\Nu`) lists the headings
below the cursor as links, each by the name the preview (and GitHub) has for
it, a second heading of the same words told apart. With the cursor on the
title the list goes under it, and anywhere else above the block the cursor
is in. It stands between two comments, `<!-- toc -->` and
`<!-- tocstop -->`: the same command again, from anywhere in the file, writes
what is between them anew. **Copy a link to this heading** (`\NY`) copies
`[Set up](#set-up)`, for the heading the cursor is at or under.

A Markdown file can be shown drawn in its own tab as well, where you type,
as notes are: [Live note editing](notes.md#live-note-editing).

**Cmd+Option+V** (Ctrl+Alt+Shift+V on Linux), Preview in place of the file,
shows the preview over the file, in the file's own split, and makes none. The
same keys or Esc go back, and the preview is closed: the file has its
cursor, its undo and its unsaved text as they were. A Markdown preview
begins at the lines the file showed; read on in it, and the file comes back
at the lines you got to. It is there for all that has a preview beside its
file: Markdown, notebooks, SVG pictures, diagrams (`.dot`, `.gv`, `.puml`,
`.d2`, `.mmd`, `.c4`, `.bd`, `.memmap`, `.ld`), [systems of blocks](#a-canvas-for-systems-of-blocks) (`.blocks`), [queues](#queues-throughput-and-latency) (`.queues`),
JSON as a tree, the other markups and the tables of an FPGA tool's report.

![the preview of a note: a sequence diagram, a table, coloured code and a pie](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/markdown.png)

It draws headings (each level its own, below), **bold**, *italic*, `code`,
~~struck~~ text, links and autolinks (and links defined elsewhere with
`[name]: url`), lists (nested, numbered from any number in a column,
`- [ ]` tasks as a square, crossed when done),
quotes (nested), tables (aligned as their `:--:` says, cells wrapped to
fit, below), fenced and indented code (on a tinted band, the language at its
top right; a block in a language blit has a grammar for, by its name,
`c++`, `py`, `sh`, `yml` or another file ending, is coloured by that
grammar in the theme's colours, on the preview's thread; a `diff` or
`patch` block has its added lines in the colour the Git views give them,
its removed ones in the errors' colour, a hunk's `@@` header in the accent
and a file's header quiet), rules, line breaks, HTML (below; comments
left out), math (below), `==highlighted==` text, definition lists (a
term on a line of its own, then `: what it means` lines: the term bold,
each definition indented under it, numbered quietly when there are more
than one), and leaves out front matter.

**Headings** are told apart by what a grid of cells has. The top three
levels have a colour each and the lower three share a fourth. Levels one
to four are bold, the fifth bold and slanted, the sixth slanted only. The
first has a heavy line under it in its own colour, the second a light,
quiet one; those two have two blank rows above them, the others one. The
colours are the theme's: `markup.heading.1` to `markup.heading.4` (the
last for levels four to six) where it names them. Where it names only
`blit.opt.markup.heading`, as the built-in themes do, or none, the first level has
that colour and each level under it the first of the theme's other
colours (its functions', types', keywords', strings') that no level above
has taken.

**Tables** have quiet lines (the theme's muted colour) and a tinted
header, one band across all its cells. One too wide for the preview
gives each column room for its longest word and shares out the rest as
each would take it, so that a column of long text wraps least. When a
cell's text wraps, a line
between the rows below the header keeps each row's lines apart; a table
whose cells all fit on a line has none. Columns stay in line with wide
characters and emoji (a family or a flag in one cell's width) in them.

**Math** is drawn as TeX sets it (fractions, roots, matrices, integrals,
`cases`, `align` and its kin, braces and accents over what they span),
in the text's colour, in light and dark. blit has the parts of TeX that
do this ([MicroTeX](https://github.com/NanoMichael/MicroTeX), with the
font XITS Math) built in, so there is nothing to install. It is math by
GitHub's rules: `$...$` and `` $`...`$ `` within a paragraph, not past a
hard line break (not `$5 and $6`, nor with a space just inside a `$`,
nor in code), `\(...\)` too, and display math (`$$...$$` or `\[...\]`,
on lines of their own) on rows of its own, in the middle. A formula
stands on the line's own baseline; one taller than a line of text (a
fraction, a sum) has rows made for it above and below, in a list, a
quote or a table's cell too, and one wider than the preview is made
smaller, down to half its size. `\color` and `\textcolor` colour a part
of it.

In the file itself, resting the mouse on a formula, or `K` (Cmd+I,
Ctrl+I on Linux) with the cursor in it, shows it drawn in a box, as it
stands in the text, not yet saved too, with what is wrong with it where
it can't be drawn.

A formula is text, in italics, for the moment until it is drawn, and
stays so where it can't be: a command MicroTeX has not got, a brace left
open, a letter its font lacks, a definition (`\newcommand`, which would
change the formulas after it). A notebook's Markdown cells draw theirs
as well; the math in a cell's outputs is text. In that text, each of a
display formula's rows (TeX's `\\`) is in the middle, and Greek letters,
operators, relations and arrows are Unicode's (`\alpha` α, `\le` ≤,
`\to` →, `\int` ∫); a power or an index is raised or lowered where
Unicode has a character for all of it and the font draws them (x², aᵢⱼ,
∑ₙ₌₁), else written `x^(n+1)`; `\frac{a}{b}` is a/b (in brackets where a
part needs them), `\sqrt` √ (∛, ∜), `\mathbb{R}` ℝ, `\binom{n}{k}`
C(n,k), `\text{...}` its words, and accents go over one letter (x̂, v⃗).
Sizing, `\left`/`\right` and environments' names go; what blit does not
know stays as it was written. (In the outline and in the links to
headings a formula is this text too.)

**HTML** in the text is drawn as GitHub draws it, in blit's own way:
`<kbd>` is a key, on the code's tint; `<sub>` and `<sup>` are lowered and
raised in Unicode's characters where it has them all and the font draws
them (H₂O, x², 1ˢᵗ), else written `_2` and `^2`; `<mark>` (and
`==text==`) is on a highlighter's tint; `<b>`, `<strong>`, `<i>`, `<em>`,
`<u>`, `<ins>`, `<s>`, `<del>` and `<code>` look as their Markdown does;
`<a href>` is a link; `<br>` breaks the line; other tags go and their
text stays. In blocks of HTML, `<h1>` to `<h6>` are headings, a `<p>`,
`<div>` or heading with `align="center"` (and `<center>`) is in the
middle, `<hr>` is a rule, and `<details>` is open: its `<summary>` bold
after a `▾`, what it holds under that, indented (Markdown in it too).

**Alerts** (GitHub's: a quote whose first line is `[!NOTE]`, `[!TIP]`,
`[!IMPORTANT]`, `[!WARNING]` or `[!CAUTION]`, in any case, alone on its
line) are callouts: a heavier bar and a bold title, both in the kind's
colour (the theme's blue, green, purple and yellow, and its colour for
errors), and what the alert says under the title in the text's colour,
its lists and code as anywhere else. A quote with any other tag, or with
nothing after its tag, stays a quote.

**Footnotes** (`[^1]` or `[^name]` in the text, and `[^1]: what it says`
anywhere, with more lines or paragraphs indented under it) are numbered
in the order the text first refers to them, whatever they are called.
Each reference is a small raised number (`¹`; `[1]` in a font that has
no raised digits), and a link: a click on it goes to the footnote. The
footnotes are drawn at the end under a short rule, each with its number
and its text as Markdown, then `↩`, a link back to the first place that
referred to it. A footnote nothing refers to is not shown, as on GitHub;
a reference to one that is not defined stays as it was typed.

**Pictures** that are a paragraph of their own (`![alt](file.png)`, or a
row of them; one inside a link too) and HTML's `<img src=... width=...>`
are drawn, from files beside the Markdown file or anywhere on its machine
(another machine's, for a file opened over ssh): one pixel of the picture
to a point, or the size `width`/`height` ask for, made smaller to fit
across the preview and within its height, in the middle where the HTML
says `align="center"`. A click opens the picture in its own tab (or
follows the link it is in). An SVG is drawn at the size it takes there; an
animation plays while its rows are on show, and waits where it was while
they are not. A picture in the middle of a sentence (but for [a
note's](notes.md#pictures-files-and-embeds)) shows its alt text, as
a link, and so does one that cannot be read.

**Pictures on the web** (`![](https://...)`) are not fetched unless
`blit.opt.markdown.web_pictures = true`: until then their alt text shows,
as a link. With it, the system fetches them (on a thread of their own,
20 seconds at most, no cookies kept) and blit keeps them in its cache
folder (`~/Library/Caches/blit/pictures`), fetching one again after a day;
one that cannot be fetched then is shown from the copy kept.

**Graphviz's DOT** files (`.dot`, `.gv`: CMake's `--graphviz`, a
compiler's call graph) preview in a [diagram tab](#diagram-tabs) beside
them, not the Markdown preview: the flowchart they say, drawn as Mermaid's
are (below), their nodes with their shapes and labels, their edges with
theirs, `rankdir`, and each `cluster` subgraph as a subgraph, painted
again as the file is edited. A file that is not a graph says why.

**Mermaid diagrams** (` ```mermaid ` blocks) are laid out and drawn by
blit itself, with no browser, no JavaScript and no SVG library.
The kinds below are pictures, in the middle of the preview:
blit lays them out in points, draws the shapes with its own anti-aliased
rasterizer and the text from the editor's font's own outlines, at the
size they are shown at (the display's density, the preview's width), so
they are the same pixels on a Mac and on Linux. Their colours are the
theme's (the boxes in its type colour, the text in its text colour, the
lines a little quieter), the text the editor's font at its size, and a
character it lacks from the editor's fallback fonts (one in no font, an
emoji, is a box). One wider than the preview is made smaller to fit (a
left-to-right one is laid out top to bottom first, and then closer
together, if that fits better), never cut off; it is drawn again when
the width, the theme, the font or the display changes.
The pictures drawn lately are kept, so that typing elsewhere in the file
never lays one out again. A click on one does nothing.

- `graph` / `flowchart`, in any direction (TD/TB, BT, LR, RL): every node
  shape (`[ ]` rectangle, `( )` rounded, `([ ])` stadium, `[[ ]]`
  subroutine, `[( )]` cylinder, `(( ))` circle, `((( )))` double circle,
  `{ }` diamond, `{{ }}` hexagon, `[/ /]` and `[\ \]` parallelograms,
  `[/ \]` and `[\ /]` trapezoids, `> ]` flag; `A@{ shape: ... }` by
  name), edges plain, dotted (`-.->`), thick (`==>`), hidden (`~~~`),
  without heads (`---`), with circles or crosses, both ways (`<-->`),
  longer for each dash more (`--->`), with text (`-->|yes|`,
  `-- yes -->`, on a pill over the line), chains (`A --> B --> C`) and
  `&`. Subgraphs are titled boxes round their nodes, nested (32 deep at
  most), each in its own `direction` when no edge goes into it (as
  Mermaid's rule is); an edge may go to a subgraph itself, from it to
  something in it, or round from it to itself, and edges that come in at
  its title pass beside it. `classDef`, `class`, `:::name`,
  `style` and `linkStyle` colours (fill, stroke, its width and dashes, the
  text's colour) are used; `%%` comments and a front matter `title:` too.
  Nodes go in ranks (Sugiyama's way, as Mermaid's dagre does), ordered to
  cross as little as they can and placed in balance with their
  neighbours; edges are smooth curves that leave and meet their nodes'
  borders (a decision's from its tip, or a corner when they go off to
  the side), spread along a side when several share it, and go round
  what is in their way; an edge back up a loop goes round beside the
  others, and a loop on a node is a round one beside it. Long text
  wraps; a Markdown string's `**bold**` and `*italic*` are drawn so. One
  too large to lay out in good time (many thousands of edges' worth of
  ranks) says so.
- `stateDiagram` / `stateDiagram-v2`: states (`state "..." as X`,
  `X : text`), `[*]` as start and end dots (each composite state's its
  own), transitions with what they say, composite states as boxes with
  their name in a band (nested, with their own `direction`), choices as
  small diamonds, forks and joins as bars, notes (`note left of`,
  `note right of`, on one line or up to `end note`) beside their state,
  `classDef` and `class` colours. (Concurrent regions, `--`, are laid out
  as one.)
- `classDiagram`: classes as boxes of three parts (the name, with its
  annotations such as `<<interface>>` over it; the attributes; the
  methods, `name(args) : type`), visibility marks as written, generics
  (`List~T~` as `List<T>`), static members underlined and abstract ones
  (and an `<<abstract>>` class's name) slanted. Members come from
  `class A { ... }` blocks or `A : +member` lines; `class A["Label"]`
  names one. Every relation, with its ends: inheritance (`<|--`) and
  realization (`<|..`) with a hollow triangle, composition (`*--`) a
  filled diamond, aggregation (`o--`) a hollow one, association (`-->`)
  and dependency (`..>`) an arrowhead, an interface (`()--`) a ring,
  links (`--`, `..`); dotted ones dashed; both ends at once
  (`<|--|>`); how many at either end (`A "1" --> "*" B`, beside the line
  by its box) and what it says (`: label`, on a pill). `namespace`s are
  titled boxes round their classes; `note` and `note for A` are notes
  (beside their class); `direction`, `style`, `classDef`, `cssClass` and
  `:::` colours too. Laid out in ranks as flowcharts are, each parent
  over its children.
- `erDiagram`: entities as tables (the name in a band, then a row for
  each attribute: its type, name, keys `PK`, `FK`, `UK` and comment, in
  columns, rows in turn a little stronger), `p[Person]` and `"a name"`
  names. Relations end in crow's feet for each cardinality (`||` only
  one, `|o` zero or one, `}|` one or more, `}o` zero or more; or in
  words, `one or more`, `zero or one`, `1+`, ...), solid when
  identifying (`--`, `to`), dashed when not (`..`, `optionally to`),
  with what they say on a pill. `direction`, `style`, `classDef` and
  `class` too.
- `sequenceDiagram`: participants in a row across the top and again at
  the bottom, a lifeline down from each; `participant`, `actor` (a stick
  figure), `as` names, `A@{ "type": "database" }` (a cylinder) and
  `"collections"`; `box` round participants, in its colour, with its
  label; `create` (the box drawn where the message that makes it arrives)
  and `destroy` (its lifeline ended with a cross). Messages of every
  kind: solid and dotted, with an arrowhead (`->>`), none (`->`), a cross
  (`-x`), an open head (`-)`, async), both ways (`<<->>`); to oneself, a
  loop out and back. Activations (`+` and `-` on a message, `activate`
  and `deactivate`) are bars on the lifeline, nested ones beside each
  other, and messages end on their edges. Notes left of, right of or over
  one or two participants; `loop`, `alt`/`else`, `opt`, `par`/`and`,
  `critical`/`option` and `break` frames, nested, with a tab saying what
  they are and their conditions; `rect` colours behind what is in them;
  `autonumber` (with a start and a step, and `off`) in circles at each
  message's start; `title`. The gaps between participants are as wide as
  what passes between them needs; long text wraps; a lifeline stops for
  the text over it. Colours a box or a `rect` names are made quieter in a
  dark theme, so that the text on them stays readable. One too wide for
  the preview is laid out narrower (text wrapped shorter, boxes and gaps
  smaller) before it is made smaller.
- `pie`: wedges round from the top, each slice's share on it where it
  fits, a legend beside it (under it, when that fits the preview better)
  with each slice's colour, name and share, the title over it (`pie title
  ...` or `title ...`, wrapped to the preview); `showData` puts each
  value in the legend too. The colours are the theme's own, those not too
  like one another (then the same again, quieter).
- `gantt`: a task a row, as a bar from its start to its end against a
  date axis, in its section's band (the sections' names at the left, the
  bands in turn lighter and darker, each in a colour of its own); `title`,
  `dateFormat` (Day.js's tokens: `YYYY-MM-DD`, `DD/MM/YYYY HH:mm`, `X`,
  `MMM D YYYY`, ...), `axisFormat` (strftime's: `%Y-%m-%d`, `%b %e`,
  `%H:%M`, ...), `tickInterval` (else the ticks are as close as their
  labels let them be, on days, weeks, months or years), `topAxis`. Tasks
  are `done` (grey), `active` (outlined), `crit` (red) or `milestone` (a
  diamond at its date); they start at a date, `after` other tasks (the
  latest of their ends) or after the task before, and end at a date,
  `until` other tasks, or after a length (`3d`, `2w`, `12h`, `30m`, `1M`).
  `excludes` (`weekends`, days' names, dates) shades those days, and a
  length skips them (as Mermaid's does); `includes`, `weekend friday`,
  `weekday`, `inclusiveEndDates` too. A task's name is in its bar when it
  fits, else beside it (wrapped if it must be). Today is marked only when
  `todayMarker` asks for it (with its `stroke`, `stroke-width` and
  `opacity`). Dates are the calendar's own, with no time zones.
- `mindmap`: nested by indentation, from the root out to both sides (half
  of its branches to the right, by how tall each is), or to the right
  only when that is narrower and both do not fit; each branch in a colour
  of the theme's, joined by curves thinner the further out. Shapes:
  `[square]`, `(rounded)`, `((circle))`, `))bang((`, `)cloud(`,
  `{{hexagon}}`, and plain text (a box with a line under it). Long text
  wraps, narrower while the mindmap is too wide. (`::icon()` is left out.)
- `timeline`: a `title`, `section`s as bands over their periods, periods in
  a row along an arrow, each with its events (`2004 : Facebook : Google`,
  or `: Google` on a line of its own) in boxes under it, joined by a dashed
  line. Columns are as wide as the text needs (within bounds; longer text
  wraps), and a timeline wider than the preview goes on in rows under it,
  a section kept whole on a row where it can be.

A `wavedrom` block is a WaveDrom timing diagram, its WaveJSON written as
WaveDrom's own examples write it (keys bare, strings in single quotes,
comments, a comma after the last element all read). Each signal is a row,
its name at the left and its wave a cell a character: `0` `1` (`l` `h`,
and `L` `H` with an arrow at the edge) its levels, `p` `n` (`P` `N`) a
clock's period, `x` not known (hatched), `z` floating (the middle line),
`=` and `2` to `9` a value in a box with its text from `data` in turn
(smaller in a narrow box, left out where it does not fit), `.` the one
before held, `|` a gap. `period` stretches a character over several cells,
`phase` moves it left, `config`'s `hscale` widens the cells. `{}` is an
empty row, a list in `signal` a group (its name first, over its rows,
which are set in), and `head`'s and `foot`'s text go above and under.
A diagram source that is WaveJSON in a `mermaid` block is drawn the same,
and a `.wavedrom` or `.wavejson` file previews in a
[diagram tab](#diagram-tabs), as does a Mermaid `.mmd` or `.mermaid` one.
`node` names points on a wave, and `edge` draws arrows between them
(`'a~>b text'`: `~` a curve, `-|` at right angles, `<` and `>` their
heads).

### Timing constraints

A timing diagram can say what must hold in it, as `constraints` beside
`signal` (WaveDrom itself passes over them):

```js
{ signal: [
    { name: 'sck',  wave: 'p....' },
    { name: 'mosi', wave: 'x3.4.', phase: 0.3 } ],
  config: { cell: '10ns' },
  constraints: [
    'tSU: setup mosi before sck rise >= 5ns',
    'tH: hold mosi after sck rise >= 2ns' ] }
```

Each is a name and a rule:

- `setup D before CLK rise >= 5ns`: from the data's last change to each
  such edge of the clock, where the data is known. (A change drawn at the
  edge itself is one the edge causes: it counts for hold.)
- `hold D after CLK rise >= 2ns`: from the edge to the data's next change.
- `A rise to B fall <= 8ns`: from each edge to the first of the other after
  it (`rise`, `fall` or `change`; the same one twice is a period). Points
  that `node` names do too: `a to b 2ns..5ns`.
- `CS low >= 40ns`, `CS high ...`: how long a level lasts.

Limits are `>=`, `<=`, `>`, `<`, `=` or a range, in cells, or in time once
`config`'s `cell` says how long a cell is. Each constraint is a row under
the signals, with what it measured. A broken one is red there and on its
signal's wave, and is said in words under the diagram. Over a gap (`|`)
in a wave it measures, the time is longer than it is drawn, so only what is sure is said.
**Check the timing diagram** (command menu `u` `T`) opens the one at the
cursor in a diagram tab that follows the text: `j` and `k` choose a
constraint, `Enter` goes to its line, and `t` lists every measure.

A `memmap` block is a chip's memory map, its lines as a
[`.memmap` file](embedded.md#a-memory-map-drawn) has them.

A diagram with a mistake in it shows its code, under a line that says
what and where (`mermaid: line 3: ...`). Other kinds show as code, with a
line that says so.

**PlantUML, D2 and C4** are drawn the same way, by blit itself: no Java, no
`d2`, no Graphviz and no server. A block is named by its language
(` ```plantuml ` or ` ```puml `, ` ```d2 `, ` ```c4 `), and a file of one
(`.puml`, `.plantuml`, `.pu`, `.iuml`, `.wsd`, `.d2`, `.c4`, and Mermaid's
own `.mmd` and `.mermaid`) previews in a [diagram tab](#diagram-tabs) beside
it. What a diagram asks for that blit does not draw is said under it, with
its line (`plantuml: line 4: skinparam is not drawn`), and the rest is
drawn; a mistake, or a kind that is not drawn at all, is said with its line
over the code.

- PlantUML: sequence diagrams (participants of every kind, boxes,
  activations, `autonumber`, groups, notes, dividers, delays, `ref`,
  `return`, creation and destruction, messages from outside); class, object,
  map and entity relationship diagrams (members with `{static}` and
  `{abstract}`, separators, stereotypes, `extends` and `implements`,
  packages, notes, every common arrow end); use case, component and
  deployment diagrams (each kind in its own shape, containers, interfaces,
  notes); activity diagrams (`if`, `switch`, `while`, `repeat`, `fork`,
  `split`, partitions, swimlanes as boxes, connectors, notes); state
  diagrams (composite states, choices, forks, history); mindmaps; work
  breakdowns; and Gantt charts (lengths, `then`, starts and ends by date or
  by another task, closed days, milestones, how much is done). Several
  `@start`s in a file are several diagrams. `!define` and variables are
  followed; `!include`, functions and `!if` are not. Of the direction hints
  in arrows, up and down are followed. Timing, network, wireframe (Salt),
  Archimate, JSON and YAML diagrams, and the old `(*)` activity diagrams, are
  not drawn, and say so.
- D2: shapes, containers, connections (chains, `<->`, labels, arrowheads
  and crow's feet), Markdown text, `sql_table` and `class`, sequence
  diagrams, `classes`, variables, `null`, the styles that are colours,
  lines, bold and italic, `multiple`, `3d`, and `direction`. Layers,
  scenarios and steps are each a diagram of their own. Grids are laid out as
  any container is; globs, imports, icons and `near` (but for a title's) are
  not followed, and say so.
- C4: the macros Mermaid's C4 diagrams and C4-PlantUML share (people,
  systems, containers, components, their databases, queues and `_Ext`s,
  boundaries, deployment nodes, `Rel` and its directions, element and
  relation styles), in a `c4` block, in Mermaid (`C4Context`) or in PlantUML
  (`!include <C4/C4_Container>`), in C4's own colours.

### Diagram tabs

The diagrams blit makes of what it reads (a trace as a sequence diagram,
a block design, a [memory map](embedded.md#a-memory-map-drawn), a Graphviz, PlantUML or D2 file, an import graph, a Simulink model, a
module's block diagram, the architecture checked, the debugger's graph
of a value, a compiler's IR as a
[control-flow graph](c-cpp.md#control-flow-dominators-and-calls)) each open in a tab of their own, laid out and drawn by blit
itself as the Mermaid diagrams below are, with no Markdown page between:
a heading (and a legend, where its colours mean something), then the diagram (its
words in the UI's face, its boxes a neutral grey that the chosen one's
accent stands out from), zoomed
and moved about as a picture is (`+` `-` `0`, the wheel, a drag). One too
wide for its split is not shrunk past reading (70% of its words' size): it
opens at its top left, the rest of it a drag away. `j`
and `k` (or `Tab`) choose its boxes in reading order, as does a click;
the box chosen is lit, and the tab's bottom row says what it is (a
block's IP, a module's imports, an instance's clock). `Enter` goes into
the diagram a box holds (a subsystem's, a submodule's) and `Backspace`
back out, else to the box's place in the source (`s` goes to its source
when it holds a diagram too). In a model whose [code was
generated](matlab.md#generated-code) that place is the block's C or HDL.
`]` and `[` go through a page's other
diagrams. Where there is more than a diagram (a block design's address
map, the import cycles' lines), `t` opens it in a tab beside it, its
tables' columns lined up as text (made again as a followed file changes).
A diagram file's boxes are its nodes, `Enter` going to the line that
first names one; what it has that is not drawn is said, with its line, over
the diagram.
Mermaid blocks in Markdown files stay in the Markdown preview, but for a
state diagram that is run.

**Save the diagram as a picture or text…** (command menu `u` `P`) writes the
diagram on show, all of it, by the name you give it:

- `.png` (two pixels to a point) or `.svg`, in the theme's colours. An SVG's
  words are outlines, so it looks the same where the font is not installed.
- `.mmd`: its text as Mermaid, which you can edit with the picture beside it
  (**Cmd+Shift+V**).
- `.md`: the same text in a `mermaid` block at the end of that Markdown file, a
  design document for one (a new file if there is none by that name).

A name that is taken is asked about first, and the file that was there comes
back with one undo ([a name that is taken](editing.md#a-name-that-is-taken)).

A canvas, a memory map, a schedule and a timing diagram have no Mermaid text:
they are saved as pictures. A schematic or a netlist's tab in front is saved
the same way, as a `.png` or an `.svg` (also **Save the schematic as a
picture…**, command menu `h` `$` `p`): the module or the part on show, whole.

### A canvas for systems of blocks

**Open the block canvas** (command menu `u` `B`) draws a system as blocks
with typed ports, wired to each other. It asks for a file, a new one or one
that is there, and opens the canvas beside its text; with a `.blocks` file in
front it opens that one's (so does Cmd+Shift+V). The file is the drawing:
every edit on the canvas is an edit of its text, one undo step, and an edit
of the text is drawn at once. So a system is diffed, reviewed and merged as
code is, and the same text always draws the same picture.

```blocks
# comments, order and spacing are left as they are
system "Camera"

type pixels = axis[24]

block cam "Image sensor" at 0 0
  out video  pixels
  io  ctl    i2c

block isp "Image pipeline" at 30 0
  in  raw    axis[32]

wire cam.video -> isp.raw "frames"
```

- `block NAME "label" at X Y`: its label and its place (in cells of the
  grid) may be left out. Blocks with no place are laid out along their
  wires, and are given one by the first edit on the canvas.
- `in`, `out` and `io NAME TYPE`: the ports of the block above. A type is any
  word, with its width in bits in brackets if it has one: `clock`,
  `axis[32]`, `can`. blit knows no bus or vendor of its own.
- `type NAME = TYPE`: a name for a type, so that a width is changed once.
- `in NAME TYPE at ADDRESS SIZE`: a slave's end of a bus, with the addresses
  it answers (`in s_axi axil[32] at 0x4000_0000 4K`). The size is a power of
  two (`K`, `M` and `G` are read) and the address a multiple of it. Several
  masters may be wired to such a port, and the address is drawn beside its
  type.
- `module NAME`, `param NAME VALUE`, `regs "FILE"` and `external`: what the
  block above is made of, for [a system made from its
  blocks](fpga.md#a-system-made-from-its-blocks).
- `wire BLOCK.PORT -> BLOCK.PORT "label"`: from the port that drives.

**What does not match is marked**: the wire is red and dashed, and says why
on it (`24 ≠ 32 bits`, `axis ≠ i2c`). Checked are the two types, once their
names are followed; their widths, where both ends say one; the directions
(two inputs, two outputs, a wire that runs backwards); and inputs driven
twice. Two slaves that a same master reaches and that share an address are
both marked, and said with the addresses of each. A port with no type is
not checked. A line that does not read is said
over the drawing, with its number, and the rest is drawn.

| | |
|---|---|
| Choose a block | `h` `j` `k` `l` or the arrows, `Tab`, a click |
| Move it a cell | `H` `J` `K` `L`, Shift and the arrows, or drag it |
| Into its ports, on to a port's wire, to the wire's other end | `Enter` (`Esc` back out) |
| Add a block / a port to the one chosen | `a` (`cam "Image sensor"`), or a double click on nothing / `p` (`out video axis[24]`) |
| Wire the port or block chosen | `w`, then what to: ports that match first. Or drag from a port's dot to another port |
| Change what is chosen: a name, a label, a type | `e`, or a double click. Its wires follow a new name. With nothing chosen, the title |
| Take it out, with its wires | `x` or Delete |
| The next or previous wire that does not match | `]` `[` |
| Lay all the blocks out again | `o` |
| Undo / redo | `u` / `U` (or Ctrl+R), Cmd+Z / Cmd+Shift+Z |
| Save the file | Cmd+S |
| [Make its HDL](fpga.md#a-system-made-from-its-blocks), with a slave that has an address | `G` |
| Its line in the text | `s` |

A ` ```blocks ` block in a Markdown file is drawn in its preview.

### Queues: throughput and latency

A `.queues` file is a system of queues: what comes in, the stages it goes
through, each with a rate and a buffer. blit works out how much gets
through, how long that takes, which stage limits it and which queue is
full, and draws it. It suits a server's threads, a packet pipeline and a
chain of hardware blocks alike.

**Open the queue model** (command menu `u` `Q`) asks for a file, a new one
or one that is there, and opens its picture beside the text; with a
`.queues` file in front it opens that one's (so does Cmd+Shift+V). A new
one begins with a small example. The numbers are worked out again as the
text is edited.

```queues
queues "Packet pipeline"
source nic rate 900k/s                 # poisson: at random, unless said
stage parse "Parser" time 400ns servers 2 buffer 16
stage crypto time 1us fixed buffer 8 full drop
stage reply time 200ns delay 2us

nic -> parse -> crypto -> reply
parse -> reply 10%
```

A statement a line; `#` begins a comment.

- `source NAME "label"`: `rate 900k/s`, or `every 800ns`, or `rate max`
  (always one more, as fast as they are taken). `burst 8`: they come eight
  at once.
- `stage NAME "label"`: `time T`, what one takes (or `rate R`, how many one
  server does a second). `servers N`: how many at once (1). `buffer N`: how
  many can wait besides those (without it, any number). `full wait`: when
  it is full, what comes is held back where it is, which holds up the stage
  before; `full drop`: it is lost. `delay T`: time after it in which many
  are under way, as in a pipeline or on a wire.
- How times vary: `exp` (a stage's, unless said), `poisson` (a source's),
  `fixed`, or `cv 0.5` (the standard deviation over the mean).
- `a -> b -> c` says where they go. `a -> b 10%` sends a part; the rest goes
  the other ways, in equal parts. `-> out`, or a stage that goes nowhere:
  they leave. A way back (`check -> work 5%`) is a retry.
- `clock 100MHz`: times may be in `cycles`, and rates are shown by the
  cycle (`rate 0.5/cycle`).

The stage that limits the whole is outlined in amber, a queue that is full
most of the time or grows without end in red. What gets through and the
latency are said in words over the picture. `t` lists it all: the mean
time and the 50th, 95th and 99th percentiles, and for each stage how busy it is, how long it is held
back by the next, how many wait and for how long, how often its buffer is
full and what is lost. `s` goes to a stage's line.

**Where a formula gives the answer, it is the formula's** (M/M/c with or
without a limited buffer, M/G/1, Erlang's loss formula, networks of queues
by Jackson's theorem), and the list names it. The rest is simulated: the
same text always gives the same numbers, and the mean time says how far
off it may be. Queues that hold each other up in a circle and lock up are
said to.

**Beside a measured run**: `m` in the picture, or **Set a measured run
beside the queue model…** (`u` `M`), takes a run that is open in a tab,
the stretch chosen in it with `v` or else the whole:

- **Waves** (`.vcd`, `.fst`): a stage's ends are the two valid/ready
  handshakes in the scope of its name (as [the throughput
  list](hdl.md#validready-throughput) finds them), what comes in and what
  goes out. How many it holds, how long each stays and how often it is held up
  are counted from them.
- **A trace** (Chrome's JSON, or any other that opens in [a tab of
  spans](gpu.md#gpu-traces-across-processes-and-gpu-memory)): a stage's
  spans are those of its name (`parse`, `Parse #12`, `parse(int)`). How
  many, how long and how many at once come from them.

`measured NAME` on a stage or a source says what the run calls it, where
that is another name; `measured IN OUT` names two handshakes. Each number
is then shown beside the model's, with how far apart they are, and the
picture says what is furthest off. **None** in the same list takes the run
away.

A ` ```queues ` block in a Markdown file is drawn in its preview, without a run.

### Running a state machine

**Run the state machine** (command menu `u` `m`) steps a Mermaid
`stateDiagram` through its events in a diagram tab: the one at the cursor
in a Markdown file, a `.mmd` file's, or the state machine that
[an HDL design's tab](hdl.md#schematics-and-state-machines) shows. The
state it is in is lit, as is the arrow last taken, and each arrow it can
take has a number:

- `1` to `9` take that step, `u` (or `Backspace`) takes one back, and `r`
  starts again.
- `e` sends events that are typed: `start, tick*8, tick [bits == 8]`. It
  stops at one the state has no transition on, and says so.

An arrow's label is `event [guard] / action`, or a condition alone
(`!rx`). blit does not work guards out: where two arrows differ only by
theirs, you choose. Composite states, regions (`--`), choices, forks and
joins run too.

States nothing reaches are dashed in red. A state with something missing
is outlined in yellow: an event that states beside it take and it does
not, guards that leave a case out (`[bits < 8]` and `[bits == 8]` say
nothing of `bits > 8`), two arrows for the same event, or no way out.
Choosing a state says what, and `t` lists it all, with a table of every
state against every event. Say what is left out on purpose in a comment
in the diagram:

```
%% ignore IDLE: tick
%% ignore *: debug_break
```

The tab follows the text as it is edited, and keeps its place in the run
as long as the steps it took are still there.

### Citations

A Markdown file or a note cites the entries of a BibTeX file (`.bib`, and
BibLaTeX's names for the fields) as Pandoc has it: `[@knuth84]`,
`[see @knuth84, p. 3; @aho06]`, `@knuth84` in the sentence,
`[-@knuth84]` without the names, `@{a key: with marks}`. The preview, and
an exported PDF, write each as a link to its entry in a list of
references, which goes under the document's own last heading for it
(References, Bibliography, Works cited, Literature) when nothing is under
that yet, else at the end. Only what is cited is listed. A key in none
of the files is bold with a question mark; a lone `@name` that is no
entry's is a name, and code, math, links and addresses are left alone.

- **Which files**: those the front matter names (`bibliography: refs.bib`,
  or a list; from the document's folder), else every `.bib` beside it,
  else those of the nearest folder above it, up to the open folder's top
  or the notes'. They are read off the main thread, and again when they
  change.
- **How they are written**: `blit.opt.markdown.citation_style`,
  `"numbers"` ([1], in the order cited, the list as IEEE has it) or
  `"author-year"` ((Knuth, 1984), the list by names, as APA has it); a
  document's own is `citations: author-year` in its front matter.
- **Typing one**: an `@` lists the entries by key, names and title; what
  is typed filters them. **Insert a citation…** (`\Ni`) chooses from a
  list by names; with the cursor in a citation's brackets it is added to
  that one.
- **The hover** (and `K`, or Cmd+I) on a key says its title, authors, where
  it came out, its address and its line in the file; F12, `gd` or
  Cmd+click goes there.

### Pictures put into a document

Paste a picture (a screenshot, one copied in a browser) into a Markdown
file, or drop a picture's file on its text: it is saved beside
the document and linked where the cursor or the pointer is. A pasted one
is called after the document (`Lab 3-1.png`, then `-2`), a dropped or
copied file keeps its name (numbered if another has it), and one that is
in the document's folder already is linked where it is. A TIFF or a BMP
is saved as a PNG (a TIFF on Linux as it is, which nothing there reads);
the rest as they are. Text on the clipboard is pasted
as text. **Paste the picture and link it** (`\Nv`) is the same from the
menu, and says so if there is no picture. For a document on another
machine the picture is saved there. In a note, pictures go in one folder and
other files are linked: [Pictures, files and
embeds](notes.md#pictures-files-and-embeds).

### Export to PDF

**Export to PDF** (`\Ne`) sets the Markdown file or note in front (or the
one whose preview is) on pages and writes them beside it as `NAME.pdf`,
which opens in a split. blit draws the pages itself: no LaTeX, no
Pandoc, no browser. What is in the tab is exported, saved or not. A PDF of
that name that is not as blit wrote it is asked about first
([a name that is taken](editing.md#a-name-that-is-taken)).

If the document has [export profiles](#export-profiles), a list offers them
first, each made as a PDF, with **Plain PDF** to leave nothing out. That is
how a handout's PDF goes out without the solutions. A profile for HTML makes a
PDF too: without the same parts, and in its template if that is Markdown.

- **Text** is black on white in the system's sans-serif, or the family
  `blit.opt.markdown.pdf_font` names, found and copied as
  text; code is in the editor's font, in colour.
- **Diagrams** (every kind the preview draws) are shapes and **math** is
  TeX's, sharp at any size. **Pictures** are at the size the preview gives
  them, made smaller to fit; a JPEG goes in as it is. Those on the web
  only with `blit.opt.markdown.web_pictures`.
- **Links** work: to the web, to headings, footnotes there and back, and
  citations to their references. The headings are the PDF's outline.
- **Pages** are US Letter, or A4 with `blit.opt.markdown.paper = "a4"`,
  numbered at the foot. A heading stays with what follows it, no line of
  a paragraph is left alone, and a long table has its head on each page.
- `title:`, `author:` and `date:` in the front matter are the title over
  the first page, and the PDF's own.
- In a note, `[[Rings|the rings]]` is its text, `[[#Heading]]` a link,
  `![[plot.png|480]]` the picture, wherever it is in the notes folder, and
  `![[Rings]]` [what is in that note](notes.md#pictures-files-and-embeds).

What could not be done (a picture that is not there, a diagram with a
mistake, a link to nowhere, a key no file has) is said when it is written, and the
rest is exported. Links to other files are left as they are written.

### Export to HTML

**Export to HTML** (`\N5`) writes the Markdown file or note in front as one
page beside it, `NAME.html`, in one step. The document is neither changed nor
saved: what is in the tab is exported. All of it is, whatever profiles the
document has; **Export with a profile…** makes a page that leaves parts out.
What is in the page is under [Export profiles](#export-profiles).

### Export profiles

A document that goes out in more than one way (a PDF for the class, a page
for the site without the solutions) keeps how in its own front matter:

```yaml
export:
  handout:
    format: pdf
    leave out: [code, "# Draft notes"]
    template: report.md
  web:
    format: html
    leave out: ["[!solution]"]
    to: site/lab3.html
```

**Export with a profile…** (`\NW`) lists them, with **Every profile** to make
all the files at once, and **New profile…**, which asks for a name, the
format, what to leave out and a template, writes the profile into the document
and exports it. A document with none starts with that.

| Setting | |
|---|---|
| `format` | `pdf`, set as **Export to PDF** does, or `html` |
| `leave out` | The parts left out: `code`, `outputs`, `pictures`, `diagrams`, `tables`, `tasks`, `callouts`, `title` (the title block); `"# Draft notes"`, the section under that heading; `"#private"`, the sections, paragraphs and list items with that tag; `"[!solution]"`, the callouts of that kind |
| `template` | A file beside the document, in a folder `templates` there or in the notes folder's |
| `to` | The file, from the document's folder. Without it, `Lab 3-handout.pdf` |
| `paper` | `letter` or `a4`, for a PDF |

**HTML** is one file with everything in it: its style, the pictures, the
diagrams and formulas as shapes. It has no scripts and takes nothing from the
web to be shown, and HTML in the document comes through without anything that
could run. The message has a button that opens it in the browser.

**A template** is Markdown, for either format, with `{{body}}` where the
document goes:

```
---
paper: a4
margin: 2.5cm
font: Georgia
header: "{{author}} | {{title}}"
footer: "Page {{page}} of {{pages}}"
css: report.css
---
# {{title}}

{{contents}}

{{body}}
```

`{{title}}`, `{{date}}`, `{{author}}`, `{{file}}` and any other key of the
document's front matter are what it says; the title is else its first heading,
and the date today. `{{contents}}` is a list of links to the headings. The
settings at the top are all optional: a header or footer has up to three parts
between `|`, and `css` is a file of style for HTML. For HTML the template can also be a web page
(`report.html`), with `{{style}}` for blit's own style.

A template or a format that is not there stops the export and says so. A heading
to leave out that the document does not have is said, and the rest exported.

## Pictures

An image file (PNG, JPEG, GIF, BMP, TIFF, WebP, HEIC, AVIF, ICO, PSD and
the other kinds macOS reads; on Linux PNG, JPEG, GIF and WebP) opens in a tab of its own, from the side
panel, the finder, a drop, the command line or a link in the Markdown
preview, here or on another machine. The picture is fitted to the tab; a
small one (an icon, pixel art) is drawn larger by whole steps, its pixels
sharp squares, to about half the room; see-through parts show over a
checkerboard; the row at the bottom says what it is, how large, and how
far it is zoomed, and the pixel under the mouse: its place, and its red,
green, blue and alpha from 0 to 255 (`12,40  R 255  G 128  B 0  A 255`).

| | |
|---|---|
| Zoom in / out | `+` / `-` (or Cmd+= / Cmd+-), a pinch, Cmd+wheel (about the mouse) |
| Fit it to the tab / its actual size | `0` (or Cmd+0) / `1`; a double click switches between them |
| Move it (zoomed in) | drag it, the wheel, the arrows or `h` `j` `k` `l` |
| Copy it | `y` or Cmd+C (Ctrl+C on Linux), or "Copy the picture" (command menu `f` `;`) |

The whole picture is copied, as a PNG, to paste into another program (or
into a note here): a PNG as its own file's bytes, another kind at its own
size (8192 pixels a side at most), an SVG as large as it is shown and no
smaller than its own size. In the inspector and between two pictures
compared, what is copied is what the view shows, a pixel to each of the
picture's: the channel, the exposure and the colour map; the difference,
the marked pixels, the swipe, or the two side by side.

Zoomed in far, its pixels show as squares. Pictures are read on a thread
of their own (the system's ImageIO; on Linux libpng, libjpeg-turbo, giflib
and libwebp), turned the right way up as the camera says, and drawn by the GPU from textures of their own, with smaller copies
for when they are drawn small. A picture whose file changes is read again
when blit comes back to the front. A picture larger than 4096 pixels on a
side is read at 4096 (the row at the bottom says its own size), and one
not drawn for a minute is let go.

The values under the mouse are the picture's own, not the smaller copy's: a
PNG's as its file has them, another kind's as the system reads it (in
sRGB), an animation's those of the frame on show. They are read the first
time the mouse is over the picture, for one picture at a time. Those of a
picture of more than 64 million pixels, and of an animation whose frames
would take more than 128 MB, are a smaller copy's. A drawing with a bottom
row of its own (a diagram, a schematic) keeps that row as it is.

**Animations** (GIF, animated PNG and WebP, HEIC sequences on a Mac) play, as many
times as the file says, each frame for as long as it says (one that says
10 ms or less, as browsers do, for 100). Their frames are read together on
the pictures' thread (smaller, if all of them would take more than 128 MB)
and go up to the GPU as each is first shown. A timer wakes blit for the
next frame only while one is on show, in its tab in front or in the rows
of a Markdown preview on show: then the frame drawn is the only work done,
and nothing at all while it is not on show (it goes on from where it was
when it comes back). The row at the bottom says how many frames it has.
One too large to draw in a few seconds (over two thousand million pixels in
all its frames, as 1000 of a full HD screen) shows its first frame alone.

**SVG** is text, and opens as text; **Cmd+Shift+V** (Ctrl+Alt+V
elsewhere) shows its picture in a split beside it (as it does a Markdown
file's preview), drawn again each time the file is saved, and the same key
there goes back to the text. The picture is drawn by macOS itself
(AppKit's own SVG, nothing added to blit), or on Linux by librsvg (loaded
the first time an SVG is shown), on the pictures' thread, at the size it is shown, and again at the
new size when it is zoomed, so that it stays sharp (up to 4096 pixels a
side); the drawing it had stands in, stretched, meanwhile. Its own size is
the one its `width` and `height` (or `viewBox`) give, a pixel of it to a
point.

### Pictures as data: the inspector

A picture whose values matter more than its colours opens in the
**inspector** instead: OpenEXR (`.exr`: every lossless compression, lines
and tiles, half and float; OpenEXR is in `third_party`), Radiance HDR
(`.hdr`), PFM (`.pfm`), NumPy arrays (`.npy`: float, integer and bool,
either byte order, C or Fortran order, rows and columns with up to four
channels) and a 16-bit PNG (blit's own PNG reader, which keeps the 16 bits
and applies no gamma, so a depth map or a mask reads as its numbers). Two
channels show the first as grey: a PNG's second is how opaque it is, an
array's is looked at with `c`. It
is the same tab as a picture's, with the same keys to zoom and move it,
and these:

| | |
|---|---|
| The channels shown | `c`: all of them, then R, G, B and A each alone (one channel through viridis), then all again |
| Exposure | `e` / `E`: half a stop brighter / darker |
| The range | `r`: the data's own (one channel's alone), or that of the part on show |
| Colour map / sRGB's curve / NaN marks | `m` viridis or grey, `s` sRGB's curve or the values as they are, `n` NaN magenta and Inf yellow, or not |

The row at the bottom says its size and channels, the value of the pixel
under the mouse (with its place), the view (the channel, the exposure, the
range, the colour map) and what the file is. Values are kept as floats;
the colour ones are shown as they are, scaled by the exposure (HDR values
above 1 are white until it is brought down), through sRGB's curve unless
the file's values are already for display (a PNG's or a JPEG's).

One channel, in viridis or in grey, has a **colour bar** beside it, from the least
value (at its foot) to the most: the array's, or after `r` those of the part
on show. Compared side by side or by a swipe, A's is on the left and B's on
the right where their ranges differ. A tab too narrow for it has none.

The file is read on a thread of its own, here or on another machine. What
is on show is made into tiles of 512 texels a side, each a texture of its
own, on as many threads as there are cores (up to sixteen): zoomed out,
tiles of every second, fourth... pixel, so that a texel is drawn at least
a pixel wide; zoomed in, each pixel a square (its value, not a blend of
its neighbours'). A change of the view makes the tiles on show again in
place on the GPU (their textures kept, not made anew), and those not on
show when they come into view. A picture whose file changes is read again
when blit comes back to the front.

#### Arrays as pictures

"Show the array at the cursor as a picture" works
out the expression chosen (or the name under the cursor) and shows it in
the inspector, named by it and its shape: in a notebook (or a file of `#
%%` cells), in its kernel; with a Python program paused in the debugger,
in the program itself, in the frame chosen (by an evaluate of numpy's
`save`, so it needs numpy there). Rows and columns, or rows, columns and
up to four channels; channels first (3 × H × W, as torch has them) are
moved last; a torch tensor is taken from wherever it is (the GPU too).
On another machine the array is saved there and fetched; one from a
notebook's kernel there that is larger than 1024 pixels a side is kept
there, and only what is on show is fetched: first the whole of it at
every second, fourth... pixel (an overview no larger than 1024 a side),
then, zoomed in, the part on show at the step it is drawn at (and an
eighth of it more each way), drawn over the overview. The range keys use
the whole array's range; the value under the mouse is the finest one
fetched there.

![a NumPy array as a picture in the inspector, with a colour map and the value under the mouse](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/image.png)

#### Comparing two pictures

"Compare the picture with another…" (from a
picture's tab, or with a picture's file in front) shows it and the one
chosen in an inspector tab of their own, A and B; the diff of a picture
in git (a changed PNG in the Git tab, its staged changes, or "Git: Compare
the file with" a commit) shows its two versions the same way, the
index's (or HEAD's, or the commit's) against the file now (or the
index's), instead of text. ["Compare with another file…"](#comparing-files),
a [folder compare](#two-folders) and `blit --diff` open it for two pictures
too, side by side at first. Any picture can be compared: those the
inspector reads, and the others as the system reads them.

| | |
|---|---|
| A, then B | `f` or the space bar |
| Their difference | `d`: \|B − A\| over 0 to the largest difference; again, B − A signed, over that each way; again, A |
| A swipe | `w`: A left of the mouse, B right of it |
| Side by side | `b`: B beside A, moved and zoomed together; the value under the mouse is that of the side it is over |
| A threshold | `t`, then a number: the pixels that differ by more than it in any channel marked red over A dimmed, and how many; `t` again, A |

The row at the bottom says the error figures: the mean squared
difference (MSE), the PSNR (over A's range of values, or 1 for a PNG's or
a JPEG's), the largest difference, and how many pixels differ in any
channel; "the same" where none does. Two of different sizes are not
subtracted (each is shown, and the row says why).

## Shaders, run live

**Run the shader live** (`\dgG`) draws the shader in front in a tab beside
it: its picture, and a line for each thing it wants given to it. It runs on
this machine's GPU, with Metal on a Mac and Vulkan on Linux.

Save the file, or one it includes or imports, in blit or with anything
else, and it is compiled again. While the text has a mistake the last
version that worked stays on show, still running and still taking its
inputs. The mistakes are listed in the tab (Enter goes to one) and in the
Problems tab.

| Language | Files | Compiled by (the first that is on the PATH) |
|---|---|---|
| GLSL | `.frag`, `.comp`, `.glsl`, `.fsh` | glslang, glslc |
| HLSL | `.hlsl`, `.fx` | DXC, slangc, glslang |
| Slang | `.slang` | slangc |
| Metal | `.metal`, on a Mac only | the system |

On a Mac, what glslang, glslc and DXC make goes through SPIRV-Cross to
Metal; slangc writes Metal itself. A compiler that is missing is named, and
offered to be installed where a package manager has it.

It draws a fragment shader over the whole picture, what it takes from a
vertex shader running from 0, 0 at the top left to 1, 1; or a compute shader
once for each pixel of the picture it writes. A vertex shader alone is not
run. `e` goes on to the next shader in the file. GLSL can also be a Shadertoy
shader (`mainImage`, with those of `iTime`, `iResolution`, `iMouse`,
`iChannel0` and the rest it uses), or one written for OpenGL ES 2 or with no
`#version`.

### A shader's inputs

Each number, colour, on or off and picture the shader declares is a line of
the tab, changed while it runs. The time, the time between frames, the frame's number,
the picture's size, the mouse and the date are given by themselves, by their
names (`time`, `u_time`, `iTime`, `resolution`, `mouse`...), and are marked
`automatic`. What the text says of the others is where they start:

```glsl
float speed;  // [0, 10] = 2     from 0 to 10, starting at 2
float gain;   // 0..4            the same without a start
vec3  tint;   // = 1, 0.5, 0     a colour, by its name (or "colour" in the comment)
bool  flip;   // on or off
```

| | |
|---|---|
| Change the value on the cursor's line | drag its slider; `←` / `→`, ten times as far with Shift |
| Type a value, or choose a picture file | Enter (`0.5`; `1, 0.5, 0`; `#ff8000`) |
| Back to its start | `x` |
| Given by blit again | `a` |
| Pause, and go on | Space |
| From its start | `r`: the time is 0 again. It also runs one that was stopped |
| Fewer pixels, for a slow shader | `z`: all of them, half or a quarter each way |

Values changed are kept as the shader is compiled again, by their names.
Above the picture are the time, the frame, how many are drawn a second and
how long one takes. Nothing is drawn while the tab is not on show.

### A shader that hangs

The shader is drawn by a program of its own, not by blit's window. When a
frame takes longer than `blit.opt.shader.timeout_ms` (4 seconds; five times
that for a shader's first), or the driver fails on the shader, that program
is ended, the tab says so, and blit goes on. If an earlier version worked,
it is shown again. Otherwise nothing is drawn until the file is saved or `r`
is pressed. The GPU itself may still need a moment to give up on a loop that
never ends; what the driver does then is the driver's.

## Sound

A sound file opens as a signal: its waveform, and under it its
spectrogram over the same time. blit never plays it.

- **A WAV** says what it is: whole samples of 8 to 32 bits, 32- and 64-bit
  floats, A-law and µ-law, any rate, up to 1024 channels, RF64 and BW64
  files past 4 GB, and big-endian ones (RIFX). One whose samples are packed (ADPCM, MP3) is not
  unpacked: the tab names what they are packed as.
- **Raw samples** (`.pcm`, `.raw`, or named by what they are: `.s16le`,
  `.f32`, `.mulaw`) say nothing, so blit asks: the rate, the channels and
  the samples, in any order (`16000 1 s16le`, `44.1k stereo f32`;
  `skip=512` leaves out a header). `f` changes the answer, on a WAV too.
  The samples can be `u8`, `s8`, and `s16`, `u16`, `s24`, `s32`, `f32` or
  `f64` with `le` or `be` after them, `alaw` or `mulaw`.
- **Any other file** is read as raw samples with **Open a file as audio…**
  (`\fG`): a capture of an ADC or an I2S bus, a dump of a buffer.

The lines at the top say what the file is, its loudest sample, what is on
show, and what is at the cursor. Click a moment for each channel's sample
there and the loudest tone about it, its frequency worked out between the
spectrogram's steps. The mouse over the pictures says the time, the
frequency and the level under it.

| | |
|---|---|
| Zoom | `+` / `-` about the cursor; Cmd+wheel (Ctrl+wheel) or a pinch about the mouse; `0` shows all of it |
| Move | `←` / `→` or `h` / `l`; the wheel |
| The channels shown | `c` / `C`: all of them, or each alone |
| The spectrogram's window | `w` / `W`: longer / shorter (256 to 16384 samples). A longer one tells closer tones apart, a shorter one shows better when they start |
| Its frequencies | `o`: by octaves, or evenly spaced |
| The waveform's height | `v`: full scale, or the file's loudest sample |
| The file read again | `r` |

Levels are in dB of full scale: a sine as loud as the samples can hold is
0 dB. With all channels shown, the spectrogram is of their mean power. The
waveform's darker band is the lowest and highest sample of each column, the
brighter one its RMS level. Zoomed in far enough, each sample is a dot.

A file up to 64 MB is held in memory. A larger one here is read once for its
waveform, and after that only where it is looked at. One on another machine
is fetched first (up to 512 MB).

## PDFs

A PDF opens in a tab of its own too (here or on another machine): its
pages one under another, fitted to the width of the widest, on the
theme's background. The row at the bottom says which page is in the
middle of the view, of how many, and the zoom.

![a PDF with the matches of a search lit up](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/pdf.png)

| | |
|---|---|
| Scroll | the wheel or touchpad, `j` `k` and the arrows, Space and `b` (or Page Down and Page Up) a screen, `gg` / `G` (or Home / End) the start and the end |
| The next / previous page | `n` / `p` |
| Go to a page | `:` (or "Go to page…"), its number, Enter |
| Back / forward | Ctrl-O to where the view was before a jump (a page gone to, a link, an outline's entry, `g` / `G`), Ctrl-I forward again |
| Zoom in / out | `+` / `-` (or Cmd+= / Cmd+-), a pinch, Cmd+wheel (about the mouse) |
| Fit the width / the whole page / its own size | `0` (or Cmd+0) / `9` / `1` |
| Move it | drag it where there is no text; `h` `l` and Left / Right sideways when it is wider than the tab |
| Two pages side by side | `2` (`\N2`), and `2` again for one under another: each pair meets in the middle, fitted to the width, and `n` / `p` go two on or back |
| Pin a page | `P` (`\NP`) keeps the page on show in the tab's right half while the others go on beside it, and `P` lets it go; the wheel, a pinch, a drag and the mouse's choosing of text are the pinned page's when over it, and a link on it goes there in the others |
| Save a passage to a note | choose it, then `s` (`\Nh`), or `S` (`\NH`) to say which note: [Passages in notes](#passages-in-notes) |
| Choose text | drag over it; two clicks a word, three a line; Cmd+A all of it; Esc lets go |
| Copy it | Cmd+C |
| Find | Cmd+F, then Enter / Shift+Enter (or Cmd+G / Cmd+Shift+G) the next / the one before; Esc done; while finding, Alt+C its case as typed, Alt+W whole words only, Alt+R a pattern (Vim's, as `/` takes it), each marked after Find while it is on |
| Marks | `m` and a letter marks where the view is; `'` (or `` ` ``) and the letter goes back there (a jump, as Ctrl-O knows), while blit runs |
| Dark pages | `i`: the pages drawn with their colours turned, white the theme's background and black its text, a colour's hue kept (pictures too: `i` again turns them back) |
| Choose text by keys | `v` from the first line on show; `h` `l` a character, `j` `k` a line (to the next page's too), `w` `b` a word, `0` `$` the line's start and end; `v` again chooses from there on; `y` copies it, `gy` copies it as a table (its columns by where they start across the page, a tab between them, a row a line: a register map or a pin table for the table view or a C array); Esc lets go |
| Follow a link | click it |
| The outline | `o` shows it in a box at the side, or hides it; `j` / `k` (or the arrows) along it from the entry the view is in, Enter (or a click) to go there, Esc puts it away |

A thread of its own reads the document and draws the pages as they come
into view, at the size they are shown (macOS's own PDF drawing; on Linux
poppler's `pdftoppm`, run for each, a file of blit's own holding the
document for it while it is open): a page
not drawn yet is white, and one drawn at another zoom stands in, stretched,
until it is drawn again. A page is drawn whole up to 4096 pixels on a side;
zoomed in further, the part of it on show is drawn again, sharp, over it.
Pages more than three away from the view are let go. A PDF whose file
changes is read again (keeping the page) when blit comes back to the front.

The same thread reads each page's text as it comes into view (PDFKit's,
or on Linux `pdftotext`'s word boxes, each character a word's share of
its box as wide as Helvetica has it, and its links from `pdftohtml`, which on Linux go to the top of
their page, as its outline's entries do; a locked document's password is
given to them on their command line):
where each character and line is, and the links on it. What is chosen is
washed in the theme's selection colour, a box a line; Cmd+C copies it
(the thread puts it together, from pages on show or not). **Cmd+F** opens a
field in the row at the bottom: what is typed is found in all the pages
(capitals and small letters alike), on the thread a few milliseconds at a time between
the pages it draws; the row says which of how many is the current one, the
matches on the pages on show are washed in the theme's warning colour and
the current one in its accent, and the view moves to it. A **link** within
the document goes to its place; one to the web opens in the browser (the
system's own opener), and one to anything else but mail asks first,
showing the whole address. The **outline**, when the document has one, is a
list in a box at the left, each entry indented by how deep it is, the one
the view is in lit; the wheel scrolls it.

A PDF **locked with a password** asks for it in its tab (a dot a letter):
Enter tries it on the reading thread, and the tab says so if it does not
open it. The password is not written anywhere, said in any message, kept
in the session, or kept in memory once tried (its bytes are wiped).

### Passages in notes

`s` with text chosen in a PDF (**Save the PDF passage to its note**, `\Nh`)
puts it at the end of a [note](notes.md) as a quote, its lines joined, with
a link back to where it is:

```markdown
> Address offset: 0x30
>
> [RM0090_rev19, page 47](/home/me/Datasheets/RM0090_rev19.pdf#page=47&text=Address%20offset%3A%200x30&at=48-66)
```

A PDF's passages go in the note changed last that has one of them, or, for
the first, in a new note named after the file (`RM0090_rev19.md`). `S`
(**Save the PDF passage to a note…**, `\NH`) asks which note, by name, or a
new name; the next ones go there too. With the Notes window open, it writes
the note, so changes there that are not saved are kept.

The passages the notes have of a PDF are washed in the theme's green on its
pages, wherever it is open (its links tell it by the file's name, so not once
it has been renamed). The note is all there is of them: take the quote
out of it and the page is clean again. The PDF itself is never written to.

Following the link (in the note, its preview, or `gx` on it in a comment)
opens the PDF at that page with the passage chosen. The passage is found by
its first and last words, on its page first and then on the pages around it,
so the link also works in a revision with pages added, and on another system.
If the file is not where the link says, the document library is looked
through for it: by the file's name, in any of its folders (of several, the
one with the passage), then, if it has been renamed, by the passage's words.
A project's own library folders are looked in from that project's window; to
follow links from the Notes window too, name them in your own settings.
Other PDF readers go to the page (`#page=47`).

### The document library

Datasheets, reference manuals and errata kept as PDFs can be searched
from blit, and opened where a name is. `blit.opt.docs.pdfs` in Settings names the
folders (or files) they are in:

```lua
blit.opt.docs.pdfs = { "~/Documents/Datasheets", "docs/vendor" }
```

Each setting of it adds its folders (a project's `.blit/init.lua` to the
user's own); a relative one is the working folder's. The PDFs in them
(and in the folders inside, eight deep) are read in the background, page
by page (PDFKit's text, or `pdftotext`'s, some pages a run), into a full-text index in blit's
cache, which is kept from one run to the next: a file is read again only
when its size or time changes, and one no longer there is taken out. A
locked one, or one that cannot be read, is left until it changes (the
search's footer, which says what the library holds or is reading, names
the last). Folders on another machine are not read.

- **Search the document library…** lists the pages that have every word
  typed (the last one as the start of a word, as it is being typed), the
  best first, each with its document, its page and its words in their
  place; with nothing typed, the documents. One chosen opens at its page,
  with its longest word found there.
  ([Search the documentation…](code.md#documentation-searched-all-at-once)
  looks in them along with everything else.)
- **`K` on a register's name** (capitals, digits and `_`, as datasheets
  write them: `RCC_AHB1ENR`, `MODER`, `CR1`) opens the page that is its
  section: of the pages that have it, those where it is in brackets or
  after a `_` (the heading "… register (RCC_AHB1ENR)") first, then where it
  is most. On `AHB1ENR` in `RCC->AHB1ENR` (or `RCC.AHB1ENR`), `RCC_AHB1ENR`
  is tried first. The page opens in a split to the right (where the Docs
  tab is, if there is one), the name found on it. A name the library does
  not have goes on to the language server's hover as before.
- **`DOCID#page=N` links** (or `DOCID#N`), in a comment or a Markdown
  file, open that page of the document whose file's name is `DOCID`, or
  starts with it and then `_`, `-`, `.` or a space (`RM0090#page=123` opens
  page 123 of `RM0090_rev19.pdf`), in any case: `gx` on one, or a click on
  one in the Markdown preview.

**Find the pack for this chip…** brings a chip's books and SVD file from
its CMSIS-Pack (the packs Arm's index lists, which chip makers publish
their datasheets, reference manuals and register descriptions in). The
chip is the board's of the run configuration the Run button runs (or the
folder's first; see Debugging), else it is asked for. The index is
fetched (and kept a day, for each address its own), and its packs are listed with the start of the
chip's name typed (`STM32F4` for `STM32F407VGT6`). The one chosen: its
description is fetched and the chip found in it (its device, or the
variant whose name it fits, an `x` there standing for any character);
then the pack, of which only that chip's books and SVD file are kept
(the pack itself is not), and its books that are web addresses. They go
into blit's cache, whose packs folder the document library reads with
its own folders, and the SVD file becomes that configuration's
`board.svd` in `.blit/run.json`. Nothing is fetched but on this command.
`blit.opt.docs.packs` in Settings is another index's address (a mirror's):

```lua
blit.opt.docs.packs = "https://mirror.example/pack/index.pidx"
```

### LaTeX and Typst

`.tex`, `.sty`, `.cls`, `.ltx`, `.dtx` and `.bib` files are LaTeX's (and
BibTeX's), with `texlab` as their language server; `.typ` files are
Typst's, with `tinymist`. Neither has colours of its own yet (no
tree-sitter grammar is built in for them); tinymist's semantic colours
show where `blit.opt.lsp.semantic_colors` is on.

**Build the document (LaTeX or Typst)** (`\ r d`) saves the file and
builds the document it is part of in a terminal tab, its problems in the
Problems (LaTeX's `file:line: message`, Typst's errors and warnings), and
shows the PDF in a split beside the source (in the other split, if there
is one), read again each time it changes. The document is the file's
`% !TEX root = main.tex` (in its first lines, relative to its folder),
else the file itself where it has a `\documentclass`, else the folder's
`main.tex` (or first `.tex` that has one); `% !TEX program = xelatex` (or
`lualatex`) picks the engine. LaTeX is built with `latexmk -pdf -synctex=1
-interaction=nonstopmode -file-line-error` where latexmk is on the PATH,
else the engine once; Typst with `typst compile`. Once a document has been
built, saving any of its files builds it again, for as long as its PDF is
open (closing the PDF stops that).

With SyncTeX (LaTeX's: TeX Live's `synctex` program, and the
`.synctex.gz` the build writes), **Show the place in the PDF (SyncTeX)**
(`\ r P`) shows the cursor's line in the PDF, a third of the way down
its split, and **Cmd+click** (Ctrl+click on Linux) on the PDF goes to
the line of the source it came from. A Typst PDF has no SyncTeX: Typst
files are built and shown, not jumped between.

A document on another machine (`ssh://`) is built there, with that machine's
LaTeX or Typst, once what you typed is written there; its PDF is shown from
there, and `synctex` is asked there too.

## Tables

A CSV or TSV file opens as a table in a tab of its own (here or on another
machine): the columns' names along the top with a mark for what each
holds (`#` whole numbers, `.` numbers, `T` text), each row's number in the
file down the left, numbers to the right in the theme's colour for them,
and empty cells left blank. A quote that does not start its field is one
of its characters (`3.5" disk`). The separator is found from the first line (a
comma, a tab, a semicolon or a bar outside quotes; a `.tsv` is tab
separated), and quoted fields may hold separators, quotes written twice
and line breaks. The row at the bottom says where the cursor is, of how
many rows, how they are sorted and filtered, and what is being worked on.

![a CSV as a table: each column's kind, sorted, filtered, with a number column's spread](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/table.png)

| | |
|---|---|
| Move | `h` `j` `k` `l` and the arrows (`w` / `b` a column too), a count before them; `0` / `$` the first and last column; `gg` / `G` the first and last row, `NG` row N; Ctrl+D / Ctrl+U half a screen, Ctrl+F / Ctrl+B and Page Down / Up a screen; the wheel (Shift, or sideways, the columns) |
| Find | `/` in every column, `g/` in the cursor's (smart case: a capital makes it exact), then `n` / `N` |
| Sort | `s` on a column: up, then down, then the file's order again; or click its name. `S`, or Shift with the click, sorts by one more column after those: rows the first leaves equal go by the second, and so on. `S` on one of them turns it round, then takes it out; `s` goes back to one column. Each name shows its arrow and, with several, its place (`↑1`, `↓2`) |
| Filter | `f` on a column, then what to keep: `> 3`, `<= 1e-3`, `== Rome` (or `== "two words"`), `!= x`, `~ regex`, `null`, `!null`; filters add up; `f` with nothing typed removes the column's own. `gf` filters by the whole row, in the [filter language](#filters): `score > 3 and not city = Rome`, `ada or bob`; again, it is there to be changed. `F` clears them all. Whole numbers are compared to their last digit (64-bit IDs), and NaN counts as empty |
| Group | `gb`, or "Group the table's rows by this column" (command menu `n` `F`): a new table with a row for each value of the cursor's column, how many rows have it, and the sum of each column of numbers on show, the most rows first. A Ctrl+V block groups by its columns together. The rows a filter hides are left out, and whole numbers are added to their last digit. More than 250,000 values are refused |
| A column's figures | `i`: its rows, empty ones, distinct values, and of numbers the least, most, mean and spread with a histogram (infinite ones counted apart, and in none of these), counted again as the rows are filtered; `i` again or Esc hides them |
| Widths, hiding | `<` / `>` narrower and wider; `-` hides the column, `=` shows them all. A column that is cut is given what room there is to spare, and the bottom row shows the cursor's cell whole |
| Copy | `y` the cell, `Y` the row (tab separated), Ctrl+V then a move and `y` a block; `gy` the block (or the row) as a Markdown table |
| Save | `W`, or "Save the rows shown as CSV…" (command menu `n` `f`): the rows that pass the filters, in the order they are sorted in, without the columns hidden, under their names, to a `.csv` or a `.tsv` you name (offered beside the file). It works in every table: a database's, a query's answer, an array's, another machine's, whose rows are waited for |
| Open | Enter (or two clicks) on a cell naming `path:line` goes there; on one longer than its column, its text opens in a tab of its own; `gd` in a report's table goes to what the cell names in the design (see FPGA reports) |
| Plot | `p` on a column, or on a Ctrl+V block, plots it under the rows; `p` again or Esc closes it |

**A table opens as you left it**: what it is sorted by, its filters and the
columns hidden are kept for the file (each table of a database, sheet of a
workbook or array of a file has its own), on this machine, and there when it
is opened again. They go by the columns' names: in a file whose columns are
others since, what still fits comes back, and the bottom row says what was
left out.

The command "Show the CSV or TSV file as a table, or as text" opens the
same file the other way, beside it.

The file is read on a thread of its own: where each row starts is found
once (about a second for 1 GB), and a row's cells are read when it comes
into view. Sorting, filtering, finding and counting run on another thread,
a newer one stopping the one before, with what is under way on the bottom
row; the rows sorted or filtered keep the cursor on the row it was on.
Another machine's file up to 64 MB is fetched whole, in parts, as its
text would be. A larger one is read there, by blit's agent: it indexes
the file, and sorts, filters, finds and counts there, and only the rows
on show come here, a few hundred at a time as they come into view (a row
on its way is drawn empty for that moment). A plot, and what is copied,
waits for the rows it needs and is made of all of them; the bottom row
says if some cannot be read. For its text, the whole file is fetched. An
agent from an older blit's build can't read tables, so there a file up
to 1 GB is fetched whole when it is opened.

### Plots

`p` plots the cursor's column under the rows, the table taking the top
half of the tab. A column of numbers is drawn as a line against the rows'
places. A text column is drawn as bars counting its 30 commonest values.
On a Ctrl+V block, the block's first column runs along the bottom and
each column of numbers after it is a series, with a legend. Numbers along
the bottom are joined by a line while they rise, and are drawn as points
when they don't. A text column along the bottom names each bar, for up to
400 rows. The plot follows the rows as they are sorted and filtered, and
a ring marks the cursor's row on it. Point at a point to read its row and
numbers on the bottom row; click it to put the cursor on its row. The plot
is drawn on a thread of its own, in the Markdown preview's colours and
the editor's font. A long line is thinned to the points that change its
shape at the plot's width.

### TensorBoard's logs

"Open TensorBoard's logs…" asks for a folder (the project's `runs/`,
`logs/`, `lightning_logs/` or `tb_logs/` offered, where it has one) and
reads the TensorBoard events files under it (`events.out.tfevents.*`)
without TensorFlow: the scalars PyTorch's `SummaryWriter` and TF1 log,
and TF2's `tf.summary.scalar` tensors. Each folder they are in is a run.
They open in the table view, a row for each step and a column for each
run's tag (`run/tag`; the tag alone for one run), empty where a run
logged nothing at that step: `p` plots a column, and a Ctrl+V block from
`step` across the columns plots them together with a legend (see Plots,
above). A run still writing is read as far as it has got; open the logs
again for its newer steps (the same tab is read again). Opening an events
file itself (from the side panel, the finder or the command line) reads
its folder's. Images, histograms and graphs are left out.

### Benchmark results

A development build's (Debug) only, as the editor's own benchmark modes are.

**Keep the benchmark results…** keeps a run's results (the file in front,
else one asked for) in `bench/` of [the folder blit keeps for the project](install.md#where-blit-keeps-things), named by when,
the commit and whether the tree was dirty, with the machine's power state
then beside it: on a Mac whether it ran on battery and in Low Power Mode
(`pmset`), on Linux the CPU's governor, the platform profile and whether
it was on AC. blit reads Google Benchmark's JSON (`--benchmark_out`, each
repetition a run of its own), hyperfine's `--export-json`,
pytest-benchmark's `--benchmark-json` and blit's own bench tool's JSONL
(`bench/run.sh`: each case's timings' means, one without a name of its own
by its file and benchmark, its rates and counts left out; its "before" and
"after" sides are two runs). A benchmark that failed or was skipped
(Google Benchmark's `error_occurred`, `skipped`) has no time: blit names
those that failed, and compares nothing with them.

A task's run (the Build tab's, or `.blit/tasks.json`'s) that ends well
and wrote benchmark results has them kept the same way by itself, with
the power state as it ends: the file its command names for them
(`--benchmark_out`, `--export-json`, `--benchmark-json`) where this run
wrote it, else its output, where that is a run's JSON (Google Benchmark's
`--benchmark_format=json`) or blit's bench tool's lines. blit says what
it kept. A run on another machine keeps nothing by itself.

**Compare benchmark results…** asks for the base and the new run (the
kept ones, the newest first, or a file; a file of blit's bench tool with
two sides is compared with itself, before against after) and shows each
benchmark in the table view: its base and new means, the unit, the change
in percent, and a verdict, faster or slower only beyond the noise, else
the same. The change and the verdict are drawn in the theme's colours:
faster in its colour for added lines, slower in its colour for errors,
the same muted. [One rule](build-and-test.md#when-a-number-has-changed) tells
them apart, here and in "What changed since the last commit": with at least five runs a side, a Mann-Whitney U test (p
under 0.05, as Google Benchmark's `compare.py`), and at least 2% and twice
what the runs usually vary by; else a band of twice
their means' error (at least 1%), or 2% where no spread is known. The last
column says which. The tab's name says how many got faster and slower,
and when the two runs were made in different power states, which.

### Databases

A SQLite database (`.db`, `.db3`, `.sqlite`, `.sqlite3`) opens in the same
kind of tab, as a list of its tables and views: each one's name, kind,
rows (a table's, counted) and columns. Enter on one opens it as a table,
with all that tables have above; Backspace goes back to the list, the
cursor where it was. `:` asks the database in SQL, one statement that
reads, and shows its answer as a table (an error is said on the bottom
row). A column's mark comes from the values in it: SQLite's whole
numbers, other numbers or text; an empty cell is a null, and a blob shows
its first bytes as hex. The database is opened read only, and nothing is
written to it. Up to 5,000,000 rows of a table or an answer are held,
the bottom row saying so when there were more. Another machine's database
is asked there, by blit's agent: only the answers cross, however large
the file is. (An agent from before this, from an older blit's build, can't
do that: the file is fetched whole then, up to 512 MB, and asked here.)

`Q` in a database's tab (or "Query this database in a buffer") opens its
query buffer, a `.sql` file kept in blit's cache for that database.

### SQL files

A `.sql` file whose first line names a database is run on it, checked
against it and completed from it:

```sql
-- blit: query people.db
-- blit: query postgresql://ada@db.example:5432/shop
```

| Database | Its address | What it needs |
|---|---|---|
| SQLite | the file's path, from the `.sql` file's folder (`~/` and `ssh://host/path` too) | nothing; another machine's is only read |
| PostgreSQL | `postgresql://user@host:port/database`, or `host=... dbname=...` as psql takes it | `psql`, which blit offers to install |

"Query a database…" (`\fQd`) writes that line for you, or opens a query
buffer when no `.sql` file is in front. A password in the address you give
there is kept until blit quits and written nowhere; `~/.pgpass` keeps one
for good, and is read by psql itself.

| | |
|---|---|
| Run the statement at the cursor | Cmd+Enter, Ctrl+Enter off a Mac (`\fQs`) |
| Run the SQL file, every statement in order | `\fQf` |
| Stop what is running | `\fQx` |

Statements end at a `;` outside quotes and comments; on a blank line
between two, the one before it runs, and so does the one a `;` ends when
the cursor is after it on its line. A SQLite statement's rows open in the
database's own tab, in a split under the file, and PostgreSQL's in a table
tab there, with all that tables have above; the keyboard stays in the
file. A file's run lists its statements with what each gave (rows, rows
changed, or why it failed), and Enter on one opens its rows. It stops at the
first that fails; what was written before that stays, unless the file has
its own `BEGIN` and `COMMIT`.

A statement runs read only unless you say otherwise. One that writes is
asked about first: which database, what will run, and whether it changes
every row for want of a `WHERE`. A `SELECT` that calls a function that
writes is refused by the database, and asked about then. Open tabs of the
database are read again after a write.

As you type, the database checks the file's statements without running
them. A wrong column, a table that isn't there or a mistake in the syntax is
underlined, with the database's own words after the line. Tables the file
itself makes further up count as there. `blit.opt.sql.check = false` turns
this off. A database on another machine is asked by itself only for files in a
[folder you trust](plugins.md#trusting-a-folder), or once you have run something on it.

Completion offers tables after `FROM` and `JOIN`, the columns of the tables
a statement names (after an alias's dot, only that one's), functions and
SQL's words, each table and column with its type. Return ends the line unless
you went to one in the list; Tab takes it.

The same line starts a SQL cell of [a note or a notebook](notes.md#sql-on-a-database)
that runs on a database.

A new kind of database is one file beside `src/editor/sqldb_sqlite.cpp`
and `sqldb_postgres.cpp`.

### Arrays and data files

NumPy's `.npy` opens as a table: one dimension a column named `value`,
two its rows and columns, more a slice at a time (the last two axes),
`]` and `[` stepping through the slices (a count before them: that many),
the bottom row naming the slice. Its numbers, booleans, complex numbers
and fixed-length text are read; an array of Python objects (or dates, or
named fields) is said not to be. A picture-shaped array (two dimensions,
or three with 1 to 4 channels last) opens in the inspector instead, as a
picture of data (see Pictures); in a table, `P` shows the array, or the
slice, there. An `.npz` opens as a list of its arrays (name, type, shape):
Enter reads one, Backspace goes back.

Parquet, Feather and Arrow files are read through DuckDB's command line
where `duckdb` is installed, else Python's pyarrow, polars or pandas;
spreadsheets (`.xlsx`, `.xlsm`) through Python's openpyxl (DuckDB's
excel extension where it is already installed; blit installs nothing), a
workbook's sheets listed first. Each runs where the file is, here or on
its machine through blit's agent, and hands over the first 1,000,000 rows
(the bottom row says how many there were). The Python is the project's
(see The project's Python), else `python3`, with what `pip install --user`
put in place too. A module that is not there is
said, with what to install, and not installed. An Arrow file on this
machine whose parts are not compressed (as `df.to_feather(path,
compression="uncompressed")` or Polars's `write_ipc` writes it) needs none
of them: blit reads it in place, however large, and all of its rows are
there.

### Files of arrays: NetCDF, HDF5, Zarr

NetCDF (`.nc`, `.nc4`), HDF5 (`.h5`, `.hdf5`, `.he5`) and Zarr (a `.zarr`
folder, or one zipped as `.zarr.zip`) open as a tree of what is in them:
the groups, each array with its shape, dimensions, type, chunks, packing
and attributes, and the dimensions no array has the name of. Only what is
shown is read, a part at a time as you scroll, so a file far larger than
memory opens as fast as a small one; a cell that is still being read is
empty until it comes.

| Key | In the tree | In an array |
|---|---|---|
| Enter | Opens an array; folds or unfolds a group | |
| Backspace | | Back to the tree |
| `]`, `[` | | The next slice, the one before (a count before them: that many) |
| `c` | The array's page: its chunks and compression, and advice | The same |
| `r` | | Its numbers as they are stored, and back |
| `P` | | The slice as a picture, in the inspector |
| `p` | | Plots the column, as in any table |

An array of one dimension is a column; of two, rows and columns; of more,
a slice of its last two axes at a time, the bottom row saying which
(`/temp [time 3, :, :] (degC)`); of records, their fields side by side.
One with more than 20,000 columns is cut into widths of that many, stepped
through as slices are. All that tables do works in each: a sort, a search,
a filter or a copy reads the cells it needs on a thread of its own (sorts
and filters up to 100,000,000 rows, plots up to 2,000,000, copies up to
5,000,000 cells). A picture is of up to 4,096 cells a side, around the
cursor, and the bottom row says which part.

Where an array has a `scale_factor`, an `add_offset` or a missing value
(`_FillValue`, `missing_value`: the CF conventions), its numbers are shown
worked out and the missing ones empty; `r` shows what is stored.

`c` (or "Show the array's chunks and compression") opens a page about the
array: its size in the file and unpacked, the chunks' shape, how many are
written, the smallest and the largest, and what they are packed with. A
table gives what each way of reading it costs (along each axis, one slice,
all of it): how many chunks are read, and how much is unpacked for what
was wanted, with the chunks that would suit that way better. Under it is
advice: which way of reading its chunks suit and which they make slow, a
chunk larger than the library's cache (and the setting that mends it),
chunks too small or too many, packing that saves nothing or has no shuffle
before it; and the command that writes the array again in other chunks
(`nccopy`, `h5repack` or a few lines of Python), to copy.

NetCDF's three classic versions and Zarr's versions 2 and 3 are read by
blit itself, here and through its agent on another machine. Zarr's chunks
may be packed with gzip, zlib, zstd, LZ4 or Blosc (any of its packers but
Snappy), shuffled, delta-coded, transposed, checked, or kept many to a
shard; one packed with something else is listed, and opening it names what
is missing. HDF5 files, and NetCDF-4's, which are HDF5 inside, are read by
a short script of the project's Python where the file is, and need h5py
there. A MAT-file of MATLAB 7.3 keeps [its own view](#mat-files).

A Zarr store is a folder. One named `.zarr`, or with `zarr.json`,
`.zgroup` or `.zarray` in it, opens as arrays from the command line
(`blit data.zarr`) or dropped on the window; in the file tree, its menu
has "Open its arrays", and "Open a folder of arrays (Zarr)…" (`\nz`) asks
for one. A `.nc` file that is text (a machine tool's G-code has the same
ending) opens as text.

### MAT-files

A MATLAB MAT-file (`.mat`, of MATLAB 5 to 7: what `save` writes unless
told `-v7.3` or `-v4`, compressed or not) opens in a table tab as a list
of its variables: each one's name, class, size and a glance at its value
(a number, a short vector, a row of characters, a struct's fields). Enter
on one opens it: a matrix (numbers, logicals, characters, complex
numbers) as a table of its rows and columns, a row vector as a column, an
N-D array's pages side by side (`(:,:,2) 1` the second page's first
column), a struct's fields and a cell array's cells (`{2,1}`) as a list
like the variables', a struct array's elements (`(3)`) as one of those
each, a sparse matrix as its rows, columns and values. Backspace goes back
up, the cursor where it was, and the bottom row says where the table is
(`s.data{2}`). All that tables have works in each. MATLAB 4's files
(`save -v4`: matrices, text and sparse matrices) are read the same way. A
v7.3 file is an HDF5 file, read through Python's h5py as MATLAB has it: its variables listed with their
MATLAB class and size (`2x3`, not HDF5's reversed shape; MATLAB's own
`#refs#` and `#subsystem#` left out), each matrix the right way round, its
pages one at a time (`]` and `[`), text as rows of text, a logical as
`true` and `false`, a row vector as a column, a cell array's items read
through their references (text as text, a number as itself, anything
larger as `<3x3 double>`), and a struct as a group. MATLAB's newer objects
(`string`, `datetime`, `duration`, `categorical`, `table`), which MATLAB
keeps in a part of the file of its own (each variable a reference into
it), are read from there in both kinds of file and shown as MATLAB shows
them: a string in quotes (`<missing>` for a missing one), a datetime in
its own format and time zone (with none, `dd-MMM-uuuu HH:mm:ss`, or the
date alone when every one is at midnight; `NaT` for none), a duration's
digits (`01:30:15`), a categorical's category (`<undefined>` for none),
and a table as a table: its row names, then its variables as columns,
each value as MATLAB writes it in one (`{'p'}` a cell's). A scalar's value
is on its row; Enter on an array or a table opens it; inside a struct or a
cell they read the same. An object of another class opens as its
properties. Another machine's file is fetched whole first, up to 64 MB.
Objects that refer to each other (a list linked both ways) open one
inside the other; one inside itself is said by its first place (`the same
node object as head`).

## Filters

One language chooses the rows of a [table](#tables), a [log](#log-files), a
[capture](#filtering-packets), an [MPI program's
output](debug-and-profile.md#mpi-programs-rank-by-rank), a [terminal command's
output](editing.md#commands-as-blocks) and the events of a [recorded
run](recorded-runs.md). Only the fields' names are each view's own.

| Filter | Rows it keeps |
|---|---|
| `timeout`, `"timed out"` | the text is somewhere in the row, in any case |
| `status>=500` | the field compared (`=` or `==`, `!=`, `<`, `<=`, `>`, `>=`): as numbers where both are (`0x1F` is one), else as text in any case |
| `path~^/api`, `path!~^/api` | the field matches a regular expression, or does not |
| `path contains api` | the text is in the field, in any case |
| `level>=warning` | that serious or more, whatever words the logger has for it |
| `user = null`, `user != null` | the field is missing, empty, null or NaN; or has a value (`"null"` in quotes is the word) |
| `a b`, `a and b`, `a && b` | both |
| `a or b`, `a \|\| b` | either; `and` goes before `or` |
| `not a`, `!a` | those that `a` leaves out |
| `(a or b) c` | brackets go first |

`!=` and `!~` keep exactly the rows that `=` and `~` do not, those without
the field too. A value or a name with spaces goes in quotes.

A pattern is an ordinary regular expression, `(a|b)+`, not Vim's; `\<` and
`\>` are a word's ends. With no capital in it, it matches in either case.

What is no filter is said under the line it was typed in, which stays open
to be put right; the rows are as they were until then.

## Packet captures

A `.pcap` or `.pcapng` file, as Wireshark, tshark, tcpdump and dumpcap
write them, opens as a table of its packets: each one's number, time, two
ends, protocol and length, and what it says. Under the table are the
chosen packet's headers as a tree of fields, and its bytes. The chosen
field's bytes are lit, and a byte chosen finds its field. A `.cap` file
opens so too when it holds a capture, and **Open a packet capture…**
(`\ x k o`) opens one of any name.

| | |
|---|---|
| Move | `j` `k` and the arrows, with a count; `gg` / `G`, `12G` packet 12; Ctrl+D / Ctrl+U half a screen, Ctrl+F / Ctrl+B and Page Down / Up a screen; the wheel |
| Packets, fields, bytes | Tab and Shift+Tab, or a click; Esc goes back to the packets |
| Fields | `l` / `h` or Enter open and shut a header; what is open stays open from packet to packet |
| Filter | `f` or `/`; among the fields, the chosen one is offered as the filter; `F` shows every packet again |
| Follow a conversation | `s` as text, `S` as bytes, or two clicks on a packet |
| Times | `t`: since the first packet, since the one shown before, the clock's |
| Copy | `y`: the packet's row, the field, or the field's bytes in hex |
| Read again | `r`, for a capture that has grown |

The commands' keys begin with `\ x k`.

Ethernet (with VLANs and 802.3's LLC and SNAP), Linux's "any" interface,
BSD's loopback, bare IP and SocketCAN are read, and in them ARP, IPv4 and
IPv6 with their options, extension headers and fragments, ICMP and ICMPv6,
TCP with its options, and UDP. Checksums are worked out for the chosen
packet, and a wrong one is said. What the capture cut off is said too. Any
other protocol is shown as its data.

### Filtering packets

`f` takes blit's [filter language](#filters), with the names Wireshark's
filters have for a packet's fields. The name of the chosen field is the one
`f` offers. What is a packet's own:

| Filter | Packets it shows |
|---|---|
| `tcp`, `arp`, `ipv6` | those with that header (any field's name alone: those that have it) |
| `tcp.port == 443`, `port == 53` | either end's port; `tcp.srcport`, `udp.dstport` for one end's |
| `ip.addr == 10.0.0.0/8`, `192.0.2.10` | either end's address, or in that network |
| `tcp.flags.syn && !tcp.flags.ack` | a flag set, another not |
| `data contains "HTTP"`, `data contains 0d:0a`, `login` | text or bytes in the data; text alone, anywhere in the packet |
| `stream == 12` | the conversation packet 12 is of |
| `frame.number >= 100`, `frame.time_relative > 1.5` | by number, by seconds since the first |
| `checksum.wrong` | a checksum that is not right |

`tcp.port != 80` shows every packet that `tcp.port == 80` does not: where
neither port is 80, and those with no TCP port at all. To have only TCP's,
`tcp and tcp.port != 80`.

### Following a conversation

`s` on a TCP or UDP packet opens what its two ends said to each other in a
tab of its own, the one that began it in the text's colour and the other in
the accent's. TCP's bytes are put in order by their sequence numbers: a
packet that came late is in its place, one sent again is there once, and
bytes that are not in the capture are said to be missing. The same ports used
again later are another conversation. `x` shows it as bytes or as text, and
Enter goes to the packet the line came in. The first 16 MB are shown.

### The project's own packets

A packet the project describes in `.blit/packets.json` ([Packets and bus
timing](embedded.md#packets-timing-and-pinouts)) is shown by its name and its
fields' values. It is known by its start bytes, a field that is always the
same, or its CRC. With `"port": 5005` it is looked for only on that UDP or
TCP port, and then it needs none of those, nor a `link`:

```json
{"packets": {
  "reading": {"port": 5005, "fields": [
    {"name": "kind", "type": "u8", "values": {"TEMP": 0, "VOLTS": 1}},
    {"name": "value", "type": "i16le", "scale": 0.1}]}
}}
```

A CAN frame in a capture is read by the packet with its `id`, else by the
`.dbc` or `.kcd` files in the open folder.

### Large captures, and times

The packets are found on a thread of their own and shown while they are.
Only those on show are read further, so a capture of a gigabyte moves as a
small one does, and the file is never held in memory. A filter runs on
another thread and shows what passes as it is found. Another machine's
capture is fetched whole first, up to 256 MB.

The chosen packet is on the [time cursor shared across
tabs](embedded.md#one-time-cursor-across-tabs): choosing one moves waves,
traces and monitors to its moment, and the capture goes to the last packet
that came by theirs.

## Network requests

A `.http` or `.rest` file holds requests as text: HTTP, WebSocket, TCP and
UDP. The one the cursor is in is sent, and what comes back opens in a tab
beside the file, with the short of it after the request's line.

```http
@host = localhost:8080

### Add an item
POST http://{{host}}/items
Content-Type: application/json
Authorization: Bearer {{secret:api}}

{"name": "one"}

### Talk to it
WEBSOCKET ws://{{host}}/socket

hello
=== wait
sent once something has come

### A raw line
TCP localhost:6379

PING\r\n

### A datagram
UDP localhost:9000 hex

01 02 ff
```

| | |
|---|---|
| Open the request scratchpad, a file kept in blit's data folder (`requests.http`) | `\Rqo` |
| Send the request at the cursor | Cmd+Enter, Ctrl+Enter off a Mac (`\Rqs`) |
| Stop it, or close its connection | `\Rqx` |
| Keep a secret the file names in the keychain | `\Rqk` |
| Forget one | `\Rqf` |

Any `.http` file of a project works the same, and those written for
JetBrains' HTTP Client or VS Code's REST Client mostly do: what blit does not
read is marked on its line. Requests go from this machine, also those of a file
on another one. Each is in the [network log](remote.md#the-network).

### What a file says

- `###` starts a request, and may name it.
- `@name = value` gives a name for the whole file, put in wherever
  `{{name}}` stands. A value may have other names in it.
- `#` and `//` start a comment above a request or among its headers.
  `# @timeout 5` is how long to wait, in seconds (`300 ms` and `2 m` too; an
  HTTP request waits 30 s unless told), and `# @no-redirect` shows a redirect rather
  than following it.
- The request's line is a method and an address (`GET` when there is only an
  address), then headers, an empty line and the body, sent as it is written.
- `Authorization: Basic USER PASSWORD` is sent as Base64, as servers want it.

An HTTP answer shows its status, size and time, its headers and its body: JSON
spread over lines with its numbers as they were sent, anything that is not text
in hex. HTTP goes through `curl`.

### Conversations

`WEBSOCKET ws://...` (or `wss://`), `TCP host:port` and `UDP host:port` keep the
connection open, and the tab lists what went (`→`) and what came (`←`), with the
seconds since the start. It ends when the server closes it, when you stop
it or close the tab, or once nothing has come for as long as `@timeout` says (UDP: 5 s
unless told). While it is open, Cmd+Enter in one of its messages sends that message
again on it; on the request's line it starts over.

- A line of `===` goes between messages. `=== wait` holds the next one until
  something has come since the one before.
- `hex` after the address, or after `===`, says the bytes are written in hex
  (`01 02 ff`, `0x01, 0x02`). A WebSocket's go as a binary message. What
  comes back is then shown in hex too.
- TCP and UDP text is sent as it is written, with a line break between lines
  and none at the end. `\r`, `\n`, `\t`, `\0`, `\x41` and `\\` are read; a line that
  ends in `\n` gets no second line break. `crlf` after the address ends lines in `\r\n`.

`wss://` checks the server's certificate, through curl's library (libcurl), which macOS and most Linux systems
have. `CURL_CA_BUNDLE` or `SSL_CERT_FILE` names certificates of your own to trust.

### Secrets in requests

`{{secret:NAME}}` stands for a secret kept in the system's keychain, never in
the file. The first time a request needs one it is asked for, hidden as it is
typed, and kept from then on.

Each is kept for one server (`https://api.example.com`), as
`request:https://api.example.com NAME`. A request to another server asks for one of
its own, so a file from somewhere else cannot send your secret away. For the
same reason a request with a secret in it does not follow redirects.

A secret is put in as the request is sent, percent-encoded in an address. It is
written to no file, no log and no command line, and an answer that says it back shows
its name in its place.

## The workbench

### JSON as a tree

"Show as a tree", or the preview key (Cmd+Shift+V) on a `.json` file,
opens its values as a tree in a tab, a line each: an object's or array's
line says how many keys or items it has, and its children are made only
when it is opened (up to 5,000 of them shown). The status bar's place
says the path of the line, `$.modules.top.cells[3]`.

| | |
|---|---|
| Open, close | Enter or `za` the line's object or array; `zo` / `zc`; `zR` all (to a limit), `zM` none |
| Copy | `yp` the line's path, `yy` its value as JSON |
| Filter | `f`: a jq expression, where jq is installed on the file's machine (the file's text given it), else blit's own paths (`.a.b[3]`, `.a[].name`, `.["a key"]`, `.[]`); `F` the whole file again |
| Table | `t` on an array of objects: a table, their keys its columns (the first 1,000,000 of them) |

### The system log

"Show the system log" follows this machine's log, or the machine of the
file in front through blit's agent: `journalctl -f -o json` where there
is journalctl, else macOS's `log stream --style ndjson`, the last 200
entries first. Each entry is a line: its time, level, process and
message, the last 20,000 kept. `v` steps through the least level shown,
`f` shows only entries with some text in their process's name or message
(`F` all again), Space pauses and goes on, and Enter opens an entry whole
in a tab to read. The lines
are made again only while the tab is on show.

### Log files

**Read the file as a log** (`\` x L) shows the file in front, here or on
another machine, as the system log's tab shows that log: its last 20,000
lines (many more of [a structured one](#structured-logs)), then each line
that is added to it. A line's level is read from its words (`ERROR`, `[W]`,
`UVM_WARNING`, `error:`) and the time it starts with is a column. `v`, `f`,
`F` and Space work as in the system log, and Enter goes to the line in the
file. A file that is cut short and written again, or replaced by another (as
logrotate does), is read from its start: its lines follow, numbered from 1.

#### Structured logs

A log with lines that are JSON objects (JSON Lines, NDJSON) opens in the
table tab, and is followed there while it is written. All that [a
table](#tables) has works on it: `s` sorts by the column, `gb` groups the
rows, `p` plots, `i` has the column's figures, `W` saves the rows shown. The
time, level and message are found under the names common loggers give them:
pino, bunyan, zap, zerolog, logrus, Go's slog, Rust's tracing, structlog,
python-json-logger, Serilog, Elastic's, Google Cloud's, OpenTelemetry's,
MongoDB's and journalctl's, and are the first columns. Every other field is
a column after them, one inside another by its path (`req.method`): the six
most common are on show, and `=` shows them all. A field with the same value
in every row is said once on the bottom row, and so is the date when all the
rows are of one day. The number in front of a row is its line in the file.
*since* is the time since the row before it in the log, of the rows that
pass the filters. It is saved and plotted in seconds. Levels are sorted by
how serious they are, and times by the clock, whatever zone they are written
in. A line that is not JSON, such as a stack trace's, is kept where it is,
with its text as its message and, if it says no level, the level of the
entry before it.

New lines are put where the sort and the filters have them. While the cursor
is on the last row and nothing is sorted, it stays on the last row as lines
come. Moved up, it stays on its row, and `G` follows the end again. The last
2,000,000 lines are kept, up to 1 GB of them (the oldest go, some thousands
at a time). Of a file on another machine the last 64 MB are read as it
opens, then all that is added. Past 200 different fields, more are not
columns, but filters find them and `o` shows them.

Beside the table's keys:

| | |
|---|---|
| `v` | the levels shown: all, info and above, warnings and errors, errors |
| `f`, `F` | only rows that fit a filter, which is of the whole row here, as `gf` is; all again |
| `t` | the times counted from the row under the cursor, and following paused; on the same row again, from each row's before it |
| `c` | the fields shown as columns, by name (none named: blit chooses) |
| `o` | the entry whole, a field on each line |
| Enter | the line in the file |
| Space | following paused, and going on at the last row |

The filter is in blit's [filter language](#filters): `status>=500 and not
path~^/api`, `level>=warning timeout`. A field is named as it is in the
object, and `status` also finds `res.status`. Every entry has its `level`,
`time` and `message`, in the system's log also its `process` and `pid`, and
a line that is not JSON has the fields it prints itself (`status=503`).

### A regular expression in each engine

**Try a regular expression in each engine…** (`\` x G) asks for a pattern
and tries it on the selection, else the whole file, with Python's `re`,
PCRE2, ECMAScript (without and with its `u` flag, `/u`), RE2 and Rust's `regex`.
Each is the real engine, as this machine has it:

| Engine | What it needs |
|---|---|
| Python | the project's Python |
| PCRE2 | its library, `libpcre2-8`, which most systems have |
| ECMAScript | Node.js, Bun or Deno |
| RE2 | its library and a C++ compiler, or the Python package `google-re2` |
| Rust | Cargo, which fetches the `regex` crate and builds it the first time |

The page lists what each engine found, then **Where they differ**: a row for
each place that two of them match differently, with what each matched and a
link to the place. A pattern that an engine does not take is said with the
engine's own words. An engine that is not installed is named with what it
needs, and one still at it after 10 seconds is stopped. The other engines'
answers are given either way.

Each engine runs with its defaults, on the whole text at once, so differences
like these show: `$` also matches before a last line break in Python and
PCRE2, `\d` takes in every script's digits in Python and Rust, and RE2 and
Rust have no look-ahead. Flags go in the pattern: `(?im)` at its start works
in every engine (ECMAScript, which has no such group, is given the flags).

To try a pattern with Python alone, see [the Python page](python.md).

### Containers

"Show the containers" opens docker's containers, compose projects and
images on the machine of the file in front, through docker's command line
(`$BLIT_DOCKER` names another program), never its socket. Where there is
no docker but there is podman (`$BLIT_PODMAN`), Podman's containers and
images are listed instead, read from its own JSON. The tab then says
Podman, and every key asks podman. While the tab is
open docker's events are followed and the list looked at again when one
comes (and followed again after docker has been restarted or the
connection has gone); while it is on show (and the window is), each running container's
CPU and memory are asked every 2 seconds, and not otherwise.

Under them are the machine's other Linux environments: Distrobox's boxes,
Lima's virtual machines, OrbStack's machines and the folder's Nix shells
([Local Linux environments](remote.md#local-linux-environments)). The keys are
the same, and ask that environment's own tool; Enter is a shell in it, as
`x` is, since it has no logs.

| | |
|---|---|
| Enter | a container's logs (`docker logs -f`) in a terminal tab; a compose project's; an image's history |
| `x` | a shell in the container, in a terminal tab |
| `o` | the container opened as a folder (`docker://NAME/`, or `podman://NAME/`) |
| `s`, `r` | start or stop it, restart it (a compose project too) |
| `D` | remove the container or image, asked first |
| `i` | `docker inspect` as a JSON tree |
| `R` | look again |

### The machine

"Show the machine" opens a tab of this machine, or of the one a tab or the
folder is on, whatever kind it is (a host, a container, a pod, a job's node, a
WSL distribution): asked which when there is one, that of the tab in front
first. The tab is named after it, and shows its CPU in all and each
core's, the load, memory used and cached, swap, the free space where the
project is, the last ten minutes of CPU and memory as a strip, and the
twelve processes using most CPU and most memory (pid, user, CPU, memory,
command). It is looked at once a second while the tab is on show and the
window is, and not at all otherwise. `K` on a process's line ends it
(SIGTERM), `9K` kills it (SIGKILL), each asked first with the process
named; on a host, through `kill` there. `H` asks who holds a port or a
device ([below](#who-holds-a-port-or-device)).

Where the machine has AMD or NVIDIA GPUs, a **GPUs** section comes after
the disk: each GPU's busy (and the last ten minutes of it as a strip),
memory busy, VRAM used of all, power, temperature and clock, then the
processes on the GPUs (pid, GPU, VRAM, command; CU occupancy on AMD's),
looked at every other second. AMD's come from `amd-smi metric --json` and
`amd-smi process --json`, NVIDIA's from `nvidia-smi --query-gpu` and
`--query-compute-apps`; a figure the driver does not give is left out.
`K` ends one of those as it does any process, for the forgotten kernel
holding the GPU. **Enter** on a GPU's line makes it the one the project's
runs see ([the project's ROCm and GPUs](gpu.md#the-projects-rocm-and-gpus)).
amd-smi is looked for on the PATH, then in ROCm's folder (`$ROCM_PATH`,
else `/opt/rocm`); where it is not there, AMD's driver's own files say
the busy and VRAM. A GPU has ROCm's number either way (`GPU 0` is what
`ROCR_VISIBLE_DEVICES=0` leaves); one ROCm does not see has none to choose
it by. A machine with no such GPU (a Mac) has no such section.
(Tested with nvidia-smi's documented output, not on an NVIDIA GPU.)

"Show the GPU machine's report" looks at the project's machine once, for
telling a changed machine from a regression: ROCm's version and where it
is (the project's own, else `$ROCM_PATH`, else `/opt/rocm`, else the
newest under `/opt`),
the GPU agents rocminfo names (`gfx942 × 8`), amd-smi's version, then
`amd-smi static` (devices, partitions, driver and firmware), its bad
pages, its ECC counts, and the driver's last lines in the kernel's log,
in a tab of its own.

### Who holds a port or device

"Who holds a port or device…" (`\ R h`, or `H` in a Machine tab) asks
which processes have a port or a serial port's device open: a probe's gdb
server's port (`:3333`, `tcp:2331`, `udp:5353`, or just `3333`), or a
device's path (`/dev/ttyACM0`, `/dev/cu.usbmodem*`, a pattern sh
expands). For when flashing fails because something still has the board,
or OpenOCD will not start because its port is taken. It is asked on the
Machine tab's machine (this one when no Machine tab is in front, which it
opens) with `lsof`, or, on a Linux machine without lsof, from Linux's own
files (`/proc/net/tcp` and `udp`, each process's `/proc/PID/fd`, and
`ps`). Each process holding it is a line at the top of the tab: its pid,
user, file descriptor, command, and what it holds (a port's address and
state, `TCP 127.0.0.1:3333 (LISTEN)`, or the device). Only the processes
this user may look at are seen; the others' (root's) need sudo, which blit
does not ask for.

`K` on one of those lines ends that process (SIGTERM; `9K` kills it with
SIGKILL), and `R` restarts it: what it was started as is read (its
command line, as `ps` prints it, and the folder it runs in), it is ended
and waited for (five seconds at most; past that, `9K` kills it), and that
command line is run again in that folder, in a terminal tab. Each is
asked first, with the process named. Afterwards who holds it is asked
again; `H` asks about another.

### Disk use

"Show the disk use" (`\ R z`) walks the project's folder on a thread and
shows where its room on the disk goes. At the top the folder is drawn as
a squarified treemap: a box for each file and folder in it, its area its
share, each folder's own files and folders inside its box. Under that the
same children are listed, largest first, with their size, their share and
how many files each folder has. Sizes are what the files take on the disk
(their blocks, as `du` counts them). Symbolic links are not followed
(each counts as itself), other disks mounted inside the folder are passed
over, a file with several hard links is counted once, and what .gitignore
leaves out is counted too, since build folders are what most often fill a
disk. It walks folders on this machine only: for a project on another
machine, run `du` in a terminal there.

The pointer over a box says its path and size on the line above the
treemap. A click on a folder's box shows that folder, and a click on a
file's opens the file; a right click shows either one in the file tree.
In the list, Enter does what a click does, Backspace (or `-`) goes up to
the folder above, `r` shows the line's file or folder in the file tree,
`d` (or Delete) moves it to the Trash, `g` walks the folder again, and
Escape stops a walk under way. Moving to the Trash asks first, saying how
large it is; the list and the treemap then go on without it, and "Undo the
last change to files" brings it back. The room on the disk is free once the
Trash is emptied. Where there is no Trash, it is deleted for good, and the
question says so.

### Comparing files

"Compare with another file…" compares the file in front with one chosen
(from its own folder), as suits it: two notebooks as their cells (in the
percent format, each code cell's output in a `#>` line under it, so that
the JSON's lines and execution counts do not show), counted as changed,
added and taken out (a cell whose output alone changed is not counted
changed); two PDFs as their text page by page (PDFKit's on a Mac,
poppler's `pdftotext` on Linux), the pages counted likewise; two pictures
[as pictures](#comparing-two-pictures), side by side; two binary
files as their bytes; and other files as their lines. "Compare the bytes
with another file…" compares any two as bytes. Git's diff of a notebook,
a PDF or a binary file (one with a NUL in its first 8,000 bytes, or an
object, library or program by its name) is shown the same way, rather
than as git's own.

A bytes diff finds where they part and meet again (bytes put in or taken
out do not make all that follows differ), each change's rows of both in
hex and as text, its bytes in the accent where they differ, and what is
the same between changes folded to a line. Two programs, libraries, object
files or archives (ELF or Mach-O) also get the sections whose sizes
changed, the symbols that changed (most first, new and gone ones too, then
those edited that kept their size: `other bytes`; one that only
[moved](binaries.md#compare) is not among them) and their build ids. In two
ELF files each change also says the section it is in and the function at
it (`.text · in main+0x10`).
`]c` and `[c` go to the next change and the one before.

#### Two folders

"Compare two folders…" (`\ f F`) asks for one folder,
then the other, and lists in a tab of its own (from `diff -rq`, where the
folders are, another machine too, leaving `.git` out) the files that differ,
those only in A, those only in B, and any name that is a file on one side
and a folder on the other. Enter on a file that differs compares the two as
above; on one that is only on one side, opens it. `b` copies the file from A
to B and `a` from B to A, a folder that is only on one side with all in it:
its row then goes, and the cursor is on the next. A file written over is
brought back by "Undo the last change to files" (one over 64 MB is not, and is
asked about first), and one open in a tab with changes that are not saved is
not written over. r compares them again.
What could not be compared (a file you may not read, a folder that is gone) is
said at the top, with the rest listed under it.
Either may be [a commit's files](git.md#a-commits-files-as-a-folder)
(`git://v1.2/src`) or [what is inside an image](binaries.md#its-files-in-the-file-tree)
(`fw://build/firmware.bin`): blit compares those itself, what the files hold
and where their links lead, and against a commit leaves out what git ignores.

#### blit as git's difftool and mergetool

`blit --diff` and `blit --merge` make blit git's difftool and mergetool: see
[Git's difftool and mergetool](git.md#gits-difftool-and-mergetool).

### The hex view

"Open the file as hex" (`\fX`, `:Hex`, `:Hex PATH`) shows a file's bytes
in a tab of their own (a program's, a library's or a firmware image's in
the [binary inspector](binaries.md#hex), where `e` opens them here), a row of 16 to a line: the offset, the bytes in hex
and the same bytes as text (a `.` for one that is not printable). The hex
digits can be typed over, with every key of the editor and Vim (`r`, `R`,
`.`); Cmd+S writes the bytes back, the file's text tab, if open, reading
them again. When another program has changed the file since, saving asks first,
as it does for a text tab. The text column is only to be read: a row's bytes are its hex.
"Open with the system's app" (`\ f>`) opens the file, as it is on disk, with
the program the system has for its kind.
"Go to an offset in the hex view…" takes an offset as an expression
(`0x1f40`, `512+16`). "Find bytes in the hex view…" (command menu
`f` `/` `/`) looks for bytes in the file itself, so also across the ends
of the rows, which `/` does not: `7f 45 4c 46` (or `7f454c46`, `0x7f,
0x45`), `??` for any byte (`7f ?? 4c`), and text in quotes (`"RIFF" ?? ??
?? ?? "WAVE"`). What it finds is lit, and `n` and `N` go to the next and
the one before (until `/` begins a search of the rows' text again; without
Vim's keys, "Find the next bytes in the hex view" and "Find the previous
bytes in the hex view").

**K** (Cmd+I, or the mouse resting on a byte) shows what begins at that
byte: the byte itself, then the next two, four and eight as hex, as unsigned
and signed integers and as floating-point numbers, in the order they are
read in and, beside it, in the other one; and the UTC time they count to, if
32 or 64 bits are a time from 2001 to 2099. **`~`**, or "Swap the byte order
the bytes are read in" (`\f/s`), reads them in the other order: these
numbers, and the struct over the bytes if there is one. Beside a
floating-point number it says when it is subnormal, or a NaN's kind and payload.
The binary inspector's Hex tab has the same hover and the same key.

"Lay a C struct over the bytes…" takes a struct's
name, looked for in the open files and then in the project's sources
(the file's own folder, when no folder is open; `hdr big` reads it
big-endian, `hdr 32` with a 32-bit machine's sizes), or
a struct typed out (`struct { u32 magic; u16 version; u8 flags[2]; }`),
and lists in a tab beside it each field's offset, type and value read
from the byte at the cursor on; `packed` and `big` before the brace
lay it out without padding or read it big-endian. The fields' types are
C's and `<stdint.h>`'s (`uint32_t`, `u32`, `int16_t`, `float`, `double`,
`char`, arrays of them, pointers, bit-fields). Padding, between the fields
or after the last, has a line of its own with the bytes in it, and a field
that the bytes end before says "(past the end)". A bit-field's place is its
byte and its first bit there (`+0x0008.3`), the bits counted from the byte's
lowest, or from its highest when it is read big-endian, as compilers for
such machines fill them. `long`, `size_t` and pointers are as
wide as on the machine that the file is for, which an ELF says (4 bytes in
a 32-bit one), with the alignment that goes with it; in any other file they
take 8 bytes, or 4 with `32` after the struct. A struct with a field of
another struct's type, or an enum's, is refused, naming the type. The
fields are drawn over the bytes too: each field's hex digits and its
characters in the text column in an ink of their own, the fields taking
turns, every other one on a tint, so where one ends and the next starts
is seen; and after each row, beside it, the fields that start on that row
with their values (`magic=0x7f454c46  version=2`), in the same inks. They
follow the bytes as they are typed over. "Take the struct off the bytes"
stops drawing it; laying another moves it to the cursor's byte. The
[binary inspector](binaries.md#hex) and the struct decoder of
[a selection](editing.md#piping-the-selection-to-another-tool) list a
struct the same way. A file
of messages, or one a Kaitai Struct description describes, is read as a
[tree beside its bytes](#binary-messages-as-a-tree).

### Binary messages as a tree

**Read the bytes as messages…** (`\fJ`) reads the file in front, its hex
view or a program in the binary inspector, and shows its values as a tree
beside the file's hex view. It first asks what the bytes are, the
likeliest first:

- the format its name or its bytes look like: Protocol Buffers (one
  message, or a run of them each with its length first), CBOR or
  MessagePack;
- a message of a `.proto` of the project's: Protocol Buffers with the
  names, types and enums it gives them;
- a [Kaitai Struct](https://kaitai.io) description (`.ksy`) of the
  project's, which can describe any binary file. One whose
  `file-extension` is the file's comes first of all;
- a `.proto` or a `.ksy` from elsewhere, or the same choice again for the
  bytes from the hex view's cursor on.

The two tabs go together. The value the tree's cursor is on is lit in the
hex view, which scrolls to it: its key and length on a tint, its value in
the accent too, with its name and value after the row. With the keyboard
in the hex view, the tree goes to the value of the byte the cursor is on.
Bytes typed over are read again as you type, and so is everything when the
`.proto` or the `.ksy` is saved. What was open stays open. The status bar
has the value's path (`entries[1].body.x`) and where its bytes are.

| | |
|---|---|
| Open, close | Enter or `za` the line's message or list; `zo` / `zc`; `zR` all (to a limit), `zM` none. Of a long list 2,000 are shown at a time, and Enter on its "… more" or "… before" line shows more |
| Another reading | `t`: a value whose bytes don't say what they are, read the next way they can be (a varint as a signed one or a bool; bytes as text, as a message, as packed numbers, as CBOR) |
| Go | `x` to its bytes in the hex view, `d` to the line of the `.proto` or `.ksy` that describes it, `e` to the next value that could not be read |
| Copy | `yp` its path, `yy` its value as JSON |
| Read again | `r`: as something else |

Damaged or cut-off data is shown as far as it goes: the lines at the top
say how many bytes were read, at which byte and in which value it stopped,
and why, and the tree is open there. A value that is wrong on its own is
marked, and the ones after it are still read where their place is known.

**Protocol Buffers** without a `.proto` are shown by their fields' numbers.
Their bytes say only a value's size, so blit guesses the rest (text,
another message, a number or bytes), and `t` steps through the others. With
a `.proto`, a field the description doesn't have is shown by its number.
`import`s are looked for beside the file, in the folders above it and in
the project; Google's own (`google/protobuf/timestamp.proto` and the
like) are built in. A `Timestamp` and a `Duration` are shown as a date and
as seconds, and an `Any` as the message in it where the `.proto` has it.
proto2, proto3 and the editions, extensions, groups and maps are read.

**CBOR** and **MessagePack** have their names, dates, big numbers, tags and
extension types shown, and CBOR or MessagePack inside a byte string opened
in its place. Several values one after another are a list.

**Kaitai Struct** descriptions are read as Kaitai's own compiler reads
them, with no compiler needed: `seq`, `instances`, `types` with `params`,
`enums`, `switch-on`, `repeat`, `if`, `size`, `terminator`, `contents`,
`valid`, `process` (`xor`, `rol`, `ror`, `zlib`), bit-sized numbers,
`imports` and the expression language. Its
[format gallery](https://formats.kaitai.io) has some for PNG, ZIP, ELF and
many more: put the `.ksy` in the project. An instance is read when what it
is in is opened. Bytes that were unpacked have `~` after their offset, as
they are not in the file as they are shown; choosing one lights what they were
unpacked from. A `process` that is a program of its own can't be undone,
and says so.

At most 64 MB of a file is read, and 1,000,000 values.

### Numbers and the calculator

The hover over a number literal (Vim's `K`, or the mouse) shows it in
hexadecimal, decimal, binary and octal, signed and unsigned, and as a
character where it is one, with what the language server says; and
[more of what it may stand for](#values-decoded).
"Change the number's base" (`\cb`) writes the literal at the cursor in the
next base: `0x10` to `16` to `0b10000` to `0o20` and back (`020` in C and
C++, Verilog's `8'h10` to `8'd16` and on). One of more than 64 bits is left as it is.

An expression can have `+ - * / %`, `**` for powers, `<< >> & | ^ ~` for
bits and brackets, and numbers in any base: integers as 64 bits, or floating
point once one number has a point. It knows `pi`, `tau` and `e`, and `sin cos
tan asin acos atan atan2 sinh cosh tanh exp ln log2 log10 sqrt cbrt hypot
pow` (`log` is `ln`); `floor`, `ceil`, `round` and `trunc` make an integer,
and `min`, `max`, `abs`, `sign`, `popcount(x)` and `bitrev(x, bits)` keep one.
"Calculator…" opens a page for them, with units:
[the scratchpad](#the-scratchpad). `blit.calc` works one out for a script,
and a whole table of an expression's values is
[generated](code.md#generated-tables-and-test-data).

### The scratchpad

"Calculator…" (`\c=`, or `:Calc 5 V / 10 kohm`) opens a page beside the file
in front where each line is worked out as you type it, its answer after it:

```
Vin = 5 V                          = 5 V
R1 = 10 kohm                       = 10 kΩ
R2 = 20 kohm                       = 20 kΩ
Vout = Vin * R2 / (R1 + R2)        = 3.33333 V
Vout / R2 in uA                    = 166.667 µA
Vout + 2 A                         a voltage and a current do not add
```

A line is an expression, or a name given one. What follows `#` or `//` is a
comment. A name has its value on the lines below it, and `ans` is the answer
above. A line that cannot be worked out says why, with the part it is about
underlined, and so do the lines that need it. The hover over a line (`K`, or
the mouse) has its answer each way it can be written, or all of what is wrong.

The page is one file, `scratchpad.calc` in blit's data folder
(`~/.local/share/blit`), saved by itself. Any other file that ends in `.calc`
is worked out the same way, and saved as your files are.

**Units.** A unit goes after a number: `4.7 kohm`, `100nF`, `60 degC/W`,
`4 nV/rtHz`, `35 um^2`. blit knows SI's units with their prefixes, `mil`,
`inch`, `ft`, `ozcu` (the thickness of an ounce of copper), `degC` and
`degF`, `min`, `h` and `days`, `Ah` and `Wh`, `bit`, `B`, `KiB` and `baud`,
and `deg`, `ppm` and `%`. `u` is micro, `ohm` is Ω. `10k` and `4k7` are
numbers with no unit, `4R7` is 4.7 Ω.

- Adding, subtracting or comparing two different things is an error. So is a
  unit where a plain number goes, as in `sin(5 V)`.
- An answer is shown in the unit you gave, or the one that suits it. `in`,
  `to` or `->` asks for another: `1 inch in mm`, `0.004 in %`, `255 in hex`.
- A name may be a unit's too (`C = 1 uF`). After a number, `10 V / C` with
  blanks divides by your `C`, and `10 V/C` is volts per coulomb.
- `25 degC + 40 K` is 65 °C. The difference between two temperatures is in K.
- Decibels are plain numbers: `db20` (voltages) and `db10` (powers) take a
  ratio, `undb20` and `undb10` give it back, `dbm(1 W)` is 30 and `undbm(20)`
  is 100 mW.

Everything else is the [calculator](#numbers-and-the-calculator)'s, with two
differences: `7 / 2` is 3.5 (`floor(7 / 2)` is 3), and a whole number too large
for 64 bits becomes a floating-point one. `^` is xor between numbers, and a
power only in a unit (`mm^2`).

| Also | |
|---|---|
| `R1 \|\| R2`, `par(R1, R2, R3)` | side by side (worked out before `*` and `/`) |
| `e24(R)`, and `e6`, `e12`, `e48`, `e96`, `e192` | the nearest standard value |
| `microstrip(w, h, t, er)`, `stripline(w, b, t, er)` | a trace's impedance: its width, the height over the plane (between the planes), its thickness, the board's permittivity |
| `diff_microstrip(w, s, h, t, er)`, `diff_stripline(w, s, b, t, er)` | a pair's, `s` apart (IPC-2141's approximation: within about 5 %) |
| `microstrip_eeff(w, h, t, er)` | the permittivity a signal on it sees |
| `c0`, `eps0`, `mu0`, `kB`, `qe`, `g0` | the constants of physics |

**Add a calculation…** (`\c+`) puts one of the presets at the page's end, its
formulas written out for you to change: voltage and feedback dividers and I2C
pull-ups; RC, LC, RLC and Sallen-Key filters; single and differential trace
impedance, terminations, vias and skin depth; and power, from a regulator's
heat, a buck converter and trace width to battery life and decoupling.

**Put the scratchpad line's answer in the code…** (`\c.`) lists the answer at
the cursor each way it can be written (`1.66667 mA`, `0.001666666667`, a whole
number in hexadecimal and binary). Enter puts the one chosen at the cursor of
the file you opened the page from, or copies it if that file is closed.

### Values decoded

The hover decodes what is under it, in any text file, with a language
server or without one:

| On | It shows |
|---|---|
| `1.5f`, `0.1` | its bits as f32, f16 and (with no `f`) f64, each split into sign, exponent and fraction, the numbers next to it, and with its bytes swapped |
| `0x3C00`, `0x3FC00000`, `16'hC000` | written with all 16, 32 or 64 bits: the half, single or double precision number they are, split the same way, and the bytes swapped |
| `1700000000`, `1700000000123` | a decimal number that counts seconds, milliseconds, microseconds or nanoseconds since 1970 to a time from 2001 to 2099: that time, in UTC and as local time |
| `"aGVsbG8gd29ybGQ="` | Base64, its usual alphabet or the one for URLs: its text, or its bytes in hexadecimal |
| `eyJhbGciOi…` | a JWT: its header and each claim, `exp`, `iat`, `nbf` and `auth_time` as times, and whether it has expired. Its signature is not checked |

A word that only might be Base64 is left alone: it has to decode to text, or
have padding or some length.

**Changing it.** Click a row of the hover, or put the cursor on the value and
use "Change the value here in any form…" (`\c#`) to choose among all its
forms: the bases, `i16` or `u16`, a character, `bf16` too, sign, exponent and
fraction (`0 127 0x400000`), the bytes swapped, a time, Base64's text or
bytes, a JWT's header, payload or one claim. Type the form anew and Enter
writes it back the way the value was written: `0x3FC00000` with its f32 made
`2.5` becomes `0x40200000`, a float stays a float, and the base, zeros in
front, capitals, separators, Verilog's size, C's suffix and Base64's alphabet
and padding are kept. Numbers are worked out as the calculator does
(`1/3.0`); a time is `2026-01-31 12:00:00`, with `Z` or `+01:00` after it if
wanted; text has `\n`, `\t`, `\\` and `\x1b` for what a line cannot show. What
does not fit is not written, and blit says why.

**A floating-point value bit by bit.** The hover also names the two numbers
next to a float, and says when it is subnormal or which NaN it is (quiet or
signaling, and its payload). "Show the floating-point value here bit by bit"
(`\c%`) opens a tab with all of it, for

- a literal, or a number's bits in hexadecimal or binary, in any text;
- the bytes at the cursor in a [hex view](#the-hex-view) or the binary
  inspector's Hex tab;
- a lane of the [vector registers](debug-and-profile.md#vector-registers);
- the row chosen in a [wave tab](hdl.md#values), at its cursor (16, 32 or 64
  bits, or a real).

It has the sign, exponent and fraction, the kind of number, its exact decimal
value, the next number above and below with the size of one step there (a ULP),
where a value a quarter, half or three quarters of the way to the next one is
rounded, and what it becomes in each smaller format. It is worked out from the
bits themselves, and a literal from its digits, so nothing is rounded twice and
a NaN's payload stays as it is.

| Key | |
|---|---|
| **t** | look at it as another format: `f16`, `bf16`, `f32`, `f64` |
| **r** | round another way: to nearest (a tie to even, or away from zero), toward zero, up, down |
| **d** | how many steps it is from another value: type a number, or its bits as `0x3f800000` |
| **~** | read its bytes in the other order |

With the cursor on one of the tab's own numbers, a neighbour say, the command
looks at that one.

All of it is worked out by blit itself: a token is sent nowhere, what is typed
for a JWT or a Base64 text is not kept among a question's earlier answers, and
no message has it in it. A changed JWT keeps its old signature, which no
longer matches. A secret that is [hidden on screen](editing.md#secrets-hidden-on-screen) is not
decoded by the mouse until the cursor is on its line.

### Scratch tabs

An untitled tab (Cmd+N, "New scratch tab", `\f.`, `:Scratch`) with text in
it is kept when blit quits, without asking whether to save it, and is back
at the next start, as it was. Closing the tab, and saying not to save it,
is what lets it go. They are kept in blit's data folder
(`~/.local/share/blit/scratch`), up to 16 MB each, and while blit runs
as any [unsaved text](editing.md#unsaved-snapshots) is, for a crash;
`blit.opt.editor.keep_scratch = false` asks about them at quit as about any
other unsaved tab.

### Docsets

The docsets Dash or Zeal has downloaded (Dash's `DocSets` folder on a
Mac, Zeal's `docsets` folder) are read where they are: their entries are
among [Search the documentation](code.md#documentation-searched-all-at-once)'s, "Search the docsets…" lists them
alone, and K looks a name up in them after DevDocs' sets. A page is read
as the Docs tab reads HTML, its links to the docset's other pages
followed in it. blit downloads none: Dash or Zeal does.

### Other markups

The preview key on reStructuredText (`.rst`) reads it through docutils'
`rst2html` (else pandoc), on Org, Textile and MediaWiki files through
pandoc, and on AsciiDoc through asciidoctor, each run where the file is,
its HTML shown in the Docs tab. One that is not installed is said to be,
and not installed.
