#pragma once
// Where the ranks of an MPI program waited (appmpimap.cpp): the map of it
// (mpiwaitdraw.hpp), a row for each rank and a column for each step, in a
// picture's tab; the rank the others waited for, named; and from a cell to
// the call it waited in. A feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"

namespace blit {

struct Doc;
struct MpiWaits;

class MpiMapFeature {
public:
    MpiMapFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, ViewAccess& views);
    ~MpiMapFeature();
    // A run's record, of `command` (`note`: what is amiss with it), shown at
    // once or once asked for; what it comes to, in words.
    std::string take(std::shared_ptr<const MpiWaits> w, const std::string& command, const std::string& note, bool now);
    bool any() const;
    void show();  // "Show where the MPI ranks wait"
    void sync();  // each frame: painted again for a new theme or font
    bool key(const SDL_KeyboardEvent& k);
    void click(Doc& d, float px, float py);  // (window pixels) on its picture: the cell there chosen
    bool busy() const { return busy_ > 0; }
    std::string dump() const;  // the tab as the tests see it

private:
    struct Data;
    void cut(size_t rule);
    void paint();
    void footer();
    void choose(size_t rank, size_t step);
    void source(int site);
    void sites();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    ViewAccess& views_;
    std::shared_ptr<Data> d_;
    int busy_ = 0;  // paintings under way
};

}  // namespace blit
