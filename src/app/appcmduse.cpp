// Commands run, looked back on: how often each is and how ("Show the
// commands you use most", and what orders the command search and the menus:
// appactionrank.cpp), the
// answers their questions were given (Up and Down in the box), the last one
// run again, and what opened each thing on show ("Why did this open?"). The
// models are src/core's: commanduse.hpp, askhistory.hpp, openwhy.hpp; the
// counts and the answers are kept in blit's state.db (blitstate.hpp), on this
// machine alone.
//
// What is told here, by whom:
//   command_ran     each run of a command, however it came about (command_key,
//                   palette_run, on_key for the keys other files handle)
//   menu_picked     a right-click menu's item, or a fix, picked
//   command_input   a key or a click that is not the question box's: what
//                   opens from now on is no longer the last command's
//   command_asks    a question of blit's own put in the box
//   command_answered  what it was answered
//   open_see        what is on show now, against what was: whatever is new was
//                   opened by what is happening (or by an OpenScope's cause)
#include <algorithm>
#include <chrono>
#include <unordered_map>

#include "appcommands.hpp"
#include "applua.hpp"
#include "askhistory.hpp"
#include "blitstate.hpp"
#include "appplugins.hpp"
#include "commanduse.hpp"
#include "grammars.hpp"
#include "openwhy.hpp"
#include "perfhud.hpp"
#include "wake.hpp"

namespace blit {

struct App::CmdUse {
    // Kept (state.db), read when first wanted.
    bool loaded = false;
    CommandUses uses, items;  // (the commands; the menus' rows)
    AskHistory answers;

    // The last command run: what ran it, and when.
    struct Said {
        std::string title, key;
        RunBy by = RunBy::kKey;
        i64 at = 0;
    } said;
    int depth = 0;        // commands under way, one inside another
    bool asking = false;  // nothing pressed since but in the box: what opens is that command's

    // The one "Repeat the last command" runs, with what it was answered.
    struct Run {
        std::string title;
        std::vector<CommandAnswer> answers;
        bool careful = false;  // it asked for a confirmation, or wrote to hardware
    } last;
    bool owned = false;  // (asking, and the command is `last`)

    // The box's question.
    struct Box {
        u64 serial = 0;
        bool owned = false;
        std::string prompt, command;
        AskKeep keep = AskKeep::kKeep;
        bool walking = false;
        AskWalk walk;
    } box;

    // The find box's field whose earlier searches are being gone through ("": none).
    struct Found {
        std::string field;
        AskWalk walk;
    } found;

    // `last` being run again: the answers still to give.
    struct Replay {
        bool on = false, fill = false, careful = false;
        std::vector<CommandAnswer> answers;
        size_t at = 0;
        u64 serial = 0;  // the box seen to
        i64 until = 0;
    } replay;

    // What is happening now, and what is on show since when and why.
    OpenBy event = OpenBy::kStart;
    bool begun = false;
    std::string event_word;
    struct Seen {
        bool panel = false, right = false, dock = false, drawer = false;
        u32 panel_tab = 0;
        int right_tool = 0;
        std::string panel_script, right_script;
        u64 next_doc = 0;
    } seen;
    OpenCause panel, right, dock, drawer;
    std::unordered_map<u64, OpenCause> docs;
    size_t docs_most = 64;  // (more than that: those of the tabs closed since go)
};

namespace {
i64 wall_ms() { return static_cast<i64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }
constexpr size_t kAnswersMost = 20;
constexpr i64 kReplayMs = 120'000;  // (a question that comes later than that is asked)
// Whose Lua it is, in words.
std::string script_said(const char* source, const std::string& owner) {
    if (!owner.empty()) return ScriptUi::owner_said(owner);
    return source[0] == '@' ? std::string(source + 1) : std::string("Lua you ran");
}
constexpr int kInspector = -1;  // (the Inspector, on the right as the tool windows are: no tool of right_tool()'s)
constexpr const char* kWhyTab = "Why did this open?";
}  // namespace

App::CmdUse& App::cmd_use() {
    if (!cmd_use_) cmd_use_ = std::make_shared<CmdUse>();
    return *cmd_use_;
}

// The file the commands run lately were kept in before state.db was.
std::string App::command_uses_old_file(bool keeps) {
    if (const char* p = std::getenv("BLIT_RECENT_FILE"); p && *p) {
        const std::string recent = p;
        const size_t slash = recent.rfind('/');
        return (slash == std::string::npos ? std::string(".") : recent.substr(0, slash)) + "/commands";
    }
    return keeps ? grammar_dir() + "/commands" : std::string();
}

void App::command_uses_read() {
    CmdUse& u = cmd_use();
    if (std::exchange(u.loaded, true)) return;
    StateDb* db = blit_state();
    if (!db) return;
    command_uses_load(*db, [](const std::string& t) {
        for (const auto& [was, now] : commands_renamed())
            if (t == was) return std::string(now);
        return t;
    }, &u.uses);
    command_uses_load(*db, [](const std::string& t) { return t; }, &u.items, UseTable::kItems);
    ask_history_load(*db, &u.answers);
}

// ---------------------------------------------------------------- counted

void App::command_ran(std::string_view name, RunBy by) {
    perf::note_command(name);  // (the last commands, for a crash report: perfhud.hpp)
    CmdUse& u = cmd_use();
    if (u.depth > 0) return;  // (one that another runs is part of it)
    if (script_ && (script_->depth > 0 || script_->replaying)) by = RunBy::kScript;
    const std::string title(name);
    open_see();  // (what was open before it is not its doing)
    if (by != RunBy::kScript) {
        u.replay.on = false;
        u.said = {title, by == RunBy::kKey ? u.event_word : std::string(), by, wall_ms()};
        u.asking = true;
        u.owned = command_repeats(title);
        if (u.owned) u.last = {title, {}, false};
    }
    command_count(title, by);
}

void App::command_count(const std::string& title, RunBy by) {
    if (!cfg_.history_commands) return;
    command_uses_read();
    const i64 now = wall_ms();
    cmd_use().uses.note(title, by, now);
    if (blit_state()) state_run([title, by, now] {
        if (StateDb* db = blit_state()) (void)command_use_keep(*db, title, by, now);
    });
}

void App::command_depth(int by) {
    CmdUse& u = cmd_use();
    if (by < 0 && u.depth == 1) open_see();  // (what it opened)
    u.depth += by;
}

// An item of a right-click menu picked, or a fix (menu_places' key).
void App::menu_picked(const std::string& key) {
    if (!cfg_.history_commands) return;
    command_uses_read();
    const i64 now = wall_ms();
    cmd_use().items.note(key, RunBy::kMenu, now);
    if (blit_state()) state_run([key, now] {
        if (StateDb* db = blit_state()) (void)command_use_keep(*db, key, RunBy::kMenu, now, nullptr, UseTable::kItems);
    });
}

// The likeliest first: each command's place by its use and by `fit`
// (appactionrank.cpp).
std::vector<ActionPlace> App::places_by_use(const std::vector<ActionSeen>& seen, bool menu) {
    static const CommandUses kNone;
    if (cfg_.history_commands) command_uses_read();
    const CommandUses& uses = !cfg_.history_commands ? kNone : menu ? cmd_use().items : cmd_use().uses;
    return action_places(seen, uses, menu ? kCountsMenu : kCountsSearch);
}

void App::commands_used_tab() {
    command_uses_read();
    std::string text = command_use_report(cmd_use().uses, [this](const std::string& title) {
        return command_keys_all(title);
    }, wall_ms());
    if (!cfg_.history_commands) text += "\nThe counting is off (blit.opt.history.commands = false): these are from before.\n";
    text_tab("Commands used", text);
}

void App::command_uses_forget_all() {
    if (!confirm("Forget how often each command and menu item was picked, the answers kept for blit's questions, and what was looked for?", "Clear them")) return;
    CmdUse& u = cmd_use();
    u.loaded = true;
    u.uses.clear(), u.items.clear(), u.answers.clear();
    u.last = {};
    u.replay = {};
    if (blit_state()) state_run([] {
        if (StateDb* db = blit_state()) (void)command_uses_forget(*db), (void)ask_history_forget(*db);
    });
    notify("Forgotten: the command counts, the answers and the searches kept");
}

// ---------------------------------------------------------------- the answers

void App::command_asks(const std::string& prompt, AskKeep keep) {
    CmdUse& u = cmd_use();
    CmdUse::Box& b = u.box;
    ++b.serial;
    b.owned = u.owned;
    b.prompt = prompt;
    b.command = u.asking ? u.said.title : std::string();
    b.keep = keep;
    b.walking = false;
}

std::function<void()> App::command_answered(CommandAnswer a) {
    CmdUse& u = cmd_use();
    CmdUse::Box& b = u.box;
    const CmdUse::Box was = b;
    const std::string prompt = std::exchange(b.prompt, {});
    if (prompt.empty()) return [] {};
    a.prompt = ask_key(prompt);
    if (b.keep == AskKeep::kNever || ask_secret(a.text)) a.withheld = true;
    if (a.withheld) a.text.clear(), a.rows.clear();
    const bool line = a.mode == kFindInput && !a.withheld;
    bool kept = false;  // (not one it had already)
    if (line && cfg_.history_answers) {
        command_uses_read();
        kept = !std::ranges::contains(u.answers.list(prompt, b.command), a.text);
        if (u.answers.add(prompt, b.command, a.text) && blit_state()) state_run([row = AskAnswer{a.prompt, b.command, a.text}, now = wall_ms()] {
            if (StateDb* db = blit_state()) (void)ask_history_keep(*db, row, now);
        });
    }
    const std::string text = a.text, title = u.last.title;
    const size_t before = u.last.answers.size();
    const bool replayed = std::exchange(b.owned, false) && u.owned && before < kAnswersMost;
    if (replayed) u.last.answers.push_back(std::move(a));
    return [this, was, text, title, before, kept, replayed] {
        CmdUse& now = cmd_use();
        const u64 serial = now.box.serial;
        now.box = was;
        now.box.serial = serial;  // (the same question: one being repeated does not take it for the next)
        if (now.last.title != title) now.box.owned = false;  // (another command was run meanwhile)
        else if (replayed && now.last.answers.size() == before + 1) now.last.answers.pop_back();
        if (!kept) return;
        std::vector<AskAnswer> gone = now.answers.forget(was.prompt, was.command, text);
        if (blit_state()) state_run([gone = std::move(gone)] {
            if (StateDb* db = blit_state())
                for (const AskAnswer& x : gone) (void)ask_history_drop(*db, x);
        });
    };
}

// Up (by 1) and Down (-1) in a line being asked for: the answers it had.
bool App::command_answer_step(int by, const std::string& typed, std::string* out) {
    CmdUse& u = cmd_use();
    CmdUse::Box& b = u.box;
    if (b.prompt.empty() || b.keep == AskKeep::kNever || !cfg_.history_answers) return false;
    if (!std::exchange(b.walking, true)) {
        command_uses_read();
        std::vector<std::string> list = u.answers.list(b.prompt, b.command);
        if (!list.empty() && list.front() == typed) list.erase(list.begin());  // (it is there already)
        b.walk.start(std::move(list));
    }
    return b.walk.step(by, typed, out);
}

// What was looked for in a field of the find box (`field`: whose), kept as
// answers are, a short list for each; and those of before, one by one.
void App::find_kept(const char* field, const std::string& text) {
    if (!cfg_.history_answers) return;
    command_uses_read();
    if (!cmd_use().answers.add(field, {}, text, kFoundKept) || !blit_state()) return;
    state_run([row = AskAnswer{ask_key(field), {}, text}, now = wall_ms()] {
        if (StateDb* db = blit_state()) (void)ask_history_keep(*db, row, now, nullptr, kFoundKept);
    });
}

bool App::find_kept_any(const char* field) {
    if (!cfg_.history_answers) return false;
    command_uses_read();
    return !cmd_use().answers.list(field, {}).empty();
}

// (by: 1 an older one, -1 a newer; null: the box shut or opened, the next
// step starts from the latest.)
bool App::find_kept_step(const char* field, int by, const std::string& typed, std::string* out) {
    CmdUse::Found& f = cmd_use().found;
    if (!field) return f.field.clear(), false;
    if (!cfg_.history_answers) return false;
    if (f.field != field) {
        command_uses_read();
        f.field = field;
        f.walk.start(cmd_use().answers.list(field, {}));
    }
    return f.walk.step(by, typed, out);
}

bool App::answer_shown(const char* field, const std::string& typed) {
    const CmdUse& u = cmd_use();
    if (field) return u.found.field == field && u.found.walk.shown(typed);
    return !u.box.prompt.empty() && u.box.walking && u.box.walk.shown(typed);
}

void App::answer_forget(const char* field, std::string* typed) {
    if (!answer_shown(field, *typed)) return;
    CmdUse& u = cmd_use();
    std::vector<AskAnswer> gone = field ? u.answers.forget(field, {}, *typed) : u.answers.forget(u.box.prompt, u.box.command, *typed);
    *typed = (field ? u.found.walk : u.box.walk).forget();
    if (blit_state()) state_run([gone = std::move(gone)] {
        if (StateDb* db = blit_state())
            for (const AskAnswer& a : gone) (void)ask_history_drop(*db, a);
    });
}

// ---------------------------------------------------------------- again

// A key or a click outside the box: the last command is over.
void App::command_input(OpenBy by, const std::string& word) {
    CmdUse& u = cmd_use();
    u.event = by;
    u.event_word = word;
    if (find_open_) return;
    u.asking = u.owned = false;
    u.replay.on = false;
}

// The command under way asks to be sure, or writes to hardware: its
// questions are not answered for anyone when it is run again.
void App::command_is_careful() {
    CmdUse& u = cmd_use();
    if (u.owned) u.last.careful = true;
    u.replay.careful = true;
}

// "Repeat the last command" (fill: its questions shown, the answers in them).
void App::command_repeat(bool fill) {
    CmdUse& u = cmd_use();
    if (u.last.title.empty()) return notify("No command to repeat yet");
    const bool scripted = script_ && (script_->depth > 0 || script_->replaying);
    const CmdUse::Run was = u.last;
    u.replay = {};
    u.replay.on = true;
    u.replay.fill = fill;
    u.replay.careful = was.careful || scripted || command_careful(was.title);  // (a script's: a person presses Enter)
    u.replay.answers = was.answers;
    u.replay.serial = u.box.serial;
    u.replay.until = wall_ms() + kReplayMs;
    u.last.answers.clear();
    if (!scripted) u.said = {was.title, u.said.key, u.said.by, wall_ms()};
    u.asking = u.owned = true;
    command_count(was.title, scripted ? RunBy::kScript : RunBy::kButton);
    bool ran = false;
    for (const PaletteItem& it : palette_items(true))
        if (it.title == was.title) {
            palette_run(it.id);
            ran = true;
            break;
        }
    if (!ran && !command_by_title(was.title)) {
        u.replay.on = false;
        u.last = was;
        return notify("\"" + was.title + "\" is no command any more", 1);
    }
    command_replay();
}

// The question in the box answered as it was, if it is the one asked then;
// the next one when it comes (some come from a thread, later).
void App::command_replay() {
    if (!cmd_use_ || !cmd_use_->replay.on) return;
    CmdUse& u = *cmd_use_;
    CmdUse::Replay& r = u.replay;
    const AskedScope asked(user_asked_, true);  // (the command repeated was asked for: what it says is shown while presenting too)
    while (r.on && find_open_ && u.box.owned && u.box.serial != r.serial) {
        if (r.at >= r.answers.size() || wall_ms() > r.until) return void(r.on = false);
        const CommandAnswer a = r.answers[r.at];
        const u64 serial = u.box.serial;
        const bool careful = r.careful || command_careful(u.box.prompt);
        // (A list that may lose something: not even the row chosen.)
        const int got = find_replay(a, !r.fill && !careful ? 2 : careful && a.mode != kFindInput ? 0 : 1);
        if (got == kReplayWait) return;  // (its rows are still to come)
        if (got == kReplayOther) return void(r.on = false);
        r.serial = serial;
        ++r.at;
        dirty_ = true;
        if (got == kReplayShown) return;  // (Enter goes on, to the next question)
    }
}

// The box shut with nothing chosen: a command being repeated keeps the answers it had.
void App::command_box_shut() {
    if (!cmd_use_) return;
    CmdUse& u = *cmd_use_;
    if (u.box.prompt.empty()) return;
    u.box.prompt.clear();
    if (u.replay.on && u.box.owned) u.last.answers = u.replay.answers, u.replay.on = false;
    u.box.owned = false;
}

// ---------------------------------------------------------------- why it opened

// An event (its SDL user code) that brings news from a thread: what opens is that's.
void App::open_event(int code) {
    CmdUse& u = cmd_use();
    open_see();
    u.event = OpenBy::kWork;
    u.event_word.clear();
    if (code == static_cast<int>(Wake::kDebug)) u.event = OpenBy::kDebug, u.event_word = "the debugger stopped there, or showed what it had to say";
    else if (code == static_cast<int>(Wake::kMenu)) u.event = OpenBy::kClick;
    else if (code < 0) u.event_word = "the system gave blit a file (dropped on it, or opened with it)";
}

// An event is over: what opens now is a thread's doing, or a frame's.
void App::open_event_over() {
    open_see();
    CmdUse& u = cmd_use();
    u.event = OpenBy::kWork;
    u.event_word.clear();
}

void App::open_see(const OpenCause* given) {
    CmdUse& u = cmd_use();
    if (!side_ || !pane_) return;
    CmdUse::Seen now;
    now.panel = panel_is_open();
    now.right = right_tool() != 0 || lab_inspector_on();
    now.dock = dock_pane() != nullptr;
    now.drawer = drawer_pane() != nullptr;
    now.panel_tab = panel_tab();
    now.right_tool = lab_inspector_on() ? kInspector : right_tool();
    now.next_doc = next_doc_id_;
    CmdUse::Seen& was = u.seen;
    const bool panel = now.panel && (!was.panel || now.panel_tab != was.panel_tab || panel_script_id_ != was.panel_script);
    const bool right = now.right && (!was.right || now.right_tool != was.right_tool || right_script_id_ != was.right_script);
    const bool dock = now.dock && !was.dock, drawer = now.drawer && !was.drawer, docs = now.next_doc != was.next_doc;
    if (panel || right || dock || drawer || docs) {
        OpenCause c;
        if (!std::exchange(u.begun, true)) {  // (the first look: the window as it came up)
            c.by = OpenBy::kStart;
        } else if (given) {
            c = *given;
        } else if (script_ && script_->depth > 0) {
            c.by = OpenBy::kScript, c.what = "a script";
            lua_Debug ar;
            for (int level = 0; lua_getstack(script_->L, level, &ar); ++level) {
                lua_getinfo(script_->L, "S", &ar);
                if (level == 0 || ar.what[0] != 'C') c.what = script_said("=", {});
                if (ar.source && ar.source[0] == '@') {
                    c.what = script_said(ar.source, ScriptUi::is_setup(script_->setup_now) ? script_->setup_now : script_->owner_of_source(ar.source));
                    break;
                }
            }
        } else if (u.asking && !u.said.title.empty()) {
            c.by = u.event == OpenBy::kKey || u.event == OpenBy::kClick ? OpenBy::kCommand : u.event == OpenBy::kDebug ? OpenBy::kDebug : OpenBy::kAfter;
            if (u.depth > 0) c.by = OpenBy::kCommand;
            c.what = c.by == OpenBy::kDebug ? u.event_word : u.said.title;
            c.key = c.by == OpenBy::kCommand ? u.said.key : std::string();
            if (c.key.empty() && c.by == OpenBy::kCommand)
                c.how = u.said.by == RunBy::kSearch ? "from the command search" : u.said.by == RunBy::kMenu ? "from the command menu" : u.said.by == RunBy::kButton ? "from the menu bar or a button" : "";
        } else {
            c.by = u.event;
            if (c.by == OpenBy::kKey) c.key = u.event_word;
            else c.what = u.event_word.empty() ? std::string("something blit was doing in the background was ready") : u.event_word;
        }
        c.at = wall_ms();
        if (panel) u.panel = c;
        if (right) u.right = c;
        if (dock) u.dock = c;
        if (drawer) u.drawer = c;
        if (u.docs.size() > u.docs_most) {
            std::erase_if(u.docs, [this](const auto& d) { return !find_doc(d.first); });
            u.docs_most = 64 + 2 * u.docs.size();
        }
        for (u64 id = std::max(was.next_doc, now.next_doc > 1000 ? now.next_doc - 1000 : 0); id < now.next_doc; ++id) u.docs[id] = c;
    }
    if (panel_script_id_ != was.panel_script) now.panel_script = panel_script_id_;
    else now.panel_script = std::move(was.panel_script);
    if (right_script_id_ != was.right_script) now.right_script = right_script_id_;
    else now.right_script = std::move(was.right_script);
    was = std::move(now);
}

// A script's call is over (the function called still at `fn` on its stack).
void App::open_script(int fn, const char* what) {
    lua_State* L = script_->L;
    lua_Debug ar;
    OpenCause c;
    c.by = OpenBy::kScript;
    c.what = "a script";
    lua_pushvalue(L, fn);
    if (lua_isfunction(L, -1)) {
        lua_getinfo(L, ">S", &ar);
        if (ar.source) c.what = script_said(ar.source, script_->owner_of_source(ar.source));
    } else {
        lua_pop(L, 1);
    }
    if (what) c.how = what;
    open_see(&c);
}

App::OpenScope::OpenScope(App& a, OpenBy by, std::string what, std::string setting) : app(a), cause(std::make_unique<OpenCause>()) {
    a.open_see();
    cause->by = by, cause->what = std::move(what), cause->setting = std::move(setting);
}
App::OpenScope::~OpenScope() { app.open_see(cause.get()); }

// "Why did this open?": what has the keyboard first, then the rest on show.
std::string App::open_why_text() {
    open_see();
    CmdUse& u = cmd_use();
    const i64 now = wall_ms();
    std::vector<std::string> lines;
    const bool in_panel = panel_has_keyboard(), in_right = right_has_keyboard();
    auto add = [&](bool first, std::string s) { lines.insert(first ? lines.begin() : lines.end(), std::move(s)); };
    if (pane_ && pane_->doc && pane_->doc->title != kWhyTab) {
        const Doc& d = *pane_->doc;
        const auto it = u.docs.find(d.id);
        const std::string name = !d.title.empty() ? d.title : d.ed.path.empty() ? "Untitled" : base_name(d.ed.path);
        add(false, open_why("The tab \"" + name + "\"", it == u.docs.end() ? OpenCause() : it->second, now));
    }
    if (panel_is_open()) {
        std::string tab = panel_tab_name(panel_tab());
        if (tab.empty()) tab = plugins().script_panel_title(panel_script_id_);
        add(in_panel, open_why("The side panel's " + tab + " tab", u.panel, now));
    }
    if (right_tool() || lab_inspector_on()) {
        const int t = right_tool();
        std::string name = lab_inspector_on() ? "Inspector" : t == kRightOutline ? "Outline" : t == kRightHistory ? "History" : t == kRightMessages ? "Messages" : plugins().script_panel_title(right_script_id_);
        add(in_right, open_why("The " + name + " tool window on the right", u.right, now));
    }
    if (dock_pane()) add(false, open_why("The panel along the bottom", u.dock, now));
    if (const Pane* p = drawer_pane()) add(p == pane_, open_why("The drawer", u.drawer, now));
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) out += (i == 1 ? "\nAlso on show:\n\n" : "") + lines[i] + "\n";
    return out.empty() ? "Nothing is open.\n" : out;
}

void App::open_why_tab() { text_tab(kWhyTab, open_why_text()); }

BLIT_COMMANDS(Again, 105) {
    cmds.own("Repeat the last command", {key(SDLK_APOSTROPHE, kP)}, [this] { command_repeat(false); });
    cmds.own("Repeat the last command, asking again", {key(SDLK_APOSTROPHE, kP | kS)}, [this] { command_repeat(true); });
    cmds.own("Show the commands you use most", {}, [this] { commands_used_tab(); });
    cmds.own("Forget the command counts and answers", {}, [this] { command_uses_forget_all(); });
    cmds.own("Why did this open?", {}, [this] { open_why_tab(); });
}

}  // namespace blit
