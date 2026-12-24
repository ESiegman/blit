// The Linux environments beside the containers (localenvs.hpp): each tool's
// list, read, its words for the shell, start, stop and removal, and what
// a tool that is not there or that fails says. And a throwaway container's
// parts (throwaway.hpp): the images there are, which files are copied, and
// the scripts, whose engine is one of two.
#include <cstdio>
#include <string>
#include <vector>

#include "hops.hpp"
#include "localenvs.hpp"
#include "throwaway.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string words(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& w : v) out += (out.empty() ? "" : "|") + w;
    return out;
}

// What a kind's list says, a row each: id, name, state, status, image, size, file.
static std::string read(const char* scheme, const std::string& out, int code = 0, const std::string& err = {}) {
    const LocalEnvs e = local_envs_read(*local_env_kind(scheme), code, out, err);
    std::string s = e.missing ? "missing " : "";
    if (!e.why.empty()) s += "why " + e.why + " ";
    for (const ContainerRow& r : e.rows) {
        if (r.kind != ContainerRow::kEnv || r.scheme != scheme) s += "(not one of its rows) ";
        s += "[" + r.id + "/" + r.name + "/" + r.state + "/" + r.status + "/" + r.image + "/" + r.size + "/" + r.files + "]";
    }
    return s;
}

static std::string asks(const char* scheme, const std::string& name) {
    const LocalEnvKind& k = *local_env_kind(scheme);
    std::string s;
    for (const auto& [what, fn] : {std::pair{"shell ", k.shell}, {"; start ", k.start}, {"; stop ", k.stop}, {"; remove ", k.remove}, {"; inspect ", k.inspect}})
        if (fn) s += what + words(fn(name));
    return s;
}

static std::string images(const std::string& out) {
    const ThrowawayImages t = throwaway_images_read(out);
    return t.engine + ": " + words(t.images) + (t.why.empty() ? "" : " why " + t.why);
}

static std::string files(bool git, std::string_view listed, bool git_folder) {
    std::string s = throwaway_files(git, listed, git_folder, [](const std::string& p) { return p != "/p/gone.c"; }, "/p");
    for (char& c : s)
        if (!c) c = '|';
    return s;
}

int main() {
    using namespace std::literals;
    // Every kind is a hop too: what is listed can be opened.
    for (const LocalEnvKind& k : local_env_kinds()) check("a kind to be let into", hop_scheme(std::string(k.scheme) + "://x/") ? "yes" : std::string(k.scheme), "yes");

    check("Distrobox's list", read("distrobox",
               "ID           | NAME                 | STATUS             | IMAGE                         \n"
               "0123456789ab | dev                  | Up 2 hours         | registry.fedoraproject.org/fedora-toolbox:41\n"
               ",org.opencon | ,org.opencontainers.image.title=ubuntu/dev,/sys | ,org.opencontainers.image.title=ubuntu/dev,/sys | ,org.opencontainers.image.title=ubuntu/dev,/sys\n"
               "ba9876543210 | arch                 | Exited (0) 3 days ago | quay.io/toolbx/arch-toolbox:latest\n"),
          "[dev/dev/running/Up 2 hours/registry.fedoraproject.org/fedora-toolbox:41//]"
          "[arch/arch/exited/Exited (0) 3 days ago/quay.io/toolbx/arch-toolbox:latest//]");
    check("with none", read("distrobox", "ID           | NAME                 | STATUS             | IMAGE\n"), "");
    check("its words", asks("distrobox", "dev"), "shell enter|--name|dev; start enter|--no-tty|--name|dev|--|true; stop stop|--yes|dev; remove rm|--yes|--force|dev");

    check("Lima's", read("lima",
               "{\"name\":\"default\",\"status\":\"Running\",\"vmType\":\"vz\",\"arch\":\"aarch64\",\"cpus\":4,\"memory\":4294967296}\n"
               "{\"name\":\"old\",\"status\":\"Stopped\",\"vmType\":\"qemu\",\"arch\":\"x86_64\",\"cpus\":2,\"memory\":1610612736}\n"
               "time=\"2026-12-01\" level=warning msg=\"a thing\"\n"),
          "[default/default/running/Running/vz aarch64/4 CPUs, 4 GiB/][old/old/stopped/Stopped/qemu x86_64/2 CPUs, 1.5 GiB/]");
    check("with none", read("lima", ""), "");
    check("its words", asks("lima", "old"), "shell shell|old; start start|--tty=false|old; stop stop|old; remove delete|--force|old; inspect list|--json|old");

    check("OrbStack's, but for the machine its containers run in", read("orbstack",
               R"([{"name":"docker","image":{"distro":"docker"},"builtin":true,"state":"running"},)"
               R"({"name":"ubuntu","image":{"distro":"ubuntu","version":"noble","arch":"arm64"},"builtin":false,"state":"running"},{"name":"x","state":"stopped"}])"),
          "[ubuntu/ubuntu/running/running/ubuntu noble arm64//][x/x/stopped/stopped///]");
    check("not JSON", read("orbstack", "no machines\n"), "");
    check("its words", asks("orbstack", "x"), "shell run|-m|x; start start|x; stop stop|x; remove delete|--force|x; inspect info|x|--format|json");

    check("a folder's Nix shells", read("nix", "file /src/my app/shell.nix\nflake /src/my app\nshells [\"ci\",\"default\"]\n"),
          "[%2Fsrc%2Fmy%20app/my app///flake.nix///src/my app][%2Fsrc%2Fmy%20app%23ci/my app#ci///flake.nix///src/my app]"
          "[%2Fsrc%2Fmy%20app%2Fshell.nix/my app///shell.nix///src/my app/shell.nix]");
    check("a flake Nix cannot read", read("nix", "flake /p\nwhy        error: syntax error, unexpected end of file\n"),
          "[%2Fp/p//error: syntax error, unexpected end of file/flake.nix///p]");
    check("a folder with none", read("nix", ""), "");
    check("a flake's shell", asks("nix", "%2Fsrc%2Fmy%20app%23ci"), "shell develop|--extra-experimental-features|nix-command flakes|/src/my app#ci");
    check("a shell.nix's", asks("nix", "%2Fp%2Fshell.nix"), "shell develop|--extra-experimental-features|nix-command flakes|--file|/p/shell.nix");

    check("a tool that is not there", read("lima", "BLIT-MISSING\n"), "missing ");
    check("one that fails, in its own words", read("orbstack", "", 1, "OrbStack is not running\nmore\n"), "why OrbStack is not running ");
    check("and with none", read("distrobox", "", 3), "why Distrobox ended with 3 ");
    check("no such kind", local_env_kind("docker") ? "one" : "none", "none");
    check("the folder to open", local_env_place_read("welcome\nBLIT-AT /home/me/a b\n"), "/home/me/a b");
    check("when it did not say", local_env_place_read("BLIT-AT \n"), "");

    check("docker's images", images("BLIT-ENGINE docker\nubuntu:24.04\n<none>:<none>\nalpine:3.20\n"), "docker: ubuntu:24.04|alpine:3.20");
    check("podman's", images("BLIT-ENGINE podman\ndocker.io/library/alpine:3.20\n"), "podman: docker.io/library/alpine:3.20");
    check("its daemon not running", images("BLIT-ENGINE docker\nCannot connect to the Docker daemon at unix:///var/run/docker.sock. Is the docker daemon running?\nBLIT-FAILED\n"),
          "docker:  why Cannot connect to the Docker daemon at unix:///var/run/docker.sock. Is the docker daemon running?");
    check("neither there", images(""), ": ");
    for (const char* engine : {"docker", "podman"}) {
        const std::string script = throwaway_script(engine, "alpine", "blit-throwaway-1")[2];
        check("the engine asked for", script.find(container_engine_word(engine) + " run -i --rm") != std::string::npos ? "it is" : script, "it is");
        check("and no other", script.find(engine == "docker"s ? "podman" : "docker") == std::string::npos ? "none" : script, "none");
        check("nothing of here mounted", script.find("-v") == std::string::npos && script.find("mount") == std::string::npos ? "none" : script, "none");
    }
    check("git's files, but for one deleted", files(true, "a.c\0gone.c\0b c/d.h\0"sv, true), "a.c|b c/d.h|.git|");
    check("a folder within a repository", files(true, "a.c\0"sv, false), "a.c|");
    check("one that is not git's", files(false, "", false), ".|");
    check("why", throwaway_why("Unable to find image\ndocker: Error response from daemon: pull access denied for nope.\nSee 'docker run --help'.\n"), "docker: Error response from daemon: pull access denied for nope.");
    check("with nothing said", throwaway_why("\n"), "it failed");
    check("a path in one", throwaway_path("docker://blit-throwaway-3f2a/work/a.c") && throwaway_path("podman://blit-throwaway-1/") ? "yes" : "no", "yes");
    check("and not in one", throwaway_path("docker://dev/blit-throwaway-1") || throwaway_path("/blit-throwaway-1/x") || throwaway_path("ssh://blit-throwaway-1/x") ? "yes" : "no", "no");
    if (!failed) std::printf("localenvs: ok\n");
    return failed != 0;
}
