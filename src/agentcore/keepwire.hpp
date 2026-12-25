#pragma once
// What the processes that keep something running without blit are made of:
// a kept terminal's (termkeep.hpp) and a kept kernel's (kernelkeep.hpp).
// Each is found by its socket, named for it, in a folder only this account
// can enter. What is said over it is a message at a time: its length, its
// type, and most often named fields, so that a blit and a keeper of
// different versions understand each other: what one does not know of, it
// leaves. Plain POSIX, built into blit and its agent.
#include <sys/types.h>

#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// ---------------------------------------------------------------- messages

inline constexpr size_t kKeepMost = 64u << 20;  // (no message is this long: what says so is not a keeper's)

using KeepFields = std::vector<std::pair<std::string, std::string>>;
std::string keep_pack(const KeepFields& f);
KeepFields keep_unpack(std::string_view s);
std::string keep_field(const KeepFields& f, std::string_view name);  // ("": it has none)
i64 keep_number(const KeepFields& f, std::string_view name);
std::string keep_message(u8 type, std::string_view body);
// The messages at the front of `in`, whole ones, given and taken away;
// false: it is not a keeper's or a blit's.
bool keep_messages(std::string* in, const std::function<void(u8 type, std::string_view body)>& each);

// Everything written to a socket (one whose buffer is full is waited for, a few seconds), or false.
bool keep_put(int fd, std::string_view s);
// The next message, waited for until `ms` go by with nothing more of it, or
// `stop`; the descriptors that came with it.
bool keep_take(int fd, int ms, u8* type, std::string* body, std::vector<int>* fds = nullptr, std::stop_token stop = {});

// ---------------------------------------------------------------- sockets

// The folder of the sockets of one kind ("terminals", "kernels"); "": it cannot be made.
std::string keep_dir(const std::string& kind);
// A new keeper's number, and whether a file's name is one.
std::string keep_new_id();
bool keep_good_id(std::string_view id);
// The keepers there are in a folder, by their numbers, each asked how it is
// (`ask`, for `ms` at most) and what it says given to `each`. One that has
// gone without tidying up is tidied up.
void keep_each(const std::string& dir, u8 ask, u8 is, int ms, const std::function<void(const std::string& id, const KeepFields& f)>& each);
// Connected to one, or -1.
int keep_reach(const std::string& path, bool* gone = nullptr);
void keep_not_waiting(int fd);  // (O_NONBLOCK)

// A keeper's socket.
struct KeepListener {
    std::string path;
    int fd = -1;
    bool listen();
    // Its name taken away (a /tmp swept clean): made again. False: it
    // cannot be, and no blit can reach it.
    bool look();
    int accept();  // (-1: none)
    void remove();

private:
    ino_t named_ = 0;  // (the socket's file, as this keeper made it)
};

// A blit's connection, as its keeper has it.
struct KeepConn {
    int fd = -1;
    std::string in, out;
    size_t out_at = 0;
    void say(u8 type, std::string_view body) { out += keep_message(type, body); }
    size_t waiting() const { return out.size() - out_at; }
    // What came from it, a message at a time; false once it has gone.
    bool take(const std::function<void(u8 type, std::string_view body)>& each);
    bool give();  // what waits for it, as far as it takes it
};

}  // namespace blit
