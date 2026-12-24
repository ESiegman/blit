#pragma once
// How long a Python program's imports take ("Time a Python import…",
// apppyenv.cpp): what `python -X importtime` prints read into a profile
// (profile.hpp), each module under the one that imported it, so that the
// Profile tab draws it as a flame graph. A file of it opens too ("Open a
// profile…", profread.hpp).
#include <string>
#include <string_view>

namespace blit {

struct Profile;

// The program (python -X importtime -c this TARGET FOLDER...): the module,
// or the .py file, imported with the folders first on its path (a file's
// own code run, but not as __main__); then it says, a line each with tabs
// between, "blit-module NAME FILE" for each module's file, and "blit-error
// WHY" if the import failed.
const char* importtime_script();

// Whether a text is what -X importtime prints.
bool is_importtime(std::string_view text);

// It read (with the script's own lines, where it has them). *failed: why the
// import stopped part way ("": it did not). What Python imports to start
// itself is under a frame of its own.
bool parse_importtime(std::string_view text, Profile* out, std::string* failed, std::string* why);

}  // namespace blit
