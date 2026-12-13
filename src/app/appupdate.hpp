#pragma once
// Updates (blit's releases: checked for, fetched, verified and installed),
// the About box and the manual: a feature of its own, through AppCore.
#include <SDL3/SDL_timer.h>

#include <string>

#include "appcore.hpp"

namespace blit {

class UpdateFeature {
public:
    explicit UpdateFeature(AppCore& core) : core_(core) {}
    ~UpdateFeature();
    UpdateFeature(const UpdateFeature&) = delete;
    UpdateFeature& operator=(const UpdateFeature&) = delete;
    static std::string version();     // (App::version)
    static std::string build_line();  // (App::build_line: blit --version, --info and About blit)
    void manual_open(const std::string& page);  // a page of it ("" the first, "commands" ...) in the Markdown preview
    void manual_help(const std::string& topic);  // :help TOPIC
    void about_show();  // what this blit is (with a button that copies it)
    void check(bool asked);
    void timer_stop();  // (blit quits)
    void tick();  // (the hourly timer's: a day since the last look, looked again)

private:
    static std::string manual_dir();  // blit's own manual (docs/*.md) beside the program, or the sources'; "" none
    void fetch(const std::string& version, const std::string& where, const std::string& url, const std::string& sum, const std::string& sig);
    void verified(const std::string& version, const std::string& where, const std::string& file);
    void install(const std::string& version, const std::string& where, const std::string& file);
    AppCore& core_;
    bool busy_ = false;
    SDL_TimerID timer_ = 0;
};

}  // namespace blit
