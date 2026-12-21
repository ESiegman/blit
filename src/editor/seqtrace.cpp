// Traces as sequence diagrams (seqtrace.hpp).
#include "seqtrace.hpp"

#include <cstdio>
#include <map>

#include "protocol.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr size_t kTextMost = 80;  // (a message's text, in characters, before it is cut)
constexpr u64 kLinePause = 50'000'000;  // (a pause that ends a line cut short)

// The length of a whole UTF-8 character at s[i] (0: not one).
size_t utf8_len(std::string_view s, size_t i) {
    const auto c = static_cast<unsigned char>(s[i]);
    size_t n = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
    if (!n || i + n > s.size()) return 0;
    for (size_t k = 1; k < n; ++k)
        if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return 0;
    return n;
}

// A text cut to kTextMost characters, "…" after it.
std::string cut(const std::string& s) {
    size_t chars = 0;
    for (size_t i = 0; i < s.size();) {
        if (chars == kTextMost) return s.substr(0, i) + "\xE2\x80\xA6";
        const size_t n = utf8_len(s, i);
        i += n ? n : 1;
        ++chars;
    }
    return s;
}

const char* arrow_text(u8 a) {
    switch (a) {
        case kSeqReply: return "-->>";
        case kSeqAsync: return "-)";
        default: return "->>";
    }
}

}  // namespace

std::string seq_printable(std::string_view b) {
    std::string out;
    for (size_t i = 0; i < b.size();) {
        const auto c = static_cast<unsigned char>(b[i]);
        if (c >= 0x20 && c < 0x7F) {
            out += static_cast<char>(c);
            ++i;
        } else if (const size_t n = c >= 0x80 ? utf8_len(b, i) : 0) {
            out.append(b.substr(i, n));
            i += n;
        } else {
            char x[8];
            std::snprintf(x, sizeof x, "\\x%02X", c);
            out += x;
            ++i;
        }
    }
    return out;
}

std::string seq_escape(std::string_view s) {
    const std::string p = seq_printable(s);
    std::string out;
    out.reserve(p.size());
    for (const char c : p) {
        switch (c) {
            case '#': out += "#35;"; break;
            case ';': out += "#59;"; break;
            case '&': out += "#amp;"; break;
            case '<': out += "#lt;"; break;
            case '>': out += "#gt;"; break;
            case '"': out += "#quot;"; break;
            case '\\': out += "#92;"; break;
            case '%': out += "#37;"; break;
            default: out += c;
        }
    }
    return out;
}

std::string seq_size(u64 b) {
    char t[32];
    if (b < 1000) std::snprintf(t, sizeof t, "%llu B", static_cast<unsigned long long>(b));
    else if (b < 1000 * 1000) std::snprintf(t, sizeof t, "%.1f KB", static_cast<double>(b) / 1e3);
    else if (b < 1000ull * 1000 * 1000) std::snprintf(t, sizeof t, "%.1f MB", static_cast<double>(b) / 1e6);
    else std::snprintf(t, sizeof t, "%.1f GB", static_cast<double>(b) / 1e9);
    return t;
}

std::string seq_duration(u64 ns) {
    char t[32];
    if (ns < 1'000'000) std::snprintf(t, sizeof t, "%llu \xC2\xB5s", static_cast<unsigned long long>(ns / 1000));
    else if (ns < 1'000'000'000) std::snprintf(t, sizeof t, "%.1f ms", static_cast<double>(ns) / 1e6);
    else std::snprintf(t, sizeof t, "%.3f s", static_cast<double>(ns) / 1e9);
    return t;
}

DiagramPage seq_page(const std::string& title, const std::string& heading, const std::string& about, const std::string& diagram) {
    DiagramPage p;
    p.title = title, p.heading = heading, p.about = about;
    p.diagrams.push_back({"", diagram, {}, {}});
    return p;
}

std::string seq_mermaid(const std::vector<std::string>& participants, const std::vector<SeqMessage>& msgs, size_t most) {
    // Runs of the same message made one.
    struct Run {
        const SeqMessage* m;
        size_t n;
    };
    std::vector<Run> runs;
    for (const SeqMessage& m : msgs) {
        if (!runs.empty()) {
            const SeqMessage& p = *runs.back().m;
            if (p.from == m.from && p.to == m.to && p.arrow == m.arrow && p.text == m.text) {
                ++runs.back().n;
                continue;
            }
        }
        runs.push_back({&m, 1});
    }
    const size_t left_out = most && runs.size() > most ? runs.size() - most : 0;
    // (Times after the first message's, when any has one.)
    bool timed = false;
    for (const SeqMessage& m : msgs) timed |= m.ns != 0;
    const u64 t0 = msgs.empty() ? 0 : msgs.front().ns;

    std::vector<std::string> names = participants;
    std::map<std::string, size_t> id;
    for (size_t i = 0; i < names.size(); ++i) id.emplace(names[i], i);
    auto who = [&](const std::string& name) {
        auto [it, added] = id.emplace(name, names.size());
        if (added) names.push_back(name);
        return "p" + std::to_string(it->second);
    };
    std::string body;
    for (size_t r = left_out; r < runs.size(); ++r) {
        const SeqMessage& m = *runs[r].m;
        std::string text = m.text;
        if (runs[r].n > 1) text += " \xC3\x97" + std::to_string(runs[r].n);
        text = cut(seq_printable(text));
        if (timed) text = "+" + seq_duration(m.ns >= t0 ? m.ns - t0 : 0) + "  " + text;
        const std::string a = who(m.from);
        if (m.arrow == kSeqNote) {
            body += "    Note over " + a + (m.to.empty() || m.to == m.from ? std::string() : "," + who(m.to)) + ": " + seq_escape(text) + "\n";
        } else {
            const std::string b = who(m.to.empty() ? m.from : m.to);
            body += "    " + a + arrow_text(m.arrow) + b + ": " + seq_escape(text) + "\n";
        }
    }
    if (names.empty()) names.push_back("?");
    std::string out = "sequenceDiagram\n";
    for (size_t i = 0; i < names.size(); ++i) out += "    participant p" + std::to_string(i) + " as " + seq_escape(cut(names[i])) + "\n";
    if (left_out)
        out += "    Note over p0" + (names.size() > 1 ? ",p" + std::to_string(names.size() - 1) : std::string()) + ": " + std::to_string(left_out) +
               (left_out == 1 ? " earlier message" : " earlier messages") + " not shown\n";
    return out + body;
}

std::vector<SeqMessage> seq_from_bytes(const std::vector<SeqBytes>& chunks, const std::string& host, const std::string& device) {
    std::vector<SeqMessage> out;
    bool open = false, out_dir = false, after_cr = false;
    std::string line;
    u64 first = 0, last = 0;
    auto flush = [&] {
        if (!open) return;
        SeqMessage m;
        m.ns = first;
        m.from = out_dir ? host : device;
        m.to = out_dir ? device : host;
        m.arrow = out_dir ? kSeqCall : kSeqAsync;
        m.text = line.empty() ? std::string("\xE2\x86\xB5") : seq_printable(line);  // (a line with nothing on it: ↵)
        out.push_back(std::move(m));
        line.clear();
        open = false;
    };
    bool cr_dir = false;  // (the direction the last CR went)
    for (const SeqBytes& c : chunks) {
        if (c.bytes.empty()) continue;
        if (open && (c.out != out_dir || (c.ns > last && c.ns - last > kLinePause))) flush();
        if (c.out != cr_dir) after_cr = false;
        for (const char ch : c.bytes) {
            if (ch == '\n' && after_cr) {  // (CR LF: the line ended at the CR)
                after_cr = false;
                continue;
            }
            after_cr = false;
            if (ch == '\n' || ch == '\r') {
                if (!open) open = true, out_dir = c.out, first = c.ns;
                flush();
                after_cr = ch == '\r', cr_dir = c.out;
                continue;
            }
            if (!open) open = true, out_dir = c.out, first = c.ns;
            line += ch;
        }
        last = c.ns;
    }
    flush();
    return out;
}

std::string agent_op_name(u8 op) {
    using namespace blit_wire;
    switch (op) {
        case kHello: return "hello";
        case kStat: return "stat";
        case kRead: return "read";
        case kWrite: return "write";
        case kList: return "list";
        case kMkdir: return "mkdir";
        case kCreate: return "create";
        case kRename: return "rename";
        case kTrash: return "trash";
        case kRealpath: return "realpath";
        case kWalk: return "walk";
        case kGrep: return "grep";
        case kSpawn: return "spawn";
        case kStdin: return "stdin";
        case kKill: return "kill";
        case kWhich: return "which";
        case kSpawnPty: return "spawn pty";
        case kResize: return "resize";
        case kFlow: return "flow";
        case kWritePart: return "write part";
        case kResume: return "resume";
        case kBusy: return "busy";
        case kGoodbye: return "goodbye";
        case kStop: return "stop";
        case kReadAt: return "read at";
        case kQuery: return "query";
        case kWatch: return "watch";
        case kSample: return "sample";
        case kTable: return "table";
        case kEdited: return "edited";
        case kWave: return "wave";
        case kAnswer: return "answer";
        case kPing: return "ping";
        case kCancel: return "cancel";
        case kSnapshot: return "snapshot";
        case kUntrash: return "untrash";
        case kProxyEnv: return "proxy env";
        case kReply: return "reply";
        case kOutput: return "output";
        case kExit: return "exit";
        case kInFlow: return "in flow";
        case kWorking: return "working";
        case kPart: return "part";
        case kChanged: return "changed";
        case kEdit: return "edit";
        case kAsk: return "ask";
        case kAskGone: return "ask gone";
        default: return "op " + std::to_string(op);
    }
}

std::vector<SeqMessage> agent_sequence(const std::vector<RemoteFrame>& frames, const std::string& host) {
    const std::string blit = "blit", agent = "agent on " + host;
    struct Asked {
        u8 op;
        u64 ns;
    };
    std::map<u32, Asked> asked;  // (requests not yet answered, by number)
    std::vector<SeqMessage> out;
    for (const RemoteFrame& f : frames) {
        SeqMessage m;
        m.ns = f.ns;
        m.from = f.sent ? blit : agent;
        m.to = f.sent ? agent : blit;
        const std::string name = agent_op_name(f.op);
        if (f.sent && f.id) {
            m.arrow = kSeqCall;
            m.text = name + " #" + std::to_string(f.id) + " (" + seq_size(f.size) + ")";
            asked[f.id] = {f.op, f.ns};
        } else if (!f.sent && f.id && (f.op == blit_wire::kReply || f.op == blit_wire::kPart)) {
            m.arrow = kSeqReply;
            const auto it = asked.find(f.id);
            const std::string of = it != asked.end() ? agent_op_name(it->second.op) + " #" : "#";
            if (f.op == blit_wire::kPart) {
                m.text = of + std::to_string(f.id) + " part";  // (the pieces of a large reply: one, ×N)
            } else {
                m.text = of + std::to_string(f.id) + " reply (" + seq_size(f.size);
                if (it != asked.end()) m.text += ", " + seq_duration(f.ns >= it->second.ns ? f.ns - it->second.ns : 0);
                m.text += ")";
                if (it != asked.end()) asked.erase(it);
            }
        } else {
            m.arrow = kSeqAsync;
            m.text = f.id ? name + " #" + std::to_string(f.id) : name;  // (a stream's frames, one ×N)
        }
        out.push_back(std::move(m));
    }
    return out;
}

}  // namespace blit
