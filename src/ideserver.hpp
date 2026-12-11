#pragma once

// Claude Code's IDE integration, blit's side of the wire: a WebSocket server
// on 127.0.0.1 that Claude Code (`claude` in a terminal of blit's) connects
// to and speaks MCP over (JSON-RPC 2.0, a text message each), and the lock
// file that tells it where. As claudecode.nvim's PROTOCOL.md describes the
// VS Code extension's protocol (github.com/coder/claudecode.nvim, PROTOCOL.md:
// "How Discovery Works", "Authentication"):
//
//   - the IDE listens on 127.0.0.1 only, on a port the system gives;
//   - it writes ~/.claude/ide/PORT.lock ($CLAUDE_CONFIG_DIR/ide when that
//     is set, as Claude Code reads it): {"pid", "workspaceFolders",
//     "ideName", "transport": "ws", "authToken"}, the token 128 random bits
//     as 32 lowercase hex digits; the file is this account's alone (0600);
//   - Claude connects with the header x-claude-code-ide-authorization:
//     TOKEN, and a connection without it, or with another, is refused (401)
//     before it is a WebSocket;
//   - a shell started by the IDE has CLAUDE_CODE_SSE_PORT=PORT and
//     ENABLE_IDE_INTEGRATION=true, so the `claude` run there finds it.
//
// What the messages mean is the app's (appide.cpp): this only carries them.

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common.hpp"

namespace blit {

// 32 lowercase hex digits from the system's random source (getentropy, else
// /dev/urandom); "" when neither gives any (and then no server is started:
// a weak token would be worse than none).
std::string ide_token();

// Where the lock files go: $CLAUDE_CONFIG_DIR/ide, else ~/.claude/ide.
std::string ide_lock_dir();
// A lock file's JSON.
std::string ide_lock_json(long pid, const std::vector<std::string>& folders, const std::string& token);
// PORT.lock written in that folder (made 0700 if it is not there), the file
// 0600, written whole under another name first and then renamed in; false
// and why when it could not be.
bool ide_lock_write(const std::string& dir, u16 port, const std::string& json, std::string* why);
void ide_lock_remove(const std::string& dir, u16 port);

class IdeServer {
public:
    // What happens on a connection, told on the server's thread: one has
    // become a WebSocket (with the right token), a text message has come
    // whole, or it has gone.
    struct Events {
        std::function<void(u64 client)> opened;
        std::function<void(u64 client, std::string text)> message;
        std::function<void(u64 client)> closed;
    };
    static constexpr u64 kMost = 64ull << 20;  // a message's most bytes (openDiff carries a whole file)
    static constexpr size_t kMostClients = 16;

    IdeServer() = default;
    IdeServer(const IdeServer&) = delete;
    IdeServer& operator=(const IdeServer&) = delete;
    ~IdeServer() { stop(); }

    // Listening on 127.0.0.1, a port the system gives (port() says which),
    // for connections that bring `token`; false and why when it cannot.
    bool start(const std::string& token, Events events, std::string* why);
    void stop();
    u16 port() const { return port_; }
    // A text message to a client, and a client let go (any thread's; what
    // is sent before close() goes first).
    void send(u64 client, std::string text);
    void close(u64 client);
    size_t clients() const { return clients_; }

private:
    struct Conn;
    void run(std::stop_token stop);
    void wake();

    int fd_ = -1;
    int wake_[2] = {-1, -1};
    u16 port_ = 0;
    std::string token_;
    Events events_;
    std::mutex mu_;
    std::vector<std::pair<u64, std::string>> outbox_;  // (mu_) frames to send, made already
    std::vector<u64> closing_;                         // (mu_)
    std::atomic<size_t> clients_{0};
    std::jthread thread_;  // (last: stopped and joined first)
};

}  // namespace blit
