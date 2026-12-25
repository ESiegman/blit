#pragma once
// The documents scripts provide (blit.doc.provide; appscriptdocs.cpp): a tab
// with an address, lua://NAME/..., in place of a file, whose text a script
// loads, saves and refreshes. A feature of its own, through the parts of
// AppCore it takes.
#include <array>
#include <map>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "scriptaccess.hpp"
#include "scriptdoc.hpp"
#include "scripthooks.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class ScriptDocsFeature {
public:
    ScriptDocsFeature(BufferAccess& docs, LayoutAccess& layout, ScriptAccess& scripts, SessionAccess& session, Status& status, Workspace& workspace);

    bool open(const std::string& address, std::string* why);  // its tab, made or gone to (false: no address)
    void opened(Doc& d);                                       // a tab for one made (App::open_path): its text is asked for
    bool refresh(u64 doc, bool drop_changes);                  // asked for again (false: not one of these)
    void refresh_front();                                      // the command
    bool save(Doc& d);                                         // its text given to its script (false: it cannot be)
    bool saving(u64 doc) const;                                // not written yet
    bool saving_all(const Doc& d) const;  // and nothing has been typed in it since
    void closed(u64 doc);
    bool hold_close(const Doc& d);  // a tab, blit, closed: once what is being saved has been (true: it waits)
    bool closing(u64 doc) const { return hold_ == kHoldClose && hold_doc_ == doc; }  // (its tab closes once it is)
    bool hold_quit(bool asked);

    void tick();
    int wait_ms() const { return due_ || !said_.empty() ? 0 : -1; }
    std::string dump();  // (the tests: each one's address and how it is)

private:
    enum Kind : u8 { kNothing, kLoad, kRefresh, kSave };
    struct One {
        ScriptAddress at;
        u64 source = 0;       // the provider it has asked (its serial; 0: none yet)
        bool loaded = false;  // it has its text
        bool said = false;    // (its tab says that nothing provides it)
        bool reading = false;  // for reading, whoever provides it (readonly = true)
        Kind want = kNothing;  // a load or a refresh to begin
        bool drop = false;     // (the refresh: over changes not saved too)
        bool save = false;     // a save to begin
        Kind doing = kNothing;
        bool over = false;     // (a refresh begun with `drop`)
        u64 run = 0;           // what is under way (App::script_ask's number)
        u64 rev = 0, point = 0;  // the text as it was when that began
        i64 stamp = 0;         // (and that text's)
    };
    struct Said {
        u64 doc = 0, run = 0;
        ScriptAnswer::How how = ScriptAnswer::kCancelled;
        bool nothing = false;  // (it gave nothing)
        std::string text, filetype, name, why, trace;
        bool reading = false;
    };
    static void read(const ScriptAnswer& a, Kind kind, Said* out);
    const ScriptUi::DocSource* source(const std::string& name);
    std::array<u64, 3> sources();
    bool begin(u64 id, One& o, Doc& d, const ScriptUi::DocSource& s, Kind kind);
    void take();
    void put(One& o, Doc& d, const Said& x);
    void fill(Doc& d, const std::string& text);  // (words of blit's in place of a text that is not there)
    void lock(const One& o, Doc& d);
    void held(bool ok, u64 doc);

    BufferAccess& docs_;
    LayoutAccess& layout_;
    ScriptAccess& scripts_;
    SessionAccess& session_;
    Status& status_;
    Workspace& workspace_;
    std::map<u64, One> of_;  // by document
    std::vector<Said> said_;
    std::vector<u64> stops_;
    std::array<u64, 3> sources_{};  // (as last looked at)
    bool due_ = false;
    enum Hold : u8 { kHoldNone, kHoldClose, kHoldQuit, kHoldQuitNow } hold_ = kHoldNone;
    u64 hold_doc_ = 0, unheld_ = 0;
};

}  // namespace blit
