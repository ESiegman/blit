// Two threads that take the same two locks in opposite orders, one after the
// other: they cannot deadlock here, and could where they ran at once.
#include <cstdio>
#include <mutex>
#include <thread>

std::mutex accounts, journal;
int entries = 0;

void pay() {
    std::lock_guard<std::mutex> a(accounts);
    std::lock_guard<std::mutex> j(journal);
    ++entries;
}

void audit() {
    std::lock_guard<std::mutex> j(journal);
    std::lock_guard<std::mutex> a(accounts);
    ++entries;
}

int main() {
    std::thread(pay).join();
    std::thread(audit).join();
    std::printf("%d entries\n", entries);
    return 0;
}
