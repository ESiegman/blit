// SystemVerilog verification aids, knowing no window: simulation
// configurations and their commands (svconfig.hpp), regression files, jobs,
// verdicts, failure causes and runs compared (svregress.hpp), simulation
// logs and assertions (svlog.hpp), functional coverage reports (svcov.hpp),
// UVM's classes, factory, config_db and TLM, and constraints (svuvm.hpp),
// register maps (svreg.hpp), and an X traced back (svxtrace.hpp).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "hdlexpr.hpp"
#include "svconfig.hpp"
#include "xsimrun.hpp"
#include "svcov.hpp"
#include "svlog.hpp"
#include "svreg.hpp"
#include "svregress.hpp"
#include "svuvm.hpp"
#include "svxtrace.hpp"
#include "yaml.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }

static std::string join(const std::vector<std::string>& v, const char* sep = ",") {
    std::string o;
    for (const std::string& s : v) o += (o.empty() ? "" : sep) + s;
    return o;
}

static void configs() {
    SimConfigs c;
    std::string why;
    check("sim.json read", sim_configs_read(R"({"active": "q", "submit": "bsub -I {cmd}", "configs": [
        {"name": "v", "simulator": "verilator", "filelists": ["rtl.f"], "top": "tb"},
        {"name": "q", "simulator": "vsim", "filelists": ["rtl.f", "tb/tb.f"], "defines": ["SIM"], "plusargs": ["+V=1"], "options": ["-timescale=1ns/1ps"]}]})",
                                           &c, &why),
          true);
    check("its configs", static_cast<long long>(c.configs.size()), 2);
    check("vsim is questa", c.configs[1].tool, "questa");
    check("the active one", sim_config_find(c)->name, "q");
    check("named", sim_config_find(c, "v")->tool, "verilator");
    check("waves, unless said", c.configs[1].waves, true);
    check("\"waves\": false read", sim_configs_read(R"({"configs": [{"name": "q", "simulator": "questa", "waves": false}]})", &c, &why) && !c.configs[0].waves, true);
    check("and written back", sim_configs_text(c).find("\"waves\": false") != std::string::npos, true);
    check("a bad simulator", sim_configs_read(R"({"configs": [{"name": "x", "simulator": "spice"}]})", &c, &why), false);
    check("why", why.substr(0, 3), "x: ");
    // What of the project's own a run runs, as the box that asks to trust the folder shows it.
    check("what a run runs", sim_configs_read(R"({"submit": "bsub -I {cmd}", "configs": [
        {"name": "a", "simulator": "verilator", "top": "tb", "bin": "/opt/v", "options": ["-CFLAGS", "-O3 -g"], "run_options": ["+x"], "plusargs": ["+V=1"], "prepare": "make -C fw", "images": [{"elf": "fw.elf", "to": "fw.hex"}]},
        {"name": "b", "command": "make sim"}]})", &c, &why), true);
    check("its simulator", sim_config_runs(c.configs[0]), "make -C fw\nfw.elf, made into fw.hex\n/opt/v/verilator -CFLAGS '-O3 -g', on tb\nits run given +x +V=1");
    check("its own command, and the farm's", sim_config_runs(c.configs[1], c.submit), "make sim\neach job handed to: bsub -I {cmd}");
    // A name names the folder its build goes in: no path, nor the folder's own or its parent's.
    for (const char* name : {"a/b", "/a", "..", "."})
        check((std::string("a configuration named ") + name + ": refused").c_str(), sim_configs_read("{\"configs\": [{\"name\": \"" + std::string(name) + "\", \"simulator\": \"icarus\"}]}", &c, &why), false);
    check("one with dots in its name: taken", sim_configs_read(R"({"configs": [{"name": "uart_0.1..sim", "simulator": "icarus"}]})", &c, &why), true);

    // Two lists put together, with $VAR, nested -f, +incdir+ and the config's own defines after.
    std::map<std::string, std::string> files = {
        {"/p/rtl.f", "+incdir+$INC\n+define+WIDTH=8\nrtl/a.sv\n-f sub.f\n"},
        {"/p/sub.f", "rtl/b.sv\n-y lib -v lib/c.v +libext+.v\n"},
        {"/p/tb/tb.f", "-F more.f\ntb/tb.sv\nrtl/a.sv\n"},
        {"/p/tb/more.f", "pkg.sv\n"},
    };
    FileListIo io;
    io.read = [&](const std::string& p, std::string* t) {
        if (!files.contains(p)) return false;
        *t = files[p];
        return true;
    };
    io.exists = [](const std::string&, bool) { return true; };
    io.env = [](const std::string& n) { return n == "INC" ? std::string("inc") : std::string(); };
    SimConfigs two;
    sim_configs_read(R"({"configs": [{"name": "q", "simulator": "questa", "filelists": ["rtl.f", "tb/tb.f"], "defines": ["SIM"], "incdirs": ["tb/inc"], "top": "tb"}]})", &two, &why);
    const FileList fl = sim_config_list(two.configs[0], "/p", io);
    check("files, each once", join(fl.files), "/p/rtl/a.sv,/p/rtl/b.sv,/p/tb/pkg.sv,/p/tb/tb.sv");
    check("incdirs", join(fl.incdirs), "/p/inc,/p/tb/inc");
    check("defines", join(fl.defines), "WIDTH=8,SIM");
    check("top", fl.top, "tb");
    check("flat", sim_flat_list(fl), "+incdir+/p/inc\n+incdir+/p/tb/inc\n+define+WIDTH=8\n+define+SIM\n-y /p/lib\n-v /p/lib/c.v\n+libext+.v\n/p/rtl/a.sv\n/p/rtl/b.sv\n/p/tb/pkg.sv\n/p/tb/tb.sv\n");

    // Each simulator's seed and commands.
    check("questa's seed", join(sim_seed_args("questa", "7"), " "), "-sv_seed 7");
    check("xcelium's seed", join(sim_seed_args("xcelium", "7"), " "), "-svseed 7");
    check("vcs's seed", join(sim_seed_args("vcs", "7"), " "), "+ntb_random_seed=7");
    check("verilator's seed", join(sim_seed_args("verilator", "7"), " "), "+verilator+seed+7");
    SimConfig v = two.configs[0];
    v.tool = "verilator";
    SimRun run{"smoke", "7", {"+X=1"}};
    check("verilator compile", sim_compile_command(v, fl, "/b/f.f", "/b"), "verilator --binary -Wno-fatal --top-module tb --Mdir /b/obj_dir -f /b/f.f");
    {
        SimConfig any = v;
        any.top.clear();
        check("verilator, no top named: its program is", sim_compile_command(any, fl, "/b/f.f", "/b") + " then " + sim_run_command(any, "/b/f.f", "/b", run),
              "verilator --binary -Wno-fatal --prefix Vtop --Mdir /b/obj_dir -f /b/f.f then /b/obj_dir/Vtop +verilator+seed+7 +X=1 +UVM_TESTNAME=smoke");
    }
    check("a run by itself: built, run, its output and its status kept", sim_logged_run(v, "make it", "/b/f.f", "/b", run),
          "mkdir -p /b && { { make it; } && /b/obj_dir/Vtb +verilator+seed+7 +X=1 +UVM_TESTNAME=smoke; echo $? > /b/last.status; } 2>&1 | tee /b/last.log; exit $(cat /b/last.status)");
    {
        SimRun job = run;
        job.job = "/b/last one";
        const std::string line = sim_logged_run(v, "", "/b/f.f", "/b", job);
        check("a job's: its folder emptied, nothing to build", line.substr(0, line.find("/b/obj_dir")), "rm -rf '/b/last one'; mkdir -p '/b/last one' && { ");
    }
    check("verilator run", sim_run_command(v, "/b/f.f", "/b", run), "/b/obj_dir/Vtb +verilator+seed+7 +X=1 +UVM_TESTNAME=smoke");
    v.tool = "questa";
    check("questa run: every signal into a VCD, the design kept by +acc", sim_run_command(v, "/b/f.f", "/b", run),
          "vsim -c -lib /b/work tb -voptargs=+acc -do 'vcd file {/b/waves.vcd}; vcd add -r /*; run -all; vcd flush; quit -f' -sv_seed 7 +X=1 +UVM_TESTNAME=smoke");
    check("questa's waves file", sim_waves_file(v, "/b"), "/b/waves.vcd");
    v.run_options = {"-voptargs=+acc=npr"};
    check("questa run: its own -voptargs kept, none added", sim_run_command(v, "/b/f.f", "/b", run),
          "vsim -c -lib /b/work tb -do 'vcd file {/b/waves.vcd}; vcd add -r /*; run -all; vcd flush; quit -f' -sv_seed 7 +X=1 +UVM_TESTNAME=smoke -voptargs=+acc=npr");
    v.run_options.clear();
    v.waves = false;
    check("questa run without waves", sim_run_command(v, "/b/f.f", "/b", run), "vsim -c -lib /b/work tb -do 'run -all; quit -f' -sv_seed 7 +X=1 +UVM_TESTNAME=smoke");
    check("no waves file then", sim_waves_file(v, "/b"), "");
    v.waves = true;
    v.tool = "xsim";
    check("xsim compile: elaborated with -debug typical", sim_compile_command(v, fl, "/b/f.f", "/b"),
          "cd /b && xvlog -sv -i /p/inc -i /p/tb/inc -d WIDTH=8 -d SIM -f /b/f.f && " + xsim_amd() + " && xelab tb $amd -debug typical -s blit_snapshot");
    v.options = {"-L", "uvm"};
    check("xsim compile: a library given to both", sim_compile_command(v, fl, "/b/f.f", "/b"),
          "cd /b && xvlog -sv -L uvm -i /p/inc -i /p/tb/inc -d WIDTH=8 -d SIM -f /b/f.f && " + xsim_amd() + " && xelab tb -L uvm $amd -debug typical -s blit_snapshot");
    v.options = {"/v/glbl.v"};
    check("xsim compile: the project's own glbl left alone", sim_compile_command(v, fl, "/b/f.f", "/b").find("amd") == std::string::npos ? "yes" : "no", "yes");
    v.options.clear();
    check("xsim run: a Tcl script logs every signal into a VCD", sim_run_command(v, "/b/f.f", "/b", run),
          "cd /b && printf 'open_vcd %s\\nif {[catch {log_vcd /%s/*}]} {log_vcd /*}\\nrun -all\\nclose_vcd\\nquit\\n' waves.vcd tb > blit_waves.tcl && xsim blit_snapshot -tclbatch blit_waves.tcl -sv_seed 7 -testplusarg X=1 -testplusarg UVM_TESTNAME=smoke");
    v.waves = false;
    check("xsim run without waves", sim_run_command(v, "/b/f.f", "/b", run), "cd /b && xsim blit_snapshot -R -sv_seed 7 -testplusarg X=1 -testplusarg UVM_TESTNAME=smoke");
    v.waves = true;
    v.tool = "ghdl";
    check("ghdl compile: the list's VHDL analysed as 2008 into the run's folder, the top made", sim_compile_command(v, fl, "/b/f.f", "/b"),
          "ghdl -i --std=08 --workdir=/b $(grep -iE '\\.(vhd|vhdl)$' /b/f.f) && ghdl -m --std=08 --workdir=/b tb");
    check("ghdl run: its waves an FST", sim_run_command(v, "/b/f.f", "/b", run), "ghdl -r --std=08 --workdir=/b tb --fst=/b/waves.fst");
    v.tool = "nvc";
    check("nvc compile", sim_compile_command(v, fl, "/b/f.f", "/b"), "nvc --std=2008 --work=work:/b/work -a $(grep -iE '\\.(vhd|vhdl)$' /b/f.f) -e tb");
    check("nvc run", sim_run_command(v, "/b/f.f", "/b", run), "nvc --std=2008 --work=work:/b/work -r tb --format=fst --wave=/b/waves.fst");
    check("nvc's waves file", sim_waves_file(v, "/b"), "/b/waves.fst");
    // A regression's job: its folder, and how often each assertion was triggered counted there.
    SimRun job = run;
    job.job = "/r/s.7", job.count = true;
    const SimConfig before = v;
    v.tool = "verilator", v.waves = false;
    check("verilator counts", sim_run_command(v, "/b/f.f", "/b", job), "/b/obj_dir/Vtb +verilator+seed+7 +X=1 +UVM_TESTNAME=smoke +verilator+error+limit+1000 +verilator+coverage+file+/r/s.7/coverage.dat");
    job.count = false, v.options = {"--coverage"};
    check("compiled with coverage: each job's in its own folder", sim_run_command(v, "/b/f.f", "/b", job), "/b/obj_dir/Vtb +verilator+seed+7 +X=1 +UVM_TESTNAME=smoke +verilator+error+limit+1000 +verilator+coverage+file+/r/s.7/coverage.dat");
    check("not a run that is no job of a regression's", sim_run_command(v, "/b/f.f", "/b", run).find("coverage+file") == std::string::npos, true);
    v.run_options = {"+verilator+coverage+file+{job}/mine.dat"};
    check("its own place for it kept", sim_run_command(v, "/b/f.f", "/b", job), "/b/obj_dir/Vtb +verilator+seed+7 +X=1 +UVM_TESTNAME=smoke +verilator+coverage+file+/r/s.7/mine.dat +verilator+error+limit+1000");
    job.count = true, v.options.clear(), v.run_options.clear();
    check("what counts is compiled in", join(sim_count_options("verilator")) + "|" + join(sim_count_options("vcs"), " ") + "|" + join(sim_count_options("icarus")), "--coverage-user|-assert enable_diag|");
    check("its preprocessor first", sim_preprocess_command(v, "/b/f.f", "/b/pp.sv"), "verilator -E -Wno-fatal -f /b/f.f > /b/pp.sv");
    FileList mixed = fl;
    mixed.files = {"/p/a.sv", "/p/b.v", "/p/dpi.cpp"};
    const std::string counted = sim_counted_list(mixed, "/b/counted.sv");
    check("the sources left out", counted.find("/p/a.sv") == std::string::npos && counted.find("/p/b.v") == std::string::npos && counted.find("/p/dpi.cpp\n/b/counted.sv") != std::string::npos ? "ok" : counted, "ok");
    v.tool = "questa";
    check("questa counts: no preprocessor", sim_preprocess_command(v, "/b/f.f", "/b/pp.sv"), "");
    check("questa counts: its report as it ends", sim_run_command(v, "/b/f.f", "/b", job),
          "vsim -c -lib /b/work tb -do 'run -all; catch {coverage report -assert -directive -details -output {/r/s.7/assertions.txt}}; quit -f' -sv_seed 7 +X=1 +UVM_TESTNAME=smoke -assertcover -onfinish stop");
    v.run_options = {"-coverage"}, job.count = false;
    check("questa's coverage kept in the job's folder", sim_run_command(v, "/b/f.f", "/b", job),
          "vsim -c -lib /b/work tb -do 'run -all; catch {coverage save {/r/s.7/cov.ucdb}}; quit -f' -sv_seed 7 +X=1 +UVM_TESTNAME=smoke -coverage -onfinish stop");
    v.run_options = {}, job.count = true;
    v.tool = "vcs";
    check("vcs counts", sim_run_command(v, "/b/f.f", "/b", job), "/b/simv +ntb_random_seed=7 +X=1 +UVM_TESTNAME=smoke -assert summary+filter");
    v.tool = "xcelium";
    check("xcelium counts", sim_run_command(v, "/b/f.f", "/b", job), "xrun -R -xmlibdirpath /b -svseed 7 +X=1 +UVM_TESTNAME=smoke -input @run -input '@assertion -summary' -input @exit");
    v.tool = "ghdl", v.options = {"-P/libs", "-frelaxed", "-Wno-hide"}, v.run_options = {"-gSEED={seed}", "-gOUT={job}/"};
    check("ghdl counts: its libraries, a generic with the seed", sim_run_command(v, "/b/f.f", "/b", job), "ghdl -r --std=08 --workdir=/b -P/libs -frelaxed tb --psl-report=/r/s.7/psl.json -gSEED=7 -gOUT=/r/s.7/");
    v = before;
    v.command = "make sim TEST={test} SEED={seed} OUT={job}";
    check("a command of its own, given the folder", sim_run_command(v, "", "/b", job), "make sim TEST=smoke SEED=7 OUT=/r/s.7");
    v.command = "make sim TEST={test} SEED={seed} ARGS='{plusargs}'";
    check("a command of its own", sim_run_command(v, "", "/b", run), "make sim TEST=smoke SEED=7 ARGS='+X=1 +UVM_TESTNAME=smoke'");
    v.command.clear();
    v.tool = "vcs";
    v.bin = "/opt/vcs bin";
    check("its own bin", sim_run_command(v, "", "/b", SimRun{}), "(PATH='/opt/vcs bin':\"$PATH\"; export PATH; /b/simv)");
    {
        SimConfigs soc, back;
        std::string why2;
        const std::string text = R"({"configs": [{"name": "soc", "simulator": "icarus", "prepare": "make -C fw # quick", "images": [
            {"elf": "fw/fw.elf", "to": "sim/fw.hex"}, {"elf": "a b.elf", "to": "rom.hex", "width": 64, "base": "0x80000000", "words": 512}, {"elf": "x", "to": "y", "base": 4096}]}]})";
        check("what comes before a run, read", sim_configs_read(text, &soc, &why2) ? sim_prepare_command(soc.configs[0], "/opt/my blit") : why2,
              "sh -c 'make -C fw # quick' && '/opt/my blit' --memory-image fw/fw.elf sim/fw.hex --width 32 && "
              "'/opt/my blit' --memory-image 'a b.elf' rom.hex --width 64 --base 0x80000000 --words 512 && '/opt/my blit' --memory-image x y --width 32 --base 4096");
        check("and written back", sim_configs_read(sim_configs_text(soc), &back, &why2) ? sim_prepare_command(back.configs[0], "/opt/my blit") : why2, sim_prepare_command(soc.configs[0], "/opt/my blit"));
        check("none", sim_prepare_command(SimConfig{}, "blit"), "");
        check("before a compile, and before nothing to compile", sim_prepared("a", "b || c") + " / " + sim_prepared("a", "") + " / " + sim_prepared("", "b"), "a && { b || c; } / a / b");
        check("an image with no file named", sim_configs_read(R"({"configs": [{"name": "s", "simulator": "vcs", "images": [{"elf": "a"}]}]})", &soc, &why2) ? "read" : why2,
              "s: each of its \"images\" is { \"elf\": the program, \"to\": the file the design reads }");
    }
    check("submitted", sim_submit("bsub -I -J {name} {cmd}", "a b", "j1", "/l"), "bsub -I -J j1 sh -c 'a b'");
    check("submitted, no {cmd}", sim_submit("srun", "x", "j", "/l"), "srun sh -c x");
}

static void regress() {
    std::string js, why;
    check("yaml", yaml_json("name: nightly # n\nworkers: 4\nseeds: [1, 2]\ntests:\n  - smoke\n  - name: stress\n    seeds: [7]\n    plusargs: [+BURST=16]\n", &js, &why), true);
    check("as json", js, R"({"name":"nightly","workers":4,"seeds":[1,2],"tests":["smoke",{"name":"stress","seeds":[7],"plusargs":["+BURST=16"]}]})");
    check("a tab", yaml_json("a:\n\t- b\n", &js, &why), false);
    RegressSpec s;
    check("read", regress_read("name: n\nconfigs: [q, v]\nseeds: [1, 2]\ntests:\n  - smoke\n  - name: stress\n    seeds: [7]\n    configs: [q]\n", true, &s, &why), true);
    const std::vector<RegressJob> jobs = regress_jobs(s, "q", 1);
    std::vector<std::string> ids;
    for (const RegressJob& j : jobs) ids.push_back(j.id);
    check("jobs", join(ids), "smoke.1.q,smoke.2.q,smoke.1.v,smoke.2.v,stress.7.q");
    // A test listed twice with other plusargs, and a seed twice: a log each.
    RegressSpec twice;
    regress_read("seeds: [1, 1]\ntests:\n  - name: a\n    plusargs: [+X=1]\n  - name: a\n    plusargs: [+X=2]\n", true, &twice, &why);
    ids.clear();
    for (const RegressJob& j : regress_jobs(twice, "q", 1)) ids.push_back(j.id);
    std::vector<std::string> once = ids;
    std::ranges::sort(once);
    once.erase(std::unique(once.begin(), once.end()), once.end());
    check("jobs alike: an id each", join(ids) + " " + std::to_string(once.size()), "a.1.q,a.1.q.2,a.1.q.3,a.1.q.4 4");
    RegressSpec c;
    regress_read(R"({"count": 3, "tests": ["a"]})", false, &c, &why);
    const auto j1 = regress_jobs(c, "", 5), j2 = regress_jobs(c, "", 5);
    check("made-up seeds, three", static_cast<long long>(j1.size()), 3);
    check("the same for the same base", j1[2].seed, j2[2].seed);

    LogVerdict v = regress_judge("# UVM_INFO tb.sv(3) @ 0: reporter [RNTST] Running test\n# UVM_ERROR tb.sv(40) @ 1250: uvm_test_top.env.scb [MISMATCH] exp 0x1f got 0x2e\n"
                                 "# --- UVM Report Summary ---\n# UVM_ERROR :    1\n# UVM_FATAL :    0\n",
                                 0);
    check("failed", v.passed, false);
    check("its error", v.error, "UVM_ERROR tb.sv(40) @ 1250: uvm_test_top.env.scb [MISMATCH] exp 0x1f got 0x2e");
    check("its line", v.line, 2);
    check("cause", regress_cause(v.error), "UVM_ERROR [MISMATCH] exp <h> got <h>");
    check("a testbench's $dumpfile, where blit has xsim write its waves: no failure",
          regress_judge("ERROR: Could not open vcd file tb.vcd. A VCD file by name waves.vcd has already been opened. Only one VCD file is allowed to be open.\nPASS\n", 0).passed, true);
    check("passed", regress_judge("UVM_ERROR :    0\nUVM_FATAL :    0\n", 0).passed, true);
    // (Beside UVM's summary, which has none of the simulator's own; a UVM error the summary has not was demoted.)
    v = regress_judge("# UVM_INFO @ 0: reporter [RNTST] Running test\n# ** Error: Assertion error.\n# UVM_ERROR :    0\n# UVM_FATAL :    0\n", 0);
    check("an assertion's error beside a clean summary", v.passed ? "passed" : v.error + " " + std::to_string(v.line) + " " + std::to_string(v.errors), "** Error: Assertion error. 2 1");
    v = regress_judge("UVM_ERROR tb.sv(40) @ 1250: scb [MISMATCH] once\nUVM_ERROR :    0\nUVM_FATAL :    0\n", 0);
    check("a demoted error", v.passed ? "passed" + v.error : v.error, "passed");
    v = regress_judge("UVM_ERROR tb.sv(40) @ 1250: scb [MISMATCH] once\n** Error: bad\nUVM_ERROR :    1\nUVM_FATAL :    0\n", 0);
    check("one of each", v.error + " " + std::to_string(v.errors), "UVM_ERROR tb.sv(40) @ 1250: scb [MISMATCH] once 2");
    check("a status", regress_judge("ok\n", 3).error, "exited with status 3");
    {  // An error past the first 64 MB of a chatty log, read from its file; and the same however the text is cut.
        const char* tmp = std::getenv("TMPDIR");
        const std::string path = std::string(tmp && *tmp ? tmp : "/tmp") + "/blit_sv_test_big.log";
        std::FILE* f = std::fopen(path.c_str(), "wb");
        const std::string chat(1u << 20, 'x');
        for (int k = 0; f && k < 66; ++k) std::fwrite(chat.data(), 1, chat.size(), f), std::fputc('\n', f);
        if (f) std::fputs("%Error: tb.sv:12: Assertion failed in TOP.tb.a_ok\n", f), std::fclose(f);
        const LogVerdict big = regress_judge_file(path, 0);
        std::remove(path.c_str());
        check("an error at the end of a long log", std::to_string(big.passed) + " " + std::to_string(big.line) + " " + big.error, "0 67 %Error: tb.sv:12: Assertion failed in TOP.tb.a_ok");
        const std::string text = "UVVM: ***  ERROR #1  ***\nUVVM:            10 ns   RX\nUVVM:                    check_value(bool, true) => Failed. 'x'\n# ** Error: bad\nend";
        const LogVerdict whole = regress_judge(text, 0);
        std::string cuts;
        for (size_t step = 1; step < 40; ++step) {
            LogJudge j;
            for (size_t at = 0; at < text.size(); at += step) j.add(std::string_view(text).substr(at, step));
            const LogVerdict v2 = j.end(0);
            if (v2.error != whole.error || v2.line != whole.line || v2.errors != whole.errors) cuts += std::to_string(step) + " ";
        }
        check("cut anywhere, the same", cuts, "");
    }
    check("verilator's", regress_judge("%Error: tb.sv:12: Assertion failed in TOP.tb.a_ok\n", 0).passed, false);
    // VHDL's: GHDL ends with 0 all the same; alerts a test expected, as its report says at the end, are no failure.
    v = regress_judge("tb.vhd:3:1:@5ns:(report note): on\ntb.vhd:21:5:@20ns:(assertion error): ack not up\n", 0);
    check("ghdl's", v.error + " " + std::to_string(v.line), "tb.vhd:21:5:@20ns:(assertion error): ack not up 2");
    const std::string alert = "%%   20.0 ns    Alert   ERROR     in TB: Rx,   Big 20\n";
    check("osvvm's", regress_judge(alert + "%%   60.0 ns    DONE    FAILED    tbo  Total Error(s) = 1\n", 0).error, "ERROR in TB: Rx, Big 20");
    check("osvvm's, expected", regress_judge(alert + "%%   60.0 ns    DONE    PASSED    tbo  Passed: 12\n", 0).passed, true);
    v = regress_judge("UVVM: ***  ERROR #1  ***\nUVVM:            10 ns   RX\nUVVM:                    check_value(bool, true) => Failed. 'x'\n", 0);
    check("uvvm's", v.passed ? "passed" : v.error, "ERROR: check_value(bool, true) => Failed. 'x'");
    check("a cause with times and paths", regress_cause("** Error: /home/x/tb.sv(12): @ 50 ns: value 8'hff at 120ns"), "** Error: <path>(<n>): @ <t>: value <h> at <t>");
    check("words in quotes are no literals", regress_cause("got 'bad', not 'dead' or 'h1f at 4'b10x0"), "got 'bad', not 'dead' or <h> at <h>");

    std::vector<RegressJob> js2(4);
    js2[0].state = js2[1].state = js2[3].state = JobState::kFailed;
    js2[0].error = "UVM_ERROR a.sv(1) @ 10: x [E1] bad 3";
    js2[1].error = "UVM_ERROR a.sv(9) @ 99: y [E1] bad 4";
    js2[3].error = "UVM_FATAL a.sv(2) @ 5: z [F] gone";
    const auto cl = regress_clusters(js2);
    check("clusters", static_cast<long long>(cl.size()), 2);
    check("the largest first", cl[0].first + " " + std::to_string(cl[0].second.size()), "UVM_ERROR [E1] bad <n> 2");

    auto job = [](const char* id, JobState st) {
        RegressJob j;
        j.id = id, j.test = "t", j.state = st;
        return j;
    };
    RegressRun a, b;
    a.jobs = {job("t.1", JobState::kPassed), job("t.2", JobState::kFailed), job("t.3", JobState::kFailed), job("t.5", JobState::kStopped), job("t.6", JobState::kWaiting)};
    b.jobs = {job("t.1", JobState::kFailed), job("t.2", JobState::kPassed), job("t.3", JobState::kFailed), job("t.4", JobState::kPassed), job("t.5", JobState::kFailed), job("t.6", JobState::kPassed)};
    b.name = "n";
    RegressRun back;
    check("kept and read back", regress_run_read(regress_run_json(b), &back), true);
    check("its jobs", static_cast<long long>(back.jobs.size()), 6);
    const RegressDiff d = regress_compare(a, back);
    check("broke", join(d.broke), "t.1");
    check("fixed", join(d.fixed), "t.2");
    check("still", join(d.still), "t.3");
    check("added", join(d.added), "t.4");
    check("failing, not finished then", join(d.first), "t.5");
}

static void logs() {
    LogLine l = log_line("UVM_ERROR ../tb/scb.sv(40) @ 1250: uvm_test_top.env.scb [MISMATCH] exp 1 got 2");
    check("sev", std::string(log_sev_name(l.sev)), "error");
    check("place", l.file + ":" + std::to_string(l.line), "../tb/scb.sv:40");
    check("time", l.time, "1250");
    check("component", l.component, "uvm_test_top.env.scb");
    check("id", l.id, "MISMATCH");
    l = log_line("# ** Warning: (vsim-3015) tb.sv(12): [PCDPC] - Port size");
    check("questa's warning", std::string(log_sev_name(l.sev)) + " " + l.file + ":" + std::to_string(l.line), "warning tb.sv:12");
    l = log_line("xmsim: *E,ASRTST (./tb.sv,30): (time 50 NS) Assertion tb.a has failed");
    check("xcelium's", std::string(log_sev_name(l.sev)) + " " + l.file + ":" + std::to_string(l.line), "error ./tb.sv:30");
    l = log_line("\"tb.sv\", 12: tb.a_ok: started at 30ns failed at 50ns");
    check("vcs's place", l.file + ":" + std::to_string(l.line), "tb.sv:12");
    auto sev = [](const char* s) { return std::string(log_sev_name(log_line(s).sev)); };
    check("vhdl's", sev("/p/tb.vhd:21:5:@20ns:(assertion error): ack not up") + " " + sev("tb.vhd:21:5:@20ns:(report note): seed 1") + " " + sev("%%   20.0 ns    Alert   ERROR     in TB: Rx,   Big 20") + " " +
                        sev("%%   20.0 ns    Log   ALWAYS     in TB: Rx,   Alert ERROR") + " " + sev("UVVM: ***  TB_WARNING #1  ***") + " " + sev("UVVM: ***  ERROR #12  ***"),
          "error " + sev("") + " error " + sev("") + " warning error");
    // The verdict and the view say the same of every line: what fails a job is an error to look at, and the other way round.
    const std::pair<const char*, const char*> kLines[] = {
        {"UVM_ERROR tb.sv(4) @ 5: a [B] c", "error"}, {"UVM_FATAL tb.sv(4) @ 5: a [B] c", "fatal"}, {"UVM_WARNING tb.sv(4) @ 5: a [B] c", "warning"}, {"UVM_ERROR: c", "error"},
        {"UVM_ERRORS: 0", ""}, {"UVM_ERROR :    0", ""}, {"UVM_ERROR :   10", "error"}, {"UVM_FATAL :    1", "fatal"}, {"UVM_INFO tb.sv(4) @ 5: a [B] TEST FAILED", "error"},
        {"# ** Fatal: x", "fatal"}, {"** Error (suppressible): x", "error"}, {"ERROR:x", "error"}, {"Error: x", "error"}, {"Error-[SIOB] x", "error"}, {"xmsim: *E,ASRTST (./tb.sv,30): x", "error"},
        {"a_long_tool_name_of_24_letters: *E,X: y", "error"}, {"xmsim: *F,X: y", "fatal"}, {"xmsim: *W,X: y", "warning"}, {"[50] %Error: tb.sv:12: Assertion failed in TOP.tb: x", "error"},
        {"[50] %Fatal: tb.sv:12: Assertion failed in TOP.tb: x", "fatal"}, {"[50] %Warning: tb.sv:12: Assertion failed in TOP.tb: x", "warning"}, {"Assertion failed: x > 1", "error"},
        {"the test failed", "error"}, {"*** FAILED ***", "error"}, {"** Note: TEST FAILED", "error"}, {"0 errors", ""}, {"tb.vhd:3:1:@5ns:(report failure): on", "fatal"},
        {"tb.vhd:3:1:@5ns:(assertion warning): on", "warning"}, {"%%   20.0 ns    Alert   FAILURE   in TB: Rx", "fatal"}, {"%%   60.0 ns    DONE    FAILED    tbo  Total Error(s) = 1", "error"},
        {"%%   60.0 ns    DONE    PASSED    tbo  Passed: 12", ""}, {">> Simulation FAILED", "error"}, {"UVVM: ***  TB_ERROR #1  ***", "error"}, {"UVVM: ***  TB_WARNING #1  ***", "warning"},
    };
    for (const auto& [text, want] : kLines) {
        check(text, sev(text), want[0] ? std::string(want) : sev(""));
        check((std::string("the verdict of ") + text).c_str(), regress_judge(std::string(text) + "\n", 0).passed, log_line(text).sev < LogSev::kError);
    }
    const LogVerdict told = regress_judge("UVM_INFO tb.sv(4) @ 5: a [B] TEST FAILED\nUVM_ERROR :    0\nUVM_FATAL :    0\n", 0);
    check("a test that says it failed, beside a clean summary", told.passed ? "passed" : told.error, "UVM_INFO tb.sv(4) @ 5: a [B] TEST FAILED");
    check("a clock and a number with a colon after it",
          log_masked("Item 1: x\nItem 12: x\nat top.sv:40:12: y\n12:34:56.789 a 9:05 b 2026-12-07 c\n2026-12-07T12:34:56 d 1000-2000\nran 0:00:01\n"),
          "Item 1: x\nItem 12: x\nat top.sv:40:12: y\n<clock> a <clock> b <clock> c\n<clock> d 1000-2000\nran <clock>\n");
    check("masked", log_masked("UVM_INFO @ 100: x [A] seed=12345 at 50 ns\nCPU time: 1.2 seconds\n"), "UVM_INFO @ <time>: x [A] seed=<seed> at <time>\nCPU time: <time> seconds\n");

    const std::string out = "[50] %Error: tb.sv:12: Assertion failed in TOP.tb.a_valid: valid dropped\n"
                            "[70] %Error: tb.sv:12: Assertion failed in TOP.tb.a_valid: valid dropped\n"
                            "\"tb.sv\", 20: tb.a_ack: started at 30ns failed at 40ns\n"
                            "\"tb.sv\", 20: tb.a_ack: started at 50ns succeeded at 60ns\n"
                            "xmsim: *E,ASRTST (./tb.sv,30): (time 15 NS) Assertion tb.a_x has failed\n"
                            "# ** Error: Assertion error.\n#    Time: 25 ns Started: 15 ns  Scope: tb.a_q File: tb.sv Line: 40\n";
    const std::vector<AssertRow> rows = assert_rows(out);
    std::string got;
    for (const AssertRow& r : rows) got += r.name + " " + std::to_string(r.fails) + "/" + std::to_string(r.passes) + " " + (r.times.empty() ? "" : r.times[0]) + " " + r.file + ":" + std::to_string(r.line) + "|";
    check("assertions", got, "a_valid 2/0 50 tb.sv:12|a_ack 1/1 40 ns tb.sv:20|a_x 1/0 15 NS ./tb.sv:30|a_q 1/0 25 ns tb.sv:40|");
    // (Vivado's simulator's, as 2026.2 wrote them.)
    const std::string vivado = "Time: 25 ns Started: 15 ns Scope: /tb File: /p/tb.sv Line:10\nError: no ack\nfor the request\nTime: 25 ns  Iteration: 0  Process: /tb//tb  Scope: tb  File: /p/tb.sv Line: 10\n"
                               "ERROR: Assertion failed. \nTime: 25 ns Started: 15 ns Scope: /tb File: /p/tb.sv Line:11\n"
                               "ERROR: Assertion failed. \nTime: 35 ns Started: 25 ns Scope: /tb File: /p/tb.sv Line:11\n"
                               "Error: q is 10, not 9\nTime: 116 ns  Iteration: 0  Process: /tb/Initial7_2  Scope: tb  File: /p/tb.sv Line: 12\n"
                               "Error: ack low\nTime: 34 ns  Iteration: 0  Process: /tb/Initial16_6  Scope: tb.Block16_7.a_imm  File: /p/tb.sv Line: 21\n";
    got.clear();
    for (const AssertRow& r : assert_rows(vivado)) got += (r.path.empty() ? r.name : r.path) + " " + std::to_string(r.fails) + " " + r.times[0] + " " + r.file + ":" + std::to_string(r.line) + " " + r.message + "|";
    check("Vivado's assertions, by their lines; an $error is none", got, "tb.sv:10 1 25 ns /p/tb.sv:10 no ack for the request|tb.sv:11 2 25 ns /p/tb.sv:11 Assertion failed|tb.a_imm 1 34 ns /p/tb.sv:21 ack low|");
}

static void coverage() {
    FuncCov c;
    std::string why;
    const std::string text = "Covergroup type: cg_alu\n  Coverpoint op\n    bin add 4 1\n    bin sub 0 1\n    ignore_bin bad 2\n  Cross op_x_size\n    bin <add,small> 3 1\n    bin <add,big> 0 1\n    bin <sub,small> 1 1\n";
    check("text read", cov_read(text, &c, &why), true);
    check("groups", static_cast<long long>(c.groups.size()), 1);
    check("group name", c.groups[0].name, "cg_alu");
    const CovPoint& op = c.groups[0].points[0];
    check("note", cov_note(op), "50% 1/2 \xC2\xB7 sub 0");
    const CovMatrix m = cov_matrix(c.groups[0].points[1]);
    check("rows", join(m.rows), "add,sub");
    check("cols", join(m.cols), "small,big");
    check("a hole", m.hits[1][1], -1);
    check("a cell", m.hits[0][0], 3);
    FuncCov x;
    check("xml", cov_read(R"(<report><covergroup name="cg"><coverpoint name="cp"><bin name="a" hits="2"/><bin name="b" hits="0"/></coverpoint></covergroup></report>)", &x, &why), true);
    check("xml percent", static_cast<long long>(x.groups[0].percent()), 50);
    FuncCov vd;
    const std::string dat = std::string("# SystemC::Coverage-3\nC '\x01t\x02user\x01page\x02v_user/cg\x01o\x02") + "cg.cp.low" + "\x01h\x02TOP.tb' 5\nC '\x01t\x02user\x01page\x02v_user/cg\x01o\x02" + "cg.cp.high" + "\x01h\x02TOP.tb' 0\n";
    check("verilator's", cov_read(dat, &vd, &why), true);
    check("its bins", vd.groups[0].name + "." + vd.groups[0].points[0].name + " " + std::to_string(vd.groups[0].points[0].bins.size()), "cg.cp 2");
}

static const char* kTb = R"(package env_pkg;
class my_item extends uvm_sequence_item;
  rand bit [7:0] addr;
  rand int len;
  randc bit [1:0] kind;
  rand byte data[];
  constraint c_addr { addr < 16; }
  constraint c_hi { addr >= 32; }   // (conflicts with c_addr)
  constraint c_len { len inside {[1:8]}; }
  function new(string name = "my_item"); super.new(name); endfunction
endclass
class my_drv extends uvm_driver #(my_item);
  virtual bus_if vif;
  function void build_phase(uvm_phase phase);
    if (!uvm_config_db#(virtual bus_if)::get(this, "", "vif", vif)) `uvm_fatal("NOVIF", "no vif")
  endfunction
endclass
class fast_drv extends my_drv;
endclass
class my_agent extends uvm_agent;
  my_drv drv; uvm_analysis_port #(my_item) ap;
  function void build_phase(uvm_phase phase);
    drv = my_drv::type_id::create("drv", this);
  endfunction
endclass
class my_env extends uvm_env;
  my_agent agent; my_scb scb;
  function void build_phase(uvm_phase phase);
    agent = my_agent::type_id::create("agent", this);
    scb = my_scb::type_id::create("scb", this);
  endfunction
  function void connect_phase(uvm_phase phase);
    agent.mon.ap.connect(scb.imp);
  endfunction
endclass
class my_test extends uvm_test;
  my_env env;
  function void build_phase(uvm_phase phase);
    my_drv::type_id::set_type_override(fast_drv::get_type());
    set_inst_override_by_type("env.agent.*", my_drv::get_type(), fast_drv::get_type());
    uvm_config_db#(virtual bus_if)::set(this, "env.agent.drv", "vif", tb.bus);
    uvm_config_db#(int)::set(null, "*", "count", 3);
    env = my_env::type_id::create("env", this);
  endfunction
endclass
endpackage
)";

static void uvm() {
    const std::vector<SvFile> files = {{"/p/tb.sv", kTb}};
    const std::vector<SvClass> cls = sv_classes(files);
    check("classes", static_cast<long long>(cls.size()), 6);
    check("a base", cls[2].name + " < " + cls[2].base + " in " + cls[2].package, "fast_drv < my_drv in env_pkg");
    std::string tree;
    for (const SvClassRow& r : sv_class_tree(cls)) tree += std::string(r.depth * 2, ' ') + r.name + (r.outside ? "*" : "") + "|";
    check("tree", tree, "uvm_agent*|  my_agent|uvm_driver*|  my_drv|    fast_drv|uvm_env*|  my_env|uvm_sequence_item*|  my_item|uvm_test*|  my_test|");
    const std::vector<UvmCall> calls = uvm_calls(files);
    std::string got;
    for (const UvmCall& c : calls) got += std::to_string(c.kind) + ":" + c.a + ">" + c.b + "@" + c.path + "/" + c.field + "(" + c.in_class + ")|";
    check("calls",
          got,
          "4:>vif@/\"vif\"(my_drv)|2:my_drv>@drv/(my_agent)|2:my_agent>@agent/(my_env)|2:my_scb>@scb/(my_env)|5:agent.mon.ap>scb.imp@/(my_env)|0:my_drv>fast_drv@/(my_test)|"
          "1:my_drv>fast_drv@env.agent.*/(my_test)|3:>tb.bus@env.agent.drv/\"vif\"(my_test)|3:>3@*/\"count\"(my_test)|2:my_env>@env/(my_test)|");
    const std::vector<CdbMatch> m = uvm_config_match(calls);
    check("a get", static_cast<long long>(m.size()), 1);
    check("its set", static_cast<long long>(m[0].sets.size()) == 1 && calls[m[0].sets[0]].path == "env.agent.drv", 1);
    check("glob", glob_ends("*.agent.*", "drv"), true);
    check("glob, not", glob_ends("env.scb", "drv"), false);
    check("tlm", uvm_tlm_mermaid(calls), "flowchart LR\n  n0[\"agent.mon\"]\n  n1[\"scb\"]\n  n0 -->|\"ap to imp\"| n1\n");

    // Two packages' classes of one name, each with what is under it.
    tree.clear();
    for (const SvClassRow& r : sv_class_tree(sv_classes({{"/p/two.sv", "package a;\nclass item;\nendclass\nclass big extends item;\nendclass\nendpackage\n"
                                                                       "package b;\nclass item extends a::item;\nendclass\nclass small extends item;\nendclass\nendpackage\n"}})))
        tree += std::string(r.depth * 2, ' ') + r.name + "|";
    check("one name in two packages", tree, "item|  big|  item|    small|");
    // Bodies outside their classes, and classes with parameters.
    got.clear();
    for (const UvmCall& c : uvm_calls({{"/p/out.sv", "class my_env extends uvm_env;\n  extern function void build_phase(uvm_phase phase);\n  extern function void connect_phase(uvm_phase phase);\nendclass\n"
                                                     "function void my_env::build_phase(uvm_phase phase);\n  a = agent#(8, pkg::T)::type_id::create(\"a\", this);\n"
                                                     "  agent#(8)::type_id::set_type_override(fast#(8)::get_type());\nendfunction\n"
                                                     "function void my_env::connect_phase(uvm_phase phase);\n  a.ap.connect(s.imp);\nendfunction\n"}}))
        got += std::to_string(c.kind) + ":" + c.a + ">" + c.b + "@" + c.path + "(" + c.in_class + ")|";
    check("bodies outside their class", got, "2:agent>@a(my_env)|0:agent>fast@(my_env)|5:a.ap>s.imp@(my_env)|");

    SvRandClass rc;
    check("rand class at a line", sv_rand_class(files, "/p/tb.sv", 7, {}, &rc), true);
    check("its name", rc.name, "my_item");
    std::string vars;
    for (const SvRandVar& v : rc.vars) vars += v.name + ":" + v.type + (v.randc ? "c" : "") + (v.scalar ? "" : "[]") + "|";
    check("vars", vars, "addr:bit[7:0]|len:int|kind:bit[1:0]c|data:byte[]|");
    check("constraints", static_cast<long long>(rc.constraints.size()), 3);
    check("its vars", join(rc.constraints[2].vars), "len");
    check("bounds", join(sv_rand_bounds(rc), "|"), "addr: c_addr says <= 15, c_hi says >= 32");
    // Prototypes with qualifiers have no body to end, so what follows them is the class's own; a
    // variable whose name starts as another's (len, len_max) has its own bounds.
    const std::vector<SvFile> protos = {{"/p/x.sv",
                                         "class it;\n  extern virtual function int f();\n  pure virtual task t();\n  extern protected static function void g();\n  rand int len;\n  rand int len_max;\n"
                                         "  constraint c1 { len_max inside {[100:200]}; }\n  constraint c2 { len < 50; }\nendclass\n"}};
    SvRandClass px;
    check("prototypes", sv_rand_class(protos, "/p/x.sv", 5, {}, &px), true);
    vars.clear();
    for (const SvRandVar& v : px.vars) vars += v.name + "|";
    check("rand after prototypes", vars + std::to_string(px.constraints.size()), "len|len_max|2");
    check("len is not len_max", join(sv_rand_bounds(px), "|"), "");
    // (A number cut short, as while it is typed: no bound.)
    for (const char* cut : {"4'", "4'h", "'"}) {
        SvRandClass half = rc;
        half.constraints.resize(1);
        half.constraints[0].body = std::string(" addr <= ") + cut + "; ";
        check(cut, join(sv_rand_bounds(half), "|"), "");
    }
    const std::string t = sv_rand_test(rc, 5, "");
    check("test prints", t.find("$display(\"BLIT_RAND %0d addr=%0d len=%0d kind=%0d\", i, obj.addr, obj.len, obj.kind)") != std::string::npos, 1);
    check("imports", t.find("import env_pkg::*;") != std::string::npos, 1);
    u32 fails = 0;
    const auto samples = sv_rand_samples("BLIT_RAND 0 addr=3 len=4 kind=1\n# BLIT_RAND 1 addr=9 len=1 kind=2\nBLIT_RAND_FAIL 2\n", {"addr", "len", "kind"}, &fails);
    check("samples", static_cast<long long>(samples.size()), 2);
    check("a sample", join(samples[1]), "9,1,2");
    check("failures", fails, 1);
    const auto conf = sv_rand_conflicts("# ** Error: (vsim-7130) tb.sv(30): randomize() failed.\n# The following constraints are in conflict:\n"
                                        "#   tb.sv(7): c_addr { (addr < 16); }\n#   tb.sv(8): c_hi { (addr >= 32); }\n\n");
    std::string cs;
    for (const SvConflict& c : conf) cs += c.name + "@" + c.file + ":" + std::to_string(c.line) + "|";
    check("conflicts", cs, "c_addr@tb.sv:7|c_hi@tb.sv:8|");
}

static void regs() {
    RegMap m;
    std::string why;
    const char* rdl = R"(addrmap uart {
  name = "UART";
  default sw = rw;
  reg ctrl_t { field { sw = rw; } en[0:0] = 1; field {} mode[3:1] = 2; };
  ctrl_t ctrl @ 0x0;
  reg { regwidth = 32; field { sw = r; } level[8] = 0; field { onwrite = woclr; } irq[1] = 0; } status @ 0x4;
  reg data_t { field { sw = w; } d[7:0]; };
  data_t fifo[2] @ 0x10 += 0x4;
  regfile { reg { field {} x[16]; } a; reg { field {} y[16]; } b; } rf @ 0x100;
};
)";
    check("rdl", reg_read("u.rdl", rdl, &m, &why), true);
    check("why", why, "");
    std::string got;
    for (const RegBlock& b : m.blocks)
        for (const Reg& r : b.regs) {
            got += r.name + "@" + reg_hex(r.offset, 16) + "=" + reg_hex(r.reset, 32) + " " + r.access + ":";
            for (const RegField& f : r.fields) got += f.name + "[" + std::to_string(f.lsb) + "+" + std::to_string(f.width) + "]" + f.access + " ";
            got += "|";
        }
    check("regs", got,
          "ctrl@0x0000=0x00000005 RW:en[0+1]RW mode[1+3]RW |status@0x0004=0x00000000 RW:level[0+8]RO irq[8+1]W1C |fifo[0]@0x0010=0x00000000 WO:d[0+8]WO |"
          "fifo[1]@0x0014=0x00000000 WO:d[0+8]WO |rf.a@0x0100=0x00000000 RW:x[0+16]RW |rf.b@0x0104=0x00000000 RW:y[0+16]RW |");
    check("its name in a file's: as it is", reg_file_name("uart_1.2-a"), "uart_1.2-a");
    check("one with a path in it: a name alone", reg_file_name("../../x y") + " " + reg_file_name("/a") + " " + reg_file_name(".."), "_._.._x_y _a _.");
    const std::string h = reg_c_header(m);
    check("header", h.find("#define UART_CTRL_MODE_MASK") != std::string::npos && h.find("0x0000000eu") != std::string::npos, 1);
    const std::string p = reg_sv_package(m);
    check("package", p.find("mode.configure(this, 3, 1, \"RW\", 0, 3'h2, 1, 1, 0);") != std::string::npos, 1);
    check("map", p.find("default_map.add_reg(status, 32'h4, \"RW\");") != std::string::npos, 1);

    // Directives of the preprocessor alone passed over; a default held in what is
    // inside; an array of address maps, a block each; names SystemVerilog has taken.
    RegMap n;
    check("rdl with directives", reg_read("n.rdl", R"(`include "common.rdl"
`define W 4 \
  + 4
addrmap inner { default sw = r; reg { field {} reg[4]; field { sw = rw; } build[4]; } output; };
addrmap top { default sw = r; reg { field {} v[8]; } id @ 0x0;
  regfile { default sw = w; reg { field {} go[1]; } cmd; } rf @ 0x8;
  inner ch[2] @ 0x100 += 0x40; };
)", &n, &why), true);
    got = why;
    for (const RegBlock& b : n.blocks) {
        got += b.name + "@" + reg_hex(b.base, 16) + ":";
        for (const Reg& r : b.regs)
            for (const RegField& f : r.fields) got += r.name + "." + f.name + " " + f.access + " ";
        got += "|";
    }
    check("its blocks", got, "top@0x0000:id.v RO rf.cmd.go WO |ch[0]@0x0100:output.reg RO output.build RW |ch[1]@0x0140:output.reg RO output.build RW |");
    const std::string taken = reg_sv_package(n);
    check("names SystemVerilog has taken", taken.find("uvm_reg_field reg_;") != std::string::npos && taken.find("uvm_reg_field build_;") != std::string::npos && taken.find("_output_reg output_;") != std::string::npos &&
              taken.find("default_map.add_reg(output_,") != std::string::npos && taken.find(" reg;") == std::string::npos, 1);

    // A field's definition used where there are different defaults, and a top placed at an address.
    RegMap s;
    check("rdl with a shared field", reg_read("s.rdl", R"(field f_t {};
addrmap chip {
  reg { default sw = r; f_t v[4]; } id @ 0x0;
  reg { default sw = w; f_t v[4]; } cmd @ 0x4;
  reg { f_t v[4]; } both @ 0x8; };
chip u0 @ 0x1000;
)", &s, &why), true);
    got = s.name + " " + why;
    for (const RegBlock& b : s.blocks) {
        got += b.name + "@" + reg_hex(b.base, 16) + ":";
        for (const Reg& r : b.regs) got += r.name + " " + r.fields[0].access + " ";
    }
    check("each its own defaults, at its address", got, "u0 u0@0x1000:id RO cmd WO both RW ");

    const char* xml = R"(<?xml version="1.0"?>
<ipxact:component xmlns:ipxact="http://www.accellera.org/XMLSchema/IPXACT/1685-2014">
  <ipxact:name>timer</ipxact:name>
  <ipxact:memoryMaps><ipxact:memoryMap><ipxact:name>m</ipxact:name>
    <ipxact:addressBlock><ipxact:name>regs</ipxact:name><ipxact:baseAddress>0x4000</ipxact:baseAddress><ipxact:width>32</ipxact:width>
      <ipxact:register><ipxact:name>load</ipxact:name><ipxact:addressOffset>0x8</ipxact:addressOffset><ipxact:size>32</ipxact:size>
        <ipxact:field><ipxact:name>value</ipxact:name><ipxact:bitOffset>0</ipxact:bitOffset><ipxact:bitWidth>16</ipxact:bitWidth>
          <ipxact:resets><ipxact:reset><ipxact:value>0x10</ipxact:value></ipxact:reset></ipxact:resets><ipxact:access>read-write</ipxact:access></ipxact:field>
        <ipxact:field><ipxact:name>done</ipxact:name><ipxact:bitOffset>31</ipxact:bitOffset><ipxact:bitWidth>1</ipxact:bitWidth>
          <ipxact:access>read-write</ipxact:access><ipxact:modifiedWriteValue>oneToClear</ipxact:modifiedWriteValue></ipxact:field>
      </ipxact:register>
      <ipxact:register><ipxact:name>keep</ipxact:name><ipxact:addressOffset>0xc</ipxact:addressOffset><ipxact:size>32</ipxact:size><ipxact:reset><ipxact:value>0xff00ff01</ipxact:value></ipxact:reset>
        <ipxact:field><ipxact:name>on</ipxact:name><ipxact:bitOffset>0</ipxact:bitOffset><ipxact:bitWidth>8</ipxact:bitWidth>
          <ipxact:resets><ipxact:reset><ipxact:value>0x2</ipxact:value></ipxact:reset></ipxact:resets><ipxact:modifiedWriteValue>zeroToSet</ipxact:modifiedWriteValue></ipxact:field>
      </ipxact:register>
      <ipxact:register><ipxact:name>id</ipxact:name><ipxact:addressOffset>0</ipxact:addressOffset><ipxact:size>32</ipxact:size><ipxact:access>read-only</ipxact:access></ipxact:register>
    </ipxact:addressBlock></ipxact:memoryMap></ipxact:memoryMaps>
</ipxact:component>
)";
    RegMap x;
    check("ipxact", reg_read("t.xml", xml, &x, &why), true);
    got.clear();
    for (const Reg& r : x.blocks[0].regs) {
        got += r.name + "@" + reg_hex(r.offset, 8) + "=" + reg_hex(r.reset, 32) + " " + r.access + " line " + std::to_string(r.line) + ":";
        for (const RegField& f : r.fields) got += f.name + "[" + std::to_string(f.lsb) + "+" + std::to_string(f.width) + "]" + f.access + " ";
        got += "|";
    }
    check("its regs", got, "id@0x00=0x00000000 RO line 16:|load@0x08=0x00000010 RW line 6:value[0+16]RW done[31+1]W1C |keep@0x0c=0xff00ff02 W0S line 12:on[0+8]W0S |");
    check("its base", reg_hex(x.blocks[0].base, 16), "0x4000");
}

// An expression of signals (hdlexpr.hpp): values of any width, ~ as wide as what it
// is of, and a select by the range the signal was declared with.
static void expressions() {
    struct Sig {
        std::string bits;
        bool ranged = false;
        i32 left = 0, right = 0;
    };
    const std::string wide = "1" + std::string(95, '0') + std::string(32, '1');  // (128 bits)
    const std::map<std::string, Sig> sigs = {{"rst_n", {"1"}}, {"state", {"01"}}, {"addr", {"00000101", true, 9, 2}}, {"up", {"0011", true, 0, 3}}, {"data", {wide, true, 127, 0}}, {"n", {"1111"}}, {"u", {"xx"}}};
    const auto look = [&](const std::string& name, HdlBits* b) {
        const auto it = sigs.find(name);
        if (it == sigs.end()) return false;
        const bool known = b->read(it->second.bits);
        b->ranged = it->second.ranged, b->left = it->second.left, b->right = it->second.right;
        return known;
    };
    const auto of = [&](const char* text) {
        HdlExpr e;
        std::string why;
        HdlBits v;
        if (!e.parse(text, &why)) return why;
        if (!e.selects_there(look, &why)) return why;
        return e.eval_bits(look, &v) ? v.text() : std::string("unknown");
    };
    check("~ of one bit", of("~rst_n"), "0");
    check("~rst_n || 0", of("~rst_n || 0"), "0");
    check("~ of two bits, compared", of("~state == 2'b10"), "1");
    check("~ of two bits", of("~state"), "2");
    check("a bit by its declared range", of("addr[2]") + of("addr[3]") + of("addr[4]"), "101");
    check("a slice by its declared range", of("addr[4:2]"), "5");
    check("a range that goes up", of("up[0]") + of("up[3]") + of("up[2:3]"), "013");
    check("a bit that is not there", of("addr[0]"), "addr has no [0]: it is [9:2]");
    check("the top of 128 bits", of("data[127]") + of("data[126]"), "10");
    check("across 64 bits", of("data[127:64] == 64'h8000000000000000"), "1");
    check("128 bits compared", of("data == 128'h800000000000000000000000ffffffff"), "1");
    check("128 bits, not the low 64 alone", of("data == 'hffffffff"), "0");
    check("a number with no width widens nothing", of("n + 1 > 15"), "1");
    check("unknown", of("u == 1"), "unknown");
    // Nested as deep as a file may be made to be: said, not gone into.
    const auto times = [](const char* s, int n) {
        std::string out;
        for (int i = 0; i < n; ++i) out += s;
        return out;
    };
    check("nested", of((times("(", 50) + "1" + times(")", 50)).c_str()), "1");
    check("a long sum", of(("1" + times(" + 1", 300)).c_str()), "301");
    for (const std::string& deep : {times("(", 200'000), times("!", 200'000) + "1", "1" + times(" + 1", 200'000), times("1 ? 1 : ", 200'000) + "1", times("1 ? ", 200'000)}) check("nested too deeply", of(deep.c_str()), "it is nested too deeply");
}

static void xtrace() {
    const std::string top = "module tb;\n  logic clk, rst;\n  logic [3:0] a;\n  logic [3:0] y;\n  dut u(.clk(clk), .a(a), .y(y));\nendmodule\n";
    const std::string dut = "module dut(input logic clk, input logic [3:0] a, output logic [3:0] y);\n  logic [3:0] q;\n  logic [3:0] s;\n"
                            "  always_ff @(posedge clk) q <= a + s;\n  assign y = q;\nendmodule\n";
    const HdlIndex ix = hdl_index({{"/p/tb.sv", top}, {"/p/dut.sv", dut}});
    std::map<std::string, std::string> vals = {{"tb.u.y", "xxxx"}, {"tb.u.q", "xxxx"}, {"tb.u.a", "0011"}, {"tb.u.s", "xx00"}, {"tb.u.clk", "1"}, {"tb.y", "xxxx"}, {"tb.a", "0011"}};
    auto read = [&](const std::string& f, std::string* t) {
        *t = f == "/p/tb.sv" ? top : dut;
        return true;
    };
    auto value = [&](const std::string& p, std::string* b) {
        if (!vals.contains(p)) return false;
        *b = vals[p];
        return true;
    };
    std::string got;
    for (const XStep& s : x_trace(ix, read, value, "tb.y")) got += s.path + "@" + std::to_string(s.at.line) + (s.why.empty() ? "" : " (" + s.why.substr(0, 20) + ")") + "|";
    check("x chain", got, "tb.y@5|tb.u.y@5|tb.u.q@4|tb.u.s@3 (nothing in the sourc)|");
    vals["tb.u.s"] = "0000";
    got.clear();
    for (const XStep& s : x_trace(ix, read, value, "tb.y")) got += s.path + "@" + std::to_string(s.at.line) + (s.why.empty() ? "" : " (" + s.why.substr(0, 20) + ")") + "|";
    check("x starts at a register", got, "tb.y@5|tb.u.y@5|tb.u.q@4 (its driver reads not)|");
}

// An X traced past what only looks like a driver: `<=` that compares, a port
// whose name starts with another's, and `.port` alone. And why a signal has
// its value where a parameter decides it.
static void xtrace_drivers() {
    const std::string top = "module tb;\n  logic clk, rst, rst_n, d, y;\n  logic [7:0] n;\n"
                            "  dut #(.W(16)) u(.clk(clk), .rst_n(rst_n), .rst(rst), .n, .d(d), .y(y));\nendmodule\n";
    const std::string dut = "module dut #(parameter W = 8)(input clk, input rst_n, input rst, input [7:0] n, input d, output logic y);\n"
                            "  localparam HALF = W / 2;\n  logic en, le, sum, wide, deep, lim;\n"
                            "  always_ff @(posedge clk) begin\n    if (lim <= n) en <= d;\n    le <= lim <= n;\n"
                            "    for (int i = 0; i <= lim; i++) sum <= d;\n  end\n  logic pad;\n"
                            "  assign y = rst | n[0];\n  assign lim = d;\n"
                            "  always_comb if (HALF == 8) wide = d; else wide = rst;\n  leaf #(.N(HALF)) v(.d(d), .q(deep));\nendmodule\n";
    const std::string leaf = "module leaf #(parameter N = 1)(input d, output logic q);\n  always_comb if (N == 8) q = d; else q = 0;\nendmodule\n";
    const HdlIndex ix = hdl_index({{"/p/tb.sv", top}, {"/p/dut.sv", dut}, {"/p/leaf.sv", leaf}});
    std::map<std::string, std::string> vals = {{"tb.u.lim", "x"}, {"tb.u.d", "x"}, {"tb.u.rst", "x"}, {"tb.u.rst_n", "1"}, {"tb.u.n", "00000000"}, {"tb.u.y", "x"}, {"tb.rst", "x"}, {"tb.rst_n", "1"}, {"tb.d", "x"}, {"tb.u.wide", "x"}, {"tb.u.v.q", "x"}, {"tb.u.v.d", "x"}, {"tb.u.deep", "x"}};
    auto read = [&](const std::string& f, std::string* t) {
        *t = f == "/p/tb.sv" ? top : f == "/p/dut.sv" ? dut : leaf;
        return true;
    };
    auto value = [&](const std::string& p, std::string* b) {
        const auto it = vals.find(p);
        if (it == vals.end()) return false;
        *b = it->second;
        return true;
    };
    auto chain = [&](const char* from) {
        std::string got;
        for (const XStep& s : x_trace(ix, read, value, from)) got += s.path + "@" + std::to_string(s.at.line) + "|";
        return got;
    };
    check("a compared signal is not driven there", chain("tb.u.lim"), "tb.u.lim@11|tb.u.d@4|tb.d@2|");
    check("rst's port, not rst_n's", chain("tb.u.y"), "tb.u.y@10|tb.u.rst@4|tb.rst@2|");
    vals["tb.u.rst"] = "0", vals["tb.u.n"] = vals["tb.n"] = "xxxxxxxx";
    check("a port named alone", chain("tb.u.y"), "tb.u.y@10|tb.u.n@4|tb.n@3|");
    const WhyDump at = [&](const std::string& p, u64, std::string* b, u64* since) { return *since = 0, value(p, b); };
    auto why = [&](const char* path) {
        std::string got;
        const WhyValue w = why_value(ix, read, at, path, 10);
        for (const WhyCond& c : w.conds) got += c.shown + (c.known ? c.held ? " held" : " not held" : " unknown") + "; ";
        return got + w.rhs + " @" + std::to_string(w.at.line);
    };
    check("an instance's parameter decides", why("tb.u.wide"), "if (HALF == 8) held; d @12");
    check("one passed on down", why("tb.u.v.q"), "if (N == 8) held; d @2");
}

// Of an `ifdef's arms, one alone in the hierarchy: the first, or the one a
// `define earlier in the file picks.
static void ifdef_arms() {
    const std::string top = "module top;\n`ifdef SIM\n  model u_ip();\n`else\n  real_ip u_ip();\n`endif\n"
                            "`define FAST\n`ifndef FAST\n  slow u_s();\n`elsif FAST\n  fast u_f();\n`else\n  other u_o();\n`endif\nendmodule\n";
    const HdlIndex ix = hdl_index({{"/p/top.sv", top}, {"/p/m.sv", "module model; endmodule\nmodule fast; endmodule\n"}});
    std::string got;
    for (const HdlRow& r : hdl_tree(ix)) got += std::to_string(r.depth) + r.name + ":" + r.module + "|";
    check("one arm of each `ifdef", got, "0top:top|1u_ip:model|1u_f:fast|");
}

static void vhdl() {
    const std::string rx = "library ieee;\nuse ieee.std_logic_1164.all;\n\n-- a receiver\nentity UART_RX is\n  generic (W : integer := 8; DIV : natural);\n"
                           "  port (clk, rst : in std_logic;\n        d : in std_logic_vector(W-1 downto 0);\n        q : out unsigned(7 downto 0));\nend entity;\n\n"
                           "architecture rtl of uart_rx is\n  type state_t is (IDLE, RUN, DONE);\n  signal state, nxt : state_t;\n  constant K : integer := 3;\n"
                           "  function f(x : integer) return integer is\n  begin\n    if x > 0 then return 1; end if;\n    return 0;\n  end function;\n"
                           "begin\n  p : process(clk)\n  begin\n    if rising_edge(clk) then state <= nxt; end if;\n  end process;\nend architecture rtl;\n";
    const std::string top = "entity top is\n  port (clk : in std_logic; o : out unsigned(7 downto 0));\nend top;\n"
                            "architecture a of top is\n  signal r : std_logic;\nbegin\n  u_rx : entity work.uart_rx generic map (W => 8, DIV => 4)\n"
                            "    port map (clk => clk, rst => r, d => open, q => o);\n  g : for i in 0 to 1 generate\n    U2 : component Uart_Rx port map (clk, r, open, open);\n"
                            "  end generate g;\n  v : vmod port map (a => clk);\nend architecture;\n";
    const std::string vmod = "module vmod(input a);\nendmodule\n";
    const HdlIndex ix = hdl_index({{"/p/rx.vhd", rx}, {"/p/top.vhdl", top}, {"/p/vmod.v", vmod}});
    check("vhdl modules", std::to_string(ix.modules.size()), "3");
    std::string tops;
    for (const std::string& t : ix.tops) tops += t + " ";
    check("vhdl tops", tops, "top ");
    const HdlModule& m = ix.modules.at("uart_rx");
    check("entity place", std::to_string(m.at.line) + ":" + std::to_string(m.at.col), "5:8");
    std::string ports;
    for (const HdlPort& p : m.ports) ports += p.name + "/" + p.dir + "/" + p.type + (p.ranged ? "/" + std::to_string(p.msb) + ":" + std::to_string(p.lsb) : "") + " ";
    check("entity ports", ports, "clk/input/std_logic rst/input/std_logic d/input/std_logic_vector(W-1 downto 0) q/output/unsigned(7 downto 0)/7:0 ");
    std::string params;
    for (const HdlParam& p : m.params) params += p.name + "=" + p.value + (p.local ? "(local)" : "") + " ";
    check("generics and constants", params, "w=8 div= k=3(local) ");
    check("signal type", m.signal_types.count("state") ? m.signal_types.at("state") : "", "state_t");
    HdlEnum names;
    check("enum names", hdl_signal_names(ix, m, "nxt", &names) && names.size() == 3 ? names[2].second : "", "DONE");
    check("process label", m.labels.empty() ? "" : m.labels[0], "p");
    const HdlModule& t = ix.modules.at("top");
    std::string insts;
    for (const HdlInstance& in : t.instances) {
        insts += in.name + ":" + in.module + "@" + in.scope + "(";
        for (const HdlConn& c : in.conns) insts += c.port + "=" + c.expr + ",";
        insts += ") ";
    }
    check("instances", insts, "u_rx:uart_rx@(clk=clk,rst=r,d=,q=o,) u2:uart_rx@g(=clk,=r,=,=,) v:vmod@(a=clk,) ");
    check("generic map", t.instances[0].params.size() == 2 ? t.instances[0].params[1].first + "=" + t.instances[0].params[1].second : "", "div=4");
    check("port map close", std::to_string(t.instances[0].close.line) + ":" + std::to_string(t.instances[0].close.col), "8:54");
    HdlPlace at;
    std::string what;
    check("vhdl path", hdl_path_place(ix, "top.u_rx.state", &at, &what) ? what + "@" + std::to_string(at.line) : "", "signal state in uart_rx@14");
    // The module and the signal by themselves, of a name a tool made from it too.
    const auto signal = [&](const std::string& path) {
        HdlPathSignal sig;
        return hdl_path_place(ix, path, &at, nullptr, &sig) ? sig.module + "|" + sig.name + (sig.made ? "|made" : "") : "";
    };
    check("a path's signal", signal("top.u_rx.state") + " " + signal("top.u_rx.state_q_0") + " " + signal("top.u_rx"), "uart_rx|state uart_rx|state|made |");
    check("vhdl instance text", vhdl_instance_text(m, "u", ""), "u : entity work.uart_rx\n    generic map (\n        w   => 8,\n        div => div\n    )\n    port map (\n"
                                                                  "        clk => clk,\n        rst => rst,\n        d   => d,\n        q   => q\n    );\n");
    const std::string bench = vhdl_testbench_text(m, "uart_rx_tb", "clk", "rst", false);
    check("vhdl testbench", bench.find("signal d    : std_logic_vector(W-1 downto 0) := (others => '0');") != std::string::npos &&
                                bench.find("constant w    : integer := 8;") != std::string::npos && bench.find("clk <= not clk after CLK_PERIOD / 2 when not done else '0';") != std::string::npos
                            ? "ok" : bench, "ok");
    std::string benches;
    for (const auto& [l, n] : vhdl_testbenches("/p/tb.vhd", "entity tb is\nend;\narchitecture s of tb is begin end;\n")) benches += std::to_string(l) + n;
    check("vhdl testbenches", benches, "0tb");
    // What a file's lint reads before it: what it needs of `work`, in order; not the testbench of it, nor what neither names.
    const std::vector<std::pair<std::string, std::string>> design = {
        {"a_tb.vhd", "entity a_tb is end;\narchitecture s of a_tb is begin u : entity work.top port map (x => '0'); end;\n"},
        {"b_top.vhd", "library ieee; use work.Types.all;\nentity Top is port (x : in word); end entity Top;\narchitecture r of Top is begin u : entity work.z_leaf; end;\n"},
        {"c_other.vhd", "-- use work.top\nentity other is end;\n"},
        {"y_body.vhd", "package body types is end package body types;\n"},
        {"z_leaf.vhd", "use work.types.all;\nentity z_leaf is end;\n"},
        {"z_types.vhd", "package types is subtype word is bit; end package types;\n"},
    };
    const auto needs = [&](const std::string& file) {
        std::string s;
        for (const std::string& f : vhdl_needs(design, file)) s += f + " ";
        return s;
    };
    check("a design's file, and not its testbench", needs("b_top.vhd"), "z_types.vhd z_leaf.vhd ");
    check("its testbench", needs("a_tb.vhd"), "z_types.vhd z_leaf.vhd b_top.vhd ");
    check("a package's body", needs("y_body.vhd"), "z_types.vhd ");
    check("one that needs none", needs("c_other.vhd") + needs("nowhere.vhd"), "");
}

// Instances with no begin of their own after a generate's if, for or case
// label, arrays of them, and what looks like one and is not.
static void instances() {
    const HdlIndex ix = hdl_index({{"/p/top.sv",
                                    "module leaf(input a);\nendmodule\n"
                                    "module top #(parameter K = 1) (input clk, a, b, output y);\n"
                                    "  if (K > 0) leaf one(.a(a));\n  else leaf two(.a(b));\n  for (genvar i = 0; i < 2; i = i + 1) leaf #() three(.a(a));\n"
                                    "  case (K)\n    0: leaf four(.a(a));\n    default: leaf five(.a(b));\n  endcase\n"
                                    "  leaf six [3:0] (.a(a));\n  function f(input x);\n    f = x;\n  endfunction\n  leaf nine(.a(b));\n  leaf_t seven [3:0], eight;\n  assign y = a ? b : a;\n"
                                    "  held: assert property (@(posedge clk) a |-> b);\n  always @(posedge clk) if (a) note(b);\nendmodule\n"}});
    std::string insts;
    for (const HdlInstance& in : ix.modules.at("top").instances) insts += in.module + " " + in.name + "(" + (in.conns.empty() ? "" : in.conns[0].expr) + ") ";
    check("instances alone, and arrays", insts, "leaf one(a) leaf two(b) leaf three(a) leaf four(a) leaf five(b) leaf six(a) leaf nine(b) ");
    check("an array of signals", std::to_string(ix.modules.at("top").signals.count("seven") + ix.modules.at("top").signals.count("eight")) + std::to_string(ix.modules.at("top").signals.count("six")), "20");
}

int main() {
    instances();
    ifdef_arms();
    configs();
    regress();
    logs();
    coverage();
    uvm();
    regs();
    expressions();
    xtrace();
    xtrace_drivers();
    vhdl();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("sv: all passed\n");
    return failed ? 1 : 0;
}
