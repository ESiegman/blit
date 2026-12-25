# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-65ade6247cd61fcc")
set(BLIT_AGENT_SHA256_x86_64 "adda0559c8276a3d9ada2370e8dfa20b27416b16de38ffd33ad0543e89bdf5ad")
set(BLIT_AGENT_SHA256_aarch64 "043e5def832bcdeda7e6ee6f6c0f4d479a353061fabc9d7db2d00b36edb5bbdf")
set(BLIT_AGENT_SHA256_armv7 "bd54947df0d1c41175b2f9163ec082945a74d3efc6b823a017cfb7842bb9b24c")
set(BLIT_AGENT_SHA256_riscv64 "ac3f27b9fcbb895ebf2cd5e7f6db4edd32e4dfb18feed915fc3c9ffc24924747")
set(BLIT_AGENT_SHA256_windows "e798e8a97fca51c26806b6e61be026be4e159542b62533959ded8346a9f78d94")
