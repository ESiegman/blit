#pragma once
// PDFs in tabs of their own (apppdf.cpp; pdftabs.hpp has what they show and
// are asked), and LaTeX and Typst built into them, with SyncTeX's places both
// ways (apptex.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <set>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;
struct PdfView;

class PdfFeature {
public:
    PdfFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame,
               LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), frame_(frame), layout_(layout), input_(input) {}
    void tex_build();
    void tex_saved(const std::string& path);  // (a LaTeX or Typst document built again, once it has been)
    void tex_forward();
    bool open(const std::string& full);
    bool show_beside(const std::string& pdf);  // a PDF just written, in a split beside the file it is of (read again where it is open already)
    void show(int page, const std::string& find);
    void sync();
    void recheck();
    void gone();  // (the tabs let go: before the renderer goes)
    void layout(FrameDesc& fd);
    bool key(const SDL_KeyboardEvent& k);
    void page_ask();  // (`:` and "Go to page…": a page asked for)
    bool wheel(const SDL_MouseWheelEvent& w);
    bool pinch(float by);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    bool mouse_motion(const SDL_MouseMotionEvent& m);
    void mouse_up();
    bool busy() const;
    void wait();
    std::string dump();
    std::string dump_more(std::string_view what);
    std::string page_rect(int page);
    bool text(const char* text);  // a password typed, or what to find
    bool asks_password() const;   // the PDF in front is locked: what is typed is its password

private:
    struct Pdfs;  // (pdftabs.hpp: what the tabs show and are asked; Pdfs lends them the app's services)
    std::string tex_root_of(const std::string& full, std::string* program);
    void tex_build_root(const std::string& file);
    void tex_show_pdf(const std::string& root, bool built);
    void tex_inverse(const std::string& pdf, int page, double x, double y);
    void go_point(const std::string& full, int page, double y);
    std::vector<PdfView*> views(bool front) const;  // in their tabs' order (front: those in front of their splits)
    Doc* hit(int px, int py, Pane** split);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::map<std::string, bool> tex_building_;  // (roots being built: true, once more when it ends)
    std::set<std::string> tex_built_;           // (roots built: built again when one of their files is saved)
    std::shared_ptr<Pdfs> pdfs_;
};

}  // namespace blit
