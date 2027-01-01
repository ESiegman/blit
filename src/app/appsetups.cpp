// The Lua files in effect for a time (setups, scriptsetup.hpp), each run, run
// again and taken out as one: this machine's own, the user's for the machine
// the working folder is on, a project's .blit/init.lua and .blit/local.lua;
// and a temporary session. All a setup made goes with it (PluginsFeature::plugin_teardown),
// what it covered is there again, and so are the tables of Lua its file
// changed. A file that fails as it is run again gives way to what it was
// (ScriptUi::good). Nothing of a folder on another machine is run: what is
// set up there is the user's own machines/NAME.lua, kept beside init.lua.
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "appplugins.hpp"
#include "applibrary.hpp"
#include "applua.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "luaapi.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "trust.hpp"

namespace blit {

namespace {

using Setup = ScriptUi::Setup;

// A machine's name as its file is named: "me@Lab.example.org:2222" and "lab"
// both lab's. "" for one that is no plain name.
std::string machine_plain(std::string name) {
    if (const size_t at = name.rfind('@'); at != std::string::npos) name.erase(0, at + 1);
    if (name.starts_with("docker:") || name.starts_with("slurm:")) std::ranges::replace(name, ':', '-');
    if (const size_t colon = name.find(':'); colon != std::string::npos && !name.starts_with('[')) name.resize(colon);
    for (const char c : name)
        if (!(std::isalnum(static_cast<u8>(c)) || c == '-' || c == '_' || c == '.')) return {};
    return name.starts_with('.') ? std::string() : str_lower(name);
}

// The newest of the files a setup's last whole run was made from, its own among them.
i64 setup_stamp(const ScriptUi& s, const Setup& x) {
    i64 best = x.path.empty() ? 0 : file_stamp(x.path);
    if (const auto had = s.good.find(x.name); had != s.good.end())
        for (const auto& [path, text] : had->second) best = std::max(best, file_stamp(path));
    return best;
}

// A call of blit.setup's own Lua (luaapi_setup.cpp) with `nargs` on the stack.
bool setup_lua(App& a, lua_State* L, const ScriptUi& s, const char* name, int nargs, int nres) {
    lua_rawgeti(L, LUA_REGISTRYINDEX, s.api);
    lua_getfield(L, -1, "setup");
    lua_getfield(L, -1, name);
    lua_replace(L, -3);
    lua_pop(L, 1);
    lua_insert(L, -1 - nargs);
    return ScriptApi::call(a, nargs, nres, name);
}

}  // namespace

bool ScriptApi::call(App& a, int nargs, int nres, const char* what) { return a.script_call(nargs, nres, what); }

// machines/NAME.lua beside init.lua, for a host as a path writes it ("":
// this machine): the one that is there whatever its letters' case, else
// the name it would have.
std::string ScriptApi::machine_file(App& a, const std::string& host) {
    std::string name = host;
    if (host.empty()) {
        char buf[256] = {};
        if (::gethostname(buf, sizeof buf - 1) != 0) return {};
        name = buf;
        name.resize(std::min(name.find('.'), name.size()));
    }
    name = machine_plain(name);
    if (name.empty()) return {};
    const std::string dir = parent_of(a.init_path_.empty() ? default_init_path() : a.init_path_) + "/machines";
    for (const FsEntry& e : fs_list(dir, FsLinks::kWorking))
        if (!e.dir && str_lower(e.name) == name + ".lua") return dir + "/" + e.name;
    return dir + "/" + name + ".lua";
}

// ---------------------------------------------------------------- in and out

// A setup put in effect: its file run, all it registers its own. One that
// fails after an earlier run was whole gives way to that (said). Whether the
// file itself ran to its end.
bool ScriptApi::setup_run(App& a, Setup::Kind kind, const std::string& path, std::string name) {
    if (!a.script_ensure()) return false;
    ScriptUi& s = *a.script_;
    lua_State* const L = s.L;
    const auto enter = [&] {
        Setup x;
        x.kind = kind, x.name = name, x.path = path;
        const int rank = x.rank();
        s.setups.insert(std::ranges::find_if(s.setups, [&](const Setup& o) { return o.rank() > rank; }), std::move(x));
    };
    const auto run = [&] {
        enter();
        s.setups_changed = true;
        const int top = lua_gettop(L);
        const bool before = setup_lua(a, L, s, "_before", 0, 1);
        ScriptUi::Texts texts;
        ScriptUi::Texts* const outer = std::exchange(s.reading, s.serving ? nullptr : &texts);
        const u32 fails = s.load_fails;
        const bool ok = a.script_file(path) && s.load_fails == fails;
        s.reading = outer;
        if (!a.script_ || s.L != L) return false;
        Setup* x = s.setup(name);
        if (before && setup_lua(a, L, s, "_after", 1, 1)) {
            if (x) x->undo = luaL_ref(L, LUA_REGISTRYINDEX);
        }
        lua_settop(L, top);
        if (ok && !s.serving) s.good[name] = std::move(texts);
        if (x) x->stamp = setup_stamp(s, *x);
        return ok;
    };
    if (run()) return true;
    const auto had = s.good.find(name);
    if (s.L != L || had == s.good.end() || s.serving) return false;
    const i64 stamp = setup_stamp(s, Setup{.kind = kind, .name = name, .path = path, .settings = {}, .profiles = {}, .on_leave = {}});
    setup_leave(a, name);
    const ScriptUi::Texts texts = had->second;
    s.serving = &texts;
    run();
    s.serving = nullptr;
    if (Setup* x = s.setup(name)) x->stamp = stamp;
    a.notify(name + ": what it had set up stays, as it was before this change", kWarn);
    return false;
}

// Taken out: its on_leave functions, the plugins it loaded, all it made, and
// what its file changed of Lua's tables (a module it required is required
// afresh), the latest first.
void ScriptApi::setup_leave(App& a, const std::string& called) {
    if (!a.script_ || !a.script_->L) return;
    ScriptUi& s = *a.script_;
    lua_State* const L = s.L;
    const std::string name = called;  // (a copy: it may be the setup's own, which goes)
    Setup* x = s.setup(name);
    if (!x) return;
    for (int fn : std::exchange(x->on_leave, {})) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
        a.script_call(0, 0, (name + ": on_leave").c_str());
        if (!a.script_ || s.L != L) return;
        luaL_unref(L, LUA_REGISTRYINDEX, fn);
    }
    std::vector<std::string> plugins;
    for (const ScriptUi::PluginInfo& p : s.plugins)
        if (p.by == name) plugins.push_back(p.name);
    for (const std::string& p : plugins) {
        if (const ScriptUi::PluginInfo* i = s.plugin(p); i && i->loaded) a.plugins().plugin_stop(p);
        if (!a.script_ || s.L != L) return;
        std::erase_if(s.plugins, [&](const ScriptUi::PluginInfo& i) { return i.name == p; });
    }
    a.plugins().plugin_teardown(name);
    if (!a.script_ || s.L != L) return;
    x = s.setup(name);
    if (!x) return;
    if (int undo = std::exchange(x->undo, LUA_NOREF); undo != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, undo);
        setup_lua(a, L, s, "_undo", 1, 0);
        luaL_unref(L, LUA_REGISTRYINDEX, undo);
    }
    std::erase_if(s.setups, [&](const Setup& o) { return o.name == name; });
    // (Functions of others' it gave blit are no longer its own. Those of its
    // files still are, should anyone keep one and call it: setups_tick.)
    if (s.setup_fns != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, s.setup_fns);
        for (lua_pushnil(L); lua_next(L, -2);) {
            const bool its = lua_type(L, -1) == LUA_TSTRING && lua_tostring(L, -1) == name;
            lua_pop(L, 1);
            if (!its) continue;
            lua_pushvalue(L, -1);
            lua_pushnil(L);
            lua_rawset(L, -4);  // (nil for a key that is there: allowed while it is gone through)
        }
        lua_pop(L, 1);
    }
    s.strays.erase(name);
    s.setups_changed = true;
}

// What came or went of settings, profiles and blit.keys put into effect.
void ScriptApi::setups_apply(App& a) {
    if (!a.script_) return;
    ScriptUi& s = *a.script_;
    s.setups_changed = false;
    if (a.commands_) {
        a.command_keys_reset();
        std::ranges::stable_sort(s.command_asks, {}, [&](const CommandAsk& c) { return s.rank(c.owner); });
        for (CommandAsk& c : s.command_asks)
            if (c.how == "blit.keys") a.command_keys_set(c.title, c.chords.empty() ? nullptr : &c.chords);  // (one that was wrong said so as it was asked)
    }
    a.apply_config(make_config(a.all_settings()));
    a.profiles_check();
    a.settings_relay();
    a.doc_library().sync();
    a.dirty_ = true;
}

// ---------------------------------------------------------------- the machine's, the folder's

void ScriptApi::setups_machine(App& a) {
    if (a.opt_.clean) return;
    const std::string file = machine_file(a, {});
    if (file.empty() || fs_kind(file) != 1) return;
    if (!a.script_ensure()) return;
    const std::string name = a.script_->chunk_name(file);
    if (!a.script_->setup(name)) setup_run(a, Setup::kMachine, file, name);
    a.script_->setups_changed = false;  // (the scripts starting: all is put into effect after)
}

// The folder's files that are to be in effect in `dir`, each with its kind.
static std::vector<std::pair<Setup::Kind, std::string>> folder_files(App& a, ScriptUi& s, const std::string& dir) {
    std::vector<std::pair<Setup::Kind, std::string>> out;
    if (dir.empty()) return out;
    if (std::string host, there; split_remote(dir, &host, &there)) {
        if (const std::string f = ScriptApi::machine_file(a, host); !f.empty() && fs_kind(f) == 1 && f != ScriptApi::machine_file(a, {})) out.push_back({Setup::kHost, f});
        return out;
    }
    for (const auto& [kind, name] : {std::pair{Setup::kProject, "/.blit/init.lua"}, std::pair{Setup::kPrivate, "/.blit/local.lua"}})
        if (fs_kind(dir + name) == 1) out.push_back({kind, dir + name});
    if (!out.empty() && !folder_scripts_ok(dir)) {  // (offered: App::trust_check; nor is what they were run again)
        for (const auto& [kind, path] : out) s.good.erase(s.chunk_name(path));
        out.clear();
    }
    return out;
}

static bool folders(const Setup& x) { return x.kind == Setup::kHost || x.of_folder(); }

// The working folder is `dir`: what the last one's files set up is taken out
// (the private one's first), then its own are run. Once no script runs.
void ScriptApi::setups_follow(App& a, const std::string& dir, bool again) {
    if (!a.script_) return;
    if (a.script_->depth > 0 || a.script_->held) {
        a.script_->follow = dir;
        return;
    }
    a.script_->setup_dir = dir;
    const std::vector<std::pair<Setup::Kind, std::string>> files = folder_files(a, *a.script_, dir);
    const std::string key = files.empty() || files[0].first == Setup::kHost ? std::string() : files[0].second;  // (what project_lua_ knows the folder's files by)
    std::vector<std::string> want, have;
    for (const auto& [kind, path] : files) want.push_back(path);
    for (const Setup& x : a.script_->setups)
        if (folders(x)) have.push_back(x.path);
    if (want == have && key == a.project_lua_ && !again) return;
    setups_folder_out(a);
    if (!a.script_) return;
    if (a.script_->setups_changed) setups_apply(a);
    a.project_lua_ = key;
    if (files.empty()) return;
    for (const auto& [kind, path] : files) {
        if (!a.script_ensure()) return;
        setup_run(a, kind, path, a.script_->chunk_name(path));
        if (kind == Setup::kPrivate) a.local_ignored_check(dir);
    }
    if (a.script_ && a.script_->setups_changed) setups_apply(a);
}

void ScriptApi::setups_folder_out(App& a) {
    while (a.script_ && a.script_->L) {
        const auto last = std::ranges::find_if(a.script_->setups.rbegin(), a.script_->setups.rend(), folders);
        if (last == a.script_->setups.rend()) return;
        const size_t had = a.script_->setups.size();
        setup_leave(a, last->name);
        if (a.script_ && a.script_->setups.size() == had) return;
    }
}

// ---------------------------------------------------------------- run again

// A machine's file again, or the folder's (both of a project's: the private
// one is run after the other). One that does not parse changes nothing.
void ScriptApi::setups_again(App& a, bool machine) {
    ScriptUi& s = *a.script_;
    std::vector<std::pair<std::string, std::string>> its;  // (name, path)
    for (const Setup& x : s.setups)
        if (x.kind != Setup::kSession && (x.kind == Setup::kMachine) == machine) its.push_back({x.name, x.path});
    for (const auto& [name, path] : its)
        if (s.good.contains(name))
            if (const std::string wrong = fs_kind(path) == 1 ? s.parse_wrong(path) : std::string(); !wrong.empty()) {
                for (Setup& x : s.setups)
                    if ((x.kind == Setup::kMachine) == machine) x.stamp = setup_stamp(s, x);
                a.notify(wrong, kError);
                return a.notify(name + " was not run: what it had set up stays", kWarn);
            }
    const u32 errors = s.errors;
    if (machine) {
        for (const auto& [name, path] : its) setup_leave(a, name);
        if (s.setups_changed) setups_apply(a);
        setups_machine(a);
        setups_apply(a);
    } else {
        setups_follow(a, std::string(s.setup_dir), true);
    }
    const bool now = a.script_ && std::ranges::any_of(a.script_->setups, [&](const Setup& x) { return machine ? x.kind == Setup::kMachine : folders(x); });
    if ((now || !its.empty()) && a.script_ && a.script_->errors == errors) a.notify("Settings applied");
}

// A file saved in blit: one a setup in effect was made from, or one that is
// to be in effect from now on (.blit/init.lua of the working folder, this
// machine's own). Another machine's: kept for when a folder there is opened.
bool ScriptApi::setups_saved(App& a, const std::string& path) {
    const std::string dir = parent_of(a.init_path_.empty() ? default_init_path() : a.init_path_);
    const bool machines = path.ends_with(".lua") && parent_of(path) == full_path(dir + "/machines");
    if (!a.script_) return false;
    ScriptUi& s = *a.script_;
    const std::string folder = s.setup_dir.empty() || is_remote(s.setup_dir) ? std::string() : full_path(s.setup_dir);
    bool machine = machines && path == full_path(machine_file(a, {})), its = !folder.empty() && (path == folder + "/.blit/init.lua" || path == folder + "/.blit/local.lua");
    if (machines && !machine)
        if (std::string host, there; split_remote(s.setup_dir, &host, &there)) its = path == full_path(machine_file(a, host));
    for (const Setup& x : s.setups)
        if (const auto had = s.good.find(x.name); had != s.good.end())
            for (const auto& [file, text] : had->second)
                if (full_path(file) == path) (x.kind == Setup::kMachine ? machine : its) = true;
    if (!machine && !its) return machines;
    if (s.depth > 0 || s.held) {
        s.setups_again.insert(path);
        return true;
    }
    if (machine) setups_again(a, true);
    if (its && a.script_) setups_again(a, false);
    return true;
}

// Theirs changed on disk while blit was in the background. A project's that
// is not as it was trusted waits, and what it had set up stays meanwhile.
void ScriptApi::setups_disk(App& a) {
    if (!a.script_ || !a.script_->L || a.script_->depth > 0 || a.script_->held) return;
    bool machine = false, folder = false;
    for (Setup& x : a.script_->setups) {
        const i64 now = setup_stamp(*a.script_, x);
        if (x.kind == Setup::kSession || now == x.stamp) continue;
        x.stamp = now;
        (x.kind == Setup::kMachine ? machine : folder) = true;
    }
    if (machine) setups_again(a, true);
    if (!folder || !a.script_) return;
    const std::string dir = a.script_->setup_dir;
    if (!is_remote(dir) && !folder_scripts_ok(dir)) return a.trust_check(dir, true);
    setups_again(a, false);
}

bool ScriptApi::setups_waiting(const ScriptUi& s) {
    return s.depth == 0 && !s.held && (s.follow || s.setups_changed || !s.strays.empty() || !s.setups_again.empty());
}

void ScriptApi::setups_tick(App& a) {
    ScriptUi& s = *a.script_;
    if (!setups_waiting(s)) return;
    // (A function of a setup that is gone, kept by a plugin, made something: out again.)
    for (const std::string& name : std::exchange(s.strays, {}))
        if (!s.setup(name) && s.L) a.plugins().plugin_teardown(name);
    if (!a.script_) return;
    if (s.follow) setups_follow(a, *std::exchange(s.follow, std::nullopt));
    if (!a.script_) return;
    for (const std::string& path : std::exchange(s.setups_again, {})) {
        if (path == ScriptUi::kSession) session_end(a);
        else setups_saved(a, path);
        if (!a.script_) return;
    }
    if (s.setups_changed) setups_apply(a);
}

// ---------------------------------------------------------------- a temporary session

// What is mapped, set and made from here on is the session's, over
// everything else, until it ends: nothing of it is kept.
void ScriptApi::session_start(App& a) {
    if (!a.script_ensure()) return;
    ScriptUi& s = *a.script_;
    if (s.session()) return a.notify("A temporary session is on already (\"End the temporary session\" takes it out)");
    Setup x;
    x.kind = Setup::kSession, x.name = ScriptUi::kSession;
    s.setups.push_back(std::move(x));
    ScriptUi::StatusItem it;
    it.id = ScriptUi::kSession;
    it.text = "Temporary session";
    lua_pushcfunction(s.L, [](lua_State* L) {
        ui(L).setups_again.insert(ScriptUi::kSession);
        return 0;
    });
    it.fn = luaL_ref(s.L, LUA_REGISTRYINDEX);
    setups::put(s.status_items, s.who(ScriptUi::kSession), std::move(it));
    ++s.status_gen;
    a.notify("A temporary session: what you map, set and make with : goes when it ends");
    a.dirty_ = true;
}

void ScriptApi::session_end(App& a) {
    if (!a.script_ || !a.script_->session()) return a.notify("No temporary session is on", kWarn);
    if (a.script_->depth > 0 || a.script_->held) {
        a.script_->setups_again.insert(ScriptUi::kSession);
        return;
    }
    setup_leave(a, ScriptUi::kSession);
    if (a.script_ && a.script_->setups_changed) setups_apply(a);
    a.notify("The temporary session has ended: all is as it was before it");
}

// ---------------------------------------------------------------- what each set up

// Each setup, the highest first, with what it made, and of each what it is
// over and what is over it: the one named there is in effect.
std::string ScriptApi::setups_said(App& a) {
    static constexpr const char* kKinds[] = {"this machine's own file", "your file for the machine this folder is on", "the project's file", "your private file for this project", "until you end it"};
    std::string out;
    if (!a.script_) return out;
    const ScriptUi& s = *a.script_;
    const auto whose = [&](const std::string& owner) { return ScriptUi::owner_said(owner) + "'s"; };
    const std::vector<const std::vector<ConfigSetting>*> layers = settings_layers(a);
    for (auto x = s.setups.rbegin(); x != s.setups.rend(); ++x) {
        out += (out.empty() ? "" : "\n") + x->name + " (" + kKinds[x->kind] + ")\n";
        std::string made;
        const auto line = [&](const std::string& what, const std::string& rest) { made += "  " + what + rest + "\n"; };
        // (The best of what it covers; what covers it.)
        const auto of = [&](const char* kind, const auto& list, const auto& named) {
            std::string its;
            for (const auto& i : list) {
                if (i.owner != x->name || named(i) == ScriptUi::kSession) continue;  // (not the status bar's word for the session itself)
                const std::string* over = nullptr;
                for (const auto& u : list.under)
                    if (u.item.same(i) && (!over || s.rank(u.item.owner) > s.rank(*over))) over = &u.item.owner;
                its += "    " + named(i) + (over ? ", over " + whose(*over) : std::string()) + "\n";
            }
            for (const auto& u : list.under)
                if (u.item.owner == x->name) its += "    " + named(u.item) + ", under " + whose(u.by) + "\n";
            if (!its.empty()) made += std::string("  ") + kind + "\n" + its;
        };
        std::string keys;
        const auto key = [&](const Keymaps::Map& m) {
            std::string modes;
            for (const auto& [bit, letter] : {std::pair{Keymaps::kNormal, "n"}, std::pair{Keymaps::kInsert, "i"}, std::pair{Keymaps::kVisual, "v"}, std::pair{Keymaps::kPending, "o"}, std::pair{Keymaps::kCommand, "c"}})
                if (m.modes & bit) modes += letter;
            return "    " + key_notation(m.lhs) + " (" + (m.context.empty() ? modes : m.context) + ")" + (m.desc.empty() ? m.keys.empty() ? std::string() : "  " + m.keys : "  " + m.desc);
        };
        const auto same = [](const Keymaps::Map& p, const Keymaps::Map& q) { return p.lhs == q.lhs && p.buf == q.buf && p.context == q.context && ((p.modes & q.modes) || !p.context.empty()); };
        for (const Keymaps::Map& m : s.maps.all()) {
            if (m.owner != x->name) continue;
            const std::string* over = nullptr;
            for (const Keymaps::Under& u : s.maps.covered())
                if (same(u.map, m) && (!over || s.rank(u.map.owner) > s.rank(*over))) over = &u.map.owner;
            keys += key(m) + (over ? ", over " + whose(*over) : std::string()) + "\n";
        }
        for (const Keymaps::Under& u : s.maps.covered())
            if (u.map.owner == x->name) keys += key(u.map) + ", under " + whose(u.by) + "\n";
        if (!keys.empty()) made += "  Mappings\n" + keys;
        std::string set;
        for (const ConfigSetting& c : x->settings) {
            set += "    " + c.key + " = " + c.value;
            bool above = false, past = false;
            std::string over;
            for (auto l = layers.rbegin(); l != layers.rend(); ++l) {
                if (*l == &x->settings) {
                    past = true;
                    continue;
                }
                const bool has = std::ranges::any_of(**l, [&](const ConfigSetting& o) { return o.key == c.key; });
                if (has && !past) above = true;
                if (has && past && over.empty())
                    for (const ConfigSetting& o : **l)
                        if (o.key == c.key) over = o.from;
            }
            set += (above ? ", under " + a.setting_from(c.key) : over.empty() ? std::string() : ", over " + over) + "\n";
        }
        if (!set.empty()) made += "  Settings\n" + set;
        for (const SettingsProfile& p : x->profiles) line("Profile ", p.name);
        for (const CommandAsk& c : s.command_asks)
            if (c.owner == x->name && c.how == "blit.keys") line("Keys of \"" + c.title + "\"", "");
        const auto name = [](const auto& i) { return i.name; };
        const auto id = [](const auto& i) { return i.id; };
        of("Commands", s.commands, name);
        of("Panels", s.panels, id);
        of("Toolbar buttons", s.toolbar, id);
        of("Status items", s.status_items, id);
        of("Command menu", s.menu_keys, [](const auto& m) { return m.keys; });
        of("Right-click menus", s.context_items, [](const auto& c) { return c.where + ": " + c.label; });
        of("Snippets", s.snippets, [](const auto& n) { return n.trigger; });
        of("Postfixes", s.postfixes, [](const auto& p) { return p.what.name; });
        of("Build systems", s.build_hooks, name);
        of("Build systems left out", s.build_hidden, name);
        of("Build output patterns", s.build_matchers, name);
        of("Test runners", s.test_runners, name);
        of("Test runners left out", s.test_hidden, name);
        of("Kinds of project", s.project_hooks, name);
        of("Kinds of project left out", s.project_hidden, name);
        of("Serial decoders", s.serial_decoders, name);
        of("Wave translators", s.wave_translators, name);
        of("Debugger views", s.debug_views, [](const auto& v) { return v.type; });
        of("Vivado messages", s.vivado_said, id);
        of("Documents", s.doc_sources, name);
        const auto count = [&](const char* what, const auto& list) {
            if (const auto n = std::ranges::count_if(list, [&](const auto& i) { return i.owner == x->name; })) line(what, ": " + std::to_string(n));
        };
        count("Event handlers", s.handlers);
        count("Timers", s.timers);
        count("Completion and hover sources", s.sources);
        count("Steps in pipes", s.pipe_steps);
        count("Mark sources", s.mark_sources);
        for (const ScriptUi::PluginInfo& p : s.plugins)
            if (p.by == x->name) line("Plugin ", p.name);
        out += made.empty() ? "  (nothing yet)\n" : made;
    }
    if (out.empty()) out = "Only init.lua and the plugins are in effect.\n";
    out += "\nThis machine's own file: " + tilde_path(machine_file(a, {})) + "\n";
    if (std::string host, there; split_remote(s.setup_dir, &host, &there))
        if (const std::string f = machine_file(a, host); !f.empty()) out += "For folders on " + host + ": " + tilde_path(f) + " (nothing of the folder's own is run)\n";
    return out;
}

// The file for the machine the working folder is on (this one's, for a
// folder here), made with a line on what it is.
void ScriptApi::machine_open(App& a) {
    std::string host, there;
    if (const std::string* root = a.panel_root(); root) split_remote(*root, &host, &there);
    const std::string file = machine_file(a, host);
    if (file.empty()) return a.notify((host.empty() ? std::string("This machine") : host) + " has no name a file could have", kWarn);
    std::string err;
    if (fs_kind(file) != 1 &&
        (!fs_mkdirs(parent_of(file), &err) ||
         !fs_write(file, host.empty() ? "-- For this machine alone. Run after init.lua, over it.\n-- blit.opt.font.size = 14\n"
                                      : "-- For folders on " + host + " alone: in effect while one is the working folder. It is run here, not there.\n-- blit.opt.editor.tab_width = 4\n", &err)))
        return a.notify("Could not make " + file + ": " + err, kError);
    a.open_path(file.c_str());
}

BLIT_COMMANDS(Setups, 1720) {
    cmds.own("Start a temporary session", {}, [this] { ScriptApi::session_start(*this); });
    cmds.own("End the temporary session", {}, [this] { ScriptApi::session_end(*this); });
    cmds.own("Show what each file set up", {}, [this] { text_tab("What each file set up", ScriptApi::setups_said(*this)); });
    cmds.own("Open this machine's own settings (machines/NAME.lua)", {}, [this] { ScriptApi::machine_open(*this); });
}

}  // namespace blit
