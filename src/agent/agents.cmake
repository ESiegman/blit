# The Linux agents blit carries (x86_64, aarch64, armv7, riscv64): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-c949656b11cf2bcd")
set(BLIT_AGENT_SHA256_x86_64 "bb53dc9a12ac4fcdfe3250f26f6ebf72805c371f11df83ac35b5e80d9c604a83")
set(BLIT_AGENT_SHA256_aarch64 "00d2a77c8be4fb8417eb1ed653969f754c3a9e199b6747c71ad8ceb451fefc01")
set(BLIT_AGENT_SHA256_armv7 "6e9b58aea6f501a932d8b821fc4849d42437ec7ca99fd70ddb5e0bd9d895850e")
set(BLIT_AGENT_SHA256_riscv64 "f0092210a324546ec2a804727d7fd4e20360438b006626b8478759b8403455d2")
