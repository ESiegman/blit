#pragma once
// A sequence of packets run (packet.hpp): each step's packet sent, the reply
// it is to bring waited for among all that comes, checked field by field,
// parts of it kept for the steps after, and the step done again where it may
// be. Opens nothing and knows no clock of its own: whoever runs it gives it
// the time, does the sends it asks for, and tells it what came, so a test
// gives it a device that is a few lines of code (tests/packet_test.cpp).
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "packet.hpp"

namespace blit {

class PacketRun {
public:
    PacketRun(const PacketBook& book, PacketSequence sequence);

    // The links its steps use, each of which has to be open before start().
    std::vector<std::string> links() const;
    void start(u64 now);

    // What to send now (once each): then sent() says how that went. On SPI
    // the bytes are all that is clocked out, a reply's room in them, and
    // what was clocked in meanwhile is what came().
    struct Send {
        std::string link, packet, bytes;
        u32 id = 0;
        bool extended = false;
        u32 number = 0;  // (to say which one sent() is of: the news of one may come after its reply)
    };
    bool next(u64 now, Send* out);
    void sent(u32 number, const std::string& why, u64 now);  // ("" it went out)
    // What a link brought: bytes as they came on a serial port, one frame's
    // on CAN, all a transfer read on SPI.
    void came(std::string_view link, std::string_view bytes, u32 id, bool extended, u64 now);
    void look(u64 now);  // (time has passed)
    void stop(const std::string& why, u64 now);

    bool over() const { return state_ == kOver; }
    bool passed() const { return over() && failure_.empty(); }
    const std::string& failure() const { return failure_; }  // "step 2: no pong within 500 ms"
    size_t step() const { return step_; }
    int round() const { return round_; }  // (from 1, of the sequence's times)
    const PacketSequence& sequence() const { return seq_; }
    const PacketValues& kept() const { return kept_; }
    u64 took() const { return ended_ - began_; }

    struct Said {
        int level = 0;  // 0 all right, 1 not
        std::string text;
    };
    std::vector<Said> said();  // (since the last)

private:
    enum State : u8 { kNew, kSend, kSending, kWaiting, kPause, kOver };
    const PacketStep& now_step() const { return seq_.steps[step_]; }
    void begin_step(u64 now);
    void step_done(u64 now);
    void again(const std::string& why, u64 now);  // done again where it may be, else that is the end
    void finish(const std::string& failure, u64 now);
    void scan(u64 now);
    bool take(std::string_view bytes, u64 now);  // a reply, perhaps: true where it was the one waited for
    std::string where() const;

    PacketBook book_;
    PacketSequence seq_;
    State state_ = kNew;
    size_t step_ = 0;
    int round_ = 1, tries_ = 0;
    u64 began_ = 0, ended_ = 0, until_ = 0, sent_at_ = 0;
    std::map<std::string, std::string, std::less<>> came_;  // a serial link's bytes not looked at yet
    std::unique_ptr<FrameDecoder> decoder_;
    std::string near_;  // what came that was nearly it
    u32 number_ = 0;
    size_t skip_ = 0;   // (SPI: the bytes before the reply)
    PacketValues kept_;
    std::string failure_;
    std::vector<Said> said_;
};

}  // namespace blit
