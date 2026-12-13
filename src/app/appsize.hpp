#pragma once
// "Show where the bytes are" and "Compare the sizes with an earlier
// build…" (appsize.cpp): the sizes' tree of the board's ELF and its
// treemap, a feature of its own, through AppCore.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

class SizeFeature {
public:
    explicit SizeFeature(AppCore& core) : core_(core) {}
    void open(const std::string& before = {});
    void compare_pick();
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    std::string treemap_dump();
    bool symbol(const std::string& raw, const std::string& nice, std::string* place, std::string* why, std::string* region);

private:
    struct SizeUi;
    void read_elf(const std::string& elf, const std::string& map, const std::string& before, const std::string& keep_in);
    void fill(i64 at);
    void paint();
    AppCore& core_;
    std::shared_ptr<SizeUi> sizeui_;
};

}  // namespace blit
