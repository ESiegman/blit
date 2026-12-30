# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-91d28980badccb79")
set(BLIT_AGENT_SHA256_x86_64 "a01fbe71db6bd724f474ebd617de4dbdd6e257f9f311ae32caf905ff2ddd60d0")
set(BLIT_AGENT_SHA256_aarch64 "7f472268ae770985faa5b97e491fe58b8edbefea370ca012dbf7bfec28c864d2")
set(BLIT_AGENT_SHA256_armv7 "d8a4c6c432e74eaffd38d4378932ede8bdc12db1a6d30751eb5076c55e448740")
set(BLIT_AGENT_SHA256_riscv64 "cda0f29674f836992ff0f61ed0697b0b48c99baf5e8fff17c31629e04f414a1f")
set(BLIT_AGENT_SHA256_windows "e4d7624b275ec60f18dd0cdc8f26c23626fd35fc021d832cecf4f21f1679bd41")
set(BLIT_AGENT_SHA256_darwin_arm64 "cc34a906982c2a770ff741e61d13bf77aa74ddc814a12a7c81c13a52574df106")
set(BLIT_AGENT_SHA256_darwin_x86_64 "0b3c7dd072c8eb84d289867fbd32b3e681cb5e891533ce28347bad041d60fae8")
