// What docker and podman say of their containers, read (containers.hpp):
// docker's {{json .}} lines and podman's arrays of containers, images,
// compose projects and stats.
#include <cstdio>
#include <string>
#include <vector>

#include "containers.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string flat(const std::vector<ContainerRow>& v) {
    std::string out;
    for (const ContainerRow& r : v) out += r.id + " " + r.name + " " + r.image + " " + r.state + " " + r.status + " " + r.ports + " " + r.created + " " + r.size + " " + r.files + "|";
    return out;
}

int main() {
    check("docker's containers",
          flat(containers_read(R"({"ID":"0123456789abcdef","Names":"web","Image":"nginx","State":"","Status":"Up 2 hours","Ports":"0.0.0.0:80->80/tcp","RunningFor":"2 hours ago"})"
                               "\nnot json\n",
                               false)),
          "0123456789ab web nginx running Up 2 hours 0.0.0.0:80->80/tcp 2 hours ago  |");
    check("podman's containers",
          flat(containers_read(R"([{"Id":"fedcba9876543210","Names":["db"],"Image":"postgres","State":"exited","Status":"",)"
                               R"("Ports":[{"host_ip":"","container_port":5432,"host_port":15432,"protocol":"tcp"}],"CreatedAt":"5 days ago"}])",
                               true)),
          "fedcba987654 db postgres exited exited 0.0.0.0:15432->5432/tcp 5 days ago  |");
    check("docker's images", flat(container_images_read(R"({"ID":"sha1","Repository":"nginx","Tag":"latest","Size":"190MB","CreatedSince":"3 weeks ago"})", false)),
          "sha1 nginx:latest     3 weeks ago 190MB |");
    check("podman's images", flat(container_images_read(R"([{"Id":"sha2","Names":[],"Size":25000000,"CreatedSince":"1 day ago"}])", true)), "sha2 <none>     1 day ago 25MB |");
    check("compose", flat(compose_read(R"j([{"Name":"app","Status":"running(2)","ConfigFiles":"/p/compose.yaml"}])j")), " app   running(2)    /p/compose.yaml|");
    std::string got;
    for (const ContainerStats& s : container_stats_read(R"({"Name":"web","CPUPerc":"0.5%","MemUsage":"10MiB / 1GiB"})" "\n", false)) got += s.name + " " + s.cpu + " " + s.mem + "|";
    for (const ContainerStats& s : container_stats_read(R"([{"name":"db","cpu_percent":"1%","mem_usage":"20MB"}])", true)) got += s.name + " " + s.cpu + " " + s.mem + "|";
    check("stats", got, "web 0.5% 10MiB / 1GiB|db 1% 20MB|");
    std::string words;
    for (const std::string& w : engine_argv("podman", {"ps", "-a b"})) words += w + "|";
    check("podman run through sh", words, "/bin/sh|-c|exec \"${BLIT_PODMAN:-podman}\" \"$@\"|sh|ps|-a b|");
    auto missing = [](int code, const char* err) { return std::string(engine_missing(code, err) ? "missing" : "there"); };
    check("no such program", missing(127, "") + " " + missing(1, "sh: docker: No such file or directory") + " " + missing(127, "sh: 1: exec: docker: not found"), "missing missing missing");
    check("there, whatever it said", missing(0, "warning: config not found") + " " + missing(1, "Error: No such object: x") + " " + missing(-1, "no connection to box"), "there there there");
    check("why it failed", engine_failed(1, "Error: no\nmore\n", "", "podman") + " | " + engine_failed(127, "", "box", "podman") + " | " + engine_failed(127, "", "box", "docker"),
          "podman: Error: no | podman is not installed on box | docker is not installed on box (nor podman)");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("containers: all passed\n");
    return failed ? 1 : 0;
}
