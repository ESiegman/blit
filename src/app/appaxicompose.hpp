#pragma once
// "Generate the system's HDL from its blocks" (appaxicompose.cpp): the
// .blocks file in front, or the canvas of one, made into an interconnect,
// wrappers, a top module and a C header (axicompose.hpp has how), written in
// NAME_hdl/ beside it. A feature of its own, through the parts of AppCore it
// takes.
#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"

namespace blit {

struct Doc;

class AxiComposeFeature {
public:
    AxiComposeFeature(BufferAccess& docs, PanelHost& panels, Status& status, HdlAccess& hdl_tools, SessionAccess& session)
        : docs_(docs), panels_(panels), status_(status), hdl_tools_(hdl_tools), session_(session) {}
    void generate();
    bool key(const SDL_KeyboardEvent& k);  // (G on a system's canvas)

private:
    Doc* text_here();
    void write(const Doc& d);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    HdlAccess& hdl_tools_;
    SessionAccess& session_;
};

}  // namespace blit
