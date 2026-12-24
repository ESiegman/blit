// A stop written down (stoprecord.hpp) as JSON, and read.
#include <cstdlib>

#include "json.hpp"
#include "stoprecord.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 32;  // (read no deeper: a file made to overflow the stack)

void var_out(json::Writer& w, const StopVar& v) {
    w.begin_object().member("n", v.name).member("v", v.value);
    if (!v.type.empty()) w.member("t", v.type);
    if (!v.expr.empty() && v.expr != v.name) w.member("e", v.expr);
    if (v.more) w.member("more", v.more);
    if (!v.in.empty()) {
        w.key("in").begin_array();
        for (const StopVar& m : v.in) var_out(w, m);
        w.end_array();
    }
    w.end_object();
}

StopVar var_in(const json::Value& j, int depth) {
    StopVar v{std::string(j["n"].str()), std::string(j["v"].str()), std::string(j["t"].str()), std::string(j["e"].str()), j["more"].integer(), {}};
    if (v.expr.empty()) v.expr = v.name;
    if (depth < kDeepest)
        for (const json::Value m : j["in"]) v.in.push_back(var_in(m, depth + 1));
    return v;
}

}  // namespace

std::string stop_json(const StopRecord& r) {
    json::Writer w;
    w.begin_object().member("reason", r.reason).member("exception", r.exception).member("debugger", r.debugger).member("thread", r.thread).member("cut", r.cut);
    w.key("details").begin_array();
    for (const std::string& l : r.details) w.value(l);
    w.end_array().key("threads").begin_array();
    for (const StopThread& t : r.threads) {
        w.begin_object().member("id", t.id).member("name", t.name).member("more", t.more).key("frames").begin_array();
        for (const StopFrame& f : t.frames) {
            char ip[24];
            std::snprintf(ip, sizeof ip, "0x%llx", static_cast<unsigned long long>(f.ip));
            w.begin_object().member("name", f.name).member("path", f.path).member("file", f.file).member("line", f.line).member("ip", ip).key("scopes").begin_array();
            for (const StopScope& s : f.scopes) {
                w.begin_object().member("name", s.name).member("hint", s.hint).key("vars").begin_array();
                for (const StopVar& v : s.vars) var_out(w, v);
                w.end_array().end_object();
            }
            w.end_array().end_object();
        }
        w.end_array().end_object();
    }
    w.end_array().end_object();
    return std::move(w.out);
}

bool stop_parse(std::string_view text, StopRecord* r) {
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root()["threads"].is_array()) return false;
    const json::Value j = doc.root();
    r->reason = j["reason"].str(), r->exception = j["exception"].str(), r->debugger = j["debugger"].str();
    r->thread = j["thread"].integer(), r->cut = j["cut"].boolean();
    for (const json::Value l : j["details"]) r->details.emplace_back(l.str());
    for (const json::Value t : j["threads"]) {
        StopThread th{t["id"].integer(), std::string(t["name"].str()), {}, t["more"].boolean()};
        for (const json::Value f : t["frames"]) {
            StopFrame fr{std::string(f["name"].str()), std::string(f["path"].str()), std::string(f["file"].str()), static_cast<u32>(f["line"].integer()),
                         std::strtoull(std::string(f["ip"].str()).c_str(), nullptr, 16), {}};
            for (const json::Value s : f["scopes"]) {
                StopScope sc{std::string(s["name"].str()), std::string(s["hint"].str()), {}};
                for (const json::Value v : s["vars"]) sc.vars.push_back(var_in(v, 0));
                fr.scopes.push_back(std::move(sc));
            }
            th.frames.push_back(std::move(fr));
        }
        r->threads.push_back(std::move(th));
    }
    return true;
}

}  // namespace blit
