#pragma once
// "Save the waves as CSV or a picture…" and "Copy the waves as a table" (appwavesave.cpp): the rows a wave
// tab has on show, over its view or the stretch chosen, written to a file by
// the name it is given (waveexport.hpp), or put on the clipboard. A feature of its own, through the
// parts of AppCore it takes and the diagram tabs' saving of a drawing.
#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class DiagramViewFeature;

class WaveSaveFeature {
public:
    WaveSaveFeature(DiagramViewFeature& diagrams, BufferAccess& docs, InputAccess& input, Status& status, TaskRunner& tasks, Workspace& workspace, WriteAccess& writes)
        : diagrams_(diagrams), docs_(docs), input_(input), status_(status), tasks_(tasks), workspace_(workspace), writes_(writes) {}
    void save();
    void copy_table();  // "Copy the waves as a table"

private:
    DiagramViewFeature& diagrams_;
    BufferAccess& docs_;
    InputAccess& input_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    WriteAccess& writes_;
};

}  // namespace blit
