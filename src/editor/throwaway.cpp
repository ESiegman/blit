#include "throwaway.hpp"

#include <cstdlib>

#include "hops.hpp"
#include "shell.hpp"

namespace blit {

namespace {

std::string_view next_line(std::string_view* text) {
    const size_t nl = text->find('\n');
    std::string_view l = text->substr(0, nl);
    text->remove_prefix(nl == std::string_view::npos ? text->size() : nl + 1);
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
    return l;
}

}  // namespace

std::string throwaway_folder() {
    const char* own = std::getenv("BLIT_THROWAWAY_FOLDER");
    return own && *own ? own : "/work";
}

bool throwaway_path(std::string_view path) {
    if (!hop_scheme(path)) return false;
    return path.substr(path.find("://") + 3).starts_with(kThrowawayName);
}

std::string container_engine_word(std::string_view engine) {
    const HopKind* k = hop_kind(std::string(engine) + ":x");
    return k ? hop_program(*k) : std::string("\"\"");
}

std::vector<std::string> throwaway_images_script() {
    std::string s;
    for (const char* engine : {"docker", "podman"}) {
        const std::string e = container_engine_word(engine);
        s += "if command -v " + e + " >/dev/null 2>&1; then echo \"BLIT-ENGINE " + engine + "\"; " + e +
             " images --format \"{{.Repository}}:{{.Tag}}\" 2>&1 || echo BLIT-FAILED; exit 0; fi; ";
    }
    return {"/bin/sh", "-c", s};
}

ThrowawayImages throwaway_images_read(std::string_view out) {
    ThrowawayImages t;
    std::string last;
    while (!out.empty()) {
        const std::string_view l = next_line(&out);
        if (l.empty()) continue;
        if (l.starts_with("BLIT-ENGINE ")) {
            t.engine = std::string(l.substr(12));
        } else if (l == "BLIT-FAILED") {
            t.why = last.empty() ? t.engine + " could not list its images" : last;
            t.images.clear();
        } else {
            last = std::string(l);
            // (An image with no name, "<none>:<none>", cannot be asked for by it.)
            if (l.find('<') == std::string_view::npos && l.find(' ') == std::string_view::npos) t.images.emplace_back(l);
        }
    }
    return t;
}

std::vector<std::string> throwaway_script(const std::string& engine, const std::string& image, const std::string& name) {
    const std::string e = container_engine_word(engine);
    // (The hangup of a terminal blit was started from, or Ctrl-C there, is
    // not this one's end: only its input's is. As root, to install what the
    // problem needs, and with the image's own entry point left out.)
    return {"/bin/sh", "-c",
            "trap '' HUP INT TERM PIPE; image=$1; name=$2; had=1; "
            "if ! " + e + " image inspect \"$image\" </dev/null >/dev/null 2>&1; then "
            "had=; echo BLIT-FETCH; err=$(" + e + " pull \"$image\" </dev/null 2>&1 >/dev/null) || { echo BLIT-FAILED; printf '%s\\n' \"$err\"; exit 1; }; fi; "
            "exec 3>&1; "
            "err=$(" + e + " run -i --rm --name \"$name\" --label blit.throwaway=1 -u 0 -w " + sh_word(throwaway_folder()) +
            " --entrypoint /bin/sh \"$image\" -c 'echo BLIT-UP; exec cat >/dev/null' 2>&1 >&3) || { echo BLIT-FAILED; printf '%s\\n' \"$err\"; }; "
            "[ -n \"$had\" ] || " + e + " rmi \"$image\" </dev/null >/dev/null 2>&1",
            "sh", image, name};
}

std::string throwaway_files(bool git, std::string_view listed, bool git_folder, bool (*there)(const std::string& path), const std::string& root) {
    using namespace std::string_literals;
    if (!git) return ".\0"s;
    std::string out;
    while (!listed.empty()) {
        const size_t end = listed.find('\0');
        const std::string name(listed.substr(0, end));
        listed.remove_prefix(end == std::string_view::npos ? listed.size() : end + 1);
        if (!name.empty() && there(root + "/" + name)) out += name + '\0';  // (one deleted, and still tracked, is not)
    }
    if (git_folder) out += ".git\0"s;
    return out;
}

std::vector<std::string> throwaway_copy(const std::string& engine, const std::string& name) {
    // (Owned by root there, whose the container's programs are: git would not
    // otherwise work in the copy. GNU tar and bsdtar say it differently.)
    return {"/bin/sh", "-c",
            "COPYFILE_DISABLE=1; export COPYFILE_DISABLE; "
            "case \"$(tar --version 2>/dev/null)\" in *GNU*) o='--owner=0 --group=0';; *) o='--uid 0 --gid 0';; esac; "
            "{ tar $o --null -cf - -T - || echo \"tar could not read every file\" >&2; } | " + container_engine_word(engine) + " cp - \"$1\":" + sh_word(throwaway_folder()),
            "sh", name};
}

std::string throwaway_why(std::string_view said) {
    std::string last;
    while (!said.empty()) {
        std::string_view l = next_line(&said);
        // (docker's "See 'docker run --help'", after what went wrong)
        if (l.empty() || l.starts_with("See '") || l.starts_with("Run '")) continue;
        last = std::string(l);
    }
    return last.empty() ? std::string("it failed") : last;
}

}  // namespace blit
