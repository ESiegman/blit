#pragma once
// blit --bundle-dap FOLDER: a debug adapter on the standard streams for a
// stop that was written down (stoprecord.hpp, a debug bundle taken out into
// FOLDER): the Debug tab shows its threads, stacks, variables and registers
// as it does a program's stopped now, with no debugger, no program run and
// no board. What would run or change something is refused. BundleSession is
// that debugger, apart from the streams: requests in, messages out.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "stoprecord.hpp"

namespace blit {

namespace json {
class Value;
}

class BundleSession {
public:
    // `folder`: where the bundle's files are, for the frames' sources ("":
    // none said); `program`: its program's bytes, what of a target's memory
    // is known without it (the parts nothing writes to).
    BundleSession(StopRecord r, std::string folder, std::string program);
    BundleSession(const BundleSession&) = delete;
    BundleSession& operator=(const BundleSession&) = delete;
    // What is said to one request of the client's: JSON messages, in order.
    std::vector<std::string> request(const json::Value& req);
    bool over() const { return over_; }

private:
    struct Span {
        u64 addr = 0, at = 0, size = 0;  // (where the target has it, where in program_)
    };
    std::string respond(const json::Value& req, bool ok, const std::string& body, const std::string& why = {});
    std::string event(const std::string& name, const std::string& body);
    const StopFrame* frame(i64 id) const;
    const StopVar* find(const StopFrame& f, std::string_view expr) const;
    i64 ref_of(const std::vector<StopVar>& in);
    std::string var_json(const StopVar& v);
    void read_program();
    StopRecord r_;
    std::string folder_, program_;
    std::vector<Span> spans_;
    std::vector<const StopFrame*> frames_;           // a frame's id: its place here, from 1
    std::vector<const std::vector<StopVar>*> refs_;  // a reference: its place here, from 1
    std::map<const std::vector<StopVar>*, i64> ref_ids_;
    i64 seq_ = 1;
    bool over_ = false;
};

int bundle_dap_main(const char* folder);

}  // namespace blit
