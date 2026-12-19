# The Linux agents blit carries (x86_64, aarch64, armv7, riscv64): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-de73b6a9f6ad6fdc")
set(BLIT_AGENT_SHA256_x86_64 "4e67a5f12bc891e56dbfdf9fcf4b645342e30d93687b3430a1f337cded515171")
set(BLIT_AGENT_SHA256_aarch64 "c3193fdf637ae8cab517cdca9d75aa33d8a5007a9c3461f5cbb7a72be45d9f07")
set(BLIT_AGENT_SHA256_armv7 "1b324a2e540c6b1a86a8c28bff113be964fd0147b8fcd109b8e5b3fec9471a09")
set(BLIT_AGENT_SHA256_riscv64 "7d29c45e4748d94e4a82befecce18695dc774123d6fa83f7d5e7f10cf1576310")
