#pragma once
// Cards in notes, to learn by being asked: a line "Q: ..." and the line
// "A: ..." after it, found in a note's text; the word that names one
// (id:k3f9ab), which blit writes in its line at its first review, so that
// its history follows it wherever it is moved and however it is reworded;
// the reviews themselves, a line each in cards.log in the notes folder; and
// which card comes next. Pure functions: cardschedule.hpp says when a card
// comes back, appnotecards.cpp shows them.
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cardschedule.hpp"
#include "common.hpp"

namespace blit {

struct Note;

struct NoteCard {
    std::string question, answer;  // Markdown, as written (without the list's indentation, if it is in one, and the id)
    std::string id;                // id:k3f9ab, "" none yet
    std::string heading;           // the heading it is under ("" none)
    u32 line = 0;                  // its Q:'s (from 0)
    u32 id_from = 0, id_to = 0;    // the bytes the id's word is at; none: both where it is to go
};
// The cards of a note's text (`note`: the same, read), in order. A question
// goes on to the first empty line that is not in a cell or in math on lines
// of its own, nor right above one; then its answer has to come, read the
// same way; a heading ends either.
std::vector<NoteCard> note_cards(std::string_view text, const Note& note);
std::vector<NoteCard> note_cards(std::string_view text);

// The card `was` in a text that may have changed since it was read: by its
// id, else by what it says, else by its question, or its answer, else the
// one at its line. None: it is not there any more.
std::optional<NoteCard> note_card_find(std::string_view text, const NoteCard& was);
// The change that gives it this id: the bytes [id_from, id_to) to put this in.
std::string note_card_id_put(std::string_view text, const NoteCard& card, std::string_view id);
// An id no card has yet, by a random number: six letters and digits.
std::string note_card_id(u64 random);

// ---------------------------------------------------------------- history

constexpr const char* kNoteCardsLog = "cards.log";  // (in the notes folder, at its top)

// One review: when (by the clock there and then), of which card, and how it went.
struct CardReview {
    CardTime at = 0;
    std::string id;
    CardGrade grade = CardGrade::kGood;
};
// Its line in the file: "2026-12-24 09:15:03 k3f9ab good\n".
std::string card_review_line(const CardReview& r);

// What the whole file says. It is only ever added to, so two machines'
// files put together, in any order, are both their histories. A line that
// is none of these is passed over.
struct CardHistory {
    struct Of {
        CardState state;
        CardTime first = 0;  // its first review
    };
    std::map<std::string, Of, std::less<>> cards;  // by id
    // (It has to be no earlier than the card's last: the file's are sorted first.)
    void add(const CardReview& r);
    u32 new_on(CardTime day) const;  // how many cards were first reviewed that day
};
std::vector<CardReview> card_reviews(std::string_view log);
CardHistory card_history(std::string_view log);
// The file without its last line that says this (a review taken back); none: no line does.
std::optional<std::string> card_log_without(std::string_view log, const CardReview& r);

// ---------------------------------------------------------------- review

struct NoteCardIn;  // (notesdb.hpp: a card and its note)

// Of cards with one id (one was copied, id and all), the first keeps it:
// the others are as if they had none, until they are given their own.
void note_cards_own(std::vector<NoteCardIn>* cards);

// How a day stands: what is left of it, and what comes after.
struct CardDay {
    u32 due = 0;        // to be reviewed today, those still being learned among them
    u32 fresh = 0;      // and those never reviewed, as many as the day has room for
    u32 waiting = 0;    // those there is no room for
    CardTime next = 0;  // the next day with cards due (0: none), and how many
    u32 then = 0;
    std::optional<size_t> card;  // the one to ask now (of the list; none: done for today)
};
// `room`: how many never reviewed before may be begun today, those begun
// already with them. First come those being learned whose time has come,
// then those due, the longest overdue first, then new ones in the order of
// the notes; then the rest of those being learned, though it is early.
CardDay card_day(const std::vector<NoteCardIn>& cards, const CardHistory& history, CardTime now, u32 room);

// The page that asks a card, in Markdown: its note, how many are left, the
// question and, once `shown`, the answer and when each grade would bring it back.
struct CardPage {
    std::string note;  // as it is called there
    const NoteCard* card = nullptr;
    CardState state;
    CardTime now = 0;
    u32 due = 0, fresh = 0;
    bool shown = false;
};
std::string card_page(const CardPage& p);
// The page with no card left: `all`, how many there are; `done`, how many reviews this sitting had.
std::string card_page_done(const CardDay& day, size_t all, u32 done, CardTime now);

}  // namespace blit
