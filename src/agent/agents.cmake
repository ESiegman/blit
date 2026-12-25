# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-43d8383fb098b4a2")
set(BLIT_AGENT_SHA256_x86_64 "e0eb916f06f69a1678e1d79b567623bee8891e25ceebba00a9ca7b7a5bcbec39")
set(BLIT_AGENT_SHA256_aarch64 "995a402a4df3aad05b18fd6e6dbf815d6c4bd9abd82b9864a86686dffd20f11b")
set(BLIT_AGENT_SHA256_armv7 "6642261e5769c6786ed1c6f9573abacef284816af83c195881a1e2bb825b12fb")
set(BLIT_AGENT_SHA256_riscv64 "68c2027d4b15d96656b61e6cdacd091b6245ad97abbac2da8d51683528c7ac15")
set(BLIT_AGENT_SHA256_windows "1584c6168586ab0df0a3b00659221616b5b4cabd1db021ed6941f5844edd344e")
