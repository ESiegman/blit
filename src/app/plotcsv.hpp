#pragma once
// A device's plotted numbers (streamplot.hpp) saved as CSV: a serial port's
// lines', an instrument's readings (appserial.cpp, appscpi.cpp).
#include <functional>
#include <memory>
#include <string>

namespace blit {

struct FileWrite;
class Status;
class StreamPlot;
class Workspace;
class WriteAccess;

// Where to is asked: in the project's folder, a file named after the device
// (`name`) and the time.
void plot_csv_ask(Workspace& workspace, Status& status, WriteAccess& writes, std::string name, const std::shared_ptr<StreamPlot>& plot);

// The same asked for other numbers (`what`: "Save the recording's samples"):
// a path here, given to `save`; nothing where none is typed.
void csv_path_ask(Workspace& workspace, Status& status, WriteAccess& writes, const std::string& what, std::string name, std::function<std::string(std::shared_ptr<FileWrite> to)> save);

}  // namespace blit
