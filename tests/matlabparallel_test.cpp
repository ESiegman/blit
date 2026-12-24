// MATLAB's parallel pool and batch jobs (matlabparallel.hpp): its answers
// read for this machine's profile and a cluster's (tests/matlab/parallel),
// the workers' load on Linux and by ps, the tab's page, where a task failed,
// and what a file is when it is sent.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>

#include "matlabparallel.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// A page's lines from `from` on, as they are.
static std::string from_line(const std::string& text, const char* from) {
    const size_t at = text.find(from);
    return at == std::string::npos ? "(none)" : text.substr(at);
}

static std::string place(const std::vector<MlFrame>& at) {
    std::string s;
    for (const MlFrame& f : at) s += (s.empty() ? "" : " ") + f.file + ":" + std::to_string(f.line);
    return s;
}

static std::string kind(const char* path, const char* source) {
    const MlRunFile f = matlab_file_read(path, source);
    return std::string(f.kind == MlRunFile::kScript ? "script " : f.kind == MlRunFile::kClass ? "class " : "function ") + f.name + " in " + f.folder + " gives " + std::to_string(f.outputs);
}

int main(int, char** argv) {
    ::setenv("TZ", "UTC", 1);
    ::tzset();
    const std::string dir = argv[1];
    constexpr i64 kNow = 1798106400 + 3600;

    // This machine's profile: no pool, then one at work and the running job over.
    MlParallel a, b;
    check("read", std::to_string(matlab_parallel_read(file(dir + "/local.json"), {}, &a)), "1");
    check("not to be told again", matlab_parallel_known(a), "2,1");
    check("the page: no pool, the newest job first, a failed task's line", from_line(matlab_jobs_page(a, "", false, kNow).text, "Pool"),
          "Pool   none running\n"
          "\n"
          "Batch jobs   Processes, MATLAB's default profile, on MATLAB's own machine (they end with MATLAB)\n"
          "  3  stats  running   10:50  9:58\n"
          "  2  solve  failed    10:01  0:02\n"
          "      task 1  solve.m:3  Index exceeds the number of array elements. Index must not exceed 3.\n"
          "  1  sweep  finished  10:00  1:07\n");
    check("read, later", std::to_string(matlab_parallel_read(file(dir + "/local-ended.json"), a, &b)), "1");
    const std::vector<MlJob> ended = matlab_jobs_ended(a, b);
    check("what ended since", std::to_string(ended.size()) + " " + std::to_string(ended.at(0).id) + (ended[0].went_wrong() ? " failed" : ""), "1 3 failed");
    check("known by their numbers: as they were", b.job(2)->failures.at(0).stack.at(0).name, "inner");
    MlParallel lost;
    matlab_parallel_read(file(dir + "/local-ended.json"), {}, &lost);
    check("a number never told of: left out", std::to_string(lost.jobs.size()), "1");

    // The workers' load: twice Linux's /proc, a second apart (100 ticks a second, pages of 4096).
    const std::string one = "units 100 4096\n4101 (MATLAB (x) y) R 1 1 1 0 -1 4 0 0 0 0 1000 200 0 0 20 0 9 0 5 9 25600 1 1\n4102 (MATLAB) S 1 1 1 0 -1 4 0 0 0 0 50 0 0 0 20 0 9 0 5 9 12800 1 1\n";
    const std::string two = "units 100 4096\n4101 (MATLAB (x) y) R 1 1 1 0 -1 4 0 0 0 0 1090 209 0 0 20 0 9 0 5 9 51200 1 1\n4102 (MATLAB) S 1 1 1 0 -1 4 0 0 0 0 51 0 0 0 20 0 9 0 5 9 12800 1 1\n";
    worker_use_take(&b.pool.list, {}, worker_use_read(one), 0);
    check("once: only what it holds", std::to_string(b.pool.list[0].cpu < 0) + " " + std::to_string(b.pool.list[0].rss_kb), "1 102400");
    worker_use_take(&b.pool.list, worker_use_read(one), worker_use_read(two), 1);
    check("the pool at work", from_line(matlab_jobs_page(b, "", false, kNow).text, "Pool").substr(0, 290),
          "Pool   Processes, 2 workers, working, stops after 30 minutes without work\n"
          "  1   bench  4101      99%    200 MB  working on a call below\n"
          "  2   bench  4102       1%     50 MB  idle\n"
          "  parfeval  simulate  running for 1:40\n"
          "  parfeval  @(k)simulate(k)  waiting for a worker\n"
          "  and 11 more waiting\n");
    const std::string busy = matlab_jobs_page(b, "sweep(100)", false, kNow).text;
    check("a parfor in the command window", std::to_string(busy.find("MATLAB is running sweep(100): what is below is from before it\n") != std::string::npos) + std::to_string(busy.find("MB  working on sweep(100)\n") != std::string::npos), "11");
    MlParallel before = b;
    before.pool.busy = 0;
    check("its workers at work since MATLAB answered", std::to_string(matlab_jobs_page(before, "sweep(100)", false, kNow).text.find("2 workers, working,") != std::string::npos), "1");
    const std::map<i64, MlUsed> mac = worker_use_read("  812 1:02.50 204800\n 813 2-01:00:01 1024\n");
    check("ps's times", std::to_string(mac.at(812).cpu_s).substr(0, 4) + " " + std::to_string(static_cast<i64>(mac.at(813).cpu_s)) + " " + std::to_string(mac.at(812).rss_kb), "62.5 176401 204800");
    check("who is asked about", worker_use_script(b.pool.list).substr(0, 14) + std::to_string(worker_use_script(b.pool.list).find("-p 4101,4102;") != std::string::npos), "if [ -r /proc/1");
    check("nobody: nothing asked", worker_use_script({}), "");

    // A cluster's.
    MlParallel c;
    check("a cluster's, read", std::to_string(matlab_parallel_read(file(dir + "/cluster.json"), b, &c)), "1");
    check("another profile's jobs have not ended", std::to_string(matlab_jobs_ended(b, c).size()), "0");
    const MlJobsPage page = matlab_jobs_page(c, "", false, kNow);
    const std::string text = from_line(page.text, "Pool");
    check("its pool and jobs", text.substr(0, text.find("      task 3 ")),
          "Pool   Lab cluster, 64 workers, idle\n"
          "  1   node017  90311   idle\n"
          "  2   node018  7120    idle\n"
          "\n"
          "Batch jobs   Lab cluster\n"
          "  44              failed                                           10:58          -\n"
          "  43  sweep       queued   0 of 5 tasks done                       10:58          -\n"
          "  42  Job42       running  3 of 8 tasks done, 1 failed, 4 running  09:58          1:01:01\n"
          "      task 2  Out of memory.\n"
          "  41  montecarlo  failed   40 of 40 tasks done, 22 failed          Dec 23, 10:06  1:40:00\n"
          "      task 1  helper.m:2  Undefined function 'cost' for input arguments of type 'double'.\n"
          "      task 2  helper.m:4  Invalid expression.\n");
    check("the many that failed, cut", std::to_string(text.find("      and 2 more failed\n  and 7 older\n") != std::string::npos), "1");
    size_t tasks = 0;
    for (const MlJobsPage::Row& r : page.rows) tasks += r.kind == MlJobsPage::Row::kTask;
    check("a row a line; the failed tasks'", std::to_string(static_cast<size_t>(std::count(page.text.begin(), page.text.end(), '\n')) == page.rows.size()) + " " + std::to_string(tasks), "1 21");

    // Where a task failed: its own file, MATLAB's left out.
    const std::vector<MlTask>& f = c.job(41)->failures;
    check("on the cluster", place(matlab_task_places(f[0], c.root)), "/scratch/lab/Job41/Task1/attached/tp1a2b/+pkg/helper.m:2");
    check("a file that is no code", place(matlab_task_places(f[1], c.root)), "/scratch/lab/Job41/Task2/attached/tp1a2b/+pkg/helper.m:4");
    check("this machine's", place(matlab_task_places(a.job(2)->failures[0], a.root)), "@P@/solve.m:3 @P@/solve.m:2");
    MlTask win;
    win.stack = {{"solve", "C:\\Users\\lab\\solve.m", 7}};
    check("a Windows worker's", place(matlab_task_places(win, "")), "C:/Users/lab/solve.m:7");
    check("the project's file it is", matlab_place_pick(f[0].stack[0].file, {"/p/helper.m", "/p/old/+pkg/helper.m", "/p/+pkg/helper.m"}), "/p/+pkg/helper.m");
    check("none", matlab_place_pick("/x/a.m", {}), "");

    // No toolbox, no license, no cluster.
    MlParallel none;
    matlab_parallel_read(R"({"missing":"Parallel Computing Toolbox","unlicensed":false,"jobs":[]})", {}, &none);
    check("no toolbox: named", from_line(matlab_jobs_page(none, "", false, kNow).text, "Pools"),
          "Pools and batch jobs take Parallel Computing Toolbox, which this MATLAB does not have\n\"Install a MATLAB toolbox\xE2\x80\xA6\" (\\ m I) adds it\n");
    none.unlicensed = true;
    check("no license", from_line(matlab_jobs_page(none, "", false, kNow).text, "This"), "This MATLAB's license has no Parallel Computing Toolbox, which pools and batch jobs take\n");
    matlab_parallel_read(R"({"profile":"Lab cluster","profiles":"Lab cluster","jobs":[],"pool":[],"error":"Could not contact the job manager.\nMore"})", {}, &none);
    check("one that does not answer", from_line(matlab_jobs_page(none, "", false, kNow).text, "Batch"), "Batch jobs   Lab cluster\n  Could not contact the job manager.\n");
    check("a list of one", none.profiles.at(0), "Lab cluster");
    check("no answer", std::to_string(matlab_parallel_read("", {}, &none)), "0");
    check("asked, not heard", from_line(matlab_jobs_page({}, "", true, kNow).text, "Asking"), "Asking MATLAB\xE2\x80\xA6\n");

    // A file sent.
    check("a script with a function of its own", kind("/p/sweep.m", "%{\nfunction x\n%}\n% Sweeps.\nx = f(2);\nfunction y = f(x)\ny = x;\nend\n"), "script sweep in /p gives 0");
    check("a function", kind("/p/solve.m", "\nfunction [a, ~, b] = solve(x, y) % = (\n"), "function solve in /p gives 3");
    check("one output, over two lines", kind("/p/solve.m", "function y = ...\n  solve(x)\n"), "function solve in /p gives 1");
    check("none", kind("/p/go.m", "function go(n)\nx = 1;\n"), "function go in /p gives 0");
    check("a package's", kind("/p/+lab/+dsp/fir.m", "function varargout = fir\n"), "function lab.dsp.fir in /p gives 0");
    check("a class", kind("/p/Box.m", "classdef Box < handle\n"), "class Box in /p gives 0");

    if (!failed) std::printf("ok\n");
    return failed != 0;
}
