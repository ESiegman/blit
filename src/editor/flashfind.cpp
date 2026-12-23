// The ways a project's flash layouts are found (flashfind.hpp).
#include "flashfind.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <format>
#include <initializer_list>
#include <optional>

#include "espparts.hpp"
#include "flash.hpp"
#include "flashparts.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "mcuboot.hpp"
#include "memmap.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostImage = u64{512} << 20;

std::string under(const std::string& root, const std::string& path) { return path.empty() || path[0] == '/' || is_remote(path) ? path : root + "/" + path; }
bool there(const std::string& path) { return !path.empty() && fs_kind(path) == 1; }
bool fpga(const Board& b) {
    const FlashTool* t = flash_tool(b.flash);
    return !b.bitstream.empty() || (t && t->kind == "program");
}

// An image's stretches, those less than a sector apart as one.
std::vector<std::pair<u64, u64>> stretches(const FwImage& img) {
    std::vector<std::pair<u64, u64>> out;
    for (const FwRange& r : img.ranges) {
        if (r.bytes.empty()) continue;
        const u64 end = r.addr + r.bytes.size();
        if (!out.empty() && r.addr >= out.back().first && r.addr <= out.back().second + 4096) out.back().second = std::max(out.back().second, end);
        else out.emplace_back(r.addr, end);
    }
    return out;
}

// A file put into the layout: at `at` (from the flash's start) if that is
// said, else where its own addresses go. False: it is not there.
bool put(FlashLayout* l, FlashPiece p, std::optional<u64> at, std::stop_token stop) {
    std::string bytes, why;
    const std::string leaf(path_base(p.path));
    if (p.name.empty()) p.name = leaf;
    if (!there(p.path)) return l->notes.push_back((p.name == leaf ? "" : p.name + ": ") + p.path + " is not made yet"), false;
    if (!fs_read_whole(p.path, &bytes, &why, kMostImage, stop)) return l->notes.push_back(p.path + ": " + why), false;
    const std::string kind = fw_kind(p.path, std::string_view(bytes).substr(0, 512));
    const Bitstream bits = bitstream_of(bytes);
    if (!bits.family.empty()) p.what = "bitstream, " + std::string(bits.family) + (bits.part.empty() ? "" : " " + bits.part);
    FwImage img;
    const bool own = kind == "elf" || kind == "ihex" || kind == "srec" || kind == "uf2";
    if (bits.family.empty() && own && fw_read(bytes, kind, &img, &why)) {
        const std::vector<std::pair<u64, u64>> parts = stretches(img);
        if (parts.empty()) return l->notes.push_back(p.path + " loads nothing"), false;
        // (An address said for it, which is not its own: it is moved there, as objcopy and a programmer's offset do.)
        const u64 base = l->mapped ? l->base : 0;
        bool any = false;
        for (const auto& [from, to] : parts) {
            if (!at && (from < base || (l->size && from - base >= l->size))) continue;  // (RAM, option bytes: not this flash's)
            FlashPiece q = p;
            if (any) q.name += " (at " + mem_hex(from) + ")";
            q.at = at ? *at + (from - parts[0].first) : from - base, q.size = to - from;
            if (at && l->mapped && !any) q.linked_known = true, q.linked = from;
            l->pieces.push_back(std::move(q));
            any = true;
        }
        if (!any) l->notes.push_back(p.path + " loads nothing into this flash");
        return any;
    }
    if (!at) return l->notes.push_back(p.path + " does not say where it goes: give it an \"at\""), false;
    p.at = *at, p.size = bytes.size() - std::min<u64>(bits.header, bytes.size());
    l->pieces.push_back(std::move(p));
    return true;
}

// The flash the board's own chip has, where blit knows its sectors.
void chip_flash(const Board& b, FlashLayout* l) {
    const std::vector<FlashSpan> spans = flash_sectors(b);
    if (spans.empty()) return;
    u64 end = 0;
    l->base = spans.front().start, l->mapped = l->base != 0;
    for (const FlashSpan& s : spans)
        if (s.start >= l->base) l->erase.push_back({s.start - l->base, s.size, s.count}), end = std::max(end, s.start - l->base + s.size * s.count);
    l->size = end;
}
void board_flash(const Board& b, FlashLayout* l) {
    if (!fpga(b)) chip_flash(b, l);
    if (u64 v = 0; flash_number(b.flash_size, &v) && v) l->size = v;
    if (u64 v = 0; flash_number(b.flash_mapped, &v)) l->mapped = true, l->base = v;
}

// ---- run.json's: "flash": { "parts": [...] }, with the board's own bitstream or program

void find_declared(const FlashAsk& ask, std::stop_token stop, std::vector<FlashLayout>* out) {
    const Board& b = ask.board;
    if (b.flash_parts.empty()) return;
    const std::string json = ask.root + "/.blit/run.json";
    std::string text;
    (void)fs_read(json, &text);
    auto line_of = [&](const std::string& what) -> u32 {
        const size_t at = what.empty() ? std::string::npos : text.find('"' + what + '"');
        return at == std::string::npos ? 0 : static_cast<u32>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')) + 1;
    };
    FlashLayout l;
    l.name = "flash", l.source = "run.json's board";
    board_flash(b, &l);
    if (fpga(b) && l.erase.empty()) l.erase = {{0, 64 << 10, ~u64{0} >> 16}};  // (what a configuration flash's programmers erase)
    bool program = false, first = false;
    for (const Board::FlashPart& part : b.flash_parts) {
        const std::string name = part.name.empty() ? std::string(path_base(part.file)) : part.name;
        const u32 line = line_of(part.name.empty() ? part.file : part.name);
        std::optional<u64> at;
        if (u64 v = 0; flash_number(part.at, &v)) at = l.mapped && l.base && v >= l.base ? v - l.base : v;
        else if (!part.at.empty()) l.found.push_back({1, name + "'s place is not a number: " + part.at, json, line, {name}});
        FlashPiece p;
        p.name = name, p.path = part.file.empty() ? std::string() : under(ask.root, part.file), p.file = json, p.line = line;
        p.program = !p.path.empty() && p.path == under(ask.root, ask.elf);
        program |= p.program;
        const size_t had = l.pieces.size();
        if (!p.path.empty()) (void)put(&l, p, at, stop);
        if (!at && l.pieces.size() > had) at = l.pieces[had].at;
        first |= at && *at == 0;
        if (u64 room = 0; flash_number(part.room, &room) && at) {
            FlashSlot s;
            s.name = name, s.at = *at, s.size = room, s.file = json, s.line = line, s.program = !p.path.empty();
            l.slots.push_back(std::move(s));
        }
    }
    // What the board has besides: its bitstream at the start, or its program where it is linked.
    if (fpga(b)) {
        const std::string bit = !b.bitstream.empty() ? b.bitstream : newest_made(ask.root, {".bit", ".bin"});
        if (!first && !bit.empty() && std::ranges::none_of(l.pieces, [&](const FlashPiece& p) { return p.path == under(ask.root, bit); })) (void)put(&l, {.name = "bitstream", .path = under(ask.root, bit), .file = json, .line = line_of("bitstream")}, 0, stop);
    } else if (!program && !ask.elf.empty()) {
        const std::string elf = under(ask.root, ask.elf);
        (void)put(&l, {.path = elf, .program = true, .file = json, .line = line_of("elf")}, {}, stop);
    }
    if (!l.pieces.empty() || !l.slots.empty()) out->push_back(std::move(l));
}

// ---- ESP-IDF's build

void find_esp(const FlashAsk& ask, std::stop_token stop, std::vector<FlashLayout>* out) {
    const std::string dir = ask.elf.empty() ? ask.root + "/build" : parent_of(under(ask.root, ask.elf));
    std::string text, why, sdk;
    FlashImage img;
    if (!fs_read(dir + "/flasher_args.json", &text) || !esp_flasher_args(text, dir, &img, &why)) return;
    (void)fs_read(ask.root + "/sdkconfig", &sdk, 1 << 20);
    FlashLayout l;
    l.name = "flash", l.source = "ESP-IDF's build", l.size = esp_flash_size(sdk);
    for (size_t k = 0; k + 1 < img.options.size(); ++k)
        if (img.options[k] == "--flash-size" || img.options[k] == "--flash_size")
            if (u64 v = 0; flash_number(img.options[k + 1], &v)) l.size = v;
    l.erase = {{0, 4096, l.size ? l.size / 4096 : ~u64{0} >> 12}};
    // The table: the one built, its lines the CSV's it was made from.
    std::vector<EspPart> parts, rows;
    u64 table = 0;
    std::string table_file;
    for (const FlashImage::Part& p : img.parts) {
        std::string bytes;
        u64 at = 0;
        if (!parts.empty() || !flash_number(p.address, &at) || !fs_read(p.path, &bytes, 1 << 16) || bytes.size() > 0x1000 || !bytes.starts_with("\xAA\x50")) continue;
        parts = esp_parts_bin(bytes), table = at, table_file = p.path;
    }
    std::string csv = sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_CUSTOM") == "y" ? sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME") : std::string();
    if (!csv.empty()) csv = under(ask.root, csv);
    std::vector<std::string> errors;
    if (std::string t; !csv.empty() && fs_read(csv, &t)) rows = esp_parts_csv(t, 0, &errors, static_cast<u32>(table ? table : 0x8000));
    if (parts.empty()) parts = rows, table = 0x8000;
    auto line_of = [&](const std::string& name) -> u32 {
        const auto it = std::ranges::find(rows, name, &EspPart::name);
        return it == rows.end() ? 0 : static_cast<u32>(it->line);
    };
    const std::string file = rows.empty() ? std::string() : csv;
    u64 boot = table;
    for (const FlashImage::Part& p : img.parts)
        if (u64 at = 0; flash_number(p.address, &at) && at < boot) boot = at;
    if (!parts.empty()) {
        if (boot < table) l.slots.push_back({.name = "bootloader", .at = boot, .size = table - boot, .what = "up to the partition table"});
        l.slots.push_back({.name = "partition_table", .at = table, .size = 0x1000, .what = "the table itself"});
    }
    for (const EspPart& p : parts) {
        FlashSlot s;
        s.name = p.name, s.at = p.offset, s.size = p.size, s.what = p.type + ", " + p.subtype, s.program = p.type == "app", s.file = file, s.line = line_of(p.name);
        if (p.type == "app" && p.offset % 0x10000) l.found.push_back({1, "The app partition " + p.name + " starts at " + mem_hex(p.offset) + ", not on a 64K boundary", s.file, s.line, {p.name}});
        l.slots.push_back(std::move(s));
    }
    // The windows its program is read through (the linker script's code and
    // constants in flash): a partition larger than them together has room no program can use.
    u64 windows = 0;
    for (const RegionUse& r : ask.regions)
        for (const std::string_view w : {"irom", "drom", "iram0_2_seg"})
            if (r.name.starts_with(w)) windows += r.length, l.regions.push_back({r.name, r.origin, r.length, r.used, r.file, r.line});
    for (const FlashSlot& s : l.slots)
        if (windows && s.program && s.size > windows)
            l.found.push_back({2, std::format("{} has {}, and the linker script lets a program fill {} of it at most", s.name, mem_words(s.size), mem_words(windows)), s.file, s.line, {s.name}});
    const std::string program = ask.elf.empty() ? std::string() : std::string(path_base(ask.elf)).substr(0, path_base(ask.elf).rfind('.')) + ".bin";
    for (const FlashImage::Part& part : img.parts) {
        u64 at = 0;
        if (!flash_number(part.address, &at)) continue;
        const std::string leaf(path_base(part.path));
        FlashPiece p;
        p.path = part.path, p.file = dir + "/flasher_args.json";
        p.name = part.path == table_file ? "table" : at == boot && boot < table ? "bootloader" : leaf;
        // (The project's own program: by its name, else what is in an app partition.)
        p.program = program.empty() ? std::ranges::any_of(l.slots, [&](const FlashSlot& s) { return s.program && at >= s.at && at - s.at < s.size; }) : leaf == program;
        if (put(&l, p, at, stop) && p.program) l.update = l.pieces.back().size, l.update_name = leaf;
    }
    if (!l.pieces.empty()) out->push_back(std::move(l));
}

// ---- partitions a build writes down, and the images beside them

// The program's folder in a Zephyr build ("build/zephyr", "build/app/zephyr").
std::string zephyr_dir(const FlashAsk& ask) {
    std::vector<std::string> dirs;
    if (!ask.elf.empty()) dirs.push_back(parent_of(under(ask.root, ask.elf)));
    dirs.push_back(ask.root + "/build/zephyr");
    if (!is_remote(ask.root) && fs_kind(ask.root + "/build") == 2)
        for (const FsEntry& e : fs_list(ask.root + "/build"))
            if (e.dir && e.name != "mcuboot") dirs.push_back(ask.root + "/build/" + e.name + "/zephyr");
    for (const std::string& d : dirs)
        if (there(d + "/zephyr.dts")) return d;
    return {};
}

void find_partitions(const FlashAsk& ask, std::stop_token stop, std::vector<FlashLayout>* out) {
    const std::string dir = zephyr_dir(ask);
    if (dir.empty()) return;
    std::string dts, yml;
    (void)fs_read(dir + "/zephyr.dts", &dts);
    std::vector<FlashLayout> all = flash_from_devicetree(dts, dir + "/zephyr.dts");
    const std::string app = parent_of(dir), build = parent_of(app);
    for (const std::string& y : {app + "/partitions.yml", build + "/partitions.yml"}) {
        if (!there(y) || !fs_read(y, &yml)) continue;
        std::vector<FlashLayout> pm = flash_from_partitions_yml(yml, y);
        if (pm.empty()) continue;
        // (They stand in place of the devicetree's, which still knows the flash: its size, its address, its sectors.)
        for (FlashLayout& l : pm)
            if (const auto d = std::ranges::find_if(all, [&](const FlashLayout& x) { return x.mapped == (l.name == "flash_primary"); }); d != all.end()) l.size = d->size, l.base = d->base, l.mapped = d->mapped, l.erase = d->erase;
        all = std::move(pm);
        break;
    }
    if (all.empty()) return;
    // The chip's own flash is where the program runs from.
    auto main = std::ranges::find_if(all, [](const FlashLayout& l) { return l.mapped; });
    if (main == all.end()) main = all.begin();
    auto first_there = [](std::initializer_list<std::string> of) {
        for (const std::string& p : of)
            if (there(p)) return p;
        return std::string();
    };
    const std::string boot = first_there({build + "/mcuboot/zephyr/zephyr.hex", build + "/mcuboot/zephyr/zephyr.elf", app + "/mcuboot/zephyr/zephyr.hex", app + "/mcuboot/zephyr/zephyr.elf"});
    const std::string signed_bin = there(dir + "/zephyr.signed.bin") ? dir + "/zephyr.signed.bin" : std::string();
    const std::string own = first_there({dir + "/zephyr.signed.hex", signed_bin, dir + "/zephyr.hex", dir + "/zephyr.elf"});
    if (!boot.empty()) (void)put(&*main, {.name = "bootloader", .path = boot, .file = boot}, {}, stop);
    if (!own.empty()) {
        std::optional<u64> at;
        if (own == signed_bin)
            for (const FlashSlot& s : main->slots)
                if (s.program && !at) at = s.at;
        if (put(&*main, {.name = "program", .path = own, .program = true, .file = own}, at, stop)) {
            const FlashPiece& p = main->pieces.back();
            // (A program with no header of the bootloader's starts after the room for it.)
            const bool is_signed = own.find(".signed.") != std::string::npos;
            for (FlashLayout& l : all) {
                l.update = p.size, l.update_name = std::string(path_base(own));
                for (FlashSlot& s : l.slots) {
                    if (s.program && (!boot.empty() || is_signed)) s.tail = kMcubootTrailerTail;
                    if (!is_signed && s.program && p.at > s.at && p.at - s.at < s.size) s.program = false, l.notes.push_back("The program is not signed: it starts " + mem_words(p.at - s.at) + " into " + s.name + ", after the room for its header");
                }
            }
        }
    }
    for (FlashLayout& l : all) out->push_back(std::move(l));
}

// ---- the commands that write files at offsets

i64 changed_at(const std::string& path) {
    if (is_remote(path)) return fs_remote_stamp(path);
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 ? static_cast<i64>(st.st_mtime) : -1;
}

struct Written {
    FlashWrite w;
    std::string path;  // its file, whole
    std::string from;  // the file that says so ("" a task)
};

void find_commands(const FlashAsk& ask, std::stop_token stop, std::vector<FlashLayout>* out) {
    std::vector<Written> all;
    auto add = [&](std::vector<FlashWrite> writes, const std::string& from) {
        const std::string dir = from.empty() ? ask.root : parent_of(from);
        for (FlashWrite& w : writes) {
            std::string path = under(dir, w.file);
            if (w.known && !there(path) && there(under(ask.root, w.file))) path = under(ask.root, w.file);
            all.push_back({std::move(w), std::move(path), from});
        }
    };
    for (const std::string& c : ask.commands) add(flash_writes(c, false), "");
    std::vector<std::string> files;
    if (is_remote(ask.root)) {
        for (const FsEntry& e : fs_list(ask.root))
            if (!e.dir && (e.name == "Makefile" || e.name.ends_with(".mk") || e.name.ends_with(".sh") || e.name.ends_with(".tcl"))) files.push_back(ask.root + "/" + e.name);
    } else {
        files = files_under(ask.root, {"akefile", ".mk", ".sh", ".tcl"}, 3, 300);
    }
    for (const std::string& f : files) {
        std::string text;
        if (stop.stop_requested()) return;
        if (!fs_read(f, &text, 1 << 20)) continue;
        add(f.ends_with(".tcl") ? flash_writes_tcl(text) : flash_writes(text, !f.ends_with(".sh")), f);
    }
    // One flash for each tool: a project's Makefile and its scripts write the same one with it.
    std::vector<std::string> tools;
    for (const Written& w : all)
        if (std::ranges::find(tools, w.w.tool) == tools.end()) tools.push_back(w.w.tool);
    std::vector<FlashLayout> found;
    for (const std::string& tool : tools) {
        FlashLayout l;
        l.name = "flash";
        board_flash(ask.board, &l);
        u64 erase = 0;
        std::string source;
        std::vector<const Written*> kept;
        for (const Written& w : all) {
            if (w.w.tool != tool) continue;
            if (!w.w.known) {
                l.notes.push_back((w.from.empty() ? "A task" : std::string(path_base(w.from)) + ", line " + std::to_string(w.w.line)) + ": where " + tool + " writes " + w.w.file + " could not be worked out");
                continue;
            }
            if (std::ranges::any_of(kept, [&](const Written* k) { return k->path == w.path && k->w.offset == w.w.offset && k->w.follows == w.w.follows; })) continue;
            kept.push_back(&w);
            if (w.w.flash_size && ask.board.flash_size.empty()) l.size = w.w.flash_size;
            erase = std::max(erase, w.w.erase), l.together |= w.w.together;
            const std::string from = w.from.empty() ? "a task" : std::string(path_base(w.from));
            if (source.find(from) == std::string::npos) source += (source.empty() ? "" : ", ") + from;
        }
        l.source = tool + " in " + source;
        if (erase && (l.erase.empty() || fpga(ask.board))) l.erase = {{0, erase, ~u64{0} / erase}};
        const std::string bit = ask.board.bitstream.empty() ? std::string() : under(ask.root, ask.board.bitstream);
        struct Placed {
            FlashPiece piece;
            bool bits;
        };
        std::vector<Placed> placed;
        u64 end = 0;
        for (const Written* w : kept) {
            FlashLayout one;
            one.mapped = l.mapped, one.base = l.base;
            const u64 offset = l.mapped && l.base && w->w.offset >= l.base ? w->w.offset - l.base : w->w.offset;
            FlashPiece p;
            p.path = w->path, p.file = w->from, p.line = w->w.line, p.program = !ask.elf.empty() && w->path.substr(0, w->path.rfind('.')) == under(ask.root, ask.elf).substr(0, under(ask.root, ask.elf).rfind('.'));
            const bool ok = put(&one, p, w->w.follows ? end : offset, stop);
            l.notes.insert(l.notes.end(), one.notes.begin(), one.notes.end());
            if (!ok) continue;
            for (FlashPiece& q : one.pieces) {
                if (w->w.down) q.at = offset + 1 - std::min(offset + 1, q.size);
                end = q.at + q.size;
                const bool bits = q.what.starts_with("bitstream");
                placed.push_back({std::move(q), bits});
            }
        }
        // Two of a kind at one place are one or the other (a debug build's
        // bitstream, another board's): the board's own, else the newest.
        for (Placed& a : placed) {
            const auto better = std::ranges::find_if(placed, [&](const Placed& b) {
                if (&a == &b || a.piece.at != b.piece.at || a.bits != b.bits || a.piece.path == b.piece.path) return false;
                if ((a.piece.path == bit) != (b.piece.path == bit)) return b.piece.path == bit;
                const i64 x = changed_at(a.piece.path), y = changed_at(b.piece.path);
                return x != y ? y > x : &b < &a;
            });
            if (better == placed.end()) l.pieces.push_back(a.piece);
            else l.notes.push_back(a.piece.path + " goes to the same place (" + mem_hex(a.piece.at) + "): the layout has " + better->piece.name);
        }
        if (l.pieces.empty()) continue;
        found.push_back(std::move(l));
    }
    if (found.empty()) return;
    // The board's own tool's, else the one that writes the most.
    const auto best = std::ranges::max_element(found, {}, [&](const FlashLayout& l) { return (str_lower(l.source).starts_with(ask.board.flash + " ") && !ask.board.flash.empty() ? 1000 : 0) + l.pieces.size(); });
    out->push_back(std::move(*best));
}

// ---- the board's bitstream or program alone

void find_alone(const FlashAsk& ask, std::stop_token stop, std::vector<FlashLayout>* out) {
    if (!ask.board.set) return;
    FlashLayout l;
    l.name = "flash", l.source = "the run configuration's board";
    board_flash(ask.board, &l);
    if (fpga(ask.board)) {
        const std::string bit = !ask.board.bitstream.empty() ? ask.board.bitstream : newest_made(ask.root, {".bit", ".bin"});
        if (bit.empty()) return;
        (void)put(&l, {.name = "bitstream", .path = under(ask.root, bit)}, 0, stop);
    } else if (l.size && !ask.elf.empty()) {
        (void)put(&l, {.path = under(ask.root, ask.elf), .program = true}, {}, stop);
    }
    if (!l.pieces.empty()) out->push_back(std::move(l));
}

}  // namespace

const std::vector<FlashFinder>& flash_finders() {
    static const std::vector<FlashFinder> rows = {
        {"run.json", find_declared}, {"ESP-IDF", find_esp}, {"partitions", find_partitions}, {"commands", find_commands}, {"board", find_alone},
    };
    return rows;
}

std::vector<FlashLayout> flash_layouts(const FlashAsk& ask, std::stop_token stop) {
    std::vector<FlashLayout> out;
    for (const FlashFinder& f : flash_finders()) {
        if (!out.empty() || stop.stop_requested()) break;
        f.find(ask, stop, &out);
    }
    for (FlashLayout& l : out)
        for (const RegionUse& r : ask.regions)
            if (l.mapped && r.origin >= l.base && (!l.size || r.origin - l.base < l.size)) l.regions.push_back({r.name, r.origin, r.length, r.used, r.file, r.line});
    return out;
}

std::string flash_refused(const std::vector<FlashLayout>& all) {
    std::string first;
    size_t more = 0;
    for (const FlashLayout& l : all)
        for (const FlashIssue& i : flash_check(l, 0))
            if (i.severity == 1) first.empty() ? void(first = i.text) : void(++more);
    return first + (more ? " (and " + std::to_string(more) + " more)" : "");
}

}  // namespace blit
