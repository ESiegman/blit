# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-cfa3dfc37ee5b854")
set(BLIT_AGENT_SHA256_x86_64 "142a53daa4a61a88dc5c74a36e0527c2deb9b73e42085867d151bf841f589be1")
set(BLIT_AGENT_SHA256_aarch64 "a16001456a62ffaf344453325d3f6847481d5c1c1c0283d02c092e0b086d47fb")
set(BLIT_AGENT_SHA256_armv7 "e58e3f31e85bd929df9e2b0961eee7f45758e94078709620849543740bf9bbee")
set(BLIT_AGENT_SHA256_riscv64 "f3b311e0e5a4e67ef6bdd0250ed5d397b4770a5e920daeca8ec3c5e2c4ccaab0")
set(BLIT_AGENT_SHA256_windows "c2fe229092172993f216d686c44d965a9936c00399b791f538d45eacdaf34281")
