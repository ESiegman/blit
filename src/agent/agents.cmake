# The Linux agents blit carries (x86_64, aarch64, armv7, riscv64): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-PENDING")
set(BLIT_AGENT_SHA256_x86_64 "cc89b8840db2b610092034cabc2f9cb3c6a4b6484511449a220fce0353ee0a5f")
set(BLIT_AGENT_SHA256_aarch64 "c0f08d0d53daf9f17940c8ba7942f0f10a92f2a3ad4e722b6e38a3487fa7c9e3")
set(BLIT_AGENT_SHA256_armv7 "17593960d004c98190106ba6726bb92f973050273e0f661095ca41c0cc3e55ed")
set(BLIT_AGENT_SHA256_riscv64 "37fa79bc0514ec26c06ce784302813ec431d2bc876f8729a4aab63d84221f9a7")
