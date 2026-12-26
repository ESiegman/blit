# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-3a7b2c9b7de43023")
set(BLIT_AGENT_SHA256_x86_64 "594b3495e068f3be5fcfeb477d9bd4e9ebe6977c7379408cf7a2604e7ca554e3")
set(BLIT_AGENT_SHA256_aarch64 "9c9b627f6d4dd0ebd95401c60edfd7f89da131c799933d3e2a779b46ac55da3b")
set(BLIT_AGENT_SHA256_armv7 "8fdf2b7a306f0754f501cb8fcce6952d919d526089be5edbdae585d83e481a5b")
set(BLIT_AGENT_SHA256_riscv64 "c77fbebc5ecf726260ac122d540c8fc67430cac281e9267fa2a608664047b98a")
set(BLIT_AGENT_SHA256_windows "a4bb69d47d92fde36ec9634bf7a6e2acb806b189d093fcf66d0fcbd40b2f11d9")
set(BLIT_AGENT_SHA256_darwin_arm64 "98881aa20245cf9582ef17cec6695985f491adf9a7930bf553969628c5c0ac63")
set(BLIT_AGENT_SHA256_darwin_x86_64 "ead3a55e55b1abdbd5f50f04eec84393119fafc897c9cbdfe911685fbf0155d1")
