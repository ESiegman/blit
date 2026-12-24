#pragma once
// Whether a service a task started answers yet (BuildTask::ready): its port,
// its address, a command of the project's, a file it makes, asked again and
// again on a thread of its own, on the machine the service runs on. (What it
// prints is its terminal's: builds.cpp looks there.)
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "build.hpp"

namespace blit {

// Something on this machine listens on the port (localhost's, IPv4 or
// IPv6). Quick: nothing there says so at once.
bool port_answers(int port, int ms = 200);

class ServiceWait {
public:
    // `root`: the project's folder; `vars`: its environment ("NAME=value").
    // `notify`, on its thread: it answers now, or every so often where what
    // it prints is waited for too.
    ServiceWait(ServiceReady ready, std::string root, std::vector<std::string> vars, std::function<void()> notify);
    ~ServiceWait();  // (never waits)
    ServiceWait(const ServiceWait&) = delete;
    ServiceWait& operator=(const ServiceWait&) = delete;

    bool answers() const;         // all but its output (true at once when only that is waited for)
    std::string problem() const;  // why it cannot be asked: "curl is not installed on lab"

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};

// What is waited for, in words: "port 8080", "http://localhost:3000 to answer".
std::string ready_words(const ServiceReady& r);

}  // namespace blit
