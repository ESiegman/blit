#pragma once
// The binary inspector in the window (appbinary.cpp): a tab of its own for
// each program, library, object file, archive, firmware image or linker
// map (bininspect.hpp has what it shows), and the commands that lead to one
// of its tabs: a board's sizes and those of its earlier builds
// (appbinsize.cpp), two files compared, a library's ABI against an earlier
// build's (appbinabi.cpp), a file's bytes. A feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "frameaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class BinView;
struct BytesHere;  // (bytevalues.hpp)
class Font;
class UiPaint;
struct AbiCommitBuild;
struct BinFile;
struct FrameDesc;
struct SizeTree;
struct Theme;

class BinaryFeature {
public:
    BinaryFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, ViewAccess& views, FrameAccess& frame, WriteAccess& writes);
    ~BinaryFeature();

    // Whether a file chosen in the tree opens here (by its name and first
    // bytes), and whether blit reads it here when asked (a linker map).
    bool opens(const std::string& path) const;
    bool reads(const std::string& path) const;
    // A file in its inspector: its tab, if it has one, read again; then
    // `then` with it.
    using Then = std::function<void(BinView&)>;
    // (`unread`: what to do in place of saying why, when it cannot be read.)
    bool open(const std::string& path, Then then = {}, std::function<void()> unread = {});
    // Bytes that are no file of this machine (an archive's member, a flash
    // read back).
    void open_read(const std::string& name, std::shared_ptr<const BinFile> file, Then then = {});

    // The commands: "Inspect a binary…", each leading to its tab.
    void inspect();
    void choose_tab();      // one of the inspector's tabs, from a list
    void checksums();       // every CRC, sum and hash of a file, and those stored in it
    void browse();  // the files inside the image in front (or one asked for), as a folder of the Files tab
    void contents();        // the filesystems, archives and images inside it
    void parts();           // what it is made of (SBOM)
    void compare_ask();     // the front inspector's file, else the board's, with one chosen
    void compare_builds();  // an older build and a newer one, both chosen
    void sizes(const std::string& before = {});  // where the board's bytes are; against a map kept from an earlier build
    void sizes_pick();                           // one of those maps chosen
    void abi_ask(bool commit);                   // the ABI tab of a library, against a file or a commit, chosen
    bool hex();                                  // the file in front as bytes, if it is one of these
    bool hex_go();                               // the Hex tab's own "Go to an offset…"
    bool hex_find(int key);                      // its own "Find bytes…" (f), and the next (.) or the one before (,)
    bool hex_lay();                              // and its struct
    bool hex_unlay();
    bool hex_swap();                             // and the order it reads them in, the other one
    bool bytes_at(u64 off, BytesHere* out, bool* on);  // the bytes at a place of it (BinTab::bytes_at)
    bool hex_in_front();

    void forget(u64 doc);  // (its tab closed: the file read for it let go of)
    bool busy() const { return busy_ > 0; }
    bool key(const SDL_KeyboardEvent& k);
    bool mouse_down(const SDL_MouseButtonEvent& b);  // (what is painted: a strip's block, a treemap's box)
    bool mouse_motion(const SDL_MouseMotionEvent& m);
    bool click(u64 offset, int clicks);              // (the front tab's text, at a byte)
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) what is painted over the text's blank lines

    // The Inspector's: where the board's sizes, as last read, put a symbol,
    // what pulled its object in and how full its region is (in words, and *full: 1 all of it).
    bool symbol(const std::string& raw, const std::string& nice, std::string* place, std::string* why, std::string* region, double* full);
    std::string dump(const std::string& arg);  // (the tests)

private:
    void sizes_choose(const std::string& dir, const std::vector<std::string>& kept);
    struct Tab;
    bool hex_press(int key);
    Tab* front();
    BinView* front_view(std::string* path = nullptr);  // (null: none, or not read yet)
    Tab* tab_of(const std::string& path);
    std::shared_ptr<Tab> make(const std::string& path, const std::string& name);
    void read(const std::shared_ptr<Tab>& t, Then then, std::function<void()> unread = {});
    void shown(Tab& t, std::shared_ptr<const BinFile> file, const Then& then);
    void open_behind(const std::string& path, Then then);  // read again where its tab is, not brought to the front (none: opened)
    void job(std::function<std::function<void()>(std::stop_token)> work);
    void to_tab(const std::string& tab, const std::string& prompt);
    void to_view(Then then, const std::string& prompt, bool any = true);  // (`any`: a text in front too, as its bytes)
    std::string board_elf();  // the run configuration's ("": it has none)
    void abi_file(const std::string& prompt, std::function<void(const std::string&)> go);  // the library a command is on
    void abi_commit(const std::string& file);                                               // a commit chosen, and what builds it
    void abi_build(const std::string& file, const std::string& top, const std::string& hash, const std::string& name);
    void abi_run(const std::string& file, const AbiCommitBuild& b, const std::string& hash, const std::string& name, const std::string& command);
    void sizes_read(const std::string& elf, const std::string& map, const std::string& before, const std::string& keep_in);

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    ViewAccess& views_;
    FrameAccess& frame_;
    WriteAccess& writes_;
    std::map<u64, std::shared_ptr<Tab>> tabs_;  // (by their documents' numbers)
    std::shared_ptr<const SizeTree> sizes_;  // (the board's, as last read)
    std::map<std::string, u64> abi_problems_;  // (each library's set in the Problems list)
    bool abi_building_ = false;              // (a commit, in the terminal)
    int busy_ = 0;
};

}  // namespace blit
