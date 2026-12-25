// Embedded tools around a board (embcheck.hpp does their reading):
//
//   - a serial tab's binary frames ("Decode the port's frames..."): a
//     decoder of .blit/serial.json's, or a Lua one (blit.serial.decoder),
//     each frame a dim line after what brought it and a row of the table
//     "Show the port's frames" opens; and its send macros (.blit/serial.json's
//     "macros": a name, the bytes, a key, and how often, if they repeat);
//   - DWT's cycle counter, zeroed at a stop and read at the next one;
//   - an STM32H7's DMA buffers checked against its RAMs, its data cache and
//     its MPU regions, the problems in the Problems tab;
//   - the clock tree (CubeMX's settings, and RCC's registers at a stop) and
//     the GPIO pins (their registers, read at each stop);
//   - the udev rules and groups a probe and a serial port want on Linux;
//   - CubeMX's USER CODE blocks marked in the gutter, an edit outside them
//     in a generated file warned of, and its generation previewed: made
//     into a folder of its own, then compared with the project's;
//   - a linker script's outline, its names' definitions, and its regions'
//     origin, length and use (the newest map's) in the hover.
#include <grp.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <regex>
#include <set>
#include <thread>

#include "appemb.hpp"
#include "build.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "elf.hpp"
#include "embcheck.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "ioc.hpp"
#include "json.hpp"
#include "lsp.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "serialtab.hpp"
#include "sizemap.hpp"
#include "streamtab.hpp"
#include "textbox.hpp"
#include "termtabs.hpp"
#include "wake.hpp"

namespace blit {

struct EmbFeature::EmbUi {
    // .blit/serial.json, as last read (read again when it changes)
    struct Macro {
        std::string name, send, key;
        u32 every = 0;  // ms (0: once)
    };
    std::string conf_path;
    i64 conf_mtime = -2;
    std::vector<Macro> macros;
    std::string conf_text, conf_why;
    struct Periodic {
        u64 doc = 0;
        std::string name, bytes;
        u64 every_ns = 0, next_ns = 0;
    };
    std::vector<Periodic> periodic;
    // DWT's count: zeroed at a stop, read at each one after
    bool counting = false;
    double hz = 0;
    u64 cycles_gen = 0;
    std::string cycles_said;
    // A measurement between two lines (cycles_measure): blit's own
    // breakpoints on both; at the first the counter is started and the
    // program goes on, at the second the count is read, said on that line,
    // and the breakpoints taken away.
    std::string measure_path;                // the file's full path ("": none chosen)
    i64 measure_from = -1, measure_to = -1;  // its lines, from 0 (-1: not chosen yet)
    bool temp_from = false, temp_to = false;  // (each a breakpoint of blit's own, not one the user had)
    int measure_phase = 0;                   // 0 not armed, 1 on the way to the first line, 2 counting to the second
    u32 measure_again = 0;                   // stops at the first line again while counting (the user's breakpoint there: each one's halt and resume counted)
    u64 measure_gen = 0;
    // What it came to, after the second line while the file is open.
    std::string note_path, note_text;
    i64 note_line = -1;
    std::vector<u32> note_cells;
    u64 note_font = ~0ull;
    std::vector<GridNote> note_views[kMaxViews];
    // the DMA check, on a worker
    std::jthread dma_th;
    std::mutex dma_mu;
    bool dma_done = false, dma_running = false;
    bool dma_assumed = false;  // (nothing says which chip: taken for an H7)
    std::vector<DmaProblem> dma_found;
    std::string dma_why, dma_said;
    u64 dma_id = 0;
    // the GPIO and clock tabs
    u64 gpio_doc = 0, clock_doc = 0;
    u64 gpio_gen = 0, clock_gen = 0;
    std::vector<std::string> gpio_lines, clock_lines;
    std::string gpio_why, clock_why;
    // CubeMX's blocks, by file (only those that have them read again, as they change)
    struct Blocks {
        u64 rev = ~0ull;
        bool any = true;
        std::vector<std::pair<u32, u32>> runs;
    };
    std::map<u64, Blocks> blocks;
    std::vector<u64> warned;  // (the files warned of an edit outside the blocks)
    u64 seen_doc = 0, seen_rev = 0;
    // the permissions, as last checked
    std::vector<std::string> perms;
    u64 perms_doc = 0;

    void read_conf(const std::string& root);
    const std::vector<std::pair<u32, u32>>& blocks_for(const Doc& d);
    ~EmbUi() {  // (its own thread may hold it last, for a moment: then it is let go)
        if (dma_th.joinable() && dma_th.get_id() == std::this_thread::get_id()) dma_th.detach();
    }
};

EmbFeature::EmbUi& EmbFeature::emb() {
    if (!embui_) embui_ = std::make_shared<EmbUi>();
    return *embui_;
}

namespace {

// A path's last part (as scripthooks.hpp's base_name).
std::string base_name(std::string_view path) {
    const size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

// A tab's serial port (null: it is none).
std::shared_ptr<SerialTab> serial_of(const Doc& d) { return d.term ? TermTabs::serial(*d.term) : nullptr; }

i64 mtime_of(const std::string& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return -1;
#if defined(__APPLE__)
    return static_cast<i64>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#else
    return static_cast<i64>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
}

std::string lower_text(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A table's text into a tab of blit's own: its lines, a heading's style 3, a dim one's 4.
struct TabText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    void add(std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    }
    void line(std::string_view s, u8 st = 0) { add(s, st), add("\n", 0); }
};

}  // namespace

// ---------------------------------------------------------------- .blit/serial.json

// Read again if it has changed since: its macros kept, its text for the decoders.
void EmbFeature::EmbUi::read_conf(const std::string& root) {
    EmbUi& ui = *this;
    const std::string path = root.empty() ? std::string() : root + "/.blit/serial.json";
    const i64 m = path.empty() ? -1 : mtime_of(path);
    if (path == ui.conf_path && m == ui.conf_mtime) return;
    ui.conf_path = path, ui.conf_mtime = m;
    ui.macros.clear(), ui.conf_text.clear(), ui.conf_why.clear();
    if (m < 0 || !fs_read(path, &ui.conf_text, 1u << 20)) return;
    json::Doc doc;
    if (!doc.parse(ui.conf_text)) {
        ui.conf_why = ".blit/serial.json is not JSON (" + doc.error_where() + ")";
        return;
    }
    for (const json::Value v : doc.root()["macros"]) {
        Macro mc;
        mc.name = std::string(v["name"].str());
        mc.send = std::string(v["send"].str());
        mc.key = std::string(v["key"].str());
        mc.every = static_cast<u32>(std::clamp<i64>(v["every"].integer(0), 0, 3'600'000));
        if (mc.name.empty()) mc.name = mc.send;
        if (!mc.send.empty()) ui.macros.push_back(std::move(mc));
    }
}

void EmbFeature::frames_pick() {
    Doc* d = nullptr;
    const std::shared_ptr<SerialTab> s = board_.serial_here(&d, true);
    if (!s || !d) return;
    EmbUi& ui = emb();
    ui.read_conf(workspace_.build_root());
    if (!ui.conf_why.empty()) return status_.notify(ui.conf_why, 1);
    std::vector<std::string> items, names;
    std::vector<int> kinds;  // 0 off, 1 the file's, 2 Lua's
    if (s->frames()) items.push_back("Off (the frames no longer decoded)"), names.emplace_back(), kinds.push_back(0);
    json::Doc doc;
    if (!ui.conf_text.empty() && doc.parse(ui.conf_text))
        for (const json::Value v : doc.root()["decoders"]) {
            const std::string name(v.key());
            items.push_back(name + "  (.blit/serial.json)"), names.push_back(name), kinds.push_back(1);
        }
    for (const std::string& name : board_.serial_decoders()) items.push_back(name + "  (Lua)"), names.push_back(name), kinds.push_back(2);
    if (items.empty() || (items.size() == 1 && kinds[0] == 0 && !s->frames()))
        return status_.notify("No decoders: .blit/serial.json's \"decoders\" describes a frame's layout, or init.lua's blit.serial.decoder(name, fn) decodes it", 1);
    const u64 id = d->id;
    status_.choose("Decode the port's frames", items, [this, id, names, kinds](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        Doc* at = docs_.find_doc(id);
        const std::shared_ptr<SerialTab> port = at ? serial_of(*at) : nullptr;
        if (!port) return;
        const size_t k = static_cast<size_t>(i);
        if (kinds[k] == 0) {
            port->set_frames(nullptr);
            return status_.notify("The frames are no longer decoded");
        }
        auto f = std::make_shared<StreamFrames>();
        f->name = names[k];
        if (kinds[k] == 1) {
            json::Doc conf;
            FrameSpec spec;
            std::string why;
            if (!conf.parse(emb().conf_text) || !frame_spec_read(conf.root()["decoders"][names[k]], names[k], &spec, &why)) return status_.notify(".blit/serial.json: " + why, 1);
            f->decoder = std::make_unique<FrameDecoder>(std::move(spec));
        }
        port->set_frames(std::move(f));
        status_.notify("Decoding " + names[k] + " frames on " + port->name() + ": each a dim line after what brought it; \"Show the port's frames\" (\\hD) lists them");
    });
}

// Each Lua decoder's bytes come; given to it here, on the main thread.
void EmbFeature::tick() {
    EmbUi& ui = emb();
    const u64 now = now_ns();
    // (Macros sent every so often: their tab gone, they stop.)
    for (size_t i = 0; i < ui.periodic.size();) {
        EmbUi::Periodic& p = ui.periodic[i];
        Doc* d = docs_.find_doc(p.doc);
        if (!d) {
            for (const auto& [h, tab] : board_.serial_tabs())
                if (h->id == p.doc) d = h;
        }
        const std::shared_ptr<SerialTab> port = d ? serial_of(*d) : nullptr;
        if (!port) {
            ui.periodic.erase(ui.periodic.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (now >= p.next_ns) {
            if (port->is_open()) terms_.term_send(*d, p.bytes);
            p.next_ns = std::max(p.next_ns + p.every_ns, now);
        }
        ++i;
    }
    if (!board_.serial_decoders().empty())
        for (const auto& [d, port] : board_.serial_tabs()) {
            const std::shared_ptr<StreamFrames> f = port->frames();
            if (!f || f->decoder) continue;
            std::string bytes;
            {
                std::lock_guard l(f->mu);
                bytes = std::exchange(f->pending, {});
            }
            if (bytes.empty()) continue;
            std::vector<FrameRow> rows;
            i64 used = 0;
            const int decoded = board_.serial_decode(f->name, bytes, &rows, &used);
            if (decoded < 0) continue;  // (its plugin gone: what comes is kept, for one that comes back)
            if (decoded == 0) {
                port->set_frames(nullptr);  // (it failed: not called again for each byte that comes)
                continue;
            }
            const size_t keep = used >= static_cast<i64>(bytes.size()) || used < 0 ? 0 : bytes.size() - static_cast<size_t>(used);
            for (const FrameRow& r : rows) {
                std::string words = f->name + " ";
                for (const auto& [k, v] : r.fields) words += " " + (k.empty() ? v : k + "=" + v);
                port->add_note(words);
            }
            std::lock_guard l(f->mu);
            if (keep) f->pending.insert(0, bytes.substr(bytes.size() - keep));
            f->total += rows.size();
            for (FrameRow& r : rows) f->rows.push_back(std::move(r));
            if (f->rows.size() > StreamFrames::kKept) f->rows.erase(f->rows.begin(), f->rows.begin() + static_cast<std::ptrdiff_t>(f->rows.size() - StreamFrames::kKept));
        }
    // (The DMA check's worker done.)
    if (ui.dma_running) {
        bool done = false;
        {
            std::lock_guard l(ui.dma_mu);
            done = ui.dma_done;
        }
        if (done) {
            ui.dma_running = false;
            if (ui.dma_th.joinable()) ui.dma_th.join();
            if (!ui.dma_why.empty()) {
                if (ui.dma_id) build_.forget_problems(ui.dma_id);
                ui.dma_said = ui.dma_why;
                status_.notify(ui.dma_why, 1);
            } else {
                if (ui.dma_assumed) status_.notify("Nothing in the project says which STM32 it is for: its DMA buffers are checked as an STM32H7's", 1);
                if (!ui.dma_id) ui.dma_id = layout_.new_id();
                std::vector<BuildProblem> found;
                for (const DmaProblem& p : ui.dma_found) {
                    BuildProblem b;
                    b.path = p.file;
                    b.line = std::max<u32>(p.line, 1);
                    b.severity = p.level == 0 ? 1 : 2;
                    b.message = p.text;
                    found.push_back(std::move(b));
                }
                build_.forget_problems(ui.dma_id);
                ui.dma_said = found.empty() ? "no problems" : std::to_string(found.size()) + (found.size() == 1 ? " problem" : " problems");
                for (const DmaProblem& p : ui.dma_found) ui.dma_said += " | " + base_name(p.file) + ":" + std::to_string(p.line) + " " + p.text;
                if (found.empty()) status_.notify("The DMA buffers are where their DMA reaches them, and the cache and MPU leave them be");
                else {
                    const size_t n = found.size();
                    build_.build_crashes(ui.dma_id, "DMA, caches and MPU", std::move(found));
                    status_.notify(std::to_string(n) + (n == 1 ? " DMA buffer problem" : " DMA buffer problems") + ": in the Problems tab (F8 goes to each)", 1);
                }
            }
        }
    }
    if (Doc* front = docs_.front_doc()) cubemx_edited(*front, front->ed.cursor());
}

int EmbFeature::wait_ms() {
    if (!embui_) return -1;
    EmbUi& ui = *embui_;
    i64 wait = -1;
    const u64 now = now_ns();
    for (const EmbUi::Periodic& p : ui.periodic) {
        const i64 ms = p.next_ns > now ? static_cast<i64>((p.next_ns - now) / 1'000'000) : 0;
        if (wait < 0 || ms < wait) wait = ms;
    }
    if (ui.dma_running && (wait < 0 || wait > 50)) wait = 50;
    return static_cast<int>(wait);
}

void EmbFeature::frames_show() {
    Doc* d = nullptr;
    const std::shared_ptr<SerialTab> s = board_.serial_here(&d, true);
    if (!s) return;
    const std::shared_ptr<StreamFrames> f = s->frames();
    if (!f) return status_.notify("This port's frames are not decoded: \"Decode the port's frames\xE2\x80\xA6\" (\\hj) chooses a decoder", 1);
    std::vector<FrameRow> rows;
    {
        std::lock_guard l(f->mu);
        rows = f->rows;
    }
    if (rows.empty()) return status_.notify("No " + f->name + " frames have come yet", 1);
    // (Its columns: each field's name, in the order they first come.)
    std::vector<std::string> cols;
    for (const FrameRow& r : rows)
        for (const auto& [k, v] : r.fields)
            if (std::ranges::find(cols, k.empty() ? std::string("frame") : k) == cols.end()) cols.push_back(k.empty() ? std::string("frame") : k);
    auto cell = [](std::string v) {
        if (v.find_first_of(",\"\n") == std::string::npos) return v;
        std::string q = "\"";
        for (const char c : v) q += c == '"' ? std::string("\"\"") : std::string(1, c);
        return q + "\"";
    };
    std::string csv = "seconds";
    for (const std::string& c : cols) csv += "," + cell(c);
    csv += ",crc\n";
    const u64 t0 = rows.front().ns;
    for (const FrameRow& r : rows) {
        char t[32];
        std::snprintf(t, sizeof t, "%.6f", static_cast<double>(r.ns - std::min(r.ns, t0)) / 1e9);
        csv += t;
        for (const std::string& c : cols) {
            std::string v;
            for (const auto& [k, val] : r.fields)
                if ((k.empty() ? std::string("frame") : k) == c) v = val;
            csv += "," + cell(v);
        }
        csv += r.crc_ok ? ",ok\n" : ",wrong\n";
    }
    const std::string dir = (cache_dir().empty() ? private_tmp() : cache_dir()) + "/frames";
    std::string why;
    (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
    std::string name = f->name + " frames.csv";
    for (char& c : name)
        if (c == '/') c = '_';
    const std::string path = dir + "/" + name;
    if (!fs_write(path, csv, &why)) return status_.notify("Cannot write " + path + ": " + why, 1);
    docs_.open_file(path);
}

// ---------------------------------------------------------------- macros

void EmbFeature::macro_pick() {
    Doc* d = nullptr;
    const std::shared_ptr<SerialTab> s = board_.serial_here(&d, true);
    if (!s || !d) return;
    EmbUi& ui = emb();
    ui.read_conf(workspace_.build_root());
    if (!ui.conf_why.empty()) return status_.notify(ui.conf_why, 1);
    if (ui.macros.empty()) return status_.notify("No macros: .blit/serial.json's \"macros\" names them ({\"name\": \"status\", \"send\": \"AT+STATUS?\\r\\n\", \"key\": \"F2\"})", 1);
    std::vector<std::string> items;
    std::vector<EmbUi::Macro> list = ui.macros;
    const u64 id = d->id;
    for (const EmbUi::Macro& m : list) {
        bool running = false;
        for (const EmbUi::Periodic& p : ui.periodic) running |= p.doc == id && p.name == m.name;
        std::string item = running ? "Stop sending " + m.name : m.name;
        if (!running && m.every) item += "  (every " + std::to_string(m.every) + " ms)";
        if (!m.key.empty()) item += "  " + m.key;
        items.push_back(item);
    }
    status_.choose("Send a macro", items, [this, id, list](int i) {
        if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
        Doc* at = docs_.find_doc(id);
        if (!at)
            for (const auto& [h, tab] : board_.serial_tabs())
                if (h->id == id) at = h;
        if (at) macro_send(*at, list[static_cast<size_t>(i)].name);
    });
}

// A macro sent to the port (one that repeats: started, or stopped).
void EmbFeature::macro_send(Doc& d, const std::string& name) {
    if (!status_.hardware_armed("send the macro " + name + " to the serial port")) return;
    const std::shared_ptr<SerialTab> port = serial_of(d);
    EmbUi& ui = emb();
    if (!port) return;
    const EmbUi::Macro* m = nullptr;
    for (const EmbUi::Macro& x : ui.macros)
        if (x.name == name) m = &x;
    if (!m) return;
    std::string bytes, why;
    if (!macro_bytes(m->send, &bytes, &why)) return status_.notify("Macro " + m->name + ": " + why, 1);
    if (m->every) {
        for (size_t i = 0; i < ui.periodic.size(); ++i)
            if (ui.periodic[i].doc == d.id && ui.periodic[i].name == m->name) {
                ui.periodic.erase(ui.periodic.begin() + static_cast<std::ptrdiff_t>(i));
                port->add_note("stopped sending " + m->name);
                return;
            }
        ui.periodic.push_back({d.id, m->name, bytes, static_cast<u64>(m->every) * 1'000'000, now_ns()});
        port->add_note("sending " + m->name + " every " + std::to_string(m->every) + " ms");
        return;
    }
    if (!port->is_open()) return status_.notify(port->name() + " is not open", 1);
    terms_.term_send(d, bytes);
    port->add_note("sent " + m->name);
}

bool EmbFeature::macro_key(const SDL_KeyboardEvent& k) {
    if (!docs_.front_doc() || !docs_.front_doc()->term) return false;
    const std::shared_ptr<SerialTab> port = serial_of(*docs_.front_doc());
    if (!port) return false;
    EmbUi& ui = emb();
    ui.read_conf(workspace_.build_root());
    if (ui.macros.empty()) return false;
    const std::string chord = lower_text(input_.chord_text(k.key, k.mod));
    for (const EmbUi::Macro& m : ui.macros)
        if (!m.key.empty() && lower_text(m.key) == chord) {
            panels_.key_taken();
            macro_send(*docs_.front_doc(), m.name);
            return true;
        }
    return false;
}

// ---------------------------------------------------------------- DWT's cycle count

void EmbFeature::cycles_start() {
    EmbUi& ui = emb();
    if (ui.counting) {
        ui.counting = false;
        return status_.notify("Cycles are no longer counted at each stop");
    }
    if (!debug_.board_stopped()) return status_.notify("Cycles are counted from a stop of a board's session: stop at the first line (a breakpoint), then count", 1);
    const BuildTask* c = build_.debug_board_config();
    ui.hz = c ? static_cast<double>(c->board.swo_cpu_hz) : 0;
    const u64 gen = ++ui.cycles_gen;
    cycles_zero([this, gen](bool ok, std::string out) {
        if (!embui_ || embui_->cycles_gen != gen) return;
        if (!ok) {
            embui_->counting = false;
            return status_.notify("DWT's cycle counter could not be started: " + out.substr(0, out.find('\n')), 1);
        }
        embui_->counting = true;
        embui_->cycles_said.clear();
        status_.notify("Counting cycles from here: at the next stop (F5 to the second line's breakpoint) their count is said, and counted again from there");
    });
    if (ui.hz <= 0)  // (the core's clock: SystemCoreClock, as CMSIS keeps it)
        debug_.debugger_line("print/u SystemCoreClock", [this, gen](bool ok, std::string out) {
            if (!embui_ || embui_->cycles_gen != gen || !ok) return;
            const size_t eq = out.find("= ");
            if (eq != std::string::npos) embui_->hz = std::strtod(out.c_str() + eq + 2, nullptr);
        });
}

// The counter started from zero (DEMCR's TRCENA, CYCCNT zeroed, DWT_CTRL's
// CYCCNTENA), then done(ok, what gdb said).
void EmbFeature::cycles_zero(std::function<void(bool, std::string)> done) {
    char cmd[256];
    // (gdb's memory map leaves the System Control Space out: it is let in.)
    debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
    std::snprintf(cmd, sizeof cmd, "set *(unsigned int*)0x%llX |= 0x01000000", static_cast<unsigned long long>(kDemcr));
    debug_.debugger_line(cmd, [](bool, std::string) {});
    std::snprintf(cmd, sizeof cmd, "set *(unsigned int*)0x%llX = 0", static_cast<unsigned long long>(kDwtCyccnt));
    debug_.debugger_line(cmd, [](bool, std::string) {});
    std::snprintf(cmd, sizeof cmd, "set *(unsigned int*)0x%llX |= 1", static_cast<unsigned long long>(kDwtCtrl));
    debug_.debugger_line(cmd, std::move(done));
}

// Whether two paths of this machine name the same file: the debugger's is
// the one the compiler saw, symbolic links resolved (on a Mac /tmp is
// /private/tmp), the editor's the one it was opened by.
static bool same_file(const std::string& a, const std::string& b) {
    if (a == b) return true;
    if (a.empty() || b.empty()) return false;
    char ra[PATH_MAX], rb[PATH_MAX];
    return ::realpath(a.c_str(), ra) && ::realpath(b.c_str(), rb) && std::strcmp(ra, rb) == 0;
}

// "Measure cycles over the selected lines", "…from this line", "…to this
// line" (which: 0, 1, 2): the lines chosen, and once both are, blit's own
// breakpoints put on them. At the stop at the first the counter starts
// and the program goes on by itself; at the second the count is said
// after that line, and the breakpoints go.
void EmbFeature::cycles_measure(int which) {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || d.term || d.hex) return status_.notify("Cycles are measured between two lines of a source file", 1);
    EmbUi& ui = emb();
    const Editor& ed = d.ed;
    const std::string path = full_path(ed.path);
    const i64 cur = static_cast<i64>(ed.buf.line_of(ed.cursor()));
    if (ui.measure_path != path) ui.measure_from = ui.measure_to = -1;
    ui.measure_path = path;
    if (which == 0) {
        if (!ed.has_selection()) return status_.notify("Select the lines to measure first: from the first to the last", 1);
        const u64 lo = std::min(ed.cursor(), ed.anchor()), hi = std::max(ed.cursor(), ed.anchor());
        u64 last = ed.buf.line_of(hi);
        if (last > ed.buf.line_of(lo) && hi == ed.buf.line_start(last)) --last;  // (a selection of whole lines ends at the next one's start)
        ui.measure_from = static_cast<i64>(ed.buf.line_of(lo));
        ui.measure_to = static_cast<i64>(last);
    } else if (which == 1) {
        ui.measure_from = cur;
    } else {
        ui.measure_to = cur;
    }
    if (ui.measure_from < 0 || ui.measure_to < 0)
        return status_.notify(ui.measure_from < 0 ? "Measuring to line " + std::to_string(cur + 1) + ": now choose the line it is from (Measure cycles from this line)"
                                          : "Measuring from line " + std::to_string(cur + 1) + ": now choose the line it is to (Measure cycles to this line)");
    if (ui.measure_from == ui.measure_to) {
        ui.measure_to = -1;
        return status_.notify("The two lines are the same line: choose another to measure to", 1);
    }
    debug_.debug_temp_clear();
    ui.temp_from = debug_.debug_temp_break(static_cast<u32>(ui.measure_from));
    ui.temp_to = debug_.debug_temp_break(static_cast<u32>(ui.measure_to));
    ui.measure_phase = 1;
    ++ui.measure_gen;
    const BuildTask* c = build_.debug_board_config();
    ui.hz = c ? static_cast<double>(c->board.swo_cpu_hz) : 0;
    const std::string lines = "line " + std::to_string(ui.measure_from + 1) + " to line " + std::to_string(ui.measure_to + 1);
    std::string at;
    u32 l = 0;
    if (debug_.board_stopped() && debug_.debug_stop_place(&at, &l) && same_file(at, path) && static_cast<i64>(l) == ui.measure_from + 1) return cycles_measure_begin();
    status_.notify("Measuring cycles from " + lines + ": counted from the stop at the first (F5 on to it), said at the second");
}

// Stopped on the first line: the counter started, and the program on to the second.
void EmbFeature::cycles_measure_begin() {
    EmbUi& ui = emb();
    const u64 gen = ui.measure_gen;
    // (blit's breakpoint on the first line taken away before going on: the
    // line may have other places that run again, such as a for loop's
    // back edge, and each stop there would add its halt and resume, some 35
    // to 45 cycles, to the count. Only the second line stops it now. The
    // user's own breakpoint there is left as it is.)
    if (ui.temp_from) debug_.debug_temp_drop(ui.measure_path, static_cast<u32>(ui.measure_from));
    ui.measure_again = 0;
    cycles_zero([this, gen](bool ok, std::string out) {
        if (!embui_ || embui_->measure_gen != gen || embui_->measure_phase != 1) return;
        if (!ok) {
            cycles_measure_end();
            return status_.notify("DWT's cycle counter could not be started: " + out.substr(0, out.find('\n')), 1);
        }
        embui_->measure_phase = 2;
        debug_.debug_command("continue");
    });
    if (ui.hz <= 0)
        debug_.debugger_line("print/u SystemCoreClock", [this, gen](bool ok, std::string out) {
            if (!embui_ || embui_->measure_gen != gen || !ok) return;
            const size_t eq = out.find("= ");
            if (eq != std::string::npos) embui_->hz = std::strtod(out.c_str() + eq + 2, nullptr);
        });
}

// The measurement over: blit's own breakpoints taken away.
void EmbFeature::cycles_measure_end() {
    if (!embui_) return;
    embui_->measure_phase = 0;
    embui_->measure_from = embui_->measure_to = -1;
    ++embui_->measure_gen;
    debug_.debug_temp_clear();
}

// A stop while measuring: on the first line, counting starts; on the
// second, what it came to.
void EmbFeature::cycles_measure_stop() {
    EmbUi& ui = *embui_;
    std::string at;
    u32 line = 0;
    if (!debug_.debug_stop_place(&at, &line) || !same_file(at, ui.measure_path)) return;
    // (Where blit's breakpoints are now: moved with the text, or by gdb to a line with code.)
    if (const std::vector<u32> temp = debug_.debug_temp_lines(ui.measure_path); ui.temp_from && ui.temp_to && temp.size() == 2) {
        const bool down = ui.measure_from < ui.measure_to;
        ui.measure_from = temp[down ? 0 : 1], ui.measure_to = temp[down ? 1 : 0];
    }
    const i64 l = static_cast<i64>(line) - 1;
    if (ui.measure_phase == 1 && l == ui.measure_from) return cycles_measure_begin();
    // (The first line again before the second, as in a loop around both or
    // a first line inside one: on, counting, rather than left stopped there.
    // The core's halts do not count: DWT's counter stands still while it is.)
    if (ui.measure_phase == 2 && l == ui.measure_from) {
        ++ui.measure_again;
        return debug_.debug_command("continue");
    }
    if (ui.measure_phase != 2 || l != ui.measure_to) return;
    const u64 gen = ui.measure_gen;
    const i64 from = ui.measure_from, to = ui.measure_to;
    const std::string path = ui.measure_path;
    const u32 again = ui.measure_again;
    debug_.read_memory(kDwtCyccnt, 4, [this, gen, from, to, path, again](std::string bytes, u64) {
        if (!embui_ || embui_->measure_gen != gen) return;
        cycles_measure_end();
        if (bytes.size() < 4) return status_.notify("DWT's cycle count could not be read", 1);
        u32 n = 0;
        for (int i = 3; i >= 0; --i) n = (n << 8) | static_cast<u8>(bytes[static_cast<size_t>(i)]);
        EmbUi& e = *embui_;
        e.note_path = path;
        e.note_line = to;
        e.note_text = cycles_words(n, e.hz) + " from line " + std::to_string(from + 1);  // (the count first: a long line's end leaves little room)
        e.note_font = ~0ull;
        // (Stops at the user's own breakpoint on the first line, while
        // counting: said, as each one's halt and resume is in the count.)
        const std::string stops = again ? ", with " + std::to_string(again) + (again == 1 ? " stop" : " stops") + " at your breakpoint on line " + std::to_string(from + 1) + " counted" : "";
        status_.notify("Line " + std::to_string(from + 1) + " to line " + std::to_string(to + 1) + ": " + cycles_words(n, e.hz) + stops);
        status_.redraw();
    });
}

// The last measurement's count after its second line, in each view of its file.
void EmbFeature::cycles_marks(FrameDesc& fd) {
    if (!embui_ || embui_->note_line < 0) return;
    EmbUi& ui = *embui_;
    if (ui.note_font != frame_.font().generation()) {
        TextBox box;
        box.resize(static_cast<u32>(ui.note_text.size()), 1);
        box.put(frame_.font(), 0, 0, ui.note_text, kInkAccent);
        ui.note_cells = box.cells;
        ui.note_font = frame_.font().generation();
    }
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* d = docs_.find_doc(g.doc);
        if (!d || d->ed.path.empty() || d->term || d->hex) continue;
        const u64 line = static_cast<u64>(ui.note_line);
        if (line < g.top_line || line >= g.bottom() || line >= d->ed.buf.line_count() || full_path(d->ed.path) != ui.note_path) continue;
        std::vector<GridNote>& notes = ui.note_views[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        const u64 start = d->ed.buf.line_start(line), stop = d->ed.line_end(line);
        notes.push_back({line, d->ed.col_between(start, stop) + 2, ui.note_cells.data(), static_cast<u32>(ui.note_cells.size())});
        g.notes = notes;
    }
}

void EmbFeature::cycles_stopped() {
    if (embui_ && embui_->measure_phase) cycles_measure_stop();
    if (!embui_ || !embui_->counting) return;
    const u64 gen = embui_->cycles_gen;
    debug_.read_memory(kDwtCyccnt, 4, [this, gen](std::string bytes, u64) {
        if (!embui_ || embui_->cycles_gen != gen || !embui_->counting) return;
        if (bytes.size() < 4) return status_.notify("DWT's cycle count could not be read", 1);
        u32 n = 0;
        for (int i = 3; i >= 0; --i) n = (n << 8) | static_cast<u8>(bytes[static_cast<size_t>(i)]);
        embui_->cycles_said = cycles_words(n, embui_->hz);
        status_.notify("Since the last stop: " + embui_->cycles_said);
        char cmd[96];
        std::snprintf(cmd, sizeof cmd, "set *(unsigned int*)0x%llX = 0", static_cast<unsigned long long>(kDwtCyccnt));
        debug_.debugger_line(cmd, [](bool, std::string) {});
    });
}

void EmbFeature::stopped(bool stopped) {
    if (!stopped) {
        if (embui_ && embui_->measure_phase) cycles_measure_end();  // (the session ended: blit's breakpoints go with it)
        return;
    }
    cycles_stopped();
    if (!embui_) return;
    if (embui_->gpio_doc && docs_.find_doc(embui_->gpio_doc)) gpio_show();
    if (embui_->clock_doc && docs_.find_doc(embui_->clock_doc)) clock_tree_show();
}

// ---------------------------------------------------------------- the DMA check

void EmbFeature::dma_check() {
    EmbUi& ui = emb();
    if (ui.dma_running) return status_.notify("The DMA buffers are being checked already");
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.board_config();
    if (!c) c = build_.run_config();
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("The DMA buffers are checked in a project on this machine: open its folder", 1);
    std::string elf = c ? (!c->board.elf.empty() ? c->board.elf : c->program) : std::string();
    if (!elf.empty() && elf[0] != '/') elf = root + "/" + elf;
    if (elf.empty() || fs_kind(elf) != 1) {
        // (No board's: the newest ELF the build made.)
        std::string best;
        i64 when = -1;
        for (const std::string& f : files_under(root, {".elf", ".axf"}, 5, 200))
            if (const i64 m = mtime_of(f); m > when) when = m, best = f;
        elf = best;
    }
    if (elf.empty()) return status_.notify("No firmware (.elf) is built yet: the DMA buffers' addresses are read from it", 1);
    const std::string chip = c ? lower_text(c->board.chip) : std::string();
    if (!chip.empty() && !chip.starts_with("stm32h7")) {
        ui.dma_said = "not checked: " + chip;
        if (ui.dma_id) build_.forget_problems(ui.dma_id);
        return status_.notify("The check knows only an STM32H7's RAMs and DMAs: " + c->board.chip + "'s buffers are not checked", 1);
    }
    {
        std::lock_guard l(ui.dma_mu);
        ui.dma_done = false;
        ui.dma_found.clear();
        ui.dma_why.clear();
    }
    ui.dma_running = true;
    status_.notify("Checking the DMA buffers in " + base_name(elf) + "\xE2\x80\xA6");
    std::shared_ptr<EmbUi> keep = embui_;
    ui.dma_th = std::jthread([keep, root, elf, known = !chip.empty()] {
        std::vector<DmaProblem> found;
        std::string why;
        bool assumed = false;
        std::shared_ptr<const Elf> e = Elf::read_file(elf, &why);
        if (!e) why = "Cannot read " + elf + ": " + why;
        else {
            std::map<std::string, DmaSymbol, std::less<>> syms;
            for (const ElfSymbol& s : e->symbols())
                if (s.type == 1 && s.size) syms[std::string(s.name)] = {s.value, s.size};
            // (The project's own sources: ST's drivers and middleware left out.)
            std::vector<std::pair<std::string, std::string>> sources;
            for (const std::string& f : files_under(root, {".c", ".cpp", ".cc"}, 8, 4000)) {
                if (!f.starts_with(root + "/") || !dma_own_source(std::string_view(f).substr(root.size() + 1))) continue;
                std::string text;
                if (fs_read(f, &text, 4u << 20) && (text.find("_DMA") != std::string::npos || text.find("HAL_MPU_ConfigRegion") != std::string::npos ||
                                                    text.find("SCB_") != std::string::npos || text.find(".Instance") != std::string::npos))
                    sources.emplace_back(f, std::move(text));
            }
            // (No board's chip given: the family the CubeMX project or the sources name.)
            if (!known) {
                std::set<std::string> families;
                for (const std::string& f : files_under(root, {".ioc", ".h", ".c", ".cpp", ".cc"}, 8, 4000)) {
                    if (f.find("/Drivers/") != std::string::npos || f.find("/Middlewares/") != std::string::npos) continue;
                    std::string text;
                    if (fs_read(f, &text, 4u << 20) && text.contains(f.ends_with(".ioc") ? "Mcu.Family" : "stm32"))
                        if (std::string family = stm32_family(text); !family.empty()) families.insert(std::move(family));
                }
                assumed = families.empty();
                if (!assumed && !families.contains("stm32h7")) {
                    std::string family = *families.begin();
                    for (char& ch : family) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    why = "The check knows only an STM32H7's RAMs and DMAs: this project is for an " + family + ", and its buffers are not checked";
                    sources.clear();
                }
            }
            std::vector<MpuRegion> mpu;
            CacheUse cache;
            std::map<std::string, std::string, std::less<>> handles;
            static const std::regex instance(R"((\w+)\.Instance\s*=\s*(\w+)\s*;)");
            for (const auto& [f, text] : sources) {
                for (const MpuRegion& r : mpu_regions(text)) mpu.push_back(r);
                cache_use(text, &cache);
                for (std::sregex_iterator it(text.begin(), text.end(), instance), end; it != end; ++it) handles[(*it)[1].str()] = (*it)[2].str();
            }
            for (const auto& [f, text] : sources) {
                const std::vector<DmaUse> uses = dma_uses(text);
                if (uses.empty()) continue;
                for (DmaProblem& p : blit::dma_check(f, uses, syms, mpu, cache, handles)) found.push_back(std::move(p));
            }
        }
        std::lock_guard l(keep->dma_mu);
        keep->dma_found = std::move(found);
        keep->dma_why = std::move(why);
        keep->dma_assumed = assumed;
        keep->dma_done = true;
        post_wake(Wake::kTerm);
    });
}

// ---------------------------------------------------------------- the clock tree and the GPIO pins

namespace {

// The CubeMX project in the folder (the one in front, else the folder's first).
std::string ioc_in(const std::string& root, const Doc* front) {
    if (front && front->ed.path.ends_with(".ioc")) return front->ed.path;
    if (root.empty() || is_remote(root)) return {};
    for (const FsEntry& e : fs_list(root))
        if (!e.dir && e.name.ends_with(".ioc")) return root + "/" + e.name;
    return {};
}

std::map<std::string, std::string, std::less<>> ioc_rcc(const std::string& path) {
    std::string text;
    if (path.empty() || !fs_read(path, &text, 16u << 20)) return {};
    return ioc_rcc_read(text);
}

}  // namespace

void EmbFeature::clock_tree_show() {
    EmbUi& ui = emb();
    const std::string ioc = ioc_in(workspace_.build_root(), docs_.front_doc());
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.board_config();
    const std::string chip = c ? lower_text(c->board.chip) : std::string();
    const bool live = debug_.board_stopped() && (chip.empty() || chip.starts_with("stm32h7"));
    if (ioc.empty() && !live) return status_.notify("No clock tree: no CubeMX project (.ioc) in the folder, and no STM32H7 board stopped to read RCC's registers from", 1);
    const std::map<std::string, std::string, std::less<>> rcc = ioc_rcc(ioc);
    const u64 gen = ++ui.clock_gen;
    auto fill = [this, ioc, rcc](const std::vector<std::string>& regs_lines, const std::string& regs_why) {
        EmbUi& u = emb();
        Doc* d = panels_.view_open(&u.clock_doc, "Clock tree");
        if (!d) return;
        TabText t;
        u.clock_lines.clear();
        if (!ioc.empty()) {
            t.line("CubeMX's settings (" + base_name(ioc) + ")", 3);
            const std::vector<std::string> lines = clock_tree_ioc(rcc);
            for (const std::string& l : lines) t.line("  " + l), u.clock_lines.push_back(l);
            if (lines.empty()) t.line("  (no RCC settings in it)", 4);
        }
        if (!regs_lines.empty() || !regs_why.empty()) {
            t.line("RCC's registers at the last stop", 3);
            for (const std::string& l : regs_lines) t.line("  " + l), u.clock_lines.push_back(l);
            if (!regs_why.empty()) t.line("  " + regs_why, 4);
        } else {
            t.line("RCC's registers are read at each stop of an STM32H7 board's session", 4);
        }
        if (!t.text.empty()) t.text.pop_back();
        panels_.view_fill(d->id, std::move(t.text), std::move(t.off), std::move(t.style), 0, 0);
    };
    if (!live) return fill({}, {});
    // (RCC at 0x58024400: CR, CFGR, the domains' dividers, the PLLs' sources and dividers.)
    constexpr u64 kRcc = 0x58024400;
    const double hse = std::strtod(rcc.contains("HSE_VALUE") ? rcc.at("HSE_VALUE").c_str() : "0", nullptr);
    debug_.read_memory(kRcc, 0x38, [this, gen, fill, hse](std::string bytes, u64) {
        if (!embui_ || embui_->clock_gen != gen) return;
        if (bytes.size() < 0x38) return fill({}, "RCC's registers could not be read");
        auto word = [&](size_t off) {
            u32 v = 0;
            for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<u8>(bytes[off + static_cast<size_t>(i)]);
            return v;
        };
        const std::map<std::string, u32, std::less<>> regs = {{"CR", word(0)},         {"CFGR", word(0x10)},     {"D1CFGR", word(0x18)}, {"D2CFGR", word(0x1C)},
                                                               {"D3CFGR", word(0x20)}, {"PLLCKSELR", word(0x28)}, {"PLLCFGR", word(0x2C)}, {"PLL1DIVR", word(0x30)}};
        fill(clock_tree_h7_regs(regs, hse), hse > 0 ? std::string() : "HSE's frequency is not known (no HSE_VALUE in a .ioc): what comes from it is not worked out");
    });
}

void EmbFeature::gpio_show() {
    EmbUi& ui = emb();
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.board_config();
    const std::string chip = c ? c->board.chip : std::string();
    Doc* d = panels_.view_open(&ui.gpio_doc, "GPIO");
    if (!d) return;
    auto show = [this](const std::string& why) {
        EmbUi& u = emb();
        Doc* t = u.gpio_doc ? docs_.find_doc(u.gpio_doc) : nullptr;
        if (!t) return;
        TabText tt;
        tt.line(u.gpio_lines.empty() ? "GPIO" : "GPIO at the last stop \xC2\xB7 r reads again", 3);
        for (const std::string& l : u.gpio_lines) tt.line(l, l.starts_with("P") && l.size() > 2 && l[2] == ' ' ? 0 : l.empty() ? 0 : 3);
        if (!why.empty()) tt.line(why, 4);
        if (!tt.text.empty()) tt.text.pop_back();
        const i64 at = static_cast<i64>(t->ed.buf.line_of(t->ed.cursor()));
        panels_.view_fill(t->id, std::move(tt.text), std::move(tt.off), std::move(tt.style), at, 0);
    };
    if (!debug_.board_stopped()) return show("No board is stopped: the pins are read at each stop (F5 starts a session)");
    if (!gpio_base(chip, 'A')) return show(chip.empty() ? "The board's chip is not known (its run configuration's chip): its GPIO's addresses are not" : "The GPIO's addresses of " + chip + " are not known");
    const u64 gen = ++ui.gpio_gen;
    auto ports = std::make_shared<std::vector<std::vector<std::string>>>(11);
    auto pending = std::make_shared<int>(0);
    const std::string lower = lower_text(chip);
    const char last = lower.starts_with("stm32h7") ? 'K' : 'I';
    for (char p = 'A'; p <= last; ++p) ++*pending;
    for (char p = 'A'; p <= last; ++p)
        debug_.read_memory(gpio_base(chip, p), 0x28, [this, gen, p, ports, pending, show](std::string bytes, u64) {
            if (!embui_ || embui_->gpio_gen != gen) return;
            if (bytes.size() >= 0x28) {
                auto word = [&](size_t off) {
                    u32 v = 0;
                    for (int i = 3; i >= 0; --i) v = (v << 8) | static_cast<u8>(bytes[off + static_cast<size_t>(i)]);
                    return v;
                };
                GpioRegs r;
                r.moder = word(0), r.otyper = word(4), r.ospeedr = word(8), r.pupdr = word(0xC), r.idr = word(0x10), r.odr = word(0x14), r.afrl = word(0x20), r.afrh = word(0x24);
                (*ports)[static_cast<size_t>(p - 'A')] = gpio_lines(p, r);
            }
            if (--*pending) return;
            EmbUi& u = *embui_;
            u.gpio_lines.clear();
            for (size_t i = 0; i < ports->size(); ++i) {
                if ((*ports)[i].empty()) continue;
                u.gpio_lines.push_back(std::string("Port ") + static_cast<char>('A' + i));
                for (const std::string& l : (*ports)[i]) u.gpio_lines.push_back("  " + l);
            }
            show(u.gpio_lines.empty() ? "No port could be read" : std::string());
        });
}

bool EmbFeature::key(const SDL_KeyboardEvent& k) {
    if (!embui_ || !docs_.front_doc()) return false;
    EmbUi& ui = *embui_;
    const u64 id = docs_.front_doc()->id;
    if (id != ui.gpio_doc && id != ui.clock_doc) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) return false;
    if (!panels_.view_keys()) return false;
    if (k.key != SDLK_R) return false;
    panels_.key_taken();
    if (id == ui.gpio_doc) gpio_show();
    else clock_tree_show();
    return true;
}

// ---------------------------------------------------------------- permissions (Linux)

void EmbFeature::perms_check() {
    EmbUi& ui = emb();
#ifndef __linux__
    status_.notify("Probes and serial ports need no udev rules or groups here: that is Linux's");
    (void)ui;
#else
    std::vector<std::string> out;
    std::vector<std::string> fixes;
    // (The groups this process is in, by name.)
    std::vector<std::string> mine;
    gid_t gids[256];
    const int n = ::getgroups(256, gids);
    for (int i = 0; i < n; ++i)
        if (const struct group* g = ::getgrgid(gids[i])) mine.emplace_back(g->gr_name);
    if (const struct group* g = ::getgrgid(::getgid())) mine.emplace_back(g->gr_name);
    auto in = [&](const std::string& g) { return std::ranges::find(mine, g) != mine.end(); };
    auto exists = [](const char* g) { return ::getgrnam(g) != nullptr; };
    const char* usb_root = std::getenv("BLIT_USB_ROOT");
    const std::string sys = usb_root && *usb_root ? usb_root : "/sys/bus/usb/devices";
    const char* dev_env = std::getenv("BLIT_USB_DEV");
    const std::string dev = dev_env && *dev_env ? dev_env : "/dev";
    const char* rules_env = std::getenv("BLIT_UDEV_RULES");
    const std::string rules_dir = rules_env && *rules_env ? rules_env : "/etc/udev/rules.d";
    std::string installed;
    std::vector<std::string> rule_dirs = {rules_dir};
    if (!rules_env || !*rules_env) rule_dirs.insert(rule_dirs.end(), {"/lib/udev/rules.d", "/usr/lib/udev/rules.d"});
    for (const std::string& d : rule_dirs)
        for (const FsEntry& e : fs_list(d)) {
            std::string text;
            if (!e.dir && e.name.ends_with(".rules") && fs_read(d + "/" + e.name, &text, 1u << 20)) installed += lower_text(text);
        }
    // Probes and serial adapters plugged in now.
    out.emplace_back("#Plugged in");
    bool any = false, missing_rule = false;
    for (const FsEntry& e : fs_list(sys)) {
        if (e.name.find(':') != std::string::npos) continue;
        std::string vid, pid, busnum, devnum, product;
        const std::string at = sys + "/" + e.name;
        if (!fs_read(at + "/idVendor", &vid) || !fs_read(at + "/idProduct", &pid)) continue;
        auto trim = [](std::string& s) {
            while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
        };
        trim(vid), trim(pid);
        std::string name = udev_rule_for(vid, pid);
        if (name.empty()) continue;
        name = name.substr(0, name.find(':'));  // (its maker: the product is said after)
        any = true;
        fs_read(at + "/busnum", &busnum), fs_read(at + "/devnum", &devnum), fs_read(at + "/product", &product);
        trim(busnum), trim(devnum), trim(product);
        char node[64] = "";
        if (!busnum.empty() && !devnum.empty()) std::snprintf(node, sizeof node, "/bus/usb/%03d/%03d", std::atoi(busnum.c_str()), std::atoi(devnum.c_str()));
        const std::string path = node[0] ? dev + node : std::string();
        const bool rule = installed.find("\"" + lower_text(vid) + "\"") != std::string::npos;
        std::string l = name + " (" + vid + ":" + pid + (product.empty() ? "" : ", " + product) + ")";
        if (!path.empty() && fs_kind(path) == 1) l += ::access(path.c_str(), R_OK | W_OK) == 0 ? ": yours to open" : ": not yours to open (" + path + ")";
        if (!rule) l += "; no udev rule gives it to you", missing_rule = true;
        out.push_back("  " + l);
    }
    if (!any) out.emplace_back("  (no probe or serial adapter blit knows is plugged in)");
    // Serial ports.
    out.emplace_back("#Serial ports");
    bool port_denied = false;
    std::string port_group;
    for (const FsEntry& e : fs_list(dev)) {
        if (!e.name.starts_with("ttyACM") && !e.name.starts_with("ttyUSB")) continue;
        const std::string p = dev + "/" + e.name;
        struct stat st{};
        std::string group;
        if (::stat(p.c_str(), &st) == 0)
            if (const struct group* g = ::getgrgid(st.st_gid)) group = g->gr_name;
        const bool ok = ::access(p.c_str(), R_OK | W_OK) == 0;
        if (!ok) port_denied = true, port_group = group;
        out.push_back("  " + e.name + (group.empty() ? "" : " (group " + group + ")") + (ok ? ": yours to open" : ": not yours to open"));
    }
    if (out.back() == "#Serial ports") out.emplace_back("  (none)");
    // Groups.
    out.emplace_back("#Groups");
    std::vector<std::string> want;
    const std::string serial_group = !port_group.empty() ? port_group : exists("dialout") ? "dialout" : exists("uucp") ? "uucp" : "dialout";
    for (const std::string& g : {serial_group, std::string("plugdev")}) {
        if (g == "plugdev" && !exists("plugdev")) continue;
        const bool yes = in(g);
        out.push_back("  " + g + (yes ? ": you are in it" : ": you are not in it") + (g == serial_group ? " (serial ports)" : " (USB devices, by the rules)"));
        if (!yes) want.push_back(g);
    }
    // What to do.
    const std::string rules_path = (cache_dir().empty() ? private_tmp() : cache_dir()) + "/60-blit-probes.rules";
    std::string why;
    const std::string rules = udev_rules_text(serial_group, exists("plugdev"));
    const bool rules_kept = fs_write(rules_path, rules, &why);
    out.emplace_back("#What to run");
    if ((missing_rule || !any) && !rules_kept) {
        // (Nothing to copy: the rules are below, to be saved by hand.)
        out.push_back("  the rules could not be written to " + rules_path + " (" + why + "): save the rules below as /etc/udev/rules.d/60-blit-probes.rules, then");
        out.emplace_back("  sudo udevadm control --reload-rules && sudo udevadm trigger");
    } else if (missing_rule || !any) {
        out.push_back("  sudo cp " + sh_word(rules_path) + " /etc/udev/rules.d/");
        out.emplace_back("  sudo udevadm control --reload-rules && sudo udevadm trigger");
        fixes.emplace_back("rules");
    }
    if (!want.empty()) {
        std::string list;
        for (const std::string& g : want) list += (list.empty() ? "" : ",") + g;
        out.push_back("  sudo usermod -aG " + list + " $USER");
        out.emplace_back("  (then log out and in again: a group joined counts from the next login)");
        fixes.emplace_back("groups");
    }
    if (fixes.empty() && !port_denied) out.emplace_back("  nothing: what is plugged in is yours to open");
    out.emplace_back("#The rules (" + rules_path + ")");
    for (std::string_view r = rules; !r.empty();) {
        const size_t nl = std::min(r.find('\n'), r.size());
        out.push_back("  " + std::string(r.substr(0, nl)));
        r.remove_prefix(std::min(nl + 1, r.size()));
    }
    ui.perms = out;
    Doc* d = panels_.view_open(&ui.perms_doc, "Permissions");
    if (!d) return;
    TabText t;
    for (const std::string& l : out) {
        if (l.starts_with('#')) t.line(l.substr(1), 3);
        else t.line(l, l.find("not ") != std::string::npos || l.find("no udev") != std::string::npos ? 0 : l.starts_with("  (") ? 4 : 0);
    }
    if (!t.text.empty()) t.text.pop_back();
    panels_.view_fill(d->id, std::move(t.text), std::move(t.off), std::move(t.style), 0, 0);
#endif
}

// ---------------------------------------------------------------- CubeMX's USER CODE blocks

namespace {

bool generated(const Doc& d) { return !d.ed.path.empty() && !d.term && (d.ed.path.ends_with(".c") || d.ed.path.ends_with(".h") || d.ed.path.ends_with(".cpp")); }

}  // namespace

// (A file's blocks, made again when its text has changed; a file that had
// none when first seen is not read again.)
const std::vector<std::pair<u32, u32>>& EmbFeature::EmbUi::blocks_for(const Doc& d) {
    Blocks& b = blocks[d.id];
    if (b.any && b.rev != d.ed.revision()) {
        b.rev = d.ed.revision();
        b.runs.clear();
        if (d.ed.buf.size() < (4u << 20)) {
            const std::string text = d.ed.buf.text(0, d.ed.buf.size());
            if (text.find("USER CODE BEGIN") != std::string::npos) b.runs = user_code_blocks(text);
        }
        b.any = !b.runs.empty();
    }
    return b.runs;
}

void EmbFeature::doc_closed(u64 doc) {
    if (!embui_) return;
    embui_->blocks.erase(doc);
    std::erase(embui_->warned, doc);
}

// (line ~0: a number that changes whenever the file's marks may have.)
u32 EmbFeature::cubemx_gutter(const Doc& d, u64 line) {
    if (!generated(d)) return 0;
    EmbUi& ui = emb();
    if (const auto it = ui.blocks.find(d.id); it != ui.blocks.end() && !it->second.any) return 0;
    const std::vector<std::pair<u32, u32>>& runs = ui.blocks_for(d);
    if (line == ~0ull) return runs.empty() ? 0 : static_cast<u32>(d.ed.revision() * 2 + 1);
    const auto it = std::upper_bound(runs.begin(), runs.end(), line, [](u64 l, const auto& r) { return l < r.first; });
    if (it == runs.begin() || line > (it - 1)->second) return 0;
    return (frame_.font().glyph(0x2502) & (Font::kWide - 1)) | (kInkAdded << kCellInkShift);
}

// An edit of a file CubeMX generates, outside its USER CODE blocks: the
// next generation takes it away, which is said, once a file.
void EmbFeature::cubemx_edited(Doc& d, u64 start) {
    if (!generated(d)) return;
    EmbUi& ui = emb();
    const u64 rev = d.ed.revision();
    const bool edited = ui.seen_doc == d.id && ui.seen_rev != rev;
    if (ui.seen_doc != d.id || ui.seen_rev != rev) {
        // (Only the text of a file that has blocks is read: its revision first seen, then each change.)
        if (const auto it = ui.blocks.find(d.id); it != ui.blocks.end() && !it->second.any) {
            ui.seen_doc = d.id, ui.seen_rev = rev;
            return;
        }
        const std::vector<std::pair<u32, u32>>& blocks = ui.blocks_for(d);
        ui.seen_doc = d.id, ui.seen_rev = rev;
        if (!edited || blocks.empty() || std::ranges::find(ui.warned, d.id) != ui.warned.end()) return;
        const u64 line = d.ed.buf.line_of(std::min(start, d.ed.buf.size()));
        for (const auto& [a, b] : blocks)
            if (line >= a && line <= b) return;
        ui.warned.push_back(d.id);
        status_.notify(base_name(d.ed.path) + " is CubeMX's: what is outside its USER CODE BEGIN and END lines goes when it generates the code again (\"Preview CubeMX's generation\" shows what would change)", 1);
    }
}

void EmbFeature::cubemx_preview() {
    const std::string root = workspace_.build_root();
    const std::string ioc = ioc_in(root, docs_.front_doc());
    if (ioc.empty()) return status_.notify("No CubeMX project (.ioc) in front, nor in the folder", 1);
    const std::string exe = [] {
        if (const char* e = std::getenv("BLIT_CUBEMX"); e && *e) return std::string(e);
        return std::string();
    }();
    std::string program = exe;
    if (program.empty()) {
        const char* h = std::getenv("HOME");
        const std::string home = h && *h ? h : "";
        for (const std::string& p : {home + "/STM32CubeMX/STM32CubeMX", std::string("/Applications/STMicroelectronics/STM32CubeMX.app/Contents/MacOs/STM32CubeMX"),
                                     std::string("/opt/st/stm32cubemx/STM32CubeMX"), std::string("/usr/local/STMicroelectronics/STM32Cube/STM32CubeMX/STM32CubeMX")})
            if (::access(p.c_str(), X_OK) == 0) program = p;
        if (program.empty()) program = "STM32CubeMX";
    }
    // (A copy of the project's .ioc, generated in a folder of its own; then
    // compared with the project's, its drivers and middleware left out.)
    const std::string dir = (cache_dir().empty() ? private_tmp() : cache_dir()) + "/cubemx/preview-" + std::to_string(::getpid());
    const std::string proj = parent_of(ioc);
    std::string name = base_name(ioc);
    name = name.substr(0, name.size() - 4);
    if (name.find_first_of("\n\"") != std::string::npos || dir.find_first_of("\n\"") != std::string::npos) return status_.notify("CubeMX's scripts cannot name " + ioc + ": it has a quote mark or a line's end in it", 1);
    std::string why;
    (void)fs_mkdirs(dir, &why);  // (what is made in it says if this failed)
    const std::string copy = dir + "/" + name + "/" + name + ".ioc";
    (void)fs_mkdirs(dir + "/" + name, &why);  // (what is made in it says if this failed)
    std::string text;
    if (!fs_read(ioc, &text, 16u << 20) || !fs_write(copy, text, &why)) return status_.notify("Cannot copy " + ioc + " to " + copy, 1);
    const std::string script = dir + "/generate.txt";
    if (!fs_write(script, "config load " + (copy.find(' ') != std::string::npos ? "\"" + copy + "\"" : copy) + "\nproject generate\nexit\n", &why)) return status_.notify("Cannot write CubeMX's script: " + why, 1);
    // (The generated files the project has: their USER CODE kept by CubeMX
    // only in its own copy, so the project's are copied in first, as CubeMX would find them.)
    const std::string cmd = "for d in Core Inc Src; do [ -d " + sh_word(proj) + "/$d ] && cp -R " + sh_word(proj) + "/$d " + sh_word(dir + "/" + name) + "/; done; " + sh_word(program) +
                            " -q " + sh_word(script) + " && diff -ru -x Drivers -x Middlewares -x '*.ioc' -x '.*' -x build -x Debug -x Release " + sh_word(proj) + " " +
                            sh_word(dir + "/" + name) + " | grep -vF -e " + sh_word("Only in " + proj + ":") + " -e " + sh_word("Only in " + proj + "/") + "; printf '%s\\n' " +
                            sh_word("Generated into " + dir + "/" + name + ": what differs is above");
    tasks_.run_command(proj, cmd, "CubeMX: preview the generation");
}

// ---------------------------------------------------------------- linker scripts

namespace {

bool is_ldscript(const Doc& d) { return d.ed.path.ends_with(".ld") || d.ed.path.ends_with(".lds") || d.ed.path.ends_with(".ld.in") || d.ed.path.ends_with(".x"); }

std::string word_at(const Doc& d, u64 off, u64* start = nullptr) {
    const Buffer& b = d.ed.buf;
    u64 w0 = off, w1 = off;
    char c;
    auto ident = [](char x) { return std::isalnum(static_cast<unsigned char>(x)) || x == '_' || x == '.' || x == '$'; };
    while (w0 > 0 && off - w0 < 200 && b.read(w0 - 1, &c, 1) == 1 && ident(c)) --w0;
    while (w1 < b.size() && w1 - off < 200 && b.read(w1, &c, 1) == 1 && ident(c)) ++w1;
    if (start) *start = w0;
    return b.text(w0, w1 - w0);
}

}  // namespace

bool EmbFeature::ldscript_outline() {
    Doc& d = *docs_.front_doc();
    if (!is_ldscript(d)) return false;
    std::vector<LspSymbol> list;
    const std::vector<LdItem> items = ldscript_items(d.ed.buf.text(0, d.ed.buf.size()));
    bool regions = false, sections = false;
    for (const LdItem& it : items) {
        if (it.kind == 'y') continue;
        LspSymbol y;
        if (it.kind == 'r' && !regions) {
            regions = true;
            LspSymbol h;
            h.name = "MEMORY", h.kind = 0, h.depth = 0, h.line = it.line, h.offset = it.offset;
            list.push_back(h);
        }
        if (it.kind == 's' && !sections) {
            sections = true;
            LspSymbol h;
            h.name = "SECTIONS", h.kind = 0, h.depth = 0, h.line = it.line, h.offset = it.offset;
            list.push_back(h);
        }
        y.name = it.kind == 'r' ? it.name + "  " + it.origin + ", " + it.length : it.name + (it.region.empty() ? "" : "  > " + it.region) + (it.load.empty() ? "" : " AT> " + it.load);
        y.kind = 0;
        y.depth = 1;
        y.line = it.line;
        y.offset = it.offset;
        list.push_back(std::move(y));
    }
    if (list.empty()) return (code_.outline_docked() ? code_.outline_show({}, ~0ull) : status_.notify("No MEMORY or SECTIONS here")), true;
    code_.outline_show(std::move(list), ~0ull);
    return true;
}

bool EmbFeature::ldscript_definition() {
    Doc& d = *docs_.front_doc();
    if (!is_ldscript(d)) return false;
    const std::string w = word_at(d, d.ed.cursor());
    if (w.empty()) return false;
    for (const LdItem& it : ldscript_items(d.ed.buf.text(0, d.ed.buf.size())))
        if (it.name == w) {
            input_.jump_record();
            d.ed.move_to(it.offset, false);
            layout_.cursor_shown_jump();
            return true;
        }
    status_.notify(w + " is not defined in this script", 1);
    return true;
}

// (The newest map beside the board's ELF, else under the folder: each region's use.)
static std::vector<SizeRegion> map_regions(const std::string& root, const BuildTask* c) {
    std::string elf = c ? (!c->board.elf.empty() ? c->board.elf : c->program) : std::string();
    if (!elf.empty() && elf[0] != '/') elf = root + "/" + elf;
    std::vector<std::string> maps;
    if (!elf.empty()) maps = files_under(parent_of(elf), {".map"}, 1, 50);
    if (maps.empty() && !root.empty() && !is_remote(root)) maps = files_under(root, {".map"}, 5, 200);
    std::string best;
    i64 when = -1;
    for (const std::string& m : maps)
        if (const i64 t = mtime_of(m); t > when) when = t, best = m;
    std::string text, why;
    SizeTree tree;
    if (best.empty() || !fs_read(best, &text, 64u << 20) || !size_from_map(text, nullptr, &tree, &why)) return {};
    return tree.regions;
}

std::vector<std::string> EmbFeature::ldscript_hover(u64 off) {
    Doc& d = *docs_.front_doc();
    if (!is_ldscript(d)) return {};
    const std::string w = word_at(d, off);
    if (w.empty()) return {};
    const std::vector<LdItem> items = ldscript_items(d.ed.buf.text(0, d.ed.buf.size()));
    const LdItem* it = nullptr;
    for (const LdItem& x : items)
        if (x.name == w) it = &x;
    if (!it) return {};
    std::vector<std::string> said;
    if (it->kind == 'r') {
        said.push_back(it->name + (it->attrs.empty() ? "" : " (" + it->attrs + ")") + ": a memory region");
        if (it->known) {
            char b[160];
            std::snprintf(b, sizeof b, "origin 0x%08llX, length %s, to 0x%08llX", static_cast<unsigned long long>(it->origin_v), size_words(it->length_v).c_str(),
                          static_cast<unsigned long long>(it->origin_v + it->length_v));
            said.emplace_back(b);
        } else {
            said.push_back("origin " + it->origin + ", length " + it->length);
        }
        const BuildTask* c = build_.debug_board_config();
        if (!c) c = build_.board_config();
        for (const SizeRegion& r : map_regions(workspace_.build_root(), c))
            if (r.name == it->name && r.length) {
                char b[160];
                std::snprintf(b, sizeof b, "used %s of %s (%.1f%%) by the newest map; %s free", size_words(r.used).c_str(), size_words(r.length).c_str(),
                              100.0 * static_cast<double>(r.used) / static_cast<double>(r.length), size_words(r.length > r.used ? r.length - r.used : 0).c_str());
                said.emplace_back(b);
            }
        std::string in;
        for (const LdItem& s : items)
            if (s.kind == 's' && (s.region == it->name || s.load == it->name)) in += (in.empty() ? "" : ", ") + s.name + (s.load == it->name && s.region != it->name ? " (loaded from)" : "");
        if (!in.empty()) said.push_back("sections: " + in);
    } else if (it->kind == 's') {
        said.push_back(it->name + ": an output section");
        if (!it->region.empty()) said.push_back("placed in " + it->region + (it->load.empty() ? "" : ", loaded from " + it->load + " (copied at start)"));
    } else {
        said.push_back(it->name + " = " + it->value);
        said.emplace_back("a symbol the script defines (line " + std::to_string(it->line + 1) + ")");
    }
    return said;
}

// Completion in a linker script: the regions, sections and symbols it
// defines (what each is, as detail), then GNU ld's commands and functions.
void EmbFeature::ldscript_completions(std::vector<CompletionItem>* out) {
    const Doc& d = *docs_.front_doc();
    if (!is_ldscript(d)) return;
    std::vector<std::string> seen;
    auto add = [&](const std::string& label, const std::string& detail, u8 kind) {
        if (label.empty() || std::ranges::find(seen, label) != seen.end()) return;
        seen.push_back(label);
        CompletionItem it;
        it.label = it.filter = it.insert = label;
        it.detail = detail;
        it.kind = kind;
        out->push_back(std::move(it));
    };
    for (const LdItem& it : ldscript_items(d.ed.buf.text(0, d.ed.buf.size()))) {
        if (it.kind == 'r') add(it.name, "region " + it.origin + ", " + it.length, 9);   // (Module)
        else if (it.kind == 's') add(it.name, "section" + (it.region.empty() ? std::string() : " > " + it.region), 22);  // (Struct)
        else add(it.name, "= " + it.value, 6);  // (Variable)
    }
    static constexpr std::string_view kWords[] = {"MEMORY", "SECTIONS", "ENTRY", "PROVIDE", "PROVIDE_HIDDEN", "KEEP", "ALIGN", "ORIGIN", "LENGTH", "ADDR",
                                                  "LOADADDR", "SIZEOF", "DEFINED", "ASSERT", "INCLUDE", "OUTPUT_FORMAT", "OUTPUT_ARCH", "SEARCH_DIR", "GROUP",
                                                  "INPUT", "NOLOAD", "SORT", "SORT_BY_NAME", "SORT_BY_ALIGNMENT", "FILL", "BYTE", "SHORT", "LONG", "QUAD",
                                                  "ABSOLUTE", "MAX", "MIN", "AT", "COPY", "INFO", "DISCARD", "EXCLUDE_FILE", "INSERT", "AFTER", "BEFORE"};
    for (const std::string_view w : kWords) add(std::string(w), "ld", 14);  // (Keyword)
}

// ---------------------------------------------------------------- for the tests

std::string EmbFeature::dump(const std::string& what) {
    if (what == "dma") return !embui_ ? "none" : embui_->dma_running ? "running" : embui_->dma_said;
    if (what == "measure") {
        if (!embui_) return "none";
        const EmbUi& e = *embui_;
        std::string out = "phase " + std::to_string(e.measure_phase) + " from " + std::to_string(e.measure_from + 1) + " to " + std::to_string(e.measure_to + 1) + " | breaks";
        for (const u32 l : debug_.debug_temp_lines(e.measure_path)) out += " " + std::to_string(l + 1);
        if (e.note_line >= 0) out += " | note " + std::to_string(e.note_line + 1) + ": " + e.note_text;
        return out;
    }
    if (what == "cycles") return !embui_ ? "none" : std::string(embui_->counting ? "counting" : "off") + (embui_->cycles_said.empty() ? "" : " | " + embui_->cycles_said);
    auto tab = [this](u64 id) {
        Doc* d = id ? docs_.find_doc(id) : nullptr;
        if (!d) return std::string("no tab");
        std::string out = d->ed.buf.text(0, d->ed.buf.size());
        for (char& c : out)
            if (c == '\n') c = '|';
        return out;
    };
    if (what == "gpio") return tab(embui_ ? embui_->gpio_doc : 0);
    if (what == "clock") return tab(embui_ ? embui_->clock_doc : 0);
    if (what == "perms") return tab(embui_ ? embui_->perms_doc : 0);
    if (what == "frames") {
        const std::shared_ptr<SerialTab> s = board_.serial_here(nullptr, false);
        const std::shared_ptr<StreamFrames> f = s ? s->frames() : nullptr;
        if (!f) return "no frames";
        std::lock_guard l(f->mu);
        std::string out = f->name + " " + std::to_string(f->total);
        for (const FrameRow& r : f->rows) out += " | " + frame_row_words(f->name, r);
        return out;
    }
    if (what == "blocks") {
        std::string out;
        if (docs_.front_doc())
            for (const auto& [a, b] : emb().blocks_for(*docs_.front_doc())) out += std::to_string(a + 1) + "-" + std::to_string(b + 1) + " ";
        return out.empty() ? "none" : out;
    }
    if (what == "hover") {
        std::string out;
        if (docs_.front_doc())
            for (const std::string& l : ldscript_hover(docs_.front_doc()->ed.cursor())) out += (out.empty() ? "" : " | ") + l;
        return out.empty() ? "none" : out;
    }
    return "embdump: dma, cycles, gpio, clock, perms, frames, blocks, hover";
}

}  // namespace blit
