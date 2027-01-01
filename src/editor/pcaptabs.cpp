// The packet capture tabs (pcaptabs.hpp): a capture read on a worker of its
// tab's own, its packets filtered on another and a conversation followed on
// a third; the packets on show drawn as cells, the chosen one's fields and
// bytes under them. What the workers find is shared with the view
// (PcapShared) and wakes the main loop, and sync() takes it.
#include "pcaptabs.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <thread>

#include "config.hpp"
#include "fnv.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "pcapfields.hpp"
#include "pcapfile.hpp"
#include "pcapfilter.hpp"
#include "pcapstream.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kRemoteMost = 256ull << 20;   // (a capture on another machine is fetched whole up to this)
constexpr u64 kStreamMost = 16ull << 20;    // (bytes of a conversation shown)
constexpr u32 kInkNumber = kInkValueNumber, kInkProtocol = kInkValueType;
constexpr u32 kTimeCols = 14, kProtocolCols = 9, kLengthCols = 6;
constexpr i64 kFirstWallClock = 946'684'800'000'000'000;  // 2000: a capture from before is of a device that counts from its start

std::string commas(u64 n) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3; i -= 3) s.insert(i - 3, ",");
    return s;
}
std::string packets_said(u64 n) { return commas(n) + (n == 1 ? " packet" : " packets"); }

std::string fit(std::string_view s, u32 n) {
    if (width_of(s) <= n) return std::string(s);
    std::string out;
    u32 w = 0;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        const u32 cw = width_of(s.substr(i, d.len));
        if (w + cw + 1 > n) break;
        out += s.substr(i, d.len), w += cw, i += d.len;
    }
    return n ? out + "\xE2\x80\xA6" : out;
}

std::string clock_time(i64 ns, bool date, bool fine) {
    i64 s = ns / 1'000'000'000, part = ns % 1'000'000'000;
    if (part < 0) part += 1'000'000'000, --s;
    const time_t t = static_cast<time_t>(s);
    struct tm tm{};
    ::localtime_r(&t, &tm);
    char d[64], out[96];
    std::strftime(d, sizeof d, date ? "%Y-%m-%d %H:%M:%S" : "%H:%M:%S", &tm);
    std::snprintf(out, sizeof out, "%s.%0*d", d, fine ? 9 : 6, static_cast<int>(part / (fine ? 1 : 1000)));
    return out;
}

struct PcapShared {
    std::mutex mu;
    std::condition_variable_any more;    // packets found, or no more to come
    std::shared_ptr<PcapFile> file;      // once it is open
    std::string why;                     // or why it is not
    bool reading = false, changed = false;
    u64 fetched = 0;
    // The filter's: which run it is, what has passed since last taken.
    u64 run = 0, looked = 0;
    bool filtering = false;
    std::string filter_why;
    std::vector<u32> passed;
    // The conversation's.
    bool following = false, hex = false;
    std::shared_ptr<PcapStream> stream;
    std::string stream_why;
};

struct TreeRow {
    u8 depth = 0;
    bool opens = false, open = false;
    u32 at = 0, len = 0;
    std::string text, id, filter;  // (id: the row's own, to be found again in another packet)
    bool wrong = false;
};

}  // namespace

struct PcapView {
    u64 doc = 0;
    std::string path, name;
    std::shared_ptr<PcapShared> sh = std::make_shared<PcapShared>();
    std::shared_ptr<PcapFile> file;
    std::string error;
    PcapWindow window{256 << 10};
    i64 start = 0;  // the first packet's time
    bool started = false;

    // The filter: as typed, the packets that pass, in order.
    std::string filter;
    bool filtered = false;
    std::vector<u32> hits;
    i64 keep = -1;  // the packet the cursor was on, to be found among them

    enum Part : u8 { kRows, kTree, kBytes } part = kRows;
    enum Times : u8 { kSinceFirst, kSinceShown, kClock } times = kSinceFirst;
    bool fine = false;  // its times are to the nanosecond (one has been seen that needs it)
    u32 time_w = kTimeCols;  // the time column: as wide as the longest shown
    bool ends = false;       // (a packet with addresses has been shown)
    u64 row = 0, top = 0;
    WheelRows wheel;
    std::string count;
    bool g = false;
    std::string message;
    bool message_bad = false;
    std::string clip;

    // The packet chosen, read.
    i64 detail_of = -1;
    std::string bytes;
    PcapPacket packet;  // (its bytes: `bytes`)
    PcapLayers layers;
    PcapOwn own;
    std::map<std::string, bool, std::less<>> opened;  // the rows opened and closed by hand
    std::vector<TreeRow> tree;
    std::string tree_id;  // the row chosen
    u32 tree_row = 0, tree_top = 0;
    u32 byte = 0, bytes_top = 0;

    // As last laid out.
    int x = 0, y = 0, w = 0, h = 0, pad_x = 0, pad_y = 0;
    u32 cols = 0, rows = 0, table_rows = 1, detail_at = 0, detail_rows = 0, split = 0, across = 16;
    u32 src_w = 15, dst_w = 15;
    u64 gen = 0, key = 0;
    TextBox box;
    float palette[32][4] = {};

    // (Last: stopped and waited for before what they use goes.)
    std::jthread reader, filterer, follower;

    u64 shown() const { return filtered ? hits.size() : file ? file->count() : 0; }
    u64 packet_at(u64 r) const { return filtered ? hits[static_cast<size_t>(r)] : r; }
    i64 chosen() const { return row < shown() ? static_cast<i64>(packet_at(row)) : -1; }
    bool tree_there() const { return detail_rows && (split || part != kBytes); }
    bool bytes_there() const { return detail_rows && (split || part == kBytes); }
};

struct PcapTabs::Impl {
    explicit Impl(Host& h) : host(h) {}
    Host& host;

    void say(PcapView& v, std::string text, bool bad = false) { v.message = std::move(text), v.message_bad = bad, ++v.gen; }

    void stop(std::jthread& t) {
        t.request_stop();
        t = {};  // (waits for it: it looks for the stop often)
    }

    void read(PcapView& v) {
        stop(v.follower), stop(v.filterer), stop(v.reader);
        v.sh = std::make_shared<PcapShared>();
        v.sh->reading = true;
        v.reader = jthread_start([sh = v.sh, path = v.path](std::stop_token stop) {
            std::string why;
            std::shared_ptr<PcapFile> f;
            if (is_remote(path)) {
                std::string bytes;
                const auto progress = [&](u64 done, u64) {
                    const std::lock_guard lock(sh->mu);
                    sh->fetched = done;
                };
                if (fs_read_range(path, 0, ~0ull, kRemoteMost, &bytes, &why, stop, progress)) f = PcapFile::from_bytes(std::move(bytes), &why);
                else if (why.starts_with("the file is too big")) why = "a capture larger than 256 MB on another machine is not fetched: copy it here first";
            } else {
                f = PcapFile::open(path, &why);
            }
            const auto told = [&] {
                {
                    const std::lock_guard lock(sh->mu);
                    sh->changed = true;
                }
                sh->more.notify_all();
                post_wake(Wake::kPcap);
            };
            {
                const std::lock_guard lock(sh->mu);
                sh->file = f, sh->why = f ? std::string() : why;
            }
            if (f) (void)f->index(stop, told);
            {
                const std::lock_guard lock(sh->mu);
                sh->reading = false;
            }
            told();
        });
        ++v.gen;
    }

    // Packets [from, …) as they are found, each to `each` until there are no
    // more, or it says to stop.
    static void every(const PcapFile& f, PcapShared& sh, const std::stop_token& stop, const std::function<bool(u64)>& each) {
        for (u64 i = 0;; ++i) {
            if (i % 256 == 0 && stop.stop_requested()) return;
            if (i >= f.count() && !f.indexed()) {
                std::unique_lock lock(sh.mu);
                if (!sh.more.wait(lock, stop, [&] { return f.count() > i || !sh.reading; })) return;
            }
            if (i >= f.count() || !each(i)) return;
        }
    }
    static void whole(const PcapFile& f, PcapShared& sh, const std::stop_token& stop) {
        std::unique_lock lock(sh.mu);
        (void)sh.more.wait(lock, stop, [&] { return f.indexed() || !sh.reading; });
    }

    // What the packets shown are to have, asked.
    void filter_ask(PcapView& v, const std::string& typed) {
        host.ask_text(v.doc, "Filter the packets (tcp.port == 443, ip.addr == 10.0.0.0/8 && udp, stream == 12; nothing: all of them)", typed,
                      [this](PcapView& t, const std::string& s) {
                          std::string why = filter(t, s);
                          host.redraw();
                          return why;
                      });
    }

    // (Why it is no filter, and nothing done; "": done.)
    std::string filter(PcapView& v, const std::string& typed) {
        const std::string t(str_trim(typed));
        std::string why;
        std::shared_ptr<PcapFilter> f;
        if (!t.empty()) {
            f = PcapFilter::read(t, &why);
            if (!f) return why;
        }
        const i64 was = v.chosen();
        stop(v.filterer);
        {
            const std::lock_guard lock(v.sh->mu);
            ++v.sh->run;
            v.sh->passed.clear(), v.sh->filter_why.clear();
            v.sh->filtering = f != nullptr;
            v.sh->looked = 0;
        }
        v.filter = t, v.filtered = f != nullptr;
        v.hits.clear();
        v.message.clear();
        if (was >= 0) v.keep = was;
        if (!f) {
            v.row = v.keep >= 0 ? static_cast<u64>(v.keep) : 0;
            v.keep = -1;
            show_row(v, true);
        } else {
            v.row = v.top = 0;
            if (v.file) run_filter(v, std::move(f));
        }
        ++v.gen;
        return {};
    }

    void run_filter(PcapView& v, std::shared_ptr<PcapFilter> f) {
        v.filterer = jthread_start([sh = v.sh, file = v.file, f = std::move(f)](std::stop_token stop) {
            std::string why;
            if (f->follows()) whole(*file, *sh, stop);
            if (f->ready(*file, stop, &why)) {
                PcapWindow w(4 << 20);
                PcapPacket p;
                PcapLayers l;
                i64 start = 0;
                std::vector<u32> some;
                u64 told = now_ns();
                const auto tell = [&](u64 looked) {
                    {
                        const std::lock_guard lock(sh->mu);
                        sh->passed.insert(sh->passed.end(), some.begin(), some.end());
                        sh->looked = looked;
                    }
                    some.clear();
                    told = now_ns();
                    post_wake(Wake::kPcap);
                };
                u64 looked = 0;
                every(*file, *sh, stop, [&](u64 i) {
                    if (!i && file->packet(0, w, &p)) start = p.ns;
                    looked = i;
                    if (i > f->last()) return false;
                    if (i % 1024 == 0 && now_ns() - told > 50'000'000) tell(i);
                    if (i < f->first() || !file->packet(i, w, &p)) return true;
                    pcap_dissect(p.link, p.bytes, p.len, f->checks(), &l);
                    if (f->pass(i, p, l, start)) some.push_back(static_cast<u32>(i));
                    return true;
                });
                if (!stop.stop_requested()) tell(looked);
            }
            {
                const std::lock_guard lock(sh->mu);
                if (stop.stop_requested()) return;
                sh->filtering = false, sh->filter_why = why;
            }
            post_wake(Wake::kPcap);
        });
    }

    void follow(PcapView& v, bool hex) {
        const i64 at = v.chosen();
        if (at < 0) return;
        detail(v);
        if (!pcap_ends(v.layers, v.bytes).protocol) return say(v, "Packet " + commas(static_cast<u64>(at) + 1) + " is of no TCP or UDP conversation", true);
        stop(v.follower);
        {
            const std::lock_guard lock(v.sh->mu);
            v.sh->following = true, v.sh->hex = hex, v.sh->stream = nullptr, v.sh->stream_why.clear();
        }
        v.message.clear();
        v.follower = jthread_start([sh = v.sh, file = v.file, at](std::stop_token stop) {
            whole(*file, *sh, stop);
            auto s = std::make_shared<PcapStream>();
            std::string why;
            const bool ok = pcap_follow(*file, static_cast<u64>(at), kStreamMost, stop, s.get(), &why);
            {
                const std::lock_guard lock(sh->mu);
                sh->following = false;
                if (stop.stop_requested()) return;
                if (ok) sh->stream = std::move(s);
                sh->stream_why = why;
            }
            post_wake(Wake::kPcap);
        });
        ++v.gen;
    }

    void show_row(PcapView& v, bool middle = false) {
        const u64 n = v.shown(), page = std::max<u32>(1, v.table_rows);
        v.row = n ? std::min(v.row, n - 1) : 0;
        if (middle && (v.row < v.top || v.row >= v.top + page)) v.top = v.row > page / 2 ? v.row - page / 2 : 0;
        if (v.row < v.top) v.top = v.row;
        if (v.row >= v.top + page) v.top = v.row - page + 1;
        v.top = std::min(v.top, n > page ? n - page : 0);
    }

    // The packet chosen, read whole, its checksums worked out, and its tree.
    void detail(PcapView& v) {
        const i64 at = v.chosen();
        if (at == v.detail_of) return;
        v.detail_of = at;
        v.bytes.clear(), v.layers = {}, v.own = {}, v.packet = {};
        if (at >= 0 && v.file->packet(static_cast<u64>(at), v.window, &v.packet)) {
            v.bytes = v.packet.bytes;
            v.packet.bytes = v.bytes;
            v.fine = v.fine || (v.packet.timed && v.packet.ns % 1000);
            pcap_dissect(v.packet.link, v.bytes, v.packet.len, true, &v.layers);
            if (v.layers.payload_len) v.own = host.own_packet(data_of(v.layers, v.bytes));
        }
        tree(v);
        v.byte = std::min<u32>(v.tree.empty() ? 0 : v.tree[v.tree_row].at, v.bytes.empty() ? 0 : static_cast<u32>(v.bytes.size() - 1));
        v.bytes_top = 0;
        show_byte(v);
    }

    static PcapData data_of(const PcapLayers& l, std::string_view bytes) {
        static const u16 id = pcap_fields_named("can.id").front(), extended = pcap_fields_named("can.extended").front();
        PcapData d;
        d.bytes = bytes.substr(l.payload, l.payload_len), d.sport = l.sport, d.dport = l.dport;
        for (const PcapField& f : l.fields) {
            if (f.def == id) d.can = true, d.id = static_cast<u32>(f.num);
            if (f.def == extended) d.extended = f.num != 0;
        }
        return d;
    }

    static bool is_open(const PcapView& v, const std::string& id, bool by_itself) {
        const auto it = v.opened.find(id);
        return it == v.opened.end() ? by_itself : it->second;
    }

    void tree(PcapView& v) {
        v.tree.clear();
        if (v.detail_of < 0) return v.tree_row = v.tree_top = 0, void();
        const PcapPacket& p = v.packet;
        const auto row = [&](TreeRow r) { v.tree.push_back(std::move(r)); };
        // The packet itself.
        {
            TreeRow r;
            r.id = "frame", r.opens = true, r.open = is_open(v, r.id, false), r.len = static_cast<u32>(v.bytes.size());
            const u64 number = static_cast<u64>(v.detail_of) + 1;
            r.text = "Packet " + commas(number) + ", " + commas(p.len) + (p.len == 1 ? " byte" : " bytes") + (p.bytes.size() < p.len ? ", " + commas(p.bytes.size()) + " of them captured" : "");
            r.filter = "frame.number == " + std::to_string(number);
            const bool open = r.open;
            row(std::move(r));
            if (open) {
                const std::vector<PcapInterface> all = v.file->interfaces();
                const std::string name = p.interface < all.size() ? all[p.interface].name : std::string(), link = pcap_link_name(p.link);
                const u32 len = static_cast<u32>(v.bytes.size());
                if (p.timed) {
                    row({1, false, false, 0, len, "Captured: " + clock_time(p.ns, true, v.fine), "frame.when", {}, false});
                    row({1, false, false, 0, len, "Since the first: " + pcap_seconds(p.ns - v.start, v.fine) + " s", "frame.time", "frame.time_relative == " + pcap_seconds(p.ns - v.start, true), false});
                }
                row({1, false, false, 0, len, "Interface: " + (name.empty() ? std::to_string(p.interface) : name) + ", " + (link.empty() ? "link type " + std::to_string(p.link) : link), "frame.interface",
                     "frame.interface_id == " + std::to_string(p.interface), false});
            }
        }
        if (!p.comment.empty()) row({0, false, false, 0, 0, "Comment: " + p.comment, "frame.comment", {}, false});
        const std::span<const PcapFieldDef> defs = pcap_field_defs();
        const std::vector<PcapField>& fields = v.layers.fields;
        std::map<std::string, int, std::less<>> seen;
        int shut = 256;  // (under a closed row: those deeper than it are left out)
        for (size_t i = 0; i < fields.size(); ++i) {
            const PcapField& f = fields[i];
            const int nth = seen[defs[f.def].id]++;  // (counted though it is not shown, so that a row's id is the same whatever is open)
            if (f.depth > shut) continue;
            shut = 256;
            TreeRow r;
            r.depth = f.depth, r.at = f.at, r.len = f.len;
            r.id = defs[f.def].id;
            if (nth) r.id += "#" + std::to_string(nth);
            r.opens = i + 1 < fields.size() && fields[i + 1].depth > f.depth;
            r.wrong = f.verdict == PcapField::kWrong || f.def == pcap_checksum_wrong();
            r.open = r.opens && is_open(v, r.id, f.verdict == PcapField::kWrong || (!f.depth && f.def == v.layers.inner));
            if (r.opens && !r.open) {
                shut = f.depth;
                for (size_t k = i + 1; k < fields.size() && fields[k].depth > f.depth; ++k) r.wrong = r.wrong || fields[k].verdict == PcapField::kWrong;
            }
            r.text = pcap_field_text(f, v.layers, v.bytes);
            r.filter = pcap_field_filter(f, v.bytes);
            row(std::move(r));
        }
        if (!v.own.name.empty()) {
            TreeRow r;
            r.id = "own", r.opens = true, r.open = is_open(v, r.id, true), r.at = v.layers.payload, r.len = v.layers.payload_len;
            r.text = v.own.name + ", as " + v.own.from + " describes it";
            const bool open = r.open;
            row(std::move(r));
            if (open)
                for (size_t i = 0; i < v.own.fields.size(); ++i) {
                    const PcapOwnField& f = v.own.fields[i];
                    row({1, false, false, v.layers.payload + f.at, f.len, f.text, "own." + std::to_string(i), {}, false});
                }
        }
        // The row chosen in the packet before, or its header, else the innermost header.
        const auto find = [&](std::string_view id) { return std::ranges::find(v.tree, id, &TreeRow::id); };
        auto at = find(v.tree_id);
        if (at == v.tree.end() && !fields.empty()) at = find(defs[v.layers.inner].id);
        v.tree_row = at == v.tree.end() ? 0 : static_cast<u32>(at - v.tree.begin());
        show_tree(v);
    }

    static void show_tree(PcapView& v) {
        const u32 n = static_cast<u32>(v.tree.size()), page = std::max<u32>(1, v.detail_rows);
        v.tree_row = n ? std::min(v.tree_row, n - 1) : 0;
        // (Its own fields on show with it, where there is room.)
        u32 last = v.tree_row;
        if (n && v.tree[v.tree_row].open)
            while (last + 1 < n && v.tree[last + 1].depth > v.tree[v.tree_row].depth) ++last;
        if (last >= v.tree_top + page) v.tree_top = last - page + 1;
        if (v.tree_row < v.tree_top) v.tree_top = v.tree_row;
        v.tree_top = std::min(v.tree_top, n > page ? n - page : 0);
    }
    static void show_byte(PcapView& v) {
        const u32 r = v.byte / v.across, page = std::max<u32>(1, v.detail_rows);
        if (r < v.bytes_top) v.bytes_top = r;
        if (r >= v.bytes_top + page) v.bytes_top = r - page + 1;
    }

    // The tree's row chosen: its bytes with it.
    void tree_go(PcapView& v, i64 to) {
        if (v.tree.empty()) return;
        v.tree_row = static_cast<u32>(std::clamp<i64>(to, 0, static_cast<i64>(v.tree.size()) - 1));
        v.tree_id = v.tree[v.tree_row].id;
        show_tree(v);
        if (!v.bytes.empty()) v.byte = std::min<u32>(v.tree[v.tree_row].at, static_cast<u32>(v.bytes.size() - 1)), show_byte(v);
    }
    void tree_open(PcapView& v, bool open) {
        if (v.tree.empty()) return;
        const TreeRow r = v.tree[v.tree_row];
        if (r.opens && r.open != open) {
            v.opened[r.id] = open;
            v.tree_id = r.id;
            tree(v);
        } else if (!open) {  // (closed already: to the row it is under)
            for (u32 i = v.tree_row; i-- > 0;)
                if (v.tree[i].depth < r.depth) return tree_go(v, i);
        } else if (r.opens) {
            tree_go(v, v.tree_row + 1);
        }
    }
    // A byte chosen: the field it is of, the headers it is under opened.
    void byte_go(PcapView& v, i64 to) {
        if (v.bytes.empty()) return;
        v.byte = static_cast<u32>(std::clamp<i64>(to, 0, static_cast<i64>(v.bytes.size()) - 1));
        const std::span<const PcapFieldDef> defs = pcap_field_defs();
        const std::vector<PcapField>& fields = v.layers.fields;
        std::map<std::string, int, std::less<>> seen;
        std::vector<std::pair<u8, std::string>> path, best;  // (the rows it is under)
        u32 least = ~0u;
        for (const PcapField& f : fields) {
            const int nth = seen[defs[f.def].id]++;
            while (!path.empty() && path.back().first >= f.depth) path.pop_back();
            path.push_back({f.depth, std::string(defs[f.def].id) + (nth ? "#" + std::to_string(nth) : "")});
            if (v.byte < f.at || v.byte >= f.at + f.len || f.len >= least) continue;
            least = f.len, best = path;
        }
        if (!v.own.name.empty())
            for (size_t i = 0; i < v.own.fields.size(); ++i) {
                const PcapOwnField& f = v.own.fields[i];
                const u32 at = v.layers.payload + f.at;
                if (v.byte >= at && v.byte < at + f.len) best = {{0, "own"}, {1, "own." + std::to_string(i)}};
            }
        for (size_t i = 0; i + 1 < best.size(); ++i) v.opened[best[i].second] = true;
        v.tree_id = best.empty() ? "frame" : best.back().second;
        tree(v);
        show_byte(v);
    }

    void go(PcapView& v, u64 packet) {
        if (!v.file) return;
        if (v.filtered) {
            const auto it = std::ranges::lower_bound(v.hits, packet);
            if (it != v.hits.end() && *it == packet) v.row = static_cast<u64>(it - v.hits.begin());
            else filter(v, ""), v.row = packet, say(v, "Packet " + commas(packet + 1) + " did not pass the filter: it is off");
        } else {
            v.row = packet;
        }
        v.keep = -1;
        show_row(v, true);
        ++v.gen;
    }

    void copy(PcapView& v, std::string text, const std::string& what) {
        v.clip = text;
        host.copy(text);
        say(v, "Copied " + what);
    }

    struct Words {
        std::string time, src, dst, protocol, length, info;
        u32 ink = 0;
    };
    // A packet as its row says it.
    Words words(PcapView& v, u64 r, PcapLayers& l) {
        Words o;
        PcapPacket p;
        const u64 i = v.packet_at(r);
        if (!v.file->packet(i, v.window, &p)) return o.info = "It is not in the file any more", o.ink = kInkDiagnostic, o;
        if (p.timed) {
            v.fine = v.fine || p.ns % 1000;
            if (v.times == PcapView::kClock) o.time = clock_time(p.ns, false, v.fine);
            else if (v.times == PcapView::kSinceFirst) o.time = pcap_seconds(p.ns - v.start, v.fine);
        }
        pcap_dissect(p.link, p.bytes, p.len, false, &l);
        o.src = pcap_address(p.bytes, l.src, l.addr_len), o.dst = pcap_address(p.bytes, l.dst, l.addr_len);
        o.protocol = pcap_protocol(l);
        if (o.protocol.empty()) o.protocol = "link " + std::to_string(p.link);
        o.length = std::to_string(p.len);
        o.info = pcap_info(l, p.bytes);
        if (l.payload_len)
            if (const PcapOwn own = host.own_packet(data_of(l, p.bytes)); !own.name.empty()) {
                o.protocol = own.name;
                std::string said;
                for (const PcapOwnField& f : own.fields) said += (said.empty() ? "" : "  ") + f.text;
                o.info = said + "  " + o.info;
            }
        if (l.cut || (l.tcp_flags & kTcpRst)) o.ink = kInkDiagnostic;
        else if (l.transport == 6 && !l.payload_whole && l.tcp_flags == kTcpAck) o.ink = kInkMuted;
        if (v.times == PcapView::kSinceShown && p.timed) {
            const i64 ns = p.ns;
            PcapPacket before;
            o.time = r && v.file->packet(v.packet_at(r - 1), v.window, &before) && before.timed ? pcap_seconds(ns - before.ns, v.fine) : pcap_seconds(0, v.fine);
        }
        return o;
    }

    void draw(PcapView& v, const TabLooks& lk, double progress, u64 fetched, bool reading, bool filtering, u64 looked, bool following);
};

PcapTabs::PcapTabs(Host& host) : impl_(std::make_unique<Impl>(host)) {}
PcapTabs::~PcapTabs() = default;

bool PcapTabs::is_pcap_path(std::string_view path) {
    const std::string p = str_lower(path);
    return p.ends_with(".pcap") || p.ends_with(".pcapng") || p.ends_with(".cap");
}

std::shared_ptr<PcapView> PcapTabs::open(const std::string& full, u64 doc) {
    auto v = std::make_shared<PcapView>();
    v->doc = doc, v->path = full, v->name = path_base(full);
    impl_->read(*v);
    return v;
}

void PcapTabs::again(PcapView& v) {
    v.keep = v.chosen();
    impl_->read(v);
}

void PcapTabs::sync(std::span<PcapView* const> all) {
    Impl& m = *impl_;
    for (PcapView* const vp : all) {
        PcapView& v = *vp;
        std::shared_ptr<PcapFile> file;
        std::vector<u32> passed;
        std::shared_ptr<PcapStream> stream;
        std::string why, filter_why, stream_why;
        bool hex = false, reading = false, filtering = false;
        {
            const std::lock_guard lock(v.sh->mu);
            if (!v.sh->changed && !v.sh->run && !v.sh->stream && v.sh->stream_why.empty()) continue;
            v.sh->changed = false;
            file = v.sh->file, why = v.sh->why;
            passed.swap(v.sh->passed);
            filter_why.swap(v.sh->filter_why);
            stream.swap(v.sh->stream);
            stream_why.swap(v.sh->stream_why);
            hex = v.sh->hex, reading = v.sh->reading, filtering = v.sh->filtering;
        }
        ++v.gen;
        if (!file) {
            if (!reading) v.error = why, v.file = nullptr;
            continue;
        }
        if (file != v.file) {  // (opened, or read again)
            v.file = file;
            v.error.clear();
            v.window = PcapWindow(256 << 10);
            v.detail_of = -1, v.started = false;
            if (v.filtered) {
                const i64 keep = v.keep;
                m.filter(v, std::string(v.filter));
                v.keep = keep;
                filtering = true;
            }
        }
        if (!v.started && v.file->count()) {
            PcapPacket p;
            if (v.file->packet(0, v.window, &p)) v.start = p.ns, v.started = true;
        }
        if (v.filtered) {
            v.hits.insert(v.hits.end(), passed.begin(), passed.end());
            // (The packet it was on: found, or the first after it.)
            if (v.keep >= 0 && !v.hits.empty() && (v.hits.back() >= static_cast<u64>(v.keep) || !filtering)) {
                const auto it = std::ranges::lower_bound(v.hits, static_cast<u64>(v.keep));
                v.row = static_cast<u64>((it == v.hits.end() ? it - 1 : it) - v.hits.begin());
                v.keep = -1;
                m.show_row(v, true);
            }
            if (!filter_why.empty()) m.say(v, filter_why, true);
        } else if (v.keep >= 0 && (v.file->count() > static_cast<u64>(v.keep) || !reading)) {
            v.row = static_cast<u64>(v.keep);
            v.keep = -1;
            m.show_row(v, true);
        }
        if (stream) m.host.stream(v.doc, stream, v.start, hex || pcap_stream_binary(*stream));
        if (!stream_why.empty()) m.say(v, stream_why, true);
    }
    m.host.redraw();
}

void PcapTabs::layout(std::span<const Placed> on_show, FrameDesc& fd) {
    Impl& m = *impl_;
    const TabLooks lk = m.host.looks();
    const int cw = lk.font->cell_w(), ch = lk.font->cell_h();
    for (const Placed& p : on_show) {
        if (fd.popup_count >= std::size(fd.popups)) break;
        PcapView& v = *p.view;
        if (p.w < cw * 12 || p.h < ch * 4) continue;
        const u32 cols = static_cast<u32>(p.w / cw), rows = static_cast<u32>(p.h / ch);
        v.x = p.x, v.y = p.y, v.w = p.w, v.h = p.h;
        v.pad_x = (p.w - static_cast<int>(cols) * cw) / 2, v.pad_y = (p.h - static_cast<int>(rows) * ch) / 2;
        const bool resized = cols != v.cols || rows != v.rows;
        v.cols = cols, v.rows = rows;
        // A line of names, the packets, a rule, the packet's parts, a line of words.
        v.detail_rows = rows >= 14 ? std::max<u32>(6, (rows - 3) * 45 / 100) : 0;
        v.table_rows = rows - 2 - (v.detail_rows ? v.detail_rows + 1 : 0);
        v.detail_at = v.table_rows + 2;
        const u32 was = v.across;
        v.across = cols >= 124 ? 16 : 8;
        const u32 wide = 7 + v.across * 4 + 3;  // (the bytes: where, in hex, as text)
        v.split = cols >= wide + 40 ? cols - wide : 0;
        if (!v.split) v.across = cols >= 76 ? 16 : 8;
        if (!v.detail_rows) v.part = PcapView::kRows;
        if (resized || was != v.across) m.show_row(v), Impl::show_tree(v), v.bytes_top = 0, Impl::show_byte(v);
        double progress = 0;
        u64 fetched = 0, looked = 0;
        bool reading = false, filtering = false, following = false;
        {
            const std::lock_guard lock(v.sh->mu);
            fetched = v.sh->fetched, looked = v.sh->looked;
            reading = v.sh->reading, filtering = v.sh->filtering, following = v.sh->following;
        }
        if (v.file) progress = v.file->progress();
        u64 key = kFnvStart;
        const auto mix = [&](u64 k) { key = fnv1a_step(key, k); };
        mix(cols), mix(rows), mix(lk.font->generation()), mix(lk.theme_gen), mix(v.gen), mix(v.shown()), mix(v.row), mix(v.top), mix(static_cast<u64>(progress * 1000));
        mix(fetched), mix(looked), mix(reading * 4 + filtering * 2 + following), mix(v.part), mix(v.tree_row), mix(v.tree_top), mix(v.byte), mix(v.bytes_top);
        if (key != v.key) v.key = key, m.draw(v, lk, progress, fetched, reading, filtering, looked, following);
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = p.x, q.y = p.y, q.w = p.w, q.h = p.h, q.pad_x = v.pad_x, q.pad_y = v.pad_y;
        q.cols = v.box.cols, q.rows = v.box.rows, q.cells = v.box.cells.data();
        q.border_px = 0, q.bg = lk.theme->bg, q.palette = &v.palette[0][0];
    }
}

void PcapTabs::Impl::draw(PcapView& v, const TabLooks& lk, double progress, u64 fetched, bool reading, bool filtering, u64 looked, bool following) {
    std::memcpy(v.palette, lk.theme->palette, sizeof v.palette);
    if (lk.colours)
        for (const auto& [ink, name] : {std::pair{kInkNumber, "number"}, std::pair{kInkProtocol, "type"}}) {
            const Rgb c = lk.colours->syntax_color(name);
            v.palette[ink][0] = c.r, v.palette[ink][1] = c.g, v.palette[ink][2] = c.b, v.palette[ink][3] = 1;
        }
    Font& font = *lk.font;
    TextBox& box = v.box;
    const u32 cols = v.cols, rows = v.rows;
    box.resize(cols, rows);
    const auto put = [&](u32 r, u32 c, std::string_view s, u32 ink, u32 style = 0) { return box.put(font, r, c, s, ink, style); };
    const auto light = [&](u32 r, u32 from, u32 to) {
        for (u32 c = from; c < to && c < cols; ++c) box.cells[static_cast<size_t>(r) * cols + c] |= kCellSelected;
    };
    if (!v.file) {
        const std::string what = !v.error.empty() ? v.name + ": " + v.error : fetched ? "Fetching " + v.name + ": " + commas(fetched >> 10) + " KB" : "Reading " + v.name;
        put(rows / 2, cols > width_of(what) ? (cols - width_of(what)) / 2 : 0, fit(what, cols), v.error.empty() ? kInkMuted : kInkDiagnostic);
        return;
    }
    const u64 n = v.shown(), all = v.file->count();
    detail(v);

    // ---- the packets
    const u32 number_w = std::max<u32>(4, static_cast<u32>(commas(all).size())) + 1;
    std::vector<Words> say_rows;
    PcapLayers l;
    for (bool was_fine = !v.fine; was_fine != v.fine;) {  // (again, where one of them showed that the times are finer)
        was_fine = v.fine;
        say_rows.clear();
        for (u64 r = v.top; r < n && r < v.top + v.table_rows; ++r) {
            say_rows.push_back(words(v, r, l));
            v.src_w = std::max(v.src_w, width_of(say_rows.back().src)), v.dst_w = std::max(v.dst_w, width_of(say_rows.back().dst));
            v.time_w = std::max(v.time_w, width_of(say_rows.back().time));
            v.ends = v.ends || !say_rows.back().src.empty();
        }
    }
    // (A bus's packets have no two ends to show.)
    const u32 most = std::max<u32>(11, cols / 5), src_w = v.ends ? std::min(v.src_w, most) : 0, dst_w = v.ends ? std::min(v.dst_w, most) : 0;
    struct Column {
        const char* name;
        u32 w;
        bool right;
    };
    const Column columns[] = {{"No.", number_w, true},
                              {v.times == PcapView::kClock ? "Time of day" : v.times == PcapView::kSinceShown ? "Since the last" : "Time (s)", v.time_w, true},
                              {"Source", src_w, false},
                              {"Destination", dst_w, false},
                              {"Protocol", kProtocolCols, false},
                              {"Length", kLengthCols, true},
                              {"Info", ~0u, false}};
    u32 at[std::size(columns)] = {};
    for (size_t i = 1; i < std::size(columns); ++i) at[i] = at[i - 1] + columns[i - 1].w + (!columns[i - 1].w ? 0 : i == 1 ? 1 : 2);
    const auto cell = [&](u32 gr, size_t i, std::string_view s, u32 ink, u32 style = 0) {
        if (at[i] >= cols || !columns[i].w) return;
        const u32 room = std::min(columns[i].w, cols - at[i]);
        const std::string t = fit(s, room);
        put(gr, columns[i].right && width_of(t) < room ? at[i] + room - width_of(t) : at[i], t, ink, style);
    };
    for (size_t i = 0; i < std::size(columns); ++i) cell(0, i, columns[i].name, kInkMuted, Font::kBold);
    for (size_t i = 0; i < say_rows.size(); ++i) {
        const Words& w = say_rows[i];
        const u32 gr = 1 + static_cast<u32>(i);
        const u64 r = v.top + i;
        cell(gr, 0, commas(v.packet_at(r) + 1), r == v.row ? kInkAccent : kInkMuted);
        cell(gr, 1, w.time, w.ink ? w.ink : kInkNumber);
        cell(gr, 2, w.src, w.ink), cell(gr, 3, w.dst, w.ink);
        cell(gr, 4, w.protocol, w.ink ? w.ink : kInkProtocol);
        cell(gr, 5, w.length, w.ink ? w.ink : kInkNumber);
        cell(gr, 6, w.info, w.ink);
        if (r == v.row) light(gr, 0, cols);
    }
    if (!n) put(2, 2, v.filtered && all ? (filtering ? "Looking\xE2\x80\xA6" : "No packet passes the filter") : reading ? "Reading\xE2\x80\xA6" : "No packets", kInkMuted);

    // ---- the packet chosen: its fields, its bytes
    if (v.detail_rows) {
        const u32 rule = v.detail_at - 1;
        std::string line;
        for (u32 c = 0; c < cols; ++c) line += v.split && c == v.split - 1 ? "\xE2\x94\xAC" : "\xE2\x94\x80";
        put(rule, 0, line, kInkMuted);
        const auto title = [&](u32 c, const char* s, bool on) { put(rule, c, s, on ? kInkAccent : kInkMuted, on ? Font::kBold : 0); };
        if (v.tree_there()) title(2, " Fields ", v.part == PcapView::kTree);
        if (v.bytes_there()) title(v.split ? v.split + 1 : 2, " Bytes ", v.part == PcapView::kBytes);
        if (v.split)
            for (u32 r = 0; r < v.detail_rows; ++r) put(v.detail_at + r, v.split - 1, "\xE2\x94\x82", kInkMuted);
        const TreeRow* const on = v.tree.empty() ? nullptr : &v.tree[v.tree_row];
        if (v.tree_there()) {
            const u32 right = v.split ? v.split - 1 : cols;
            for (u32 r = 0; r < v.detail_rows && v.tree_top + r < v.tree.size(); ++r) {
                const TreeRow& t = v.tree[v.tree_top + r];
                const u32 c = 1 + t.depth * 2u;
                if (t.opens) put(v.detail_at + r, c, t.open ? "\xE2\x96\xBE" : "\xE2\x96\xB8", kInkMuted);
                if (c + 2 < right) put(v.detail_at + r, c + 2, fit(t.text, right - c - 2), t.wrong ? kInkDiagnostic : 0, t.opens && !t.depth ? Font::kBold : 0);
                if (&t == on) light(v.detail_at + r, 0, right);
            }
        }
        if (v.bytes_there()) {
            const u32 left = v.split ? v.split : 0, hex_at = left + 7, text_at = hex_at + v.across * 3 + 1;
            for (u32 r = 0; r < v.detail_rows; ++r) {
                const size_t from = static_cast<size_t>(v.bytes_top + r) * v.across;
                if (from >= v.bytes.size()) break;
                char o[20];
                std::snprintf(o, sizeof o, "%05zx", from);
                put(v.detail_at + r, left + 1, o, kInkMuted);
                for (u32 k = 0; k < v.across && from + k < v.bytes.size(); ++k) {
                    const u8 b = static_cast<u8>(v.bytes[from + k]);
                    const bool prints = b >= 0x20 && b < 0x7F;
                    constexpr const char* kHex = "0123456789abcdef";
                    const char h[] = {kHex[b >> 4], kHex[b & 15], 0}, t[] = {prints ? static_cast<char>(b) : '.', 0};
                    const u32 gap = k >= v.across / 2 ? 1 : 0;  // (its two halves apart)
                    const bool caret = v.part == PcapView::kBytes && from + k == v.byte;
                    const u32 ink = caret ? kInkAccent : 0;
                    put(v.detail_at + r, hex_at + k * 3 + gap, h, ink, caret ? Font::kBold : 0);
                    put(v.detail_at + r, text_at + 1 + k, t, caret ? ink : prints ? 0 : kInkMuted, caret ? Font::kBold : 0);
                    if (on && from + k >= on->at && from + k < on->at + on->len) {
                        const bool more = k + 1 < v.across && from + k + 1 < on->at + on->len;
                        light(v.detail_at + r, hex_at + k * 3 + gap, hex_at + k * 3 + gap + 2 + (more ? 1 + (k + 1 == v.across / 2) : 0));
                        light(v.detail_at + r, text_at + 1 + k, text_at + 2 + k);
                    }
                }
            }
        }
    }

    // ---- the bottom row
    std::string where = n ? "packet " + commas(v.packet_at(v.row) + 1) + " of " + commas(all) : packets_said(all);
    if (v.filtered) where += " \xC2\xB7 " + commas(n) + (n == 1 ? " passes " : " pass ") + v.filter;
    std::string right = v.message;
    u32 ink = v.message_bad ? kInkDiagnostic : kInkMuted;
    if (following) right = "Following\xE2\x80\xA6", ink = kInkAccent;
    else if (filtering) right = "Filtering " + std::to_string(all ? looked * 100 / all : 0) + "%", ink = kInkAccent;
    else if (reading) right = "Reading " + std::to_string(static_cast<int>(progress * 100)) + "%", ink = kInkAccent;
    else if (right.empty() && !v.file->trouble().empty()) right = v.file->trouble(), ink = kInkDiagnostic + 1;
    else if (right.empty()) right = v.part == PcapView::kRows ? "f filter  s follow  t times  Tab fields" : v.part == PcapView::kTree ? "f filter by it  y copy  Tab bytes" : "y copy  Tab packets";
    const u32 room = cols > 2 ? cols - 2 : 1;
    right = fit(right, room);
    const u32 rw = width_of(right);
    put(rows - 1, cols - 1 - rw, right, ink);
    if (room > rw + 8) put(rows - 1, 1, fit(where, room - rw - 2), kInkMuted);
}

bool PcapTabs::hit(const PcapView& v, int px, int py) { return px >= v.x && px < v.x + v.w && py >= v.y && py < v.y + v.h; }

void PcapTabs::filter_ask(PcapView& v) {
    const bool field = v.part != PcapView::kRows && v.tree_row < v.tree.size() && !v.tree[v.tree_row].filter.empty();
    impl_->filter_ask(v, field ? v.tree[v.tree_row].filter : v.filter);
}

void PcapTabs::filter(PcapView& v, const std::string& typed) {
    impl_->filter(v, typed);
    impl_->host.redraw();
}

void PcapTabs::follow(PcapView& v, bool hex) {
    impl_->follow(v, hex);
    impl_->host.redraw();
}

void PcapTabs::times(PcapView& v) {
    v.time_w = kTimeCols;
    v.times = v.times == PcapView::kSinceFirst ? PcapView::kSinceShown : v.times == PcapView::kSinceShown ? PcapView::kClock : PcapView::kSinceFirst;
    ++v.gen;
    impl_->host.redraw();
}

void PcapTabs::go(PcapView& v, u64 packet) {
    impl_->go(v, packet);
    impl_->host.redraw();
}

bool PcapTabs::time(const PcapView& v, i64* ns) {
    const i64 at = v.chosen();
    if (at < 0) return false;
    if (at == v.detail_of) return *ns = v.packet.ns, v.packet.timed;
    PcapPacket p;
    PcapWindow w(4096);
    return v.file->packet(static_cast<u64>(at), w, &p) && p.timed ? (*ns = p.ns, true) : false;
}

bool PcapTabs::wall_clock(const PcapView& v) { return v.started && v.start >= kFirstWallClock; }

void PcapTabs::go_time(PcapView& v, i64 ns) {
    if (!v.file) return;
    const i64 at = v.file->at_time(ns, v.window);
    if (at < 0) return;
    if (!v.filtered) {
        v.row = static_cast<u64>(at);
    } else {  // (the last that passes, by then)
        const auto it = std::ranges::upper_bound(v.hits, static_cast<u64>(at));
        v.row = it == v.hits.begin() ? 0 : static_cast<u64>(it - v.hits.begin()) - 1;
    }
    v.keep = -1;
    impl_->show_row(v, true);
    ++v.gen;
}

bool PcapTabs::key(PcapView& v, const SDL_KeyboardEvent& k) {
    if (k.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    Impl& m = *impl_;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0, ctrl = (k.mod & SDL_KMOD_CTRL) != 0;
    if (!v.file) {
        if (k.key == SDLK_R && !shift && !ctrl && !v.error.empty()) return again(v), true;
        return k.key != SDLK_ESCAPE && !ctrl;
    }
    const u64 n = v.shown();
    const u64 cnt = v.count.empty() ? 1 : std::stoull(v.count);
    const bool counted = !v.count.empty();
    const u32 page = v.part == PcapView::kRows ? v.table_rows : v.detail_rows;
    m.detail(v);
    // By so many lines, in the part with the keyboard.
    const auto move = [&](i64 by) {
        switch (v.part) {
            case PcapView::kRows:
                v.row = by < 0 ? v.row - std::min(v.row, static_cast<u64>(-by)) : v.row + static_cast<u64>(by);
                v.keep = -1;
                return m.show_row(v);
            case PcapView::kTree: return m.tree_go(v, static_cast<i64>(v.tree_row) + by);
            case PcapView::kBytes: {
                const i64 to = static_cast<i64>(v.byte) + by * static_cast<i64>(v.across);
                if (to >= 0 && to < static_cast<i64>(v.bytes.size())) m.byte_go(v, to);
                return;
            }
        }
    };
    const auto ends = [&](bool last) {
        if (v.part == PcapView::kTree) return m.tree_go(v, last ? static_cast<i64>(v.tree.size()) - 1 : 0);
        if (v.part == PcapView::kBytes) return m.byte_go(v, last ? static_cast<i64>(v.bytes.size()) - 1 : 0);
        v.keep = -1;
        v.row = last && n ? n - 1 : 0;
        m.show_row(v);
    };
    const auto done = [&] {
        v.count.clear();
        v.g = false;
        ++v.gen;
        m.host.redraw();
        return true;
    };
    const auto next_part = [&](int by) {
        if (v.detail_rows) v.part = static_cast<PcapView::Part>((v.part + 3 + by) % 3);
    };
    const i64 lines = static_cast<i64>(std::min<u64>(cnt, 1u << 30)), pages = static_cast<i64>(std::max<u32>(1, page));
    if (ctrl) {
        switch (k.key) {
            case SDLK_D: move(std::max<i64>(1, pages / 2)); return done();
            case SDLK_U: move(-std::max<i64>(1, pages / 2)); return done();
            case SDLK_F: move(pages); return done();
            case SDLK_B: move(-pages); return done();
            default: return false;
        }
    }
    if (k.key == SDLK_ESCAPE) {
        const bool said = !v.message.empty();
        v.message.clear();
        if (counted || v.g) return done();
        if (v.part == PcapView::kRows) return said && done();
        v.part = PcapView::kRows;
        return done();
    }
    if (v.g) {
        v.g = false;
        if (k.key == SDLK_G && !shift) {
            if (counted && v.part == PcapView::kRows) m.go(v, std::min(cnt ? cnt - 1 : 0, v.file->count() ? v.file->count() - 1 : 0));
            else ends(false);
        }
        return done();
    }
    if (k.key >= SDLK_0 && k.key <= SDLK_9 && !shift && (k.key != SDLK_0 || counted)) {
        if (v.count.size() < 12) v.count += static_cast<char>('0' + (k.key - SDLK_0));
        return true;
    }
    v.message.clear();
    switch (k.key) {
        case SDLK_J: case SDLK_DOWN: if (!shift) move(lines); return done();
        case SDLK_K: case SDLK_UP: if (!shift) move(-lines); return done();
        case SDLK_PAGEDOWN: move(pages); return done();
        case SDLK_PAGEUP: move(-pages); return done();
        case SDLK_HOME: ends(false); return done();
        case SDLK_END: ends(true); return done();
        case SDLK_G:
            if (!shift) return v.g = true;
            if (counted && v.part == PcapView::kRows) m.go(v, std::min(cnt ? cnt - 1 : 0, v.file->count() ? v.file->count() - 1 : 0));  // (a packet's number, whatever passes the filter)
            else ends(true);
            return done();
        case SDLK_H: case SDLK_LEFT:
            if (shift) return done();
            if (v.part == PcapView::kTree) m.tree_open(v, false);
            if (v.part == PcapView::kBytes) m.byte_go(v, static_cast<i64>(v.byte) - lines);
            return done();
        case SDLK_L: case SDLK_RIGHT:
            if (shift) return done();
            if (v.part == PcapView::kTree) m.tree_open(v, true);
            if (v.part == PcapView::kBytes) m.byte_go(v, static_cast<i64>(v.byte) + lines);
            return done();
        case SDLK_TAB: next_part(shift ? -1 : 1); return done();
        case SDLK_RETURN: case SDLK_KP_ENTER:
            if (v.part == PcapView::kRows) next_part(1);
            else if (v.part == PcapView::kTree && !v.tree.empty() && v.tree[v.tree_row].opens) m.tree_open(v, !v.tree[v.tree_row].open);
            return done();
        case SDLK_F: case SDLK_SLASH:
            if (k.key == SDLK_F && shift) m.filter(v, "");
            else filter_ask(v);
            return done();
        case SDLK_S: m.follow(v, shift); return done();
        case SDLK_T: if (!shift) times(v); return done();
        case SDLK_R: if (!shift) again(v); return done();
        case SDLK_Y: {
            if (v.detail_of < 0) return done();
            if (v.part == PcapView::kRows) {
                PcapLayers l;
                const Impl::Words w = m.words(v, v.row, l);
                m.copy(v, std::to_string(v.detail_of + 1) + "\t" + w.time + "\t" + w.src + "\t" + w.dst + "\t" + w.protocol + "\t" + w.length + "\t" + w.info, "the packet's row");
            } else if (!v.tree.empty()) {
                const TreeRow& t = v.tree[v.tree_row];
                if (v.part == PcapView::kTree) {
                    m.copy(v, t.text, "the field");
                } else {
                    std::string hex;
                    for (u32 i = t.at; i < t.at + t.len && i < v.bytes.size(); ++i) {
                        char b[4];
                        std::snprintf(b, sizeof b, "%02x", static_cast<u8>(v.bytes[i]));
                        hex += (hex.empty() ? "" : " ") + std::string(b);
                    }
                    m.copy(v, hex, "the field's bytes");
                }
            }
            return done();
        }
        default: break;
    }
    // (Other letters are nobody's here: not typed into the empty text behind the tab.)
    return (k.key >= SDLK_A && k.key <= SDLK_Z) || k.key == SDLK_SPACE;
}

namespace {

// Which cell a point is on (false: none).
bool cell_at(const PcapView& v, const TabLooks& lk, float px, float py, u32* gx, u32* gy) {
    const int x = static_cast<int>(px) - v.x - v.pad_x, y = static_cast<int>(py) - v.y - v.pad_y;
    if (x < 0 || y < 0) return false;
    *gx = static_cast<u32>(x / lk.font->cell_w()), *gy = static_cast<u32>(y / lk.font->cell_h());
    return *gx < v.cols && *gy < v.rows;
}

}  // namespace

void PcapTabs::wheel(PcapView& v, const SDL_MouseWheelEvent& e, float px, float py) {
    u32 gx = 0, gy = 0;
    if (!v.file || !cell_at(v, impl_->host.looks(), px, py, &gx, &gy)) return;
    const i64 by = v.wheel.turn(-e.y * impl_->host.scroll_lines());
    const auto turned = [&](u64 top, u64 n, u64 page) {
        const u64 most = n > page ? n - page : 0;
        return by < 0 ? top - std::min(top, static_cast<u64>(-by)) : std::min(most, top + static_cast<u64>(by));
    };
    if (!v.detail_rows || gy < v.detail_at) {  // (the rows turn, and the cursor stays on show)
        v.top = turned(v.top, v.shown(), v.table_rows);
        if (v.shown()) v.row = std::min(std::clamp(v.row, v.top, v.top + std::max<u32>(1, v.table_rows) - 1), v.shown() - 1);
        v.keep = -1;
    } else if (v.split ? gx < v.split : v.part != PcapView::kBytes) {
        v.tree_top = static_cast<u32>(turned(v.tree_top, v.tree.size(), v.detail_rows));
    } else {
        v.bytes_top = static_cast<u32>(turned(v.bytes_top, (v.bytes.size() + v.across - 1) / v.across, v.detail_rows));
    }
    ++v.gen;
    impl_->host.redraw();
}

void PcapTabs::mouse_down(PcapView& v, const SDL_MouseButtonEvent& b, float px, float py) {
    Impl& m = *impl_;
    u32 gx = 0, gy = 0;
    if (!v.file || b.button != SDL_BUTTON_LEFT || !cell_at(v, m.host.looks(), px, py, &gx, &gy)) return;
    v.message.clear();
    if (gy >= 1 && gy <= v.table_rows) {
        v.part = PcapView::kRows;
        if (v.top + gy - 1 < v.shown()) v.row = v.top + gy - 1, v.keep = -1;
        if (b.clicks == 2) m.follow(v, false);
    } else if (v.detail_rows && gy >= v.detail_at && gy < v.detail_at + v.detail_rows) {
        const u32 r = gy - v.detail_at;
        if (v.split ? gx < v.split : v.part != PcapView::kBytes) {
            v.part = PcapView::kTree;
            if (v.tree_top + r < v.tree.size()) {
                const TreeRow& t = v.tree[v.tree_top + r];
                const bool turn = t.opens && (gx <= 2u + t.depth * 2u || b.clicks == 2), open = !t.open;
                m.tree_go(v, v.tree_top + r);
                if (turn) m.tree_open(v, open);
            }
        } else {
            v.part = PcapView::kBytes;
            const u32 hex_at = v.split + 7, text_at = hex_at + v.across * 3 + 2;
            i64 k = -1;
            if (gx >= text_at && gx < text_at + v.across) k = gx - text_at;
            else if (gx >= hex_at && gx < text_at) k = (gx - hex_at - (gx - hex_at > v.across / 2 * 3 ? 1 : 0)) / 3;
            const u32 at = (v.bytes_top + r) * v.across + static_cast<u32>(std::clamp<i64>(k, 0, v.across - 1));
            if (k >= 0 && at < v.bytes.size()) m.byte_go(v, at);
        }
    }
    ++v.gen;
    m.host.redraw();
}

bool PcapTabs::busy(std::span<PcapView* const> all) const {
    for (PcapView* const v : all) {
        const std::lock_guard lock(v->sh->mu);
        if (v->sh->reading || v->sh->filtering || v->sh->following || v->sh->changed || v->sh->stream || !v->sh->passed.empty()) return true;
    }
    return false;
}

std::string PcapTabs::dump(const PcapView& v, std::string_view what) const {
    if (what == "clip") return v.clip;
    // The cells' letters are glyphs: what they say is made again from the view.
    if (!v.file) return v.name + (v.error.empty() ? ": reading" : ": " + v.error);
    auto& view = const_cast<PcapView&>(v);
    Impl& m = *impl_;
    std::string out;
    if (what == "tree") {
        for (const TreeRow& t : v.tree) {
            out += (out.empty() ? "" : " / ") + std::string(t.depth, '>') + (t.opens ? t.open ? "-" : "+" : "") + t.text;
            if (&t == &v.tree[v.tree_row]) out += " <-- " + std::to_string(t.at) + "+" + std::to_string(t.len);
        }
        return out;
    }
    if (what == "bytes") {
        const TreeRow* const t = v.tree.empty() ? nullptr : &v.tree[v.tree_row];
        return std::to_string(v.bytes.size()) + " bytes, at " + std::to_string(v.byte) + (t ? ", lit " + std::to_string(t->at) + "+" + std::to_string(t->len) : "");
    }
    if (what == "rows") {
        PcapLayers l;
        for (u64 r = v.top; r < v.shown() && r < v.top + v.table_rows; ++r) {
            const Impl::Words w = m.words(view, r, l);
            out += (out.empty() ? "" : " / ") + std::string(r == v.row ? ">" : "") + std::to_string(v.packet_at(r) + 1) + " " + w.time + " " + w.src + " " + w.dst + " " + w.protocol + " " + w.length + " " + w.info;
        }
        return out;
    }
    out = v.name + " " + v.file->kind() + ", " + packets_said(v.file->count());
    out += " | at " + std::to_string(v.chosen() + 1) + ", row " + std::to_string(v.row + 1) + " of " + std::to_string(v.shown());
    if (v.filtered) out += " | filter " + v.filter;
    out += v.part == PcapView::kRows ? " | packets" : v.part == PcapView::kTree ? " | fields" : " | bytes";
    if (const std::string t = v.file->trouble(); !t.empty()) out += " | " + t;
    if (!v.message.empty()) out += " | " + v.message;
    return out;
}

}  // namespace blit
