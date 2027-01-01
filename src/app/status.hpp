#pragma once
// Status: what the user is told and asked. The messages (a toast, one
// with a button, one kept in the list, an offer to install a tool), the
// box at the top's questions (a list to choose from, a line, a file or a
// folder, a yes or no) and the window drawn again.
// One of the narrow interfaces AppCore is made of (appcore.hpp): a
// feature that needs no more than these takes them, not the whole of
// AppCore. App lends it (App::Lent, appcore.cpp); calls are from the
// main thread.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "askanswer.hpp"
#include "askhistory.hpp"
#include "common.hpp"
#include "hwgate.hpp"

namespace blit {

struct ListPreview;  // (findbox.hpp)


class Status {
public:
    virtual ~Status() = default;

    // The user told: 0 information, 1 a warning, 2 an error (`detail`: more
    // of it, in the messages' log); a note of what is under way taken down
    // once it is done.
    virtual void notify(const std::string& text, int level = 0, const std::string& detail = {}) = 0;
    virtual void unnotify(const std::string& text) = 0;
    // Whether what is said from here until the event being handled is done
    // answers something the user did (true), or came by itself (false: held
    // while presenting, look.presentation_quiet). An event that is the
    // user's, and a job's result, know already (App::event_asked,
    // App::carry_asked): for an inbox that brings both. What it was, to
    // be put back.
    virtual bool answering(bool yes) = 0;
    // A message with a button, `act` called when it is pressed.
    virtual void notify_act(const std::string& text, int level, const std::string& action, std::function<void()> act) = 0;
    // The user offered to install a tool blit knows (install.hpp's key) on
    // a machine (host "": this one).
    virtual void install_offer(const std::string& key, const std::string& host) = 0;

    // One of `items` chosen by the user in the box at the top (`typed`: what
    // is typed there to start). Closed with none chosen, `chosen` is not
    // called: choose_dropped() is for what must know.
    virtual void choose(const std::string& prompt, std::vector<std::string> items, std::function<void(int)> chosen, const std::string& typed = {}) = 0;

    // The same, where several may be chosen: Tab marks each, and Enter gives
    // those marked, in their order, or with none marked the one it is on.
    virtual void choose_some(const std::string& prompt, std::vector<std::string> items, std::function<void(const std::vector<int>&)> chosen) = 0;

    // The list just opened by choose(): `dropped` is called if it goes with
    // nothing chosen (Esc, or another box in its place).
    virtual void choose_dropped(std::function<void()> dropped) = 0;
    // The list just opened by choose(): Enter where no item matches what
    // is typed gives the typed text to `typed`, which refuses it as ask()'s
    // answer does.
    virtual void choose_typed(AskTake typed) = 0;
    // A line typed by the user, a file or a folder picked, in the box at
    // the top, starting from `typed` (nothing called if it is closed).
    // `answered` checks what was typed as it takes it: where that will not
    // do it returns why (nothing done), and the box is there again with
    // what was typed, the reason under it. Never a notify() for that: the
    // user would type it all again (.github/ci/asks.py). A
    // line's answers are kept, for Up in the same question later and for
    // "Repeat the last command": keep says kNever for one that is, or may
    // have in it, a secret (a token, a key, a URL with one).
    virtual void ask(const std::string& prompt, const std::string& typed, AskTake answered, AskKeep keep = AskKeep::kKeep) = 0;
    // A secret typed by the user: hidden as it is typed, never kept with what is asked.
    virtual void ask_hidden(const std::string& prompt, AskTake answered) = 0;
    virtual void ask_file(const std::string& prompt, const std::string& start, AskTake picked) = 0;
    virtual void ask_folder(const std::string& prompt, const std::string& start, AskTake picked) = 0;

    // Called in an answer that a job has to check: what the job's end tells
    // why it will not do, for the same as returning it.
    virtual AskRefuse ask_again() = 0;
    // The same at once, for what an answer calls: with no answer being given, a message.
    void refuse(const std::string& why) { ask_again()(why); }

    // A yes or no asked of the user, and waited for (Return: `yes`, or `no`
    // where enter_yes is false).
    virtual bool confirm(const std::string& what, const char* yes, const char* no = "Cancel", bool enter_yes = true) = 0;

    // A list to choose from, at item `at`, `moved` called as each is passed
    // over (to show it), `chose` with the one chosen, `cancelled` if none.
    virtual void find_preview_item(const std::string& prompt, std::vector<std::string> items, size_t at, std::function<void(int)> moved, std::function<void(int)> chose, std::function<void()> cancelled) = 0;

    // That list with a preview beside its rows, and what it shows now (findbox.hpp).
    virtual void find_preview_own() = 0;
    virtual void find_preview_given(ListPreview p) = 0;

    // A muted word or two at the right of each row of the list just opened.
    virtual void find_notes(std::vector<std::string> notes) = 0;
    // Why each row of it is where it is, said under the list while the row is chosen.
    virtual void find_reasons(std::vector<std::string> why) = 0;

    // A line said under the list just opened by choose() or ask() (warning:
    // what went wrong, not a question).
    virtual void find_ask_footer(const std::string& question, bool warning = false) = 0;

    // A list to choose from whose rows change as the user types: `typed` told
    // each new text, find_set_items() bringing its rows, all shown, in their
    // order (InputAccess's find_live_items: only those with what is typed in
    // them); whether the box at the top is open.
    virtual void find_live_rows(const std::string& prompt, std::function<void(const std::string&)> typed, std::function<void(int)> chose) = 0;
    virtual void find_set_items(std::vector<std::string> items) = 0;
    virtual bool find_open() = 0;

    // The window drawn again: what a feature shows has changed.
    virtual void redraw() = 0;

    // A message kept in the messages' list (not shown as a toast).
    virtual void keep_message(const std::string& text, int level) = 0;

    // Whether the box at the top is asking a question (sudo's password).
    virtual bool asking() = 0;

    // Whether what is being done may write to a board, a chip, an
    // instrument or a bus (`what`: "flash the board", "send to the CAN
    // bus"): true when no script is doing it (the user's own key, command
    // or click), or the user armed hardware for scripts ("Arm hardware for
    // scripts") and it has not lapsed; otherwise false, and the user told
    // "A script tried to <what>: hardware is not armed for scripts", with a
    // button that arms it. Every entry point that writes to hardware asks
    // first and does nothing when the answer is false.
    virtual bool hardware_armed(const std::string& what) = 0;
    // Whether scripts may write to hardware, for what is done for one later
    // or on another thread: asked again right before the write.
    virtual std::shared_ptr<const HwGate> hardware_gate() = 0;
    // The gate for what is being done now, where that goes on for a while:
    // scripts' when one is doing it, else (the user is) one always open.
    virtual std::shared_ptr<const HwGate> hardware_gate_here() = 0;

    // A missing program offered in a message with Install on it (text: what it
    // says), or on the message that said it was missing already, if one did.
    virtual void install_toast(const std::string& text, const std::string& program, const std::string& host, std::function<void()> act) = 0;
};

}  // namespace blit
