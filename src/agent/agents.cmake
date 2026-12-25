# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-3d450671cea02e0c")
set(BLIT_AGENT_SHA256_x86_64 "040a7c4ddab616c884a1100294620021afaf28ac9febd5de96441cbe6c3272a9")
set(BLIT_AGENT_SHA256_aarch64 "bb2041ae0d3f0cb3db282d9fd678e1db631fcbe5faa461c04fbc888baa6c6090")
set(BLIT_AGENT_SHA256_armv7 "baf8933f779cb2bd91e2576aa6203d3ec1becff0f1ad72113ee7e77d445a90a5")
set(BLIT_AGENT_SHA256_riscv64 "bbd58a9b5d0599187749413616a8405ef1c01045c77b5af6f0d929d755cbb192")
set(BLIT_AGENT_SHA256_windows "57c9cfb032c4b1700eff1825a6d245330fc11fb2f74942273d42f6927aa47caa")
