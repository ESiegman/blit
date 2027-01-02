#pragma once
// "Open a project settings file…" (appprojfiles.cpp): every file blit reads
// from the project's .blit folder (projectfiles.hpp), each there, not there
// or broken; one that is there is opened, a broken one where it is wrong,
// one that is not is made from its template first.
#include <string>

#include "projectfiles.hpp"

namespace blit {

class BufferAccess;
class InputAccess;
class Status;
class TaskRunner;
class Workspace;

class ProjectFilesFeature {
public:
    ProjectFilesFeature(BufferAccess& docs, InputAccess& input, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), input_(input), tasks_(tasks), status_(status), workspace_(workspace) {}
    void pick();  // "Open a project settings file…"

private:
    void open_row(const std::string& root, const ProjectFileRow& row);
    void make(const std::string& root, const ProjectFileRow& row);
    BufferAccess& docs_;
    InputAccess& input_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
};

}  // namespace blit
