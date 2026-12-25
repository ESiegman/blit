#include "containers.hpp"

#include <format>
#include <functional>
#include <utility>

#include "hops.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "shell.hpp"

namespace blit {

namespace {

// Podman's ports ([{host_ip, container_port, host_port, protocol}]) as docker writes them.
std::string podman_ports(const json::Value& ports) {
    std::string s;
    for (const json::Value p : ports) {
        const std::string ip(p["host_ip"].str());
        s += (s.empty() ? "" : ", ") + (ip.empty() ? std::string("0.0.0.0") : ip) + ":" + std::to_string(static_cast<long long>(p["host_port"].number())) + "->" +
             std::to_string(static_cast<long long>(p["container_port"].number())) + "/" + std::string(p["protocol"].str().empty() ? "tcp" : p["protocol"].str());
    }
    return s;
}

// Each line's JSON (docker's {{json .}}), else the one array's values (podman's).
void each_value(std::string_view out, bool array, const std::function<void(const json::Value&)>& each) {
    if (array) {
        json::Doc j;
        if (j.parse(std::string(out)))
            for (const json::Value v : j.root()) each(v);
        return;
    }
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        json::Doc j;
        if (j.parse(std::string(out.substr(at, nl - at)))) each(j.root());
        at = nl + 1;
    }
}

}  // namespace

std::vector<ContainerRow> containers_read(std::string_view out, bool podman) {
    std::vector<ContainerRow> rows;
    each_value(out, podman, [&](const json::Value& v) {
        ContainerRow r;
        r.kind = ContainerRow::kContainer;
        if (podman) {
            r.id = std::string(v["Id"].str()).substr(0, 12), r.image = std::string(v["Image"].str());
            r.name = v["Names"].is_array() && v["Names"].size() ? std::string(v["Names"].at(0).str()) : r.id;
            r.state = std::string(v["State"].str()), r.status = std::string(v["Status"].str()), r.ports = podman_ports(v["Ports"]);
            r.created = std::string(v["CreatedAt"].str());
            if (r.status.empty()) r.status = r.state;
        } else {
            r.id = std::string(v["ID"].str()).substr(0, 12), r.name = std::string(v["Names"].str()), r.image = std::string(v["Image"].str());
            r.state = std::string(v["State"].str()), r.status = std::string(v["Status"].str()), r.ports = std::string(v["Ports"].str());
            r.created = std::string(v["RunningFor"].str());
            if (r.state.empty()) r.state = r.status.starts_with("Up") ? "running" : "exited";
        }
        rows.push_back(std::move(r));
    });
    return rows;
}

std::vector<ContainerRow> container_images_read(std::string_view out, bool podman) {
    std::vector<ContainerRow> rows;
    each_value(out, podman, [&](const json::Value& v) {
        ContainerRow r;
        r.kind = ContainerRow::kImage;
        if (podman) {
            r.id = std::string(v["Id"].str()), r.created = std::string(v["CreatedSince"].str());
            r.size = v["Size"].is_number() ? std::format("{:.0f}MB", v["Size"].number() / 1e6) : std::string(v["Size"].str());
            r.name = v["Names"].is_array() && v["Names"].size() ? std::string(v["Names"].at(0).str()) : "<none>";
        } else {
            r.id = std::string(v["ID"].str()), r.size = std::string(v["Size"].str()), r.created = std::string(v["CreatedSince"].str());
            r.name = std::string(v["Repository"].str()) + ":" + std::string(v["Tag"].str());
        }
        rows.push_back(std::move(r));
    });
    return rows;
}

std::vector<ContainerRow> compose_read(std::string_view out) {
    std::vector<ContainerRow> rows;
    each_value(out, true, [&](const json::Value& v) {
        ContainerRow r;
        r.kind = ContainerRow::kCompose;
        r.name = std::string(v["Name"].str()), r.status = std::string(v["Status"].str()), r.files = std::string(v["ConfigFiles"].str());
        rows.push_back(std::move(r));
    });
    return rows;
}

std::vector<ContainerStats> container_stats_read(std::string_view out, bool podman) {
    std::vector<ContainerStats> rows;
    each_value(out, podman, [&](const json::Value& v) {
        if (podman) rows.push_back({std::string(v["name"].str()), std::string(v["cpu_percent"].str()), std::string(v["mem_usage"].str())});
        else rows.push_back({std::string(v["Name"].str()), std::string(v["CPUPerc"].str()), std::string(v["MemUsage"].str())});
    });
    return rows;
}

std::vector<std::string> engine_argv(const std::string& engine, std::vector<std::string> args) {
    const HopKind* const k = hop_kind(engine + ":x");
    std::vector<std::string> argv = {"/bin/sh", "-c", "exec " + (k ? hop_program(*k) : sh_word(engine)) + " \"$@\"", "sh"};
    for (std::string& a : args) argv.push_back(std::move(a));
    return argv;
}

bool engine_missing(int code, const std::string& err) {
    // (127, or macOS's sh's exec, which says so with another code)
    return code == 127 || (code != 0 && (err.find("not found") != std::string::npos || (err.starts_with("sh: ") && err.find("No such file or directory") != std::string::npos)));
}

std::string engine_failed(int code, const std::string& err, const std::string& host, const std::string& engine) {
    if (engine_missing(code, err)) return engine == "docker" ? not_installed("docker", host) + " (nor podman)" : not_installed(engine, host);
    return engine + ": " + err.substr(0, err.find('\n'));
}

}  // namespace blit
