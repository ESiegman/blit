// Packet captures in the app (pcaptabs.hpp has what a tab shows and is
// asked): a capture opened in a tab, keys and the mouse passed to the one
// they are for, the clipboard and the box at the top lent to them; a
// conversation followed, as a tab of text (x: as bytes or as text, Enter: to
// the line's packet); and what the project says of its own packets' data:
// .blit/packets.json's (packet.hpp) and its CAN databases' (can.hpp).
#include <SDL3/SDL.h>

#include <sys/stat.h>

#include <algorithm>
#include <charconv>
#include <span>

#include "apppcap.hpp"
#include "can.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "packet.hpp"
#include "pcapfile.hpp"
#include "pcapstream.hpp"
#include "pcaptabs.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "vfs.hpp"

namespace blit {

namespace {

i64 stamp_of(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) ? -1 : mtime_ns(st) + static_cast<i64>(st.st_size);
}

}  // namespace

struct PcapFeature::Tabs final : PcapTabs::Host {
    PcapFeature& feature;
    PcapTabs tabs;

    // A conversation's tab.
    struct Stream {
        u64 tab = 0, capture = 0;
        std::string title;
        std::shared_ptr<const PcapStream> is;
        i64 start = 0;
        bool hex = false;
        std::vector<u64> packet;  // each line's (~0: none)
    };
    std::vector<Stream> streams;

    // The project's own packets.
    struct Described {
        std::string file;
        i64 stamp = -1;
        u64 looked = 0;  // (when the file was last looked at)
        PacketBook book;
        std::string root;  // the folder the databases are of
        bool searched = false;
        std::vector<std::pair<std::string, Dbc>> databases;  // each file's name, and a bus of it
    } own;

    explicit Tabs(PcapFeature& f) : feature(f), tabs(*this) {}

    TabLooks looks() override { return feature.panels_.tab_looks(); }
    float scroll_lines() override { return feature.workspace_.config().scroll_lines; }
    void redraw() override { feature.status_.redraw(); }
    void copy(const std::string& text) override {
        feature.input_.clip_set(text);
    }
    void ask_text(u64 doc, const std::string& title, const std::string& typed, std::function<void(PcapView&, const std::string&)> answer, const std::string& wrong = {}) override {
        feature.status_.ask(title, typed, [this, doc, answer = std::move(answer)](const std::string& s) {
            Doc* const d = feature.docs_.find_doc(doc);
            if (d && d->pcap) answer(*d->pcap, s);
        });
        if (!wrong.empty()) feature.status_.find_ask_footer(wrong, true);
    }

    void stream(u64 doc, std::shared_ptr<const PcapStream> s, i64 start, bool hex) override {
        std::erase_if(streams, [&](const Stream& o) { return !feature.panels_.tab_open(o.tab); });
        const std::string title = s->span.ends.text(false) + " \xE2\x87\x84 " + s->span.ends.text(true);
        auto it = std::ranges::find_if(streams, [&](const Stream& o) { return o.capture == doc && o.title == title && o.is->span.first == s->span.first; });
        if (it == streams.end()) it = streams.insert(streams.end(), Stream{});
        it->capture = doc, it->title = title, it->is = std::move(s), it->start = start, it->hex = hex;
        fill(*it, 0);
    }
    void fill(Stream& s, i64 line) {
        if (!feature.panels_.view_open(&s.tab, s.title.c_str())) return;
        PcapStreamText t = pcap_stream_text(*s.is, s.hex, s.start);
        s.packet = std::move(t.packet);
        feature.panels_.view_fill(s.tab, std::move(t.text), std::move(t.off), std::move(t.style), line, 0);
    }

    PcapOwn own_packet(const PcapData& d) override;
    void described();
    void databases();
};

PcapFeature::Tabs& PcapFeature::made() {
    if (!tabs_) tabs_ = std::make_shared<Tabs>(*this);
    return *tabs_;
}

// ---------------------------------------------------------------- the project's own packets

// .blit/packets.json read, and again when it has changed (looked at once a
// second at most: each row drawn asks).
void PcapFeature::Tabs::described() {
    const u64 now = now_ns();
    if (own.looked && now - own.looked < 1'000'000'000) return;
    own.looked = now;
    const std::string root = feature.workspace_.build_root();
    const std::string file = root.empty() || is_remote(root) ? std::string() : root + "/.blit/packets.json";
    const i64 stamp = file.empty() ? -1 : stamp_of(file);
    if (file == own.file && stamp == own.stamp) return;
    own.file = file, own.stamp = stamp, own.book = {};
    std::string text;
    std::vector<std::string> errors;  // (the packets' own tab says them)
    if (stamp >= 0 && fs_read(file, &text, 4u << 20)) own.book = packet_book_read(text, &errors);
}

// The open folder's CAN databases, read when a CAN frame first asks.
void PcapFeature::Tabs::databases() {
    const std::string* const folder = feature.workspace_.open_folder();
    const std::string root = folder && !is_remote(*folder) ? *folder : std::string();
    if (own.searched && root == own.root) return;
    own.searched = true, own.root = root;
    own.databases.clear();
    if (root.empty()) return;
    for (const std::string& path : files_under(root, {".dbc", ".DBC", ".kcd", ".KCD"}, 4, 50)) {
        std::string text;
        std::vector<std::string> errors;  // (the CAN bus tab's to say, which asks for one of them)
        if (!fs_read(path, &text, 64u << 20)) continue;
        for (CanNetwork& n : can_networks(text, &errors)) own.databases.emplace_back(path_base(path), std::move(n.dbc));
    }
}

PcapOwn PcapFeature::Tabs::own_packet(const PcapData& d) {
    PcapOwn o;
    described();
    PacketRead read;
    std::string why;
    for (const PacketSpec& p : own.book.packets) {
        const PacketLink* const link = own.book.link(p.link);
        const bool on_can = link && link->kind == PacketLink::kCan;
        if (on_can != d.can) continue;
        if (d.can && (p.id != d.id || p.extended != d.extended)) continue;
        if (p.port && p.port != d.sport && p.port != d.dport) continue;
        // (One that nothing tells from other bytes of its length is not looked for on every port.)
        if (!d.can && !p.port && p.frame.start.empty() && p.frame.crc.size() == 0 && std::ranges::none_of(p.fields, &PacketField::fixed)) continue;
        if (!packet_read(p, d.bytes, &read, &why)) continue;
        o.name = p.name, o.from = ".blit/packets.json";
        for (const PacketRead::Field& f : read.fields) o.fields.push_back({f.name + ": " + f.text, f.at, f.size});
        return o;
    }
    if (!d.can) return o;
    databases();
    for (const auto& [file, dbc] : own.databases) {
        const DbcMessage* const m = dbc.find(d.id, d.extended);
        if (!m) continue;
        o.name = m->name, o.from = file;
        for (const CanValue& v : can_decode(*m, d.bytes, dbc.j1939)) {
            PcapOwnField f{v.name + ": " + v.text, 0, 0};
            if (const auto s = std::ranges::find(m->signals, v.name, &DbcSignal::name); s != m->signals.end())
                if (const std::vector<u32> bits = can_signal_bits(*s); !bits.empty()) {
                    const auto [lo, hi] = std::ranges::minmax(bits);
                    f.at = lo / 8, f.len = hi / 8 - lo / 8 + 1;
                }
            o.fields.push_back(std::move(f));
        }
        return o;
    }
    return o;
}

// ---------------------------------------------------------------- opened

namespace {

bool is_capture_here(const std::string& full) {
    std::string head, why;
    return fs_read_range(full, 0, 32, 32, &head, &why, {}) && PcapFile::is_capture(head);
}

}  // namespace

bool PcapFeature::opens(const std::string& full) {
    if (!PcapTabs::is_pcap_path(full)) return false;
    if (is_remote(full)) return !str_lower(full).ends_with(".cap");
    return is_capture_here(full);  // (else it is opened as what it is)
}

bool PcapFeature::open(const std::string& full) {
    Tabs& t = made();
    t.own.searched = false;
    return layout_.view_tab_open(full, [&](Doc& d) { d.pcap = t.tabs.open(full, d.id); }) != nullptr;
}

void PcapFeature::open_ask() {
    const std::string root = workspace_.work_root();
    status_.ask_file("Open which packet capture (.pcap, .pcapng)", root.empty() ? std::string() : root + "/", [this](const std::string& p) {
        if (p.empty()) return;
        const std::string full = full_path(p);
        if (opens(full)) return void(docs_.open_file(full, true));
        // (Named otherwise: by its bytes.)
        if (!is_remote(full) && is_capture_here(full)) return void(open(full));
        status_.notify(full + " is not a packet capture (pcap or pcapng)", 1);
    });
}

// ---------------------------------------------------------------- the tabs

std::vector<PcapView*> PcapFeature::views() const {
    std::vector<PcapView*> out;
    layout_.each_tab([&](Doc& d, bool) {
        if (d.pcap) out.push_back(d.pcap.get());
    });
    return out;
}

PcapView* PcapFeature::front() {
    Doc* const d = docs_.front_doc();
    if (d && d->pcap) return made(), d->pcap.get();
    status_.notify("Open a packet capture first (a .pcap or .pcapng file)", 1);
    return nullptr;
}

void PcapFeature::filter() {
    if (PcapView* const v = front()) tabs_->tabs.filter_ask(*v);
}
void PcapFeature::every_packet() {
    if (PcapView* const v = front()) tabs_->tabs.filter(*v, "");
}
void PcapFeature::follow(bool hex) {
    if (PcapView* const v = front()) tabs_->tabs.follow(*v, hex);
}
void PcapFeature::times() {
    if (PcapView* const v = front()) tabs_->tabs.times(*v);
}
void PcapFeature::again() {
    if (PcapView* const v = front()) tabs_->own.searched = false, tabs_->tabs.again(*v);
}
void PcapFeature::go_ask() {
    if (!front()) return;
    tabs_->ask_text(docs_.front_id(), "Go to packet number", "", [this](PcapView& v, const std::string& typed) {
        u64 n = 0;
        const std::string_view t = str_trim(typed);
        if (t.empty()) return;
        const auto [end, bad] = std::from_chars(t.data(), t.data() + t.size(), n);
        if (bad != std::errc() || end != t.data() + t.size() || !n) return status_.notify("Not a packet's number: " + typed, 1);
        tabs_->tabs.go(v, n - 1);
    });
}

void PcapFeature::sync() {
    if (tabs_) tabs_->tabs.sync(views());
}

void PcapFeature::layout(FrameDesc& fd) {
    if (!tabs_) return;
    std::vector<PcapTabs::Placed> on_show;
    layout_.each_split([&](Pane*, Doc& d, int x, int y, int w, int h) {
        if (d.pcap) on_show.push_back({d.pcap.get(), x, y, w, h});
    });
    tabs_->tabs.layout(on_show, fd);
}

Doc* PcapFeature::hit(int px, int py) {
    Doc* found = nullptr;
    layout_.each_split([&](Pane*, Doc& d, int, int, int, int) {
        if (!found && d.pcap && PcapTabs::hit(*d.pcap, px, py)) found = &d;
    });
    return found;
}

bool PcapFeature::key(const SDL_KeyboardEvent& k) {
    if (!tabs_) return false;
    Doc* const d = docs_.front_doc();
    if (!d || input_.keys_taken_elsewhere()) return false;
    if (d->pcap) {
        if (!tabs_->tabs.key(*d->pcap, k)) return false;
        panels_.key_taken();
        status_.redraw();
        return true;
    }
    const auto s = std::ranges::find(tabs_->streams, d->id, &Tabs::Stream::tab);
    if (s == tabs_->streams.end() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    // (A line of no packet, the first or an empty one: the next line's.)
    const std::span<const u64> below = std::span(s->packet).subspan(std::min(static_cast<size_t>(std::max<i64>(0, panels_.tab_cursor_line(s->tab))), s->packet.size()));
    const auto next = std::ranges::find_if(below, [](u64 p) { return p != ~0ull; });
    const u64 packet = next == below.end() ? ~0ull : *next;
    if (k.key == SDLK_X) {
        panels_.key_taken();
        s->hex = !s->hex;
        // (The cursor stays at the packet it was on.)
        tabs_->fill(*s, 0);
        if (const auto at = std::ranges::find(s->packet, packet); packet != ~0ull && at != s->packet.end()) tabs_->fill(*s, at - s->packet.begin());
        return true;
    }
    if (k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) return false;
    panels_.key_taken();
    Doc* const capture = docs_.find_doc(s->capture);
    if (packet == ~0ull) return true;
    if (!capture || !capture->pcap) return status_.notify("Its capture's tab is closed", 1), true;
    tabs_->tabs.go(*capture->pcap, packet);
    layout_.tab_focus(capture->id);
    return true;
}

bool PcapFeature::wheel(const SDL_MouseWheelEvent& w) {
    if (!tabs_) return false;
    float mx = 0, my = 0;
    frame_.mouse_at(&mx, &my);
    Doc* const d = hit(static_cast<int>(mx), static_cast<int>(my));
    if (!d) return false;
    tabs_->tabs.wheel(*d->pcap, w, mx, my);
    return true;
}

// A click gives the tab the keyboard, and the tab the click.
bool PcapFeature::mouse_down(const SDL_MouseButtonEvent& b) {
    if (!tabs_) return false;
    const float px = b.x * frame_.density(), py = b.y * frame_.density();
    Doc* const d = hit(static_cast<int>(px), static_cast<int>(py));
    if (!d) return false;
    input_.keys_back(layout_.tab_split(d->id));
    status_.redraw();
    tabs_->tabs.mouse_down(*d->pcap, b, px, py);
    return true;
}

bool PcapFeature::time(const Doc& d, i64* ns) { return d.pcap && PcapTabs::time(*d.pcap, ns); }
bool PcapFeature::wall_clock(const Doc& d) { return d.pcap && PcapTabs::wall_clock(*d.pcap); }
void PcapFeature::go_time(Doc& d, i64 ns) {
    if (!d.pcap || !tabs_) return;
    tabs_->tabs.go_time(*d.pcap, ns);
    status_.redraw();
}

bool PcapFeature::busy() const { return tabs_ && tabs_->tabs.busy(views()); }

std::string PcapFeature::dump(std::string_view what) {
    Doc* const d = docs_.front_doc();
    return d && d->pcap && tabs_ ? tabs_->tabs.dump(*d->pcap, what) : "no capture in front";
}

}  // namespace blit
