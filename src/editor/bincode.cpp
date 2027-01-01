// The binary inspector's Instructions tab (bininspect.hpp): a section's,
// a function's or an address's instructions, by the toolchain's objdump.
// One that reads the file's own format is given the file (its symbols and
// source lines with it); where there is none, the bytes are given to one
// for the processor in an ELF made of them (rawdisasm.hpp).
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <format>

#include "addrsrc.hpp"
#include "amount.hpp"
#include "bininspect.hpp"
#include "custominsn.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kWindow = u64{32} << 10;  // (bytes of code at once)

// The address a line of objdump's starts with (~0: none), and whether the
// line is a function's label ("08000010 <main>:").
u64 address_of(std::string_view line, bool* label) {
    *label = false;
    const size_t from = line.find_first_not_of(" \t");
    if (from == std::string_view::npos) return ~0ull;
    size_t i = from;
    while (i < line.size() && std::isxdigit(static_cast<unsigned char>(line[i]))) ++i;
    if (i == from || i >= line.size()) return ~0ull;
    *label = line.substr(i).starts_with(" <") && line.ends_with(">:");
    if (line[i] != ':' && !*label) return ~0ull;
    return std::strtoull(std::string(line.substr(from, i - from)).c_str(), nullptr, 16);
}

class Code : public BinTab {
public:
    explicit Code(BinView& v) : BinTab(v), kind_(v.file->code) {
        const BinFile& f = *v_.file;
        for (u32 i = 0; i < f.sections.size() && section_ == ~0u; ++i)
            if (f.sections[i].use == BinSection::kCode && !f.sections[i].bytes.empty()) section_ = i;
        for (u32 i = 0; i < f.sections.size() && section_ == ~0u; ++i)
            if (f.sections[i].use == BinSection::kOther && !f.sections[i].bytes.empty()) section_ = i;  // (an image's ranges)
        // (From the entry, where the program says one.)
        if (f.has_entry)
            if (const u32 in = bin_section_at(f, f.entry & ~u64{1}, section_); in < f.sections.size() && f.sections[in].use == BinSection::kCode) section_ = in;
        if (section_ != ~0u) whole();
    }

    std::string keys() const override {
        return "Enter the line's source \xC2\xB7 n p the code after, before \xC2\xB7 a an address or a function \xC2\xB7 x its bytes \xC2\xB7 l " + std::string(lines_ ? "without" : "with") + " source lines \xC2\xB7 m another processor";
    }

    void show(const BinGoal& g) override {
        const BinFile& f = *v_.file;
        if (g.what == BinGoal::kSection && g.index < f.sections.size()) section_ = g.index, whole();
        if (g.what == BinGoal::kSymbol && g.index < f.symbols.size() && f.symbols[g.index].section < f.sections.size()) {
            const BinSymbol& s = f.symbols[g.index];
            section_ = s.section, title_ = f.name_of(g.index);
            addr_ = s.addr, len_ = std::max<u64>(s.size, 4);
            if (!s.size) len_ = std::min(kWindow, end() - addr_);
        }
        if (g.what == BinGoal::kRange) {
            const u32 in = bin_section_at(f, g.addr, g.index);
            if (in == ~0u) return v_.host.say("Nothing of " + v_.name + " is at " + bin_hex(g.addr), 1);
            section_ = in, title_.clear();
            // (The function it is in, whole.)
            const BinSymbol* s = f.symbol_at(g.addr);
            if (s && s->size && s->section == in) {
                title_ = f.name_of(static_cast<size_t>(s - f.symbols.data())), addr_ = s->addr, len_ = s->size;
            } else {
                addr_ = g.addr, len_ = std::min(g.len ? g.len : kWindow, end() - addr_);
            }
            want_ = g.addr;
        }
        out_.clear(), failed_.clear(), running_ = false, ran_ = false;
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Code&>(tab);
        lines_ = was.lines_;
        if (was.chosen_) kind_ = was.kind_, chosen_ = true;
        if (was.section_ == ~0u) return;
        const u32 in = bin_same_section(*was.v_.file, was.section_, *v_.file);
        if (in == ~0u) return;
        section_ = in, title_ = was.title_;
        const BinSection& s = v_.file->sections[in];
        // (A function's by its name: a build may have moved it.)
        for (u32 i = 0; i < v_.file->symbols.size() && !title_.empty(); ++i)
            if (v_.file->symbols[i].section == in && v_.file->name_of(i) == title_) return show({BinGoal::kSymbol, i, 0, 0});
        if (was.addr_ >= s.addr && was.addr_ - s.addr < s.bytes.size() && title_.empty()) addr_ = was.addr_, len_ = std::min(was.len_, end() - addr_);
        else whole();
    }

    void fill(BinPage& p) override {
        const BinFile& f = *v_.file;
        if (section_ == ~0u) return p.line_of("Nothing in it holds instructions", kBinMuted);
        const BinSection& in = f.sections[section_];
        if (!ran_ && !running_) run();
        p.add(title_.empty() ? bin_section_name(f, in) : title_, kBinAccent);
        p.add("  " + bin_span(addr_, len_) + "  " + size_text(len_));
        if (!title_.empty()) p.add("  in " + bin_section_name(f, in), kBinMuted);
        p.add("  " + (kind_.known() ? kind_.name.empty() ? f.machine : kind_.name : std::string("the processor is not known: m chooses it")), kBinMuted);
        if (title_.empty() && len_ < in.bytes.size()) p.add("  (n the next of " + size_text(in.bytes.size()) + ")", kBinMuted);
        p.end();
        p.end();
        if (!out_.empty()) return lines(p);
        p.line_of(running_ ? "Disassembling\xE2\x80\xA6" : failed_, kBinMuted);
    }

    bool key(const BinKey& k) override {
        const BinFile& f = *v_.file;
        if (k.shift || section_ == ~0u) return false;
        const u64 here = k.ref < at_.size() ? at_[k.ref] : addr_;
        switch (k.key) {
            case BinKey::kEnter: {
                if (k.ref >= at_.size()) return true;
                const BinSymbol* s = f.symbol_at(here);
                if (!to_line(here, s)) v_.host.say("Nothing says what source " + bin_hex(here) + " is from (built without -g?)", 1);
                return true;
            }
            case 'x': return v_.show("Hex", {BinGoal::kRange, section_, here, 1}), true;
            case 'l': return lines_ = !lines_, again(), true;
            case 'm': {
                std::vector<std::string> names;
                for (const CodeKind& c : code_kinds()) names.push_back(c.name);
                v_.host.choose("Whose instructions are they", names, [this](int i) {
                    if (i < 0 || static_cast<size_t>(i) >= code_kinds().size()) return;
                    kind_ = code_kinds()[static_cast<size_t>(i)], chosen_ = true;
                    again();
                });
                return true;
            }
            case 'a':
                v_.host.ask("Go to the address, or a function", {}, [this](const std::string& typed) {
                    if (!typed.empty()) go(typed);
                });
                return true;
            case 'n':
            case 'p': return step(k.key == 'n'), true;
            default: return false;
        }
    }

    bool go(const std::string& where) {
        const std::string w(str_trim(where));
        const BinFile& f = *v_.file;
        char* stop = nullptr;
        const u64 n = std::strtoull(w.c_str(), &stop, 0);
        if (!w.empty() && !*stop) return v_.show("Instructions", {BinGoal::kRange, section_, n, 0}), true;
        for (u32 i = 0; i < f.symbols.size(); ++i)
            if (!f.symbols[i].needed && (f.symbols[i].name == w || f.name_of(i) == w || f.name_of(i).starts_with(w + "("))) return v_.show("Instructions", {BinGoal::kSymbol, i, 0, 0}), true;
        return v_.host.ask_again()("No function " + w + " in " + v_.name), true;
    }

private:
    u64 end() const { return v_.file->sections[section_].addr + v_.file->sections[section_].bytes.size(); }

    void whole() {
        const BinSection& s = v_.file->sections[section_];
        title_.clear(), addr_ = s.addr, len_ = std::min<u64>(kWindow, s.bytes.size());
    }

    void again() {
        out_.clear(), failed_.clear(), ran_ = false;
        v_.refresh();
    }

    // The code after what is shown, or before it: in the same section.
    void step(bool on) {
        const BinSection& s = v_.file->sections[section_];
        if (on ? addr_ + len_ >= end() : addr_ <= s.addr) return v_.host.say(on ? "The section's end" : "The section's start");
        const u64 from = on ? addr_ + len_ : addr_ - std::min(kWindow, addr_ - s.addr);
        len_ = on ? std::min(kWindow, end() - from) : addr_ - from;
        addr_ = from, title_.clear();
        again();
    }

    bool to_line(u64 addr, const BinSymbol* s) {
        if (const auto d = v_.debug()) {
            for (const SourceFrame& f : d->lookup(addr))
                if (!f.path.empty() && f.line) return v_.host.source(f.path, f.line, {});
        }
        if (!s) return false;
        return v_.to_source(static_cast<u32>(s - v_.file->symbols.data())), true;
    }

    void run() {
        const BinFile& f = *v_.file;
        const BinSection& s = f.sections[section_];
        ran_ = running_ = true;
        const u64 asked = ++asked_;
        // Those that read the file itself, unless a processor was chosen for it.
        std::string own;
        const std::string range = std::format(" --start-address=0x{:x} --stop-address=0x{:x} ", addr_, addr_ + len_);
        const std::string scratch = v_.host.scratch() + "/inspect-" + std::to_string(::getpid());
        // (A member of an archive is given out of it; a file that is not on this machine, its bytes.)
        const bool member = s.part < f.parts.size(), here = !member && !v_.path.empty() && !is_remote(v_.path);
        const u64 from = member ? f.parts[s.part].offset : 0, size = member ? f.parts[s.part].size : f.bytes ? f.bytes->size() : 0;
        const std::string file = here ? v_.path : scratch + ".part";
        if (!f.objdumps.empty() && f.bytes && !chosen_) {
            for (const std::string& o : f.objdumps) own += o + " ";
            own = "for o in " + own + "; do command -v \"$o\" >/dev/null 2>&1 && \"$o\" -d " + (lines_ ? "-l " : "") + "-C -j " + sh_word(s.tool.empty() ? s.name : s.tool) + range + sh_word(file) + " && exit 0; done; exit 127";
        }
        std::string bytes;
        if (kind_.known() && addr_ >= s.addr && addr_ - s.addr < s.bytes.size()) bytes = s.bytes.substr(static_cast<size_t>(addr_ - s.addr), static_cast<size_t>(len_));
        if (own.empty() && bytes.empty()) {
            failed_ = kind_.known() ? "No bytes of it are in the file" : "The file does not say whose instructions these are: m chooses the processor";
            running_ = false;
            return;
        }
        v_.host.work([this, asked, own, file = here ? std::string() : file, from, size, held = v_.file, bytes = std::move(bytes), kind = kind_, at = addr_, scratch, project = v_.host.root()](std::stop_token stop) -> std::function<void()> {
            std::string out, why;
            bool ok = false, raw = false;
            if (!own.empty()) {
                if (!file.empty() && !fs_write(file, held->bytes->substr(static_cast<size_t>(from), static_cast<size_t>(size)), &why)) return [this, asked, why] { came(asked, {}, "Nothing could be written to disassemble: " + why); };
                ok = fs_run(parent_of(scratch), own, &out, 60'000, stop) && has_code(out);
                if (!file.empty()) ::unlink(file.c_str());
            }
            if (!ok && !bytes.empty()) {
                const std::string elf = scratch + ".elf";
                if (fs_write(elf, code_elf(kind, {{at, bytes}}), &why)) {
                    ok = raw = fs_run(parent_of(scratch), code_command(kind, elf), &out, 60'000, stop) && has_code(out);
                    ::unlink(elf.c_str());
                }
            }
            if (!ok) return [this, asked, names = kind.known() ? objdumps_for(kind.machine) : held->objdumps] {
                std::string any;
                for (const std::string& n : names) any += (any.empty() ? "" : " or ") + n;
                came(asked, {}, "Not disassembled: is " + (any.empty() ? std::string("an objdump for its processor") : any) + " installed?");
            };
            // The folder's custom instructions, which no objdump knows, by its description of them.
            std::vector<u64> custom;
            if (const std::shared_ptr<const InsnBook> book = kind.known() ? insn_book_of(project) : nullptr)
                out = insn_disassembly(*book, kind.machine, kind.little, out, [&](u64 a) { return a >= at && a - at < bytes.size() ? std::string_view(bytes).substr(static_cast<size_t>(a - at), 8) : std::string_view(); }, &custom);
            return [this, asked, raw, out = std::move(out), custom = std::move(custom)]() mutable { came(asked, std::move(out), {}, raw, std::move(custom)); };
        });
    }

    static bool has_code(std::string_view out) {
        bool label = false;
        for (const std::string_view l : str_split(out, '\n'))
            if (address_of(l, &label) != ~0ull) return true;
        return false;
    }

    void came(u64 asked, std::string out, std::string why, bool raw = false, std::vector<u64> custom = {}) {
        if (asked != asked_) return;  // (another was asked for since)
        running_ = false, raw_ = raw, out_ = std::move(out), failed_ = std::move(why), custom_ = std::move(custom);
        if (v_.front() == "Instructions") v_.refresh(want_ == ~0ull ? i64{BinView::kHead} : i64{-1});
    }

    // objdump's lines, its own headers left out: labels, source lines, code.
    void lines(BinPage& p) {
        at_.clear();
        bool started = false;
        for (std::string_view l : str_split(out_, '\n')) {
            while (l.ends_with('\r') || l.ends_with(' ')) l.remove_suffix(1);
            bool label = false;
            const u64 at = address_of(l, &label);
            if (!started && at == ~0ull) continue;
            started = true;
            if (raw_ && (label || (l.empty() && at_.empty()))) continue;  // (the bytes' own label: the file's symbols say more)
            if (l.empty()) {
                p.end();
                continue;
            }
            if (at == ~0ull || l.starts_with("Disassembly of")) {
                p.line_of(l, kBinMuted);
                continue;
            }
            if (const std::string here = raw_ ? named(at, true) : std::string(); !here.empty()) {
                if (!at_.empty()) p.end();
                at_.push_back(at);
                p.line_of(here + ":", kBinName, static_cast<u32>(at_.size() - 1));
            }
            at_.push_back(at);
            if (label) {
                p.add(l, kBinName);
            } else {
                const size_t colon = l.find(':');
                p.add(l.substr(0, colon + 1), kBinMuted), p.add(raw_ ? target(l.substr(colon + 1)) : std::string(l.substr(colon + 1)), std::ranges::binary_search(custom_, at) ? kBinAccent : kBinPlain);
            }
            p.end(static_cast<u32>(at_.size() - 1));
            if (want_ != ~0ull && at >= want_ && !label) p.line = p.lines() - 1, want_ = ~0ull;
        }
        want_ = ~0ull;
        if (at_.empty()) p.line_of("The objdump printed no instructions", kBinMuted);
    }

    // The file's symbol at an address, or that and how far past it ("": none).
    std::string named(u64 addr, bool start) const {
        const BinSymbol* s = v_.file->symbol_at(addr);
        if (!s || (start && s->addr != addr)) return {};
        return std::string(v_.file->name_of(static_cast<size_t>(s - v_.file->symbols.data()))) + (addr == s->addr ? std::string() : std::format("+0x{:x}", addr - s->addr));
    }
    // "bl 0x8000120 <.text+0x20>", from bytes with no symbols of their own:
    // where it goes, by the file's.
    std::string target(std::string_view code) const {
        std::string l(code);
        const size_t open = l.rfind(" <"), at = open == std::string::npos ? open : l.find_last_of(" \t", open - 1);
        if (at == std::string::npos || !l.ends_with('>')) return l;
        const std::string to = named(std::strtoull(l.c_str() + at + 1, nullptr, 16), false);
        l.resize(open);
        return to.empty() ? l : l + " <" + to + ">";
    }

    CodeKind kind_;
    bool raw_ = false;     // (its bytes alone were disassembled: the names are put in here)
    bool chosen_ = false;  // (the processor was chosen here)
    u32 section_ = ~0u;
    u64 addr_ = 0, len_ = 0, want_ = ~0ull;
    std::string title_;    // (a function's: "" a section's)
    std::string out_, failed_;
    bool running_ = false, ran_ = false, lines_ = true;
    u64 asked_ = 0;
    std::vector<u64> at_;  // (each line's address, by its ref)
    std::vector<u64> custom_;  // (those of the project's custom instructions, in order)
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_code(BinView& v) { return std::make_unique<Code>(v); }

}  // namespace blit
