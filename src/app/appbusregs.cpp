// A design's registers and its bus (docs/hdl.md, "Registers on the bus"):
// the project's register maps read into one address space (regspace.hpp), on
// a worker, again when a file of theirs has changed. From a register
// macro in the firmware to the flip-flops named for it and its line in the
// map, and from any of those, or a transfer in the waves, to the firmware
// that uses it (regsource.hpp, regrtl.hpp). And a tab of the registers,
// read and written over a bridge from JTAG to the bus (busbridge.hpp) with
// no CPU running: Vivado's session, a server over TCP, or commands of the
// project's own, one conversation at a time.
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <map>
#include <semaphore>
#include <set>

#include "appbusregs.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "hdlindex.hpp"
#include "regrtl.hpp"
#include "regsource.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "tcpclient.hpp"
#include "vim.hpp"
#include "wake.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

RegMacros header_macros(const std::string& path, std::vector<std::string> includes, const std::string& root, std::stop_token stop);  // (appregs.cpp)

namespace {

constexpr u64 kLookNs = 5'000'000'000;    // the maps looked at again for the waves no more often than this
constexpr size_t kMostFiles = 4000;       // of maps, of firmware
constexpr size_t kMostText = 64u << 20;   // of firmware read for its registers
constexpr int kAnswerMs = 5000;           // a server's connection, and each answer of it

std::string hex(u64 v, u32 bits) { return hex_u64(v, static_cast<int>(std::max(1u, (std::min(bits, 64u) + 3) / 4))); }

bool c_family(const std::string& lang) { return lang == "c" || lang == "cpp" || lang == "objc" || lang == "objcpp"; }

std::string config_path(const std::string& root) { return root + "/.blit/registers.json"; }

// A value typed for a register or a field: 0x13, 0b1, 19, or a value's name.
bool value_typed(const std::string& typed, u32 bits, const SvdField* f, u64* v, std::string* why) {
    std::string s;
    for (const char c : typed)
        if (c != '_' && c != ' ') s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (f)
        for (const SvdValue& n : f->values)
            if (std::string name = n.name; std::ranges::equal(name, typed, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); })) return *v = n.value, true;
    const int base = s.starts_with("0x") ? 16 : s.starts_with("0b") ? 2 : 10;
    const std::string digits = base == 10 ? s : s.substr(2);
    char* end = nullptr;
    errno = 0;
    *v = std::strtoull(digits.c_str(), &end, base);
    if (digits.empty() || *end || digits[0] == '-' || errno) return *why = "Not a number: " + typed, false;
    if (bits < 64 && *v >> bits) return *why = typed + " does not fit in " + std::to_string(bits) + (bits == 1 ? " bit" : " bits"), false;
    return true;
}

// LiteX's server asked, and its answer waited for, on a worker.
std::vector<BusWord> serve(const std::string& host, int port, std::vector<BusWord> words, std::stop_token stop, std::string* why) {
    auto news = std::make_shared<std::counting_semaphore<>>(0);
    TcpClient tcp(host, port, kAnswerMs, [news] { news->release(); });
    const std::string where = host + ":" + std::to_string(port);
    EtherboneAnswer answer(words);
    const std::string ask = etherbone_ask(words);
    bool sent = false;
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kAnswerMs);
    for (;;) {
        const TcpClient::Look l = tcp.take();
        if (!l.data.empty()) answer.feed(l.data), until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kAnswerMs);
        if (l.state == TcpClient::kOpen && !sent) tcp.send(ask), sent = true;
        else if (sent && l.unsent == 0 && answer.done()) return answer.words();
        if (l.state == TcpClient::kClosed) return *why = sent ? where + " closed the connection: " + l.why : "No server at " + where + " (" + l.why + "): s starts it", words;
        if (stop.stop_requested()) return *why = "stopped", words;
        if (std::chrono::steady_clock::now() > until) return *why = where + (sent ? " does not answer: is the board connected, and the design in it one with a bridge?" : " cannot be reached"), words;
        (void)news->try_acquire_for(std::chrono::milliseconds(50));
    }
}

}  // namespace

std::vector<std::string> register_files(const std::string& root, std::initializer_list<std::string_view> ends) {
    if (!is_remote(root)) return files_under(root, ends, 10, kMostFiles);
    std::string names, text;
    for (const std::string_view e : ends) names += (names.empty() ? "-name '*" : " -o -name '*") + std::string(e) + "'";
    std::vector<std::string> out;
    if (!fs_run(root, "find . -maxdepth 11 -type f \\( " + names + " \\) -not -path '*/.*' -not -path '*/node_modules/*' | sort | head -n " + std::to_string(kMostFiles), &text, 20'000)) return out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        if (nl > at + 2 && text.compare(at, 2, "./") == 0) out.push_back(root + "/" + text.substr(at + 2, nl - at - 2));
        at = nl + 1;
    }
    return out;
}

struct BusRegsFeature::BusUi {
    // The maps, as last read.
    std::string root;
    std::shared_ptr<const RegSpace> space;
    std::map<std::string, i64> stamps;
    std::vector<std::string> files;
    u64 looked_ns = 0;
    bool looking = false;
    int working = 0;  // (jobs under way for a jump)
    std::vector<std::function<void()>> then;

    // The tab.
    u64 doc = 0;
    std::set<std::string> open;
    struct Value {
        u64 now = 0;
        bool have = false, changed = false;
        std::string why;  // (it was not read)
    };
    std::map<std::string, Value> values;  // by the register's full name
    struct Row {
        const SvdPeripheral* peripheral = nullptr;
        const SvdRegister* reg = nullptr;
        const SvdField* field = nullptr;
    };
    std::vector<Row> rows;                       // a line each
    std::shared_ptr<const RegSpace> rows_of;     // (what they point into)
    std::string said;
    bool said_error = false;

    // What is asked of the bridge, one after another.
    struct Talk {
        std::vector<BusWord> words;
        std::function<void(std::vector<BusWord>, const std::string&)> then;
    };
    std::deque<Talk> talks;
    bool talking = false;
};

// What the cursor is on, as registers (several: a signal of a module used
// more than once), and which side of the bus it was found on.
struct BusRegsFeature::Found {
    std::shared_ptr<const RegSpace> space;
    std::vector<RegSpace::At> regs;
    enum From : u8 { kElsewhere, kRtl, kMap, kFirmware } from = kElsewhere;
};


BusRegsFeature::BusRegsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, DeviceAccess& devices,
                               BuildAccess& build, LayoutAccess& layout)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), devices_(devices), build_(build), layout_(layout),
      ui_(std::make_unique<BusUi>()) {}
BusRegsFeature::~BusRegsFeature() = default;

// ---------------------------------------------------------------- the maps

// The project's maps read, if their files are not as they were, then `then`.
void BusRegsFeature::look(std::function<void()> then) {
    BusUi& u = *ui_;
    const std::string root = workspace_.build_root();
    if (then) u.then.push_back(std::move(then));
    if (u.looking) return;
    if (root != u.root) u.space.reset(), u.stamps.clear(), u.files.clear(), u.root = root, u.values.clear(), u.open.clear();
    u.looking = true;
    tasks_.job([this, root, had = u.stamps, first = !u.space](std::stop_token stop) -> std::function<void()> {
        std::map<std::string, i64> stamps;
        std::vector<RegMapText> texts;
        std::vector<std::string> files;
        RegConfig config;
        std::string text, bad;
        if (!root.empty()) {
            stamps[config_path(root)] = file_stamp(config_path(root));
            if (fs_read(config_path(root), &text, 1u << 20) && !reg_config_read(text, &config, &bad)) bad = ".blit/registers.json: " + bad;
            files = register_files(root, kRegFileEnds);
            // (A map named by the config may have any name, and be anywhere.)
            for (const RegMapUse& m : config.maps)
                if (const std::string f = m.file.starts_with('/') ? m.file : root + "/" + m.file; std::ranges::find(files, f) == files.end() && fs_kind(f) == 1) files.push_back(f);
        }
        for (const std::string& f : files) stamps[f] = file_stamp(f);
        if (!first && stamps == had && !is_remote(root)) return [this, root] {
            ui_->looking = false, ui_->looked_ns = now_ns();
            for (std::function<void()>& t : std::exchange(ui_->then, {})) t();
        };
        const auto named = [&](const std::string& f) { return std::ranges::any_of(config.maps, [&](const RegMapUse& m) { return f == m.file || f == root + "/" + m.file; }); };
        for (const std::string& f : files) {
            if (stop.stop_requested()) break;
            std::string s;
            if (fs_read(f, &s, 4096) && reg_file_is(f, s) && fs_read(f, &s, 32u << 20) && (reg_file_has(f, s) || named(f))) texts.push_back({f, std::move(s)});
        }
        auto space = std::make_shared<const RegSpace>(texts, config);
        files.clear();
        for (const RegMapText& t : texts) files.push_back(t.path);
        return [this, root, space, stamps = std::move(stamps), files = std::move(files), bad]() mutable {
            BusUi& v = *ui_;
            v.looking = false, v.looked_ns = now_ns();
            if (v.root == root) {
                v.space = std::move(space), v.stamps = std::move(stamps), v.files = std::move(files);
                if (!bad.empty()) say(bad, true);
                else if (!v.space->notes().empty()) say(v.space->notes()[0], true);
                fill(-1);
                post_wake(Wake::kWave);
            }
            for (std::function<void()>& t : std::exchange(v.then, {})) t();
        };
    });
}

BusRegsFeature::Maps BusRegsFeature::maps() const { return {ui_->root, ui_->space, ui_->files}; }

bool BusRegsFeature::registers(std::shared_ptr<const RegSpace>* space) {
    BusUi& u = *ui_;
    const bool here = u.space && u.root == workspace_.build_root();
    if (!u.looking && (!here || now_ns() - u.looked_ns > kLookNs)) look({});
    if (!here) return false;
    *space = u.space;
    return true;
}

void BusRegsFeature::when_read(std::function<void(std::shared_ptr<const RegSpace>)> then) {
    look([this, then = std::move(then)] { then(ui_->space); });
}

// The file's bridge, or its maps, changed, and written.
bool BusRegsFeature::config_change(const std::function<void(RegConfig&)>& change) {
    BusUi& u = *ui_;
    std::string text, why;
    RegConfig c;
    const std::string path = config_path(u.root);
    if (fs_read(path, &text, 1u << 20) && !reg_config_read(text, &c, &why)) return status_.notify(".blit/registers.json: " + why, 2), false;
    change(c);
    if (!fs_mkdirs(u.root + "/.blit", &why) || !fs_write(path, reg_config_text(c), &why)) return status_.notify(why, 2), false;
    return true;
}

void BusRegsFeature::edit_maps() {
    if (!workspace_.open_folder()) return status_.notify("Open the project's folder first", 1);
    look([this] {
        BusUi& u = *ui_;
        const std::string path = config_path(u.root);
        // (To start from: each map there is, where it is now.)
        if (fs_kind(path) != 1 && !config_change([&](RegConfig& c) {
                for (const std::string& f : u.files) c.maps.push_back({f.starts_with(u.root + "/") ? f.substr(u.root.size() + 1) : f, {}, 0});
            }))
            return;
        docs_.open_file(path);
    });
}

// ---------------------------------------------------------------- from one side of the bus to the other

void BusRegsFeature::at_cursor(std::function<void(Found)> then) {
    const Doc* d = docs_.front_doc();
    if (!d) return;
    BusUi& u = *ui_;
    // The tab's own row, or a transfer of the waves.
    std::string name, signal;
    bool wave = false;
    if (u.doc && d->id == u.doc) {
        const u64 line = docs_.front_cursor_line();
        if (line < u.rows.size() && u.rows[line].reg) name = reg_full({u.rows[line].peripheral, u.rows[line].reg});
        if (name.empty()) return status_.notify("The cursor is on no register", 1);
    } else if (d->wave) {
        wave = true;
        if (WaveTabs::register_at_cursor(*d->wave, &name)) {
            if (name.empty()) return status_.notify("No register at the cursor: a transfer that names one is boxed in the row", 1);
        } else if (const i64 var = WaveTabs::chosen_var(*d->wave); var >= 0) {
            const std::vector<std::string> paths = WaveTabs::var_paths(*d->wave);
            if (static_cast<size_t>(var) < paths.size()) signal = paths[static_cast<size_t>(var)];
        }
        if (name.empty() && signal.empty()) return status_.notify("No row is chosen", 1);
    }
    const std::string path = d->ed.path.empty() ? std::string() : full_path(d->ed.path), lang = docs_.doc_language(*d);
    const u64 line = docs_.front_cursor_line();
    const std::string on = wave ? std::string() : docs_.front_line();
    const u64 start = wave ? 0 : d->ed.buf.line_start(line);
    const size_t col = wave || d->ed.cursor() < start ? 0 : static_cast<size_t>(d->ed.cursor() - start);
    const std::string text = wave || d->ed.buf.size() > (16u << 20) ? std::string() : d->ed.buf.text(0, d->ed.buf.size());
    if ((!signal.empty() || hdl_source_name(path)) && hdl_tools_.hdl_wait_far([this, then] { at_cursor(then); })) return;
    look([this, then = std::move(then), name, signal, path, lang, line, on, col, text] {
        BusUi& v = *ui_;
        Found f;
        f.space = v.space;
        if (!v.space || v.space->empty()) return status_.notify(kNoRegisterMaps, 1);
        if (!name.empty()) {
            if (const RegSpace::At a = v.space->named(name)) f.regs.push_back(a);
            return f.regs.empty() ? status_.notify("No register map has " + name + " now", 1) : then(std::move(f));
        }
        if (!signal.empty() || hdl_source_name(path)) {
            f.from = Found::kRtl;
            const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
            if (!ix) return status_.notify("No Verilog or VHDL sources found (a file list, files.f, in the working folder)", 1);
            std::string word;
            if (!signal.empty()) {
                const HdlModule* m = hdl_path_signal(*ix, signal, &word);
                f.regs = reg_of_signal(*ix, *v.space, m ? m->name : std::string(), m ? word : signal, signal.substr(0, signal.rfind('.')));
                if (!m) word = signal;
            } else {
                // The module the line is in, and the names on the line: the cursor's first.
                const HdlModule* in = nullptr;
                for (const auto& [n, m] : ix->modules)
                    if (m.at.file == path && m.at.line <= line + 1 && (!in || m.at.line > in->at.line)) in = &m;
                const auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; };
                std::vector<std::string> names;
                for (size_t i = 0; i < on.size();) {
                    size_t e = i;
                    while (e < on.size() && part(on[e])) ++e;
                    if (e > i) names.insert(col >= i && col <= e ? names.begin() : names.end(), on.substr(i, e - i));
                    i = e + 1;
                }
                for (const std::string& n : names) {
                    if (word.empty()) word = n;
                    f.regs = reg_of_signal(*ix, *v.space, in ? in->name : std::string(), n);
                    if (!f.regs.empty()) break;
                }
            }
            return f.regs.empty() ? status_.notify("No register of the project's maps is named as " + (word.empty() ? std::string("what the cursor is on") : word) + " is", 1) : then(std::move(f));
        }
        if (std::ranges::find(v.files, path) != v.files.end()) {
            f.from = Found::kMap;
            f.regs = v.space->on_line(path, static_cast<u32>(line + 1), text);
            return f.regs.empty() ? status_.notify("The cursor is on no register's description", 1) : then(std::move(f));
        }
        if (!c_family(lang) && lang != "rust") return status_.notify("A register is found from C, C++ or Rust, an HDL source, a register map or the waves", 1);
        f.from = Found::kFirmware;
        ++v.working;
        tasks_.job([this, then, f = std::move(f), path, lang, on, col, text, root = v.root](std::stop_token stop) mutable -> std::function<void()> {
            RegMacros macros, own;
            if (lang != "rust") {
                std::vector<std::string> includes;
                reg_macros(text, &own, &includes);
                macros = header_macros(path, std::move(includes), root, stop);
                for (auto& [n, m] : own) macros[n] = std::move(m);
            }
            const RegIndex index(f.space->svd());
            if (const std::optional<RegUse> use = index.at(on, col, macros, lang)) f.regs.push_back({use->peripheral, use->reg});
            return [this, then = std::move(then), f = std::move(f)]() mutable {
                --ui_->working;
                f.regs.empty() ? status_.notify("The cursor is on no register of the project's maps", 1) : then(std::move(f));
            };
        });
    });
}

void BusRegsFeature::hardware() {
    at_cursor([this](Found f) { go_hardware(std::move(f)); });
}
void BusRegsFeature::firmware() {
    at_cursor([this](Found f) { go_firmware(std::move(f)); });
}
void BusRegsFeature::go(const std::string& name, bool firmware) {
    look([this, name, firmware] {
        Found f;
        f.space = ui_->space;
        if (!f.space) return;
        const RegSpace::At a = f.space->named(name);
        if (!a) return status_.notify("No register map has " + name + " now", 1);
        f.regs.push_back(a);
        firmware ? go_firmware(std::move(f)) : go_hardware(std::move(f));
    });
}

// The signals named for it, and its place in its map: gone to where there
// is one, else one of them chosen.
void BusRegsFeature::go_hardware(Found f) {
    if (hdl_tools_.hdl_wait_far([this, f] { go_hardware(f); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    ++ui_->working;
    tasks_.job([this, f = std::move(f), ix, root = ui_->root](std::stop_token) -> std::function<void()> {
        struct Place {
            std::string label, file;
            u32 line = 0, col = 0;
        };
        std::vector<Place> to;
        const auto shown = [&](const std::string& file, u32 line) { return (file.starts_with(root + "/") ? file.substr(root.size() + 1) : file) + ":" + std::to_string(line); };
        if (ix && f.from != Found::kRtl) {
            const std::vector<RegSignal> signals = reg_signals(*ix, f.regs[0]);
            for (const RegSignal& s : signals) to.push_back({s.module + "." + s.name + (s.field ? " (" + s.field->name + ")" : "") + "  " + shown(s.at.file, s.at.line), s.at.file, s.at.line, s.at.col});
        }
        const size_t in_rtl = to.size();
        if (f.from != Found::kMap)
            for (const RegSpace::At& a : f.regs) {
                RegSpace::Place p = f.space->place(*a.reg);
                if (std::string text; !p.line && fs_read(p.file, &text, 32u << 20)) p.line = reg_line(text, a.peripheral->name, a.reg->name);
                if (!p.line) p.line = 1;
                if (std::ranges::none_of(to, [&](const Place& o) { return o.file == p.file && o.line == p.line; })) to.push_back({reg_full(a) + "  " + shown(p.file, p.line), p.file, p.line, 1});
            }
        return [this, to = std::move(to), in_rtl, rtl = f.from == Found::kRtl, name = reg_full(f.regs[0])] {
            --ui_->working;
            if (to.empty()) return status_.notify("No signal of the design is named for " + name, 1);
            // (One place in the RTL is the answer: the map's is a list's away from the RTL itself.)
            if (to.size() == 1 || in_rtl == 1) {
                docs_.go_to(to[0].file, to[0].line, std::max(1u, to[0].col));
                if (!in_rtl && !rtl) status_.notify(name + ": no signal of the design is named for it; this is its map");
                return;
            }
            std::vector<std::string> items;
            for (const Place& p : to) items.push_back(p.label);
            status_.choose(name + " in the hardware", std::move(items), [this, to](int i) {
                if (i >= 0) docs_.go_to(to[static_cast<size_t>(i)].file, to[static_cast<size_t>(i)].line, std::max(1u, to[static_cast<size_t>(i)].col));
            });
        };
    });
}

// The lines of the firmware that name it: gone to where it is one, else a list.
void BusRegsFeature::go_firmware(Found f) {
    std::map<std::string, std::string> unsaved;
    for (const Doc* d : docs_.open_docs())
        if (!d->ed.path.empty() && d->ed.modified() && d->ed.buf.size() < (4u << 20)) unsaved[full_path(d->ed.path)] = d->ed.buf.text(0, d->ed.buf.size());
    ++ui_->working;
    tasks_.job([this, f = std::move(f), root = ui_->root, unsaved = std::move(unsaved)](std::stop_token stop) -> std::function<void()> {
        std::vector<RegText> files;
        size_t bytes = 0;
        for (const std::string& p : register_files(root, {".c", ".h", ".cc", ".cpp", ".cxx", ".hpp", ".hh", ".rs"})) {
            if (stop.stop_requested() || bytes > kMostText) break;
            RegText t{p, {}, p.ends_with(".rs") ? "rust" : "c"};
            if (const auto it = unsaved.find(p); it != unsaved.end()) t.text = it->second;
            else if (!fs_read(p, &t.text, 4u << 20)) continue;
            bytes += t.text.size();
            files.push_back(std::move(t));
        }
        std::vector<const SvdRegister*> those;
        std::string name;
        for (const RegSpace::At& a : f.regs) those.push_back(a.reg), name += (name.empty() ? "" : ", ") + reg_full(a);
        std::vector<ResultHit> hits;
        size_t uses = 0;
        for (RegHit& h : reg_hits(RegIndex(f.space->svd()), files, those, [&] { return stop.stop_requested(); })) {
            uses += !h.defines;
            hits.push_back({std::move(h.path), h.line, h.col, h.len, std::move(h.text), h.defines ? "defined" : "", 0});
        }
        return [this, name, uses, hits = std::move(hits)]() mutable {
            --ui_->working;
            if (hits.empty()) return status_.notify("No firmware in the project names " + name, 1);
            if (hits.size() == 1 || uses == 1) return void(docs_.go_to(hits[0].path, hits[0].line + 1, hits[0].col + 1));
            panels_.quickfix(name + " in the firmware", std::move(hits));
        };
    });
}

// ---------------------------------------------------------------- the bridge

void BusRegsFeature::say(const std::string& text, bool error) { ui_->said = text, ui_->said_error = error; }

void BusRegsFeature::choose_bridge(std::function<void()> then) {
    std::vector<std::string> items;
    for (const BridgeKind& k : bridge_kinds()) items.emplace_back(k.title);
    status_.choose("The bridge to the bus", std::move(items), [this, then](int i) {
        if (i < 0) return;
        const BridgeKind& k = bridge_kinds()[static_cast<size_t>(i)];
        const auto keep = [this, then, kind = std::string(k.name)](const std::function<void(BusBridge&)>& more) {
            if (!config_change([&](RegConfig& c) {
                    if (c.bridge.kind != kind) c.bridge = {};
                    c.bridge.kind = kind;
                    more(c.bridge);
                }))
                return;
            look([this, then] {
                say("");
                fill(-1);
                if (then) then();
            });
        };
        const BusBridge& now = ui_->space->config().bridge;
        if (k.way == BridgeWay::kTcp)
            return status_.ask("The server's command, for s to start", now.kind == k.name ? now.server : std::string(k.server), [keep](const std::string& s) { keep([&](BusBridge& b) { b.server = s; }); });
        if (k.way == BridgeWay::kCommand)
            return status_.ask("The command that reads a word ({addr})", now.read, [this, keep, write = now.write](const std::string& r) {
                status_.ask("The command that writes one ({addr}, {value})", write, [keep, r](const std::string& w) { keep([&](BusBridge& b) { b.read = r, b.write = w; }); });
            });
        keep([](BusBridge&) {});
    });
}

void BusRegsFeature::start_server() {
    const BusBridge b = ui_->space->config().bridge;
    const BridgeKind* k = bridge_kind(b.kind);
    if (!k) return choose_bridge([this] { start_server(); });
    if (k->way != BridgeWay::kTcp) return status_.notify(std::string(k->title) + ": it needs no server");
    if (b.server.empty()) return choose_bridge([this] { if (!ui_->space->config().bridge.server.empty()) start_server(); });
    // (The cable is the server's while it runs.)
    DeviceClaim c;
    c.device.host = device_host(ui_->root);
    c.device.kind = "ftdi";
    c.part = DevicePart::kDebug;
    c.what = "the bus bridge's server";
    device_run(devices_, tasks_, status_, c, ui_->root, b.server, "Bus bridge", DeviceAfter::kAsWas);
}

// These words asked of the bridge, after what it was asked before.
void BusRegsFeature::talk(std::vector<BusWord> words, std::function<void(std::vector<BusWord>, const std::string& why)> then) {
    ui_->talks.push_back({std::move(words), std::move(then)});
    next();
}

void BusRegsFeature::talked(std::vector<BusWord> words, const std::string& why) {
    BusUi& u = *ui_;
    u.talking = false;
    const BusUi::Talk t = std::move(u.talks.front());
    u.talks.pop_front();
    t.then(std::move(words), why);
    next();
    fill(-1);
}

void BusRegsFeature::next() {
    BusUi& u = *ui_;
    if (u.talking || u.talks.empty()) return;
    u.talking = true;
    const BusBridge b = u.space->config().bridge;
    const BridgeKind* k = bridge_kind(b.kind);
    std::vector<BusWord> words = u.talks.front().words;
    if (!k) return talked(words, b.kind.empty() ? "No bridge to the bus is chosen: b chooses one" : "No bridge of the kind " + b.kind + " (.blit/registers.json)");
    switch (k->way) {
        case BridgeWay::kTcl: {
            const bool mine = docs_.front_id() == u.doc;
            hdl_tools_.hw_tcl(axi_master_tcl(b.core, words), [this, words](bool ok, const std::string& text) mutable {
                std::string why = ok ? std::string() : text;
                if (ok) axi_master_read(text, &words, &why);
                talked(std::move(words), why);
            });
            if (mine) docs_.show_doc(u.doc);  // (the Tcl console may have opened before it)
            break;
        }
        case BridgeWay::kTcp:
            tasks_.job([this, words, host = b.host, port = b.port ? b.port : k->port](std::stop_token stop) -> std::function<void()> {
                std::string why;
                std::vector<BusWord> got = serve(host, port, words, stop, &why);
                return [this, got = std::move(got), why]() mutable { talked(std::move(got), why); };
            });
            break;
        case BridgeWay::kCommand:
            tasks_.job([this, words, b, root = u.root](std::stop_token stop) mutable -> std::function<void()> {
                std::string why;
                for (BusWord& w : words) {
                    const std::string cmd = bridge_command(b, w, &why);
                    std::string out;
                    if (cmd.empty()) break;
                    const bool ran = fs_run(root, cmd + " 2>&1", &out, kAnswerMs, stop);
                    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
                    if (!ran) why = cmd + " failed" + (out.empty() ? std::string() : ": " + out.substr(out.rfind('\n') + 1));
                    else if (!w.write && !bridge_command_read(out, &w.value)) why = cmd + " printed no value" + (out.empty() ? std::string() : ": " + out.substr(out.rfind('\n') + 1));
                    if (!why.empty()) break;
                }
                return [this, words = std::move(words), why]() mutable { talked(std::move(words), why); };
            });
            break;
    }
}

// ---------------------------------------------------------------- read and written

void BusRegsFeature::read(const std::vector<RegSpace::At>& regs, const std::string& after) {
    BusUi& u = *ui_;
    std::map<u64, u32> ask;
    std::vector<std::string> names;
    for (const RegSpace::At& a : regs) {
        names.push_back(reg_full(a));
        for (const BusWord& w : reg_bus_reads(*a.reg)) ask[w.address] = 0;
    }
    if (ask.empty()) return;
    std::vector<BusWord> words;
    for (const auto& [address, v] : ask) words.push_back({address, 0, false});
    say("Reading " + (names.size() == 1 ? names[0] : std::to_string(names.size()) + " registers") + "\xE2\x80\xA6");
    talk(std::move(words), [this, names, after, space = u.space](std::vector<BusWord> got, const std::string& why) {
        BusUi& v = *ui_;
        if (!why.empty()) return say(why, true);
        std::map<u64, u32> held;
        std::map<u64, std::string> refused;
        for (const BusWord& w : got)
            if (w.why.empty()) held[w.address] = w.value;
            else refused[w.address] = w.why;
        size_t bad = 0;
        for (const std::string& n : names) {
            const RegSpace::At a = space->named(n);
            if (!a) continue;
            BusUi::Value& x = v.values[n];
            u64 now = 0;
            if (!reg_from_bus(*a.reg, held, &now)) {
                x.have = x.changed = false;
                for (const BusWord& w : reg_bus_reads(*a.reg))
                    if (const auto r = refused.find(w.address); r != refused.end()) x.why = r->second;
                ++bad;
                continue;
            }
            x.changed = x.have && x.now != now;
            x.now = now, x.have = true, x.why.clear();
        }
        say(bad ? std::to_string(bad) + " of " + std::to_string(names.size()) + " not read" : !after.empty() ? after : "Read " + (names.size() == 1 ? names[0] : std::to_string(names.size()) + " registers"), bad != 0);
    });
    fill(-1);
}

void BusRegsFeature::write_ask(RegSpace::At at, const SvdField* f) {
    std::string why;
    if (!svd_writable(*at.reg, f, &why)) return status_.notify(why, 1);
    const std::string name = reg_full(at) + (f ? "." + f->name : "");
    const u32 bits = f ? f->width : at.reg->size;
    const auto v = ui_->values.find(reg_full(at));
    std::string now;
    if (v != ui_->values.end() && v->second.have) now = hex(f ? svd_field_value(*f, v->second.now) : v->second.now, bits);
    status_.ask("Write " + name + (now.empty() ? std::string() : " (now " + now + ")"), {}, [this, space = ui_->space, at, f, bits](const std::string& typed) -> std::string {
        u64 value = 0;
        std::string bad;
        if (!value_typed(typed, bits, f, &value, &bad)) return bad;
        if (ui_->space != space) return status_.notify("The register maps have changed: write it again", 1), std::string();
        write(at, f, value);
        return {};
    });
}

// Written, what else its words hold read first and written back as it is;
// then read again, to show what the hardware made of it.
void BusRegsFeature::write(RegSpace::At at, const SvdField* f, u64 value) {
    const std::string name = reg_full(at) + (f ? "." + f->name : "");
    if (!status_.hardware_armed("write " + name + " over the bus")) return;
    const bool shares = reg_bus_shares(*at.peripheral, *at.reg);
    const std::string unread = reg_unread(*at.reg);
    if (f && !unread.empty()) return status_.notify(name + " cannot be written by itself, only all of " + reg_full(at) + " (" + unread + ")", 1);
    say("Writing " + name + "\xE2\x80\xA6");
    const auto put = [this, space = ui_->space, at, f, value, name, unread](const std::map<u64, u32>& held) {
        u64 whole = value, now = 0;
        if (f && !reg_from_bus(*at.reg, held, &now)) return say(name + " was not written: " + reg_full(at) + " could not be read", true);
        if (f) whole = svd_field_write(*at.reg, *f, now, value);
        std::vector<BusWord> words;
        std::string why;
        if (!reg_bus_writes(*at.peripheral, *at.reg, whole, held, &words, &why)) return say(name + " was not written: " + why, true);
        talk(std::move(words), [this, space, at, name, whole, unread](std::vector<BusWord> got, const std::string& bad) {
            if (!bad.empty()) return say(name + ": " + bad, true);
            for (const BusWord& w : got)
                if (!w.why.empty()) return say(name + " was not written: " + w.why, true);
            if (unread.empty()) {
                read({at}, "Wrote " + name);
                return;
            }
            say("Wrote " + hex(whole, at.reg->size) + " to " + name + " (" + unread + ")");
        });
    };
    if (!f && !shares) return put({}), fill(-1);
    talk(reg_bus_reads(*at.reg), [this, put, name](std::vector<BusWord> got, const std::string& bad) {
        if (!bad.empty()) return say(name + " was not written: " + bad, true);
        std::map<u64, u32> held;
        for (const BusWord& w : got)
            if (w.why.empty()) held[w.address] = w.value;
        put(held);
    });
    fill(-1);
}

// ---------------------------------------------------------------- the tab

void BusRegsFeature::show() {
    if (!workspace_.open_folder()) return status_.notify("Open the project's folder first", 1);
    look([this] {
        BusUi& u = *ui_;
        if (!u.space || u.space->empty()) return status_.notify(kNoRegisterMaps, 1);
        // (A tab of its own the first time: the registers of a small map in it at once.)
        if (u.open.empty() && u.space->svd()->peripherals.size() <= 4)
            for (const SvdPeripheral& p : u.space->svd()->peripherals)
                if (p.registers.size() <= 40) u.open.insert(p.name);
        Doc* d = panels_.view_open(&u.doc, "Registers over the bus");
        d->no_numbers = true;
        fill(-1);
    });
}

void BusRegsFeature::fill(i64 line) {
    BusUi& u = *ui_;
    Doc* d = u.doc ? docs_.find_doc(u.doc) : nullptr;
    if (!d || !u.space) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    // (The row the cursor is on kept under it, where rows open and close.)
    const u64 was = static_cast<u64>(std::max<i64>(0, panels_.tab_cursor_line(u.doc)));
    BusUi::Row on = was < u.rows.size() ? u.rows[was] : BusUi::Row{};
    if (u.rows_of != u.space) on = {};
    u.rows.clear(), u.rows_of = u.space;
    auto nl = [&](BusUi::Row r = {}) {
        add("\n", 0);
        if (line < 0 && on.peripheral && r.peripheral == on.peripheral && r.reg == on.reg && r.field == on.field) line = static_cast<i64>(u.rows.size());
        u.rows.push_back(r);
    };
    auto pad = [](std::string s, size_t w) {
        if (s.size() < w) s += std::string(w - s.size(), ' ');
        return s + "  ";
    };
    const BusBridge& b = u.space->config().bridge;
    const BridgeKind* k = bridge_kind(b.kind);
    add("Registers over the bus", 3);
    std::string by = k ? std::string(k->title.substr(0, k->title.find(':'))) : b.kind.empty() ? "no bridge chosen (b)" : "no bridge of the kind " + b.kind;
    if (k && k->way == BridgeWay::kTcp) by += " at " + b.host + ":" + std::to_string(b.port ? b.port : k->port);
    if (k && !b.core.empty()) by += ", " + b.core;
    add(" \xC2\xB7 " + by, 4);
    nl();
    add("Enter opens or reads, w writes, r reads the peripheral, R all open", 4);
    nl();
    add("b the bridge, s its server, o to the hardware, u to the firmware", 4);
    nl();
    add(u.said.empty() ? std::string(" ") : u.said, u.said_error ? 2 : 0);
    nl();
    size_t wide = 0;
    for (const SvdPeripheral& p : u.space->svd()->peripherals) {
        wide = std::max(wide, p.name.size());
        if (!u.open.contains(p.name)) continue;
        for (const SvdRegister& r : p.registers) {
            wide = std::max(wide, r.name.size());
            if (const auto v = u.values.find(p.name + "." + r.name); v != u.values.end() && v->second.have)
                for (const SvdField& f : r.fields) wide = std::max(wide, f.name.size() + 2);
        }
    }
    wide = std::min<size_t>(wide, 40);
    for (const SvdPeripheral& p : u.space->svd()->peripherals) {
        const bool open = u.open.contains(p.name);
        add(open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ", 4);
        add(pad(p.name, wide + 2), 3);
        add(hex(p.base, p.base >> 32 ? 64 : 32), 4);
        if (!open) add("  " + std::to_string(p.registers.size()) + (p.registers.size() == 1 ? " register" : " registers"), 4);
        else if (!p.description.empty()) add("  " + p.description.substr(0, p.description.find('\n')), 4);
        nl({&p, nullptr, nullptr});
        if (!open) continue;
        for (const SvdRegister& r : p.registers) {
            const auto v = u.values.find(p.name + "." + r.name);
            add("    " + pad(r.name, wide), 0);
            add(hex(r.address, r.address >> 32 ? 64 : 32) + "  " + pad(reg_access(r), 3), 4);
            const bool have = v != u.values.end() && v->second.have;
            if (have) add(hex(v->second.now, r.size), v->second.changed ? 3 : 0);
            else if (v != u.values.end() && !v->second.why.empty()) add(v->second.why, 2);
            else if (const std::string no = reg_unread(r); !no.empty()) add(no, 4);
            else add("-", 4);
            if (const std::string reset = svd_reset_words(r, hex); !reset.empty()) add("  " + reset, 4);
            nl({&p, &r, nullptr});
            if (!have) continue;
            for (const SvdField& f : r.fields) {
                if (f.width >= r.size) continue;
                const u64 x = svd_field_value(f, v->second.now);
                const std::string name = svd_value_name(f, x);
                add("      " + pad(f.name, wide - 2), 0);
                add(pad(f.width == 1 ? "[" + std::to_string(f.lsb) + "]" : "[" + std::to_string(f.lsb + f.width - 1) + ":" + std::to_string(f.lsb) + "]", 10) + pad(reg_access(r, &f), 3), 4);
                add(f.width <= 4 ? std::to_string(x) : hex(x, f.width), 0);
                if (!name.empty()) add(" (" + name + ")", 4);
                if (const std::string reset = svd_reset_words(r, f, x, [](u64 at, u32 bits) { return bits <= 4 ? std::to_string(at) : hex(at, bits); }); !reset.empty()) add("  " + reset, 4);
                nl({&p, &r, &f});
            }
        }
    }
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, 0);
    status_.redraw();
}

// Keys in the tab: Enter opens a peripheral, reads a register, writes a
// field; w writes, r reads the peripheral, R every one open; b, s the
// bridge and its server; o the hardware's side, u the firmware's.
bool BusRegsFeature::key(const SDL_KeyboardEvent& k) {
    BusUi& u = *ui_;
    if (!u.doc || docs_.front_id() != u.doc || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) || !panels_.view_keys() || !u.space) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 line = docs_.front_cursor_line();
    const BusUi::Row row = line < u.rows.size() && u.rows_of == u.space ? u.rows[line] : BusUi::Row{};
    const auto readable = [](const SvdPeripheral& p, std::vector<RegSpace::At>* out) {
        for (const SvdRegister& r : p.registers)
            if (reg_unread(r).empty()) out->push_back({&p, &r});
    };
    if (shift) {
        if (k.key != SDLK_R) return false;
        panels_.key_taken();
        std::vector<RegSpace::At> all;
        for (const SvdPeripheral& p : u.space->svd()->peripherals)
            if (u.open.contains(p.name)) readable(p, &all);
        if (all.empty()) status_.notify("Open a peripheral first (Enter)", 1);
        else read(all);
        return true;
    }
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            if (!row.peripheral) return false;
            panels_.key_taken();
            if (row.field) return write_ask({row.peripheral, row.reg}, row.field), true;
            if (!row.reg) {
                if (!u.open.erase(row.peripheral->name)) u.open.insert(row.peripheral->name);
                return fill(-1), true;
            }
            const std::string no = reg_unread(*row.reg);
            const std::string name = reg_full({row.peripheral, row.reg});
            if (row.reg->access == "write-only") return status_.notify(name + " is write only: w writes it", 1), true;
            if (!no.empty() && !status_.confirm("Read " + name + "? Reading it changes it.", "Read")) return true;
            return read({{row.peripheral, row.reg}}), true;
        }
        case SDLK_W:
            if (!row.reg) return false;
            return panels_.key_taken(), write_ask({row.peripheral, row.reg}, row.field), true;
        case SDLK_R: {
            if (!row.peripheral) return false;
            panels_.key_taken();
            std::vector<RegSpace::At> all;
            readable(*row.peripheral, &all);
            u.open.insert(row.peripheral->name);
            return read(all), true;
        }
        case SDLK_B: return panels_.key_taken(), choose_bridge({}), true;
        case SDLK_S: return panels_.key_taken(), start_server(), true;
        case SDLK_O: return panels_.key_taken(), hardware(), true;
        case SDLK_U: return panels_.key_taken(), firmware(), true;
        default: return false;
    }
}

bool BusRegsFeature::busy() const { return ui_->looking || agree_busy() || ui_->working || ui_->talking || !ui_->talks.empty(); }

std::string BusRegsFeature::dump() const {
    if (!ui_->doc || !docs_.find_doc(ui_->doc)) return "no tab";
    std::string t = panels_.tab_text(ui_->doc);
    for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos;) t.replace(at, 1, " | ");
    return t;
}

}  // namespace blit
