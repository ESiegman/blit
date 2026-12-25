/* How a value is said in a C cell (nativekernel.hpp). `kind`: the value's,
   as __builtin_classify_type has it. */
#include <stdarg.h>
#include <stdio.h>

#define BLIT_SAY(name, type) static inline __attribute__((unused)) void name(int kind __attribute__((unused)), type v)
BLIT_SAY(blit_say_bool, _Bool) { fputs(v ? "true" : "false", stdout); }
BLIT_SAY(blit_say_char, char) { printf("'%c'", v); }
BLIT_SAY(blit_say_int, long long) { printf("%lld", v); }
BLIT_SAY(blit_say_unsigned, unsigned long long) { printf("%llu", v); }
BLIT_SAY(blit_say_double, double) { printf("%g", v); }
BLIT_SAY(blit_say_long_double, long double) { printf("%Lg", v); }
BLIT_SAY(blit_say_text, const char*) { fputs(v ? v : "NULL", stdout); }
static __attribute__((unused)) void blit_say_other(int kind, ...) {
    va_list all;
    va_start(all, kind);
    if (kind == __builtin_classify_type((void*)0)) {
        void* const p = va_arg(all, void*);
        if (p) printf("%p", p);
        else fputs("NULL", stdout);
    } else {
        fputs("{\xE2\x80\xA6}", stdout);
    }
    va_end(all);
}
#define blit_say(x)                                                                                                                               \
    _Generic((x), _Bool: blit_say_bool, char: blit_say_char, signed char: blit_say_int, short: blit_say_int, int: blit_say_int, long: blit_say_int, \
             long long: blit_say_int, unsigned char: blit_say_unsigned, unsigned short: blit_say_unsigned, unsigned: blit_say_unsigned,             \
             unsigned long: blit_say_unsigned, unsigned long long: blit_say_unsigned, float: blit_say_double, double: blit_say_double,              \
             long double: blit_say_long_double, char*: blit_say_text, const char*: blit_say_text, default: blit_say_other)(__builtin_classify_type(x), (x))
#define blit_show(x) (blit_say(x), (void)putchar('\n'))
