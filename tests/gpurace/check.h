#pragma once
// Every call's answer looked at, as both runtimes' headers ask.
#include <cstdio>
#include <cstdlib>
#define CHECK(call)                                                            \
    do {                                                                       \
        if (const int e = (call)) {                                            \
            std::fprintf(stderr, "%s:%d: error %d\n", __FILE__, __LINE__, e);  \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)
