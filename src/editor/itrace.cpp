// Instruction traces (itrace.hpp): the program's code, the buffer's file,
// and what the decoders found as steps through the source, a timeline and
// coverage.
#include "itrace.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

#include "../core/addrsrc.hpp"
#include "../core/elf.hpp"
#include "itracewalk.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"

namespace blit {

std::string it_hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%08llx", static_cast<unsigned long long>(v));
    return b;
}

// ---------------------------------------------------------------- the program

bool ItImage::take(std::shared_ptr<const Elf> elf, std::string* why) {
    set_ = insn_set(elf->machine());
    if (!set_) return *why = "blit does not follow " + elf->machine_name() + " code", false;
    flags_ = elf->wide() ? static_cast<u32>(kWide) : 0u;
    const std::string_view attributes = elf->data(".riscv.attributes");
    if (attributes.find("zcmp") != std::string_view::npos || attributes.find("zcmt") != std::string_view::npos) flags_ |= kPushPop;
    const std::string_view all = elf->bytes();
    for (const ElfSegment& s : elf->segments()) {
        if (s.type != 1 || !(s.flags & 1) || !s.filesz || s.offset > all.size() || s.filesz > all.size() - s.offset) continue;
        add(s.vaddr, std::string(all.substr(s.offset, s.filesz)));
    }
    if (parts_.empty()) return *why = "the program has no code to follow", false;
    return true;
}

void ItImage::add(u64 addr, std::string bytes) { parts_.push_back({addr, std::move(bytes)}); }

const ItImage::Part* ItImage::find(u64 addr) const {
    auto in = [&](const Part& p) { return addr >= p.addr && addr - p.addr < p.bytes.size(); };
    if (last_ < parts_.size() && in(parts_[last_])) return &parts_[last_];
    for (size_t i = 0; i < parts_.size(); ++i)
        if (in(parts_[i])) return last_ = i, &parts_[i];
    return nullptr;
}

u64 ItImage::sum() const {
    u64 h = 0xcbf29ce484222325;  // (FNV-1a)
    auto add = [&](u8 c) { h = (h ^ c) * 0x100000001b3; };
    for (const Part& p : parts_) {
        for (int i = 0; i < 64; i += 8) add(static_cast<u8>(p.addr >> i));
        for (const char c : p.bytes) add(static_cast<u8>(c));
    }
    return h;
}

std::optional<Insn> ItImage::at(u64 pc) const {
    const Part* p = set_ ? find(pc) : nullptr;
    Insn i;
    if (!p || !set_->read(p->bytes, static_cast<size_t>(pc - p->addr), pc, flags_, &i)) return std::nullopt;
    if (!(flags_ & kWide)) i.target &= 0xFFFFFFFF;
    return i;
}

// ---------------------------------------------------------------- the formats

const std::vector<ItFormat>& it_formats() {
    static const std::vector<ItFormat> kFormats = {
        {"mtb", "Arm Micro Trace Buffer", it_decode_mtb},
        {"etm4", "Arm ETMv4", it_decode_etm4},
        {"etrace", "RISC-V Efficient Trace", it_decode_etrace},
    };
    return kFormats;
}

const ItFormat* it_format(std::string_view id) {
    for (const ItFormat& f : it_formats())
        if (id == f.id) return &f;
    return nullptr;
}

u64 it_with(const ItRecording& r, std::string_view name, u64 otherwise) {
    const auto i = r.with.find(std::string(name));
    return i == r.with.end() ? otherwise : i->second;
}

ItTrace it_decode(const ItRecording& r, const ItImage& image) {
    ItTrace best;
    const ItFormat* f = it_format(r.format);
    if (!f) return best.why = "blit does not read traces of the format \"" + r.format + "\"", best;
    if (r.bytes.empty()) return best.why = "the buffer is empty: the unit recorded nothing", best;
    f->decode(r, image, &best);
    auto lost = [](const ItTrace& t) { return std::count_if(t.marks.begin(), t.marks.end(), [](const ItMark& m) { return m.kind == ItMark::kLost; }); };
    for (const auto& more : r.either) {
        ItRecording other = r;
        for (const auto& [name, value] : more) other.with[name] = value;
        ItTrace t;
        f->decode(other, image, &t);
        const auto a = lost(t), b = lost(best);
        if (t.why.empty() && (!best.why.empty() || a < b || (a == b && t.instructions > best.instructions))) best = std::move(t);
    }
    return best;
}

std::string it_unframe(std::string_view framed, u32 id, std::vector<u32>* at) {
    std::string out;
    u32 now = 0;
    auto data = [&](u32 of, u8 b, size_t i) {
        if (of != id) return;
        out += static_cast<char>(b);
        at->push_back(static_cast<u32>(i));
    };
    for (size_t p = 0; p + 16 <= framed.size();) {
        if (framed.substr(p, 4) == "\xFF\xFF\xFF\x7F") {  // (a full synchronisation, between frames)
            p += 4;
            continue;
        }
        const u8 last = static_cast<u8>(framed[p + 15]);
        for (size_t i = 0; i < 15; i += 2) {
            const u8 b = static_cast<u8>(framed[p + i]), low = last >> (i / 2) & 1;
            const bool names = b & 1;
            u32 then = now;  // (whose the odd byte is)
            if (names) {
                if (!low) then = b >> 1;
                now = b >> 1;
            } else data(now, static_cast<u8>(b | low), p + i);
            if (i + 1 < 15) data(then, static_cast<u8>(framed[p + i + 1]), p + i + 1);
        }
        p += 16;
    }
    return out;
}

// ---------------------------------------------------------------- as a file

namespace {

constexpr std::string_view kFirst = "blit instruction trace 1\n";

std::string one_line(std::string s) {
    std::replace(s.begin(), s.end(), '\n', ' ');
    return s;
}
std::string with_words(const std::map<std::string, u64>& with) {
    std::string s;
    for (const auto& [name, value] : with) s += " " + name + " " + std::to_string(value);
    return s;
}
bool with_read(std::string_view s, std::map<std::string, u64>* out) {
    while (!s.empty()) {
        const size_t a = s.find(' ');
        if (a == std::string_view::npos) return false;
        const std::string_view rest = s.substr(a + 1);
        const size_t n = std::min(rest.find(' '), rest.size());
        u64 v = 0;
        if (const auto [p, e] = std::from_chars(rest.data(), rest.data() + n, v); e != std::errc{} || p != rest.data() + n) return false;
        (*out)[std::string(s.substr(0, a))] = v;
        s = rest.substr(std::min(n + 1, rest.size()));
    }
    return true;
}

}  // namespace

bool looks_like_itrace(std::string_view head) { return head.starts_with(kFirst); }

std::string it_write(const ItRecording& r) {
    std::string s(kFirst);
    s += "format " + one_line(r.format) + "\nchip " + one_line(r.chip) + "\nprogram " + one_line(r.program) + "\nwrapped " + (r.wrapped ? "1" : "0") + "\n";
    if (r.code) s += "code " + it_hex(r.code).substr(2) + "\n";
    if (!r.with.empty()) s += "with" + with_words(r.with) + "\n";
    for (const auto& e : r.either) s += "either" + with_words(e) + "\n";
    s += "bytes " + std::to_string(r.bytes.size()) + "\n\n";
    return s + r.bytes;
}

bool it_read(std::string_view file, ItRecording* out, std::string* why) {
    if (!looks_like_itrace(file)) return *why = "this is no instruction trace of blit's", false;
    file.remove_prefix(kFirst.size());
    size_t bytes = std::string::npos;
    for (;;) {
        const size_t e = file.find('\n');
        if (e == std::string_view::npos) return *why = "the recording's first lines are cut short", false;
        const std::string_view line = file.substr(0, e);
        file.remove_prefix(e + 1);
        if (line.empty()) break;
        const size_t sp = std::min(line.find(' '), line.size());
        const std::string_view name = line.substr(0, sp), value = line.substr(std::min(sp + 1, line.size()));
        bool good = true;
        if (name == "format") out->format = value;
        else if (name == "chip") out->chip = value;
        else if (name == "program") out->program = value;
        else if (name == "code") good = std::from_chars(value.data(), value.data() + value.size(), out->code, 16).ec == std::errc{};
        else if (name == "wrapped") out->wrapped = value == "1";
        else if (name == "with") good = with_read(value, &out->with);
        else if (name == "either") good = with_read(value, &out->either.emplace_back());
        else if (name == "bytes") good = std::from_chars(value.data(), value.data() + value.size(), bytes).ec == std::errc{};
        if (!good) return *why = "the recording's line \"" + std::string(line.substr(0, 80)) + "\" can't be read", false;
    }
    if (bytes != std::string::npos && bytes > file.size()) return *why = "the recording is cut short: " + std::to_string(file.size()) + " of its " + std::to_string(bytes) + " bytes are there", false;
    out->bytes = file.substr(0, bytes);
    return true;
}

// ---------------------------------------------------------------- as it is shown

namespace {

struct Place {
    u32 function = 0, path = 0, line = 0;
    bool starts = false;  // (the function's first instruction)
};

// Who called whom, as the runs' ends tell. A trace starts in the middle:
// a return to where no call was seen is one to a function that was there
// from the start.
class Calls {
public:
    explicit Calls(ItSteps* out) : out_(out) {}
    u32 depth() const { return static_cast<u32>(frames_.size()) - 1; }
    // An instruction at `at` (so many run before it), of the function `p`.
    // True when it is not the function of the one before.
    bool in(const Place& p, u64 at) {
        bool enters = entered_;
        entered_ = false;
        if (frames_.empty()) frames_.push_back({}), begins_ = at;
        Frame& f = frames_.back();
        if (!f.named) f.named = true, f.is = p, f.from = f.outer ? begins_ : at, enters = true;
        else if (f.is.function != p.function) {  // (on into another without a call: a tail call)
            close(f, at);
            f.is = p, f.from = at, f.outer = false, enters = true;
        }
        return enters;
    }
    void call(u64 back) { frames_.push_back({.back = back}); }
    void except(u64 back) {
        if (tail_) {  // (the handler before it made way for this one)
            tail_ = false;
            return;
        }
        if (frames_.empty()) return;
        frames_.push_back({.back = back, .handler = true});
    }
    void ret(u64 to, u64 at) {
        entered_ = true;
        for (size_t i = frames_.size(); i-- > 1;) {
            if (frames_[i].handler) break;
            if (frames_[i].back == to) return cut(i, at);
        }
        // To a caller the trace did not see: around all there was, where
        // nothing is in between.
        size_t i = frames_.size();
        while (i > 0 && !frames_[i - 1].handler) --i;
        cut(i, at);
        if (!i) frames_.push_back({.outer = true});
    }
    // Out of a handler, to `to`, which `starts` a function or not; `chained`:
    // the trace said another handler follows.
    void leave(u64 to, bool starts, bool chained, u64 at) {
        entered_ = true;
        size_t i = frames_.size();
        while (i > 0 && !frames_[i - 1].handler) --i;
        if (!i) {  // (into what a handler that was there from the start interrupted)
            if (!chained && !starts) cut(0, at), begins_ = at;
            return;
        }
        const u64 back = frames_[i - 1].back;
        if (!chained && to >= back && to - back <= 4) return cut(i - 1, at);  // (4: past the instruction that trapped)
        if (chained || starts) {  // another handler, with nothing run between
            cut(i - 1, at);
            frames_.push_back({.back = back, .handler = true});
            tail_ = chained;
            return;
        }
        // Another thread's: this one's calls are kept until it goes on.
        cut(i - 1, at);
        for (Frame& f : frames_) close(f, at);
        waiting_[back] = std::move(frames_);
        frames_.clear();
        begins_ = at;
        for (u64 k = 0; k <= 4; k += 2)
            if (const auto w = waiting_.find(to - k); w != waiting_.end()) {
                frames_ = std::move(w->second);
                waiting_.erase(w);
                for (Frame& f : frames_) f.from = at, f.outer = false;
                break;
            }
    }
    void lost(u64 at) {
        cut(0, at);
        waiting_.clear();
        tail_ = false, entered_ = true;
    }

private:
    struct Frame {
        Place is{};
        u64 back = 0, from = 0;  // (where it returns to; what had run when it came)
        bool handler = false, named = false, outer = false;
    };
    void close(const Frame& f, u64 at) {
        if (f.named && at > f.from) out_->spans.push_back({f.from, at, f.is.function, f.is.path, f.is.line});
    }
    // Frames i and those inside it are done.
    void cut(size_t i, u64 at) {
        for (size_t k = frames_.size(); k-- > i;) close(frames_[k], at);
        if (i < frames_.size()) frames_.resize(i);
    }
    ItSteps* out_;
    std::vector<Frame> frames_;
    std::unordered_map<u64, std::vector<Frame>> waiting_;  // (threads', by where they go on)
    u64 begins_ = 0;           // what had run when the outermost frame's thread began to
    bool tail_ = false, entered_ = true;
};

}  // namespace

ItSteps it_steps(const ItTrace& t, const ItImage& image, const AddrSource& source) {
    ItSteps out;
    std::unordered_map<std::string, u32> ids{{"", 0}};
    auto name = [&](const std::string& s) {
        const auto [i, fresh] = ids.try_emplace(s, static_cast<u32>(out.names.size()));
        if (fresh) out.names.push_back(s);
        return i->second;
    };
    std::unordered_map<u64, Place> places;
    auto place = [&](u64 pc) -> const Place& {
        const auto [i, fresh] = places.try_emplace(pc);
        if (fresh) {
            const std::vector<SourceFrame> f = source.lookup(pc);
            if (!f.empty()) i->second.function = name(f.back().function);
            if (!f.empty() && f.front().line) i->second.path = name(f.front().path), i->second.line = f.front().line;
            u64 offset = 1;
            i->second.starts = source.elf().function_at(pc, &offset) && !offset;
        }
        return i->second;
    };
    Calls calls(&out);
    size_t m = 0;
    u64 at = 0;
    auto marks = [&](size_t run) {
        for (; m < t.marks.size() && t.marks[m].run <= run; ++m) {
            const ItMark& k = t.marks[m];
            if (k.kind == ItMark::kException) calls.except(k.pc);
            else calls.lost(at);
            out.steps.push_back({.pc = k.pc, .at = at, .mark = static_cast<i64>(m)});
        }
    };
    for (size_t r = 0; r < t.runs.size(); ++r) {
        marks(r);
        const ItRun& run = t.runs[r];
        for (u64 pc = run.from; pc < run.to;) {
            const Place& p = place(pc);
            const bool enters = calls.in(p, at);
            ItStep* last = out.steps.empty() || out.steps.back().mark >= 0 ? nullptr : &out.steps.back();
            if (!enters && last && last->line == p.line && last->path == p.path && last->function == p.function) ++last->count;
            else out.steps.push_back({.pc = pc, .at = at, .count = 1, .depth = calls.depth(), .function = p.function, .path = p.path, .line = p.line, .enters = enters});
            ++at;
            const auto i = image.at(pc);
            pc += i && i->size ? i->size : run.to - pc;
        }
        const bool more = r + 1 < t.runs.size();
        const u64 to = more ? t.runs[r + 1].from : 0;
        if (run.end == ItRun::kCall) calls.call(run.to);
        else if (run.end == ItRun::kReturn && more) calls.ret(to, at);
        else if (run.end == ItRun::kOutOf && more) {
            const bool said = m < t.marks.size() && t.marks[m].run == r + 1 && t.marks[m].kind == ItMark::kException;
            calls.leave(to, place(to).starts, said, at);
        }
    }
    marks(t.runs.size());
    calls.lost(at);
    out.instructions = at;
    return out;
}

void it_timeline(const ItTrace& t, const ItSteps& s, TraceIndex* out, TraceAbout* about) {
    const u32 track = out->track("program", -1, TraceKind::kThread);
    for (const ItSpan& f : s.spans) {
        const std::string& path = s.names[f.path];
        out->span(track, f.from, f.to, f.function ? s.names[f.function] : "(no function known)", 0, {}, f.line ? path + ":" + std::to_string(f.line) : "");
    }
    for (const ItStep& k : s.steps)
        if (k.mark >= 0) {
            const ItMark& m = t.marks[static_cast<size_t>(k.mark)];
            out->instant(track, k.at, (m.kind == ItMark::kLost ? "place lost: " : "") + m.text);
        }
    out->finish();
    about->spans = s.spans.size();
    about->unit = kInstructions;
}

std::vector<ItCovered> it_coverage(const ItSteps& s, const AddrSource& source, const ItImage& image) {
    std::map<std::string, std::pair<std::unordered_set<u32>, std::unordered_set<u32>>> files;  // (run; with code)
    for (const ItStep& k : s.steps)
        if (k.line) files[s.names[k.path]].first.insert(k.line);
    for (const ElfSymbol& f : source.elf().symbols()) {
        if (f.type != 2 || !f.size || f.size > 1 << 20 || !image.has(f.value)) continue;
        for (u64 pc = f.value; pc < f.value + f.size;) {
            const std::vector<SourceFrame> at = source.lookup(pc);
            if (!at.empty() && at.front().line)
                if (const auto i = files.find(at.front().path); i != files.end()) i->second.second.insert(at.front().line);
            const auto i = image.at(pc);
            pc += i && i->size ? i->size : 2;
        }
    }
    std::vector<ItCovered> out;
    for (auto& [path, lines] : files) {
        ItCovered c{path, {}, {}};
        c.hit.assign(lines.first.begin(), lines.first.end());
        for (const u32 l : lines.second)
            if (!lines.first.contains(l)) c.missed.push_back(l);
        std::sort(c.hit.begin(), c.hit.end());
        std::sort(c.missed.begin(), c.missed.end());
        out.push_back(std::move(c));
    }
    return out;
}

std::string it_summary(const ItTrace& t, const ItSteps& s) {
    std::string n = std::to_string(s.instructions);
    for (size_t i = n.size(); i > 3; i -= 3) n.insert(i - 3, ",");
    std::unordered_set<u32> functions;
    size_t lost = 0;
    for (const ItStep& k : s.steps)
        if (k.function) functions.insert(k.function);
    for (const ItMark& m : t.marks) lost += m.kind == ItMark::kLost || m.kind == ItMark::kOverflow;
    n += (s.instructions == 1 ? " instruction in " : " instructions in ") + std::to_string(functions.size()) + (functions.size() == 1 ? " function" : " functions");
    if (lost) n += ", its place lost " + (lost == 1 ? std::string("once") : lost == 2 ? std::string("twice") : std::to_string(lost) + " times");
    return n;
}

std::string it_mark_words(const ItMark& m, const ItRecording& r) {
    if (m.kind == ItMark::kException) return m.text;
    if (m.kind == ItMark::kPause) return m.text;
    std::string where = m.to > m.at + 1 ? "bytes " + std::to_string(m.at) + " to " + std::to_string(m.to - 1) : "byte " + std::to_string(m.at);
    return (m.kind == ItMark::kLost ? "place lost at " : "at ") + where + " of " + std::to_string(r.bytes.size()) + ": " + m.text;
}

bool read_itrace(std::string_view file, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop) {
    ItRecording r;
    if (!it_read(file, &r, why)) return false;
    const auto elf = Elf::read_file(r.program, why);
    ItImage image;
    if (!elf || !image.take(elf, why)) return *why = "The trace's program " + r.program + " can't be read: " + *why, false;
    const ItTrace t = it_decode(r, image);
    if (!t.why.empty()) return *why = t.why, false;
    if (stop.stop_requested()) return *why = "Stopped", false;
    it_timeline(t, it_steps(t, image, AddrSource(elf)), out, about);
    about->program = r.program;
    about->kind = r.chip.empty() ? it_format(r.format)->name : r.chip;
    return true;
}

}  // namespace blit
