# Formal specifications

A design written in Quint, TLA+ or Alloy, checked before there is any code: its colours, its errors, and the steps that break it.

On this page:

- [What blit reads](#what-blit-reads)
- [Checking a specification](#checking-a-specification)
- [The steps that break it](#the-steps-that-break-it)
- [As a diagram](#as-a-diagram)
- [Quint](#quint)
- [TLA+](#tla)
- [Alloy](#alloy)
- [Installing the checkers](#installing-the-checkers)

A specification says how a system may move from state to state, and what
must always be true of it. A checker goes through the states and either
finds none that breaks it, or gives the steps that lead to one. (Hardware
is proved another way, with SymbiYosys: see
[HDL tests and formal runs](hdl.md).)

## What blit reads

| Language | Files | Checkers |
|---|---|---|
| [Quint](https://quint-lang.org) | `.qnt` | Quint's own simulator and tests, and Apalache through it |
| [TLA+](https://lamport.azurewebsites.net/tla/tla.html), PlusCal in it | `.tla`, and TLC's `.cfg` | TLC, [Apalache](https://apalache-mc.org) |
| [Alloy](https://alloytools.org) 6 | `.als` | Alloy |

All three have their colours, their outline and comments toggled with
nothing to install. Where a checker is installed, a file's errors are in the
Problems list and under their words as it is opened and each time it is
saved (`blit.opt.spec.errors = false` turns that off). A machine without one
says so only when a check is asked for.

## Checking a specification

| Command | Menu keys | |
|---|---|---|
| Check the specification | `\ c ! c` | saves the file and checks it, as it was checked last |
| Check the specification with… | `\ c ! w` | which checker, and what it is to do |
| Show what the specification's check found | `\ c ! s` | the tab below |
| Draw the specification's counterexample | `\ c ! d` | the steps as a diagram |
| Write a TLC configuration for this module | `\ c ! t` | for a TLA+ module that has none |
| Stop the specification's check | `\ c ! x` | |

What a program or a chip really did can be held against the specification
too, from a log, a trace or waves:
[Recorded runs against a specification](recorded-runs.md).

The checker runs on the machine the file is on, and leaves nothing in its
folder. How far it is stands in the tab, where the checker says it.
What fails is in the Problems list too, at the property's line.

## The steps that break it

The **Specification** tab is the same for every checker. First what was
asked, each with how it went:

```text
bank.qnt: neverBelowZero is broken by a run of 5 states
Quint, random runs

▸ ✗ neverBelowZero  invariant  is broken by a run of 5 states  bank.qnt:38
```

then the run that breaks the one marked `▸`: its first state whole, and
after that each step by what was done, where that is written, and only what
it changed:

```text
   4  take(bob)  bank.qnt:26
      balance     100 → 20
      phase[bob]  Take → Done

   5  take(ann)  bank.qnt:26
      balance     20 → -60
      phase[ann]  Take → Done
```

A map or a record is told by the part of it that changed, a set by what it
gains and loses. A run that goes on for ever says from which state it does
so again, or that it stays where it is.

| Key | |
|---|---|
| Enter | on a property: its run, and once that is shown, its line; on a step: the action's line |
| `a` | every variable of every state, or only what changed |
| `d` | the run as a diagram |
| `r` | check again, the same way |
| `o` | what the checker printed |

## As a diagram

`d` draws the run: a box for each state with what changed in it, the action
on the arrow to the next, the state where it breaks in red, and for a run
that never ends the arrow back. A box chosen says every variable, and Enter
goes to its action. `t` opens all the states as a table. Of a run with more
than 120 states the last 120 are drawn.

An Alloy state is things and how they are related, so Enter on its box goes
into a picture of those, with what is new in it since the state before
outlined; Backspace comes back. An instance with one state is that picture.

The diagram is one as any other in blit: it can be moved about, zoomed and
saved ([diagram tabs](files.md)).

## Quint

- **random runs**, unless another is chosen: `quint run`, thousands of runs
  in seconds. It finds bugs and proves nothing, and the tab says so.
- **every run of up to 10 steps**: `quint verify`, Apalache with a solver. It
  needs Java, and Quint fetches Apalache the first time.
- **its tests**: `quint test`, each `run` whose name ends in `Test`.

What is checked is each `invariant` of the module. A file that has none is
asked about: any of its `val`s can be chosen, and is used from then on. The
module is the one with the file's name, else the file's last.

## TLA+

What is checked is said by the module's configuration, `Bank.cfg` beside
`Bank.tla`. With another `.cfg` in front, that one is used, for the module
of its name or the only one in the folder. A module without a configuration
gets a first one from "Write a TLC configuration for this module": its
`Spec` (or `Init` and `Next`), a line for each constant, and the
definitions that look like invariants.

- **TLC, every state**: invariants, temporal properties and deadlock.
- **TLC, random runs**: for a design with too many states.
- **Apalache, every run of up to 10 steps**: with a solver, whatever the
  numbers' sizes. Its variables need types (`\* @type: Int;`), and it does
  not say which action a step was.

## Alloy

Every `check` and `run` of the file is a row: a `check` that has a
counterexample is broken, a `run` shows what it found, and a command with
`expect` fails when it comes out the other way. "Holds" is always within the
sizes the command gives. The fields and signatures marked `var` change from
state to state; the variables of a `check` (`a` and `b` in
`all a, b: Clerk | …`) are shown by their names.

## Installing the checkers

| | |
|---|---|
| Quint | `npm install -g @informalsystems/quint` |
| TLC | `tla2tools.jar` from [TLA+'s releases](https://github.com/tlaplus/tlaplus/releases), and Java |
| Apalache | [its releases](https://github.com/apalache-mc/apalache/releases), and Java |
| Alloy | the `.jar` of [Alloy 6.1 or later](https://github.com/AlloyTools/org.alloytools.alloy/releases), and Java |

They are looked for on PATH (`quint`, `tlc`, `apalache-mc`, `alloy`), then
the `.jar` files in the home folder, `~/.local/share/tla` and
`~/.local/share/alloy`, the TLA+ Toolbox, VS Code's TLA+ extension and the
usual folders for Java programs. Anywhere else, name the folders, a colon
between:

```lua
blit.opt.spec.path = "~/tools/tla:/opt/alloy"
```
