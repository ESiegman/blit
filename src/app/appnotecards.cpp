// The cards in the notes reviewed (appnotecards.hpp): read from the notes'
// index, and from the tabs of notes with changes not saved; the history from
// cards.log; and what comes next worked out again after every key.
#include "appnotecards.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <random>

#include "appmarkdown.hpp"
#include "appnotes.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "notemd.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"

namespace blit {

namespace {

constexpr const char* kLogStart = "# The reviews of the cards in these notes (docs/notes.md, \"Cards\"): when, which card (its id:), how it went.\n";

// The history as it is on disk ("": no review yet). False, and why: it is there and cannot be read.
bool log_read(const std::string& path, std::string* log, std::string* why) {
    log->clear();
    if (fs_kind(path) == 0 || fs_read_whole(path, log, why, 256u << 20, {})) return true;
    *why = std::string(kNoteCardsLog) + " could not be read: " + *why;
    return false;
}

}  // namespace

// (One history, in the first folder: how one does with the cards of a
// folder others have too is not theirs to read.)
std::string NoteCardsFeature::log_path() const { return notes_.folder() + "/" + kNoteCardsLog; }

void NoteCardsFeature::review() {
    if (!notes_.index()) return;
    if (tab_ && docs_.find_doc(tab_)) {
        docs_.show_doc(tab_);
    } else {
        tab_ = 0;
        ready_ = shown_ = false;
        card_.reset();
        done_.clear();
        more_ = 0;
    }
    show();
    read();
}

// The cards and their history read again, on a worker.
void NoteCardsFeature::read() {
    NotesIndex* const index = notes_.index();
    stamp_ = notes_.stamp();
    if (!index) return void(told_ = asked_);
    auto ask = [this, n = ++asked_, open = notes_.unsaved(), path = log_path(), folders = index->folders(), main = tasks_.main_queue().handle()](NotesAll* db) {
        std::vector<NoteCardIn> cards = db ? db->cards() : std::vector<NoteCardIn>();
        std::erase_if(cards, [&](const NoteCardIn& c) { return open.contains(c.path) || note_is_template(folders.inner(c.path)); });
        for (const auto& [note, text] : open)
            if (!note_is_template(folders.inner(note)))
                for (NoteCard& c : note_cards(text)) cards.push_back({note, std::move(c)});
        std::ranges::stable_sort(cards, {}, &NoteCardIn::path);
        note_cards_own(&cards);
        std::string log, wrong;
        log_read(path, &log, &wrong);
        main.post([this, n, cards = std::move(cards), log = std::move(log), wrong = std::move(wrong)]() mutable {
            if (n != asked_) return;  // (asked again since)
            told_ = n;
            loaded(std::move(cards), std::move(log), wrong);
        });
    };
    index->read([this, n = asked_, ask = std::move(ask), main = tasks_.main_queue().handle()] {
        main.post([this, n, ask] {
            if (n != asked_) return;
            if (NotesIndex* const ix = notes_.index()) ix->look_up(ask);
            else told_ = asked_;
        });
    });
}

void NoteCardsFeature::loaded(std::vector<NoteCardIn> cards, std::string log, const std::string& wrong) {
    const auto state_of = [&](const std::string& id) {
        const auto it = history_.cards.find(id);
        return it == history_.cards.end() ? CardState() : it->second.state;
    };
    const CardTime was = card_ ? state_of(card_->card.id).last : 0;
    cards_ = std::move(cards);
    history_ = card_history(log);
    wrong_ = wrong;
    ready_ = true;
    // The one asked stays, as its note says it now, unless it is gone or was graded in another window.
    const NoteCardIn* same = nullptr;
    if (card_) {
        const auto find = [&](auto fits) {
            if (same) return;
            for (const NoteCardIn& c : cards_)
                if (c.path == card_->path && fits(c.card) && (!same || std::abs(i64{c.card.line} - card_->card.line) < std::abs(i64{same->card.line} - card_->card.line))) same = &c;
        };
        if (const std::string& id = card_->card.id; !id.empty()) {
            if (const auto it = std::ranges::find_if(cards_, [&](const NoteCardIn& c) { return c.card.id == id; }); it != cards_.end()) same = &*it;
        } else {
            find([&](const NoteCard& c) { return c.id.empty() && c.question == card_->card.question && c.answer == card_->card.answer; });
            find([&](const NoteCard& c) { return c.id.empty() && c.question == card_->card.question; });
            find([&](const NoteCard& c) { return c.id.empty() && c.line == card_->card.line; });
        }
    }
    if (same && state_of(same->card.id).last == was) {
        card_ = *same;
        show();
    } else {
        choose();
    }
}

void NoteCardsFeature::choose(const std::string& id) {
    shown_ = false;
    card_.reset();
    day_ = card_day_of(card_now());
    if (const auto it = std::ranges::find_if(cards_, [&](const NoteCardIn& c) { return !id.empty() && c.card.id == id; }); it != cards_.end()) card_ = *it;
    else if (const CardDay day = card_day(cards_, history_, card_now(), static_cast<u32>(workspace_.config().notes_new_cards) + more_); day.card) card_ = cards_[*day.card];
    show();
}

void NoteCardsFeature::show() {
    const CardTime now = card_now();
    MdPage page;
    const CardDay day = card_day(cards_, history_, now, static_cast<u32>(workspace_.config().notes_new_cards) + more_);
    if (!wrong_.empty()) {
        page.text = "**The cards cannot be reviewed**\n\n" + wrong_ + "\n";
    } else if (!ready_) {
        page.text = "Reading\xE2\x80\xA6\n";
    } else if (!card_) {
        page.text = card_page_done(day, cards_.size(), static_cast<u32>(done_.size()), now);
    } else {
        page.path = notes_.whole(card_->path);
        const auto it = history_.cards.find(card_->card.id);
        CardPage p;
        p.note = notes_.folders().titled(card_->path);
        p.card = &card_->card;
        if (it != history_.cards.end()) p.state = it->second.state;
        p.now = std::max(now, p.state.last);
        p.due = day.due, p.fresh = day.fresh;
        p.shown = shown_;
        page.text = card_page(p);
    }
    page.key = [this](const SDL_KeyboardEvent& k) { return key(k); };
    page.frame = [this] { frame(); };
    tab_ = pages_.page(tab_, "Review", std::move(page));
}

// Read again when a note has changed, or the day; done for the day, the next is begun as it comes.
void NoteCardsFeature::frame() {
    if (ready_ && (stamp_ != notes_.stamp() || (!card_ && day_ != card_day_of(card_now())))) {
        day_ = card_day_of(card_now());
        read();
    }
}

bool NoteCardsFeature::key(const SDL_KeyboardEvent& k) {
    if (!ready_ || !wrong_.empty() || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER || k.key == SDLK_SPACE;
    // (By the key's place too: on some keyboards the digits are typed with Shift.)
    const int digit = k.key >= SDLK_1 && k.key <= SDLK_4 ? static_cast<int>(k.key - SDLK_1) + 1
                      : k.key >= SDLK_KP_1 && k.key <= SDLK_KP_4 ? static_cast<int>(k.key - SDLK_KP_1) + 1
                      : k.scancode >= SDL_SCANCODE_1 && k.scancode <= SDL_SCANCODE_4 ? static_cast<int>(k.scancode - SDL_SCANCODE_1) + 1 : 0;
    if (!enter && !digit && k.key != SDLK_U && k.key != SDLK_E && k.key != SDLK_N) return false;
    if (k.repeat) return true;  // (a key held down grades one card)
    if (k.key == SDLK_U) {
        back();
    } else if (k.key == SDLK_N) {
        if (card_) return false;
        more_ += std::max<u32>(static_cast<u32>(workspace_.config().notes_new_cards), 1);
        choose();
    } else if (!card_) {
        return false;
    } else if (k.key == SDLK_E) {
        docs_.open_at(notes_.whole(card_->path), card_->card.line, 0);
    } else if (!shown_) {
        if (!enter) return true;
        shown_ = true;
        show();
    } else {
        grade(enter ? CardGrade::kGood : static_cast<CardGrade>(digit));
    }
    return true;
}

void NoteCardsFeature::grade(CardGrade g) {
    // Its note as it is now: the card has to be there, and is given its id at its first review.
    std::string text;
    if (const std::string why = notes_.text_now(card_->path, &text); !why.empty()) return status_.notify(why, 2);
    const std::optional<NoteCard> there = note_card_find(text, card_->card);
    if (!there) {
        status_.notify("That card has changed in " + notes_.folders().shown(card_->path) + ": the cards are read again", 1);
        return read();
    }
    CardReview r{card_now(), card_->card.id, g};
    while (r.id.empty() || (card_->card.id.empty() && (history_.cards.contains(r.id) || std::ranges::any_of(cards_, [&](const NoteCardIn& c) { return c.card.id == r.id; })))) r.id = note_card_id(std::random_device{}() * 0x9E3779B97F4A7C15ull >> 16);
    if (there->id != r.id)
        if (const std::string why = notes_.change(card_->path, there->id_from, there->id_to, note_card_id_put(text, *there, r.id)); !why.empty()) return status_.notify(why, 2);
    for (NoteCardIn& c : cards_)
        if (c.path == card_->path && c.card.line == card_->card.line) c.card.id = r.id;
    card_->card.id = r.id;

    // (Two in one second are two reviews still.)
    if (const auto it = history_.cards.find(r.id); it != history_.cards.end()) r.at = std::max(r.at, it->second.state.last + 1);
    std::string log, why;
    if (!log_read(log_path(), &log, &why)) return status_.notify(why, 2);
    if (log.empty()) log = kLogStart;
    if (!log.ends_with('\n')) log += '\n';
    if (!fs_write(log_path(), log + card_review_line(r), &why)) return status_.notify(std::string(kNoteCardsLog) + " could not be written: " + why, 2);
    history_.add(r);
    done_.push_back(std::move(r));
    choose();
    read();
}

// The last grade taken back, and its card asked again.
void NoteCardsFeature::back() {
    if (done_.empty()) return status_.notify("No review to take back", 1);
    std::string log, why;
    if (!log_read(log_path(), &log, &why)) return status_.notify(why, 2);
    if (std::optional<std::string> without = card_log_without(log, done_.back())) {
        if (!fs_write(log_path(), *without, &why)) return status_.notify(std::string(kNoteCardsLog) + " could not be written: " + why, 2);
        log = std::move(*without);
    }
    const std::string id = done_.back().id;
    done_.pop_back();
    history_ = card_history(log);
    choose(id);
    read();
}

}  // namespace blit
