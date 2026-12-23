// A device updated over SMP, step by step (smpsession.hpp).
#include "smpsession.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "mcuboot.hpp"
#include "sign.hpp"

namespace blit {

namespace {

constexpr u64 kMs = 1'000'000;
constexpr u32 kAnswer = 2500;         // ms an answer may take
constexpr u32 kEraseAnswer = 40'000;  // one that erases a slot first
constexpr u64 kGone = 60'000 * kMs;   // how long a link may be gone in the middle of something
constexpr u64 kBackMost = 180'000 * kMs;  // how long a device may take to swap its images and start
constexpr u64 kStill = 8'000 * kMs;       // one that answers after its reset as it did before may not have reset yet

std::string kb(size_t n) {
    char b[32];
    std::snprintf(b, sizeof b, n < 10 * 1024 ? "%.1f" : "%.0f", static_cast<double>(n) / 1024);
    return b;
}

std::string version_of(const SmpImage* i) { return !i ? "nothing" : i->version.empty() ? "an image with no version" : i->version; }

}  // namespace

std::string smp_file(const std::string& name, std::string bytes, SmpFile* out) {
    const McubootImage img = mcuboot_image(bytes);
    if (!img.ok) return name + " is no MCUboot image: " + img.problem + ". Sign it first (Sign the image (MCUboot)\xE2\x80\xA6)";
    if (!img.problem.empty()) return name + " would not start: " + img.problem;
    out->hash.clear();
    for (const McubootTlv& t : img.tlvs)
        if (t.type >= 0x10 && t.type <= 0x12 && !t.is_protected) out->hash = t.data;
    if (out->hash.empty()) return name + " has no hash to know it by: sign it with imgtool";
    out->name = name, out->version = img.version(), out->bytes = std::move(bytes);
    return {};
}

void SmpSession::up(size_t write, u64 now) {
    carrier_ = smp_carrier(carrier_name_, write);
    up_ = carrier_ != nullptr;
    waiting_ = false;  // (what was asked before is asked again)
    not_before_ = steps_.empty() || steps_.front() != Step::kBack ? now : std::max(now, back_at_ + 1000 * kMs);
    if (steps_.empty()) (void)list();
}

void SmpSession::down(u64 now) {
    if (up_) down_at_ = now;
    up_ = false, waiting_ = false;
    if (!steps_.empty() && steps_.front() == Step::kReset && tries_) {  // (it went as it was told to, its answer lost)
        next();
        before_ = images_, back_at_ = now;
    }
}

std::string SmpSession::ready() const {
    if (!steps_.empty()) return "Wait: " + doing();
    if (!up_) return "The device is not connected";
    return known_ ? std::string() : "The device has not said what images it has";
}

std::string SmpSession::begin(std::vector<Step> steps) {
    steps_.assign(steps.begin(), steps.end());
    waiting_ = marked_ = false, not_before_ = 0, tries_ = 0;
    return {};
}

std::string SmpSession::list() {
    if (!steps_.empty()) return "Wait: " + doing();
    if (!up_) return "The device is not connected";
    goal_ = {};
    return begin(std::exchange(asked_params_, true) ? std::vector{Step::kState} : std::vector{Step::kState, Step::kParams});
}

std::string SmpSession::upload(SmpFile f, u32 image) {
    if (std::string no = ready(); !no.empty()) return no;
    for (const SmpImage& i : images_)
        if (i.hash == f.hash) return f.name + " (" + f.version + ") is on the device already: " + smp_image_words(images_, i);
    if (const SmpImage* const runs = smp_running(images_, image); runs && runs->active && !runs->confirmed)
        return version_of(runs) + " is running on test, and the other slot is what it rolls back to: confirm it or roll it back first";
    goal_ = {};
    file_ = std::move(f), file_image_ = image;
    Sha256 h;
    h.add(file_.bytes.data(), file_.bytes.size());
    u8 sha[32];
    h.done(sha);
    sha_.assign(reinterpret_cast<const char*>(sha), sizeof sha);
    off_ = from_ = 0, began_ = 0, restarts_ = 0;
    return begin({Step::kUpload, Step::kState});
}

std::string SmpSession::update(SmpFile f, u32 image) {
    if (std::string no = ready(); !no.empty()) return no;
    const std::string hash = f.hash, version = f.version;
    const SmpImage* const runs = smp_running(images_, image);
    const std::string was = version_of(runs);
    if (runs && runs->hash == hash) return f.name + " (" + version + ") is what runs already";
    const SmpImage* const there = smp_other(images_, image);
    mark_ = smp_mark(hash, false);
    if (there && there->hash == hash && !(runs && runs->active && !runs->confirmed)) begin({Step::kMark, Step::kReset, Step::kBack});  // (sent before)
    else if (std::string no = upload(std::move(f), image); !no.empty()) return no;
    else begin({Step::kUpload, Step::kMark, Step::kReset, Step::kBack});
    goal_ = {Goal::kUpdate, hash, version, was, image};
    return {};
}

std::string SmpSession::test(const SmpImage& i) {
    if (std::string no = ready(); !no.empty()) return no;
    if (i.active) return version_of(&i) + " is running already";
    goal_ = {};
    mark_ = smp_mark(i.hash, false);
    return begin({Step::kMark});
}

std::string SmpSession::confirm(u32 image) {
    if (std::string no = ready(); !no.empty()) return no;
    const SmpImage* const runs = smp_running(images_, image);
    if (!runs) return "Nothing runs there to confirm";
    if (runs->active && runs->confirmed) return version_of(runs) + " is confirmed already";
    goal_ = {};
    mark_ = smp_mark(runs->active ? std::string_view() : std::string_view(runs->hash), true);
    return begin({Step::kMark});
}

std::string SmpSession::roll_back(u32 image) {
    if (std::string no = ready(); !no.empty()) return no;
    const SmpImage *const runs = smp_running(images_, image), *const other = smp_other(images_, image);
    if (!other) return "There is no other image to go back to";
    if (runs && runs->hash == other->hash) return "Both slots hold the same image";
    const bool on_test = runs && runs->active && !runs->confirmed;  // (the reset does it)
    if (!on_test && !other->bootable) return version_of(other) + " cannot be booted";
    mark_ = smp_mark(other->hash, true);
    const Goal g{Goal::kRollBack, other->hash, version_of(other), version_of(runs), image};
    begin(on_test || (other->pending && other->permanent) ? std::vector{Step::kReset, Step::kBack} : std::vector{Step::kMark, Step::kReset, Step::kBack});
    goal_ = g;
    return {};
}

std::string SmpSession::erase(const SmpImage& i) {
    if (std::string no = ready(); !no.empty()) return no;
    if (i.active) return version_of(&i) + " is running: its slot is not erased";
    goal_ = {};
    erase_ = smp_erase(i.image, i.slot);
    return begin({Step::kErase, Step::kState});
}

std::string SmpSession::reset() {
    if (!steps_.empty()) return "Wait: " + doing();
    if (!up_) return "The device is not connected";
    goal_ = {};
    goal_.kind = Goal::kReset;
    return begin({Step::kReset, Step::kBack});
}

void SmpSession::stop(const std::string& why) {
    if (steps_.empty()) return;
    fail(why);
}

void SmpSession::fail(const std::string& why) {
    std::string what = doing();
    steps_.clear();
    waiting_ = false;
    goal_ = {};
    say((what.empty() ? "" : what + ": ") + why, 1);
}

std::string SmpSession::doing() const {
    if (steps_.empty()) return {};
    switch (steps_.front()) {
        case Step::kState:
        case Step::kParams: return "Reading its images";
        case Step::kUpload: return "Sending " + file_.name;
        case Step::kMark: return "Marking the image";
        case Step::kErase: return "Erasing the slot";
        case Step::kReset: return "Resetting the device";
        case Step::kBack: return "Waiting for the device to start again";
    }
    return {};
}

double SmpSession::progress() const {
    if (steps_.empty() || steps_.front() != Step::kUpload || file_.bytes.empty()) return -1;
    return static_cast<double>(off_) / static_cast<double>(file_.bytes.size());
}

std::string SmpSession::sent_text(u64 now) const {
    std::string s = kb(off_) + " of " + kb(file_.bytes.size()) + " KB";
    if (began_ && off_ > from_ && now > began_ + 500 * kMs) s += ", " + kb(static_cast<size_t>(static_cast<double>(off_ - from_) * 1e9 / static_cast<double>(now - began_))) + " KB/s";
    return s;
}

std::vector<SmpSession::Said> SmpSession::said() { return std::exchange(said_, {}); }

void SmpSession::ask(SmpPacket p, u32 timeout_ms, int tries) {
    out_ = std::move(p);
    timeout_ms_ = timeout_ms;
    if (!tries_) tries_ = tries;
}

void SmpSession::next() {
    if (!steps_.empty()) steps_.pop_front();
    tries_ = 0, not_before_ = 0;
}

void SmpSession::send_step(u64) {
    switch (steps_.front()) {
        case Step::kState: return ask(smp_state(), kAnswer, spoke_ ? 3 : 4);
        case Step::kParams: return ask(smp_params(), kAnswer, 1);
        case Step::kUpload:
            // (The first may have it erase the slot before it answers.)
            return ask(smp_upload(file_.bytes, off_, carrier_->most(buffer_), sha_, file_image_), off_ ? kAnswer : kEraseAnswer, off_ ? 6 : 2);
        case Step::kMark: return ask(mark_, 2 * kAnswer, 3);
        case Step::kErase: return ask(erase_, kEraseAnswer, 1);
        case Step::kReset: return ask(smp_reset(), kAnswer, 1);
        case Step::kBack: return ask(smp_state(), 1000, 1);
    }
}

std::vector<std::string> SmpSession::due(u64 now) {
    if (steps_.empty()) return {};
    if (steps_.front() == Step::kBack && now > back_at_ + kBackMost) {
        fail("it has not answered for 3 minutes since its reset");
        return {};
    }
    if (!up_) {
        if (steps_.front() != Step::kBack && now > down_at_ + kGone) fail("the device has gone");
        return {};
    }
    if (waiting_) {
        if (now < sent_at_ + timeout_ms_ * kMs) return {};
        waiting_ = false;
        silent(now);
        if (steps_.empty()) return {};
    }
    if (now < not_before_) return {};
    send_step(now);
    out_.version = version_, out_.seq = seq_++;
    waiting_ = true, sent_at_ = now;
    if (steps_.front() == Step::kUpload && !began_) began_ = now;
    return carrier_->pack(smp_bytes(out_));
}

// No answer came in time.
void SmpSession::silent(u64 now) {
    const Step s = steps_.front();
    if (s == Step::kParams) return next();  // (one that does not know the command may not say so)
    if (s == Step::kReset) {                // (it may have reset before its answer had gone out)
        next();
        before_ = images_, back_at_ = now;
        return;
    }
    if (s == Step::kBack) return void(tries_ = 0);  // (asked again)
    // (An old one may leave a request of the newer version unanswered.)
    if (!spoke_) version_ ^= 1;
    if (--tries_ > 0) return;
    if (!spoke_) return fail(carrier_name_ == "serial" ? "nothing answers SMP on this port (is it the one its firmware has SMP on, at this speed?)" : "the device does not answer");
    fail("the device no longer answers");
}

void SmpSession::take(std::string_view bytes, u64 now) {
    if (!carrier_) return;
    for (const SmpPacket& p : carrier_->take(bytes)) {
        if (!waiting_ || p.op != out_.op + 1 || p.group != out_.group || p.id != out_.id || p.seq != out_.seq) continue;  // (an earlier one's, late)
        std::string_view rest = p.body;
        Cbor body;
        if (!rest.empty() && !cbor_read(&rest, &body)) continue;
        waiting_ = false;
        i64 rc = 0;
        const std::string why = smp_error(body, &rc);
        if (rc == 13 && version_ && !body.find("err")) {  // (it takes the first version only)
            version_ = 0;
            continue;
        }
        spoke_ = true;
        if (!why.empty()) {
            const Step s = steps_.front();
            if (s == Step::kParams) next();
            else if (s == Step::kBack) not_before_ = now + 500 * kMs, tries_ = 0;
            else fail("the device says " + why);
            continue;
        }
        answered(body, now);
    }
}

void SmpSession::answered(const Cbor& body, u64 now) {
    switch (steps_.front()) {
        case Step::kParams:
            buffer_ = static_cast<size_t>(std::clamp<i64>(body.num("buf_size"), 0, 65535));
            return next();
        case Step::kState:
        case Step::kMark: {
            const bool mark = steps_.front() == Step::kMark;
            const bool has = body.find("images") != nullptr;
            if (has) images_ = smp_images(body), known_ = true;
            next();
            if (mark && !has) steps_.push_front(Step::kState), marked_ = true;  // (it says no more than that it is done)
            else if ((mark || std::exchange(marked_, false)) && steps_.empty()) say(smp_state_text(images_));
            return;
        }
        case Step::kUpload: {
            const Cbor* const to = body.find("off");
            if (!to || to->kind != Cbor::kInt || to->number < 0 || static_cast<size_t>(to->number) > file_.bytes.size()) return fail("it did not say how much it has");
            const size_t off = static_cast<size_t>(to->number);
            // (Back where it began, or no further: once or twice it has lost a packet, or started again.)
            if (off <= off_ && ++restarts_ > 20) return fail("it takes no more of the file");
            if (off_ == 0 && off > carrier_->most(buffer_)) from_ = off;  // (it had some of it from before)
            off_ = off;
            tries_ = 0;
            if (off_ < file_.bytes.size()) return;
            if (const Cbor* const same = body.find("match"); same && !body.yes("match")) return fail("what it wrote is not what was sent (its SHA-256 differs)");
            next();
            if (!steps_.empty() && steps_.front() == Step::kState) say(file_.name + " (" + file_.version + ") is on the device. t has the next reset try it");
            file_.bytes.clear();
            return;
        }
        case Step::kErase:
            say("The slot is erased");
            return next();
        case Step::kReset:
            next();
            before_ = images_, back_at_ = now, not_before_ = now + 1000 * kMs;
            return;
        case Step::kBack: {
            const std::vector<SmpImage> is = smp_images(body);
            // (Told to change something, and nothing has: it has not reset yet, or the bootloader left things as they were.)
            const bool change = std::ranges::any_of(before_, [](const SmpImage& i) { return i.pending || (i.active && !i.confirmed); });
            if (!body.find("images") || (change && is == before_ && now < back_at_ + kStill)) {
                not_before_ = now + 500 * kMs, tries_ = 0;
                return;
            }
            images_ = is, known_ = true;
            next();
            return verdict();
        }
    }
}

// The device is back: whether what it runs is what was meant to.
void SmpSession::verdict() {
    const Goal g = std::exchange(goal_, {});
    const SmpImage* const runs = smp_running(images_, g.image);
    const bool there = runs && runs->hash == g.hash;
    if (g.kind == Goal::kUpdate && !there)
        return say("The device did not take " + g.version + ": " + version_of(runs) + " runs. Its bootloader refuses an image not signed with its key, and one too large or older than it allows; or " + g.version +
                       " started, did not confirm itself and was rolled back",
                   1);
    if (g.kind == Goal::kRollBack) return there ? say("Rolled back to " + g.version + ". " + smp_state_text(images_)) : say("The device did not go back to " + g.version + ": " + version_of(runs) + " runs", 1);
    say(smp_state_text(images_));
}

}  // namespace blit
