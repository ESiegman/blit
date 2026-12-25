// MAT-file datetimes in a time zone (matfile.hpp): its rule after the last
// change the zone's file lists.
#include <cstdio>
#include <string>

#include "matfile.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%s]\n    got      [%s]\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const auto at = [](double s, const char* tz) { return mat_datetime_text(s * 1000, "yyyy-MM-dd HH:mm Z", tz); };
    if (at(1720000000, "America/New_York") != "2024-07-03 05:46 -0400") {
        std::printf("skipped: no time zones on this machine\n");
        return 0;
    }
    // (A file lists its changes to 2037 at most, or to the last rule's own
    // year: from there on it is the rule at its end that says.)
    check("winter, listed", at(1704100000, "America/New_York"), "2024-01-01 04:06 -0500");
    check("summer, after what is listed", at(2540000000, "America/New_York"), "2050-06-27 23:33 -0400");
    check("winter, after it", at(2525000000, "America/New_York"), "2050-01-05 07:53 -0500");
    check("a zone's, south", at(2525000000, "Australia/Sydney") + " " + at(2540000000, "Australia/Sydney"), "2050-01-05 23:53 +1100 2050-06-28 13:33 +1000");
    check("a zone without summer time", at(2540000000, "Asia/Tokyo"), "2050-06-28 12:33 +0900");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("matfile: all passed\n");
    return failed ? 1 : 0;
}
