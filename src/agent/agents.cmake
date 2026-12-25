# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-c480c19cee210864")
set(BLIT_AGENT_SHA256_x86_64 "a7a5ba0331cc8f124c24c702e10699451d51ceff2f0ab7bd2cfaa3eafe839630")
set(BLIT_AGENT_SHA256_aarch64 "41a0631eb6421cdfea9054d3aa5f221238df20884e2d7ae6e2a57db412b99f78")
set(BLIT_AGENT_SHA256_armv7 "fad51113857afaa19e90022ab902a2b7b80fa096a926eb9c3f1d69f1efd551a6")
set(BLIT_AGENT_SHA256_riscv64 "d699a6df40a135a369bbbdc3c7b9ac2b626c13e93a764b480e1be751313f1b4a")
set(BLIT_AGENT_SHA256_windows "e165113d8b01eceed6e30ea25c50036d4c10d7f2d6d939de82031d97fc415580")
