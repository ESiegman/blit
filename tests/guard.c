/* In every test program (CMakeLists.txt): it does not start by itself, only
 * through tests/testhome.py, as ctest starts it, which gives it a home and a
 * temporary folder of its own and refuses a person's own account. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((constructor)) static void only_in_a_test_home(void) {
    const char* root = getenv("BLIT_TEST_ROOT");
    const char* me = getenv("BLIT_TEST_AS_ME");
    if ((root && *root) || (me && strcmp(me, "1") == 0)) return;
    fputs("This test program runs through ctest, or tests/testhome.py PROGRAM [ARG...], as the runner's account:\n"
          "tests/isolated.py (docs/development.md, \"Tests run as an account of their own\").\n",
          stderr);
    exit(1);
}
