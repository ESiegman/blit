// Device updates over SMP: CBOR (cbor.hpp), the packets and their framing
// (smp.hpp; the ones compared with are the Python package smp's), and whole
// updates (smpsession.hpp) against a simulated device that boots with
// MCUboot, over both kinds of link.
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

#include "cbor.hpp"
#include "sign.hpp"
#include "smp.hpp"
#include "smpsession.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void has(const char* what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

static std::string hex(std::string_view b) {
    std::string s;
    char x[3];
    for (const char c : b) std::snprintf(x, sizeof x, "%02x", static_cast<u8>(c)), s += x;
    return s;
}
static std::string unhex(std::string_view h) {
    std::string s;
    const auto v = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; i + 1 < h.size(); i += 2) s += static_cast<char>(v(h[i]) << 4 | v(h[i + 1]));
    return s;
}
static std::string sha256(std::string_view b) {
    Sha256 h;
    h.add(b.data(), b.size());
    u8 d[32];
    h.done(d);
    return {reinterpret_cast<const char*>(d), 32};
}

// An image as imgtool lays one out (its signature not a real one).
static std::string image(u8 major, u8 minor, size_t body = 3000) {
    std::string h;
    const auto put = [&h](u64 v, int n) {
        for (int i = 0; i < n; ++i) h += static_cast<char>(v >> 8 * i & 0xFF);
    };
    put(0x96F3B83D, 4), put(0, 4), put(0x200, 2), put(0, 2), put(body, 4), put(0, 4), put(major, 1), put(minor, 1), put(0, 2), put(0, 4), put(0, 4);
    h.resize(0x200, '\0');
    h += std::string(body, static_cast<char>(minor));
    const std::string hash = sha256(h);
    put(0x6907, 2), put(4 + 36 + 74, 2), put(0x10, 2), put(32, 2);
    h += hash;
    put(0x22, 2), put(70, 2);
    return h + std::string(70, '\x22');
}
static SmpFile file(const std::string& bytes) {
    SmpFile f;
    check("a signed image", smp_file("app.bin", bytes, &f), "");
    return f;
}

constexpr u64 kMs = 1'000'000;

// A device: two slots, MCUboot's rules at a reset, Zephyr's answers.
struct Device {
    struct Slot {
        std::string bytes, version, hash;
    };
    Slot slot[2];
    bool pending = false, permanent = false, confirmed = true;
    std::string coming, coming_sha;
    size_t coming_size = 0;
    // How it is to behave.
    bool confirms_itself = false, refuses = false, first_version = false, terse = false, no_params = false, dead = false;
    int lose = 0;  // of its next answers
    size_t lose_after = 0, buffer = 600;
    std::string link = "serial";
    u64 back_at = 0;
    std::unique_ptr<SmpCarrier> in = smp_carrier("serial", 0);
    std::vector<std::string> out;
    int requests = 0, resets = 0;
    size_t largest = 0;

    void put(int n, const std::string& bytes) {
        SmpFile f;
        if (!smp_file("x", bytes, &f).empty()) return;
        slot[n] = {bytes, f.version, f.hash};
    }
    void boot() {
        ++resets;
        if (pending || !confirmed) {
            if (pending && refuses) slot[1] = {}, pending = false;
            else {
                std::swap(slot[0], slot[1]);
                confirmed = !pending || permanent || confirms_itself;
                pending = permanent = false;
            }
        }
    }
    std::string state() const {
        std::string b;
        const int n = slot[1].bytes.empty() ? 1 : 2;
        cbor_map(b, terse ? 1 : 2);
        cbor_text(b, "images");
        b += static_cast<char>(0x80 | n);
        for (int i = 0; i < n; ++i) {
            const bool flags[] = {true, i == 1 && pending, i == 0 ? confirmed : !confirmed, i == 0, i == 1 && pending && permanent};
            static const char* const names[] = {"bootable", "pending", "confirmed", "active", "permanent"};
            size_t k = 3;
            for (const bool f : flags) k += f;
            cbor_map(b, k);
            cbor_text(b, "slot"), cbor_int(b, i);
            cbor_text(b, "version"), cbor_text(b, slot[i].version);
            cbor_text(b, "hash"), cbor_bytes(b, slot[i].hash);
            for (int f = 0; f < 5; ++f)
                if (flags[f]) cbor_text(b, names[f]), cbor_bool(b, true);
        }
        if (!terse) cbor_text(b, "splitStatus"), cbor_int(b, 0);
        return b;
    }
    std::string rc(int n, int group = 1) const {
        std::string b;
        if (first_version || n == 8 || n == 13) cbor_map(b, 1), cbor_text(b, "rc"), cbor_int(b, n);
        else cbor_map(b, 1), cbor_text(b, "err"), cbor_map(b, 2), cbor_text(b, "group"), cbor_int(b, group), cbor_text(b, "rc"), cbor_int(b, n);
        return b;
    }
    std::string answer(const SmpPacket& p, const Cbor& q, u64 now) {
        if (first_version && p.version) return rc(13);
        if (p.group == 0 && p.id == 6) {
            if (no_params) return rc(8);
            std::string b;
            cbor_map(b, 2), cbor_text(b, "buf_size"), cbor_int(b, static_cast<i64>(buffer)), cbor_text(b, "buf_count"), cbor_int(b, 4);
            return b;
        }
        if (p.group == 0 && p.id == 5) {
            back_at = now + 3000 * kMs;
            return "\xA0";
        }
        if (p.group != 1) return rc(8);
        if (p.id == 0 && p.op == 0) return state();
        if (p.id == 0) {
            const std::string h = q.str("hash");
            const bool keep = q.yes("confirm");
            if (h.empty() || h == slot[0].hash) {
                if (!keep) return rc(33);
                confirmed = true;
            } else if (h == slot[1].hash) pending = true, permanent = keep;
            else return rc(3);
            return terse ? std::string("\xA0") : state();
        }
        if (p.id == 1) {
            const size_t off = static_cast<size_t>(q.num("off"));
            if (!off) {
                if (pending || !confirmed) return rc(28);
                if (q.str("sha") != coming_sha || coming.empty()) coming.clear(), slot[1] = {};  // (one it had begun goes on)
                coming_size = static_cast<size_t>(q.num("len")), coming_sha = q.str("sha");
            }
            if (off == coming.size()) coming += q.str("data");
            std::string b;
            const bool all = coming.size() == coming_size;
            cbor_map(b, all ? 2 : 1), cbor_text(b, "off"), cbor_int(b, static_cast<i64>(coming.size()));
            if (all) cbor_text(b, "match"), cbor_bool(b, sha256(coming) == coming_sha), put(1, coming), coming.clear();
            return b;
        }
        if (p.id == 5) {
            if (q.num("slot") != 1) return rc(14);
            slot[1] = {}, pending = false;
            return "\xA0";
        }
        return rc(8);
    }
    void take(std::string_view bytes, u64 now) {
        if (dead || now < back_at) return;
        for (const SmpPacket& p : in->take(bytes)) {
            ++requests;
            largest = std::max(largest, p.body.size() + 8);
            std::string_view rest = p.body;
            Cbor q;
            if (!cbor_read(&rest, &q)) continue;
            SmpPacket a = p;
            a.op = p.op + 1, a.body = answer(p, q, now);
            if (lose_after && requests > static_cast<int>(lose_after) && lose > 0) {
                --lose;
                continue;
            }
            for (std::string& w : in->pack(smp_bytes(a))) out.push_back(std::move(w));
        }
    }
};

// Time goes by, 10 ms at a time, until the session has nothing left to do.
struct Bench {
    Device d;
    SmpSession s;
    u64 now = 1000 * kMs;
    std::string said, noise;
    bool drops;  // the link goes when the device resets, as BLE and USB do
    double most_progress = -1;
    int booted = 0;
    bool was_down = false;

    explicit Bench(const std::string& link, size_t write = 0) : s(link), drops(link != "serial") {
        d.link = link, d.in = smp_carrier(link, write ? write : 180);
        d.put(0, image(1, 0));
        s.up(write, now);
    }
    void run(u64 ms, const std::function<bool()>& until = nullptr) {
        for (const u64 end = now + ms * kMs; now < end && (!until || !until()); now += 10 * kMs) {
            if (d.back_at && now >= d.back_at) {
                d.back_at = 0, d.boot();
                if (drops) s.up(180, now);
                d.out.push_back("*** Booting Zephyr OS ***\r\n");
                if (drops) d.out.clear();
            } else if (d.back_at && drops && s.is_up() && now > d.back_at - 2800 * kMs) s.down(now);
            for (const std::string& w : s.due(now)) d.take(w, now);
            if (!noise.empty()) s.take(noise, now);
            for (const std::string& a : std::exchange(d.out, {}))
                for (const char c : a) s.take(std::string_view(&c, 1), now);  // (as slowly as it can come)
            most_progress = std::max(most_progress, s.progress());
            for (const SmpSession::Said& x : s.said()) said += (said.empty() ? "" : " / ") + std::string(x.level ? "! " : "") + x.text;
        }
    }
    std::string done(u64 ms = 300'000) {
        said.clear();
        run(ms, [this] { return !s.busy(); });
        for (const SmpSession::Said& x : s.said()) said += (said.empty() ? "" : " / ") + std::string(x.level ? "! " : "") + x.text;
        return s.busy() ? "still busy: " + s.doing() : said;
    }
};

static void cbor() {
    const std::string in = unhex("bf6161016162386361635820") + std::string(32, 'h') + unhex("616482f5f6616500ff");
    std::string_view rest = in;
    Cbor c;
    check("CBOR, a map with a break", cbor_read(&rest, &c) && rest.empty() ? "read" : "not read", "read");
    check("its members", std::to_string(c.num("a")) + " " + std::to_string(c.num("b")) + " " + std::to_string(c.str("c").size()) + " " + std::to_string(c.find("d")->items.size()), "1 -100 32 2");
    for (size_t n = 0; n < in.size(); ++n) {
        std::string_view cut = std::string_view(in).substr(0, n);
        if (cbor_read(&cut, &c)) check("CBOR cut short", std::to_string(n), "refused");
    }
    std::string deep(10000, '\x81');
    rest = deep;
    check("CBOR nested without end", cbor_read(&rest, &c) ? "read" : "refused", "refused");
    std::string w;
    cbor_int(w, 23), cbor_int(w, 24), cbor_int(w, -1), cbor_int(w, 1000), cbor_int(w, 100000), cbor_text(w, "a"), cbor_bytes(w, "b"), cbor_bool(w, true), cbor_map(w, 3);
    check("CBOR written", hex(w), "17181820" "1903e8" "1a000186a0" "6161" "4162" "f5" "a3");
}

static void packets() {
    SmpPacket p = smp_state();
    p.version = 1, p.seq = 5;
    check("a request", hex(smp_bytes(p)), "0800000100010500a0");
    const std::unique_ptr<SmpCarrier> serial = smp_carrier("serial", 0);
    check("on a serial line", serial->pack(smp_bytes(p)).at(0), "\x06\x09"
                                                                "AAsIAAABAAEFAKBE8Q==\n");
    // An upload's first, as smp.py writes it: three lines.
    std::string data;
    for (int i = 0; i < 200; ++i) data += static_cast<char>(i);
    const std::string theirs =
        "\x06\x09"
        "ARMKAAEJAAEHAaVjbGVuGQPoY29mZgBjc2hhWCAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGRkYXRhWMgAAQIDBAUGBwgJCgsMDQ4PEBESExQVFhcY\n"
        "\x04\x14"
        "GRobHB0eHyAhIiMkJSYnKCkqKywtLi8wMTIzNDU2Nzg5Ojs8PT4/QEFCQ0RFRkdISUpLTE1OT1BRUlNUVVZXWFlaW1xdXl9gYWJjZGVmZ2hpamtsbW5vcHFyc3R1\n"
        "\x04\x14"
        "dnd4eXp7fH1+f4CBgoOEhYaHiImKi4yNjo+QkZKTlJWWl5iZmpucnZ6foKGio6SlpqeoqaqrrK2ur7CxsrO0tba3uLm6u7y9vr/AwcLDxMXGx2VpbWFnZQAJow==\n";
    std::vector<SmpPacket> got = serial->take("[00:00:01.000] <inf> main: hello\r\n[00:0" + theirs);
    check("three lines among a log's", std::to_string(got.size()), "1");
    if (got.size() == 1) {
        std::string_view rest = got[0].body;
        Cbor c;
        check("read", cbor_read(&rest, &c) ? std::to_string(c.num("len")) + " " + std::to_string(c.str("sha").size()) + " " + (c.str("data") == data ? "same" : "differs") : "no", "1000 32 same");
        check("written the same", serial->pack(smp_bytes(got[0])).at(0), theirs);
    }
    std::string bad = theirs;
    bad[40] = bad[40] == 'A' ? 'B' : 'A';
    check("a wrong CRC", std::to_string(serial->take(bad).size()), "0");
    check("the first line lost", std::to_string(serial->take(theirs.substr(theirs.find('\n') + 1)).size()), "0");
    // (Every length, so that no line's end cuts the CRC off or in two wrongly.)
    for (size_t n = 0; n < 400; ++n) {
        p.body = std::string(n, 'x');
        const std::vector<SmpPacket> back = serial->take(serial->pack(smp_bytes(p)).at(0));
        if (back.size() != 1 || back[0].body != p.body) check("there and back", std::to_string(n), "whole");
    }
    const std::unique_ptr<SmpCarrier> ble = smp_carrier("BLE", 100);
    p.body = std::string(250, 'y');
    const std::vector<std::string> cut = ble->pack(smp_bytes(p));
    check("BLE, cut to its writes", std::to_string(cut.size()) + " " + std::to_string(cut[0].size()), "3 100");
    size_t n = 0;
    for (const std::string& c : cut) n += ble->take(c).size();
    check("and put together", std::to_string(n), "1");
    for (const SmpCarrierKind& k : smp_carriers()) {
        const std::unique_ptr<SmpCarrier> c = k.make(244);
        const size_t most = c->most(2475);
        check("an upload's packet fits", smp_bytes(smp_upload(std::string(9000, 'z'), 0, most, std::string(32, 's'), 1)).size() <= most ? "yes" : "no", "yes");
        check("and a later one's", smp_bytes(smp_upload(std::string(9000, 'z'), 4000, most, std::string(32, 's'), 1)).size() <= most ? "yes" : "no", "yes");
    }
}

static void files() {
    SmpFile f;
    has("not an image", smp_file("notes.txt", "hello", &f), "notes.txt is no MCUboot image");
    std::string b = image(2, 0);
    b[700] ^= 1;
    has("one changed since it was signed", smp_file("app.bin", b, &f), "app.bin would not start");
    has("one cut short", smp_file("app.bin", image(2, 0).substr(0, 2000), &f), "app.bin");
    check("a good one", smp_file("app.bin", image(2, 1), &f) + f.version, "2.1.0");
}

static void updates(const std::string& link) {
    std::printf("over %s\n", link.c_str());
    const std::string at = " over " + link;
    const std::string v1 = image(1, 0), v2 = image(1, 1, 9000);
    Bench b(link);
    b.done();
    check(("listed" + at).c_str(), smp_state_text(b.s.images()), "1.0.0 is running, confirmed.");
    // Sent, tried, and not confirmed: the next reset rolls it back.
    check("begun", b.s.update(file(v2), 0), "");
    check("one thing at a time", b.s.list(), "Wait: Sending app.bin");
    check(("updated, on test" + at).c_str(), b.done(), "1.1.0 is running on test. The next reset rolls back to 1.0.0, unless it is confirmed.");
    check("what it runs is what was sent", b.d.slot[0].bytes == v2 ? "yes" : "no", "yes");
    check("progress was shown", b.most_progress > 0.5 ? "yes" : "no", "yes");
    check("packets within the device's buffer", b.d.largest <= b.d.buffer ? "yes" : std::to_string(b.d.largest), "yes");
    has("nothing sent over what it goes back to", b.s.upload(file(image(1, 2)), 0), "is running on test, and the other slot is what it rolls back to");
    b.s.reset();
    check(("rolled back, as it was not confirmed" + at).c_str(), b.done(), "1.0.0 is running, confirmed.");
    check("the old one runs", b.d.slot[0].bytes == v1 ? "yes" : "no", "yes");
    // Sent before: tried again with nothing sent, then kept.
    const int before = b.d.requests;
    check("again", b.s.update(file(v2), 0), "");
    b.done();
    check("nothing sent twice", b.d.requests - before < 12 ? "yes" : "no", "yes");
    check("kept", b.s.confirm(0), "");
    check(("confirmed" + at).c_str(), b.done(), "1.1.0 is running, confirmed.");
    b.s.reset();
    check("and stays", b.done(), "1.1.0 is running, confirmed.");
    check("twice", b.s.confirm(0), "1.1.0 is confirmed already");
    // Back by hand: from one that is confirmed, and from one on test.
    check("back", b.s.roll_back(0), "");
    check(("rolled back by hand" + at).c_str(), b.done(), "Rolled back to 1.0.0. 1.0.0 is running, confirmed.");
    b.s.update(file(v2), 0), b.done(), b.s.roll_back(0);
    check("from one on test", b.done(), "Rolled back to 1.0.0. 1.0.0 is running, confirmed.");
    // By steps.
    check("one marked", b.s.test(b.s.images().at(1)), "");
    check("waits for the reset", b.done(), "1.0.0 is running, confirmed. The next reset swaps in 1.1.0, on test.");
    check("the one that runs is not erased", b.s.erase(b.s.images().at(0)), "1.0.0 is running: its slot is not erased");
    check("the other is", b.s.erase(b.s.images().at(1)), "");
    check("erased", b.done(), "The slot is erased");
    check("and gone", std::to_string(b.s.images().size()), "1");
    check("nothing to go back to", b.s.roll_back(0), "There is no other image to go back to");
    b.s.upload(file(v2), 0);
    has("only sent", b.done(), "app.bin (1.1.0) is on the device");
    check("and there", smp_state_text(b.s.images()) + " " + std::to_string(b.s.images().size()), "1.0.0 is running, confirmed. 2");

    Bench self(link);
    self.d.confirms_itself = true, self.done();
    self.s.update(file(v2), 0);
    check("one that confirms itself", self.done(), "1.1.0 is running, confirmed.");

    Bench no(link);
    no.d.refuses = true, no.done();
    no.s.update(file(v2), 0);
    has("one its bootloader refuses", no.done(), "! The device did not take 1.1.0: 1.0.0 runs.");

    Bench old(link);
    old.d.first_version = old.d.terse = old.d.no_params = true, old.done();
    old.s.update(file(v2), 0);
    check("a device with the first version of SMP", old.done(), "1.1.0 is running on test. The next reset rolls back to 1.0.0, unless it is confirmed.");
    old.s.confirm(0);
    check("that says little", old.done(), "1.1.0 is running, confirmed.");

    Bench lossy(link);
    lossy.done();
    lossy.d.lose = 5, lossy.d.lose_after = 6;
    lossy.s.update(file(v2), 0);
    check("answers lost on the way", lossy.done(), "1.1.0 is running on test. The next reset rolls back to 1.0.0, unless it is confirmed.");
    check("arrives whole", lossy.d.slot[0].bytes == v2 ? "yes" : "no", "yes");

    // The link gone in the middle, and back: it goes on from where it was.
    Bench gone(link);
    gone.done();
    gone.s.update(file(v2), 0);
    gone.run(60'000, [&] { return gone.s.progress() > 0.4; });
    const size_t had = gone.d.coming.size();
    gone.s.down(gone.now), gone.run(5000);
    check("still wanted", gone.s.busy() ? "yes" : "no", "yes");
    gone.s.up(180, gone.now);
    gone.run(1000, [&] { return gone.d.coming.size() != had; });
    check("goes on", gone.d.coming.size() > had ? "yes" : "no", "yes");
    has("to the end", gone.done(), "1.1.0 is running on test");

    Bench dead(link);
    dead.d.dead = true;
    has("nothing there", dead.done(), link == "serial" ? "! Reading its images: nothing answers SMP on this port" : "! Reading its images: the device does not answer");
    Bench dies(link);
    dies.done();
    dies.s.reset();
    dies.run(1000), dies.d.dead = true;
    has("one that does not come back", dies.done(400'000), "it has not answered for 3 minutes since its reset");
    Bench cancel(link);
    cancel.done(), cancel.s.update(file(v2), 0), cancel.run(50), cancel.s.stop("stopped");
    check("given up", cancel.done(), "! Sending app.bin: stopped");
}

static void several() {
    // Two image numbers (an application and a radio core's), by their flags.
    const auto i = [](u32 image, u32 slot, const char* v, const char* flags) {
        SmpImage x;
        x.image = image, x.slot = slot, x.version = v, x.hash = v, x.bootable = true;
        for (const char* c = flags; *c; ++c) (*c == 'a' ? x.active : *c == 'c' ? x.confirmed : *c == 'p' ? x.pending : x.permanent) = true;
        return x;
    };
    const std::vector<SmpImage> all = {i(0, 0, "2.0.0", "ac"), i(0, 1, "1.9.0", ""), i(1, 0, "1.0.0", ""), i(1, 1, "1.1.0", "pP")};
    check("two images", smp_state_text(all), "Image 0: 2.0.0 is running, confirmed. Image 1: 1.0.0 is in place. The next reset swaps in 1.1.0, to stay.");
    check("in words", smp_image_words(all, all[1]) + " / " + smp_image_words(all, all[2]) + " / " + smp_image_words(all, all[3]), "not in use / in place / swapped in at the next reset, to stay");
}

int main() {
    cbor();
    packets();
    files();
    for (const SmpCarrierKind& k : smp_carriers()) updates(k.name);
    several();
    if (!failed) std::printf("smp: all passed\n");
    return failed ? 1 : 0;
}
