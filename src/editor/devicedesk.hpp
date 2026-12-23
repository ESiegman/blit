#pragma once
// The desk: who is using each piece of hardware, one owner at a time. What
// uses a device (a debug session, a serial monitor, an RTT server, Vivado's
// hardware session, a meter's recording) is a DeviceHolder: it says what it
// holds now, lets go of it when asked, and takes it back. What needs a
// device for a while (a flash, an erase, a read-back) borrows it: every
// holder in the way is asked to let go, the work begins once the last one
// has, and giving the loan back hands the device to them again. What takes a
// device for good (a debug session starting) has it the same way, those in
// the way getting it back once it is free. No feature stops another by name.
//
// A device is matched by what each side knows of it (its machine, its serial
// number, its ports, its ids or its probe's kind): never by a vendor or an
// architecture. Main thread only; nothing here blocks or draws.
//
// To use a device from a new feature: DeviceAccess (src/app/deviceaccess.hpp),
// device_holder() in its constructor if it keeps hold of one, device_run()
// for a command in a terminal tab, device_borrow() for the rest.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Board;

// What is known of a device, each "" (or none) when it is not.
struct DeviceId {
    std::string host;                // the machine it is on ("" this one)
    std::string usb;                 // "0483:374e"
    std::string serial;              // its serial number, as the probe picker writes it
    std::string kind;                // the table's kind (probes.cpp): "stlink", "ftdi", "ppk2"...
    std::vector<std::string> ports;  // its serial ports' paths
    std::string address;             // one on no USB list: "192.168.1.50", "can0"
    bool nothing() const { return usb.empty() && serial.empty() && kind.empty() && ports.empty() && address.empty(); }
};
// Whether the two can only be, or may well be, one device: the same serial
// number, port or address; else, where one of them has no serial number to
// tell by, the same ids or kind (the only ST-LINK there, as far as either
// says). Two that say different serial numbers and share no port are two.
bool same_device(const DeviceId& a, const DeviceId& b);
// The device a run configuration's board is reached through, on the machine
// `host`: its probe, its port, and the kind its flash tool says where it
// names no probe, nor what kind it is (an FPGA's programmer: "ftdi").
DeviceId board_device(const Board& b, const std::string& host);
std::string device_host(const std::string& root);  // a folder's machine ("ssh://box/..." box, "" this one)

// Which side of a device is used: its debug or JTAG interface, one of its
// serial ports, or all of it (a flash: its tool may take either, and resets
// what is on both).
enum class DevicePart : u8 { kDebug, kPort, kWhole };

struct DeviceClaim {
    DeviceId device;
    DevicePart part = DevicePart::kWhole;
    std::string what;     // said to the user: "debugging fw", "the serial monitor ttyACM0"
    u64 key = 0;          // its holder's own (which of its tabs or sessions)
    bool waiting = false; // not held yet, but next: nobody is given it back meanwhile, and nobody is asked for it
    std::string busy;     // why it cannot be asked to let go ("" it can): a recording that would be cut short
    std::string holder;   // (the desk's: the DeviceHolder's name, or the loan's)
};
// All of a project's board, for a while: `what` is said of it ("flashing fw").
DeviceClaim board_claim(const Board& b, const std::string& root, std::string what);
// Whether the two cannot be used at once: the same device, and not its two
// sides (a debugger and a serial monitor share a probe), nor two of its
// ports. Boards that say nothing of their probe are taken to share one.
bool device_clash(const DeviceClaim& a, const DeviceClaim& b);

// How the device was left, for those given it back.
enum class DeviceAfter : u8 {
    kAsWas,       // the program on it is the one that was there
    kNewProgram,  // flashed: a new program, started from its reset
    kUnknown,     // erased, or a flash that failed: nothing there to go on with
};
struct DeviceLeft {
    DeviceAfter how = DeviceAfter::kAsWas;
    std::string program;  // the ELF of what runs there now, where it is known (kNewProgram)
    DeviceLeft(DeviceAfter h = DeviceAfter::kAsWas, std::string p = {}) : how(h), program(std::move(p)) {}
};

struct DeviceHolder {
    std::string name;  // one a feature: "debugger", "serial"
    std::function<std::vector<DeviceClaim>()> claims;
    // Asked to let go of a claim of its own; `gone` called once it has (at
    // once, or later on the main thread), with why when it could not.
    std::function<void(const DeviceClaim& c, std::function<void(std::string why)> gone)> let_go;
    // Given it back (once nothing of another holder's is in the way: what of
    // its own is, it knows).
    std::function<void(const DeviceClaim& c, const DeviceLeft& left)> take_back;
};

class DeviceDesk {
public:
    void holder(DeviceHolder h);

    // Everything held now, by the holders and the loans.
    std::vector<DeviceClaim> claims() const;
    // Who is in the way of a claim ("" free): "debugging fw and the serial monitor ttyACM0".
    // (but: a holder not counted, the one that asks.)
    std::string in_the_way(const DeviceClaim& want, std::string_view but = {}) const;

    // The device borrowed: `go` called once everyone in the way has let go,
    // with the loan's number, or with 0 and why it cannot be had (another
    // loan has it, or a holder would not let go: those that had are given
    // it back). It may be called before this returns.
    void borrow(const DeviceClaim& want, std::function<void(u64 loan, std::string why)> go);
    void give_back(u64 loan, const DeviceLeft& left);
    // The device taken for good by a holder (its name in want.holder), which
    // claims it itself from then on: `why` "" when it can.
    void take(const DeviceClaim& want, std::function<void(std::string why)> go);
    // A device a holder is to have once nobody else does (its take_back: at
    // once, if it is free): a serial monitor opened during a flash.
    void wait(DeviceClaim claim);
    // A holder's claims asked to let go for good (the Devices tab's x).
    void end(const DeviceClaim& c, std::function<void(std::string why)> gone);
    // What a holder was to be given back forgotten: the user has stopped it meanwhile.
    void forget(std::string_view holder, u64 key = 0);

    // Those waiting for a device given it, where it is free now. (Each time
    // round the main loop: nothing to do costs nothing.)
    void look();
    bool waiting() const { return !parked_.empty(); }
    bool lending() const { return !loans_.empty(); }  // a loan out, or on its way

    std::string dump() const;  // (the tests)

private:
    struct Loan {
        u64 id = 0;
        DeviceClaim want;
        std::vector<DeviceClaim> from;  // who let go for it
        std::function<void(u64, std::string)> go;
        size_t asked = 0;  // (not answered yet)
        std::string why;
        bool started = false, taken = false;  // (taken: for good)
    };
    struct Parked {
        DeviceClaim claim;
        DeviceLeft left;
    };
    void lend(const DeviceClaim& want, std::function<void(u64, std::string)> go, bool taken);
    void answered(u64 id, const DeviceClaim& c, const std::string& why);
    void begin(u64 id);
    void back(std::vector<DeviceClaim> from, const DeviceLeft& left);
    const DeviceHolder* named(std::string_view name) const;
    std::vector<DeviceClaim> held(bool waiting_too) const;
    std::vector<DeviceHolder> holders_;
    std::vector<Loan> loans_;
    std::vector<Parked> parked_;
    u64 next_ = 1;
    bool looking_ = false;
};

}  // namespace blit
