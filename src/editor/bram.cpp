#include "bram.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <functional>

#include "elf.hpp"
#include "engine.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "memtext.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

constexpr const char* kFolder = ".blit/bram";
constexpr u64 kMostFile = 256u << 20;

std::string words_of(const std::vector<std::string>& options) {
    std::string out;
    for (const std::string& o : options) out += " " + sh_word(o);
    return out;
}

// icestorm (icebram/icebram.cc, icepack): the design's text on stdin, the
// new one on stdout, what it did on stderr (-v). It fails when it finds no
// memory with that content, or parts of one only.
std::vector<std::string> icestorm(const BramFiles& f) {
    return {sh_word(f.programs[0]) + " -v " + sh_word(f.from) + " " + sh_word(f.to) + " < " + sh_word(f.design) + " > " + sh_word(f.changed),
            sh_word(f.programs[1]) + words_of(f.pack) + " " + sh_word(f.changed) + " " + sh_word(f.made)};
}
// Project Trellis (libtrellis/tools/ecpbram.cpp, ecppack.cpp).
std::vector<std::string> trellis(const BramFiles& f) {
    return {sh_word(f.programs[0]) + " -v -i " + sh_word(f.design) + " -o " + sh_word(f.changed) + " -f " + sh_word(f.from) + " -t " + sh_word(f.to),
            sh_word(f.programs[1]) + words_of(f.pack) + " " + sh_word(f.changed) + " " + sh_word(f.made)};
}
// AMD's UpdateMEM (UG1580, "Arguments for updatemem").
std::vector<std::string> updatemem(const BramFiles& f) {
    return {sh_word(f.programs[0]) + " -force -meminfo " + sh_word(f.design) + " -data " + sh_word(f.to) + " -bit " + sh_word(f.bitstream) + " -proc " + sh_word(f.instance) + words_of(f.pack) + " -out " +
            sh_word(f.made)};
}

std::string size_said(u64 b) { return b < 1024 ? std::to_string(b) + " B" : std::format("{:.1f} KB", static_cast<double>(b) / 1024); }

std::string without_ext(const std::string& path) {
    const size_t slash = path.rfind('/'), dot = path.rfind('.');
    return dot == std::string::npos || (slash != std::string::npos && dot < slash) ? path : path.substr(0, dot);
}

std::optional<u64> number(std::string_view s) {
    const bool hex = s.starts_with("0x") || s.starts_with("0X");
    if (hex) s.remove_prefix(2);
    u64 v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v, hex ? 16 : 10);
    if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) return {};
    return v;
}

}  // namespace

const std::vector<BramTool>& bram_tools() {
    static const std::vector<BramTool> kTools = {
        {"icebram", ".asc", ".bin", {"icebram", "icepack"}, true, 256, false, icestorm, nullptr},
        {"ecpbram", ".config", ".bit", {"ecpbram", "ecppack"}, true, 512, false, trellis, [](std::string_view a, std::string_view b) { return !trellis_bram_same(a, b); }},
        {"updatemem", ".mmi", ".bit", {"updatemem", ""}, false, 1, true, updatemem, nullptr},
    };
    return kTools;
}

const BramTool* bram_tool(std::string_view name) {
    for (const BramTool& t : bram_tools())
        if (t.name == name) return &t;
    return nullptr;
}

const BramTool* bram_tool_for(std::string_view design) {
    for (const BramTool& t : bram_tools())
        if (design.ends_with(t.design)) return &t;
    return nullptr;
}

std::vector<MmiMemory> mmi_memories(std::string_view xml) {
    std::vector<MmiMemory> out;
    const std::unique_ptr<XmlNode> tree = xml_parse(xml);
    const std::function<void(const XmlNode&, const std::function<void(const XmlNode&)>&)> each = [&](const XmlNode& n, const std::function<void(const XmlNode&)>& f) {
        for (const auto& k : n.kids) f(*k), each(*k, f);
    };
    each(*tree, [&](const XmlNode& n) {
        if (n.name != "Processor" && n.name != "MemoryArray") return;
        MmiMemory m;
        m.instance = n.attr("InstPath");
        m.processor = n.name == "Processor";
        u64 low = ~0ull, high = 0, rows = 0;
        each(n, [&](const XmlNode& k) {
            if (k.name == "AddressSpace") {  // (its bytes' addresses, the last among them)
                const std::optional<u64> a = number(k.attr("Begin")), b = number(k.attr("End"));
                if (a && b && *b >= *a) low = std::min(low, *a), high = std::max(high, *b + 1);
            } else if (k.name == "MemoryLayout") {
                if (const std::optional<u64> w = number(k.attr("CoreMemory_Width"))) m.bits = static_cast<u32>(std::min<u64>(*w, 4096));
            } else if (k.name == "DataWidth" && m.processor) {
                if (const std::optional<u64> msb = number(k.attr("MSB")); msb && *msb < 4096) m.bits = std::max(m.bits, static_cast<u32>(*msb) + 1);
            } else if (k.name == "AddressRange") {
                if (const std::optional<u64> e = number(k.attr("End")); e && *e < (1ull << 40)) rows = std::max(rows, *e + 1);
            }
        });
        if (m.processor && high) m.begin = low, m.bytes = high - low;
        else if (!m.processor) m.bytes = rows * m.bits / 8;
        if (!m.instance.empty()) out.push_back(std::move(m));
    });
    return out;
}

std::string bram_explained(std::string_view output, const std::string& placed) {
    const auto has = [&](std::string_view s) { return output.find(s) != std::string_view::npos; };
    if (has("Found some bitslices up to"))  // (some of its bits are nowhere)
        return "only some bits of " + placed + " are in the design's block RAM. It was placed with another version of that file (place and route it once more, and leave the file alone from then on), or synthesis left out bits that nothing in the design reads";
    if (has("No memory instances were replaced"))
        return "the design's block RAM does not hold what " + placed + " says it was placed with. Place and route once more with " + placed + " as it is, and leave that file alone from then on (the program goes in its own)";
    if (has("Conflicting from pattern"))
        return "parts of " + placed + " are alike, so the memory cannot be told apart in the design. Place the design with random words: \"Write a memory file to place a design with\"";
    return {};
}

bool trellis_bram_same(std::string_view before, std::string_view after) {
    // (".bram_init 3", then lines of numbers, up to the next line that starts with a dot or an empty one.)
    const auto contents = [](std::string_view t) {
        std::vector<std::string> out;
        bool in = false;
        for (size_t at = 0; at < t.size();) {
            const size_t nl = std::min(t.find('\n', at), t.size());
            const std::string_view line = str_trim(t.substr(at, nl - at));
            at = nl + 1;
            if (line.starts_with(".")) in = line.starts_with(".bram_init");
            if (!in) continue;
            if (line.starts_with(".")) out.emplace_back();
            for (const std::string_view w : str_split(line, ' '))
                if (!w.empty()) out.back() += w, out.back() += ' ';
        }
        std::ranges::sort(out);
        return out;
    };
    return contents(before) == contents(after);
}

BramPlan bram_plan(const BramTool& tool, const std::string& program_name, std::string program, const std::string& placed_name, std::string_view placed, const MmiMemory* memory, std::optional<u64> base,
                   u32 width) {
    BramPlan p;
    std::string why;
    std::vector<std::string> was;
    u32 bits = memory ? memory->bits : 0;
    size_t count = 0;
    if (tool.finds) {
        MemText m;
        if (!mem_read(placed, mem_form(placed_name, placed), &m, &why) || !mem_dense(m, 0, &was, &why)) return p.why = placed_name + ": " + why, p;
        if (was.empty()) return p.why = placed_name + " has no words", p;
        bits = m.bits;
        if (width && static_cast<u32>(width) != bits) return p.why = std::format("board.memory.width is {}, and {}'s words have {} bits", width, placed_name, bits), p;
        was.resize((was.size() + tool.block - 1) / tool.block * tool.block, std::string(m.bytes(), '\0'));
        count = was.size();
    } else {
        if (width) bits = width;
        if (memory && bits) count = static_cast<size_t>(memory->bytes * 8 / bits);
        if (!base && memory && memory->processor && memory->bytes) base = memory->begin;
    }
    const auto said = [&](u64 used, u64 from) {
        const u64 all = static_cast<u64>(count) * bits / 8;
        return size_said(used) + (all ? " of " + size_said(all) : std::string()) + std::format(", from 0x{:08x}", from);
    };
    std::vector<std::string> words;
    if (is_elf(program)) {
        const std::shared_ptr<const Elf> elf = Elf::read(std::move(program), &why);
        if (!elf) return p.why = program_name + ": " + why, p;
        if (!bits) return p.why = "the .mmi does not say how wide " + memory->instance + "'s words are: board.memory.width does", p;
        if (!count) {  // (its size is not said: as large as the program)
            u64 end = 0;
            const u64 from = base ? *base : mem_base(*elf, 1u << 16).value_or(0);
            for (const ElfSegment& s : elf->segments())
                if (s.type == 1 && s.filesz) end = std::max(end, s.paddr + s.filesz);
            const u64 bytes = end > from ? end - from : 0;
            if (bytes > (64u << 20)) return p.why = std::format("{} loads bytes from 0x{:x} to 0x{:x}: board.memory.base says where the block RAM starts", program_name, from, end - 1), p;
            count = static_cast<size_t>((bytes * 8 + bits - 1) / bits);
            base = from;
        }
        MemProgram m;
        if (!mem_from_elf(*elf, bits, count, base, &m, &why)) return p.why = program_name + ": " + why + (base ? "" : " (board.memory.base says where it starts)"), p;
        words = std::move(m.words);
        p.said = said(m.used, m.base) + (m.left.empty() ? "" : "; not in it: " + m.left);
        if (memory && memory->processor) return p;  // (updatemem lays the ELF out itself, by its address space)
    } else {
        MemText m;
        const MemForm form = mem_form(program_name, program);
        if (!mem_read(program, form, &m, &why)) return p.why = program_name + " is neither an ELF nor a memory's words: " + why, p;
        if (m.words.empty()) return p.why = program_name + " has no words", p;
        if (bits && m.bits > bits) return p.why = std::format("{}'s words have {} bits, and the memory's {}", program_name, m.bits, bits), p;
        if (!mem_dense(m, 0, &words, &why)) return p.why = program_name + ": " + why, p;
        if (!bits) bits = m.bits;
        if (count && words.size() > count) return p.why = std::format("{} has {} words, and the memory {}", program_name, words.size(), count), p;
        p.said = said(static_cast<u64>(words.size()) * bits / 8, base.value_or(0));
        if (count) words.resize(count, std::string((m.bits + 7) / 8, '\0'));
    }
    p.to = tool.finds ? mem_hex(words, bits) : mem_hex(words, bits, memory && memory->processor ? memory->begin : 0);
    if (tool.finds) {
        p.from = mem_hex(was, bits);
        p.same = p.from == p.to;
    }
    return p;
}

BramDone bram_replace(const std::string& root, const Board& board, const std::string& elf, std::stop_token stop) {
    BramDone d;
    const Board::Memory& mem = board.memory;
    std::string host, there;
    split_remote(root, &host, &there);
    const std::string machine = host.empty() ? std::string() : root.substr(0, root.size() - there.size());
    const auto at = [&](const std::string& path) { return path.starts_with('/') ? machine + path : is_remote(path) ? path : root + "/" + path; };
    const auto is_there = [&](const std::string& path) { return !path.empty() && fs_kind(at(path)) == 1; };
    const auto no = [&](const std::string& why) {
        d.why = why;
        return d;
    };
    // The design, and so the tool.
    if (!mem.tool.empty() && !bram_tool(mem.tool)) {
        std::string names;
        for (const BramTool& t : bram_tools()) names += (names.empty() ? "" : ", ") + std::string(t.name);
        return no("No block RAM tool called " + mem.tool + " (" + names + ")");
    }
    std::vector<std::string> kinds;
    for (const BramTool& t : bram_tools())
        if (mem.tool.empty() || t.name == mem.tool) kinds.emplace_back(t.design);
    std::string design = mem.design;
    for (const std::string& k : kinds)  // (beside the board's bitstream, of the same name)
        if (design.empty() && !board.bitstream.empty() && is_there(without_ext(board.bitstream) + k)) design = without_ext(board.bitstream) + k;
    if (design.empty()) design = newest_made(root, kinds);
    if (design.empty()) {
        std::string names;
        for (const std::string& k : kinds) names += (names.empty() ? "" : k == kinds.back() ? " or " : ", ") + k;
        return no("No placed design to put the program in: the build's " + names + " (board.memory.design names it)");
    }
    const BramTool* tool = !mem.tool.empty() ? bram_tool(mem.tool) : bram_tool_for(design);
    if (!tool) return no(design + " is no design blit can put a program in (board.memory.tool says which tool takes it)");
    std::string before, why;
    if (!fs_read_whole(at(design), &before, &why, kMostFile, stop)) return no("Cannot read " + design + (why.empty() ? "" : ": " + why));
    // The program.
    const std::string program = !mem.program.empty() ? mem.program : elf;
    if (program.empty()) return no("No program to put in the block RAM: the board's elf, or board.memory.program");
    std::string bytes;
    if (!fs_read_whole(at(program), &bytes, &why, kMostFile, stop)) return no("Cannot read " + program + (why.empty() ? "" : ": " + why));
    // Where it goes.
    BramFiles f;
    MmiMemory memory;
    std::string placed_text;
    f.design = design;
    f.pack = mem.pack;
    if (tool->finds) {
        std::string placed = mem.placed;
        if (placed.empty()) {  // (the file the design's $readmemh reads, where there is one)
            std::string out;
            fs_run(root, "grep -rhE '\\$readmem[hb]' --include='*.v' --include='*.sv' --include='*.vh' --include='*.svh' . 2>/dev/null", &out, 20'000, stop);
            std::vector<std::string> names;
            for (const std::string_view line : str_split(out, '\n'))  // (each a source's: a comment begun on one ends with it)
                for (std::string& n : mem_named(line))
                    if (std::ranges::find(names, n) == names.end()) names.push_back(std::move(n));
            if (names.size() != 1) {
                std::string list;
                for (const std::string& n : names) list += (list.empty() ? "" : ", ") + n;
                return no("Which memory? board.memory.placed names the file the design was placed with, which its $readmemh reads" + (list.empty() ? std::string() : " (" + list + ")"));
            }
            placed = names[0];
            if (!is_there(placed)) {  // (read from where synthesis ran, or beside the source)
                const std::string beside = std::string(path_dir(design)) + "/" + placed;
                if (is_there(beside)) placed = beside;
                else if (fs_run(root, "find . -path '*/.*' -prune -o -type f -name " + sh_quote(path_base(placed)) + " -print 2>/dev/null", &out, 20'000, stop) && std::ranges::count(out, '\n') == 1)
                    placed = std::string(str_trim(out)).substr(out.starts_with("./") ? 2 : 0);
            }
        }
        if (placed == program) return no(placed + " is both the program and what the design was placed with: once the program changes, the design no longer has it. Place the design with a file of its own (\"Write a memory file to place a design with\")");
        if (!fs_read_whole(at(placed), &placed_text, &why, kMostFile, stop)) return no("Cannot read " + placed + ", which the design was placed with" + (why.empty() ? "" : ": " + why));
        f.from = placed;
    } else {
        const std::vector<MmiMemory> all = mmi_memories(before);
        if (all.empty()) return no(design + " describes no memory");
        auto it = all.begin();
        if (!mem.instance.empty()) it = std::ranges::find(all, mem.instance, &MmiMemory::instance);
        if (it == all.end() || (mem.instance.empty() && all.size() > 1)) {
            for (const MmiMemory& m : all) d.choices.push_back(m.instance);
            return no(mem.instance.empty() ? design + " describes " + std::to_string(all.size()) + " memories (board.memory.instance says which)" : design + " describes no " + mem.instance);
        }
        memory = *it;
        f.instance = memory.instance;
        f.bitstream = !board.bitstream.empty() ? board.bitstream : without_ext(design) + std::string(tool->made);
        if (!is_there(f.bitstream) && board.bitstream.empty()) f.bitstream = newest_made(root, {std::string(tool->made)});
        if (!is_there(f.bitstream)) return no("No bitstream to put the program in: the board's bitstream, or a " + std::string(tool->made) + " beside " + design);
    }
    std::optional<u64> base;
    if (!mem.base.empty() && !(base = number(mem.base))) return no("board.memory.base is no address: " + mem.base);
    const std::string placed = f.from;
    const BramPlan plan = bram_plan(*tool, program, std::move(bytes), placed, placed_text, tool->finds ? nullptr : &memory, base, static_cast<u32>(std::max(0, mem.width)));
    if (!plan.why.empty()) return no(plan.why);
    // Its programs.
    for (const std::string_view n : tool->programs) {
        if (n.empty()) continue;
        std::string path = Engine::which(host, std::string(n));
        if (path.empty() && tool->beside_vivado)
            if (const std::string vivado = vivado_installed(machine); !vivado.empty())
                if (const std::string beside = std::string(path_dir(vivado)) + "/" + std::string(n); fs_kind(machine + beside) == 1) path = beside;
        if (path.empty()) return no(not_installed(n, host) + (tool->beside_vivado ? " (nor beside Vivado)" : ""));
        f.programs.push_back(path);
    }
    // Its files, in a folder of blit's own.
    const std::string folder = kFolder, name = std::string(path_base(without_ext(design)));
    if (!fs_mkdirs(root + "/" + folder, &why)) return no("Cannot make " + folder + ": " + why);
    (void)fs_write(root + "/" + folder + "/.gitignore", "*\n", &why);
    f.to = plan.to.empty() ? program : folder + "/program.mem";
    f.changed = folder + "/" + name + std::string(tool->design);
    f.made = folder + "/" + name + std::string(tool->made);
    if (!plan.to.empty() && !fs_write(root + "/" + f.to, plan.to, &why)) return no("Cannot write " + f.to + ": " + why);
    if (tool->finds) {
        f.from = folder + "/placed.mem";
        if (!fs_write(root + "/" + f.from, plan.from, &why)) return no("Cannot write " + f.from + ": " + why);
    }
    std::string out;
    if (fs_kind(root + "/" + f.made) == 1) fs_run(root, "rm -f " + sh_word(f.made), &out, 10'000);  // (the last one's: never taken for this one's)
    const std::vector<std::string> commands = tool->commands(f);
    for (size_t i = 0; i < commands.size(); ++i) {
        out.clear();
        const bool well = fs_run(root, "{ " + commands[i] + "; } 2>&1", &out, 300'000, stop);
        if (stop.stop_requested()) return no("Stopped");
        if (!well) {
            d.output = commands[i] + "\n" + out;
            std::string said = bram_explained(out, placed);
            if (said.empty()) {  // (its last words)
                const std::string_view all = str_trim(out);
                said = std::string(all.substr(all.rfind('\n') + 1));
            }
            return no(std::string(tool->programs[i]) + " failed" + (said.empty() ? "" : ": " + said));
        }
        if (i == 0 && tool->changed && !plan.same) {
            std::string after;
            if (!fs_read_whole(root + "/" + f.changed, &after, &why, kMostFile, stop)) return no("Cannot read " + f.changed + (why.empty() ? "" : ": " + why));
            if (!tool->changed(before, after)) return no(std::string(tool->programs[0]) + " replaced nothing: " + bram_explained("No memory instances were replaced", placed));
        }
    }
    if (!is_there(f.made)) {
        d.output = out;
        return no(std::string(tool->name) + " made no " + f.made);
    }
    d.made = f.made;
    d.said = std::string(path_base(program)) + " is in " + std::string(path_base(f.made)) + "'s block RAM (" + plan.said + ")";
    return d;
}

}  // namespace blit
