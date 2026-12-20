# The Linux agents blit carries (x86_64, aarch64, armv7, riscv64): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-bc6643aaeefbdb14")
set(BLIT_AGENT_SHA256_x86_64 "62a663a5795b165a85d651bdb5bd70cd4499f40dc81d85d106e518a379c7006d")
set(BLIT_AGENT_SHA256_aarch64 "af1dc7a46ad2bcea581f9b826b1aeed01b4750b49746dfef5d3dbe45d6a4684d")
set(BLIT_AGENT_SHA256_armv7 "960c2b15f3c181a3c554f0862767d1385dcf8de0890d71759489e2a5496d0ff9")
set(BLIT_AGENT_SHA256_riscv64 "17ff0fabe95e56c2cac3deed5bf5cba9d626ab468bf858a639eff061be2650f1")
