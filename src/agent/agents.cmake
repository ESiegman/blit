# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-eddf13821cee51cf")
set(BLIT_AGENT_SHA256_x86_64 "9314b1721d7a44e57b4f324292d19fd288bcecc0cf8956719a528f1bac868835")
set(BLIT_AGENT_SHA256_aarch64 "784ef61800d54c0378df900b429ac10614d869317719d1d6082becbd10afda05")
set(BLIT_AGENT_SHA256_armv7 "0cc6f439c23a5a1a2f006db7e575d9f6dde9fcd2a978955e0f774652b734151a")
set(BLIT_AGENT_SHA256_riscv64 "d94d68a4fd9cc97606291b881b3e3feba21ea49f166f108059fb6763dbde7d00")
set(BLIT_AGENT_SHA256_windows "2f4b2d6ed092e2757a77aeae5626f852f7c6e1cae65c704753447d3ca32657e3")
set(BLIT_AGENT_SHA256_darwin_arm64 "29c80544d93d44b89aad2761c4c8af32a616fd861e92e558d04d47104eafc58c")
set(BLIT_AGENT_SHA256_darwin_x86_64 "1348edb1934d220af66058fd94567191097cff6b4ca55ddbc3496c61303059c3")
