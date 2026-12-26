# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-81606da2d8a18c2d")
set(BLIT_AGENT_SHA256_x86_64 "9818e6e0efb5b9cc84d5141f08a8bc9f1ea6538c1a21bde2c1c3d099c8260522")
set(BLIT_AGENT_SHA256_aarch64 "ee1a916cf1f0cfe4e93ce71c78a0bbae347db30aad8e3362e26bf06e276954e9")
set(BLIT_AGENT_SHA256_armv7 "64d0427b8021fa98f29df6cceff7f03da5effb6ee49c6397953fc3129abd533a")
set(BLIT_AGENT_SHA256_riscv64 "509b9360e6db15c9b3a4e8515d592d42032c1eb0d277f3348a4e4336b9783f36")
set(BLIT_AGENT_SHA256_windows "a01ab04e5272a180f22b5d19bf28afdedaac1f8c6de4bf1783b8e1a37f7aed97")
set(BLIT_AGENT_SHA256_darwin_arm64 "62581ff35ef880934591db9d849c414e0f704249e2db8227c18926d8dda83d23")
set(BLIT_AGENT_SHA256_darwin_x86_64 "8069efc83fe515b216aab377facc0b87ba70ec91fb4eefe842f104dc323e406e")
