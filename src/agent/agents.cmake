# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-a75393fc12e3f84c")
set(BLIT_AGENT_SHA256_x86_64 "0b1e6665ce7513143dfe26cc594119a02737af3c9d285e4f74321d589bd461db")
set(BLIT_AGENT_SHA256_aarch64 "a2dda342083caadf0424a3f88ea5131ab9b69677848faa185988421a0ce16009")
set(BLIT_AGENT_SHA256_armv7 "35818feec7219d70ac72e92930df5e45ca026f12d4e00622af4f5fbbe40c8428")
set(BLIT_AGENT_SHA256_riscv64 "d49db3907b00f7f724e17b1642fece6a837dd3414df4d9b8ce3ad55b1e328c92")
set(BLIT_AGENT_SHA256_windows "59b0de2d8d2c7e20a0951897ac62e00d895cd94f80525aeba52a5ef64404ecb4")
set(BLIT_AGENT_SHA256_darwin_arm64 "b27a1167a88fc3b57a6fdb23776b821e1efaebe86e6929430224814d97bde8c8")
set(BLIT_AGENT_SHA256_darwin_x86_64 "565442d2d0eeea25e0b036211a8f9b8f7d0336bc0db7cd12af122592015c38c4")
