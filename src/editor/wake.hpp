// What wakes the main loop from another thread: a worker, a reader, a
// timer has something for it. Each is posted as an SDL user event whose
// code names it, and the main loop syncs that part of blit from it
// (App::handle). The numbers are fixed only so that a log line or a
// debugger shows which; nothing outside blit sees them.
#pragma once

#include <cstdint>

namespace blit {

enum class Wake : std::int32_t {
    kSyntax = 3,        // the syntax worker has new colours
    kLsp = 4,           // the language server has sent something
    kGrammar = 5,       // a grammar has finished installing, or failed to
    kTree = 6,          // the file tree has read a folder
    kWidest = 8,        // a file's widest line has been found
    kGit = 9,           // git has finished something
    kFind = 10,         // the worker that finds files and text has something
    kScript = 11,       // a program a script started has said something, or ended
    kRemote = 12,       // a connection to another machine, or a file from one, has news
    kProfile = 13,      // a recording of a program has news (or has run a while longer)
    kTerm = 14,         // a terminal's program has written something, or ended
    kDebug = 15,        // the debugger has said something
    kBuild = 16,        // what the working folder builds with has been found, a run or a listing has news
    kPicture = 17,      // a picture has been read, or an animation's frame is due
    kPdf = 18,          // a PDF has been read, or a page of one drawn
    kStart = 19,        // the start screen's facts, or PyPI's list, have been found
    kMarkdown = 20,     // a Markdown preview has been drawn
    kInstance = 21,     // a later `blit` has handed files over
    kTests = 22,        // the project's tests have been found
    kAsm = 23,          // a file's assembly has been read
    kSpell = 24,        // the spelling of the words on show has been checked
    kWatch = 25,        // something changed on disk in the folder worked in
    kNotebook = 26,     // a notebook's kernel has said something
    kValidUsage = 40,   // a VUID's statement has been read from validusage.json
    kPython = 44,       // a project's Python has been found, or debugpy fetched
    kProbes = 52,       // the USB devices have been listed ("Choose the probe")
    kFlash = 53,        // a flash's image has been found ("Flash the board")
    kSerialPorts = 57,  // the serial ports have been listed ("Open a serial port")
    kWave = 60,         // a dump has been read further, a tile of its waves painted, or its view read
    kForward = 63,      // a port on another machine reached here has something to say
    kCapture = 71,      // a frame has been captured ("Capture a frame")
    kRtt = 83,          // a board's RTT: channels found, a server ended, probe-rs's events
    kFirmware = 84,     // a firmware's board's ports have been listed (an ESP-IDF or PlatformIO Monitor)
    kDrive = 85,        // the tests' driver has a command (appdrive.cpp)
    kPcap = 188,        // a packet capture has been read further, filtered, or a conversation of its followed (pcaptabs.cpp)
    kTable = 86,        // a table has been read, or its rows sorted, filtered, found in or counted
    kInstall = 87,      // an install's plan has been made, or its steps have run
    kCompare = 88,      // workloads to compare with have been listed, or rocprof-compute has compared two
    kSchematic = 89,    // yosys has made a netlist, or a schematic has been painted
    kDiagram = 150,     // a diagram tab's picture has been painted (appdiagramview.cpp)
    kCdb = 90,          // whether a C or C++ file has a compile command has been looked at
    kLspFiles = 91,     // files the language servers watch have been made, changed or taken away
    kDocs = 93,         // a man page has been read (the Docs tab)
    kPlots = 94,        // a picture has come to the Plots tab's folder
    kProjectEnv = 95,   // a project's environment has been asked (projenv.hpp), or waited for long enough
    kHdl = 92,          // another machine's Verilog design (its file list and sources) has been read
    kHdlLint = 173,     // a Verilog source's lint (Verilator's, verible's) has ended (apphdlcheck.cpp)
    kJobs = 96,         // a batch job has been submitted, or the queue looked at (appslurm.cpp)
    kBench = 99,        // a benchmark's timer
    kShell = 131,       // a command run from Vim's command line (:!, the ! operator) has ended
    kBle = 148,         // the BLE helper said something, or ended (appble.cpp)
    kDeviceUpdate = 186, // a device's images: its link brought something, or time has passed (appdeviceupdate.cpp)
    kPanelPlots = 191,  // a plot in a plugin's panel has been made (panelplots.cpp)
    kHostLogic = 263,   // the logic run here made a hardware call, or its link to the board changed (apphostlogic.cpp)
    kPackets = 187,     // a packet's link brought something, or time has passed (apppackets.cpp)
    kScpi = 147,        // an instrument has answered, logged a reading, or its link ended (appscpi.cpp)
    kCan = 146,         // a CAN bus watched has written more, or the watch ended (appcan.cpp)
    kPower = 134,       // the PPK2's helper has written more, said something, or ended (appppk2.cpp)
    kKconfig = 135,     // idf.py confserver has replied, or ended (appkconfig.cpp)
    kBoardAction = 138, // a board's option bytes or eFuses read, or one written (appactions.cpp)
    kStack = 137,       // the stack usage files have been read (appstack.cpp)
    kIoc = 136,         // a CubeMX project's package painted, or its pin data fetched (appioc.cpp)
    kFpgaUse = 152,     // an FPGA design's modules or trend read, or painted (appfpgause.cpp)
    kResults = 141,     // what an FPGA build came to has been read from its reports
    kFloorplan = 151,   // an FPGA design's floorplan has been read, or painted (appfloorplan.cpp)
    kNetlist = 154,     // a vendor's netlist has been read, or a part of it drawn (appnetlist.cpp)
    kTcl = 142,         // a Tcl session has said something, or ended
    kWorkbench = 140,   // the workbench's tabs (milestone 24): a JSON file read or filtered, a log's lines, containers or a machine looked at
    kMenu = 143,        // an item of the menu bar has been clicked (appcommands.cpp)
    kLab = 144,         // the targets in the project's folder found, or the USB devices listed (apptargets.cpp)
    kUpdate = 145,      // an hour has passed: time to look for a newer release again, if a day has (appupdate.cpp)
    kHistory = 149,     // a version of a file has been written to its local history (apphistory.cpp: the History tool reads it again)
    kDesktop = 232,     // a file has been saved as root (or not), a system dialog answered (appdesktop.cpp)
    kShare = 241,       // a shared session: a guest has come, a message, a connection gone (appshare.cpp)
    kCpp = 230,         // a C or C++ tool's results read on a worker (appcpp.cpp): remarks, test lists, ...
    kMain = 243,        // work posted to the main thread (App::main_, mainqueue.hpp)
};

// The main loop woken for w (from any thread): an SDL user event whose
// code is w (src/editor/wake.cpp, so that this header needs no SDL).
void post_wake(Wake w);

}  // namespace blit
