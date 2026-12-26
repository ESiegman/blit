# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-51f6867f63500fd8")
set(BLIT_AGENT_SHA256_x86_64 "5c8647f246ebe3cd264895348556f34b0fca1e1e7c28e23faa517b65ad968a50")
set(BLIT_AGENT_SHA256_aarch64 "c8bfe0d5f6a4b2facc1867d4def2d9a55c8ce6fad061252bbd3e29384b651f6a")
set(BLIT_AGENT_SHA256_armv7 "c252d23a31aa126765ed996e778e0bd4af28edb4fc8096273cfbd98808486efe")
set(BLIT_AGENT_SHA256_riscv64 "e156ef5c0ca406a3e270ddb7797dd9b2a25c09c2efd39a6f33c62fbcba2351da")
set(BLIT_AGENT_SHA256_windows "45ad52c2a16fe3e1bb2c5072ce99dcf9a53a9a3554b40c48f2fcff2c4088076b")
set(BLIT_AGENT_SHA256_darwin_arm64 "e08f32c1f4d434400eb1eb890d8194855f1534a59ef8a2691124086cebb0e00d")
set(BLIT_AGENT_SHA256_darwin_x86_64 "50d86d1b483f298cf4c29adbfc4c76ec114371dba1bedc44c86fe22299f5bb14")
