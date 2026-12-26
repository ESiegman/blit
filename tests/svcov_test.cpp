// Coverage as simulators keep it, knowing no window: their reports' bins
// (svcov.hpp) and lines (covlines.hpp), several runs put together with who
// reached each bin, and the tools that open a vendor's database
// (covdb.hpp). Verilator's and nvc's samples are what the tools wrote for
// small designs (cut to a few points); Questa's, VCS's, Xcelium's and the
// UCIS standard's are short ones made up in the layout of published reports.
#include <algorithm>
#include <cstdio>
#include <string>

#include "covdb.hpp"
#include "covlines.hpp"
#include "svcov.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }

// "cg_alu 3/4: op add=3 sub=0!; ..." (! not reached, ~ not counted, *6 that many bins)
static std::string said(const FuncCov& c, bool by = false) {
    std::string s;
    for (const CovGroup& g : c.groups) {
        s += (s.empty() ? "" : " | ") + g.name + (g.repeats ? " (again)" : "") + " " + std::to_string(g.covered()) + "/" + std::to_string(g.counted()) + ":";
        for (const CovPoint& p : g.points) {
            s += " " + std::string(p.cross ? "x " : "") + p.name + (p.line ? "@" + std::to_string(p.line) : "");
            for (const CovBin& b : p.bins)
                s += " " + b.name + "=" + std::to_string(b.hits) + (b.ignored ? "~" : b.reached() ? "" : "!") + (b.of > 1 ? "*" + std::to_string(b.of) : "") + (by ? "{" + cov_by(c, b) + "}" : "");
            if (p.unnamed()) s += " +" + std::to_string(p.unnamed()) + "!";
            s += ";";
        }
    }
    return s;
}
static FuncCov read(const std::string& text) {
    FuncCov c;
    std::string why;
    if (!cov_read(text, &c, &why)) std::printf("FAIL: not read: %s\n%s\n", why.c_str(), text.c_str()), ++failed;
    return c;
}
static void byte_order_mark() {
    const std::string xml = R"(<?xml version="1.0"?><report><covergroup name="cg"><coverpoint name="cp"><bin name="a" hits="2"/></coverpoint></covergroup></report>)";
    if (const FuncCov c = read("\xEF\xBB\xBF" + xml); c.groups.size() != 1 || c.groups[0].name != "cg") std::printf("FAIL: XML after a byte order mark\n"), ++failed;
}
static std::string lines(const std::string& text) {
    CovLines at;
    if (!cov_lines_read(text, &at)) return "none";
    std::string s;
    for (const auto& [f, m] : at) {
        s += (s.empty() ? "" : " | ") + f + ":";
        for (const auto& [l, ran] : m) s += " " + std::to_string(l) + (ran ? "" : "!");
    }
    return s;
}

// One of coverage.dat's points, its keys as "t=covergroup l=21 ...".
static std::string dat(const std::string& keys, u32 hits) {
    std::string s = "C '";
    for (size_t at = 0; at < keys.size();) {
        const size_t e = std::min(keys.find(' ', at), keys.size());
        std::string k = keys.substr(at, e - at);
        k[k.find('=')] = '\2';
        s += "\1" + k;
        at = e + 1;
    }
    return s + "' " + std::to_string(hits) + "\n";
}
static std::string verilator(u32 add, u32 sub, u32 cross) {
    return "# SystemC::Coverage-3\n" + dat("f=tb_alu.sv l=2 n=3 t=line page=v_line/alu o=block S=2,4 h=tb_alu.dut", add) + dat("f=tb_alu.sv l=36 n=11 t=user page=v_user/tb_alu o=c_wrap S=36 h=tb_alu.c_wrap", sub) +
           dat("t=covergroup page=v_covergroup/tb_alu.cg_alu f=tb_alu.sv l=21 n=12 B=add h=tb_alu.cg_alu.cp_op.add", add) + dat("t=covergroup page=v_covergroup/tb_alu.cg_alu f=tb_alu.sv l=22 n=12 B=sub h=tb_alu.cg_alu.cp_op.sub", sub) +
           dat("t=covergroup page=v_covergroup/tb_alu.cg_alu f=tb_alu.sv l=32 n=5 C=1 Cb=add,low B=<add,low> h=tb_alu.cg_alu.op_x_a.<add,low>", cross);
}

static const char* kNvc = R"(<?xml version="1.0"?>
<scope name="WORK">
  <scope name="TB_COUNTER" block_name="TB_COUNTER-SIM" file="counter.vhd" line="35">
    <scope name="_P0" line="40">
      <statement hier="WORK.TB_COUNTER._P0._L0" data="1"/>
    </scope>
    <scope name="C_FULL" line="52">
      <functional hier="WORK.TB_COUNTER.C_FULL" data="0"/>
    </scope>
    <scope name="C_UP3" line="54">
      <functional hier="WORK.TB_COUNTER.C_UP3" data="2"/>
    </scope>
  </scope>
</scope>
)";

// (Another section follows the covergroups, whose tables have a name and counts too.)
static const char* kQuesta = R"(# COVERGROUP COVERAGE:
# ----------------------------------------------------------------------
# Covergroup                        Metric       Goal       Bins    Status
#
# ----------------------------------------------------------------------
#  TYPE /top/cg_bus                  70.83%        100          -    Uncovered
#     covered/total bins:                 5          9          -
#     missing/total bins:                 4          9          -
#     % Hit:                         55.55%        100          -
#     Coverpoint kind                66.66%        100          -    Uncovered
#         covered/total bins:             2          3          -
#         bin read                       12          1          -    Covered
#         bin write                       4          1          -    Covered
#         bin a_name_so_long_that_its_counts_are_on_the_next_line
#                                         0          1          -    ZERO
#         ignore_bin bad                  1                     -    Occurred
#         default bin others              7                     -    Occurred
#     Cross kind_x_size              50.00%        100          -    Uncovered
#         covered/total bins:             3          6          -
#         Auto, Default and User Defined Bins:
#             bin <read,small>            8          1          -    Covered
#             bin <write,small>           3          2          -    Covered
#             bin <read,big>              1          1          -    Covered
#             bin <*,huge>                0          1          2    ZERO
#             bin <write,*>               0          1          2    ZERO
#
# TOTAL COVERGROUP COVERAGE: 70.83%  COVERGROUP TYPES: 1
#
# STATEMENT COVERAGE:
#     Line         Item                      Count     Source
#     53              1                          1
)";

static void questa() {
    const FuncCov c = read(kQuesta);
    check("Questa's bins", said(c),
          "/top/cg_bus 5/9: kind read=12 write=4 a_name_so_long_that_its_counts_are_on_the_next_line=0! bad=1~ others=7~; x kind_x_size <read,small>=8 <write,small>=3 <read,big>=1 <*,huge>=0!*2 <write,*>=0!*2;");
    check("a cross's note", cov_note(c.groups[0].points[1]), "50% 3/6 \xC2\xB7 <*,huge> 0, <write,*> 0");
    const CovMatrix m = cov_matrix(c.groups[0].points[1]);
    std::string cells;
    for (size_t r = 0; r < m.rows.size(); ++r)
        for (size_t k = 0; k < m.cols.size(); ++k) cells += m.rows[r] + "," + m.cols[k] + "=" + std::to_string(m.hits[r][k]) + " ";
    check("a row and a column in one bin", cells, "read,small=8 read,big=1 read,huge=0 write,small=3 write,big=0 write,huge=0 ");

    // A report of what was missed alone (-zeros) counts the rest.
    const FuncCov z = read(" TYPE /top/cg 66.66% 100 - Uncovered\n    Coverpoint a 66.66% 100 - Uncovered\n        covered/total bins: 2 3 -\n        bin idle 0 1 - ZERO\n");
    check("reached and not named", said(z), "/top/cg 2/3: a idle=0!;");

    // An instance whose type has its bins in the report too is counted once.
    const std::string point = "    Coverpoint a 50.00% 100 - Uncovered\n        covered/total bins: 1 2 -\n        bin lo 3 1 - Covered\n        bin hi 0 1 - ZERO\n";
    const FuncCov t = read(" TYPE /top/cg 50.00% 100 - Uncovered\n" + point + " Covergroup instance \\/top/u1  50.00% 100 - Uncovered\n" + point);
    check("a type and its instance", said(t), "/top/cg 1/2: a lo=3 hi=0!; | \\/top/u1 (again) 1/2: a lo=3 hi=0!;");
    check("counted once", t.counted(), 2);

    // What one test of a merged database reached: "hit", not how often.
    check("a test alone", said(read(" TYPE /top/cg 50.00% 100 - Uncovered\n    Coverpoint a 50.00% 100 - Uncovered\n        bin lo hit 1 - Covered\n        bin hi 0 1 - ZERO\n")), "/top/cg 1/2: a lo=1 hi=0!;");

    check("Questa's lines", lines(R"(<?xml version="1.0"?>
<coverage_report><code_coverage_report lines="1" byInstance="1"><sourceTable files="1"><fileMap fn="0" path="/work/rtl/alu.sv"/></sourceTable><instanceData path="/top/dut"><statements active="3" hits="2"/>
<stmt fn="0" ln="4" st="1" hits="7"/><stmt fn="0" ln="5" st="1" hits="0"/><stmt fn="0" ln="5" st="2" hits="1"/><stmt fn="0" ln="9" st="1" hits="0"/></instanceData></code_coverage_report></coverage_report>)"),
          "/work/rtl/alu.sv: 4 5 9!");
}

static const char* kUrg = R"(Group : pkg::cg_bus

===============================================================================
Group : pkg::cg_bus
===============================================================================
SCORE  WEIGHT GOAL   AT LEAST AUTO BIN MAX PRINT MISSING
 60.00 1      100    1        64           64

Summary for Group   pkg::cg_bus

-------------------------------------------------------------------------------

Summary for Variable cp_kind


CATEGORY          EXPECTED UNCOVERED COVERED PERCENT
User Defined Bins 2        0         2       100.00


User Defined Bins for cp_kind


Excluded/Illegal bins

NAME COUNT STATUS
bad  0     Illegal


Covered bins

NAME              COUNT AT LEAST
RUN:ADDI->JAL[*2] 39    1
one               1035  1


-------------------------------------------------------------------------------

Summary for Variable cp_len


CATEGORY       EXPECTED UNCOVERED COVERED PERCENT
Automatically Generated Bins 8 6         2       25.00


Automatically Generated Bins for cp_len


Uncovered bins

NAME                COUNT AT LEAST NUMBER
[auto[2] - auto[4]] 0     1        3
[auto[5]]           0     1        1
[lo - hi]           0     1        2


Covered bins

NAME    COUNT AT LEAST
auto[0] 5     1
auto[1] 7     1


-------------------------------------------------------------------------------

Summary for Cross kind_x_len

Samples crossed: cp_kind cp_len
CATEGORY                     EXPECTED UNCOVERED COVERED PERCENT MISSING
Automatically Generated Cross Bins 4  3         1       25.00   3


Automatically Generated Cross Bins for kind_x_len


Uncovered bins

cp_kind cp_len    COUNT AT LEAST NUMBER
[one]   *         --    --       2
[two]   [auto[0]] 0     1        1


Covered bins

cp_kind cp_len  COUNT AT LEAST
two     auto[1] 3     1

)";

static void vcs() {
    const FuncCov c = read(kUrg);
    check("urg's bins", said(c),
          "pkg::cg_bus 5/14: cp_kind bad=0~ RUN:ADDI->JAL[*2]=39 one=1035; cp_len auto[2]=0! auto[3]=0! auto[4]=0! auto[5]=0! lo=0! hi=0! auto[0]=5 auto[1]=7; x kind_x_len <two,auto[0]>=0! <two,auto[1]>=3 +2!;");
    check("those without a name said", cov_note(c.groups[0].points[2]), "25% 1/4 \xC2\xB7 <two,auto[0]> 0 and 2 more");
    // Two programs' covergroups of one name.
    const std::string g = "Group : pkg::cg\n\nGroup : pkg::cg\n===\n\nSummary for Variable a\n\nCATEGORY EXPECTED UNCOVERED COVERED PERCENT\nUser Defined Bins 1 0 1 100.00\n\nCovered bins\n\nNAME COUNT AT LEAST\nlo   2     1\n\n";
    check("one name twice", said(read(g + g)), "pkg::cg 1/1: a lo=2; | pkg::cg (2) 1/1: a lo=2;");
    check("urg's lines", lines(R"(===============================================================================
Module : fifo
===============================================================================
Source File(s) :

/work/rtl/fifo.v

-------------------------------------------------------------------------------
Line Coverage for Module : fifo

             Line No.   Total   Covered  Percent
TOTAL                        4        3    75.00
ALWAYS              8        4        3    75.00

7                       always @(posedge clk) begin
8          1/1            if (rst) begin
9          0/1     ==>      ptr <= 0;
10                        end
                        MISSING_ELSE
11         2/2            a <= 1; b <= 2;

-------------------------------------------------------------------------------
)"),
          "/work/rtl/fifo.v: 8 9! 11");
}

static std::string imc(const std::string& run, bool lo, bool hi) {
    auto row = [](const std::string& name, bool hit) { return name + std::string(31 - name.size(), ' ') + (hit ? "100.00% (1/1)                  " : "0.00% (0/1)                    ") + "12  (cov.sv) bins x = {0};\n"; };
    return "Coverage database path: /work/cov_work/scope/" + run +
           "\n\nCovered+Uncovered+Excluded+UNR CoverGroup Detail Report, Instance Based\n=====\n\nInstance name: top.env.cov\nType name: env_pkg\nFile name: /work/env/env_pkg.sv\nInclude Files:\n    /work/env/cov.sv\nNumber of covered cover "
           "bins: 1 of 2\n\nName                           Average, Covered Grade         Line  Source Code\n---------------------------------------------------\n"
           "cg_op                          50.00%, 50.00% (1/2)           10  (cov.sv) covergroup cg_op;\n|--cp_op                       50.00% (1/2)                   11  (cov.sv) cp_op: coverpoint op {\n" +
           row("| |--lo", lo) + row("| |--hi", hi) + "\n";
}

static void xcelium() {
    check("IMC's bins", said(read(imc("t1", true, false))), "top.env.cov.cg_op 1/2: cp_op@11 lo=1 hi=0!;");
    // (several reports in one text, each of a run)
    const FuncCov two = read(imc("t1", true, false) + imc("t2", true, true));
    check("two runs in one report", said(two, true), "top.env.cov.cg_op 2/2: cp_op@11 lo=2{t1 (1), t2 (1)} hi=1{t2};");
    check("IMC's lines", lines(R"(Covered+Uncovered+Excluded+UNR Block Detail Report, Instance Based
==================================================================

Instance name: counter
Type name: counter
File name: /work/counter.v
Number of covered blocks: 2 of 3

Count  Block Line  Kind                 Origin Source Code
------------------------------------------------------------
1      1     5     code block           4      begin
0      2     6     true part of         6      if(rst)begin
1      3     9     false part of        6      else begin

)"),
          "/work/counter.v: 5 6! 9");
}

// Groups and points inside one another, more than a list has room for as it
// is first made: each bin in the point it was written in.
static void nested() {
    std::string x = "<report>", close;
    for (int g = 0; g < 12; ++g) {
        const std::string n = std::to_string(g);
        x += "<covergroup name=\"cg" + n + "\"><coverpoint name=\"p" + n + "\"><bin name=\"in\" hits=\"1\"/>";
        for (int p = 0; p < 6; ++p) x += "<coverpoint name=\"q" + std::to_string(p) + "\"><bin name=\"b\" hits=\"" + std::to_string(p) + "\"/></coverpoint>";
        close = "<bin name=\"after\" hits=\"" + n + "\"/></coverpoint></covergroup>" + close;
    }
    FuncCov c;
    std::string why, got;
    if (!cov_read(x + close + "</report>", &c, &why)) got = why;
    for (const CovGroup& g : c.groups) {
        got += g.name + ":";
        for (const CovPoint& p : g.points) {
            got += " " + p.name;
            for (const CovBin& b : p.bins) got += "." + b.name + std::to_string(b.hits);
        }
        got += "\n";
    }
    std::string want;
    for (int g = 0; g < 12; ++g) {
        const std::string n = std::to_string(g);
        want += "cg" + n + ": p" + n + ".in1.after" + n + " q0.b0 q1.b1 q2.b2 q3.b3 q4.b4 q5.b5\n";
    }
    check("groups in groups", got, want);
}

static void ucis() {
    // A merged one, with the tests that reached each bin.
    const std::string x = R"(<?xml version="1.0"?>
<UCIS xmlns:ucis="http://www.w3.org/2001/XMLSchema-instance" writtenBy="blit" ucisVersion="1.0">
  <sourceFiles fileName="/work/tb/cov.sv" id="1"/>
  <historyNodes historyNodeId="0" logicalName="merge" kind="UCIS_HISTORYNODE_MERGE"/>
  <historyNodes historyNodeId="1" logicalName="smoke" kind="UCIS_HISTORYNODE_TEST" seed="7"/>
  <historyNodes historyNodeId="2" logicalName="random" kind="UCIS_HISTORYNODE_TEST" seed="8"/>
  <instanceCoverages name="top" key="0" moduleName="top">
    <id file="1" line="1" inlineCount="1"/>
    <covergroupCoverage>
      <cgInstance name="u_cg" key="0">
        <options at_least="1"/>
        <cgId cgName="cg_op" moduleName="top"><cginstSourceId file="1" line="3" inlineCount="1"/><cgSourceId file="1" line="3" inlineCount="1"/></cgId>
        <coverpoint name="cp" key="0"><options at_least="1"/>
          <coverpointBin name="lo" key="0" type="bins"><range from="0" to="0"><contents coverageCount="5"><historyNodeId>1</historyNodeId><historyNodeId>2</historyNodeId></contents></range></coverpointBin>
          <coverpointBin name="hi" key="0" type="bins"><range from="1" to="1"><contents coverageCount="2"><historyNodeId>2</historyNodeId></contents></range></coverpointBin>
          <coverpointBin name="no" key="0" type="ignore"><range from="2" to="2"><contents coverageCount="1"/></range></coverpointBin>
        </coverpoint>
      </cgInstance>
    </covergroupCoverage>
    <blockCoverage><statement><id file="1" line="9" inlineCount="1"/><bin><contents coverageCount="3"/></bin></statement><statement><id file="1" line="10" inlineCount="1"/><bin><contents coverageCount="0"/></bin></statement></blockCoverage>
  </instanceCoverages>
</UCIS>)";
    const FuncCov c = read(x);
    check("the UCIS standard's XML", c.runs.size(), 2);
    check("its bins", std::to_string(c.covered()) + "/" + std::to_string(c.counted()), "2/2");
    check("its tests", cov_by(c, c.groups[0].points[0].bins[0]) + "; " + cov_by(c, c.groups[0].points[0].bins[1]), "smoke seed 7, random seed 8; random seed 8");
    check("its lines", lines(x), "/work/tb/cov.sv: 9 10!");
}

static void merging() {
    const FuncCov a = read(verilator(3, 0, 1)), b = read(verilator(2, 1, 0));
    check("Verilator's covergroups", said(a), "tb_alu 0/1: c_wrap@36 hit=0!; | tb_alu.cg_alu 2/3: cp_op@21 add=3 sub=0!; x op_x_a@32 <add,low>=1;");
    FuncCov all;
    cov_merge(&all, a, {"alu seed 1", "a.dat"});
    cov_merge(&all, b, {"alu seed 2", "b.dat"});
    check("two runs merged", said(all, true), "tb_alu 1/1: c_wrap@36 hit=1{alu seed 2}; | tb_alu.cg_alu 3/3: cp_op@21 add=5{alu seed 1 (3), alu seed 2 (2)} sub=1{alu seed 2}; x op_x_a@32 <add,low>=1{alu seed 1};");
    const std::vector<CovPart> parts = cov_parts(all);
    check("each run's part", std::to_string(parts[0].reached) + "," + std::to_string(parts[0].alone) + " " + std::to_string(parts[1].reached) + "," + std::to_string(parts[1].alone), "2,1 3,2");
    check("one alone again", said(cov_of_run(all, 0)), said(a));

    // Bins put together in one run's report and named in another's are not counted twice.
    const std::string head = " TYPE /top/cg 50.00% 100 - Uncovered\n    Cross x 50.00% 100 - Uncovered\n        covered/total bins: 2 4 -\n";
    FuncCov q;
    cov_merge(&q, read(head + "        bin <a,lo> 1 1 - Covered\n        bin <b,lo> 1 1 - Covered\n        bin <*,hi> 0 1 2 ZERO\n"), {"r1"});
    check("one run keeps them", said(q), "/top/cg 2/4: x x <a,lo>=1 <b,lo>=1 <*,hi>=0!*2;");
    cov_merge(&q, read(head + "        bin <a,hi> 1 1 - Covered\n        bin <a,lo> 1 1 - Covered\n        bin <b,*> 0 1 2 ZERO\n"), {"r2"});
    check("two runs don't double them", said(q), "/top/cg 3/4: x x <a,lo>=2 <b,lo>=1 <a,hi>=1 +1!;");

    // A database already merged, and what its tool says of each test alone.
    FuncCov db = a;
    cov_attribute(&db, b, {"t2"});
    check("asked a test at a time", cov_by(db, db.groups[1].points[0].bins[0]) + "|" + cov_by(db, db.groups[1].points[0].bins[1]), "t2|t2");
    check("nvc's covers", said(read(kNvc)), "WORK.TB_COUNTER 1/2: C_FULL@52 hit=0!; C_UP3@54 hit=2;");
    check("Verilator's lines", lines(verilator(0, 1, 1)), "tb_alu.sv: 2! 4!");
}

static void databases() {
    std::string db;
    auto kind = [&](const char* path, bool folder = false) {
        db.clear();
        const CovDbKind* k = cov_db_of(path, folder, &db);
        return k ? std::string(k->program) + " " + db : std::string("none");
    };
    check("a UCDB", kind("/p/run/cov.ucdb"), "vcover /p/run/cov.ucdb");
    check("a VDB is a folder", kind("/p/simv.vdb", true) + "; " + kind("/p/simv.vdb/snps/x.xml") + "; " + kind("/p/simv.vdb"), "urg /p/simv.vdb; urg /p/simv.vdb; none");
    check("an Xcelium run is the folder of its .ucd", kind("/p/cov_work/scope/test/icc_1.ucd"), "imc /p/cov_work/scope/test");
    check("nvc's", kind("/p/a.ncdb") + "; " + kind("/p/coverage.dat"), "nvc /p/a.ncdb; none");

    const CovDbKind* q = cov_db_of("/p/a b.ucdb", false, &db);
    const std::string s = cov_db_script(*q, db, "/out/x", "/opt/questa/bin");
    check("the configuration's own folder first", s.find("PATH=/opt/questa/bin:\"$PATH\"") == std::string::npos && s.find("PATH='/opt/questa/bin':\"$PATH\"") == std::string::npos, false);
    check("quoted", s.find("'/p/a b.ucdb'") != std::string::npos, true);
    check("Questa's tests", cov_db_tests(*q, "QuestaSim-64 vcover 2024.1 Coverage Utility\nStart time: 09:00:00\nsmoke_7\nrandom_8\nsmoke_7\nErrors: 0, Warnings: 0\n").size(), 2);
    const CovDbKind* v = cov_db_of("/p/simv.vdb", true, &db);
    const std::vector<std::string> t = cov_db_tests(*v, "Tests\n\nTotal tests in report: 2\n----\nData from the following tests was used to generate this report\nsimv/smoke \nsimv/random \n\n");
    check("urg's tests", t.size() == 2 ? t[0] + " " + t[1] : "", "simv/smoke simv/random");
    check("each asked alone", cov_db_tests_script(*v, db, t, "/out", "").find("-tests") != std::string::npos, true);
    check("what a tool said", cov_db_error("QuestaSim vcover\n** Error: (vcover-6821) Unable to checkout a license.\nEnd time: 1\n"), "** Error: (vcover-6821) Unable to checkout a license.");
}

static void naming() {
    auto names = [](const std::vector<std::string>& p) {
        std::string s;
        for (const std::string& n : cov_run_names(p)) s += (s.empty() ? "" : " | ") + n;
        return s;
    };
    check("by test and seed", names({"sim/uart_seed_7/cov.ucdb", "sim/uart_seed_8/cov.ucdb"}), "uart seed 7 | uart seed 8");
    check("else what differs", names({"r/a/x/coverage.dat", "r/b/x/coverage.dat"}), "a | b");
    std::string s;
    for (const CovChoice& c : cov_choices({"runs/a/coverage.dat", "runs/b/coverage.dat", "runs/merged.dat", "cov.ucdb"})) s += (s.empty() ? "" : " | ") + c.label;
    check("a folder of runs, then each", s, "runs/ \xC2\xB7 2 runs merged (.dat) | runs/a/coverage.dat | runs/b/coverage.dat | runs/merged.dat | cov.ucdb");
    std::string at;
    for (const size_t i : cov_choices({"r/s_10/c.dat", "r/s_9/c.dat", "r/s_2/c.dat"})[0].paths) at += std::to_string(i);
    check("runs in the order of their numbers", at, "210");
    check("one is only itself", cov_choices({"cov_report.txt"}).size(), 1);
    check("a report's name", cov_report_name("Coverage.DAT") && cov_report_name("grpinfo.txt") && !cov_report_name("notes.txt") && !cov_report_name("cov.cpp"), true);
    const std::vector<std::string> files = {"/p/rtl/alu.sv", "/p/old/alu.sv", "/p/tb/top.sv"};
    check("a report's path here", cov_local_path("/work/x/rtl/alu.sv", files) + " " + cov_local_path("top.sv", files) + " " + cov_local_path("alu.sv", files) + ".", "/p/rtl/alu.sv /p/tb/top.sv .");
}

int main() {
    byte_order_mark();
    questa();
    vcs();
    xcelium();
    nested();
    ucis();
    merging();
    databases();
    naming();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("svcov: all passed\n");
    return failed ? 1 : 0;
}
