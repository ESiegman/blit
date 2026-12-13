// A Cortex-M's SWO trace: see itm.hpp.
#include "itm.hpp"

#include <algorithm>
#include <cstdio>

namespace blit {

void ItmDecoder::feed(const u8* p, size_t n, std::vector<ItmEvent>* out) {
    for (size_t i = 0; i < n; ++i) {
        const u8 b = p[i];
        // (Synchronization, wherever it comes: five 0x00 or more, then 0x80.)
        if (b == 0) {
            ++zeros_;
            if (zeros_ >= 5) state_ = kHeader;
            if (state_ == kHeader) continue;
        } else if (b == 0x80 && zeros_ >= 5) {
            zeros_ = 0;
            ++syncs_;
            state_ = kHeader;
            continue;
        } else {
            zeros_ = 0;
        }
        switch (state_) {
            case kHeader: {
                if (b == 0x70) {
                    ItmEvent e;
                    e.kind = ItmEvent::kOverflow;
                    e.time = time_;
                    out->push_back(e);
                    continue;
                }
                if ((b & 0x03) != 0) {  // a source packet
                    header_ = b;
                    need_ = static_cast<u8>((b & 3) == 3 ? 4 : (b & 3));
                    got_ = 0, value_ = 0;
                    state_ = kSource;
                    continue;
                }
                if ((b & 0x0F) == 0) {  // a local timestamp (0x00 is sync's, above)
                    if (b & 0x80) {
                        delta_ = 0, got_ = 0;
                        state_ = kTime;
                    } else {
                        time_ += (b >> 4) & 7;  // (format 2: the delta in the header)
                        timed_ = true;
                    }
                    continue;
                }
                // Global timestamps, extensions, what is reserved: their bytes, while bit 7 says more follow.
                if (b & 0x80) state_ = kSkip;
                continue;
            }
            case kTime:
                delta_ |= static_cast<u64>(b & 0x7F) << (7 * got_);
                ++got_;
                if (!(b & 0x80) || got_ >= 4) {
                    time_ += delta_;
                    timed_ = true;
                    state_ = kHeader;
                }
                continue;
            case kSkip:
                if (!(b & 0x80)) state_ = kHeader;
                continue;
            case kSource: {
                value_ |= static_cast<u32>(b) << (8 * got_);
                if (++got_ < need_) continue;
                state_ = kHeader;
                ItmEvent e;
                e.time = time_;
                e.size = need_;
                e.value = value_;
                const u8 addr = header_ >> 3;
                if (!(header_ & 4)) {
                    e.kind = ItmEvent::kStim;
                    e.port = addr;
                } else if (addr == 0) {
                    e.kind = ItmEvent::kCounter;
                } else if (addr == 1) {
                    e.kind = ItmEvent::kException;
                    e.port = static_cast<u8>((value_ >> 12) & 3);
                    e.value = value_ & 0x1FF;
                } else if (addr == 2) {
                    e.kind = need_ == 1 ? ItmEvent::kSleep : ItmEvent::kPc;
                } else if (addr >= 8 && addr <= 23) {
                    e.kind = ItmEvent::kData;
                    e.port = static_cast<u8>((addr >> 1) & 3);
                } else {
                    continue;
                }
                out->push_back(e);
                continue;
            }
        }
    }
}

std::string swo_exception_name(u32 number) {
    static constexpr const char* kNames[16] = {"Thread", "Reset", "NMI", "HardFault", "MemManage", "BusFault", "UsageFault", "SecureFault", "exception 8",
                                               "exception 9", "exception 10", "SVCall", "DebugMonitor", "exception 13", "PendSV", "SysTick"};
    if (number < 16) return kNames[number];
    return "IRQ " + std::to_string(number - 16);
}

void SwoStats::take(const ItmEvent& e) {
    ++events;
    if (e.time) timed = true;
    switch (e.kind) {
        case ItmEvent::kPc: ++samples, ++pcs[e.value]; break;
        case ItmEvent::kSleep: ++samples, ++asleep; break;
        case ItmEvent::kOverflow: ++overflows; break;
        case ItmEvent::kException: {
            Exc& x = exceptions[e.value];
            if (e.port == 1) {
                ++x.entries;
                x.inside = true;
                x.entered_at = e.time;
            } else if (e.port == 2 && x.inside) {
                x.inside = false;
                if (e.time >= x.entered_at) x.cycles += e.time - x.entered_at;
            }
            break;
        }
        default: break;
    }
}

std::string swo_report(const SwoStats& s, const std::function<std::string(u32)>& function_of, size_t most) {
    std::string out;
    char line[256];
    std::snprintf(line, sizeof line, "SWO trace: %llu PC samples (%llu asleep), %zu exceptions seen, %llu overflows\n", static_cast<unsigned long long>(s.samples),
                  static_cast<unsigned long long>(s.asleep), s.exceptions.size(), static_cast<unsigned long long>(s.overflows));
    out += line;
    if (!s.exceptions.empty()) {
        out += "\nExceptions\n";
        std::vector<std::pair<u32, const SwoStats::Exc*>> xs;
        for (const auto& [n, x] : s.exceptions)
            if (x.entries) xs.emplace_back(n, &x);
        std::ranges::stable_sort(xs, [](const auto& a, const auto& b) { return a.second->entries > b.second->entries; });
        for (const auto& [n, x] : xs) {
            std::snprintf(line, sizeof line, "  %-14s %10llu entries", swo_exception_name(n).c_str(), static_cast<unsigned long long>(x->entries));
            out += line;
            if (s.timed && x->entries) {
                std::snprintf(line, sizeof line, ", %llu ticks inside (%llu each)", static_cast<unsigned long long>(x->cycles), static_cast<unsigned long long>(x->cycles / x->entries));
                out += line;
            }
            out += "\n";
        }
    }
    if (s.samples) {
        out += "\nWhere the time goes (PC samples)\n";
        std::map<std::string, u64> by;
        for (const auto& [pc, n] : s.pcs) {
            std::string f = function_of ? function_of(pc) : std::string();
            if (f.empty()) {
                char a[16];
                std::snprintf(a, sizeof a, "0x%08x", pc);
                f = a;
            }
            by[f] += n;
        }
        if (s.asleep) by["(asleep)"] += s.asleep;
        std::vector<std::pair<std::string, u64>> v(by.begin(), by.end());
        std::ranges::stable_sort(v, [](const auto& a, const auto& b) { return a.second > b.second; });
        for (size_t i = 0; i < v.size() && i < most; ++i) {
            std::snprintf(line, sizeof line, "  %5.1f%%  %8llu  %s\n", 100.0 * static_cast<double>(v[i].second) / static_cast<double>(s.samples),
                          static_cast<unsigned long long>(v[i].second), v[i].first.c_str());
            out += line;
        }
        if (v.size() > most) out += "  (" + std::to_string(v.size() - most) + " more)\n";
    }
    return out;
}

void swo_text(const ItmEvent& e, std::map<u8, std::string>* pending, std::string* out) {
    if (e.kind != ItmEvent::kStim) return;
    std::string bytes;
    for (u8 k = 0; k < e.size; ++k) bytes.push_back(static_cast<char>((e.value >> (8 * k)) & 0xFF));
    if (e.port == 0) {
        *out += bytes;
        return;
    }
    std::string& p = (*pending)[e.port];
    for (const char c : bytes) {
        if (c == '\r') continue;
        if (c != '\n') {
            p.push_back(c);
            if (p.size() < 4096) continue;
        }
        *out += "[" + std::to_string(e.port) + "] " + p + "\r\n";
        p.clear();
    }
}

}  // namespace blit
