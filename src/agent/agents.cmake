# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow opens a pull request with it.
set(BLIT_AGENTS_TAG "agents-788555883b4ab39c")
set(BLIT_AGENT_SHA256_x86_64 "4628bcbbeafb41eae2cb02aee0d51071713ca6998df4d3cf52eaf24048bac89e")
set(BLIT_AGENT_SHA256_aarch64 "870e5e86f30ec6932bee7b2873d52ee71109c927afe08f720d95eac895384db8")
set(BLIT_AGENT_SHA256_armv7 "f3b24770286e6004903a7bbbddf12a073e22908d332c502f7621bedcfd36a66f")
set(BLIT_AGENT_SHA256_riscv64 "fa6e1e4a8ae771f5ed2e2f5e532a436ff96b79771cd114a1312513d09c6db121")
set(BLIT_AGENT_SHA256_windows "2fa6862bee297e24fcb847b66a5a110eccb078ef797c865d2f641a8d43894f94")
set(BLIT_AGENT_SHA256_darwin_arm64 "8ac1b9816c5fac591e3a762c309694ff43bd163e4052ee375d3560af59b738f8")
set(BLIT_AGENT_SHA256_darwin_x86_64 "8af87c98b9c41b15fe085a33d7daf55914e08d62469d3690d2fe7574fe4c2f86")
