#pragma once
// The memory-map designer (memmap.hpp has the map): a new map for a kind of
// processor, a linker script read into one, regions and sections added,
// changed, moved and taken out from its text or its picture
// (appdiagramview.hpp, which follows the text), its linker script and C
// header written. A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct Doc;

class MemmapFeature {
public:
    MemmapFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, SessionAccess& session)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), session_(session) {}
    void make();         // "New memory map..."
    void draw();         // "Draw the memory map"
    void read_script();  // "Read a linker script into a memory map..."
    void write();        // "Write the linker script and C header..."
    void add(bool region);  // "Add a region...", "Add a section to the memory map..."
    void change();          // "Change the memory map's line..."
    bool key(const SDL_KeyboardEvent& k);  // (in a map's picture)

private:
    // The map in front (its text, or its picture), and the item chosen: the
    // picture's node, else the cursor's line (-1: none). Null: none, which was said.
    Doc* map_here(int* item, bool say = true);
    void edit(u64 doc, u64 at, u64 to, const std::string& with);
    void take_out();
    void move(int by);
    bool make_file(const std::string& path, const std::string& text);  // (opened, and drawn)
    void read_text(const std::string& path, const std::string& text);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    SessionAccess& session_;
};

}  // namespace blit
