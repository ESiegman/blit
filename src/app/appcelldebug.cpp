// A cell debugged in its kernel (appcelldebug.hpp).
#include "appcelldebug.hpp"

#include "json.hpp"

namespace blit {

// One cell's run under the debugger. The Debug tab's session holds it (what
// serves its requests); the kernel only knows of it while it is there.
struct CellDebugFeature::Session {
    explicit Session(CellToDebug c, std::string debugpy) : cell(std::move(c)), dap(cell.path, std::move(debugpy), cell.cells) {}
    CellToDebug cell;
    CellDap dap;
    std::function<void(std::string)> tab;
    enum : u8 { kWaiting, kRunning, kOver } state = kWaiting;

    void send(CellDap::Out& out) {
        for (const std::string& m : out.kernel) cell.tell(m);
        for (std::string& m : out.tab) tab(std::move(m));
        if (state == kWaiting && dap.ready()) state = kRunning, cell.run();
    }
    // The Debug tab's request.
    void serve(const json::Value& request) {
        if (request["command"].str() == "disconnect") {
            cell.tell(R"({"type":"request","seq":)" + std::to_string(request["seq"].integer()) + R"(,"command":"disconnect","arguments":{"restart":false,"terminateDebuggee":false}})");
            const auto was = std::exchange(state, kOver);
            if (was == kWaiting) cell.drop();
            if (was == kRunning) cell.stop();  // ("Stop debugging" ends what was debugged, as it does a program)
            return;
        }
        CellDap::Out out;
        dap.asked(request, &out);
        send(out);
    }
    // The kernel's news.
    void heard(const Kernel::Event& e) {
        if (state == kOver) return;
        if (e.kind == Kernel::Event::kDap) {
            json::Doc doc;
            if (!doc.parse(e.text)) return;
            CellDap::Out out;
            dap.said(doc.root(), &out);
            send(out);
        } else if (e.kind == Kernel::Event::kEnded || (e.kind == Kernel::Event::kDone && e.cell == cell.cell)) {
            state = kOver;
            tab(dap.over());
        }
    }
};

void CellDebugFeature::start() {
    if (!notebooks_.nb_debug_cell(false)) status_.notify("The cursor is in no cell that can be debugged: a notebook's, a note's or a script's (# %%) Python", 1);
}

bool CellDebugFeature::start_here() { return notebooks_.nb_debug_cell(true); }

void CellDebugFeature::begin(CellToDebug cell) {
    // (blit's copy of debugpy fetched first, for a Python that has none.)
    const std::string dir = cell.python_dir;
    auto c = std::make_shared<CellToDebug>(std::move(cell));
    if (!dir.empty() && !debug_.py_debug_ready(dir, [this, c] { begin(std::move(*c)); })) return status_.notify("Fetching debugpy\xE2\x80\xA6");
    open(std::make_shared<Session>(std::move(*c), dir.empty() ? std::string() : debug_.py_debugpy_at(dir)));
}

void CellDebugFeature::open(const std::shared_ptr<Session>& s) {
    if (!s->cell.listen([w = std::weak_ptr<Session>(s)](const Kernel::Event& e) {
            if (const std::shared_ptr<Session> live = w.lock()) live->heard(e);
        }))
        return;  // (closed or restarted while debugpy was fetched)
    debug_.debug_cell(s->cell.name, [s](const json::Value& request) { s->serve(request); }, [s](std::function<void(std::string)> tell) { s->tab = std::move(tell); }, s->cell.again);
}

}  // namespace blit
