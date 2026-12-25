# Driven tests

The suites in this folder drive a headless blit through `blit --offscreen
WxH --drive` (src/app/appdrive.cpp): JSON commands on its stdin, an answer for
each on its stdout. They are all of blit's suites (the shell suites they
replaced are gone); the fakes in tests/ (fake-ssh.sh, fake-serial.py,
fake-rtt.py, replay.sh, without.sh, ...) are used from here as they are.

    python3 tests/drive/run.py SUITE path/to/blit             the suite
    python3 tests/drive/run.py SUITE path/to/blit --print     what each check gets
    python3 tests/drive/run.py SUITE path/to/blit -k TEXT     only tests named so
    python3 tests/drive/run.py SUITE path/to/blit --repeat 20 twenty times over

By hand, give a suite what ctest gives it (CMakeLists.txt):
`BLIT_APPEARANCE=dark`, `BLIT_CELL=16x31` off a Mac, and
`PYTHONCOERCECLOCALE=0`, so that on a machine with a C locale Python does
not hand the programs a case runs C.UTF-8 in its place (PEP 538).

ctest runs each as before, by its name: `blit_drive_test(SUITE)` in
CMakeLists.txt in place of the suite's `add_test(... tests/SUITE.sh ...)`.

Where things are: a test's window size is the room inside the frame's
toolbar and strips (drive.py sets `BLIT_FRAME_ROOM=1`, and blit makes its
texture that much larger), so the text has the size the test was written
for. A test that clicks reads the places from the frame: `layoutdump`
(`drive.Layout`: the panel, each split's box, text, tab bar and tabs, the
minimap) and `treedump`, or writes a point in the text as `@ROW,COL`
(`click:@2,3`: the third row on show, the fourth column).

## A suite

`tests/drive/SUITE.py`: a docstring saying what it covers (the shell
suite's header comment), then `test_NAME(t)` functions, run in the order
written, each with a folder of its own (`t.dir`) and blits of its own.

- `t.blit(*files, size="1200x700", env=None, cwd=None, args=())`: a blit,
  ended with the test. `b("verb:arg;verb:arg")` runs a script of
  run_script's verbs (src/app/appbench.cpp lists them) and gives the lines blit
  printed while it ran (dumps, "blit: ..." notifications, warnings);
  `b.one(script)` joins them with "|", `b.last(script)` the last one;
  `b.state()` is panes, tabs and what is busy as fields.
- `t.once(script, *files, **kw)`: a blit started, the script run, ended (a
  shell suite's `run`, the same): every line it printed, those it printed
  as it started (init.lua's) first. `b.started` has those for a blit of
  your own.
- `t.check(what, got, want)`: a check; on any failure the runner prints
  each blit's whole transcript after it.
- `t.write(rel, text, mode=None)`, `t.path(...)`, `t.init(lua)`,
  `t.env` (BLIT_INIT, BLIT_RECENT_FILE, BLIT_CACHE_DIR, BLIT_APPEARANCE=dark,
  BLIT_CELL=16x31, BLIT_TRUST_PROJECTS=0: every folder trusted, already),
  `t.here` (tests/), `t.mac`, `t.machine` ("this Mac" or "this machine").
- `t.skip(why)`, `t.tool(*names)` (the first on the PATH, else skipped). A
  suite whose every test is skipped exits 77, as ctest's SKIP_RETURN_CODE.

## Waiting

Never for a time. A script waits for what it means:

- `settle[:MS]`: the main loop run until nothing is working off it
  (App::busy_now: the build's look, pictures, waves, remote reads, git, the
  probe picker, ...) and two turns in a row bring nothing new; it says what
  still is at its limit.
- the waits for a condition: `termwait:TEXT`, `termlast:TEXT`,
  `termfront:PROGRAM` (before a Ctrl+C), `termend`, `termunguessed` (no
  predictive echo guess left),
  `debugwait:stopped|idle|answers`, `debugoutwait:TEXT` (the program's output has TEXT), `serialstate:STATE`, `rttwait:TEXT`,
  `progresswait:TEXT`, `buildwait[:MS]` (60 s unless told), `scpiwait:N` (the
  instruments' logs have N readings), `filewait:PATH|TEXT` (a file, such as a
  fake program's log, has TEXT: what that program has got to), `matlabwait:none`
  (the MATLAB kept running has gone), `gpuwait` (the status bar's GPU word read),
  `debugstoppedwait:N` (N debugging sessions stopped), `tclsays:TEXT` (the Tcl
  console shows TEXT, its command running or not), `machinewait:N|+N`, `buildsettle` (the task look blit makes
  as it starts), `kernelslooked` (the kernels kept running looked for, for the files opened and the list), `flashwait`, `wavewait`, `imagewait`, `tablewait`, `remotewait`,
  `gitwait`, `compwait:TEXT` (the completion list has TEXT), `outlinewait` (the right strip's Outline filled for the file
  in front as it is now, the cursor's symbol marked), `snapwait` (the
  unsaved snapshots written), `lspgone:NAME` (that
  server stopped), `messagewait:TEXT` (blit has said it, a line :messages
  lists), `problemswait:TEXT` (the Problems tab shows it),
  `buildtextwait:TEXT` (the last run's output has it), `lspwait` (what
  was asked of the language servers answered, and what is due to be asked
  once the cursor rests or typing pauses asked and answered;
  `lspwait:indexed`, and an index they are building done),
  `lspanswered` (references or the project's symbols answered),
  `lspdumpwait:TEXT` (lspdump says it), `remoteworking` (a job runs
  there), `nbwait:ended`, `diagwait`, ... Each runs the main loop as it
  waits (App::settle_until), so what it waits for comes the way it does for
  a person.
  A tab that is text: `viewwait:TEXT`.
- a test's own condition, in Python, for a fake's files: `drive.wait_for`.

A `wait:MS` is allowed only where time itself is what is tested (a timer, a
pace, "nothing happens for a second"), with a comment saying so. If what a
case needs to wait for cannot be said by a verb, add the verb (or the
subsystem's entry in App::busy_now) in C++: the case must not guess.

The terminal's prompt: after a command's output, `termlast:$` before
reading the screen or typing the next command (the shell may not have
printed it yet).

## How the suites were moved

Every check kept: its name and its expected text as they were (the same
dump verbs print the same lines), unless the expected text held a timing
guess. A test function for each group of cases (a heading comment in the
shell suite). The shell suite's helpers (`run`, `got=$(... | sed | tail)`)
become Python helpers in the suite. Its `.sh` deleted in the same commit,
and its `add_test` turned into `blit_drive_test`. Then the new suite run
20 times under load (six `yes >/dev/null` burners, ended by their own pids)
with no failure.
