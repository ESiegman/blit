// blit.hardware: boards, serial ports, instruments, meters, buses and USB
// power for scripts, and the hardware tests written with them (*.hw.lua).
// What a script calls is in Lua below (kHardwareLua), over the tasks of
// blit.async: it waits where it is written, and raises an error when what it
// asked for did not come about. What is here in C++ is what that lacks:
// what is asked of a board (HwScriptsFeature, apphwscripts.hpp), the devices
// held open (hwlink.hpp) and what comes from them read as frames, samples
// and answers. Nothing is written while hardware is not armed for scripts:
// asked where a script asks (which tells the user), and again by whatever
// does the writing, right before it.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

#include "apphwscripts.hpp"
#include "boardcmd.hpp"
#include "can.hpp"
#include "devicelist.hpp"
#include "fsio.hpp"
#include "hwlink.hpp"
#include "instrument.hpp"
#include "j1939.hpp"
#include "luabuffer.hpp"
#include "missing.hpp"
#include "ppk2.hpp"
#include "remote.hpp"
#include "supplyrails.hpp"
#include "trust.hpp"
#include "usbpower.hpp"
#include "wake.hpp"

namespace blit {

namespace {
struct HardwareLua;

// Something asked of a board, and what came of it.
struct HwAskLive final : ScriptLive {
    static constexpr const char* kWhat = "blit.hardware";
    struct Got {
        bool done = false, fresh = false;
        std::string why, json;
    };
    std::shared_ptr<Got> got = std::make_shared<Got>();
    bool news() override { return std::exchange(got->fresh, false); }
};

// A device held open, and what has come from it read.
struct HwLinkLive final : ScriptLive {
    static constexpr const char* kWhat = "blit.hardware.link";
    enum Kind : u8 { kPort, kInstrument, kBus, kMeter } kind = kPort;
    std::shared_ptr<HwLink> link;
    HwLink::Look look;  // (what has not been taken yet, joined)
    // kBus
    Dbc dbc;
    bool j1939 = false;
    std::string part;
    std::vector<CanFrame> frames;
    J1939Join join;  // (its messages of several frames, on a bus the DBC says is J1939's)
    // kMeter
    Ppk2Reader meter;
    bool begun = false;

    ~HwLinkLive() override {
        if (link) link->close();
    }
    static double clock() { return static_cast<double>(now_ns()) * 1e-9; }
    bool news() override {
        if (!link->news()) return false;
        HwLink::Look k = link->take();
        bool fresh = k.state != look.state || k.unsent != look.unsent || !k.refused.empty() || !k.answers.empty();
        if (kind == kMeter) {
            meter.feed(k.data, clock());
            k.data.clear();
            if (!begun && meter.begun()) begun = fresh = true;
            fresh = fresh || meter.done(clock());
        } else if (kind == kBus) {
            part += k.data;
            k.data.clear();
            size_t at = 0;
            for (size_t nl; (nl = part.find('\n', at)) != std::string::npos; at = nl + 1) {
                CanFrame f;
                if (!can_frame_read(std::string_view(part).substr(at, nl - at), &f)) continue;
                CanFrame whole;
                const bool joined = j1939 && join.feed(f, &whole);
                frames.push_back(std::move(f));
                if (joined) frames.push_back(std::move(whole));
                fresh = true;
            }
            part.erase(0, at);
            if (frames.size() > 200'000) frames.erase(frames.begin(), frames.begin() + 100'000);  // (nobody reads them)
        } else {
            fresh = fresh || !k.data.empty();
        }
        look.state = k.state, look.why = k.why, look.unsent = k.unsent;
        look.data += k.data;
        if (!k.refused.empty()) look.refused = k.refused;
        look.answers.insert(look.answers.end(), k.answers.begin(), k.answers.end());
        return fresh;
    }
};

}  // namespace

template <>
struct ScriptApi::Area<HardwareLua> : ScriptApi {
    // blit.hardware.armed(): whether scripts may write to boards and
    // instruments now ("Arm hardware for scripts"), and the seconds left.
    // Nothing here arms it: only the user can.
    static int armed(lua_State* L) {
        const u64 until = app(L).hw_gate_->until(), now = now_ns();
        const bool on = until > now;
        lua_pushboolean(L, on);
        lua_pushinteger(L, on ? static_cast<lua_Integer>((until - now) / 1'000'000'000) : 0);
        return 2;
    }

    // _must(what) -> whether it may be done (if not, the user has been told)
    static int must(lua_State* L) {
        lua_pushboolean(L, app(L).hardware_armed(std::string(str_at(L, 1))));
        return 1;
    }

    // ------------------------------------------------ what is asked of a board
    // _ask(kind, ..., fn) -> its number; fn() once there is an answer:
    // "boards"; "devices"; "symbol", board, name; "flash", board, force;
    // "action", board, id; "read", board, at, count, bits; "write", board,
    // at, values, bits
    static int ask(lua_State* L) {
        const std::string kind(str_at(L, 1)), board(str_at(L, 2));
        if (!live_room(L)) return fail("blit.hardware: too much is asked at once (%zu)", kMostLives);
        HwScriptsFeature& hw = app(L).hw_scripts();
        const bool writes = kind != "boards" && kind != "devices" && kind != "symbol";
        if (writes && !app(L).hardware_armed("use the board " + board)) return fail("hardware is not armed for scripts");
        i64 at = 0, count = 0, bits = 32;
        std::vector<u32> values;
        if (kind == "read" || kind == "write") {
            int_at(L, 3, &at);
            int_at(L, 5, &bits);
            if (kind == "read") int_at(L, 4, &count);
            else
                for (lua_Integer i = 1, n = static_cast<lua_Integer>(lua_rawlen(L, 4)); i <= n; ++i) {
                    i64 v = 0;
                    lua_rawgeti(L, 4, i);
                    int_at(L, -1, &v);
                    lua_pop(L, 1);
                    values.push_back(static_cast<u32>(v));
                }
        }
        auto live = std::make_unique<HwAskLive>();
        HwScriptsFeature::Answer done = [got = live->got](std::string why, std::string json) {
            got->done = got->fresh = true;
            got->why = std::move(why), got->json = std::move(json);
            post_wake(Wake::kScript);
        };
        const int n = live_add(L, std::move(live), lua_gettop(L), HwAskLive::kWhat);
        if (kind == "boards") hw.boards(std::move(done));
        else if (kind == "devices") hw.devices(std::move(done));
        else if (kind == "symbol") hw.symbol(board, std::string(str_at(L, 3)), std::move(done));
        else if (kind == "flash") hw.flash(board, lua_toboolean(L, 3), std::move(done));
        else if (kind == "action") hw.action(board, std::string(str_at(L, 3)), std::move(done));
        else if (kind == "read") hw.read(board, static_cast<u64>(at), static_cast<u32>(count), static_cast<int>(bits), std::move(done));
        else hw.write(board, static_cast<u64>(at), values, static_cast<int>(bits), std::move(done));
        return n;
    }

    // _answer(id) -> nothing yet; true and what it gave; or false and why
    static int answer(lua_State* L) {
        const HwAskLive* a = live_at<HwAskLive>(L, 1);
        if (!a || !a->got->done) return 0;
        lua_pushboolean(L, a->got->why.empty());
        if (!a->got->why.empty()) return lua_pushlstring(L, a->got->why.data(), a->got->why.size()), 2;
        json::Doc doc;
        if (a->got->json.empty() || !doc.parse(a->got->json)) return 1;
        push_json(L, doc.root());
        return 2;
    }

    // ------------------------------------------------ the devices held open
    // _open(spec, fn) -> its number, or nil and why; fn() when it has news.
    // spec: kind ("serial", "instrument", "can", "ppk2"), name; serial:
    // port, serial, baud; instrument: address; can: bus, dbc; ppk2: port,
    // source, mv, rate.
    static int open(lua_State* L) {
        if (!live_room(L)) return fail("blit.hardware: too many devices are open (%zu)", kMostLives);
        const std::string kind = field_str(L, 1, "kind");
        const auto no = [&](const std::string& why) {
            lua_pushnil(L);
            lua_pushlstring(L, why.data(), why.size());
            return 2;
        };
        auto live = std::make_unique<HwLinkLive>();
        HwLinkSpec spec;
        DeviceClaim claim;
        std::string why;
        spec.name = field_str(L, 1, "name");
        if (kind == "serial") {
            spec.kind = HwLinkSpec::kSerial;
            spec.port.path = field_str(L, 1, "port");
            if (spec.port.path.empty()) spec.port.serial = field_str(L, 1, "serial");
            if (spec.port.path.empty() && spec.port.serial.empty()) return no("no serial port is known for it");
            spec.config.baud = static_cast<u32>(field_int(L, 1, "baud", 115200));
            claim.part = DevicePart::kPort;
            claim.device.serial = field_str(L, 1, "serial");
            if (!spec.port.path.empty()) {
                claim.device.ports.push_back(spec.port.path);
                if (const std::string dev = serial_device(spec.port.path); dev != spec.port.path) claim.device.ports.push_back(dev);
            }
        } else if (kind == "instrument") {
            live->kind = HwLinkLive::kInstrument;
            spec.kind = HwLinkSpec::kInstrument;
            spec.address = scpi_address(field_str(L, 1, "address"), &why);
            if (spec.address.kind == ScpiAddress::kNone) return no(why);
            claim.device = scpi_device(spec.address);
            if (spec.address.kind == ScpiAddress::kSerial) claim.part = DevicePart::kPort;
        } else if (kind == "can") {
            live->kind = HwLinkLive::kBus;
            spec.kind = HwLinkSpec::kProgram;
            const std::string bus = field_str(L, 1, "bus");
            if (bus.empty() || bus.starts_with('-')) return no("no bus is said");
            if (std::string path = field_str(L, 1, "dbc"); !path.empty()) {
                if (!path.starts_with('/')) path = app(L).build_root() + "/" + path;
                std::string text;
                if (!fs_read(path, &text, 32u << 20)) return no("cannot read " + path);
                std::vector<std::string> errors, names;
                std::vector<CanNetwork> networks = can_networks(text, &errors);
                const std::string want = field_str(L, 1, "network");
                for (const CanNetwork& n : networks) names.push_back(n.name);
                const size_t i = want.empty() ? 0 : static_cast<size_t>(std::ranges::find(names, want) - names.begin());
                if (i >= networks.size() || (want.empty() && networks.size() > 1)) {
                    std::string all;
                    for (const std::string& n : names) all += (all.empty() ? "" : ", ") + n;
                    if (networks.empty()) return no(path + ": " + (errors.empty() ? std::string("it has no messages") : errors.front()));
                    return no(path + (want.empty() ? " has several buses: say which as network (" : " has no bus " + want + " (") + all + ")");
                }
                live->dbc = std::move(networks[i].dbc);
                if (live->dbc.messages.empty()) return no(path + (errors.empty() ? " has no messages" : ": " + errors.front()));
                live->j1939 = live->dbc.j1939 || std::ranges::any_of(live->dbc.messages, &DbcMessage::j1939);
            }
            spec.argv = can_watch_argv(bus);
            claim = can_bus_claim(bus);
        } else {
            live->kind = HwLinkLive::kMeter;
            spec.kind = HwLinkSpec::kProgram;
            Ppk2Ask ask;
            ask.port = field_str(L, 1, "port");
            ask.source = field_bool(L, 1, "source", false);
            ask.mv = static_cast<int>(field_int(L, 1, "mv", 3300));
            ask.rate = static_cast<int>(field_int(L, 1, "rate", 0));
            bool absent = false;
            if (!ppk2_command(ask, &spec.argv, &why, &absent)) {
                if (absent) missing_note("blit-ppk2:python", "");
                return no(why);
            }
            claim.device.kind = "ppk2";
            if (!ask.port.empty()) claim.device.ports.push_back(ask.port);
            claim.busy = "it is measuring the current";
        }
        claim.what = "a script's " + spec.name;
        live->link = app(L).hw_scripts().open(std::move(spec), std::move(claim), &why);
        if (!live->link) return no(why);
        return live_add(L, std::move(live), 2, HwLinkLive::kWhat);
    }

    // _take(id) -> "opening" | "open" | "closed", why, what has come, how much is not sent yet, what was not sent (and why)
    static int take(lua_State* L) {
        HwLinkLive* l = live_at<HwLinkLive>(L, 1);
        HwLink::Look k;
        if (l) {
            k = l->look;
            l->look.data.clear(), l->look.refused.clear();
        } else {
            k.state = HwLink::kClosed, k.why = "closed";
        }
        // (Open while it is lent to a flash; a meter once it measures.)
        const bool ready = l && l->kind == HwLinkLive::kMeter ? l->begun : k.state == HwLink::kOpen || k.state == HwLink::kLent;
        lua_pushstring(L, k.state == HwLink::kClosed ? "closed" : ready ? "open" : "opening");
        lua_pushlstring(L, k.why.data(), k.why.size());
        lua_pushlstring(L, k.data.data(), k.data.size());
        lua_pushinteger(L, static_cast<lua_Integer>(k.unsent));
        lua_pushlstring(L, k.refused.data(), k.refused.size());
        return 5;
    }

    // _settled(id): not lent to a flash, nor on its way back from one
    static int settled(lua_State* L) {
        const HwLinkLive* l = live_at<HwLinkLive>(L, 1);
        lua_pushboolean(L, !l || l->link->settled());
        return 1;
    }

    // _close(id): what was asked for, or held open, let go of
    static int close(lua_State* L) {
        if (HwLinkLive* l = live_at<HwLinkLive>(L, 1)) l->link->close();  // (now, not once the loop comes round)
        return live_stop(L);
    }

    static HwLink* link_at(lua_State* L) {
        const HwLinkLive* l = live_at<HwLinkLive>(L, 1);
        return l ? l->link.get() : nullptr;
    }
    // What waits to be done counts as not done from here on, before its thread has said so.
    static int asked(lua_State* L) {
        if (HwLinkLive* l = live_at<HwLinkLive>(L, 1)) ++l->look.unsent;
        return 0;
    }
    static int send(lua_State* L) {
        if (HwLink* l = link_at(L)) l->send(std::string(str_at(L, 2)));
        return asked(L);
    }
    static int lines(lua_State* L) {  // _lines(id, dtr, rts): true, false or nil (as it is)
        const auto at = [&](int i) { return lua_isnoneornil(L, i) ? -1 : lua_toboolean(L, i); };
        if (HwLink* l = link_at(L)) l->lines(at(2), at(3));
        return asked(L);
    }
    static int send_break(lua_State* L) {
        if (HwLink* l = link_at(L)) l->send_break();
        return asked(L);
    }

    // _scpi(id, command) -> whether it is a query; its answer is the next of _scpi_answers(id): {{ok, text}, ...}
    static int scpi(lua_State* L) {
        const std::string cmd(str_at(L, 2));
        const bool query = scpi_is_query(cmd);
        if (HwLink* l = link_at(L)) l->ask(cmd, query);
        lua_pushboolean(L, query);
        return 1;
    }
    static int scpi_answers(lua_State* L) {
        HwLinkLive* l = live_at<HwLinkLive>(L, 1);
        const std::vector<HwLink::Answer> all = l ? std::exchange(l->look.answers, {}) : std::vector<HwLink::Answer>();
        lua_createtable(L, static_cast<int>(all.size()), 0);
        for (size_t i = 0; i < all.size(); ++i) {
            lua_createtable(L, 2, 0);
            lua_pushboolean(L, all[i].ok);
            lua_rawseti(L, -2, 1);
            lua_pushlstring(L, all[i].text.data(), all[i].text.size());
            lua_rawseti(L, -2, 2);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    static int number(lua_State* L) {  // _number(text) -> the first number in it, or nil
        double v = 0;
        if (scpi_number(str_at(L, 1), &v)) lua_pushnumber(L, v);
        else lua_pushnil(L);
        return 1;
    }

    // _frames(id) -> the frames that have come: {{id =, extended =, data =, time =, name =, values = {...}}, ...}
    static int frames(lua_State* L) {
        HwLinkLive* l = live_at<HwLinkLive>(L, 1);
        const std::vector<CanFrame> all = l ? std::exchange(l->frames, {}) : std::vector<CanFrame>();
        lua_createtable(L, static_cast<int>(all.size()), 0);
        for (size_t i = 0; i < all.size(); ++i) {
            const CanFrame& f = all[i];
            lua_createtable(L, 0, 6);
            lua_pushinteger(L, f.id);
            lua_setfield(L, -2, "id");
            lua_pushboolean(L, f.extended);
            lua_setfield(L, -2, "extended");
            lua_pushlstring(L, f.data.data(), f.data.size());
            lua_setfield(L, -2, "data");
            lua_pushnumber(L, f.time);
            lua_setfield(L, -2, "time");
            if (const DbcMessage* m = l->dbc.find(f.id, f.extended)) {
                lua_pushlstring(L, m->name.data(), m->name.size());
                lua_setfield(L, -2, "name");
                lua_newtable(L);
                for (const CanValue& v : can_decode(*m, f.data, l->dbc.j1939)) {
                    if (v.none) continue;  // (J1939's "not available": it has none)
                    lua_pushnumber(L, v.value);
                    lua_setfield(L, -2, v.name.c_str());
                }
                lua_setfield(L, -2, "values");
            }
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    // _can_send(bus, "123#DEADBEEF") -> the command that sends it, or nil: it is no frame
    static int can_send(lua_State* L) {
        const std::vector<std::string> argv = can_send_argv(std::string(str_at(L, 1)), std::string(str_at(L, 2)));
        if (argv.empty()) return lua_pushnil(L), 1;
        push_list(L, argv);
        return 1;
    }

    // _window(id, on): what is measured kept from now on, or up to now
    static int window(lua_State* L) {
        if (HwLinkLive* l = live_at<HwLinkLive>(L, 1)) lua_toboolean(L, 2) ? l->meter.begin(HwLinkLive::clock()) : l->meter.end(HwLinkLive::clock());
        return 0;
    }
    // _measured(id) -> nil (not all of it has come), or {samples, seconds, mean, min, max, charge, time, current, cut}
    static int measured(lua_State* L) {
        HwLinkLive* l = live_at<HwLinkLive>(L, 1);
        if (!l || !l->meter.done(HwLinkLive::clock())) return lua_pushnil(L), 1;
        PowerWindow w = l->meter.take();
        if (!script::buf_room(L, ui(L), w.times.size() + w.currents.size())) return script::no_room("blit.hardware", ui(L));
        lua_createtable(L, 0, 9);
        const auto put = [&](const char* name, double v) {
            lua_pushnumber(L, v);
            lua_setfield(L, -2, name);
        };
        lua_pushinteger(L, static_cast<lua_Integer>(w.samples));
        lua_setfield(L, -2, "samples");
        put("seconds", w.seconds()), put("mean", w.mean()), put("min", w.lowest), put("max", w.highest), put("charge", w.charge);
        lua_pushboolean(L, w.cut);
        lua_setfield(L, -2, "cut");
        script::push_buf(L, NumType::kF64, std::move(w.times));
        lua_setfield(L, -2, "time");
        script::push_buf(L, NumType::kF32, std::move(w.currents));
        lua_setfield(L, -2, "current");
        return 1;
    }

    static void push_list(lua_State* L, const std::vector<std::string>& list) {
        lua_createtable(L, static_cast<int>(list.size()), 0);
        for (size_t i = 0; i < list.size(); ++i) {
            lua_pushlstring(L, list[i].data(), list[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
    }
    // _usb("uhubctl:1-1.4:2") -> the commands that turn it on and off, or nil and why
    static int usb(lua_State* L) {
        UsbSwitch s;
        std::string why;
        if (!usb_switch(str_at(L, 1), &s, &why)) {
            lua_pushnil(L);
            lua_pushlstring(L, why.data(), why.size());
            return 2;
        }
        push_list(L, s.on);
        push_list(L, s.off);
        return 2;
    }
    // ------------------------------------------------ supplies (supplyrails.hpp)
    // The descriptions as the last _supply read them.
    static std::vector<InstrumentDesc>& described() {
        static std::vector<InstrumentDesc> all;
        return all;
    }
    static const InstrumentDesc* supply_named(std::string_view name) {
        for (auto d = described().rbegin(); d != described().rend(); ++d)
            if (d->kind == InstrumentDesc::kSupply && d->name == name) return &*d;
        return nullptr;
    }
    // _supply(what it answered *IDN?) -> its description's name, its
    // channels, what is left between two commands (ms) and the query for its
    // errors (or nil); nil and why if there is none
    static int supply(lua_State* L) {
        const std::string idn(str_at(L, 1)), root = app(L).build_root();
        std::string why;
        described() = instruments_of(root.empty() || is_remote(root) || folder_held_back(root) ? std::string() : root, &why);
        const InstrumentDesc* d = instrument_match(described(), InstrumentDesc::kSupply, idn);
        if (!d) {
            why = "blit has no description of this supply (\"" + idn + "\"): one goes in .blit/instruments" + (why.empty() ? "" : ". " + why);
            lua_pushnil(L);
            lua_pushlstring(L, why.data(), why.size());
            return 2;
        }
        lua_pushlstring(L, d->name.data(), d->name.size());
        push_list(L, d->channels);
        lua_pushinteger(L, d->pause_ms);
        const std::string* e = d->query("error?");
        if (e) lua_pushlstring(L, e->data(), e->size());
        else lua_pushnil(L);
        return 4;
    }
    // _supply_do(name, "volts", channel, 3.3) -> the commands that do it
    static int supply_do(lua_State* L) {
        const InstrumentDesc* d = supply_named(str_at(L, 1));
        push_list(L, d ? supply_commands(*d, str_at(L, 2), std::string(str_at(L, 3)), lua_tonumber(L, 4)) : std::vector<std::string>());
        return 1;
    }
    // _supply_read(name, "on?", channel, answer) -> the number it is, or nil and why
    static int supply_read(lua_State* L) {
        const InstrumentDesc* d = supply_named(str_at(L, 1));
        std::string why = "it has no description";
        double v = 0;
        if (d && supply_answer(*d, str_at(L, 2), std::string(str_at(L, 3)), str_at(L, 4), &v, &why)) return lua_pushnumber(L, v), 1;
        lua_pushnil(L);
        lua_pushlstring(L, why.data(), why.size());
        return 2;
    }
    // _rails() -> the rails of the project's .blit/rails.csv, {{name =, address =, channel =, volts =, amps =}, ...}; or nil and why
    static int rails(lua_State* L) {
        const std::string root = app(L).build_root();
        std::string csv, why;
        RailTable t;
        if (root.empty() || is_remote(root) || !fs_read(root + "/.blit/rails.csv", &csv)) why = "the project has no .blit/rails.csv on this machine";
        else if (!rails_read(csv, &t, &why)) why = ".blit/rails.csv: " + why;
        if (!why.empty()) {
            lua_pushnil(L);
            lua_pushlstring(L, why.data(), why.size());
            return 2;
        }
        lua_createtable(L, static_cast<int>(t.rails.size()), 0);
        for (size_t i = 0; i < t.rails.size(); ++i) {
            const Rail& r = t.rails[i];
            lua_createtable(L, 0, 5);
            for (const auto& [name, v] : {std::pair{"name", &r.name}, {"address", &r.address}, {"channel", &r.channel}}) {
                lua_pushlstring(L, v->data(), v->size());
                lua_setfield(L, -2, name);
            }
            lua_pushnumber(L, r.volts);
            lua_setfield(L, -2, "volts");
            if (r.amps) {
                lua_pushnumber(L, *r.amps);
                lua_setfield(L, -2, "amps");
            }
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    // _rails_wave({names}, {rail, seconds, volts, amps, rail, ...}, how long ago it began, seconds)
    // -> true, their log open in a wave tab; or nil and why
    static int rails_wave(lua_State* L) {
        std::vector<std::string> names;
        for (lua_Integer i = 1, n = static_cast<lua_Integer>(lua_rawlen(L, 1)); i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            names.emplace_back(str_at(L, -1));
            lua_pop(L, 1);
        }
        const i64 now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::string vcd = rails_vcd_head(names, now - std::llround(lua_tonumber(L, 3) * 1e9));
        for (lua_Integer i = 1, n = static_cast<lua_Integer>(lua_rawlen(L, 2)); i + 3 <= n; i += 4) {
            double v[4];
            for (int k = 0; k < 4; ++k) {
                lua_rawgeti(L, 2, i + k);
                v[k] = lua_tonumber(L, -1);
                lua_pop(L, 1);
            }
            vcd += rails_vcd_reading(static_cast<size_t>(v[0]) - 1, static_cast<u64>(std::max(0.0, v[1]) * 1e6), v[2], v[3]);
        }
        static u32 made = 0;
        std::string why;
        const std::string dir = cache_dir() + "/numbers", path = dir + "/rails-script-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
        if (cache_dir().empty() || !fs_mkdirs(dir, &why) || !fs_write(path, vcd, &why)) {
            lua_pushnil(L);
            lua_pushlstring(L, why.data(), why.size());
            return 2;
        }
        app(L).wave_show(path, false, false);
        lua_pushboolean(L, true);
        return 1;
    }

    // _trusted() -> whether the project's own files may say commands to run
    static int trusted(lua_State* L) {
        lua_pushboolean(L, folder_trusted(app(L).build_root()));
        return 1;
    }
    static int missing(lua_State* L) {  // _missing(program): offered to be installed
        missing_note(str_at(L, 1), "");
        return 0;
    }

    // _report(table): what a hardware test says, for the Tests tab
    static int report(lua_State* L) {
        std::string json;
        if (lua_istable(L, 1) && json_of(L, 1, json)) app(L).hw_scripts().tests_heard(json);
        return 0;
    }
};

namespace {
using Api = ScriptApi::Area<HardwareLua>;
// (All but armed are only what the Lua below is made of.)
const luaL_Reg kHardware[] = {{"armed", api<Api::armed>},         {"_must", api<Api::must>},         {"_ask", api<Api::ask>},
                              {"_answer", api<Api::answer>},      {"_open", api<Api::open>},         {"_take", api<Api::take>},
                              {"_close", api<Api::close>},        {"_settled", api<Api::settled>},   {"_send", api<Api::send>},         {"_lines", api<Api::lines>},
                              {"_break", api<Api::send_break>},   {"_scpi", api<Api::scpi>},         {"_scpi_answers", api<Api::scpi_answers>},
                              {"_number", api<Api::number>},      {"_frames", api<Api::frames>},     {"_can_send", api<Api::can_send>},
                              {"_window", api<Api::window>},      {"_measured", api<Api::measured>}, {"_usb", api<Api::usb>},
                              {"_supply", api<Api::supply>},      {"_supply_do", api<Api::supply_do>}, {"_supply_read", api<Api::supply_read>},
                              {"_rails", api<Api::rails>},        {"_rails_wave", api<Api::rails_wave>},
                              {"_trusted", api<Api::trusted>},    {"_missing", api<Api::missing>},   {"_report", api<Api::report>},
                              {nullptr, nullptr}};

const LuaDocs kHardwareDocs{
    "Boards and instruments, in a task and while hardware is armed for scripts ([Hardware from Lua](hardware-tests.md)).",
    {
        {"armed", "fun(): boolean, integer",
         "Whether scripts may write to boards and instruments now, and the seconds left. Only you arm it ([Limits and hardware](plugins.md#limits-and-hardware))."},
        {"devices", "fun(): { kind: string, name: string, usb: string?, serial: string?, address: string?, ports: string[], boards: string[], there: boolean, used: string? }[]",
         "What is plugged in, as the Devices tab lists it."},
        {"boards", "fun(): blit.Board[]",
         "Every run configuration's board."},
        {"board", "fun(name?: string): blit.Board",
         "A run configuration's board by its name, or the Run button's."},
        {"serial", "fun(port: string, opts?: { baud?: integer }): blit.SerialPort",
         "Opens a serial port ([Serial ports](hardware-tests.md#serial-ports))."},
        {"instrument", "fun(address: string): blit.Instrument",
         "Opens an instrument that speaks SCPI ([Instruments](hardware-tests.md#instruments))."},
        {"supply", "fun(address: string): blit.Supply",
         "Opens a power supply of any make blit has a description of ([Supplies and rails](hardware-tests.md#supplies-and-rails))."},
        {"rails", "fun(): blit.Rails",
         "The project's supply rails by their names, from `.blit/rails.csv`."},
        {"meter", R"lua(fun(meter: string|{ meter: "ppk2"|"scpi", mode?: "ampere"|"source", mv?: integer, port?: string, rate?: integer, address?: string, query?: string, scale?: number, every?: integer }): blit.Meter)lua",
         "Opens a power meter ([Power](hardware-tests.md#power))."},
        {"can", "fun(bus: string, opts?: { dbc?: string, network?: string }): blit.CanBus",
         "Opens a CAN bus, its frames decoded by a DBC or KCD file ([CAN](hardware-tests.md#can))."},
        {"usb_power", "fun(port: string|{ on: string[], off: string[] }, on: boolean)",
         "Switches a port of a USB hub that can ([USB power](hardware-tests.md#usb-power))."},
        {"test", "fun(name: string, opts: { timeout?: integer, boards?: string[] }|fun(t: blit.HardwareTest), fn?: fun(t: blit.HardwareTest))",
         "Adds a hardware test, in a file named `*.hw.lua` ([Writing a test](hardware-tests.md#writing-a-test))."},
    },
    R"lua(---@class blit.Board
---@field name string
---@field chip string?
---@field port string?
---@field baud integer
---@field elf string?
---@field tool string?
---@field values table<string, any>
---@field bench table
---@field flash fun(self, opts?: { force?: boolean, timeout?: integer }) Flashes its program, unless the board has it already; `force` does so anyway.
---@field serial fun(self, opts?: { baud?: integer }): blit.SerialPort Opens its serial port.
---@field reset fun(self) Resets it.
---@field halt fun(self) Stops its processor.
---@field resume fun(self) Lets its processor go on.
---@field read fun(self, at: integer|string, count?: integer, opts?: { bits?: 8|16|32 }): integer|integer[] Reads its memory, at an address or a symbol.
---@field write fun(self, at: integer|string, values: integer|integer[], opts?: { bits?: 8|16|32 }) Writes its memory.
---@field power fun(self): blit.Meter Opens the power meter its bench names.
---@field can fun(self): blit.CanBus Opens the CAN bus its bench names.
---@field instrument fun(self, name: string): blit.Instrument Opens an instrument of its bench.
---@field supply fun(self, name: string): blit.Supply Opens a power supply of its bench.
---@field usb_power fun(self, on: boolean) Switches the USB port it is on.
---@field power_cycle fun(self, ms?: integer) Turns its USB port off for so long, and on again.

---@class blit.HardwareTest: blit.Board
---@field board blit.Board
---@field test string
---@field check fun(self, ok: any, why?: string): any Fails the test unless `ok` is true, and gives it back.
---@field equal fun(self, got: any, want: any, what?: string) Fails the test unless the two are the same.
---@field limit fun(self, name: string, value: number, limits?: { min?: number, max?: number, unit?: string }): boolean Notes a figure, and fails the test when it is outside its limits.
---@field skip fun(self, why?: string) Ends the test as skipped.
---@field log fun(self, ...: any) Writes to the test's log.

---@class blit.SerialPort
---@field read fun(self, n?: integer, opts?: { timeout?: integer }): string?, string? Gives `n` bytes, or whatever has come.
---@field line fun(self, opts?: { timeout?: integer }): string?, string? Gives the next line.
---@field expect fun(self, pattern: string, opts?: { timeout?: integer, plain?: boolean }): string, ... Reads on until a Lua pattern comes, and gives what it captured or matched.
---@field clear fun(self) Forgets what came and was not read.
---@field write fun(self, bytes: string|number) Sends bytes.
---@field lines fun(self, to: { dtr?: boolean, rts?: boolean }) Sets its control lines.
---@field send_break fun(self) Sends a break.
---@field close fun(self) Lets go of the port.

---@class blit.Supply
---@field model string
---@field channels string[]
---@field set fun(self, channel: integer|string|nil, to: number|{ volts?: number, amps?: number }) Sets a channel's volts, and the most amps.
---@field on fun(self, channel?: integer|string) Turns a channel on.
---@field off fun(self, channel?: integer|string) Turns a channel off.
---@field is_on fun(self, channel?: integer|string): boolean? Says whether a channel is on.
---@field measure fun(self, channel?: integer|string): { volts: number, amps: number, watts: number } Gives what the supply measures.
---@field close fun(self) Lets go of the supply.

---@class blit.Rail
---@field name string
---@field supply blit.Supply
---@field channel string
---@field volts number
---@field amps number?
---@field set fun(self, to: number|{ volts?: number, amps?: number }) Sets its volts, and the most amps.
---@field on fun(self, to?: number|{ volts?: number, amps?: number }) Sets it, to the table's first volts and amps unless told, and turns it on.
---@field off fun(self) Turns it off.
---@field measure fun(self): { volts: number, amps: number, watts: number } Gives what its supply measures.

---@class blit.Rails
---@field [string] blit.Rail
---@field [integer] blit.Rail
---@field off fun(self) Turns every rail off, the last of the table first.
---@field close fun(self) Lets go of the supplies.
---@field log fun(self, ms: integer, opts?: { every?: number, wave?: boolean }): table<string, { time: blit.Buffer, volts: blit.Buffer, amps: blit.Buffer }> Measures every rail for so long; `wave` opens a wave tab of it too.

---@class blit.Instrument
---@field write fun(self, command: string, opts?: { timeout?: integer }) Sends a command.
---@field query fun(self, command: string, opts?: { timeout?: integer }): string Sends a command and gives its answer.
---@field number fun(self, command: string, opts?: { timeout?: integer }): number Sends a command and gives the first number in its answer.
---@field close fun(self) Lets go of the instrument.

---@class blit.Measured
---@field mean number
---@field min number
---@field max number
---@field charge number
---@field energy number
---@field seconds number
---@field samples integer
---@field volts number
---@field time blit.Buffer
---@field current blit.Buffer

---@class blit.Meter
---@field start fun(self) Starts to measure.
---@field stop fun(self): blit.Measured Stops, and gives what was measured since.
---@field measure fun(self, ms: integer): blit.Measured Measures for so long.
---@field close fun(self) Lets go of the meter.

---@class blit.CanFrame
---@field id integer
---@field extended boolean
---@field data string
---@field time number
---@field name string?
---@field values table<string, number>?

---@class blit.CanBus
---@field send fun(self, id: integer|string, data?: string|integer[], opts?: { extended?: boolean }) Sends a frame: `bus:send(0x123, { 1, 2 })`, or `bus:send("123#0102")`.
---@field read fun(self, opts?: { timeout?: integer }): blit.CanFrame?, string? Gives the next frame.
---@field expect fun(self, want: integer|string|table|(fun(f: blit.CanFrame): any), opts?: { timeout?: integer }): blit.CanFrame Waits for a frame: by its id, its message's name, some of its values, or a function.
---@field clear fun(self) Forgets the frames that came.
---@field close fun(self) Lets go of the bus.
)lua"};
}  // namespace

BLIT_LUA(hardware, 2700, kHardware, kHardwareDocs)

namespace script {

// What scripts call, in Lua: run with the table `blit`, after blit.async's.
extern const char* const kHardwareLua = R"lua(
local blit = ...
local A, HW = blit.async, blit.hardware
local wait, task_here, limit_of, clock, json = A._wait, A._here, A._limit, A._now, blit.http._json
A._wait, A._here, A._limit = nil, nil, nil
local armed, may, start, answer, open, take, close, settled = HW.armed, HW._must, HW._ask, HW._answer, HW._open, HW._take, HW._close, HW._settled
local send, lines, send_break, scpi, scpi_answers, number = HW._send, HW._lines, HW._break, HW._scpi, HW._scpi_answers, HW._number
local frames_of, can_send, window, measured, usb, trusted, missing, tell =
  HW._frames, HW._can_send, HW._window, HW._measured, HW._usb, HW._trusted, HW._missing, HW._report
local supply, supply_do, supply_read, rail_rows, rails_wave = HW._supply, HW._supply_do, HW._supply_read, HW._rails, HW._rails_wave
local pack, unpack, type, error, xpcall = table.pack, table.unpack, type, error, xpcall
local getinfo, traceback = debug.getinfo, debug.traceback
for name in pairs(HW) do if name:sub(1, 1) == "_" then HW[name] = nil end end

-- ---------------------------------------------------------------- asking, and saying what went wrong

-- (level: as error's, of whoever calls these)
local function wrong(what, why, level) error(what .. ": " .. why, level + 1) end
local function must(what, doing, level)
  if not may(doing) then wrong(what, "hardware is not armed for scripts (the command Arm hardware for scripts)", level + 1) end
end

-- What was asked, once it is answered: what it gave, or nil and why.
local function ask(what, limit, ...)
  local args = pack(...)
  return wait(what, function(done)
    local id
    args[args.n + 1] = function()
      local ok, v = answer(id)
      if ok == nil then return end
      close(id)
      if ok then done(v == nil and true or v) else done(nil, v) end
    end
    id = start(unpack(args, 1, args.n + 1))
    return function() close(id) end
  end, limit)
end

local function options(what, opts, level)
  if opts ~= nil and type(opts) ~= "table" then wrong(what, "the options are a table", level + 1) end
  return opts or {}
end
local function whole(v) return math.type(v) == "integer" or (math.type(v) == "float" and v == math.floor(v) and math.abs(v) < 2 ^ 53) end

local testing  -- the test that runs: {opened = links}

-- ---------------------------------------------------------------- what is held open

local function unlist(list, x)
  for i = #list, 1, -1 do if list[i] == x then table.remove(list, i) end end
end

-- Its state read, and those that wait for something of it woken.
local function news(l)
  if not l.id then return end
  local data, refused
  l.state, l.why, data, l.unsent, refused = take(l.id)
  if refused ~= "" then l.refused = refused end
  if l.came then l:came(data) end
  local list = l.waiters
  l.waiters = {}
  for _, w in ipairs(list) do w() end
end

-- Until something is new (nil and "timed out" after `limit` ms).
local function until_news(what, l, limit)
  return wait(what, function(done)
    local function w() done(true) end
    l.waiters[#l.waiters + 1] = w
    return function() unlist(l.waiters, w) end
  end, limit)
end

local function shut(l)
  if l.id then close(l.id) end
  l.state, l.why = "closed", "closed"
  local list = l.waiters
  l.waiters = {}
  for _, w in ipairs(list) do w() end
end

local function class(name)
  local C = { __name = name }
  C.__index = C
  function C:close() shut(self) end
  C.__close = C.close
  function C:__gc() if self.id then close(self.id) end end
  return C
end

-- A device opened: the task goes on once it is. It is closed when the task
-- ends, if not before.
local function hold(what, C, l, spec, level)
  local t = task_here(what, level + 1)
  must(what, "open " .. spec.name, level + 1)
  l.name, l.state, l.waiters, l.unsent, l.what = spec.name, "opening", {}, 0, what
  setmetatable(l, C)
  local weak = setmetatable({ l }, { __mode = "v" })
  local id, why = open(spec, function() if weak[1] then news(weak[1]) end end)
  if not id then wrong(what, why, level + 1) end
  l.id = id
  t.opened = t.opened or setmetatable({}, { __mode = "k" })
  t.opened[l] = true
  if testing then testing.opened[#testing.opened + 1] = l end
  local giving_up <close> = setmetatable({}, { __close = function() if l.state ~= "open" then shut(l) end end })
  while l.state == "opening" do until_news(what, l) end
  if l.state == "closed" then
    local program = l.why:match("^(%S+) is not installed")
    if program then missing(program) end
    wrong(what, spec.name .. ": " .. l.why, level + 1)
  end
  return l
end

-- What was asked of it done, or said to be wrong.
local function done_with(what, l, level)
  while l.unsent > 0 and l.state ~= "closed" and not l.refused do until_news(what, l) end
  local why = l.refused or (l.state == "closed" and l.why)
  l.refused = nil
  if why then wrong(what, l.name .. ": " .. why, level + 1) end
end

-- ---------------------------------------------------------------- serial ports

local Port = class("blit.SerialPort")

function Port:came(data)
  if data == "" then return end
  self.parts[#self.parts + 1] = data
  self.have = self.have + #data
  self.tail = (self.tail .. data):sub(-4000)
end
local function text_of(p)
  if #p.parts ~= 1 then p.parts = { table.concat(p.parts) } end
  return p.parts[1]
end
local function cut(p, n, skip)
  local all = text_of(p)
  p.parts = { all:sub((skip or n) + 1) }
  p.have = #p.parts[1]
  return all:sub(1, n)
end
-- Reads again as more comes, until look() gives something or the time is up.
local function reading(what, p, opts, usual, look, level)
  task_here(what, level + 1)
  local limit = limit_of(what, opts, level + 1) or usual
  if p.reading then wrong(what, "another task is reading from " .. p.name, level + 1) end
  local by = clock() + limit
  while true do
    local r = pack(look())
    if r.n > 0 then return unpack(r, 1, r.n) end
    if p.state == "closed" then wrong(what, p.name .. ": " .. p.why, level + 1) end
    local left = by - clock()
    if left <= 0 then return nil, "timed out" end
    p.reading = true
    local free <close> = setmetatable({}, { __close = function() p.reading = nil end })
    until_news(what, p, left)
  end
end

-- What has come (at least a byte), or n bytes; nil and "timed out".
function Port:read(n, opts)
  if type(n) == "table" then n, opts = nil, n end
  if n ~= nil and (not whole(n) or n < 1) then wrong("port:read", "a number of bytes is wanted", 2) end
  return reading("port:read", self, opts, 5000, function()
    if n and self.have >= n then return cut(self, math.tointeger(n)) end
    if not n and self.have > 0 then return cut(self, self.have) end
  end, 2)
end

-- The next line, without its end; nil and "timed out".
function Port:line(opts)
  return reading("port:line", self, opts, 5000, function()
    local at = self.have > 0 and text_of(self):find("\n", 1, true)
    if at then return (cut(self, at - 1, at):gsub("\r$", "")) end
  end, 2)
end

local function shown(s)
  s = s:gsub("[^\n\t\x20-\x7e\x80-\xff]", function(c) return ("\\x%02x"):format(c:byte()) end)
  return s
end
local function last_lines(s, most)
  local all = {}
  for l in s:gmatch("[^\r\n]+") do all[#all + 1] = shown(l) end
  return table.concat(all, "\n", math.max(1, #all - most + 1))
end

-- Reads on until the Lua pattern is there (or, with plain, the text): what
-- it captured, or matched. An error, with what came instead, if it is not
-- there in time (5000 ms).
function Port:expect(pattern, opts)
  if type(pattern) ~= "string" or pattern == "" then wrong("port:expect", "a pattern is wanted", 2) end
  local plain = opts and opts.plain
  local r = pack(reading("port:expect", self, opts, 5000, function()
    if self.have == 0 then return end
    local found = pack(text_of(self):find(pattern, 1, plain))
    if not found[1] then return end
    local all = cut(self, found[2])
    if found.n > 2 then return unpack(found, 3, found.n) end
    return all:sub(found[1])
  end, 2))
  if r[1] == nil and r[2] == "timed out" then
    local got = self.have > 0 and last_lines(text_of(self):sub(-2000), 10) or ""
    wrong("port:expect", ("%s did not say %q in %d ms%s"):format(self.name, pattern, opts and opts.timeout or 5000, got == "" and " (it said nothing)" or ". It said:\n" .. got), 2)
  end
  return unpack(r, 1, r.n)
end

-- What has come and was not read forgotten.
function Port:clear() self.parts, self.have = {}, 0 end

-- Sent: the task goes on once all of it has gone.
function Port:write(bytes)
  if type(bytes) == "number" then bytes = tostring(bytes) end
  if type(bytes) ~= "string" then wrong("port:write", "text is wanted", 2) end
  task_here("port:write", 2)
  must("port:write", "write to " .. self.name, 2)
  if bytes == "" then return end
  send(self.id, bytes)
  self.unsent = self.unsent + 1
  done_with("port:write", self, 2)
end
-- Its lines set: { dtr = true, rts = false } (one left out: as it is).
function Port:lines(to)
  if type(to) ~= "table" then wrong("port:lines", "{ dtr = , rts = } is wanted", 2) end
  task_here("port:lines", 2)
  must("port:lines", "set the lines of " .. self.name, 2)
  lines(self.id, to.dtr, to.rts)
  self.unsent = self.unsent + 1
  done_with("port:lines", self, 2)
end
function Port:send_break()
  task_here("port:send_break", 2)
  must("port:send_break", "send a break on " .. self.name, 2)
  send_break(self.id)
  self.unsent = self.unsent + 1
  done_with("port:send_break", self, 2)
end

local function port_open(what, spec, level)
  spec.kind = "serial"
  spec.name = (spec.port or spec.serial or "a serial port"):match("[^/]+$")
  return hold(what, Port, { parts = {}, have = 0, tail = "" }, spec, level + 1)
end

function HW.serial(port, opts)
  opts = options("blit.hardware.serial", opts, 2)
  if type(port) ~= "string" or port == "" then wrong("blit.hardware.serial", "a port is wanted (/dev/ttyACM0)", 2) end
  return port_open("blit.hardware.serial", { port = port, baud = opts.baud }, 2)
end

-- ---------------------------------------------------------------- instruments

local Instrument = class("blit.Instrument")

function Instrument:came()
  for _, a in ipairs(scpi_answers(self.id)) do
    local w = table.remove(self.asked, 1)
    if w then w(a[1], a[2]) end
  end
end
local function command(what, i, cmd, opts, level)
  if type(cmd) ~= "string" or cmd == "" then wrong(what, "a command is wanted", level + 1) end
  task_here(what, level + 1)
  local limit = limit_of(what, opts, level + 1) or 10000
  must(what, "send to the instrument " .. i.name, level + 1)
  if i.state == "closed" then wrong(what, i.name .. ": " .. i.why, level + 1) end
  local ok, text = wait(what, function(done)
    local function w(...) done(...) end
    i.asked[#i.asked + 1] = w  -- (its answer is still the next one's to skip if nobody waits for it any more)
    scpi(i.id, cmd)
  end, limit)
  if ok == nil then wrong(what, i.name .. " did not answer " .. cmd .. " in " .. limit .. " ms", level + 1) end
  if not ok then wrong(what, i.name .. ": " .. text, level + 1) end
  return text
end
-- A command sent.
function Instrument:write(cmd, opts) command("instrument:write", self, cmd, opts, 2) end
-- A query, and its answer.
function Instrument:query(cmd, opts) return (command("instrument:query", self, cmd, opts, 2)) end
-- The first number of its answer.
function Instrument:number(cmd, opts)
  local text = command("instrument:number", self, cmd, opts, 2)
  local v = number(text)
  if not v then wrong("instrument:number", ("%s answered %s with %q, which has no number"):format(self.name, cmd, text), 2) end
  return v
end

function HW.instrument(address)
  if type(address) ~= "string" or address == "" then wrong("blit.hardware.instrument", "an address is wanted (192.168.1.50, /dev/usbtmc0)", 2) end
  return hold("blit.hardware.instrument", Instrument, { asked = {} }, { kind = "instrument", name = address, address = address }, 2)
end

-- ---------------------------------------------------------------- supplies
-- A supply by its make's description (instrument.hpp), over an instrument's link.

local Supply = { __name = "blit.Supply" }
Supply.__index = Supply

local function supply_on(what, i, level)
  local name, channels, pause, errors = supply(command(what, i, "*IDN?", nil, level + 1))
  if not name then wrong(what, i.name .. ": " .. channels, level + 1) end
  local s = setmetatable({ name = i.name, model = name, link = i, channels = channels, pause = pause, errors = errors }, Supply)
  s:_errors(what, level + 1, true)
  return s
end
local function channel_of(what, s, ch, level)
  if ch == nil then return s.channels[1] end
  if math.type(ch) == "float" and whole(ch) then ch = math.tointeger(ch) end
  for _, c in ipairs(s.channels) do if c == tostring(ch) then return c end end
  wrong(what, ("%s (%s) has no channel %s"):format(s.name, s.model, tostring(ch)), level + 1)
end
local function supply_say(what, s, cmd, level)
  local text = command(what, s.link, cmd, nil, level + 1)
  if s.pause > 0 then A.sleep(s.pause) end
  return text
end
-- What it says went wrong with what it was sent: an error (or forgotten).
function Supply:_errors(what, level, forget)
  local all = {}
  for _ = 1, self.errors and 20 or 0 do
    local text = supply_say(what, self, self.errors, level + 1)
    if (number(text) or 0) == 0 then break end
    all[#all + 1] = text
  end
  if #all > 0 and not forget then wrong(what, self.name .. " says " .. table.concat(all, "; "), level + 1) end
end
local function supply_does(what, s, ch, does, level)
  for _, d in ipairs(does) do
    for _, cmd in ipairs(supply_do(s.model, d[1], ch, d[2] or 0)) do supply_say(what, s, cmd, level + 1) end
  end
  s:_errors(what, level + 1)
end
local function supply_asks(what, s, ch, query, level)
  local cmd = supply_do(s.model, query, ch, 0)[1]
  if not cmd then return end
  local v, why = supply_read(s.model, query, ch, supply_say(what, s, cmd, level + 1))
  if not v then wrong(what, s.name .. ": " .. why, level + 1) end
  return v
end
local function setting(what, to, level)
  if type(to) == "number" then to = { volts = to } end
  if type(to) ~= "table" or (to.volts == nil and to.amps == nil) or (to.volts ~= nil and type(to.volts) ~= "number") or (to.amps ~= nil and (type(to.amps) ~= "number" or to.amps < 0)) then
    wrong(what, "{ volts = , amps = } is wanted", level + 1)
  end
  local does = {}
  if to.amps then does[#does + 1] = { "amps", to.amps } end  -- (the limit first)
  if to.volts then does[#does + 1] = { "volts", to.volts } end
  return does
end
local function supply_set(what, s, ch, to, level) supply_does(what, s, channel_of(what, s, ch, level + 1), setting(what, to, level + 1), level + 1) end
local function supply_switch(what, s, ch, on, level) supply_does(what, s, channel_of(what, s, ch, level + 1), { { on and "on" or "off" } }, level + 1) end
local function supply_measure(what, s, ch, level)
  ch = channel_of(what, s, ch, level + 1)
  local v, a = supply_asks(what, s, ch, "measured volts?", level + 1), supply_asks(what, s, ch, "measured amps?", level + 1)
  return { volts = v, amps = a, watts = v * a }
end
-- A channel set: volts, or { volts =, amps = (the most) }.
function Supply:set(ch, to) supply_set("supply:set", self, ch, to, 2) end
function Supply:on(ch) supply_switch("supply:on", self, ch, true, 2) end
function Supply:off(ch) supply_switch("supply:off", self, ch, false, 2) end
function Supply:is_on(ch)
  local v = supply_asks("supply:is_on", self, channel_of("supply:is_on", self, ch, 2), "on?", 2)
  if v ~= nil then return v ~= 0 end
end
-- { volts =, amps =, watts = } as it measures them.
function Supply:measure(ch) return (supply_measure("supply:measure", self, ch, 2)) end
function Supply:close() self.link:close() end
Supply.__close = Supply.close

-- Rails read again and again for `ms`: each one's { time =, volts =, amps = },
-- buffers, by its name.
local function rails_log(what, list, ms, opts, level)
  opts = options(what, opts, level + 1)
  if not whole(ms) or ms < 1 then wrong(what, "a time in milliseconds is wanted", level + 1) end
  local every = opts.every or 100
  if type(every) ~= "number" or every < 1 then wrong(what, "every is a time in milliseconds", level + 1) end
  local began, got, rows, names = clock(), {}, {}, {}
  for i, r in ipairs(list) do got[i], names[i] = { t = {}, v = {}, a = {} }, r.name end
  local due = began
  while true do
    for i, r in ipairs(list) do
      local from = clock()
      local m = supply_measure(what, r.supply, r.channel, level + 1)
      local at, g = ((from + clock()) / 2 - began) / 1000, got[i]
      local n = #g.t + 1
      g.t[n], g.v[n], g.a[n] = at, m.volts, m.amps
      if opts.wave then
        local k = #rows
        rows[k + 1], rows[k + 2], rows[k + 3], rows[k + 4] = i, at, m.volts, m.amps
      end
    end
    due = math.max(due + every, clock())
    if due - began > ms then break end
    A.sleep(math.max(1, math.floor(due - clock())))
  end
  if opts.wave then
    local ok, why = rails_wave(names, rows, (clock() - began) / 1000)
    if not ok then wrong(what, "its wave could not be written: " .. why, level + 1) end
  end
  local out = {}
  for i, g in ipairs(got) do out[names[i]] = { time = blit.buffer.new("f64", g.t), volts = blit.buffer.new("f32", g.v), amps = blit.buffer.new("f32", g.a) } end
  return out
end

function HW.supply(address)
  if type(address) ~= "string" or address == "" then wrong("blit.hardware.supply", "an address is wanted (192.168.1.50, /dev/usbtmc0)", 2) end
  return supply_on("blit.hardware.supply", hold("blit.hardware.supply", Instrument, { asked = {} }, { kind = "instrument", name = address, address = address }, 2), 2)
end

-- The project's rails, by their names in .blit/rails.csv.
local Rail = { __name = "blit.Rail" }
Rail.__index = Rail
function Rail:set(to) supply_set("rail:set", self.supply, self.channel, to, 2) end
-- On, at the table's volts and amps, or those given.
function Rail:on(to)
  supply_set("rail:on", self.supply, self.channel, to or { volts = self.volts, amps = self.amps }, 2)
  supply_switch("rail:on", self.supply, self.channel, true, 2)
end
function Rail:off() supply_switch("rail:off", self.supply, self.channel, false, 2) end
function Rail:measure() return (supply_measure("rail:measure", self.supply, self.channel, 2)) end

local Rails = { __name = "blit.Rails" }
Rails.__index = Rails
function Rails:log(ms, opts)
  task_here("rails:log", 2)
  return (rails_log("rails:log", self, ms, opts, 2))
end
-- Every one of them, the last of the table first; one that fails keeps none of the others on.
function Rails:off()
  local bad
  for i = #self, 1, -1 do
    local ok, why = pcall(supply_switch, "rails:off", self[i].supply, self[i].channel, false, 0)
    if not ok then bad = bad or why end
  end
  if bad then error(bad, 0) end
end
function Rails:close() for _, r in ipairs(self) do r.supply:close() end end
Rails.__close = Rails.close
function HW.rails()
  local what = "blit.hardware.rails"
  task_here(what, 2)
  local rows, why = rail_rows()
  if not rows then wrong(what, why, 2) end
  local at, all = {}, {}
  for i, r in ipairs(rows) do
    at[r.address] = at[r.address] or supply_on(what, hold(what, Instrument, { asked = {} }, { kind = "instrument", name = r.address, address = r.address }, 2), 2)
    r.supply = at[r.address]
    r.channel = channel_of(what, r.supply, r.channel, 2)
    all[i] = setmetatable(r, Rail)
  end
  for _, r in ipairs(rows) do if Rails[r.name] == nil then all[r.name] = r end end
  return setmetatable(all, Rails)
end

-- ---------------------------------------------------------------- meters
-- What is measured, whatever the meter: { mean, min, max (microamps),
-- charge (microcoulombs), energy (microjoules, at `volts`), seconds,
-- samples, time and current (buffers, seconds and microamps) }.

local Ppk2 = class("blit.Meter")

function Ppk2:start()
  task_here("meter:start", 2)
  if self.state == "closed" then wrong("meter:start", self.name .. ": " .. self.why, 2) end
  if self.on then wrong("meter:start", "it is measuring already", 2) end
  self.on = true
  window(self.id, true)
end
local function finish(what, m, level)
  if not m.on then wrong(what, "it is not measuring (meter:start)", level + 1) end
  window(m.id, false)
  m.on = nil
  local by = clock() + 3000
  while true do
    local r = measured(m.id)
    if r then
      if r.samples == 0 then wrong(what, m.name .. " gave no samples", level + 1) end
      r.volts = m.volts
      r.energy = r.charge * m.volts
      return r
    end
    if m.state == "closed" then wrong(what, m.name .. ": " .. m.why, level + 1) end
    if clock() > by then wrong(what, m.name .. " stopped giving samples", level + 1) end
    until_news(what, m, 100)
  end
end
function Ppk2:stop()
  task_here("meter:stop", 2)
  return (finish("meter:stop", self, 2))
end
local function measure_for(self, ms)
  if not whole(ms) or ms < 1 then wrong("meter:measure", "a time in milliseconds is wanted", 2) end
  task_here("meter:measure", 2)
  self:start()
  A.sleep(math.tointeger(ms))
  return self:stop()
end
Ppk2.measure = measure_for

-- Any meter that answers SCPI, asked again and again while it measures.
local Asked = { __name = "blit.Meter" }
Asked.__index = Asked
Asked.measure = measure_for
function Asked:start()
  if self.task then wrong("meter:start", "it is measuring already", 2) end
  local r = { t = {}, i = {} }
  local began = clock()
  self.got = r
  self.task = A(function()
    while true do
      local v = self.link:number(self.query) * self.scale
      r.t[#r.t + 1], r.i[#r.i + 1] = (clock() - began) / 1000, v
      if self.over then return end
      A.sleep(self.every)
    end
  end)
end
function Asked:stop()
  if not self.task then wrong("meter:stop", "it is not measuring (meter:start)", 2) end
  local task, got = self.task, self.got
  self.over = true  -- (one more, for its end)
  local ok, why = pcall(task.wait, task, { timeout = 20000 })
  self.task, self.got, self.over = nil, nil, nil
  if not ok then wrong("meter:stop", tostring(why), 2) end
  local t, i = got.t, got.i
  if #i == 0 then wrong("meter:stop", self.name .. " gave no samples", 2) end
  local r = { samples = #i, min = i[1], max = i[1], charge = 0, volts = self.volts, cut = false }
  for k = 1, #i do
    r.min, r.max = math.min(r.min, i[k]), math.max(r.max, i[k])
    if k > 1 then r.charge = r.charge + (i[k] + i[k - 1]) / 2 * (t[k] - t[k - 1]) end
  end
  r.seconds = t[#t] - t[1]
  r.mean = r.seconds > 0 and r.charge / r.seconds or i[1]
  r.energy = r.charge * self.volts
  for k = #t, 1, -1 do t[k] = t[k] - t[1] end
  r.time, r.current = blit.buffer.new("f64", t), blit.buffer.new("f32", i)
  return r
end
function Asked:close()
  if self.task then self.task:cancel() self.task = nil end
  self.link:close()
end
Asked.__close = Asked.close

local function meter_open(what, spec, level)
  if type(spec) == "string" then spec = { meter = spec } end
  if type(spec) ~= "table" then wrong(what, 'a meter is wanted: "ppk2", or { meter = "scpi", address = , query = }', level + 1) end
  local mv = spec.mv or 3300
  if not whole(mv) or mv < 100 or mv > 60000 then wrong(what, "mv is the voltage in millivolts", level + 1) end
  if spec.meter == "ppk2" then
    if mv < 800 or mv > 5000 then wrong(what, "a PPK2's voltage is 800 to 5000 mV", level + 1) end
    if spec.mode ~= nil and spec.mode ~= "source" and spec.mode ~= "ampere" then wrong(what, 'its mode is "ampere" or "source"', level + 1) end
    return hold(what, Ppk2, { volts = mv / 1000 }, { kind = "ppk2", name = "PPK2", port = spec.port, source = spec.mode == "source", mv = math.tointeger(mv), rate = spec.rate }, level + 1)
  end
  if spec.meter ~= "scpi" or type(spec.address) ~= "string" then
    wrong(what, ('no meter is called %s ("ppk2"; "scpi", with its address)'):format(tostring(spec.meter)), level + 1)
  end
  local link = hold(what, Instrument, { asked = {} }, { kind = "instrument", name = spec.address, address = spec.address }, level + 1)
  -- (scale: from what it answers, amps, to microamps)
  return setmetatable({ name = spec.address, link = link, query = spec.query or "MEAS:CURR?", scale = spec.scale or 1e6, every = spec.every or 20, volts = mv / 1000 }, Asked)
end
function HW.meter(spec) return (meter_open("blit.hardware.meter", spec, 2)) end

-- ---------------------------------------------------------------- CAN buses

local Bus = class("blit.CanBus")

function Bus:came()
  for _, f in ipairs(frames_of(self.id)) do self.frames[#self.frames + 1] = f end
end
-- A frame sent: "123#DEADBEEF", or an id and its bytes (text, or a list of numbers).
function Bus:send(id, data, opts)
  local frame = id
  if type(id) == "number" then
    if type(data) == "table" then
      for _, b in ipairs(data) do if not whole(b) or b < 0 or b > 255 then wrong("bus:send", "the data is a list of bytes (0 to 255)", 2) end end
      local all = {}
      for i, b in ipairs(data) do all[i] = string.char(math.tointeger(b)) end
      data = table.concat(all)
    end
    if not whole(id) or id < 0 or id > 0x1fffffff or (data ~= nil and type(data) ~= "string") or #(data or "") > 8 then
      wrong("bus:send", "an id and up to 8 bytes are wanted", 2)
    end
    local extended = id > 0x7ff or (opts and opts.extended)
    frame = (extended and "%08X#%s" or "%03X#%s"):format(math.tointeger(id), (data or ""):gsub(".", function(c) return ("%02X"):format(c:byte()) end))
  end
  if type(frame) ~= "string" then wrong("bus:send", 'a frame is wanted: "123#DEADBEEF", or an id and its bytes', 2) end
  task_here("bus:send", 2)
  must("bus:send", "send on the CAN bus " .. self.name, 2)
  local argv = can_send(self.bus, frame)
  if not argv then wrong("bus:send", frame .. " is no frame (ID#DATA, the id and bytes in hex)", 2) end
  local r = A.system(argv)
  if r.code == 127 or r.code == -1 then
    missing(argv[1])
    wrong("bus:send", argv[1] .. " is not installed", 2)
  end
  if r.code ~= 0 then wrong("bus:send", self.name .. ": " .. last_lines(r.stderr ~= "" and r.stderr or r.stdout, 1), 2) end
end
local function next_frame(what, bus, fits, opts, level)
  return reading(what, bus, opts, 5000, function()
    for i, f in ipairs(bus.frames) do
      if fits(f) then
        table.move(bus.frames, i + 1, #bus.frames + i, 1)  -- (it and those before it gone)
        return f
      end
    end
    local n = #bus.frames
    if n > 0 then
      bus.last = bus.frames[n]
      bus.frames = {}
    end
  end, level + 1)
end
-- The next frame; nil and "timed out".
function Bus:read(opts) return (next_frame("bus:read", self, function() return true end, opts, 2)) end
-- Reads on until a frame that fits: an id, a message's name (the DBC's), a
-- table ({ id =, name =, data =, values = { rpm = 1500 } }) or a function
-- given each. An error if none comes in time (5000 ms).
function Bus:expect(want, opts)
  local fits, said = want, "a frame that fits"
  if type(want) == "number" then want = { id = want } elseif type(want) == "string" then want = { name = want } end
  if type(want) == "table" then
    said = want.name or (want.id and ("%X"):format(want.id)) or said
    function fits(f)
      if want.id and f.id ~= want.id or want.name and f.name ~= want.name or want.data and f.data ~= want.data then return false end
      for k, v in pairs(want.values or {}) do if not f.values or f.values[k] ~= v then return false end end
      return true
    end
  elseif type(want) ~= "function" then
    wrong("bus:expect", "an id, a message's name, a table or a function is wanted", 2)
  end
  self.last = nil
  local f = next_frame("bus:expect", self, fits, opts, 2)
  if f then return f end
  local l = self.last
  wrong("bus:expect", ("%s: %s did not come in %d ms (%s)"):format(self.name, said, opts and opts.timeout or 5000,
    l and ("the last frame was %X"):format(l.id) or "no frame came"), 2)
end
function Bus:clear()
  frames_of(self.id)
  self.frames = {}
end

local function bus_open(what, spec, level)
  if type(spec) == "string" then spec = { bus = spec } end
  if type(spec) ~= "table" or type(spec.bus) ~= "string" then wrong(what, 'a bus is wanted: "can0", "slcan:/dev/ttyACM0"', level + 1) end
  local bus = hold(what, Bus, { bus = spec.bus, frames = {} }, { kind = "can", name = spec.bus, bus = spec.bus, dbc = spec.dbc, network = spec.network }, level + 1)
  A.sleep(100)  -- (what listens says nothing once it does; one that cannot has ended by then)
  if bus.state == "closed" then wrong(what, spec.bus .. ": " .. bus.why, level + 1) end
  return bus
end
function HW.can(bus, opts)
  opts = options("blit.hardware.can", opts, 2)
  return (bus_open("blit.hardware.can", type(bus) == "string" and { bus = bus, dbc = opts.dbc, network = opts.network } or bus, 2))
end

-- ---------------------------------------------------------------- USB power

local function usb_power(what, spec, on, level)
  local argv
  if type(spec) == "string" then
    local up, down = usb(spec)
    if not up then wrong(what, down, level + 1) end
    argv = on and up or down
  elseif type(spec) == "table" and type(spec.on) == "table" and type(spec.off) == "table" then argv = on and spec.on or spec.off
  else wrong(what, 'a switched port is wanted: "uhubctl:1-1.4:2", or { on = {command}, off = {command} }', level + 1) end
  task_here(what, level + 1)
  must(what, "switch USB power", level + 1)
  local r = A.system(argv, { timeout = 30000 })
  if not r then wrong(what, argv[1] .. " did not end in 30 s", level + 1) end
  if r.code == 127 or r.code == -1 then
    missing(argv[1])
    wrong(what, argv[1] .. " is not installed", level + 1)
  end
  if r.code ~= 0 then wrong(what, argv[1] .. ": " .. last_lines(r.stderr ~= "" and r.stderr or r.stdout, 1), level + 1) end
end
function HW.usb_power(spec, on) usb_power("blit.hardware.usb_power", spec, on, 2) end

-- ---------------------------------------------------------------- boards

local Board = { __name = "blit.Board" }
Board.__index = Board
local function own(b) return rawget(b, "_board") or b end  -- (a test's t is its board too)

function HW.devices()
  task_here("blit.hardware.devices", 2)
  local list, why = ask("blit.hardware.devices", 30000, "devices")
  if not list then wrong("blit.hardware.devices", why, 2) end
  return list
end
local function boards_of(what, level)
  task_here(what, level + 1)
  local list, why = ask(what, 60000, "boards")
  if not list then wrong(what, why, level + 1) end
  for _, b in ipairs(list) do
    b.values = b.bench.values or {}
    setmetatable(b, Board)
  end
  return list
end
-- Every run configuration that has a board.
function HW.boards() return (boards_of("blit.hardware.boards", 2)) end
-- One by its name; with none, the Run button's (or the first there is).
function HW.board(name)
  local list = boards_of("blit.hardware.board", 2)
  for _, b in ipairs(list) do
    if b.name == name or (name == nil and b.chosen) then return b end
  end
  wrong("blit.hardware.board", name and "no run configuration with a board is called " .. tostring(name) or "no run configuration has a board (.blit/run.json)", 2)
end

-- What the task holds open is its own again before it goes on: a port that
-- was closed for a flash hears what the board says next.
local function board_ask(what, b, limit, level, kind, ...)
  local t = task_here(what, level + 1)
  must(what, kind == "flash" and "flash " .. b.name or kind == "action" and (...) .. " " .. b.name or kind .. " the memory of " .. b.name, level + 1)
  local r, why = ask(what, limit, kind, b.name, ...)
  for l in pairs(t.opened or {}) do
    while l.id and l.state ~= "closed" and not settled(l.id) do
      if not until_news(what, l, 5000) then break end
    end
  end
  if r == nil then wrong(what, b.name .. ": " .. why, level + 1) end
  return r
end

-- Built if it is not current, and flashed if what is on it is not (force: all the same).
function Board:flash(opts)
  opts = options("board:flash", opts, 2)
  board_ask("board:flash", own(self), opts.timeout, 2, "flash", opts.force and true or false)
end
-- Its serial port, open: the same one until it is closed.
function Board:serial(opts)
  local b = own(self)
  opts = options("board:serial", opts, 2)
  if b._port and b._port.state ~= "closed" then return b._port end
  b._port = port_open("board:serial", { port = b.port, serial = b.probe, baud = opts.baud or b.baud }, 2)
  return b._port
end
-- Started again. What its open port had said until then is forgotten, so that
-- what is read next is what it says from its start. (One flashed over its
-- serial port is reset by that port's lines, which keeps the port open.)
function Board:reset()
  local b = own(self)
  local p = b._port and b._port.state ~= "closed" and b._port or nil
  if p then p:clear() end
  if p and b.tool == "esptool" then
    p:lines({ dtr = false, rts = true })
    A.sleep(100)
    p:clear()
    p:lines({ dtr = false, rts = false })
    return
  end
  board_ask("board:reset", b, 60000, 2, "action", "reset")
end
function Board:halt() board_ask("board:halt", own(self), 60000, 2, "action", "halt") end
function Board:resume() board_ask("board:resume", own(self), 60000, 2, "action", "resume") end

local function address(what, b, at, level)
  if type(at) == "string" then
    task_here(what, level + 1)
    local s, why = ask(what, 60000, "symbol", b.name, at)
    if not s then wrong(what, why, level + 1) end
    return math.tointeger(s.address), math.tointeger(s.size)
  end
  if not whole(at) or at < 0 then wrong(what, "an address, or the name of a variable, is wanted", level + 1) end
  return math.tointeger(at)
end
local function bits_of(what, bits, level)
  if bits == nil then return 32 end
  if bits ~= 8 and bits ~= 16 and bits ~= 32 then wrong(what, "bits is 8, 16 or 32", level + 1) end
  return bits
end
-- The memory at an address or a variable's name, while it runs: a number,
-- or a list of them with a count. bits: 8, 16 or 32 (a variable's own size,
-- else 32).
function Board:read(at, count, opts)
  local b = own(self)
  if type(count) == "table" then count, opts = nil, count end
  opts = options("board:read", opts, 2)
  local bits = bits_of("board:read", opts.bits, 2)
  if count ~= nil and (not whole(count) or count < 1 or count * bits // 8 > 65536) then wrong("board:read", "a count of up to 64 KB is wanted", 2) end
  local from, size = address("board:read", b, at, 2)
  if not opts.bits and not count and (size == 1 or size == 2) then bits = math.tointeger(size * 8) end
  local r = board_ask("board:read", b, 60000, 2, "read", from, math.tointeger(count or 1), bits)
  for i, v in ipairs(r) do r[i] = math.tointeger(v) end
  if count then return r end
  return r[1]
end
-- A number, or a list of up to 256, written there.
function Board:write(at, values, opts)
  local b = own(self)
  opts = options("board:write", opts, 2)
  local bits = bits_of("board:write", opts.bits, 2)
  local one = type(values) ~= "table"
  if one then values = { values } end
  if #values < 1 or #values > 256 then wrong("board:write", "1 to 256 numbers are wanted", 2) end
  local from, size = address("board:write", b, at, 2)
  if not opts.bits and one and (size == 1 or size == 2) then bits = math.tointeger(size * 8) end
  local all = {}
  for i, v in ipairs(values) do
    if not whole(v) or v < -(1 << (bits - 1)) or v >= 1 << bits then wrong("board:write", ("%s does not fit in %d bits"):format(tostring(v), bits), 2) end
    all[i] = math.tointeger(v) & ((1 << bits) - 1)
  end
  board_ask("board:write", b, 60000, 2, "write", from, all, bits)
end

-- What is on its bench, as .blit/run.json says. (In a test, one that is not
-- there skips the test: it is not for this board.)
local Skip = {}
local function bench(what, b, key, level)
  local it = b.bench[key]
  if it == nil then
    local why = ('%s has no "%s" on its bench (its board in .blit/run.json)'):format(b.name, key)
    if testing then error(setmetatable({ why = why }, Skip), 0) end
    wrong(what, why, level + 1)
  end
  return it
end
function Board:power()
  local b = own(self)
  if b._meter and (b._meter.link or b._meter).state ~= "closed" then return b._meter end
  b._meter = meter_open("board:power", bench("board:power", b, "power", 2), 2)
  return b._meter
end
function Board:can()
  local b = own(self)
  if b._bus and b._bus.state ~= "closed" then return b._bus end
  b._bus = bus_open("board:can", bench("board:can", b, "can", 2), 2)
  return b._bus
end
function Board:instrument(name)
  local b = own(self)
  local all = bench("board:instrument", b, "instruments", 2)
  local at = all[name]
  if type(at) ~= "string" then
    local why = ('%s has no instrument "%s" on its bench'):format(b.name, tostring(name))
    if testing then error(setmetatable({ why = why }, Skip), 0) end
    wrong("board:instrument", why, 2)
  end
  b._instruments = b._instruments or {}
  local open_one = b._instruments[name]
  if not open_one or open_one.state == "closed" then
    open_one = hold("board:instrument", Instrument, { asked = {} }, { kind = "instrument", name = at, address = at }, 2)
    b._instruments[name] = open_one
  end
  return open_one
end
-- One of them as a supply.
function Board:supply(name)
  local i = Board.instrument(self, name)
  i.supply = i.supply or supply_on("board:supply", i, 2)
  return i.supply
end
function Board:usb_power(on)
  local b = own(self)
  local spec = bench("board:usb_power", b, "usb_power", 2)
  if type(spec) == "table" and not trusted() then wrong("board:usb_power", "its commands are the project's own, and its folder is not trusted", 2) end
  usb_power("board:usb_power", spec, on, 2)
end
-- Off for a while (500 ms), then on.
function Board:power_cycle(ms)
  if ms ~= nil and (not whole(ms) or ms < 0) then wrong("board:power_cycle", "a time in milliseconds is wanted", 2) end
  local b = own(self)
  b:usb_power(false)
  A.sleep(math.tointeger(ms or 500))
  b:usb_power(true)
end

-- ---------------------------------------------------------------- hardware tests

local Test = {}
local Failed = {}
local collecting  -- the tests of the file being run

-- A test: hw.test("name", [{ timeout = ms, boards = {...} },] function(t) ... end).
function HW.test(name, opts, fn)
  if type(opts) == "function" then opts, fn = nil, opts end
  opts = options("blit.hardware.test", opts, 2)
  if type(name) ~= "string" or name == "" or type(fn) ~= "function" then wrong("blit.hardware.test", "a name and a function are wanted", 2) end
  if not collecting then wrong("blit.hardware.test", "hardware tests are in files named *.hw.lua, which the Tests tab runs", 2) end
  for _, t in ipairs(collecting) do if t.name == name then wrong("blit.hardware.test", ("there are two tests called %q"):format(name), 2) end end
  collecting[#collecting + 1] = { name = name, fn = fn, opts = opts, line = getinfo(2, "l").currentline }
end

local function value(v)
  if type(v) == "string" then return ("%q"):format(v) end
  return tostring(v)
end
local function fails(text, level) error(setmetatable({ text = text, level = level }, Failed), level + 1) end
local function say(t, kind, more)
  more = more or {}
  more.kind, more.run, more.test = kind, t._run, t._name
  tell(more)
end
-- A test fails where a check does not hold.
function Test:check(ok, why)
  if not ok then fails(why and tostring(why) or "the check does not hold", 2) end
  return ok
end
function Test:equal(got, want, what)
  if got ~= want then fails((what and tostring(what) .. "\n" or "") .. "Expected: " .. value(want) .. "\nReceived: " .. value(got), 2) end
end
-- A figure measured, kept with the test: { min =, max =, unit = }. One out of
-- its limits fails the test, which goes on to its end all the same.
function Test:limit(name, v, limits)
  limits = options("t:limit", limits, 2)
  if type(name) ~= "string" or type(v) ~= "number" or v ~= v or v == math.huge or v == -math.huge then wrong("t:limit", "a name and a number are wanted", 2) end
  local ok = (not limits.min or v >= limits.min) and (not limits.max or v <= limits.max)
  say(self, "measured", { name = name, value = v, unit = limits.unit, min = limits.min, max = limits.max, ok = ok })
  if not ok and not self._out then
    local at = getinfo(2, "l")
    self._out = { line = at and at.currentline, name = name, value = v, min = limits.min, max = limits.max, unit = limits.unit }
  end
  return ok
end
function Test:skip(why) error(setmetatable({ why = why and tostring(why) or "" }, Skip), 0) end
function Test:log(...)
  local all = pack(...)
  for i = 1, all.n do all[i] = tostring(all[i]) end
  say(self, "log", { text = table.concat(all, " ") })
end

-- An error, with the script's own line it is from.
local function caught(path)
  return function(e)
    local r = { e = e, line = 0 }
    for level = 2, 60 do
      local at = getinfo(level, "Sl")
      if not at then break end
      if at.source == "@" .. path and at.currentline > 0 then r.line = at.currentline break end
    end
    return r
  end
end
-- "boot.hw.lua:12: why" is its line and why.
local function parted(r, path)
  local text = type(r.e) == "string" and r.e or tostring(r.e)
  local name = path:match("[^/]+$")
  local at, rest = text:match("^[^\n]-" .. name:gsub("%p", "%%%0") .. ":(%d+): (.*)$")
  if at then return rest, tonumber(at) end
  return text, r.line
end

local function close_all(list)
  for i = #list, 1, -1 do pcall(list[i].close, list[i]) end
end

local function run_test(i, r, board, test)
  local t = setmetatable({ _board = board, board = board, _run = i, _name = test.name, test = test.name }, {
    __index = function(_, k) if Test[k] ~= nil then return Test[k] end return board[k] end })
  local began = clock()
  say(t, "begun", { line = test.line })
  for _, only in ipairs(test.opts.boards and { test.opts.boards } or {}) do
    local mine = false
    for _, name in ipairs(only) do mine = mine or name == board.name end
    if not mine then return say(t, "skipped", { text = "it is for " .. table.concat(only, ", "), ms = 0 }) end
  end
  testing = { opened = {} }
  local mine = testing
  local tidy <close> = setmetatable({}, { __close = function()  -- (also when it is stopped)
    testing = nil
    close_all(mine.opened)
    board._port, board._meter, board._bus, board._instruments = nil, nil, nil, nil
  end })
  local limit = test.opts.timeout or 300000
  local ok, bad
  local all, late = A.all({ function() ok, bad = xpcall(test.fn, caught(r.path), t) end }, { timeout = limit })
  local ms = clock() - began
  if not all then
    return say(t, "failed", { text = ("it did not end in %g s"):format(limit / 1000), line = test.line, ms = ms })
  end
  if not ok and getmetatable(bad.e) == Skip then return say(t, "skipped", { text = bad.e.why, ms = ms }) end
  if not ok then
    local text, line
    if getmetatable(bad.e) == Failed then text, line = bad.e.text, bad.line else text, line = parted(bad, r.path) end
    -- (What its serial ports said last, which says more than the line does.)
    for _, l in ipairs(mine.opened) do
      if l.tail and l.tail ~= "" and not text:find("It said:", 1, true) then say(t, "log", { text = l.name .. " said last:\n" .. last_lines(l.tail, 20) }) end
    end
    return say(t, "failed", { text = text, line = line, ms = ms })
  end
  if t._out then return say(t, "failed", { line = t._out.line, ms = ms, text = t._out.name .. " is out of its limits", name = t._out.name, value = t._out.value, min = t._out.min, max = t._out.max, unit = t._out.unit, ok = false }) end
  say(t, "passed", { ms = ms })
end

local function run_file(i, r)
  local function off(text, line) tell({ kind = "file", run = i, text = text, line = line }) end
  if not r.text then return off("cannot read " .. r.path) end
  local chunk, why = load(r.text, "@" .. r.path, "t", setmetatable({}, { __index = _G }))
  if not chunk then return off(parted({ e = why, line = 0 }, r.path)) end
  local tests = {}
  collecting = tests
  local ok, bad = xpcall(chunk, caught(r.path))
  collecting = nil
  if not ok then return off(parted(bad, r.path)) end
  local list
  ok, list = pcall(boards_of, "the board", 1)
  if not ok then return off(tostring(list)) end
  local board
  for _, b in ipairs(list) do if b.name == r.board then board = b end end
  if not board then return off("no run configuration with a board is called " .. r.board) end
  local wanted
  if r.names then
    wanted = {}
    for _, name in ipairs(r.names) do wanted[name] = true end
  end
  for _, test in ipairs(tests) do
    if not wanted or wanted[test.name] then
      if wanted then wanted[test.name] = nil end
      run_test(i, r, board, test)
    end
  end
  for _, name in ipairs(r.names or {}) do
    if wanted[name] then tell({ kind = "failed", run = i, test = name, text = "there is no test of this name any more", ms = 0 }) end
  end
end

local running
function HW._run(text)
  local runs = json(text)
  running = A(function()
    local over <close> = setmetatable({}, { __close = function(_, e)
      running = nil
      tell({ kind = "over", text = e and tostring(e) or nil })
    end })
    for i, r in ipairs(runs) do
      run_file(i, r)
      tell({ kind = "run", run = i })
    end
  end)
end
function HW._stop() if running then running:cancel() end end
)lua";

}  // namespace script

}  // namespace blit
