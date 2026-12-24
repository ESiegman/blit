// The documents scripts provide (blit.doc.provide): what lua://NAME/...
// opens, NAME the provider's.
//
// - Its tab is there at once, for reading, and its text comes when the
//   provider's load gives it: load, save and refresh are tasks that take a
//   slice of the frame at a time and may wait for a program or the network
//   (App::script_ask), so blit is never held up by one.
// - A provider with a `save` makes its documents ones to edit: they are
//   saved as a file is (Cmd+S, :w, Save all, on closing and quitting,
//   BufWritePre and the "save" pipe first), changed until the save has said
//   that it went well.
// - A refresh puts in only the lines that changed, so the cursor, the undo
//   history and the marks stay; it never takes the place of changes not
//   saved (:e! does).
// - They outlive their provider: its plugin unloaded, they stay as they
//   are; loaded again, those with nothing unsaved are refreshed. A session
//   brings them back, and one that nothing provides yet says so in its tab
//   until something does.
#include "appscriptdocs.hpp"

#include <algorithm>
#include <utility>

#include "doc.hpp"
#include "history.hpp"
#include "luavalues.hpp"
#include "syntax.hpp"

namespace blit {

namespace {

// A saved text's stamp, as a file's time of change is one: unsaved changes
// kept through a crash go back only on the text they were made to.
i64 text_stamp(std::string_view text) { return static_cast<i64>(history_hash(text) >> 2 | 1); }

}  // namespace

ScriptDocsFeature::ScriptDocsFeature(BufferAccess& docs, LayoutAccess& layout, ScriptAccess& scripts, SessionAccess& session, Status& status, Workspace& workspace)
    : docs_(docs), layout_(layout), scripts_(scripts), session_(session), status_(status), workspace_(workspace) {}

const ScriptUi::DocSource* ScriptDocsFeature::source(const std::string& name) {
    ScriptUi* s = scripts_.script_ui();
    if (!s || !s->L) return nullptr;
    const auto it = std::ranges::find(s->doc_sources, name, &ScriptUi::DocSource::name);
    return it == s->doc_sources.end() ? nullptr : &*it;
}

// What there is to provide documents, told from what there was.
std::array<u64, 3> ScriptDocsFeature::sources() {
    const ScriptUi* s = scripts_.script_ui();
    if (!s || !s->L) return {};
    return {reinterpret_cast<u64>(s->L), s->doc_sources.size(), s->doc_sources.empty() ? 0 : s->doc_sources.back().serial};
}

// ---------------------------------------------------------------- what is asked of it

bool ScriptDocsFeature::open(const std::string& address, std::string* why) {
    ScriptAddress a;
    if (!script_address_read(address, &a, why)) return false;
    return docs_.open_file(a.text());
}

void ScriptDocsFeature::opened(Doc& d) {
    One o;
    std::string why;
    if (!script_address_read(d.given, &o.at, &why)) return;
    (void)scripts_.script_ensure();
    of_[d.id] = std::move(o);
    due_ = true;
}

bool ScriptDocsFeature::refresh(u64 doc, bool drop_changes) {
    const auto it = of_.find(doc);
    if (it == of_.end()) return false;
    One& o = it->second;
    if (!o.loaded) o.source = 0;  // (it has none yet: asked for again)
    else if (o.want != kRefresh) o.want = kRefresh, o.drop = drop_changes;
    else o.drop = o.drop || drop_changes;
    due_ = true;
    return true;
}

void ScriptDocsFeature::refresh_front() {
    const Doc* d = docs_.front_doc();
    if (!d || !refresh(d->id, false)) status_.notify("The tab in front is not a document that a script provides (blit.doc.provide)", 1);
}

bool ScriptDocsFeature::save(Doc& d) {
    const auto it = of_.find(d.id);
    if (it == of_.end() || !it->second.loaded || d.read_only) return false;
    const ScriptUi::DocSource* s = source(it->second.at.name);
    if (!s || s->save == LUA_NOREF) {
        status_.notify(d.title + " cannot be saved: " + (s ? "what provides lua://" + it->second.at.name + "/ has no save now" : "nothing provides lua://" + it->second.at.name + "/ now"), 1);
        return false;
    }
    it->second.save = due_ = true;
    status_.redraw();
    return true;
}

bool ScriptDocsFeature::saving(u64 doc) const {
    const auto it = of_.find(doc);
    return it != of_.end() && (it->second.save || it->second.doing == kSave);
}

bool ScriptDocsFeature::saving_all(const Doc& d) const {
    const auto it = of_.find(d.id);
    return it != of_.end() && (it->second.save || (it->second.doing == kSave && it->second.rev == d.ed.revision()));
}

void ScriptDocsFeature::closed(u64 doc) {
    const auto it = of_.find(doc);
    if (it == of_.end()) return;
    if (it->second.run && it->second.doing != kSave) stops_.push_back(it->second.run), due_ = true;  // (a save goes on to its end)
    of_.erase(it);
}

// ---------------------------------------------------------------- closing and quitting

bool ScriptDocsFeature::hold_close(const Doc& d) {
    if (std::exchange(unheld_, 0) == d.id || !saving(d.id)) return false;
    status_.choose("Saving " + d.title + "\xE2\x80\xA6", {"Close without waiting"}, [this, doc = d.id](int) {
        hold_ = kHoldNone;
        Pane* in = nullptr;
        size_t at = 0;
        const Doc* now = docs_.find_doc(doc);
        if (!now || !layout_.tab_find(doc, &in, &at)) return;
        // (Changed only by what is being saved: it goes; what was typed since is asked about.)
        const bool force = saving_all(*now);
        unheld_ = doc;
        layout_.tab_close_at(in, at, force);
        unheld_ = 0;
    });
    hold_ = kHoldClose;  // (once the box is open: opening it closes the one before)
    hold_doc_ = d.id;
    return true;
}

bool ScriptDocsFeature::hold_quit(bool asked) {
    std::string name;
    size_t n = 0;
    for (const auto& [doc, o] : of_)
        if (saving(doc)) name = o.at.title(), ++n;
    if (!n) return false;
    status_.choose("Saving " + (n == 1 ? name : std::to_string(n) + " documents") + "\xE2\x80\xA6", {"Quit without waiting"}, [this](int) {
        hold_ = kHoldNone;
        session_.quit_now();
    });
    hold_ = asked ? kHoldQuit : kHoldQuitNow;
    return true;
}

// A save has ended: what waited for it goes on, or, if it went wrong, does not.
void ScriptDocsFeature::held(bool ok, u64 doc) {
    if (hold_ == kHoldNone || (hold_ == kHoldClose && hold_doc_ != doc)) return;
    const Hold was = hold_;
    if (!ok) {
        hold_ = kHoldNone;
        scripts_.find_drop_script();
        if (was != kHoldClose) session_.quit_called_off();
        return;
    }
    if (was != kHoldClose && std::ranges::any_of(of_, [&](const auto& x) { return saving(x.first); })) return;
    if (was == kHoldClose && saving(doc)) return;
    hold_ = kHoldNone;
    session_.saves_done(was != kHoldClose, was == kHoldQuit, doc);
}

// ---------------------------------------------------------------- asking

// Its text: what `kind`'s function gave, read where Lua has it.
void ScriptDocsFeature::read(const ScriptAnswer& a, Kind kind, Said* out) {
    out->run = a.id;
    out->how = a.how;
    out->why = a.why;
    out->trace = a.trace;
    if (a.how != ScriptAnswer::kDone) return;
    lua_State* L = a.L;
    const auto no = [&](std::string why) {
        out->how = ScriptAnswer::kFailed;
        out->why = std::move(why);
    };
    const int type = a.n > 0 ? lua_type(L, a.at) : LUA_TNIL;
    const std::string why = a.n > 1 && is_str(L, a.at + 1) ? std::string(str_at(L, a.at + 1)) : std::string();
    if (type == LUA_TBOOLEAN && !lua_toboolean(L, a.at)) return no(why.empty() ? "it gave false" : why);
    if (type == LUA_TNIL && !why.empty()) return no(why);
    if (kind == kSave) return;
    if (type == LUA_TNIL || type == LUA_TBOOLEAN) {
        out->nothing = true;
        if (kind == kLoad) no("its load gave no text");
        return;
    }
    const auto lines = [&](int t) {
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, t));
        for (lua_Integer i = 1; i <= n; ++i) {
            const int is = lua_rawgeti(L, t, i);
            if (i > 1) out->text += '\n';
            if (is == LUA_TSTRING || is == LUA_TNUMBER) out->text += str_at(L, -1);
            lua_pop(L, 1);
        }
    };
    if (type == LUA_TSTRING || type == LUA_TNUMBER) {
        lua_pushvalue(L, a.at);  // (a copy: a number is made text in place)
        out->text = std::string(str_at(L, -1));
        lua_pop(L, 1);
        return;
    }
    if (type != LUA_TTABLE) return no("it gave a " + std::string(luaL_typename(L, a.at)) + ", not text or a list of lines");
    const int text = field(L, a.at, "text");
    if (text == LUA_TSTRING) out->text = std::string(str_at(L, -1));
    lua_pop(L, 1);
    if (text != LUA_TSTRING) {
        if (field(L, a.at, "lines") == LUA_TTABLE) lines(lua_gettop(L));
        else lines(a.at);
        lua_pop(L, 1);
    }
    out->filetype = field_str(L, a.at, "filetype");
    out->name = field_str(L, a.at, "name");
    out->reading = field_bool(L, a.at, "readonly", false);
}

bool ScriptDocsFeature::begin(u64 id, One& o, Doc& d, const ScriptUi::DocSource& s, Kind kind) {
    const int fn = kind == kLoad ? s.load : kind == kSave ? s.save : s.refresh != LUA_NOREF ? s.refresh : s.load;
    const std::string text = kind == kLoad ? std::string() : d.ed.buf.text(0, d.ed.buf.size());
    o.doing = kind;
    o.over = kind == kRefresh && std::exchange(o.drop, false);
    o.rev = d.ed.revision();
    if (kind == kSave) o.point = d.ed.save_point(), o.stamp = text_stamp(text);
    status_.redraw();
    scripts_.script_ask(fn, [&](lua_State* L) {
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        lua_setfield(L, -2, "buf");
        lua_pushlstring(L, d.given.data(), d.given.size());
        lua_setfield(L, -2, "address");
        lua_pushlstring(L, o.at.name.data(), o.at.name.size());
        lua_setfield(L, -2, "name");
        lua_pushlstring(L, o.at.rest.data(), o.at.rest.size());
        lua_setfield(L, -2, "path");
        if (kind != kLoad) {
            lua_pushlstring(L, text.data(), text.size());
            lua_setfield(L, -2, "text");
        }
    }, &o.run, [this, id, kind](const ScriptAnswer& a) {
        Said x;
        x.doc = id;
        read(a, kind, &x);
        said_.push_back(std::move(x));
    });
    return o.run != 0;
}

void ScriptDocsFeature::tick() {
    if (hold_ != kHoldNone && !status_.find_open())  // (Esc in the box: neither closed nor quit)
        if (std::exchange(hold_, kHoldNone) != kHoldClose) session_.quit_called_off();
    take();
    ScriptUi* const s = scripts_.script_ui();
    if (const auto now = sources(); now != sources_) sources_ = now, due_ = true;  // (one came or went)
    if (!due_) return;
    if (s && s->L) {
        if (!scripts_.script_idle()) return;
        for (const u64 run : std::exchange(stops_, {})) scripts_.script_ask_stop(run);
    }
    due_ = false;
    std::vector<u64> ids;
    for (const auto& [doc, o] : of_) ids.push_back(doc);
    for (const u64 id : ids) {
        const auto it = of_.find(id);
        Doc* d = docs_.find_doc(id);
        if (it == of_.end() || !d) continue;
        One& o = it->second;
        const ScriptUi::DocSource* by = source(o.at.name);
        if (o.run) continue;  // (looked at again once that has ended)
        if (!by) {
            if (o.source || !o.said) lock(o, *d);
            o.source = 0;
            if (o.save) {
                o.save = false;
                status_.notify(d->title + " was not saved: nothing provides lua://" + o.at.name + "/ now", 1);
                held(false, id);
            }
            if (!o.loaded && !o.said) {
                o.said = true;
                fill(*d, "Nothing provides " + d->given + " yet: no plugin or init.lua has blit.doc.provide(\"" + o.at.name + "\", ...).\nIt is loaded once one has.");
            }
            o.want = kNothing;
            continue;
        }
        Kind kind = kNothing;
        if (by->serial != o.source) {  // (its provider, for the first time or again)
            o.source = by->serial;
            if (!o.loaded) kind = kLoad;
            else if (lock(o, *d); !d->ed.modified() && o.want == kNothing) o.want = kRefresh;
        }
        if (kind == kNothing && o.save) kind = kSave, o.save = false;
        else if (kind == kNothing && o.want == kRefresh && o.loaded) kind = kRefresh, o.want = kNothing;
        if (kind == kNothing) continue;
        if (!begin(id, o, *d, *by, kind)) return;
    }
    take();  // (one quick enough has answered already)
}

// ---------------------------------------------------------------- what came of it

void ScriptDocsFeature::fill(Doc& d, const std::string& text) {
    d.loading = d.read_only = true;
    docs_.reread_text(d.id, text);
}

// Whether it is one to edit, as its provider is now.
void ScriptDocsFeature::lock(const One& o, Doc& d) {
    const ScriptUi::DocSource* s = source(o.at.name);
    if (o.loaded) d.read_only = o.reading || !s ? d.read_only || o.reading : s->save == LUA_NOREF;
    status_.redraw();
}

// Its text, loaded or refreshed, put in its tab.
void ScriptDocsFeature::put(One& o, Doc& d, const Said& x) {
    if (!x.name.empty()) d.title = x.name;
    const ScriptUi::DocSource* s = source(o.at.name);
    const bool first = !o.loaded;
    // (The language: the one it says, its provider's, or its address's as a file's name.)
    if (std::string lang = !x.filetype.empty() ? x.filetype : s ? s->filetype : std::string(); first && d.lang.empty()) {
        if (lang.empty()) lang = Syntax::language_for(o.at.title(), std::string_view(x.text).substr(0, std::min<size_t>(x.text.find('\n'), 128)), workspace_.config().grammars);
        d.lang = lang;
    }
    o.loaded = true;
    o.reading = x.reading;
    if (first && !o.said) d.ed.open_bytes({}, x.text), d.ed.mark_saved();
    else docs_.reread_text(d.id, x.text);  // (or in place of what its tab said meanwhile)
    d.disk_stamp = text_stamp(x.text);
    if (first) docs_.doc_arrived(d.id);
    if (Doc* now = docs_.find_doc(d.id)) lock(o, *now);
}

void ScriptDocsFeature::take() {
    for (const Said& x : std::exchange(said_, {})) {
        const auto it = of_.find(x.doc);
        Doc* d = docs_.find_doc(x.doc);
        if (it == of_.end() || !d || it->second.run != x.run) continue;
        One& o = it->second;
        const Kind kind = std::exchange(o.doing, kNothing);
        o.run = 0;
        due_ = true;  // (what waited for it to end)
        status_.redraw();
        if (kind == kSave) {
            if (x.how == ScriptAnswer::kDone) {
                d->ed.mark_saved_at(o.point);
                d->disk_stamp = o.stamp;
                scripts_.script_fire_hook(kEvBufWritePost, x.doc, d->given, d->given);
            } else {
                status_.notify(d->title + " was not saved: " + (x.how == ScriptAnswer::kFailed ? x.why : "what provides it was unloaded"), 2, x.trace);
            }
            held(x.how == ScriptAnswer::kDone, x.doc);
            continue;
        }
        if (x.how == ScriptAnswer::kCancelled) {
            if (!o.loaded) o.source = 0;
            continue;
        }
        if (x.how == ScriptAnswer::kFailed) {
            if (o.loaded) {
                status_.notify(d->title + " was not refreshed: " + x.why, 2, x.trace);
                continue;
            }
            if (!x.trace.empty()) status_.notify(d->given + ": " + x.why, 2, x.trace);
            o.said = true;
            fill(*d, d->given + " could not be loaded: " + x.why + "\n\"Refresh the document a script provides\" (:e!) tries again.");
            continue;
        }
        if (x.nothing) continue;  // (a refresh with nothing new)
        if (o.loaded && !o.over && (d->ed.modified() || d->ed.revision() != o.rev)) {  // (never over what was typed)
            if (d->ed.modified()) status_.notify(d->title + " was not refreshed: it has changes that are not saved (:e! drops them)", 1);
            else o.want = kRefresh;  // (saved meanwhile: asked for again)
            continue;
        }
        put(o, *d, x);
    }
}

std::string ScriptDocsFeature::dump() {
    std::string out = "docs";
    for (const auto& [doc, o] : of_) {
        const Doc* d = docs_.find_doc(doc);
        if (!d) continue;
        out += " | " + d->given + " " + d->title + (o.doing == kLoad ? " loading" : o.doing == kSave ? " saving" : o.doing == kRefresh ? " refreshing" : o.loaded ? " here" : " waiting") +
               (d->read_only ? " read-only" : "") + (d->ed.modified() ? " changed" : "") + " " + (d->lang.empty() ? "-" : d->lang);
    }
    return out;
}

}  // namespace blit
