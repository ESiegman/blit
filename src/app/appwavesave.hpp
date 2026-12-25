#pragma once
// "Save the waves as CSV or a picture…" (appwavesave.cpp): the rows a wave
// tab has on show, over its view or the stretch chosen, written to a file by
// the name it is given (waveexport.hpp). A feature of its own, through the
// parts of AppCore it takes and the diagram tabs' saving of a drawing.
#include "bufferaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class DiagramViewFeature;

class WaveSaveFeature {
public:
    WaveSaveFeature(DiagramViewFeature& diagrams, BufferAccess& docs, Status& status, TaskRunner& tasks, Workspace& workspace)
        : diagrams_(diagrams), docs_(docs), status_(status), tasks_(tasks), workspace_(workspace) {}
    void save();

private:
    DiagramViewFeature& diagrams_;
    BufferAccess& docs_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
};

}  // namespace blit
