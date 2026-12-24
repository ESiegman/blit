#pragma once
// Traces as sequence diagrams: a CAN bus's frames (can_sequence), a BLE
// device's exchange (ble_sequence), a serial port's bytes both ways
// (seq_from_bytes) and blit's messages with its agent on another machine
// (agent_sequence), each written as a Mermaid sequenceDiagram for a
// diagram tab to draw (sequence.cpp, appdiagramview.cpp). Who said what to whom, in
// order, with each message's time after the first; runs of the same
// message made one ("×12"), and only the last few hundred kept. Nothing
// here runs anything.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"

namespace blit {

struct RemoteFrame;  // (remote.hpp)

enum : u8 {
    kSeqCall,   // ->>  a request, a command
    kSeqReply,  // -->> its answer
    kSeqAsync,  // -)   what comes with no request (a notification, a frame on a bus)
    kSeqNote,   // Note over from[,to]
};

struct SeqMessage {
    u64 ns = 0;  // when (0: not known); shown after the first's
    std::string from, to, text;
    u8 arrow = kSeqCall;
};

constexpr size_t kSeqMost = 300;

// The diagram: `participants` in that order, then any other name the
// messages use, in order of first use. Messages the same as the one
// before (ends, arrow, text) are one, "×N"; of more than `most`, the last
// `most`, after a note of how many are left out.
std::string seq_mermaid(const std::vector<std::string>& participants, const std::vector<SeqMessage>& msgs, size_t most = kSeqMost);

// A name or a text as Mermaid and blit's diagrams take it: '#', ';', '&',
// '<', '>', '"', '\' and '%' as entities, control bytes as \xNN.
std::string seq_escape(std::string_view s);

// A text cut to 80 characters, "…" after it.
std::string seq_cut(const std::string& s);

// Bytes as a line shows them: control bytes and broken UTF-8 as \xNN.
std::string seq_printable(std::string_view bytes);

// A serial port's bytes, as they came and went.
struct SeqBytes {
    u64 ns = 0;
    bool out = false;  // sent to the device (else from it)
    std::string bytes;
};
// The bytes each way made lines (ended by LF, CR LF or CR; a turn of
// direction or a pause of over 50 ms ends one cut short): host to device
// as calls, device to host as async messages, each at its first byte.
std::vector<SeqMessage> seq_from_bytes(const std::vector<SeqBytes>& chunks, const std::string& host, const std::string& device);

// An agent message's name ("stat", "spawn pty", "reply"; "op 123").
std::string agent_op_name(u8 op);
// The frames blit and its agent passed: blit's requests to "agent on
// HOST", each reply paired by its number with its round trip, and what
// came with no number (a program's output, its exit) as async messages.
std::vector<SeqMessage> agent_sequence(const std::vector<RemoteFrame>& frames, const std::string& host);

// The diagram tab's page: its tab's title, its heading, then the diagram.
DiagramPage seq_page(const std::string& title, const std::string& heading, const std::string& diagram);

// "40 B", "1.2 KB", "3.4 MB".
std::string seq_size(u64 bytes);
// "850 µs", "12.3 ms", "1.204 s".
std::string seq_duration(u64 ns);

}  // namespace blit
