#pragma once
// MATLAB's App Designer apps (.mlapp) opened, their code changed, and
// written back. An app is a zip (as mlx.hpp's live scripts are) that keeps
// its code twice: matlab/document.xml has the whole class, which MATLAB
// runs; appdesigner/appModel.mat has, in its variable `code`, only what a
// person writes (their own properties and functions, each callback's body,
// the startup function's), from which App Designer writes the class again
// when it opens the app. So an edit goes into both. What App Designer writes
// itself (the components, createComponents, the functions' first lines) is
// what is left between those parts, and is not to be changed here.
//
// Read wrongly, an app would be damaged, so one is only editable when all of
// it is understood: the two copies say the same, and nothing in it is of a
// kind not known here. An app of a later MATLAB than those known is not
// edited either.
//
// Nothing here knows about windows or other machines: an app is its bytes.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// A run of whole lines the person writes: [a, b) in the text, its last line's
// newline not in it.
struct MlappPart {
    std::string name;    // the function's ("" the app's own properties and functions)
    u64 a = 0, b = 0;
    bool made = false;   // (the file has no line here: a blank one was put in, to type on)
};

struct MlappCode {
    std::string bytes;              // the file's
    std::string text;               // its class, lines ended by \n
    std::string class_name;
    std::string release;            // the MATLAB that saved it ("R2024b"; "" not said)
    std::vector<MlappPart> parts;   // in the order of the text
    std::string locked;             // why it cannot be edited here ("" it can)
};

// The newest MATLAB whose apps are known to be kept in this way.
inline constexpr std::string_view kMlappNewest = "R2026b";

// False, and why: it is no app, and has no code to show.
bool mlapp_read(std::string bytes, MlappCode* out, std::string* why);

// The app with its parts' text as given (as many as it has). What was not
// changed stays byte for byte, in the zip and in the model. False, and why:
// what was written there would not come back as it is.
bool mlapp_write(const MlappCode& app, const std::vector<std::string>& parts, std::string* out, std::string* why);

// The parts' places in a text as it is edited, and whether an edit leaves
// what is between them as it was.
class MlappPlaces {
public:
    // Reads `len` bytes of a text from a place on.
    using Read = std::function<std::string(u64 at, u64 len)>;
    void reset(const MlappCode& app);
    const std::vector<std::pair<u64, u64>>& parts() const { return parts_; }
    // The part a place is in (its ends too), or -1.
    int part_at(u64 at) const;
    // The places once [start, old_end) has become [start, new_end) in a text
    // of `size` bytes now, read by `read`. False: the edit changes what is
    // between them (the places stay as they were).
    bool moved(u64 start, u64 old_end, u64 new_end, u64 size, const Read& read, std::vector<std::pair<u64, u64>>* out) const;
    void set(std::vector<std::pair<u64, u64>> parts) { parts_ = std::move(parts); }

private:
    std::vector<std::pair<u64, u64>> parts_;
    std::vector<std::string> between_;  // before the first part, between each two, after the last
};

}  // namespace blit
