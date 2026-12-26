// A program for the profiling tests that reads all of its input before it
// does its work, then leaves beside itself what it read, was given and saw
// of its environment.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile double sink;

__attribute__((noinline)) static void crunch(int n)
{
    volatile double s = 0;
    for (int i = 0; i < n; ++i)
        s += (double)i * 0.5;
    sink = s;
}

int main(int argc, char** argv)
{
    int lines = 0;
    char line[256], name[1024];
    while (fgets(line, sizeof line, stdin))
        ++lines;
    crunch(400000000);
    snprintf(name, sizeof name, "%s.said", argv[0]);
    FILE* f = fopen(name, "w");
    if (!f)
        return 1;
    const char* a = getenv("DYLD_BLIT_TEST");
    const char* b = getenv("BLIT_TEST_OTHER");
    fprintf(f, "%d lines; args", lines);
    for (int i = 1; i < argc; ++i)
        fprintf(f, " [%s]", argv[i]);
    fprintf(f, "; %s; %s\n", a ? a : "none", b ? b : "none");
    fclose(f);
    return 0;
}
