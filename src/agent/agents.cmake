# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-2e47f7bd7b9bbe7b")
set(BLIT_AGENT_SHA256_x86_64 "8838fb0119e168861947c8b391653fc9980640bc903a8e64ed7056100ffed7e3")
set(BLIT_AGENT_SHA256_aarch64 "42a186c165737b4f214940dfb8b9b2accfb1d61a1ea4483aa645e69d0225cb43")
set(BLIT_AGENT_SHA256_armv7 "f9ff434d6fe885a9fe17f0fcc52082fce8eb7e34400bd43ed42fb9c2745ad354")
set(BLIT_AGENT_SHA256_riscv64 "79319d99bcc4710d1c3c0c5a7655339605f129c6a2fac74397875ad5fbee70a5")
set(BLIT_AGENT_SHA256_windows "d8e0fc288ad37b7423f72c826bdb0e9f6a6e8e70eca01bf8e85c6a401fd35acc")
set(BLIT_AGENT_SHA256_darwin_arm64 "492b246de24ff8e62e2d6f0945d6c0e403fa24c154a3c66996c66b08f1815976")
set(BLIT_AGENT_SHA256_darwin_x86_64 "97e1afa97661ece5e351f7d18f81d421ac488db0d445b77f2c3233531de513af")
