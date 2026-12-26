# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-0aecb8618afba716")
set(BLIT_AGENT_SHA256_x86_64 "8f3432b810d733f33a832c7256042ec76a33fd00bbd036357b4a1b3987898524")
set(BLIT_AGENT_SHA256_aarch64 "ebca43a1f66d00c329cfc9cf243c8cd5d75954ff80806dd7f250f6e8312b37b3")
set(BLIT_AGENT_SHA256_armv7 "9cc4064dca592de9af8568a32c76f12fb15a83ca69cffd691488d4ff4adb7f92")
set(BLIT_AGENT_SHA256_riscv64 "bc5a1ba04f034356b06432e4d219fe3bb00735e0e5bceca2d7419f128644c91f")
set(BLIT_AGENT_SHA256_windows "bf094e80fa952d1a2a72fa2acc1a4182470ac3f7e6cd8d878482ea516e0b8852")
set(BLIT_AGENT_SHA256_darwin_arm64 "fea6eaf6379327282dd722d4bae2bb4c811831a6c281b1bdc2267e9d01025e29")
set(BLIT_AGENT_SHA256_darwin_x86_64 "73172d22e3f5397aa8d5e440a35c3033b4261d21ec9e217342c8d09b4722b0d1")
