#pragma once
// A line of a wave tab that a script, a model or a log answers
// (wavescript.hpp), kept up with the dump: what is to be asked of it as the
// dump is read, the answer taken, and the rows it makes. The wave tab
// (wavetabs.cpp) holds one for each such line and puts its rows in the
// dump; the app (appwavescript.cpp) runs what is asked, on a thread of its
// own or, for Lua, a piece at a time on the main one.
#include <atomic>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "wavedecode.hpp"
#include "wavemodel.hpp"
#include "wavescript.hpp"
#include "wavetabs.hpp"

namespace blit {

struct Wave;

// A question under way. Whoever answers puts the answer in, then sets
// `done`, and posts Wake::kWave; `stop` says nobody waits for it now.
struct WaveLineJob {
    WaveScriptAsk ask;
    // (A comparison with the run kept: the two runs, and what the kept one is called. Nothing is run: wave_run_compare, on a worker.)
    std::shared_ptr<Wave> wave, kept;
    std::string kept_name;
    WaveLinePlace place;
    bool by_hand = false;  // just typed: what it needs may be asked for (a folder trusted)
    std::stop_source stop;
    WaveScriptAnswer answer;
    std::atomic<bool> done{false};
};

struct WaveLineRow {
    WaveDecoded made;
    u8 colour = 0;  // (waveview.hpp's)
    u8 plot = 0;    // rows of a plot (0: as its values)
};

class WaveLineRun {
public:
    explicit WaveLineRun(std::string_view text);
    const WaveLine& line() const { return line_; }

    // What has to be asked, the dump being as it is now: null if nothing
    // has (rows() can be made at once), or with *why if it cannot be. Hold
    // the wave's lock shared.
    std::shared_ptr<WaveLineJob> ask(const Wave& w, std::string* why);
    void forget();  // (the script has changed: what it said before is not used again)
    // An answer taken (false: *why it failed).
    bool take(WaveScriptAnswer&& a, std::string* why);
    // The rows, always as many of them; *failed: the error (of the asking,
    // or put there: the answer is of no use), written in the first. Hold
    // the wave's lock.
    std::vector<WaveLineRow> rows(const Wave& w, std::string* failed);

    const char* scope() const;           // the scope its rows go in
    i64 beside(const Wave& w) const;     // the variable its rows are put under (-1: none, above all)
    const std::string& said() const { return said_; }        // what came of it, in words ("" nothing to say)
    const std::string& warning() const { return warning_; }  // (some values failed)
    // A model's, or the run's kept: the signal it is of, how its bits are read, and the model's lowest and highest.
    const WaveModelTaken* taken() const { return !taken_.out.empty() || (line_.kind == WaveLine::kRun && got_.compared) ? &taken_ : nullptr; }
    const WaveModelGot* got() const { return got_.compared ? &got_ : nullptr; }
    // A log's: its violations, and by lane where each is marked (`bit`: -1, all of it).
    struct Band {
        u64 from = 0, to = 0;
        i32 bit = -1;
    };
    const std::vector<TimingMark>& marks() const { return marks_; }
    const std::map<u32, std::vector<Band>>& bands() const { return bands_; }

private:
    std::string name() const;
    WaveLine line_;
    std::string why_, said_, warning_;
    // A translator's: every value it was asked, and those there are now.
    std::unordered_map<std::string, WaveSaid> known_;
    WaveValues values_;
    std::vector<std::string> asked_;
    // A model's, or the run's kept (which has no samples_: the answer is the two rows).
    WaveModelTaken taken_;
    WaveModelGot got_;
    std::vector<double> samples_;
    // A log's.
    std::shared_ptr<const std::vector<TimingViolation>> violations_;
    std::vector<TimingMark> marks_;
    std::map<u32, std::vector<Band>> bands_;
};

}  // namespace blit
