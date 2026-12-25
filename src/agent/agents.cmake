# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-369b15b26a8ac923")
set(BLIT_AGENT_SHA256_x86_64 "396da4d263ae8b977ba2ee8aa8bb5b469fcd1bc196ffa83392b7694d8e87dd21")
set(BLIT_AGENT_SHA256_aarch64 "de4126446503476b3d9c73d77603839cbd734c05463a84dbd125e42ade359f4e")
set(BLIT_AGENT_SHA256_armv7 "ef7054d0dfde9e60e5d9c187b4722d7cc68e7b8eaeb8a3b8bf147a8ec0962ba3")
set(BLIT_AGENT_SHA256_riscv64 "751916e87262fc67b4236f50df5a57675410be7b3834483059602896fbc0c666")
set(BLIT_AGENT_SHA256_windows "f913443f081d5e2b9eb6d46ce5aeb6dc7372316d2f376b7d79e8f8ae256b6069")
set(BLIT_AGENT_SHA256_darwin_arm64 "4796275c2a089bc7e8f84a7efdf913587c55b49e459c169b5c26a3004ae66a41")
set(BLIT_AGENT_SHA256_darwin_x86_64 "8a0d149f6fddcf2d5f5d5603c360308a64e2a636835329705cb3d9e0d8fcb153")
