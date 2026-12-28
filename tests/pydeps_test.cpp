// A Python project's dependencies read (pydeps.hpp): the pins of uv.lock,
// poetry.lock and a requirements file, names as pip compares them, the
// distribution a module is installed as.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "pydeps.hpp"
#include "scratch.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string flat(const std::map<std::string, std::string>& m) {
    std::string out;
    for (const auto& [k, v] : m) out += k + "=" + v + " ";
    return out;
}

int main() {
    check("normal", normal_name("Zope.Interface_x"), "zope-interface-x");
    check("uv.lock", flat(lock_pins("version = 1\n\n[[package]]\nname = \"Requests\"\nversion = \"2.32.3\"\nsource = { registry = \"x\" }\n\n"
                                    "[[package]]\nname = \"typing_extensions\"\nversion = \"4.12.2\"\r\n",
                                    true)),
          "requests=2.32.3 typing-extensions=4.12.2 ");
    check("requirements", flat(lock_pins("# pinned\nnumpy==2.1.0  # the arrays\nrequests[socks]==2.32.3 ; python_version>'3'\n-e .\nflask>=3\n", false)),
          "numpy=2.1.0 requests=2.32.3 ");
    check("a module's distribution", distribution_of("sklearn.linear_model"), "scikit-learn");
    check("its own name", distribution_of("my_pkg.sub"), "my-pkg");
    check("a package of a namespace", distribution_of("google.protobuf.message"), "protobuf");
    check("another of it", distribution_of("google.cloud.storage"), "google-cloud-storage");
    check("a namespace alone: not known", distribution_of("google.maps"), "");
    check("a name imported from a module", distribution_of("requests.get"), "requests");
    // What removes a package, and installs what is locked, run by sh in a
    // project of each kind with stand-ins that say what they were asked.
    std::string at = scratch_name("blit-pydeps-XXXXXX");
    if (!::mkdtemp(at.data())) return std::printf("no temporary folder\n"), 1;
    const auto sh = [&](const std::string& cmd) {
        std::string out;
        if (FILE* p = ::popen(("cd " + at + "/w && PATH=" + at + "/bin:/usr/bin:/bin; ( " + cmd + " ) 2>/dev/null; echo \"= $?\"").c_str(), "r")) {
            char buf[512];
            while (const size_t n = std::fread(buf, 1, sizeof buf, p)) out.append(buf, n);
            ::pclose(p);
        }
        for (char& c : out)
            if (c == '\n') c = ' ';
        return out;
    };
    const auto kind = [&](const std::string& files) { sh("cd .. ; mkdir -p w; cd w && rm -f *; " + files); };
    ::mkdir((at + "/w").c_str(), 0700);
    sh("mkdir ../bin; for t in uv poetry pixi; do printf '#!/bin/sh\\necho %s \"$*\"\\ncase \"$*\" in \"remove dev\"|*nobody) exit 2;; esac\\n' $t > ../bin/$t; chmod +x ../bin/$t; done; "
       "printf '#!/bin/sh\\n[ \"$3\" = --version ] || echo py \"$*\"\\n' > ../bin/py; printf '#!/bin/sh\\nexit 1\\n' > ../bin/nopip; chmod +x ../bin/*");
    using enum PyPackageOf;
    kind("echo x > uv.lock");
    check("uv", sh(py_remove_sh("rich", kLocked, "py", "/e/python")), "uv remove rich = 0 ");
    check("uv, a development dependency", sh(py_remove_sh("dev", kLocked, "py", "/e/python")), "uv remove dev uv remove --dev dev = 0 ");
    check("uv, what no list has", sh(py_remove_sh("nobody", kLocked, "py", "/e/python")), "uv remove nobody uv remove --dev nobody = 2 ");
    check("uv, not locked: out of the environment", sh(py_remove_sh("rich", kExtra, "nopip", "/e/python")), "uv pip uninstall rich --python /e/python = 0 ");
    check("with pip", sh(py_remove_sh("rich", kExtra, "py", "/e/python")), "py -m pip uninstall -y rich = 0 ");
    check("uv, no lock yet", (kind("echo '[tool.uv]' > pyproject.toml"), sh(py_remove_sh("nobody", kNoLock, "py", "/e/python"))), "uv remove nobody uv remove --dev nobody py -m pip uninstall -y nobody = 0 ");
    kind("echo x > uv.lock");
    check("uv's lock", sh(py_locked_sh("py", "/e/python")), "uv sync --frozen --inexact = 0 ");
    kind("echo x > poetry.lock");
    check("poetry", sh(py_remove_sh("rich", kLocked, "py", "/e/python")), "poetry remove rich = 0 ");
    check("poetry's lock", sh(py_locked_sh("py", "/e/python")), "poetry install = 0 ");
    kind("echo '[tool.pixi.project]' > pyproject.toml; echo x > pixi.lock");
    check("pixi", sh(py_remove_sh("rich", kNoLock, "py", "/e/python")), "pixi remove --pypi rich = 0 ");
    check("pixi's lock", sh(py_locked_sh("py", "/e/python")), "pixi install --frozen = 0 ");
    kind("echo x > requirements.txt");
    check("requirements", sh(py_remove_sh("rich", kLocked, "py", "/e/python")), "py -m pip uninstall -y rich = 0 ");
    check("requirements installed", sh(py_locked_sh("py", "/e/python")), "py -m pip install -r requirements.txt = 0 ");
    check("by uv, with no pip", sh(py_locked_sh("nopip", "/e/python")), "uv pip install -r requirements.txt --python /e/python = 0 ");
    kind("echo x > pylock.toml");
    check("pylock", sh(py_locked_sh("py", "/e/python")), "uv pip install --python /e/python -r pylock.toml = 0 ");
    kind("true");
    check("none", sh(py_locked_sh("py", "/e/python")), "= 66 ");
    check("a name is a word", sh(py_remove_sh("a; echo b", kExtra, "py", "/e/python")), "py -m pip uninstall -y a; echo b = 0 ");
    sh("cd / && rm -r " + at + "/w " + at + "/bin && rmdir " + at);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("pydeps: all passed\n");
    return failed ? 1 : 0;
}
