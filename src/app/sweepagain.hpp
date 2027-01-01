#pragma once
// A sweep of Recent runs started once more: by who has both the runs and the
// sweeps (appbuild.cpp), done where the sweeps are (appgpukit.cpp).
#include <string>

namespace blit {

class AsmFeature;
struct FeedRun;

// Why it could not be read ("": it is started, or the sweeps say themselves why not).
std::string sweep_again(AsmFeature& to, const FeedRun& r);

}  // namespace blit
