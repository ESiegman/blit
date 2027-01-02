# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow pushes a branch with it, for a pull request.
set(BLIT_AGENTS_TAG "agents-fbea5bc3e4b256e6")
set(BLIT_AGENT_SHA256_x86_64 "e4520e29ca25b0f374f7831a879f14ed3182144ea3242d9014aa8c1d915bc192")
set(BLIT_AGENT_SHA256_aarch64 "63557c846cb95ccc7080f38034f4e4747ad065a42d0e6fb32c872a936a725956")
set(BLIT_AGENT_SHA256_armv7 "95522498028a701e5b152e9544e33de3181d01f2c9885ca04b75b87bb104ceb9")
set(BLIT_AGENT_SHA256_riscv64 "fd7fecaf41c9e2d9067dea07bdc6d88feb8e8038838198201d5240118f01fba2")
set(BLIT_AGENT_SHA256_windows "bb0cba9c9d7e0e69f7ecb42ec0ee357424d881c05912d8767c9a121096c70ce2")
set(BLIT_AGENT_SHA256_darwin_arm64 "aab099b131d29c5315b382820032e944378522bba62598708ac68afb82fd3ae9")
set(BLIT_AGENT_SHA256_darwin_x86_64 "90cfab8bdc91e2d18940cea0804c3c1977c90611d68a6c7f3312101768e9cd1e")
