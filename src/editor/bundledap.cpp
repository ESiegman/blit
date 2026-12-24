#include "bundledap.hpp"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>

#include "base64.hpp"
#include "bundle.hpp"
#include "fsio.hpp"
#include "json.hpp"

namespace blit {

namespace {

constexpr const char* kNothingRuns = "this is a debug bundle: nothing runs, and only what was written down can be read";

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

u64 word_at(std::string_view b, u64 at, int n, bool big) {
    u64 v = 0;
    for (int i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>(b[at + static_cast<u64>(big ? n - 1 - i : i)])) << (8 * i);
    return v;
}

std::string trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n')) s.remove_suffix(1);
    return std::string(s);
}

}  // namespace

BundleSession::BundleSession(StopRecord r, std::string folder, std::string program) : r_(std::move(r)), folder_(std::move(folder)), program_(std::move(program)) {
    for (const StopThread& t : r_.threads)
        for (const StopFrame& f : t.frames) frames_.push_back(&f);
    read_program();
}

// The ELF's segments that are loaded and never written: its code and its
// constants, as the target had them.
void BundleSession::read_program() {
    const std::string_view b = program_;
    if (b.size() < 64 || !b.starts_with("\177ELF")) return;
    const bool wide = b[4] == 2, big = b[5] == 2;
    const int n = wide ? 8 : 4;
    const u64 table = word_at(b, wide ? 0x20 : 0x1C, n, big), each = word_at(b, wide ? 0x36 : 0x2A, 2, big), count = word_at(b, wide ? 0x38 : 0x2C, 2, big);
    if (each < (wide ? 56u : 32u) || table > b.size() || each * count > b.size() - table) return;
    for (u64 i = 0; i < count; ++i) {
        const u64 h = table + i * each;
        const u64 flags = word_at(b, h + (wide ? 4 : 24), 4, big), off = word_at(b, h + (wide ? 8 : 4), n, big);
        const u64 addr = word_at(b, h + (wide ? 16 : 8), n, big), size = word_at(b, h + (wide ? 32 : 16), n, big);
        constexpr u64 kLoad = 1, kWrite = 2;
        if (word_at(b, h, 4, big) != kLoad || (flags & kWrite) || off > b.size() || size > b.size() - off) continue;
        spans_.push_back({addr, off, size});
    }
}

std::string BundleSession::respond(const json::Value& req, bool ok, const std::string& body, const std::string& why) {
    std::string j = "{\"seq\":" + std::to_string(seq_++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(req["seq"].integer()) + ",\"success\":" + (ok ? "true" : "false") +
                    ",\"command\":" + json::quoted(req["command"].str());
    if (!why.empty()) j += ",\"message\":" + json::quoted(why);
    if (!body.empty()) j += ",\"body\":" + body;
    return j + "}";
}

std::string BundleSession::event(const std::string& name, const std::string& body) {
    return "{\"seq\":" + std::to_string(seq_++) + ",\"type\":\"event\",\"event\":" + json::quoted(name) + ",\"body\":" + body + "}";
}

const StopFrame* BundleSession::frame(i64 id) const { return id >= 1 && id <= static_cast<i64>(frames_.size()) ? frames_[static_cast<size_t>(id - 1)] : nullptr; }

i64 BundleSession::ref_of(const std::vector<StopVar>& in) {
    const auto [it, fresh] = ref_ids_.try_emplace(&in, static_cast<i64>(refs_.size()) + 1);
    if (fresh) refs_.push_back(&in);
    return it->second;
}

std::string BundleSession::var_json(const StopVar& v) {
    json::Writer w;
    w.begin_object().member("name", v.name).member("value", v.in.empty() && v.more ? v.value + (v.value.empty() ? "" : " ") + "(its members are not in the bundle)" : v.value);
    if (!v.type.empty()) w.member("type", v.type);
    w.member("evaluateName", v.expr).member("variablesReference", v.in.empty() ? i64{0} : ref_of(v.in));
    if (!v.in.empty()) w.member("namedVariables", static_cast<i64>(v.in.size()));
    w.end_object();
    return std::move(w.out);
}

// A variable by the expression the debugger gave it, or by its name and its
// members' ("s.x[2]", "p->next", "$pc", "*p" where that is a member's name).
const StopVar* BundleSession::find(const StopFrame& f, std::string_view expr) const {
    const StopVar* got = nullptr;
    const auto look = [&](const auto& self, const std::vector<StopVar>& in) -> void {
        for (const StopVar& v : in) {
            if (got) return;
            if (v.expr == expr) got = &v;
            else self(self, v.in);
        }
    };
    const bool reg = expr.starts_with('$');
    for (const StopScope& s : f.scopes) {
        if (reg != (s.hint == "registers")) continue;
        if (reg) {
            for (const StopVar& v : s.vars)
                if (v.name == expr.substr(1)) return &v;
        }
        look(look, s.vars);
        if (got) return got;
    }
    if (reg) return nullptr;
    // (By its parts.)
    std::vector<std::string> parts;
    std::string one;
    for (size_t i = 0; i < expr.size(); ++i) {
        const char c = expr[i];
        const bool arrow = c == '-' && i + 1 < expr.size() && expr[i + 1] == '>';
        if (c == '.' || arrow || c == '[') {
            if (!one.empty()) parts.push_back(std::exchange(one, {}));
            i += arrow;
            if (c == '[') one = "[";
        } else {
            one += c;
        }
    }
    if (!one.empty()) parts.push_back(one);
    if (parts.empty()) return nullptr;
    for (const StopScope& s : f.scopes) {
        if (s.hint == "registers") continue;
        const std::vector<StopVar>* in = &s.vars;
        const StopVar* v = nullptr;
        for (const std::string& p : parts) {
            v = nullptr;
            const std::string bare = p.starts_with('[') && p.ends_with(']') ? p.substr(1, p.size() - 2) : p;
            // (An array's rows of elements, "[0..99]", are looked into too.)
            const auto level = [&](const auto& self, const std::vector<StopVar>& from) -> void {
                for (const StopVar& m : from) {
                    if (v) return;
                    if (m.name == p || m.name == bare) v = &m;
                    else if (m.name.starts_with('[') && m.name.find("..") != std::string::npos) self(self, m.in);
                }
            };
            level(level, *in);
            if (!v) break;
            in = &v->in;
        }
        if (v) return v;
    }
    return nullptr;
}

std::vector<std::string> BundleSession::request(const json::Value& req) {
    const std::string cmd(req["command"].str());
    const json::Value a = req["arguments"];
    if (cmd == "initialize")
        return {respond(req, true, std::string("{\"supportsConfigurationDoneRequest\":true,\"supportsEvaluateForHovers\":true,\"supportsExceptionInfoRequest\":true,\"supportsReadMemoryRequest\":") +
                                       (spans_.empty() ? "false" : "true") + "}")};
    if (cmd == "launch" || cmd == "attach") {
        std::vector<std::string> out{respond(req, true, {})};
        out.push_back(event("initialized", "{}"));
        return out;
    }
    if (cmd == "configurationDone") {
        std::vector<std::string> out{respond(req, true, {})};
        const i64 thread = r_.thread ? r_.thread : r_.threads.empty() ? 1 : r_.threads.front().id;
        json::Writer w;
        w.begin_object().member("reason", r_.reason.empty() ? std::string("pause") : r_.reason).member("threadId", thread).member("allThreadsStopped", true);
        if (!r_.exception.empty()) w.member("text", r_.exception);
        w.end_object();
        out.push_back(event("stopped", w.out));
        return out;
    }
    if (cmd == "threads") {
        json::Writer w;
        w.begin_object().key("threads").begin_array();
        for (const StopThread& t : r_.threads) w.begin_object().member("id", t.id).member("name", t.name.empty() ? "thread " + std::to_string(t.id) : t.name).end_object();
        w.end_array().end_object();
        return {respond(req, true, w.out)};
    }
    if (cmd == "stackTrace") {
        const i64 thread = a["threadId"].integer(), from = std::max<i64>(0, a["startFrame"].integer()), levels = a["levels"].integer();
        json::Writer w;
        w.begin_object().key("stackFrames").begin_array();
        i64 total = 0;
        for (const StopThread& t : r_.threads) {
            if (t.id != thread) continue;
            total = static_cast<i64>(t.frames.size());
            for (i64 i = from; i < total && (levels <= 0 || i < from + levels); ++i) {
                const StopFrame& f = t.frames[static_cast<size_t>(i)];
                const i64 id = std::ranges::find(frames_, &f) - frames_.begin() + 1;
                w.begin_object().member("id", id).member("name", f.name).member("line", f.line).member("column", 0);
                if (f.ip) w.member("instructionPointerReference", hex(f.ip));
                if (!folder_.empty() && bundle_path_ok(f.file)) w.key("source").begin_object().member("name", f.file.substr(f.file.rfind('/') + 1)).member("path", folder_ + "/" + f.file).end_object();
                w.end_object();
            }
        }
        w.end_array().member("totalFrames", total).end_object();
        return {respond(req, true, w.out)};
    }
    if (cmd == "scopes") {
        const StopFrame* f = frame(a["frameId"].integer());
        json::Writer w;
        w.begin_object().key("scopes").begin_array();
        for (size_t i = 0; f && i < f->scopes.size(); ++i) {
            const StopScope& own = f->scopes[i];
            w.begin_object().member("name", own.name).member("variablesReference", own.vars.empty() ? i64{0} : ref_of(own.vars)).member("namedVariables", static_cast<i64>(own.vars.size())).member("expensive", false);
            if (!own.hint.empty()) w.member("presentationHint", own.hint);
            w.end_object();
        }
        w.end_array().end_object();
        return {respond(req, true, w.out)};
    }
    if (cmd == "variables") {
        const i64 ref = a["variablesReference"].integer();
        if (ref < 1 || ref > static_cast<i64>(refs_.size())) return {respond(req, false, {}, "no such variable in the bundle")};
        const std::vector<StopVar>& in = *refs_[static_cast<size_t>(ref - 1)];
        const size_t from = std::min(in.size(), static_cast<size_t>(std::max<i64>(0, a["start"].integer())));
        const size_t n = a["count"].integer() > 0 ? static_cast<size_t>(a["count"].integer()) : in.size();
        json::Writer w;
        w.begin_object().key("variables").begin_array();
        for (size_t i = from; i < in.size() && i - from < n; ++i) w.raw(var_json(in[i]));
        w.end_array().end_object();
        return {respond(req, true, w.out)};
    }
    if (cmd == "evaluate") {
        const std::string expr = trimmed(a["expression"].str());
        const StopFrame* f = frame(a["frameId"].integer());
        if (!f && !frames_.empty()) f = frames_.front();
        const StopVar* v = f ? find(*f, expr) : nullptr;
        if (!v) return {respond(req, false, {}, "not in the bundle: only the variables and registers written down can be read")};
        json::Writer w;
        w.begin_object().member("result", v->value).member("type", v->type).member("variablesReference", v->in.empty() ? i64{0} : ref_of(v->in)).end_object();
        return {respond(req, true, w.out)};
    }
    if (cmd == "exceptionInfo") {
        json::Writer w;
        std::string all;
        for (const std::string& l : r_.details) all += (all.empty() ? "" : "\n") + l;
        w.begin_object().member("exceptionId", r_.exception.empty() ? r_.reason : r_.exception).member("breakMode", "always").key("details").begin_object().member("stackTrace", all).end_object().end_object();
        return {respond(req, true, w.out)};
    }
    if (cmd == "readMemory") {
        const u64 at = std::strtoull(std::string(a["memoryReference"].str()).c_str(), nullptr, 0) + static_cast<u64>(a["offset"].integer());
        const u64 want = static_cast<u64>(std::clamp<i64>(a["count"].integer(), 0, 1 << 20));
        for (const Span& s : spans_) {
            if (at < s.addr || at - s.addr >= s.size) continue;
            const u64 n = std::min(want, s.size - (at - s.addr));
            json::Writer w;
            w.begin_object().member("address", hex(at)).member("unreadableBytes", static_cast<i64>(want - n)).member("data", to_base64(program_.substr(s.at + (at - s.addr), n))).end_object();
            return {respond(req, true, w.out)};
        }
        return {respond(req, false, {}, "not in the bundle: only the program's code and constants are, not the memory it wrote")};
    }
    if (cmd == "setBreakpoints" || cmd == "setFunctionBreakpoints" || cmd == "setInstructionBreakpoints" || cmd == "setDataBreakpoints" || cmd == "setExceptionBreakpoints") {
        json::Writer w;
        w.begin_object().key("breakpoints").begin_array();
        for ([[maybe_unused]] const json::Value b : a["breakpoints"]) w.begin_object().member("verified", false).member("message", kNothingRuns).end_object();
        w.end_array().end_object();
        return {respond(req, true, w.out)};
    }
    if (cmd == "disconnect" || cmd == "terminate") {
        over_ = true;
        std::vector<std::string> out{respond(req, true, {})};
        out.push_back(event("terminated", "{}"));
        return out;
    }
    return {respond(req, false, {}, kNothingRuns)};
}

int bundle_dap_main(const char* folder) {
    std::string text, program;
    StopRecord r;
    if (!fs_read(std::string(folder) + "/" + kBundleStop, &text, 256u << 20) || !stop_parse(text, &r)) {
        std::fprintf(stderr, "%s has no stop written down in it\n", folder);
        return 1;
    }
    Bundle b;
    if (fs_read(std::string(folder) + "/" + kBundleManifest, &text, 16u << 20) && bundle_parse(text, &b) && !b.program.empty()) (void)fs_read(std::string(folder) + "/" + b.program, &program, 1u << 30);
    BundleSession s(std::move(r), folder, std::move(program));
    std::string in;
    while (!s.over()) {
        char buf[65536];
        const ssize_t k = ::read(0, buf, sizeof buf);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        in.append(buf, static_cast<size_t>(k));
        for (size_t head = in.find("\r\n\r\n"); head != std::string::npos; head = in.find("\r\n\r\n")) {
            const size_t cl = in.find("Content-Length:");
            const size_t len = cl < head ? std::strtoull(in.c_str() + cl + 15, nullptr, 10) : 0;
            if (in.size() < head + 4 + len) break;
            json::Doc doc;
            const bool ok = doc.parse(in.substr(head + 4, len));
            in.erase(0, head + 4 + len);
            if (!ok) continue;
            for (const std::string& m : s.request(doc.root())) {
                const std::string out = "Content-Length: " + std::to_string(m.size()) + "\r\n\r\n" + m;
                for (size_t at = 0; at < out.size();) {
                    const ssize_t n = ::write(1, out.data() + at, out.size() - at);
                    if (n < 0 && errno == EINTR) continue;
                    if (n <= 0) return 0;
                    at += static_cast<size_t>(n);
                }
            }
        }
    }
    return 0;
}

}  // namespace blit
