// A sequence of packets, step by step (packetrun.hpp).
#include "packetrun.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace blit {

namespace {

constexpr u64 kMs = 1'000'000;
constexpr u64 kSendMost = 10'000 * kMs;  // a send that takes longer has failed
constexpr size_t kUnread = 1u << 20;

std::string ms_text(u64 ns) {
    char b[32];
    std::snprintf(b, sizeof b, ns < 10 * kMs ? "%.1f ms" : "%.0f ms", static_cast<double>(ns) / 1e6);
    return b;
}

}  // namespace

PacketRun::PacketRun(const PacketBook& book, PacketSequence sequence) : book_(book), seq_(std::move(sequence)) {}

std::vector<std::string> PacketRun::links() const {
    std::vector<std::string> out;
    for (const PacketStep& s : seq_.steps)
        for (const std::string& n : {s.send, s.expect})
            if (const PacketSpec* const p = book_.packet(n); p && std::ranges::find(out, p->link) == out.end()) out.push_back(p->link);
    return out;
}

std::string PacketRun::where() const {
    return "step " + std::to_string(step_ + 1) + (seq_.times > 1 ? " of round " + std::to_string(round_) : "");
}

void PacketRun::start(u64 now) {
    if (state_ != kNew) return;
    began_ = now;
    if (seq_.steps.empty()) return finish({}, now);
    begin_step(now);
}

void PacketRun::begin_step(u64 now) {
    const PacketStep& s = now_step();
    near_.clear(), skip_ = 0;
    decoder_.reset();
    const PacketSpec* const want = book_.packet(s.expect);
    if (want && book_.link(want->link)->kind == PacketLink::kSerial) decoder_ = std::make_unique<FrameDecoder>(want->frame);
    const bool spi_read = want && book_.link(want->link)->kind == PacketLink::kSpi;
    if (!s.send.empty() || spi_read) {
        state_ = kSend;
    } else if (want) {
        state_ = kWaiting, sent_at_ = now, until_ = now + static_cast<u64>(s.timeout_ms) * kMs;
        scan(now);
    } else {
        state_ = kPause, until_ = now + static_cast<u64>(s.wait_ms) * kMs;
    }
}

bool PacketRun::next(u64 now, Send* out) {
    if (state_ != kSend) return false;
    const PacketStep& s = now_step();
    const PacketSpec* const p = book_.packet(s.send);
    const PacketSpec* const want = book_.packet(s.expect);
    *out = {};
    if (p) {
        std::string why;
        if (!packet_build(*p, s.with, kept_, &out->bytes, &why)) return finish(where() + ": " + s.send + ": " + why, now), false;
        out->packet = p->name, out->id = p->id, out->extended = p->extended;
    } else {
        out->packet = "read";
    }
    out->link = p ? p->link : want->link;
    if (const PacketLink* const l = book_.link(out->link); l->kind == PacketLink::kSpi && want && want->link == out->link) {
        skip_ = s.overlap ? 0 : out->bytes.size();
        out->bytes.resize(std::max(out->bytes.size(), skip_ + want->fixed_size()), static_cast<char>(l->fill));
    }
    // (An answer that came before it was asked for is another's.)
    if (want) came_[want->link].clear();
    out->number = ++number_;
    state_ = kSending, sent_at_ = now, until_ = now + kSendMost;
    return true;
}

void PacketRun::sent(u32 number, const std::string& why, u64 now) {
    if (state_ != kSending || number != number_) return;  // (its reply was quicker than the news that it went out)
    if (!why.empty()) return finish(where() + ": " + (now_step().send.empty() ? "the reply" : now_step().send) + " was not sent: " + why, now);
    if (now_step().expect.empty()) return step_done(now);
    state_ = kWaiting, until_ = now + static_cast<u64>(now_step().timeout_ms) * kMs;
}

void PacketRun::came(std::string_view link, std::string_view bytes, u32 id, bool extended, u64 now) {
    if (state_ == kOver || state_ == kNew) return;
    const PacketLink* const l = book_.link(link);
    if (!l) return;
    if (l->kind == PacketLink::kSerial) {
        std::string& b = came_[l->name];
        b += bytes;
        if (b.size() > kUnread) b.erase(0, b.size() - kUnread / 2);
        return scan(now);
    }
    if (state_ != kWaiting && state_ != kSending) return;
    const PacketSpec* const want = book_.packet(now_step().expect);
    if (!want || want->link != link) return;
    if (l->kind == PacketLink::kCan) {
        if (want->id == id && want->extended == extended) (void)take(bytes, now);
        return;
    }
    if (bytes.size() < skip_ + want->fixed_size()) return finish(where() + ": the transfer gave back only " + std::to_string(bytes.size()) + " bytes", now);
    // (SPI has the answer there and then: a wrong one is not waited past.)
    if (!take(bytes.substr(skip_, want->fixed_size()), now)) again("no " + want->name + ": " + near_, now);
}

// What a serial link has brought, a byte at a time, so that what comes
// after the reply is still there for the next step.
void PacketRun::scan(u64 now) {
    while ((state_ == kWaiting || state_ == kSending) && decoder_) {
        std::string& b = came_[book_.packet(now_step().expect)->link];
        size_t used = 0;
        std::string raw;
        std::vector<FrameRow> rows;
        while (used < b.size() && rows.empty()) decoder_->feed(std::string_view(b).substr(used++, 1), now, &rows);
        b.erase(0, used);
        if (rows.empty()) return;
        for (const FrameRow& r : rows)
            if (take(r.raw, now)) break;
    }
}

bool PacketRun::take(std::string_view bytes, u64 now) {
    const PacketStep& s = now_step();
    const PacketSpec& want = *book_.packet(s.expect);
    PacketRead r;
    std::string why;
    if (!packet_read(want, bytes, &r, &why)) {
        near_ = packet_hex(bytes) + " came, but " + why;
        return false;
    }
    for (const auto& [name, any] : s.where) {
        const PacketRead::Field* const f = r.field(name);
        bool ok = false;
        std::string wants;
        for (const std::string& w : any) {
            if (f && packet_check(*want.field(name), *f, w, kept_, &why)) {
                ok = true;
                break;
            }
            if (!why.empty()) return finish(where() + ": " + why, now), true;
            wants += (wants.empty() ? "" : " or ") + w;
            if (const std::string_view v(w); v.find('$') != std::string_view::npos)
                if (const auto it = kept_.find(v.substr(v.find('$') + 1)); it != kept_.end()) wants += " (" + it->second + ")";
        }
        if (!ok) return again(want.name + ": " + name + " is " + (f ? f->text : "not there") + ", not " + wants, now), true;
    }
    for (const auto& [as, name] : s.keep) kept_[as] = r.field(name)->raw;
    const std::string words = r.words();
    said_.push_back({0, want.name + (words.empty() ? "" : "  ") + words + "  (" + ms_text(now - sent_at_) + ")"});
    step_done(now);
    return true;
}

void PacketRun::step_done(u64 now) {
    if (state_ != kPause && now_step().wait_ms) {
        state_ = kPause, until_ = now + static_cast<u64>(now_step().wait_ms) * kMs;
        return;
    }
    tries_ = 0;
    if (++step_ == seq_.steps.size()) {
        step_ = 0;
        if (++round_ > seq_.times) {
            round_ = seq_.times, step_ = seq_.steps.size() - 1;
            return finish({}, now);
        }
    }
    begin_step(now);
}

void PacketRun::again(const std::string& why, u64 now) {
    if (tries_ >= now_step().retries) return finish(where() + ": " + why + (tries_ ? " (tried " + std::to_string(tries_ + 1) + " times)" : ""), now);
    ++tries_;
    said_.push_back({1, where() + ": " + why + "; again"});
    begin_step(now);
}

void PacketRun::look(u64 now) {
    if (now < until_) return;
    if (state_ == kPause) return step_done(now);
    if (state_ == kSending) return finish(where() + ": it could not be sent in " + std::to_string(kSendMost / kMs / 1000) + " s", now);
    if (state_ != kWaiting) return;
    again("no " + now_step().expect + " within " + std::to_string(now_step().timeout_ms) + " ms" + (near_.empty() ? "" : " (" + near_ + ")"), now);
}

void PacketRun::stop(const std::string& why, u64 now) {
    if (state_ != kOver) finish(where() + ": " + why, now);
}

void PacketRun::finish(const std::string& failure, u64 now) {
    state_ = kOver;
    if (!began_) began_ = now;
    ended_ = now;
    failure_ = failure;
}

std::vector<PacketRun::Said> PacketRun::said() { return std::exchange(said_, {}); }

}  // namespace blit
