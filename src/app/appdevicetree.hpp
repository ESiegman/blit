#pragma once
// "Show the devicetree", "Show the devicetree's pins" and "Check the
// devicetree against the schematic (KiCad)" (appdevicetree.cpp): a feature
// of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class KicadFeature;
struct DtSource;      // (dtfind.hpp)
struct DtPinsLoaded;  // (dtpinload.hpp)

class DevicetreeFeature {
public:
    DevicetreeFeature(KicadFeature& kicad, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug);
    ~DevicetreeFeature();
    void tree();                          // the final tree, each property with the file that set it
    void pins();                          // the pins its devices take
    void against_schematic();             // these, held against the KiCad schematic's
    void saved(const std::string& path);  // (a file saved: read again if the tree is made of it)
    bool key(const SDL_KeyboardEvent& k);
    bool busy() const;
    // The devicetree shown for a folder (none: none was chosen), and one of
    // a devicetree's pin uses put on another pin: asked which, then written
    // in the file that sets it, or in the application's overlay.
    std::optional<DtSource> chosen(const std::string& root) const;
    void assign(std::shared_ptr<const DtPinsLoaded> read, const DtSource& source, size_t use);
    std::string dump(const std::string& what) const;  // (the tests: "devicetree", "dtpins", "dtcursor")

private:
    enum View : u8 { kTree, kPins, kViews };
    struct Ui;
    void show(View v);
    void pick(std::vector<DtSource> found, View v);
    void take(DtSource s, View v);
    void load(bool again);
    void open(View v);
    void fill(View v, i64 line = -1);
    void problems();
    void lay();
    void schematic(const std::string& sch);
    KicadFeature& kicad_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
    std::unique_ptr<Ui> ui_;
};

}  // namespace blit
