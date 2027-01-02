// The boards' commands: flashing, the serial port, RTT and SWO, ESP-IDF,
// MCUboot, CAN, the PPK2, a board's cycles, clocks and pins.
// (Each area's block: appcommands.hpp, BLIT_COMMANDS.)
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "app.hpp"
#include "appcommands.hpp"
#include "builds.hpp"
#include "flash.hpp"
#include "appactions.hpp"
#include "appble.hpp"
#include "appcan.hpp"
#include "apppackets.hpp"
#include "appbustiming.hpp"
#include "appclocks.hpp"
#include "apppinouts.hpp"
#include "appdevices.hpp"
#include "appfarm.hpp"
#include "appdeviceupdate.hpp"
#include "appemb.hpp"
#include "appesp.hpp"
#include "appflash.hpp"
#include "appflashdump.hpp"
#include "appflashwear.hpp"
#include "appflashlayout.hpp"
#include "appfwimage.hpp"
#include "appfwlibs.hpp"
#include "appioc.hpp"
#include "appitrace.hpp"
#include "appirqshare.hpp"
#include "appkconfig.hpp"
#include "appkicad.hpp"
#include "appkicadprobe.hpp"
#include "appboardsim.hpp"
#include "appdevicetree.hpp"
#include "apphostlogic.hpp"
#include "appsimcompare.hpp"
#include "apphandoff.hpp"
#include "appmemmap.hpp"
#include "apppacks.hpp"
#include "apppio.hpp"
#include "appchip.hpp"
#include "appregs.hpp"
#include "apppower.hpp"
#include "appppk2.hpp"
#include "appprobe.hpp"
#include "appqemu.hpp"
#include "appheapmap.hpp"
#include "apprtos.hpp"
#include "appstreamhealth.hpp"
#include "apprtt.hpp"
#include "apposcilloscope.hpp"
#include "apprails.hpp"
#include "appscpi.hpp"
#include "appserial.hpp"
#include "appbinary.hpp"
#include "appspice.hpp"
#include "appstack.hpp"
#include "appsysview.hpp"
#include "apptrustzone.hpp"
#include "appulp.hpp"
#include "appusbdesc.hpp"
#include "appwokwi.hpp"

namespace blit {

BLIT_COMMANDS(Embedded, 2500) {
    // (Only the user's: a script running either is refused, App::hardware_arm.)
    cmds.own("Arm hardware for scripts", {}, [this] { hardware_arm(true); });
    cmds.own("Disarm hardware for scripts", {}, [this] { hardware_arm(false); });
    cmds.own("Run the SPICE netlist (ngspice)", {}, [this] { spice().run(); });
    cmds.own("Show the schematic (KiCad)", {}, [this] { kicad().show(); });
    cmds.own("Check the schematic against the CubeMX pins (KiCad)", {}, [this] { kicad().check(); });
    cmds.own("Follow the signal to the board (KiCad)", {}, [this] { kicad_probe().follow(); });
    cmds.own("Show the board (KiCad)", {}, [this] { kicad_probe().show(); });
    cmds.own("Link with KiCad", {}, [this] { kicad_probe().link(); });
    cmds.own("Show the devicetree", {}, [this] { devicetree().tree(); });
    cmds.own("Show the devicetree's pins", {}, [this] { devicetree().pins(); });
    cmds.own("Check the devicetree against the schematic (KiCad)", {}, [this] { devicetree().against_schematic(); });
    cmds.own("Make a Renode board from the devicetree", {}, [this] { board_sim().make(); });
    cmds.own("Run a board script\xE2\x80\xA6", {}, [this] { board_sim().run(); });
    cmds.own("Run the logic here, its hardware calls on the board", {}, [this] { host_logic().run(); });
    cmds.own("Replay the recorded hardware calls\xE2\x80\xA6", {}, [this] { host_logic().replay(); });
    cmds.own("Set up logic to run here, its hardware on the board\xE2\x80\xA6", {}, [this] { host_logic().set_up(); });
    cmds.own("Choose the logic that runs here\xE2\x80\xA6", {}, [this] { host_logic().choose(); });
    cmds.own("Edit the logic that runs here", {}, [this] { host_logic().edit(); });
    cmds.own("Show the hardware calls", {}, [this] { host_logic().show(); });
    cmds.own("Keep the recording of the hardware calls\xE2\x80\xA6", {}, [this] { host_logic().keep(); });
    cmds.own("Stop the logic and let go of the board", {}, [this] { host_logic().stop(); });
    cmds.own("Compare the simulator with the board", {}, [this] { sim_compare().run(false); });
    cmds.own("Compare the simulator with the board as it was", {}, [this] { sim_compare().run(true); });
    cmds.own("Show what differed between the simulator and the board", {}, [this] { sim_compare().show(); });
    cmds.own("Edit how the simulator and the board are compared", {}, [this] { sim_compare().edit(); });
    cmds.own("Find the pack for this chip\xE2\x80\xA6", {}, [this] { packs().find(); });
    cmds.own("Add a library to the project\xE2\x80\xA6", {}, [this] { fw_libs().add(); });  // (PlatformIO, Arduino, ESP-IDF, vcpkg: appfwlibs.cpp)
    // Serial monitors: a terminal tab whose program is the device on a port (appserial.cpp).
    cmds.own("Open a serial port\xE2\x80\xA6", {}, [this] { serial_mon().pick(); });
    cmds.own("Open the board's serial monitor", {}, [this] { serial_mon().board(); }).needs |= kNeedMcu | kNeedReady;
    cmds.own("Change the port's speed and framing\xE2\x80\xA6", {}, [this] { serial_mon().speed_pick(); }).needs |= kNeedSerial;
    cmds.own("Change what Return sends to the port\xE2\x80\xA6", {}, [this] { serial_mon().return_pick(); }).needs |= kNeedStream;
    cmds.own("Show or hide the serial port's times", {}, [this] { serial_mon().stamps(); }).needs |= kNeedStream;
    cmds.own("Show the serial port's bytes as hex, or as text", {}, [this] { serial_mon().hex(); }).needs |= kNeedStream;
    cmds.own("Log the serial port to a file\xE2\x80\xA6", {}, [this] { serial_mon().log_pick(); }).needs |= kNeedStream;
    cmds.own("Log the serial port's raw bytes to a file\xE2\x80\xA6", {}, [this] { serial_mon().log_pick(true); }).needs |= kNeedStream;
    cmds.own("Watch the serial port for a pattern\xE2\x80\xA6", {}, [this] { serial_mon().watch_pick(); }).needs |= kNeedStream;
    cmds.own("Stop watching the serial port for a pattern", {}, [this] { serial_mon().watch_stop(); }).needs |= kNeedStream;
    cmds.own("Stop logging the serial port", {}, [this] { serial_mon().log_stop(); }).needs |= kNeedStream;
    cmds.own("Plot the numbers in the tab's lines", {}, [this] { serial_mon().plot(); }).needs |= kNeedStream;
    cmds.own("Record the board's current with a PPK2\xE2\x80\xA6", {}, [this] { ppk2().record(); }).needs |= kNeedMcu;
    cmds.own("Stop recording the PPK2", {}, [this] { ppk2().stop(); }).needs |= kNeedMcu;
    cmds.own("Show the energy per region (the PPK2's logic inputs)", {}, [this] { ppk2().energy(); }).needs |= kNeedMcu;
    cmds.own("Save the PPK2 recording as CSV\xE2\x80\xA6", {}, [this] { ppk2().save_csv(); }).needs |= kNeedMcu;
    cmds.own("Show sleep, wakes and battery life", {}, [this] { power().show(); });
    cmds.own("Open a current recording\xE2\x80\xA6", {}, [this] { power().open(); });
    cmds.own("Edit the sleep states and the battery", {}, [this] { power().edit(); }).needs |= kNeedMcu;
    cmds.own("Show which interrupts and tasks share which globals", {}, [this] { irq_share().show(); }).needs |= kNeedMcu;
    cmds.own("Configure the project (Kconfig)", {}, [this] { kconfig().open(); }).needs |= kNeedEsp;
    cmds.own("Show the CubeMX project's pins and clocks", {}, [this] { cubemx().show(); }).needs |= kNeedStm;
    cmds.own("Show the stack depth", {}, [this] { stack_depth().show(); }).needs |= kNeedMcu;
    cmds.own("Show the RTOS's tasks and queues", {}, [this] { rtos().show(); }).needs |= kNeedMcu;
    cmds.own("Show the board's heap as a map", {}, [this] { heap_map().board(); }).needs |= kNeedMcu;
    cmds.own("Show the streams' health", {}, [this] { stream_health().show(); }).needs |= kNeedMcu;
    cmds.own("Board actions\xE2\x80\xA6", {}, [this] { board_tools().actions(); }).needs |= kNeedMcu;
    // Embedded tools (appemb.cpp).
    cmds.own("Flash the board, connecting under reset", {}, [this] { flashing().under_reset(); }).needs |= kNeedMcu | kNeedReady;
    cmds.own("Debug the board, connecting under reset", {}, [this] { flashing().debug_under_reset(); });
    cmds.own("Decode the port's frames\xE2\x80\xA6", {}, [this] { embedded().frames_pick(); }).needs |= kNeedSerial;
    cmds.own("Show the port's frames", {}, [this] { embedded().frames_show(); }).needs |= kNeedSerial;
    cmds.own("Send a macro to the port\xE2\x80\xA6", {}, [this] { embedded().macro_pick(); }).needs |= kNeedSerial;
    cmds.own("Count cycles between stops (DWT), or stop counting", {}, [this] { embedded().cycles_start(); }).needs |= kNeedMcu;
    cmds.own("Measure cycles over the selected lines (DWT)", {}, [this] { embedded().cycles_measure(0); }).needs |= kNeedMcu;
    cmds.own("Measure cycles from this line (DWT)", {}, [this] { embedded().cycles_measure(1); }).needs |= kNeedMcu;
    cmds.own("Measure cycles to this line (DWT)", {}, [this] { embedded().cycles_measure(2); }).needs |= kNeedMcu;
    cmds.own("Check the DMA buffers, caches and MPU (STM32H7)", {}, [this] { embedded().dma_check(); }).needs |= kNeedStm;
    cmds.own("Show the clock tree", {}, [this] { embedded().clock_tree_show(); }).needs |= kNeedMcu;
    cmds.own("Show the GPIO pins", {}, [this] { embedded().gpio_show(); }).needs |= kNeedMcu;
    cmds.own("Show the PIO state machines", {}, [this] { pio().show(); }).needs |= kNeedMcu;
    cmds.own("Show registers in the source (or hide them)", {}, [this] { regs().source_toggle(); }).needs |= kNeedMcu;
    cmds.own("Show why the chip last reset", {}, [this] { regs().reset_show(); }).needs |= kNeedMcu;
    cmds.own("Show the interrupt priorities", {}, [this] { chip().interrupts_show(); }).needs |= kNeedMcu;
    cmds.own("Show the memory protection map", {}, [this] { chip().protection_show(); }).needs |= kNeedMcu;
    cmds.own("Show the DMA rings", {}, [this] { chip().rings_show(); }).needs |= kNeedMcu;
    cmds.own("Take a memory snapshot\xE2\x80\xA6", {}, [this] { regs().snapshot_take(); }).needs |= kNeedMcu;
    cmds.own("Compare two memory snapshots\xE2\x80\xA6", {}, [this] { regs().snapshot_compare(); }).needs |= kNeedMcu;
    cmds.own("Check the probe and serial port permissions", {}, [this] { embedded().perms_check(); }).needs |= kNeedMcu;
    cmds.own("Preview CubeMX's generation", {}, [this] { embedded().cubemx_preview(); }).needs |= kNeedStm;
    cmds.own("Stop plotting the tab's numbers", {}, [this] { serial_mon().plot_stop(); }).needs |= kNeedStream;
    cmds.own("Save the plot's numbers as CSV\xE2\x80\xA6", {}, [this] { serial_mon().plot_save(); }).needs |= kNeedStream;
    cmds.own("Send a file to the serial port\xE2\x80\xA6", {}, [this] { serial_mon().send_pick(); }).needs |= kNeedSerial;
    cmds.own("Send a file to the serial port a line at a time\xE2\x80\xA6", {}, [this] { serial_mon().send_paced_pick(); }).needs |= kNeedSerial;
    cmds.own("Stop sending the file to the serial port", {}, [this] { serial_mon().send_stop(); }).needs |= kNeedSerial;
    cmds.own("Turn the port's DTR on or off", {}, [this] { serial_mon().line(true); }).needs |= kNeedSerial;
    cmds.own("Turn the port's RTS on or off", {}, [this] { serial_mon().line(false); }).needs |= kNeedSerial;
    cmds.own("Reset the board through DTR/RTS (ESP32)", {}, [this] { serial_mon().reset(true); }).needs |= kNeedSerial;
    cmds.own("Reset the board through DTR (Arduino)", {}, [this] { serial_mon().reset(false); }).needs |= kNeedSerial;
    cmds.own("Send a break to the serial port", {}, [this] { serial_mon().send_break(); }).needs |= kNeedSerial;
    cmds.own("Show the serial port as a sequence diagram", {}, [this] { serial_mon().sequence(); }).needs |= kNeedSerial;
    // A board's RTT channels and semihosting output, as tabs of the same kind (apprtt.cpp).
    cmds.own("Open the board's RTT", {}, [this] { rtt().open(); }).needs |= kNeedMcu | kNeedReady;
    cmds.own("Show the RTOS timeline (SystemView)", {}, [this] { sysview_rec().show(); }).needs |= kNeedMcu;
    cmds.own("Record an instruction trace (or end it)", {}, [this] { itrace().record(); }).needs |= kNeedMcu;
    cmds.own("Show the instruction trace", {}, [this] { itrace().show(); }).needs |= kNeedMcu;
    cmds.own("Show the instruction trace's timeline", {}, [this] { itrace().timeline(); }).needs |= kNeedMcu;
    cmds.own("Show the instruction trace's coverage", {}, [this] { itrace().coverage(); }).needs |= kNeedMcu;
    cmds.own("Restart the SystemView recording", {}, [this] { sysview_rec().restart(); });
    cmds.own("Show the SWO trace's exceptions and PC samples", {}, [this] { rtt().swo_show(); }).needs |= kNeedStm;
    cmds.own("Stop the board's RTT server", {}, [this] { rtt().stop(); }).needs |= kNeedMcu;
    cmds.own("Show the devices", {}, [this] { device_list().open(); });
    cmds.own("Show the board farm", {}, [this] { farm().open(); });
    cmds.own("Switch my farm board's power off and on", {}, [this] { farm().act_on_mine(false); });
    cmds.own("Open my farm board's console", {}, [this] { farm().act_on_mine(true); });
    cmds.own("Choose the probe\xE2\x80\xA6", {}, [this] { probe_picker().choose(); }).needs |= kNeedMcu | kNeedReady;
    // (Flashing: the plain key is Cmd+Ctrl+B where Ctrl is free, else Alt+Shift+B, as the split's wider key is; gB in Normal mode, kVimCommands.)
    cmds.own_main("Flash the board", {key(SDLK_B, mac_keys() ? kP | kC : kA | kS)}, [this] { flashing().board(FlashMode::kFlash, false); }, kNeedMcu | kNeedReady);
    cmds.own("Flash anyway", {}, [this] { flashing().board(FlashMode::kFlash, true); }).needs |= kNeedMcu | kNeedReady;
    cmds.own("Debug the firmware under QEMU\xE2\x80\xA6", {}, [this] { qemu().debug_pick(); });
    cmds.own("Record the firmware under QEMU", {}, [this] { qemu().record(); });
    cmds.own("Replay a QEMU recording\xE2\x80\xA6", {}, [this] { qemu().replay_pick(); });
    cmds.own("Show the partition table (ESP-IDF)", {}, [this] { esp().parts_show(); }).needs |= kNeedEsp;
    cmds.own("Read the NVS from the board (ESP-IDF)", {}, [this] { esp().nvs_read_board(); }).needs |= kNeedEsp;
    cmds.own("Show an NVS image\xE2\x80\xA6", {}, [this] { esp().nvs_pick(); }).needs |= kNeedEsp;
    cmds.own("Show the heap trace (ESP-IDF)", {}, [this] { fwimage().heap_trace_show(); }).needs |= kNeedEsp;
    cmds.own("Show the ULP programs (ESP-IDF)", {}, [this] { ulp().show(); }).needs |= kNeedEsp;
    cmds.own("Simulate the board in Wokwi", {}, [this] { wokwi().run(); }).needs |= kNeedMcu;
    cmds.own("Run a Wokwi scenario\xE2\x80\xA6", {}, [this] { wokwi().scenario(); }).needs |= kNeedMcu;
    cmds.own("Watch the ULP's variables live (ESP-IDF)", {}, [this] { ulp().watch(); }).needs |= kNeedEsp;
    cmds.own("Check secure boot and flash encryption (ESP-IDF)", {}, [this] { esp().secboot_show(); }).needs |= kNeedEsp;
    cmds.own("Make a secure boot signing key (espsecure)", {}, [this] { esp().secboot_make_key(); }).needs |= kNeedEsp;
    cmds.own("Connect to an instrument (SCPI)\xE2\x80\xA6", {}, [this] { scpi().connect(); });
    cmds.own("Send the lines to the serial port", {}, [this] { serial_mon().send_lines(); }).needs |= kNeedStream;
    cmds.own("Send the lines to the instrument", {}, [this] { scpi().send_lines(); });
    cmds.own("Capture an oscilloscope's traces\xE2\x80\xA6", {}, [this] { oscilloscope().capture(); });
    cmds.own("Stop the oscilloscope's capture", {}, [this] { oscilloscope().stop(); });
    cmds.own("Show the supply rails", {}, [this] { rails().show(); });
    cmds.own("Turn every supply rail off", {}, [this] { rails().all_off(); });
    cmds.own("Build the filesystem image\xE2\x80\xA6", {}, [this] { esp().fs_build(); }).needs |= kNeedMcu;
    cmds.own("Flash the filesystem image", {}, [this] { esp().fs_flash(); }).needs |= kNeedMcu | kNeedReady;
    cmds.own("Show a filesystem image\xE2\x80\xA6", {}, [this] { esp().fs_pick(); }).needs |= kNeedMcu;
    cmds.own("Read the filesystem from the board (ESP-IDF)", {}, [this] { esp().fs_read_board(); }).needs |= kNeedEsp;
    cmds.own("Read the crash dump from the board", {}, [this] { flash_dump().read_board(); }).needs |= kNeedMcu;
    cmds.own("Show the flash wear from the board", {}, [this] { flash_wear().from_board(); }).needs |= kNeedMcu;
    cmds.own("Show the flash wear of an image\xE2\x80\xA6", {}, [this] { flash_wear().pick(); }).needs |= kNeedMcu;
    cmds.own("Scan for BLE devices\xE2\x80\xA6", {}, [this] { ble().scan(); });
    cmds.own("Show the BLE exchange as a sequence diagram", {}, [this] { ble().sequence(); });
    cmds.own("Show a USB device's descriptors\xE2\x80\xA6", {}, [this] { usb_desc().pick(); });
    cmds.own("Sign the image (MCUboot)\xE2\x80\xA6", {}, [this] { fwimage().mcuboot_sign(); }).needs |= kNeedMcu;
    cmds.own("Show an MCUboot image\xE2\x80\xA6", {}, [this] { fwimage().mcuboot_pick(); }).needs |= kNeedMcu;
    cmds.own("Read the MCUboot slots from the board\xE2\x80\xA6", {}, [this] { fwimage().mcuboot_slots(); }).needs |= kNeedMcu;
    cmds.own("Device images and updates\xE2\x80\xA6", {}, [this] { device_updates().open(); });
    cmds.own("Update the device\xE2\x80\xA6", {}, [this] { device_updates().update(); });
    cmds.own("Confirm the device's running image", {}, [this] { device_updates().confirm(); });
    cmds.own("Roll the device back to its other image", {}, [this] { device_updates().roll_back(); });
    cmds.own("Check the TrustZone images (secure and non-secure)\xE2\x80\xA6", {}, [this] { trustzone().check_show(); }).needs |= kNeedMcu;
    cmds.own("Watch the CAN bus\xE2\x80\xA6", {}, [this] { can_bus().watch(); });
    cmds.own("Open a CAN log\xE2\x80\xA6", {}, [this] { can_bus().open_log(); });
    cmds.own("Send a CAN frame\xE2\x80\xA6", {}, [this] { can_bus().send(); });
    cmds.own("Stop watching the CAN bus", {}, [this] { can_bus().stop(); });
    cmds.own("Show the CAN bus as a sequence diagram", {}, [this] { can_bus().sequence(); });
    cmds.own("Show the bits of the CAN messages (on or off)", {}, [this] { can_bus().bits(); });
    cmds.own("Forget which CAN bits have changed", {}, [this] { can_bus().forget(); });
    cmds.own("Read the CAN bus as J1939 (on or off)", {}, [this] { can_bus().j1939(); });
    cmds.own("Replay a CAN log\xE2\x80\xA6", {}, [this] { can_bus().replay(); });
    cmds.own("Pause the CAN replay, or go on", {}, [this] { can_bus().replay_pause(); });
    cmds.own("Send the CAN replay's next frame", {}, [this] { can_bus().replay_step(); });
    cmds.own("Stop the CAN replay", {}, [this] { can_bus().replay_stop(); });
    cmds.own("Build and send packets", {}, [this] { packets().show(); });
    cmds.own("Send a packet\xE2\x80\xA6", {}, [this] { packets().send_pick(); });
    cmds.own("Run a packet sequence\xE2\x80\xA6", {}, [this] { packets().sequence_pick(); });
    cmds.own("Stop the packet sequence", {}, [this] { packets().stop(); });
    cmds.own("Work out a bus's timing\xE2\x80\xA6", {}, [this] { bus_timing().pick(); });
    cmds.own("Work out a clock\xE2\x80\xA6", {}, [this] { clocks().pick(false); });
    cmds.own("Look up a pinout\xE2\x80\xA6", {}, [this] { pinouts().pick(); });
    cmds.own("Show the flash layout", {}, [this] { flash_layout().show(); });
    // The memory-map designer (appmemmap.cpp).
    cmds.own("New memory map\xE2\x80\xA6", {}, [this] { memory_maps().make(); });
    cmds.own("Draw the memory map", {}, [this] { memory_maps().draw(); });
    cmds.own("Read a linker script into a memory map\xE2\x80\xA6", {}, [this] { memory_maps().read_script(); });
    cmds.own("Write the memory map's linker script and C header", {}, [this] { memory_maps().write(); });
    cmds.own("Add a region to the memory map\xE2\x80\xA6", {}, [this] { memory_maps().add(true); });
    cmds.own("Add a section to the memory map\xE2\x80\xA6", {}, [this] { memory_maps().add(false); });
    cmds.own("Change the memory map's line\xE2\x80\xA6", {}, [this] { memory_maps().change(); });
    // Software for the processor in an FPGA design (apphandoff.cpp).
    cmds.own("Make software for a hardware handoff\xE2\x80\xA6", {}, [this] { handoffs().make(); });
    cmds.own("Update the software from its hardware handoff", {}, [this] { handoffs().update(); });
    cmds.own("Show the hardware handoff", {}, [this] { handoffs().show(); });
    cmds.own("Program the FPGA, load the program and debug it", {}, [this] { handoffs().debug(); });
    cmds.own("Show where the bytes are", {}, [this] { builds().build_when_ready([this] { binary().sizes(); }); });  // (the folder's tasks read first: its board's ELF)
    cmds.own("Compare the firmware image with another build\xE2\x80\xA6", {}, [this] { builds().build_when_ready([this] { binary().compare_ask(); }); });
    cmds.renamed("Compare with another image\xE2\x80\xA6", "Compare the firmware image with another build\xE2\x80\xA6");
    cmds.own("Read the flash back and compare", {}, [this] { fwimage().readback(); }).needs |= kNeedMcu | kNeedReady;
    cmds.own("Compare the sizes with an earlier build\xE2\x80\xA6", {}, [this] { builds().build_when_ready([this] { binary().sizes_pick(); }); });
}

}  // namespace blit
