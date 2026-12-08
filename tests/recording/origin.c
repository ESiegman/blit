// A program for the recording tests (tests/drive/recording.py): values
// written in a loop, and no library calls (gdb's record goes through them
// slowly, and not through every instruction a C library uses).
static int scale(int x)
{
    return 3 * x;
}

int main(void)
{
    int total = 0;
    int last = 0;
    for (int i = 1; i <= 4; ++i) {
        last = scale(i);
        total += last;
    }
    return total == 30 ? 0 : 1;
}
