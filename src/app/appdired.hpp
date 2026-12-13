#pragma once
// "Edit the folder as text" (appdired.cpp, over dired.hpp): a folder's
// entries a line each in a tab, saving it doing what the edit asks (renames,
// moves, the Trash, new files and folders), once asked: a feature of its
// own, through AppCore.
#include <SDL3/SDL_events.h>

#include <atomic>
#include <memory>
#include <string>

#include "appcore.hpp"

namespace blit {

struct LspWorkspaceEdit;

class DiredFeature {
public:
    explicit DiredFeature(AppCore& core) : core_(core) {}
    void here();                               // the folder of the file in front (or the one worked in)
    void open(const std::string& dir);         // a folder's tab (the one on it brought to the front)
    void read(Doc& d);                         // the folder read again: its text takes the tab's place
    bool apply(Doc& d);                        // saving its tab: what the edit asks, asked about and done
    bool key(const SDL_KeyboardEvent& k);      // Enter on a line: the file or folder opened
    void forget(const Doc& d);                 // (the tab going)
    bool busy() const { return busy_.load() > 0; }  // folders being read or changed

private:
    void py_offer_imports(std::shared_ptr<LspWorkspaceEdit> edit);

    AppCore& core_;
    std::atomic<int> busy_{0};
};

}  // namespace blit
