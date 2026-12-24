#pragma once
// "Insert a symbol by name…" (appsymbols.cpp, over symbolnames.hpp): a
// feature of its own, through the parts of AppCore it takes.
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "status.hpp"

namespace blit {

enum class SymbolSet : u8;
struct Symbol;

class SymbolsFeature {
public:
    SymbolsFeature(BufferAccess& docs, FrameAccess& frame, InputAccess& input, Status& status) : docs_(docs), frame_(frame), input_(input), status_(status) {}
    void pick(SymbolSet set);

private:
    void list(const std::string& typed);
    void insert(size_t row);

    BufferAccess& docs_;
    FrameAccess& frame_;
    InputAccess& input_;
    Status& status_;
    SymbolSet set_{};
    std::vector<const Symbol*> rows_;
    std::vector<const Symbol*> recent_;  // the last put in, the newest first
};

}  // namespace blit
