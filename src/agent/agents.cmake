# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-6d02477b4dedcf2e")
set(BLIT_AGENT_SHA256_x86_64 "4929c3342ffb3d7de32b8b77df53b0489c645f136c241b4e47e675d42f654bd2")
set(BLIT_AGENT_SHA256_aarch64 "7cc5072596a8fe6b308c05b7f996be91e892f29fc7b3e7179a605b848ed2725e")
set(BLIT_AGENT_SHA256_armv7 "9b2bc4d2473847dad2b44f9b14015883c5bd6e0fef4f9edf7a9ff85be2d896f5")
set(BLIT_AGENT_SHA256_riscv64 "e7c6bb8a844dfbf62b41e46157d99ab90159f135e1c719d4e50262c65e5126d7")
set(BLIT_AGENT_SHA256_windows "b4325cd544b6fe88bce4535be7cfc014509128452563b15a5a0ddd53a52dd89c")
set(BLIT_AGENT_SHA256_darwin_arm64 "9d7bca3e9f4d785377c1aebaf9b58bc652c1c3adfd4dc75dbf674f71c2ab9ed7")
set(BLIT_AGENT_SHA256_darwin_x86_64 "5ac0093598b9c2e59202f5a329e785b104c16f2ca0359f120f6bacbaa07cdb01")
