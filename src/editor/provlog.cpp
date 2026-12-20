#include "provlog.hpp"

#include <algorithm>
#include <utility>

#include "json.hpp"

namespace blit {

std::string prov_line(const ProvRun& r) {
    json::Writer w;
    w.begin_object().member("name", r.name).member("cmd", r.cmd).member("dir", r.dir).member("commit", r.commit).member("dirty", r.dirty).member("variants", r.variants);
    w.member("status", r.status).member("started", r.started).member("ended", r.ended);
    for (const auto* list : {&r.inputs, &r.written}) {
        w.key(list == &r.inputs ? "inputs" : "written").begin_array();
        for (const ProvFile& f : *list) w.begin_array().value(f.path).value(f.hash).value(f.size).end_array();
        w.end_array();
    }
    w.end_object();
    return w.out;
}

std::vector<ProvRun> prov_runs_read(const std::string& text) {
    std::vector<ProvRun> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        json::Doc d;
        if (d.parse(text.substr(at, nl - at))) {
            const json::Value v = d.root();
            ProvRun r;
            r.name = v["name"].str(), r.cmd = v["cmd"].str(), r.dir = v["dir"].str(), r.commit = v["commit"].str(), r.variants = v["variants"].str();
            r.dirty = v["dirty"].boolean(), r.status = static_cast<int>(v["status"].integer()), r.started = v["started"].integer(), r.ended = v["ended"].integer();
            for (const json::Value f : v["inputs"]) r.inputs.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u64>(f.at(2).integer())});
            for (const json::Value f : v["written"]) r.written.push_back({std::string(f.at(0).str()), std::string(f.at(1).str()), static_cast<u64>(f.at(2).integer())});
            out.push_back(std::move(r));
        }
        at = nl + 1;
    }
    return out;
}

}  // namespace blit
