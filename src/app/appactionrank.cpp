// The likeliest commands first (editor.likeliest_first): what is open says
// of each command what it is for here, by what it needs (App::CommandNeed),
// and how often it is run says the rest (appcmduse.cpp); the sums are
// actionrank.hpp's. The menus' items are given theirs where they are made
// (appplugin.cpp, applsp.cpp).
#include <filesystem>

#include "actionrank.hpp"
#include "appcommands.hpp"

namespace blit {

// The kinds of project a file is part of. `alone`: whatever the project,
// the file says so by itself (a .sv is a design's; a .c may be anything's).
u32 App::needs_of_file(const std::string& path, bool* alone) {
    std::string e = std::filesystem::path(path).extension().string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    struct Kind {
        std::string_view ends;  // (a space after each)
        u32 needs;
        bool alone;
    };
    static constexpr Kind kKinds[] = {
        {".sv .svh .v .vh .vhd .vhdl ", kNeedHdl | kNeedFpga, true},
        {".xdc .pcf .lpf .cst .qsf .bit .fs .sof ", kNeedFpga, true},
        {".hip .cu ", kNeedGpu, true},
        {".m .mlx .slx .mdl ", kNeedMatlab, true},
        {".c .h .cc .cpp .cxx .hpp .s .ino ", kNeedMcu | kNeedEsp | kNeedStm | kNeedHls | kNeedHlsRun, false},
    };
    if (!e.empty())
        for (const Kind& k : kKinds)
            if (k.ends.contains(e + " ")) {
                if (alone) *alone = k.alone;
                return k.needs;
            }
    if (alone) *alone = false;
    return 0;
}

std::vector<ActionPlace> App::command_places(const std::vector<std::string>& titles, const std::vector<u32>& ids) {
    if (!cfg_.likeliest_first || !commands_) return {};
    // (In words, the narrower kind before the wider: an ESP32 is a microcontroller too.)
    static constexpr std::pair<u32, const char*> kFront[] = {
        {kNeedWaves, "waves are in front"},          {kNeedTerm, "a terminal is in front"},     {kNeedPdf, "a PDF is in front"},
        {kNeedJson, "a JSON file is in front"},      {kNeedDb, "a database is in front"},       {kNeedCsv, "a table is in front"},
        {kNeedCapture, "a packet capture is in front"}, {kNeedArrays, "a file of arrays is in front"}, {kNeedPicture, "a picture is in front"},
        {kNeedHttp, "a .http file is in front"},     {kNeedSql, "a .sql file is in front"},       {kNeedHex, "a hex view is in front"},      {kNeedSerial, "a serial port is open"},
        {kNeedStream, "a board's output is open"},   {kNeedCells, "the file in front has cells"},
        {kNeedRunCells, "the file in front has cells"}};
    static constexpr std::pair<u32, const char*> kProject[] = {
        {kNeedEsp, "the project has an ESP32"},      {kNeedStm, "the project has an STM32"},   {kNeedMcu, "the project has a microcontroller"},
        {kNeedFpga, "the project has an FPGA"},      {kNeedHls, "the project has HLS code"},   {kNeedHlsRun, "the project has an HLS run"},
        {kNeedHdl, "the project has HDL sources"},   {kNeedGpu, "the project has GPU kernels"}, {kNeedMatlab, "the project has MATLAB code"}};
    const Doc& front = *pane_->doc;
    bool alone = false;
    const u32 file = needs_of_file(front.ed.path, &alone);
    const u32 here = front_have(), have = lab_have(false, false) | (alone ? file : 0), ready = lab_have(true, false) | (alone ? file : 0);
    std::vector<ActionSeen> seen(titles.size());
    for (size_t i = 0; i < titles.size(); ++i) {
        ActionSeen& s = seen[i];
        s.key = titles[i];
        // (The search is open already.)
        if (s.key.starts_with("Command search")) s.key.clear();
        if ((ids[i] & 0x80000000u) || ids[i] >= commands_->all.size()) continue;  // (a script's: by its use alone)
        const Commands::Command& c = commands_->all[ids[i]];
        const u32 project = c.needs & kNeedProject & ((c.needs & kNeedReady) ? ready : have);
        const char* because = nullptr;
        for (const auto& [bit, words] : kFront)
            if (!because && (c.needs & here & bit)) because = words, s.fit += kFitFront;
        if (project) {
            s.fit += kFitProject;
            for (const auto& [bit, words] : kProject)
                if (!because && (project & bit)) because = words;
            if (project & file) s.fit += kFitProject;  // (firmware in front: the board's before the FPGA's, in a project with both)
        }
        if (!because) continue;
        s.because = because;
        if (c.main) s.fit += kFitMain;
    }
    return places_by_use(seen, false);
}

std::vector<ActionPlace> App::menu_places(const std::vector<ActionSeen>& items) {
    if (!cfg_.likeliest_first) return {};
    return places_by_use(items, true);
}

}  // namespace blit
