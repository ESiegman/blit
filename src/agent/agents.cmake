# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-21a41e957936e181")
set(BLIT_AGENT_SHA256_x86_64 "2d3f03173876cb402070cb558d94aa3c8d13a441fa506fc81d574199a1c3b628")
set(BLIT_AGENT_SHA256_aarch64 "bc67220144031276662d663b243427142d23f7639a31ed108a3ff644804c9e8d")
set(BLIT_AGENT_SHA256_armv7 "04af922a0fc8ca6a3772abd99047d09839250318e31acffecd9a6a7335dc748a")
set(BLIT_AGENT_SHA256_riscv64 "6bea145dbb4a184e4fe91f7bcafb6636663aef969561fb67572ca41ec9524190")
set(BLIT_AGENT_SHA256_windows "cbdbe0d3cfe9805123fde94794b16eb196e3fd13ff48538b209d511c7092352d")
set(BLIT_AGENT_SHA256_darwin_arm64 "c11ff35c9492c6f52f85b80d23bd20610d69f4b38dec7124ef49d049269f0141")
set(BLIT_AGENT_SHA256_darwin_x86_64 "657fe5d9c6482b382508a6b7226e169cf0ba7bf3194b40b39072ac1694c637f1")
