#include "ncureport.hpp"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <unordered_map>

#include "chunkcodec.hpp"
#include "commonregex.hpp"
#include "ncusource.hpp"
#include "protowire.hpp"
#include "strutil.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr std::string_view kMagic{"NVR\0", 4};
constexpr u64 kUnpackedMost = 2ull << 30;  // (a .ncu-repz's report)
constexpr size_t kInstancesMost = 64;      // (a metric's instances shown, the largest)
constexpr std::string_view kPercentOfPeak = "Percent of Peak";  // (the column compute.cpp draws with a bar)

// ------------------------------------------------------------------ read

struct Value {
    double number = NAN;
    std::string words;  // (a value that is text)
    std::vector<std::pair<std::string, double>> instances;  // each what it is of (an opcode, an address), and its value
};
using Values = std::unordered_map<std::string, Value>;

// Which chips a metric or a part of a section is for, as major * 10 + minor
// of their compute capability; several ranges: any of them.
struct Filter {
    std::vector<std::pair<u32, u32>> arch;
    bool takes(u32 chip) const {
        return arch.empty() || !chip || std::ranges::any_of(arch, [&](const auto& r) { return chip >= r.first && chip <= r.second; });
    }
};

struct Metric {
    std::string name, label, unit, about;
    bool instances = false;
    double times = 1;
    Filter filter;
};

struct Item {  // a table or a chart of a section's body
    std::string label;
    std::vector<Metric> metrics;
    std::vector<std::string> suffixes;  // (each metric with each of these after its name)
    bool by_value = false;              // the largest first
};

struct RoofValue {  // a constant, a metric, or the sum of some times a rate
    double constant = NAN;
    std::vector<Metric> sum;
    Metric rate;
};
struct Roof {
    std::string label;
    struct Line {
        std::string label;
        RoofValue work, traffic;
    };
    std::vector<Line> ceilings, achieved;
};

struct Section {
    std::string id, name, about;
    u32 order = 0;
    std::vector<Metric> header, more;
    std::vector<Item> items;
    std::vector<Roof> roofs;
    std::vector<std::pair<std::string, std::string>> defined;  // a metric worked out, and from what
};

struct Advice {
    std::string section;
    ComputeNote note;
};

struct Result {
    std::string name, full, shape;
    Values values;
    std::vector<Section> sections;
    std::vector<Advice> advice;
    std::string mangled;  // (a kernel's name in its program)
    NcuCounts by_pc;      // what was counted at each instruction
};

struct Report {
    std::string program, provider, version, gpu;
    std::vector<std::string_view> programs;  // (the kernels' own: cubins)
    std::vector<Result> results;
};

void each(std::string_view bytes, auto&& fn) {
    WireReader r(bytes);
    WireField f;
    while (r.next(&f)) fn(f);
}

std::string text(const WireField& f) { return std::string(f.bytes); }

// MetricOptionFilter: MinArch 1, MaxArch 2, Items 3 (each MinArch 1, MaxArch 2).
Filter read_filter(std::string_view b) {
    Filter out;
    auto range = [&](std::string_view bytes) {
        u32 lo = 0, hi = 0;
        each(bytes, [&](const WireField& f) {
            if (f.num == 1 && f.wire == 0) lo = static_cast<u32>(f.v);
            if (f.num == 2 && f.wire == 0) hi = static_cast<u32>(f.v);
        });
        if (lo || hi) out.arch.emplace_back(lo, hi ? hi : std::numeric_limits<u32>::max());
    };
    range(b);
    each(b, [&](const WireField& f) {
        if (f.num == 3) range(f.bytes);
    });
    return out;
}

// ProfilerSectionMetric: Name 1, Label 2, ShowInstances 4, Unit 5, Filter 6,
// Options 7 (Name 1, Label 2, Filter 3: the first for this chip is meant),
// Description 12 (Text 1), Multiplier 13.
Metric read_metric(std::string_view b, u32 chip) {
    Metric m;
    bool chosen = false;
    each(b, [&](const WireField& f) {
        switch (f.num) {
            case 1:
                if (!chosen) m.name = text(f);
                break;
            case 2:
                if (!chosen) m.label = text(f);
                break;
            case 4: m.instances = f.v != 0; break;
            case 5: m.unit = text(f); break;
            case 6: m.filter = read_filter(f.bytes); break;
            case 7: {
                if (chosen || !chip) break;
                std::string name, label;
                Filter filter;
                each(f.bytes, [&](const WireField& o) {
                    if (o.num == 1) name = text(o);
                    if (o.num == 2) label = text(o);
                    if (o.num == 3) filter = read_filter(o.bytes);
                });
                if (filter.arch.empty() || !filter.takes(chip)) break;
                chosen = true;
                if (!name.empty()) m.name = name;
                if (!label.empty()) m.label = label;
                break;
            }
            case 12:
                each(f.bytes, [&](const WireField& d) {
                    if (d.num == 1) m.about = text(d);
                });
                break;
            case 13: m.times = f.real(); break;
            default: break;
        }
    });
    return m;
}

// ProfilerSectionRooflineValue: Constant 1, Metric 2, or an expression 3
// (ValuePerCycleMetrics 1, summed; CyclesPerSecondMetric 2).
RoofValue read_roof_value(std::string_view b, u32 chip) {
    RoofValue v;
    each(b, [&](const WireField& f) {
        if (f.num == 1) v.constant = f.real();
        if (f.num == 2) v.sum.push_back(read_metric(f.bytes, chip));
        if (f.num == 3)
            each(f.bytes, [&](const WireField& e) {
                if (e.num == 1) v.sum.push_back(read_metric(e.bytes, chip));
                if (e.num == 2) v.rate = read_metric(e.bytes, chip);
            });
    });
    return v;
}

// ProfilerSectionRooflineChart: Label 1, Rooflines 4 (PeakWork 1,
// PeakTraffic 2, Options 3), AchievedValues 5 (AchievedWork 1,
// AchievedTraffic 2, Options 3); an Options' Label 1.
Roof read_roof(std::string_view b, u32 chip) {
    Roof out;
    each(b, [&](const WireField& f) {
        if (f.num == 1) out.label = text(f);
        if (f.num != 4 && f.num != 5) return;
        Roof::Line l;
        each(f.bytes, [&](const WireField& g) {
            if (g.num == 1) l.work = read_roof_value(g.bytes, chip);
            if (g.num == 2) l.traffic = read_roof_value(g.bytes, chip);
            if (g.num == 3)
                each(g.bytes, [&](const WireField& o) {
                    if (o.num == 1) l.label = text(o);
                });
        });
        (f.num == 4 ? out.ceilings : out.achieved).push_back(std::move(l));
    });
    return out;
}

// ProfilerSectionBodyItem: Table 1 (Label 1, Metrics 5, SortKey 6), BarChart
// 2 (the same), HistogramChart 3 (Label 1, Metric 4), HorizontalContainer 5
// (Items 1), RooflineChart 6, SuffixTable 8 (Label 1, Suffixes 2, BaseNames
// 3, each a list 1), MetricInstancesTable 9 (Label 1, Metrics 5), Filter 200.
// The others hold no metric of their own (NVLink's and the memory's
// diagrams), or one with a value for each place on an axis (LineChart).
void read_item(std::string_view b, u32 chip, Section* s) {
    Filter filter;
    each(b, [&](const WireField& f) {
        if (f.num == 200) filter = read_filter(f.bytes);
    });
    if (!filter.takes(chip)) return;
    each(b, [&](const WireField& f) {
        if (f.num == 5) return each(f.bytes, [&](const WireField& g) {
            if (g.num == 1) read_item(g.bytes, chip, s);
        });
        if (f.num == 6) return s->roofs.push_back(read_roof(f.bytes, chip));
        if (f.num != 1 && f.num != 2 && f.num != 3 && f.num != 8 && f.num != 9) return;
        Item it;
        each(f.bytes, [&](const WireField& g) {
            if (g.num == 1) it.label = text(g);
            if (f.num == 8) {
                if (g.num == 2)
                    each(g.bytes, [&](const WireField& x) {
                        if (x.num == 1)
                            each(x.bytes, [&](const WireField& n) {
                                if (n.num == 1) it.suffixes.push_back(text(n));
                            });
                    });
                if (g.num == 3)
                    each(g.bytes, [&](const WireField& x) {
                        if (x.num == 1) it.metrics.push_back(read_metric(x.bytes, chip));
                    });
                return;
            }
            if (g.num == (f.num == 3 ? 4u : 5u) && g.wire == 2) it.metrics.push_back(read_metric(g.bytes, chip));
            if (g.num == 6 && g.wire == 0 && f.num != 9) it.by_value = g.v == 1;
        });
        if (f.num == 9)
            for (Metric& m : it.metrics) m.instances = true;
        s->items.push_back(std::move(it));
    });
}

// ProfilerSection: Identifier 1, DisplayName 2, Order 3, Header 4 (Metrics
// 2), Body 5 (Items 1), Metrics 6 (Metrics 1), Description 7,
// MetricDefinitions 10 (each 1: Name 1, Expression 2).
Section read_section(std::string_view b, u32 chip) {
    Section s;
    each(b, [&](const WireField& f) {
        switch (f.num) {
            case 1: s.id = text(f); break;
            case 2: s.name = text(f); break;
            case 3: s.order = static_cast<u32>(f.v); break;
            case 4:
                each(f.bytes, [&](const WireField& g) {
                    if (g.num == 2) s.header.push_back(read_metric(g.bytes, chip));
                });
                break;
            case 5:
                each(f.bytes, [&](const WireField& g) {
                    if (g.num == 1) read_item(g.bytes, chip, &s);
                });
                break;
            case 6:
                each(f.bytes, [&](const WireField& g) {
                    if (g.num == 1) s.more.push_back(read_metric(g.bytes, chip));
                });
                break;
            case 7: s.about = text(f); break;
            case 10:
                each(f.bytes, [&](const WireField& g) {
                    if (g.num != 1) return;
                    std::string name, from;
                    each(g.bytes, [&](const WireField& d) {
                        if (d.num == 1) name = text(d);
                        if (d.num == 2) from = text(d);
                    });
                    s.defined.emplace_back(std::move(name), std::move(from));
                });
                break;
            default: break;
        }
    });
    if (s.name.empty()) s.name = s.id;
    return s;
}

// ProfileMetricValue: a string 1, a float 2, a double 3, a u32 4, a u64 5.
void read_value(std::string_view b, Value* v) {
    each(b, [&](const WireField& f) {
        if (f.num == 1) v->words = text(f);
        else if (f.num == 2 || f.num == 3) v->number = f.real();
        else if (f.num == 4 || f.num == 5) v->number = static_cast<double>(f.v);
    });
}

std::string number_text(double v) {
    char b[48];
    std::snprintf(b, sizeof b, v == std::floor(v) && std::fabs(v) < 1e15 ? "%.0f" : "%.4g", v);
    return b;
}

// RuleResultTable: Config 1 (Title 1), Columns 2 (Name 1, StringData 4,
// DoubleData 5, IntData 6). As lines, its columns side by side.
void read_rule_table(std::string_view b, std::vector<std::string>* lines) {
    constexpr size_t kRows = 10;
    std::string title;
    std::vector<std::vector<std::string>> cols;
    each(b, [&](const WireField& f) {
        if (f.num == 1)
            each(f.bytes, [&](const WireField& g) {
                if (g.num == 1) title = text(g);
            });
        if (f.num != 2) return;
        std::vector<std::string>& c = cols.emplace_back();
        c.emplace_back();
        each(f.bytes, [&](const WireField& g) {
            if (g.num == 1) c[0] = text(g);
            if (g.num == 4) c.push_back(ncu_plain(g.bytes));
            if (g.num == 5 && g.wire == 1) c.push_back(number_text(g.real()));
            if (g.num == 5 && g.wire == 2)  // (packed)
                for (size_t at = 0; at + 8 <= g.bytes.size(); at += 8) {
                    double d;
                    std::memcpy(&d, g.bytes.data() + at, 8);
                    c.push_back(number_text(d));
                }
            if (g.num == 6 && g.wire == 0) c.push_back(std::to_string(static_cast<i64>(g.v)));
        });
    });
    size_t rows = 0;
    for (const auto& c : cols) rows = std::max(rows, c.size());
    if (rows < 2) return;
    if (!title.empty()) lines->push_back(title + ":");
    for (size_t r = 0; r < std::min(rows, kRows + 1); ++r) {
        std::string l = "  ";
        for (size_t c = 0; c < cols.size(); ++c) {
            size_t w = 0;
            for (size_t k = 0; k < std::min(cols[c].size(), kRows + 1); ++k) w = std::max<size_t>(w, width_of(cols[c][k]));
            const std::string s = r < cols[c].size() ? cols[c][r] : std::string();
            l += s;
            if (c + 1 < cols.size()) l += std::string(std::min<size_t>(w, 60) + 2 - std::min<size_t>(width_of(s), std::min<size_t>(w, 60)), ' ');
        }
        while (l.ends_with(' ')) l.pop_back();
        lines->push_back(std::move(l));
    }
    if (rows > kRows + 1) lines->push_back("  and " + std::to_string(rows - kRows - 1) + " more");
}

// RuleResult: Identifier 1, DisplayName 2, Body 3 (Items 1), SectionIdentifier
// 4, SourceMarkers 5 (Kind 1: 1 a source line's; LineNumber 2, Tooltip 4,
// FileName 6). An item: Message 1 (text 1, Type 2, Name 4), Speedup 10 (type
// 1: 1 local, 2 global; percent 2), RuleTables 12.
void read_rule(std::string_view b, std::vector<Advice>* out) {
    std::string name, section;
    std::vector<std::string> places;
    std::string at_file;  // (the first of them whole)
    u32 at_line = 0;
    each(b, [&](const WireField& f) {
        if (f.num == 2) name = text(f);
        if (f.num == 4) section = text(f);
        if (f.num == 5) {
            u64 kind = 0, line = 0;
            std::string file, tip;
            each(f.bytes, [&](const WireField& g) {
                if (g.num == 1) kind = g.v;
                if (g.num == 2) line = g.v;
                if (g.num == 4) tip = ncu_plain(g.bytes);
                if (g.num == 6) file = text(g);
            });
            if (kind != 1 || file.empty() || !line) return;
            if (at_file.empty()) at_file = file, at_line = static_cast<u32>(line);
            std::string l = file.substr(file.find_last_of("/\\") + 1) + ":" + std::to_string(line) + (tip.empty() ? "" : " " + tip);
            if (std::ranges::find(places, l) == places.end() && places.size() < 8) places.push_back(std::move(l));
        }
    });
    const size_t first = out->size();
    each(b, [&](const WireField& f) {
        if (f.num != 3) return;
        each(f.bytes, [&](const WireField& g) {
            if (g.num != 1) return;
            Advice a;
            a.section = section;
            std::string said, speedup;
            each(g.bytes, [&](const WireField& h) {
                if (h.num == 1)
                    each(h.bytes, [&](const WireField& m) {
                        if (m.num == 1) said = ncu_plain(m.bytes);
                        if (m.num == 2) a.note.kind = static_cast<ComputeNote::Kind>(std::min<u64>(m.v, ComputeNote::kAdvice));
                        if (m.num == 4) a.note.title = text(m);
                    });
                if (h.num == 10) {
                    u64 type = 0;
                    double pct = NAN;
                    each(h.bytes, [&](const WireField& m) {
                        if (m.num == 1) type = m.v;
                        if (m.num == 2) pct = m.real();
                    });
                    if (std::isfinite(pct) && pct > 0) {
                        char t[64];
                        std::snprintf(t, sizeof t, "expected speedup %.1f%%%s", pct, type == 1 ? " of this part" : type == 2 ? " of the kernel" : "");
                        speedup = t;
                    }
                }
            });
            if (!said.empty()) a.note.text.push_back(std::move(said));
            each(g.bytes, [&](const WireField& h) {
                if (h.num == 12) read_rule_table(h.bytes, &a.note.text);
            });
            if (a.note.text.empty()) return;
            a.note.title = a.note.title.empty() || a.note.title == name ? name : name + ": " + a.note.title;
            if (!speedup.empty()) a.note.title += " (" + speedup + ")";
            out->push_back(std::move(a));
        });
    });
    for (size_t i = first; i < out->size(); ++i) (*out)[i].note.file = at_file, (*out)[i].note.line = at_line;
    if (out->size() > first)
        for (std::string& p : places) (*out)[first].note.text.push_back(std::move(p));
}

std::string dims(std::string_view b) {
    u64 d[3] = {1, 1, 1};
    each(b, [&](const WireField& f) {
        if (f.num >= 1 && f.num <= 3) d[f.num - 1] = f.v;
    });
    return std::to_string(d[0]) + "\xC3\x97" + std::to_string(d[1]) + "\xC3\x97" + std::to_string(d[2]);
}

// The four kinds of result, whose fields are numbered each in its own way.
struct Shape {
    const char* what;
    u32 metrics, sections, rules, name, full, grid, block, mangled;
};
constexpr Shape kKernel{"Kernel", 13, 17, 19, 6, 7, 10, 11, 5}, kRange{"Range", 4, 7, 20, 0, 0, 0, 0, 0}, kCmdlist{"Command list", 4, 7, 21, 18, 0, 0, 0, 0}, kGraph{"Graph", 4, 7, 22, 0, 0, 0, 0, 0};

Result read_result(std::string_view b, const Shape& sh, const std::vector<std::string>& strings, size_t nth) {
    Result r;
    std::string grid, block;
    each(b, [&](const WireField& f) {
        if (sh.name && f.num == sh.name) r.name = text(f);
        if (sh.full && f.num == sh.full) r.full = text(f);
        if (sh.mangled && f.num == sh.mangled) r.mangled = text(f);
        if (sh.grid && f.num == sh.grid) grid = dims(f.bytes);
        if (sh.block && f.num == sh.block) block = dims(f.bytes);
        // ProfileMetricResult: NameId 1, MetricValue 2, MetricValueList 3 (each:
        // CorrelationId 1 and ElementValue 2, both such values).
        if (f.num != sh.metrics) return;
        std::string name;
        Value v;
        std::vector<std::pair<u64, double>> at;  // (its instances' addresses, where they are numbers)
        each(f.bytes, [&](const WireField& g) {
            if (g.num == 1 && g.v < strings.size()) name = strings[g.v];
            if (g.num == 2) read_value(g.bytes, &v);
            if (g.num != 3) return;
            Value of, is;
            each(g.bytes, [&](const WireField& x) {
                if (x.num == 1) read_value(x.bytes, &of);
                if (x.num == 2) read_value(x.bytes, &is);
            });
            if (of.number >= 0 && of.number < 9e15) at.emplace_back(static_cast<u64>(of.number), is.number);
            v.instances.emplace_back(!of.words.empty() ? of.words : std::isfinite(of.number) ? number_text(of.number) : std::to_string(v.instances.size()), is.number);
        });
        if (!at.empty() && ncu_by_line(name)) r.by_pc[name] = std::move(at);
        if (!name.empty()) r.values[name] = std::move(v);
    });
    if (r.full.empty()) r.full = r.name;
    if (!r.full.empty()) r.name = r.full;  // (the demangled: a template's arguments tell its kernels apart)
    if (r.name.empty()) r.name = std::string(sh.what) + " " + std::to_string(nth + 1);
    if (!grid.empty() && !block.empty()) r.shape = "grid " + grid + " \xC2\xB7 block " + block;
    auto whole = [&](const char* metric) {
        const auto it = r.values.find(metric);
        return it == r.values.end() || !std::isfinite(it->second.number) ? 0u : static_cast<u32>(it->second.number);
    };
    const u32 chip = whole("device__attribute_compute_capability_major") * 10 + whole("device__attribute_compute_capability_minor");
    each(b, [&](const WireField& f) {
        if (f.num == sh.sections) r.sections.push_back(read_section(f.bytes, chip));
        if (f.num == sh.rules) read_rule(f.bytes, &r.advice);
    });
    std::ranges::stable_sort(r.sections, {}, &Section::order);
    return r;
}

// The file: "NVR\0", then FileHeader and any number of blocks, each a
// BlockHeader (NumSources 1, NumResults 2, SessionDetails 3, StringTable 4,
// PayloadSize 5, Process 6, NumRangeResults 7, NumCmdlistResults 8,
// NumGraphResults 9) and its payload: those many messages, each (as each
// header) after its length in four bytes.
bool read_report(std::string_view b, std::stop_token stop, Report* out, std::string* why) {
    size_t at = kMagic.size();
    bool cut = false;
    auto piece = [&](size_t end) -> std::string_view {
        u32 n = 0;
        if (end - at < 4) return cut = true, std::string_view();
        for (int i = 3; i >= 0; --i) n = (n << 8) | static_cast<u8>(b[at + static_cast<size_t>(i)]);
        at += 4;
        if (n > end - at) return cut = true, std::string_view();
        const std::string_view p = b.substr(at, n);
        at += n;
        return p;
    };
    piece(b.size());
    while (at < b.size() && !cut) {
        const std::string_view head = piece(b.size());
        u64 count[5] = {}, size = 0;  // sources, kernels, ranges, command lists, graphs
        std::vector<std::string> strings;
        each(head, [&](const WireField& f) {
            switch (f.num) {
                case 1: count[0] = f.v; break;
                case 2: count[1] = f.v; break;
                case 3:  // ReportSessionDetails: DeviceAttributes 6 (Name 2), VersionInfo 8 (Provider 1, Version 2), ExecutableSettings 9 (path 1)
                    each(f.bytes, [&](const WireField& g) {
                        if (g.num == 6)
                            each(g.bytes, [&](const WireField& h) {
                                if (h.num == 2 && out->gpu.empty()) out->gpu = text(h);
                            });
                        if (g.num == 8)
                            each(g.bytes, [&](const WireField& h) {
                                if (h.num == 1) out->provider = text(h);
                                if (h.num == 2) out->version = text(h);
                            });
                        if (g.num == 9)
                            each(g.bytes, [&](const WireField& h) {
                                if (h.num == 1 && !h.bytes.empty()) out->program = text(h);
                            });
                    });
                    break;
                case 4:
                    each(f.bytes, [&](const WireField& g) {
                        if (g.num == 1) strings.push_back(text(g));
                    });
                    break;
                case 5: size = f.v; break;
                case 6:  // ProcessInfo: ProcessName 3
                    each(f.bytes, [&](const WireField& g) {
                        if (g.num == 3 && out->program.empty() && str_trim(g.bytes).size()) out->program = text(g);
                    });
                    break;
                case 7: count[2] = f.v; break;
                case 8: count[3] = f.v; break;
                case 9: count[4] = f.v; break;
                default: break;
            }
        });
        if (cut || size > b.size() - at) return *why = "the report is cut short", false;
        const size_t end = at + size;
        for (u64 i = 0; i < count[0] && !cut; ++i)
            each(piece(end), [&](const WireField& f) {  // SourceData: Binary 4
                if (f.num == 4) out->programs.push_back(f.bytes);
            });
        const Shape* const shapes[] = {&kKernel, &kRange, &kCmdlist, &kGraph};
        for (int k = 0; k < 4; ++k)
            for (u64 i = 0; i < count[k + 1] && !cut; ++i) {
                if (stop.stop_requested()) return why->clear(), false;
                const std::string_view p = piece(end);
                if (!cut) out->results.push_back(read_result(p, *shapes[k], strings, out->results.size()));
            }
        at = end;
    }
    return !cut || (*why = "the report is cut short", false);
}

// -------------------------------------------------------------- worked out

// A metric worked out from others: + - * / and brackets, over metrics'
// names and numbers ("thread_inst_executed / inst_executed").
class Sum {
public:
    Sum(std::string_view s, const std::function<double(const std::string&)>& value) : s_(s), value_(value) {}
    double result() {
        const double v = add();
        space();
        return at_ == s_.size() ? v : NAN;
    }

private:
    void space() {
        while (at_ < s_.size() && s_[at_] == ' ') ++at_;
    }
    bool take(char c) {
        space();
        if (at_ >= s_.size() || s_[at_] != c) return false;
        return ++at_, true;
    }
    double add() {
        double v = times();
        for (;;) {
            if (take('+')) v += times();
            else if (take('-')) v -= times();
            else return v;
        }
    }
    double times() {
        double v = one();
        for (;;) {
            if (take('*')) v *= one();
            else if (take('/')) v /= one();
            else return v;
        }
    }
    double one() {
        if (++deep_ > 100) return NAN;
        if (take('(')) {
            const double v = add();
            return take(')') ? v : NAN;
        }
        if (take('-')) return -one();
        space();
        const size_t from = at_;
        while (at_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[at_])) || s_[at_] == '_' || s_[at_] == '.')) ++at_;
        const std::string word(s_.substr(from, at_ - from));
        if (word.empty()) return NAN;
        if (std::isdigit(static_cast<unsigned char>(word[0])) || word[0] == '.') return std::strtod(word.c_str(), nullptr);
        return value_(word);
    }
    std::string_view s_;
    const std::function<double(const std::string&)>& value_;
    size_t at_ = 0;
    int deep_ = 0;
};

// The metrics a section defines, their values put with the measured ones.
void work_out(Result& r) {
    for (const Section& s : r.sections) {
        std::unordered_map<std::string, const std::string*> from;
        for (const auto& [name, expr] : s.defined) from.emplace(name, &expr);
        int deep = 0;
        std::function<double(const std::string&)> value = [&](const std::string& name) -> double {
            if (const auto it = r.values.find(name); it != r.values.end()) return it->second.number;
            const auto d = from.find(name);
            if (d == from.end() || deep > 20) return NAN;
            ++deep;
            const double v = Sum(*d->second, value).result();
            --deep;
            return v;
        };
        for (const auto& [name, expr] : s.defined)
            if (const double v = value(name); std::isfinite(v) && !r.values.contains(name)) r.values[name].number = v;
    }
}

bool is_percent(std::string_view unit) { return unit == "%"; }

// "dram__cycles_active.avg.pct_of_peak_sustained_elapsed": "DRAM: Cycles Active"
std::string spoken(std::string_view name) {
    const size_t us = name.find("__");
    std::string out;
    if (us != std::string_view::npos) {
        for (const char c : name.substr(0, us)) out += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        out += ": ";
        name.remove_prefix(us + 2);
    }
    bool start = true;
    for (const char c : name.substr(0, name.find('.'))) {
        out += c == '_' ? ' ' : start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        start = c == '_';
    }
    return out;
}

// A unit and a size of value: what it is shown in, and what a value is divided by.
std::pair<std::string, double> scaled(const std::string& unit, double most) {
    if (unit == "ns") {
        if (most >= 1e9) return {"s", 1e9};
        if (most >= 1e6) return {"ms", 1e6};
        if (most >= 1e3) return {"\xC2\xB5s", 1e3};
        return {unit, 1};
    }
    if (unit != "B" && unit != "B/s" && unit != "Hz") return {unit, 1};
    if (most >= 1e12) return {"T" + unit, 1e12};
    if (most >= 1e9) return {"G" + unit, 1e9};
    if (most >= 1e6) return {"M" + unit, 1e6};
    if (most >= 1e3) return {"k" + unit, 1e3};
    return {unit, 1};
}

// The model being made: its blocks and tables in the order the first result
// that has one gives, each metric once in its table.
class Maker {
public:
    explicit Maker(ComputeModel* m) : m_(m) {}

    struct Row {
        u32 metric = 0;
        std::vector<double> values;       // by result (NaN: not measured there)
        std::vector<std::string> words;   // (by result, where a value is text)
        std::string unit;
    };

    u32 block(const std::string& id, const std::string& name) {
        if (const auto it = blocks_.find(id); it != blocks_.end()) return it->second;
        names_.push_back(name);
        tables_.emplace_back();
        return blocks_[id] = static_cast<u32>(names_.size() - 1);
    }
    bool has(u32 block, const std::string& name) const { return seen_.contains(std::to_string(block) + "\n" + name); }
    const std::string& number_of(u32 block) const { return numbers_[block]; }
    const std::string* block_of(const std::string& id) const {
        const auto it = blocks_.find(id);
        return it == blocks_.end() ? nullptr : &numbers_[it->second];
    }

    // One value of result `r`: metric `name` shown as `label` in table `sub` of a block.
    void put(u32 block, const std::string& sub, const std::string& name, const std::string& label, const std::string& unit, const std::string& about, size_t r, double v, const std::string& words) {
        if (!std::isfinite(v) && words.empty()) return;
        auto& ts = tables_[block];
        auto t = std::ranges::find(ts, sub, &Table::sub);
        if (t == ts.end()) t = ts.insert(ts.end(), Table{sub, {}, {}});
        const std::string key = name + "\n" + label;
        auto [it, fresh] = t->at.try_emplace(key, static_cast<u32>(rows_.size()));
        if (fresh) {
            t->rows.push_back(it->second);
            Row row;
            row.unit = unit;
            rows_.push_back(std::move(row));
            ComputeMetric mt;
            mt.name = label, mt.desc = about.empty() ? name : name + ". " + about;
            metrics_.push_back(std::move(mt));
            seen_.emplace(std::to_string(block) + "\n" + name, true);
        }
        Row& row = rows_[it->second];
        if (row.values.size() <= r) row.values.resize(r + 1, NAN);
        row.values[r] = v;
        if (!words.empty()) {
            if (row.words.size() <= r) row.words.resize(r + 1);
            row.words[r] = words;
        }
    }

    // The tables numbered, the values scaled and set out for each kernel
    // (`order`: the results as the kernels list has them) and for all.
    void finish(const std::vector<size_t>& order) {
        const size_t n = order.size();
        std::vector<std::shared_ptr<ComputeValues>> each;
        for (size_t i = 0; i < n; ++i) each.push_back(std::make_shared<ComputeValues>());
        auto all = std::make_shared<ComputeValues>();
        for (size_t b = 0; b < names_.size(); ++b) {
            const std::string no = std::to_string(b + 1);
            numbers_.push_back(no);
            if (tables_[b].empty()) m_->tables.push_back({no, names_[b], {}, {}});  // (a block for its roofline, or its advice)
            u32 t_no = 0;
            for (const Table& t : tables_[b]) {
                ComputeTable out{no, names_[b], t.sub, {}};
                ++t_no;
                u32 m_no = 0;
                for (const u32 k : t.rows) {
                    ComputeMetric mt = std::move(metrics_[k]);
                    const Row& row = rows_[k];
                    mt.uuid = static_cast<i64>(k) + 1;
                    mt.id = no + "." + std::to_string(t_no) + "." + std::to_string(++m_no);
                    double most = 0;
                    for (const double v : row.values)
                        if (std::isfinite(v)) most = std::max(most, std::fabs(v));
                    const auto [unit, by] = scaled(row.unit, most);
                    const bool peak = is_percent(row.unit) && mt.desc.find("pct_of_peak") != std::string::npos;
                    mt.unit = peak ? std::string() : unit;
                    mt.scale = by;
                    double lo = INFINITY, hi = -INFINITY, sum = 0;
                    u32 have = 0;
                    std::string words;
                    bool same = true;
                    for (size_t i = 0; i < n; ++i) {
                        const size_t r = order[i];
                        if (r < row.words.size() && !row.words[r].empty()) {
                            each[i]->said[mt.uuid] = row.words[r];
                            same = same && (words.empty() || words == row.words[r]);
                            words = row.words[r];
                        }
                        if (r >= row.values.size() || !std::isfinite(row.values[r])) continue;
                        const double v = row.values[r] / by;
                        each[i]->of[mt.uuid].emplace_back(peak ? std::string(kPercentOfPeak) : std::string("Value"), v);
                        lo = std::min(lo, v), hi = std::max(hi, v), sum += v, ++have;
                    }
                    if (n > 1 && have) {
                        auto& a = all->of[mt.uuid];
                        a.emplace_back("Avg", sum / have), a.emplace_back("Min", lo), a.emplace_back("Max", hi);
                        if (peak) a.emplace_back(std::string(kPercentOfPeak), sum / have);
                    }
                    if (n > 1 && !words.empty()) all->said[mt.uuid] = same ? words : "differs";
                    out.metrics.push_back(static_cast<u32>(m_->metrics.size()));
                    m_->by_id[mt.id] = static_cast<u32>(m_->metrics.size());
                    m_->metrics.push_back(std::move(mt));
                }
                m_->tables.push_back(std::move(out));
            }
        }
        made = std::move(each);
        together = std::move(all);
    }
    std::vector<std::shared_ptr<ComputeValues>> made;  // by kernel
    std::shared_ptr<ComputeValues> together;

private:
    struct Table {
        std::string sub;
        std::vector<u32> rows;
        std::unordered_map<std::string, u32> at;
    };
    ComputeModel* m_;
    std::unordered_map<std::string, u32> blocks_;
    std::vector<std::string> names_, numbers_;
    std::vector<std::vector<Table>> tables_;
    std::vector<Row> rows_;
    std::vector<ComputeMetric> metrics_;
    std::unordered_map<std::string, bool> seen_;
};

// A section's metric put in its table: by its name, or as "regex:" (each
// metric so named), "breakdown:" (those its value lists), its instances
// each a row where they are asked for.
void put_metric(Maker& mk, const Result& r, size_t nth, u32 chip, u32 block, const std::string& sub, const Metric& mt) {
    if (mt.name.empty() || !mt.filter.takes(chip)) return;
    auto one = [&](const std::string& name, const std::string& label) {
        const auto it = r.values.find(name);
        if (it == r.values.end()) return;
        const Value& v = it->second;
        const std::string unit = mt.unit.empty() ? ncu_unit(name) : mt.unit;
        if (mt.instances && !v.instances.empty()) {
            std::vector<std::pair<std::string, double>> of = v.instances;
            std::ranges::stable_sort(of, std::greater{}, [](const auto& p) { return std::isfinite(p.second) ? p.second : -INFINITY; });
            if (of.size() > kInstancesMost) of.resize(kInstancesMost);
            for (const auto& [what, x] : of) mk.put(block, sub, name, sub.empty() ? label + " " + what : what, unit, mt.about, nth, x * mt.times, {});
            return;
        }
        mk.put(block, sub, name, label, unit, mt.about, nth, v.number * mt.times, v.words);
    };
    if (mt.name.starts_with("breakdown:")) {
        const auto it = r.values.find(mt.name);
        if (it == r.values.end()) return;
        for (const std::string_view w : str_split(it->second.words, ',')) {
            const std::string name(str_trim(w));
            one(name, spoken(name));
        }
        return;
    }
    if (mt.name.starts_with("regex:")) {
        const Regex re("^(" + mt.name.substr(6) + ")$");
        std::vector<std::string> names;
        for (const auto& [name, v] : r.values)
            if (re.search(name)) names.push_back(name);
        std::ranges::sort(names);
        for (const std::string& name : names) one(name, spoken(name));
        return;
    }
    if (mt.name.starts_with("group:")) return;  // (what a group holds is the tool's to know; its metrics are in the last block)
    one(mt.name, mt.label.empty() ? spoken(mt.name) : mt.label);
}

double roof_value(const RoofValue& v, const Result& r) {
    if (std::isfinite(v.constant)) return v.constant;
    double sum = 0;
    bool any = false;
    for (const Metric& m : v.sum)
        if (const auto it = r.values.find(m.name); it != r.values.end() && std::isfinite(it->second.number)) sum += it->second.number * m.times, any = true;
    if (!any) return NAN;
    if (v.rate.name.empty()) return sum;
    const auto it = r.values.find(v.rate.name);
    return it == r.values.end() ? NAN : sum * it->second.number;
}

}  // namespace

bool is_ncu_path(std::string_view path) { return path.ends_with(".ncu-rep") || path.ends_with(".ncu-repz"); }

bool looks_like_ncu(std::string_view head) { return head.starts_with(kMagic); }

std::string ncu_plain(std::string_view s) {
    std::string out;
    for (size_t at = 0; at < s.size();) {
        const size_t a = s.find('@', at);
        const size_t z = a == std::string_view::npos ? a : s.find('@', a + 1);
        const size_t colon = a == std::string_view::npos ? a : s.find(':', a);
        const std::string_view tag = z == std::string_view::npos || colon == std::string_view::npos || colon > z ? std::string_view() : s.substr(a + 1, colon - a - 1);
        if (tag.empty() || !std::ranges::all_of(tag, [](unsigned char c) { return std::isalpha(c); })) {  // (an @ of its own)
            const size_t to = a == std::string_view::npos ? s.size() : a + 1;
            out += s.substr(at, to - at);
            at = to;
            continue;
        }
        out += s.substr(at, a - at);
        const std::string_view in = s.substr(colon + 1, z - colon - 1);
        if (const size_t link = in.find(":http"); tag == "url" && link != std::string_view::npos) out += std::string(in.substr(0, link)) + " (" + std::string(in.substr(link + 1)) + ")";
        else if (const size_t c = in.find(':'); c != std::string_view::npos) out += in.substr(c + 1);
        else out += in;
        at = z + 1;
    }
    return out;
}

std::string ncu_unit(std::string_view m) {
    auto has = [&](std::string_view w) { return m.find(w) != std::string_view::npos; };
    if (has("pct_of_peak") || has(".pct") || m.ends_with("_pct") || has("hit_rate")) return "%";
    if (m.ends_with(".ratio")) return "";
    if (has("time_duration")) return "ns";
    const bool second = has(".per_second");
    if (has("cycles_elapsed") || has("cycles_active")) return second ? "Hz" : has(".per_") ? "" : "cycles";
    if (has("bytes") || has("bandwidth")) return second ? "B/s" : has("per_cycle") || has("peak_sustained") ? "B/cycle" : has("bus_width") ? "bits" : "B";
    if (has("shared_mem_") && m.starts_with("launch__") && !has("occupancy")) return "B";
    if (m.ends_with("_khz") || m.ends_with("clock_rate")) return "kHz";
    if (has("inst_executed") || has("inst_issued")) return second ? "inst/s" : has("per_cycle") ? "inst/cycle" : "inst";
    return "";
}

std::unique_ptr<ComputeModel> ncu_load(std::string_view bytes, const std::string& name, std::stop_token stop, std::string* why) {
    std::string plain;
    if (bytes.starts_with("\x28\xB5\x2F\xFD")) {  // (zstd's: a .ncu-repz)
        plain = bytes;
        if (!chunk_unpack({.name = "zstd", .type = {}}, &plain, kUnpackedMost, why)) return *why = "its zstd packing is " + *why, nullptr;
        bytes = plain;
    }
    if (!looks_like_ncu(bytes)) return *why = "not an Nsight Compute report", nullptr;
    Report rep;
    if (!read_report(bytes, stop, &rep, why)) return nullptr;
    if (rep.results.empty()) return *why = "the report has no kernel or range in it", nullptr;

    auto m = std::make_unique<ComputeModel>();
    m->tool_name = rep.provider.empty() ? "Nsight Compute" : rep.provider;
    m->tool = rep.version.substr(0, rep.version.find(" (")), m->runtime.clear();
    m->workload = rep.program.empty() ? name : rep.program.substr(rep.program.find_last_of("/\\") + 1);
    m->gpu = rep.gpu;

    auto value = [](const Result& r, const char* metric) -> const Value* {
        const auto it = r.values.find(metric);
        return it == r.values.end() ? nullptr : &it->second;
    };
    for (Result& r : rep.results) work_out(r);
    auto time_of = [&](const Result& r) {
        for (const char* t : {"gpu__time_duration.sum", "gpu__time_duration_measured_user", "gpu__time_duration_measured_wallclock"})
            if (const Value* v = value(r, t); v && std::isfinite(v->number)) return v->number;
        return 0.0;
    };

    // The kernels, the most time first, after "All kernels"; one launched
    // several times is numbered.
    std::vector<size_t> order(rep.results.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::stable_sort(order, std::greater{}, [&](size_t i) { return time_of(rep.results[i]); });
    std::map<std::string, u32> times, nth;
    for (const Result& r : rep.results) ++times[r.name];
    std::vector<std::string> named;
    for (const Result& r : rep.results) named.push_back(times[r.name] > 1 ? r.name + " #" + std::to_string(++nth[r.name]) : r.name);
    m->kernels.push_back({0, "All kernels", "All kernels"});  // (numbered as `each` has them)
    for (const size_t i : order) {
        const Result& r = rep.results[i];
        ComputeKernel k;
        k.uuid = static_cast<i64>(m->kernels.size());
        k.name = named[i], k.full = r.full + (r.shape.empty() ? "" : " \xC2\xB7 " + r.shape);
        k.dispatches = 1;
        k.total = k.mean = k.least = k.most = time_of(r);
        m->total += k.total, ++m->dispatches;
        m->kernels.push_back(std::move(k));
    }
    ComputeKernel& all = m->kernels[0];
    all.dispatches = m->dispatches, all.total = m->total, all.mean = m->total / static_cast<double>(m->dispatches);
    all.most = m->kernels[1].total, all.least = m->kernels.back().total;

    // The sections' tables.
    Maker mk(m.get());
    std::string roof_section;
    for (size_t i = 0; i < rep.results.size(); ++i) {
        if (stop.stop_requested()) return why->clear(), nullptr;
        const Result& r = rep.results[i];
        const Value *major = value(r, "device__attribute_compute_capability_major"), *minor = value(r, "device__attribute_compute_capability_minor"), *gpu = value(r, "device__attribute_display_name");
        const u32 chip = major && minor && std::isfinite(major->number) && std::isfinite(minor->number) ? static_cast<u32>(major->number) * 10 + static_cast<u32>(minor->number) : 0;
        if (chip && m->arch.empty()) m->arch = "compute capability " + std::to_string(chip / 10) + "." + std::to_string(chip % 10);
        if (gpu && m->gpu.empty()) m->gpu = gpu->words;
        for (const Section& s : r.sections) {
            const u32 b = mk.block(s.id, s.name);
            if (!s.roofs.empty() && roof_section.empty()) roof_section = s.id;
            for (const Metric& mt : s.header) put_metric(mk, r, i, chip, b, {}, mt);
            for (const Item& it : s.items) {
                std::vector<Metric> ms = it.metrics;
                if (!it.suffixes.empty()) {
                    ms.clear();
                    for (const Metric& base : it.metrics)
                        for (const std::string& x : it.suffixes) {
                            Metric mt = base;
                            mt.name += x.starts_with('.') ? x : "." + x;
                            mt.label = (base.label.empty() ? spoken(base.name) : base.label) + " " + x;
                            ms.push_back(std::move(mt));
                        }
                }
                if (it.by_value)
                    std::ranges::stable_sort(ms, std::greater{}, [&](const Metric& mt) {
                        const Value* v = value(r, mt.name.c_str());
                        return v && std::isfinite(v->number) ? v->number : -INFINITY;
                    });
                for (const Metric& mt : ms) put_metric(mk, r, i, chip, b, it.label.empty() ? s.name : it.label, mt);
            }
            for (const Metric& mt : s.more)
                if (!mk.has(b, mt.name)) put_metric(mk, r, i, chip, b, s.header.empty() && s.items.empty() ? std::string() : std::string("More"), mt);
        }
        for (const Advice& a : r.advice) mk.block(a.section.empty() ? "advice" : a.section, a.section.empty() ? "Advice" : a.section);
    }
    const u32 by_line = mk.block("\nlines", "Source lines");  // (a kernel's own, as notes of theirs, below)
    // Every metric by its own name, those of no section among them.
    const u32 raw = mk.block("\nraw", "Every metric");
    for (size_t i = 0; i < rep.results.size(); ++i) {
        std::vector<const std::string*> names;
        for (const auto& [n, v] : rep.results[i].values)
            if (!n.starts_with("breakdown:") && !n.starts_with("group:")) names  // (lists of others)
               .push_back(&n);
        std::ranges::sort(names, {}, [](const std::string* s) -> const std::string& { return *s; });
        for (const std::string* n : names) {
            const Value& v = rep.results[i].values.at(*n);
            const size_t us = n->find("__");
            mk.put(raw, us == std::string::npos ? "other" : n->substr(0, us), *n, *n, ncu_unit(*n), {}, i, v.number, v.words);
        }
    }
    mk.finish(order);

    // The lines of the source each kernel spent its time at (one is often
    // there for each of its launches: its lines read once).
    std::vector<std::shared_ptr<const Elf>> programs;
    std::string unread;  // (a program that can't be read only leaves its lines out)
    if (std::ranges::any_of(rep.results, [](const Result& r) { return !r.by_pc.empty(); }))
        for (const std::string_view p : rep.programs)
            if (std::shared_ptr<const Elf> elf = is_elf(p) ? Elf::read(std::string(p), &unread) : nullptr) programs.push_back(std::move(elf));
    std::unordered_map<std::string, NcuLines> lines_of;
    for (size_t i = 0; i < order.size(); ++i) {
        const Result& r = rep.results[order[i]];
        const auto code = r.values.find("launch__function_pcs");
        if (r.mangled.empty() || r.by_pc.empty() || code == r.values.end() || !(code->second.number > 0)) continue;
        if (stop.stop_requested()) return why->clear(), nullptr;
        const auto [lines, fresh] = lines_of.try_emplace(r.mangled);
        for (size_t k = 0; fresh && lines->second.rows.empty() && k < programs.size(); ++k) lines->second = ncu_lines(*programs[k], r.mangled);
        for (ComputeNote& n : ncu_source_notes(r.by_pc, static_cast<u64>(code->second.number), lines->second)) {
            n.block_no = mk.number_of(by_line);
            mk.made[i]->notes.push_back(std::move(n));
        }
    }

    // The advice, with its kernel's values.
    for (size_t i = 0; i < order.size(); ++i)
        for (const Advice& a : rep.results[order[i]].advice) {
            ComputeNote note = a.note;
            if (const std::string* no = mk.block_of(a.section.empty() ? "advice" : a.section)) note.block_no = *no;
            mk.made[i]->notes.push_back(std::move(note));
        }

    // The rooflines, a plot for each chart of them: its ceilings (the
    // highest any kernel was run under), and what each kernel reached.
    if (!roof_section.empty()) {
        m->roof_no = *mk.block_of(roof_section);
        for (size_t i = 0; i < order.size(); ++i) {
            const Result& r = rep.results[order[i]];
            for (const Section& s : r.sections)
                for (const Roof& f : s.roofs) {
                    auto p = std::ranges::find(m->roof.plots, f.label, &ComputeRoof::Plot::name);
                    if (p == m->roof.plots.end()) p = m->roof.plots.insert(p, ComputeRoof::Plot{f.label, {}, {}});
                    for (const Roof::Line& l : f.ceilings) {
                        const double work = roof_value(l.work, r) / 1e9, traffic = roof_value(l.traffic, r) / 1e9;
                        if (!(work > 0) || !(traffic > 0)) continue;
                        auto c = std::ranges::find(p->ceilings, l.label, &ComputeRoof::Ceiling::name);
                        if (c == p->ceilings.end()) c = p->ceilings.insert(c, ComputeRoof::Ceiling{l.label, 0, 0});
                        c->peak = std::max(c->peak, work), c->gbs = std::max(c->gbs, traffic);
                    }
                    for (const Roof::Line& l : f.achieved) {
                        const double work = roof_value(l.work, r), traffic = roof_value(l.traffic, r);
                        if (work > 0 && traffic > 0) p->points.push_back({static_cast<u32>(i + 1), l.label, work / traffic, work / 1e9});
                    }
                }
        }
        std::erase_if(m->roof.plots, [](const ComputeRoof::Plot& p) { return p.ceilings.empty() && p.points.empty(); });
        m->has_roof = !m->roof.plots.empty();
    }

    for (auto& v : mk.made) m->each.push_back(std::move(v));
    m->all = m->each.size() == 1 ? m->each[0] : std::shared_ptr<const ComputeValues>(mk.together);
    m->each.insert(m->each.begin(), m->all);
    return m;
}

}  // namespace blit
