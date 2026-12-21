#pragma once
// "Scan for BLE devices…" (appble.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class BleFeature {
public:
    BleFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status) {}
    void scan();
    void done();
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    void sequence();  // the exchange with the device as a sequence diagram

private:
    struct BleUi;
    bool helper_ready(std::string* python);
    void connect(const std::string& addr, const std::string& name);
    void fill();
    void command(const std::string& line);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    std::shared_ptr<BleUi> ui_;
};

}  // namespace blit
