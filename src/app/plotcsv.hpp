#pragma once
// A device's plotted numbers (streamplot.hpp) saved as CSV: a serial port's
// lines', an instrument's readings (appserial.cpp, appscpi.cpp).
#include <memory>
#include <string>

namespace blit {

class Status;
class StreamPlot;
class Workspace;

// Where to is asked: in the project's folder, a file named after the device
// (`name`) and the time.
void plot_csv_ask(Workspace& workspace, Status& status, std::string name, const std::shared_ptr<StreamPlot>& plot);

}  // namespace blit
