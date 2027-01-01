# Recorded runs against a specification

A log, a trace or a waveform dump held against a Quint, TLA+ or Alloy specification: whether the design allows what the program or the chip did, and the first event it does not.

On this page:

- [Checking a run](#checking-a-run)
- [What it says](#what-it-says)
- [The steps file](#the-steps-file)
- [Logs](#logs)
- [Traces](#traces)
- [Waveform dumps](#waveform-dumps)
- [Steps that are not recorded](#steps-that-are-not-recorded)
- [What a checker can be given](#what-a-checker-can-be-given)

A specification that holds ([Formal specifications](specifications.md)) says
nothing of the program written from it. A run of that program does: each
thing it recorded is a step of the specification, and there either is a run
of the specification that takes the same steps, or there is not. blit asks
the specification's own checker, so what is allowed is what the
specification says, and nothing is written twice.

## Checking a run

| Command | Menu keys | |
|---|---|---|
| Write a steps file for this specification | `\ c ! m` | begins the file that says which lines are steps, with one for each action of the specification |
| Check a log, trace or waves against the specification | `\ c ! r` | with the specification, its steps file, or the log, trace or waves in front |
| Choose a log, trace or waves to check against the specification… | `\ c ! R` | asks which one: those open, the one the steps file names, or any file |

A steps file is `NAME.steps.toml`, beside the specification or anywhere in
the project. With a specification in front, those that name it are used;
with a run in front, those that name that run, else blit asks which. The
checker is the one that checks the specification, on the machine the
specification is on: Quint, TLC (Apalache cannot be asked this) or Alloy.
The run can be on another machine than that.

## What it says

The answer is in the **Specification** tab. A run that fits is shown as the
states of the specification it went through. One that does not is shown up
to the event the specification cannot follow, and that event is in red with
what was recorded there. The tab opens at it, however many steps came
before:

```text
bank.qnt: clerks.log does not fit at line 5, after 2 steps that do: seen.get("bob") == 100 does not hold after it

   3  take("ann")  clerks.log:4, 2026-12-24T09:00:02.000Z  bank.qnt:26
      balance     100 → 20
      phase[ann]  Take → Done

   4  look("bob")  clerks.log:5, 2026-12-24T09:00:03.500Z  bank.qnt:19
      phase[bob]  Look → Take
      seen[bob]   0 → 20

      seen.get("bob") == 100 does not hold after it
      recorded: INFO  desk 2: clerk bob looks, balance=100
```

It is in the Problems list too, at the log's line; of a trace or a dump, at
the rule of the steps file.

| Key | |
|---|---|
| Enter | where a step was recorded: the log's line, the trace's span, the waves at that time |
| `s` | the step in the specification |
| `d` | the run as a diagram, the event that does not fit in red at its end |
| `a`, `r`, `o` | every variable; check again; what the checker printed |

A log line with a date takes the [time cursor](embedded.md#one-time-cursor-across-tabs) there too, so linked
traces and waves show the same moment.

## The steps file

```toml
spec = "bank.qnt"
run = "logs/clerks.log"

[[start]]
text = "opened with balance=$left"
then = "balance == $left"

[[step]]
text = "clerk $who looks, balance=$left"
does = "look($who)"
then = "seen.get($who) == $left"

[[step]]
text = "clerk $who takes, $left left"
does = "take($who)"
then = "balance == $left"
```

`spec` and `run` are paths from the file's folder. Each `[[step]]` says how
the run records something and what that is in the specification. The first
rule that fits an event takes it, and what no rule fits is passed over.

| In a rule | |
|---|---|
| `text` | what is written there, anywhere in the line; `$name` is a hole for a word or a number (`${a.b}` for a name with dots, `$$` for the sign itself) |
| `when` | what its fields are, in the [filter language](files.md#filters): `op=take level>=warning host~^lab`, `op=take or op=put` |
| `does` | the step, in the specification's language: an action with its arguments |
| `then` | what must hold after it, or a list of such; alone, with no `does`, what must hold where it was seen |
| `at` | `"start"` or `"end"` of a trace's span (the start, if not said) |

`$name` in `does` and `then` is the value recorded, written as the language
has it: a whole number as it is, `true` as `TRUE` in TLA+, anything else as
a text in quotes.

`[[start]]` is where a run begins: the specification is in a first state
there. With several in one recording each is a run of its own, and the last
20 are checked. With none, the whole recording is one run.

| At the top | |
|---|---|
| `init` | the specification's first states, where they are not `init` (Quint), what the `.cfg` names (TLA+), or in the model's facts (Alloy) |
| `hidden` | [steps that are not recorded](#steps-that-are-not-recorded) |
| `[values.NAME]` | what a field's values are in the specification: `open = "Open"` |
| `[atoms]` | Alloy: the signature a field's values are of, `who = "Clerk"`. Each value recorded is then one thing of it, the same all through the run |
| `scope` | Alloy: its sizes, as after `for` (those of the model's first command, if not said) |
| `clock`, `edge`, `signed` | [waveform dumps](#waveform-dumps) |

What is wrong in the file is in the Problems list at its line, and so is a
step the checker cannot read. A rule that nothing in the run fits is a
warning there.

## Logs

A line's `text` is what comes after its time. The fields `when` asks about
are `key=value` ones, `level` and `message`; of a log with a JSON object a
line, the object's own, with dots into it (`res.status`), and `$` takes them
by the same names.

## Traces

Any trace the [Trace tab](debug-and-profile.md#every-call-on-a-timeline) opens. `text` is looked for in a
span's name, and its fields are what the trace has beside it, with `thread`,
`process` and `category`. Threads are one run, in the order of their times:

```toml
[[step]]
text = "take"
at = "end"
does = "take($who)"
then = "balance == $left"
```

## Waveform dumps

Any dump the [wave tab](hdl.md#waves) opens: a VCD, an FST, an ILA's capture. Rules have a `when` of signals and no
`text`. A signal is named by its path, or its end where only one has it.

```toml
spec = "Fifo.tla"
run = "fifo.vcd"
clock = "tb.fifo.clk"

[[start]]
when = "rst=1"

[[step]]
when = "rst=0 push=1 pop=0"
does = "Push($din)"
then = "Len(held) = $count"
```

With a `clock`, each rising edge is looked at (`edge = "falling"`: each
falling one). `when` and `does` have the signals as they are just before it,
as a register takes them, and `then` what came of it: the signals just
before the next edge. `${before count}` and `${after count}` say the other.
Every rule that fits an edge is a step, in the file's order, so that two
things in one cycle can be two steps. A rule with only a `then` has the
signals before the edge.

With no `clock`, a rule is of each moment it comes true; an ILA's samples
are looked at one by one. Values are whole numbers (`signed = ["count"]`:
with a sign), or the names the dump gives them. An `x` that a step needs is
the event that does not fit.

## Steps that are not recorded

Few programs record everything. `hidden` lists steps that may have come
between two recorded ones, up to 10 in a row:

```toml
hidden = ["take(\"ann\")", "take(\"bob\")"]
```

They are shown in the run where they were needed, as "not recorded". The
fewer there are, the more a run that fits says.

## What a checker can be given

| Checker | Steps in a run | What "does not fit" leaves open |
|---|---|---|
| Quint | 1,000 | It tries runs by chance. Where the specification itself chooses (`nondet`, `any`), one it did not try may go further |
| TLC | 2,000 | Nothing: it goes through every state |
| Alloy | 40 | Larger sizes (`scope`) may allow it |

A longer run is checked up to there, and the tab says how much was left
out. The checker is asked a few times, to find the one event: seconds for a
run of a few hundred steps with Quint or TLC, longer with Alloy.
