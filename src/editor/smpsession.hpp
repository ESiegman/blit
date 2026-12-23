#pragma once
// A device updated over SMP (smp.hpp), one step after another: its images
// listed, one sent, tried at the next reset, kept or rolled back, a slot
// erased, the device reset and what runs then read again. It is given the
// link's bytes and the time, and says what to write: it opens nothing and
// waits for nothing, so that a test runs it against a device of its own.
//
// A request is made again when no answer comes, and an upload goes on from
// where the device says it is. After a reset the device is asked until it
// answers, and what it then says it runs is what the user is told: a device
// that did not take an image is found out here.
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "smp.hpp"

namespace blit {

// A file to send, checked first: a whole, signed MCUboot image.
struct SmpFile {
    std::string name, bytes;
    std::string version, hash;  // (hash: the one the device will know it by)
};
// "" and *out, or why it is not one to send.
std::string smp_file(const std::string& name, std::string bytes, SmpFile* out);

class SmpSession {
public:
    explicit SmpSession(std::string carrier) : carrier_name_(std::move(carrier)) {}

    // The link: open (`write`: the most bytes it takes at once, 0 any), gone,
    // and what came from it.
    void up(size_t write, u64 now);
    void down(u64 now);
    void take(std::string_view bytes, u64 now);
    // What is to be written now, in order. To be called after each of the
    // others, and every few tens of milliseconds while busy().
    std::vector<std::string> due(u64 now);

    // What the user asks for: "" when it is begun, else why it is not.
    // (image: an image number, for a device with more than one.)
    std::string list();
    std::string upload(SmpFile f, u32 image);        // sent, no more
    std::string update(SmpFile f, u32 image);        // sent, tried at a reset, and what runs then said
    std::string test(const SmpImage& i);
    std::string confirm(u32 image);                  // the one that runs is kept
    std::string roll_back(u32 image);                // back to the other one, with a reset
    std::string erase(const SmpImage& i);
    std::string reset();
    void stop(const std::string& why);  // what is under way given up

    bool busy() const { return !steps_.empty(); }
    bool is_up() const { return up_; }
    bool known() const { return known_; }  // the images have been read
    const std::vector<SmpImage>& images() const { return images_; }
    std::string doing() const;             // "Sending app.bin" ("" nothing)
    double progress() const;               // of what is being sent (-1: nothing is)
    std::string sent_text(u64 now) const;  // "118 of 190 KB, 11 KB/s"

    struct Said {
        std::string text;
        int level = 0;  // Status::notify's
    };
    std::vector<Said> said();  // since the last call

private:
    enum class Step : u8 { kState, kParams, kUpload, kMark, kErase, kReset, kBack };
    struct Goal {  // what is to be running once the device is back
        enum Kind : u8 { kNone, kReset, kUpdate, kRollBack } kind = kNone;
        std::string hash, version, was;
        u32 image = 0;
    };
    std::string begin(std::vector<Step> steps);
    void ask(SmpPacket p, u32 timeout_ms, int tries);
    void next();
    void send_step(u64 now);
    void answered(const Cbor& body, u64 now);
    void silent(u64 now);
    void fail(const std::string& why);
    void say(std::string text, int level = 0) { said_.push_back({std::move(text), level}); }
    void verdict();
    std::string ready() const;

    std::string carrier_name_;
    std::unique_ptr<SmpCarrier> carrier_;
    bool up_ = false, known_ = false, spoke_ = false;  // (spoke: it has answered in this version)
    u8 version_ = 1, seq_ = 0;
    size_t buffer_ = 0;  // the device's, once it has said
    bool asked_params_ = false;
    std::vector<SmpImage> images_, before_;  // (before: as they were at the reset)
    std::deque<Step> steps_;
    Goal goal_;

    // The request out.
    bool waiting_ = false;
    SmpPacket out_;
    u64 sent_at_ = 0, not_before_ = 0, down_at_ = 0, back_at_ = 0;
    u32 timeout_ms_ = 0;
    int tries_ = 0;

    SmpPacket mark_, erase_;
    bool marked_ = false;  // (marked by a device that did not say what came of it: its images are read, then told)
    SmpFile file_;
    std::string sha_;
    u32 file_image_ = 0;
    size_t off_ = 0, from_ = 0;
    u64 began_ = 0;
    int restarts_ = 0;
    std::vector<Said> said_;
};

}  // namespace blit
