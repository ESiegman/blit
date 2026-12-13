# What MATLAB really printed and wrote

Captured with MATLAB R2026b Update 1 (26.2.0.3433840, MACA64, `version.out`)
on the owner's Mac, 2026-12-08, for tests/drive/matlab.py to replay through
tests/fake-matlab.sh in place of hand-written output. Each file is as MATLAB
left it, byte for byte, except that the folder the runs were made in is
written `@P@` (the tests put their own folder there). Every `.out` is
`matlab -batch STATEMENT > NAME.out 2>&1`, its output on a pipe, as blit runs it.

| File | Statement, run in | Ended |
|---|---|---|
| `main.out` | `main` (and the same with blit's `; if exist("blit_figures", "file"), blit_figures, end`: the same bytes), in `@P@/p` | 1 |
| `bad.out` | `bad`, in `@P@/p`: a short path, the error's place on one line | 1 |
| `bad-longpath.out` | `bad`, in a folder whose path is 130 characters: the place wrapped over three lines | 1 |
| `test-error.out`, `test-error.junit.xml` | src/editor/tests.cpp's runner with `XMLPlugin.producingJUnitFormat('junit.xml')`, in `@P@/p/tests`, testMain.m a script test calling `verifyEqual` (which a script test has not: an `<error>`) | 1 |
| `test-fail.out`, `test-fail.junit.xml` | the same, testMain.m a function test whose `verifyEqual(tc, [1 5 3], [1 3 3])` fails (a `<failure>`) | 1 |
| `orbit.profile.json` | `profile on; orbit; profile off; blit_profile('orbit.profile.json')`, blit_profile.m as src/app/appplots.cpp writes it, in `@P@/p` | 0 |

The project (`@P@/p`): main.m `x = solve(2);`; solve.m warns "Solving
slowly." and calls `pkg.helper`, which errors "Something went wrong in the
helper."; bad.m `x = (1 2)`; orbit.m `x = stats(3);`, stats.m summing
`window(k)` for k = 1:3, window.m `w = sum(1:k);` (as tests/drive/matlab.py
writes them).

MATLAB brackets a warning's lines with `[\b ... ]\b` and an error's with
`{\b ... }\b`; the warning's stack ("> In solve (line 2)", "In main (line 2)")
is one bracketed block after its message's. With stdout and stderr apart,
the warning is on stdout and the error on stderr.
