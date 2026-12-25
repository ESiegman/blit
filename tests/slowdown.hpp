#pragma once
// How many times longer a test's limits on time are: 1, but 10 in a build
// that checks itself as it runs (BLIT_SANITIZE, BLIT_TSAN: 5 to 15 times
// slower), as the driven suites' and blit's own (tests/drive/drive.py,
// drive_slowdown in src/app/appbench.cpp). The check is then still that the
// work ends in a time that does not run away with its size.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
inline constexpr int kSlowdown = 10;
#else
inline constexpr int kSlowdown = 1;
#endif
