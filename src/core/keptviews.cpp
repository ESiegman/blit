// A tab as you left it (keptviews.hpp).
#include "keptviews.hpp"

#include <ctime>
#include <string_view>
#include <vector>

#include "blitstate.hpp"
#include "threadstart.hpp"

namespace blit {

namespace {

// (As they are in the table: never changed.)
std::string_view name_of(KeptTab kind) {
    switch (kind) {
        case KeptTab::kWaves: return "waves";
        case KeptTab::kTable: return "table";
        case KeptTab::kTrace: return "trace";
    }
    return "";
}

}  // namespace

KeptViews::KeptViews(KeptTab kind) : kind_(kind) {
    writer_ = jthread_start([this](std::stop_token stop) { run(stop); });
}

KeptViews::~KeptViews() {
    writer_.request_stop();
    cv_.notify_all();
    if (writer_.joinable()) writer_.join();
}

bool KeptViews::get(const std::string& file, const std::string& part, std::string* text, std::string* why) {
    text->clear();
    why->clear();
    {
        std::lock_guard l(mu_);
        if (const auto it = writes_.find({file, part}); it != writes_.end()) return *text = it->second.text, !text->empty();
    }
    StateDb* const db = blit_state();
    if (!db) return false;
    bool found = false;
    (void)db->query("SELECT view FROM tab_views WHERE kind = ? AND file = ? AND part = ?", {StateValue(name_of(kind_)), StateValue(file), StateValue(part)},
                    [&](const StateRow& r) {
                        *text = r[0].text(), found = true;
                        return false;
                    },
                    why);
    return found;
}

void KeptViews::put(const std::string& file, const std::string& part, std::string text) {
    {
        std::lock_guard l(mu_);
        writes_[{file, part}] = {std::move(text), ++turns_};
    }
    cv_.notify_all();
}

std::string KeptViews::trouble() {
    std::lock_guard l(mu_);
    if (told_ || trouble_.empty()) return {};
    told_ = true;
    return trouble_;
}

void KeptViews::run(std::stop_token stop) {
    std::time_t trimmed = 0;
    for (;;) {
        Key key;
        Write w;
        {
            std::unique_lock l(mu_);
            // (Asked to stop, it still writes what it was given.)
            cv_.wait(l, stop, [&] { return !writes_.empty(); });
            if (writes_.empty()) return;
            key = writes_.begin()->first, w = writes_.begin()->second;
        }
        std::string why;
        if (StateDb* const db = blit_state()) {  // (none kept: a run with no window)
            const std::time_t now = std::time(nullptr);
            const std::vector<StateValue> of{StateValue(name_of(kind_)), StateValue(key.first), StateValue(key.second)};
            if (w.text.empty()) {
                (void)db->exec("DELETE FROM tab_views WHERE kind = ? AND file = ? AND part = ?", of, &why);
            } else {
                std::vector<StateValue> all = of;
                all.emplace_back(w.text);
                all.emplace_back(static_cast<i64>(now));
                (void)db->exec("INSERT INTO tab_views(kind, file, part, view, at) VALUES (?, ?, ?, ?, ?)"
                               " ON CONFLICT(kind, file, part) DO UPDATE SET view = excluded.view, at = excluded.at",
                               all, &why);
            }
            if (now - trimmed >= 60) trimmed = now, db->trim();
        }
        std::lock_guard l(mu_);
        if (!why.empty() && trouble_.empty()) trouble_ = why;
        if (const auto it = writes_.find(key); it != writes_.end() && it->second.turn == w.turn) writes_.erase(it);  // (else a newer one came meanwhile)
    }
}

}  // namespace blit
