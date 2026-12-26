# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-28efa481aa9f3b43")
set(BLIT_AGENT_SHA256_x86_64 "474802fe74ae9c736802e3354e829575934648b5eb59ebfcc96c0f143fe151a4")
set(BLIT_AGENT_SHA256_aarch64 "a70dc4aaa688f4c249a86a0e12aac55a0c361abc99c549a315ec5863f91ee980")
set(BLIT_AGENT_SHA256_armv7 "addc815a0d6199e43f136c6800a62b220cda6384e7d935d82b5daf28ee27d7a1")
set(BLIT_AGENT_SHA256_riscv64 "c4b4bad36c7cdf8250d424939b171cf1159388da5ec3f74caee2df4a58364c0e")
set(BLIT_AGENT_SHA256_windows "2789db08a6d6f181472592de815b728c6debb52390d7e02274df73bab62ac8f6")
set(BLIT_AGENT_SHA256_darwin_arm64 "4dc116a1c36428d020217fefd3003ecfa4e401c390fc10b1eaeee0bca97da989")
set(BLIT_AGENT_SHA256_darwin_x86_64 "8bf5655640f22abd35028a96344fb048a62a7cc39d3b6b998ddf5e60f2f08b84")
