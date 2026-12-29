// FST files read into lanes through libfst (third_party/libfst, MIT, at a
// pinned commit): its header, hierarchy and value changes, as
// doc/block_format.txt in libfst describes them, into the same Wave a VCD
// dump is read into (wave.hpp).
#include "wave.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <cerrno>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>

#include "qos.hpp"
#include "u128.hpp"
#include "wavewire.hpp"

extern "C" {
#include "fstapi.h"
// Where libfst's own checks go back to on this thread, instead of ending
// the process (third_party/libfst/config.h); null: nowhere. And the most it
// may allocate at once, and the note of what it holds for this file. After
// it came back: the files it left open closed, and its memory freed.
struct blit_fst_own;
blit_fst_own* blit_fst_own_new();
void blit_fst_own_delete(blit_fst_own* own);
void blit_fst_catch(std::jmp_buf* to, size_t most, blit_fst_own* own);
void blit_fst_release(blit_fst_own* own);
}

namespace blit {

namespace {

constexpr size_t kPiece = 1 << 20;  // the most changes' bytes added under one hold of the Wave's lock
constexpr u32 kMaxWidth = 1 << 20;  // bits of a variable (a wider one keeps its lowest), as for VCD
constexpr size_t kMaxNotes = 50;

// FST's block types (fstapi.h's FST_BL_*), and the header block's length.
enum : u8 { kHdr = 0, kVcData = 1, kHier = 4, kVcDynAlias = 5, kHierLz4 = 6, kHierLz4Duo = 7, kVcDynAlias2 = 8, kZWrapper = 254, kSkip = 255 };
constexpr u64 kHdrLength = 329;

// FST's variable types (FST_VT_*, 0 to 29) as blit's kinds.
constexpr VarKind kVarKinds[] = {
    VarKind::kEvent,   VarKind::kInteger,  VarKind::kParameter, VarKind::kReal,     VarKind::kParameter, VarKind::kReg,
    VarKind::kSupply0, VarKind::kSupply1,  VarKind::kTime,      VarKind::kTri,      VarKind::kTriAnd,    VarKind::kTriOr,
    VarKind::kTriReg,  VarKind::kTri0,     VarKind::kTri1,      VarKind::kWAnd,     VarKind::kWire,      VarKind::kWOr,
    VarKind::kPort,    VarKind::kOther,    VarKind::kRealTime,  VarKind::kString,   VarKind::kBit,       VarKind::kLogic,
    VarKind::kInt,     VarKind::kShortInt, VarKind::kLongInt,   VarKind::kByte,     VarKind::kEnum,      VarKind::kShortReal,
};
static_assert(std::size(kVarKinds) == FST_VT_MAX + 1);

// A value's character as VPI's (value, x/z) bits: 0 1 z x, and the other
// states of std_logic and FST's (h l as 1 0; u w - ? as x), with their
// codes in a lane's third plane (bits 2-3: timeline.hpp; ? as x, none).
struct Digits {
    u8 v[256] = {};
    constexpr Digits() {
        for (u8& d : v) d = 3;
        v['0'] = 0, v['l'] = v['L'] = 0 | 4;
        v['1'] = 1, v['h'] = v['H'] = 1 | 4;
        v['z'] = v['Z'] = 2;
        v['u'] = v['U'] = 3 | 4;
        v['w'] = v['W'] = 3 | 8;
        v['-'] = 3 | 12;
    }
};
constexpr Digits kDigit;

u64 be64(const u8* p) {
    u64 v = 0;
    for (int i = 0; i < 8; ++i) v = v << 8 | p[i];
    return v;
}

// Calls f, which calls into libfst, so that one of libfst's checks that
// would end the process, or what a damaged file does to it (config.h there
// says what), comes back here instead: false then. `most` is the most it
// may allocate at once. (f's own frame holds nothing that needs
// destroying, so that jumping out of it is sound.)
template <class F>
bool guarded(size_t most, blit_fst_own* own, F&& f) {
    std::jmp_buf jump;
    blit_fst_catch(&jump, most, own);
    if (setjmp(jump) != 0) {
        blit_fst_catch(nullptr, 0, nullptr);
        blit_fst_release(own);
        return false;
    }
    f();
    blit_fst_catch(nullptr, 0, nullptr);
    return true;
}

// What a walk over the file's blocks finds, before libfst reads it: where
// each section of value changes starts and the time it ends at (for
// progress), whether there is a hierarchy, and whether the file is whole.
struct Blocks {
    std::vector<std::pair<u64, u64>> sections;  // (end time, offset)
    bool hier = false;
    std::string wrong;  // why the file cannot be read, if it cannot
    bool writing = false;  // (and that is because its writer has not closed it)
};

// An FST its writer has not closed (or that stopped before it did): the
// writer fills the header in and adds the hierarchy at the end only then.
// Until then the file is empty, or its header is zeros (libfstwriter's,
// Verilator's since 5.050, Nov 2026: 330 of them, then the changes), or
// it has a block marked to be skipped (libfst's writer, while it writes
// one), or no hierarchy after its blocks (libfst's: the header alone, as
// Icarus 13.0 has it for a while).
constexpr const char* kStillWriting = "the FST file is still being written (or its writer stopped before closing it)";

Blocks walk(int fd, u64 size) {
    Blocks b;
    if (size < 9) {
        u8 h[9] = {};
        const bool zeros = ::pread(fd, h, sizeof h, 0) == static_cast<ssize_t>(size) && std::ranges::all_of(h, [](u8 c) { return c == 0; });
        b.writing = zeros;
        b.wrong = zeros ? kStillWriting : "not an FST file: it is too short";
        return b;
    }
    u8 h[25];
    for (u64 off = 0; off < size;) {
        const ssize_t n = ::pread(fd, h, sizeof h, static_cast<off_t>(off));
        if (n < 9) {
            b.wrong = off ? "the FST file is cut short: it ends inside a block's heading, at byte " + std::to_string(size)
                          : "not an FST file: it is too short";
            return b;
        }
        const u8 type = h[0];
        const u64 len = be64(h + 1);
        if (off == 0 && type == kZWrapper) {
            // (gzip around the whole file: libfst unwraps it; not walked.)
            b.hier = true;
            return b;
        }
        if (off == 0 && type == kHdr && len == 0 && std::all_of(h, h + 9, [](u8 c) { return c == 0; })) {
            b.writing = true;  // (libfstwriter's header, before it is filled in)
            b.wrong = kStillWriting;
            return b;
        }
        if (off == 0 && (type != kHdr || len != kHdrLength)) {
            b.wrong = "not an FST file: it does not start with an FST header";
            return b;
        }
        if (type == kSkip) {
            b.writing = true;
            b.wrong = kStillWriting;
            return b;
        }
        if (len < 8 || len > size - off - 1) {
            b.wrong = "the FST file is cut short: its block at byte " + std::to_string(off) + " goes past its end, at byte " + std::to_string(size);
            return b;
        }
        if ((type == kVcData || type == kVcDynAlias || type == kVcDynAlias2) && n >= 25) b.sections.push_back({be64(h + 17), off});
        if (type == kHier || type == kHierLz4 || type == kHierLz4Duo) b.hier = true;
        off += 1 + len;
    }
    return b;
}

// One change, kept until the piece it is in is added: the value of up to
// 64 bits (a, b: value and x/z planes), a real's bits (a), or where its
// bytes are in the piece's arena (a, n: a wider value or a string).
struct Change {
    u64 t;
    u32 lane;
    u32 n;     // (a value of 64 bits or fewer: 0, its planes in a and b; else its characters' count, at a in the arena)
    u64 a, b;
};
constexpr u32 kNineText = 1u << 31;  // (in n: a value of 64 bits or fewer with VHDL's U W - L H in it, as characters in the arena)

struct Fst {
    Wave* w = nullptr;
    u64 max = 0, mem = 0;
    std::stop_token stop;
    const std::function<void(u64)>* progress = nullptr;
    fstReaderContext* ctx = nullptr;
    std::unique_ptr<blit_fst_own, decltype([](blit_fst_own* o) { blit_fst_own_delete(o); })> own{blit_fst_own_new()};
    Blocks blocks;
    u64 size = 0;
    // A handle's (from 1) lane and the length of its values in bytes (its
    // bits, a real's 8, a string's 0: each says its own).
    std::vector<u32> lane_of;
    std::vector<u32> length_of;
    std::vector<fstHandle> handle_of;  // (and each lane's handle: its first variable's)
    // Lanes read as they are wanted (WaveLoad's, of a large file): the
    // changes of the lanes asked for added, the others left absent; how far
    // the Wave is read is the loader's to say, not each piece's.
    bool lazy = false;
    std::vector<Change> piece;
    std::string arena;
    bool halted = false;
    u64 last_t = 0;
    std::vector<u64> val, xz, ext;  // (ext: VHDL's other values, two bits a bit)

    // The most libfst may allocate at once: no part of a file uncompresses
    // to more than about a thousand times its size (zlib's most; LZ4's is
    // 255), and its time table is 8 bytes a time, each at least a byte.
    size_t most() const { return static_cast<size_t>(std::min<u64>(size, u64{1} << 40) * 16384 + (u64{64} << 20)); }

    void note(std::string s) {
        if (w->notes.size() < kMaxNotes) w->notes.push_back(std::move(s));
    }

    // Stops reading, keeping what was read: libfst goes on through the
    // file's remaining blocks, but with no variable asked for it only
    // reads their times (a millisecond or two a block).
    void halt(std::string why) {
        if (halted) return;
        halted = true;
        fstReaderClrFacProcessMaskAll(ctx);
        std::unique_lock lock(w->mu);
        if (w->error.empty()) w->error = std::move(why);
    }

    u64 bytes_at(u64 t) const {
        if (blocks.sections.empty()) {
            const u64 span = w->end > w->start ? w->end - w->start : 1;
            return static_cast<u64>(static_cast<u128>(size) * (std::min(t, w->end) - std::min(t, w->start)) / span);
        }
        const auto it = std::ranges::lower_bound(blocks.sections, t, {}, [](const auto& s) { return s.first; });
        return it == blocks.sections.end() ? size : it->second;
    }

    void add(const Change& c) {
        Lane& l = w->lanes[c.lane];
        switch (l.kind()) {
            case LaneKind::kBits:
                if (l.width() <= 64 && !(c.n & kNineText)) {
                    mem += l.add_bits(c.t, &c.a, c.b ? &c.b : nullptr);
                } else {
                    // ("1x0z", the first character the highest bit; a shorter
                    // one is widened with 0, a longer one keeps its lowest bits.)
                    const std::string_view s(arena.data() + c.a, c.n & ~kNineText);
                    const u32 width = l.width(), words = (width + 63) / 64;
                    if (val.size() < words) val.resize(words), xz.resize(words);
                    if (ext.size() < 2 * words) ext.resize(2 * words);
                    std::fill(val.begin(), val.begin() + words, 0);
                    std::fill(xz.begin(), xz.begin() + words, 0);
                    std::fill(ext.begin(), ext.begin() + 2 * words, 0);
                    bool any = false, nine = false;
                    for (u32 i = 0; i < std::min<size_t>(s.size(), width); ++i) {
                        const u8 d = kDigit.v[static_cast<u8>(s[s.size() - 1 - i])];
                        val[i / 64] |= static_cast<u64>(d & 1) << (i % 64);
                        xz[i / 64] |= static_cast<u64>(d >> 1 & 1) << (i % 64);
                        any |= (d & 3) > 1;
                        if (const u64 e = d >> 2) ext[i / 32] |= e << (2 * (i % 32)), nine = true;
                    }
                    mem += l.add_bits(c.t, val.data(), any ? xz.data() : nullptr, nine ? ext.data() : nullptr);
                }
                break;
            case LaneKind::kReal: mem += l.add_real(c.t, std::bit_cast<double>(c.a)); break;
            case LaneKind::kText: mem += l.add_text(c.t, std::string_view(arena.data() + c.a, c.n)); break;
            case LaneKind::kEvent: mem += l.add_event(c.t); break;
        }
    }

    // The piece's changes into the lanes, under the Wave's lock; then the
    // budget, a stop asked for, and progress.
    void flush() {
        if (piece.empty()) return;
        {
            std::unique_lock lock(w->mu);
            for (const Change& c : piece) add(c);
            last_t = piece.back().t;
            if (!lazy) {
                w->reached = last_t;
                w->end = std::max(w->end, last_t);
            }
        }
        piece.clear();
        arena.clear();
        if (max && mem > max && !lazy) halt("the dump needs more memory than timeline.max_mb allows: read up to " + w->time_text(last_t));
        if (stop.stop_requested()) halt("stopped");
        if (*progress && !lazy) (*progress)(bytes_at(last_t));
    }

    // len: the value's, where it says one (a string's, which may be empty); -1 where it is the variable's own.
    void change(u64 t, fstHandle h, const u8* v, i64 len) {
        if (halted) return;
        if (h == 0 || h > lane_of.size() || lane_of[h - 1] == ~0u) return;
        Change c{t, lane_of[h - 1], 0, 0, 0};
        const Lane& l = w->lanes[c.lane];
        switch (l.kind()) {
            case LaneKind::kBits:
                if (l.width() <= 64) {
                    // (The common case, read straight into the planes: a
                    // value's characters, as many as its declared bits, or
                    // fewer if a damaged file has them so.)
                    const u32 n = len >= 0 ? static_cast<u32>(len) : static_cast<u32>(::strnlen(reinterpret_cast<const char*>(v), length_of[h - 1]));
                    u32 i = n > l.width() ? n - l.width() : 0;
                    // (Eight characters at a time while they are all 0 and
                    // 1: their low bits gathered into a byte, the first the
                    // highest, by one multiply.)
                    if constexpr (std::endian::native == std::endian::little)
                        for (u64 eight; i + 8 <= n; i += 8) {
                            std::memcpy(&eight, v + i, 8);
                            if ((eight & 0xFEFEFEFEFEFEFEFEull) != 0x3030303030303030ull) break;
                            c.a = c.a << 8 | ((eight & 0x0101010101010101ull) * 0x8040201008040201ull) >> 56;
                            c.b <<= 8;
                        }
                    bool nine = false;
                    for (; i < n; ++i) {
                        const u8 d = kDigit.v[v[i]];
                        if (d >> 2) {  // (VHDL's U W - L H: the value as its characters, for its third plane)
                            nine = true;
                            break;
                        }
                        c.a = c.a << 1 | (d & 1);
                        c.b = c.b << 1 | (d >> 1 & 1);
                    }
                    if (!nine) break;
                    c.a = arena.size();
                    c.n = n | kNineText;
                    arena.append(reinterpret_cast<const char*>(v), n);
                    break;
                }
                [[fallthrough]];
            case LaneKind::kText: {
                const char* s = reinterpret_cast<const char*>(v);
                const u32 n = len >= 0 ? static_cast<u32>(len) : static_cast<u32>(l.kind() == LaneKind::kText ? std::strlen(s) : ::strnlen(s, length_of[h - 1]));
                c.a = arena.size();
                c.n = n;
                arena.append(s, n);
                break;
            }
            case LaneKind::kReal: std::memcpy(&c.a, v, 8); break;
            case LaneKind::kEvent: break;
        }
        piece.push_back(c);
        if (arena.size() + piece.size() * sizeof(Change) >= kPiece) flush();
    }

    static void on_change(void* self, uint64_t t, fstHandle h, const unsigned char* v) { static_cast<Fst*>(self)->change(t, h, v, -1); }
    static void on_change_len(void* self, uint64_t t, fstHandle h, const unsigned char* v, uint32_t len) {
        static_cast<Fst*>(self)->change(t, h, v, len);
    }

    // The scopes and variables, and a lane for each handle.
    void hierarchy() {
        Wave& wv = *w;
        u32 scope = 0;
        for (;;) {
            fstHier* h = nullptr;
            if (!guarded(most(), own.get(), [&] { h = fstReaderIterateHier(ctx); })) {
                // (Its state is not to be trusted, nor closed: its files
                // are, and its memory freed, by guarded.)
                ctx = nullptr;
                wv.error = "the FST file is damaged: libfst could not read its hierarchy";
                return;
            }
            if (!h) break;
            if (h->htyp == FST_HT_SCOPE) {
                WaveScope s;
                s.kind = h->u.scope.typ <= FST_ST_VCD_PROGRAM ? static_cast<ScopeKind>(h->u.scope.typ) : ScopeKind::kOther;
                s.name.assign(h->u.scope.name, h->u.scope.name_length);
                s.parent = scope;
                const u32 id = static_cast<u32>(wv.scopes.size());
                mem += sizeof s + s.name.size();
                wv.scopes.push_back(std::move(s));
                wv.scopes[scope].scopes.push_back(id);
                scope = id;
            } else if (h->htyp == FST_HT_UPSCOPE) {
                if (scope == 0) note("an upscope with no scope open");
                scope = wv.scopes[scope].parent;
            } else if (h->htyp == FST_HT_ATTRBEGIN && h->u.attr.typ == FST_AT_MISC) {
                attr(h->u.attr);
            } else if (h->htyp == FST_HT_VAR) {
                var(h->u.var, scope);
                if (max && mem > max) {
                    wv.error = "the dump's definitions take more memory than timeline.max_mb allows";
                    return;
                }
            }
            // (Other attributes, arrays' and packed structs': not kept.)
        }
    }

    // An attribute of the hierarchy's: an enum's table (its names and
    // values), or a reference to one for the variable that comes next; a
    // source file's path, by its number, or a source stem (a file and a
    // line) for the next variable.
    std::map<u64, u32> tables, paths;  // (by the file's numbers: Wave::names', Wave::sources' from 1)
    u32 next_names = 0, next_src = 0, next_line = 0;
    void attr(const decltype(fstHier::u.attr)& a) {
        Wave& wv = *w;
        const std::string name = a.name ? std::string(a.name, a.name_length) : std::string();
        if (a.subtype == FST_MT_ENUMTABLE) {
            if (name.empty()) {  // (a reference: the next variable's names)
                const auto it = tables.find(a.arg);
                next_names = it == tables.end() ? 0 : it->second;
                return;
            }
            if (name.find(' ') == std::string::npos) return;  // (damaged: "NAME COUNT ..." is what libfst takes it to be, without looking)
            fstETab* et = fstUtilityExtractEnumTableFromString(name.c_str());
            if (!et) return;
            std::vector<std::pair<u64, std::string>> values;
            for (u32 i = 0; i < et->elem_count; ++i) {
                const std::string_view lit = et->literal_arr[i] ? et->literal_arr[i] : "", bits = et->val_arr[i] ? et->val_arr[i] : "";
                // (its value as bits, "0101", as Verilator writes them; else a number)
                u64 v = 0;
                bool ok = !bits.empty() && bits.size() <= 64;
                if (ok && bits.find_first_not_of("01") == std::string_view::npos) {
                    for (const char c : bits) v = v << 1 | static_cast<u64>(c == '1');
                } else if (ok) {
                    ok = dump_number(bits, &v);
                }
                if (ok && !lit.empty()) values.emplace_back(v, std::string(lit));
            }
            fstUtilityFreeEnumTable(et);
            if (values.empty()) return;
            std::ranges::sort(values, {}, &std::pair<u64, std::string>::first);
            mem += values.size() * 48;
            wv.names.push_back(std::move(values));
            tables[a.arg] = static_cast<u32>(wv.names.size());
        } else if (a.subtype == FST_MT_PATHNAME && !name.empty()) {
            wv.sources.push_back(name);
            paths[a.arg] = static_cast<u32>(wv.sources.size());
        } else if (a.subtype == FST_MT_SOURCESTEM) {
            const auto it = paths.find(a.arg_from_name);
            next_src = it == paths.end() ? 0 : it->second;
            next_line = static_cast<u32>(std::min<u64>(a.arg, ~0u));
        }
    }

    void var(const decltype(fstHier::u.var)& f, u32 scope) {
        Wave& wv = *w;
        WaveVar v;
        v.kind = f.typ <= FST_VT_MAX ? kVarKinds[f.typ] : VarKind::kOther;
        v.names = std::exchange(next_names, 0);
        v.src = std::exchange(next_src, 0), v.line = std::exchange(next_line, 0);
        v.name.assign(f.name, f.name_length);
        v.code = std::to_string(f.handle);
        v.scope = scope;
        // "count [7:0]", "data [3]": the declared range, after a space (as
        // Verilator and Icarus write it); "count[7:0]" with no space too, but
        // not "mem[3]", an element of an array.
        if (v.name.ends_with(']')) {
            const size_t open = v.name.rfind('[');
            if (open != std::string::npos && open > 0 && (v.name[open - 1] == ' ' || v.name.find(':', open) != std::string::npos) &&
                dump_range(std::string_view(v.name).substr(open), &v.msb, &v.lsb)) {
                v.ranged = true;
                v.name.resize(open);
                while (v.name.ends_with(' ')) v.name.pop_back();
            }
        }
        const bool real = f.typ == FST_VT_VCD_REAL || f.typ == FST_VT_VCD_REAL_PARAMETER || f.typ == FST_VT_VCD_REALTIME || f.typ == FST_VT_SV_SHORTREAL;
        const LaneKind lk = real ? LaneKind::kReal : f.typ == FST_VT_GEN_STRING ? LaneKind::kText : f.typ == FST_VT_VCD_EVENT ? LaneKind::kEvent : LaneKind::kBits;
        // (A real is declared 8 bytes long, or 4: as VCD has it, 64 bits.)
        v.width = real ? 64 : f.length;
        if (lk == LaneKind::kBits && v.width == 0) {
            note("a variable of no bits, taken as one: " + v.name);
            v.width = 1;
        }
        if (v.width > kMaxWidth) {
            note("a variable wider than " + std::to_string(kMaxWidth) + " bits, taken as that wide: " + v.name);
            v.width = kMaxWidth;
        }
        if (f.handle == 0) {
            note("a variable with no handle: " + v.name);
            return;
        }
        // (A handle past the file's last, or one whose tables would take
        // more than reading the file may: a damaged file's, which would
        // have made room for 4 billion of them.)
        if (f.handle > fstReaderGetMaxHandle(ctx) || u64{f.handle} * 8 > most()) {
            note("a variable whose handle is past the file's last, left out: " + v.name);
            return;
        }
        // (Said to be wider than the values the file has for it: a damaged
        // file's, where a million short values would each cost all the bits
        // said. What is read then costs what the file holds.)
        if (const u32 has = std::max(1u, fstReaderGetValueLen(ctx, f.handle)); lk == LaneKind::kBits && v.width > has) {
            note("a variable wider than its values, taken as " + std::to_string(has) + (has == 1 ? " bit: " : " bits: ") + v.name);
            v.width = has;
        }
        if (f.handle > lane_of.size()) {
            lane_of.resize(f.handle, ~0u);
            length_of.resize(f.handle, 0);
        }
        u32& lane = lane_of[f.handle - 1];
        if (lane != ~0u) {
            const Lane& l = wv.lanes[lane];
            if (l.kind() != lk || (lk == LaneKind::kBits && l.width() != v.width))
                note("an alias of another kind or width than the first with its handle: " + v.name);
        } else {
            lane = static_cast<u32>(wv.lanes.size());
            length_of[f.handle - 1] = f.length;
            handle_of.push_back(f.handle);
            wv.lanes.emplace_back(lk, v.width);
            mem += sizeof(Lane);
            if (lk == LaneKind::kBits && val.size() < (v.width + 63) / 64) {
                val.resize((v.width + 63) / 64);
                xz.resize(val.size());
            }
        }
        v.lane = lane;
        mem += sizeof v + v.name.size() + v.code.size() + 8;
        wv.scopes[scope].vars.push_back(static_cast<u32>(wv.vars.size()));
        wv.vars.push_back(std::move(v));
    }

    // The header: the timescale (a power of ten, as 1, 10 or 100 of s, ms,
    // us, ns, ps or fs), the span, $dumpoff stretches, date and version.
    void header() {
        Wave& wv = *w;
        i32 e = fstReaderGetTimescale(ctx);
        u32 mult = 1;
        while (e % 3 != 0) mult *= 10, --e;
        wv.unit_mult = mult;
        wv.unit_exp = e;
        wv.unit_given = true;
        wv.start = fstReaderGetStartTime(ctx);
        wv.end = fstReaderGetEndTime(ctx);
        if (const i64 zero = fstReaderGetTimezero(ctx)) note("a time zero of " + std::to_string(zero) + ", not added to the times");
        auto text = [](const char* s) {
            std::string t = s ? s : "";
            while (!t.empty() && (t.back() == '\n' || t.back() == ' ' || t.back() == '\t')) t.pop_back();
            while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(0, 1);
            return t;
        };
        wv.date = text(fstReaderGetDateString(ctx));
        wv.version = text(fstReaderGetVersionString(ctx));
        const u32 n = fstReaderGetNumberDumpActivityChanges(ctx);
        for (u32 i = 0; i < n; ++i) {
            const u64 t = fstReaderGetDumpActivityChangeTime(ctx, i);
            const bool on = fstReaderGetDumpActivityChangeValue(ctx, i) != 0;
            if (!on && (wv.off.empty() || wv.off.back().second != ~0ull)) wv.off.push_back({t, ~0ull});
            else if (on && !wv.off.empty() && wv.off.back().second == ~0ull) wv.off.back().second = t;
        }
    }

    // The file opened, its header and hierarchy read (the Wave's header
    // set); false if it could not be (`error` says why).
    bool open(const std::string& path) {
        Wave& wv = *w;
        const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        struct stat st{};
        if (fd < 0 || ::fstat(fd, &st) != 0) {
            const int e = errno;
            if (fd >= 0) ::close(fd);
            std::unique_lock lock(wv.mu);
            wv.error = std::strerror(e);
            return false;
        }
        size = static_cast<u64>(st.st_size);
        blocks = walk(fd, size);
        ::close(fd);
        if (blocks.wrong.empty() && !blocks.hier) blocks.writing = true, blocks.wrong = kStillWriting;
        if (!blocks.wrong.empty()) {
            std::unique_lock lock(wv.mu);
            wv.error = blocks.wrong;
            wv.writing = blocks.writing;
            return false;
        }
        if (!guarded(most(), own.get(), [&] { ctx = fstReaderOpen(path.c_str()); }) || !ctx) {
            ctx = nullptr;
            std::unique_lock lock(wv.mu);
            wv.error = "the FST file is damaged: libfst could not read its header";
            return false;
        }
        {
            std::unique_lock lock(wv.mu);
            header();
            hierarchy();
            wv.header = true;
        }
        fstReaderIterBlocksSetNativeDoublesOnCallback(ctx, 1);
        piece.reserve(kPiece / sizeof(Change));
        return wv.error.empty() && !stop.stop_requested();
    }

    // These lanes' changes, every one, read from the file (libfst reading
    // only theirs of each block); false if it stopped (damaged, or asked to).
    bool read_lanes(const std::vector<u32>& lanes) {
        Wave& wv = *w;
        fstReaderClrFacProcessMaskAll(ctx);
        for (const u32 l : lanes)
            if (l < handle_of.size()) fstReaderSetFacProcessMask(ctx, handle_of[l]);
        // (Every handle of those lanes: aliases share one, and the first is the one with changes.)
        if (!guarded(most(), own.get(), [&] { fstReaderIterBlocks2(ctx, on_change, on_change_len, this, nullptr); })) {
            ctx = nullptr;
            piece.clear();
            std::unique_lock lock(wv.mu);
            if (wv.error.empty()) wv.error = "the FST file is damaged: libfst stopped reading it";
            return false;
        }
        flush();
        return !halted && !stop.stop_requested();
    }

    void read(const std::string& path) {
        Wave& wv = *w;
        if (!open(path)) return;
        if (*progress) (*progress)(0);
        fstReaderSetFacProcessMaskAll(ctx);
        if (!guarded(most(), own.get(), [&] { fstReaderIterBlocks2(ctx, on_change, on_change_len, this, nullptr); })) {
            // (As for the hierarchy.)
            ctx = nullptr;
            piece.clear();
            std::unique_lock lock(wv.mu);
            if (wv.error.empty()) wv.error = "the FST file is damaged: libfst stopped reading it after " + wv.time_text(last_t);
            return;
        }
        flush();
    }
};

}  // namespace

DumpKind dump_kind(std::string_view head) {
    if (head.starts_with("Sample in Buffer")) return DumpKind::kIlaCsv;
    if (head.size() < 9) return DumpKind::kVcd;
    const u8 type = static_cast<u8>(head[0]);
    const u64 len = be64(reinterpret_cast<const u8*>(head.data()) + 1);
    return (type == kHdr && len == kHdrLength) || (type == kZWrapper && len > 0) ? DumpKind::kFst : DumpKind::kVcd;
}

u64 read_fst(Wave* into, const std::string& path, u64 max_bytes, std::stop_token stop, const std::function<void(u64)>& progress) {
    Fst f;
    f.w = into, f.max = max_bytes, f.stop = stop, f.progress = &progress;
    f.read(path);
    if (f.ctx) fstReaderClose(f.ctx);
    std::unique_lock lock(into->mu);
    if (stop.stop_requested() && into->error.empty()) into->error = "stopped";
    // (Stopped, or damaged: the span ends where the changes read do, as a
    // VCD dump's ends at the last time read, not where the header says.)
    if (!into->error.empty() && into->header) into->end = std::max(into->start, f.last_t);
    u64 changes = 0;
    for (Lane& l : into->lanes) {
        l.shrink();
        changes += l.size();
    }
    into->changes = changes;
    into->reached = into->end;
    into->header = into->done = true;
    return f.mem;
}

WaveLoad::WaveLoad(std::shared_ptr<Wave> into, std::string fst_path, u64 max_bytes, std::function<void()> notify)
    : wave_(std::move(into)), notify_(std::move(notify)) {
    struct stat st{};
    if (::stat(fst_path.c_str(), &st) == 0) size_ = static_cast<u64>(st.st_size);
    begin([this, path = std::move(fst_path), max_bytes](std::stop_token stop) { run_fst(stop, path, max_bytes); });
}

WaveLoad::WaveLoad(std::shared_ptr<Wave> into, Fetch fetch, std::string scratch, u64 max_bytes, std::function<void()> notify)
    : wave_(std::move(into)), notify_(std::move(notify)) {
    begin([this, fetch = std::move(fetch), scratch = std::move(scratch), max_bytes](std::stop_token stop) {
        std::string bytes, why;
        if (!fetch(stop, &bytes, &why)) {
            {
                std::unique_lock lock(wave_->mu);
                if (wave_->error.empty()) wave_->error = why;
                wave_->header = wave_->done = true;
            }
            finished_.store(true, std::memory_order_release);
            if (notify_) notify_();
            return;
        }
        run_fetched(stop, std::move(bytes), scratch, max_bytes);
    });
}

// A dump had whole (Fetch's), read as its first bytes say.
void WaveLoad::run_fetched(std::stop_token stop, std::string bytes, const std::string& scratch, u64 max_bytes) {
        std::string why;
        auto failed = [&] {
            {
                std::unique_lock lock(wave_->mu);
                if (wave_->error.empty()) wave_->error = why;
                wave_->header = wave_->done = true;
            }
            finished_.store(true, std::memory_order_release);
            if (notify_) notify_();
        };
        size_ = bytes.size();
        if (is_wave_wire(bytes)) {  // (read there: its lanes, as they are)
            {
                std::unique_lock lock(wave_->mu);
                if (!wave_decode(bytes, wave_.get(), &why)) {
                    lock.unlock();
                    return failed();
                }
            }
            read_.store(size_.load(), std::memory_order_relaxed);
            finished_.store(true, std::memory_order_release);
            if (notify_) notify_();
            return;
        }
        if (dump_kind(bytes) == DumpKind::kFst) {  // (libfst reads only a file)
            static std::atomic<u32> seq{0};
            const std::string path = scratch + "/" + std::to_string(::getpid()) + "-" + std::to_string(seq++) + ".fst";
            FILE* f = std::fopen(path.c_str(), "wb");
            const bool wrote = f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
            if (f) std::fclose(f);
            if (!wrote) {
                std::remove(path.c_str());
                why = "cannot write " + path;
                return failed();
            }
            std::string().swap(bytes);
            run_fst(stop, path, max_bytes);
            ::unlink(path.c_str());  // (a copy, read: the lanes are what is kept)
            return;
        }
        auto all = std::make_shared<std::string>(std::move(bytes));
        const ReadAt read_at = [all](u64 offset, char* buf, size_t len) -> i64 {
            if (offset >= all->size()) return 0;
            const size_t n = std::min<size_t>(len, all->size() - offset);
            std::memcpy(buf, all->data() + offset, n);
            return static_cast<i64>(n);
        };
        run(stop, read_at, max_bytes, Follow::kNo);
}

WaveLoad::WaveLoad(std::shared_ptr<Wave> into, WaveSource source, std::string scratch, u64 max_bytes, u64 eager_bytes, std::function<void()> notify)
    : wave_(std::move(into)), notify_(std::move(notify)) {
    const std::function<void()> close = source.close;
    const bool begun = begin([this, source = std::move(source), scratch = std::move(scratch), max_bytes, eager_bytes](std::stop_token stop) mutable {
        run_source(stop, source, scratch, max_bytes, eager_bytes);
        if (source.close) source.close();
    });
    if (!begun && close) close();
}

void WaveLoad::want(std::vector<u32> lanes) {
    {
        std::lock_guard l(more_mu_);
        if (lanes == wanted_) return;
        wanted_ = std::move(lanes);
        wanted_new_ = true;
    }
    more_cv_.notify_all();
}

void WaveLoad::run_source(std::stop_token stop, WaveSource& source, const std::string& scratch, u64 max_bytes, u64 eager_bytes) {
    std::string bytes, why;
    auto failed = [&] {
        {
            std::unique_lock lock(wave_->mu);
            if (wave_->error.empty()) wave_->error = why;
            wave_->header = wave_->done = true;
        }
        finished_.store(true, std::memory_order_release);
        if (notify_) notify_();
    };
    bool whole = false;
    if (!source.open(stop, &bytes, &whole, &why)) return failed();
    if (whole) return run_fetched(stop, std::move(bytes), scratch, max_bytes);
    Wave there;  // (how far it is read there, as last said)
    {
        std::unique_lock lock(wave_->mu);
        if (!wave_decode_header(bytes, wave_.get(), &why)) {
            lock.unlock();
            return failed();
        }
        there.start = wave_->start, there.end = wave_->end, there.reached = wave_->reached, there.changes = wave_->changes;
        there.done = wave_->done, there.settled = wave_->settled, there.writing = wave_->writing;
        there.error = wave_->error, there.notes = wave_->notes;
        there.triggers = wave_->triggers, there.windows = wave_->windows, there.off = wave_->off;
    }
    const u32 lanes = static_cast<u32>(wave_->lanes.size());  // (fixed now)
    // Each lane here: how far it is read (the time it was as far as when it
    // came: ~0 once it came from a dump read there to its end).
    std::vector<u64> as_far(lanes, 0);
    // How far it is read there, taken as the lanes here allow (the lock held).
    auto take = [&] {
        u64 reached = there.done ? there.end : there.reached;
        bool done = there.done;
        for (u32 l = 0; l < lanes; ++l)
            if (!wave_->absent[l] && as_far[l] != ~0ull) reached = std::min(reached, as_far[l]), done = false;
        Wave& w = *wave_;
        w.start = there.start, w.end = there.end, w.changes = there.changes;
        w.reached = std::max(w.reached, reached), w.done = done;
        w.settled = there.settled && !done && reached == there.reached, w.writing = there.writing;
        w.error = there.error, w.notes = there.notes;
        w.triggers = there.triggers, w.windows = there.windows, w.off = there.off;
    };
    {
        std::unique_lock lock(wave_->mu);
        wave_->reached = 0;
        take();
    }
    read_.fetch_add(bytes.size(), std::memory_order_relaxed);
    if (notify_) notify_();
    std::vector<u32> wanted;
    u64 eager = 0;
    u32 next = 0;  // (the lanes in order, had eagerly)
    using Clock = std::chrono::steady_clock;
    auto poll = std::chrono::milliseconds(200);
    Clock::time_point look = Clock::now();  // (when it is asked how far it is read there, while it is read or followed there)
    const u32 kAskMost = 4096;  // (lanes in one asking)
    // A lane here behind how far it is read there: asked for what more there is.
    auto stale = [&](u32 l) { return !wave_->absent[l] && as_far[l] != ~0ull && (there.done || as_far[l] < there.reached); };
    while (!stop.stop_requested()) {
        {
            std::lock_guard l(more_mu_);
            if (wanted_new_) wanted = wanted_, wanted_new_ = false;
        }
        std::vector<std::pair<u32, u64>> ask;
        // The lanes on show and not here, first; then those here that are
        // behind; then (once it is read there, as far as it is written) the
        // rest in order, while what has come is under eager_bytes.
        for (const u32 l : wanted)
            if (l < lanes && wave_->absent[l] && ask.size() < kAskMost) ask.emplace_back(l, 0);
        if (ask.empty()) {
            std::vector<u32> behind;
            for (u32 l = 0; l < lanes; ++l)
                if (stale(l)) behind.push_back(l);
            std::ranges::stable_sort(behind, [&](u32 a, u32 b) { return as_far[a] < as_far[b]; });  // (furthest behind first: an answer may hold only some)
            if (behind.size() > kAskMost) behind.resize(kAskMost);
            for (const u32 l : behind) ask.emplace_back(l, wave_->lanes[l].size());
        }
        if (ask.empty() && eager < eager_bytes && (there.done || there.settled)) {
            while (next < lanes && !wave_->absent[next]) ++next;
            for (u32 l = next; l < lanes && ask.size() < kAskMost; ++l)
                if (wave_->absent[l]) ask.emplace_back(l, 0);
        }
        // Nothing to ask for: while it is read (or followed) there, how far
        // it is, now and then (an empty asking: its answer says).
        const bool asking = !ask.empty() || (!there.done && Clock::now() >= look);
        if (!asking) {
            if (there.done) finished_.store(true, std::memory_order_release);
            std::unique_lock l(more_mu_);
            waiting_.store(true, std::memory_order_release);
            if (there.done) more_cv_.wait(l, stop, [&] { return wanted_new_; });
            else more_cv_.wait_until(l, stop, look, [&] { return wanted_new_; });
            waiting_.store(false, std::memory_order_release);
            continue;
        }
        const bool polling = ask.empty();
        finished_.store(false, std::memory_order_release);
        if (const int got = source.lanes(stop, ask, &bytes, &why); got != 0) {
            if (stop.stop_requested()) return;
            if (got == 2) return failed();
            // (Written again from its start there: what is here stays, read again whole.)
            rewritten_.store(true, std::memory_order_release);
            finished_.store(true, std::memory_order_release);
            if (notify_) notify_();
            return;
        }
        read_.fetch_add(bytes.size(), std::memory_order_relaxed);
        eager += bytes.size();
        std::vector<u32> got;
        const u64 was_reached = there.reached, was_end = there.end;
        const bool was_done = there.done;
        {
            std::unique_lock lock(wave_->mu);
            if (!wave_decode_lanes(bytes, wave_.get(), &got, &there, &why)) {
                lock.unlock();
                return failed();
            }
            for (const u32 l : got) as_far[l] = there.done ? ~0ull : there.reached;
            take();  // (how far every lane here is: as far as the one furthest behind)
        }
        if (polling) {
            // (Read further there since last time: soon again; not: later, up to two seconds.)
            const bool moved = there.reached != was_reached || there.end != was_end || there.done != was_done;
            poll = moved ? std::chrono::milliseconds(200) : std::min<std::chrono::milliseconds>(poll * 2, std::chrono::seconds(2));
            look = Clock::now() + poll;
        }
        if (notify_) notify_();
    }
}

// An FST of kLazyFst bytes or more (BLIT_FST_LAZY_MB="MB", for the tests)
// is read a lane at a time as they are wanted: its hierarchy first, then
// the lanes on show (want), then the rest in order, kLazyBatch lanes a
// pass of libfst's through the file (it reads only theirs of each block),
// while the lanes take less than max_bytes. Those not read are absent, as
// another machine's are, and are read once they are wanted, whatever the
// budget. A smaller one is read whole, at once, as read_fst reads it.
constexpr u64 kLazyFst = u64{64} << 20;
constexpr size_t kLazyBatch = 1024;

void WaveLoad::run_fst(std::stop_token stop, const std::string& path, u64 max_bytes) {
    thread_soon(Soon::kWaitedFor);
    u64 told = 0;
    bool header_told = false;
    u64 lazy_from = kLazyFst;
    if (const char* e = std::getenv("BLIT_FST_LAZY_MB")) lazy_from = std::strtoull(e, nullptr, 10) << 20;
    if (size_.load(std::memory_order_relaxed) < lazy_from) {
        read_fst(wave_.get(), path, max_bytes, stop, [&](u64 at) {
            read_.store(at, std::memory_order_relaxed);
            if (!notify_) return;
            const u64 now = now_ns();
            if (!header_told || now - told >= 100'000'000) {
                header_told = true;
                told = now;
                notify_();
            }
        });
        read_.store(size_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        finished_.store(true, std::memory_order_release);
        if (notify_) notify_();
        return;
    }
    const std::function<void(u64)> no_progress;
    Fst f;
    f.w = wave_.get(), f.max = max_bytes, f.stop = stop, f.progress = &no_progress, f.lazy = true;
    Wave& w = *wave_;
    auto end = [&] {
        if (f.ctx) fstReaderClose(f.ctx), f.ctx = nullptr;
        {
            std::unique_lock lock(w.mu);
            if (stop.stop_requested() && w.error.empty()) w.error = "stopped";
            if (!w.error.empty()) w.absent.clear();  // (what was read is shown; the rest is not coming)
            w.header = w.done = true;
            w.reached = w.end;
        }
        read_.store(size_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        finished_.store(true, std::memory_order_release);
        if (notify_) notify_();
    };
    if (!f.open(path)) return end();
    const u32 lanes = static_cast<u32>(f.handle_of.size());
    {
        std::unique_lock lock(w.mu);
        w.absent.assign(w.lanes.size(), 1);
        w.reached = w.start;
    }
    if (notify_) notify_();
    u32 next = 0, have = 0;  // (the lanes in order, read eagerly; and how many are here)
    std::vector<u32> wanted;
    while (!stop.stop_requested()) {
        {
            std::lock_guard l(more_mu_);
            if (wanted_new_) wanted = wanted_, wanted_new_ = false;
        }
        // The lanes on show and not here, first; then the rest in order, under the budget.
        std::vector<u32> batch;
        for (const u32 l : wanted)
            if (l < lanes && w.absent[l] && std::ranges::find(batch, l) == batch.end()) batch.push_back(l);
        if (batch.empty() && (!max_bytes || f.mem < max_bytes))
            for (; next < lanes && batch.size() < kLazyBatch; ++next)
                if (w.absent[next]) batch.push_back(next);
        if (batch.empty()) {
            // (All here, or the budget reached: done; those not here come as they are wanted.)
            {
                std::unique_lock lock(w.mu);
                u64 changes = 0;
                for (const Lane& l : w.lanes) changes += l.size();
                w.changes = changes;
                w.done = true;
                w.reached = w.end;
                if (have == lanes) w.absent.clear();
            }
            read_.store(size_.load(std::memory_order_relaxed), std::memory_order_relaxed);
            finished_.store(true, std::memory_order_release);
            if (notify_) notify_();
            if (have == lanes) break;
            std::unique_lock l(more_mu_);
            waiting_.store(true, std::memory_order_release);
            more_cv_.wait(l, stop, [&] { return wanted_new_; });
            waiting_.store(false, std::memory_order_release);
            continue;
        }
        finished_.store(false, std::memory_order_release);
        if (!f.read_lanes(batch)) return end();
        {
            std::unique_lock lock(w.mu);
            for (const u32 l : batch) {
                w.lanes[l].shrink();
                if (w.absent[l]) w.absent[l] = 0, ++have;
            }
            w.reached = w.end;  // (every lane here is read to the end)
        }
        read_.store(static_cast<u64>(static_cast<u128>(size_.load(std::memory_order_relaxed)) * have / std::max<u32>(lanes, 1)), std::memory_order_relaxed);
        if (notify_) notify_();
    }
    if (f.ctx) fstReaderClose(f.ctx), f.ctx = nullptr;
}

}  // namespace blit
