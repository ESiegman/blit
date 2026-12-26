#include "kicadlink.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

#include "loopback.hpp"
#include "process.hpp"
#include "threadstart.hpp"

namespace blit {

// ---- the packets

namespace {

std::string unescaped(std::string s) {
    static constexpr std::pair<std::string_view, std::string_view> kEscapes[] = {{"{comma}", ","}, {"{dblquote}", "\""}, {"{slash}", "/"}, {"{backslash}", "\\"}, {"{brace}", "{"}};
    for (const auto& [from, to] : kEscapes)
        for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
    return s;
}

// The words between quotes after a key ("$PART:"), or up to the next space.
std::string after_key(std::string_view text, std::string_view key) {
    size_t at = text.find(key);
    if (at == std::string_view::npos) return {};
    at += key.size();
    while (at < text.size() && text[at] == ' ') ++at;
    if (at < text.size() && text[at] == '"') {
        const size_t end = text.find('"', at + 1);
        return std::string(text.substr(at + 1, end == std::string_view::npos ? end : end - at - 1));
    }
    return std::string(text.substr(at, text.find_first_of(" \r\n", at) - at));
}

}  // namespace

std::vector<std::string> kicad_packets(const BoardPick& pick, bool to_layout) {
    // (Quotes end the words there: a name with one cannot be said.)
    if ((pick.net + pick.part + pick.pin).find('"') != std::string::npos) return {};
    std::vector<std::string> out;
    if (pick.net.empty()) out.emplace_back(to_layout ? "$CLEAR\n" : "$NET: \" \"");  // (the schematic editor lets go of a net for one it has not)
    else out.push_back("$NET: \"" + pick.net + "\"");
    if (!pick.part.empty() && !to_layout) out.push_back("$PART: \"" + pick.part + "\"" + (pick.pin.empty() ? "" : " $PAD: \"" + pick.pin + "\""));
    return out;
}

std::optional<BoardPick> kicad_packet_read(std::string_view text) {
    BoardPick p;
    if (text.starts_with("$CLEAR")) return p;
    if (text.starts_with("$NET:")) {
        p.net = after_key(text, "$NET:");
        return p;
    }
    if (text.starts_with("$NETS:")) {
        p.net = after_key(text, "$NETS:");
        p.net = p.net.substr(0, p.net.find(','));
        return p;
    }
    if (text.starts_with("$SELECT:")) {
        // "$SELECT: 0,FR1,PU1/2": how, then each thing (or, first, the one it is about).
        text.remove_prefix(8);
        while (!text.empty()) {
            const size_t end = text.find_first_of(",\r\n");
            std::string_view w = text.substr(0, end);
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            while (w.starts_with(' ')) w.remove_prefix(1);
            if (w.size() < 2 || (w[0] != 'F' && w[0] != 'P')) continue;
            const std::string name(w.substr(1));
            const size_t slash = w[0] == 'P' ? name.find('/') : std::string::npos;
            p.part = unescaped(name.substr(0, slash));
            if (slash != std::string::npos) p.pin = unescaped(name.substr(slash + 1));
            return p;
        }
        return p;
    }
    for (const std::string_view key : {"$PART:", "$REF:"})
        if (text.find(key) != std::string_view::npos) {
            p.part = after_key(text, key);
            for (const std::string_view pad : {"$PAD:", "$PIN:"})
                if (p.pin.empty()) p.pin = after_key(text, pad);
            if (!p.part.empty()) return p;
        }
    return std::nullopt;
}

// ---- protobuf

namespace {

void varint(std::string* out, u64 v) {
    while (v >= 0x80) *out += static_cast<char>((v & 0x7F) | 0x80), v >>= 7;
    *out += static_cast<char>(v);
}
void field(std::string* out, u32 number, std::string_view bytes) {
    varint(out, (u64{number} << 3) | 2);
    varint(out, bytes.size());
    *out += bytes;
}
void field(std::string* out, u32 number, u64 value) {
    varint(out, u64{number} << 3);
    varint(out, value);
}

struct Field {
    u32 number = 0;
    u64 value = 0;           // a number's
    std::string_view bytes;  // a string's, a message's
};
// A message's fields, those that are numbers or bytes (what is cut short: up to there).
std::vector<Field> fields(std::string_view s) {
    std::vector<Field> out;
    size_t at = 0;
    auto number = [&](u64* v) {
        *v = 0;
        for (u32 shift = 0; at < s.size() && shift < 64; shift += 7) {
            const u8 b = static_cast<u8>(s[at++]);
            *v |= u64{b & 0x7Fu} << shift;
            if (!(b & 0x80)) return true;
        }
        return false;
    };
    while (at < s.size()) {
        u64 tag = 0, v = 0;
        if (!number(&tag)) break;
        Field f;
        f.number = static_cast<u32>(tag >> 3);
        switch (tag & 7) {
            case 0:
                if (!number(&f.value)) return out;
                break;
            case 1: at += 8; break;
            case 5: at += 4; break;
            case 2:
                if (!number(&v) || v > s.size() - at) return out;
                f.bytes = s.substr(at, v);
                at += v;
                break;
            default: return out;
        }
        if (at > s.size()) return out;
        out.push_back(f);
    }
    return out;
}
std::string_view bytes_of(std::string_view s, u32 number) {
    for (const Field& f : fields(s))
        if (f.number == number) return f.bytes;
    return {};
}

constexpr std::string_view kTypes = "type.googleapis.com/kiapi.common.commands.";
constexpr u64 kPcb = 3;  // (DOCTYPE_PCB)

}  // namespace

std::string kicad_api_request(std::string_view command, std::string_view message) {
    std::string header, any, out;
    field(&header, 2, "blit");  // client_name
    field(&any, 1, std::string(kTypes) + std::string(command));
    field(&any, 2, message);
    field(&out, 1, header);
    field(&out, 2, any);
    return out;
}

KicadApiReply kicad_api_reply(std::string_view bytes) {
    KicadApiReply r;
    for (const Field& f : fields(bytes)) {
        if (f.number == 2) {
            for (const Field& s : fields(f.bytes)) {
                if (s.number == 1) r.status = static_cast<int>(s.value);
                if (s.number == 2) r.error = s.bytes;
            }
        } else if (f.number == 3) {
            r.type = bytes_of(f.bytes, 1), r.value = bytes_of(f.bytes, 2);
            r.type = r.type.substr(r.type.rfind('.') + 1);
        }
    }
    r.ok = r.status == 1;
    return r;
}

std::string kicad_api_ask_boards() {
    std::string out;
    field(&out, 1, kPcb);
    return out;
}

std::vector<KicadApiDoc> kicad_api_boards(std::string_view value) {
    std::vector<KicadApiDoc> out;
    for (const Field& f : fields(value)) {
        if (f.number != 1) continue;
        KicadApiDoc d;
        d.raw = f.bytes;
        bool pcb = false;
        for (const Field& k : fields(f.bytes)) {
            if (k.number == 1) pcb = k.value == kPcb;
            if (k.number == 4) d.board = k.bytes;
            if (k.number == 5) d.project = bytes_of(k.bytes, 1), d.folder = bytes_of(k.bytes, 2);
        }
        while (d.folder.size() > 1 && d.folder.ends_with('/')) d.folder.pop_back();
        if (pcb) out.push_back(std::move(d));
    }
    return out;
}

std::string kicad_api_selection(const KicadApiDoc& doc, const std::vector<std::string>& ids) {
    std::string header, out;
    field(&header, 1, doc.raw);
    field(&out, 1, header);
    for (const std::string& id : ids) {
        std::string kiid;
        field(&kiid, 1, id);
        field(&out, 2, kiid);
    }
    return out;
}

std::vector<std::string> kicad_api_selected(std::string_view value) {
    std::vector<std::string> out;
    for (const Field& f : fields(value)) {
        if (f.number != 1) continue;
        // (Any item, in its Any: each kind's first field is its id.)
        if (const std::string_view id = bytes_of(bytes_of(bytes_of(f.bytes, 2), 1), 1); !id.empty()) out.emplace_back(id);
    }
    std::ranges::sort(out);
    return out;
}

// ---- nng (its wire protocol: SP over a stream, "ipc")

std::string nng_hello(u16 protocol) { return {'\0', 'S', 'P', '\0', static_cast<char>(protocol >> 8), static_cast<char>(protocol & 0xFF), '\0', '\0'}; }

std::string nng_request(u32 id, std::string_view body) {
    id |= 0x80000000u;  // (the last of the ids it is handed on by)
    std::string out(1, '\1');
    const u64 n = body.size() + 4;
    for (int shift = 56; shift >= 0; shift -= 8) out += static_cast<char>((n >> shift) & 0xFF);
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>((id >> shift) & 0xFF);
    out += body;
    return out;
}

u64 nng_length(std::string_view head) {
    if (head.size() < kNngHead || head[0] != '\1') return 0;
    u64 n = 0;
    for (size_t i = 1; i < kNngHead; ++i) n = (n << 8) | static_cast<u8>(head[i]);
    return n;
}

// ---- the link

namespace {

using Clock = std::chrono::steady_clock;
constexpr u64 kMostReply = 64u << 20;

// A descriptor, closed with it.
struct Fd {
    int fd = -1;
    explicit Fd(int f = -1) : fd(f) {}
    ~Fd() { reset(); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    void reset(int f = -1) {
        if (fd >= 0) ::close(fd);
        fd = f;
    }
};

bool wait_for(int fd, short what, int ms) {
    pollfd p{fd, what, 0};
    return ::poll(&p, 1, ms) > 0;
}

bool send_all(int fd, std::string_view s, int ms) {
#ifdef MSG_NOSIGNAL
    constexpr int kFlags = MSG_NOSIGNAL;
#else
    constexpr int kFlags = 0;  // (SO_NOSIGPIPE is set where the socket is made)
#endif
    while (!s.empty()) {
        const ssize_t n = ::send(fd, s.data(), s.size(), kFlags);
        if (n > 0) s.remove_prefix(static_cast<size_t>(n));
        else if ((errno != EAGAIN && errno != EINTR) || !wait_for(fd, POLLOUT, ms)) return false;
    }
    return true;
}
bool read_exact(int fd, size_t n, std::string* out, int ms) {
    out->clear();
    while (out->size() < n) {
        char b[16384];
        const ssize_t got = ::recv(fd, b, std::min(sizeof b, n - out->size()), 0);
        if (got > 0) out->append(b, static_cast<size_t>(got));
        else if (got == 0 || (errno != EAGAIN && errno != EINTR) || !wait_for(fd, POLLIN, ms)) return false;
    }
    return true;
}

int unix_dial(const std::string& path) {
    sockaddr_un a{};
    if (path.size() >= sizeof a.sun_path) return -1;
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    const int on = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0) {
        ::close(fd);
        return -1;
    }
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    return fd;
}

struct Chosen {
    BoardPick pick;
    std::vector<std::string> ids;
};

// A way KiCad is reached: looked at in turn by the link's thread.
struct Way {
    std::function<void(KicadEvent)> tell;
    std::string state;  // what it is linked to, in words ("" nothing)
    Way() = default;
    virtual ~Way() = default;
    Way(const Way&) = delete;
    Way& operator=(const Way&) = delete;
    virtual void look() = 0;                  // now and then: whether it is there, what is chosen there
    virtual void choose(const Chosen& c) = 0;
    virtual int listens() const { return -1; }  // a descriptor to wait for
    virtual void ready() {}                     // (it has something)
};

// The editors' ports. (An editor that is told what to choose tells the other
// editor so in its turn: what it says just after is not a choice made there.
// And the layout editor's own choices come better through its API.)
constexpr auto kEcho = std::chrono::milliseconds(700);

// One is taken here while the editor whose it is does
// not run and the other does: that one's packets then come to blit.
struct PortsWay : Way {
    const KicadLinkOptions& o;
    Fd heard;
    bool layout = false, schematic = false;  // running
    int listening = 0;                       // the port taken here
    Clock::time_point quiet{};               // (an echo until then)
    std::function<bool()> api = [] { return false; };  // the layout editor's API is linked
    explicit PortsWay(const KicadLinkOptions& opt) : o(opt) {}

    // Whether a program has a port (asked by taking it, so that KiCad is not connected to for nothing).
    static bool taken(u16 port) {
        std::string why;
        u16 bound = 0;
        const Fd f(loopback_listen(port, &bound, &why));
        return f.fd < 0;
    }
    void look() override {
        layout = listening != o.layout_port && taken(o.layout_port);
        schematic = listening != o.schematic_port && taken(o.schematic_port);
        // (The one listened on is that of the editor not there, and only while the other is.)
        const int want = layout == schematic ? 0 : schematic ? o.layout_port : o.schematic_port;
        if (want != listening) {
            heard.reset();
            listening = 0;
            std::string why;
            u16 bound = 0;
            if (want) heard.reset(loopback_listen(static_cast<u16>(want), &bound, &why));
            if (heard.fd >= 0) listening = want;
        }
        const bool with_api = api();  // (which says itself that it is linked)
        state = layout && schematic && !with_api ? "KiCad's schematic and layout editors, which hear blit but tell only each other"
                : schematic                      ? "KiCad's schematic editor"
                : layout && !with_api            ? "KiCad's layout editor"
                                                 : "";
    }
    static void send(u16 port, const std::string& packet) {
        std::string why;
        LoopbackEnd end;
        end.port = port;
        const LoopbackConn c = loopback_dial_tcp(end, &why, 500);
        const Fd f(c.in);
        if (f.fd >= 0) (void)send_all(f.fd, packet, 500);
    }
    void choose(const Chosen& c) override {
        look();
        for (const std::string& p : kicad_packets(c.pick, true))
            if (layout) send(o.layout_port, p);
        for (const std::string& p : kicad_packets(c.pick, false))
            if (schematic) send(o.schematic_port, p);
        quiet = Clock::now() + kEcho;
    }
    int listens() const override { return heard.fd; }
    void ready() override {
        const Fd in(::accept(heard.fd, nullptr, nullptr));
        if (in.fd < 0) return;
        ::fcntl(in.fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(in.fd, F_SETFL, ::fcntl(in.fd, F_GETFL) | O_NONBLOCK);
        std::string text;
        for (char b[4096]; text.size() < 65536 && wait_for(in.fd, POLLIN, 300);) {
            const ssize_t n = ::recv(in.fd, b, sizeof b, 0);
            if (n <= 0) break;
            text.append(b, static_cast<size_t>(n));
        }
        if (Clock::now() < quiet || (listening == o.schematic_port && api())) return;
        if (const auto p = kicad_packet_read(text)) {
            KicadEvent e;
            e.kind = KicadEvent::kPick, e.pick = *p;
            tell(std::move(e));
        }
    }
};

// Where a KiCad's API may be now.
std::vector<std::string> api_sockets() {
    if (const char* p = std::getenv("KICAD_API_SOCKET"); p && *p) {
        std::string s = p;
        if (s.starts_with("ipc://")) s.erase(0, 6);
        return {s};
    }
    const char *home = std::getenv("HOME"), *tmp = std::getenv("TMPDIR");
    std::vector<std::string> dirs, out;
    if (tmp && *tmp) dirs.push_back(std::string(tmp) + "/kicad");
    dirs.emplace_back("/tmp/kicad");
    if (home && *home) dirs.push_back(std::string(home) + "/.var/app/org.kicad.KiCad/cache/tmp/kicad");
    for (const std::string& d : dirs) {
        // (The first KiCad's is api.sock; another at the same time has its process's number in it.)
        std::vector<std::string> found;
        std::error_code e;
        for (std::filesystem::directory_iterator it(d, e), end; !e && it != end; it.increment(e)) {
            const std::string n = it->path().filename().string();
            if (n.starts_with("api") && n.ends_with(".sock")) found.push_back(d + "/" + n);
        }
        std::ranges::sort(found, {}, [](const std::string& f) { return std::pair(!f.ends_with("/api.sock"), f); });
        for (std::string& f : found)
            if (std::ranges::find(out, f) == out.end()) out.push_back(std::move(f));
    }
    return out;
}

struct ApiWay : Way {
    const KicadLinkOptions& o;
    Fd at;
    KicadApiDoc doc;
    u32 id = 0;
    Clock::time_point again{};  // (not looked for before)
    std::vector<std::string> last;  // selected there when it was last asked
    explicit ApiWay(const KicadLinkOptions& opt) : o(opt) {}

    bool ask(std::string_view command, std::string_view message, KicadApiReply* r) {
        std::string head, body;
        if (!send_all(at.fd, nng_request(++id, kicad_api_request(command, message)), 1000)) return false;
        if (!read_exact(at.fd, kNngHead, &head, 3000)) return false;
        const u64 n = nng_length(head);
        if (n < 4 || n > kMostReply || !read_exact(at.fd, static_cast<size_t>(n), &body, 3000)) return false;
        *r = kicad_api_reply(std::string_view(body).substr(4));
        return true;
    }
    void lost() {
        at.reset();
        state.clear();
        last.clear();
        again = Clock::now() + std::chrono::seconds(1);
    }
    bool ours(const KicadApiDoc& d) const {
        if (o.board.empty()) return true;
        std::error_code e;
        const std::string there = d.folder.empty() ? d.board : d.folder + "/" + d.board;
        return there == o.board || std::filesystem::equivalent(there, o.board, e);
    }
    void find() {
        std::string other;
        for (const std::string& path : api_sockets()) {
            struct stat st{};
            if (::stat(path.c_str(), &st) != 0 || !S_ISSOCK(st.st_mode)) continue;
            at.reset(unix_dial(path));
            std::string hello;
            KicadApiReply r;
            if (at.fd < 0 || !send_all(at.fd, nng_hello(0x30), 500) || !read_exact(at.fd, 8, &hello, 1000) || hello != nng_hello(0x31)) continue;
            if (!ask("GetOpenDocuments", kicad_api_ask_boards(), &r) || !r.ok) continue;
            for (KicadApiDoc& d : kicad_api_boards(r.value)) {
                if (!ours(d)) {
                    other = d.board;
                    continue;
                }
                doc = std::move(d);
                state = "KiCad's layout editor (its API)";
                if (ask("GetSelection", kicad_api_selection(doc, {}), &r) && r.ok) last = kicad_api_selected(r.value);
                return;
            }
        }
        lost();
        if (!other.empty()) state = "a KiCad with another board open (" + other + ")";
    }
    void look() override {
        if (at.fd < 0) {
            if (Clock::now() >= again) find();
            return;
        }
        KicadApiReply r;
        if (!ask("GetSelection", kicad_api_selection(doc, {}), &r)) return lost();
        if (!r.ok) {
            // (Busy: asked again later. Anything else: its board is closed, or another is open.)
            if (r.status != 4 && r.status != 7) lost();
            return;
        }
        std::vector<std::string> now = kicad_api_selected(r.value);
        if (now == last) return;
        last = now;
        KicadEvent e;
        e.kind = KicadEvent::kIds, e.ids = std::move(now);
        tell(std::move(e));
    }
    void choose(const Chosen& c) override {
        if (at.fd < 0) return;
        KicadApiReply r;
        if (!ask("ClearSelection", kicad_api_selection(doc, {}), &r)) return lost();
        if (!c.ids.empty() && !ask("AddToSelection", kicad_api_selection(doc, c.ids), &r)) return lost();
        // (What it now has is what was chosen here: not told back.)
        if (!ask("GetSelection", kicad_api_selection(doc, {}), &r)) return lost();
        if (r.ok) last = kicad_api_selected(r.value);
    }
};

}  // namespace

KicadLinkOptions kicad_link_options(const std::string& board) {
    KicadLinkOptions o;
    o.board = board;
    if (const char* p = std::getenv("BLIT_KICAD_PORTS"); p && *p) {
        const std::string s = p;
        o.layout_port = static_cast<u16>(std::atoi(s.c_str()));
        o.schematic_port = static_cast<u16>(std::atoi(s.substr(s.find(',') + 1).c_str()));
    }
    return o;
}

struct KicadLink::Impl {
    KicadLinkOptions o;
    std::function<void()> told;
    mutable std::mutex mu;
    std::vector<KicadEvent> events;   // (mu)
    std::optional<Chosen> chosen;     // (mu) to be sent: the last one only
    std::string words;                // (mu)
    int wake[2] = {-1, -1};
    std::jthread thread;  // (last: stopped first)

    void event(KicadEvent e) {
        {
            const std::lock_guard l(mu);
            events.push_back(std::move(e));
        }
        told();
    }
    void run(const std::stop_token& stop) {
        std::vector<std::unique_ptr<Way>> ways;
        auto ports = std::make_unique<PortsWay>(o);
        auto api = std::make_unique<ApiWay>(o);
        ports->api = [a = api.get()] { return a->at.fd >= 0; };
        ways.push_back(std::move(api));
        ways.push_back(std::move(ports));
        for (const auto& w : ways) w->tell = [this](KicadEvent e) { event(std::move(e)); };
        bool first = true;
        auto next = Clock::now();
        while (!stop.stop_requested()) {
            std::optional<Chosen> send;
            {
                const std::lock_guard l(mu);
                send.swap(chosen);
            }
            if (Clock::now() >= next) {
                for (const auto& w : ways) w->look();
                next = Clock::now() + std::chrono::milliseconds(o.every_ms);
            }
            // (The API first: the layout editor's echo of it comes within the ports' quiet.)
            if (send)
                for (const auto& w : ways) w->choose(*send);
            std::string now;
            for (const auto& w : ways)
                if (!w->state.empty()) now += (now.empty() ? "" : " and ") + w->state;
            bool changed = false;
            {
                const std::lock_guard l(mu);
                changed = first || now != words;
                words = now;
            }
            if (changed) {
                KicadEvent e;
                e.words = now;
                event(std::move(e));
            }
            first = false;
            std::vector<pollfd> p{{wake[0], POLLIN, 0}};
            for (const auto& w : ways) p.push_back({w->listens(), POLLIN, 0});  // (-1: passed over)
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(next - Clock::now()).count();
            if (::poll(p.data(), static_cast<nfds_t>(p.size()), static_cast<int>(std::clamp<i64>(left, 0, 1000))) <= 0) continue;
            if (p[0].revents)
                for (char b[64]; ::read(wake[0], b, sizeof b) > 0;) {}
            for (size_t i = 0; i < ways.size(); ++i)
                if (p[i + 1].revents) ways[i]->ready();
        }
    }
};

KicadLink::KicadLink(KicadLinkOptions o, std::function<void()> told) : impl_(std::make_unique<Impl>()) {
    impl_->o = std::move(o), impl_->told = std::move(told);
    if (pipe_cloexec(impl_->wake))
        for (const int fd : impl_->wake) ::fcntl(fd, F_SETFL, O_NONBLOCK);
    impl_->thread = jthread_start([i = impl_.get()](const std::stop_token& stop) { i->run(stop); });
}

KicadLink::~KicadLink() {
    impl_->thread.request_stop();
    (void)!::write(impl_->wake[1], "x", 1);
    impl_->thread.join();
    for (const int fd : impl_->wake)
        if (fd >= 0) ::close(fd);
}

void KicadLink::choose(const BoardPick& pick, std::vector<std::string> ids) {
    {
        const std::lock_guard l(impl_->mu);
        impl_->chosen = Chosen{pick, std::move(ids)};
    }
    (void)!::write(impl_->wake[1], "x", 1);
}

std::vector<KicadEvent> KicadLink::take() {
    const std::lock_guard l(impl_->mu);
    return std::exchange(impl_->events, {});
}

std::string KicadLink::words() const {
    const std::lock_guard l(impl_->mu);
    return impl_->words;
}

}  // namespace blit
