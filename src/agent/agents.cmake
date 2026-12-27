# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-68d90fd0167a1b6d")
set(BLIT_AGENT_SHA256_x86_64 "fda6904d230690c725577bd4df0ac10dd2328ce2082104ac6e2130711f41f227")
set(BLIT_AGENT_SHA256_aarch64 "3e0206bdc428ae97797a66d7c4e5006467cc2d0009a4c66ec98a3424b06cc533")
set(BLIT_AGENT_SHA256_armv7 "cfe34be13f5629b338f8a22053357c37e2563a76d1e868e44dc42b692e93bfa9")
set(BLIT_AGENT_SHA256_riscv64 "15c4b5595664d9617280553e031a2399ae5508929d8ebb888369d453f1795f86")
set(BLIT_AGENT_SHA256_windows "373a4b6a7834b02199d8c29669964b0f4af317b6877c1e28df73f177d09407ff")
set(BLIT_AGENT_SHA256_darwin_arm64 "5046f273807a96e097ae975e69ad5d47bf3bddcce06db412ec0e4383bc9f4fde")
set(BLIT_AGENT_SHA256_darwin_x86_64 "e96a9f1259a3ebde94ae9244b20a50ea975ad0d5ceb7bee9ae4333f54bb09ac2")
