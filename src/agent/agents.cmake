# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-4ad7a16b6f714ec8")
set(BLIT_AGENT_SHA256_x86_64 "f70108ac2eb0efe06363fc7e243bd719c919e3d66a304295df8dabc75122a7f8")
set(BLIT_AGENT_SHA256_aarch64 "4215e0228fd5a85d209054ece538089a8133a76aa284b6a5dd6af221d0bbaed5")
set(BLIT_AGENT_SHA256_armv7 "57df41d8d527cd03e28a35e4bf22946c57df7339a497a022590a20fb40d50576")
set(BLIT_AGENT_SHA256_riscv64 "02df73f312f6cdfd5e50a4e6aeb66945f0e04c993d14eb8a89c53d93c39b21e7")
set(BLIT_AGENT_SHA256_windows "70ed5df2ba52aa6d3d62e7f33958a2957ab1cf468682e55fe0d12948a19bfb3c")
set(BLIT_AGENT_SHA256_darwin_arm64 "fbfe800357fd1629af64df17ad923d3e3bb52479da2c2d627fc1b255a8063e0e")
set(BLIT_AGENT_SHA256_darwin_x86_64 "a182cf604edd3fb65645d277907d9d012ac9ac3d0ffc6682a3c2e9a84a7ca76a")
