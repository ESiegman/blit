#pragma once
// BoardAccess: the board as the embedded tools see it: its probe chosen,
// flashing it, its serial ports (their tabs, monitors and decoders), its
// RTT, its firmware, the CMSIS packs, PlatformIO's and the pins' tools, the
// linker script's names.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct BuildTask;
struct Board;  // (build.hpp)
struct Doc;
struct BoardStreams;  // (rtt.hpp)
struct BoardDebug;    // (boarddebug.hpp)
struct CompletionItem;  // (lsp.hpp)
struct SerialPortId;  // (serial.hpp)
struct ProbeRow;      // (probes.hpp)
struct UsbDevice;     // (usb.hpp)
struct SerialConfig;
class SerialTab;  // (serialtab.hpp)
enum class SerialReturn : u8;
struct CrashOptions;  // (crashscan.hpp)
struct HwTestRun;  // (hwtests.hpp)
struct HwTestNews;
struct FrameRow;  // (embcheck.hpp)

class BoardAccess {
public:
    virtual ~BoardAccess() = default;

    // The document library's folders as the settings have them now (again:
    // looked through again).
    virtual void library_sync(bool again = false) = 0;

    // What blit flashed last forgotten (something else wrote the chip).
    virtual void flash_forget() = 0;

    // A PIO program's (.pio) check by pioasm; a constraint file's (.xdc, .sdc,
    // .pcf) the pins' checks (opened or saved).
    virtual void pio_check(const std::string& path) = 0;
    virtual void pins_saved(const std::string& path) = 0;

    // The machines the serial tabs' ports are on ("": this one).
    virtual std::vector<std::string> serial_hosts() = 0;

    // The serial monitors' tabs (serialtab.hpp), hidden ones too, each with
    // its document; one opened in the terminals' split with the keyboard on
    // it (the device on the port, at that speed and framing, Return sending
    // `ret`, its crash dumps decoded as `crash` says; lent: its port in use,
    // SerialTab::reclaim opens it): its tab's number; what
    // a run configuration's crash dumps are decoded with (null: the newest
    // ELF the build made, and no patterns); the run configuration whose
    // board is on a port (null: none).
    virtual std::vector<std::pair<Doc*, std::shared_ptr<SerialTab>>> serial_tabs() = 0;
    virtual u64 serial_tab_open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const CrashOptions& crash, bool lent = false) = 0;
    virtual CrashOptions crash_options(const BuildTask* config) = 0;
    virtual std::function<std::vector<std::string>()> crash_elfs() = 0;  // (CrashFeature::elfs)
    virtual const BuildTask* board_config_on(const SerialPortId& id) = 0;

    // An ESP-IDF or PlatformIO project's Monitor run (appfirmware.cpp): its
    // board's port in a serial tab.
    virtual void firmware_monitor(const BuildTask& task) = 0;

    // A serial monitor opened on a port (appserial.cpp), its crash dumps
    // decoded with the ELF and patterns of `board` (a run configuration's;
    // null: the one whose port it is, else the newest ELF).
    virtual void serial_open(const SerialPortId& id, const SerialConfig& cfg, SerialReturn ret, const BuildTask* board) = 0;

    // For flashing the board (appflash.cpp): the probe chosen for it ("Choose
    // the probe"; `after`: once the run configurations have it); a finder's
    // Flash task's firmware on the run configuration's board
    // (appfirmware.cpp).
    virtual void probe_choose(std::function<void()> after) = 0;
    // The probe plugged in that goes with a board that names none
    // (ProbesFeature::match; null: none was chosen, or there is none).
    virtual void probe_match(const Board& board, std::function<void(const Board*)> go) = 0;
    virtual bool probe_busy() = 0;  // the probes being listed, for it or for the picker

    // For the Devices tab (appdevices.cpp): a port's serial monitor, opened at
    // the settings' speed (or its tab shown); a probe written into the run
    // configuration's board; a USB device's descriptors; an instrument
    // connected to at an address, its traces captured, or the supply rails
    // on it; the images on the device at a serial port of this machine.
    virtual void serial_monitor(const SerialPortId& id) = 0;
    virtual void probe_use(const ProbeRow& row) = 0;
    virtual void usb_descriptors_show(const UsbDevice& d) = 0;
    virtual void instrument_connect(const std::string& address) = 0;
    virtual void scope_capture(const std::string& address) = 0;
    virtual void rails_show(const std::string& address) = 0;
    virtual void device_images(const SerialPortId& id) = 0;
    virtual BuildTask firmware_board(const BuildTask& task) = 0;

    // For the embedded tools (appemb.cpp): the serial tab in front, else the
    // one on show, else the only one open (doc: its document; say: none is
    // said); init.lua's serial decoders (blit.serial.decoder), by name, and
    // bytes given to one, the frames it made of them and the bytes it used (1;
    // 0: it failed, which is said; -1: there is none of that name).
    virtual std::shared_ptr<SerialTab> serial_here(Doc** doc, bool say) = 0;
    virtual std::vector<std::string> serial_decoders() = 0;
    virtual int serial_decode(const std::string& name, const std::string& bytes, std::vector<FrameRow>* rows, i64* used) = 0;

    // The serial ports' picker in the bottom panel.
    virtual bool serial_dock_on() = 0;
    virtual void serial_dock_show(bool on) = 0;
    virtual bool serial_dock_hover(int px, int py) = 0;
    virtual bool serial_dock_mouse_down(int px, int py, int clicks) = 0;

    // The linker script's names; a library added to the firmware, the
    // firmware's system task.
    virtual void ldscript_completions(std::vector<CompletionItem>* out) = 0;
    virtual std::vector<std::string> ldscript_hover(u64 off) = 0;
    virtual bool ldscript_definition() = 0;
    virtual bool ldscript_outline() = 0;
    // "Add a library to the project…" for a header not found; whether the project's system has libraries to add.
    virtual void lib_add(const std::string& header) = 0;
    virtual bool lib_add_here() = 0;

    // The board flashed, a flash under way; RTT's streams and session; the
    // CMSIS packs looked for.
    virtual void flash_board(std::function<void(bool)> then, bool under_reset = false) = 0;
    virtual bool flash_busy() = 0;
    // The bitstream a run configuration's board names, made already, loaded
    // into its FPGA (into_flash: written into its flash, asked first).
    virtual void fpga_load(const BuildTask& c, bool into_flash) = 0;
    // Hardware tests run (apphwscripts.hpp), `heard` told each thing they
    // say, on the main thread, the last that they are over; and stopped.
    virtual void hw_tests_run(std::vector<HwTestRun> runs, std::function<void(const HwTestNews&)> heard) = 0;
    virtual void hw_tests_stop() = 0;
    virtual BoardStreams rtt_streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool read_now) = 0;  // (read_now: its ELF read if it was not yet: the tests')
    virtual void rtt_session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan) = 0;
    virtual bool rtt_session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, u64 ask, std::function<void()> go) = 0;
    virtual void packs_find() = 0;
};

}  // namespace blit
