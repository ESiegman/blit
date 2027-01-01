# The agents blit carries for Linux (x86_64, aarch64, armv7, riscv64) and
# Windows (one, for x86_64, that runs on arm64 too) and for Macs (arm64 and
# x86_64, from the first release made with them on): built by
# src/agent/build.sh, published by src/agent/publish.sh (the agents
# workflow, on main) as the assets of a GitHub release named for the hash
# of the sources they were built from (src/agent/check.sh --hash), and
# fetched at configure time by cmake/agents.cmake, each checked against its
# SHA-256 here. publish.sh prints this file for a new tag; the agents
# workflow pushes a branch with it, for a pull request.
set(BLIT_AGENTS_TAG "agents-ba29997f00c44435")
set(BLIT_AGENT_SHA256_x86_64 "ab013f8e3e49592ca25ca196f6a08e7e1b0266d269b95efd308c2757f851382a")
set(BLIT_AGENT_SHA256_aarch64 "235e2c71f14ed01d3ed53bf2b766e7795ed248314a14f8cff1461fb7c554611f")
set(BLIT_AGENT_SHA256_armv7 "b48a834c900244d75abe13141a77e93d6fe99bf85213a7ad975e2dd9efc3dfd5")
set(BLIT_AGENT_SHA256_riscv64 "7d9f934d075a7dcdd8d6f8498e9d69188ea2dcd4811e70a69a23891a9a977407")
set(BLIT_AGENT_SHA256_windows "0ed27dbd2e1151a6e201e650e577b0cb2c96199d0b34583386a11b53748297e4")
set(BLIT_AGENT_SHA256_darwin_arm64 "c34ce302bd6b4c18846f43eef88bf03ecee8054bfc44facab8373d84fc4da388")
set(BLIT_AGENT_SHA256_darwin_x86_64 "912277e3d31150b44f7a1a7961af79d96d2e98863d4ebed106d4d46669008e33")
