# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow pushes a branch with it, for a pull request.
set(BLIT_AGENTS_TAG "agents-7b90b5bc528ae465")
set(BLIT_AGENT_SHA256_x86_64 "6dd8e8ca4c5a358ca87ddea9f33e6e5b24a0aaf615bd08c6c24ebd23d796c9c8")
set(BLIT_AGENT_SHA256_aarch64 "8f58dd71d369a7977217070660f0c4bceb6f8abd59dff81bbcf533cf2a590139")
set(BLIT_AGENT_SHA256_armv7 "a079099558012721e80a7e59fbe37d68fb95d40b3081cd61d1d8adc8840dac66")
set(BLIT_AGENT_SHA256_riscv64 "4b47961544c3926da10dd5434c5d9ea6f079968f4f688bad43a4bddd88a0d17d")
set(BLIT_AGENT_SHA256_windows "0038b784d067cced1fcc0bb4ca7e54b7c33e99587cab3fa3425bafa35875faa7")
set(BLIT_AGENT_SHA256_darwin_arm64 "6d3729f3aa2c745f5d0845b9d764ed66dfdcc214b2a668d739b5a260e60bcb98")
set(BLIT_AGENT_SHA256_darwin_x86_64 "031572133621b5e11b05d497ee16f317261e43d0a129c51fbb744a88c38d2719")
