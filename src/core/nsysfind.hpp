#pragma once
// The sh lines that find Nsight Systems' nsys on a machine, on the PATH or
// where NVIDIA's packages put it: $nsys, empty where there is none.

namespace blit {

inline constexpr const char* kFindNsys = R"SH(nsys=
for p in "$(command -v nsys)" /usr/local/cuda/bin/nsys /opt/nvidia/nsight-systems/*/bin/nsys /opt/nvidia/nsight-systems-cli/*/bin/nsys; do
    if [ -n "$p" ] && [ -x "$p" ]; then nsys=$p; break; fi
done
)SH";

}  // namespace blit
