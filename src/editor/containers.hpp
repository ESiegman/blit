#pragma once
// What docker and podman say of their containers, read (appcontainers.cpp
// asks and shows it): the containers, the images, the compose projects and
// their stats, from docker's {{json .}} lines or podman's JSON arrays.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A container, an image or a compose project, as the containers tab lists it.
struct ContainerRow {
    enum Kind : u8 { kNone, kContainer, kImage, kCompose, kEnv } kind = kNone;
    std::string id, name, image, state, status, ports, created, size, files;
    std::string cpu, mem;
    std::string scheme;  // (kEnv: which kind of local environment, localenvs.hpp's; id is its name to its own tool)
};

// `ps -a --format {{json .}}` (docker: a line each) or `ps -a --format
// json` (podman: one array, Names a list, Ports objects written as
// docker writes them).
std::vector<ContainerRow> containers_read(std::string_view out, bool podman);

// `images`, the same way: each image's id, name (REPOSITORY:TAG), size and age.
std::vector<ContainerRow> container_images_read(std::string_view out, bool podman);

// `docker compose ls -a --format json`: each project's name, status and files.
std::vector<ContainerRow> compose_read(std::string_view out);

// A container's use, as `stats --no-stream` gives it.
struct ContainerStats {
    std::string name, cpu, mem;
};
std::vector<ContainerStats> container_stats_read(std::string_view out, bool podman);

// The engine ("docker" or "podman"), run with these arguments: through sh,
// here or on the machine it is asked of, by the name the tests may give it
// ($BLIT_DOCKER, $BLIT_PODMAN).
std::vector<std::string> engine_argv(const std::string& engine, std::vector<std::string> args);

// Whether what sh said of such a run means that there is no such program,
// and what to say of a run that failed on `host`: that it is not installed
// (docker: nor podman, which is asked where docker is not), or its first line.
bool engine_missing(int code, const std::string& err);
std::string engine_failed(int code, const std::string& err, const std::string& host, const std::string& engine);

}  // namespace blit
