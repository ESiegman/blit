#pragma once
// WriteAccess: a file written for the user, whether under a name somebody
// typed (a "Save as") or one blit chose (a header made from a register map):
// the one question before it takes the place of a file that is there, which
// says so where blit did not write that one, and the write kept for "Undo
// the last change to files". A feature that writes a file the user has asked
// for comes here, never to fs_write with a question of its own. (Not for
// blit's own state and caches, nor for the saves of a tab to its own file.)
// One of the interfaces AppCore is made of (appcore.hpp): App lends it
// (App::Lent, appcore.cpp; appfiletx.cpp). Calls are from the main thread;
// FileWrite's put() (filewrite.hpp) may be a worker's.
//
// The text at hand: write_file(), or write_files() for several as one change.
// The text made on a worker:
//
//     auto w = std::make_shared<FileWrite>(path, "the waves");
//     if (std::string why; !writes_.write_ask(*w, &why)) return why;  // ("": the user said no)
//     tasks_.job([this, w](std::stop_token) -> std::function<void()> {
//         std::string why;
//         const bool ok = w->put(made(), &why);
//         return [this, w, ok, why] { if (ok) writes_.write_kept(std::move(*w)); ... };
//     });
#include <string>
#include <utility>
#include <vector>

#include "filewrite.hpp"

namespace blit {

class WriteAccess {
public:
    virtual ~WriteAccess() = default;

    // What is there looked at, and the user asked whether to write over it
    // where that is called for (FileWrite::ask). False: it is not to be
    // written, and why ("": the user said no; a folder of that name, a tab of
    // it with changes not saved, a read-only file, a machine not reached).
    virtual bool write_ask(FileWrite& w, std::string* why) = 0;
    // Once it is written (put(), put_part(), held()): kept to be undone, and
    // a tab that shows the file read again.
    virtual void write_kept(FileWrite w) = 0;
    // All of it at once. False: as write_ask.
    bool write_file(FileWrite w, std::string text, std::string* why) {
        why->clear();
        if (!write_ask(w, why) || !w.put(std::move(text), why)) return false;
        write_kept(std::move(w));
        return true;
    }

    // Several files (their text in each), as one change, all or none: each
    // that is there asked about first, those that say the same already left
    // alone. kFailed has why.
    enum Wrote : u8 {
        kWrote,
        kSame,    // all of them are so already
        kLeft,    // the user said no
        kFailed,
    };
    virtual Wrote write_files(const std::string& what, std::vector<FileWrite> files, std::string* why) = 0;
};

}  // namespace blit
