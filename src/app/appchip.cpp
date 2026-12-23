// What a chip's units are set to, read from the board being debugged and
// drawn as tabs (chipdesc.hpp says what each unit's registers mean, by
// descriptions that are data; chipviews.hpp lays them out):
//
//   - "Show the interrupt priorities": the interrupts that are
//     enabled, their levels and orders, as a matrix;
//   - "Show the memory protection map": the address space, who may do what
//     in each stretch of it, and which region decides;
//   - "Show the DMA rings": each ring's descriptors, whose each one is, and
//     where the DMA is in it.
//
// Each tab is worked out from what has been read; what it lacks is read,
// and it is worked out again, until it lacks nothing. At a stop that goes
// through the debugger. While the board runs, the words of memory a tab
// uses are read beside it (board_regs_want), where there is a second way
// in; the core's own registers, and regions a select register has to
// choose, only at a stop.
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <set>
#include <unordered_set>

#include "appchip.hpp"
#include "chipdesc.hpp"
#include "chipviews.hpp"
#include "fsio.hpp"
#include "livewatch.hpp"
#include "memsnap.hpp"
#include "strutil.hpp"
#include "svd.hpp"

namespace blit {

namespace {

const char* const kNoBoard = "No board is being debugged: F5 starts a session on one, \"Attach to the running board\" joins it as it runs";
constexpr const char* kTitles[] = {"Interrupts", "Memory protection", "DMA rings"};

std::string hex32(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

std::string little(u32 v) {
    std::string s;
    for (int i = 0; i < 4; ++i) s += static_cast<char>(v >> (8 * i));
    return s;
}
u32 word_in(std::string_view bytes, size_t at) {
    u32 v = 0;
    for (size_t i = 0; i < 4; ++i) v |= static_cast<u32>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    return v;
}

// Words as spans, those next to each other as one: nothing between two is read.
std::vector<LiveSpan> spans_of(const std::set<ChipWord>& words) {
    std::vector<LiveSpan> out;
    for (const ChipWord& w : words) {
        if (w.pick >= 0) continue;
        if (!out.empty() && out.back().addr + out.back().len == w.address && out.back().len < 256) out.back().len += 4;
        else out.push_back({w.address, 4, 32});
    }
    return out;
}

}  // namespace

struct ChipFeature::ChipUi {
    std::array<u64, kViews> doc{};
    std::array<bool, kViews> done{};  // (what it lacked is read: filled since the last stop, or the last live read)
    std::array<std::set<ChipWord>, kViews> uses;  // the words it was worked out from
    std::array<std::string, kViews> text;         // as filled last
    std::array<u64, kViews> live_at{};            // when that was last wholly read as the board runs (SDL_GetTicks; 0: it was not)
    std::array<std::vector<std::pair<i64, i64>>, kViews> rows;

    // The chip: its SVD by name, and the project's own descriptions.
    std::shared_ptr<const Svd> svd;
    std::unique_ptr<RegIndex> index;
    std::unique_ptr<ChipFacts> facts;
    std::string svd_why, rules_why;
    std::vector<ChipRule> own;
    bool tried = false;

    ChipReads reads;  // at this stop, or the last
    ChipAsk asked;    // (what is on its way)
    u64 stop = 0, live_gen = 0;
    size_t waiting = 0;  // answers to come
    bool running = false, session = false;

    bool all_irqs = false;
    std::set<std::pair<i64, i64>> open;

    // Rings the user named: a rule and the first descriptor, found at each stop.
    struct Ring {
        std::string expr, rule;
        std::optional<u64> head;
        std::string why;
        u64 stop = 0;
    };
    std::vector<Ring> rings;

    std::vector<const ChipRule*> rules() const {
        std::vector<const ChipRule*> out;
        for (const ChipRule& r : own) out.push_back(&r);
        for (const ChipRule& r : chip_rules()) out.push_back(&r);
        return out;
    }
    void anew() { done.fill(false); }
};

ChipFeature::ChipFeature(PanelHost& panels, Status& status, Workspace& workspace, DebugAccess& debug)
    : panels_(panels), status_(status), workspace_(workspace), debug_(debug), ui_(std::make_unique<ChipUi>()) {}
ChipFeature::~ChipFeature() = default;

void ChipFeature::show(View v) {
    ChipUi& ui = *ui_;
    panels_.view_open(&ui.doc[v], kTitles[v]);
    debug_.view_faults(ui.doc[v]);
    ui.text[v].clear(), ui.done[v] = false;
    // (Its descriptions read again: the project's may have been changed.)
    ui.tried = false;
    debug_.board_regs_on(LiveFor::kUnits, true);
    tick();
}
void ChipFeature::interrupts_show() { show(kInterrupts); }
void ChipFeature::protection_show() { show(kProtection); }
void ChipFeature::rings_show() { show(kRings); }

void ChipFeature::stopped(bool stopped) {
    ChipUi& ui = *ui_;
    ++ui.stop, ui.waiting = 0;
    ui.asked = {}, ui.reads = {};
    ui.live_at.fill(0);
    ui.anew();
    ui.tried = false;
    if (stopped) return;
    // (The session ended: the next may be of another chip.)
    ui.facts.reset(), ui.index.reset(), ui.svd.reset();
    for (std::set<ChipWord>& u : ui.uses) u.clear();
    ui.open.clear();
    debug_.board_regs_want(LiveFor::kUnits, {});
}

// The chip's SVD and the project's descriptions, looked for once a stop.
void ChipFeature::facts_ready() {
    ChipUi& ui = *ui_;
    if (ui.tried) return;
    ui.tried = true, ui.svd_why.clear();
    std::shared_ptr<const Svd> svd = debug_.board_svd(&ui.svd_why);
    if (!ui.facts || svd != ui.svd) {
        ui.facts.reset();
        ui.svd = svd;
        ui.index = svd ? std::make_unique<RegIndex>(svd) : nullptr;
        ui.facts = std::make_unique<ChipFacts>(ui.index.get());
    }
    ui.own.clear(), ui.rules_why.clear();
    const std::string root = workspace_.build_root();
    if (std::string text; !root.empty() && fs_read(root + "/.blit/chip.json", &text, 1u << 20)) chip_rules_read(text, &ui.own, &ui.rules_why);
}

// What a tab lacks, read at a stop: words next to each other together, the
// core's registers one by one.
void ChipFeature::read(const ChipAsk& ask) {
    ChipUi& ui = *ui_;
    const auto once = [&, stop = ui.stop](auto then) {
        ++ui.waiting;
        return [this, stop, then](auto... said) {
            if (ui_->stop != stop) return;  // (of a stop that is over)
            --ui_->waiting;
            then(said...);
            ui_->anew();
            status_.redraw();
        };
    };
    if (!ask.wanted.empty()) debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
    for (const std::string& reg : ask.core_wanted) {
        if (!ui.asked.core_wanted.insert(reg).second) continue;
        debug_.debugger_line(reg == kChipWordSize ? "print/x sizeof($pc)" : "print/x $" + reg, once([this, reg](bool ok, std::string said) {
            u64 v = 0;
            ui_->reads.core[reg] = ok && memsnap_number(said, &v) ? std::optional<u64>(v) : std::nullopt;
        }));
    }
    read_words(ask);
}

void ChipFeature::read_words(const ChipAsk& ask) {
    ChipUi& ui = *ui_;
    const auto keep = [this](const ChipWord& w, std::optional<u32> v) { ui_->reads.words[w] = v; };
    const auto end = [this, stop = ui.stop] {
        if (ui_->stop != stop) return false;
        --ui_->waiting, ui_->anew();
        status_.redraw();
        return true;
    };
    std::set<ChipWord> todo;
    std::map<i64, std::vector<u64>> picks;
    for (const ChipWord& w : ask.wanted)
        if (ui.asked.wanted.insert(w).second) w.pick < 0 ? void(todo.insert(w)) : picks[w.pick].push_back(w.address);
    for (const LiveSpan& s : spans_of(todo)) {
        ++ui.waiting;
        debug_.read_memory(s.addr, s.len, [this, s, keep, end](std::string bytes, u64) {
            if (!end()) return;
            // (Where it stops is a word that could not be read; those after it are asked for again.)
            for (u32 at = 0; at < s.len; at += 4) {
                const ChipWord w{s.addr + at};
                if (at + 4 <= bytes.size()) keep(w, word_in(bytes, at));
                else if (at <= bytes.size()) keep(w, std::nullopt);
                else ui_->asked.wanted.erase(w);
            }
        });
    }
    if (picks.empty()) return;
    // The regions a select register shows one at a time: each chosen, read,
    // and the register put back as it was. All of it is asked for at once,
    // so that nothing else of the session's comes between.
    ChipAsk more;
    std::optional<u64> select;
    for (const ChipPlan& p : chip_plans(ui.rules(), ChipRule::kProtection, *ui.facts, ui.reads, &more)) select = chip_select(p, *ui.facts, ui.reads, &more);
    if (!select) return;
    ++ui.waiting;
    debug_.read_memory(*select, 4, [this, select, picks, keep, end, stop = ui.stop](std::string was, u64) {
        if (!end()) return;
        for (const auto& [n, addresses] : picks) {
            auto chosen = std::make_shared<bool>(false);
            if (was.size() == 4) debug_.write_memory(*select, little(static_cast<u32>(n)), [chosen](bool ok) { *chosen = ok; });
            for (const u64 a : addresses) {
                if (was.size() != 4) {
                    keep({a, n}, std::nullopt);
                    continue;
                }
                ++ui_->waiting;
                debug_.read_memory(a, 4, [a, n, chosen, keep, end](std::string bytes, u64) {
                    if (end()) keep({a, n}, *chosen && bytes.size() == 4 ? std::optional<u32>(word_in(bytes, 0)) : std::nullopt);
                });
            }
        }
        if (was.size() == 4)
            debug_.write_memory(*select, was, [this, select, stop](bool ok) {
                if (!ok && ui_->stop == stop) status_.notify("The register at " + hex32(*select) + ", which chooses the region its neighbours show, could not be put back", 1);
            });
    });
}

// A tab worked out from what is read; false when it lacks something (`ask`).
bool ChipFeature::make(View v, const ChipReads& reads, ChipAsk* ask, const std::function<std::string()>& from, ChipText* out) {
    ChipUi& ui = *ui_;
    const auto line = [&](const std::string& s, u8 st = 0) { out->put(s, st), out->end(); };
    const auto hint = [&] {
        if (!ui.svd_why.empty()) line(ui.svd_why, 4);
        if (!ui.rules_why.empty()) line(".blit/chip.json: " + ui.rules_why, 5);
        line("");
        line("Another can be described in .blit/chip.json, the project's own:", 4);
        line("docs/embedded.md, \"Describing a chip\", has the form.", 4);
    };
    static constexpr ChipRule::Kind kKinds[] = {ChipRule::kInterrupts, ChipRule::kProtection, ChipRule::kRing};
    const std::vector<const ChipRule*> rules = ui.rules();
    const std::vector<ChipPlan> plans = chip_plans(rules, kKinds[v], *ui.facts, reads, ask);
    if (!ask->complete()) return false;
    if (v != kRings) {
        if (plans.empty()) {
            line(v == kInterrupts ? "This chip's interrupt controller is not known to blit" : "This chip's memory protection is not known to blit");
            hint();
            return true;
        }
        if (v == kInterrupts) {
            const ChipIrqs irqs = chip_irqs(plans[0], ui.all_irqs, *ui.facts, reads, ask);
            if (!ask->complete()) return false;
            chip_irqs_text(out, irqs, from(), ui.open, ui.all_irqs);
        } else {
            const ChipProtection p = chip_protection(plans[0], *ui.facts, reads, ask);
            if (!ask->complete()) return false;
            chip_protection_text(out, p, *ui.facts, from());
        }
        if (!ui.rules_why.empty()) line(".blit/chip.json: " + ui.rules_why, 5);
        return true;
    }
    i64 shown = 0;
    std::vector<std::string> quiet;  // (engines this chip has with nothing to show)
    for (size_t i = 0; i < ui.rings.size(); ++i) {
        const ChipUi::Ring& r = ui.rings[i];
        const auto rule = std::ranges::find_if(rules, [&](const ChipRule* k) { return k->kind == ChipRule::kRing && k->name == r.rule; });
        if (shown++) line("");
        if (rule == rules.end() || !r.head) {
            const std::string why = rule == rules.end() ? "its description, \"" + r.rule + "\", is gone" : r.why.empty() ? "looked for at the next stop" : r.why;
            out->put(r.expr + ": " + why, r.why.empty() && rule != rules.end() ? 4 : 5), out->end({static_cast<i64>(i), -1});
            continue;
        }
        const auto plan = std::ranges::find_if(plans, [&](const ChipPlan& p) { return p.rule == *rule; });
        ChipPlan alone;
        alone.rule = *rule;
        const ChipRing ring = chip_ring(plan != plans.end() ? *plan : alone, *r.head, *ui.facts, reads, ask);
        if (ask->complete()) chip_ring_text(out, ring, static_cast<i64>(i), r.expr, from());
    }
    for (const ChipPlan& p : plans) {
        const std::vector<ChipRing> rings = chip_rings(p, *ui.facts, reads, ask);
        for (const ChipRing& r : rings) {
            if (shown++) line("");
            if (ask->complete()) chip_ring_text(out, r, 1000 + shown, {}, from());
        }
        if (rings.empty()) quiet.push_back(p.rule->name + (p.rule->is.contains("head") ? ": no ring is set up" : ": the chip does not say where its ring starts, name it with a"));
    }
    if (!ask->complete()) return false;
    if (!shown) line("DMA rings"), chip_from_said(out, from()), line(""), line(plans.empty() ? "blit knows no DMA with descriptor rings by this chip's registers" : "None of its DMA's rings is known to be set up");
    if (!quiet.empty()) line("");
    for (const std::string& q : quiet) line(q, 4);
    if (!ui.rules_why.empty()) line(".blit/chip.json: " + ui.rules_why, 5);
    line("");
    line(std::string("a names a ring by its first descriptor") + (ui.rings.empty() ? "" : "; d takes the one under the cursor away"), 4);
    return true;
}

void ChipFeature::tick() {
    ChipUi& ui = *ui_;
    std::vector<View> open;
    for (u8 v = 0; v < kViews; ++v)
        if (ui.doc[v] && panels_.tab_open(ui.doc[v])) open.push_back(static_cast<View>(v));
        else if (std::exchange(ui.doc[v], 0)) ui.uses[v].clear();
    if (open.empty()) return debug_.board_regs_on(LiveFor::kUnits, false), debug_.board_regs_want(LiveFor::kUnits, {});
    const LiveRegs& live = debug_.board_regs();
    if (std::exchange(ui.session, live.session) != live.session || std::exchange(ui.running, live.running) != live.running || std::exchange(ui.live_gen, live.gen) != live.gen) ui.anew();
    const bool beside = live.running && !live.how.empty();
    if (std::ranges::any_of(open, [&](View v) { return !ui.done[v]; }) && !(live.session && !live.running && !debug_.board_stopped())) {
        ChipReads now;
        if (live.session) facts_ready();
        std::unordered_set<u64> fresh;
        const bool words_live = beside && !live.bytes.empty();
        if (words_live) {
            now = ui.reads;  // (what is not read live yet: only to find which words to ask for)
            for (const auto& [at, bytes] : live.bytes)
                for (size_t i = 0; i + 4 <= bytes.size(); i += 4) now.words[{at + i}] = word_in(bytes, i), fresh.insert(at + i);
        }
        for (const View v : open) {
            if (ui.done[v]) continue;
            if (v == kRings && !live.running && live.session)
                for (size_t i = 0; i < ui.rings.size(); ++i) ring_find(i);
            ChipText t;
            ChipAsk ask;
            bool made = true;
            if (!live.session) {
                t.put(kTitles[v]), t.end(), t.put(kNoBoard, 4), t.end();
            } else {
                // (Only what is wholly read as it runs says that it is.)
                bool lives = false, use = words_live;
                const auto from = [&]() -> std::string {
                    if (!live.running) return "read at this stop";
                    lives = use && !ask.used.empty() && std::ranges::all_of(ask.used, [&](const ChipWord& w) { return w.pick < 0 && fresh.contains(w.address); });
                    if (lives) return "read live through " + live.how + (ask.core_used ? "; the core's own registers as at the last stop" : "");
                    return "as it was at the last stop" + (v != kProtection && live.how.empty() && !live.why_not.empty() ? "\n" + live.why_not : std::string());
                };
                made = make(v, use ? now : ui.reads, &ask, from, &t);
                ui.uses[v] = ask.used;
                if (lives) {
                    ui.live_at[v] = SDL_GetTicks();
                } else if (beside && ui.live_at[v] && SDL_GetTicks() - ui.live_at[v] < 1000) {
                    continue;  // (its words changed with what they said: the new ones come with the next reads)
                } else {
                    ui.live_at[v] = 0;
                    if (std::exchange(use, false) && made) t = {}, ask = {}, made = make(v, ui.reads, &ask, from, &t);
                }
            }
            if (!made && !live.running) {
                read(ask);
                if (!ui.waiting) ui.done[v] = true;  // (nothing more comes)
                if (!ui.text[v].empty()) continue;
                t = {}, t.put(kTitles[v]), t.end(), t.put("Reading\xE2\x80\xA6", 4), t.end();
            } else if (!made) {
                if (!ui.text[v].empty() || beside) {
                    ui.done[v] = true;
                    if (!ui.text[v].empty()) continue;
                }
                t = {}, t.put(kTitles[v]), t.end(), t.put("It is read when the board stops: pause it", 4), t.end();
                if (!live.why.empty()) t.put(live.why, 4), t.end();
            }
            if (made || !live.session) ui.done[v] = true;
            if (t.text == ui.text[v]) continue;
            // (The cursor stays on what it was on, where that is still there.)
            i64 at = std::max<i64>(0, panels_.tab_cursor_line(ui.doc[v]));
            if (static_cast<size_t>(at) < ui.rows[v].size() && ui.rows[v][static_cast<size_t>(at)].first >= 0)
                if (const auto same = std::ranges::find(t.rows, ui.rows[v][static_cast<size_t>(at)]); same != t.rows.end()) at = same - t.rows.begin();
            ui.text[v] = t.text, ui.rows[v] = std::move(t.rows);
            panels_.view_fill(ui.doc[v], std::move(t.text), std::move(t.off), std::move(t.style), std::min<i64>(at, static_cast<i64>(ui.rows[v].size())), 0);
        }
    }
    std::set<ChipWord> want;
    for (const View v : open)
        if (panels_.on_show(ui.doc[v]) && std::ranges::none_of(ui.uses[v], [](const ChipWord& w) { return w.pick >= 0; })) want.insert(ui.uses[v].begin(), ui.uses[v].end());
    debug_.board_regs_want(LiveFor::kUnits, spans_of(want));
}

// ---------------------------------------------------------------- rings by name

void ChipFeature::ring_add() {
    if (!debug_.board_regs().session) return status_.notify(kNoBoard, 1);
    facts_ready();
    // (The chip's own kinds first.)
    ChipUi& ui = *ui_;
    const std::vector<const ChipRule*> rules = ui.rules();
    ChipAsk ask;
    const std::vector<ChipPlan> plans = chip_plans(rules, ChipRule::kRing, *ui.facts, ui.reads, &ask);
    std::vector<size_t> which;
    std::vector<std::string> names;
    for (const bool fits : {true, false})
        for (size_t i = 0; i < rules.size(); ++i)
            if (rules[i]->kind == ChipRule::kRing && fits == std::ranges::any_of(plans, [&](const ChipPlan& p) { return p.rule == rules[i]; })) which.push_back(i), names.push_back(rules[i]->name);
    status_.choose("Its descriptors are", names, [this, which](int i) {
        if (i >= 0) ring_name(which[static_cast<size_t>(i)]);
    });
}

void ChipFeature::ring_name(size_t rule) {
    status_.ask("The ring's first descriptor (rx_ring, a pointer to it, or 0x20000400)", "", [this, rule](const std::string& typed) {
        ChipUi& ui = *ui_;
        const std::vector<const ChipRule*> rules = ui.rules();
        const std::string expr = std::string(str_trim(typed));
        if (expr.empty() || rule >= rules.size()) return;
        ui.rings.push_back({expr, rules[rule]->name, std::nullopt, {}, 0});
        ui.done[kRings] = false;
        status_.redraw();
    });
}

// Where a named ring starts, at this stop: what the expression points to,
// or where it is.
void ChipFeature::ring_find(size_t which) {
    ChipUi& ui = *ui_;
    ChipUi::Ring& r = ui.rings[which];
    if (std::exchange(r.stop, ui.stop) == ui.stop || !debug_.board_stopped()) return;
    const auto found = [this, stop = ui.stop, expr = r.expr](std::optional<u64> head, const std::string& why) {
        if (ui_->stop != stop) return;
        for (ChipUi::Ring& k : ui_->rings)
            if (k.expr == expr) k.head = head, k.why = why;
        ui_->anew();
        status_.redraw();
    };
    debug_.debugger_line("print/x " + r.expr, [this, found, expr = r.expr](bool, std::string said) {
        if (u64 v = 0; memsnap_number(said, &v)) return found(v, {});
        debug_.debugger_line("print/x &(" + expr + ")", [found, said](bool ok, std::string at) {
            u64 v = 0;
            if (memsnap_number(at, &v)) found(v, {});
            else found(std::nullopt, ok ? "it is at no address" : at);
        });
    });
}

bool ChipFeature::key(const SDL_KeyboardEvent& k) {
    ChipUi& ui = *ui_;
    const auto front = [&](View v) { return ui.doc[v] && panels_.tab_in_front(ui.doc[v]); };
    if ((!front(kInterrupts) && !front(kRings)) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    const View v = front(kInterrupts) ? kInterrupts : kRings;
    const i64 line = panels_.tab_cursor_line(ui.doc[v]);
    const std::pair<i64, i64> row = line >= 0 && static_cast<size_t>(line) < ui.rows[v].size() ? ui.rows[v][static_cast<size_t>(line)] : std::pair<i64, i64>{-1, 0};
    if (v == kInterrupts && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && row.first >= 0) {
        if (!ui.open.erase(row)) ui.open.insert(row);
    } else if (v == kInterrupts && k.key == SDLK_A) {
        ui.all_irqs = !ui.all_irqs;
    } else if (v == kRings && k.key == SDLK_A) {
        panels_.key_taken();
        ring_add();
        return true;
    } else if (v == kRings && k.key == SDLK_D && row.first >= 0 && static_cast<size_t>(row.first) < ui.rings.size()) {
        ui.rings.erase(ui.rings.begin() + row.first);
    } else {
        return false;
    }
    panels_.key_taken();
    ui.done[v] = false;
    status_.redraw();
    return true;
}

std::string ChipFeature::dump(const std::string& what) {
    const View v = what == "irqs" ? kInterrupts : what == "protection" ? kProtection : kRings;
    const u64 id = ui_->doc[v];
    if (!id || !panels_.tab_open(id)) return "no such tab";
    std::string s = panels_.tab_text(id);
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit
