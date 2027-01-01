#pragma once
// A CubeMX project (.ioc) shown as its pins and clocks, its package drawn,
// and CubeMX's code generated (appioc.cpp): a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

// STM32CubeMX: BLIT_CUBEMX, the PATH's, or where its installers put it ("": none).
std::string cubemx_program();
inline constexpr const char* kCubemxMissing =
    "STM32CubeMX is not installed (not on the PATH, in ~/STM32CubeMX, /Applications/STMicroelectronics or /opt/st; BLIT_CUBEMX names it): ST's installer is at st.com/stm32cubemx";

class Ioc;

class IocFeature {
public:
    IocFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void show();
    bool open(const std::string& path);
    bool busy() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump(const std::string& what);
    // A pin ("PA5", or "PC14" for PC14-OSC32_IN) of a project assigned, from
    // a list of what it can be; and the project's text at a line of it.
    void assign(const std::string& path, const std::string& pin);
    void go_to_line(const std::string& path, u32 line);
    void saved(const std::string& path);  // (a file saved: shown again, if it is the project)
    void on_written(std::function<void(const std::string& path)> then) { written_ = std::move(then); }

private:
    struct IocUi;
    void find_mcu();
    void fill(i64 at);
    void paint();
    void painted(u64 gen, const std::vector<u8>& rgba, int w, int h);
    bool change(const std::string& path, const std::function<void(Ioc&)>& how);
    void again();
    void fetch();
    void generate();
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    std::shared_ptr<IocUi> iocui_;
    std::function<void(const std::string&)> written_;  // (the .ioc was written from here)
};

}  // namespace blit
