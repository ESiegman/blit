#pragma once
// An FPGA's block RAM: the program in it replaced inside the finished
// bitstream, which is then loaded, and a memory's text file (.mem, .coe,
// $readmemh's) as rows with addresses and instructions, edited there
// (appbram.cpp): a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class BramFeature {
public:
    BramFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board);
    ~BramFeature();
    enum class Then : u8 { kNothing, kLoad, kFlash };
    void replace(Then then);  // "Put the program in the bitstream's block RAM", and load it, or write the FPGA's flash
    void placeholder();       // "Write a memory file to place a design with..."
    void rows();              // "Show the memory file as rows"
    void tick();              // (once a turn of the loop: the rows filled anew as their text changes)
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    std::string dump();       // (the tests: the rows' tab in front, else the last one's)

private:
    struct Ui;
    struct View;
    void run(const BuildTask& c, Then then);
    void fill(View& v);
    void read_code(View& v);
    void edit(View& v, size_t word);
    void ask_base(View& v);
    void ask_processor(View& v);
    void save(View& v);
    std::string program_of(const BuildTask& c) const;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    std::unique_ptr<Ui> ui_;
};

}  // namespace blit
