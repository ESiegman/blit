#pragma once
// Updates (blit's releases: checked for, fetched, verified and installed, skipped, gone back from), the
// About box and the manual: a feature of its own, through the parts of AppCore
// it takes.
#include <SDL3/SDL_timer.h>

#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "docsaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "updatekeep.hpp"
#include "workspace.hpp"

namespace blit {

class UpdateFeature {
public:
    UpdateFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, ScriptAccess& scripts, DocsAccess& pages,
                  InputAccess& input)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), scripts_(scripts), pages_(pages), input_(input) {}
    ~UpdateFeature();
    UpdateFeature(const UpdateFeature&) = delete;
    UpdateFeature& operator=(const UpdateFeature&) = delete;
    static std::string version();     // (App::version)
    static std::string build_line();  // (App::build_line: blit --version, --info and About blit)
    void manual_open(const std::string& page);  // a page of it ("" the first, "commands" ...) in the Markdown preview
    void manual_help(const std::string& topic);  // :help TOPIC
    void about_show();  // what this blit is (with a button that copies it)
    enum class Ask : u8 { kItself, kUser, kSkip };  // (kSkip: the newest is to be skipped, not installed)
    void check(Ask why);
    void go_back();  // to the blit kept from before the last update
    static int go_back_here();  // (blit --go-back)
    void timer_stop();  // (blit quits)
    void tick();  // (the hourly timer's: a day since the last look, looked again)

private:
    static std::string manual_dir();  // blit's own manual (docs/*.md) beside the program, or the sources'; "" none
    void look(Ask why, const std::string& channel, std::vector<std::string> urls, std::vector<Release> got);
    void found(Ask why, const std::string& channel, const std::vector<Release>& got);
    void fetch(const std::string& version, const std::string& where, const std::string& url, const std::string& sum, const std::string& sig);
    void verified(const std::string& version, const std::string& where, const std::string& file);
    void install(const std::string& version, const std::string& where, const std::string& file);
    void list_again();
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    ScriptAccess& scripts_;
    DocsAccess& pages_;
    InputAccess& input_;
    bool busy_ = false;
    SDL_TimerID timer_ = 0;
};

}  // namespace blit
