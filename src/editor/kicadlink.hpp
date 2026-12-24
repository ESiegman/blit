#pragma once
// A KiCad that is running, linked: what is chosen here lit there, what is
// chosen there told here. KiCad has two ways in, each a row of the table in
// kicadlink.cpp:
//
//   - cross-probing packets, as its editors send each other when they are
//     started on their own (not from the project manager): a line of text
//     ("$NET: \"/LED\"", "$PART: \"R1\" $PAD: \"2\"") to the layout editor's
//     port on this machine (4242) or the schematic editor's (4243), one
//     connection each. An editor sends to the other's port, which blit
//     listens on while that other is not there;
//   - KiCad 9's API (Preferences, Plugins: "Enable KiCad API"), its layout
//     editor's selection set and asked for, over a Unix socket: protobuf in
//     nng's request and reply. An item there is its id in the .kicad_pcb.
//
// The packets and the API's messages are made and read by pure functions
// here; the link itself is a thread. Knows no window.
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "boardsketch.hpp"
#include "common.hpp"

namespace blit {

// ---- the packets

// What is chosen, as the editor on a port takes it, a connection each.
// (The layout editor lights nets only: a part goes to it through the API.)
std::vector<std::string> kicad_packets(const BoardPick& pick, bool to_layout);
// A packet read; nullopt: not one that chooses anything (empty: let go of).
std::optional<BoardPick> kicad_packet_read(std::string_view text);

// ---- the API's messages (protobuf, its fields by number)

struct KicadApiDoc {
    std::string board, project, folder;  // "led.kicad_pcb", "led", "/home/me/led"
    std::string raw;                     // as it was given, to name it by
};
struct KicadApiReply {
    bool ok = false;
    int status = 0;     // (KiCad's: 1 is fine, 4 not ready yet, 7 busy)
    std::string error;  // in words
    std::string type;   // the message's
    std::string value;
};
// A command ("GetSelection") and its message, as the request KiCad takes.
std::string kicad_api_request(std::string_view command, std::string_view message);
KicadApiReply kicad_api_reply(std::string_view bytes);
std::string kicad_api_ask_boards();
std::vector<KicadApiDoc> kicad_api_boards(std::string_view value);
// A message about that document's selection, with items (their ids) to add to it.
std::string kicad_api_selection(const KicadApiDoc& doc, const std::vector<std::string>& ids);
std::vector<std::string> kicad_api_selected(std::string_view value);

// nng's framing on a stream: what is sent first, a request in its frame, a frame's length.
std::string nng_hello(u16 protocol);
std::string nng_request(u32 id, std::string_view body);
constexpr size_t kNngHead = 9;
u64 nng_length(std::string_view head);  // (0: not a frame's)

// ---- the link

struct KicadEvent {
    enum Kind : u8 { kState, kPick, kIds } kind = kState;
    std::string words;             // kState: what it is linked to now ("" nothing)
    BoardPick pick;                // kPick: chosen there (empty: let go of)
    std::vector<std::string> ids;  // kIds: the layout's items selected there (none: let go of)
};

struct KicadLinkOptions {
    std::string board;  // the .kicad_pcb the API's selection is wanted of ("" any)
    u16 layout_port = 4242, schematic_port = 4243;
    int every_ms = 400;  // how often the API's selection is asked for
};
// As KiCad has them ($BLIT_KICAD_PORTS "4242,4243": the tests'). Its API is
// found where KiCad puts it, or at $KICAD_API_SOCKET, which it sets for what it starts.
KicadLinkOptions kicad_link_options(const std::string& board);

class KicadLink {
public:
    // `told`: on the link's thread, that there is something to take.
    KicadLink(KicadLinkOptions o, std::function<void()> told);
    ~KicadLink();
    KicadLink(const KicadLink&) = delete;
    KicadLink& operator=(const KicadLink&) = delete;
    // Chosen here: lit there. `ids`: its items on the layout.
    void choose(const BoardPick& pick, std::vector<std::string> ids);
    std::vector<KicadEvent> take();
    std::string words() const;  // what it is linked to now

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
