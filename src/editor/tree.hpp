#pragma once
// The file tree shown in the side panel: a folder's contents as nested
// nodes, read from disk on a thread of its own so that a folder with ten
// thousand entries (or a slow disk) never holds up a frame.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "archive.hpp"
#include "common.hpp"

namespace blit {

// How a file or folder is pictured: a glyph from a "Nerd Font" when the
// font has them, else one of the icons blit draws (Font::Icon), and the ink
// to draw it in.
struct FileIcon {
    u32 nerd = 0;   // code point in a Nerd Font
    u32 drawn = 0;  // Font::Icon
    u32 ink = 0;
};
FileIcon file_icon(std::string_view name, bool folder, bool open);

// Archives shown as folders: whether a path is an archive file or inside
// one (an archive's name, then a file there, or one known as an archive:
// another machine's), and which (`file`) and where in it (`inner`: "" its
// top); and the archive at a path, read (here, or from another machine)
// and kept, a few of them, while each file is as it was.
bool archive_split(const std::string& path, std::string* file, std::string* inner);
std::shared_ptr<const Archive> archive_open(const std::string& file, std::string* why);

class FileTree {
public:
    struct Node {
        std::string name;
        bool dir = false;
        bool open = false;     // a folder showing its contents
        bool loaded = false;   // its contents have been read at least once
        u8 archive = 0;        // 1: an archive, shown as a folder of what it holds; 2: in one (only to read, and take out)
        Node* parent = nullptr;
        std::vector<std::unique_ptr<Node>> kids;
    };
    struct Row {
        Node* node;
        u32 depth;
    };

    FileTree();
    FileTree(const FileTree&) = delete;
    FileTree& operator=(const FileTree&) = delete;
    ~FileTree();

    // Called on the reader's thread when poll() has something.
    void set_notify(std::function<void()> fn);

    // The top folder. Its contents are read in the background and appear
    // when poll() says so.
    void set_root(const std::string& path);
    const std::string& root() const { return root_path_; }
    bool listed() const { return root_ && root_->loaded; }  // (the top folder has been read once)
    const std::string& unread() const { return unread_; }  // why the top folder could not be read the last time ("": it was)
    // More top folders, shown after the first's rows each as a folder of
    // its own (a session's other projects): their paths, in order. Those
    // already there keep what is open in them.
    void set_extras(const std::vector<std::string>& paths);
    const std::vector<std::string>& extras() const { return extra_paths_; }
    // The top folder a path is in (the first's, or another's; the nearest,
    // where one of them is in another), or "".
    std::string top_of(const std::string& path) const;
    // Whether a node is another top folder's own row.
    bool is_extra(const Node* n) const { return n && !n->parent && n != root_.get(); }
    std::string path_of(const Node* n) const;

    // Only what this keeps is on show (its full path, and whether a folder);
    // none: everything. (The working set's narrowing: appworkset.cpp.)
    void set_only(std::function<bool(const std::string&, bool)> keep);
    bool narrowed() const { return static_cast<bool>(only_); }
    // The rows on show: everything under an open folder, top to bottom.
    const std::vector<Row>& rows();
    // Opens or closes a folder.
    void toggle(Node* folder);
    // Reads a folder again (every open one, if null): something changed.
    void refresh(Node* folder = nullptr);
    // Reads a folder again, and every open one under it.
    void refresh_under(Node* folder);
    // Takes in folders that have been read. True if the rows changed.
    bool poll();
    // Counts up whenever the rows may have changed.
    u64 generation() const { return generation_; }
    // The node for a path, if that part of the tree has been read. Nodes
    // come and go as folders are read again, so keep paths, not pointers.
    Node* find(const std::string& path) { return node_at(path); }

    // File operations. Each returns false with a reason; on success the
    // folder concerned is read again. On another machine they wait for the
    // network, so they are done on the reader's thread, in turn with the
    // folders it reads: true then says only that the name will do, and what
    // came of it is a Change, taken in by poll() (the tree shows it then).
    bool create(Node* folder, const std::string& name, bool as_folder, std::string* err);
    // (*far: it was not done, as the new place is on another disk, which takes
    // a copy, on a thread: move_across, carry.hpp.)
    bool rename(Node* node, const std::string& new_name, std::string* err, bool* far = nullptr);
    // Into another folder, under its own name (a folder on this machine).
    bool move(Node* node, Node* folder, std::string* err, bool* far = nullptr);
    // Moves to the system's Trash where there is one (macOS, Linux), else
    // deletes (files and empty folders only).
    // *into: where in the Trash it went (on this machine; another's: its Change).
    // (forever: deleted, not put in the Trash: asked for where the Trash would not take it.)
    bool trash(Node* node, std::string* err, bool forever = false, std::string* into = nullptr);
    // True if trash() moves things to a Trash they can be got back from.
    static bool has_trash();

    // What a change made on the reader's thread came to.
    struct Change {
        enum : u8 { kCreated, kRenamed, kTrashed };
        u8 kind = kCreated;
        std::string path, to;  // what was made, renamed (to: its new path) or put in the Trash (to: where in it, "" from an older agent)
        std::string error;     // empty: it was done
        bool forever = false;  // kTrashed: deleted, not put in the Trash
        bool folder = false;   // kCreated, kTrashed: a folder
    };
    std::vector<Change> take_changes() { return std::exchange(changes_, {}); }
    // Folders being read, or changes being made, on the reader's thread.
    bool busy() const;

private:
    bool rename_to(Node* node, const std::string& rel, std::string* err, bool* far);  // (a rename with a path in it: a move)
    struct Reader;
    struct Op;
    void request(Node* folder);
    void queue(Op op);
    Node* node_at(const std::string& path);
    std::vector<Node*> nodes_at(const std::string& path);
    static Node* node_under(Node* at, const std::string& top, const std::string& path);

    std::string root_path_;
    std::string unread_;
    std::unique_ptr<Node> root_;
    std::vector<std::unique_ptr<Node>> extras_;  // (each a top folder: no parent)
    std::vector<std::string> extra_paths_;
    std::vector<Row> rows_;
    std::function<bool(const std::string&, bool)> only_;
    bool rows_stale_ = true;
    u64 generation_ = 0;
    std::vector<Change> changes_;
    std::shared_ptr<Reader> reader_;
};

// A file or folder here moved to the system's Trash, where there is one
// (macOS, Linux; BLIT_TRASH_DIR: another folder for it), else deleted (a
// file, an empty folder). `plain`: no extension kept at the end of its name
// when the Trash has one of that name (a folder). `into`: where in the
// Trash it went (left as it is when it was deleted).
bool trash_here(const std::string& path, bool plain, std::string* err, std::string* into = nullptr);

}  // namespace blit
