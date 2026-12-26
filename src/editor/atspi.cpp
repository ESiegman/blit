// Screen readers (macOS: VoiceOver, at the end). On Linux: AT-SPI, the protocol Orca reads GTK's and Qt's
// windows by, spoken over D-Bus on the accessibility bus. blit draws its
// own window, so it answers for itself: an application (the root), its
// window (a frame), and in it the thing with the keyboard (a text with its
// caret and selection, the box that finds things, a row), and it says when
// that changes (focus, the caret moved, text put in or taken out) and what
// the messages say (announcements, as a live region's).
//
// libdbus is opened when blit starts (dlopen), not linked: a machine
// without it, or with no accessibility bus, has blit as it was. Its calls
// are answered on a thread of its own, from a copy of what has the
// keyboard that the App's thread keeps up to date (A11y::update).
#include "a11y.hpp"
#include "threadstart.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <dlfcn.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include "macapp.h"
#endif

namespace blit {

u64 a11y_chars(const std::string& text, u64 bytes) {
    bytes = std::min<u64>(bytes, text.size());
    u64 n = 0;
    for (u64 i = 0; i < bytes; ++i) n += (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80;
    return n;
}

u64 a11y_bytes(const std::string& text, u64 chars) {
    u64 i = 0;
    for (u64 n = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) continue;
        if (n++ == chars) return i;
    }
    return text.size();
}

#if defined(__linux__)

namespace {

// ---------------------------------------------------------------- libdbus, as opened

// (Its types as its ABI has them: opaque handles, and the two structs a
// caller keeps on its stack, with room to spare.)
struct DBusConnection;
struct DBusMessage;
struct DBusError {
    const char* name;
    const char* message;
    unsigned bits;
    void* pad;
};
struct alignas(8) DBusMessageIter {
    unsigned char room[128];
};
using dbool = unsigned;
struct DBusObjectPathVTable {
    void (*unregister)(DBusConnection*, void*);
    int (*message)(DBusConnection*, DBusMessage*, void*);
    void (*pad1)(void*);
    void (*pad2)(void*);
    void (*pad3)(void*);
    void (*pad4)(void*);
};
enum : int { kHandled = 0, kNotYetHandled = 1 };
enum : int { kMethodCall = 1, kMethodReturn = 2, kError = 3, kSignal = 4 };

struct Dbus {
    void* lib = nullptr;
#define BLIT_DBUS(ret, name, args) ret(*name) args = nullptr;
#define BLIT_DBUS_ALL                                                                                                          \
    BLIT_DBUS(void, error_init, (DBusError*))                                                                                  \
    BLIT_DBUS(void, error_free, (DBusError*))                                                                                  \
    BLIT_DBUS(dbool, threads_init_default, ())                                                                                 \
    BLIT_DBUS(DBusConnection*, connection_open_private, (const char*, DBusError*))                                             \
    BLIT_DBUS(dbool, bus_register, (DBusConnection*, DBusError*))                                                              \
    BLIT_DBUS(const char*, bus_get_unique_name, (DBusConnection*))                                                             \
    BLIT_DBUS(void, connection_close, (DBusConnection*))                                                                       \
    BLIT_DBUS(void, connection_unref, (DBusConnection*))                                                                       \
    BLIT_DBUS(void, connection_set_exit_on_disconnect, (DBusConnection*, dbool))                                               \
    BLIT_DBUS(dbool, connection_send, (DBusConnection*, DBusMessage*, unsigned*))                                              \
    BLIT_DBUS(DBusMessage*, connection_send_with_reply_and_block, (DBusConnection*, DBusMessage*, int, DBusError*))            \
    BLIT_DBUS(void, connection_flush, (DBusConnection*))                                                                       \
    BLIT_DBUS(dbool, connection_read_write_dispatch, (DBusConnection*, int))                                                   \
    BLIT_DBUS(dbool, connection_register_fallback, (DBusConnection*, const char*, const DBusObjectPathVTable*, void*))         \
    BLIT_DBUS(DBusMessage*, message_new_method_call, (const char*, const char*, const char*, const char*))                     \
    BLIT_DBUS(DBusMessage*, message_new_method_return, (DBusMessage*))                                                         \
    BLIT_DBUS(DBusMessage*, message_new_error, (DBusMessage*, const char*, const char*))                                       \
    BLIT_DBUS(DBusMessage*, message_new_signal, (const char*, const char*, const char*))                                       \
    BLIT_DBUS(void, message_unref, (DBusMessage*))                                                                             \
    BLIT_DBUS(int, message_get_type, (DBusMessage*))                                                                           \
    BLIT_DBUS(const char*, message_get_path, (DBusMessage*))                                                                   \
    BLIT_DBUS(const char*, message_get_interface, (DBusMessage*))                                                              \
    BLIT_DBUS(const char*, message_get_member, (DBusMessage*))                                                                 \
    BLIT_DBUS(dbool, message_iter_init, (DBusMessage*, DBusMessageIter*))                                                      \
    BLIT_DBUS(void, message_iter_init_append, (DBusMessage*, DBusMessageIter*))                                                \
    BLIT_DBUS(dbool, message_iter_append_basic, (DBusMessageIter*, int, const void*))                                          \
    BLIT_DBUS(dbool, message_iter_open_container, (DBusMessageIter*, int, const char*, DBusMessageIter*))                      \
    BLIT_DBUS(dbool, message_iter_close_container, (DBusMessageIter*, DBusMessageIter*))                                       \
    BLIT_DBUS(int, message_iter_get_arg_type, (DBusMessageIter*))                                                              \
    BLIT_DBUS(void, message_iter_get_basic, (DBusMessageIter*, void*))                                                         \
    BLIT_DBUS(dbool, message_iter_next, (DBusMessageIter*))                                                                    \
    BLIT_DBUS(void, message_iter_recurse, (DBusMessageIter*, DBusMessageIter*))
    BLIT_DBUS_ALL
#undef BLIT_DBUS
    bool open() {
        lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return false;
        bool ok = true;
#define BLIT_DBUS(ret, name, args) \
    name = reinterpret_cast<ret(*) args>(dlsym(lib, "dbus_" #name)); \
    ok = ok && name;
        BLIT_DBUS_ALL
#undef BLIT_DBUS
        return ok;
    }
};

Dbus& dbus() {
    static Dbus d;
    return d;
}

// Writing a message's arguments.
struct Out {
    DBusMessageIter it{};
    Out(DBusMessage* m) { dbus().message_iter_init_append(m, &it); }
    Out() = default;
    void str(const std::string& s) {
        const char* p = s.c_str();
        dbus().message_iter_append_basic(&it, 's', &p);
    }
    void path(const std::string& s) {
        const char* p = s.c_str();
        dbus().message_iter_append_basic(&it, 'o', &p);
    }
    void i32(i64 v) {
        const int x = static_cast<int>(std::clamp<i64>(v, INT32_MIN, INT32_MAX));
        dbus().message_iter_append_basic(&it, 'i', &x);
    }
    void u32(u32 v) { dbus().message_iter_append_basic(&it, 'u', &v); }
    void boolean(bool v) {
        const dbool b = v;
        dbus().message_iter_append_basic(&it, 'b', &b);
    }
    void dbl(double v) { dbus().message_iter_append_basic(&it, 'd', &v); }
    void i16(int v) {
        const short s = static_cast<short>(v);
        dbus().message_iter_append_basic(&it, 'n', &s);
    }
    Out open(int type, const char* sig) {
        Out sub;
        dbus().message_iter_open_container(&it, type, sig, &sub.it);
        return sub;
    }
    void close(Out& sub) { dbus().message_iter_close_container(&it, &sub.it); }
};

// Reading them (only the plain kinds a call to blit has).
struct In {
    DBusMessageIter it{};
    bool any = false;
    explicit In(DBusMessage* m) { any = dbus().message_iter_init(m, &it); }
    i64 i32() {
        i64 out = 0;
        if (any && dbus().message_iter_get_arg_type(&it) == 'i') {
            int v = 0;
            dbus().message_iter_get_basic(&it, &v);
            out = v;
        } else if (any && dbus().message_iter_get_arg_type(&it) == 'u') {
            unsigned v = 0;
            dbus().message_iter_get_basic(&it, &v);
            out = v;
        }
        if (any) any = dbus().message_iter_next(&it);
        return out;
    }
    std::string str() {
        std::string out;
        if (any && (dbus().message_iter_get_arg_type(&it) == 's' || dbus().message_iter_get_arg_type(&it) == 'o')) {
            const char* p = nullptr;
            dbus().message_iter_get_basic(&it, &p);
            if (p) out = p;
        }
        if (any) any = dbus().message_iter_next(&it);
        return out;
    }
};

constexpr const char* kPathBase = "/org/a11y/atspi/accessible";
constexpr const char* kRootPath = "/org/a11y/atspi/accessible/root";
constexpr const char* kFramePath = "/org/a11y/atspi/accessible/frame";
constexpr const char* kNullPath = "/org/a11y/atspi/null";

// AtspiRole's numbers, and AtspiStateType's bits.
enum : u32 { kRoleFrame = 23, kRoleLabel = 29, kRoleListItem = 32, kRoleTerminal = 60, kRoleText = 61, kRoleApplication = 75, kRoleEntry = 79 };
enum : u32 { kStActive = 1, kStEditable = 7, kStEnabled = 8, kStFocusable = 11, kStFocused = 12, kStMultiLine = 17, kStSelectable = 22, kStSelected = 23,
             kStSensitive = 24, kStShowing = 25, kStSingleLine = 26, kStVisible = 30, kStSelectableText = 38 };

class AtSpi final : public A11y {
public:
    ~AtSpi() override {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        for (DBusMessage* m : outbox_) dbus().message_unref(m);
        if (conn_) {
            dbus().connection_close(conn_);
            dbus().connection_unref(conn_);
        }
    }

    bool begin(const std::string& app, const std::string& address, std::string* why) {
        app_ = app;
        DBusError err;
        dbus().error_init(&err);
        conn_ = dbus().connection_open_private(address.c_str(), &err);
        if (!conn_ || !dbus().bus_register(conn_, &err)) {
            if (why) *why = std::string("the accessibility bus: ") + (err.message ? err.message : "no answer");
            dbus().error_free(&err);
            return false;
        }
        dbus().connection_set_exit_on_disconnect(conn_, 0);
        if (const char* u = dbus().bus_get_unique_name(conn_)) bus_name_ = u;
        static const DBusObjectPathVTable vt = {nullptr, &AtSpi::on_message, nullptr, nullptr, nullptr, nullptr};
        dbus().connection_register_fallback(conn_, kPathBase, &vt, this);
        thread_ = thread_start([this] { run(); });
        return true;
    }

    void update(const A11yFocus& f) override {
        std::vector<DBusMessage*> said;
        {
            std::lock_guard lock(mu_);
            const bool moved = f.id != now_.id || !seen_;
            const bool retext = moved || f.rev != now_.rev;
            const std::string old_text = text_;
            const u64 old_caret = caret_, old_s0 = sel0_, old_s1 = sel1_;
            const std::string old_path = path_of(now_.id);
            const std::string old_name = now_.name;
            now_.id = f.id, now_.kind = f.kind, now_.name = f.name, now_.description = f.description, now_.rev = f.rev, now_.editable = f.editable;
            if (retext) text_ = f.text ? f.text() : std::string();
            caret_ = a11y_chars(text_, f.caret);
            sel0_ = a11y_chars(text_, std::min(f.sel0, f.sel1));
            sel1_ = a11y_chars(text_, std::max(f.sel0, f.sel1));
            const std::string path = path_of(now_.id);
            if (moved) {
                if (seen_) said.push_back(event(old_path, "StateChanged", "focused", 0, 0));
                said.push_back(event(kFramePath, "ChildrenChanged", "add", 0, 0, path));
                said.push_back(event(path, "StateChanged", "focused", 1, 0));
                seen_ = true;
            } else {
                if (f.name != old_name) said.push_back(event(path, "PropertyChange", "accessible-name", 0, 0, f.name));
                if (retext && text_ != old_text) {
                    // (What changed: what is between the same start and the same end.)
                    size_t a = 0;
                    while (a < old_text.size() && a < text_.size() && old_text[a] == text_[a]) ++a;
                    while (a > 0 && (static_cast<unsigned char>(text_[a]) & 0xC0) == 0x80) --a;
                    size_t b = 0;
                    while (b < old_text.size() - a && b < text_.size() - a && old_text[old_text.size() - 1 - b] == text_[text_.size() - 1 - b]) ++b;
                    while (b > 0 && (static_cast<unsigned char>(old_text[old_text.size() - b]) & 0xC0) == 0x80) --b;
                    const std::string gone = old_text.substr(a, old_text.size() - b - a), put = text_.substr(a, text_.size() - b - a);
                    const u64 at = a11y_chars(text_, a);
                    if (!gone.empty()) said.push_back(event(path, "TextChanged", "delete", static_cast<i64>(at), static_cast<i64>(a11y_chars(gone, gone.size())), gone));
                    if (!put.empty()) said.push_back(event(path, "TextChanged", "insert", static_cast<i64>(at), static_cast<i64>(a11y_chars(put, put.size())), put));
                }
            }
            if (moved || caret_ != old_caret) said.push_back(event(path, "TextCaretMoved", "", static_cast<i64>(caret_), 0));
            if (!moved && (sel0_ != old_s0 || sel1_ != old_s1)) said.push_back(event(path, "TextSelectionChanged", "", 0, 0));
        }
        send(said);
    }

    void announce(const std::string& text, bool urgent) override {
        std::vector<DBusMessage*> said;
        said.push_back(event(kFramePath, "Announcement", "", urgent ? 2 : 1, 0, text));
        send(said);
    }

private:
    DBusConnection* conn_ = nullptr;
    std::string app_, bus_name_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex mu_;
    std::mutex out_mu_;
    std::vector<DBusMessage*> outbox_;  // (events said on the App's thread, for the bridge's to send)
    A11yFocus now_;  // (without its text function: text_ is its text)
    std::string text_;
    u64 caret_ = 0, sel0_ = 0, sel1_ = 0;  // (in characters)
    bool seen_ = false;
    std::string parent_bus_ = "org.a11y.atspi.Registry", parent_path_ = kRootPath;

    static std::string path_of(u64 id) { return std::string(kPathBase) + "/f" + std::to_string(id); }

    // (Sent by the bridge's thread, the one that reads and writes the
    // connection: another thread's flush would wait on it for its turn.)
    void send(std::vector<DBusMessage*>& said) {
        std::lock_guard lock(out_mu_);
        for (DBusMessage* m : said)
            if (m) outbox_.push_back(m);
    }
    void send_queued() {
        std::vector<DBusMessage*> out;
        {
            std::lock_guard lock(out_mu_);
            out.swap(outbox_);
        }
        for (DBusMessage* m : out) dbus().connection_send(conn_, m, nullptr), dbus().message_unref(m);
    }

    // An event as AT-SPI's are: org.a11y.atspi.Event.Object, its kind's detail and two numbers, what it is about, no properties.
    DBusMessage* event(const std::string& path, const char* member, const char* detail, i64 d1, i64 d2, const std::string& about = {}) {
        DBusMessage* m = dbus().message_new_signal(path.c_str(), "org.a11y.atspi.Event.Object", member);
        if (!m) return nullptr;
        Out o(m);
        o.str(detail);
        o.i32(d1);
        o.i32(d2);
        if (std::strcmp(member, "ChildrenChanged") == 0) {  // (the child: a reference)
            Out v = o.open('v', "(so)");
            Out r = v.open('r', nullptr);
            r.str(bus_name_);
            r.path(about);
            v.close(r);
            o.close(v);
        } else {
            Out v = o.open('v', "s");
            v.str(about);
            o.close(v);
        }
        Out props = o.open('a', "{sv}");
        o.close(props);
        return m;
    }

    void run() {
        // Made known to the registry (the readers find blit's root there).
        if (DBusMessage* m = dbus().message_new_method_call("org.a11y.atspi.Registry", kRootPath, "org.a11y.atspi.Socket", "Embed")) {
            {
                Out o(m);
                Out r = o.open('r', nullptr);
                r.str(bus_name_);
                r.path(kRootPath);
                o.close(r);
            }
            DBusError err;
            dbus().error_init(&err);
            if (DBusMessage* reply = dbus().connection_send_with_reply_and_block(conn_, m, 3000, &err)) {
                DBusMessageIter it{}, sub{};
                if (dbus().message_iter_init(reply, &it) && dbus().message_iter_get_arg_type(&it) == 'r') {
                    dbus().message_iter_recurse(&it, &sub);
                    const char* p = nullptr;
                    if (dbus().message_iter_get_arg_type(&sub) == 's') dbus().message_iter_get_basic(&sub, &p), parent_bus_ = p ? p : "";
                    dbus().message_iter_next(&sub);
                    if (dbus().message_iter_get_arg_type(&sub) == 'o') dbus().message_iter_get_basic(&sub, &p), parent_path_ = p ? p : kRootPath;
                }
                dbus().message_unref(reply);
            }
            dbus().error_free(&err);
            dbus().message_unref(m);
        }
        while (!stop_ && dbus().connection_read_write_dispatch(conn_, 40)) send_queued();
        send_queued();
        dbus().connection_flush(conn_);
    }

    static int on_message(DBusConnection*, DBusMessage* m, void* self) { return static_cast<AtSpi*>(self)->answer(m); }

    enum Which { kRoot, kFrame, kFocus, kGone };
    Which which(const std::string& path) {
        if (path == kRootPath) return kRoot;
        if (path == kFramePath) return kFrame;
        return path == path_of(now_.id) && seen_ ? kFocus : kGone;
    }

    void ref(Out& o, const std::string& bus, const std::string& path) {
        Out r = o.open('r', nullptr);
        r.str(bus);
        r.path(path);
        o.close(r);
    }

    u32 role(Which w) const {
        if (w == kRoot) return kRoleApplication;
        if (w == kFrame) return kRoleFrame;
        switch (now_.kind) {
            case A11yFocus::kText: return kRoleText;
            case A11yFocus::kTerminal: return kRoleTerminal;
            case A11yFocus::kEntry: return kRoleEntry;
            case A11yFocus::kListItem: return kRoleListItem;
            default: return kRoleLabel;
        }
    }
    static const char* role_name(u32 r) {
        switch (r) {
            case kRoleApplication: return "application";
            case kRoleFrame: return "frame";
            case kRoleText: return "text";
            case kRoleTerminal: return "terminal";
            case kRoleEntry: return "entry";
            case kRoleListItem: return "list item";
            default: return "label";
        }
    }
    std::string name(Which w) const { return w == kRoot ? app_ : w == kFrame ? app_ : now_.name; }

    void states(Out& o, Which w) {
        u64 bits = 1ull << kStEnabled | 1ull << kStSensitive | 1ull << kStShowing | 1ull << kStVisible;
        if (w == kFrame) bits |= 1ull << kStActive;
        if (w == kFocus) {
            bits |= 1ull << kStFocusable | 1ull << kStFocused;
            if (now_.kind == A11yFocus::kText || now_.kind == A11yFocus::kTerminal) bits |= 1ull << kStMultiLine | 1ull << kStSelectableText;
            if (now_.kind == A11yFocus::kEntry) bits |= 1ull << kStSingleLine | 1ull << kStSelectableText;
            if (now_.kind == A11yFocus::kListItem) bits |= 1ull << kStSelectable | 1ull << kStSelected;
            if (now_.editable) bits |= 1ull << kStEditable;
        }
        Out a = o.open('a', "u");
        a.u32(static_cast<u32>(bits));
        a.u32(static_cast<u32>(bits >> 32));
        o.close(a);
    }

    // A text's piece around a character, by AT-SPI's granularity (0 a
    // character, 1 a word, 2 a sentence, 3 a line, 4 a paragraph) or its
    // older boundaries (0 a character, 1 2 a word's start or end, 3 4 a
    // sentence's, 5 6 a line's): the piece, its start and its end, in characters.
    void piece(Out& o, i64 at_c, u32 kind, bool boundary, int step) {
        const std::string& t = text_;
        const u64 count = a11y_chars(t, t.size());
        u64 at = a11y_bytes(t, static_cast<u64>(std::clamp<i64>(at_c, 0, static_cast<i64>(count))));
        auto line_of = [&](u64 b, u64* lo, u64* hi) {
            *lo = b == 0 ? 0 : t.rfind('\n', b - 1) == std::string::npos ? 0 : t.rfind('\n', b - 1) + 1;
            const size_t nl = t.find('\n', b);
            *hi = nl == std::string::npos ? t.size() : nl + 1;
        };
        auto word_of = [&](u64 b, u64* lo, u64* hi) {
            auto wordy = [&](u64 i) { return i < t.size() && (std::isalnum(static_cast<unsigned char>(t[i])) || t[i] == '_' || (static_cast<unsigned char>(t[i]) & 0x80)); };
            u64 a = b, z = b;
            while (a > 0 && wordy(a - 1)) --a;
            while (z < t.size() && wordy(z)) ++z;
            while (z < t.size() && !wordy(z) && t[z] != '\n') ++z;  // (and the spaces after it, as GTK's)
            *lo = a, *hi = z;
        };
        u64 lo = at, hi = at;
        const bool line = boundary ? kind == 5 || kind == 6 || kind == 3 || kind == 4 : kind >= 2;
        const bool word = boundary ? kind == 1 || kind == 2 : kind == 1;
        auto find = [&](u64 b) {
            if (line) line_of(b, &lo, &hi);
            else if (word) word_of(b, &lo, &hi);
            else lo = b, hi = std::min<u64>(t.size(), a11y_bytes(t, a11y_chars(t, b) + 1));
        };
        find(at);
        if (step < 0 && lo > 0) find(lo - 1);
        else if (step > 0 && hi < t.size()) find(hi);
        else if (step != 0) lo = hi = step < 0 ? 0 : t.size();
        o.str(t.substr(lo, hi - lo));
        o.i32(static_cast<i64>(a11y_chars(t, lo)));
        o.i32(static_cast<i64>(a11y_chars(t, hi)));
    }

    void property(Out& v, Which w, const std::string& iface, const std::string& prop, bool* known) {
        *known = true;
        if (prop == "Name") v.str(name(w));
        else if (prop == "Description") v.str(w == kFocus ? now_.description : std::string());
        else if (prop == "Locale") v.str("");
        else if (prop == "AccessibleId") v.str(w == kRoot ? "root" : w == kFrame ? "frame" : "focus");
        else if (prop == "Parent") {
            if (w == kRoot) ref(v, parent_bus_, parent_path_);
            else ref(v, bus_name_, w == kFrame ? kRootPath : kFramePath);
        } else if (prop == "ChildCount") v.i32(w == kFocus ? 0 : 1);
        else if (prop == "ToolkitName") v.str("blit");
        else if (prop == "Version" || prop == "ToolkitVersion") v.str("1");
        else if (prop == "AtspiVersion") v.str("2.1");
        else if (prop == "Id") v.i32(0);
        else if (prop == "CharacterCount") v.i32(static_cast<i64>(a11y_chars(text_, text_.size())));
        else if (prop == "CaretOffset") v.i32(static_cast<i64>(caret_));
        else *known = false;
        (void)iface;
    }

    static const char* signature_of(const std::string& prop) {
        if (prop == "Parent") return "(so)";
        if (prop == "ChildCount" || prop == "Id" || prop == "CharacterCount" || prop == "CaretOffset") return "i";
        return "s";
    }

    int answer(DBusMessage* m) {
        if (dbus().message_get_type(m) != kMethodCall) return kNotYetHandled;
        const std::string path = dbus().message_get_path(m) ? dbus().message_get_path(m) : "";
        const std::string iface = dbus().message_get_interface(m) ? dbus().message_get_interface(m) : "";
        const std::string member = dbus().message_get_member(m) ? dbus().message_get_member(m) : "";
        std::lock_guard lock(mu_);
        const Which w = which(path);
        if (w == kGone) {
            if (DBusMessage* e = dbus().message_new_error(m, "org.freedesktop.DBus.Error.UnknownObject", "gone")) send_one(e);
            return kHandled;
        }
        DBusMessage* r = dbus().message_new_method_return(m);
        if (!r) return kHandled;
        Out o(r);
        In in(m);
        bool ok = true;
        if (iface == "org.freedesktop.DBus.Properties" && member == "Get") {
            const std::string i = in.str(), prop = in.str();
            Out v = o.open('v', signature_of(prop));
            bool known = false;
            property(v, w, i, prop, &known);
            o.close(v);
            ok = known;
        } else if (iface == "org.freedesktop.DBus.Properties" && member == "GetAll") {
            const std::string i = in.str();
            Out a = o.open('a', "{sv}");
            std::vector<const char*> props;
            if (i == "org.a11y.atspi.Accessible") props = {"Name", "Description", "Parent", "ChildCount", "Locale", "AccessibleId"};
            else if (i == "org.a11y.atspi.Application") props = {"ToolkitName", "Version", "AtspiVersion", "Id"};
            else if (i == "org.a11y.atspi.Text" && w == kFocus) props = {"CharacterCount", "CaretOffset"};
            for (const char* p : props) {
                Out e = a.open('e', nullptr);
                e.str(p);
                Out v = e.open('v', signature_of(p));
                bool known = false;
                property(v, w, i, p, &known);
                e.close(v);
                a.close(e);
            }
            o.close(a);
        } else if (member == "GetRole") {
            o.u32(role(w));
        } else if (member == "GetRoleName" || member == "GetLocalizedRoleName") {
            o.str(role_name(role(w)));
        } else if (member == "GetState") {
            states(o, w);
        } else if (member == "GetChildAtIndex" || member == "GetChildren") {
            const bool list = member == "GetChildren";
            Out a = list ? o.open('a', "(so)") : Out();
            Out& to = list ? a : o;
            if (w == kRoot) ref(to, bus_name_, kFramePath);
            else if (w == kFrame) ref(to, bus_name_, seen_ ? path_of(now_.id) : std::string(kNullPath));
            else if (!list) ref(to, "", kNullPath);
            if (list) o.close(a);
        } else if (member == "GetIndexInParent") {
            o.i32(0);
        } else if (member == "GetRelationSet") {
            Out a = o.open('a', "(ua(so))");
            o.close(a);
        } else if (member == "GetAttributes" && iface == "org.a11y.atspi.Accessible") {
            Out a = o.open('a', "{ss}");
            o.close(a);
        } else if (member == "GetApplication") {
            ref(o, bus_name_, kRootPath);
        } else if (member == "GetInterfaces") {
            Out a = o.open('a', "s");
            a.str("org.a11y.atspi.Accessible");
            if (w == kRoot) a.str("org.a11y.atspi.Application");
            else a.str("org.a11y.atspi.Component");
            if (w == kFocus) a.str("org.a11y.atspi.Text");
            o.close(a);
        } else if (iface == "org.a11y.atspi.Application" && member == "GetLocale") {
            o.str("");
        } else if (iface == "org.a11y.atspi.Component") {
            if (member == "GetExtents") {  // (where it is on the screen: not said yet)
                Out e = o.open('r', nullptr);
                e.i32(0), e.i32(0), e.i32(0), e.i32(0);
                o.close(e);
            } else if (member == "GetPosition" || member == "GetSize") o.i32(0), o.i32(0);
            else if (member == "GetLayer") o.u32(3);
            else if (member == "GetMDIZOrder") o.i16(0);
            else if (member == "GetAlpha") o.dbl(1.0);
            else if (member == "GetAccessibleAtPoint") ref(o, "", kNullPath);
            else o.boolean(false);
        } else if (iface == "org.a11y.atspi.Text" && w == kFocus) {
            const u64 count = a11y_chars(text_, text_.size());
            if (member == "GetText") {
                const i64 a = in.i32(), b = in.i32();
                const u64 lo = static_cast<u64>(std::clamp<i64>(a, 0, static_cast<i64>(count)));
                const u64 hi = b < 0 ? count : static_cast<u64>(std::clamp<i64>(b, static_cast<i64>(lo), static_cast<i64>(count)));
                const u64 blo = a11y_bytes(text_, lo), bhi = a11y_bytes(text_, hi);
                o.str(text_.substr(blo, bhi - blo));
            } else if (member == "GetCharacterAtOffset") {
                const u64 b = a11y_bytes(text_, static_cast<u64>(std::max<i64>(0, in.i32())));
                u32 cp = 0;
                if (b < text_.size()) {
                    const unsigned char c0 = static_cast<unsigned char>(text_[b]);
                    const int len = c0 < 0x80 ? 1 : c0 < 0xE0 ? 2 : c0 < 0xF0 ? 3 : 4;
                    cp = len == 1 ? c0 : c0 & (0x7F >> len);
                    for (int k = 1; k < len && b + static_cast<u64>(k) < text_.size(); ++k) cp = cp << 6 | (static_cast<unsigned char>(text_[b + static_cast<u64>(k)]) & 0x3F);
                }
                o.i32(cp);
            } else if (member == "GetStringAtOffset") {
                const i64 at = in.i32();
                piece(o, at, static_cast<u32>(in.i32()), false, 0);
            } else if (member == "GetTextAtOffset" || member == "GetTextBeforeOffset" || member == "GetTextAfterOffset") {
                const i64 at = in.i32();
                piece(o, at, static_cast<u32>(in.i32()), true, member == "GetTextBeforeOffset" ? -1 : member == "GetTextAfterOffset" ? 1 : 0);
            } else if (member == "GetNSelections") {
                o.i32(sel1_ > sel0_ ? 1 : 0);
            } else if (member == "GetSelection") {
                o.i32(static_cast<i64>(sel0_));
                o.i32(static_cast<i64>(sel1_));
            } else if (member == "GetAttributeRun" || member == "GetAttributes") {
                Out a = o.open('a', "{ss}");
                o.close(a);
                o.i32(0);
                o.i32(static_cast<i64>(count));
            } else if (member == "GetDefaultAttributes" || member == "GetDefaultAttributeSet") {
                Out a = o.open('a', "{ss}");
                o.close(a);
            } else if (member == "GetCharacterExtents" || member == "GetRangeExtents") {
                o.i32(0), o.i32(0), o.i32(0), o.i32(0);
            } else if (member == "GetOffsetAtPoint") {
                o.i32(-1);
            } else {
                o.boolean(false);  // (SetCaretOffset, AddSelection, RemoveSelection, SetSelection: not from here)
            }
        } else {
            ok = false;
        }
        if (!ok) {
            dbus().message_unref(r);
            r = dbus().message_new_error(m, "org.freedesktop.DBus.Error.UnknownMethod", (iface + "." + member + " is not one blit answers").c_str());
        }
        if (r) send_one(r);
        return kHandled;
    }

    void send_one(DBusMessage* r) {
        dbus().connection_send(conn_, r, nullptr);
        dbus().message_unref(r);
    }
};

// A property of the a11y bus's (org.a11y.Status on the session bus): whether
// a screen reader, or accessibility at all, is on.
bool status_on(DBusConnection* session, const char* prop) {
    DBusMessage* m = dbus().message_new_method_call("org.a11y.Bus", "/org/a11y/bus", "org.freedesktop.DBus.Properties", "Get");
    if (!m) return false;
    {
        Out o(m);
        o.str("org.a11y.Status");
        o.str(prop);
    }
    DBusError err;
    dbus().error_init(&err);
    bool on = false;
    if (DBusMessage* reply = dbus().connection_send_with_reply_and_block(session, m, 500, &err)) {
        DBusMessageIter it{}, v{};
        if (dbus().message_iter_init(reply, &it) && dbus().message_iter_get_arg_type(&it) == 'v') {
            dbus().message_iter_recurse(&it, &v);
            if (dbus().message_iter_get_arg_type(&v) == 'b') {
                dbool b = 0;
                dbus().message_iter_get_basic(&v, &b);
                on = b;
            }
        }
        dbus().message_unref(reply);
    }
    dbus().error_free(&err);
    dbus().message_unref(m);
    return on;
}

}  // namespace

std::unique_ptr<A11y> A11y::start(const std::string& app_name, std::string* why) {
    auto no = [&](const char* w) -> std::unique_ptr<A11y> {
        if (why) *why = w;
        return nullptr;
    };
    const char* off = std::getenv("BLIT_A11Y");
    if (off && std::strcmp(off, "0") == 0) return no("BLIT_A11Y=0");
    if (!dbus().lib && !dbus().open()) return no("no libdbus-1 here");
    dbus().threads_init_default();
    std::string address;
    if (const char* a = std::getenv("AT_SPI_BUS_ADDRESS"); a && *a) address = a;
    if (address.empty()) {
        // (The session bus where it is said to be, or the usual place:
        // never one started for the asking, as libdbus would on X.)
        std::string session_at;
        if (const char* s = std::getenv("DBUS_SESSION_BUS_ADDRESS"); s && *s) session_at = s;
        else if (const char* run = std::getenv("XDG_RUNTIME_DIR"); run && *run && access((std::string(run) + "/bus").c_str(), F_OK) == 0) session_at = "unix:path=" + std::string(run) + "/bus";
        if (session_at.empty()) return no("no session bus");
        DBusError err;
        dbus().error_init(&err);
        DBusConnection* session = dbus().connection_open_private(session_at.c_str(), &err);
        if (session && !dbus().bus_register(session, &err)) {
            dbus().connection_close(session);
            dbus().connection_unref(session);
            session = nullptr;
        }
        dbus().error_free(&err);
        if (!session) return no("no session bus");
        dbus().connection_set_exit_on_disconnect(session, 0);
        const bool wanted = (off && std::strcmp(off, "1") == 0) || status_on(session, "ScreenReaderEnabled") || status_on(session, "IsEnabled");
        if (wanted) {
            if (DBusMessage* m = dbus().message_new_method_call("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress")) {
                dbus().error_init(&err);
                if (DBusMessage* reply = dbus().connection_send_with_reply_and_block(session, m, 1000, &err)) {
                    In in(reply);
                    address = in.str();
                    dbus().message_unref(reply);
                }
                dbus().error_free(&err);
                dbus().message_unref(m);
            }
        }
        dbus().connection_close(session);
        dbus().connection_unref(session);
        if (!wanted) return no("no screen reader is on");
        if (address.empty()) return no("the accessibility bus did not say where it is");
    }
    auto bridge = std::make_unique<AtSpi>();
    if (!bridge->begin(app_name, address, why)) return nullptr;
    return bridge;
}

#elif defined(__APPLE__)

// On macOS: VoiceOver, through one accessibility element in the window
// (src/gpu/macapp.m), told what has the keyboard on the App's (the main) thread.
class MacA11y final : public A11y {
public:
    void update(const A11yFocus& f) override {
        const bool again = f.id != id_ || f.rev != rev_;  // (the text asked for only when it changed)
        std::string text;
        if (again) text = f.text ? f.text() : std::string();
        if (!again && f.caret == caret_ && f.sel0 == sel0_ && f.sel1 == sel1_ && f.name == name_ && f.description == description_) return;
        id_ = f.id, rev_ = f.rev, caret_ = f.caret, sel0_ = f.sel0, sel1_ = f.sel1, name_ = f.name, description_ = f.description;
        blit_mac_a11y_focus(f.id, static_cast<int>(f.kind), f.name.c_str(), f.description.c_str(), again ? text.c_str() : nullptr, f.caret, f.sel0, f.sel1,
                            f.editable ? 1 : 0);
    }
    void announce(const std::string& text, bool urgent) override { blit_mac_a11y_announce(text.c_str(), urgent ? 1 : 0); }

private:
    u64 id_ = ~0ull, rev_ = 0, caret_ = 0, sel0_ = 0, sel1_ = 0;
    std::string name_, description_;
};

std::unique_ptr<A11y> A11y::start(const std::string&, std::string* why) {
    const char* asked = std::getenv("BLIT_A11Y");  // (1: anyway; 0: never)
    if (asked && *asked == '0') {
        if (why) *why = "BLIT_A11Y=0";
        return nullptr;
    }
    if (!blit_mac_voiceover_on() && !(asked && *asked && *asked != '0')) {
        if (why) *why = "VoiceOver is off";
        return nullptr;
    }
    return std::make_unique<MacA11y>();
}

#else

std::unique_ptr<A11y> A11y::start(const std::string&, std::string* why) {
    if (why) *why = "screen readers are told only on Linux (AT-SPI) and macOS (VoiceOver) so far";
    return nullptr;
}

#endif

}  // namespace blit
