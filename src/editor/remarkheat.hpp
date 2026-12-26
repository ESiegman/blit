#pragma once
// Optimisation remarks by how hot the code they are of is: the weight a
// profile gives each source line, and from it what a remark weighs. A remark
// at a loop's first line is of the whole loop, so it weighs what the loop's
// lines do together; any other, what its own line does.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "buildscan.hpp"
#include "remarks.hpp"

namespace blit {

struct Profile;

// A profile's lines, each with its own weight (not what it called).
struct LineHeat {
    std::map<std::string, std::map<u32, u64>, std::less<>> files;  // (whole paths)
    u64 total = 0;
};
// (null: no profile, or one that knows no source lines.)
std::shared_ptr<const LineHeat> line_heat(const Profile* p);

class RemarkHeat {
public:
    // read: a source file's text, to find its loops in (false: it cannot be read).
    RemarkHeat(const LineHeat& heat, std::function<bool(const std::string& path, std::string* text)> read) : heat_(heat), read_(std::move(read)) {}
    u64 of(const std::string& path, u32 line);

private:
    struct File {
        const std::map<u32, u64>* lines = nullptr;  // (null: the profile has nothing in it)
        std::map<u32, u32> loops;                   // (a loop's first line: its last)
    };
    const LineHeat& heat_;
    std::function<bool(const std::string&, std::string*)> read_;
    std::unordered_map<std::string, File> files_;
};

// Problems that are remarks, each given its weight (BuildProblem::heat) and
// the share it is in its words, the heaviest first; the rest in the order
// they were in. A profile with nothing on any of their lines (another
// program's) leaves them as they were: by the count the compiler had of each, if it had a profile.
void remarks_by_heat(std::vector<BuildProblem>* found, const LineHeat* heat, const std::function<bool(const std::string&, std::string*)>& read);

// "34%", "3.4%", "0.2%"; "" for nothing.
std::string heat_share(u64 weight, u64 total);

}  // namespace blit
