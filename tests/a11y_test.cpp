// Screen readers (a11y.hpp, atspi.cpp): blit's AT-SPI bridge against a bus
// of the test's own. A private D-Bus server stands in for the a11y bus and
// its registry (it answers Hello and Embed), and then asks blit what a
// reader asks (the role, name, state and text of what has the keyboard,
// the line at the caret) and hears what blit says (focus, the caret moved,
// text put in, an announcement).
#include <dbus/dbus.h>
#include <poll.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "a11y.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (std::getenv("A11Y_TEST_TIMES")) {
        static const auto t0 = std::chrono::steady_clock::now();
        std::printf("%6lld ms  %s\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()), what);
    }
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

std::vector<DBusWatch*> watches;
DBusConnection* peer = nullptr;  // blit's connection, as the server has it
std::mutex mu;
std::vector<std::string> heard;  // the signals blit sent: "Member detail d1 d2 any"
std::string blit_name = ":1.7";

dbus_bool_t add_watch(DBusWatch* w, void*) {
    watches.push_back(w);
    return TRUE;
}
void remove_watch(DBusWatch* w, void*) { std::erase(watches, w); }

// What the bus and the registry answer, and what is heard.
DBusHandlerResult filter(DBusConnection* c, DBusMessage* m, void*) {
    const int type = dbus_message_get_type(m);
    const char* member = dbus_message_get_member(m);
    if (type == DBUS_MESSAGE_TYPE_METHOD_CALL && member && std::strcmp(member, "Hello") == 0) {
        DBusMessage* r = dbus_message_new_method_return(m);
        const char* n = blit_name.c_str();
        dbus_message_append_args(r, DBUS_TYPE_STRING, &n, DBUS_TYPE_INVALID);
        dbus_connection_send(c, r, nullptr);
        dbus_message_unref(r);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (type == DBUS_MESSAGE_TYPE_METHOD_CALL && member && std::strcmp(member, "Embed") == 0) {
        DBusMessage* r = dbus_message_new_method_return(m);
        DBusMessageIter it, st;
        dbus_message_iter_init_append(r, &it);
        dbus_message_iter_open_container(&it, DBUS_TYPE_STRUCT, nullptr, &st);
        const char* bus = ":1.0";
        const char* path = "/org/a11y/atspi/accessible/root";
        dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &bus);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_OBJECT_PATH, &path);
        dbus_message_iter_close_container(&it, &st);
        dbus_connection_send(c, r, nullptr);
        dbus_message_unref(r);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (type == DBUS_MESSAGE_TYPE_SIGNAL) {
        DBusMessageIter it;
        std::string said = std::string(member ? member : "?");
        if (dbus_message_iter_init(m, &it)) {
            const char* detail = "";
            int d1 = 0, d2 = 0;
            if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) dbus_message_iter_get_basic(&it, &detail);
            dbus_message_iter_next(&it);
            if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_INT32) dbus_message_iter_get_basic(&it, &d1);
            dbus_message_iter_next(&it);
            if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_INT32) dbus_message_iter_get_basic(&it, &d2);
            dbus_message_iter_next(&it);
            std::string any;
            if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
                DBusMessageIter v;
                dbus_message_iter_recurse(&it, &v);
                if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_STRING) {
                    const char* s = "";
                    dbus_message_iter_get_basic(&v, &s);
                    any = s;
                }
            }
            said += " " + std::string(detail) + " " + std::to_string(d1) + " " + std::to_string(d2) + (any.empty() ? "" : " " + any);
        }
        std::lock_guard lock(mu);
        heard.push_back(said + " @" + dbus_message_get_path(m));
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

void new_connection(DBusServer*, DBusConnection* c, void*) {
    dbus_connection_ref(c);
    dbus_connection_add_filter(c, filter, nullptr, nullptr);
    peer = c;
}

// A call to blit: its reply, as text (strings, numbers, arrays, structs).
void text_of(DBusMessageIter* it, std::string* out) {
    for (bool more = true; more && dbus_message_iter_get_arg_type(it) != DBUS_TYPE_INVALID; more = dbus_message_iter_next(it)) {
        const int t = dbus_message_iter_get_arg_type(it);
        if (!out->empty() && out->back() != '(' && out->back() != '[') *out += " ";
        if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH) {
            const char* s = "";
            dbus_message_iter_get_basic(it, &s);
            *out += s;
        } else if (t == DBUS_TYPE_INT32 || t == DBUS_TYPE_UINT32) {
            dbus_uint32_t v = 0;
            dbus_message_iter_get_basic(it, &v);
            *out += t == DBUS_TYPE_INT32 ? std::to_string(static_cast<int>(v)) : std::to_string(v);
        } else if (t == DBUS_TYPE_BOOLEAN) {
            dbus_bool_t b = 0;
            dbus_message_iter_get_basic(it, &b);
            *out += b ? "true" : "false";
        } else if (t == DBUS_TYPE_STRUCT || t == DBUS_TYPE_ARRAY || t == DBUS_TYPE_VARIANT || t == DBUS_TYPE_DICT_ENTRY) {
            DBusMessageIter sub;
            dbus_message_iter_recurse(it, &sub);
            *out += t == DBUS_TYPE_ARRAY ? "[" : t == DBUS_TYPE_STRUCT ? "(" : "";
            text_of(&sub, out);
            *out += t == DBUS_TYPE_ARRAY ? "]" : t == DBUS_TYPE_STRUCT ? ")" : "";
        }
    }
}

std::atomic<bool> asking{false};

std::string ask(const char* path, const char* iface, const char* member, std::vector<std::pair<int, std::string>> args = {}) {
    DBusMessage* m = dbus_message_new_method_call(blit_name.c_str(), path, iface, member);
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    for (const auto& [type, v] : args) {
        if (type == DBUS_TYPE_STRING) {
            const char* s = v.c_str();
            dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &s);
        } else if (type == DBUS_TYPE_INT32) {
            const dbus_int32_t n = std::atoi(v.c_str());
            dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &n);
        } else {
            const dbus_uint32_t n = static_cast<dbus_uint32_t>(std::atoi(v.c_str()));
            dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &n);
        }
    }
    DBusError err;
    dbus_error_init(&err);
    DBusMessage* r = dbus_connection_send_with_reply_and_block(peer, m, 3000, &err);
    dbus_message_unref(m);
    std::string out;
    if (!r) {
        out = std::string("error: ") + (err.name ? err.name : "?");
        dbus_error_free(&err);
        return out;
    }
    if (dbus_message_get_type(r) == DBUS_MESSAGE_TYPE_ERROR) out = std::string("error: ") + (dbus_message_get_error_name(r) ? dbus_message_get_error_name(r) : "");
    else if (dbus_message_iter_init(r, &it)) text_of(&it, &out);
    dbus_message_unref(r);
    return out;
}

// The server's side, until blit has connected: its watches polled.
void serve_until_connected(DBusServer*) {
    for (int turns = 0; !peer && turns < 500; ++turns) {
        std::vector<pollfd> fds;
        for (DBusWatch* w : watches)
            if (dbus_watch_get_enabled(w)) fds.push_back({dbus_watch_get_unix_fd(w), POLLIN, 0});
        poll(fds.data(), fds.size(), 10);
        for (size_t i = 0; i < fds.size(); ++i)
            if (fds[i].revents & POLLIN)
                for (DBusWatch* w : watches)
                    if (dbus_watch_get_unix_fd(w) == fds[i].fd) dbus_watch_handle(w, DBUS_WATCH_READABLE);
    }
}

void pump_for(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < until) dbus_connection_read_write_dispatch(peer, 10);
}

bool heard_one(const std::string& what) {
    for (int i = 0; i < 100; ++i) {
        {
            std::lock_guard lock(mu);
            for (const std::string& h : heard)
                if (h == what) return true;
        }
        pump_for(10);
    }
    std::lock_guard lock(mu);
    std::printf("    (heard:");
    for (const std::string& h : heard) std::printf(" [%s]", h.c_str());
    std::printf(")\n");
    return false;
}

}  // namespace

int main() {
    check("characters of bytes", std::to_string(a11y_chars("a\xC3\xA9z", 3)), "2");
    check("bytes of characters", std::to_string(a11y_bytes("a\xC3\xA9z", 2)), "3");
    check("past the end", std::to_string(a11y_bytes("ab", 9)), "2");

    dbus_threads_init_default();
    DBusError err;
    dbus_error_init(&err);
    DBusServer* server = dbus_server_listen("unix:tmpdir=/tmp", &err);
    if (!server) {
        std::printf("SKIP: no D-Bus server here: %s\n", err.message ? err.message : "?");
        return failed ? 1 : 0;
    }
    dbus_server_set_watch_functions(server, add_watch, remove_watch, nullptr, nullptr, nullptr);
    dbus_server_set_new_connection_function(server, new_connection, nullptr, nullptr);
    char* address = dbus_server_get_address(server);
    setenv("AT_SPI_BUS_ADDRESS", address, 1);
    dbus_free(address);

    // blit connects (Hello) while the server takes it in.
    std::unique_ptr<A11y> a11y;
    std::string why;
    std::thread starting([&] { a11y = A11y::start("blit", &why); });
    serve_until_connected(server);
    if (!peer) {
        starting.join();
        check("blit connected to the bus", why, "connected");
        return 1;
    }
    std::thread bus([] { pump_for(1500); });
    starting.join();
    bus.join();
    check("the bridge started", a11y ? "yes" : "no: " + why, "yes");
    if (!a11y) return 1;

    // A file has the keyboard.
    std::string text = "int main() {\n    return 0;\n}\n";
    A11yFocus f;
    f.id = 1;
    f.kind = A11yFocus::kText;
    f.name = "main.cpp";
    f.rev = 1;
    f.text = [&] { return text; };
    f.caret = 17;  // (on "return")
    f.editable = true;
    a11y->update(f);
    check("focus: said", heard_one("StateChanged focused 1 0 @/org/a11y/atspi/accessible/f1") ? "yes" : "no", "yes");
    const char* focus = "/org/a11y/atspi/accessible/f1";
    check("the root: an application", ask("/org/a11y/atspi/accessible/root", "org.a11y.atspi.Accessible", "GetRole"), "75");
    check("the root's child: the window", ask("/org/a11y/atspi/accessible/root", "org.a11y.atspi.Accessible", "GetChildren"), "[(:1.7 /org/a11y/atspi/accessible/frame)]");
    check("the window's child: what has the keyboard", ask("/org/a11y/atspi/accessible/frame", "org.a11y.atspi.Accessible", "GetChildAtIndex", {{DBUS_TYPE_INT32, "0"}}),
          "(:1.7 /org/a11y/atspi/accessible/f1)");
    check("its role: text", ask(focus, "org.a11y.atspi.Accessible", "GetRoleName"), "text");
    check("its name", ask(focus, "org.freedesktop.DBus.Properties", "Get", {{DBUS_TYPE_STRING, "org.a11y.atspi.Accessible"}, {DBUS_TYPE_STRING, "Name"}}), "main.cpp");
    check("its states: focused, editable, multi-line (bits 7 8 11 12 17 24 25 30, 38)", ask(focus, "org.a11y.atspi.Accessible", "GetState"), "[1124211072 64]");
    check("its text", ask(focus, "org.a11y.atspi.Text", "GetText", {{DBUS_TYPE_INT32, "0"}, {DBUS_TYPE_INT32, "-1"}}), text);
    check("the caret", ask(focus, "org.freedesktop.DBus.Properties", "Get", {{DBUS_TYPE_STRING, "org.a11y.atspi.Text"}, {DBUS_TYPE_STRING, "CaretOffset"}}), "17");
    check("the line at the caret", ask(focus, "org.a11y.atspi.Text", "GetStringAtOffset", {{DBUS_TYPE_INT32, "17"}, {DBUS_TYPE_UINT32, "3"}}), "    return 0;\n 13 27");
    check("the word at the caret", ask(focus, "org.a11y.atspi.Text", "GetTextAtOffset", {{DBUS_TYPE_INT32, "17"}, {DBUS_TYPE_UINT32, "1"}}), "return  17 24");
    check("the line before", ask(focus, "org.a11y.atspi.Text", "GetTextBeforeOffset", {{DBUS_TYPE_INT32, "17"}, {DBUS_TYPE_UINT32, "5"}}), "int main() {\n 0 13");
    check("an object gone: an error", ask("/org/a11y/atspi/accessible/f9", "org.a11y.atspi.Accessible", "GetRole"), "error: org.freedesktop.DBus.Error.UnknownObject");

    // Typing: the text put in and the caret, said.
    text = "int main() {\n    return 10;\n}\n";
    f.rev = 2;
    f.caret = 25;
    a11y->update(f);
    check("text put in: said", heard_one("TextChanged insert 24 1 1 @/org/a11y/atspi/accessible/f1") ? "yes" : "no", "yes");
    check("the caret moved: said", heard_one("TextCaretMoved  25 0 @/org/a11y/atspi/accessible/f1") ? "yes" : "no", "yes");

    // The box that finds things: another object, focused.
    f.id = 2;
    f.kind = A11yFocus::kEntry;
    f.name = "Command search";
    f.text = [] { return std::string("wrap"); };
    f.rev = 3;
    f.caret = 4;
    a11y->update(f);
    check("another thing has the keyboard: said", heard_one("StateChanged focused 1 0 @/org/a11y/atspi/accessible/f2") ? "yes" : "no", "yes");
    check("its role: an entry", ask("/org/a11y/atspi/accessible/f2", "org.a11y.atspi.Accessible", "GetRoleName"), "entry");
    check("the one before: gone", ask(focus, "org.a11y.atspi.Accessible", "GetRole"), "error: org.freedesktop.DBus.Error.UnknownObject");

    // A message: an announcement (an error's, at once).
    a11y->announce("Build failed: 2 errors", true);
    check("a message: announced", heard_one("Announcement  2 0 Build failed: 2 errors @/org/a11y/atspi/accessible/frame") ? "yes" : "no", "yes");

    std::thread draining([] { pump_for(300); });
    a11y.reset();
    draining.join();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("a11y ok\n");
    return failed ? 1 : 0;
}
