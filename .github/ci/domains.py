#!/usr/bin/env python3
"""The editor's domains kept apart: .github/ci/domains.py

layers.py keeps blit's libraries in layers; inside the editor (src/app and
src/editor, one library) this keeps its domains apart in the same way.
Every file there is in one domain (DOMAINS, by its name without its
extension), and a domain includes its own headers and those of the domains
it rests on, never one above it or beside it, in two tiers: the logic in
src/editor rests on the domains LOGIC_USES names, and the features in
src/app on all of the logic and on the features of the domains
FEATURE_USES names. Each is in order, a domain after those it rests on, so
neither has a cycle. And:

- a feature's header in src/app (a class of its own) includes, of
  src/app's headers, only the interfaces AppCore is made of (IFACE), never
  appcore.hpp or app.hpp, so a change to App rebuilds none of it (a
  feature's insides, PARTS, may include its own feature's header);
- src/editor, the domains' own logic, includes nothing of src/app (what
  is App's own there is APP_IN_EDITOR, each with why);
- App's own files (APP: App's methods, the frame, the commands and the
  side panel's tabs as they are registered) may include anything, and only
  they include each other.

Prints each include that breaks one of these (but for EXCEPTIONS, each
with why, which must each still be needed), each file that is in no domain
or in two and each domain that rests on one after it, and fails if there
is one.
"""

import os
import re
import sys

# The interfaces AppCore is made of (src/app/appcore.hpp): what a feature's
# header may include of src/app.
IFACE = """bufferaccess panelhost taskrunner status workspace buildaccess gitaccess forgeaccess forgeserver
debugaccess boardaccess hdlaccess lspaccess pythonaccess notebookaccess matlabaccess scriptaccess
docsaccess testaccess perfaccess termaccess frameaccess layoutaccess inputaccess sessionaccess
viewaccess refactoraccess deviceaccess writeaccess""".split()

# App's own files in src/app: App itself (app.hpp, its methods in the files
# that include it), AppCore and its Lent, the commands and the side panel's
# tabs as each area registers them, main.cpp.
APP = """app appactionrank appautosave appbench appbigfile appbuild appchrome appclip appcmduse appcommands appcommands_code appcommands_debug
appcommands_docs appcommands_edit appcommands_embedded appcommands_git appcommands_gpu appcommands_hdl
appcommands_matlab appcommands_python appcommands_remote appcommands_tests appcore appdrive appedit appmanual
appfiletx appfind.cpp appheadless applua.cpp appluaask appfocus appfx apphex applayout applua.hpp appminimap appnav apppanel apppeek appdrawer apppreview
appperfhud appprofiles appreference appresults appright appsession appsettings appsetups appworkspaces appshape appsoak appsource appsplit appstart appstatus apptabs
apppipe apptargets appterm.cpp apptermdock apptimebus appuiinspect appundo appvim.cpp appwave appwindows appworkbench appwrap appzoom
appdesktop.cpp main windowmake""".split()

# Files in src/editor that are App's own: they include app.hpp or a
# feature's header, as App's own files do.
APP_IN_EDITOR = {
    # The Lua API (ScriptApi, App's friend): each area's tables reach App
    # and its features as App's own code does (luaapi.hpp).
    "luaapi": "ScriptApi is App's friend", "luaapi_async": "ScriptApi's", "luaapi_buffer": "ScriptApi's", "luaapi_test": "ScriptApi's", "luaapi_build": "ScriptApi's", "luaapi_debug": "ScriptApi's",
    "luaapi_embedded": "ScriptApi's", "luaapi_hardware": "ScriptApi's", "luaapi_fs": "ScriptApi's", "luaapi_git": "ScriptApi's", "luaapi_json": "ScriptApi's", "luaapi_clipboard": "ScriptApi's",
    "luaapi_layout": "ScriptApi's", "luaapi_lsp": "ScriptApi's", "luaapi_marks": "ScriptApi's", "luaapi_panel": "ScriptApi's", "luaapi_pipe": "ScriptApi's",
    "luaapi_plugin": "ScriptApi's", "luaapi_setup": "ScriptApi's", "luaapi_share": "ScriptApi's", "luaapi_store": "ScriptApi's", "luaapi_waves": "ScriptApi's",
}

# A feature's insides, in a header of their own that only its own files
# (and those of the domains resting on it) include: it may include the
# feature's header.
PARTS = {
    "matlabui.hpp": "MatlabFeature::MatlabUi, the MATLAB tabs' state and drawing",
    "appsvtab.hpp": "SvFeature::SvUi, the simulation tabs' state and text",
    "appinsnparts.hpp": "InsnFeature's two tabs' state and text",
}

# The includes that break a rule and are let be, each with why. None now:
# a feature that reads Lua's values uses luavalues.hpp (src/editor), and
# what needs App's scripting (applua.hpp) is called through ScriptAccess.
EXCEPTIONS = {}

# Each domain: its files (a name without its extension, or NAME.EXT for one
# file of the name only). src/app's are the features' (appgit.hpp and
# appgit.cpp, appgitmore...), src/editor's the logic they show.
DOMAINS = {
    # What every domain's views are drawn with and kept in: the documents
    # (and git's hunks in them), the frame and its painters, the look, text
    # as cells, the rasterizer, the file tree, the folders watched and
    # trusted, the programs driven, what scripts add to the window.
    "ui": """doc celloutput keptlist consoletab fencewords frame look paintnote paintsite render uipaint textbox tabbar keymods a11y atspi folds wrap textscan tree
        notify wake livelook trust hwgate loginpath engine childlink watch pathwatch pathmap shell raster scriptitems editorconfig perfhud framepace
        configpick viridis seqtrace timebus refslot diagrampage graphfold flowpage keyshow splittree layouthistory""",
    "iface": " ".join(IFACE),
    # Data read and drawn: SQLite, XML, .mat, .npy and pictures read as data,
    # a remote file too large to fetch, charts and diagrams, Markdown and
    # HTML as they are drawn, numbers compared, a regular expression tried.
    "data": """httpask tcpclient tlsline sql sqltext sqldb sqldb_sqlite sqldb_postgres xmltree chart diagram diagramtab diagramsave pngwrite sysblocks sysblocksdraw queuemodel queuesim queuepage queuemeasure treemapdraw pdfpassage statemachine flowchart sequence gantt pie mindmap classdiagram
        diagramlang diagramsay c4 d2 d2parse plantuml plantumlsequence plantumlgraph plantumlactivity plantumlplan
        markdown mdparse mdcontents mathdraw htmldoc matfile datafile arraystore arrayvalue arrowtable arraytable chunkadvice chunkcodec hdfstore netcdf zarrstore texdata gfxcapture gfxxml gfxframe gfxpicture gfxpage fft audiofile audioview picturepixels picturestore arraycmp arrayformats regextest regexengines regexpcre2 inspect noteresultdraw remotetable blocktable pyvalue pysite viewtext selpipe pipechain pipereads pipepage aligntext threadcalls colourvalue symbolnames numbercol numformat valuedecode floatscope bytevalues datagen filterquant filterread filterwrite mdtable rowtable matrixedit tableedit numbuf numplot msgtree msgcbor msgpack msgproto protofile ksyexpr ksyfile ksyread appmessages protowire calcpage calcparts calcsyntax units
        logread logtable logrows""",
    # Traces read and indexed: Perfetto's, rocprof's, SystemView's, CSV.
    "traces": "gpuuse gputimeline gpuplace gpucopies tracecalls gpulinks traceindex queuetrace rgpfile sqtt tracereaders traceperfetto tracecsv tracerocpd tracensys nsysexport traceotf2 ranklinks traceview tracekept traceprofile traceuftrace tracefxt tracecpu tracecpufiles sysview systrace itrace itraceetm itraceinsn itracelist itracemtb itraceriscv itraceunit itracewalk",
    # The build: what the folder builds and runs (run.json, tasks.json,
    # other tools' files, the SDKs, a project's environment), the simulator
    # a task runs.
    "build": "cpptests artifactsync jsproject compiledb build loosefile taskfiles taskplan taskwatch servicewait cleanenv cargo hdlbuild bazel spack buildkeep buildlist buildsdk espidf buildzephyr sdkfind mcuboards mcuboarddata zephyrproj boardfind cmakeproj ninjalog ninjaprogress vscode projenv simrun tclread buildtargets simtools",
    # The board as blit reaches it: its probes, flash tools, serial ports,
    # RTT, SVD and core registers, CMSIS packs, the agent's pumps and
    # loopback sockets.
    "devices": """portrows probes flash boards fpgaboards fpgaboarddata boarddebug rtt svd boardsvd corereg packs livewatch regsource bitfields resetcause memsnap chipexpr chipdesc chiprules chipviews pins
        bram memimage memtext rawdisasm custominsn custominsnsets insnheader insnuse
        svreg regspace busbridge
        embcheck scpi instrument scopetrace supplyrails loopback devicedesk devicelist farm farmlabgrid farmjumpstarter holders streamloss boardcmd esptools espsvd usbpower ppk2 hwlink""",
    # A program, library, object file, archive, firmware image or linker map
    # read into one model (an adapter for each format: binelf, binmacho,
    # binarchive, binimage, binnested) and looked into, a tab for each question.
    "binary": """linecontend binfile binelf binmacho binarchive binimage binnested bininspect bintabs binhex binsymbols binsizes bincode
        binbreak bindebug debuginfo debugshare debugsplit dwarfwords
        objcode coroframe vtables excost cxxobject appcxxlayout
        bindiff binmoved elfdiff hexdiff bincompare binabi binabigail binabicc binabicommit binabitab bincontents binchecks binparts fwtree
        checksum storedcheck partslist partspackages partsexport appbinary appbinabi appbinearlier appbinsize""",
    "fpga": """hdllint axicompose appaxicompose vivadoproj hdlblocks hdlexpr hdlgen hdlgenamaranth hdlgenspinal hdlgenveryl hdlindex hdlnet hdlpkg hdltokens hdlyosys vhdlindex
        checkpointdesign simcheckpoint vcdsplice appcheckpoint
        rtlcheck rtlmodel rtlverilog rtlvhdl vendornet vendornetedif vendornetverilog netview appnetlist
        svpre simprobe simprobevhdl simstop simbuild simdrive simdap appsimdebug wavefollow
        netlist regrtl bitlogic rtleval regagree regagreertl regagreefw cosim schematic blockdesign formal eqycheck fsm rtlfuzz timingpaths floorplan floorplandraw floorplannextpnr floorplandef asicflow asiclibrelane asicorfs asicsiliconcompiler filelist srcplan srcgraph conread constraints report reportrows fpgapareto
        fpgaresults fpgahistory fpgatrenddraw poweractivity saif moduleuse moduleusetext moduleuseyosys hls hlsschedule hlsschedvitis hlsschedbambu hlsschedguess hlsscheddraw ila trigseq trigsamples trigwrite tclsession cdc cdcsource rtlwidth bitslice bitsliceverilog bitslicevhdl vivadomsgs xsimrun simprof svchecks svconfig svcov svcovreport covdb covlines svlog svmatrix svregress svtrigger
        svuvm svxtrace lintwaive wavecapture wavecompare wavedecode wavedrom timingcheck timinglog waveflow queuewaves coretrace irqlatency wavedump waveexport waveline wavemodel wavescript wavetabs
        wavetile waveview wavevirtual apphdl apphdlbits apphdlcdc apphdlcheck apphdlgen apphdlnet apphdlpkg apphdlvhdl apphdlwave
        appfloorplan appasicflow appfpgagen appfpgamsg appfpgakeep appfpgaresults appfpgause apppoweract appfuzz apphls appila apptrig rvinsn rvasm rvcore rvtiming rvpage apprvplay appcustominsn appinsnparts appirqlatency appdesigngraph appbusregs appregagree appcosim appwavescript applintwaive appreport
        appschematic appsim appsv appsvcov appsvmatrix appsvtab apptcl apptiming appblocks
        tbgen tbreplay apptestbench""",
    # Other machines: their files, a shared session, the files a later blit
    # hands over, ports forwarded, containers, secrets kept by the system.
    "remote": """forwardspec containers localenvs throwaway jobnodes machines remotefiles share instance instancefront forward secret tokens appremote
        appremotemore appshare appinstance appforward appcontainer appcontainers appthrowaway appdesktop.hpp
        appdesktopfeature appupdate updatekeep""",
    # The terminals and the tabs of their kind: a serial port's, a board's
    # stream, the shell's integration.
    "terminal": "termtabs termblocks termkey shellint streamtab linepace serialtab linktab appterm.hpp appterms appkept",
    "embedded": """provlog packet packetlink packetrun bustiming apppackets appbustiming clockcalc appclocks pinouts apppinouts can cankcd canbits canreplay j1939 ble blehelper cbor smp smpsession flashwear flashwearlfs flashwearesp flashweardraw appdeviceupdate appflashwear appflashdump dumpplace usbdesc espparts ulp mcuboot secboot trustzone irqshare
        energy powertrace powerlife apppower memmap memmapdraw memmapld flashlayout flashparts flashfind regionuse handoff handoffxsa handofflitex softcore softproj psinit apphandoff lfs fsimage fsfiles kicad kicadpcb kicadlink boardsketch boardshapes signalchain fwpins spice wokwi fwlibs appactions appble bleending appcan appcanreplay appemb appesp
        appfirmware appflash appflashlayout appfsimage appfwimage appfwlibs appioc appirqshare appitrace appkconfig appkicad appkicadprobe
        devicetree dtpins dtpinrules dtpinload dtassign dtfind dtschematic dtview appdevicetree pinuse pinproject pinlist apppinlist applfs appmcuboot appmemmap apppacks apppins apppio appppk2 appprobe appbram appchip appregs apprtos apprtt appscpi plotcsv apposcilloscope apprails appsecboot appserial appspice appsysview apptrustzone appulp appusbdesc appdevices appfarm apphwscripts appwokwi appcapture simboard simmodels simscript boardrun boardsim simlink simrenode simqemu appboardsim
        hwlayer hostlogic boardcalls calllink gdbpacket probemem probeserver apphostlogic gdblink gdbtarget simcompare simcomparerun appsimcompare
        appprov appstreamhealth""",
    "debug": """valgrind precision precisionherbgrind precisionverrou precisionview stepcheck langdebug debugtext coredumps programlook debugformat heapdraw heapfile heapkept heapmap heaptarget gpumemory debugger vecregs logpoints lockorder dap crash hungstacks heaptrace bundle bundleclean bundledap bundlemake stoprecord stopjson
        mpilaunch mpioutput mpiwait mpiwaitdraw mpivalues appmpi appmpimap appmpivalues
        appbundle appdebug appdebugdata appprecision appstepcheck appdebugview appcrash appblitcrash appheapkept appheapmap appheaptrace appstack appqemu applibfuzz libfuzz
        appbitfields""",
    # Formal specifications (Quint, TLA+, Alloy): an adapter for each checker,
    # their one report, the runs that break a property as steps and drawn.
    "specs": "spec specquint spectla specalloy specview specrun specpath appspec appspecrun",
    # Compilers' IRs and syntax trees: what every one's view is made of, an
    # adapter for each (irllvm, irmlir, irgimple, irrtl, irclangast,
    # irgcctree), the names in them gone to, their functions drawn, and the IR
    # after each of a compiler's passes; C++ written out from those trees, and
    # why a constraint failed.
    "ir": """ir lineplaces ircompilers irllvm irmlir irgimple irrtl irclangast irgcctree syntaxtree irgraph loopreport remarkheat appir appirgraph
        irpasses irpassesllvm irpassesmlir irpassesgcc apppasses
        cxxexpand cxxexpandclang cxxexpandgcc cxxshape conceptfail appexpand appconcept""",
    "gpu": """shaderlang shaderinputs shadermake shaderbox shaderrun appshader gpucheck gpudebug gpucode gpugraph gpugraphdot gfxcommands gpuflow gpuamd gpuamdflow gpumetal gpunvidia gpunvidiaflow gpuspirv gpukit bankpattern gpusample gpuwaves hipify isa asm asmtab compute ncureport ncusource memchart triton slurm condor appgpu appgpucheck
        appgpukit sweepagain appisa appkernelcheck apptriton appasm appmca appmachine appslurm appvalidusage""",
    "perf": """profnames proflanes countergroups cpuroof cpuroofbench memplace importtime coz pgo profread profwrite proton pyrun topdown tfevents rapl omniprobe gpurace gpuracerun gpuracescab benchres slowbuild includecost cmdbench cmdbenchrun appcmdbench appcoz toolreport apppgo
        appprofile apptrace appsystrace appomniprobe appgpurace appbenchres appslowbuild""",
    "python": """pydeps pyasync pyenvcheck typecheck pyimportgraph pyimports cython variants apppyasync
        apppyconsole apppyenv apppyimports apppython apppytools appcython appvariant""",
    "notebook": "notebook nbview kernel kerneldata kerneldatapy kerneldatar kernelsql shellkernel celltalk cellsplit celloutline nativekernel luakernel luacells kerneltable cellcost celldebug pyarrays appnotebook appcelldebug",
    "matlab": """plotfiles matlabcode matlabshape matlabflow matlabparfor matlabcheck appmatlabcheck webplots matlabdap matlabsession matlabneeds matlabreport octavesession matedit mlapp matlive matlivehelper matliverun mlargs mlcheck matlabparallel mlx mlxedit mltbx slx slxflow slxpage gencode fixcompare appmatlab appmatlabcode appmatlabui matlabui
        appmatlabcheckup appmatlabjobs appmex appmlapp appmltbx appslx appplots appfilter""",
    "tests": "tests testresults testrows testtally cargotests gotests bazeltests jstests checkfail littests dejagnutests testmatch unittests testpick mutation hwtests goldenfiles stressrun comparerun propcase fixturegraph apptest apptestchecks apptestgolden apptesthw apptestprops appteststress appmutation",
    "git": """git changepick conflictread patchedit jj vcs gitrun gitabsorb gitclone gitremotes gitmail revisions rangediff sourcegit sourcestate keptbuilds disposable gitpanel patchfiles syntaxdiff gittree workset todos decisions secretscan redact vulnscan archmodel archcycles archrules archnames archlive archpages callorder configsync refactorsteps refactorcount
        appgit appgithunk appgitmore appgitabsorb appgitclone appgitremotes appgitmail apprevision apprangediff appcomparerun apphexdiff appsyntaxdiff appworkset apphistory apptodos appsecrets secretlook
        appvulns apparch apparchrules appcallorder appconfigsync apprefactorsteps""",
    "forge": "forgeread forgetab giteaapi ghactions appghactions appci appgitea appgithub appgitlab apppr appissues",
    "docs": """sphinxinv doclib tex appmarkdown appcite appdocs appdevdocs appdocsets applibrary apptex
        apppdf appnotelive appnoterun appcellinput appcellpins appcellslider appkeptkernels""",
    # The notes folder: a note's Markdown read, the index over every note.
    "notes": "cellpins cellslider kanban cardschedule notecards codenotes literate noteblocks notecells notefiles notefolders noteembed notehealth noteresult noteresultread notelinks notelists notelive notemd noteoutline noteoutput noteplan noteprops notequery notequeryrun noterefile notesall notesdb noteshere notesindex noterepeat notetasks notetemplate noteview reqtrace frontput runbook appnotes appnotefolders appnotehealth appcodenotes appliterate appnotelinks appnotemove appnoteplan appnoteprops appnotequeries appnoteshere appnoteresults appnotetable appnotetableview appnotetasks appkanban appreqtrace",
    # A document (Markdown, a note) written: its citations, pictures put into
    # it, its pages as a PDF; every kind of documentation searched at once.
    "pages": """bibtex notebookhtml notebooknote notesaid jupyterspecs citations picturelink docpdf dochtml docink exportprofile docsearch docsources pdfwrite appdocsearch appexport apprunbook appnotenotebook appnotecards apphighlight
        apppicturelink""",
    # The tabs that show data of every kind (a table of any source, a
    # picture, a PDF, a packet capture, a folder's disk use) and the features that open them.
    "views": """foldercmp diskuse appdiskuse tablekept tabletabs imagetabs pdftabs appaudio appgraphics apparraycmp appjson appsql appimage apptable
        appcompare appdiagramview appwavesave appdiagramrun appsyscanvas appqueues pcapfields pcapfile pcapfilter pcapstream pcaptabs apppcap""",
    # Network requests written as text (.http files), and their answers.
    "requests": "nettext wsframe nettalk appnetpad",
    # New projects (their kinds and libraries) and what a feature needs
    # installed.
    "setup": "project boardpinouts libraries install appinstall appproj appprojects appprojbox appprojlang appprojmatlab appprojfiles projectfiles",
    # The files a compiler is generated from (TableGen, GCC's .md): their
    # definitions, the code made of them, and what an entry expands to.
    # Code checked against rules: MISRA C, CERT C and C++, and rule files of
    # the project's own (semgrep's, ast-grep's); and what a project accepts
    # of any checker's findings, one store of them.
    "rules": "accepted acceptedmarks appaccepted misra appmisra rulecheck rulewaive certrules apprulecheck appcontracts",
    "compilers": "compdefs compdefs_tablegen compdefs_gccmd compdefsask appcompdefs",
    # The Build tab and the runs of tasks (builds.cpp), and C and C++'s,
    # CMake's and the compilers' features.
    "runs": "builds destination jobrows appartifacts appcmake appbazel appspack appcxxtools appcxxmodules appclang appincludecost appcpp appruns appfilecompile appspeed appdatalayout appcounters",
    "scripts": "luavalues luabuffer luapack scripthooks scriptsetup scriptstore folderopts panelplots luadebug scripttrace appplugin appplugins linecache luamarks scriptdoc appscriptdocs appscriptmarks appscriptdebug",
    "lsp": "refactorplan headermove doclinks signatures signatureedit accessors cacheshare contracts contractparts contractread contractcheck contractexpr codetokens layoutplan layoutread layoutedit apprefactor appsigsync applsp appsnippet snippet postfix appspell spell appnumber appfloats appdoccomment docstub appencoding appexits symbolfilter usekind",
    # The editor's own tools, beside App's core: the studio frame, Vim's
    # and the find box's sides, the command menu, the folder as text,
    # what blit says of itself, the editorconfig, text transformed.
    "editor": """appregexengines appstudio appvimfeature appvim.hpp appfindfile appfind.hpp findbox
        appleader dired appdired appdiag applog appscratch apppipeline apprecovery appscratchpad apparchive appeditorconfig
        toolchains appdoctor appcolumns appdatagen texttransform apptransform appcolour appsymbols
        bookmarks appbookmarks appmacros""",
}

# What each domain rests on, and so may include, in two tiers. The logic
# (src/editor) of a domain may include that of the domains LOGIC_USES
# names; a feature (src/app) may include the logic of any domain, all of
# it under the features, and the features of the domains FEATURE_USES
# names. Each tier is in order from the bottom, each domain after those it
# rests on; "ui" and "iface" are under them all.
LOGIC_USES = {
    "data": "", "git": "", "ir": "git", "traces": "data", "build": "", "devices": "data build", "binary": "data devices ir", "embedded": "data build devices",
    "compilers": "", "rules": "", "gpu": "data build ir", "perf": "data build gpu", "python": "git build", "debug": "data git build devices gpu python traces", "specs": "data debug traces",
    "requests": "data binary debug", "notebook": "data build", "matlab": "data", "tests": "git build", "fpga": "data build tests devices git rules",
    "remote": "devices fpga", "terminal": "traces build devices matlab remote git", "forge": "data", "docs": "", "notes": "data git embedded tests fpga",
    "pages": "data docs notes notebook", "views": "data gpu", "setup": "build matlab devices embedded fpga rules git traces", "runs": "build devices fpga terminal",
    "lsp": "data binary notes", "scripts": "data build tests setup lsp debug", "editor": "terminal",
}
FEATURE_USES = {
    "data": "", "ir": "", "traces": "", "build": "", "devices": "", "terminal": "", "python": "", "binary": "",
    "requests": "", "embedded": "python binary", "views": "python", "rules": "", "fpga": "embedded rules", "debug": "python embedded views", "specs": "", "perf": "python", "matlab": "",
    "notebook": "python matlab", "tests": "python fpga matlab", "forge": "", "git": "forge rules",
    "notes": "", "docs": "python notebook git notes", "pages": "docs notes notebook", "remote": "views", "setup": "python", "runs": "tests perf",
    "compilers": "", "gpu": "runs", "lsp": "python embedded fpga notebook docs remote runs gpu", "editor": "python lsp",
    "scripts": "debug tests docs remote editor",
}
INC = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def domain_table():
    """Each name (and NAME.EXT) to its domain; names in two domains."""
    of, twice = {}, []
    for d, names in DOMAINS.items():
        for n in names.split():
            if n in of:
                twice.append(f"{n}: in {of[n]} and {d}")
            of[n] = d
    for n in APP:
        if n in of:
            twice.append(f"{n}: App's and in {of[n]}")
        of[n] = "app"
    return of, twice


# What only the Debug build has (src/app/CMakeLists.txt's `if(BLIT_DEV)`): a
# file put there by mistake is missing from every release, and the Debug build
# that the tests take links all the same.
DEV_ONLY = {"appbench.cpp", "appdrive.cpp", "appmanual.cpp", "appsoak.cpp", "appuiinspect.cpp"}


def main(argv):
    top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    src = os.path.join(top, "src")
    of, bad = domain_table()
    folder_of, domain, seen = {}, {}, set()
    for folder in ("app", "editor"):
        for name in sorted(os.listdir(os.path.join(src, folder))):
            stem, ext = os.path.splitext(name)
            if ext not in (".cpp", ".hpp", ".h", ".c", ".m", ".mm"):
                continue
            folder_of[name] = folder
            if folder == "editor" and stem in APP_IN_EDITOR:
                domain[name] = "app"
                continue
            d = of.get(name) or of.get(stem)
            if not d:
                bad.append(f"src/{folder}/{name}: in no domain")
                continue
            domain[name] = d
    for name, d in sorted(domain.items()):
        folder = folder_of[name]
        text = open(os.path.join(src, folder, name), errors="ignore").read()
        for inc in INC.findall(text):
            dep = os.path.basename(inc)
            if dep not in domain:
                continue
            other, dfolder = domain[dep], folder_of[dep]
            where = f"src/{folder}/{name} ({d}) includes {inc} ({other})"
            if (name, dep) in EXCEPTIONS:
                seen.add((name, dep))
                continue
            if d == "app":
                continue
            if folder == "editor" and dfolder == "app":
                bad.append(f"{where}: src/editor includes nothing of src/app")
            elif folder == "app" and name.endswith(".hpp") and dfolder == "app" and other != "iface" and not (name in PARTS and other == d):
                bad.append(f"{where}: a feature's header includes only AppCore's interfaces of src/app")
            elif other == "app":
                bad.append(f"{where}: only App's own files include App's")
            elif folder == "app" and dfolder == "editor" or other in (d, "ui", "iface"):
                continue
            elif folder == dfolder:
                uses = (LOGIC_USES if folder == "editor" else FEATURE_USES)[d].split()
                if other not in uses:
                    bad.append(f"{where}: {d} does not rest on {other}")
    for uses in (LOGIC_USES, FEATURE_USES):
        order = list(uses)
        tier = "LOGIC_USES" if uses is LOGIC_USES else "FEATURE_USES"
        for d in sorted(set(DOMAINS) - set(order) - {"ui", "iface"}):
            bad.append(f"{tier}: {d} is not in it")
        for i, d in enumerate(order):
            for u in uses[d].split():
                if u not in order[:i]:
                    bad.append(f"{tier}: {d} rests on {u}, which is not before it")
    for (name, dep), why in EXCEPTIONS.items():
        if (name, dep) not in seen:
            bad.append(f"EXCEPTIONS: {name} no longer includes {dep} ({why})")
    dev = re.search(r"if\(BLIT_DEV\)\s*target_sources\(blit PRIVATE([^)]*)\)", open(os.path.join(src, "app", "CMakeLists.txt")).read())
    for name in sorted(DEV_ONLY.symmetric_difference(dev.group(1).split() if dev else ())):
        bad.append(f"src/app/CMakeLists.txt: {name} is in only one of its if(BLIT_DEV) list and DEV_ONLY here")
    for b in bad:
        print(b)
    print(f"{len(bad)} include(s) across the editor's domains or file(s) not in one")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
