#pragma once
// A sound file in a tab of its own, as a signal (appaudio.cpp): its
// waveform and its spectrogram over the same time, zoomed and moved
// together, and what is at a moment of it. Raw PCM's format is asked for.
// Nothing is played. A feature of its own, through the parts of AppCore it
// takes; audiofile.hpp reads the files and audioview.hpp draws them.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct AudioFormat;
class Font;
class UiPaint;
struct FrameDesc;
struct Theme;

class AudioFeature {
public:
    AudioFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame);
    ~AudioFeature();

    // Whether a file chosen in the tree opens here (by its name, and one
    // here by its first bytes), and that done: its tab, if it has one.
    static bool opens(const std::string& path);
    bool open(const std::string& path);
    void choose();  // "Open a file as audio…": any file, its format asked for if it does not say

    bool busy() const { return busy_ > 0; }
    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool pinch(float by);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    void mouse_motion(const SDL_MouseMotionEvent& m);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) what is painted under the text's lines
    std::string dump(const std::string& arg);  // (the tests)

private:
    struct Tab;
    Tab* front();
    std::shared_ptr<Tab> on_show_at(float x, float y);
    void tidy();  // (closed tabs forgotten)
    void read(const std::shared_ptr<Tab>& t);
    void format_ask(const std::shared_ptr<Tab>& t, const std::string& typed);
    void fill(Tab& t);
    void draw(const std::shared_ptr<Tab>& t);
    void cursor_to(const std::shared_ptr<Tab>& t, double frame);
    void job(const std::shared_ptr<Tab>& t, std::function<std::function<void(Tab&)>(std::stop_token)> work);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    FrameAccess& frame_;
    std::map<u64, std::shared_ptr<Tab>> tabs_;  // (by their documents' numbers)
    std::string last_format_;                   // (the last raw file's, as typed: the next one's to start from)
    int busy_ = 0;
};

}  // namespace blit
