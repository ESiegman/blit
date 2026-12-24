# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-d0568dcd61a9d24e")
set(BLIT_AGENT_SHA256_x86_64 "b923c13444f0621c787a598029908b60a12c34fa39039935991e6daab8280011")
set(BLIT_AGENT_SHA256_aarch64 "7c0685f8c8fe9a547eec4318a3ef7f4ab6821ed2b68a97dd10258ec7e5ddc9d7")
set(BLIT_AGENT_SHA256_armv7 "2504b0aef38f68cbeb02f2c0f4045aeeac3bbe0c4546ba38c6d60017bcfdc592")
set(BLIT_AGENT_SHA256_riscv64 "75aa52602d285a78fbafb7b6e49ab43220b7551029c0f32ffaf6379fd3daa064")
