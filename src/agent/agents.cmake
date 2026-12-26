# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-1cc4d4ea89be7201")
set(BLIT_AGENT_SHA256_x86_64 "f0f9f0d3b2ff138e571a866e7ba58da6f5e9e3a7bdcf96d1fda665269a92f2c6")
set(BLIT_AGENT_SHA256_aarch64 "43c18c23b73233ffbabde1151ee32a7b66eff40204010223bfefb9d7391f4820")
set(BLIT_AGENT_SHA256_armv7 "eec461e9dc294f7839902055ffe22529aed2af70d5edffd4cc79dc97784a6b5c")
set(BLIT_AGENT_SHA256_riscv64 "b32ad98f0f1880da5e7e6302bdd5ce0b8e96081d57eb16127ca04a3028864ead")
set(BLIT_AGENT_SHA256_windows "3f38255ce4fb1b25630a0fd28e3b850b5ce85933eb4ef7c91da185f848a13735")
set(BLIT_AGENT_SHA256_darwin_arm64 "adcfa82fa11a7a2d07a7122da019d37d550f06f51032e3db408af52047a596ac")
set(BLIT_AGENT_SHA256_darwin_x86_64 "885a6e7dd1b0c03785e0cff6af11f587fb97c297d9e9efb28e6c14918c82a4b0")
