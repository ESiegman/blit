// GitHub Actions workflows (ghactions.hpp): a workflow's jobs read from its
// YAML (their names and runners, a step's name: not taken for the job's),
// which runners act can run, and the commands.
#include <cstdio>
#include <string>

#include "ghactions.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const char* yaml =
        "name: CI\n"
        "on: [push]\n"
        "env:\n"
        "  X: 1\n"
        "jobs:\n"
        "  # the build\n"
        "  build:\n"
        "    runs-on: ubuntu-latest\n"
        "    steps:\n"
        "      - name: Check out\n"
        "        uses: actions/checkout@v4\n"
        "      - run: make\n"
        "    name: \"Build it\"  # (after its steps)\n"
        "\n"
        "  test-mac:\n"
        "    name: Test (macOS)\n"
        "    runs-on: macos-15\n"
        "    needs: build\n"
        "  'matrix':\n"
        "    strategy:\n"
        "      matrix:\n"
        "        os: [ubuntu-24.04]\n"
        "    runs-on: ${{ matrix.os }}\n"
        "concurrency: ci\n";
    std::string got;
    for (const WorkflowJob& j : workflow_jobs(yaml)) got += j.id + "@" + std::to_string(j.line) + " name=" + j.name + " on=" + j.runs_on + "; ";
    check("the jobs", got, "build@7 name=Build it on=ubuntu-latest; test-mac@15 name=Test (macOS) on=macos-15; matrix@19 name= on=${{ matrix.os }}; ");
    check("no jobs", std::to_string(workflow_jobs("on: push\nname: x\n").size()), "0");
    check("four spaces in", std::to_string(workflow_jobs("jobs:\n    a:\n        runs-on: ubuntu-22.04\n    b:\n        runs-on: windows-latest\n").size()), "2");
    check("act: ubuntu", act_can_run("ubuntu-latest") ? "yes" : "no", "yes");
    check("act: a matrix", act_can_run("${{ matrix.os }}") ? "yes" : "no", "yes");
    check("act: macOS", act_can_run("macos-15") ? "yes" : "no", "no");
    check("act: Windows", act_can_run("Windows-2022") ? "yes" : "no", "no");
    check("actionlint's format", actionlint_command(), "actionlint -no-color -format '{{range $err := .}}{{$err.Filepath}}:{{$err.Line}}:{{$err.Column}}: error: {{$err.Message}} [{{$err.Kind}}]\\n{{end}}'");
    const std::string act = act_command(".github/workflows/tests.yml", "it's");
    check("act's command", act.substr(act.find("then ")),
          "then act -W '.github/workflows/tests.yml' -j 'it'\\''s'; else act -W '.github/workflows/tests.yml' -j 'it'\\''s' -P ubuntu-latest=catthehacker/ubuntu:act-latest -P "
          "ubuntu-24.04=catthehacker/ubuntu:act-24.04 -P ubuntu-22.04=catthehacker/ubuntu:act-22.04; fi");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("ghactions: all passed\n");
    return failed ? 1 : 0;
}
