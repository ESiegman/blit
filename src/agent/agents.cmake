# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-de5ee6089cd3ae1b")
set(BLIT_AGENT_SHA256_x86_64 "04c0b68eac0a8413066d03bc9a0d0752c35f31093513611505b713664c0b1a87")
set(BLIT_AGENT_SHA256_aarch64 "368d9a3694c8336addf56e1fc1a747e055eaaac7562748e483d130ea424cfeda")
set(BLIT_AGENT_SHA256_armv7 "bfd7573974dca664e08f1f3a5573075b7356d48cc738e8abf9844d2206cac196")
set(BLIT_AGENT_SHA256_riscv64 "f083d9e7597ab950f97117727bbc1f94b14390bab8f133ad1d3cdb8f4f4c8a58")
set(BLIT_AGENT_SHA256_windows "0b85d5d483da90fbbf33a371a80cd0cfd156b1ab55b3e713bbdefcfc5dd4a217")
