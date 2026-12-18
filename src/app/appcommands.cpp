// Every command blit has, with its keys: what the command search (Cmd+Shift+P)
// lists and runs, and what makes the whole editor work from the keyboard.
//
// A command whose keys an older part of blit already handles (Cmd+P in
// appfind.cpp, Ctrl+Tab in apptabs.cpp ...) is run from the search by
// sending those very keys through on_key, so the list cannot say a key does
// something it does not. The commands added here (moving a tab to another
// split, resizing splits ...) have their keys handled here, by command_key.
// The keys that shadow one another are reported here too.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <unordered_map>

#include "addrsrc.hpp"
#include "app.hpp"
#include "appvim.hpp"
#include "appsnippet.hpp"
#include "appfind.hpp"
#include "appterm.hpp"
#include "appdebug.hpp"
#include "applsp.hpp"
#include "appdesktop.hpp"
#include "appleader.hpp"
#include "appemb.hpp"
#include "apprtt.hpp"
#include "appflash.hpp"
#include "appserial.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appshare.hpp"
#include "appinstance.hpp"
#include "appdiag.hpp"
#include "appdocs.hpp"
#include "apphistory.hpp"
#include "appdired.hpp"
#include "appprofile.hpp"
#include "appasm.hpp"
#include "apptable.hpp"
#include "apppdf.hpp"
#include "appcxxtools.hpp"
#include "appcpp.hpp"
#include "apptest.hpp"
#include "appclang.hpp"
#include "appcmake.hpp"
#include "appprojbox.hpp"
#include "appmachine.hpp"
#include "appinstall.hpp"
#include "appupdate.hpp"
#include "appworkset.hpp"
#include "appgitmore.hpp"
#include "apppr.hpp"
#include "appnotebook.hpp"
#include "appmatlab.hpp"
#include "apparch.hpp"
#include "apppytools.hpp"
#include "apppython.hpp"
#include "apphdl.hpp"
#include "appsv.hpp"
#include "apptcl.hpp"
#include "apppins.hpp"
#include "appfpgagen.hpp"
#include "applibrary.hpp"
#include "apphexdiff.hpp"
#include "appforward.hpp"
#include "appfpgaresults.hpp"
#include "appioc.hpp"
#include "appsize.hpp"
#include "appcontainers.hpp"
#include "appslurm.hpp"
#include "appgitlab.hpp"
#include "appgpu.hpp"
#include "appjson.hpp"
#include "appila.hpp"
#include "appci.hpp"
#include "appcompare.hpp"
#include "appactions.hpp"
#include "appreport.hpp"
#include "appqemu.hpp"
#include "appmex.hpp"
#include "appmca.hpp"
#include "appsim.hpp"
#include "applog.hpp"
#include "appdocsets.hpp"
#include "appissues.hpp"
#include "appprobe.hpp"
#include "apparchive.hpp"
#include "appfwlibs.hpp"
#include "appbitfields.hpp"
#include "appnumber.hpp"
#include "apppacks.hpp"
#include "appcapture.hpp"
#include "appvalidusage.hpp"
#include "appfuzz.hpp"
#include "appencoding.hpp"
#include "appfpgamsg.hpp"
#include "appsysview.hpp"
#include "appfwimage.hpp"
#include "appvariant.hpp"
#include "appdoccomment.hpp"
#include "apppyimports.hpp"
#include "appdevdocs.hpp"
#include "apprtos.hpp"
#include "apppio.hpp"
#include "appppk2.hpp"
#include "appscpi.hpp"
#include "appcan.hpp"
#include "appble.hpp"
#include "appkconfig.hpp"
#include "appstack.hpp"
#include "appprojects.hpp"
#include "applfs.hpp"
#include "appesp.hpp"
#include "appcontainer.hpp"
#include "appmltbx.hpp"
#include "appsyntaxdiff.hpp"
#include "applibfuzz.hpp"
#include "appcoz.hpp"
#include "appomniprobe.hpp"
#include "appcallorder.hpp"
#include "apppyconsole.hpp"
#include "appslx.hpp"
#include "appcython.hpp"
#include "appvulns.hpp"
#include "apparraycmp.hpp"
#include "apppgo.hpp"
#include "apphls.hpp"
#include "appghactions.hpp"
#include "apptrustzone.hpp"
#include "appcxxmodules.hpp"
#include "apptodos.hpp"
#include "apppyasync.hpp"
#include "appmisra.hpp"
#include "apphdlpkg.hpp"
#include "appusbdesc.hpp"
#include "appsecrets.hpp"
#include "appirqshare.hpp"
#include "appkicad.hpp"
#include "appmutation.hpp"
#include "appspice.hpp"
#include "appulp.hpp"
#include "appwokwi.hpp"
#include "appimage.hpp"
#include "appmarkdown.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "git.hpp"
#include "lsp.hpp"
#include "scripthooks.hpp"
#include "flash.hpp"
#include "imagetabs.hpp"
#include "look.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif
#include "regex.hpp"
#include "remote.hpp"
#include "tabletabs.hpp"
#include "vim.hpp"
#include "wavetabs.hpp"
#include "wake.hpp"

namespace blit {

namespace {

// Modifiers as the command list knows them: the editor's own (Cmd on a
// Mac, Ctrl elsewhere), Shift, Alt (Option), and Ctrl where it is not the
// editor's own.
enum : u8 { kP = 1, kS = 2, kA = 4, kC = 8 };

struct Chord {
    SDL_Keycode key = 0;
    u8 mods = 0;
};

u8 mods_of(SDL_Keymod m) {
    u8 out = 0;
    if (m & kPrimaryMod) out |= kP;
    if (m & SDL_KMOD_SHIFT) out |= kS;
    if (m & SDL_KMOD_ALT) out |= kA;
    if ((m & SDL_KMOD_CTRL) && kPrimaryMod != SDL_KMOD_CTRL) out |= kC;
    return out;
}

SDL_Keymod keymod_of(u8 mods) {
    int m = 0;
    if (mods & kP) m |= kPrimaryMod;
    if (mods & kS) m |= SDL_KMOD_SHIFT;
    if (mods & kA) m |= SDL_KMOD_ALT;
    if (mods & kC) m |= SDL_KMOD_CTRL;
    return static_cast<SDL_Keymod>(m);
}

bool word_byte(u8 b) { return std::isalnum(b) || b == '_' || b >= 0x80; }

// A key as the list names it. The bracket, = and - keys go by where they
// are: with Shift or Option held, a system may report what they type ("{",
// "“", "+") instead.
SDL_Keycode key_of(const SDL_KeyboardEvent& k) {
    if (k.scancode == SDL_SCANCODE_LEFTBRACKET) return SDLK_LEFTBRACKET;
    if (k.scancode == SDL_SCANCODE_RIGHTBRACKET) return SDLK_RIGHTBRACKET;
    if (k.scancode == SDL_SCANCODE_EQUALS) return SDLK_EQUALS;
    if (k.scancode == SDL_SCANCODE_MINUS) return SDLK_MINUS;
    return k.key;
}

// The word at a place in the text (the one ending there, if it is between two).
std::string word_at(const Buffer& buf, u64 off) {
    u64 w0 = off, w1 = off;
    char b;
    while (w0 > 0 && off - w0 < 200 && buf.read(w0 - 1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) --w0;
    while (w1 < buf.size() && w1 - off < 200 && buf.read(w1, &b, 1) == 1 && word_byte(static_cast<u8>(b))) ++w1;
    return buf.text(w0, w1 - w0);
}

// What a command needs to be offered (App::CommandNeed), by its name: the
// one place that says it, for the command search, the command menu and the
// menu bar. A name here that is no command is a test's failure
// (command_needs_check), so renaming one cannot quietly drop it.
struct NeedOf {
    const char* title;
    u32 needs;
};
// (The ones App's own methods use are App's: kNeedWaves and the like.)
constexpr u32 kNeedFpga = App::kNeedFpga, kNeedHdl = App::kNeedHdl, kNeedMcu = App::kNeedMcu, kNeedEsp = App::kNeedEsp, kNeedStm = App::kNeedStm,
              kNeedGpu = App::kNeedGpu, kNeedReady = App::kNeedReady, kNeedMatlab = App::kNeedMatlab, kNeedHls = App::kNeedHls, kNeedPdf = App::kNeedPdf,
              kNeedHex = App::kNeedHex, kNeedJson = App::kNeedJson, kNeedDb = App::kNeedDb, kNeedCsv = App::kNeedCsv, kNeedPicture = App::kNeedPicture,
              kNeedSerial = App::kNeedSerial, kNeedStream = App::kNeedStream;
// Names commands had before, and theirs now: a script's blit.run, a
// plugin's menu key or a mapping that names one the old way still finds it.
constexpr std::pair<std::string_view, std::string_view> kRenamed[] = {
    {"Toggle soft wrap", "Soft wrap (on or off)"},
    {"Run the build task", "Run the chosen task"},  // (it runs a run configuration too, once one is chosen)
    {"Toggle distraction-free mode", "Distraction-free mode (on or off)"},
    {"Toggle presentation mode", "Presentation mode (on or off)"},
    {"Replace: keep each match's case, or not", "Replace: keep each match's case (on or off)"},
    {"Search in files: leave vendored code out, or not", "Search in files: leave vendored code out (on or off)"},
    {"Give the split the whole window, or not", "Give the split the whole window (on or off)"},
    {"Git: Narrow the tree to this branch's working set (or not)", "Git: Narrow the tree to this branch's working set (on or off)"},
    {"Git: Mark a function of the review as reviewed (or not)\xE2\x80\xA6", "Git: Mark a function of the review as reviewed (on or off)\xE2\x80\xA6"},
    {"Compare with another image\xE2\x80\xA6", "Compare the firmware image with another build\xE2\x80\xA6"},
    {"Show the CI runs", "CI: Show the runs"},
    {"Cancel the CI run", "CI: Cancel the run"},
    {"Submit the file as a Slurm job", "Slurm: Submit the file as a job"},
    {"Broadcast typing to this terminal (or stop)", "Broadcast typing to this terminal (on or off)"},
};

constexpr NeedOf kNeeds[] = {
        {"Show the schematic", kNeedFpga},
        {"Show the state machines", kNeedFpga},
        {"Show the name at the cursor in the schematic", kNeedFpga},
        {"Copy as WaveDrom", kNeedHdl},
        {"Show the design hierarchy", kNeedFpga},
        {"Show the block diagram (instances and the bundles between them)", kNeedFpga},
        {"Show the clock domains and their crossings", kNeedFpga},
        {"Show the block design\xE2\x80\xA6", kNeedFpga},
        {"Add the signal at the cursor to the waves", kNeedHdl},
        {"Show the drivers and loads of the signal at the cursor", kNeedHdl},
        {"Choose the simulation configuration\xE2\x80\xA6", kNeedHdl},
        {"Edit the simulation configurations", kNeedHdl},
        {"Run the simulation\xE2\x80\xA6", kNeedHdl},
        {"Profile the simulation (Verilator)", kNeedHdl},
        {"Make a simulation configuration from a core\xE2\x80\xA6", kNeedHdl},
        {"Run a regression\xE2\x80\xA6", kNeedHdl},
        {"Stop the regression", kNeedHdl},
        {"Show a kept regression run\xE2\x80\xA6", kNeedHdl},
        {"Open a simulation log\xE2\x80\xA6", kNeedHdl},
        {"Show the assertions", kNeedHdl},
        {"Load functional coverage\xE2\x80\xA6", kNeedHdl},
        {"Show the UVM class hierarchy", kNeedHdl},
        {"Show the UVM factory overrides", kNeedHdl},
        {"Trace uvm_config_db's sets and gets", kNeedHdl},
        {"Show the UVM TLM connections", kNeedHdl},
        {"Show the constraints of the class at the cursor", kNeedHdl},
        {"Open a register map\xE2\x80\xA6", kNeedHdl},
        {"Write the register map as a UVM package", kNeedHdl},
        {"Write the register map as a C header", kNeedHdl},
        {"Trace the X at the waves' cursor back", kNeedHdl},
        {"Why does the signal have this value at the waves' cursor?", kNeedHdl},
        {"Show the valid/ready throughput of the handshakes in the waves", kNeedHdl},
        {"Show the pipeline diagram from the waves", kNeedHdl},
        {"Explain the failed assertion in the waves", kNeedHdl},
        {"Insert an instance of a module\xE2\x80\xA6", kNeedHdl},
        {"Connect the instance's ports to same-named signals", kNeedHdl},
        {"Add the instance's missing ports", kNeedHdl},
        {"Go to the port's declaration in the RTL", kNeedHdl},
        {"Import a Vivado project (.xpr)\xE2\x80\xA6", kNeedFpga},
        {"Make a clock (MMCM)\xE2\x80\xA6", kNeedFpga},
        {"Regenerate the IP (.xci)", kNeedFpga},
        {"Mark the signal for debug", kNeedFpga},
        {"Set up an ILA for the signals marked for debug\xE2\x80\xA6", kNeedFpga},
        {"Run this testbench", kNeedHdl},
        {"Rerun the simulation on each save (on or off)", kNeedHdl},
        {"Write a testbench for a module\xE2\x80\xA6", kNeedHdl},
        {"Go to page\xE2\x80\xA6", kNeedPdf},
        {"Query this database in a buffer", kNeedDb},
        {"Show as a tree", kNeedJson},
        {"Go to an offset in the hex view\xE2\x80\xA6", kNeedHex},
        {"Lay a C struct over the bytes\xE2\x80\xA6", kNeedHex},
        {"Take the struct off the bytes", kNeedHex},
        {"Show the CSV or TSV file as a table, or as text", kNeedCsv},
        {"Show a program's GPU code (ISA)\xE2\x80\xA6", kNeedGpu | kNeedReady},
        {"Show the GPU architectures' figures", kNeedGpu},
        {"Choose the GPU architectures to build for\xE2\x80\xA6", kNeedGpu},
        {"Choose the GPUs the runs see\xE2\x80\xA6", kNeedGpu},
        {"Switch clangd between the host's and the GPU's view of HIP files", kNeedGpu},
        {"Check the GPU kernels' memory accesses (Omniprobe)\xE2\x80\xA6", kNeedGpu},
        {"Open an Omniprobe report of the GPU's memory accesses\xE2\x80\xA6", kNeedGpu},
        {"Sweep a GPU kernel over parameters\xE2\x80\xA6", kNeedGpu},
        {"Open the board's serial monitor", kNeedMcu | kNeedReady},
        {"Change the port's speed and framing\xE2\x80\xA6", kNeedSerial},
        {"Change what Return sends to the port\xE2\x80\xA6", kNeedStream},
        {"Show or hide the serial port's times", kNeedStream},
        {"Show the serial port's bytes as hex, or as text", kNeedStream},
        {"Log the serial port to a file\xE2\x80\xA6", kNeedStream},
        {"Stop logging the serial port", kNeedStream},
        {"Plot the numbers in the tab's lines", kNeedStream},
        {"Record the board's current with a PPK2\xE2\x80\xA6", kNeedMcu},
        {"Stop recording the PPK2", kNeedMcu},
        {"Show the energy per region (the PPK2's logic inputs)", kNeedMcu},
        {"Show which interrupts and tasks share which globals", kNeedMcu},
        {"Configure the project (Kconfig)", kNeedEsp},
        {"Show the CubeMX project's pins and clocks", kNeedStm},
        {"Show the stack depth", kNeedMcu},
        {"Show the RTOS's tasks and queues", kNeedMcu},
        {"Board actions\xE2\x80\xA6", kNeedMcu},
        {"Flash the board, connecting under reset", kNeedMcu | kNeedReady},
        {"Decode the port's frames\xE2\x80\xA6", kNeedSerial},
        {"Show the port's frames", kNeedSerial},
        {"Send a macro to the port\xE2\x80\xA6", kNeedSerial},
        {"Count cycles between stops (DWT), or stop counting", kNeedMcu},
        {"Measure cycles over the selected lines (DWT)", kNeedMcu},
        {"Measure cycles from this line (DWT)", kNeedMcu},
        {"Measure cycles to this line (DWT)", kNeedMcu},
        {"Check the DMA buffers, caches and MPU (STM32H7)", kNeedStm},
        {"Show the clock tree", kNeedMcu},
        {"Show the GPIO pins", kNeedMcu},
        {"Show the PIO state machines", kNeedMcu},
        {"Check the probe and serial port permissions", kNeedMcu},
        {"Preview CubeMX's generation", kNeedStm},
        {"Stop plotting the tab's numbers", kNeedStream},
        {"Save the plot's numbers as CSV\xE2\x80\xA6", kNeedStream},
        {"Send a file to the serial port\xE2\x80\xA6", kNeedSerial},
        {"Turn the port's DTR on or off", kNeedSerial},
        {"Turn the port's RTS on or off", kNeedSerial},
        {"Reset the board through DTR/RTS (ESP32)", kNeedSerial},
        {"Reset the board through DTR (Arduino)", kNeedSerial},
        {"Send a break to the serial port", kNeedSerial},
        {"Open the board's RTT", kNeedMcu | kNeedReady},
        {"Show the RTOS timeline (SystemView)", kNeedMcu},
        {"Show the SWO trace's exceptions and PC samples", kNeedStm},
        {"Stop the board's RTT server", kNeedMcu},
        {"Compare the picture with another\xE2\x80\xA6", kNeedPicture},
        {"Show the report's tables", kNeedHdl},
        {"Show the run's results", kNeedFpga},
        {"Show the timing paths", kNeedFpga},
        {"Show the pins", kNeedFpga},
        {"Show the ILA", kNeedFpga},
        {"Show the VIO probes", kNeedFpga},
        {"Run the HLS C simulation", kNeedHls},
        {"Run HLS synthesis", kNeedHls},
        {"Run the HLS C/RTL co-simulation", kNeedHls},
        {"Show the HLS report", kNeedHls},
        {"Point clangd at Vitis HLS's headers", kNeedHls},
        {"Read the part's pins from Vivado", kNeedFpga},
        {"Show the placed design", kNeedFpga},
        {"Show the routed design", kNeedFpga},
        {"Open the MATLAB command window", kNeedMatlab},
        {"Generate C from the MATLAB function (MATLAB Coder)\xE2\x80\xA6", kNeedMatlab},
        {"Install a MATLAB toolbox\xE2\x80\xA6", kNeedMatlab},
        {"Debug the MEX file in MATLAB", kNeedMatlab},
        {"Run the lines in MATLAB", kNeedMatlab},
        {"Run the MATLAB section", kNeedMatlab},
        {"Run all the MATLAB sections", kNeedMatlab},
        {"Interrupt MATLAB", kNeedMatlab},
        {"Restart MATLAB", kNeedMatlab},
        {"Show MATLAB's workspace", kNeedMatlab},
        {"Show MATLAB's path", kNeedMatlab},
        {"Add a folder to MATLAB's path\xE2\x80\xA6", kNeedMatlab},
        {"Save MATLAB's path in the project's startup.m", kNeedMatlab},
        {"Find the project's functions that shadow MATLAB's", kNeedMatlab},
        {"MATLAB: stop on errors (on or off)", kNeedMatlab},
        {"MATLAB: stop on warnings (on or off)", kNeedMatlab},
        {"MATLAB: stop on NaN or Inf (on or off)", kNeedMatlab},
        {"Choose the project's MATLAB\xE2\x80\xA6", kNeedMatlab},
        {"Export the figure\xE2\x80\xA6", kNeedMatlab},
        {"Publish the MATLAB script as HTML", kNeedMatlab},
        {"Publish the MATLAB script as PDF", kNeedMatlab},
        {"Import the live script as a .m", kNeedMatlab},
        {"Save the live script as plain text (.m)\xE2\x80\xA6", kNeedMatlab},
        {"Package the MATLAB toolbox (.mltbx)", kNeedMatlab},
        {"Show what the MATLAB function needs (files and toolboxes)", kNeedMatlab},
        {"Show the Simulink model", kNeedMatlab},
        {"Run the Simulink model (sim)", kNeedMatlab},
        {"Plot a system's step, Bode and pole-zero\xE2\x80\xA6", kNeedMatlab},
        {"Plot a filter's response or a signal's spectrum\xE2\x80\xA6", kNeedMatlab},
        {"Open the Tcl console\xE2\x80\xA6", kNeedFpga},
        {"Send the lines to the Tcl console", kNeedFpga},
        {"End the Tcl session", kNeedFpga},
        {"Open the routed checkpoint in the Tcl console", kNeedFpga},
        {"Explain the Vivado message", kNeedFpga},
        {"Show Vivado's messages explained", kNeedFpga},
        {"Hide the picked Vivado message in the project", kNeedFpga},
        {"Write the hidden messages for Vivado (set_msg_config)", kNeedFpga},
        {"Choose the probe\xE2\x80\xA6", kNeedMcu | kNeedReady},
        {"Flash the board", kNeedMcu | kNeedReady},
        {"Flash anyway", kNeedMcu | kNeedReady},
        {"Program the FPGA (SRAM)", kNeedFpga | kNeedReady},
        {"Program the FPGA's flash", kNeedFpga | kNeedReady},
        {"Open the last run's waves", kNeedHdl},
        {"Attach to the running board", kNeedMcu | kNeedReady},
        {"Show the GPU's waves", kNeedGpu},
        {"Show the GPU's vector registers", kNeedGpu},
        {"Show a value in each GPU lane\xE2\x80\xA6", kNeedGpu},
        {"Show the GPU's dispatches", kNeedGpu},
        {"Open a GPU dump\xE2\x80\xA6", kNeedGpu},
        {"Dump the GPU's waves", kNeedGpu},
        {"Dump a batch job's GPU waves", kNeedGpu},
        {"Show the GPU machine's report", kNeedGpu},
        {"Show the trace's GPU memory", kNeedGpu},
        {"Show a Triton kernel's GPU code\xE2\x80\xA6", kNeedGpu},
        {"Show the partition table (ESP-IDF)", kNeedEsp},
        {"Read the NVS from the board (ESP-IDF)", kNeedEsp},
        {"Show an NVS image\xE2\x80\xA6", kNeedEsp},
        {"Show the heap trace (ESP-IDF)", kNeedEsp},
        {"Show the ULP programs (ESP-IDF)", kNeedEsp},
        {"Simulate the board in Wokwi", kNeedMcu},
        {"Run a Wokwi scenario\xE2\x80\xA6", kNeedMcu},
        {"Watch the ULP's variables live (ESP-IDF)", kNeedEsp},
        {"Check secure boot and flash encryption (ESP-IDF)", kNeedEsp},
        {"Make a secure boot signing key (espsecure)", kNeedEsp},
        {"Build the filesystem image\xE2\x80\xA6", kNeedMcu},
        {"Flash the filesystem image", kNeedMcu | kNeedReady},
        {"Show a filesystem image\xE2\x80\xA6", kNeedMcu},
        {"Read the filesystem from the board (ESP-IDF)", kNeedEsp},
        {"Sign the image (MCUboot)\xE2\x80\xA6", kNeedMcu},
        {"Show an MCUboot image\xE2\x80\xA6", kNeedMcu},
        {"Read the MCUboot slots from the board\xE2\x80\xA6", kNeedMcu},
        {"Check the TrustZone images (secure and non-secure)\xE2\x80\xA6", kNeedMcu},
        {"Stop when a HIP call fails (on or off)", kNeedGpu},
        {"Show the fault report", kNeedMcu},
        {"Show the peripherals", kNeedMcu},
        {"Probe this (its value beside the code while the board runs)", kNeedMcu},
        {"Remove the probes", kNeedMcu},
        {"Show where the bytes are", kNeedMcu},
        {"Read the flash back and compare", kNeedMcu | kNeedReady},
        {"Show the test's waves", kNeedHdl},
};

}  // namespace

// The words of the names a command had (kRenamed) that its name now has
// not, after a space each: the command search finds it by them too
// ("toggle soft wrap"), and only by them, the longer ones (not by every
// letter of the old name over again, which fuzzy matching finds too much in).
std::string command_former_names(std::string_view title) {
    auto words = [](std::string_view s) {
        std::vector<std::string> out;
        std::string w;
        for (const char ch : s) {
            if (std::isalnum(static_cast<unsigned char>(ch))) w += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            else if (!w.empty()) out.push_back(std::move(w)), w.clear();
        }
        if (!w.empty()) out.push_back(std::move(w));
        return out;
    };
    const std::vector<std::string> has = words(title);
    std::string out;
    for (const auto& [was, now] : kRenamed)
        if (now == title)
            for (const std::string& w : words(was))
                if (w.size() > 3 && std::ranges::find(has, w) == has.end() && out.find(" " + w) == std::string::npos) out += " " + w;  // (not "or not": short words find too much)
    return out;
}

// A chord in words, as the docs (docs/commands.md) write them: "Cmd+Shift+P", "Ctrl+`".
std::string App::chord_text(SDL_Keycode key, SDL_Keymod mod) {
    const bool mac = kPrimaryMod == SDL_KMOD_GUI;
    const u8 m = mods_of(mod);
    std::string s;
    if (!mac && (mod & SDL_KMOD_GUI)) s += "Super+";  // (no command has it: keys looked up in the command search may)
    if (m & kP) s += mac ? "Cmd+" : "Ctrl+";
    if (m & kC) s += "Ctrl+";
    if (m & kA) s += mac ? "Option+" : "Alt+";
    if (m & kS) s += "Shift+";
    std::string name = SDL_GetKeyName(key);
    if (name == "Return") name = "Enter";
    else if (name == "Escape") name = "Esc";
    else if (name == "PageUp") name = "PageUp";
    s += name.empty() ? "?" : name;
    return s;
}

struct App::Commands {
    struct Command {
        std::string title;
        std::vector<Chord> keys;
        bool here = false;              // its keys are handled by command_key
        std::function<void()> run;      // none: its first chord is sent through on_key
        bool waves = false;             // the wave tab's: listed only while one is in front
        bool term = false;              // a terminal's: listed only while one is in front (its keys are the terminal's own: termtabs.cpp)
        bool cells = false;             // a "# %%" cell's: listed only for a notebook or a file of a language with cells (Python, Julia, R, MATLAB)
        u32 needs = 0;                  // what it needs to be offered (App::CommandNeed: kNeeds below, and the three above)
        std::function<int()> state{};    // one that turns something on or off: whether it is on (the command search says)
        std::vector<Chord> builtin{};    // the keys blit gives it (`keys` are init.lua's blit.keys where it set them)
        bool user = false;              // its keys are init.lua's: command_key runs it by them, whoever handled them before
    };
    std::vector<Command> all;
    bool rebound = false;  // init.lua's blit.keys changed some
    std::unordered_map<std::string_view, u32> by_title;  // (each title's place in `all`, made once the list is)
    // The side panel's tabs a command shows (the panel's own numbers are one
    // more: its first tab, Files, has a command of its own).
    enum : int { kNone = -1, kProblems, kGit, kProfile, kDebug, kBuild };
    static void show_tab(App& a, int tab, bool toggle);
    static void find_next(App& a, bool forward);
    static bool git_ready(App& a);
};

// A side panel tab's key shows that tab, and pressed again while that tab
// has the keyboard, gives the keyboard back to the text (as Cmd+Shift+E does
// for the Files tab).
void App::Commands::show_tab(App& a, int tab, bool toggle) {
    if (toggle && a.panel_has_keyboard() && a.panel_tab() == static_cast<u32>(tab) + 1) {
        a.panel_focus(false);
        return;
    }
    switch (tab) {
        case kProblems: a.panel_show_problems(); break;
        case kGit: a.panel_show_git(); break;
        case kProfile: a.panel_show_profile(); break;
        case kDebug: a.panel_show_debug(); break;
        default: a.panel_show_build(); break;
    }
}

// Whether there is a repository for git's commands to act on; if not, the
// bottom line says why.
bool App::Commands::git_ready(App& a) {
    if (!a.cfg_.git) a.notify("Git is off (git.enabled in Settings)");
    else if (const GitSummary s = a.git().summary(); !s.repo) s.missing.empty() ? a.notify("The project folder is not a git repository") : a.notify(s.missing, 1);
    else return true;
    return false;
}

// The next (or previous) match of what was looked for in the file: Vim's n
// and N with modes; without them, what the find box looked for, from the
// selection on, round the ends, and chosen.
void App::Commands::find_next(App& a, bool forward) {
    Doc& d = *a.pane_->doc;
    if (!d.has_own_text()) return;
    if (a.panel_has_keyboard()) a.panel_focus(false);
    Editor& ed = d.ed;
    a.lsp().lsp_close(LspFeature::kPopAll);
    if (a.cfg_.modal) {
        a.vim_attach();
        const char* keys = forward ? "n" : "N";
        if (a.vim_->mode() == Vim::kCommand) {
            // A search being typed is looked for (Enter); a command line is left alone.
            const std::string line = a.vim_->status();
            if (line.empty() || (line[0] != '/' && line[0] != '?')) return;
            keys = forward ? "<CR>" : "<CR>N";
        } else if (a.vim_->mode() == Vim::kInsert || a.vim_->mode() == Vim::kReplace) {
            keys = forward ? "<C-o>n" : "<C-o>N";  // (and on typing there)
        }
        a.vim_->keys(ed, keys);
        a.vim_after(Vim::kHandled);
        return;
    }
    a.finding().file_step(forward ? 1 : -1);
}

void App::commands_create() {
    commands_ = std::make_shared<Commands>();
    std::vector<Commands::Command>& c = commands_->all;
    // Where Cmd is the editor's own key, Ctrl is free for keys of its own;
    // elsewhere Ctrl is the editor's (a chord written with Ctrl is that
    // key), and the keys of a Mac's Cmd+G go to F3.
    const bool mac = kPrimaryMod == SDL_KMOD_GUI;
    const u8 ctl = mac ? kC : kP;
    auto key = [](SDL_Keycode k, u8 m = 0) { return Chord{k, mac || !(m & kC) ? m : static_cast<u8>((m & ~kC) | kP)}; };
    // Where Vim's modes may have a command's Ctrl key (kCtrlShared, and
    // docs/commands.md's "Keys without Cmd"), the keys it has there too.
    auto also = [&](std::vector<Chord> keys, std::initializer_list<Chord> more) {
        if (kCtrlShared) keys.insert(keys.end(), more);
        return keys;
    };
    // Keys handled elsewhere: run by sending them.
    auto sent = [&](std::string title, std::vector<Chord> keys) { c.push_back({std::move(title), std::move(keys), false, nullptr}); };
    // Keys handled here (or none at all), and what they do.
    auto own = [&](std::string title, std::vector<Chord> keys, std::function<void()> run) { c.push_back({std::move(title), std::move(keys), true, std::move(run)}); };
    auto in_cells = [&](std::string title, std::vector<Chord> keys, std::function<void()> run) {
        Commands::Command cmd{std::move(title), std::move(keys), true, std::move(run)};
        cmd.cells = true;
        c.push_back(std::move(cmd));
    };
    // A side panel tab, shown (or, its key again, left).
    auto tab = [&](std::string title, std::vector<Chord> keys, int which) {
        own(std::move(title), std::move(keys), [this, which] { Commands::show_tab(*this, which, true); });
    };
    // A git action, as the Git tab has it: the Git tab shows how it goes.
    auto git_action = [&](std::string title, std::string_view action) {
        own(std::move(title), {}, [this, action] {
            if (!Commands::git_ready(*this)) return;
            Commands::show_tab(*this, Commands::kGit, false);
            git().command(action, {});
        });
    };
    // One that asks for a name first, in the box that finds things.
    auto git_named = [&](std::string title, std::string prompt, std::string_view action) {
        own(std::move(title), {}, [this, prompt, action] {
            if (!Commands::git_ready(*this)) return;
            find_choose(kFindInput, prompt, {}, [this, action](const std::string& name) {
                if (name.empty()) return;
                Commands::show_tab(*this, Commands::kGit, false);
                git().command(action, name);
            });
        });
    };
    // Files.
    sent("New file", {key(SDLK_N, kP), key(SDLK_T, kP)});
    sent("Open a file\xE2\x80\xA6", also({key(SDLK_O, kP)}, {key(SDLK_O, kA)}));
    own("Open a folder\xE2\x80\xA6", {key(SDLK_O, kP | kS)}, [this] {
        if (!desktop().native_dialog(kFindFolder)) find_open(kFindFolder);
    });
    own("Add a folder beside the project\xE2\x80\xA6", {}, [this] { session_folders().add(); });
    own("Remove a folder added beside the project\xE2\x80\xA6", {}, [this] { session_folders().remove(); });
    own("Open a folder in a new window\xE2\x80\xA6", {}, [this] { session_folders().window(); });
    // (From a remote project's window too: its folders are this machine's, not the server's.)
    own("Open a folder on this machine\xE2\x80\xA6", {}, [this] {
        const char* home = std::getenv("HOME");
        find_open(kFindFolder, std::string(home && *home ? home : "/") + "/");
    });
    own("Extract the archive chosen in Files to\xE2\x80\xA6", {}, [this] { archives().extract_to(panel_selected()); });
    own("New project\xE2\x80\xA6", {key(SDLK_N, kP | kA)}, [this] { project_anywhere(); });
    own("Connect to a server\xE2\x80\xA6", {}, [this] { find_open(kFindFolder, "ssh://"); });
    own("Reconnect to the servers that dropped", {}, [this] { remote().reconnect(); });
    own("Stop the agent on the server", {}, [this] { remote().stop_agent(); });
    own("Show the remote log", {}, [this] { remote().log(); });
    own("Open in the dev container", {}, [this] { dev_container().open(false); });
    own("Rebuild the dev container", {}, [this] { dev_container().open(true); });
    sent("Save", {key(SDLK_S, kP)});
    own("Save as\xE2\x80\xA6", {key(SDLK_S, kP | kS)}, [this] { save_as(); });
    own("Save a copy on this machine\xE2\x80\xA6", {}, [this] { remote().copy_pick(true); });
    own("Save a copy on another machine\xE2\x80\xA6", {}, [this] { remote().copy_pick(false); });
    own("Slurm: Submit the file as a job", {}, [this] { slurm().job_submit(); });
    own("Edit the folder as text", {}, [this] { dired().here(); });
    own("Save all", {key(SDLK_S, kP | kA)}, [this] { save_all(); });
    own("Save with sudo", {}, [this] { desktop().save_sudo(); });
    sent("Close the tab", also({key(SDLK_W, kP)}, {key(SDLK_F4, kP)}));
    sent("Settings", {key(SDLK_COMMA, kP)});
    own("Open init.lua", {}, [this] { open_config(); });
    own("Check for updates", {}, [this] { updates().check(true); });
    own("Choose a theme\xE2\x80\xA6", {}, [this] { theme_choose(); });
    sent("Quit", {key(SDLK_Q, kP)});
    // Finding.
    own("Command search", {key(SDLK_P, kP | kS)}, [this] { palette_open(); });
    c.push_back({"Command search: find by keys", {key(SDLK_K, kA)}, false, [this] { palette_keys(); }});  // (its key is the box's own)
    sent("Go to file", {key(SDLK_P, kP)});
    // A line of the file in front: Go to file with ":" typed (Ctrl+G, as
    // VS Code has it; blit's Vim has no use for Ctrl+G, and :120 and 120G
    // do it there too).
    own("Go to line\xE2\x80\xA6", {key(SDLK_G, kC)}, [this] {
        if (panel_has_keyboard()) panel_focus(false);
        find_open(kFindNames, ":");
    });
    // Comments, without Vim's gc: the lines the selection is on, or the cursor's.
    own("Comment or uncomment the lines", {key(SDLK_SLASH, kP)}, [this] { comment_lines(); });
    sent("Search in files", {key(SDLK_F, kP | kS)});
    own("Find in this file", also({key(SDLK_F, kP)}, {key(SDLK_F, kA)}), [this] { find_in_file(); });
    own("Replace in this file", {key(SDLK_F, kP | kA)}, [this] { find_in_file(true); });
    own("Replace in files", {key(SDLK_H, kP | kS)}, [this] { finding().replace_in_files(); });
    // Pinned files: up to four per project folder (blit.opt.pins.max more), the first four each on a key of its own (g1 to g4 in Normal mode too, kVimCommands).
    own("Pin this file (or unpin it)", {key(SDLK_0, kA)}, [this] { pin_toggle(); });
    own("Edit the pinned files", {}, [this] { pins_edit(); });
    for (u32 n = 1; n <= 4; ++n) own("Go to pinned file " + std::to_string(n), {key(static_cast<SDL_Keycode>(SDLK_0 + n), kA)}, [this, n] { pin_go(n - 1); });
    // (Their keys work while a find box is open, and are its own then: Option
    // and a letter types a character everywhere else.)
    c.push_back({"Find: regular expressions on or off", {key(SDLK_R, kA)}, false, [this] { finding().toggle(kToggleRegex); }});
    c.push_back({"Find: match case on or off", {key(SDLK_C, kA)}, false, [this] { finding().toggle(kToggleCase); }});
    c.push_back({"Find: whole words on or off", {key(SDLK_W, kA)}, false, [this] { finding().toggle(kToggleWord); }});
    // (These keys only in the box: Option and the letter types a character elsewhere.)
    own("Replace: keep each match's case (on or off)", {}, [this] { finding().toggle(kToggleKeepCase); });
    own("Search in files: leave vendored code out (on or off)", {}, [this] { finding().toggle(kToggleVendor); });
    own("Search in files: only some files (globs)", {}, [this] { finding().globs(); });
    own("Search in files: in the changed files", {}, [this] { finding().scope(kScopeChanged); });
    own("Search in files: in the open files", {}, [this] { finding().scope(kScopeOpen); });
    own("Search in files: in every file", {}, [this] { finding().scope(kScopeAll); });
    own("Search in files: in a folder\xE2\x80\xA6", {}, [this] {
        const std::string* root = panel_root();
        find_choose(kFindFolder, "Search in", (root ? *root : default_workdir()) + "/", [this](const std::string& path) {
            if (!path.empty()) finding().scope(kScopeFolder, path);
        });
    });
    own("Find the next match", {mac ? key(SDLK_G, kP) : key(SDLK_F3)}, [this] { Commands::find_next(*this, true); });
    own("Find the previous match", {mac ? key(SDLK_G, kP | kS) : key(SDLK_F3, kS)}, [this] { Commands::find_next(*this, false); });
    // (Or of the references found, while their list is the last one made.)
    own("Go to the next hit of Search in files", {key(SDLK_F4)}, [this] { if (!lsp().lsp_step(1)) finding().step(1); });
    own("Go to the previous hit of Search in files", {key(SDLK_F4, kS)}, [this] { if (!lsp().lsp_step(-1)) finding().step(-1); });
    // Results as a tab (appresults.cpp): ] [ Enter and dd there; a search's replace in the hits left; the lines edited in place.
    own("Open Search in files' hits as a tab", {}, [this] { results_open(0); });
    own("Open the references as a tab", {}, [this] { results_open(1); });
    // The quickfix list (appnav.cpp): Search in files' hits, the build's problems or a structural search's matches, gone through as Vim's ]q [q.
    own("Quickfix: next entry", {}, [this] { qf_step(1); });
    own("Quickfix: previous entry", {}, [this] { qf_step(-1); });
    own("Quickfix: first entry", {}, [this] { qf_step(-1, true); });
    own("Quickfix: last entry", {}, [this] { qf_step(1, true); });
    own("Quickfix: open the list", {}, [this] { qf_open(); });
    own("Quickfix: close the list", {}, [this] { qf_close(); });
    own("Quickfix: the build's problems", {}, [this] {
        qf_from_problems();
        if (qf_.title != "Problems") notify("The build found no problems in files");
        else qf_open();
    });
    // Structural search (ast-grep, or its other name sg) and git's history.
    own("Structural search\xE2\x80\xA6", {}, [this] { structural_search(false); });
    own("Structural replace\xE2\x80\xA6", {}, [this] { structural_search(true); });
    own("Git: Commits that added or removed text\xE2\x80\xA6", {}, [this] { git_pickaxe(false); });
    own("Git: Commits whose changes match a regular expression\xE2\x80\xA6", {}, [this] { git_pickaxe(true); });
    own("Git: Search in files at a revision\xE2\x80\xA6", {}, [this] { git_grep_rev(); });
    own("Allow editing this vendored file", {}, [this] { vendor_allow(); });
    own("Open the call hierarchy as a tab", {}, [this] { results_open(2); });
    own("Open the problems as a tab", {}, [this] { results_open(3); });
    own("Replace in the hits left", {}, [this] { results_replace(); });
    own("Edit the results in place", {}, [this] { results_edit(); });
    // Editing.
    sent("Undo", {key(SDLK_Z, kP)});
    sent("Redo", {key(SDLK_Z, kP | kS), key(SDLK_Y, kP)});
    sent("Cut", also({key(SDLK_X, kP)}, {key(SDLK_X, kP | kS)}));
    sent("Copy", also({key(SDLK_C, kP)}, {key(SDLK_C, kP | kS)}));
    sent("Paste", also({key(SDLK_V, kP)}, {key(SDLK_V, kP | kS)}));
    sent("Select all", also({key(SDLK_A, kP)}, {key(SDLK_A, kP | kS)}));
    // The view.
    sent("Show or hide the side panel", also({key(SDLK_B, kP)}, {key(SDLK_B, kA)}));
    sent("Show Files", {key(SDLK_E, kP | kS)});
    tab("Show Problems", {key(SDLK_M, kP | kS)}, Commands::kProblems);
    tab("Show Git", {key(SDLK_G, ctl | kS)}, Commands::kGit);
    tab("Show Profile", {key(SDLK_R, kP | kS)}, Commands::kProfile);
    sent("Show or hide who changed each line (git blame)", {key(SDLK_B, kP | kA)});
    sent("Make the text bigger", {key(SDLK_EQUALS, kP)});
    sent("Make the text smaller", {key(SDLK_MINUS, kP)});
    sent("Reset text size", {key(SDLK_0, kP)});
    // The interface's size (the bars, panels, menus and messages), the text
    // as it is: look.ui_scale, kept for this run (init.lua keeps it).
    auto ui_size = [this](float to) {
        to = std::clamp(std::round(to * 20) / 20, 0.75f, 2.5f);
        char num[16];
        std::snprintf(num, sizeof num, "%g", static_cast<double>(to));
        if (const std::string wrong = script_set("look.ui_scale", num, "command"); !wrong.empty()) return notify(wrong, kError);
        notify("The interface at " + std::to_string(static_cast<int>(std::lround(to * 100))) + "% (blit.opt.look.ui_scale = " + num + " in init.lua keeps it)");
        dirty_ = true;
    };
    own("Make the interface bigger", {}, [this, ui_size] { ui_size(cfg_.ui_scale + 0.1f); });
    own("Make the interface smaller", {}, [this, ui_size] { ui_size(cfg_.ui_scale - 0.1f); });
    own("Reset the interface size", {}, [ui_size] { ui_size(1); });
    // (One split's own text size, the window's keys with Option or Alt: appzoom.cpp.)
    own("Make this split's text bigger", {key(SDLK_EQUALS, kP | kA)}, [this] { pane_zoom_step(1); });
    own("Make this split's text smaller", {key(SDLK_MINUS, kP | kA)}, [this] { pane_zoom_step(-1); });
    own("Reset this split's text size", {key(SDLK_0, kP | kA)}, [this] { pane_zoom_step(0); });
    // Tabs.
    sent("Go to the next tab", also({key(SDLK_TAB, kC), key(SDLK_RIGHTBRACKET, kP | kS)}, {key(SDLK_PAGEDOWN, kC)}));
    sent("Go to the previous tab", also({key(SDLK_TAB, kC | kS), key(SDLK_LEFTBRACKET, kP | kS)}, {key(SDLK_PAGEUP, kC)}));
    sent("Go to the last tab", {key(SDLK_9, kP)});
    for (int n = 1; n <= 8; ++n) sent("Go to tab " + std::to_string(n), {key(static_cast<SDL_Keycode>(SDLK_0 + n), kP)});
    // (Keys a MacBook has first: it has no Page Up or Page Down.)
    own("Move the tab left", {key(SDLK_LEFTBRACKET, kP | kA | kS), key(SDLK_PAGEUP, kC | kS)}, [this] { tab_shift(-1); });
    own("Move the tab right", {key(SDLK_RIGHTBRACKET, kP | kA | kS), key(SDLK_PAGEDOWN, kC | kS)}, [this] { tab_shift(1); });
    // Splits.
    sent("Split to the right", {key(SDLK_BACKSLASH, kP)});
    sent("Split below", {key(SDLK_BACKSLASH, kP | kS)});
    sent("Close the split", {key(SDLK_W, kP | kS)});
    // (Off a Mac the desktop often has Ctrl+Alt+arrows for its workspaces,
    // GNOME's, Xfce's, Cinnamon's: Alt+Shift with Vim's h j k l goes there too;
    // plain Alt+K is the command search's find by keys.)
    auto go = [&](SDL_Keycode arrow, SDL_Keycode letter) { return mac ? std::vector<Chord>{key(arrow, kP | kA)} : std::vector<Chord>{key(arrow, kP | kA), key(letter, kA | kS)}; };
    own("Go to the split on the left", go(SDLK_LEFT, SDLK_H), [this] { focus_towards(kEdgeLeft); });
    own("Go to the split on the right", go(SDLK_RIGHT, SDLK_L), [this] { focus_towards(kEdgeRight); });
    own("Go to the split above", go(SDLK_UP, SDLK_K), [this] { focus_towards(kEdgeTop); });
    own("Go to the split below", go(SDLK_DOWN, SDLK_J), [this] { focus_towards(kEdgeBottom); });
    own("Move the tab to the split on the left", {key(SDLK_LEFT, kP | kA | kS)}, [this] { tab_to_split(kEdgeLeft); });
    own("Move the tab to the split on the right", {key(SDLK_RIGHT, kP | kA | kS)}, [this] { tab_to_split(kEdgeRight); });
    own("Move the tab to the split above", {key(SDLK_UP, kP | kA | kS)}, [this] { tab_to_split(kEdgeTop); });
    own("Move the tab to the split below", {key(SDLK_DOWN, kP | kA | kS)}, [this] { tab_to_split(kEdgeBottom); });
    // (Where every arrow chord is taken, Ctrl+Alt+Shift with H, J, K, L as
    // Vim's arrows: a terminal leaves those to the editor, and Alt+Shift's
    // arrows copy lines, as the Mac's Option+Shift ones do. Vim's Ctrl-W
    // + - < > do it too.)
    auto grow = [&](SDL_Keycode arrow, SDL_Keycode letter) { return mac ? key(arrow, kP | kC) : key(letter, kP | kA | kS); };
    own("Make the split wider", {grow(SDLK_RIGHT, SDLK_L)}, [this] { split_grow(true, 1); });
    own("Make the split narrower", {grow(SDLK_LEFT, SDLK_H)}, [this] { split_grow(true, -1); });
    own("Make the split taller", {grow(SDLK_DOWN, SDLK_J)}, [this] { split_grow(false, 1); });
    own("Make the split shorter", {grow(SDLK_UP, SDLK_K)}, [this] { split_grow(false, -1); });
    own("Make the splits the same size", {}, [this] { splits_equal(); });
    own("Give the split the whole window (on or off)", {}, [this] { split_fill(); });
    own("Close the other splits", {}, [this] { split_only(); });
    // Windows (appwindows.cpp).
    own("Move the tab to a new window", {}, [this] { window_new(); });
    own("Move the tab to the first window", {}, [this] { window_tab_home(); });
    // Code.
    sent("Show completions", {key(SDLK_SPACE, kC)});
    sent("Show the function's parameters", {key(SDLK_SPACE, kC | kS)});
    sent("Show what this is", also({key(SDLK_I, kP)}, {key(SDLK_I, kP | kS)}));
    sent("Go to the definition", {key(SDLK_F12)});
    sent("Find references", {key(SDLK_F12, kS)});
    own("Go to the implementation", {key(SDLK_F12, kP)}, [this] { lsp().lsp_places(Lsp::kImplementation); });
    own("Go to the type definition", {key(SDLK_F12, kP | kS)}, [this] { lsp().lsp_places(Lsp::kTypeDefinition); });
    own("Peek the definition", {key(SDLK_F12, kA | kS)}, [this] { lsp().peek_open(); });
    own("Go to the declaration", {}, [this] { lsp().lsp_places(Lsp::kDeclaration); });
    own("Switch between header and source", {key(SDLK_F12, kA)}, [this] { lsp().lsp_switch_header(); });
    own("Go to the test, header or binding file\xE2\x80\xA6", {}, [this] { other_file_open(); });
    own("Find the Python name of this C++", {}, [this] { bindings_python_name(); });
    own("Show the file's outline", {key(SDLK_O, kP | kA)}, [this] { lsp().lsp_outline(); });
    own("Go to a symbol in the project", {key(SDLK_P, kP | kA)}, [this] { lsp().lsp_find_symbols(); });
    own("Reopen the last finder", {}, [this] { find_resume(); });
    own("Search everywhere", also({key(SDLK_K, kP)}, {key(SDLK_K, kP | kS)}), [this] { find_everywhere(); });  // (Ctrl+K is Vim's in Normal mode)
    // (Where there is no fourth key to hold with the arrows, Alt+Shift with
    // + and -: every Alt+Shift, Ctrl and Ctrl+Alt arrow is taken there.)
    own("Expand the selection", {mac ? key(SDLK_RIGHT, kP | kS | kC) : key(SDLK_EQUALS, kA | kS)}, [this] { select_grow(true); });
    own("Move the lines up", {key(SDLK_UP, kA)}, [this] { lines_move(-1); });
    own("Move the lines down", {key(SDLK_DOWN, kA)}, [this] { lines_move(1); });
    own("Copy the lines down", {key(SDLK_DOWN, kA | kS)}, [this] { lines_copy(1); });
    own("Copy the lines up", {key(SDLK_UP, kA | kS)}, [this] { lines_copy(-1); });
    own("Fold the block at the cursor", {key(SDLK_LEFTBRACKET, kP | kA)}, [this] { fold_close(); });
    own("Unfold the block at the cursor", {key(SDLK_RIGHTBRACKET, kP | kA)}, [this] { fold_open(); });
    own("Fold or unfold the block at the cursor", {}, [this] { fold_toggle(); });
    own("Fold every block", {}, [this] { fold_all(true); });
    own("Unfold every block", {}, [this] { fold_all(false); });
    own("Shrink the selection", {mac ? key(SDLK_LEFT, kP | kS | kC) : key(SDLK_MINUS, kA | kS)}, [this] { select_grow(false); });
    sent("Rename the symbol\xE2\x80\xA6", {key(SDLK_F2)});
    sent("Format the file, or the selected lines", {key(SDLK_F, kA | kS)});
    own("Format the lines changed since the last commit", {}, [this] { format_changed(); });
    sent("Fixes and refactorings here (code actions)", {key(SDLK_RETURN, kA)});  // (Cmd+. stops the build)
    own("Show the calls to this function", {}, [this] { lsp().hier_show(Lsp::kCallsIn); });
    own("Show the calls from this function", {}, [this] { lsp().hier_show(Lsp::kCallsOut); });
    own("Show the supertypes of this type", {}, [this] { lsp().hier_show(Lsp::kSupertypes); });
    own("Show the subtypes of this type", {}, [this] { lsp().hier_show(Lsp::kSubtypes); });
    sent("Go back", {mac ? key(SDLK_MINUS, kC) : key(SDLK_LEFT, kA)});
    sent("Go forward", {mac ? key(SDLK_MINUS, kC | kS) : key(SDLK_RIGHT, kA)});
    own("Install the grammar for this file's language", {}, [this] { grammar_install(); });
    own("Install a missing program\xE2\x80\xA6", {}, [this] { installs().list(); });
    own("Organize imports", {}, [this] { lsp().lsp_source_action("source.organizeImports"); });
    own("Fix all in file", {}, [this] { lsp().lsp_source_action("source.fixAll"); });
    own("Restart the language server", {}, [this] { lsp().lsp_restart(); });
    own("Restart this file's language server", {}, [this] { lsp().lsp_restart_one(); });
    own("Show the language server's log", {}, [this] { lsp().lsp_log(); });
    own("Show the schematic", {}, [this] { hdl().schematic_open(); });
    own("Show the state machines", {}, [this] { hdl().schematic_open(true); });
    own("Show the name at the cursor in the schematic", {}, [this] { hdl().schematic_here(); });
    own("Copy as WaveDrom", {}, [this] { wave_copy_wavedrom(); });
    own("Waves: compare with another wave tab\xE2\x80\xA6", {}, [this] { wave_compare_pick(); });
    c.back().waves = true;  // (only with waves in front, as the wave tab's own)
    own("Show the design hierarchy", {}, [this] { hdl().hdl_hierarchy(); });
    own("Show the block diagram (instances and the bundles between them)", {}, [this] { hdl().hdl_blocks_show(); });
    own("Show the clock domains and their crossings", {}, [this] { hdl().hdl_cdc_show(); });
    own("Show the block design\xE2\x80\xA6", {}, [this] { hdl().bd_show(); });
    own("Add the signal at the cursor to the waves", {}, [this] { hdl().hdl_wave_add_here(); });
    own("Show the drivers and loads of the signal at the cursor", {}, [this] { hdl().hdl_drivers_here(); });
    // SystemVerilog verification (appsv.cpp).
    own("Choose the simulation configuration\xE2\x80\xA6", {}, [this] { sv().config_pick(); });
    own("Edit the simulation configurations", {}, [this] { sv().config_edit(); });
    own("Run the simulation\xE2\x80\xA6", {}, [this] { sv().run_ask(); });
    own("Profile the simulation (Verilator)", {}, [this] { sv().profile(); });
    own("Show the HDL cores (FuseSoC, Bender)", {}, [this] { hdl_pkg().cores_show(); });
    own("Show the C++ module graph", {}, [this] { cxx_modules().show(); });
    own("Build with profile-guided optimization (PGO, BOLT)", {}, [this] { builds().build_when_ready([this] { pgo().run(); }); });  // (the folder's run configurations read first)
    own("Go to the imported module", {}, [this] { cxx_modules().go(); });
    own("Run the SPICE netlist (ngspice)", {}, [this] { spice().run(); });
    own("Show the schematic (KiCad)", {}, [this] { kicad().show(); });
    own("Run mutation testing (mutmut, mull)", {}, [this] { mutation().run(); });
    own("Show a mutation report (Stryker, mull)", {}, [this] { mutation().report_open(); });
    own("Check the schematic against the CubeMX pins (KiCad)", {}, [this] { kicad().check(); });
    own("Make a simulation configuration from a core\xE2\x80\xA6", {}, [this] { hdl_pkg().core_sim(); });
    own("Fetch the HDL dependencies (bender, fusesoc)", {}, [this] { hdl_pkg().deps_fetch(); });
    own("Run a regression\xE2\x80\xA6", {}, [this] { sv().regress_pick(); });
    own("Stop the regression", {}, [this] { sv().regress_stop(); });
    own("Show a kept regression run\xE2\x80\xA6", {}, [this] { sv().regress_runs(); });
    own("Open a simulation log\xE2\x80\xA6", {}, [this] { sv().log_pick(); });
    own("Show the assertions", {}, [this] { sv().asserts_here(); });
    own("Load functional coverage\xE2\x80\xA6", {}, [this] { sv().cov_pick(); });
    own("Show the UVM class hierarchy", {}, [this] { sv().uvm_classes(); });
    own("Show the UVM factory overrides", {}, [this] { sv().uvm_factory(); });
    own("Trace uvm_config_db's sets and gets", {}, [this] { sv().uvm_config_db(); });
    own("Show the UVM TLM connections", {}, [this] { sv().uvm_tlm(); });
    own("Show the constraints of the class at the cursor", {}, [this] { sv().rand_here(); });
    own("Open a register map\xE2\x80\xA6", {}, [this] { sv().regs_pick(); });
    own("Write the register map as a UVM package", {}, [this] { sv().regs_write(false); });
    own("Write the register map as a C header", {}, [this] { sv().regs_write(true); });
    own("Trace the X at the waves' cursor back", {}, [this] { sv().xtrace(); });
    own("Why does the signal have this value at the waves' cursor?", {}, [this] { sv().why_failed(); });
    own("Show the valid/ready throughput of the handshakes in the waves", {}, [this] { sv().flow(); });
    own("Show the files that change together", {}, [this] { arch().coupling_show(); });
    own("Show the dependency structure matrix", {}, [this] { arch().dsm_show(); });
    own("Check the architecture against its sketch", {}, [this] { arch().reflexion_show(); });
    own("Show the hotspot map", {}, [this] { arch().hotspots_show(); });
    own("Check the docs' code references", {}, [this] { arch().docs_check(); });
    own("Go to the decision record named here", {}, [this] { arch().adr_go(); });
    own("Show the code that cites this decision", {}, [this] { arch().adr_cited(); });
    own("Show the pipeline diagram from the waves", {}, [this] { sv().pipeline(); });
    own("Explain the failed assertion in the waves", {}, [this] { sv().explain(); });
    own("Insert an instance of a module\xE2\x80\xA6", {}, [this] { hdl().hdl_insert_instance(); });
    own("Connect the instance's ports to same-named signals", {}, [this] { hdl().hdl_connect_ports(false); });
    own("Add the instance's missing ports", {}, [this] { hdl().hdl_connect_ports(true); });
    own("Go to the port's declaration in the RTL", {}, [this] { pins().xdc_goto_port(true); });
    own("Import a Vivado project (.xpr)\xE2\x80\xA6", {}, [this] { fpga_gen().fpga_import_xpr(); });
    own("Make a clock (MMCM)\xE2\x80\xA6", {}, [this] { fpga_gen().fpga_clock_wizard(); });
    own("Regenerate the IP (.xci)", {}, [this] { fpga_gen().fpga_ip_regenerate(); });
    own("Mark the signal for debug", {}, [this] { fpga_gen().hdl_mark_debug(); });
    own("Set up an ILA for the signals marked for debug\xE2\x80\xA6", {}, [this] { fpga_gen().hdl_ila_setup(); });
    own("Run this testbench", {}, [this] { fpga_gen().hdl_run_testbench(); });
    own("Fuzz the design with coverage (Verilator)\xE2\x80\xA6", {}, [this] { fuzz().hdl_fuzz(); });
    own("Rerun the simulation on each save (on or off)", {}, [this] { sim_runs().on_save_toggle(); });
    own("Write a testbench for a module\xE2\x80\xA6", {}, [this] { fpga_gen().hdl_testbench(); });
    own("Go to page\xE2\x80\xA6", {}, [this] { pdfs().page_ask(); });
    own("CI: Show the runs", {}, [this] { ci().runs(); });
    own("Query this database in a buffer", {}, [this] { tables().sql_buffer_open(); });
    own("Show as a tree", {}, [this] { json_trees().tree_open(); });
    own("Show the system log", {}, [this] { system_log().open(); });
    own("Read the file as a log", {}, [this] { system_log().file_open(); });
    own("Show the containers", {}, [this] { container_tabs().open(); });
    own("Show the machine", {}, [this] { machine().choose(); });
    own("Compare the bytes with another file\xE2\x80\xA6", {}, [this] { hexdiffs().pick(true); });
    own("Compare with another file\xE2\x80\xA6", {}, [this] { hexdiffs().pick(false); });
    own("Search the documentation\xE2\x80\xA6", {}, [this] { docs().search(); });
    own("Search the document library\xE2\x80\xA6", {}, [this] { doc_library().search(); });
    own("Find the pack for this chip\xE2\x80\xA6", {}, [this] { packs().find(); });
    own("Download a DevDocs set\xE2\x80\xA6", {}, [this] { dev_docs().choose(); });
    own("Search the docsets\xE2\x80\xA6", {}, [this] { docset_pages().search(); });
    own("Choose the CMake configuration\xE2\x80\xA6", {}, [this] { cmake().choose(); });
    own("Git: Re-stage the hook's fixes and commit again", {}, [this] { py_tools().git_hook_again(); });
    own("Git: Issues\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) issues().list();
    });
    own("Git: Comment on the issue\xE2\x80\xA6", {}, [this] { issues().tell("comment"); });
    own("Git: Close the issue\xE2\x80\xA6", {}, [this] { issues().tell("close"); });
    own("Git: Open the issue again", {}, [this] { issues().tell("reopen"); });
    own("Git: New issue\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) issues().create();
    });
    own("Git: Make a pull request of this branch\xE2\x80\xA6", {}, [this] { prs().create(); });
    own("Git: Comment on the pull request\xE2\x80\xA6", {}, [this] { prs().tell("comment"); });
    own("Git: Approve the pull request", {}, [this] { prs().tell("approve"); });
    own("Git: Ask for changes to the pull request\xE2\x80\xA6", {}, [this] { prs().tell("request-changes"); });
    own("Git: Merge the pull request\xE2\x80\xA6", {}, [this] { prs().tell("merge"); });
    own("Git: Add a line comment to the pending review\xE2\x80\xA6", {}, [this] { prs().pending_add(); });
    own("Git: Send the pending review\xE2\x80\xA6", {}, [this] { prs().pending_submit(); });
    own("Run the CI run's failed jobs again", {}, [this] { ci().rerun(false); });
    own("CI: Cancel the run", {}, [this] { ci().rerun(true); });
    own("Show the messages", {}, [this] { messages_show(); });  // (each kept whole: :messages)
    own("Mute messages like\xE2\x80\xA6", {}, [this] { mute_choose(); });
    own("Unmute messages\xE2\x80\xA6", {}, [this] { unmute_choose(); });
    // blit's own help: its manual, its keys as they are now, what it is.
    own("Open the manual", {key(SDLK_F1)}, [this] { updates().manual_open({}); });
    own("Show the keys", {}, [this] { keys_show(); });
    own("About blit", {}, [this] { updates().about_show(); });
    // The messages' boxes from the keyboard: shut them (Esc does too, in
    // Normal mode), or press the newest one's button (Install, Trust ...).
    own("Dismiss the messages", {}, [this] {
        if (!toasts_dismiss()) notify("No messages on show");
    });
    own("Press the message's button", {key(SDLK_RETURN, kP | kS)}, [this] {
        if (!toast_act_newest()) notify("No message offers anything");
    });
    own("Show the key conflicts", {}, [this] { keys_conflicts(); });
    own("Trust this folder", {}, [this] { trust_here(); });
    own("Open the project's private settings (.blit/local.lua)", {}, [this] { local_settings_open(); });
    own("Keep the layout as\xE2\x80\xA6", {}, [this] { layout_save_ask(); });
    own("Switch to a layout\xE2\x80\xA6", {}, [this] { layout_choose(); });
    own("Forget a layout\xE2\x80\xA6", {}, [this] { layout_delete_choose(); });
    own("Show blit's own state", {}, [this] { diag().state_show(); });
    own("Stop a background job\xE2\x80\xA6", {}, [this] { jobs_cancel_choose(); });
    own("Show the network log", {}, [this] { diag().net_log_show(); });
    own("Show the language servers", {}, [this] { diag().servers_show(); });
    own("Show a language server's log\xE2\x80\xA6", {}, [this] { diag().servers_choose(); });
    own("Show the files the language servers could not read", {}, [this] { diag().failures_show(); });
    own("Reveal in the file manager", {}, [this] { reveal_in_file_manager(pane_->doc->ed.path); });
    own("Open a man page\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Man page", {}, [this](const std::string& name) { docs().man_open(name); });
    });
    own("Open documentation at an address\xE2\x80\xA6", {}, [this] {
        find_choose(kFindInput, "Address", {}, [this](const std::string& url) { docs().url(url); });
    });
    own("Show the hover in the Docs tab", {}, [this] {
        if (!lsp().hover_to_docs()) notify("No hover open at the cursor", 1);
    });
    own("Run a language server command\xE2\x80\xA6", {}, [this] { lsp().lsp_run_command(); });
    own("Go to the next problem", {key(SDLK_F8)}, [this] { problem_step(1); });
    own("Go to the previous problem", {key(SDLK_F8, kS)}, [this] { problem_step(-1); });
    own("Show the Vulkan spec's statement of the picked problem's VUID", {}, [this] { valid_usage().picked(); });
    // Markdown.
    // (Where Ctrl+Shift+V pastes, as in a terminal: Ctrl+Alt+V.)
    own("Preview beside the file (Markdown, a notebook, or an SVG's picture)", {key(SDLK_V, kCtrlShared ? kP | kA : kP | kS)}, [this] {
        // Cmd+Shift+V: an SVG's picture, a notebook's view (shown or closed),
        // or a Markdown preview (of a Markdown file, or a new one of no
        // language yet). Anything else is refused on the bottom line: a
        // report or a log drawn as Markdown is mangled.
        const Doc& d = *pane_->doc;
        if ((d.image && ImageTabs::source(*d.image)) || (!d.image && !d.md && ImageTabs::is_svg_path(d.ed.path))) images().svg_preview();
        else if (d.nb || MarkdownFeature::notebook(d)) markdown().nb_view_toggle();
        else if (fpga_reports().here()) fpga_reports().tables();  // (an FPGA tool's report: its tables)
        else if (d.has_own_text() && !d.jtree && !d.nb && (d.ed.path.ends_with(".json") || d.ed.path.ends_with(".geojson") || file_language() == "json")) json_trees().tree_open();  // (JSON: as a tree)
        else if (d.has_own_text() && docset_pages().is_markup_path(d.ed.path)) docset_pages().markup_open();  // (reStructuredText, Org, AsciiDoc…: through their programs)
        else if (d.md || (d.has_own_text() && (file_language() == "markdown" || (d.ed.path.empty() && d.lang.empty())))) markdown().open();
        else notify("No preview: " + (!d.title.empty() ? d.title : d.ed.path.empty() ? std::string("untitled") : d.ed.path.substr(d.ed.path.find_last_of('/') + 1)) + " is not Markdown, another markup, a notebook or an SVG");
    });
    own("Distraction-free mode (on or off)", {}, [this] { focus_toggle(kFocusPlain); });
    own("Presentation mode (on or off)", {}, [this] { focus_toggle(kFocusShow); });
    own("Soft wrap (on or off)", {key(SDLK_Z, kA)}, [this] { wrap_toggle(); });
    own("Show the file's local history", {}, [this] { history().show(); });
    own("Show the undo tree", {}, [this] { undo_tree_show(); });
    own("Undo the last change to files (Replace in files, a rename)", {}, [this] { files_undo(); });
    own("Undo in the selection only (later edits elsewhere kept)", {}, [this] { undo_region(); });
    own("Show the clipboard history", {}, [this] { clip_history_show(); });
    own("Calculator\xE2\x80\xA6", {}, [this] { number_tools().calc_open({}); });
    own("Change the number's base (hex, decimal, binary, octal)", {}, [this] { number_tools().cycle(); });
    own("Open the file as hex", {}, [this] { hex_open({}); });
    own("Go to an offset in the hex view\xE2\x80\xA6", {}, [this] { hex_goto(); });
    own("Lay a C struct over the bytes\xE2\x80\xA6", {}, [this] { hex_struct({}); });
    own("Take the struct off the bytes", {}, [this] { hex_unlay(); });
    own("Change the encoding\xE2\x80\xA6", {}, [this] { encodings().pick(); });
    own("Change the line endings\xE2\x80\xA6", {}, [this] { status_pick(1); });
    own("New scratch tab", {}, [this] { tab_new(); });
    own("Highlight this large file anyway", {}, [this] { syntax_force(); });
    own("Show the CSV or TSV file as a table, or as text", {}, [this] { tables().toggle(); });
    own("Compare with disk", {}, [this] { disk_compare(); });
    own("Show the assembly beside the file", {}, [this] { assembly().asm_open(); });
    own("Compile this file", {}, [this] { clang_tools().compile_this_file(); });
    own("Show CMake's cache", {}, [this] { cxx_tools().cmake_cache_show(); });
    own("Debug the CMake configure", {}, [this] { debug().cmake_configure(); });
    own("Show the CMake variable's value", {}, [this] { cxx_tools().cmake_variable_show(); });
    own("Work out the generator expression", {}, [this] { cxx_tools().genex_eval_here(); });
    own("Show the CMake targets and their sources", {}, [this] { cxx_tools().cmake_targets_show(); });
    own("Add this file to a CMake target\xE2\x80\xA6", {}, [this] { cxx_tools().cmake_add_to_target(); });
    own("Install the Conan dependencies", {}, [this] { cxx_tools().conan_install(); });
    own("Inspect an ELF file", {}, [this] { cxx_tools().elf_inspect(); });
    own("Compare two builds' sizes\xE2\x80\xA6", {}, [this] { cxx_tools().elf_compare(); });
    own("Find the library that defines the undefined symbol", {}, [this] { cxx_tools().link_symbol_find(); });
    own("Compare compilers' assembly\xE2\x80\xA6", {}, [this] { assembly().compilers_compare(); });
    own("Add a compiler to the comparison\xE2\x80\xA6", {}, [this] { assembly().compilers_add(); });
    own("Remove the compiler from the comparison", {}, [this] { assembly().compilers_remove(); });
    own("Merge the build's and the language servers' problems, or keep them apart", {}, [this] { problems_merge_toggle(); });
    own("Show this file's compile command", {}, [this] { clang_tools().compile_command_show(); });
    own("Choose the header's context\xE2\x80\xA6", {}, [this] { clang_tools().header_context_pick(); });
    own("Choose the preprocessor defines\xE2\x80\xA6", {}, [this] { clang_tools().define_set_pick(); });
    own("Expand the macro here", {}, [this] { clang_tools().macro_expand_here(); });
    own("Show the struct's layout", {}, [this] { clang_tools().struct_layout_show(); });
    own("Show who includes this file", {}, [this] { clang_tools().includers_show(); });
    own("Show the file's include tree", {}, [this] { clang_tools().include_tree_show(); });
    own("Show the overload's candidates", {}, [this] { clang_tools().overload_table_show(); });
    own("Apply the compiler's fix", {}, [this] { clang_tools().build_fix_apply(); });
    own("Show the problem's line in the build output", {}, [this] { clang_tools().build_output_show(); });
    own("Add the missing #include", {}, [this] { lsp().lsp_actions_only(2); });
    own("Remove the unused #includes", {}, [this] { clang_tools().include_unused_remove(); });
    own("Refactor\xE2\x80\xA6", {}, [this] { lsp().lsp_actions_only(1); });
    own("Rename the symbol, showing each edit\xE2\x80\xA6", {}, [this] { lsp().lsp_rename_preview(); });
    own("Show the file preprocessed beside it", {}, [this] { assembly().asm_open(true); });
    own("Change the compiler's options for the assembly\xE2\x80\xA6", {}, [this] { assembly().asm_options(); });
    own("Show the assembly's names mangled or demangled", {}, [this] { assembly().asm_mangled(); });
    own("Analyze the throughput of the selected instructions (llvm-mca)", {}, [this] { mca().analyze(); });
    own("Run the static analyzer on the file", {}, [this] { assembly().analyze(false); });
    own("Run the static analyzer on the project", {}, [this] { assembly().analyze(true); });
    own("Read the optimisation remarks\xE2\x80\xA6", {}, [this] { cpp_depth().remarks_pick(); });
    own("Show a program's GPU code (ISA)\xE2\x80\xA6", {}, [this] { assembly().isa_binary_pick(); });
    own("Compare the ISA with its build before", {}, [this] { assembly().isa_compare_before(); });
    own("Compare two kernels of the ISA\xE2\x80\xA6", {}, [this] { assembly().isa_compare_kernels(); });
    own("Work out a kernel's occupancy\xE2\x80\xA6", {}, [this] { assembly().isa_occupancy(); });
    own("Show the GPU architectures' figures", {}, [this] { assembly().gpu_specs(); });
    own("Choose the project's ROCm\xE2\x80\xA6", {}, [this] { assembly().gpu_rocm_choose(); });
    own("Choose the GPU architectures to build for\xE2\x80\xA6", {}, [this] { assembly().gpu_archs_choose(); });
    own("Choose the GPUs the runs see\xE2\x80\xA6", {}, [this] { assembly().gpu_devices_choose(); });
    own("Switch clangd between the host's and the GPU's view of HIP files", {}, [this] { assembly().gpu_hip_pass_toggle(); });
    own("Port the file from CUDA (hipify, shown first)", {}, [this] { assembly().hipify_preview(); });
    own("Look for CUDA's assumptions in the file (porting lint)", {}, [this] { assembly().port_lint(); });
    own("Check the GPU kernels' memory accesses (Omniprobe)\xE2\x80\xA6", {}, [this] { omniprobe().check(); });
    own("Open an Omniprobe report of the GPU's memory accesses\xE2\x80\xA6", {}, [this] { omniprobe().open_pick(); });
    own("Sweep a command over parameters\xE2\x80\xA6", {}, [this] { assembly().sweep_ask(); });
    own("Sweep a GPU kernel over parameters\xE2\x80\xA6", {}, [this] { assembly().sweep_ask(true); });
    own("Stop the sweep", {}, [this] { assembly().sweep_stop(); });
    // Terminals: in the split along the bottom.
    own("Show or hide the terminal", {key(SDLK_GRAVE, ctl)}, [this] { term_toggle(); });
    own("New terminal", {key(SDLK_GRAVE, ctl | kS)}, [this] { term_new(); });
    own("New terminal on this machine", {}, [this] { term_new_here(); });
    own("Open the Python console", {}, [this] { py_console(true); });
    own("Send the lines to the Python console", {}, [this] { py_send_lines(); });
    own("Choose the project's Python\xE2\x80\xA6", {}, [this] { python().choose(); });
    own("Find the project's Python again", {}, [this] { python().again(true); });
    own("Show the Python packages", {}, [this] { py_tools().py_packages(); });
    own("Add the import's package to the project", {}, [this] { py_tools().py_add_dependency(); });
    own("Add a library to the project\xE2\x80\xA6", {}, [this] { fw_libs().add(); });  // (PlatformIO, Arduino, ESP-IDF: appfwlibs.cpp)
    own("Build the Python package", {}, [this] { py_tools().py_build_dist(); });
    own("Show what is in the wheel", {}, [this] { py_tools().py_wheel_contents(); });
    own("Go to the pytest fixture", {}, [this] { py_tools().py_fixture_goto(); });
    own("Strip notebook outputs in commits", {}, [this] { py_tools().nb_strip_filter(); });
    own("Open the terminal's lines as text", {}, [this] { terms().lines_tab(); });
    own("Read the terminal's report as problems", {}, [this] { terms().report_problems(); });
    own("Follow the file as it grows", {}, [this] { term_follow(); });
    // (Their keys are the terminal's own, there: not the editor's anywhere else.)
    auto in_term = [&](std::string title, std::vector<Chord> keys, std::function<void()> run) {
        Commands::Command cmd{std::move(title), std::move(keys), false, std::move(run)};
        cmd.term = true;
        c.push_back(std::move(cmd));
    };
    in_term("Go to the previous prompt", also({key(SDLK_UP, kP)}, {key(SDLK_UP, kP | kS)}), [this] { terms().prompt(-1); });
    in_term("Go to the next prompt", also({key(SDLK_DOWN, kP)}, {key(SDLK_DOWN, kP | kS)}), [this] { terms().prompt(1); });
    in_term("Select the command's output", mac ? std::vector<Chord>{key(SDLK_A, kP | kS)} : std::vector<Chord>{}, [this] { terms().select_output(); });
    own("Copy mode in the terminal (Vim's keys over its lines)", {}, [this] { term_copy_mode(); });
    own("Broadcast typing to this terminal (on or off)", {}, [this] { terms().broadcast(0); });
    own("Broadcast typing to every terminal", {}, [this] { terms().broadcast(1); });
    own("Stop broadcasting typing", {}, [this] { terms().broadcast(-1); });
    own("Send the lines to the terminal", {}, [this] { term_send_lines(); });
    // Serial monitors: a terminal tab whose program is the device on a port (appserial.cpp).
    own("Open a serial port\xE2\x80\xA6", {}, [this] { serial_mon().pick(); });
    own("Open the board's serial monitor", {}, [this] { serial_mon().board(); });
    own("Change the port's speed and framing\xE2\x80\xA6", {}, [this] { serial_mon().speed_pick(); });
    own("Change what Return sends to the port\xE2\x80\xA6", {}, [this] { serial_mon().return_pick(); });
    own("Show or hide the serial port's times", {}, [this] { serial_mon().stamps(); });
    own("Show the serial port's bytes as hex, or as text", {}, [this] { serial_mon().hex(); });
    own("Log the serial port to a file\xE2\x80\xA6", {}, [this] { serial_mon().log_pick(); });
    own("Stop logging the serial port", {}, [this] { serial_mon().log_stop(); });
    own("Plot the numbers in the tab's lines", {}, [this] { serial_mon().plot(); });
    own("Record the board's current with a PPK2\xE2\x80\xA6", {}, [this] { ppk2().record(); });
    own("Stop recording the PPK2", {}, [this] { ppk2().stop(); });
    own("Show the energy per region (the PPK2's logic inputs)", {}, [this] { ppk2().energy(); });
    own("Show which interrupts and tasks share which globals", {}, [this] { irq_share().show(); });
    own("Show the bit fields of the number at the cursor", {}, [this] { bit_fields().show(); });
    own("Git: Compare the file by its syntax with a commit\xE2\x80\xA6", {}, [this] { syntax_diff().pick(); });
    own("Git: Go to a place in this branch's working set\xE2\x80\xA6", {}, [this] { workset().go(); });
    own("Git: Narrow the tree to this branch's working set (on or off)", {}, [this] { workset().narrow(); });
    own("Git: Forget this branch's working set", {}, [this] { workset().forget(); });
    own("Git: Review the changes in call order\xE2\x80\xA6", {}, [this] { call_order().pick(); });
    own("Git: Mark a function of the review as reviewed (on or off)\xE2\x80\xA6", {}, [this] { call_order().mark(); });
    own("Configure the project (Kconfig)", {}, [this] { kconfig().open(); });
    own("Show the CubeMX project's pins and clocks", {}, [this] { cubemx().show(); });
    own("Show the stack depth", {}, [this] { stack_depth().show(); });
    own("Show the RTOS's tasks and queues", {}, [this] { rtos().show(); });
    own("Board actions\xE2\x80\xA6", {}, [this] { board_tools().actions(); });
    // Embedded tools (appemb.cpp).
    own("Flash the board, connecting under reset", {}, [this] { flashing().under_reset(); });
    own("Debug the board, connecting under reset", {}, [this] { flashing().debug_under_reset(); });
    own("Decode the port's frames\xE2\x80\xA6", {}, [this] { embedded().frames_pick(); });
    own("Show the port's frames", {}, [this] { embedded().frames_show(); });
    own("Send a macro to the port\xE2\x80\xA6", {}, [this] { embedded().macro_pick(); });
    own("Count cycles between stops (DWT), or stop counting", {}, [this] { embedded().cycles_start(); });
    own("Measure cycles over the selected lines (DWT)", {}, [this] { embedded().cycles_measure(0); });
    own("Measure cycles from this line (DWT)", {}, [this] { embedded().cycles_measure(1); });
    own("Measure cycles to this line (DWT)", {}, [this] { embedded().cycles_measure(2); });
    own("Check the DMA buffers, caches and MPU (STM32H7)", {}, [this] { embedded().dma_check(); });
    own("Show the clock tree", {}, [this] { embedded().clock_tree_show(); });
    own("Show the GPIO pins", {}, [this] { embedded().gpio_show(); });
    own("Show the PIO state machines", {}, [this] { pio().show(); });
    own("Check the probe and serial port permissions", {}, [this] { embedded().perms_check(); });
    own("Preview CubeMX's generation", {}, [this] { embedded().cubemx_preview(); });
    own("Read test results from a JUnit report\xE2\x80\xA6", {}, [this] { testing().junit_pick(); });
    own("Stop plotting the tab's numbers", {}, [this] { serial_mon().plot_stop(); });
    own("Save the plot's numbers as CSV\xE2\x80\xA6", {}, [this] { serial_mon().plot_save(); });
    own("Send a file to the serial port\xE2\x80\xA6", {}, [this] { serial_mon().send_pick(); });
    own("Turn the port's DTR on or off", {}, [this] { serial_mon().line(true); });
    own("Turn the port's RTS on or off", {}, [this] { serial_mon().line(false); });
    own("Reset the board through DTR/RTS (ESP32)", {}, [this] { serial_mon().reset(true); });
    own("Reset the board through DTR (Arduino)", {}, [this] { serial_mon().reset(false); });
    own("Send a break to the serial port", {}, [this] { serial_mon().send_break(); });
    // A TCP port on the project's machine reached as one here (appforward.cpp).
    own("Reach a port on the project's machine\xE2\x80\xA6", {}, [this] { forwards().forward_pick(); });
    own("Stop reaching a port on another machine\xE2\x80\xA6", {}, [this] { forwards().forward_stop_pick(); });
    own("Show the ports", {}, [this] { forwards().ports_open(); });
    // Claude Code's IDE integration (appide.cpp) and ghost text (applsp.cpp).
    own("Accept the change Claude Code proposed", {}, [this] { ide_decide(true); });
    own("Reject the change Claude Code proposed", {}, [this] { ide_decide(false); });
    own("Send the selection to Claude Code", {}, [this] { ide_mention(); });
    own("Show Claude Code's connection", {}, [this] { ide_show(); });
    own("Suggest a completion as ghost text", {}, [this] { lsp().ghost_ask(true); });
    own("Accept the ghost text", {}, [this] { if (!lsp().ghost_accept()) notify("No ghost text to accept"); });
    own("Show the next ghost text", {}, [this] { lsp().ghost_cycle(1); });
    own("Show the previous ghost text", {}, [this] { lsp().ghost_cycle(-1); });
    // Two blits editing the same files (appshare.cpp).
    own("Share this session\xE2\x80\xA6", {}, [this] { sharing().pick(); });
    own("Join a shared session\xE2\x80\xA6", {}, [this] { sharing().join_pick(); });
    own("Stop sharing, or leave the shared session", {}, [this] { sharing().stop(); });
    own("Follow someone in the session\xE2\x80\xA6", {}, [this] { sharing().follow_pick(); });
    own("Show the terminal to the session's guests, or stop", {}, [this] { sharing().term(); });
    own("Copy the join string", {}, [this] { sharing().copy_join(); });
    own("Download from another machine\xE2\x80\xA6", {}, [this] { remote().download(); });
    own("Slurm: An interactive allocation\xE2\x80\xA6", {}, [this] { remote().salloc(); });
    own("Save the debug state as a bundle to share\xE2\x80\xA6", {}, [this] { debug().bundle(); });
    // A board's RTT channels and semihosting output, as tabs of the same kind (apprtt.cpp).
    own("Open the board's RTT", {}, [this] { rtt().open(); });
    own("Show the RTOS timeline (SystemView)", {}, [this] { sysview_rec().show(); });
    own("Restart the SystemView recording", {}, [this] { sysview_rec().restart(); });
    own("Show the SWO trace's exceptions and PC samples", {}, [this] { rtt().swo_show(); });
    own("Stop the board's RTT server", {}, [this] { rtt().stop(); });
    in_cells("Run the cell (# %%)", {}, [this] { if (!notebooks().run_cell()) notify("The file has no # %% cells"); });
    in_cells("Run the cell in a kernel (# %%)", {}, [this] { notebooks().script_kernel(); });
    own("Show the value at the cursor", {}, [this] { debug().value_at_cursor(); });
    own("Plot the array at the cursor", {}, [this] { debug().value_plot(); });
    own("Show the Python console's variables", {}, [this] { py_vars().vars(); });
    own("Show the notebook's variables", {}, [this] { notebooks().variables(); });
    own("Open TensorBoard's logs\xE2\x80\xA6", {}, [this] { tables().tensorboard_pick(); });
    own("Show the array at the cursor as a picture", {}, [this] { debug().array_picture(); });
    own("Show the value at the cursor in its own view", {}, [this] { debug().value_view(false); });
    own("Show the value at the cursor as a graph of its links", {}, [this] { debug().value_view(true); });
    own("Compare the picture with another\xE2\x80\xA6", {}, [this] { images().compare_pick(); });
    own("Keep the benchmark results\xE2\x80\xA6", {}, [this] { variants().bench_keep(); });
    own("Show the report's tables", {}, [this] { fpga_reports().tables(); });
    own("Show the run's results", {}, [this] { fpga_runs().show_results(); });
    own("Show the timing paths", {}, [this] { fpga_runs().timing_show(); });
    own("Show the pins", {}, [this] { pins().show(); });
    own("Show the ILA", {}, [this] { ila().show(); });
    own("Show the VIO probes", {}, [this] { ila().show(true); });
    own("Run the HLS C simulation", {}, [this] { hls().step(0); });
    own("Run HLS synthesis", {}, [this] { hls().step(1); });
    own("Run the HLS C/RTL co-simulation", {}, [this] { hls().step(2); });
    own("Show the HLS report", {}, [this] { hls().show(); });
    own("Read the part's pins from Vivado", {}, [this] { pins().from_vivado(); });
    own("Show the placed design", {}, [this] { fpga_runs().picture(false); });
    own("Show the routed design", {}, [this] { fpga_runs().picture(true); });
    // An FPGA tool's Tcl shell, kept running (apptcl.cpp).
    // MATLAB: the MATLAB blit keeps running, at its prompt (appmatlabui.cpp).
    own("Open the MATLAB command window", {}, [this] { matlab().console(); });
    own("Debug the MEX file in MATLAB", {}, [this] { mex().debug(); });
    own("Run the lines in MATLAB", {}, [this] { matlab().send_lines(); });
    own("Run the MATLAB section", {}, [this] { if (!notebooks().run_cell()) notify("The file has no %% sections"); });
    own("Run all the MATLAB sections", {}, [this] { notebooks().run_all(); });
    own("Interrupt MATLAB", {}, [this] { matlab().interrupt(); });
    own("Restart MATLAB", {}, [this] { matlab().restart(); });
    own("Show MATLAB's workspace", {}, [this] { matlab().workspace(); });
    own("Show MATLAB's path", {}, [this] { matlab().path(); });
    own("Add a folder to MATLAB's path\xE2\x80\xA6", {}, [this] { matlab().path_add(); });
    own("Save MATLAB's path in the project's startup.m", {}, [this] { matlab().path_save(); });
    own("Find the project's functions that shadow MATLAB's", {}, [this] { matlab().shadows(); });
    own("MATLAB: stop on errors (on or off)", {}, [this] { matlab().stop_on(0); });
    own("MATLAB: stop on warnings (on or off)", {}, [this] { matlab().stop_on(1); });
    own("MATLAB: stop on NaN or Inf (on or off)", {}, [this] { matlab().stop_on(2); });
    own("Choose the project's MATLAB\xE2\x80\xA6", {}, [this] { matlab().release_pick(); });
    own("Export the figure\xE2\x80\xA6", {}, [this] { matlab().export_figure(); });
    own("Publish the MATLAB script as HTML", {}, [this] { matlab().publish("html"); });
    own("Publish the MATLAB script as PDF", {}, [this] { matlab().publish("pdf"); });
    own("Import the live script as a .m", {}, [this] { matlab().import_mlx(); });
    own("Save the live script as plain text (.m)\xE2\x80\xA6", {}, [this] { matlab().mlx_live(); });
    own("Package the MATLAB toolbox (.mltbx)", {}, [this] { matlab_tools().toolbox_package(); });
    own("Show what the MATLAB function needs (files and toolboxes)", {}, [this] { matlab_tools().depends(); });
    own("Generate C from the MATLAB function (MATLAB Coder)\xE2\x80\xA6", {}, [this] { matlab_tools().codegen(); });
    own("Install a MATLAB toolbox\xE2\x80\xA6", {}, [this] { matlab_tools().toolbox_install(); });
    own("Point clangd at Vitis HLS's headers", {}, [this] { hls().clangd(); });
    own("Show the Simulink model", {}, [this] { slx().show(); });
    own("Run the Simulink model (sim)", {}, [this] { slx().run(); });
    own("Fuzz a target\xE2\x80\xA6", {}, [this] { libfuzz().pick(); });
    own("Debug a fuzzing crash\xE2\x80\xA6", {}, [this] { libfuzz().debug(); });
    own("Show the threads by stack and their locks", {}, [this] { debug().threads_show(); });
    own("Waive the Verilator warning\xE2\x80\xA6", {}, [this] { fpga_msgs().lint_waive(); });
    own("Git: Scan the changes for secrets", {}, [this] { secrets().scan(); });
    own("CI: Check the workflows (actionlint)", {}, [this] { gh_actions().check(); });
    own("CI: Run a workflow's job here (act)\xE2\x80\xA6", {}, [this] { gh_actions().run_job(); });
    own("Check the packages for known vulnerabilities", {}, [this] { vulns().scan(); });
    own("Plot a system's step, Bode and pole-zero\xE2\x80\xA6", {}, [this] { matlab().viewer(0); });
    own("Plot a filter's response or a signal's spectrum\xE2\x80\xA6", {}, [this] { matlab().viewer(1); });
    own("Open the Tcl console\xE2\x80\xA6", {}, [this] { tcl().open(); });
    own("Open the routed checkpoint in the Tcl console", {}, [this] { tcl().open_checkpoint(); });
    own("Send the lines to the Tcl console", {}, [this] { tcl().send_lines(); });
    own("End the Tcl session", {}, [this] { tcl().end(); });
    own("Explain the Vivado message", {}, [this] { fpga_msgs().explain(false); });
    own("Show Vivado's messages explained", {}, [this] { fpga_msgs().explain(true); });
    own("Hide the picked Vivado message in the project", {}, [this] { fpga_msgs().hide_picked(); });
    own("Write the hidden messages for Vivado (set_msg_config)", {}, [this] { fpga_msgs().rules_tcl(); });
    own("Compare benchmark results\xE2\x80\xA6", {}, [this] { variants().bench_compare_pick(); });
    in_cells("Run all the cells", {}, [this] { notebooks().run_all(); });
    own("Run the stale cells", {}, [this] { notebooks().run_stale(); });
    own("Gather the code for this output", {}, [this] { notebooks().gather(); });
    own("Show the values beside the function (projection boxes)", {}, [this] { proj_boxes().toggle(); });
    own("Wrap the lines in variants", {}, [this] { variants().wrap_lines(); });
    own("Switch the variant\xE2\x80\xA6", {}, [this] { variants().switch_pick(); });
    own("Where did this file come from?", {}, [this] { variants().prov_where(); });
    // A script's "# %%" cells (a notebook's, or any Python file's), as Jupyter's cell commands.
    in_cells("Run the cell and stay", {}, [this] { notebooks().cell(CellOp::kRunStay); });
    in_cells("Run the cell and insert one below", {}, [this] { notebooks().cell(CellOp::kRunInsert); });
    in_cells("Run the cells above", {}, [this] { notebooks().cell(CellOp::kRunAbove); });
    in_cells("Run the cell and those below", {}, [this] { notebooks().cell(CellOp::kRunBelow); });
    in_cells("Insert a cell above", {}, [this] { notebooks().cell(CellOp::kInsertAbove); });
    in_cells("Insert a cell below", {}, [this] { notebooks().cell(CellOp::kInsertBelow); });
    in_cells("Delete the cell", {}, [this] { notebooks().cell(CellOp::kDelete); });
    in_cells("Move the cell up", {}, [this] { notebooks().cell(CellOp::kMoveUp); });
    in_cells("Move the cell down", {}, [this] { notebooks().cell(CellOp::kMoveDown); });
    in_cells("Split the cell at the cursor", {}, [this] { notebooks().cell(CellOp::kSplit); });
    in_cells("Merge the cell with the next", {}, [this] { notebooks().cell(CellOp::kMerge); });
    in_cells("Make the cell code", {}, [this] { notebooks().cell(CellOp::kCode); });
    in_cells("Make the cell Markdown", {}, [this] { notebooks().cell(CellOp::kMarkdown); });
    in_cells("Go to the next cell", {}, [this] { notebooks().cell(CellOp::kNext); });
    in_cells("Go to the previous cell", {}, [this] { notebooks().cell(CellOp::kPrevious); });
    in_cells("Clear the cell's outputs", {}, [this] { notebooks().cell(CellOp::kClear); });
    in_cells("Open the cell's outputs in the browser", {}, [this] { notebooks().cell(CellOp::kBrowser); });
    own("Clear all the outputs", {}, [this] { notebooks().cell(CellOp::kClearAll); });
    own("Interrupt the kernel", {}, [this] { notebooks().interrupt(); });
    own("Restart the kernel", {}, [this] { notebooks().restart(); });
    own("Choose the notebook's kernel\xE2\x80\xA6", {}, [this] { notebooks().choose_kernel(); });
    // Debugging.
    own("Start or continue debugging", {key(SDLK_F5)}, [this] { debug().start(); });
    own("Stop debugging", {key(SDLK_F5, kS)}, [this] { dbg().debug_command("stop"); });
    own("Restart debugging", {key(SDLK_F5, kP | kS)}, [this] { dbg().debug_restart(); });
    own("Pause the program being debugged", {key(SDLK_F6)}, [this] { dbg().debug_command("pause"); });
    own("Add or remove a breakpoint", {key(SDLK_F9)}, [this] { dbg().debug_toggle_break(); });
    own("Set a breakpoint's condition and hit count\xE2\x80\xA6", {key(SDLK_F9, kS)}, [this] { dbg().debug_edit_break(); });
    own("Enable or disable the breakpoint", {}, [this] { dbg().debug_enable_break(); });
    own("Add a conditional breakpoint\xE2\x80\xA6", {}, [this] { dbg().debug_edit_break(1); });
    own("Add a logpoint\xE2\x80\xA6", {}, [this] { dbg().debug_edit_break(2); });
    own("Remove every breakpoint", {}, [this] { dbg().debug_breaks_every(true); });
    own("Disable every breakpoint (or enable them)", {}, [this] { dbg().debug_breaks_every(false); });
    own("Step over", {key(SDLK_F10)}, [this] { dbg().debug_command("next"); });
    // (F11 shows the desktop on a Mac as it comes: F7 too.)
    // (F10, F11, Shift+F11 as one scheme, Visual Studio's, shown first; F7 too,
    // shown first on a Mac, where F11 is Show Desktop unless that is turned off.)
#if defined(__APPLE__)
    own("Step into", {key(SDLK_F7), key(SDLK_F11)}, [this] { dbg().debug_command("stepIn"); });
#else
    own("Step into", {key(SDLK_F11), key(SDLK_F7)}, [this] { dbg().debug_command("stepIn"); });
#endif
    own("Step out", {key(SDLK_F11, kS)}, [this] { dbg().debug_command("stepOut"); });
    own("Evaluate an expression while stopped\xE2\x80\xA6", {key(SDLK_Y, kP | kS)}, [this] { dbg().debug_evaluate(); });
    own("Show the debug console", {key(SDLK_Y, kP | kA)}, [this] { debug().console(true); });
    tab("Show Debug", {key(SDLK_D, kP | kS)}, Commands::kDebug);
    // Building.
    own("Run the chosen task", {key(SDLK_B, kP | kS)}, [this] { builds().build_run(-1); });
    own("Build the project", {}, [this] { builds().build_default(); });
    own("Run with arguments\xE2\x80\xA6", {}, [this] { run_args_pick(); });
    own("Stop the build", {key(SDLK_PERIOD, kP)}, [this] { builds().build_stop(); });
    tab("Show Build", {key(SDLK_U, kP | kS)}, Commands::kBuild);
    own("Look for build systems again", {}, [this] { build_changed(); });
    own("Edit the run configurations", {}, [this] { builds().run_config_edit(); });
    own("Choose the probe\xE2\x80\xA6", {}, [this] { probe_picker().choose(); });
    // (Flashing: the plain key is Cmd+Ctrl+B where Ctrl is free, else Alt+Shift+B, as the split's wider key is; gB in Normal mode, kVimCommands.)
    own("Flash the board", {key(SDLK_B, mac ? kP | kC : kA | kS)}, [this] { flashing().board(FlashMode::kFlash, false); });
    own("Flash anyway", {}, [this] { flashing().board(FlashMode::kFlash, true); });
    own("Program the FPGA (SRAM)", {}, [this] { flashing().board(FlashMode::kSram, false); });
    own("Program the FPGA's flash", {}, [this] { flashing().board(FlashMode::kFpgaFlash, false); });
    own("Open the last run's waves", {}, [this] { sim_runs().last_waves(); });  // (gW in Normal mode, kVimCommands)
    own("Read the problems from this file\xE2\x80\xA6", {}, [this] { build_read_choose(); });
    own("Check the code against MISRA C (cppcheck)", {}, [this] { misra().check(); });
    own("Attach the debugger to a process\xE2\x80\xA6", {}, [this] { dbg().debug_attach_pick(); });
    own("Test on each save", {}, [this] { testing().on_save_toggle(); });
    own("Attach to debugpy listening\xE2\x80\xA6", {}, [this] { dbg().debug_py_listen_pick(); });
    own("Attach debugpy to a Python process\xE2\x80\xA6", {}, [this] { dbg().debug_py_attach_pick(); });
    own("Attach the native debugger to the Python program", {}, [this] { dbg().debug_native_too(); });
    own("Debug Python and native together", {}, [this] {
        // (A pytest file in front: the test at the cursor, under debugpy with
        // the native debugger beside it. Started as a program, its pytest
        // script went to lldb, "not a valid executable".)
        const std::string f = pane_ && pane_->doc ? pane_->doc->ed.path : std::string();
        const std::string leaf = f.substr(f.rfind('/') + 1);
        if (leaf.ends_with(".py") && (leaf.starts_with("test_") || leaf.ends_with("_test.py") || leaf == "conftest.py")) {
            dbg().debug_mixed_arm();
            command_by_title("Debug the test at the cursor");
            return;
        }
        dbg().debug_mixed_start();
    });
    own("Show the signals the debugger stops at", {}, [this] { dbg().debug_signals_open(); });
    own("Stop at sanitizer reports (on or off)", {}, [this] { dbg().debug_sanitizer_toggle(); });
    own("Hold the other threads while stepping (on or off)", {}, [this] { dbg().debug_freeze_toggle(); });
    own("Run the program under Valgrind's memcheck", {}, [this] { py_tools().valgrind_run(); });
    own("Show what this process is doing\xE2\x80\xA6", {}, [this] { dbg().debug_pyspy_pick(); });
    own("Debug each MPI rank", {}, [this] { dbg().debug_ranks(); });
    own("Attach to the running board", {}, [this] { dbg().debug_board(true); });
    own("Capture a frame", {}, [this] { frame_capture().frame(); });
    own("Debug a core file\xE2\x80\xA6", {}, [this] { dbg().debug_core_pick(); });
    own("Record the program with rr", {}, [this] { dbg().debug_rr_record(); });
    own("Replay an rr recording\xE2\x80\xA6", {}, [this] { dbg().debug_rr_pick(); });
    own("Debug the firmware under QEMU\xE2\x80\xA6", {}, [this] { qemu().debug_pick(); });
    own("Record the firmware under QEMU", {}, [this] { qemu().record(); });
    own("Replay a QEMU recording\xE2\x80\xA6", {}, [this] { qemu().replay_pick(); });
    // (The forward keys with Shift, or Ctrl and Shift where Shift is taken already.)
    own("Step back (rr)", {key(SDLK_F10, kS)}, [this] { dbg().debug_reverse("next"); });
    own("Step back into (rr)", {key(SDLK_F7, kS)}, [this] { dbg().debug_reverse("step"); });
    own("Step back out of the function (rr)", {key(SDLK_F11, kC | kS)}, [this] { dbg().debug_reverse("finish"); });
    own("Continue backwards (rr)", {key(SDLK_F5, kCtrlShared ? kC : kC | kS)},  // (Ctrl+F5 where Ctrl+Shift+F5 is Restart debugging)
        [this] { dbg().debug_reverse("continue"); });
    // Questions asked of a recording (an rr replay, or gdb's own record).
    own("Record the run from here, to step back (on or off)", {}, [this] { dbg().debug_record_toggle(); });
    own("Where did this value come from?", {}, [this] {
        const std::string expr = notebooks().expr_at_cursor();
        if (!expr.empty()) return dbg().debug_origin(expr);
        find_choose(kFindInput, "Where did this come from", {}, [this](const std::string& e) { dbg().debug_origin(e); });
    });
    own("Run the logpoint over the whole recording", {}, [this] { dbg().debug_sweep_at_cursor(); });
    own("Open the logpoint's hits as a table", {}, [this] { dbg().debug_hits_open(); });
    own("Record the program until it fails (rr chaos mode)", {}, [this] { dbg().debug_until_fails(static_cast<u32>(cfg_.test_repeat)); });
    own("Record the test until it fails (rr chaos mode)", {}, [this] { testing().until_fails_recorded(); });
    own("Stop at the first NaN (on or off)", {}, [this] { dbg().debug_nan_toggle(); });
    own("Break at a function\xE2\x80\xA6", {}, [this] { dbg().debug_break_function(); });
    // (Vim has Ctrl+D and Ctrl+U in every mode: Alt with them too where Ctrl is shared.)
    own("Add the next match to the carets", also({key(SDLK_D, kP)}, {key(SDLK_D, kA)}), [this] { caret_add_match(false); });
    own("Add carets to every match", {key(SDLK_L, kP | kS)}, [this] { caret_add_match(true); });
    own("Skip this match for the next", {key(SDLK_D, kP | kA | kS)}, [this] { caret_add_match(false, true); });
    own("Take back the last caret added", also({key(SDLK_U, kP)}, {key(SDLK_U, kA)}), [this] { caret_pop(); });
    own("Add a caret at the end of each line selected", {key(SDLK_I, kA | kS)}, [this] { carets_per_line(); });
    own("Select each match of a pattern\xE2\x80\xA6", {}, [this] { carets_by_pattern(false); });
    own("Split the selection by a pattern\xE2\x80\xA6", {}, [this] { carets_by_pattern(true); });
    own("Line the carets up", {}, [this] { carets_align(); });
    // (Ctrl+Shift's arrows select by words where Ctrl is the editor's: Ctrl+Alt+K and J there.)
    own("Add a caret on the line above", {mac ? key(SDLK_UP, kC | kS) : key(SDLK_K, kP | kA)}, [this] { caret_add_line(-1); });
    own("Add a caret on the line below", {mac ? key(SDLK_DOWN, kC | kS) : key(SDLK_J, kP | kA)}, [this] { caret_add_line(1); });
    own("Insert a snippet\xE2\x80\xA6", {}, [this] { snippets().pick(); });
    own("Document the function (Doxygen, docstring or help block)", {}, [this] { doc_comments().insert(); });
    own("Compare with a profile\xE2\x80\xA6", {}, [this] { profiling().prof_compare_pick(); });
    own("Open a profile\xE2\x80\xA6", {}, [this] { profiling().prof_open_pick(); });
    own("Leave one caret", {}, [this] {
        if (cfg_.modal) vim_->end_carets(pane_->doc->ed);
        pane_->doc->ed.clear_carets();
        dirty_ = true;
    });
    own("Start another debugging session", {}, [this] { dbg().debug_start_another(); });
    own("Run to the cursor", {key(SDLK_F10, kC)}, [this] { dbg().debug_run_to_cursor(); });
    own("Jump to the cursor's line", {}, [this] { dbg().debug_jump_to_cursor(); });
    own("Show the disassembly", {}, [this] { dbg().debug_disasm_open(); });
    own("Show the debugger's log", {}, [this] { dbg().debug_log_open(); });
    own("Show the GPU's waves", {}, [this] { dbg().debug_waves_open(); });
    own("Show the GPU's vector registers", {}, [this] { dbg().debug_vregs_open(); });
    own("Show a value in each GPU lane\xE2\x80\xA6", {}, [this] { dbg().debug_lanevals_open(); });
    own("Show the GPU's dispatches", {}, [this] { dbg().debug_disp_open(); });
    own("Open a GPU dump\xE2\x80\xA6", {}, [this] { gpu_dumps().dump_pick(); });
    own("Dump the GPU's waves", {}, [this] { gpu_dumps().dump_waves(); });
    own("Dump a batch job's GPU waves", {}, [this] { slurm().job_dump_waves(); });
    own("Show the GPU machine's report", {}, [this] { gpu_dumps().report(); });
    own("Open a trace\xE2\x80\xA6", {}, [this] { profiling().trace_pick(); });
    own("Show the trace's GPU memory", {}, [this] { profiling().trace_memory(); });
    own("Show a Triton kernel's GPU code\xE2\x80\xA6", {}, [this] { assembly().triton_pick(); });
    own("Compare two arrays\xE2\x80\xA6", {}, [this] { array_cmp().compare_ask(); });
    own("Fetch the Git LFS file", {}, [this] { lfs().fetch(false); });
    own("Fetch the Git LFS files", {}, [this] { lfs().fetch(true); });
    own("Lock the file (Git LFS)", {}, [this] { lfs().lock(true); });
    own("Unlock the file (Git LFS)", {}, [this] { lfs().lock(false); });
    own("Show the Git LFS files and locks", {}, [this] { lfs().show(); });
    own("Show the TODOs", {}, [this] { todos().show(); });
    own("Compare two folders\xE2\x80\xA6", {}, [this] { folder_cmp().ask(); });
    own("Build the document (LaTeX or Typst)", {}, [this] { pdfs().tex_build(); });
    own("Show the merge requests (GitLab)", {}, [this] { gitlab().mrs(); });
    own("Show the partition table (ESP-IDF)", {}, [this] { esp().parts_show(); });
    own("Read the NVS from the board (ESP-IDF)", {}, [this] { esp().nvs_read_board(); });
    own("Show an NVS image\xE2\x80\xA6", {}, [this] { esp().nvs_pick(); });
    own("Show the heap trace (ESP-IDF)", {}, [this] { fwimage().heap_trace_show(); });
    own("Show the ULP programs (ESP-IDF)", {}, [this] { ulp().show(); });
    own("Simulate the board in Wokwi", {}, [this] { wokwi().run(); });
    own("Annotate the Cython file (cython -a)", {}, [this] { cython().annotate(); });
    own("Show a Python program's asyncio tasks\xE2\x80\xA6", {}, [this] { pyasync().show(); });
    own("Show the Python import graph", {}, [this] { py_imports().show(); });
    own("Try a regular expression (Python's re)\xE2\x80\xA6", {}, [this] { py_imports().regex_test(); });
    own("Run a Wokwi scenario\xE2\x80\xA6", {}, [this] { wokwi().scenario(); });
    own("Watch the ULP's variables live (ESP-IDF)", {}, [this] { ulp().watch(); });
    own("Check secure boot and flash encryption (ESP-IDF)", {}, [this] { esp().secboot_show(); });
    own("Make a secure boot signing key (espsecure)", {}, [this] { esp().secboot_make_key(); });
    own("Connect to an instrument (SCPI)\xE2\x80\xA6", {}, [this] { scpi().connect(); });
    own("Send the lines to the instrument", {}, [this] { scpi().send_lines(); });
    own("Build the filesystem image\xE2\x80\xA6", {}, [this] { esp().fs_build(); });
    own("Flash the filesystem image", {}, [this] { esp().fs_flash(); });
    own("Show a filesystem image\xE2\x80\xA6", {}, [this] { esp().fs_pick(); });
    own("Read the filesystem from the board (ESP-IDF)", {}, [this] { esp().fs_read_board(); });
    own("Scan for BLE devices\xE2\x80\xA6", {}, [this] { ble().scan(); });
    own("Show a USB device's descriptors\xE2\x80\xA6", {}, [this] { usb_desc().pick(); });
    own("Sign the image (MCUboot)\xE2\x80\xA6", {}, [this] { fwimage().mcuboot_sign(); });
    own("Show an MCUboot image\xE2\x80\xA6", {}, [this] { fwimage().mcuboot_pick(); });
    own("Read the MCUboot slots from the board\xE2\x80\xA6", {}, [this] { fwimage().mcuboot_slots(); });
    own("Check the TrustZone images (secure and non-secure)\xE2\x80\xA6", {}, [this] { trustzone().check_show(); });
    own("Watch the CAN bus\xE2\x80\xA6", {}, [this] { can_bus().watch(); });
    own("Open a CAN log\xE2\x80\xA6", {}, [this] { can_bus().open_log(); });
    own("Send a CAN frame\xE2\x80\xA6", {}, [this] { can_bus().send(); });
    own("Stop watching the CAN bus", {}, [this] { can_bus().stop(); });
    own("Show the pipelines (GitLab)", {}, [this] { gitlab().pipelines(); });
    own("Show the place in the PDF (SyncTeX)", {}, [this] { pdfs().tex_forward(); });
    own("Stop when a HIP call fails (on or off)", {}, [this] { dbg().debug_toggle_hip_errors(); });
    own("Show the fault report", {}, [this] { dbg().debug_fault_open(); });
    own("Show the peripherals", {}, [this] { debug().periph_open(); });
    own("Watch live\xE2\x80\xA6", {}, [this] { dbg().debug_live_add(); });
    own("Probe this (its value beside the code while the board runs)", {}, [this] { debug().probe_here(); });
    own("Remove the probes", {}, [this] { dbg().debug_probes_clear(); });
    own("Show the live watch", {}, [this] { dbg().debug_live_open(); });
    own("Plot the live watch (or stop plotting it)", {}, [this] { dbg().debug_live_plot(); });
    own("Set the live watch's trigger\xE2\x80\xA6", {}, [this] { dbg().debug_live_trigger(); });
    own("Show memory at\xE2\x80\xA6", {}, [this] { dbg().debug_memory_pick(); });
    own("Next page of memory", {}, [this] { dbg().debug_memory_page(1); });
    own("Previous page of memory", {}, [this] { dbg().debug_memory_page(-1); });
    own("Write to memory at the cursor\xE2\x80\xA6", {}, [this] { dbg().debug_memory_write(); });
    own("Show the memory as\xE2\x80\xA6", {}, [this] { dbg().debug_memory_type(); });
    own("Show memory as a picture\xE2\x80\xA6", {}, [this] { dbg().debug_memory_as(true); });
    own("Show memory as a table\xE2\x80\xA6", {}, [this] { dbg().debug_memory_as(false); });
    own("Show memory as bytes or words\xE2\x80\xA6", {}, [this] { dbg().debug_memory_units(); });
    own("Save the memory shown\xE2\x80\xA6", {}, [this] { dbg().debug_memory_save(); });
    own("Show the disassembly at\xE2\x80\xA6", {}, [this] { dbg().debug_disasm_at(); });
    own("Show where the bytes are", {}, [this] { builds().build_when_ready([this] { size_view().open(); }); });  // (the folder's tasks read first: its board's ELF)
    own("Compare the firmware image with another build\xE2\x80\xA6", {}, [this] { fwimage().compare_ask(); });
    own("Read the flash back and compare", {}, [this] { fwimage().readback(); });
    own("Compare the sizes with an earlier build\xE2\x80\xA6", {}, [this] { size_view().compare_pick(); });
    own("Run the tests", {}, [this] { testing().run({}); });
    own("Run the failed tests again", {}, [this] { testing().run_failed(); });
    own("Run the tests the change touches", {}, [this] { testing().run_touched(); });
    own("Run the tests with coverage", {}, [this] { testing().run({}, true); });
    own("Show or hide coverage", {}, [this] { testing().coverage_toggle(); });
    own("Locate the fault (each test alone, with coverage)", {}, [this] { testing().locate_fault(); });
    own("Show the lines only this test runs\xE2\x80\xA6", {}, [this] { testing().feature_lines(); });
    own("Show the property-based tests' statistics", {}, [this] { testing().hypothesis_show(); });
    own("Reduce this failure\xE2\x80\xA6", {}, [this] { testing().reduce(); });
    own("Load coverage from a file\xE2\x80\xA6", {}, [this] { cpp_depth().coverage_pick(); });
    own("Run the test at the cursor", {}, [this] { testing().run_here(); });
    own("Run the test until it fails", {}, [this] { testing().until_fails(); });
    own("Show the test's failure", {}, [this] { testing().failure_chosen(); });
    own("Debug the test at the cursor", {}, [this] { testing().debug_here(); });
    own("Look for the tests again", {}, [this] { testing().find(); });
    own("Show the test's waves", {}, [this] { testing().waves_chosen(); });
    own("Show Targets", {key(SDLK_G, kP | kA)}, [this] { panel_show_tab(7); });
    own("Show or hide the Inspector", {key(SDLK_I, kP | kA)}, [this] { lab_toggle_inspector(); });
    own("Look for targets again", {}, [this] { lab_rescan(); });
    own("Show Tests", {key(SDLK_J, kP | kS)}, [this] {
        if (!panel_px()) panel_toggle();
        panel_show_tests();
    });
    own("Put the blit command on the PATH", {}, [this] { instances().install_command(); });
    // Profiling.
    own("Record a profile of the Profile tab's program", {}, [this] {
        Commands::show_tab(*this, Commands::kProfile, false);
        profiling().prof_record();
    });
    own("Record a memory profile of the Profile tab's program", {}, [this] {
        Commands::show_tab(*this, Commands::kProfile, false);
        profiling().prof_set("kind", "memory");
        profiling().prof_record();
    });
    own("Record a profile of the Profile tab's program's waiting", {}, [this] {
        Commands::show_tab(*this, Commands::kProfile, false);
        profiling().prof_set("kind", "waiting");
        profiling().prof_record();
    });
    own("Attach the profiler to a running program\xE2\x80\xA6", {}, [this] { profiling().prof_attach_pick(); });
    own("Profile with Coz: which lines would speed the program up (causal profiling)\xE2\x80\xA6", {}, [this] { coz().profile(); });
    own("Open a Coz profile\xE2\x80\xA6", {}, [this] { coz().open_pick(); });
    own("Count the Profile tab's program's events (perf stat)", {}, [this] { profiling().prof_stat(); });
    own("Measure the Profile tab's program's energy (RAPL)", {}, [this] { profiling().prof_energy(); });
    own("Show where the Profile tab's program's pipeline slots go (top-down)", {}, [this] { profiling().prof_topdown(); });
    own("Show the profile's OpenMP regions", {}, [this] { profiling().prof_openmp(); });
    own("Show the CPU topology", {}, [this] { profiling().cpu_topology(); });
    own("Show the profiled function's instructions by cost", {}, [this] { profiling().prof_insns(); });
    own("Read the build's times\xE2\x80\xA6", {}, [this] { cpp_depth().build_times_pick(); });
    own("Capture with Tracy\xE2\x80\xA6", {}, [this] { cpp_depth().tracy_capture_ask(); });
    own("Open a crash\xE2\x80\xA6", {}, [this] { cpp_depth().crash_pick(); });
    own("Show vcpkg's state", {}, [this] { cpp_depth().vcpkg_state_open(build_root()); });
    own("Chain-load a preset's toolchain through vcpkg\xE2\x80\xA6", {}, [this] { cpp_depth().vcpkg_chain_pick(); });
    own("Stop recording", {}, [this] { profiling().prof_stop(); });
    own("Show or hide inline performance labels", {}, [this] { profiling().prof_toggle_labels(); });
    sent("Zoom the flame graph into the chosen function", {key(SDLK_SPACE)});
    sent("Zoom the flame graph out", {key(SDLK_ESCAPE)});
    // The wave tab's (its keys are its own there: wavetabs.cpp).
    for (int i = 0; const WaveTabs::Command& w : WaveTabs::commands())
        c.push_back({w.title, w.key ? std::vector<Chord>{key(w.key, w.shift ? kS : 0)} : std::vector<Chord>{}, false, [this, at = i++] { wave_run(at); }, true});
    // Git.
    git_action("Git: Commit", "commit");
    git_action("Git: Amend the last commit", "amend");
    git_action("Git: Pull", "pull");
    git_action("Git: Push", "push");
    git_action("Git: Fetch", "fetch");
    git_action("Git: Stage all", "stageall");
    git_named("Git: New branch\xE2\x80\xA6", "New branch", "branch");
    own("Git: Switch branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().branch_pick("Switch to branch", "switch");
    });
    git_action("Git: Stash", "stash");
    git_action("Git: Pop the latest stash", "pop");
    own("Git: Rebase onto branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().branch_pick("Rebase onto branch", "rebase");
    });
    own("Git: Merge another branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().branch_pick("Merge branch", "merge");
    });
    git_named("Git: Cherry-pick a commit\xE2\x80\xA6", "Cherry-pick commit", "pick");
    git_action("Git: Continue the rebase or cherry-pick", "continue");
    git_named("Git: New tag\xE2\x80\xA6", "New tag", "tag");
    git_named("Git: New worktree\xE2\x80\xA6", "New worktree for branch", "worktree");
    own("Git: Pull requests\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) prs().list();
    });
    git_action("Git: Update the submodules", "submodules");
    // (A bisect: started, the commit checked out marked, run by a command
    // or a task, ended; in History, g, b and s mark the commit picked.)
    git_action("Git: Bisect: start", "bisect");
    // (Of the commit checked out, as they say: not of the one picked in
    // History, which g, b and s there are for.)
    for (const auto& [title, verb] : {std::pair{"Git: Bisect: the commit checked out is good", "good"}, std::pair{"Git: Bisect: the commit checked out is bad", "bad"},
                                      std::pair{"Git: Bisect: skip the commit checked out", "skip"}})
        own(title, {}, [this, v = std::string(verb)] {
            if (!Commands::git_ready(*this)) return;
            Commands::show_tab(*this, Commands::kGit, false);
            git().command(v, "HEAD");
        });
    git_action("Git: Bisect: run a task or a command\xE2\x80\xA6", "bisectrun");
    git_action("Git: Bisect: end", "bisectreset");
    // (In a diff tab, Enter stages the hunk or the lines chosen, or
    // unstages them; in a file, these take the change the cursor is on.)
    own("Git: Stage the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().stage_here(true);
    });
    own("Git: Unstage the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().stage_here(false);
    });
    // (A file's changes since the last commit: gone through, each's old text shown, put back.)
    own("Git: Go to the next change", {key(SDLK_F5, kA)}, [this] { git().change_go(1); });
    own("Git: Go to the change before", {key(SDLK_F5, kA | kS)}, [this] { git().change_go(-1); });
    own("Git: Show the old text of the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().before_show();
    });
    own("Git: Revert the change at the cursor", {}, [this] {
        if (Commands::git_ready(*this)) git().revert_here();
    });
    own("Git: Show all the changes", {}, [this] {
        if (Commands::git_ready(*this)) git().project_diff("HEAD", false);
    });
    own("Git: Compare the project with\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().project_pick(false);
    });
    own("Git: Compare the branch with\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().project_pick(true);
    });
    own("Git: Show the commit of the line", {}, [this] {
        if (Commands::git_ready(*this)) git().blame_commit();
    });
    own("Git: Blame the line's commit's parent", {}, [this] {
        if (Commands::git_ready(*this)) git().blame_back();
    });
    own("Git: Diffs in two columns or one", {}, [this] { git().view_toggle(); });
    own("Git: Search the history\xE2\x80\xA6", {}, [this] {
        if (!Commands::git_ready(*this)) return;
        find_choose(kFindInput, "Search the history", git().searched(), [this](const std::string& text) {
            Commands::show_tab(*this, Commands::kGit, false);
            git().command("find", text);
        });
    });
    own("Git: Compare the file with\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git().compare_pick();
    });
    own("Git: History of all branches", {}, [this] {
        if (!Commands::git_ready(*this)) return;
        Commands::show_tab(*this, Commands::kGit, false);
        git().command("allbranches", {});
    });
    own("Git: Rebase interactively onto\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().rebase_onto_pick();
    });
    own("Git: Merge the file's conflicts", {}, [this] {
        if (!Commands::git_ready(*this)) return;
        if (pane_->doc->ed.path.empty()) return notify("Not a file in the repository");
        git().merge_open(full_path(pane_->doc->ed.path));
    });
    own("Git: Resolve the simple conflicts", {}, [this] {
        if (Commands::git_ready(*this)) git().merge_take(0, true);
    });
    own("Git: The file's history", {}, [this] {
        if (Commands::git_ready(*this)) git().history(false);
    });
    own("Git: The history of the lines chosen", {}, [this] {
        if (Commands::git_ready(*this)) git().history(true);
    });
    own("Git: Copy a link to the lines on the server", {}, [this] {
        if (Commands::git_ready(*this)) git().permalink();
    });
    own("Git: Where HEAD has been (reflog)\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().reflog();
    });
    own("Git: Undo the last git action", {}, [this] {
        if (Commands::git_ready(*this)) git_more().undo();
    });
    own("Git: Fix up a commit with what is staged\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().fixup_pick();
    });
    own("Git: Squash the fixups into their commits (autosquash)", {}, [this] {
        if (Commands::git_ready(*this)) git_more().autosquash();
    });
    own("Git: Save commits as patches\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().patches_out();
    });
    own("Git: Apply a patch or a mailbox\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().patches_in();
    });
    own("Git: Stop applying the mailbox (am --abort)", {}, [this] {
        if (Commands::git_ready(*this)) git().act({"am", "--abort"}, "Abort applying patches");
    });
    own("Git: Read the failed CI jobs' logs into Problems", {}, [this] {
        if (Commands::git_ready(*this)) git_more().ci_failed_logs();
    });
    // (The Git tab's actions on a row, as commands, to find and to bind:
    // on the file or branch in front, or asked for.)
    own("Git: Abort the merge, rebase or cherry-pick", {}, [this] {
        if (Commands::git_ready(*this)) git_more().abort();
    });
    own("Git: Delete a branch\xE2\x80\xA6", {}, [this] {
        if (Commands::git_ready(*this)) git_more().branch_delete_pick();
    });
    own("Git: Discard the file's changes", {}, [this] {
        if (Commands::git_ready(*this)) git_more().discard_front();
    });
    git_action("Git: Unstage all", "unstageall");
    git_action("Git: Stash including new files", "stashall");
    git_action("Git: Stash, keeping what is staged", "stashkeep");
    git_action("Git: Force push (with lease)", "forcepush");
    for (const auto& [title, verb] : {std::pair{"Git: Apply a stash\xE2\x80\xA6", "apply"}, std::pair{"Git: Pop a stash\xE2\x80\xA6", "pop"},
                                      std::pair{"Git: Drop a stash\xE2\x80\xA6", "drop"}, std::pair{"Git: Show a stash\xE2\x80\xA6", "showstash"}})
        own(title, {}, [this, v = std::string(verb)] {
            if (Commands::git_ready(*this)) git_more().stash_pick(v);
        });
    // The command menu, opened in any mode (Vim's \ opens it in Normal mode too).
    own("Open the command menu", {key(SDLK_SEMICOLON, kP)}, [this] { leader().toggle(); });
    for (u32 i = 0; i < c.size(); ++i) commands_->by_title.emplace(c[i].title, i);  // (the first of a title, as the search finds it)
    // What each needs to be offered, by its name (kNeeds), and the wave
    // tab's, the terminals' and the cells' as their helpers made them.
    for (const NeedOf& n : kNeeds)
        if (const auto it = commands_->by_title.find(n.title); it != commands_->by_title.end()) c[it->second].needs |= n.needs;
    for (Commands::Command& cmd : c) cmd.needs |= (cmd.waves ? kNeedWaves : 0u) | (cmd.term ? kNeedTerm : 0u) | (cmd.cells ? kNeedCells : 0u);
    // Whether what a command turns on or off is on, for the command search.
    auto state = [&](std::string_view title, std::function<int()> on) {
        if (const auto it = commands_->by_title.find(title); it != commands_->by_title.end()) c[it->second].state = std::move(on);
    };
    state("Soft wrap (on or off)", [this] { return wrap_on() ? 1 : 0; });
    state("Distraction-free mode (on or off)", [this] { return focus_mode_ == kFocusPlain ? 1 : 0; });
    state("Presentation mode (on or off)", [this] { return focus_mode_ == kFocusShow ? 1 : 0; });
    state("Give the split the whole window (on or off)", [this] { return split_filled_.empty() ? 0 : 1; });
    state("Show or hide the side panel", [this] { return panel_px() > 0 ? 1 : 0; });
    state("Show or hide the Inspector", [this] { return lab_inspector_on() ? 1 : 0; });
    state("Show or hide the terminal", [this] { return dock_pane() ? 1 : 0; });
    state("Show or hide who changed each line (git blame)", [this] { return pane_->doc->blame_on ? 1 : 0; });
    for (Commands::Command& cmd : c) cmd.builtin = cmd.keys;
    for (const auto& [was, now] : kRenamed)  // (a name it had finds it too)
        if (const auto it = commands_->by_title.find(now); it != commands_->by_title.end()) commands_->by_title.emplace(was, it->second);
}

// A chord in Vim's notation, as init.lua's blit.keys writes it: "<C-S-y>",
// "<D-k>" (Cmd on a Mac; Ctrl, the editor's own key, elsewhere), "<A-z>",
// "<F5>". False, saying why in *err, if it is not one key with its mods.
static bool chord_of(std::string_view notation, Chord* out, std::string* err) {
    std::vector<MapKey> keys;
    if (!parse_keys(notation, "\\", &keys, err)) return false;
    if (keys.size() != 1) return *err = "\"" + std::string(notation) + "\" is not one key (a run of keys is a mapping's: blit.map)", false;
    const MapKey& k = keys[0];
    int mod = 0;
    if (k.mods & MapKey::kCmd) mod |= kPrimaryMod;
    if (k.mods & MapKey::kCtrl) mod |= SDL_KMOD_CTRL;
    if (k.mods & MapKey::kAlt) mod |= SDL_KMOD_ALT;
    if (k.mods & MapKey::kShift) mod |= SDL_KMOD_SHIFT;
    SDL_Keycode key = 0;
    switch (k.kind) {
        case MapKey::kEsc: key = SDLK_ESCAPE; break;
        case MapKey::kEnter: key = SDLK_RETURN; break;
        case MapKey::kBackspace: key = SDLK_BACKSPACE; break;
        case MapKey::kTab: key = SDLK_TAB; break;
        case MapKey::kLeft: key = SDLK_LEFT; break;
        case MapKey::kRight: key = SDLK_RIGHT; break;
        case MapKey::kUp: key = SDLK_UP; break;
        case MapKey::kDown: key = SDLK_DOWN; break;
        case MapKey::kHome: key = SDLK_HOME; break;
        case MapKey::kEnd: key = SDLK_END; break;
        case MapKey::kPageUp: key = SDLK_PAGEUP; break;
        case MapKey::kPageDown: key = SDLK_PAGEDOWN; break;
        case MapKey::kDelete: key = SDLK_DELETE; break;
        case MapKey::kFn: key = k.ch >= 1 && k.ch <= 12 ? static_cast<SDL_Keycode>(SDLK_F1 + k.ch - 1) : 0; break;
        default:
            if (k.ch >= 'A' && k.ch <= 'Z') key = static_cast<SDL_Keycode>(k.ch - 'A' + 'a'), mod |= SDL_KMOD_SHIFT;  // (a capital: Shift and its letter)
            else if (k.ch > ' ' && k.ch < 0x7F) key = static_cast<SDL_Keycode>(k.ch);
            else if (k.ch == ' ') key = SDLK_SPACE;
    }
    if (!key) return *err = "\"" + std::string(notation) + "\" is not a key a command can have", false;
    if (!(mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && k.kind != MapKey::kFn)
        return *err = "\"" + std::string(notation) + "\" has no Ctrl, Alt or Cmd: it is the text's (give it one, or map it with blit.map)", false;
    out->key = key;
    out->mods = mods_of(static_cast<SDL_Keymod>(mod));
    return true;
}

// init.lua's blit.keys["Show Build"] = "<C-S-y>" (or a list of them, or
// false for none): the command's keys, wherever they are shown, and the
// keys that run it; another command that had one of them no longer does.
// "" if done, else what was wrong.
std::string App::command_keys_set(std::string_view title, const std::vector<std::string>* chords) {
    if (!commands_) return "the commands are not made yet";
    const u32 id = command_id(title);
    if (id == ~0u) return "blit.keys: no command is called \"" + std::string(title) + "\" (the command search's names)";
    std::vector<Chord> keys;
    for (const std::string& n : chords ? *chords : std::vector<std::string>()) {
        Chord ch;
        std::string err;
        if (!chord_of(n, &ch, &err)) return "blit.keys[\"" + std::string(title) + "\"]: " + err;
        keys.push_back(ch);
    }
    auto same = [](const Chord& a, const Chord& b) { return a.key == b.key && a.mods == b.mods; };
    for (Commands::Command& c : commands_->all) {  // (one key, one command)
        const size_t had = c.keys.size();
        std::erase_if(c.keys, [&](const Chord& o) { return std::ranges::any_of(keys, [&](const Chord& k) { return same(k, o); }); });
        if (c.keys.size() != had) c.user = true;
    }
    Commands::Command& c = commands_->all[id];
    c.keys = std::move(keys);
    c.user = commands_->rebound = true;
    menu_keys_sync();
    dirty_ = true;
    return {};
}

// init.lua read again: every command's keys blit's own once more.
void App::command_keys_reset() {
    if (!commands_ || !commands_->rebound) return;
    for (Commands::Command& c : commands_->all) c.keys = c.builtin, c.user = false;
    commands_->rebound = false;
    menu_keys_sync();
}

u32 App::command_needs(std::string_view title) const {
    const u32 id = command_id(title);
    return id == ~0u ? 0 : commands_->all[id].needs;
}

std::string App::command_needs_check() const {
    std::string out;
    for (const NeedOf& n : kNeeds)
        if (command_id(n.title) == ~0u) out += "needs: no command \"" + std::string(n.title) + "\"\n";
    return out;
}

// What is in front (and open) that commands need: CommandNeed's bits.
u32 App::front_have() const {
    const Doc& front = *pane_->doc;
    u32 have = 0;
    if (front.wave) have |= kNeedWaves;
    if (front.term) have |= kNeedTerm;
    const std::string lang = front.term ? std::string() : file_language();
    if (front.nb || lang == "python" || lang == "julia" || lang == "r" || lang == "matlab") have |= kNeedCells;
    if (front.pdf) have |= kNeedPdf;
    if (front.hex) have |= kNeedHex;
    const std::string& path = front.ed.path;
    if (front.jtree || (front.has_own_text() && (path.ends_with(".json") || path.ends_with(".geojson") || path.ends_with(".ipynb") || lang == "json"))) have |= kNeedJson;
    if (front.table && TableTabs::is_db_path(path)) have |= kNeedDb;
    if (!path.empty() && TableTabs::is_table_path(path)) have |= kNeedCsv;
    if (front.image || (!path.empty() && (ImageTabs::is_picture_path(path) || ImageTabs::is_data_path(path)))) have |= kNeedPicture;
    App& self = const_cast<App&>(*this);  // (asking changes nothing)
    if (self.serial_mon().here(nullptr, false)) have |= kNeedSerial | kNeedStream;
    else if (self.serial_mon().stream_here(nullptr, false)) have |= kNeedStream;
    if (front.has_own_text()) have |= kNeedText;
    return have;
}

bool App::command_offered(std::string_view title) const { return lab_allows(title) && command_here(title); }

u32 App::command_id(std::string_view title) const {
    if (!commands_) return ~0u;
    const auto it = commands_->by_title.find(title);
    return it == commands_->by_title.end() ? ~0u : it->second;
}

size_t App::command_count() const { return commands_ ? commands_->all.size() : 0; }

const std::string& App::command_title(size_t id) const { return commands_->all[id].title; }

bool App::command_here(std::string_view title) const {
    const u32 id = command_id(title);
    if (id == ~0u) return true;  // (a plugin's: wherever it is)
    const u32 front = commands_->all[id].needs & ~(kNeedProject | kNeedReady);
    return !front || (front & ~front_have()) == 0;
}

// Cmd+F: a search in the file in front, starting from the selection (its
// first line) or else the word at the cursor, which is put there selected,
// so that typing replaces it. With modes it is Vim's / with that typed (as
// a pattern that finds it as it stands); without, and for Cmd+Option+F in
// either case, the box that finds (and replaces) in the file.
void App::comment_lines() {
    Doc& d = *pane_->doc;
    if (!d.has_own_text() || d.settings) return;
    if (panel_has_keyboard()) panel_focus(false);
    vim_attach();
    vim_language();  // (the file's comment syntax)
    if (vim_->comment_left.empty()) return notify("No comment syntax is known for " + (file_language().empty() ? std::string("this file") : file_language()));
    Editor& ed = d.ed;
    if (cfg_.modal && vim_->mode() != Vim::kInsert && vim_->mode() != Vim::kReplace) {  // (as gc and gcc are, Visual mode left)
        const bool visual = vim_->mode() == Vim::kVisual || vim_->mode() == Vim::kVisualLine || vim_->mode() == Vim::kVisualBlock;
        vim_->keys(ed, visual ? "gc" : "gcc");
        vim_after(Vim::kHandled);
        dirty_ = true;
        return;
    }
    const u64 lo = ed.sel_min(), hi = ed.sel_max();
    const u64 l0 = ed.buf.line_of(lo);
    u64 l1 = ed.buf.line_of(hi);
    if (hi > lo && l1 > l0 && hi == ed.buf.line_start(l1)) --l1;  // (a selection that ends where a line starts leaves that line be)
    vim_->toggle_comment(ed, l0, l1);
    if (!vim_->message().empty()) notify(vim_->message());
    vim_after(Vim::kHandled);
    dirty_ = true;
}

void App::find_in_file(bool replace) {
    Doc& d = *pane_->doc;
    if (d.term) {  // a terminal: the box, over the lines it keeps (never Vim's /: its keys are the program's)
        if (panel_has_keyboard()) panel_focus(false);
        lsp().lsp_close(LspFeature::kPopAll);
        finding().file_open(false, {});
        return;
    }
    if (!d.has_own_text() || d.ed.buf.size() == 0) return;  // (the start screen's empty file too)
    if (panel_has_keyboard()) panel_focus(false);
    Editor& ed = d.ed;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    if (cfg_.modal) {
        vim_attach();
        if (!vim_selection(&lo, &hi)) lo = hi = 0;
    }
    std::string what = hi > lo ? ed.buf.text(lo, std::min<u64>(hi - lo, 400)) : std::string();
    what.resize(std::min(what.size(), what.find_first_of("\r\n")));
    if (what.empty()) what = word_at(ed.buf, ed.cursor());
    lsp().lsp_close(LspFeature::kPopAll);
    if (cfg_.modal && !replace) {
        if (find_open_) find_close(false);
        vim_->open_command(ed, '/', regex_escape(what), true);
        vim_after(Vim::kHandled);
        return;
    }
    finding().file_open(replace, what);
}

// The commands' keys this file handles (the others are their owners').
bool App::command_key(const SDL_KeyboardEvent& k) {
    if (!commands_) return false;
    // The box a change's mark offers and its old text's (appgit.cpp); the
    // settings screen's keys, a folder's listing's, and a merge's, a
    // rebase's, a blame's or a diff tab's own (appgit.cpp).
    if (git().boxes_key(k)) return true;
    const bool text_keys = !find_open_ && !panel_has_keyboard();
    if (text_keys && pane_->doc->settings) {
        if (settings_key(k)) return true;
    } else if (text_keys && pane_->doc->dired) {
        if (dired().key(k)) return true;
    } else if (git().view_key(k)) {
        return true;
    }
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    // init.lua's keys (blit.keys) first, whoever had them before; and a key
    // blit gives a command that init.lua took away (or gave to another)
    // does nothing (Vim, a terminal and a mapping that want it have had it).
    if (commands_->rebound && !command_sending_) {
        for (u32 i = 0; i < commands_->all.size(); ++i) {
            const Commands::Command& c = commands_->all[i];
            if (!c.user) continue;
            for (const Chord& ch : c.keys)
                if (ch.key == key && ch.mods == m) {
                    palette_run(i);
                    return true;
                }
        }
        for (const Commands::Command& c : commands_->all) {
            if (!c.user) continue;
            for (const Chord& ch : c.builtin)
                if (ch.key == key && ch.mods == m && std::ranges::none_of(c.keys, [&](const Chord& o) { return o.key == key && o.mods == m; })) return true;
        }
    }
    // (The panel's own keys for another of its tabs: which tab a command
    // showed last no longer says which has the keyboard.)
    for (const Commands::Command& c : commands_->all) {
        if (!c.here) continue;
        for (const Chord& ch : c.keys)
            if (ch.key == key && ch.mods == m) {
                c.run();
                return true;
            }
    }
    return false;
}

// Whether a key is one of the commands' chords (any command's, whoever
// handles it), without running it.
bool App::command_has_key(const SDL_KeyboardEvent& k) const {
    if (!commands_) return false;
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    for (const Commands::Command& c : commands_->all)
        for (const Chord& ch : c.keys)
            if (ch.key == key && ch.mods == m) return true;
    return false;
}

// The commands a chord is a key of (any command's, whoever handles it).
std::vector<std::string> App::commands_with_key(const SDL_KeyboardEvent& k) const {
    std::vector<std::string> out;
    if (!commands_) return out;
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    for (const Commands::Command& c : commands_->all)
        for (const Chord& ch : c.keys)
            if (ch.key == key && ch.mods == m) {
                out.push_back(c.title);
                break;
            }
    return out;
}

// Commands that were renamed (kRenamed): an init.lua, a plugin or a key
// mapping written with the old name still finds the command.
namespace {
std::string_view command_renamed(std::string_view title) {
    for (const auto& [was, now] : kRenamed)
        if (title == was) return now;
    return title;
}
}  // namespace

// A command by its name, as the command search lists it (else one whose
// name starts so, any case): run as the search would. False if none is.
bool App::command_run_named(std::string_view title) {
    title = command_renamed(title);
    const std::vector<PaletteItem> items = palette_items();
    auto lower = [](std::string_view x) {
        std::string out(x);
        for (char& c : out) c = static_cast<char>(std::tolower(static_cast<u8>(c)));
        return out;
    };
    const std::string want = lower(title);
    for (int pass = 0; pass < 3; ++pass)
        for (const PaletteItem& it : items)
            if (pass == 0 ? it.title == title : pass == 1 ? lower(it.title) == want : lower(it.title).starts_with(want)) {
                palette_run(it.id);
                dirty_ = true;
                return true;
            }
    // (One not offered here, by its whole name or a name it had: run all the same, to say why it cannot.)
    if (command_by_title(title)) {
        dirty_ = true;
        return true;
    }
    return false;
}

// For the tests: each chord that two commands have (on this system's list),
// with the commands' names; "" when there is none.
std::string App::command_clashes() {
    std::string out;
    if (!commands_) return out;
    const std::vector<Commands::Command>& all = commands_->all;
    for (size_t i = 0; i < all.size(); ++i)
        for (const Chord& ch : all[i].keys)
            for (size_t j = i + 1; j < all.size(); ++j)
                for (const Chord& other : all[j].keys)
                    if (ch.key == other.key && ch.mods == other.mods)
                        out += chord_text(ch.key, keymod_of(ch.mods)) + ": " + all[i].title + " / " + all[j].title + "\n";
    return out;
}

bool App::command_key_now(std::string_view title, SDL_KeyboardEvent* out) {
    if (!commands_) return false;
    const Commands::Command* found = nullptr;
    for (int pass = 0; pass < 2 && !found; ++pass)
        for (const Commands::Command& c : commands_->all)
            if (pass == 0 ? c.title == title : std::string_view(c.title).starts_with(title)) {
                found = &c;
                break;
            }
    if (!found || found->keys.empty()) return false;
    auto event = [](const Chord& ch) {
        SDL_KeyboardEvent e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key = ch.key;
        e.mod = keymod_of(ch.mods);
        e.down = true;
        return e;
    };
    *out = event(found->keys[0]);
    if (!pane_ || !pane_->doc) return true;  // (asked while a split is being made: nothing in it for Vim yet)
    for (const Chord& ch : found->keys)
        if (const SDL_KeyboardEvent e = event(ch); !modal().owns_key(e)) {
            *out = e;
            break;
        }
    return true;
}

bool App::command_exists(std::string_view title) const {
    title = command_renamed(title);
    if (script_)  // (a plugin's command, by its title)
        for (const ScriptUi::Command& c : script_->commands)
            if (!c.title.empty() && c.title == title) return true;
    return command_id(title) != ~0u;  // (a name it had too)
}

bool App::command_builtin(std::string_view title) const {
    return commands_ && std::ranges::any_of(commands_->all, [&](const Commands::Command& c) { return c.title == title; });
}

bool App::command_by_title(std::string_view title) {
    title = command_renamed(title);
    if (script_)
        for (u32 i = 0; i < script_->commands.size(); ++i)
            if (!script_->commands[i].title.empty() && script_->commands[i].title == title) {
                palette_run(0x80000000u | i);
                return true;
            }
    if (const u32 id = command_id(title); id != ~0u) {  // (by a name it had too)
        palette_run(id);
        return true;
    }
    return false;
}

std::string App::command_keys(std::string_view title, size_t which) {
    if (!commands_ || !font_) return {};
    for (const Commands::Command& c : commands_->all)
        if (c.title == title && !c.keys.empty()) {
            const auto& k = c.keys[std::min(which, c.keys.size() - 1)];
            return key_symbols(chord_text(k.key, keymod_of(k.mods)), *font_);
        }
    return {};
}

// A command's key that works where the keyboard is now (not one Vim's
// modes have here), as the hints write it; "" if it has none.
std::string App::command_keys_now(std::string_view title) {
    SDL_KeyboardEvent e{};
    if (!font_ || !command_key_now(title, &e)) return {};
    return key_symbols(chord_text(e.key, e.mod), *font_);
}

std::vector<App::PaletteItem> App::palette_items(bool all) {
    std::vector<PaletteItem> out;
    if (!commands_) return out;
    // (Those for what is in front: the waves', a terminal's, a cell's, a
    // PDF's ... only with it there. The project's kinds: Find leaves out.)
    const u32 have = front_have();
    for (u32 i = 0; i < commands_->all.size(); ++i) {
        const Commands::Command& c = commands_->all[i];
        if (const u32 front = c.needs & ~(kNeedProject | kNeedReady); !all && (front & ~have)) continue;
        PaletteItem it{c.title, {}, i, c.state ? c.state() : -1};
        // (The keys that work in the tab in front first: Ctrl+W is Vim's in
        // Normal mode, so Close the tab shows Ctrl+F4 first there.)
        std::vector<Chord> keys = c.keys;
        if (kCtrlShared) std::ranges::stable_partition(keys, [&](const Chord& ch) {
                SDL_KeyboardEvent e{};
                e.type = SDL_EVENT_KEY_DOWN;
                e.key = ch.key;
                e.mod = keymod_of(ch.mods);
                e.down = true;
                return modal().key_taken_by(e).empty();
            });
        for (const Chord& ch : keys) it.keys += (it.keys.empty() ? "" : "  ") + chord_text(ch.key, keymod_of(ch.mods));
        if (cfg_.modal)  // (and its keys in Normal mode, for a daily one)
            for (const VimCommandKey& v : kVimCommands)
                if (c.title == v.title) it.keys += (it.keys.empty() ? "g" : "  g") + std::string(1, v.key);
        out.push_back(std::move(it));
    }
    // The scripts' commands (:Name), run as Vim's command line would.
    if (script_)
        for (u32 i = 0; i < script_->commands.size(); ++i) {
            const auto& sc = script_->commands[i];
            if (!sc.title.empty()) out.push_back({sc.title, ":" + sc.name, 0x80000000u | i});  // (a plugin's, by the name it gave it)
            else out.push_back({":" + sc.name + (sc.desc.empty() ? "" : "  " + sc.desc), {}, 0x80000000u | i});
        }
    // The scripts' mappings of one chord (Cmd+B, F5, Alt+J...), which take
    // that key from a command in their modes: keys looked up find them too.
    if (script_)
        for (u32 i = 0; i < script_->maps.all().size(); ++i) {
            const Keymaps::Map& m = script_->maps.all()[i];
            if (m.lhs.size() != 1 || (m.lhs[0].kind == MapKey::kChar && !(m.lhs[0].mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd)))) continue;
            std::string modes;
            for (const auto& [bit, letter] : {std::pair{Keymaps::kNormal, 'n'}, {Keymaps::kInsert, 'i'}, {Keymaps::kVisual, 'v'}, {Keymaps::kPending, 'o'}, {Keymaps::kCommand, 'c'}})
                if (m.modes & bit) modes += letter;
            const std::string what = m.fn >= 0 ? (m.desc.empty() ? std::string("<function>") : m.desc) : m.keys + (m.desc.empty() ? "" : "  " + m.desc);
            const SDL_KeyboardEvent press = press_of(m.lhs[0]);
            out.push_back({"Mapping " + key_notation(m.lhs) + " (" + modes + "): " + what, chord_text(press.key, press.mod), kMappingItem | i});
        }
    return out;
}

void App::palette_run(u32 id) {
    if ((id & 0xC0000000u) == kMappingItem) {  // a mapping, as its key would run it
        const u32 i = id & ~kMappingItem;
        if (!script_ || i >= script_->maps.all().size()) return;
        const Keymaps::Map m = script_->maps.all()[i];
        script_run_map(m);
        dirty_ = true;
        return;
    }
    if (id & 0x80000000u) {
        const u32 i = id & 0x7FFFFFFFu;
        if (!script_ || i >= script_->commands.size()) return;
        VimRequest q;
        q.kind = VimRequest::kEx;
        q.name = script_->commands[i].name;
        script_ex(q);
        dirty_ = true;
        return;
    }
    if (!commands_ || id >= commands_->all.size()) return;
    const Commands::Command& c = commands_->all[id];
    if (c.run) {
        c.run();
    } else if (!c.builtin.empty()) {  // the very key blit gives it, through the handlers that own it
        SDL_KeyboardEvent ev{};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key = c.builtin[0].key;
        ev.mod = keymod_of(c.builtin[0].mods);
        ev.down = true;
        command_sending_ = true;  // (the editor's, even where Vim has the key)
        on_key(ev);
        command_sending_ = false;
    }
    dirty_ = true;
}

// ---------------------------------------------------------------- what the new keys do

// The tab in front, one place left or right among its split's tabs.
void App::tab_shift(int by) {
    const size_t n = pane_->docs.size(), at = pane_->tab;
    if (by < 0 && at > 0) move_doc(pane_, at, pane_, at - 1);
    else if (by > 0 && at + 1 < n) move_doc(pane_, at, pane_, at + 2);
}

// The tab in front, into the split on that side (made, if there is none).
void App::tab_to_split(Edge edge) {
    Pane* const from = pane_;
    const int cx = (from->x0 + from->x1) / 2, cy = (from->y0 + from->y1) / 2;
    Pane* to = edge == kEdgeLeft    ? pane_at(from->x0 - 4, cy)
               : edge == kEdgeRight ? pane_at(from->x1 + 4, cy)
               : edge == kEdgeTop   ? pane_at(cx, from->y0 - 4)
                                    : pane_at(cx, from->y1 + 4);
    if (to == from) to = nullptr;
    if (!to && from->docs.size() < 2) {
        // Its only tab is the split: the split itself goes to that side of
        // the one next to it (the terminals' below the file: beside it), as
        // dragging the tab to that edge does.
        const bool across = edge == kEdgeLeft || edge == kEdgeRight;
        Pane* next = across ? pane_at(cx, from->y0 - 4) : pane_at(from->x0 - 4, cy);
        if (!next || next == from) next = across ? pane_at(cx, from->y1 + 4) : pane_at(from->x1 + 4, cy);
        if (!next || next == from) return notify("Its only tab, in the only split: nowhere to move it");
        pane_beside(from, next, edge);
        focus_pane(from);
        return;
    }
    if (!to) {
        to = split_pane(from, edge);
        if (!to) return;
        move_doc(from, from->tab, to, 0);
        // The split was made with a new empty file in it: that goes.
        for (size_t i = 0; i < to->docs.size(); ++i) {
            const Doc& d = *to->docs[i];
            if (to->docs.size() > 1 && d.ed.path.empty() && !d.ed.modified() && d.ed.buf.size() == 0 && d.has_own_text() && d.title.empty()) {
                Pane* const keep = pane_;
                pane_ = to;
                tab_close(i, true);
                pane_ = keep;
                break;
            }
        }
    } else {
        move_doc(from, from->tab, to, to->docs.size());
    }
    focus_pane(to);
    dirty_ = true;
}

// The focused split, wider (or narrower), or taller (or shorter): the
// nearest division of the window the right way round moves, by a twentieth.
void App::split_grow(bool across, int by) {
    // The path from the root to the focused pane's leaf.
    std::vector<SplitNode*> path;
    std::function<bool(SplitNode*)> find = [&](SplitNode* n) {
        if (!n) return false;
        path.push_back(n);
        if (n->pane == pane_) return true;
        if (find(n->a.get()) || find(n->b.get())) return true;
        path.pop_back();
        return false;
    };
    if (!find(tree_of(pane_).get())) return;
    for (size_t i = path.size() - 1; i-- > 0;) {
        SplitNode* n = path[i];
        if (!n->a || !n->b || n->side_by_side != across) continue;
        const bool first = n->a.get() == path[i + 1];
        const float d = 0.05f * static_cast<float>(by) * (first ? 1.0f : -1.0f);
        n->share = std::clamp(n->share + d, 0.1f, 0.9f);
        place_panes(px_w_, px_h_);
        for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
        dirty_ = true;
        return;
    }
}

// Ctrl-W =: the splits of each row and column made the same size (the
// terminals' split along the bottom kept as it is).
void App::splits_equal() {
    auto terms = [](const SplitNode* n) {
        std::function<bool(const SplitNode*)> all = [&](const SplitNode* m) -> bool {
            if (!m) return true;
            if (m->pane) return !m->pane->docs.empty() && std::ranges::all_of(m->pane->docs, [](const std::shared_ptr<Doc>& d) { return static_cast<bool>(d->term); });
            return all(m->a.get()) && all(m->b.get());
        };
        return all(n);
    };
    std::function<float(const SplitNode*, bool)> weight = [&](const SplitNode* n, bool across) -> float {
        if (!n || n->pane) return 1.0f;
        if (n->side_by_side == across) return weight(n->a.get(), across) + weight(n->b.get(), across);
        return std::max(weight(n->a.get(), across), weight(n->b.get(), across));
    };
    std::function<void(SplitNode*)> even = [&](SplitNode* n) {
        if (!n || n->pane || !n->a || !n->b) return;
        if (!terms(n->a.get()) && !terms(n->b.get())) {
            const float wa = weight(n->a.get(), n->side_by_side), wb = weight(n->b.get(), n->side_by_side);
            n->share = std::clamp(wa / (wa + wb), 0.1f, 0.9f);
        }
        even(n->a.get()), even(n->b.get());
    };
    even(tree_of(pane_).get());
    place_panes(px_w_, px_h_);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    dirty_ = true;
}

// The split in front all but the whole window (the output of a test run
// read at length): each division above it gives its side nearly all; the
// same again puts the divisions back as they were.
void App::split_fill() {
    std::vector<SplitNode*> path;
    std::function<bool(SplitNode*)> find = [&](SplitNode* n) {
        if (!n) return false;
        path.push_back(n);
        if (n->pane == pane_) return true;
        if (find(n->a.get()) || find(n->b.get())) return true;
        path.pop_back();
        return false;
    };
    if (!split_filled_.empty()) {
        std::function<bool(const SplitNode*, const SplitNode*)> holds = [&](const SplitNode* n, const SplitNode* x) { return n && (n == x || holds(n->a.get(), x) || holds(n->b.get(), x)); };
        for (const auto& [n, share] : split_filled_)
            if (holds(tree_of(pane_).get(), n)) n->share = share;
        split_filled_.clear();
    } else {
        if (!find(tree_of(pane_).get()) || path.size() < 2) return notify("The only split: it has the whole window", 1);
        for (size_t i = 0; i + 1 < path.size(); ++i) {
            SplitNode* n = path[i];
            if (!n->a || !n->b) continue;
            split_filled_.emplace_back(n, n->share);
            n->share = n->a.get() == path[i + 1] ? 0.95f : 0.05f;
        }
    }
    place_panes(px_w_, px_h_);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    dirty_ = true;
}

}  // namespace blit

// ---------------------------------------------------------------- the menu bar

#if defined(__APPLE__)
namespace blit {

namespace {

// The commands clicked in the menu bar, for the main loop to run (a click
// comes while SDL reads events, on the main thread).
std::vector<u32>& menu_clicked() {
    static std::vector<u32> ids;
    return ids;
}

// The commands in the menu bar (by id), and which of them were shown last.
std::vector<int>& menu_ids() {
    static std::vector<int> ids;
    return ids;
}
std::string& menu_shown() {
    static std::string s;
    return s;
}
std::string& menu_stamp() {  // (what the shown ones were said for)
    static std::string s;
    return s;
}

void menu_click(int id) {
    menu_clicked().push_back(static_cast<u32>(id));
    post_wake(Wake::kMenu);
}

// A chord as Cocoa writes a key equivalent: its character (0: none it can
// show) and its modifiers (1 Cmd, 2 Shift, 4 Option, 8 Control).
unsigned menu_key(const Chord& c, unsigned* mods) {
    *mods = (c.mods & kP ? 1u : 0u) | (c.mods & kS ? 2u : 0u) | (c.mods & kA ? 4u : 0u) | (c.mods & kC ? 8u : 0u);
    const SDL_Keycode k = c.key;
    if (k >= SDLK_F1 && k <= SDLK_F12) return 0xF704 + static_cast<unsigned>(k - SDLK_F1);
    switch (k) {
        case SDLK_UP: return 0xF700;
        case SDLK_DOWN: return 0xF701;
        case SDLK_LEFT: return 0xF702;
        case SDLK_RIGHT: return 0xF703;
        case SDLK_HOME: return 0xF729;
        case SDLK_END: return 0xF72B;
        case SDLK_PAGEUP: return 0xF72C;
        case SDLK_PAGEDOWN: return 0xF72D;
        case SDLK_DELETE: return 0xF728;
        case SDLK_BACKSPACE: return 0x7F;
        case SDLK_RETURN: return '\r';
        case SDLK_TAB: return '\t';
        case SDLK_ESCAPE: return 0x1B;
        default: break;
    }
    if (k >= 0x20 && k < 0x7F) return static_cast<unsigned>(k);
    return 0;
}

}  // namespace

// blit's commands in the system's menu bar, as a Mac app has them: every
// command of the command menu's (\), each menu one or more of its groups
// (their own groups submenus), the ones a Mac app puts first first, each
// with its keys. The keys stay the window's (blit runs a key as where it
// was pressed has it); a click runs the command as the command search
// would. Each command is in one place (Help's few aside).
void App::menu_create() {
    if (!commands_) return;
    static const struct Top {
        const char* name;
        const char* groups;  // the command menu's groups, by their keys: "f" its items here, ">R" a submenu; "^" the top's own
        std::vector<const char*> head;  // first, in this order ("-": a line between)
    } kTops[] = {
        {"File", "f q >R",
         {"New file", "Open a file\xE2\x80\xA6", "Open a folder\xE2\x80\xA6", "New project\xE2\x80\xA6", "Connect to a server\xE2\x80\xA6", "-", "Save", "Save as\xE2\x80\xA6", "Save with sudo",
          "Save all", "-", "Close the tab"}},
        {"Edit", "E", {"Undo", "Redo", "-", "Cut", "Copy", "Paste", "Select all", "-", "Find in this file", "Replace in this file"}},
        {"View", "u >x >w >W",
         {"Open the command menu", "Command search", "-", "Show or hide the side panel", "Show Files", "Show Problems", "Show Git", "Show Build", "Show Tests", "Show Targets",
          "Show or hide the Inspector", "Show Debug", "Show Profile", "Show or hide the terminal", "-", "Make the text bigger", "Make the text smaller", "Reset text size", "Make the interface bigger", "Make the interface smaller", "Reset the interface size",
          "Make this split's text bigger", "Make this split's text smaller", "Reset this split's text size", "Soft wrap (on or off)", "Distraction-free mode (on or off)",
          "Choose a theme\xE2\x80\xA6"}},
        {"Search", "s", {"Search in files", "Replace in files", "Search everywhere"}},
        {"Go", "^ b",
         {"Go to file", "Show the file's outline", "-", "Go to the definition", "Find references", "Go back", "Go forward", "-", "Go to the next problem",
          "Go to the previous problem", "-", "Go to the next tab", "Go to the previous tab"}},
        {"Code", "c >C >y >n >m", {}},
        {"Git", "g", {}},
        {"Run", "r >p",
         {"Build the project", "Run the chosen task", "Stop the build", "Edit the run configurations", "-", "Run the tests", "Run the test at the cursor", "Debug the test at the cursor", "-",
          "Record a profile of the Profile tab's program"}},
        {"Debug", "d",
         {"Start or continue debugging", "Stop debugging", "Restart debugging", "Pause the program being debugged", "Add or remove a breakpoint", "Step over", "Step into",
          "Step out"}},
        {"Terminal", "t", {}},
        {"Hardware", "h",
         {"Flash the board", "Attach to the running board", "Read the flash back and compare", "Choose the probe\xE2\x80\xA6", "-", "Open the board's serial monitor",
          "Open the board's RTT", "Show the peripherals", "Show the fault report", "Show the RTOS's tasks and queues", "Show the stack depth", "-",
          "Program the FPGA (SRAM)", "Program the FPGA's flash", "Show the timing paths", "Show the pins", "Open the last run's waves", "Run the simulation\xE2\x80\xA6",
          "Run a regression\xE2\x80\xA6", "Open a simulation log\xE2\x80\xA6"}},
    };
    // A group's submenu: its name as a Mac menu says it (none of them "Window", the system's).
    static const std::pair<const char*, const char*> kNames[] = {
        {"R", "Remote"}, {"RS", "Share and pair"}, {"x", "Problems"}, {"w", "Splits"}, {"W", "Waves"}, {"C", "C and C++"}, {"y", "Python"},
        {"n", "Notebook cells"}, {"m", "MATLAB"}, {"p", "Profile"}, {"gG", "GitHub and GitLab"}, {"gK", "Git LFS"}, {"gv", "Bisect"}, {"dR", "rr"}, {"dg", "GPU"},
        {"dM", "Memory"}, {"he", "ESP32"}, {"hq", "CAN bus"}, {"hV", "MCUboot and TrustZone"}, {"hH", "Filesystem images"}, {"hh", "Bench, USB, BLE and Wokwi"}, {"ho", "RTOS"}, {"hP", "PPK2"}, {"bW", "Working set"}, {"hv", "FPGA and Vivado"}, {"hu", "Simulation and UVM"}, {"hi", "Serial port"}, {"sQ", "Quickfix"},
    };
    // The File menu's rarer commands in submenus of their own, by what they
    // are for (the menu alone: their keys in the command menu stay as they
    // are), so that what is used every day is not lost in fifty items.
    static const std::pair<const char*, const char*> kFileSubs[] = {
        {"Add a folder beside the project\xE2\x80\xA6", "Folders"},
        {"Remove a folder added beside the project\xE2\x80\xA6", "Folders"},
        {"Open a folder in a new window\xE2\x80\xA6", "Folders"},
        {"Open a folder on this machine\xE2\x80\xA6", "Folders"},
        {"Edit the folder as text", "Folders"},
        {"Reveal in the file manager", "Folders"},
        {"Extract the archive chosen in Files to\xE2\x80\xA6", "Folders"},
        {"Trust this folder", "Folders"},
        {"Open the project's private settings (.blit/local.lua)", "Folders"},
        {"Compare with disk", "Compare"},
        {"Compare with another file\xE2\x80\xA6", "Compare"},
        {"Compare the bytes with another file\xE2\x80\xA6", "Compare"},
        {"Compare two folders\xE2\x80\xA6", "Compare"},
        {"Compare the picture with another\xE2\x80\xA6", "Compare"},
        {"Compare the firmware image with another build\xE2\x80\xA6", "Compare"},
        {"Open the file as hex", "View the file as"},
        {"Go to an offset in the hex view\xE2\x80\xA6", "View the file as"},
        {"Show as a tree", "View the file as"},
        {"Show the CSV or TSV file as a table, or as text", "View the file as"},
        {"Query this database in a buffer", "View the file as"},
        {"Go to page\xE2\x80\xA6", "View the file as"},
        {"Show the file's local history", "View the file as"},
        {"Show the undo tree", "View the file as"},
        {"Show the TODOs", "View the file as"},
        {"Change the encoding\xE2\x80\xA6", "Encoding and line endings"},
        {"Change the line endings\xE2\x80\xA6", "Encoding and line endings"},
        {"Allow editing this vendored file", "Encoding and line endings"},
        {"Save with sudo", "Save a copy"},
        {"Save a copy on this machine\xE2\x80\xA6", "Save a copy"},
        {"Save a copy on another machine\xE2\x80\xA6", "Save a copy"},
        {"Open init.lua", "Setup"},
        {"Choose a theme\xE2\x80\xA6", "Setup"},
        {"Install the grammar for this file's language", "Setup"},
        {"Install a missing program\xE2\x80\xA6", "Setup"},
        {"Put the blit command on the PATH", "Setup"},
        {"Check for updates", "Setup"},
    };
    auto file_sub = [&](const std::string& title) -> const char* {
        for (const auto& [t, sub] : kFileSubs)
            if (title == t) return sub;
        return nullptr;
    };
    const std::vector<LeaderFeature::CommandLeaf> tree = LeaderFeature::command_tree();
    auto group_name = [&](const std::string& keys) {
        for (const auto& [k, n] : kNames)
            if (keys == k) return std::string(n);
        for (const LeaderFeature::CommandLeaf& l : tree)
            if (l.group && l.keys == keys) {
                std::string n = l.label;
                for (char& ch : n)
                    if (ch == '/') ch = ',';
                if (!n.empty()) n[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(n[0])));
                return n;
            }
        return keys;
    };
    auto is_group = [&](const std::string& keys) { return std::ranges::any_of(tree, [&](const LeaderFeature::CommandLeaf& l) { return l.group && l.keys == keys; }); };

    const auto& all = commands_->all;
    std::vector<char> used(all.size(), 0);
    for (const char* t : {"Settings", "Quit"})
        if (const u32 id = command_id(t); id != ~0u) used[id] = 1;  // (the application menu's)
    blit_mac_menu_handler(menu_click);
    menu_ids().clear();
    menu_shown().clear();
    menu_stamp().clear();
    bool line = false;  // (a line waits for the next item, so none ends a menu or comes twice)
    std::string at;     // (the menu the last item went in)
    auto add = [&](const std::string& menu, const std::string& title, bool again) {
        const u32 id = command_id(title);
        if (id == ~0u || (used[id] && !again)) return;
        used[id] = 1;
        if (menu != at) line = false, at = menu;
        if (line) blit_mac_menu_add(menu.c_str(), "-", 0, 0, 0);
        line = false;
        unsigned key = 0, mods = 0;
        if (!all[id].keys.empty()) key = menu_key(all[id].keys.front(), &mods);
        if (!key) mods = 0;
        blit_mac_menu_add(menu.c_str(), title.c_str(), static_cast<int>(id), key, mods);
        menu_ids().push_back(static_cast<int>(id));
    };
    auto rule = [&](const std::string& menu) {
        if (at == menu) line = true;
    };
    for (const Top& top : kTops) {
        const std::string name = top.name;
        for (const char* t : top.head) {
            if (std::strcmp(t, "-") == 0) rule(name);
            else add(name, t, false);
        }
        rule(name);
        // Its groups: each one's own items here (or in its submenu), its groups' in theirs.
        std::string_view gs = top.groups;
        while (!gs.empty()) {
            const size_t sp = gs.find(' ');
            std::string g(gs.substr(0, sp));
            gs = sp == std::string_view::npos ? std::string_view() : gs.substr(sp + 1);
            const bool sub = g.starts_with('>');
            if (sub) g.erase(0, 1);
            const bool root = g == "^";
            const std::string base = sub ? name + "/" + group_name(g) : name;
            for (const LeaderFeature::CommandLeaf& l : tree) {
                if (l.group) continue;
                if (root ? l.keys.size() != 1 : (l.keys.size() <= g.size() || !l.keys.starts_with(g))) continue;
                std::string menu = base;
                for (size_t n = g.size() + 1; !root && n < l.keys.size(); ++n)
                    if (const std::string pre = l.keys.substr(0, n); is_group(pre)) menu += "/" + group_name(pre);
                if (const char* fs = name == "File" && !sub ? file_sub(l.command) : nullptr) menu = name + "/" + fs;
                add(menu, l.command, false);
            }
            rule(name);
        }
    }
    for (const char* t : {"Open the manual", "Show the keys", "-", "Open the command menu", "Command search", "Command search: find by keys", "-", "Search the documentation\xE2\x80\xA6",
                          "Open a man page\xE2\x80\xA6", "Show the messages", "-", "Check for updates", "About blit"}) {
        if (std::strcmp(t, "-") == 0) rule("Help");
        else add("Help", t, true);
    }
    if (const u32 id = command_id("Settings"); id != ~0u) blit_mac_menu_app_item("Settings", static_cast<int>(id));
    if (const u32 id = command_id("Quit"); id != ~0u) blit_mac_menu_app_item("Quit", static_cast<int>(id));
    blit_mac_menu_done();
    menu_filter();
}

// The menu bar's items as the command search has them: one for a kind of
// target the project does not have (an FPGA's without HDL and its
// constraints, a board's without firmware, a GPU's without kernels), or
// for a place the keyboard is not (the waves' without waves in front, a
// terminal's without one), is hidden, as it is left out everywhere else.
// Said again when what that turns on changes (looked at every tick, so
// only what is cheap to look at).
void App::menu_filter() {
    std::string stamp = lab_scanned() ? (lab_busy() ? "b" : "s") : "-";
    for (int k = 0; k < 16; ++k) stamp += lab_has(k) ? '1' : '0';
    const Doc& front = *pane_->doc;
    stamp += std::to_string(reinterpret_cast<uintptr_t>(&front)) + "/" + std::to_string(front_have()) + "/" + std::to_string(lab_have(false)) + "/" + std::to_string(lab_have(true)) + front.ed.path;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const auto& d : p->docs) stamp += "|" + std::to_string(reinterpret_cast<uintptr_t>(d.get()));
    if (stamp == menu_stamp()) return;
    menu_stamp() = stamp;
    std::string now(commands_->all.size(), '0');
    for (const int id : menu_ids()) {
        const std::string& t = commands_->all[static_cast<size_t>(id)].title;
        now[static_cast<size_t>(id)] = command_offered(t) ? '1' : '0';
    }
    std::string& was = menu_shown();
    if (now == was) return;
    was = now;
    blit_mac_menu_show_all(now.c_str());
}

void App::menu_take() {
    std::vector<u32> ids;
    ids.swap(menu_clicked());
    for (const u32 id : ids) palette_run(id);
    dirty_ = true;
}

// The menu bar's keys as the commands have them now (init.lua's blit.keys).
void App::menu_keys_sync() {
    if (!commands_) return;
    for (const int id : menu_ids()) {
        const auto& keys = commands_->all[static_cast<size_t>(id)].keys;
        unsigned key = 0, mods = 0;
        if (!keys.empty()) key = menu_key(keys.front(), &mods);
        blit_mac_menu_key(id, key, key ? mods : 0);
    }
}

}  // namespace blit
#else
namespace blit {
void App::menu_create() {}
void App::menu_keys_sync() {}
void App::menu_take() {}
void App::menu_filter() {}
}  // namespace blit
#endif

namespace blit {

// Every command's keys, as they are on this system now (and with the
// changes init.lua's blit.keys made), in a tab of their own: the key
// reference that never goes out of date.
void App::keys_show() {
    std::string out = "Keys of " + build_line() + "\n";
    out += std::string(kPrimaryMod == SDL_KMOD_GUI ? "" : "(Ctrl is the editor's own key here, where a Mac has Cmd.)\n");
    out += "Every command is also in the command search (" + chord_text(SDLK_P, static_cast<SDL_Keymod>(kPrimaryMod | SDL_KMOD_SHIFT)) +
           ") and in the command menu (\\ in Normal mode, or " + chord_text(SDLK_SEMICOLON, static_cast<SDL_Keymod>(kPrimaryMod)) + ").\n\n";
    std::vector<std::pair<std::string, std::string>> rows;
    size_t widest = 0;
    for (const PaletteItem& it : palette_items(true)) {
        if (it.keys.empty() || (it.id & 0xC0000000u)) continue;
        rows.emplace_back(it.keys, it.title);
        widest = std::max<size_t>(widest, width_of(it.keys));
    }
    for (const auto& [keys, title] : rows) out += keys + std::string(widest + 3 - width_of(keys), ' ') + title + "\n";
    text_tab("Keys", out);
}

// ---------------------------------------------------------------- a tab of text, and the keys' conflicts

bool vim_takes_ctrl(SDL_Keycode key, bool insert);  // (appvim.cpp)
SDL_KeyboardEvent press_of(const MapKey& m);  // (applua.cpp)

// A tab of text to read, made again in place when one of that title is
// already open (a report asked for twice is one tab).
void App::text_tab(const std::string& title, const std::string& text) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->read_only && p->docs[i]->title == title && p->docs[i]->ed.path.empty()) {
                Doc& d = *p->docs[i];
                d.ed.open_bytes({}, text);
                d.ed.mark_saved();
                focus_pane(p.get());
                tab_show(i);
                dirty_ = true;
                return;
            }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = d->report = d->no_numbers = true;  // (a report: read as one)
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    tab_show(pane_->tab + 1);
}

namespace {

std::string modes_text(u8 modes) {
    std::string out;
    for (const auto& [bit, letter] : {std::pair{Keymaps::kNormal, 'n'}, {Keymaps::kInsert, 'i'}, {Keymaps::kVisual, 'v'}, {Keymaps::kPending, 'o'}, {Keymaps::kCommand, 'c'}})
        if (modes & bit) out += letter;
    return out;
}

std::string who(const std::string& owner) { return owner.empty() ? std::string("init.lua") : "plugin " + owner; }

std::string where(const Keymaps::Map& m) {
    std::string w = m.context.empty() ? modes_text(m.modes) : "in " + m.context;
    if (m.buf) w += ", one buffer's";
    return w;
}

std::string what(const Keymaps::Map& m) {
    if (m.fn >= 0) return m.desc.empty() ? std::string("a function") : m.desc;
    return m.keys + (m.desc.empty() ? "" : "  (" + m.desc + ")");
}

}  // namespace

// Every binding that shadows another, by kind: the mappings (init.lua's,
// the plugins', a project's) against one another, against blit's commands
// and Vim's own keys, and the \ menu's keys.
std::string App::keys_conflict_text() {
    std::string out = "Key conflicts: what each binding below takes from another. (The one named first wins.)\n";
    size_t found = 0;
    auto section = [&](const char* title, const std::string& body) {
        if (body.empty()) return;
        out += "\n" + std::string(title) + "\n" + body;
        found += static_cast<size_t>(std::count(body.begin(), body.end(), '\n'));
    };
    std::vector<Keymaps::Map> maps;
    std::vector<Keymaps::Replaced> replaced;
    if (script_) maps = script_->maps.all(), replaced = script_->maps.replaced();
    // Mappings of the same keys made over one another (the later one is the one left).
    {
        std::string body;
        for (const Keymaps::Replaced& r : replaced)
            body += "  " + key_notation(r.lhs) + " (" + (r.context.empty() ? modes_text(r.modes) : "in " + r.context) + ")  " + who(r.now) + " over " + who(r.was) +
                    (r.was_desc.empty() ? "" : " (it was: " + r.was_desc + ")") + "\n";
        section("Mappings made over another's", body);
    }
    // A mapping that is the start of a longer one waits for the next key
    // (keys.timeout_ms) before it runs.
    {
        std::string body;
        for (const Keymaps::Map& a : maps)
            for (const Keymaps::Map& b : maps) {
                if (&a == &b || a.lhs.size() >= b.lhs.size() || a.context != b.context || (a.buf && b.buf && a.buf != b.buf)) continue;
                if (a.context.empty() && !(a.modes & b.modes)) continue;
                if (!std::equal(a.lhs.begin(), a.lhs.end(), b.lhs.begin())) continue;
                char ms[32];
                std::snprintf(ms, sizeof ms, "%g", static_cast<double>(cfg_.key_timeout_ms));
                body += "  " + key_notation(a.lhs) + " (" + where(a) + ", " + who(a.owner) + ") waits " + ms + " ms for " + key_notation(b.lhs) + " (" + who(b.owner) + ")\n";
            }
        section("Mappings that start longer ones", body);
    }
    // A mapping's first key that is one of blit's commands: the mapping has it first.
    {
        std::string body;
        for (const Keymaps::Map& m : maps) {
            const MapKey& k = m.lhs.front();
            if (k.kind == MapKey::kChar && !(k.mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd))) continue;
            const SDL_KeyboardEvent e = press_of(k);
            const std::vector<std::string> cmds = commands_with_key(e);
            if (cmds.empty()) continue;
            std::string names;
            for (const std::string& c : cmds) names += (names.empty() ? "" : ", ") + ("\"" + c + "\"");
            body += "  " + key_notation(m.lhs) + " (" + where(m) + ", " + who(m.owner) + ": " + what(m) + ") over blit's " + chord_text(e.key, e.mod) + ": " + names + "\n";
        }
        section("Mappings over blit's commands", body);
    }
    // Over Vim's own keys (with modes on): a character's command in Normal
    // mode, a Ctrl key Vim has.
    if (cfg_.modal) {
        std::string body;
        for (const Keymaps::Map& m : maps) {
            if (!m.context.empty() || m.lhs.size() != 1) continue;
            const MapKey& k = m.lhs.front();
            for (const auto& [bit, insert] : {std::pair{Keymaps::kNormal, false}, {Keymaps::kInsert, true}}) {
                if (!(m.modes & bit)) continue;
                bool vims = false;
                if (k.kind == MapKey::kChar && k.mods == MapKey::kCtrl) vims = vim_takes_ctrl(static_cast<SDL_Keycode>(k.ch), insert);
                else if (!insert && k.kind == MapKey::kChar && !k.mods && k.ch > ' ' && k.ch < 127 && !std::strchr("\\_", static_cast<char>(k.ch)))
                    vims = true;  // (in Normal mode nearly every character is one of Vim's commands)
                if (vims) body += "  " + key_notation(m.lhs) + " (" + (insert ? "Insert" : "Normal") + " mode, " + who(m.owner) + ": " + what(m) + ") over Vim's own " + key_notation(m.lhs) + "\n";
            }
        }
        section("Mappings over Vim's keys", body);
    }
    // The \ menu: the plugins' keys over blit's, and mappings that start with
    // the menu's key (the menu opens first: they never run).
    {
        const std::string body = leader().conflicts();
        section("The command menu (\\)", body);
    }
    // blit's own: two commands on one chord (one of them runs where the other is not handled).
    section("blit's commands sharing a chord", [&] {
        std::string body, all = command_clashes();
        for (size_t at = 0; at < all.size();) {
            size_t nl = all.find('\n', at);
            if (nl == std::string::npos) nl = all.size();
            body += "  " + all.substr(at, nl - at) + "\n";
            at = nl + 1;
        }
        return body;
    }());
    // The desktop's and the input method's keys over blit's (GNOME's workspaces, IBus's emoji).
    section("The desktop's keys (blit never sees these)", desktop().key_clashes());
    if (!found) out += "\nNo binding shadows another.\n";
    out += "\nTo give a command other keys, or none: blit.keys[\"Show Build\"] = \"<C-S-y>\" (or false) in init.lua.\n";
    out += "\nContexts: blit.map(mode, keys, what, { context = \"terminal\" }) maps keys only where that has the keyboard (see the manual's Keys).\n";
    return out;
}

void App::keys_conflicts() { text_tab("Key conflicts", keys_conflict_text()); }

}  // namespace blit
