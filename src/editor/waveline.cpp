#include "waveline.hpp"

#include <algorithm>
#include <map>
#include <utility>

#include "wave.hpp"
#include "wavecompare.hpp"

namespace blit {

namespace {

std::string_view leaf_of(std::string_view path, char at) { return path.substr(path.rfind(at) == std::string_view::npos ? 0 : path.rfind(at) + 1); }

std::string count_of(size_t n, std::string_view what) { return std::to_string(n) + " " + std::string(what) + (n == 1 ? "" : "s"); }

}  // namespace

WaveLineRun::WaveLineRun(std::string_view text) { wave_line_parse(text, &line_, &why_); }

const char* WaveLineRun::scope() const { return line_.kind == WaveLine::kTranslate ? "translated" : line_.kind == WaveLine::kModel ? "model" : line_.kind == WaveLine::kRun ? "compared" : "timing"; }

// A script's function, or its file's name with no folder and no extension;
// the signal's own name, for one compared with the run kept.
std::string WaveLineRun::name() const {
    if (line_.kind == WaveLine::kTiming) return "violations";
    if (line_.kind == WaveLine::kRun) return std::string(leaf_of(line_.get("out"), '.'));
    if (const std::string f = line_.function(); !f.empty()) return f;
    const std::string file = line_.file();
    const std::string_view leaf = leaf_of(file, '/');
    return std::string(leaf.substr(0, leaf.rfind('.')));
}

i64 WaveLineRun::beside(const Wave& w) const {
    std::vector<u32> vars;
    std::string why;
    if (line_.kind == WaveLine::kTiming || !wave_line_vars(w, line_, line_.kind == WaveLine::kTranslate ? "sig" : "out", &vars, &why) || vars.empty()) return -1;
    return vars.back();
}

void WaveLineRun::forget() {
    known_.clear();
    samples_.clear();
    violations_ = nullptr;
}

std::shared_ptr<WaveLineJob> WaveLineRun::ask(const Wave& w, std::string* why) {
    *why = why_;
    if (!why->empty()) return nullptr;
    auto job = std::make_shared<WaveLineJob>();
    WaveScriptAsk& a = job->ask;
    a.line = line_;
    const auto about = [&](std::string_view key) {
        std::vector<u32> vars;
        if (!wave_line_vars(w, line_, key, &vars, why)) return false;
        for (const u32 v : vars) a.signals.push_back({w.path(v), w.vars[v].width});
        return true;
    };
    switch (line_.kind) {
        case WaveLine::kTranslate: {
            std::vector<u32> vars;
            if (!about("sig") || !wave_line_vars(w, line_, "sig", &vars, why) || !wave_values(w, vars, &values_, why)) return nullptr;
            for (const std::string& k : values_.keys)
                if (!known_.contains(k)) a.keys.push_back(k);
            asked_ = a.keys;
            return a.keys.empty() ? nullptr : job;
        }
        case WaveLine::kModel:
            taken_ = {}, got_ = {};
            if (!about("in") || !wave_model_take(w, line_, &taken_, why)) return nullptr;
            a.inputs = taken_.inputs;
            a.whole = taken_.whole;
            a.format = taken_.format;
            a.width = w.vars[taken_.out_var].width;
            return job;
        case WaveLine::kTiming: return violations_ ? nullptr : job;
        case WaveLine::kRun: return about("out") ? job : nullptr;
    }
    return nullptr;
}

bool WaveLineRun::take(WaveScriptAnswer&& a, std::string* why) {
    warning_ = std::move(a.warning);
    if (!a.why.empty()) return *why = a.why, false;
    switch (line_.kind) {
        case WaveLine::kTranslate:
            for (size_t i = 0; i < asked_.size() && i < a.said.size(); ++i) known_[asked_[i]] = std::move(a.said[i]);
            break;
        case WaveLine::kModel: samples_ = std::move(a.samples); break;
        case WaveLine::kTiming: violations_ = std::move(a.violations); break;
        case WaveLine::kRun:
            if (a.compared) taken_ = std::move(a.compared->taken), got_ = std::move(a.compared->got);
            break;
    }
    return true;
}

std::vector<WaveLineRow> WaveLineRun::rows(const Wave& w, std::string* failed) {
    std::vector<WaveLineRow> out(line_.kind == WaveLine::kModel || line_.kind == WaveLine::kRun ? 2 : 1);
    out[0].made.name = name();
    std::string& why = *failed;
    said_.clear();
    marks_.clear();
    bands_.clear();
    switch (line_.kind) {
        case WaveLine::kTranslate: {
            // (Named for its signal: "riscv:ir".)
            std::string all = line_.get("sig");
            const std::string_view first = std::string_view(all).substr(0, all.find(','));
            out[0].made.name += ":" + std::string(leaf_of(first, '.'));
            out[0].colour = 4;
            if (!why.empty()) break;
            std::vector<const WaveSaid*> said;
            for (const std::string& k : values_.keys) {
                const auto it = known_.find(k);
                said.push_back(it == known_.end() ? nullptr : &it->second);
            }
            out[0].made.lane = wave_said_lane(values_, said);
            said_ = line_.what + " translated " + count_of(values_.keys.size(), "different value");
            break;
        }
        case WaveLine::kModel:
        case WaveLine::kRun:
            out[1].made.name = out[0].made.name + "_error";
            if (line_.kind == WaveLine::kRun) out[0].made.name += "_kept";
            out[0].colour = 5, out[1].colour = 1, out[1].plot = kWavePlotRows;
            if (line_.kind == WaveLine::kModel && why.empty() && !wave_model_compare(w, taken_, samples_, line_, &got_, &why)) got_ = {};
            if (!why.empty()) {
                if (line_.kind == WaveLine::kRun) taken_ = {}, got_ = {};
                out[1].made.lane = Lane(LaneKind::kReal, 64);
                break;
            }
            said_ = got_.said;
            out[0].made.lane = std::move(got_.model);
            out[1].made.lane = std::move(got_.error);
            break;
        case WaveLine::kTiming: {
            out[0].colour = 1;
            if (!why.empty() || !violations_) break;
            size_t missed = 0;
            marks_ = timing_marks(w, *violations_, &missed);
            Lane l(LaneKind::kText, 0);
            if (marks_.empty()) l.add_text(w.start, "");
            for (auto& [t, text] : timing_row(marks_)) l.add_text(t, text);
            out[0].made.lane = std::move(l);
            std::map<std::string_view, size_t> kinds;
            for (const TimingMark& m : marks_) {
                ++kinds[timing_kind_name(m.kind)];
                for (const TimingMark::On& on : m.on) bands_[w.vars[on.var].lane].push_back({m.from, m.to, on.bit});
            }
            const std::string log = line_.what == "run" ? std::string("the last run") : line_.what;
            if (violations_->empty()) said_ = "No timing violations in " + log;
            else {
                said_ = count_of(violations_->size(), "timing violation") + " in " + log;
                std::string each;
                for (const auto& [kind, n] : kinds) each += (each.empty() ? "" : ", ") + std::to_string(n) + " " + std::string(kind);
                if (!each.empty()) said_ += ": " + each;
                if (missed) said_ += marks_.empty() ? std::string("; none of them in this dump") : "; " + std::to_string(missed) + " more outside this dump";
            }
            break;
        }
    }
    if (!why.empty()) {
        Lane l(LaneKind::kText, 0);
        l.add_text(w.start, "! " + why);
        out[0].made.lane = std::move(l);
        said_ = why;
    }
    for (WaveLineRow& r : out) r.made.count = r.made.lane.size();
    return out;
}

}  // namespace blit
