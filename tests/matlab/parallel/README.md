# MATLAB's answers about its pool and batch jobs

What blit_session's `parallel` question (src/editor/matlabsession.cpp) writes
for a profile, as a session goes on. They were written by hand from MathWorks'
documentation of `parallel.Pool`, `parallel.Job` and `parallel.Task`: no
MATLAB with Parallel Computing Toolbox was at hand to capture them from.
`@P@` is the project's folder, which the tests put there.

| File | The session |
|---|---|
| `local.json` | The profile Processes (this machine's), no pool: a job that finished, one whose task failed, one running |
| `local-ended.json` | The same, later: a pool of two workers at work, the running job over, failed for want of a toolbox; the other two, told of before, as their numbers alone |
| `cluster.json` | A cluster's profile, its workers on other machines: a job of 40 tasks with 22 failed (the first 20 listed; the second's file could not be read as code), one running, one waiting, one the scheduler lost |

tests/matlabparallel_test.cpp reads them, and tests/fake-matlab-session.py
answers with them.
