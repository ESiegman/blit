#pragma once
// GNU Octave in MATLAB's place, where no MATLAB is installed (or a project
// asks for Octave): the functions blit writes for it, beside MATLAB's own
// (matlabsession.hpp, appplots.cpp), and how it is started. They answer the
// same questions with the same marks, so that what blit shows of a MATLAB
// (the command window, the workspace, a %% section's run, figures, the
// debugger) is the same code for both.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct OctaveHelper {
    std::string_view name;  // the file's, in the helpers' folder ("live/pause.m")
    std::string_view text;
};

//   blit_run       a run's statement (BLIT_STATEMENT), as `matlab -batch` runs one
//   blit_prepare   what a script needs first in Octave: its own functions
//                  made (MATLAB lets them come after the code that calls
//                  them), the installed packages its functions are in loaded
//   blit_session   the session kept at its prompt (matlabsession.cpp's, in Octave's words)
//   blit_figures   the figures a run leaves, and with 'live' those it is drawing
//   blit_picture   one figure as a picture, with its title, axes and data
//   live/drawnow, live/pause   Octave's own, and the figures drawn into the
//                  Plots tab as the program goes (Octave has no timers)
const std::vector<OctaveHelper>& octave_helpers();

// The helpers written into a folder (blit's cache's matlab/octave), where they differ.
bool octave_helpers_write(const std::string& dir, std::string* err);

// Octave started at its prompt as blit's session: the program and its
// arguments, its helpers in `helpers`, its session's files in `folder`.
std::vector<std::string> octave_session_argv(const std::string& program, const std::string& helpers, const std::string& folder, long owner);

}  // namespace blit
